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
 // |/|   OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR          |\|
 // |\|   OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR        |\|
 // |/|   OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE         |/|
 // |\|   SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.            |\|
 // |/|                                                                     |/|
 // |/+---------------------------------------------------------------------+/|
 // |\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/ |
 // +-------------------------------------------------------------------------+
 //
 */

#include <dekaf2/crypto/auth/kopenidserver.h>

#include <dekaf2/crypto/auth/kopenid.h>          // KOpenIDKeys (verify our own access token)
#include <dekaf2/crypto/auth/kpasswordhash.h>    // KPasswordHash (client secret)
#include <dekaf2/crypto/rsa/krsasign.h>          // KRSASign (RS256)
#include <dekaf2/crypto/ec/kecsign.h>            // KECSign (ES256, ES384, ES512)
#include <dekaf2/crypto/hash/kmessagedigest.h>   // KSHA256 (PKCE)
#include <dekaf2/crypto/encoding/kbase64.h>      // KBase64Url
#include <dekaf2/crypto/random/krandom.h>        // kGetRandom
#include <dekaf2/web/url/kurl.h>                 // KURL
#include <dekaf2/web/url/kurlencode.h>           // kUrlDecode for Basic credentials
#include <dekaf2/http/protocol/khttp_header.h>   // KHTTPHeader, BasicAuthParms
#include <dekaf2/http/server/khttperror.h>       // KHTTPError
#include <dekaf2/rest/framework/krestserver.h>   // KRESTServer
#include <dekaf2/core/format/kformat.h>          // kFormat
#include <dekaf2/core/logging/klog.h>            // kDebug
#include <openssl/evp.h>                         // EVP_PKEY_base_id

DEKAF2_NAMESPACE_BEGIN

//-----------------------------------------------------------------------------
bool KOpenIDServer::SigningKey::CreateFromPEM(KStringView sPEM, KStringViewZ sPassword)
//-----------------------------------------------------------------------------
{
	m_RSAKey.clear();

	// KECKey refuses every key that is no EC key on one of its curves
	if (m_ECKey.CreateFromPEM(sPEM, sPassword) && m_ECKey.IsPrivateKey())
	{
		return true;
	}

	m_ECKey.clear();

	// KRSAKey loads keys of any type
	if (m_RSAKey.Create(sPEM, sPassword)
	    && m_RSAKey.IsPrivateKey()
	    && ::EVP_PKEY_base_id(m_RSAKey.GetEVPPKey()) == EVP_PKEY_RSA)
	{
		return true;
	}

	m_RSAKey.clear();

	return false;

} // CreateFromPEM

//-----------------------------------------------------------------------------
KStringView KOpenIDServer::SigningKey::GetJWSAlgorithm() const
//-----------------------------------------------------------------------------
{
	if (!m_ECKey.empty())
	{
		return m_ECKey.GetJWSAlgorithm();
	}

	return "RS256";

} // GetJWSAlgorithm

//-----------------------------------------------------------------------------
KString KOpenIDServer::SigningKey::GetJWKThumbprint() const
//-----------------------------------------------------------------------------
{
	if (!m_ECKey.empty())
	{
		return m_ECKey.GetJWKThumbprint();
	}

	return m_RSAKey.GetJWKThumbprint();

} // GetJWKThumbprint

//-----------------------------------------------------------------------------
KJSON KOpenIDServer::SigningKey::GetPublicJWK(KStringView sKid) const
//-----------------------------------------------------------------------------
{
	if (!m_ECKey.empty())
	{
		return m_ECKey.GetPublicJWK(sKid);
	}

	return m_RSAKey.GetPublicJWK(sKid, "RS256");

} // GetPublicJWK

//-----------------------------------------------------------------------------
KString KOpenIDServer::SigningKey::Sign(KStringView sData) const
//-----------------------------------------------------------------------------
{
	if (!m_ECKey.empty())
	{
		return KECSign().Sign(m_ECKey, sData);
	}

	return KRSASign(KRSASign::SHA256, sData).Sign(m_RSAKey);

} // Sign

//-----------------------------------------------------------------------------
KOpenIDServer::KOpenIDServer(Config config,
                             std::shared_ptr<KSession>    LoginSession,
                             std::shared_ptr<UserStore>   Users,
                             std::shared_ptr<ClientStore> Clients,
                             std::shared_ptr<GrantStore>  Grants,
                             SigningKey                   Key)
//-----------------------------------------------------------------------------
: m_Config       (std::move(config))
, m_LoginSession (std::move(LoginSession))
, m_Users        (std::move(Users))
, m_Clients      (std::move(Clients))
, m_Grants       (std::move(Grants))
, m_SigningKey   (std::move(Key))
, m_PublicJWK    (m_SigningKey.GetPublicJWK(m_Config.sKid))
{
	if (m_Config.sKid.empty())
	{
		// no key id was chosen: the thumbprint of the key is one that changes with it
		m_Config.sKid = m_SigningKey.GetJWKThumbprint();
		m_PublicJWK   = m_SigningKey.GetPublicJWK(m_Config.sKid);
	}

} // ctor

//-----------------------------------------------------------------------------
void KOpenIDServer::Redirect(KRESTServer& HTTP, KStringView sURL)
//-----------------------------------------------------------------------------
{
	HTTP.Response.Headers.Set(KHTTPHeader::LOCATION, sURL);
	throw KHTTPError(KHTTPError::H302_MOVED_TEMPORARILY, "");

} // Redirect

//-----------------------------------------------------------------------------
void KOpenIDServer::ServeDiscovery(KRESTServer& HTTP)
//-----------------------------------------------------------------------------
{
	KJSON Scopes = KJSON::array();
	for (const auto& sScope : m_Config.Scopes)
	{
		Scopes.push_back(sScope);
	}

	HTTP.json.tx = {
		{ "issuer",                                 m_Config.sIssuer                           },
		{ "authorization_endpoint",                 m_Config.sIssuer + m_Config.sAuthorizePath },
		{ "token_endpoint",                         m_Config.sIssuer + m_Config.sTokenPath     },
		{ "userinfo_endpoint",                      m_Config.sIssuer + m_Config.sUserInfoPath  },
		{ "jwks_uri",                               m_Config.sIssuer + m_Config.sJWKSPath      },
		{ "end_session_endpoint",                   m_Config.sIssuer + m_Config.sLogoutPath    },
		{ "response_types_supported",               KJSON::array({ "code"                                }) },
		{ "grant_types_supported",                  KJSON::array({ "authorization_code", "refresh_token" }) },
		{ "subject_types_supported",                KJSON::array({ "public"                              }) },
		{ "id_token_signing_alg_values_supported",  KJSON::array({ KString(m_SigningKey.GetJWSAlgorithm()) }) },
		{ "token_endpoint_auth_methods_supported",  KJSON::array({ "client_secret_post", "client_secret_basic", "none" }) },
		{ "code_challenge_methods_supported",       KJSON::array({ "S256"                                }) },
		{ "scopes_supported",                       std::move(Scopes)                                       }
	};

} // ServeDiscovery

//-----------------------------------------------------------------------------
void KOpenIDServer::ServeJWKS(KRESTServer& HTTP)
//-----------------------------------------------------------------------------
{
	KJSON JWKS;
	JWKS["keys"] = KJSON::array();
	JWKS["keys"].push_back(m_PublicJWK);
	HTTP.json.tx = std::move(JWKS);

} // ServeJWKS

