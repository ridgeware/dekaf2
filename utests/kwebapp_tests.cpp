#include "catch.hpp"

#include <dekaf2/core/init/kdefinitions.h>
#include <dekaf2/web/app/kwebapp.h>
#include <dekaf2/web/objects/kwebobjects.h>
#include <dekaf2/util/misc/kversion.h>
#include <dekaf2/net/tcp/ktcpstream.h>
#include <dekaf2/net/tls/ktlsstream.h>
#include <dekaf2/http/websocket/kwebsocketclient.h>
#include <dekaf2/core/format/kformat.h>
#include <dekaf2/system/os/ksystem.h>
#include <thread>

using namespace dekaf2;

namespace {

struct Reply
{
	uint16_t iStatus { 0 };
	KString  sHeaders;
	KString  sBody;

	// the value of a response header, by its lowercase name
	KString Header(KStringView sName) const
	{
		for (auto sLine : sHeaders.Split("\n"))
		{
			if (sLine.starts_with(sName) && sLine.size() > sName.size() && sLine[sName.size()] == ':')
			{
				return KString(sLine.substr(sName.size() + 1)).Trim();
			}
		}
		return {};
	}
};

// a raw HTTP/1.1 request over an open stream, to control every header the guards look at
Reply Exchange(KIOStreamSocket& Stream, KStringView sRequestLine, std::initializer_list<KStringView> Headers, KStringView sBody = KStringView{})
{
	Reply R;

	if (!Stream.Good())
	{
		return R;
	}

	Stream.SetWriterEndOfLine("\r\n");
	Stream.SetReaderRightTrim("\r\n");
	Stream.WriteLine(sRequestLine);

	for (auto sHeader : Headers)
	{
		Stream.WriteLine(sHeader);
	}

	if (!sBody.empty())
	{
		Stream.WriteLine("Content-Type: application/x-www-form-urlencoded");
		Stream.WriteLine(kFormat("Content-Length: {}", sBody.size()));
	}

	Stream.WriteLine("Connection: close");
	Stream.WriteLine("");
	Stream.Write(sBody);
	Stream.Flush();

	KString sLine;

	if (!Stream.ReadLine(sLine))
	{
		return R;
	}

	// HTTP/1.1 403 Forbidden
	R.iStatus = sLine.Mid(9, 3).UInt16();

	// header names lowercased, values as they are
	while (Stream.ReadLine(sLine) && !sLine.empty())
	{
		auto iColon = sLine.find(':');
		R.sHeaders += KStringView(sLine).substr(0, iColon).ToLowerASCII();
		R.sHeaders += KStringView(sLine).substr(iColon);
		R.sHeaders += '\n';
	}

	Stream.ReadRemaining(R.sBody);

	return R;
}

// plain HTTP to the loopback server
Reply Request(uint16_t iPort, KStringView sRequestLine, std::initializer_list<KStringView> Headers)
{
	KTCPStream Stream(KTCPEndPoint(kFormat("127.0.0.1:{}", iPort)),
	                  KStreamOptions(KStreamOptions::CancelOnTimeout, chrono::seconds(2)));
	return Exchange(Stream, sRequestLine, Headers);
}

// TLS to the network server, the ephemeral certificate is not verified
Reply TLSRequest(uint16_t iPort, KStringView sRequestLine, std::initializer_list<KStringView> Headers, KStringView sBody = KStringView{})
{
	KTLSStream Stream(KTCPEndPoint(kFormat("127.0.0.1:{}", iPort)),
	                  KStreamOptions(KStreamOptions::None, chrono::seconds(5)));
	return Exchange(Stream, sRequestLine, Headers, sBody);
}

} // end of anonymous namespace

