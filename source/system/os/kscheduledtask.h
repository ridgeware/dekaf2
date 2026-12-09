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

/// @file kscheduledtask.h
/// start a program at the times of a schedule, through the scheduler of the operating system

#include <dekaf2/core/init/kdefinitions.h>
#include <dekaf2/core/errors/kerror.h>
#include <dekaf2/core/strings/kstring.h>
#include <dekaf2/core/strings/kstringview.h>
#include <dekaf2/core/strings/bits/kstringviewz.h>
#include <dekaf2/time/clock/ktime.h>
#include <dekaf2/time/duration/kduration.h>
#include <dekaf2/time/scheduler/kschedule.h>
#include <cstdint>
#include <vector>

DEKAF2_NAMESPACE_BEGIN

/// @addtogroup system_os
/// @{

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// Registers a program with the scheduler of the operating system, which then
/// starts it at the times of a KSchedule. No process of the caller has to keep
/// running for this. On Linux the task is a timer unit of systemd with a
/// service unit for the program, on macOS a job of launchd, on Windows a task
/// in the root folder of the Task Scheduler.
///
/// The output of a run goes to the journal on Linux. On macOS it goes to the
/// files label.out and label.err, in ~/Library/Logs for a task of a user and
/// in /var/log for a task of the system. Windows does not keep it.
///
/// A task is installed for the system (the default, only root can do that, on
/// Windows an elevated process) or for the user that calls. A task of a user
/// runs while the user is logged in, on Linux also without a login if
/// lingering is on for the user. One name cannot be installed in both. The
/// calls other than Install() find the task by its name: a caller that is not
/// root finds its own task before one of the system, which root may have
/// installed later with the same name. On Windows the tasks of the system and
/// of all users share their names, also with the tasks of other origin: this
/// class does not replace, change or show a task that it has not installed.
///
/// @code
///     KSchedule Schedule;
///     Schedule.Daily(KTimeOfDay(chrono::hours(3)));
///
///     KScheduledTask::Options Options;
///     Options.Schedule  = Schedule;
///     Options.Arguments = { "--report" };
///
///     KScheduledTask Task("nightly-report");
///
///     if (!Task.Install(Options))
///     {
///         kPrintLine("cannot install the task: {}", Task.GetLastError());
///     }
/// @endcode
///
/// The name of a task is made of ASCII letters, digits, '-', '_' and '.', and
/// starts with a letter or a digit. On macOS a name without a dot gets the
/// prefix org.dekaf2. to form the label of the job. A task and a KService
/// cannot have the same name.
///
/// Install() fails for an option that the operating system cannot provide, it
/// does not ignore it.
///
/// For a machine whose scheduler the caller cannot reach, as the host of a
/// container, GetFiles() and Export() hand out the files of a task without
/// registering it. On Linux these are the service and the timer unit, on macOS
/// the plist of the job. Put into the directory of the scheduler and switched
/// on with its tools, they are a task that this class finds like one that
/// Install() registered. Not on Windows.
///
/// Every method clears the last error when it starts. After a failure,
/// GetLastErrorCode() returns one of ErrorCode and GetLastError() a description.
class DEKAF2_PUBLIC KScheduledTask : public KErrorBase
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{

//----------
public:
//----------

	/// the kind of an error, as returned by GetLastErrorCode()
	enum ErrorCode : uint16_t
	{
		NotInstalled = 1,  ///< there is no task with this name
		InvalidInput,      ///< the name or an option is not as described
		NotSupported,      ///< the operating system cannot provide an option, or has no scheduler that this class uses
		Conflict,          ///< a service or a task of other origin has this name, or the task is installed in the other scope
		AccessDenied,      ///< the system scope is used without root, on Windows without elevation
		Failed             ///< any other failure
	};

	/// what Install() registers
	struct DEKAF2_PUBLIC Options
	{
		/// when to start the program, as wall clock time of the machine. On Windows up to 48 entries.
		KSchedule            Schedule;
		/// the program to start, with an absolute path - empty for the program that calls
		KString              sProgram;
		/// the arguments for the program, one string per argument
		std::vector<KString> Arguments;
		/// a description for the listings of the operating system - empty for the name of the task
		KString              sDescription;
		/// System scope: the user to run the program as, on Linux and macOS also "user:group" -
		/// empty for root, on Windows for the system account. Windows runs the program for a
		/// user without a password of that user, which leaves it without access to the network.
		KString              sRunAsUser;
		/// start at a random time after the due time, at most this much later. Not on macOS.
		KDuration            RandomDelay;
		/// install for the user that calls and not for the system
		bool                 bUserScope    { false };
		/// Start the program later if the machine was not running at a due time. Several
		/// missed times are one start. macOS does this after sleep but not after the
		/// machine was switched off, and cannot switch it off: false fails there.
		bool                 bCatchUp      { true  };
		/// wake the machine from sleep for a due time. Not on macOS.
		bool                 bWakeSystem   { false };
		/// Linux, user scope: switch on lingering for the user, so that the task also
		/// runs when the user is not logged in. Install() fails if that is refused.
		bool                 bEnableLinger { true  };
	};

	/// one of the files of a task, as GetFiles() returns them
	struct DEKAF2_PUBLIC File
	{
		/// the name of the file, without a directory
		KString sName;
		/// what is in the file
		KString sContents;
	};

	/// what GetStatus() returns
	struct DEKAF2_PUBLIC Status
	{
		/// the start of the last run - not ok() if there was none or if it is not known. Never known on macOS.
		KUnixTime tLastStart;
		/// the next start by the schedule - not ok() if it is not known. On macOS computed from the schedule.
		KUnixTime tNextStart;
		/// The exit code of the last run that ended, 128 plus the signal for a run that a signal
		/// ended, -1 if not known. On Windows the result that the Task Scheduler has for the run:
		/// the exit code, or an error code of its own if it could not start the program.
		int       iLastExitCode { -1 };
		/// the program runs right now
		bool      bIsRunning    { false };
	};

	//-----------------------------------------------------------------------------
	/// @param sName the name of the task
	KScheduledTask(KString sName);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// Register the task, or replace it if it is installed in the same scope.
	/// On Linux a task that replaces another keeps the last start and the last
	/// exit code of that one until its own first run.
	/// @param Opts what to register
	/// @return true on success. After a failure nothing of the task is left.
	bool Install(const Options& Opts);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// Remove the task. A run in progress is stopped. On macOS the files with the
	/// output of the runs go as well.
	/// @return false if the task is not installed (error code NotInstalled), and on any other failure
	bool Uninstall();
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// @return true if the task is installed, in either scope
	DEKAF2_NODISCARD
	bool IsInstalled();
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// Tells if Install() would change anything. A caller that brings the tasks
	/// in line with a configuration can so leave a task alone that is as wanted:
	/// Install() restarts the timer of the task, and on macOS it stops a run in
	/// progress.
	/// @param Opts what Install() would register
	/// @return true if the task is installed in the scope of Opts, is switched
	/// on, and has the files that Install() would write for Opts. On Linux false
	/// also for files that changed after systemd loaded them. On macOS such a
	/// change of the plist goes unnoticed. Always false on Windows (error code
	/// NotSupported).
	DEKAF2_NODISCARD
	bool IsInstalledAs(const Options& Opts);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// The files that Install() would write for the scheduler, without writing or
	/// registering anything, and without a need for root: on Linux the units
	/// name.service and name.timer, on macOS the plist of the job. The scope of
	/// Opts makes no difference for the units. For the plist it decides where the
	/// output of the job goes, in paths of this machine.
	/// @param Opts what to register
	/// @return the files, empty on a failure. On Windows always empty (error code NotSupported).
	DEKAF2_NODISCARD
	std::vector<File> GetFiles(const Options& Opts);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// Write the files of GetFiles() into a directory, and register nothing. The
	/// directory is created if it is missing, and a file that is there is replaced.
	/// @param Opts what to register
	/// @param sDirectory where the files go
	/// @return true on success. After a failure none of the files is left.
	bool Export(const Options& Opts, KStringViewZ sDirectory);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// The tasks of this class in one scope, by their names. On Linux and macOS
	/// these are the tasks whose files have the comment that this class writes
	/// into them, also if they got to their place in another way than through
	/// Install(). A task of other origin is not listed.
	/// @param sPrefix only the tasks whose names start with this - empty for all
	/// @param bUserScope the tasks of the user that calls, and not those of the system
	/// @return the names, sorted. Empty also if the scheduler cannot be asked.
	DEKAF2_NODISCARD
	static std::vector<KString> List(KStringView sPrefix = KStringView(), bool bUserScope = false);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// Start the program now, apart from the schedule. Does not wait for it to end.
	/// @return false if the task is not installed (error code NotInstalled), and on any other failure
	bool RunNow();
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// @return the state of the task, with nothing known also on a failure - check with HasError()
	DEKAF2_NODISCARD
	Status GetStatus();
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// @return the name of the task
	DEKAF2_NODISCARD
	const KString& GetName() const
	//-----------------------------------------------------------------------------
	{
		return m_sName;
	}

//----------
private:
//----------

	/// sets the error for a name that cannot be used
	bool CheckName();

	KString m_sName;

}; // KScheduledTask

/// @}

DEKAF2_NAMESPACE_END
