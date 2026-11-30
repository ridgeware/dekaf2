/*
 //
 // DEKAF(tm): Lighter, Faster, Smarter (tm)
 //
 // Copyright (c) 2025, Ridgeware, Inc.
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

#include <dekaf2/http/websocket/kwebsocketclient.h>
#include <dekaf2/http/server/khttperror.h>
#include <dekaf2/core/strings/kstringutils.h>
#include <dekaf2/http/websocket/kwebsocket.h>

DEKAF2_NAMESPACE_BEGIN

//-----------------------------------------------------------------------------
KWebSocketClient::KWebSocketClient(KHTTPStreamOptions Options)
//-----------------------------------------------------------------------------
// we can only use HTTP/1.1 for now
: KWebClient(Options.Unset(KStreamOptions::RequestHTTP2 | KStreamOptions::RequestHTTP3))
{
	// per default, allow proxy configuration through environment
	KHTTPClient::AutoConfigureProxy(true);
	KWebClient::AllowQueryToWWWFormConversion(false);
	KWebClient::RequestCompression(false);
	KWebClient::AllowCompression(false);

} // ctor

//-----------------------------------------------------------------------------
KWebSocketClient::KWebSocketClient(KURL URL, KHTTPStreamOptions Options)
//-----------------------------------------------------------------------------
: KWebSocketClient(Options)
{
	SetURL(std::move(URL), Options);

} // ctor

//-----------------------------------------------------------------------------
KWebSocketClient& KWebSocketClient::SetURL(KURL URL, KHTTPStreamOptions Options)
//-----------------------------------------------------------------------------
{
	m_URL = std::move(URL);

	// do not clear the query part - we will use it if it is set
	m_URL.Fragment.clear();

	SetStreamOptions(Options);

	return *this;

} // SetURL

//-----------------------------------------------------------------------------
KWebSocketClient& KWebSocketClient::SetStreamOptions(KHTTPStreamOptions Options)
//-----------------------------------------------------------------------------
{
	// the RFC 6455 handshake only exists on HTTP/1.1 - on a negotiated h2/h3
	// connection the upgrade headers would be dropped
	KHTTPClient::SetStreamOptions(Options.Unset(KStreamOptions::RequestHTTP2 | KStreamOptions::RequestHTTP3));

	return *this;

} // SetStreamOptions

//-----------------------------------------------------------------------------
void KWebSocketClient::clear()
//-----------------------------------------------------------------------------
{
	m_sPath.clear();
	m_Query.clear();
	base::clear();

} // clear

//-----------------------------------------------------------------------------
KWebSocketClient& KWebSocketClient::Path(KString sPath)
//-----------------------------------------------------------------------------
{
	m_sPath = std::move(sPath);
	return *this;

} // Path

//-----------------------------------------------------------------------------
KWebSocketClient& KWebSocketClient::SetQuery(url::KQuery Query)
//-----------------------------------------------------------------------------
{
	m_Query = std::move(Query);
	return *this;

} // SetQuery

//-----------------------------------------------------------------------------
KWebSocketClient& KWebSocketClient::SetBinary (bool bYesNo)
//-----------------------------------------------------------------------------
{
	m_bIsBinary = bYesNo;
	return *this;
}

//-----------------------------------------------------------------------------
KWebSocketClient& KWebSocketClient::SetPerMessageDeflate (bool bYesNo, bool bClientNoContextTakeover, bool bServerNoContextTakeover)
//-----------------------------------------------------------------------------
{
	m_bRequestPMCE             = bYesNo;
	m_bClientNoContextTakeover = bClientNoContextTakeover;
	m_bServerNoContextTakeover = bServerNoContextTakeover;
	return *this;
}

//-----------------------------------------------------------------------------
KWebSocketClient& KWebSocketClient::AddHeader (KHTTPHeader Header, KStringView sValue)
//-----------------------------------------------------------------------------
{
	base::AddHeader(std::move(Header), sValue);
	return *this;

} // AddHeader


/* RFC 6455:

   The handshake from the client looks as follows:

        GET /chat HTTP/1.1
        Host: server.example.com
        Upgrade: websocket
        Connection: Upgrade
        Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==
        Origin: http://example.com
        Sec-WebSocket-Protocol: chat, superchat
        Sec-WebSocket-Version: 13

   The handshake from the server looks as follows:

        HTTP/1.1 101 Switching Protocols
        Upgrade: websocket
        Connection: Upgrade
        Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=
        Sec-WebSocket-Protocol: chat

 */
