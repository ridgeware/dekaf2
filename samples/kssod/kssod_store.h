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

// kssod_store.h
//
// SQLite-backed persistence for the kssod sample OpenID Connect provider:
//   * KSSOdUserStore   — implements KOpenIDServer::UserStore   + user management
//   * KSSOdClientStore — implements KOpenIDServer::ClientStore + client management
//
// Both share one SQLite database file (the same file the KSessionSQLiteStore
// uses for the OP login sessions — just different tables). Each operation opens
// a short-lived KSQLite handle (the ktunnel_store pattern); a mutex
// serializes writers, WAL mode lets readers run concurrently.

#pragma once

#include <dekaf2/crypto/auth/kopenidserver.h>
#include <dekaf2/crypto/auth/kwebauthn.h>     // KWebAuthn::Credential: what is stored of a passkey
#include <dekaf2/core/strings/kstring.h>
#include <dekaf2/core/strings/kstringview.h>
#include <dekaf2/data/json/kjson.h>
#include <dekaf2/io/readwrite/kwriter.h>   // KOutFile: the audit mirror
#include <dekaf2/time/clock/ktime.h>       // KDuration: audit retention
#include <functional>
#include <map>
#include <mutex>
#include <vector>

using namespace dekaf2;

/// Create the kssod schema (users + clients tables) and set WAL pragmas. A new
/// database file is created for its owner only.
/// @returns false and fills sError on failure.
bool KSSOdInitDatabase(KString sDatabase, KString& sError);

