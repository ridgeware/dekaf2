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
#include <dekaf2/system/filesystem/kfilesystem.h>
#include <dekaf2/system/os/ksystem.h>
#include <algorithm>

#if defined(DEKAF2_IS_LINUX) || defined(DEKAF2_IS_MACOS)
	#include <dekaf2/system/os/bits/kservice_utils.h>
	#include <unistd.h>
#endif

#ifdef DEKAF2_IS_MACOS
	#include <dekaf2/data/json/kjson.h>
#endif

#ifdef DEKAF2_IS_WINDOWS
	#include <dekaf2/system/os/bits/kcom.h>
	#include <dekaf2/system/process/bits/kwindowsprocess.h>
	#include <taskschd.h>
	#include <ctime>
#endif

DEKAF2_NAMESPACE_BEGIN

namespace {

//-----------------------------------------------------------------------------
// true if the text has no control characters, and so fits into one line of a
// unit file, into a string of a plist and into a field of a task of Windows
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
// true for a name that a task can have: it becomes a part of file names and of
// the names of units and jobs
bool IsValidName(KStringView sName)
//-----------------------------------------------------------------------------
{
	static constexpr std::size_t iMaxName = 200;

	if (sName.empty() || sName.size() > iMaxName || !KASCII::kIsAlNum(sName.front()))
	{
		return false;
	}

	for (auto ch : sName)
	{
		if (!KASCII::kIsAlNum(ch) && ch != '-' && ch != '_' && ch != '.')
		{
			return false;
		}
	}

	return true;

} // IsValidName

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

#ifdef DEKAF2_IS_WINDOWS
	// a path on a drive or on a share
	auto bIsAbsolute = sProgram.starts_with("\\\\")
	                || (sProgram.size() > 2 && KASCII::kIsAlpha(sProgram[0]) && sProgram[1] == ':' && (sProgram[2] == '\\' || sProgram[2] == '/'));
#else
	auto bIsAbsolute = sProgram.starts_with("/");
#endif

	if (!bIsAbsolute || !IsPlainText(sProgram))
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

#ifdef DEKAF2_IS_WINDOWS
		// the name of an account can have spaces
		if (!IsPlainText(Opts.sRunAsUser))
		{
			return "the user to run as has a control character";
		}
#else
		if (!IsPlainText(Opts.sRunAsUser) || Opts.sRunAsUser.contains(" "))
		{
			return "the user to run as has a space or a control character";
		}
#endif
	}

	if (Opts.RandomDelay < KDuration::zero())
	{
		return "the random delay is negative";
	}

	return KString();

} // CheckOptions

//-----------------------------------------------------------------------------
// Writes the files of a task into a directory. After a failure none of them is
// left there, also not one that was there before.
// @return the path of the file that could not be written, empty on success
KString WriteFiles(const std::vector<KScheduledTask::File>& Files, KStringView sDirectory)
//-----------------------------------------------------------------------------
{
	for (const auto& File : Files)
	{
		auto sPath = kFormat("{}/{}", sDirectory, File.sName);

		if (!kWriteFile(sPath, File.sContents))
		{
			for (const auto& Other : Files)
			{
				kRemoveFile(kFormat("{}/{}", sDirectory, Other.sName));
			}

			return sPath;
		}
	}

	return KString();

} // WriteFiles

} // end of anonymous namespace

#if defined(DEKAF2_IS_LINUX) || defined(DEKAF2_IS_MACOS)

// paths, labels and the calls of systemctl and launchctl
using namespace detail::kservice;

namespace {

// The comment in a unit and in a plist of this class starts with this. List()
// takes a file with it as one of a task of this class.
constexpr KStringView sGeneratedBy = "generated by dekaf2 KScheduledTask";

//-----------------------------------------------------------------------------
// true if all of the files are in a directory, with the same contents
bool FilesAreIn(const std::vector<KScheduledTask::File>& Files, KStringView sDirectory)
//-----------------------------------------------------------------------------
{
	if (sDirectory.empty())
	{
		return false;
	}

	for (const auto& File : Files)
	{
		auto    sPath = kFormat("{}/{}", sDirectory, File.sName);
		KString sInstalled;

		if (!kFileExists(sPath) || !kReadTextFile(sPath, sInstalled) || sInstalled != File.sContents)
		{
			return false;
		}
	}

	return true;

} // FilesAreIn

} // end of anonymous namespace

