/*
 //
 // DEKAF(tm): Lighter, Faster, Smarter (tm)
 //
 // Copyright (c) 2026, Ridgeware, Inc.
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


#include <dekaf2/web/app/kwebapp.h>
#include <dekaf2/web/app/bits/kwebapp_platform.h>
#include <dekaf2/rest/framework/krestserver.h>
#include <dekaf2/rest/framework/krestsession.h>
#include <dekaf2/crypto/auth/bits/ksessionmemorystore.h>
#include <dekaf2/http/server/khttperror.h>
#include <dekaf2/http/protocol/khttp_header.h>
#include <dekaf2/crypto/encoding/kbase64.h>
#include <dekaf2/crypto/encoding/khex.h>
#include <dekaf2/crypto/hash/kmessagedigest.h>
#include <dekaf2/crypto/random/krandom.h>
#include <dekaf2/web/objects/kwebobjects.h>
#include <dekaf2/web/url/kmime.h>
#include <dekaf2/web/url/kurl.h>
#include <dekaf2/web/url/kurlencode.h>
#include <dekaf2/core/format/kformat.h>
#include <dekaf2/core/init/dekaf2.h>
#include <dekaf2/core/logging/klog.h>
#include <dekaf2/system/os/ksecretstore.h>
#include <dekaf2/system/os/ksignals.h>

#if DEKAF2_HAS_WEBVIEW

// GCC 14 reports an out-of-bounds memcpy inside std::string's operator+ when it
// inlines webview's create_bind_script() at -O2, as -Warray-bounds or as
// -Wstringop-overflow depending on the inlining - a false positive in the
// vendored header, silenced for the include only
#if defined(__GNUC__) && !defined(__clang__)
	#pragma GCC diagnostic push
	#pragma GCC diagnostic ignored "-Warray-bounds"
	#pragma GCC diagnostic ignored "-Wstringop-overflow"
#endif
#include <webview.h>
#if defined(__GNUC__) && !defined(__clang__)
	#pragma GCC diagnostic pop
#endif

#else // DEKAF2_HAS_WEBVIEW

#include <functional>
#include <string>

// No webview in this build: a stand-in with the methods KWebApp calls, so that
// the code below needs no further switches. It is never constructed, as the
// constructor of KWebApp refuses a window here.
#define WEBVIEW_HINT_NONE 0

namespace webview {

/// a window or controller handle that is not there
struct nohandle
{
	bool  ok()    const { return false;   }
	void* value() const { return nullptr; }
};

class webview
{
public:
	webview(bool, void*) {}
	void     set_title         (const std::string&)   {}
	void     set_size          (int, int, int)        {}
	void     init              (const std::string&)   {}
	void     eval              (const std::string&)   {}
	void     navigate          (const std::string&)   {}
	void     bind              (const std::string&, std::function<void(const std::string&, const std::string&, void*)>, void*) {}
	void     resolve           (const std::string&, int, const std::string&) {}
	void     dispatch          (std::function<void()>) {}
	nohandle window            ()                     { return {}; }
	nohandle browser_controller()                     { return {}; }
	void     run               ()                     {}
	void     terminate         ()                     {}
};

} // namespace webview

#endif // DEKAF2_HAS_WEBVIEW

#include <kwebapp_strings.h> // generated by dekaf2_embed_strings from source/web/app/strings
#include <csignal>
#include <future>

// on Linux webview.h pulls in X11, whose macros shadow common names - e.g.
// Bool, which turns KJSON::Bool() into a syntax error
#ifdef Bool
	#undef Bool
#endif
#ifdef True
	#undef True
#endif
#ifdef False
	#undef False
#endif
#ifdef None
	#undef None
#endif
#ifdef Status
	#undef Status
#endif
#ifdef Success
	#undef Success
#endif
#ifdef Always
	#undef Always
#endif

DEKAF2_NAMESPACE_BEGIN

namespace {

constexpr KStringView sCookieName = "kwa";
constexpr KStringView sEnterPath  = "/_kwa/enter";
constexpr KStringView sLoginPath  = "/login";
constexpr KStringView sLogoutPath = "/logout";
constexpr KStringView sHealthPath = "/healthz";
constexpr KStringView sLivePath   = "/_kwa/live";
constexpr KStringView sLiveScript = "/_kwa/live.js";
constexpr KStringView sBindPrefix = "__kwa_";
constexpr KStringView sLockFile   = "instance.lock";
constexpr KStringView sAboutBlank = "about:blank";
constexpr KStringView sLangCookie = "lang";
constexpr KStringView sSettingsFile = "kwa_settings.json";

// the builtins that keep secrets - published only where the navigation rules hold
constexpr KStringView SecretBindings[] = { "saveSecret", "loadSecret", "deleteSecret" };

// the page side of the live connection: opens the websocket, reconnects, queues
// what is sent before the connection is up, hands parsed JSON to one listener
constexpr KStringView sLiveClient = R"js(
// kLive: the page's live connection to the application - the same in the window and in a browser
window.kLive = (() => {
	const url = (location.protocol === 'https:' ? 'wss://' : 'ws://') + location.host + '/_kwa/live';
	let ws = null, listener = null, opened = null, queue = [];
	const connect = () => {
		ws = new WebSocket(url);
		ws.onopen    = () => { for (const m of queue) ws.send(m); queue = []; if (opened) opened(); };
		ws.onmessage = (ev) => { if (listener) listener(JSON.parse(ev.data)); };
		ws.onclose   = () => { ws = null; setTimeout(connect, 2000); };
	};
	connect();
	return {
		send:   (obj) => { const m = JSON.stringify(obj); if (ws && ws.readyState === 1) ws.send(m); else queue.push(m); },
		on:     (fn)  => { listener = fn; },
		onopen: (fn)  => { opened = fn; if (ws && ws.readyState === 1) fn(); }
	};
})();
)js";

#if DEKAF2_IS_MACOS
constexpr KStringView sPlatform   = "macos";
#elif DEKAF2_IS_WINDOWS
constexpr KStringView sPlatform   = "windows";
#else
constexpr KStringView sPlatform   = "linux";
#endif

// the login page's look: the same tokens as a page would use, both themes
constexpr KStringView sLoginStyle = R"css(
:root { color-scheme: light dark;
	--bg: #ffffff; --fg: #1d1d1f; --muted: #6e6e73; --panel: #f5f5f7; --border: #d2d2d7; --accent: #0a66c2; --error: #c0392b; }
@media (prefers-color-scheme: dark) { :root {
	--bg: #1c1c1e; --fg: #f5f5f7; --muted: #98989d; --panel: #2c2c2e; --border: #3a3a3c; --accent: #4c9aff; --error: #ff6b6b; } }
body { margin: 0; min-height: 100vh; display: flex; align-items: center; justify-content: center; background: var(--bg); color: var(--fg);
	font: 15px/1.4 -apple-system, "Segoe UI", Helvetica, sans-serif; }
form { width: 20em; padding: 2em; border: 1px solid var(--border); border-radius: 10px; background: var(--panel); display: flex; flex-direction: column; gap: .8em; }
h1 { font-size: 1.2em; margin: 0 0 .5em; }
label { display: flex; flex-direction: column; gap: .3em; color: var(--muted); font-size: .9em; }
input { font: inherit; padding: .5em; border: 1px solid var(--border); border-radius: 6px; background: var(--bg); color: var(--fg); }
button { font: inherit; padding: .6em; border: 0; border-radius: 6px; background: var(--accent); color: #fff; cursor: pointer; margin-top: .5em; }
.error { color: var(--error); margin: 0; }
)css";

//-----------------------------------------------------------------------------
std::string Std(KStringView sView)
//-----------------------------------------------------------------------------
{
	return std::string(sView.data(), sView.size());
}

} // end of anonymous namespace

//-----------------------------------------------------------------------------
KStringViewZ kGetWebViewVersion()
//-----------------------------------------------------------------------------
{
#if DEKAF2_HAS_WEBVIEW
	return WEBVIEW_VERSION_NUMBER;
#else
	return "";
#endif

} // kGetWebViewVersion

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// the window - webview::webview itself, but named in our header so that the
/// webview header stays private to this file
class KWebApp::WebView : public webview::webview
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{
public:
	using webview::webview::webview;
};

//-----------------------------------------------------------------------------
KWebApp::KWebApp(Options Options, KRESTRoutes& Routes)
//-----------------------------------------------------------------------------
: m_Options(std::move(Options))
, m_Routes(Routes)
, m_Catalog(m_Options.Catalog ? KStringView(m_Options.Catalog->GetDefaultLanguage()) : KStringView("en"))
, m_sConfigDir(ConfigDir(m_Options))
, m_Settings(kFormat("{}/{}", m_sConfigDir, sSettingsFile))
, m_sToken(kHex(kGetRandom(32)))
{
	// our texts first, the application's over them
	kwebapp_strings::AddEmbeddedStrings(m_Catalog);

	if (m_Options.Catalog)
	{
		m_Catalog.Merge(*m_Options.Catalog);
	}

	// our routes, in the table both servers serve - the handlers know which side
	// they answer for
	m_Routes.AddRoute(sHealthPath ).Get ([this](KRESTServer& HTTP) { Health     (HTTP); });
	m_Routes.AddRoute(sLoginPath  ).Get ([this](KRESTServer& HTTP) { LoginPage  (HTTP); });
	m_Routes.AddRoute(sLoginPath  ).Post([this](KRESTServer& HTTP) { Login      (HTTP); }).Parse(KRESTRoute::WWWFORM);
	m_Routes.AddRoute(sLogoutPath ).Post([this](KRESTServer& HTTP) { Logout     (HTTP); });
	m_Routes.AddRoute(LanguagePath).Post([this](KRESTServer& HTTP) { SetLanguage(HTTP); }).Parse(KRESTRoute::WWWFORM);
	m_Routes.AddRoute(sLiveScript ).Get ([this](KRESTServer& HTTP) { LiveScript (HTTP); });
	m_Routes.AddRoute(sEnterPath  ).Get ([this](KRESTServer& HTTP) { EnterPage  (HTTP); });
	m_Routes.AddRoute(sLivePath   ).Get ([this](KRESTServer& HTTP) { Live       (HTTP); }).Parse(KRESTRoute::NOREAD).Options(KRESTRoute::Options::WEBSOCKET);

	// KWebApp kept its settings in these two files until 2026-09, they are not
	// read any more. Remove these two lines in 12/2026.
	kRemoveFile(kFormat("{}/settings.json", m_sConfigDir));
	kRemoveFile(kFormat("{}/window.json",   m_sConfigDir));

	// KConfig loaded the settings already, and reported a file it cannot read
	if (!m_Settings.Get().is_object())
	{
		if (m_Settings.Loaded())
		{
			kDebug(1, "{} holds no JSON object, ignored", m_Settings.Path());
		}
		m_Settings.Get() = KJSON::object();
	}

	// the language of menus and notifications: the option, the user's setting
	// from the last run, else the system's languages - always one the catalog has
	KString sWanted = m_Options.sLanguage;

	if (sWanted.empty())
	{
		sWanted = m_Settings("language").String();
	}

	if (sWanted.empty())
	{
		for (const auto& sTag : kwebapp::PreferredLanguages())
		{
			if (!sWanted.empty())
			{
				sWanted += ',';
			}

			sWanted += sTag;
		}
	}

	m_sLanguage = m_Catalog.Negotiate(sWanted);
	kDebug(2, "language of the menus and notifications: {}", m_sLanguage);

	if (m_Options.bWindow && !HasWindow())
	{
		SetError("dekaf2 was built without the system webview: no window, set Options.bWindow to false");
		return;
	}

	if (m_Options.bWindow && m_Options.bSingleInstance && !LockInstance())
	{
		// the other instance's window is in front now, we are done
		m_bOtherInstance = true;
		SetError(kFormat("{} is already running", m_Options.sAppName.empty() ? Dekaf::getInstance().GetProgName() : KStringViewZ(m_Options.sAppName)));
		return;
	}

	AddBuiltins();

	// a shutdown signal ends Run(), which stops the servers in order - so the
	// servers themselves stay out of the signal handling
	m_Options.Loopback.RegisterSignalsForShutdown.clear();
	m_Options.Network.RegisterSignalsForShutdown.clear();
	CatchShutdownSignals();

	if (!StartLoopback())
	{
		return;
	}

	if (m_Options.bNetwork && !StartNetwork())
	{
		return;
	}

} // ctor

//-----------------------------------------------------------------------------
KWebApp::~KWebApp()
//-----------------------------------------------------------------------------
{
	Quit();

	// stop the servers while every member is still alive: their websocket
	// reactor threads call the live connection handlers, which use m_Clients
	// and m_ClientMutex - both would be destroyed before the servers otherwise,
	// as the servers are declared first. Run() does the same before returning
	m_REST.reset();
	m_Network.reset();

	// the signal handlers capture this
	if (auto* Signals = Dekaf::getInstance().Signals())
	{
		for (auto& Handler : m_PreviousSignalHandlers)
		{
			if (Handler.second)
			{
				Signals->SetSignalHandler(Handler.first, Handler.second);
			}
			else
			{
				Signals->SetDefaultHandler(Handler.first);
			}
		}
	}

} // dtor

//-----------------------------------------------------------------------------
void KWebApp::CatchShutdownSignals()
//-----------------------------------------------------------------------------
{
	auto* Signals = Dekaf::getInstance().Signals();

	if (!Signals)
	{
		kDebug(1, "no signal handler thread, a shutdown signal will not end Run() - start with KInit(true)");
		return;
	}

	for (auto iSignal : { SIGINT, SIGTERM })
	{
		// chain a handler the application had installed before
		auto Previous = Signals->GetSignalHandler(iSignal);
		m_PreviousSignalHandlers.emplace_back(iSignal, Previous);

		Signals->SetSignalHandler(iSignal, [this, Previous](int iSignal)
		{
			kDebug(1, "received {}, ending Run()", kTranslateSignal(iSignal));

			if (auto* Signals = Dekaf::getInstance().Signals())
			{
				// the next one terminates the process the default way
				Signals->SetDefaultHandler(iSignal);
			}

			Quit();

			if (Previous)
			{
				Previous(iSignal);
			}
		});
	}

} // CatchShutdownSignals

//-----------------------------------------------------------------------------
bool KWebApp::StartLoopback()
//-----------------------------------------------------------------------------
{
	// the address is not negotiable, and the window cannot accept a self-signed
	// certificate, so it stays plain HTTP. Port 0 lets the OS pick one
	auto& Loopback = m_Options.Loopback;

	if (!Loopback.sCert.empty() || !Loopback.sKey.empty())
	{
		kDebug(1, "dropping TLS certificate and key, the loopback server is plain HTTP");
		Loopback.sCert.clear();
		Loopback.sKey.clear();
	}

	Loopback.Type                 = KREST::HTTP;
	Loopback.sBindAddress         = "127.0.0.1";
	Loopback.bBlocking            = false;
	Loopback.bCreateEphemeralCert = false;
	Loopback.bAllowCompression    = false;   // nothing to save over loopback

	// our guard runs before every route, an existing callback afterwards
	m_UserPreRoute = std::move(Loopback.PreRouteCallback);

	Loopback.PreRouteCallback = [this](KRESTServer& HTTP)
	{
		Guard(HTTP);

		if (m_UserPreRoute)
		{
			m_UserPreRoute(HTTP);
		}
	};

	m_REST = std::make_unique<KREST>();

	if (!m_REST->Execute(Loopback, m_Routes))
	{
		SetError(*m_REST);
		m_REST.reset();
		return false;
	}

	m_iPort = m_REST->GetPort();

	kDebug(2, "loopback server listening on 127.0.0.1:{}", m_iPort);

	return true;

} // StartLoopback

//-----------------------------------------------------------------------------
bool KWebApp::StartNetwork()
//-----------------------------------------------------------------------------
{
	auto& Network = m_Options.Network;

	Network.Type      = KREST::HTTP;
	Network.bBlocking = false;

	if (Network.sCert.empty() && Network.sKey.empty())
	{
		// KREST creates the certificate and keeps it under tls/ in kGetConfigPath()
		Network.bCreateEphemeralCert = true;
		kDebug(1, "the network server uses a self-signed certificate - browsers will warn, use a real one for production");
	}

	// the network is not the window: limit what a client may send and open
	if (Network.iMaxRequestBodySize == KRESTServer::Options{}.iMaxRequestBodySize)
	{
		Network.iMaxRequestBodySize = 16 * 1024 * 1024;
	}

	if (!Network.ConnectionLimiter)
	{
		Network.SetConnectionLimit(20);
	}

	// sessions: in memory unless the application brought a store
	if (!m_Options.SessionStore)
	{
		m_Options.SessionStore = std::make_unique<KSessionMemoryStore>();
	}

	auto Config      = m_Options.Session;
	Config.bSecure   = true;
	Config.bHttpOnly = true;

	m_Session = std::make_unique<KSession>(std::move(m_Options.SessionStore), std::move(Config));

	if (m_Options.Authenticate)
	{
		m_Session->SetAuthenticator(m_Options.Authenticate);
	}
	else
	{
		kDebug(1, "no authenticator set, nobody can log in on the network server");
	}

	m_UserNetworkPreRoute = std::move(Network.PreRouteCallback);

	Network.PreRouteCallback = [this](KRESTServer& HTTP)
	{
		NetworkGuard(HTTP);

		if (m_UserNetworkPreRoute)
		{
			m_UserNetworkPreRoute(HTTP);
		}
	};

	m_Network = std::make_unique<KREST>();

	if (!m_Network->Execute(Network, m_Routes))
	{
		SetError(*m_Network);
		m_Network.reset();
		return false;
	}

	m_iNetworkPort = m_Network->GetPort();

	kDebug(1, "network server listening on {}:{}", Network.sBindAddress.empty() ? "*" : Network.sBindAddress, m_iNetworkPort);

	return true;

} // StartNetwork

//-----------------------------------------------------------------------------
bool KWebApp::IsFromWindow(const KRESTServer& HTTP) const
//-----------------------------------------------------------------------------
{
	// each server runs with its own options object
	return &HTTP.GetOptions() == static_cast<const KRESTServer::Options*>(&m_Options.Loopback);

} // IsFromWindow

//-----------------------------------------------------------------------------
bool KWebApp::IsIdentifier(KStringView sName)
//-----------------------------------------------------------------------------
{
	if (sName.empty() || KASCII::kIsDigit(sName.front()))
	{
		return false;
	}

	for (auto ch : sName)
	{
		if (!KASCII::kIsAlNum(ch) && ch != '_')
		{
			return false;
		}
	}

	return true;

} // IsIdentifier

//-----------------------------------------------------------------------------
bool KWebApp::IsWebURL(KStringView sURL)
//-----------------------------------------------------------------------------
{
	auto sLower = sURL.Left(8).ToLowerASCII();
	return sLower.starts_with("http://") || sLower.starts_with("https://");

} // IsWebURL

//-----------------------------------------------------------------------------
KString KWebApp::Origin(KStringView sURL)
//-----------------------------------------------------------------------------
{
	// scheme, host and port - the port only when it is not the scheme's default
	KURL URL(sURL);

	if (URL.Protocol.empty() || URL.Domain.empty())
	{
		return {};
	}

	KString sOrigin(URL.Protocol.get());
	sOrigin += URL.Domain.get().ToLowerASCII();

	auto iPort = URL.Port.get();

	if (iPort != 0 && iPort != URL.Protocol.DefaultPort())
	{
		kFormatAppend(sOrigin, ":{}", iPort);
	}

	return sOrigin;

} // Origin

//-----------------------------------------------------------------------------
bool KWebApp::IsAllowedURL(KStringView sURL) const
//-----------------------------------------------------------------------------
{
	if (sURL == sAboutBlank)
	{
		return true;
	}

	auto sOrigin = Origin(sURL);

	if (sOrigin.empty())
	{
		return false;
	}

	if (sOrigin == kFormat("http://127.0.0.1:{}", m_iPort))
	{
		return true;
	}

	// the list may grow at run time, see AddAllowedOrigin()
	std::lock_guard<std::mutex> Lock(m_OriginMutex);

	for (const auto& sAllowed : m_Options.AllowedOrigins)
	{
		if (sAllowed == "*")
		{
			if (IsWebURL(sURL))
			{
				return true;
			}
		}
		else if (Origin(sAllowed) == sOrigin)
		{
			return true;
		}
	}

	return false;

} // IsAllowedURL

//-----------------------------------------------------------------------------
bool KWebApp::AddAllowedOrigin(KStringView sOrigin)
//-----------------------------------------------------------------------------
{
	auto sCanonical = Origin(sOrigin);

	if (sCanonical.empty() || !IsWebURL(sCanonical))
	{
		kDebug(1, "not an http(s) origin: '{}'", sOrigin);
		return false;
	}

	std::lock_guard<std::mutex> Lock(m_OriginMutex);

	for (const auto& sAllowed : m_Options.AllowedOrigins)
	{
		if (sAllowed == "*" || Origin(sAllowed) == sCanonical)
		{
			return true;
		}
	}

	m_Options.AllowedOrigins.push_back(std::move(sCanonical));
	return true;

} // AddAllowedOrigin

//-----------------------------------------------------------------------------
KString KWebApp::AppName() const
//-----------------------------------------------------------------------------
{
	return m_Options.sAppName.empty() ? KString(Dekaf::getInstance().GetProgName()) : m_Options.sAppName;

} // AppName

//-----------------------------------------------------------------------------
KString KWebApp::SafePath(KStringView sPath)
//-----------------------------------------------------------------------------
{
	// a path on our own origin, nothing else
	if (sPath.starts_with('/') && !sPath.starts_with("//"))
	{
		return sPath;
	}

	return "/";

} // SafePath

//-----------------------------------------------------------------------------
void KWebApp::Redirect(KRESTServer& HTTP, KStringView sLocation)
//-----------------------------------------------------------------------------
{
	HTTP.Response.Headers.Set(KHTTPHeader::LOCATION, sLocation);
	throw KHTTPError { KHTTPError::H302_MOVED_TEMPORARILY, "" };

} // Redirect

//-----------------------------------------------------------------------------
KString KWebApp::ShimScript(KStringView sName)
//-----------------------------------------------------------------------------
{
	// one JSON argument, undefined becomes null so that the handler always gets a value
	KString sScript;
	sScript += "window.kNative = window.kNative || {};\n";
	sScript += "window.kNative.";
	sScript += sName;
	sScript += " = (arg) => window.";
	sScript += sBindPrefix;
	sScript += sName;
	sScript += "(arg === undefined ? null : arg);\n";
	return sScript;

} // ShimScript

//-----------------------------------------------------------------------------
KString KWebApp::InitScript() const
//-----------------------------------------------------------------------------
{
	// runs before every document: the synchronous part of window.kNative
	KString sScript;
	sScript += "window.kNative = window.kNative || {};\n";
	sScript += "window.kNative.platform = () => \"";
	sScript += sPlatform;
	sScript += "\";\n";
	sScript += "window.kNative.version = () => ";
	sScript += KJSON(m_Options.sVersion).dump();
	sScript += ";\n";
	// the application's own, after the basics it may build on
	sScript += m_Options.sInitScript;
	sScript += '\n';
	return sScript;

} // InitScript

//-----------------------------------------------------------------------------
void KWebApp::AddBinding(WebView& View, KStringView sName, const Handler& Handler)
//-----------------------------------------------------------------------------
{
	auto Callback = [this, Handler](const std::string& sID, const std::string& sArgs, void*)
	{
		// runs on the UI thread. The arguments arrive as a JSON array, we pass
		// the first one on and give the JSON result back, or a rejection
		KJSON jResult;
		int   iStatus { 0 };

		DEKAF2_TRY
		{
			auto jArgs = kjson::Parse(sArgs);
			jResult = Handler(jArgs.is_array() && !jArgs.empty() ? jArgs[0] : KJSON{});
		}
		DEKAF2_CATCH(const std::exception& ex)
		{
			kDebug(1, "bound handler threw: {}", ex.what());
			jResult = KJSON::object();
			jResult["error"] = ex.what();
			iStatus = 1;
		}

		std::lock_guard<std::mutex> Lock(m_Mutex);

		if (m_WebView && !m_bQuit)
		{
			m_WebView->resolve(sID, iStatus, jResult.dump().ToStdString());
		}
	};

	KString sBound(sBindPrefix);
	sBound += sName;

	View.bind(sBound.ToStdString(), std::move(Callback), nullptr);
	// the shim for documents to come, and for the one currently shown
	View.init(ShimScript(sName).ToStdString());
	View.eval(ShimScript(sName).ToStdString());

} // AddBinding

//-----------------------------------------------------------------------------
bool KWebApp::Bind(KStringView sName, Handler Handler)
//-----------------------------------------------------------------------------
{
	if (!IsIdentifier(sName))
	{
		kDebug(1, "not a JavaScript identifier: '{}'", sName);
		return false;
	}

	std::lock_guard<std::mutex> Lock(m_Mutex);

	auto Inserted = m_Bindings.emplace(sName, std::move(Handler));

	if (!Inserted.second)
	{
		kDebug(1, "already bound: '{}'", sName);
		return false;
	}

	if (m_WebView && !m_bQuit)
	{
		// the window exists: register on the UI thread
		auto* pView = m_WebView.get();
		auto& Entry = *Inserted.first;

		m_WebView->dispatch([this, pView, &Entry]
		{
			if (!m_bQuit)
			{
				AddBinding(*pView, Entry.first, Entry.second);
			}
		});
	}

	return true;

} // Bind

//-----------------------------------------------------------------------------
void KWebApp::Eval(KStringView sJavaScript)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	if (!m_WebView || m_bQuit)
	{
		kDebug(2, "no window, ignoring script");
		return;
	}

	auto* pView = m_WebView.get();

	m_WebView->dispatch([this, pView, sScript = Std(sJavaScript)]
	{
		if (!m_bQuit)
		{
			pView->eval(sScript);
		}
	});

} // Eval

//-----------------------------------------------------------------------------
void KWebApp::Navigate(KStringView sPath)
//-----------------------------------------------------------------------------
{
	if (IsWebURL(sPath) && !IsAllowedURL(sPath))
	{
		// the window would refuse it anyway, and open the browser instead
		kDebug(1, "not in Options.AllowedOrigins, refusing to navigate to {}", sPath);
		return;
	}

	std::lock_guard<std::mutex> Lock(m_Mutex);

	if (!m_WebView)
	{
		// before Run(): this is the start page
		m_sStartPath = sPath;
		return;
	}

	if (m_bQuit)
	{
		return;
	}

	auto* pView = m_WebView.get();

	// a site of its own, or a loopback path - the latter through the entry, as
	// the token cookie is not there yet when the window comes from a site
	m_WebView->dispatch([this, pView, sURL = Std(IsWebURL(sPath) ? KString(sPath) : GetEnterURL(sPath))]
	{
		if (!m_bQuit)
		{
			pView->navigate(sURL);
		}
	});

} // Navigate

//-----------------------------------------------------------------------------
void KWebApp::SetTitle(KStringView sTitle)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	if (!m_WebView)
	{
		m_Options.sTitle = sTitle;
		return;
	}

	if (m_bQuit)
	{
		return;
	}

	auto* pView = m_WebView.get();

	m_WebView->dispatch([this, pView, sTitle = Std(sTitle)]
	{
		if (!m_bQuit)
		{
			pView->set_title(sTitle);
		}
	});

} // SetTitle

//-----------------------------------------------------------------------------
KString KWebApp::GetEnterURL(KStringView sPath) const
//-----------------------------------------------------------------------------
{
	KString sURL = kFormat("http://127.0.0.1:{}{}?token={}&next=", m_iPort, sEnterPath, m_sToken);
	kUrlEncode(sPath, sURL, URIPart::Query);
	return sURL;

} // GetEnterURL

//-----------------------------------------------------------------------------
bool KWebApp::LockInstance()
//-----------------------------------------------------------------------------
{
	// the lock file carries the holder's process id, so that a second start can
	// bring the first one's window to the front
	auto sLock = kFormat("{}/{}", m_sConfigDir, sLockFile);

	if (!kFileExists(sLock))
	{
		kWriteFile(sLock, "");
	}

	m_InstanceLock = std::make_unique<KFileLock>(sLock, KFileLock::Exclusive, /*bWait*/false);

	if (*m_InstanceLock)
	{
		kWriteFile(sLock, kFormat("{}\n", kGetPid()));
		return true;
	}

	m_InstanceLock.reset();

	KString sPID;
	{
		KInFile File(sLock);
		File.ReadLine(sPID);
	}

	auto iPID = sPID.Trim().Int64();
	kDebug(1, "another instance runs as process {}", iPID);

	if (iPID > 0 && !kwebapp::ActivateProcess(iPID))
	{
		kDebug(1, "cannot bring process {} to the front", iPID);
	}

	return false;

} // LockInstance

