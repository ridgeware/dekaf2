/*
//
// DEKAF(tm): Lighter, Faster, Smarter (tm)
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
*/

#include <dekaf2/core/strings/kstringview.h>   // keep kstringview.h on top of kstringutils.h
#include <dekaf2/core/strings/kstringutils.h>  // or gcc < 10 produces circular references!
#include <dekaf2/crypto/encoding/khex.h>
#if DEKAF2_HAS_INCLUDE(<dekaf2/web/url/kurl.h>)
	#include <dekaf2/web/url/kurl.h>
#endif
#if DEKAF2_HAS_INCLUDE("kregex.h")
	#include <dekaf2/core/strings/kregex.h>
#endif

#include <algorithm>
#include <cstdint>

#if DEKAF2_USE_SYSTEM_FASTFLOAT
	#include <fast_float/fast_float.h>
#else
	#include "../../../from/fast_float/fast_float.h"
#endif

DEKAF2_NAMESPACE_BEGIN

namespace {

//----------------------------------------------------------------------
// Replaces chSearch by chReplace in a block of at most 255 bytes and
// returns the count of replaced bytes. A count that fits into a byte
// lets the compiler turn the loop into vector code. The loop runs over
// an index, as MSVC does not vectorize it over a pointer. Not inlined,
// so that the vector code does not depend on the calling function.
DEKAF2_NEVER_INLINE
std::size_t ReplaceInBlock(KStringRef::value_type* pszBlock,
                           std::size_t iBlockSize,
                           KStringRef::value_type chSearch,
                           KStringRef::value_type chReplace) noexcept
//----------------------------------------------------------------------
{
	uint8_t iHits { 0 };

	for (std::size_t i = 0; i < iBlockSize; ++i)
	{
		bool bHit   = pszBlock[i] == chSearch;
		pszBlock[i] = bHit ? chReplace : pszBlock[i];
		iHits      += bHit;
	}

	return iHits;

} // ReplaceInBlock

} // end of anonymous namespace

//----------------------------------------------------------------------
std::size_t kReplace(KStringRef& sString,
					 KStringRef::value_type chSearch,
					 KStringRef::value_type chReplace,
					 KStringRef::size_type pos,
					 bool bReplaceAll)
//----------------------------------------------------------------------
{
	// Hits that are close to each other are replaced in blocks of iBlock
	// bytes, for as long as a block has iMinHits hits. With fewer hits a
	// search for each of them costs less than the block.
	static constexpr KStringRef::size_type iBlock   = 192;
	static constexpr KStringRef::size_type iMinHits = 2;
	static constexpr KStringRef::size_type iNear    = iBlock / iMinHits;

	static_assert(iBlock <= 255, "ReplaceInBlock() counts the hits of a block in a byte");

	KStringRef::size_type iReplaced{0};

	auto iSize = sString.size();
	// the end of the replacement before, npos ahead of the first hit
	auto iLast = npos;

	while ((pos = sString.find(chSearch, pos)) != npos)
	{
		if (!bReplaceAll || iLast == npos || pos - iLast >= iNear)
		{
			sString[pos] = chReplace;
			++pos;
			++iReplaced;

			if (!bReplaceAll)
			{
				break;
			}
		}
		else
		{
			// this hit is close to the one before
			KStringRef::size_type iHits;

			do
			{
				auto iBlockSize = std::min(iBlock, iSize - pos);

				iHits      = ReplaceInBlock(&sString[pos], iBlockSize, chSearch, chReplace);
				iReplaced += iHits;
				pos       += iBlockSize;
			}
			while (iHits >= iMinHits && pos < iSize);
		}

		iLast = pos;
	}

	return iReplaced;

} // kReplace

// #pragma GCC diagnostic ignored "-Wstringop-overread" does not suppress a
// warning under LTO because GCC generates the constprop specialisation at link
// time, outside the compile-time diagnostic context. "no-ipa-cp" prevents the
// creation of such specialisations while still allowing normal inlining.
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("no-ipa-cp")
#endif
//----------------------------------------------------------------------
std::size_t kReplace(KStringRef& sString,
					 const KStringView sSearch,
					 const KStringView sReplace,
					 KStringRef::size_type pos,
					 bool bReplaceAll)
//----------------------------------------------------------------------
{
	const auto iSize = sString.size();

	if (DEKAF2_UNLIKELY(pos >= iSize))
	{
		return 0;
	}

	const auto iSearchSize = sSearch.size();

	if (DEKAF2_UNLIKELY(sSearch.empty() || iSize - pos < iSearchSize))
	{
		return 0;
	}

	const auto iReplaceSize = sReplace.size();

	if (DEKAF2_UNLIKELY(iSearchSize == 1 && iReplaceSize == 1))
	{
		return kReplace(sString, sSearch.front(), sReplace.front(), pos, bReplaceAll);
	}

	KStringRef::size_type iNumReplacement = 0;
	// use a non-const ref to the first element, as .data() is const with C++ < 17
	KStringRef::value_type* haystack = &sString[pos];
	KStringRef::size_type haystackSize = iSize - pos;

	auto pszFound = static_cast<KStringRef::value_type*>(memmem(haystack, haystackSize, sSearch.data(), iSearchSize));

	if (DEKAF2_LIKELY(pszFound != nullptr))
	{

		if (iReplaceSize <= iSearchSize)
		{
			// execute an in-place substitution

			auto pszTarget = haystack;

			while (pszFound)
			{
				auto untouchedSize = static_cast<KStringRef::size_type>(pszFound - haystack);

				if (pszTarget < haystack)
				{
					std::memmove(pszTarget, haystack, untouchedSize);
				}

				pszTarget += untouchedSize;

				if (DEKAF2_LIKELY(iReplaceSize != 0))
				{
					std::memmove(pszTarget, sReplace.data(), iReplaceSize);
					pszTarget += iReplaceSize;
				}

				haystack = pszFound + iSearchSize;
				haystackSize -= (iSearchSize + untouchedSize);

				pszFound = static_cast<KStringRef::value_type*>(memmem(haystack, haystackSize, sSearch.data(), iSearchSize));

				++iNumReplacement;

				if (DEKAF2_UNLIKELY(bReplaceAll == false))
				{
					break;
				}
			}

			if (DEKAF2_LIKELY(haystackSize > 0))
			{
				std::memmove(pszTarget, haystack, haystackSize);
				pszTarget += haystackSize;
			}

			auto iResultSize = static_cast<KStringRef::size_type>(pszTarget - sString.data());
			sString.resize(iResultSize);

		}
		else
		{
			// execute a copy substitution

			KString sResult;
			// make room for at least one replace without realloc
			sResult.reserve(iSize + iReplaceSize - iSearchSize);

			if (DEKAF2_UNLIKELY(pos))
			{
				// copy the skipped part of the source string
				sResult.append(sString, 0, pos);
			}

			while (pszFound)
			{
				auto untouchedSize = static_cast<KStringRef::size_type>(pszFound - haystack);
				sResult.append(haystack, untouchedSize);
				sResult.append(sReplace.data(), iReplaceSize);

				haystack = pszFound + iSearchSize;
				haystackSize -= (iSearchSize + untouchedSize);

				pszFound = static_cast<KStringRef::value_type*>(memmem(haystack, haystackSize, sSearch.data(), iSearchSize));

				++iNumReplacement;

				if (DEKAF2_UNLIKELY(bReplaceAll == false))
				{
					break;
				}
			}

			sResult.append(haystack, haystackSize);
			sString.swap(sResult);

		}
	}

	return iNumReplacement;

} // kReplace

