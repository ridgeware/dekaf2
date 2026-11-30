#include "catch.hpp"
#include <dekaf2/http/websocket/kwebsocket.h>
#include <dekaf2/http/websocket/kwebsocketclient.h>
#include <dekaf2/rest/framework/krest.h>
#include <dekaf2/io/streams/kstringstream.h>
#include <dekaf2/core/strings/kstring.h>
#include <dekaf2/core/format/kformat.h>
#include <dekaf2/http/protocol/khttp_request.h>
#include <dekaf2/http/protocol/khttp_response.h>
#include <dekaf2/system/os/ksystem.h>
#include <dekaf2/net/tcp/ktcpserver.h>
#include <dekaf2/net/util/kiostreamsocket.h>
#include <dekaf2/system/filesystem/kfilesystem.h>
#include <dekaf2/io/readwrite/kreader.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <future>
#include <memory>
#include <random>
#include <set>
#include <thread>
#include <vector>

using namespace dekaf2;

namespace {

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
// hands the accepted raw socket over to the test instead of running a protocol
class KSocketHandoverServer : public KTCPServer
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{
public:

	KSocketHandoverServer(uint16_t iPort)
	: KTCPServer(iPort, false, 2)
	{
	}

	std::unique_ptr<KIOStreamSocket> WaitForSocket()
	{
		return m_Promise.get_future().get();
	}

protected:

	virtual void Session(std::unique_ptr<KIOStreamSocket>& Stream) override
	{
		m_Promise.set_value(std::move(Stream));
	}

private:

	std::promise<std::unique_ptr<KIOStreamSocket>> m_Promise;

}; // KSocketHandoverServer

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
// a connected (server, client) pair of websockets over loopback TCP
struct KWebSocketPair
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{
	KWebSocketPair(uint16_t iPort)
	: Server(iPort)
	{
		Server.Start(chrono::seconds(2), false);

		auto ClientStream = KIOStreamSocket::Create(KURL(kFormat("http://127.0.0.1:{}", iPort)));
		auto ServerStream = Server.WaitForSocket();

		if (ClientStream && ClientStream->Good() && ServerStream && ServerStream->Good())
		{
			pServer = KWebSocket::Create(ServerStream, [](KWebSocket&){}, false);
			pClient = std::make_shared<KWebSocket>(ClientStream, [](KWebSocket&){}, true);
		}
	}

	KSocketHandoverServer       Server;
	std::shared_ptr<KWebSocket> pServer;
	std::shared_ptr<KWebSocket> pClient;

}; // KWebSocketPair

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
// answers the upgrade request of a websocket client, then hands the socket
// over to the test
class KWebSocketHandoverServer : public KSocketHandoverServer
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{
public:

	using KSocketHandoverServer::KSocketHandoverServer;

protected:

	virtual void Session(std::unique_ptr<KIOStreamSocket>& Stream) override
	{
		KInHTTPRequest Request(*Stream);

		if (Request.Parse())
		{
			Stream->Write(kFormat("HTTP/1.1 101 Switching Protocols\r\n"
			                      "Upgrade: websocket\r\n"
			                      "Connection: Upgrade\r\n"
			                      "Sec-WebSocket-Accept: {}\r\n\r\n",
			                      KWebSocket::GenerateServerSecKeyResponse(Request.Headers.Get(KHTTPHeader::SEC_WEBSOCKET_KEY), false)));
			Stream->Flush();
		}

		KSocketHandoverServer::Session(Stream);
	}

}; // KWebSocketHandoverServer

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
// a KWebSocketClient connected over loopback TCP to a KWebSocket of the test,
// which plays the server
struct KWebSocketClientPair
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{
	KWebSocketClientPair(uint16_t iPort, KDuration ClientTimeout)
	: Server(iPort)
	, Client(KURL(kFormat("ws://127.0.0.1:{}/", iPort)), KHTTPStreamOptions{})
	{
		Server.Start(chrono::seconds(2), false);
		Client.SetTimeout(ClientTimeout);

		// the server answers the upgrade request in its own thread
		if (Client.Connect())
		{
			auto ServerStream = Server.WaitForSocket();

			if (ServerStream && ServerStream->Good())
			{
				pServer = KWebSocket::Create(ServerStream, [](KWebSocket&){}, false);
				pServer->SetReadTimeout(chrono::seconds(2));
			}
		}
	}

	KWebSocketHandoverServer    Server;
	KWebSocketClient            Client;
	std::shared_ptr<KWebSocket> pServer;

}; // KWebSocketClientPair

} // end of anonymous namespace

