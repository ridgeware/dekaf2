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

#include <dekaf2/system/os/kscheduledtask.h>
#include <dekaf2/core/format/kformat.h>
#include <dekaf2/core/types/kctype.h>

#if defined(DEKAF2_IS_LINUX) || defined(DEKAF2_IS_MACOS)
	#include <dekaf2/system/os/bits/kservice_utils.h>
	#include <dekaf2/system/filesystem/kfilesystem.h>
	#include <dekaf2/system/os/ksystem.h>
	#include <unistd.h>
#endif

#ifdef DEKAF2_IS_MACOS
	#include <dekaf2/data/json/kjson.h>
#endif

DEKAF2_NAMESPACE_BEGIN

#if defined(DEKAF2_IS_LINUX) || defined(DEKAF2_IS_MACOS)

// paths, labels and the calls of systemctl and launchctl
using namespace detail::kservice;

namespace {

//-----------------------------------------------------------------------------
// true if the text has no control characters, and so fits into one line of a
// unit file and into a string of a plist
bool IsPlainText(KStringView sText)
//-----------------------------------------------------------------------------
{
	for (auto ch : sText)
	{
		if (static_cast<unsigned char>(ch) < 0x20 || ch == 0x7f)
		{
			return false;
		}
	}

	return true;

} // IsPlainText

//-----------------------------------------------------------------------------
// Checks the options that all systems refuse for the same reason, and sets
// sProgram to the program that is to run.
// @return the reason for a refusal, empty if there is none
KString CheckOptions(const KScheduledTask::Options& Opts, KString& sProgram)
//-----------------------------------------------------------------------------
{
	if (Opts.Schedule.HasError())
	{
		return kFormat("the schedule has an error: {}", Opts.Schedule.GetLastError());
	}

	if (Opts.Schedule.empty())
	{
		return "the schedule has no entries";
	}

	sProgram = Opts.sProgram.empty() ? kGetOwnPathname() : Opts.sProgram;

	if (!sProgram.starts_with("/") || !IsPlainText(sProgram))
	{
		return kFormat("the program needs an absolute path without control characters: {}", sProgram);
	}

	for (const auto& sArgument : Opts.Arguments)
	{
		if (!IsPlainText(sArgument))
		{
			return "an argument has a control character";
		}
	}

	if (!IsPlainText(Opts.sDescription))
	{
		return "the description has a control character";
	}

	if (!Opts.sRunAsUser.empty())
	{
		if (Opts.bUserScope)
		{
			return "a task of a user runs as that user";
		}

		if (!IsPlainText(Opts.sRunAsUser) || Opts.sRunAsUser.contains(" "))
		{
			return "the user to run as has a space or a control character";
		}
	}

	if (Opts.RandomDelay < KDuration::zero())
	{
		return "the random delay is negative";
	}

	return KString();

} // CheckOptions

} // end of anonymous namespace

#endif // DEKAF2_IS_LINUX || DEKAF2_IS_MACOS

#ifdef DEKAF2_IS_LINUX

