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

#define DEKAF2_HTTP_HEADER_VIEW_PIPELINE (__cpp_lib_ranges >= 202110L)

#include <dekaf2/http/protocol/khttp_header.h>
#include <dekaf2/http/server/khttperror.h>
#include <dekaf2/core/strings/kstring.h>
#include <dekaf2/core/types/kctype.h>
#include <dekaf2/crypto/encoding/kbase64.h>
#include <dekaf2/time/clock/ktime.h>
#include <dekaf2/core/strings/kstringutils.h>
#include <dekaf2/containers/associative/kassociative.h>
#if !DEKAF2_HTTP_HEADER_VIEW_PIPELINE
	#include <boost/foreach.hpp>
#endif
#include <algorithm>
#include <cerrno>
#include <limits>

DEKAF2_NAMESPACE_BEGIN

//-----------------------------------------------------------------------------
KString KHTTPHeader::DateToString(KUnixTime tTime)
//-----------------------------------------------------------------------------
{
	return kFormHTTPTimestamp(tTime);

} // DateToString

//-----------------------------------------------------------------------------
/// read a date from a string with HTTP date formatting
KUnixTime KHTTPHeader::StringToDate(KStringView sTime)
//-----------------------------------------------------------------------------
{
	return kParseHTTPTimestamp(sTime);
	
} // StringToDate

//-----------------------------------------------------------------------------
uint16_t KHTTPHeader::CalcQualityValue(KStringView sContent, KStringView::size_type iStartPos)
//-----------------------------------------------------------------------------
{
	if (iStartPos >= sContent.size())
	{
		return 100;
	}
	
	uint16_t iPercent { 0 };

	bool bInvalid { false };

	auto AddDigit = [&iPercent,&sContent,&bInvalid](KStringView::size_type iPos)
	{
		if (!bInvalid)
		{
			if (iPos < sContent.size())
			{
				auto ch = sContent[iPos];

				if (DEKAF2_UNLIKELY(!KASCII::kIsDigit(ch)))
				{
					bInvalid = true;
					iPercent = 100;
				}
				else
				{
					iPercent *= 10;
					iPercent += (ch - '0');
				}
			}
			else
			{
				iPercent *= 10;
			}
		}
	};

	auto CheckDot = [&iPercent,&sContent,&bInvalid](KStringView::size_type iPos)
	{
		if (!bInvalid)
		{
			if (iPos < sContent.size())
			{
				auto ch = sContent[iPos];

				if (DEKAF2_UNLIKELY(!(ch == '.' || ch == ',')))
				{
					bInvalid = true;
					iPercent = 100;
				}
			}
		}
	};

	AddDigit(iStartPos++);
	CheckDot(iStartPos++);
	AddDigit(iStartPos++);
	AddDigit(iStartPos);

	if (DEKAF2_UNLIKELY(iPercent > 100))
	{
		iPercent = 100;
	}

	return iPercent;

} // CalcQualityValue

