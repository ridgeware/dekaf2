#include "catch.hpp"

#include <dekaf2/system/os/bits/kservice_utils.h>
#include <dekaf2/time/scheduler/kschedule.h>
#include <dekaf2/core/strings/kstring.h>
#include <dekaf2/core/format/kformat.h>
#include <vector>

using namespace dekaf2;

#if defined(DEKAF2_IS_LINUX) || defined(DEKAF2_IS_MACOS)

namespace {

// one entry of each kind, and the two forms of an entry for every N hours
KSchedule AllKinds()
{
	KSchedule Schedule;

	Schedule.Daily(KTimeOfDay(chrono::hours(3)));
	Schedule.Weekly({ chrono::Monday, chrono::Thursday }, KTimeOfDay(chrono::hours(21) + chrono::minutes(5)));
	Schedule.Weekly({ chrono::Saturday, chrono::Sunday }, KTimeOfDay(chrono::hours(0)));
	Schedule.Monthly({ 15, 1, 31 }, KTimeOfDay(chrono::hours(4) + chrono::minutes(30)));
	Schedule.EveryHours(6, 30);
	Schedule.EveryHours(1, 7);
	Schedule.EveryHours(12);

	return Schedule;
}

} // end of anonymous namespace

TEST_CASE("KServiceUtils")
{
#ifdef DEKAF2_IS_LINUX
	SECTION("a schedule for systemd")
	{
		using detail::kservice::ToOnCalendar;

		CHECK ( ToOnCalendar(KSchedule()).empty() );

		auto Schedule = AllKinds();
		REQUIRE_FALSE ( Schedule.HasError() );

		std::vector<KString> Expected
		{
			"*-*-* 03:00:00",
			"Mon,Thu *-*-* 21:05:00",
			"Sun,Sat *-*-* 00:00:00",
			"*-*-01,15,31 04:30:00",
			"*-*-* 00/6:30:00",
			"*-*-* *:07:00",
			"*-*-* 00/12:00:00"
		};

		CHECK ( ToOnCalendar(Schedule) == Expected );
	}
#endif

#ifdef DEKAF2_IS_MACOS
	SECTION("a schedule for launchd")
	{
		using detail::kservice::CalendarInterval;
		using detail::kservice::ToCalendarIntervals;

		// the dictionaries as text: the fields that are set, in the order minute, hour, day, weekday
		auto Text = [](const KSchedule& Schedule) -> KString
		{
			KString sText;

			for (const auto& Interval : ToCalendarIntervals(Schedule))
			{
				if (!sText.empty())
				{
					sText += " | ";
				}

				if (Interval.iMinute  != CalendarInterval::Any) { sText += kFormat("M{}" , Interval.iMinute);  }
				if (Interval.iHour    != CalendarInterval::Any) { sText += kFormat(" H{}", Interval.iHour);    }
				if (Interval.iDay     != CalendarInterval::Any) { sText += kFormat(" D{}", Interval.iDay);     }
				if (Interval.iWeekday != CalendarInterval::Any) { sText += kFormat(" W{}", Interval.iWeekday); }
			}

			return sText;
		};

		CHECK ( ToCalendarIntervals(KSchedule()).empty() );

		KSchedule Daily;
		Daily.Daily(KTimeOfDay(chrono::hours(3)));
		CHECK ( Text(Daily) == "M0 H3" );

		// one dictionary per day of the week, Sunday is 0
		KSchedule Weekly;
		Weekly.Weekly({ chrono::Monday, chrono::Thursday, chrono::Sunday }, KTimeOfDay(chrono::hours(21) + chrono::minutes(5)));
		CHECK ( Text(Weekly) == "M5 H21 W0 | M5 H21 W1 | M5 H21 W4" );

		// one dictionary per day of the month
		KSchedule Monthly;
		Monthly.Monthly({ 15, 1, 31 }, KTimeOfDay(chrono::hours(4) + chrono::minutes(30)));
		CHECK ( Text(Monthly) == "M30 H4 D1 | M30 H4 D15 | M30 H4 D31" );

		// one dictionary per hour, counted from midnight
		KSchedule Hours;
		Hours.EveryHours(6, 30);
		CHECK ( Text(Hours) == "M30 H0 | M30 H6 | M30 H12 | M30 H18" );

		KSchedule TwiceADay;
		TwiceADay.EveryHours(12);
		CHECK ( Text(TwiceADay) == "M0 H0 | M0 H12" );

		// every hour needs the minute only
		KSchedule EveryHour;
		EveryHour.EveryHours(1, 7);
		CHECK ( Text(EveryHour) == "M7" );

		// the entries of a schedule follow each other
		auto Schedule = AllKinds();
		REQUIRE_FALSE ( Schedule.HasError() );
		CHECK ( ToCalendarIntervals(Schedule).size() == 1 + 2 + 2 + 3 + 4 + 1 + 2 );
		CHECK ( Text(Schedule).starts_with("M0 H3 | M5 H21 W1 | M5 H21 W4 | M0 H0 W0 | M0 H0 W6 | M30 H4 D1 |") );
	}
#endif
}

#endif // DEKAF2_IS_LINUX || DEKAF2_IS_MACOS