namespace {

//-----------------------------------------------------------------------------
// Appends the value of a setting that takes specifiers, like Description=,
// with every % doubled.
void AppendValue(KString& sUnit, KStringView sValue)
//-----------------------------------------------------------------------------
{
	for (;;)
	{
		auto iPercent = sValue.find('%');

		if (iPercent == KStringView::npos)
		{
			sUnit += sValue;
			return;
		}

		// up to and including the %, then the second one
		sUnit += sValue.substr(0, iPercent + 1);
		sUnit += '%';
		sValue.remove_prefix(iPercent + 1);
	}

} // AppendValue

//-----------------------------------------------------------------------------
// Appends one word of ExecStart=: in double quotes, with what systemd reads
// inside of them made literal - the quote and the backslash, the specifiers
// and the variables.
void AppendWord(KString& sUnit, KStringView sWord)
//-----------------------------------------------------------------------------
{
	sUnit += '"';

	for (auto ch : sWord)
	{
		switch (ch)
		{
			case '"':
			case '\\':
				sUnit += '\\';
				sUnit += ch;
				break;

			case '%':
				sUnit += "%%";
				break;

			case '$':
				sUnit += "$$";
				break;

			default:
				sUnit += ch;
				break;
		}
	}

	sUnit += '"';

} // AppendWord

//-----------------------------------------------------------------------------
// the service unit that runs the program once
KString BuildServiceUnit(KStringView sName, const KScheduledTask::Options& Opts, KStringView sProgram)
//-----------------------------------------------------------------------------
{
	KString sUnit;

	sUnit += "# generated by dekaf2 KScheduledTask — do not edit by hand\n";
	sUnit += "[Unit]\n";
	sUnit += "Description=";
	AppendValue(sUnit, Opts.sDescription.empty() ? sName : KStringView(Opts.sDescription));
	sUnit += "\n\n";

	sUnit += "[Service]\n";
	sUnit += "Type=oneshot\n";
	sUnit += "ExecStart=";
	AppendWord(sUnit, sProgram);

	for (const auto& sArgument : Opts.Arguments)
	{
		sUnit += ' ';
		AppendWord(sUnit, sArgument);
	}

	sUnit += '\n';

	if (!Opts.sRunAsUser.empty())
	{
		// either "user" or "user:group"
		auto iColon = Opts.sRunAsUser.find(':');

		if (iColon == KString::npos)
		{
			kFormatAppend(sUnit, "User={}\n", Opts.sRunAsUser);
		}
		else
		{
			kFormatAppend(sUnit, "User={}\n",  Opts.sRunAsUser.substr(0, iColon));
			kFormatAppend(sUnit, "Group={}\n", Opts.sRunAsUser.substr(iColon + 1));
		}
	}

	return sUnit;

} // BuildServiceUnit

//-----------------------------------------------------------------------------
// the timer unit that starts the service unit of the same name
KString BuildTimerUnit(KStringView sName, const KScheduledTask::Options& Opts)
//-----------------------------------------------------------------------------
{
	KString sUnit;

	sUnit += "# generated by dekaf2 KScheduledTask — do not edit by hand\n";
	sUnit += "[Unit]\n";
	sUnit += "Description=";
	AppendValue(sUnit, Opts.sDescription.empty() ? sName : KStringView(Opts.sDescription));
	sUnit += "\n\n";

	sUnit += "[Timer]\n";

	for (const auto& sOnCalendar : ToOnCalendar(Opts.Schedule))
	{
		kFormatAppend(sUnit, "OnCalendar={}\n", sOnCalendar);
	}

	// systemd may start a timer up to a minute late without this
	sUnit += "AccuracySec=1s\n";
	kFormatAppend(sUnit, "Persistent={}\n", Opts.bCatchUp ? "true" : "false");

	if (Opts.bWakeSystem)
	{
		sUnit += "WakeSystem=true\n";
	}

	if (Opts.RandomDelay > KDuration::zero())
	{
		kFormatAppend(sUnit, "RandomizedDelaySec={}s\n", Opts.RandomDelay.seconds().count());
	}

	sUnit += "\n";
	sUnit += "[Install]\n";
	sUnit += "WantedBy=timers.target\n";

	return sUnit;

} // BuildTimerUnit

//-----------------------------------------------------------------------------
// stops and removes the units of a task, whatever of them is there
void RemoveUnits(KStringView sName, bool bUserScope)
//-----------------------------------------------------------------------------
{
	KString sOutput;
	auto    sTimer   = QuoteForShell(kFormat("{}.timer"  , sName));
	auto    sService = QuoteForShell(kFormat("{}.service", sName));

	SystemctlCapture(bUserScope, kFormat("disable --now {}", sTimer), sOutput);
	SystemctlCapture(bUserScope, kFormat("stop {}", sService), sOutput);
	// The file with the time of the last start. A systemd before 243 cannot do
	// this and leaves the file.
	SystemctlCapture(bUserScope, kFormat("clean --what=state {}", sTimer), sOutput);

	kRemoveFile(UnitFilePath(sName, bUserScope, ".timer"));
	kRemoveFile(UnitFilePath(sName, bUserScope, ".service"));

	SystemctlCapture(bUserScope, "daemon-reload", sOutput);
	// a timer that did not start stays listed as failed otherwise, like a service whose run failed
	SystemctlCapture(bUserScope, kFormat("reset-failed {} {}", sTimer, sService), sOutput);

} // RemoveUnits

//-----------------------------------------------------------------------------
// the output of systemctl show for some properties of a unit, with times in UTC
KString ShowProperties(bool bUserScope, KStringView sUnit, KStringView sProperties)
//-----------------------------------------------------------------------------
{
	KString sOutput;

	kSystem(kFormat("TZ=UTC systemctl{} show {} {} 2>/dev/null",
	                bUserScope ? " --user" : "",
	                QuoteForShell(sUnit),
	                sProperties),
	        sOutput);

	return sOutput;

} // ShowProperties

//-----------------------------------------------------------------------------
// the value of a property in the output of systemctl show, empty if it is not there
KStringView Property(KStringView sOutput, KStringView sName)
//-----------------------------------------------------------------------------
{
	auto Lines = sOutput.Split("\n");

	for (auto sLine : Lines)
	{
		if (sLine.size() > sName.size() && sLine.starts_with(sName) && sLine[sName.size()] == '=')
		{
			return sLine.substr(sName.size() + 1);
		}
	}

	return KStringView();

} // Property

//-----------------------------------------------------------------------------
// a time as systemctl show prints it in UTC: "Tue 2026-12-08 13:54:41 UTC"
// @return a time that is not ok() for a value that is none
KUnixTime ParseTime(KStringView sTime)
//-----------------------------------------------------------------------------
{
	return kParseTimestamp("??? YYYY-MM-DD hh:mm:ss zzz", sTime);

} // ParseTime

//-----------------------------------------------------------------------------
// Looks for the timer unit of a task with this name. A caller that is not root
// gets its own task first: it cannot change one of the system, and root can
// install one there with a name that a user already has.
// @return false if there is none. The unit of a KService does not count.
bool FindTask(KStringView sName, bool& bUserScope)
//-----------------------------------------------------------------------------
{
	bool bUserFirst = ::geteuid() != 0;

	for (auto bUser : { bUserFirst, !bUserFirst })
	{
		auto sTimerPath = UnitFilePath(sName, bUser, ".timer");

		if (!sTimerPath.empty() && kFileExists(sTimerPath))
		{
			bUserScope = bUser;
			return true;
		}
	}

	return false;

} // FindTask

} // end of anonymous namespace