//-----------------------------------------------------------------------------
bool KOpenIDServer::CurrentSession(KRESTServer& HTTP, KSession::Record& Out)
//-----------------------------------------------------------------------------
{
	KStringView sToken = HTTP.GetCookie(m_LoginSession->GetCookieName());
	if (sToken.empty())
	{
		return false;
	}

	return m_LoginSession->Validate(sToken, &Out);

} // CurrentSession

//-----------------------------------------------------------------------------
KString KOpenIDServer::LoggedInUser(KRESTServer& HTTP)
//-----------------------------------------------------------------------------
{
	KSession::Record Record;
	if (!CurrentSession(HTTP, Record))
	{
		return {};
	}

	return Record.sUsername;

} // LoggedInUser

//-----------------------------------------------------------------------------
bool KOpenIDServer::ValidateClientRequest(AuthRequest& Req, KString& sError)
//-----------------------------------------------------------------------------
{
	if (Req.sClientID.empty())
	{
		sError = "missing client_id";
		return false;
	}

	ClientStore::Client Client;
	if (!m_Clients->Lookup(Req.sClientID, Client))
	{
		sError = "unknown client";
		return false;
	}

	// exact redirect_uri match against the registered allow-list (no open redirect)
	bool bRedirectOK = false;
	for (const auto& sURI : Client.RedirectURIs)
	{
		if (sURI == Req.sRedirectURI)
		{
			bRedirectOK = true;
			break;
		}
	}
	if (!bRedirectOK)
	{
		sError = "redirect_uri not registered";
		return false;
	}

	// a PKCE challenge must be present (the S256 method is checked at /authorize)
	if (Req.sCodeChallenge.empty())
	{
		sError = "PKCE with code_challenge_method=S256 is required";
		return false;
	}

	// the requested scope must contain 'openid' and be a subset of the client's allowed scopes
	bool bHasOpenID = false;
	for (auto sReq : Req.sScope.Split(' '))
	{
		if (sReq == "openid")
		{
			bHasOpenID = true;
		}

		bool bAllowed = false;
		for (const auto& sAllowed : Client.Scopes)
		{
			if (sAllowed == sReq)
			{
				bAllowed = true;
				break;
			}
		}

		if (!bAllowed)
		{
			sError = kFormat("scope not allowed for this client: {}", sReq);
			return false;
		}
	}
	if (!bHasOpenID)
	{
		sError = "scope must include 'openid'";
		return false;
	}

	// snapshot the client's re-auth policy (used by HandleAuthorize)
	Req.bClientForceLogin = Client.bForceLogin;
	Req.ClientMaxAuthAge  = Client.MaxAuthAge;
	return true;

} // ValidateClientRequest

//-----------------------------------------------------------------------------
KOpenIDServer::AuthRequest KOpenIDServer::ParseAuthRequest(KRESTServer& HTTP, KString& sError)
//-----------------------------------------------------------------------------
{
	AuthRequest Req;

	const auto& Q = HTTP.GetQueryParms();
	KStringView sResponseType = Q["response_type"];
	KStringView sMethod       = Q["code_challenge_method"];
	Req.sClientID      = Q["client_id"];
	Req.sRedirectURI   = Q["redirect_uri"];
	Req.sScope         = Q["scope"];
	Req.sState         = Q["state"];
	Req.sNonce         = Q["nonce"];
	Req.sCodeChallenge = Q["code_challenge"];

	if (sResponseType != "code")
	{
		sError = "unsupported response_type (only 'code')";
		return Req;
	}

	// the PKCE *method* can only be checked here on the live query (it is not part
	// of the parked request); the challenge presence + client/redirect/scope checks
	// live in ValidateClientRequest, which runs again on the login-resume path.
	if (sMethod != "S256")
	{
		sError = "PKCE with code_challenge_method=S256 is required";
		return Req;
	}

	if (!ValidateClientRequest(Req, sError))
	{
		return Req;
	}

	// authentication-freshness inputs from the live query (direct /authorize only)
	Req.sPrompt = Q["prompt"];
	KStringView sMaxAge = Q["max_age"];
	if (!sMaxAge.empty())
	{
		Req.iMaxAgeSeconds = sMaxAge.Int64();
		if (Req.iMaxAgeSeconds < 0) Req.iMaxAgeSeconds = 0; // junk / negative -> "must have authenticated now"
	}

	Req.bValid = true;
	return Req;

} // ParseAuthRequest

//-----------------------------------------------------------------------------
KURL KOpenIDServer::IssueCodeAndRedirectURL(KRESTServer& HTTP, const AuthRequest& Req, KStringView sSubject, KUnixTime tAuthTime,
                                            const std::vector<KString>& Methods)
//-----------------------------------------------------------------------------
{
	// per-client access control: the application decides whether this user may
	// use this client. A denial still redirects back to the client (per OIDC),
	// but with error=access_denied instead of a code.
	KJSON jClientClaims;
	if (!m_Users->AuthorizeClientAccess(sSubject, Req.sClientID, jClientClaims))
	{
		kDebug(1, "user '{}' is not authorized for client '{}'", sSubject, Req.sClientID);
		if (m_Config.AuditHook) m_Config.AuditHook(HTTP, "sso.code", sSubject, Req.sClientID, false);
		KURL URL(Req.sRedirectURI);
		URL.Query->Set("error", "access_denied");
		if (!Req.sState.empty())
		{
			URL.Query->Set("state", Req.sState);
		}
		return URL;
	}

	GrantStore::Code Code;
	Code.sCode          = KBase64Url::Encode(kGetRandom(32));
	Code.sClientID      = Req.sClientID;
	Code.sRedirectURI   = Req.sRedirectURI;
	Code.sCodeChallenge = Req.sCodeChallenge;
	Code.sNonce         = Req.sNonce;
	Code.sScope         = Req.sScope;
	Code.sSubject       = sSubject;
	Code.tAuthTime      = tAuthTime; // the real authentication time, not "now" (see caller)
	Code.Methods        = Methods;
	Code.tExpiry        = KUnixTime::now() + m_Config.AuthCodeTTL;

	if (!m_Grants->SaveCode(Code))
	{
		return {}; // empty KURL signals failure
	}

	// the redirect_uri is echoed back exactly as registered, with the freshly
	// issued code (and the client's state) appended as query parameters - KURL
	// handles correct encoding and a redirect_uri that already carries a query.
	// Serialization to a string happens at the call site (the Location header).
	KURL URL(Req.sRedirectURI);
	URL.Query->Set("code", Code.sCode);
	if (!Req.sState.empty())
	{
		URL.Query->Set("state", Req.sState);
	}
	if (m_Config.AuditHook) m_Config.AuditHook(HTTP, "sso.code", sSubject, Req.sClientID, true);
	return URL;

} // IssueCodeAndRedirectURL

