/*
//
// DEKAF(tm): Lighter, Faster, Smarter (tm)
//
// Copyright (c) 2019, Ridgeware, Inc.
//
// +-------------------------------------------------------------------------+
// | /\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\|
// |/+---------------------------------------------------------------------+/|
// |/|                                                                     |/|
// |\|  ** THIS NOTICE MUST NOT BE REMOVED FROM THE SOURCE CODE MODULE **  |\|
// |/|                                                                     |/|
// |\|   OPEN SOURCE LICENSE                                               |\|
// |/|                                                                     |/|
// |\|   Permission is hereby granted, free of charge, to any person       |\|
// |/|   obtaining a copy of this software and associated                  |/|
// |\|   documentation files (the "Software"), to deal in the              |\|
// |/|   Software without restriction, including without limitation        |/|
// |\|   the rights to use, copy, modify, merge, publish,                  |\|
// |/|   distribute, sublicense, and/or sell copies of the Software,       |/|
// |\|   and to permit persons to whom the Software is furnished to        |\|
// |/|   do so, subject to the following conditions:                       |/|
// |\|                                                                     |\|
// |/|   The above copyright notice and this permission notice shall       |/|
// |\|   be included in all copies or substantial portions of the          |\|
// |/|   Software.                                                         |/|
// |\|                                                                     |\|
// |/|   THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY         |/|
// |\|   KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE        |\|
// |/|   WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR           |/|
// |\|   PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS        |\|
// |/|   OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR          |/|
// |\|   OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR        |\|
// |/|   OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE         |/|
// |\|   SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.            |\|
// |/|                                                                     |/|
// |/+---------------------------------------------------------------------+/|
// |\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/ |
// +-------------------------------------------------------------------------+
*/

#include <dekaf2/core/init/kcompatibility.h>
#include <dekaf2/rest/framework/krest.h>
#include <dekaf2/http/server/kcgistream.h>
#include <dekaf2/http/server/klambdastream.h>
#include <dekaf2/system/filesystem/kfilesystem.h>
#include <dekaf2/core/strings/kstringutils.h>
#include <dekaf2/system/os/ksystem.h>
#include <dekaf2/core/types/kscopeguard.h>
#include <dekaf2/util/metrics/kmetricscollectors.h>
#include <dekaf2/web/acme/kacmemanager.h>
#include <utility>

DEKAF2_NAMESPACE_BEGIN

//-----------------------------------------------------------------------------
void KREST::Options::SetConnectionLimit(uint16_t iMaxConnectionsPerKey)
//-----------------------------------------------------------------------------
{
	ConnectionLimiter = std::make_shared<KConnectionLimiter>(iMaxConnectionsPerKey);
}

//-----------------------------------------------------------------------------
KDuration KREST::Options::GetTimeout() const
//-----------------------------------------------------------------------------
{
	// 5 is the default of iTimeout - and equals the default of Timeout,
	// but if both values are non-default, the newer Timeout wins
	if (iTimeout != 5 && Timeout == chrono::seconds(5))
	{
		return chrono::seconds(iTimeout);
	}

	return Timeout;

} // GetTimeout

