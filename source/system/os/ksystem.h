/*
//
// DEKAF(tm): Lighter, Faster, Smarter(tm)
//
// Copyright (c) 2017, Ridgeware, Inc.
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

/// @file ksystem.h
/// general system utilities for dekaf2

#include <dekaf2/core/strings/kstring.h>
#include <dekaf2/core/strings/kstringview.h>
#include <dekaf2/time/duration/kduration.h>
#include <dekaf2/net/address/kipaddress.h>        // remove when deleting deprecated kIsValidIPv4/kIsValidIPv6
#include <dekaf2/crypto/random/krandom.h>           // remove when all users have added krandom.h
#include <dekaf2/core/strings/bits/kstringviewz.h>
#include <locale>
#ifndef DEKAF2_IS_WINDOWS
	#include <sys/resource.h>
	#include <sys/utsname.h>   // for uname()
	#include <unistd.h>
#else
	using HANDLE = void*;
#endif
#if DEKAF2_HAS_INCLUDE(<pthread.h>)
	#include <pthread.h>
#else
	using pthread_t = void*;
#endif
#include <thread>

DEKAF2_NAMESPACE_BEGIN

/// @addtogroup system_os
/// @{

/// Get environment variable.
/// @param szEnvVar the environment variable's name
/// @param szDefault the default value to use if the environment variable is not found (default is the empty string)
/// @return the value of the environment variable, or @p szDefault if not found.
DEKAF2_NODISCARD DEKAF2_PUBLIC
KStringViewZ kGetEnv (KStringViewZ szEnvVar, KStringViewZ szDefault = "");

/// Set single environment variable. If value is empty, the variable will be removed.
/// @param szEnvVar the environment variable's name
/// @param szValue the environment variable's value
/// @return true on success
DEKAF2_PUBLIC
bool kSetEnv (KStringViewZ szEnvVar, KStringViewZ szValue);

/// Set multiple environment variables. If value is empty, the variable will be removed.
/// @param Environment a vector of a pair of KString name and values
/// @return true on success
DEKAF2_PUBLIC
bool kSetEnv (const std::vector<std::pair<KString, KString>>& Environment);

/// Unset environment variable.
/// @param szEnvVar the environment variable's name
/// @return true on success
DEKAF2_PUBLIC
bool kUnsetEnv (KStringViewZ szEnvVar);

/// Set operating system current working directory.
/// @param sPath the directory to be set
/// @return true on success
DEKAF2_PUBLIC
bool kSetCWD (KStringViewZ sPath);

/// Return operating system current working directory as a string.
DEKAF2_NODISCARD DEKAF2_PUBLIC
KString kGetCWD ();

/// alias to kGetCWD(): return operating system current working directory as a string.
DEKAF2_NODISCARD DEKAF2_PUBLIC
inline KString kcwd () { return kGetCWD(); }

/// Return user's home directory
DEKAF2_NODISCARD DEKAF2_PUBLIC
KString kGetHome();

/// Check if the current process is running inside a container (Docker, Podman, LXC, Kubernetes, systemd-nspawn).
/// The result is computed once and cached. Uses multiple detection methods: marker files (/.dockerenv,
/// /run/.containerenv), the 'container' environment variable, and /proc/1/cgroup runtime markers.
/// @returns true if running inside a container, false otherwise
DEKAF2_NODISCARD DEKAF2_PUBLIC
bool kIsInsideContainer();

/// Return the system's tmp directory
DEKAF2_NODISCARD DEKAF2_PUBLIC
KString kGetTemp();

/// Return current operating system user as a string.
DEKAF2_NODISCARD DEKAF2_PUBLIC
KString kGetWhoAmI ();

/// alias to kGetWhoami(): return current operating system user as a string.
DEKAF2_NODISCARD DEKAF2_PUBLIC
inline KString kwhoami () { return kGetWhoAmI(); }

/// Return operating system user name as a string.
DEKAF2_NODISCARD DEKAF2_PUBLIC
KString kGetUsername (uint32_t iUID);

/// Return operating system group name as a string.
DEKAF2_NODISCARD DEKAF2_PUBLIC
KString kGetGroupname (uint32_t iGID);

/// Return operating system hostname (or /etc/khostname if it exists) as a string.
/// @param bAllowKHostname check for /etc/khostname? default is true.
/// @return the hostname
DEKAF2_NODISCARD DEKAF2_PUBLIC
KStringViewZ kGetHostname (bool bAllowKHostname=true);

/// return process ID
DEKAF2_NODISCARD DEKAF2_PUBLIC
inline pid_t kGetPid()
{
	return getpid();
}

/// return parent process ID (0 on Windows, which has no direct equivalent)
DEKAF2_NODISCARD DEKAF2_PUBLIC
pid_t kGetPpid();

/// return thread ID
DEKAF2_NODISCARD DEKAF2_PUBLIC
uint64_t kGetTid();

/// Set the name of the calling thread, as shown by debugging tools like ps, top, or gdb.
/// Names longer than 15 characters get truncated on Linux and MacOS.
/// @param sName the new thread name
/// @return true on success
DEKAF2_PUBLIC
bool kSetThreadName (KStringView sName);

/// Get the name of the calling thread, as shown by debugging tools like ps, top, or gdb.
/// On Linux, unnamed threads inherit the process name - those report the empty string,
/// same as unnamed threads on the other platforms.
/// @return the thread's own name, or the empty string if the thread has no distinct name
DEKAF2_NODISCARD DEKAF2_PUBLIC
KString kGetThreadName ();

/// Remove the name of the calling thread. On Linux a new thread has the name of the
/// thread that created it, until this is called - kMakeThread() and KThreads do that
/// for their threads.
DEKAF2_PUBLIC
void kClearThreadName ();

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// Renames the calling thread for the lifetime of this object and restores the
/// previous name at destruction - shows the current work of a pool thread in
/// debugging tools like ps, top, or gdb (and in klog's thread column)
class DEKAF2_PUBLIC KThreadNameScope
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{

//------
public:
//------

	/// construct without renaming - call Rename() later
	KThreadNameScope () = default;
	/// rename the calling thread to @p sName (an empty name does nothing)
	KThreadNameScope (KStringView sName) { Rename(sName); }
	~KThreadNameScope () { Restore(); }

	KThreadNameScope(const KThreadNameScope&)            = delete;
	KThreadNameScope(KThreadNameScope&&)                 = delete;
	KThreadNameScope& operator=(const KThreadNameScope&) = delete;
	KThreadNameScope& operator=(KThreadNameScope&&)      = delete;

	/// rename the calling thread to @p sName (an empty name does nothing) - the name
	/// to restore is captured at the first effective Rename() only
	void Rename  (KStringView sName);
	/// restore the original thread name now instead of at destruction
	void Restore ();

//------
private:
//------

	KString m_sOldName;
	bool    m_bRestore { false };

}; // KThreadNameScope

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// A name that no other object of this class has at the same time. It consists
/// of a base name and the lowest number that is free for it. The number is free
/// again when the object gives back the name.
class DEKAF2_PUBLIC KUniqueName
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{

//------
public:
//------

	/// how the number is added to the base name
	enum class Format
	{
		Suffix, ///< 'name', 'name1', 'name2', .. - the first object has the base name itself
		Index,  ///< 'name0', 'name1', 'name2', .. - as for the names of devices
		Colon   ///< 'name:0', 'name:1', 'name:2', ..
	};

	/// construct without a name - call Acquire() later
	KUniqueName () = default;
	/// acquire a unique name for @p sBaseName (an empty base name acquires nothing)
	KUniqueName (KStringView sBaseName, Format format) { Acquire(sBaseName, format); }
	~KUniqueName () { Release(); }

	KUniqueName(const KUniqueName&)            = delete;
	KUniqueName(KUniqueName&&)                 = delete;
	KUniqueName& operator=(const KUniqueName&) = delete;
	KUniqueName& operator=(KUniqueName&&)      = delete;

	/// give back the current name, and acquire a unique name for @p sBaseName (an
	/// empty base name acquires nothing)
	void Acquire (KStringView sBaseName, Format format);
	/// give back the name now instead of at destruction
	void Release ();
	/// @return the unique name, or the empty string if none is acquired
	DEKAF2_NODISCARD
	const KString& GetName () const { return m_sName; }

//------
private:
//------

	KString     m_sName;
	KString     m_sBaseName;
	std::size_t m_iNumber { 0 };
	Format      m_Format  { Format::Suffix };

}; // KUniqueName

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// Gives the calling thread a name that no other thread has at the same time,
/// for the lifetime of this object - see KUniqueName for the names, and
/// KThreadNameScope for the renaming. klog shows the name of a thread in place
/// of its id, therefore two threads should not have the same name.
class DEKAF2_PUBLIC KUniqueThreadName
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{

//------
public:
//------

	/// construct without renaming - call Rename() later
	KUniqueThreadName () = default;
	/// rename the calling thread to a unique name for @p sBaseName (an empty base
	/// name does nothing)
	KUniqueThreadName (KStringView sBaseName, KUniqueName::Format format = KUniqueName::Format::Suffix) { Rename(sBaseName, format); }

	/// rename the calling thread to a unique name for @p sBaseName (an empty base
	/// name does nothing)
	void Rename (KStringView sBaseName, KUniqueName::Format format = KUniqueName::Format::Suffix);
	/// @return the unique name, or the empty string if the thread was not renamed
	DEKAF2_NODISCARD
	const KString& GetName () const { return m_Name.GetName(); }

//------
private:
//------

	// the scope is destroyed first: the thread no longer has the name when the
	// name is given back
	KUniqueName      m_Name;
	KThreadNameScope m_Scope;

}; // KUniqueThreadName

/// return own UID
DEKAF2_NODISCARD DEKAF2_PUBLIC
uint32_t kGetUid();

/// return own GID
DEKAF2_NODISCARD DEKAF2_PUBLIC
uint32_t kGetGid();

/// Execute the given command, redirect stdout and stderr into the given @p sOutput string.
/// @param sCommand the command to execute
/// @param sOutput gets filled with the output of the command
/// @return exit code of the command that was run: 0 is normally an indication of success.
DEKAF2_PUBLIC
int kSystem (KStringView sCommand, KStringRef& sOutput);

/// Execute the given command, redirect stdout and stderr into /dev/null.
/// @param sCommand the command to execute
/// @return exit code of the command that was run: 0 is normally an indication of success.
DEKAF2_PUBLIC
int kSystem (KStringView sCommand);

/// Sleep for the given KDuration
DEKAF2_PUBLIC
void kSleep(KDuration duration);

/// Returns the page size used on this CPU/MMU
DEKAF2_NODISCARD DEKAF2_PUBLIC
std::size_t kGetPageSize();

/// Returns the physical memory installed on this machine
DEKAF2_NODISCARD DEKAF2_PUBLIC
std::size_t kGetPhysicalMemory();

/// Returns count of physical, available CPUs
DEKAF2_NODISCARD DEKAF2_PUBLIC
uint16_t kGetCPUCount();

/// return the ID of the CPU currently used in a multi core system
DEKAF2_NODISCARD DEKAF2_PUBLIC
uint16_t kGetCPU();

/// set the CPU IDs on which the PROCESS shall run
/// @param CPUs a vector of CPU IDs to run on
/// @param forPid the process ID that should be attached, or 0 for the current process
/// @return true on success, false on failure
DEKAF2_PUBLIC
bool kSetProcessCPU(const std::vector<uint16_t>& CPUs, pid_t forPid = 0);

/// get the CPU IDs on which the THREAD shall run
/// @param forThread the pthread_t that is requested
/// @return a vector of CPU IDs to run on
DEKAF2_NODISCARD DEKAF2_PUBLIC
std::vector<uint16_t> kGetThreadCPU(const pthread_t& forThread);

/// get the CPU IDs on which the THREAD shall run
/// @param forThread the std::thread that is requested
/// @return a vector of CPU IDs to run on
DEKAF2_NODISCARD DEKAF2_PUBLIC
std::vector<uint16_t> kGetThreadCPU(std::thread& forThread);

/// get the CPU IDs on which this THREAD shall run
/// @return a vector of CPU IDs to run on
DEKAF2_NODISCARD DEKAF2_PUBLIC
std::vector<uint16_t> kGetThreadCPU();

/// set the CPU IDs on which the THREAD shall run
/// @param CPUs a vector of CPU IDs to run on
/// @param forTid the thread ID that should be attached
/// @return true on success, false on failure
DEKAF2_PUBLIC
bool kSetThreadCPU(const std::vector<uint16_t>& CPUs, const pthread_t& forThread);

/// set the CPU IDs on which the THREAD shall run
/// @param CPUs a vector of CPU IDs to run on
/// @param forTid the thread ID that should be attached
/// @return true on success, false on failure
DEKAF2_PUBLIC
bool kSetThreadCPU(const std::vector<uint16_t>& CPUs, std::thread& forThread);

/// set the CPU IDs on which this THREAD shall run
/// @param CPUs a vector of CPU IDs to run on
/// @return true on success, false on failure
DEKAF2_PUBLIC
bool kSetThreadCPU(const std::vector<uint16_t>& CPUs);

namespace detail {
DEKAF2_NODISCARD DEKAF2_PUBLIC
std::size_t TicksFromRusage(int who);
#if DEKAF2_IS_MACOS
/// the CPU time of the calling thread in microseconds - MacOS has no RUSAGE_THREAD
DEKAF2_NODISCARD DEKAF2_PUBLIC
std::size_t TicksFromThreadClock();
#endif
}

#ifdef DEKAF2_IS_WINDOWS
#ifndef RUSAGE_SELF
  #define RUSAGE_SELF     1
#endif
#ifndef RUSAGE_CHILDREN
  #define RUSAGE_CHILDREN 2
#endif
#ifndef RUSAGE_THREAD
  #define RUSAGE_THREAD   3
#endif
#endif

/// Returns process time for the calling thread in microseconds. Falls back to process time for the calling process on a system
/// that can not report the time of a thread
DEKAF2_NODISCARD DEKAF2_PUBLIC
inline std::size_t kGetMicroTicksPerThread()
{
#if DEKAF2_IS_MACOS
	return detail::TicksFromThreadClock();
#elif !defined(RUSAGE_THREAD)
	return detail::TicksFromRusage(RUSAGE_SELF);
#else
	return detail::TicksFromRusage(RUSAGE_THREAD);
#endif
}

/// Returns process time for the calling process in microseconds.
DEKAF2_NODISCARD DEKAF2_PUBLIC
inline std::size_t kGetMicroTicksPerProcess()
{
	return detail::TicksFromRusage(RUSAGE_SELF);
}

/// Returns process time for the children of the calling process in microseconds. Does not work on Windows
DEKAF2_NODISCARD DEKAF2_PUBLIC
inline std::size_t kGetMicroTicksPerChildProcesses()
{
	return detail::TicksFromRusage(RUSAGE_CHILDREN);
}

/// Set the global locale for all threads, set to environment preset if sLocale == empty. You should
/// in general leave the global locale untouched - the exception is a server application that does
/// not reply to the local user, but over the internet. In which case you may probably want to set
/// the global locale to en_US.UTF-8 (or any other UTF-8 locale if you prefer), and use _local_
/// locales for serving different regions.
/// @par sLocale the locale string to construct the std::locale from. Use a unicode aware locale.
/// @return true if locale could be set, false otherwise
DEKAF2_PUBLIC
bool kSetGlobalLocale(KStringViewZ sLocale = KStringViewZ{});

/// Set the global locale for all threads. You should
/// in general leave the global locale untouched - the exception is a server application that does
/// not reply to the local user, but over the internet. In which case you may probably want to set
/// the global locale to en_US.UTF-8 (or any other UTF-8 locale if you prefer), and use _local_
/// locales for serving different regions.
/// @par locale the std::locale value.
/// @return true if locale could be set, false otherwise
DEKAF2_PUBLIC
bool kSetGlobalLocale(const std::locale& locale);

/// @return the currently set global locale
DEKAF2_NODISCARD DEKAF2_PUBLIC
std::locale kGetGlobalLocale();

/// This is how you should in general work with locales - leaving the global locale untouched,
/// and operating with user specific local locales.
/// @param sLocale a string to lookup the locale. Normally in the form "en_US.UTF-8"
/// @param bThrow throw KException if locale is not available, defaults to false, in which
/// case the returned locale will be the default locale
/// @return a locale that matches the description in sLocale or the default locale
DEKAF2_NODISCARD DEKAF2_PUBLIC
std::locale kGetLocale(KStringViewZ sLocale = KStringViewZ{}, bool bThrow = false);

/// @return the decimal point in the given locale (defaults to the global locale)
DEKAF2_NODISCARD DEKAF2_PUBLIC
char kGetDecimalPoint(const std::locale& locale = std::locale());

/// @return the thousands separator in the given locale (defaults to the global locale)
DEKAF2_NODISCARD DEKAF2_PUBLIC
char kGetThousandsSeparator(const std::locale& locale = std::locale());

/// @return the full path name of the running exe
DEKAF2_NODISCARD DEKAF2_PUBLIC
const KString& kGetOwnPathname();

/// @return the full path name of a config directory for this application, located at
/// ~/.config/{{program name}}/ - inside a container, or without a home directory, at
/// /home/{{program name}}/
/// @param bCreateDirectory default true - if true, the directory will be created if not existing.
/// When creating the directory, the access will be restricted to the current user (mode 0700)
DEKAF2_NODISCARD DEKAF2_PUBLIC
const KString& kGetConfigPath(bool bCreateDirectory = true);

/// @return the full path name of a config directory with the given name, located as
/// kGetConfigPath() locates the one of the program: ~/.config/{{name}}/ or /home/{{name}}/
/// @param sName the name of the directory, for an application whose name differs from the
/// program name. An empty name selects the program name.
/// @param bCreateDirectory default true - if true, the directory will be created if not existing.
/// When creating the directory, the access will be restricted to the current user (mode 0700)
DEKAF2_NODISCARD DEKAF2_PUBLIC
KString kGetConfigPathFor(KStringView sName, bool bCreateDirectory = true);

#ifndef DEKAF2_IS_WINDOWS
// pretty useless on non-Windows, but declare for compatibility
using HANDLE = intptr_t;
#endif

/// @return a windows file handle for a file descriptor
DEKAF2_NODISCARD DEKAF2_PUBLIC
HANDLE kGetHandleFromFileDescriptor(int fd);

/// @return a file descriptor for a windows file handle (must be closed after use!)
DEKAF2_NODISCARD DEKAF2_PUBLIC
int kGetFileDescriptorFromHandle(HANDLE handle);

/// return the file name for a given file descriptor
/// @param fd file descriptor (int value)
/// @return file name for a given file descriptor, or empty string in case of error
DEKAF2_NODISCARD DEKAF2_PUBLIC
KString kGetFileNameFromFileDescriptor(int fd);

/// return the file name for a given file handle (although it works for non-Windows, use it in Windows environments only)
/// @param handle file handle
/// @return file name for a given file handle, or empty string in case of error
DEKAF2_NODISCARD DEKAF2_PUBLIC
KString kGetFileNameFromFileHandle(HANDLE handle);

/// holds size of a terminal window
struct DEKAF2_PUBLIC KTTYSize
{
	uint16_t lines   { 0 };
	uint16_t columns { 0 };
};

/// return column and line counts of the terminal with file descriptor @p fd
/// @param fd the file descriptor of a terminal window, default = stdout
/// @param iDefaultColumns default column count if not available, default = 80
/// @param iDefaultLines default line count if not available, default = 25
/// @return the size of the terminal with file descriptor  @p fd in a struct KTTYSize
DEKAF2_NODISCARD DEKAF2_PUBLIC
KTTYSize kGetTerminalSize(int fd =
#ifndef DEKAF2_IS_WINDOWS
                          STDOUT_FILENO
#else
                          STD_OUTPUT_HANDLE
#endif
                          , uint16_t iDefaultColumns = 80, uint16_t iDefaultLines = 25);

/// returns true if the argument points inside the preinitialized data segments of the program
/// image or one of its shared libraries loaded at program start (this is important to make a
/// difference e.g. between objects that persist, and those that can go away) - objects loaded
/// later through dlopen() are not covered, their constants count as dynamic
DEKAF2_NODISCARD DEKAF2_PUBLIC
bool kIsInsideDataSegment(const void* addr);

namespace detail {

//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// helper class to fetch the system info on construction
class KUNameBase
//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{

//------
public:
//------

	KUNameBase() noexcept;
	KUNameBase(const KUNameBase& other) noexcept;

#ifdef DEKAF2_IS_WINDOWS
	struct utsname
	{
		const char* sysname;
		char nodename[256];
		char release[1];
		char version[256];
		const char* machine;
	};
#endif

	utsname m_UTSName;

}; // KUNameBase

} // end of namespace detail

//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// access uname system info
class DEKAF2_PUBLIC KUName : private detail::KUNameBase
//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{

//------
public:
//------

	KUName() noexcept;
	KUName(const KUName& other) noexcept;

	/// name of OS
	KStringViewZ sysname;
	/// name of this network node
	KStringViewZ nodename;
	/// release level
	KStringViewZ release;
	/// version level
	KStringViewZ version;
	/// hardware type
	KStringViewZ machine;

}; // KUName

/// ping a hostname or ip address
/// @param sHostname the hostname  or ip addess to ping
/// @param Timeout timeout for the ping, defaults to 5 seconds
/// @returns the ping time, or KDuration::zero() on failure
DEKAF2_PUBLIC
KDuration kPing(KStringView sHostname, KDuration Timeout = chrono::seconds(5));

/// is the device with file descriptor @p fd a terminal or not (false for a pipe, a file or /dev/null)
/// @param fd the file descriptor, on Windows a GetStdHandle() identifier like STDOUT_FILENO
/// @returns true if terminal, false otherwise
DEKAF2_NODISCARD DEKAF2_PUBLIC
bool kIsTerminal(int fd);

/// is the current stdout a terminal or not (false when stdout is a pipe, a file or /dev/null)
/// @returns true if terminal, false otherwise
DEKAF2_NODISCARD DEKAF2_PUBLIC
bool kStdOutIsTerminal();

/// is the current stdin a terminal or not (false when stdin is a pipe, a file or /dev/null)
/// @returns true if terminal, false otherwise
DEKAF2_NODISCARD DEKAF2_PUBLIC
bool kStdInIsTerminal();

/// does this process have a controlling terminal - the terminal of its session, which sends
/// Ctrl-C and a hangup to it, also when stdin and stdout are redirected. False for a service,
/// a cron job or a daemon. On Windows: is this process attached to a console
/// @returns true if there is a controlling terminal, false otherwise
DEKAF2_NODISCARD DEKAF2_PUBLIC
bool kHasControllingTerminal();

/// returns the system uptime
DEKAF2_NODISCARD DEKAF2_PUBLIC
KDuration kGetUptime();

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// holds the system load averages for the 1, 5, and 15 minute intervals
class DEKAF2_PUBLIC KLoadAverage
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{

//------
public:
//------

	/// returns the 1 minute load average, or -1.0 if unavailable
	DEKAF2_NODISCARD
	double Get1Min () const noexcept { return m_LoadAvg[0]; }
	/// returns the 5 minute load average, or -1.0 if unavailable
	DEKAF2_NODISCARD
	double Get5Min () const noexcept { return m_LoadAvg[1]; }
	/// returns the 15 minute load average, or -1.0 if unavailable
	DEKAF2_NODISCARD
	double Get15Min() const noexcept { return m_LoadAvg[2]; }
	/// returns true if the load averages were successfully retrieved
	DEKAF2_NODISCARD
	bool   IsValid () const noexcept { return m_LoadAvg[0] >= 0.0; }

	/// queries the operating system for the current load averages
	DEKAF2_NODISCARD
	static KLoadAverage Create();

//------
private:
//------

	std::array<double, 3> m_LoadAvg {{ -1.0, -1.0, -1.0 }};

}; // KLoadAverage

/// returns the system load averages for the 1, 5, and 15 minute intervals
DEKAF2_NODISCARD DEKAF2_PUBLIC
KLoadAverage kGetLoadAverage();

/// Searches for an executable in the system's PATH, similar to the Unix 'which' command.
/// All directories in the PATH environment variable are searched.
/// @param sCommand the command name or path to search for
/// @return the full path to the executable if found, or an empty string if not found
DEKAF2_NODISCARD DEKAF2_PUBLIC
KString kWhich (KStringView sCommand);

/// DEPRECATED: use kIsIPv4Address() instead -
/// checks if an IP address is a IPv4 address like '1.2.3.4'
/// @param sAddress the string to test
/// @return true if sAddress holds an IPv4 numerical address
DEKAF2_NODISCARD DEKAF2_PUBLIC inline
bool kIsValidIPv4(KStringView sAddress)
{
	return kIsIPv4Address(sAddress);
}

/// DEPRECATED: use kIsIPv6Address() instead -
/// checks if an IP address is a IPv6 address without [] braces, like 'a0:ef::c425:12'
/// @param sAddress the string to test
/// @return true if sAddress holds an IPv6 numerical address
DEKAF2_NODISCARD DEKAF2_PUBLIC inline
bool kIsValidIPv6(KStringView sAddress)
{
	return kIsIPv6Address(sAddress, false);
}

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// Socket buffer limits as reported by the kernel. Zero = not determinable.
///
/// Linux sysctls:
///   - max:     net.core.wmem_max / rmem_max  (hard ceiling for SO_SNDBUF/SO_RCVBUF)
///   - default: net.core.wmem_default / rmem_default  (UDP)
///              net.ipv4.tcp_wmem[1] / tcp_rmem[1]    (TCP autotuning default)
///
/// macOS sysctls:
///   - max:     kern.ipc.maxsockbuf  (shared ceiling for send + recv)
///   - default: net.inet.{tcp,udp}.{send,recv}space
///
/// Windows has no kernel-level socket buffer tunables; all fields remain zero.
struct DEKAF2_PUBLIC KSocketBufferLimits
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{
	KSocketBufferLimits() = default;
	KSocketBufferLimits(bool bForUDP) { Read(bForUDP); }

	/// read the system buffer limits
	/// @param bForUDP if true, reads the system settings for UDP sockets, else for TCP sockets
	bool Read(bool bForUDP);

	uint64_t iSendMax     { 0 }; ///< SO_SNDBUF ceiling
	uint64_t iSendDefault { 0 }; ///< default send buffer (TCP: autotuning starting point)
	uint64_t iRecvMax     { 0 }; ///< SO_RCVBUF ceiling
	uint64_t iRecvDefault { 0 }; ///< default receive buffer (TCP: autotuning starting point)

}; // KSocketBufferLimits

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// POSIX shared memory limits as reported by the kernel. Zero = not determinable.
///
/// Linux: kernel.shmmax / shmall / shmmni
/// macOS: kern.sysv.shmmax / shmall / shmmni
/// Windows: no shmget(2) equivalent; all fields remain zero.
struct DEKAF2_PUBLIC KSharedMemoryLimits
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{
	KSharedMemoryLimits() = default;
	/// Construct and immediately read limits from the kernel.
	KSharedMemoryLimits(bool) { Read(); }

	/// Read current kernel POSIX shared memory limits into this object.
	bool Read();

	uint64_t iMaxSegmentBytes { 0 }; ///< max size of a single shmget() segment in bytes
	uint64_t iTotalPages      { 0 }; ///< total pages allocatable across all segments; multiply by kGetPageSize() for bytes
	uint64_t iMaxSegments     { 0 }; ///< max number of live shared memory identifiers

}; // KSharedMemoryLimits

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// File descriptor limits at kernel-global and per-process level.
///
/// Linux: fs.file-max (kernel) + RLIMIT_NOFILE (process)
/// macOS: kern.maxfiles (kernel) + RLIMIT_NOFILE (process)
/// Windows: all fields remain zero.
struct DEKAF2_PUBLIC KFileDescriptorLimits
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{
	KFileDescriptorLimits() = default;
	/// Construct and immediately read limits from the kernel.
	KFileDescriptorLimits(bool) { Read(); }

	/// Read current fd limits into this object.
	bool Read();

	/// Raise RLIMIT_NOFILE soft limit to @p iSoftLimit, clamped to the hard limit.
	/// Does not require elevated privileges as long as @p iSoftLimit ≤ hard limit.
	bool Set(uint64_t iSoftLimit);

	uint64_t iKernelMax   { 0 }; ///< system-wide ceiling (fs.file-max / kern.maxfiles)
	uint64_t iProcessSoft { 0 }; ///< RLIMIT_NOFILE soft — actual limit for this process
	uint64_t iProcessHard { 0 }; ///< RLIMIT_NOFILE hard — unprivileged raise ceiling

}; // KFileDescriptorLimits

/// @}

DEKAF2_NAMESPACE_END
