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

// kssod_store.cpp — SQLite persistence for the kssod sample (see kssod_store.h)

#include "kssod_store.h"

#include <dekaf2/data/sql/ksqlite.h>
#include <dekaf2/crypto/auth/kpasswordhash.h>
#include <dekaf2/crypto/encoding/kbase64.h>   // passkeys: binary values as base64url
#include <dekaf2/crypto/encoding/khex.h>
#include <dekaf2/crypto/hash/kmessagedigest.h>
#include <dekaf2/crypto/cipher/kblockcipher.h> // TOTP secrets at rest
#include <dekaf2/crypto/kdf/khkdf.h>
#include <dekaf2/system/filesystem/kfilesystem.h>
#include <dekaf2/crypto/random/krandom.h>
#include <dekaf2/time/clock/ktime.h>
#include <dekaf2/core/format/kformat.h>
#include <dekaf2/core/strings/kjoin.h>
#include <algorithm>

using namespace dekaf2;

namespace {

//-----------------------------------------------------------------------------
/// Argon2id for user passwords - a cost above the library default, the second
/// recommendation of RFC 9106 for interactive logins (64 MiB and three passes, about
/// 90 ms per check on current hardware). Hashes of bcrypt from before still validate.
/// Client secrets keep the default: they are random and checked on every token call.
KPasswordHash PasswordHasher()
//-----------------------------------------------------------------------------
{
	KArgon2::Cost cost;
	cost.iMemoryKiB   = 64 * 1024;
	cost.iIterations  = 3;
	cost.iParallelism = 4;

	KPasswordHash Hasher;
	Hasher.Argon2().SetCost(cost);

	return Hasher;
}

//-----------------------------------------------------------------------------
// the client's default role on an already-open db handle (no locking) - used by
// the grant/set methods which already hold the mutex and a db connection
KString DefaultRoleOn(KSQLite& db, KStringView sClientID)
//-----------------------------------------------------------------------------
{
	return db.SingleStringQuery("select role from kssod_roles where client_id=?1 and is_default<>0 limit 1", sClientID);
}

/// starts a TOTP secret that is stored encrypted - a base32 secret has neither
/// lower case letters nor a colon
constexpr KStringView s_sEncryptedPrefix = "enc1:";

/// the setting with the check value of the operator's secret
constexpr KStringView s_sSecretCheckKey = "secret_check";
/// the key of the level of kssod's own pages in kssod_settings
constexpr KStringView s_sOwnLevelKey    = "own_level";

//-----------------------------------------------------------------------------
/// what the database keeps of the operator's secret to recognize it
KString SecretCheck(KStringView sSecret)
//-----------------------------------------------------------------------------
{
	return kHex(KHKDF::DeriveKey("kssod", sSecret, "check", 32));
}

//-----------------------------------------------------------------------------
/// the key for the TOTP secrets
KString TotpKey(KStringView sSecret)
//-----------------------------------------------------------------------------
{
	return KHKDF::DeriveKey("kssod", sSecret, "totp", 32);
}

//-----------------------------------------------------------------------------
/// @returns what is stored for a TOTP secret, empty on failure
KString EncryptTotpSecret(KStringView sKey, KStringView sUsername, KStringView sBase32)
//-----------------------------------------------------------------------------
{
	// AES-256-GCM, with a random IV and the authentication tag in the ciphertext.
	// The name of the account is authenticated with the secret: a ciphertext
	// that is copied to another account does not decrypt there.
	KBlockCipher Cipher(KBlockCipher::Encrypt);
	KString      sCiphertext;

	if (!Cipher.SetKey(sKey) || !Cipher.SetAuthenticatedData(sUsername) || !Cipher.SingleRound(sBase32, sCiphertext))
	{
		return KString{};
	}

	return kFormat("{}{}", s_sEncryptedPrefix, KBase64Url::Encode(sCiphertext));
}

//-----------------------------------------------------------------------------
/// @returns the base32 TOTP secret out of what is stored for it. Empty if it is
/// encrypted and does not decrypt: without a key, with another one, for another
/// account, or after a change of the stored value.
KString ReadTotpSecret(KStringView sKey, KStringView sUsername, KStringView sStored)
//-----------------------------------------------------------------------------
{
	if (!sStored.remove_prefix(s_sEncryptedPrefix))
	{
		// stored in clear
		return KString(sStored);
	}

	if (sKey.empty())
	{
		return KString{};
	}

	KBlockCipher Cipher(KBlockCipher::Decrypt);
	KString      sBase32;

	if (!Cipher.SetKey(sKey) || !Cipher.SetAuthenticatedData(sUsername) || !Cipher.SingleRound(KBase64Url::Decode(sStored), sBase32))
	{
		return KString{};
	}

	return sBase32;
}

//-----------------------------------------------------------------------------
/// the level of an application, or of the pages of kssod itself for an empty sClientID
KSSOdSignIn::Level ReadSignInLevel(KSQLite& db, KStringView sClientID)
//-----------------------------------------------------------------------------
{
	if (sClientID.empty())
	{
		return KSSOdSignIn::FromName(db.SingleStringQuery("select value from kssod_settings where key=?1", s_sOwnLevelKey));
	}

	return KSSOdSignIn::FromName(db.SingleStringQuery("select auth_level from kssod_clients where client_id=?1", sClientID));

} // ReadSignInLevel

} // anonymous namespace

// =============================================================================
// KSSOdSignIn
// =============================================================================

//-----------------------------------------------------------------------------
KStringView KSSOdSignIn::GetName(Level Asked)
//-----------------------------------------------------------------------------
{
	switch (Asked)
	{
		case Relaxed:      return "relaxed";
		case PasskeyLight: return "passkey";
		case High:         return "high";
	}

	return "relaxed";

} // GetName

//-----------------------------------------------------------------------------
KSSOdSignIn::Level KSSOdSignIn::FromName(KStringView sName)
//-----------------------------------------------------------------------------
{
	for (auto Asked : { PasskeyLight, High })
	{
		if (sName == GetName(Asked))
		{
			return Asked;
		}
	}

	return Relaxed;

} // FromName

//-----------------------------------------------------------------------------
KStringView KSSOdSignIn::GetLabel(Level Asked)
//-----------------------------------------------------------------------------
{
	switch (Asked)
	{
		case Relaxed:      return "Relaxed";
		case PasskeyLight: return "Passkey";
		case High:         return "High security";
	}

	return "Relaxed";

} // GetLabel

//-----------------------------------------------------------------------------
bool KSSOdSignIn::HasMethod(const std::vector<KString>& Methods, KStringView sMethod)
//-----------------------------------------------------------------------------
{
	return std::find(Methods.begin(), Methods.end(), sMethod) != Methods.end();

} // HasMethod

//-----------------------------------------------------------------------------
void KSSOdSignIn::AddMethod(std::vector<KString>& Methods, KStringView sMethod)
//-----------------------------------------------------------------------------
{
	// the mark of more than one factor stays the last name
	Methods.erase(std::remove(Methods.begin(), Methods.end(), s_sMethodMulti), Methods.end());

	if (!HasMethod(Methods, sMethod))
	{
		Methods.push_back(sMethod);
	}

	bool bPasskey = HasMethod(Methods, s_sMethodPasskey);

	if (bPasskey && !HasMethod(Methods, s_sMethodPresence))
	{
		Methods.push_back(s_sMethodPresence);
	}

	// a passkey verified its user, and is two factors by itself
	if (bPasskey || (HasMethod(Methods, s_sMethodPassword) && HasMethod(Methods, s_sMethodCode)))
	{
		Methods.push_back(s_sMethodMulti);
	}

} // AddMethod

//-----------------------------------------------------------------------------
bool KSSOdSignIn::IsSignIn(const std::vector<KString>& Methods)
//-----------------------------------------------------------------------------
{
	for (const auto& sMethod : Methods)
	{
		if (sMethod != s_sMethodPassword && sMethod != s_sMethodCode     && sMethod != s_sMethodPasskey
		 && sMethod != s_sMethodPresence && sMethod != s_sMethodMulti)
		{
			return false;
		}
	}

	return !Methods.empty();

} // IsSignIn

//-----------------------------------------------------------------------------
KSSOdSignIn::Missing KSSOdSignIn::GetMissing(Level Asked, bool bHasPasskey, const std::vector<KString>& Methods)
//-----------------------------------------------------------------------------
{
	bool bPasskey = HasMethod(Methods, s_sMethodPasskey);

	switch (Asked)
	{
		case Relaxed:
			return Nothing;

		case PasskeyLight:
			// an account without a passkey signs in as with Relaxed
			return (bPasskey || !bHasPasskey) ? Nothing : Passkey;

		case High:
			if (!HasMethod(Methods, s_sMethodPassword))
			{
				return Password;
			}

			if (bPasskey)
			{
				return Nothing;
			}

			return bHasPasskey ? Passkey : NewPasskey;
	}

	return Nothing;

} // GetMissing

