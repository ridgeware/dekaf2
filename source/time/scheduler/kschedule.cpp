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

#include <dekaf2/time/scheduler/kschedule.h>
#include <dekaf2/time/scheduler/kron.h>
#include <dekaf2/core/format/kformat.h>
#include <algorithm>

DEKAF2_NAMESPACE_BEGIN

namespace {

//-----------------------------------------------------------------------------
// sorts a list and removes what is in it twice
template<typename List, typename Less, typename Equal>
void Normalize(List& Values, Less less, Equal equal)
//-----------------------------------------------------------------------------
{
	std::sort(Values.begin(), Values.end(), less);
	Values.erase(std::unique(Values.begin(), Values.end(), equal), Values.end());
}

} // end of anonymous namespace

//-----------------------------------------------------------------------------
KString KSchedule::Entry::ToCron() const
//-----------------------------------------------------------------------------
{
	auto iMinute = Time.minutes().count();
	auto iHour   = Time.hours().count();

	switch (kind)
	{
		case Kind::Daily:
			return kFormat("{} {} * * *", iMinute, iHour);

		case Kind::Weekly:
		{
			KString sWeekdays;

			for (auto Weekday : Weekdays)
			{
				if (!sWeekdays.empty())
				{
					sWeekdays += ',';
				}

				sWeekdays += kFormat("{}", Weekday.c_encoding());
			}

			return kFormat("{} {} * * {}", iMinute, iHour, sWeekdays);
		}

		case Kind::Monthly:
		{
			KString sDays;

			for (auto iDay : Days)
			{
				if (!sDays.empty())
				{
					sDays += ',';
				}

				sDays += kFormat("{}", iDay);
			}

			return kFormat("{} {} {} * *", iMinute, iHour, sDays);
		}

		case Kind::EveryHours:
			if (iHours == 1)
			{
				return kFormat("{} * * * *", iMinute);
			}

			return kFormat("{} */{} * * *", iMinute, iHours);
	}

	return KString();

} // Entry::ToCron

//-----------------------------------------------------------------------------
bool KSchedule::CheckTime(const KTimeOfDay& Time)
//-----------------------------------------------------------------------------
{
	if (Time.is_negative() || Time.seconds().count() != 0 || Time.subseconds().count() != 0)
	{
		return SetError(kFormat("the time of a schedule has hours and minutes only: {}", Time.to_string()));
	}

	return true;

} // CheckTime

//-----------------------------------------------------------------------------
bool KSchedule::Daily(KTimeOfDay Time)
//-----------------------------------------------------------------------------
{
	if (!CheckTime(Time))
	{
		return false;
	}

	Entry entry;
	entry.kind = Kind::Daily;
	entry.Time = Time;

	m_Entries.push_back(std::move(entry));

	return true;

} // Daily

//-----------------------------------------------------------------------------
bool KSchedule::Weekly(std::vector<chrono::weekday> Weekdays, KTimeOfDay Time)
//-----------------------------------------------------------------------------
{
	if (!CheckTime(Time))
	{
		return false;
	}

	if (Weekdays.empty())
	{
		return SetError("a weekly schedule needs a day of the week");
	}

	for (auto Weekday : Weekdays)
	{
		if (!Weekday.ok())
		{
			return SetError("a weekly schedule has a day of the week that does not exist");
		}
	}

	Normalize(Weekdays,
	          [](chrono::weekday left, chrono::weekday right) { return left.c_encoding() <  right.c_encoding(); },
	          [](chrono::weekday left, chrono::weekday right) { return left.c_encoding() == right.c_encoding(); });

	Entry entry;
	entry.kind     = Kind::Weekly;
	entry.Time     = Time;
	entry.Weekdays = std::move(Weekdays);

	m_Entries.push_back(std::move(entry));

	return true;

} // Weekly

//-----------------------------------------------------------------------------
bool KSchedule::Monthly(std::vector<uint8_t> Days, KTimeOfDay Time)
//-----------------------------------------------------------------------------
{
	if (!CheckTime(Time))
	{
		return false;
	}

	if (Days.empty())
	{
		return SetError("a monthly schedule needs a day of the month");
	}

	for (auto iDay : Days)
	{
		if (iDay < 1 || iDay > 31)
		{
			return SetError(kFormat("a day of the month is 1 to 31: {}", iDay));
		}
	}

	Normalize(Days, std::less<uint8_t>(), std::equal_to<uint8_t>());

	Entry entry;
	entry.kind = Kind::Monthly;
	entry.Time = Time;
	entry.Days = std::move(Days);

	m_Entries.push_back(std::move(entry));

	return true;

} // Monthly

//-----------------------------------------------------------------------------
bool KSchedule::EveryHours(uint8_t iHours, uint8_t iMinute)
//-----------------------------------------------------------------------------
{
	// Only a divisor of 24 gives the same hours on every day, and with that the
	// same times in all the systems that take a schedule.
	if (iHours < 1 || iHours > 12 || 24 % iHours != 0)
	{
		return SetError(kFormat("the hours of a schedule for every N hours are one of 1, 2, 3, 4, 6, 8, 12: {}", iHours));
	}

	if (iMinute > 59)
	{
		return SetError(kFormat("a minute is 0 to 59: {}", iMinute));
	}

	Entry entry;
	entry.kind   = Kind::EveryHours;
	entry.Time   = KTimeOfDay(chrono::minutes(iMinute));
	entry.iHours = iHours;

	m_Entries.push_back(std::move(entry));

	return true;

} // EveryHours

//-----------------------------------------------------------------------------
std::vector<KString> KSchedule::ToCron() const
//-----------------------------------------------------------------------------
{
	std::vector<KString> Cron;
	Cron.reserve(m_Entries.size());

	for (const auto& entry : m_Entries)
	{
		Cron.push_back(entry.ToCron());
	}

	return Cron;

} // ToCron

#if DEKAF2_HAS_TIMEZONES
//-----------------------------------------------------------------------------
KLocalTime KSchedule::Next(const KLocalTime& tAfter) const
//-----------------------------------------------------------------------------
{
	KLocalTime tNext;

	for (const auto& entry : m_Entries)
	{
		// a job is a cron expression and a command. This one is never started.
		Kron::Job Job("KSchedule", kFormat("{} true", entry.ToCron()), false);

		auto tEntry = Job.Next(tAfter);

		if (tEntry.ok() && (!tNext.ok() || tEntry.to_unix() < tNext.to_unix()))
		{
			tNext = tEntry;
		}
	}

	return tNext;

} // Next
#endif

DEKAF2_NAMESPACE_END