//-----------------------------------------------------------------------------
void KWebApp::AddBuiltins()
//-----------------------------------------------------------------------------
{
	// what every page may ask the desktop for - the names are taken, Bind() refuses them
	m_Bindings.emplace("openExternal", [this](const KJSON& jArg) -> KJSON
	{
		return OpenExternal(jArg["url"].String());
	});

	m_Bindings.emplace("notify", [this](const KJSON& jArg) -> KJSON
	{
		return Notify(jArg["title"].String(), jArg["body"].String(), jArg["tag"].String(), jArg["image"].String());
	});

	m_Bindings.emplace("openFile", [this](const KJSON& jArg) -> KJSON
	{
		std::vector<KString> Extensions;

		for (const auto& jExtension : jArg["extensions"])
		{
			Extensions.push_back(jExtension.String());
		}

		KJSON jFiles = KJSON::array();

		for (const auto& sFile : OpenFileDialog(jArg["title"].String(), Extensions, jArg["multiple"].Bool(), jArg["directories"].Bool()))
		{
			jFiles.push_back(sFile);
		}

		return jFiles;
	});

	m_Bindings.emplace("saveFile", [this](const KJSON& jArg) -> KJSON
	{
		std::vector<KString> Extensions;

		for (const auto& jExtension : jArg["extensions"])
		{
			Extensions.push_back(jExtension.String());
		}

		auto sFile = SaveFileDialog(jArg["title"].String(), jArg["name"].String(), Extensions);
		return sFile.empty() ? KJSON{} : KJSON(sFile);
	});

	m_Bindings.emplace("setBadge", [this](const KJSON& jArg) -> KJSON
	{
		// a text, a count (0 clears), or { "text": "..." }
		KString sText;

		if (jArg.is_string())
		{
			sText = jArg.String();
		}
		else if (jArg.is_number())
		{
			auto iCount = jArg.Int64();

			if (iCount > 0)
			{
				sText = kFormat("{}", iCount);
			}
		}
		else if (jArg.is_object())
		{
			sText = jArg["text"].String();
		}

		SetBadge(sText);
		return true;
	});

	m_Bindings.emplace("requestAttention", [this](const KJSON& jArg) -> KJSON
	{
		// true, or { "critical": true }
		RequestAttention(jArg.is_object() ? jArg["critical"].Bool() : jArg.Bool());
		return true;
	});

	m_Bindings.emplace("cancelAttention", [this](const KJSON&) -> KJSON
	{
		CancelAttention();
		return true;
	});

	m_Bindings.emplace("activate", [this](const KJSON&) -> KJSON
	{
		Activate();
		return true;
	});

	// a yes-or-no question in the system's dialog: { "title", "text", "ok", "cancel" }
	m_Bindings.emplace("confirm", [this](const KJSON& jArg) -> KJSON
	{
		return Confirm(jArg("title").String(), jArg("text").String(), jArg("ok").String(), jArg("cancel").String());
	});

	// the secrets: { "key": "...", "value": "..." } - Run() withdraws these three
	// where the navigation rules cannot be enforced
	m_Bindings.emplace("saveSecret", [this](const KJSON& jArg) -> KJSON
	{
		return SaveSecret(jArg["key"].String(), jArg["value"].String());
	});

	m_Bindings.emplace("loadSecret", [this](const KJSON& jArg) -> KJSON
	{
		KString sValue;
		return LoadSecret(jArg["key"].String(), sValue) ? KJSON(sValue) : KJSON{};
	});

	m_Bindings.emplace("deleteSecret", [this](const KJSON& jArg) -> KJSON
	{
		return DeleteSecret(jArg["key"].String());
	});

} // AddBuiltins