//-----------------------------------------------------------------------------
void KOpenIDServer::SetPendingCookie(KRESTServer& HTTP, const AuthRequest& Req)
//-----------------------------------------------------------------------------
{
	// Park the already-validated request SERVER-SIDE and hand the browser only an
	// unguessable random handle. The browser therefore carries no client-supplied
	// request data, so a planted/tossed cookie can neither forge nor tamper with a
	// pending authorize (the worst it can do is name a handle that does not exist).
	KString sHandle = KBase64Url::Encode(kGetRandom(32));

	PendingAuth P;
	P.sClientID      = Req.sClientID;
	P.sRedirectURI   = Req.sRedirectURI;
	P.sScope         = Req.sScope;
	P.sState         = Req.sState;
	P.sNonce         = Req.sNonce;
	P.sCodeChallenge = Req.sCodeChallenge;
	P.tExpiry        = KUnixTime::now() + m_Config.PendingAuthTTL;
	P.bStepUp        = Req.bStepUp;

	{
		auto Store = m_PendingAuth.unique();

		// Bound the store against an unauthenticated /authorize flood. The common path
		// (below the cap) is a cheap O(1) insert - we only pay for an O(N) sweep of
		// expired entries once the map reaches the cap, so a burst is amortized, not
		// O(N^2) per park. If the sweep does not get us back under the cap (all entries
		// still live), evict the one nearest expiry to make room.
		if (m_Config.MaxPendingAuth != 0 && Store->size() >= m_Config.MaxPendingAuth)
		{
			auto tNow = KUnixTime::now();
			for (auto it = Store->begin(); it != Store->end(); )
			{
				if (it->second.tExpiry < tNow) it = Store->erase(it);
				else                           ++it;
			}
			if (Store->size() >= m_Config.MaxPendingAuth)
			{
				auto oldest = Store->begin();
				for (auto it = Store->begin(); it != Store->end(); ++it)
				{
					if (it->second.tExpiry < oldest->second.tExpiry) oldest = it;
				}
				if (oldest != Store->end()) Store->erase(oldest);
			}
		}

		(*Store)[sHandle] = std::move(P);
	}

	KStringView sSecure = m_Config.bSecureCookies ? " Secure;" : "";
	HTTP.Response.Headers.Add(KHTTPHeader::SET_COOKIE,
		kFormat("{}={}; HttpOnly;{} SameSite=Lax; Path=/; Max-Age={}",
		        PendingCookieName(), sHandle, sSecure, m_Config.PendingAuthTTL.seconds().count()));

} // SetPendingCookie

//-----------------------------------------------------------------------------
KOpenIDServer::AuthRequest KOpenIDServer::ReadPendingCookie(KRESTServer& HTTP)
//-----------------------------------------------------------------------------
{
	// non-destructive, read-only lookup under a SHARED lock: PendingClientID() reads it
	// to render the access-denied interstitial without consuming it. An expired entry
	// is reported as absent here (not erased) - the consume point is TakePendingCookie,
	// and stale entries are reaped by SetPendingCookie's cap-triggered sweep.
	AuthRequest Req;

	KStringView sHandle = HTTP.GetCookie(PendingCookieName());
	if (sHandle.empty())
	{
		return Req;
	}

	auto Store = m_PendingAuth.shared();
	auto it = Store->find(KString(sHandle));
	if (it == Store->end() || it->second.tExpiry < KUnixTime::now())
	{
		return Req;
	}

	const auto& P      = it->second;
	Req.sClientID      = P.sClientID;
	Req.sRedirectURI   = P.sRedirectURI;
	Req.sScope         = P.sScope;
	Req.sState         = P.sState;
	Req.sNonce         = P.sNonce;
	Req.sCodeChallenge = P.sCodeChallenge;
	Req.bStepUp        = P.bStepUp;
	// the stored request was validated at /authorize; the consume path re-validates it
	// before issuing a code (so a client de-registered meanwhile is still caught)
	Req.bValid         = true;
	return Req;

} // ReadPendingCookie

//-----------------------------------------------------------------------------
void KOpenIDServer::MarkPendingStepUp(KRESTServer& HTTP)
//-----------------------------------------------------------------------------
{
	KStringView sHandle = HTTP.GetCookie(PendingCookieName());

	if (sHandle.empty())
	{
		return;
	}

	auto Store = m_PendingAuth.unique();
	auto it    = Store->find(KString(sHandle));

	if (it != Store->end())
	{
		it->second.bStepUp = true;
	}

} // MarkPendingStepUp

//-----------------------------------------------------------------------------
KOpenIDServer::AuthRequest KOpenIDServer::TakePendingCookie(KRESTServer& HTTP)
//-----------------------------------------------------------------------------
{
	// atomically find+copy+erase the parked request under a single write lock, so two
	// concurrent resumes carrying the same handle cannot both read it live and each
	// mint a code (mirrors the atomic TakeCode/TakeRefresh). The entry is consumed
	// (erased) whether it was still valid or already expired.
	AuthRequest Req;

	KStringView sHandle = HTTP.GetCookie(PendingCookieName());
	if (!sHandle.empty())
	{
		auto Store = m_PendingAuth.unique();
		auto it = Store->find(KString(sHandle));
		if (it != Store->end())
		{
			if (it->second.tExpiry >= KUnixTime::now())
			{
				const auto& P      = it->second;
				Req.sClientID      = P.sClientID;
				Req.sRedirectURI   = P.sRedirectURI;
				Req.sScope         = P.sScope;
				Req.sState         = P.sState;
				Req.sNonce         = P.sNonce;
				Req.sCodeChallenge = P.sCodeChallenge;
				Req.bValid         = true;
			}
			Store->erase(it);
		}
	}

	// tell the browser to drop the handle cookie
	KStringView sSecure = m_Config.bSecureCookies ? " Secure;" : "";
	HTTP.Response.Headers.Add(KHTTPHeader::SET_COOKIE,
		kFormat("{}=; HttpOnly;{} SameSite=Lax; Path=/; Max-Age=0", PendingCookieName(), sSecure));

	return Req;

} // TakePendingCookie

//-----------------------------------------------------------------------------
KURL KOpenIDServer::ErrorRedirectURL(const AuthRequest& Req, KStringView sError)
//-----------------------------------------------------------------------------
{
	KURL URL(Req.sRedirectURI);
	URL.Query->Set("error", sError);
	if (!Req.sState.empty())
	{
		URL.Query->Set("state", Req.sState);
	}
	return URL;

} // ErrorRedirectURL

