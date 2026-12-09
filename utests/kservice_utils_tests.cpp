#include "catch.hpp"

#include <dekaf2/system/os/bits/kservice_utils.h>
#include <dekaf2/time/scheduler/kschedule.h>
#include <dekaf2/core/strings/kstring.h>
#include <dekaf2/core/format/kformat.h>
#ifdef DEKAF2_IS_MACOS
	#include <dekaf2/data/json/kjson.h>
#endif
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

	SECTION("the paths of units")
	{
		using namespace detail::kservice;

		CHECK ( UnitDirectory(false) == "/etc/systemd/system" );
		CHECK ( UnitFilePath("report", false)           == "/etc/systemd/system/report.service" );
		CHECK ( UnitFilePath("report", false, ".timer") == "/etc/systemd/system/report.timer" );

		// the units of a user, if the user has a home directory
		auto sDirectory = UnitDirectory(true);

		if (!sDirectory.empty())
		{
			CHECK ( sDirectory.ends_with("/systemd/user") );
			CHECK ( UnitFilePath("report", true, ".timer") == kFormat("{}/report.timer", sDirectory) );
		}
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

	SECTION("a property list")
	{
		using detail::kservice::ToPlist;
		using detail::kservice::FromPlist;

		// the smallest one, as text
		KJSON jSmall;
		jSmall["Label"]     = "org.dekaf2.test";
		jSmall["RunAtLoad"] = true;

		CHECK ( ToPlist(jSmall, "a comment") ==
			"<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
			"<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
			"<!-- a comment -->\n"
			"<plist version=\"1.0\">\n"
			"\t<dict>\n"
			"\t\t<key>Label</key>\n"
			"\t\t<string>org.dekaf2.test</string>\n"
			"\t\t<key>RunAtLoad</key>\n"
			"\t\t<true/>\n"
			"\t</dict>\n"
			"</plist>\n" );

		// every type, nested, and text that XML has to escape
		KJSON jPlist;
		jPlist["Label"]            = "org.dekaf2.test";
		jPlist["ProgramArguments"] = KJSON::array({ "/bin/sh", "-c", "test \"$1\" = '<a & b>'", "" });
		jPlist["RunAtLoad"]        = false;
		jPlist["KeepAlive"]["SuccessfulExit"] = true;
		jPlist["Nice"]             = -5;
		jPlist["Ratio"]            = 0.5;
		jPlist["Empty"]            = KJSON::object();
		jPlist["None"]             = KJSON::array();

		KJSON jInterval;
		jInterval["Minute"] = 30;
		jInterval["Hour"]   = 6;
		jPlist["StartCalendarInterval"].push_back(jInterval);
		jInterval["Weekday"] = 0;
		jPlist["StartCalendarInterval"].push_back(jInterval);

		auto sPlist = ToPlist(jPlist, "generated by a test");
		auto jBack  = FromPlist(sPlist);

		CHECK ( jBack == jPlist );
		CHECK ( jBack("Nice").is_number_integer() );
		CHECK ( jBack("Ratio").is_number_float() );
		CHECK ( jBack("RunAtLoad").is_boolean() );
		CHECK ( jBack("StartCalendarInterval").size() == 2 );
		CHECK ( jBack("ProgramArguments").size() == 4 );
		CHECK ( sPlist.contains("&lt;a &amp; b&gt;") );

		// a null value is left out with its key
		auto jWithNull = jPlist;
		jWithNull["Nothing"] = KJSON();
		CHECK ( ToPlist(jWithNull, "generated by a test") == sPlist );

		// written by hand: on one line, with the two types that JSON does not have
		auto jByHand = FromPlist("<plist version=\"1.0\"><dict>"
		                         "<key>When</key><date>2026-12-08T03:00:00Z</date>"
		                         "<key>Blob</key><data>ZGVrYWYy</data>"
		                         "<key>Count</key><integer>3</integer>"
		                         "<key>On</key><true/>"
		                         "</dict></plist>");

		CHECK ( jByHand.is_object() );
		CHECK ( jByHand.size() == 4 );
		CHECK ( jByHand("When")  == "2026-12-08T03:00:00Z" );
		CHECK ( jByHand("Blob")  == "ZGVrYWYy" );
		CHECK ( jByHand("Count") == 3 );
		CHECK ( jByHand("On")    == true );

		// the root does not have to be a dict
		CHECK ( FromPlist("<plist version=\"1.0\"><array><string>a</string><string>b</string></array></plist>").size() == 2 );
		CHECK ( FromPlist(ToPlist(KJSON::array({ 1, 2, 3 }), "")).size() == 3 );

		// no property list
		CHECK ( FromPlist("").is_null() );
		CHECK ( FromPlist("<html><body/></html>").is_null() );
		CHECK ( FromPlist("<plist version=\"1.0\"/>").is_null() );
	}

	SECTION("the label of a job")
	{
		using namespace detail::kservice;

		CHECK ( MakeLabel("nightly-report")     == "org.dekaf2.nightly-report" );
		CHECK ( MakeLabel("net.example.report") == "net.example.report" );

		// and back
		CHECK ( LabelToName("org.dekaf2.nightly-report") == "nightly-report" );
		CHECK ( LabelToName("net.example.report")        == "net.example.report" );
		CHECK ( LabelToName("nightly-report")            == "nightly-report" );

		// a name with a dot is its own label, also with the prefix
		CHECK ( MakeLabel("org.dekaf2.nightly.report")   == "org.dekaf2.nightly.report" );
		CHECK ( LabelToName("org.dekaf2.nightly.report") == "org.dekaf2.nightly.report" );
		CHECK ( LabelToName("org.dekaf2.")               == "org.dekaf2." );

		for (KStringView sName : { "nightly-report", "net.example.report", "org.dekaf2.nightly.report", "a" })
		{
			INFO ( sName );
			CHECK ( MakeLabel(LabelToName(MakeLabel(sName))) == MakeLabel(sName) );
		}
	}

	SECTION("the paths of plists")
	{
		using namespace detail::kservice;

		CHECK ( PlistDirectory(false) == "/Library/LaunchDaemons" );
		CHECK ( PlistPath("net.example.report", false) == "/Library/LaunchDaemons/net.example.report.plist" );

		// the plists of a user, if the user has a home directory
		auto sDirectory = PlistDirectory(true);

		if (!sDirectory.empty())
		{
			CHECK ( sDirectory.ends_with("/Library/LaunchAgents") );
			CHECK ( PlistPath("net.example.report", true) == kFormat("{}/net.example.report.plist", sDirectory) );
		}
	}
#endif
}

#endif // DEKAF2_IS_LINUX || DEKAF2_IS_MACOS