//-----------------------------------------------------------------------------
void* KWebApp::WindowHandle() const
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	if (!m_WebView || m_bQuit)
	{
		return nullptr;
	}

	auto Window = m_WebView->window();
	return Window.ok() ? Window.value() : nullptr;

} // WindowHandle

//-----------------------------------------------------------------------------
void KWebApp::RunOnUI(std::function<void()> Call) const
//-----------------------------------------------------------------------------
{
	if (kwebapp::IsMainThread())
	{
		Call();
		return;
	}

	// hand it to the UI loop and wait for it
	std::promise<void> Done;
	auto Waiter = Done.get_future();

	{
		std::lock_guard<std::mutex> Lock(m_Mutex);

		if (!m_WebView || m_bQuit)
		{
			kDebug(1, "no window, cannot run on the UI thread");
			return;
		}

		m_WebView->dispatch([&Call, &Done]
		{
			Call();
			Done.set_value();
		});
	}

	Waiter.wait();

} // RunOnUI

//-----------------------------------------------------------------------------
bool KWebApp::OpenExternal(KStringView sURL)
//-----------------------------------------------------------------------------
{
	// the browser, not the shell: no file, no javascript, nothing local
	auto sLower = sURL.Left(8).ToLowerASCII();

	if (!sLower.starts_with("http://") && !sLower.starts_with("https://") && !sLower.starts_with("mailto:"))
	{
		kDebug(1, "refusing to open '{}'", sURL);
		return false;
	}

	return kwebapp::OpenExternal(sURL);

} // OpenExternal