//-----------------------------------------------------------------------------
std::vector<KHTTPHeader::Range> KHTTPHeader::GetRanges(KStringView sContent, std::uint64_t iResourceSize, bool bThrow)
//-----------------------------------------------------------------------------
{
	std::vector<Range> Ranges;

	// are there ranges?
	if (sContent.empty() || !iResourceSize)
	{
		return Ranges;
	}

	// ranges that are not valid, or that the resource cannot satisfy
	auto Refuse = [sContent, bThrow](KStringView sReason) -> std::vector<Range>
	{
		kDebug(1, "{}: {}", sReason, sContent);

		if (bThrow)
		{
			throw KHTTPError { KHTTPError::H4xx_RANGE_NOT_SATISFIABLE , kFormat("{}: {}", sReason, sContent) };
		}

		// the caller ignores the header
		return {};
	};

	auto iUnitEnd = sContent.find('=');

	if (iUnitEnd == KStringView::npos)
	{
		return Refuse("bad ranges");
	}

	auto sUnit = sContent.substr(0, iUnitEnd);
	sUnit.Trim();

	if (sUnit.ToLowerASCII() != "bytes")
	{
		// a range unit that is not understood has to be ignored (RFC 9110 14.2)
		kDebug(2, "unknown range unit: {}", sContent);
		return Ranges;
	}

	auto iResourceEnd   = iResourceSize - 1;
	bool bUnsatisfiable { false };

	for (auto sRange : sContent.substr(iUnitEnd + 1).Split(","))
	{
		sRange.Trim();

		if (sRange.empty())
		{
			// an empty list element is ignored (RFC 9110 5.6.1.2)
			continue;
		}

		auto iDash = sRange.find('-');

		if (iDash == KStringView::npos)
		{
			return Refuse("bad ranges");
		}

		auto sFirst = sRange.substr(0, iDash);
		auto sLast  = sRange.substr(iDash + 1);

		sFirst.Trim();
		sLast.Trim();

		uint64_t iStart { 0 };
		uint64_t iEnd   { 0 };

		// the positions are digits only (RFC 9110 14.1.2) - a value like "x" or "12abc"
		// is no position, and must not be read as the number that it starts with
		if (sFirst.empty())
		{
			// "bytes=-N": the last N bytes. Clamp the suffix length to the
			// resource *size* (not size-1) and offset from it, so that N >= size
			// returns the whole resource and N < size returns exactly N bytes
			// (using size-1 here returned N+1 bytes, off by one).
			if (!kFromDigits(iEnd, sLast))
			{
				return Refuse("bad ranges");
			}

			iEnd   = std::min(iResourceSize, iEnd);
			iStart = iResourceSize - iEnd;
			iEnd   = iResourceEnd;
		}
		else
		{
			if (!kFromDigits(iStart, sFirst))
			{
				return Refuse("bad ranges");
			}

			if (sLast.empty())
			{
				iEnd = iResourceEnd;
			}
			else
			{
				if (!kFromDigits(iEnd, sLast))
				{
					return Refuse("bad ranges");
				}

				if (iEnd < iStart)
				{
					return Refuse("start > end");
				}

				iEnd = std::min(iResourceEnd, iEnd);
			}
		}

		if (iStart > iEnd)
		{
			// This range starts behind the end of the resource, or asks for its last 0
			// bytes. Ranges with one range that can be satisfied can be satisfied
			// (RFC 9110 14.1.2), so go on.
			kDebug(2, "range cannot be satisfied: {}", sRange);
			bUnsatisfiable = true;
			continue;
		}

		// now check for overlaps - we don't allow them
		for (auto& RG : Ranges)
		{
			if (RG.GetStart() <= iEnd && iStart <= RG.GetEnd())
			{
				return Refuse("overlapping ranges");
			}
		}

		Ranges.emplace_back(iStart, iEnd);
	}

	if (Ranges.empty())
	{
		return Refuse(bUnsatisfiable ? "start > end" : "bad ranges");
	}

	return Ranges;

} // GetRanges

static_assert(std::is_nothrow_move_constructible<KHTTPHeader>::value,
			  "KHTTPHeader is intended to be nothrow move constructible, but is not!");

//-----------------------------------------------------------------------------
bool KHTTPHeaders::Counter::Add(KStringView sName, KStringView sValue) noexcept
//-----------------------------------------------------------------------------
{
	// RFC 9113 section 6.5.2 and RFC 9114 section 4.2.2 count each field
	// with 32 bytes of overhead
	m_iFieldLength  = sName.size() + sValue.size();
	m_iSectionSize += m_iFieldLength + 32;
	++m_iFieldCount;

	return Check();

} // Counter::Add

//-----------------------------------------------------------------------------
bool KHTTPHeaders::Counter::Extend(std::size_t iSize) noexcept
//-----------------------------------------------------------------------------
{
	m_iFieldLength += iSize;
	m_iSectionSize += iSize;

	return Check();

} // Counter::Extend

//-----------------------------------------------------------------------------
bool KHTTPHeaders::Counter::AddDropped(std::size_t iLength) noexcept
//-----------------------------------------------------------------------------
{
	m_iSectionSize += iLength + 32;

	return Check();

} // Counter::AddDropped

//-----------------------------------------------------------------------------
void KHTTPHeaders::Counter::clear() noexcept
//-----------------------------------------------------------------------------
{
	m_iFieldCount  = 0;
	m_iSectionSize = 0;
	m_iFieldLength = 0;
	m_iErrorSize   = 0;
	m_ParseError   = NoError;

} // Counter::clear

//-----------------------------------------------------------------------------
bool KHTTPHeaders::Counter::Check() noexcept
//-----------------------------------------------------------------------------
{
	if (m_Limits.iMaxFieldLength && m_iFieldLength > m_Limits.iMaxFieldLength)
	{
		return SetParseError(FieldTooLong, m_iFieldLength);
	}

	if (m_Limits.iMaxFieldCount && m_iFieldCount > m_Limits.iMaxFieldCount)
	{
		return SetParseError(TooManyFields, m_iFieldCount);
	}

	if (m_Limits.iMaxSectionSize && m_iSectionSize > m_Limits.iMaxSectionSize)
	{
		return SetParseError(SectionTooLarge, m_iSectionSize);
	}

	return true;

} // Counter::Check

//-----------------------------------------------------------------------------
bool KHTTPHeaders::Counter::SetParseError(ParseError Error, std::size_t iSize) noexcept
//-----------------------------------------------------------------------------
{
	// keep the first violation
	if (m_ParseError == NoError)
	{
		m_ParseError = Error;
		m_iErrorSize = iSize;
	}

	return false;

} // Counter::SetParseError

