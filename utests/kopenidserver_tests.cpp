#include "catch.hpp"

#include <dekaf2/crypto/auth/kopenidserver.h>
#include <dekaf2/crypto/auth/kopenid.h>            // KOpenIDKeys (validate the issued id_token)
#include <dekaf2/crypto/auth/ksession.h>
#include <dekaf2/crypto/auth/bits/ksessionmemorystore.h>
#include <dekaf2/crypto/auth/kbcrypt.h>
#include <dekaf2/crypto/auth/kpasswordhash.h>
#include <dekaf2/crypto/rsa/krsakey.h>
#include <dekaf2/crypto/ec/keckey.h>
#include <dekaf2/crypto/encoding/kbase64.h>
#include <dekaf2/crypto/random/krandom.h>
#include <dekaf2/crypto/hash/kmessagedigest.h>     // KSHA256 (PKCE)
#include <dekaf2/rest/framework/krestserver.h>
#include <dekaf2/rest/framework/krestroute.h>
#include <dekaf2/http/protocol/khttp_header.h>
#include <dekaf2/http/server/khttperror.h>
#include <dekaf2/data/json/kjson.h>
#include <dekaf2/core/format/kformat.h>
#include <dekaf2/core/strings/kstring.h>
#include <dekaf2/core/strings/kcaseless.h>         // kCaselessEqual
#include <algorithm>
#include <map>
#include <unordered_map>
#include <memory>
#include <thread>
#include <chrono>
#include <vector>

using namespace dekaf2;

namespace {

//-----------------------------------------------------------------------------
std::vector<KString> HeaderValues(KStringView sResponse, KStringView sHeader)
//-----------------------------------------------------------------------------
{
	std::vector<KString> out;
	auto iEnd = sResponse.find("\r\n\r\n");
	KStringView sHead = (iEnd == KStringView::npos) ? sResponse : sResponse.substr(0, iEnd);
	std::size_t i = 0;
	while (i < sHead.size())
	{
		auto iEol = sHead.find("\r\n", i);
		if (iEol == KStringView::npos) iEol = sHead.size();
		KStringView sLine = sHead.substr(i, iEol - i);
		i = iEol + 2;
		if (sLine.size() > sHeader.size() && sLine[sHeader.size()] == ':'
		    && kCaselessEqual(sLine.substr(0, sHeader.size()), sHeader))
		{
			KStringView sVal = sLine.substr(sHeader.size() + 1);
			while (!sVal.empty() && (sVal.front() == ' ' || sVal.front() == '\t')) sVal.remove_prefix(1);
			out.push_back(KString(sVal));
		}
	}
	return out;
}

//-----------------------------------------------------------------------------
KString FirstHeader(KStringView sResponse, KStringView sHeader)
//-----------------------------------------------------------------------------
{
	auto v = HeaderValues(sResponse, sHeader);
	return v.empty() ? KString{} : v.front();
}

//-----------------------------------------------------------------------------
KString ResponseBody(KStringView sResponse)
//-----------------------------------------------------------------------------
{
	auto iEnd = sResponse.find("\r\n\r\n");
	return (iEnd == KStringView::npos) ? KString{} : KString(sResponse.substr(iEnd + 4));
}

//-----------------------------------------------------------------------------
KString URLParam(KStringView sURL, KStringView sName)
//-----------------------------------------------------------------------------
{
	KString sKey = kFormat("{}=", sName);
	auto iPos = sURL.find(sKey);
	if (iPos == KStringView::npos) return {};
	iPos += sKey.size();
	auto iEnd = sURL.find('&', iPos);
	if (iEnd == KStringView::npos) iEnd = sURL.size();
	return KString(sURL.substr(iPos, iEnd - iPos));
}

// ---- in-test stores -------------------------------------------------------

struct TestUserStore : KOpenIDServer::UserStore
{
	KString sAliceHash;        // bcrypt of "secret"
	bool    bDenyAccess { false }; // make AuthorizeClientAccess deny
	KJSON   ClientClaims;      // client-scoped claims to return (e.g. {"roles":[...]})
	KString sRequiredMethod;   // make AcceptAuthentication ask for this method

	bool VerifyPassword(KStringView user, KStringView pass) override
	{
		return user == "alice" && KBCrypt().ValidatePassword(KString(pass), sAliceHash);
	}
	bool GetClaims(KStringView user, KJSON& Claims) override
	{
		if (user != "alice") return false;
		Claims = { { "name", "Alice Example" }, { "email", "alice@example.com" } };
		return true;
	}
	bool AuthorizeClientAccess(KStringView /*user*/, KStringView /*clientID*/, KJSON& jClientClaims) override
	{
		if (bDenyAccess) return false;
		if (ClientClaims.is_object()) jClientClaims = ClientClaims;
		return true;
	}
	bool AcceptAuthentication(KStringView /*user*/, KStringView /*clientID*/, const std::vector<KString>& Methods) override
	{
		return sRequiredMethod.empty() || std::find(Methods.begin(), Methods.end(), sRequiredMethod) != Methods.end();
	}
};

struct TestClientStore : KOpenIDServer::ClientStore
{
	KString   sSecretHash;                  // bcrypt of "test-secret"
	bool      bForceLogin { false };        // re-auth policy: always prompt
	KDuration MaxAuthAge  { KDuration::zero() }; // re-auth policy: max OP-session age
	KDuration AccessTTL   { KDuration::zero() }; // the access token lifetime of test-client

	bool Lookup(KStringView clientID, Client& Out) override
	{
		// two confidential clients with the same secret: grants of one must not be
		// redeemable by the other
		if (clientID != "test-client" && clientID != "other-client") return false;
		Out.sClientID              = clientID;
		Out.sClientSecretHash      = sSecretHash;
		Out.RedirectURIs           = { "http://localhost/cb" };
		Out.PostLogoutRedirectURIs = { "http://localhost/after-logout" };
		Out.Scopes                 = { "openid", "profile", "email" };
		Out.bPublic                = false;
		Out.bForceLogin            = bForceLogin;
		Out.MaxAuthAge             = MaxAuthAge;
		Out.AccessTTL              = clientID == "test-client" ? AccessTTL : KDuration::zero();
		return true;
	}
};

struct TestGrantStore : KOpenIDServer::GrantStore
{
	std::mutex                              Mutex;
	std::unordered_map<KString, Code>       Codes;
	std::unordered_map<KString, Refresh>    Refreshes;

	bool SaveCode(const Code& Rec) override
	{
		std::lock_guard<std::mutex> L(Mutex);
		Codes[Rec.sCode] = Rec;
		return true;
	}
	bool TakeCode(KStringView sCode, Code& Out) override
	{
		std::lock_guard<std::mutex> L(Mutex);
		auto it = Codes.find(KString(sCode));
		if (it == Codes.end()) return false;
		Out = it->second;
		Codes.erase(it);
		return true;
	}
	bool SaveRefresh(const Refresh& Rec) override
	{
		std::lock_guard<std::mutex> L(Mutex);
		Refreshes[Rec.sToken] = Rec;
		return true;
	}
	bool TakeRefresh(KStringView sToken, Refresh& Out) override
	{
		std::lock_guard<std::mutex> L(Mutex);
		auto it = Refreshes.find(KString(sToken));
		if (it == Refreshes.end()) return false;
		Out = it->second;
		Refreshes.erase(it);
		return true;
	}
	void PurgeExpired(KUnixTime) override {}

	// rotation leaves tombstones, a replayed token names its family
	struct Tombstone { KString sFamily; KUnixTime tUntil; };
	std::unordered_map<KString, Tombstone> Consumed;

	bool RememberConsumedRefresh(KStringView sToken, KStringView sFamily, KUnixTime tUntil) override
	{
		std::lock_guard<std::mutex> L(Mutex);
		Consumed[KString(sToken)] = Tombstone{ KString(sFamily), tUntil };
		return true;
	}
	bool WasConsumedRefresh(KStringView sToken, KString& sFamilyOut) override
	{
		std::lock_guard<std::mutex> L(Mutex);
		auto it = Consumed.find(KString(sToken));
		if (it == Consumed.end()) return false;
		sFamilyOut = it->second.sFamily;
		return true;
	}
	void RevokeRefreshFamily(KStringView sFamily) override
	{
		std::lock_guard<std::mutex> L(Mutex);
		for (auto it = Refreshes.begin(); it != Refreshes.end(); )
		{
			it = (it->second.sFamily == sFamily) ? Refreshes.erase(it) : std::next(it);
		}
	}
	void RevokeSubject(KStringView sSubject) override
	{
		std::lock_guard<std::mutex> L(Mutex);
		for (auto it = Codes.begin(); it != Codes.end(); )
		{
			it = (it->second.sSubject == sSubject) ? Codes.erase(it) : std::next(it);
		}
		for (auto it = Refreshes.begin(); it != Refreshes.end(); )
		{
			it = (it->second.sSubject == sSubject) ? Refreshes.erase(it) : std::next(it);
		}
	}
	void RevokeSubjectForClient(KStringView sSubject, KStringView sClientID) override
	{
		std::lock_guard<std::mutex> L(Mutex);
		for (auto it = Codes.begin(); it != Codes.end(); )
		{
			it = (it->second.sSubject == sSubject && it->second.sClientID == sClientID) ? Codes.erase(it) : std::next(it);
		}
		for (auto it = Refreshes.begin(); it != Refreshes.end(); )
		{
			it = (it->second.sSubject == sSubject && it->second.sClientID == sClientID) ? Refreshes.erase(it) : std::next(it);
		}
	}
};

//-----------------------------------------------------------------------------
// a stream-driven request (no socket needed: the OP never calls out)
KString DriveRoutes(const KRESTRoutes& Routes, KStringView sMethod, KStringView sPathQuery, KStringView sCookie,
                    KStringView sFormBody = {}, KStringView sExtraHeaders = {})
//-----------------------------------------------------------------------------
{
	KString sReq = kFormat("{} {} HTTP/1.1\r\nHost: localhost\r\nUser-Agent: utest\r\n", sMethod, sPathQuery);
	if (!sCookie.empty()) sReq += kFormat("Cookie: {}\r\n", sCookie);
	if (!sFormBody.empty())
	{
		sReq += "Content-Type: application/x-www-form-urlencoded\r\n";
		sReq += kFormat("Content-Length: {}\r\n", sFormBody.size());
	}
	sReq += sExtraHeaders;
	sReq += "\r\n";
	sReq += sFormBody;

	KString sResp;
	KInStringStream  iss(sReq);
	KOutStringStream oss(sResp);
	KStream stream(iss, oss);
	KRESTServer::Options Options;
	KRESTServer Srv(stream, "127.0.0.1:48999", url::KProtocol::HTTP, 48999, Routes, Options);
	Srv.Execute();
	return sResp;
}

// a browser-ish cookie jar
struct CookieJar
{
	std::map<KString, KString> Jar;
	void Apply(KStringView sResponse)
	{
		for (const auto& sSet : HeaderValues(sResponse, "Set-Cookie"))
		{
			auto iSemi = sSet.find(';');
			KStringView sNV = (iSemi == KString::npos) ? KStringView(sSet) : KStringView(sSet).substr(0, iSemi);
			auto iEq = sNV.find('=');
			if (iEq == KStringView::npos) continue;
			KString sName(sNV.substr(0, iEq));
			KString sVal (sNV.substr(iEq + 1));
			if (sVal.empty() || sSet.find("Max-Age=0") != KString::npos) Jar.erase(sName);
			else Jar[sName] = sVal;
		}
	}
	KString Header() const
	{
		KString s;
		for (const auto& kv : Jar) { if (!s.empty()) s += "; "; s += kv.first; s += '='; s += kv.second; }
		return s;
	}
};

} // anonymous namespace