//-----------------------------------------------------------------------------
void KOpenIDServer::HandleAuthorize(KRESTServer& HTTP)
//-----------------------------------------------------------------------------
{
	KString sError;
	AuthRequest Req = ParseAuthRequest(HTTP, sError);

	if (!Req.bValid)
	{
		kDebug(1, "authorize rejected: {}", sError);
		throw KHTTPError(KHTTPError::H4xx_BADREQUEST, kFormat("invalid authorization request: {}", sError));
	}

	// OIDC 'prompt': we honor 'none' (never show UI) and 'login' (force re-auth).
	bool bPromptNone  = false;
	bool bPromptLogin = false;
	for (auto sToken : Req.sPrompt.Split(' '))
	{
		if      (sToken == "none")  bPromptNone  = true;
		else if (sToken == "login") bPromptLogin = true;
	}

	KSession::Record Session;
	bool bHaveSession = CurrentSession(HTTP, Session);

	// decide whether an interactive (re-)authentication is required. The session's
	// tCreated is its authentication time; the four triggers are the RP's
	// prompt=login and max_age, and the client's bForceLogin and MaxAuthAge policy.
	bool bMustReauth = false;
	if (bHaveSession)
	{
		const KDuration Age = KUnixTime::now() - Session.tCreated;

		if      (bPromptLogin)                                                              bMustReauth = true;
		else if (Req.bClientForceLogin)                                                     bMustReauth = true;
		else if (Req.iMaxAgeSeconds >= 0 && Age > chrono::seconds(Req.iMaxAgeSeconds))      bMustReauth = true;
		else if (!Req.ClientMaxAuthAge.IsZero() && Age > Req.ClientMaxAuthAge)              bMustReauth = true;

		// a session that needs no new sign-in may still have shown less than the
		// client asks for
		if (!bMustReauth && !m_Users->AcceptAuthentication(Session.sUsername, Req.sClientID, GetAuthenticationMethods(Session)))
		{
			Req.bStepUp = true;
		}
	}

	if (!bHaveSession || bMustReauth || Req.bStepUp)
	{
		if (bPromptNone)
		{
			// the RP forbade any interaction, but we would have to prompt: per OIDC,
			// hand the error back to the client instead of showing the login screen.
			kDebug(1, "authorize: prompt=none but {} for client '{}'",
			       !bHaveSession ? "no active session"
			       : Req.bStepUp ? "a stronger sign-in required"
			       :               "re-authentication required", Req.sClientID);
			Redirect(HTTP, ErrorRedirectURL(Req, "login_required").Serialize());
			return;
		}

		// stash the validated request and send the browser to the login screen.
		// (A forced re-auth over a live session lands here too: the fresh login
		// in CompleteLogin mints a new session, advancing the authentication time.)
		SetPendingCookie(HTTP, Req);
		Redirect(HTTP, m_Config.sLoginPath);
		return;
	}

	// authenticated and fresh enough — but is this user authorized for this client?
	// A *silently-resolved* SSO session that is denied must NOT dead-end with
	// access_denied (the user never got a chance to pick the right account): stash
	// the request and send the browser to the access-denied screen, where the app
	// offers to sign in as a different (authorized) account or to return to the
	// client. A denial AFTER an interactive login happens in CompleteLogin and
	// still returns access_denied, so this cannot loop. prompt=none forbids any
	// interaction, so there the spec error goes straight back to the client.
	{
		KJSON jClaims;
		if (!m_Users->AuthorizeClientAccess(Session.sUsername, Req.sClientID, jClaims))
		{
			// (a grant here is reported by IssueCodeAndRedirectURL right below)
			if (m_Config.AuditHook) m_Config.AuditHook(HTTP, "sso.code", Session.sUsername, Req.sClientID, false);
			if (bPromptNone)
			{
				Redirect(HTTP, ErrorRedirectURL(Req, "access_denied").Serialize());
				return;
			}
			kDebug(1, "authorize: user '{}' not authorized for client '{}' on a live session -> access-denied screen",
			       Session.sUsername, Req.sClientID);
			SetPendingCookie(HTTP, Req);
			Redirect(HTTP, m_Config.sAccessDeniedPath);
			return;
		}
	}

	// authorized: issue the code and bounce back to the client. This is the silent
	// SSO path (no re-auth happened), so the authentication time is the session's
	// creation time, NOT now - otherwise auth_time would falsely read as "just now".
	KURL RedirectURL = IssueCodeAndRedirectURL(HTTP, Req, Session.sUsername, Session.tCreated, GetAuthenticationMethods(Session));
	if (RedirectURL.empty())
	{
		throw KHTTPError(KHTTPError::H5xx_ERROR, "could not issue authorization code");
	}
	Redirect(HTTP, RedirectURL.Serialize());

} // HandleAuthorize

//-----------------------------------------------------------------------------
bool KOpenIDServer::VerifyPassword(KStringView sUsername, KStringView sPassword)
//-----------------------------------------------------------------------------
{
	return m_Users->VerifyPassword(sUsername, sPassword);

} // VerifyPassword

//-----------------------------------------------------------------------------
KString KOpenIDServer::CompleteLogin(KRESTServer& HTTP, KStringView sUsername, const std::vector<KString>& Methods)
//-----------------------------------------------------------------------------
{
	// a session that is already present (re-authentication, or a login while signed
	// in) is superseded - end it, so its cookie value is no more usable anywhere
	KStringView sOld = HTTP.GetCookie(m_LoginSession->GetCookieName());
	if (!sOld.empty())
	{
		m_LoginSession->Logout(sOld);
	}

	// the session keeps how the user signed in, see GetAuthenticationMethods()
	KString sExtra;

	if (!Methods.empty())
	{
		KJSON jMethods = KJSON::array();

		for (const auto& sMethod : Methods)
		{
			jMethods.push_back(sMethod);
		}

		sExtra = KJSON{{ "amr", std::move(jMethods) }}.dump();
	}

	// establish the OP login session for the (already authenticated) user
	KString sToken = m_LoginSession->CreateTrustedSession(
		sUsername, HTTP.GetRemoteIP(), HTTP.Request.Headers[KHTTPHeader::USER_AGENT], sExtra);

	if (sToken.empty())
	{
		return {};
	}

	HTTP.Response.Headers.Add(KHTTPHeader::SET_COOKIE, m_LoginSession->SerializeSetCookie(sToken));

	// A pending authorize whose client asks for more than this sign-in stays
	// parked. The user has a session now, so the request waits for the rest only.
	AuthRequest Pending = ReadPendingCookie(HTTP);

	if (Pending.bValid && !m_Users->AcceptAuthentication(sUsername, Pending.sClientID, Methods))
	{
		kDebug(1, "the sign-in of '{}' is not enough for client '{}'", sUsername, Pending.sClientID);
		MarkPendingStepUp(HTTP);
		return m_Config.sLoginPath;
	}

	// resume a pending authorize, if any (atomically consume it)
	AuthRequest Req = TakePendingCookie(HTTP);

	// Re-validate before issuing a code, even though the parked request was already
	// validated at /authorize: this enforces the redirect_uri allow-list / PKCE /
	// scope on the resume path too (defense in depth, and it catches a client that
	// was de-registered or reconfigured between /authorize and the login).
	KString sError;
	if (Req.bValid && ValidateClientRequest(Req, sError))
	{
		// fresh interactive login just happened, so the authentication time is now
		KURL RedirectURL = IssueCodeAndRedirectURL(HTTP, Req, sUsername, KUnixTime::now(), Methods);
		if (!RedirectURL.empty())
		{
			return RedirectURL.Serialize();
		}
	}
	else if (Req.bValid)
	{
		kDebug(1, "pending authorize failed re-validation on login resume: {}", sError);
	}

	return m_Config.sPostLoginRedirect;

} // CompleteLogin

//-----------------------------------------------------------------------------
std::vector<KString> KOpenIDServer::GetAuthenticationMethods(const KSession::Record& Session)
//-----------------------------------------------------------------------------
{
	std::vector<KString> Methods;

	if (Session.sExtra.empty())
	{
		return Methods;
	}

	auto jExtra = kjson::Parse(Session.sExtra);

	for (const auto& jMethod : jExtra("amr").Array())
	{
		if (jMethod.is_string())
		{
			Methods.push_back(jMethod.String());
		}
	}

	return Methods;

} // GetAuthenticationMethods

//-----------------------------------------------------------------------------
KString KOpenIDServer::PendingClientID(KRESTServer& HTTP)
//-----------------------------------------------------------------------------
{
	return ReadPendingCookie(HTTP).sClientID;

} // PendingClientID

//-----------------------------------------------------------------------------
bool KOpenIDServer::IsStepUpPending(KRESTServer& HTTP)
//-----------------------------------------------------------------------------
{
	return ReadPendingCookie(HTTP).bStepUp;

} // IsStepUpPending