//-----------------------------------------------------------------------------
KString KWebApp::ImageFile(KStringView sDataURL)
//-----------------------------------------------------------------------------
{
	// data:image/png;base64,... into a temp file - the platform takes it from there
	if (!sDataURL.starts_with("data:image/"))
	{
		return {};
	}

	auto iComma = sDataURL.find(',');

	if (iComma == KStringView::npos)
	{
		return {};
	}

	// image/png;base64
	auto sMeta = sDataURL.substr(5, iComma - 5);

	if (!sMeta.contains(";base64"))
	{
		return {};
	}

	auto sType = sMeta.substr(6, sMeta.find(';') - 6);
	auto sExt  = sType == "jpeg" ? KStringView("jpg") : sType;

	if (sExt != "png" && sExt != "jpg" && sExt != "gif")
	{
		kDebug(1, "not a picture type for a notification: {}", sType);
		return {};
	}

	auto sData = KBase64::Decode(sDataURL.substr(iComma + 1));

	if (sData.empty())
	{
		return {};
	}

	static std::atomic<uint64_t> s_iCounter { 0 };
	auto sFile = kFormat("{}{}kwebapp-{}-{}.{}", kGetTemp(), kDirSep, kGetPid(), ++s_iCounter, sExt);

	return kWriteFile(sFile, sData) ? sFile : KString{};

} // ImageFile

//-----------------------------------------------------------------------------
bool KWebApp::Notify(KStringView sTitle, KStringView sBody, KStringView sTag, KStringView sImageDataURL)
//-----------------------------------------------------------------------------
{
	auto sImage = ImageFile(sImageDataURL);
	auto bOK    = kwebapp::Notify(sTitle, sBody, sTag, sImage);

	if (!sImage.empty())
	{
		// the platform has taken it over, or does not show pictures
		kRemoveFile(sImage);
	}

	return bOK;

} // Notify

//-----------------------------------------------------------------------------
void KWebApp::OnNotificationClick(NotificationHandler Handler)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);
	m_OnNotificationClick = std::move(Handler);

} // OnNotificationClick

//-----------------------------------------------------------------------------
void KWebApp::NotificationClicked(KStringView sTag)
//-----------------------------------------------------------------------------
{
	// on the UI thread: the window first, then the application
	Show();

	NotificationHandler Handler;
	{
		std::lock_guard<std::mutex> Lock(m_Mutex);
		Handler = m_OnNotificationClick;
	}

	if (Handler)
	{
		Handler(sTag);
	}

} // NotificationClicked

//-----------------------------------------------------------------------------
void KWebApp::OnDownload(DownloadHandler Handler)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);
	m_OnDownload = std::move(Handler);

} // OnDownload

//-----------------------------------------------------------------------------
bool KWebApp::OnNavigate(KStringView sURL, bool bNewWindow)
//-----------------------------------------------------------------------------
{
	// on the UI thread, asked by the webview before it navigates
	if (!bNewWindow && IsAllowedURL(sURL))
	{
		return true;
	}

	if (bNewWindow && Origin(sURL) == kFormat("http://127.0.0.1:{}", m_iPort))
	{
		// a new window on our own pages: the browser could not show them, this one can
		Navigate(sURL);
		return false;
	}

	kDebug(2, "opening {} in the system browser", sURL);
	OpenExternal(sURL);
	return false;

} // OnNavigate

//-----------------------------------------------------------------------------
KString KWebApp::DownloadPath(KStringView sSuggestedName)
//-----------------------------------------------------------------------------
{
	// on the UI thread. The folder, created if needed
	auto sDir = m_Options.sDownloadDir.empty() ? kFormat("{}{}Downloads", kGetHome(), kDirSep) : m_Options.sDownloadDir;

	if (!kDirExists(sDir) && !kCreateDir(sDir))
	{
		kDebug(1, "cannot create download folder {}", sDir);
		return {};
	}

	// the name: the last path component, without separators
	KString sName(kBasename(sSuggestedName));
	sName.Replace('/',  '_');
	sName.Replace('\\', '_');
	sName.Trim();

	if (sName.empty() || sName == "." || sName == "..")
	{
		sName = "download";
	}

	// a free name: "name.ext", "name 2.ext", "name 3.ext" ...
	auto sPath = kFormat("{}{}{}", sDir, kDirSep, sName);
	auto sStem = kRemoveExtension(sName);
	auto sExt  = kExtension(sName);

	for (int iCount = 2; kFileExists(sPath) || kDirExists(sPath); ++iCount)
	{
		if (iCount > 10000)
		{
			kDebug(1, "no free name for {} in {}", sName, sDir);
			return {};
		}

		sPath = sExt.empty() ? kFormat("{}{}{} {}",    sDir, kDirSep, sStem, iCount)
		                     : kFormat("{}{}{} {}.{}", sDir, kDirSep, sStem, iCount, sExt);
	}

	return sPath;

} // DownloadPath

