/*
 //
 // DEKAF(tm): Lighter, Faster, Smarter (tm)
 //
 // Copyright (c) 2024, Ridgeware, Inc.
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


#include <dekaf2/net/util/kiostreamsocket.h>
#include <dekaf2/web/url/kurlencode.h>
#include <dekaf2/net/tcp/kunixstream.h>
#include <dekaf2/net/tcp/ktcpstream.h>
#include <dekaf2/net/tls/ktlsstream.h>
#include <dekaf2/net/quic/kquicstream.h>
#include <dekaf2/net/util/kpoll.h>
#include <openssl/ssl.h>

#if !DEKAF2_IS_WINDOWS
	#include <sys/types.h>
	#include <sys/socket.h>
	#include <netinet/in.h>
#endif

DEKAF2_NAMESPACE_BEGIN

//-----------------------------------------------------------------------------
KIOStreamSocket::~KIOStreamSocket()
//-----------------------------------------------------------------------------
{
}

//-----------------------------------------------------------------------------
bool KIOStreamSocket::SetSSLError()
//-----------------------------------------------------------------------------
{
	auto SSL = GetNativeTLSHandle();

	if (SSL)
	{
		switch (::SSL_get_error(SSL, 0))
		{
			case SSL_ERROR_ZERO_RETURN:
				/* Normal completion of the stream */
				return SetError("");

			case SSL_ERROR_SSL:
				/*
				 * Some stream fatal error occurred. This could be because of a stream
				 * reset - or some failure occurred on the underlying connection.
				 */
				return SetError("Unknown stream failure");

			default:
				/* Some other unexpected error occurred */
				return SetError("Other OpenSSL error");
		}
	}

	return SetError("");

} // SetSSLError

//-----------------------------------------------------------------------------
int KIOStreamSocket::CheckIfReady(int what, KDuration Timeout, bool bTimeoutIsAnError)
//-----------------------------------------------------------------------------
{
	// Check BEFORE poll() - another thread may have called SignalDisconnecting()
	// already (e.g. during shutdown). Do not enter poll() in that case - the
	// socket may be closed underneath us at any moment.
	if (IsDisconnecting())
	{
		SetError(kFormat("connection with {} is being disconnected", GetEndPoint().empty() ? GetEndPointAddress() : GetEndPoint()));
		return 0;
	}

	if (what & POLLIN)
	{
		if (rdbuf())
		{
			auto iInStreambuf = rdbuf()->in_avail();

			if (iInStreambuf > 0)
			{
				kDebug(3, "have bytes in streambuf: {}", iInStreambuf);
				return POLLIN;
			}
		}

		if (IsTLS())
		{
			auto SSL = GetNativeTLSHandle();

			if (SSL)
			{
				auto iReady = ::SSL_pending(SSL);

				if (iReady > 0)
				{
					kDebug(3, "have SSL bytes: {}", iReady);
					return POLLIN;
				}

				// SSL_pending() only reports already-decrypted application data.
				// SSL's internal read BIO may contain complete TLS records that
				// were read from the socket during a previous SSL_read() but have
				// not been decrypted yet. In that state SSL_pending() returns 0
				// and kPoll() also returns 0 (the socket buffer is empty), causing
				// a deadlock. Check for any buffered record data before falling
				// through to kPoll().
				//
				// In OpenSSL's BIO pair architecture, data can be buffered at
				// two levels below SSL_pending():
				// 1. The SSL record layer's internal read buffer (rbuf) - detected
				//    by SSL_has_pending() (OpenSSL >= 1.1.0)
				// 2. The BIO pair buffer (int_bio, accessed via SSL_get_rbio()) -
				//    data written by boost::asio from socket reads but not yet
				//    consumed by the record layer. Detected by BIO_ctrl_pending().
				// Both checks are needed because ssl3_read_n may not drain the
				// entire BIO into rbuf if rbuf already holds data from a previous
				// read-ahead.
#if OPENSSL_VERSION_NUMBER >= 0x10100000L
				if (::SSL_has_pending(SSL) || (::SSL_get_rbio(SSL) && ::BIO_ctrl_pending(::SSL_get_rbio(SSL)) > 0))
				{
					kDebug(3, "have unprocessed SSL record or BIO data");
					return POLLIN;
				}
#else
				auto rbio = ::SSL_get_rbio(SSL);

				if (rbio && ::BIO_ctrl_pending(rbio) > 0)
				{
					kDebug(3, "have unprocessed SSL BIO data");
					return POLLIN;
				}
#endif
			}
		}
	}

	return CheckIfReadyRaw(what, Timeout, bTimeoutIsAnError);

} // CheckIfReady

