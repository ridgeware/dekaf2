#include "catch.hpp"

#include <dekaf2/core/init/dekaf2.h>
#include <dekaf2/time/clock/ktime.h>
#include <dekaf2/time/duration/kduration.h>
#include <dekaf2/system/os/ksystem.h>
#include <dekaf2/core/types/kscopeguard.h>
#include <dekaf2/core/strings/kstringutils.h>
#include <array>
#include <utility>
#include <type_traits>

#ifdef DEKAF2_IS_MACOS
#include <availability.h>
#endif

using namespace dekaf2;

namespace {
// compile-time detection of whether `T + D` / `T - D` is well-formed (a deleted overload that
// would be selected makes the expression ill-formed in the immediate context, i.e. yields false)
template<class T, class D, class = void> struct can_add : std::false_type {};
template<class T, class D> struct can_add<T, D, std::void_t<decltype(std::declval<T>() + std::declval<D>())>> : std::true_type {};
template<class T, class D, class = void> struct can_sub : std::false_type {};
template<class T, class D> struct can_sub<T, D, std::void_t<decltype(std::declval<T>() - std::declval<D>())>> : std::true_type {};
template<class T, class D, class = void> struct can_add_assign : std::false_type {};
template<class T, class D> struct can_add_assign<T, D, std::void_t<decltype(std::declval<T&>() += std::declval<D>())>> : std::true_type {};
template<class T, class D, class = void> struct can_sub_assign : std::false_type {};
template<class T, class D> struct can_sub_assign<T, D, std::void_t<decltype(std::declval<T&>() -= std::declval<D>())>> : std::true_type {};
} // end of anonymous namespace

