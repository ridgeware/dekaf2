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

// kssod.cpp
//
// kssod - a minimal, persistent OpenID Connect *provider* (SSO server) built on
// dekaf2's KOpenIDServer. It issues id/access/refresh tokens via the
// authorization-code + PKCE flow and signs in any standards-compliant relying
// party (e.g. an app written with KOpenIDClient, see koidc_bff.cpp).
//
// Operator settings (a JSON file, --settings, see kssod_config.h): the mail
// relay. The admin UI shows it but cannot change it.
//
// Persistence (all in one SQLite file, --db):
//   * users    : KSSOdUserStore   (table kssod_users)
//                A TOTP secret has to be read back, so it is stored in clear, or
//                encrypted with a secret that the operator supplies (--secret or
//                KSSOD_SECRET). kssod creates that secret on request only
//                (--secret-create): no data depends on a file that the operator
//                does not know of.
//   * clients  : KSSOdClientStore (table kssod_clients)
//   * sessions : KSessionSQLiteStore behind a KSessionCachingStore
//                (the OP login sessions that make SSO work), filed under the
//                SHA-256 of the session token
//   * signing  : the private key that signs the tokens is persisted as PEM
//                (--signkey), so tokens stay verifiable across restarts. A new
//                key is an EC key on P-384, which signs ES384. A key file with
//                an EC key on P-256 signs ES256, one with an EC key on P-521
//                ES512, and one with an RSA key RS256. The
//                key id is the thumbprint of the key: when the key file is
//                lost or replaced, the new key has a new id, and the relying
//                parties ask for the keys again.
//   * grants   : KSSOdGrantStore - the refresh tokens (tables kssod_refresh_*),
//                as SHA-256 only. A restart must not sign every user out of
//                every application; --revoke-tokens and --revoke-all-tokens
//                end them on purpose.
// (Authorization codes are kept in memory - they live for seconds, and a
//  restart in the middle of a sign-in only costs one more try.)
//
// This file is the OpenID Connect / routing / authentication half of the sample.
// The HTML rendering lives in kssod_ui.{h,cpp} (built with the html:: KWebObjects
// and html::ui:: KWebUI C++ builders) - routes here call Render*() from there.
// Keeping the two apart lets each read as its own lesson: OIDC vs. KWebObjects.
//
// Try it:
//   kssod --http 8080 --demo
//   open http://localhost:8080/   then sign in as  admin / admin123  (admin)
//                                                or alice / alice123
//   discovery: http://localhost:8080/.well-known/openid-configuration
//
// Pre-seeded relying party with --demo:  demo-app / demo-secret
//   -> http://localhost:3000/auth/callback   (post-logout http://localhost:3000/)
//
// Passkeys: a signed-in user adds passkeys on the account page (confirmed with the
// password), and signs in with one from the login page, without a user name and
// without a second step (KWebAuthn, table kssod_passkeys). The relying party is the
// host of --issuer, so the browser has to reach the pages under that address.
// Browsers offer passkeys on https only, with the exception of http://localhost
// (--notls), and they may refuse them on a page with a certificate that they do not
// trust, as the self-signed one is. A new passkey has a key on P-384 (ES384) where
// the authenticator has that curve, and one on P-256 (ES256) otherwise.
// The password still signs in an account with passkeys, with its other second
// factors. A user can turn that off on the account page: the password then signs
// in only together with a passkey of the account, which the login asks for as
// its second step. Without the passkey, a mailed link that the user confirms with
// the password turns the requirement off again, or an administrator does.
//
// Every application has a level for the sign-in (see KSSOdSignIn), which an
// administrator chooses on the page of the application. "Relaxed" is the sign-in
// described so far. With "Passkey", an account that has a passkey signs in with
// it, its password alone is not enough. "High security" asks for the password and
// a passkey. The pages of kssod itself have a level of their own, in the settings.
// The login session keeps how its user signed in: an application with a higher
// level than the session has shown sends the user to the login page, which asks
// for what is missing.
// Where a passkey is asked for and the account has none, the user creates it
// during the sign-in. With "Passkey" that is an offer, made once, with "High
// security" there is no way around it. A passkey opens what the password does
// not, so the password alone does not get one: an account with a second factor
// has shown it in the sign-in, one without gets a link to its confirmed email
// address, and only an account that has neither creates the passkey with the
// password alone. The same holds on the account page, where an account that has
// a passkey adds another one only when it signed in with a passkey.
// A user without the passkey at hand gets a link by mail, to confirm with the
// password. Where an application or the pages of kssod ask for the passkey, the
// link creates a new one. Where only the account requires it, the link turns the
// requirement off. An account that kssod cannot mail gets the link for a new
// passkey from an administrator.
// The id_token says how the user signed in, in its claim "amr": "pwd" for the
// password, "otp" for a code (authenticator app, backup code or mail), "pop" and
// "user" for a passkey, and "mfa" for more than one factor, which a passkey is
// by itself. The names are registered ones, see s_sMethodPassword in
// kssod_store.h. A refresh token or a session from a version that did not keep
// the methods is not accepted for an application: the user signs in again.
//
// Without --demo, an empty database gets an administrator 'admin' without a
// password, and every start prints a setup link for it until it has one. New
// users choose their own password with a setup link as well: kssod mails it when
// the account has an address and a relay is set, else the administrator sees it
// once and passes it on.

#include "kssod_config.h"
#include "kssod_store.h"
#include "kssod_ui.h"  // the HTML rendering layer (this file stays OIDC-focused)
#include "kssod_watchdog.h"

#include <dekaf2/util/cli/koptions.h>
#include <dekaf2/time/duration/ktimer.h>       // KTimer: the watchdog's heartbeat
#include <dekaf2/rest/framework/krest.h>
#include <dekaf2/rest/framework/krestroute.h>
#include <dekaf2/rest/framework/krestserver.h>
#include <dekaf2/http/server/khttperror.h>
#include <dekaf2/http/protocol/khttp_header.h>
#include <dekaf2/net/tls/ktlscontext.h>
#include <dekaf2/crypto/auth/kopenidserver.h>
#include <dekaf2/crypto/auth/ksession.h>
#include <dekaf2/crypto/auth/bits/ksessionsqlitestore.h>
#include <dekaf2/crypto/auth/bits/ksessioncachingstore.h>
#include <dekaf2/crypto/auth/kpasswordhash.h>
#include <dekaf2/crypto/auth/ktotp.h>          // TOTP / HOTP / backup + email-OTP helpers
#include <dekaf2/crypto/auth/kwebauthn.h>      // passkeys
#include <dekaf2/crypto/encoding/kbase64.h>    // KBase64Url: the ID of a passkey in a form
#include <dekaf2/crypto/ec/keckey.h>           // KECKey: a new token signing key
#include <dekaf2/crypto/hash/kmessagedigest.h> // KSHA256 (pending-2FA token)
#include <dekaf2/crypto/random/krandom.h>      // kGetRandom (pending-2FA token)
#include <dekaf2/web/url/kurl.h>
#include <dekaf2/crypto/encoding/kencode.h>    // KEncode::URL for query values in redirects
#include <dekaf2/web/url/kuseragent.h>         // KHTTPUserAgent: browser/OS/device for the session list
#include <dekaf2/system/filesystem/kfilesystem.h> // the operator's settings file
#include <dekaf2/util/mail/kmail.h>
#include <dekaf2/util/mail/kmailspool.h>       // KMailSpool: asynchronous, disk-backed delivery
#include <dekaf2/data/json/kjson.h>
#include <dekaf2/core/format/kformat.h>
#include <dekaf2/core/strings/kwords.h>        // KSimpleSpacedWords: split free-text fields at whitespace
#include <dekaf2/core/strings/kcaseless.h>     // kCaselessEqual: Origin vs Host in the CSRF check
#include <dekaf2/core/errors/kerror.h>
#include <dekaf2/core/logging/klog.h>
#include <algorithm>                           // std::min/max (audit page size)
#include <map>
#include <memory>
#include <mutex>

using namespace dekaf2;

namespace {

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// In-memory store of half-finished logins: a user has passed the password step
/// but still owes a second factor. Keyed by an opaque token carried in the 2FA
/// form; entries expire so an abandoned prompt cannot be resumed indefinitely.
class PendingTwoFactorStore
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{
public:
	/// what we learn back about a pending login (bValid=false if unknown/expired)
	struct Pending
	{
		KString sUsername;
		KString sMethod;        ///< "totp", "email" or "passkey"
		KString sEmailCodeHash; ///< for "email": the hash of the code we mailed
		bool    bValid { false };
		std::vector<KString> Methods {}; ///< what the sign-in has shown before this step
		bool    bOptional { false };     ///< for "new-passkey": the user may go on without one
	};

	// Methods is what the sign-in has shown before the step, see KSSOdSignIn

	/// second factor is the authenticator app (verified against the stored secret)
	KString BeginTotp (KStringView sUsername, std::vector<KString> Methods)
	{
		return Insert(sUsername, "totp", {}, std::move(Methods));
	}
	/// second factor is a one-time code we emailed; we keep only its hash
	KString BeginEmail(KStringView sUsername, KStringView sCodeHash, std::vector<KString> Methods)
	{
		return Insert(sUsername, "email", sCodeHash, std::move(Methods));
	}
	/// the next step is a passkey of the account
	KString BeginPasskey(KStringView sUsername, std::vector<KString> Methods)
	{
		return Insert(sUsername, "passkey", {}, std::move(Methods));
	}
	/// the next step is a new passkey for the account
	/// @param bOptional the user may go on without one
	KString BeginNewPasskey(KStringView sUsername, std::vector<KString> Methods, bool bOptional)
	{
		return Insert(sUsername, "new-passkey", {}, std::move(Methods), bOptional);
	}

	/// look up a still-valid token without consuming it (so a wrong code can be
	/// retried within the TTL)
	Pending Peek(KStringView sToken)
	{
		std::lock_guard<std::mutex> Lock(m_Mutex);
		auto it = m_Pending.find(KString(sToken));
		if (it == m_Pending.end())                   return {};
		if (it->second.tExpires < KUnixTime::now()) { m_Pending.erase(it); return {}; }
		return Pending{ it->second.sUsername, it->second.sMethod, it->second.sEmailCodeHash, true, it->second.Methods,
		                it->second.bOptional };
	}

	/// replace the emailed code (used when the user asks to resend it) - refused
	/// after MaxResends, so a pending token cannot be used to flood a mailbox
	bool SetEmailCode(KStringView sToken, KStringView sCodeHash)
	{
		std::lock_guard<std::mutex> Lock(m_Mutex);
		auto it = m_Pending.find(KString(sToken));
		if (it == m_Pending.end()) return false;
		if (++it->second.iResends > MaxResends) return false;
		it->second.sEmailCodeHash = KString(sCodeHash);
		return true;
	}

	/// note the challenge of the passkey request that the browser runs now, for a
	/// passkey of the account or for a new one. It replaces the challenge of an
	/// earlier request of this login.
	bool SetChallenge(KStringView sToken, KStringView sChallenge)
	{
		std::lock_guard<std::mutex> Lock(m_Mutex);

		auto it = m_Pending.find(KString(sToken));

		if (it == m_Pending.end())
		{
			return false;
		}

		it->second.sChallenge = KString(sChallenge);

		return true;
	}

	/// take the challenge of the passkey request, which works once
	/// @return the challenge, empty if there is none
	KString TakeChallenge(KStringView sToken)
	{
		std::lock_guard<std::mutex> Lock(m_Mutex);

		auto it = m_Pending.find(KString(sToken));

		if (it == m_Pending.end())
		{
			return {};
		}

		KString sChallenge = std::move(it->second.sChallenge);
		it->second.sChallenge.clear();

		return sChallenge;
	}

	/// count a wrong code. A 6 digit code must not be guessable within the TTL:
	/// after MaxFailures the pending login is dropped, and the user starts over
	/// with the password. Returns false when the login was dropped.
	bool RegisterFailure(KStringView sToken)
	{
		std::lock_guard<std::mutex> Lock(m_Mutex);
		auto it = m_Pending.find(KString(sToken));
		if (it == m_Pending.end()) return false;
		if (++it->second.iFailures >= MaxFailures)
		{
			m_Pending.erase(it);
			return false;
		}
		return true;
	}

	void Consume(KStringView sToken)
	{
		std::lock_guard<std::mutex> Lock(m_Mutex);
		m_Pending.erase(KString(sToken));
	}

private:
	struct Entry
	{
		KString   sUsername;
		KString   sMethod;
		KString   sEmailCodeHash;
		KUnixTime tExpires;
		uint16_t  iFailures { 0 };
		uint16_t  iResends  { 0 };
		KString   sChallenge {};  ///< for "passkey" and "new-passkey": of the request that the browser runs
		std::vector<KString> Methods {};
		bool      bOptional { false };
	};

	static constexpr uint16_t MaxFailures { 5 };
	static constexpr uint16_t MaxResends  { 3 };

	KString Insert(KStringView sUsername, KStringView sMethod, KStringView sCodeHash, std::vector<KString> Methods,
	               bool bOptional = false)
	{
		KString sToken = KSHA256(kGetRandom(32)).HexDigest();
		std::lock_guard<std::mutex> Lock(m_Mutex);
		Sweep();
		auto& New     = m_Pending[sToken];
		New           = Entry{ KString(sUsername), KString(sMethod), KString(sCodeHash), KUnixTime::now() + m_TTL };
		New.Methods   = std::move(Methods);
		New.bOptional = bOptional;
		return sToken;
	}

	void Sweep()
	{
		auto tNow = KUnixTime::now();
		for (auto it = m_Pending.begin(); it != m_Pending.end(); )
		{
			it = (it->second.tExpires < tNow) ? m_Pending.erase(it) : std::next(it);
		}
	}

	std::mutex                 m_Mutex;
	std::map<KString, Entry>   m_Pending;
	KDuration                  m_TTL { std::chrono::minutes(5) };
};

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// The challenges of the passkey ceremonies in progress: handed to the browser
/// with the options, taken back with its response. A challenge works once and
/// expires. The challenge of a registration belongs to the signed-in user who
/// asked for it, the one of a sign-in to nobody yet.
class PendingPasskeyStore
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{
public:
	/// remember a challenge, for the user of a registration or with an empty name for a sign-in
	/// @return false if too many ceremonies are in progress
	bool Add(KStringView sChallenge, KStringView sUsername)
	{
		std::lock_guard<std::mutex> Lock(m_Mutex);

		auto tNow = KUnixTime::now();

		for (auto it = m_Pending.begin(); it != m_Pending.end(); )
		{
			it = (it->second.tExpires < tNow) ? m_Pending.erase(it) : std::next(it);
		}

		// anybody can ask for the options of a sign-in
		if (m_Pending.size() >= MaxPending)
		{
			return false;
		}

		m_Pending[KString(sChallenge)] = Entry{ KString(sUsername), tNow + m_TTL };

		return true;
	}

	/// take a challenge out of the store
	/// @return true if it was there, has not expired, and belongs to this user
	bool Take(KStringView sChallenge, KStringView sUsername)
	{
		std::lock_guard<std::mutex> Lock(m_Mutex);

		auto it = m_Pending.find(KString(sChallenge));

		if (it == m_Pending.end())
		{
			return false;
		}

		bool bValid = it->second.tExpires >= KUnixTime::now() && it->second.sUsername == sUsername;

		m_Pending.erase(it);

		return bValid;
	}

private:
	struct Entry
	{
		KString   sUsername;
		KUnixTime tExpires;
	};

	static constexpr std::size_t MaxPending { 10000 };

	std::mutex               m_Mutex;
	std::map<KString, Entry> m_Pending;
	KDuration                m_TTL { std::chrono::minutes(5) };
};

//-----------------------------------------------------------------------------
/// the origin of the pages of this server as browsers name it, from the issuer:
/// scheme, host, and the port if it is not the default of the scheme
KString OriginOf(KStringView sIssuer)
//-----------------------------------------------------------------------------
{
	auto iScheme = sIssuer.find("://");

	if (iScheme == KStringView::npos)
	{
		return sIssuer;
	}

	KString sOrigin = sIssuer.substr(0, sIssuer.find('/', iScheme + 3));

	sOrigin.MakeLower();

	if (sOrigin.starts_with("https://"))
	{
		sOrigin.remove_suffix(":443");
	}
	else if (sOrigin.starts_with("http://"))
	{
		sOrigin.remove_suffix(":80");
	}

	return sOrigin;

} // OriginOf

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// Failure counter with a sliding window, keyed by an arbitrary string (a user
/// name, a client IP, an email address). Slows password guessing and mail
/// flooding without permanent lockouts: after MaxFailures within Window the key
/// is refused until the window has passed.
class FailureThrottle
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{
public:
	FailureThrottle(uint16_t iMaxFailures, KDuration Window)
	: m_iMaxFailures(iMaxFailures), m_Window(Window) {}

	/// is the key currently permitted to try?
	bool Allowed(KStringView sKey)
	{
		std::lock_guard<std::mutex> Lock(m_Mutex);
		Sweep();
		auto it = m_Failures.find(KString(sKey));
		return it == m_Failures.end() || it->second.iCount < m_iMaxFailures;
	}

	/// record a failed attempt
	void Failure(KStringView sKey)
	{
		std::lock_guard<std::mutex> Lock(m_Mutex);
		auto& Entry = m_Failures[KString(sKey)];
		if (Entry.iCount == 0) Entry.tWindowStart = KUnixTime::now();
		++Entry.iCount;
	}

	/// forget the key (after a success)
	void Reset(KStringView sKey)
	{
		std::lock_guard<std::mutex> Lock(m_Mutex);
		m_Failures.erase(KString(sKey));
	}

private:
	struct Entry { KUnixTime tWindowStart; uint32_t iCount { 0 }; };

	void Sweep()
	{
		auto tNow = KUnixTime::now();
		for (auto it = m_Failures.begin(); it != m_Failures.end(); )
		{
			it = (it->second.tWindowStart + m_Window < tNow) ? m_Failures.erase(it) : std::next(it);
		}
	}

	std::mutex                m_Mutex;
	std::map<KString, Entry>  m_Failures;
	uint16_t                  m_iMaxFailures;
	KDuration                 m_Window;
};

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// The TOTP secret of an enrolment in progress, kept on the server between the
/// setup page and the confirming code - the browser only displays it, it does
/// not get to choose it.
class PendingTotpEnrolment
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{
public:
	/// mint a fresh secret for the user, replacing an unfinished one
	KString Begin(KStringView sUsername)
	{
		KString sSecret = KTOTP::Generate().Secret();
		std::lock_guard<std::mutex> Lock(m_Mutex);
		m_Pending[KString(sUsername)] = Entry{ sSecret, KUnixTime::now() + m_TTL };
		return sSecret;
	}

	/// the secret of an unfinished enrolment, or empty if there is none (or it expired)
	KString Get(KStringView sUsername)
	{
		std::lock_guard<std::mutex> Lock(m_Mutex);
		auto it = m_Pending.find(KString(sUsername));
		if (it == m_Pending.end()) return {};
		if (it->second.tExpires < KUnixTime::now()) { m_Pending.erase(it); return {}; }
		return it->second.sSecret;
	}

	void Consume(KStringView sUsername)
	{
		std::lock_guard<std::mutex> Lock(m_Mutex);
		m_Pending.erase(KString(sUsername));
	}

private:
	struct Entry { KString sSecret; KUnixTime tExpires; };

	std::mutex               m_Mutex;
	std::map<KString, Entry> m_Pending;
	KDuration                m_TTL { std::chrono::minutes(10) };
};

/// The cookie of a browser whose last sign-in was with a passkey: the login page
/// then asks for the passkey at once, instead of showing the form for user name
/// and password first. It says nothing about who signed in.
constexpr KStringView s_sPasskeyCookie = "kssod_passkey";

//-----------------------------------------------------------------------------
/// read the operator's secret for the TOTP secrets in the database: from the
/// file of --secret, else from the environment
/// @param sSource receives where the secret came from, for the messages
/// @param sError  receives what is wrong with the secret that was given
/// @returns the secret - empty if none is given, or with sError set
KString LoadSecret(KStringViewZ sSecretFile, KString& sSource, KString& sError)
//-----------------------------------------------------------------------------
{
	KString sSecret;

	if (!sSecretFile.empty())
	{
		sSource = sSecretFile;

		if (!kFileExists(sSecretFile))
		{
			sError = kFormat("the secret file {} does not exist", sSecretFile);
			return KString{};
		}

#ifdef DEKAF2_IS_UNIX
		if (kGetMode(sSecretFile) & 0077)
		{
			KErr.FormatLine("kssod: warning: {} holds the secret and can be read by others - chmod 600 it", sSecretFile);
		}
#endif

		sSecret = kReadAll(sSecretFile);
		sSecret.Trim();

		if (sSecret.empty())
		{
			sError = kFormat("the secret file {} is empty", sSecretFile);
			return KString{};
		}
	}
	else
	{
		sSource = "the environment variable KSSOD_SECRET";
		sSecret = kGetEnv("KSSOD_SECRET");
		sSecret.Trim();

		if (sSecret.empty())
		{
			// no secret given
			sSource.clear();
			return KString{};
		}
	}

	// the key derivation does not stretch a short secret
	if (sSecret.size() < 32)
	{
		sError = kFormat("the secret from {} is too short: it needs at least 32 random characters - --secret-create writes one", sSource);
		return KString{};
	}

	return sSecret;
}

//-----------------------------------------------------------------------------
/// hand the operator's secret to the user store, and say why it is not accepted
bool AcceptSecret(KSSOdUserStore& Users, KStringView sSecret, KStringView sSource, KStringView sDB)
//-----------------------------------------------------------------------------
{
	switch (Users.UseSecret(sSecret))
	{
		case KSSOdUserStore::SecretState::Accepted:
			return true;

		case KSSOdUserStore::SecretState::Mismatch:
			KErr.FormatLine("kssod: the secret from {} is not the one that the TOTP secrets in {} are encrypted with - if that one is lost, see --secret-lost", sSource, sDB);
			return false;

		case KSSOdUserStore::SecretState::Failed:
			KErr.FormatLine("kssod: cannot check the secret from {} against {}", sSource, sDB);
			return false;
	}

	return false;
}

//-----------------------------------------------------------------------------
/// verify a TOTP code and accept each time step only once (RFC 6238 5.2): a code
/// that was observed - shoulder surfing, a phishing relay - cannot be replayed
/// within its validity window
bool VerifyTotpOnce(KSSOdUserStore& Users, KStringView sUsername, KStringView sCode)
//-----------------------------------------------------------------------------
{
	KTOTP Totp(Users.GetTotpSecret(sUsername));

	if (Totp.empty() || !Totp.Verify(sCode))
	{
		return false;
	}

	// the code is valid - find the time step it belongs to (Verify() accepted one of
	// the three around now) and let the store accept that step once
	KString sNormalized(sCode);
	sNormalized.Replace(" ", "");
	sNormalized.Replace("-", "");

	auto tNow    = KUnixTime::now();
	auto iPeriod = Totp.GetPeriod();

	for (int iSkew = -1; iSkew <= 1; ++iSkew)
	{
		KUnixTime tStep = tNow + KDuration(std::chrono::seconds(iSkew * iPeriod));

		if (Totp.FormatCode(tStep) == sNormalized)
		{
			return Users.AcceptTotpStep(sUsername, tStep.to_time_t() / iPeriod);
		}
	}

	return false;

} // VerifyTotpOnce

} // anonymous namespace

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// The outgoing mail path: a KMailSpool, which delivers at once when the relay
/// answers, spools to disk when it does not, retries with growing delays and
/// picks spooled mail up again after a restart. Configured once at startup from
/// the operator's relay; without a relay there is no spool and mail is refused.
/// One per process (a spool directory has exactly one owner), hence the accessor.
class Mailer
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{
public:
	void Configure(KString sSpoolDir, const KSSOdSettingsStore::Smtp& Smtp)
	{
		std::lock_guard<std::mutex> Lock(m_Mutex);
		m_Spool.reset();   // the old instance spools what it still holds
		if (!Smtp.IsConfigured()) return;

		KMailSpool::Options Options;
		Options.sSpoolDir = std::move(sSpoolDir);
		Options.Relay     = KURL(Smtp.sURL);
		Options.sUsername = Smtp.sUser;
		Options.sPassword = Smtp.sPass;
		m_Spool = std::make_unique<KMailSpool>(std::move(Options));
	}

	/// queue for delivery; false (with sError) only if there is no relay or the
	/// mail is malformed - delivery itself is asynchronous from here on
	bool Queue(KMail Mail, KString& sError)
	{
		std::lock_guard<std::mutex> Lock(m_Mutex);
		if (!m_Spool)
		{
			sError = "email is not configured";
			return false;
		}
		if (!m_Spool->Add(std::move(Mail)))
		{
			sError = "mail rejected by the spool";
			return false;
		}
		return true;
	}

	std::size_t Pending()
	{
		std::lock_guard<std::mutex> Lock(m_Mutex);
		return m_Spool ? m_Spool->GetQueueSize() : 0;
	}

private:
	std::mutex                  m_Mutex;
	std::unique_ptr<KMailSpool> m_Spool;

}; // Mailer

Mailer& OutgoingMail()
{
	static Mailer s_Mailer;
	return s_Mailer;
}

//-----------------------------------------------------------------------------
/// compose a plaintext email; the whole message is also logged at debug level so
/// a demo install without a real relay can still read the link/code from the log
KMail ComposeMail(const KSSOdSettingsStore::Smtp& Smtp, KStringView sTo, KStringView sSubject, KStringView sBody)
//-----------------------------------------------------------------------------
{
	kDebug(1, "outgoing mail to <{}>: {}\n{}", sTo, sSubject, sBody);

	KMail Mail;
	Mail.From(Smtp.sFrom, Smtp.sFromName);
	Mail.To(KString(sTo));
	Mail.Subject(KString(sSubject));
	Mail.Message(KString(sBody));
	return Mail;

} // ComposeMail

//-----------------------------------------------------------------------------
/// queue a plaintext email for delivery through the spool; fills sError only
/// when there is no relay or the mail is malformed (see Mailer::Queue)
bool SendMail(const KSSOdSettingsStore::Smtp& Smtp, KStringView sTo,
              KStringView sSubject, KStringView sBody, KString& sError)
//-----------------------------------------------------------------------------
{
	if (!Smtp.IsConfigured())
	{
		sError = "email is not configured";
		return false;
	}
	return OutgoingMail().Queue(ComposeMail(Smtp, sTo, sSubject, sBody), sError);

} // SendMail

//-----------------------------------------------------------------------------
/// send synchronously, bypassing the spool - only for the admin's test mail,
/// whose whole point is an immediate verdict on the relay
bool SendMailNow(const KSSOdSettingsStore::Smtp& Smtp, KStringView sTo,
                 KStringView sSubject, KStringView sBody, KString& sError)
//-----------------------------------------------------------------------------
{
	if (!Smtp.IsConfigured())
	{
		sError = "email is not configured";
		return false;
	}
	KMail Mail = ComposeMail(Smtp, sTo, sSubject, sBody);
	if (!Mail.Send(KURL(Smtp.sURL), Smtp.sUser, Smtp.sPass))
	{
		sError = Mail.Error();
		return false;
	}
	return true;

} // SendMailNow