TEST_CASE("KWebSocket")
{
	SECTION("FrameTypeToString")
	{
		CHECK ( KWebSocket::FrameHeader::FrameTypeToString(KWebSocket::FrameHeader::Text)         == "Text"         );
		CHECK ( KWebSocket::FrameHeader::FrameTypeToString(KWebSocket::FrameHeader::Binary)       == "Binary"       );
		CHECK ( KWebSocket::FrameHeader::FrameTypeToString(KWebSocket::FrameHeader::Ping)         == "Ping"         );
		CHECK ( KWebSocket::FrameHeader::FrameTypeToString(KWebSocket::FrameHeader::Pong)         == "Pong"         );
		CHECK ( KWebSocket::FrameHeader::FrameTypeToString(KWebSocket::FrameHeader::Close)        == "Close"        );
		CHECK ( KWebSocket::FrameHeader::FrameTypeToString(KWebSocket::FrameHeader::Continuation) == "Continuation" );
	}

	SECTION("client never requests h2/h3")
	{
		// the RFC 6455 handshake only exists on HTTP/1.1 - the client has to
		// remove h2/h3 requests from the stream options on every path they
		// can be set through

		static constexpr auto h2h3 = KStreamOptions::RequestHTTP2 | KStreamOptions::RequestHTTP3;

		{
			// options ctor
			KWebSocketClient Client { KHTTPStreamOptions { KStreamOptions::DefaultsForHTTP } };
			CHECK_FALSE ( Client.GetStreamOptions().IsSet(KStreamOptions::RequestHTTP2) );
			CHECK_FALSE ( Client.GetStreamOptions().IsSet(KStreamOptions::RequestHTTP3) );
		}
		{
			// URL ctor
			KWebSocketClient Client { KURL("wss://example.com/chat"), KHTTPStreamOptions { KStreamOptions::DefaultsForHTTP | KStreamOptions::RequestHTTP3 } };
			CHECK_FALSE ( Client.GetStreamOptions().IsSet(KStreamOptions::RequestHTTP2) );
			CHECK_FALSE ( Client.GetStreamOptions().IsSet(KStreamOptions::RequestHTTP3) );
		}
		{
			// SetURL and SetStreamOptions
			KWebSocketClient Client { KHTTPStreamOptions{} };
			Client.SetURL(KURL("wss://example.com/chat"), KHTTPStreamOptions { KStreamOptions::DefaultsForHTTP });
			CHECK_FALSE ( Client.GetStreamOptions().IsSet(KStreamOptions::RequestHTTP2) );
			CHECK_FALSE ( Client.GetStreamOptions().IsSet(KStreamOptions::RequestHTTP3) );

			Client.SetStreamOptions(KHTTPStreamOptions { h2h3 });
			CHECK_FALSE ( Client.GetStreamOptions().IsSet(KStreamOptions::RequestHTTP2) );
			CHECK_FALSE ( Client.GetStreamOptions().IsSet(KStreamOptions::RequestHTTP3) );
		}
	}

	SECTION("StatusCodeToString")
	{
		CHECK ( KWebSocket::FrameHeader::StatusCodeToString(1000) == "Normal Closure"       );
		CHECK ( KWebSocket::FrameHeader::StatusCodeToString(1001) == "Going Away"           );
		CHECK ( KWebSocket::FrameHeader::StatusCodeToString(1002) == "Protocol Error"       );
		CHECK ( KWebSocket::FrameHeader::StatusCodeToString(1007) == "Invalid Payload Data" );
		CHECK ( KWebSocket::FrameHeader::StatusCodeToString(1011) == "Internal Server Error");
		CHECK ( KWebSocket::FrameHeader::StatusCodeToString(9999) == "unknown status"       );
	}

	SECTION("sec-key generation")
	{
		auto sKey = KWebSocket::GenerateClientSecKey();

		CHECK ( sKey.size() == 24 );

		if (sKey.size() == 24)
		{
			// the last two bytes are always '='
			CHECK ( sKey[22] == '=' );
			CHECK ( sKey[23] == '=' );
		}

		CHECK ( KWebSocket::ClientSecKeyLooksValid(sKey, true) );
	}

	SECTION("sec-key validation")
	{
		// valid key
		CHECK ( KWebSocket::ClientSecKeyLooksValid("dGhlIHNhbXBsZSBub25jZQ==", false) == true  );
		// wrong size
		CHECK ( KWebSocket::ClientSecKeyLooksValid("tooshort==", false)               == false );
		// right size but not base64 ending
		CHECK ( KWebSocket::ClientSecKeyLooksValid("dGhlIHNhbXBsZSBub25jZXY=", false) == false );
	}

	SECTION("sec-key response - RFC 6455 sample")
	{
		// following is the sample key combo from RFC 6455
		KString sClientKey = "dGhlIHNhbXBsZSBub25jZQ==";
		auto sServerKey    = KWebSocket::GenerateServerSecKeyResponse(sClientKey, true);
		CHECK ( sServerKey == "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=" );
	}

	SECTION("sec-key response - invalid key")
	{
		auto sServerKey = KWebSocket::GenerateServerSecKeyResponse("bad", false);
		CHECK ( sServerKey.empty() );
	}

	SECTION("server rejects an unmasked client frame")
	{
		// FIN + text, unmasked, 5 bytes payload
		KString sWire("\x81\x05Hello", 7);
		KString sOutBuf;
		KOutStringStream oss(sOutBuf);

		{
			// server role (we do not mask our tx): RFC 6455 5.1 demands failing the connection
			KInStringStream iss(sWire);
			KWebSocket::Frame RxFrame;
			CHECK ( RxFrame.Read(iss, oss, false) == false );
		}
		{
			// client role: servers send unmasked frames
			KInStringStream iss(sWire);
			KWebSocket::Frame RxFrame;
			CHECK ( RxFrame.Read(iss, oss, true) == true );
			CHECK ( RxFrame.GetPayload() == "Hello" );
		}
	}

	SECTION("oversized frame is rejected before allocation")
	{
		// FIN + text, masked, 64 bit length 0x7fffffffffffffff, mask key, no payload
		KString sWire("\x81\xff\x7f\xff\xff\xff\xff\xff\xff\xff\x01\x02\x03\x04", 14);
		KInStringStream iss(sWire);
		KString sOutBuf;
		KOutStringStream oss(sOutBuf);
		KWebSocket::Frame RxFrame;
		CHECK ( RxFrame.Read(iss, oss, false) == false );
	}

	SECTION("message size limit is configurable")
	{
		auto iDefault = KWebSocket::GetMaxMessageSize();
		CHECK ( iDefault == 16 * 1024 * 1024 );

		KWebSocket::SetMaxMessageSize(4);

		KWebSocket::Frame TxFrame(KWebSocket::FrameHeader::Text, "Hello");
		KString sWire;
		KOutStringStream oss(sWire);
		CHECK ( TxFrame.Write(oss, true) );

		KInStringStream iss(sWire);
		KString sOutBuf;
		KOutStringStream oss2(sOutBuf);
		KWebSocket::Frame RxFrame;
		CHECK ( RxFrame.Read(iss, oss2, false) == false );

		KWebSocket::SetMaxMessageSize(iDefault);
	}

	SECTION("Frame Text construction and round-trip")
	{
		KWebSocket::Frame TxFrame(KWebSocket::FrameHeader::Text, "Hello, WebSocket!");

		CHECK ( TxFrame.Type()     == KWebSocket::FrameHeader::Text );
		CHECK ( TxFrame.Finished() == true );
		CHECK ( TxFrame.size()     == 17 );
		CHECK ( TxFrame.GetPayload() == "Hello, WebSocket!" );

		// write to output stream
		KString sWire;
		KOutStringStream oss(sWire);
		CHECK ( TxFrame.Write(oss, false) );

		// read it back
		KInStringStream iss(sWire);
		KString sOutBuf;
		KOutStringStream oss2(sOutBuf);
		KWebSocket::Frame RxFrame;
		CHECK ( RxFrame.Read(iss, oss2, true) );
		CHECK ( RxFrame.Type()       == KWebSocket::FrameHeader::Text );
		CHECK ( RxFrame.GetPayload() == "Hello, WebSocket!" );
		CHECK ( RxFrame.Finished()   == true );
	}

	SECTION("Frame Binary construction and round-trip")
	{
		KString sData;
		for (int i = 0; i < 256; ++i)
		{
			sData += static_cast<char>(i);
		}

		KWebSocket::Frame TxFrame(KWebSocket::FrameHeader::Binary, sData);
		CHECK ( TxFrame.Type() == KWebSocket::FrameHeader::Binary );
		CHECK ( TxFrame.size() == 256 );

		KString sWire;
		KOutStringStream oss(sWire);
		CHECK ( TxFrame.Write(oss, false) );

		KInStringStream iss(sWire);
		KString sOutBuf;
		KOutStringStream oss2(sOutBuf);
		KWebSocket::Frame RxFrame;
		CHECK ( RxFrame.Read(iss, oss2, true) );
		CHECK ( RxFrame.Type()       == KWebSocket::FrameHeader::Binary );
		CHECK ( RxFrame.GetPayload() == sData );
	}

	SECTION("Frame empty payload round-trip")
	{
		KWebSocket::Frame TxFrame(KWebSocket::FrameHeader::Text, "");
		CHECK ( TxFrame.empty() );

		KString sWire;
		KOutStringStream oss(sWire);
		CHECK ( TxFrame.Write(oss, false) );

		KInStringStream iss(sWire);
		KString sOutBuf;
		KOutStringStream oss2(sOutBuf);
		KWebSocket::Frame RxFrame;
		CHECK ( RxFrame.Read(iss, oss2, true) );
		CHECK ( RxFrame.Type()       == KWebSocket::FrameHeader::Text );
		CHECK ( RxFrame.GetPayload() == "" );
	}

	SECTION("Frame medium payload (126..65535 bytes) round-trip")
	{
		// 16-bit extended length
		KString sData(200, 'M');

		KWebSocket::Frame TxFrame(KWebSocket::FrameHeader::Binary, sData);

		KString sWire;
		KOutStringStream oss(sWire);
		CHECK ( TxFrame.Write(oss, false) );

		// header should use 16-bit extended length: 2 + 2 = 4 byte header
		CHECK ( sWire.size() == 4 + 200 );

		KInStringStream iss(sWire);
		KString sOutBuf;
		KOutStringStream oss2(sOutBuf);
		KWebSocket::Frame RxFrame;
		CHECK ( RxFrame.Read(iss, oss2, true) );
		CHECK ( RxFrame.GetPayload() == sData );
	}

	SECTION("Frame large payload (>65535 bytes) round-trip")
	{
		// 64-bit extended length
		KString sData(70000, 'L');

		KWebSocket::Frame TxFrame(KWebSocket::FrameHeader::Binary, sData);

		KString sWire;
		KOutStringStream oss(sWire);
		CHECK ( TxFrame.Write(oss, false) );

		// header should use 64-bit extended length: 2 + 8 = 10 byte header
		CHECK ( sWire.size() == 10 + 70000 );

		KInStringStream iss(sWire);
		KString sOutBuf;
		KOutStringStream oss2(sOutBuf);
		KWebSocket::Frame RxFrame;
		CHECK ( RxFrame.Read(iss, oss2, true) );
		CHECK ( RxFrame.GetPayload() == sData );
	}

	SECTION("Frame masking round-trip")
	{
		KString sPayload = "Masked payload test";

		KWebSocket::Frame TxFrame(KWebSocket::FrameHeader::Text, sPayload);

		// write with masking (client-to-server)
		KString sWire;
		KOutStringStream oss(sWire);
		CHECK ( TxFrame.Write(oss, true) );

		// masked frame should be larger (4 extra bytes for mask key)
		// 2 (header) + 4 (mask) + 19 (payload) = 25
		CHECK ( sWire.size() == 25 );

		// read it back (will unmask automatically)
		KInStringStream iss(sWire);
		KString sOutBuf;
		KOutStringStream oss2(sOutBuf);
		KWebSocket::Frame RxFrame;
		CHECK ( RxFrame.Read(iss, oss2, false) );
		CHECK ( RxFrame.GetPayload() == sPayload );
	}

	SECTION("Frame Ping round-trip")
	{
		KWebSocket::Frame TxFrame(KWebSocket::FrameHeader::Ping, "ping-data");

		KString sWire;
		KOutStringStream oss(sWire);
		CHECK ( TxFrame.Write(oss, false) );

		// Frame::Read returns the Ping frame directly (auto-sends Pong)
		KInStringStream iss(sWire);
		KString sPongOutput;
		KOutStringStream oss2(sPongOutput);
		KWebSocket::Frame RxFrame;
		CHECK ( RxFrame.Read(iss, oss2, true) );

		CHECK ( RxFrame.Type()       == KWebSocket::FrameHeader::Ping );
		CHECK ( RxFrame.GetPayload() == "ping-data" );

		// a Pong response should have been written to the output
		CHECK ( sPongOutput.size() > 0 );
	}

	SECTION("Frame Close round-trip")
	{
		KWebSocket::Frame TxFrame;
		TxFrame.Close(1000, "normal");

		CHECK ( TxFrame.Type() == KWebSocket::FrameHeader::Close );

		KString sWire;
		KOutStringStream oss(sWire);
		CHECK ( TxFrame.Write(oss, false) );

		KInStringStream iss(sWire);
		KString sCloseReply;
		KOutStringStream oss2(sCloseReply);
		KWebSocket::Frame RxFrame;
		// Read returns false on Close (connection terminated)
		CHECK ( RxFrame.Read(iss, oss2, true) == false );
		CHECK ( RxFrame.GetStatusCode() == 1000 );
		// the close reply should have been written
		CHECK ( sCloseReply.size() > 0 );
	}

	SECTION("Frame close without reason")
	{
		KWebSocket::Frame TxFrame;
		TxFrame.Close(1001);

		KString sWire;
		KOutStringStream oss(sWire);
		CHECK ( TxFrame.Write(oss, false) );

		KInStringStream iss(sWire);
		KString sCloseReply;
		KOutStringStream oss2(sCloseReply);
		KWebSocket::Frame RxFrame;
		CHECK ( RxFrame.Read(iss, oss2, true) == false );
		CHECK ( RxFrame.GetStatusCode() == 1001 );
	}

	SECTION("Frame clear")
	{
		KWebSocket::Frame Frame(KWebSocket::FrameHeader::Text, "hello");
		CHECK ( Frame.size() > 0 );
		Frame.clear();
		CHECK ( Frame.size()   == 0 );
		CHECK ( Frame.empty()  == true );
		CHECK ( Frame.Type()   == KWebSocket::FrameHeader::Continuation );
	}

	SECTION("Streaming write round-trip")
	{
		// test the streaming Write(OutStream, bMaskTx, InStream, bIsBinary, len)
		KString sPayload = "streaming payload data for websocket test";

		KInStringStream PayloadStream(sPayload);
		KWebSocket::Frame TxFrame;

		KString sWire;
		KOutStringStream oss(sWire);
		CHECK ( TxFrame.Write(oss, false, PayloadStream, false, sPayload.size()) );

		// read it back
		KInStringStream iss(sWire);
		KString sOutBuf;
		KOutStringStream oss2(sOutBuf);
		KWebSocket::Frame RxFrame;
		CHECK ( RxFrame.Read(iss, oss2, true) );
		CHECK ( RxFrame.Type()       == KWebSocket::FrameHeader::Text );
		CHECK ( RxFrame.GetPayload() == sPayload );
	}

	SECTION("Multiple text frames in sequence")
	{
		KString sWire;
		KOutStringStream oss(sWire);

		KWebSocket::Frame Frame1(KWebSocket::FrameHeader::Text, "first");
		CHECK ( Frame1.Write(oss, false) );

		KWebSocket::Frame Frame2(KWebSocket::FrameHeader::Text, "second");
		CHECK ( Frame2.Write(oss, false) );

		KInStringStream iss(sWire);
		KString sOutBuf;
		KOutStringStream oss2(sOutBuf);

		KWebSocket::Frame RxFrame1;
		CHECK ( RxFrame1.Read(iss, oss2, true) );
		CHECK ( RxFrame1.GetPayload() == "first" );

		KWebSocket::Frame RxFrame2;
		CHECK ( RxFrame2.Read(iss, oss2, true) );
		CHECK ( RxFrame2.GetPayload() == "second" );
	}

	SECTION("CheckForUpgradeRequest - valid")
	{
		KInHTTPRequest Request;
		Request.Method = KHTTPMethod::GET;
		Request.SetHTTPVersion(KHTTPVersion::http11);
		Request.Headers.Set(KHTTPHeader::UPGRADE, "websocket");
		Request.Headers.Set(KHTTPHeader::CONNECTION, "Upgrade");
		Request.Headers.Set(KHTTPHeader::SEC_WEBSOCKET_VERSION, "13");
		Request.Headers.Set(KHTTPHeader::SEC_WEBSOCKET_KEY, "dGhlIHNhbXBsZSBub25jZQ==");

		CHECK ( KWebSocket::CheckForUpgradeRequest(Request, false) == true );
	}

	SECTION("CheckForUpgradeRequest - no upgrade header")
	{
		KInHTTPRequest Request;
		Request.Method = KHTTPMethod::GET;
		Request.SetHTTPVersion(KHTTPVersion::http11);
		Request.Headers.Set(KHTTPHeader::CONNECTION, "Upgrade");
		Request.Headers.Set(KHTTPHeader::SEC_WEBSOCKET_VERSION, "13");

		CHECK ( KWebSocket::CheckForUpgradeRequest(Request, false) == false );
	}

	SECTION("CheckForUpgradeRequest - wrong method")
	{
		KInHTTPRequest Request;
		Request.Method = KHTTPMethod::POST;
		Request.SetHTTPVersion(KHTTPVersion::http11);
		Request.Headers.Set(KHTTPHeader::UPGRADE, "websocket");
		Request.Headers.Set(KHTTPHeader::CONNECTION, "Upgrade");
		Request.Headers.Set(KHTTPHeader::SEC_WEBSOCKET_VERSION, "13");

		CHECK ( KWebSocket::CheckForUpgradeRequest(Request, false) == false );
	}

	SECTION("CheckForUpgradeRequest - wrong version")
	{
		KInHTTPRequest Request;
		Request.Method = KHTTPMethod::GET;
		Request.SetHTTPVersion(KHTTPVersion::http11);
		Request.Headers.Set(KHTTPHeader::UPGRADE, "websocket");
		Request.Headers.Set(KHTTPHeader::CONNECTION, "Upgrade");
		Request.Headers.Set(KHTTPHeader::SEC_WEBSOCKET_VERSION, "12");

		CHECK ( KWebSocket::CheckForUpgradeRequest(Request, false) == false );
	}

	SECTION("CheckForUpgradeRequest - missing Connection: Upgrade")
	{
		KInHTTPRequest Request;
		Request.Method = KHTTPMethod::GET;
		Request.SetHTTPVersion(KHTTPVersion::http11);
		Request.Headers.Set(KHTTPHeader::UPGRADE, "websocket");
		Request.Headers.Set(KHTTPHeader::CONNECTION, "keep-alive");
		Request.Headers.Set(KHTTPHeader::SEC_WEBSOCKET_VERSION, "13");

		CHECK ( KWebSocket::CheckForUpgradeRequest(Request, false) == false );
	}

	SECTION("CheckForUpgradeRequest - wrong HTTP version")
	{
		KInHTTPRequest Request;
		Request.Method = KHTTPMethod::GET;
		Request.SetHTTPVersion(KHTTPVersion::http2);
		Request.Headers.Set(KHTTPHeader::UPGRADE, "websocket");
		Request.Headers.Set(KHTTPHeader::CONNECTION, "Upgrade");
		Request.Headers.Set(KHTTPHeader::SEC_WEBSOCKET_VERSION, "13");

		CHECK ( KWebSocket::CheckForUpgradeRequest(Request, false) == false );
	}

	SECTION("Payload exactly 125 bytes - small header")
	{
		KString sData(125, 'S');
		KWebSocket::Frame TxFrame(KWebSocket::FrameHeader::Text, sData);

		KString sWire;
		KOutStringStream oss(sWire);
		CHECK ( TxFrame.Write(oss, false) );

		// 2-byte header + 125 payload
		CHECK ( sWire.size() == 2 + 125 );

		KInStringStream iss(sWire);
		KString sOutBuf;
		KOutStringStream oss2(sOutBuf);
		KWebSocket::Frame RxFrame;
		CHECK ( RxFrame.Read(iss, oss2, true) );
		CHECK ( RxFrame.GetPayload() == sData );
	}

	SECTION("Payload exactly 126 bytes - 16-bit length header")
	{
		KString sData(126, 'M');
		KWebSocket::Frame TxFrame(KWebSocket::FrameHeader::Text, sData);

		KString sWire;
		KOutStringStream oss(sWire);
		CHECK ( TxFrame.Write(oss, false) );

		// 2 + 2 (16-bit ext length) + 126 payload = 130
		CHECK ( sWire.size() == 4 + 126 );

		KInStringStream iss(sWire);
		KString sOutBuf;
		KOutStringStream oss2(sOutBuf);
		KWebSocket::Frame RxFrame;
		CHECK ( RxFrame.Read(iss, oss2, true) );
		CHECK ( RxFrame.GetPayload() == sData );
	}

	SECTION("Payload exactly 65535 bytes - max 16-bit length")
	{
		KString sData(65535, 'X');
		KWebSocket::Frame TxFrame(KWebSocket::FrameHeader::Binary, sData);

		KString sWire;
		KOutStringStream oss(sWire);
		CHECK ( TxFrame.Write(oss, false) );

		// 2 + 2 (16-bit ext length) + 65535 payload
		CHECK ( sWire.size() == 4 + 65535 );

		KInStringStream iss(sWire);
		KString sOutBuf;
		KOutStringStream oss2(sOutBuf);
		KWebSocket::Frame RxFrame;
		CHECK ( RxFrame.Read(iss, oss2, true) );
		CHECK ( RxFrame.GetPayload() == sData );
	}

	SECTION("Payload exactly 65536 bytes - 64-bit length header")
	{
		KString sData(65536, 'Y');
		KWebSocket::Frame TxFrame(KWebSocket::FrameHeader::Binary, sData);

		KString sWire;
		KOutStringStream oss(sWire);
		CHECK ( TxFrame.Write(oss, false) );

		// 2 + 8 (64-bit ext length) + 65536 payload
		CHECK ( sWire.size() == 10 + 65536 );

		KInStringStream iss(sWire);
		KString sOutBuf;
		KOutStringStream oss2(sOutBuf);
		KWebSocket::Frame RxFrame;
		CHECK ( RxFrame.Read(iss, oss2, true) );
		CHECK ( RxFrame.GetPayload() == sData );
	}

	SECTION("Masked medium payload round-trip")
	{
		KString sData(300, 'Z');

		KWebSocket::Frame TxFrame(KWebSocket::FrameHeader::Binary, sData);

		KString sWire;
		KOutStringStream oss(sWire);
		CHECK ( TxFrame.Write(oss, true) );

		// 2 + 2 (16-bit ext) + 4 (mask) + 300 = 308
		CHECK ( sWire.size() == 308 );

		KInStringStream iss(sWire);
		KString sOutBuf;
		KOutStringStream oss2(sOutBuf);
		KWebSocket::Frame RxFrame;
		CHECK ( RxFrame.Read(iss, oss2, false) );
		CHECK ( RxFrame.GetPayload() == sData );
	}

	SECTION("Pong frame round-trip")
	{
		KWebSocket::Frame TxFrame(KWebSocket::FrameHeader::Pong, "pong-response");

		KString sWire;
		KOutStringStream oss(sWire);
		CHECK ( TxFrame.Write(oss, false) );

		// Frame::Read returns the Pong frame directly
		KInStringStream iss(sWire);
		KString sOutBuf;
		KOutStringStream oss2(sOutBuf);
		KWebSocket::Frame RxFrame;
		CHECK ( RxFrame.Read(iss, oss2, true) );
		CHECK ( RxFrame.Type()       == KWebSocket::FrameHeader::Pong );
		CHECK ( RxFrame.GetPayload() == "pong-response" );
	}
}