/// The methods of a sign-in, as the login session keeps them (see
/// KOpenIDServer::CompleteLogin()) and as the id_token names them in its claim
/// "amr". All of them are registered names (RFC 8176, and "pop" from OpenID
/// Connect EAP ACR Values 1.0), so that an application can compare them:
///
///   | the user showed                          | amr                              |
///   |------------------------------------------|----------------------------------|
///   | the password                             | pwd                              |
///   | the password and a code                  | pwd, otp, mfa                    |
///   | a passkey                                | pop, user, mfa                   |
///   | the password and a passkey               | pwd, pop, user, mfa              |
///   | the password, a code and a new passkey   | pwd, otp, pop, user, mfa         |
///
/// A code is one of the authenticator app, a backup code, or a code sent by mail:
/// there is no registered name for the latter two, and "otp" is what other
/// providers use for them. A passkey is the proof of possession of a key ("pop"),
/// which does not say whether hardware holds the key - kssod does not ask the
/// authenticator for an attestation. "user" is the presence of the user, which
/// every passkey response shows. kssod accepts a passkey only with the
/// verification of the user (PIN, fingerprint, face), and does not learn which
/// of them it was. That makes a passkey two factors by itself, hence "mfa".
constexpr KStringView s_sMethodPassword = "pwd";
constexpr KStringView s_sMethodCode     = "otp";
constexpr KStringView s_sMethodPasskey  = "pop";
constexpr KStringView s_sMethodPresence = "user"; ///< comes with s_sMethodPasskey
constexpr KStringView s_sMethodMulti    = "mfa";  ///< more than one factor

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// What a sign-in has to show. Every application has a level, the pages of
/// kssod itself have one, and an account can require a passkey by itself. The
/// level is that of the application and not of the account: kssod does not know
/// what an account may do in an application.
class KSSOdSignIn
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{
public:
	/// what an application asks of a sign-in
	enum Level : uint8_t
	{
		Relaxed,      ///< the password, with the second step of the account if it has one
		PasskeyLight, ///< an account that has a passkey signs in with it, its password alone is not enough
		High          ///< the password and a passkey
	};

	/// what a sign-in lacks for a level
	enum Missing : uint8_t
	{
		Nothing,
		Password,
		Passkey,      ///< a passkey of the account
		NewPasskey    ///< a passkey, and the account has none
	};

	/// the name of a level in the database, the forms and the audit trail
	static KStringView GetName  (Level Asked);
	/// @return the level of a name, Relaxed if it is none
	static Level       FromName (KStringView sName);
	/// the level as the pages show it
	static KStringView GetLabel (Level Asked);
	/// add what the user showed to the methods of a sign-in, with the names that
	/// follow from it
	/// @param sMethod s_sMethodPassword, s_sMethodCode or s_sMethodPasskey
	static void        AddMethod(std::vector<KString>& Methods, KStringView sMethod);
	static bool        HasMethod(const std::vector<KString>& Methods, KStringView sMethod);
	/// @return true if Methods are the methods of a sign-in as AddMethod() builds
	/// them: not empty, and no other names
	static bool        IsSignIn (const std::vector<KString>& Methods);
	/// what a sign-in with Methods lacks for a level
	/// @param bHasPasskey has the account a passkey?
	static Missing     GetMissing(Level Asked, bool bHasPasskey, const std::vector<KString>& Methods);

}; // KSSOdSignIn

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// SQLite user directory. Beyond the OIDC UserStore interface (VerifyPassword +
/// GetClaims) it offers the management operations the provider's own UI needs.
class KSSOdUserStore : public KOpenIDServer::UserStore
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{
public:
	struct User
	{
		KString sUsername;
		KString sName;
		KString sEmail;
		bool    bAdmin   { false };
		bool    bInvited { false }; ///< no password set yet, see IsInvited()
	};

	/// a user's per-client role assignment
	struct Assignment
	{
		KString sUsername;
		KString sRoles;          ///< space-separated role names
		bool    bAccess { true }; ///< false = suspended: roles are kept but not active
	};

	explicit KSSOdUserStore(KString sDatabase) : m_sDatabase(std::move(sDatabase)) {}

	// --- KOpenIDServer::UserStore ---
	bool VerifyPassword(KStringView sUsername, KStringView sPassword) override;
	bool GetClaims     (KStringView sUsername, KJSON& Claims)         override;
	/// per-client access control + RBAC: deny when the client requires explicit
	/// assignment and the user has none; otherwise allow and return any assigned
	/// roles as { "roles": [...] }.
	bool AuthorizeClientAccess(KStringView sUsername, KStringView sClientID, KJSON& jClientClaims) override;
	/// is the sign-in enough for the level of the client, see GetMissing()
	bool AcceptAuthentication(KStringView sUsername, KStringView sClientID, const std::vector<KString>& Methods) override;

	// --- the level of a sign-in (see KSSOdSignIn) ---
	/// the level of an application, or of the pages of kssod itself for an empty sClientID
	KSSOdSignIn::Level   GetSignInLevel(KStringView sClientID);
	/// What a sign-in of sUsername with Methods lacks at sClientID, or at the pages
	/// of kssod itself for an empty sClientID.
	/// @param bWithPassword the user signs in with the password now. An account that
	/// requires a passkey then has the level PasskeyLight wherever the level is
	/// lower. A login session that exists is not measured by that.
	KSSOdSignIn::Missing GetMissing    (KStringView sUsername, KStringView sClientID, const std::vector<KString>& Methods,
	                                    bool bWithPassword = false);

	// --- user management ---
	/// create an invited account, i.e. one without a password: its user sets the
	/// password with a setup link. Fails for an existing or a retired name.
	/// @param bEmailVerified the setup link goes to sEmail, which proves the address
	bool        AddUser       (KStringView sUsername, KStringView sName, KStringView sEmail,
	                           bool bAdmin, bool bEmailVerified);
	/// has the account no password yet? Such an account cannot sign in, and no app
	/// has seen it. Setting a password makes it active.
	bool        IsInvited     (KStringView sUsername);
	bool        ChangePassword(KStringView sUsername, KStringView sNewPassword);
	/// record that a reset link just set the password. Whoever controls the mailbox
	/// can reset the password, so for a while after this the mailbox must not also
	/// remove the second factor.
	bool        NotePasswordReset(KStringView sUsername);
	/// when a reset link last set the password, the epoch if never
	KUnixTime   PasswordResetTime(KStringView sUsername);
	bool        SetName       (KStringView sUsername, KStringView sName); ///< update the display name
	/// delete the account and retire its name: the OIDC subject is the username,
	/// so the name is never given to a new account. The name of an invited account
	/// stays free, no app has seen it.
	bool        DeleteUser    (KStringView sUsername);
	/// is sUsername the name of a deleted account?
	bool        IsRetired     (KStringView sUsername);
	/// allow the name of a deleted account again - an operator decision, because a
	/// new account under this name is the old user for every app that knew it
	/// @returns false if the name was not retired
	bool        ReleaseUsername(KStringView sUsername);
	bool        IsAdmin       (KStringView sUsername);
	/// promote/demote: set the administrator flag on an existing user. The caller
	/// is responsible for the policy guards (don't demote yourself / the last admin).
	bool        SetAdmin      (KStringView sUsername, bool bAdmin);
	bool        Exists        (KStringView sUsername);
	std::size_t Count         ();
	/// number of administrators — for the "don't remove the last admin" guard
	std::size_t CountAdmins   ();
	std::vector<User> List    ();

	// --- two-factor auth (TOTP) ---
	bool        HasTotp       (KStringView sUsername);             ///< 2FA enrolled?
	KString     GetTotpSecret (KStringView sUsername);             ///< base32 secret, empty if none or if it cannot be decrypted
	bool        SetTotpSecret (KStringView sUsername, KStringView sSecretBase32); ///< enroll/enable
	bool        ClearTotp     (KStringView sUsername);             ///< disable (also drops backup codes)
	/// accept a TOTP time step once (RFC 6238 5.2): false if this step, or a later one,
	/// was already used to sign in - a code that was observed cannot be replayed
	bool        AcceptTotpStep(KStringView sUsername, int64_t iStep);
	// backup/recovery codes: stored hashed, single-use
	// --- encryption of the TOTP secrets in the database ---
	// A TOTP secret has to be read back, so it cannot be stored as a hash. With a
	// secret that the operator supplies it is stored encrypted (AES-256-GCM), under
	// a key that is derived from that secret, and authenticated together with the
	// name of the account. The database keeps a check value of the secret, to tell
	// a wrong or a missing secret at the start.

	/// what UseSecret() found
	enum class SecretState
	{
		Accepted,   ///< the secret is the one of this database, or the first it sees
		Mismatch,   ///< the database holds the check value of another secret
		Failed      ///< the database could not be read or written
	};

	/// does the database hold the check value of a secret?
	bool        HasSecretCheck();
	/// take the secret for the TOTP secrets, and note its check value in the
	/// database if there is none yet
	SecretState UseSecret     (KStringView sSecret);
	/// encrypt the TOTP secrets that are stored in clear
	/// @param iEncrypted receives their count
	/// @returns false if not all of them could be encrypted - none is changed then
	bool        EncryptTotpSecrets(std::size_t& iEncrypted);
	/// store the TOTP secrets in clear again, remove the check value and stop
	/// encrypting. A secret that does not decrypt stays as it is.
	/// @param iDecrypted  receives the count of secrets now in clear
	/// @param iUnreadable receives the count of secrets that did not decrypt
	/// @returns false if the database could not be written - nothing is changed then
	bool        RemoveEncryption(std::size_t& iDecrypted, std::size_t& iUnreadable);
	/// remove the check value of a secret that is lost. What it encrypted stays
	/// in the database, unreadable: HasTotp() remains true for these accounts.
	bool        ForgetSecret  ();
	/// count of accounts with an encrypted TOTP secret
	std::size_t CountEncryptedTotp();

	bool        SetBackupCodes(KStringView sUsername, const std::vector<KString>& Hashes); ///< replace the set
	bool        ConsumeBackupCode(KStringView sUsername, KStringView sCodeHash);           ///< verify+delete one
	std::size_t CountBackupCodes (KStringView sUsername);

	// --- passkeys (WebAuthn) ---
	/// a passkey of a user
	struct Passkey
	{
		KString               sUsername;
		KString               sName;      ///< the label the user gave it
		KUnixTime             tCreated;
		KUnixTime             tLastUsed;  ///< zero until the first sign-in with it
		KWebAuthn::Credential Credential; ///< with the user handle of its owner
	};
	/// The random bytes that name the user for authenticators, created at the first call.
	/// Not the user name: a name can be released and given to another account.
	/// @return the handle, empty for an unknown user
	KString     GetUserHandle (KStringView sUsername);
	/// store a new passkey. Fails for a credential ID that is registered already.
	bool        AddPasskey    (KStringView sUsername, KStringView sName, const KWebAuthn::Credential& Credential);
	/// look up a passkey by its credential ID (the bytes, not base64url)
	bool        GetPasskey    (KStringView sCredentialID, Passkey& Out);
	/// store the signature counter and the flags of a passkey after a sign-in with it
	bool        UpdatePasskey (const KWebAuthn::Credential& Credential);
	bool        DeletePasskey (KStringView sUsername, KStringView sCredentialID);
	std::vector<Passkey> ListPasskeys(KStringView sUsername); ///< oldest first
	/// does the password sign in only together with a passkey of the account?
	bool        IsPasskeyRequired (KStringView sUsername);
	bool        SetPasskeyRequired(KStringView sUsername, bool bRequired);
	/// May an account with these passkeys require one? With a single passkey on a
	/// single device, the loss of that device would lock the user out.
	/// @return true with a passkey that its provider copies to other devices, or with two passkeys
	static bool CanRequirePasskey (const std::vector<Passkey>& Passkeys);
	/// did a sign-in offer the user to create a passkey? It does so once.
	bool        WasPasskeyOffered (KStringView sUsername);
	bool        SetPasskeyOffered (KStringView sUsername);

	// --- email (address, verification, email-OTP-as-2FA) ---
	KString     GetEmail        (KStringView sUsername);                ///< the user's address ('' if none)
	/// change a user's email address. Resets email_verified (a new address is
	/// unconfirmed) and turns off email-as-2FA (its channel changed) — so the new
	/// address must be re-verified before email features apply to it again.
	bool        SetEmail        (KStringView sUsername, KStringView sEmail);
	// --- pending email change (two-phase: the new address is only swapped in once
	//     it is verified, so the old one stays the active recovery anchor meanwhile) ---
	KString     GetPendingEmail (KStringView sUsername);                ///< the requested-but-unconfirmed new address ('' if none)
	bool        SetPendingEmail (KStringView sUsername, KStringView sEmail); ///< stage a change; pass '' to cancel
	bool        ApplyPendingEmail(KStringView sUsername);               ///< swap pending in: email=pending, pending='', verified=1
	bool        RestoreEmail    (KStringView sUsername, KStringView sEmail); ///< revert: email=sEmail, verified=1, pending='' (resets email_otp)
	// --- an administrator's change of a confirmed address: it takes effect only after a
	//     waiting period, during which the old address can cancel it ---
	struct ScheduledEmail
	{
		bool      bSet { false };
		KString   sEmail;   ///< the new address, empty to remove the address
		KUnixTime tWhen;    ///< when the change takes effect
		KString   sBy;      ///< the administrator who scheduled it
	};
	struct AppliedEmail
	{
		KString   sUsername;
		KString   sFrom;
		KString   sTo;
		KString   sBy;
	};
	/// schedule the change, replacing an earlier scheduled one
	bool        ScheduleEmail   (KStringView sUsername, KStringView sEmail, KStringView sBy, KUnixTime tWhen);
	ScheduledEmail GetScheduledEmail(KStringView sUsername);
	/// drop the scheduled change and its cancel links; false if there was none
	bool        CancelScheduledEmail(KStringView sUsername);
	/// apply every scheduled change that is due at tNow: the new address counts as
	/// confirmed, and email codes as second factor stay on unless the address is gone
	std::vector<AppliedEmail> ApplyDueEmailChanges(KUnixTime tNow);
	KString     FindByEmail     (KStringView sEmail);                   ///< username for an address, or '' (for recovery)
	bool        IsEmailVerified (KStringView sUsername);
	bool        SetEmailVerified(KStringView sUsername, bool bVerified);
	bool        HasEmailOtp     (KStringView sUsername);                ///< email used as the second factor?
	bool        SetEmailOtp     (KStringView sUsername, bool bEnabled);
	/// mint a single-use email token (verify/recovery/revert/setup/totp-reset/passkey-reset/passkey-setup/passkey-admin), store its hash with a
	/// purpose-dependent expiry plus an optional payload, and return the plaintext
	/// for the emailed link. The payload carries purpose data (e.g. the prior email
	/// address for a 'revert' token, so a completed change can be undone).
	/// @param TTL how long the token is valid, zero for the default of the purpose
	KString     CreateEmailToken (KStringView sUsername, KStringView sPurpose, KStringView sData = {},
	                              KDuration TTL = KDuration{});
	/// validate+consume a token: returns the username on success (and deletes the
	/// row), or '' if unknown/expired/wrong purpose. If pData is non-null it receives
	/// the stored payload.
	KString     ConsumeEmailToken(KStringView sToken, KStringView sPurpose, KString* pData = nullptr);
	/// the username of a valid token, without consuming it (to show a form first).
	/// If pData is non-null it receives the stored payload.
	KString     LookupEmailToken (KStringView sToken, KStringView sPurpose, KString* pData = nullptr);
	/// invalidate every open token of the user for sPurpose
	bool        DropEmailTokens  (KStringView sUsername, KStringView sPurpose);

	// --- role catalog (the set of roles defined for a client) ---
	std::vector<KString> ListRoles (KStringView sClientID);
	bool        AddRole    (KStringView sClientID, KStringView sRole);
	/// remove a role from the catalog AND strip it from every assignment of this
	/// client (so deleting a role revokes it everywhere it was granted)
	bool        DeleteRole (KStringView sClientID, KStringView sRole);
	/// the client's default role (auto-granted when access is given without an
	/// explicit role), or empty if none is set
	KString     DefaultRole(KStringView sClientID);
	/// mark sRole as the client's single default; an empty sRole clears it
	bool        SetDefaultRole(KStringView sClientID, KStringView sRole);

	// --- assignment management (user <-> client + roles) ---
	/// grant (union) the given roles to the user's assignment for this client and
	/// (re)activate access, creating the membership if it does not exist yet. An
	/// empty role set still grants access and receives the client's default role.
	bool        GrantRoles (KStringView sUsername, KStringView sClientID, const std::vector<KString>& Roles);
	/// the per-user grid editor: set both the access flag and the role set in one
	/// go. Suspending (bAccess=false) KEEPS the roles so re-granting access later
	/// restores them. An active+empty set applies the default role. A no-op call
	/// (no access, no roles, no existing row) does not create an empty row.
	bool        Upsert     (KStringView sUsername, KStringView sClientID, bool bAccess, const std::vector<KString>& Roles);
	std::vector<Assignment> ListAssignments(KStringView sClientID);

	/// every assignment across all clients (for the global users x clients overview)
	struct GlobalAssignment { KString sUsername; KString sClientID; KString sRoles; bool bAccess { true }; };
	std::vector<GlobalAssignment> ListAllAssignments();

private:
	KString    m_sDatabase;
	std::mutex m_Mutex;
	KString    m_sTotpKey;  ///< the key for the TOTP secrets, from the operator's secret - empty: stored in clear

}; // KSSOdUserStore

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// The audit trail: one row per security-relevant event - sign-in steps, every
/// change to accounts, clients, roles and settings, and every SSO grant. Lives in
/// the same SQLite file so the admin UI can search it; optionally mirrored as
/// JSON lines to a file (or stdout) for shipping to an external collector.
/// Never stores a credential: the record says who did what to whom, from where,
/// with which outcome - not with which password.
class KSSOdAuditStore
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{
public:
	struct Entry
	{
		int64_t iID { 0 };
		KString sTime;      ///< ISO 8601 UTC
		KString sEvent;     ///< dotted event name, e.g. "auth.login", "admin.user.delete"
		KString sOutcome;   ///< "ok" or the failure reason, e.g. "wrong", "throttled"
		KString sActor;     ///< the signed-in user who acted ('' for anonymous)
		KString sSubject;   ///< whom or what it concerns: user, client id, email
		KString sIP;
		KString sUA;
		KString sDetails;   ///< JSON object with event-specific fields (no secrets)
	};

	/// all criteria are optional and combine with AND; sText searches actor,
	/// subject, ip, event, outcome and details as substrings
	/// Each of the value criteria can be inverted with its bNot flag ("everything
	/// that is NOT by alice"); the time window cannot.
	struct Filter
	{
		KString     sText;
		KString     sEvent;
		KString     sOutcome;
		KString     sUser;      ///< matches actor OR subject exactly
		KString     sIP;
		KString     sSince;     ///< ISO 8601 (date or date-time), inclusive
		KString     sUntil;     ///< ISO 8601, inclusive (a bare date means end of that day)
		bool        bNotText    { false };
		bool        bNotEvent   { false };
		bool        bNotOutcome { false };
		bool        bNotUser    { false };
		bool        bNotIP      { false };
		std::size_t iLimit  { 100 };
		std::size_t iOffset { 0 };
	};

	/// @param sDatabase the shared SQLite file
	/// @param sMirror   append every record as a JSON line here as well; "-" = stdout, empty = no mirror
	KSSOdAuditStore(KString sDatabase, KStringViewZ sMirror = {});

	void Write(KStringView sEvent, KStringView sOutcome, KStringView sActor, KStringView sSubject,
	           KStringView sIP, KStringView sUA, const KJSON& Details = KJSON::object());

	/// an observer sees every record right after it was stored (called without the
	/// store's lock held, on the writing thread) - the watchdog hangs here
	using Observer = std::function<void(const Entry&)>;
	void SetObserver(Observer Fn) { m_Observer = std::move(Fn); }

	std::vector<Entry>   Query (const Filter& F);
	std::size_t          Count (const Filter& F);
	std::vector<KString> Events();                    ///< distinct event names, for a filter dropdown
	std::size_t          Purge (KDuration KeepFor);   ///< delete rows older than now - KeepFor; returns the count

private:
	std::mutex m_Mutex;
	KString    m_sDatabase;
	KOutFile   m_Mirror;
	bool       m_bMirrorStdout { false };
	Observer   m_Observer;

}; // KSSOdAuditStore

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// SQLite relying-party registry. The list-valued columns (redirect URIs,
/// post-logout URIs, scopes) are stored newline-separated.
class KSSOdClientStore : public KOpenIDServer::ClientStore
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{
public:
	/// a registered client plus the kssod-specific access policy (the library's
	/// Client struct intentionally does not carry the require-assignment flag)
	struct ClientInfo
	{
		// the type is spelled fully qualified on purpose
		KOpenIDServer::ClientStore::Client Client;
		bool                               bRequireAssignment { false };
		KSSOdSignIn::Level                 SignInLevel        { KSSOdSignIn::Relaxed };
	};

	explicit KSSOdClientStore(KString sDatabase) : m_sDatabase(std::move(sDatabase)) {}

	// --- KOpenIDServer::ClientStore ---
	bool Lookup(KStringView sClientID, Client& Out) override;

	// --- management ---
	bool        AddClient   (const Client& Client, bool bRequireAssignment = false,
	                         KSSOdSignIn::Level SignInLevel = KSSOdSignIn::Relaxed);
	/// update an existing client's settings (the client_id is the key and is not
	/// changed). The secret hash is only touched when bUpdateSecret is true - so a
	/// blank secret field on the edit form keeps the current secret.
	bool        UpdateClient(const Client& Client, bool bRequireAssignment, bool bUpdateSecret,
	                         KSSOdSignIn::Level SignInLevel);
	bool        DeleteClient(KStringView sClientID);
	bool        Exists      (KStringView sClientID);
	/// fetch a single client plus its kssod-specific policy, for the edit form
	bool        LookupInfo  (KStringView sClientID, ClientInfo& Out);
	std::size_t Count       ();
	std::vector<ClientInfo> List();

private:
	KString    m_sDatabase;
	std::mutex m_Mutex;

}; // KSSOdClientStore

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// The grants of the provider. Refresh tokens are kept in the database, so that
/// a restart of kssod does not sign every user out of every application: with
/// the refresh token gone, an application has to send its user through a new
/// sign-in as soon as the access token runs out, a few minutes later.
///
/// Only the SHA-256 of a refresh token is stored. The provider never needs the
/// token itself, it only has to find the one a client presents - and a copy of
/// the database (a backup, a stolen file) then holds nothing that can be
/// redeemed. The same goes for the tombstones of rotated tokens, which make a
/// replayed token recognizable also after a restart.
///
/// Authorization codes stay in memory: they live for seconds, and a restart in
/// the middle of a sign-in only costs one more try.
///
/// Expired rows are removed as new grants come, an hour apart at least.
class KSSOdGrantStore : public KOpenIDServer::GrantStore
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{
public:
	explicit KSSOdGrantStore(KString sDatabase) : m_sDatabase(std::move(sDatabase)) {}

	// --- KOpenIDServer::GrantStore ---
	bool SaveCode    (const Code& Rec)                  override;
	bool TakeCode    (KStringView sCode, Code& Out)     override;
	bool SaveRefresh (const Refresh& Rec)               override;
	bool TakeRefresh (KStringView sToken, Refresh& Out) override;
	void PurgeExpired(KUnixTime tNow)                   override;
	void RevokeSubject(KStringView sSubject)            override;
	void RevokeSubjectForClient(KStringView sSubject, KStringView sClientID) override;
	bool RememberConsumedRefresh(KStringView sToken, KStringView sFamily, KUnixTime tUntil) override;
	bool WasConsumedRefresh(KStringView sToken, KString& sFamilyOut) override;
	void RevokeRefreshFamily(KStringView sFamily)       override;

	// --- management ---
	/// end the refresh tokens of one user. Unlike RevokeSubject() this works on
	/// the database alone, also from another process than the running server (the
	/// codes in the server's memory live for seconds only)
	/// @returns the number of tokens ended
	std::size_t RevokeRefreshTokensOf(KStringView sSubject);
	/// end every refresh token - what a restart did, while they were in memory
	/// @returns the number of tokens ended
	std::size_t RevokeAllRefreshTokens();
	/// the number of live refresh tokens
	std::size_t CountRefreshTokens();
	/// the users with live refresh tokens whose name is sName without regard to
	/// case: the name of an account is case sensitive, but who revokes by hand
	/// need not know how the user spelled it
	std::vector<KString> FindSubjects(KStringView sName);

private:
	/// PurgeExpired(), if the last one is an hour ago. Called with m_Mutex held.
	void PurgeIfDue(KUnixTime tNow);
	void PurgeLocked(KUnixTime tNow);

	KString                 m_sDatabase;
	std::mutex              m_Mutex;
	std::map<KString, Code> m_Codes;
	KUnixTime               m_tNextPurge;

}; // KSSOdGrantStore

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// A tiny key/value settings store (one shared table) for the settings that the
/// administrators change in the web UI. It also holds the outgoing-mail relay,
/// which the operator sets in the settings file (see kssod_config.h): if no relay
/// is set, every email feature (verification, password recovery, email OTP) is
/// simply unavailable.
class KSSOdSettingsStore
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{
public:
	/// the outgoing-mail relay; bConfigured() is false until a URL and From are set
	struct Smtp
	{
		KString sURL;       ///< relay URL, e.g. smtp://mail.example.com:587 or smtps://...:465
		KString sUser;
		KString sPass;
		KString sFrom;      ///< envelope/From address
		KString sFromName;  ///< optional display name
		bool    IsConfigured() const { return !sURL.empty() && !sFrom.empty(); }
	};

	explicit KSSOdSettingsStore(KString sDatabase) : m_sDatabase(std::move(sDatabase)) {}

	KString Get(KStringView sKey);
	bool    Set(KStringView sKey, KStringView sValue);

	/// the outgoing-mail relay. It comes from the operator's settings file and is
	/// only kept in memory - the admin UI cannot change it.
	void    SetSmtp(Smtp Config);
	Smtp    GetSmtp();
	bool    SmtpConfigured() { return GetSmtp().IsConfigured(); }
	/// the relay that an older kssod kept in the database, where the admin UI could
	/// change it; empty if there is none
	Smtp    StoredSmtp();
	/// remove the relay of an older kssod from the database
	bool    ForgetStoredSmtp();

	/// security policy: when an email-change takeover is reverted and the change had
	/// already completed, force the user to set a new password (the attacker may have
	/// changed it). Default ON — security over convenience; admins can turn it off for
	/// convenience.
	bool    ForcePwOnRevert()          { return Get("revert_force_pw") != "0"; } // absent/'' -> on
	bool    SetForcePwOnRevert(bool b) { return Set("revert_force_pw", b ? "1" : "0"); }

	/// the level of a sign-in at the pages of kssod itself, the account and the
	/// admin pages (see KSSOdSignIn). Relaxed unless an administrator raised it.
	KSSOdSignIn::Level GetOwnLevel();
	bool               SetOwnLevel(KSSOdSignIn::Level Asked);

	/// the watchdog's knobs (see KSSOdWatchdog)
	struct Alerts
	{
		bool      bEnabled  { true };                 ///< send alert mails at all (needs a relay)
		KDuration Cooldown  { std::chrono::hours(4) }; ///< per signal and target: one mail, then silence
		uint16_t  iDailyMax { 6 };                    ///< hard cap on alert mails per day
		bool      bDigest   { true };                 ///< daily summary of configuration changes
	};
	Alerts  LoadAlerts();
	bool    SaveAlerts(const Alerts& A);

private:
	KString    m_sDatabase;
	std::mutex m_Mutex;
	Smtp       m_Smtp;

}; // KSSOdSettingsStore