//-----------------------------------------------------------------------------
void KREST::RESTServer::Session (std::unique_ptr<KIOStreamSocket>& Stream)
//-----------------------------------------------------------------------------
{
	// per-IP connection limiting - acquire a slot before doing anything else.
	// the RAII guard releases the slot when this function returns.
	auto sRemoteIP = Stream->GetEndPointAddress().Serialize();

	KConnectionLimiter::Guard ConnectionGuard;

	if (m_Options.ConnectionLimiter)
	{
		ConnectionGuard = m_Options.ConnectionLimiter->Acquire(sRemoteIP);

		if (!ConnectionGuard)
		{
			kDebug(1, "rejecting connection from {}: {}", sRemoteIP, m_Options.ConnectionLimiter->GetLastError());
			return;
		}
	}

	KRESTServer RESTServer(m_Routes, m_Options);

	// keep a pointer of the stream socket for REST routes that may want to
	// interact directly with the socket
	RESTServer.SetStreamSocket(*Stream);

	// close idle keep-alive connections when the server stops - without
	// this every browser that holds a connection open pins a worker for
	// the full read timeout, and Stop() (systemctl stop) hangs that long
	RESTServer.SetStopCheck([this]() { return KTCPServer::IsShuttingDown(); });

	// routes may give their connection to the event server
	RESTServer.SetEventServer(m_EventServer);

	// keep a local copy of the socket for KSocketWatch
	auto nativeSocket = Stream->GetNativeSocket();

	// What this session shares with its callback in the socket watch. The callback
	// captures one reference to it (and this), which keeps its std::function free
	// of an allocation.
	struct WatchState
	{
		KRESTServer&      Server;        // the request of this session
		std::atomic<bool> bCallbackDone; // set by the callback as its last access to the session
		bool              bWatched;      // the connection was added to the watch
	};

	WatchState Watch { RESTServer, { false }, false };

	// we use a named lambda because we want compatibility with C++11, which needs
	// a type for KScopeGuard..
	auto namedLambdaGuard = [this, nativeSocket, &Watch]() noexcept
	{
		// use the local copy of the socket fd for removal,
		// as the Stream.GetNativeSocket() may already be -1
		if (Watch.bWatched && !m_SocketWatch.Remove(nativeSocket))
		{
			// The watch has taken the entry out, its callback runs or has run. The
			// callback uses this session and the ID of this thread: wait until it
			// is done before the session ends and the thread takes the next one.
			while (!Watch.bCallbackDone)
			{
				kSleep(chrono::milliseconds(1));
			}
		}
	};

	auto Guard = KScopeGuard<decltype(namedLambdaGuard)>(namedLambdaGuard);

	if (m_Options.bPollForDisconnect)
	{
		// add the current connection to the KPoll watcher
		KPoll::Parameters Params;
		Params.iParameter = kGetTid();
		Params.bOnce      = true; // trigger only once - when the connection is gone it is gone
		Params.Callback   = [this, &Watch](int fd, uint16_t events, std::size_t iParam)
		{
			// the session waits for this, also when the callback of the application throws
			KAtScopeEnd( Watch.bCallbackDone = true );

			Watch.Server.SetDisconnected();

			if (m_Options.DisconnectCallback)
			{
				m_Options.DisconnectCallback(iParam);
			}
		};

		m_SocketWatch.Add(nativeSocket, std::move(Params));
		Watch.bWatched = true;
	}

	RESTServer.Accept
	(
		*Stream,
		Stream->GetEndPointAddress().Serialize(),
		IsTLS() ? url::KProtocol::HTTPS : url::KProtocol::HTTP,
		GetPort(),
		m_Options.iTrustedProxyCount,
		m_Options.TrustedProxies
	);

	RESTServer.Execute();

	if (RESTServer.SwitchToWebSocket())
	{
		// the client requests a switch to the websocket protocol
		if (RESTServer.GetWebSocketHandler())
		{
			if (!RESTServer.KeepWebSocketInRunningThread())
			{
				// now move the connection to the websocket event handler, and return this
				// thread into the pool
				KWebSocket WebSocket(Stream, RESTServer.GetWebSocketHandler(), false);
				WebSocket.SetConnectHandler(RESTServer.GetWebSocketConnectHandler());
				WebSocket.SetCloseHandler  (RESTServer.GetWebSocketCloseHandler());
				WebSocket.EnablePerMessageDeflate(RESTServer.GetWebSocketPMCEParameters(), true);

				auto handle = m_WebSocketServer.AddWebSocket(std::move(WebSocket));

				if (handle > 0)
				{
					kDebug(2, "successfully upgraded to websocket protocol for '{}'", RESTServer.Route->sRoute);
				}
			}
			else
			{
				// create a shared-managed websocket instance, so that the handler
				// can register WeakHandle() handles for lifetime safe writes from
				// other threads
				auto pWebSocket = KWebSocket::Create(Stream, RESTServer.GetWebSocketHandler(), false);
				// and run it right here through its own handler
				RESTServer.GetWebSocketHandler()(*pWebSocket);
				// our reference drops here - the socket lives on for as long as
				// any locked weak handle still uses it
			}
		}
		else
		{
			kDebug(1, "route handler for '{}' did not set a websocket handler - connection upgrade aborted",
				   RESTServer.Route->sRoute);
		}
	}
	else if (RESTServer.MoveToEventServer(Stream))
	{
		// the route subscribed to events - the event server sends them from now
		// on, and this thread returns into the pool
		kDebug(2, "moved the connection to the event server for '{}'", RESTServer.Route->sRoute);
	}

} // Session