TEST_CASE("KWebApp")
{
	SECTION("webview version")
	{
#if DEKAF2_HAS_WEBVIEW
		// the vendored amalgamation in from/webview reports a semantic version
		KVersion Version;
		CHECK ( Version.Parse(kGetWebViewVersion()) == true );
		CHECK ( Version.size()                      == 3    );
		CHECK ( KWebApp::HasWindow()                == true );
#else
		// a build without the system webview: no window, and no version of it
		CHECK ( kGetWebViewVersion().empty()        == true  );
		CHECK ( KWebApp::HasWindow()                == false );
#endif
	}

#if !DEKAF2_HAS_WEBVIEW
	SECTION("no window in a build without the system webview")
	{
		KRESTRoutes      None;
		KWebApp::Options WithWindow;
		// bWindow is true by default
		KWebApp NoWindow(std::move(WithWindow), None);
		CHECK ( NoWindow.HasError()               == true );
		CHECK ( NoWindow.IsOtherInstanceRunning() == false );
		CHECK ( NoWindow.GetPort()                == 0    );
		CHECK ( NoWindow.Run()                    == 1    );
	}
#endif

	KRESTRoutes Routes;

	Routes.AddRoute({ KHTTPMethod::GET, false, "", [](KRESTServer& HTTP)
	{
		HTTP.json.tx["page"] = "home";
	}});

	Routes.AddRoute({ KHTTPMethod::GET, false, "/data", [](KRESTServer& HTTP)
	{
		HTTP.json.tx["page"] = "data";
	}});

	// what the hosted site may call itself (Options.SitePaths)
	Routes.AddRoute({ KHTTPMethod::GET, false, "/site", [](KRESTServer& HTTP)
	{
		HTTP.json.tx["page"] = "site";
	}});

	// the server alone, no window
	KWebApp::Options Options;
	Options.bWindow        = false;
	Options.AllowedOrigins = { "https://Example.com/some/path", "http://intranet:8080" };
	Options.SitePaths      = { "/site" };

	KWebApp App(std::move(Options), Routes);
	REQUIRE ( App.HasError() == false );

	auto iPort  = App.GetPort();
	auto sToken = KString(App.GetToken());

	CHECK ( iPort         != 0  );
	CHECK ( sToken.size() == 64 );
	CHECK ( App.GetNetworkPort() == 0 );

	auto sHost   = kFormat("Host: 127.0.0.1:{}", iPort);
	auto sOrigin = kFormat("Origin: http://127.0.0.1:{}", iPort);
	auto sCookie = kFormat("Cookie: kwa={}", sToken);

	SECTION("desktop bindings are reserved")
	{
		CHECK ( App.Bind("notify",       [](const KJSON&) -> KJSON { return true; }) == false );
		CHECK ( App.Bind("openExternal", [](const KJSON&) -> KJSON { return true; }) == false );
		CHECK ( App.Bind("openFile",     [](const KJSON&) -> KJSON { return true; }) == false );
		CHECK ( App.Bind("saveFile",     [](const KJSON&) -> KJSON { return true; }) == false );
		CHECK ( App.Bind("setBadge",     [](const KJSON&) -> KJSON { return true; }) == false );
		CHECK ( App.Bind("requestAttention", [](const KJSON&) -> KJSON { return true; }) == false );
		CHECK ( App.Bind("cancelAttention",  [](const KJSON&) -> KJSON { return true; }) == false );
		CHECK ( App.Bind("activate",     [](const KJSON&) -> KJSON { return true; }) == false );
		CHECK ( App.Bind("confirm",      [](const KJSON&) -> KJSON { return true; }) == false );
		CHECK ( App.Bind("saveSecret",   [](const KJSON&) -> KJSON { return true; }) == false );
		CHECK ( App.Bind("loadSecret",   [](const KJSON&) -> KJSON { return true; }) == false );
		CHECK ( App.Bind("deleteSecret", [](const KJSON&) -> KJSON { return true; }) == false );
		CHECK ( App.Bind("mine",         [](const KJSON&) -> KJSON { return true; }) == true  );
		CHECK ( App.Bind("mine",         [](const KJSON&) -> KJSON { return true; }) == false );
		CHECK ( App.Bind("not valid",    [](const KJSON&) -> KJSON { return true; }) == false );
	}

	SECTION("paths for the hosted site")
	{
		auto sSite     = kFormat("GET /site?token={} HTTP/1.1", sToken);
		auto sSiteData = kFormat("GET /data?token={} HTTP/1.1", sToken);

		// the site calls with its origin and the token: allowed
		auto R = Request(iPort, sSite, { sHost, "Origin: https://example.com" });
		CHECK ( R.iStatus == 200 );
		CHECK ( R.sBody.contains("\"site\"") );
		// the origin counts as everywhere else: not the path, not the case
		CHECK ( Request(iPort, sSite, { sHost, "Origin: https://EXAMPLE.com" }).iStatus == 200 );
		CHECK ( Request(iPort, sSite, { sHost, "Origin: http://intranet:8080" }).iStatus == 200 );
		// a foreign origin: refused
		CHECK ( Request(iPort, sSite, { sHost, "Origin: https://evil.example" }).iStatus == 403 );
		// no origin at all: refused, a browser always sends one
		CHECK ( Request(iPort, sSite, { sHost }).iStatus == 403 );
		// the right origin, no token: refused
		CHECK ( Request(iPort, "GET /site HTTP/1.1", { sHost, "Origin: https://example.com" }).iStatus == 403 );
		// a path that is not a site path stays closed to the site
		CHECK ( Request(iPort, sSiteData, { sHost, "Origin: https://example.com" }).iStatus == 403 );
		// and the shell itself still reaches the site path with its cookie
		CHECK ( Request(iPort, "GET /site HTTP/1.1", { sHost, sCookie }).iStatus == 200 );
	}

	SECTION("desktop calls are no-ops without a window")
	{
		// nothing to reach: no badge, no bounce, no window - and no crash
		App.SetBadge("3");
		App.RequestAttention(true);
		App.CancelAttention();
		App.Activate();
		CHECK ( App.Confirm("a question", "and its explanation") == false );
		App.SetTrayIcon("");
		App.Show();
		App.Hide();
		CHECK ( App.IsWindowVisible() == false );
		App.Navigate("https://example.com/");
		App.Navigate("https://not.allowed.example/");
		App.ClearWebCache();
		App.OnDownload         ([](KStringView, KStringView) {});
		App.OnNotificationClick([](KStringView) {});
	}

	SECTION("the window shows the loopback server and the allowed origins")
	{
		CHECK ( App.IsAllowedURL(kFormat("http://127.0.0.1:{}/", iPort))          == true  );
		CHECK ( App.IsAllowedURL(kFormat("http://127.0.0.1:{}/_kwa/enter", iPort)) == true  );
		CHECK ( App.IsAllowedURL("about:blank")                                    == true  );
		// the origin is what counts: scheme, host and port - not the path, not the case
		CHECK ( App.IsAllowedURL("https://example.com/")                           == true  );
		CHECK ( App.IsAllowedURL("https://EXAMPLE.com:443/other?x=1")              == true  );
		CHECK ( App.IsAllowedURL("http://intranet:8080/a/b")                       == true  );
		CHECK ( App.IsAllowedURL("http://intranet/a/b")                            == false );
		CHECK ( App.IsAllowedURL("http://intranet:8081/")                          == false );
		CHECK ( App.IsAllowedURL("http://example.com/")                            == false );
		CHECK ( App.IsAllowedURL("https://evil.example.com/")                      == false );
		CHECK ( App.IsAllowedURL("https://example.com.evil/")                      == false );
		CHECK ( App.IsAllowedURL(kFormat("http://localhost:{}/", iPort))           == false );
		CHECK ( App.IsAllowedURL(kFormat("http://127.0.0.1:{}/", iPort + 1))       == false );
		CHECK ( App.IsAllowedURL("file:///etc/passwd")                             == false );
		CHECK ( App.IsAllowedURL("javascript:alert(1)")                            == false );
		CHECK ( App.IsAllowedURL("")                                               == false );
	}

	SECTION("a wildcard allows every web site, and nothing else")
	{
		KWebApp::Options Any;
		Any.bWindow        = false;
		Any.AllowedOrigins = { "*" };

		KWebApp AnyApp(std::move(Any), Routes);
		REQUIRE ( AnyApp.HasError() == false );

		CHECK ( AnyApp.IsAllowedURL("https://anything.example/") == true  );
		CHECK ( AnyApp.IsAllowedURL("http://anything.example/")  == true  );
		CHECK ( AnyApp.IsAllowedURL("file:///etc/passwd")        == false );
		CHECK ( AnyApp.IsAllowedURL("ftp://anything.example/")   == false );
	}

	SECTION("the built-in texts are complete in every language")
	{
		CHECK ( (App.GetCatalog().GetLanguages() == std::vector<KString>{ "de", "en", "es", "fr", "it", "ja", "ko", "zh-Hans", "zh-Hant" }) );
		CHECK ( App.GetCatalog().Check().empty() == true );
		CHECK ( App.GetCatalog().Get("de", "kwa.login.user") == "Benutzername" );
		CHECK ( (App.GetCatalog().Format("en", "kwa.download.done", { { "file", "a.txt" } }) == "Downloaded a.txt") );
		// the language of menus and notifications is one the catalog has
		CHECK ( App.GetCatalog().HasLanguage(App.GetLanguage()) == true );
	}

	SECTION("the application's catalog merges over the built-in texts")
	{
		KStringCatalog Mine("en");
		Mine.AddLanguage("en", kjson::Parse(R"({ "app.hello": "Hello", "kwa.login.submit": "Let me in" })"));
		Mine.AddLanguage("nl", kjson::Parse(R"({ "app.hello": "Hallo" })"));

		KWebApp::Options WithCatalog;
		WithCatalog.bWindow   = false;
		WithCatalog.Catalog   = &Mine;
		WithCatalog.sLanguage = "nl-BE";

		KWebApp Localized(std::move(WithCatalog), Routes);
		REQUIRE ( Localized.HasError() == false );

		CHECK ( (Localized.GetCatalog().GetLanguages() == std::vector<KString>{ "de", "en", "es", "fr", "it", "ja", "ko", "nl", "zh-Hans", "zh-Hant" }) );
		CHECK ( Localized.GetCatalog().Get("en", "app.hello")        == "Hello"        );
		CHECK ( Localized.GetCatalog().Get("nl", "app.hello")        == "Hallo"        );
		CHECK ( Localized.GetCatalog().Get("en", "kwa.login.submit") == "Let me in"    ); // overridden
		CHECK ( Localized.GetCatalog().Get("de", "kwa.login.submit") == "Anmelden"     ); // ours
		CHECK ( Localized.GetCatalog().Get("nl", "kwa.login.submit") == "Let me in"    ); // nl has none, the default
		// the requested nl-BE becomes the available nl
		CHECK ( Localized.GetLanguage() == "nl" );

		KWebApp::Options Unknown;
		Unknown.bWindow   = false;
		Unknown.sLanguage = "xx";
		KWebApp English(std::move(Unknown), Routes);
		CHECK ( English.GetLanguage() == "en" );
	}

	SECTION("the settings of the last run")
	{
		// the config directory of the app lives in a temporary home
		KTempDir Home;
#ifdef DEKAF2_IS_WINDOWS
		constexpr KStringViewZ sHomeVar = "USERPROFILE";
#else
		constexpr KStringViewZ sHomeVar = "HOME";
#endif
		struct HomeGuard
		{
			KString sName;
			KString sOld;
			HomeGuard(KStringViewZ sVar, KStringViewZ sNew) : sName(sVar), sOld(kGetEnv(sVar)) { kSetEnv(sVar, sNew); }
			~HomeGuard() { kSetEnv(sName, sOld); }
		} Guard(sHomeVar, Home.Name());

		// inside a container the directory is /home/<app>, not below the temporary home
		auto sDir      = kGetConfigPathFor("kwebapp-settings-test", false);
		auto sSettings = kFormat("{}/kwa_settings.json", sDir);
		struct DirGuard
		{
			KString sDir;
			bool    bRemove;
			~DirGuard() { if (bRemove) kRemoveDir(sDir); }
		} Remove { sDir, !sDir.starts_with(Home.Name()) };
		REQUIRE ( kCreateDir(sDir) );
		REQUIRE ( kWriteFile(sSettings, R"({ "language": "ko", "window": { "width": 800, "height": 600 } })") );

		auto MakeOptions = []()
		{
			KWebApp::Options Opts;
			Opts.bWindow  = false;
			Opts.sAppName = "kwebapp-settings-test";
			return Opts;
		};

		{
			KWebApp Settled(MakeOptions(), Routes);
			REQUIRE ( Settled.HasError() == false );
			CHECK ( Settled.GetLanguage() == "ko" );
		}

		// a broken settings file is reported and ignored
		REQUIRE ( kWriteFile(sSettings, "{ \"language\": ") );
		{
			KWebApp Fresh(MakeOptions(), Routes);
			CHECK ( Fresh.HasError() == false );
			CHECK ( Fresh.GetCatalog().HasLanguage(Fresh.GetLanguage()) == true );
		}
	}

	SECTION("secrets")
	{
		// a key of its own, in case a run before left one behind
		auto sKey = kFormat("utest-{}", kGetPid());

		CHECK ( App.SaveSecret("", "nothing") == false );
		CHECK ( App.LoadSecret("").empty()    == true  );

		if (App.SaveSecret(sKey, "s3cret"))
		{
			// the platform's store is available: the round trip
			KString sValue;
			CHECK ( App.LoadSecret(sKey, sValue) == true     );
			CHECK ( sValue                        == "s3cret" );
			CHECK ( App.LoadSecret(sKey)          == "s3cret" );
			// a second save replaces the value
			CHECK ( App.SaveSecret(sKey, "changed") == true      );
			CHECK ( App.LoadSecret(sKey)            == "changed" );
			CHECK ( App.DeleteSecret(sKey)          == true      );
			CHECK ( App.LoadSecret(sKey, sValue)    == false     );
			CHECK ( App.LoadSecret(sKey).empty()    == true      );
			// deleting what is not there is fine
			CHECK ( App.DeleteSecret(sKey)          == true      );
		}
		else
		{
			// no credential store here (a headless build machine): nothing to read back
			KString sValue;
			CHECK ( App.LoadSecret(sKey, sValue) == false );
		}
	}

	SECTION("only web URLs leave the application")
	{
		// these never reach the platform, so nothing opens during the test
		CHECK ( App.OpenExternal("file:///etc/passwd")   == false );
		CHECK ( App.OpenExternal("javascript:alert(1)")  == false );
		CHECK ( App.OpenExternal("ftp://example.com/")   == false );
		CHECK ( App.OpenExternal("")                     == false );
	}

	SECTION("no token")
	{
		CHECK ( Request(iPort, "GET / HTTP/1.1", { sHost }).iStatus == 403 );
		// also for paths that no route serves - the guard runs before routing
		CHECK ( Request(iPort, "GET /favicon.ico HTTP/1.1", { sHost }).iStatus == 403 );
		// and for the network-only paths
		CHECK ( Request(iPort, "GET /healthz HTTP/1.1", { sHost }).iStatus == 403 );
		CHECK ( Request(iPort, "GET /login HTTP/1.1",   { sHost }).iStatus == 403 );
	}

	SECTION("wrong token")
	{
		CHECK ( Request(iPort, "GET / HTTP/1.1", { sHost, "Cookie: kwa=0123456789abcdef" }).iStatus == 403 );
	}

	SECTION("token")
	{
		auto R = Request(iPort, "GET / HTTP/1.1", { sHost, sCookie });
		CHECK ( R.iStatus == 200 );
		CHECK ( R.sBody.contains("home") );

		R = Request(iPort, "GET /data HTTP/1.1", { sHost, sCookie });
		CHECK ( R.iStatus == 200 );
		CHECK ( R.sBody.contains("data") );

		// the network paths do not exist for the window
		CHECK ( Request(iPort, "GET /healthz HTTP/1.1", { sHost, sCookie }).iStatus == 404 );
		CHECK ( Request(iPort, "GET /login HTTP/1.1",   { sHost, sCookie }).iStatus == 404 );
	}

	SECTION("wrong host")
	{
		CHECK ( Request(iPort, "GET / HTTP/1.1", { kFormat("Host: localhost:{}", iPort), sCookie }).iStatus == 403 );
		CHECK ( Request(iPort, "GET / HTTP/1.1", { kFormat("Host: 127.0.0.1:{}", iPort + 1), sCookie }).iStatus == 403 );
	}

	SECTION("origin")
	{
		CHECK ( Request(iPort, "GET / HTTP/1.1", { sHost, sCookie, sOrigin }).iStatus == 200 );
		CHECK ( Request(iPort, "GET / HTTP/1.1", { sHost, sCookie, "Origin: http://evil.example" }).iStatus == 403 );
		CHECK ( Request(iPort, "GET / HTTP/1.1", { sHost, sCookie, "Origin: http://localhost:80" }).iStatus == 403 );
	}

	SECTION("fetch metadata")
	{
		CHECK ( Request(iPort, "GET / HTTP/1.1", { sHost, sCookie, "Sec-Fetch-Site: same-origin" }).iStatus == 200 );
		CHECK ( Request(iPort, "GET / HTTP/1.1", { sHost, sCookie, "Sec-Fetch-Site: none"        }).iStatus == 200 );
		CHECK ( Request(iPort, "GET / HTTP/1.1", { sHost, sCookie, "Sec-Fetch-Site: cross-site"  }).iStatus == 403 );
		CHECK ( Request(iPort, "GET / HTTP/1.1", { sHost, sCookie, "Sec-Fetch-Site: same-site"   }).iStatus == 403 );
	}

	SECTION("websocket upgrade needs an origin")
	{
		CHECK ( Request(iPort, "GET / HTTP/1.1", { sHost, sCookie, "Upgrade: websocket" }).iStatus == 403 );
	}

	SECTION("enter")
	{
		// first step: no cookie yet, a page that loads the entry again from our
		// own origin - a cookie set in a navigation that started on a web site
		// would not arrive (WebKit)
		auto R = Request(iPort, kFormat("GET /_kwa/enter?token={}&next=/data HTTP/1.1", sToken), { sHost });
		CHECK ( R.iStatus == 200 );
		CHECK ( R.Header("content-type").starts_with("text/html") );
		CHECK ( R.Header("cache-control") == "no-store" );
		CHECK ( R.Header("set-cookie").empty() );
		CHECK ( R.sBody.contains(kFormat("http-equiv=\"refresh\" content=\"0;url=/_kwa/enter?token={}&amp;step=2&amp;next=/data\"", sToken)) );

		// second step, from our own origin: the cookie, and on
		R = Request(iPort, kFormat("GET /_kwa/enter?token={}&step=2&next=/data HTTP/1.1", sToken), { sHost, "Sec-Fetch-Site: same-origin" });
		CHECK ( R.iStatus == 302 );
		CHECK ( R.Header("location") == "/data" );
		CHECK ( R.Header("set-cookie").starts_with(kFormat("kwa={}", sToken)) );
		CHECK ( R.Header("set-cookie").contains("HttpOnly") );
		CHECK ( R.Header("set-cookie").contains("SameSite=Strict") );

		// a wrong token gets neither page nor cookie
		R = Request(iPort, "GET /_kwa/enter?token=0123456789abcdef&next=/data HTTP/1.1", { sHost });
		CHECK ( R.iStatus == 403 );
		CHECK ( R.Header("set-cookie").empty() );
		CHECK ( R.sBody.contains("refresh") == false );

		R = Request(iPort, "GET /_kwa/enter?token=0123456789abcdef&step=2&next=/data HTTP/1.1", { sHost });
		CHECK ( R.iStatus == 403 );
		CHECK ( R.Header("set-cookie").empty() );

		// next stays on our origin, in both steps
		R = Request(iPort, kFormat("GET /_kwa/enter?token={}&next=//evil.example/ HTTP/1.1", sToken), { sHost });
		CHECK ( R.iStatus == 200 );
		CHECK ( R.sBody.contains("evil") == false );
		CHECK ( R.sBody.contains("&amp;next=/\"") );

		R = Request(iPort, kFormat("GET /_kwa/enter?token={}&step=2&next=//evil.example/ HTTP/1.1", sToken), { sHost });
		CHECK ( R.iStatus == 302 );
		CHECK ( R.Header("location") == "/" );

		R = Request(iPort, kFormat("GET /_kwa/enter?token={}&step=2&next=http://evil.example/ HTTP/1.1", sToken), { sHost });
		CHECK ( R.iStatus == 302 );
		CHECK ( R.Header("location") == "/" );

		// the separators of next cannot reach the attribute
		R = Request(iPort, kFormat("GET /_kwa/enter?token={}&next=/a%22b%26step=1 HTTP/1.1", sToken), { sHost });
		CHECK ( R.iStatus == 200 );
		CHECK ( R.sBody.contains("next=/a%22b%26step%3D1\"") );
	}

	SECTION("enter URL")
	{
		auto sURL = App.GetEnterURL("/data");
		CHECK ( sURL.starts_with(kFormat("http://127.0.0.1:{}/_kwa/enter?token={}&next=", iPort, sToken)) );

		// and it works as the first request: the page for the second step
		auto R = Request(iPort, kFormat("GET {} HTTP/1.1", KStringView(sURL).Mid(sURL.find('/', 7))), { sHost });
		CHECK ( R.iStatus == 200 );
		CHECK ( R.sBody.contains("step=2&amp;next=/data") );
	}

	SECTION("run without window until quit")
	{
		std::thread Quitter([&]
		{
			kSleep(chrono::milliseconds(200));
			// the server still answers while running
			CHECK ( Request(iPort, "GET / HTTP/1.1", { sHost, sCookie }).iStatus == 200 );
			App.Quit();
		});

		CHECK ( App.Run() == 0 );
		Quitter.join();

		// the server is gone after Run()
		CHECK ( Request(iPort, "GET / HTTP/1.1", { sHost, sCookie }).iStatus == 0 );
	}
}

