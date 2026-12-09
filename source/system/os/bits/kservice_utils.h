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

/// @file kservice_utils.h
/// What KService shares with other classes that register a program with the
/// service manager of the operating system: the paths of unit and plist files,
/// the launchd label, the detection of the scope of an installation, and the
/// calls of systemctl and launchctl, and the form of a KSchedule that systemd
/// and launchd take. Windows needs none of this.

#include <dekaf2/core/init/kdefinitions.h>
#include <dekaf2/core/strings/kstring.h>
#include <dekaf2/core/strings/kstringview.h>
#include <dekaf2/time/scheduler/kschedule.h>
#ifdef DEKAF2_IS_MACOS
	#include <dekaf2/data/json/kjson.h>
#endif
#include <cstdint>
#include <utility>
#include <vector>

DEKAF2_NAMESPACE_BEGIN

namespace detail {
namespace kservice {

#if defined(DEKAF2_IS_LINUX) || defined(DEKAF2_IS_MACOS)

/// Double-quote a value so it is safe to pass through /bin/sh. Uses dekaf2's
/// kEscapeForQuotedCommands() to backslash-escape shell metacharacters that
/// survive inside double quotes (", \, `, $, NUL). Used for both
/// systemctl (Linux) and launchctl (macOS) invocations.
KString QuoteForShell(KStringView sValue);

#endif // DEKAF2_IS_LINUX || DEKAF2_IS_MACOS

#ifdef DEKAF2_IS_LINUX

/// Directory of the systemd unit files under the requested scope. Returns an
/// empty string for user scope when $HOME cannot be resolved.
KString UnitDirectory(bool bUserScope);

/// Filesystem path of the systemd unit file for sServiceName under the
/// requested scope. Returns an empty string for user scope when $HOME cannot
/// be resolved. sSuffix is the type of the unit.
KString UnitFilePath(KStringView sServiceName, bool bUserScope, KStringView sSuffix = ".service");

/// Returns the scope of a previously-installed service by probing both the
/// system and the user unit-file locations. *pUserScope is set to the
/// detected scope (unchanged if nothing was found).
bool DetectInstalledScope(KStringView sServiceName, bool* pUserScope);

/// Run `systemctl [--user] <args>` synchronously, return its exit code.
int Systemctl(bool bUserScope, KStringView sArgs);

/// Run `systemctl [--user] <args>` synchronously, capture its stdout into
/// sOutputOut. Trailing whitespace is stripped so callers can compare against
/// "active", "inactive", etc.
int SystemctlCapture(bool bUserScope, KStringView sArgs, KString& sOutputOut);

/// the result of EnableLinger()
enum class Linger
{
	WasEnabled,  ///< lingering was enabled already
	Enabled,     ///< lingering is enabled now
	Failed       ///< lingering is not enabled and could not be enabled
};

/// Enable systemd lingering for the invoking user, so that their user manager,
/// and with it their units, runs from boot to shutdown instead of only while
/// the user has a login session. polkit allows this to a user for their own
/// account by default (org.freedesktop.login1.set-self-linger), a hardened
/// policy may deny it.
Linger EnableLinger();

/// The entries of a schedule as calendar expressions of systemd, one per
/// entry, for the OnCalendar= lines of a timer unit. A timer with several
/// lines is due when any of them is.
std::vector<KString> ToOnCalendar(const KSchedule& Schedule);

#endif // DEKAF2_IS_LINUX

#ifdef DEKAF2_IS_MACOS

/// Apply Apple's reverse-DNS label convention. If sServiceName already
/// contains a dot it is assumed to be a fully-qualified label and is passed
/// through unchanged; otherwise it is prefixed with "org.dekaf2." so it is
/// globally unique without the caller needing to care.
KString MakeLabel(KStringView sServiceName);

/// The reverse of MakeLabel(): the service name for a label. A label that
/// MakeLabel() made from a name without a dot loses the prefix "org.dekaf2."
/// again, any other label is the name.
KString LabelToName(KStringView sLabel);

/// Directory of the launchd plists under the requested scope. Returns an
/// empty string for user scope when $HOME cannot be resolved.
KString PlistDirectory(bool bUserScope);

/// Filesystem path of the launchd plist for sLabel under the requested scope.
/// Returns an empty string for user scope when $HOME cannot be resolved.
KString PlistPath(KStringView sLabel, bool bUserScope);

/// Stdout / stderr log paths used in the plist. First = stdout, second = stderr.
/// Empty pair if user-scope but $HOME cannot be resolved.
std::pair<KString, KString> LogPaths(KStringView sLabel, bool bUserScope);

/// Determine which scope holds the installed plist for sLabel by probing both
/// well-known locations. *pUserScope is set to the detected scope (unchanged
/// if nothing was found).
bool DetectInstalledScope(KStringView sLabel, bool* pUserScope);

/// Run `launchctl <args>` synchronously, return its exit code.
int Launchctl(KStringView sArgs);

/// Run `launchctl <args>` synchronously, capture its stdout. Trailing
/// whitespace is stripped.
int LaunchctlCapture(KStringView sArgs, KString& sOutputOut);

/// The text of an XML property list for a JSON value. An object becomes a
/// dict, an array an array, and a string, an integer, a floating point number
/// and a boolean the element of that type. A null value is left out, with its
/// key. sComment becomes a comment in front of the root element.
KString ToPlist(const KJSON& jPlist, KStringView sComment);

/// The JSON value for the text of an XML property list, the reverse of
/// ToPlist(). The elements date and data, which JSON does not have, become
/// strings.
/// @return null if the text is no property list
KJSON FromPlist(KStringView sPlist);

/// One dictionary of the StartCalendarInterval of a launchd job. A field that
/// is not set matches any value.
struct CalendarInterval
{
	/// the value of a field that is not set
	enum : int8_t { Any = -1 };

	int8_t iMinute  { Any };  ///< 0 to 59
	int8_t iHour    { Any };  ///< 0 to 23
	int8_t iDay     { Any };  ///< day of the month, 1 to 31
	int8_t iWeekday { Any };  ///< 0 is Sunday
};

/// The entries of a schedule as the dictionaries of a StartCalendarInterval.
/// launchd has no lists and no steps in a field, so an entry becomes one
/// dictionary per day of the week, per day of the month, or per hour.
std::vector<CalendarInterval> ToCalendarIntervals(const KSchedule& Schedule);

#endif // DEKAF2_IS_MACOS

} // end of namespace kservice
} // end of namespace detail

DEKAF2_NAMESPACE_END