#endif // DEKAF2_IS_LINUX

#ifdef DEKAF2_IS_MACOS

namespace {

//-----------------------------------------------------------------------------
// the domain of launchd for a scope: the login session of the user, or the system
KString Domain(bool bUserScope)
//-----------------------------------------------------------------------------
{
	return bUserScope ? kFormat("gui/{}", kGetUid()) : KString("system");

} // Domain

//-----------------------------------------------------------------------------
// the plist of the job
KString BuildTaskPlist(KStringView sLabel, const KScheduledTask::Options& Opts, KStringView sProgram, bool bUserScope)
//-----------------------------------------------------------------------------
{
	KJSON jPlist;

	jPlist["Label"] = sLabel;

	// launchd hands the strings to the program as they are, there is no shell
	KJSON jArguments = KJSON::array();
	jArguments.push_back(sProgram);

	for (const auto& sArgument : Opts.Arguments)
	{
		jArguments.push_back(sArgument);
	}

	jPlist["ProgramArguments"] = std::move(jArguments);

	KJSON jIntervals = KJSON::array();

	for (const auto& Interval : ToCalendarIntervals(Opts.Schedule))
	{
		KJSON jInterval = KJSON::object();

		auto AddField = [&jInterval](KStringView sKey, int8_t iValue)
		{
			if (iValue != CalendarInterval::Any)
			{
				jInterval[sKey] = static_cast<int>(iValue);
			}
		};

		AddField("Minute" , Interval.iMinute );
		AddField("Hour"   , Interval.iHour   );
		AddField("Day"    , Interval.iDay    );
		AddField("Weekday", Interval.iWeekday);

		jIntervals.push_back(std::move(jInterval));
	}

	jPlist["StartCalendarInterval"] = std::move(jIntervals);

	if (!Opts.sRunAsUser.empty())
	{
		// either "user" or "user:group"
		auto iColon = Opts.sRunAsUser.find(':');

		if (iColon == KString::npos)
		{
			jPlist["UserName"] = Opts.sRunAsUser;
		}
		else
		{
			jPlist["UserName"]  = Opts.sRunAsUser.substr(0, iColon);
			jPlist["GroupName"] = Opts.sRunAsUser.substr(iColon + 1);
		}
	}

	// launchd keeps no output of a job, so it goes to files as for a KService
	auto Logs = LogPaths(sLabel, bUserScope);

	if (!Logs.first.empty())
	{
		jPlist["StandardOutPath"]   = Logs.first;
		jPlist["StandardErrorPath"] = Logs.second;
	}

	return ToPlist(jPlist, "generated by dekaf2 KScheduledTask — do not edit by hand");

} // BuildTaskPlist

//-----------------------------------------------------------------------------
// The dictionaries of StartCalendarInterval in a plist file.
// @return empty if there is no such file or if it has none, as the plist of a KService
std::vector<CalendarInterval> ReadCalendarIntervals(KStringViewZ sPlistPath)
//-----------------------------------------------------------------------------
{
	std::vector<CalendarInterval> Intervals;

	KString sContents;

	if (!kFileExists(sPlistPath) || !kReadTextFile(sPlistPath, sContents))
	{
		return Intervals;
	}

	auto        jPlist     = FromPlist(sContents);
	const auto& jIntervals = jPlist("StartCalendarInterval");

	if (!jIntervals.is_array())
	{
		return Intervals;
	}

	for (const auto& jInterval : jIntervals)
	{
		if (!jInterval.is_object())
		{
			continue;
		}

		auto Field = [&jInterval](KStringView sKey) -> int8_t
		{
			const auto& jValue = jInterval(sKey);

			return jValue.is_number_integer() ? static_cast<int8_t>(jValue.Int64()) : static_cast<int8_t>(CalendarInterval::Any);
		};

		CalendarInterval Interval;

		Interval.iMinute  = Field("Minute" );
		Interval.iHour    = Field("Hour"   );
		Interval.iDay     = Field("Day"    );
		Interval.iWeekday = Field("Weekday");

		Intervals.push_back(Interval);
	}

	return Intervals;

} // ReadCalendarIntervals

//-----------------------------------------------------------------------------
// Looks for the plist of a task with this label. A caller that is not root
// gets its own task first: it cannot change one of the system, and root can
// install one there with a name that a user already has.
// @return false if there is none. The plist of a KService does not count.
bool FindTask(KStringView sLabel, bool& bUserScope)
//-----------------------------------------------------------------------------
{
	bool bUserFirst = ::geteuid() != 0;

	for (auto bUser : { bUserFirst, !bUserFirst })
	{
		auto sPlistPath = PlistPath(sLabel, bUser);

		if (!sPlistPath.empty() && !ReadCalendarIntervals(sPlistPath).empty())
		{
			bUserScope = bUser;
			return true;
		}
	}

	return false;

} // FindTask

#if DEKAF2_HAS_TIMEZONES
//-----------------------------------------------------------------------------
// The next time at which one of the dictionaries is due, in the time zone of
// the machine. launchd does not tell when it starts a job next.
// @return a time that is not ok() for dictionaries that this class does not write
KUnixTime NextStart(const std::vector<CalendarInterval>& Intervals)
//-----------------------------------------------------------------------------
{
	KSchedule Schedule;

	for (const auto& Interval : Intervals)
	{
		auto bAnyHour = Interval.iHour == CalendarInterval::Any;
		auto bAnyDay  = Interval.iDay == CalendarInterval::Any && Interval.iWeekday == CalendarInterval::Any;

		if (Interval.iMinute == CalendarInterval::Any || (bAnyHour && !bAnyDay))
		{
			return KUnixTime();
		}

		KTimeOfDay Time(chrono::hours(bAnyHour ? 0 : Interval.iHour) + chrono::minutes(Interval.iMinute));

		if (Interval.iWeekday != CalendarInterval::Any)
		{
			Schedule.Weekly({ chrono::weekday(static_cast<unsigned>(Interval.iWeekday)) }, Time);
		}
		else if (Interval.iDay != CalendarInterval::Any)
		{
			Schedule.Monthly({ static_cast<uint8_t>(Interval.iDay) }, Time);
		}
		else if (bAnyHour)
		{
			Schedule.EveryHours(1, static_cast<uint8_t>(Interval.iMinute));
		}
		else
		{
			Schedule.Daily(Time);
		}
	}

	if (Schedule.HasError())
	{
		return KUnixTime();
	}

	auto tNext = Schedule.Next(KLocalTime::now());

	return tNext.ok() ? tNext.to_unix() : KUnixTime();

} // NextStart
#endif

} // end of anonymous namespace