//-----------------------------------------------------------------------------
KREST::~KREST()
//-----------------------------------------------------------------------------
{
	if (m_Metrics)
	{
		// the metrics ask this object for the state of the thread pool
		KMetricsCollectors::RemoveThreadPool(m_Metrics->GetMetrics(), m_sMetricsPool);
	}

	if (m_Server)
	{
		// The socket watch runs until the sessions have ended: a client that
		// disconnects meanwhile still ends its request.
		m_Server->Stop();
	}

	if (m_SocketWatch)
	{
		m_SocketWatch->Stop();
	}

} // dtor

//-----------------------------------------------------------------------------
bool KREST::RealExecute(const Options& Options, const KRESTRoutes& Routes, KStream& Stream, KStringView sRemoteIP, url::KProtocol Proto, uint16_t iPort)
//-----------------------------------------------------------------------------
{
	kDebug (2, "...");

	KRESTServer RESTServer(Routes, Options);
	
	RESTServer.Accept(Stream, sRemoteIP, std::move(Proto), iPort, Options.iTrustedProxyCount, Options.TrustedProxies);
	bool bRet = RESTServer.Execute();

	if (RESTServer.SwitchToWebSocket())
	{
		kDebug(1, "cannot upgrade to websocket protocol on stdio");
	}

	RESTServer.Disconnect();

	return bRet;

} // RealExecute

namespace {

//-----------------------------------------------------------------------------
/// the options of the websocket server of a standalone REST server
KWebSocketServer::Options GetWebSocketOptions(const KREST::Options& Options)
//-----------------------------------------------------------------------------
{
	KWebSocketServer::Options WebSocketOptions;

	WebSocketOptions.iWorkerThreads       = Options.iWebSocketWorkerThreads;
	WebSocketOptions.iMaxConcurrentWrites = Options.iWebSocketMaxConcurrentWrites;
	WebSocketOptions.Growth               = Options.Growth;
	WebSocketOptions.Shrink               = Options.Shrink;

	auto Timeout = Options.GetTimeout();

	if (Timeout > KDuration::zero())
	{
		// a flush to a peer whose buffers are full waits no longer than any other write
		// of this server - with the default of 30 seconds a slow consumer would block a
		// worker that long, and with a single worker all connections
		WebSocketOptions.WriteTimeout = Timeout;
	}

	return WebSocketOptions;

} // GetWebSocketOptions

} // end of anonymous namespace

//-----------------------------------------------------------------------------
int KREST::GetResult()
//-----------------------------------------------------------------------------
{
	if (m_Server)
	{
		return m_Server->GetResult();
	}
	else
	{
		return 0;
	}

} // GetResult