// A Frame subclass with a 4-byte preamble, like KTunnel::Message
class PreambleFrame : public KWebSocket::Frame
{
public:
	PreambleFrame() = default;
	PreambleFrame(uint8_t type, uint32_t channel, KString sPayload)
	: Frame(FrameType::Binary, std::move(sPayload), true)
	{
		m_Preamble[0] = static_cast<char>(type);
		m_Preamble[1] = static_cast<char>((channel >> 16) & 0xff);
		m_Preamble[2] = static_cast<char>((channel >>  8) & 0xff);
		m_Preamble[3] = static_cast<char>( channel        & 0xff);
	}

	std::size_t GetPreambleSize() const override { return m_Preamble.size(); }
	char*       GetPreambleBuf()  const override { return m_Preamble.data(); }

	uint8_t  GetType()    const { return static_cast<uint8_t>(m_Preamble[0]); }
	uint32_t GetChannel() const
	{
		return (static_cast<uint32_t>(static_cast<uint8_t>(m_Preamble[1])) << 16) |
		       (static_cast<uint32_t>(static_cast<uint8_t>(m_Preamble[2])) <<  8) |
		        static_cast<uint32_t>(static_cast<uint8_t>(m_Preamble[3]));
	}

private:
	mutable std::array<char, 4> m_Preamble{};
};

TEST_CASE("KWebSocket Preamble")
{
	SECTION("Preamble round-trip without masking")
	{
		KString sPayload = "Basic dXNlcjpzZWNyZXQxMjM=";
		CHECK ( sPayload.size() == 26 );

		PreambleFrame TxFrame(1, 0, sPayload);
		CHECK ( TxFrame.GetType()    == 1 );
		CHECK ( TxFrame.GetChannel() == 0 );
		CHECK ( TxFrame.size()       == 26 );

		KString sWire;
		KOutStringStream oss(sWire);
		CHECK ( TxFrame.Write(oss, false) );
		// 2 (header) + 4 (preamble) + 26 (payload) = 32
		CHECK ( sWire.size() == 32 );

		KInStringStream iss(sWire);
		KString sOutBuf;
		KOutStringStream oss2(sOutBuf);
		PreambleFrame RxFrame;
		CHECK ( RxFrame.Read(iss, oss2, true) );

		CHECK ( RxFrame.GetType()    == 1 );
		CHECK ( RxFrame.GetChannel() == 0 );
		INFO  ( "payload size: " << RxFrame.size() << " expected: 26" );
		CHECK ( RxFrame.size()       == 26 );
		CHECK ( RxFrame.GetPayload() == sPayload );
	}

	SECTION("Preamble round-trip with masking (client to server)")
	{
		KString sPayload = "Basic dXNlcjpzZWNyZXQxMjM=";
		CHECK ( sPayload.size() == 26 );

		PreambleFrame TxFrame(1, 0, sPayload);

		KString sWire;
		KOutStringStream oss(sWire);
		CHECK ( TxFrame.Write(oss, true) );
		// 2 (header) + 4 (mask key) + 4 (preamble) + 26 (payload) = 36
		CHECK ( sWire.size() == 36 );

		KInStringStream iss(sWire);
		KString sOutBuf;
		KOutStringStream oss2(sOutBuf);
		PreambleFrame RxFrame;
		CHECK ( RxFrame.Read(iss, oss2, false) );

		CHECK ( RxFrame.GetType()    == 1 );
		CHECK ( RxFrame.GetChannel() == 0 );
		INFO  ( "payload size: " << RxFrame.size() << " expected: 26" );
		CHECK ( RxFrame.size()       == 26 );
		CHECK ( RxFrame.GetPayload() == sPayload );
	}

	SECTION("Preamble round-trip with non-zero channel and masking")
	{
		PreambleFrame TxFrame(7, 42, "hello tunnel");

		KString sWire;
		KOutStringStream oss(sWire);
		CHECK ( TxFrame.Write(oss, true) );

		KInStringStream iss(sWire);
		KString sOutBuf;
		KOutStringStream oss2(sOutBuf);
		PreambleFrame RxFrame;
		CHECK ( RxFrame.Read(iss, oss2, false) );

		CHECK ( RxFrame.GetType()    == 7 );
		CHECK ( RxFrame.GetChannel() == 42 );
		CHECK ( RxFrame.GetPayload() == "hello tunnel" );
	}

	SECTION("Preamble round-trip with medium payload and masking")
	{
		KString sPayload(200, 'X');
		PreambleFrame TxFrame(2, 1000, sPayload);

		KString sWire;
		KOutStringStream oss(sWire);
		CHECK ( TxFrame.Write(oss, true) );
		// 2 + 2 (16-bit ext) + 4 (mask) + 4 (preamble) + 200 (payload) = 212
		CHECK ( sWire.size() == 212 );

		KInStringStream iss(sWire);
		KString sOutBuf;
		KOutStringStream oss2(sOutBuf);
		PreambleFrame RxFrame;
		CHECK ( RxFrame.Read(iss, oss2, false) );

		CHECK ( RxFrame.GetType()    == 2 );
		CHECK ( RxFrame.GetChannel() == 1000 );
		CHECK ( RxFrame.size()       == 200 );
		CHECK ( RxFrame.GetPayload() == sPayload );
	}
}