//-----------------------------------------------------------------------------
KString KOpenIDServer::DeclineAccess(KRESTServer& HTTP)
//-----------------------------------------------------------------------------
{
	AuthRequest Req = TakePendingCookie(HTTP);

	if (!Req.bValid)
	{
		return {};
	}

	return ErrorRedirectURL(Req, "access_denied").Serialize();

} // DeclineAccess

//-----------------------------------------------------------------------------
std::size_t KOpenIDServer::RevokeSubject(KStringView sSubject)
//-----------------------------------------------------------------------------
{
	m_Grants->RevokeSubject(sSubject);

	return m_LoginSession->LogoutAllFor(sSubject);

} // RevokeSubject

//-----------------------------------------------------------------------------
KString KOpenIDServer::SignJWT(const KJSON& Payload) const
//-----------------------------------------------------------------------------
{
	KJSON Header = { { "alg", KString(m_SigningKey.GetJWSAlgorithm()) }, { "kid", m_Config.sKid }, { "typ", "JWT" } };

	KString sInput = KBase64Url::Encode(Header.dump());
	sInput += '.';
	sInput += KBase64Url::Encode(Payload.dump());

	KString sSig = m_SigningKey.Sign(sInput);

	KString sJWT = sInput;
	sJWT += '.';
	sJWT += KBase64Url::Encode(sSig);
	return sJWT;

} // SignJWT

namespace {

//-----------------------------------------------------------------------------
/// OIDC Core 5.4: the standard scope that governs the release of a given claim.
/// Returns 'p'rofile, 'e'mail, 'h' (phone) or 'a'ddress, or 0 if the claim is not
/// governed by a standard scope (then it is application-defined and passed through).
char ScopeGroupOfClaim(KStringView sClaim)
//-----------------------------------------------------------------------------
{
	switch (sClaim.Hash())
	{
		case "email"_hash:
		case "email_verified"_hash:
			return 'e';

		case "phone_number"_hash:
		case "phone_number_verified"_hash:
			return 'h';

		case "address"_hash:
			return 'a';

		case "name"_hash:
		case "family_name"_hash:
		case "given_name"_hash:
		case "middle_name"_hash:
		case "nickname"_hash:
		case "preferred_username"_hash:
		case "profile"_hash:
		case "picture"_hash:
		case "website"_hash:
		case "gender"_hash:
		case "birthdate"_hash:
		case "zoneinfo"_hash:
		case "locale"_hash:
		case "updated_at"_hash:
			return 'p';

		default:
			return 0;
	}
}

//-----------------------------------------------------------------------------
/// Return only those identity claims that the granted scope authorizes (OIDC Core
/// 5.4). "sub" is always kept; a claim not governed by a standard scope is passed
/// through (the UserStore deliberately returned it). This is what stops e.g.
/// name/email from leaking into a token whose scope did not include profile/email.
KJSON FilterClaimsByScope(const KJSON& Claims, KStringView sScope)
//-----------------------------------------------------------------------------
{
	KJSON Out = KJSON::object();
	if (!Claims.is_object()) return Out;

	bool bProfile = false, bEmail = false, bPhone = false, bAddress = false;
	for (auto sTok : sScope.Split(' '))
	{
		switch (sTok.Hash())
		{
			case "profile"_hash:
				bProfile = true;
				break;

			case "email"_hash:
				bEmail   = true;
				break;

			case "phone"_hash:
				bPhone   = true;
				break;

			case "address"_hash:
				bAddress = true;
				break;

			default:
				break;
		}
	}

	for (auto it = Claims.begin(); it != Claims.end(); ++it)
	{
		KStringView sKey = it.key();
		if (sKey == "sub") { Out[it.key()] = it.value(); continue; }

		char chGroup = ScopeGroupOfClaim(sKey);
		const bool bAllowed = (chGroup == 0)                          // app-defined: pass through
		                   || (chGroup == 'p' && bProfile)
		                   || (chGroup == 'e' && bEmail)
		                   || (chGroup == 'h' && bPhone)
		                   || (chGroup == 'a' && bAddress);
		if (bAllowed) Out[it.key()] = it.value();
	}
	return Out;

} // FilterClaimsByScope

} // anonymous namespace

//-----------------------------------------------------------------------------
KJSON KOpenIDServer::IssueTokens(KStringView sSubject, KStringView sClientID,
                                 KStringView sScope,   KStringView sNonce,
                                 KUnixTime tAuthTime,  const std::vector<KString>& Methods,
                                 const KJSON& jClientClaims,
                                 KStringView sFamily,  KUnixTime tAbsoluteExpiry,
                                 KDuration ClientAccessTTL)
//-----------------------------------------------------------------------------
{
	KUnixTime tNow = KUnixTime::now();

	// the access token lifetime of the client, or the general one
	auto AccessTTL = ClientAccessTTL.IsZero() ? m_Config.AccessTTL : ClientAccessTTL;

	// --- id_token: the user's profile claims, gated by the granted scope, then the
	// core claims. Scope gating (OIDC Core 5.4) keeps e.g. email out of a token whose
	// scope did not include 'email'. (The requested scope is already constrained to
	// the client's registered scopes at /authorize.) ---
	KJSON idClaims;
	KJSON UserClaims;
	if (m_Users->GetClaims(sSubject, UserClaims) && UserClaims.is_object())
	{
		idClaims = FilterClaimsByScope(UserClaims, sScope);
	}
	// merge the per-client claims (e.g. "roles") supplied by AuthorizeClientAccess
	if (jClientClaims.is_object())
	{
		for (auto it = jClientClaims.begin(); it != jClientClaims.end(); ++it)
		{
			idClaims[it.key()] = it.value();
		}
	}
	idClaims["iss"]       = m_Config.sIssuer;
	idClaims["sub"]       = sSubject;
	idClaims["aud"]       = sClientID;
	idClaims["token_use"] = "id";   // lets /userinfo tell id_tokens from access_tokens
	idClaims["iat"]       = tNow.to_time_t();
	idClaims["exp"]       = (tNow + m_Config.IdTokenTTL).to_time_t();
	idClaims["auth_time"] = tAuthTime.to_time_t();

	if (!Methods.empty())
	{
		// how the user signed in (OIDC Core 2), unchanged by a refresh
		auto& jMethods = idClaims["amr"] = KJSON::array();

		for (const auto& sMethod : Methods)
		{
			jMethods.push_back(sMethod);
		}
	}

	if (!sNonce.empty())
	{
		idClaims["nonce"] = sNonce;
	}

	KString sIdToken = SignJWT(idClaims);

	// --- access_token: a self-validating JWT. "aud" now identifies the client the
	// token was minted for, so a resource server can bind tokens to itself via
	// KRESTServer::Options::sAuthAudience (defends against cross-client/cross-RS
	// replay). Because the id_token now also carries aud=client_id, the token type
	// is distinguished by an explicit "token_use" claim, which /userinfo checks. ---
	KJSON acClaims = {
		{ "iss"      , m_Config.sIssuer   },
		{ "sub"      , sSubject           },
		{ "aud"      , sClientID          },
		{ "client_id", sClientID          },
		{ "token_use", "access"           },
		{ "iat"      , tNow.to_time_t()   },
		{ "exp"      , (tNow + AccessTTL).to_time_t() },
		{ "scope"    , sScope             }
	};
	// expose the same client-scoped claims (roles) to resource servers, without
	// letting them shadow the standard access-token claims
	if (jClientClaims.is_object())
	{
		for (auto it = jClientClaims.begin(); it != jClientClaims.end(); ++it)
		{
			if (!kjson::Exists(acClaims, it.key())) acClaims[it.key()] = it.value();
		}
	}

	KString sAccessToken = SignJWT(acClaims);

	KJSON Response {
		{ "access_token" , std::move(sAccessToken) },
		{ "token_type"   , "Bearer"                },
		{ "expires_in"   , AccessTTL.seconds().count() },
		{ "id_token"     , std::move(sIdToken)     },
		{ "scope"        , sScope                  }
	};

	// --- refresh_token: opaque, stored server-side, rotated on use. Every rotation
	// gets a fresh token with the normal lifetime, but the family as a whole ends at
	// tAbsoluteExpiry - at that point the user has to authenticate again ---
	if (tNow < tAbsoluteExpiry)
	{
		KString sRefresh = KBase64Url::Encode(kGetRandom(32));
		GrantStore::Refresh R;
		R.sToken          = sRefresh;
		R.sClientID       = sClientID;
		R.sScope          = sScope;
		R.sSubject        = sSubject;
		R.tAuthTime       = tAuthTime;
		R.Methods         = Methods;
		R.sFamily         = sFamily;
		R.tAbsoluteExpiry = tAbsoluteExpiry;
		R.tExpiry         = tNow + m_Config.RefreshTTL;
		if (R.tExpiry > tAbsoluteExpiry) R.tExpiry = tAbsoluteExpiry;

		// a token the store could not keep must not reach the client - it would
		// be unknown at its first use
		if (m_Grants->SaveRefresh(R))
		{
			Response["refresh_token"] = std::move(sRefresh);
		}
		else
		{
			kDebug(1, "cannot store refresh token for client {} - issuing tokens without one", sClientID);
		}
	}

	return Response;

} // IssueTokens