//-----------------------------------------------------------------------------
KString KHTTPHeaders::Counter::GetErrorText() const
//-----------------------------------------------------------------------------
{
	switch (m_ParseError)
	{
		// the counter only checks the three limits
		case NoError:
		case Incomplete:
		case StartLineTooLong:
		case TooManyInterimResponses:
		case Malformed:
			break;

		case FieldTooLong:
			return kFormat("HTTP header field too long: {} bytes, the limit is {}", m_iErrorSize, m_Limits.iMaxFieldLength);

		case TooManyFields:
			return kFormat("too many HTTP header fields: {}, the limit is {}", m_iErrorSize, m_Limits.iMaxFieldCount);

		case SectionTooLarge:
			return kFormat("HTTP header section too large: {} bytes, the limit is {}", m_iErrorSize, m_Limits.iMaxSectionSize);
	}

	return {};

} // Counter::GetErrorText

//-----------------------------------------------------------------------------
bool KHTTPHeaders::SetParseError(ParseError Error, KStringViewZ sError)
//-----------------------------------------------------------------------------
{
	m_ParseError = Error;
	return SetError(sError);

} // SetParseError

//-----------------------------------------------------------------------------
bool KHTTPHeaders::SetParseError(const Counter& Counter)
//-----------------------------------------------------------------------------
{
	return SetParseError(Counter.GetParseError(), Counter.GetErrorText());

} // SetParseError

namespace {

// the characters of an HTTP field name, a token as RFC 9110 section 5.6.2 defines it
constexpr KFindSetOfChars HTTPTokenChars("!#$%&'*+-.^_`|~0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz");

//-----------------------------------------------------------------------------
// returns true if sName is a valid field name: in strict mode an HTTP token, in
// lenient mode any visible ASCII characters, as RFC 5322 section 2.2 allows them
// for mail headers
bool IsValidFieldName(KStringView sName, bool bStrict)
//-----------------------------------------------------------------------------
{
	if (sName.empty())
	{
		return false;
	}

	if (bStrict)
	{
		return sName.find_first_not_of(HTTPTokenChars) == KStringView::npos;
	}

	return std::all_of(sName.begin(), sName.end(), [](char ch)
	{
		auto iChar = static_cast<unsigned char>(ch);
		return iChar > 0x20 && iChar < 0x7f;
	});

} // IsValidFieldName

} // end of anonymous namespace