//-----------------------------------------------------------------------------
bool KWebSocketClient::Connect (KStringView sWebSocketProtocols)
//-----------------------------------------------------------------------------
{
	KString sError;
	KOutStringStream OutStream(sError);

	bool bResult { false };
	auto sClientSecKey = KWebSocket::GenerateClientSecKey();

	// a new connection starts without the unread input and the read state of a previous one
	m_sRXBuffer = KStringView{};
	m_ReadState = KWebSocket::ReadState::Success;

	AddHeader(KHTTPHeader::UPGRADE               , "websocket"   );
	AddHeader(KHTTPHeader::CONNECTION            , "Upgrade"     );
	AddHeader(KHTTPHeader::SEC_WEBSOCKET_KEY     , sClientSecKey );
	AddHeader(KHTTPHeader::SEC_WEBSOCKET_VERSION , "13"          );

	if (!sWebSocketProtocols.empty())
	{
		AddHeader(KHTTPHeader::SEC_WEBSOCKET_PROTOCOL, sWebSocketProtocols );
	}

	if (m_bRequestPMCE)
	{
		AddHeader(KHTTPHeader::SEC_WEBSOCKET_EXTENSIONS,
		          KWebSocketPMCE::BuildClientOffer(m_bClientNoContextTakeover, m_bServerNoContextTakeover));
	}

	if (m_URL.Protocol != url::KProtocol::UNIX)
	{
		KURL URL { m_URL };

		if (!m_sPath.empty())
		{
			if (m_sPath.front() != '/')
			{
				if (URL.Path.get().back() != '/')
				{
					URL.Path.get() += '/';
				}
			}

			URL.Path.get() += m_sPath;
		}

		if (!m_Query.empty())
		{
			URL.Query += m_Query;
		}
		
		bResult = KWebClient::HttpRequest(OutStream, URL, KHTTPMethod::GET);
	}
	else
	{
		// for unix socket connections we technically need two URLs,
		// one with the socket path (which is a file system path) and
		// one with the request path (which is a URL path)
		KURL RequestURL;
		RequestURL.Domain.get() = "localhost";
		RequestURL.Path.get() = '/';
		RequestURL.Path.get() += m_sPath;
		RequestURL.Query += m_Query;

		bResult = KWebClient::HttpRequest2Host(OutStream, m_URL, RequestURL, KHTTPMethod::GET);
	}

	if (!bResult)
	{
		if (!HasError())
		{
			if (sError.empty())
			{
				SetError("request failed");
			}
			else
			{
				SetError(sError);
			}
		}

		return false;
	}

	if (!KWebSocket::CheckForUpgradeResponse(sClientSecKey, sWebSocketProtocols, Response, WouldThrowOnError()))
	{
		return SetError("bad server response on upgrade request");
	}

	// did the server accept permessage-deflate?
	if (m_bRequestPMCE)
	{
		auto Params = KWebSocketPMCE::ParseServerResponse(Response.Headers.Get(KHTTPHeader::SEC_WEBSOCKET_EXTENSIONS));

		if (Params.bEnabled)
		{
			m_PMCE = std::make_unique<KWebSocketPMCE>(std::move(Params), false);
		}
	}

	return true;

} // Connect

