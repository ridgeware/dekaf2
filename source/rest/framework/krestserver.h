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

#include <dekaf2/http/server/khttpserver.h>
#include <dekaf2/rest/framework/krestroute.h>
#include <dekaf2/core/strings/kstring.h>
#include <dekaf2/core/strings/kstringview.h>
#include <dekaf2/data/json/kjson.h>
#include <dekaf2/data/xml/kxml.h>
#include <dekaf2/time/duration/kduration.h>
#include <dekaf2/crypto/auth/kopenid.h>
#include <dekaf2/system/filesystem/kfilesystem.h>
#include <dekaf2/net/util/kpoll.h>
#include <dekaf2/http/server/khttplog.h>
#include <dekaf2/http/websocket/kwebsocket.h>
#include <dekaf2/http/protocol/kserversentevent.h>
#include <dekaf2/http/server/kserversenteventserver.h>
#include <dekaf2/core/logging/ktracecontext.h>
#include <dekaf2/net/address/kipnetwork.h>
#include <dekaf2/rest/limits/kratelimiter.h>
#include <atomic>
#include <utility>
#include <vector>
#include <memory>
#include <limits>
#include <map>

/// @file krestserver.h
/// HTTP REST server implementation

DEKAF2_NAMESPACE_BEGIN

/// @addtogroup rest_framework
/// @{

//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// HTTP REST server with JSON, XML, or plain input / output
class DEKAF2_PUBLIC KRESTServer : public KHTTPServer
//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{