//-----------------------------------------------------------------------------
bool KHTTPHeaders::Parse(KInStream& Stream, const Limits& Limits, bool bStrict)
//-----------------------------------------------------------------------------
{
	// In strict mode (HTTP requests) every line that is no valid field fails the
	// parse. In lenient mode (HTTP responses, MIME and mail headers) such lines are
	// dropped, and a continuation line is appended to the value of the previous
	// field, separated by a single space - SMTP and MIME still use them.
	// We do not care for line endings and will canonify them on serialization.

	if (!Headers.empty())
	{
		clear();
	}

	ClearParseError();

	// make sure we detect an empty header
	Stream.SetReaderRightTrim("\r\n");

	KString sLine;
	KHeaderMap::iterator last = Headers.end();
	Counter Count(Limits);

	// the limit plus CR and LF: a line of exactly the limit is read to its end,
	// and a longer line is read with more than the limit. ReadLine() counts the
	// line end - with only one byte more, the LF of a line of the limit would
	// stay in the stream and end the header block early.
	const auto iMaxRead = Limits.iMaxFieldLength ? Limits.iMaxFieldLength + 2 : npos;

	while (Stream.ReadLine(sLine, iMaxRead))
	{
		if (sLine.empty())
		{
			// end of header
			return true;
		}
		else if (Limits.iMaxFieldLength && sLine.size() > Limits.iMaxFieldLength)
		{
			// the line was not read to its end, so its full length is not known
			return SetParseError(FieldTooLong, kFormat("HTTP header line longer than {} bytes", Limits.iMaxFieldLength));
		}

		if (KASCII::kIsSpace(sLine.front()))
		{
			if (bStrict)
			{
				// RFC 9112 sections 2.2 and 5.2 permit a server to reject both - a
				// proxy in front may have read such a line differently than we do,
				// and diverging views of a request open a request smuggling desync
				return SetParseError(Malformed, (last == Headers.end())
				                                ? "whitespace before the first header field"
				                                : "obsolete line folding in header");
			}

			if (last != Headers.end())
			{
				// continuation line, append trimmed line to last header, insert a space
				auto iLineLength = sLine.size();
				kTrim(sLine);
				if (!sLine.empty())
				{
					if (!Count.Extend(1 + sLine.size()))
					{
						return SetParseError(Count);
					}
					kDebug(2, "continuation header: {}", sLine);
					last->second += ' ';
					last->second += sLine;
				}
				else if (!Count.AddDropped(iLineLength))
				{
					// a line of only whitespace adds nothing, but counts toward the section
					return SetParseError(Count);
				}
			}
			else if (!Count.AddDropped(sLine.size()))
			{
				// whitespace before the first field, the line is dropped but counts
				// toward the section
				return SetParseError(Count);
			}
			continue;
		}

		auto pos = sLine.find(':');

		if (pos == npos)
		{
			if (bStrict)
			{
				return SetParseError(Malformed, "header line without colon");
			}

			kDebug(2, "dropping invalid header: {}", sLine);

			if (!Count.AddDropped(sLine.size()))
			{
				return SetParseError(Count);
			}
			continue;
		}

		if (bStrict && pos > 0 && KASCII::kIsSpace(sLine[pos - 1]))
		{
			// "Content-Length : 5" - a proxy may have dropped this header as invalid,
			// while we would frame the message with it (request smuggling)
			return SetParseError(Malformed, "whitespace between header name and colon");
		}

		KStringView sKey(sLine.ToView(0, pos));
		KStringView sValue(sLine.ToView(pos + 1, npos));
		kTrimRight(sKey);
		kTrim(sValue);

		if (!IsValidFieldName(sKey, bStrict))
		{
			if (bStrict)
			{
				return SetParseError(Malformed, "invalid header field name");
			}

			kDebug(2, "dropping header with invalid name: {}", sLine);

			if (!Count.AddDropped(sLine.size()))
			{
				return SetParseError(Count);
			}
			continue;
		}

		// store
		if (!Count.Add(sKey, sValue))
		{
			return SetParseError(Count);
		}

		// reject duplicate Content-Length with different values (RFC 7230 §3.3.3)
		if (KHTTPHeader::Parse(sKey) == KHTTPHeader::CONTENT_LENGTH)
		{
			const auto& sExisting = Headers.Get(KHTTPHeader::CONTENT_LENGTH);

			if (!sExisting.empty() && sExisting != sValue)
			{
				return SetParseError(Malformed, kFormat("duplicate Content-Length with conflicting values: {} vs {}", sExisting, sValue));
			}
		}

		kDebug(2, "{}: {}", sKey, sValue);
		last = Headers.Add(sKey, sValue);
	}

	return SetParseError(Incomplete, "HTTP header did not end with empty line");

} // Parse


//-----------------------------------------------------------------------------
bool KHTTPHeaders::Serialize(KOutStream& Stream, LineBreakAction OnLineBreak) const
//-----------------------------------------------------------------------------
{
	for (const auto& iter : Headers)
	{
		KStringViewZ sName = iter.first.Serialize();

		// a LF in the value ends the header line early and lets the remainder
		// pass as further headers (request or response splitting), a bare CR does
		// the same with older recipients - such a header is never sent. Names are
		// not checked, they come from code.
		if (DEKAF2_UNLIKELY(HasLineBreak(iter.second)))
		{
			switch (OnLineBreak)
			{
				case DropHeader:
					kDebug (1, "dropping header '{}' - value contains CR or LF", sName);
					continue;

				case ReturnError:
					return SetError(kFormat("header '{}' contains CR or LF", sName), EINVAL);
			}
		}

		kDebug (2, "{}: {}", sName, iter.second);
		if (   !Stream.Write(sName)
			|| !Stream.Write(": ")
			|| !Stream.WriteLine(iter.second))
		{
			return SetError("Cannot write headers");
		}
	}

	if (!Stream.WriteLine() ) // blank line indicates end of headers
	{
		return SetError("Cannot write headers");
	}

	return true;

} // Serialize

//-----------------------------------------------------------------------------
std::streamsize KHTTPHeaders::ParseContentLength(KStringView sValue) noexcept
//-----------------------------------------------------------------------------
{
	// RFC 7230 3.3.2: Content-Length = 1*DIGIT. Parse strictly - reject a sign,
	// whitespace, trailing garbage and any value that would not fit into a
	// signed std::streamsize (which would otherwise wrap and, being > 0 or < 0,
	// mislead the body framing / smuggling checks). This is intentionally
	// stricter than KStringView::UInt64().

	std::streamsize iSize { 0 };

	if (!kFromDigits(iSize, sValue))
	{
		return -1;
	}

	return iSize;

} // ParseContentLength

//-----------------------------------------------------------------------------
std::streamsize KHTTPHeaders::ContentLength() const
//-----------------------------------------------------------------------------
{
	return ParseContentLength(Headers.Get(KHTTPHeader::CONTENT_LENGTH));

} // ContentLength

