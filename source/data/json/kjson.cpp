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

#include <dekaf2/data/json/kjson.h>
#include <dekaf2/core/logging/klog.h>
#include <dekaf2/data/sql/krow.h>
#include <dekaf2/core/strings/kutf.h>
#include <dekaf2/core/types/kctype.h>
#include <dekaf2/core/types/kbit.h>
#include <dekaf2/core/strings/kstringutils.h>
#include <dekaf2/io/readwrite/kreader.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#ifndef DEKAF2_WRAPPED_KJSON
	#include <dekaf2/core/types/kscopeguard.h>
#endif

DEKAF2_NAMESPACE_BEGIN

namespace kjson {

namespace {

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// the DOM builder of the json library, wrapped to stop at MaxParseDepth
class KDepthLimitedDOMBuilder
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{

//------
public:
//------

	// the input adapter type only serves the lexer pointer used for diagnostic
	// positions, which stays unset here
	using DOMBuilder = nlohmann::detail::json_sax_dom_parser<LJSON, nlohmann::detail::input_stream_adapter>;

	KDepthLimitedDOMBuilder(LJSON& json) : m_DOM(json, /*allow_exceptions=*/true) {}

	bool null()                                                          { return m_DOM.null();                                 }
	bool boolean(bool bValue)                                            { return m_DOM.boolean(bValue);                        }
	bool number_integer(LJSON::number_integer_t iValue)                  { return m_DOM.number_integer(iValue);                 }
	bool number_unsigned(LJSON::number_unsigned_t iValue)                { return m_DOM.number_unsigned(iValue);                }
	bool number_float(LJSON::number_float_t fValue, const LJSON::string_t& sValue) { return m_DOM.number_float(fValue, sValue); }
	bool string(LJSON::string_t& sValue)                                 { return m_DOM.string(sValue);                         }
	bool binary(LJSON::binary_t& Value)                                  { return m_DOM.binary(Value);                          }
	bool key(LJSON::string_t& sKey)                                      { return m_DOM.key(sKey);                              }
	bool start_object(std::size_t iElements)                             { return Descend() && m_DOM.start_object(iElements);   }
	bool end_object()                                                    { --m_iDepth; return m_DOM.end_object();               }
	bool start_array(std::size_t iElements)                              { return Descend() && m_DOM.start_array(iElements);    }
	bool end_array()                                                     { --m_iDepth; return m_DOM.end_array();                }

	template<class Exception>
	bool parse_error(std::size_t iPosition, const std::string& sLastToken, const Exception& ex)
	{
		return m_DOM.parse_error(iPosition, sLastToken, ex);
	}

	/// did parsing stop because the nesting exceeded MaxParseDepth?
	bool TooDeep() const { return m_bTooDeep; }

//------
private:
//------

	bool Descend()
	{
		if (++m_iDepth > MaxParseDepth)
		{
			m_bTooDeep = true;
			return false;
		}
		return true;
	}

	DOMBuilder  m_DOM;
	std::size_t m_iDepth   { 0 };
	bool        m_bTooDeep { false };

}; // KDepthLimitedDOMBuilder

//-----------------------------------------------------------------------------
/// the parse error for a document nested deeper than MaxParseDepth
LJSON::parse_error TooDeepError()
//-----------------------------------------------------------------------------
{
	return LJSON::parse_error::create(101, std::size_t(0),
	                                  kFormat("nesting depth exceeds {}", MaxParseDepth).str(),
	                                  static_cast<const LJSON*>(nullptr));

} // TooDeepError

//-----------------------------------------------------------------------------
/// Returns the position of the first character in [it, ie) that a JSON string
/// does not hold as it is: the quote, the backslash and the control characters
/// below 0x20, and with bNonASCII also the characters above 0x7f
template<class Iterator>
Iterator FindStringSpecial(Iterator it, Iterator ie, bool bNonASCII)
//-----------------------------------------------------------------------------
{
	constexpr uint64_t iOnes  = 0x0101010101010101ull;
	constexpr uint64_t iHighs = 0x8080808080808080ull;

	// eight characters per step, each test sets the high bit of the bytes that match
	while (ie - it >= 8)
	{
		uint64_t iBlock;
		std::memcpy(&iBlock, &*it, sizeof(iBlock));
		// the first character of the block is the lowest byte
		kToLittleEndian(iBlock);

		auto iQuote     = iBlock ^ (iOnes * '"');
		auto iBackslash = iBlock ^ (iOnes * '\\');
		// a byte below 0x20 borrows when 0x20 is subtracted, a zero byte when 1 is
		auto iFound     = ((iBlock     - iOnes * 0x20) & ~iBlock    )
		                | ((iQuote     - iOnes       ) & ~iQuote    )
		                | ((iBackslash - iOnes       ) & ~iBackslash);

		if (bNonASCII)
		{
			iFound |= iBlock;
		}

		iFound &= iHighs;

		if (iFound)
		{
			// a borrow reaches the bytes above a match only, the lowest match is exact
			return it + kBitCountRightZero(iFound) / 8;
		}

		it += 8;
	}

	for (; it != ie; ++it)
	{
		auto ch = static_cast<uint8_t>(*it);

		if (ch < 0x20 || ch == '"' || ch == '\\' || (bNonASCII && ch >= 0x80))
		{
			break;
		}
	}

	return it;

} // FindStringSpecial

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// Collects output in an array and appends it to a string in blocks. Appending
/// each short piece on its own costs a call into the string per piece
class KAppendBuffer
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{

//------
public:
//------

	using Array    = std::array<char, 1024>;
	using iterator = Array::iterator;

	KAppendBuffer(KStringRef& sAppendTo)
	: m_sAppendTo(sAppendTo)
	{
		// not in the initializer list: gcc reports there a use of the array,
		// which has no initializer
		m_it = m_Buffer.begin();
	}

	// m_it points into the own array
	KAppendBuffer(const KAppendBuffer&) = delete;
	KAppendBuffer& operator=(const KAppendBuffer&) = delete;

	//-----------------------------------------------------------------------------
	/// Appends the collected output to the string
	void Flush()
	//-----------------------------------------------------------------------------
	{
		m_sAppendTo.append(m_Buffer.begin(), m_it);
		m_it = m_Buffer.begin();
	}

	//-----------------------------------------------------------------------------
	void push_back(char ch)
	//-----------------------------------------------------------------------------
	{
		if (m_it == m_Buffer.end())
		{
			Flush();
		}

		*m_it++ = ch;
	}

	//-----------------------------------------------------------------------------
	template<class Iterator>
	void append(Iterator it, Iterator ie)
	//-----------------------------------------------------------------------------
	{
		auto iSize = static_cast<std::size_t>(ie - it);

		if (iSize > static_cast<std::size_t>(m_Buffer.end() - m_it))
		{
			Flush();

			if (iSize > m_Buffer.size() / 2)
			{
				// a long run does not pass through the array
				m_sAppendTo.append(it, ie);
				return;
			}
		}

		m_it = std::copy(it, ie, m_it);
	}

	//-----------------------------------------------------------------------------
	void append(KStringView sText)
	//-----------------------------------------------------------------------------
	{
		append(sText.begin(), sText.end());
	}

	//-----------------------------------------------------------------------------
	/// Makes room for iSize characters in the array
	/// @return the start of the room. Advance() takes what was written to it
	iterator Reserve(std::size_t iSize)
	//-----------------------------------------------------------------------------
	{
		if (iSize > static_cast<std::size_t>(m_Buffer.end() - m_it))
		{
			Flush();
		}

		return m_it;
	}

	//-----------------------------------------------------------------------------
	/// Takes the characters in front of it as output, after Reserve()
	void Advance(iterator it)
	//-----------------------------------------------------------------------------
	{
		m_it = it;
	}

//------
private:
//------

	KStringRef& m_sAppendTo;
	Array       m_Buffer;
	iterator    m_it;

}; // KAppendBuffer

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// Serializes a json value into a string, with the output of LJSON::dump()
/// without ensure_ascii. A string that is no UTF-8 and a binary value are left
/// to the serializer of the json library
class KTreeSerializer
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{

//------
public:
//------

	/// @param sOut the string to append to
	/// @param iIndent the count of indent characters per level, negative for output in one line
	/// @param chIndent the indent character
	KTreeSerializer(KStringRef& sOut, int iIndent, char chIndent)
	: m_Out(sOut)
	, m_iIndentStep(iIndent < 0 ? 0 : static_cast<std::size_t>(iIndent))
	, m_chIndent(chIndent)
	, m_bPretty(iIndent >= 0)
	{
	}

	//-----------------------------------------------------------------------------
	/// @return false if json has a value that is left to the json library, the
	/// string then holds a part of the output
	bool Serialize(const LJSON& json)
	//-----------------------------------------------------------------------------
	{
		if (!Value(json, 0))
		{
			return false;
		}

		m_Out.Flush();

		return true;
	}

//------
private:
//------

	// the json library fills an indent above this size with spaces, whatever the indent character
	static constexpr std::size_t MaxIndent = 512;

	//-----------------------------------------------------------------------------
	/// Starts a new line with iIndent indent characters when pretty printing
	void NewLine(std::size_t iIndent)
	//-----------------------------------------------------------------------------
	{
		if (m_bPretty)
		{
			m_Out.push_back('\n');

			for (; iIndent > 0; --iIndent)
			{
				m_Out.push_back(m_chIndent);
			}
		}
	}

	//-----------------------------------------------------------------------------
	void Escaped(char ch)
	//-----------------------------------------------------------------------------
	{
		char chEscape;

		switch (ch)
		{
			case '\b': chEscape = 'b';  break;
			case '\t': chEscape = 't';  break;
			case '\n': chEscape = 'n';  break;
			case '\f': chEscape = 'f';  break;
			case '\r': chEscape = 'r';  break;
			case '"' : chEscape = '"';  break;
			case '\\': chEscape = '\\'; break;
			default  : chEscape = 'u';  break;
		}

		m_Out.push_back('\\');
		m_Out.push_back(chEscape);

		if (chEscape == 'u')
		{
			// the other control characters, in lower case hex digits
			constexpr KStringView sHex { "0123456789abcdef" };
			m_Out.push_back('0');
			m_Out.push_back('0');
			m_Out.push_back(sHex[(static_cast<uint8_t>(ch) >> 4) & 0x0f]);
			m_Out.push_back(sHex[ static_cast<uint8_t>(ch)       & 0x0f]);
		}
	}

	//-----------------------------------------------------------------------------
	/// @return false if sString is no UTF-8
	bool String(const LJSON::string_t& sString)
	//-----------------------------------------------------------------------------
	{
		m_Out.push_back('"');

		auto it        = sString.begin();
		auto ie        = sString.end();
		bool bNonASCII = true;

		for (;;)
		{
			auto itSpecial = FindStringSpecial(it, ie, bNonASCII);

			m_Out.append(it, itSpecial);
			it = itSpecial;

			if (it == ie)
			{
				break;
			}

			if (static_cast<uint8_t>(*it) >= 0x80)
			{
				// the first character above ASCII: check the rest of the string once
				if (!kutf::Valid(it, ie))
				{
					return false;
				}

				bNonASCII = false;
			}
			else
			{
				Escaped(*it++);
			}
		}

		m_Out.push_back('"');

		return true;
	}

	//-----------------------------------------------------------------------------
	void Unsigned(uint64_t iValue, bool bNegative)
	//-----------------------------------------------------------------------------
	{
		// The digits are written from the end of the room towards its start, and
		// then moved to the start. The room is larger than the 20 digits and the
		// sign of the longest number, so the digits never start at their target
		constexpr std::size_t iRoom = 32;

		auto itOut = m_Out.Reserve(iRoom);
		auto ie    = itOut + iRoom;
		auto it    = DEKAF2_PREFIX detail::kWriteDecimalDigits(iValue, ie);

		if (bNegative)
		{
			*--it = '-';
		}

		m_Out.Advance(std::copy(it, ie, itOut));
	}

	//-----------------------------------------------------------------------------
	void Float(LJSON::number_float_t fValue)
	//-----------------------------------------------------------------------------
	{
		if (!std::isfinite(fValue))
		{
			m_Out.append("null");
			return;
		}

		// The conversion of the json library finds the shortest digits that read
		// back as the same value. It writes through pointers, and the json library
		// gives it this much room
		constexpr std::size_t iRoom = 64;

		auto it     = m_Out.Reserve(iRoom);
		auto pStart = &*it;
		auto pEnd   = nlohmann::detail::to_chars(pStart, pStart + iRoom, fValue);

		m_Out.Advance(it + (pEnd - pStart));
	}

	//-----------------------------------------------------------------------------
	/// Recurses once per level like the serializer of the json library
	/// @return false if json has a value that is left to the json library
	bool Value(const LJSON& json, std::size_t iIndent)
	//-----------------------------------------------------------------------------
	{
		switch (json.type())
		{
			case LJSON::value_t::object:
			{
				const auto& Object = json.get_ref<const LJSON::object_t&>();

				if (Object.empty())
				{
					m_Out.append("{}");
					return true;
				}

				auto iInner = iIndent + m_iIndentStep;

				if (iInner > MaxIndent)
				{
					return false;
				}

				bool bFirst = true;
				m_Out.push_back('{');

				for (const auto& Member : Object)
				{
					if (!bFirst)
					{
						m_Out.push_back(',');
					}

					bFirst = false;
					NewLine(iInner);

					if (!String(Member.first))
					{
						return false;
					}

					m_Out.push_back(':');

					if (m_bPretty)
					{
						m_Out.push_back(' ');
					}

					if (!Value(Member.second, iInner))
					{
						return false;
					}
				}

				NewLine(iIndent);
				m_Out.push_back('}');
				return true;
			}

			case LJSON::value_t::array:
			{
				const auto& Array = json.get_ref<const LJSON::array_t&>();

				if (Array.empty())
				{
					m_Out.append("[]");
					return true;
				}

				auto iInner = iIndent + m_iIndentStep;

				if (iInner > MaxIndent)
				{
					return false;
				}

				bool bFirst = true;
				m_Out.push_back('[');

				for (const auto& Element : Array)
				{
					if (!bFirst)
					{
						m_Out.push_back(',');
					}

					bFirst = false;
					NewLine(iInner);

					if (!Value(Element, iInner))
					{
						return false;
					}
				}

				NewLine(iIndent);
				m_Out.push_back(']');
				return true;
			}

			case LJSON::value_t::string:
				return String(json.get_ref<const LJSON::string_t&>());

			case LJSON::value_t::boolean:
				m_Out.append(json.get_ref<const LJSON::boolean_t&>() ? KStringView("true") : KStringView("false"));
				return true;

			case LJSON::value_t::number_integer:
			{
				auto iValue = json.get_ref<const LJSON::number_integer_t&>();
				// the negation as unsigned also holds the lowest integer
				Unsigned(iValue < 0 ? 0 - static_cast<uint64_t>(iValue) : static_cast<uint64_t>(iValue), iValue < 0);
				return true;
			}

			case LJSON::value_t::number_unsigned:
				Unsigned(json.get_ref<const LJSON::number_unsigned_t&>(), false);
				return true;

			case LJSON::value_t::number_float:
				Float(json.get_ref<const LJSON::number_float_t&>());
				return true;

			case LJSON::value_t::null:
				m_Out.append("null");
				return true;

			case LJSON::value_t::binary:
			case LJSON::value_t::discarded:
				break;
		}

		return false;
	}

	KAppendBuffer m_Out;
	std::size_t   m_iIndentStep;
	char          m_chIndent;
	bool          m_bPretty;

}; // KTreeSerializer

} // end of anonymous namespace

//-----------------------------------------------------------------------------
void ParseDepthLimited(LJSON& json, KStringView sJSON)
//-----------------------------------------------------------------------------
{
	KDepthLimitedDOMBuilder Builder(json);

	if (!LJSON::sax_parse(sJSON.cbegin(), sJSON.cend(), &Builder) && Builder.TooDeep())
	{
		json = LJSON{};
		throw TooDeepError();
	}

} // ParseDepthLimited

//-----------------------------------------------------------------------------
void ParseDepthLimited(LJSON& json, std::istream& InStream)
//-----------------------------------------------------------------------------
{
	KDepthLimitedDOMBuilder Builder(json);

	// non-strict, like operator>>() - stop after the first complete value
	if (!LJSON::sax_parse(InStream, &Builder, nlohmann::detail::input_format_t::json, false) && Builder.TooDeep())
	{
		json = LJSON{};
		throw TooDeepError();
	}

} // ParseDepthLimited

//-----------------------------------------------------------------------------
/// remove leading "[json.exception.out_of_range.401] " etc from sMessage
const char* kStripJSONExceptionMessage(const char* sMessage) noexcept
//-----------------------------------------------------------------------------
{
	auto sOrigMessage = sMessage;

	if (sMessage && *sMessage == '[')
	{
		for (;;)
		{
			auto ch = *sMessage;

			if (ch == ']')
			{
				while (KASCII::kIsSpace(*++sMessage)) {}
				return sMessage;
			}
			else if (ch == '\0')
			{
				break;
			}
			else
			{
				++sMessage;
			}
		}
	}

	return sOrigMessage;

} // kStripJSONExceptionMessage

//-----------------------------------------------------------------------------
void SetStringFromUTF8orLatin1(LJSON& json, KStringView sInput)
//-----------------------------------------------------------------------------
{
	if (kutf::Valid(sInput))
	{
		json = sInput;
	}
	else
	{
		// make sure we have a json string type
		json = LJSON::string_t();
		auto& sUTF8 = json.get_ref<KString&>();
		kutf::Latin1ToUTF(sInput, sUTF8);
	}

} // SetStringFromUTF8orLatin1

//-----------------------------------------------------------------------------
bool Parse (LJSON& json, KStringView sJSON, KStringRef& sError) noexcept
//-----------------------------------------------------------------------------
{
	bool bReturn = true;

	// reset the json object
	json = LJSON{};

	sJSON.TrimLeft();

	// avoid throwing an exception for empty input - JSON will simply
	// be empty too, so no error.

	if (!sJSON.empty())
	{
#ifndef DEKAF2_WRAPPED_KJSON
		bool bResetFlag = KLog::getInstance().ShowStackOnJsonError(false);
#endif
		DEKAF2_TRY
		{
			ParseDepthLimited(json, sJSON);
		}

		DEKAF2_CATCH (const LJSON::exception& exc)
		{
			sError = kFormat ("JSON[{:03d}]: {}", exc.id, exc.what()).str();
			bReturn = false;
		}
#ifndef DEKAF2_WRAPPED_KJSON
		KLog::getInstance().ShowStackOnJsonError(bResetFlag);
#endif
	}

	return bReturn;

} // Parse

//-----------------------------------------------------------------------------
void Parse (LJSON& json, KStringView sJSON)
//-----------------------------------------------------------------------------
{
	json = LJSON{};

	sJSON.TrimLeft();

	if (!sJSON.empty())
	{
		// avoid throwing an exception for empty input - JSON will simply
		// be empty too, so no error.
		ParseDepthLimited(json, sJSON);
	}

} // Parse

//-----------------------------------------------------------------------------
KJSON Parse (KStringView sJSON) noexcept
//-----------------------------------------------------------------------------
{
	LJSON   json;
	KString sError;

	if (!Parse (json, sJSON, sError))
	{
		kDebug (1, sError);
	}

	return json;

} // Parse

//-----------------------------------------------------------------------------
KJSON ParseOrThrow (KStringView sJSON)
//-----------------------------------------------------------------------------
{
	LJSON json;

	Parse (json, sJSON); // will throw if invalid

	return json;

} // Parse

//-----------------------------------------------------------------------------
KJSON Parse (KInStream& istream) noexcept
//-----------------------------------------------------------------------------
{
	LJSON   json;
	KString sError;

	if (!Parse (json, istream, sError))
	{
		kDebug (1, sError);
	}

	return json;

} // Parse

//-----------------------------------------------------------------------------
KJSON ParseOrThrow (KInStream& istream)
//-----------------------------------------------------------------------------
{
	LJSON json;

	Parse (json, istream); // will throw if invalid

	return json;

} // Parse

//-----------------------------------------------------------------------------
bool SkipLeadingSpace(KInStream& InStream)
//-----------------------------------------------------------------------------
{
	for (;;)
	{
		auto ch = InStream.Read();

		if (ch == std::istream::traits_type::eof())
		{
			// avoid throwing an exception for empty input - JSON will simply
			// be empty too, so no error.
			return false;
		}

		if (!KASCII::kIsSpace(ch))
		{
			if (!InStream.UnRead())
			{
				kWarning("cannot un-read first char");
			}
			return true;
		}
	}
}

//-----------------------------------------------------------------------------
bool Parse (LJSON& json, KInStream& InStream, KStringRef& sError) noexcept
//-----------------------------------------------------------------------------
{
	json = LJSON{};

	if (!SkipLeadingSpace(InStream))
	{
		// empty input == empty json
		return true;
	}

	DEKAF2_TRY
	{
		ParseDepthLimited(json, InStream.istream());
		return true;
	}

	DEKAF2_CATCH (const LJSON::exception& exc)
	{
		sError = kFormat ("JSON[{:03d}]: {}", exc.id, exc.what()).str();
		return false;
	}

} // kParse

//-----------------------------------------------------------------------------
void Parse (LJSON& json, KInStream& InStream)
//-----------------------------------------------------------------------------
{
	json = LJSON{};

	if (SkipLeadingSpace(InStream))
	{
		ParseDepthLimited(json, InStream.istream());
	}

} // Parse

namespace {
const KString s_sEmpty;
const LJSON   s_oEmpty;

//-----------------------------------------------------------------------------
// Reads a json number as an unsigned integer. A value outside of the range of the integer
// becomes the nearest limit of the range, and NaN becomes 0. For a float the conversion of
// such a value is undefined behavior.
uint64_t NumberToUInt64(const LJSON& json) noexcept
//-----------------------------------------------------------------------------
{
	if (json.is_number_unsigned())
	{
		return json.get<uint64_t>();
	}

	if (!json.is_number_float())
	{
		auto iSigned = json.get<int64_t>();

		return iSigned < 0 ? 0 : static_cast<uint64_t>(iSigned);
	}

	auto dValue = json.get<double>();

	if (std::isnan(dValue) || dValue <= -1.0)
	{
		return 0;
	}

	// 2^64 is exact as a double, the largest value of the integer is not
	if (dValue >= 18446744073709551616.0)
	{
		return std::numeric_limits<uint64_t>::max();
	}

	return static_cast<uint64_t>(dValue);
}

//-----------------------------------------------------------------------------
// Reads a json number as a signed integer, with the same rule for a value outside of the range
int64_t NumberToInt64(const LJSON& json) noexcept
//-----------------------------------------------------------------------------
{
	if (json.is_number_unsigned())
	{
		auto iUnsigned = json.get<uint64_t>();
		auto iMax      = static_cast<uint64_t>(std::numeric_limits<int64_t>::max());

		return iUnsigned > iMax ? std::numeric_limits<int64_t>::max() : static_cast<int64_t>(iUnsigned);
	}

	if (!json.is_number_float())
	{
		return json.get<int64_t>();
	}

	auto dValue = json.get<double>();

	if (std::isnan(dValue))
	{
		return 0;
	}

	// 2^63 is exact as a double, the largest value of the integer is not
	if (dValue >= 9223372036854775808.0)
	{
		return std::numeric_limits<int64_t>::max();
	}

	if (dValue < -9223372036854775808.0)
	{
		return std::numeric_limits<int64_t>::min();
	}

	return static_cast<int64_t>(dValue);
}

}

//-----------------------------------------------------------------------------
const KString& GetStringRef(const LJSON& json, KStringView sKey) noexcept
//-----------------------------------------------------------------------------
{
	auto it = json.find(sKey);

	if (it != json.end() && it.value().is_string())
	{
		return it.value().get_ref<const KString&>();
	}

	return s_sEmpty;

} // GetStringRef

//-----------------------------------------------------------------------------
KString GetString(const LJSON& json, KStringView sKey) noexcept
//-----------------------------------------------------------------------------
{
	KString sReturn;

	auto it = json.find(sKey);

	if (it != json.end())
	{
		// convert to string whatever the input..
		sReturn = Print(*it);
	}

	return sReturn;

} // GetString

//-----------------------------------------------------------------------------
uint64_t GetUInt(const LJSON& json, KStringView sKey) noexcept
//-----------------------------------------------------------------------------
{
	uint64_t iReturn { 0 };

	auto it = json.find(sKey);

	if (it != json.end())
	{
		if (it->is_number())
		{
			iReturn = NumberToUInt64(it.value());
		}
		else if (it->is_string())
		{
			iReturn = it.value().get_ref<const KString&>().UInt64();
		}
	}

	return iReturn;

} // GetUInt

//-----------------------------------------------------------------------------
int64_t GetInt(const LJSON& json, KStringView sKey) noexcept
//-----------------------------------------------------------------------------
{
	int64_t iReturn { 0 };

	auto it = json.find(sKey);

	if (it != json.end())
	{
		if (it->is_number())
		{
			iReturn = NumberToInt64(it.value());
		}
		else if (it->is_string())
		{
			iReturn = it.value().get_ref<const KString&>().Int64();
		}
	}

	return iReturn;

} // GetInt

//-----------------------------------------------------------------------------
bool GetBool(const LJSON& json, KStringView sKey) noexcept
//-----------------------------------------------------------------------------
{
	bool bReturn { 0 };

	auto it = json.find(sKey);

	if (it != json.end())
	{
		if (it->is_boolean())
		{
			bReturn = it.value().get<bool>();
		}
		else if (it->is_number())
		{
			bReturn = NumberToInt64(it.value()) != 0;
		}
		else if (it->is_string())
		{
			bReturn = it.value().get_ref<const KString&>().Bool();
		}
	}

	return bReturn;

} // GetBool

//-----------------------------------------------------------------------------
const LJSON& GetObjectRef (const LJSON& json, KStringView sKey) noexcept
//-----------------------------------------------------------------------------
{
	auto it = json.find(sKey);

	if (it != json.end())
	{
		return it.value();
	}

	return s_oEmpty;

} // GetObjectRef

//-----------------------------------------------------------------------------
const LJSON& GetArray (const LJSON& json, KStringView sKey) noexcept
//-----------------------------------------------------------------------------
{
	auto it = json.find(sKey);

	if (it != json.end() && it.value().is_array())
	{
		return it.value();
	}

	return s_oEmpty;

} // GetArray

//-----------------------------------------------------------------------------
const LJSON& GetObject (const LJSON& json, KStringView sKey) noexcept
//-----------------------------------------------------------------------------
{
	DEKAF2_TRY
	{
		auto it = json.find(sKey);

		if (it != json.end())
		{
			return it.value();
		}
	}

	DEKAF2_CATCH (const LJSON::exception& exc)
	{
		kDebug(1, "JSON[{:03d}]: {}", exc.id, exc.what());
	}

	return s_oEmpty;

} // GetObject

//-----------------------------------------------------------------------------
DEKAF2_ALWAYS_INLINE
bool IsJsonPointer(KStringView sSelector)
//-----------------------------------------------------------------------------
{
	return sSelector.front() == '/';

} // IsJsonPointer

//-----------------------------------------------------------------------------
DEKAF2_ALWAYS_INLINE
bool IsJsonPath(KStringView sSelector)
//-----------------------------------------------------------------------------
{
	return sSelector.front() == '.';

} // IsJsonPath

//-----------------------------------------------------------------------------
KString ToJsonPointer(KStringView sSelector)
//-----------------------------------------------------------------------------
{
	// TODO make this a char loop
	// assumes we have a json path in sSelector
	KString sPointer;
	sPointer.reserve(sSelector.size());

	static const KFindSetOfChars Trim(" \f\n\r\t\v]");
	static const KFindSetOfChars Dots(".[");

	for (const auto& sElement : sSelector.Split(Dots, Trim))
	{
		if (!sElement.empty())
		{
			sPointer += '/';
			sPointer += sElement;
		}
	}

	return sPointer;

} // ToJsonPointer

namespace {

constexpr uint16_t iMaxJSONPointerDepth = 1000;

// an index access expands an array by at most this many elements
constexpr std::size_t iMaxArrayExpansion = 1024 * 1024;

//-----------------------------------------------------------------------------
// The index may come from input, and the expansion fills the gap with null elements
bool IsWithinArrayExpansion(const LJSON& json, std::size_t iIndex) noexcept
//-----------------------------------------------------------------------------
{
	if (iIndex >= json.size() && iIndex - json.size() >= iMaxArrayExpansion)
	{
		kWarning("index {} is too far past the end of an array of {} elements", iIndex, json.size());
		return false;
	}

	return true;
}

//-----------------------------------------------------------------------------
const LJSON& RecurseJSONPointer(const LJSON& json, KStringView sSelector, uint16_t iRecursions = 0)
//-----------------------------------------------------------------------------
{
	// -> /segment/moreSegment/object/array/2/object/property
	// we are wrapped in a catch/try on json that will return an empty object on failure

	if (iRecursions > iMaxJSONPointerDepth)
	{
		kWarning("recursion depth > {}", iMaxJSONPointerDepth);
		return s_oEmpty;
	}

	if (DEKAF2_UNLIKELY(sSelector.remove_prefix('/') == false))
	{
		kDebug(2, "expected a leading '/', but none found");
	}

	// isolate the next segment
	auto iNext    = sSelector.find('/');
	auto sSegment = sSelector.substr(0, iNext);

	const LJSON* next;

	if (json.is_object())
	{
		// need an object key here
		auto it = json.find(sSegment);

		if (DEKAF2_UNLIKELY(it == json.end()))
		{
			// abort traversal here - we are const and cannot add missing segments
			return s_oEmpty;
		}

		next = &it.value();
	}
	else if (json.is_array())
	{
		// need an array index here
		if (!kIsInteger(sSegment))
		{
			return s_oEmpty;
		}
		// if this will throw it will be caught in the caller and return an empty object
		next = &json.at(sSegment.UInt64());
	}
	else
	{
		// further segment requested, but this is a primitive (or null)..
		return s_oEmpty;
	}

	if (iNext == KStringView::npos)
	{
		return *next;
	}

	sSelector.remove_prefix(iNext);

	return RecurseJSONPointer(*next, sSelector, ++iRecursions);

} // RecurseJSONPointer

} // end of anonymous namespace

//-----------------------------------------------------------------------------
const LJSON& Select (const LJSON& json, KStringView sSelector) noexcept
//-----------------------------------------------------------------------------
{
#ifndef DEKAF2_WRAPPED_KJSON
	bool bResetFlag = KLog::getInstance().ShowStackOnJsonError(false);
	KAtScopeEnd( KLog::getInstance().ShowStackOnJsonError(bResetFlag) );
#endif

	DEKAF2_TRY
	{
		switch (sSelector.front())
		{
			case '.': // a dotted notation
				return RecurseJSONPointer(json, ToJsonPointer(sSelector));

			case '/': // a json pointer
				return RecurseJSONPointer(json, sSelector);

			default:
				if (json.is_object())
				{
					auto it = json.find(sSelector);

					if (it != json.end())
					{
						return it.value();
					}
				}
				return s_oEmpty;
		}
	}

	DEKAF2_CATCH (const LJSON::exception& exc)
	{
		kDebug(1, kStripJSONExceptionMessage(exc.what()));
	}

	return s_oEmpty;

} // Select

namespace { // hide the path traversal in an anonymous namespace

//-----------------------------------------------------------------------------
LJSON& RecurseJSONPointer(LJSON& json, KStringView sSelector, uint16_t iRecursions = 0)
//-----------------------------------------------------------------------------
{
	// -> /segment/moreSegment/object/array/2/object/property

	if (DEKAF2_UNLIKELY(iRecursions > iMaxJSONPointerDepth))
	{
		kWarning("recursion depth > {}", iMaxJSONPointerDepth);
		return json;
	}

	if (DEKAF2_UNLIKELY(sSelector.remove_prefix('/')) == false)
	{
		kDebug(2, "expected a leading '/', but none found");
	}

	// isolate the next segment
	auto iNext      = sSelector.find('/');
	auto sSegment   = sSelector.substr(0, iNext);

	LJSON* next;

	if (DEKAF2_LIKELY(json.is_object()))
	{
		// need an object key here
		auto it = json.find(sSegment);

		if (DEKAF2_LIKELY(it != json.end()))
		{
			next = &it.value();
		}
		else
		{
			// insert a new json null object here
			next = &json[sSegment];
		}
	}
	else if (json.is_array())
	{
		if (!kIsInteger(sSegment))
		{
			// make this an object
			json = LJSON::object();
			// and create a new null object
			next = &json[sSegment];
		}
		else
		{
			auto iIndex = sSegment.UInt64();

			if (!IsWithinArrayExpansion(json, iIndex))
			{
				return json;
			}

			// expand array if necessary
			next = &json[iIndex];
		}
	}
	else
	{
		// further segment requested, but this is a primitive or null..
		if (!kIsInteger(sSegment))
		{
			// make this an object
			json = LJSON::object();
			// and create a new null object
			next = &json[sSegment];
		}
		else
		{
			auto iIndex = sSegment.UInt64();

			// make this an array
			json = LJSON::array();

			if (!IsWithinArrayExpansion(json, iIndex))
			{
				return json;
			}

			// and create a new null object
			next = &json[iIndex];
		}
	}

	if (iNext == KStringView::npos)
	{
		return *next;
	}

	sSelector.remove_prefix(iNext);

	return RecurseJSONPointer(*next, sSelector, ++iRecursions);

} // RecurseJSONPointer

} // end of anonymous namespace

//-----------------------------------------------------------------------------
LJSON& Select (LJSON& json, KStringView sSelector) noexcept
//-----------------------------------------------------------------------------
{
#ifndef DEKAF2_WRAPPED_KJSON
	bool bResetFlag = KLog::getInstance().ShowStackOnJsonError(false);
	KAtScopeEnd( KLog::getInstance().ShowStackOnJsonError(bResetFlag) );
#endif

	DEKAF2_TRY
	{
		if (sSelector.empty())
		{
			return json;
		}

		switch (sSelector.front())
		{
			case '.': // a dotted notation
				return RecurseJSONPointer(json, ToJsonPointer(sSelector));

			case '/': // a json pointer
				return RecurseJSONPointer(json, sSelector);

			default:
				// direct element access
				if (DEKAF2_LIKELY(json.is_object()))
				{
					// need an object key here
					auto it = json.find(sSelector);

					if (DEKAF2_LIKELY(it != json.end()))
					{
						return it.value();
					}
					else
					{
						// insert a new json null object here
						return json[sSelector];
					}
				}

				// this is an array, a primitive, or null..
				// make this an object
				json = LJSON::object();
				// and create a new null object
				return json[sSelector];
		}
	}

	DEKAF2_CATCH (const LJSON::exception& exc)
	{
		kDebug(1, kStripJSONExceptionMessage(exc.what()));
	}

	return json;

} // Select

//-----------------------------------------------------------------------------
const LJSON& Select (const LJSON& json, std::size_t iSelector) noexcept
//-----------------------------------------------------------------------------
{
#ifndef DEKAF2_WRAPPED_KJSON
	bool bResetFlag = KLog::getInstance().ShowStackOnJsonError(false);
	KAtScopeEnd( KLog::getInstance().ShowStackOnJsonError(bResetFlag) );
#endif

	DEKAF2_TRY
	{
		if (json.is_array())
		{
			return json.at(iSelector);
		}
		kDebug(1, "not an array");
	}

	DEKAF2_CATCH (const LJSON::exception& exc)
	{
		kDebug(1, kStripJSONExceptionMessage(exc.what()));
	}

	return s_oEmpty;

} // Select

//-----------------------------------------------------------------------------
LJSON& Select (LJSON& json, std::size_t iSelector) noexcept 
//-----------------------------------------------------------------------------
{
#ifndef DEKAF2_WRAPPED_KJSON
	bool bResetFlag = KLog::getInstance().ShowStackOnJsonError(false);
	KAtScopeEnd( KLog::getInstance().ShowStackOnJsonError(bResetFlag) );
#endif

	DEKAF2_TRY
	{
		if (!json.is_array())
		{
			// make this an array
			json = LJSON::array();
		}

		if (!IsWithinArrayExpansion(json, iSelector))
		{
			return json;
		}

		// expand array if necessary
		return json[iSelector];
	}

	DEKAF2_CATCH (const LJSON::exception& exc)
	{
		kDebug(1, kStripJSONExceptionMessage(exc.what()));
	}

	return json;

} // Select

//-----------------------------------------------------------------------------
const KString& SelectString (const LJSON& json, KStringView sSelector)
//-----------------------------------------------------------------------------
{
	auto& element = Select(json, sSelector);

	if (element.is_string())
	{
		return element.get_ref<const KString&>();
	}
	else
	{
		kDebug(2, "not a string: {}", sSelector);
	}

	return s_sEmpty;

} // SelectString

//-----------------------------------------------------------------------------
const LJSON& SelectObject (const LJSON& json, KStringView sSelector)
//-----------------------------------------------------------------------------
{
	auto& element = Select(json, sSelector);

	if (element.is_object())
	{
		return element;
	}
	else
	{
		kDebug(2, "not an object: {}", sSelector);
	}

	return s_oEmpty;

} // SelectObject

//-----------------------------------------------------------------------------
bool Exists (const LJSON& json, KStringView sKey) noexcept
//-----------------------------------------------------------------------------
{
	auto it = json.find(sKey);
	return (it != json.end());
}

//-----------------------------------------------------------------------------
bool IsObject(const LJSON& json, KStringView sKey) noexcept
//-----------------------------------------------------------------------------
{
	auto it = json.find(sKey);
	return (it != json.end() && it->is_object());
}

//-----------------------------------------------------------------------------
bool IsArray(const LJSON& json, KStringView sKey) noexcept
//-----------------------------------------------------------------------------
{
	auto it = json.find(sKey);
	return (it != json.end() && it->is_array());
}

//-----------------------------------------------------------------------------
bool IsString(const LJSON& json, KStringView sKey) noexcept
//-----------------------------------------------------------------------------
{
	auto it = json.find(sKey);
	return (it != json.end() && it->is_string());
}

//-----------------------------------------------------------------------------
bool IsInteger(const LJSON& json, KStringView sKey) noexcept
//-----------------------------------------------------------------------------
{
	auto it = json.find(sKey);
	return (it != json.end() && it->is_number_integer());
}

//-----------------------------------------------------------------------------
bool IsFloat(const LJSON& json, KStringView sKey) noexcept
//-----------------------------------------------------------------------------
{
	auto it = json.find(sKey);
	return (it != json.end() && it->is_number_float());
}

//-----------------------------------------------------------------------------
bool IsNull(const LJSON& json, KStringView sKey) noexcept
//-----------------------------------------------------------------------------
{
	auto it = json.find(sKey);
	return (it != json.end() && it->is_null());
}

//-----------------------------------------------------------------------------
bool IsBoolean(const LJSON& json, KStringView sKey) noexcept
//-----------------------------------------------------------------------------
{
	auto it = json.find(sKey);
	return (it != json.end() && it->is_boolean());
}

//-----------------------------------------------------------------------------
void Increment(LJSON& json, KStringView sKey, uint64_t iAddMe) noexcept
//-----------------------------------------------------------------------------
{
	if (!json.is_object())
	{
		// a key can only be created in an object: make this one, as the non-const Select() does
		json = LJSON::object();
	}

	auto it = json.find(sKey);
	if (DEKAF2_UNLIKELY((it == json.end()) || !it->is_number()))
	{
		json[sKey] = 0UL;
		it = json.find(sKey);
	}
	auto iValue = NumberToUInt64(it.value());
	it.value()  = iValue + iAddMe;
}

//-----------------------------------------------------------------------------
void Decrement(LJSON& json, KStringView sKey, uint64_t iSubstractMe) noexcept
//-----------------------------------------------------------------------------
{
	if (!json.is_object())
	{
		// a key can only be created in an object: make this one, as the non-const Select() does
		json = LJSON::object();
	}

	auto it = json.find(sKey);
	if (DEKAF2_UNLIKELY((it == json.end()) || !it->is_number()))
	{
		json[sKey] = 0UL;
		it = json.find(sKey);
	}
	auto iValue = NumberToUInt64(it.value());
	it.value() = iValue - iSubstractMe;
}

//-----------------------------------------------------------------------------
void Escape (KStringView sInput, KStringRef& sOutput)
//-----------------------------------------------------------------------------
{
	static constexpr KStringView::value_type BACKSPACE         = 0x08;
	static constexpr KStringView::value_type HORIZONTAL_TAB    = 0x09;
	static constexpr KStringView::value_type NEWLINE           = 0x0a;
	static constexpr KStringView::value_type FORMFEED          = 0x0c;
	static constexpr KStringView::value_type CARRIAGE_RETURN   = 0x0d;
	static constexpr KStringView::value_type DOUBLEQUOTE       = 0x22;
	static constexpr KStringView::value_type BACKSLASH         = 0x5c;
	static constexpr KStringView::value_type MAX_CONTROL_CHARS = 0x1f;

	// reserve at least the bare size of sInput in sOutput
	DEKAF2_PREFIX detail::kReserve(sOutput, sOutput.size() + sInput.size());

	for (auto ch : sInput)
	{
		switch (ch)
		{
			case BACKSPACE:
			{
				sOutput += '\\';
				sOutput += 'b';
				break;
			}

			case HORIZONTAL_TAB:
			{
				sOutput += '\\';
				sOutput += 't';
				break;
			}

			case NEWLINE:
			{
				sOutput += '\\';
				sOutput += 'n';
				break;
			}

			case FORMFEED:
			{
				sOutput += '\\';
				sOutput += 'f';
				break;
			}

			case CARRIAGE_RETURN:
			{
				sOutput += '\\';
				sOutput += 'r';
				break;
			}

			case DOUBLEQUOTE:
			{
				sOutput += '\\';
				sOutput += '\"';
				break;
			}

			case BACKSLASH:
			{
				sOutput += '\\';
				sOutput += '\\';
				break;
			}

			default:
			{
				// escape control characters (0x00..0x1F)
				if (kutf::CodepointCast(ch) <= MAX_CONTROL_CHARS)
				{
					sOutput += "\\u00";
					sOutput += KString::to_hexstring(kutf::CodepointCast(ch));
				}
				else
				{
					sOutput += ch;
				}
				break;
			}
		}
	}

} // Escape

//-----------------------------------------------------------------------------
KString Escape (KStringView sInput)
//-----------------------------------------------------------------------------
{
	KString sReturn;
	Escape(sInput, sReturn);
	return sReturn;

} // Escape

//-----------------------------------------------------------------------------
KString Dump (const LJSON& json, int iIndent, char chIndent, bool bEnsureASCII, LJSON::error_handler_t ErrorHandler)
//-----------------------------------------------------------------------------
{
	if (!bEnsureASCII)
	{
		KString sOut;

		if (KTreeSerializer(sOut, iIndent, chIndent).Serialize(json))
		{
			return sOut;
		}
	}

	// the serializer of the json library escapes to ASCII, treats a string that
	// is no UTF-8 as ErrorHandler says, and writes binary values
	return json.dump(iIndent, chIndent, bEnsureASCII, ErrorHandler);

} // Dump

//-----------------------------------------------------------------------------
KString Print (const LJSON& json) noexcept
//-----------------------------------------------------------------------------
{
	DEKAF2_TRY
	{
		switch (json.type())
		{
			case LJSON::value_t::object:
			case LJSON::value_t::array:
				return Dump(json);

			case LJSON::value_t::string:
				return json.get<LJSON::string_t>();

			case LJSON::value_t::number_integer:
				return KString::to_string(json.get<LJSON::number_integer_t>());

			case LJSON::value_t::number_unsigned:
				return KString::to_string(json.get<LJSON::number_unsigned_t>());

			case LJSON::value_t::number_float:
				return KString::to_string(json.get<LJSON::number_float_t>());

			case LJSON::value_t::boolean:
				return json.get<LJSON::boolean_t>() ? "true" : "false";

			case LJSON::value_t::null:
				return "NULL";

			default:
			case LJSON::value_t::discarded:
				return "(UNKNOWN)";
		}
	}
	
	DEKAF2_CATCH (const LJSON::exception& exc)
	{
		kDebug(1, kStripJSONExceptionMessage(exc.what()));
		return "(ERROR)";
	}

	return "";

} // Print

//-----------------------------------------------------------------------------
LJSON::const_iterator Find (const LJSON& json, KStringView sString) noexcept
//-----------------------------------------------------------------------------
{
	DEKAF2_TRY
	{
		if (!json.empty())
		{
			if (json.is_array())
			{
				if (json.front().is_string())
				{
					return std::find(json.begin(), json.end(), sString);
				}
			}
			else if (json.is_object())
			{
				return json.find(sString);
			}
		}
	}

	DEKAF2_CATCH (const LJSON::exception& exc)
	{
		kDebug(1, kStripJSONExceptionMessage(exc.what()));
	}

	return json.end();

} // Find

//-----------------------------------------------------------------------------
bool Contains (const LJSON& json, KStringView sString) noexcept
//-----------------------------------------------------------------------------
{
	return Find(json, sString) != json.end();

} // Contains

//-----------------------------------------------------------------------------
bool RecursiveMatchValue (const LJSON& json, KStringView sSearch)
//-----------------------------------------------------------------------------
{
	if (json.empty())
	{
		return false;  // empty json matches nothing
	}
	else if (!sSearch)
	{
		return true;  // empty string matches anything
	}

	KString sLower (sSearch);
	sLower.MakeLower();

	if (json.is_primitive())
	{
		KString sLowerValue = Dump(json);
		sLowerValue.MakeLower();
		if (sLowerValue.contains (sSearch))
		{
			return true; // this value contains the string
		}
	}
	else if (json.is_array())
	{
		for (const auto& it : json.items())
		{
			if (kjson::RecursiveMatchValue (it.value(), sLower))
			{
				return true; // found a value that contains string
			}
		}
	}
	else if (json.is_object())
	{
	    for (auto it = json.begin(); it != json.end(); ++it)
	    {
			if (RecursiveMatchValue (it.value(), sLower))
			{
				return true; // found a value that contains string
			}
	    }
	}

	return false; // no value contains the string

} // RecursiveMatchValue

//-----------------------------------------------------------------------------
void Merge (LJSON& left, LJSON right)
//-----------------------------------------------------------------------------
{
	// this merge will always succeed

	DEKAF2_TRY
	{
		// null is empty, too - but take care for arrays as (left) - the caller may just want
		// to add an empty object at the end of an array (perhaps to manipulate it later)
		if (right.is_null() && left.is_array() == false)
		{
			// nothing to merge..
			return;
		}

		if (left.is_null())
		{
			// just copy the right json value - also works for strings, arrays, ints, etc.
			left = std::move(right);
			return;
		}

		// both json values are non-null..

		if (left.is_primitive() || (left.is_object() && !right.is_object()))
		{
			// convert string/int/bool into an array first
			// convert left into an array if right is not an object..
			LJSON copy = LJSON::array();
			copy.push_back(std::move(left));
			left = std::move(copy);
		}

		// (left) is now either an array or an object

		if (left.is_array())
		{
			if (right.is_array())
			{
				for (auto& item : right)
				{
					left.push_back(std::move(item));
				}
			}
			else
			{
				left.push_back(std::move(right));
			}
			return;
		}

		// left and right are objects here.. see the tests and conversions above

		for (auto& it : right.items())
		{
			left[it.key()] = std::move(it.value());
		}
	}

	DEKAF2_CATCH (const LJSON::exception& exc)
	{
		kDebug(1, kStripJSONExceptionMessage(exc.what()));
	}

} // Merge

} // end of namespace kjson

DEKAF2_NAMESPACE_END
