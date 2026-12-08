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

/// @file kkeepawake.h
/// keeps the machine from going to sleep while a job runs

#include <dekaf2/core/init/kdefinitions.h>
#include <dekaf2/core/errors/kerror.h>
#include <dekaf2/core/strings/kstringview.h>
#include <cstdint>

#ifdef DEKAF2_IS_LINUX
	#include <memory>
#endif

DEKAF2_NAMESPACE_BEGIN

#ifdef DEKAF2_IS_LINUX
class KPipe;
#endif

/// @addtogroup system_os
/// @{

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// Keeps the machine from going to sleep on its own for as long as the object
/// holds its lock: from Acquire() until Release() or the end of the object.
/// The operating system drops the lock when the process ends in any way.
/// Several objects can hold a lock at the same time.
///
/// @code
///     KKeepAwake Awake("nightly report");
///
///     if (!Awake.IsActive())
///     {
///         kPrintLine("the machine may go to sleep: {}", Awake.GetLastError());
///     }
///
///     // the job
/// @endcode
///
/// On macOS the lock is a power assertion, on Windows a power request, and on
/// Linux an inhibitor lock of logind for sleep and idle, held by the tool
/// systemd-inhibit as a child process.
///
/// The lock stops the sleep after a time without input. A sleep that the user
/// asks for (the menu, the power button, the lid) still happens on macOS and
/// Windows; on Linux logind refuses a request to suspend while the lock is
/// held. On Linux the lock needs systemd with logind, and logind grants it to
/// root and to the user of an active session.
///
/// Every method clears the last error when it starts. After a failure,
/// GetLastErrorCode() returns one of ErrorCode and GetLastError() a description.
class DEKAF2_PUBLIC KKeepAwake : public KErrorBase
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{

//----------
public:
//----------

	/// the kind of an error, as returned by GetLastErrorCode()
	enum ErrorCode : uint16_t
	{
		NotSupported = 1,  ///< the operating system has no such lock, or the service that grants it does not run
		AccessDenied,      ///< the operating system refuses the lock for this user
		Failed             ///< any other failure
	};

	/// what to keep awake
	enum class Keep
	{
		System,   ///< the machine, the display may switch off
		Display   ///< the machine and its display. Not on Linux.
	};

	//-----------------------------------------------------------------------------
	/// an object without a lock
	KKeepAwake();
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// Acquires a lock, see Acquire(). Check with IsActive().
	/// @param sReason why the machine has to stay awake
	/// @param keep what to keep awake, default Keep::System
	explicit KKeepAwake(KStringView sReason, Keep keep = Keep::System);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// releases the lock
	~KKeepAwake();
	//-----------------------------------------------------------------------------

	KKeepAwake(const KKeepAwake&) = delete;
	KKeepAwake& operator=(const KKeepAwake&) = delete;

	//-----------------------------------------------------------------------------
	/// takes over the lock of the other object
	KKeepAwake(KKeepAwake&& other) noexcept;
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// releases the lock of this object and takes over the one of the other
	KKeepAwake& operator=(KKeepAwake&& other) noexcept;
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// Acquire the lock. A lock that the object holds is released first.
	/// @param sReason why the machine has to stay awake, for the listings of the operating system
	/// @param keep what to keep awake, default Keep::System
	/// @return true if the object holds the lock now
	bool Acquire(KStringView sReason, Keep keep = Keep::System);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// release the lock, if the object holds one
	void Release();
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// @return true if the object holds a lock
	DEKAF2_NODISCARD
	bool IsActive() const;
	//-----------------------------------------------------------------------------

//----------
private:
//----------

#if defined(DEKAF2_IS_MACOS)
	uint32_t               m_iAssertion { 0 };       // an IOPMAssertionID, 0 for none
#elif defined(DEKAF2_IS_WINDOWS)
	void*                  m_hRequest   { nullptr }; // the handle of the power request
#else
	std::unique_ptr<KPipe> m_Inhibitor;              // systemd-inhibit, which holds the lock until its stdin ends
#endif

}; // KKeepAwake

/// @}

DEKAF2_NAMESPACE_END