TEST_CASE("KWebApp network")
{
	KRESTRoutes Routes;

	Routes.AddRoute({ KHTTPMethod::GET, false, "", [](KRESTServer& HTTP)
	{
		HTTP.json.tx["page"] = "home";
	}});

	Routes.AddRoute({ KHTTPMethod::GET, false, "/native", [](KRESTServer& HTTP)
	{
		HTTP.json.tx["page"] = "native";
	}});

	// a page that hands its texts to the script, in the request's language
	KWebApp* pApp { nullptr };

	Routes.AddRoute({ KHTTPMethod::GET, false, "/strings", [&pApp](KRESTServer& HTTP)
	{
		auto T = pApp->Text(HTTP);
		html::Page Page("strings", T.GetTag());
		Page.Add<html::Heading>(1, T("app.title"));
		pApp->AddStrings(Page, HTTP, "app");
		Page.Generate();
		HTTP.Response.Headers.Set(KHTTPHeader::CONTENT_TYPE, KMIME::HTML_UTF8);
		HTTP.SetRawOutput(Page.Print());
	}});

	KStringCatalog Mine("en");
	Mine.AddLanguage("en", kjson::Parse(R"({ "app.title": "Files", "app.bye": "Bye </script> {name}" })"));
	Mine.AddLanguage("de", kjson::Parse(R"({ "app.title": "Dateien", "app.bye": "Tschüss </script> {name}" })"));

	// the servers alone, the network one on a loopback address with a fresh
	// ephemeral certificate that is not written to disk
	KWebApp::Options Options;
	Options.bWindow                     = false;
	Options.bNetwork                    = true;
	Options.Network.sBindAddress        = "127.0.0.1";
	Options.Network.bStoreEphemeralCert = false;
	Options.WindowOnlyPaths             = { "/native" };
	Options.Catalog                     = &Mine;
	Options.sLanguage                   = "en";
	Options.Authenticate                = [](KStringView sUser, KStringView sPassword)
	{
		return sUser == "alice" && sPassword == "secret";
	};

	KWebApp App(std::move(Options), Routes);
	REQUIRE ( App.HasError() == false );
	pApp = &App;

	auto iPort = App.GetNetworkPort();
	CHECK ( iPort        != 0 );
	CHECK ( App.GetPort() != 0 );
	CHECK ( App.GetPort() != iPort );

	auto sHost = kFormat("Host: 127.0.0.1:{}", iPort);

	// logs in and returns the session cookie for further requests
	auto LogIn = [&]() -> KString
	{
		auto R = TLSRequest(iPort, "POST /login HTTP/1.1", { sHost }, "user=alice&password=secret&next=/");
		CHECK ( R.iStatus == 302 );
		CHECK ( R.Header("location") == "/" );
		auto sSetCookie = R.Header("set-cookie");
		CHECK ( sSetCookie.starts_with("__Host-session=") );
		CHECK ( sSetCookie.contains("Secure")   );
		CHECK ( sSetCookie.contains("HttpOnly") );
		return kFormat("Cookie: {}", KStringView(sSetCookie).substr(0, sSetCookie.find(';')));
	};

	SECTION("health without login, but not on the loopback server")
	{
		auto R = TLSRequest(iPort, "GET /healthz HTTP/1.1", { sHost });
		CHECK ( R.iStatus == 200 );
		CHECK ( R.sBody   == "ok\n" );
	}

	SECTION("security headers on every response")
	{
		auto R = TLSRequest(iPort, "GET /healthz HTTP/1.1", { sHost });
		CHECK ( R.Header("strict-transport-security").starts_with("max-age=") );
		CHECK ( R.Header("x-content-type-options")   == "nosniff" );
		CHECK ( R.Header("x-frame-options")          == "DENY" );
		CHECK ( R.Header("referrer-policy")          == "same-origin" );
		CHECK ( R.Header("content-security-policy").contains("default-src 'self'") );
	}

	SECTION("login required")
	{
		auto R = TLSRequest(iPort, "GET /?dir=x HTTP/1.1", { sHost });
		CHECK ( R.iStatus == 302 );
		CHECK ( R.Header("location") == "/login?next=/?dir%3Dx" );

		CHECK ( TLSRequest(iPort, "POST / HTTP/1.1", { sHost }, "a=b").iStatus == 401 );
		CHECK ( TLSRequest(iPort, "GET / HTTP/1.1", { sHost, "Upgrade: websocket" }).iStatus == 401 );
	}

	SECTION("login page")
	{
		auto R = TLSRequest(iPort, "GET /login?next=/data HTTP/1.1", { sHost });
		CHECK ( R.iStatus == 200 );
		CHECK ( R.Header("content-type").starts_with("text/html") );
		CHECK ( R.sBody.contains("name=\"user\"")     );
		CHECK ( R.sBody.contains("type=\"password\"") );
		CHECK ( R.sBody.contains("value=\"/data\"")   );
		CHECK ( R.sBody.contains("Wrong user name") == false );

		R = TLSRequest(iPort, "GET /login?error=1 HTTP/1.1", { sHost });
		CHECK ( R.sBody.contains("Wrong user name") );
	}

	SECTION("the login page speaks the request's language")
	{
		// Accept-Language decides, the built-in German texts are there
		auto R = TLSRequest(iPort, "GET /login HTTP/1.1", { sHost, "Accept-Language: de-CH, de;q=0.9, en;q=0.5" });
		CHECK ( R.iStatus == 200 );
		CHECK ( R.sBody.contains("Benutzername")   == true  );
		CHECK ( R.sBody.contains("<html lang=\"de\"") == true );

		// a language without a catalog falls back to the default
		R = TLSRequest(iPort, "GET /login?error=1 HTTP/1.1", { sHost, "Accept-Language: nl" });
		CHECK ( R.sBody.contains("User name")  == true );
		CHECK ( R.sBody.contains("Wrong user name or password.") == true );

		// the cookie wins over Accept-Language
		R = TLSRequest(iPort, "GET /login HTTP/1.1", { sHost, "Accept-Language: en", "Cookie: lang=de" });
		CHECK ( R.sBody.contains("Passwort") == true );

		// a cookie with a language the catalog lacks is ignored
		R = TLSRequest(iPort, "GET /login HTTP/1.1", { sHost, "Accept-Language: de", "Cookie: lang=nl" });
		CHECK ( R.sBody.contains("Passwort") == true );

		// no header at all: the language of the menus
		R = TLSRequest(iPort, "GET /login HTTP/1.1", { sHost });
		CHECK ( R.sBody.contains("User name") == true );

		// Chinese by region: Taiwan gets the Traditional catalog, the mainland the Simplified one
		R = TLSRequest(iPort, "GET /login HTTP/1.1", { sHost, "Accept-Language: zh-TW, zh;q=0.9, en;q=0.8" });
		CHECK ( R.sBody.contains("使用者名稱")                   == true );
		CHECK ( R.sBody.contains("<html lang=\"zh-Hant\"")     == true );

		R = TLSRequest(iPort, "GET /login HTTP/1.1", { sHost, "Accept-Language: zh-CN" });
		CHECK ( R.sBody.contains("用户名")                       == true );
		CHECK ( R.sBody.contains("<html lang=\"zh-Hans\"")     == true );

		R = TLSRequest(iPort, "GET /login HTTP/1.1", { sHost, "Accept-Language: ja-JP" });
		CHECK ( R.sBody.contains("ユーザー名")                   == true );
		CHECK ( R.sBody.contains("<html lang=\"ja\"")          == true );
	}

	SECTION("choosing a language")
	{
		// open without login, sets the cookie and goes back
		auto R = TLSRequest(iPort, "POST /_kwa/lang HTTP/1.1", { sHost }, "lang=de&next=/login");
		CHECK ( R.iStatus == 302 );
		CHECK ( R.Header("location") == "/login" );
		CHECK ( R.Header("set-cookie").starts_with("lang=de;") );
		CHECK ( R.Header("set-cookie").contains("Secure")   );
		CHECK ( R.Header("set-cookie").contains("SameSite=Strict") );

		// an unknown language becomes the default, the redirect stays on our origin
		R = TLSRequest(iPort, "POST /_kwa/lang HTTP/1.1", { sHost }, "lang=xx&next=//evil.example/");
		CHECK ( R.iStatus == 302 );
		CHECK ( R.Header("location") == "/" );
		CHECK ( R.Header("set-cookie").starts_with("lang=en;") );

		// a regional tag becomes the catalog that serves it
		R = TLSRequest(iPort, "POST /_kwa/lang HTTP/1.1", { sHost }, "lang=zh-TW&next=/login");
		CHECK ( R.Header("set-cookie").starts_with("lang=zh-Hant;") );
	}

	SECTION("the page gets its texts for the script")
	{
		auto sCookie = LogIn();

		auto R = TLSRequest(iPort, "GET /strings HTTP/1.1", { sHost, sCookie, "Accept-Language: de" });
		CHECK ( R.iStatus == 200 );
		CHECK ( R.sBody.contains("<html lang=\"de\"")  == true );
		CHECK ( R.sBody.contains("<h1>")                == true ); // the page prints the heading over several lines
		CHECK ( R.sBody.contains("Dateien")             == true );
		CHECK ( R.sBody.contains("window.kText = {")    == true );
		CHECK ( R.sBody.contains("\"lang\":\"de\"")     == true );
		CHECK ( R.sBody.contains("\"title\":\"Dateien\"") == true );
		// the namespace prefix is stripped, and a message cannot end the script element
		CHECK ( R.sBody.contains("\"bye\":\"Tschüss <\\/script> {name}\"") == true );
		CHECK ( R.sBody.contains("</script> {name}") == false );

		R = TLSRequest(iPort, "GET /strings HTTP/1.1", { sHost, sCookie, "Accept-Language: en-GB" });
		CHECK ( R.sBody.contains("Files")   == true  );
		CHECK ( R.sBody.contains("Dateien") == false );
	}

	SECTION("wrong password")
	{
		auto R = TLSRequest(iPort, "POST /login HTTP/1.1", { sHost }, "user=alice&password=nope&next=/data");
		CHECK ( R.iStatus == 302 );
		CHECK ( R.Header("location") == "/login?error=1&next=/data" );
		CHECK ( R.Header("set-cookie").empty() );
	}

	SECTION("session")
	{
		auto sCookie = LogIn();

		auto R = TLSRequest(iPort, "GET / HTTP/1.1", { sHost, sCookie });
		CHECK ( R.iStatus == 200 );
		CHECK ( R.sBody.contains("home") );

		// the window-only path is refused, although logged in
		R = TLSRequest(iPort, "GET /native HTTP/1.1", { sHost, sCookie });
		CHECK ( R.iStatus == 403 );

		// the window's entry page is not on the network side
		R = TLSRequest(iPort, "GET /_kwa/enter?next=/ HTTP/1.1", { sHost, sCookie });
		CHECK ( R.iStatus == 404 );

		// logout ends the session
		R = TLSRequest(iPort, "POST /logout HTTP/1.1", { sHost, sCookie });
		CHECK ( R.iStatus == 302 );
		CHECK ( R.Header("location") == "/login" );
		CHECK ( R.Header("set-cookie").starts_with("__Host-session=") );

		R = TLSRequest(iPort, "GET / HTTP/1.1", { sHost, sCookie });
		CHECK ( R.iStatus == 302 );
	}

	SECTION("login attempts are limited per address")
	{
		uint16_t iLast { 0 };

		for (int i = 0; i < 12 && iLast != 429; ++i)
		{
			iLast = TLSRequest(iPort, "POST /login HTTP/1.1", { sHost }, "user=alice&password=nope").iStatus;
		}

		CHECK ( iLast == 429 );
	}

	SECTION("the window side is untouched")
	{
		auto sToken = KString(App.GetToken());
		CHECK ( Request(App.GetPort(), "GET /native HTTP/1.1", { kFormat("Host: 127.0.0.1:{}", App.GetPort()), kFormat("Cookie: kwa={}", sToken) }).iStatus == 200 );
		CHECK ( Request(App.GetPort(), "GET /healthz HTTP/1.1", { kFormat("Host: 127.0.0.1:{}", App.GetPort()), kFormat("Cookie: kwa={}", sToken) }).iStatus == 404 );
	}
}

