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
*/

#include <dekaf2/data/json/kjsonsample.h>
#include <dekaf2/core/format/kformat.h>
#include <dekaf2/core/types/kctype.h>
#include <algorithm>
#include <array>

DEKAF2_NAMESPACE_BEGIN

namespace {

constexpr KStringView s_sEllipsis { "\xE2\x80\xA6" }; // U+2026

//-----------------------------------------------------------------------------
bool IsWordChar(char ch) noexcept
//-----------------------------------------------------------------------------
{
	return KASCII::kIsAlNum(static_cast<unsigned char>(ch)) || ch == '_' || ch == '$' || ch == '-';
}

//-----------------------------------------------------------------------------
bool IsDigit(char ch) noexcept
//-----------------------------------------------------------------------------
{
	return KASCII::kIsDigit(static_cast<unsigned char>(ch));
}

//-----------------------------------------------------------------------------
// returns true if the text has a placeholder like <name>
bool HasPlaceholder(KStringView sText) noexcept
//-----------------------------------------------------------------------------
{
	for (auto iOpen = sText.find('<'); iOpen != KStringView::npos; iOpen = sText.find('<', iOpen + 1))
	{
		auto iNext = sText.find_first_of("<>", iOpen + 1);

		if (iNext != KStringView::npos && sText[iNext] == '>' && iNext > iOpen + 1)
		{
			return true;
		}
	}

	return false;
}

//-----------------------------------------------------------------------------
// returns true if the text is one placeholder like <name>
bool IsPlaceholder(KStringView sText) noexcept
//-----------------------------------------------------------------------------
{
	return sText.size() > 2 && sText.front() == '<' && sText.back() == '>'
		&& sText.find_first_of("<>", 1) == sText.size() - 1;
}

//-----------------------------------------------------------------------------
// returns true if the key of an object has the form of data, and not of the name of a property
bool IsDataKey(KStringView sKey) noexcept
//-----------------------------------------------------------------------------
{
	if (sKey.empty())
	{
		return false;
	}

	// a number, a date, a hash - or a URL, a path, a media type
	if (IsDigit(sKey.front()) || sKey.contains('/'))
	{
		return true;
	}

	// groups of four or more hex digits, joined by dashes, with at least one decimal digit, like a UUID
	std::size_t iGroups   { 0 };
	std::size_t iInGroup  { 0 };
	auto        bHasDigit { false };

	for (auto ch : sKey)
	{
		if (ch == '-')
		{
			if (iInGroup < 4)
			{
				return false;
			}

			++iGroups;
			iInGroup = 0;
		}
		else if (KASCII::kIsXDigit(static_cast<unsigned char>(ch)))
		{
			++iInGroup;
			bHasDigit = bHasDigit || IsDigit(ch);
		}
		else
		{
			return false;
		}
	}

	return iGroups > 0 && iInGroup >= 4 && bHasDigit;

} // IsDataKey

} // end of anonymous namespace

//-----------------------------------------------------------------------------
bool KJSONSample::Schema::IsAny() const noexcept
//-----------------------------------------------------------------------------
{
	return !iTypes && Enum.empty() && Properties.empty() && Additional.empty() && Items.empty() && AnyOf.empty();
}

//-----------------------------------------------------------------------------
bool KJSONSample::Schema::IsTypesOnly() const noexcept
//-----------------------------------------------------------------------------
{
	return iTypes && Enum.empty() && Properties.empty() && Additional.empty() && Items.empty() && AnyOf.empty();
}

//-----------------------------------------------------------------------------
bool KJSONSample::Schema::IsEnumOnly() const noexcept
//-----------------------------------------------------------------------------
{
	return !iTypes && !Enum.empty() && Properties.empty() && Additional.empty() && Items.empty() && AnyOf.empty();
}

//-----------------------------------------------------------------------------
bool KJSONSample::Schema::IsObjectOnly() const noexcept
//-----------------------------------------------------------------------------
{
	return iTypes == Object && Enum.empty() && Items.empty() && AnyOf.empty();
}

//-----------------------------------------------------------------------------
bool KJSONSample::Schema::IsArrayOnly() const noexcept
//-----------------------------------------------------------------------------
{
	return iTypes == Array && Enum.empty() && Properties.empty() && Additional.empty() && AnyOf.empty();
}