#endif // DEKAF2_IS_MACOS

//-----------------------------------------------------------------------------
KScheduledTask::KScheduledTask(KString sName)
//-----------------------------------------------------------------------------
: m_sName(std::move(sName))
{
} // ctor

//-----------------------------------------------------------------------------
bool KScheduledTask::CheckName()
//-----------------------------------------------------------------------------
{
	// the name becomes a part of file names and of the names of units and jobs
	static constexpr std::size_t iMaxName = 200;

	auto bValid = !m_sName.empty() && m_sName.size() <= iMaxName && KASCII::kIsAlNum(m_sName.front());

	for (auto ch : m_sName)
	{
		if (!KASCII::kIsAlNum(ch) && ch != '-' && ch != '_' && ch != '.')
		{
			bValid = false;
		}
	}

	if (!bValid)
	{
		return SetError("the name of a task has ASCII letters, digits, '-', '_' and '.', and starts with a letter or a digit", InvalidInput);
	}

	return true;

} // CheckName

//-----------------------------------------------------------------------------
bool KScheduledTask::Install(const Options& Opts)
//-----------------------------------------------------------------------------
{
	ClearError();

	if (!CheckName())
	{
		return false;
	}

#if defined(DEKAF2_IS_LINUX) || defined(DEKAF2_IS_MACOS)

	KString sProgram;
	auto    sReason = CheckOptions(Opts, sProgram);

	if (!sReason.empty())
	{
		return SetError(sReason, InvalidInput);
	}

	auto bUserScope = Opts.bUserScope;

	if (!bUserScope && ::geteuid() != 0)
	{
		return SetError("only root can install a task for the system", AccessDenied);
	}

#endif

#ifdef DEKAF2_IS_LINUX

	bool bInstalledForUser = false;

	if (FindTask(m_sName, bInstalledForUser) && bInstalledForUser != bUserScope)
	{
		return SetError(kFormat("the task '{}' is installed for the {}, uninstall it first", m_sName, bInstalledForUser ? "user" : "system"), Conflict);
	}

	auto sServicePath = UnitFilePath(m_sName, bUserScope, ".service");
	auto sTimerPath   = UnitFilePath(m_sName, bUserScope, ".timer");

	if (sTimerPath.empty())
	{
		return SetError("the user has no home directory for the units", Failed);
	}

	if (kFileExists(sServicePath) && !kFileExists(sTimerPath))
	{
		return SetError(kFormat("a service with the name '{}' is installed", m_sName), Conflict);
	}

	KString sDirectory(kDirname(sTimerPath));

	if (!kCreateDir(sDirectory))
	{
		return SetError(kFormat("cannot create the directory {}", sDirectory), Failed);
	}

	if (!kWriteFile(sServicePath, BuildServiceUnit(m_sName, Opts, sProgram))
	 || !kWriteFile(sTimerPath  , BuildTimerUnit  (m_sName, Opts)))
	{
		kRemoveFile(sTimerPath);
		kRemoveFile(sServicePath);
		return SetError(kFormat("cannot write the units {} and {}", sServicePath, sTimerPath), Failed);
	}

	KString sOutput;
	auto    sTimer = QuoteForShell(kFormat("{}.timer", m_sName));
	auto    iExit  = SystemctlCapture(bUserScope, "daemon-reload", sOutput);

	if (iExit == 0)
	{
		iExit = SystemctlCapture(bUserScope, kFormat("enable {}", sTimer), sOutput);
	}

	if (iExit == 0)
	{
		// restart, as a timer that runs keeps its old schedule
		iExit = SystemctlCapture(bUserScope, kFormat("restart {}", sTimer), sOutput);
	}

	if (iExit != 0)
	{
		RemoveUnits(m_sName, bUserScope);

		// the exit code of the shell for a command that it does not find
		if (iExit == 127)
		{
			return SetError("this machine has no systemd", NotSupported);
		}

		return SetError(kFormat("systemd does not take the task '{}': {}{}",
		                        m_sName,
		                        sOutput,
		                        Opts.bWakeSystem ? " (a timer that wakes the system needs CAP_WAKE_ALARM)" : ""),
		                Failed);
	}

	if (bUserScope && Opts.bEnableLinger && EnableLinger() == Linger::Failed)
	{
		RemoveUnits(m_sName, bUserScope);

		return SetError(kFormat("cannot switch on lingering for the user - run once: sudo loginctl enable-linger {}", kGetUsername(kGetUid())), Failed);
	}

	return true;

#elif defined(DEKAF2_IS_MACOS)

	if (Opts.bWakeSystem)
	{
		return SetError("launchd cannot wake the machine for a job", NotSupported);
	}

	if (Opts.RandomDelay > KDuration::zero())
	{
		return SetError("launchd has no random delay for a job", NotSupported);
	}

	if (!Opts.bCatchUp)
	{
		return SetError("launchd always starts a job whose time passed during sleep", NotSupported);
	}

	auto sLabel     = MakeLabel(m_sName);
	auto sPlistPath = PlistPath(sLabel, bUserScope);

	if (sPlistPath.empty())
	{
		return SetError("the user has no home directory for the plist", Failed);
	}

	auto sOtherPath = PlistPath(sLabel, !bUserScope);

	if (!sOtherPath.empty() && !ReadCalendarIntervals(sOtherPath).empty())
	{
		return SetError(kFormat("the task '{}' is installed for the {}, uninstall it first", m_sName, bUserScope ? "system" : "user"), Conflict);
	}

	if (kFileExists(sPlistPath) && ReadCalendarIntervals(sPlistPath).empty())
	{
		return SetError(kFormat("a service with the name '{}' is installed", m_sName), Conflict);
	}

	KString sDirectory(kDirname(sPlistPath));

	if (!kCreateDir(sDirectory))
	{
		return SetError(kFormat("cannot create the directory {}", sDirectory), Failed);
	}

	// the directory for the output of the job. launchd starts the job also without it.
	auto Logs = LogPaths(sLabel, bUserScope);

	if (!Logs.first.empty())
	{
		kCreateDir(KString(kDirname(Logs.first)));
	}

	if (!kWriteFile(sPlistPath, BuildTaskPlist(sLabel, Opts, sProgram, bUserScope)))
	{
		return SetError(kFormat("cannot write the plist {}", sPlistPath), Failed);
	}

	KString sOutput;
	auto    sDomain = Domain(bUserScope);

	// a job that is loaded keeps its old schedule, so it has to go first
	auto bWasLoaded = LaunchctlCapture(kFormat("bootout {}/{}", sDomain, QuoteForShell(sLabel)), sOutput) == 0;
	auto iExit      = LaunchctlCapture(kFormat("bootstrap {} {}", sDomain, QuoteForShell(sPlistPath)), sOutput);

	// launchd may need a moment until a job is gone, and refuses the new one until then
	for (int iRetry = 0; bWasLoaded && iExit != 0 && iRetry < 20; ++iRetry)
	{
		kSleep(chrono::milliseconds(100));
		iExit = LaunchctlCapture(kFormat("bootstrap {} {}", sDomain, QuoteForShell(sPlistPath)), sOutput);
	}

	if (iExit != 0)
	{
		kRemoveFile(sPlistPath);

		return SetError(kFormat("launchd does not take the task '{}' in the domain {}: {}", m_sName, sDomain, sOutput), Failed);
	}

	return true;

#else // DEKAF2_IS_WINDOWS

	(void)Opts;
	return SetError("KScheduledTask is not built for Windows yet", NotSupported);

#endif

} // Install