namespace {

//-----------------------------------------------------------------------------
// drives one full lifecycle against a KWebSocketServer running behind a KREST
// server: connect, echo round-trips (exercising disarm/re-arm), a server initiated
// push and broadcast addressed by handle, and disconnect detection
void RunWebSocketServerTest(uint16_t iPort, std::size_t iWorkers, bool bDeflate = false, bool bTLS = false)
//-----------------------------------------------------------------------------
{
	KREST::Options Options;
	Options.Type                        = KREST::HTTP;
	Options.iPort                       = iPort;
	Options.Timeout                     = chrono::seconds(2);
	Options.bBlocking                   = false;
	// with TLS the server runs on a one-time self signed cert (which the client
	// accepts, it does not verify) - but never persist it into ~/.config
	Options.bCreateEphemeralCert        = bTLS;
	Options.bStoreEphemeralCert         = false;
	Options.iWebSocketWorkerThreads        = iWorkers;
	Options.iWebSocketMaxConcurrentWrites  = 2;   // exercise the capped writer work-class tag
	Options.WebSocketDeflate.bEnable       = bDeflate;

	std::atomic<KWebSocketServer*> pServer    { nullptr };
	std::atomic<std::size_t>       iHandle    { 0 };
	std::atomic<int>               iConnects  { 0 };
	std::atomic<int>               iCloses    { 0 };
	std::atomic<int>               iHandled   { 0 };
	std::atomic<bool>              bServerPMCE { false };

	KRESTRoutes Routes;
	Routes.AddRoute({ KHTTPMethod::GET, { KRESTRoute::Options::WEBSOCKET }, "/ws", [&](KRESTServer& http)
	{
		http.SetWebSocketHandler([&](KWebSocket& WebSocket)
		{
			// the handler must only see data messages, never Ping/Pong control frames
			++iHandled;
			// echo the received payload back to the client
			WebSocket.Write(WebSocket.GetFrame().GetPayload(), false);
		});
		http.SetWebSocketConnectHandler([&](KWebSocket& WebSocket)
		{
			pServer     = WebSocket.GetServer();
			iHandle     = WebSocket.GetHandle();
			bServerPMCE = WebSocket.HasPerMessageDeflate();
			++iConnects;
		});
		http.SetWebSocketCloseHandler([&](std::size_t)
		{
			++iCloses;
		});
	}});

	KREST Server;
	REQUIRE ( Server.Execute(Options, Routes) );

	{
		KWebSocketClient Client(KURL(kFormat("{}://localhost:{}/ws", bTLS ? "wss" : "ws", iPort)), KHTTPStreamOptions{});
		Client.SetTimeout(chrono::seconds(3));

		if (bDeflate)
		{
			Client.SetPerMessageDeflate(true);
		}

		REQUIRE ( Client.Connect() );

		// echo round-trip
		REQUIRE ( Client.Write("hello") );
		KStringRef sReply;
		Client.Read(sReply);
		CHECK ( sReply == "hello" );

		// a second message - verifies the socket was re-armed after the first
		REQUIRE ( Client.Write("world") );
		sReply.clear();
		Client.Read(sReply);
		CHECK ( sReply == "world" );

		// the connect handler runs before any message dispatch, so by now it has run
		CHECK ( iConnects.load() == 1 );
		REQUIRE ( pServer.load() != nullptr );
		CHECK ( iHandle.load()  != 0 );

		// permessage-deflate must have been negotiated end-to-end exactly when requested
		CHECK ( bServerPMCE.load() == bDeflate );

		// server-initiated push from this thread, addressing the connection by its handle
		CHECK ( pServer.load()->Send(iHandle.load(), "pushed", false) );
		KStringRef sPush;
		Client.Read(sPush);
		CHECK ( sPush == "pushed" );

		// broadcast (to the single connected client)
		CHECK ( pServer.load()->Broadcast("broadcast") == 1 );
		KStringRef sBroadcast;
		Client.Read(sBroadcast);
		CHECK ( sBroadcast == "broadcast" );

		// a rapid burst of server-initiated sends - in worker mode these are queued and
		// flushed asynchronously; verify they all arrive and keep their order
		for (int iMsg = 0; iMsg < 10; ++iMsg)
		{
			CHECK ( pServer.load()->Send(iHandle.load(), kFormat("msg{}", iMsg)) );
		}
		for (int iMsg = 0; iMsg < 10; ++iMsg)
		{
			KStringRef sBurst;
			Client.Read(sBurst);
			CHECK ( sBurst == kFormat("msg{}", iMsg) );
		}

		// a read without input times out, and the connection stays usable
		{
			Client.SetTimeout(chrono::milliseconds(200));
			KStringRef sNone;
			CHECK ( Client.Read(sNone) == 0 );
			CHECK ( Client.GetReadState() == KWebSocket::ReadState::Timeout );
			CHECK ( Client.Good() );
			Client.SetTimeout(chrono::seconds(3));

			CHECK ( pServer.load()->Send(iHandle.load(), "after timeout", false) );
			KStringRef sAfter;
			Client.Read(sAfter);
			CHECK ( sAfter == "after timeout" );
			CHECK ( Client.GetReadState() == KWebSocket::ReadState::Success );
		}

		CHECK ( pServer.load()->size() == 1 );

		// send a ping (no read afterwards) - the server auto-answers with a pong, but the ping
		// must NOT reach the message handler. The iHandled check below (still == 2) verifies this.
		CHECK ( Client.Ping() );

		// give the reactor a moment to process and filter the ping
		for (int iWait = 0; iWait < 50 && iHandled.load() != 2; ++iWait)
		{
			kSleep(chrono::milliseconds(10));
		}
	}
	// the client is gone now - the socket is closed and the server should notice

	// wait (with a generous timeout) for the server to detect the disconnect
	for (int iWait = 0; iWait < 300 && iCloses.load() == 0; ++iWait)
	{
		kSleep(chrono::milliseconds(10));
	}

	CHECK ( iCloses.load() == 1 );

	// the handler must have been called exactly twice (for "hello" and "world"),
	// never for the ping we sent
	CHECK ( iHandled.load() == 2 );
}

//-----------------------------------------------------------------------------
// saturates a KWebSocketServer with concurrent echo traffic, server pushes, and
// a server-side close: several clients echo interleaved with broadcasts from
// another thread, so read services and queued writes compete for the
// per-connection ownership - lost, reordered, or corrupted messages fail
void RunWebSocketServerStressTest(uint16_t iPort, std::size_t iWorkers, bool bTLS = false)
//-----------------------------------------------------------------------------
{
	constexpr std::size_t iClients  { 6  };
	constexpr int         iMessages { 150 };

	KREST::Options Options;
	Options.Type                          = KREST::HTTP;
	Options.iPort                         = iPort;
	Options.Timeout                       = chrono::seconds(5);
	Options.bBlocking                     = false;
	// see RunWebSocketServerTest() on the ephemeral cert
	Options.bCreateEphemeralCert          = bTLS;
	Options.bStoreEphemeralCert           = false;
	Options.iWebSocketWorkerThreads       = iWorkers;
	Options.iWebSocketMaxConcurrentWrites = 2;

	std::atomic<KWebSocketServer*>          pServer { nullptr };
	std::atomic<int>                        iCloses { 0 };
	KThreadSafe<std::vector<std::size_t>>   Handles;

	KRESTRoutes Routes;
	Routes.AddRoute({ KHTTPMethod::GET, { KRESTRoute::Options::WEBSOCKET }, "/ws", [&](KRESTServer& http)
	{
		http.SetWebSocketHandler([](KWebSocket& WebSocket)
		{
			// echo from the owner thread - the supported in-handler write pattern
			WebSocket.Write(WebSocket.GetFrame().GetPayload(), false);
		});
		http.SetWebSocketConnectHandler([&](KWebSocket& WebSocket)
		{
			pServer = WebSocket.GetServer();
			Handles.unique()->push_back(WebSocket.GetHandle());
		});
		http.SetWebSocketCloseHandler([&](std::size_t)
		{
			++iCloses;
		});
	}});

	KREST Server;
	REQUIRE ( Server.Execute(Options, Routes) );

	std::atomic<int>  iEchoErrors  { 0 };
	std::atomic<int>  iDoneClients { 0 };
	std::atomic<bool> bStop        { false };

	std::vector<std::thread> Clients;

	for (std::size_t iClient = 0; iClient < iClients; ++iClient)
	{
		Clients.push_back(std::thread([&, iClient]()
		{
			KWebSocketClient Client(KURL(kFormat("{}://localhost:{}/ws", bTLS ? "wss" : "ws", iPort)), KHTTPStreamOptions{});
			Client.SetTimeout(chrono::seconds(5));

			if (!Client.Connect())
			{
				++iEchoErrors;
				++iDoneClients;
				return;
			}

			// half a KB of payload so several messages share a TCP segment now and then
			KString sFiller(512, static_cast<char>('a' + iClient));

			for (int iMsg = 0; iMsg < iMessages; ++iMsg)
			{
				auto sExpected = kFormat("c{}m{}-{}", iClient, iMsg, sFiller);

				if (!Client.Write(sExpected))
				{
					++iEchoErrors;
					break;
				}

				// read until our echo arrives - broadcasts may interleave at any point
				for(;;)
				{
					KStringRef sReply;

					if (!Client.Read(sReply))
					{
						++iEchoErrors;
						++iDoneClients;
						return;
					}

					if (sReply == sExpected)
					{
						break;
					}

					if (!KStringView(sReply).starts_with("bcast"))
					{
						// neither our echo nor a broadcast - something got lost or garbled
						++iEchoErrors;
						++iDoneClients;
						return;
					}
				}
			}

			// the echo phase is over - only now may the broadcaster stop and the
			// server side close us (incrementing later, at thread end, would
			// deadlock: the close we drain for is only sent once all clients
			// are accounted for)
			++iDoneClients;

			// keep reading broadcasts until the server closes the connection -
			// mind that the parameterless Read() returns eof (-1, truthy!) at
			// the end, so read into a string
			KStringRef sDrain;

			while (Client.Read(sDrain))
			{
			}
		}));
	}

	// hammer broadcasts from this thread while the echoes run
	std::size_t iBroadcasts { 0 };

	while (iDoneClients.load() < static_cast<int>(iClients) && !bStop.load())
	{
		pServer.load() ? pServer.load()->Broadcast("bcast") : 0;
		++iBroadcasts;
		kSleep(chrono::milliseconds(2));
	}

	for (auto& Client : Clients)
	{
		if (Client.joinable())
		{
			// close all connections from the server side once the echo phase is over
			if (pServer.load())
			{
				for (auto iHandle : *Handles.shared())
				{
					pServer.load()->Close(iHandle);
				}
			}

			bStop = true;
			Client.join();
		}
	}

	CHECK ( iEchoErrors.load() == 0 );
	CHECK ( iBroadcasts        >  0 );

	// every connection saw its server-side close
	for (int iWait = 0; iWait < 300 && iCloses.load() < static_cast<int>(iClients); ++iWait)
	{
		kSleep(chrono::milliseconds(10));
	}

	CHECK ( iCloses.load() == static_cast<int>(iClients) );
}

} // anonymous namespace

TEST_CASE("KWebSocketServer")
{
	SECTION("single thread mode")
	{
		RunWebSocketServerTest(6788, 0);
	}

	SECTION("worker thread pool")
	{
		RunWebSocketServerTest(6789, 4);
	}

	SECTION("permessage-deflate, single thread mode")
	{
		RunWebSocketServerTest(6790, 0, true);
	}

	SECTION("permessage-deflate, worker thread pool")
	{
		RunWebSocketServerTest(6791, 4, true);
	}

	SECTION("TLS, single thread mode")
	{
		RunWebSocketServerTest(6794, 0, false, true);
	}

	SECTION("TLS, worker thread pool")
	{
		RunWebSocketServerTest(6795, 4, false, true);
	}

	SECTION("concurrent echo, broadcast and close, single thread mode")
	{
		RunWebSocketServerStressTest(6792, 0);
	}

	SECTION("concurrent echo, broadcast and close, worker thread pool")
	{
		RunWebSocketServerStressTest(6793, 4);
	}

	SECTION("concurrent echo, broadcast and close over TLS, single thread mode")
	{
		RunWebSocketServerStressTest(6796, 0, true);
	}

	SECTION("concurrent echo, broadcast and close over TLS, worker thread pool")
	{
		RunWebSocketServerStressTest(6797, 4, true);
	}
}

