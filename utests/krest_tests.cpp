#include "catch.hpp"

#include <dekaf2/rest/framework/krest.h>
#include <dekaf2/http/server/khttperror.h>
#include <dekaf2/rest/framework/krestclient.h>
#include <dekaf2/http/server/kcgistream.h>
#include <dekaf2/system/os/ksystem.h>
#include <dekaf2/net/tcp/ktcpstream.h>
#include <dekaf2/net/tls/ktlsstream.h>
#include <dekaf2/net/tls/ktlscontext.h>
#include <dekaf2/net/util/kstreamoptions.h>
#include <dekaf2/crypto/rsa/krsacert.h>
#include <dekaf2/crypto/rsa/krsakey.h>
#include <dekaf2/rest/serving/kcompressioncache.h>
#include <dekaf2/rest/serving/kwebserverpermissions.h>
#include <dekaf2/system/filesystem/kfilesystem.h>
#include <openssl/opensslv.h>
#include <algorithm>
#include <atomic>
#include <random>
#include <thread>
#include <vector>
#ifndef DEKAF2_IS_WINDOWS
	#include <sys/socket.h>
#endif

using namespace dekaf2;

void rest_test(KRESTServer& REST)
{
}

TEST_CASE("KREST")
{
	SECTION("HTTP SIM")
	{
		KRESTRoutes Routes;

		bool bCalledTest { false };

		Routes.AddRoute({ KHTTPMethod::GET, false, "/test", [&](KRESTServer& http)
		{
			bCalledTest = true;
			http.json.tx["response"] = "hello world";
		}});

		bool bCalledHelp { false };

		Routes.AddRoute({ KHTTPMethod::GET, false, "/help", [&](KRESTServer& http)
		{
			bCalledHelp = true;
		}, KRESTRoute::PLAIN });

		bool bCalledNoSlashPath { false };

		Routes.AddRoute({ KHTTPMethod::GET, false, "noslashpath", [&](KRESTServer& http)
		{
			bCalledNoSlashPath = true;
		}});

		KString sUID;

		Routes.AddRoute({ KHTTPMethod::GET, false, "/user/:UID", [&](KRESTServer& http)
		{
			sUID = http.Request.Resource.Query[":UID"];
		}});

		KString sAuth;

		Routes.AddRoute({ KHTTPMethod::GET, { KRESTRoute::Options::SSO_AUTH, KRESTRoute::Options::GENERIC_AUTH }, "/auth/:AUTH", [&](KRESTServer& http)
		{
			sAuth = http.Request.Resource.Query[":AUTH"];
		}});

		KString sName;

		Routes.AddRoute({ KHTTPMethod::GET, false, "/user/=NAME/address", [&](KRESTServer& http)
		{
			sName = http.GetQueryParmSafe("NAME");
		}});

		Routes.AddRoute({ KHTTPMethod::GET, false, "/throw", [&](KRESTServer& http)
		{
			throw KHTTPError{ KHTTPError::H4xx_BADREQUEST, "missing parameters" };
		}});

		Routes.AddRoute({ KHTTPMethod::GET, false, "/splitting", [&](KRESTServer& http)
		{
			// a redirect target with an injected header line
			http.Response.Headers.Set(KHTTPHeader::LOCATION, "/elsewhere\r\nSet-Cookie: injected=1");
			throw KHTTPError{ KHTTPError::H302_MOVED_TEMPORARILY, "moved temporarily" };
		}});

		Routes.AddRoute({ KHTTPMethod::GET, false, "/htmlthrow", [&](KRESTServer& http)
		{
			// an error message with markup, rendered into an HTML error page
			http.Response.Headers.Set(KHTTPHeader::CONTENT_TYPE, KMIME::HTML_UTF8);
			throw KHTTPError{ KHTTPError::H4xx_BADREQUEST, "<script>alert('x')</script> & \"q\"" };
		}});

		bool bMatchedWildcardAtEnd { false };

		Routes.AddRoute({ KHTTPMethod::GET, false, "/wildcard/at/end/*", [&](KRESTServer& http)
		{
			bMatchedWildcardAtEnd = true;
		}});

		bool bMatchedWildcardFragment { false };

		Routes.AddRoute({ KHTTPMethod::GET, false, "/wildcard/*/middle", [&](KRESTServer& http)
		{
			bMatchedWildcardFragment = true;
		}});

		bool bMatchedMultiWildcards { false };

		Routes.AddRoute({ KHTTPMethod::GET, false, "/wildcard/*/middle/and/*", [&](KRESTServer& http)
		{
			bMatchedMultiWildcards = true;
		}});

		constexpr KStringView sWebContent = "<html><body>hello world</body></html>";
		KTempDir WebRoot;
		{
			KOutFile OutFile(kFormat("{}/index.html", WebRoot.Name()));
			CHECK ( OutFile.is_open() );
			OutFile.Write(sWebContent);
		}
		{
			KOutFile OutFile(kFormat("{}/test (spaced name).html", WebRoot.Name()));
			CHECK ( OutFile.is_open() );
			OutFile.Write(sWebContent);
		}

		Routes.AddRoute({ KHTTPMethod::GET, false, "/web/*", WebRoot.Name(), Routes, &KRESTRoutes::WebServer });

		KString sOut;
		KOutStringStream oss(sOut);

		KREST::Options Options;
		Options.bPrettyPrint = true;
		Options.Type = KREST::SIMULATE_HTTP;
		Options.AuthLevel = KRESTServer::Options::ALLOW_ALL_WITH_AUTH_HEADER;
		Options.AuthCallback = [&](KRESTServer& HTTP) -> KString
		{
			return "somebody";
		};

		KREST REST;

		CHECK ( bCalledTest == false );
		CHECK ( bCalledHelp == false );
		CHECK ( bCalledNoSlashPath == false );

		sOut.clear();
		KString sCompare = "HTTP/1.1 200 OK\r\ncontent-type: application/json\r\nx-content-type-options: nosniff\r\ncontent-length: 31\r\nconnection: close\r\n\r\n{\n\t\"response\": \"hello world\"\n}\n";
		CHECK ( REST.Simulate(Options, Routes, "/test", oss) == true );
		CHECK ( sOut == sCompare );
		CHECK ( bCalledTest == true  );
		CHECK ( bCalledHelp == false );
		CHECK ( bCalledNoSlashPath == false );

		sOut.clear();
		Options.sBaseRoute = "/base/route";
		CHECK ( REST.Simulate(Options, Routes, "/help", oss) == true );
		CHECK ( bCalledTest == true  );
		CHECK ( bCalledHelp == true  );
		CHECK ( bCalledNoSlashPath == false );
		CHECK ( REST.Simulate(Options, Routes, "/base/route/help", oss) == true );
		CHECK ( REST.Simulate(Options, Routes, "/help/", oss) == true );
		CHECK ( REST.Simulate(Options, Routes, "/base/route/help/", oss) == true );

		sOut.clear();
		bCalledHelp = false;
		Options.sBaseRoute = "/this/is/my/base/route";
		CHECK ( REST.Simulate(Options, Routes, "/this/is/my/base/route/help", oss) == true );
		Options.sBaseRoute.clear();
		CHECK ( bCalledTest == true  );
		CHECK ( bCalledHelp == true  );
		CHECK ( bCalledNoSlashPath == false );

		sOut.clear();
		Options.sBaseRoute = "/this/is/my/base";
		CHECK ( REST.Simulate(Options, Routes, "/this/is/my/base/route/help", oss) == false );
		Options.sBaseRoute.clear();
		CHECK ( bCalledTest == true  );
		CHECK ( bCalledHelp == true  );
		CHECK ( bCalledNoSlashPath == false );

		sOut.clear();
		CHECK ( REST.Simulate(Options, Routes, "/noslashpath", oss) == false );
		CHECK ( bCalledTest == true  );
		CHECK ( bCalledHelp == true  );
		CHECK ( bCalledNoSlashPath == false );
		CHECK ( sUID == "" );
		CHECK ( sName == "" );

		sOut.clear();
		CHECK ( REST.Simulate(Options, Routes, "/user", oss) == true );
		CHECK ( bCalledTest == true  );
		CHECK ( bCalledHelp == true  );
		CHECK ( bCalledNoSlashPath == false );
		CHECK ( sUID == "" );
		CHECK ( sName == "" );

		sOut.clear();
		CHECK ( REST.Simulate(Options, Routes, "/user/7654", oss) == true );
		CHECK ( bCalledTest == true  );
		CHECK ( bCalledHelp == true  );
		CHECK ( bCalledNoSlashPath == false );
		CHECK ( sUID == "7654" );
		CHECK ( sName == "" );

		sOut.clear();
		CHECK ( REST.Simulate(Options, Routes, "/user/Peter/address", oss) == true );
		CHECK ( bCalledTest == true  );
		CHECK ( bCalledHelp == true  );
		CHECK ( bCalledNoSlashPath == false );
		CHECK ( sUID == "7654" );
		CHECK ( sName == "Peter" );

		sOut.clear();
		CHECK ( REST.Simulate(Options, Routes, "/auth/authenticated", oss) == true );
		CHECK ( sAuth == "authenticated" );

		sOut.clear();
		CHECK ( REST.Simulate(Options, Routes, "/user/\"; DROP DATABASE CLIENTS/address", oss) == true );
		CHECK ( sOut.contains("HTTP/1.1 400 BAD REQUEST") );

		sOut.clear();
		sCompare = "HTTP/1.1 400 BAD REQUEST\r\ncontent-type: application/json\r\nx-content-type-options: nosniff\r\ncontent-length: 37\r\nconnection: close\r\n\r\n{\n\t\"message\": \"missing parameters\"\n}\n";
		CHECK ( REST.Simulate(Options, Routes, "/throw", oss) == true );
		CHECK ( sOut.contains("HTTP/1.1 400 BAD REQUEST") );
		CHECK ( sOut == sCompare );
		CHECK ( bCalledTest == true  );
		CHECK ( bCalledHelp == true  );
		CHECK ( bCalledNoSlashPath == false );
		CHECK ( sUID == "7654" );
		CHECK ( sName == "Peter" );

		sOut.clear();
		CHECK ( REST.Simulate(Options, Routes, "/htmlthrow", oss) == true );
		CHECK ( sOut.contains("HTTP/1.1 400 BAD REQUEST") );
		CHECK ( sOut.contains("content-type: text/html; charset=UTF-8") );
		CHECK ( sOut.contains("x-content-type-options: nosniff") );
		CHECK ( sOut.contains("<h2>400 &lt;script&gt;alert(&apos;x&apos;)&lt;/script&gt; &amp; &quot;q&quot; </h2>") );
		CHECK_FALSE ( sOut.contains("<script>") );

		sOut.clear();
		CHECK ( REST.Simulate(Options, Routes, "/splitting", oss) == true );
		CHECK ( sOut.contains("HTTP/1.1 302") );
		CHECK_FALSE ( sOut.contains("location:") );
		CHECK_FALSE ( sOut.contains("injected") );

		sOut.clear();
		sCompare = "HTTP/1.1 404 NOT FOUND\r\ncontent-type: application/json\r\nx-content-type-options: nosniff\r\ncontent-length: 45\r\nconnection: close\r\n\r\n{\n\t\"message\": \"invalid path: GET /unknown\"\n}\n";
		CHECK ( REST.Simulate(Options, Routes, "/unknown", oss) == false );
		CHECK ( sOut == sCompare );
		CHECK ( bCalledTest == true  );
		CHECK ( bCalledHelp == true  );
		CHECK ( bCalledNoSlashPath == false );
		CHECK ( sUID == "7654" );
		CHECK ( sName == "Peter" );

		sOut.clear();
		bMatchedWildcardAtEnd = false;
		CHECK ( REST.Simulate(Options, Routes, "/wildcard/at/end/and/more", oss) == true );
		CHECK ( bMatchedWildcardAtEnd == true  );

		sOut.clear();
		bMatchedWildcardAtEnd = false;
		CHECK ( REST.Simulate(Options, Routes, "/wildcard/at/end", oss) == true );
		CHECK ( bMatchedWildcardAtEnd == true  );

		sOut.clear();
		bMatchedWildcardAtEnd = false;
		CHECK ( REST.Simulate(Options, Routes, "/wildcard/at/end/", oss) == true );
		CHECK ( bMatchedWildcardAtEnd == true  );

		sOut.clear();
		bMatchedWildcardAtEnd = false;
		CHECK ( REST.Simulate(Options, Routes, "/wildcard/at/ending", oss) == false );
		CHECK ( bMatchedWildcardAtEnd == false  );

		sOut.clear();
		bMatchedWildcardFragment = false;
		CHECK ( REST.Simulate(Options, Routes, "/wildcard/in/middle", oss) == true );
		CHECK ( bMatchedWildcardFragment == true  );

		sOut.clear();
		bMatchedWildcardFragment = false;
		CHECK ( REST.Simulate(Options, Routes, "/wildcard/in/the/middle", oss) == false );
		CHECK ( bMatchedWildcardFragment == false  );

		sOut.clear();
		bMatchedMultiWildcards = false;
		CHECK ( REST.Simulate(Options, Routes, "/wildcard/in/middle/and/end", oss) == true );
		CHECK ( bMatchedMultiWildcards == true  );

		sOut.clear();
		CHECK ( REST.Simulate(Options, Routes, "/web/index.html", oss) == true );
		auto iPos = sOut.find("\r\n\r\n");
		CHECK ( iPos != npos );
		if (iPos != npos)
		{
			sOut.erase(0, iPos+4);
		}
		CHECK ( sOut == sWebContent );

		sOut.clear();
		CHECK ( REST.Simulate(Options, Routes, "/web", oss) == true );
		CHECK ( sOut.starts_with("HTTP/1.1 301 ") );
		CHECK ( sOut.contains("\r\nlocation: /web/\r\n") );

		sOut.clear();
		CHECK ( REST.Simulate(Options, Routes, "/web/", oss) == true );
		iPos = sOut.find("\r\n\r\n");
		CHECK ( iPos != npos );
		if (iPos != npos)
		{
			sOut.erase(0, iPos+4);
		}
		CHECK ( sOut == sWebContent );

		sOut.clear();
		CHECK ( REST.Simulate(Options, Routes, "/web/test (spaced name).html", oss) == true );
		iPos = sOut.find("\r\n\r\n");
		CHECK ( iPos != npos );
		if (iPos != npos)
		{
			sOut.erase(0, iPos+4);
		}
		CHECK ( sOut == sWebContent );
	}

	SECTION("HTTP SIM STATIC TABLE")
	{
		constexpr KStringView sWebContent = "<html><body>hello world</body></html>";
		KTempDir WebRoot;
		{
			KOutFile OutFile(kFormat("{}/index.htm", WebRoot.Name()));
			CHECK ( OutFile.is_open() );
			OutFile.Write(sWebContent);
		}
		{
			KOutFile OutFile(kFormat("{}/test.html", WebRoot.Name()));
			CHECK ( OutFile.is_open() );
			OutFile.Write(sWebContent);
		}

		constexpr KRESTRoutes::FunctionTable RTable[]
		{
			{ "GET", false, "/test",               rest_test },
			{ "GET", false, "/help",               rest_test, KRESTRoute::PLAIN },
			{ "GET", false, "noslashpath",         rest_test },
			{ "GET", false, "/user/:NAME/address", rest_test },
			{ "GET", false, "/user/:UID",          rest_test },
		};

		class RClass
		{
		public:
			void rest_test2(KRESTServer& http) { }
		};

		RClass RR;

		KString sTestRoot = WebRoot.Name();
		sTestRoot += "/test.html";

		KRESTRoutes::MemberFunctionTable<RClass> MTable[]
		{
			{ "REWRITE",  false, "^/www/" , "/web/"  },
			{ "REDIRECT", false, "^/www2/", "/web/"  },

			{ "GET", false, "/rr/test",               &RClass::rest_test2 },
			{ "GET", false, "/rr/help",               &RClass::rest_test2, KRESTRoute::PLAIN },
			{ "GET", false, "rr/noslashpath",         &RClass::rest_test2, KRESTRoute::JSON  },
			{ "GET", false, "/rr/user/:NAME/address", &RClass::rest_test2 },
			{ "GET", false, "/rr/user/:UID",          &RClass::rest_test2 },
			{ "GET", false, "/test.html",             sTestRoot           },
			{ "GET", false, "/web/*",                 WebRoot.Name()      }
		};

		KRESTRoutes Routes;

		Routes.AddFunctionTable(RTable);
		Routes.AddMemberFunctionTable(RR, MTable);

		KString sOut;
		KOutStringStream oss(sOut);

		KREST::Options Options;
		Options.bPrettyPrint = true;
		Options.Type = KREST::SIMULATE_HTTP;

		KREST REST;

		sOut.clear();
		CHECK ( REST.Simulate(Options, Routes, "/test", oss) == true );

		sOut.clear();
		CHECK ( REST.Simulate(Options, Routes, "/test/", oss) == true );

		sOut.clear();
		CHECK ( REST.Simulate(Options, Routes, "/help", oss) == true );

		sOut.clear();
		CHECK ( REST.Simulate(Options, Routes, "/noslashpath", oss) == false );

		sOut.clear();
		CHECK ( REST.Simulate(Options, Routes, "/user/7654", oss) == true );

		sOut.clear();
		CHECK ( REST.Simulate(Options, Routes, "/user/Peter/address", oss) == true );

		sOut.clear();
		KString sCompare = "HTTP/1.1 404 NOT FOUND\r\ncontent-type: application/json\r\nx-content-type-options: nosniff\r\ncontent-length: 45\r\nconnection: close\r\n\r\n{\n\t\"message\": \"invalid path: GET /unknown\"\n}\n";

		CHECK ( REST.Simulate(Options, Routes, "/unknown", oss) == false );
		CHECK ( sOut == sCompare );

		sOut.clear();
		CHECK ( REST.Simulate(Options, Routes, "/rr/test", oss) == true );

		sOut.clear();
		CHECK ( REST.Simulate(Options, Routes, "/rr/help", oss) == true );

		sOut.clear();
		CHECK ( REST.Simulate(Options, Routes, "/rr/noslashpath", oss) == false );

		sOut.clear();
		CHECK ( REST.Simulate(Options, Routes, "/rr/user/7654", oss) == true );

		sOut.clear();
		CHECK ( REST.Simulate(Options, Routes, "/rr/user/Peter/address", oss) == true );

		sOut.clear();
		CHECK ( REST.Simulate(Options, Routes, "/web/", oss) == true );
		auto iPos = sOut.find("\r\n\r\n");
		CHECK ( iPos != npos );
		if (iPos != npos)
		{
			sOut.erase(0, iPos+4);
		}
		CHECK ( sOut == sWebContent );

		sOut.clear();
		CHECK ( REST.Simulate(Options, Routes, "/www/", oss) == true );
		auto iPos3 = sOut.find("\r\n\r\n");
		CHECK ( iPos3 != npos );
		if (iPos3 != npos)
		{
			sOut.erase(0, iPos3+4);
		}
		CHECK ( sOut == sWebContent );

		sOut.clear();
		CHECK ( REST.Simulate(Options, Routes, "/www2/path/to/index.html", oss) == false );
		CHECK ( sOut.contains("HTTP/1.1 301 MOVED PERMANENTLY") );
		CHECK ( sOut.contains("location: /web/path/to/index.html") );
		CHECK ( sOut.contains("content-length: 0") );

		sOut.clear();
		CHECK ( REST.Simulate(Options, Routes, "/test.html", oss) == true );
		auto iPos1 = sOut.find("\r\n\r\n");
		CHECK ( iPos1 != npos );
		if (iPos1 != npos)
		{
			sOut.erase(0, iPos1+4);
		}
		CHECK ( sOut == sWebContent );

		sOut.clear();
		CHECK ( REST.Simulate(Options, Routes, "/web/unknown.html", oss) == true );
		CHECK ( sOut.contains("HTTP/1.1 404 NOT FOUND") );
		auto iPos2 = sOut.find("\r\n\r\n");
		CHECK ( iPos2 != npos );
		if (iPos2 != npos)
		{
			sOut.erase(0, iPos2+4);
		}
		CHECK ( sOut == "<html><head>HTTP Error 404</head><body><h2>404 file not found </h2></body></html>\n" );

		// a decoded request path must not reach the 404 page at all
		sOut.clear();
		CHECK ( REST.Simulate(Options, Routes, "/web/%3Cscript%3Ealert(1)%3C%2Fscript%3E.html", oss) == true );
		CHECK ( sOut.contains("HTTP/1.1 404 NOT FOUND") );
		CHECK ( sOut.contains("content-type: text/html; charset=UTF-8") );
		CHECK ( sOut.contains("x-content-type-options: nosniff") );
		CHECK_FALSE ( sOut.contains("<script>") );
		CHECK_FALSE ( sOut.contains("alert(1)") );
	}

	SECTION("timeout option")
	{
		KREST::Options Options;

		// both defaults give the same timeout
		CHECK ( Options.GetTimeout() == chrono::seconds(5) );

		Options.Timeout = chrono::milliseconds(1500);
		CHECK ( Options.GetTimeout() == chrono::milliseconds(1500) );

		// if both are changed from their defaults, Timeout wins
		Options.iTimeout = 2;
		CHECK ( Options.GetTimeout() == chrono::milliseconds(1500) );

		// the deprecated iTimeout is used while Timeout has its default
		Options.Timeout = chrono::seconds(5);
		CHECK ( Options.GetTimeout() == chrono::seconds(2) );
	}

	SECTION("HTTP keepalive timeout")
	{
		KRESTRoutes Routes;

		uint16_t iCalledTest { 0 };

		Routes.AddRoute({ KHTTPMethod::GET, false, "/test", [&](KRESTServer& http)
		{
			++iCalledTest;
			http.json.tx["response"] = "hello world";
		}});

		KREST::Options Options;
		Options.Type             = KREST::HTTP;
		Options.iPort            = 30313;
		Options.bBlocking        = false;
		// the keep-alive timeout below the socket timeout shows that the idle
		// connection is not kept for that long
		Options.Timeout          = chrono::seconds(1);
		Options.KeepAliveTimeout = chrono::milliseconds(300);
		Options.bCreateEphemeralCert = false;

		KREST REST;

		if (!REST.Execute(Options, Routes))
		{
			CHECK ( REST.Error() == "" );
		}
		else
		{
			KHTTPError ec;
			KJsonRestClient Client("http://localhost:30313");
			Client.AllowConnectionRetry(false);

			// within the keep-alive timeout the connection is still there
			Client.Get("test").SetError(ec).Request();
			CHECK ( ec.value() == 0 );
			Client.Get("test").SetError(ec).Request();
			CHECK ( ec.value() == 0 );
			CHECK ( iCalledTest == 2 );

			// after it, the server has closed the idle connection, although the
			// socket timeout of 1 s has not passed yet - without a retry the request fails
			std::this_thread::sleep_for(chrono::milliseconds(700));
			Client.Get("test").SetError(ec).Request();
			CHECK ( ec.value() != 0 );
			CHECK ( iCalledTest == 2 );

			// the first request of a connection does not have to come within the
			// keep-alive timeout
			KTCPStream Stream(KTCPEndPoint("127.0.0.1:30313"), KStreamOptions(chrono::seconds(5)));
			REQUIRE ( Stream.is_open() );
			std::this_thread::sleep_for(chrono::milliseconds(600));
			Stream.Write("GET /test HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n").Flush();
			KString sLine;
			CHECK ( Stream.ReadLine(sLine) );
			CHECK ( sLine.starts_with("HTTP/1.1 200") );
			CHECK ( iCalledTest == 3 );
		}
	}

	SECTION("HTTP first request timeout")
	{
		KRESTRoutes Routes;

		uint16_t iCalledTest { 0 };

		Routes.AddRoute({ KHTTPMethod::GET, false, "/test", [&](KRESTServer& http)
		{
			++iCalledTest;
			http.json.tx["response"] = "hello world";
		}});

		KREST::Options Options;
		Options.Type                 = KREST::HTTP;
		Options.iPort                = 0;
		Options.sBindAddress         = "127.0.0.1";
		Options.bBlocking            = false;
		// the socket timeout is well above the first request timeout, and above the
		// wait between the two requests of the kept connection below
		Options.Timeout              = chrono::seconds(2);
		Options.FirstRequestTimeout  = chrono::milliseconds(300);
		Options.bCreateEphemeralCert = false;

		KREST REST;
		REQUIRE ( REST.Execute(Options, Routes) );

		auto sEndpoint = kFormat("127.0.0.1:{}", REST.GetPort());
		KString sLine;

		// a request within the first request timeout is answered
		{
			KTCPStream Stream(KTCPEndPoint(sEndpoint), KStreamOptions(chrono::seconds(5)));
			REQUIRE ( Stream.is_open() );
			std::this_thread::sleep_for(chrono::milliseconds(100));
			Stream.Write("GET /test HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n").Flush();
			CHECK ( Stream.ReadLine(sLine) );
			CHECK ( sLine.starts_with("HTTP/1.1 200") );
		}

		// after it, the server has closed the connection, although the socket
		// timeout has not passed yet
		{
			KTCPStream Stream(KTCPEndPoint(sEndpoint), KStreamOptions(chrono::seconds(5)));
			REQUIRE ( Stream.is_open() );
			std::this_thread::sleep_for(chrono::milliseconds(800));
			Stream.Write("GET /test HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n").Flush();
			CHECK_FALSE ( Stream.ReadLine(sLine) );
		}

		CHECK ( iCalledTest == 1 );

		// the next request of a kept connection waits for the socket timeout
		KHTTPError ec;
		KJsonRestClient Client(kFormat("http://{}", sEndpoint));
		Client.AllowConnectionRetry(false);

		Client.Get("test").SetError(ec).Request();
		CHECK ( ec.value() == 0 );
		std::this_thread::sleep_for(chrono::milliseconds(800));
		Client.Get("test").SetError(ec).Request();
		CHECK ( ec.value() == 0 );
		CHECK ( iCalledTest == 3 );
	}

	SECTION("HTTP keepalive")
	{
		KRESTRoutes Routes;

		uint16_t iCalledTest { 0 };

		Routes.AddRoute({ KHTTPMethod::GET, false, "/test", [&](KRESTServer& http)
		{
			++iCalledTest;
			http.json.tx["response"] = "hello world";
		}});

		KREST::Options Options;
		Options.bPrettyPrint = true;
		Options.Type      = KREST::HTTP;
		Options.iPort     = 30303;
		Options.bBlocking = false;
//		Options.Timeout   = chrono::seconds(300);
		Options.bCreateEphemeralCert = false;

		KREST REST;

		if (!REST.Execute(Options, Routes))
		{
			CHECK ( REST.Error() == "" );
		}
		else
		{
			{
				iCalledTest = 0;
				KHTTPError ec;
				KJsonRestClient Client("http://localhost:30303");
				Client.RequestCompression(false);
//				Client.SetTimeout(300);
				Client.AllowConnectionRetry(false);

				auto jResult = Client.Get("test").SetError(ec).Request();

				CHECK (ec.value()   == 0  );
				CHECK (ec.message() == "" );
				CHECK (iCalledTest  == 1  );

				jResult = Client.Get("test").SetError(ec).Request();

				CHECK (ec.value()   == 0  );
				CHECK (ec.message() == "" );
				CHECK (iCalledTest  == 2  );
			}
			{
				iCalledTest = 0;
				KHTTPError ec;
				KJsonRestClient Client("http://localhost:30303");
				Client.RequestCompression(true);
//				Client.SetTimeout(300);
				Client.AllowConnectionRetry(false);

				auto jResult = Client.Get("test").SetError(ec).Request();

				CHECK (ec.value()   == 0  );
				CHECK (ec.message() == "" );
				CHECK (iCalledTest  == 1  );

				jResult = Client.Get("test").SetError(ec).Request();

				CHECK (ec.value()   == 0  );
				CHECK (ec.message() == "" );
				CHECK (iCalledTest  == 2  );
			}
		}
	}

	SECTION("CGI simulation from file keeps HTTP framing")
	{
		// A simulated CGI request from a file runs through the CGI input path. Its
		// output contract is an HTTP framed response (test baselines start with
		// the status line), not the Status: header of a real CGI
		KTempDir TempDir;
		auto sFile = kFormat("{}/request.in", TempDir.Name());
		REQUIRE ( kWriteFile(sFile,
			"# comment lines are permitted in simulated requests\n"
			"GET /test HTTP/1.0\r\n"
			"Host: localhost\r\n"
			"\r\n") );

		KRESTRoutes Routes;
		Routes.AddRoute({ KHTTPMethod::GET, false, "/test", [&](KRESTServer& http)
		{
			http.json.tx["response"] = "hello world";
		}});

		KREST::Options Options;
		Options.Type               = KREST::CGI;
		Options.Simulate.sFilename = sFile;

		KString sResponse;
		KOutStringStream oss(sResponse);
		KREST REST;
		REQUIRE ( REST.ExecuteFromFile(Options, Routes, oss) );

		CHECK ( sResponse.starts_with("HTTP/1.1 200 OK\r\n") );
		CHECK_FALSE ( sResponse.contains("Status:") );
		CHECK ( sResponse.contains("\"response\"") );
	}

	SECTION("IsNPHScript follows the web server's rule")
	{
		// Apache runs a CGI as NPH when the configured script path has a basename
		// starting with "nph-" - the path as configured, so a symlink named
		// nph-abcxyz.cgi to the plain abcxyz binary counts. SCRIPT_NAME is the fallback
		kSetEnv(KCGIInStream::SCRIPT_FILENAME, "/usr/local/bin/nph-abcxyz.cgi");
		CHECK ( KREST::IsNPHScript() );

		kSetEnv(KCGIInStream::SCRIPT_FILENAME, "/usr/local/bin/abcxyz");
		CHECK_FALSE ( KREST::IsNPHScript() );

		kUnsetEnv(KCGIInStream::SCRIPT_FILENAME);
		kSetEnv(KCGIInStream::SCRIPT_NAME, "/cgi-bin/nph-report.cgi");
		CHECK ( KREST::IsNPHScript() );

		kSetEnv(KCGIInStream::SCRIPT_NAME, "/cgi-bin/report.cgi");
		CHECK_FALSE ( KREST::IsNPHScript() );

		kUnsetEnv(KCGIInStream::SCRIPT_NAME);
		CHECK_FALSE ( KREST::IsNPHScript() );
	}

	SECTION("HTTP bind address")
	{
		KRESTRoutes Routes;

		uint16_t iCalledTest { 0 };

		Routes.AddRoute({ KHTTPMethod::GET, false, "/test", [&](KRESTServer& http)
		{
			++iCalledTest;
			http.json.tx["response"] = "hello world";
		}});

		KREST::Options Options;
		Options.Type         = KREST::HTTP;
		Options.iPort        = 30304;
		Options.sBindAddress = "127.0.0.1";
		Options.bBlocking    = false;
		Options.bCreateEphemeralCert = false;

		KREST REST;

		if (!REST.Execute(Options, Routes))
		{
			CHECK ( REST.Error() == "" );
		}
		else
		{
			KHTTPError ec;
			KJsonRestClient Client("http://127.0.0.1:30304");
			Client.RequestCompression(false);
			Client.AllowConnectionRetry(false);

			auto jResult = Client.Get("test").SetError(ec).Request();

			CHECK (ec.value()   == 0  );
			CHECK (ec.message() == "" );
			CHECK (iCalledTest  == 1  );
		}

		// an invalid bind address must fail the start, not fall back to the wildcard
		KREST::Options BadOptions;
		BadOptions.Type         = KREST::HTTP;
		BadOptions.iPort        = 30305;
		BadOptions.sBindAddress = "not.an.ip.address";
		BadOptions.bBlocking    = false;
		BadOptions.bCreateEphemeralCert = false;

		KREST BadREST;
		CHECK ( BadREST.Execute(BadOptions, Routes) == false );
	}

	SECTION("HTTP ephemeral port")
	{
		KRESTRoutes Routes;

		uint16_t iCalledTest { 0 };

		Routes.AddRoute({ KHTTPMethod::GET, false, "/test", [&](KRESTServer& http)
		{
			++iCalledTest;
			http.json.tx["response"] = "hello world";
		}});

		// port 0 lets the OS pick a free port, GetPort() reports it
		KREST::Options Options;
		Options.Type         = KREST::HTTP;
		Options.iPort        = 0;
		Options.sBindAddress = "127.0.0.1";
		Options.bBlocking    = false;
		Options.bCreateEphemeralCert = false;

		KREST REST;
		CHECK ( REST.GetPort() == 0 );

		if (!REST.Execute(Options, Routes))
		{
			CHECK ( REST.Error() == "" );
		}
		else
		{
			auto iPort = REST.GetPort();
			CHECK ( iPort != 0 );

			KHTTPError ec;
			KJsonRestClient Client(kFormat("http://127.0.0.1:{}", iPort));
			Client.RequestCompression(false);
			Client.AllowConnectionRetry(false);

			auto jResult = Client.Get("test").SetError(ec).Request();

			CHECK (ec.value()   == 0  );
			CHECK (ec.message() == "" );
			CHECK (iCalledTest  == 1  );
		}
	}

}

