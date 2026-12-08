#include "catch.hpp"

#include <dekaf2/time/scheduler/kschedule.h>
#include <dekaf2/time/clock/ktime.h>
#include <dekaf2/core/strings/kstring.h>
#include <dekaf2/core/format/kformat.h>
#include <vector>

using namespace dekaf2;

TEST_CASE("KSchedule")
{
	SECTION("entries and their cron form")
	{
		KSchedule Schedule;

		CHECK ( Schedule.empty() );
		CHECK ( Schedule.ToCron().empty() );

		CHECK ( Schedule.Daily(KTimeOfDay(chrono::hours(3))) );
		CHECK ( Schedule.Weekly({ chrono::Thursday, chrono::Monday, chrono::Thursday }, KTimeOfDay(chrono::hours(21) + chrono::minutes(5))) );
		CHECK ( Schedule.Weekly({ chrono::Saturday, chrono::Sunday }, KTimeOfDay(chrono::hours(0))) );
		CHECK ( Schedule.Monthly({ 15, 1, 31, 15 }, KTimeOfDay(chrono::hours(4) + chrono::minutes(30))) );
		CHECK ( Schedule.EveryHours(6, 30) );
		CHECK ( Schedule.EveryHours(1) );
		CHECK ( Schedule.EveryHours(12, 59) );

		CHECK_FALSE ( Schedule.HasError() );
		CHECK_FALSE ( Schedule.empty() );

		std::vector<KString> Expected
		{
			"0 3 * * *",
			"5 21 * * 1,4",
			"0 0 * * 0,6",
			"30 4 1,15,31 * *",
			"30 */6 * * *",
			"0 * * * *",
			"59 */12 * * *"
		};

		CHECK ( Schedule.ToCron() == Expected );

		const auto& Entries = Schedule.Entries();

		REQUIRE ( Entries.size() == 7 );

		CHECK ( Entries[0].kind == KSchedule::Kind::Daily );
		CHECK ( Entries[0].Time == KTimeOfDay(chrono::hours(3)) );

		// lists are sorted, and have every value once
		CHECK ( Entries[1].kind == KSchedule::Kind::Weekly );
		CHECK ( (Entries[1].Weekdays == std::vector<chrono::weekday>{ chrono::Monday, chrono::Thursday }) );
		CHECK ( (Entries[2].Weekdays == std::vector<chrono::weekday>{ chrono::Sunday, chrono::Saturday }) );

		CHECK ( Entries[3].kind == KSchedule::Kind::Monthly );
		CHECK ( (Entries[3].Days == std::vector<uint8_t>{ 1, 15, 31 }) );

		CHECK ( Entries[4].kind == KSchedule::Kind::EveryHours );
		CHECK ( Entries[4].iHours == 6 );
		CHECK ( Entries[4].Time == KTimeOfDay(chrono::minutes(30)) );
		CHECK ( Entries[4].ToCron() == "30 */6 * * *" );

		Schedule.clear();
		CHECK ( Schedule.empty() );
	}

	SECTION("entries that cannot be used")
	{
		KSchedule Schedule;

		// a schedule has no seconds
		CHECK_FALSE ( Schedule.Daily(KTimeOfDay(chrono::hours(3) + chrono::seconds(1))) );
		CHECK ( Schedule.HasError() );
		CHECK_FALSE ( Schedule.GetLastError().empty() );
		CHECK_FALSE ( Schedule.Daily(KTimeOfDay(chrono::hours(3) + chrono::milliseconds(1))) );
		CHECK_FALSE ( Schedule.Weekly({ chrono::Monday }, KTimeOfDay(chrono::seconds(59))) );
		CHECK_FALSE ( Schedule.Monthly({ 1 }, KTimeOfDay(chrono::seconds(59))) );

		CHECK_FALSE ( Schedule.Weekly({}, KTimeOfDay(chrono::hours(3))) );
		CHECK_FALSE ( Schedule.Weekly({ chrono::Monday, chrono::weekday(9) }, KTimeOfDay(chrono::hours(3))) );

		CHECK_FALSE ( Schedule.Monthly({}, KTimeOfDay(chrono::hours(3))) );
		CHECK_FALSE ( Schedule.Monthly({ 1, 0 }, KTimeOfDay(chrono::hours(3))) );
		CHECK_FALSE ( Schedule.Monthly({ 32 }, KTimeOfDay(chrono::hours(3))) );

		// every N hours only for the N that divide a day
		for (uint8_t iHours : { 0, 5, 7, 9, 10, 11, 13, 16, 24, 48 })
		{
			INFO ( iHours );
			CHECK_FALSE ( Schedule.EveryHours(iHours) );
		}

		CHECK_FALSE ( Schedule.EveryHours(6, 60) );

		// nothing of this was added
		CHECK ( Schedule.empty() );

		// the error stays until it is cleared
		CHECK ( Schedule.Daily(KTimeOfDay(chrono::hours(3))) );
		CHECK ( Schedule.HasError() );
		Schedule.ClearError();
		CHECK_FALSE ( Schedule.HasError() );
		CHECK ( Schedule.Entries().size() == 1 );
	}

#if DEKAF2_HAS_TIMEZONES
	SECTION("next in a time zone")
	{
		// the next time of a schedule in a zone, asked with a UTC time and returned as wall clock and UTC time
		auto NextIn = [](const KSchedule& Schedule, KStringView sZone, KStringView sAfterUTC) -> KString
		{
			auto Next = Schedule.Next(KLocalTime(KUTCTime(sAfterUTC), sZone));

			if (!Next.ok())
			{
				return "none";
			}

			return kFormat("{} / {}", Next.to_string(), KUTCTime(Next).to_string());
		};

		KSchedule Empty;
		CHECK ( NextIn(Empty, "Europe/Berlin", "2026-12-07 02:00:00") == "none" );

		KSchedule Weekly;
		CHECK ( Weekly.Weekly({ chrono::Monday, chrono::Thursday }, KTimeOfDay(chrono::hours(3))) );
		CHECK ( NextIn(Weekly, "Europe/Berlin",    "2026-12-06 23:00:00") == "2026-12-07 03:00:00 / 2026-12-07 02:00:00" );
		CHECK ( NextIn(Weekly, "Europe/Berlin",    "2026-12-07 02:00:00") == "2026-12-10 03:00:00 / 2026-12-10 02:00:00" );
		CHECK ( NextIn(Weekly, "America/New_York", "2026-12-07 02:00:00") == "2026-12-07 03:00:00 / 2026-12-07 08:00:00" );

		// a month without the day is left out for that day
		KSchedule Monthly;
		CHECK ( Monthly.Monthly({ 31 }, KTimeOfDay(chrono::hours(4) + chrono::minutes(30))) );
		CHECK ( NextIn(Monthly, "UTC", "2027-01-31 04:30:00") == "2027-03-31 04:30:00 / 2027-03-31 04:30:00" );

		// every N hours counts from midnight
		KSchedule Hours;
		CHECK ( Hours.EveryHours(6, 30) );
		CHECK ( NextIn(Hours, "UTC", "2026-12-07 00:00:00") == "2026-12-07 00:30:00 / 2026-12-07 00:30:00" );
		CHECK ( NextIn(Hours, "UTC", "2026-12-07 00:30:00") == "2026-12-07 06:30:00 / 2026-12-07 06:30:00" );
		CHECK ( NextIn(Hours, "UTC", "2026-12-07 18:30:00") == "2026-12-08 00:30:00 / 2026-12-08 00:30:00" );

		// the earliest of several entries
		KSchedule Several;
		CHECK ( Several.Monthly({ 1 }, KTimeOfDay(chrono::hours(4))) );
		CHECK ( Several.Daily(KTimeOfDay(chrono::hours(22))) );
		CHECK ( Several.Weekly({ chrono::Monday }, KTimeOfDay(chrono::hours(3))) );
		CHECK ( NextIn(Several, "UTC", "2026-12-07 02:00:00") == "2026-12-07 03:00:00 / 2026-12-07 03:00:00" );
		CHECK ( NextIn(Several, "UTC", "2026-12-07 03:00:00") == "2026-12-07 22:00:00 / 2026-12-07 22:00:00" );
		CHECK ( NextIn(Several, "UTC", "2026-12-31 22:00:00") == "2027-01-01 04:00:00 / 2027-01-01 04:00:00" );

		// Berlin, 2027-03-28: the clock jumps from 02:00 to 03:00
		KSchedule Night;
		CHECK ( Night.Daily(KTimeOfDay(chrono::hours(2) + chrono::minutes(30))) );
		CHECK ( NextIn(Night, "Europe/Berlin", "2027-03-27 12:00:00") == "2027-03-28 03:00:00 / 2027-03-28 01:00:00" );
	}
#endif
}