TEST_CASE("KTime") {

	SECTION("kParseHTTPTimestamp")
	{
		static constexpr KStringView sOrigTime     = "Tue, 03 Aug 2021 10:23:42 GMT";
		static constexpr KStringView sBadOrigTime1 = "Tue, 03 Aug 2021 10:23:42 CET";
		static constexpr KStringView sBadOrigTime2 = "Tue, 03 NaN 2021 10:23:42 GMT";
		static constexpr KStringView sBadOrigTime3 = "10:23:42";

		KUnixTime tTime = kParseHTTPTimestamp(sOrigTime);
		CHECK ( tTime != KUnixTime(0) );
		auto sTime = kFormHTTPTimestamp(tTime);
		CHECK ( sTime == sOrigTime );
		CHECK ( kParseHTTPTimestamp(sBadOrigTime1).ok() == false );
		CHECK ( kParseHTTPTimestamp(sBadOrigTime2).ok() == false );
		CHECK ( kParseHTTPTimestamp(sBadOrigTime3).ok() == false );
	}

	SECTION("kParseSMTPTimestamp")
	{
		static constexpr KStringView sOrigTime1 = "Tue, 03 Aug 2021 10:23:42 -0000";
		static constexpr KStringView sOrigTime2 = "Tue, 03 Aug 2021 10:23:42 -0330";
		static constexpr KStringView sOrigTime3 = "Tue, 03 Aug 2021 10:23:42 +1101";
		static constexpr KStringView sOrigTime4 = "Tue, 03 Aug 2021 10:23:42 CET";
		static constexpr KStringView sBadOrigTime1 = "Tue, 03 Aug 2021 10:23:42 XXX";
		static constexpr KStringView sBadOrigTime2 = "Tue, 03 Aug 2021 10:23:42 -00";

		auto tTime = kParseSMTPTimestamp(sOrigTime1);
		auto tTime2 = kParseTimestamp(sOrigTime1);
		CHECK (tTime.ok());
		CHECK ( KUnixTime(tTime) == KUnixTime(tTime2) );
		CHECK ( KUTCTime(tTime) == KUTCTime(tTime2) );
		auto sTime = kFormSMTPTimestamp(tTime);
		CHECK (sTime == sOrigTime1);

		tTime = kParseSMTPTimestamp(sOrigTime2);
		tTime2 = kParseTimestamp(sOrigTime2);
		CHECK (tTime.ok());
		CHECK ( KUnixTime(tTime) == KUnixTime(tTime2) );
		CHECK ( KUTCTime(tTime) == KUTCTime(tTime2) );
		sTime = kFormSMTPTimestamp(tTime);
		CHECK (sTime == "Tue, 03 Aug 2021 13:53:42 -0000");

		tTime = kParseSMTPTimestamp(sOrigTime3);
		tTime2 = kParseTimestamp(sOrigTime3);
		CHECK (tTime.ok());
		CHECK ( KUnixTime(tTime) == KUnixTime(tTime2) );
		CHECK ( KUTCTime(tTime) == KUTCTime(tTime2) );
		sTime = kFormSMTPTimestamp(tTime);
		CHECK (sTime == "Mon, 02 Aug 2021 23:22:42 -0000");

		tTime = kParseSMTPTimestamp(sOrigTime4);
		tTime2 = kParseTimestamp(sOrigTime4);
		CHECK (tTime.ok());
		CHECK ( KUnixTime(tTime) == KUnixTime(tTime2) );
		sTime = kFormSMTPTimestamp(tTime);
		CHECK (sTime == "Tue, 03 Aug 2021 09:23:42 -0000");

		CHECK ( kParseSMTPTimestamp(sBadOrigTime1).ok() == false );
		CHECK ( kParseSMTPTimestamp(sBadOrigTime2).ok() == false );
	}

	SECTION("kTranslateSeconds")
	{
		CHECK ( KDuration::max().seconds() == chrono::seconds(9223372036) );
		CHECK ( kTranslateSeconds(KDuration::max().seconds().count()
								  , true ) == "292 yrs, 24 wks, 3 days, 23 hrs, 47 mins, 16 secs" );
		CHECK ( kTranslateSeconds(0            , false) == "less than a second" );
		CHECK ( kTranslateSeconds(1            , false) == "1 sec" );
		CHECK ( kTranslateSeconds(2            , false) == "2 secs" );
		CHECK ( kTranslateSeconds(1326257      , false) == "2.2 wks" );
		CHECK ( kTranslateSeconds(6348747235   , false) == "201.3 yrs" );
		CHECK ( kTranslateSeconds(2376         , false) == "39 mins, 36 secs" );
		CHECK ( kTranslateSeconds(23872        , false) == "6 hrs, 37 mins" );
		CHECK ( kTranslateSeconds(23           , false) == "23 secs" );
		CHECK ( kTranslateSeconds(123          , false) == "2 mins, 3 secs" );
		CHECK ( kTranslateSeconds(-1           , false) == "-1 sec" );
		CHECK ( kTranslateSeconds(-80          , false) == "-1.3 mins" );
		CHECK ( kTranslateSeconds(-3*60*60-15  , false) == "-3.0 hours" );
		CHECK ( kTranslateSeconds(9223372036+1 , false) == "a very long time" );
		CHECK ( kTranslateSeconds(KDuration::min().seconds().count()-1, false) == "a very long negative time" );
		CHECK ( kTranslateSeconds(120          , true ) == "2 mins" );
		CHECK ( kTranslateSeconds(0            , true ) == "less than a second" );
		CHECK ( kTranslateSeconds(1            , true ) == "1 sec" );
		CHECK ( kTranslateSeconds(2            , true ) == "2 secs" );
		CHECK ( kTranslateSeconds(1326257      , true ) == "2 wks, 1 day, 8 hrs, 24 mins, 17 secs" );
		CHECK ( kTranslateSeconds(-1326257     , true ) == "-2 wks, 1 day, 8 hrs, 24 mins, 17 secs" );
		CHECK ( kTranslateSeconds(6348747235   , true ) == "201 yrs, 16 wks, 3 days, 20 hrs, 53 mins, 55 secs" );
		CHECK ( kTranslateSeconds(23872        , true ) == "6 hrs, 37 mins, 52 secs" );
	}

	SECTION("kTranslateDuration")
	{
		using namespace std::chrono;

		CHECK ( kTranslateDuration(milliseconds(-1)    , false) == "-1 millisec" );
		CHECK ( kTranslateDuration(milliseconds(1001)  , false) == "1.001 secs" );
		CHECK ( kTranslateDuration(milliseconds(2002)  , false) == "2.002 secs" );
		CHECK ( kTranslateDuration(milliseconds(1000)  , false) == "1 sec" );
		CHECK ( kTranslateDuration(milliseconds(980)   , false) == "980 millisecs" );
		CHECK ( kTranslateDuration(microseconds(12345) , false) == "12.345 millisecs" );
		CHECK ( kTranslateDuration(microseconds(-12345), false) == "-12.345 millisecs" );
		CHECK ( kTranslateDuration(microseconds(345)   , false) == "345 microsecs" );
		CHECK ( kTranslateDuration(microseconds(1)     , false) == "1 microsec" );
		CHECK ( kTranslateDuration(nanoseconds(34567)  , false) == "34.567 microsecs" );
		CHECK ( kTranslateDuration(nanoseconds(54)     , false) == "54 nanosecs" );
		CHECK ( kTranslateDuration(nanoseconds(1)      , false) == "1 nanosec" );
		CHECK ( kTranslateDuration(nanoseconds::max()  , false) == "292.5 yrs" );
		CHECK ( kTranslateDuration(nanoseconds::max()  , true) == "292 yrs, 24 wks, 3 days, 23 hrs, 47 mins, 16 secs, 854 msecs, 775 µsecs, 807 nsecs" );
		// when printing negative two's complement min we now reduce it by 1 ns to avoid an integer overflow and cause UB
		CHECK ( kTranslateDuration(nanoseconds::min()  , true) == "-292 yrs, 24 wks, 3 days, 23 hrs, 47 mins, 16 secs, 854 msecs, 775 µsecs, 807 nsecs" );
		CHECK ( kTranslateDuration(nanoseconds::min()
								   +nanoseconds(1)     , true) == "-292 yrs, 24 wks, 3 days, 23 hrs, 47 mins, 16 secs, 854 msecs, 775 µsecs, 807 nsecs" );
	}

	SECTION("KUnixTime, KUTCTime and time_t")
	{
		// the conversions from and to time_t are explicit
		static_assert(!std::is_convertible<std::time_t, KUnixTime>::value, "time_t must not convert implicitly to KUnixTime");
		static_assert(!std::is_convertible<KUnixTime, std::time_t>::value, "KUnixTime must not convert implicitly to time_t");

		// seconds are added as a chrono duration - a number of any type is rejected
		static_assert(!can_add_assign<KUnixTime, std::time_t    >::value, "KUnixTime += time_t must be rejected");
		static_assert(!can_sub_assign<KUnixTime, std::time_t    >::value, "KUnixTime -= time_t must be rejected");
		static_assert(!can_add_assign<KUnixTime, int            >::value, "KUnixTime += int must be rejected");
		static_assert(!can_add_assign<KUnixTime, bool           >::value, "KUnixTime += bool must be rejected");
		static_assert(!can_add_assign<KUnixTime, double         >::value, "KUnixTime += double must be rejected");
		static_assert(!can_add_assign<KUTCTime,  std::time_t    >::value, "KUTCTime += time_t must be rejected");
		static_assert(!can_sub_assign<KUTCTime,  std::time_t    >::value, "KUTCTime -= time_t must be rejected");
		static_assert( can_add_assign<KUnixTime, chrono::seconds>::value, "KUnixTime += seconds must stay allowed");
		static_assert( can_sub_assign<KUnixTime, KDuration      >::value, "KUnixTime -= KDuration must stay allowed");
		static_assert( can_add_assign<KUTCTime,  chrono::seconds>::value, "KUTCTime += seconds must stay allowed");

		KUnixTime Time(std::time_t(123545656));
		CHECK ( Time == KUnixTime::from_time_t(123545656) );
		CHECK ( static_cast<std::time_t>(Time) == 123545656 );
	}

	SECTION("KBrokenDownTime")
	{
		CHECK ( sizeof(std::time_t) <=  8 );
		CHECK ( sizeof(KUnixTime)   <=  8 );

		if (sizeof(std::time_t) == sizeof(long long))
		{
			CHECK ( sizeof(KUnixTime)   == sizeof(std::time_t) );
		}

		CHECK ( sizeof(KUTCTime)    <= 56 );
		CHECK ( sizeof(KLocalTime)  <= 72 );
		CHECK ( sizeof(std::tm)     <= 56 );

		KUTCTime UTC1;
		CHECK ( UTC1.empty()                 );
		CHECK ( UTC1.to_unix()      == KUnixTime(0));
		UTC1 += chrono::seconds(1);
		UTC1 += chrono::seconds(86399);
		CHECK ( UTC1.empty()        == false );
		CHECK ( UTC1.to_string()    == "1970-01-02 00:00:00" );
		KLocalTime Local1;
		CHECK ( Local1.empty()               );
		KUTCTime UTC2(KUnixTime::from_time_t(123545656));
		CHECK ( UTC2.empty()        == false );
		CHECK ( UTC2.to_unix()      == KUnixTime(123545656) );

		CHECK ( UTC2.days().count()     == 30    );
		CHECK ( UTC2.months().count()   == 11    );
		CHECK ( UTC2.years().count()    == 1973  );
		CHECK ( UTC2.hours().count()    == 22    );
		CHECK ( UTC2.minutes().count()  == 14    );
		CHECK ( UTC2.seconds().count()  == 16    );
		CHECK ( UTC2.hours12().count()  == 10    );
		CHECK ( UTC2.weekday()          == chrono::Friday );
		CHECK ( UTC2.month()            == chrono::November );
		CHECK ( UTC2.is_pm()            == true  );
		CHECK ( UTC2.to_string()        == "1973-11-30 22:14:16" );
		CHECK ( UTC2.to_unix()          == KUnixTime(123545656) );
		UTC1 = UTC2;
		CHECK ( UTC1.to_unix()          == KUnixTime(123545656) );
		UTC1 = KUnixTime(126230399);
		CHECK ( UTC1.to_string()        == "1973-12-31 23:59:59" );
		CHECK ( UTC1.to_unix()          == KUnixTime(126230399) );
		UTC2 = UTC1.to_unix();
		CHECK ( (UTC2 == UTC1) );
		CHECK ( UTC2.weekday()          == chrono::Monday );
		CHECK ( UTC2.month()            == chrono::December );
		CHECK ( UTC2.is_pm()            == true  );
		UTC1 += chrono::seconds(2);
		CHECK ( UTC1.to_string()       == "1974-01-01 00:00:01" );
		CHECK ( UTC1.to_unix()      == KUnixTime(126230401) );
		CHECK ( UTC1.month()        == chrono::January );
		CHECK ( UTC1.weekday()      == chrono::Tuesday );
		CHECK ( UTC1.is_pm()        == false  );
		UTC1 -= chrono::seconds(2);
		CHECK ( UTC1.to_string()    == "1973-12-31 23:59:59" );
		CHECK ( UTC1.to_unix()      == KUnixTime(126230399) );
		CHECK ( UTC1.month()        == chrono::December );
		CHECK ( UTC1.weekday()      == chrono::Monday   );
		CHECK ( UTC1.is_pm()        == true  );

		auto SysTime = UTC1.to_sys();
		CHECK ( std::chrono::system_clock::to_time_t(SysTime) == UTC1.to_unix().to_time_t() );
		std::chrono::system_clock::time_point SysTime2 = UTC1.to_sys();
		CHECK ( SysTime == SysTime2 );

		UTC2 += std::chrono::minutes(34);
		CHECK ( UTC2.to_string()       == "1974-01-01 00:33:59" );
		UTC2 += std::chrono::seconds(1 * 60 * 60 * 24 * 365UL);
		CHECK ( UTC2.to_string()       == "1975-01-01 00:33:59" );
		UTC2 += chrono::days(365);
		CHECK ( UTC2.to_string()       == "1976-01-01 00:33:59" );
		UTC2 += chrono::days(70 * 365);
		CHECK ( UTC2.to_string()       == "2045-12-14 00:33:59" );
		UTC2 -= chrono::days(70 * 365);
		CHECK ( UTC2.to_string()       == "1976-01-01 00:33:59" );
		UTC2 += chrono::seconds(1 * 60 * 60 * 24 * 365UL);
		CHECK ( UTC2.to_string()       == "1976-12-31 00:33:59" );
		UTC2 += KDuration(std::chrono::seconds(2));
		CHECK ( UTC2.to_string()       == "1976-12-31 00:34:01" );
		UTC2 += KDuration(std::chrono::microseconds(2));
		CHECK ( UTC2.to_string()       == "1976-12-31 00:34:01" );
		UTC2 += KDuration(std::chrono::microseconds(1000123));
		CHECK ( UTC2.to_string()       == "1976-12-31 00:34:02" );
		UTC2 -= KDuration(std::chrono::microseconds(2000126));
		CHECK ( UTC2.to_string()       == "1976-12-31 00:33:59" ); // subseconds ..

		auto UTC3 = UTC2;
		UTC3 += std::chrono::seconds(61);
		auto tDiff1 = UTC3 - UTC2;
		CHECK ( tDiff1 == std::chrono::seconds(61) );
		auto tDiff2 = UTC3.to_unix() - UTC2;
		CHECK ( tDiff2 == std::chrono::seconds(61) );
		auto tDiff3 = UTC3 - UTC2.to_unix();
		CHECK ( tDiff3 == std::chrono::seconds(61) );
		auto dDiff4 = UTC3 - UTC2.to_sys();
		CHECK ( KDuration(dDiff4).seconds() == chrono::seconds(61) );
		auto dDiff5 = UTC3.to_sys() - UTC2;
		CHECK ( KDuration(dDiff5).seconds() == chrono::seconds(61) );

		auto tz = kFindTimezone("Europe/Paris", false);

		auto oldLocale = kGetGlobalLocale();

		if (tz != nullptr && kSetGlobalLocale("fr_FR.UTF-8"))
		{
			KAtScopeEnd( kSetGlobalLocale(oldLocale.name()) );

			KLocalTime Local1;
			Local1 = KLocalTime(UTC1);
			Local1 = KLocalTime(UTC1, tz);

			SysTime =  kFromLocalTime(Local1.to_local(), tz);
			CHECK ( std::chrono::system_clock::to_time_t(SysTime) == KUnixTime(Local1.to_sys()).to_time_t());

			if (Local1.get_utc_offset() == std::chrono::minutes(60))
			{
				// these checks only work correctly with timezone set to CET
				CHECK ( UTC1.to_string()         == "1973-12-31 23:59:59" );
				CHECK ( Local1.to_string()       == "1974-01-01 00:59:59" );
				CHECK ( Local1.get_utc_offset().count() == 3600 );
				CHECK ( Local1.days().count()    == 1     );
				CHECK ( Local1.months().count()  == 1     );
				CHECK ( Local1.years().count()   == 1974  );
				CHECK ( Local1.hours().count()   == 0     );
				CHECK ( Local1.minutes().count() == 59    );
				CHECK ( Local1.seconds().count() == 59    );
				CHECK ( Local1.hours12().count() == 12    );
				CHECK ( Local1.is_pm()           == false );
#if defined(DEKAF2_IS_WINDOWS)
				// Windows uses the OS/ICU zone db, which returns a localized abbrev
				// (e.g. "MEZ"), not the IANA "CET" - locale dependent, so just check non-empty
				CHECK ( !Local1.get_zone_abbrev().empty() );
#elif !defined(DEKAF2_HAS_MUSL)
				CHECK ( Local1.get_zone_abbrev() == "CET" );
#else
				CHECK ( Local1.get_zone_abbrev() == "CEMT" ); // ??
#endif
				CHECK ( Local1.get_zone_name()   == "Europe/Paris" );
				CHECK ( Local1.month()           == chrono::January );
				CHECK ( Local1.weekday()         == chrono::Tuesday );
				CHECK ( Local1.get_utc_offset() == chrono::minutes(60) );
#ifndef DEKAF2_HAS_MUSL
#ifdef __MAC_26_0
				// YES. THEY CHANGED THE MONTH AND DAY LOCALE NAMES WITH MACOS26.
				CHECK ( kFormTimestamp(std::locale(), KLocalTime(UTC1, tz), "{:L%A %c}") == "mardi mar.  1 janv. 00:59:59 1974" );
				CHECK ( kFormTimestamp(std::locale("de_DE.UTF-8"), KLocalTime(UTC1, kFindTimezone("America/Mexico_City", true)), "{:L%A %c}") == "Montag Mo. 31 Dez. 17:59:59 1973" );
#elif DEKAF2_IS_WINDOWS
				CHECK ( kFormTimestamp(std::locale(), KLocalTime(UTC1, tz), "{:L%A %c}") == "mardi 01/01/1974 00:59:59" );
				CHECK ( kFormTimestamp(std::locale("de_DE.UTF-8"), KLocalTime(UTC1, kFindTimezone("America/Mexico_City", true)), "{:L%A %c}") == "Montag 31.12.1973 17:59:59" );
#else
				CHECK ( kFormTimestamp(std::locale(), KLocalTime(UTC1, tz), "{:L%A %c}") == "Mardi Mar  1 jan 00:59:59 1974" );
				CHECK ( kFormTimestamp(std::locale("de_DE.UTF-8"), KLocalTime(UTC1, kFindTimezone("America/Mexico_City", true)), "{:L%A %c}") == "Montag Mo 31 Dez 17:59:59 1973" );
#endif
#endif
			}
		}

		tz = kFindTimezone("Asia/Tokyo", false);
		bool bHasTimezone = tz != nullptr;

		if (bHasTimezone)
		{
			// these checks do not rely on global environment settings


			KLocalTime Local1(UTC1, tz);

			bool bHasLocale = false;

			std::locale loc;
			try {
				loc = std::locale("fr_FR");
				bHasLocale = true;
			} catch (const std::exception& ex) {
				kPrintLine ( "cannot get locale fr_FR" );
			}

			SysTime =  kFromLocalTime(Local1.to_local(), Local1.get_time_zone());
			CHECK ( std::chrono::system_clock::to_time_t(SysTime) == KUnixTime(Local1.to_sys()).to_time_t());
			SysTime =  Local1.to_sys();
			CHECK ( std::chrono::system_clock::to_time_t(SysTime) == KUnixTime(Local1.to_sys()).to_time_t());
			CHECK ( Local1.get_utc_offset()  == chrono::seconds(32400));
			CHECK ( UTC1.to_string()         == "1973-12-31 23:59:59" );
			CHECK ( Local1.to_string()       == "1974-01-01 08:59:59" );
			CHECK ( Local1.days().count()    == 1     );
			CHECK ( Local1.months().count()  == 1     );
			CHECK ( Local1.years().count()   == 1974  );
			CHECK ( Local1.hours().count()   == 8     );
			CHECK ( Local1.minutes().count() == 59    );
			CHECK ( Local1.seconds().count() == 59    );
			CHECK ( Local1.hours12().count() == 8     );
			CHECK ( Local1.is_pm()           == false );
#ifdef DEKAF2_IS_WINDOWS
			// Windows uses the OS/ICU zone db, which returns a localized abbrev
			// (e.g. "GMT+9"), not the IANA "JST" - locale dependent, so just check non-empty
			CHECK ( !Local1.get_zone_abbrev().empty() );
#else
			CHECK ( Local1.get_zone_abbrev() == "JST" );
#endif
			CHECK ( Local1.get_zone_name()   == "Asia/Tokyo" );
			if (bHasLocale)
			{
				CHECK ( Local1.month()       == chrono::January );
				CHECK ( Local1.weekday()     == chrono::Tuesday );
#ifndef DEKAF2_HAS_MUSL
				if (bHasTimezone) {
#ifdef __MAC_26_0
					CHECK ( kFormTimestamp(std::locale("de_DE.UTF-8"), KLocalTime(UTC1, kFindTimezone("America/Mexico_City", true)), "{:L%A %c}") == "Montag Mo. 31 Dez. 17:59:59 1973" );
#elif DEKAF2_IS_WINDOWS
					CHECK ( kFormTimestamp(std::locale("de_DE.UTF-8"), KLocalTime(UTC1, kFindTimezone("America/Mexico_City", true)), "{:L%A %c}") == "Montag 31.12.1973 17:59:59" );
#else
					CHECK ( kFormTimestamp(std::locale("de_DE.UTF-8"), KLocalTime(UTC1, kFindTimezone("America/Mexico_City", true)), "{:L%A %c}") == "Montag Mo 31 Dez 17:59:59 1973" );
#endif
				}
#endif
			}
			// test for the day of year calculation
			CHECK ( Local1.to_tm().tm_yday   == 0     );
			Local1 = kParseLocalTimestamp("16.08.2011 12:00:00");
			CHECK ( Local1.yearday().count() == 228   );
			CHECK ( Local1.to_tm().tm_yday   == 227   );
			CHECK ( Local1.is_leap()         == false );
			Local1 = kParseLocalTimestamp("16.08.2012 12:00:00");
			CHECK ( Local1.yearday().count() == 229   );
			CHECK ( Local1.to_tm().tm_yday   == 228   );
			CHECK ( Local1.is_leap()         == true  );
		}
	}

	SECTION("kParseTimestamp")
	{
		auto tTime = kParseTimestamp("???, DD NNN YYYY hh:mm:ss ???", "Tue, 03 Aug 2021 10:23:42 GMT");
		auto sTime = kFormHTTPTimestamp(tTime);
		CHECK ( sTime == "Tue, 03 Aug 2021 10:23:42 GMT" );
		sTime = kFormTimestamp(tTime);
		CHECK ( sTime == "2021-08-03 10:23:42" );
		sTime = kFormTimestamp(tTime, "");
		CHECK ( sTime == "2021-08-03 10:23:42" );
		sTime = kFormTimestamp(tTime, "hello");
		CHECK ( sTime == "hello" );

		tTime = kParseTimestamp("???, DD NNN YYYY hh:mm:ss zzz", "Tue, 03 Aug 2021 10:23:42 GMT");
		sTime = kFormHTTPTimestamp(tTime);
		CHECK ( sTime == "Tue, 03 Aug 2021 10:23:42 GMT" );

		tTime = kParseTimestamp("???, DD NNN YYYY hh:mm:ss ZZZZZ", "Tue, 03 Aug 2021 10:23:42 -0430");
		sTime = kFormHTTPTimestamp(tTime);
		CHECK ( sTime == "Tue, 03 Aug 2021 14:53:42 GMT" );

		tTime = kParseTimestamp("???, DD NNN YYYY hh:mm:ss ZZZZZ", "Tue,  3 Aug 2021 10:23:42 -0430");
		sTime = kFormHTTPTimestamp(tTime);
		CHECK ( sTime == "Tue, 03 Aug 2021 14:53:42 GMT" );

		tTime = kParseTimestamp("???, DD NNN YY hh:mm:ss ZZZZZ", "Tue, 03 Aug 21 10:23:42 -0430");
		sTime = kFormHTTPTimestamp(tTime);
		CHECK ( sTime == "Tue, 03 Aug 2021 14:53:42 GMT" );

		tTime = kParseTimestamp("???, DD NNN YYYY hh:mm:ss zzz", "Tue, 03 Aug 2021 10:23:42 PDT");
		sTime = kFormHTTPTimestamp(tTime);
		CHECK ( sTime == "Tue, 03 Aug 2021 17:23:42 GMT" );

		tTime = kParseTimestamp("Tue, 03 Aug 2021 10:23:42 GMT");
		sTime = kFormHTTPTimestamp(tTime);
		CHECK ( sTime == "Tue, 03 Aug 2021 10:23:42 GMT" );

		tTime = kParseTimestamp("Tue, 03 Aug 2021 10:23:42 -0430");
		sTime = kFormHTTPTimestamp(tTime);
		CHECK ( sTime == "Tue, 03 Aug 2021 14:53:42 GMT" );

		tTime = kParseTimestamp("Tue,  3 Aug 2021 10:23:42 -0430");
		sTime = kFormHTTPTimestamp(tTime);
		CHECK ( sTime == "Tue, 03 Aug 2021 14:53:42 GMT" );
	}

	SECTION("kParseTimestamp 12-hour clock")
	{
		// hour 12 is the special case on the 12-hour dial:
		// 12 AM is midnight (00:00), 12 PM is noon (12:00)
		static constexpr KStringView sFormat = "NNN DD, YYYY hh:mm:ss aa";

		static constexpr std::array<std::pair<KStringView, KStringView>, 12> Timestamps
		{{
			{ "Jun 15, 2024 12:00:00 AM", "2024-06-15 00:00:00" },
			{ "Jun 15, 2024 12:59:59 AM", "2024-06-15 00:59:59" },
			{ "Jun 15, 2024 12:00:00 PM", "2024-06-15 12:00:00" },
			{ "Jun 15, 2024 12:59:59 PM", "2024-06-15 12:59:59" },
			{ "Jun 15, 2024 12:00:00 am", "2024-06-15 00:00:00" },
			{ "Jun 15, 2024 12:00:00 pm", "2024-06-15 12:00:00" },
			{ "Jun 15, 2024 01:00:00 AM", "2024-06-15 01:00:00" },
			{ "Jun 15, 2024 01:00:00 PM", "2024-06-15 13:00:00" },
			{ "Jun 15, 2024 11:59:59 AM", "2024-06-15 11:59:59" },
			{ "Jun 15, 2024 11:59:59 PM", "2024-06-15 23:59:59" },
			// hour 0 is not on a 12-hour dial, but is accepted since ever
			{ "Jun 15, 2024 00:30:00 AM", "2024-06-15 00:30:00" },
			{ "Jun 15, 2024 00:30:00 PM", "2024-06-15 12:30:00" },
		}};

		for (auto& Timestamp : Timestamps)
		{
			auto tTime = kParseTimestamp(sFormat, Timestamp.first);
			INFO  ( Timestamp.first );
			CHECK ( tTime.ok() );
			auto sTime = kFormTimestamp(tTime);
			INFO  ( Timestamp.second );
			CHECK ( sTime == Timestamp.second );
		}

		// hours beyond 12 do not exist on a 12-hour dial
		CHECK_FALSE ( kParseTimestamp(sFormat, "Jun 15, 2024 13:00:00 AM").ok() );
		CHECK_FALSE ( kParseTimestamp(sFormat, "Jun 15, 2024 13:00:00 PM").ok() );
	}

	SECTION("kParseTimestamp single-digit hour and day")
	{
		// US formats write hour and day of month without leading zeros
		auto tTime = kParseTimestamp("NNN DD, YYYY h:mm:ss aa", "Jun 15, 2024 2:39:58 PM");
		CHECK ( tTime.ok() );
		CHECK ( kFormTimestamp(tTime) == "2024-06-15 14:39:58" );

		tTime = kParseTimestamp("NNN D, YYYY hh:mm:ss aa", "Jun 5, 2024 12:39:58 AM");
		CHECK ( tTime.ok() );
		CHECK ( kFormTimestamp(tTime) == "2024-06-05 00:39:58" );

		tTime = kParseTimestamp("NNN D, YYYY h:mm:ss aa", "Jun 5, 2024 2:39:58 PM");
		CHECK ( tTime.ok() );
		CHECK ( kFormTimestamp(tTime) == "2024-06-05 14:39:58" );

		// a single-digit field consumes exactly one digit
		CHECK_FALSE ( kParseTimestamp("NNN D, YYYY h:mm:ss aa" , "Jun 15, 2024 2:39:58 PM" ).ok() );
		CHECK_FALSE ( kParseTimestamp("NNN DD, YYYY h:mm:ss aa", "Jun 15, 2024 12:39:58 PM").ok() );

		// SQL Server space-pads day and hour instead - the day is handled by
		// the D format char itself, the hour by a literal space in the format
		tTime = kParseTimestamp("NNN DD YYYY  h:mm:ss:SSSaa", "Jun  5 2024  2:39:58:000PM");
		CHECK ( tTime.ok() );
		CHECK ( kFormTimestamp(tTime) == "2024-06-05 14:39:58" );
	}

	SECTION("kParseTimestamp day of month")
	{
		// the day has to exist in the month
		CHECK       ( kParseTimestamp("YYYY-MM-DD", "2020-02-29").ok() );
		CHECK_FALSE ( kParseTimestamp("YYYY-MM-DD", "2020-02-30").ok() );
		CHECK_FALSE ( kParseTimestamp("YYYY-MM-DD", "2021-02-29").ok() );
		CHECK       ( kParseTimestamp("YYYY-MM-DD", "2000-02-29").ok() );
		CHECK_FALSE ( kParseTimestamp("YYYY-MM-DD", "2100-02-29").ok() );
		CHECK       ( kParseTimestamp("YYYY-MM-DD", "2020-04-30").ok() );
		CHECK_FALSE ( kParseTimestamp("YYYY-MM-DD", "2020-04-31").ok() );
		CHECK       ( kParseTimestamp("YYYY-MM-DD", "2020-12-31").ok() );
		CHECK_FALSE ( kParseTimestamp("DD NNN YYYY", "31 Jun 2020").ok() );
		// day 0 does not exist, and neither does a date without a day
		CHECK_FALSE ( kParseTimestamp("YYYY-MM-DD", "2020-04-00").ok() );
		CHECK_FALSE ( kParseTimestamp("YYYY-MM"   , "2020-04"   ).ok() );
		CHECK_FALSE ( kParseTimestamp("hh:mm:ss"  , "12:30:00"  ).ok() );
		// also with a detected format
		CHECK       ( kParseTimestamp("2020-02-29 12:00:00").ok() );
		CHECK_FALSE ( kParseTimestamp("2021-02-29 12:00:00").ok() );
	}

	SECTION("kParseTimestamp leap second")
	{
		// second 60 is the first second of the next minute, in all result types
		auto tTime = kParseTimestamp("YYYY-MM-DDThh:mm:ssZ", "1998-12-31T23:59:60Z");
		CHECK ( tTime.ok() );
		CHECK ( kFormTimestamp(KUnixTime(tTime)) == "1999-01-01 00:00:00" );
		CHECK ( kFormTimestamp(KUTCTime (tTime)) == "1999-01-01 00:00:00" );

		tTime = kParseTimestamp("YYYY-MM-DDThh:mm:ssZ", "1998-12-31T12:30:60Z");
		CHECK ( tTime.ok() );
		CHECK ( kFormTimestamp(KUnixTime(tTime)) == "1998-12-31 12:31:00" );
		CHECK ( kFormTimestamp(KUTCTime (tTime)) == "1998-12-31 12:31:00" );

		tTime = kParseTimestamp("YYYY-MM-DDThh:mm:ssZZZ:ZZ", "1998-12-31T15:59:60-08:00");
		CHECK ( tTime.ok() );
		CHECK ( kFormTimestamp(KUnixTime(tTime)) == "1999-01-01 00:00:00" );
		CHECK ( kFormTimestamp(KUTCTime (tTime)) == "1999-01-01 00:00:00" );

		CHECK_FALSE ( kParseTimestamp("YYYY-MM-DDThh:mm:ssZ", "1998-12-31T23:59:61Z").ok() );
	}

	SECTION("kParseTimestamp UTC marker")
	{
		// a single Z in the format takes the UTC marker at the end of a timestamp, in upper and lower case
		auto tTime = kParseTimestamp("YYYY-MM-DDThh:mm:ssZ", "2024-03-08T17:10:42Z");
		CHECK ( tTime.ok() );
		CHECK ( kFormTimestamp(tTime) == "2024-03-08 17:10:42" );

		tTime = kParseTimestamp("YYYY-MM-DDThh:mm:ssZ", "2024-03-08T17:10:42z");
		CHECK ( tTime.ok() );
		CHECK ( kFormTimestamp(tTime) == "2024-03-08 17:10:42" );

		CHECK_FALSE ( kParseTimestamp("YYYY-MM-DDThh:mm:ssZ", "2024-03-08T17:10:42x").ok() );
		CHECK_FALSE ( kParseTimestamp("YYYY-MM-DDThh:mm:ssZ", "2024-03-08T17:10:42+").ok() );
		CHECK_FALSE ( kParseTimestamp("YYYY-MM-DDThh:mm:ssZ", "2024-03-08T17:10:42" ).ok() );
	}

	SECTION("kParseTimestamp subseconds")
	{
		// digits after the ninth are dropped
		auto tNine    = kParseTimestamp("YYYY-MM-DDThh:mm:ss.SSSSSSSSSZ"      , "1985-04-12T00:59:59.123456789Z"      );
		auto tFifteen = kParseTimestamp("YYYY-MM-DDThh:mm:ss.SSSSSSSSSSSSSSSZ", "1985-04-12T00:59:59.123456789123456Z");
		CHECK ( tNine.ok()    );
		CHECK ( tFifteen.ok() );
		CHECK ( KUnixTime(tNine) == KUnixTime(tFifteen) );
		CHECK ( kFormTimestamp(tFifteen) == "1985-04-12 00:59:59" );
		CHECK ( KUnixTime(tFifteen) - KUnixTime(kParseTimestamp("1985-04-12 00:59:59")) >= chrono::microseconds(123456) );

		// but they have to be digits
		CHECK_FALSE ( kParseTimestamp("YYYY-MM-DDThh:mm:ss.SSSSSSSSSSSSSSSZ", "1985-04-12T00:59:59.123456789x23456Z").ok() );
		CHECK_FALSE ( kParseTimestamp("YYYY-MM-DDThh:mm:ss.SSSSSSSSSSSSSSSZ", "1985-04-12T00:59:59.12345678912345Z" ).ok() );
	}

	SECTION("kParseTimestamp 2")
	{
		static constexpr std::array<std::pair<KStringView, KStringView>, 149> Timestamps
		{{
			{ "2024-03-08T17:10:42.440000-01:30","Fri, 08 Mar 2024 18:40:42 GMT" },

			{ "Tue, 16 Aug 2021 11:23:42 +0100", "Mon, 16 Aug 2021 10:23:42 GMT" },

			{ "2024-03-18T15:03:45.881460216Z" , "Mon, 18 Mar 2024 15:03:45 GMT" },
			{ "Tue, 17 Aug 2021 12:23:42 CEST" , "Tue, 17 Aug 2021 10:23:42 GMT" },
			{ "Tu, 17 Aug 2021 12:23:42 +0200" , "Tue, 17 Aug 2021 10:23:42 GMT" },
			{ "Fri Oct 24 15:32:27 2014 +0400" , "Fri, 24 Oct 2014 11:32:27 GMT" },
			{ "Fri Oct 24 15:32:29 +0400 2006" , "Tue, 24 Oct 2006 11:32:29 GMT" },

			{ "Tue, 18 Aug 2021 11:23:42 CET"  , "Wed, 18 Aug 2021 10:23:42 GMT" },
			{ "2021-08-19 03:23:42.211 -0700"  , "Thu, 19 Aug 2021 10:23:42 GMT" },
			{ "2021-08-20 03:23:42,211 -0700"  , "Fri, 20 Aug 2021 10:23:42 GMT" },
			{ "Tu, 18 Aug 2021 12:23:42 CEST"  , "Wed, 18 Aug 2021 10:23:42 GMT" },
			{ "2021 Aug 21 12:23:42.211 CEST"  , "Sat, 21 Aug 2021 10:23:42 GMT" },
			{ "Tue Aug 18 12:23:42 CEST 2021"  , "Wed, 18 Aug 2021 10:23:42 GMT" },
			{ "2021-08-18T10:23:42.12345600Z"  , "Wed, 18 Aug 2021 10:23:42 GMT" },

			{ "2021 Aug 22 11:23:42.211 CET"   , "Sun, 22 Aug 2021 10:23:42 GMT" },
			{ "2021-08-23 02:53:42.211-0730"   , "Mon, 23 Aug 2021 10:23:42 GMT" },
			{ "2021-08-24 02:53:42,211-0730"   , "Tue, 24 Aug 2021 10:23:42 GMT" },
			{ "Tu, 18 Aug 2021 11:23:42 CET"   , "Wed, 18 Aug 2021 10:23:42 GMT" },
			{ "Fri Oct 24 15:32:27 EDT 2014"   , "Fri, 24 Oct 2014 19:32:27 GMT" },
			{ "2021-08-18T10:23:42.1234560Z"   , "Wed, 18 Aug 2021 10:23:42 GMT" },

			{ "2021-08-18T10:23:42.123456Z"    , "Wed, 18 Aug 2021 10:23:42 GMT" },

			{ "25/Aug/2021:02:53:42 -0730"     , "Wed, 25 Aug 2021 10:23:42 GMT" },
			{ "26/Aug/2021 02:53:42 -0730"     , "Thu, 26 Aug 2021 10:23:42 GMT" },
			{ "Aug 27 02:53:42 -0730 2021"     , "Fri, 27 Aug 2021 10:23:42 GMT" },
			{ "2021-08-18T10:23:42.12345Z"     , "Wed, 18 Aug 2021 10:23:42 GMT" },

			{ "2021-08-28 02:53:42 -0730"      , "Sat, 28 Aug 2021 10:23:42 GMT" },
			{ "2021-08-18T10:23:42.1234Z"      , "Wed, 18 Aug 2021 10:23:42 GMT" },

			{ "Aug 29, 2021 10:23:42 AM"       , "Sun, 29 Aug 2021 10:23:42 GMT" },
			{ "Aug 30, 2021 10:23:42 PM"       , "Mon, 30 Aug 2021 22:23:42 GMT" }, // test PM as well
			{ "Jun 15, 2024 12:00:00 AM"       , "Sat, 15 Jun 2024 00:00:00 GMT" }, // 12 AM is midnight
			{ "Jun 15, 2024 12:00:00 PM"       , "Sat, 15 Jun 2024 12:00:00 GMT" }, // 12 PM is noon
			{ "Jun 15, 2024 2:39:58 PM"        , "Sat, 15 Jun 2024 14:39:58 GMT" }, // single-digit hour (US convention)
			{ "Jun 5, 2024 12:39:58 AM"        , "Wed, 05 Jun 2024 00:39:58 GMT" }, // single-digit day
			{ "Jun 5, 2024 2:39:58 PM"         , "Wed, 05 Jun 2024 14:39:58 GMT" }, // single-digit day and hour
			{ "Jun 5, 2024 12:00:00 AM"        , "Wed, 05 Jun 2024 00:00:00 GMT" }, // midnight, single-digit day
			{ "Jan  1 1900 12:00:00:000AM"     , "Mon, 01 Jan 1900 00:00:00 GMT" }, // SQL Server CONVERT style 109 (FreeTDS date rendering)
			{ "Jun 15 2024 12:39:58:123PM"     , "Sat, 15 Jun 2024 12:39:58 GMT" }, // style 109, noon
			{ "Jun  5 2024  2:39:58:000PM"     , "Wed, 05 Jun 2024 14:39:58 GMT" }, // style 109, space padded day and hour
			{ "Jun 15 2024  2:39:58:000AM"     , "Sat, 15 Jun 2024 02:39:58 GMT" }, // style 109, space padded hour
			{ "Oct 12 2026 12:00:00:AM"        , "Mon, 12 Oct 2026 00:00:00 GMT" }, // Sybase 12-hour rendering without milliseconds
			{ "Oct 12 2026  2:00:00:PM"        , "Mon, 12 Oct 2026 14:00:00 GMT" }, // dito, space padded hour
			{ "2021-08-31 02:53:42-0730"       , "Tue, 31 Aug 2021 10:23:42 GMT" },
			{ "2021-08-10T02:53:42-0730"       , "Tue, 10 Aug 2021 10:23:42 GMT" },
			{ "2021-08-11T10:23:42.321Z"       , "Wed, 11 Aug 2021 10:23:42 GMT" },
			{ "2021 Aug 12 10:23:42.321"       , "Thu, 12 Aug 2021 10:23:42 GMT" },
			{ "13-Aug-2021 10:23:42.321"       , "Fri, 13 Aug 2021 10:23:42 GMT" },
			{ "2021 Aug 14 11:23:42 CET"       , "Sat, 14 Aug 2021 10:23:42 GMT" },

			{ "2021-08-15 11:23:42 CET"        , "Sun, 15 Aug 2021 10:23:42 GMT" },
			{ "2021-08-16 10:23:42.335"        , "Mon, 16 Aug 2021 10:23:42 GMT" },
			{ "2021-08-17T10:23:42.335"        , "Tue, 17 Aug 2021 10:23:42 GMT" },
			{ "2021-08-18 10:23:42,335"        , "Wed, 18 Aug 2021 10:23:42 GMT" },
			{ "2021-08-19*10:23:42:335"        , "Thu, 19 Aug 2021 10:23:42 GMT" },

			{ "20210820102342.123456Z"         , "Fri, 20 Aug 2021 10:23:42 GMT" },

			{ "20210820 10:23:42.345"          , "Fri, 20 Aug 2021 10:23:42 GMT" },

			{ "Aug 21 2021 10:23:42"           , "Sat, 21 Aug 2021 10:23:42 GMT" },
			{ "10:23:42 Aug 22 2021"           , "Sun, 22 Aug 2021 10:23:42 GMT" },
			{ "Aug 23 10:23:42 2021"           , "Mon, 23 Aug 2021 10:23:42 GMT" },
			{ "2021-08-24T10:23:42Z"           , "Tue, 24 Aug 2021 10:23:42 GMT" },
			{ "25 Aug 2021 10:23:42"           , "Wed, 25 Aug 2021 10:23:42 GMT" },
			{ "26-Aug-2021 10:23:42"           , "Thu, 26 Aug 2021 10:23:42 GMT" },
			{ "27/Aug/2021 10:23:42"           , "Fri, 27 Aug 2021 10:23:42 GMT" },
			{ "28/Aug/2021:10:23:42"           , "Sat, 28 Aug 2021 10:23:42 GMT" },

			{ "10:23:42 Aug 4 2021"            , "Wed, 04 Aug 2021 10:23:42 GMT" },
			{ "Aug 5 10:23:42 2021"            , "Thu, 05 Aug 2021 10:23:42 GMT" },
			{ "Aug 6 2021 10:23:42"            , "Fri, 06 Aug 2021 10:23:42 GMT" },
			{ "7 Aug 2021 10:23:42"            , "Sat, 07 Aug 2021 10:23:42 GMT" },
			{ "8-Aug-2021 10:23:42"            , "Sun, 08 Aug 2021 10:23:42 GMT" },
			{ "9/Aug/2021 10:23:42"            , "Mon, 09 Aug 2021 10:23:42 GMT" },

			{ "2021.8.10 10:23:42"             , "Tue, 10 Aug 2021 10:23:42 GMT" },
			{ "2021-8-11 10:23:42"             , "Wed, 11 Aug 2021 10:23:42 GMT" },
			{ "2021/8/12 10:23:42"             , "Thu, 12 Aug 2021 10:23:42 GMT" },
			{ "2021.10.2 10:23:42"             , "Sat, 02 Oct 2021 10:23:42 GMT" },
			{ "2021-10-3 10:23:42"             , "Sun, 03 Oct 2021 10:23:42 GMT" },
			{ "2021/10/4 10:23:42"             , "Mon, 04 Oct 2021 10:23:42 GMT" },

			{ "2021.8.1 10:23:42"              , "Sun, 01 Aug 2021 10:23:42 GMT" },
			{ "2021-8-2 10:23:42"              , "Mon, 02 Aug 2021 10:23:42 GMT" },
			{ "2021/8/3 10:23:42"              , "Tue, 03 Aug 2021 10:23:42 GMT" },

			{ "2021-08-29 10:23:42"            , "Sun, 29 Aug 2021 10:23:42 GMT" },
			{ "2021-08-30T10:23:42"            , "Mon, 30 Aug 2021 10:23:42 GMT" },
			{ "2021-08-31*10:23:42"            , "Tue, 31 Aug 2021 10:23:42 GMT" },
			{ "2021/08/10 10:23:42"            , "Tue, 10 Aug 2021 10:23:42 GMT" },
			{ "2021/08/11*10:23:42"            , "Wed, 11 Aug 2021 10:23:42 GMT" },
			{ "10:23:42 12-08-2021"            , "Thu, 12 Aug 2021 10:23:42 GMT" },
			{ "13-08-2021 10:23:42"            , "Fri, 13 Aug 2021 10:23:42 GMT" },
			{ "10:23:42 14.08.2021"            , "Sat, 14 Aug 2021 10:23:42 GMT" },
			{ "15.08.2021 10:23:42"            , "Sun, 15 Aug 2021 10:23:42 GMT" },
			{ "10:23:42 16/08/2021"            , "Mon, 16 Aug 2021 10:23:42 GMT" },
			{ "17/08/2021 10:23:42"            , "Tue, 17 Aug 2021 10:23:42 GMT" },

			{ "10:23:42 18-08-21"              , "Wed, 18 Aug 2021 10:23:42 GMT" },
			{ "19-08-21 10:23:42"              , "Thu, 19 Aug 2021 10:23:42 GMT" },
			{ "10:23:42 20.08.21"              , "Fri, 20 Aug 2021 10:23:42 GMT" },
			{ "21.08.21 10:23:42"              , "Sat, 21 Aug 2021 10:23:42 GMT" },
			{ "10:23:42 22/08/21"              , "Sun, 22 Aug 2021 10:23:42 GMT" },
			{ "23/08/21 10:23:42"              , "Mon, 23 Aug 2021 10:23:42 GMT" },

			{ "23.10.2021 10:23"               , "Sat, 23 Oct 2021 10:23:00 GMT" },
			{ "24/10/2021 10:23"               , "Sun, 24 Oct 2021 10:23:00 GMT" },
			{ "25-10-2021 10:23"               , "Mon, 25 Oct 2021 10:23:00 GMT" },
			{ "20210824T102342Z"               , "Tue, 24 Aug 2021 10:23:42 GMT" },

			{ "23.1.2021 10:23"                , "Sat, 23 Jan 2021 10:23:00 GMT" },
			{ "24/1/2021 10:23"                , "Sun, 24 Jan 2021 10:23:00 GMT" },
			{ "25-1-2021 10:23"                , "Mon, 25 Jan 2021 10:23:00 GMT" },
			{ "3.10.2021 10:23"                , "Sun, 03 Oct 2021 10:23:00 GMT" },
			{ "4/10/2021 10:23"                , "Mon, 04 Oct 2021 10:23:00 GMT" },
			{ "5-10-2021 10:23"                , "Tue, 05 Oct 2021 10:23:00 GMT" },
			{ "210825 10:23:42"                , "Wed, 25 Aug 2021 10:23:42 GMT" },

			{ "3.1.2021 10:23"                 , "Sun, 03 Jan 2021 10:23:00 GMT" },
			{ "4/1/2021 10:23"                 , "Mon, 04 Jan 2021 10:23:00 GMT" },
			{ "5-1-2021 10:23"                 , "Tue, 05 Jan 2021 10:23:00 GMT" },
			{ "20210826102342"                 , "Thu, 26 Aug 2021 10:23:42 GMT" },

			{ "Aug 27, 2021"                   , "Fri, 27 Aug 2021 00:00:00 GMT" },

			{ "Aug 3, 2021"                    , "Tue, 03 Aug 2021 00:00:00 GMT" },
			{ "2021 Aug 16"                    , "Mon, 16 Aug 2021 00:00:00 GMT" },
			{ "17-Aug-2021"                    , "Tue, 17 Aug 2021 00:00:00 GMT" },
			{ "Aug 18 2021"                    , "Wed, 18 Aug 2021 00:00:00 GMT" },
			{ "19 Aug 2021"                    , "Thu, 19 Aug 2021 00:00:00 GMT" },
			{ "20/Aug/2021"                    , "Fri, 20 Aug 2021 00:00:00 GMT" },

			{ "21/08/2021"                     , "Sat, 21 Aug 2021 00:00:00 GMT" },
			{ "22-08-2021"                     , "Sun, 22 Aug 2021 00:00:00 GMT" },
			{ "23.08.2021"                     , "Mon, 23 Aug 2021 00:00:00 GMT" },
			{ "2021/08/24"                     , "Tue, 24 Aug 2021 00:00:00 GMT" },
			{ "2021-08-25"                     , "Wed, 25 Aug 2021 00:00:00 GMT" },
			{ "2021.08.26"                     , "Thu, 26 Aug 2021 00:00:00 GMT" },

			{ "3.12.2021"                      , "Fri, 03 Dec 2021 00:00:00 GMT" },
			{ "30.8.2021"                      , "Mon, 30 Aug 2021 00:00:00 GMT" },
			{ "3/12/2021"                      , "Fri, 03 Dec 2021 00:00:00 GMT" },
			{ "30/8/2021"                      , "Mon, 30 Aug 2021 00:00:00 GMT" },
			{ "2021/12/3"                      , "Fri, 03 Dec 2021 00:00:00 GMT" },
			{ "2021-12-3"                      , "Fri, 03 Dec 2021 00:00:00 GMT" },
			{ "2021/1/12"                      , "Tue, 12 Jan 2021 00:00:00 GMT" },
			{ "2021-1-13"                      , "Wed, 13 Jan 2021 00:00:00 GMT" },
			{ "1.12.2021"                      , "Wed, 01 Dec 2021 00:00:00 GMT" },
			{ "2/12/2021"                      , "Thu, 02 Dec 2021 00:00:00 GMT" },
			{ "3-12-2021"                      , "Fri, 03 Dec 2021 00:00:00 GMT" },
			{ "13-1-2021"                      , "Wed, 13 Jan 2021 00:00:00 GMT" },

			{ "2021/1/3"                       , "Sun, 03 Jan 2021 00:00:00 GMT" },
			{ "2021.1.4"                       , "Mon, 04 Jan 2021 00:00:00 GMT" },
			{ "2021-1-5"                       , "Tue, 05 Jan 2021 00:00:00 GMT" },
			{ "27/08/21"                       , "Fri, 27 Aug 2021 00:00:00 GMT" },
			{ "28-08-21"                       , "Sat, 28 Aug 2021 00:00:00 GMT" },
			{ "29.08.21"                       , "Sun, 29 Aug 2021 00:00:00 GMT" },
			{ "20210830"                       , "Mon, 30 Aug 2021 00:00:00 GMT" },

			{ "2.12.21"                        , "Thu, 02 Dec 2021 00:00:00 GMT" },
			{ "12.1.21"                        , "Tue, 12 Jan 2021 00:00:00 GMT" },
			{ "3/12/21"                        , "Fri, 03 Dec 2021 00:00:00 GMT" },
			{ "13/1/21"                        , "Wed, 13 Jan 2021 00:00:00 GMT" },

			{ "2.3.21"                         , "Tue, 02 Mar 2021 00:00:00 GMT" },
			{ "3/4/21"                         , "Sat, 03 Apr 2021 00:00:00 GMT" },
			{ "4/5/21"                         , "Tue, 04 May 2021 00:00:00 GMT" },
			{ "210831"                         , "Tue, 31 Aug 2021 00:00:00 GMT" },
		}};

		for (auto& Timestamp : Timestamps)
		{
			auto tTime = kParseTimestamp(Timestamp.first);
			INFO  ( Timestamp.first );
			CHECK ( tTime.ok() );
			auto sTime = kFormHTTPTimestamp(tTime);
			INFO  ( Timestamp.second );
			CHECK ( sTime == Timestamp.second );
		}
	}

#ifdef DEKAF2_IS_OSX
	// windows and linux have differing month and day names in e.g. French than MacOS,
	// and linux distributions use different ones over the years, too
	SECTION("kParseTimestamp localized")
	{
		static constexpr std::array<std::pair<KStringView, KStringView>, 19> Timestamps
		{{
			{ "Mer, 03 fév 2021 11:23:42 +0100", "Wed, 03 Feb 2021 10:23:42 GMT" },
			{ "Mer, 03 fév 2021 12:23:42 CEST" , "Wed, 03 Feb 2021 10:23:42 GMT" },
			{ "Mer, 03 fév 2021 11:23:42 CET"  , "Wed, 03 Feb 2021 10:23:42 GMT" },
			{ "2021 fév 03 12:23:42.211 CEST"  , "Wed, 03 Feb 2021 10:23:42 GMT" },
			{ "2021 fév 03 11:23:42.211 CET"   , "Wed, 03 Feb 2021 10:23:42 GMT" },
			{ "03/fév/2021:02:53:42 -0730"     , "Wed, 03 Feb 2021 10:23:42 GMT" },
			{ "03/fév/2021 02:53:42 -0730"     , "Wed, 03 Feb 2021 10:23:42 GMT" },
			{ "fév 03 02:53:42 -0730 2021"     , "Wed, 03 Feb 2021 10:23:42 GMT" },
			{ "fév 03, 2021 10:23:42 AM"       , "Wed, 03 Feb 2021 10:23:42 GMT" },
			{ "fév 03, 2021 10:23:42 PM"       , "Wed, 03 Feb 2021 22:23:42 GMT" },
			{ "2021 fév 03 10:23:42.321"       , "Wed, 03 Feb 2021 10:23:42 GMT" },
			{ "03-fév-2021 10:23:42.321"       , "Wed, 03 Feb 2021 10:23:42 GMT" },
			{ "2021 fév 03 11:23:42 CET"       , "Wed, 03 Feb 2021 10:23:42 GMT" },
			{ "fév 03 2021 10:23:42"           , "Wed, 03 Feb 2021 10:23:42 GMT" },
			{ "10:23:42 fév 03 2021"           , "Wed, 03 Feb 2021 10:23:42 GMT" },
			{ "03 fév 2021 10:23:42"           , "Wed, 03 Feb 2021 10:23:42 GMT" },
			{ "03-fév-2021 10:23:42"           , "Wed, 03 Feb 2021 10:23:42 GMT" },
			{ "03/fév/2021 10:23:42"           , "Wed, 03 Feb 2021 10:23:42 GMT" },
			{ "03/fév/2021:10:23:42"           , "Wed, 03 Feb 2021 10:23:42 GMT" },
		}};

		auto oldLocale = kGetGlobalLocale();

		if (kSetGlobalLocale("fr_FR.UTF-8"))
		{
			KAtScopeEnd( kSetGlobalLocale(oldLocale.name()) );

			for (auto& Timestamp : Timestamps)
			{
				auto tTime = kParseTimestamp(Timestamp.first);
				auto sTime = kFormHTTPTimestamp(tTime);
				INFO  ( Timestamp.first );
				CHECK ( sTime == Timestamp.second );
			}
		}
	}
#endif

	SECTION("kGetTimezoneOffset")
	{
		CHECK ( kGetTimezoneOffset("XYZ" ) == chrono::minutes(-1)  );
		CHECK ( kGetTimezoneOffset("GMT" ) == std::chrono::seconds(0)   );
		CHECK ( kGetTimezoneOffset("CET" ) == std::chrono::seconds(1 * 60 * 60) );
		CHECK ( kGetTimezoneOffset("NPT" ) == std::chrono::seconds((5 * 60 + 45) * 60) );
		CHECK ( kGetTimezoneOffset("NZST") == std::chrono::seconds(12 * 60 * 60) );
		CHECK ( kGetTimezoneOffset("COST") == std::chrono::seconds(-4 * 60 * 60) );
		CHECK ( kGetTimezoneOffset("HST" ) == std::chrono::seconds(-10 * 60 * 60) );
	}

	SECTION("comparison")
	{
		KUTCTime a = KUnixTime(123456);
		KUTCTime b = KUnixTime(12345);
		if (a > b)
		{
			CHECK ( true );
		}
		else
		{
			CHECK ( false );
		}
		CHECK ( (a >  b) );
		CHECK ( (a >= b) );
		CHECK ( (a != b) );
		CHECK ( (b <  a) );
		CHECK ( (b <= a) );

		KLocalTime c = KLocalTime(b);
		CHECK       ( (a >  c) );
		CHECK       ( (a >= c) );
		CHECK_FALSE ( (a == c) );
		CHECK       ( (a != c) );
		CHECK       ( (c <  a) );
		CHECK       ( (c <= a) );

		CHECK_FALSE ( (c >  a) );
		CHECK_FALSE ( (c >= a) );
		CHECK       ( (c != a) );
		CHECK_FALSE ( (a <  c) );
		CHECK_FALSE ( (a <= c) );
	}

#ifdef DEKAF2_IS_OSX
	// windows has differing month and day names in e.g. French than MacOS,
	// and linux distributions use different ones over the years, too
	SECTION("kGetLocalizedMonthName")
	{
		auto oldLocale = kGetGlobalLocale();

		if (kSetGlobalLocale("fr_FR.UTF-8"))
		{
			KAtScopeEnd( kSetGlobalLocale(oldLocale.name()) );

#ifdef __MAC_26_0
			CHECK ( kGetLocalMonthName( chrono::February,  true) == "févr."    );
			CHECK ( kGetLocalMonthName( chrono::August  ,  true) == "août"     );
			CHECK ( kGetLocalMonthName( chrono::January , false) == "janvier"  );
			CHECK ( kGetLocalMonthName( chrono::December, false) == "décembre" );

			CHECK ( kGetLocalDayName( chrono::Monday   ,  true) == "lun."     );
			CHECK ( kGetLocalDayName( chrono::Wednesday,  true) == "mer."     );
			CHECK ( kGetLocalDayName( chrono::Monday   , false) == "lundi"    );
			CHECK ( kGetLocalDayName( chrono::Wednesday, false) == "mercredi" );
#else
			CHECK ( kGetLocalMonthName( chrono::February,  true) == "fév"      );
			CHECK ( kGetLocalMonthName( chrono::August  ,  true) == "aoû"      );
			CHECK ( kGetLocalMonthName( chrono::January , false) == "janvier"  );
			CHECK ( kGetLocalMonthName( chrono::December, false) == "décembre" );

			CHECK ( kGetLocalDayName( chrono::Monday   ,  true) == "Lun"      );
			CHECK ( kGetLocalDayName( chrono::Wednesday,  true) == "Mer"      );
			CHECK ( kGetLocalDayName( chrono::Monday   , false) == "Lundi"    );
			CHECK ( kGetLocalDayName( chrono::Wednesday, false) == "Mercredi" );
#endif
		}
		/*

		 With the current implementation, month and day names will stick
		 to the first locale they were used with

		 if (kSetGlobalLocale("de_DE.UTF-8"))
		 {
		 KAtScopeEnd( kSetGlobalLocale(oldLocale.name()) );

		 CHECK ( kGetMonthName( 0,  true, true) == "Jan"      );
		 CHECK ( kGetMonthName( 2,  true, true) == "Mär"      );
		 CHECK ( kGetMonthName( 0, false, true) == "Januar"   );
		 CHECK ( kGetMonthName(11, false, true) == "Dezember" );

		 CHECK ( kGetDayName( 1,  true, true) == "Mo"       );
		 CHECK ( kGetDayName( 3,  true, true) == "Mi"       );
		 CHECK ( kGetDayName( 1, false, true) == "Montag"   );
		 CHECK ( kGetDayName( 3, false, true) == "Mittwoch" );
		 }

		 if (kSetGlobalLocale("en_US.UTF-8"))
		 {
		 KAtScopeEnd( kSetGlobalLocale(oldLocale.name()) );

		 CHECK ( kGetMonthName( 0,  true, true) == "Jan"      );
		 CHECK ( kGetMonthName( 2,  true, true) == "Mar"      );
		 CHECK ( kGetMonthName( 0, false, true) == "January"   );
		 CHECK ( kGetMonthName(11, false, true) == "December" );

		 CHECK ( kGetDayName( 1,  true, true) == "Mon"       );
		 CHECK ( kGetDayName( 3,  true, true) == "Wed"       );
		 CHECK ( kGetDayName( 1, false, true) == "Monday"   );
		 CHECK ( kGetDayName( 3, false, true) == "Wednesday" );
		 }
		 */

	}
#endif

	SECTION("KUnixTime")
	{
		// check that our own constexpr from_time_t() works correctly (take care to keep time_t small enough
		// for 32 bit time_t ..)
		CHECK ( KUnixTime::from_time_t(2445823474) == std::chrono::system_clock::from_time_t(2445823474) );
		auto tp = std::chrono::system_clock::now();
		KUnixTime UT = tp;
		// check that our own constexpr to_time_t() works correctly
		CHECK ( KUnixTime::to_time_t(UT) == std::chrono::system_clock::to_time_t(tp) );

		// check that time conversions don't have overflows
		KUnixTime UMax = KUnixTime::max();
		KUnixTime UMin = KUnixTime::min();

		if (KUnixTime::duration(1) == chrono::microseconds(1))
		{
			// MacOS
			CHECK ( UMax.to_string() == "32103-01-10 04:00:54"  );
#if DEKAF2_HAS_FMT_FORMAT
			CHECK ( UMin.to_string() == "-28164-12-21 04:00:54" );
#else // strange difference.. TODO
			CHECK ( UMin.to_string() == "-28164-12-21 19:59:05" );
#endif
		}
		else if (KUnixTime::duration(1) == chrono::nanoseconds(1))
		{
			// Linux
			CHECK ( UMax.to_string() == "2262-04-11 23:47:16"  );
			CHECK ( UMin.to_string() == "1677-09-21 23:47:16" );
		}
		else if (KUnixTime::duration(1) == chrono::nanoseconds(100))
		{
			// Windows
			CHECK ( UMax.to_string() == "31197-09-14 02:48:05"  );
			CHECK ( UMin.to_string() == "-27258-04-19 02:48:05" );
		}
		else if (KUnixTime::duration(1) > chrono::microseconds(1))
		{
			INFO  ( kFormat("bad system clock duration of {} (larger than a microsecond)", KUnixTime::duration(1)) );
			CHECK ( false );
		}

		KUnixTime Tp(2445823474);
		CHECK ( Tp.time_since_epoch() == chrono::milliseconds(2445823474000) );
		KDuration D = chrono::milliseconds(50);
		auto Tp2 = Tp + D;
		CHECK ( Tp2.time_since_epoch() == chrono::milliseconds(2445823474050) );
		auto Tp3 = Tp;
		Tp3 += D;
		CHECK ( Tp3.time_since_epoch() == chrono::milliseconds(2445823474050) );
		Tp3 -= D;
		CHECK ( Tp3.time_since_epoch() == chrono::milliseconds(2445823474000) );
		Tp2 = Tp - D;
		CHECK ( Tp2.time_since_epoch() == chrono::milliseconds(2445823473950) );
		Tp2 = Tp;
		Tp2 += chrono::seconds(50);
		CHECK ( Tp2.time_since_epoch() == chrono::milliseconds(2445823524000) );
		Tp2 -= chrono::seconds(50);
		CHECK ( Tp2.time_since_epoch() == chrono::milliseconds(2445823474000) );
	}

	SECTION("chrono duration arithmetic preserves the type")
	{
		// std::chrono::duration types must behave like KDuration for operator +/- and must
		// NOT decay KUnixTime / KSteadyTime / KUTCTime to their std::chrono base types

		KUnixTime U(2445823474);

		// KUnixTime +/- std::chrono::duration must stay a KUnixTime (and not a std::chrono::time_point)
		static_assert(std::is_same<decltype(U + chrono::seconds(1)        ), KUnixTime>::value, "KUnixTime + seconds must stay KUnixTime");
		static_assert(std::is_same<decltype(chrono::seconds(1) + U        ), KUnixTime>::value, "seconds + KUnixTime must stay KUnixTime");
		static_assert(std::is_same<decltype(U - chrono::milliseconds(1)   ), KUnixTime>::value, "KUnixTime - milliseconds must stay KUnixTime");
		static_assert(std::is_same<decltype(U + chrono::hours(1)          ), KUnixTime>::value, "KUnixTime + hours must stay KUnixTime");
		static_assert(std::is_same<decltype(U + KDuration(chrono::seconds(1))), KUnixTime>::value, "KUnixTime + KDuration must stay KUnixTime");

		CHECK ( (U + chrono::seconds(60)).time_since_epoch() == chrono::milliseconds(2445823534000) );
		CHECK ( (chrono::seconds(60) + U).time_since_epoch() == chrono::milliseconds(2445823534000) );
		CHECK ( (U - chrono::minutes(1) ).time_since_epoch() == chrono::milliseconds(2445823414000) );

		// KSteadyTime +/- std::chrono::duration must stay a KSteadyTime
		KSteadyTime S = KSteadyTime::now();
		static_assert(std::is_same<decltype(S + chrono::seconds(1)), KSteadyTime>::value, "KSteadyTime + seconds must stay KSteadyTime");
		static_assert(std::is_same<decltype(chrono::seconds(1) + S), KSteadyTime>::value, "seconds + KSteadyTime must stay KSteadyTime");
		static_assert(std::is_same<decltype(S - chrono::seconds(1)), KSteadyTime>::value, "KSteadyTime - seconds must stay KSteadyTime");
		CHECK ( (S + chrono::seconds(10)) - S == chrono::seconds(10) );

		// KUTCTime now supports binary +/- with durations, always returning a KUTCTime
		// (previously + chrono::seconds was ill-formed, and + chrono::days silently returned a
		// date-only KDate, dropping the time of day)
		static_assert(std::is_same<decltype(KUTCTime() + chrono::seconds(1)), KUTCTime>::value, "KUTCTime + seconds must be KUTCTime");
		static_assert(std::is_same<decltype(KUTCTime() + chrono::days(1)   ), KUTCTime>::value, "KUTCTime + days must be KUTCTime (not KDate)");
		static_assert(std::is_same<decltype(chrono::days(1) + KUTCTime()   ), KUTCTime>::value, "days + KUTCTime must be KUTCTime");
		static_assert(std::is_same<decltype(KUTCTime() - chrono::hours(1)  ), KUTCTime>::value, "KUTCTime - hours must be KUTCTime");

		KUTCTime T(KDate(chrono::year(2024)/3/10), KTimeOfDay(chrono::hours(12), chrono::minutes(30), chrono::seconds(45)));

		// adding days uses calendar semantics and keeps the time of day
		KUTCTime Td = T + chrono::days(3);
		CHECK ( Td.years().count()    == 2024 );
		CHECK ( unsigned(Td.month())  == 3    );
		CHECK ( Td.days().count()     == 13   );
		CHECK ( Td.hours().count()    == 12   ); // time of day preserved
		CHECK ( Td.minutes().count()  == 30   );
		CHECK ( Td.seconds().count()  == 45   );

		// adding sub-day durations works on the time of day and keeps the date
		KUTCTime Th = T + chrono::hours(2);
		CHECK ( Th.days().count()     == 10   ); // date preserved
		CHECK ( Th.hours().count()    == 14   );
		KUTCTime Ts = T - chrono::seconds(45);
		CHECK ( Ts.minutes().count()  == 30   );
		CHECK ( Ts.seconds().count()  == 0    );

		// chrono::months / chrono::years are forbidden on the time points (they would silently use
		// average durations instead of calendar math) - deleted, so they must not even compile
		static_assert(!can_add<KUnixTime,      chrono::months>::value, "KUnixTime + months must be forbidden");
		static_assert(!can_add<KUnixTime,      chrono::years >::value, "KUnixTime + years must be forbidden");
		static_assert(!can_add<chrono::months, KUnixTime     >::value, "months + KUnixTime must be forbidden");
		static_assert(!can_sub<KUnixTime,      chrono::months>::value, "KUnixTime - months must be forbidden");
		static_assert(!can_add<KSteadyTime,    chrono::months>::value, "KSteadyTime + months must be forbidden");
		static_assert(!can_add<KSteadyTime,    chrono::years >::value, "KSteadyTime + years must be forbidden");
		// but on a broken-down KUTCTime calendar month/year arithmetic stays allowed
		static_assert( can_add<KUTCTime,       chrono::months>::value, "KUTCTime + months must stay allowed (calendar)");
		static_assert( can_add<KUTCTime,       chrono::years >::value, "KUTCTime + years must stay allowed (calendar)");
	}

	SECTION("diff")
	{
		{
			KUTCTime Date1("1.5.2006 12:00");
			KUTCTime Date2("3.5.2007 11:00");
			auto d = Date2 - Date1;
			CHECK ( d.days().count() == 366 );
			auto diff = static_cast<time_t>(Date2 - Date1);
			CHECK ( diff == 367 * 86400 - 3600 );
			KDuration duration = chrono::seconds(diff);
			CHECK ( duration.days() == chrono::days(366) );
		}
		{
			KUTCTime Date1(KUnixTime::from_time_t(3298462375));
			KUTCTime Date2(KUnixTime::from_time_t(3298462342));
			auto d = Date1 - Date2;
			auto days = d.days();
		}
	}

	SECTION("KTimeOfDay")
	{
		KUnixTime U = kParseTimestamp("20.12.2022 14:37:56");
		KTimeOfDay TD = U;
		CHECK ( TD.hours().count()   == 14    );
		CHECK ( TD.hours12().count() == 2     );
		CHECK ( TD.hours24().count() == 14    );
		CHECK ( TD.minutes().count() == 37    );
		CHECK ( TD.seconds().count() == 56    );
		CHECK ( TD.is_negative()     == false );
		CHECK ( TD.subseconds().count() == 0  );
		CHECK ( TD.is_am()           == false );
		CHECK ( TD.is_pm()           == true  );
		CHECK ( TD.to_string()       == "14:37:56" );
		CHECK ( TD.to_string("{:%H.%M.%S}") == "14.37.56" );
		CHECK ( kFormat("{:%H.%M.%S}", TD) == "14.37.56" );

		TD += chrono::hours(16);
		CHECK ( TD.hours().count()   == 6     );
		TD += chrono::minutes(188);
		CHECK ( TD.hours().count()   == 9     );
		CHECK ( TD.minutes().count() == 45    );
		TD += chrono::seconds(chrono::seconds(86400) + chrono::hours(2) + chrono::minutes(6) + chrono::seconds(2));
		CHECK ( TD.hours().count()   == 11    );
		CHECK ( TD.minutes().count() == 51    );
		CHECK ( TD.seconds().count() == 58    );

		TD = kParseTimestamp("2022-12-20 14:37:56.789");
		CHECK ( TD.hours().count()   == 14 );
		CHECK ( TD.minutes().count() == 37 );
		CHECK ( TD.seconds().count() == 56 );
		CHECK ( TD.is_negative()     == false );
		CHECK ( TD.subseconds() == chrono::milliseconds(789) );

		TD = KUnixTime(1671547076);
		CHECK ( TD.hours().count()   == 14 );
		CHECK ( TD.minutes().count() == 37 );
		CHECK ( TD.seconds().count() == 56 );
		CHECK ( TD.is_negative()     == false );
		CHECK ( TD.subseconds() == chrono::milliseconds(0) );

		auto TD2 = TD;
		CHECK       ( TD == TD2 );
		CHECK_FALSE ( TD != TD2 );
		TD2 += chrono::milliseconds(1);
		CHECK       ( TD <  TD2 );
		CHECK       ( TD <= TD2 );
		CHECK_FALSE ( TD >  TD2 );
		CHECK_FALSE ( TD >= TD2 );

		TD2 -= chrono::milliseconds(1);
		TD2 -= chrono::hours(3) + chrono::minutes(1);
		auto D = TD - TD2;
		CHECK ( D == KDuration(chrono::hours(3) + chrono::minutes(1)) );

		KConstTimeOfDay CTD(chrono::hours(14), chrono::minutes(18), chrono::seconds(12));
		KTimeOfDay TDx(CTD);
		CHECK ( TDx.hours().count()   == 14    );
		CHECK ( TDx.minutes().count() == 18    );
		CHECK ( TDx.seconds().count() == 12    );
	}

	SECTION("kFormTimeStamp")
	{
		auto now = kNow();
		auto sNow = kFormTimestamp();
		auto now2 = kParseTimestamp(sNow);
		auto diff = KUnixTime(now2) - now;
		CHECK ( chrono::duration_cast<chrono::seconds>(diff).count() < 3 );
		auto tz = kFindTimezone("Asia/Tokyo", false);
		KUnixTime U("12:34:56 16.08.2022");
		CHECK ( kFormTimestamp(U) == "2022-08-16 12:34:56" );
		if (tz)
		{
			CHECK ( kFormTimestamp(KLocalTime(U, tz), "{:%Y-%m-%d %H:%M:%S}") == "2022-08-16 21:34:56" );
		}
	}

	SECTION("custom formatters")
	{
		KUnixTime U = kParseTimestamp("12:34:56 16.08.2022");
		CHECK ( kFormat("{:%F %T}", U) == "2022-08-16 12:34:56" );
		KUTCTime UTC("12:34:56 16.08.2022");
		auto tz = kFindTimezone("Asia/Tokyo", false);
		if (tz)
		{
			KLocalTime Local(UTC, tz);
#if DEKAF2_HAS_FMT_FORMAT && !defined(DEKAF2_IS_WINDOWS)
			CHECK ( kFormat("{:%Z: %F %T}, {:%Z: %F %T}", UTC, Local) == "UTC: 2022-08-16 12:34:56, JST: 2022-08-16 21:34:56" );
#else
			// on Windows %Z yields the localized OS zone name (e.g. "Romance Standard Time"),
			// not the IANA abbrev, so check the date/time without the zone name there
			CHECK ( kFormat("{:%F %T}, {:%F %T}", UTC, Local) == "2022-08-16 12:34:56, 2022-08-16 21:34:56" );
#endif
		}
		CHECK ( kFormat("{}", UTC.hours()) == "12h" );
		//			CHECK ( kFormat("{}", UTC.days())  == "16d" );
		// mind you that days/months/years do not yet work.. (but would output e.g. "16[86400]s" for 16 days)
	}

	SECTION("utc dates")
	{
		KUTCTime Date0;
		CHECK ( Date0.ok() == false );
		Date0.to_trunc();
		CHECK ( Date0.ok() == true );
		CHECK ( Date0.month() == chrono::January    );
		CHECK ( Date0.day()   == chrono::day(1)     );
		CHECK ( Date0.last_day() == chrono::day(31) );
		CHECK ( Date0.year()  == chrono::year(0)    );
		CHECK ( Date0.is_leap()== true              );

		KUTCTime Date1;
		Date1.year(2024);
		CHECK ( Date1.ok() == false );
		Date1.month(8);
		CHECK ( Date1.ok() == false );
		Date1.day(16);
		CHECK ( Date1.ok() == true );
		CHECK ( Date1.month() == chrono::August     );
		CHECK ( Date1.day()   == chrono::day(16)    );
		CHECK ( Date1.last_day() == chrono::day(31) );
		CHECK ( Date1.year()  == chrono::year(2024) );
		CHECK ( Date1.is_leap()== true              );
		CHECK ( Date1.to_string() == "2024-08-16 00:00:00"   );
		CHECK ( kFormat("{:%d/%m/%Y %H:%M:%S}", Date1) == "16/08/2024 00:00:00" );

		Date1 = KUTCTime(chrono::year(2023)/3/8);
		Date1 += chrono::months(1);
		CHECK ( Date1.month() == chrono::April      );
		CHECK ( Date1.day()   == chrono::day(8)     );
		CHECK ( Date1.last_day() == chrono::day(30) );
		CHECK ( Date1.year()  == chrono::year(2023) );
		CHECK ( Date1.is_leap()== false             );

		Date1 = KUTCTime(chrono::year(2023)/2/28);
		Date1 += chrono::days(1);
		CHECK ( Date1.month() == chrono::March      );
		CHECK ( Date1.day()   == chrono::day(1)     );
		CHECK ( Date1.last_day() == chrono::day(31) );
		CHECK ( Date1.year()  == chrono::year(2023) );
		CHECK ( Date1.is_leap()== false             );

		Date1 -= chrono::days(1);
		CHECK ( Date1.month() == chrono::February   );
		CHECK ( Date1.day()   == chrono::day(28)    );
		CHECK ( Date1.last_day() == chrono::day(28) );
		CHECK ( Date1.year()  == chrono::year(2023) );
		CHECK ( Date1.is_leap()== false             );

		Date1 = KUTCTime(chrono::year(2024)/2/28);
		Date1 += chrono::days(1);
		CHECK ( Date1.month() == chrono::February   );
		CHECK ( Date1.day()   == chrono::day(29)    );
		CHECK ( Date1.last_day() == chrono::day(29) );
		CHECK ( Date1.year()  == chrono::year(2024) );
		CHECK ( Date1.is_leap()== true              );

		KUTCTime Date2(chrono::year(2018)/8/16);
		CHECK_FALSE ( Date2 == Date1 );
		CHECK       ( Date2 != Date1 );
		CHECK_FALSE ( Date2 >  Date1 );
		CHECK_FALSE ( Date2 >= Date1 );
		CHECK       ( Date2 <  Date1 );
		CHECK       ( Date2 <= Date1 );

		Date2 = Date1;
		CHECK       ( Date2 == Date1 );
		CHECK_FALSE ( Date2 != Date1 );
		CHECK_FALSE ( Date2 >  Date1 );
		CHECK       ( Date2 >= Date1 );
		CHECK_FALSE ( Date2 <  Date1 );
		CHECK       ( Date2 <= Date1 );

		Date2 = Date1 + chrono::years(2);
		CHECK ( Date2.ok() == true  ); // 2026-02-28 ..
		CHECK ( Date2.month() == chrono::February   );
		CHECK ( Date2.day()   == chrono::day(28)    );
		CHECK ( Date2.last_day() == chrono::day(28) );
		CHECK ( Date2.year()  == chrono::year(2026) );
		CHECK ( Date2.is_leap()== false             );

		Date2 = Date1 + chrono::years(2);
		Date2.day(29);
		CHECK ( Date2.ok() == false ); // 2026-02-29 ..
		Date2.to_ceil();
		CHECK ( Date2.ok() == true  ); // 2026-03-01 ..
		CHECK ( Date2.month() == chrono::March   );
		CHECK ( Date2.day()   == chrono::day(1)    );
		CHECK ( Date2.last_day() == chrono::day(31) );
		CHECK ( Date2.year()  == chrono::year(2026) );
		CHECK ( Date2.is_leap()== false             );

		Date2 = Date1 + chrono::months(8);
		Date2 = Date1 + chrono::days(60);
	}

	SECTION("local dates")
	{
		KLocalTime Date0;
		CHECK ( Date0.ok() == false );

		// this sets the local time to the equivalent of the utc time at 00:00 mm:ss,
		// which means that the day of month differs if the utc offset is negative
		// (westwards)
		auto Date1 = KLocalTime(chrono::year(2023)/3/8);
		CHECK ( Date1.month() == chrono::March       );
		if (Date1.get_utc_offset() >= chrono::seconds(0))
		{
			CHECK ( Date1.day()   == chrono::day(8)  );
		}
		else
		{
			CHECK ( Date1.day()   == chrono::day(7)  );
		}
		CHECK ( Date1.last_day() == chrono::day(31)  );
		CHECK ( Date1.year()   == chrono::year(2023) );
		CHECK ( Date1.is_leap()== false              );

		Date1 = KLocalTime(chrono::year(2024)/2/29);
		CHECK ( Date1.month() == chrono::February    );
		if (Date1.get_utc_offset() >= chrono::seconds(0))
		{
			CHECK ( Date1.day()   == chrono::day(29) );
		}
		else
		{
			CHECK ( Date1.day()   == chrono::day(28) );
		}
		CHECK ( Date1.last_day() == chrono::day(29)  );
		CHECK ( Date1.year()   == chrono::year(2024) );
		CHECK ( Date1.is_leap()== true               );
		// do not check on local time conversion - it may differ
//		CHECK ( Date1.to_string() == "2024-02-29 00:00:00"   );
//		CHECK ( kFormat("{:%d/%m/%Y %H:%M:%S}", Date1) == "29/02/2024 00:00:00" );

		KLocalTime Date2(chrono::year(2018)/8/16);
		CHECK_FALSE ( ( Date2 == Date1 ) );
		CHECK       ( ( Date2 != Date1 ) );
		CHECK_FALSE ( ( Date2 >  Date1 ) );
		CHECK_FALSE ( ( Date2 >= Date1 ) );
		CHECK       ( ( Date2 <  Date1 ) );
		CHECK       ( ( Date2 <= Date1 ) );

		Date2 = Date1;
		CHECK       ( ( Date2 == Date1 ) );
		CHECK_FALSE ( ( Date2 != Date1 ) );
		CHECK_FALSE ( ( Date2 >  Date1 ) );
		CHECK       ( ( Date2 >= Date1 ) );
		CHECK_FALSE ( ( Date2 <  Date1 ) );
		CHECK       ( ( Date2 <= Date1 ) );
	}

	SECTION("kFormCommonLogTimestamp")
	{
		bool bHasLocale = false;

		KUnixTime U = kParseTimestamp("12:34:56 16.08.2022");
		CHECK ( kFormCommonLogTimestamp(U) == "[16/Aug/2022:12:34:56 +0000]" );
		CHECK ( kFormCommonLogTimestamp(KUTCTime(U)) == "[16/Aug/2022:12:34:56 +0000]" );
		// without fractions of a second
		CHECK ( kFormCommonLogTimestamp(chrono::system_clock::time_point(U)) == "[16/Aug/2022:12:34:56 +0000]" );
		// in UTC, also for a local time
		auto tz = kFindTimezone("Europe/Berlin", false);

		if (tz != nullptr)
		{
			CHECK ( kFormCommonLogTimestamp(KLocalTime(U, tz)) == "[16/Aug/2022:12:34:56 +0000]" );
		}

		// a year with less than four digits
		CHECK ( kFormCommonLogTimestamp(KUTCTime(chrono::year(812)/1/2)) == "[02/Jan/0812:00:00:00 +0000]" );
		// a year with more than four digits
		CHECK ( kFormCommonLogTimestamp(KUTCTime(chrono::year(10000)/1/1)) == "[01/Jan/10000:00:00:00 +0000]" );
		CHECK ( kFormCommonLogTimestamp(KUnixTime()) == "" );
	}

	SECTION("kFormHTTPTimestamp and kFormSMTPTimestamp")
	{
		KUnixTime U = kParseTimestamp("12:34:56 16.08.2022");
		CHECK ( kFormHTTPTimestamp(U) == "Tue, 16 Aug 2022 12:34:56 GMT" );
		CHECK ( kFormSMTPTimestamp(U) == "Tue, 16 Aug 2022 12:34:56 -0000" );
		CHECK ( kFormHTTPTimestamp(KUTCTime(U)) == "Tue, 16 Aug 2022 12:34:56 GMT" );
		// without fractions of a second
		CHECK ( kFormHTTPTimestamp(chrono::system_clock::time_point(U) + chrono::microseconds(123456)) == "Tue, 16 Aug 2022 12:34:56 GMT" );
		// in UTC, also for a local time
		auto tz = kFindTimezone("Europe/Berlin", false);

		if (tz != nullptr)
		{
			CHECK ( kFormHTTPTimestamp(KLocalTime(U, tz)) == "Tue, 16 Aug 2022 12:34:56 GMT" );
			CHECK ( kFormSMTPTimestamp(KLocalTime(U, tz)) == "Tue, 16 Aug 2022 12:34:56 -0000" );
		}

		// a year with less than four digits
		CHECK ( kFormHTTPTimestamp(KUTCTime(chrono::year(812)/1/2)) == "Mon, 02 Jan 0812 00:00:00 GMT" );
		// a year with more than four digits
		CHECK ( kFormHTTPTimestamp(KUTCTime(chrono::year(10000)/1/1)) == "Sat, 01 Jan 10000 00:00:00 GMT" );
		CHECK ( kFormHTTPTimestamp(KUnixTime()) == "" );
	}

	SECTION("detail::KParsedTimestamp")
	{
		auto t1 = kParseTimestamp("12:34:56 16.08.2022");
		KUnixTime t2 = kParseTimestamp("13:34:56 16.08.2022");
		auto diff1 = t2 - t1;
		auto diff2 = t1 - t2;
		auto diff3 = t1 - t1;
		CHECK ( diff1 == chrono::hours(1)  );
		CHECK ( diff2 == chrono::hours(-1) );
		CHECK ( diff3 == KDuration::zero() );

		CHECK_FALSE ( ( t1 == t2 ) );
		CHECK       ( ( t1 != t2 ) );
		CHECK       ( ( t1 <  t2 ) );
		CHECK       ( ( t1 <= t2 ) );
		CHECK_FALSE ( ( t1 >  t2 ) );
		CHECK_FALSE ( ( t1 >= t2 ) );

		CHECK_FALSE ( ( t2 == t1 ) );
		CHECK       ( ( t2 != t1 ) );
		CHECK_FALSE ( ( t2 <  t1 ) );
		CHECK_FALSE ( ( t2 <= t1 ) );
		CHECK       ( ( t2 >  t1 ) );
		CHECK       ( ( t2 >= t1 ) );
	}

	SECTION("months")
	{
		auto Date1 = KUTCTime(chrono::year(2024)/1/31);
		Date1 += chrono::months(1);
		CHECK ( Date1.hours  ().count() == 0 );
		CHECK ( Date1.minutes().count() == 0 );
		CHECK ( Date1.seconds().count() == 0 );
		CHECK ( Date1.month() == chrono::February   );
		CHECK ( Date1.day()   == chrono::day(29)    );
		CHECK ( Date1.last_day() == chrono::day(29) );
		CHECK ( Date1.year()  == chrono::year(2024) );
		CHECK ( Date1.is_leap()== true              );
	}

	SECTION("timespec")
	{
#if DEKAF2_HAS_NANOSECONDS_SYS_CLOCK
		KUnixTime ut1 = KUnixTime(std::chrono::system_clock::time_point(std::chrono::nanoseconds(1755600821117444763)));
		struct timespec ts = ut1.to_timespec();
		CHECK ( ts.tv_sec  == 1755600821 );
		CHECK ( ts.tv_nsec ==  117444763 );
#else
		KUnixTime ut1 = KUnixTime(std::chrono::system_clock::time_point(std::chrono::microseconds(1755600821117444)));
		struct timespec ts = ut1.to_timespec();
		CHECK ( ts.tv_sec  == 1755600821 );
		CHECK ( ts.tv_nsec ==  117444000 );
#endif
		KUnixTime ut2(ts);
		CHECK ( ut1 == ut2 );
	}

	SECTION("timeval")
	{
		KUnixTime ut1 = KUnixTime(std::chrono::system_clock::time_point(std::chrono::microseconds(1755600821117444)));
		struct timeval tv = ut1.to_timeval();
		CHECK ( tv.tv_sec  == 1755600821 );
		CHECK ( tv.tv_usec ==     117444 );
		KUnixTime ut2(tv);
		CHECK ( ut1 == ut2 );
	}

	SECTION("samples")
	{
		bool bHasTimezone = false;
		bool bHasLocale = false;

		{ // setup flags
			auto tz = kFindTimezone("Asia/Tokyo", false);
			bHasTimezone = tz != nullptr;
			std::locale loc;
			try {
				std::locale("ja_JP");
				bHasLocale = true;
			} catch (const std::exception& ex) {
				kPrintLine ( "cannot get locale ja_JP" );
			}
		}

#if DEKAF2_HAS_FMT_FORMAT
		// the spec expansion that answers %Z/%z on platforms whose std::tm has
		// no timezone fields (MSVC) - tested on all platforms, used on those
		{
			using dekaf2::detail::kExpandZoneSpecs;
			auto JST = chrono::hours(9);

			CHECK ( kExpandZoneSpecs("%Z %c"      , "JST", JST) == "JST %c"        );
			CHECK ( kExpandZoneSpecs("%z"         , "JST", JST) == "+0900"         );
			CHECK ( kExpandZoneSpecs("%Ez"        , "JST", JST) == "+09:00"        );
			CHECK ( kExpandZoneSpecs("%Oz"        , "JST", JST) == "+09:00"        );
			CHECK ( kExpandZoneSpecs("%Z %Y-%m-%d", "JST", JST) == "JST %Y-%m-%d"  );
			CHECK ( kExpandZoneSpecs("%%Z"        , "JST", JST) == "%%Z"           ); // escaped stays escaped
			CHECK ( kExpandZoneSpecs("%EY %Z"     , "JST", JST) == "%EY JST"       ); // %E only expands before z
			CHECK ( kExpandZoneSpecs(">8%Z"       , "JST", JST) == ">8JST"         ); // fill/align pass through
			CHECK ( kExpandZoneSpecs("%"          , "JST", JST) == "%"             ); // trailing percent survives
			CHECK ( kExpandZoneSpecs("%z", "", -(chrono::hours(3) + chrono::minutes(30))) == "-0330" );
			CHECK ( kExpandZoneSpecs("%Ez", "", -(chrono::hours(3) + chrono::minutes(30))) == "-03:30" );
		}

		// the zone specs %Z/%z have to work on all platforms, also on those
		// whose std::tm has no timezone fields (MSVC) - KUTCTime and KUnixTime
		// answer with UTC, KLocalTime with its real zone
		{
			KUTCTime utc("2012-01-31 03:15:00");
			CHECK ( kFormat("{:%Z}",  utc) == "UTC"   );
			CHECK ( kFormat("{:%z}",  utc) == "+0000" );

			KUnixTime unix1(utc);
			CHECK ( kFormat("{:%Z}",  unix1) == "UTC"   );

			if (bHasTimezone)
			{
				KLocalTime TokyoTime("2012-01-31 12:15:00", kFindTimezone("Asia/Tokyo", true));

				// the abbreviation TEXT belongs to the platform's tzdb (POSIX
				// tzdata says "JST", MS/ICU says "GMT+9") - what the formatter
				// has to guarantee is that %Z emits exactly what the tzdb
				// reports. The offsets are numerically identical everywhere.
				auto sAbbrev = TokyoTime.get_zone_abbrev();

				CHECK ( sAbbrev.empty() == false );
				CHECK ( kFormat("{:%Z}",  TokyoTime) == sAbbrev  );
				CHECK ( kFormat("{:%z}",  TokyoTime) == "+0900"  );
				CHECK ( kFormat("{:%Ez}", TokyoTime) == "+09:00" );
				CHECK ( kFormat("{:%%Z}", TokyoTime) == "%Z"     ); // an escaped percent stays literal
				CHECK ( kFormat("{:%Z %Y-%m-%d}", TokyoTime) == kFormat("{} 2012-01-31", sAbbrev) );
			}
		}
#endif

		if (false && bHasTimezone && bHasLocale)
		{
			                                  // create the local time in Tokyo on Jan 1, 2012
			                                  // - as we do not note a timezone in the timestamp,
			                                  // the timestamp is interpreted as local to the
			                                  // timezone assigned to KLocalTime (Asia/Tokyo)
			KLocalTime TokyoTime("2012-01-31 12:15:00", kFindTimezone("Asia/Tokyo", true));
#if DEKAF2_HAS_FMT_FORMAT
			kPrintLine("Tokyo: {:%Z %c}", TokyoTime);              // -> "Tokyo: JST Tue Jan 31 12:15:00 2012"
			kPrintLine(std::locale("ja_JP"), "Tokyo: {:%Z %c}", TokyoTime); // -> "Tokyo: JST 火  1/31 12:15:00 2012"
			kPrintLine(std::locale("de_DE"), "Tokio: {:%Z %c}", TokyoTime); // -> "Tokio: JST Di 31 Jan 12:15:00 2012"
#else
			kPrintLine("Tokyo: {:%c}", TokyoTime);              // -> "Tokyo: Tue Jan 31 12:15:00 2012"
			kPrintLine(std::locale("ja_JP"), "Tokyo: {:%c}", TokyoTime); // -> "Tokyo: 火  1/31 12:15:00 2012"
			kPrintLine(std::locale("de_DE"), "Tokio: {:%c}", TokyoTime); // -> "Tokio: Di 31 Jan 12:15:00 2012"
#endif

			                                  // this does not work:
			//TokyoTime += chrono::hours(12); // "no viable overloaded +="
			                                  // computing time on a local time is always dangerous,
			                                  // as it may cross DST changes or leap second insertions
			                                  // hence we simply do not allow it

			                                  // to compute with a local time, make the time a UTC time
			auto utc = KUTCTime(TokyoTime);   // needs explicit conversion as conversion loses information (the timezone)
			kPrintLine("{:%Z %c}", utc);      // -> "UTC Tue Jan 31 03:15:00 2012"
			if (utc.month() != chrono::December) utc += chrono::months(1); // automatic end of month correction!
			                                  // adding months or years is dangerous, February 31 does not exist:
			kPrintLine("{:%Z %c}", utc);      // -> "UTC Wed Feb 29 03:15:00 2012"

			                                  // faster for multiple computations and short durations, use KUnixTime (a simple time_point):
			auto Unix = KUnixTime(TokyoTime); // needs explicit conversion as conversion loses information (the timezone) and possibly year range
			kPrintLine("{:%Z %c}", Unix);     // -> "UTC Tue Jan 31 03:15:00 2012"
			// unix += chrono::years(1);      // this would result in an astronomical year, so we forbid it
			// kPrintLine("{:%Z %c}", unix);  // -> "UTC Wed Jan 30 09:04:12 2013" (probably not what you expected..)
			                                  // therefore, only calculate with days, hours, minutes, seconds, subseconds in a KUnixTime.
			Unix += chrono::minutes(5);       // that works!
			kPrintLine("{:%Z %c}", Unix);     // -> "UTC Tue Jan 31 03:20:00 2012"
			Unix += chrono::days(1245);       // that works, too!
			kPrintLine("{:%Z %c}", Unix);     // -> "UTC Mon Jun 29 03:20:00 2015"
#if DEKAF2_HAS_FMT_FORMAT
			kPrintLine("{:%Z %c}", KLocalTime(Unix, TokyoTime.get_time_zone())); // -> "JST Mon Jun 29 12:20:00 2015"
#else
			kPrintLine("{:%c}", KLocalTime(Unix, TokyoTime.get_time_zone())); // -> "Mon Jun 29 12:20:00 2015"
#endif

			                                  // if you want to calculate with years and months, use a KUTCTime
			utc = KUTCTime(TokyoTime);        // needs explicit conversion as conversion loses information (the timezone)
			kPrintLine("{:%Z %c}", utc);      // -> "UTC Tue Jan 31 03:15:00 2012"
			utc += chrono::years(1);
			kPrintLine("{:%Z %c}", utc);      // -> "UTC Thu Jan 31 03:15:00 2013" (MUCH better than the forbidden calculation on KUnixTime above..)
			utc += chrono::months(1);         // automatic end of month correction!
			kPrintLine("{:%Z %c}", utc);      // -> "UTC Thu Feb 28 03:15:00 2013"

			                                  // transform into eastern time:
			auto BostonTime = KLocalTime(TokyoTime, kFindTimezone("America/New_York", true));

			if (BostonTime.is_leap() && !BostonTime.is_dst() && !BostonTime.is_last_day())
			{                                 // is leap year, no DST, not last day of the month..
#if DEKAF2_HAS_FMT_FORMAT
				kPrintLine("{:%Z %c} in Boston is: {:%Z %c}", TokyoTime, BostonTime); // -> "JST Tue Jan 31 12:15:00 2012 in Boston is: EST Mon Jan 30 22:15:00 2012"
#else
				kPrintLine("{:%c} in Boston is: {:%c}", TokyoTime, BostonTime); // -> "Tue Jan 31 12:15:00 2012 in Boston is: EST Mon Jan 30 22:15:00 2012"
#endif
			}

			                                  // if you do not need time of day, better use a simpler type without any timezone:
			KDate Date(chrono::year(2012)/01/30);
			Date.day(31);                     // it's now the 31/01/2012
			Date += chrono::months(1);        // that's now the 31/02/2012 but that is silently corrected to 29/02/2012
			if (Date.is_leap()) {}            // returns true
			                                  // how long ago was that? (a subtraction of KDate is returned in chrono::KDateDiff)
			/* chrono::KDateDiff */ auto diff = KDate(chrono::year(2023)/chrono::April/12) - Date;
			                                  // and the best is that all time functions that do not involve output formatting are constexpr,
			                                  // the compiler calculates the result at compile time if all inputs are available
			                                  // so until here all Date calculations were actually condensed to one result date
			kPrintLine("{}", kTranslateDuration(diff, true)); // -> 11 yrs, 6 wks, 3 days
			kPrintLine("that was {} years, {} months and {} days (a total of {} months or {} days or {} weeks) ago",
					   diff.years().count(), diff.months().count(), diff.days().count(), diff.to_months().count(), diff.to_days().count(), diff.to_weeks().count());
			                                  // -> "that was 11 years, 1 months and 14 days (a total of 133 months or 4060 days or 580 weeks) ago"
		}
	}

	SECTION("empty")
	{
		{
			struct tm time{};
			auto s = kFormTimestamp(time);
			CHECK ( s == "" );
		}
		{
			KUnixTime time{};
			auto s = kFormTimestamp(time);
			CHECK ( s == "" );
		}
		{
			KUTCTime time{};
			auto s = kFormTimestamp(time);
			CHECK ( s == "" );
		}
		{
			KLocalTime time{};
			auto s = kFormTimestamp(time);
			CHECK ( s == "" );
		}
		{
			chrono::system_clock::time_point time{};
			auto s = kFormTimestamp(time);
			CHECK ( s == "" );
		}
	}

	SECTION("kParseTimeOfDay")
	{
		auto Parse = [](KStringView sFormat, KStringView sTime) -> KString
		{
			KTimeOfDay Time(chrono::hours(1));

			if (!kParseTimeOfDay(sFormat, sTime, Time))
			{
				// a failed parse leaves the time as it is
				return (Time == KTimeOfDay(chrono::hours(1))) ? "fail" : "changed";
			}

			return Time.to_string();
		};

		CHECK ( Parse("hh:mm",       "21:00"      ) == "21:00:00" );
		CHECK ( Parse("hh:mm",       "00:00"      ) == "00:00:00" );
		CHECK ( Parse("hh:mm",       "23:59"      ) == "23:59:00" );
		CHECK ( Parse("hh:mm:ss",    "03:07:09"   ) == "03:07:09" );
		CHECK ( Parse("hhmm",        "0730"       ) == "07:30:00" );
		CHECK ( Parse("hh?mm",       "07.30"      ) == "07:30:00" );
		CHECK ( Parse("hh:mm aa",    "09:15 pm"   ) == "21:15:00" );
		CHECK ( Parse("hh:mm aa",    "09:15 AM"   ) == "09:15:00" );
		CHECK ( Parse("hh:mm aa",    "12:05 am"   ) == "00:05:00" );
		CHECK ( Parse("hh:mm aa",    "12:05 pm"   ) == "12:05:00" );

		KTimeOfDay Time;
		CHECK ( kParseTimeOfDay("hh:mm:ss.SSS", "03:07:09.250", Time) );
		CHECK ( Time.hours()      == chrono::hours(3)   );
		CHECK ( Time.minutes()    == chrono::minutes(7) );
		CHECK ( Time.seconds()    == chrono::seconds(9) );
		CHECK ( Time.subseconds() == chrono::milliseconds(250) );

		// the string does not match the format
		CHECK ( Parse("hh:mm",       "21:00:00"   ) == "fail" );
		CHECK ( Parse("hh:mm",       "21.00"      ) == "fail" );
		CHECK ( Parse("hh:mm",       "9:00"       ) == "fail" );
		CHECK ( Parse("hh:mm",       " 21:00"     ) == "fail" );
		CHECK ( Parse("hh:mm",       "21:00 "     ) == "fail" );
		CHECK ( Parse("hh:mm",       "ab:cd"      ) == "fail" );
		CHECK ( Parse("hh:mm",       ""           ) == "fail" );
		CHECK ( Parse("",            "21:00"      ) == "fail" );

		// no time of day
		CHECK ( Parse("hh:mm",       "24:00"      ) == "fail" );
		CHECK ( Parse("hh:mm",       "12:60"      ) == "fail" );
		CHECK ( Parse("hh:mm:ss",    "12:00:61"   ) == "fail" );
		// a time of day has no leap second
		CHECK ( Parse("hh:mm:ss",    "12:00:60"   ) == "fail" );
		CHECK ( Parse("hh:mm:ss",    "23:59:60"   ) == "fail" );

		// a format with digits for a date fails, and leaves the time as it was
		CHECK ( Parse("YYYY-MM-DD hh:mm",    "2026-12-08 21:07"   ) == "fail" );
		CHECK ( Parse("YYYY-MM-DD hh:mm",    "2000-01-01 21:07"   ) == "fail" );
		CHECK ( Parse("hh:mm DD.MM.YYYY",    "21:07 08.12.2026"   ) == "fail" );
		CHECK ( Parse("hh:mm:ss YYYY",       "21:07:09 2026"      ) == "fail" );
		CHECK ( Parse("YY hh:mm",            "26 21:07"           ) == "fail" );
		CHECK ( Parse("DD hh:mm",            "08 21:07"           ) == "fail" );
		CHECK ( Parse("DD hh:mm",            "31 21:07"           ) == "fail" );
		CHECK ( Parse("MM hh:mm",            "12 21:07"           ) == "fail" );
		CHECK ( Parse("hh:mm MM",            "21:07 02"           ) == "fail" );
		// also with one digit, for any digit
		for (char chDigit = '0'; chDigit <= '9'; ++chDigit)
		{
			INFO ( chDigit );
			CHECK ( Parse("D hh:mm",    kFormat("{} 21:07", chDigit)    ) == "fail" );
			CHECK ( Parse("DD hh:mm",   kFormat(" {} 21:07", chDigit)   ) == "fail" );
			CHECK ( Parse("M hh:mm",    kFormat("{} 21:07", chDigit)    ) == "fail" );
			CHECK ( Parse("Y hh:mm",    kFormat("{} 21:07", chDigit)    ) == "fail" );
			CHECK ( Parse("hh:mm:ss D", kFormat("21:07:09 {}", chDigit) ) == "fail" );
		}

		CHECK ( Parse("hh D mm M ss",        "21 8 07 2 09"       ) == "fail" );
	}
}