//-----------------------------------------------------------------------------
bool KScheduledTask::Uninstall()
//-----------------------------------------------------------------------------
{
	ClearError();

	if (!CheckName())
	{
		return false;
	}

#ifdef DEKAF2_IS_LINUX

	bool bUserScope = false;

	if (!FindTask(m_sName, bUserScope))
	{
		return SetError(kFormat("the task '{}' is not installed", m_sName), NotInstalled);
	}

	if (!bUserScope && ::geteuid() != 0)
	{
		return SetError("only root can remove a task of the system", AccessDenied);
	}

	RemoveUnits(m_sName, bUserScope);

	if (kFileExists(UnitFilePath(m_sName, bUserScope, ".timer")) || kFileExists(UnitFilePath(m_sName, bUserScope, ".service")))
	{
		return SetError(kFormat("cannot remove the units of the task '{}'", m_sName), Failed);
	}

	return true;

#elif defined(DEKAF2_IS_MACOS)

	auto sLabel     = MakeLabel(m_sName);
	bool bUserScope = false;

	if (!FindTask(sLabel, bUserScope))
	{
		return SetError(kFormat("the task '{}' is not installed", m_sName), NotInstalled);
	}

	if (!bUserScope && ::geteuid() != 0)
	{
		return SetError("only root can remove a task of the system", AccessDenied);
	}

	// fails for a job that is not loaded, which is as good
	KString sOutput;
	LaunchctlCapture(kFormat("bootout {}/{}", Domain(bUserScope), QuoteForShell(sLabel)), sOutput);

	auto sPlistPath = PlistPath(sLabel, bUserScope);

	if (!kRemoveFile(sPlistPath))
	{
		return SetError(kFormat("cannot remove the plist {}", sPlistPath), Failed);
	}

	// the output of the job
	auto Logs = LogPaths(sLabel, bUserScope);

	if (!Logs.first.empty())
	{
		kRemoveFile(Logs.first);
		kRemoveFile(Logs.second);
	}

	return true;

#else // DEKAF2_IS_WINDOWS

	return SetError("KScheduledTask is not built for Windows yet", NotSupported);

#endif

} // Uninstall