//-----------------------------------------------------------------------------
bool KWebSocketClient::Write(KInStream& stream, std::size_t len)
//-----------------------------------------------------------------------------
{
	if (!Good())
	{
		return false;
	}

	class KWebSocket::Frame OutFrame;

	if (m_PMCE)
	{
		// transparently compress, the frames take the output of the compressor as it comes
		return OutFrame.Write(Request.UnfilteredStream(), true, stream, m_bIsBinary, len, *m_PMCE);
	}

	return OutFrame.Write(Request.UnfilteredStream(), true, stream, m_bIsBinary, len);

} // Write

//-----------------------------------------------------------------------------
bool KWebSocketClient::Write(KString sBuffer)
//-----------------------------------------------------------------------------
{
	if (!Good())
	{
		return false;
	}

	if (!sBuffer.empty())
	{
		class KWebSocket::Frame OutFrame;

		if (m_PMCE)
		{
			// transparently compress and flag the frame with RSV1
			KString sCompressed;

			if (!m_PMCE->Compress(sBuffer, sCompressed))
			{
				return false;
			}

			OutFrame = KWebSocket::Frame(std::move(sCompressed), m_bIsBinary);
			OutFrame.SetRSV1(true);
		}
		else
		{
			OutFrame = KWebSocket::Frame(std::move(sBuffer), m_bIsBinary);
		}

		if (!OutFrame.Write(Request.UnfilteredStream(), true))
		{
			return false;
		}
	}

	return true;

} // Write

//-----------------------------------------------------------------------------
bool KWebSocketClient::Ping(KString sMessage)
//-----------------------------------------------------------------------------
{
	if (!Good())
	{
		return false;
	}

	class KWebSocket::Frame Frame;
	Frame.Ping(std::move(sMessage));

	// masking is required from client to server
	return Frame.Write(Request.UnfilteredStream(), true);

} // Ping

//-----------------------------------------------------------------------------
std::istream::int_type KWebSocketClient::Read()
//-----------------------------------------------------------------------------
{
	if (!GetNextFrameIfEmpty() ||
	    m_sRXBuffer.empty())
	{
		return std::istream::traits_type::eof();
	}

	auto ch = m_sRXBuffer.front();
	m_sRXBuffer.remove_prefix(1);
	return ch;

} // Read

//-----------------------------------------------------------------------------
std::size_t KWebSocketClient::Read(KOutStream& stream, std::size_t len)
//-----------------------------------------------------------------------------
{
	std::size_t iRead { 0 };

	if (len > 0)
	{
		if (!GetNextFrameIfEmpty())
		{
			return 0;
		}

		auto iFragment = std::min(m_sRXBuffer.size(), len);

		if (!stream.Write(m_sRXBuffer.data(), iFragment))
		{
			return 0;
		}

		m_sRXBuffer.remove_prefix(iFragment);

		iRead += iFragment;
		len   -= iFragment;
	}

	return iRead;

} // Read

