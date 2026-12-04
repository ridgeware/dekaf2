/*
//
// DEKAF(tm): Lighter, Faster, Smarter (tm)
//
// Copyright (c) 2017, Ridgeware, Inc.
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

// large portions of this code are taken from
// https://github.com/JoachimSchurig/CppCDDB/blob/master/asioserver.hpp
// which is under a BSD style open source license

//  Copyright © 2016 Joachim Schurig. All rights reserved.
//
//  Redistribution and use in source and binary forms, with or without
//  modification, are permitted provided that the following conditions are met:
//
//  1. Redistributions of source code must retain the above copyright notice, this
//  list of conditions and the following disclaimer.
//  2. Redistributions in binary form must reproduce the above copyright notice,
//  this list of conditions and the following disclaimer in the documentation
//  and/or other materials provided with the distribution.
//
//  THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND
//  ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
//  WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
//  DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER OR CONTRIBUTORS BE LIABLE FOR
//  ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
//  (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
//  LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
//  ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
//  (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
//  SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

*/

#pragma once

/// @file ktcpserver.h
/// TCP server implementation with TLS

#include <dekaf2/net/tcp/bits/kasio.h>
#include <dekaf2/net/address/kipaddress.h>
#include <dekaf2/io/streams/kstream.h>
#include <dekaf2/core/strings/kstring.h>
#include <dekaf2/threading/execution/kthreadpool.h>
#include <dekaf2/http/protocol/khttp_version.h>
#include <dekaf2/net/util/kstreamoptions.h>
#include <dekaf2/net/util/kiostreamsocket.h>
#include <dekaf2/core/errors/kerror.h>
#include <cinttypes>
#include <thread>
#include <future>
#include <mutex>
#include <condition_variable>

DEKAF2_NAMESPACE_BEGIN

/// @addtogroup net_tcp
/// @{

class KTLSContext;
class KAcmeManager;

