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

#pragma once

/// @file kwebsocketclient.h
/// websocket client implementation

#include <dekaf2/core/strings/kstring.h>
#include <dekaf2/core/strings/kstringview.h>
#include <dekaf2/http/client/kwebclient.h>
#include <dekaf2/http/server/khttperror.h>
#include <dekaf2/http/websocket/kwebsocket.h>

DEKAF2_NAMESPACE_BEGIN

/// @addtogroup http_websocket
/// @{

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// websocket client implementation that connects and upgrades to a http(s) or ws(s) server
class DEKAF2_PUBLIC KWebSocketClient : protected KWebClient
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{

//----------
public:
//----------

	using self = KWebSocketClient;
	using base = KWebClient;

	/// Default ctor - call SetURL() before any request
	KWebSocketClient     (KHTTPStreamOptions = KHTTPStreamOptions{});

	/// Construct with URL to connect to, including basic REST path and basic query parms.
	/// The individual request path will be added to the basic path, same for query parms.
	KWebSocketClient     (KURL URL, KHTTPStreamOptions);

	/// Set URL to connect to, including basic REST path and basic query parms.
	/// The individual request path will be added to the basic path, same for query parms.
	self& SetURL    (KURL URL, KHTTPStreamOptions);

	/// Set stream options for the connection - requests for HTTP/2 or HTTP/3 are
	/// removed, the websocket handshake only exists on HTTP/1.1
	self& SetStreamOptions (KHTTPStreamOptions Options);

	/// Get the API URL, const version
	const KURL& GetURL() const      { return m_URL;                                              }

	/// Get the API URL, non-const version
	KURL& URL()                     { return m_URL;                                              }

	/// Send the upgrade request without body to the target
	/// Throws or sets error object for non-200 responses.
	/// @param sWebSocketProtocols requested web socket protocols, like "chat, superchat", comma separated, default empty
	bool Connect (KStringView sWebSocketProtocols = KStringView{});

	/// Set the Path for the upgrade request - will be appended to a base path set at the constructor
	self& Path      (KString sPath);
	/// Set the Query part for the next request
	self& SetQuery  (url::KQuery Query);
	/// Set binary mode, default is text mode
	self& SetBinary (bool bYesNo = true);
	/// Request the permessage-deflate (RFC 7692) extension on the next Connect(). If the server
	/// accepts it, messages are transparently compressed on Write() and decompressed on Read().
	/// @param bYesNo enable or disable the offer
	/// @param bClientNoContextTakeover offer to reset our (client) compressor after each message
	/// @param bServerNoContextTakeover ask the server to reset its compressor after each message
	/// @code
	/// KWebSocketClient Client(KURL("wss://example.com/chat"), KHTTPStreamOptions{});
	/// Client.SetPerMessageDeflate(true);
	/// if (Client.Connect()) { Client.Write("hello"); }   // sent compressed if the server accepted
	/// @endcode
	/// @see KWebSocketPMCE, KRESTServer (server side: Options::WebSocketDeflate)
	self& SetPerMessageDeflate (bool bYesNo = true, bool bClientNoContextTakeover = false, bool bServerNoContextTakeover = false);
	/// Add (overwrite) a request header to existing headers
	self& AddHeader(KHTTPHeader Header, KStringView sValue);

	/// Return a header's content from the response
	const KString& GetResponseHeader(KHTTPHeader Header) const { return Response.Headers.Get(Header); }

	/// clear all state except the ctor parameters - will be called automatically after a
	/// Request() and before the next setup of a request
	void clear ();

	// the web socket abstraction for reading and writing

	/// Write one message from a stream, in one or more frames with continuation. A stream
	/// without content sends nothing. With permessage-deflate the message is compressed.
	/// @param stream the stream to read the message from
	/// @param len the count of bytes to write, or npos to write until the stream ends
	/// @returns false without a connection, if the stream cannot be read, or if the write
	/// failed. If that happens after the first frame, the server has a part of the message:
	/// close the connection.
	bool Write(KInStream& stream, std::size_t len = npos);

	/// Write one message from a string, in one frame. An empty string sends nothing.
	/// @returns false without a connection, or if the write failed
	bool Write(KString sBuffer);

	/// send a ping frame to the server (the server answers with a pong)
	/// @param sMessage an optional payload returned with the pong
	bool Ping(KString sMessage = KString{});

	/// Read a character
	/// @returns std::istream::traits_type::eof() (== -1) if no input available - see GetReadState()
	std::istream::int_type Read();

	/// read into outstream, returns read character count - always only reads max one
	/// WebSocket frame. Returns 0 on timeout, received Close frame, or error - see GetReadState()
	std::size_t Read(KOutStream& stream, std::size_t len = npos);

	/// append to sBuffer, returns read character count - always only reads max one
	/// WebSocket frame. Returns 0 on timeout, received Close frame, or error - see GetReadState()
	std::size_t Read(KStringRef& sBuffer, std::size_t len = npos);

	/// @returns the reason for the outcome of the last Read() - after a Read() without
	/// result, a Timeout justifies reading again: the connection is still alive. The
	/// timeout is the one set with SetTimeout().
	KWebSocket::ReadState GetReadState() const { return m_ReadState; }

	/// Read one line into sBuffer, including EOL. The received messages count as one
	/// stream of characters: a line may span frames and messages, and a message may
	/// hold several lines.
	/// @param sBuffer receives the line, its previous content is dropped
	/// @param maxlen the maximum count of characters to read, a longer line is returned in parts
	/// @returns false if no line is available - see GetReadState(). After a Timeout
	/// the part of a line that was already received stays unread, and the next read
	/// gets it. When the connection ends, the characters after the last EOL are
	/// returned as a line, and GetReadState() tells the reason already.
	bool ReadLine(KStringRef& sBuffer, std::size_t maxlen = npos);

	// inherited protected methods lifted into public access

	using base::Good;
	using base::HttpSuccess;
	using base::HttpFailure;
	using base::GetStatusCode;
	using base::GetStatusString;
	using base::GetLastError;
	using base::HasError;
	using base::SetThrowOnError;
	using base::Authentication;
	using base::BasicAuthentication;
	using base::DigestAuthentication;
	using base::TokenAuthentication;
	using base::ClearAuthentication;
	using base::SetTimeout;
	using base::SetProxy;
	using base::AutoConfigureProxy;
	using base::AllowRedirects;
	using base::AllowConnectionRetry;
	using base::PropagateTraceContext;
	using base::GetPropagateTraceContext;
	using base::GetStreamOptions;
	using base::SetVerifyCerts;
	using base::GetVerifyCerts;
	using base::AcceptCookies;
	using base::GetCookies;
	using base::SetTimingCallback;
	using base::SetServiceSummary;
	using base::GetConnectedEndpoint;
	using base::GetEndpointAddress;
	using base::GetStream;

//----------
protected:
//----------

	bool GetNextFrameIfEmpty();

	KURL        m_URL;
	KString     m_sPath;
	url::KQuery m_Query;
	bool        m_bIsBinary { false };
	bool        m_bRequestPMCE { false };
	bool        m_bClientNoContextTakeover { false };
	bool        m_bServerNoContextTakeover { false };
	KWebSocket::ReadState m_ReadState { KWebSocket::ReadState::Success };
	std::unique_ptr<KWebSocketPMCE> m_PMCE;
	class KWebSocket::Frame m_RXFrame;
	KString     m_sRXDecompressed;          // holds the decompressed payload when permessage-deflate is active
	KString     m_sRXUnread;                // holds the start of a line that ReadLine() could not complete before a timeout
	KStringView m_sRXBuffer;

}; // KWebSocketClient


/// @}

DEKAF2_NAMESPACE_END