namespace detail {

//----------------------------------------------------------------------
void kTransform(const char* it, const char* ie, char* out, char(*transformer)(char))
//----------------------------------------------------------------------
{
	for (; std::distance(it, ie) >= 8; )
	{
		*out++ = transformer(*it++);
		*out++ = transformer(*it++);
		*out++ = transformer(*it++);
		*out++ = transformer(*it++);
		*out++ = transformer(*it++);
		*out++ = transformer(*it++);
		*out++ = transformer(*it++);
		*out++ = transformer(*it++);
	}

	for (; it != ie; )
	{
		*out++ = transformer(*it++);
	}
}

//----------------------------------------------------------------------
void kMakeUpperASCII(const char* it, const char* ie, char* out)
//----------------------------------------------------------------------
{
	kTransform(it, ie, out, &KASCII::kToUpper);
}

//----------------------------------------------------------------------
void kMakeLowerASCII(const char* it, const char* ie, char* out)
//----------------------------------------------------------------------
{
	kTransform(it, ie, out, &KASCII::kToLower);
}

namespace {

//----------------------------------------------------------------------
char kToUpperLocale(char ch)
//----------------------------------------------------------------------
{
	return static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
}

//----------------------------------------------------------------------
char kToLowerLocale(char ch)
//----------------------------------------------------------------------
{
	return static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
}

}

//----------------------------------------------------------------------
void kMakeUpperLocale(const char* it, const char* ie, char* out)
//----------------------------------------------------------------------
{
	kTransform(it, ie, out, &kToUpperLocale);
}

//----------------------------------------------------------------------
void kMakeLowerLocale(const char* it, const char* ie, char* out)
//----------------------------------------------------------------------
{
	kTransform(it, ie, out, &kToLowerLocale);
}

} // end of namespace detail

//-----------------------------------------------------------------------------
std::size_t kColumnWidth(KStringView sInput)
//-----------------------------------------------------------------------------
{
	std::size_t iWidth { 0 };

	for (auto it = sInput.begin(), ie = sInput.end(); it != ie; )
	{
		auto ch = static_cast<unsigned char>(*it);

		if (ch < 0x80)
		{
			// ASCII: the control characters take no column
			iWidth += (ch >= 0x20 && ch != 0x7F) ? 1 : 0;
			++it;
		}
		else
		{
			iWidth += KCodePoint(kutf::CodepointFromUTF8(it, ie)).GetColumnWidth();
		}
	}

	return iWidth;

} // kColumnWidth

//-----------------------------------------------------------------------------
KStringView kLeftColumns(KStringView sInput, std::size_t iColumns)
//-----------------------------------------------------------------------------
{
	std::size_t iWidth { 0 };
	auto        it     = sInput.begin();
	auto        ie     = sInput.end();

	while (it != ie)
	{
		auto next = it;
		auto ch   = static_cast<unsigned char>(*next);
		std::size_t iCharWidth;

		if (ch < 0x80)
		{
			iCharWidth = (ch >= 0x20 && ch != 0x7F) ? 1 : 0;
			++next;
		}
		else
		{
			iCharWidth = KCodePoint(kutf::CodepointFromUTF8(next, ie)).GetColumnWidth();
		}

		// a wide character that does not fit any more is left out entirely, a
		// combining mark after the last character that fits is kept with it
		if (iWidth + iCharWidth > iColumns)
		{
			break;
		}

		iWidth += iCharWidth;
		it      = next;
	}

	return sInput.substr(0, static_cast<KStringView::size_type>(it - sInput.begin()));

} // kLeftColumns

//----------------------------------------------------------------------
KString kToUpper(KStringView sInput)
//----------------------------------------------------------------------
{
	if (kutf::ValidASCII(sInput))
	{
		return kToUpperASCII(sInput);
	}
	else
	{
		KString sUpper;
		kutf::ToUpper(sInput, sUpper);
		return sUpper;
	}
}

//----------------------------------------------------------------------
KString kToLower(KStringView sInput)
//----------------------------------------------------------------------
{
	if (kutf::ValidASCII(sInput))
	{
		return kToLowerASCII(sInput);
	}
	else
	{
		KString sLower;
		kutf::ToLower(sInput, sLower);
		return sLower;
	}
}

//----------------------------------------------------------------------
KString kToUpperASCII(KStringView sInput)
//----------------------------------------------------------------------
{
	KString sTransformed;
	sTransformed.resize(sInput.size());

	auto it  = sInput.begin();
	auto ie  = sInput.end();
	auto out = sTransformed.begin();

	kMakeUpperASCII(it, ie, out);

	return sTransformed;
}