//-----------------------------------------------------------------------------
/// Returns true if two schemas are equal. The name and the required flag are compared for properties only.
bool KJSONSample::Same(const Schema& Left, const Schema& Right)
//-----------------------------------------------------------------------------
{
	auto SameList = [](const std::vector<Schema>& First, const std::vector<Schema>& Second, bool bProperties)
	{
		return First.size() == Second.size()
			&& std::equal(First.begin(), First.end(), Second.begin(), [bProperties](const Schema& One, const Schema& Other)
		{
			return (!bProperties || (One.sName == Other.sName && One.bRequired == Other.bRequired)) && Same(One, Other);
		});
	};

	return Left.iTypes   == Right.iTypes
		&& Left.Enum     == Right.Enum
		&& Left.DataKeys == Right.DataKeys
		&& SameList(Left.Properties, Right.Properties, true )
		&& SameList(Left.Additional, Right.Additional, false)
		&& SameList(Left.Items,      Right.Items,      false)
		&& SameList(Left.AnyOf,      Right.AnyOf,      false);

} // Same

//-----------------------------------------------------------------------------
/// Returns the union of two schemas. The result keeps the name and the required flag of Left.
KJSONSample::Schema KJSONSample::Merge(Schema Left, const Schema& Right)
//-----------------------------------------------------------------------------
{
	if (Left.IsAny() || Same(Left, Right))
	{
		return Left;
	}

	if (Right.IsAny())
	{
		Schema Any;
		Any.sName     = std::move(Left.sName);
		Any.bRequired = Left.bRequired;
		return Any;
	}

	if (Left.IsObjectOnly() && Right.IsObjectOnly())
	{
		for (auto& Property : Left.Properties)
		{
			auto it = std::find_if(Right.Properties.begin(), Right.Properties.end(), [&Property](const Schema& Other)
			{
				return Other.sName == Property.sName;
			});

			if (it == Right.Properties.end())
			{
				Property.bRequired = false;
			}
			else
			{
				auto bRequired     = Property.bRequired && it->bRequired;
				Property           = Merge(std::move(Property), *it);
				Property.bRequired = bRequired;
			}
		}

		// the properties of Left that came with it - the ones added below are not searched again
		auto iLeft = Left.Properties.size();

		for (const auto& Property : Right.Properties)
		{
			auto ie = Left.Properties.begin() + iLeft;
			auto it = std::find_if(Left.Properties.begin(), ie, [&Property](const Schema& Other)
			{
				return Other.sName == Property.sName;
			});

			if (it == ie)
			{
				Left.Properties.push_back(Property);
				Left.Properties.back().bRequired = false;
			}
		}

		if (!Right.Additional.empty())
		{
			MergeInto(Left.Additional, Right.Additional.front());
		}

		for (const auto& sKey : Right.DataKeys)
		{
			AddDataKey(Left, sKey);
		}

		return Left;
	}

	if (Left.IsArrayOnly() && Right.IsArrayOnly())
	{
		if (!Right.Items.empty())
		{
			MergeInto(Left.Items, Right.Items.front());
		}

		return Left;
	}

	if (Left.IsEnumOnly() && Right.IsEnumOnly())
	{
		for (const auto& jValue : Right.Enum)
		{
			if (std::find(Left.Enum.begin(), Left.Enum.end(), jValue) == Left.Enum.end())
			{
				Left.Enum.push_back(jValue);
			}
		}

		return Left;
	}

	if (Left.IsTypesOnly() && Right.IsTypesOnly())
	{
		Left.iTypes |= Right.iTypes;

		if ((Left.iTypes & Schema::Integer) && (Left.iTypes & Schema::Number))
		{
			// a number includes the integers
			Left.iTypes &= static_cast<uint8_t>(~Schema::Integer);
		}

		return Left;
	}

	// nothing in common: either the one or the other
	Schema Result;
	Result.sName     = std::move(Left.sName);
	Result.bRequired = Left.bRequired;

	auto IsAnyOfOnly = [](const Schema& schema)
	{
		return !schema.iTypes && schema.Enum.empty() && schema.Properties.empty() && schema.Additional.empty()
			&& schema.Items.empty() && !schema.AnyOf.empty();
	};

	if (IsAnyOfOnly(Left))
	{
		Result.AnyOf = std::move(Left.AnyOf);
	}
	else
	{
		Left.sName.clear();
		Result.AnyOf.push_back(std::move(Left));
	}

	auto AddAlternative = [&Result](const Schema& Alternative)
	{
		auto it = std::find_if(Result.AnyOf.begin(), Result.AnyOf.end(), [&Alternative](const Schema& Other)
		{
			return Same(Other, Alternative);
		});

		if (it == Result.AnyOf.end())
		{
			Result.AnyOf.push_back(Alternative);
			Result.AnyOf.back().sName.clear();
		}
	};

	if (IsAnyOfOnly(Right))
	{
		for (const auto& Alternative : Right.AnyOf)
		{
			AddAlternative(Alternative);
		}
	}
	else
	{
		AddAlternative(Right);
	}

	return Result;

} // Merge