//-----------------------------------------------------------------------------
void KWebApp::DownloadDone(KStringView sPath, KStringView sError)
//-----------------------------------------------------------------------------
{
	// on the UI thread. The page never learns the path, so the user is told
	if (sError.empty())
	{
		kDebug(2, "downloaded {}", sPath);
		Notify(m_Options.sTitle.empty() ? AppName() : m_Options.sTitle,
		       m_Catalog.Format(m_sLanguage, "kwa.download.done", { { "file", KString(kBasename(sPath)) } }));
	}
	else
	{
		kDebug(1, "download of {} failed: {}", sPath, sError);
	}

	DownloadHandler Handler;
	{
		std::lock_guard<std::mutex> Lock(m_Mutex);
		Handler = m_OnDownload;
	}

	if (Handler)
	{
		Handler(sPath, sError);
	}

} // DownloadDone

//-----------------------------------------------------------------------------
void KWebApp::Activated()
//-----------------------------------------------------------------------------
{
	// on the UI thread: the platform ended the attention request when the
	// application came to the front, and a hidden window comes back
	{
		std::lock_guard<std::mutex> Lock(m_Mutex);
		m_iAttention = 0;
	}

	if (!IsWindowVisible())
	{
		Show();
	}

} // Activated

//-----------------------------------------------------------------------------
std::vector<KString> KWebApp::OpenFileDialog(KStringView sTitle, const std::vector<KString>& Extensions, bool bMultiple, bool bDirectories)
//-----------------------------------------------------------------------------
{
	std::vector<KString> Files;

	RunOnUI([&]
	{
		Files = kwebapp::OpenFileDialog(WindowHandle(), sTitle, Extensions, bMultiple, bDirectories);
	});

	return Files;

} // OpenFileDialog

//-----------------------------------------------------------------------------
KString KWebApp::SaveFileDialog(KStringView sTitle, KStringView sSuggestedName, const std::vector<KString>& Extensions)
//-----------------------------------------------------------------------------
{
	KString sFile;

	RunOnUI([&]
	{
		sFile = kwebapp::SaveFileDialog(WindowHandle(), sTitle, sSuggestedName, Extensions);
	});

	return sFile;

} // SaveFileDialog

//-----------------------------------------------------------------------------
void KWebApp::SetBadge(KStringView sText)
//-----------------------------------------------------------------------------
{
	if (!m_Options.bWindow)
	{
		return;
	}

	RunOnUI([&]
	{
		kwebapp::SetBadge(sText);
	});

} // SetBadge

//-----------------------------------------------------------------------------
void KWebApp::RequestAttention(bool bCritical)
//-----------------------------------------------------------------------------
{
	if (!m_Options.bWindow)
	{
		return;
	}

	RunOnUI([&]
	{
		// the window handle takes the lock itself
		auto pWindow = WindowHandle();

		std::lock_guard<std::mutex> Lock(m_Mutex);

		if (m_iAttention != 0)
		{
			// the platform ends a request when the user activates the application,
			// without telling us - a new request replaces the old one
			kwebapp::CancelAttention(pWindow, m_iAttention);
		}

		m_iAttention = kwebapp::RequestAttention(pWindow, bCritical);
	});

} // RequestAttention

//-----------------------------------------------------------------------------
void KWebApp::CancelAttention()
//-----------------------------------------------------------------------------
{
	if (!m_Options.bWindow)
	{
		return;
	}

	RunOnUI([&]
	{
		auto pWindow = WindowHandle();

		std::lock_guard<std::mutex> Lock(m_Mutex);

		if (m_iAttention != 0)
		{
			kwebapp::CancelAttention(pWindow, m_iAttention);
			m_iAttention = 0;
		}
	});

} // CancelAttention

//-----------------------------------------------------------------------------
bool KWebApp::Confirm(KStringView sTitle, KStringView sText, KStringView sOK, KStringView sCancel)
//-----------------------------------------------------------------------------
{
	if (!m_Options.bWindow)
	{
		return false;
	}

	auto pWindow = WindowHandle();

	if (!pWindow)
	{
		return false;
	}

	KString sOKTitle     (sOK);
	KString sCancelTitle (sCancel);

	if (sOKTitle.empty())     sOKTitle     = GetCatalog().Get(GetLanguage(), "kwa.dialog.ok");
	if (sCancelTitle.empty()) sCancelTitle = GetCatalog().Get(GetLanguage(), "kwa.dialog.cancel");

	return kwebapp::Confirm(pWindow, sTitle, sText, sOKTitle, sCancelTitle);

} // Confirm

//-----------------------------------------------------------------------------
void KWebApp::Activate()
//-----------------------------------------------------------------------------
{
	if (!m_Options.bWindow)
	{
		return;
	}

	RunOnUI([&]
	{
		kwebapp::ActivateWindow(WindowHandle());
	});

} // Activate

//-----------------------------------------------------------------------------
void KWebApp::Show()
//-----------------------------------------------------------------------------
{
	Activate();

} // Show

//-----------------------------------------------------------------------------
void KWebApp::Hide()
//-----------------------------------------------------------------------------
{
	if (!m_Options.bWindow)
	{
		return;
	}

	RunOnUI([&]
	{
		kwebapp::HideWindow(WindowHandle());
	});

} // Hide

//-----------------------------------------------------------------------------
bool KWebApp::IsWindowVisible() const
//-----------------------------------------------------------------------------
{
	bool bVisible { false };

	if (m_Options.bWindow)
	{
		RunOnUI([&]
		{
			bVisible = kwebapp::IsWindowVisible(WindowHandle());
		});
	}

	return bVisible;

} // IsWindowVisible

//-----------------------------------------------------------------------------
bool KWebApp::SaveSecret(KStringView sKey, KStringView sValue)
//-----------------------------------------------------------------------------
{
	KSecretStore Store(AppName());

	if (!Store.Save(sKey, sValue))
	{
		kDebug(1, "cannot store secret '{}' for {}: {}", sKey, AppName(), Store.GetLastError());
		return false;
	}

	return true;

} // SaveSecret

//-----------------------------------------------------------------------------
bool KWebApp::LoadSecret(KStringView sKey, KString& sValue)
//-----------------------------------------------------------------------------
{
	KSecretStore Store(AppName());

	if (!Store.Load(sKey, sValue))
	{
		if (Store.GetLastErrorCode() != KSecretStore::NotFound)
		{
			kDebug(1, "cannot load secret '{}' for {}: {}", sKey, AppName(), Store.GetLastError());
		}

		return false;
	}

	return true;

} // LoadSecret

//-----------------------------------------------------------------------------
KString KWebApp::LoadSecret(KStringView sKey)
//-----------------------------------------------------------------------------
{
	KString sValue;
	LoadSecret(sKey, sValue);
	return sValue;

} // LoadSecret

//-----------------------------------------------------------------------------
bool KWebApp::DeleteSecret(KStringView sKey)
//-----------------------------------------------------------------------------
{
	KSecretStore Store(AppName());

	if (!Store.Delete(sKey))
	{
		kDebug(1, "cannot delete secret '{}' for {}: {}", sKey, AppName(), Store.GetLastError());
		return false;
	}

	return true;

} // DeleteSecret

//-----------------------------------------------------------------------------
void KWebApp::ClearWebCache()
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	if (!m_WebView)
	{
		// before Run(): the caches go before the first page
		m_bClearWebCache = true;
		return;
	}

	if (!m_bQuit)
	{
		m_WebView->dispatch([]
		{
			kwebapp::ClearWebCache(nullptr);
		});
	}

} // ClearWebCache

//-----------------------------------------------------------------------------
void KWebApp::MenuAction(KStringView sAction)
//-----------------------------------------------------------------------------
{
	// on the UI thread: a bound handler of that name, else the page
	Handler Handler;
	{
		std::lock_guard<std::mutex> Lock(m_Mutex);
		auto it = m_Bindings.find(sAction);

		if (it != m_Bindings.end())
		{
			Handler = it->second;
		}
	}

	if (Handler)
	{
		DEKAF2_TRY
		{
			Handler(KJSON{});
		}
		DEKAF2_CATCH(const std::exception& ex)
		{
			kDebug(1, "menu action '{}' threw: {}", sAction, ex.what());
		}
		return;
	}

	Eval(kFormat("window.dispatchEvent(new CustomEvent('kwa-menu', {{ detail: {} }}));", KJSON(sAction).dump()));

} // MenuAction

//-----------------------------------------------------------------------------
void KWebApp::LoadWindowFrame()
//-----------------------------------------------------------------------------
{
	kwebapp::WindowFrame Frame;
	{
		std::lock_guard<std::mutex> Lock(m_Mutex);

		if (!m_Settings("window").is_object())
		{
			return;
		}

		Frame.iX      = static_cast<int32_t>(m_Settings("/window/x"     ).Int64());
		Frame.iY      = static_cast<int32_t>(m_Settings("/window/y"     ).Int64());
		Frame.iWidth  = static_cast<int32_t>(m_Settings("/window/width" ).Int64());
		Frame.iHeight = static_cast<int32_t>(m_Settings("/window/height").Int64());
	}

	// a frame without a size is none
	if (Frame.iWidth <= 0 || Frame.iHeight <= 0)
	{
		return;
	}

	kwebapp::SetWindowFrame(WindowHandle(), Frame);

} // LoadWindowFrame