TEST_CASE("KWebApp live")
{
	KRESTRoutes Routes;

	Routes.AddRoute({ KHTTPMethod::GET, false, "", [](KRESTServer& HTTP)
	{
		HTTP.json.tx["page"] = "home";
	}});

	KWebApp::Options Options;
	Options.bWindow                     = false;
	Options.bNetwork                    = true;
	Options.Network.sBindAddress        = "127.0.0.1";
	Options.Network.bStoreEphemeralCert = false;
	Options.Authenticate                = [](KStringView sUser, KStringView sPassword)
	{
		return sUser == "alice" && sPassword == "secret";
	};

	KWebApp App(std::move(Options), Routes);
	REQUIRE ( App.HasError() == false );

	auto iPort    = App.GetPort();
	auto iNetPort = App.GetNetworkPort();
	auto sToken   = KString(App.GetToken());
	auto sHost    = kFormat("Host: 127.0.0.1:{}", iNetPort);

	// what arrives on the application side
	std::mutex                    Mutex;
	std::vector<KWebApp::Client>  Connected;
	std::vector<KJSON>            Messages;
	std::vector<KWebApp::Client>  Senders;

	App.OnConnect([&](const KWebApp::Client& Client)
	{
		std::lock_guard<std::mutex> Lock(Mutex);
		Connected.push_back(Client);
	});

	App.OnMessage([&](const KWebApp::Client& Client, const KJSON& jMessage)
	{
		std::lock_guard<std::mutex> Lock(Mutex);
		Senders.push_back(Client);
		Messages.push_back(jMessage);
	});

	auto WaitFor = [&](std::function<bool()> Check)
	{
		for (int i = 0; i < 100; ++i)
		{
			{
				std::lock_guard<std::mutex> Lock(Mutex);
				if (Check()) return true;
			}
			kSleep(chrono::milliseconds(20));
		}
		std::lock_guard<std::mutex> Lock(Mutex);
		return Check();
	};

	SECTION("the helper script is served on both sides")
	{
		auto R = Request(iPort, "GET /_kwa/live.js HTTP/1.1", { kFormat("Host: 127.0.0.1:{}", iPort), kFormat("Cookie: kwa={}", sToken) });
		CHECK ( R.iStatus == 200 );
		CHECK ( R.Header("content-type").starts_with("text/javascript") );
		CHECK ( R.sBody.contains("window.kLive") );

		// on the network only with a login
		CHECK ( TLSRequest(iNetPort, "GET /_kwa/live.js HTTP/1.1", { sHost }).iStatus == 302 );
	}

	SECTION("window and browser on the same live channel")
	{
		// the window: token cookie and origin, as the webview sends them
		KWebSocketClient Window(KURL(kFormat("ws://127.0.0.1:{}/_kwa/live", iPort)), KHTTPStreamOptions(KStreamOptions::None, chrono::seconds(3)));
		// the cookie goes as a plain header - the client's own cookie jar would replace it
		Window.AcceptCookies(false);
		Window.AddHeader(KHTTPHeader::COOKIE, kFormat("kwa={}", sToken));
		Window.AddHeader(KHTTPHeader::ORIGIN, kFormat("http://127.0.0.1:{}", iPort));
		REQUIRE ( Window.Connect() );

		// a browser on the network: logs in first
		auto R = TLSRequest(iNetPort, "POST /login HTTP/1.1", { sHost }, "user=alice&password=secret");
		REQUIRE ( R.iStatus == 302 );
		auto sSession = R.Header("set-cookie");
		sSession.erase(sSession.find(';'));

		KWebSocketClient Browser(KURL(kFormat("wss://127.0.0.1:{}/_kwa/live", iNetPort)), KHTTPStreamOptions(KStreamOptions::None, chrono::seconds(3)));
		Browser.AcceptCookies(false);
		Browser.AddHeader(KHTTPHeader::COOKIE, sSession);
		REQUIRE ( Browser.Connect() );

		REQUIRE ( WaitFor([&] { return Connected.size() == 2; }) );
		CHECK ( App.GetClientCount() == 2 );

		// who is who
		KWebApp::Client WindowClient, BrowserClient;
		{
			std::lock_guard<std::mutex> Lock(Mutex);
			for (const auto& Client : Connected)
			{
				if (Client.bFromWindow) WindowClient = Client; else BrowserClient = Client;
			}
		}
		CHECK ( WindowClient.bFromWindow  == true    );
		CHECK ( WindowClient.sUser        == ""      );
		CHECK ( BrowserClient.bFromWindow == false   );
		CHECK ( BrowserClient.sUser       == "alice" );
		CHECK ( WindowClient.iID          != BrowserClient.iID );

		// a broadcast reaches both
		CHECK ( App.Broadcast(KJSON { { "t", "news" }, { "n", 1 } }) == 2 );

		KString sFrame;
		Window.Read(sFrame);
		CHECK ( sFrame.contains("\"news\"") );
		Browser.Read(sFrame);
		CHECK ( sFrame.contains("\"news\"") );

		// a message to one
		CHECK ( App.Send(BrowserClient, KJSON { { "t", "private" } }) == true );
		Browser.Read(sFrame);
		CHECK ( sFrame.contains("\"private\"") );

		// the way back: both sides can talk to the application
		CHECK ( Window.Write(R"({"t":"hello","from":"window"})") );
		CHECK ( Browser.Write(R"({"t":"hello","from":"browser"})") );
		REQUIRE ( WaitFor([&] { return Messages.size() == 2; }) );

		{
			std::lock_guard<std::mutex> Lock(Mutex);
			for (std::size_t i = 0; i < 2; ++i)
			{
				CHECK ( Messages[i]["t"].String() == "hello" );
				bool bWindow = Messages[i]["from"].String() == "window";
				CHECK ( Senders[i].bFromWindow == bWindow );
				CHECK ( Senders[i].sUser == (bWindow ? "" : "alice") );
			}
		}

		// not JSON: dropped, the connection stays
		CHECK ( Window.Write("not json") );
		CHECK ( App.Broadcast(KJSON { { "t", "still" } }) == 2 );
		Window.Read(sFrame);
		CHECK ( sFrame.contains("\"still\"") );

		// gone clients are forgotten
		KWebApp::Client Unknown;
		Unknown.iID = 9999;
		CHECK ( App.Send(Unknown, KJSON { { "t", "x" } }) == false );
	}

	SECTION("no live connection without a login")
	{
		KWebSocketClient Stranger(KURL(kFormat("wss://127.0.0.1:{}/_kwa/live", iNetPort)), KHTTPStreamOptions(KStreamOptions::None, chrono::seconds(3)));
		CHECK ( Stranger.Connect() == false );
		CHECK ( App.GetClientCount() == 0 );
	}
}