//-----------------------------------------------------------------------------
bool KScheduledTask::IsInstalled()
//-----------------------------------------------------------------------------
{
	ClearError();

	if (!CheckName())
	{
		return false;
	}

#ifdef DEKAF2_IS_LINUX

	bool bUserScope = false;

	return FindTask(m_sName, bUserScope);

#elif defined(DEKAF2_IS_MACOS)

	bool bUserScope = false;

	return FindTask(MakeLabel(m_sName), bUserScope);

#else // DEKAF2_IS_WINDOWS

	return SetError("KScheduledTask is not built for Windows yet", NotSupported);

#endif

} // IsInstalled

//-----------------------------------------------------------------------------
bool KScheduledTask::RunNow()
//-----------------------------------------------------------------------------
{
	ClearError();

	if (!CheckName())
	{
		return false;
	}

#ifdef DEKAF2_IS_LINUX

	bool bUserScope = false;

	if (!FindTask(m_sName, bUserScope))
	{
		return SetError(kFormat("the task '{}' is not installed", m_sName), NotInstalled);
	}

	KString sOutput;

	if (SystemctlCapture(bUserScope, kFormat("start --no-block {}", QuoteForShell(kFormat("{}.service", m_sName))), sOutput) != 0)
	{
		return SetError(kFormat("systemd does not start the task '{}': {}", m_sName, sOutput), Failed);
	}

	return true;

#elif defined(DEKAF2_IS_MACOS)

	auto sLabel     = MakeLabel(m_sName);
	bool bUserScope = false;

	if (!FindTask(sLabel, bUserScope))
	{
		return SetError(kFormat("the task '{}' is not installed", m_sName), NotInstalled);
	}

	KString sOutput;

	if (LaunchctlCapture(kFormat("kickstart {}/{}", Domain(bUserScope), QuoteForShell(sLabel)), sOutput) != 0)
	{
		return SetError(kFormat("launchd does not start the task '{}': {}", m_sName, sOutput), Failed);
	}

	return true;

#else // DEKAF2_IS_WINDOWS

	return SetError("KScheduledTask is not built for Windows yet", NotSupported);

#endif

} // RunNow

