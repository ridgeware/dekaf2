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

#include <dekaf2/system/os/kkeepawake.h>
#include <dekaf2/core/format/kformat.h>
#include <dekaf2/core/strings/kstring.h>
#include <utility>

#if defined(DEKAF2_IS_MACOS)
	#include <CoreFoundation/CoreFoundation.h>
	#include <IOKit/pwr_mgt/IOPMLib.h>
#elif defined(DEKAF2_IS_WINDOWS)
	#include <dekaf2/core/strings/kutf.h>
	#include <dekaf2/system/process/bits/kwindowsprocess.h>
	#include <windows.h>
	#include <string>

	// dekaf2 builds with _WIN32_WINNT 0x0600 (Vista), and the SDK declares the
	// power requests only from 0x0601 on. kernel32 has them since Windows 7.
	#if _WIN32_WINNT < 0x0601
	extern "C"
	{
		WINBASEAPI HANDLE WINAPI PowerCreateRequest(PREASON_CONTEXT Context);
		WINBASEAPI BOOL   WINAPI PowerSetRequest   (HANDLE PowerRequest, POWER_REQUEST_TYPE RequestType);
		WINBASEAPI BOOL   WINAPI PowerClearRequest (HANDLE PowerRequest, POWER_REQUEST_TYPE RequestType);
	}
	#endif
#else
	#include <dekaf2/io/pipes/kpipe.h>
	#include <dekaf2/system/filesystem/kfilesystem.h>
	#include <dekaf2/system/os/ksystem.h>
	#include <vector>
#endif

DEKAF2_NAMESPACE_BEGIN

#if defined(DEKAF2_IS_MACOS)

static_assert(sizeof(IOPMAssertionID) == sizeof(uint32_t), "KKeepAwake keeps an IOPMAssertionID in a uint32_t");

#endif

//-----------------------------------------------------------------------------
// defined here, where the type of the member for Linux is complete
KKeepAwake::KKeepAwake() = default;
//-----------------------------------------------------------------------------

//-----------------------------------------------------------------------------
KKeepAwake::KKeepAwake(KStringView sReason, Keep keep)
//-----------------------------------------------------------------------------
{
	Acquire(sReason, keep);

} // ctor

//-----------------------------------------------------------------------------
KKeepAwake::~KKeepAwake()
//-----------------------------------------------------------------------------
{
	Release();

} // dtor

//-----------------------------------------------------------------------------
KKeepAwake::KKeepAwake(KKeepAwake&& other) noexcept
//-----------------------------------------------------------------------------
: KErrorBase(std::move(other))
#if defined(DEKAF2_IS_MACOS)
, m_iAssertion(std::exchange(other.m_iAssertion, 0))
#elif defined(DEKAF2_IS_WINDOWS)
, m_hRequest(std::exchange(other.m_hRequest, nullptr))
#else
, m_Inhibitor(std::move(other.m_Inhibitor))
#endif
{
} // move ctor

//-----------------------------------------------------------------------------
KKeepAwake& KKeepAwake::operator=(KKeepAwake&& other) noexcept
//-----------------------------------------------------------------------------
{
	if (this != &other)
	{
		Release();

		KErrorBase::operator=(std::move(other));

#if defined(DEKAF2_IS_MACOS)
		m_iAssertion = std::exchange(other.m_iAssertion, 0);
#elif defined(DEKAF2_IS_WINDOWS)
		m_hRequest   = std::exchange(other.m_hRequest, nullptr);
#else
		m_Inhibitor  = std::move(other.m_Inhibitor);
#endif
	}

	return *this;

} // move assignment