//----------------------------------------------------------------------
KString kToLowerASCII(KStringView sInput)
//----------------------------------------------------------------------
{
	KString sTransformed;
	sTransformed.resize(sInput.size());

	auto it  = sInput.begin();
	auto ie  = sInput.end();
	auto out = sTransformed.begin();

	kMakeLowerASCII(it, ie, out);

	return sTransformed;
}

//----------------------------------------------------------------------
KString kToUpperLocale(KStringView sInput)
//----------------------------------------------------------------------
{
	KString sTransformed;
	sTransformed.resize(sInput.size());

	auto it  = sInput.begin();
	auto ie  = sInput.end();
	auto out = sTransformed.begin();

	kMakeUpperLocale(it, ie, out);

	return sTransformed;
}

//----------------------------------------------------------------------
KString kToLowerLocale(KStringView sInput)
//----------------------------------------------------------------------
{
	KString sTransformed;
	sTransformed.resize(sInput.size());

	auto it  = sInput.begin();
	auto ie  = sInput.end();
	auto out = sTransformed.begin();

	kMakeLowerLocale(it, ie, out);

	return sTransformed;
}

//-----------------------------------------------------------------------------
bool kStrIn (KStringView sNeedle, KStringView sHaystack, char iDelim)
//-----------------------------------------------------------------------------
{
	std::size_t iNeedle = 0;
	std::size_t iHaystack = 0; // Beginning indices
	std::size_t iNsize = sNeedle.size ();
	std::size_t iHsize = sHaystack.size (); // Ending

	while (iHaystack < iHsize)
	{
		iNeedle = 0;

		// Search for matching tokens
		while ( (iNeedle < iNsize)
			   && (iHaystack < iHsize)
			   && (sNeedle[iNeedle] == sHaystack[iHaystack]))
		{
			++iNeedle;
			++iHaystack;
		}

		// If end of needle or haystack at delimiter or end of haystack
		if ((iNeedle >= iNsize) &&
			(iHaystack >= iHsize || (sHaystack[iHaystack] == iDelim)))
		{
			return true;
		}

		// Advance to next delimiter
		while (iHaystack < iHsize && sHaystack[iHaystack] != iDelim)
		{
			++iHaystack;
		}

		// skip delimiter (if present, otherwise we are at end of string)
		++iHaystack;
	}

	return false;

} // kStrIn

//-----------------------------------------------------------------------------
bool kStrIn (const char* sNeedle, const char* sHaystack, char iDelim/*=','*/)
//-----------------------------------------------------------------------------
{
	if (!sHaystack || !sNeedle)
	{
		return false;
	}

	std::size_t iNeedle = 0, iHaystack = 0; // Beginning indices

	while (sHaystack[iHaystack])
	{
		iNeedle = 0;

		// Search for matching tokens
		while (  sNeedle[iNeedle] &&
			   (sNeedle[iNeedle] == sHaystack[iHaystack]))
		{
			++iNeedle;
			++iHaystack;
		}

		// If end of needle or haystack at delimiter or end of haystack
		if ( !sNeedle[iNeedle] &&
			((sHaystack[iHaystack] == iDelim) || !sHaystack[iHaystack]))
		{
			return true;
		}

		// Advance to next delimiter
		while (sHaystack[iHaystack] && sHaystack[iHaystack] != iDelim)
		{
			++iHaystack;
		}

		// Pass by the delimiter if it exists
		iHaystack += (!!sHaystack[iHaystack]);
	}
	return false;

} // kStrIn

//----------------------------------------------------------------------
bool kStrIn (KStringView sNeedle, const char* Haystack[])
//----------------------------------------------------------------------
{
	for (std::size_t ii=0; Haystack[ii] && *(Haystack[ii]); ++ii)
	{
		if (sNeedle.size() == std::strlen(Haystack[ii]) && !std::memcmp(sNeedle.data(), Haystack[ii], sNeedle.size()))
		{
			return (true);
		}
	}

	return (false); // not found

} // kStrIn

//-----------------------------------------------------------------------------
KStringView kFirstWord(const KStringView& sInput)
//-----------------------------------------------------------------------------
{
	KStringView::size_type iPos = 0;
	// loop over all whitespace
	while (iPos < sInput.size() && KASCII::kIsSpace(sInput[iPos])) ++iPos;
	auto iStart = iPos;
	// collect all chars until next whitespace
	while (iPos < sInput.size() && !KASCII::kIsSpace(sInput[iPos])) ++iPos;
	// copy all leading non-whitespace
	return sInput.ToView(iStart, iPos - iStart);

} // kFirstWord

//-----------------------------------------------------------------------------
KString kFormString(KStringView sInp, KString::value_type separator, KString::size_type every)
//-----------------------------------------------------------------------------
{
	KString result{sInp};

	if (every > 0)
	{
		// now insert the separator every N digits
		auto last = every;
		auto pos = result.length();
		while (pos > last)
		{
			result.insert(pos-every, 1, separator);
			pos -= every;
		}
	}

	return result;

} // kFormString

//-----------------------------------------------------------------------------
bool kIsBinary(KStringView sBuffer)
//-----------------------------------------------------------------------------
{
	return !kutf::Valid(sBuffer);

} // kIsBinary

//-----------------------------------------------------------------------------
bool kIsDigits(KStringView str) noexcept
//-----------------------------------------------------------------------------
{
	if (str.empty())
	{
		return false;
	}

	for (auto ch : str)
	{
		if (!KASCII::kIsDigit(ch))
		{
			return false;
		}
	}

	return true;

} // kIsDigits

//-----------------------------------------------------------------------------
bool kIsInteger(KStringView str, bool bSigned) noexcept
//-----------------------------------------------------------------------------
{
	if (str.empty())
	{
		return false;
	}

	auto ch = str.front();

	if (ch == '+' || (bSigned && ch == '-'))
	{
		str.remove_prefix(1);
	}

	return kIsDigits(str);

} // kIsInteger