//-----------------------------------------------------------------------------
bool KREST::ExecuteRequest(const Options& Options, const KRESTRoutes& Routes)
//-----------------------------------------------------------------------------
{
	kDebug (2, "...");

	switch (Options.Type)
	{
		case UNDEFINED:
			return SetError("undefined REST server mode");

		case HTTP:
			{
				KLog::getInstance().SetMode(KLog::SERVER);

				bool bUseTLS = !Options.sCert.empty() || !Options.sKey.empty() || Options.bCreateEphemeralCert;

				if (bUseTLS && !Options.bCreateEphemeralCert)
				{
					if (Options.sCert.empty())
					{
						return SetError("TLS mode requested, but no certificate");
					}

					if (Options.bPEMsAreFilenames && !kFileExists(Options.sCert))
					{
						return SetError(kFormat("TLS certificate does not exist: {}", Options.sCert));
					}

					if (!Options.sKey.empty())
					{
						if (Options.bPEMsAreFilenames && !kFileExists(Options.sKey))
						{
							return SetError(kFormat("TLS private key file does not exist: {}", Options.sKey));
						}
					}
				}

				// The sessions of a server from a previous call use the socket watch
				// and the websocket server that are replaced below. This waits for them.
				m_Server.reset();

				// port 0 lets the OS pick a free port, see GetPort()
				uint16_t iPort = Options.iPort;

				if (iPort != 0 && !RESTServer::IsPortAvailable(iPort, Options.sBindAddress))
				{
					return SetError(kFormat("port {} is in use - abort", iPort));
				}

				kDebug(1, "starting standalone {} server on port {}...", bUseTLS ? "HTTPS" : "HTTP", iPort);
				Options.Out = KRESTServer::HTTP;

				m_SocketWatch     = std::make_unique<KSocketWatch>(chrono::milliseconds(250));
				m_WebSocketServer = std::make_unique<KWebSocketServer>(GetWebSocketOptions(Options));
				m_Server          = std::make_unique<RESTServer>(Options,
																 Routes,
																 *m_SocketWatch,
																 *m_WebSocketServer,
																 m_EventServer,
																 iPort,
																 bUseTLS,
																 Options.iMaxConnections,
																 Options.bStoreEphemeralCert,
																 Options.Growth,
																 Options.Shrink,
																 "rest");

				if (bUseTLS)
				{
					if (Options.bPEMsAreFilenames)
					{
						if (!m_Server->LoadTLSCertificates(Options.sCert, Options.sKey, Options.sTLSPassword))
						{
							if (!Options.bCreateEphemeralCert)
							{
								return SetError("could not load TLS certificate");
							}
						}
					}
					else
					{
						if (!m_Server->SetTLSCertificates(Options.sCert, Options.sKey, Options.sTLSPassword))
						{
							return SetError("could not set TLS certificate");
						}
					}

					if (!Options.sDHPrimes.empty())
					{
						if (Options.bPEMsAreFilenames)
						{
							if (!m_Server->LoadDHPrimes(Options.sDHPrimes))
							{
								return SetError("could not load DH primes");
							}
						}
						else
						{
							if (!m_Server->SetDHPrimes(Options.sDHPrimes))
							{
								return SetError("could not set DH primes");
							}
						}
					}
					m_Server->SetAllowedCipherSuites(Options.sAllowedCipherSuites);
					m_Server->SetTLSGroups(Options.sTLSGroups);
				}

				if (!Options.ACMEDomains.empty())
				{
					KAcmeManager::Options ACME;
					ACME.Domains         = Options.ACMEDomains;
					ACME.sStorageDir     = Options.sACMEStorage;
					ACME.Acme.sContact   = Options.sACMEContact;
					ACME.Acme.bVerifyTLS = Options.bACMEVerifyTLS;
					ACME.Acme.Keys       = Options.ACMEKeys;
					ACME.Acme.iKeyLength = Options.iACMEKeyLength;
					ACME.Acme.Curve      = Options.ACMECurve;

					if (!Options.sACMEDirectoryURL.empty())
					{
						ACME.Acme.sDirectoryURL = Options.sACMEDirectoryURL;
					}

					// also called without TLS, for its clear error message
					if (!m_Server->SetACMEManager(std::make_unique<KAcmeManager>(std::move(ACME))))
					{
						return SetError(m_Server->CopyLastError());
					}
				}

				m_Server->SetSelfSignedCertSANPolicy(Options.SANPolicy);

				for (auto& sDomain : Options.SANDomains)
				{
					m_Server->AddSelfSignedCertDomain(sDomain);
				}

				m_Server->SetStreamOptions(Options.StreamOptions);
				m_Server->SetBindAddress(Options.sBindAddress);

				m_Server->RegisterShutdownWithSignals(Options.RegisterSignalsForShutdown);
				m_Server->RegisterShutdownCallback(m_ShutdownCallback);

				AddThreadPoolMetrics(Options);

				if (!m_Server->Start(Options.GetTimeout(), Options.bBlocking))
				{
					return SetError(m_Server->CopyLastError()); // already logged
				}

				return true;
			}

#ifdef DEKAF2_HAS_UNIX_SOCKETS
		case UNIX:
			{
				KLog::getInstance().SetMode(KLog::SERVER);
				kDebug(1, "starting standalone HTTP server on socket file {}...", Options.sSocketFile);
				Options.Out       = KRESTServer::HTTP;
				// The sessions of a server from a previous call use the socket watch
				// and the websocket server that are replaced below. This waits for them.
				m_Server.reset();
				m_SocketWatch     = std::make_unique<KSocketWatch>(chrono::milliseconds(250));
				m_WebSocketServer = std::make_unique<KWebSocketServer>(GetWebSocketOptions(Options));
				m_Server          = std::make_unique<RESTServer>(Options,
																 Routes,
																 *m_SocketWatch,
																 *m_WebSocketServer,
																 m_EventServer,
																 Options.sSocketFile,
																 Options.iMaxConnections,
																 Options.Growth,
																 Options.Shrink,
																 "rest");

				m_Server->RegisterShutdownWithSignals(Options.RegisterSignalsForShutdown);
				m_Server->RegisterShutdownCallback(m_ShutdownCallback);

				AddThreadPoolMetrics(Options);

				if (!m_Server->Start(Options.GetTimeout(), Options.bBlocking))
				{
					return SetError(m_Server->CopyLastError()); // already logged
				}

				return true;
			}
#endif

		case CGI:
			{
				KLog::getInstance().SetMode(KLog::SERVER);
				kDebug (3, "normal CGI request...");

				KCGIInStream CGI(KIn);
				if (!Options.KLogHeader.empty())
				{
					CGI.AddCGIVar(KCGIInStream::ConvertHTTPHeaderNameToCGIVar(Options.KLogHeader), Options.KLogHeader);
				}

				for (const auto& sCGIHeader : Options.AdditionalCGIHeaders)
				{
					if (!sCGIHeader.empty())
					{
						CGI.AddCGIVar(KCGIInStream::ConvertHTTPHeaderNameToCGIVar(KStringView(sCGIHeader)), sCGIHeader);
					}
				}

				KStream Stream(CGI, KOut);
				switch (Options.CGIStyle)
				{
					case Options::CGIHeaders::Auto:
						Options.Out = IsNPHScript() ? KRESTServer::NPH : KRESTServer::CGI;
						break;
					case Options::CGIHeaders::Parsed:
						Options.Out = KRESTServer::CGI;
						break;
					case Options::CGIHeaders::NPH:
						Options.Out = KRESTServer::NPH;
						break;
				}
				Options.iMaxKeepaliveRounds = 1; // no keepalive in CGI mode..

				RealExecute(Options,
							Routes,
							Stream,
							kGetEnv(KCGIInStream::REMOTE_ADDR),
							url::KProtocol(kGetEnv(KCGIInStream::SERVER_PORT)), // TODO check for this conversion
							kGetEnv(KCGIInStream::SERVER_PROTOCOL).UInt16());

				return true; // we return true because the request was served
			}

		case FCGI:
			KLog::getInstance().SetMode(KLog::SERVER);
			return SetError("FCGI mode not yet supported");

		case LAMBDA:
			{
				KLog::getInstance().SetMode(KLog::SERVER);
				kDebug(3, "normal LAMBA request...");
				KLambdaInStream Lambda(KIn);
				KStream Stream(Lambda, KOut);

				Options.Out = KRESTServer::LAMBDA;
				Options.iMaxKeepaliveRounds = 1; // no keepalive in Lambda mode..

				RealExecute(Options,
							Routes,
							Stream,
							"0.0.0.0",
							url::KProtocol::HTTP,
							0); // TODO get remote IP, proto, port from env var

				return true; // we return true because the request was served
			}

		case CLI:
			{
				KLog::getInstance().SetMode(KLog::CLI); // CLI mode is the default anyway..
				kDebug (2, "normal CLI request...");
				KStream Stream(KIn, KOut);

				Options.Out = KRESTServer::CLI;

				RealExecute(Options,
							Routes,
							Stream,
							kFirstNonEmpty(kGetEnv(KCGIInStream::REMOTE_ADDR), "127.0.0.1"),
							url::KProtocol::HTTP,
							0);

				return true; // we return true because the request was served
			}

		case SIMULATE_HTTP:
			// nothing to do here..
			return SetError ("please use Simulate() for SIMULATE_HTTP REST request type");
	}

	return true;

} // ExecuteRequest