/// Policy for Subject Alternative Names in self-signed certificates
enum class SelfSignedCertSANPolicy
{
	AllLocalNets,  ///< include all local non-loopback IPs (default when no domains given)
	LocalhostOnly, ///< only localhost/127.0.0.1/::1
	Manual         ///< only explicitly provided domains/IPs
};

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// A TCP server implementation supporting TLS.
///
/// @note The destructor of this class calls Stop() to end all running threads/sessions, and waits for
/// their termination (draining). If you derive this class, you should best call Stop() from the derived
/// destructor yourself, as otherwise you risk destructing variables in the derived class before the
/// base class had stopped all threads/sessions accessing them - which causes UB, or use after free.
class DEKAF2_PUBLIC KTCPServer : public KErrorBase
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{

//-------
public:
//-------

	using self_type = KTCPServer;

	//-----------------------------------------------------------------------------
	/// Construct a server, but do not yet start it.
	/// @param iPort Port to bind to
	/// @param bTLS If true will use TLS
	/// @param iMaxThreads maximum simultaneous worker thread count, defaults to 50.
	/// More connections can be handled, but will have to wait in an rx queue until a worker thread is available.
	/// @param bStoreNewCerts if new (ephemeral) certs are created, should they be persisted to disk for next start?
	/// defaults to true
	/// @param Growth policy for creation of new worker threads
	/// @param Shrink policy for removal of idle worker threads
	/// @param sPoolThreadName base name for the worker threads, as shown by debugging tools
	/// like ps, top, or gdb - workers are named '<name>:<index>', the IO thread '<name>:io'.
	/// Defaults to "tcp", empty leaves the threads unnamed
	KTCPServer (
		uint16_t iPort,
		bool     bTLS,
		uint16_t iMaxThreads    = 50,
		bool     bStoreNewCerts = true,
		KThreadPool::GrowthPolicy Growth = KThreadPool::PrestartSome,
		KThreadPool::ShrinkPolicy Shrink = KThreadPool::ShrinkSome,
		KStringView sPoolThreadName = "tcp"
	);
	//-----------------------------------------------------------------------------

#ifdef DEKAF2_HAS_UNIX_SOCKETS
	//-----------------------------------------------------------------------------
	/// Construct a server, but do not yet start it.
	/// @param sSocketFile Unix domain socket to bind to
	/// @param iMaxThreads maximum simultaneous worker thread count, defaults to 50.
	/// More connections can be handled, but will have to wait in an rx queue until a worker thread is available.
	/// @param Growth policy for creation of new worker threads
	/// @param Shrink policy for removal of idle worker threads
	/// @param sPoolThreadName base name for the worker threads, as shown by debugging tools
	/// like ps, top, or gdb - workers are named '<name>:<index>', the IO thread '<name>:io'.
	/// Defaults to "tcp", empty leaves the threads unnamed
	KTCPServer(
		KStringView sSocketFile,
		uint16_t    iMaxThreads = 50,
		KThreadPool::GrowthPolicy Growth = KThreadPool::PrestartSome,
		KThreadPool::ShrinkPolicy Shrink = KThreadPool::ShrinkSome,
		KStringView sPoolThreadName = "tcp"
	);
	//-----------------------------------------------------------------------------
#endif

	//-----------------------------------------------------------------------------
	virtual ~KTCPServer();
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	KTCPServer(const self_type&) = delete;
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	KTCPServer(self_type&&) = delete;
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	self_type& operator=(const self_type&) = delete;
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	self_type& operator=(self_type&&) = delete;
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// allow IPv4 connections only
	void v4_Only()
	//-----------------------------------------------------------------------------
	{
		m_bStartIPv4 = true;
		m_bStartIPv6 = false;
	}

	//-----------------------------------------------------------------------------
	/// allow IPv6 connections only
	void v6_Only()
	//-----------------------------------------------------------------------------
	{
		m_bStartIPv4 = false;
		m_bStartIPv6 = true;
	}

	//-----------------------------------------------------------------------------
	/// allow IPv4 and IPv6 connections (the default after construction)
	void v4_And_6()
	//-----------------------------------------------------------------------------
	{
		m_bStartIPv4 = true;
		m_bStartIPv6 = true;
	}

	//-----------------------------------------------------------------------------
	/// Bind the listening socket to one address instead of all interfaces (the
	/// default). The address alone determines the address family - the
	/// v4_Only()/v6_Only() selection is then ignored, and there is no dual stack
	/// handling.
	/// @param Address the address to bind to. An unspecified address is refused
	/// and makes Start() fail: it is what a failed conversion from a string
	/// leaves, and would listen on all interfaces.
	/// @return false if Address is unspecified
	bool SetBindAddress(const KIPAddress& Address);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// Bind the listening socket to one address, with the address as text, e.g.
	/// "127.0.0.1" or "10.0.0.5" or "fd00::5" - see SetBindAddress(const KIPAddress&).
	/// An invalid address makes Start() fail instead of falling back to the
	/// wildcard.
	/// @param sAddress the address to bind to, empty = all interfaces
	/// @return false if sAddress is no IP address
	bool SetBindAddress(KStringView sAddress);

	//-----------------------------------------------------------------------------
	/// Load the TLS certificates from files (.pem format)
	bool LoadTLSCertificates(KStringViewZ sCert, KStringViewZ sKey, KStringView sPassword = KStringView{});
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// Set the TLS certificates from strings (.pem format)
	bool SetTLSCertificates(KStringView sCert, KStringView sKey, KStringView sPassword = KStringView{});
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// Load DH key exchange primes from file (.pem format)
	bool LoadDHPrimes(KStringViewZ sDHPrimesFile);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// Set DH key exchange primes from string (.pem format)
	bool SetDHPrimes(KStringViewZ sDHPrimes);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// Set the allowed cipher suites (if empty, an OpenSSL default is used)
	void SetAllowedCipherSuites(KString sAllowedCipherSuites)
	//-----------------------------------------------------------------------------
	{
		m_sAllowedCipherSuites = std::move(sAllowedCipherSuites);
	}

	//-----------------------------------------------------------------------------
	/// Set the key exchange groups for TLS, see KTLSContext::SetGroups() (if empty, the
	/// groups of the TLS library are used, which a system configuration may have replaced).
	/// With OpenSSL >= 3.5 the name "DEFAULT" selects the built-in list of the TLS library,
	/// whatever the system configuration says. A list that the TLS library refuses makes
	/// Start() fail.
	void SetTLSGroups(KString sTLSGroups)
	//-----------------------------------------------------------------------------
	{
		m_sTLSGroups = std::move(sTLSGroups);
	}

	//-----------------------------------------------------------------------------
	/// Set the SAN policy for self-signed certificates
	void SetSelfSignedCertSANPolicy(SelfSignedCertSANPolicy Policy)
	//-----------------------------------------------------------------------------
	{
		m_SANPolicy = Policy;
	}

	//-----------------------------------------------------------------------------
	/// Add a domain name or IP address to be included in the self-signed
	/// certificate's Subject Alternative Name (SAN) extension
	void AddSelfSignedCertDomain(KString sDomain)
	//-----------------------------------------------------------------------------
	{
		m_SANDomains.push_back(std::move(sDomain));
	}

	//-----------------------------------------------------------------------------
	/// Allow HTTP2 protocol selection
	/// @param bAlsoAllowHTTP1 if set to false, only HTTP/2 connections are permitted. Else a fallback on
	/// HTTP/1.1 is permitted. Default is true.
	/// @returns true if protocol selection is permitted
	bool SetAllowHTTP2(bool bAlsoAllowHTTP1 = true);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// Returns the server's TLS context, e.g. to configure SNI dispatch or attach an
	/// ACME client. The context is created by Start() - before that, and for non-TLS
	/// servers, returns nullptr.
	KTLSContext* GetTLSContext()
	//-----------------------------------------------------------------------------
	{
		return m_TLSContext.get();
	}

	//-----------------------------------------------------------------------------
	/// Automatically obtain and renew the server's TLS certificate via ACME with the
	/// tls-alpn-01 challenge - port 443 of the domains must reach this server. The
	/// server starts with its configured or self-signed certificate and switches as
	/// soon as one is issued. See KAcmeManager for mechanics, storage and renewal.
	/// @param Domains the domains for the certificate
	/// @param sContact optional account contact, e.g. "mailto:admin@example.com"
	/// @param sDirectoryURL the ACME directory, empty = Let's Encrypt production
	/// @param sStorageDir directory for account key, certificate and key, empty = default
	/// @param bVerifyTLS verify the directory endpoint's CA - disable for test servers
	/// like Pebble with their own test CA
	bool SetACME(std::vector<KString> Domains, KString sContact = "", KString sDirectoryURL = "", KString sStorageDir = "", bool bVerifyTLS = true);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// As SetACME(), but with an ACME manager that the caller has preconfigured - for
	/// the options that SetACME() does not have, e.g. the type of the account and
	/// certificate keys. The server starts and stops the manager.
	/// @param Manager the configured manager, not started
	bool SetACMEManager(std::unique_ptr<KAcmeManager> Manager);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// Set stream options to apply to accepted connections, e.g. keepalive and drop
	/// timeout from SetDeadPeerDetection() - options left at their defaults apply nothing
	/// @param Options the stream options
	void SetStreamOptions(KStreamOptions Options)
	//-----------------------------------------------------------------------------
	{
		m_StreamOptions = Options;
	}

	//-----------------------------------------------------------------------------
	/// Start the server
	/// @param Timeout Timeout for I/O operations (default 15 seconds)
	/// @param bBlock If true will only return when server is destructed. If false
	/// starts a server thread and returns immediately.
	bool Start(KDuration Timeout = KStreamOptions::GetDefaultTimeout(), bool bBlock = true);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// Stop the server: ends the acceptance of new connections, and returns when the
	/// running threads/sessions have ended. Sessions are not interrupted: they have to shutdown
	/// by themselves - typically by running into a timeout, or having finished their requested task.
	/// After stopping, the server can be started again, if that would make sense.
	/// @param bWaitForSessions if false, returns without waiting for the sessions to terminate.
	/// This may be used if the server shall be stopped from one of its own sessions, as a thread
	/// cannot wait/join on itself. Note that the destructor of this class will nonetheless call Stop() and
	/// wait for termination.
	bool Stop(bool bWaitForSessions = true);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// Tests if the server is already running
	bool IsRunning() const
	//-----------------------------------------------------------------------------
	{
		return m_iStarted;
	}

	//-----------------------------------------------------------------------------
	/// Checks if the given port can be bound to
	/// @param iPort the port to check
	/// @param BindAddress check binding to this address, an unspecified address
	/// = the IPv4 wildcard
	static bool IsPortAvailable(uint16_t iPort, const KIPAddress& BindAddress);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// Checks if the given port can be bound to
	/// @param iPort the port to check
	/// @param sBindAddress check binding to this address instead of the wildcard,
	/// empty = wildcard. An invalid address returns false.
	static bool IsPortAvailable(uint16_t iPort, KStringViewZ sBindAddress = KStringViewZ{});
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// Register to shut down on iSignal
	bool RegisterShutdownWithSignals(const std::vector<int>& Signals);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// Return server diagnostics like idle threads, total requests, uptime
	KThreadPool::Diagnostics GetDiagnostics() const;
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// Shall we log the shutdown?
	/// @param callback callback function called at each shutdown thread with some diagnostics
	void RegisterShutdownCallback(KThreadPool::ShutdownCallback callback);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// return the future once it is available (== once the server has terminated)
	int GetResult();
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// Get the port we're bound to - returns 0 for unix sockets. When constructed
	/// with port 0, returns the port picked by the OS once Start() succeeded
	uint16_t GetPort() const
	//-----------------------------------------------------------------------------
	{
		return m_iPort;
	}

//-------
protected:
//-------

	//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
	/// struct that could be expanded by implementing classes to carry on
	/// control parameters for one open session.
	struct Parameters
	//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
	{
		//-----------------------------------------------------------------------------
		virtual ~Parameters() = default;
		//-----------------------------------------------------------------------------

		//-----------------------------------------------------------------------------
		bool terminate{false};
		//-----------------------------------------------------------------------------
	};

	using param_t = std::unique_ptr<Parameters>;

	//-----------------------------------------------------------------------------
	/// Virtual hook to override with a completely new session management logic
	/// (either calling Accept(), CreateParameters(), Init() and Request() below,
	/// or anything else)
	virtual void Session(std::unique_ptr<KIOStreamSocket>& stream);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// Virtual hook that is called immediately after accepting a new stream.
	/// Default does nothing. Could be used to set stream parameters. If
	/// return value is false connection is terminated.
	virtual bool Accepted(std::unique_ptr<KIOStreamSocket>& stream);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// DEPRECATED
	/// this is the old signature for the Session method - avoid it and use the new signature with KIOStreamSocket
	virtual void Session(KStream& stream, KStringView sRemoteEndPoint, int iSocketFd);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// DEPRECATED
	/// this is the old signature for the Accepted method - avoid it and use the new signature with KIOStreamSocket
	virtual bool Accepted(KStream& stream, KStringView sRemoteEndPoint);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// Virtual hook to send a init message to the client, directly after
	/// accepting the incoming connection. Default sends nothing.
	virtual KString Init(Parameters& parameters);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// Virtual hook to process one line of client requests
	virtual KString Request(KStringRef& qstr, Parameters& parameters);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// Request the stream timeout requested for this instance (set it in own
	/// session handlers for reading and writing on the stream)
	KDuration GetTimeout() const
	//-----------------------------------------------------------------------------
	{
		return m_Timeout;
	}

	//-----------------------------------------------------------------------------
	/// If the derived class needs addtional per-thread control parameters,
	/// define a Parameters class to accomodate those, and return an instance
	/// of this class from CreateParameters()
	virtual param_t CreateParameters();
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// Returns true if the server is in TLS mode.
	bool IsTLS() const
	//-----------------------------------------------------------------------------
	{
		return m_bIsTLS;
	}

	//-----------------------------------------------------------------------------
	/// Returns true when the server is in the shutdown process
	bool IsShuttingDown() const
	//-----------------------------------------------------------------------------
	{
		return m_bQuit;
	}

//-------
private:
//-------

	//-----------------------------------------------------------------------------
	DEKAF2_PRIVATE
	bool CreateSelfSignedCertAndKey();
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	DEKAF2_PRIVATE
	bool SetupTLSContext();
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	DEKAF2_PRIVATE
	bool SetupTCPAcceptors();
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	DEKAF2_PRIVATE
	void StartTCPAccept(std::shared_ptr<boost::asio::ip::tcp::acceptor> acceptor);
	//-----------------------------------------------------------------------------

#ifdef DEKAF2_HAS_UNIX_SOCKETS
	//-----------------------------------------------------------------------------
	DEKAF2_PRIVATE
	bool SetupUnixAcceptor();
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	DEKAF2_PRIVATE
	void StartUnixAccept(std::shared_ptr<boost::asio::local::stream_protocol::acceptor> acceptor);
	//-----------------------------------------------------------------------------
#endif

	//-----------------------------------------------------------------------------
	DEKAF2_PRIVATE
	void RunSession(std::unique_ptr<KIOStreamSocket>& stream);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	DEKAF2_PRIVATE
	bool RunServer();
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// end the acceptance of new connections
	DEKAF2_PRIVATE
	bool StopAccepting();
	//-----------------------------------------------------------------------------

	boost::asio::io_service                   m_asio;
	std::unique_ptr<std::thread>              m_IOThread;
	std::vector<std::shared_ptr<boost::asio::ip::tcp::acceptor>>
	                                          m_TCPAcceptors;
#ifdef DEKAF2_HAS_UNIX_SOCKETS
	std::shared_ptr<boost::asio::local::stream_protocol::acceptor>
		                                      m_UnixAcceptor;
#endif
	std::unique_ptr<KTLSContext>              m_TLSContext;
	std::unique_ptr<KAcmeManager>             m_AcmeManager;
	std::mutex                                m_StartupMutex;
	std::condition_variable                   m_StartedUp;

	std::vector<int>  m_RegisteredSignals;
	KThreadPool       m_ThreadPool;
#ifdef DEKAF2_HAS_UNIX_SOCKETS
	KString           m_sSocketFile;
#endif
	KIPAddress        m_BindAddress;                  ///< the address to bind to, if m_bHaveBindAddress
	KString           m_sInvalidBindAddress;          ///< a bind address that was refused - Start() fails with it
	KString           m_sCert;
	KString           m_sKey;
	KString           m_sPassword;
	KString           m_sDHPrimes;
	KString           m_sAllowedCipherSuites;
	KString           m_sTLSGroups;
	std::future<int>  m_ResultAsFuture;
	std::atomic<int>  m_iStarted              {     0 };
	uint16_t          m_iPort                 {     0 };
	KDuration         m_Timeout               { KStreamOptions::GetDefaultTimeout() };
	KStreamOptions    m_StreamOptions;
	KHTTPVersion      m_HTTPVersion           { KHTTPVersion::none };
	std::atomic<bool> m_bQuit                 { false };
	bool              m_bStartIPv4            {  true };
	bool              m_bStartIPv6            {  true };
	bool              m_bIsTLS                { false };
	bool              m_bStoreNewCerts        {  true };
	bool              m_bHaveBindAddress      { false };
	SelfSignedCertSANPolicy    m_SANPolicy     { SelfSignedCertSANPolicy::AllLocalNets };
	std::vector<KString>       m_SANDomains;

}; // KTCPServer


/// @}

DEKAF2_NAMESPACE_END