//-----------------------------------------------------------------------------
KString KOpenIDServer::AuthenticateClient(KRESTServer& HTTP, KStringView sFormClientID,
                                          KStringView sFormClientSecret, ClientStore::Client& Client,
                                          KString& sDescription)
//-----------------------------------------------------------------------------
{
	// client_secret_basic: RFC 6749 2.3.1 form-urlencodes both parts before base64
	auto    Basic        = HTTP.Request.GetBasicAuthParms();
	KString sBasicUser   = Basic.sUsername;
	KString sBasicSecret = Basic.sPassword;
	kUrlDecode(sBasicUser);
	kUrlDecode(sBasicSecret);

	if (!sBasicSecret.empty() && !sFormClientSecret.empty())
	{
		// RFC 6749 2.3: not more than one authentication method per request
		sDescription = "more than one client authentication method";
		return "invalid_request";
	}

	if (!sFormClientID.empty() && !sBasicUser.empty() && sFormClientID != sBasicUser)
	{
		sDescription = "client_id and Authorization name different clients";
		return "invalid_request";
	}

	// the request has to name its client: client_id (RFC 6749 4.1.3, 6 - required for
	// public clients) or the Basic user
	KStringView sClientID = !sFormClientID.empty() ? sFormClientID : KStringView(sBasicUser);

	if (sClientID.empty())
	{
		sDescription = "missing client_id";
		return "invalid_request";
	}

	bool bKnown = m_Clients->Lookup(sClientID, Client);

	if (bKnown && Client.bPublic)
	{
		// no secret to check, PKCE is the proof
		return KString{};
	}

	// client_secret_post (form field) or client_secret_basic (Authorization: Basic) -
	// an unknown client gets the same answer as a wrong secret
	KStringView sSecret = !sFormClientSecret.empty() ? sFormClientSecret : KStringView(sBasicSecret);

	if (!bKnown || sSecret.empty() || !KPasswordHash().ValidatePassword(sSecret, Client.sClientSecretHash))
	{
		sDescription = "client authentication failed";
		return "invalid_client";
	}

	return KString{};

} // AuthenticateClient

//-----------------------------------------------------------------------------
void KOpenIDServer::NoStore(KRESTServer& HTTP)
//-----------------------------------------------------------------------------
{
	HTTP.Response.Headers.Set(KHTTPHeader::CACHE_CONTROL, "no-store");
	HTTP.Response.Headers.Set(KHTTPHeader::PRAGMA,        "no-cache");

} // NoStore

//-----------------------------------------------------------------------------
void KOpenIDServer::TokenError(KRESTServer& HTTP, KStringView sError, KStringView sDescription)
//-----------------------------------------------------------------------------
{
	kDebug(1, "token error: {} ({})", sError, sDescription);
	NoStore(HTTP);
	if (sError == "invalid_client")
	{
		// RFC 6749 5.2: a 401 names the authentication scheme the endpoint supports
		HTTP.SetStatus(401);
		HTTP.Response.Headers.Set(KHTTPHeader::WWW_AUTHENTICATE, "Basic realm=\"token\"");
	}
	else
	{
		HTTP.SetStatus(400);
	}
	HTTP.json.tx = {
		{ "error"            , sError       },
		{ "error_description", sDescription }
	};

} // TokenError