namespace {

//-----------------------------------------------------------------------------
// text that compresses well, without being one repeated character
KString CompressibleText(std::size_t iSize)
//-----------------------------------------------------------------------------
{
	KString sText;
	sText.reserve(iSize + 64);

	for (std::size_t iLine = 0; sText.size() < iSize; ++iLine)
	{
		sText += kFormat("line {} of a text that the compressor likes\n", iLine);
	}

	sText.resize(iSize);

	return sText;
}

//-----------------------------------------------------------------------------
// bytes that do not compress, the same ones with every run
KString RandomBytes(std::size_t iSize)
//-----------------------------------------------------------------------------
{
	std::mt19937 Generator(4711);
	KString sBytes;
	sBytes.reserve(iSize);

	for (std::size_t i = 0; i < iSize; ++i)
	{
		sBytes += static_cast<char>(Generator() & 0xff);
	}

	return sBytes;
}

//-----------------------------------------------------------------------------
// round-trips a sequence of messages through a matched server/client permessage-deflate
// codec pair, in both directions, verifying lossless compression across messages
void RunPMCERoundtrip(KWebSocketPMCE::Parameters Params)
//-----------------------------------------------------------------------------
{
	Params.bEnabled = true;

	KWebSocketPMCE Server(Params, true);
	KWebSocketPMCE Client(Params, false);

	std::vector<KString> Messages =
	{
		"Hello, WebSocket!",
		"Hello, WebSocket!",   // a repeat - with context takeover this compresses very well
		R"({"type":"chat","user":"alice","text":"the quick brown fox jumps over the lazy dog"})",
		R"({"type":"chat","user":"bob","text":"the quick brown fox jumps over the lazy dog"})",
		KString(1000, 'a'),
		KString{},             // empty message edge case
		"final message",
	};

	for (const auto& sMsg : Messages)
	{
		// server -> client
		KString sCompressed, sDecompressed;
		CHECK ( Server.Compress(sMsg, sCompressed) );
		CHECK ( Client.Decompress(sCompressed, sDecompressed) );
		CHECK ( sDecompressed == sMsg );

		// client -> server
		KString sCompressed2, sDecompressed2;
		CHECK ( Client.Compress(sMsg, sCompressed2) );
		CHECK ( Server.Decompress(sCompressed2, sDecompressed2) );
		CHECK ( sDecompressed2 == sMsg );
	}
}

} // anonymous namespace

TEST_CASE("KWebSocketPMCE")
{
	SECTION("context takeover")
	{
		RunPMCERoundtrip(KWebSocketPMCE::Parameters{});
	}

	SECTION("no context takeover")
	{
		KWebSocketPMCE::Parameters Params;
		Params.bClientNoContextTakeover = true;
		Params.bServerNoContextTakeover = true;
		RunPMCERoundtrip(Params);
	}

	SECTION("reduced window bits")
	{
		KWebSocketPMCE::Parameters Params;
		Params.iServerMaxWindowBits = 9;
		Params.iClientMaxWindowBits = 10;
		RunPMCERoundtrip(Params);
	}

	SECTION("a message in parts")
	{
		for (bool bNoContextTakeover : { false, true })
		{
			KWebSocketPMCE::Parameters Params;
			Params.bEnabled                 = true;
			Params.bClientNoContextTakeover = bNoContextTakeover;
			Params.bServerNoContextTakeover = bNoContextTakeover;

			KWebSocketPMCE Server(Params, true);
			KWebSocketPMCE Client(Params, false);

			std::vector<KString> Messages =
			{
				"short",
				CompressibleText(100000),
				RandomBytes(100000),
				CompressibleText(5000),
				KString(300000, 'x'),
			};

			for (std::size_t iPart : { std::size_t(1), std::size_t(100), std::size_t(4096), std::size_t(70001) })
			{
				for (const auto& sMessage : Messages)
				{
					INFO ( kFormat("parts of {}, message of {}", iPart, sMessage.size()) );

					KString     sCompressed;
					KStringView sRest { sMessage };
					bool        bOK   { true };

					while (sRest.size() > iPart)
					{
						bOK = Client.Compress(sRest.substr(0, iPart), sCompressed, false) && bOK;
						sRest.remove_prefix(iPart);
					}

					CHECK ( bOK );
					CHECK ( Client.Compress(sRest, sCompressed, true) );

					KString sDecompressed;
					CHECK ( Server.Decompress(sCompressed, sDecompressed) );
					CHECK ( (sDecompressed == sMessage) );

					// a message in one piece follows in the same context
					KString sWhole;
					KString sWholeDecompressed;
					CHECK ( Client.Compress("in one piece", sWhole) );
					CHECK ( Server.Decompress(sWhole, sWholeDecompressed) );
					CHECK ( sWholeDecompressed == "in one piece" );
				}
			}

			// the last part may be empty
			KString sCompressed;
			KString sDecompressed;
			CHECK ( Client.Compress("all of it", sCompressed, false) );
			CHECK ( Client.Compress("", sCompressed, true) );
			CHECK ( Server.Decompress(sCompressed, sDecompressed) );
			CHECK ( sDecompressed == "all of it" );
		}
	}

	SECTION("a message in parts that is not completed")
	{
		KWebSocketPMCE::Parameters Params;
		Params.bEnabled = true;

		KWebSocketPMCE Server(Params, true);
		KWebSocketPMCE Client(Params, false);

		// a first message, to have a context
		KString sCompressed;
		KString sDecompressed;
		CHECK ( Client.Compress(CompressibleText(5000), sCompressed) );
		CHECK ( Server.Decompress(sCompressed, sDecompressed) );

		// the compressor takes a part of a message and has no output for it
		KString sLost;
		CHECK ( Client.Compress("this part never reaches the peer", sLost, false) );
		CHECK ( sLost.empty() );

		Client.ResetCompressor();

		// the next message is not preceded by it
		sCompressed.clear();
		sDecompressed.clear();
		CHECK ( Client.Compress("the next message", sCompressed) );
		CHECK ( Server.Decompress(sCompressed, sDecompressed) );
		CHECK ( sDecompressed == "the next message" );
	}

	SECTION("actually compresses repetitive data")
	{
		KWebSocketPMCE Server(KWebSocketPMCE::Parameters{}, true);

		KString sMsg(2000, 'x');
		KString sCompressed;

		CHECK ( Server.Compress(sMsg, sCompressed) );
		CHECK ( sCompressed.size() < sMsg.size() );
	}

	SECTION("concurrent writers")
	{
		KWebSocketPair Pair(7671);
		REQUIRE ( Pair.pServer != nullptr );
		REQUIRE ( Pair.pClient != nullptr );

		constexpr int iThreads = 4;
		constexpr int iFrames  = 25;

		std::set<KString> Received;

		std::thread Reader([&]()
		{
			Pair.pClient->SetReadTimeout(chrono::seconds(5));
			KString sFrame;

			for (int i = 0; i < iThreads * iFrames; ++i)
			{
				if (!Pair.pClient->Read(sFrame))
				{
					break;
				}
				Received.insert(sFrame);
			}
		});

		std::vector<std::thread> Writers;
		std::atomic<int> iFailed { 0 };

		for (int iThread = 0; iThread < iThreads; ++iThread)
		{
			Writers.push_back(std::thread([&, iThread]()
			{
				for (int iFrame = 0; iFrame < iFrames; ++iFrame)
				{
					if (!Pair.pServer->Write(kFormat("writer-{}-frame-{}", iThread, iFrame)))
					{
						++iFailed;
					}
				}
			}));
		}

		for (auto& Writer : Writers)
		{
			Writer.join();
		}
		Reader.join();

		CHECK ( iFailed == 0 );
		// every frame arrived intact, none interleaved or lost
		CHECK ( Received.size() == std::size_t(iThreads * iFrames) );
	}

	SECTION("weak handle lifetime")
	{
		std::weak_ptr<KWebSocket> Weak;
		std::atomic<bool>         bStop   { false };
		std::atomic<int>          iWrites { 0     };

		{
			KWebSocketPair Pair(7672);
			REQUIRE ( Pair.pServer != nullptr );

			// only Create() hands out weak handles
			Weak = Pair.pServer->WeakHandle();
			CHECK ( Weak.expired() == false );
			CHECK ( Pair.pClient->WeakHandle().expired() == true );

			std::thread Sender([&]()
			{
				while (!bStop)
				{
					auto pWS = Weak.lock();

					if (!pWS)
					{
						break;
					}

					if (pWS->Write(KString("push")))
					{
						++iWrites;
					}

					kSleep(chrono::milliseconds(2));
				}
			});

			// let the sender run against the live socket
			kSleep(chrono::milliseconds(50));

			// drop the owner while the sender is racing - the socket lives
			// until the sender releases its lock
			Pair.pServer.reset();

			kSleep(chrono::milliseconds(50));
			bStop = true;
			Sender.join();
		}

		CHECK ( iWrites > 0 );
		CHECK ( Weak.expired() == true );
		CHECK ( Weak.lock() == nullptr );
	}

	SECTION("AutoPing vs destruction")
	{
		for (int iRound = 0; iRound < 3; ++iRound)
		{
			KWebSocketPair Pair(uint16_t(7673 + iRound * 2));
			REQUIRE ( Pair.pServer != nullptr );

			// shared-managed path: the ping holds a weak handle
			Pair.pServer->AutoPing(chrono::milliseconds(20));
			// not shared-managed path: destruction drains the ping timer
			Pair.pClient->AutoPing(chrono::milliseconds(20));

			kSleep(chrono::milliseconds(50 + iRound * 15));

			// destroy both sides while pings are due or in flight
			Pair.pServer.reset();
			Pair.pClient.reset();
		}

		// reaching this point without crash or hang is the assertion
		CHECK ( true );
	}
}

TEST_CASE("KWebSocket ReadState")
{
	SECTION("a Close frame of the peer")
	{
		KWebSocketPair Pair(7681);
		REQUIRE ( Pair.pServer != nullptr );
		REQUIRE ( Pair.pClient != nullptr );

		Pair.pServer->SetReadTimeout(chrono::seconds(2));

		CHECK ( Pair.pClient->Close() );

		KString sFrame;
		CHECK ( Pair.pServer->Read(sFrame) == false );
		CHECK ( Pair.pServer->GetReadState() == KWebSocket::ReadState::PeerClose );
	}

	SECTION("a lost connection")
	{
		KWebSocketPair Pair(7682);
		REQUIRE ( Pair.pServer != nullptr );
		REQUIRE ( Pair.pClient != nullptr );

		Pair.pServer->SetReadTimeout(chrono::seconds(2));

		// the client goes away without a Close frame
		Pair.pClient.reset();

		KString sFrame;
		CHECK ( Pair.pServer->Read(sFrame) == false );
		CHECK ( Pair.pServer->GetReadState() == KWebSocket::ReadState::Error );
	}

	SECTION("a fragmented message")
	{
		KWebSocketPair Pair(7683);
		REQUIRE ( Pair.pServer != nullptr );
		REQUIRE ( Pair.pClient != nullptr );

		Pair.pServer->SetReadTimeout(chrono::seconds(2));

		CHECK ( Pair.pClient->Write(KWebSocket::Frame(KWebSocket::Frame::FrameType::Text,         "frag",   false)) );
		CHECK ( Pair.pClient->Write(KWebSocket::Frame(KWebSocket::Frame::FrameType::Continuation, "mented", true )) );

		KString sFrame;
		CHECK ( Pair.pServer->Read(sFrame) );
		CHECK ( sFrame == "fragmented" );
		CHECK ( Pair.pServer->GetReadState() == KWebSocket::ReadState::Success );
	}
}

