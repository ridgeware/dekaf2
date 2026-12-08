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

#include <dekaf2/system/os/ksecretstore.h>
#include <dekaf2/core/format/kformat.h>
#include <dekaf2/core/strings/kutf.h>

#if defined(DEKAF2_IS_MACOS)
	#include <CoreFoundation/CoreFoundation.h>
	#include <Security/Security.h>
	#include <cstring>
#elif defined(DEKAF2_IS_WINDOWS)
	#include <dekaf2/system/process/bits/kwindowsprocess.h>
	#include <windows.h>
	#include <wincred.h>
	#include <wincrypt.h>
	#include <sddl.h>
	#include <memory>
	#include <string>
#elif defined(DEKAF2_IS_LINUX)
	#include <dekaf2/io/pipes/kinpipe.h>
	#include <dekaf2/io/pipes/kpipe.h>
#endif

#if !defined(DEKAF2_IS_WINDOWS)
	#include <dekaf2/system/filesystem/kfilesystem.h>
	#include <dekaf2/system/os/ksystem.h>
	#include <dekaf2/web/url/kurlencode.h>
	#include <atomic>
	#include <unistd.h>
#endif

DEKAF2_NAMESPACE_BEGIN

// Each platform has SaveSecret(), LoadSecret(), DeleteSecret() and ListSecrets()
// for the user scope, and the same with System in the name for the system scope.
// They return 0, or a KSecretStore::ErrorCode with the description in sError.

#if defined(DEKAF2_IS_MACOS)

namespace {

//-----------------------------------------------------------------------------
// a Core Foundation object, released at the end of the scope
template<typename T>
class CFRef
//-----------------------------------------------------------------------------
{
public:
	explicit CFRef(T Ref = nullptr) : m_Ref(Ref) {}
	~CFRef() { if (m_Ref) CFRelease(m_Ref); }
	CFRef(const CFRef&) = delete;
	CFRef& operator=(const CFRef&) = delete;
	operator T() const { return m_Ref; }

private:
	T m_Ref;
};

//-----------------------------------------------------------------------------
CFStringRef CFStr(KStringView sText)
//-----------------------------------------------------------------------------
{
	return CFStringCreateWithBytes(kCFAllocatorDefault, reinterpret_cast<const UInt8*>(sText.data()),
	                               static_cast<CFIndex>(sText.size()), kCFStringEncodingUTF8, false);
}

//-----------------------------------------------------------------------------
KString ToString(CFStringRef Text)
//-----------------------------------------------------------------------------
{
	auto    iSize = CFStringGetMaximumSizeForEncoding(CFStringGetLength(Text), kCFStringEncodingUTF8) + 1;
	KString sText(static_cast<std::size_t>(iSize), '\0');

	if (!CFStringGetCString(Text, sText.data(), iSize, kCFStringEncodingUTF8))
	{
		return KString();
	}

	sText.resize(std::strlen(sText.c_str()));
	return sText;
}

//-----------------------------------------------------------------------------
// the kind and the description of a failed keychain call
uint16_t SecError(OSStatus Status, KString& sError)
//-----------------------------------------------------------------------------
{
	CFRef<CFStringRef> Message(SecCopyErrorMessageString(Status, nullptr));

	if (Message)
	{
		sError = ToString(Message);
	}

	if (sError.empty())
	{
		sError = kFormat("keychain error {}", Status);
	}

	switch (Status)
	{
		case errSecItemNotFound:
			return KSecretStore::NotFound;

		case errSecInteractionNotAllowed:
			return KSecretStore::Locked;

		case errSecAuthFailed:
		case errSecUserCanceled:
		case errSecInvalidOwnerEdit:
			return KSecretStore::AccessDenied;

		case errSecNoDefaultKeychain:
		case errSecNoSuchKeychain:
		case errSecNotAvailable:
			return KSecretStore::NoStore;

		case errSecDataTooLarge:
			return KSecretStore::TooLarge;

		default:
			return KSecretStore::Failed;
	}
}

//-----------------------------------------------------------------------------
// the query for the generic passwords of a service: the account is the key
CFMutableDictionaryRef SecretQuery(KStringView sService)
//-----------------------------------------------------------------------------
{
	auto Query = CFDictionaryCreateMutable(kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);

	CFRef<CFStringRef> Service(CFStr(sService));

	CFDictionarySetValue(Query, kSecClass,       kSecClassGenericPassword);
	CFDictionarySetValue(Query, kSecAttrService, Service);

	return Query;
}

//-----------------------------------------------------------------------------
// the query for one generic password
CFMutableDictionaryRef SecretQuery(KStringView sService, KStringView sKey)
//-----------------------------------------------------------------------------
{
	auto Query = SecretQuery(sService);

	CFRef<CFStringRef> Account(CFStr(sKey));

	CFDictionarySetValue(Query, kSecAttrAccount, Account);

	return Query;
}

//-----------------------------------------------------------------------------
uint16_t LoadSecret(KStringView sService, KStringView sKey, KString& sValue, KString& sError);
//-----------------------------------------------------------------------------

//-----------------------------------------------------------------------------
uint16_t SaveSecret(KStringView sService, KStringView sKey, KStringView sValue, KString& sError)
//-----------------------------------------------------------------------------
{
	// The keychain lets only the build of a program that stored a secret read it.
	// It accepts an update from another build all the same, and in the login
	// keychain no build can read the value after that. So a secret is replaced
	// only by a program that can read it.
	KString sStored;
	auto    iCode = LoadSecret(sService, sKey, sStored, sError);

	if (iCode != 0 && iCode != KSecretStore::NotFound)
	{
		return iCode;
	}

	sError.clear();

	CFRef<CFMutableDictionaryRef> Query(SecretQuery(sService, sKey));
	CFRef<CFDataRef>              Data(CFDataCreate(kCFAllocatorDefault, reinterpret_cast<const UInt8*>(sValue.data()), static_cast<CFIndex>(sValue.size())));

	OSStatus Status;

	if (iCode == 0)
	{
		CFRef<CFMutableDictionaryRef> Update(CFDictionaryCreateMutable(kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks));
		CFDictionarySetValue(Update, kSecValueData, Data);

		Status = SecItemUpdate(Query, Update);
	}
	else
	{
		CFDictionarySetValue(Query, kSecValueData, Data);
		Status = SecItemAdd(Query, nullptr);
	}

	if (Status != errSecSuccess)
	{
		return SecError(Status, sError);
	}

	return 0;

} // SaveSecret

//-----------------------------------------------------------------------------
uint16_t LoadSecret(KStringView sService, KStringView sKey, KString& sValue, KString& sError)
//-----------------------------------------------------------------------------
{
	CFRef<CFMutableDictionaryRef> Query(SecretQuery(sService, sKey));
	CFDictionarySetValue(Query, kSecReturnData, kCFBooleanTrue);
	CFDictionarySetValue(Query, kSecMatchLimit, kSecMatchLimitOne);

	CFTypeRef Found  = nullptr;
	auto      Status = SecItemCopyMatching(Query, &Found);

	// the result is ours to release
	CFRef<CFTypeRef> Result(Found);

	if (Status != errSecSuccess)
	{
		return SecError(Status, sError);
	}

	auto Data = static_cast<CFDataRef>(Found);
	sValue.assign(reinterpret_cast<const char*>(CFDataGetBytePtr(Data)), static_cast<std::size_t>(CFDataGetLength(Data)));

	return 0;

} // LoadSecret

//-----------------------------------------------------------------------------
uint16_t DeleteSecret(KStringView sService, KStringView sKey, KString& sError)
//-----------------------------------------------------------------------------
{
	CFRef<CFMutableDictionaryRef> Query(SecretQuery(sService, sKey));

	auto Status = SecItemDelete(Query);

	if (Status != errSecSuccess && Status != errSecItemNotFound)
	{
		return SecError(Status, sError);
	}

	return 0;

} // DeleteSecret

//-----------------------------------------------------------------------------
uint16_t ListSecrets(KStringView sService, std::vector<KString>& Keys, KString& sError)
//-----------------------------------------------------------------------------
{
	CFRef<CFMutableDictionaryRef> Query(SecretQuery(sService));
	CFDictionarySetValue(Query, kSecReturnAttributes, kCFBooleanTrue);
	CFDictionarySetValue(Query, kSecMatchLimit,       kSecMatchLimitAll);

	CFTypeRef Found  = nullptr;
	auto      Status = SecItemCopyMatching(Query, &Found);

	// the result is ours to release
	CFRef<CFTypeRef> Result(Found);

	if (Status == errSecItemNotFound)
	{
		return 0;
	}

	if (Status != errSecSuccess)
	{
		return SecError(Status, sError);
	}

	auto Items  = static_cast<CFArrayRef>(Found);
	auto iCount = CFArrayGetCount(Items);

	for (CFIndex iItem = 0; iItem < iCount; ++iItem)
	{
		auto Item    = static_cast<CFDictionaryRef>(CFArrayGetValueAtIndex(Items, iItem));
		auto Account = static_cast<CFStringRef>(CFDictionaryGetValue(Item, kSecAttrAccount));

		if (Account)
		{
			Keys.push_back(ToString(Account));
		}
	}

	return 0;

} // ListSecrets

} // end of anonymous namespace