//=============================================================================
TEST_CASE("KOpenIDServer")
//=============================================================================
{
	const KString sIssuer = "http://localhost:48999";

	// --- signing key + stores ----------------------------------------------
	KRSAKey SigningKey(2048);
	REQUIRE_FALSE ( SigningKey.empty() );

	KBCrypt Bcrypt(static_cast<uint16_t>(6)); // low workload -> fast test

	auto pUsers   = std::make_shared<TestUserStore>();
	pUsers->sAliceHash = Bcrypt.GenerateHash("secret");
	auto pClients = std::make_shared<TestClientStore>();
	pClients->sSecretHash = Bcrypt.GenerateHash("test-secret");
	auto pGrants  = std::make_shared<TestGrantStore>();

	KSession::Config sc;
	sc.sCookieName = "op_session";
	sc.bSecure     = false;
	auto pSession  = std::make_shared<KSession>(std::make_unique<KSessionMemoryStore>(), sc);

	KOpenIDServer::Config cfg;
	cfg.sIssuer = sIssuer;
	cfg.sKid    = "key-1";

	KOpenIDServer Server(cfg, pSession, pUsers, pClients, pGrants, std::move(SigningKey));

	// --- OP routes ----------------------------------------------------------
	KRESTRoutes Routes;
	Routes.AddRoute({ KHTTPMethod::GET,  false, "/.well-known/openid-configuration",
		[&Server](KRESTServer& h){ Server.ServeDiscovery(h); }});
	Routes.AddRoute({ KHTTPMethod::GET,  false, "/jwks",      [&Server](KRESTServer& h){ Server.ServeJWKS(h); }});
	Routes.AddRoute({ KHTTPMethod::GET,  false, "/authorize", [&Server](KRESTServer& h){ Server.HandleAuthorize(h); }});
	Routes.AddRoute({ KHTTPMethod::GET,  false, "/userinfo",  [&Server](KRESTServer& h){ Server.HandleUserInfo(h); }});
	Routes.AddRoute({ KHTTPMethod::GET,  false, "/logout",    [&Server](KRESTServer& h){ Server.HandleLogout(h); }});
	// the confirmed logout comes as a POST
	Routes.AddRoute({ KHTTPMethod::POST, false, "/logout",    [&Server](KRESTServer& h){ Server.HandleLogout(h); }, KRESTRoute::WWWFORM });
	Routes.AddRoute({ KHTTPMethod::POST, false, "/token",     [&Server](KRESTServer& h){ Server.HandleToken(h); }, KRESTRoute::WWWFORM });
	// the application owns the login UI; here a minimal POST handler that
	// verifies the password and resumes the pending authorize
	Routes.AddRoute({ KHTTPMethod::POST, false, "/login", [&Server](KRESTServer& h)
	{
		const auto& Q = h.GetQueryParms();
		if (!Server.VerifyPassword(Q["username"], Q["password"]))
		{
			h.SetStatus(401);
			h.SetRawOutput("login failed");
			return;
		}
		// the ways the user signed in, as the login UI would know them
		std::vector<KString> Methods;
		KStringView          sMethods = Q["methods"];
		auto                 Names    = sMethods.Split(' ');

		for (auto sName : Names)
		{
			Methods.push_back(sName);
		}

		h.Response.Headers.Set(KHTTPHeader::LOCATION, Server.CompleteLogin(h, Q["username"], Methods));
		throw KHTTPError(KHTTPError::H302_MOVED_TEMPORARILY, "");
	}, KRESTRoute::WWWFORM });
	// the login screen: body = the parked client_id, and whether its request waits
	// for a stronger sign-in only
	Routes.AddRoute({ KHTTPMethod::GET, false, "/login", [&Server](KRESTServer& h)
	{
		h.SetRawOutput(kFormat("{}|{}", Server.PendingClientID(h), Server.IsStepUpPending(h)));
	}});
	// the application owns the access-denied screen too; minimal handlers to
	// exercise the interstitial helpers (PendingClientID / DeclineAccess)
	Routes.AddRoute({ KHTTPMethod::GET, false, "/no-access", [&Server](KRESTServer& h)
	{
		h.SetRawOutput(Server.PendingClientID(h)); // body = the parked client_id (or empty)
	}});
	Routes.AddRoute({ KHTTPMethod::POST, false, "/no-access/decline", [&Server](KRESTServer& h)
	{
		h.Response.Headers.Set(KHTTPHeader::LOCATION, Server.DeclineAccess(h));
		throw KHTTPError(KHTTPError::H302_MOVED_TEMPORARILY, "");
	}, KRESTRoute::WWWFORM });

	// --- a stream-driven request helper (no socket needed: the OP never calls out) ---
	auto Drive = [&Routes](KStringView sMethod, KStringView sPathQuery, KStringView sCookie,
	                       KStringView sFormBody = {}, KStringView sExtraHeaders = {}) -> KString
	{
		return DriveRoutes(Routes, sMethod, sPathQuery, sCookie, sFormBody, sExtraHeaders);
	};

	// --- PKCE material (the relying party would generate this) --------------
	KString sVerifier  = KBase64Url::Encode(kGetRandom(32));
	KString sChallenge = KBase64Url::Encode(KSHA256(sVerifier).Digest());

	KString sAuthorizeQuery = kFormat(
		"/authorize?response_type=code&client_id=test-client"
		"&redirect_uri=http://localhost/cb&scope=openid%20profile"
		"&state=the-state&nonce=the-nonce&code_challenge={}&code_challenge_method=S256",
		sChallenge);

	// --- a fresh authorization code for test-client (interactive login) -----
	auto ObtainCode = [&]() -> KString
	{
		CookieJar Cookies;
		Cookies.Apply(Drive("GET", sAuthorizeQuery, Cookies.Header()));
		KString r = Drive("POST", "/login", Cookies.Header(), "username=alice&password=secret");
		return URLParam(FirstHeader(r, "Location"), "code");
	};

	// --- the code exchange body for test-client (client_secret_post) ----------
	auto CodeBody = [&](KStringView sCode, KStringView sClientID = "test-client", KStringView sSecret = "test-secret")
	{
		return kFormat("grant_type=authorization_code&code={}&redirect_uri=http://localhost/cb"
		               "&code_verifier={}&client_id={}&client_secret={}", sCode, sVerifier, sClientID, sSecret);
	};

	auto TokenError = [](KStringView sResponse) -> KString
	{
		return kjson::GetStringRef(kjson::Parse(ResponseBody(sResponse)), "error");
	};

	SECTION("discovery + jwks")
	{
		KJSON jDisc = kjson::Parse(ResponseBody(Drive("GET", "/.well-known/openid-configuration", "")));
		CHECK ( kjson::GetStringRef(jDisc, "issuer")        == sIssuer );
		CHECK ( kjson::GetStringRef(jDisc, "token_endpoint")== sIssuer + "/token" );

		KJSON jJWKS = kjson::Parse(ResponseBody(Drive("GET", "/jwks", "")));
		REQUIRE ( jJWKS["keys"].is_array() );
		REQUIRE ( jJWKS["keys"].size() == 1 );
		CHECK ( kjson::GetStringRef(jJWKS["keys"][0], "kty") == "RSA" );
		CHECK ( kjson::GetStringRef(jJWKS["keys"][0], "alg") == "RS256" );
		CHECK_FALSE ( kjson::GetStringRef(jJWKS["keys"][0], "n").empty() );
	}

	SECTION("full authorization-code + PKCE flow, then validate the id_token")
	{
		CookieJar Cookies;

		// 1) /authorize without an OP session -> 302 to /login, pending cookie set
		KString r1 = Drive("GET", sAuthorizeQuery, Cookies.Header());
		Cookies.Apply(r1);
		CHECK ( r1.contains("302") );
		CHECK ( FirstHeader(r1, "Location") == "/login" );

		// 2) /login -> verifies password, resumes authorize -> 302 to redirect_uri?code=...
		KString r2 = Drive("POST", "/login", Cookies.Header(), "username=alice&password=secret");
		Cookies.Apply(r2);
		CHECK ( r2.contains("302") );
		KString sLocation = FirstHeader(r2, "Location");
		CHECK ( sLocation.starts_with("http://localhost/cb?") );
		CHECK ( URLParam(sLocation, "state") == "the-state" );
		KString sCode = URLParam(sLocation, "code");
		REQUIRE_FALSE ( sCode.empty() );

		// 3) /token: exchange the code (with PKCE verifier + client secret)
		KString sTokenBody = kFormat(
			"grant_type=authorization_code&code={}&redirect_uri=http://localhost/cb"
			"&code_verifier={}&client_id=test-client&client_secret=test-secret",
			sCode, sVerifier);
		KString r3 = Drive("POST", "/token", "", sTokenBody);
		KJSON jTok = kjson::Parse(ResponseBody(r3));
		REQUIRE ( jTok.is_object() );
		CHECK ( kjson::GetStringRef(jTok, "token_type") == "Bearer" );
		KString sIdToken     = kjson::GetStringRef(jTok, "id_token");
		KString sAccessToken = kjson::GetStringRef(jTok, "access_token");
		KString sRefresh     = kjson::GetStringRef(jTok, "refresh_token");
		REQUIRE_FALSE ( sIdToken.empty() );
		REQUIRE_FALSE ( sAccessToken.empty() );
		REQUIRE_FALSE ( sRefresh.empty() );

		// the access_token now binds aud=client_id (so a resource server can pin it)
		// and is marked token_use=access (so /userinfo can tell it from an id_token)
		{
			auto AParts = KStringView(sAccessToken).Split('.');
			REQUIRE ( AParts.size() == 3 );
			KJSON jAccess = kjson::Parse(KBase64Url::Decode(AParts[1]));
			CHECK ( kjson::GetStringRef(jAccess, "aud")       == "test-client" );
			CHECK ( kjson::GetStringRef(jAccess, "client_id") == "test-client" );
			CHECK ( kjson::GetStringRef(jAccess, "token_use") == "access"      );
		}

		// 4) validate the id_token against the published JWKS
		KJSON jJWKS = kjson::Parse(ResponseBody(Drive("GET", "/jwks", "")));
		KOpenIDKeys Keys(jJWKS);
		REQUIRE ( Keys.IsValid() );

		auto Parts = KStringView(sIdToken).Split('.');
		REQUIRE ( Parts.size() == 3 );
		KStringView sSigned(Parts[0].data(),
			static_cast<std::size_t>(Parts[1].data() + Parts[1].size() - Parts[0].data()));
		CHECK ( Keys.VerifySignature("key-1", "RS256", "", sSigned, KBase64Url::Decode(Parts[2])) );

		KJSON jPayload = kjson::Parse(KBase64Url::Decode(Parts[1]));
		CHECK ( kjson::GetStringRef(jPayload, "iss")   == sIssuer );
		CHECK ( kjson::GetStringRef(jPayload, "aud")   == "test-client" );
		CHECK ( kjson::GetStringRef(jPayload, "sub")   == "alice" );
		CHECK ( kjson::GetStringRef(jPayload, "nonce") == "the-nonce" );
		CHECK ( kjson::GetStringRef(jPayload, "name")  == "Alice Example" ); // 'profile' scope granted
		CHECK_FALSE ( kjson::Exists(jPayload, "email") );                    // 'email' scope NOT requested
		CHECK ( kjson::GetStringRef(jPayload, "token_use") == "id" );

		// 5) the code is single-use: replaying it must fail
		KString r5 = Drive("POST", "/token", "", sTokenBody);
		CHECK ( kjson::GetStringRef(kjson::Parse(ResponseBody(r5)), "error") == "invalid_grant" );

		// 6) userinfo with the access token
		KString r6 = Drive("GET", "/userinfo", "", "");
		// (no auth header on r6 above -> expect 401; now with the bearer:)
		KString sReqUI = kFormat("GET /userinfo HTTP/1.1\r\nHost: localhost\r\nAuthorization: Bearer {}\r\n\r\n", sAccessToken);
		{
			KString sResp;
			KInStringStream iss(sReqUI);
			KOutStringStream oss(sResp);
			KStream stream(iss, oss);
			KRESTServer::Options o;
			KRESTServer Srv(stream, "127.0.0.1:48999", url::KProtocol::HTTP, 48999, Routes, o);
			Srv.Execute();
			KJSON jUI = kjson::Parse(ResponseBody(sResp));
			CHECK ( kjson::GetStringRef(jUI, "sub")  == "alice" );
			CHECK ( kjson::GetStringRef(jUI, "name") == "Alice Example" ); // 'profile' granted
			CHECK_FALSE ( kjson::Exists(jUI, "email") );                   // 'email' not granted -> withheld
		}

		// 6b) token-type confinement: presenting the id_token as a bearer at
		//     /userinfo must be rejected (both tokens carry aud=client_id now, so
		//     the token_use marker is what keeps them apart)
		{
			KString sReqId = kFormat("GET /userinfo HTTP/1.1\r\nHost: localhost\r\nAuthorization: Bearer {}\r\n\r\n", sIdToken);
			KString sResp;
			KInStringStream iss(sReqId);
			KOutStringStream oss(sResp);
			KStream stream(iss, oss);
			KRESTServer::Options o;
			KRESTServer Srv(stream, "127.0.0.1:48999", url::KProtocol::HTTP, 48999, Routes, o);
			Srv.Execute();
			CHECK ( sResp.contains("401") );
			CHECK ( kjson::GetStringRef(kjson::Parse(ResponseBody(sResp)), "error") == "invalid_token" );
		}

		// 6c) the generic resource-server path (KJWT::Check, as used by KRESTServer with
		//     Options::sAuthAudience) must also keep an id_token from being replayed as a
		//     bearer access token: both tokens now share aud=client_id, so an aud pin
		//     alone cannot tell them apart - token_use is the guard. (Regression test:
		//     token_use was enforced only at /userinfo, not on the RS path,
		//     so an aud-pinned RS accepted the id_token as a bearer.)
		{
			auto IdP = KStringView(sIdToken).Split('.');
			auto AcP = KStringView(sAccessToken).Split('.');
			REQUIRE ( IdP.size() == 3 );
			REQUIRE ( AcP.size() == 3 );
			KJSON jIdPayload = kjson::Parse(KBase64Url::Decode(IdP[1]));
			KJSON jAcPayload = kjson::Parse(KBase64Url::Decode(AcP[1]));

			// both carry aud=client_id, so an aud pin alone cannot distinguish them
			CHECK ( KJWT::AudienceMatches(jIdPayload, "test-client") );
			CHECK ( KJWT::AudienceMatches(jAcPayload, "test-client") );

			// an RS requiring token_use=="access" accepts the access_token ...
			CHECK       ( KJWT::TokenUseMatches(jAcPayload, "access") );
			// ... and rejects the id_token presented as a bearer -> no impersonation
			CHECK_FALSE ( KJWT::TokenUseMatches(jIdPayload, "access") );
		}

		// 7) refresh_token grant -> fresh tokens
		KString sRefreshBody = kFormat(
			"grant_type=refresh_token&refresh_token={}&client_id=test-client&client_secret=test-secret",
			sRefresh);
		KJSON jRef = kjson::Parse(ResponseBody(Drive("POST", "/token", "", sRefreshBody)));
		CHECK_FALSE ( kjson::GetStringRef(jRef, "access_token").empty() );
		CHECK_FALSE ( kjson::GetStringRef(jRef, "id_token").empty() );

		// 8) SSO: a second authorize now finds the OP session -> immediate code, no /login
		KString sVerifier2  = KBase64Url::Encode(kGetRandom(32));
		KString sChallenge2 = KBase64Url::Encode(KSHA256(sVerifier2).Digest());
		KString sAuthorize2 = kFormat(
			"/authorize?response_type=code&client_id=test-client&redirect_uri=http://localhost/cb"
			"&scope=openid&state=s2&code_challenge={}&code_challenge_method=S256", sChallenge2);
		KString r8 = Drive("GET", sAuthorize2, Cookies.Header());
		CHECK ( r8.contains("302") );
		CHECK ( FirstHeader(r8, "Location").starts_with("http://localhost/cb?") ); // straight to the client, SSO

		// 9) RP-initiated logout with a *registered* post_logout_redirect_uri (the
		//    client is identified via the id_token_hint's aud) -> 302 there, state echoed
		KString sLogoutOK = kFormat(
			"/logout?id_token_hint={}&post_logout_redirect_uri=http://localhost/after-logout&state=bye",
			sIdToken);
		KString r9 = Drive("GET", sLogoutOK, Cookies.Header());
		Cookies.Apply(r9);
		CHECK ( r9.contains("302") );
		CHECK ( FirstHeader(r9, "Location").starts_with("http://localhost/after-logout") );
		CHECK ( URLParam(FirstHeader(r9, "Location"), "state") == "bye" );

		// 10) the OP session is gone now -> SSO no longer applies, authorize -> /login
		KString r10 = Drive("GET", sAuthorize2, Cookies.Header());
		CHECK ( r10.contains("302") );
		CHECK ( FirstHeader(r10, "Location") == "/login" );

		// 11) open-redirect attempt: an *unregistered* post_logout_redirect_uri must
		//     be rejected (400), even with a valid id_token_hint -> no redirect issued
		KString sLogoutEvil = kFormat(
			"/logout?id_token_hint={}&post_logout_redirect_uri=http://evil.example/", sIdToken);
		KString r11 = Drive("GET", sLogoutEvil, "");
		CHECK ( r11.contains("400") );
		CHECK ( FirstHeader(r11, "Location").empty() );

		// 12) no redirect requested -> the OP's own default landing page
		KString r12 = Drive("GET", "/logout", "");
		CHECK ( r12.contains("302") );
		CHECK ( FirstHeader(r12, "Location") == "/" );
	}

	SECTION("released identity claims follow the granted scope (email vs profile)")
	{
		CookieJar Cookies;

		KString sVer = KBase64Url::Encode(kGetRandom(32));
		KString sCh  = KBase64Url::Encode(KSHA256(sVer).Digest());

		// request ONLY 'openid email' (no 'profile')
		KString sAuthz = kFormat(
			"/authorize?response_type=code&client_id=test-client&redirect_uri=http://localhost/cb"
			"&scope=openid%20email&state=s&nonce=n&code_challenge={}&code_challenge_method=S256", sCh);

		KString a1 = Drive("GET", sAuthz, Cookies.Header());
		Cookies.Apply(a1);
		KString a2 = Drive("POST", "/login", Cookies.Header(), "username=alice&password=secret");
		Cookies.Apply(a2);
		KString sLoc  = FirstHeader(a2, "Location");
		REQUIRE ( sLoc.starts_with("http://localhost/cb?") );
		KString sCode = URLParam(sLoc, "code");
		REQUIRE_FALSE ( sCode.empty() );

		KString sBody = kFormat(
			"grant_type=authorization_code&code={}&redirect_uri=http://localhost/cb"
			"&code_verifier={}&client_id=test-client&client_secret=test-secret", sCode, sVer);
		KJSON jTok = kjson::Parse(ResponseBody(Drive("POST", "/token", "", sBody)));
		KString sId = kjson::GetStringRef(jTok, "id_token");
		REQUIRE_FALSE ( sId.empty() );

		auto P = KStringView(sId).Split('.');
		REQUIRE ( P.size() == 3 );
		KJSON jId = kjson::Parse(KBase64Url::Decode(P[1]));
		CHECK ( kjson::GetStringRef(jId, "email") == "alice@example.com" ); // 'email' scope granted
		CHECK_FALSE ( kjson::Exists(jId, "name") );                         // 'profile' NOT requested -> withheld
	}

	SECTION("client-scoped roles from AuthorizeClientAccess are embedded in the tokens")
	{
		pUsers->ClientClaims = { { "roles", KJSON::array({ "admin", "editor" }) } };

		CookieJar Cookies;
		Cookies.Apply(Drive("GET", sAuthorizeQuery, Cookies.Header()));
		KString r2 = Drive("POST", "/login", Cookies.Header(), "username=alice&password=secret");
		Cookies.Apply(r2);
		KString sCode = URLParam(FirstHeader(r2, "Location"), "code");
		REQUIRE_FALSE ( sCode.empty() );

		KString sBody = kFormat(
			"grant_type=authorization_code&code={}&redirect_uri=http://localhost/cb"
			"&code_verifier={}&client_id=test-client&client_secret=test-secret", sCode, sVerifier);
		KJSON jTok = kjson::Parse(ResponseBody(Drive("POST", "/token", "", sBody)));

		auto IdParts = KStringView(kjson::GetStringRef(jTok, "id_token")).Split('.');
		REQUIRE ( IdParts.size() == 3 );
		KJSON jId = kjson::Parse(KBase64Url::Decode(IdParts[1]));
		REQUIRE ( jId["roles"].is_array() );
		CHECK ( jId["roles"].dump().contains("admin")  );
		CHECK ( jId["roles"].dump().contains("editor") );

		// roles are exposed to resource servers via the access token too
		auto AcParts = KStringView(kjson::GetStringRef(jTok, "access_token")).Split('.');
		REQUIRE ( AcParts.size() == 3 );
		KJSON jAc = kjson::Parse(KBase64Url::Decode(AcParts[1]));
		CHECK ( jAc["roles"].is_array() );
	}

	SECTION("access denied right after an interactive login returns access_denied (terminal)")
	{
		pUsers->bDenyAccess = true;

		CookieJar Cookies;
		Cookies.Apply(Drive("GET", sAuthorizeQuery, Cookies.Header()));
		KString r2 = Drive("POST", "/login", Cookies.Header(), "username=alice&password=secret");

		KString sLoc = FirstHeader(r2, "Location");
		CHECK ( r2.contains("302") );
		CHECK ( sLoc.starts_with("http://localhost/cb?") );
		CHECK ( sLoc.contains("error=access_denied") );
		CHECK ( URLParam(sLoc, "code").empty() );
	}

	SECTION("a denied *silent* SSO session goes to the access-denied screen, not access_denied")
	{
		CookieJar Cookies;
		// establish an OP session while access is still allowed
		Cookies.Apply(Drive("GET", sAuthorizeQuery, Cookies.Header()));
		Cookies.Apply(Drive("POST", "/login", Cookies.Header(), "username=alice&password=secret"));

		// revoke access, then do a *silent* authorize (the session is present)
		pUsers->bDenyAccess = true;
		KString sChal2 = KBase64Url::Encode(KSHA256(KBase64Url::Encode(kGetRandom(32))).Digest());
		KString sAuth2 = kFormat(
			"/authorize?response_type=code&client_id=test-client&redirect_uri=http://localhost/cb"
			"&scope=openid&state=s2&code_challenge={}&code_challenge_method=S256", sChal2);

		KString r = Drive("GET", sAuth2, Cookies.Header());
		Cookies.Apply(r);
		CHECK ( r.contains("302") );
		CHECK ( FirstHeader(r, "Location") == "/no-access" ); // interstitial, NOT the client

		// the parked request is recoverable so the screen can name the app...
		CHECK ( ResponseBody(Drive("GET", "/no-access", Cookies.Header())).contains("test-client") );

		// ...and declining hands error=access_denied (with state) back to the client
		KString sLoc = FirstHeader(Drive("POST", "/no-access/decline", Cookies.Header()), "Location");
		CHECK ( sLoc.starts_with("http://localhost/cb?") );
		CHECK ( sLoc.contains("error=access_denied") );
		CHECK ( URLParam(sLoc, "state") == "s2" );
	}

	SECTION("prompt=none over a denied session returns access_denied (no interstitial)")
	{
		CookieJar Cookies;
		Cookies.Apply(Drive("GET", sAuthorizeQuery, Cookies.Header()));
		Cookies.Apply(Drive("POST", "/login", Cookies.Header(), "username=alice&password=secret"));

		pUsers->bDenyAccess = true;
		KString sChal2 = KBase64Url::Encode(KSHA256(KBase64Url::Encode(kGetRandom(32))).Digest());
		KString sAuth2 = kFormat(
			"/authorize?response_type=code&client_id=test-client&redirect_uri=http://localhost/cb"
			"&scope=openid&state=s2&prompt=none&code_challenge={}&code_challenge_method=S256", sChal2);

		KString sLoc = FirstHeader(Drive("GET", sAuth2, Cookies.Header()), "Location");
		CHECK ( sLoc.starts_with("http://localhost/cb?") );
		CHECK ( sLoc.contains("error=access_denied") );
	}

	SECTION("access revoked between authorize and token is denied at the token endpoint")
	{
		CookieJar Cookies;
		Cookies.Apply(Drive("GET", sAuthorizeQuery, Cookies.Header()));
		KString r2 = Drive("POST", "/login", Cookies.Header(), "username=alice&password=secret");
		Cookies.Apply(r2);
		KString sCode = URLParam(FirstHeader(r2, "Location"), "code");
		REQUIRE_FALSE ( sCode.empty() ); // allowed at authorize

		pUsers->bDenyAccess = true;      // revoke before the code exchange

		KString sBody = kFormat(
			"grant_type=authorization_code&code={}&redirect_uri=http://localhost/cb"
			"&code_verifier={}&client_id=test-client&client_secret=test-secret", sCode, sVerifier);
		KJSON jErr = kjson::Parse(ResponseBody(Drive("POST", "/token", "", sBody)));
		// RFC 6749 5.2 has no access_denied at the token endpoint
		CHECK ( kjson::GetStringRef(jErr, "error") == "invalid_grant" );
	}

	SECTION("the token endpoint refuses parameters in the URL query")
	{
		KString r = Drive("POST", "/token?client_secret=test-secret", "",
		                  "grant_type=refresh_token&refresh_token=x&client_id=test-client");
		CHECK ( r.starts_with("HTTP/1.1 400") );
		CHECK ( FirstHeader(r, "Cache-Control") == "no-store" );
		CHECK ( TokenError(r) == "invalid_request" );
	}

	SECTION("client authentication comes before the code is consumed")
	{
		KString sCode = ObtainCode();
		REQUIRE_FALSE ( sCode.empty() );

		// a wrong secret: 401 with a challenge, no caching - and the code survives
		KString rBad = Drive("POST", "/token", "", CodeBody(sCode, "test-client", "wrong"));
		CHECK ( rBad.starts_with("HTTP/1.1 401") );
		CHECK ( FirstHeader(rBad, "WWW-Authenticate").starts_with("Basic") );
		CHECK ( FirstHeader(rBad, "Cache-Control") == "no-store" );
		CHECK ( TokenError(rBad) == "invalid_client" );

		// an unknown client is indistinguishable from a wrong secret
		CHECK ( TokenError(Drive("POST", "/token", "", CodeBody(sCode, "nobody", "test-secret"))) == "invalid_client" );

		// the legitimate client still gets its tokens
		KJSON jTok = kjson::Parse(ResponseBody(Drive("POST", "/token", "", CodeBody(sCode))));
		CHECK_FALSE ( kjson::GetStringRef(jTok, "access_token").empty() );
	}

	SECTION("a code is bound to the client it was issued to")
	{
		KString sCode = ObtainCode();
		REQUIRE_FALSE ( sCode.empty() );

		// other-client authenticates fine, but the code is not its own
		CHECK ( TokenError(Drive("POST", "/token", "", CodeBody(sCode, "other-client"))) == "invalid_grant" );
		// and it is spent now
		CHECK ( TokenError(Drive("POST", "/token", "", CodeBody(sCode))) == "invalid_grant" );
	}

	SECTION("client_secret_basic works, two authentication methods do not")
	{
		KString sBasic = kFormat("Authorization: Basic {}\r\n", KBase64::Encode("test-client:test-secret"));

		// Basic plus a form secret: RFC 6749 2.3 allows one method per request
		CHECK ( TokenError(Drive("POST", "/token", "",
		                         "grant_type=refresh_token&refresh_token=x&client_secret=test-secret",
		                         sBasic)) == "invalid_request" );
		// Basic names one client, the form another
		CHECK ( TokenError(Drive("POST", "/token", "",
		                         "grant_type=refresh_token&refresh_token=x&client_id=other-client",
		                         sBasic)) == "invalid_request" );
		// no client at all
		CHECK ( TokenError(Drive("POST", "/token", "",
		                         "grant_type=refresh_token&refresh_token=x")) == "invalid_request" );

		// Basic alone identifies and authenticates the client
		KString sCode = ObtainCode();
		REQUIRE_FALSE ( sCode.empty() );
		KString sBody = kFormat("grant_type=authorization_code&code={}&redirect_uri=http://localhost/cb"
		                        "&code_verifier={}", sCode, sVerifier);
		KJSON jTok = kjson::Parse(ResponseBody(Drive("POST", "/token", "", sBody, sBasic)));
		CHECK_FALSE ( kjson::GetStringRef(jTok, "access_token").empty() );
	}

	SECTION("a client secret with a hash of Argon2id")
	{
		// the stores of existing installations hold hashes of bcrypt, new ones are Argon2id
		KPasswordHash Hasher;
		KArgon2::Cost cost;
		cost.iMemoryKiB  = 256; // a low cost -> fast test
		cost.iIterations = 1;
		REQUIRE ( Hasher.Argon2().SetCost(cost) );
		pClients->sSecretHash = Hasher.GenerateHash("test-secret");
		REQUIRE ( pClients->sSecretHash.starts_with("$argon2id$") );

		// the right secret gets to the check of the grant, a wrong one does not
		CHECK ( TokenError(Drive("POST", "/token", "",
		                         "grant_type=refresh_token&refresh_token=x&client_id=test-client&client_secret=test-secret")) == "invalid_grant" );
		CHECK ( TokenError(Drive("POST", "/token", "",
		                         "grant_type=refresh_token&refresh_token=x&client_id=test-client&client_secret=wrong-secret")) == "invalid_client" );

		KString sCode = ObtainCode();
		REQUIRE_FALSE ( sCode.empty() );
		KJSON jTok = kjson::Parse(ResponseBody(Drive("POST", "/token", "", CodeBody(sCode))));
		CHECK_FALSE ( kjson::GetStringRef(jTok, "access_token").empty() );
	}

	SECTION("refresh token rotation: a replayed token revokes the whole family")
	{
		KString sCode = ObtainCode();
		REQUIRE_FALSE ( sCode.empty() );
		KJSON   jTok = kjson::Parse(ResponseBody(Drive("POST", "/token", "", CodeBody(sCode))));
		KString sRT1 = kjson::GetStringRef(jTok, "refresh_token");
		REQUIRE_FALSE ( sRT1.empty() );

		auto RefreshBody = [](KStringView sRT, KStringView sClientID = "test-client")
		{
			return kFormat("grant_type=refresh_token&refresh_token={}&client_id={}&client_secret=test-secret", sRT, sClientID);
		};

		// rotation: a new refresh token replaces the presented one
		KJSON   jRef = kjson::Parse(ResponseBody(Drive("POST", "/token", "", RefreshBody(sRT1))));
		KString sRT2 = kjson::GetStringRef(jRef, "refresh_token");
		REQUIRE_FALSE ( sRT2.empty() );
		CHECK ( sRT2 != sRT1 );

		// the old one comes back: somebody has a copy - the family dies (BCP 4.14.2)
		CHECK ( TokenError(Drive("POST", "/token", "", RefreshBody(sRT1))) == "invalid_grant" );
		CHECK ( TokenError(Drive("POST", "/token", "", RefreshBody(sRT2))) == "invalid_grant" );
	}

	SECTION("the access token lifetime of a client")
	{
		// the lifetime that a token response tells, and the one inside of the access token
		auto CheckLifetime = [](const KJSON& jTokens, int64_t iSeconds)
		{
			CHECK ( kjson::GetInt(jTokens, "expires_in") == iSeconds );

			auto Parts = kjson::GetStringRef(jTokens, "access_token").Split<std::vector<KString>>('.');
			REQUIRE ( Parts.size() == 3 );
			auto jAccess = kjson::Parse(KBase64Url::Decode(Parts[1]));
			CHECK ( kjson::GetInt(jAccess, "exp") - kjson::GetInt(jAccess, "iat") == iSeconds );
		};

		auto RefreshBody = [](KStringView sRefreshToken, KStringView sClientID)
		{
			return kFormat("grant_type=refresh_token&refresh_token={}&client_id={}&client_secret=test-secret", sRefreshToken, sClientID);
		};

		// a client without a lifetime of its own gets the general one
		auto sCode = ObtainCode();
		REQUIRE_FALSE ( sCode.empty() );
		auto jTokens = kjson::Parse(ResponseBody(Drive("POST", "/token", "", CodeBody(sCode))));
		CheckLifetime(jTokens, 300);

		// the lifetime of the client counts for the code exchange ..
		pClients->AccessTTL = chrono::hours(1);

		sCode = ObtainCode();
		REQUIRE_FALSE ( sCode.empty() );
		auto jOwn = kjson::Parse(ResponseBody(Drive("POST", "/token", "", CodeBody(sCode))));
		CheckLifetime(jOwn, 3600);

		// .. and for the refresh, also of an authorization that started with another one
		auto jRefreshed = kjson::Parse(ResponseBody(Drive("POST", "/token", "", RefreshBody(kjson::GetStringRef(jOwn, "refresh_token"), "test-client"))));
		CheckLifetime(jRefreshed, 3600);

		jRefreshed = kjson::Parse(ResponseBody(Drive("POST", "/token", "", RefreshBody(kjson::GetStringRef(jTokens, "refresh_token"), "test-client"))));
		CheckLifetime(jRefreshed, 3600);

		// a changed lifetime counts from the next token on
		pClients->AccessTTL = chrono::minutes(10);
		jRefreshed = kjson::Parse(ResponseBody(Drive("POST", "/token", "", RefreshBody(kjson::GetStringRef(jRefreshed, "refresh_token"), "test-client"))));
		CheckLifetime(jRefreshed, 600);

		// the id token keeps the general lifetime
		auto Parts = kjson::GetStringRef(jRefreshed, "id_token").Split<std::vector<KString>>('.');
		REQUIRE ( Parts.size() == 3 );
		auto jId = kjson::Parse(KBase64Url::Decode(Parts[1]));
		CHECK ( kjson::GetInt(jId, "exp") - kjson::GetInt(jId, "iat") == 300 );

		// and the other client the general one
		KString sOtherQuery = sAuthorizeQuery;
		sOtherQuery.Replace("client_id=test-client", "client_id=other-client");
		CookieJar Cookies;
		Cookies.Apply(Drive("GET", sOtherQuery, Cookies.Header()));
		sCode = URLParam(FirstHeader(Drive("POST", "/login", Cookies.Header(), "username=alice&password=secret"), "Location"), "code");
		REQUIRE_FALSE ( sCode.empty() );
		auto jOther = kjson::Parse(ResponseBody(Drive("POST", "/token", "", CodeBody(sCode, "other-client"))));
		CheckLifetime(jOther, 300);
	}

	SECTION("a refresh token presented by another client revokes the authorization")
	{
		KString sCode = ObtainCode();
		REQUIRE_FALSE ( sCode.empty() );
		KJSON   jTok = kjson::Parse(ResponseBody(Drive("POST", "/token", "", CodeBody(sCode))));
		KString sRT  = kjson::GetStringRef(jTok, "refresh_token");
		REQUIRE_FALSE ( sRT.empty() );

		KString sOther = kFormat("grant_type=refresh_token&refresh_token={}&client_id=other-client&client_secret=test-secret", sRT);
		KString sOwner = kFormat("grant_type=refresh_token&refresh_token={}&client_id=test-client&client_secret=test-secret", sRT);
		CHECK ( TokenError(Drive("POST", "/token", "", sOther)) == "invalid_grant" );
		CHECK ( TokenError(Drive("POST", "/token", "", sOwner)) == "invalid_grant" );
	}

	SECTION("RevokeSubject ends the login sessions, codes and refresh tokens of a user")
	{
		CookieJar Cookies;
		Cookies.Apply(Drive("GET", sAuthorizeQuery, Cookies.Header()));
		KString sLogin = Drive("POST", "/login", Cookies.Header(), "username=alice&password=secret");
		Cookies.Apply(sLogin);

		KString sCode = URLParam(FirstHeader(sLogin, "Location"), "code");
		REQUIRE_FALSE ( sCode.empty() );
		KJSON   jTok = kjson::Parse(ResponseBody(Drive("POST", "/token", "", CodeBody(sCode))));
		KString sRT  = kjson::GetStringRef(jTok, "refresh_token");
		REQUIRE_FALSE ( sRT.empty() );

		// a second code from the live session, not yet redeemed
		KString sSilent = URLParam(FirstHeader(Drive("GET", sAuthorizeQuery, Cookies.Header()), "Location"), "code");
		REQUIRE_FALSE ( sSilent.empty() );

		CHECK ( Server.RevokeSubject("bob")   == 0 );
		CHECK ( Server.RevokeSubject("alice") == 1 );

		KString sRefreshBody = kFormat("grant_type=refresh_token&refresh_token={}&client_id=test-client&client_secret=test-secret", sRT);
		CHECK ( TokenError(Drive("POST", "/token", "", sRefreshBody))      == "invalid_grant" );
		CHECK ( TokenError(Drive("POST", "/token", "", CodeBody(sSilent))) == "invalid_grant" );

		// without the session the browser goes back to the login page, without a code
		CHECK ( FirstHeader(Drive("GET", sAuthorizeQuery, Cookies.Header()), "Location") == "/login" );
	}

	SECTION("a logout ends the refresh tokens of the user at the client")
	{
		auto RefreshBody = [](KStringView sRT, KStringView sClientID = "test-client")
		{
			return kFormat("grant_type=refresh_token&refresh_token={}&client_id={}&client_secret=test-secret", sRT, sClientID);
		};

		KString sAccessToken;

		// signs alice in at test-client: the login session goes into Cookies
		auto SignIn = [&](CookieJar& Cookies, KString& sRT, KString& sIdToken)
		{
			Cookies.Apply(Drive("GET", sAuthorizeQuery, Cookies.Header()));
			KString sLogin = Drive("POST", "/login", Cookies.Header(), "username=alice&password=secret");
			Cookies.Apply(sLogin);
			KJSON jTok = kjson::Parse(ResponseBody(Drive("POST", "/token", "", CodeBody(URLParam(FirstHeader(sLogin, "Location"), "code")))));
			sRT          = kjson::GetStringRef(jTok, "refresh_token");
			sIdToken     = kjson::GetStringRef(jTok, "id_token");
			sAccessToken = kjson::GetStringRef(jTok, "access_token");
			REQUIRE_FALSE ( sRT.empty() );
			REQUIRE_FALSE ( sIdToken.empty() );
			REQUIRE_FALSE ( sAccessToken.empty() );
		};

		// a logout with the id_token_hint of the application
		{
			CookieJar Cookies;
			KString sRT, sIdToken;
			SignIn(Cookies, sRT, sIdToken);

			// the same user at a second application, through the live login session
			KString sOtherQuery = sAuthorizeQuery;
			sOtherQuery.Replace("client_id=test-client", "client_id=other-client");
			KString sOtherCode  = URLParam(FirstHeader(Drive("GET", sOtherQuery, Cookies.Header()), "Location"), "code");
			REQUIRE_FALSE ( sOtherCode.empty() );
			KString sOtherRT    = kjson::GetStringRef(kjson::Parse(ResponseBody(Drive("POST", "/token", "", CodeBody(sOtherCode, "other-client")))), "refresh_token");
			REQUIRE_FALSE ( sOtherRT.empty() );

			KString sLogout = Drive("GET", kFormat("/logout?id_token_hint={}", sIdToken), Cookies.Header());
			CHECK ( sLogout.contains("302") );

			CHECK ( TokenError(Drive("POST", "/token", "", RefreshBody(sRT))) == "invalid_grant" );
			// the other application keeps its own
			CHECK_FALSE ( kjson::GetStringRef(kjson::Parse(ResponseBody(Drive("POST", "/token", "", RefreshBody(sOtherRT, "other-client")))), "access_token").empty() );
		}

		// a logout that names the client only, and that nobody confirmed: it may
		// be a planted link, the refresh tokens stay
		{
			CookieJar Cookies;
			KString sRT, sIdToken;
			SignIn(Cookies, sRT, sIdToken);

			KString sLogout = Drive("GET", "/logout?client_id=test-client", Cookies.Header());
			CHECK ( sLogout.contains("302") );

			KString sRT2 = kjson::GetStringRef(kjson::Parse(ResponseBody(Drive("POST", "/token", "", RefreshBody(sRT)))), "refresh_token");
			CHECK_FALSE ( sRT2.empty() );
		}

		// an access_token as the hint: it names the same user and client, but it is
		// also in the hands of the resource servers - the refresh tokens stay
		{
			CookieJar Cookies;
			KString sRT, sIdToken;
			SignIn(Cookies, sRT, sIdToken);

			Drive("GET", kFormat("/logout?id_token_hint={}", sAccessToken), "");

			KString sRT2 = kjson::GetStringRef(kjson::Parse(ResponseBody(Drive("POST", "/token", "", RefreshBody(sRT)))), "refresh_token");
			CHECK_FALSE ( sRT2.empty() );
		}

		// the confirmed logout of the session's user
		{
			CookieJar Cookies;
			KString sRT, sIdToken;
			SignIn(Cookies, sRT, sIdToken);

			KString sLogout = Drive("POST", "/logout", Cookies.Header(), "client_id=test-client");
			CHECK ( sLogout.contains("302") );

			CHECK ( TokenError(Drive("POST", "/token", "", RefreshBody(sRT))) == "invalid_grant" );
		}

		// confirmed, but without a session and without a hint there is no user
		// whose tokens could end
		{
			CookieJar Cookies;
			KString sRT, sIdToken;
			SignIn(Cookies, sRT, sIdToken);

			KString sLogout = Drive("POST", "/logout", "", "client_id=test-client");
			CHECK ( sLogout.contains("302") );

			KString sRT2 = kjson::GetStringRef(kjson::Parse(ResponseBody(Drive("POST", "/token", "", RefreshBody(sRT)))), "refresh_token");
			CHECK_FALSE ( sRT2.empty() );
		}
	}

	SECTION("PKCE mismatch is rejected at the token endpoint")
	{
		CookieJar Cookies;
		Drive("GET", sAuthorizeQuery, Cookies.Header()); // sets pending cookie via the response we apply next
		Cookies.Apply(Drive("GET", sAuthorizeQuery, Cookies.Header()));
		KString r2 = Drive("POST", "/login", Cookies.Header(), "username=alice&password=secret");
		Cookies.Apply(r2);
		KString sCode = URLParam(FirstHeader(r2, "Location"), "code");
		REQUIRE_FALSE ( sCode.empty() );

		// wrong code_verifier
		KString sBody = kFormat(
			"grant_type=authorization_code&code={}&redirect_uri=http://localhost/cb"
			"&code_verifier=this-is-the-wrong-verifier&client_id=test-client&client_secret=test-secret", sCode);
		KJSON jErr = kjson::Parse(ResponseBody(Drive("POST", "/token", "", sBody)));
		CHECK ( kjson::GetStringRef(jErr, "error") == "invalid_grant" );
	}

	SECTION("unregistered redirect_uri is rejected at authorize")
	{
		KString sBad = kFormat(
			"/authorize?response_type=code&client_id=test-client&redirect_uri=http://evil.example/cb"
			"&scope=openid&state=s&code_challenge={}&code_challenge_method=S256", sChallenge);
		KString r = Drive("GET", sBad, "");
		CHECK_FALSE ( r.contains("302") );      // must NOT redirect anywhere
		CHECK ( r.contains("400") );
	}

	SECTION("a forged pending-authorize cookie yields no code on login resume")
	{
		// The pending request lives server-side; the browser holds only an opaque
		// handle. An attacker who plants a handle the OP never issued (this also
		// covers replaying the old base64-JSON cookie shape, which is now read as a
		// handle) must NOT cause a code to be minted: a valid login still succeeds,
		// but resolves to the post-login default, not to any client redirect_uri.
		KString sLogin = Drive("POST", "/login",
			"__Host-oidc_authorize=an-attacker-fabricated-handle",
			"username=alice&password=secret");

		CHECK ( sLogin.contains("302") );                          // login itself succeeded
		KString sLocation = FirstHeader(sLogin, "Location");
		CHECK ( sLocation == "/" );                                // sPostLoginRedirect, NOT a client
		CHECK_FALSE ( sLocation.starts_with("http://localhost/cb") );
		CHECK_FALSE ( sLocation.contains("code=") );               // no authorization code issued
	}

	SECTION("id_token auth_time reflects the original login, not the code-issuance time")
	{
		CookieJar Cookies;

		// 1) interactive login -> token1
		KString sVer1 = KBase64Url::Encode(kGetRandom(32));
		KString sCh1  = KBase64Url::Encode(KSHA256(sVer1).Digest());
		KString sAz1  = kFormat("/authorize?response_type=code&client_id=test-client&redirect_uri=http://localhost/cb"
			"&scope=openid&state=s1&nonce=n1&code_challenge={}&code_challenge_method=S256", sCh1);
		KString r1 = Drive("GET", sAz1, Cookies.Header()); Cookies.Apply(r1);
		KString r2 = Drive("POST", "/login", Cookies.Header(), "username=alice&password=secret"); Cookies.Apply(r2);
		KString sCode1 = URLParam(FirstHeader(r2, "Location"), "code");
		REQUIRE_FALSE ( sCode1.empty() );
		KString sBody1 = kFormat("grant_type=authorization_code&code={}&redirect_uri=http://localhost/cb"
			"&code_verifier={}&client_id=test-client&client_secret=test-secret", sCode1, sVer1);
		KString sId1 = kjson::GetStringRef(kjson::Parse(ResponseBody(Drive("POST", "/token", "", sBody1))), "id_token");
		auto P1 = KStringView(sId1).Split('.');
		REQUIRE ( P1.size() == 3 );
		KJSON jId1 = kjson::Parse(KBase64Url::Decode(P1[1]));
		int64_t iAuth1 = kjson::GetInt(jId1, "auth_time");
		REQUIRE ( iAuth1 > 0 );

		// let the wall clock advance past a one-second boundary (auth_time/iat are
		// second-resolution), so a silent SSO re-issue gets a strictly later iat
		std::this_thread::sleep_for(std::chrono::milliseconds(1100));

		// 2) silent SSO (the live session is reused, no /login) -> token2
		KString sVer2 = KBase64Url::Encode(kGetRandom(32));
		KString sCh2  = KBase64Url::Encode(KSHA256(sVer2).Digest());
		KString sAz2  = kFormat("/authorize?response_type=code&client_id=test-client&redirect_uri=http://localhost/cb"
			"&scope=openid&state=s2&nonce=n2&code_challenge={}&code_challenge_method=S256", sCh2);
		KString r3 = Drive("GET", sAz2, Cookies.Header());
		REQUIRE ( FirstHeader(r3, "Location").starts_with("http://localhost/cb?") ); // SSO, no login screen
		KString sCode2 = URLParam(FirstHeader(r3, "Location"), "code");
		REQUIRE_FALSE ( sCode2.empty() );
		KString sBody2 = kFormat("grant_type=authorization_code&code={}&redirect_uri=http://localhost/cb"
			"&code_verifier={}&client_id=test-client&client_secret=test-secret", sCode2, sVer2);
		KString sId2 = kjson::GetStringRef(kjson::Parse(ResponseBody(Drive("POST", "/token", "", sBody2))), "id_token");
		auto P2 = KStringView(sId2).Split('.');
		REQUIRE ( P2.size() == 3 );
		KJSON jId2 = kjson::Parse(KBase64Url::Decode(P2[1]));
		int64_t iAuth2 = kjson::GetInt(jId2, "auth_time");
		int64_t iIat2  = kjson::GetInt(jId2, "iat");

		// auth_time is pinned to the original login (NOT advanced to issuance time),
		// and the SSO token was demonstrably issued later than the user authenticated
		CHECK ( iAuth2 == iAuth1 );
		CHECK ( iIat2  >  iAuth2 );
	}

	SECTION("re-authentication policy: prompt, max_age, and per-client policy")
	{
		// establish a fresh OP login session and return its cookie jar
		auto LogIn = [&]() -> CookieJar
		{
			CookieJar C;
			C.Apply(Drive("GET", sAuthorizeQuery, C.Header()));                            // -> /login, pending cookie
			C.Apply(Drive("POST", "/login", C.Header(), "username=alice&password=secret")); // -> code + OP session cookie
			return C;
		};

		// a second authorize (distinct PKCE/state) with optional extra query params
		KString sVer2  = KBase64Url::Encode(kGetRandom(32));
		KString sChal2 = KBase64Url::Encode(KSHA256(sVer2).Digest());
		auto AuthorizeQ = [&](KStringView sExtra) -> KString
		{
			return kFormat(
				"/authorize?response_type=code&client_id=test-client&redirect_uri=http://localhost/cb"
				"&scope=openid&state=s2&code_challenge={}&code_challenge_method=S256{}", sChal2, sExtra);
		};

		SECTION("prompt=login forces re-auth despite a live session")
		{
			auto C = LogIn();
			// sanity: a plain authorize is silent SSO straight back to the client
			CHECK ( FirstHeader(Drive("GET", AuthorizeQ(""), C.Header()), "Location").starts_with("http://localhost/cb?") );
			// prompt=login overrides SSO -> back to the login screen
			CHECK ( FirstHeader(Drive("GET", AuthorizeQ("&prompt=login"), C.Header()), "Location") == "/login" );
		}

		SECTION("prompt=none returns login_required instead of a login screen")
		{
			// no session: cannot prompt -> error back to the client (not /login)
			KString sLoc = FirstHeader(Drive("GET", AuthorizeQ("&prompt=none"), ""), "Location");
			CHECK ( sLoc.starts_with("http://localhost/cb?") );
			CHECK ( sLoc.contains("error=login_required") );
			CHECK ( URLParam(sLoc, "state") == "s2" );

			// a live session with no re-auth trigger -> a silent code, no error
			auto C = LogIn();
			KString sLoc2 = FirstHeader(Drive("GET", AuthorizeQ("&prompt=none"), C.Header()), "Location");
			CHECK ( sLoc2.starts_with("http://localhost/cb?") );
			CHECK_FALSE ( sLoc2.contains("error=") );
			CHECK_FALSE ( URLParam(sLoc2, "code").empty() );
		}

		SECTION("prompt=none plus a re-auth trigger -> login_required (never a silent prompt)")
		{
			auto C = LogIn();
			// max_age=0 demands a just-now authentication, but prompt=none forbids UI
			KString sLoc = FirstHeader(Drive("GET", AuthorizeQ("&prompt=none&max_age=0"), C.Header()), "Location");
			CHECK ( sLoc.contains("error=login_required") );
		}

		SECTION("request max_age forces re-auth when the session is older than it")
		{
			auto C = LogIn();
			// max_age=0: any non-zero session age exceeds it -> /login
			CHECK ( FirstHeader(Drive("GET", AuthorizeQ("&max_age=0"), C.Header()), "Location") == "/login" );
			// a generous max_age leaves SSO intact
			CHECK ( FirstHeader(Drive("GET", AuthorizeQ("&max_age=3600"), C.Header()), "Location").starts_with("http://localhost/cb?") );
		}

		SECTION("client bForceLogin always re-authenticates")
		{
			auto C = LogIn();
			CHECK ( FirstHeader(Drive("GET", AuthorizeQ(""), C.Header()), "Location").starts_with("http://localhost/cb?") );
			pClients->bForceLogin = true;
			CHECK ( FirstHeader(Drive("GET", AuthorizeQ(""), C.Header()), "Location") == "/login" );
		}

		SECTION("client MaxAuthAge forces re-auth once the session is older than it")
		{
			auto C = LogIn();
			// a generous policy leaves SSO intact
			pClients->MaxAuthAge = std::chrono::hours(1);
			CHECK ( FirstHeader(Drive("GET", AuthorizeQ(""), C.Header()), "Location").starts_with("http://localhost/cb?") );
			// a tiny policy, after a short wait, forces a fresh login
			std::this_thread::sleep_for(std::chrono::milliseconds(30));
			pClients->MaxAuthAge = std::chrono::milliseconds(5);
			CHECK ( FirstHeader(Drive("GET", AuthorizeQ(""), C.Header()), "Location") == "/login" );
		}
	}

	SECTION("step-up: a client asks for more than the user has shown")
	{
		// the ways the user of the session in the jar signed in
		auto MethodsOf = [&](const CookieJar& C) -> std::vector<KString>
		{
			KSession::Record Record;
			auto it = C.Jar.find("op_session");

			if (it == C.Jar.end() || !pSession->Validate(it->second, &Record))
			{
				return {};
			}

			return KOpenIDServer::GetAuthenticationMethods(Record);
		};

		std::vector<KString> Password { "pwd" };
		std::vector<KString> Both     { "pwd", "otp" };

		SECTION("the methods of a sign-in are kept with the session")
		{
			CookieJar C;
			C.Apply(Drive("POST", "/login", C.Header(), "username=alice&password=secret&methods=pwd%20otp"));
			CHECK ( MethodsOf(C) == Both );

			CookieJar Plain;
			Plain.Apply(Drive("POST", "/login", Plain.Header(), "username=alice&password=secret"));
			CHECK ( MethodsOf(Plain).empty() );
		}

		SECTION("a live session that has shown too little goes back to the login screen")
		{
			CookieJar C;
			C.Apply(Drive("POST", "/login", C.Header(), "username=alice&password=secret&methods=pwd"));

			// enough for a client that asks for nothing more
			CHECK ( FirstHeader(Drive("GET", sAuthorizeQuery, C.Header()), "Location").starts_with("http://localhost/cb?") );

			pUsers->sRequiredMethod = "otp";

			KString r = Drive("GET", sAuthorizeQuery, C.Header());
			C.Apply(r);
			CHECK ( FirstHeader(r, "Location") == "/login" );
			// the request waits for the rest only: the session stays
			CHECK ( ResponseBody(Drive("GET", "/login", C.Header())) == "test-client|true" );
			CHECK ( MethodsOf(C) == Password );

			// the login UI asks for the rest and completes with both
			r = Drive("POST", "/login", C.Header(), "username=alice&password=secret&methods=pwd%20otp");
			C.Apply(r);
			CHECK_FALSE ( URLParam(FirstHeader(r, "Location"), "code").empty() );
			CHECK ( MethodsOf(C) == Both );

			// and from then on the session is enough
			CHECK_FALSE ( URLParam(FirstHeader(Drive("GET", sAuthorizeQuery, C.Header()), "Location"), "code").empty() );
		}

		SECTION("prompt=none returns login_required instead of a step-up")
		{
			CookieJar C;
			C.Apply(Drive("POST", "/login", C.Header(), "username=alice&password=secret&methods=pwd"));

			pUsers->sRequiredMethod = "otp";

			KString sLoc = FirstHeader(Drive("GET", sAuthorizeQuery + "&prompt=none", C.Header()), "Location");
			CHECK ( sLoc.starts_with("http://localhost/cb?") );
			CHECK ( sLoc.contains("error=login_required") );
		}

		SECTION("a sign-in that is not enough gets no code, and the request stays parked")
		{
			pUsers->sRequiredMethod = "otp";

			CookieJar C;
			C.Apply(Drive("GET", sAuthorizeQuery, C.Header()));
			// no session yet: the request waits for a sign-in
			CHECK ( ResponseBody(Drive("GET", "/login", C.Header())) == "test-client|false" );

			KString r = Drive("POST", "/login", C.Header(), "username=alice&password=secret&methods=pwd");
			C.Apply(r);
			CHECK ( FirstHeader(r, "Location") == "/login" );
			// the user is signed in now, and the request waits for the rest
			CHECK ( MethodsOf(C) == Password );
			CHECK ( ResponseBody(Drive("GET", "/login", C.Header())) == "test-client|true" );

			r = Drive("POST", "/login", C.Header(), "username=alice&password=secret&methods=pwd%20otp");
			C.Apply(r);
			KString sLoc = FirstHeader(r, "Location");
			CHECK ( sLoc.starts_with("http://localhost/cb?") );
			CHECK ( URLParam(sLoc, "state") == "the-state" );
			CHECK_FALSE ( URLParam(sLoc, "code").empty() );
			// the request is used up
			CHECK ( ResponseBody(Drive("GET", "/login", C.Header())) == "|false" );
		}

		SECTION("a new sign-in that the client forces is not a step-up")
		{
			CookieJar C;
			C.Apply(Drive("POST", "/login", C.Header(), "username=alice&password=secret&methods=pwd"));

			pUsers->sRequiredMethod = "otp";
			pClients->bForceLogin   = true;

			KString r = Drive("GET", sAuthorizeQuery, C.Header());
			C.Apply(r);
			CHECK ( FirstHeader(r, "Location") == "/login" );
			CHECK ( ResponseBody(Drive("GET", "/login", C.Header())) == "test-client|false" );
		}
	}

	SECTION("the id_token names how the user signed in")
	{
		// the claims of the id_token of a token response
		auto IdClaims = [](const KJSON& jTokens) -> KJSON
		{
			auto Parts = kjson::GetStringRef(jTokens, "id_token").Split<std::vector<KString>>('.');

			if (Parts.size() != 3)
			{
				return {};
			}

			return kjson::Parse(KBase64Url::Decode(Parts[1]));
		};

		auto RefreshBody = [](KStringView sRefreshToken)
		{
			return kFormat("grant_type=refresh_token&refresh_token={}&client_id=test-client&client_secret=test-secret", sRefreshToken);
		};

		KJSON jBoth = KJSON::array({ "pwd", "otp" });

		SECTION("in the claim amr, also after a refresh")
		{
			CookieJar C;
			C.Apply(Drive("GET", sAuthorizeQuery, C.Header()));
			KString r = Drive("POST", "/login", C.Header(), "username=alice&password=secret&methods=pwd%20otp");
			C.Apply(r);

			auto jTokens = kjson::Parse(ResponseBody(Drive("POST", "/token", "", CodeBody(URLParam(FirstHeader(r, "Location"), "code")))));
			CHECK ( IdClaims(jTokens)("amr") == jBoth );

			jTokens = kjson::Parse(ResponseBody(Drive("POST", "/token", "", RefreshBody(kjson::GetStringRef(jTokens, "refresh_token")))));
			CHECK ( IdClaims(jTokens)("amr") == jBoth );

			jTokens = kjson::Parse(ResponseBody(Drive("POST", "/token", "", RefreshBody(kjson::GetStringRef(jTokens, "refresh_token")))));
			CHECK ( IdClaims(jTokens)("amr") == jBoth );
		}

		SECTION("a code from the running session has the methods of its sign-in")
		{
			CookieJar C;
			C.Apply(Drive("POST", "/login", C.Header(), "username=alice&password=secret&methods=pwd%20otp"));

			KString r = Drive("GET", sAuthorizeQuery, C.Header());
			auto jTokens = kjson::Parse(ResponseBody(Drive("POST", "/token", "", CodeBody(URLParam(FirstHeader(r, "Location"), "code")))));
			CHECK ( IdClaims(jTokens)("amr") == jBoth );
		}

		SECTION("no claim amr for a sign-in without methods")
		{
			CookieJar C;
			C.Apply(Drive("GET", sAuthorizeQuery, C.Header()));
			KString r = Drive("POST", "/login", C.Header(), "username=alice&password=secret");

			auto jTokens = kjson::Parse(ResponseBody(Drive("POST", "/token", "", CodeBody(URLParam(FirstHeader(r, "Location"), "code")))));
			auto jClaims = IdClaims(jTokens);
			CHECK       ( jClaims("sub") == "alice" );
			CHECK_FALSE ( jClaims.contains("amr") );
		}
	}
}