//-----------------------------------------------------------------------------
/// Merges a schema into a list that holds none or one schema
void KJSONSample::MergeInto(std::vector<Schema>& List, const Schema& Right)
//-----------------------------------------------------------------------------
{
	if (List.empty())
	{
		List.push_back(Right);
		List.back().sName.clear();
	}
	else
	{
		List.front() = Merge(std::move(List.front()), Right);
	}

} // MergeInto

//-----------------------------------------------------------------------------
/// Notes a key that was taken as an arbitrary key. A few of them are enough to show which ones are meant.
void KJSONSample::AddDataKey(Schema& schema, KStringView sKey)
//-----------------------------------------------------------------------------
{
	static constexpr std::size_t iMaxDataKeys { 3 };

	if (schema.DataKeys.size() < iMaxDataKeys
		&& std::find(schema.DataKeys.begin(), schema.DataKeys.end(), sKey) == schema.DataKeys.end())
	{
		schema.DataKeys.push_back(sKey);
	}

} // AddDataKey

//-----------------------------------------------------------------------------
/// Adds the keywords of a schema to a JSON object
void KJSONSample::AddKeywords(LOrderedJSON& jSchema, const Schema& schema)
//-----------------------------------------------------------------------------
{
	struct TypeName
	{
		uint8_t     iType;
		KStringView sName;
	};

	static constexpr std::array<TypeName, 7> s_TypeNames
	{{
		{ Schema::Null,    "null"    },
		{ Schema::Boolean, "boolean" },
		{ Schema::Integer, "integer" },
		{ Schema::Number,  "number"  },
		{ Schema::String,  "string"  },
		{ Schema::Array,   "array"   },
		{ Schema::Object,  "object"  }
	}};

	auto ToJSON = [](const Schema& Child)
	{
		auto jChild = LOrderedJSON::object();
		AddKeywords(jChild, Child);
		return jChild;
	};

	if (schema.iTypes)
	{
		auto jTypes = LOrderedJSON::array();

		for (const auto& Type : s_TypeNames)
		{
			if (schema.iTypes & Type.iType)
			{
				jTypes.push_back(Type.sName);
			}
		}

		// one type is written as a string, more than one as an array
		if (jTypes.size() == 1)
		{
			jSchema["type"] = std::move(jTypes.front());
		}
		else
		{
			jSchema["type"] = std::move(jTypes);
		}
	}

	if (!schema.Enum.empty())
	{
		jSchema["enum"] = schema.Enum;
	}

	if (!schema.Properties.empty())
	{
		auto jProperties = LOrderedJSON::object();
		auto jRequired   = LOrderedJSON::array();

		for (const auto& Property : schema.Properties)
		{
			jProperties[Property.sName] = ToJSON(Property);

			if (Property.bRequired)
			{
				jRequired.push_back(Property.sName);
			}
		}

		jSchema["properties"] = std::move(jProperties);

		if (!jRequired.empty())
		{
			jSchema["required"] = std::move(jRequired);
		}
	}

	if (!schema.DataKeys.empty())
	{
		// tell the reader of the schema about the guess
		KString sComment { "keys taken as data, not as names of properties:" };

		for (const auto& sKey : schema.DataKeys)
		{
			sComment += ' ';
			sComment += sKey;
		}

		jSchema["$comment"] = std::move(sComment);
	}

	if (!schema.Additional.empty())
	{
		jSchema["additionalProperties"] = ToJSON(schema.Additional.front());
	}

	if (!schema.Items.empty())
	{
		jSchema["items"] = ToJSON(schema.Items.front());
	}

	if (!schema.AnyOf.empty())
	{
		auto jAnyOf = LOrderedJSON::array();

		for (const auto& Alternative : schema.AnyOf)
		{
			jAnyOf.push_back(ToJSON(Alternative));
		}

		jSchema["anyOf"] = std::move(jAnyOf);
	}

} // AddKeywords

