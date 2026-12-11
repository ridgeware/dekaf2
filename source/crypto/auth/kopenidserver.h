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

#pragma once

/// @file kopenidserver.h
/// OpenID Connect Provider (the issuing "OP" side). Implements the
/// authorization-code + PKCE flow endpoints (discovery, JWKS, authorize, token,
/// userinfo, end-session) so that any standards-compliant relying party — in
/// particular KOpenIDClient (kopenidclient.h), but also vanilla OIDC clients —
/// can sign in against it. This is the issuing counterpart to KOpenIDClient
/// (consume-for-login) and KJWT/KOpenID (validate a bearer token).

#include <dekaf2/core/init/kdefinitions.h>
#include <dekaf2/core/strings/kstring.h>
#include <dekaf2/core/strings/kstringview.h>
#include <dekaf2/data/json/kjson.h>
#include <dekaf2/time/duration/kduration.h>
#include <dekaf2/time/clock/ktime.h>
#include <dekaf2/crypto/auth/ksession.h>
#include <dekaf2/crypto/rsa/krsakey.h>
#include <dekaf2/crypto/ec/keckey.h>
#include <dekaf2/web/url/kurl.h>          // KURL (built by IssueCodeAndRedirectURL)
#include <dekaf2/threading/primitives/kthreadsafe.h> // m_PendingAuth
#include <functional>
#include <memory>
#include <vector>
#include <unordered_map>

DEKAF2_NAMESPACE_BEGIN

class KRESTServer;