//-----------------------------------------------------------------------------
bool kIsFloat(KStringView str, KStringView::value_type chDecimalSeparator) noexcept
//-----------------------------------------------------------------------------
{
	if (str.empty())
	{
		return false;
	}

	const auto* start = str.data();
	const auto* buf   = start;
	size_t size       = str.size();
	bool bDeciSeen    = false;
	bool bHadDigit    = false;

	while (size--)
	{
		if (!KASCII::kIsDigit(*buf))
		{
			if (bDeciSeen)
			{
				return false;
			}
			else if (chDecimalSeparator == *buf)
			{
				bDeciSeen = true;
			}
			else if (buf != start || (*start != '-' && *start != '+'))
			{
				return false;
			}
		}
		else
		{
			bHadDigit = true;
		}
		++buf;
	}

	// to qualify as a float we need a decimal separator (we do not accept exponential representations)
	return bDeciSeen && bHadDigit;

} // kIsFloat

namespace {

//-----------------------------------------------------------------------------
// strtod() reads the decimal separator of the locale and needs a terminating NUL.
// fast_float reads the decimal separator it is given and works on a range, and
// otherwise reads what strtod() reads, except hex floats.
template<typename Float>
Float kToFloatingPoint(KStringView sNumber, KStringView::value_type chDecimalSeparator, std::size_t* pPos) noexcept
//-----------------------------------------------------------------------------
{
	const fast_float::parse_options Options
	{
		fast_float::chars_format::general
		| fast_float::chars_format::skip_white_space
		| fast_float::chars_format::allow_leading_plus,
		chDecimalSeparator
	};

	Float fValue { 0 };

	auto Result = fast_float::from_chars_advanced(sNumber.data(), sNumber.data() + sNumber.size(), fValue, Options);

	// a number beyond the range of Float is read as +/- infinity or 0, as by strtod()
	bool bIsNumber = Result.ec == std::errc() || Result.ec == std::errc::result_out_of_range;

	if (pPos)
	{
		*pPos = bIsNumber ? static_cast<std::size_t>(Result.ptr - sNumber.data()) : 0;
	}

	return bIsNumber ? fValue : 0;

} // kToFloatingPoint

} // end of anonymous namespace

//-----------------------------------------------------------------------------
double kToDouble(KStringView sNumber, KStringView::value_type chDecimalSeparator, std::size_t* pPos) noexcept
//-----------------------------------------------------------------------------
{
	return kToFloatingPoint<double>(sNumber, chDecimalSeparator, pPos);

} // kToDouble

//-----------------------------------------------------------------------------
float kToFloat(KStringView sNumber, KStringView::value_type chDecimalSeparator, std::size_t* pPos) noexcept
//-----------------------------------------------------------------------------
{
	return kToFloatingPoint<float>(sNumber, chDecimalSeparator, pPos);

} // kToFloat

//-----------------------------------------------------------------------------
bool kIsEmail(KStringView str) noexcept
//-----------------------------------------------------------------------------
{
#if DEKAF2_HAS_INCLUDE("kregex.h")
 	// see https://stackoverflow.com/a/201378
	// but note that we extended the regex to match uppercase ASCII alphabetic characters
	// as well, as that is what RFC5322 and RFC1035 permit (addresses are caseless)
	static constexpr KStringView sRegex =
	R"foo((?:[a-zA-Z0-9!#$%&'*+/=?^_`{|}~-]+(?:\.[a-zA-Z0-9!#$%&'*+/=?^_`{|}~-]+)*|"(?:[\x01-\x08\x0b\x0c\x0e-\x1f\x21\x23-\x5b\x5d-\x7f]|\\[\x01-\x09\x0b\x0c\x0e-\x7f])*")@(?:(?:[a-zA-Z0-9](?:[a-zA-Z0-9-]*[a-zA-Z0-9])?\.)+[a-zA-Z0-9](?:[a-zA-Z0-9-]*[a-zA-Z0-9])?|\[(?:(?:(2(5[0-5]|[0-4][0-9])|1[0-9][0-9]|[1-9]?[0-9]))\.){3}(?:(2(5[0-5]|[0-4][0-9])|1[0-9][0-9]|[1-9]?[0-9])|[a-zA-Z0-9-]*[a-zA-Z0-9]:(?:[\x01-\x08\x0b\x0c\x0e-\x1f\x21-\x5a\x53-\x7f]|\\[\x01-\x09\x0b\x0c\x0e-\x7f])+)\]))foo";

	return KRegex::Matches(str, sRegex);
#else
	return false;
#endif

} // kIsEmail

//-----------------------------------------------------------------------------
bool kIsURL(KStringView str) noexcept
//-----------------------------------------------------------------------------
{
#if DEKAF2_HAS_INCLUDE(<dekaf2/web/url/kurl.h>)
	return KURL(str).IsURL();
#else
	return false;
#endif
}

//-----------------------------------------------------------------------------
KString kEscapeChars(KStringView sInput, const KFindSetOfChars& Escapables, KString::value_type chEscapeChar)
//-----------------------------------------------------------------------------
{
	KString sEscaped;
	sEscaped.reserve(sInput.size());

	for (KStringView::size_type iStart; (iStart = Escapables.find_first_in(sInput)) != KStringView::npos; )
	{
		sEscaped += sInput.substr(0, iStart);
		auto ch = sInput[iStart];
		if (!ch) ch = '0'; // NUL needs special treatment
		sEscaped += (chEscapeChar) ? chEscapeChar : ch; // double the char if chEscapeChar is \0
		sEscaped += ch;
		// prepare for next round
		sInput.remove_prefix(++iStart);
	}
	// add the remainder of the input string
	sEscaped += sInput;

	return sEscaped;

} // kEscapeChars