//-----------------------------------------------------------------------------
bool KREST::ExecuteFromFile(const Options& Options, const KRESTRoutes& Routes, KOutStream& OutStream)
//-----------------------------------------------------------------------------
{
	kDebug (2, "...");

	switch (Options.Type)
	{
		case CGI:
			{
				kDebug(2, "simulated CGI request with input file: {}", Options.Simulate.sFilename);
				KInFile File(Options.Simulate.sFilename);
				KCGIInStream CGI(File);
				if (!Options.KLogHeader.empty())
				{
					CGI.AddCGIVar(KCGIInStream::ConvertHTTPHeaderNameToCGIVar(Options.KLogHeader), Options.KLogHeader);
				}

				for (const auto& sCGIHeader : Options.AdditionalCGIHeaders)
				{
					if (!sCGIHeader.empty())
					{
						CGI.AddCGIVar(KCGIInStream::ConvertHTTPHeaderNameToCGIVar(KStringView(sCGIHeader)), sCGIHeader);
					}
				}
				KStream Stream(CGI, OutStream);
				// the simulation runs the request through the CGI input path, but its
				// output is an HTTP framed response for a test harness - test baselines
				// of applications compare against exactly that
				Options.Out = KRESTServer::HTTP;
				RealExecute(Options,
							Routes,
							Stream,
							"127.0.0.1",
							url::KProtocol::HTTP,
							0);
				return true; // we return true because the request was served
			}

		case LAMBDA:
			{
				kDebug(2, "simulated Lambda request with input file: {}", Options.Simulate.sFilename);
				KInFile File(Options.Simulate.sFilename);
				KLambdaInStream Lambda(File);
				KStream Stream(Lambda, OutStream);
				Options.Out = KRESTServer::LAMBDA;
				RealExecute(Options,
							Routes,
							Stream,
							"127.0.0.1",
							url::KProtocol::HTTP,
							0);
				return true; // we return true because the request was served
			}

#ifdef DEKAF2_HAS_UNIX_SOCKETS
		case UNIX:
#endif
		case HTTP:
		case CLI:
			// nothing to do here..
			return SetError ("please use Execute() for HTTP or UNIX REST request types");

		case SIMULATE_HTTP:
			// nothing to do here..
			return SetError ("please use Simulate() for SIMULATE_HTTP request types");

		case UNDEFINED:
			return SetError ("undefined REST server mode");

		case FCGI:
			return SetError ("FCGI mode not yet supported");
	}

	return true;

} // ExecuteFromFile