//-----------------------------------------------------------------------------
KScheduledTask::Status KScheduledTask::GetStatus()
//-----------------------------------------------------------------------------
{
	ClearError();

	Status status;

	if (!CheckName())
	{
		return status;
	}

#ifdef DEKAF2_IS_LINUX

	bool bUserScope = false;

	if (!FindTask(m_sName, bUserScope))
	{
		SetError(kFormat("the task '{}' is not installed", m_sName), NotInstalled);
		return status;
	}

	auto sTimer   = ShowProperties(bUserScope, kFormat("{}.timer", m_sName),
	                               "-p NextElapseUSecRealtime -p LastTriggerUSec");
	auto sService = ShowProperties(bUserScope, kFormat("{}.service", m_sName),
	                               "-p ExecMainStartTimestamp -p ExecMainExitTimestamp -p ExecMainCode -p ExecMainStatus -p ActiveState");

	if (sTimer.empty() || sService.empty())
	{
		SetError(kFormat("systemd does not show the task '{}'", m_sName), Failed);
		return status;
	}

	status.tNextStart = ParseTime(Property(sTimer, "NextElapseUSecRealtime"));
	status.tLastStart = ParseTime(Property(sService, "ExecMainStartTimestamp"));

	if (!status.tLastStart.ok())
	{
		// systemd forgets the run of a service with a restart, and keeps the last start by the timer
		status.tLastStart = ParseTime(Property(sTimer, "LastTriggerUSec"));
	}

	auto sActive = Property(sService, "ActiveState");

	status.bIsRunning = sActive == "activating" || sActive == "active";

	if (ParseTime(Property(sService, "ExecMainExitTimestamp")).ok())
	{
		// the code of the SIGCHLD: 1 for a process that exited, others for one that a signal ended
		auto iCode   = Property(sService, "ExecMainCode"  ).Int32();
		auto iStatus = Property(sService, "ExecMainStatus").Int32();

		status.iLastExitCode = (iCode == 1) ? iStatus : 128 + iStatus;
	}

	return status;

#elif defined(DEKAF2_IS_MACOS)

	auto sLabel     = MakeLabel(m_sName);
	bool bUserScope = false;

	if (!FindTask(sLabel, bUserScope))
	{
		SetError(kFormat("the task '{}' is not installed", m_sName), NotInstalled);
		return status;
	}

	KString sOutput;

	if (LaunchctlCapture(kFormat("print {}/{}", Domain(bUserScope), QuoteForShell(sLabel)), sOutput) != 0)
	{
		// the plist is there, but launchd has not loaded it: the job is not due at any time
		SetError(kFormat("launchd has not loaded the task '{}': {}", m_sName, sOutput), Failed);
		return status;
	}

	// The values of the job itself are in lines with one tab in front, as
	//	state = not running
	//	last exit code = 3
	// and "(never exited)" stands for a job that has not run. Apple does not
	// promise to keep this output as it is, so what is not found stays unknown.
	auto Lines = sOutput.Split("\n", "");

	for (auto sLine : Lines)
	{
		if (sLine.remove_prefix("\tstate = "))
		{
			status.bIsRunning = sLine == "running";
		}
		else if (sLine.remove_prefix("\tlast exit code = ") && !sLine.empty() && KASCII::kIsDigit(sLine.front()))
		{
			status.iLastExitCode = sLine.Int32();
		}
	}

#if DEKAF2_HAS_TIMEZONES
	status.tNextStart = NextStart(ReadCalendarIntervals(PlistPath(sLabel, bUserScope)));
#endif

	return status;

#else // DEKAF2_IS_WINDOWS

	SetError("KScheduledTask is not built for Windows yet", NotSupported);
	return status;

#endif

} // GetStatus

DEKAF2_NAMESPACE_END