//-----------------------------------------------------------------------------
void kEscapeForLogging(KStringRef& sLog, KStringView sInput)
//-----------------------------------------------------------------------------
{
	// all control characters, the double quote and the backslash
	static constexpr KFindSetOfChars Escapables(
		"\x00\x01\x02\x03\x04\x05\x06\x07\x08\x09\x0a\x0b\x0c\x0d\x0e\x0f"
		"\x10\x11\x12\x13\x14\x15\x16\x17\x18\x19\x1a\x1b\x1c\x1d\x1e\x1f"
		"\"\\\x7f"_ksv);

	// never shrinks: a line buffer that was reserved once keeps its room
	detail::kReserve(sLog, sLog.size() + sInput.size());

	for (KStringView::size_type iStart; (iStart = Escapables.find_first_in(sInput)) != KStringView::npos; )
	{
		// copy the characters before the escapable in one go
		sLog.append(sInput.data(), iStart);

		auto ch = sInput[iStart];

		switch (ch)
		{
			case '\r':
				sLog += "\\r";
				break;

			case '\n':
				sLog += "\\n";
				break;

			case '\t':
				sLog += "\\t";
				break;

			case '\v':
				sLog += "\\v";
				break;

			case '\f':
				sLog += "\\f";
				break;

			case '\\':
			case '"':
				sLog += '\\';
				sLog += ch;
				break;

			default:
				// escape the other control characters as hex
				sLog += '\\';
				sLog += 'x';
				kHexAppend(sLog, ch);
				break;
		}

		// prepare for next round
		sInput.remove_prefix(++iStart);
	}

	// add the remainder of the input string
	sLog.append(sInput.data(), sInput.size());

} // kEscapeForLogging

//-----------------------------------------------------------------------------
void kUnescapeFromLogging(KStringRef& sOutput, KStringView sInput)
//-----------------------------------------------------------------------------
{
	// An unescaped string is never longer than the escaped one. This never shrinks the
	// output: a caller that made room before, to keep views into the output valid,
	// does not lose them.
	detail::kReserve(sOutput, sOutput.size() + sInput.size());

	for (KStringView::size_type iPos; (iPos = sInput.find('\\')) != KStringView::npos; )
	{
		// copy the characters before the backslash in one go
		sOutput.append(sInput.data(), iPos);
		sInput.remove_prefix(iPos + 1);

		if (sInput.empty())
		{
			// a backslash at the end stays
			sOutput += '\\';
			break;
		}

		auto ch = sInput.front();
		sInput.remove_prefix(1);

		switch (ch)
		{
			case 'r':
				sOutput += '\r';
				break;

			case 'n':
				sOutput += '\n';
				break;

			case 't':
				sOutput += '\t';
				break;

			case 'v':
				sOutput += '\v';
				break;

			case 'f':
				sOutput += '\f';
				break;

			case 'x':
			{
				auto iHigh = (sInput.size() >= 2) ? kFromHexChar(sInput[0]) : 16;
				auto iLow  = (sInput.size() >= 2) ? kFromHexChar(sInput[1]) : 16;

				if (iHigh < 16 && iLow < 16)
				{
					sOutput += static_cast<char>(iHigh << 4 | iLow);
					sInput.remove_prefix(2);
				}
				else
				{
					// not a hex escape, keep it as it is
					sOutput += "\\x";
				}
				break;
			}

			default:
				// \" \\ and any other escaped character stand for the character itself
				sOutput += ch;
				break;
		}
	}

	// add the remainder of the input string
	sOutput.append(sInput.data(), sInput.size());

} // kUnescapeFromLogging

#ifndef DEKAF2_KSTRING_IS_STD_STRING
//-----------------------------------------------------------------------------
void kResizeUninitialized(KString& sStr, KString::size_type iNewSize)
//-----------------------------------------------------------------------------
{
#if defined(__cpp_lib_string_resize_and_overwrite)
	// with C++23 we will get the equivalence of what we used to do with FBString:
	// resizing the string buffer uninitialized, with a handler to set its content
	// (which we won't do)
	// do not use buf_size for the return value - see resize_and_overwrite comment
	// in KInStream::Read() for affected GCC versions and links
	sStr.str().resize_and_overwrite(iNewSize, [iNewSize](std::string::pointer, std::string::size_type) noexcept { return iNewSize; });
#else
	#ifdef DEKAF2_KSTRING_HAS_ACQUIRE_MALLOCATED
	static constexpr KString::size_type LARGEST_SSO = 23;

	// never do this optimization for SSO strings
	if (iNewSize > LARGEST_SSO)
	{
		auto iSize = sStr.size();

		if (iNewSize > iSize)
		{
			auto iUninitialized = iNewSize - iSize;

			if (!iSize || (iUninitialized / iSize > 2))
			{
				// We can do this trick only with FBString, as std::string does not
				// offer a matching constructor: we malloc enough memory for the full
				// buffer, memcopy the existing string (if any) into it, construct a
				// new fbstring from that partly uninitialized buffer, and swap the string.

				// reserve the buffer
				char* buf = static_cast<char*>(std::malloc(iSize + iUninitialized + 1)); // do not forget the 0-terminator

				if (buf)
				{
					// copy existing string content into
					std::memcpy(buf, sStr.data(), iSize);
					// set 0 at end of buffer
					buf[iSize + iUninitialized] = 0;
					// construct string on the buffer
					KString sNew(buf, iSize + iUninitialized, iSize + iUninitialized + 1, KString::AcquireMallocatedString{});
					// and swap it in for the existing string
					sStr.swap(sNew);
					// that's it
					return;
				}
			}
		}
	}
	#endif

	// fallback to an initialized resize
	sStr.resize(iNewSize);
#endif

} // kResizeUninitialized
#endif

//-----------------------------------------------------------------------------
void kResizeUninitialized(std::string& sStr, std::string::size_type iNewSize)
//-----------------------------------------------------------------------------
{
#ifdef __cpp_lib_string_resize_and_overwrite
	// do not use buf_size for the return value - see resize_and_overwrite comment
	// in KInStream::Read() for affected GCC versions and links
	sStr.resize_and_overwrite(iNewSize, [iNewSize](std::string::pointer, std::string::size_type) noexcept { return iNewSize; });
#else
	// fallback to an initialized resize
	sStr.resize(iNewSize);
#endif

} // kResizeUninitialized

