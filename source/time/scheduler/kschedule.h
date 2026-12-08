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

/// @file kschedule.h
/// the times at which something is to run, in a form that cron, systemd, launchd and the Windows Task Scheduler share

#include <dekaf2/core/init/kdefinitions.h>
#include <dekaf2/core/errors/kerror.h>
#include <dekaf2/core/strings/kstring.h>
#include <dekaf2/time/clock/ktime.h>
#include <cstdint>
#include <vector>

DEKAF2_NAMESPACE_BEGIN

/// @addtogroup time_scheduler
/// @{

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// The times at which something is to run, as a list of entries of four
/// kinds: every day at a time, on days of the week at a time, on days of the
/// month at a time, and every N hours. Something with several entries runs
/// when any of them is due. The times are wall clock times of the machine,
/// in minutes: a schedule has no seconds and no time zone.
///
/// These kinds are what cron, systemd, launchd and the Windows Task Scheduler
/// can all express in the same sense.
///
/// @code
///     KSchedule Schedule;
///     Schedule.Weekly({ chrono::Monday, chrono::Thursday }, KTimeOfDay(chrono::hours(3)));
///     Schedule.Monthly({ 1 }, KTimeOfDay(chrono::hours(4) + chrono::minutes(30)));
///
///     if (Schedule.HasError())
///     {
///         kPrintLine("bad schedule: {}", Schedule.GetLastError());
///     }
/// @endcode
///
/// An entry that cannot be used is not added, and sets the error. The error
/// stays until ClearError().
class DEKAF2_PUBLIC KSchedule : public KErrorBase
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{

//----------
public:
//----------

	/// the kind of an entry
	enum class Kind
	{
		Daily,      ///< every day at a time
		Weekly,     ///< on days of the week at a time
		Monthly,    ///< on days of the month at a time
		EveryHours  ///< every N hours, counted from midnight
	};

	/// one entry of a schedule
	struct DEKAF2_PUBLIC Entry
	{
		Kind                         kind     { Kind::Daily };
		KTimeOfDay                   Time;                     ///< the time of day - for Kind::EveryHours only its minute counts
		uint8_t                      iHours   { 0 };           ///< N for Kind::EveryHours
		std::vector<chrono::weekday> Weekdays;                 ///< for Kind::Weekly, sorted from Sunday on
		std::vector<uint8_t>         Days;                     ///< the days of the month for Kind::Monthly, sorted

		/// @return the entry as a cron expression with the five fields minute, hour, day of month, month, day of week
		DEKAF2_NODISCARD
		KString ToCron() const;
	};

	//-----------------------------------------------------------------------------
	/// Add an entry: every day at a time.
	/// @param Time the time of day, without seconds
	/// @return false if the entry cannot be used
	bool Daily(KTimeOfDay Time);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// Add an entry: on days of the week at a time.
	/// @param Weekdays the days of the week, at least one
	/// @param Time the time of day, without seconds
	/// @return false if the entry cannot be used
	bool Weekly(std::vector<chrono::weekday> Weekdays, KTimeOfDay Time);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// Add an entry: on days of the month at a time. A month that does not have
	/// one of the days is left out for that day.
	/// @param Days the days of the month, 1 to 31, at least one
	/// @param Time the time of day, without seconds
	/// @return false if the entry cannot be used
	bool Monthly(std::vector<uint8_t> Days, KTimeOfDay Time);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// Add an entry: every N hours, counted from midnight.
	/// @param iHours N, one of 1, 2, 3, 4, 6, 8, 12
	/// @param iMinute the minute of the hour, 0 to 59
	/// @return false if the entry cannot be used
	bool EveryHours(uint8_t iHours, uint8_t iMinute = 0);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// @return the entries
	DEKAF2_NODISCARD
	const std::vector<Entry>& Entries() const
	//-----------------------------------------------------------------------------
	{
		return m_Entries;
	}

	//-----------------------------------------------------------------------------
	/// @return true if the schedule has no entries
	DEKAF2_NODISCARD
	bool empty() const
	//-----------------------------------------------------------------------------
	{
		return m_Entries.empty();
	}

	//-----------------------------------------------------------------------------
	/// remove all entries
	void clear()
	//-----------------------------------------------------------------------------
	{
		m_Entries.clear();
	}

	//-----------------------------------------------------------------------------
	/// @return the entries as cron expressions, one per entry
	DEKAF2_NODISCARD
	std::vector<KString> ToCron() const;
	//-----------------------------------------------------------------------------

#if DEKAF2_HAS_TIMEZONES
	//-----------------------------------------------------------------------------
	/// The next time of the schedule, as wall clock time in the time zone of
	/// tAfter. At a change of daylight saving time it follows
	/// Kron::Job::Next(const KLocalTime&).
	/// @param tAfter the time after which to look
	/// @return the time in the time zone of tAfter, not ok() for a schedule without entries
	DEKAF2_NODISCARD
	KLocalTime Next(const KLocalTime& tAfter) const;
	//-----------------------------------------------------------------------------
#endif

//----------
private:
//----------

	/// sets the error for a time of day with seconds
	bool CheckTime(const KTimeOfDay& Time);

	std::vector<Entry> m_Entries;

}; // KSchedule

/// @}

DEKAF2_NAMESPACE_END