//------
public:
//------

	enum Timer
	{
		RECEIVE   = 0,
		ROUTE     = 1,
		PARSE     = 2,
		PROCESS   = 3,
		SERIALIZE = 4,
		SEND      = 5
	};

	struct TimerLabel
	{
		Timer       Value;
		KStringView sLabel;
	};

	static constexpr std::array<TimerLabel, SEND + 1> Timers
	{{
		{ RECEIVE   , "rx"        },
		{ ROUTE     , "route"     },
		{ PARSE     , "parse"     },
		{ PROCESS   , "process"   },
		{ SERIALIZE , "serialize" },
		{ SEND      , "tx"        }
	}};

	enum OutputType
	{
		HTTP,     ///< speak HTTP on a connection we own
		CGI,      ///< CGI with parsed headers (RFC 3875): a Status: header field instead of the status line, no connection headers, no chunking or compression - the web server builds the status line and frames the body. It owns the client connection, so no interim responses and no protocol upgrades
		NPH,      ///< NPH CGI (non-parsed headers): a complete HTTP response, which the web server passes through unparsed. It still owns the client connection, so no interim responses and no protocol upgrades
		LAMBDA,   ///< AWS specific
		CLI       ///< console type output for testing
	};

	//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
	/// Options for the KRESTServer class
	struct Options
	//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
	{
		enum AUTH_LEVEL
		{
			ALLOW_ALL,
			ALLOW_ALL_WITH_AUTH_HEADER,
			VERIFY_AUTH_HEADER
		};

		/// how to name the worker thread while a request executes (from route resolution
		/// to the end of the response), to show the current work of a thread in debugging
		/// tools like ps, top, or gdb, and in klog's thread column. Only threads that
		/// already carry a name are renamed (pool workers), never the caller's own thread
		/// (CGI, CLI, or blocking modes).
		/// CAUTION: thread names are visible to ALL local users of a host, not only to
		/// this process - RouteName therefore exposes the API's route structure, which
		/// may assist reconnaissance. Route templates never contain request data, though.
		enum class ThreadNameMode : uint8_t
		{
			None,        ///< keep the pool worker name (default)
			RouteIndex,  ///< append the route's registration index to the worker name, e.g. "rest:7#42" - reveals no API details, resolvable through own klog output
			RouteStart,  ///< use the route template cut at its first parameter or wildcard, e.g. "/user" for "/user/:id" - ambiguous between routes sharing a prefix, but reveals neither parameter names nor the route structure
			RouteName    ///< use the full route template, e.g. "/user/:id" - reveals the API's route structure to all local users
		};

		/// whether requests get a trace context (see KTraceContext): KLog writes its trace id into
		/// the log lines of the request, and the access log into its line of the request
		enum class TraceMode : uint8_t
		{
			Off,         ///< no trace context (default)
			Start,       ///< every request starts a new trace, the header traceparent is ignored
			Continue     ///< a request from an address in TraceSources continues the trace of its header
			             ///< traceparent, every other request starts a new trace
		};

		/// Add one header to the list of fixed additional headers
		/// @param Header the KHTTPHeader to add
		/// @param sValue the value for the header
		void AddHeader(KHTTPHeader Header, KString sValue);
		/// Add comma separated list of proxies to the list of trusted proxies
		/// @param sProxies the comma separated IP addresses of trusted proxies (+ /prefix if a whole subnet is to be added)
		/// @code
		/// .AddTrustedProxies("192.168.1.100");
		/// .AddTrustedProxies("192.168.1.100,10.10.12.118,fc00:ad23:fe54::9921:1843");
		/// .AddTrustedProxies("192.168.1.0/24,10.10.12.0,fc00:ad23:fe54::9921:0000/112");
		/// @endcode
		void AddTrustedProxies(KStringView sProxies);
		/// Add comma separated addresses to the sources of trace contexts, see TraceSources
		/// @param sSources the comma separated IP addresses (+ /prefix for a whole subnet)
		void AddTraceSources(KStringView sSources);
		/// Enable per-IP rate limiting with a token bucket algorithm.
		/// @param dRequestsPerSecond maximum sustained request rate per client IP
		/// @param iBurstSize maximum burst capacity (number of requests). Must be >= 1.
		/// @code
		/// .SetRateLimit(10.0, 20);  // 10 req/s sustained, burst of 20
		/// .SetRateLimit(100.0);     // 100 req/s, default burst of 10
		/// @endcode
		void SetRateLimit(double dRequestsPerSecond, uint16_t iBurstSize = 10);
		/// Keep metrics of the requests: counts by route, method and class of the status,
		/// durations, sizes, and the requests in flight - see KRESTMetrics for their names.
		/// Add a route that calls KRESTServer::ServeMetrics() to read them, and protect it:
		/// the metrics tell the routes of the server and their load.
		/// @param Registry the registry that takes the metrics, or null for a new one
		/// @param bPhases also measure the phases of every request (rx, route, parse, process,
		/// serialize, tx) and keep their times
		/// @code
		/// auto Registry = std::make_shared<KMetrics>();
		/// Settings.SetMetrics(Registry);
		/// Routes.AddRoute("/metrics").Get([](KRESTServer& HTTP) { HTTP.ServeMetrics(); });
		/// @endcode
		void SetMetrics(std::shared_ptr<KMetrics> Registry = nullptr, bool bPhases = false);
		/// Configure the KHTTPLog object with its Open() method
		KHTTPLog Logger;
		/// Fixed route prefix
		KString sBaseRoute;
		/// If non-empty creates a header with the given name and the milliseconds needed for execution
		KHTTPHeader TimerHeader;
		/// File to record requests into - filename may not change during execution
		KString sRecordFile;
		/// Fixed additional headers - added after the defaults Content-Type: application/json
		/// and X-Content-Type-Options: nosniff, which a route handler may still overwrite
		KHTTPHeaders::KHeaderMap ResponseHeaders;
		/// Valid authentication instances for user verification
		KOpenIDProviderList Authenticators;
		/// If non-empty, check that SSO token authorizes one of the given scopes (comma separated list)
		KString sAuthScope;
		/// If non-empty, require the bearer token's "aud" claim to contain this value
		/// (the resource server's expected audience, e.g. its client_id). Empty (the
		/// default) imposes no audience check.
		KString sAuthAudience;
		/// tolerated difference between the clocks of this server and of the token issuer
		/// when checking the validity period ("nbf" and "exp") of a bearer token
		KDuration AuthClockLeeway { chrono::seconds(5) };
		/// Allow KLog profiling triggered by a KLOG header? Any client that knows the header
		/// name can then switch on debug output for its own requests and receive it in the
		/// response - choose an unguessable name and use it only in trusted networks
		KHTTPHeader KLogHeader;
		/// Server name for this instance, will be used in diagnostic output
		KString sServername;
		/// Set a callback function that will receive references to this instance and the TimeKeepers
		/// after termination of one request
		std::function<void(const KRESTServer&, const KDurations&)> TimingCallback;
		/// Set an authentication callback function that will be called after route matching, but before SSO and before route callbacks.
		/// The flag KRESTRoute::Options::GENERIC_AUTH must be set for the route for this callback being called.
		/// Could be used e.g. for additional authentication, like basic. May throw to abort processing.
		/// Returned string will be stored as the authenticated user's name.
		std::function<KString(KRESTServer&)> AuthCallback;
		/// Set a function that will be called in case of a failed authentication attempt, e.g. to force a redirect to a login page
		std::function<void(KRESTServer&)> FailedAuthCallback;
		/// Set a general purpose callback function that will be called before route matching, and before route callbacks.
		/// Could be used e.g. for additional authentication, like basic, or special routing needs. May throw to abort processing.
		std::function<void(KRESTServer&)> PreRouteCallback;
		/// Set a general purpose callback function that will be called after route matching, and before route callbacks.
		/// Could be used e.g. for additional authentication, like basic. May throw to abort calling the route's callback.
		std::function<void(KRESTServer&)> PostRouteCallback;
		/// Set a list of proxies by address that are trusted by this server, defaults to empty list -
		/// if not empty this overrides any iTrustedProxyCount setting.
		/// See also AddTrustedProxies() method
		std::vector<KIPNetwork> TrustedProxies;
		/// Set count of trusted proxies in front of this server, defaults to 0 - better use the TrustedProxies list to give
		/// trust to proxies by their IP address
		uint16_t iTrustedProxyCount { 0 };
		/// DoS prevention - max rounds in keep-alive (default 50) - actually, this doesn't help much against DoS, and for some
		/// protocols it may be benficial to set this value much higher (streaming e.g.). But 50 seems already a good compromise.
		mutable uint16_t iMaxKeepaliveRounds { 50 };
		/// How long a new connection may wait for its first request - zero (the default) waits
		/// as long as for any read, the socket timeout (KREST::Options::Timeout). For a TLS
		/// connection the handshake counts into this time. A connection that is opened ahead of
		/// its request (preconnects of browsers, connection pools) or that never sends one holds
		/// a worker thread while it waits, and a short value gives the thread back early. Clients
		/// do not repeat a request that fails on a new connection, so the value should leave
		/// room for slow networks. Once the first bytes of the request arrived, reading the
		/// rest of it gets the socket timeout.
		KDuration FirstRequestTimeout { KDuration::zero() };
		/// How long an idle keep-alive connection may wait for its next request - zero (the
		/// default) waits as long as for any read, the socket timeout (KREST::Options::Timeout).
		/// The first request of a connection waits for FirstRequestTimeout. An idle connection
		/// holds a worker thread while it waits: behind a reverse proxy, which opens a connection
		/// per concurrent request and keeps it open afterwards, a short value gives the threads
		/// back early. The proxy's idle timeout for its upstream connections should then be
		/// shorter still, or it may send a request on a connection this server is just closing.
		KDuration KeepAliveTimeout { KDuration::zero() };
		/// Which of the three output formats HTTP, LAMBDA, CLI (default HTTP) ?
		mutable OutputType Out { HTTP };
		/// Which authentication level: ALLOW_ALL, ALLOW_ALL_WITH_AUTH_HEADER, VERIFY_AUTH_HEADER ? (default = ALLOW_ALL)
		AUTH_LEVEL AuthLevel { ALLOW_ALL };
		/// Shall we record into the sRecordFile? Value is expected to change during execution (could be made an atomic, but we don't care for a few missing records)
		bool bRecordRequest { false };
		/// Shall we throw if the request body contains invalid JSON? (default = false)
		bool bThrowIfInvalidJson { false };
		/// If no route found, shall we check if that happened because of a wrong request method? (This requires a second, more costly
		/// scan of the route table just to change the error message slightly) (default = true)
		bool bCheckForWrongMethod { true };
		/// Whenever this value is set to false, the REST server will respond all requests with a HTTP 503 SERVICE UNAVAILABLE
		/// (default = true)
		bool bServiceIsReady { true };
		/// Allow output compression if the MIME type is compressible (default = true)
		bool bAllowCompression { true };
		/// Show timer header in microseconds (default false = milliseconds)
		bool bMicrosecondTimerHeader { false };
		/// Force pretty printing in release builds, too?
		bool bPrettyPrint { false };
		/// Serialize a json.tx that a route handler set to an empty array or object
		/// as [] or {} body? (default = true). When false, an empty json.tx produces
		/// no body at all, like a never touched (null) json.tx
		bool bEmitEmptyJsonContainers { true };
		/// Name the worker thread after the executed route? (default = None, see ThreadNameMode)
		ThreadNameMode ThreadName { ThreadNameMode::None };
		/// Give requests a trace context? (default = Off, see TraceMode)
		TraceMode Trace { TraceMode::Off };
		/// With TraceMode::Continue, the addresses whose header traceparent is taken. The address of the
		/// client counts as GetRemoteIP() has it: behind trusted proxies (TrustedProxies) the client
		/// that they confirm, else the direct peer of the connection. Every address is 0.0.0.0/0 and
		/// ::/0. See also AddTraceSources().
		std::vector<KIPNetwork> TraceSources;
		/// Maximum request body size in bytes (default 256 MB). Set to 0 for unlimited.
		/// Can be overridden per route with KRESTRoute::iMaxRequestBodySize.
		std::size_t iMaxRequestBodySize { 256 * 1024 * 1024 };
		/// Limits for the headers of received requests: length of one field, number of
		/// fields, and size of the header block (default KHTTPHeaders::DefaultRequestLimits:
		/// 8 KiB, 500, 64 KiB). A request above a limit is answered with 431. Set a
		/// value to 0 for unlimited. See @ref http_header_limits "HTTP Header Limits".
		KHTTPHeaders::Limits RequestHeaderLimits { KHTTPHeaders::DefaultRequestLimits };
		/// Rate limiter shared across all connections. Set to a non-null shared_ptr
		/// with a configured KRateLimiter to enable per-IP request throttling.
		/// When null (the default), rate limiting is completely disabled with zero overhead.
		std::shared_ptr<KRateLimiter> RateLimiter;
		/// The metrics of the requests, shared across all connections, see SetMetrics().
		/// When null (the default), no metrics are kept.
		std::shared_ptr<KRESTMetrics> Metrics;
		/// Policy for the permessage-deflate (RFC 7692) websocket extension. Disabled by default
		/// (WebSocketDeflate.bEnable == false). Set WebSocketDeflate.bEnable = true to accept client
		/// offers; set bServerNoContextTakeover/bClientNoContextTakeover to cap per-connection memory.
		KWebSocketPMCE::ServerConfig WebSocketDeflate { false };

	}; // Options

	/// get the KRESTRoutes object used for routing
	const KRESTRoutes& GetRoutes() const { return m_Routes; }
	/// get the current set of Options
	const Options& GetOptions() const { return m_Options; };

	//-----------------------------------------------------------------------------
	/// @param Routes the KRESTRoutes object with all routing callbacks
	/// @param Options the options for the KRESTServer
	KRESTServer(const KRESTRoutes& Routes,
				const Options&     Options);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// @param Stream the input/output stream
	/// @param sRemoteEndpoint IP address of the direct connection
	/// @param Proto the protocol scheme used for the direct connection
	/// @param iPort the port number for the direct connection's endpoint
	/// @param Routes the KRESTRoutes object with all routing callbacks
	/// @param Options the options for the KRESTServer
	KRESTServer(KStream&           Stream,
				KStringView        sRemoteEndpoint,
				url::KProtocol     Proto,
				uint16_t           iPort,
				const KRESTRoutes& Routes,
				const Options&     Options);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// handler for one request
	/// @return true on success, false in case of error
	bool Execute();
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// get one query parm value and throw when the value contains possible injection attempts: single, double, backtick and backslash
	/// @param sKey the name of the requested query parm
	/// @return the value for the requested query parm
	DEKAF2_NODISCARD
	const KString& GetQueryParmSafe (KStringView sKey) const;
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// get one query parm value and throw when the value contains possible injection attempts: single, double, backtick and backslash
	/// @param sKey the name of the requested query parm
	/// @param sDefault the default return value if there is no value for the key
	/// @return the value for the requested query parm
	DEKAF2_NODISCARD
	KString GetQueryParmSafe (KStringView sKey, KStringView sDefault) const;
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// get the content body of a POST or PUT request, only guaranteed to be successful for routes of types
	/// NOREAD, PLAIN and WWWFORM type
	DEKAF2_NODISCARD
	const KString& GetRequestBody() const;
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// set success status code and corresponding default status string - for errors throw a KHTTPError..
	/// @param iCode a HTTP success status code
	void SetStatus(uint16_t iCode, KStringView sOptionalStatusString = KStringView{});
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// set file to output (mutually exclusive to other output types)
	/// @param sFile the filename of the file to output
	/// @param bAllowCompression set to false to suppress transfer compression for this response (e.g. for already-compressed formats like DMG, ZIP, …)
	/// @param bCheckMIMEType if true, derive the Content-Type from the file extension via KMIME::ByExtension() and set it on the response, overriding the default application/json. Leave false (the default) when the caller sets the Content-Type explicitly or when the webserver catch-all has already done so, to avoid a redundant MIME lookup.
	/// @param bAllowRanges if true, announce with the header Accept-Ranges that parts of the file can be requested, and answer the Range header of a GET request with the first requested range: status 206, a Content-Range header, and no transfer compression. Throws a KHTTPError with status 416 for ranges that are not valid or that the file cannot satisfy. An If-Range header of the request is compared with the Last-Modified and ETag headers of the response, set them before this call. After the call, Response.GetStatusCode() tells whether the response is a partial one.
	/// @return true if file exists and can be opened, false otherwise
	bool SetFileToOutput(KStringViewZ sFile, bool bAllowCompression = true, bool bCheckMIMEType = false, bool bAllowRanges = false);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// set stream to output (mutually exclusive to other output types)
	/// @param Stream an open stream to read from
	/// @param iContentLength the count of bytes to read, or npos for read until EOF (the default)
	/// @param bAllowCompression set to false to suppress transfer compression for this response (e.g. for already-compressed formats like DMG, ZIP, …)
	/// @return true if stream is good for reading, false otherwise
	bool SetStreamToOutput(std::unique_ptr<KInStream> Stream, std::size_t iContentLength = npos, bool bAllowCompression = true);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// Disable transfer compression for this response regardless of content type or
	/// global compression settings. Useful for already-compressed payloads (binary
	/// downloads, archives, …) where compressing again wastes CPU and - critically -
	/// forces chunked transfer encoding, which removes the Content-Length header and
	/// makes download-progress reporting impossible.
	/// The flag is reset after Output() so it does not affect subsequent keep-alive
	/// responses on the same connection.
	void DisableCompression()
	//-----------------------------------------------------------------------------
	{
		m_bResponseCompression = false;
	}
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// sets the expected Content Length to output - this is typically used for a HEAD
	/// request without real response result
	void SetContentLengthToOutput(std::size_t iContentLength)
	//-----------------------------------------------------------------------------
	{
		m_iContentLength = iContentLength;
	}

	//-----------------------------------------------------------------------------
	/// if content had been sent outside of the normal output framework tell
	/// the sent size for logging purposes
	void AddSentContentSize(std::size_t iSentContent)
	//-----------------------------------------------------------------------------
	{
		m_iTXBytes += iSentContent;
	}

	//-----------------------------------------------------------------------------
	/// set raw (non-json/non-xml) output
	/// @param sRaw the string to output
	void SetRawOutput(KString sRaw)
	//-----------------------------------------------------------------------------
	{
		m_sRawOutput = std::move(sRaw);
	}

	//-----------------------------------------------------------------------------
	/// add raw (non-json/non-xml) output to existing output
	/// @param sRaw the string to append to the existing raw output
	void AddRawOutput(KStringView sRaw)
	//-----------------------------------------------------------------------------
	{
		m_sRawOutput += sRaw;
	}

	//-----------------------------------------------------------------------------
	/// get raw (non-json) output as const ref
	DEKAF2_NODISCARD
	const KString& GetRawOutput()
	//-----------------------------------------------------------------------------
	{
		return m_sRawOutput;
	}

	//-----------------------------------------------------------------------------
	/// set output json["message"] string
	/// @param sMessage the message string
	void SetMessage(KString sMessage)
	//-----------------------------------------------------------------------------
	{
		m_sMessage = std::move(sMessage);
	}

	//-----------------------------------------------------------------------------
	/// @return the output json["message"] string
	DEKAF2_NODISCARD
	const KString& GetMessage() const
	//-----------------------------------------------------------------------------
	{
		return m_sMessage;
	}

	//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
	struct json_t
	//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
	{
		/// the json input object
		KJSON rx;
		/// the json output object
		KJSON tx;

		//-----------------------------------------------------------------------------
		/// reset rx and tx JSON
		void clear();
		//-----------------------------------------------------------------------------
	};

	//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
	struct xml_t
	//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
	{
		/// the xml input object
		KXML rx;
		/// the xml output object
		KXML tx;

		//-----------------------------------------------------------------------------
		/// reset rx and tx XML
		void clear();
		//-----------------------------------------------------------------------------
	};

	/// the json input/output object
	json_t json;
	/// the xml input/output object
	xml_t  xml;
	/// the selected KRESTRoute
	const KRESTRoute*  Route       { &s_EmptyRoute        };
	/// the incoming request with method and path
 	KRESTPath          RequestPath { KHTTPMethod::GET, "" };

	//-----------------------------------------------------------------------------
	/// get the JSON payload struct of the JWT auth token
	DEKAF2_NODISCARD
	const KJSON& GetAuthToken() const
	//-----------------------------------------------------------------------------
	{
		return m_AuthToken.Payload;
	}

	//-----------------------------------------------------------------------------
	/// check user's identity and access - throws if not permitted
	/// (normally called automatically for routes flagged with SSO)
	void VerifyAuthentication();
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// check user's identity and access - throws if not permitted
	/// (version to be manually called with JWT string received outside the HTTP AUTH header)
	void VerifyAuthentication(KStringView sAuthHeader);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// Get a temporary directory that is guaranteed to exist until this REST request is answered.
	/// All content and the directory will be removed after the REST connection got closed.
	/// @return a string with the path name of the temporary directory
	DEKAF2_NODISCARD
	const KString& GetTempDir()
	//-----------------------------------------------------------------------------
	{
		return m_TempDir.Name();
	}

	//-----------------------------------------------------------------------------
	/// Get a reference on a KTempDir instance that is guaranteed to exist until this REST request is answered.
	/// All content and the directory will be removed after the REST connection got closed.
	/// @return a string with the path name of the temporary directory
	DEKAF2_NODISCARD
	KTempDir& GetTempDirReference()
	//-----------------------------------------------------------------------------
	{
		return m_TempDir;
	}

	//-----------------------------------------------------------------------------
	/// Called from KPoll if connection was disconnected by the remote end
	void SetDisconnected();
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// @return true if the connection is disconnected
	DEKAF2_NODISCARD
	bool IsDisconnected();
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// Throws if the connection is disconnected
	void ThrowIfDisconnected();
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// Serialize output with indents or condensed - to be called inside route handlers to set their output format
	/// @param bYesNo if true, output json/xml with indents, if false output condensed (default in non-debug code)
	void PrettyPrint(bool bYesNo);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// @return the length in bytes of the request body
	DEKAF2_NODISCARD
	std::size_t GetRequestBodyLength() const
	//-----------------------------------------------------------------------------
	{
		return m_iRequestBodyLength;
	}

	//-----------------------------------------------------------------------------
	/// @return the length in bytes of the request headers
	DEKAF2_NODISCARD
	std::size_t GetRequestHeaderLength() const
	//-----------------------------------------------------------------------------
	{
		return m_iRequestHeaderLength;
	}

	//-----------------------------------------------------------------------------
	/// @return the length in bytes of the response content (body), npos while it is not known yet
	DEKAF2_NODISCARD
	std::size_t GetContentLength() const
	//-----------------------------------------------------------------------------
	{
		return m_iContentLength;
	}

	//-----------------------------------------------------------------------------
	/// @return the length in bytes of the request header and request body
	DEKAF2_NODISCARD
	std::size_t GetReceivedBytes() const
	//-----------------------------------------------------------------------------
	{
		return GetRequestHeaderLength() + GetRequestBodyLength();
	}

	//-----------------------------------------------------------------------------
	/// @return the length in bytes of the sent bytes
	DEKAF2_NODISCARD
	std::size_t GetSentBytes() const
	//-----------------------------------------------------------------------------
	{
		return m_iTXBytes;
	}

	//-----------------------------------------------------------------------------
	/// @return the count of previous requests on this connection
	DEKAF2_NODISCARD
	uint16_t GetKeepaliveRound() const
	//-----------------------------------------------------------------------------
	{
		return m_iRound;
	}

	//-----------------------------------------------------------------------------
	/// @return true if consecutive requests are permitted on this connection
	DEKAF2_NODISCARD
	bool GetKeepalive() const
	//-----------------------------------------------------------------------------
	{
		return m_bKeepAlive;
	}

	//-----------------------------------------------------------------------------
	/// Answer the request with the metrics of Options::Metrics: in the Prometheus text
	/// format, or as JSON if the query has format=json. Throws a 404 without metrics.
	void ServeMetrics();
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// @return the duration of a request until the last byte was sent
	DEKAF2_NODISCARD
	KDuration GetTimeToLastByte() const
	//-----------------------------------------------------------------------------
	{
		return m_Timers ? m_Timers->duration() : KDuration::zero();
	}

	//-----------------------------------------------------------------------------
	/// @return the CPU time that the calling thread has used since the start of the request. It
	/// is only measured if the format of Options::Logger has a field for it, see
	/// KHTTPLog::HasCPUTime(), and is zero otherwise. Call it from the thread that runs the request.
	DEKAF2_NODISCARD
	KDuration GetCPUTime() const;
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// @return the trace context of the request, empty with TraceMode::Off - while the request
	/// runs, it is also the context of the thread, KTraceContext::Current()
	DEKAF2_NODISCARD
	const KTraceContext& GetTraceContext() const
	//-----------------------------------------------------------------------------
	{
		return m_TraceContext;
	}

	//-----------------------------------------------------------------------------
	/// @return true if the connection was lost
	DEKAF2_NODISCARD
	bool GetLostConnection() const
	//-----------------------------------------------------------------------------
	{
		return m_bLostConnection;
	}

	//-----------------------------------------------------------------------------
	/// switch to streaming output - this writes first the headers (if requested), and then leaves the output stream open
	/// @param bAllowCompressionIfPossible switch compression on if possible (only if bWriteHeaders is true, too)
	/// @param bWriteHeaders output headers - if false, neither headers nor end-of-header is written to the output
	/// @param bFrameBody give a body without content length an end that the client sees: chunked transfer for
	/// HTTP/1.1, the closed connection for HTTP/1.0 (only if bWriteHeaders is true, too). Without it the response
	/// announces keep-alive, and the client waits for the end of the body until the connection gets closed.
	void Stream(bool bAllowCompressionIfPossible, bool bWriteHeaders = true, bool bFrameBody = false);
	//-----------------------------------------------------------------------------

	//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
	/// Sends the events of an event stream (server-sent events) to the client,
	/// returned by EventStream(). Every call sends its output at once.
	class DEKAF2_PUBLIC EventWriter
	//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
	{
		friend class KRESTServer;

	//------
	public:
	//------

		//-----------------------------------------------------------------------------
		/// @param Event the event to send
		/// @return false if the event could not be sent, see Good()
		bool Send(const KServerSentEvent& Event);
		//-----------------------------------------------------------------------------

		//-----------------------------------------------------------------------------
		/// Send a comment line, which clients ignore. Sent in times without events it keeps
		/// proxies from closing the connection, and its failure tells that the client left.
		/// @return false if the line could not be sent, see Good()
		bool KeepAlive();
		//-----------------------------------------------------------------------------

		//-----------------------------------------------------------------------------
		/// @param Wait the time the client shall wait before it connects again after the
		/// stream ended
		/// @return false if the instruction could not be sent, see Good()
		bool Retry(KDuration Wait);
		//-----------------------------------------------------------------------------

		//-----------------------------------------------------------------------------
		/// @return false if the client left, if the server shuts down, or if the request is
		/// a HEAD request, which gets no body. The route should return then.
		DEKAF2_NODISCARD
		bool Good() const;
		//-----------------------------------------------------------------------------

		//-----------------------------------------------------------------------------
		/// @return the id of the last event that the client received before it connected
		/// again (request header Last-Event-ID), empty at a first connection
		DEKAF2_NODISCARD
		const KString& GetLastEventID() const;
		//-----------------------------------------------------------------------------

	//------
	private:
	//------

		//-----------------------------------------------------------------------------
		EventWriter(KRESTServer& Server)
		//-----------------------------------------------------------------------------
		: m_Server(Server)
		{
		}

		//-----------------------------------------------------------------------------
		/// write to the response and flush it
		DEKAF2_PRIVATE
		bool Write(KStringView sOut);
		//-----------------------------------------------------------------------------

		KRESTServer& m_Server;

	}; // EventWriter

	//-----------------------------------------------------------------------------
	/// Answer the request with an event stream (server-sent events, media type text/event-stream):
	/// writes the response headers, and leaves the response open for the events. The route sends
	/// them with the returned writer for as long as it runs, and occupies its worker thread for
	/// that time. The stream ends when the route returns.
	///
	/// @code
	/// Routes.AddRoute("/events").Get([](KRESTServer& HTTP)
	/// {
	///     auto Events = HTTP.EventStream();
	///
	///     while (Events.Good())
	///     {
	///         KServerSentEvent Event;
	///
	///         if (WaitForNews(Event, chrono::seconds(15)))
	///         {
	///             Events.Send(Event);
	///         }
	///         else
	///         {
	///             Events.KeepAlive();
	///         }
	///     }
	/// });
	/// @endcode
	/// @param bAllowCompression compress the stream if the client accepts a compression that can be
	/// flushed after every event
	/// @return the writer for the events
	EventWriter EventStream(bool bAllowCompression = false);
	//-----------------------------------------------------------------------------

	//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
	/// Sends JSON values to the client, one value per line (NDJSON), returned by
	/// NDJSONStream(). A line is sent in one piece. Bytes of a string that are no
	/// UTF-8 are sent as U+FFFD, as in every other JSON response.
	class DEKAF2_PUBLIC NDJSONWriter
	//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
	{
		friend class KRESTServer;

	//------
	public:
	//------

		//-----------------------------------------------------------------------------
		/// @param Value the value to send as one line
		/// @return false if the line could not be sent, see Good()
		bool Write(const KJSON& Value);
		//-----------------------------------------------------------------------------

		//-----------------------------------------------------------------------------
		/// Sends every element of an array as one line
		/// @param Values an array
		/// @return false if Values is no array, or if a line could not be sent, see Good()
		bool WriteAll(const KJSON& Values);
		//-----------------------------------------------------------------------------

		//-----------------------------------------------------------------------------
		/// Send the lines that are still buffered - for a stream that does not send every
		/// line at once
		/// @return false if the lines could not be sent, see Good()
		bool Flush();
		//-----------------------------------------------------------------------------

		//-----------------------------------------------------------------------------
		/// @return false if the client left, if the server shuts down, or if the request is
		/// a HEAD request, which gets no body. The route should return then.
		DEKAF2_NODISCARD
		bool Good() const;
		//-----------------------------------------------------------------------------

		//-----------------------------------------------------------------------------
		/// @return the count of lines that were written
		DEKAF2_NODISCARD
		std::size_t GetLines() const
		//-----------------------------------------------------------------------------
		{
			return m_iLines;
		}

	//------
	private:
	//------

		//-----------------------------------------------------------------------------
		NDJSONWriter(KRESTServer& Server, bool bFlushLines)
		//-----------------------------------------------------------------------------
		: m_Server(Server)
		, m_bFlushLines(bFlushLines)
		{
		}

		KRESTServer& m_Server;
		std::size_t  m_iLines { 0 };
		bool         m_bFlushLines;

	}; // NDJSONWriter

	//-----------------------------------------------------------------------------
	/// Answer the request with JSON values, one value per line (NDJSON, media type
	/// application/x-ndjson): writes the response headers, and leaves the response open for the
	/// lines. The route sends them with the returned writer for as long as it runs, and occupies
	/// its worker thread for that time. The stream ends when the route returns. A route that throws
	/// after this ends the response without its end mark, so that the client sees that it is not
	/// complete.
	///
	/// @code
	/// Routes.AddRoute("/export").Get([](KRESTServer& HTTP)
	/// {
	///     auto Lines = HTTP.NDJSONStream();
	///
	///     KJSON Record;
	///
	///     while (Lines.Good() && NextRecord(Record))
	///     {
	///         Lines.Write(Record);
	///     }
	/// });
	/// @endcode
	/// @param bFlushLines send every line at once, for a client that waits for the lines. Without it
	/// the lines are sent when the output buffer is full, or with NDJSONWriter::Flush().
	/// @param bAllowCompression compress the stream if the client accepts it - with bFlushLines only
	/// with a compression that can be flushed after every line
	/// @return the writer for the lines
	NDJSONWriter NDJSONStream(bool bFlushLines = false, bool bAllowCompression = false);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// Answer the request with an event stream (server-sent events) that the event server of KREST
	/// sends: writes the response headers, and after the route returned the connection leaves the
	/// worker thread and stays with the event server. The connection is known there by the returned
	/// handle, and takes events into its queue from the return of this method on. The route should
	/// return after this call; if it fails, the connection is closed. Throws without event server.
	///
	/// @code
	/// Routes.AddRoute("/events/:TOPIC").Get([](KRESTServer& HTTP)
	/// {
	///     HTTP.SubscribeToEvents(HTTP.GetQueryParm(":TOPIC"));
	/// });
	///
	/// // from any thread, with the KREST object that runs the server
	/// Rest.GetEventServer().Publish("news", { sText, "headline" });
	/// @endcode
	///
	/// If the event server keeps a history, and the client connects again with the id of the last
	/// event it got (request header Last-Event-ID), the events of the topics since then are sent
	/// again, see KServerSentEventServer::HasMissedEvents() for the case that they are not there.
	/// A connection that the limits of KServerSentEventServer::Options do not permit gets the error
	/// response 503 or 429 instead of the stream.
	/// @param Topics the topics to subscribe the connection to
	/// @return the handle of the connection at the event server, 0 for a HEAD request, which gets
	/// the headers only
	/// @see KServerSentEventServer
	KServerSentEventServer::Handle SubscribeToEvents(const std::vector<KStringView>& Topics = std::vector<KStringView>{});
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// Answer the request with an event stream that the event server of KREST sends, see
	/// SubscribeToEvents(const std::vector<KStringView>&)
	/// @param sTopic a topic to subscribe the connection to
	/// @param MoreTopics further topics
	/// @return the handle of the connection at the event server, 0 for a HEAD request
	template<typename... Topics>
	KServerSentEventServer::Handle SubscribeToEvents(KStringView sTopic, Topics&&... MoreTopics)
	//-----------------------------------------------------------------------------
	{
		return SubscribeToEvents(std::vector<KStringView>{ sTopic, KStringView(std::forward<Topics>(MoreTopics))... });
	}

	//-----------------------------------------------------------------------------
	/// @return the event server of the KREST object that runs this connection. Throws without
	/// event server, which only the HTTP server of KREST has.
	KServerSentEventServer& GetEventServer();
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// set the event server - this is typically called by the method that builds a KRESTServer object
	void SetEventServer(KServerSentEventServer& EventServer)
	//-----------------------------------------------------------------------------
	{
		m_EventServer = &EventServer;
	}

	//-----------------------------------------------------------------------------
	/// Give the stream of the connection to the event server, if the route subscribed to events -
	/// this is typically called after Execute() by the method that built the KRESTServer object
	/// @param Stream the stream of the connection
	/// @return true if the event server took the stream
	bool MoveToEventServer(std::unique_ptr<KIOStreamSocket>& Stream);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// sets a callback that is called (once) after generating the response for the current request, directly before the
	/// general logging.
	/// @param PostResponseCallback called after generating the response for the current request, also in error cases
	void SetPostResponseCallback(std::function<void(const KRESTServer&)> PostResponseCallback)
	//-----------------------------------------------------------------------------
	{
		m_PostResponseCallback = std::move(PostResponseCallback);
	}

	//-----------------------------------------------------------------------------
	/// @return true if this connection shall be switched to the websocket protocol
	DEKAF2_NODISCARD
	bool SwitchToWebSocket()
	//-----------------------------------------------------------------------------
	{
		return m_bSwitchToWebSocket;
	}

	//-----------------------------------------------------------------------------
	/// call this if a websocket upgraded connection shall be handled in its own thread, and not in a common socket server
	void SetKeepWebSocketInRunningThread()
	//-----------------------------------------------------------------------------
	{
		m_bKeepWebSocketThread = true;
	}

	//-----------------------------------------------------------------------------
	/// @return true if this connection shall be handled in its own thread, and not in a common socket server
	DEKAF2_NODISCARD
	bool KeepWebSocketInRunningThread()
	//-----------------------------------------------------------------------------
	{
		return m_bKeepWebSocketThread;
	}

	//-----------------------------------------------------------------------------
	/// sets a callback that will be called every time a websocket frame is received.
	///
	/// Set this (and optionally SetWebSocketConnectHandler / SetWebSocketCloseHandler) from the
	/// route handler of a route that was registered for the websocket protocol (method "WEBSOCKET",
	/// or KRESTRoute::Options::WEBSOCKET). After the route handler returns, the upgraded connection
	/// is moved into the server's KWebSocketServer, which watches it on a single I/O thread and
	/// dispatches incoming messages either inline (Options::iWebSocketWorkerThreads == 0) or to a
	/// worker pool. Inside a handler, KWebSocket::GetServer() reaches the KWebSocketServer so you
	/// can send to other connections, and KWebSocket::GetHandle() identifies this connection.
	///
	/// @code
	/// // your own (thread safe) mapping of application identity -> connection handle, plus the server
	/// KThreadSafe<std::map<KString, KWebSocketServer::Handle>> Users;
	/// std::atomic<KWebSocketServer*> pServer { nullptr };
	///
	/// KRESTRoutes Routes;
	/// // register the route for the websocket protocol (RouteBuilder interface)
	/// Routes.AddRoute("/chat/:USER").Options({ KRESTRoute::Options::WEBSOCKET }).Get([&](KRESTServer& HTTP)
	/// {
	///     auto sUser = HTTP.GetQueryParm("USER");
	///
	///     // called for every message received from this client
	///     HTTP.SetWebSocketHandler([](KWebSocket& WebSocket)
	///     {
	///         // relay the received message to every connected client
	///         WebSocket.GetServer()->Broadcast(WebSocket.GetFrame().GetPayload());
	///     });
	///
	///     // called once after the connection has been registered - record its handle
	///     HTTP.SetWebSocketConnectHandler([&, sUser](KWebSocket& WebSocket)
	///     {
	///         pServer = WebSocket.GetServer();
	///         Users.unique()->insert_or_assign(sUser, WebSocket.GetHandle());
	///     });
	///
	///     // called once when the connection is gone - clean up
	///     HTTP.SetWebSocketCloseHandler([&, sUser](KWebSocketServer::Handle)
	///     {
	///         Users.unique()->erase(sUser);
	///     });
	/// });
	///
	/// KREST::Options Options;
	/// Options.Type                    = KREST::HTTP;
	/// Options.iPort                   = 8080;
	/// Options.iWebSocketWorkerThreads = 0;   // 0 = handle inline in the I/O thread, N = use a worker pool
	///
	/// // optionally accept permessage-deflate (RFC 7692) compression if the client offers it.
	/// // For high connection counts also set the no_context_takeover flags to cap per-connection
	/// // memory (compression history is then not retained across messages):
	/// Options.WebSocketDeflate.bEnable                  = true;
	/// Options.WebSocketDeflate.bServerNoContextTakeover = true;
	/// Options.WebSocketDeflate.bClientNoContextTakeover = true;
	///
	/// KREST Server;
	/// Server.Execute(Options, Routes);
	///
	/// // from any other thread you can now push to a specific user by handle:
	/// auto Handles = Users.shared();
	/// auto it      = Handles->find("alice");
	/// if (it != Handles->end() && pServer) { pServer.load()->Send(it->second, "you have a new message"); }
	/// @endcode
	/// @see KWebSocketServer, SetWebSocketConnectHandler, SetWebSocketCloseHandler, KWebSocketPMCE
	void SetWebSocketHandler(std::function<void(KWebSocket&)> WebSocketHandler)
	//-----------------------------------------------------------------------------
	{
		m_WebSocketHandlerCallback = std::move(WebSocketHandler);
	}

	//-----------------------------------------------------------------------------
	/// gets the websocket callback
	DEKAF2_NODISCARD
	const std::function<void(KWebSocket&)>& GetWebSocketHandler()
	//-----------------------------------------------------------------------------
	{
		return m_WebSocketHandlerCallback;
	}

	//-----------------------------------------------------------------------------
	/// sets a callback that is called once after the websocket connection has been registered
	/// with the websocket server - the application typically records the handle (KWebSocket::GetHandle())
	/// against its own identity here, to be able to send to this client later
	void SetWebSocketConnectHandler(std::function<void(KWebSocket&)> WebSocketConnectHandler)
	//-----------------------------------------------------------------------------
	{
		m_WebSocketConnectHandlerCallback = std::move(WebSocketConnectHandler);
	}

	//-----------------------------------------------------------------------------
	/// gets the websocket connect callback
	DEKAF2_NODISCARD
	const std::function<void(KWebSocket&)>& GetWebSocketConnectHandler()
	//-----------------------------------------------------------------------------
	{
		return m_WebSocketConnectHandlerCallback;
	}

	//-----------------------------------------------------------------------------
	/// sets a callback that is called once when the websocket connection is removed from the
	/// websocket server (the argument is the connection handle) - the application uses this to
	/// clean up its identity to handle mapping
	void SetWebSocketCloseHandler(std::function<void(std::size_t)> WebSocketCloseHandler)
	//-----------------------------------------------------------------------------
	{
		m_WebSocketCloseHandlerCallback = std::move(WebSocketCloseHandler);
	}

	//-----------------------------------------------------------------------------
	/// gets the websocket close callback
	DEKAF2_NODISCARD
	const std::function<void(std::size_t)>& GetWebSocketCloseHandler()
	//-----------------------------------------------------------------------------
	{
		return m_WebSocketCloseHandlerCallback;
	}

	//-----------------------------------------------------------------------------
	/// gets the permessage-deflate parameters negotiated during the websocket upgrade
	/// (bEnabled is false if permessage-deflate was not negotiated)
	DEKAF2_NODISCARD
	const KWebSocketPMCE::Parameters& GetWebSocketPMCEParameters() const
	//-----------------------------------------------------------------------------
	{
		return m_WebSocketPMCEParams;
	}

	//-----------------------------------------------------------------------------
	/// return the value of received cookie sName
	/// @param sName the name of the cookie
	/// @return the value of the cookie if found, else the empty string
	KStringView GetCookie(KStringView sName);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// return a map with all received cookies
	const std::map<KStringView, KStringView>& GetCookies();
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// set a cookie to be sent with the response (set-cookie header)
	/// @param sName the name of the cookie
	/// @param sValue the value of the cookie
	/// @param sOptions additional options, e.g HttpOnly or Secure, separated by semicolon
	void SetCookie(KStringView sName, KStringView sValue = KStringView{}, KStringView sOptions = KStringView{});
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// set the underlying stream socket of this connection - this is typically called by the method that builds a KRESTServer object
	void SetStreamSocket(KIOStreamSocket& StreamSocket)
	//-----------------------------------------------------------------------------
	{
		m_StreamSocket = &StreamSocket;
	}

	//-----------------------------------------------------------------------------
	/// get the underlying stream socket of this connection
	KIOStreamSocket* GetStreamSocket() const
	//-----------------------------------------------------------------------------
	{
		return m_StreamSocket;
	}

	//-----------------------------------------------------------------------------
	/// set a callback that is polled while this connection waits for its next
	/// request - when it returns true the connection is closed instead of
	/// blocking a worker for the full read timeout. KREST wires it to the tcp
	/// server's shutdown flag, so idle keep-alive connections end promptly on
	/// server stop.
	void SetStopCheck(std::function<bool()> StopCheck)
	//-----------------------------------------------------------------------------
	{
		m_StopCheck = std::move(StopCheck);
	}