//-----------------------------------------------------------------------------
bool KSSOdInitDatabase(KString sDatabase, KString& sError)
//-----------------------------------------------------------------------------
{
#ifdef DEKAF2_IS_UNIX
	if (!kFileExists(sDatabase))
	{
		// SQLite creates a database that everybody may read, and gives its -wal and
		// -shm files the mode of the database: create the file for its owner only.
		// (Appending nothing creates it with that mode, and leaves a file alone that
		// another kssod created at the same moment.)
		kAppendFile(sDatabase, KStringView{}, 0600);
	}
#endif

	KSQLite db(sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen())
	{
		sError = kFormat("cannot open '{}'", sDatabase);
		return false;
	}

	// WAL: concurrent readers while a writer holds the lock; idempotent.
	db.ExecSQL("pragma journal_mode=WAL");
	db.ExecSQL("pragma synchronous=NORMAL");

	// the table of retired usernames came after the first release. When it is new
	// in an existing database, the names of accounts deleted before are taken from
	// the audit trail (see below).
	const bool bNewRetiredTable = db.SingleIntQuery("select count(*) from sqlite_master "
	                                                "where type='table' and name='kssod_retired_usernames'") == 0;

	static constexpr KStringView s_sDDL[] =
	{
		"create table if not exists kssod_users ("
		"  username            text    primary key,"
		"  pw_hash             text    not null,"
		"  name                text    not null default '',"
		"  email               text    not null default '',"
		"  is_admin            integer not null default 0,"
		"  totp_secret         text    not null default '',"   // base32; empty = TOTP off
		"  totp_last_step      integer not null default 0,"    // the last accepted TOTP time step (replay guard)
		"  email_verified      integer not null default 0,"    // address confirmed via emailed link
		"  email_otp           integer not null default 0,"    // email used as the second factor
		"  pending_email       text    not null default '',"   // requested-but-unconfirmed new address (pending-change model)
		"  pw_reset_utc        integer not null default 0,"    // when a reset link last set the password
		"  scheduled_email     text    not null default '',"  // an administrator's change of a confirmed address ...
		"  scheduled_email_utc integer not null default 0,"   // ... that takes effect then (0 = none scheduled)
		"  scheduled_email_by  text    not null default '',"  // ... by this administrator
		"  user_handle         text    not null default '',"   // names the user for passkey authenticators, base64url
		"  passkey_required    integer not null default 0,"    // the password signs in only together with a passkey
		"  passkey_offered     integer not null default 0,"    // a sign-in offered to create a passkey
		"  created_utc         integer not null default 0"
		")",

		// passkeys (WebAuthn credentials). The binary values are base64url.
		"create table if not exists kssod_passkeys ("
		"  credential_id   text    primary key,"
		"  username        text    not null,"
		"  name            text    not null default '',"   // the label the user gave it
		"  public_key      text    not null,"              // the COSE key
		"  sign_count      integer not null default 0,"
		"  user_verified   integer not null default 0,"
		"  backup_eligible integer not null default 0,"
		"  backed_up       integer not null default 0,"
		"  transports      text    not null default '',"   // space separated
		"  format          text    not null default '',"   // of the attestation statement
		"  aaguid          text    not null default '',"   // the make of the authenticator, hex
		"  created_utc     integer not null default 0,"
		"  last_used_utc   integer not null default 0"     // 0 = never signed in with
		")",
		"create index if not exists kssod_passkeys_user on kssod_passkeys(username)",
		// single-use recovery codes (hashed), a fallback for a lost authenticator
		"create table if not exists kssod_backup_codes ("
		"  username  text not null,"
		"  code_hash text not null"
		")",

		// single-use email tokens (hashed) for address verification and password
		// recovery; purpose-dependent expiry, deleted on use
		"create table if not exists kssod_email_tokens ("
		"  token_hash  text    not null,"
		"  username    text    not null,"
		"  purpose     text    not null,"   // 'verify' | 'recovery' | 'revert' | 'setup' | 'totp-reset' | 'passkey-reset' | 'passkey-setup' | 'passkey-admin' | 'email-cancel'
		"  data        text    not null default '',"   // purpose payload (e.g. the prior email for a 'revert' token)
		"  expires_utc integer not null default 0,"
		"  primary key (token_hash)"
		")",

		// the names of deleted accounts. The OIDC subject is the username, so a new
		// account under a deleted name would be the same user for every app that
		// knew the old one - these names stay blocked.
		"create table if not exists kssod_retired_usernames ("
		"  username    text    primary key,"
		"  retired_utc integer not null default 0"
		")",

		// generic key/value settings of the administrators (security policy, alerts)
		"create table if not exists kssod_settings ("
		"  key   text primary key,"
		"  value text not null default ''"
		")",

		"create table if not exists kssod_clients ("
		"  client_id          text    primary key,"
		"  secret_hash        text    not null default '',"
		"  redirect_uris      text    not null default '',"   // newline-separated
		"  postlogout_uris    text    not null default '',"   // newline-separated
		"  scopes             text    not null default '',"   // newline-separated
		"  is_public          integer not null default 0,"
		"  require_assignment integer not null default 0,"     // only assigned users may use this client
		"  force_login        integer not null default 0,"     // re-auth policy: always prompt, never silent SSO
		"  max_auth_age       integer not null default 0,"     // re-auth policy: force fresh login when OP session older than this many seconds (0 = no limit)
		"  access_ttl         integer not null default 0,"     // access token lifetime in seconds (0 = the general one)
		"  auth_level         text    not null default '',"    // what a sign-in has to show, see KSSOdSignIn::GetName() ('' = relaxed)
		"  created_utc        integer not null default 0"
		")",

		// per-client user assignment + RBAC: a row grants <username> access to
		// <client_id> with the given (space-separated) roles. For clients with
		// require_assignment=1, the absence of a row denies access.
		"create table if not exists kssod_assignments ("
		"  username    text    not null,"
		"  client_id   text    not null,"
		"  roles       text    not null default '',"
		"  access      integer not null default 1,"   // 0 = suspended: roles kept but inactive
		"  primary key (username, client_id)"
		")",

		// the set of roles defined for a client (the catalog the admin picks from
		// when assigning users). Deleting a row here also strips the role from
		// every assignment of the client (done in code, see DeleteRole).
		"create table if not exists kssod_roles ("
		"  client_id  text    not null,"
		"  role       text    not null,"
		"  is_default integer not null default 0,"   // at most one per client; auto-granted on access
		"  primary key (client_id, role)"
		")",

		// the refresh tokens (see KSSOdGrantStore): only their SHA-256, so that a
		// copy of this file holds nothing that could be redeemed
		"create table if not exists kssod_refresh_tokens ("
		"  token_hash   text    not null primary key,"
		"  client_id    text    not null,"
		"  scope        text    not null default '',"
		"  subject      text    not null,"
		"  auth_utc     integer not null default 0,"
		"  expires_utc  integer not null default 0,"
		"  family       text    not null default '',"
		"  absolute_utc integer not null default 0,"
		"  amr          text    not null default ''"   // how the user signed in, the names separated by spaces
		")",
		"create index if not exists kssod_refresh_tokens_subject on kssod_refresh_tokens(subject)",
		"create index if not exists kssod_refresh_tokens_family  on kssod_refresh_tokens(family)",

		// rotated refresh tokens: a tombstone until the family would have ended,
		// so that a replay is recognized and ends the whole family
		"create table if not exists kssod_refresh_consumed ("
		"  token_hash text    not null primary key,"
		"  family     text    not null,"
		"  until_utc  integer not null default 0"
		")",

		// the audit trail (see KSSOdAuditStore). ts is ISO 8601 UTC text: it sorts
		// and compares correctly as a string, which keeps the filters simple.
		"create table if not exists kssod_audit ("
		"  id      integer primary key autoincrement,"
		"  ts      text not null,"
		"  event   text not null,"
		"  outcome text not null default '',"
		"  actor   text not null default '',"
		"  subject text not null default '',"
		"  ip      text not null default '',"
		"  ua      text not null default '',"
		"  details text not null default ''"
		")",
		"create index if not exists kssod_audit_ts      on kssod_audit(ts)",
		"create index if not exists kssod_audit_actor   on kssod_audit(actor)",
		"create index if not exists kssod_audit_subject on kssod_audit(subject)",

		// migrations: bring a database created by an older kssod up to date.
		// "create table if not exists" never alters an existing table, so columns
		// added after the first release must be patched in here. These are
		// best-effort (see the loop): they error on a fresh DB where the column
		// already exists, which is expected and ignored.
		"alter table kssod_clients add column require_assignment integer not null default 0",
		"alter table kssod_clients add column force_login integer not null default 0",
		"alter table kssod_clients add column max_auth_age integer not null default 0",
		"alter table kssod_clients add column access_ttl integer not null default 0",
		"alter table kssod_clients add column auth_level text not null default ''",
		"alter table kssod_roles add column is_default integer not null default 0",
		"alter table kssod_assignments add column access integer not null default 1",
		"alter table kssod_users add column totp_secret text not null default ''",
		"alter table kssod_users add column email_verified integer not null default 0",
		"alter table kssod_users add column email_otp integer not null default 0",
		"alter table kssod_users add column pending_email text not null default ''",
		"alter table kssod_email_tokens add column data text not null default ''",
		"alter table kssod_users add column totp_last_step integer not null default 0",
		"alter table kssod_users add column pw_reset_utc integer not null default 0",
		"alter table kssod_users add column scheduled_email text not null default ''",
		"alter table kssod_users add column scheduled_email_utc integer not null default 0",
		"alter table kssod_users add column scheduled_email_by text not null default ''",
		"alter table kssod_users add column user_handle text not null default ''",
		"alter table kssod_users add column passkey_required integer not null default 0",
		"alter table kssod_users add column passkey_offered integer not null default 0",
		"alter table kssod_refresh_tokens add column amr text not null default ''",
	};

	for (const auto sSQL : s_sDDL)
	{
		auto Result = db.ExecSQL(sSQL);
		if (!Result)
		{
			// migration statements are best-effort: an "alter table ... add column"
			// fails on a fresh DB (the column is already in the create) or on a
			// re-run (already migrated) - neither is fatal.
			if (sSQL.starts_with("alter table"))
			{
				continue;
			}
			sError = kFormat("schema init failed: {}: {}", sSQL, Result.Error());
			return false;
		}
	}

	if (bNewRetiredTable)
	{
		// every account deletion the audit trail still knows retires its name, unless
		// the name was given to a new account since - that account keeps it
		auto Result = db.ExecSQL(
			"insert or ignore into kssod_retired_usernames (username, retired_utc) "
			"select subject, coalesce(cast(strftime('%s', ts) as integer), 0) from kssod_audit "
			"where event='admin.user.delete' and outcome='ok' and subject<>'' "
			"and subject not in (select username from kssod_users)");

		if (!Result)
		{
			sError = kFormat("cannot retire the names of deleted accounts: {}", Result.Error());
			return false;
		}
	}

	return true;

} // KSSOdInitDatabase

// =============================================================================
// KSSOdUserStore
// =============================================================================

//-----------------------------------------------------------------------------
bool KSSOdUserStore::VerifyPassword(KStringView sUsername, KStringView sPassword)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);
	if (!db.IsOpen()) return false;

	KString sHash = db.SingleStringQuery("select pw_hash from kssod_users where username=?1", sUsername);

	auto Hasher = PasswordHasher();

	if (sHash.empty())
	{
		// an unknown user takes as long as a wrong password (else the response time
		// tells which user names exist)
		Hasher.SpendValidationTime(sPassword);
		return false;
	}

	KString sNewHash;

	if (!Hasher.ValidatePassword(sPassword, sHash, sNewHash))
	{
		return false;
	}

	if (!sNewHash.empty())
	{
		// the stored hash is one of bcrypt, or of a lower cost: replace it, as long as
		// it is still the one that was checked. The login does not depend on it.
		KSQLite dbWrite(m_sDatabase, KSQLite::Mode::READWRITECREATE);

		if (dbWrite.IsOpen())
		{
			dbWrite.ExecSQL("update kssod_users set pw_hash=?1 where username=?2 and pw_hash=?3", sNewHash, sUsername, sHash);
		}
	}

	return true;

} // VerifyPassword

//-----------------------------------------------------------------------------
bool KSSOdUserStore::GetClaims(KStringView sUsername, KJSON& Claims)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);
	if (!db.IsOpen()) return false;

	auto Query = db.ExecQuery("select name, email from kssod_users where username=?1", sUsername);
	if (!Query.Next()) return false;

	auto& Row = Query.GetRow();
	Claims = {
		{ "preferred_username", sUsername           },
		{ "name",               Row.Col(1).String() },
		{ "email",              Row.Col(2).String() }
	};
	return true;

} // GetClaims

//-----------------------------------------------------------------------------
bool KSSOdUserStore::AddUser(KStringView sUsername, KStringView sName, KStringView sEmail,
                             bool bAdmin, bool bEmailVerified)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return false;

	// the name of a deleted account stays blocked, see kssod_retired_usernames
	if (db.SingleIntQuery("select count(*) from kssod_retired_usernames where username=?1", sUsername) != 0)
	{
		return false;
	}

	// an empty password hash is the invited state: no password matches it
	return static_cast<bool>(db.ExecSQL(
		"insert into kssod_users (username, pw_hash, name, email, is_admin, email_verified, created_utc) "
		"values (?1, '', ?2, ?3, ?4, ?5, ?6)",
		sUsername, sName, sEmail,
		static_cast<int64_t>(bAdmin ? 1 : 0),
		static_cast<int64_t>(bEmailVerified && !sEmail.empty() ? 1 : 0),
		static_cast<int64_t>(KUnixTime::now().to_time_t())));

} // AddUser

//-----------------------------------------------------------------------------
bool KSSOdUserStore::IsInvited(KStringView sUsername)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);
	if (!db.IsOpen()) return false;

	return db.SingleIntQuery("select count(*) from kssod_users where username=?1 and pw_hash=''", sUsername) != 0;

} // IsInvited

//-----------------------------------------------------------------------------
bool KSSOdUserStore::ChangePassword(KStringView sUsername, KStringView sNewPassword)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return false;

	KString sHash = PasswordHasher().GenerateHash(sNewPassword);

	return static_cast<bool>(db.ExecSQL("update kssod_users set pw_hash=?1 where username=?2", sHash, sUsername));

} // ChangePassword

//-----------------------------------------------------------------------------
bool KSSOdUserStore::NotePasswordReset(KStringView sUsername)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return false;

	return static_cast<bool>(db.ExecSQL("update kssod_users set pw_reset_utc=?1 where username=?2",
	                                    static_cast<int64_t>(KUnixTime::now().to_time_t()), sUsername));

} // NotePasswordReset

//-----------------------------------------------------------------------------
KUnixTime KSSOdUserStore::PasswordResetTime(KStringView sUsername)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);
	if (!db.IsOpen()) return KUnixTime{};

	return KUnixTime::from_time_t(db.SingleIntQuery("select pw_reset_utc from kssod_users where username=?1", sUsername));

} // PasswordResetTime

//-----------------------------------------------------------------------------
bool KSSOdUserStore::SetName(KStringView sUsername, KStringView sName)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return false;

	return static_cast<bool>(db.ExecSQL("update kssod_users set name=?1 where username=?2", sName, sUsername));

} // SetName