//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// Reads one sample, and derives its schema while reading
class KJSONSample::Reader
//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{

//------
public:
//------

	explicit Reader(KStringView sText)
	: m_sText(sText)
	{
	}

	/// reads the sample, returns false if it is not readable
	bool Read(Schema& schema);

	/// the position behind the sample, or the position of the error
	std::size_t GetPos() const noexcept { return m_iPos; }

	const KString& GetError() const noexcept { return m_sError; }

	/// returns true if the sample is a complete JSON document, without placeholders
	bool IsDocument() const noexcept { return m_bDocument; }

	/// the sample as JSON, valid if IsDocument() is true
	LOrderedJSON& GetDocument() noexcept { return m_jDocument; }

//------
private:
//------

	enum class Literal : uint8_t
	{
		None,
		Null,
		Boolean,
		Integer,
		Float,
		String
	};

	struct Value
	{
		Schema       schema;
		Literal      literal       { Literal::None };
		bool         bAlternatives { false };
		LOrderedJSON jValue;       // the value of the sample, null for what is no JSON
	};

	static uint8_t TypeFromName(KStringView sName);

	bool        AtEnd          ()                        const noexcept { return m_iPos >= m_sText.size();                           }
	char        Peek           (std::size_t iAhead = 0)  const noexcept { return m_iPos + iAhead < m_sText.size() ? m_sText[m_iPos + iAhead] : '\0'; }
	bool        StartsWith     (KStringView sWhat)       const noexcept { return m_sText.substr(m_iPos).starts_with(sWhat);          }
	bool        Fail           (KString sMessage, std::size_t iPos);
	std::size_t EllipsisLength ()                        const noexcept;
	bool        SkipEllipsis   ();
	bool        Skip           ();
	bool        SkipSeparator  (char chClose, bool bOptional, KStringView sMessage);
	bool        ReadString     (KString& sString);
	bool        ReadPlaceholder(KString& sName);
	KStringView ReadWord       ();
	std::size_t NumberLength   (bool& bFloat)            const noexcept;
	bool        ReadSingle     (Value& value);
	bool        ReadValue      (Value& value);
	bool        ReadArray      (Value& value);
	bool        ReadObject     (Value& value);

	KStringView  m_sText;
	std::size_t  m_iPos      { 0 };
	std::size_t  m_iDepth    { 0 };
	LOrderedJSON m_jDocument;
	KString      m_sError;
	bool         m_bDocument { true };

}; // Reader

//-----------------------------------------------------------------------------
uint8_t KJSONSample::Reader::TypeFromName(KStringView sName)
//-----------------------------------------------------------------------------
{
	struct TypeName
	{
		KStringView sName;
		uint8_t     iType;
	};

	static constexpr std::array<TypeName, 13> s_TypeNames
	{{
		{ "bool",    Schema::Boolean },
		{ "boolean", Schema::Boolean },
		{ "string",  Schema::String  },
		{ "str",     Schema::String  },
		{ "int",     Schema::Integer },
		{ "integer", Schema::Integer },
		{ "uint",    Schema::Integer },
		{ "long",    Schema::Integer },
		{ "number",  Schema::Number  },
		{ "float",   Schema::Number  },
		{ "double",  Schema::Number  },
		{ "object",  Schema::Object  },
		{ "array",   Schema::Array   }
	}};

	auto sLower = sName.ToLowerASCII();

	for (const auto& Type : s_TypeNames)
	{
		if (Type.sName == sLower)
		{
			return Type.iType;
		}
	}

	return 0;

} // TypeFromName

//-----------------------------------------------------------------------------
bool KJSONSample::Reader::Fail(KString sMessage, std::size_t iPos)
//-----------------------------------------------------------------------------
{
	m_sError = std::move(sMessage);
	m_iPos   = iPos;
	return false;

} // Fail

