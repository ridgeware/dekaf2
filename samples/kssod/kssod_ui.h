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

// kssod_ui.h
//
// HTML rendering for the kssod sample (the html:: / html::ui:: "view" layer).
// kssod.cpp owns the OpenID Connect protocol, routing and authentication and
// calls these renderers; this split keeps the two concerns - OIDC vs. KWebObjects
// - readable on their own. The renderers receive plain data (already-validated
// values, the signed-in user name, store references) and never touch sessions or
// tokens themselves.

#pragma once

#include "kssod_store.h"

#include <dekaf2/rest/framework/krestserver.h>
#include <dekaf2/data/json/kjson.h>
#include <dekaf2/core/strings/kstring.h>
#include <dekaf2/core/strings/kstringview.h>
#include <cstddef>
#include <cstdint>
#include <vector>

using namespace dekaf2;

/// the self-service state the account page needs beyond the OIDC claims
/// one row of the "active sessions" list. The renderer never sees the raw
/// session token; sRevokeID is an opaque hash of it, safe to put in a form.
struct SessionView
{
	KString sRevokeID;     ///< opaque id (hash of the token) for the revoke form
	KString sBrowser;      ///< e.g. "Chrome 138" (or "Unknown" if no user-agent)
	KString sOS;           ///< e.g. "macOS 14" (may be empty)
	KString sDevice;       ///< "Desktop" / "Mobile" / "Tablet" (may be empty)
	KString sClientIP;     ///< client IP at login time (may be empty)
	KString sSignedIn;     ///< formatted login timestamp
	KString sLastActive;   ///< formatted last-seen timestamp
	bool    bCurrent { false }; ///< the session making the current request
};

struct AccountState
{
	bool        bHasTotp       { false };
	std::size_t iBackupCodes   { 0 };
	bool        bEmailVerified { false };
	bool        bEmailOtp      { false }; ///< email used as the second factor
	bool        bSmtp          { false }; ///< an email relay is configured
	std::vector<SessionView> Sessions;    ///< this user's live SSO sessions
	std::vector<KSSOdUserStore::Passkey> Passkeys; ///< this user's passkeys
	bool        bNeedsPasskey  { false }; ///< the password signs in only together with a passkey
	bool        bAddNeedsPasskey { false }; ///< another passkey takes a sign-in with one of the account
	KSSOdUserStore::ScheduledEmail Scheduled; ///< an address change by an administrator that is still waiting
};

// --- end-user pages ---
/// The name of this sign-in service, as its pages, its mails, the authenticator
/// apps and the passkeys show it (see --name). Without one it is the name of the
/// program. Set it once at the start, before the first request.
void           SetServiceName(KStringView sName);
const KString& ServiceName   ();

void RenderLanding   (KRESTServer& HTTP);
/// @param bPasskeyFirst the last sign-in in this browser was with a passkey: ask
/// for the passkey at once, and fold the form for user name and password
/// @param sClientID the application that sent the user here and waits for the
/// sign-in, as registered - empty for a sign-in at this service itself
/// @param sPasswordOf the user who signed in with a passkey, where the password is
/// asked for as well: the page asks for the password of that account only
/// @param bNewPasskey the password of sPasswordOf is asked for to create a passkey
void RenderLogin     (KRESTServer& HTTP, KStringView sError, bool bShowRecovery = false, uint16_t iStatus = 200,
                      bool bPasskeyFirst = false, KStringView sClientID = {}, KStringView sPasswordOf = {},
                      bool bNewPasskey = false);
void RenderTwoFactor (KRESTServer& HTTP, KStringView sPending, KStringView sMethod,
                      KStringView sMsg, bool bError, uint16_t iStatus = 200);