//-----------------------------------------------------------------------------
bool KWebSocketClient::GetNextFrameIfEmpty()
//-----------------------------------------------------------------------------
{
	if (m_sRXBuffer.empty())
	{
		if (m_ReadState == KWebSocket::ReadState::PeerClose)
		{
			// the server sends no more data after its Close frame (RFC 6455 5.5.1)
			return false;
		}

		if (!Good())
		{
			m_ReadState = KWebSocket::ReadState::Error;
			return false;
		}

		auto& Stream = *GetStream();

		for(;;)
		{
			// wait for input before reading: a read that runs into the timeout closes
			// the connection, a timeout of this wait leaves it intact
			if (!Stream.IsReadReady(Stream.GetTimeout()))
			{
				// the wait sets a stream error for all its failure modes except an
				// expired timeout
				m_ReadState = Stream.HasError() ? KWebSocket::ReadState::Error : KWebSocket::ReadState::Timeout;
				return false;
			}

			m_RXFrame.clear();

			// a client masks its frames, also the automatic pong and close replies
			// written from within Read() (RFC 6455 5.1) - this also tells Read() that
			// the unmasked frames of the server are the expected ones
			if (!m_RXFrame.Read(Response.UnfilteredStream(), Request.UnfilteredStream(), true))
			{
				// the frame reader answers a Close frame and returns false
				m_ReadState = (m_RXFrame.Type() == KWebSocket::Frame::FrameType::Close)
				            ? KWebSocket::ReadState::PeerClose
				            : KWebSocket::ReadState::Error;
				return false;
			}

			bool bIsData { false };

			switch (m_RXFrame.Type())
			{
				// a fragmented message ends with the type Continuation
				case KWebSocket::Frame::FrameType::Text:
				case KWebSocket::Frame::FrameType::Binary:
				case KWebSocket::Frame::FrameType::Continuation:
					bIsData = true;
					break;

				// control frames are handled by the frame reader, their payload is no data
				case KWebSocket::Frame::FrameType::Ping:
				case KWebSocket::Frame::FrameType::Pong:
				case KWebSocket::Frame::FrameType::Close:
					break;
			}

			// simply skip empty input frames
			if (bIsData && !m_RXFrame.empty())
			{
				break;
			}
		}

		if (m_PMCE && m_RXFrame.IsCompressed())
		{
			// transparently decompress a permessage-deflate message
			m_sRXDecompressed.clear();

			if (!m_PMCE->Decompress(m_RXFrame.GetPayload(), m_sRXDecompressed))
			{
				m_ReadState = KWebSocket::ReadState::Error;
				return false;
			}

			m_sRXBuffer = m_sRXDecompressed;
		}
		else
		{
			m_sRXBuffer = m_RXFrame.GetPayload();
		}
	}

	m_ReadState = KWebSocket::ReadState::Success;

	return true;

} // GetNextFrameIfEmpty

//-----------------------------------------------------------------------------
std::size_t KWebSocketClient::Read(KStringRef& sBuffer, std::size_t len)
//-----------------------------------------------------------------------------
{
	std::size_t iRead { 0 };

	if (len > 0)
	{
		if (!GetNextFrameIfEmpty())
		{
			return 0;
		}

		iRead = std::min(m_sRXBuffer.size(), len);

		sBuffer.append(m_sRXBuffer.data(), iRead);

		m_sRXBuffer.remove_prefix(iRead);
	}

	return iRead;

} // Read

//-----------------------------------------------------------------------------
bool KWebSocketClient::ReadLine(KStringRef& sBuffer, std::size_t maxlen)
//-----------------------------------------------------------------------------
{
	sBuffer.clear();

	while (sBuffer.size() < maxlen)
	{
		if (!GetNextFrameIfEmpty())
		{
			switch (m_ReadState)
			{
				case KWebSocket::ReadState::Timeout:
					// The connection is alive, and the rest of the line may still come.
					// The receive buffer is empty now: what was read of the line becomes
					// its content again, for the next read of any kind.
					if (!sBuffer.empty())
					{
						m_sRXUnread = std::move(sBuffer);
						m_sRXBuffer = m_sRXUnread;
						sBuffer.clear();
					}

					return false;

				case KWebSocket::ReadState::PeerClose:
				case KWebSocket::ReadState::Error:
					// no more input will come: the characters after the last EOL are the last line
					return !sBuffer.empty();

				case KWebSocket::ReadState::Success:
					break;
			}

			return false;
		}

		auto sAvailable = m_sRXBuffer.substr(0, maxlen - sBuffer.size());
		auto iEOL       = sAvailable.find('\n');

		if (iEOL != KStringView::npos)
		{
			sBuffer.append(sAvailable.data(), iEOL + 1);
			m_sRXBuffer.remove_prefix(iEOL + 1);

			return true;
		}

		sBuffer.append(sAvailable.data(), sAvailable.size());
		m_sRXBuffer.remove_prefix(sAvailable.size());
	}

	// a line of the maximum size, or more
	return !sBuffer.empty();

} // ReadLine

DEKAF2_NAMESPACE_END