//-----------------------------------------------------------------------------
int KIOStreamSocket::CheckIfReadyRaw(int what, KDuration Timeout, bool bTimeoutIsAnError)
//-----------------------------------------------------------------------------
{
	// This is the right wait for a thread that idles while another one may be
	// inside the stream or TLS object: it touches nothing but the descriptor.
	// Check the upper layers with a zero timeout CheckIfReady() under your
	// serialization before waiting here - buffered input only ever appears
	// through your own reads, so the descriptor alone cannot miss new data.

	// Check BEFORE poll() - another thread may have called SignalDisconnecting()
	// already (e.g. during shutdown). Do not enter poll() in that case - the
	// socket may be closed underneath us at any moment.
	if (IsDisconnecting())
	{
		SetError(kFormat("connection with {} is being disconnected", GetEndPoint().empty() ? GetEndPointAddress() : GetEndPoint()));
		return 0;
	}

	// Poll on both the socket and the interruptor FD (for waking from another thread)
	int iResult;
	int iInterruptorFD = m_Interruptor.GetFD();
	if (iInterruptorFD >= 0)
	{
		struct pollfd fds[2];
		fds[0].fd = GetNativeSocket();
		fds[0].events = what;
		fds[0].revents = 0;
		fds[1].fd = iInterruptorFD;
		fds[1].events = POLLIN;
		fds[1].revents = 0;

		iResult = kPoll(KSpan<pollfd>(fds, 2), Timeout);

		if (iResult > 0 && fds[1].revents)
		{
			// Interruptor was triggered from another thread - this means the
			// stream is being disconnected. Clear the interruptor, set an
			// error and return 0 so callers do NOT retry into poll().
			m_Interruptor.Clear();
			SetError(kFormat("connection with {} is being disconnected", GetEndPoint().empty() ? GetEndPointAddress() : GetEndPoint()));
			return 0;
		}
		// Return the revents from the socket FD
		if (iResult > 0)
		{
			return fds[0].revents;
		}
		// fall through to the shared timeout/error handling below
	}
	else
	{
		iResult = kPoll(GetNativeSocket(), what, Timeout);
	}

	if (iResult == 0)
	{
		// timed out, no events
		if (bTimeoutIsAnError)
		{
			SetError(kFormat("connection with {} timed out after {}", GetEndPoint().empty() ? GetEndPointAddress() : GetEndPoint(), Timeout));
		}
		return 0;
	}
	else if (iResult < 0)
	{
		SetErrnoError("error during poll: ");
		return 0;
	}

	// event(s) triggered
	return iResult;

} // CheckIfReadyRaw

//-----------------------------------------------------------------------------
bool KIOStreamSocket::StartManualTLSHandshake()
//-----------------------------------------------------------------------------
{
	kDebug(2, "method not supported - no TLS stream type");
	return false;
}

//-----------------------------------------------------------------------------
bool KIOStreamSocket::SetManualTLSHandshake(bool bYes)
//-----------------------------------------------------------------------------
{
	kDebug(2, "method not supported - no TLS stream type");
	return false;
}

//-----------------------------------------------------------------------------
bool KIOStreamSocket::SetTLSHostname(KStringView sHostname)
//-----------------------------------------------------------------------------
{
	kDebug(2, "method not supported - no TLS stream type");
	return false;
}

//-----------------------------------------------------------------------------
bool KIOStreamSocket::SetALPNRaw(KStringView sALPN)
//-----------------------------------------------------------------------------
{
	auto SSL = GetNativeTLSHandle();

	if (!SSL)
	{
		kDebug(2, "method not supported - no TLS stream type");
		return false;
	}

	auto iResult = ::SSL_set_alpn_protos(SSL,
	                                     reinterpret_cast<const unsigned char*>(sALPN.data()),
	                                     static_cast<unsigned int>(sALPN.size()));

	if (iResult == 0)
	{
		kDebug(2, "ALPN set to: {}", sALPN);
		return true;
	}

	return SetError(kFormat("failed to set ALPN protocol: '{}' - error {}", kEscapeForLogging(sALPN), iResult));

} // SetALPNRaw

//-----------------------------------------------------------------------------
KStringView KIOStreamSocket::GetALPN()
//-----------------------------------------------------------------------------
{
	auto SSL = GetNativeTLSHandle();

	if (!SSL)
	{
		kDebug(2, "method not supported - no TLS stream type");
		return {};
	}

	const unsigned char* alpn { nullptr };
	unsigned int alpnlen { 0 };
	::SSL_get0_alpn_selected(SSL, &alpn, &alpnlen);
	return { reinterpret_cast<const char*>(alpn), alpnlen };

} // GetALPN