//-----------------------------------------------------------------------------
bool KHTTPHeaders::HasContent(KHTTPMethod Method) const
//-----------------------------------------------------------------------------
{
	auto iSize = ContentLength();

	if (iSize < 0)
	{
		if (Headers.Get(KHTTPHeader::TRANSFER_ENCODING).ToLowerASCII() == "chunked")
		{
			return true;
		}

		// HTTP/1.0 without Content-Length: allow body-until-EOF for methods
		// that may carry a body (needed for file-based test input
		// that omits Content-Length)
		if (GetHTTPVersion() == KHTTPVersion::http10)
		{
			return Method != KHTTPMethod::GET
			    && Method != KHTTPMethod::HEAD
			    && Method != KHTTPMethod::OPTIONS
			    && Method != KHTTPMethod::TRACE
			    && Method != KHTTPMethod::CONNECT;
		}

		// HTTP/1.1+: no Content-Length and no chunked means no body
		return false;
	}
	else
	{
		return iSize > 0;
	}

} // HasContent

//-----------------------------------------------------------------------------
void KHTTPHeaders::clear()
//-----------------------------------------------------------------------------
{
	Headers.clear();
	m_HTTPVersion.clear();
	m_sCharset.clear();
	m_sContentType.clear();
	m_ParseError = NoError;
	ClearError();

} // clear

//-----------------------------------------------------------------------------
void KHTTPHeaders::SplitContentType() const
//-----------------------------------------------------------------------------
{
	KStringView sHeader = Headers.Get(KHTTPHeader::CONTENT_TYPE);

	if (!sHeader.empty())
	{
		kTrimLeft(sHeader);
		
		auto pos = sHeader.find(';');

		if (pos == KStringView::npos)
		{
			kTrimRight(sHeader);
			m_sContentType = sHeader;
		}
		else
		{
			KStringView sCtype = sHeader.substr(0, pos);
			kTrimRight(sCtype);
			m_sContentType = sCtype;

			sHeader.remove_prefix(pos + 1);
			pos = sHeader.find("charset=");
			if (pos != KStringView::npos)
			{
				sHeader.remove_prefix(pos + 8);
				kTrimLeft(sHeader);
				kTrimRight(sHeader);
				m_sCharset = sHeader;
				// charsets come in upper and lower case variations
				m_sCharset.MakeLower();
			}
		}
	}

} // SplitContentType

//-----------------------------------------------------------------------------
const KMIME& KHTTPHeaders::ContentType() const
//-----------------------------------------------------------------------------
{
	if (m_sContentType.empty())
	{
		SplitContentType();
	}
	return m_sContentType;

} // ContentType

//-----------------------------------------------------------------------------
const KString& KHTTPHeaders::Charset() const
//-----------------------------------------------------------------------------
{
	if (m_sCharset.empty())
	{
		SplitContentType();
	}
	return m_sCharset;

} // Charset

//-----------------------------------------------------------------------------
bool KHTTPHeaders::HasKeepAlive() const
//-----------------------------------------------------------------------------
{
	auto sValue = Headers.Get(KHTTPHeader::CONNECTION).ToLowerASCII();

	// the CONNECTION header may have multiple values like "keep-alive, upgrade"
	auto Values = sValue.Split();

	if (GetHTTPVersion() == KHTTPVersion::http10)
	{
		// close is default with HTTP < 1.1 - but we allow the client to override
		return kStrIn("keep-alive", Values);
	}
	else
	{
		// keepalive is default with HTTP/1.1 and HTTP/2
		return !kStrIn("close", Values);
	}

} // HasKeepAlive

//-----------------------------------------------------------------------------
std::vector<KHTTPHeader::Range> KHTTPHeaders::GetRanges(uint64_t iResourceSize) const
//-----------------------------------------------------------------------------
{
	return KHTTPHeader::GetRanges(Headers.Get(KHTTPHeader::RANGE), iResourceSize);

} // GetRanges

//-----------------------------------------------------------------------------
std::vector<KHTTPHeader::Range> KHTTPHeaders::GetRequestedRanges(uint64_t iResourceSize, KUnixTime tLastModified, KStringView sETag) const
//-----------------------------------------------------------------------------
{
	// a malformed or unsatisfiable Range header is a 416, not a partial response
	auto Ranges = KHTTPHeader::GetRanges(Headers.Get(KHTTPHeader::RANGE), iResourceSize, true);

	if (Ranges.empty())
	{
		return Ranges;
	}

	// With an If-Range header the ranges count only if the client has the current
	// version of the resource, else the response is the whole resource.
	const auto& sIfRange = Headers.Get(KHTTPHeader::IF_RANGE);

	if (sIfRange.empty())
	{
		return Ranges;
	}

	if (sIfRange.starts_with('"') || sIfRange.starts_with("W/"))
	{
		// An entity tag: it has to be the one of the response, and a weak one never
		// matches here (RFC 9110 13.1.5).
		if (sIfRange.starts_with('"') && sIfRange == sETag)
		{
			return Ranges;
		}
	}
	else
	{
		// a time: the resource is not newer
		auto tIfRange = kParseHTTPTimestamp(sIfRange);

		if (tIfRange.ok() && tLastModified.ok() && tLastModified <= tIfRange)
		{
			return Ranges;
		}
	}

	kDebug(2, "If-Range does not match, sending the whole resource: {}", sIfRange);

	return {};

} // GetRequestedRanges

