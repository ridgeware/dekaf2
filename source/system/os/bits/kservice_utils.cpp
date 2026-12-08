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

#include <dekaf2/system/os/bits/kservice_utils.h>

#if defined(DEKAF2_IS_LINUX) || defined(DEKAF2_IS_MACOS)
	#include <dekaf2/core/format/kformat.h>
	#include <dekaf2/core/strings/kstringutils.h>
	#include <dekaf2/system/filesystem/kfilesystem.h>
	#include <dekaf2/system/os/ksystem.h>
#endif
#ifdef DEKAF2_IS_LINUX
	#include <dekaf2/time/clock/ktime.h>
#endif

DEKAF2_NAMESPACE_BEGIN

namespace detail {
namespace kservice {

#if defined(DEKAF2_IS_LINUX) || defined(DEKAF2_IS_MACOS)

//-----------------------------------------------------------------------------
KString QuoteForShell(KStringView sValue)
//-----------------------------------------------------------------------------
{
	return kFormat("\"{}\"", kEscapeForQuotedCommands(sValue));

} // QuoteForShell

#endif // DEKAF2_IS_LINUX || DEKAF2_IS_MACOS

#ifdef DEKAF2_IS_LINUX

//-----------------------------------------------------------------------------
KString UnitFilePath(KStringView sServiceName, bool bUserScope)
//-----------------------------------------------------------------------------
{
	if (bUserScope)
	{
		KString sBase = kGetEnv("XDG_CONFIG_HOME");

		if (sBase.empty())
		{
			sBase = kGetHome();

			if (sBase.empty())
			{
				return {};
			}
			sBase += "/.config";
		}

		return kFormat("{}/systemd/user/{}.service", sBase, sServiceName);
	}

	return kFormat("/etc/systemd/system/{}.service", sServiceName);

} // UnitFilePath

//-----------------------------------------------------------------------------
bool DetectInstalledScope(KStringView sServiceName, bool* pUserScope)
//-----------------------------------------------------------------------------
{
	if (kFileExists(UnitFilePath(sServiceName, false)))
	{
		if (pUserScope) *pUserScope = false;
		return true;
	}

	KString sUserPath = UnitFilePath(sServiceName, true);

	if (!sUserPath.empty() && kFileExists(sUserPath))
	{
		if (pUserScope) *pUserScope = true;
		return true;
	}

	return false;

} // DetectInstalledScope

//-----------------------------------------------------------------------------
int Systemctl(bool bUserScope, KStringView sArgs)
//-----------------------------------------------------------------------------
{
	KString sCmd = "systemctl";

	if (bUserScope)
	{
		sCmd += " --user";
	}

	sCmd += ' ';
	sCmd += sArgs;

	return kSystem(sCmd);

} // Systemctl

//-----------------------------------------------------------------------------
int SystemctlCapture(bool bUserScope, KStringView sArgs, KString& sOutputOut)
//-----------------------------------------------------------------------------
{
	KString sCmd = "systemctl";

	if (bUserScope)
	{
		sCmd += " --user";
	}

	sCmd += ' ';
	sCmd += sArgs;

	sOutputOut.clear();
	int iExit = kSystem(sCmd, sOutputOut);
	sOutputOut.TrimRight();
	return iExit;

} // SystemctlCapture

//-----------------------------------------------------------------------------
std::vector<KString> ToOnCalendar(const KSchedule& Schedule)
//-----------------------------------------------------------------------------
{
	std::vector<KString> OnCalendar;
	OnCalendar.reserve(Schedule.Entries().size());

	for (const auto& entry : Schedule.Entries())
	{
		auto iMinute = entry.Time.minutes().count();
		auto iHour   = entry.Time.hours().count();

		switch (entry.kind)
		{
			case KSchedule::Kind::Daily:
				OnCalendar.push_back(kFormat("*-*-* {:02}:{:02}:00", iHour, iMinute));
				break;

			case KSchedule::Kind::Weekly:
			{
				KString sWeekdays;

				for (auto Weekday : entry.Weekdays)
				{
					if (!sWeekdays.empty())
					{
						sWeekdays += ',';
					}

					// systemd takes the abbreviated English names
					sWeekdays += kGetDayName(Weekday, true);
				}

				OnCalendar.push_back(kFormat("{} *-*-* {:02}:{:02}:00", sWeekdays, iHour, iMinute));
				break;
			}

			case KSchedule::Kind::Monthly:
			{
				KString sDays;

				for (auto iDay : entry.Days)
				{
					if (!sDays.empty())
					{
						sDays += ',';
					}

					sDays += kFormat("{:02}", iDay);
				}

				OnCalendar.push_back(kFormat("*-*-{} {:02}:{:02}:00", sDays, iHour, iMinute));
				break;
			}

			case KSchedule::Kind::EveryHours:
				if (entry.iHours == 1)
				{
					OnCalendar.push_back(kFormat("*-*-* *:{:02}:00", iMinute));
				}
				else
				{
					OnCalendar.push_back(kFormat("*-*-* 00/{}:{:02}:00", entry.iHours, iMinute));
				}
				break;
		}
	}

	return OnCalendar;

} // ToOnCalendar

#endif // DEKAF2_IS_LINUX

#ifdef DEKAF2_IS_MACOS

//-----------------------------------------------------------------------------
KString MakeLabel(KStringView sServiceName)
//-----------------------------------------------------------------------------
{
	if (sServiceName.find('.') != KStringView::npos)
	{
		return KString(sServiceName);
	}
	return kFormat("org.dekaf2.{}", sServiceName);

} // MakeLabel

//-----------------------------------------------------------------------------
KString PlistPath(KStringView sLabel, bool bUserScope)
//-----------------------------------------------------------------------------
{
	if (bUserScope)
	{
		KString sHome = kGetHome();

		if (sHome.empty())
		{
			return {};
		}
		return kFormat("{}/Library/LaunchAgents/{}.plist", sHome, sLabel);
	}

	return kFormat("/Library/LaunchDaemons/{}.plist", sLabel);

} // PlistPath

//-----------------------------------------------------------------------------
std::pair<KString, KString> LogPaths(KStringView sLabel, bool bUserScope)
//-----------------------------------------------------------------------------
{
	if (bUserScope)
	{
		KString sHome = kGetHome();

		if (sHome.empty())
		{
			return {};
		}
		return { kFormat("{}/Library/Logs/{}.out", sHome, sLabel),
		         kFormat("{}/Library/Logs/{}.err", sHome, sLabel) };
	}

	return { kFormat("/var/log/{}.out", sLabel),
	         kFormat("/var/log/{}.err", sLabel) };

} // LogPaths

//-----------------------------------------------------------------------------
bool DetectInstalledScope(KStringView sLabel, bool* pUserScope)
//-----------------------------------------------------------------------------
{
	if (kFileExists(PlistPath(sLabel, false)))
	{
		if (pUserScope) *pUserScope = false;
		return true;
	}

	KString sUserPath = PlistPath(sLabel, true);

	if (!sUserPath.empty() && kFileExists(sUserPath))
	{
		if (pUserScope) *pUserScope = true;
		return true;
	}

	return false;

} // DetectInstalledScope

//-----------------------------------------------------------------------------
int Launchctl(KStringView sArgs)
//-----------------------------------------------------------------------------
{
	return kSystem(kFormat("launchctl {}", sArgs));

} // Launchctl

//-----------------------------------------------------------------------------
int LaunchctlCapture(KStringView sArgs, KString& sOutputOut)
//-----------------------------------------------------------------------------
{
	sOutputOut.clear();
	int iExit = kSystem(kFormat("launchctl {}", sArgs), sOutputOut);
	sOutputOut.TrimRight();
	return iExit;

} // LaunchctlCapture

//-----------------------------------------------------------------------------
std::vector<CalendarInterval> ToCalendarIntervals(const KSchedule& Schedule)
//-----------------------------------------------------------------------------
{
	std::vector<CalendarInterval> Intervals;

	for (const auto& entry : Schedule.Entries())
	{
		CalendarInterval Interval;
		Interval.iMinute = static_cast<int8_t>(entry.Time.minutes().count());
		Interval.iHour   = static_cast<int8_t>(entry.Time.hours().count());

		switch (entry.kind)
		{
			case KSchedule::Kind::Daily:
				Intervals.push_back(Interval);
				break;

			case KSchedule::Kind::Weekly:
				for (auto Weekday : entry.Weekdays)
				{
					Interval.iWeekday = static_cast<int8_t>(Weekday.c_encoding());
					Intervals.push_back(Interval);
				}
				break;

			case KSchedule::Kind::Monthly:
				for (auto iDay : entry.Days)
				{
					Interval.iDay = static_cast<int8_t>(iDay);
					Intervals.push_back(Interval);
				}
				break;

			case KSchedule::Kind::EveryHours:
				if (entry.iHours == 1)
				{
					Interval.iHour = CalendarInterval::Any;
					Intervals.push_back(Interval);
				}
				else
				{
					for (uint8_t iHour = 0; iHour < 24; iHour += entry.iHours)
					{
						Interval.iHour = static_cast<int8_t>(iHour);
						Intervals.push_back(Interval);
					}
				}
				break;
		}
	}

	return Intervals;

} // ToCalendarIntervals

#endif // DEKAF2_IS_MACOS

} // end of namespace kservice
} // end of namespace detail

DEKAF2_NAMESPACE_END