#elif defined(DEKAF2_IS_WINDOWS)

namespace {

//-----------------------------------------------------------------------------
// the kind and the description of a failed call of the Credential Manager
uint16_t CredError(DWORD iError, KString& sError)
//-----------------------------------------------------------------------------
{
	sError = KWindowsProcess::ErrorText(iError);

	switch (iError)
	{
		case ERROR_NOT_FOUND:
			return KSecretStore::NotFound;

		case ERROR_NO_SUCH_LOGON_SESSION:
			return KSecretStore::NoStore;

		case ERROR_ACCESS_DENIED:
			return KSecretStore::AccessDenied;

		default:
			return KSecretStore::Failed;
	}
}

//-----------------------------------------------------------------------------
// the target names of a service start with this
KString TargetPrefix(KStringView sService)
//-----------------------------------------------------------------------------
{
	return kFormat("{}/", sService);
}

//-----------------------------------------------------------------------------
std::wstring TargetName(KStringView sService, KStringView sKey)
//-----------------------------------------------------------------------------
{
	return kutf::Convert<std::wstring>(kFormat("{}{}", TargetPrefix(sService), sKey));
}

//-----------------------------------------------------------------------------
uint16_t SaveSecret(KStringView sService, KStringView sKey, KStringView sValue, KString& sError)
//-----------------------------------------------------------------------------
{
	if (sValue.size() > CRED_MAX_CREDENTIAL_BLOB_SIZE)
	{
		sError = kFormat("the Credential Manager takes at most {} bytes", CRED_MAX_CREDENTIAL_BLOB_SIZE);
		return KSecretStore::TooLarge;
	}

	auto sTarget = TargetName(sService, sKey);
	auto sUser   = kutf::Convert<std::wstring>(sKey);

	CREDENTIALW Credential {};
	Credential.Type               = CRED_TYPE_GENERIC;
	Credential.TargetName         = &sTarget[0];
	Credential.UserName           = &sUser[0];
	Credential.CredentialBlobSize = static_cast<DWORD>(sValue.size());
	Credential.CredentialBlob     = reinterpret_cast<LPBYTE>(const_cast<char*>(sValue.data()));
	Credential.Persist            = CRED_PERSIST_LOCAL_MACHINE;

	if (!::CredWriteW(&Credential, 0))
	{
		return CredError(::GetLastError(), sError);
	}

	return 0;

} // SaveSecret

//-----------------------------------------------------------------------------
uint16_t LoadSecret(KStringView sService, KStringView sKey, KString& sValue, KString& sError)
//-----------------------------------------------------------------------------
{
	auto sTarget = TargetName(sService, sKey);

	PCREDENTIALW pCredential = nullptr;

	if (!::CredReadW(sTarget.c_str(), CRED_TYPE_GENERIC, 0, &pCredential))
	{
		return CredError(::GetLastError(), sError);
	}

	sValue.assign(reinterpret_cast<const char*>(pCredential->CredentialBlob), pCredential->CredentialBlobSize);
	::CredFree(pCredential);

	return 0;

} // LoadSecret

//-----------------------------------------------------------------------------
uint16_t DeleteSecret(KStringView sService, KStringView sKey, KString& sError)
//-----------------------------------------------------------------------------
{
	auto sTarget = TargetName(sService, sKey);

	if (!::CredDeleteW(sTarget.c_str(), CRED_TYPE_GENERIC, 0))
	{
		auto iError = ::GetLastError();

		if (iError != ERROR_NOT_FOUND)
		{
			return CredError(iError, sError);
		}
	}

	return 0;

} // DeleteSecret

//-----------------------------------------------------------------------------
uint16_t ListSecrets(KStringView sService, std::vector<KString>& Keys, KString& sError)
//-----------------------------------------------------------------------------
{
	auto sPrefix = TargetPrefix(sService);
	auto sFilter = kutf::Convert<std::wstring>(kFormat("{}*", sPrefix));

	DWORD         iCount       = 0;
	PCREDENTIALW* pCredentials = nullptr;

	if (!::CredEnumerateW(sFilter.c_str(), 0, &iCount, &pCredentials))
	{
		auto iError = ::GetLastError();

		if (iError != ERROR_NOT_FOUND)
		{
			return CredError(iError, sError);
		}

		return 0;
	}

	for (DWORD iCredential = 0; iCredential < iCount; ++iCredential)
	{
		const auto& Credential = *pCredentials[iCredential];

		if (Credential.Type == CRED_TYPE_GENERIC && Credential.TargetName)
		{
			auto sTarget = kutf::Convert<KString>(std::wstring(Credential.TargetName));

			if (sTarget.starts_with(sPrefix))
			{
				Keys.push_back(sTarget.substr(sPrefix.size()));
			}
		}
	}

	::CredFree(pCredentials);

	return 0;

} // ListSecrets

} // end of anonymous namespace

