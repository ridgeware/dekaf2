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
//
*/

#pragma once

/// @file ksecretstore.h
/// keeps secrets in the credential store of the operating system

#include <dekaf2/core/init/kdefinitions.h>
#include <dekaf2/core/errors/kerror.h>
#include <dekaf2/core/strings/kstring.h>
#include <dekaf2/core/strings/kstringview.h>
#include <cstdint>
#include <vector>

DEKAF2_NAMESPACE_BEGIN

/// @addtogroup system_os
/// @{

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// Keeps the secrets of a program (passwords, tokens). A secret is addressed
/// by the name of a service, normally the name of the program, and a key.
///
/// In the user scope the secrets are in the credential store of the logged-in
/// user: the keychain on macOS, the Credential Manager on Windows, and the
/// secret service on Linux, through its command line tool secret-tool.
///
/// In the system scope the secrets belong to the machine, for a program that
/// runs without a logged-in user. Only root can use it, on Windows an elevated
/// process. On Linux a secret is a credential of systemd in
/// /etc/credstore.encrypted with the name service.key, written and read with
/// systemd-creds (systemd 250 or newer), and a unit can read it with
/// LoadCredentialEncrypted=. On macOS it is a file for root alone in
/// /Library/Application Support/service/secrets, not encrypted. In both, all
/// bytes of the service and the key except ASCII letters, digits, '-', '_'
/// and '~' are percent-encoded. On Windows it is a value of the registry
/// key HKLM\SOFTWARE\service\Secrets, encrypted with the key of the machine
/// (DPAPI). Every local account can decrypt with that key, so the access rights
/// of the registry key protect a secret: the key is created for the system
/// account and the administrators alone. An existing key keeps its access
/// rights, and an account that those admit can use the scope without elevation.
///
/// @code
///     KSecretStore Store("myprogram");
///
///     if (!Store.Save("api token", sToken))
///     {
///         kPrintLine("cannot store the token: {}", Store.GetLastError());
///     }
///
///     KString sStored;
///
///     if (!Store.Load("api token", sStored) && Store.GetLastErrorCode() != KSecretStore::NotFound)
///     {
///         kPrintLine("cannot read the token: {}", Store.GetLastError());
///     }
/// @endcode
///
/// A value is text: valid UTF-8 without zero bytes. The stores limit its size:
/// in the user scope to 8191 bytes on Linux and to CRED_MAX_CREDENTIAL_BLOB_SIZE
/// bytes on Windows, in the system scope to 512 KiB on Linux and Windows. A
/// service and a key are not empty, valid UTF-8, and have no zero bytes and no
/// line breaks.
///
/// Every method clears the last error when it starts. After a failure,
/// GetLastErrorCode() returns one of ErrorCode and GetLastError() a description.
class DEKAF2_PUBLIC KSecretStore : public KErrorBase
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{

//----------
public:
//----------

	/// the kind of an error, as returned by GetLastErrorCode()
	enum ErrorCode : uint16_t
	{
		NotFound = 1,  ///< there is no secret with this key
		InvalidInput,  ///< the service, the key or the value is not as described for the class
		TooLarge,      ///< the value is larger than the store accepts
		NoStore,       ///< this session has no credential store, or the system has none for this scope
		Locked,        ///< the store is locked
		AccessDenied,  ///< the store refuses the access, or the system scope is used without root
		Failed         ///< any other failure
	};

	/// whose secrets these are
	enum class Scope
	{
		User,   ///< of the logged-in user
		System  ///< of the machine
	};

	//-----------------------------------------------------------------------------
	/// @param sService the name under which the secrets are kept, normally the name of the program
	/// @param scope the scope of the secrets, default Scope::User
	KSecretStore(KString sService, Scope scope = Scope::User);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// Store a secret. Replaces an existing one with the same key.
	/// @param sKey the key of the secret
	/// @param sValue the secret
	/// @return true on success
	bool Save(KStringView sKey, KStringView sValue);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// Read a secret.
	/// @param sKey the key of the secret
	/// @param sValue receives the secret
	/// @return false if there is no secret with this key (error code NotFound), and on any other failure
	bool Load(KStringView sKey, KString& sValue);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// Read a secret.
	/// @param sKey the key of the secret
	/// @return the secret, empty if there is none or on any other failure
	DEKAF2_NODISCARD
	KString Load(KStringView sKey);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// Remove a secret.
	/// @param sKey the key of the secret
	/// @return true also if there was no secret with this key
	bool Delete(KStringView sKey);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// List the secrets of the service.
	/// @return the keys, empty also on a failure - check with HasError()
	DEKAF2_NODISCARD
	std::vector<KString> List();
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// @return the name of the service
	DEKAF2_NODISCARD
	const KString& GetService() const
	//-----------------------------------------------------------------------------
	{
		return m_sService;
	}

	//-----------------------------------------------------------------------------
	/// @return the scope of the secrets
	DEKAF2_NODISCARD
	Scope GetScope() const
	//-----------------------------------------------------------------------------
	{
		return m_Scope;
	}

//----------
private:
//----------

	/// sets the error for a service name that cannot be used
	bool CheckService();
	/// sets the error for a service name or a key that cannot be used
	bool CheckKey(KStringView sKey);

	KString m_sService;
	Scope   m_Scope;

}; // KSecretStore

/// @}

DEKAF2_NAMESPACE_END