/// the login step that asks for a passkey of the account, after the password or
/// on top of a session: the page asks the browser for one
/// @param sClientID the application that waits for the sign-in, empty for none
void RenderPasskeyStep(KRESTServer& HTTP, KStringView sPending, KStringView sClientID = {});
/// the login step that creates the first passkey of the account
/// @param sClientID the application that waits for the sign-in, empty for none
/// @param bOptional the user may go on without a passkey
/// @param bByMail the passkey takes a link to the email address of the account,
/// which the page offers to send
void RenderPasskeyNew(KRESTServer& HTTP, KStringView sPending, KStringView sClientID, bool bOptional, bool bByMail);
void RenderAccount   (KRESTServer& HTTP, KStringView sUser, bool bAdmin, const KJSON& Claims,
                      KStringView sMsg, bool bError, const AccountState& St, uint16_t iStatus = 200);
void Render2FASetup  (KRESTServer& HTTP, KStringView sUser, bool bAdmin,
                      KStringView sSecret, KStringView sError, uint16_t iStatus = 200);
void RenderBackupCodes(KRESTServer& HTTP, KStringView sUser, bool bAdmin, const std::vector<KString>& Codes);
void RenderInfo      (KRESTServer& HTTP, KStringView sTitle, KStringView sMessage,
                      KStringView sLinkURL = {}, KStringView sLinkText = {}, uint16_t iStatus = 200);
/// shown when a signed-in user is not authorized for the app they tried to enter:
/// offers to sign in as a different account or to abandon and return to the app.
void RenderNoAccess  (KRESTServer& HTTP, KStringView sUser, KStringView sClientID);
/// asks the signed-in user to confirm a sign-out that was requested without proof
/// (a plain link to /logout) - the confirmation is a POST
void RenderLogoutConfirm(KRESTServer& HTTP, KStringView sUser, bool bAdmin,
                         KStringView sClientID = {}, KStringView sPostLogout = {}, KStringView sState = {});
void RenderForgot    (KRESTServer& HTTP, KStringView sMsg, bool bError, uint16_t iStatus = 200);
void RenderReset     (KRESTServer& HTTP, KStringView sToken, KStringView sError, uint16_t iStatus = 200);
/// the setup page of an invited account: the user chooses the first password. With
/// bConfirmEmail the page asks the user to confirm sEmail as their address.
void RenderSetup     (KRESTServer& HTTP, KStringView sToken, KStringView sUsername, KStringView sEmail,
                      bool bConfirmEmail, KStringView sError, uint16_t iStatus = 200);
/// the page behind the verification link: the user confirms sAddress for the
/// account, as its new address with bNewAddress
void RenderEmailVerify(KRESTServer& HTTP, KStringView sToken, KStringView sUsername,
                       KStringView sAddress, bool bNewAddress);
/// the page behind the undo link in the security notice to the old address. The
/// change completed when sCurrentEmail differs from sOldEmail, else sPendingEmail
/// is still waiting for its confirmation.
void RenderEmailUndo (KRESTServer& HTTP, KStringView sToken, KStringView sUsername, KStringView sOldEmail,
                      KStringView sCurrentEmail, KStringView sPendingEmail, bool bForcePassword);
/// the page behind the link to the old address that cancels an address change by
/// an administrator
void RenderEmailCancel(KRESTServer& HTTP, KStringView sToken, KStringView sUsername,
                       const KSSOdUserStore::ScheduledEmail& Scheduled);
/// the page behind a mailed link that removes the authenticator app: the user
/// confirms with the password
void RenderTotpReset (KRESTServer& HTTP, KStringView sToken, KStringView sUsername,
                      KStringView sError, uint16_t iStatus = 200);
/// the page behind a mailed link that turns off the requirement of a passkey: the
/// user confirms with the password
void RenderPasskeyReset(KRESTServer& HTTP, KStringView sToken, KStringView sUsername,
                        KStringView sError, uint16_t iStatus = 200);

/// the page behind a link for a new passkey: the user confirms with the password,
/// and the page asks the browser to create the passkey
/// @param bFirst the account has no passkey yet
void RenderPasskeySetup(KRESTServer& HTTP, KStringView sToken, KStringView sUsername, bool bFirst);