//-----------------------------------------------------------------------------
KStringView KIOStreamSocket::GetTLSGroup()
//-----------------------------------------------------------------------------
{
#if OPENSSL_VERSION_NUMBER >= 0x30000000L
	auto SSL = GetNativeTLSHandle();

	// there is no session before the handshake, and not every OpenSSL version
	// checks for that in its group queries
	if (SSL && ::SSL_get_session(SSL))
	{
		// SSL_get_negotiated_group() is a macro
		return ::SSL_group_to_name(SSL, static_cast<int>(SSL_get_negotiated_group(SSL)));
	}
#endif

	return {};

} // GetTLSGroup

//-----------------------------------------------------------------------------
bool KIOStreamSocket::Timeout(KDuration Timeout)
//-----------------------------------------------------------------------------
{
	// value was already set in SetTimeout(), this is the virtual hook
	return true;
}

//-----------------------------------------------------------------------------
KIOStreamSocket::native_tls_handle_type KIOStreamSocket::GetNativeTLSHandle()
//-----------------------------------------------------------------------------
{
	kDebug(2, "method not supported - no TLS stream type");
	return nullptr;
}

//-----------------------------------------------------------------------------
void KIOStreamSocket::SetConnectedEndPointAddress(const KTCPEndPoint& Endpoint)
//-----------------------------------------------------------------------------
{
	SetEndPointAddress(Endpoint);
}


//-----------------------------------------------------------------------------
KTCPEndPoint KIOStreamSocket::GetLocalEndPoint()
//-----------------------------------------------------------------------------
{
	// asked of the socket itself: that holds for every kind of stream that
	// has one (TCP, TLS, QUIC), whoever opened it and in whichever role
	sockaddr_storage Address {};
	socklen_t        iLen = sizeof(Address);

	if (::getsockname(GetNativeSocket(), reinterpret_cast<sockaddr*>(&Address), &iLen) != 0)
	{
		// not open, or no socket at all (a wrapped std::iostream)
		return {};
	}

	switch (Address.ss_family)
	{
		case AF_INET:
		{
			auto& in4 = reinterpret_cast<const sockaddr_in&>(Address);
			return KTCPEndPoint(KIPAddress(KIPAddress4(in4)), ntohs(in4.sin_port));
		}

		case AF_INET6:
		{
			auto& in6 = reinterpret_cast<const sockaddr_in6&>(Address);
			return KTCPEndPoint(KIPAddress(KIPAddress6(in6)), ntohs(in6.sin6_port));
		}

		default:
			// a unix domain socket: the end that connected has no name
			return {};
	}

} // GetLocalEndPoint

//-----------------------------------------------------------------------------
std::unique_ptr<KIOStreamSocket> KIOStreamSocket::Create(const KURL& URL, bool bForceTLS, KStreamOptions Options, KStringView sTLSHostname)
//-----------------------------------------------------------------------------
{
#ifdef DEKAF2_HAS_UNIX_SOCKETS
	if (URL.Protocol == url::KProtocol::UNIX)
	{
		return std::make_unique<KUnixStream>(URL.Path.get(), Options);
	}
#endif

	url::KPort Port = URL.Port;

	if (Port.empty())
	{
		Port = KString::to_string(URL.Protocol.DefaultPort());
	}

	if (URL.Protocol.WrapInTLS() ||
	    (URL.Protocol == url::KProtocol::UNDEFINED && url::KProtocol::WrapInTLS(Port.get())) ||
	    bForceTLS)
	{
#if DEKAF2_HAS_NGTCP2
		if (Options.IsSet(KStreamOptions::RequestHTTP3))
		{
			// QUIC handshakes in Connect(), so the identity has to be known before
			auto Stream = std::make_unique<KQuicStream>();
			Stream->SetTLSHostname(sTLSHostname);
			Stream->Connect(KTCPEndPoint(URL.Domain, Port), Options);
			return Stream;
		}
		else
#endif
		{
			// TLS handshakes with the first I/O, the identity can still be set after the connect
			auto Stream = std::make_unique<KTLSStream>(KTCPEndPoint(URL.Domain, Port), Options);
			Stream->SetTLSHostname(sTLSHostname);
			return Stream;
		}
	}
	else // NOLINT: we want the else after return..
	{
		return std::make_unique<KTCPStream>(KTCPEndPoint(URL.Domain, Port), Options);
	}

} // Create

//-----------------------------------------------------------------------------
std::unique_ptr<KIOStreamSocket> KIOStreamSocket::Create(std::iostream& IOStream)
//-----------------------------------------------------------------------------
{
	return std::make_unique<KIOStreamSocketAdaptor>(IOStream);

} // Create

DEKAF2_NAMESPACE_END