TEST_CASE("KWebSocketClient ReadState")
{
	SECTION("not connected")
	{
		KWebSocketClient Client { KHTTPStreamOptions{} };

		KStringRef sFrame;
		CHECK ( Client.Read(sFrame) == 0 );
		CHECK ( Client.GetReadState() == KWebSocket::ReadState::Error );
	}

	SECTION("timeout, then reading on")
	{
		KWebSocketClientPair Pair(7684, chrono::milliseconds(300));
		REQUIRE ( Pair.pServer != nullptr );

		KStringRef sFrame;
		CHECK ( Pair.Client.Read(sFrame) == 0 );
		CHECK ( Pair.Client.GetReadState() == KWebSocket::ReadState::Timeout );
		CHECK ( Pair.Client.Good() );

		// the same for the read of a character
		CHECK ( Pair.Client.Read() == std::istream::traits_type::eof() );
		CHECK ( Pair.Client.GetReadState() == KWebSocket::ReadState::Timeout );
		CHECK ( Pair.Client.Good() );

		// the connection still works in both directions
		CHECK ( Pair.pServer->Write("after timeout", false) );
		CHECK ( Pair.Client.Read(sFrame) == 13 );
		CHECK ( sFrame == "after timeout" );
		CHECK ( Pair.Client.GetReadState() == KWebSocket::ReadState::Success );

		CHECK ( Pair.Client.Write("reply") );
		KString sReply;
		CHECK ( Pair.pServer->Read(sReply) );
		CHECK ( sReply == "reply" );

		// and a second timeout is as harmless as the first
		sFrame.clear();
		CHECK ( Pair.Client.Read(sFrame) == 0 );
		CHECK ( Pair.Client.GetReadState() == KWebSocket::ReadState::Timeout );
		CHECK ( Pair.Client.Good() );
	}

	SECTION("a Close frame of the server")
	{
		KWebSocketClientPair Pair(7685, chrono::seconds(2));
		REQUIRE ( Pair.pServer != nullptr );

		CHECK ( Pair.pServer->Close() );

		KStringRef sFrame;
		CHECK ( Pair.Client.Read(sFrame) == 0 );
		CHECK ( Pair.Client.GetReadState() == KWebSocket::ReadState::PeerClose );

		// a further read does not wait for input that cannot come anymore
		KStopTime Timer;
		CHECK ( Pair.Client.Read(sFrame) == 0 );
		CHECK ( Pair.Client.Read() == std::istream::traits_type::eof() );
		CHECK ( Pair.Client.GetReadState() == KWebSocket::ReadState::PeerClose );
		CHECK ( Timer.elapsed() < chrono::seconds(1) );
	}

	SECTION("a lost connection")
	{
		KWebSocketClientPair Pair(7686, chrono::seconds(2));
		REQUIRE ( Pair.pServer != nullptr );

		// the server goes away without a Close frame
		Pair.pServer.reset();

		KStringRef sFrame;
		CHECK ( Pair.Client.Read(sFrame) == 0 );
		CHECK ( Pair.Client.GetReadState() == KWebSocket::ReadState::Error );
	}

	SECTION("a timeout within a frame")
	{
		KWebSocketClientPair Pair(7687, chrono::milliseconds(300));
		REQUIRE ( Pair.pServer != nullptr );

		// the header of a text frame of ten bytes, but only three bytes of payload
		CHECK ( Pair.pServer->GetStream().Write(KStringView("\x81\x0a" "abc", 5)).Flush().Good() );

		KStringRef sFrame;
		CHECK ( Pair.Client.Read(sFrame) == 0 );
		CHECK ( Pair.Client.GetReadState() == KWebSocket::ReadState::Error );
		CHECK ( Pair.Client.Good() == false );
	}

	SECTION("ping and pong with payload are no data")
	{
		KWebSocketClientPair Pair(7688, chrono::seconds(2));
		REQUIRE ( Pair.pServer != nullptr );

		// a ping of the server before a message
		CHECK ( Pair.pServer->Ping("ping payload") );
		CHECK ( Pair.pServer->Write("first", false) );

		KStringRef sFrame;
		CHECK ( Pair.Client.Read(sFrame) == 5 );
		CHECK ( sFrame == "first" );

		// the pong of the server on a ping of the client, before a message
		CHECK ( Pair.Client.Ping("pong payload") );
		CHECK ( Pair.Client.Write("to server") );

		KString sReply;
		CHECK ( Pair.pServer->Read(sReply) );
		CHECK ( sReply == "to server" );
		CHECK ( Pair.pServer->Write("second", false) );

		sFrame.clear();
		CHECK ( Pair.Client.Read(sFrame) == 6 );
		CHECK ( sFrame == "second" );
		CHECK ( Pair.Client.GetReadState() == KWebSocket::ReadState::Success );
	}

	SECTION("a fragmented message")
	{
		KWebSocketClientPair Pair(7689, chrono::seconds(2));
		REQUIRE ( Pair.pServer != nullptr );

		CHECK ( Pair.pServer->Write(KWebSocket::Frame(KWebSocket::Frame::FrameType::Text,         "frag",   false)) );
		CHECK ( Pair.pServer->Write(KWebSocket::Frame(KWebSocket::Frame::FrameType::Continuation, "mented", true )) );

		KStringRef sFrame;
		CHECK ( Pair.Client.Read(sFrame) == 10 );
		CHECK ( sFrame == "fragmented" );
		CHECK ( Pair.Client.GetReadState() == KWebSocket::ReadState::Success );
	}
}

TEST_CASE("KWebSocketClient ReadLine")
{
	SECTION("not connected")
	{
		KWebSocketClient Client { KHTTPStreamOptions{} };

		KStringRef sLine { "old content" };
		CHECK ( Client.ReadLine(sLine) == false );
		CHECK ( sLine.empty() );
		CHECK ( Client.GetReadState() == KWebSocket::ReadState::Error );
	}

	SECTION("lines within and across messages")
	{
		KWebSocketClientPair Pair(7690, chrono::seconds(2));
		REQUIRE ( Pair.pServer != nullptr );

		// one line in a message, three lines in a message, and a line in three messages
		CHECK ( Pair.pServer->Write("first\n", false) );
		CHECK ( Pair.pServer->Write("second\n\nfourth\r\n", false) );
		CHECK ( Pair.pServer->Write("fi", false) );
		CHECK ( Pair.pServer->Write("f", false) );
		CHECK ( Pair.pServer->Write("th\nsixth", false) );
		// and one in two fragments of a message
		CHECK ( Pair.pServer->Write(KWebSocket::Frame(KWebSocket::Frame::FrameType::Text,         " goes",  false)) );
		CHECK ( Pair.pServer->Write(KWebSocket::Frame(KWebSocket::Frame::FrameType::Continuation, " on\n", true )) );

		KStringRef sLine { "old content" };

		for (KStringView sExpected : { "first\n", "second\n", "\n", "fourth\r\n", "fifth\n", "sixth goes on\n" })
		{
			INFO ( sExpected );
			CHECK ( Pair.Client.ReadLine(sLine) );
			CHECK ( sLine == sExpected );
			CHECK ( Pair.Client.GetReadState() == KWebSocket::ReadState::Success );
		}
	}

	SECTION("a line that is larger than a message, and a ping in between")
	{
		KWebSocketClientPair Pair(7691, chrono::seconds(2));
		REQUIRE ( Pair.pServer != nullptr );

		constexpr int iParts = 20;

		KString sExpected;

		for (int i = 0; i < iParts; ++i)
		{
			sExpected += KString(70000 + i, static_cast<char>('a' + i));
		}

		sExpected += "\n";

		std::atomic<int> iWritten { 0 };

		// the server writes more than the connection buffers
		std::thread Writer([&]()
		{
			for (int i = 0; i < iParts; ++i)
			{
				if (Pair.pServer->Write(KString(70000 + i, static_cast<char>('a' + i)), false))
				{
					++iWritten;
				}

				if (i == 10 && Pair.pServer->Ping("ping payload\n"))
				{
					++iWritten;
				}
			}

			if (Pair.pServer->Write("\nnext\n", false))
			{
				++iWritten;
			}
		});

		KStringRef sLine;
		CHECK ( Pair.Client.ReadLine(sLine) );
		CHECK ( sLine.size() == sExpected.size() );
		CHECK ( (sLine == sExpected) );
		CHECK ( Pair.Client.ReadLine(sLine) );
		CHECK ( sLine == "next\n" );

		Writer.join();
		CHECK ( iWritten == iParts + 2 );
	}

	SECTION("the maximum size")
	{
		KWebSocketClientPair Pair(7692, chrono::seconds(2));
		REQUIRE ( Pair.pServer != nullptr );

		CHECK ( Pair.pServer->Write("0123456789", false) );
		CHECK ( Pair.pServer->Write("abcde\nfgh\n", false) );

		KStringRef sLine;
		// a line that is longer comes in parts
		CHECK ( Pair.Client.ReadLine(sLine, 4) );
		CHECK ( sLine == "0123" );
		// also across messages
		CHECK ( Pair.Client.ReadLine(sLine, 8) );
		CHECK ( sLine == "456789ab" );
		// the EOL counts
		CHECK ( Pair.Client.ReadLine(sLine, 3) );
		CHECK ( sLine == "cde" );
		CHECK ( Pair.Client.ReadLine(sLine, 3) );
		CHECK ( sLine == "\n" );
		CHECK ( Pair.Client.ReadLine(sLine, 4) );
		CHECK ( sLine == "fgh\n" );
		CHECK ( Pair.Client.GetReadState() == KWebSocket::ReadState::Success );
	}

	SECTION("a timeout within a line, then reading on")
	{
		KWebSocketClientPair Pair(7693, chrono::milliseconds(300));
		REQUIRE ( Pair.pServer != nullptr );

		// a timeout without input
		KStringRef sLine { "old content" };
		CHECK ( Pair.Client.ReadLine(sLine) == false );
		CHECK ( sLine.empty() );
		CHECK ( Pair.Client.GetReadState() == KWebSocket::ReadState::Timeout );
		CHECK ( Pair.Client.Good() );

		// the start of a line, in two messages
		CHECK ( Pair.pServer->Write("start", false) );
		CHECK ( Pair.pServer->Write(" of", false) );

		CHECK ( Pair.Client.ReadLine(sLine) == false );
		CHECK ( sLine.empty() );
		CHECK ( Pair.Client.GetReadState() == KWebSocket::ReadState::Timeout );
		CHECK ( Pair.Client.Good() );

		// and a second timeout loses as little as the first
		CHECK ( Pair.Client.ReadLine(sLine) == false );
		CHECK ( sLine.empty() );
		CHECK ( Pair.Client.GetReadState() == KWebSocket::ReadState::Timeout );

		CHECK ( Pair.pServer->Write(" a line", false) );
		CHECK ( Pair.Client.ReadLine(sLine) == false );
		CHECK ( Pair.Client.GetReadState() == KWebSocket::ReadState::Timeout );

		CHECK ( Pair.pServer->Write("\nnext", false) );
		CHECK ( Pair.Client.ReadLine(sLine) );
		CHECK ( sLine == "start of a line\n" );
		CHECK ( Pair.Client.GetReadState() == KWebSocket::ReadState::Success );

		// the connection still works in the other direction
		CHECK ( Pair.Client.Write("reply") );
		KString sReply;
		CHECK ( Pair.pServer->Read(sReply) );
		CHECK ( sReply == "reply" );

		// the start of a line that was not completed is there for the other reads, in order
		CHECK ( Pair.Client.ReadLine(sLine) == false );
		CHECK ( Pair.Client.GetReadState() == KWebSocket::ReadState::Timeout );
		CHECK ( Pair.pServer->Write(" message", false) );

		CHECK ( Pair.Client.Read() == 'n' );
		KStringRef sFrame;
		CHECK ( Pair.Client.Read(sFrame) == 3 );
		CHECK ( sFrame == "ext" );
		sFrame.clear();
		CHECK ( Pair.Client.Read(sFrame) == 8 );
		CHECK ( sFrame == " message" );
		CHECK ( Pair.Client.GetReadState() == KWebSocket::ReadState::Success );
	}

	SECTION("a Close frame of the server")
	{
		KWebSocketClientPair Pair(7694, chrono::seconds(2));
		REQUIRE ( Pair.pServer != nullptr );

		CHECK ( Pair.pServer->Write("line\nrest", false) );
		CHECK ( Pair.pServer->Close() );

		KStringRef sLine;
		CHECK ( Pair.Client.ReadLine(sLine) );
		CHECK ( sLine == "line\n" );
		CHECK ( Pair.Client.GetReadState() == KWebSocket::ReadState::Success );

		// the characters after the last EOL are the last line
		CHECK ( Pair.Client.ReadLine(sLine) );
		CHECK ( sLine == "rest" );
		CHECK ( Pair.Client.GetReadState() == KWebSocket::ReadState::PeerClose );

		CHECK ( Pair.Client.ReadLine(sLine) == false );
		CHECK ( sLine.empty() );
		CHECK ( Pair.Client.GetReadState() == KWebSocket::ReadState::PeerClose );
	}

	SECTION("a Close frame of the server after a complete line")
	{
		KWebSocketClientPair Pair(7695, chrono::seconds(2));
		REQUIRE ( Pair.pServer != nullptr );

		CHECK ( Pair.pServer->Write("line\n", false) );
		CHECK ( Pair.pServer->Close() );

		KStringRef sLine;
		CHECK ( Pair.Client.ReadLine(sLine) );
		CHECK ( sLine == "line\n" );
		CHECK ( Pair.Client.ReadLine(sLine) == false );
		CHECK ( sLine.empty() );
		CHECK ( Pair.Client.GetReadState() == KWebSocket::ReadState::PeerClose );
	}

	SECTION("a lost connection")
	{
		KWebSocketClientPair Pair(7696, chrono::seconds(2));
		REQUIRE ( Pair.pServer != nullptr );

		CHECK ( Pair.pServer->Write("rest", false) );
		// the server goes away without a Close frame
		Pair.pServer.reset();

		KStringRef sLine;
		CHECK ( Pair.Client.ReadLine(sLine) );
		CHECK ( sLine == "rest" );
		CHECK ( Pair.Client.GetReadState() == KWebSocket::ReadState::Error );

		CHECK ( Pair.Client.ReadLine(sLine) == false );
		CHECK ( Pair.Client.GetReadState() == KWebSocket::ReadState::Error );
	}
}

