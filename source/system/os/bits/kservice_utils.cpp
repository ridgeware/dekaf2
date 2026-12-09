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
#ifdef DEKAF2_IS_MACOS
	#include <dekaf2/data/xml/kxml.h>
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
KString UnitDirectory(bool bUserScope)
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

		return kFormat("{}/systemd/user", sBase);
	}

	return "/etc/systemd/system";

} // UnitDirectory

//-----------------------------------------------------------------------------
KString UnitFilePath(KStringView sServiceName, bool bUserScope, KStringView sSuffix)
//-----------------------------------------------------------------------------
{
	auto sDirectory = UnitDirectory(bUserScope);

	if (sDirectory.empty())
	{
		return {};
	}

	return kFormat("{}/{}{}", sDirectory, sServiceName, sSuffix);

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
Linger EnableLinger()
//-----------------------------------------------------------------------------
{
	KString sLinger;

	// query first, so that nothing is changed when it is on already
	if (kSystem(kFormat("loginctl show-user {} --property=Linger", kGetUid()), sLinger) == 0
	    && sLinger.contains("Linger=yes"))
	{
		return Linger::WasEnabled;
	}

	if (kSystem("loginctl enable-linger") == 0)
	{
		return Linger::Enabled;
	}

	return Linger::Failed;

} // EnableLinger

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

namespace {

// what MakeLabel() puts in front of a name without a dot
constexpr KStringView sLabelPrefix = "org.dekaf2.";

} // end of anonymous namespace

//-----------------------------------------------------------------------------
KString MakeLabel(KStringView sServiceName)
//-----------------------------------------------------------------------------
{
	if (sServiceName.find('.') != KStringView::npos)
	{
		return KString(sServiceName);
	}
	return kFormat("{}{}", sLabelPrefix, sServiceName);

} // MakeLabel

//-----------------------------------------------------------------------------
KString LabelToName(KStringView sLabel)
//-----------------------------------------------------------------------------
{
	auto sName = sLabel;

	// MakeLabel() puts the prefix only in front of a name without a dot
	if (sName.remove_prefix(sLabelPrefix) && !sName.empty() && sName.find('.') == KStringView::npos)
	{
		return KString(sName);
	}

	return KString(sLabel);

} // LabelToName

//-----------------------------------------------------------------------------
KString PlistDirectory(bool bUserScope)
//-----------------------------------------------------------------------------
{
	if (bUserScope)
	{
		KString sHome = kGetHome();

		if (sHome.empty())
		{
			return {};
		}
		return kFormat("{}/Library/LaunchAgents", sHome);
	}

	return "/Library/LaunchDaemons";

} // PlistDirectory

//-----------------------------------------------------------------------------
KString PlistPath(KStringView sLabel, bool bUserScope)
//-----------------------------------------------------------------------------
{
	auto sDirectory = PlistDirectory(bUserScope);

	if (sDirectory.empty())
	{
		return {};
	}

	return kFormat("{}/{}.plist", sDirectory, sLabel);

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

namespace {

//-----------------------------------------------------------------------------
// Adds the plist element for a JSON value to a node. In a dict the key goes in
// front of it.
void AddPlistValue(KXMLNode& Parent, KStringView sKey, const KJSON& jValue)
//-----------------------------------------------------------------------------
{
	auto AddElement = [&Parent, sKey](KStringView sType, KStringView sValue = KStringView{}) -> KXMLNode
	{
		if (Parent.GetName() == "dict")
		{
			Parent.AddNode("key", sKey);
		}

		return Parent.AddNode(sType, sValue);
	};

	switch (jValue.type())
	{
		case KJSON::value_t::object:
		{
			auto Dict = AddElement("dict");

			for (const auto& it : jValue.items())
			{
				AddPlistValue(Dict, it.key(), it.value());
			}
			break;
		}

		case KJSON::value_t::array:
		{
			auto Array = AddElement("array");

			for (const auto& jElement : jValue)
			{
				AddPlistValue(Array, KStringView{}, jElement);
			}
			break;
		}

		case KJSON::value_t::string:
			AddElement("string", jValue.String());
			break;

		case KJSON::value_t::boolean:
			// an empty element with the value as its name
			AddElement(jValue.Bool() ? "true" : "false");
			break;

		case KJSON::value_t::number_integer:
			AddElement("integer", kFormat("{}", jValue.Int64()));
			break;

		case KJSON::value_t::number_unsigned:
			AddElement("integer", kFormat("{}", jValue.UInt64()));
			break;

		case KJSON::value_t::number_float:
			AddElement("real", kFormat("{}", jValue.Float()));
			break;

		case KJSON::value_t::null:
		case KJSON::value_t::binary:
		case KJSON::value_t::discarded:
			// a property list has no element for these
			break;
	}

} // AddPlistValue

//-----------------------------------------------------------------------------
// the JSON value for a plist element
KJSON PlistValue(const KXMLNode& Element)
//-----------------------------------------------------------------------------
{
	auto sType = Element.GetName();

	if (sType == "dict")
	{
		KJSON jDict = KJSON::object();

		// a key, its value, the next key
		for (auto Key = Element.Child(); Key; )
		{
			auto Value = Key.Next();

			if (Key.GetName() != "key" || !Value)
			{
				break;
			}

			jDict[Key.GetValue()] = PlistValue(Value);
			Key = Value.Next();
		}

		return jDict;
	}

	if (sType == "array")
	{
		KJSON jArray = KJSON::array();

		for (auto Child = Element.Child(); Child; Child = Child.Next())
		{
			jArray.push_back(PlistValue(Child));
		}

		return jArray;
	}

	if (sType == "string" || sType == "date" || sType == "data")
	{
		return KJSON(Element.GetValue());
	}

	if (sType == "integer")
	{
		return KJSON(Element.GetValue().Int64());
	}

	if (sType == "real")
	{
		return KJSON(Element.GetValue().Double());
	}

	if (sType == "true")
	{
		return KJSON(true);
	}

	if (sType == "false")
	{
		return KJSON(false);
	}

	return KJSON();

} // PlistValue

} // end of anonymous namespace

//-----------------------------------------------------------------------------
KString ToPlist(const KJSON& jPlist, KStringView sComment)
//-----------------------------------------------------------------------------
{
	KXML Xml;

	auto Plist = KXMLNode(Xml).AddNode("plist");
	Plist.AddAttribute("version", "1.0");

	AddPlistValue(Plist, KStringView{}, jPlist);

	// prepend the fixed plist boilerplate (XML declaration + DOCTYPE)
	Xml.AddXMLDeclaration("1.0", "UTF-8", "");
	Xml.AddDocumentType("plist",
	                    "-//Apple//DTD PLIST 1.0//EN",
	                    "http://www.apple.com/DTDs/PropertyList-1.0.dtd");

	KString sOut = Xml.Serialize();

	// inject the free-form header comment right before the root <plist> tag;
	// this is a string operation because KXML has no public comment-node API
	constexpr KStringView sRootTag = "<plist ";
	auto iPos = sOut.find(sRootTag);
	if (iPos != KString::npos)
	{
		sOut.insert(iPos, kFormat("<!-- {} -->\n", sComment));
	}

	return sOut;

} // ToPlist

//-----------------------------------------------------------------------------
KJSON FromPlist(KStringView sPlist)
//-----------------------------------------------------------------------------
{
	KXML Xml;

	if (!Xml.Parse(sPlist))
	{
		return KJSON();
	}

	// the one element inside of <plist>
	auto Root = Xml.Child("plist").Child();

	return Root ? PlistValue(Root) : KJSON();

} // FromPlist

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