//-----------------------------------------------------------------------------
/// returns the length of an ellipsis at the current position, or 0
std::size_t KJSONSample::Reader::EllipsisLength() const noexcept
//-----------------------------------------------------------------------------
{
	if (StartsWith("..."))
	{
		auto iEnd = m_sText.find_first_not_of('.', m_iPos);
		return (iEnd == KStringView::npos ? m_sText.size() : iEnd) - m_iPos;
	}

	if (StartsWith(s_sEllipsis))
	{
		return s_sEllipsis.size();
	}

	if (StartsWith("etc"))
	{
		std::size_t iLength = Peek(3) == '.' ? 4 : 3;
		auto ch = Peek(iLength);

		if (ch == '\0' || KASCII::kIsSpace(static_cast<unsigned char>(ch)))
		{
			return iLength;
		}
	}

	return 0;

} // EllipsisLength

//-----------------------------------------------------------------------------
bool KJSONSample::Reader::SkipEllipsis()
//-----------------------------------------------------------------------------
{
	auto iLength = EllipsisLength();

	if (!iLength)
	{
		return false;
	}

	m_iPos     += iLength;
	m_bDocument = false;
	return true;

} // SkipEllipsis

//-----------------------------------------------------------------------------
/// skips whitespace, comments and remarks in parentheses
bool KJSONSample::Reader::Skip()
//-----------------------------------------------------------------------------
{
	while (!AtEnd())
	{
		auto ch = Peek();

		if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n')
		{
			++m_iPos;
		}
		else if (StartsWith("//"))
		{
			auto iEnd = m_sText.find('\n', m_iPos);
			m_iPos    = iEnd == KStringView::npos ? m_sText.size() : iEnd;
		}
		else if (StartsWith("/*"))
		{
			auto iEnd = m_sText.find("*/", m_iPos + 2);
			m_iPos    = iEnd == KStringView::npos ? m_sText.size() : iEnd + 2;
		}
		else if (ch == '(')
		{
			auto iEnd = m_sText.find_first_of(")\n", m_iPos);

			if (iEnd == KStringView::npos || m_sText[iEnd] != ')')
			{
				return Fail("remark in parentheses is not closed on its line", m_iPos);
			}

			m_iPos = iEnd + 1;
		}
		else
		{
			break;
		}
	}

	return true;

} // Skip

//-----------------------------------------------------------------------------
/// Skips the comma behind an element. A comma is not needed before the
/// closing bracket, before an ellipsis, and if bOptional is true.
bool KJSONSample::Reader::SkipSeparator(char chClose, bool bOptional, KStringView sMessage)
//-----------------------------------------------------------------------------
{
	if (!Skip())
	{
		return false;
	}

	if (Peek() == ',')
	{
		++m_iPos;
	}
	else if (!bOptional && !AtEnd() && Peek() != chClose && !EllipsisLength())
	{
		return Fail(sMessage, m_iPos);
	}

	return true;

} // SkipSeparator

//-----------------------------------------------------------------------------
bool KJSONSample::Reader::ReadString(KString& sString)
//-----------------------------------------------------------------------------
{
	auto iStart  = m_iPos;
	auto chQuote = m_sText[iStart];
	auto iEnd    = iStart + 1;

	for (;;)
	{
		iEnd = m_sText.find_first_of(chQuote == '"' ? KStringView("\"\\\n") : KStringView("'\\\n"), iEnd);

		if (iEnd == KStringView::npos || m_sText[iEnd] == '\n')
		{
			return Fail("string is not closed on its line", iStart);
		}

		if (m_sText[iEnd] == chQuote)
		{
			break;
		}

		// skip the escaped character
		iEnd += 2;
	}

	m_iPos = iEnd + 1;

	if (chQuote == '"')
	{
		auto jString = kjson::Parse(m_sText.substr(iStart, m_iPos - iStart));

		if (jString.is_string())
		{
			sString = jString.String();
			return true;
		}
	}

	// in single quotes, or with an escape that JSON does not know: taken as it is written
	sString = m_sText.substr(iStart + 1, iEnd - iStart - 1);
	return true;

} // ReadString

//-----------------------------------------------------------------------------
bool KJSONSample::Reader::ReadPlaceholder(KString& sName)
//-----------------------------------------------------------------------------
{
	auto iEnd = m_sText.find_first_of(">\n", m_iPos);

	if (iEnd == KStringView::npos || m_sText[iEnd] != '>')
	{
		return Fail("placeholder is not closed on its line", m_iPos);
	}

	sName       = m_sText.substr(m_iPos, iEnd + 1 - m_iPos);
	m_iPos      = iEnd + 1;
	m_bDocument = false;
	return true;

} // ReadPlaceholder