//------
protected:
//------

	//-----------------------------------------------------------------------------
	/// parse input (if requested by method and route)
	void Parse();
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// write headers, called by Stream() and Output()
	void WriteHeaders();
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// for the writers of a stream
	/// @return false if the client left, if the server shuts down, or if the request is
	/// a HEAD request, which gets no body
	DEKAF2_NODISCARD
	bool IsStreamGood();
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// for the writers of a stream: write to the response
	/// @param sOut the output
	/// @param bFlush send the output at once, which also tells whether the client left
	/// @return false if the stream is not good, or if the connection was lost
	bool WriteToStream(KStringView sOut, bool bFlush);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// generate success output
	void Output();
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// generate error output
	/// @param ex the exception with the error status
	/// @param bKeepAlive if true, only prepares the error response and lets Output() handle
	/// the actual output, preserving the keep-alive connection. If false (default), writes
	/// the error response directly and closes the connection.
	void ErrorHandler(const std::exception& ex, bool bKeepAlive = false);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// check if request shall be recorded, and doing it
	void RecordRequestForReplay();
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// check if we shall log this thread's logging output into the response headers
	/// @return the per-thread logging level from 0 (off) to 3
	DEKAF2_NODISCARD
	int VerifyPerThreadKLogToHeader();
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// prepare for another round in keep-alive: clear previous request data
	void clear();
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// compute the thread name for the executing route per Options::ThreadName - empty
	/// if disabled, or if the calling thread carries no name (then it is not a pool
	/// worker, and we will not rename e.g. the caller's thread in CGI or CLI mode)
	DEKAF2_NODISCARD
	KString ThreadNameForRoute(const KRESTRoute& Route) const;
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// wait until the next request of the connection can be read, for at most
	/// Options::FirstRequestTimeout or Options::KeepAliveTimeout if set, and with
	/// the stop check if set - for the first request of a TLS connection with a
	/// FirstRequestTimeout this includes the handshake
	/// @return false if the connection shall be closed
	DEKAF2_NODISCARD
	bool WaitForRequest();
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// set the trace context of the request, per Options::Trace
	DEKAF2_PRIVATE
	void SetupTraceContext();
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// run the post response callback if existing, and the logger and reporting facilities
	void RunPostResponse();
	void RecordMetrics();
	void RecordMetrics(KRESTMetrics& Metrics);
	//-----------------------------------------------------------------------------