#endif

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

	kFormatAppend(sUnit, "# {} — do not edit by hand\n", sGeneratedBy);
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

	kFormatAppend(sUnit, "# {} — do not edit by hand\n", sGeneratedBy);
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
// the files of a task: its service unit and its timer unit
std::vector<KScheduledTask::File> BuildFiles(KStringView sName, const KScheduledTask::Options& Opts, KStringView sProgram)
//-----------------------------------------------------------------------------
{
	std::vector<KScheduledTask::File> Files;

	Files.push_back({ kFormat("{}.service", sName), BuildServiceUnit(sName, Opts, sProgram) });
	Files.push_back({ kFormat("{}.timer"  , sName), BuildTimerUnit  (sName, Opts)           });

	return Files;

} // BuildFiles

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

	return ToPlist(jPlist, kFormat("{} — do not edit by hand", sGeneratedBy));

} // BuildTaskPlist

//-----------------------------------------------------------------------------
// the files of a task: the plist of its job
std::vector<KScheduledTask::File> BuildFiles(KStringView sName, const KScheduledTask::Options& Opts, KStringView sProgram)
//-----------------------------------------------------------------------------
{
	std::vector<KScheduledTask::File> Files;
	auto sLabel = MakeLabel(sName);

	Files.push_back({ kFormat("{}.plist", sLabel), BuildTaskPlist(sLabel, Opts, sProgram, Opts.bUserScope) });

	return Files;

} // BuildFiles

//-----------------------------------------------------------------------------
// @return the reason if launchd cannot provide an option, empty if it can
KString NotSupportedByLaunchd(const KScheduledTask::Options& Opts)
//-----------------------------------------------------------------------------
{
	if (Opts.bWakeSystem)
	{
		return "launchd cannot wake the machine for a job";
	}

	if (Opts.RandomDelay > KDuration::zero())
	{
		return "launchd has no random delay for a job";
	}

	if (!Opts.bCatchUp)
	{
		return "launchd always starts a job whose time passed during sleep";
	}

	return KString();

} // NotSupportedByLaunchd

//-----------------------------------------------------------------------------
// The dictionaries of StartCalendarInterval in the text of a plist.
// @return empty if it has none, as the plist of a KService
std::vector<CalendarInterval> ParseCalendarIntervals(KStringView sPlist)
//-----------------------------------------------------------------------------
{
	std::vector<CalendarInterval> Intervals;

	auto        jPlist     = FromPlist(sPlist);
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

} // ParseCalendarIntervals

//-----------------------------------------------------------------------------
// The dictionaries of StartCalendarInterval in a plist file.
// @return empty if there is no such file or if it has none, as the plist of a KService
std::vector<CalendarInterval> ReadCalendarIntervals(KStringViewZ sPlistPath)
//-----------------------------------------------------------------------------
{
	KString sContents;

	if (!kFileExists(sPlistPath) || !kReadTextFile(sPlistPath, sContents))
	{
		return {};
	}

	return ParseCalendarIntervals(sContents);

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

#ifdef DEKAF2_IS_WINDOWS

// scope objects for COM
using namespace detail::kcom;

namespace {

// The value of the field Source of a task that this class registered. Install()
// replaces only a task with it, and the other methods find only such a task.
constexpr KStringView sTaskSource = "dekaf2 KScheduledTask";

// the count of triggers that the Task Scheduler takes for one task
constexpr std::size_t iMaxTriggers = 48;

//-----------------------------------------------------------------------------
KString ErrorText(HRESULT hr)
//-----------------------------------------------------------------------------
{
	auto iError = static_cast<uint32_t>(hr);

	return kFormat("{} (0x{:08x})", KWindowsProcess::ErrorText(iError), iError);

} // ErrorText

//-----------------------------------------------------------------------------
// the kind of error for a call of the Task Scheduler that failed
KScheduledTask::ErrorCode ErrorCodeOf(HRESULT hr)
//-----------------------------------------------------------------------------
{
	if (hr == E_ACCESSDENIED)
	{
		return KScheduledTask::AccessDenied;
	}

	if (hr == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) || hr == HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND))
	{
		return KScheduledTask::NotInstalled;
	}

	return KScheduledTask::Failed;

} // ErrorCodeOf

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
// The connection to the Task Scheduler of this machine and its root folder,
// where the tasks of this class are
struct Scheduler
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{
	Scheduler()
	{
		Result = ::CoCreateInstance(CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&Service));

		if (SUCCEEDED(Result))
		{
			Result = Service->Connect(ComVariant(), ComVariant(), ComVariant(), ComVariant());
		}

		if (SUCCEEDED(Result))
		{
			Result = Service->GetFolder(ComString("\\"), &Root);
		}
	}

	// COM is the first member, as it has to end after the interfaces are released
	ComScope             Com;
	ComPtr<ITaskService> Service;
	ComPtr<ITaskFolder>  Root;
	HRESULT              Result { E_FAIL };

}; // Scheduler