#elif defined(DEKAF2_IS_LINUX)

namespace {

// secret-tool reads this many bytes of a value. It stores a longer one cut off,
// and still ends with exit code 0.
constexpr std::size_t iMaxValueSize = 8191;

//-----------------------------------------------------------------------------
// secret-tool converts its arguments from the character set of its locale, and
// they are UTF-8. Its messages are not translated in this locale, which
// Failure() needs.
const std::vector<std::pair<KString, KString>>& Environment()
//-----------------------------------------------------------------------------
{
	static const std::vector<std::pair<KString, KString>> s_Environment {{ "LC_ALL", "C.UTF-8" }};

	return s_Environment;
}

//-----------------------------------------------------------------------------
std::vector<KString> Arguments(KStringView sVerb, KStringView sService, KStringView sKey)
//-----------------------------------------------------------------------------
{
	std::vector<KString> Args;

	Args.emplace_back("secret-tool");
	Args.emplace_back(sVerb);
	Args.emplace_back("app");
	Args.emplace_back(sService);
	Args.emplace_back("key");
	Args.emplace_back(sKey);

	return Args;
}

//-----------------------------------------------------------------------------
// runs a program and reads its stdout and stderr in one stream
// @return the exit code, -1 if the program could not be started
int Run(std::vector<KString> Args, KString& sOutput)
//-----------------------------------------------------------------------------
{
	KInPipe Pipe;
	Pipe.SetStderr(KInPipe::Stderr::Join);

	if (!Pipe.Open(std::move(Args), Environment()))
	{
		return -1;
	}

	Pipe.ReadRemaining(sOutput);
	sOutput.Trim();

	return Pipe.Close();
}

//-----------------------------------------------------------------------------
// the kind and the description of a failed call of secret-tool
// @param iExit the exit code
// @param sMessage what secret-tool wrote to stderr
uint16_t Failure(int iExit, KStringView sMessage, KString& sError)
//-----------------------------------------------------------------------------
{
	if (iExit == DEKAF2_POPEN_COMMAND_NOT_FOUND)
	{
		sError = "secret-tool is not installed";
		return KSecretStore::NoStore;
	}

	if (sMessage.empty())
	{
		sError = kFormat("secret-tool failed with exit code {}", iExit);
		return KSecretStore::Failed;
	}

	sError = sMessage;

	if (sMessage.contains("D-Bus") || sMessage.contains("org.freedesktop.secrets was not provided"))
	{
		// no session bus, or no secret service on it
		return KSecretStore::NoStore;
	}

	if (sMessage.contains("locked") || sMessage.contains("/org/freedesktop/secrets/collection/"))
	{
		// also a default keyring that does not exist yet and cannot be created without the user
		return KSecretStore::Locked;
	}

	return KSecretStore::Failed;
}

//-----------------------------------------------------------------------------
// For a lookup or a clear that ended with exit code 1 and wrote nothing.
// secret-tool does that for a secret that is not there, and for one in a locked
// keyring. A search lists the attributes of a secret in a locked keyring as well.
// @param iExit the exit code of the lookup or clear
// @return 0 if there is no secret with this key, else the kind of the failure
uint16_t WhyFailed(KStringView sService, KStringView sKey, int iExit, KString& sError)
//-----------------------------------------------------------------------------
{
	// The shell passes on stderr alone, stdout would be the secret. Service and
	// key are parameters of the shell and not part of its command.
	std::vector<KString> Args;

	Args.emplace_back("/bin/sh");
	Args.emplace_back("-c");
	Args.emplace_back("exec secret-tool search app \"$1\" key \"$2\" 2>&1 >/dev/null");
	Args.emplace_back("sh");
	Args.emplace_back(sService);
	Args.emplace_back(sKey);

	KString sOutput;
	int iSearch = Run(std::move(Args), sOutput);

	if (iSearch != 0)
	{
		return Failure(iSearch, sOutput, sError);
	}

	if (!sOutput.starts_with("attribute.key = ") && !sOutput.contains("\nattribute.key = "))
	{
		return 0;
	}

	// the secret is there
	if (sOutput.contains("secret-tool: Cannot get secret of a locked object"))
	{
		sError = "the keyring is locked";
		return KSecretStore::Locked;
	}

	return Failure(iExit, KStringView{}, sError);
}

//-----------------------------------------------------------------------------
uint16_t SaveSecret(KStringView sService, KStringView sKey, KStringView sValue, KString& sError)
//-----------------------------------------------------------------------------
{
	if (sValue.size() > iMaxValueSize)
	{
		sError = kFormat("secret-tool takes at most {} bytes", iMaxValueSize);
		return KSecretStore::TooLarge;
	}

	// The value goes to the stdin of secret-tool, it is never an argument. The shell
	// passes on stderr alone. This side keeps its end of the pipe open to read stderr,
	// so head ends the input of secret-tool after the value. Service, key and size
	// are parameters of the shell and not part of its command.
	std::vector<KString> Args;

	Args.emplace_back("/bin/sh");
	Args.emplace_back("-c");
	Args.emplace_back("head -c \"$3\" | secret-tool store --label=\"$1\" app \"$1\" key \"$2\" 2>&1 >/dev/null");
	Args.emplace_back("sh");
	Args.emplace_back(sService);
	Args.emplace_back(sKey);
	Args.push_back(kFormat("{}", sValue.size()));

	KPipe Pipe;

	if (!Pipe.Open(std::move(Args), Environment()))
	{
		return Failure(-1, KStringView{}, sError);
	}

	Pipe.Write(sValue);
	Pipe.Flush();

	KString sMessage;
	Pipe.ReadRemaining(sMessage);
	sMessage.Trim();

	int iExit = Pipe.Close();

	if (iExit != 0)
	{
		return Failure(iExit, sMessage, sError);
	}

	return 0;

} // SaveSecret

//-----------------------------------------------------------------------------
uint16_t LoadSecret(KStringView sService, KStringView sKey, KString& sValue, KString& sError)
//-----------------------------------------------------------------------------
{
	// stdout is the value alone
	KInPipe Pipe;
	Pipe.SetStderr(KInPipe::Stderr::Discard);

	if (!Pipe.Open(Arguments("lookup", sService, sKey), Environment()))
	{
		return Failure(-1, KStringView{}, sError);
	}

	KString sOutput;
	Pipe.ReadRemaining(sOutput);

	int iExit = Pipe.Close();

	if (iExit == 0)
	{
		sValue = std::move(sOutput);
		return 0;
	}

	if (iExit == DEKAF2_POPEN_COMMAND_NOT_FOUND)
	{
		return Failure(iExit, KStringView{}, sError);
	}

	auto iCode = WhyFailed(sService, sKey, iExit, sError);

	if (iCode == 0)
	{
		sError = "no secret with this key";
		return KSecretStore::NotFound;
	}

	return iCode;

} // LoadSecret

//-----------------------------------------------------------------------------
uint16_t DeleteSecret(KStringView sService, KStringView sKey, KString& sError)
//-----------------------------------------------------------------------------
{
	KString sMessage;
	int iExit = Run(Arguments("clear", sService, sKey), sMessage);

	if (iExit == 0)
	{
		return 0;
	}

	if (iExit != 1 || !sMessage.empty())
	{
		return Failure(iExit, sMessage, sError);
	}

	// there was no secret with this key, or it is still there
	return WhyFailed(sService, sKey, iExit, sError);

} // DeleteSecret

//-----------------------------------------------------------------------------
uint16_t ListSecrets(KStringView sService, std::vector<KString>& Keys, KString& sError)
//-----------------------------------------------------------------------------
{
	// secret-tool prints the attributes of the secrets to stderr, and the secrets
	// themselves to stdout. The shell passes on stderr alone. The service is a
	// parameter of the shell and not part of its command.
	std::vector<KString> Args;

	Args.emplace_back("/bin/sh");
	Args.emplace_back("-c");
	Args.emplace_back("exec secret-tool search --all app \"$1\" 2>&1 >/dev/null");
	Args.emplace_back("sh");
	Args.emplace_back(sService);

	KInPipe Pipe;

	if (!Pipe.Open(std::move(Args), Environment()))
	{
		return Failure(-1, KStringView{}, sError);
	}

	KString sOutput;
	Pipe.ReadRemaining(sOutput);

	int iExit = Pipe.Close();

	if (iExit != 0)
	{
		sOutput.Trim();
		return Failure(iExit, sOutput, sError);
	}

	auto Lines = sOutput.Split("\n", "");

	for (auto sLine : Lines)
	{
		if (sLine.remove_prefix("attribute.key = "))
		{
			Keys.emplace_back(sLine);
		}
	}

	return 0;

} // ListSecrets

} // end of anonymous namespace