//------
private:
//------

	static constexpr int iJSONTerse  { -1 };
	static constexpr int iJSONPretty {  1 };
	static constexpr int iXMLTerse   { KXML::NoIndents | KXML::NoLinefeeds };
	static constexpr int iXMLPretty  { KXML::Default };

	static const KRESTRoute s_EmptyRoute;

	const KRESTRoutes&               m_Routes;                          // the KRESTRoutes object used for routing
	const struct Options&            m_Options;                         // the current set of Options

	KString                          m_sRequestBody;
	KString                          m_sMessage;
	KString                          m_sRawOutput;
	std::unique_ptr<KInStream>       m_Stream;                          // stream that shall be sent
	std::size_t                      m_iTXBytes;                        // size of sent headers and content, after compression
	std::size_t                      m_iContentLength;                  // content length for stream output (before compression)
	std::size_t                      m_iRequestHeaderLength;            // size of received query and headers
	std::size_t                      m_iRequestBodyLength;              // size of received request body
	KJWT                             m_AuthToken;
	KTempDir                         m_TempDir;                         // create a KTempDir object
	std::unique_ptr<KJSON>           m_JsonLogger;
	std::unique_ptr<KStopDurations>  m_Timers;
	KStopTime   m_MetricsTimer { KStopTime::Halted };                   // the start of the request for the metrics, used when m_Timers is not set
	std::size_t                      m_iCPUTicksStart   { 0 };          // the CPU time of the thread at the start of the request, in microseconds, see GetCPUTime()
	std::unique_ptr<std::map<KStringView, KStringView>> m_RequestCookies;
	std::function<void(const KRESTServer&)> m_PostResponseCallback;     // if set, gets called after response generation
	std::function<void(KWebSocket&)> m_WebSocketHandlerCallback;        // filled by route handler during upgrade to websocket protocol, will be called every time a frame is received, or the connection is lost
	std::function<void(KWebSocket&)> m_WebSocketConnectHandlerCallback; // optional, called once after the connection has been registered with the websocket server
	std::function<void(std::size_t)> m_WebSocketCloseHandlerCallback;   // optional, called once when the connection is removed from the websocket server
	KWebSocketPMCE::Parameters       m_WebSocketPMCEParams;             // permessage-deflate parameters negotiated during the upgrade (bEnabled false if not negotiated)
	KIOStreamSocket*                 m_StreamSocket     { nullptr };    // the underlying KIOStreamSocket, if existing
	KServerSentEventServer*          m_EventServer      { nullptr };    // the event server of the server that runs this connection, if existing
	KServerSentEventServer::Handle   m_iEventHandle     { 0 };          // set if the route subscribed to events: the connection moves to the event server
	KTraceContext                    m_TraceContext;                    // the trace context of the request, see Options::Trace
	std::function<bool()>            m_StopCheck;                       // polled while waiting for the next request, true = close the connection (server shutdown)
	const KRESTRoute*                m_pLastLoggedRoute { nullptr };    // remembers the last route written to access log within this connection; used by NO_REPEAT_LOG to suppress subsequent identical entries in keepalive
	uint16_t                         m_iRound = std::numeric_limits<uint16_t>::max(); // keepalive rounds
	bool                             m_bMetricsStarted  { false };      // whether this request is counted as started in the metrics
	bool                             m_bMetricsTimed    { false };      // whether m_MetricsTimer holds the start of this request
	bool                             m_bKeepAlive;                      // whether connection will be kept alive
	bool                             m_bLostConnection  { false };      // whether we lost our peer during flight
	bool                             m_bIsStreaming;                    // true if we switched to streaming output
	bool                             m_bResponseCompression;            // per-response compression gate; reset in clear()
	bool                             m_bSwitchToWebSocket;              // true if we will switch to the websocket protocol
	bool                             m_bKeepWebSocketThread;            // true if we will handle the websocket in the running thread, and not in a common socket server

	int m_iJSONPrint {
#ifdef NDEBUG
		iJSONTerse
#else
		iJSONPretty
#endif
	};
	int m_iXMLPrint {
#ifdef NDEBUG
		iXMLTerse
#else
		iXMLPretty
#endif
	};
	std::atomic<bool> m_bIsDisconnected { false }; // written by the socket watch, read by the route


}; // KRESTServer


/// @}

DEKAF2_NAMESPACE_END

namespace DEKAF2_FORMAT_NAMESPACE
{

template <>
struct formatter<DEKAF2_PREFIX KRESTServer::Options::AUTH_LEVEL> : formatter<string_view>
{
	template <typename FormatContext>
	auto format(const DEKAF2_PREFIX KRESTServer::Options::AUTH_LEVEL& AuthLevel, FormatContext& ctx) const
	{
		string_view sVerify;
		switch (AuthLevel)
		{
			case dekaf2::KRESTServer::Options::ALLOW_ALL:                  sVerify = "AllowAll";               break;
			case dekaf2::KRESTServer::Options::ALLOW_ALL_WITH_AUTH_HEADER: sVerify = "AllowAllWithAuthHeader"; break;
			case dekaf2::KRESTServer::Options::VERIFY_AUTH_HEADER:         sVerify = "VerifyAuthHeader";       break;
		}
		return formatter<string_view>::format(sVerify, ctx);
	}
};

} // end of namespace DEKAF2_FORMAT_NAMESPACE