//=============================================================================
TEST_CASE("KOpenIDServer key id")
//=============================================================================
{
	// the public key of RFC 7638 section 3.1, with the thumbprint that the RFC gives
	const auto MakeKey = []()
	{
		return KRSAKey(KJSON {
			{ "n", "0vx7agoebGcQSuuPiLJXZptN9nndrQmbXEps2aiAFbWhM78LhWx4cbbfAAtVT86zwu1RK7aPFFxuhDR1L6tSoc_BJECPebWKRXjBZCiFV4n3oknjhMstn64tZ_2W-5JsGY4Hc5n9yBXArwl93lqt7_RN5w6Cf0h4QyQ5v-65YGjQR0_FDW2QvzqY368QQMicAtaSqzs8KJZgnYb9c7d0zgdAZHzu6qMQvRL5hajrn1n91CbOpbISD08qNLyrdkt-bFTWhAI4vMQFh6WeZu0fM4lFd2NcRwr3XPksINHaQ-G_xBniIqbw0Ls1jF44-csFCur-kEgU8awapJzKnqDKgw" },
			{ "e", "AQAB" }
		});
	};

	// the key id that a server with this configuration publishes
	const auto PublishedKid = [&MakeKey](KOpenIDServer::Config cfg)
	{
		cfg.sIssuer = "http://localhost:48999";

		KSession::Config sc;
		sc.sCookieName = "op_session";
		sc.bSecure     = false;

		KOpenIDServer Server(std::move(cfg),
		                     std::make_shared<KSession>(std::make_unique<KSessionMemoryStore>(), sc),
		                     std::make_shared<TestUserStore>(),
		                     std::make_shared<TestClientStore>(),
		                     std::make_shared<TestGrantStore>(),
		                     MakeKey());

		KRESTRoutes Routes;
		Routes.AddRoute({ KHTTPMethod::GET, false, "/jwks", [&Server](KRESTServer& h){ Server.ServeJWKS(h); }});

		KString sResp;
		KInStringStream  iss("GET /jwks HTTP/1.1\r\nHost: localhost\r\nUser-Agent: utest\r\n\r\n");
		KOutStringStream oss(sResp);
		KStream stream(iss, oss);
		KRESTServer::Options Options;
		KRESTServer Srv(stream, "127.0.0.1:48999", url::KProtocol::HTTP, 48999, Routes, Options);
		Srv.Execute();

		KJSON jJWKS = kjson::Parse(ResponseBody(sResp));
		REQUIRE ( jJWKS["keys"].size() == 1 );

		return KString(kjson::GetStringRef(jJWKS["keys"][0], "kid"));
	};

	REQUIRE_FALSE ( MakeKey().empty() );

	SECTION("the default and a chosen key id are published as they are")
	{
		CHECK ( PublishedKid(KOpenIDServer::Config{}) == "key-1" );

		KOpenIDServer::Config cfg;
		cfg.sKid = "my-key";
		CHECK ( PublishedKid(cfg) == "my-key" );
	}

	SECTION("without a key id the thumbprint of the signing key is published")
	{
		KOpenIDServer::Config cfg;
		cfg.sKid.clear();
		CHECK ( PublishedKid(cfg) == "NzbLsXh8uDCcd-6MNwXF4W_7noWXFZAfHkxZsRGC9Xs" );
	}
}