namespace {


//-----------------------------------------------------------------------------
/// the user behind the current OP login session, or empty if not signed in
KString CurrentUser(KRESTServer& HTTP, KSession& Session)
//-----------------------------------------------------------------------------
{
	KStringView sToken = HTTP.GetCookie(Session.GetCookieName());
	if (sToken.empty()) return {};
	KSession::Record Record;
	if (!Session.Validate(sToken, &Record)) return {};
	return Record.sUsername;
}

//-----------------------------------------------------------------------------
/// the current OP login session
/// @return false if not signed in
bool CurrentSession(KRESTServer& HTTP, KSession& Session, KSession::Record& Record)
//-----------------------------------------------------------------------------
{
	KStringView sToken = HTTP.GetCookie(Session.GetCookieName());

	return !sToken.empty() && Session.Validate(sToken, &Record);
}

//-----------------------------------------------------------------------------
/// A login session that a sign-in can add to: its user is on the way to an
/// application, or to the pages of kssod itself, that may ask for more than the
/// session has shown.
struct StepUp
//-----------------------------------------------------------------------------
{
	KString              sUsername;
	KString              sClientID;  ///< the application, empty for the pages of kssod itself
	std::vector<KString> Methods;    ///< what the session has shown
	KSSOdSignIn::Missing Missing { KSSOdSignIn::Nothing }; ///< what it lacks there
	bool                 bValid  { false };
};

/// what it takes to add a passkey to an account, beyond its password
enum class PasskeyProof
{
	Enough,   ///< the sign-in has shown it
	Passkey,  ///< a sign-in with a passkey of the account
	SignIn,   ///< a sign-in with the second factor of the account
	MailLink  ///< a link to the email address of the account
};

#if DEKAF2_HAS_USER_AGENT_PARSER
//-----------------------------------------------------------------------------
/// human label for a parsed device type (the yaml-free fast classifier)
KStringView DeviceTypeName(KHTTPUserAgent::DeviceType Type)
//-----------------------------------------------------------------------------
{
	switch (Type)
	{
		case KHTTPUserAgent::DeviceType::Desktop: return "Desktop";
		case KHTTPUserAgent::DeviceType::Mobile:  return "Mobile";
		case KHTTPUserAgent::DeviceType::Tablet:  return "Tablet";
		case KHTTPUserAgent::DeviceType::Unknown: break;
	}
	return {};
}
#endif

//-----------------------------------------------------------------------------
/// build the renderable session list for a user, marking the request's own
/// session and taking the session ID as the revoke id
std::vector<SessionView> SessionViewsFor(KRESTServer& HTTP, KSession& Session, KStringView sUser)
//-----------------------------------------------------------------------------
{
	std::vector<SessionView> Out;
	KString sCurrentID = KSession::GetSessionID(HTTP.GetCookie(Session.GetCookieName()));

	for (const auto& Rec : Session.ListSessionsFor(sUser))
	{
		SessionView V;
		// the revoke id is the session ID, a hash of the token: stable, opaque,
		// safe in HTML - the token (the live credential) is not even stored
		V.sRevokeID = Rec.sID;

#if DEKAF2_HAS_USER_AGENT_PARSER
		if (!Rec.sUserAgent.empty())
		{
			KHTTPUserAgent UA(Rec.sUserAgent);
			V.sBrowser = UA.GetBrowser().GetString();
			V.sOS      = UA.GetOS().GetString();
			V.sDevice  = DeviceTypeName(UA.GetDeviceType());
		}
#endif

		V.sClientIP   = Rec.sClientIP;
		V.sSignedIn   = Rec.tCreated.to_string();
		V.sLastActive = Rec.tLastSeen.to_string();
		V.bCurrent    = (Rec.sID == sCurrentID);
		Out.push_back(std::move(V));
	}
	return Out;
}

/// the longest access token lifetime that an app can get of its own
const KDuration MaxClientAccessTTL { chrono::hours(24) };

//-----------------------------------------------------------------------------
/// Reads the access token lifetime of an app from its form field. A bare number
/// counts as minutes, as in the field for the re-authentication, a unit suffix
/// (30m / 1h / 2h30m) parses as a duration.
/// @return false if the value is no duration or exceeds MaxClientAccessTTL. An
/// empty field is valid and gives zero: the app takes the general lifetime.
bool ParseClientAccessTTL(KString sValue, KDuration& AccessTTL)
//-----------------------------------------------------------------------------
{
	AccessTTL = KDuration::zero();

	sValue.Trim();
	sValue.MakeLowerASCII();

	if (sValue.empty())
	{
		return true;
	}

	if (KASCII::kIsDigit(sValue.back()))
	{
		sValue += 'm';
	}

	auto Duration = kParseDuration(sValue);

	// kParseDuration yields zero for a string that it cannot parse, and a lifetime
	// of zero is written as an empty field
	if (Duration <= KDuration::zero() || Duration > MaxClientAccessTTL)
	{
		return false;
	}

	AccessTTL = Duration;

	return true;

} // ParseClientAccessTTL

//-----------------------------------------------------------------------------
/// gate an admin-only route. On success returns true and fills sUserOut.
/// Not signed in -> 302 to /login (throws). Signed in but not admin -> 403 page.
bool GateAdmin(KRESTServer& HTTP, KSession& Session, KSSOdUserStore& Users, KString& sUserOut)
//-----------------------------------------------------------------------------
{
	sUserOut = CurrentUser(HTTP, Session);
	if (sUserOut.empty())
	{
		HTTP.Response.Headers.Set(KHTTPHeader::LOCATION, "/login");
		throw KHTTPError(KHTTPError::H302_MOVED_TEMPORARILY, "");
	}
	if (!Users.IsAdmin(sUserOut))
	{
		RenderForbidden(HTTP, sUserOut); // the 403 page lives in the UI layer
		return false;
	}
	return true;
}

} // anonymous namespace

