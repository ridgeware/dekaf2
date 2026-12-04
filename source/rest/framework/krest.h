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

#pragma once

#include <dekaf2/rest/framework/krestserver.h>
#include <dekaf2/net/tcp/ktcpserver.h>
#include <dekaf2/net/util/kpoll.h>
#include <dekaf2/http/websocket/kwebsocket.h>
#include <dekaf2/rest/limits/kconnectionlimiter.h>
#include <dekaf2/web/acme/kacmeclient.h>
#include <dekaf2/core/errors/kerror.h>
#include <csignal>

/// @file krest.h
/// HTTP REST service implementation

DEKAF2_NAMESPACE_BEGIN

/// @addtogroup rest_framework
/// @{

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// HTTP REST service implementation. Provides a thread-per-connection server with configurable
/// timeouts, keep-alive limits, request body size limits, per-IP rate limiting (SetRateLimit),
/// and per-IP concurrent connection limiting (SetConnectionLimit).
/// @note For production deployments exposed to untrusted networks, consider placing
/// a reverse proxy (e.g. caddy, nginx, HAProxy) in front of this server for additional
/// Slowloris/slow-read protection (header read deadlines, minimum data rate enforcement).
class DEKAF2_PUBLIC KREST : public KErrorBase
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{

//----------
public:
//----------

	KREST() = default;
	~KREST();

	static constexpr KStringViewZ CLI_SIM_AGENT {"cli sim agent"};

	enum ServerType { UNDEFINED, HTTP, CGI, FCGI, LAMBDA, CLI, SIMULATE_HTTP
#ifdef DEKAF2_HAS_UNIX_SOCKETS
	                  , UNIX
#endif
	                };

	//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
	/// Options for simulation mode
	struct SimulationParms
	//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
	{
		/// filename to read HTTP request from
		KString sFilename;
		/// API to call
		KResource API;
		/// HTTP method to use
		KHTTPMethod Method;
		/// Post body if not read from file
		KString sBody;
		/// Additional request headers
		KHTTPRequestHeaders::KHeaderMap AdditionalRequestHeaders;

	}; // SimulationParms

	//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
	/// define options for the REST service
	struct Options : public KRESTServer::Options
	//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
	{
		/// Server type (UNDEFINED, HTTP, CGI, FCGI, LAMBDA, CLI, SIMULATE_HTTP, UNIX)
		ServerType Type { UNDEFINED };
		/// additional request-header names that, in CGI mode, should be read from
		/// their HTTP_* environment variables. dekaf2 otherwise reconstructs only a
		/// well-known subset of headers from the CGI environment, so register any
		/// custom header your handlers rely on here, e.g. "X-BLC-Session".
		std::vector<KString> AdditionalCGIHeaders;
		/// how a CGI returns its response head. Parsed: a Status: header field, the web
		/// server builds the status line and frames the body (RFC 3875, the only form
		/// nginx and lighttpd know). NPH: a complete HTTP response the web server passes
		/// through unparsed. Auto (the default) follows the web server's own rule, see
		/// IsNPHScript()
		enum class CGIHeaders : uint8_t { Auto, Parsed, NPH };
		CGIHeaders CGIStyle { CGIHeaders::Auto };
		/// listen port - 0 (the default) lets the OS pick a free port, which
		/// GetPort() reports after Execute()
		uint16_t iPort { 0 };
		/// optional address to bind the listening socket to, e.g. "127.0.0.1" or
		/// "10.0.0.5". Empty (the default) binds to all interfaces. An invalid
		/// address fails the server start
		KString sBindAddress;
		/// max worker threads (default 50). One connection uses one worker thread.
		/// If there are no idle worker threads, the connection request is put in an rx wait queue.
		uint16_t iMaxConnections { 50 };
		/// Growth policy for creation of new worker threads
		KThreadPool::GrowthPolicy Growth { KThreadPool::PrestartSome };
		/// Shrink policy for removal of idle worker threads
		KThreadPool::ShrinkPolicy Shrink { KThreadPool::ShrinkSome };
		/// number of worker threads for the websocket event server (connections that were
		/// upgraded and not kept in their own thread). 0 (default) runs the websocket handlers
		/// inline in the single websocket I/O thread (a slow handler then blocks all websockets);
		/// a value > 0 dispatches handlers to that many worker threads
		std::size_t iWebSocketWorkerThreads { 0 };
		/// max number of websocket connections being written to concurrently (0 = unlimited).
		/// Outbound flushes share the worker pool but run under a capped work-class tag, so slow
		/// consumers cannot starve the readers. Only relevant with iWebSocketWorkerThreads > 0.
		std::size_t iWebSocketMaxConcurrentWrites { 0 };
		/// DEPRECATED - use Timeout. Timeout in seconds (default 5). A value other than the
		/// default is used instead of Timeout, if Timeout is left on its default
		uint16_t iTimeout { 5 };
		/// timeout of each read and write of a connection (default 5 seconds) - also the write
		/// timeout of the websocket server. Read it with GetTimeout(), which takes the
		/// deprecated iTimeout into account
		KDuration Timeout { chrono::seconds(5) };
		/// stream options to apply to accepted connections, e.g. keepalive and drop
		/// timeout from KStreamOptions::SetDeadPeerDetection()
		KStreamOptions StreamOptions;
		/// signals that will shutdown the server (default SIGINT, SIGTERM)
		std::vector<int> RegisterSignalsForShutdown { SIGINT, SIGTERM };
#ifdef DEKAF2_HAS_UNIX_SOCKETS
		/// unix socket file to listen
		KString sSocketFile;
#endif
		/// start as blocking server in same thread or unblocking in separate thread
		bool bBlocking { true };
		/// are the PEM cert and key and dh prime filenames (default) or buffers with the actual PEMs?
		bool bPEMsAreFilenames { true };
		/// if no cert or key are existing, nonetheless start TLS by generating one-time (ephemeral)
		/// self-signed cert and key? (You will have to override the warnings in browsers to use them)
		bool bCreateEphemeralCert { true };
		/// if an ephemeral cert has been created, should it be written to disk to persist it?
		/// path will be "~/.config/{{program name}}/tls/cert.pem" - this path will also be searched
		/// next time if no other cert has been given, and automatically loaded
		bool bStoreEphemeralCert { true };
		/// the PEM certificate
		KString sCert;
		/// the PEM private key
		KString sKey;
		/// the password (if any) needed to decode sCert and sKey
		KString sTLSPassword;
		/// the primes used for non-elliptic-curve Diffie-Hellman perfect forward secrecy key exchange (.pem format)
		/// (leave empty to use elliptic curve DHE only)
		KString sDHPrimes;
		/// allowed cipher suites, colon separated - you are allowed to mix TLS 1.2 and 1.3
		/// suites, they will be applied as matching (refer to the OpenSSL documentation).
		/// defaults to "PFS", which selects all suites with Perfect Forward Secrecy and GCM or POLY1305
		KString sAllowedCipherSuites { "PFS" };
		/// key exchange groups for TLS in preference order, colon separated (refer to
		/// KTLSContext::SetGroups()). Leave empty for the groups of the TLS library - a system
		/// configuration may have replaced those by a list of its own, e.g. the TLS policy of
		/// Amazon Linux 2023 by one without a hybrid group.
		/// With OpenSSL >= 3.5 the name "DEFAULT" selects the built-in list of the TLS library,
		/// which has the hybrid group X25519MLKEM768, whatever the system configuration says.
		/// An older TLS library refuses the name, and the server does not start.
		KString sTLSGroups;
		/// Policy for Subject Alternative Names in self-signed certificates.
		/// AllLocalNets includes all local non-loopback IPs (default), LocalhostOnly only
		/// includes localhost, Manual only uses explicitly added domains.
		SelfSignedCertSANPolicy SANPolicy { SelfSignedCertSANPolicy::AllLocalNets };
		/// Additional domain names or IP addresses to include in the self-signed
		/// certificate's SAN extension (e.g. "myserver.example.com" or "203.0.113.42")
		std::vector<KString> SANDomains;
		/// Domains for an automatically obtained and renewed TLS certificate via
		/// ACME with the tls-alpn-01 challenge - empty (the default) disables ACME.
		/// The server starts with its configured or self-signed cert and switches
		/// once the certificate is issued. Port 443 of the domains must reach this
		/// server. See KTCPServer::SetACME() and KAcmeManager.
		std::vector<KString> ACMEDomains;
		/// the ACME account contact, e.g. "mailto:admin@example.com"
		KString sACMEContact;
		/// the ACME directory URL, empty = Let's Encrypt production
		KString sACMEDirectoryURL;
		/// storage directory for the ACME account key and certificate, empty = default
		KString sACMEStorage;
		/// verify the ACME directory endpoint's CA - disable for test servers
		/// like Pebble with their own test CA
		bool bACMEVerifyTLS { true };
		/// the type of newly created ACME account and certificate keys, default RSA.
		/// A stored account key keeps the type it was created with, and a stored
		/// certificate stays in use until its renewal.
		KAcmeClient::KeyType ACMEKeys { KAcmeClient::KeyType::RSA };
		/// key length for newly created RSA keys of ACME
		uint16_t iACMEKeyLength { 2048 };
		/// the curve for newly created EC keys of ACME, default P-256. Not every CA takes
		/// every curve: Let's Encrypt takes keys on P-256 and P-384, none on P-521.
		KECKey::Curve ACMECurve { KECKey::Curve::P256 };
		/// do we want to poll connections for disconnects?
		bool bPollForDisconnect { false };
		/// additional callback function to call in case of disconnect, argument is the thread ID
		std::function<void(std::size_t)> DisconnectCallback;
		/// Parameters controling the simulation mode
		SimulationParms Simulate;
		/// Connection limiter shared across all connections. Set to a non-null shared_ptr
		/// with a configured KConnectionLimiter to enable per-IP connection throttling.
		/// When null (the default), connection limiting is completely disabled with zero overhead.
		std::shared_ptr<KConnectionLimiter> ConnectionLimiter;
		/// Enable per-IP concurrent connection limiting.
		/// @param iMaxConnectionsPerKey maximum concurrent connections per client IP
		/// @code
		/// .SetConnectionLimit(10);  // max 10 concurrent connections per IP
		/// @endcode
		void SetConnectionLimit(uint16_t iMaxConnectionsPerKey);
		/// the timeout that applies: the deprecated iTimeout if it was changed from its
		/// default (and Timeout wasn't), else Timeout
		DEKAF2_NODISCARD
		KDuration GetTimeout() const;

	}; // Options

	/// handle one REST request, or start REST server in HTTP and UNIX modes
	bool ExecuteRequest(const Options& Options, const KRESTRoutes& Routes);
	/// handle one REST request, read input from file, output to OutStream
	bool ExecuteFromFile(const Options& Options, const KRESTRoutes& Routes, KOutStream& OutStream = KOut);
	/// simulate one REST request in HTTP/CGI mode, call API, output to OutStream
	bool Simulate(const Options& Options, const KRESTRoutes& Routes, const KResource& API, KOutStream& OutStream = KOut);
	/// returns true if the web server runs this CGI as NPH (non-parsed headers). Apache
	/// decides that by the script path alone: a basename starting with "nph-" - the
	/// path as configured, so a symlink named nph-xyz.cgi to some other binary counts
	/// (SCRIPT_FILENAME, or SCRIPT_NAME if that is not set)
	static bool IsNPHScript();
	/// call either of the three other execution methods depending on Options.Type and sFilenameOrSimulation
	bool Execute(const Options& Options, const KRESTRoutes& Routes);
	/// returns true if no error
	DEKAF2_NODISCARD
	bool Good() const;
	/// returns the event server. It sends events (server-sent events) to the connections of the routes that
	/// called KRESTServer::SubscribeToEvents(). Set its options before Execute().
	DEKAF2_NODISCARD
	KServerSentEventServer& GetEventServer() { return m_EventServer; }
	/// get diagnostics when running with a TCP server
	DEKAF2_NODISCARD
	KThreadPool::Diagnostics GetDiagnostics() const;
	/// Returns the TLS context of a running HTTP server started with Execute(),
	/// e.g. to configure SNI dispatch or attach an ACME manager. Returns nullptr
	/// before Execute(), for non-TLS servers, and for non-server modes.
	DEKAF2_NODISCARD
	KTLSContext* GetTLSContext();
	/// Returns the port a HTTP server started with Execute() is listening on,
	/// which is the one picked by the OS when Options.iPort was 0. Returns 0
	/// before Execute(), for unix sockets, and for non-server modes.
	DEKAF2_NODISCARD
	uint16_t GetPort() const;
	/// Shall we log the shutdown in TCP server mode?
	/// @param callback callback function called at each shutdown thread with some diagnostics
	void RegisterShutdownCallback(KThreadPool::ShutdownCallback callback);
	/// will wait until server termination,
	/// @returns the result of the server operation (0 for no error)
	int GetResult();
	/// will wait until server termination,
	/// @returns the result of the server operation (0 for no error)
	int Wait() { return GetResult(); }

//----------
protected:
//----------

	bool RealExecute(const Options& Options, const KRESTRoutes& Routes, KStream& Stream, KStringView sRemoteIP, url::KProtocol Proto, uint16_t iPort);

//----------
private:
//----------

	//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
	class DEKAF2_PRIVATE RESTServer : public KTCPServer
	//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
	{

	//----------
	public:
	//----------

		//-----------------------------------------------------------------------------
		template<typename... Args>
		RESTServer(const KREST::Options& Options,
				   const KRESTRoutes& Routes,
				   KSocketWatch& SocketWatch,
				   KWebSocketServer& WebSocketServer,
				   KServerSentEventServer& EventServer,
				   Args&&... args)
		//-----------------------------------------------------------------------------
			: KTCPServer        (std::forward<Args>(args)...)
			, m_Options         (Options)
			, m_Routes          (Routes)
			, m_SocketWatch     (SocketWatch)
			, m_WebSocketServer (WebSocketServer)
			, m_EventServer     (EventServer)
		{
		}

		//-----------------------------------------------------------------------------
		~RESTServer()
		//-----------------------------------------------------------------------------
		{
			// the sessions use the members of this class
			Stop();
		}

		//-----------------------------------------------------------------------------
		void Session (std::unique_ptr<KIOStreamSocket>& Stream) override final;
		//-----------------------------------------------------------------------------

	//----------
	protected:
	//----------

		const KREST::Options&   m_Options;
		const KRESTRoutes&      m_Routes;
		KSocketWatch&           m_SocketWatch;
		KWebSocketServer&       m_WebSocketServer;
		KServerSentEventServer& m_EventServer;

	}; // RESTServer

	/// add the thread pool of the server to the metrics of the options, if they are set
	void AddThreadPoolMetrics(const Options& Options);

	std::unique_ptr<RESTServer>       m_Server;
	std::shared_ptr<KRESTMetrics>     m_Metrics;        // set while the thread pool of the server is in the metrics
	KString                           m_sMetricsPool;   // its name there
	KThreadPool::ShutdownCallback     m_ShutdownCallback;
	std::unique_ptr<KSocketWatch>     m_SocketWatch;
	std::unique_ptr<KWebSocketServer> m_WebSocketServer;
	KServerSentEventServer            m_EventServer;

}; // KREST


/// @}

DEKAF2_NAMESPACE_END

namespace DEKAF2_FORMAT_NAMESPACE
{

template <>
struct formatter<DEKAF2_PREFIX KREST::ServerType> : formatter<string_view>
{
	template <typename FormatContext>
	auto format(const DEKAF2_PREFIX KREST::ServerType& ServerType, FormatContext& ctx) const
	{
		string_view sType;
		switch (ServerType)
		{
			case dekaf2::KREST::UNDEFINED:     sType = "undefined";     break;
			case dekaf2::KREST::HTTP:          sType = "http";          break;
			case dekaf2::KREST::CGI:           sType = "cgi";           break;
			case dekaf2::KREST::FCGI:          sType = "fcgi";          break;
			case dekaf2::KREST::LAMBDA:        sType = "lambda";        break;
			case dekaf2::KREST::CLI:           sType = "cli";           break;
			case dekaf2::KREST::SIMULATE_HTTP: sType = "simulate http"; break;
#ifdef DEKAF2_HAS_UNIX_SOCKETS
			case dekaf2::KREST::UNIX:          sType = "socket";        break;
#endif
		}
		return formatter<string_view>::format(sType, ctx);
	}
};

} // end of namespace DEKAF2_FORMAT_NAMESPACE