//-----------------------------------------------------------------------------
bool KSSOdUserStore::DeleteUser(KStringView sUsername)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return false;

	// the name is retired before the account goes, so that there is never a deleted
	// account whose name a new account could take. An invited account never signed
	// in, no app knows its name, and the name stays free.
	if (!db.ExecSQL("insert or ignore into kssod_retired_usernames (username, retired_utc) "
	                "select username, ?2 from kssod_users where username=?1 and pw_hash<>''",
	                sUsername, static_cast<int64_t>(KUnixTime::now().to_time_t())))
	{
		return false;
	}

	// cascade: deleting a user also removes their per-client assignments (and the
	// roles granted there), 2FA backup codes, passkeys and any pending email tokens
	for (KStringView sSQL : { "delete from kssod_assignments  where username=?1",
	                          "delete from kssod_backup_codes where username=?1",
	                          "delete from kssod_passkeys     where username=?1",
	                          "delete from kssod_email_tokens where username=?1",
	                          "delete from kssod_users        where username=?1" })
	{
		db.ExecSQL(sSQL, sUsername);
	}
	return true;

} // DeleteUser

//-----------------------------------------------------------------------------
bool KSSOdUserStore::IsRetired(KStringView sUsername)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);
	if (!db.IsOpen()) return false;

	return db.SingleIntQuery("select count(*) from kssod_retired_usernames where username=?1", sUsername) != 0;

} // IsRetired

//-----------------------------------------------------------------------------
bool KSSOdUserStore::ReleaseUsername(KStringView sUsername)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return false;

	return db.ExecSQL("delete from kssod_retired_usernames where username=?1", sUsername).AffectedRows() > 0;

} // ReleaseUsername

//-----------------------------------------------------------------------------
bool KSSOdUserStore::IsAdmin(KStringView sUsername)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);
	if (!db.IsOpen()) return false;

	return db.SingleIntQuery("select is_admin from kssod_users where username=?1", sUsername) != 0;

} // IsAdmin

//-----------------------------------------------------------------------------
bool KSSOdUserStore::Exists(KStringView sUsername)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);
	if (!db.IsOpen()) return false;

	return db.SingleIntQuery("select 1 from kssod_users where username=?1", sUsername) != 0;

} // Exists

//-----------------------------------------------------------------------------
std::size_t KSSOdUserStore::Count()
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);
	if (!db.IsOpen()) return 0;

	return static_cast<std::size_t>(db.SingleIntQuery("select count(*) from kssod_users"));

} // Count

//-----------------------------------------------------------------------------
bool KSSOdUserStore::SetAdmin(KStringView sUsername, bool bAdmin)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return false;

	return static_cast<bool>(db.ExecSQL("update kssod_users set is_admin=?1 where username=?2",
	                                    static_cast<int64_t>(bAdmin ? 1 : 0), sUsername));

} // SetAdmin

//-----------------------------------------------------------------------------
std::size_t KSSOdUserStore::CountAdmins()
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);
	if (!db.IsOpen()) return 0;

	return static_cast<std::size_t>(db.SingleIntQuery("select count(*) from kssod_users where is_admin<>0"));

} // CountAdmins

//-----------------------------------------------------------------------------
std::vector<KSSOdUserStore::User> KSSOdUserStore::List()
//-----------------------------------------------------------------------------
{
	std::vector<User> Out;

	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);
	if (!db.IsOpen()) return Out;

	for (auto& Row : db.ExecQuery("select username, name, email, is_admin, pw_hash='' from kssod_users order by username asc"))
	{
		User u;
		u.sUsername = Row.Col(1).String();
		u.sName     = Row.Col(2).String();
		u.sEmail    = Row.Col(3).String();
		u.bAdmin    = Row.Col(4).Int64() != 0;
		u.bInvited  = Row.Col(5).Int64() != 0;
		Out.push_back(std::move(u));
	}
	return Out;

} // List

//-----------------------------------------------------------------------------
bool KSSOdUserStore::HasTotp(KStringView sUsername)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);
	if (!db.IsOpen()) return false;

	// what is stored counts, not what can be decrypted: an account whose secret
	// is unreadable keeps asking for its second factor
	return !db.SingleStringQuery("select totp_secret from kssod_users where username=?1", sUsername).empty();

} // HasTotp

//-----------------------------------------------------------------------------
KString KSSOdUserStore::GetTotpSecret(KStringView sUsername)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);
	if (!db.IsOpen()) return KString{};

	return ReadTotpSecret(m_sTotpKey, sUsername,
	                      db.SingleStringQuery("select totp_secret from kssod_users where username=?1", sUsername));

} // GetTotpSecret

//-----------------------------------------------------------------------------
bool KSSOdUserStore::SetTotpSecret(KStringView sUsername, KStringView sSecretBase32)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return false;

	KString sStored(sSecretBase32);

	if (!m_sTotpKey.empty() && !sStored.empty())
	{
		sStored = EncryptTotpSecret(m_sTotpKey, sUsername, sSecretBase32);

		if (sStored.empty())
		{
			// better no second factor than one stored in clear beside the others
			return false;
		}
	}

	return static_cast<bool>(db.ExecSQL("update kssod_users set totp_secret=?1 where username=?2",
	                                    sStored, sUsername));

} // SetTotpSecret

//-----------------------------------------------------------------------------
bool KSSOdUserStore::HasSecretCheck()
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);
	if (!db.IsOpen()) return false;

	return !db.SingleStringQuery("select value from kssod_settings where key=?1", s_sSecretCheckKey).empty();

} // HasSecretCheck

//-----------------------------------------------------------------------------
KSSOdUserStore::SecretState KSSOdUserStore::UseSecret(KStringView sSecret)
//-----------------------------------------------------------------------------
{
	KString sCheck = SecretCheck(sSecret);
	KString sKey   = TotpKey(sSecret);

	if (sSecret.empty() || sCheck.empty() || sKey.empty())
	{
		return SecretState::Failed;
	}

	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return SecretState::Failed;

	KString sStored = db.SingleStringQuery("select value from kssod_settings where key=?1", s_sSecretCheckKey);

	if (sStored.empty())
	{
		if (!db.ExecSQL("insert or replace into kssod_settings (key, value) values (?1, ?2)", s_sSecretCheckKey, sCheck))
		{
			return SecretState::Failed;
		}
	}
	else if (sStored != sCheck)
	{
		return SecretState::Mismatch;
	}

	m_sTotpKey = std::move(sKey);

	return SecretState::Accepted;

} // UseSecret

//-----------------------------------------------------------------------------
bool KSSOdUserStore::EncryptTotpSecrets(std::size_t& iEncrypted)
//-----------------------------------------------------------------------------
{
	iEncrypted = 0;

	std::lock_guard<std::mutex> Lock(m_Mutex);

	if (m_sTotpKey.empty()) return false;

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return false;

	auto Txn = db.BeginTransaction();
	if (!Txn.IsOpen()) return false;

	struct Entry { KString sUsername; KString sStored; };
	std::vector<Entry> Clear;

	for (auto& DBRow : Txn.ExecQuery("select username, totp_secret from kssod_users where totp_secret<>''"))
	{
		Entry E { DBRow.Col(1).String(), DBRow.Col(2).String() };

		if (!E.sStored.starts_with(s_sEncryptedPrefix))
		{
			Clear.push_back(std::move(E));
		}
	}

	for (const auto& E : Clear)
	{
		KString sEncrypted = EncryptTotpSecret(m_sTotpKey, E.sUsername, E.sStored);

		// without Commit() the transaction is rolled back
		if (sEncrypted.empty()) return false;

		if (!Txn.ExecSQL("update kssod_users set totp_secret=?1 where username=?2", sEncrypted, E.sUsername)) return false;
	}

	if (!Txn.Commit()) return false;

	iEncrypted = Clear.size();

	return true;

} // EncryptTotpSecrets

//-----------------------------------------------------------------------------
bool KSSOdUserStore::RemoveEncryption(std::size_t& iDecrypted, std::size_t& iUnreadable)
//-----------------------------------------------------------------------------
{
	iDecrypted  = 0;
	iUnreadable = 0;

	std::lock_guard<std::mutex> Lock(m_Mutex);

	if (m_sTotpKey.empty()) return false;

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return false;

	auto Txn = db.BeginTransaction();
	if (!Txn.IsOpen()) return false;

	struct Entry { KString sUsername; KString sStored; };
	std::vector<Entry> Encrypted;

	for (auto& DBRow : Txn.ExecQuery("select username, totp_secret from kssod_users where totp_secret<>''"))
	{
		Entry E { DBRow.Col(1).String(), DBRow.Col(2).String() };

		if (E.sStored.starts_with(s_sEncryptedPrefix))
		{
			Encrypted.push_back(std::move(E));
		}
	}

	std::size_t iClear    { 0 };
	std::size_t iLeftAsIs { 0 };

	for (const auto& E : Encrypted)
	{
		KString sBase32 = ReadTotpSecret(m_sTotpKey, E.sUsername, E.sStored);

		if (sBase32.empty())
		{
			// encrypted with a secret that was forgotten before
			++iLeftAsIs;
			continue;
		}

		// without Commit() the transaction is rolled back
		if (!Txn.ExecSQL("update kssod_users set totp_secret=?1 where username=?2", sBase32, E.sUsername)) return false;

		++iClear;
	}

	if (!Txn.ExecSQL("delete from kssod_settings where key=?1", s_sSecretCheckKey)) return false;

	if (!Txn.Commit()) return false;

	m_sTotpKey.clear();

	iDecrypted  = iClear;
	iUnreadable = iLeftAsIs;

	return true;

} // RemoveEncryption

//-----------------------------------------------------------------------------
bool KSSOdUserStore::ForgetSecret()
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return false;

	if (!db.ExecSQL("delete from kssod_settings where key=?1", s_sSecretCheckKey)) return false;

	m_sTotpKey.clear();

	return true;

} // ForgetSecret

//-----------------------------------------------------------------------------
std::size_t KSSOdUserStore::CountEncryptedTotp()
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);
	if (!db.IsOpen()) return 0;

	return static_cast<std::size_t>(db.SingleIntQuery("select count(*) from kssod_users where substr(totp_secret, 1, ?1)=?2",
	                                                   static_cast<int64_t>(s_sEncryptedPrefix.size()), s_sEncryptedPrefix));

} // CountEncryptedTotp

//-----------------------------------------------------------------------------
bool KSSOdUserStore::ClearTotp(KStringView sUsername)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return false;

	// disabling 2FA drops the secret AND the now-useless backup codes
	for (KStringView sSQL : { "update kssod_users set totp_secret='' where username=?1",
	                          "delete from kssod_backup_codes        where username=?1" })
	{
		db.ExecSQL(sSQL, sUsername);
	}
	return true;

} // ClearTotp

//-----------------------------------------------------------------------------
bool KSSOdUserStore::AcceptTotpStep(KStringView sUsername, int64_t iStep)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return false;

	// read and update under the store mutex - two logins with the same code
	// cannot both pass
	auto iLast = db.SingleIntQuery("select totp_last_step from kssod_users where username=?1", sUsername);

	if (iStep <= iLast) return false;

	return static_cast<bool>(db.ExecSQL("update kssod_users set totp_last_step=?1 where username=?2",
	                                    iStep, sUsername));

} // AcceptTotpStep

//-----------------------------------------------------------------------------
KString KSSOdUserStore::GetUserHandle(KStringView sUsername)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);

	if (!db.IsOpen())
	{
		return KString{};
	}

	auto sHandle = db.SingleStringQuery("select user_handle from kssod_users where username=?1", sUsername);

	if (sHandle.empty())
	{
		if (db.SingleIntQuery("select count(*) from kssod_users where username=?1", sUsername) == 0)
		{
			return KString{};
		}

		sHandle = KBase64Url::Encode(kGetRandom(32));

		if (!db.ExecSQL("update kssod_users set user_handle=?1 where username=?2", sHandle, sUsername))
		{
			return KString{};
		}
	}

	return KBase64Url::Decode(sHandle);

} // GetUserHandle