// --- admin pages ---
/// a link that kssod cannot mail, shown to the administrator this once to pass on:
/// sText explains it above the link, sHelp below
void RenderOneTimeLink(KRESTServer& HTTP, KStringView sAdmin, KStringView sTitle,
                       KStringView sText, KStringView sLink, KStringView sHelp);
void RenderForbidden (KRESTServer& HTTP, KStringView sUser);
void RenderAdminHome (KRESTServer& HTTP, KStringView sUser);
void RenderSettings  (KRESTServer& HTTP, KStringView sUser, const KSSOdSettingsStore::Smtp& Smtp,
                      KStringView sSettingsFile, const KSSOdSettingsStore::Alerts& Alerts,
                      KStringView sMsg, bool bError, bool bForcePwOnRevert = true,
                      KSSOdSignIn::Level OwnLevel = KSSOdSignIn::Relaxed, uint16_t iStatus = 200);
/// what the administrator can do for a user who cannot sign in (see RenderUserEdit)
struct SignInHelp
{
	bool bInvited  { false }; ///< no password yet: the setup link is the way in
	bool bByMail   { false }; ///< a relay and a verified address: links reach the user by mail only
	bool bTotp     { false }; ///< an authenticator app is the second factor
	bool bEmailOtp { false }; ///< email codes are the second factor
	bool bPasskey  { false }; ///< the password signs in only together with a passkey
	bool bPasskeys { false }; ///< the account has passkeys
};
void RenderUserEdit  (KRESTServer& HTTP, KStringView sAdmin, KStringView sTargetUser,
                      KStringView sName, KStringView sEmail, const SignInHelp& Help,
                      const KSSOdUserStore::ScheduledEmail& Scheduled,
                      KStringView sMsg = {}, bool bError = false, uint16_t iStatus = 200);
void RenderUsers     (KRESTServer& HTTP, KStringView sUser, KSSOdUserStore& Users,
                      KStringView sMsg = {}, bool bError = false, uint16_t iStatus = 200,
                      const KJSON& Prefill = KJSON::object());
void RenderUserDeleteConfirm(KRESTServer& HTTP, KStringView sAdmin, KStringView sTargetUser, KSSOdUserStore& Users);
void RenderClients   (KRESTServer& HTTP, KStringView sUser, KSSOdClientStore& Clients,
                      KStringView sMsg = {}, bool bError = false, uint16_t iStatus = 200,
                      const KJSON& Prefill = KJSON::object());
void RenderClientEdit(KRESTServer& HTTP, KStringView sUser, KStringView sClientID,
                      const KJSON& Values, KStringView sMsg = {}, bool bError = false, uint16_t iStatus = 200);
void RenderClientDeleteConfirm(KRESTServer& HTTP, KStringView sAdmin, KStringView sClientID, KSSOdUserStore& Users);
void RenderClientAccess(KRESTServer& HTTP, KStringView sUser, KStringView sClientID,
                        KSSOdUserStore& Users, KStringView sMsg = {}, bool bError = false, uint16_t iStatus = 200,
                        const KJSON& Prefill = KJSON::object());
void RenderAccessOverview(KRESTServer& HTTP, KStringView sAdmin, KSSOdUserStore& Users, KSSOdClientStore& Clients);
/// admin: the searchable audit trail. F is the active filter (echoed back into the
/// form), Rows the page of matches, iTotal the match count across all pages,
/// Events the distinct event names for the dropdown.
void RenderAudit     (KRESTServer& HTTP, KStringView sAdmin, const KSSOdAuditStore::Filter& F,
                      const std::vector<KSSOdAuditStore::Entry>& Rows, std::size_t iTotal,
                      const std::vector<KString>& Events);
void RenderUserAccess(KRESTServer& HTTP, KStringView sAdmin, KStringView sTargetUser,
                      KSSOdUserStore& Users, KSSOdClientStore& Clients,
                      KStringView sMsg = {}, bool bError = false, uint16_t iStatus = 200);