TEST_CASE("KREST disconnect detection")
{
	// A client that closes or resets its connection while the request is
	// processed is reported to the route by IsDisconnected() and to the
	// application by the DisconnectCallback, with the thread ID of the route -
	// applications use it to cancel the database queries of that thread.

	std::atomic<bool>        bRouteEntered   { false };
	std::atomic<bool>        bRouteDone      { false };
	std::atomic<bool>        bRouteSawIt     { false };
	std::atomic<std::size_t> iRouteThread    { 0 };
	std::atomic<std::size_t> iCallbackThread { 0 };

	KRESTRoutes Routes;

	Routes.AddRoute({ KHTTPMethod::GET, false, "/wait", [&](KRESTServer& http)
	{
		iRouteThread  = kGetTid();
		bRouteEntered = true;

		// wait up to 10 seconds for the disconnect
		for (int i = 0; i < 1000 && !http.IsDisconnected(); ++i)
		{
			kSleep(chrono::milliseconds(10));
		}

		bRouteSawIt = http.IsDisconnected();
		bRouteDone  = true;
	}});

	KREST::Options Options;
	Options.Type                 = KREST::HTTP;
	Options.iPort                = 0;
	Options.sBindAddress         = "127.0.0.1";
	Options.bBlocking            = false;
	Options.bCreateEphemeralCert = false;
	Options.bPollForDisconnect   = true;
	Options.DisconnectCallback   = [&](std::size_t iThreadID)
	{
		iCallbackThread = iThreadID;
	};

	KREST REST;
	REQUIRE ( REST.Execute(Options, Routes) );

	// sends the request, waits until the route runs, and closes the connection
	// at the end of its scope - with bReset as a reset (RST), else as a normal
	// close (FIN), which Linux reports only with POLLRDHUP
	auto RequestAndDisconnect = [&](bool bReset)
	{
		KTCPStream Stream(KTCPEndPoint(kFormat("127.0.0.1:{}", REST.GetPort())), KStreamOptions(chrono::seconds(5)));
		REQUIRE ( Stream.is_open() );

		Stream.Write("GET /wait HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n").Flush();

		for (int i = 0; i < 500 && !bRouteEntered; ++i)
		{
			kSleep(chrono::milliseconds(10));
		}

		REQUIRE ( bRouteEntered );

		if (bReset)
		{
			// with SO_LINGER on and a timeout of 0 the close resets the connection
			struct ::linger Linger;
			Linger.l_onoff  = 1;
			Linger.l_linger = 0;

			REQUIRE ( ::setsockopt(Stream.GetNativeSocket(), SOL_SOCKET, SO_LINGER, reinterpret_cast<const char*>(&Linger), sizeof(Linger)) == 0 );
		}
	};

	SECTION("the client closes the connection")
	{
		RequestAndDisconnect(false);
	}

	SECTION("the client resets the connection")
	{
		RequestAndDisconnect(true);
	}

	for (int i = 0; i < 1500 && !bRouteDone; ++i)
	{
		kSleep(chrono::milliseconds(10));
	}

	CHECK ( bRouteDone      );
	CHECK ( bRouteSawIt     );
	CHECK ( iCallbackThread != 0 );
	CHECK ( iCallbackThread == iRouteThread );
}