//-----------------------------------------------------------------------------
bool KSSOdUserStore::AddPasskey(KStringView sUsername, KStringView sName, const KWebAuthn::Credential& Credential)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);

	if (!db.IsOpen() || Credential.sID.empty())
	{
		return false;
	}

	// the credential ID is the primary key: a second passkey with the same ID fails
	return static_cast<bool>(db.ExecSQL(
		"insert into kssod_passkeys (credential_id, username, name, public_key, sign_count, user_verified, "
		"backup_eligible, backed_up, transports, format, aaguid, created_utc) "
		"select ?1, username, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10, ?11, ?12 from kssod_users where username=?2",
		KBase64Url::Encode(Credential.sID),
		sUsername,
		sName,
		KBase64Url::Encode(Credential.sPublicKey),
		static_cast<int64_t>(Credential.iSignCount),
		static_cast<int64_t>(Credential.bUserVerified),
		static_cast<int64_t>(Credential.bBackupEligible),
		static_cast<int64_t>(Credential.bBackedUp),
		kJoined(Credential.Transports, " "),
		Credential.sAttestationFormat,
		kHex(Credential.sAAGUID),
		static_cast<int64_t>(KUnixTime::now().to_time_t())))
		&& db.SingleIntQuery("select count(*) from kssod_passkeys where credential_id=?1 and username=?2",
		                     KBase64Url::Encode(Credential.sID), sUsername) == 1;

} // AddPasskey

namespace {

//-----------------------------------------------------------------------------
/// a row of the columns that GetPasskey() and ListPasskeys() select
KSSOdUserStore::Passkey PasskeyFromRow(const KSQLite::Row& Row)
//-----------------------------------------------------------------------------
{
	KSSOdUserStore::Passkey Passkey;

	Passkey.Credential.sID                = KBase64Url::Decode(Row.Col(1).String());
	Passkey.sUsername                     = Row.Col(2).String();
	Passkey.sName                         = Row.Col(3).String();
	Passkey.Credential.sPublicKey         = KBase64Url::Decode(Row.Col(4).String());
	Passkey.Credential.iSignCount         = static_cast<uint32_t>(Row.Col(5).Int64());
	Passkey.Credential.bUserVerified      = Row.Col(6).Int64() != 0;
	Passkey.Credential.bBackupEligible    = Row.Col(7).Int64() != 0;
	Passkey.Credential.bBackedUp          = Row.Col(8).Int64() != 0;
	Passkey.Credential.sAttestationFormat = Row.Col(10).String();
	Passkey.Credential.sAAGUID            = kUnHex(Row.Col(11).String());
	Passkey.tCreated                      = KUnixTime::from_time_t(Row.Col(12).Int64());
	Passkey.tLastUsed                     = KUnixTime::from_time_t(Row.Col(13).Int64());
	Passkey.Credential.sUserHandle        = KBase64Url::Decode(Row.Col(14).String());

	auto sTransports = Row.Col(9).String();

	for (auto sTransport : sTransports.Split(" "))
	{
		Passkey.Credential.Transports.push_back(sTransport);
	}

	return Passkey;

} // PasskeyFromRow

constexpr KStringView s_sSelectPasskeys =
	"select p.credential_id, p.username, p.name, p.public_key, p.sign_count, p.user_verified, p.backup_eligible, "
	"p.backed_up, p.transports, p.format, p.aaguid, p.created_utc, p.last_used_utc, u.user_handle "
	"from kssod_passkeys p join kssod_users u on u.username=p.username ";

} // end of anonymous namespace

//-----------------------------------------------------------------------------
bool KSSOdUserStore::GetPasskey(KStringView sCredentialID, Passkey& Out)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);

	if (!db.IsOpen() || sCredentialID.empty())
	{
		return false;
	}

	auto Query = db.ExecQuery(kFormat("{}where p.credential_id=?1", s_sSelectPasskeys), KBase64Url::Encode(sCredentialID));

	if (!Query.Next())
	{
		return false;
	}

	Out = PasskeyFromRow(Query.GetRow());

	return true;

} // GetPasskey

//-----------------------------------------------------------------------------
std::vector<KSSOdUserStore::Passkey> KSSOdUserStore::ListPasskeys(KStringView sUsername)
//-----------------------------------------------------------------------------
{
	std::vector<Passkey> Out;

	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);

	if (!db.IsOpen())
	{
		return Out;
	}

	for (auto& Row : db.ExecQuery(kFormat("{}where p.username=?1 order by p.created_utc asc, p.credential_id asc", s_sSelectPasskeys), sUsername))
	{
		Out.push_back(PasskeyFromRow(Row));
	}

	return Out;

} // ListPasskeys

//-----------------------------------------------------------------------------
bool KSSOdUserStore::UpdatePasskey(const KWebAuthn::Credential& Credential)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);

	if (!db.IsOpen())
	{
		return false;
	}

	// of two sign-ins at the same time the later write does not lower the counter
	return static_cast<bool>(db.ExecSQL(
		"update kssod_passkeys set sign_count=?2, user_verified=?3, backed_up=?4, last_used_utc=?5 "
		"where credential_id=?1 and sign_count<=?2",
		KBase64Url::Encode(Credential.sID),
		static_cast<int64_t>(Credential.iSignCount),
		static_cast<int64_t>(Credential.bUserVerified),
		static_cast<int64_t>(Credential.bBackedUp),
		static_cast<int64_t>(KUnixTime::now().to_time_t())));

} // UpdatePasskey

//-----------------------------------------------------------------------------
bool KSSOdUserStore::DeletePasskey(KStringView sUsername, KStringView sCredentialID)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);

	if (!db.IsOpen())
	{
		return false;
	}

	auto sID = KBase64Url::Encode(sCredentialID);

	if (db.SingleIntQuery("select count(*) from kssod_passkeys where credential_id=?1 and username=?2", sID, sUsername) == 0)
	{
		return false;
	}

	return static_cast<bool>(db.ExecSQL("delete from kssod_passkeys where credential_id=?1 and username=?2", sID, sUsername));

} // DeletePasskey

//-----------------------------------------------------------------------------
bool KSSOdUserStore::IsPasskeyRequired(KStringView sUsername)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);

	if (!db.IsOpen())
	{
		return false;
	}

	return db.SingleIntQuery("select passkey_required from kssod_users where username=?1", sUsername) != 0;

} // IsPasskeyRequired

//-----------------------------------------------------------------------------
bool KSSOdUserStore::SetPasskeyRequired(KStringView sUsername, bool bRequired)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);

	if (!db.IsOpen())
	{
		return false;
	}

	return static_cast<bool>(db.ExecSQL("update kssod_users set passkey_required=?1 where username=?2",
	                                    static_cast<int64_t>(bRequired ? 1 : 0), sUsername));

} // SetPasskeyRequired

//-----------------------------------------------------------------------------
bool KSSOdUserStore::WasPasskeyOffered(KStringView sUsername)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);

	if (!db.IsOpen())
	{
		return true;
	}

	return db.SingleIntQuery("select passkey_offered from kssod_users where username=?1", sUsername) != 0;

} // WasPasskeyOffered

//-----------------------------------------------------------------------------
bool KSSOdUserStore::SetPasskeyOffered(KStringView sUsername)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);

	if (!db.IsOpen())
	{
		return false;
	}

	return static_cast<bool>(db.ExecSQL("update kssod_users set passkey_offered=1 where username=?1", sUsername));

} // SetPasskeyOffered

//-----------------------------------------------------------------------------
bool KSSOdUserStore::CanRequirePasskey(const std::vector<Passkey>& Passkeys)
//-----------------------------------------------------------------------------
{
	if (Passkeys.size() >= 2)
	{
		return true;
	}

	return !Passkeys.empty() && Passkeys.front().Credential.bBackedUp;

} // CanRequirePasskey

//-----------------------------------------------------------------------------
bool KSSOdUserStore::SetBackupCodes(KStringView sUsername, const std::vector<KString>& Hashes)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return false;

	// replace the set: drop the old codes, then insert the new batch
	db.ExecSQL("delete from kssod_backup_codes where username=?1", sUsername);
	for (const auto& sHash : Hashes)
	{
		db.ExecSQL("insert into kssod_backup_codes (username, code_hash) values (?1, ?2)", sUsername, sHash);
	}
	return true;

} // SetBackupCodes

//-----------------------------------------------------------------------------
bool KSSOdUserStore::ConsumeBackupCode(KStringView sUsername, KStringView sCodeHash)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return false;

	// must exist before we delete it: a code is valid exactly once
	if (db.SingleIntQuery("select 1 from kssod_backup_codes where username=?1 and code_hash=?2",
	                      sUsername, sCodeHash) == 0)
	{
		return false;
	}
	db.ExecSQL("delete from kssod_backup_codes where username=?1 and code_hash=?2", sUsername, sCodeHash);
	return true;

} // ConsumeBackupCode

//-----------------------------------------------------------------------------
std::size_t KSSOdUserStore::CountBackupCodes(KStringView sUsername)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);
	if (!db.IsOpen()) return 0;

	return static_cast<std::size_t>(db.SingleIntQuery("select count(*) from kssod_backup_codes where username=?1", sUsername));

} // CountBackupCodes

//-----------------------------------------------------------------------------
KString KSSOdUserStore::GetEmail(KStringView sUsername)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);
	if (!db.IsOpen()) return KString{};

	return db.SingleStringQuery("select email from kssod_users where username=?1", sUsername);

} // GetEmail

//-----------------------------------------------------------------------------
bool KSSOdUserStore::SetEmail(KStringView sUsername, KStringView sEmail)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return false;

	// a changed address is unconfirmed, and email-as-2FA depended on the old one —
	// reset both so the new address must be re-verified before email features apply.
	// A change set this way supersedes a scheduled one.
	return static_cast<bool>(db.ExecSQL("update kssod_users set email=?1, email_verified=0, email_otp=0, "
	                                    "scheduled_email='', scheduled_email_utc=0, scheduled_email_by='' "
	                                    "where username=?2", sEmail, sUsername));

} // SetEmail

//-----------------------------------------------------------------------------
KString KSSOdUserStore::GetPendingEmail(KStringView sUsername)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);
	if (!db.IsOpen()) return KString{};

	return db.SingleStringQuery("select pending_email from kssod_users where username=?1", sUsername);

} // GetPendingEmail

//-----------------------------------------------------------------------------
bool KSSOdUserStore::SetPendingEmail(KStringView sUsername, KStringView sEmail)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return false;

	return static_cast<bool>(db.ExecSQL("update kssod_users set pending_email=?1 where username=?2",
	                                    sEmail, sUsername));

} // SetPendingEmail

//-----------------------------------------------------------------------------
bool KSSOdUserStore::ApplyPendingEmail(KStringView sUsername)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return false;

	// swap the pending address in and mark it verified. email_otp survives: the very
	// link that triggers this proves control of the new address, so email-2FA may
	// keep targeting it. No-op if there is no pending change.
	// The user's own confirmed change supersedes a change an administrator scheduled.
	return static_cast<bool>(db.ExecSQL("update kssod_users set email=pending_email, pending_email='', email_verified=1, "
	                                    "scheduled_email='', scheduled_email_utc=0, scheduled_email_by='' "
	                                    "where username=?1 and pending_email<>''", sUsername));

} // ApplyPendingEmail

//-----------------------------------------------------------------------------
bool KSSOdUserStore::RestoreEmail(KStringView sUsername, KStringView sEmail)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return false;

	// revert: restore the prior (verified) address, drop any pending change, and turn
	// email-2FA off — the attacker controlled the new mailbox in the interim
	// A scheduled change by an administrator goes as well, it may be part of the attack.
	return static_cast<bool>(db.ExecSQL("update kssod_users set email=?1, email_verified=1, pending_email='', email_otp=0, "
	                                    "scheduled_email='', scheduled_email_utc=0, scheduled_email_by='' "
	                                    "where username=?2", sEmail, sUsername));

} // RestoreEmail