//-----------------------------------------------------------------------------
/// reads a word without quotes, returns an empty view if there is none
KStringView KJSONSample::Reader::ReadWord()
//-----------------------------------------------------------------------------
{
	auto iStart = m_iPos;

	if (Peek() != '-')
	{
		while (!AtEnd() && IsWordChar(Peek()))
		{
			++m_iPos;
		}
	}

	return m_sText.substr(iStart, m_iPos - iStart);

} // ReadWord

//-----------------------------------------------------------------------------
/// returns the length of a JSON number at the current position, or 0
std::size_t KJSONSample::Reader::NumberLength(bool& bFloat) const noexcept
//-----------------------------------------------------------------------------
{
	std::size_t iLength = Peek() == '-' ? 1 : 0;

	auto Digits = [this, &iLength]()
	{
		auto iStart = iLength;

		while (IsDigit(Peek(iLength)))
		{
			++iLength;
		}

		return iLength > iStart;
	};

	bFloat = false;

	// JSON has no leading zeros
	if (Peek(iLength) == '0' && IsDigit(Peek(iLength + 1)))
	{
		return 0;
	}

	if (!Digits())
	{
		return 0;
	}

	if (Peek(iLength) == '.')
	{
		++iLength;
		bFloat = true;

		if (!Digits())
		{
			return 0;
		}
	}

	if (Peek(iLength) == 'e' || Peek(iLength) == 'E')
	{
		++iLength;
		bFloat = true;

		if (Peek(iLength) == '+' || Peek(iLength) == '-')
		{
			++iLength;
		}

		if (!Digits())
		{
			return 0;
		}
	}

	// 12ab or 1EA7-7AC0 is a word, not a number
	return IsWordChar(Peek(iLength)) ? 0 : iLength;

} // NumberLength

//-----------------------------------------------------------------------------
/// reads one value, without looking for alternatives behind it
bool KJSONSample::Reader::ReadSingle(Value& value)
//-----------------------------------------------------------------------------
{
	if (!Skip())
	{
		return false;
	}

	if (AtEnd())
	{
		return Fail("unexpected end of the sample", m_iPos);
	}

	auto ch = Peek();

	switch (ch)
	{
		case '{':
			return ReadObject(value);

		case '[':
			return ReadArray(value);

		case '"':
		case '\'':
		{
			KString sString;

			if (!ReadString(sString))
			{
				return false;
			}

			if (sString.contains("...") || sString.contains(s_sEllipsis) || HasPlaceholder(sString))
			{
				m_bDocument = false;
			}

			value.schema.iTypes = Schema::String;
			value.literal       = Literal::String;
			value.jValue        = std::move(sString);
			return true;
		}

		case '<':
		{
			KString sName;
			return ReadPlaceholder(sName);
		}

		default:
			break;
	}

	if (SkipEllipsis())
	{
		return true;
	}

	bool bFloat;
	auto iLength = NumberLength(bFloat);

	if (iLength)
	{
		auto sNumber        = m_sText.substr(m_iPos, iLength);
		value.schema.iTypes = bFloat ? Schema::Number : Schema::Integer;
		value.literal       = bFloat ? Literal::Float : Literal::Integer;
		value.jValue        = LOrderedJSON::parse(sNumber.begin(), sNumber.end(), nullptr, false);
		m_iPos             += iLength;
		return true;
	}

	auto sWord = ReadWord();

	if (sWord.empty())
	{
		return Fail(kFormat("unexpected character '{}'", ch), m_iPos);
	}

	if (sWord == "true" || sWord == "false")
	{
		value.schema.iTypes = Schema::Boolean;
		value.literal       = Literal::Boolean;
		value.jValue        = (sWord == "true");
	}
	else if (sWord == "null")
	{
		// a null puts no constraint on the value
		value.literal = Literal::Null;
	}
	else
	{
		// the name of a type, or any other word for any value
		value.schema.iTypes = TypeFromName(sWord);
		m_bDocument         = false;
	}

	return true;

} // ReadSingle