TEST_CASE("KREST streamed answer without a body")
{
	// a handler that switches to streaming output and writes nothing (a HEAD
	// answer, say) ends the request: its headers reach the client at once, not
	// at the end of the keepalive wait, and the connection takes the next request

	KRESTRoutes Routes;

	Routes.AddRoute({ KHTTPMethod::GET, false, "/stream", [](KRESTServer& http)
	{
		http.Response.Headers.Set(KHTTPHeader::CONTENT_TYPE, KMIME::TEXT_PLAIN);
		http.Stream(/*bAllowCompressionIfPossible=*/false);
	}});

	Routes.AddRoute({ KHTTPMethod::GET, false, "/plain", [](KRESTServer& http)
	{
		http.Response.Headers.Set(KHTTPHeader::CONTENT_TYPE, KMIME::TEXT_PLAIN);
		http.SetRawOutput("ok");
	}});

	KREST::Options Options;
	Options.Type                 = KREST::HTTP;
	Options.iPort                = 0;
	Options.sBindAddress         = "127.0.0.1";
	Options.bBlocking            = false;
	Options.bCreateEphemeralCert = false;
	Options.iTimeout             = 5;   // the keepalive wait the headers must not wait for

	KREST REST;
	REQUIRE ( REST.Execute(Options, Routes) );

	// the client gives up after 2 seconds
	KTCPStream Stream(KTCPEndPoint(kFormat("127.0.0.1:{}", REST.GetPort())), KStreamOptions(chrono::seconds(2)));
	REQUIRE ( Stream.is_open() );

	// reads a status line and the headers up to the empty line
	auto ReadHead = [&]() -> std::vector<KString>
	{
		std::vector<KString> Lines;
		KString sLine;
		while (Stream.ReadLine(sLine))
		{
			sLine.TrimRight();
			if (sLine.empty()) break;
			Lines.push_back(sLine.ToLowerASCII());
		}
		return Lines;
	};

	// the keepalive wait is longer than the client's, so headers that wait for it
	// never arrive
	Stream.Write("HEAD /stream HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n").Flush();
	auto Head = ReadHead();
	REQUIRE_FALSE ( Head.empty() );
	CHECK ( Head.front().starts_with("http/1.1 200") );
	CHECK ( std::find(Head.begin(), Head.end(), "connection: keep-alive") != Head.end() );

	// the same connection answers the next request
	Stream.Write("GET /plain HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n").Flush();
	auto Plain = ReadHead();
	REQUIRE_FALSE ( Plain.empty() );
	CHECK ( Plain.front().starts_with("http/1.1 200") );
	KString sBody;
	Stream.Read(sBody, 2);
	CHECK ( sBody == "ok" );
}