//-----------------------------------------------------------------------------
bool KSSOdUserStore::ScheduleEmail(KStringView sUsername, KStringView sEmail, KStringView sBy, KUnixTime tWhen)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return false;

	return static_cast<bool>(db.ExecSQL("update kssod_users set scheduled_email=?1, scheduled_email_utc=?2, "
	                                    "scheduled_email_by=?3 where username=?4",
	                                    sEmail, static_cast<int64_t>(tWhen.to_time_t()), sBy, sUsername));

} // ScheduleEmail

//-----------------------------------------------------------------------------
KSSOdUserStore::ScheduledEmail KSSOdUserStore::GetScheduledEmail(KStringView sUsername)
//-----------------------------------------------------------------------------
{
	ScheduledEmail Out;

	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);
	if (!db.IsOpen()) return Out;

	auto Query = db.ExecQuery("select scheduled_email, scheduled_email_utc, scheduled_email_by from kssod_users "
	                          "where username=?1 and scheduled_email_utc>0", sUsername);
	if (Query.Next())
	{
		auto& Row  = Query.GetRow();
		Out.bSet   = true;
		Out.sEmail = Row.Col(1).String();
		Out.tWhen  = KUnixTime::from_time_t(Row.Col(2).Int64());
		Out.sBy    = Row.Col(3).String();
	}
	return Out;

} // GetScheduledEmail

//-----------------------------------------------------------------------------
bool KSSOdUserStore::CancelScheduledEmail(KStringView sUsername)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return false;

	db.ExecSQL("delete from kssod_email_tokens where username=?1 and purpose='email-cancel'", sUsername);

	return db.ExecSQL("update kssod_users set scheduled_email='', scheduled_email_utc=0, scheduled_email_by='' "
	                  "where username=?1 and scheduled_email_utc>0", sUsername).AffectedRows() > 0;

} // CancelScheduledEmail

//-----------------------------------------------------------------------------
std::vector<KSSOdUserStore::AppliedEmail> KSSOdUserStore::ApplyDueEmailChanges(KUnixTime tNow)
//-----------------------------------------------------------------------------
{
	std::vector<AppliedEmail> Applied;

	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return Applied;

	const auto iNow = static_cast<int64_t>(tNow.to_time_t());

	for (auto& Row : db.ExecQuery("select username, email, scheduled_email, scheduled_email_by from kssod_users "
	                              "where scheduled_email_utc>0 and scheduled_email_utc<=?1", iNow))
	{
		AppliedEmail A;
		A.sUsername = Row.Col(1).String();
		A.sFrom     = Row.Col(2).String();
		A.sTo       = Row.Col(3).String();
		A.sBy       = Row.Col(4).String();
		Applied.push_back(std::move(A));
	}

	for (const auto& A : Applied)
	{
		// Nobody cancelled from the old address during the waiting period, so the new
		// address counts as confirmed, and email codes keep going to it. A removed
		// address leaves no second factor by email.
		db.ExecSQL("update kssod_users set email=scheduled_email, email_verified=(scheduled_email<>''), "
		           "email_otp=(email_otp<>0 and scheduled_email<>''), pending_email='', "
		           "scheduled_email='', scheduled_email_utc=0, scheduled_email_by='' "
		           "where username=?1 and scheduled_email_utc>0 and scheduled_email_utc<=?2", A.sUsername, iNow);
		db.ExecSQL("delete from kssod_email_tokens where username=?1 and purpose='email-cancel'", A.sUsername);
	}

	return Applied;

} // ApplyDueEmailChanges

//-----------------------------------------------------------------------------
KString KSSOdUserStore::FindByEmail(KStringView sEmail)
//-----------------------------------------------------------------------------
{
	if (sEmail.empty()) return KString{}; // never match users without an address

	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);
	if (!db.IsOpen()) return KString{};

	// case-insensitive: addresses are compared without regard to letter case
	return db.SingleStringQuery("select username from kssod_users where lower(email)=lower(?1)", sEmail);

} // FindByEmail

//-----------------------------------------------------------------------------
bool KSSOdUserStore::IsEmailVerified(KStringView sUsername)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);
	if (!db.IsOpen()) return false;

	return db.SingleIntQuery("select email_verified from kssod_users where username=?1", sUsername) != 0;

} // IsEmailVerified

//-----------------------------------------------------------------------------
bool KSSOdUserStore::SetEmailVerified(KStringView sUsername, bool bVerified)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return false;

	return static_cast<bool>(db.ExecSQL("update kssod_users set email_verified=?1 where username=?2",
	                                    static_cast<int64_t>(bVerified ? 1 : 0), sUsername));

} // SetEmailVerified

//-----------------------------------------------------------------------------
bool KSSOdUserStore::HasEmailOtp(KStringView sUsername)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);
	if (!db.IsOpen()) return false;

	return db.SingleIntQuery("select email_otp from kssod_users where username=?1", sUsername) != 0;

} // HasEmailOtp

//-----------------------------------------------------------------------------
bool KSSOdUserStore::SetEmailOtp(KStringView sUsername, bool bEnabled)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return false;

	return static_cast<bool>(db.ExecSQL("update kssod_users set email_otp=?1 where username=?2",
	                                    static_cast<int64_t>(bEnabled ? 1 : 0), sUsername));

} // SetEmailOtp

//-----------------------------------------------------------------------------
KString KSSOdUserStore::CreateEmailToken(KStringView sUsername, KStringView sPurpose, KStringView sData, KDuration TTL)
//-----------------------------------------------------------------------------
{
	// recovery links are short-lived; verification links may sit in an inbox longer;
	// a revert link (the security net) gets the longest window.
	// we do not use the std::chrono namespace here because pre-C++17 did not
	// know std::chrono::days() - but dekaf2::chrono does.
	KDuration iTTL = !TTL.IsZero()                 ? TTL
	               : (sPurpose == "recovery")      ? chrono::hours(1)
	               : (sPurpose == "totp-reset")    ? chrono::hours(1)
	               : (sPurpose == "passkey-reset") ? chrono::hours(1)
	               : (sPurpose == "passkey-setup") ? chrono::hours(1)
	               : (sPurpose == "revert")        ? chrono::days(7)
	               : (sPurpose == "setup")         ? chrono::days(7)
	               :                                 chrono::days(1);

	// the plaintext goes only into the emailed link; we keep just its hash
	KString sToken = KSHA256(kGetRandom(32)).HexDigest();
	KString sHash  = KSHA256(sToken).HexDigest();

	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return KString{};

	// at most one live token per user+purpose: drop any earlier one first
	db.ExecSQL("delete from kssod_email_tokens where username=?1 and purpose=?2", sUsername, sPurpose);

	return db.ExecSQL("insert into kssod_email_tokens (token_hash, username, purpose, data, expires_utc) "
	                  "values (?1, ?2, ?3, ?4, ?5)",
	                  sHash, sUsername, sPurpose, sData,
	                  static_cast<int64_t>((KUnixTime::now() + iTTL).to_time_t())) ? sToken : KString{};

} // CreateEmailToken

//-----------------------------------------------------------------------------
KString KSSOdUserStore::ConsumeEmailToken(KStringView sToken, KStringView sPurpose, KString* pData)
//-----------------------------------------------------------------------------
{
	if (sToken.empty()) return KString{};

	KString sHash = KSHA256(sToken).HexDigest();

	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return KString{};

	KString sUsername;
	KString sData;
	int64_t iExpires = 0;
	{
		auto Query = db.ExecQuery("select username, data, expires_utc from kssod_email_tokens "
		                          "where token_hash=?1 and purpose=?2", sHash, sPurpose);
		if (!Query.Next()) return KString{};
		auto& Row = Query.GetRow();
		sUsername = Row.Col(1).String();
		sData     = Row.Col(2).String();
		iExpires  = Row.Col(3).Int64();
	}

	// single-use: the row is gone whether or not it had expired
	db.ExecSQL("delete from kssod_email_tokens where token_hash=?1", sHash);

	if (KUnixTime::now().to_time_t() > iExpires) return KString{}; // expired
	if (pData) *pData = std::move(sData);
	return sUsername;

} // ConsumeEmailToken

//-----------------------------------------------------------------------------
KString KSSOdUserStore::LookupEmailToken(KStringView sToken, KStringView sPurpose, KString* pData)
//-----------------------------------------------------------------------------
{
	if (sToken.empty()) return KString{};

	KString sHash = KSHA256(sToken).HexDigest();

	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);
	if (!db.IsOpen()) return KString{};

	auto Query = db.ExecQuery("select username, data from kssod_email_tokens "
	                          "where token_hash=?1 and purpose=?2 and expires_utc>=?3",
	                          sHash, sPurpose, static_cast<int64_t>(KUnixTime::now().to_time_t()));
	if (!Query.Next()) return KString{};

	auto& Row = Query.GetRow();
	if (pData) *pData = Row.Col(2).String();
	return Row.Col(1).String();

} // LookupEmailToken

//-----------------------------------------------------------------------------
bool KSSOdUserStore::DropEmailTokens(KStringView sUsername, KStringView sPurpose)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return false;

	return static_cast<bool>(db.ExecSQL("delete from kssod_email_tokens where username=?1 and purpose=?2",
	                                    sUsername, sPurpose));

} // DropEmailTokens

//-----------------------------------------------------------------------------
bool KSSOdUserStore::AuthorizeClientAccess(KStringView sUsername, KStringView sClientID, KJSON& jClientClaims)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);
	if (!db.IsOpen()) return false;

	// a deleted account has no access, also where one of its login sessions or
	// refresh tokens outlived the deletion
	if (db.SingleIntQuery("select count(*) from kssod_users where username=?1", sUsername) == 0)
	{
		return false;
	}

	// does this client require explicit assignment?
	bool bRequireAssignment = db.SingleIntQuery("select require_assignment from kssod_clients where client_id=?1",
	                                            sClientID) != 0;

	// is there an ACTIVE assignment row (access=1), and what roles? A suspended
	// row (access=0) keeps its roles but counts as no assignment.
	bool    bActive = false;
	KString sRoles;
	{
		auto Query = db.ExecQuery("select roles, access from kssod_assignments where username=?1 and client_id=?2",
		                          sUsername, sClientID);
		if (Query.Next())
		{
			auto& Row = Query.GetRow();
			if (Row.Col(2).Int64() != 0) { bActive = true; sRoles = Row.Col(1).String(); }
		}
	}

	if (bRequireAssignment && !bActive)
	{
		return false; // restricted client, no active assignment -> deny
	}

	// allowed; expose roles ONLY for an active assignment (a suspended user, or a
	// user with no row on an open client, gets access but no roles in the token)
	std::vector<KString> Roles = sRoles.Split<std::vector<KString>>(' ');
	if (!Roles.empty())
	{
		KJSON jRoles = KJSON::array();
		for (const auto& sRole : Roles) jRoles.push_back(sRole);
		jClientClaims = { { "roles", std::move(jRoles) } };
	}
	return true;

} // AuthorizeClientAccess

//-----------------------------------------------------------------------------
bool KSSOdUserStore::AcceptAuthentication(KStringView sUsername, KStringView sClientID, const std::vector<KString>& Methods)
//-----------------------------------------------------------------------------
{
	// a session from before the sign-in methods were kept has none, or other
	// names: the user signs in again, so that every id_token says how
	return KSSOdSignIn::IsSignIn(Methods) && GetMissing(sUsername, sClientID, Methods) == KSSOdSignIn::Nothing;

} // AcceptAuthentication

//-----------------------------------------------------------------------------
KSSOdSignIn::Level KSSOdUserStore::GetSignInLevel(KStringView sClientID)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);

	if (!db.IsOpen())
	{
		// without the level, the highest one
		return KSSOdSignIn::High;
	}

	return ReadSignInLevel(db, sClientID);

} // GetSignInLevel