TEST_CASE("KWebSocketClient: a new connection")
{
	KWebSocketClientPair Pair(7697, chrono::milliseconds(300));
	REQUIRE ( Pair.pServer != nullptr );

	// the start of a line stays unread after the timeout, then the server closes
	CHECK ( Pair.pServer->Write("unread", false) );

	KStringRef sLine;
	CHECK ( Pair.Client.ReadLine(sLine) == false );
	CHECK ( Pair.Client.GetReadState() == KWebSocket::ReadState::Timeout );

	CHECK ( Pair.pServer->Close() );
	CHECK ( Pair.Client.ReadLine(sLine) );
	CHECK ( sLine == "unread" );
	CHECK ( Pair.Client.GetReadState() == KWebSocket::ReadState::PeerClose );

	// once more, this time the unread input is not asked for
	KWebSocketClientPair Second(7698, chrono::milliseconds(300));
	REQUIRE ( Second.pServer != nullptr );

	CHECK ( Second.pServer->Write("unread", false) );
	CHECK ( Second.Client.ReadLine(sLine) == false );
	CHECK ( Second.Client.GetReadState() == KWebSocket::ReadState::Timeout );
	CHECK ( Second.pServer->Close() );

	// the client connects to another server: neither the unread input nor the read
	// state of the old connection are left
	KWebSocketHandoverServer Server(7699);
	Server.Start(chrono::seconds(2), false);

	Second.Client.URL() = KURL("ws://127.0.0.1:7699/");
	REQUIRE ( Second.Client.Connect() );

	auto ServerStream = Server.WaitForSocket();
	REQUIRE ( ServerStream != nullptr );
	REQUIRE ( ServerStream->Good() );

	auto pServer = KWebSocket::Create(ServerStream, [](KWebSocket&){}, false);
	CHECK ( pServer->Write("new\n", false) );

	CHECK ( Second.Client.ReadLine(sLine) );
	CHECK ( sLine == "new\n" );
	CHECK ( Second.Client.GetReadState() == KWebSocket::ReadState::Success );

	// the first client saw the Close frame of its server, and reads again from another one
	KWebSocketHandoverServer Third(7700);
	Third.Start(chrono::seconds(2), false);

	Pair.Client.URL() = KURL("ws://127.0.0.1:7700/");
	REQUIRE ( Pair.Client.Connect() );

	ServerStream = Third.WaitForSocket();
	REQUIRE ( ServerStream != nullptr );
	REQUIRE ( ServerStream->Good() );

	pServer = KWebSocket::Create(ServerStream, [](KWebSocket&){}, false);
	CHECK ( pServer->Write("again\n", false) );

	CHECK ( Pair.Client.ReadLine(sLine) );
	CHECK ( sLine == "again\n" );
	CHECK ( Pair.Client.GetReadState() == KWebSocket::ReadState::Success );
}

TEST_CASE("KWebSocket control frames within a message")
{
	SECTION("ping between two fragments")
	{
		// a client sends a message in two fragments, with a ping in between
		KString sWire;
		KOutStringStream oss(sWire);
		CHECK ( KWebSocket::Frame(KWebSocket::Frame::FrameType::Text,         "frag",      false).Write(oss, true) );
		CHECK ( KWebSocket::Frame(KWebSocket::Frame::FrameType::Ping,         "ping-data", true ).Write(oss, true) );
		CHECK ( KWebSocket::Frame(KWebSocket::Frame::FrameType::Continuation, "mented",    true ).Write(oss, true) );

		KInStringStream iss(sWire);
		KString sReplies;
		KOutStringStream oss2(sReplies);
		KWebSocket::Frame RxFrame;
		CHECK ( RxFrame.Read(iss, oss2, false) );
		CHECK ( RxFrame.GetPayload() == "fragmented" );
		CHECK ( RxFrame.Type()       == KWebSocket::FrameHeader::Continuation );

		// the ping was answered with its payload
		KInStringStream iss2(sReplies);
		KString sNone;
		KOutStringStream oss3(sNone);
		KWebSocket::Frame Reply;
		CHECK ( Reply.Read(iss2, oss3, true) );
		CHECK ( Reply.Type()       == KWebSocket::FrameHeader::Pong );
		CHECK ( Reply.GetPayload() == "ping-data" );
	}

	SECTION("pong between two fragments")
	{
		KString sWire;
		KOutStringStream oss(sWire);
		CHECK ( KWebSocket::Frame(KWebSocket::Frame::FrameType::Binary,       "frag",      false).Write(oss, false) );
		CHECK ( KWebSocket::Frame(KWebSocket::Frame::FrameType::Pong,         "pong-data", true ).Write(oss, false) );
		CHECK ( KWebSocket::Frame(KWebSocket::Frame::FrameType::Continuation, "mented",    true ).Write(oss, false) );

		KInStringStream iss(sWire);
		KString sReplies;
		KOutStringStream oss2(sReplies);
		KWebSocket::Frame RxFrame;
		CHECK ( RxFrame.Read(iss, oss2, true) );
		CHECK ( RxFrame.GetPayload() == "fragmented" );
		CHECK ( sReplies.empty() );
	}

	SECTION("close between two fragments")
	{
		KString sWire;
		KOutStringStream oss(sWire);
		CHECK ( KWebSocket::Frame(KWebSocket::Frame::FrameType::Text, "frag", false).Write(oss, false) );
		KWebSocket::Frame Close;
		Close.Close(1001);
		CHECK ( Close.Write(oss, false) );

		KInStringStream iss(sWire);
		KString sReplies;
		KOutStringStream oss2(sReplies);
		KWebSocket::Frame RxFrame;
		CHECK ( RxFrame.Read(iss, oss2, true) == false );
		CHECK ( RxFrame.Type()          == KWebSocket::FrameHeader::Close );
		CHECK ( RxFrame.GetStatusCode() == 1001 );
		CHECK ( sReplies.size() > 0 );
	}
}

TEST_CASE("KWebSocketClient stream write")
{
	SECTION("text, with a length")
	{
		KWebSocketClientPair Pair(7701, chrono::seconds(2));
		REQUIRE ( Pair.pServer != nullptr );

		KString sPayload = "stream payload, and more";
		KInStringStream iss(sPayload);
		CHECK ( Pair.Client.Write(iss, 14) );

		KString sFrame;
		CHECK ( Pair.pServer->Read(sFrame) );
		CHECK ( sFrame == "stream payload" );
		CHECK ( Pair.pServer->GetFrame().Type() == KWebSocket::FrameHeader::Text );
	}

	SECTION("binary, the whole stream")
	{
		KWebSocketClientPair Pair(7702, chrono::seconds(2));
		REQUIRE ( Pair.pServer != nullptr );

		Pair.Client.SetBinary();

		KString sPayload = "stream payload, and more";
		KInStringStream iss(sPayload);
		CHECK ( Pair.Client.Write(iss) );

		KString sFrame;
		CHECK ( Pair.pServer->Read(sFrame) );
		CHECK ( sFrame == sPayload );
		CHECK ( Pair.pServer->GetFrame().Type() == KWebSocket::FrameHeader::Binary );
	}

	SECTION("a stream that ends at the size of a fragment")
	{
		KWebSocketClientPair Pair(7703, chrono::seconds(2));
		REQUIRE ( Pair.pServer != nullptr );

		KString sPayload;

		for (std::size_t i = 0; i < 2 * KDefaultCopyBufSize; ++i)
		{
			sPayload += static_cast<char>('a' + i % 26);
		}

		KInStringStream iss(sPayload);
		CHECK ( Pair.Client.Write(iss) );

		KString sFrame;
		CHECK ( Pair.pServer->Read(sFrame) );
		CHECK ( (sFrame == sPayload) );
	}

	SECTION("a stream that is shorter than the length")
	{
		KWebSocketClientPair Pair(7704, chrono::seconds(2));
		REQUIRE ( Pair.pServer != nullptr );

		KString sPayload = "short";
		KInStringStream iss(sPayload);
		CHECK ( Pair.Client.Write(iss, 100) );

		KString sFrame;
		CHECK ( Pair.pServer->Read(sFrame) );
		CHECK ( sFrame == "short" );
	}

	SECTION("a stream without content sends nothing")
	{
		KWebSocketClientPair Pair(7705, chrono::seconds(2));
		REQUIRE ( Pair.pServer != nullptr );

		KString sEmpty;
		KInStringStream Empty(sEmpty);
		CHECK ( Pair.Client.Write(Empty) );

		// neither does a length of zero
		KString sPayload = "payload";
		KInStringStream iss(sPayload);
		CHECK ( Pair.Client.Write(iss, 0) );

		// nor a stream that was read to its end
		KString sAll;
		CHECK ( iss.Read(sAll, 100) == 7 );
		CHECK ( Pair.Client.Write(iss) );

		// like the write of an empty string
		CHECK ( Pair.Client.Write(KString{}) );

		// the server reads an empty message as a message, and here it gets the next one
		CHECK ( Pair.Client.Write("next") );

		KString sFrame;
		CHECK ( Pair.pServer->Read(sFrame) );
		CHECK ( sFrame == "next" );
	}

	SECTION("a stream that cannot be read")
	{
		KWebSocketClientPair Pair(7706, chrono::seconds(2));
		REQUIRE ( Pair.pServer != nullptr );

		// a file that does not exist
		KTempDir TempDir;
		KInFile File(kFormat("{}/missing.txt", TempDir.Name()));
		CHECK ( Pair.Client.Write(File) == false );

		// a stream without buffer: its read fails without telling the end of the stream
		std::istream NoBuffer(nullptr);
		KInStream Unreadable(NoBuffer);
		CHECK ( Pair.Client.Write(Unreadable) == false );

		// the connection is intact, and the server saw nothing of both
		CHECK ( Pair.Client.Write("next") );

		KString sFrame;
		CHECK ( Pair.pServer->Read(sFrame) );
		CHECK ( sFrame == "next" );
	}

	SECTION("not connected")
	{
		KWebSocketClient Client { KHTTPStreamOptions{} };

		KString sPayload = "payload";
		KInStringStream iss(sPayload);
		CHECK ( Client.Write(iss) == false );
		CHECK ( Client.Write("payload") == false );
		// the stream was not touched
		KString sAll;
		CHECK ( iss.Read(sAll, 100) == 7 );
	}
}