//-----------------------------------------------------------------------------
void KOpenIDServer::HandleToken(KRESTServer& HTTP)
//-----------------------------------------------------------------------------
{
	// NOTE: the /token route must be registered with the WWWFORM parser, so the
	// form-encoded body is available through GetQueryParms().
	// RFC 6749 3.2: the parameters travel in the body. The form parser merges the URL
	// query into the same map, so a query string is refused - it would put codes and
	// secrets into access logs and referrers
	if (!HTTP.Request.RequestLine.GetQuery().empty())
	{
		return TokenError(HTTP, "invalid_request", "parameters must be sent in the request body");
	}

	NoStore(HTTP);

	const auto& Q = HTTP.GetQueryParms();
	KStringView sGrantType    = Q["grant_type"];
	KStringView sClientID     = Q["client_id"];
	KStringView sClientSecret = Q["client_secret"];

	if (sGrantType == "authorization_code")
	{
		KStringView sCode        = Q["code"];
		KStringView sRedirectURI = Q["redirect_uri"];
		KStringView sVerifier    = Q["code_verifier"];

		if (sCode.empty())
		{
			return TokenError(HTTP, "invalid_request", "missing code");
		}

		// the client first (RFC 6749 4.1.3): a request that cannot prove its client must
		// not consume the code - else anyone who saw the code could void the sign-in
		ClientStore::Client Client;
		KString sAuthDescription;
		KString sAuthError = AuthenticateClient(HTTP, sClientID, sClientSecret, Client, sAuthDescription);
		if (!sAuthError.empty())
		{
			return TokenError(HTTP, sAuthError, sAuthDescription);
		}

		GrantStore::Code Code;
		if (!m_Grants->TakeCode(sCode, Code)) // single-use: fetch+delete
		{
			return TokenError(HTTP, "invalid_grant", "unknown or already-used code");
		}
		if (Code.sClientID != Client.sClientID)
		{
			// RFC 6749 4.1.3: the code belongs to the client it was issued to
			return TokenError(HTTP, "invalid_grant", "code was issued to another client");
		}
		if (KUnixTime::now() >= Code.tExpiry)
		{
			return TokenError(HTTP, "invalid_grant", "authorization code expired");
		}
		if (sRedirectURI != Code.sRedirectURI)
		{
			return TokenError(HTTP, "invalid_grant", "redirect_uri mismatch");
		}

		// PKCE: SHA256(verifier) must equal the stored challenge
		if (sVerifier.empty())
		{
			return TokenError(HTTP, "invalid_grant", "missing code_verifier");
		}
		if (KBase64Url::Encode(KSHA256(sVerifier).Digest()) != Code.sCodeChallenge)
		{
			return TokenError(HTTP, "invalid_grant", "PKCE verification failed");
		}

		// re-check per-client access (it may have been revoked since /authorize)
		// and fetch the current client-scoped claims (roles) to embed
		KJSON jClientClaims;
		if (!m_Users->AuthorizeClientAccess(Code.sSubject, Code.sClientID, jClientClaims))
		{
			// RFC 6749 5.2 has no access_denied at the token endpoint
			if (m_Config.AuditHook) m_Config.AuditHook(HTTP, "sso.token", Code.sSubject, Code.sClientID, false);
			return TokenError(HTTP, "invalid_grant", "user is not authorized for this client");
		}
		if (m_Config.AuditHook) m_Config.AuditHook(HTTP, "sso.token", Code.sSubject, Code.sClientID, true);

		// a new authorization starts a new refresh token family
		HTTP.json.tx = IssueTokens(Code.sSubject, Code.sClientID, Code.sScope, Code.sNonce, Code.tAuthTime, Code.Methods, jClientClaims,
		                           KBase64Url::Encode(kGetRandom(16)), KUnixTime::now() + m_Config.RefreshAbsoluteTTL,
		                           Client.AccessTTL);
		return;
	}

	if (sGrantType == "refresh_token")
	{
		KStringView sRefresh = Q["refresh_token"];
		if (sRefresh.empty())
		{
			return TokenError(HTTP, "invalid_request", "missing refresh_token");
		}

		// the client first: without its credentials a confidential client's stolen
		// refresh token can neither be redeemed nor used to trigger a revocation
		ClientStore::Client Client;
		KString sAuthDescription;
		KString sAuthError = AuthenticateClient(HTTP, sClientID, sClientSecret, Client, sAuthDescription);
		if (!sAuthError.empty())
		{
			return TokenError(HTTP, sAuthError, sAuthDescription);
		}

		GrantStore::Refresh R;
		if (!m_Grants->TakeRefresh(sRefresh, R)) // rotation: fetch+delete
		{
			KString sFamily;
			if (m_Grants->WasConsumedRefresh(sRefresh, sFamily))
			{
				// a rotated token presented again: either the legitimate client lost
				// the race against a thief, or the thief comes late - in both cases
				// the authorization is compromised and the whole family gets revoked
				// (OAuth 2.0 Security BCP 4.14.2)
				kDebug(1, "refresh token reuse detected - revoking family {}", sFamily);
				m_Grants->RevokeRefreshFamily(sFamily);
			}
			return TokenError(HTTP, "invalid_grant", "unknown refresh_token");
		}

		KUnixTime tNow = KUnixTime::now();

		// the family (an authorization from before this field existed has none)
		KString   sFamily         = R.sFamily.empty() ? KBase64Url::Encode(kGetRandom(16)) : R.sFamily;
		KUnixTime tAbsoluteExpiry = R.tAbsoluteExpiry.time_since_epoch().count() ? R.tAbsoluteExpiry
		                                                                         : tNow + m_Config.RefreshAbsoluteTTL;

		// the consumed token stays known until the family would have ended, so that a
		// replay is recognized as such
		m_Grants->RememberConsumedRefresh(sRefresh, sFamily, tAbsoluteExpiry);

		if (R.sClientID != Client.sClientID)
		{
			// an authenticated client presents a token that was issued to another one:
			// the token has leaked, the authorization is compromised
			kDebug(1, "refresh token of client {} presented by client {} - revoking family {}",
			       R.sClientID, Client.sClientID, sFamily);
			m_Grants->RevokeRefreshFamily(sFamily);
			return TokenError(HTTP, "invalid_grant", "refresh_token was issued to another client");
		}

		if (tNow >= R.tExpiry)
		{
			return TokenError(HTTP, "invalid_grant", "refresh_token expired");
		}
		if (tNow >= tAbsoluteExpiry)
		{
			return TokenError(HTTP, "invalid_grant", "the authorization has expired, sign in again");
		}

		// re-check access on refresh too (access may have been revoked since the
		// grant was issued — the refresh token can live for weeks) and refresh the
		// client-scoped claims (roles) so rotated tokens carry the current set
		KJSON jClientClaims;
		if (!m_Users->AuthorizeClientAccess(R.sSubject, R.sClientID, jClientClaims))
		{
			if (m_Config.AuditHook) m_Config.AuditHook(HTTP, "sso.refresh", R.sSubject, R.sClientID, false);
			return TokenError(HTTP, "invalid_grant", "user is not authorized for this client");
		}
		if (m_Config.AuditHook) m_Config.AuditHook(HTTP, "sso.refresh", R.sSubject, R.sClientID, true);

		HTTP.json.tx = IssueTokens(R.sSubject, R.sClientID, R.sScope, KStringView{}, R.tAuthTime, R.Methods, jClientClaims,
		                           sFamily, tAbsoluteExpiry, Client.AccessTTL);
		return;
	}

	TokenError(HTTP, "unsupported_grant_type", sGrantType);

} // HandleToken

//-----------------------------------------------------------------------------
bool KOpenIDServer::VerifyOwnJWT(KStringView sJWT, KJSON& Payload) const
//-----------------------------------------------------------------------------
{
	auto Parts = sJWT.Split('.');
	if (Parts.size() != 3)
	{
		return false;
	}

	// verify the signature against our own public key
	KJSON JWKS;
	JWKS["keys"] = KJSON::array();
	JWKS["keys"].push_back(m_PublicJWK);
	KOpenIDKeys Keys(JWKS);

	KStringView sSignedData(Parts[0].data(),
		static_cast<std::size_t>(Parts[1].data() + Parts[1].size() - Parts[0].data()));

	if (!Keys.VerifySignature(m_Config.sKid, m_SigningKey.GetJWSAlgorithm(), "", sSignedData, KBase64Url::Decode(Parts[2])))
	{
		return false;
	}

	Payload = kjson::Parse(KBase64Url::Decode(Parts[1]));
	return Payload.is_object() && kjson::GetStringRef(Payload, "iss") == m_Config.sIssuer;

} // VerifyOwnJWT

//-----------------------------------------------------------------------------
void KOpenIDServer::HandleUserInfo(KRESTServer& HTTP)
//-----------------------------------------------------------------------------
{
	NoStore(HTTP);

	KString     sBearer(HTTP.Request.Headers[KHTTPHeader::AUTHORIZATION]);
	KStringView sToken(sBearer);
	sToken.TrimLeft();
	sToken.remove_prefix("Bearer ") || sToken.remove_prefix("bearer ");

	KJSON Payload;
	// require a verified, unexpired ACCESS token. The token_use check rejects an
	// id_token presented as a bearer (token-type confusion): both token kinds now
	// carry aud=client_id, so the type marker - not the audience - distinguishes them.
	if (!VerifyOwnJWT(sToken, Payload)
	    || KUnixTime::now() >= KUnixTime(kjson::GetInt(Payload, "exp"))
	    || kjson::GetStringRef(Payload, "token_use") != "access")
	{
		HTTP.SetStatus(401);
		// RFC 6750 3: the challenge names the scheme and the error
		HTTP.Response.Headers.Set(KHTTPHeader::WWW_AUTHENTICATE, "Bearer error=\"invalid_token\"");
		HTTP.json.tx = { { "error", "invalid_token" } };
		return;
	}

	const KString& sSub = kjson::GetStringRef(Payload, "sub");
	KJSON Full;
	if (!m_Users->GetClaims(sSub, Full) || !Full.is_object())
	{
		Full = KJSON::object();
	}
	// release only the claims the access token's scope authorizes (OIDC Core 5.4) -
	// the same gate as the id_token, so /userinfo cannot hand out e.g. email to a
	// token that was issued without the 'email' scope
	KJSON Claims = FilterClaimsByScope(Full, kjson::GetStringRef(Payload, "scope"));
	Claims["sub"] = sSub;
	HTTP.json.tx  = std::move(Claims);

} // HandleUserInfo