//-----------------------------------------------------------------------------
bool KKeepAwake::Acquire(KStringView sReason, Keep keep)
//-----------------------------------------------------------------------------
{
	ClearError();
	Release();

#if defined(DEKAF2_IS_MACOS)

	CFStringRef Type = nullptr;

	switch (keep)
	{
		case Keep::System:
			Type = kIOPMAssertionTypePreventUserIdleSystemSleep;
			break;

		case Keep::Display:
			Type = kIOPMAssertionTypePreventUserIdleDisplaySleep;
			break;
	}

	auto Reason = ::CFStringCreateWithBytes(kCFAllocatorDefault,
	                                        reinterpret_cast<const UInt8*>(sReason.data()),
	                                        static_cast<CFIndex>(sReason.size()),
	                                        kCFStringEncodingUTF8,
	                                        false);

	if (!Reason)
	{
		return SetError("the reason is not valid UTF-8", Failed);
	}

	IOPMAssertionID iAssertion = kIOPMNullAssertionID;
	auto            iResult    = ::IOPMAssertionCreateWithName(Type, kIOPMAssertionLevelOn, Reason, &iAssertion);

	::CFRelease(Reason);

	if (iResult != kIOReturnSuccess)
	{
		return SetError(kFormat("the power management refuses the assertion: 0x{:08x}", static_cast<uint32_t>(iResult)), Failed);
	}

	m_iAssertion = iAssertion;

	return true;

#elif defined(DEKAF2_IS_WINDOWS)

	auto sWideReason = kutf::Convert<std::wstring>(sReason);

	REASON_CONTEXT Context {};
	Context.Version                   = POWER_REQUEST_CONTEXT_VERSION;
	Context.Flags                     = POWER_REQUEST_CONTEXT_SIMPLE_STRING;
	Context.Reason.SimpleReasonString = &sWideReason[0];

	auto hRequest = ::PowerCreateRequest(&Context);

	if (hRequest == INVALID_HANDLE_VALUE || hRequest == nullptr)
	{
		return SetError(kFormat("cannot create a power request: {}", KWindowsProcess::ErrorText(::GetLastError())), Failed);
	}

	// a display that is on keeps the machine awake only together with the request for the system
	if (!::PowerSetRequest(hRequest, PowerRequestSystemRequired)
	 || (keep == Keep::Display && !::PowerSetRequest(hRequest, PowerRequestDisplayRequired)))
	{
		auto iError = ::GetLastError();
		::CloseHandle(hRequest);

		return SetError(kFormat("cannot set the power request: {}", KWindowsProcess::ErrorText(iError)), Failed);
	}

	m_hRequest = hRequest;

	return true;

#else

	switch (keep)
	{
		case Keep::System:
			break;

		case Keep::Display:
			return SetError("logind has no lock for the display", NotSupported);
	}

	// systemd-inhibit takes the lock, and then starts the command: a shell that
	// writes an empty line and becomes cat. The line tells that the lock is
	// held. cat ends when its stdin ends, which is when this object closes the
	// pipe or when this process ends, and systemd-inhibit ends with it.
	std::vector<KString> Args;

	Args.emplace_back("systemd-inhibit");
	Args.emplace_back("--what=sleep:idle");
	Args.emplace_back("--mode=block");
	Args.push_back(kFormat("--who={}", kBasename(kGetOwnPathname())));
	Args.push_back(kFormat("--why={}", sReason));
	Args.emplace_back("/bin/sh");
	Args.emplace_back("-c");
	Args.emplace_back("echo; exec cat");

	// the messages of systemd-inhibit are not translated in this locale
	static const std::vector<std::pair<KString, KString>> s_Environment {{ "LC_ALL", "C.UTF-8" }};

	auto Inhibitor = std::make_unique<KPipe>();

	// what systemd-inhibit has to say comes in the same stream as the line
	Inhibitor->SetStderr(KPipe::Stderr::Join);

	if (!Inhibitor->Open(std::move(Args), s_Environment))
	{
		return SetError("cannot start systemd-inhibit", Failed);
	}

	KString sLine;

	if (Inhibitor->ReadLine(sLine) && sLine.empty())
	{
		m_Inhibitor = std::move(Inhibitor);

		return true;
	}

	KString sMessage;
	Inhibitor->ReadRemaining(sMessage);
	sMessage.insert(0, sLine);
	sMessage.Trim();

	auto iExit = Inhibitor->Close();

	if (iExit == DEKAF2_POPEN_COMMAND_NOT_FOUND)
	{
		return SetError("systemd-inhibit is not installed", NotSupported);
	}

	if (sMessage.contains("Access denied"))
	{
		return SetError(kFormat("logind refuses the lock: {}", sMessage), AccessDenied);
	}

	if (sMessage.contains("connect to bus"))
	{
		return SetError(kFormat("logind does not run: {}", sMessage), NotSupported);
	}

	return SetError(kFormat("systemd-inhibit failed with exit code {}: {}", iExit, sMessage), Failed);

#endif

} // Acquire

//-----------------------------------------------------------------------------
void KKeepAwake::Release()
//-----------------------------------------------------------------------------
{
#if defined(DEKAF2_IS_MACOS)

	if (m_iAssertion != kIOPMNullAssertionID)
	{
		::IOPMAssertionRelease(m_iAssertion);
		m_iAssertion = kIOPMNullAssertionID;
	}

#elif defined(DEKAF2_IS_WINDOWS)

	if (m_hRequest)
	{
		// the requests end with their handle
		::CloseHandle(m_hRequest);
		m_hRequest = nullptr;
	}

#else

	if (m_Inhibitor)
	{
		// closes the stdin of cat, and ends what is left after the time
		m_Inhibitor->Close(chrono::seconds(5));
		m_Inhibitor.reset();
	}

#endif

} // Release

//-----------------------------------------------------------------------------
bool KKeepAwake::IsActive() const
//-----------------------------------------------------------------------------
{
#if defined(DEKAF2_IS_MACOS)
	return m_iAssertion != kIOPMNullAssertionID;
#elif defined(DEKAF2_IS_WINDOWS)
	return m_hRequest   != nullptr;
#else
	return m_Inhibitor  != nullptr;
#endif

} // IsActive

DEKAF2_NAMESPACE_END