TEST_CASE("KREST second Execute")
{
	// A second Execute() of the same object replaces the server, and with it the
	// objects that the sessions of the first server use. It has to wait for these
	// sessions before.

	std::atomic<bool> bRouteEntered { false };
	std::atomic<bool> bRouteDone    { false };

	KRESTRoutes Routes;

	Routes.AddRoute({ KHTTPMethod::GET, false, "/slow", [&](KRESTServer& http)
	{
		bRouteEntered = true;
		kSleep(chrono::milliseconds(200));
		http.Response.Headers.Set(KHTTPHeader::CONTENT_TYPE, KMIME::TEXT_PLAIN);
		http.SetRawOutput("ok");
		bRouteDone = true;
	}});

	KREST::Options Options;
	Options.Type                 = KREST::HTTP;
	Options.iPort                = 0;
	Options.sBindAddress         = "127.0.0.1";
	Options.bBlocking            = false;
	Options.bCreateEphemeralCert = false;
	Options.bPollForDisconnect   = true; // the sessions use the socket watch

	KREST REST;
	REQUIRE ( REST.Execute(Options, Routes) );

	// sends a request that closes the connection after its response
	auto Request = [&](KTCPStream& Stream)
	{
		Stream.Write("GET /slow HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n").Flush();
	};

	// reads the status line of the response
	auto Status = [](KTCPStream& Stream) -> KString
	{
		KString sLine;
		Stream.ReadLine(sLine);
		return sLine;
	};

	KTCPStream First(KTCPEndPoint(kFormat("127.0.0.1:{}", REST.GetPort())), KStreamOptions(chrono::seconds(2)));
	REQUIRE ( First.is_open() );
	Request(First);

	for (int i = 0; i < 2000 && !bRouteEntered; ++i)
	{
		kSleep(chrono::milliseconds(1));
	}

	REQUIRE ( bRouteEntered );

	// the session of the first server is in its route now
	REQUIRE ( REST.Execute(Options, Routes) );
	CHECK   ( bRouteDone );
	CHECK   ( Status(First).starts_with("HTTP/1.1 200") );

	// the second server answers
	KTCPStream Second(KTCPEndPoint(kFormat("127.0.0.1:{}", REST.GetPort())), KStreamOptions(chrono::seconds(2)));
	REQUIRE ( Second.is_open() );
	Request(Second);
	CHECK   ( Status(Second).starts_with("HTTP/1.1 200") );
}