//=============================================================================
TEST_CASE("KOpenIDServer signing key")
//=============================================================================
{
	const KString sIssuer = "https://sso.example";

	// what a server publishes, and the tokens it issues
	struct Issued
	{
		KJSON   jDiscovery;
		KJSON   jJWKS;
		KString sIDToken;
		KString sAccessToken;
		KJSON   jUserInfo;    // the answer of the server to its own access token
	};

	// runs the authorization code flow of test-client with a server that signs with Key
	const auto Issue = [&sIssuer](KOpenIDServer::SigningKey Key, KStringView sKid = "key-1") -> Issued
	{
		KOpenIDServer::Config cfg;
		cfg.sIssuer = sIssuer;
		cfg.sKid    = sKid;

		KSession::Config sc;
		sc.sCookieName = "op_session";
		sc.bSecure     = false;

		auto pClients = std::make_shared<TestClientStore>();
		pClients->sSecretHash = KBCrypt(static_cast<uint16_t>(6)).GenerateHash("test-secret"); // low workload -> fast test

		KOpenIDServer Server(std::move(cfg),
		                     std::make_shared<KSession>(std::make_unique<KSessionMemoryStore>(), sc),
		                     std::make_shared<TestUserStore>(),
		                     pClients,
		                     std::make_shared<TestGrantStore>(),
		                     std::move(Key));

		KRESTRoutes Routes;
		Routes.AddRoute({ KHTTPMethod::GET,  false, "/.well-known/openid-configuration",
			[&Server](KRESTServer& h){ Server.ServeDiscovery(h); }});
		Routes.AddRoute({ KHTTPMethod::GET,  false, "/jwks",      [&Server](KRESTServer& h){ Server.ServeJWKS(h); }});
		Routes.AddRoute({ KHTTPMethod::GET,  false, "/authorize", [&Server](KRESTServer& h){ Server.HandleAuthorize(h); }});
		Routes.AddRoute({ KHTTPMethod::GET,  false, "/userinfo",  [&Server](KRESTServer& h){ Server.HandleUserInfo(h); }});
		Routes.AddRoute({ KHTTPMethod::POST, false, "/token",     [&Server](KRESTServer& h){ Server.HandleToken(h); }, KRESTRoute::WWWFORM });
		// the login of the application: alice signs in
		Routes.AddRoute({ KHTTPMethod::POST, false, "/login", [&Server](KRESTServer& h)
		{
			h.Response.Headers.Set(KHTTPHeader::LOCATION, Server.CompleteLogin(h, "alice"));
			throw KHTTPError(KHTTPError::H302_MOVED_TEMPORARILY, "");
		}, KRESTRoute::WWWFORM });

		Issued Out;
		Out.jDiscovery = kjson::Parse(ResponseBody(DriveRoutes(Routes, "GET", "/.well-known/openid-configuration", "")));
		Out.jJWKS      = kjson::Parse(ResponseBody(DriveRoutes(Routes, "GET", "/jwks", "")));

		KString sVerifier  = KBase64Url::Encode(kGetRandom(32));
		KString sChallenge = KBase64Url::Encode(KSHA256(sVerifier).Digest());

		CookieJar Cookies;
		Cookies.Apply(DriveRoutes(Routes, "GET", kFormat(
			"/authorize?response_type=code&client_id=test-client"
			"&redirect_uri=http://localhost/cb&scope=openid%20profile"
			"&state=the-state&nonce=the-nonce&code_challenge={}&code_challenge_method=S256",
			sChallenge), ""));

		KString sLogin = DriveRoutes(Routes, "POST", "/login", Cookies.Header(), "username=alice");
		KString sCode  = URLParam(FirstHeader(sLogin, "Location"), "code");

		KJSON jTokens = kjson::Parse(ResponseBody(DriveRoutes(Routes, "POST", "/token", "", kFormat(
			"grant_type=authorization_code&code={}&redirect_uri=http://localhost/cb"
			"&code_verifier={}&client_id=test-client&client_secret=test-secret", sCode, sVerifier))));

		Out.sIDToken     = kjson::GetStringRef(jTokens, "id_token");
		Out.sAccessToken = kjson::GetStringRef(jTokens, "access_token");
		Out.jUserInfo    = kjson::Parse(ResponseBody(DriveRoutes(Routes, "GET", "/userinfo", "", "",
		                                                         kFormat("Authorization: Bearer {}\r\n", Out.sAccessToken))));
		return Out;
	};

	// the header of a token, and the size of its signature
	const auto CheckToken = [](KStringView sToken, KStringView sAlgorithm, KStringView sKid, std::size_t iSignatureSize)
	{
		auto Parts = sToken.Split('.');
		REQUIRE ( Parts.size() == 3 );

		KJSON jHeader = kjson::Parse(KBase64Url::Decode(Parts[0]));
		CHECK ( kjson::GetStringRef(jHeader, "alg") == sAlgorithm );
		CHECK ( kjson::GetStringRef(jHeader, "kid") == sKid       );
		CHECK ( KBase64Url::Decode(Parts[2]).size() == iSignatureSize );
	};

	// the server names the algorithm of its key, and a relying party verifies the tokens
	// with the published key
	const auto CheckIssued = [&sIssuer, &CheckToken](const Issued& Out, KStringView sAlgorithm, KStringView sKeyType, std::size_t iSignatureSize)
	{
		INFO ( sAlgorithm );

		const auto& jAlgorithms = Out.jDiscovery["id_token_signing_alg_values_supported"];
		REQUIRE ( jAlgorithms.size() == 1 );
		CHECK   ( jAlgorithms[0] == sAlgorithm );

		REQUIRE ( Out.jJWKS["keys"].size() == 1 );
		const auto& jKey = Out.jJWKS["keys"][0];
		CHECK   ( kjson::GetStringRef(jKey, "kty") == sKeyType   );
		CHECK   ( kjson::GetStringRef(jKey, "alg") == sAlgorithm );
		CHECK   ( kjson::GetStringRef(jKey, "use") == "sig"      );

		const KString& sKid = kjson::GetStringRef(jKey, "kid");
		CheckToken(Out.sIDToken    , sAlgorithm, sKid, iSignatureSize);
		CheckToken(Out.sAccessToken, sAlgorithm, sKid, iSignatureSize);

		// the check of a relying party, as KOpenIDClient and KRESTServer do it
		KOpenIDProviderList Providers;
		Providers.push_back(KOpenIDProvider(KOpenIDKeys(Out.jJWKS), sIssuer));
		REQUIRE ( Providers.front().IsValid() );

		KJWT JWT;
		CHECK ( JWT.Check(Out.sIDToken, Providers)     );
		CHECK ( JWT.GetUser() == "alice"               );
		CHECK ( JWT.Check(Out.sAccessToken, Providers) );
		CHECK ( JWT.GetUser() == "alice"               );

		// the check of the server itself
		CHECK ( kjson::GetStringRef(Out.jUserInfo, "sub") == "alice" );
	};

	SECTION("an RSA key signs RS256")
	{
		auto Out = Issue(KRSAKey(2048));
		CheckIssued(Out, "RS256", "RSA", 256);
	}

	SECTION("an EC key on P-256 signs ES256")
	{
		auto Out = Issue(KECKey(true));
		CheckIssued(Out, "ES256", "EC", 64);
		CHECK ( kjson::GetStringRef(Out.jJWKS["keys"][0], "crv") == "P-256" );
	}

	SECTION("an EC key on P-384 signs ES384")
	{
		auto Out = Issue(KECKey(KECKey::Curve::P384));
		CheckIssued(Out, "ES384", "EC", 96);
		CHECK ( kjson::GetStringRef(Out.jJWKS["keys"][0], "crv") == "P-384" );

		// the tokens of another server with the same issuer and key id do not verify
		auto Other = Issue(KECKey(KECKey::Curve::P384));

		KOpenIDProviderList Providers;
		Providers.push_back(KOpenIDProvider(KOpenIDKeys(Out.jJWKS), sIssuer));

		KJWT JWT;
		CHECK_FALSE ( JWT.Check(Other.sIDToken, Providers) );
	}

	SECTION("an EC key on P-521 signs ES512")
	{
		auto Out = Issue(KECKey(KECKey::Curve::P521));
		CheckIssued(Out, "ES512", "EC", 132);
		CHECK ( kjson::GetStringRef(Out.jJWKS["keys"][0], "crv") == "P-521" );
	}

	SECTION("without a key id the thumbprint of an EC key is published")
	{
		KECKey Key(KECKey::Curve::P384);
		auto sThumbprint = Key.GetJWKThumbprint();
		REQUIRE_FALSE ( sThumbprint.empty() );

		auto Out = Issue(std::move(Key), "");
		CheckIssued(Out, "ES384", "EC", 96);
		CHECK ( kjson::GetStringRef(Out.jJWKS["keys"][0], "kid") == sThumbprint );
	}

	SECTION("a signing key from a PEM string")
	{
		KOpenIDServer::SigningKey Key;
		CHECK ( Key.empty() );

		CHECK ( Key.CreateFromPEM(KECKey(KECKey::Curve::P384).GetPEM(true)) );
		CHECK ( Key.GetJWSAlgorithm() == "ES384" );

		CHECK ( Key.CreateFromPEM(KECKey(KECKey::Curve::P521).GetPEM(true)) );
		CHECK ( Key.GetJWSAlgorithm() == "ES512" );

		CHECK ( Key.CreateFromPEM(KECKey(true).GetPEM(true)) );
		CHECK ( Key.GetJWSAlgorithm() == "ES256" );

		KRSAKey RSAKey(2048);
		CHECK ( Key.CreateFromPEM(RSAKey.GetPEM(true)) );
		CHECK ( Key.GetJWSAlgorithm() == "RS256" );
		CHECK_FALSE ( Key.empty() );

		// a public key signs nothing
		CHECK_FALSE ( Key.CreateFromPEM(RSAKey.GetPEM(false)) );
		CHECK       ( Key.empty() );
		CHECK_FALSE ( Key.CreateFromPEM(KECKey(true).GetPEM(false)) );
		CHECK       ( Key.empty() );

		// a private key on the curve secp256k1, which is neither an RSA key nor on a curve of KECKey
		constexpr KStringView sSecp256k1 = R"(-----BEGIN PRIVATE KEY-----
MIGEAgEAMBAGByqGSM49AgEGBSuBBAAKBG0wawIBAQQgaIQNz8fkwy2axi07w+Pb
psjV9qo2fg9LuXygTpQjOnmhRANCAATbMTrXjjK0E05DdMXOsn7ZsCYAr0mT/yHR
li2fkQbpC8XtJUDOahJeLv2WMqVHB9mdGm9WJKlamMdtMjPwcbo8
-----END PRIVATE KEY-----
)";

		CHECK_FALSE ( Key.CreateFromPEM(sSecp256k1) );
		CHECK       ( Key.empty() );

		CHECK_FALSE ( Key.CreateFromPEM("no key") );
		CHECK       ( Key.empty() );
	}
}