//-----------------------------------------------------------------------------
KSSOdSignIn::Missing KSSOdUserStore::GetMissing(KStringView sUsername, KStringView sClientID, const std::vector<KString>& Methods,
                                                bool bWithPassword)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);

	if (!db.IsOpen())
	{
		// without the level, no sign-in is enough
		return KSSOdSignIn::Password;
	}

	auto Asked = ReadSignInLevel(db, sClientID);

	if (bWithPassword && Asked == KSSOdSignIn::Relaxed
	    && db.SingleIntQuery("select passkey_required from kssod_users where username=?1", sUsername) != 0)
	{
		Asked = KSSOdSignIn::PasskeyLight;
	}

	bool bHasPasskey = db.SingleIntQuery("select count(*) from kssod_passkeys where username=?1", sUsername) != 0;

	return KSSOdSignIn::GetMissing(Asked, bHasPasskey, Methods);

} // GetMissing

//-----------------------------------------------------------------------------
std::vector<KString> KSSOdUserStore::ListRoles(KStringView sClientID)
//-----------------------------------------------------------------------------
{
	std::vector<KString> Out;

	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);
	if (!db.IsOpen()) return Out;

	for (auto& Row : db.ExecQuery("select role from kssod_roles where client_id=?1 order by role asc", sClientID))
	{
		Out.push_back(Row.Col(1).String());
	}
	return Out;

} // ListRoles

//-----------------------------------------------------------------------------
bool KSSOdUserStore::AddRole(KStringView sClientID, KStringView sRole)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return false;

	return static_cast<bool>(db.ExecSQL("insert or ignore into kssod_roles (client_id, role) values (?1, ?2)",
	                                    sClientID, sRole));

} // AddRole

//-----------------------------------------------------------------------------
bool KSSOdUserStore::DeleteRole(KStringView sClientID, KStringView sRole)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return false;

	// 1) collect the assignments that grant this role (read fully before writing)
	std::vector<std::pair<KString, KString>> Rewrites; // username -> new role string
	{
		for (auto& Row : db.ExecQuery("select username, roles from kssod_assignments where client_id=?1", sClientID))
		{
			KString sUser = Row.Col(1).String();
			std::vector<KString> Roles = Row.Col(2).String().Split<std::vector<KString>>(' ');
			std::vector<KString> Kept;
			for (const auto& r : Roles) { if (r != sRole) Kept.push_back(r); }
			if (Kept.size() != Roles.size())
			{
				KString sKept; sKept.Join(Kept, " ");
				Rewrites.emplace_back(std::move(sUser), std::move(sKept));
			}
		}
	}

	// 2) strip the role from those assignments
	for (const auto& Rewrite : Rewrites)
	{
		db.ExecSQL("update kssod_assignments set roles=?1 where username=?2 and client_id=?3",
		           Rewrite.second, Rewrite.first, sClientID);
	}

	// 3) remove from the catalog
	return static_cast<bool>(db.ExecSQL("delete from kssod_roles where client_id=?1 and role=?2", sClientID, sRole));

} // DeleteRole

//-----------------------------------------------------------------------------
bool KSSOdUserStore::GrantRoles(KStringView sUsername, KStringView sClientID, const std::vector<KString>& Roles)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return false;

	// read the user's current roles for this client (if any)
	std::vector<KString> Merged;
	{
		auto Query = db.ExecQuery("select roles from kssod_assignments where username=?1 and client_id=?2",
		                          sUsername, sClientID);
		if (Query.Next()) Merged = Query.GetRow().Col(1).String().Split<std::vector<KString>>(' ');
	}

	// union in the newly granted roles
	for (const auto& sRole : Roles)
	{
		if (std::find(Merged.begin(), Merged.end(), sRole) == Merged.end()) Merged.push_back(sRole);
	}

	// access without any explicit role gets the client's default role, if set
	if (Merged.empty())
	{
		KString sDefault = DefaultRoleOn(db, sClientID);
		if (!sDefault.empty()) Merged.push_back(std::move(sDefault));
	}

	KString sRoles; sRoles.Join(Merged, " ");
	// granting always (re)activates access
	return static_cast<bool>(db.ExecSQL("insert or replace into kssod_assignments (username, client_id, roles, access) values (?1, ?2, ?3, 1)",
	                                    sUsername, sClientID, sRoles));

} // GrantRoles

//-----------------------------------------------------------------------------
bool KSSOdUserStore::Upsert(KStringView sUsername, KStringView sClientID, bool bAccess, const std::vector<KString>& Roles)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return false;

	// no access AND no roles -> there is nothing left to remember, so drop the
	// association entirely (symmetric to granting access, which creates it).
	// A SUSPENDED row is only kept when it still carries roles to restore later.
	if (!bAccess && Roles.empty())
	{
		return static_cast<bool>(db.ExecSQL("delete from kssod_assignments where username=?1 and client_id=?2",
		                                    sUsername, sClientID));
	}

	std::vector<KString> Final = Roles;
	// only an ACTIVE membership with no explicit role gets the default role
	if (bAccess && Final.empty())
	{
		KString sDefault = DefaultRoleOn(db, sClientID);
		if (!sDefault.empty()) Final.push_back(std::move(sDefault));
	}

	KString sRoles; sRoles.Join(Final, " ");
	return static_cast<bool>(db.ExecSQL("insert or replace into kssod_assignments (username, client_id, roles, access) values (?1, ?2, ?3, ?4)",
	                                    sUsername, sClientID, sRoles, static_cast<int64_t>(bAccess ? 1 : 0)));

} // Upsert

//-----------------------------------------------------------------------------
KString KSSOdUserStore::DefaultRole(KStringView sClientID)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);
	if (!db.IsOpen()) return {};

	return DefaultRoleOn(db, sClientID);

} // DefaultRole

//-----------------------------------------------------------------------------
bool KSSOdUserStore::SetDefaultRole(KStringView sClientID, KStringView sRole)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return false;

	// clear the current default for this client...
	db.ExecSQL("update kssod_roles set is_default=0 where client_id=?1", sClientID);

	// ...and set the new one (empty sRole just clears it)
	if (!sRole.empty())
	{
		return static_cast<bool>(db.ExecSQL("update kssod_roles set is_default=1 where client_id=?1 and role=?2",
		                                    sClientID, sRole));
	}
	return true;

} // SetDefaultRole

//-----------------------------------------------------------------------------
std::vector<KSSOdUserStore::GlobalAssignment> KSSOdUserStore::ListAllAssignments()
//-----------------------------------------------------------------------------
{
	std::vector<GlobalAssignment> Out;

	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);
	if (!db.IsOpen()) return Out;

	for (auto& Row : db.ExecQuery("select username, client_id, roles, access from kssod_assignments"))
	{
		GlobalAssignment a;
		a.sUsername = Row.Col(1).String();
		a.sClientID = Row.Col(2).String();
		a.sRoles    = Row.Col(3).String();
		a.bAccess   = Row.Col(4).Int64() != 0;
		Out.push_back(std::move(a));
	}
	return Out;

} // ListAllAssignments

//-----------------------------------------------------------------------------
std::vector<KSSOdUserStore::Assignment> KSSOdUserStore::ListAssignments(KStringView sClientID)
//-----------------------------------------------------------------------------
{
	std::vector<Assignment> Out;

	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);
	if (!db.IsOpen()) return Out;

	for (auto& Row : db.ExecQuery("select username, roles, access from kssod_assignments where client_id=?1 order by username asc",
	                              sClientID))
	{
		Assignment a;
		a.sUsername = Row.Col(1).String();
		a.sRoles    = Row.Col(2).String();
		a.bAccess   = Row.Col(3).Int64() != 0;
		Out.push_back(std::move(a));
	}
	return Out;

} // ListAssignments

// =============================================================================
// KSSOdGrantStore
// =============================================================================

namespace {

/// what is stored of a refresh token
KString RefreshTokenHash(KStringView sToken)
{
	return KSHA256(sToken).HexDigest();
}

/// expired grants are removed this far apart at most
constexpr KDuration s_PurgeInterval = chrono::hours(1);

} // end of anonymous namespace

//-----------------------------------------------------------------------------
bool KSSOdGrantStore::SaveCode(const Code& Rec)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	PurgeIfDue(KUnixTime::now());
	m_Codes[Rec.sCode] = Rec;
	return true;

} // SaveCode

//-----------------------------------------------------------------------------
bool KSSOdGrantStore::TakeCode(KStringView sCode, Code& Out)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	auto it = m_Codes.find(sCode);
	if (it == m_Codes.end()) return false;

	Out = std::move(it->second);
	m_Codes.erase(it);
	return true;

} // TakeCode

//-----------------------------------------------------------------------------
bool KSSOdGrantStore::SaveRefresh(const Refresh& Rec)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return false;

	return static_cast<bool>(db.ExecSQL(
		"insert or replace into kssod_refresh_tokens (token_hash, client_id, scope, subject, auth_utc, expires_utc, family, absolute_utc, amr) "
		"values (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9)",
		RefreshTokenHash(Rec.sToken),
		Rec.sClientID,
		Rec.sScope,
		Rec.sSubject,
		static_cast<int64_t>(Rec.tAuthTime.to_time_t()),
		static_cast<int64_t>(Rec.tExpiry.to_time_t()),
		Rec.sFamily,
		static_cast<int64_t>(Rec.tAbsoluteExpiry.to_time_t()),
		kJoined(Rec.Methods, " ")));

} // SaveRefresh

//-----------------------------------------------------------------------------
bool KSSOdGrantStore::TakeRefresh(KStringView sToken, Refresh& Out)
//-----------------------------------------------------------------------------
{
	if (sToken.empty()) return false;

	KString sHash = RefreshTokenHash(sToken);

	// fetch and remove under the mutex, and in one transaction: a token is
	// redeemed once, whoever else presents it at the same moment finds nothing
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return false;

	auto Txn = db.BeginTransaction();

	{
		auto Query = Txn.ExecQuery("select client_id, scope, subject, auth_utc, expires_utc, family, absolute_utc, amr "
		                           "from kssod_refresh_tokens where token_hash=?1", sHash);
		if (!Query.Next()) return false;

		auto& Row = Query.GetRow();
		Out.sToken          = sToken;
		Out.sClientID       = Row.Col(1).String();
		Out.sScope          = Row.Col(2).String();
		Out.sSubject        = Row.Col(3).String();
		Out.tAuthTime       = KUnixTime::from_time_t(Row.Col(4).Int64());
		Out.tExpiry         = KUnixTime::from_time_t(Row.Col(5).Int64());
		Out.sFamily         = Row.Col(6).String();
		Out.tAbsoluteExpiry = KUnixTime::from_time_t(Row.Col(7).Int64());

		KString sMethods    = Row.Col(8).String();

		Out.Methods.clear();

		for (auto sMethod : sMethods.Split(' '))
		{
			Out.Methods.push_back(sMethod);
		}
	}

	if (Txn.ExecSQL("delete from kssod_refresh_tokens where token_hash=?1", sHash).AffectedRows() != 1) return false;

	// A token from before the sign-in methods were kept is used up like any other,
	// but not accepted: its id_token could not say how the user signed in. The user
	// signs in again.
	return Txn.Commit() && KSSOdSignIn::IsSignIn(Out.Methods);

} // TakeRefresh

//-----------------------------------------------------------------------------
void KSSOdGrantStore::PurgeLocked(KUnixTime tNow)
//-----------------------------------------------------------------------------
{
	for (auto it = m_Codes.begin(); it != m_Codes.end(); )
	{
		it = (tNow >= it->second.tExpiry) ? m_Codes.erase(it) : std::next(it);
	}

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return;

	auto iNow = static_cast<int64_t>(tNow.to_time_t());

	db.ExecSQL("delete from kssod_refresh_tokens   where expires_utc <= ?1", iNow);
	db.ExecSQL("delete from kssod_refresh_consumed where until_utc   <= ?1", iNow);

	m_tNextPurge = tNow + s_PurgeInterval;

} // PurgeLocked

//-----------------------------------------------------------------------------
void KSSOdGrantStore::PurgeIfDue(KUnixTime tNow)
//-----------------------------------------------------------------------------
{
	if (tNow >= m_tNextPurge) PurgeLocked(tNow);

} // PurgeIfDue

//-----------------------------------------------------------------------------
void KSSOdGrantStore::PurgeExpired(KUnixTime tNow)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	PurgeLocked(tNow);

} // PurgeExpired