//-----------------------------------------------------------------------------
// Reads the origin of a task from its definition.
// @param bIsOurs gets true if this class registered the task
// @param bUserScope gets true if the task runs in the login of a user
// @return the result of the calls
HRESULT ReadOrigin(const ComPtr<IRegisteredTask>& Task, bool& bIsOurs, bool& bUserScope)
//-----------------------------------------------------------------------------
{
	ComPtr<ITaskDefinition>   Definition;
	ComPtr<IRegistrationInfo> Info;
	ComPtr<IPrincipal>        Principal;
	ComString                 sSource;
	TASK_LOGON_TYPE           LogonType { TASK_LOGON_NONE };
	HRESULT                   hr;

	if (FAILED(hr = Task->get_Definition(&Definition))
	 || FAILED(hr = Definition->get_RegistrationInfo(&Info))
	 || FAILED(hr = Info->get_Source(&sSource))
	 || FAILED(hr = Definition->get_Principal(&Principal))
	 || FAILED(hr = Principal->get_LogonType(&LogonType)))
	{
		return hr;
	}

	bIsOurs    = sSource.str() == sTaskSource;
	bUserScope = LogonType == TASK_LOGON_INTERACTIVE_TOKEN;

	return S_OK;

} // ReadOrigin

//-----------------------------------------------------------------------------
// Looks for the task with a name.
// @param Task gets the task
// @param bIsOurs gets true if this class registered the task
// @param bUserScope gets true if the task runs in the login of a user
// @return the result of the lookup
HRESULT FindTask(const Scheduler& scheduler, KStringView sName, ComPtr<IRegisteredTask>& Task, bool& bIsOurs, bool& bUserScope)
//-----------------------------------------------------------------------------
{
	if (FAILED(scheduler.Result))
	{
		return scheduler.Result;
	}

	auto hr = scheduler.Root->GetTask(ComString(sName), &Task);

	if (FAILED(hr))
	{
		return hr;
	}

	return ReadOrigin(Task, bIsOurs, bUserScope);

} // FindTask

//-----------------------------------------------------------------------------
// Looks for the task with a name that this class registered. A task of another
// origin counts as not found.
// @param Task gets the task
// @return the result of the lookup
HRESULT FindOwnTask(const Scheduler& scheduler, KStringView sName, ComPtr<IRegisteredTask>& Task)
//-----------------------------------------------------------------------------
{
	bool bIsOurs    = false;
	bool bUserScope = false;
	auto hr         = FindTask(scheduler, sName, Task, bIsOurs, bUserScope);

	if (SUCCEEDED(hr) && !bIsOurs)
	{
		return HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
	}

	return hr;

} // FindOwnTask

//-----------------------------------------------------------------------------
// the description of a lookup that failed
KString LookupErrorText(KStringView sName, HRESULT hr)
//-----------------------------------------------------------------------------
{
	if (ErrorCodeOf(hr) == KScheduledTask::NotInstalled)
	{
		return kFormat("the task '{}' is not installed", sName);
	}

	return kFormat("the Task Scheduler does not show the task '{}': {}", sName, ErrorText(hr));

} // LookupErrorText