#endif

// The system scope.

#if defined(DEKAF2_IS_WINDOWS)

// One value per secret in the registry key HKLM\SOFTWARE\service\Secrets. The
// name of the value is the key of the secret, its data the secret encrypted
// with the key of the machine (DPAPI). Every local account can decrypt such
// data, so it is the access rights of the registry key that protect a secret:
// the key is created for the system account and the administrators alone.

namespace {

// the registry is no place for large values, and this is the limit of the system scope on Linux
constexpr std::size_t iMaxSystemValueSize = 512 * 1024;

// the name of a registry value has at most this many UTF-16 code units
constexpr std::size_t iMaxValueNameSize = 16383;

// the registry key of the secrets, below the key of the service
constexpr wchar_t sSecretsKey[] = L"Secrets";

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
// frees memory that a call of Windows allocated with LocalAlloc()
struct LocalDeleter
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{
	void operator()(void* p) const { ::LocalFree(p); }
};

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
// the handle of a registry key, closed when the scope ends
class RegKey
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{

//------
public:
//------

	RegKey() = default;
	~RegKey() { Close(); }

	RegKey(const RegKey&) = delete;
	RegKey& operator=(const RegKey&) = delete;

	// for a call that hands out the handle - the object must be empty
	HKEY* operator&()     { return &m_hKey; }
	operator HKEY() const { return m_hKey;  }

	void Close()
	{
		if (m_hKey)
		{
			::RegCloseKey(m_hKey);
			m_hKey = nullptr;
		}
	}

//------
private:
//------

	HKEY m_hKey { nullptr };

}; // RegKey

//-----------------------------------------------------------------------------
// the kind and the description of a failed call of the registry
uint16_t RegError(LSTATUS iError, KStringView sService, KString& sError)
//-----------------------------------------------------------------------------
{
	if (iError == ERROR_ACCESS_DENIED)
	{
		sError = kFormat("no access to the secrets of '{}' in the registry - without other access rights on their key the system scope needs an elevated process", sService);
		return KSecretStore::AccessDenied;
	}

	sError = KWindowsProcess::ErrorText(static_cast<uint32_t>(iError));

	return KSecretStore::Failed;
}

//-----------------------------------------------------------------------------
// the path of the registry key of a service, below HKEY_LOCAL_MACHINE
std::wstring ServiceKeyPath(KStringView sService)
//-----------------------------------------------------------------------------
{
	KString sPath = "SOFTWARE\\";

	// a backslash would start a key of its own
	for (auto ch : sService)
	{
		switch (ch)
		{
			case '\\':
				sPath += "%5C";
				break;

			case '%':
				sPath += "%25";
				break;

			default:
				sPath += ch;
				break;
		}
	}

	return kutf::Convert<std::wstring>(sPath);
}

//-----------------------------------------------------------------------------
// the name of the registry value of a secret, empty with the error set if it would be too long
std::wstring ValueName(KStringView sKey, KString& sError)
//-----------------------------------------------------------------------------
{
	auto sName = kutf::Convert<std::wstring>(sKey);

	if (sName.size() > iMaxValueNameSize)
	{
		sError = kFormat("the name of a registry value has at most {} UTF-16 code units, this one would have {}", iMaxValueNameSize, sName.size());
		sName.clear();
	}

	return sName;
}

//-----------------------------------------------------------------------------
// Opens the registry key with the secrets of a service, in the 64 bit view of
// the registry also for a 32 bit process
LSTATUS OpenSecretsKey(KStringView sService, REGSAM iAccess, RegKey& Secrets)
//-----------------------------------------------------------------------------
{
	auto sPath = ServiceKeyPath(sService);
	sPath += L'\\';
	sPath += sSecretsKey;

	return ::RegOpenKeyExW(HKEY_LOCAL_MACHINE, sPath.c_str(), 0, iAccess | KEY_WOW64_64KEY, &Secrets);
}

//-----------------------------------------------------------------------------
// Creates the registry key with the secrets of a service, and the key of the
// service if it is missing
LSTATUS CreateSecretsKey(KStringView sService, REGSAM iAccess, RegKey& Secrets)
//-----------------------------------------------------------------------------
{
	// The key is for the system account and the administrators alone, and does
	// not inherit the read access that all users have to the key of the service.
	// Its owner is the group of the administrators and not the account that
	// creates it, as an owner can change the access rights without elevation.
	PSECURITY_DESCRIPTOR pDescriptor = nullptr;

	if (!::ConvertStringSecurityDescriptorToSecurityDescriptorW(L"O:BAD:P(A;CI;KA;;;SY)(A;CI;KA;;;BA)", SDDL_REVISION_1, &pDescriptor, nullptr))
	{
		return static_cast<LSTATUS>(::GetLastError());
	}

	std::unique_ptr<void, LocalDeleter> Descriptor(pDescriptor);

	SECURITY_ATTRIBUTES Attributes {};
	Attributes.nLength              = sizeof(Attributes);
	Attributes.lpSecurityDescriptor = pDescriptor;

	RegKey Service;
	auto   sPath  = ServiceKeyPath(sService);
	auto   iError = ::RegCreateKeyExW(HKEY_LOCAL_MACHINE, sPath.c_str(), 0, nullptr, REG_OPTION_NON_VOLATILE,
	                                  KEY_CREATE_SUB_KEY | KEY_WOW64_64KEY, nullptr, &Service, nullptr);

	if (iError != ERROR_SUCCESS)
	{
		return iError;
	}

	return ::RegCreateKeyExW(Service, sSecretsKey, 0, nullptr, REG_OPTION_NON_VOLATILE,
	                         iAccess | KEY_WOW64_64KEY, &Attributes, &Secrets, nullptr);
}

//-----------------------------------------------------------------------------
// true if a registry key has no values and no keys below it
bool IsEmptyKey(const RegKey& Key)
//-----------------------------------------------------------------------------
{
	DWORD iSubKeys = 0;
	DWORD iValues  = 0;

	return ::RegQueryInfoKeyW(Key, nullptr, nullptr, nullptr, &iSubKeys, nullptr, nullptr, &iValues, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS
	    && iSubKeys == 0
	    && iValues  == 0;
}

//-----------------------------------------------------------------------------
// What an encrypted secret is bound to: its service and its key. A value of the
// registry that was renamed or moved to another service does not decrypt.
KString Binding(KStringView sService, KStringView sKey)
//-----------------------------------------------------------------------------
{
	// neither has a zero byte
	KString sBinding(sService);
	sBinding += '\0';
	sBinding += sKey;

	return sBinding;
}

//-----------------------------------------------------------------------------
// bytes as DPAPI takes them
DATA_BLOB ToBlob(KStringView sData)
//-----------------------------------------------------------------------------
{
	// DPAPI refuses a null pointer, which an empty view can have
	static BYTE s_NoData = 0;

	DATA_BLOB Blob;
	Blob.cbData = static_cast<DWORD>(sData.size());
	Blob.pbData = sData.empty() ? &s_NoData : reinterpret_cast<BYTE*>(const_cast<char*>(sData.data()));

	return Blob;
}

//-----------------------------------------------------------------------------
uint16_t SaveSystemSecret(KStringView sService, KStringView sKey, KStringView sValue, KString& sError)
//-----------------------------------------------------------------------------
{
	auto sName = ValueName(sKey, sError);

	if (sName.empty())
	{
		return KSecretStore::InvalidInput;
	}

	if (sValue.size() > iMaxSystemValueSize)
	{
		sError = kFormat("a secret in the system scope has at most {} bytes", iMaxSystemValueSize);
		return KSecretStore::TooLarge;
	}

	RegKey Secrets;
	auto   iError = OpenSecretsKey(sService, KEY_SET_VALUE, Secrets);

	if (iError == ERROR_FILE_NOT_FOUND)
	{
		iError = CreateSecretsKey(sService, KEY_SET_VALUE, Secrets);
	}

	if (iError != ERROR_SUCCESS)
	{
		return RegError(iError, sService, sError);
	}

	auto      sBinding  = Binding(sService, sKey);
	auto      Plain     = ToBlob(sValue);
	auto      Entropy   = ToBlob(sBinding);
	DATA_BLOB Encrypted {};

	if (!::CryptProtectData(&Plain, nullptr, &Entropy, nullptr, nullptr, CRYPTPROTECT_LOCAL_MACHINE | CRYPTPROTECT_UI_FORBIDDEN, &Encrypted))
	{
		sError = kFormat("cannot encrypt the secret: {}", KWindowsProcess::ErrorText(::GetLastError()));
		return KSecretStore::Failed;
	}

	std::unique_ptr<BYTE, LocalDeleter> EncryptedData(Encrypted.pbData);

	iError = ::RegSetValueExW(Secrets, sName.c_str(), 0, REG_BINARY, Encrypted.pbData, Encrypted.cbData);

	if (iError != ERROR_SUCCESS)
	{
		return RegError(iError, sService, sError);
	}

	return 0;

} // SaveSystemSecret

//-----------------------------------------------------------------------------
uint16_t LoadSystemSecret(KStringView sService, KStringView sKey, KString& sValue, KString& sError)
//-----------------------------------------------------------------------------
{
	auto sName = ValueName(sKey, sError);

	if (sName.empty())
	{
		return KSecretStore::InvalidInput;
	}

	RegKey  Secrets;
	KString sEncrypted;
	DWORD   iType  = 0;
	DWORD   iSize  = 0;
	auto    iError = OpenSecretsKey(sService, KEY_QUERY_VALUE, Secrets);

	if (iError == ERROR_SUCCESS)
	{
		// the size of the data
		iError = ::RegQueryValueExW(Secrets, sName.c_str(), nullptr, &iType, nullptr, &iSize);
	}

	if (iError == ERROR_SUCCESS && iSize > 0)
	{
		sEncrypted.resize(iSize);
		iError = ::RegQueryValueExW(Secrets, sName.c_str(), nullptr, &iType, reinterpret_cast<BYTE*>(&sEncrypted[0]), &iSize);
	}

	if (iError == ERROR_FILE_NOT_FOUND)
	{
		sError = "no secret with this key";
		return KSecretStore::NotFound;
	}

	if (iError != ERROR_SUCCESS)
	{
		return RegError(iError, sService, sError);
	}

	if (iType != REG_BINARY)
	{
		sError = "the value in the registry is not a secret of this class";
		return KSecretStore::Failed;
	}

	sEncrypted.resize(iSize);

	auto      sBinding  = Binding(sService, sKey);
	auto      Encrypted = ToBlob(sEncrypted);
	auto      Entropy   = ToBlob(sBinding);
	DATA_BLOB Plain {};

	if (!::CryptUnprotectData(&Encrypted, nullptr, &Entropy, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &Plain))
	{
		sError = kFormat("cannot decrypt the secret: {}", KWindowsProcess::ErrorText(::GetLastError()));
		return KSecretStore::Failed;
	}

	std::unique_ptr<BYTE, LocalDeleter> PlainData(Plain.pbData);

	sValue.assign(reinterpret_cast<const char*>(Plain.pbData), Plain.cbData);

	return 0;

} // LoadSystemSecret

//-----------------------------------------------------------------------------
uint16_t DeleteSystemSecret(KStringView sService, KStringView sKey, KString& sError)
//-----------------------------------------------------------------------------
{
	auto sName = ValueName(sKey, sError);

	if (sName.empty())
	{
		return KSecretStore::InvalidInput;
	}

	RegKey Secrets;
	auto   iError = OpenSecretsKey(sService, KEY_SET_VALUE | KEY_QUERY_VALUE, Secrets);

	if (iError == ERROR_FILE_NOT_FOUND)
	{
		return 0;
	}

	if (iError == ERROR_SUCCESS)
	{
		iError = ::RegDeleteValueW(Secrets, sName.c_str());
	}

	if (iError != ERROR_SUCCESS && iError != ERROR_FILE_NOT_FOUND)
	{
		return RegError(iError, sService, sError);
	}

	// The registry keys of a service go with its last secret. The key of the
	// service stays if it has anything else.
	if (IsEmptyKey(Secrets))
	{
		Secrets.Close();

		RegKey Service;
		auto   sPath = ServiceKeyPath(sService);

		if (::RegOpenKeyExW(HKEY_LOCAL_MACHINE, sPath.c_str(), 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &Service) == ERROR_SUCCESS
		 && ::RegDeleteKeyExW(Service, sSecretsKey, KEY_WOW64_64KEY, 0) == ERROR_SUCCESS
		 && IsEmptyKey(Service))
		{
			Service.Close();
			::RegDeleteKeyExW(HKEY_LOCAL_MACHINE, sPath.c_str(), KEY_WOW64_64KEY, 0);
		}
	}

	return 0;

} // DeleteSystemSecret

//-----------------------------------------------------------------------------
uint16_t ListSystemSecrets(KStringView sService, std::vector<KString>& Keys, KString& sError)
//-----------------------------------------------------------------------------
{
	RegKey Secrets;
	auto   iError = OpenSecretsKey(sService, KEY_QUERY_VALUE, Secrets);

	if (iError == ERROR_FILE_NOT_FOUND)
	{
		return 0;
	}

	if (iError != ERROR_SUCCESS)
	{
		return RegError(iError, sService, sError);
	}

	// with room for the zero at the end
	std::vector<wchar_t> Name(iMaxValueNameSize + 1);

	for (DWORD iIndex = 0;; ++iIndex)
	{
		DWORD iSize = static_cast<DWORD>(Name.size());
		DWORD iType = 0;

		iError = ::RegEnumValueW(Secrets, iIndex, Name.data(), &iSize, nullptr, &iType, nullptr, nullptr);

		if (iError == ERROR_NO_MORE_ITEMS)
		{
			break;
		}

		if (iError != ERROR_SUCCESS)
		{
			return RegError(iError, sService, sError);
		}

		// the default value of the key has no name
		if (iType == REG_BINARY && iSize > 0)
		{
			Keys.push_back(kutf::Convert<KString>(std::wstring(Name.data(), iSize)));
		}
	}

	return 0;

} // ListSystemSecrets

} // end of anonymous namespace

#else

// One file per secret, in a directory for root alone. On Linux the file is a
// credential of systemd, encrypted with the key of the host. On macOS it is
// the value itself.

namespace {

// a file name, and the name of a systemd credential, has at most this many bytes
constexpr std::size_t iMaxFileNameSize = 255;

//-----------------------------------------------------------------------------
// a service or a key as part of a file name: all bytes except ASCII letters,
// digits, '-', '_' and '~' are percent-encoded
KString FileNamePart(KStringView sName)
//-----------------------------------------------------------------------------
{
	KString sEncoded;
	kUrlEncode(sName, sEncoded);

	// The encoding leaves the dot as it is. In a file name it would make "." and
	// "..", a hidden file, and on Linux the end of the service.
	sEncoded.Replace(".", "%2E");

	return sEncoded;
}

#if defined(DEKAF2_IS_MACOS)

//-----------------------------------------------------------------------------
// a directory per service
KString SystemDirectory(KStringView sService)
//-----------------------------------------------------------------------------
{
	return kFormat("/Library/Application Support/{}/secrets", FileNamePart(sService));
}

//-----------------------------------------------------------------------------
// what the file names of a service start with
KString SystemFilePrefix(KStringView)
//-----------------------------------------------------------------------------
{
	return KString();
}

#else

// systemd-creds refuses a larger value, and systemd 252 fails to decrypt one
// that is only somewhat smaller than its limit of 1 MiB
constexpr std::size_t iMaxSystemValueSize = 512 * 1024;

//-----------------------------------------------------------------------------
// the directory in which systemd looks for encrypted credentials, for all services
KString SystemDirectory(KStringView)
//-----------------------------------------------------------------------------
{
	return "/etc/credstore.encrypted";
}

//-----------------------------------------------------------------------------
// what the file names of a service start with. FileNamePart() encodes a dot,
// so the dot ends the service.
KString SystemFilePrefix(KStringView sService)
//-----------------------------------------------------------------------------
{
	return kFormat("{}.", FileNamePart(sService));
}

//-----------------------------------------------------------------------------
// the kind and the description of a failed call of systemd-creds
// @param iExit the exit code
// @param sMessage what systemd-creds wrote to stderr
uint16_t CredsFailure(int iExit, KStringView sMessage, KString& sError)
//-----------------------------------------------------------------------------
{
	if (iExit == DEKAF2_POPEN_COMMAND_NOT_FOUND)
	{
		sError = "systemd-creds is not installed";
		return KSecretStore::NoStore;
	}

	if (sMessage.empty())
	{
		sError = kFormat("systemd-creds failed with exit code {}", iExit);
		return KSecretStore::Failed;
	}

	sError = sMessage;

	return KSecretStore::Failed;
}

#endif

//-----------------------------------------------------------------------------
// the file name of a secret, empty with the error set if it would be too long
KString SystemFileName(KStringView sService, KStringView sKey, KString& sError)
//-----------------------------------------------------------------------------
{
	auto sName = SystemFilePrefix(sService);
	sName += FileNamePart(sKey);

	if (sName.size() > iMaxFileNameSize)
	{
		sError = kFormat("the file name of a secret has at most {} bytes, this one would have {}", iMaxFileNameSize, sName.size());
		sName.clear();
	}

	return sName;
}

//-----------------------------------------------------------------------------
// sets the error if this process is not root
bool IsRoot(KString& sError)
//-----------------------------------------------------------------------------
{
	if (::geteuid() != 0)
	{
		sError = "the system scope needs root";
		return false;
	}

	return true;
}

//-----------------------------------------------------------------------------
uint16_t SaveSystemSecret(KStringView sService, KStringView sKey, KStringView sValue, KString& sError)
//-----------------------------------------------------------------------------
{
	if (!IsRoot(sError))
	{
		return KSecretStore::AccessDenied;
	}

	auto sName = SystemFileName(sService, sKey, sError);

	if (sName.empty())
	{
		return KSecretStore::InvalidInput;
	}

#if defined(DEKAF2_IS_LINUX)
	if (sValue.size() > iMaxSystemValueSize)
	{
		sError = kFormat("a secret in the system scope has at most {} bytes", iMaxSystemValueSize);
		return KSecretStore::TooLarge;
	}
#endif

	auto sDirectory = SystemDirectory(sService);

	if (!kDirExists(sDirectory))
	{
		// only the directory of the secrets is for root alone
		KString sParent = kDirname(sDirectory);

		if ((!kDirExists(sParent) && !kCreateDir(sParent)) || !kCreateDir(sDirectory, 0700))
		{
			sError = kFormat("cannot create the directory {}", sDirectory);
			return KSecretStore::Failed;
		}
	}

	// written next to the secret and then renamed, so that a failure leaves the old value
	static std::atomic<uint32_t> s_iCounter { 0 };

	auto sPath = kFormat("{}/{}", sDirectory, sName);
	auto sTemp = kFormat("{}/.{}-{}.tmp", sDirectory, kGetPid(), ++s_iCounter);

#if defined(DEKAF2_IS_LINUX)

	// The value goes to the stdin of systemd-creds, it is never an argument. This
	// side keeps its end of the pipe open to read the messages, so head ends the
	// input of systemd-creds after the value. Name, size and file are parameters
	// of the shell and not part of its command.
	std::vector<KString> Args;

	Args.emplace_back("/bin/sh");
	Args.emplace_back("-c");
	Args.emplace_back("head -c \"$2\" | systemd-creds encrypt --name=\"$1\" - \"$3\" 2>&1");
	Args.emplace_back("sh");
	Args.push_back(sName);
	Args.push_back(kFormat("{}", sValue.size()));
	Args.push_back(sTemp);

	KPipe Pipe;

	if (!Pipe.Open(std::move(Args), Environment()))
	{
		return CredsFailure(-1, KStringView{}, sError);
	}

	Pipe.Write(sValue);
	Pipe.Flush();

	KString sMessage;
	Pipe.ReadRemaining(sMessage);
	sMessage.Trim();

	int iExit = Pipe.Close();

	if (iExit != 0)
	{
		kRemoveFile(sTemp);
		return CredsFailure(iExit, sMessage, sError);
	}

	if (!kChangeMode(sTemp, 0600))
	{
		kRemoveFile(sTemp);
		sError = kFormat("cannot set the mode of {}", sTemp);
		return KSecretStore::Failed;
	}

#else

	if (!kWriteFile(sTemp, sValue, 0600))
	{
		kRemoveFile(sTemp);
		sError = kFormat("cannot write {}", sTemp);
		return KSecretStore::Failed;
	}

#endif

	if (!kRename(sTemp, sPath))
	{
		kRemoveFile(sTemp);
		sError = kFormat("cannot write {}", sPath);
		return KSecretStore::Failed;
	}

	return 0;

} // SaveSystemSecret

//-----------------------------------------------------------------------------
uint16_t LoadSystemSecret(KStringView sService, KStringView sKey, KString& sValue, KString& sError)
//-----------------------------------------------------------------------------
{
	if (!IsRoot(sError))
	{
		return KSecretStore::AccessDenied;
	}

	auto sName = SystemFileName(sService, sKey, sError);

	if (sName.empty())
	{
		return KSecretStore::InvalidInput;
	}

	auto sPath = kFormat("{}/{}", SystemDirectory(sService), sName);

	if (!kFileExists(sPath))
	{
		sError = "no secret with this key";
		return KSecretStore::NotFound;
	}

#if defined(DEKAF2_IS_LINUX)

	// stdout is the value alone. The name is part of the credential, and
	// systemd-creds refuses a file that was renamed.
	std::vector<KString> Args;

	Args.emplace_back("systemd-creds");
	Args.emplace_back("decrypt");
	Args.push_back(kFormat("--name={}", sName));
	Args.push_back(sPath);
	Args.emplace_back("-");

	KInPipe Pipe;
	Pipe.SetStderr(KInPipe::Stderr::Discard);

	if (!Pipe.Open(Args, Environment()))
	{
		return CredsFailure(-1, KStringView{}, sError);
	}

	KString sOutput;
	Pipe.ReadRemaining(sOutput);

	int iExit = Pipe.Close();

	if (iExit != 0)
	{
		// ask again for the reason, with stderr in the stream
		KString sMessage;
		int iAgain = Run(std::move(Args), sMessage);

		if (iAgain == 0)
		{
			// now it worked: the reason of the failure stays unknown
			return CredsFailure(iExit, KStringView{}, sError);
		}

		return CredsFailure(iAgain, sMessage, sError);
	}

	sValue = std::move(sOutput);

#else

	KString sContent;

	if (!kReadBinaryFile(sPath, sContent))
	{
		sError = kFormat("cannot read {}", sPath);
		return KSecretStore::Failed;
	}

	sValue = std::move(sContent);

#endif

	return 0;

} // LoadSystemSecret

//-----------------------------------------------------------------------------
uint16_t DeleteSystemSecret(KStringView sService, KStringView sKey, KString& sError)
//-----------------------------------------------------------------------------
{
	if (!IsRoot(sError))
	{
		return KSecretStore::AccessDenied;
	}

	auto sName = SystemFileName(sService, sKey, sError);

	if (sName.empty())
	{
		return KSecretStore::InvalidInput;
	}

	auto sDirectory = SystemDirectory(sService);
	auto sPath      = kFormat("{}/{}", sDirectory, sName);

	if (kFileExists(sPath) && !kRemoveFile(sPath))
	{
		sError = kFormat("cannot remove {}", sPath);
		return KSecretStore::Failed;
	}

#if defined(DEKAF2_IS_MACOS)
	// The directories of a service go with its last secret. rmdir() removes
	// only an empty directory.
	KString sParent = kDirname(sDirectory);

	if (::rmdir(sDirectory.c_str()) == 0)
	{
		::rmdir(sParent.c_str());
	}
#endif

	return 0;

} // DeleteSystemSecret

//-----------------------------------------------------------------------------
uint16_t ListSystemSecrets(KStringView sService, std::vector<KString>& Keys, KString& sError)
//-----------------------------------------------------------------------------
{
	if (!IsRoot(sError))
	{
		return KSecretStore::AccessDenied;
	}

	auto sDirectory = SystemDirectory(sService);

	if (!kDirExists(sDirectory))
	{
		return 0;
	}

	auto       sPrefix = SystemFilePrefix(sService);
	KDirectory Directory(sDirectory, KFileType::FILE);

	for (const auto& File : Directory)
	{
		KStringView sName = File.Filename();

		if (!sName.starts_with(sPrefix))
		{
			continue;
		}

		sName.remove_prefix(sPrefix.size());

		// A file of this class has the encoded key as the rest of its name. That
		// leaves out the files of other services, which have a dot in the rest,
		// and a file that is being written.
		KString sKey;
		kUrlDecode(sName, sKey);

		if (!sKey.empty() && FileNamePart(sKey) == sName)
		{
			Keys.push_back(std::move(sKey));
		}
	}

	return 0;

} // ListSystemSecrets

} // end of anonymous namespace

#endif

namespace {

//-----------------------------------------------------------------------------
bool IsText(KStringView sText)
//-----------------------------------------------------------------------------
{
	return !sText.contains('\0') && kutf::Valid(sText);
}

} // end of anonymous namespace

//-----------------------------------------------------------------------------
KSecretStore::KSecretStore(KString sService, Scope scope)
//-----------------------------------------------------------------------------
: m_sService(std::move(sService))
, m_Scope(scope)
{
} // ctor

//-----------------------------------------------------------------------------
bool KSecretStore::CheckService()
//-----------------------------------------------------------------------------
{
	if (m_sService.empty() || !IsText(m_sService) || m_sService.contains('\n') || m_sService.contains('\r'))
	{
		return SetError("the service of a secret store is not empty, and valid UTF-8 without zero bytes and line breaks", InvalidInput);
	}

	return true;

} // CheckService

//-----------------------------------------------------------------------------
bool KSecretStore::CheckKey(KStringView sKey)
//-----------------------------------------------------------------------------
{
	if (!CheckService())
	{
		return false;
	}

	if (sKey.empty() || !IsText(sKey) || sKey.contains('\n') || sKey.contains('\r'))
	{
		return SetError("the key of a secret is not empty, and valid UTF-8 without zero bytes and line breaks", InvalidInput);
	}

	return true;

} // CheckKey

//-----------------------------------------------------------------------------
bool KSecretStore::Save(KStringView sKey, KStringView sValue)
//-----------------------------------------------------------------------------
{
	ClearError();

	if (!CheckKey(sKey))
	{
		return false;
	}

	if (!IsText(sValue))
	{
		return SetError("a secret is valid UTF-8 without zero bytes", InvalidInput);
	}

	KString  sError;
	uint16_t iCode = 0;

	switch (m_Scope)
	{
		case Scope::User:
			iCode = SaveSecret(m_sService, sKey, sValue, sError);
			break;

		case Scope::System:
			iCode = SaveSystemSecret(m_sService, sKey, sValue, sError);
			break;
	}

	return iCode == 0 || SetError(sError, iCode);

} // Save

//-----------------------------------------------------------------------------
bool KSecretStore::Load(KStringView sKey, KString& sValue)
//-----------------------------------------------------------------------------
{
	ClearError();

	if (!CheckKey(sKey))
	{
		return false;
	}

	KString  sError;
	uint16_t iCode = 0;

	switch (m_Scope)
	{
		case Scope::User:
			iCode = LoadSecret(m_sService, sKey, sValue, sError);
			break;

		case Scope::System:
			iCode = LoadSystemSecret(m_sService, sKey, sValue, sError);
			break;
	}

	return iCode == 0 || SetError(sError, iCode);

} // Load

//-----------------------------------------------------------------------------
KString KSecretStore::Load(KStringView sKey)
//-----------------------------------------------------------------------------
{
	KString sValue;
	Load(sKey, sValue);

	return sValue;

} // Load

//-----------------------------------------------------------------------------
bool KSecretStore::Delete(KStringView sKey)
//-----------------------------------------------------------------------------
{
	ClearError();

	if (!CheckKey(sKey))
	{
		return false;
	}

	KString  sError;
	uint16_t iCode = 0;

	switch (m_Scope)
	{
		case Scope::User:
			iCode = DeleteSecret(m_sService, sKey, sError);
			break;

		case Scope::System:
			iCode = DeleteSystemSecret(m_sService, sKey, sError);
			break;
	}

	return iCode == 0 || SetError(sError, iCode);

} // Delete

//-----------------------------------------------------------------------------
std::vector<KString> KSecretStore::List()
//-----------------------------------------------------------------------------
{
	ClearError();

	std::vector<KString> Keys;

	if (!CheckService())
	{
		return Keys;
	}

	KString  sError;
	uint16_t iCode = 0;

	switch (m_Scope)
	{
		case Scope::User:
			iCode = ListSecrets(m_sService, Keys, sError);
			break;

		case Scope::System:
			iCode = ListSystemSecrets(m_sService, Keys, sError);
			break;
	}

	if (iCode != 0)
	{
		SetError(sError, iCode);
		Keys.clear();
	}

	return Keys;

} // List

DEKAF2_NAMESPACE_END
