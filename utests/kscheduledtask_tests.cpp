#include "catch.hpp"

#include <dekaf2/system/os/kscheduledtask.h>
#include <dekaf2/time/scheduler/kschedule.h>
#include <dekaf2/time/clock/ktime.h>
#include <dekaf2/time/duration/kduration.h>
#include <dekaf2/core/strings/kstring.h>
#include <dekaf2/core/format/kformat.h>
#include <dekaf2/system/os/ksystem.h>

using namespace dekaf2;

namespace {

// options that can be installed: a task of the user that runs a program that every system has
KScheduledTask::Options GoodOptions()
{
	KScheduledTask::Options Options;

	Options.Schedule.Daily(KTimeOfDay(chrono::hours(3)));
	Options.sProgram      = "/usr/bin/true";
	Options.bUserScope    = true;
	Options.bEnableLinger = false;

	return Options;
}

// a name of its own for every run
KString UniqueName()
{
	return kFormat("dekaf2-utests-{}-{}", kGetPid(), KUnixTime::now().to_time_t());
}

} // end of anonymous namespace

TEST_CASE("KScheduledTask")
{
#ifdef DEKAF2_IS_WINDOWS

	SECTION("not built for Windows yet")
	{
		KScheduledTask Task(UniqueName());

		CHECK_FALSE ( Task.Install(GoodOptions()) );
		CHECK ( Task.GetLastErrorCode() == KScheduledTask::NotSupported );
		CHECK_FALSE ( Task.IsInstalled() );
	}

#else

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

		if (kGetUid() != 0)
		{
			// the system scope is for root
			Options = GoodOptions();
			Options.bUserScope = false;
			CHECK ( Refused(Options) == KScheduledTask::AccessDenied );
		}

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
	}

	SECTION("install, run and remove")
	{
		// This registers a task with the scheduler of the machine, for the system
		// when run by root and for the user otherwise, and waits for runs of it.
		// It only runs when asked for.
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
		Options.bUserScope   = kGetUid() != 0;
		Options.sDescription = "dekaf2 unit test, 100% harmless";

		auto bInstalled = Task.Install(Options);
		INFO ( Task.GetLastError() );
		REQUIRE ( bInstalled );
		CHECK ( Task.IsInstalled() );

		auto tNow   = KUnixTime::now();
		auto Status = Task.GetStatus();
		CHECK_FALSE ( Task.HasError() );
		CHECK ( Status.iLastExitCode == -1 );
		CHECK_FALSE ( Status.bIsRunning );
#if DEKAF2_HAS_TIMEZONES
		// daily: the next start is within a day, with an hour to spare for a change of daylight saving time
		CHECK ( Status.tNextStart.ok() );
		CHECK ( Status.tNextStart > tNow );
		CHECK ( Status.tNextStart <= tNow + chrono::hours(25) );
#endif

		CHECK ( Task.RunNow() );
		Status = WaitForExit(0);
		CHECK ( Status.iLastExitCode == 0 );
#ifdef DEKAF2_IS_LINUX
		CHECK ( Status.tLastStart.ok() );
		CHECK ( Status.tLastStart >= tNow - chrono::seconds(2) );
#endif

		// a second install replaces the task: another schedule, and a program
		// whose arguments have all that needs quoting
		Options.Schedule.clear();
		Options.Schedule.Monthly({ 1 }, KTimeOfDay(chrono::hours(4)));
		Options.sProgram  = "/bin/sh";
		Options.Arguments = { "-c", "test \"$1\" = 'a b' && test \"$2\" = '50% $HOME \\ \"q\"' && exit 3; exit 4", "sh", "a b", "50% $HOME \\ \"q\"" };

		bInstalled = Task.Install(Options);
		INFO ( Task.GetLastError() );
		REQUIRE ( bInstalled );

		Status = Task.GetStatus();
#if DEKAF2_HAS_TIMEZONES
		// monthly: the next start is not within a day, unless the first of the month is tomorrow
		CHECK ( Status.tNextStart.ok() );
		CHECK ( Status.tNextStart > tNow );
		CHECK ( Status.tNextStart <= tNow + chrono::hours(24 * 31 + 1) );
#endif

		CHECK ( Task.RunNow() );
		Status = WaitForExit(3);
		CHECK ( Status.iLastExitCode == 3 );

		CHECK ( Task.Uninstall() );
		CHECK_FALSE ( Task.IsInstalled() );
		CHECK_FALSE ( Task.Uninstall() );
		CHECK ( Task.GetLastErrorCode() == KScheduledTask::NotInstalled );
	}

#endif // not DEKAF2_IS_WINDOWS
}