//-----------------------------------------------------------------------------
// Adds one trigger per entry of the schedule
HRESULT AddTriggers(const ComPtr<ITaskDefinition>& Definition, const KSchedule& Schedule, KDuration RandomDelay)
//-----------------------------------------------------------------------------
{
	ComPtr<ITriggerCollection> Triggers;
	HRESULT                    hr;

	if (FAILED(hr = Definition->get_Triggers(&Triggers)))
	{
		return hr;
	}

	auto      iDelaySeconds = RandomDelay.seconds().count();
	ComString sDelay(kFormat("PT{}S", iDelaySeconds));

	for (const auto& entry : Schedule.Entries())
	{
		ComPtr<ITrigger> Trigger;

		switch (entry.kind)
		{
			case KSchedule::Kind::Daily:
			case KSchedule::Kind::EveryHours:
			{
				ComPtr<IDailyTrigger> Daily;

				if (FAILED(hr = Triggers->Create(TASK_TRIGGER_DAILY, &Trigger))
				 || FAILED(hr = Trigger->QueryInterface(IID_PPV_ARGS(&Daily)))
				 || FAILED(hr = Daily->put_DaysInterval(1))
				 || (iDelaySeconds > 0 && FAILED(hr = Daily->put_RandomDelay(sDelay))))
				{
					return hr;
				}
				break;
			}

			case KSchedule::Kind::Weekly:
			{
				ComPtr<IWeeklyTrigger> Weekly;
				unsigned               iDays = 0;

				// a bit per day, the lowest for Sunday
				for (auto Weekday : entry.Weekdays)
				{
					iDays |= 1u << Weekday.c_encoding();
				}

				if (FAILED(hr = Triggers->Create(TASK_TRIGGER_WEEKLY, &Trigger))
				 || FAILED(hr = Trigger->QueryInterface(IID_PPV_ARGS(&Weekly)))
				 || FAILED(hr = Weekly->put_WeeksInterval(1))
				 || FAILED(hr = Weekly->put_DaysOfWeek(static_cast<short>(iDays)))
				 || (iDelaySeconds > 0 && FAILED(hr = Weekly->put_RandomDelay(sDelay))))
				{
					return hr;
				}
				break;
			}

			case KSchedule::Kind::Monthly:
			{
				ComPtr<IMonthlyTrigger> Monthly;
				long                    iDays = 0;

				// a bit per day, the lowest for the first of the month
				for (auto iDay : entry.Days)
				{
					iDays |= 1L << (iDay - 1);
				}

				// all twelve months
				if (FAILED(hr = Triggers->Create(TASK_TRIGGER_MONTHLY, &Trigger))
				 || FAILED(hr = Trigger->QueryInterface(IID_PPV_ARGS(&Monthly)))
				 || FAILED(hr = Monthly->put_MonthsOfYear(0xfff))
				 || FAILED(hr = Monthly->put_DaysOfMonth(iDays))
				 || (iDelaySeconds > 0 && FAILED(hr = Monthly->put_RandomDelay(sDelay))))
				{
					return hr;
				}
				break;
			}
		}

		auto bEveryHours = entry.kind == KSchedule::Kind::EveryHours;

		// The first start of the trigger: any day in the past, at the time of day
		// of the entry. A time without a zone is the local time of the machine.
		// The hours of an entry for every N hours count from midnight.
		ComString sStart(kFormat("2026-01-01T{:02}:{:02}:00",
		                         bEveryHours ? 0 : entry.Time.hours().count(),
		                         entry.Time.minutes().count()));

		if (FAILED(hr = Trigger->put_StartBoundary(sStart)))
		{
			return hr;
		}

		if (bEveryHours)
		{
			// the trigger of the day starts the task again every N hours, for one day
			ComPtr<IRepetitionPattern> Repetition;

			if (FAILED(hr = Trigger->get_Repetition(&Repetition))
			 || FAILED(hr = Repetition->put_Interval(ComString(kFormat("PT{}H", entry.iHours))))
			 || FAILED(hr = Repetition->put_Duration(ComString("P1D"))))
			{
				return hr;
			}
		}
	}

	return S_OK;

} // AddTriggers

