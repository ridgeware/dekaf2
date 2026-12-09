#include "catch.hpp"

#include <dekaf2/system/os/kscheduledtask.h>
#include <dekaf2/time/scheduler/kschedule.h>
#include <dekaf2/time/clock/ktime.h>
#include <dekaf2/time/duration/kduration.h>
#include <dekaf2/core/strings/kstring.h>
#include <dekaf2/core/format/kformat.h>
#include <dekaf2/system/os/ksystem.h>
#include <dekaf2/system/filesystem/kfilesystem.h>
#ifdef DEKAF2_IS_LINUX
	#include <dekaf2/system/os/bits/kservice_utils.h>
#endif
#include <algorithm>

using namespace dekaf2;

namespace {

// options that can be installed: a task of the user that runs a program that every system has
KScheduledTask::Options GoodOptions()
{
	KScheduledTask::Options Options;

	Options.Schedule.Daily(KTimeOfDay(chrono::hours(3)));
#ifdef DEKAF2_IS_WINDOWS
	Options.sProgram      = kGetEnv("ComSpec");
	Options.Arguments     = { "/c", "exit 0" };
#else
	Options.sProgram      = "/usr/bin/true";
#endif
	Options.bUserScope    = true;
	Options.bEnableLinger = false;

	return Options;
}

// a name of its own for every run
KString UniqueName()
{
	return kFormat("dekaf2-utests-{}-{}", kGetPid(), KUnixTime::now().to_time_t());
}

bool Contains(const std::vector<KString>& Names, KStringView sName)
{
	return std::find(Names.begin(), Names.end(), sName) != Names.end();
}

#ifndef DEKAF2_IS_WINDOWS
// sets a variable of the environment, and puts its old value back at the end of the scope
struct ScopedEnv
{
	ScopedEnv(KStringViewZ sName, KStringViewZ sValue)
	: m_sName(sName)
	, m_sOldValue(kGetEnv(sName))
	{
		kSetEnv(m_sName, sValue);
	}

	~ScopedEnv()
	{
		if (m_sOldValue.empty())
		{
			kUnsetEnv(m_sName);
		}
		else
		{
			kSetEnv(m_sName, m_sOldValue);
		}
	}

	KString m_sName;
	KString m_sOldValue;
};
#endif

} // end of anonymous namespace