//-----------------------------------------------------------------------------
void KWebApp::SaveWindowFrame()
//-----------------------------------------------------------------------------
{
	// the last frame the window reported - the window itself is gone by now
	std::lock_guard<std::mutex> Lock(m_Mutex);

	if (m_Settings("window").is_object())
	{
		m_Settings.Save();
	}

} // SaveWindowFrame

//-----------------------------------------------------------------------------
void KWebApp::Guard(KRESTServer& HTTP)
//-----------------------------------------------------------------------------
{
	// runs before routing, for every request of the loopback server - a
	// rejection is a 403, and there is no path that gets through without the token

	const auto  sSelf = kFormat("127.0.0.1:{}", m_iPort);
	const auto& sHost = HTTP.Request.Headers.Get(KHTTPHeader::HOST);

	if (sHost != sSelf)
	{
		kDebug(1, "rejecting host '{}'", sHost);
		throw KHTTPError { KHTTPError::H4xx_FORBIDDEN, "wrong host" };
	}

	const auto& sOrigin = HTTP.Request.Headers.Get(KHTTPHeader::ORIGIN);
	const auto& sPath   = HTTP.Request.Resource.Path.get();

	for (const auto& sSitePath : m_Options.SitePaths)
	{
		if (sPath == sSitePath)
		{
			// a path for the hosted site: the request is cross-origin by nature,
			// so it is the site's origin and the token in the query that let it
			// in - anything else falls through to the shell's own rules below
			if (!sOrigin.empty() && IsAllowedURL(sOrigin)
			 && KDigest::ConstantTimeCompare(HTTP.GetQueryParm("token"), m_sToken))
			{
				return;
			}

			break;
		}
	}

	if (!sOrigin.empty())
	{
		if (sOrigin != kFormat("http://{}", sSelf))
		{
			kDebug(1, "rejecting origin '{}'", sOrigin);
			throw KHTTPError { KHTTPError::H4xx_FORBIDDEN, "wrong origin" };
		}
	}
	else if (HTTP.Request.Headers.Get(KHTTPHeader::UPGRADE).ToLowerASCII() == "websocket")
	{
		// browsers always send the origin with a websocket upgrade
		kDebug(1, "rejecting websocket upgrade without origin");
		throw KHTTPError { KHTTPError::H4xx_FORBIDDEN, "missing origin" };
	}

	const auto& sFetchSite = HTTP.Request.Headers.Get(KHTTPHeader("Sec-Fetch-Site"));

	if (!sFetchSite.empty() && sFetchSite != "same-origin" && sFetchSite != "none")
	{
		kDebug(1, "rejecting fetch site '{}'", sFetchSite);
		throw KHTTPError { KHTTPError::H4xx_FORBIDDEN, "wrong fetch site" };
	}

	if (HTTP.Request.Resource.Path.get() == sEnterPath)
	{
		// the first request of the window carries the token as query parameter
		// and gets it back as cookie, then continues without it in the URL
		if (!KDigest::ConstantTimeCompare(HTTP.GetQueryParm("token"), m_sToken))
		{
			kDebug(1, "rejecting entry with wrong token");
			throw KHTTPError { KHTTPError::H4xx_FORBIDDEN, "wrong token" };
		}

		// In two steps: when the window shows a web site and the application
		// navigates to one of its own pages, the navigation starts on another
		// site, and WebKit neither keeps nor sends a SameSite cookie set in its
		// course (https://bugs.webkit.org/show_bug.cgi?id=233128) - the page
		// behind the redirect answered "missing token". So the first request
		// gets a page that loads the entry anew from our own origin
		// (EnterPage()), and only that second request sets the cookie.
		if (HTTP.GetQueryParm("step") != "2")
		{
			return;
		}

		HTTP.SetCookie(sCookieName, m_sToken, "Path=/; HttpOnly; SameSite=Strict");
		Redirect(HTTP, SafePath(HTTP.GetQueryParm("next", "/")));
	}

	if (!KDigest::ConstantTimeCompare(HTTP.GetCookie(sCookieName), m_sToken))
	{
		kDebug(1, "rejecting request without token: {}", HTTP.Request.Resource.Path.get());
		throw KHTTPError { KHTTPError::H4xx_FORBIDDEN, "missing token" };
	}

} // Guard

//-----------------------------------------------------------------------------
void KWebApp::NetworkGuard(KRESTServer& HTTP)
//-----------------------------------------------------------------------------
{
	// runs before routing, for every request of the network server

	auto& Headers = HTTP.Response.Headers;
	Headers.Set(KHTTPHeader::STRICT_TRANSPORT_SECURITY, "max-age=31536000");
	Headers.Set(KHTTPHeader::X_CONTENT_TYPE_OPTIONS,    "nosniff");
	Headers.Set(KHTTPHeader::X_FRAME_OPTIONS,           "DENY");
	Headers.Set(KHTTPHeader("Referrer-Policy"),         "same-origin");

	if (!m_Options.sContentSecurityPolicy.empty())
	{
		Headers.Set(KHTTPHeader("Content-Security-Policy"), m_Options.sContentSecurityPolicy);
	}

	const auto& sPath = HTTP.Request.Resource.Path.get();

	if (sPath == sHealthPath || sPath == sLoginPath || sPath == sLogoutPath || sPath == LanguagePath)
	{
		// open, the handlers do the rest
		return;
	}

	KRESTSession Session(*m_Session, HTTP);

	if (!Session.IsAuthenticated())
	{
		bool bUpgrade = HTTP.Request.Headers.Get(KHTTPHeader::UPGRADE).ToLowerASCII() == "websocket";

		if (HTTP.Request.Method == KHTTPMethod::GET && !bUpgrade)
		{
			// a browser: to the login page, and back here afterwards
			KString sResource;
			HTTP.Request.Resource.Serialize(sResource);
			KString sLocation = kFormat("{}?next=", sLoginPath);
			kUrlEncode(sResource, sLocation, URIPart::Query);
			Redirect(HTTP, sLocation);
		}

		throw KHTTPError { KHTTPError::H4xx_NOTAUTH, "login required" };
	}

	for (const auto& sPrefix : m_Options.WindowOnlyPaths)
	{
		if (sPath.starts_with(sPrefix))
		{
			kDebug(1, "refusing window-only path {} for network user '{}'", sPath, Session.GetUser());
			throw KHTTPError { KHTTPError::H4xx_FORBIDDEN, "only available in the desktop window" };
		}
	}

} // NetworkGuard

//-----------------------------------------------------------------------------
void KWebApp::EnterPage(KRESTServer& HTTP)
//-----------------------------------------------------------------------------
{
	// the first step of the entry (Guard() checked the token): the entry again,
	// now as a navigation that starts on our own origin
	if (!IsFromWindow(HTTP))
	{
		throw KHTTPError { KHTTPError::H4xx_NOTFOUND, "" };
	}

	// an HTML attribute: the separators as &amp;, the path encoded
	KString sURL = kFormat("{}?token={}&amp;step=2&amp;next=", sEnterPath, m_sToken);
	kUrlEncode(SafePath(HTTP.GetQueryParm("next", "/")), sURL, URIPart::Query);

	HTTP.Response.Headers.Set(KHTTPHeader::CONTENT_TYPE,  KMIME::HTML_UTF8);
	HTTP.Response.Headers.Set(KHTTPHeader::CACHE_CONTROL, "no-store");
	HTTP.SetRawOutput(kFormat("<!DOCTYPE html>\n<html><head><meta charset=\"utf-8\">"
	                          "<meta http-equiv=\"refresh\" content=\"0;url={}\"></head><body></body></html>\n", sURL));

} // EnterPage

//-----------------------------------------------------------------------------
void KWebApp::LiveScript(KRESTServer& HTTP)
//-----------------------------------------------------------------------------
{
	HTTP.Response.Headers.Set(KHTTPHeader::CONTENT_TYPE, "text/javascript; charset=UTF-8");
	HTTP.SetRawOutput(sLiveClient);

} // LiveScript

//-----------------------------------------------------------------------------
void KWebApp::Live(KRESTServer& HTTP)
//-----------------------------------------------------------------------------
{
	// the guards have let this request through: it is the window, or a login
	auto pClient = std::make_shared<Client>();
	pClient->bFromWindow = IsFromWindow(HTTP);

	if (!pClient->bFromWindow && m_Session)
	{
		pClient->sUser = KRESTSession(*m_Session, HTTP).GetUser();
	}

	{
		std::lock_guard<std::mutex> Lock(m_ClientMutex);
		pClient->iID = ++m_iNextClient;
	}

	// the connection lives in the server's websocket server from here on
	HTTP.SetWebSocketConnectHandler([this, pClient](KWebSocket& WebSocket)
	{
		{
			std::lock_guard<std::mutex> Lock(m_ClientMutex);
			m_Clients[pClient->iID] = LiveClient { *pClient, WebSocket.GetServer(), WebSocket.GetHandle() };
		}

		kDebug(2, "live connection {} from {}", pClient->iID, pClient->bFromWindow ? "the window" : pClient->sUser);

		if (m_OnConnect)
		{
			m_OnConnect(*pClient);
		}
	});

	HTTP.SetWebSocketHandler([this, pClient](KWebSocket& WebSocket)
	{
		if (!m_OnMessage)
		{
			return;
		}

		auto jMessage = kjson::Parse(WebSocket.GetFrame().GetPayload());

		if (jMessage.is_null())
		{
			kDebug(1, "live connection {} sent no JSON", pClient->iID);
			return;
		}

		m_OnMessage(*pClient, jMessage);
	});

	HTTP.SetWebSocketCloseHandler([this, pClient](std::size_t)
	{
		std::lock_guard<std::mutex> Lock(m_ClientMutex);
		m_Clients.erase(pClient->iID);
	});

} // Live