//-----------------------------------------------------------------------------
// Registers the task, or replaces the one with the same name
HRESULT RegisterTask(const Scheduler& scheduler, KStringView sName, const KScheduledTask::Options& Opts, const KString& sProgram)
//-----------------------------------------------------------------------------
{
	// A task of a user runs in the login of the caller. A task of the system
	// runs as the system account, or as a user without a stored password (S4U).
	auto       LogonType = TASK_LOGON_INTERACTIVE_TOKEN;
	ComVariant User;

	if (!Opts.bUserScope)
	{
		LogonType = Opts.sRunAsUser.empty() ? TASK_LOGON_SERVICE_ACCOUNT : TASK_LOGON_S4U;
		User      = Opts.sRunAsUser.empty() ? KStringView("SYSTEM") : KStringView(Opts.sRunAsUser);
	}

	ComPtr<ITaskDefinition>   Definition;
	ComPtr<IRegistrationInfo> Info;
	ComPtr<IPrincipal>        Principal;
	ComPtr<ITaskSettings>     Settings;
	ComPtr<IActionCollection> Actions;
	ComPtr<IAction>           Action;
	ComPtr<IExecAction>       Exec;
	ComPtr<IRegisteredTask>   Registered;
	HRESULT                   hr;

	if (FAILED(hr = scheduler.Service->NewTask(0, &Definition))
	 || FAILED(hr = Definition->get_RegistrationInfo(&Info))
	 || FAILED(hr = Info->put_Source(ComString(sTaskSource)))
	 || FAILED(hr = Info->put_Description(ComString(Opts.sDescription.empty() ? sName : KStringView(Opts.sDescription))))
	 || FAILED(hr = Definition->get_Principal(&Principal))
	 || FAILED(hr = Principal->put_LogonType(LogonType))
	 || FAILED(hr = Definition->get_Settings(&Settings))
	 || FAILED(hr = Settings->put_StartWhenAvailable(Opts.bCatchUp ? VARIANT_TRUE : VARIANT_FALSE))
	 || FAILED(hr = Settings->put_WakeToRun(Opts.bWakeSystem ? VARIANT_TRUE : VARIANT_FALSE))
	 // the defaults of the Task Scheduler do not start a task on battery, and end a run after three days
	 || FAILED(hr = Settings->put_DisallowStartIfOnBatteries(VARIANT_FALSE))
	 || FAILED(hr = Settings->put_StopIfGoingOnBatteries(VARIANT_FALSE))
	 || FAILED(hr = Settings->put_ExecutionTimeLimit(ComString("PT0S")))
	 || FAILED(hr = AddTriggers(Definition, Opts.Schedule, Opts.RandomDelay))
	 || FAILED(hr = Definition->get_Actions(&Actions))
	 || FAILED(hr = Actions->Create(TASK_ACTION_EXEC, &Action))
	 || FAILED(hr = Action->QueryInterface(IID_PPV_ARGS(&Exec)))
	 // quotes for a path with spaces, and the arguments as the program gets them in its argv
	 || FAILED(hr = Exec->put_Path(ComString(KWindowsProcess::CommandLine({ sProgram }))))
	 || FAILED(hr = Exec->put_Arguments(ComString(KWindowsProcess::CommandLine(Opts.Arguments)))))
	{
		return hr;
	}

	return scheduler.Root->RegisterTaskDefinition(ComString(sName),
	                                              Definition.get(),
	                                              TASK_CREATE_OR_UPDATE,
	                                              User,
	                                              ComVariant(),
	                                              LogonType,
	                                              ComVariant(""),
	                                              &Registered);

} // RegisterTask

//-----------------------------------------------------------------------------
// Converts a time of the Task Scheduler, which is local time.
// @return the time, not ok() for the dates that stand for no time (the zero
// date, and a day of 1999 for a task that has not run)
KUnixTime ToUnixTime(DATE Date)
//-----------------------------------------------------------------------------
{
	SYSTEMTIME Local;
	SYSTEMTIME UTC;

	if (!::VariantTimeToSystemTime(Date, &Local)
	 || Local.wYear < 2000
	 || !::TzSpecificLocalTimeToSystemTime(nullptr, &Local, &UTC))
	{
		return KUnixTime();
	}

	std::tm tm {};

	tm.tm_year = UTC.wYear  - 1900;
	tm.tm_mon  = UTC.wMonth - 1;
	tm.tm_mday = UTC.wDay;
	tm.tm_hour = UTC.wHour;
	tm.tm_min  = UTC.wMinute;
	tm.tm_sec  = UTC.wSecond;

	return KUnixTime::from_tm(tm);

} // ToUnixTime

} // end of anonymous namespace

#endif // DEKAF2_IS_WINDOWS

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
	if (!IsValidName(m_sName))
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

	KString sProgram;
	auto    sReason = CheckOptions(Opts, sProgram);

	if (!sReason.empty())
	{
		return SetError(sReason, InvalidInput);
	}

	auto bUserScope = Opts.bUserScope;