//-----------------------------------------------------------------------------
void KSSOdGrantStore::RevokeSubject(KStringView sSubject)
//-----------------------------------------------------------------------------
{
	{
		std::lock_guard<std::mutex> Lock(m_Mutex);

		for (auto it = m_Codes.begin(); it != m_Codes.end(); )
		{
			it = (it->second.sSubject == sSubject) ? m_Codes.erase(it) : std::next(it);
		}
	}

	RevokeRefreshTokensOf(sSubject);

} // RevokeSubject

//-----------------------------------------------------------------------------
void KSSOdGrantStore::RevokeSubjectForClient(KStringView sSubject, KStringView sClientID)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	for (auto it = m_Codes.begin(); it != m_Codes.end(); )
	{
		it = (it->second.sSubject == sSubject && it->second.sClientID == sClientID) ? m_Codes.erase(it) : std::next(it);
	}

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return;

	db.ExecSQL("delete from kssod_refresh_tokens where subject=?1 and client_id=?2", sSubject, sClientID);

} // RevokeSubjectForClient

//-----------------------------------------------------------------------------
bool KSSOdGrantStore::RememberConsumedRefresh(KStringView sToken, KStringView sFamily, KUnixTime tUntil)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return false;

	return static_cast<bool>(db.ExecSQL(
		"insert or replace into kssod_refresh_consumed (token_hash, family, until_utc) values (?1, ?2, ?3)",
		RefreshTokenHash(sToken), sFamily, static_cast<int64_t>(tUntil.to_time_t())));

} // RememberConsumedRefresh

//-----------------------------------------------------------------------------
bool KSSOdGrantStore::WasConsumedRefresh(KStringView sToken, KString& sFamilyOut)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);
	if (!db.IsOpen()) return false;

	auto Query = db.ExecQuery("select family from kssod_refresh_consumed where token_hash=?1", RefreshTokenHash(sToken));
	if (!Query.Next()) return false;

	sFamilyOut = Query.GetRow().Col(1).String();
	return true;

} // WasConsumedRefresh

//-----------------------------------------------------------------------------
void KSSOdGrantStore::RevokeRefreshFamily(KStringView sFamily)
//-----------------------------------------------------------------------------
{
	// tokens from before the family existed have none - an empty family must not
	// end them all
	if (sFamily.empty()) return;

	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return;

	db.ExecSQL("delete from kssod_refresh_tokens where family=?1", sFamily);

} // RevokeRefreshFamily

//-----------------------------------------------------------------------------
std::size_t KSSOdGrantStore::RevokeRefreshTokensOf(KStringView sSubject)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return 0;

	return db.ExecSQL("delete from kssod_refresh_tokens where subject=?1", sSubject).AffectedRows();

} // RevokeRefreshTokensOf

//-----------------------------------------------------------------------------
std::size_t KSSOdGrantStore::RevokeAllRefreshTokens()
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return 0;

	return db.ExecSQL("delete from kssod_refresh_tokens").AffectedRows();

} // RevokeAllRefreshTokens

//-----------------------------------------------------------------------------
std::vector<KString> KSSOdGrantStore::FindSubjects(KStringView sName)
//-----------------------------------------------------------------------------
{
	std::vector<KString> Subjects;

	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);
	if (!db.IsOpen()) return Subjects;

	// compared here and not in SQL: lower() of sqlite folds ASCII only
	KString sLowerName = sName.ToLower();

	for (auto& Row : db.ExecQuery("select distinct subject from kssod_refresh_tokens order by subject"))
	{
		KString sSubject = Row.Col(1).String();

		if (sSubject.ToLower() == sLowerName)
		{
			Subjects.push_back(std::move(sSubject));
		}
	}

	return Subjects;

} // FindSubjects

//-----------------------------------------------------------------------------
std::size_t KSSOdGrantStore::CountRefreshTokens()
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);
	if (!db.IsOpen()) return 0;

	return static_cast<std::size_t>(db.SingleIntQuery("select count(*) from kssod_refresh_tokens"));

} // CountRefreshTokens

// =============================================================================
// KSSOdClientStore
// =============================================================================

//-----------------------------------------------------------------------------
bool KSSOdClientStore::Lookup(KStringView sClientID, Client& Out)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);
	if (!db.IsOpen()) return false;

	auto Query = db.ExecQuery(
		"select client_id, secret_hash, redirect_uris, postlogout_uris, scopes, is_public, force_login, max_auth_age, access_ttl "
		"from kssod_clients where client_id=?1", sClientID);
	if (!Query.Next()) return false;

	auto& Row = Query.GetRow();
	Out.sClientID              = Row.Col(1).String();
	Out.sClientSecretHash      = Row.Col(2).String();
	Out.RedirectURIs           = Row.Col(3).String().Split<std::vector<KString>>('\n');
	Out.PostLogoutRedirectURIs = Row.Col(4).String().Split<std::vector<KString>>('\n');
	Out.Scopes                 = Row.Col(5).String().Split<std::vector<KString>>('\n');
	Out.bPublic                = Row.Col(6).Int64() != 0;
	Out.bForceLogin            = Row.Col(7).Int64() != 0;
	Out.MaxAuthAge             = KDuration(chrono::seconds(Row.Col(8).Int64())); // stored as seconds
	Out.AccessTTL              = KDuration(chrono::seconds(Row.Col(9).Int64()));
	return true;

} // Lookup

//-----------------------------------------------------------------------------
bool KSSOdClientStore::AddClient(const Client& Client, bool bRequireAssignment, KSSOdSignIn::Level SignInLevel)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return false;

	KString sRedirect;   sRedirect.Join(Client.RedirectURIs, "\n");
	KString sPostLogout; sPostLogout.Join(Client.PostLogoutRedirectURIs, "\n");
	KString sScopes;     sScopes.Join(Client.Scopes, "\n");

	return static_cast<bool>(db.ExecSQL(
		"insert into kssod_clients (client_id, secret_hash, redirect_uris, postlogout_uris, scopes, is_public, require_assignment, force_login, max_auth_age, access_ttl, created_utc, auth_level) "
		"values (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10, ?11, ?12)",
		Client.sClientID,
		Client.sClientSecretHash,
		sRedirect,
		sPostLogout,
		sScopes,
		static_cast<int64_t>(Client.bPublic ? 1 : 0),
		static_cast<int64_t>(bRequireAssignment ? 1 : 0),
		static_cast<int64_t>(Client.bForceLogin ? 1 : 0),
		static_cast<int64_t>(Client.MaxAuthAge.seconds().count()), // KDuration -> seconds at the SQLite boundary
		static_cast<int64_t>(Client.AccessTTL.seconds().count()),
		static_cast<int64_t>(KUnixTime::now().to_time_t()),
		KSSOdSignIn::GetName(SignInLevel)));

} // AddClient

//-----------------------------------------------------------------------------
bool KSSOdClientStore::UpdateClient(const Client& Client, bool bRequireAssignment, bool bUpdateSecret,
                                    KSSOdSignIn::Level SignInLevel)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return false;

	KString sRedirect;   sRedirect.Join(Client.RedirectURIs, "\n");
	KString sPostLogout; sPostLogout.Join(Client.PostLogoutRedirectURIs, "\n");
	KString sScopes;     sScopes.Join(Client.Scopes, "\n");

	// two variants: keep the existing secret, or replace it. client_id is the key.
	if (bUpdateSecret)
	{
		return static_cast<bool>(db.ExecSQL(
			"update kssod_clients set secret_hash=?2, redirect_uris=?3, postlogout_uris=?4, "
			"scopes=?5, is_public=?6, require_assignment=?7, force_login=?8, max_auth_age=?9, access_ttl=?10, auth_level=?11 where client_id=?1",
			Client.sClientID,
			Client.sClientSecretHash,
			sRedirect,
			sPostLogout,
			sScopes,
			static_cast<int64_t>(Client.bPublic ? 1 : 0),
			static_cast<int64_t>(bRequireAssignment ? 1 : 0),
			static_cast<int64_t>(Client.bForceLogin ? 1 : 0),
			static_cast<int64_t>(Client.MaxAuthAge.seconds().count()),
			static_cast<int64_t>(Client.AccessTTL.seconds().count()),
			KSSOdSignIn::GetName(SignInLevel)));
	}

	return static_cast<bool>(db.ExecSQL(
		"update kssod_clients set redirect_uris=?2, postlogout_uris=?3, scopes=?4, "
		"is_public=?5, require_assignment=?6, force_login=?7, max_auth_age=?8, access_ttl=?9, auth_level=?10 where client_id=?1",
		Client.sClientID,
		sRedirect,
		sPostLogout,
		sScopes,
		static_cast<int64_t>(Client.bPublic ? 1 : 0),
		static_cast<int64_t>(bRequireAssignment ? 1 : 0),
		static_cast<int64_t>(Client.bForceLogin ? 1 : 0),
		static_cast<int64_t>(Client.MaxAuthAge.seconds().count()),
		static_cast<int64_t>(Client.AccessTTL.seconds().count()),
		KSSOdSignIn::GetName(SignInLevel)));

} // UpdateClient

//-----------------------------------------------------------------------------
bool KSSOdClientStore::LookupInfo(KStringView sClientID, ClientInfo& Out)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);
	if (!db.IsOpen()) return false;

	auto Query = db.ExecQuery(
		"select client_id, secret_hash, redirect_uris, postlogout_uris, scopes, is_public, require_assignment, force_login, max_auth_age, access_ttl, auth_level "
		"from kssod_clients where client_id=?1", sClientID);
	if (!Query.Next()) return false;

	auto& Row = Query.GetRow();
	Out.Client.sClientID              = Row.Col(1).String();
	Out.Client.sClientSecretHash      = Row.Col(2).String();
	Out.Client.RedirectURIs           = Row.Col(3).String().Split<std::vector<KString>>('\n');
	Out.Client.PostLogoutRedirectURIs = Row.Col(4).String().Split<std::vector<KString>>('\n');
	Out.Client.Scopes                 = Row.Col(5).String().Split<std::vector<KString>>('\n');
	Out.Client.bPublic                = Row.Col(6).Int64() != 0;
	Out.bRequireAssignment            = Row.Col(7).Int64() != 0;
	Out.Client.bForceLogin            = Row.Col(8).Int64() != 0;
	Out.Client.MaxAuthAge             = KDuration(chrono::seconds(Row.Col(9).Int64()));
	Out.Client.AccessTTL              = KDuration(chrono::seconds(Row.Col(10).Int64()));
	Out.SignInLevel                   = KSSOdSignIn::FromName(Row.Col(11).String());
	return true;

} // LookupInfo

//-----------------------------------------------------------------------------
bool KSSOdClientStore::DeleteClient(KStringView sClientID)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return false;

	// cascade: deleting an app removes everything tied to it - its role catalog,
	// every user assignment to it and the refresh tokens it holds - so no orphaned
	// rows are left behind. A refresh token that outlived its app would work
	// again for a new app with the same client_id.
	for (KStringView sSQL : { "delete from kssod_assignments    where client_id=?1",
	                          "delete from kssod_roles          where client_id=?1",
	                          "delete from kssod_refresh_tokens where client_id=?1",
	                          "delete from kssod_clients        where client_id=?1" })
	{
		db.ExecSQL(sSQL, sClientID);
	}
	return true;

} // DeleteClient

//-----------------------------------------------------------------------------
bool KSSOdClientStore::Exists(KStringView sClientID)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);
	if (!db.IsOpen()) return false;

	return db.SingleIntQuery("select 1 from kssod_clients where client_id=?1", sClientID) != 0;

} // Exists

//-----------------------------------------------------------------------------
std::size_t KSSOdClientStore::Count()
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);
	if (!db.IsOpen()) return 0;

	return static_cast<std::size_t>(db.SingleIntQuery("select count(*) from kssod_clients"));

} // Count