//-----------------------------------------------------------------------------
void KWebApp::OnConnect(ConnectHandler Handler)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_ClientMutex);
	m_OnConnect = std::move(Handler);

} // OnConnect

//-----------------------------------------------------------------------------
void KWebApp::OnMessage(MessageHandler Handler)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_ClientMutex);
	m_OnMessage = std::move(Handler);

} // OnMessage

//-----------------------------------------------------------------------------
std::size_t KWebApp::Broadcast(const KJSON& jMessage)
//-----------------------------------------------------------------------------
{
	// copy the targets, Send() may take its time
	std::vector<LiveClient> Targets;
	{
		std::lock_guard<std::mutex> Lock(m_ClientMutex);
		Targets.reserve(m_Clients.size());

		for (const auto& Entry : m_Clients)
		{
			Targets.push_back(Entry.second);
		}
	}

	std::size_t iSent { 0 };

	for (const auto& Target : Targets)
	{
		if (Target.pServer && Target.pServer->Send(Target.iHandle, jMessage))
		{
			++iSent;
		}
	}

	return iSent;

} // Broadcast

//-----------------------------------------------------------------------------
bool KWebApp::Send(const Client& Client, const KJSON& jMessage)
//-----------------------------------------------------------------------------
{
	LiveClient Target;
	{
		std::lock_guard<std::mutex> Lock(m_ClientMutex);
		auto it = m_Clients.find(Client.iID);

		if (it == m_Clients.end())
		{
			return false;
		}

		Target = it->second;
	}

	return Target.pServer && Target.pServer->Send(Target.iHandle, jMessage);

} // Send

//-----------------------------------------------------------------------------
std::size_t KWebApp::GetClientCount() const
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_ClientMutex);
	return m_Clients.size();

} // GetClientCount

//-----------------------------------------------------------------------------
KString KWebApp::GetLanguage(const KRESTServer& HTTP) const
//-----------------------------------------------------------------------------
{
	// the user's choice, if the catalog has it
	auto sCookie = const_cast<KRESTServer&>(HTTP).GetCookie(sLangCookie);

	if (!sCookie.empty() && m_Catalog.HasLanguage(sCookie))
	{
		return m_Catalog.Negotiate(sCookie);
	}

	// else what the browser or the webview asks for - the webview sends the
	// system's languages, so the window needs nothing of its own here
	const auto& sAccept = HTTP.Request.Headers.Get(KHTTPHeader::ACCEPT_LANGUAGE);

	if (!sAccept.empty())
	{
		return m_Catalog.Negotiate(sAccept);
	}

	return m_sLanguage;

} // GetLanguage

//-----------------------------------------------------------------------------
KStringCatalog::Language KWebApp::Text(const KRESTServer& HTTP) const
//-----------------------------------------------------------------------------
{
	return m_Catalog.For(GetLanguage(HTTP));

} // Text

//-----------------------------------------------------------------------------
void KWebApp::AddStrings(html::Page& Page, const KRESTServer& HTTP, KStringView sNamespace) const
//-----------------------------------------------------------------------------
{
	auto sLanguage = GetLanguage(HTTP);

	KJSON jText;
	jText["lang"]     = sLanguage;
	jText["messages"] = m_Catalog.GetNamespace(sLanguage, sNamespace);

	// a message must not be able to end the script element
	auto sJSON = jText.dump();
	sJSON.Replace("</", "<\\/");

	Page.Body().Add<html::Script>(kFormat("window.kText = {};", sJSON));

} // AddStrings

//-----------------------------------------------------------------------------
void KWebApp::SetLanguage(KRESTServer& HTTP)
//-----------------------------------------------------------------------------
{
	// POST lang=<tag>&next=<path>: the choice goes into the cookie, and for the
	// window also into the settings, where the next start finds it for the menus
	auto sLanguage = m_Catalog.Negotiate(HTTP.GetQueryParm("lang"));
	auto sNext     = SafePath(HTTP.GetQueryParm("next", "/"));

	KString sOptions = "Path=/; SameSite=Strict; Max-Age=31536000";

	if (!IsFromWindow(HTTP))
	{
		sOptions += "; Secure";
	}
	else
	{
		std::lock_guard<std::mutex> Lock(m_Mutex);
		m_Settings["language"] = sLanguage;
		m_Settings.Save();
	}

	kDebug(2, "language set to {} for {}", sLanguage, IsFromWindow(HTTP) ? "the window" : "a browser");
	HTTP.SetCookie(sLangCookie, sLanguage, sOptions);
	Redirect(HTTP, sNext);

} // SetLanguage

//-----------------------------------------------------------------------------
KString KWebApp::ConfigDir(const Options& Options)
//-----------------------------------------------------------------------------
{
	return kGetConfigPathFor(Options.sAppName);

} // ConfigDir

//-----------------------------------------------------------------------------
KJSON KWebApp::TranslatedMenus() const
//-----------------------------------------------------------------------------
{
	// a title that starts with "@" is a catalog identifier - formatted, so that
	// KWebApp's own texts with {app} serve as well
	auto Translate = [this](KJSON& jTitle)
	{
		if (jTitle.is_string() && jTitle.String().starts_with('@'))
		{
			jTitle = m_Catalog.Format(m_sLanguage, KStringView(jTitle.String()).substr(1), { { "app", AppName() } });
		}
	};

	auto jMenus = m_Options.jMenus;

	if (jMenus.is_array())
	{
		for (auto& jMenu : jMenus)
		{
			Translate(jMenu["title"]);

			for (auto& jItem : jMenu["items"])
			{
				Translate(jItem["title"]);
			}
		}
	}

	return jMenus;

} // TranslatedMenus

//-----------------------------------------------------------------------------
KJSON KWebApp::TranslatedTrayMenu() const
//-----------------------------------------------------------------------------
{
	auto jMenu = m_Options.jTrayMenu;

	if (!jMenu.is_array() || jMenu.empty())
	{
		// the way back, and the way out
		jMenu = KJSON::array({
			{ { "title", "@kwa.tray.open" }, { "action", "show" } },
			{ { "separator", true } },
			{ { "title", "@kwa.menu.quit" }, { "action", "quit" } }
		});
	}

	for (auto& jItem : jMenu)
	{
		auto& jTitle = jItem["title"];

		if (jTitle.is_string() && jTitle.String().starts_with('@'))
		{
			jTitle = m_Catalog.Format(m_sLanguage, KStringView(jTitle.String()).substr(1), { { "app", AppName() } });
		}
	}

	return jMenu;

} // TranslatedTrayMenu

//-----------------------------------------------------------------------------
void KWebApp::TrayAction(KStringView sAction)
//-----------------------------------------------------------------------------
{
	// on the UI thread
	if (sAction == "show")
	{
		Show();
	}
	else if (sAction == "quit")
	{
		Quit();
	}
	else
	{
		MenuAction(sAction);
	}

} // TrayAction

//-----------------------------------------------------------------------------
void KWebApp::SetTrayIcon(KStringView sIcon)
//-----------------------------------------------------------------------------
{
	if (!m_Options.bWindow || !m_Options.bTrayIcon)
	{
		return;
	}

	RunOnUI([&]
	{
		kwebapp::UpdateTrayIcon(sIcon.empty() ? KStringView(m_Options.sTrayIcon) : sIcon);
	});

} // SetTrayIcon

//-----------------------------------------------------------------------------
void KWebApp::Health(KRESTServer& HTTP)
//-----------------------------------------------------------------------------
{
	if (IsFromWindow(HTTP))
	{
		// the loopback server has no unauthenticated path
		throw KHTTPError { KHTTPError::H4xx_NOTFOUND, "" };
	}

	HTTP.Response.Headers.Set(KHTTPHeader::CONTENT_TYPE, KMIME::TEXT_UTF8);
	HTTP.SetRawOutput("ok\n");

} // Health

//-----------------------------------------------------------------------------
void KWebApp::LoginPage(KRESTServer& HTTP)
//-----------------------------------------------------------------------------
{
	if (IsFromWindow(HTTP))
	{
		throw KHTTPError { KHTTPError::H4xx_NOTFOUND, "" };
	}

	auto T = Text(HTTP);

	html::Page Page(T.Format("kwa.login.title", { { "app", m_Options.sTitle } }), T.GetTag());
	Page.Head().Add<html::Meta>("viewport", "width=device-width, initial-scale=1");
	Page.AddStyle(sLoginStyle);

	auto Form = Page.Add<html::Form>(sLoginPath);
	Form.SetMethod(html::Form::POST);
	Form.Add<html::Heading>(1, m_Options.sTitle);

	if (HTTP.GetQueryParm("error") == "1")
	{
		Form.Add<html::Paragraph>("error").AddText(T("kwa.login.failed"));
	}

	// no predefined class for a label without a bound input
	Form.Add<html::Element>("label").AddText(T("kwa.login.user"))
		.Add<html::Input>("user", "", html::Input::TEXT).SetAutofocus(true).SetRequired(true).SetAttribute("autocomplete", "username");
	Form.Add<html::Element>("label").AddText(T("kwa.login.password"))
		.Add<html::Input>("password", "", html::Input::PASSWORD).SetRequired(true).SetAttribute("autocomplete", "current-password");
	Form.Add<html::Input>("next", SafePath(HTTP.GetQueryParm("next", "/")), html::Input::HIDDEN);
	Form.Add<html::Button>(T("kwa.login.submit"));

	Page.Generate();

	HTTP.Response.Headers.Set(KHTTPHeader::CONTENT_TYPE, KMIME::HTML_UTF8);
	HTTP.SetRawOutput(Page.Print());

} // LoginPage