//-----------------------------------------------------------------------------
/// reads one value, or alternatives separated by |
bool KJSONSample::Reader::ReadValue(Value& value)
//-----------------------------------------------------------------------------
{
	if (!ReadSingle(value))
	{
		return false;
	}

	std::vector<Value> Alternatives;

	for (;;)
	{
		if (!Skip())
		{
			return false;
		}

		if (Peek() != '|' || Peek(1) == '|')
		{
			break;
		}

		++m_iPos;

		if (Alternatives.empty())
		{
			Alternatives.push_back(std::move(value));
		}

		Alternatives.emplace_back();

		if (!ReadSingle(Alternatives.back()))
		{
			return false;
		}
	}

	if (Alternatives.empty())
	{
		return true;
	}

	m_bDocument         = false;
	value               = Value{};
	value.bAlternatives = true;

	auto First = Alternatives.front().literal;

	auto bEnum = std::all_of(Alternatives.begin(), Alternatives.end(), [First](const Value& Alternative)
	{
		return Alternative.literal == First;
	});

	if (bEnum && First != Literal::None && First != Literal::Null)
	{
		// literals of one type are the allowed values
		for (auto& Alternative : Alternatives)
		{
			if (std::find(value.schema.Enum.begin(), value.schema.Enum.end(), Alternative.jValue) == value.schema.Enum.end())
			{
				value.schema.Enum.push_back(std::move(Alternative.jValue));
			}
		}

		return true;
	}

	auto bFirst = true;

	for (auto& Alternative : Alternatives)
	{
		if (Alternative.literal == Literal::Null)
		{
			Alternative.schema.iTypes = Schema::Null;
		}

		if (bFirst)
		{
			value.schema = std::move(Alternative.schema);
			bFirst       = false;
		}
		else
		{
			value.schema = Merge(std::move(value.schema), Alternative.schema);
		}
	}

	return true;

} // ReadValue

//-----------------------------------------------------------------------------
bool KJSONSample::Reader::ReadArray(Value& value)
//-----------------------------------------------------------------------------
{
	auto iStart = m_iPos++;

	if (++m_iDepth > MaxDepth)
	{
		return Fail("the sample is nested too deep", iStart);
	}

	value.schema.iTypes = Schema::Array;
	value.jValue        = LOrderedJSON::array();

	for (;;)
	{
		if (!Skip())
		{
			return false;
		}

		if (AtEnd())
		{
			return Fail("array is not closed", iStart);
		}

		if (Peek() == ']')
		{
			++m_iPos;
			break;
		}

		auto bEllipsis = SkipEllipsis();

		if (!bEllipsis)
		{
			Value Element;

			if (!ReadValue(Element))
			{
				return false;
			}

			MergeInto(value.schema.Items, Element.schema);
			value.jValue.push_back(std::move(Element.jValue));
		}

		if (!SkipSeparator(']', bEllipsis, "expected , or ] in array"))
		{
			return false;
		}
	}

	--m_iDepth;
	return true;

} // ReadArray