//-----------------------------------------------------------------------------
std::vector<KSSOdClientStore::ClientInfo> KSSOdClientStore::List()
//-----------------------------------------------------------------------------
{
	std::vector<ClientInfo> Out;

	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);
	if (!db.IsOpen()) return Out;

	for (auto& Row : db.ExecQuery(
		"select client_id, secret_hash, redirect_uris, postlogout_uris, scopes, is_public, require_assignment, auth_level "
		"from kssod_clients order by client_id asc"))
	{
		ClientInfo Info;
		Info.Client.sClientID              = Row.Col(1).String();
		Info.Client.sClientSecretHash      = Row.Col(2).String();
		Info.Client.RedirectURIs           = Row.Col(3).String().Split<std::vector<KString>>('\n');
		Info.Client.PostLogoutRedirectURIs = Row.Col(4).String().Split<std::vector<KString>>('\n');
		Info.Client.Scopes                 = Row.Col(5).String().Split<std::vector<KString>>('\n');
		Info.Client.bPublic                = Row.Col(6).Int64() != 0;
		Info.bRequireAssignment            = Row.Col(7).Int64() != 0;
		Info.SignInLevel                   = KSSOdSignIn::FromName(Row.Col(8).String());
		Out.push_back(std::move(Info));
	}
	return Out;

} // List

// =============================================================================
//  KSSOdSettingsStore
// =============================================================================

//-----------------------------------------------------------------------------
KString KSSOdSettingsStore::Get(KStringView sKey)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);
	if (!db.IsOpen()) return KString{};

	return db.SingleStringQuery("select value from kssod_settings where key=?1", sKey);

} // Get

//-----------------------------------------------------------------------------
bool KSSOdSettingsStore::Set(KStringView sKey, KStringView sValue)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return false;

	return static_cast<bool>(db.ExecSQL("insert or replace into kssod_settings (key, value) values (?1, ?2)",
	                                    sKey, sValue));

} // Set

//-----------------------------------------------------------------------------
KSSOdSignIn::Level KSSOdSettingsStore::GetOwnLevel()
//-----------------------------------------------------------------------------
{
	return KSSOdSignIn::FromName(Get(s_sOwnLevelKey));

} // GetOwnLevel

//-----------------------------------------------------------------------------
bool KSSOdSettingsStore::SetOwnLevel(KSSOdSignIn::Level Asked)
//-----------------------------------------------------------------------------
{
	return Set(s_sOwnLevelKey, KSSOdSignIn::GetName(Asked));

} // SetOwnLevel

//-----------------------------------------------------------------------------
void KSSOdSettingsStore::SetSmtp(Smtp Config)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);
	m_Smtp = std::move(Config);

} // SetSmtp

//-----------------------------------------------------------------------------
KSSOdSettingsStore::Smtp KSSOdSettingsStore::GetSmtp()
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);
	return m_Smtp;

} // GetSmtp

//-----------------------------------------------------------------------------
KSSOdSettingsStore::Smtp KSSOdSettingsStore::StoredSmtp()
//-----------------------------------------------------------------------------
{
	Smtp Config;
	Config.sURL      = Get("smtp_url");
	Config.sUser     = Get("smtp_user");
	Config.sPass     = Get("smtp_pass");
	Config.sFrom     = Get("smtp_from");
	Config.sFromName = Get("smtp_fromname");
	return Config;

} // StoredSmtp

//-----------------------------------------------------------------------------
bool KSSOdSettingsStore::ForgetStoredSmtp()
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return false;

	return static_cast<bool>(db.ExecSQL("delete from kssod_settings where key in "
	                                    "('smtp_url', 'smtp_user', 'smtp_pass', 'smtp_from', 'smtp_fromname')"));

} // ForgetStoredSmtp

//=============================================================================
//  KSSOdAuditStore
//=============================================================================

//-----------------------------------------------------------------------------
KSSOdAuditStore::KSSOdAuditStore(KString sDatabase, KStringViewZ sMirror)
//-----------------------------------------------------------------------------
: m_sDatabase(std::move(sDatabase))
{
	if (sMirror == "-")
	{
		m_bMirrorStdout = true;
	}
	else if (!sMirror.empty())
	{
		m_Mirror.open(sMirror, std::ios_base::app);
		if (!m_Mirror.is_open())
		{
			KErr.FormatLine("kssod: cannot open audit mirror {} - continuing without", sMirror);
		}
	}

} // ctor

//-----------------------------------------------------------------------------
void KSSOdAuditStore::Write(KStringView sEvent, KStringView sOutcome, KStringView sActor, KStringView sSubject,
                            KStringView sIP, KStringView sUA, const KJSON& Details)
//-----------------------------------------------------------------------------
{
	KString sTime    = kFormTimestamp(KUTCTime::now(), "{:%Y-%m-%dT%H:%M:%SZ}");
	KString sDetails = (Details.is_object() && !Details.empty()) ? Details.dump() : KString{};

	Entry E;
	E.sTime = sTime; E.sEvent = sEvent; E.sOutcome = sOutcome; E.sActor = sActor;
	E.sSubject = sSubject; E.sIP = sIP; E.sUA = sUA; E.sDetails = sDetails;

	{
		std::lock_guard<std::mutex> Lock(m_Mutex);

		KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
		if (db.IsOpen())
		{
			E.iID = db.ExecSQL("insert into kssod_audit (ts, event, outcome, actor, subject, ip, ua, details) "
			                   "values (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8)",
			                   sTime, sEvent, sOutcome, sActor, sSubject, sIP, sUA, sDetails).LastInsertID();
		}
		else
		{
			KErr.FormatLine("kssod: audit: cannot open database, event {} {} lost", sEvent, sOutcome);
		}

		if (m_bMirrorStdout || m_Mirror.is_open())
		{
			KJSON j = Details.is_object() ? Details : KJSON::object();
			j["ts"] = sTime;   j["event"] = sEvent;     j["outcome"] = sOutcome;
			j["actor"] = sActor; j["subject"] = sSubject; j["ip"] = sIP; j["ua"] = sUA;
			KOutStream& Out = m_bMirrorStdout ? KOut : static_cast<KOutStream&>(m_Mirror);
			Out.WriteLine(j.dump());
			Out.Flush();
		}
	}

	// outside the lock: the observer may write records of its own
	if (m_Observer) m_Observer(E);

} // Write

namespace {

// the filter as one static WHERE clause: every criterion is bound always and
// switched off by an empty value, so the statement has a fixed parameter list
// (KSQLite binds variadically) and stays cacheable.
//   ?1 event  ?2 outcome  ?3 ip  ?4 since  ?5 until  ?6 user  ?7 text (LIKE pattern)
//   ?8..?12: 1 to invert the criterion in ?1, ?2, ?3, ?6, ?7 - "(match) != 1"
//   is NOT match, "(match) != 0" is match, so the negation is a bind value too
constexpr KStringView s_sAuditWhere =
	" where (?1 = '' or (event = ?1) != ?8)"
	"   and (?2 = '' or (outcome = ?2) != ?9)"
	"   and (?3 = '' or (ip = ?3) != ?10)"
	"   and (?4 = '' or ts >= ?4)"
	"   and (?5 = '' or ts <= ?5)"
	"   and (?6 = '' or (actor = ?6 or subject = ?6) != ?11)"
	"   and (?7 = '' or (actor like ?7 or subject like ?7 or ip like ?7"
	"                 or event like ?7 or outcome like ?7 or details like ?7) != ?12)";

// a bare date in "until" means "through the end of that day"
KString UntilOf(const KSSOdAuditStore::Filter& F)
{
	KString sUntil = F.sUntil;
	if (sUntil.size() == 10) sUntil += "T23:59:59Z";
	return sUntil;
}

KString LikeOf(const KSSOdAuditStore::Filter& F)
{
	return F.sText.empty() ? KString{} : kFormat("%{}%", F.sText);
}

} // anonymous namespace

//-----------------------------------------------------------------------------
std::vector<KSSOdAuditStore::Entry> KSSOdAuditStore::Query(const Filter& F)
//-----------------------------------------------------------------------------
{
	std::vector<Entry> Out;

	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);
	if (!db.IsOpen()) return Out;

	KString sSQL = "select id, ts, event, outcome, actor, subject, ip, ua, details from kssod_audit";
	sSQL += s_sAuditWhere;
	sSQL += " order by id desc limit ?13 offset ?14";

	for (auto& Row : db.ExecQuery(sSQL, F.sEvent, F.sOutcome, F.sIP, F.sSince, UntilOf(F), F.sUser, LikeOf(F),
	                              int64_t(F.bNotEvent), int64_t(F.bNotOutcome), int64_t(F.bNotIP), int64_t(F.bNotUser), int64_t(F.bNotText),
	                              static_cast<int64_t>(F.iLimit), static_cast<int64_t>(F.iOffset)))
	{
		Entry E;
		E.iID      = Row.Col(1).Int64();
		E.sTime    = Row.Col(2).String();
		E.sEvent   = Row.Col(3).String();
		E.sOutcome = Row.Col(4).String();
		E.sActor   = Row.Col(5).String();
		E.sSubject = Row.Col(6).String();
		E.sIP      = Row.Col(7).String();
		E.sUA      = Row.Col(8).String();
		E.sDetails = Row.Col(9).String();
		Out.push_back(std::move(E));
	}
	return Out;

} // Query

//-----------------------------------------------------------------------------
std::size_t KSSOdAuditStore::Count(const Filter& F)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);
	if (!db.IsOpen()) return 0;

	KString sSQL = "select count(*) from kssod_audit";
	sSQL += s_sAuditWhere;

	return static_cast<std::size_t>(db.SingleIntQuery(sSQL, F.sEvent, F.sOutcome, F.sIP, F.sSince, UntilOf(F),
	                                                  F.sUser, LikeOf(F),
	                                                  int64_t(F.bNotEvent), int64_t(F.bNotOutcome), int64_t(F.bNotIP),
	                                                  int64_t(F.bNotUser), int64_t(F.bNotText)));

} // Count

//-----------------------------------------------------------------------------
std::vector<KString> KSSOdAuditStore::Events()
//-----------------------------------------------------------------------------
{
	std::vector<KString> Out;

	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READONLY);
	if (!db.IsOpen()) return Out;

	for (auto& Row : db.ExecQuery("select distinct event from kssod_audit order by event"))
	{
		Out.push_back(Row.Col(1).String());
	}
	return Out;

} // Events

//-----------------------------------------------------------------------------
std::size_t KSSOdAuditStore::Purge(KDuration KeepFor)
//-----------------------------------------------------------------------------
{
	if (KeepFor <= KDuration::zero()) return 0;

	KString sCutoff = kFormTimestamp(KUTCTime(KUnixTime::now() - KeepFor), "{:%Y-%m-%dT%H:%M:%SZ}");

	std::lock_guard<std::mutex> Lock(m_Mutex);

	KSQLite db(m_sDatabase, KSQLite::Mode::READWRITECREATE);
	if (!db.IsOpen()) return 0;

	return db.ExecSQL("delete from kssod_audit where ts < ?1", sCutoff).AffectedRows();

} // Purge

//-----------------------------------------------------------------------------
KSSOdSettingsStore::Alerts KSSOdSettingsStore::LoadAlerts()
//-----------------------------------------------------------------------------
{
	Alerts A;
	A.bEnabled = Get("alerts_enabled") != "0";                    // absent -> on
	A.bDigest  = Get("alerts_digest")  != "0";
	auto sHours = Get("alerts_cooldown_h");
	auto sMax   = Get("alerts_daily_max");
	if (!sHours.empty()) A.Cooldown  = std::chrono::hours(sHours.UInt32());
	if (!sMax.empty())   A.iDailyMax = sMax.UInt16();
	return A;

} // LoadAlerts

//-----------------------------------------------------------------------------
bool KSSOdSettingsStore::SaveAlerts(const Alerts& A)
//-----------------------------------------------------------------------------
{
	return Set("alerts_enabled",    A.bEnabled ? "1" : "0")
	    && Set("alerts_digest",     A.bDigest  ? "1" : "0")
	    && Set("alerts_cooldown_h", KString::to_string(A.Cooldown.hours().count()))
	    && Set("alerts_daily_max",  KString::to_string(A.iDailyMax));

} // SaveAlerts