//-----------------------------------------------------------------------------
void KHTTPHeaders::AddVary(const KHTTPHeader& Header)
//-----------------------------------------------------------------------------
{
	auto Varies = Headers.equal_range(KHTTPHeader::VARY);

	// Vary is a list, which may be spread over multiple header lines
	for (auto it = Varies.first; it != Varies.second; ++it)
	{
		for (auto sField : it->second.Split(","))
		{
			if (sField == "*" || Header == sField)
			{
				return;
			}
		}
	}

	Headers.Add(KHTTPHeader::VARY, Header.Serialize());

} // AddVary

//-----------------------------------------------------------------------------
KHTTPHeaders::BasicAuthParms KHTTPHeaders::GetBasicAuthParms() const
//-----------------------------------------------------------------------------
{
	return DecodeBasicAuthFromString(Headers.Get(KHTTPHeader::AUTHORIZATION));

} // GetBasicAuthParms

//-----------------------------------------------------------------------------
KHTTPHeaders::BasicAuthParms KHTTPHeaders::DecodeBasicAuthFromString(KStringView sInput)
//-----------------------------------------------------------------------------
{
	BasicAuthParms Parms;

	if (sInput.starts_with("Basic "))
	{
		auto sDecoded = KBase64::Decode(sInput.Mid(6));
		auto iPos = sDecoded.find(':');
		if (iPos != KString::npos)
		{
			Parms.sUsername = sDecoded.Left(iPos);
			Parms.sPassword = sDecoded.Mid(iPos+1);
		}
	}

	return Parms;

} // DecodeBasicAuthFromString


//-----------------------------------------------------------------------------
KString KHTTPTrustedRemoteEndpoint::GetConcatenatedHeaders(
	const KHTTPHeader&              HeaderName,
	const KHTTPHeaders::KHeaderMap& Headers
) noexcept
//-----------------------------------------------------------------------------
{
	KString sForwarded;

	auto ForwardHeaders = Headers.equal_range(HeaderName);

	// concatenate all found forwarded headers
	for (auto it = ForwardHeaders.first; it != ForwardHeaders.second; ++it)
	{
		KStringView sHeader = it->second;
		// removing the spaces here is not a security check,
		// it only helps to avoid tripping on empty headers.
		// we will check for empty comma sequences below
		sHeader.Trim(detail::kASCIISpacesSet);

		if (!sHeader.empty())
		{
			if (!sForwarded.empty())
			{
				sForwarded += ',';
			}

			sForwarded += sHeader.ToLowerASCII();
		}
	}

	return sForwarded;

} // KHTTPTrustedRemoteEndpoint::GetConcatenatedHeaders

//-----------------------------------------------------------------------------
uint16_t KHTTPTrustedRemoteEndpoint::GetAndRemovePortnumber(KStringView& sAddress) noexcept
//-----------------------------------------------------------------------------
{
	// 192.168.1.1       -> 0
	// 192.168.1.1:12345 -> 12345
	// [1234:5678:90ab:cdef:0123:4567:89ab:cdef]       -> 0
	// [1234:5678:90ab:cdef:0123:4567:89ab:cdef]:12345 -> 12345
	// 1234:5678:90ab:cdef:0123:4567:89ab:1234         -> 0
	// the [] for an IPv6 address with a port is required: without them the
	// last group of the address could not be told from a port
	uint16_t iPortnumber { 0 };
	uint16_t iFactor     { 1 };

	for (auto i = sAddress.size(); i-- > 0;)
	{
		auto ch = sAddress[i];

		if (ch == ']' || ch == ':')
		{
			if (ch == ':' && i > 0 && sAddress[i-1] != ']' && sAddress.Left(i).contains(':'))
			{
				// an IPv6 address without brackets - these digits are its last group
				return 0;
			}

			auto iDelete = sAddress.size() - i;

			if (iDelete > 1)
			{
				sAddress.remove_suffix(iDelete);
			}

			return iPortnumber;
		}
		else if (ch == '.')
		{
			// this was the last byte of an IPv4
			return 0;
		}
		else if (!KASCII::kIsDigit(ch))
		{
			return 0;
		}
		else
		{
			if (sAddress.size() - i > 5)
			{
				return 0;
			}
			iPortnumber += (ch - '0') * iFactor;
			iFactor *= 10;
		}
	}

	return 0;

} // KHTTPTrustedRemoteEndpoint::GetAndRemovePortnumber