TEST_CASE("KWebSocketClient stream write with permessage-deflate")
{
	KREST::Options Options;
	Options.Type                     = KREST::HTTP;
	Options.iPort                    = 7707;
	Options.Timeout                  = chrono::seconds(5);
	Options.bBlocking                = false;
	Options.bCreateEphemeralCert     = false;
	Options.WebSocketDeflate.bEnable = true;

	std::atomic<int> iCompressed   { 0 };
	std::atomic<int> iUncompressed { 0 };

	// echoes every message, and counts how they came in
	KRESTRoutes Routes;
	Routes.AddRoute({ KHTTPMethod::GET, { KRESTRoute::Options::WEBSOCKET }, "/ws", [&](KRESTServer& http)
	{
		http.SetWebSocketHandler([&](KWebSocket& WebSocket)
		{
			if (WebSocket.GetFrame().IsCompressed())
			{
				++iCompressed;
			}
			else
			{
				++iUncompressed;
			}

			WebSocket.Write(WebSocket.GetFrame().GetPayload(), false);
		});
	}});

	KREST Server;
	REQUIRE ( Server.Execute(Options, Routes) );

	// a message of the client and its echo, which comes as one message
	auto Echo = [](KWebSocketClient& Client, const KString& sMessage, bool bFromStream) -> KString
	{
		KInStringStream Payload(sMessage);
		bool bWritten = bFromStream ? Client.Write(Payload) : Client.Write(sMessage);
		CHECK ( bWritten );

		KStringRef sReply;
		Client.Read(sReply);
		return sReply;
	};

	SECTION("negotiated")
	{
		KWebSocketClient Client(KURL("ws://localhost:7707/ws"), KHTTPStreamOptions{});
		Client.SetTimeout(chrono::seconds(5));
		Client.SetPerMessageDeflate(true);
		REQUIRE ( Client.Connect() );

		// streams and strings take turns in one compression context
		auto sText   = CompressibleText(1000000);
		auto sRandom = RandomBytes(200000);

		CHECK ( (Echo(Client, sText         , true ) == sText         ) );
		CHECK ( (Echo(Client, "a string"    , false) == "a string"    ) );
		CHECK ( (Echo(Client, "short stream", true ) == "short stream") );
		CHECK ( (Echo(Client, sRandom       , true ) == sRandom       ) );
		CHECK ( (Echo(Client, sText         , false) == sText         ) );
		CHECK ( (Echo(Client, sText         , true ) == sText         ) );

		CHECK ( iCompressed   == 6 );
		CHECK ( iUncompressed == 0 );
	}

	SECTION("not negotiated")
	{
		KWebSocketClient Client(KURL("ws://localhost:7707/ws"), KHTTPStreamOptions{});
		Client.SetTimeout(chrono::seconds(5));
		REQUIRE ( Client.Connect() );

		auto sText = CompressibleText(100000);
		CHECK ( (Echo(Client, sText, true) == sText) );

		CHECK ( iCompressed   == 0 );
		CHECK ( iUncompressed == 1 );
	}
}

TEST_CASE("KWebSocket::Frame stream write")
{
	// a buffer that fails after a count of bytes, without telling the end of the stream
	struct FailingBuf : std::streambuf
	{
		FailingBuf(std::size_t iGood) : m_iGood(iGood) {}

		std::streamsize xsgetn(char_type* sBuffer, std::streamsize iCount) override
		{
			auto iRead = std::min(static_cast<std::size_t>(iCount), m_iGood);

			if (!iRead)
			{
				return -1;
			}

			std::fill_n(sBuffer, iRead, 'x');
			m_iGood -= iRead;

			return static_cast<std::streamsize>(iRead);
		}

		std::size_t m_iGood;
	};

	// the frames of sWire: one character for each, T for a text frame, C for a
	// continuation, lower case without FIN, followed by a * if RSV1 is set and by
	// the size of the payload
	auto Frames = [](KStringView sWire) -> KString
	{
		KString sFrames;
		KInStringStream iss(sWire);

		for (;;)
		{
			KWebSocket::FrameHeader Header;

			if (!Header.Read(iss))
			{
				break;
			}

			KString sPayload;
			iss.Read(sPayload, Header.AnnouncedSize());

			bool bContinuation = Header.Type() == KWebSocket::FrameHeader::Continuation;
			auto chType        = Header.Finished() ? (bContinuation ? 'C' : 'T') : (bContinuation ? 'c' : 't');
			sFrames += kFormat("{}{}{} ", chType, Header.GetRSV1() ? "*" : "", sPayload.size());
		}

		return sFrames;
	};

	SECTION("fragments")
	{
		struct Case
		{
			std::size_t iSize;      // the size of the stream
			std::size_t iLen;       // the length to write
			KStringView sFrames;    // the expected frames
		};

		static constexpr std::array<Case, 9> Cases
		{{
			{     0,  npos, ""               },
			{    10,     0, ""               },
			{    10,  npos, "T10 "           },
			{    10,   100, "T10 "           },
			{    10,     4, "T4 "            },
			{  4096,  4096, "T4096 "         },
			// the end of the stream shows with the next read only
			{  4096,  npos, "t4096 C0 "      },
			{  5000,  npos, "t4096 C904 "    },
			{ 10000,  9000, "t4096 c4096 C808 " },
		}};

		for (const auto& Case : Cases)
		{
			INFO ( kFormat("size {}, len {}", Case.iSize, Case.iLen) );

			KString sPayload(Case.iSize, 'x');
			KInStringStream Payload(sPayload);
			KString sWire;
			KOutStringStream oss(sWire);
			KWebSocket::Frame Frame;

			CHECK ( Frame.Write(oss, false, Payload, false, Case.iLen) );
			CHECK ( Frames(sWire) == Case.sFrames );
		}
	}

	SECTION("a stream that fails at once")
	{
		FailingBuf Buf(0);
		std::istream Stream(&Buf);
		KInStream Payload(Stream);
		KString sWire;
		KOutStringStream oss(sWire);
		KWebSocket::Frame Frame;

		CHECK ( Frame.Write(oss, false, Payload, false) == false );
		CHECK ( sWire.empty() );
	}

	SECTION("a stream that fails after the first fragment")
	{
		// a read that returns less than asked for counts as the end of the stream,
		// therefore the failure comes with a read of its own
		FailingBuf Buf(KDefaultCopyBufSize);
		std::istream Stream(&Buf);
		KInStream Payload(Stream);
		KString sWire;
		KOutStringStream oss(sWire);
		KWebSocket::Frame Frame;

		// the write ends, and it does not complete the message
		CHECK ( Frame.Write(oss, false, Payload, false) == false );
		CHECK ( Frames(sWire) == "t4096 " );
	}

	SECTION("a stream in a failed state")
	{
		KString sPayload = "payload";
		KInStringStream Payload(sPayload);
		Payload.istream().setstate(std::ios::failbit);
		KString sWire;
		KOutStringStream oss(sWire);
		KWebSocket::Frame Frame;

		CHECK ( Frame.Write(oss, false, Payload, false) == false );
		CHECK ( sWire.empty() );
	}

	SECTION("compressed with permessage-deflate")
	{
		KWebSocketPMCE::Parameters Params;
		Params.bEnabled = true;

		KWebSocketPMCE Server(Params, true);
		KWebSocketPMCE Client(Params, false);

		std::vector<KString> Messages =
		{
			"short",
			KString(KDefaultCopyBufSize, 'x'),
			CompressibleText(5000),
			CompressibleText(1000000),
			RandomBytes(300000),
			"short again",
		};

		for (const auto& sMessage : Messages)
		{
			INFO ( kFormat("message of {}", sMessage.size()) );

			KInStringStream Payload(sMessage);
			KString sWire;
			KOutStringStream oss(sWire);
			KWebSocket::Frame Frame;

			CHECK ( Frame.Write(oss, true, Payload, false, npos, Client) );

			// the first frame is a text frame with RSV1, the others are continuations
			// without, the last one has FIN, and none is empty but the last
			auto sFrames = Frames(sWire);
			sFrames.TrimRight();
			auto Parts   = sFrames.Split(" ");
			REQUIRE ( Parts.empty() == false );

			for (std::size_t i = 0; i < Parts.size(); ++i)
			{
				INFO ( Parts[i] );
				bool bLast = i + 1 == Parts.size();

				if (i == 0)
				{
					CHECK ( Parts[i].starts_with(bLast ? "T*" : "t*") );
				}
				else
				{
					CHECK ( Parts[i].starts_with(bLast ? 'C' : 'c') );
					CHECK ( Parts[i].contains('*') == false );
				}

				if (!bLast)
				{
					CHECK ( Parts[i] != "t*0" );
					CHECK ( Parts[i] != "c0"  );
				}
			}

			// the peer reads it as one message
			KInStringStream iss(sWire);
			KString sReplies;
			KOutStringStream Replies(sReplies);
			KWebSocket::Frame RxFrame;
			CHECK ( RxFrame.Read(iss, Replies, false) );
			CHECK ( RxFrame.IsCompressed() );

			KString sDecompressed;
			CHECK ( Server.Decompress(RxFrame.GetPayload(), sDecompressed) );
			CHECK ( (sDecompressed == sMessage) );
		}

		// text that compresses takes fewer bytes on the wire
		KString sText = CompressibleText(1000000);
		KInStringStream Payload(sText);
		KString sWire;
		KOutStringStream oss(sWire);
		KWebSocket::Frame Frame;
		CHECK ( Frame.Write(oss, true, Payload, false, npos, Client) );
		CHECK ( sWire.size() < sText.size() / 4 );
	}

	SECTION("compressed, a stream without content")
	{
		KWebSocketPMCE::Parameters Params;
		Params.bEnabled = true;
		KWebSocketPMCE Client(Params, false);

		KString sEmpty;
		KInStringStream Payload(sEmpty);
		KString sWire;
		KOutStringStream oss(sWire);
		KWebSocket::Frame Frame;

		CHECK ( Frame.Write(oss, true, Payload, false, npos, Client) );
		CHECK ( sWire.empty() );
	}

	SECTION("compressed, a stream that fails")
	{
		KWebSocketPMCE::Parameters Params;
		Params.bEnabled = true;

		KWebSocketPMCE Server(Params, true);
		KWebSocketPMCE Client(Params, false);

		// the compressor takes the first fragment without output, then the stream fails
		FailingBuf Buf(KDefaultCopyBufSize);
		std::istream Stream(&Buf);
		KInStream Payload(Stream);
		KString sWire;
		KOutStringStream oss(sWire);
		KWebSocket::Frame Frame;

		CHECK ( Frame.Write(oss, true, Payload, false, npos, Client) == false );
		CHECK ( sWire.empty() );

		// the next message does not start with what the compressor took
		KString sNext = "the next message";
		KInStringStream Next(sNext);
		CHECK ( Frame.Write(oss, true, Next, false, npos, Client) );

		KInStringStream iss(sWire);
		KString sReplies;
		KOutStringStream Replies(sReplies);
		KWebSocket::Frame RxFrame;
		CHECK ( RxFrame.Read(iss, Replies, false) );

		KString sDecompressed;
		CHECK ( Server.Decompress(RxFrame.GetPayload(), sDecompressed) );
		CHECK ( sDecompressed == sNext );
	}
}
