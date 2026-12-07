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
	#include <string>
#elif defined(DEKAF2_IS_LINUX)
	#include <dekaf2/io/pipes/kinpipe.h>
	#include <dekaf2/io/pipes/kpipe.h>
#endif

DEKAF2_NAMESPACE_BEGIN

// Each platform has SaveSecret(), LoadSecret(), DeleteSecret() and ListSecrets().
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
uint16_t SaveSecret(KStringView sService, KStringView sKey, KStringView sValue, KString& sError)
//-----------------------------------------------------------------------------
{
	CFRef<CFMutableDictionaryRef> Query(SecretQuery(sService, sKey));
	CFRef<CFDataRef>              Data(CFDataCreate(kCFAllocatorDefault, reinterpret_cast<const UInt8*>(sValue.data()), static_cast<CFIndex>(sValue.size())));

	// update an existing item, else add one
	CFRef<CFMutableDictionaryRef> Update(CFDictionaryCreateMutable(kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks));
	CFDictionarySetValue(Update, kSecValueData, Data);

	auto Status = SecItemUpdate(Query, Update);

	if (Status == errSecItemNotFound)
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

namespace {

//-----------------------------------------------------------------------------
bool IsText(KStringView sText)
//-----------------------------------------------------------------------------
{
	return !sText.contains('\0') && kutf::Valid(sText);
}

} // end of anonymous namespace

//-----------------------------------------------------------------------------
KSecretStore::KSecretStore(KString sService)
//-----------------------------------------------------------------------------
: m_sService(std::move(sService))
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

	KString sError;
	auto iCode = SaveSecret(m_sService, sKey, sValue, sError);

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

	KString sError;
	auto iCode = LoadSecret(m_sService, sKey, sValue, sError);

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

	KString sError;
	auto iCode = DeleteSecret(m_sService, sKey, sError);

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

	KString sError;
	auto iCode = ListSecrets(m_sService, Keys, sError);

	if (iCode != 0)
	{
		SetError(sError, iCode);
		Keys.clear();
	}

	return Keys;

} // List

DEKAF2_NAMESPACE_END
