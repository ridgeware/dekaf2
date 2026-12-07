/*
//
// DEKAF(tm): Lighter, Faster, Smarter(tm)
//
// Copyright (c) 2017, Ridgeware, Inc.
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

#include <dekaf2/core/strings/kregex.h>
#include <dekaf2/containers/associative/kcache.h>
#include <dekaf2/core/strings/kstringutils.h>
#include <dekaf2/core/strings/kutf.h>
#include <dekaf2/core/format/kformat.h>
#include <dekaf2/core/logging/klog.h>
#include <re2/re2.h>
#include <array>

DEKAF2_NAMESPACE_BEGIN

namespace {

// An expression in the syntax of ECMAScript is cached with this byte in front of it. The byte
// is not valid UTF-8, an expression in the syntax of RE2 that compiles does not start with it.
constexpr char s_chECMAScriptMarker = '\xff';

// The white space of ECMAScript (its WhiteSpace and LineTerminator) as ranges of a character
// class. The \s of RE2 is [\t\n\f\r ] only.
constexpr KStringView s_sECMASpaces    = "\\x{9}-\\x{d} \\x{a0}\\x{1680}\\x{2000}-\\x{200a}\\x{2028}\\x{2029}\\x{202f}\\x{205f}\\x{3000}\\x{feff}";
// all codepoints that are not white space in ECMAScript
constexpr KStringView s_sECMANonSpaces = "\\x{0}-\\x{8}\\x{e}-\\x{1f}\\x{21}-\\x{9f}\\x{a1}-\\x{167f}\\x{1681}-\\x{1fff}\\x{200b}-\\x{2027}\\x{202a}-\\x{202e}\\x{2030}-\\x{205e}\\x{2060}-\\x{2fff}\\x{3001}-\\x{fefe}\\x{ff00}-\\x{10ffff}";

struct GeneralCategory
{
	KStringView sLong;
	KStringView sShort;
};

// The long names and aliases ECMAScript has for the unicode general categories. RE2 knows
// the short names only.
constexpr std::array<GeneralCategory, 40> s_GeneralCategories
{{
	{ "Letter"               , "L"  },
	{ "Uppercase_Letter"     , "Lu" },
	{ "Lowercase_Letter"     , "Ll" },
	{ "Titlecase_Letter"     , "Lt" },
	{ "Modifier_Letter"      , "Lm" },
	{ "Other_Letter"         , "Lo" },
	{ "Mark"                 , "M"  },
	{ "Combining_Mark"       , "M"  },
	{ "Nonspacing_Mark"      , "Mn" },
	{ "Spacing_Mark"         , "Mc" },
	{ "Enclosing_Mark"       , "Me" },
	{ "Number"               , "N"  },
	{ "Decimal_Number"       , "Nd" },
	{ "digit"                , "Nd" },
	{ "Letter_Number"        , "Nl" },
	{ "Other_Number"         , "No" },
	{ "Punctuation"          , "P"  },
	{ "punct"                , "P"  },
	{ "Connector_Punctuation", "Pc" },
	{ "Dash_Punctuation"     , "Pd" },
	{ "Open_Punctuation"     , "Ps" },
	{ "Close_Punctuation"    , "Pe" },
	{ "Initial_Punctuation"  , "Pi" },
	{ "Final_Punctuation"    , "Pf" },
	{ "Other_Punctuation"    , "Po" },
	{ "Symbol"               , "S"  },
	{ "Math_Symbol"          , "Sm" },
	{ "Currency_Symbol"      , "Sc" },
	{ "Modifier_Symbol"      , "Sk" },
	{ "Other_Symbol"         , "So" },
	{ "Separator"            , "Z"  },
	{ "Space_Separator"      , "Zs" },
	{ "Line_Separator"       , "Zl" },
	{ "Paragraph_Separator"  , "Zp" },
	{ "Other"                , "C"  },
	{ "Control"              , "Cc" },
	{ "cntrl"                , "Cc" },
	{ "Format"               , "Cf" },
	{ "Surrogate"            , "Cs" },
	{ "Private_Use"          , "Co" },
}};

//-----------------------------------------------------------------------------
/// returns the name RE2 has for a unicode property of ECMAScript - or the property
/// unchanged, when it is already a name of RE2 or when RE2 does not have it
KStringView ECMAPropertyToRE2(KStringView sProperty)
//-----------------------------------------------------------------------------
{
	// RE2 has the scripts under the names ECMAScript uses for them
	if (sProperty.remove_prefix("Script=") || sProperty.remove_prefix("sc="))
	{
		return sProperty;
	}

	auto sCategory = sProperty;

	// "General_Category=Letter", "gc=Letter" and "Letter" are the same property
	if (!sCategory.remove_prefix("General_Category="))
	{
		sCategory.remove_prefix("gc=");
	}

	for (const auto& Category : s_GeneralCategories)
	{
		if (Category.sLong == sCategory)
		{
			return Category.sShort;
		}
	}

	if (sCategory.size() <= 2)
	{
		// a short name, as RE2 has them
		return sCategory;
	}

	return sProperty;

} // ECMAPropertyToRE2

//-----------------------------------------------------------------------------
/// reads hex digits into a codepoint
/// @return false if sHex is empty, too long, or has other characters than hex digits
bool HexToCodepoint(KStringView sHex, kutf::codepoint_t& iCodepoint)
//-----------------------------------------------------------------------------
{
	if (sHex.empty() || sHex.size() > 8)
	{
		return false;
	}

	iCodepoint = 0;

	for (auto ch : sHex)
	{
		auto iDigit = kFromHexChar(ch);

		if (iDigit > 15)
		{
			return false;
		}

		iCodepoint = iCodepoint * 16 + iDigit;
	}

	return true;

} // HexToCodepoint

//-----------------------------------------------------------------------------
/// translates the escape sequence of ECMAScript that starts with the backslash at iPos,
/// and appends it to sRE2
/// @return the position after the escape sequence
KStringView::size_type ECMAEscapeToRE2(KStringView sExpression, KStringView::size_type iPos, bool bInClass, KString& sRE2)
//-----------------------------------------------------------------------------
{
	auto sEscape = sExpression.substr(iPos);

	if (sEscape.size() < 2)
	{
		// a single backslash at the end, RE2 refuses it
		sRE2 += sEscape;
		return sExpression.size();
	}

	switch (sEscape[1])
	{
		case 's':
			if (bInClass)
			{
				sRE2 += s_sECMASpaces;
			}
			else
			{
				sRE2 += '[';
				sRE2 += s_sECMASpaces;
				sRE2 += ']';
			}
			return iPos + 2;

		case 'S':
			if (bInClass)
			{
				sRE2 += s_sECMANonSpaces;
			}
			else
			{
				sRE2 += "[^";
				sRE2 += s_sECMASpaces;
				sRE2 += ']';
			}
			return iPos + 2;

		case 'b':
			if (bInClass)
			{
				// inside of a class this is the backspace, which RE2 does not have
				sRE2 += "\\x{8}";
				return iPos + 2;
			}
			break;

		case 'c':
			// a control character, \cJ is the line feed
			if (sEscape.size() > 2 && KASCII::kIsAlpha(sEscape[2]))
			{
				sRE2 += kFormat("\\x{{{:x}}}", sEscape[2] & 0x1f);
				return iPos + 3;
			}
			break;

		case 'u':
		{
			kutf::codepoint_t iCodepoint { 0 };

			if (sEscape.size() > 2 && sEscape[2] == '{')
			{
				// hex digits in braces
				auto iEnd = sEscape.find('}', 3);

				if (iEnd != KStringView::npos && HexToCodepoint(sEscape.substr(3, iEnd - 3), iCodepoint))
				{
					sRE2 += kFormat("\\x{{{:x}}}", static_cast<uint32_t>(iCodepoint));
					return iPos + iEnd + 1;
				}
			}
			else if (sEscape.size() >= 6 && HexToCodepoint(sEscape.substr(2, 4), iCodepoint))
			{
				// four hex digits
				KStringView::size_type iSize = 6;
				kutf::codepoint_t      iTrail { 0 };

				if (kutf::IsLeadSurrogate(iCodepoint)
					&& sEscape.size() >= 12
					&& sEscape.substr(6, 2) == "\\u"
					&& HexToCodepoint(sEscape.substr(8, 4), iTrail)
					&& kutf::IsTrailSurrogate(iTrail))
				{
					// two escapes that are the surrogate pair of one codepoint
					iCodepoint = kutf::SurrogatePair(static_cast<kutf::utf16_t>(iCodepoint), static_cast<kutf::utf16_t>(iTrail)).ToCodepoint();
					iSize      = 12;
				}

				sRE2 += kFormat("\\x{{{:x}}}", static_cast<uint32_t>(iCodepoint));
				return iPos + iSize;
			}
			break;
		}

		case 'p':
		case 'P':
			if (sEscape.size() > 2 && sEscape[2] == '{')
			{
				auto iEnd = sEscape.find('}', 3);

				if (iEnd != KStringView::npos)
				{
					sRE2 += sEscape.substr(0, 3);
					sRE2 += ECMAPropertyToRE2(sEscape.substr(3, iEnd - 3));
					sRE2 += '}';
					return iPos + iEnd + 1;
				}
			}
			break;

		default:
			break;
	}

	// all other escapes either mean the same in RE2, or RE2 refuses them
	sRE2 += sEscape.substr(0, 2);
	return iPos + 2;

} // ECMAEscapeToRE2

//-----------------------------------------------------------------------------
/// translates a regular expression from the syntax of ECMAScript into the syntax of RE2.
/// What RE2 cannot express stays as it is, and RE2 then refuses to compile it.
KString ECMAScriptToRE2(KStringView sExpression)
//-----------------------------------------------------------------------------
{
	KString sRE2;
	sRE2.reserve(sExpression.size() + 16);

	bool bInClass { false };

	for (KStringView::size_type iPos = 0; iPos < sExpression.size();)
	{
		auto ch = sExpression[iPos];

		if (ch == '\\')
		{
			iPos = ECMAEscapeToRE2(sExpression, iPos, bInClass, sRE2);
			continue;
		}

		if (bInClass)
		{
			if (ch == ']')
			{
				bInClass = false;
			}
			else if (ch == '[')
			{
				// RE2 would start a POSIX class like [:alpha:] here
				sRE2 += '\\';
			}

			sRE2 += ch;
			++iPos;
			continue;
		}

		auto sRest = sExpression.substr(iPos);

		switch (ch)
		{
			case '[':
				if (sRest.starts_with("[]"))
				{
					// the empty class matches nothing - in RE2 the ] would be its first member
					sRE2 += "[^\\x{0}-\\x{10ffff}]";
					iPos += 2;
				}
				else if (sRest.starts_with("[^]"))
				{
					// and the negated empty class matches any character
					sRE2 += "[\\x{0}-\\x{10ffff}]";
					iPos += 3;
				}
				else
				{
					sRE2 += ch;
					++iPos;
					bInClass = true;
				}
				break;

			case '.':
				// the dot of ECMAScript stops at all four line terminators, the dot of RE2 at \n only
				sRE2 += "[^\\n\\r\\x{2028}\\x{2029}]";
				++iPos;
				break;

			case '(':
				if (sRest.starts_with("(?<") && sRest.size() > 3 && sRest[3] != '=' && sRest[3] != '!')
				{
					// a named group, which RE2 writes as (?P<name>
					sRE2 += "(?P<";
					iPos += 3;
				}
				else
				{
					sRE2 += ch;
					++iPos;
				}
				break;

			default:
				sRE2 += ch;
				++iPos;
				break;
		}
	}

	return sRE2;

} // ECMAScriptToRE2

} // end of anonymous namespace

namespace detail {
namespace kregex {

struct Loader
{
	// teach RE2 how to load from a KString(View)
	KSharedRef<re2::RE2, true> operator()(KStringView s)
	{
		if (s.starts_with(s_chECMAScriptMarker))
		{
			// an expression in the syntax of ECMAScript is translated before it is compiled
			s.remove_prefix(1);
			auto sRE2 = ECMAScriptToRE2(s);
			return re2::StringPiece(sRE2.data(), sRE2.size());
		}

		return re2::StringPiece(s.data(), s.size());
	}
};

using cache_t = KSharedCache<KString, re2::RE2, Loader>;
using regex_t = cache_t::value_type;

//-----------------------------------------------------------------------------
inline cache_t& getInstance()
//-----------------------------------------------------------------------------
{
	static cache_t s_Cache;
	return s_Cache;
}

//-----------------------------------------------------------------------------
/// gets the compiled regex for an expression from the cache - the key of an expression in the
/// syntax of ECMAScript is the marked expression as written, it is translated only when loaded
inline regex_t Get(KStringView sExpression, KRegex::Syntax Syntax)
//-----------------------------------------------------------------------------
{
	switch (Syntax)
	{
		case KRegex::Syntax::RE2:
			break;

		case KRegex::Syntax::ECMAScript:
		{
			KString sKey;
			sKey.reserve(sExpression.size() + 1);
			sKey += s_chECMAScriptMarker;
			sKey += sExpression;

			return getInstance().Get(sKey);
		}
	}

	return getInstance().Get(sExpression);
}

} // end of namespace kregex
} // end of namespace detail

static_assert(std::is_same<detail::kregex::regex_t, KSharedRef<re2::RE2, true>>::value,
              "the type of KRegex::m_Regex has to match the value type of the regex cache");

//-----------------------------------------------------------------------------
void KRegex::LogExpError() const
//-----------------------------------------------------------------------------
{
	kDebug(2,
		   "{} regex '{}', here: '{}'",
		   Error(),
	       Pattern(),
	       ErrorArg());
}

//-----------------------------------------------------------------------------
const std::string& KRegex::Pattern() const
//-----------------------------------------------------------------------------
{
	return m_Regex->pattern();
}

//-----------------------------------------------------------------------------
size_t KRegex::Cost() const
//-----------------------------------------------------------------------------
{
	return static_cast<size_t>(m_Regex->ProgramSize());
}

//-----------------------------------------------------------------------------
/// returns false if the regular expression could not be compiled
bool KRegex::Good() const
//-----------------------------------------------------------------------------
{
	return m_Regex->ok();
}

//-----------------------------------------------------------------------------
/// returns error string if !Good()
const std::string& KRegex::Error() const
//-----------------------------------------------------------------------------
{
	return m_Regex->error();
}

//-----------------------------------------------------------------------------
/// returns erroneous argument if !Good()
const std::string& KRegex::ErrorArg() const
//-----------------------------------------------------------------------------
{
	return m_Regex->error_arg();
}

//-----------------------------------------------------------------------------
/// converting constructor, takes string literals and strings
KRegex::KRegex(KStringView expression, Syntax syntax)
//-----------------------------------------------------------------------------
: m_Regex(detail::kregex::Get(expression, syntax))
, m_bIsEmpty(expression.empty())
{
	if (!Good())
	{
		LogExpError();
	}
}

// the special members are defined here, where re2::RE2 is a complete type
KRegex::KRegex(KRegex&&) noexcept = default;
KRegex& KRegex::operator=(KRegex&&) noexcept = default;
KRegex::~KRegex() = default;

using reGroup  = re2::StringPiece;
using reGroups = std::vector<reGroup>;

//-----------------------------------------------------------------------------
inline void re2groups(reGroups& inGroups, KRegex::Groups& outGroups)
//-----------------------------------------------------------------------------
{
	outGroups.clear();
	outGroups.reserve(inGroups.size());

	for (auto it : inGroups)
	{
		outGroups.push_back(KStringView(it.data(), it.size()));
	}
}

//-----------------------------------------------------------------------------
KRegex::Groups KRegex::MatchGroups(KStringView sStr, size_type pos) const
//-----------------------------------------------------------------------------
{
	Groups vGroups;

	if DEKAF2_LIKELY((Good()))
	{
		if (DEKAF2_UNLIKELY(m_bIsEmpty))
		{
			vGroups.push_back(KStringView(sStr.data(), 0));
		}
		else
		{
			reGroups resGroups;
			resGroups.resize(static_cast<size_t>(m_Regex->NumberOfCapturingGroups()+1));
			if (m_Regex->Match(re2::StringPiece(sStr.data(), sStr.size()), pos, sStr.size(), re2::RE2::UNANCHORED, &resGroups[0], static_cast<int>(resGroups.size())))
			{
				re2groups(resGroups, vGroups);
			}
		}
	}
	else
	{
		LogExpError();
	}

	return vGroups;
}

//-----------------------------------------------------------------------------
KStringView KRegex::Match(KStringView sStr, size_type pos) const
//-----------------------------------------------------------------------------
{
	KStringView sGroup;

	if (DEKAF2_LIKELY(Good()))
	{
		if (DEKAF2_UNLIKELY(m_bIsEmpty))
		{
			sGroup = KStringView(sStr.data(), 0);
		}
		else
		{
			reGroup resGroup;
			if (m_Regex->Match(re2::StringPiece(sStr.data(), sStr.size()), pos, sStr.size(), re2::RE2::UNANCHORED, &resGroup, 1))
			{
				sGroup.assign(resGroup.data(), resGroup.size());
			}
		}
	}
	else
	{
		LogExpError();
	}

	return sGroup;
}

//-----------------------------------------------------------------------------
bool KRegex::Matches(KStringView sStr, size_type pos) const
//-----------------------------------------------------------------------------
{
	if (DEKAF2_LIKELY(Good()))
	{
		if (m_bIsEmpty || m_Regex->Match(re2::StringPiece(sStr.data(), sStr.size()), pos, sStr.size(), re2::RE2::UNANCHORED, nullptr, 0))
		{
			return true;
		}
	}
	else
	{
		LogExpError();
	}

	return false;
}

//-----------------------------------------------------------------------------
size_t KRegex::Replace(std::string& sStr, KStringView sReplaceWith, bool bReplaceAll) const
//-----------------------------------------------------------------------------
{
	size_t iCount{0};

	if (Good())
	{
		if (bReplaceAll)
		{
			iCount = static_cast<size_t>(re2::RE2::GlobalReplace(&sStr, m_Regex.get(), re2::StringPiece(sReplaceWith.data(), sReplaceWith.size())));
		}
		else
		{
			if (re2::RE2::Replace(&sStr, m_Regex.get(), re2::StringPiece(sReplaceWith.data(), sReplaceWith.size())))
			{
				iCount = 1;
			}
		}
	}
	else
	{
		LogExpError();
	}

	return iCount;
}

// ---------------------
// the static calls to the member functions:

//-----------------------------------------------------------------------------
KRegex::Groups KRegex::MatchGroups(KStringView sStr, KStringView sRegex, size_type pos)
//-----------------------------------------------------------------------------
{
	KRegex regex(sRegex);
	return regex.MatchGroups(sStr, pos);
}

//-----------------------------------------------------------------------------
KStringView KRegex::Match(KStringView sStr, KStringView sRegex, size_type pos)
//-----------------------------------------------------------------------------
{
	KRegex regex(sRegex);
	return regex.Match(sStr, pos);
}

//-----------------------------------------------------------------------------
bool KRegex::Matches(KStringView sStr, KStringView sRegex, size_type pos)
//-----------------------------------------------------------------------------
{
	KRegex regex(sRegex);
	return regex.Matches(sStr, pos);
}

//-----------------------------------------------------------------------------
size_t KRegex::Replace(std::string& sStr, KStringView sRegex, KStringView sReplaceWith, bool bReplaceAll)
//-----------------------------------------------------------------------------
{
	KRegex regex(sRegex);
	return regex.Replace(sStr, sReplaceWith, bReplaceAll);
}

//-----------------------------------------------------------------------------
KString KRegex::EscapeText(KStringView sInput)
//-----------------------------------------------------------------------------
{
	KString sEscaped;
	sEscaped.reserve(sInput.size() + 5);

	for (auto ch : sInput)
	{
		switch (ch)
		{
			case '.':
			case '^':
			case '$':
			case '*':
			case '+':
			case '?':
			case '(':
			case ')':
			case '[':
			case '{':
			case '\\':
			case '|':
				sEscaped += '\\';
				DEKAF2_FALLTHROUGH;
			default:
				sEscaped += ch;
				break;
		}
	}

	return sEscaped;

} // EscapeText

//-----------------------------------------------------------------------------
KString kWildCard2Regex(KStringView sInput)
//-----------------------------------------------------------------------------
{
	KString sRegex;
	sRegex.reserve(sInput.size() + 5);
	sRegex += '^';

	for (auto ch : sInput)
	{
		switch (ch)
		{
			case '.':
			case '<':
			case '>':
			case '$':
			case '^':
			case '(':
			case ')':
			case '{':
			case '}':
			case '|':
			case '+':
			case '[':
			case ']':
			case '\\':
				sRegex += '\\';
				sRegex += ch;
				break;

			case '*':
				sRegex += ".*";
				break;

			case '?':
				sRegex += '.';
				break;

			default:
				sRegex += ch;
				break;
		}
	}

	sRegex += '$';

	return sRegex;

} // kWildCard2Regex

//-----------------------------------------------------------------------------
void KRegex::SetMaxCacheSize(size_t iCacheSize)
//-----------------------------------------------------------------------------
{
	detail::kregex::getInstance().SetMaxSize(iCacheSize);
}

//-----------------------------------------------------------------------------
void KRegex::ClearCache()
//-----------------------------------------------------------------------------
{
	detail::kregex::getInstance().clear();
}

//-----------------------------------------------------------------------------
size_t KRegex::GetMaxCacheSize()
//-----------------------------------------------------------------------------
{
	return detail::kregex::getInstance().GetMaxSize();
}

//-----------------------------------------------------------------------------
size_t KRegex::GetCacheSize()
//-----------------------------------------------------------------------------
{
	return detail::kregex::getInstance().size();
}

static_assert(std::is_nothrow_move_constructible<KRegex>::value,
			  "KRegex is intended to be nothrow move constructible, but is not!");

DEKAF2_NAMESPACE_END