//-----------------------------------------------------------------------------
KString kCurlyToStraight(KStringView sInput)
//-----------------------------------------------------------------------------
{
	KString sTransformed;
	sTransformed.reserve(sInput.size());

	kutf::ForEach (sInput, [&sTransformed](kutf::codepoint_t ch)
	{
		// fix "leaning" quotes and doubles to be plain ascii:
		switch (ch)
		{
			// single quotes
			case 0x2018:
			case 0x2019:
			case 0x201A:
			case 0x201B:
			case 0x2039:
			case 0x203A:
				ch = '\'';
				break;

			// double quotes
			case 0x201C:
			case 0x201D:
			case 0x00AB: // «
			case 0x00BB: // »
				ch = '"';
				break;

			// ~
			case 0x223C:
				ch = '~';
				break;

			// space
			case 0x00A0:
			case 0x2000:
			case 0x2001:
			case 0x2002:
			case 0x2003:
			case 0x2004:
			case 0x2005:
			case 0x2006:
			case 0x2007:
			case 0x2008:
				ch = ' ';
				break;

			// hyphen / minus
			case 0x2010:
			case 0x2011:
			case 0x2212:
				ch = '-';
				break;

			default:
				break;
		}

		kutf::ToUTF (ch, sTransformed);

		return true;
	});

	return sTransformed;

} // kCurlyToStraight

//-----------------------------------------------------------------------------
bool kHasUTF8BOM(KStringView sInput)
//-----------------------------------------------------------------------------
{
	return sInput.size() >= 3 &&
	    static_cast<uint8_t>(sInput[0]) == 0xef &&
	    static_cast<uint8_t>(sInput[1]) == 0xbb &&
	    static_cast<uint8_t>(sInput[2]) == 0xbf;

} // kHasUTF8BOM

//-----------------------------------------------------------------------------
bool kHasUTF8BOM(KInStream& InStream, bool bSkipIfExisting)
//-----------------------------------------------------------------------------
{
	uint8_t iMustUnread { 0 };
	bool    bResult { false };

	auto ch = InStream.Read();

	if (ch == 0xef)
	{
		ch = InStream.Read();

		if (ch == 0xbb)
		{
			ch = InStream.Read();

			if (ch == 0xbf)
			{
				if (bSkipIfExisting)
				{
					return true;
				}
				else
				{
					bResult = true;
				}
			}
			iMustUnread = 3;
		}
		else
		{
			iMustUnread = 2;
		}
	}
	else
	{
		iMustUnread = 1;
	}

	if (std::istream::traits_type::eq_int_type(ch, std::istream::traits_type::eof()))
	{
		--iMustUnread;
	}

	if (iMustUnread)
	{
		auto iCouldNotUnread = InStream.UnRead(iMustUnread);

		if (iCouldNotUnread)
		{
			kWarning("could not unread {} of {} characters", iCouldNotUnread, iMustUnread);
		}
	}

	return bResult;

} // kHasUTF8BOM

//-----------------------------------------------------------------------------
KStringView kSkipUTF8BOM(KStringView sInput)
//-----------------------------------------------------------------------------
{
	if (kHasUTF8BOM(sInput))
	{
		sInput.remove_prefix(3);
	}

	return sInput;

} // kSkipUTF8BOM

//-----------------------------------------------------------------------------
KInStream& kSkipUTF8BOM(KInStream& InStream)
//-----------------------------------------------------------------------------
{
	kHasUTF8BOM(InStream, true);
	return InStream;

} // kSkipUTF8BOM

//-----------------------------------------------------------------------------
bool kSkipUTF8BOMInPlace(KStringRef& sInput)
//-----------------------------------------------------------------------------
{
	if (kHasUTF8BOM(sInput))
	{
		sInput.erase(0, 3);
		return true;
	}
	else
	{
		return false;
	}

} // kSkipUTF8BOMInPlace

namespace {

//-----------------------------------------------------------------------------
// the encoding announced by a byte order mark at the current position of the
// stream, UTF8 when there is none. The first byte tells how many bytes the BOM
// it could start would have, only those are read. Bytes that turn out to be text
// are put back, and so is the BOM unless bSkip is set
kutf::Encoding DetectBOMHere(KInStream& InStream, bool bSkip)
//-----------------------------------------------------------------------------
{
	unsigned char Bytes[4];
	std::size_t   iRead = 0;

	auto ch = InStream.Read();

	if (std::istream::traits_type::eq_int_type(ch, std::istream::traits_type::eof()))
	{
		return kutf::Encoding::UTF8;
	}

	Bytes[iRead++] = static_cast<unsigned char>(ch);

	std::size_t iWant = 1;

	switch (Bytes[0])
	{
		case 0xEF: iWant = 3; break; // UTF8
		case 0xFF: iWant = 4; break; // UTF16 LE, or UTF32 LE
		case 0xFE: iWant = 2; break; // UTF16 BE
		case 0x00: iWant = 4; break; // UTF32 BE
		default:   break;
	}

	while (iRead < iWant)
	{
		ch = InStream.Read();

		if (std::istream::traits_type::eq_int_type(ch, std::istream::traits_type::eof()))
		{
			break;
		}

		Bytes[iRead++] = static_cast<unsigned char>(ch);
	}

	std::size_t iBOMSize = 0;
	auto Enc = kutf::DetectBOM(Bytes, Bytes + iRead, iBOMSize);

	auto iUnread = bSkip ? iRead - iBOMSize : iRead;

	if (iUnread)
	{
		auto iCouldNotUnread = InStream.UnRead(iUnread);

		if (iCouldNotUnread)
		{
			kDebug(1, "could not unread {} of {} characters", iCouldNotUnread, iUnread);
		}
	}

	return Enc;

} // DetectBOMHere

} // end of anonymous namespace