TEST_CASE("KScheduledTask")
{
	SECTION("names that cannot be used")
	{
		for (KStringView sName : { "", "-task", ".task", "two words", "a/b", "../task", "täglich", "task\n" })
		{
			INFO ( sName );
			KScheduledTask Task(sName);

			CHECK_FALSE ( Task.Install(GoodOptions()) );
			CHECK ( Task.GetLastErrorCode() == KScheduledTask::InvalidInput );
			CHECK_FALSE ( Task.GetLastError().empty() );

			CHECK_FALSE ( Task.IsInstalled() );
			CHECK ( Task.GetLastErrorCode() == KScheduledTask::InvalidInput );

			CHECK_FALSE ( Task.Uninstall() );
			CHECK ( Task.GetLastErrorCode() == KScheduledTask::InvalidInput );

			CHECK_FALSE ( Task.RunNow() );
			CHECK ( Task.GetLastErrorCode() == KScheduledTask::InvalidInput );

			CHECK ( Task.GetFiles(GoodOptions()).empty() );
			CHECK ( Task.GetLastErrorCode() == KScheduledTask::InvalidInput );

			CHECK_FALSE ( Task.IsInstalledAs(GoodOptions()) );
			CHECK ( Task.GetLastErrorCode() == KScheduledTask::InvalidInput );
		}

		CHECK ( KScheduledTask("Task_1.nightly-report").GetName() == "Task_1.nightly-report" );
	}

	SECTION("options that cannot be used")
	{
		KScheduledTask Task(UniqueName());

		// refused before the scheduler is asked, so nothing gets installed here
		auto Refused = [&Task](const KScheduledTask::Options& Options) -> uint16_t
		{
			CHECK_FALSE ( Task.Install(Options) );
			CHECK_FALSE ( Task.GetLastError().empty() );
			return Task.GetLastErrorCode();
		};

		auto Options = GoodOptions();
		Options.Schedule.clear();
		CHECK ( Refused(Options) == KScheduledTask::InvalidInput );

		// a schedule with an entry that was refused
		Options = GoodOptions();
		Options.Schedule.EveryHours(5);
		CHECK ( Refused(Options) == KScheduledTask::InvalidInput );

		Options = GoodOptions();
		Options.sProgram = "bin/true";
		CHECK ( Refused(Options) == KScheduledTask::InvalidInput );

		Options = GoodOptions();
		Options.Arguments = { "one", "two\nlines" };
		CHECK ( Refused(Options) == KScheduledTask::InvalidInput );

		Options = GoodOptions();
		Options.sDescription = "two\nlines";
		CHECK ( Refused(Options) == KScheduledTask::InvalidInput );

		// a task of a user runs as that user
		Options = GoodOptions();
		Options.sRunAsUser = "nobody";
		CHECK ( Refused(Options) == KScheduledTask::InvalidInput );

		Options = GoodOptions();
		Options.RandomDelay = -chrono::seconds(1);
		CHECK ( Refused(Options) == KScheduledTask::InvalidInput );

#ifndef DEKAF2_IS_WINDOWS
		if (kGetUid() != 0)
		{
			// the system scope is for root
			Options = GoodOptions();
			Options.bUserScope = false;
			CHECK ( Refused(Options) == KScheduledTask::AccessDenied );
		}
#endif

#ifdef DEKAF2_IS_WINDOWS
		// more entries than a task of the Task Scheduler takes triggers
		Options = GoodOptions();

		for (int iMinute = 1; iMinute <= 48; ++iMinute)
		{
			Options.Schedule.Daily(KTimeOfDay(chrono::minutes(iMinute)));
		}

		CHECK ( Refused(Options) == KScheduledTask::NotSupported );
#endif

#ifdef DEKAF2_IS_MACOS
		// what launchd cannot do
		Options = GoodOptions();
		Options.bWakeSystem = true;
		CHECK ( Refused(Options) == KScheduledTask::NotSupported );

		Options = GoodOptions();
		Options.RandomDelay = chrono::minutes(5);
		CHECK ( Refused(Options) == KScheduledTask::NotSupported );

		Options = GoodOptions();
		Options.bCatchUp = false;
		CHECK ( Refused(Options) == KScheduledTask::NotSupported );
#endif

		CHECK_FALSE ( Task.IsInstalled() );
	}

	SECTION("a task that is not installed")
	{
		KScheduledTask Task(UniqueName());

		CHECK_FALSE ( Task.IsInstalled() );
		CHECK_FALSE ( Task.HasError() );

		CHECK_FALSE ( Task.Uninstall() );
		CHECK ( Task.GetLastErrorCode() == KScheduledTask::NotInstalled );

		CHECK_FALSE ( Task.RunNow() );
		CHECK ( Task.GetLastErrorCode() == KScheduledTask::NotInstalled );

		auto Status = Task.GetStatus();
		CHECK ( Task.GetLastErrorCode() == KScheduledTask::NotInstalled );
		CHECK_FALSE ( Status.tLastStart.ok() );
		CHECK_FALSE ( Status.tNextStart.ok() );
		CHECK ( Status.iLastExitCode == -1 );
		CHECK_FALSE ( Status.bIsRunning );

		// the next call clears the error
		CHECK_FALSE ( Task.IsInstalled() );
		CHECK_FALSE ( Task.HasError() );

#ifndef DEKAF2_IS_WINDOWS
		CHECK_FALSE ( Task.IsInstalledAs(GoodOptions()) );
		CHECK_FALSE ( Task.HasError() );
#endif

		CHECK_FALSE ( Contains(KScheduledTask::List(KStringView(), true ), Task.GetName()) );
		CHECK_FALSE ( Contains(KScheduledTask::List(KStringView(), false), Task.GetName()) );
		CHECK ( KScheduledTask::List(Task.GetName(), true ).empty() );
		CHECK ( KScheduledTask::List(Task.GetName(), false).empty() );
	}

	SECTION("the files of a task")
	{
		auto sName = UniqueName();
		KScheduledTask Task(sName);

		auto Options = GoodOptions();
		Options.sDescription = "dekaf2 unit test, 100% harmless";
		Options.Arguments    = { "a b", "50% $HOME" };

#ifdef DEKAF2_IS_WINDOWS

		CHECK ( Task.GetFiles(Options).empty() );
		CHECK ( Task.GetLastErrorCode() == KScheduledTask::NotSupported );

		CHECK_FALSE ( Task.Export(Options, kGetTemp()) );
		CHECK ( Task.GetLastErrorCode() == KScheduledTask::NotSupported );

		CHECK_FALSE ( Task.IsInstalledAs(Options) );
		CHECK ( Task.GetLastErrorCode() == KScheduledTask::NotSupported );

#else

		auto Files = Task.GetFiles(Options);
		INFO ( Task.GetLastError() );
		CHECK_FALSE ( Task.HasError() );

#ifdef DEKAF2_IS_LINUX
		REQUIRE ( Files.size() == 2 );
		CHECK ( Files[0].sName == kFormat("{}.service", sName) );
		CHECK ( Files[1].sName == kFormat("{}.timer"  , sName) );
		CHECK ( Files[0].sContents.contains("ExecStart=\"/usr/bin/true\" \"a b\" \"50%% $$HOME\"\n") );
		CHECK ( Files[0].sContents.contains("Description=dekaf2 unit test, 100%% harmless\n") );
		CHECK ( Files[1].sContents.contains("OnCalendar=*-*-* 03:00:00\n") );
		CHECK ( Files[1].sContents.contains("Persistent=true\n") );

		// the files of the system are the same, and they do not need root
		Options.bUserScope = false;
		auto SystemFiles = Task.GetFiles(Options);
		REQUIRE ( SystemFiles.size() == 2 );
		CHECK ( SystemFiles[0].sContents == Files[0].sContents );
		CHECK ( SystemFiles[1].sContents == Files[1].sContents );

		Options.sRunAsUser = "nobody:nogroup";
		SystemFiles = Task.GetFiles(Options);
		REQUIRE ( SystemFiles.size() == 2 );
		CHECK ( SystemFiles[0].sContents.contains("User=nobody\nGroup=nogroup\n") );
		Options.sRunAsUser.clear();
		Options.bUserScope = true;
#else
		REQUIRE ( Files.size() == 1 );
		CHECK ( Files[0].sName == kFormat("org.dekaf2.{}.plist", sName) );
		CHECK ( Files[0].sContents.contains(kFormat("<string>org.dekaf2.{}</string>", sName)) );
		CHECK ( Files[0].sContents.contains("<string>/usr/bin/true</string>") );
		CHECK ( Files[0].sContents.contains("<string>50% $HOME</string>") );
		CHECK ( Files[0].sContents.contains("StartCalendarInterval") );

		// the plist of the system does not need root, and runs as the user that is asked for
		Options.bUserScope = false;
		Options.sRunAsUser = "nobody";
		auto SystemFiles = Task.GetFiles(Options);
		REQUIRE ( SystemFiles.size() == 1 );
		CHECK ( SystemFiles[0].sName == Files[0].sName );
		CHECK ( SystemFiles[0].sContents.contains("<key>UserName</key>") );
		Options.sRunAsUser.clear();
		Options.bUserScope = true;

		// what launchd cannot do
		auto NotForLaunchd = Options;
		NotForLaunchd.bWakeSystem = true;
		CHECK ( Task.GetFiles(NotForLaunchd).empty() );
		CHECK ( Task.GetLastErrorCode() == KScheduledTask::NotSupported );
#endif

		// options that cannot be used
		auto BadOptions = Options;
		BadOptions.Schedule.clear();
		CHECK ( Task.GetFiles(BadOptions).empty() );
		CHECK ( Task.GetLastErrorCode() == KScheduledTask::InvalidInput );

		// into a directory that is not there yet
		auto sDirectory = kFormat("{}/{}/export", kGetTemp(), sName);

		CHECK_FALSE ( Task.Export(BadOptions, sDirectory) );
		CHECK ( Task.GetLastErrorCode() == KScheduledTask::InvalidInput );
		CHECK_FALSE ( kDirExists(sDirectory) );

		auto bExported = Task.Export(Options, sDirectory);
		INFO ( Task.GetLastError() );
		REQUIRE ( bExported );

		for (const auto& File : Files)
		{
			INFO ( File.sName );
			KString sWritten;
			CHECK ( kReadTextFile(kFormat("{}/{}", sDirectory, File.sName), sWritten) );
			CHECK ( sWritten == File.sContents );
		}

		// a second export replaces the files
		Options.Schedule.clear();
		Options.Schedule.Weekly({ chrono::Sunday }, KTimeOfDay(chrono::hours(4)));
		CHECK ( Task.Export(Options, sDirectory) );

		auto NewFiles = Task.GetFiles(Options);
		REQUIRE ( NewFiles.size() == Files.size() );

		for (std::size_t iFile = 0; iFile < NewFiles.size(); ++iFile)
		{
			KString sWritten;
			CHECK ( NewFiles[iFile].sName == Files[iFile].sName );
			CHECK ( kReadTextFile(kFormat("{}/{}", sDirectory, NewFiles[iFile].sName), sWritten) );
			CHECK ( sWritten == NewFiles[iFile].sContents );
		}

		CHECK ( NewFiles.back().sContents != Files.back().sContents );

		// nothing of this is registered
		CHECK_FALSE ( Task.IsInstalled() );
		CHECK_FALSE ( Task.IsInstalledAs(Options) );
		CHECK_FALSE ( Task.HasError() );

		// a file is no directory to export into
		auto sFile = kFormat("{}/{}", sDirectory, NewFiles.front().sName);
		CHECK_FALSE ( Task.Export(Options, sFile) );
		CHECK ( Task.GetLastErrorCode() == KScheduledTask::Failed );

		// an export that fails leaves none of the files, also not one of the export before
		CHECK ( kRemoveFile(sFile) );
		CHECK ( kCreateDir(sFile) );
		CHECK_FALSE ( Task.Export(Options, sDirectory) );
		CHECK ( Task.GetLastErrorCode() == KScheduledTask::Failed );

		for (const auto& File : NewFiles)
		{
			INFO ( File.sName );
			CHECK_FALSE ( kFileExists(kFormat("{}/{}", sDirectory, File.sName)) );
		}

		CHECK ( kRemoveDir(kFormat("{}/{}", kGetTemp(), sName)) );

#endif
	}

#ifndef DEKAF2_IS_WINDOWS
	SECTION("files in the directory of the scheduler")
	{
		// the directory with the tasks of the user is one of this test, for as long as it runs
		auto sName = UniqueName();
		auto sRoot = kFormat("{}/{}", kGetTemp(), sName);
#ifdef DEKAF2_IS_LINUX
		ScopedEnv Env("XDG_CONFIG_HOME", sRoot);
		auto sScheduler = kFormat("{}/systemd/user", sRoot);
#else
		ScopedEnv Env("HOME", sRoot);
		auto sScheduler = kFormat("{}/Library/LaunchAgents", sRoot);
#endif
		auto sElsewhere = kFormat("{}/elsewhere", sRoot);

		KScheduledTask Copied(kFormat("{}-copied", sName));
		KScheduledTask Linked(kFormat("{}-linked", sName));

		REQUIRE ( Copied.Export(GoodOptions(), sScheduler) );
		REQUIRE ( Linked.Export(GoodOptions(), sElsewhere) );

		// links into the directory, as systemctl link makes them
		for (const auto& File : Linked.GetFiles(GoodOptions()))
		{
			CHECK ( kCreateSymlink(kFormat("{}/{}", sElsewhere, File.sName), kFormat("{}/{}", sScheduler, File.sName)) );
		}

		std::vector<KString> Both { Copied.GetName(), Linked.GetName() };

		CHECK ( Copied.IsInstalled() );
		CHECK ( Linked.IsInstalled() );
		CHECK ( KScheduledTask::List(sName, true) == Both );
		CHECK ( KScheduledTask::List(Linked.GetName(), true) == std::vector<KString>{ Linked.GetName() } );
		CHECK ( KScheduledTask::List(sName, false).empty() );

		// a file without the comment of this class is a task of other origin
		auto Other = Copied.GetFiles(GoodOptions()).back();
		Other.sName.Replace("-copied", "-other");
		Other.sContents.Replace("KScheduledTask", "somebody else");
		CHECK ( kWriteFile(kFormat("{}/{}", sScheduler, Other.sName), Other.sContents) );
		CHECK ( KScheduledTask::List(sName, true) == Both );

		// a link without its file is no task
		CHECK ( kRemoveDir(sElsewhere) );
		CHECK_FALSE ( Linked.IsInstalled() );
		CHECK ( KScheduledTask::List(sName, true) == std::vector<KString>{ Copied.GetName() } );

		CHECK ( kRemoveDir(sRoot) );
	}
#endif

	SECTION("install, run and remove")
	{
		// This registers a task with the scheduler of the machine, for the system
		// when run by root (on Windows by an elevated process) and for the user
		// otherwise, and waits for runs of it. It only runs when asked for.
		if (kGetEnv("DEKAF2_TEST_SCHEDULED_TASK").empty())
		{
			return;
		}

		KScheduledTask Task(UniqueName());

		// Waits until a run has ended with the expected exit code. systemd keeps
		// the result of the last run across a second install, so any exit code
		// would not do.
		auto WaitForExit = [&Task](int iExitCode) -> KScheduledTask::Status
		{
			KScheduledTask::Status Status;

			for (int iWait = 0; iWait < 100; ++iWait)
			{
				kSleep(chrono::milliseconds(100));
				Status = Task.GetStatus();

				if (Status.iLastExitCode == iExitCode && !Status.bIsRunning)
				{
					break;
				}
			}

			return Status;
		};

		auto Options = GoodOptions();
		Options.sDescription = "dekaf2 unit test, 100% harmless";

#ifdef DEKAF2_IS_WINDOWS
		// the Task Scheduler tells if the process is elevated
		Options.bUserScope = false;

		auto bInstalled = Task.Install(Options);

		if (!bInstalled && Task.GetLastErrorCode() == KScheduledTask::AccessDenied)
		{
			CHECK_FALSE ( Task.IsInstalled() );
			Options.bUserScope = true;
			bInstalled = Task.Install(Options);
		}
#else
		Options.bUserScope = kGetUid() != 0;

		auto bInstalled = Task.Install(Options);
#endif
		INFO ( Task.GetLastError() );
		REQUIRE ( bInstalled );
		CHECK ( Task.IsInstalled() );

		// listed in its scope alone, with and without a prefix
		CHECK ( Contains(KScheduledTask::List(KStringView()      ,  Options.bUserScope), Task.GetName()) );
		CHECK ( Contains(KScheduledTask::List("dekaf2-utests-"   ,  Options.bUserScope), Task.GetName()) );
		CHECK ( KScheduledTask::List(Task.GetName(),  Options.bUserScope) == std::vector<KString>{ Task.GetName() } );
		CHECK ( KScheduledTask::List(Task.GetName(), !Options.bUserScope).empty() );
		CHECK ( KScheduledTask::List(kFormat("{}x", Task.GetName()), Options.bUserScope).empty() );

#ifndef DEKAF2_IS_WINDOWS
		{
			CHECK ( Task.IsInstalledAs(Options) );
			CHECK_FALSE ( Task.HasError() );

			auto Other = Options;
			Other.Arguments = { "other" };
			CHECK_FALSE ( Task.IsInstalledAs(Other) );
			CHECK_FALSE ( Task.HasError() );

			Other = Options;
			Other.bUserScope = !Options.bUserScope;
			CHECK_FALSE ( Task.IsInstalledAs(Other) );
		}
#endif

#ifdef DEKAF2_IS_LINUX
		{
			// Units that are replaced without telling systemd: it goes on with those
			// that it loaded, so the task is not as Install() would leave it.
			auto Replaced = Options;
			Replaced.Arguments = { "replaced" };
			REQUIRE ( Task.Export(Replaced, detail::kservice::UnitDirectory(Options.bUserScope)) );
			CHECK_FALSE ( Task.IsInstalledAs(Replaced) );
			CHECK_FALSE ( Task.IsInstalledAs(Options) );

			// Install() makes systemd load them
			CHECK ( Task.Install(Replaced) );
			CHECK ( Task.IsInstalledAs(Replaced) );

			CHECK ( Task.Install(Options) );
			CHECK ( Task.IsInstalledAs(Options) );
		}
#endif

		auto tNow   = KUnixTime::now();
		auto Status = Task.GetStatus();
		CHECK_FALSE ( Task.HasError() );
		CHECK ( Status.iLastExitCode == -1 );
		CHECK_FALSE ( Status.bIsRunning );
#if DEKAF2_HAS_TIMEZONES || !defined(DEKAF2_IS_MACOS)
		// daily: the next start is within a day, with an hour to spare for a change of daylight saving time
		CHECK ( Status.tNextStart.ok() );
		CHECK ( Status.tNextStart > tNow );
		CHECK ( Status.tNextStart <= tNow + chrono::hours(25) );
#endif

		CHECK ( Task.RunNow() );
		Status = WaitForExit(0);
		CHECK ( Status.iLastExitCode == 0 );
#ifndef DEKAF2_IS_MACOS
		CHECK ( Status.tLastStart.ok() );
		CHECK ( Status.tLastStart >= tNow - chrono::seconds(2) );
#endif

		// a second install replaces the task: another schedule, and a program
		// whose arguments have all that needs quoting
		Options.Schedule.clear();
		Options.Schedule.Monthly({ 1 }, KTimeOfDay(chrono::hours(4)));
#ifdef DEKAF2_IS_WINDOWS
		Options.Arguments = { "/c", "exit 3" };
#else
		Options.sProgram  = "/bin/sh";
		Options.Arguments = { "-c", "test \"$1\" = 'a b' && test \"$2\" = '50% $HOME \\ \"q\"' && exit 3; exit 4", "sh", "a b", "50% $HOME \\ \"q\"" };
#endif

		bInstalled = Task.Install(Options);
		INFO ( Task.GetLastError() );
		REQUIRE ( bInstalled );

		Status = Task.GetStatus();
#if DEKAF2_HAS_TIMEZONES || !defined(DEKAF2_IS_MACOS)
		// monthly: the next start is not within a day, unless the first of the month is tomorrow
		CHECK ( Status.tNextStart.ok() );
		CHECK ( Status.tNextStart > tNow );
		CHECK ( Status.tNextStart <= tNow + chrono::hours(24 * 31 + 1) );
#endif

		CHECK ( Task.RunNow() );
		Status = WaitForExit(3);
		CHECK ( Status.iLastExitCode == 3 );

#ifndef DEKAF2_IS_WINDOWS
		CHECK ( Task.IsInstalledAs(Options) );
#endif

		CHECK ( Task.Uninstall() );
		CHECK_FALSE ( Task.IsInstalled() );
		CHECK_FALSE ( Task.Uninstall() );
		CHECK ( Task.GetLastErrorCode() == KScheduledTask::NotInstalled );
		CHECK ( KScheduledTask::List(Task.GetName(), Options.bUserScope).empty() );
	}
}