//-----------------------------------------------------------------------------
bool KREST::IsNPHScript()
//-----------------------------------------------------------------------------
{
	auto sScript = kGetEnv(KCGIInStream::SCRIPT_FILENAME);

	if (sScript.empty())
	{
		sScript = kGetEnv(KCGIInStream::SCRIPT_NAME);
	}

	return kBasename(sScript).starts_with("nph-");

} // IsNPHScript

//-----------------------------------------------------------------------------
bool KREST::Simulate(const Options& Options, const KRESTRoutes& Routes, const KResource& API, KOutStream& OutStream)
//-----------------------------------------------------------------------------
{
	kDebug (2, "...");

	if (API.empty())
	{
		return SetError(kFormat("invalid request - no API selected"));
	}

	kDebug(2, "simulated CGI request: {}", API.Serialize());

	KHTTPMethod Method = Options.Simulate.Method;

	if (Method.empty())
	{
		Method = Options.Simulate.sBody.empty() ? KHTTPMethod::GET : KHTTPMethod::POST;
	}

	KString sHeaders;
	for (const auto& Header : Options.Simulate.AdditionalRequestHeaders)
	{
		kFormatAppend(sHeaders, "{}: {}\r\n", Header.first, Header.second);
	}

	KString sRequest;

	if (!Options.Simulate.sBody.empty())
	{
		sRequest = kFormat("{} {} HTTP/1.0\r\n"
						   "Host: localhost\r\n"
						   "User-Agent: {}\r\n"
						   "Connection: close\r\n"
						   "Content-Length: {}\r\n"
						   "{}"
						   "\r\n",
						   Method.Serialize(),
						   API.Serialize(),
						   CLI_SIM_AGENT,
						   Options.Simulate.sBody.size(),
						   sHeaders);

		sRequest += Options.Simulate.sBody;
	}
	else
	{
		sRequest = kFormat("{} {} HTTP/1.0\r\n"
						   "Host: localhost\r\n"
						   "User-Agent: {}\r\n"
						   "Connection: close\r\n"
						   "{}"
						   "\r\n",
						   Method.Serialize(),
						   API.Serialize(),
						   CLI_SIM_AGENT,
						   sHeaders);

	}

	KInStringStream String(sRequest);
	KStream Stream(String, OutStream);
	Options.Out = KRESTServer::HTTP;
	return RealExecute(Options,
					   Routes,
					   Stream,
					   "127.0.0.1",
					   url::KProtocol::HTTP,
					   0);

} // Simulate