/// @addtogroup crypto_auth
/// @{

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// OpenID Connect Provider (OP) — issues id/access/refresh tokens via the
/// authorization-code + PKCE flow.
///
/// KOpenIDServer implements the protocol and cryptography; the hosting
/// application supplies three pluggable stores and a login UI:
///   - UserStore   — authenticate a user and supply identity claims
///   - ClientStore — the relying-party registry (client_id, secret, redirect URIs)
///   - GrantStore  — short-lived authorization codes + rotating refresh tokens
///   - a KSession  — the OP's *own* browser login session, which is what makes
///                   SSO work: once a user is logged in here, a second app's
///                   /authorize issues a code without re-prompting.
///
/// Endpoint methods take a KRESTServer& and are meant to be wired into a route
/// table. The login screen stays in the application: HandleAuthorize() redirects
/// an unauthenticated user to Config::sLoginPath; the app's login handler
/// verifies the password (VerifyPassword) and calls CompleteLogin(), which
/// establishes the OP session and resumes the pending authorization.
///
/// A client may ask for more than a password. The application names the ways a
/// user signed in when it calls CompleteLogin(), and decides in
/// UserStore::AcceptAuthentication() whether they are enough for a client. A
/// refusal brings the user back to the login screen, see IsStepUpPending().
///
/// @warning This is a reference/sample-grade implementation of an OpenID
/// Provider. The protocol paths are intended to be correct (single-use
/// PKCE-bound codes, exact redirect_uri matching, signed tokens, rotating
/// refresh tokens), but a production deployment needs an independent security
/// review.
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
class DEKAF2_PUBLIC KOpenIDServer
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{

//----------
public:
//----------

	struct Config
	{
		KString   sIssuer;                          ///< issuer URL (== the "iss" claim); must be HTTPS in production
		/// key id advertised in the JWKS and JWT headers. A relying party keeps the keys
		/// by their id, and asks for them again when a token names an id it does not know:
		/// a fixed id therefore has to change together with the signing key. Leave it
		/// empty to take the thumbprint of the signing key (RFC 7638), which does.
		KString   sKid { "key-1" };
		KDuration AuthCodeTTL    { chrono::seconds(60) }; ///< authorization code lifetime (issuance -> token exchange)
		KDuration AccessTTL      { chrono::minutes(5)  }; ///< access_token lifetime, for clients without one of their own (ClientStore::Client::AccessTTL)
		KDuration IdTokenTTL     { chrono::minutes(5)  }; ///< id_token lifetime
		KDuration RefreshTTL     { chrono::hours(720)  }; ///< refresh_token lifetime (default 30 days)
		/// lifetime of a whole refresh token family: every rotation issues a fresh token,
		/// but none outlives the authorization it descends from (default 90 days)
		KDuration RefreshAbsoluteTTL { chrono::hours(2160) };
		/// how long a validated /authorize request is parked server-side while the user
		/// logs in (also the Max-Age of the handle cookie). Keep short.
		KDuration PendingAuthTTL { chrono::seconds(300) };
		/// hard cap on the number of concurrently parked /authorize requests. Bounds
		/// memory and CPU against an unauthenticated /authorize flood: once reached, a
		/// new park first sweeps expired entries and, if still full, evicts the entry
		/// nearest expiry. 0 disables the cap (not recommended in production).
		std::size_t MaxPendingAuth  {    10000 };
		KString   sLoginPath        { "/login" };   ///< app route that renders the login form (authorize redirects here)
		KString   sPostLoginRedirect{ "/"      };   ///< where CompleteLogin() sends the browser when no authorize is pending
		/// If set, a logout request that carries no verifiable id_token_hint does not end
		/// the session but redirects here, and the app asks the user (with a POST) - a
		/// plain link from anywhere must not be able to sign the user out (OIDC RP-Initiated
		/// Logout 1.0, 2.). Empty (the default) ends the session on every logout request.
		KString   sLogoutConfirmPath;
		KString   sAuthorizePath    { "/authorize" };
		KString   sTokenPath        { "/token"     };
		KString   sUserInfoPath     { "/userinfo"  };
		KString   sJWKSPath         { "/jwks"      };
		KString   sLogoutPath       { "/logout"    };
		/// app route shown when a signed-in user is NOT authorized for the client
		/// they tried to enter. Instead of dead-ending a silently-resolved SSO
		/// session with access_denied, HandleAuthorize stashes the request and
		/// sends the browser here, where the app offers to sign in as a different
		/// (authorized) account or to return to the client.
		KString   sAccessDeniedPath { "/no-access" };
		/// Optional audit hook, called once per access decision that ends a step of
		/// the flow, with the request in flight (its client address is the browser's
		/// at /authorize, the relying party's at /token):
		///   "sso.code"    an authorization code was issued, or the user was refused
		///                 for the client at /authorize
		///   "sso.token"   a code was exchanged for tokens (or refused) at /token
		///   "sso.refresh" a refresh token was used (or refused) at /token
		///   "sso.logout"  the session was ended at the end session endpoint
		///                 (the client, if known, is the one the user came from)
		std::function<void(KRESTServer& HTTP, KStringView sEvent, KStringView sSubject,
		                   KStringView sClientID, bool bGranted)> AuditHook;
		std::vector<KString> Scopes { "openid", "profile", "email" }; ///< scopes the OP advertises/grants
		/// set the Secure attribute on the transient "authorize" cookie that
		/// carries a pending request across the login screen. Keep true in
		/// production (HTTPS); set false only for a plain-HTTP localhost dev
		/// server, where a Secure cookie would be dropped by the browser. (The
		/// OP login session cookie's Secure flag is governed by KSession::Config.)
		bool      bSecureCookies { true };
	};

	//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
	/// Authenticates users and supplies their identity claims.
	struct DEKAF2_PUBLIC UserStore
	//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
	{
		virtual ~UserStore() = default;
		/// @returns true iff (sUsername, sPassword) is a valid, enabled credential pair
		virtual bool VerifyPassword(KStringView sUsername, KStringView sPassword) = 0;
		/// fill standard OIDC claims (sub, name, email, preferred_username, ...) for sUsername
		/// @returns false if the user is unknown
		virtual bool GetClaims(KStringView sUsername, KJSON& Claims) = 0;

		/// Per-client authorization hook. Decides whether sUsername may obtain
		/// tokens for sClientID and supplies client-scoped claims (e.g. roles) to
		/// merge into the issued tokens. Called at /authorize (an early denial
		/// redirects the browser back to the client with error=access_denied) and
		/// again at /token (a denial there fails the exchange, and the returned
		/// claims are embedded fresh into the id/access tokens).
		///
		/// The default allows every user and adds no extra claims — i.e. an open
		/// provider where any authenticated user may use any registered client.
		/// Override to implement assignment-based access control and RBAC; the
		/// access *policy* (open vs assignment-required, per client or global)
		/// lives entirely in the implementation.
		///
		/// @param sUsername     the authenticated subject
		/// @param sClientID     the relying party being accessed
		/// @param jClientClaims receives client-scoped claims to merge into the
		///                      tokens, e.g. { "roles": ["admin","editor"] }
		/// @returns true to allow, false to deny access to this client
		virtual bool AuthorizeClientAccess(KStringView sUsername, KStringView sClientID, KJSON& jClientClaims)
		{
			(void)sUsername; (void)sClientID; (void)jClientClaims;
			return true;
		}

		/// Step-up hook. Decides whether the way sUsername signed in is enough for
		/// sClientID. Called at /authorize for a live login session, and when
		/// CompleteLogin() resumes a parked request. A refusal parks the request
		/// and sends the browser to Config::sLoginPath, where the application asks
		/// for what is missing and calls CompleteLogin() again.
		///
		/// The default accepts every sign-in.
		///
		/// @param sUsername the authenticated subject
		/// @param sClientID the relying party being accessed
		/// @param Methods   how the user signed in, as given to CompleteLogin()
		/// @returns true if the sign-in is enough for this client
		virtual bool AcceptAuthentication(KStringView sUsername, KStringView sClientID, const std::vector<KString>& Methods)
		{
			(void)sUsername; (void)sClientID; (void)Methods;
			return true;
		}
	};

	//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
	/// The relying-party (client) registry.
	struct DEKAF2_PUBLIC ClientStore
	//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
	{
		struct Client
		{
			KString              sClientID;
			KString              sClientSecretHash;      ///< hash of Argon2 or bcrypt (see KPasswordHash); empty for a public client
			std::vector<KString> RedirectURIs;           ///< exact-match allow-list for the login callback
			std::vector<KString> PostLogoutRedirectURIs; ///< exact-match allow-list for RP-initiated logout
			std::vector<KString> Scopes;                 ///< scopes this client may request
			bool                 bPublic { false };      ///< public client: no secret, PKCE only
			/// Re-authentication policy (enforced at /authorize, independent of what
			/// the relying party requests): when the OP login session is older than
			/// this, force a fresh interactive login before issuing a code. Zero (the
			/// default) imposes no limit, leaving normal single sign-on in effect.
			/// This is the IdP-side equivalent of an OIDC max_age, applied to a third-
			/// party app that never sends one itself.
			KDuration            MaxAuthAge  { KDuration::zero() };
			/// Re-authentication policy: when true, always re-authenticate at
			/// /authorize even if a live OP session exists — as if every request
			/// carried prompt=login. Use for sensitive clients that must never be
			/// entered via silent SSO.
			bool                 bForceLogin { false };
			/// The lifetime of the access tokens for this client. Zero (the default)
			/// takes the general one, Config::AccessTTL.
			KDuration            AccessTTL   { KDuration::zero() };
		};
		virtual ~ClientStore() = default;
		/// @returns true and fills Out if sClientID is registered
		virtual bool Lookup(KStringView sClientID, Client& Out) = 0;
	};

	//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
	/// Stores the two short-lived grant artifacts: authorization codes and
	/// refresh tokens. Both fetch operations are *consuming* (single-use code,
	/// rotated refresh token) and must be atomic against concurrent callers.
	struct DEKAF2_PUBLIC GrantStore
	//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
	{
		struct Code
		{
			KString   sCode;
			KString   sClientID;
			KString   sRedirectURI;
			KString   sCodeChallenge; ///< PKCE S256 challenge
			KString   sNonce;
			KString   sScope;
			KString   sSubject;       ///< the authenticated user
			KUnixTime tAuthTime;
			KUnixTime tExpiry;
			std::vector<KString> Methods; ///< how the user signed in, see CompleteLogin()
		};
		struct Refresh
		{
			KString   sToken;
			KString   sClientID;
			KString   sScope;
			KString   sSubject;
			KUnixTime tAuthTime;
			KUnixTime tExpiry;
			KString   sFamily;         ///< the authorization this token descends from - all rotations share it
			KUnixTime tAbsoluteExpiry; ///< the end of the whole family, rotations do not extend it
			std::vector<KString> Methods; ///< how the user signed in, see CompleteLogin()
		};
		virtual ~GrantStore() = default;
		virtual bool SaveCode    (const Code& Rec)                  = 0;
		/// fetch AND remove a code (single-use); @returns false if unknown
		virtual bool TakeCode    (KStringView sCode, Code& Out)     = 0;
		virtual bool SaveRefresh (const Refresh& Rec)               = 0;
		/// fetch AND remove a refresh token (rotation); @returns false if unknown
		virtual bool TakeRefresh (KStringView sToken, Refresh& Out) = 0;
		/// drop expired codes/refresh tokens (call periodically)
		virtual void PurgeExpired(KUnixTime tNow)                   = 0;
		/// drop every live code and refresh token issued to sSubject, e.g. after a
		/// password reset or when the account is deleted. The default keeps them,
		/// so they stay valid until they expire.
		virtual void RevokeSubject(KStringView sSubject)
		{
			(void)sSubject;
		}
		/// drop every live code and refresh token that the client sClientID holds
		/// for sSubject - called when the user signs out of that application. The
		/// default keeps them, so they stay valid until they expire.
		virtual void RevokeSubjectForClient(KStringView sSubject, KStringView sClientID)
		{
			(void)sSubject; (void)sClientID;
		}

		// --- refresh token reuse detection (OAuth 2.0 Security BCP 4.14.2) ---
		// A rotated token that is presented again means the token was stolen (or the
		// thief was faster than the client). A store that implements these three lets
		// the server revoke the whole family then; the defaults forgo the detection.

		/// remember that sToken was consumed, until tUntil (the family's end)
		virtual bool RememberConsumedRefresh(KStringView sToken, KStringView sFamily, KUnixTime tUntil)
		{
			(void)sToken; (void)sFamily; (void)tUntil;
			return false;
		}
		/// was sToken consumed earlier? fills the family it belonged to
		virtual bool WasConsumedRefresh(KStringView sToken, KString& sFamilyOut)
		{
			(void)sToken; (void)sFamilyOut;
			return false;
		}
		/// drop every live refresh token of the family
		virtual void RevokeRefreshFamily(KStringView sFamily)
		{
			(void)sFamily;
		}
	};

	//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
	/// The private key that signs the id and access tokens. The type of the key
	/// selects the signature algorithm: an RSA key signs with RS256, an EC key
	/// with ES256 (P-256), ES384 (P-384) or ES512 (P-521).
	class DEKAF2_PUBLIC SigningKey
	//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
	{
		friend class KOpenIDServer;

	//----------
	public:
	//----------

		SigningKey() = default;
		/// sign with RS256
		SigningKey(KRSAKey Key) : m_RSAKey(std::move(Key)) {}
		/// sign with ES256, ES384 or ES512, as the curve of the key has it
		SigningKey(KECKey Key) : m_ECKey(std::move(Key)) {}

		/// load a private key from a PEM string: an RSA key, or an EC key on
		/// P-256, P-384 or P-521
		/// @param sPEM the PEM-encoded private key
		/// @param sPassword optional password for an encrypted PEM key
		/// @return false if the PEM holds no such key
		bool CreateFromPEM(KStringView sPEM, KStringViewZ sPassword = KStringViewZ{});

		/// test if key is set
		DEKAF2_NODISCARD
		bool empty() const { return m_RSAKey.empty() && m_ECKey.empty(); }

		/// get the JWS algorithm (RFC 7518) of a signature with this key
		/// @return "RS256" for an RSA key, "ES256", "ES384" or "ES512" for an EC key
		DEKAF2_NODISCARD
		KStringView GetJWSAlgorithm() const;

	//----------
	private:
	//----------

		/// the JWK thumbprint of the public key (RFC 7638)
		DEKAF2_PRIVATE KString GetJWKThumbprint () const;
		/// the public key as a JWK for the JWKS document
		DEKAF2_PRIVATE KJSON   GetPublicJWK     (KStringView sKid) const;
		/// the signature of a JWS (RFC 7515) over sData, empty on error
		DEKAF2_PRIVATE KString Sign             (KStringView sData) const;

		KRSAKey m_RSAKey;
		KECKey  m_ECKey;

	}; // SigningKey

	/// @param config       OP configuration (issuer, TTLs, endpoint paths)
	/// @param LoginSession the OP's own browser session (drives SSO); non-null
	/// @param Users        user authentication + claims; non-null
	/// @param Clients      the relying-party registry; non-null
	/// @param Grants       code + refresh storage; non-null
	/// @param Key          the private key that signs the id and access tokens: a KRSAKey
	///                     (RS256) or a KECKey (ES256, ES384, ES512)
	KOpenIDServer(Config config,
	              std::shared_ptr<KSession>     LoginSession,
	              std::shared_ptr<UserStore>    Users,
	              std::shared_ptr<ClientStore>  Clients,
	              std::shared_ptr<GrantStore>   Grants,
	              SigningKey                    Key);

	/// GET /.well-known/openid-configuration — the discovery document
	void ServeDiscovery (KRESTServer& HTTP);
	/// GET jwks_uri — the public signing keys (JWKS)
	void ServeJWKS      (KRESTServer& HTTP);
	/// GET /authorize — validate the request; if the user has an OP session,
	/// issue a code and 302 to the client's redirect_uri; otherwise stash the
	/// request and 302 to Config::sLoginPath. Throws KHTTPError for redirects.
	void HandleAuthorize(KRESTServer& HTTP);
	/// POST /token — authorization_code or refresh_token grant; writes the
	/// token (or error) JSON response.
	void HandleToken    (KRESTServer& HTTP);
	/// GET /userinfo — return the subject's claims for a valid Bearer access token
	void HandleUserInfo (KRESTServer& HTTP);
	/// GET /logout — clear the OP session and 302 to post_logout_redirect_uri. An
	/// id_token_hint has to belong to the current session (and to client_id, if both
	/// are given); without a verifiable hint the request is sent to
	/// Config::sLogoutConfirmPath when that is set. A logout with a verified
	/// id_token as hint, or a confirmed one (POST), also ends the refresh tokens of
	/// the user at the client, see GrantStore::RevokeSubjectForClient()
	void HandleLogout   (KRESTServer& HTTP);

	/// Verify a username/password pair (thin pass-through to the UserStore), for
	/// the application's login handler.
	bool    VerifyPassword(KStringView sUsername, KStringView sPassword);

	/// Establish the OP login session for an already-authenticated user, consume
	/// any pending /authorize request, and return the URL the browser should be
	/// sent to next: the client's redirect_uri (with the freshly issued code) if
	/// an authorize was pending, otherwise Config::sPostLoginRedirect. Sets the
	/// session cookie on the response.
	///
	/// A pending request stays parked if UserStore::AcceptAuthentication() refuses
	/// Methods for its client. The returned URL is Config::sLoginPath then.
	/// @param Methods how the user signed in, e.g. { "pwd", "otp" }. They are kept
	/// with the login session, and the id_token names them in its "amr" claim.
	/// Without methods the id_token has no "amr" claim. Clients compare the names
	/// as they are, case sensitive: use the registered ones where one fits (IANA
	/// "Authentication Method Reference Values": RFC 8176, and "pop" from OpenID
	/// Connect EAP ACR Values 1.0):
	///   pwd    password
	///   otp    one-time password (HOTP, TOTP)
	///   pin    PIN or pattern that unlocks a key on the device
	///   pop    proof of possession of a key
	///   hwk    proof of possession of a key that hardware holds
	///   swk    proof of possession of a key that software holds
	///   sc     smart card
	///   user   presence of the user (not a verification)
	///   mfa    more than one factor, next to the names of the factors
	///   mca    more than one communication channel
	///   sms    confirmation by SMS
	///   tel    confirmation by telephone call
	///   kba    knowledge-based questions
	///   fpt, face, iris, retina, vbm   fingerprint, face, iris, retina, voice
	///   geo    location
	///   rba    risk-based authentication
	///   wia    Windows integrated authentication
	/// @returns the redirect URL, or empty on error (e.g. code could not be stored)
	KString CompleteLogin (KRESTServer& HTTP, KStringView sUsername, const std::vector<KString>& Methods = {});

	/// The ways the user of a login session signed in, as given to CompleteLogin().
	/// @param Session a record of the KSession of this server
	DEKAF2_NODISCARD
	static std::vector<KString> GetAuthenticationMethods(const KSession::Record& Session);

	/// The client_id of the authorize request currently parked across the login /
	/// access-denied screens (read from the transient pending cookie), or empty if
	/// none is pending. Lets the access-denied page name the application.
	KString PendingClientID(KRESTServer& HTTP);

	/// Does the parked authorize request wait for more than the signed-in user
	/// has shown (see UserStore::AcceptAuthentication()), and not for a new
	/// sign-in? The application may then keep what the login session has, ask for
	/// the rest, and call CompleteLogin() with both.
	/// @returns false also if no request is parked
	bool    IsStepUpPending(KRESTServer& HTTP);

	/// Decline the pending authorize request: clears the pending cookie and returns
	/// the client's redirect_uri carrying error=access_denied (and the original
	/// state). For the "back to the app" choice on the access-denied page.
	/// @returns the redirect URL, or empty if no request is pending.
	KString DeclineAccess (KRESTServer& HTTP);

	/// End everything the provider holds for sSubject: its login sessions, and its
	/// codes and refresh tokens in the GrantStore. Access and id tokens that were
	/// already issued stay valid until they expire. For a password reset, a deleted
	/// account and similar events.
	/// @returns the number of ended login sessions
	std::size_t RevokeSubject(KStringView sSubject);

//----------
private:
//----------

	/// the result of validating an /authorize request
	struct AuthRequest
	{
		KString   sClientID;
		KString   sRedirectURI;
		KString   sScope;
		KString   sState;
		KString   sNonce;
		KString   sCodeChallenge;
		KString   sPrompt;                              ///< OIDC 'prompt' (space-delimited set; we honor 'none' and 'login')
		int64_t   iMaxAgeSeconds    { -1 };             ///< OIDC 'max_age' in seconds; -1 == not supplied
		bool      bClientForceLogin { false };          ///< snapshot of the client's force-login policy
		KDuration ClientMaxAuthAge  { KDuration::zero() }; ///< snapshot of the client's max-auth-age policy
		bool      bStepUp { false };                    ///< parked for a stronger sign-in of the session's user
		bool      bValid { false };
	};

	/// a validated /authorize request parked server-side while the user logs in;
	/// the browser only holds an opaque random handle to it (see SetPendingCookie),
	/// so a pending request can neither be forged nor tampered with from the client
	struct PendingAuth
	{
		KString   sClientID;
		KString   sRedirectURI;
		KString   sScope;
		KString   sState;
		KString   sNonce;
		KString   sCodeChallenge;
		KUnixTime tExpiry;
		bool      bStepUp { false };
	};

	DEKAF2_PRIVATE AuthRequest ParseAuthRequest (KRESTServer& HTTP, KString& sError);
	/// validate a client request: client exists, redirect_uri is on the registered
	/// allow-list (exact match), a PKCE challenge is present, and the scope is
	/// 'openid' plus a subset of the client's allowed scopes. Shared by /authorize
	/// and the login-resume path so both enforce the same rules. Also snapshots the
	/// client's force-login / max-auth-age policy. @returns false and sets sError.
	DEKAF2_PRIVATE bool        ValidateClientRequest(AuthRequest& Req, KString& sError);
	/// issue+store a single-use code and build the client's redirect_uri with the
	/// code (and state) appended; @returns the URL as a KURL, or an empty KURL
	/// (empty() == true) if the code could not be stored. Serialize at the boundary.
	/// @param tAuthTime when the user actually authenticated (the OP session's
	/// creation time for a silent-SSO resolution, or "now" for a fresh login) —
	/// becomes the id_token "auth_time", which RPs rely on for max_age / step-up.
	/// @param Methods how the user signed in, becomes the id_token "amr"
	DEKAF2_PRIVATE KURL        IssueCodeAndRedirectURL(KRESTServer& HTTP, const AuthRequest& Req, KStringView sSubject, KUnixTime tAuthTime,
	                                                   const std::vector<KString>& Methods);
	DEKAF2_PRIVATE void        SetPendingCookie (KRESTServer& HTTP, const AuthRequest& Req);
	/// non-destructive, read-only lookup of the parked request (shared lock); used to
	/// render the access-denied interstitial without consuming the pending entry.
	DEKAF2_PRIVATE AuthRequest ReadPendingCookie(KRESTServer& HTTP);
	/// atomically find+copy+erase the parked request under a single write lock and
	/// clear the handle cookie - the single consume point, so two concurrent resumes
	/// of the same handle cannot both mint a code (mirrors the atomic TakeCode).
	DEKAF2_PRIVATE AuthRequest TakePendingCookie(KRESTServer& HTTP);
	/// note that the parked request now waits for a stronger sign-in only
	DEKAF2_PRIVATE void        MarkPendingStepUp(KRESTServer& HTTP);
	/// name of the pending-authorize handle cookie; the "__Host-" prefix (which
	/// forces Secure + Path=/ + no Domain, defeating subdomain cookie injection) is
	/// only valid over HTTPS, so it is used exactly when cookies are marked Secure.
	DEKAF2_PRIVATE KStringView PendingCookieName() const
	{ return m_Config.bSecureCookies ? "__Host-oidc_authorize" : "oidc_authorize"; }
	DEKAF2_PRIVATE KString     LoggedInUser     (KRESTServer& HTTP); ///< sub from the OP session, or empty
	/// the OP login session behind the request's cookie; on success fills Out
	/// (username + tCreated, the authentication time used for the max_age / re-auth
	/// decision). @returns false if there is no cookie or the session is invalid/expired.
	DEKAF2_PRIVATE bool        CurrentSession   (KRESTServer& HTTP, KSession::Record& Out);
	/// build the client's redirect_uri carrying an OAuth error (e.g. login_required),
	/// preserving state — for the prompt=none path, which must not show a login screen.
	DEKAF2_PRIVATE KURL        ErrorRedirectURL (const AuthRequest& Req, KStringView sError);
	/// token and userinfo responses must not be cached (RFC 6749 5.1, RFC 6750 3)
	DEKAF2_PRIVATE void        NoStore          (KRESTServer& HTTP);
	DEKAF2_PRIVATE KString     SignJWT          (const KJSON& Payload) const;
	/// verify a JWT THIS OP issued: checks the signature against our own
	/// public key and that "iss" matches. Does NOT check expiry — the caller
	/// decides (userinfo rejects expired tokens, logout tolerates them).
	/// @param sJWT     the compact JWS
	/// @param Payload  receives the decoded payload on success
	/// @returns true if the signature and issuer are valid
	DEKAF2_PRIVATE bool        VerifyOwnJWT     (KStringView sJWT, KJSON& Payload) const;
	/// @param Methods how the user signed in, the "amr" claim of the id_token - none without
	/// @param sFamily the refresh token family (the authorization) the tokens belong to
	/// @param tAbsoluteExpiry when the family ends - no refresh token is issued beyond it
	/// @param ClientAccessTTL the access token lifetime of the client, zero for the general one
	DEKAF2_PRIVATE KJSON       IssueTokens      (KStringView sSubject, KStringView sClientID,
	                                             KStringView sScope, KStringView sNonce, KUnixTime tAuthTime,
	                                             const std::vector<KString>& Methods,
	                                             const KJSON& jClientClaims,
	                                             KStringView sFamily, KUnixTime tAbsoluteExpiry,
	                                             KDuration ClientAccessTTL);
	/// resolves and authenticates the client of a token request (RFC 6749 2.3, 3.2.1): the
	/// identity comes from client_id or the Basic user (both, if given, have to agree), a
	/// confidential client proves it with its secret. Fills Client on success and returns an
	/// empty string, else the OAuth error code (sDescription carries the reason):
	/// invalid_client or invalid_request
	DEKAF2_PRIVATE KString     AuthenticateClient(KRESTServer& HTTP, KStringView sFormClientID,
	                                              KStringView sFormClientSecret, ClientStore::Client& Client,
	                                              KString& sDescription);
	DEKAF2_PRIVATE void        TokenError       (KRESTServer& HTTP, KStringView sError, KStringView sDescription);
	DEKAF2_PRIVATE void        Redirect         (KRESTServer& HTTP, KStringView sURL);

	Config                        m_Config;
	std::shared_ptr<KSession>     m_LoginSession;
	std::shared_ptr<UserStore>    m_Users;
	std::shared_ptr<ClientStore>  m_Clients;
	std::shared_ptr<GrantStore>   m_Grants;
	SigningKey                    m_SigningKey;
	KJSON                         m_PublicJWK;   ///< precomputed public JWK for the JWKS endpoint
	/// server-side store of validated, pending /authorize requests, keyed by the
	/// random handle carried in the oidc_authorize cookie. Lets the login-resume
	/// path recover the request without trusting any client-supplied cookie data.
	KThreadSafe<std::unordered_map<KString, PendingAuth>> m_PendingAuth;

}; // KOpenIDServer

/// @}

DEKAF2_NAMESPACE_END