//-----------------------------------------------------------------------------
bool KHTTPTrustedRemoteEndpoint::IsTrustedProxy(const KIPAddress& IP, uint16_t iAddresses) const noexcept
//-----------------------------------------------------------------------------
{
	if (m_TrustedProxies && !m_TrustedProxies->empty())
	{
		// check if this IP is in our trusted proxy list
		for (const auto& Proxy : *m_TrustedProxies)
		{
			// the trusted proxy IP address may be a network like 10.12.1.0/24
			if (Proxy.Contains(IP))
			{
				kDebug(3, "IP {} in trusted proxies: {}", IP, Proxy);
				return true;
			}
		}

		kDebug(3, "IP {} not in trusted proxies", IP);
		return false;
	}

	return m_iTrustedProxyCount > iAddresses;

} // KHTTPTrustedRemoteEndpoint::IsTrustedProxy

//-----------------------------------------------------------------------------
bool KHTTPTrustedRemoteEndpoint::Analyze(const KHTTPHeaders::KHeaderMap& Headers) noexcept
//-----------------------------------------------------------------------------
{
	kDebug(3, "direct endpoint: {}", m_DirectEndpoint);

	KIPError   ec;
	KIPAddress RemoteIP (m_DirectEndpoint.Domain.Serialize(), ec);

	if (ec)
	{
		kDebug(1, "invalid IP of direct endpoint: {}", m_DirectEndpoint);
		return false;
	}

	// may be 0
	uint16_t iRemotePort = m_DirectEndpoint.Port;
	uint16_t iCount { 0 };

	// check if we trust our direct neighbour, else don't even
	// start to inspect the forwarded headers
	if (IsTrustedProxy(RemoteIP, iCount))
	{
		// first check for Forwarded: headers - they override the x-forwarded- family
		auto sForwarded = GetConcatenatedHeaders(KHTTPHeader::FORWARDED, Headers);

		if (!sForwarded.empty())
		{
			kDebug(3, "got {} header: {}", KHTTPHeader::FORWARDED, sForwarded);
			// for=12.34.56.78, for="[2001:db8:cafe::17]:12345", for=23.45.67.89:12345;secret=egah2CGj55fSJFs, for=10.1.2.3
			// there's also proto=, by=, host=
			auto Forwards = sForwarded.Split();

#if DEKAF2_HTTP_HEADER_VIEW_PIPELINE
			for (const auto& sForward : Forwards | std::views::reverse)
#else
			BOOST_REVERSE_FOREACH (const auto& sForward, Forwards)
#endif
			{
				if (sForward.empty())
				{
					// this string is empty.. abort here
					kDebug(3, "empty fragment");
					break;
				}
				else if (sForward.size() > 255)
				{
					// this string is way too long..
					kDebug(3, "fragment too long: {}", sForward.size());
					break;
				}

				constexpr KFindSetOfChars BySemicolon(";");

				const auto Parts = sForward.Split<KMap<KStringView,KStringView>>(BySemicolon, "=");

				// now search for the for=
				auto sFor = Parts["for"];

				if (sFor.empty())
				{
					// no for= part - abort here
					break;
				}

				if (sFor.remove_prefix('"') && !sFor.remove_suffix('"'))
				{
					// bad double quoting - no trailing quote for lead
					break;
				}

				// we may have a :port here as well, see https://www.rfc-editor.org/rfc/rfc7239#section-6
				auto iPort = GetAndRemovePortnumber(sFor);

				KIPError ec;
				KIPAddress IP(sFor, ec);

				if (ec)
				{
					// invalid IP address
					kDebug(2, "{}: {}", sFor, ec.what());
					break;
				}

				kDebug(3, "accept fragment IP: {}", IP);

				// we accept this tuple as valid
				++iCount;
				// save last IP as remote IP
				RemoteIP      = std::move(IP);
				// save last port as remote port
				iRemotePort   = iPort;
				// check if we have 'by' - it may have quotes and a :port, as 'for' has
				auto sBy = Parts["by"];

				if (sBy.remove_prefix('"'))
				{
					sBy.remove_suffix('"');
				}

				GetAndRemovePortnumber(sBy);
				m_RemoteProxy = KIPAddress(sBy, ec);
				// check if we have 'host'
				m_RemoteHost  = url::KDomain(Parts["host"]);
				// check if we have 'proto'
				m_RemoteProto = url::KProtocol(Parts["proto"]);

				kDebug(3, "by={}, host={}, proto={}", m_RemoteProxy, m_RemoteHost, m_RemoteProto.getProtocolName());

				// check if we would trust this last IP as our proxy
				if (!IsTrustedProxy(RemoteIP, iCount))
				{
					break;
				}
			}
		}
		// only inspect x-forwarded-for if there were no forwarded headers,
		// regardless of being trusted or valid
		else
		{
			// now check for x-forwarded-for: headers
			sForwarded = GetConcatenatedHeaders(KHTTPHeader::X_FORWARDED_FOR, Headers);

			if (sForwarded.empty())
			{
				// now check for x-proxyuser-ip: headers
				sForwarded = GetConcatenatedHeaders("x-proxyuser-ip", Headers);
			}

			if (!sForwarded.empty())
			{
				kDebug(3, "got {} header: {}", KHTTPHeader::X_FORWARDED_FOR, sForwarded);

				// x-forwarded-for: 12.34.56.78, 2001:db8:cafe::17,23.45.67.89,10.1.2.3
				auto Forwards = sForwarded.Split();

#if DEKAF2_HTTP_HEADER_VIEW_PIPELINE
				for (const auto& sForward : Forwards | std::views::reverse)
#else
				BOOST_REVERSE_FOREACH (const auto& sForward, Forwards)
#endif
				{
					if (sForward.empty())
					{
						// this string is empty.. abort here
						kDebug(3, "empty fragment");
						break;
					}
					else if (sForward.size() > 255)
					{
						// this string is way too long..
						kDebug(3, "fragment too long: {}", sForward.size());
						break;
					}

					// some proxies add a :port to the address
					KStringView sAddress = sForward;
					GetAndRemovePortnumber(sAddress);

					KIPError ec;
					KIPAddress IP(sAddress, ec);

					if (ec)
					{
						// invalid IP address
						kDebug(2, "{}: {}", sForward, ec.what());
						break;
					}

					kDebug(3, "accept fragment IP: {}", IP);

					// we accept this tuple as valid
					++iCount;
					// save last IP as remote IP
					RemoteIP    = std::move(IP);
					// delete the remote port, it is no more valid nor passed on by x-forwarded-for
					iRemotePort = 0;

					// shall we trust the x-forwarded-proto/x-forwarded-host headers?
					// we only take them for real if the direct forwarder was a trusted proxy
					// (which means we would assume it to remove invalid
					// x-forwarded-proto/x-forwarded-host headers)
					if (iCount == 1)
					{
						// we concatenate same headers to trigger a failure if more than one header is present
						m_RemoteProto = url::KProtocol(GetConcatenatedHeaders(KHTTPHeader::X_FORWARDED_PROTO, Headers));
						kDebug(3, "{}: {}", KHTTPHeader::X_FORWARDED_PROTO, m_RemoteProto.getProtocolName());
						m_RemoteHost  = url::KDomain  (GetConcatenatedHeaders(KHTTPHeader::X_FORWARDED_HOST , Headers));
						kDebug(3, "{}: {}", KHTTPHeader::X_FORWARDED_HOST, m_RemoteHost);
					}

					// check if we would trust this last IP as our proxy
					if (!IsTrustedProxy(RemoteIP, iCount))
					{
						break;
					}
				}
			}
		}
	}

	if (RemoteIP.Is6() && RemoteIP.IsConvertibleTo4())
	{
		auto sOld = RemoteIP.ToString();
		RemoteIP = RemoteIP.To4();
		kDebug(3, "converting remote IP from mapped IP {} to full IPv4 IP {}", sOld, RemoteIP);
	}

	// build the remote endpoint from IP and port
	m_RemoteEndpoint = KTCPEndPoint(RemoteIP, iRemotePort);

	if (kWouldLog(2))
	{
		kDebug(2, "remote endpoint: {}", m_RemoteEndpoint);

		if (m_RemoteProto != url::KProtocol::UNDEFINED)
		{
			kDebug(2, "remote protocol: {}", m_RemoteProto.getProtocolName());
		}

		if (!m_RemoteHost.empty())
		{
			kDebug(2, "original host  : {}", m_RemoteHost);
		}

		if (m_RemoteProxy.IsValid())
		{
			kDebug(2, "remote proxy   : {}", m_RemoteProxy);
		}
	}

	return true;

} // KHTTPTrustedRemoteEndpoint::Analyze

//-----------------------------------------------------------------------------
void KHTTPTrustedRemoteEndpoint::clear() noexcept
//-----------------------------------------------------------------------------
{
	m_RemoteEndpoint.clear();
	m_RemoteProto.clear();
	m_RemoteHost.clear();
	m_RemoteProxy.clear();

} // KHTTPTrustedRemoteEndpoint::clear

#ifdef DEKAF2_REPEAT_CONSTEXPR_VARIABLE
constexpr KHTTPHeaders::Limits KHTTPHeaders::DefaultRequestLimits;
constexpr KHTTPHeaders::Limits KHTTPHeaders::DefaultResponseLimits;
#endif

DEKAF2_NAMESPACE_END