//-----------------------------------------------------------------------------
bool KREST::Execute(const Options& Options, const KRESTRoutes& Routes)
//-----------------------------------------------------------------------------
{
	kDebug (1, "...");

	switch (Options.Type)
	{
		default:
			if (DEKAF2_LIKELY(Options.Simulate.sFilename.empty()))
			{
				// execute real request
				return ExecuteRequest(Options, Routes);
			}
			else
			{
				// execute request from input file
				return ExecuteFromFile(Options, Routes);
			}

		case KREST::SIMULATE_HTTP:
			// simulate request from command line
			return Simulate(Options, Routes, Options.Simulate.API);

		case KREST::UNDEFINED:
			return SetError("no KREST server type defined");

	} // switch (xOptions.Type)

} // Execute

//-----------------------------------------------------------------------------
bool KREST::Good() const
//-----------------------------------------------------------------------------
{
	return !HasError();

} // Good

//-----------------------------------------------------------------------------
void KREST::AddThreadPoolMetrics(const Options& Options)
//-----------------------------------------------------------------------------
{
	if (!Options.Metrics || m_Metrics)
	{
		return;
	}

	KString sName = Options.sServername.empty() ? KString("rest") : Options.sServername;

	if (KMetricsCollectors::AddThreadPool(Options.Metrics->GetMetrics(), sName, [this]() { return GetDiagnostics(); }))
	{
		m_Metrics      = Options.Metrics;
		m_sMetricsPool = std::move(sName);
	}

} // AddThreadPoolMetrics

//-----------------------------------------------------------------------------
KThreadPool::Diagnostics KREST::GetDiagnostics() const
//-----------------------------------------------------------------------------
{
	return m_Server ? m_Server->GetDiagnostics() : KThreadPool::Diagnostics{};

} // GetDiagnostics

//-----------------------------------------------------------------------------
KTLSContext* KREST::GetTLSContext()
//-----------------------------------------------------------------------------
{
	return m_Server ? m_Server->GetTLSContext() : nullptr;

} // GetTLSContext

//-----------------------------------------------------------------------------
uint16_t KREST::GetPort() const
//-----------------------------------------------------------------------------
{
	return m_Server ? m_Server->GetPort() : 0;

} // GetPort

//-----------------------------------------------------------------------------
void KREST::RegisterShutdownCallback(KThreadPool::ShutdownCallback callback)
//-----------------------------------------------------------------------------
{
	m_ShutdownCallback = std::move(callback);

	if (m_Server)
	{
	   m_Server->RegisterShutdownCallback(m_ShutdownCallback);
	}

} // RegisterShutdownCallback

#ifdef DEKAF2_REPEAT_CONSTEXPR_VARIABLE
constexpr KStringViewZ KREST::CLI_SIM_AGENT;
#endif

DEKAF2_NAMESPACE_END