//-----------------------------------------------------------------------------
kutf::Encoding kGetBOM(KInStream& InStream, bool bSkip)
//-----------------------------------------------------------------------------
{
	auto iPosition = InStream.GetReadPosition();

	if (iPosition <= 0)
	{
		// at the start, or a stream that cannot seek (its position reads as -1),
		// whose current position counts as its start
		return DetectBOMHere(InStream, bSkip);
	}

	// further on: look at the start, then come back
	if (!InStream.Rewind())
	{
		kDebug(1, "cannot rewind stream, assuming UTF8");
		return kutf::Encoding::UTF8;
	}

	auto Enc = DetectBOMHere(InStream, /*bSkip*/false);

	if (!InStream.SetReadPosition(static_cast<std::size_t>(iPosition)))
	{
		kDebug(1, "cannot restore the read position {}", iPosition);
	}

	return Enc;

} // kGetBOM

//-----------------------------------------------------------------------------
KOutStream& kWriteUTF8BOM(KOutStream& Out)
//-----------------------------------------------------------------------------
{
	return Out.Write(kWriteUTF8BOM());
}

//-----------------------------------------------------------------------------
KStringView kWriteUTF8BOM()
//-----------------------------------------------------------------------------
{
	// a view on the string literal in kutf.h
	return kutf::ByteOrderMark<KStringView>(kutf::Encoding::UTF8);
}

//-----------------------------------------------------------------------------
uint64_t kFromBinarySize(KStringView sSize, uint16_t iDivisor)
//-----------------------------------------------------------------------------
{
	if (sSize.empty())
	{
		return 0;
	}

	auto ch = sSize.back();

	if (KASCII::kIsDigit(ch))
	{
		return kToInt<uint64_t>(sSize);
	}

	sSize.remove_suffix(1);

	uint64_t iMultiplier;

	switch (KASCII::kToUpper(ch))
	{
		case 'B': iMultiplier = 1;
			break;
		case 'K': iMultiplier = iDivisor;
			break;
		case 'M': iMultiplier = static_cast<uint64_t>(iDivisor) * iDivisor;
			break;
		case 'G': iMultiplier = static_cast<uint64_t>(iDivisor) * iDivisor * iDivisor;
			break;
		case 'T': iMultiplier = static_cast<uint64_t>(iDivisor) * iDivisor * iDivisor * iDivisor;
			break;
		case 'P': iMultiplier = static_cast<uint64_t>(iDivisor) * iDivisor * iDivisor * iDivisor * iDivisor;
			break;
		case 'E': iMultiplier = static_cast<uint64_t>(iDivisor) * iDivisor * iDivisor * iDivisor * iDivisor * iDivisor;
			break;
		default:
			throw KException(kFormat("unknown size suffix '{}' - use B, K, M, G, T, P, or E", ch));
	}

	return kToInt<uint64_t>(sSize) * iMultiplier;

} // kFromBinarySize

namespace detail
{

//-----------------------------------------------------------------------------
KString kFormScaledUnsignedNumber (
	uint64_t    iNumber,
	uint16_t    iPrecision,
	KStringView sSeparator,
	bool        bDeleteZeroDecimals,
	uint16_t    iDivisor,
	uint16_t    iMaxDigits,
	KStringView sUnits,
	bool        bIsNegative
)
//-----------------------------------------------------------------------------
{
	static constexpr uint64_t maxvals[16] {
		9, 9, 99, 999, 9999, 99999, 999999, 9999999, 99999999, 999999999, 9999999999,
		99999999999, 999999999999, 9999999999999, 99999999999999, 999999999999999
	};

	KString sNumber;
	uint16_t    iMagnitude { 0 };
	std::size_t iDivideBy  { 1 };
	uint64_t    iOrigBytes { iNumber };
	uint64_t    iMaxNumber { maxvals[iMaxDigits & 0x0f] };

	while (iNumber > iMaxNumber && iMagnitude < sUnits.size() - 1)
	{
		iNumber   /= iDivisor;
		iDivideBy *= iDivisor;
		++iMagnitude;
	}

	sNumber = kFormat("{}{:.{}f}",
	                  bIsNegative ? "-" : "",
	                  double(iOrigBytes) / iDivideBy,
	                  iPrecision);

	if (iPrecision && bDeleteZeroDecimals)
	{
		while (sNumber.remove_suffix('0')) {};
		sNumber.remove_suffix('.');
	}

	auto ch = sUnits[iMagnitude];

	if (ch != ' ' && ch != '\0')
	{
		if (!sSeparator.empty())
		{
			sNumber += sSeparator;
		}

		sNumber += ch;
	}

	return sNumber;

} // kFormScaledUnsignedNumber

} // end of detail namespace