#if OPENSSL_VERSION_NUMBER >= 0x30000000L
TEST_CASE("KREST TLS groups")
{
	KRSAKey  Key(2048);
	KRSACert Cert;
	REQUIRE ( Cert.Create(Key, "localhost", "US", "", "DNS:localhost,IP:127.0.0.1") );

	KRESTRoutes Routes;

	Routes.AddRoute({ KHTTPMethod::GET, false, "/group", [](KRESTServer& http)
	{
		http.Response.Headers.Set(KHTTPHeader::CONTENT_TYPE, KMIME::TEXT_PLAIN);
		http.SetRawOutput("ok");
	}});

	KREST::Options Options;
	Options.Type                 = KREST::HTTP;
	Options.iPort                = 0;
	Options.sBindAddress         = "127.0.0.1";
	Options.Timeout              = chrono::seconds(2);
	Options.bBlocking            = false;
	Options.bCreateEphemeralCert = false;
	Options.bPEMsAreFilenames    = false;
	Options.sCert                = Cert.GetPEM();
	Options.sKey                 = Key.GetPEM(true);
	Options.sTLSGroups           = "secp384r1";

	KREST REST;
	REQUIRE ( REST.Execute(Options, Routes) );

	// requests the route with a client that offers sGroups, and returns the status line
	auto Status = [&REST](KStringView sGroups) -> KString
	{
		KString sLine;

		KTLSContext Client(false);
		REQUIRE ( Client.SetGroups(sGroups) == true );

		KTLSStream Stream(Client, chrono::seconds(2));

		if (Stream.Connect(KTCPEndPoint(kFormat("127.0.0.1:{}", REST.GetPort())), KStreamOptions(chrono::seconds(2))))
		{
			Stream.Write("GET /group HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n").Flush();
			Stream.ReadLine(sLine);
		}

		return sLine;
	};

	CHECK ( Status("secp384r1").starts_with("HTTP/1.1 200") );
	CHECK ( Status("secp256r1") == "" );

	// a list that the TLS library refuses
	Options.sTLSGroups = "NoSuchGroup";

	KREST Refused;
	CHECK ( Refused.Execute(Options, Routes) == false );
	CHECK ( Refused.GetLastError().contains("NoSuchGroup") );
}
#endif