//-----------------------------------------------------------------------------
/// reads an object, or alternatives in braces like {0|1}
bool KJSONSample::Reader::ReadObject(Value& value)
//-----------------------------------------------------------------------------
{
	auto iStart = m_iPos++;

	if (++m_iDepth > MaxDepth)
	{
		return Fail("the sample is nested too deep", iStart);
	}

	// reads what follows the opening brace as alternatives
	auto ReadAlternatives = [this, &value, iStart]()
	{
		m_iPos = iStart + 1;
		value  = Value{};

		if (!ReadValue(value) || !value.bAlternatives || !Skip() || Peek() != '}')
		{
			return false;
		}

		++m_iPos;
		--m_iDepth;
		return true;
	};

	value.schema.iTypes = Schema::Object;
	value.jValue        = LOrderedJSON::object();
	auto bFirst         = true;

	for (;;)
	{
		if (!Skip())
		{
			return false;
		}

		if (AtEnd())
		{
			return Fail("object is not closed", iStart);
		}

		auto ch = Peek();

		if (ch == '}')
		{
			++m_iPos;
			break;
		}

		auto bEllipsis = SkipEllipsis();

		if (!bEllipsis)
		{
			auto    iKey     = m_iPos;
			auto    bPattern = false;
			KString sKey;

			if (ch == '"' || ch == '\'')
			{
				if (!ReadString(sKey))
				{
					return false;
				}

				bPattern = IsPlaceholder(sKey);
			}
			else if (ch == '<')
			{
				if (!ReadPlaceholder(sKey))
				{
					return false;
				}

				bPattern = true;
			}
			else if (ch == '{' || ch == '[')
			{
				if (bFirst && ReadAlternatives())
				{
					return true;
				}

				return Fail("value without a key in an object", iKey);
			}
			else
			{
				sKey = ReadWord();

				if (sKey.empty())
				{
					return Fail(kFormat("expected a key, found '{}'", ch), iKey);
				}
			}

			if (!Skip())
			{
				return false;
			}

			if (bFirst && Peek() == '|')
			{
				// no key, but the first of alternatives in braces
				if (ReadAlternatives())
				{
					return true;
				}

				return m_sError.empty() ? Fail("expected } after alternatives", m_iPos) : false;
			}

			auto bOptional = false;

			if (Peek() == '?')
			{
				++m_iPos;
				bOptional = true;

				if (!Skip())
				{
					return false;
				}
			}

			if (Peek() != ':')
			{
				return Fail(kFormat("expected : after key '{}'", sKey), m_iPos);
			}

			++m_iPos;

			if (bPattern || bOptional)
			{
				m_bDocument = false;
			}

			bFirst = false;
			Value Member;

			if (!ReadValue(Member))
			{
				return false;
			}

			value.jValue[sKey] = std::move(Member.jValue);

			if (bPattern)
			{
				MergeInto(value.schema.Additional, Member.schema);
			}
			else if (IsDataKey(sKey))
			{
				MergeInto(value.schema.Additional, Member.schema);
				AddDataKey(value.schema, sKey);
			}
			else
			{
				auto it = std::find_if(value.schema.Properties.begin(), value.schema.Properties.end(), [&sKey](const Schema& Property)
				{
					return Property.sName == sKey;
				});

				if (it == value.schema.Properties.end())
				{
					Member.schema.sName     = std::move(sKey);
					Member.schema.bRequired = !bOptional;
					value.schema.Properties.push_back(std::move(Member.schema));
				}
				else
				{
					// the key is repeated in the sample
					auto bRequired = it->bRequired && !bOptional;
					*it            = Merge(std::move(*it), Member.schema);
					it->bRequired  = bRequired;
					m_bDocument    = false;
				}
			}
		}

		if (!SkipSeparator('}', bEllipsis, "expected , or } in object"))
		{
			return false;
		}
	}

	--m_iDepth;
	return true;

} // ReadObject

//-----------------------------------------------------------------------------
bool KJSONSample::Reader::Read(Schema& schema)
//-----------------------------------------------------------------------------
{
	if (!Skip())
	{
		return false;
	}

	if (Peek() != '{' && Peek() != '[')
	{
		return Fail("a sample starts with { or [", m_iPos);
	}

	Value value;

	// alternatives are not searched behind the sample, the text there is not part of it
	if (!ReadSingle(value))
	{
		return false;
	}

	schema      = std::move(value.schema);
	m_jDocument = std::move(value.jValue);
	return true;

} // Read

//-----------------------------------------------------------------------------
std::size_t KJSONSample::Add(KStringView sSample)
//-----------------------------------------------------------------------------
{
	Reader Sample(sSample);
	Schema schema;

	if (!Sample.Read(schema))
	{
		m_sError     = Sample.GetError();
		m_iErrorLine = 1 + static_cast<std::size_t>(std::count(sSample.begin(), sSample.begin() + std::min(Sample.GetPos(), sSample.size()), '\n'));
		return 0;
	}

	m_sError.clear();
	m_iErrorLine = 0;
	m_Schema     = m_iSamples ? Merge(std::move(m_Schema), schema) : std::move(schema);
	++m_iSamples;

	if (Sample.IsDocument())
	{
		m_jExamples.push_back(std::move(Sample.GetDocument()));
	}

	return Sample.GetPos();

} // Add

//-----------------------------------------------------------------------------
KString KJSONSample::GetSchema(bool bPretty) const
//-----------------------------------------------------------------------------
{
	auto jSchema = LOrderedJSON::object();

	jSchema["$schema"] = "https://json-schema.org/draft/2020-12/schema";

	AddKeywords(jSchema, m_Schema);

	if (!m_jExamples.empty())
	{
		jSchema["examples"] = m_jExamples;
	}

	// a string of a sample may not be valid UTF-8
	return jSchema.dump(bPretty ? 1 : -1, '\t', false, LOrderedJSON::error_handler_t::replace);

} // GetSchema

#ifdef DEKAF2_REPEAT_CONSTEXPR_VARIABLE
constexpr std::size_t KJSONSample::MaxDepth;
#endif

DEKAF2_NAMESPACE_END