//-----------------------------------------------------------------------------
void KOpenIDServer::HandleLogout(KRESTServer& HTTP)
//-----------------------------------------------------------------------------
{
	const auto& Q           = HTTP.GetQueryParms();
	KStringView sPostLogout = Q["post_logout_redirect_uri"];
	KStringView sHint       = Q["id_token_hint"];
	KStringView sState      = Q["state"];
	KString     sClientID   = Q["client_id"];
	KString     sSessionUser = LoggedInUser(HTTP);

	// 0) a request that carries an id_token_hint proves that the relying party acts
	//    for the user who is signed in here (OIDC RP-Initiated Logout 1.0, 2.): the
	//    hint has to verify, its subject has to be the session's user, and its
	//    audience has to be the client_id when both are given
	KJSON Hint;
	bool  bHintVerified = !sHint.empty() && VerifyOwnJWT(sHint, Hint);

	if (!sHint.empty())
	{
		if (!bHintVerified)
		{
			throw KHTTPError(KHTTPError::H4xx_BADREQUEST, "invalid id_token_hint");
		}
		if (!sSessionUser.empty() && kjson::GetStringRef(Hint, "sub") != sSessionUser)
		{
			throw KHTTPError(KHTTPError::H4xx_BADREQUEST, "id_token_hint does not belong to the current session");
		}
		if (!sClientID.empty() && kjson::GetStringRef(Hint, "aud") != sClientID)
		{
			throw KHTTPError(KHTTPError::H4xx_BADREQUEST, "id_token_hint was not issued to client_id");
		}
	}
	if (sClientID.empty() && bHintVerified)
	{
		sClientID = kjson::GetStringRef(Hint, "aud");
	}

	// 1) where to send the browser afterwards. A requested post_logout_redirect_uri
	//    is attacker-supplied and MUST match one of the client's registered
	//    post-logout URIs exactly - otherwise this is an open redirect. Without a
	//    request, a client that is known (by client_id or the hint's audience) gets
	//    its first registered post-logout URI: relying parties that call the end
	//    session endpoint bare (Immich, for one) still return to their own login.
	//    Decided before anything else happens, so that a bad request fails here
	//    and not after the user confirmed and was signed out.
	KString sTarget;
	ClientStore::Client Client;
	bool bClientFound = !sClientID.empty() && m_Clients->Lookup(sClientID, Client);

	if (!sPostLogout.empty())
	{
		bool bAllowed = false;
		if (bClientFound)
		{
			for (const auto& sURI : Client.PostLogoutRedirectURIs)
			{
				if (sURI == sPostLogout) { bAllowed = true; break; }
			}
		}
		if (!bAllowed)
		{
			// The client only ever gets a generic error. The registered set is logged
			// server-side (admin-only, debug level >= 1) so a typo - the match is exact
			// and case-sensitive, e.g. "/login/" vs "/Login/" - is visible in the log
			// without leaking the app's URLs in the HTTP response.
			if (!bClientFound)
			{
				kDebug(1, "logout: post_logout_redirect_uri rejected - client '{}' not found (requested '{}')",
				       sClientID, sPostLogout);
			}
			else
			{
				KString sRegistered;
				sRegistered.Join(Client.PostLogoutRedirectURIs, " | ");
				kDebug(1, "logout: post_logout_redirect_uri not registered for client '{}': requested '{}', registered: [{}]",
				       sClientID, sPostLogout, sRegistered);
			}
			throw KHTTPError(KHTTPError::H4xx_BADREQUEST, "post_logout_redirect_uri is not registered");
		}
		sTarget = sPostLogout;
	}
	else if (bClientFound && !Client.PostLogoutRedirectURIs.empty())
	{
		sTarget = Client.PostLogoutRedirectURIs.front();
	}

	// 2) without a hint anybody can send the browser here with a link - the
	//    application asks the user first. The confirmation page posts back here
	//    (a POST cannot be planted as a link, and the application's CSRF check
	//    covers it), carrying client_id, post_logout_redirect_uri and state, so
	//    the user still returns to the app they came from.
	if (sHint.empty() && !m_Config.sLogoutConfirmPath.empty() && HTTP.Request.Method != KHTTPMethod::POST)
	{
		KURL Confirm(m_Config.sLogoutConfirmPath);
		if (!sClientID.empty())   Confirm.Query->Set("client_id",                sClientID);
		if (!sPostLogout.empty()) Confirm.Query->Set("post_logout_redirect_uri", sPostLogout);
		if (!sState.empty())      Confirm.Query->Set("state",                    sState);
		Redirect(HTTP, Confirm.Serialize());
		return;
	}

	// 3) terminate the OP session (server-side erase + clear the browser cookie).
	//    Logout must succeed regardless of the redirect outcome.
	KStringView sToken = HTTP.GetCookie(m_LoginSession->GetCookieName());
	if (!sToken.empty())
	{
		m_LoginSession->Logout(sToken);
	}
	HTTP.Response.Headers.Add(KHTTPHeader::SET_COOKIE, m_LoginSession->SerializeExpiryCookie());

	// The refresh tokens that the application holds for this user end with the
	// logout: the application drops its copy, and a copy in other hands would
	// work on until it expires. The user is the one of the hint, or of the
	// session that ends here. A request that is neither backed by a hint nor
	// confirmed (a link that somebody planted) does not get that far. The hint
	// has to be an id_token for this: an access_token verifies as well, but it
	// also reaches the resource servers.
	bool bIDTokenHint = bHintVerified && kjson::GetStringRef(Hint, "token_use") == "id";

	if (!sClientID.empty() && (bIDTokenHint || HTTP.Request.Method == KHTTPMethod::POST))
	{
		KStringView sSubject = bIDTokenHint ? KStringView(kjson::GetStringRef(Hint, "sub")) : KStringView(sSessionUser);

		if (!sSubject.empty())
		{
			m_Grants->RevokeSubjectForClient(sSubject, sClientID);
		}
	}

	if (m_Config.AuditHook && !sSessionUser.empty())
	{
		m_Config.AuditHook(HTTP, "sso.logout", sSessionUser, sClientID, true);
	}

	// 4) back to the app, carrying its state - or to our own landing page
	if (sTarget.empty())
	{
		Redirect(HTTP, m_Config.sPostLoginRedirect);
		return;
	}
	KURL URL(sTarget);
	if (!sState.empty())
	{
		URL.Query->Set("state", sState);
	}
	Redirect(HTTP, URL.Serialize());

} // HandleLogout

DEKAF2_NAMESPACE_END
