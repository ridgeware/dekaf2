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

#include <dekaf2/core/strings/ksplit.h>

DEKAF2_NAMESPACE_BEGIN

namespace {

//-----------------------------------------------------------------------------
DEKAF2_ALWAYS_INLINE
bool StripPrefix(KStringView& svBuffer, const KFindSetOfChars& Trim)
//-----------------------------------------------------------------------------
{
	if (&Trim == &detail::kASCIISpacesSet)
	{
		// the default set of white space is trimmed without a set search
		auto iSpaces = detail::kLeadingSpaces(svBuffer);

		if (iSpaces == svBuffer.size())
		{
			return false;
		}

		svBuffer.remove_prefix(iSpaces);

		return true;
	}

	// Strip prefix space characters.
	auto iFound = Trim.find_first_not_in(svBuffer);

	if (iFound == KStringView::npos)
	{
		return false;
	}

	if (iFound > 0)
	{
		svBuffer.remove_prefix (iFound);
	}

	return true;

} // StripPrefix

//-----------------------------------------------------------------------------
DEKAF2_ALWAYS_INLINE
void StripSuffix(KStringView& svElement, const KFindSetOfChars& Trim)
//-----------------------------------------------------------------------------
{
	if (&Trim == &detail::kASCIISpacesSet)
	{
		// the default set of white space is trimmed without a set search
		auto iSpaces = detail::kTrailingSpaces(svElement);

		if (iSpaces != svElement.size())
		{
			svElement.remove_suffix(iSpaces);
		}
		else
		{
			svElement.clear();
		}

		return;
	}

	//  Strip suffix space characters.
	auto iFound = Trim.find_last_not_in(svElement);

	if (iFound != KStringView::npos)
	{
		auto iRemove = svElement.size() - 1 - iFound;
		svElement.remove_suffix(iRemove);
	}
	else
	{
		svElement.clear();
	}

} // StripSuffix

//-----------------------------------------------------------------------------
DEKAF2_ALWAYS_INLINE
void StripMatchingQuotes(KStringView& sv)
//-----------------------------------------------------------------------------
{
	// strip matching surrounding single or double quotes
	if (sv.size() >= 2)
	{
		auto chFirst = sv.front();
		if ((chFirst == '"' || chFirst == '\'') && sv.back() == chFirst)
		{
			sv.remove_prefix(1);
			sv.remove_suffix(1);
		}
	}

} // StripMatchingQuotes

//-----------------------------------------------------------------------------
KStringViewPair kSplitToPairInt(
							 KStringView svBuffer,
							 KStringView svPairDelim
							 )
//-----------------------------------------------------------------------------
{
	KStringViewPair svPair;

	if (DEKAF2_LIKELY(!svBuffer.empty()))
	{
		// Look for delimiter character
		auto iNext = svBuffer.find(svPairDelim);

		if (DEKAF2_LIKELY(iNext != KStringView::npos))
		{
			svPair.first = svBuffer.substr(0, iNext);

			svBuffer.remove_prefix(iNext + svPairDelim.size());

			svPair.second = svBuffer;
		}
		else
		{
			svPair.first = svBuffer;

			// there is no second element
		}
	}

	return svPair;

}  // kSplitToPair

} // of anonymous namespace

//-----------------------------------------------------------------------------
KStringViewPair kSplitToPair(
        KStringView svBuffer,
        KStringView svPairDelim,
		const KFindSetOfChars& Trim,
        const char  chEscape,
        bool        bRespectQuotes
	)
//-----------------------------------------------------------------------------
{
	if (Trim.empty() && !chEscape && !bRespectQuotes)
	{
		return kSplitToPairInt(svBuffer, svPairDelim);
	}

	KStringViewPair svPair;

	if (DEKAF2_LIKELY(StripPrefix(svBuffer, Trim)))
	{
		// Look for delimiter character, respect escapes
		auto iNext = kFindUnescaped (svBuffer, svPairDelim, chEscape);

		if (DEKAF2_LIKELY(iNext != KStringView::npos))
		{
			svPair.first = svBuffer.substr(0, iNext);

			svBuffer.remove_prefix(iNext + svPairDelim.size());

			StripSuffix(svPair.first, Trim);

			if (bRespectQuotes)
			{
				StripMatchingQuotes(svPair.first);
			}

			if (DEKAF2_LIKELY(!svBuffer.empty()))
			{
				if (!StripPrefix(svBuffer, Trim))
				{
					// empty input
					return svPair;
				}

				svPair.second = svBuffer;

				StripSuffix(svPair.second, Trim);

				if (bRespectQuotes)
				{
					StripMatchingQuotes(svPair.second);
				}
			}
		}
		else
		{
			svPair.first = svBuffer;

			StripSuffix(svPair.first, Trim);

			if (bRespectQuotes)
			{
				StripMatchingQuotes(svPair.first);
			}

			// there is no second element
		}
	}

	return svPair;

}  // kSplitToPair

#if !defined(DEKAF2_IS_MSC) && (!defined(DEKAF2_IS_GCC) || DEKAF2_GCC_VERSION_MAJOR > 5)
// precompile for std::vector<KStringView>
template
std::size_t kSplit(
		std::vector<KStringView>& cContainer,
        KStringView svBuffer,
        const KFindSetOfChars& Delim   = ",",                     // default: comma delimiter
        const KFindSetOfChars& Trim    = detail::kASCIISpacesSet, // default: trim all whitespace
        const char  chEscape = '\0',                 // default: ignore escapes
        bool        bCombineDelimiters = false,      // default: create an element for each delimiter char found
        bool        bRespectQuotes     = false       // default: treat double quotes like any other char
);
#endif // of DEKAF2_IS_MSC

DEKAF2_NAMESPACE_END