#if defined(DEKAF2_IS_LINUX) || defined(DEKAF2_IS_MACOS)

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

	auto sDirectory = UnitDirectory(bUserScope);

	if (!kCreateDir(sDirectory))
	{
		return SetError(kFormat("cannot create the directory {}", sDirectory), Failed);
	}

	// the files that GetFiles() hands out
	if (!WriteFiles(BuildFiles(m_sName, Opts, sProgram), sDirectory).empty())
	{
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

	auto sNotSupported = NotSupportedByLaunchd(Opts);

	if (!sNotSupported.empty())
	{
		return SetError(sNotSupported, NotSupported);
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

	auto sDirectory = PlistDirectory(bUserScope);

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

	// the file that GetFiles() hands out
	if (!WriteFiles(BuildFiles(m_sName, Opts, sProgram), sDirectory).empty())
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

	if (Opts.Schedule.Entries().size() > iMaxTriggers)
	{
		return SetError(kFormat("the Task Scheduler takes a schedule with up to {} entries", iMaxTriggers), NotSupported);
	}

	Scheduler scheduler;
	bool      bReplaces = false;

	{
		ComPtr<IRegisteredTask> Installed;
		bool                    bIsOurs           = false;
		bool                    bInstalledForUser = false;
		auto                    hr                = FindTask(scheduler, m_sName, Installed, bIsOurs, bInstalledForUser);

		if (SUCCEEDED(hr))
		{
			if (!bIsOurs)
			{
				return SetError(kFormat("the Task Scheduler has a task with the name '{}' that this class has not registered", m_sName), Conflict);
			}

			if (bInstalledForUser != bUserScope)
			{
				return SetError(kFormat("the task '{}' is installed for the {}, uninstall it first", m_sName, bInstalledForUser ? "user" : "system"), Conflict);
			}

			bReplaces = true;
		}
		else if (ErrorCodeOf(hr) != NotInstalled)
		{
			return SetError(LookupErrorText(m_sName, hr), ErrorCodeOf(hr));
		}
	}

	auto hr = RegisterTask(scheduler, m_sName, Opts, sProgram);

	if (FAILED(hr))
	{
		if (bReplaces)
		{
			scheduler.Root->DeleteTask(ComString(m_sName), 0);
		}

		if (hr == E_ACCESSDENIED && !bUserScope)
		{
			return SetError("only an elevated process can install a task for the system", AccessDenied);
		}

		return SetError(kFormat("the Task Scheduler does not take the task '{}': {}", m_sName, ErrorText(hr)), hr == E_ACCESSDENIED ? AccessDenied : Failed);
	}

	return true;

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

	Scheduler               scheduler;
	ComPtr<IRegisteredTask> Task;
	auto                    hr = FindOwnTask(scheduler, m_sName, Task);

	if (FAILED(hr))
	{
		return SetError(LookupErrorText(m_sName, hr), ErrorCodeOf(hr));
	}

	// ends a run in progress, which would go on without its task
	Task->Stop(0);

	hr = scheduler.Root->DeleteTask(ComString(m_sName), 0);

	if (FAILED(hr))
	{
		return SetError(kFormat("the Task Scheduler does not remove the task '{}': {}", m_sName, ErrorText(hr)), hr == E_ACCESSDENIED ? AccessDenied : Failed);
	}

	return true;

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

	Scheduler               scheduler;
	ComPtr<IRegisteredTask> Task;
	auto                    hr = FindOwnTask(scheduler, m_sName, Task);

	if (FAILED(hr) && ErrorCodeOf(hr) != NotInstalled)
	{
		return SetError(LookupErrorText(m_sName, hr), ErrorCodeOf(hr));
	}

	return SUCCEEDED(hr);

#endif

} // IsInstalled

//-----------------------------------------------------------------------------
std::vector<KScheduledTask::File> KScheduledTask::GetFiles(const Options& Opts)
//-----------------------------------------------------------------------------
{
	ClearError();

	std::vector<File> Files;

	if (!CheckName())
	{
		return Files;
	}

	KString sProgram;
	auto    sReason = CheckOptions(Opts, sProgram);

	if (!sReason.empty())
	{
		SetError(sReason, InvalidInput);
		return Files;
	}

#ifdef DEKAF2_IS_LINUX

	Files = BuildFiles(m_sName, Opts, sProgram);

#elif defined(DEKAF2_IS_MACOS)

	auto sNotSupported = NotSupportedByLaunchd(Opts);

	if (!sNotSupported.empty())
	{
		SetError(sNotSupported, NotSupported);
		return Files;
	}

	Files = BuildFiles(m_sName, Opts, sProgram);

#else // DEKAF2_IS_WINDOWS

	SetError("a task of the Task Scheduler has no files", NotSupported);

#endif

	return Files;

} // GetFiles

//-----------------------------------------------------------------------------
bool KScheduledTask::Export(const Options& Opts, KStringViewZ sDirectory)
//-----------------------------------------------------------------------------
{
	// clears the error, and sets it for what cannot be exported
	auto Files = GetFiles(Opts);

	if (Files.empty())
	{
		return false;
	}

	if (!kCreateDir(sDirectory))
	{
		return SetError(kFormat("cannot create the directory {}", sDirectory), Failed);
	}

	auto sNotWritten = WriteFiles(Files, sDirectory);

	if (!sNotWritten.empty())
	{
		return SetError(kFormat("cannot write {}", sNotWritten), Failed);
	}

	return true;

} // Export

//-----------------------------------------------------------------------------
bool KScheduledTask::IsInstalledAs(const Options& Opts)
//-----------------------------------------------------------------------------
{
	// clears the error, and sets it for options that cannot be installed
	auto Files = GetFiles(Opts);

	if (Files.empty())
	{
		return false;
	}

#ifdef DEKAF2_IS_LINUX

	if (!FilesAreIn(Files, UnitDirectory(Opts.bUserScope)))
	{
		return false;
	}

	// A timer that is switched off, or that systemd has not started, is not as
	// Install() leaves it. Neither are units whose files were replaced after
	// systemd loaded them: it goes on with what it loaded until it is told to
	// load again. The service unit is asked as well, as each unit only tells
	// about its own file.
	auto sTimer   = ShowProperties(Opts.bUserScope, kFormat("{}.timer", m_sName),
	                               "-p UnitFileState -p ActiveState -p NeedDaemonReload");
	auto sService = ShowProperties(Opts.bUserScope, kFormat("{}.service", m_sName),
	                               "-p NeedDaemonReload");

	return Property(sTimer  , "UnitFileState"   ) == "enabled"
	    && Property(sTimer  , "ActiveState"     ) == "active"
	    && Property(sTimer  , "NeedDaemonReload") == "no"
	    && Property(sService, "NeedDaemonReload") == "no";

#elif defined(DEKAF2_IS_MACOS)

	if (!FilesAreIn(Files, PlistDirectory(Opts.bUserScope)))
	{
		return false;
	}

	// a plist that launchd has not loaded is not as Install() leaves it
	KString sOutput;

	return LaunchctlCapture(kFormat("print {}/{}", Domain(Opts.bUserScope), QuoteForShell(MakeLabel(m_sName))), sOutput) == 0;

#else // DEKAF2_IS_WINDOWS

	return false;

#endif

} // IsInstalledAs

//-----------------------------------------------------------------------------
std::vector<KString> KScheduledTask::List(KStringView sPrefix, bool bUserScope)
//-----------------------------------------------------------------------------
{
	std::vector<KString> Names;

#ifdef DEKAF2_IS_LINUX

	auto sDirectory = UnitDirectory(bUserScope);

	if (sDirectory.empty() || !kDirExists(sDirectory))
	{
		return Names;
	}

	// a unit of this class starts with its comment
	auto       sComment = kFormat("# {}", sGeneratedBy);
	// a unit can be a link to a file elsewhere, as systemctl link makes one
	KDirectory Directory(sDirectory, KFileType::FILE | KFileType::SYMLINK);

	for (const auto& Entry : Directory)
	{
		// a task is where its timer is
		KStringView sName = Entry.Filename();

		if (!sName.remove_suffix(".timer") || !sName.starts_with(sPrefix) || !IsValidName(sName))
		{
			continue;
		}

		KString sContents;

		if (kReadTextFile(Entry.Path(), sContents) && sContents.starts_with(sComment))
		{
			Names.emplace_back(sName);
		}
	}

#elif defined(DEKAF2_IS_MACOS)

	auto sDirectory = PlistDirectory(bUserScope);

	if (sDirectory.empty() || !kDirExists(sDirectory))
	{
		return Names;
	}

	// a plist can be a link to a file elsewhere
	KDirectory Directory(sDirectory, KFileType::FILE | KFileType::SYMLINK);

	for (const auto& Entry : Directory)
	{
		KStringView sLabel = Entry.Filename();

		if (!sLabel.remove_suffix(".plist"))
		{
			continue;
		}

		auto sName = LabelToName(sLabel);

		if (!sName.starts_with(sPrefix) || !IsValidName(sName))
		{
			continue;
		}

		// A plist of this class has its comment, and a schedule: the plist of a
		// KService has neither.
		KString sContents;

		if (kReadTextFile(Entry.Path(), sContents)
		 && sContents.contains(sGeneratedBy)
		 && !ParseCalendarIntervals(sContents).empty())
		{
			Names.push_back(std::move(sName));
		}
	}

#else // DEKAF2_IS_WINDOWS

	Scheduler                         scheduler;
	ComPtr<IRegisteredTaskCollection> Tasks;
	LONG                              iCount = 0;

	// the hidden tasks as well: whether a task is one of this class is not a matter of that flag
	if (FAILED(scheduler.Result)
	 || FAILED(scheduler.Root->GetTasks(TASK_ENUM_HIDDEN, &Tasks))
	 || FAILED(Tasks->get_Count(&iCount)))
	{
		return Names;
	}

	// the collection counts from 1
	for (LONG iTask = 1; iTask <= iCount; ++iTask)
	{
		VARIANT Index;
		::VariantInit(&Index);
		Index.vt   = VT_I4;
		Index.lVal = iTask;

		ComPtr<IRegisteredTask> Listed;
		ComString               sListed;

		if (FAILED(Tasks->get_Item(Index, &Listed)) || FAILED(Listed->get_Name(&sListed)))
		{
			continue;
		}

		auto sName = sListed.str();

		if (!sName.starts_with(sPrefix) || !IsValidName(sName))
		{
			continue;
		}

		// the source and the scope are in the definition of the task
		bool bIsOurs          = false;
		bool bListedUserScope = false;

		if (SUCCEEDED(ReadOrigin(Listed, bIsOurs, bListedUserScope)) && bIsOurs && bListedUserScope == bUserScope)
		{
			Names.push_back(std::move(sName));
		}
	}

#endif

	std::sort(Names.begin(), Names.end());

	return Names;

} // List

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

	Scheduler               scheduler;
	ComPtr<IRegisteredTask> Task;
	ComPtr<IRunningTask>    Run;
	auto                    hr = FindOwnTask(scheduler, m_sName, Task);

	if (FAILED(hr))
	{
		return SetError(LookupErrorText(m_sName, hr), ErrorCodeOf(hr));
	}

	hr = Task->Run(ComVariant(), &Run);

	if (FAILED(hr))
	{
		return SetError(kFormat("the Task Scheduler does not start the task '{}': {}", m_sName, ErrorText(hr)), hr == E_ACCESSDENIED ? AccessDenied : Failed);
	}

	return true;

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

	Scheduler               scheduler;
	ComPtr<IRegisteredTask> Task;
	auto                    hr = FindOwnTask(scheduler, m_sName, Task);

	if (FAILED(hr))
	{
		SetError(LookupErrorText(m_sName, hr), ErrorCodeOf(hr));
		return status;
	}

	TASK_STATE State   { TASK_STATE_UNKNOWN };
	DATE       Last    { 0 };
	DATE       Next    { 0 };
	LONG       iResult { 0 };

	if (FAILED(hr = Task->get_State(&State))
	 || FAILED(hr = Task->get_LastRunTime(&Last))
	 || FAILED(hr = Task->get_NextRunTime(&Next))
	 || FAILED(hr = Task->get_LastTaskResult(&iResult)))
	{
		SetError(kFormat("the Task Scheduler does not show the state of the task '{}': {}", m_sName, ErrorText(hr)), Failed);
		return status;
	}

	status.bIsRunning = State == TASK_STATE_RUNNING;
	status.tLastStart = ToUnixTime(Last);
	status.tNextStart = ToUnixTime(Next);

	// the result is the exit code of the program, and one of two codes of the
	// Task Scheduler as long as no run has ended
	if (iResult != SCHED_S_TASK_HAS_NOT_RUN && iResult != SCHED_S_TASK_RUNNING)
	{
		status.iLastExitCode = iResult;
	}

	return status;

#endif

} // GetStatus

DEKAF2_NAMESPACE_END