//-----------------------------------------------------------------------------
int main(int argc, char** argv)
//-----------------------------------------------------------------------------
{
	try
	{
		KOptions Options(true, argc, argv, KLog::STDOUT, /*bThrow=*/true);
		Options.SetBriefDescription("kssod - an OpenID Connect provider (SSO server)");

		KREST::Options Settings;

		KString sConfigDir = kGetConfigPath();

		Settings.iPort                = Options("http <port>           : TCP port to bind to (default 8080)", 8080);
		bool     bNoTLS               = Options("notls                 : serve plain HTTP instead of TLS — also disables Secure cookies; for local testing only", false);
		KString  sIssuer              = Options("issuer <url>          : public issuer base URL (default http(s)://localhost:<port>)",
		                                        kFormat("{}://localhost:{}", !bNoTLS ? "https" : "http", Settings.iPort));
		KString  sName                = Options("name <text>           : the name of this sign-in service, as its pages, its mails, the authenticator apps and the passkeys show it (default kssod) - choose it before the first users set up an authenticator app or a passkey, those keep the name they were set up with", "");
		KString  sDB                  = Options("db <path>             : SQLite database file", kFormat("{}/kssod.sqlite", sConfigDir));
		KString  sKeyFile             = Options("signkey <path>        : token signing key (PEM): an EC key on P-384, P-256 or P-521 (ES384, ES256, ES512) or an RSA key (RS256); a key on P-384 is generated if missing", kFormat("{}/kssod.key", sConfigDir));
		KString  sSpoolDir            = Options("spool <dir>           : mail spool directory - undeliverable mail waits here and survives restarts", kFormat("{}/spool", sConfigDir));
		Settings.iMaxConnections      = Options("n <max>               : max parallel connections (default 25)", 25);
//		Settings.iMaxKeepaliveRounds  = Options("keepalive <maxrounds> : max keepalive rounds (default 10, 0 == off)", 10);
		Settings.Timeout              = chrono::seconds(Options("timeout <seconds> : server timeout (default 5)", 5).UInt16());
		double dRateLimit             = Options("ratelimit <req/s>     : per-IP request rate limit, e.g. 10 or 0.5 (default 0 == off)", 0.0);
		uint16_t iRateBurst           = Options("rateburst <count>     : rate limit burst size (default 10)", 10);
		uint16_t iConnLimit           = Options("connlimit <max>       : per-IP max concurrent connections (default 0 == off)", 0);
		KString  sTrustedProxies      = Options("trusted-proxies <list>: comma-separated IPs/CIDRs of trusted reverse proxies, for X-Forwarded-For — record the real client IP instead of the proxy's, e.g. 172.31.0.0/16 (default none)", "");
		KString  sTraceSources        = Options("trace-sources <list>  : comma-separated IPs/CIDRs of callers whose header traceparent (W3C Trace Context) continues their trace, e.g. the apps that call /token - behind --trusted-proxies the client counts, not the proxy (default none: every request starts a trace of its own)", "");
		KString  sAuditMirror         = Options("auditlog <path>       : mirror the audit trail (see /admin/audit) as JSON lines to this file, '-' for stdout (default: no mirror)", "");
		KDuration AuditKeep           = chrono::days(Options("audit-keep <days>     : delete audit records older than this many days at startup (default 365, 0 = keep forever)", 365));
		KStringViewZ sMaxBody         = Options("maxbody <size>        : max request body size, supports k/M/G suffixes (default 1M, 0 == unlimited)", "1M");
		Settings.sCert                = Options("cert <file>           : TLS certificate filepath (.pem), defaults to self-signed ephemeral cert", "");
		Settings.sKey                 = Options("key <file>            : TLS private key filepath (.pem), defaults to ephemeral key", "");
		Settings.bStoreEphemeralCert  = Options("persist               : should a self-signed cert be persisted to disk and reused at next start?", false);
		Settings.sTLSPassword         = Options("tlspass <pass>        : TLS certificate password, if any", "");
		Settings.sAllowedCipherSuites = Options("ciphers <suites>      : colon delimited list of permitted cipher suites for TLS (check your OpenSSL documentation for values), defaults to \"PFS\", which selects all suites with Perfect Forward Secrecy and GCM or POLY1305", "PFS");
		std::vector<KStringViewZ> ACMEDomains = Options("acme <domain>    : obtain and renew the TLS certificate for <domain> via ACME / Let's Encrypt (repeatable) - the CA connects to port 443 of the domain, which must reach this server; set --issuer to the same domain", std::vector<KStringViewZ>{});
		Settings.sACMEContact         = Options("acmecontact <mailto>  : ACME account contact, e.g. mailto:admin@example.com", "");
		Settings.sACMEDirectoryURL    = Options("acmedir <url>         : ACME directory URL, default Let's Encrypt production", "");
		Settings.sACMEStorage         = Options("acmestore <directory> : storage for the ACME account key and certificate, default the TLS config directory", "");
		Settings.bACMEVerifyTLS       =!Options("acmenoverify          : do not verify the ACME directory's CA (test servers like Pebble)", false);
		KString  sSessionIdle         = Options("session-idle <dur>    : sign-in session idle timeout, suffixes s/m/h/d/w (default 30m)", "30m");
		KString  sSessionMax          = Options("session-max <dur>     : sign-in session absolute lifetime, suffixes s/m/h/d/w (default 8h)", "8h");
		KString  sAccessTTL           = Options("access-ttl <dur>      : access token lifetime for apps without one of their own, suffixes s/m/h (default 5m)", "5m");
		KString  sSettingsFile        = Options("settings <file>       : operator settings (JSON) with the mail relay, which the admin UI cannot change (default config.json in the config directory)", "");
		bool     bDemo                = Options("demo                  : on an empty database, create demo users with known passwords (admin/admin123, alice/alice123) and the demo app - for local tests only", false);
		KString  sReleaseName         = Options("release <username>    : allow the name of a deleted account for a new account again, then exit - apps that knew the deleted account take the new one for the same user", "");
		KString  sRevokeTokensOf      = Options("revoke-tokens <username> : end all refresh tokens of the user, then exit - the name counts without regard to case; works beside a running kssod; the apps ask for a new sign-in once their access tokens have run out, within minutes", "");
		bool     bRevokeAllTokens     = Options("revoke-all-tokens     : end all refresh tokens of all users, then exit - what a restart did before the tokens were kept in the database", false);
		KString  sSecretFile          = Options("secret <file>         : store the TOTP secrets in the database encrypted, with the secret in this file - at least 32 random characters, see --secret-create; the secret may also come in the environment variable KSSOD_SECRET. kssod only reads it: keep a copy apart from the database and its backups, without the secret every user has to set up the authenticator app again (default: the TOTP secrets are stored in clear)", "");
		KString  sSecretCreate        = Options("secret-create <file>  : write a new random secret for --secret into this file, then exit - a file that exists is left as it is", "");
		bool     bSecretOff           = Options("secret-off            : with the secret: store the TOTP secrets in clear again, then exit - also the first step to change the secret; stop kssod before", false);
		bool     bSecretLost          = Options("secret-lost           : the secret is lost: forget it, then exit, and kssod starts without it again - the TOTP secrets it encrypted stay unreadable, their users sign in with a backup code or have the second factor reset, and set up the authenticator app again; stop kssod before", false);

		if (Options.Terminate())
		{
			return 0;
		}

		sName.Trim();
		SetServiceName(sName);

		// --- operator action without the database ----------------------------
		if (!sSecretCreate.empty())
		{
			if (kExists(sSecretCreate))
			{
				KErr.FormatLine("kssod: {} exists already - a secret is not overwritten, the TOTP secrets that it encrypted would be lost", sSecretCreate);
				return 1;
			}

			// 48 random bytes, in 64 characters
			if (!kWriteFile(sSecretCreate, kFormat("{}\n", KBase64Url::Encode(kGetRandom(48))), 0600))
			{
				KErr.FormatLine("kssod: cannot write {}", sSecretCreate);
				return 1;
			}

			KOut.FormatLine(":: wrote a new secret to {} - start kssod with --secret {}", sSecretCreate, sSecretCreate);
			KOut.FormatLine(":: keep a copy of it apart from the database and its backups: without the secret every user has to set up the authenticator app again");
			return 0;
		}

		const bool bSettingsFileGiven = !sSettingsFile.empty();
		if (!bSettingsFileGiven) sSettingsFile = KSSOdOperatorConfig::DefaultPath();

		// TLS is the default, like every other dekaf2 HTTP server: an ephemeral
		// self-signed cert is created when none is given; --cert/--key supply a
		// real one; --notls opts out into plain HTTP. bCreateEphemeralCert is the
		// "make one up if no real cert was loaded" fallback (KREST still loads
		// --cert/--key when present). bTLS is the effective TLS state, used to
		// gate Secure cookies and the issuer scheme: the server serves TLS unless
		// --notls was given without a real cert.
		Settings.bCreateEphemeralCert = !bNoTLS;
		const bool bTLS = !bNoTLS || !Settings.sCert.empty() || !Settings.sKey.empty();

		// the server and the TLS clients of this process take the key exchange groups of
		// OpenSSL, not those of a TLS policy of the system: the list of OpenSSL has the
		// hybrid group X25519MLKEM768. An OpenSSL before 3.5 does not know the name
		// DEFAULT and keeps its groups.
		KTLSContext::SetDefaultGroups("DEFAULT");

		// automatic certificates via ACME - the server starts with the configured or
		// the self-signed cert and switches once the certificate is issued
		for (auto& sDomain : ACMEDomains)
		{
			Settings.ACMEDomains.push_back(sDomain);
		}

		if (!Settings.ACMEDomains.empty() && !bTLS)
		{
			KErr.FormatLine("kssod: --acme needs a TLS server - do not combine it with --notls");
			return 1;
		}

		if (dRateLimit > 0) Settings.SetRateLimit(dRateLimit, iRateBurst);
		if (iConnLimit > 0) Settings.SetConnectionLimit(iConnLimit);
		// Trust the configured reverse proxies so GetRemoteIP() walks past them in
		// X-Forwarded-For to the real client. Deliberately CLI-only: this is the
		// trust boundary for client-IP spoofing and belongs to whoever controls
		// the deployment topology, not to the admin web session.
		if (!sTrustedProxies.empty()) Settings.AddTrustedProxies(sTrustedProxies);

		// every request gets a trace id, which the log lines of the request show (the
		// first 16 hex digits) - a request of a trace source continues the trace of its
		// caller, so that its lines can be found together with the caller's
		Settings.Trace = sTraceSources.empty() ? KRESTServer::Options::TraceMode::Start
		                                       : KRESTServer::Options::TraceMode::Continue;
		Settings.AddTraceSources(sTraceSources);
		KLog::getInstance().SetShowTraceID(true);

		Settings.iMaxRequestBodySize = kFromBinarySize(sMaxBody);

		// --- browser-facing hardening ----------------------------------------
		// an identity provider's pages must not be framed (clickjacking of the login
		// and consent screens), must not leak their URLs (they may carry one-time
		// tokens) to other sites, and must not linger in caches
		Settings.AddHeader(KHTTPHeader::X_FRAME_OPTIONS,  "DENY");
		Settings.AddHeader("content-security-policy",     "frame-ancestors 'none'");
		Settings.AddHeader("referrer-policy",             "no-referrer");
		Settings.AddHeader(KHTTPHeader::CACHE_CONTROL,    "no-store");

		// Cross-site request forgery: every state change below is a POST that is
		// authenticated by the session cookie. SameSite=Lax keeps the cookie off
		// cross-site POSTs in current browsers, but not in all, and not within the
		// first minutes after it was set. Browsers label the origin of a request
		// with Fetch Metadata and Origin - a POST to the UI has to come from our
		// own pages. The token endpoint is exempt: relying parties call it.
		//
		// "Our own pages" is judged by the public host of this request, which is
		// not necessarily the Host header: a reverse proxy may have rewritten that
		// to the upstream address (Caddy does since 2.11 for HTTPS upstreams, nginx
		// always did). Trusted proxies hand us the original host in X-Forwarded-Host
		// (see --trusted-proxies); the issuer is accepted as well, being the one
		// public address an identity provider has by definition.
		Settings.PostRouteCallback = [&sIssuer](KRESTServer& HTTP)
		{
			if (HTTP.Request.Method != KHTTPMethod::POST || HTTP.Request.Resource.Path.get() == "/token")
			{
				return;
			}

			// Fetch Metadata is set by the browser and cannot be influenced by a page,
			// so where it is present it decides alone. same-origin: our own page,
			// none: a URL the user typed or bookmarked.
			KStringView sSite = HTTP.Request.Headers.Get("sec-fetch-site");

			if (!sSite.empty())
			{
				if (sSite != "same-origin" && sSite != "none")
				{
					throw KHTTPError { KHTTPError::H4xx_FORBIDDEN, "cross-site request rejected" };
				}
				return;
			}

			// browsers without Fetch Metadata still send the Origin of a form post - it
			// has to name the host the request was sent to. "null" is not an origin: it
			// is what a page with Referrer-Policy: no-referrer (ours, but also any
			// attacker's) makes the browser send, so it cannot vouch for anything.
			KStringView sOrigin = HTTP.Request.Headers.Get(KHTTPHeader::ORIGIN);

			if (sOrigin.empty())
			{
				return;
			}

			auto HostPort = [](const url::KDomain& Domain, const url::KPort& Port) -> KString
			{
				KString sHostPort = Domain.get();
				if (!sHostPort.empty() && !Port.empty()) sHostPort += kFormat(":{}", Port.get());
				return sHostPort;
			};

			KURL    Origin(sOrigin);
			KString sOriginHost = HostPort(Origin.Domain, Origin.Port);

			// the public host of this request: forwarded by a trusted proxy, else the Host header
			const auto& Forwarded   = HTTP.Request.GetRemoteHost();
			KString     sPublicHost = HostPort(Forwarded.Domain, Forwarded.Port);
			if (sPublicHost.empty()) sPublicHost = HTTP.Request.Headers.Get(KHTTPHeader::HOST);

			KURL    Issuer(sIssuer);
			KString sIssuerHost = HostPort(Issuer.Domain, Issuer.Port);

			if (sOrigin == "null" || sOriginHost.empty()
			    || (!kCaselessEqual(sOriginHost, sPublicHost) && !kCaselessEqual(sOriginHost, sIssuerHost)))
			{
				throw KHTTPError { KHTTPError::H4xx_FORBIDDEN, "cross-site request rejected" };
			}
		};

		// --- schema ----------------------------------------------------------
		KString sError;
		if (!KSSOdInitDatabase(sDB, sError))
		{
			KErr.FormatLine("kssod: {}", sError);
			return 1;
		}

#ifdef DEKAF2_IS_UNIX
		// a new database is created for its owner only, one from before may be open
		// to others - unless its directory keeps them out
		if ((kGetMode(sDB) & 0077) && (kGetMode(KString(kDirname(sDB))) & 0077))
		{
			KErr.FormatLine("kssod: warning: {} holds the accounts and can be read by others - chmod 600 it, and its -wal and -shm files", sDB);
		}
#endif

		// --- the operator's secret for the TOTP secrets ----------------------
		KString sSecretSource;
		KString sSecret = LoadSecret(sSecretFile, sSecretSource, sError);

		if (!sError.empty())
		{
			KErr.FormatLine("kssod: {}", sError);
			return 1;
		}

		if (bSecretLost)
		{
			KSSOdUserStore Users(sDB);

			if (!Users.HasSecretCheck())
			{
				KErr.FormatLine("kssod: the TOTP secrets in {} are not encrypted with a secret", sDB);
				return 1;
			}

			if (!sSecret.empty() && Users.UseSecret(sSecret) == KSSOdUserStore::SecretState::Accepted)
			{
				KErr.FormatLine("kssod: the secret from {} is the right one, it is not lost - see --secret-off to store the TOTP secrets in clear again", sSecretSource);
				return 1;
			}

			std::size_t iAccounts = Users.CountEncryptedTotp();

			if (!Users.ForgetSecret())
			{
				KErr.FormatLine("kssod: cannot write to {}", sDB);
				return 1;
			}

			KSSOdAuditStore(sDB, sAuditMirror).Write("operator.secret.forget", "ok", "", "*", "", "", KJSON{ { "accounts", iAccounts } });
			KOut.FormatLine(":: forgot the secret - {} account{} cannot use the authenticator app until it is set up again",
			                iAccounts, iAccounts == 1 ? "" : "s");
			return 0;
		}

		if (bSecretOff)
		{
			if (sSecret.empty())
			{
				KErr.FormatLine("kssod: --secret-off needs the secret: give it with --secret <file> or in KSSOD_SECRET");
				return 1;
			}

			KSSOdUserStore Users(sDB);

			if (!Users.HasSecretCheck())
			{
				KErr.FormatLine("kssod: the TOTP secrets in {} are not encrypted with a secret", sDB);
				return 1;
			}

			if (!AcceptSecret(Users, sSecret, sSecretSource, sDB))
			{
				return 1;
			}

			std::size_t iDecrypted  { 0 };
			std::size_t iUnreadable { 0 };

			if (!Users.RemoveEncryption(iDecrypted, iUnreadable))
			{
				KErr.FormatLine("kssod: cannot write to {}", sDB);
				return 1;
			}

			KSSOdAuditStore(sDB, sAuditMirror).Write("operator.secret.off", "ok", "", "*", "", "",
			                                         KJSON{ { "accounts", iDecrypted }, { "unreadable", iUnreadable } });
			KOut.FormatLine(":: the TOTP secret{} of {} account{} {} stored in clear again",
			                iDecrypted == 1 ? "" : "s", iDecrypted, iDecrypted == 1 ? "" : "s", iDecrypted == 1 ? "is" : "are");

			if (iUnreadable > 0)
			{
				KOut.FormatLine(":: {} account{} had a TOTP secret from another secret, which stays unreadable",
				                iUnreadable, iUnreadable == 1 ? "" : "s");
			}

			return 0;
		}

		// --- operator action instead of the server ---------------------------
		if (!sReleaseName.empty())
		{
			KSSOdUserStore Users(sDB);
			if (!Users.ReleaseUsername(sReleaseName))
			{
				KErr.FormatLine("kssod: '{}' is not the name of a deleted account", sReleaseName);
				return 1;
			}
			KSSOdAuditStore(sDB, sAuditMirror).Write("operator.username.release", "ok", "", sReleaseName, "", "");
			KOut.FormatLine(":: '{}' may be used for a new account again", sReleaseName);
			return 0;
		}

		if (bRevokeAllTokens)
		{
			std::size_t iTokens = KSSOdGrantStore(sDB).RevokeAllRefreshTokens();
			KSSOdAuditStore(sDB, sAuditMirror).Write("operator.tokens.revoke", "ok", "", "*", "", "", KJSON{ { "refresh_tokens", iTokens } });
			KOut.FormatLine(":: ended {} refresh token{}", iTokens, iTokens == 1 ? "" : "s");
			return 0;
		}

		if (!sRevokeTokensOf.empty())
		{
			// The name of an account is case sensitive, but the operator need not know
			// how the user spelled it: 'Alice' ends the tokens of 'alice' as well, and
			// of every other account that differs by case only.
			KSSOdGrantStore Grants(sDB);
			auto Subjects = Grants.FindSubjects(sRevokeTokensOf);

			if (Subjects.empty())
			{
				// nothing to end: tell a user without tokens from a name that is wrong
				KString sLowerName = sRevokeTokensOf.ToLower();
				bool    bKnown { false };

				for (const auto& User : KSSOdUserStore(sDB).List())
				{
					if (User.sUsername.ToLower() == sLowerName)
					{
						bKnown = true;
						break;
					}
				}

				if (!bKnown)
				{
					KErr.FormatLine("kssod: '{}' is not the name of an account", sRevokeTokensOf);
					return 1;
				}

				KOut.FormatLine(":: '{}' has no refresh tokens", sRevokeTokensOf);
				return 0;
			}

			KSSOdAuditStore Audit(sDB, sAuditMirror);

			for (const auto& sSubject : Subjects)
			{
				std::size_t iTokens = Grants.RevokeRefreshTokensOf(sSubject);
				Audit.Write("operator.tokens.revoke", "ok", "", sSubject, "", "", KJSON{ { "refresh_tokens", iTokens } });
				KOut.FormatLine(":: ended {} refresh token{} of '{}'", iTokens, iTokens == 1 ? "" : "s", sSubject);
			}

			return 0;
		}

		// --- persistent token signing key ------------------------------------
		// The type of the key selects the signature algorithm. An existing key
		// is never replaced: the relying parties know its id.
		KOpenIDServer::SigningKey SigningKey;

		if (kFileExists(sKeyFile))
		{
			if (!SigningKey.CreateFromPEM(kReadAll(sKeyFile)))
			{
				KErr.FormatLine("kssod: {} holds no token signing key - it has to be a private RSA key, or a private EC key on P-256, P-384 or P-521", sKeyFile);
				return 1;
			}

			KOut.FormatLine(":: loaded {} signing key from {}", SigningKey.GetJWSAlgorithm(), sKeyFile);
		}
		else
		{
			KECKey NewKey(KECKey::Curve::P384);

			if (NewKey.empty())
			{
				KErr.FormatLine("kssod: could not generate a signing key");
				return 1;
			}

			if (!kWriteFile(sKeyFile, NewKey.GetPEM(true), 0600))
			{
				KErr.FormatLine("kssod: warning: could not persist signing key to {}", sKeyFile);
			}

			SigningKey = std::move(NewKey);
			KOut.FormatLine(":: generated a new {} signing key -> {}", SigningKey.GetJWSAlgorithm(), sKeyFile);
		}

		// --- stores ----------------------------------------------------------
		auto pUsers    = std::make_shared<KSSOdUserStore>(sDB);
		auto pClients  = std::make_shared<KSSOdClientStore>(sDB);
		auto pGrants   = std::make_shared<KSSOdGrantStore>(sDB);
		// what ran out while kssod was down
		pGrants->PurgeExpired(KUnixTime::now());
		KOut.FormatLine(":: {} refresh tokens carried over", pGrants->CountRefreshTokens());
		auto pSettings = std::make_shared<KSSOdSettingsStore>(sDB);

		// --- encryption of the TOTP secrets ----------------------------------
		// A database that was encrypted does not start without its secret: every
		// sign-in with an authenticator app would fail, and new TOTP secrets would
		// be stored in clear.
		if (!sSecret.empty())
		{
			if (!AcceptSecret(*pUsers, sSecret, sSecretSource, sDB))
			{
				return 1;
			}

			std::size_t iEncrypted { 0 };

			if (!pUsers->EncryptTotpSecrets(iEncrypted))
			{
				KErr.FormatLine("kssod: could not encrypt the TOTP secrets in {}", sDB);
				return 1;
			}

			if (iEncrypted > 0)
			{
				KSSOdAuditStore(sDB, sAuditMirror).Write("operator.secret.encrypt", "ok", "", "*", "", "", KJSON{ { "accounts", iEncrypted } });
				KOut.FormatLine(":: encrypted the TOTP secret{} of {} account{}",
				                iEncrypted == 1 ? "" : "s", iEncrypted, iEncrypted == 1 ? "" : "s");
			}

			KOut.FormatLine(":: TOTP secrets are stored encrypted, with the secret from {}", sSecretSource);
		}
		else if (pUsers->HasSecretCheck())
		{
			KErr.FormatLine("kssod: the TOTP secrets in {} are encrypted - start with --secret <file> or with the secret in KSSOD_SECRET; if it is lost, see --secret-lost", sDB);
			return 1;
		}

		// --- operator settings -----------------------------------------------
		// the mail relay comes from the operator's settings file: an administrator
		// who controlled it could read every password recovery mail
		{
			KSSOdOperatorConfig Operator;
			const bool bHaveFile = kFileExists(sSettingsFile);

			if (bHaveFile)
			{
				if (!Operator.Load(sSettingsFile, sError))
				{
					KErr.FormatLine("kssod: {}", sError);
					return 1;
				}
#ifdef DEKAF2_IS_UNIX
				if (kGetMode(sSettingsFile) & 0077)
				{
					KErr.FormatLine("kssod: warning: {} may hold the relay password and can be read by others - chmod 600 it", sSettingsFile);
				}
#endif
			}
			else if (bSettingsFileGiven)
			{
				KErr.FormatLine("kssod: the settings file {} does not exist", sSettingsFile);
				return 1;
			}

			// an older kssod kept the relay in the database, where the admin UI could change it
			auto Stored = pSettings->StoredSmtp();

			if (!bHaveFile && Stored.IsConfigured())
			{
				// the first start after the update: the relay moves into the file
				Operator.Smtp = Stored;

				if (Operator.Save(sSettingsFile, sError))
				{
					pSettings->ForgetStoredSmtp();
					KOut.FormatLine(":: mail: moved the relay {} from the database to {} - please check it, the admin UI can no longer change it",
					                Stored.sURL, sSettingsFile);
				}
				else
				{
					KErr.FormatLine("kssod: warning: {} - the relay from the database stays in use for this run", sError);
				}
			}
			else if (!Stored.sURL.empty() || !Stored.sUser.empty() || !Stored.sPass.empty()
			         || !Stored.sFrom.empty() || !Stored.sFromName.empty())
			{
				pSettings->ForgetStoredSmtp();
				KOut.FormatLine(":: mail: removed the relay '{}' of an older kssod from the database - the relay is set in {}",
				                Stored.sURL, sSettingsFile);
			}

			pSettings->SetSmtp(std::move(Operator.Smtp));
		}

		// an empty database gets its first administrator without a password - the
		// setup link for it is printed further down. Demo data with known passwords
		// comes only with --demo.
		if (pUsers->Count() == 0)
		{
			if (bDemo)
			{
				pUsers->AddUser("admin", "Site Admin",    "admin@example.com", /*bAdmin=*/true,  /*bEmailVerified=*/false);
				pUsers->AddUser("alice", "Alice Example", "alice@example.com", /*bAdmin=*/false, /*bEmailVerified=*/false);
				pUsers->ChangePassword("admin", "admin123");
				pUsers->ChangePassword("alice", "alice123");
				KOut.FormatLine(":: seeded users:   admin/admin123 (admin)   alice/alice123");
			}
			else
			{
				pUsers->AddUser("admin", "Administrator", "", /*bAdmin=*/true, /*bEmailVerified=*/false);
			}
		}
		if (bDemo && pClients->Count() == 0)
		{
			KOpenIDServer::ClientStore::Client Demo;
			Demo.sClientID              = "demo-app";
			Demo.sClientSecretHash      = KPasswordHash().GenerateHash("demo-secret");
			Demo.RedirectURIs           = { "http://localhost:3000/auth/callback" };
			Demo.PostLogoutRedirectURIs = { "http://localhost:3000/" };
			Demo.Scopes                 = { "openid", "profile", "email" };
			Demo.bPublic                = false;
			pClients->AddClient(Demo, /*bRequireAssignment=*/false); // open: any user may sign in
			// demonstrate the role catalog + per-client role grants (the client is
			// open, so these are purely RBAC hints in the tokens, not an access gate)
			pUsers->AddRole("demo-app", "admin");
			pUsers->AddRole("demo-app", "editor");
			pUsers->AddRole("demo-app", "user");
			pUsers->GrantRoles("admin", "demo-app", { "admin" });
			pUsers->GrantRoles("alice", "demo-app", { "user" });
			KOut.FormatLine(":: seeded client:  demo-app/demo-secret -> http://localhost:3000/auth/callback");
			KOut.FormatLine(":: seeded roles:   catalog [admin editor user]  admin->[admin] alice->[user]");
		}

		// --- the OP login session: SQLite store behind the caching layer -----
		KSession::Config SessionConfig;
		// __Host-: the browser only accepts the cookie from this very host, Secure and
		// with Path=/ - a sibling host cannot plant its own session cookie here. The
		// prefix requires Secure, so plain HTTP (--notls, local tests) does without it.
		SessionConfig.sCookieName     = bTLS ? "__Host-kssod_session" : "kssod_session";
		SessionConfig.sSameSite       = "Lax";   // sent on the cross-site /authorize navigation
		SessionConfig.bSecure         = bTLS;
		// Bound how long a sign-in stays usable for silent SSO. The cookie itself
		// stays non-persistent (bPersistentCookie defaults to false), i.e. a session
		// cookie the browser drops when it closes — so an abandoned login does not
		// outlive the browser, and these timeouts cap it even if it does not.
		SessionConfig.IdleTimeout     = kParseDuration(sSessionIdle);
		SessionConfig.AbsoluteTimeout = kParseDuration(sSessionMax);
		// kParseDuration is case-sensitive and yields zero on an unparseable string
		// (e.g. "8H" instead of "8h"). Fall back to the defaults rather than ship a
		// zero (= immediately-expiring / disabled) session lifetime.
		if (SessionConfig.IdleTimeout.IsZero())
		{
			kWarning("invalid --session-idle '{}', using 30m", sSessionIdle);
			SessionConfig.IdleTimeout = std::chrono::minutes(30);
		}
		if (SessionConfig.AbsoluteTimeout.IsZero())
		{
			kWarning("invalid --session-max '{}', using 8h", sSessionMax);
			SessionConfig.AbsoluteTimeout = std::chrono::hours(8);
		}
		auto pSession = std::make_shared<KSession>(
			std::make_unique<KSessionCachingStore>(std::make_unique<KSessionSQLiteStore>(sDB)),
			SessionConfig);

		// --- the provider ----------------------------------------------------
		KOpenIDServer::Config Config;
		Config.sIssuer        = sIssuer;
		// no fixed key id, but the thumbprint of the signing key: a relying party asks
		// for the keys again when it meets an id it does not know, and keeps rejecting
		// the tokens of a new key that comes with the id of the old one
		Config.sKid.clear();
		Config.bSecureCookies = bTLS;
		// the access token lifetime of the apps that have none of their own
		{
			auto AccessTTL = kParseDuration(sAccessTTL);

			if (AccessTTL > KDuration::zero())
			{
				Config.AccessTTL = AccessTTL;
			}
			else
			{
				kWarning("invalid --access-ttl '{}', using {}", sAccessTTL,
				         Config.AccessTTL.ToString(KDuration::Format::Condensed, KDuration::BaseInterval::Seconds));
			}
		}
		// a GET /logout without an id_token_hint (i.e. not from a relying party acting for
		// the signed-in user) asks the user first instead of ending the session
		Config.sLogoutConfirmPath = "/logout/confirm";
		// the audit trail (see KSSOdAuditStore): every sign-in step and every change
		// reports here; the OpenID server reports its access decisions via AuditHook
		KSSOdAuditStore Audit(sDB, sAuditMirror);
		if (auto iPurged = Audit.Purge(AuditKeep))
		{
			KOut.FormatLine(":: audit: purged {} records older than {}", iPurged, AuditKeep.ToString());
		}
		// request-context shorthand: adds client address and user agent to a record
		auto Log = [&Audit](KRESTServer& HTTP, KStringView sEvent, KStringView sOutcome,
		                    KStringView sActor, KStringView sSubject, KJSON Details = KJSON::object())
		{
			Audit.Write(sEvent, sOutcome, sActor, sSubject, HTTP.GetRemoteIP(),
			            HTTP.Request.Headers.Get(KHTTPHeader::USER_AGENT), Details);
		};
		// as long as no administrator has a password, every start prints a new setup
		// link for the first invited one. Only the operator sees this output.
		{
			KString sInvitedAdmin;
			bool    bActiveAdmin = false;

			for (const auto& U : pUsers->List())
			{
				if (!U.bAdmin) continue;
				if (!U.bInvited) { bActiveAdmin = true; break; }
				if (sInvitedAdmin.empty()) sInvitedAdmin = U.sUsername;
			}

			if (!bActiveAdmin && !sInvitedAdmin.empty())
			{
				KString sToken = pUsers->CreateEmailToken(sInvitedAdmin, "setup");
				KOut.FormatLine(":: setup: no administrator has a password yet - to choose one for '{}', open within 7 days:", sInvitedAdmin);
				KOut.FormatLine("::   {}/setup?token={}", sIssuer, sToken);
				Audit.Write("operator.setup_link", "ok", "", sInvitedAdmin, "", "");
			}
		}

		// outgoing mail goes through the spool (see Mailer)
		OutgoingMail().Configure(sSpoolDir, pSettings->GetSmtp());
		if (auto iPending = OutgoingMail().Pending())
		{
			KOut.FormatLine(":: mail: {} spooled message(s) from a previous run await delivery", iPending);
		}

		// the watchdog reads the audit trail and mails administrators (see
		// kssod_watchdog.h); the heartbeat only flushes the daily digest - delivery
		// timing is the spool's business
		KSSOdWatchdog Watchdog(*pUsers, *pSettings, Audit, sIssuer);
		Audit.SetObserver([&Watchdog](const KSSOdAuditStore::Entry& E) { Watchdog.Observe(E); });
		// address changes by administrators take effect once their waiting period is over
		auto ApplyDueEmailChanges = [&pUsers, &Audit](KUnixTime tNow)
		{
			for (const auto& A : pUsers->ApplyDueEmailChanges(tNow))
			{
				Audit.Write("admin.user.email", "applied", A.sBy, A.sUsername, "", "", {{ "from", A.sFrom }, { "to", A.sTo }});
			}
		};
		ApplyDueEmailChanges(KUnixTime::now());
		KTimer Heartbeat;
		Heartbeat.CallEvery(std::chrono::minutes(1), [&Watchdog, &ApplyDueEmailChanges](KUnixTime tNow)
		{
			Watchdog.Tick(tNow);
			ApplyDueEmailChanges(tNow);
		});
		if (!pSettings->SmtpConfigured())
		{
			KOut.FormatLine(":: watchdog: no mail relay configured - alerts stay off until the operator sets one in {}", sSettingsFile);
		}

		// every SSO access decision (code issued or refused, code exchanged, refresh)
		// lands in the audit trail with the user as actor and the client as subject
		Config.AuditHook = [&Log](KRESTServer& HTTP, KStringView sEvent, KStringView sSubject, KStringView sClientID, bool bGranted)
		{
			Log(HTTP, sEvent, bGranted ? "ok" : "denied", sSubject, sClientID);
		};
		KOpenIDServer Server(std::move(Config), pSession, pUsers, pClients, pGrants, std::move(SigningKey));

		auto Redirect = [](KRESTServer& HTTP, KStringView sURL)
		{
			HTTP.Response.Headers.Set(KHTTPHeader::LOCATION, sURL);
			throw KHTTPError(KHTTPError::H302_MOVED_TEMPORARILY, "");
		};

		// The session of this browser, if a sign-in can add to it. It cannot when an
		// application asks for a new sign-in (prompt=login, max_age, a force-login
		// client): that one starts with nothing.
		auto GetStepUp = [&Server, &pSession, &pUsers](KRESTServer& HTTP) -> StepUp
		{
			StepUp           Step;
			KSession::Record Record;

			if (!CurrentSession(HTTP, *pSession, Record))
			{
				return Step;
			}

			Step.sClientID = Server.PendingClientID(HTTP);

			if (!Step.sClientID.empty() && !Server.IsStepUpPending(HTTP))
			{
				return Step;
			}

			Step.sUsername = Record.sUsername;
			Step.Methods   = KOpenIDServer::GetAuthenticationMethods(Record);
			Step.Missing   = pUsers->GetMissing(Step.sUsername, Step.sClientID, Step.Methods);
			// a session that does not say how the user signed in adds nothing: an
			// application gets a new sign-in (see KSSOdUserStore::AcceptAuthentication())
			Step.bValid    = Step.sClientID.empty() || KSSOdSignIn::IsSignIn(Step.Methods);

			return Step;
		};

		// what the session of this browser has shown, if a sign-in of sUser adds to it
		auto ShownBefore = [&GetStepUp](KRESTServer& HTTP, KStringView sUser) -> std::vector<KString>
		{
			auto Step = GetStepUp(HTTP);

			if (!Step.bValid || Step.sUsername != sUser)
			{
				return {};
			}

			return Step.Methods;
		};

		// The pages of kssod itself have a level, too (see KSSOdSettingsStore::GetOwnLevel()).
		// A session that has shown less goes to the login page, which asks for what
		// is missing. Without a session the routes send the browser there themselves.
		auto CheckCrossSite = Settings.PostRouteCallback;

		Settings.PostRouteCallback = [CheckCrossSite, &pSession, &pUsers, &Redirect](KRESTServer& HTTP)
		{
			CheckCrossSite(HTTP);

			const auto& sPath = HTTP.Request.Resource.Path.get();

			if (!sPath.starts_with("/account") && !sPath.starts_with("/admin"))
			{
				return;
			}

			KSession::Record Record;

			if (!CurrentSession(HTTP, *pSession, Record))
			{
				return;
			}

			if (pUsers->GetMissing(Record.sUsername, "", KOpenIDServer::GetAuthenticationMethods(Record)) != KSSOdSignIn::Nothing)
			{
				Redirect(HTTP, "/login");
			}
		};

		// a new setup link for an invited account, and the page that answers the
		// administrator. With a relay and an address on the account the link goes by
		// mail, and the administrator never sees it. Otherwise the administrator
		// sees it this once and passes it on - a new account in their hands harms
		// nobody, no app knows it yet.
		auto InviteUser = [&Log, &pUsers, &pSettings, &sIssuer](KRESTServer& HTTP, KStringView sAdmin, KStringView sTarget)
		{
			KString sEmail = pUsers->GetEmail(sTarget);
			KString sToken = pUsers->CreateEmailToken(sTarget, "setup");

			if (sToken.empty())
			{
				RenderUsers(HTTP, sAdmin, *pUsers, "Could not create a setup link.", true, KHTTPError::H5xx_ERROR);
				return;
			}

			KString sLink = kFormat("{}/setup?token={}", sIssuer, sToken);

			if (pSettings->SmtpConfigured() && !sEmail.empty())
			{
				KJSON Claims;
				pUsers->GetClaims(sTarget, Claims);
				KStringView sDisplayName = kjson::GetStringRef(Claims, "name");
				if (sDisplayName.empty()) sDisplayName = sTarget;

				KString sErr;
				if (!SendMail(pSettings->GetSmtp(), sEmail, kFormat("Your {} account", ServiceName()),
				              kFormat("Hello {},\r\n\r\nan administrator created the account {} for you at {}.\r\n"
				                      "To choose your password, open this link within 7 days:\r\n{}"
				                      "\r\n\r\nIf you did not expect this mail, you can ignore it.",
				                      sDisplayName, sTarget, sIssuer, sLink), sErr))
				{
					pUsers->DropEmailTokens(sTarget, "setup");
					Log(HTTP, "admin.user.invite", "failed", sAdmin, sTarget, {{ "by", "mail" }, { "email", sEmail }, { "error", sErr }});
					RenderUsers(HTTP, sAdmin, *pUsers, kFormat("Could not send the invitation to {}: {}", sEmail, sErr),
					            true, KHTTPError::H5xx_ERROR);
					return;
				}

				Log(HTTP, "admin.user.invite", "ok", sAdmin, sTarget, {{ "by", "mail" }, { "email", sEmail }});
				RenderUsers(HTTP, sAdmin, *pUsers, kFormat("The invitation for {} is on its way to {}.", sTarget, sEmail), false);
				return;
			}

			Log(HTTP, "admin.user.invite", "ok", sAdmin, sTarget, {{ "by", "link" }});
			RenderOneTimeLink(HTTP, sAdmin, kFormat("Setup link for {}", sTarget),
			    kFormat("kssod cannot mail the setup link, because {}. Give it to {} in a way only they can read. "
			            "With it they choose their password, and nobody else learns it.",
			            pSettings->SmtpConfigured() ? "the account has no email address" : "no mail relay is configured",
			            sTarget),
			    sLink,
			    "This page shows the link only this once, and the link is valid for 7 days. If it gets lost "
			    "or expires, use \"Invite again\" in the user list for a new one. When somebody else uses "
			    "the link first, the user finds it already used and can tell you.");
		};

		// Can kssod reach the user by mail? That takes a relay and an address the
		// user has proven. Then links go to the mailbox only, and the administrator
		// never sees them. Otherwise the administrator is trusted, and the answer
		// says why.
		auto NoMailReason = [&pUsers, &pSettings](KStringView sTarget) -> KStringView
		{
			if (!pSettings->SmtpConfigured())       return "no mail relay is configured";
			if (pUsers->GetEmail(sTarget).empty())  return "the account has no email address";
			if (!pUsers->IsEmailVerified(sTarget))  return "the email address of the account is not confirmed";
			return {};
		};

		// What it takes to add a passkey to the account, beyond its password. A passkey
		// opens what the password does not, so the password alone does not get one:
		// an account with passkeys shows one of them. An account without shows its
		// second factor, as every sign-in of it does, or lacking one gets a link to its
		// email address. An account that kssod cannot mail either has the password alone.
		// Methods is what the sign-in or the login session has shown.
		auto PasskeyProofFor = [&pUsers, &NoMailReason](KStringView sUser, const std::vector<KString>& Methods) -> PasskeyProof
		{
			if (KSSOdSignIn::HasMethod(Methods, s_sMethodPasskey))
			{
				return PasskeyProof::Enough;
			}

			if (!pUsers->ListPasskeys(sUser).empty())
			{
				return PasskeyProof::Passkey;
			}

			if (KSSOdSignIn::HasMethod(Methods, s_sMethodCode))
			{
				return PasskeyProof::Enough;
			}

			if (pUsers->HasTotp(sUser) || pUsers->HasEmailOtp(sUser))
			{
				return PasskeyProof::SignIn;
			}

			return NoMailReason(sUser).empty() ? PasskeyProof::MailLink : PasskeyProof::Enough;
		};

		// An administrator's change of a confirmed address takes effect only after
		// this long, and the old address can cancel it meanwhile: it is the one way
		// for an administrator to take over an account that kssod reaches by mail.
		const KDuration EmailChangeHold = chrono::hours(72);

		// Whoever controls the mailbox can reset the password by mail. For a while
		// afterwards the mailbox must not also remove the authenticator app, or the
		// mailbox alone would give the whole account.
		const KDuration TotpResetHold = chrono::days(7);

		// a mailed link that removes the authenticator app, see /totp-reset
		auto MailTotpReset = [&pUsers, &pSettings, &sIssuer](KStringView sTarget, KString& sError) -> bool
		{
			KString sToken = pUsers->CreateEmailToken(sTarget, "totp-reset");
			if (sToken.empty()) { sError = "could not create the link"; return false; }

			KJSON Claims;
			pUsers->GetClaims(sTarget, Claims);
			KStringView sDisplayName = kjson::GetStringRef(Claims, "name");
			if (sDisplayName.empty()) sDisplayName = sTarget;

			return SendMail(pSettings->GetSmtp(), pUsers->GetEmail(sTarget), kFormat("Remove your {} authenticator app", ServiceName()),
			                kFormat("Hello {},\r\n\r\nto remove the authenticator app from your account {}, open this "
			                        "link and confirm with your password:\r\n{}/totp-reset?token={}\r\n\r\n"
			                        "The link is valid for one hour. If you did not ask for this, ignore this "
			                        "email and tell your administrator.", sDisplayName, sTarget, sIssuer, sToken), sError);
		};

		// The same goes for the requirement of a passkey: the mailbox must not turn
		// it off right after it set the password.
		const KDuration PasskeyResetHold = TotpResetHold;

		// a mailed link that turns off the requirement of a passkey, see /passkey-reset
		auto MailPasskeyReset = [&pUsers, &pSettings, &sIssuer](KStringView sTarget, KString& sError) -> bool
		{
			KString sToken = pUsers->CreateEmailToken(sTarget, "passkey-reset");

			if (sToken.empty())
			{
				sError = "could not create the link";
				return false;
			}

			KJSON Claims;
			pUsers->GetClaims(sTarget, Claims);
			KStringView sDisplayName = kjson::GetStringRef(Claims, "name");

			if (sDisplayName.empty())
			{
				sDisplayName = sTarget;
			}

			return SendMail(pSettings->GetSmtp(), pUsers->GetEmail(sTarget), kFormat("Sign in to {} without your passkey", ServiceName()),
			                kFormat("Hello {},\r\n\r\nyour account {} signs in only with a passkey. To turn that off, open "
			                        "this link and confirm with your password:\r\n{}/passkey-reset?token={}\r\n\r\n"
			                        "The link is valid for one hour. If you did not ask for this, ignore this "
			                        "email and tell your administrator.", sDisplayName, sTarget, sIssuer, sToken), sError);
		};

		// a mailed link with which the user creates the first passkey of the account,
		// see /passkey-setup
		auto MailPasskeySetup = [&pUsers, &pSettings, &sIssuer](KStringView sTarget, KString& sError) -> bool
		{
			KString sToken = pUsers->CreateEmailToken(sTarget, "passkey-setup");

			if (sToken.empty())
			{
				sError = "could not create the link";
				return false;
			}

			KJSON Claims;
			pUsers->GetClaims(sTarget, Claims);
			KStringView sDisplayName = kjson::GetStringRef(Claims, "name");

			if (sDisplayName.empty())
			{
				sDisplayName = sTarget;
			}

			return SendMail(pSettings->GetSmtp(), pUsers->GetEmail(sTarget), kFormat("Create your {} passkey", ServiceName()),
			                kFormat("Hello {},\r\n\r\nto create a passkey for your account {}, open this link on the "
			                        "device that shall hold it, and confirm with your password:\r\n{}/passkey-setup?token={}\r\n\r\n"
			                        "The link is valid for one hour. If you did not ask for this, ignore this "
			                        "email and tell your administrator.", sDisplayName, sTarget, sIssuer, sToken), sError);
		};

		// half-finished logins (password ok, second factor still owed)
		PendingTwoFactorStore Pending2FA;

		// password guessing: 10 failures per user name or per client address within
		// 15 minutes, then that key has to wait for the window to pass
		FailureThrottle LoginThrottle(10, std::chrono::minutes(15));
		// recovery mails: 5 requests per client address within 15 minutes
		FailureThrottle RecoveryThrottle(5, std::chrono::minutes(15));


		// authenticator enrolments in progress
		PendingTotpEnrolment Enrolments;

		// Passkeys: the relying party is the host of the issuer, and its pages are the
		// one origin. Browsers offer passkeys on https and on http://localhost only.
		KWebAuthn::Config PasskeyConfig;
		PasskeyConfig.sRelyingPartyID   = KURL(sIssuer).Domain.get().ToLower();
		PasskeyConfig.sRelyingPartyName = ServiceName();
		PasskeyConfig.Origins           = { OriginOf(sIssuer) };
		PasskeyConfig.Algorithms        =
		{
			KWebAuthn::Algorithm::ES384, KWebAuthn::Algorithm::ES256,
			KWebAuthn::Algorithm::EdDSA, KWebAuthn::Algorithm::RS256
		};

		// passkey ceremonies in progress
		PendingPasskeyStore PendingPasskeys;

		// gather the self-service state the account page renders
		auto AccountStateFor = [&pUsers, &pSettings, &pSession, &PasskeyProofFor](KRESTServer& HTTP, KStringView sUser)
		{
			AccountState     St;
			KSession::Record Record;

			if (CurrentSession(HTTP, *pSession, Record))
			{
				St.bAddNeedsPasskey = PasskeyProofFor(sUser, KOpenIDServer::GetAuthenticationMethods(Record)) == PasskeyProof::Passkey;
			}

			St.bHasTotp       = pUsers->HasTotp(sUser);
			St.iBackupCodes   = pUsers->CountBackupCodes(sUser);
			St.bEmailVerified = pUsers->IsEmailVerified(sUser);
			St.bEmailOtp      = pUsers->HasEmailOtp(sUser);
			St.bSmtp          = pSettings->SmtpConfigured();
			St.Sessions       = SessionViewsFor(HTTP, *pSession, sUser);
			St.Passkeys       = pUsers->ListPasskeys(sUser);
			St.bNeedsPasskey  = pUsers->IsPasskeyRequired(sUser);
			St.Scheduled      = pUsers->GetScheduledEmail(sUser);
			return St;
		};

		KRESTRoutes Routes;

		// ===================== OIDC protocol endpoints =======================
		Routes.AddRoute("/.well-known/openid-configuration").Get(
			[&Server](KRESTServer& HTTP) { Server.ServeDiscovery(HTTP); });
		Routes.AddRoute("/jwks").Get(
			[&Server](KRESTServer& HTTP) { Server.ServeJWKS(HTTP); });
		Routes.AddRoute("/authorize").Get(
			[&Server](KRESTServer& HTTP) { Server.HandleAuthorize(HTTP); });
		Routes.AddRoute("/token").Post(
			[&Server](KRESTServer& HTTP) { Server.HandleToken(HTTP); }).Parse(KRESTRoute::WWWFORM);
		Routes.AddRoute("/userinfo").Get(
			[&Server](KRESTServer& HTTP) { Server.HandleUserInfo(HTTP); });
		Routes.AddRoute("/logout").Get(
			[&Server](KRESTServer& HTTP) { Server.HandleLogout(HTTP); });
		// the confirmation page (below) posts back here - see KOpenIDServer::HandleLogout
		Routes.AddRoute("/logout").Post(
			[&Server](KRESTServer& HTTP) { Server.HandleLogout(HTTP); }).Parse(KRESTRoute::WWWFORM);

		// the OP's own sign-out: a POST (covered by the CSRF check above) that ends this
		// browser's session. GET /logout serves relying parties, whose id_token_hint
		// proves they act for the signed-in user - a bare GET lands on the confirmation
		Routes.AddRoute("/logout/confirm").Get(
			[&pSession, &pUsers, &Redirect](KRESTServer& HTTP)
		{
			KString sUser = CurrentUser(HTTP, *pSession);
			if (sUser.empty()) Redirect(HTTP, "/");
			// the relying party's return information rides along (see HandleLogout)
			const auto& Q = HTTP.GetQueryParms();
			RenderLogoutConfirm(HTTP, sUser, pUsers->IsAdmin(sUser),
			                    Q["client_id"], Q["post_logout_redirect_uri"], Q["state"]);
		});

		Routes.AddRoute("/logout/local").Post(
			[&pSession, &Redirect, &Log](KRESTServer& HTTP)
		{
			KString     sUser  = CurrentUser(HTTP, *pSession);
			KStringView sToken = HTTP.GetCookie(pSession->GetCookieName());
			if (!sToken.empty()) pSession->Logout(sToken);
			if (!sUser.empty())  Log(HTTP, "auth.logout", "ok", sUser, sUser);
			HTTP.Response.Headers.Add(KHTTPHeader::SET_COOKIE, pSession->SerializeExpiryCookie());
			Redirect(HTTP, "/");
		}).Parse(KRESTRoute::WWWFORM);

		// ======================== end-user web UI ============================

		// landing / home router (root is normalized to "" by the router). Signed-in
		// users are sent straight to their home - admins to the admin dashboard,
		// everyone else to their account page; anonymous visitors get the sign-in
		// landing. (The nav bar carries the same links, so no menu page is needed.)
		Routes.AddRoute("").Get(
			[&pSession, &pUsers, &Redirect](KRESTServer& HTTP)
		{
			KString sUser = CurrentUser(HTTP, *pSession);
			if (!sUser.empty())
			{
				Redirect(HTTP, pUsers->IsAdmin(sUser) ? "/admin" : "/account");
			}
			RenderLanding(HTTP);
		});

		// the login page. It names the application that sent the user here and waits
		// for the sign-in: the client of the parked authorize request, which is one
		// of the registered clients.
		// A signed-in user gets the form for the password of that account only: who
		// signed in with a passkey alone, where the password is asked for as well, and
		// who has to create a passkey, which starts with the password.
		auto ShowLogin = [&Server, &pSettings, &GetStepUp](KRESTServer& HTTP, KStringView sError,
		                                                   uint16_t iStatus = KHTTPError::H2xx_OK, bool bPasskeyFirst = false)
		{
			auto Step        = GetStepUp(HTTP);
			bool bNewPasskey = Step.bValid && Step.Missing == KSSOdSignIn::NewPasskey;
			bool bPassword   = Step.bValid && Step.Missing == KSSOdSignIn::Password;

			RenderLogin(HTTP, sError, pSettings->SmtpConfigured(), iStatus, bPasskeyFirst, Server.PendingClientID(HTTP),
			            (bPassword || bNewPasskey) ? Step.sUsername : KString{}, bNewPasskey);
		};

		Routes.AddRoute("/login").Get(
			[&Server, &Pending2FA, &Redirect, &ShowLogin, &GetStepUp](KRESTServer& HTTP)
		{
			// A signed-in user gets the form when an authorize request is parked for a
			// new sign-in (prompt=login, max_age, a force-login client). Else the page
			// asks for what the session lacks, if anything.
			auto Step = GetStepUp(HTTP);

			if (Step.bValid)
			{
				switch (Step.Missing)
				{
					case KSSOdSignIn::Nothing:
					{
						if (Step.sClientID.empty())
						{
							Redirect(HTTP, "/");
						}

						// the session is enough by now, e.g. after a change of the level
						auto sLocation = Server.CompleteLogin(HTTP, Step.sUsername, Step.Methods);
						Redirect(HTTP, sLocation.empty() ? KString("/") : sLocation);
						break;
					}

					case KSSOdSignIn::Password:
					case KSSOdSignIn::NewPasskey:
						// a new passkey starts with the password, too
						ShowLogin(HTTP, "");
						return;

					case KSSOdSignIn::Passkey:
						RenderPasskeyStep(HTTP, Pending2FA.BeginPasskey(Step.sUsername, Step.Methods), Step.sClientID);
						return;
				}
			}

			ShowLogin(HTTP, "", KHTTPError::H2xx_OK, /*bPasskeyFirst=*/!HTTP.GetCookie(s_sPasskeyCookie).empty());
		});

		// note in the browser whether its last sign-in was with a passkey (see
		// s_sPasskeyCookie). SameSite=Lax, like the session cookie: the login page is
		// reached by a redirect from the application.
		auto RememberPasskey = [bTLS](KRESTServer& HTTP, bool bPasskey)
		{
			if (!bPasskey && HTTP.GetCookie(s_sPasskeyCookie).empty())
			{
				// nothing to forget
				return;
			}

			HTTP.SetCookie(s_sPasskeyCookie, bPasskey ? "1" : "",
			               kFormat("Path=/; HttpOnly; SameSite=Lax; Max-Age={}{}",
			                       bPasskey ? 365 * 24 * 60 * 60 : 0, bTLS ? "; Secure" : ""));
		};

		// the options for a new passkey of sUser, for the browser
		auto NewPasskeyOptions = [&pUsers, &PasskeyConfig](KStringView sUser, KString& sChallenge) -> KJSON
		{
			KJSON Claims;
			pUsers->GetClaims(sUser, Claims);

			KStringView sDisplayName = kjson::GetStringRef(Claims, "name");

			KWebAuthn::User User;
			User.sHandle      = pUsers->GetUserHandle(sUser);
			User.sName        = sUser;
			User.sDisplayName = sDisplayName.empty() ? sUser : sDisplayName;

			if (User.sHandle.empty())
			{
				throw KHTTPError { KHTTPError::H5xx_UNAVAILABLE, "A passkey cannot be added right now. Please try again in a few minutes." };
			}

			// an authenticator does not register a second passkey for the same account
			std::vector<KString> Registered;

			for (const auto& Passkey : pUsers->ListPasskeys(sUser))
			{
				Registered.push_back(Passkey.Credential.sID);
			}

			KWebAuthn WebAuthn(PasskeyConfig);

			return WebAuthn.RegistrationOptions(User, sChallenge, Registered);
		};

		// Verify what the authenticator made of the options (the credential of the
		// request), and store the passkey under the name of the request. A refusal
		// throws, with the message for the user.
		auto AddNewPasskey = [&Log, &pUsers, &PasskeyConfig](KRESTServer& HTTP, KStringView sUser, KStringView sChallenge)
		{
			KWebAuthn             WebAuthn(PasskeyConfig);
			KWebAuthn::Credential Credential;

			if (!WebAuthn.VerifyRegistration(HTTP.json.rx("credential"), sChallenge, Credential))
			{
				Log(HTTP, "account.passkey", "refused", sUser, sUser, {{ "reason", WebAuthn.Error() }});
				throw KHTTPError { KHTTPError::H4xx_BADREQUEST, "This passkey could not be verified." };
			}

			KString sName = HTTP.json.rx("name").String();
			sName.Trim();

			if (sName.empty())
			{
				sName = "Passkey";
			}

			if (sName.size() > 64)
			{
				sName.erase(64);
			}

			// a credential ID that is registered already is refused, for whatever account
			if (!pUsers->AddPasskey(sUser, sName, Credential))
			{
				Log(HTTP, "account.passkey", "duplicate", sUser, sUser);
				throw KHTTPError { KHTTPError::H4xx_CONFLICT, "This passkey is registered already." };
			}

			Log(HTTP, "account.passkey", "added", sUser, sUser, {{ "name", sName }, { "format", Credential.sAttestationFormat }});
		};

		// The end of a sign-in with the password, and the second factor of the account
		// if it has one. Where a passkey is asked for and the account has none, the user
		// creates it now: that is a must with the level High, and an offer, made once,
		// with the level PasskeyLight. Otherwise the session starts, and the browser
		// goes on to where the user was heading. jLogin is what the audit trail notes
		// of the sign-in.
		auto FinishPassword = [&Server, &pUsers, &Pending2FA, &Log, &PasskeyProofFor, &MailPasskeySetup, &RecoveryThrottle]
		                      (KRESTServer& HTTP, KStringView sUser, std::vector<KString> Methods, KJSON jLogin)
		{
			auto sClientID = Server.PendingClientID(HTTP);
			bool bMust     = pUsers->GetMissing(sUser, sClientID, Methods, /*bWithPassword=*/true) == KSSOdSignIn::NewPasskey;
			bool bOffer    = !bMust
			              && pUsers->GetSignInLevel(sClientID) == KSSOdSignIn::PasskeyLight
			              && pUsers->ListPasskeys(sUser).empty()
			              && !pUsers->WasPasskeyOffered(sUser);

			if (bMust || bOffer)
			{
				auto Proof = PasskeyProofFor(sUser, Methods);

				switch (Proof)
				{
					case PasskeyProof::MailLink:
						if (bMust)
						{
							// the user comes back with the link, and signs in again then
							KString sError;

							if (!RecoveryThrottle.Allowed(HTTP.GetRemoteIP()))
							{
								RenderInfo(HTTP, "Too many requests", "Please wait a few minutes and try again.",
								           "/login", "Back to sign in", KHTTPError::H4xx_TOOMANYREQUESTS);
								return;
							}

							RecoveryThrottle.Failure(HTTP.GetRemoteIP());

							if (!MailPasskeySetup(sUser, sError))
							{
								Log(HTTP, "account.passkey.setup", "failed", "", sUser, {{ "error", sError }});
								RenderInfo(HTTP, "Could not send the link", sError, "/login", "Back to sign in", KHTTPError::H5xx_ERROR);
								return;
							}

							Log(HTTP, "account.passkey.setup", "sent", "", sUser);
							RenderInfo(HTTP, "Check your email",
							           "A passkey is needed here, and your account has none yet. We sent a link to the "
							           "email address of your account. Open it on the device that shall hold the passkey, "
							           "create the passkey, and sign in again. The link is valid for one hour.",
							           "/login", "Back to sign in");
							return;
						}
						DEKAF2_FALLTHROUGH;

					case PasskeyProof::Enough:
					{
						// an offer that takes the link: the page offers to send it
						bool bByMail = Proof == PasskeyProof::MailLink;

						if (bOffer)
						{
							pUsers->SetPasskeyOffered(sUser);
						}

						Log(HTTP, "auth.password", "ok", "", sUser, {{ "next", "new_passkey" }, { "optional", bOffer }});
						RenderPasskeyNew(HTTP, Pending2FA.BeginNewPasskey(sUser, std::move(Methods), bOffer), sClientID, bOffer, bByMail);
						return;
					}

					case PasskeyProof::Passkey:
					case PasskeyProof::SignIn:
						// not at this point of a sign-in
						break;
				}
			}

			Log(HTTP, "auth.login", "ok", sUser, sUser, jLogin);
			HTTP.Response.Headers.Set(KHTTPHeader::LOCATION, Server.CompleteLogin(HTTP, sUser, Methods));
			throw KHTTPError(KHTTPError::H302_MOVED_TEMPORARILY, "");
		};

		// kicks off the email-OTP step: mint a code, mail it, remember its hash.
		// shared by POST /login and the "resend" route.
		auto BeginEmailOtp = [&pUsers, &pSettings, &Pending2FA](KStringView sUser, std::vector<KString> Methods) -> KString
		{
			KString sCode  = KTOTP::GenerateNumericCode(6);
			KString sToken = Pending2FA.BeginEmail(sUser, KTOTP::HashCode(sCode), std::move(Methods));
			KString sErr;
			SendMail(pSettings->GetSmtp(), pUsers->GetEmail(sUser), kFormat("Your {} sign-in code", ServiceName()),
			         kFormat("Your sign-in code is {}\r\n\r\nIt expires in 5 minutes. "
			                 "If you did not try to sign in, you can ignore this email.", sCode), sErr);
			return sToken;
		};

		Routes.AddRoute("/login").Post(
			[&Server, &pUsers, &pSettings, &Pending2FA, &BeginEmailOtp, &LoginThrottle, &Log, &RememberPasskey, &ShowLogin, &ShownBefore, &FinishPassword](KRESTServer& HTTP)
		{
			const auto& Q = HTTP.GetQueryParms();
			KString sUser = Q["username"];
			KString sIP   = HTTP.GetRemoteIP();

			if (!LoginThrottle.Allowed(sUser) || !LoginThrottle.Allowed(sIP))
			{
				Log(HTTP, "auth.password", "throttled", "", sUser);
				ShowLogin(HTTP, "Too many failed sign-in attempts. Please wait a few minutes and try again.", KHTTPError::H4xx_TOOMANYREQUESTS);
				return;
			}

			if (!Server.VerifyPassword(sUser, Q["password"]))
			{
				LoginThrottle.Failure(sUser);
				LoginThrottle.Failure(sIP);
				// the user sees one message for both cases, the log tells them apart
				Log(HTTP, "auth.password", pUsers->Exists(sUser) ? "wrong" : "unknown_user", "", sUser);
				ShowLogin(HTTP, "Invalid username or password.", KHTTPError::H4xx_NOTAUTH);
				return;
			}

			LoginThrottle.Reset(sUser);

			// what this sign-in has shown, together with the session that it adds to
			auto Methods   = ShownBefore(HTTP, sUser);
			bool bStepUp   = !Methods.empty();
			auto sClientID = Server.PendingClientID(HTTP);

			KSSOdSignIn::AddMethod(Methods, s_sMethodPassword);

			// where the application, the pages of kssod or the account itself ask for
			// the passkey of the account, the user shows it now, whatever the other
			// second factors of the account are
			if (pUsers->GetMissing(sUser, sClientID, Methods, /*bWithPassword=*/true) == KSSOdSignIn::Passkey)
			{
				Log(HTTP, "auth.password", "ok", "", sUser, {{ "next", "passkey" }});
				RenderPasskeyStep(HTTP, Pending2FA.BeginPasskey(sUser, std::move(Methods)), sClientID);
				return;
			}

			// a passkey verified its user, and needs no second factor
			bool bSecondFactor = !KSSOdSignIn::HasMethod(Methods, s_sMethodPasskey)
			                  && !KSSOdSignIn::HasMethod(Methods, s_sMethodCode);

			if (!KSSOdSignIn::HasMethod(Methods, s_sMethodPasskey))
			{
				// who signs in with the password gets the form first the next time, too
				RememberPasskey(HTTP, false);
			}

			// password ok - demand the second factor (if any) before the session
			// cookie is issued (CompleteLogin runs only after step two). An
			// authenticator app takes precedence over email codes.
			if (bSecondFactor && pUsers->HasTotp(sUser))
			{
				Log(HTTP, "auth.password", "ok", "", sUser, {{ "next", "totp" }});
				RenderTwoFactor(HTTP, Pending2FA.BeginTotp(sUser, std::move(Methods)), "totp", "", false);
				return;
			}
			if (bSecondFactor && pUsers->HasEmailOtp(sUser))
			{
				// without a mail relay the code cannot be sent. The sign-in fails then,
				// it does not go ahead with the password alone.
				if (!pSettings->SmtpConfigured())
				{
					Log(HTTP, "auth.2fa", "unavailable", "", sUser, {{ "method", "email" }});
					RenderLogin(HTTP, "Your account signs in with a code by email, and email is not available "
					                  "right now. Please try again later or contact your administrator.",
					            false, KHTTPError::H5xx_UNAVAILABLE, false, Server.PendingClientID(HTTP));
					return;
				}
				Log(HTTP, "auth.password", "ok", "", sUser, {{ "next", "email" }});
				RenderTwoFactor(HTTP, BeginEmailOtp(sUser, std::move(Methods)), "email", "", false);
				return;
			}
			FinishPassword(HTTP, sUser, std::move(Methods), {{ "factors", 1 }, { "step_up", bStepUp }});
		}).Parse(KRESTRoute::WWWFORM);

		Routes.AddRoute("/login/2fa").Post(
			[&pUsers, &Pending2FA, &Log, &ShowLogin, &FinishPassword](KRESTServer& HTTP)
		{
			const auto& Q        = HTTP.GetQueryParms();
			KStringView sPending = Q["pending"];
			auto        P        = Pending2FA.Peek(sPending);
			// a code answers the step that asked for one
			if (!P.bValid || (P.sMethod != "totp" && P.sMethod != "email"))
			{
				// the pending token expired or is unknown - send them back to step one
				Log(HTTP, "auth.2fa", "expired", "", "");
				ShowLogin(HTTP, "Your sign-in timed out. Please sign in again.", KHTTPError::H4xx_NOTAUTH);
				return;
			}

			KStringView sCode = Q["code"];
			bool bOK = (P.sMethod == "email")
			         ? (KTOTP::HashCode(sCode) == P.sEmailCodeHash)
			         : (VerifyTotpOnce(*pUsers, P.sUsername, sCode)
			            || pUsers->ConsumeBackupCode(P.sUsername, KTOTP::HashCode(sCode)));
			if (!bOK)
			{
				if (!Pending2FA.RegisterFailure(sPending))
				{
					// too many wrong codes - the pending login is gone, back to step one
					Log(HTTP, "auth.2fa", "too_many", "", P.sUsername, {{ "method", P.sMethod }});
					ShowLogin(HTTP, "Too many wrong codes. Please sign in again.", KHTTPError::H4xx_NOTAUTH);
					return;
				}
				Log(HTTP, "auth.2fa", "wrong", "", P.sUsername, {{ "method", P.sMethod }});
				RenderTwoFactor(HTTP, sPending, P.sMethod,
				                (P.sMethod == "email") ? "That code is not valid. Check your email and try again."
				                                       : "That code is not valid. Try again or use a backup code.",
				                true, KHTTPError::H4xx_NOTAUTH);
				return;
			}

			Pending2FA.Consume(sPending);
			// the code of the app, a backup code or the mailed code
			KSSOdSignIn::AddMethod(P.Methods, s_sMethodCode);
			FinishPassword(HTTP, P.sUsername, P.Methods, {{ "factors", 2 }, { "method", P.sMethod }});
		}).Parse(KRESTRoute::WWWFORM);

		// ---- a new passkey as the last step of a sign-in (see FinishPassword). The page
		// script runs both requests, as for a passkey on the account page.
		Routes.AddRoute("/login/passkey/new/options").Post(
			[&Pending2FA, &NewPasskeyOptions, &PasskeyProofFor](KRESTServer& HTTP)
		{
			const auto& sPending = HTTP.json.rx("pending").String();
			auto        P        = Pending2FA.Peek(sPending);

			// not for an offer that takes the mailed link
			if (!P.bValid || P.sMethod != "new-passkey" || PasskeyProofFor(P.sUsername, P.Methods) != PasskeyProof::Enough)
			{
				throw KHTTPError { KHTTPError::H4xx_NOTAUTH, "Your sign-in timed out. Please sign in again." };
			}

			KString sChallenge;
			auto    jOptions = NewPasskeyOptions(P.sUsername, sChallenge);

			if (!Pending2FA.SetChallenge(sPending, sChallenge))
			{
				throw KHTTPError { KHTTPError::H4xx_NOTAUTH, "Your sign-in timed out. Please sign in again." };
			}

			HTTP.json.tx["options"] = std::move(jOptions);
		});

		Routes.AddRoute("/login/passkey/new").Post(
			[&Server, &Pending2FA, &Log, &AddNewPasskey, &RememberPasskey, &PasskeyProofFor](KRESTServer& HTTP)
		{
			const auto& sPending = HTTP.json.rx("pending").String();
			auto        P        = Pending2FA.Peek(sPending);

			if (!P.bValid || P.sMethod != "new-passkey" || PasskeyProofFor(P.sUsername, P.Methods) != PasskeyProof::Enough)
			{
				throw KHTTPError { KHTTPError::H4xx_NOTAUTH, "Your sign-in timed out. Please sign in again." };
			}

			auto sChallenge = Pending2FA.TakeChallenge(sPending);

			if (sChallenge.empty())
			{
				throw KHTTPError { KHTTPError::H4xx_BADREQUEST, "The request timed out. Please try again." };
			}

			AddNewPasskey(HTTP, P.sUsername, sChallenge);
			Pending2FA.Consume(sPending);

			// the authenticator verified the user when it created the passkey
			KSSOdSignIn::AddMethod(P.Methods, s_sMethodPasskey);

			Log(HTTP, "auth.login", "ok", P.sUsername, P.sUsername, {{ "factors", 3 }, { "method", "password+new passkey" }});

			auto sLocation = Server.CompleteLogin(HTTP, P.sUsername, P.Methods);

			// the next sign-in in this browser starts with the passkey
			RememberPasskey(HTTP, true);

			HTTP.json.tx["redirect"] = sLocation.empty() ? KString("/") : sLocation;
		});

		// the offer of a passkey, not taken now: the sign-in goes on without one. Where
		// the passkey takes a link to the mailbox, the user may ask for that link here.
		Routes.AddRoute("/login/passkey/new/skip").Post(
			[&Server, &Pending2FA, &Log, &ShowLogin, &PasskeyProofFor, &MailPasskeySetup](KRESTServer& HTTP)
		{
			const auto& Q        = HTTP.GetQueryParms();
			KStringView sPending = Q["pending"];
			auto        P        = Pending2FA.Peek(sPending);

			if (!P.bValid || P.sMethod != "new-passkey" || !P.bOptional)
			{
				ShowLogin(HTTP, "Your sign-in timed out. Please sign in again.", KHTTPError::H4xx_NOTAUTH);
				return;
			}

			Pending2FA.Consume(sPending);

			if (!Q["mail"].empty() && PasskeyProofFor(P.sUsername, P.Methods) == PasskeyProof::MailLink)
			{
				KString sError;
				bool    bSent = MailPasskeySetup(P.sUsername, sError);

				Log(HTTP, "account.passkey.setup", bSent ? "sent" : "failed", "", P.sUsername,
				    bSent ? KJSON::object() : KJSON{{ "error", sError }});
			}

			Log(HTTP, "auth.login", "ok", P.sUsername, P.sUsername, {{ "factors", P.Methods.size() }});
			HTTP.Response.Headers.Set(KHTTPHeader::LOCATION, Server.CompleteLogin(HTTP, P.sUsername, P.Methods));
			throw KHTTPError(KHTTPError::H302_MOVED_TEMPORARILY, "");
		}).Parse(KRESTRoute::WWWFORM);

		// ---- the page behind the link for a new passkey: the first one of an account,
		// or one for a user who lost the passkey. The link proves one factor, the
		// password the other. It came by mail, or an administrator passed it on
		// (bFromAdmin). The link is used up when the passkey is stored, the user signs
		// in with it afterwards.
		auto PasskeySetupUser = [&pUsers](KStringView sToken, bool& bFromAdmin) -> KString
		{
			KString sTarget = pUsers->LookupEmailToken(sToken, "passkey-setup");

			bFromAdmin = sTarget.empty();

			if (bFromAdmin)
			{
				sTarget = pUsers->LookupEmailToken(sToken, "passkey-admin");
			}

			return sTarget;
		};

		Routes.AddRoute("/passkey-setup").Get(
			[&pUsers, &PasskeySetupUser](KRESTServer& HTTP)
		{
			bool        bFromAdmin;
			KStringView sToken  = HTTP.GetQueryParms()["token"];
			KString     sTarget = PasskeySetupUser(sToken, bFromAdmin);

			if (sTarget.empty())
			{
				RenderInfo(HTTP, "Link not valid", "This link is invalid, has expired or was already used.",
				           "/login", "Sign in");
				return;
			}

			RenderPasskeySetup(HTTP, sToken, sTarget, /*bFirst=*/pUsers->ListPasskeys(sTarget).empty());
		});

		Routes.AddRoute("/passkey-setup/options").Post(
			[&Log, &pUsers, &PendingPasskeys, &LoginThrottle, &PasskeySetupUser, &NewPasskeyOptions, PasskeyResetHold](KRESTServer& HTTP)
		{
			bool    bFromAdmin;
			KString sTarget = PasskeySetupUser(HTTP.json.rx("token").String(), bFromAdmin);
			KString sIP     = HTTP.GetRemoteIP();

			if (sTarget.empty())
			{
				throw KHTTPError { KHTTPError::H4xx_NOTAUTH, "This link is invalid, has expired or was already used." };
			}

			if (!LoginThrottle.Allowed(sTarget) || !LoginThrottle.Allowed(sIP))
			{
				Log(HTTP, "account.passkey.setup", "throttled", "", sTarget);
				throw KHTTPError { KHTTPError::H4xx_TOOMANYREQUESTS, "Too many wrong passwords. Please wait a few minutes and try again." };
			}

			// the mailbox proves one factor, the password the other - unless the
			// password itself came from the mailbox a short while ago
			auto tAllowed = pUsers->PasswordResetTime(sTarget) + PasskeyResetHold;

			if (!bFromAdmin && KUnixTime::now() < tAllowed)
			{
				Log(HTTP, "account.passkey.setup", "held", "", sTarget);
				throw KHTTPError { KHTTPError::H4xx_FORBIDDEN,
				                   kFormat("Your password was reset by email recently. So that the mailbox alone cannot "
				                           "open the account, this is possible only from {} on.",
				                           kFormTimestamp(KUTCTime(tAllowed), "{:%Y-%m-%d %H:%M} UTC")) };
			}

			if (!pUsers->VerifyPassword(sTarget, HTTP.json.rx("password").String()))
			{
				LoginThrottle.Failure(sTarget);
				LoginThrottle.Failure(sIP);
				Log(HTTP, "account.passkey.setup", "wrong_password", "", sTarget);
				throw KHTTPError { KHTTPError::H4xx_FORBIDDEN, "The password is not correct." };
			}

			KString sChallenge;
			auto    jOptions = NewPasskeyOptions(sTarget, sChallenge);

			if (!PendingPasskeys.Add(sChallenge, sTarget))
			{
				throw KHTTPError { KHTTPError::H5xx_UNAVAILABLE, "A passkey cannot be added right now. Please try again in a few minutes." };
			}

			HTTP.json.tx["options"] = std::move(jOptions);
		});

		Routes.AddRoute("/passkey-setup/add").Post(
			[&pUsers, &PendingPasskeys, &PasskeySetupUser, &AddNewPasskey, &RememberPasskey](KRESTServer& HTTP)
		{
			bool        bFromAdmin;
			const auto& sToken     = HTTP.json.rx("token").String();
			const auto& sChallenge = HTTP.json.rx("challenge").String();
			KString     sTarget    = PasskeySetupUser(sToken, bFromAdmin);

			// only the challenge that this user got with the link and the password
			if (sTarget.empty() || !PendingPasskeys.Take(sChallenge, sTarget))
			{
				throw KHTTPError { KHTTPError::H4xx_BADREQUEST, "The request timed out. Please try again." };
			}

			AddNewPasskey(HTTP, sTarget, sChallenge);
			pUsers->DropEmailTokens(sTarget, "passkey-setup");
			pUsers->DropEmailTokens(sTarget, "passkey-admin");

			// the sign-in in this browser starts with the passkey
			RememberPasskey(HTTP, true);

			HTTP.json.tx["redirect"] = "/login";
		});

		// ---- sign in with a passkey: no user name, no password, no second step. The
		// authenticator verified the user, which the verification of the response checks.
		// The page script (see kssod_ui.cpp) runs both requests, with JSON in both directions.
		Routes.AddRoute("/login/passkey/options").Post(
			[&PasskeyConfig, &PendingPasskeys](KRESTServer& HTTP)
		{
			KWebAuthn WebAuthn(PasskeyConfig);
			KString   sChallenge;
			auto      jOptions = WebAuthn.AuthenticationOptions(sChallenge);

			if (!PendingPasskeys.Add(sChallenge, ""))
			{
				throw KHTTPError { KHTTPError::H5xx_UNAVAILABLE, "Too many sign-ins are in progress. Please try again in a few minutes." };
			}

			HTTP.json.tx["options"] = std::move(jOptions);
		});

		Routes.AddRoute("/login/passkey").Post(
			[&Server, &pUsers, &PasskeyConfig, &PendingPasskeys, &LoginThrottle, &Log, &RememberPasskey, &ShownBefore](KRESTServer& HTTP)
		{
			KString sIP = HTTP.GetRemoteIP();

			if (!LoginThrottle.Allowed(sIP))
			{
				Log(HTTP, "auth.passkey", "throttled", "", "");
				throw KHTTPError { KHTTPError::H4xx_TOOMANYREQUESTS, "Too many failed sign-in attempts. Please wait a few minutes and try again." };
			}

			// the log tells the cases apart, with the reason of a refusal
			auto Fail = [&](KStringView sOutcome, KStringView sUser, KStringView sReason, KStringViewZ sMessage)
			{
				LoginThrottle.Failure(sIP);
				Log(HTTP, "auth.passkey", sOutcome, "", sUser, sReason.empty() ? KJSON::object() : KJSON{{ "reason", sReason }});
				throw KHTTPError { KHTTPError::H4xx_NOTAUTH, sMessage };
			};

			const auto& sChallenge  = HTTP.json.rx("challenge").String();
			const auto& jCredential = HTTP.json.rx("credential");

			if (!PendingPasskeys.Take(sChallenge, ""))
			{
				Fail("expired", "", "", "Your sign-in timed out. Please try again.");
			}

			KSSOdUserStore::Passkey Passkey;

			if (!pUsers->GetPasskey(KWebAuthn::GetCredentialID(jCredential), Passkey) || !pUsers->Exists(Passkey.sUsername))
			{
				// a passkey that was removed here: do not ask this browser for it again
				RememberPasskey(HTTP, false);
				Fail("unknown", "", "", "This passkey is not registered here.");
			}

			KWebAuthn WebAuthn(PasskeyConfig);

			if (!WebAuthn.VerifyAuthentication(jCredential, sChallenge, Passkey.Credential))
			{
				Fail("refused", Passkey.sUsername, WebAuthn.Error(), "This passkey could not be verified.");
			}

			pUsers->UpdatePasskey(Passkey.Credential);

			Log(HTTP, "auth.login", "ok", Passkey.sUsername, Passkey.sUsername, {{ "factors", 2 }, { "method", "passkey" }});

			// Where the password is asked for as well, the session of this sign-in is
			// not enough yet: the browser comes back to the login page then.
			auto Methods = ShownBefore(HTTP, Passkey.sUsername);

			KSSOdSignIn::AddMethod(Methods, s_sMethodPasskey);

			auto sLocation = Server.CompleteLogin(HTTP, Passkey.sUsername, Methods);

			RememberPasskey(HTTP, true);

			HTTP.json.tx["redirect"] = sLocation.empty() ? KString("/") : sLocation;
		});

		// ---- the passkey as a step of its own, after the password or on top of a
		// session, where the application, the pages of kssod or the account ask for it:
		// the browser is asked for the passkeys of this account only. The page script
		// runs both requests, as for the sign-in with a passkey alone.
		Routes.AddRoute("/login/2fa/passkey/options").Post(
			[&pUsers, &PasskeyConfig, &Pending2FA](KRESTServer& HTTP)
		{
			const auto& sPending = HTTP.json.rx("pending").String();
			auto        P        = Pending2FA.Peek(sPending);

			if (!P.bValid || P.sMethod != "passkey")
			{
				throw KHTTPError { KHTTPError::H4xx_NOTAUTH, "Your sign-in timed out. Please sign in again." };
			}

			std::vector<KString> Allowed;

			for (const auto& Passkey : pUsers->ListPasskeys(P.sUsername))
			{
				Allowed.push_back(Passkey.Credential.sID);
			}

			KWebAuthn WebAuthn(PasskeyConfig);
			KString   sChallenge;
			auto      jOptions = WebAuthn.AuthenticationOptions(sChallenge, Allowed);

			if (!Pending2FA.SetChallenge(sPending, sChallenge))
			{
				throw KHTTPError { KHTTPError::H4xx_NOTAUTH, "Your sign-in timed out. Please sign in again." };
			}

			HTTP.json.tx["options"] = std::move(jOptions);
		});

		Routes.AddRoute("/login/2fa/passkey").Post(
			[&Server, &pUsers, &PasskeyConfig, &Pending2FA, &LoginThrottle, &Log, &RememberPasskey](KRESTServer& HTTP)
		{
			KString sIP = HTTP.GetRemoteIP();

			if (!LoginThrottle.Allowed(sIP))
			{
				Log(HTTP, "auth.passkey", "throttled", "", "");
				throw KHTTPError { KHTTPError::H4xx_TOOMANYREQUESTS, "Too many failed sign-in attempts. Please wait a few minutes and try again." };
			}

			const auto& sPending    = HTTP.json.rx("pending").String();
			const auto& jCredential = HTTP.json.rx("credential");
			auto        P           = Pending2FA.Peek(sPending);

			if (!P.bValid || P.sMethod != "passkey")
			{
				Log(HTTP, "auth.2fa", "expired", "", "");
				throw KHTTPError { KHTTPError::H4xx_NOTAUTH, "Your sign-in timed out. Please sign in again." };
			}

			// A refusal counts like a wrong code: after too many of them the login starts
			// over with the password. The log has the reason.
			auto Fail = [&](KStringView sReason)
			{
				LoginThrottle.Failure(sIP);

				if (!Pending2FA.RegisterFailure(sPending))
				{
					Log(HTTP, "auth.2fa", "too_many", "", P.sUsername, {{ "method", "passkey" }});
					throw KHTTPError { KHTTPError::H4xx_NOTAUTH, "Too many failed attempts. Please sign in again." };
				}

				Log(HTTP, "auth.2fa", "wrong", "", P.sUsername, {{ "method", "passkey" }, { "reason", sReason }});
				throw KHTTPError { KHTTPError::H4xx_NOTAUTH, "This passkey could not be verified." };
			};

			auto sChallenge = Pending2FA.TakeChallenge(sPending);

			if (sChallenge.empty())
			{
				Fail("no passkey request is open");
			}

			KSSOdUserStore::Passkey Passkey;

			// the passkey of another account does not finish this login
			if (!pUsers->GetPasskey(KWebAuthn::GetCredentialID(jCredential), Passkey) || Passkey.sUsername != P.sUsername)
			{
				Fail("not a passkey of the account");
			}

			KWebAuthn WebAuthn(PasskeyConfig);

			if (!WebAuthn.VerifyAuthentication(jCredential, sChallenge, Passkey.Credential))
			{
				Fail(WebAuthn.Error());
			}

			pUsers->UpdatePasskey(Passkey.Credential);
			Pending2FA.Consume(sPending);

			bool bPassword = KSSOdSignIn::HasMethod(P.Methods, s_sMethodPassword);

			Log(HTTP, "auth.login", "ok", P.sUsername, P.sUsername,
			    {{ "factors", bPassword ? 3 : 2 }, { "method", bPassword ? "password+passkey" : "passkey" }});

			KSSOdSignIn::AddMethod(P.Methods, s_sMethodPasskey);

			auto sLocation = Server.CompleteLogin(HTTP, P.sUsername, P.Methods);

			// the next sign-in in this browser starts with the passkey
			RememberPasskey(HTTP, true);

			HTTP.json.tx["redirect"] = sLocation.empty() ? KString("/") : sLocation;
		});

		// the passkey step without a passkey at hand: a link to the user's mailbox,
		// confirmed with the password, or the administrator has to help. Where an
		// application or the pages of kssod ask for the passkey, the link creates a new
		// one (see /passkey-setup). Where only the account requires it, the link turns
		// the requirement off (see /passkey-reset).
		Routes.AddRoute("/login/2fa/passkey/lost").Post(
			[&Log, &Server, &pUsers, &Pending2FA, &NoMailReason, &MailPasskeyReset, &MailPasskeySetup, PasskeyResetHold, &ShowLogin](KRESTServer& HTTP)
		{
			auto P = Pending2FA.Peek(HTTP.GetQueryParms()["pending"]);

			if (!P.bValid || P.sMethod != "passkey")
			{
				ShowLogin(HTTP, "Your sign-in timed out. Please sign in again.", KHTTPError::H4xx_NOTAUTH);
				return;
			}

			// the requirement of the account can be turned off, the level of an
			// application or of the pages of kssod cannot
			bool bNewPasskey = pUsers->GetSignInLevel(Server.PendingClientID(HTTP)) != KSSOdSignIn::Relaxed;

			if (!NoMailReason(P.sUsername).empty())
			{
				Log(HTTP, "account.passkey.required", "lost_no_mail", "", P.sUsername);
				RenderInfo(HTTP, "Ask your administrator",
				           bNewPasskey
				           ? kFormat("{} cannot mail you, so your administrator has to give you a link for a new passkey.",
				                     ServiceName())
				           : kFormat("{} cannot mail you, so your administrator has to turn off the requirement of a passkey "
				                     "for you. Afterwards you sign in with your password and can add a new passkey.", ServiceName()),
				           "/login", "Back to sign in");
				return;
			}

			auto tAllowed = pUsers->PasswordResetTime(P.sUsername) + PasskeyResetHold;

			if (KUnixTime::now() < tAllowed)
			{
				Log(HTTP, "account.passkey.required", "held", "", P.sUsername);
				RenderInfo(HTTP, "Not yet possible",
				           kFormat("Your password was reset by email recently. So that the mailbox alone cannot open "
				                   "the account, {} by email only from {} on.",
				                   bNewPasskey ? "a new passkey can be created" : "the requirement of a passkey can be turned off",
				                   kFormTimestamp(KUTCTime(tAllowed), "{:%Y-%m-%d %H:%M} UTC")),
				           "/login", "Back to sign in");
				return;
			}

			KString sErr;

			if (bNewPasskey)
			{
				if (!MailPasskeySetup(P.sUsername, sErr))
				{
					RenderInfo(HTTP, "Could not send the link", sErr, "/login", "Back to sign in", KHTTPError::H5xx_ERROR);
					return;
				}

				Log(HTTP, "account.passkey.setup", "sent", "", P.sUsername, {{ "lost", true }});
				RenderInfo(HTTP, "Check your email",
				           "We sent a link to the email address of your account. With it and your password you "
				           "create a new passkey, on the device that shall hold it. It is valid for one hour.",
				           "/login", "Back to sign in");
				return;
			}

			if (!MailPasskeyReset(P.sUsername, sErr))
			{
				RenderInfo(HTTP, "Could not send the link", sErr, "/login", "Back to sign in", KHTTPError::H5xx_ERROR);
				return;
			}

			Log(HTTP, "account.passkey.required", "reset_sent", "", P.sUsername);
			RenderInfo(HTTP, "Check your email",
			           "We sent a link to the email address of your account. With it and your password you "
			           "can sign in without a passkey again. It is valid for one hour.",
			           "/login", "Back to sign in");
		}).Parse(KRESTRoute::WWWFORM);

		Routes.AddRoute("/passkey-reset").Get(
			[&pUsers](KRESTServer& HTTP)
		{
			// the token is only looked at here, it is used up on submit
			KStringView sToken  = HTTP.GetQueryParms()["token"];
			KString     sTarget = pUsers->LookupEmailToken(sToken, "passkey-reset");

			if (sTarget.empty())
			{
				RenderInfo(HTTP, "Link not valid", "This link is invalid, has expired or was already used.",
				           "/login", "Sign in");
				return;
			}

			RenderPasskeyReset(HTTP, sToken, sTarget, {});
		});

		Routes.AddRoute("/passkey-reset").Post(
			[&Log, &pUsers, &LoginThrottle, PasskeyResetHold](KRESTServer& HTTP)
		{
			const auto& Q       = HTTP.GetQueryParms();
			KStringView sToken  = Q["token"];
			KString     sTarget = pUsers->LookupEmailToken(sToken, "passkey-reset");
			KString     sIP     = HTTP.GetRemoteIP();

			if (sTarget.empty())
			{
				RenderInfo(HTTP, "Link not valid", "This link is invalid, has expired or was already used.",
				           "/login", "Sign in");
				return;
			}

			if (!LoginThrottle.Allowed(sTarget) || !LoginThrottle.Allowed(sIP))
			{
				Log(HTTP, "account.passkey.required", "throttled", "", sTarget);
				RenderPasskeyReset(HTTP, sToken, sTarget, "Too many wrong passwords. Please wait a few minutes and try again.",
				                   KHTTPError::H4xx_TOOMANYREQUESTS);
				return;
			}

			// the mailbox proves one factor, the password the other - unless the
			// password itself came from the mailbox a short while ago
			auto tAllowed = pUsers->PasswordResetTime(sTarget) + PasskeyResetHold;

			if (KUnixTime::now() < tAllowed)
			{
				Log(HTTP, "account.passkey.required", "held", "", sTarget);
				RenderPasskeyReset(HTTP, sToken, sTarget,
				                   kFormat("Your password was reset by email recently. So that the mailbox alone cannot "
				                           "open the account, this is possible only from {} on.",
				                           kFormTimestamp(KUTCTime(tAllowed), "{:%Y-%m-%d %H:%M} UTC")),
				                   KHTTPError::H4xx_FORBIDDEN);
				return;
			}

			if (!pUsers->VerifyPassword(sTarget, Q["password"]))
			{
				LoginThrottle.Failure(sTarget);
				LoginThrottle.Failure(sIP);
				Log(HTTP, "account.passkey.required", "wrong_password", "", sTarget);
				RenderPasskeyReset(HTTP, sToken, sTarget, "The password is not correct.", KHTTPError::H4xx_NOTAUTH);
				return;
			}

			if (pUsers->ConsumeEmailToken(sToken, "passkey-reset") != sTarget)
			{
				RenderInfo(HTTP, "Link not valid", "This link is invalid, has expired or was already used.",
				           "/login", "Sign in");
				return;
			}

			LoginThrottle.Reset(sTarget);
			pUsers->SetPasskeyRequired(sTarget, false);
			Log(HTTP, "account.passkey.required", "reset", sTarget, sTarget);
			RenderInfo(HTTP, "A passkey is no longer required",
			           "Sign in with your password. On your account page, remove the passkey that you lost "
			           "and add a new one.",
			           "/login", "Sign in");
		}).Parse(KRESTRoute::WWWFORM);

		// the second login step without the device and without backup codes: a link to
		// the user's mailbox, confirmed with the password (see /totp-reset), or the
		// administrator has to help
		Routes.AddRoute("/login/2fa/lost").Post(
			[&Log, &pUsers, &Pending2FA, &NoMailReason, &MailTotpReset, TotpResetHold, &ShowLogin](KRESTServer& HTTP)
		{
			auto P = Pending2FA.Peek(HTTP.GetQueryParms()["pending"]);
			if (!P.bValid || P.sMethod != "totp")
			{
				ShowLogin(HTTP, "Your sign-in timed out. Please sign in again.", KHTTPError::H4xx_NOTAUTH);
				return;
			}

			if (!NoMailReason(P.sUsername).empty())
			{
				Log(HTTP, "account.2fa.totp", "lost_no_mail", "", P.sUsername);
				RenderInfo(HTTP, "Ask your administrator",
				           kFormat("{} cannot mail you, so your administrator has to remove two-step verification for you. "
				                   "Afterwards you sign in with your password and can set it up again.", ServiceName()),
				           "/login", "Back to sign in");
				return;
			}

			KUnixTime tAllowed = pUsers->PasswordResetTime(P.sUsername) + TotpResetHold;
			if (KUnixTime::now() < tAllowed)
			{
				Log(HTTP, "account.2fa.totp", "held", "", P.sUsername);
				RenderInfo(HTTP, "Not yet possible",
				           kFormat("Your password was reset by email recently. So that the mailbox alone cannot remove "
				                   "both factors, the authenticator app can be removed by email only from {} on. "
				                   "Until then, sign in with a backup code.",
				                   kFormTimestamp(KUTCTime(tAllowed), "{:%Y-%m-%d %H:%M} UTC")),
				           "/login", "Back to sign in");
				return;
			}

			KString sErr;
			if (!MailTotpReset(P.sUsername, sErr))
			{
				RenderInfo(HTTP, "Could not send the link", sErr, "/login", "Back to sign in", KHTTPError::H5xx_ERROR);
				return;
			}
			Log(HTTP, "account.2fa.totp", "reset_sent", "", P.sUsername);
			RenderInfo(HTTP, "Check your email",
			           "We sent a link to remove the authenticator app to the email address of your account. "
			           "It is valid for one hour.",
			           "/login", "Back to sign in");
		}).Parse(KRESTRoute::WWWFORM);

		// the old address cancels an address change by an administrator (the link in
		// the mail), or the signed-in user does on the account page
		Routes.AddRoute("/email/cancel").Get(
			[&pUsers](KRESTServer& HTTP)
		{
			// the token is only looked at here, it is used up on submit
			KStringView sToken    = HTTP.GetQueryParms()["token"];
			KString     sTarget   = pUsers->LookupEmailToken(sToken, "email-cancel");
			auto        Scheduled = pUsers->GetScheduledEmail(sTarget);
			if (sTarget.empty() || !Scheduled.bSet)
			{
				RenderInfo(HTTP, "Nothing to cancel",
				           "This link is invalid or has expired, or the change was already cancelled or applied.",
				           "/login", "Sign in");
				return;
			}
			RenderEmailCancel(HTTP, sToken, sTarget, Scheduled);
		});

		Routes.AddRoute("/email/cancel").Post(
			[&Log, &pUsers](KRESTServer& HTTP)
		{
			KStringView sToken    = HTTP.GetQueryParms()["token"];
			KString     sTarget   = pUsers->ConsumeEmailToken(sToken, "email-cancel");
			auto        Scheduled = pUsers->GetScheduledEmail(sTarget);
			if (sTarget.empty() || !pUsers->CancelScheduledEmail(sTarget))
			{
				RenderInfo(HTTP, "Nothing to cancel",
				           "This link is invalid or has expired, or the change was already cancelled or applied.",
				           "/login", "Sign in");
				return;
			}
			Log(HTTP, "account.email.scheduled_cancelled", "ok", "", sTarget, {{ "to", Scheduled.sEmail }, { "by", Scheduled.sBy }});
			RenderInfo(HTTP, "Change cancelled",
			           kFormat("The email address of {} stays {}. Your administrators are told about it.",
			                   sTarget, pUsers->GetEmail(sTarget)),
			           "/login", "Sign in");
		}).Parse(KRESTRoute::WWWFORM);

		Routes.AddRoute("/account/email/scheduled/cancel").Post(
			[&Log, &pSession, &pUsers, &Redirect](KRESTServer& HTTP)
		{
			KString sUser = CurrentUser(HTTP, *pSession);
			if (sUser.empty()) Redirect(HTTP, "/login");

			auto Scheduled = pUsers->GetScheduledEmail(sUser);
			if (pUsers->CancelScheduledEmail(sUser))
			{
				Log(HTTP, "account.email.scheduled_cancelled", "ok", sUser, sUser, {{ "to", Scheduled.sEmail }, { "by", Scheduled.sBy }});
			}
			Redirect(HTTP, "/account");
		}).Parse(KRESTRoute::WWWFORM);

		Routes.AddRoute("/totp-reset").Get(
			[&pUsers](KRESTServer& HTTP)
		{
			// the token is only looked at here, it is used up on submit
			KStringView sToken  = HTTP.GetQueryParms()["token"];
			KString     sTarget = pUsers->LookupEmailToken(sToken, "totp-reset");
			if (sTarget.empty())
			{
				RenderInfo(HTTP, "Link not valid", "This link is invalid, has expired or was already used.",
				           "/login", "Sign in");
				return;
			}
			RenderTotpReset(HTTP, sToken, sTarget, {});
		});

		Routes.AddRoute("/totp-reset").Post(
			[&Log, &pUsers, &LoginThrottle, TotpResetHold](KRESTServer& HTTP)
		{
			const auto& Q       = HTTP.GetQueryParms();
			KStringView sToken  = Q["token"];
			KString     sTarget = pUsers->LookupEmailToken(sToken, "totp-reset");
			KString     sIP     = HTTP.GetRemoteIP();

			if (sTarget.empty())
			{
				RenderInfo(HTTP, "Link not valid", "This link is invalid, has expired or was already used.",
				           "/login", "Sign in");
				return;
			}

			if (!LoginThrottle.Allowed(sTarget) || !LoginThrottle.Allowed(sIP))
			{
				Log(HTTP, "account.2fa.totp", "throttled", "", sTarget);
				RenderTotpReset(HTTP, sToken, sTarget, "Too many wrong passwords. Please wait a few minutes and try again.",
				                KHTTPError::H4xx_TOOMANYREQUESTS);
				return;
			}

			// the mailbox proves one factor, the password the other - unless the
			// password itself came from the mailbox a short while ago
			KUnixTime tAllowed = pUsers->PasswordResetTime(sTarget) + TotpResetHold;
			if (KUnixTime::now() < tAllowed)
			{
				Log(HTTP, "account.2fa.totp", "held", "", sTarget);
				RenderTotpReset(HTTP, sToken, sTarget,
				                kFormat("Your password was reset by email recently. So that the mailbox alone cannot "
				                        "remove both factors, this is possible only from {} on. Until then, sign in "
				                        "with a backup code.", kFormTimestamp(KUTCTime(tAllowed), "{:%Y-%m-%d %H:%M} UTC")),
				                KHTTPError::H4xx_FORBIDDEN);
				return;
			}

			if (!pUsers->VerifyPassword(sTarget, Q["password"]))
			{
				LoginThrottle.Failure(sTarget);
				LoginThrottle.Failure(sIP);
				Log(HTTP, "account.2fa.totp", "wrong_password", "", sTarget);
				RenderTotpReset(HTTP, sToken, sTarget, "The password is not correct.", KHTTPError::H4xx_NOTAUTH);
				return;
			}

			if (pUsers->ConsumeEmailToken(sToken, "totp-reset") != sTarget)
			{
				RenderInfo(HTTP, "Link not valid", "This link is invalid, has expired or was already used.",
				           "/login", "Sign in");
				return;
			}

			LoginThrottle.Reset(sTarget);
			pUsers->ClearTotp(sTarget); // drops the backup codes as well
			Log(HTTP, "account.2fa.totp", "reset", sTarget, sTarget);
			RenderInfo(HTTP, "Two-step verification is off",
			           "The authenticator app and the backup codes are removed. Sign in with your password, then "
			           "set up two-step verification again on your account page.",
			           "/login", "Sign in");
		}).Parse(KRESTRoute::WWWFORM);

		// resend the email sign-in code (email method only)
		Routes.AddRoute("/login/2fa/resend").Post(
			[&pUsers, &pSettings, &Pending2FA, &ShowLogin](KRESTServer& HTTP)
		{
			const auto& Q        = HTTP.GetQueryParms();
			KStringView sPending = Q["pending"];
			auto        P        = Pending2FA.Peek(sPending);
			if (!P.bValid || P.sMethod != "email")
			{
				ShowLogin(HTTP, "Your sign-in timed out. Please sign in again.", KHTTPError::H4xx_NOTAUTH);
				return;
			}
			// mint a new code on the EXISTING pending token (so the same form works on) -
			// a few times only, the token must not become a mail cannon
			KString sCode = KTOTP::GenerateNumericCode(6);
			if (!Pending2FA.SetEmailCode(sPending, KTOTP::HashCode(sCode)))
			{
				RenderTwoFactor(HTTP, sPending, "email", "No more codes can be sent for this sign-in. Enter the last code you received, or sign in again.",
				                true, KHTTPError::H4xx_TOOMANYREQUESTS);
				return;
			}
			KString sErr;
			SendMail(pSettings->GetSmtp(), pUsers->GetEmail(P.sUsername), kFormat("Your {} sign-in code", ServiceName()),
			         kFormat("Your sign-in code is {}\r\n\r\nIt expires in 5 minutes.", sCode), sErr);
			RenderTwoFactor(HTTP, sPending, "email", "A new code is on its way.", false);
		}).Parse(KRESTRoute::WWWFORM);

		Routes.AddRoute("/account").Get(
			[&pSession, &pUsers, &AccountStateFor, &Redirect](KRESTServer& HTTP)
		{
			KString sUser = CurrentUser(HTTP, *pSession);
			if (sUser.empty()) Redirect(HTTP, "/login");
			KJSON Claims;
			pUsers->GetClaims(sUser, Claims);
			RenderAccount(HTTP, sUser, pUsers->IsAdmin(sUser), Claims, {}, false, AccountStateFor(HTTP, sUser));
		});

		// sign out of every browser: end all of this user's OP login sessions, and
		// the refresh tokens of the apps. No further silent SSO can happen anywhere,
		// this browser is logged out at once, and an app the user is signed in to
		// asks for a new sign-in when its access token has run out and it comes for
		// a new one - without the refresh tokens it would get one for weeks. (An app
		// that keeps its own session and never asks again is the inherent limit of
		// provider-side logout; see the help text on the page.)
		Routes.AddRoute("/account/sessions/close-all").Post(
			[&pSession, &Server, &Redirect, &Log](KRESTServer& HTTP)
		{
			KString sUser = CurrentUser(HTTP, *pSession);
			if (sUser.empty()) Redirect(HTTP, "/login");
			std::size_t iSessions = Server.RevokeSubject(sUser);
			Log(HTTP, "session.close_all", "ok", sUser, sUser, {{ "sessions", iSessions }});
			HTTP.Response.Headers.Add(KHTTPHeader::SET_COOKIE, pSession->SerializeExpiryCookie());
			Redirect(HTTP, "/login");
		}).Parse(KRESTRoute::WWWFORM);

		// ----- access-denied interstitial -----
		// KOpenIDServer redirects here when a silently-resolved SSO session is not
		// authorized for the requested client — instead of dead-ending the user with
		// access_denied without a chance to pick the right account. The page offers
		// to switch account or to return to the app.
		Routes.AddRoute("/no-access").Get(
			[&pSession, &Server, &Redirect](KRESTServer& HTTP)
		{
			KString sUser = CurrentUser(HTTP, *pSession);
			if (sUser.empty()) Redirect(HTTP, "/login");
			RenderNoAccess(HTTP, sUser, Server.PendingClientID(HTTP));
		});

		// switch account: end the current session and return to the login screen. The
		// pending authorize request (a separate cookie) is preserved, so signing in as
		// a different account resumes it via CompleteLogin.
		Routes.AddRoute("/no-access/switch").Post(
			[&pSession, &Redirect, &Log](KRESTServer& HTTP)
		{
			KString     sUser  = CurrentUser(HTTP, *pSession);
			KStringView sToken = HTTP.GetCookie(pSession->GetCookieName());
			if (!sToken.empty()) pSession->Logout(sToken);
			if (!sUser.empty())  Log(HTTP, "auth.logout", "switch_account", sUser, sUser);
			HTTP.Response.Headers.Add(KHTTPHeader::SET_COOKIE, pSession->SerializeExpiryCookie());
			Redirect(HTTP, "/login");
		}).Parse(KRESTRoute::WWWFORM);

		// give up: hand error=access_denied back to the app and clear the pending request
		Routes.AddRoute("/no-access/decline").Post(
			[&Server, &Redirect](KRESTServer& HTTP)
		{
			KString sURL = Server.DeclineAccess(HTTP);
			if (sURL.empty()) sURL = "/";
			Redirect(HTTP, sURL);
		}).Parse(KRESTRoute::WWWFORM);

		// end a single session, identified by the opaque revoke id (a hash of the
		// token) shown in the list - we never accept a raw token from the client
		Routes.AddRoute("/account/sessions/close").Post(
			[&pSession, &Redirect, &Log](KRESTServer& HTTP)
		{
			KString sUser = CurrentUser(HTTP, *pSession);
			if (sUser.empty()) { Redirect(HTTP, "/login"); return; }

			KStringView sId = HTTP.GetQueryParms()["id"];
			if (!sId.empty())
			{
				KString sCurrentID = KSession::GetSessionID(HTTP.GetCookie(pSession->GetCookieName()));
				for (const auto& Rec : pSession->ListSessionsFor(sUser))
				{
					if (Rec.sID == sId)
					{
						pSession->LogoutByID(Rec.sID);
						Log(HTTP, "session.close", "ok", sUser, sUser, {{ "session_ip", Rec.sClientIP }});
						// if the user closed their own current session, also drop the cookie
						if (Rec.sID == sCurrentID)
						{
							HTTP.Response.Headers.Add(KHTTPHeader::SET_COOKIE, pSession->SerializeExpiryCookie());
							Redirect(HTTP, "/login");
							return;
						}
						break;
					}
				}
			}
			Redirect(HTTP, "/account");
		}).Parse(KRESTRoute::WWWFORM);

		Routes.AddRoute("/account/password").Post(
			[&Log, &pSession, &pUsers, &pGrants, &AccountStateFor, &Redirect](KRESTServer& HTTP)
		{
			KString sUser = CurrentUser(HTTP, *pSession);
			if (sUser.empty()) Redirect(HTTP, "/login");

			const auto& Q       = HTTP.GetQueryParms();
			KStringView sCurrent = Q["current"];
			KStringView sNew     = Q["new"];
			KStringView sConfirm = Q["confirm"];

			KJSON Claims;
			pUsers->GetClaims(sUser, Claims);
			bool bAdmin = pUsers->IsAdmin(sUser);

			KStringView sError;
			if      (!pUsers->VerifyPassword(sUser, sCurrent)) { Log(HTTP, "account.password", "wrong_password", sUser, sUser); sError = "Current password is incorrect."; }
			else if (sNew.size() < 8)                          sError = "New password must be at least 8 characters.";
			else if (sNew != sConfirm)                         sError = "New passwords do not match.";

			if (!sError.empty())
			{
				RenderAccount(HTTP, sUser, bAdmin, Claims, sError, true, AccountStateFor(HTTP, sUser),
				              KHTTPError::H4xx_BADREQUEST);
				return;
			}
			pUsers->ChangePassword(sUser, sNew);

			// a new password can follow a suspicion: whoever else holds a session or a
			// refresh token of the account loses it. This browser, which just proved
			// the old password, stays signed in.
			KString     sCurrentID = KSession::GetSessionID(HTTP.GetCookie(pSession->GetCookieName()));
			std::size_t iSessions { 0 };

			for (const auto& Rec : pSession->ListSessionsFor(sUser))
			{
				if (Rec.sID != sCurrentID && pSession->LogoutByID(Rec.sID))
				{
					++iSessions;
				}
			}

			pGrants->RevokeSubject(sUser);

			Log(HTTP, "account.password", "ok", sUser, sUser, {{ "sessions", iSessions }});
			RenderAccount(HTTP, sUser, bAdmin, Claims, "Password changed. Your other sessions were signed out, and your apps "
			              "ask for a new sign-in.", false, AccountStateFor(HTTP, sUser));
		}).Parse(KRESTRoute::WWWFORM);

		// ----- email: verification + email-OTP-as-2FA toggle -----

		// send (or resend) a verification link to the signed-in user's address
		Routes.AddRoute("/account/email/verify-send").Post(
			[&Log, &pSession, &pUsers, &pSettings, &sIssuer, &AccountStateFor, &Redirect](KRESTServer& HTTP)
		{
			KString sUser = CurrentUser(HTTP, *pSession);
			if (sUser.empty()) Redirect(HTTP, "/login");

			KJSON Claims;
			pUsers->GetClaims(sUser, Claims);
			bool bAdmin = pUsers->IsAdmin(sUser);

			KString sEmail = pUsers->GetEmail(sUser);
			if (sEmail.empty() || !pSettings->SmtpConfigured())
			{
				RenderAccount(HTTP, sUser, bAdmin, Claims, "Email is not available right now.", true,
				              AccountStateFor(HTTP, sUser), KHTTPError::H4xx_BADREQUEST);
				return;
			}

			KString sToken = pUsers->CreateEmailToken(sUser, "verify", sEmail); // payload: the address being confirmed
			Log(HTTP, "account.email.verify_sent", "ok", sUser, sUser, {{ "email", sEmail }});
			KString sErr;
			SendMail(pSettings->GetSmtp(), sEmail, kFormat("Confirm your {} email", ServiceName()),
			         kFormat("Hello {},\r\n\r\nplease confirm this address by opening:\r\n{}/verify-email?token={}"
			                 "\r\n\r\nThe link is valid for 24 hours.", sUser, sIssuer, sToken), sErr);

			RenderAccount(HTTP, sUser, bAdmin, Claims,
			              kFormat("We sent a verification link to {}.", sEmail), false, AccountStateFor(HTTP, sUser));
		}).Parse(KRESTRoute::WWWFORM);

		// self-service: change your own email address. Hardened, because email is the
		// account-recovery anchor: requires (a) re-authentication, uses (b) a pending-
		// change model (the new address is only swapped in once it is confirmed, so the
		// old one stays the active anchor meanwhile), and (c) emails a revert link to
		// the OLD address. Only offered when verification is possible (SMTP) — else
		// it is admin-only.
		Routes.AddRoute("/account/email").Post(
			[&Log, &pSession, &pUsers, &pSettings, &sIssuer, &AccountStateFor, &Redirect](KRESTServer& HTTP)
		{
			KString sUser = CurrentUser(HTTP, *pSession);
			if (sUser.empty()) Redirect(HTTP, "/login");

			bool        bAdmin    = pUsers->IsAdmin(sUser);
			const auto& Q         = HTTP.GetQueryParms();
			KStringView sNewEmail = Q["email"];
			KJSON       Claims;

			auto Fail = [&](KStringView sMsg, uint16_t iStatus, bool bIsError = true)
			{
				pUsers->GetClaims(sUser, Claims);
				RenderAccount(HTTP, sUser, bAdmin, Claims, sMsg, bIsError, AccountStateFor(HTTP, sUser), iStatus);
			};

			if (!pSettings->SmtpConfigured())
			{
				Fail("Changing your email needs an email relay configured by an administrator.", KHTTPError::H4xx_BADREQUEST);
				return;
			}
			// (a) re-auth: a logged-in-but-unattended session must not silently re-point
			// the recovery anchor
			if (!pUsers->VerifyPassword(sUser, Q["password"]))
			{
				Log(HTTP, "account.reauth", "wrong_password", sUser, sUser, {{ "action", "change_email" }});
				Fail("Please confirm your current password to change your email.", KHTTPError::H4xx_BADREQUEST);
				return;
			}
			if (sNewEmail.empty())
			{
				Fail("Please enter an email address.", KHTTPError::H4xx_BADREQUEST);
				return;
			}
			KString sOldEmail = pUsers->GetEmail(sUser);
			if (sNewEmail == sOldEmail)
			{
				Fail("That is already your email address.", 200, /*bIsError=*/false);
				return;
			}

			// (b) stage the change — do NOT swap the address in yet
			pUsers->SetPendingEmail(sUser, sNewEmail);
			Log(HTTP, "account.email.change_requested", "ok", sUser, sUser, {{ "new_email", sNewEmail }});
			KString sErr;

			// confirmation to the NEW address — clicking it completes the swap. The
			// token carries the target address so /verify-email can tell a pending-change
			// confirmation apart from a plain "verify my current address" link.
			KString sVerify = pUsers->CreateEmailToken(sUser, "verify", sNewEmail);
			SendMail(pSettings->GetSmtp(), sNewEmail, kFormat("Confirm your new {} email", ServiceName()),
			         kFormat("Hello {},\r\n\r\nconfirm this as your new address by opening:\r\n{}/verify-email?token={}"
			                 "\r\n\r\nUntil you do, your account keeps its current address. The link is valid for 24 hours.",
			                 sUser, sIssuer, sVerify), sErr);

			// (c) security notice + revert link to the OLD address. The token carries the
			// old address so even an already-completed change can be undone.
			if (!sOldEmail.empty())
			{
				KString sRevert = pUsers->CreateEmailToken(sUser, "revert", sOldEmail);
				SendMail(pSettings->GetSmtp(), sOldEmail, kFormat("Your {} email is being changed", ServiceName()),
				         kFormat("Hello {},\r\n\r\na change of your address to {} was requested. If this was you, "
				                 "confirm via the link sent to the new address.\r\n\r\nIf this was NOT you, cancel it and "
				                 "secure your account here:\r\n{}/undo-email-change?token={}\r\n\r\nThis link is valid for 7 days.",
				                 sUser, sNewEmail, sIssuer, sRevert), sErr);
			}

			pUsers->GetClaims(sUser, Claims);
			RenderAccount(HTTP, sUser, bAdmin, Claims,
			              kFormat("We sent a confirmation link to {}. Your current address stays active until you confirm it.", sNewEmail),
			              false, AccountStateFor(HTTP, sUser));
		}).Parse(KRESTRoute::WWWFORM);

		// public: the verification link from the email. The token carries the address
		// it was issued for: a pending change to that address, or the current address.
		// A link for any other address is stale - the address changed since it was sent.
		auto VerifyExpired = [](KRESTServer& HTTP)
		{
			// the link itself was well-formed; the token is just stale - a 200
			// outcome page reads better here than a 4xx for an emailed link
			RenderInfo(HTTP, "Link expired",
			           "This verification link is invalid or has expired. You can request a new one from your account.",
			           "/account", "Go to your account");
		};

		Routes.AddRoute("/verify-email").Get(
			[&pUsers, &VerifyExpired](KRESTServer& HTTP)
		{
			// the token is only looked at here, it is used up on submit
			KStringView sToken = HTTP.GetQueryParms()["token"];
			KString     sTarget;
			KString     sUser  = pUsers->LookupEmailToken(sToken, "verify", &sTarget);
			bool        bNew   = !sTarget.empty() && sTarget == pUsers->GetPendingEmail(sUser);

			if (sUser.empty() || sTarget.empty() || (!bNew && sTarget != pUsers->GetEmail(sUser)))
			{
				VerifyExpired(HTTP);
				return;
			}
			RenderEmailVerify(HTTP, sToken, sUser, sTarget, bNew);
		});

		Routes.AddRoute("/verify-email").Post(
			[&Log, &pUsers, &VerifyExpired](KRESTServer& HTTP)
		{
			KString sTarget;
			KString sUser = pUsers->ConsumeEmailToken(HTTP.GetQueryParms()["token"], "verify", &sTarget);
			if (sUser.empty() || sTarget.empty())
			{
				VerifyExpired(HTTP);
				return;
			}
			// if the address matches a pending change, this link confirms the NEW
			// address - swap it in. Otherwise it confirms the current address.
			if (sTarget == pUsers->GetPendingEmail(sUser))
			{
				pUsers->ApplyPendingEmail(sUser);
				Log(HTTP, "account.email.changed", "ok", sUser, sUser, {{ "email", sTarget }});
				RenderInfo(HTTP, "Email confirmed", "Thanks - your new email address is now active and verified.",
				           "/account", "Go to your account");
			}
			else if (sTarget == pUsers->GetEmail(sUser))
			{
				pUsers->SetEmailVerified(sUser, true);
				Log(HTTP, "account.email.verified", "ok", sUser, sUser);
				RenderInfo(HTTP, "Email confirmed", "Thanks - your email address is now verified.",
				           "/account", "Go to your account");
			}
			else
			{
				VerifyExpired(HTTP);
			}
		}).Parse(KRESTRoute::WWWFORM);

		// public: the revert/cancel link from the security notice sent to the OLD
		// address when an email change was requested (see /account/email). Undoes an
		// email-change takeover; the token carries the prior address.
		auto UndoExpired = [](KRESTServer& HTTP)
		{
			RenderInfo(HTTP, "Link expired",
			           "This link is invalid or has expired. If you still need to secure your account, "
			           "contact your administrator.", "/login", "Back to sign in");
		};

		Routes.AddRoute("/undo-email-change").Get(
			[&pUsers, &pSettings, &UndoExpired](KRESTServer& HTTP)
		{
			// the token is only looked at here, it is used up on submit
			KStringView sToken = HTTP.GetQueryParms()["token"];
			KString     sOldEmail;
			KString     sUser  = pUsers->LookupEmailToken(sToken, "revert", &sOldEmail);
			if (sUser.empty())
			{
				UndoExpired(HTTP);
				return;
			}
			RenderEmailUndo(HTTP, sToken, sUser, sOldEmail, pUsers->GetEmail(sUser), pUsers->GetPendingEmail(sUser),
			                pSettings->ForcePwOnRevert());
		});

		Routes.AddRoute("/undo-email-change").Post(
			[&Log, &pUsers, &pSettings, &Server, &UndoExpired, &Redirect](KRESTServer& HTTP)
		{
			KString sOldEmail;
			KString sUser = pUsers->ConsumeEmailToken(HTTP.GetQueryParms()["token"], "revert", &sOldEmail);
			if (sUser.empty())
			{
				UndoExpired(HTTP);
				return;
			}

			// always sign the user out everywhere, and take the refresh tokens at the
			// apps as well - this kicks the attacker's sessions
			Server.RevokeSubject(sUser);

			// Fall 1 — the change never completed (current address still equals the old
			// one): nothing was compromised, just cancel the staged change. A stale verify
			// link is then harmless (with no pending change it only re-verifies the old
			// address). No forced password reset.
			if (pUsers->GetEmail(sUser) == sOldEmail)
			{
				pUsers->SetPendingEmail(sUser, "");
				Log(HTTP, "account.email.change_cancelled", "ok", sUser, sUser);
				RenderInfo(HTTP, "Change cancelled",
				           "The pending email change was cancelled and all sessions were signed out. "
				           "If you didn't start this, change your password to be safe.",
				           "/login", "Back to sign in");
				return;
			}

			// Fall 2 — the change had already completed: restore the prior address.
			pUsers->RestoreEmail(sUser, sOldEmail);
			Log(HTTP, "account.email.reverted", "ok", sUser, sUser, {{ "email", sOldEmail }});

			// the attacker controlled the new mailbox and may have reset the password.
			// Whether to force a fresh password here is the admin-configurable policy
			// (default on). We reuse the recovery flow for the forced reset.
			if (pSettings->ForcePwOnRevert())
			{
				KString sReset = pUsers->CreateEmailToken(sUser, "recovery");
				Redirect(HTTP, kFormat("/reset?token={}", sReset));
			}

			RenderInfo(HTTP, "Change reverted",
			           "Your previous email address was restored and all sessions were signed out. "
			           "We strongly recommend you reset your password now.",
			           "/forgot", "Reset password");
		}).Parse(KRESTRoute::WWWFORM);

		// turn email codes on/off as the second factor (verified address required)
		Routes.AddRoute("/account/2fa/email/on").Post(
			[&Log, &pSession, &pUsers, &pSettings, &Redirect](KRESTServer& HTTP)
		{
			KString sUser = CurrentUser(HTTP, *pSession);
			if (sUser.empty()) Redirect(HTTP, "/login");
			// only meaningful with a verified address and a working relay
			if (pSettings->SmtpConfigured() && pUsers->IsEmailVerified(sUser))
			{
				pUsers->SetEmailOtp(sUser, true);
				Log(HTTP, "account.2fa.email", "on", sUser, sUser);
			}
			Redirect(HTTP, "/account");
		}).Parse(KRESTRoute::WWWFORM);

		Routes.AddRoute("/account/2fa/email/off").Post(
			[&Log, &pSession, &pUsers, &AccountStateFor, &Redirect](KRESTServer& HTTP)
		{
			KString sUser = CurrentUser(HTTP, *pSession);
			if (sUser.empty()) Redirect(HTTP, "/login");
			// weakening the account needs the password, not only the session
			if (!pUsers->VerifyPassword(sUser, HTTP.GetQueryParms()["password"]))
			{
				Log(HTTP, "account.reauth", "wrong_password", sUser, sUser, {{ "action", "disable_email_2fa" }});
				KJSON Claims;
				pUsers->GetClaims(sUser, Claims);
				RenderAccount(HTTP, sUser, pUsers->IsAdmin(sUser), Claims,
				              "Please confirm your password to turn off email codes.", true,
				              AccountStateFor(HTTP, sUser), KHTTPError::H4xx_BADREQUEST);
				return;
			}
			pUsers->SetEmailOtp(sUser, false);
			Log(HTTP, "account.2fa.email", "off", sUser, sUser);
			Redirect(HTTP, "/account");
		}).Parse(KRESTRoute::WWWFORM);

		// ----- password recovery (public) -----

		Routes.AddRoute("/forgot").Get(
			[&pSession, &pSettings, &Redirect](KRESTServer& HTTP)
		{
			if (!CurrentUser(HTTP, *pSession).empty()) Redirect(HTTP, "/account");
			if (!pSettings->SmtpConfigured())          Redirect(HTTP, "/login"); // feature off
			RenderForgot(HTTP, {}, false);
		});

		Routes.AddRoute("/forgot").Post(
			[&pUsers, &pSettings, &sIssuer, &RecoveryThrottle, &Log](KRESTServer& HTTP)
		{
			KStringView sEmail = HTTP.GetQueryParms()["email"];
			KString     sIP    = HTTP.GetRemoteIP();

			// look the user up, but never reveal whether the address exists: the
			// response is identical whether or not we actually sent anything - also
			// when the address is throttled (it counts every request, not only hits)
			bool bAllowed = RecoveryThrottle.Allowed(sIP);
			RecoveryThrottle.Failure(sIP);

			// the user gets one answer for all of these, the log tells them apart
			if (!bAllowed)
			{
				Log(HTTP, "auth.recovery", "throttled", "", sEmail);
			}
			else if (!pSettings->SmtpConfigured())
			{
				Log(HTTP, "auth.recovery", "no_smtp", "", sEmail);
			}
			else
			{
				KString sUser = pUsers->FindByEmail(sEmail);
				if (sUser.empty() || !pUsers->IsEmailVerified(sUser))
				{
					Log(HTTP, "auth.recovery", sUser.empty() ? "unknown_email" : "unverified_email", "", sEmail);
				}
			}
			if (bAllowed && pSettings->SmtpConfigured())
			{
				KString sUser = pUsers->FindByEmail(sEmail);
				if (!sUser.empty() && pUsers->IsEmailVerified(sUser))
				{
					Log(HTTP, "auth.recovery", "sent", "", sUser, {{ "email", sEmail }});
					KString sToken = pUsers->CreateEmailToken(sUser, "recovery");
					KString sErr;
					SendMail(pSettings->GetSmtp(), sEmail, kFormat("Reset your {} password", ServiceName()),
					         kFormat("Hello {},\r\n\r\nto choose a new password, open:\r\n{}/reset?token={}"
					                 "\r\n\r\nThe link is valid for one hour. If you did not request this, "
					                 "you can ignore this email.", sUser, sIssuer, sToken), sErr);
				}
			}
			RenderInfo(HTTP, "Check your email",
			           "If that address belongs to an account, we just sent a password reset link.",
			           "/login", "Back to sign in");
		}).Parse(KRESTRoute::WWWFORM);

		// ----- account setup (public): an invited user chooses the first password -----

		auto SetupInvalid = [](KRESTServer& HTTP)
		{
			RenderInfo(HTTP, "Link not valid",
			           "This setup link is invalid, has expired or was already used. If you did not "
			           "use it yourself, tell your administrator, who can send you a new one.",
			           "/login", "Sign in");
		};

		Routes.AddRoute("/setup").Get(
			[&pUsers, &SetupInvalid](KRESTServer& HTTP)
		{
			// the token is only looked at here, it is used up on submit
			KStringView sToken  = HTTP.GetQueryParms()["token"];
			KString     sTarget = pUsers->LookupEmailToken(sToken, "setup");

			if (sTarget.empty() || !pUsers->IsInvited(sTarget))
			{
				SetupInvalid(HTTP);
				return;
			}

			KString sEmail = pUsers->GetEmail(sTarget);
			RenderSetup(HTTP, sToken, sTarget, sEmail, !sEmail.empty() && !pUsers->IsEmailVerified(sTarget), {});
		});

		Routes.AddRoute("/setup").Post(
			[&Log, &pUsers, &SetupInvalid](KRESTServer& HTTP)
		{
			const auto& Q        = HTTP.GetQueryParms();
			KStringView sToken   = Q["token"];
			KStringView sNew     = Q["new"];
			KStringView sConfirm = Q["confirm"];
			KString     sTarget  = pUsers->LookupEmailToken(sToken, "setup");

			if (sTarget.empty() || !pUsers->IsInvited(sTarget))
			{
				SetupInvalid(HTTP);
				return;
			}

			KString sEmail        = pUsers->GetEmail(sTarget);
			bool    bConfirmEmail = !sEmail.empty() && !pUsers->IsEmailVerified(sTarget);

			KStringView sError;
			if      (sNew.size() < 8)  sError = "The password must be at least 8 characters.";
			else if (sNew != sConfirm) sError = "The passwords do not match.";

			if (!sError.empty())
			{
				RenderSetup(HTTP, sToken, sTarget, sEmail, bConfirmEmail, sError, KHTTPError::H4xx_BADREQUEST);
				return;
			}

			// consume the token only now that the input is valid (a typo does not burn
			// the link) - of two concurrent submits only one gets it
			if (pUsers->ConsumeEmailToken(sToken, "setup") != sTarget || !pUsers->IsInvited(sTarget))
			{
				SetupInvalid(HTTP);
				return;
			}

			pUsers->ChangePassword(sTarget, sNew);

			// the user confirms an address that the administrator entered
			bool bConfirmed = bConfirmEmail && !Q["email_ok"].empty();
			if (bConfirmed) pUsers->SetEmailVerified(sTarget, true);

			Log(HTTP, "account.setup", "ok", sTarget, sTarget, {{ "email_confirmed", bConfirmed }});
			RenderInfo(HTTP, "Your account is ready",
			           kFormat("You can sign in now as {}. On your account page you can turn on "
			                   "two-step verification.", sTarget),
			           "/login", "Sign in");
		}).Parse(KRESTRoute::WWWFORM);

		Routes.AddRoute("/reset").Get(
			[](KRESTServer& HTTP)
		{
			// the token is validated on submit; here we just carry it into the form
			RenderReset(HTTP, HTTP.GetQueryParms()["token"], {});
		});

		Routes.AddRoute("/reset").Post(
			[&Log, &pUsers, &Server](KRESTServer& HTTP)
		{
			const auto& Q       = HTTP.GetQueryParms();
			KStringView sToken  = Q["token"];
			KStringView sNew     = Q["new"];
			KStringView sConfirm = Q["confirm"];

			if (sNew.size() < 8)
			{
				RenderReset(HTTP, sToken, "New password must be at least 8 characters.", KHTTPError::H4xx_BADREQUEST);
				return;
			}
			if (sNew != sConfirm)
			{
				RenderReset(HTTP, sToken, "New passwords do not match.", KHTTPError::H4xx_BADREQUEST);
				return;
			}
			// consume the token only now that the input is valid (so a typo does not
			// burn the one-shot link)
			KString sUser = pUsers->ConsumeEmailToken(sToken, "recovery");
			if (sUser.empty())
			{
				RenderInfo(HTTP, "Link expired",
				           "This reset link is invalid or has expired. Please request a new one.",
				           "/forgot", "Request a new link");
				return;
			}
			pUsers->ChangePassword(sUser, sNew);
			pUsers->NotePasswordReset(sUser);
			// a reset can follow a compromise: whoever holds a session or a refresh
			// token of the account loses it
			std::size_t iSessions = Server.RevokeSubject(sUser);
			Log(HTTP, "auth.recovery", "password_reset", "", sUser, {{ "sessions", iSessions }});
			RenderInfo(HTTP, "Password updated", "Your password has been changed, and every session of your "
			           "account was signed out. You can sign in now.",
			           "/login", "Sign in");
		}).Parse(KRESTRoute::WWWFORM);

		// ----- two-step verification (TOTP) enrolment -----

		// step 1: mint a fresh secret and show it for the user to add to their app
		Routes.AddRoute("/account/2fa/setup").Post(
			[&pSession, &pUsers, &Enrolments, &Redirect](KRESTServer& HTTP)
		{
			KString sUser = CurrentUser(HTTP, *pSession);
			if (sUser.empty()) Redirect(HTTP, "/login");
			// the secret stays on the server until the code confirms it
			Render2FASetup(HTTP, sUser, pUsers->IsAdmin(sUser), Enrolments.Begin(sUser), "");
		}).Parse(KRESTRoute::WWWFORM);

		// step 2: the user confirmed a code -> store the secret, hand out backup codes
		Routes.AddRoute("/account/2fa/enable").Post(
			[&Log, &pSession, &pUsers, &Enrolments, &Redirect](KRESTServer& HTTP)
		{
			KString sUser = CurrentUser(HTTP, *pSession);
			if (sUser.empty()) Redirect(HTTP, "/login");

			// the secret is the one we showed on the setup page - never one the browser sends
			KString sSecret = Enrolments.Get(sUser);
			if (sSecret.empty()) Redirect(HTTP, "/account"); // no enrolment in progress, or it expired

			const auto& Q = HTTP.GetQueryParms();
			if (!KTOTP(sSecret).Verify(Q["code"]))
			{
				// wrong code: re-show the SAME secret so the user can retry
				Render2FASetup(HTTP, sUser, pUsers->IsAdmin(sUser), sSecret,
				               "That code did not match. Check the time on your device and try again.",
				               KHTTPError::H4xx_BADREQUEST);
				return;
			}
			Enrolments.Consume(sUser);
			pUsers->SetTotpSecret(sUser, sSecret);
			Log(HTTP, "account.2fa.totp", "enabled", sUser, sUser);

			// issue a fresh set of single-use backup codes (stored hashed)
			auto Codes = KTOTP::GenerateBackupCodes();
			std::vector<KString> Hashes;
			Hashes.reserve(Codes.size());
			for (const auto& sCode : Codes) Hashes.push_back(KTOTP::HashCode(sCode));
			pUsers->SetBackupCodes(sUser, Hashes);

			RenderBackupCodes(HTTP, sUser, pUsers->IsAdmin(sUser), Codes);
		}).Parse(KRESTRoute::WWWFORM);

		// ---- passkeys of the signed-in user. The page script (see kssod_ui.cpp) asks
		// for the options and posts what the authenticator made of them.
		Routes.AddRoute("/account/passkeys/options").Post(
			[&Log, &pSession, &pUsers, &PendingPasskeys, &RecoveryThrottle, &PasskeyProofFor, &MailPasskeySetup, &NewPasskeyOptions](KRESTServer& HTTP)
		{
			KString sUser = CurrentUser(HTTP, *pSession);

			if (sUser.empty())
			{
				throw KHTTPError { KHTTPError::H4xx_NOTAUTH, "Please sign in again." };
			}

			// a passkey is a new way into the account - a hijacked session must not be
			// able to add one without the password
			if (!pUsers->VerifyPassword(sUser, HTTP.json.rx("password").String()))
			{
				Log(HTTP, "account.reauth", "wrong_password", sUser, sUser, {{ "action", "add_passkey" }});
				throw KHTTPError { KHTTPError::H4xx_FORBIDDEN, "Please confirm your password to add a passkey." };
			}

			// and it opens what the password does not: the password alone does not get one
			KSession::Record Record;
			CurrentSession(HTTP, *pSession, Record);

			switch (PasskeyProofFor(sUser, KOpenIDServer::GetAuthenticationMethods(Record)))
			{
				case PasskeyProof::Enough:
					break;

				case PasskeyProof::Passkey:
					Log(HTTP, "account.passkey", "needs_passkey", sUser, sUser);
					throw KHTTPError { KHTTPError::H4xx_FORBIDDEN, "To add another passkey, sign out and sign in with a passkey that you have." };

				case PasskeyProof::SignIn:
					Log(HTTP, "account.passkey", "needs_sign_in", sUser, sUser);
					throw KHTTPError { KHTTPError::H4xx_FORBIDDEN, "To add a passkey, sign out and sign in again." };

				case PasskeyProof::MailLink:
				{
					KString sError;

					if (!RecoveryThrottle.Allowed(HTTP.GetRemoteIP()))
					{
						throw KHTTPError { KHTTPError::H4xx_TOOMANYREQUESTS, "Please wait a few minutes and try again." };
					}

					RecoveryThrottle.Failure(HTTP.GetRemoteIP());

					if (!MailPasskeySetup(sUser, sError))
					{
						Log(HTTP, "account.passkey.setup", "failed", sUser, sUser, {{ "error", sError }});
						throw KHTTPError { KHTTPError::H5xx_ERROR, kFormat("Could not send the link: {}", sError) };
					}

					Log(HTTP, "account.passkey.setup", "sent", sUser, sUser);
					throw KHTTPError { KHTTPError::H4xx_FORBIDDEN,
					                   "The first passkey of your account takes a link, which we sent to your email address. "
					                   "Open it on the device that shall hold the passkey. It is valid for one hour." };
				}
			}

			KString sChallenge;
			auto    jOptions = NewPasskeyOptions(sUser, sChallenge);

			if (!PendingPasskeys.Add(sChallenge, sUser))
			{
				throw KHTTPError { KHTTPError::H5xx_UNAVAILABLE, "A passkey cannot be added right now. Please try again in a few minutes." };
			}

			HTTP.json.tx["options"] = std::move(jOptions);
		});

		Routes.AddRoute("/account/passkeys/add").Post(
			[&pSession, &PendingPasskeys, &RememberPasskey, &AddNewPasskey](KRESTServer& HTTP)
		{
			KString sUser = CurrentUser(HTTP, *pSession);

			if (sUser.empty())
			{
				throw KHTTPError { KHTTPError::H4xx_NOTAUTH, "Please sign in again." };
			}

			const auto& sChallenge = HTTP.json.rx("challenge").String();

			// only the challenge that this user got with a confirmed password
			if (!PendingPasskeys.Take(sChallenge, sUser))
			{
				throw KHTTPError { KHTTPError::H4xx_BADREQUEST, "The request timed out. Please try again." };
			}

			AddNewPasskey(HTTP, sUser, sChallenge);

			// the next sign-in in this browser starts with the new passkey
			RememberPasskey(HTTP, true);

			HTTP.json.tx["added"] = true;
		});

		Routes.AddRoute("/account/passkeys/delete").Post(
			[&Log, &pSession, &pUsers, &AccountStateFor, &Redirect, &RememberPasskey](KRESTServer& HTTP)
		{
			KString sUser = CurrentUser(HTTP, *pSession);

			if (sUser.empty())
			{
				Redirect(HTTP, "/login");
			}

			// the last passkey of an account that requires one stays, or its user could
			// not sign in anymore
			if (pUsers->IsPasskeyRequired(sUser) && pUsers->ListPasskeys(sUser).size() <= 1)
			{
				KJSON Claims;
				pUsers->GetClaims(sUser, Claims);
				RenderAccount(HTTP, sUser, pUsers->IsAdmin(sUser), Claims,
				              "Your account requires a passkey to sign in. Add another passkey first, or turn "
				              "the requirement off.", true,
				              AccountStateFor(HTTP, sUser), KHTTPError::H4xx_BADREQUEST);
				return;
			}

			// removing a way in weakens nothing, so this asks for no password
			if (pUsers->DeletePasskey(sUser, KBase64Url::Decode(HTTP.GetQueryParms()["id"])))
			{
				Log(HTTP, "account.passkey", "removed", sUser, sUser);

				if (pUsers->ListPasskeys(sUser).empty())
				{
					// no passkey left to ask for
					RememberPasskey(HTTP, false);
				}
			}

			Redirect(HTTP, "/account");
		}).Parse(KRESTRoute::WWWFORM);

		// require a passkey: from now on the password signs in only together with one
		Routes.AddRoute("/account/passkeys/require/on").Post(
			[&Log, &pSession, &pUsers, &pGrants, &AccountStateFor, &Redirect, &RememberPasskey](KRESTServer& HTTP)
		{
			KString sUser = CurrentUser(HTTP, *pSession);

			if (sUser.empty())
			{
				Redirect(HTTP, "/login");
			}

			KJSON Claims;
			pUsers->GetClaims(sUser, Claims);

			if (!KSSOdUserStore::CanRequirePasskey(pUsers->ListPasskeys(sUser)))
			{
				RenderAccount(HTTP, sUser, pUsers->IsAdmin(sUser), Claims,
				              "To require a passkey, the account needs two passkeys, or one that is synced to "
				              "your other devices.", true,
				              AccountStateFor(HTTP, sUser), KHTTPError::H4xx_BADREQUEST);
				return;
			}

			pUsers->SetPasskeyRequired(sUser, true);

			// Whoever else got into the account with the password alone loses the session
			// and the refresh tokens. This browser stays signed in.
			KString     sCurrentID = KSession::GetSessionID(HTTP.GetCookie(pSession->GetCookieName()));
			std::size_t iSessions { 0 };

			for (const auto& Rec : pSession->ListSessionsFor(sUser))
			{
				if (Rec.sID != sCurrentID && pSession->LogoutByID(Rec.sID))
				{
					++iSessions;
				}
			}

			pGrants->RevokeSubject(sUser);

			Log(HTTP, "account.passkey.required", "on", sUser, sUser, {{ "sessions", iSessions }});

			// the next sign-in in this browser starts with the passkey
			RememberPasskey(HTTP, true);

			RenderAccount(HTTP, sUser, pUsers->IsAdmin(sUser), Claims,
			              "Your account now requires a passkey to sign in. Your other sessions were signed out, "
			              "and your apps ask for a new sign-in.", false, AccountStateFor(HTTP, sUser));
		}).Parse(KRESTRoute::WWWFORM);

		Routes.AddRoute("/account/passkeys/require/off").Post(
			[&Log, &pSession, &pUsers, &AccountStateFor, &Redirect](KRESTServer& HTTP)
		{
			KString sUser = CurrentUser(HTTP, *pSession);

			if (sUser.empty())
			{
				Redirect(HTTP, "/login");
			}

			// weakening the account needs the password, not only the session
			if (!pUsers->VerifyPassword(sUser, HTTP.GetQueryParms()["password"]))
			{
				Log(HTTP, "account.reauth", "wrong_password", sUser, sUser, {{ "action", "passkey_not_required" }});
				KJSON Claims;
				pUsers->GetClaims(sUser, Claims);
				RenderAccount(HTTP, sUser, pUsers->IsAdmin(sUser), Claims,
				              "Please confirm your password to sign in without a passkey again.", true,
				              AccountStateFor(HTTP, sUser), KHTTPError::H4xx_BADREQUEST);
				return;
			}

			pUsers->SetPasskeyRequired(sUser, false);
			Log(HTTP, "account.passkey.required", "off", sUser, sUser);
			Redirect(HTTP, "/account");
		}).Parse(KRESTRoute::WWWFORM);

		// regenerate backup codes (invalidates the previous set)
		Routes.AddRoute("/account/2fa/backup").Post(
			[&Log, &pSession, &pUsers, &AccountStateFor, &Redirect](KRESTServer& HTTP)
		{
			KString sUser = CurrentUser(HTTP, *pSession);
			if (sUser.empty())        Redirect(HTTP, "/login");
			if (!pUsers->HasTotp(sUser)) Redirect(HTTP, "/account"); // nothing to back up

			// new backup codes are valid second factors - a hijacked session must not
			// be able to obtain them without the password
			if (!pUsers->VerifyPassword(sUser, HTTP.GetQueryParms()["password"]))
			{
				Log(HTTP, "account.reauth", "wrong_password", sUser, sUser, {{ "action", "regenerate_backup_codes" }});
				KJSON Claims;
				pUsers->GetClaims(sUser, Claims);
				RenderAccount(HTTP, sUser, pUsers->IsAdmin(sUser), Claims,
				              "Please confirm your password to regenerate the backup codes.", true,
				              AccountStateFor(HTTP, sUser), KHTTPError::H4xx_BADREQUEST);
				return;
			}

			auto Codes = KTOTP::GenerateBackupCodes();
			std::vector<KString> Hashes;
			Hashes.reserve(Codes.size());
			for (const auto& sCode : Codes) Hashes.push_back(KTOTP::HashCode(sCode));
			pUsers->SetBackupCodes(sUser, Hashes);
			Log(HTTP, "account.2fa.backup_codes", "regenerated", sUser, sUser);

			RenderBackupCodes(HTTP, sUser, pUsers->IsAdmin(sUser), Codes);
		}).Parse(KRESTRoute::WWWFORM);

		// disable 2FA (drops the secret and any remaining backup codes)
		Routes.AddRoute("/account/2fa/disable").Post(
			[&Log, &pSession, &pUsers, &AccountStateFor, &Redirect](KRESTServer& HTTP)
		{
			KString sUser = CurrentUser(HTTP, *pSession);
			if (sUser.empty()) Redirect(HTTP, "/login");
			// weakening the account needs the password, not only the session
			if (!pUsers->VerifyPassword(sUser, HTTP.GetQueryParms()["password"]))
			{
				Log(HTTP, "account.reauth", "wrong_password", sUser, sUser, {{ "action", "disable_totp" }});
				KJSON Claims;
				pUsers->GetClaims(sUser, Claims);
				RenderAccount(HTTP, sUser, pUsers->IsAdmin(sUser), Claims,
				              "Please confirm your password to turn off two-step verification.", true,
				              AccountStateFor(HTTP, sUser), KHTTPError::H4xx_BADREQUEST);
				return;
			}
			pUsers->ClearTotp(sUser);
			Log(HTTP, "account.2fa.totp", "disabled", sUser, sUser);
			Redirect(HTTP, "/account");
		}).Parse(KRESTRoute::WWWFORM);

		// ========================== admin web UI =============================

		Routes.AddRoute("/admin").Get(
			[&pSession, &pUsers](KRESTServer& HTTP)
		{
			KString sUser;
			if (!GateAdmin(HTTP, *pSession, *pUsers, sUser)) return;
			RenderAdminHome(HTTP, sUser);
		});

		// ----- settings: the mail relay (read-only, set by the operator), security, alerts -----
		Routes.AddRoute("/admin/settings").Get(
			[&pSession, &pUsers, &pSettings, &sSettingsFile](KRESTServer& HTTP)
		{
			KString sUser;
			if (!GateAdmin(HTTP, *pSession, *pUsers, sUser)) return;
			RenderSettings(HTTP, sUser, pSettings->GetSmtp(), sSettingsFile, pSettings->LoadAlerts(), {}, false,
			               pSettings->ForcePwOnRevert(), pSettings->GetOwnLevel());
		});

		// security policy toggle: force a password reset when an email-change takeover
		// is reverted after it had already completed (default on)
		Routes.AddRoute("/admin/settings/security").Post(
			[&Log, &pSession, &pUsers, &pSettings, &sSettingsFile](KRESTServer& HTTP)
		{
			KString sUser;
			if (!GateAdmin(HTTP, *pSession, *pUsers, sUser)) return;

			const auto& Q        = HTTP.GetQueryParms();
			auto        OwnLevel = KSSOdSignIn::FromName(Q["own_level"]);

			// an administrator who cannot create a passkey, on a device without one,
			// would not come back to these pages
			if (OwnLevel == KSSOdSignIn::High && pUsers->ListPasskeys(sUser).empty())
			{
				RenderSettings(HTTP, sUser, pSettings->GetSmtp(), sSettingsFile, pSettings->LoadAlerts(),
				               "Add a passkey to your own account first: without one you could not open these pages again.",
				               true, pSettings->ForcePwOnRevert(), pSettings->GetOwnLevel(), KHTTPError::H4xx_BADREQUEST);
				return;
			}

			bool bForce = !Q["force_pw_on_revert"].empty();
			pSettings->SetForcePwOnRevert(bForce);
			pSettings->SetOwnLevel(OwnLevel);
			Log(HTTP, "admin.settings.security", "ok", sUser, "",
			    {{ "force_pw_on_revert", bForce }, { "own_level", KSSOdSignIn::GetName(OwnLevel) }});
			RenderSettings(HTTP, sUser, pSettings->GetSmtp(), sSettingsFile, pSettings->LoadAlerts(), "Security settings saved.", false,
			               pSettings->ForcePwOnRevert(), pSettings->GetOwnLevel());
		}).Parse(KRESTRoute::WWWFORM);

		// fire a one-off test message to confirm the relay actually works
		Routes.AddRoute("/admin/settings/alerts").Post(
			[&Log, &pSession, &pUsers, &pSettings, &sSettingsFile](KRESTServer& HTTP)
		{
			KString sUser;
			if (!GateAdmin(HTTP, *pSession, *pUsers, sUser)) return;

			const auto& Q = HTTP.GetQueryParms();
			KSSOdSettingsStore::Alerts A;
			A.bEnabled  = !Q["enabled"].empty();
			A.bDigest   = !Q["digest"].empty();
			A.Cooldown  = std::chrono::hours(std::min<uint32_t>(std::max<uint32_t>(Q["cooldown_h"].UInt32(), 1), 168));
			A.iDailyMax = static_cast<uint16_t>(std::min<uint32_t>(std::max<uint32_t>(Q["daily_max"].UInt32(), 1), 100));
			pSettings->SaveAlerts(A);
			Log(HTTP, "admin.settings.alerts", "ok", sUser, "",
			    {{ "enabled", A.bEnabled }, { "cooldown_h", A.Cooldown.hours().count() }, { "daily_max", A.iDailyMax }, { "digest", A.bDigest }});
			RenderSettings(HTTP, sUser, pSettings->GetSmtp(), sSettingsFile, A, "Alert settings saved.", false,
			               pSettings->ForcePwOnRevert(), pSettings->GetOwnLevel());
		}).Parse(KRESTRoute::WWWFORM);

		Routes.AddRoute("/admin/settings/test").Post(
			[&Log, &pSession, &pUsers, &pSettings, &sSettingsFile](KRESTServer& HTTP)
		{
			KString sUser;
			if (!GateAdmin(HTTP, *pSession, *pUsers, sUser)) return;

			auto    Smtp = pSettings->GetSmtp();
			KString sTo  = HTTP.GetQueryParms()["to"];
			KString sErr;
			bool    bOK  = SendMailNow(Smtp, sTo, kFormat("{} test email", ServiceName()),
			                        kFormat("This is a test message from {}. If you can read it, outgoing mail works.", ServiceName()), sErr);
			Log(HTTP, "admin.settings.test_mail", bOK ? "ok" : "failed", sUser, sTo, bOK ? KJSON::object() : KJSON{{ "error", sErr }});

			RenderSettings(HTTP, sUser, Smtp, sSettingsFile, pSettings->LoadAlerts(),
			               bOK ? kFormat("Test email sent to {}.", sTo)
			                   : kFormat("Could not send: {}", sErr),
			               !bOK, pSettings->ForcePwOnRevert(), pSettings->GetOwnLevel(), bOK ? 200 : KHTTPError::H4xx_BADREQUEST);
		}).Parse(KRESTRoute::WWWFORM);

		// ----- audit trail -----
		Routes.AddRoute("/admin/audit").Get(
			[&pSession, &pUsers, &Audit](KRESTServer& HTTP)
		{
			KString sUser;
			if (!GateAdmin(HTTP, *pSession, *pUsers, sUser)) return;

			const auto& Q = HTTP.GetQueryParms();
			KSSOdAuditStore::Filter F;
			// a leading '!' inverts a text criterion ("!alice": everyone but alice)
			auto Neg = [](KStringView sValue, bool& bNot) -> KString
			{
				bNot = sValue.remove_prefix('!');
				return KString(sValue);
			};
			F.sText    = Neg(Q["q"],       F.bNotText);
			F.sEvent   = Q["event"];
			F.bNotEvent = !Q["event_not"].empty();
			F.sOutcome = Neg(Q["outcome"], F.bNotOutcome);
			F.sUser    = Neg(Q["user"],    F.bNotUser);
			F.sIP      = Neg(Q["ip"],      F.bNotIP);
			F.sSince   = Q["since"];
			F.sUntil   = Q["until"];
			F.iLimit   = std::min<std::size_t>(std::max<std::size_t>(Q["limit"].UInt64(), 10), 500);
			F.iOffset  = Q["offset"].UInt64();
			if (Q["limit"].empty()) F.iLimit = 100;

			RenderAudit(HTTP, sUser, F, Audit.Query(F), Audit.Count(F), Audit.Events());
		});

		// ----- users -----
		Routes.AddRoute("/admin/users").Get(
			[&pSession, &pUsers](KRESTServer& HTTP)
		{
			KString sUser;
			if (!GateAdmin(HTTP, *pSession, *pUsers, sUser)) return;
			RenderUsers(HTTP, sUser, *pUsers);
		});

		Routes.AddRoute("/admin/users/add").Post(
			[&Log, &pSession, &pUsers, &pSettings, &InviteUser](KRESTServer& HTTP)
		{
			KString sUser;
			if (!GateAdmin(HTTP, *pSession, *pUsers, sUser)) return;

			const auto& Q = HTTP.GetQueryParms();
			KStringView sName  = Q["username"];
			KStringView sEmail = Q["email"];
			bool        bAdmin = !Q["is_admin"].empty();

			// echo the submitted values back on error
			KJSON Prefill = {
				{ "username", sName         },
				{ "name",     Q["name"]     },
				{ "email",    sEmail        },
				{ "is_admin", Q["is_admin"] }
			};

			if (sName.empty())
			{
				RenderUsers(HTTP, sUser, *pUsers, "A username is required.", true, KHTTPError::H4xx_BADREQUEST, Prefill);
				return;
			}
			if (pUsers->Exists(sName))
			{
				RenderUsers(HTTP, sUser, *pUsers, kFormat("User '{}' already exists.", sName), true, KHTTPError::H4xx_BADREQUEST, Prefill);
				return;
			}
			if (pUsers->IsRetired(sName))
			{
				RenderUsers(HTTP, sUser, *pUsers, kFormat("The name '{}' belonged to a deleted account. Apps know that "
				            "account by its name, so the name cannot be given to a new one.", sName),
				            true, KHTTPError::H4xx_BADREQUEST, Prefill);
				return;
			}
			// with a relay the setup link goes to the address, and using it proves the address
			if (!pUsers->AddUser(sName, Q["name"], sEmail, bAdmin, /*bEmailVerified=*/pSettings->SmtpConfigured()))
			{
				RenderUsers(HTTP, sUser, *pUsers, "Could not create the user.", true, KHTTPError::H5xx_ERROR, Prefill);
				return;
			}
			Log(HTTP, "admin.user.add", "ok", sUser, sName, {{ "admin", bAdmin }, { "email", sEmail }});
			InviteUser(HTTP, sUser, sName);
		}).Parse(KRESTRoute::WWWFORM);

		// a new setup link for an account that was not set up yet
		Routes.AddRoute("/admin/users/invite").Post(
			[&pSession, &pUsers, &InviteUser, &Redirect](KRESTServer& HTTP)
		{
			KString sUser;
			if (!GateAdmin(HTTP, *pSession, *pUsers, sUser)) return;

			KStringView sTarget = HTTP.GetQueryParms()["username"];
			if (sTarget.empty() || !pUsers->Exists(sTarget)) { Redirect(HTTP, "/admin/users"); }

			if (!pUsers->IsInvited(sTarget))
			{
				// the password of an active account is its user's alone
				RenderUsers(HTTP, sUser, *pUsers, kFormat("{} has already set up the account.", sTarget),
				            true, KHTTPError::H4xx_BADREQUEST);
				return;
			}
			InviteUser(HTTP, sUser, sTarget);
		}).Parse(KRESTRoute::WWWFORM);

		Routes.AddRoute("/admin/users/delete").Post(
			[&Log, &pSession, &pUsers, &Server, &Redirect](KRESTServer& HTTP)
		{
			KString sUser;
			if (!GateAdmin(HTTP, *pSession, *pUsers, sUser)) return;

			const auto& Q       = HTTP.GetQueryParms();
			KStringView sTarget = Q["username"];
			// never delete yourself, and the target must exist
			if (sTarget.empty() || sTarget == sUser || !pUsers->Exists(sTarget)) { Redirect(HTTP, "/admin/users"); }

			if (Q["confirmed"].empty())
			{
				// first click: show the blunt confirmation, do NOT delete yet
				RenderUserDeleteConfirm(HTTP, sUser, sTarget, *pUsers);
				return;
			}
			if (!pUsers->DeleteUser(sTarget)) // cascades the user's assignments
			{
				Log(HTTP, "admin.user.delete", "failed", sUser, sTarget);
				RenderUsers(HTTP, sUser, *pUsers, kFormat("Could not delete the user '{}'.", sTarget), true, KHTTPError::H5xx_ERROR);
				return;
			}
			std::size_t iSessions = Server.RevokeSubject(sTarget);
			Log(HTTP, "admin.user.delete", "ok", sUser, sTarget, {{ "sessions", iSessions }});
			Redirect(HTTP, "/admin/users");
		}).Parse(KRESTRoute::WWWFORM);

		// promote/demote a user's administrator status after the fact (the add form
		// only sets it at creation time)
		Routes.AddRoute("/admin/users/admin").Post(
			[&Log, &pSession, &pUsers, &Redirect](KRESTServer& HTTP)
		{
			KString sUser;
			if (!GateAdmin(HTTP, *pSession, *pUsers, sUser)) return;

			const auto& Q          = HTTP.GetQueryParms();
			KStringView sTarget    = Q["username"];
			bool        bMakeAdmin = !Q["admin"].empty(); // "1" promotes; absent demotes

			if (sTarget.empty() || !pUsers->Exists(sTarget)) { Redirect(HTTP, "/admin/users"); }

			// guards (only relevant when removing rights): never lock yourself out,
			// and never remove the last administrator
			KStringView sError;
			if (!bMakeAdmin)
			{
				if (sTarget == sUser)
				{
					sError = "You cannot remove your own administrator rights.";
				}
				else if (pUsers->IsAdmin(sTarget) && pUsers->CountAdmins() <= 1)
				{
					sError = "Cannot remove the last administrator.";
				}
			}

			if (!sError.empty())
			{
				RenderUsers(HTTP, sUser, *pUsers, sError, true, KHTTPError::H4xx_BADREQUEST);
				return;
			}

			pUsers->SetAdmin(sTarget, bMakeAdmin);
			Log(HTTP, "admin.user.admin", bMakeAdmin ? "granted" : "revoked", sUser, sTarget);
			Redirect(HTTP, "/admin/users");
		}).Parse(KRESTRoute::WWWFORM);

		// admin: change a user's email address (the add form only sets it at creation
		// time). Resets the verified flag + email-2FA for the new address.
		// show the edit form for a user (name + email; the username is the key)
		Routes.AddRoute("/admin/users/edit").Get(
			[&pSession, &pUsers, &NoMailReason, &Redirect](KRESTServer& HTTP)
		{
			KString sUser;
			if (!GateAdmin(HTTP, *pSession, *pUsers, sUser)) return;

			KStringView sTarget = HTTP.GetQueryParms()["username"];
			if (sTarget.empty() || !pUsers->Exists(sTarget))
			{
				Redirect(HTTP, "/admin/users");
			}

			KJSON Claims;
			pUsers->GetClaims(sTarget, Claims);

			SignInHelp Help;
			Help.bInvited  = pUsers->IsInvited(sTarget);
			Help.bByMail   = NoMailReason(sTarget).empty();
			Help.bTotp     = pUsers->HasTotp(sTarget);
			Help.bEmailOtp = pUsers->HasEmailOtp(sTarget);
			Help.bPasskey  = pUsers->IsPasskeyRequired(sTarget);
			Help.bPasskeys = !pUsers->ListPasskeys(sTarget).empty();

			RenderUserEdit(HTTP, sUser, sTarget,
			               kjson::GetStringRef(Claims, "name"), kjson::GetStringRef(Claims, "email"), Help,
			               pUsers->GetScheduledEmail(sTarget));
		});

		// the administrator takes back a scheduled address change
		Routes.AddRoute("/admin/users/email/withdraw").Post(
			[&Log, &pSession, &pUsers, &Redirect](KRESTServer& HTTP)
		{
			KString sUser;
			if (!GateAdmin(HTTP, *pSession, *pUsers, sUser)) return;

			KStringView sTarget = HTTP.GetQueryParms()["username"];
			if (sTarget.empty() || !pUsers->Exists(sTarget)) { Redirect(HTTP, "/admin/users"); }

			auto Scheduled = pUsers->GetScheduledEmail(sTarget);
			if (pUsers->CancelScheduledEmail(sTarget))
			{
				Log(HTTP, "admin.user.email", "withdrawn", sUser, sTarget, {{ "to", Scheduled.sEmail }});
			}
			RenderUsers(HTTP, sUser, *pUsers, kFormat("The address of {} stays as it is.", sTarget), false);
		}).Parse(KRESTRoute::WWWFORM);

		// a password reset link for a user who cannot sign in: by mail to the
		// user's proven address, else shown to the administrator this once
		Routes.AddRoute("/admin/users/reset").Post(
			[&Log, &pSession, &pUsers, &pSettings, &sIssuer, &NoMailReason, &Redirect](KRESTServer& HTTP)
		{
			KString sUser;
			if (!GateAdmin(HTTP, *pSession, *pUsers, sUser)) return;

			KStringView sTarget = HTTP.GetQueryParms()["username"];
			if (sTarget.empty() || !pUsers->Exists(sTarget)) { Redirect(HTTP, "/admin/users"); }

			if (pUsers->IsInvited(sTarget))
			{
				RenderUsers(HTTP, sUser, *pUsers, kFormat("{} has no password yet - use \"Invite again\" instead.", sTarget),
				            true, KHTTPError::H4xx_BADREQUEST);
				return;
			}

			KStringView sReason = NoMailReason(sTarget);

			if (sReason.empty())
			{
				KString sEmail = pUsers->GetEmail(sTarget);
				KString sToken = pUsers->CreateEmailToken(sTarget, "recovery");
				KString sErr;
				if (sToken.empty() || !SendMail(pSettings->GetSmtp(), sEmail, kFormat("Reset your {} password", ServiceName()),
				        kFormat("Hello {},\r\n\r\nan administrator asked {} to send you a link to choose a new "
				                "password:\r\n{}/reset?token={}\r\n\r\nThe link is valid for one hour. If you did "
				                "not ask for it, you can ignore this email, and your password stays as it is.",
				                sTarget, ServiceName(), sIssuer, sToken), sErr))
				{
					Log(HTTP, "admin.user.reset_link", "failed", sUser, sTarget, {{ "error", sErr }});
					RenderUsers(HTTP, sUser, *pUsers, kFormat("Could not send the reset link to {}: {}", sEmail, sErr),
					            true, KHTTPError::H5xx_ERROR);
					return;
				}
				Log(HTTP, "admin.user.reset_link", "sent", sUser, sTarget, {{ "email", sEmail }});
				RenderUsers(HTTP, sUser, *pUsers, kFormat("A password reset link for {} is on its way to {}.", sTarget, sEmail), false);
				return;
			}

			// the administrator is trusted here, and the other administrators hear of it
			KString sToken = pUsers->CreateEmailToken(sTarget, "recovery", {}, chrono::hours(24));
			if (sToken.empty())
			{
				RenderUsers(HTTP, sUser, *pUsers, "Could not create a reset link.", true, KHTTPError::H5xx_ERROR);
				return;
			}
			Log(HTTP, "admin.user.reset_link", "shown", sUser, sTarget, {{ "reason", sReason }});
			RenderOneTimeLink(HTTP, sUser, kFormat("Password reset link for {}", sTarget),
			    kFormat("kssod cannot mail {}, because {}. Give them this link in a way only they can read. "
			            "With it they choose a new password, which also ends every session of the account. "
			            "Two-step verification stays on.", sTarget, sReason),
			    kFormat("{}/reset?token={}", sIssuer, sToken),
			    "This page shows the link only this once, and the link is valid for 24 hours. "
			    "The other administrators get a mail about it.");
		}).Parse(KRESTRoute::WWWFORM);

		// two-step verification for a user who lost the device: a mailed link that
		// the user confirms with the password, else the administrator removes it
		Routes.AddRoute("/admin/users/2fa").Post(
			[&Log, &pSession, &pUsers, &NoMailReason, &MailTotpReset, &Redirect](KRESTServer& HTTP)
		{
			KString sUser;
			if (!GateAdmin(HTTP, *pSession, *pUsers, sUser)) return;

			KStringView sTarget = HTTP.GetQueryParms()["username"];
			if (sTarget.empty() || !pUsers->Exists(sTarget)) { Redirect(HTTP, "/admin/users"); }

			const bool bTotp     = pUsers->HasTotp(sTarget);
			const bool bEmailOtp = pUsers->HasEmailOtp(sTarget);
			KStringView sReason  = NoMailReason(sTarget);

			if (sReason.empty())
			{
				if (!bTotp)
				{
					RenderUsers(HTTP, sUser, *pUsers, kFormat("{} has no authenticator app. Email codes reach their "
					            "mailbox, there is nothing to remove.", sTarget), false);
					return;
				}
				KString sErr;
				if (!MailTotpReset(sTarget, sErr))
				{
					Log(HTTP, "admin.user.2fa", "failed", sUser, sTarget, {{ "error", sErr }});
					RenderUsers(HTTP, sUser, *pUsers, kFormat("Could not send the link: {}", sErr), true, KHTTPError::H5xx_ERROR);
					return;
				}
				Log(HTTP, "admin.user.2fa", "sent", sUser, sTarget);
				RenderUsers(HTTP, sUser, *pUsers, kFormat("A link to remove the authenticator app of {} is on its way "
				            "to {}.", sTarget, pUsers->GetEmail(sTarget)), false);
				return;
			}

			if (!bTotp && !bEmailOtp)
			{
				RenderUsers(HTTP, sUser, *pUsers, kFormat("{} has no two-step verification.", sTarget), false);
				return;
			}

			// the administrator is trusted here, and the other administrators hear of it.
			// ClearTotp() drops the backup codes as well.
			pUsers->ClearTotp(sTarget);
			pUsers->SetEmailOtp(sTarget, false);
			Log(HTTP, "admin.user.2fa", "removed", sUser, sTarget, {{ "totp", bTotp }, { "email_otp", bEmailOtp }, { "reason", sReason }});
			RenderUsers(HTTP, sUser, *pUsers, kFormat("Two-step verification of {} is off. The password alone signs "
			            "in until they set it up again.", sTarget), false);
		}).Parse(KRESTRoute::WWWFORM);

		// the requirement of a passkey for a user who lost the passkeys: a mailed link
		// that the user confirms with the password, else the administrator turns it off
		Routes.AddRoute("/admin/users/passkey").Post(
			[&Log, &pSession, &pUsers, &NoMailReason, &MailPasskeyReset, &Redirect](KRESTServer& HTTP)
		{
			KString sUser;

			if (!GateAdmin(HTTP, *pSession, *pUsers, sUser))
			{
				return;
			}

			KStringView sTarget = HTTP.GetQueryParms()["username"];

			if (sTarget.empty() || !pUsers->Exists(sTarget))
			{
				Redirect(HTTP, "/admin/users");
			}

			if (!pUsers->IsPasskeyRequired(sTarget))
			{
				RenderUsers(HTTP, sUser, *pUsers, kFormat("{} does not require a passkey to sign in.", sTarget), false);
				return;
			}

			KStringView sReason = NoMailReason(sTarget);

			if (sReason.empty())
			{
				KString sErr;

				if (!MailPasskeyReset(sTarget, sErr))
				{
					Log(HTTP, "admin.user.passkey", "failed", sUser, sTarget, {{ "error", sErr }});
					RenderUsers(HTTP, sUser, *pUsers, kFormat("Could not send the link: {}", sErr), true, KHTTPError::H5xx_ERROR);
					return;
				}

				Log(HTTP, "admin.user.passkey", "sent", sUser, sTarget);
				RenderUsers(HTTP, sUser, *pUsers, kFormat("A link that lets {} sign in without a passkey again is on its "
				            "way to {}.", sTarget, pUsers->GetEmail(sTarget)), false);
				return;
			}

			// the administrator is trusted here, and the other administrators hear of it
			pUsers->SetPasskeyRequired(sTarget, false);
			Log(HTTP, "admin.user.passkey", "removed", sUser, sTarget, {{ "reason", sReason }});
			RenderUsers(HTTP, sUser, *pUsers, kFormat("{} does not require a passkey anymore. The password signs in, "
			            "with the other second factors of the account.", sTarget), false);
		}).Parse(KRESTRoute::WWWFORM);

		// a new passkey for a user who lost the passkey: a link that the user confirms
		// with the password. It goes by mail, else the administrator passes it on.
		Routes.AddRoute("/admin/users/passkey/new").Post(
			[&Log, &pSession, &pUsers, &sIssuer, &NoMailReason, &MailPasskeySetup, &Redirect](KRESTServer& HTTP)
		{
			KString sUser;

			if (!GateAdmin(HTTP, *pSession, *pUsers, sUser))
			{
				return;
			}

			KStringView sTarget = HTTP.GetQueryParms()["username"];

			if (sTarget.empty() || !pUsers->Exists(sTarget))
			{
				Redirect(HTTP, "/admin/users");
			}

			KStringView sReason = NoMailReason(sTarget);

			if (sReason.empty())
			{
				KString sErr;

				if (!MailPasskeySetup(sTarget, sErr))
				{
					Log(HTTP, "admin.user.passkey", "failed", sUser, sTarget, {{ "error", sErr }});
					RenderUsers(HTTP, sUser, *pUsers, kFormat("Could not send the link: {}", sErr), true, KHTTPError::H5xx_ERROR);
					return;
				}

				Log(HTTP, "admin.user.passkey", "new_sent", sUser, sTarget);
				RenderUsers(HTTP, sUser, *pUsers, kFormat("A link that lets {} create a new passkey is on its way to {}.",
				            sTarget, pUsers->GetEmail(sTarget)), false);
				return;
			}

			// the administrator is trusted here, and the other administrators hear of it
			KString sToken = pUsers->CreateEmailToken(sTarget, "passkey-admin", {}, chrono::hours(24));

			if (sToken.empty())
			{
				RenderUsers(HTTP, sUser, *pUsers, "Could not create a link for a new passkey.", true, KHTTPError::H5xx_ERROR);
				return;
			}

			Log(HTTP, "admin.user.passkey", "new_shown", sUser, sTarget, {{ "reason", sReason }});
			RenderOneTimeLink(HTTP, sUser, kFormat("Link for a new passkey of {}", sTarget),
			    kFormat("kssod cannot mail {}, because {}. Give them this link in a way only they can read. "
			            "With it and their password they create a new passkey. The passkeys of the account stay.",
			            sTarget, sReason),
			    kFormat("{}/passkey-setup?token={}", sIssuer, sToken),
			    "This page shows the link only this once, and the link is valid for 24 hours. "
			    "The other administrators get a mail about it.");
		}).Parse(KRESTRoute::WWWFORM);

		// save name / email edits. An address change depends on the account: for an
		// invited one it replaces the setup link, for one that kssod reaches at a
		// confirmed address it waits for EmailChangeHold and the old address can
		// cancel it, otherwise it takes effect at once and stays unconfirmed.
		Routes.AddRoute("/admin/users/edit").Post(
			[&Log, &pSession, &pUsers, &pSettings, &sIssuer, &InviteUser, &NoMailReason, EmailChangeHold, &Redirect](KRESTServer& HTTP)
		{
			KString sUser;
			if (!GateAdmin(HTTP, *pSession, *pUsers, sUser)) return;

			const auto& Q       = HTTP.GetQueryParms();
			KStringView sTarget = Q["username"];
			KStringView sName   = Q["name"];
			KStringView sEmail  = Q["email"];

			if (sTarget.empty() || !pUsers->Exists(sTarget)) { Redirect(HTTP, "/admin/users"); }

			pUsers->SetName(sTarget, sName);
			Log(HTTP, "admin.user.edit", "ok", sUser, sTarget, {{ "name", sName }});

			KString sOld = pUsers->GetEmail(sTarget);
			if (sEmail != sOld && !pUsers->IsInvited(sTarget) && NoMailReason(sTarget).empty())
			{
				// the address is how kssod reaches the user, so the change waits
				auto Scheduled = pUsers->GetScheduledEmail(sTarget);
				if (Scheduled.bSet && Scheduled.sEmail == sEmail)
				{
					// already scheduled, the waiting period does not start again
					Redirect(HTTP, "/admin/users");
				}

				KUnixTime tWhen  = KUnixTime::now() + EmailChangeHold;
				KString   sToken = pUsers->CreateEmailToken(sTarget, "email-cancel", {}, EmailChangeHold);
				KString   sWhen  = kFormTimestamp(KUTCTime(tWhen), "{:%Y-%m-%d %H:%M} UTC");
				KString   sErr;

				if (sToken.empty() || !pUsers->ScheduleEmail(sTarget, sEmail, sUser, tWhen)
				    || !SendMail(pSettings->GetSmtp(), sOld, kFormat("Your {} email address is about to change", ServiceName()),
				                 kFormat("Hello {},\r\n\r\nan administrator {} of your account {} on {}. From then "
				                         "on, password recovery mails go to the new address.\r\n\r\nIf you did not "
				                         "ask for this, cancel it here before then, and talk to your administrators:"
				                         "\r\n{}/email/cancel?token={}",
				                         sTarget,
				                         sEmail.empty() ? KString("removes the email address")
				                                        : kFormat("changes the email address to {}", sEmail),
				                         sTarget, sWhen, sIssuer, sToken), sErr))
				{
					pUsers->CancelScheduledEmail(sTarget);
					Log(HTTP, "admin.user.email", "failed", sUser, sTarget, {{ "from", sOld }, { "to", sEmail }, { "error", sErr }});
					RenderUsers(HTTP, sUser, *pUsers, kFormat("Could not schedule the address change of {}: {}", sTarget, sErr),
					            true, KHTTPError::H5xx_ERROR);
					return;
				}

				Log(HTTP, "admin.user.email", "scheduled", sUser, sTarget, {{ "from", sOld }, { "to", sEmail }, { "effective", sWhen }});
				RenderUsers(HTTP, sUser, *pUsers, sEmail.empty()
				    ? kFormat("The address of {} is removed on {}, unless {} cancels it before.", sTarget, sWhen, sOld)
				    : kFormat("The address of {} changes to {} on {}, unless {} cancels it before.", sTarget, sEmail, sWhen, sOld),
				    false);
				return;
			}

			if (sEmail != sOld)
			{
				pUsers->SetEmail(sTarget, sEmail);
				Log(HTTP, "admin.user.email", "ok", sUser, sTarget, {{ "from", sOld }, { "to", sEmail }});

				if (pUsers->IsInvited(sTarget))
				{
					// the open setup link may have gone to the old address
					pUsers->DropEmailTokens(sTarget, "setup");

					if (pSettings->SmtpConfigured() && !sEmail.empty())
					{
						// the new link goes to the new address, and using it proves the address
						pUsers->SetEmailVerified(sTarget, true);
						InviteUser(HTTP, sUser, sTarget);
						return;
					}
					RenderUsers(HTTP, sUser, *pUsers, kFormat("The setup link of {} is no longer valid - use "
					            "\"Invite again\" for a new one.", sTarget), false);
					return;
				}

				if (pSettings->SmtpConfigured() && !sOld.empty())
				{
					KString sErr;
					SendMail(pSettings->GetSmtp(), sOld, kFormat("Your {} email was changed", ServiceName()),
					         kFormat("Hello {},\r\n\r\nan administrator changed your account's email address to {}. "
					                 "If you did not expect this, contact your administrator.", sTarget, sEmail), sErr);
				}
			}
			Redirect(HTTP, "/admin/users");
		}).Parse(KRESTRoute::WWWFORM);

		// ----- clients -----
		Routes.AddRoute("/admin/clients").Get(
			[&pSession, &pUsers, &pClients](KRESTServer& HTTP)
		{
			KString sUser;
			if (!GateAdmin(HTTP, *pSession, *pUsers, sUser)) return;
			RenderClients(HTTP, sUser, *pClients);
		});

		Routes.AddRoute("/admin/clients/add").Post(
			[&Log, &pSession, &pUsers, &pClients, &Redirect](KRESTServer& HTTP)
		{
			KString sUser;
			if (!GateAdmin(HTTP, *pSession, *pUsers, sUser)) return;

			const auto& Q = HTTP.GetQueryParms();
			KStringView sClientID = Q["client_id"];
			KStringView sSecret   = Q["secret"];
			bool        bPublic   = Q["confidential"].empty(); // checked = confidential, so unchecked = public
			bool        bRequire  = !Q["require_assignment"].empty();
			// re-auth policy: a bare number stays minutes (back-compat with the old
			// minutes-only field); a unit suffix (30m / 1h / 2h30m) parses as a full
			// duration. The store persists it as seconds at the SQLite boundary.
			KString sMaxAge = Q["max_auth_age"];
			sMaxAge.Trim();
			sMaxAge.MakeLowerASCII(); // forgiving: 30M / 1H parse the same as 30m / 1h
			if (KASCII::kIsDigit(sMaxAge.back()))
			{
				// default is minutes
				sMaxAge += 'm';
			}
			KDuration MaxAuthAge = sMaxAge.empty() ? KDuration::zero() : kParseDuration(sMaxAge);
			if (MaxAuthAge.seconds().count() < 0) MaxAuthAge = KDuration::zero();
			KDuration AccessTTL;
			bool bAccessTTL = ParseClientAccessTTL(Q["access_ttl"], AccessTTL);

			KOpenIDServer::ClientStore::Client Client;
			Client.sClientID              = sClientID;
			Client.bPublic                = bPublic;
			Client.bForceLogin            = !Q["force_login"].empty();
			Client.MaxAuthAge             = MaxAuthAge;
			Client.AccessTTL              = AccessTTL;
			// the URI/scope fields are free text (one per line or space separated);
			// KSimpleSpacedWords breaks them at any whitespace, skipping empties
			KSimpleSpacedWords Redirects  (Q["redirect_uris"]);
			KSimpleSpacedWords PostLogouts(Q["postlogout_uris"]);
			KSimpleSpacedWords Scopes     (Q["scopes"]);
			Client.RedirectURIs          .assign(Redirects  ->begin(), Redirects  ->end());
			Client.PostLogoutRedirectURIs.assign(PostLogouts->begin(), PostLogouts->end());
			Client.Scopes                .assign(Scopes     ->begin(), Scopes     ->end());
			if (Client.Scopes.empty()) Client.Scopes = { "openid" };

			// echo the submitted values back on error so nothing is retyped
			KJSON Prefill = {
				{ "client_id",          sClientID               },
				{ "secret",             sSecret                 },
				{ "redirect_uris",      Q["redirect_uris"]      },
				{ "postlogout_uris",    Q["postlogout_uris"]    },
				{ "scopes",             Q["scopes"]             },
				{ "supported_roles",    Q["supported_roles"]    },
				{ "confidential",       Q["confidential"]       },
				{ "require_assignment", Q["require_assignment"] },
				{ "force_login",        Q["force_login"]        },
				{ "max_auth_age",       Q["max_auth_age"]       },
				{ "access_ttl",         Q["access_ttl"]         },
				{ "auth_level",         Q["auth_level"]         }
			};

			KStringView sError;
			if      (sClientID.empty())              sError = "Client ID is required.";
			else if (pClients->Exists(sClientID))    sError = "A client with that ID already exists.";
			else if (Client.RedirectURIs.empty())    sError = "At least one redirect URI is required.";
			else if (!bAccessTTL)                    sError = "The access token lifetime has to be a duration of at most 24h, like 5m or 1h.";
			else if (!bPublic && sSecret.empty())    sError = "A confidential client needs a secret (or mark it public).";

			if (!sError.empty())
			{
				RenderClients(HTTP, sUser, *pClients, sError, true, KHTTPError::H4xx_BADREQUEST, Prefill);
				return;
			}
			if (!bPublic)
			{
				Client.sClientSecretHash = KPasswordHash().GenerateHash(sSecret);
			}
			auto SignInLevel = KSSOdSignIn::FromName(Q["auth_level"]);

			if (!pClients->AddClient(Client, bRequire, SignInLevel))
			{
				RenderClients(HTTP, sUser, *pClients, "Could not register the client.", true, KHTTPError::H5xx_ERROR, Prefill);
				return;
			}
			Log(HTTP, "admin.client.add", "ok", sUser, sClientID,
			    {{ "public", bPublic }, { "require_assignment", bRequire }, { "auth_level", KSSOdSignIn::GetName(SignInLevel) }});
			// seed the client's declared role catalog (Azure appRoles style)
			KSimpleSpacedWords SupportedRoles(Q["supported_roles"]);
			for (KStringView sRole : *SupportedRoles)
			{
				pUsers->AddRole(sClientID, sRole);
			}
			Redirect(HTTP, "/admin/clients");
		}).Parse(KRESTRoute::WWWFORM);

		// show the edit form for an existing app, prefilled with its current settings
		Routes.AddRoute("/admin/clients/edit").Get(
			[&pSession, &pUsers, &pClients, &Redirect](KRESTServer& HTTP)
		{
			KString sUser;
			if (!GateAdmin(HTTP, *pSession, *pUsers, sUser)) return;

			KStringView sClientID = HTTP.GetQueryParms()["client_id"];
			KSSOdClientStore::ClientInfo Info;
			if (sClientID.empty() || !pClients->LookupInfo(sClientID, Info)) { Redirect(HTTP, "/admin/clients"); }

			// repopulate the textareas one URI per line, scopes space separated
			KString sRedirects;  sRedirects .Join(Info.Client.RedirectURIs,           "\n");
			KString sPostLogout; sPostLogout.Join(Info.Client.PostLogoutRedirectURIs, "\n");
			KString sScopes;     sScopes    .Join(Info.Client.Scopes,                 " " );
			KJSON Values = {
				{ "confidential",       Info.Client.bPublic ? "" : "1"     },
				{ "redirect_uris",      sRedirects                         },
				{ "postlogout_uris",    sPostLogout                        },
				{ "scopes",             sScopes                            },
				{ "require_assignment", Info.bRequireAssignment ? "1" : "" },
				{ "force_login",        Info.Client.bForceLogin ? "1" : "" },
				{ "max_auth_age",       Info.Client.MaxAuthAge.IsZero() ? KString{}
				                        // reciprocal of kParseDuration: Condensed = "1h", "30m", "8h30m"
				                        : Info.Client.MaxAuthAge.ToString(KDuration::Format::Condensed, KDuration::BaseInterval::Seconds) },
				{ "access_ttl",         Info.Client.AccessTTL.IsZero() ? KString{}
				                        : Info.Client.AccessTTL.ToString(KDuration::Format::Condensed, KDuration::BaseInterval::Seconds) },
				{ "auth_level",         KSSOdSignIn::GetName(Info.SignInLevel) },
			};
			RenderClientEdit(HTTP, sUser, sClientID, Values);
		});

		// save edits to an existing app
		Routes.AddRoute("/admin/clients/edit").Post(
			[&Log, &pSession, &pUsers, &pClients, &Redirect](KRESTServer& HTTP)
		{
			KString sUser;
			if (!GateAdmin(HTTP, *pSession, *pUsers, sUser)) return;

			const auto& Q        = HTTP.GetQueryParms();
			KString     sClientID = Q["client_id"];

			KSSOdClientStore::ClientInfo Existing;
			if (sClientID.empty() || !pClients->LookupInfo(sClientID, Existing)) { Redirect(HTTP, "/admin/clients"); }

			KStringView sSecret  = Q["secret"];
			bool        bPublic  = Q["confidential"].empty(); // checked = confidential
			bool        bRequire = !Q["require_assignment"].empty();
			// bare number = minutes (back-compat); a unit suffix (30m / 1h / 2h30m)
			// parses as a duration; stored as seconds at the SQLite boundary.
			KString sMaxAge = Q["max_auth_age"];
			sMaxAge.Trim();
			sMaxAge.MakeLowerASCII(); // forgiving: 30M / 1H parse the same as 30m / 1h
			if (KASCII::kIsDigit(sMaxAge.back()))
			{
				// default is minutes
				sMaxAge += 'm';
			}
			KDuration MaxAuthAge = sMaxAge.empty() ? KDuration::zero() : kParseDuration(sMaxAge);
			if (MaxAuthAge.seconds().count() < 0) MaxAuthAge = KDuration::zero();
			KDuration AccessTTL;
			bool bAccessTTL = ParseClientAccessTTL(Q["access_ttl"], AccessTTL);

			KOpenIDServer::ClientStore::Client Client;
			Client.sClientID              = sClientID;
			Client.bPublic                = bPublic;
			Client.bForceLogin            = !Q["force_login"].empty();
			Client.MaxAuthAge             = MaxAuthAge;
			Client.AccessTTL              = AccessTTL;
			KSimpleSpacedWords Redirects  (Q["redirect_uris"]);
			KSimpleSpacedWords PostLogouts(Q["postlogout_uris"]);
			KSimpleSpacedWords Scopes     (Q["scopes"]);
			Client.RedirectURIs          .assign(Redirects  ->begin(), Redirects  ->end());
			Client.PostLogoutRedirectURIs.assign(PostLogouts->begin(), PostLogouts->end());
			Client.Scopes                .assign(Scopes     ->begin(), Scopes     ->end());
			if (Client.Scopes.empty()) Client.Scopes = { "openid" };

			// the values to re-show on a validation error
			KJSON Values = {
				{ "confidential",       Q["confidential"]       },
				{ "redirect_uris",      Q["redirect_uris"]      },
				{ "postlogout_uris",    Q["postlogout_uris"]    },
				{ "scopes",             Q["scopes"]             },
				{ "require_assignment", Q["require_assignment"] },
				{ "force_login",        Q["force_login"]        },
				{ "max_auth_age",       Q["max_auth_age"]       },
				{ "access_ttl",         Q["access_ttl"]         },
				{ "auth_level",         Q["auth_level"]         },
			};

			// a confidential client must end up with a secret: either a new one was
			// typed, or it already had one
			bool bHadSecret = !Existing.Client.sClientSecretHash.empty();

			KStringView sError;
			if (Client.RedirectURIs.empty())                       sError = "At least one redirect URI is required.";
			else if (!bPublic && sSecret.empty() && !bHadSecret)   sError = "A confidential client needs a secret (or mark it public).";
			else if (!bAccessTTL)                                  sError = "The access token lifetime has to be a duration of at most 24h, like 5m or 1h.";

			if (!sError.empty())
			{
				RenderClientEdit(HTTP, sUser, sClientID, Values, sError, true, KHTTPError::H4xx_BADREQUEST);
				return;
			}

			// secret handling: public clears it; a typed secret rotates it; otherwise keep
			bool bUpdateSecret = false;
			if (bPublic)               { bUpdateSecret = true; Client.sClientSecretHash.clear(); }
			else if (!sSecret.empty()) { bUpdateSecret = true; Client.sClientSecretHash = KPasswordHash().GenerateHash(sSecret); }

			auto SignInLevel = KSSOdSignIn::FromName(Q["auth_level"]);

			if (!pClients->UpdateClient(Client, bRequire, bUpdateSecret, SignInLevel))
			{
				RenderClientEdit(HTTP, sUser, sClientID, Values, "Could not save the changes.", true, KHTTPError::H5xx_ERROR);
				return;
			}
			Log(HTTP, "admin.client.edit", "ok", sUser, sClientID,
			    {{ "public", bPublic }, { "require_assignment", bRequire }, { "secret_updated", bUpdateSecret },
			     { "auth_level", KSSOdSignIn::GetName(SignInLevel) }});
			Redirect(HTTP, "/admin/clients");
		}).Parse(KRESTRoute::WWWFORM);

		Routes.AddRoute("/admin/clients/delete").Post(
			[&Log, &pSession, &pUsers, &pClients, &Redirect](KRESTServer& HTTP)
		{
			KString sUser;
			if (!GateAdmin(HTTP, *pSession, *pUsers, sUser)) return;

			const auto& Q       = HTTP.GetQueryParms();
			KStringView sTarget = Q["client_id"];
			if (sTarget.empty() || !pClients->Exists(sTarget)) { Redirect(HTTP, "/admin/clients"); }

			if (Q["confirmed"].empty())
			{
				// first click: show the blunt confirmation, do NOT delete yet
				RenderClientDeleteConfirm(HTTP, sUser, sTarget, *pUsers);
				return;
			}
			pClients->DeleteClient(sTarget); // cascades roles + assignments
			Log(HTTP, "admin.client.delete", "ok", sUser, sTarget);
			Redirect(HTTP, "/admin/clients");
		}).Parse(KRESTRoute::WWWFORM);

		// ----- per-client access / role assignment -----
		Routes.AddRoute("/admin/clients/access").Get(
			[&pSession, &pUsers](KRESTServer& HTTP)
		{
			KString sUser;
			if (!GateAdmin(HTTP, *pSession, *pUsers, sUser)) return;
			KStringView sClientID = HTTP.GetQueryParms()["client_id"];
			RenderClientAccess(HTTP, sUser, sClientID, *pUsers);
		});

		// (per-client "assign" was removed: assignment is done in the per-user
		//  grid at /admin/users/access — see GET /admin/users/access/save)

		// ----- role catalog (per client) -----
		Routes.AddRoute("/admin/clients/roles/add").Post(
			[&Log, &pSession, &pUsers, &Redirect](KRESTServer& HTTP)
		{
			KString sUser;
			if (!GateAdmin(HTTP, *pSession, *pUsers, sUser)) return;

			const auto& Q = HTTP.GetQueryParms();
			KStringView sClientID = Q["client_id"];
			KStringView sRole     = Q["role"];

			if (sClientID.empty()) { Redirect(HTTP, "/admin/clients"); }

			KStringView sError;
			if      (sRole.empty())            sError = "Role name is required.";
			else if (sRole.contains(' '))      sError = "Role names must not contain spaces.";

			if (!sError.empty())
			{
				KJSON Prefill = { { "role", sRole } };
				RenderClientAccess(HTTP, sUser, sClientID, *pUsers, sError, true, KHTTPError::H4xx_BADREQUEST, Prefill);
				return;
			}
			pUsers->AddRole(sClientID, sRole);
			Log(HTTP, "admin.role.add", "ok", sUser, sClientID, {{ "role", sRole }});
			Redirect(HTTP, kFormat("/admin/clients/access?client_id={}", KEncode::URL(sClientID)));
		}).Parse(KRESTRoute::WWWFORM);

		Routes.AddRoute("/admin/clients/roles/delete").Post(
			[&Log, &pSession, &pUsers, &Redirect](KRESTServer& HTTP)
		{
			KString sUser;
			if (!GateAdmin(HTTP, *pSession, *pUsers, sUser)) return;

			const auto& Q = HTTP.GetQueryParms();
			KStringView sClientID = Q["client_id"];
			KStringView sRole     = Q["role"];
			if (!sClientID.empty() && !sRole.empty())
			{
				pUsers->DeleteRole(sClientID, sRole);
				Log(HTTP, "admin.role.delete", "ok", sUser, sClientID, {{ "role", sRole }});
			}
			Redirect(HTTP, kFormat("/admin/clients/access?client_id={}", KEncode::URL(sClientID)));
		}).Parse(KRESTRoute::WWWFORM);

		Routes.AddRoute("/admin/clients/roles/default").Post(
			[&Log, &pSession, &pUsers, &Redirect](KRESTServer& HTTP)
		{
			KString sUser;
			if (!GateAdmin(HTTP, *pSession, *pUsers, sUser)) return;

			const auto& Q = HTTP.GetQueryParms();
			KStringView sClientID = Q["client_id"];
			if (!sClientID.empty())
			{
				pUsers->SetDefaultRole(sClientID, Q["role"]); // empty role clears it
				Log(HTTP, "admin.role.default", "ok", sUser, sClientID, {{ "role", Q["role"] }});
			}
			Redirect(HTTP, kFormat("/admin/clients/access?client_id={}", KEncode::URL(sClientID)));
		}).Parse(KRESTRoute::WWWFORM);

		// ----- global access overview + per-user grid -----
		Routes.AddRoute("/admin/access").Get(
			[&pSession, &pUsers, &pClients](KRESTServer& HTTP)
		{
			KString sUser;
			if (!GateAdmin(HTTP, *pSession, *pUsers, sUser)) return;
			RenderAccessOverview(HTTP, sUser, *pUsers, *pClients);
		});

		Routes.AddRoute("/admin/users/access").Get(
			[&pSession, &pUsers, &pClients, &Redirect](KRESTServer& HTTP)
		{
			KString sUser;
			if (!GateAdmin(HTTP, *pSession, *pUsers, sUser)) return;
			KStringView sTarget = HTTP.GetQueryParms()["user"];
			if (sTarget.empty() || !pUsers->Exists(sTarget)) { Redirect(HTTP, "/admin/access"); }
			RenderUserAccess(HTTP, sUser, sTarget, *pUsers, *pClients);
		});

		Routes.AddRoute("/admin/users/access/save").Post(
			[&Log, &pSession, &pUsers, &pClients, &Redirect](KRESTServer& HTTP)
		{
			KString sUser;
			if (!GateAdmin(HTTP, *pSession, *pUsers, sUser)) return;

			const auto& Q = HTTP.GetQueryParms();
			KString sTarget = Q["user"];
			if (sTarget.empty() || !pUsers->Exists(sTarget)) { Redirect(HTTP, "/admin/access"); }

			// the grid enumerates clients (and each client's roles) in the same
			// deterministic order as the render, so positional field names align
			auto ClientList = pClients->List();
			for (std::size_t i = 0; i < ClientList.size(); ++i)
			{
				const KString& sClientID = ClientList[i].Client.sClientID;
				bool bAccess = !Q[kFormat("access_{}", i)].empty();
				// always read the role checkboxes: when access is unchecked the row
				// is suspended (access=0) but its roles are preserved, not deleted
				std::vector<KString> Selected;
				auto Defined = pUsers->ListRoles(sClientID);
				for (std::size_t j = 0; j < Defined.size(); ++j)
				{
					if (!Q[kFormat("role_{}_{}", i, j)].empty()) Selected.push_back(Defined[j]);
				}
				pUsers->Upsert(sTarget, sClientID, bAccess, Selected);
				KString sRoles;
				for (const auto& sRole : Selected) { if (!sRoles.empty()) sRoles += ' '; sRoles += sRole; }
				Log(HTTP, "admin.access.save", "ok", sUser, sTarget, {{ "client", sClientID }, { "access", bAccess }, { "roles", sRoles }});
			}
			Redirect(HTTP, "/admin/access"); // back to the overview after saving
		}).Parse(KRESTRoute::WWWFORM);

		// --- run -------------------------------------------------------------
		Settings.Type                 = KREST::HTTP;
		Settings.bBlocking            = true;

		KOut.FormatLine(":: kssod listening on {}://localhost:{}  (issuer: {}, db: {})",
		                bTLS ? "https" : "http", Settings.iPort, sIssuer, sDB);
		if (!bTLS)
		{
			KOut.FormatLine(":: plain HTTP (--notls): cookies are non-Secure — do not use in production");
		}
		KOut.Flush(); // the server blocks below; flush the banner now (stdout is
		              // fully buffered when redirected to a file/pipe)

		KREST Rest;
		if (!Rest.Execute(Settings, Routes))
		{
			KErr.FormatLine("kssod: server error: {}", Rest.Error());
			return 1;
		}

		return 0;
	}
	catch (const KException& ex)
	{
		KErr.FormatLine("kssod: {}", ex.what());
		return 1;
	}

} // main