#ifdef DEKAF2_IS_LINUX
// needs /dev/full, which only Linux has
TEST_CASE("KREST aborted compression cache pass")
{
	// a compression cache pass that fails after its transmission started leaves the
	// chunked response without its end, so the client sees that it is incomplete, and
	// the access log gets status 500. One that fails before its transmission started
	// sends the file uncompressed

	KTempDir WebRoot;
	KTempDir CacheRoot;
	KTempDir EarlyCacheRoot;

	// half random, so the compressed data does not fit into the buffer of the entry file
	KString sContent;
	for (int i = 0; i < 2000; ++i)
	{
		sContent += kFormat("line {} of a file that compresses well\n", i);
	}
	std::mt19937 Random(7);
	for (int i = 0; i < 64 * 1024; ++i)
	{
		sContent += static_cast<char>(Random() & 0xff);
	}
	auto sSource = kFormat("{}/abort.txt", WebRoot.Name());
	REQUIRE ( kWriteFile(sSource, sContent) );

	KRESTRoutes Routes;
	Routes.AddWebServer(WebRoot.Name(), "/web/*", KWebServerPermissions(KJSON{{ "permissions", "read|browse" }}),
	                    KJSON{{ "compression_cache", CacheRoot.Name() }, { "compression_deadline", 0 }});
	// a deadline that is never reached: the pass ends before the transmission starts
	Routes.AddWebServer(WebRoot.Name(), "/early/*", KWebServerPermissions(KJSON{{ "permissions", "read|browse" }}),
	                    KJSON{{ "compression_cache", EarlyCacheRoot.Name() }, { "compression_deadline", 3600 }});

	KREST::Options Options;
	Options.Type                 = KREST::HTTP;
	Options.iPort                = 0;
	Options.sBindAddress         = "127.0.0.1";
	Options.bBlocking            = false;
	Options.bCreateEphemeralCert = false;
	Options.iTimeout             = 5;

	// the status the access log gets: the post response callback runs right before the
	// log is written, and before the connection is closed
	std::atomic<uint16_t> iLoggedStatus { 0 };
	Options.PreRouteCallback = [&](KRESTServer& http)
	{
		http.SetPostResponseCallback([&](const KRESTServer& http) { iLoggedStatus = http.Response.GetStatusCode(); });
	};

	KREST REST;
	REQUIRE ( REST.Execute(Options, Routes) );

	// sends a request with Connection: close and reads the response up to the closed connection
	auto Get = [&](KStringView sPath) -> KString
	{
		iLoggedStatus = 0;
		KTCPStream Stream(KTCPEndPoint(kFormat("127.0.0.1:{}", REST.GetPort())), KStreamOptions(chrono::seconds(2)));
		REQUIRE ( Stream.is_open() );
		Stream.Write(kFormat("GET {} HTTP/1.1\r\nHost: 127.0.0.1\r\nAccept-Encoding: gzip\r\nConnection: close\r\n\r\n", sPath)).Flush();
		return Stream.ReadRemaining();
	};

	// removes the entry, and redirects its temporary file to a device that fails every write
	auto BreakEntry = [&](KCompressionCache& Probe)
	{
		auto Entry = Probe.Lookup(WebRoot.Name(), "abort.txt", KFileStat(sSource), KHTTPCompression::GZIP);
		REQUIRE ( Entry.Status == KCompressionCache::State::Hit );
		REQUIRE ( kRemoveFile(Entry.sPath) );
		REQUIRE ( kCreateSymlink("/dev/full", kFormat("{}.tmp", Entry.sPath)) );
	};

	// a first pass creates the entry and ends the chunked transfer
	auto sResponse = Get("/web/abort.txt");
	CHECK ( sResponse.ToLowerASCII().contains("transfer-encoding: chunked\r\n") );
	CHECK ( sResponse.ends_with("\r\n0\r\n\r\n") );
	CHECK ( iLoggedStatus == 200 );

	KCompressionCache Probe(CacheRoot.Name());
	BreakEntry(Probe);

	sResponse = Get("/web/abort.txt");
	{
		INFO ( sResponse.Left(300) );
		CHECK ( sResponse.starts_with("HTTP/1.1 200") );
		CHECK ( sResponse.ToLowerASCII().contains("transfer-encoding: chunked\r\n") );
		CHECK_FALSE ( sResponse.contains("\r\n0\r\n\r\n") );
		CHECK ( iLoggedStatus == 500 );
	}
	CHECK ( Probe.Lookup(WebRoot.Name(), "abort.txt", KFileStat(sSource), KHTTPCompression::GZIP).Status == KCompressionCache::State::Miss );

	// the same failing write before the transmission started
	sResponse = Get("/early/abort.txt");
	CHECK ( sResponse.starts_with("HTTP/1.1 200") );
	CHECK ( iLoggedStatus == 200 );

	KCompressionCache EarlyProbe(EarlyCacheRoot.Name());
	BreakEntry(EarlyProbe);

	sResponse = Get("/early/abort.txt");
	INFO ( sResponse.Left(300) );
	CHECK ( sResponse.starts_with("HTTP/1.1 200") );
	CHECK ( sResponse.ends_with(sContent) );
	CHECK ( iLoggedStatus == 200 );
}
#endif