//-----------------------------------------------------------------------------
void KWebApp::Login(KRESTServer& HTTP)
//-----------------------------------------------------------------------------
{
	if (IsFromWindow(HTTP))
	{
		throw KHTTPError { KHTTPError::H4xx_NOTFOUND, "" };
	}

	auto sClient = HTTP.GetRemoteIP();

	// password guessing: a few attempts per address, then a long wait
	if (!m_LoginLimiter.Check(sClient))
	{
		kDebug(1, "too many login attempts from {}", sClient);
		throw KHTTPError { KHTTPError::H4xx_TOOMANYREQUESTS, "too many login attempts, try again later" };
	}

	// the form fields arrive as query parms through the WWWFORM parser
	auto sUser = HTTP.GetQueryParm("user");
	auto sNext = SafePath(HTTP.GetQueryParm("next", "/"));

	KRESTSession Session(*m_Session, HTTP);

	if (!Session.Login(sUser, HTTP.GetQueryParm("password")))
	{
		kDebug(1, "failed login for '{}' from {}", sUser, sClient);
		KString sLocation = kFormat("{}?error=1&next=", sLoginPath);
		kUrlEncode(sNext, sLocation, URIPart::Query);
		Redirect(HTTP, sLocation);
	}

	kDebug(1, "user '{}' logged in from {}", sUser, sClient);
	Redirect(HTTP, sNext);

} // Login

//-----------------------------------------------------------------------------
void KWebApp::Logout(KRESTServer& HTTP)
//-----------------------------------------------------------------------------
{
	if (IsFromWindow(HTTP))
	{
		throw KHTTPError { KHTTPError::H4xx_NOTFOUND, "" };
	}

	KRESTSession Session(*m_Session, HTTP);
	Session.Logout();
	Redirect(HTTP, sLoginPath);

} // Logout

//-----------------------------------------------------------------------------
int KWebApp::Run()
//-----------------------------------------------------------------------------
{
	if (!m_REST || (m_Options.bNetwork && !m_Network))
	{
		// the constructor has set the error
		return 1;
	}

	if (m_Options.bWindow)
	{
		{
			std::lock_guard<std::mutex> Lock(m_Mutex);

			m_WebView = std::make_unique<WebView>(m_Options.bDebug, nullptr);
			m_WebView->set_title(m_Options.sTitle.ToStdString());
			// a window of size 0 exists but cannot be seen or raised - an application that
			// reads its geometry from a config gets the defaults instead of a mystery
			if (m_Options.iWidth < 100 || m_Options.iHeight < 100)
			{
				kDebug(1, "window size {}x{} is too small, using the defaults", m_Options.iWidth, m_Options.iHeight);
				m_Options.iWidth  = Options{}.iWidth;
				m_Options.iHeight = Options{}.iHeight;
			}

			m_WebView->set_size(static_cast<int>(m_Options.iWidth), static_cast<int>(m_Options.iHeight), WEBVIEW_HINT_NONE);
			// the bridge has to be complete before the first document loads
			m_WebView->init(InitScript().ToStdString());

			auto  Controller  = m_WebView->browser_controller();
			void* pController = Controller.ok() ? Controller.value() : nullptr;
			auto  Window      = m_WebView->window();
			void* pWindow     = Window.ok() ? Window.value() : nullptr;

			// the navigation rules: what the window may show, and where downloads go
			kwebapp::NavigationPolicy Policy;
			Policy.OnNavigate   = [this](KStringView sURL, bool bNewWindow)     { return OnNavigate(sURL, bNewWindow); };
			Policy.DownloadPath = [this](KStringView sName)                     { return DownloadPath(sName);          };
			Policy.OnDownload   = [this](KStringView sPath, KStringView sError) { DownloadDone(sPath, sError);         };

			if (!kwebapp::SetNavigationPolicy(pController, std::move(Policy)))
			{
				// a foreign page could reach the bridge here - the secrets stay out of it
				kDebug(1, "no navigation rules on this platform, the secret bindings are not published");

				for (auto sName : SecretBindings)
				{
					m_Bindings.erase(sName);
				}
			}

			for (const auto& Binding : m_Bindings)
			{
				AddBinding(*m_WebView, Binding.first, Binding.second);
			}

			if (m_Options.bAllowMediaCapture && !kwebapp::AllowMediaCapture(pController))
			{
				kDebug(1, "cannot grant media capture on this platform, the webview decides itself");
			}

			if (m_Options.bBackgroundActivity && !kwebapp::SetBackgroundActivity(pController, true))
			{
				kDebug(1, "cannot keep the page running in the background on this platform");
			}

			// the window's life: hide instead of close, come back when the
			// application is activated or a notification is clicked
			if (m_Options.bHideOnClose && !kwebapp::SetHideOnClose(pWindow, true))
			{
				kDebug(1, "cannot hide on close on this platform, the window closes");
			}

			kwebapp::WatchApplication  (pWindow, [this]          { Activated();               });
			kwebapp::WatchNotifications([this](KStringView sTag) { NotificationClicked(sTag); });

			// a loopback page enters with the token, a site of its own is shown as
			// it is - after the caches are gone, when asked to clear them
			auto* pView = m_WebView.get();
			auto  sURL  = Std(IsWebURL(m_sStartPath) && IsAllowedURL(m_sStartPath) ? m_sStartPath : GetEnterURL(IsWebURL(m_sStartPath) ? "/" : m_sStartPath));

			if (m_bClearWebCache)
			{
				kwebapp::ClearWebCache([this, pView, sURL]
				{
					if (!m_bQuit)
					{
						pView->navigate(sURL);
					}
				});
			}
			else
			{
				m_WebView->navigate(sURL);
			}
		}

		// the desktop side: the remembered geometry, and the menus - installed once
		// the loop runs, else AppKit adds its own Edit entries more than once
		if (m_Options.bRememberWindow)
		{
			LoadWindowFrame();

			kwebapp::WindowFrame Frame;

			if (kwebapp::GetWindowFrame(WindowHandle(), Frame))
			{
				RememberFrame(Frame);
			}

			kwebapp::WatchWindowFrame(WindowHandle(), [this](const kwebapp::WindowFrame& Frame) { RememberFrame(Frame); });
		}

		auto sAppName = AppName();

		m_WebView->dispatch([this, sAppName, jMenus = TranslatedMenus()]
		{
			kwebapp::SetMenu(WindowHandle(), sAppName, jMenus, m_Options.bPasteShortcut,
			                 [this, sAppName](KStringView sID) { return m_Catalog.Format(m_sLanguage, sID, { { "app", sAppName } }); },
			                 [this](KStringView sAction)        { MenuAction(sAction); },
			                 [this]                             { Quit();              });
		});

		if (m_Options.bTrayIcon)
		{
			m_WebView->dispatch([this, sAppName, jMenu = TranslatedTrayMenu()]
			{
				if (!kwebapp::SetTrayIcon(WindowHandle(), sAppName, m_Options.sTrayIcon, jMenu,
				                          [this](KStringView sAction) { TrayAction(sAction); }))
				{
					kDebug(1, "no tray symbol on this platform");
				}
			});
		}

		// the UI loop, until the window closes or Quit() is called
		m_WebView->run();

		if (!m_bQuit && m_Network && !m_Options.bQuitOnWindowClose)
		{
			// the window is gone but the servers stay - the loopback one too, its
			// long running handlers end with IsQuitting() at the final shutdown
			kDebug(1, "window closed, the servers keep running");
		}
		else
		{
			m_bQuit = true;
		}

		CloseWindow();
	}

	if (!m_bQuit)
	{
		// the servers alone, until Quit() or a shutdown signal
		std::unique_lock<std::mutex> Lock(m_Mutex);
		m_Idle.wait(Lock, [this] { return m_bQuit.load(); });
	}

	// shutdown: first no more calls into the window, then the servers, then the window
	m_bQuit = true;
	m_REST.reset();
	m_Network.reset();
	CloseWindow();

	return 0;

} // Run

//-----------------------------------------------------------------------------
void KWebApp::RememberFrame(const kwebapp::WindowFrame& Frame)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);
	auto& jWindow = m_Settings["window"];
	jWindow["x"]      = Frame.iX;
	jWindow["y"]      = Frame.iY;
	jWindow["width"]  = Frame.iWidth;
	jWindow["height"] = Frame.iHeight;

} // RememberFrame

//-----------------------------------------------------------------------------
void KWebApp::CloseWindow()
//-----------------------------------------------------------------------------
{
	// the window may still be open (a shutdown signal): take its frame now, stop
	// listening, then destroy it - outside of our lock, as destroying the window
	// closes it, and AppKit calls back into whoever listens
	kwebapp::WindowFrame Frame;

	if (m_Options.bRememberWindow && kwebapp::GetWindowFrame(WindowHandle(), Frame))
	{
		RememberFrame(Frame);
	}

	// and no more calls into this object from the platform
	kwebapp::RemoveTrayIcon();
	kwebapp::UnwatchWindowFrame();
	kwebapp::ClearNavigationPolicy();
	kwebapp::WatchApplication(nullptr, nullptr);
	kwebapp::WatchNotifications(nullptr);

	std::unique_ptr<WebView> View;
	{
		std::lock_guard<std::mutex> Lock(m_Mutex);
		View = std::move(m_WebView);
	}

	View.reset();

	if (m_Options.bRememberWindow)
	{
		SaveWindowFrame();
	}

} // CloseWindow

//-----------------------------------------------------------------------------
void KWebApp::Quit()
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	m_bQuit = true;

	if (m_WebView)
	{
		// terminate() dispatches to the UI thread itself
		m_WebView->terminate();
	}

	m_Idle.notify_all();

} // Quit

#ifdef DEKAF2_REPEAT_CONSTEXPR_VARIABLE
constexpr KStringView KWebApp::LanguagePath;
#endif

DEKAF2_NAMESPACE_END