//-----------------------------------------------------------------------------
KString kStripComments(KStringView sInput, CommentStyle iCommentStyle, bool bReduceWhitespace)
//-----------------------------------------------------------------------------
{
	// The output strategy is "lazy newline": we never write \n immediately.
	// Instead we track the line state and only prepend \n when content is seen.
	//
	// LineState transitions:
	//   Empty      — no chars on this line yet (or after a newline was consumed)
	//   Whitespace — only spaces/tabs seen so far on this line, no real content
	//   Content    — at least one non-whitespace non-comment char has been emitted
	//
	// On newline:
	//   Content    → next content line will prepend \n (lazy)
	//   Whitespace → emit blank line (no indent) unless bReduceWhitespace
	//   Empty      → emit blank line unless bReduceWhitespace
	// Comment-only line: whitespace + comment → discarded entirely (no \n)

	const bool bCpp   = (iCommentStyle & CommentStyle::Cpp)   != CommentStyle::None;
	const bool bHTML  = (iCommentStyle & CommentStyle::HTML)  != CommentStyle::None;
	const bool bShell = (iCommentStyle & CommentStyle::Shell) != CommentStyle::None;
	const bool bSQL   = (iCommentStyle & CommentStyle::SQL)   != CommentStyle::None;

	KString sOut;
	sOut.reserve(sInput.size());

	// buffered leading whitespace for the current line (only used when !bReduceWhitespace)
	KString sLinePrefix;

	enum class LineState : uint8_t
	{
		Empty,      ///< no characters seen on this line yet
		Whitespace, ///< only leading whitespace seen, no real content
		Comment,    ///< only comment(s) seen after optional whitespace — line will be discarded
		Content,    ///< real content has been emitted for this line
	};

	LineState iState     = LineState::Empty;
	// true until the very first content or blank line has been emitted
	bool      bFirstLine = true;

	auto it = sInput.begin();
	auto ie = sInput.end();

	// Peek at the next char without consuming it (-1 if at end)
	auto Peek = [&]() -> int
	{
		if (it == ie) return -1;
		return static_cast<unsigned char>(*it);
	};

	// Write a real content character: flush pending state, then append ch
	auto EmitContent = [&](char ch)
	{
		if (iState != LineState::Content)
		{
			if (!bFirstLine) sOut += '\n';
			bFirstLine = false;
			if (!bReduceWhitespace) sOut += sLinePrefix;
			sLinePrefix.clear();
		}
		iState = LineState::Content;
		sOut += ch;
	};

	// Called when a newline is consumed.
	auto FinishLine = [&]()
	{
		if (iState == LineState::Comment)
		{
			// comment-only line: discard entirely
		}
		else if (iState == LineState::Content)
		{
			// normal content line: the lazy \n will be prepended before next content
		}
		else
		{
			// Empty or Whitespace-only line: emit a blank line (\n)
			// unless bReduceWhitespace or we haven't seen any output yet
			if (!bReduceWhitespace && !bFirstLine)
			{
				sOut += '\n';
			}
		}
		sLinePrefix.clear();
		iState = LineState::Empty;
	};

	// Called when a comment consumed the rest of the line (the \n has already been consumed).
	// If real content was emitted on this line, reset to Empty so the lazy \n fires for
	// the next content line. If no real content was on this line (Empty or Whitespace),
	// set Comment so that FinishLine() — if called — suppresses the blank line.
	// (For line comments DeleteLineComment() never calls FinishLine; for block comments
	// spanning a \n the \n is consumed inside DeleteCBlockComment/DeleteHTMLComment which
	// call DiscardLine() directly, so FinishLine() is also not called for those \n chars.)
	auto DiscardLine = [&]()
	{
		if (iState == LineState::Content)
		{
			iState = LineState::Empty;
		}
		else
		{
			iState = LineState::Comment;
		}
		sLinePrefix.clear();
	};

	// Preserve a quoted string verbatim (opening quote already in ch)
	auto SkipQuoted = [&](char chQuote)
	{
		EmitContent(chQuote);
		for (;;)
		{
			if (it == ie) break;
			char c = *it++;
			if (c == '\\')
			{
				sOut += c;
				if (it == ie) break;
				sOut += *it++;
				continue;
			}
			sOut += c;
			if (c == chQuote) break;
		}
	};

	// Skip until end-of-line (consume the \n too), then discard line state
	auto DeleteLineComment = [&]()
	{
		while (it != ie && *it != '\n') ++it;
		if (it != ie) ++it; // consume \n
		DiscardLine();
	};

	// Skip a C-style block comment delimited by */ — opening /* already consumed
	auto DeleteCBlockComment = [&]()
	{
		for (;;)
		{
			if (it == ie) break;
			char c = *it++;
			if (c == '\n')
			{
				// a block comment spanning multiple lines: each consumed line is discarded
				DiscardLine();
			}
			else if (c == '*' && it != ie && *it == '/')
			{
				++it; // consume /
				break;
			}
		}
	};

	// Skip an HTML comment — opening <!-- already consumed, end marker is -->
	auto DeleteHTMLComment = [&]()
	{
		for (;;)
		{
			if (it == ie) break;
			char c = *it++;
			if (c == '\n')
			{
				DiscardLine();
			}
			else if (c == '-' && it != ie && *it == '-')
			{
				++it; // consume second -
				// skip any whitespace between -- and > (some old HTML allows this,
				// but spec says --> is the exact terminator; keep strict)
				if (it != ie && *it == '>') { ++it; break; }
			}
		}
	};

	for (; it != ie;)
	{
		char ch = *it++;

		switch (ch)
		{
			case '\n':
				FinishLine();
				break;

			case ' ':
			case '\t':
				if (iState != LineState::Content)
				{
					// buffer leading whitespace — discard if line turns out to be comment-only
					if (!bReduceWhitespace) sLinePrefix += ch;
					if (iState == LineState::Empty) iState = LineState::Whitespace;
					break;
				}
				sOut += ch;
				break;

			case '\'':
			case '"' :
			case '`' :
				SkipQuoted(ch);
				break;

			case '/':
				if (bCpp)
				{
					int next = Peek();
					if (next == '/')
					{
						++it; // consume second /
						DeleteLineComment();
						break;
					}
					else if (next == '*')
					{
						++it; // consume *
						DeleteCBlockComment();
						break;
					}
				}
				EmitContent(ch);
				break;

			case '<':
				if (bHTML && Peek() == '!')
				{
					// look ahead for <!--
					auto saved = it;
					++it; // consume !
					if (it != ie && *it == '-')
					{
						++it; // consume first -
						if (it != ie && *it == '-')
						{
							++it; // consume second -
							DeleteHTMLComment();
							break;
						}
					}
					// not <!-- : restore and emit
					it = saved;
					EmitContent(ch);
				}
				else
				{
					EmitContent(ch);
				}
				break;

			case '-':
				if (bSQL && Peek() == '-')
				{
					++it; // consume second -
					DeleteLineComment();
					break;
				}
				EmitContent(ch);
				break;

			case '#':
				if (bShell)
				{
					DeleteLineComment();
					break;
				}
				EmitContent(ch);
				break;

			case '\\':
				// escape: always pass through both chars verbatim
				EmitContent(ch);
				if (it != ie)
				{
					sOut += *it++;
				}
				break;

			default:
				EmitContent(ch);
				break;
		}
	}

	return sOut;

} // kStripComments

DEKAF2_NAMESPACE_END
