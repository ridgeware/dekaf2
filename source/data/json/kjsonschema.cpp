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

#include <dekaf2/data/json/kjsonschema.h>
#include <dekaf2/core/format/kformat.h>
#include <dekaf2/core/strings/kutf.h>
#include <dekaf2/core/types/kctype.h>
#include <dekaf2/core/types/kfrozen.h>
#include <dekaf2/containers/associative/kassociative.h>
#include <dekaf2/time/clock/ktime.h>
#include <dekaf2/web/url/kurlencode.h>
#include <array>
#include <cfloat>
#include <cmath>
#include <functional>
#include <unordered_map>

DEKAF2_NAMESPACE_BEGIN

namespace {

// the types of the keyword type, as bits
enum Type : std::uint8_t
{
	Null    = 1 << 0,
	Boolean = 1 << 1,
	Object  = 1 << 2,
	Array   = 1 << 3,
	String  = 1 << 4,
	Number  = 1 << 5,
	Integer = 1 << 6
};

struct TypeName
{
	KStringView  sName;
	KStringView  sWithArticle;
	std::uint8_t iType;
};

constexpr std::array<TypeName, 7> s_TypeNames
{{
	{ "null"   , "null"       , Type::Null    },
	{ "boolean", "a boolean"  , Type::Boolean },
	{ "object" , "an object"  , Type::Object  },
	{ "array"  , "an array"   , Type::Array   },
	{ "string" , "a string"   , Type::String  },
	{ "number" , "a number"   , Type::Number  },
	{ "integer", "an integer" , Type::Integer }
}};

enum class Keyword
{
	Unknown,
	Type,
	Enum,
	Const,
	Minimum,
	Maximum,
	ExclusiveMinimum,
	ExclusiveMaximum,
	MultipleOf,
	MinLength,
	MaxLength,
	Pattern,
	Format,
	MinItems,
	MaxItems,
	UniqueItems,
	PrefixItems,
	Items,
	Contains,
	MinContains,
	MaxContains,
	MinProperties,
	MaxProperties,
	Required,
	Properties,
	PatternProperties,
	AdditionalProperties,
	PropertyNames,
	DependentRequired,
	DependentSchemas,
	AllOf,
	AnyOf,
	OneOf,
	Not,
	If,
	Then,
	Else,
	Ref,
	Definitions,
	Id,
	OldId,
	Schema,
	Annotation,
	Anchor,
	Unsupported,
	AdditionalItems,
	Dependencies
};

//-----------------------------------------------------------------------------
Keyword GetKeyword(KStringView sKeyword)
//-----------------------------------------------------------------------------
{
#ifdef DEKAF2_HAS_FROZEN
	static constexpr std::pair<KStringView, Keyword> s_Keywords[]
#else
	static const std::unordered_map<KStringView, Keyword> s_KeywordMap
#endif
	{
		{ "type"_ksv                 , Keyword::Type                 },
		{ "enum"_ksv                 , Keyword::Enum                 },
		{ "const"_ksv                , Keyword::Const                },
		{ "minimum"_ksv              , Keyword::Minimum              },
		{ "maximum"_ksv              , Keyword::Maximum              },
		{ "exclusiveMinimum"_ksv     , Keyword::ExclusiveMinimum     },
		{ "exclusiveMaximum"_ksv     , Keyword::ExclusiveMaximum     },
		{ "multipleOf"_ksv           , Keyword::MultipleOf           },
		{ "minLength"_ksv            , Keyword::MinLength            },
		{ "maxLength"_ksv            , Keyword::MaxLength            },
		{ "pattern"_ksv              , Keyword::Pattern              },
		{ "format"_ksv               , Keyword::Format               },
		{ "minItems"_ksv             , Keyword::MinItems             },
		{ "maxItems"_ksv             , Keyword::MaxItems             },
		{ "uniqueItems"_ksv          , Keyword::UniqueItems          },
		{ "prefixItems"_ksv          , Keyword::PrefixItems          },
		{ "items"_ksv                , Keyword::Items                },
		{ "contains"_ksv             , Keyword::Contains             },
		{ "minContains"_ksv          , Keyword::MinContains          },
		{ "maxContains"_ksv          , Keyword::MaxContains          },
		{ "minProperties"_ksv        , Keyword::MinProperties        },
		{ "maxProperties"_ksv        , Keyword::MaxProperties        },
		{ "required"_ksv             , Keyword::Required             },
		{ "properties"_ksv           , Keyword::Properties           },
		{ "patternProperties"_ksv    , Keyword::PatternProperties    },
		{ "additionalProperties"_ksv , Keyword::AdditionalProperties },
		{ "propertyNames"_ksv        , Keyword::PropertyNames        },
		{ "dependentRequired"_ksv    , Keyword::DependentRequired    },
		{ "dependentSchemas"_ksv     , Keyword::DependentSchemas     },
		{ "allOf"_ksv                , Keyword::AllOf                },
		{ "anyOf"_ksv                , Keyword::AnyOf                },
		{ "oneOf"_ksv                , Keyword::OneOf                },
		{ "not"_ksv                  , Keyword::Not                  },
		{ "if"_ksv                   , Keyword::If                   },
		{ "then"_ksv                 , Keyword::Then                 },
		{ "else"_ksv                 , Keyword::Else                 },
		{ "$ref"_ksv                 , Keyword::Ref                  },
		{ "$defs"_ksv                , Keyword::Definitions          },
		{ "definitions"_ksv          , Keyword::Definitions          },
		{ "$id"_ksv                  , Keyword::Id                   },
		{ "id"_ksv                   , Keyword::OldId                },
		{ "$schema"_ksv              , Keyword::Schema               },
		{ "$comment"_ksv             , Keyword::Annotation           },
		{ "title"_ksv                , Keyword::Annotation           },
		{ "description"_ksv          , Keyword::Annotation           },
		{ "default"_ksv              , Keyword::Annotation           },
		{ "examples"_ksv             , Keyword::Annotation           },
		{ "deprecated"_ksv           , Keyword::Annotation           },
		{ "readOnly"_ksv             , Keyword::Annotation           },
		{ "writeOnly"_ksv            , Keyword::Annotation           },
		{ "contentEncoding"_ksv      , Keyword::Annotation           },
		{ "contentMediaType"_ksv     , Keyword::Annotation           },
		{ "contentSchema"_ksv        , Keyword::Annotation           },
		{ "$anchor"_ksv              , Keyword::Anchor               },
		{ "$dynamicAnchor"_ksv       , Keyword::Anchor               },
		{ "$vocabulary"_ksv          , Keyword::Anchor               },
		{ "$dynamicRef"_ksv          , Keyword::Unsupported          },
		{ "$recursiveRef"_ksv        , Keyword::Unsupported          },
		{ "unevaluatedProperties"_ksv, Keyword::Unsupported          },
		{ "unevaluatedItems"_ksv     , Keyword::Unsupported          },
		{ "additionalItems"_ksv      , Keyword::AdditionalItems      },
		{ "dependencies"_ksv         , Keyword::Dependencies         },
	};

#ifdef DEKAF2_HAS_FROZEN
	static constexpr auto s_KeywordMap = frozen::make_unordered_map(s_Keywords);
#endif

	auto it = s_KeywordMap.find(sKeyword);

	if (it != s_KeywordMap.end())
	{
		return it->second;
	}

	return Keyword::Unknown;

} // GetKeyword

//-----------------------------------------------------------------------------
const LJSON& ToLJSON(const KJSON& json)
//-----------------------------------------------------------------------------
{
#ifdef DEKAF2_WRAPPED_KJSON
	return json.ToBase();
#else
	return json;
#endif
}

//-----------------------------------------------------------------------------
// adds a token to a JSON Pointer
void AppendToken(KString& sPointer, KStringView sToken)
//-----------------------------------------------------------------------------
{
	sPointer += '/';

	for (auto ch : sToken)
	{
		switch (ch)
		{
			case '~':
				sPointer += "~0";
				break;

			case '/':
				sPointer += "~1";
				break;

			default:
				sPointer += ch;
				break;
		}
	}

} // AppendToken

//-----------------------------------------------------------------------------
KString JoinPointer(KStringView sPointer, KStringView sToken)
//-----------------------------------------------------------------------------
{
	KString sJoined(sPointer);
	AppendToken(sJoined, sToken);
	return sJoined;
}

//-----------------------------------------------------------------------------
KString JoinPointer(KStringView sPointer, std::size_t iIndex)
//-----------------------------------------------------------------------------
{
	return kFormat("{}/{}", sPointer, iIndex);
}

//-----------------------------------------------------------------------------
// a number is an integer when it has no fraction, whatever its notation
bool IsInteger(const LJSON& jValue)
//-----------------------------------------------------------------------------
{
	if (jValue.is_number_float())
	{
		auto dValue = jValue.get<double>();
		return std::isfinite(dValue) && dValue == std::floor(dValue);
	}

	return jValue.is_number_integer();
}

//-----------------------------------------------------------------------------
// the types of a value as bits
std::uint8_t GetTypes(const LJSON& jValue)
//-----------------------------------------------------------------------------
{
	switch (jValue.type())
	{
		case LJSON::value_t::null:
			return Type::Null;

		case LJSON::value_t::boolean:
			return Type::Boolean;

		case LJSON::value_t::object:
			return Type::Object;

		case LJSON::value_t::array:
			return Type::Array;

		case LJSON::value_t::string:
			return Type::String;

		case LJSON::value_t::number_integer:
		case LJSON::value_t::number_unsigned:
			return Type::Number | Type::Integer;

		case LJSON::value_t::number_float:
			return IsInteger(jValue) ? (Type::Number | Type::Integer) : Type::Number;

		case LJSON::value_t::binary:
		case LJSON::value_t::discarded:
			break;
	}

	return 0;

} // GetTypes

//-----------------------------------------------------------------------------
// the type of a value for a message
KStringView GetTypeName(const LJSON& jValue)
//-----------------------------------------------------------------------------
{
	auto iTypes = GetTypes(jValue);

	// an integer is also a number: the last match is the most specific
	KStringView sName = "no JSON value";

	for (const auto& Name : s_TypeNames)
	{
		if (iTypes & Name.iType)
		{
			sName = Name.sWithArticle;
		}
	}

	return sName;

} // GetTypeName

//-----------------------------------------------------------------------------
// the types of a schema for a message, like "a string or an integer"
KString ListTypes(std::uint8_t iTypes)
//-----------------------------------------------------------------------------
{
	if (iTypes & Type::Number)
	{
		// a number includes the integers
		iTypes &= static_cast<std::uint8_t>(~Type::Integer);
	}

	std::vector<KStringView> Names;

	for (const auto& Name : s_TypeNames)
	{
		if (iTypes & Name.iType)
		{
			Names.push_back(Name.sWithArticle);
		}
	}

	KString sList;

	for (std::size_t i = 0; i < Names.size(); ++i)
	{
		if (i > 0)
		{
			sList += (i + 1 == Names.size()) ? " or " : ", ";
		}

		sList += Names[i];
	}

	return sList;

} // ListTypes

//-----------------------------------------------------------------------------
// a value for a message, cut when it is long
KString Show(const LJSON& jValue)
//-----------------------------------------------------------------------------
{
	static constexpr std::size_t iMaxLength = 60;

	KString sValue = jValue.dump(-1, ' ', false, LJSON::error_handler_t::replace);

	if (sValue.size() > iMaxLength)
	{
		auto iLength = iMaxLength;

		// do not cut inside a UTF-8 sequence
		while (iLength > 0 && (static_cast<unsigned char>(sValue[iLength]) & 0xc0) == 0x80)
		{
			--iLength;
		}

		sValue.resize(iLength);
		sValue += "...";
	}

	return sValue;

} // Show

//-----------------------------------------------------------------------------
// the values of a list for a message
KString ShowList(const LJSON& jList)
//-----------------------------------------------------------------------------
{
	static constexpr std::size_t iMaxValues = 12;

	KString     sList;
	std::size_t iCount = 0;

	for (const auto& jValue : jList)
	{
		if (iCount > 0)
		{
			sList += ", ";
		}

		if (++iCount > iMaxValues)
		{
			sList += "...";
			break;
		}

		sList += Show(jValue);
	}

	return sList;

} // ShowList

//-----------------------------------------------------------------------------
// reads a count like the value of minLength: an integer that is not negative, in any notation
bool GetCount(const LJSON& jValue, std::size_t& iCount)
//-----------------------------------------------------------------------------
{
	if (jValue.is_number_unsigned())
	{
		iCount = static_cast<std::size_t>(jValue.get<std::uint64_t>());
		return true;
	}

	if (jValue.is_number_integer())
	{
		auto iValue = jValue.get<std::int64_t>();

		if (iValue < 0)
		{
			return false;
		}

		iCount = static_cast<std::size_t>(iValue);
		return true;
	}

	if (jValue.is_number_float())
	{
		auto dValue = jValue.get<double>();

		// 2^53, up to which a double holds every integer
		if (dValue < 0 || dValue > 9007199254740992.0 || dValue != std::floor(dValue))
		{
			return false;
		}

		iCount = static_cast<std::size_t>(dValue);
		return true;
	}

	return false;

} // GetCount

//-----------------------------------------------------------------------------
bool IsMultipleOf(const LJSON& jValue, const LJSON& jDivisor)
//-----------------------------------------------------------------------------
{
	if (jValue.is_number_integer() && jDivisor.is_number_integer())
	{
		// the divisor is positive, so the magnitudes decide
		auto iDivisor = jDivisor.is_number_unsigned()
			? jDivisor.get<std::uint64_t>()
			: static_cast<std::uint64_t>(jDivisor.get<std::int64_t>());

		std::uint64_t iMagnitude;

		if (jValue.is_number_unsigned())
		{
			iMagnitude = jValue.get<std::uint64_t>();
		}
		else
		{
			auto iValue = jValue.get<std::int64_t>();
			// written this way the smallest integer does not overflow
			iMagnitude  = (iValue < 0) ? static_cast<std::uint64_t>(-(iValue + 1)) + 1 : static_cast<std::uint64_t>(iValue);
		}

		return iMagnitude % iDivisor == 0;
	}

	auto dValue   = jValue.get<double>();
	auto dDivisor = jDivisor.get<double>();

	if (IsInteger(jValue) && IsInteger(jDivisor))
	{
		// integers in floating point notation, like 1e20: their remainder is exact
		return std::fmod(dValue, dDivisor) == 0;
	}

	auto dQuotient = dValue / dDivisor;

	if (!std::isfinite(dQuotient))
	{
		// the quotient is too large for a double, the remainder is not
		return std::fmod(dValue, dDivisor) == 0;
	}

	// 0.3 / 0.1 is not 3 in binary floating point: accept what differs by rounding only
	return std::fabs(dQuotient - std::nearbyint(dQuotient)) <= std::fabs(dQuotient) * 2 * DBL_EPSILON;

} // IsMultipleOf

//-----------------------------------------------------------------------------
// a date and time of RFC 3339: YYYY-MM-DDThh:mm:ss, an optional fraction, and Z or an offset
bool IsDateTime(KStringView sValue)
//-----------------------------------------------------------------------------
{
	// the shortest form is 2026-12-07T15:30:00Z
	if (sValue.size() < 20)
	{
		return false;
	}

	// the format for kParseTimestamp() follows the form of the value
	KString sFormat = "YYYY-MM-DD";

	if (sValue[10] != 'T' && sValue[10] != 't')
	{
		return false;
	}

	sFormat += sValue[10];
	sFormat += "hh:mm:ss";

	std::size_t iPos = 19;

	if (sValue[iPos] == '.')
	{
		sFormat += '.';
		++iPos;

		auto iStart = iPos;

		while (iPos < sValue.size() && KASCII::kIsDigit(sValue[iPos]))
		{
			sFormat += 'S';
			++iPos;
		}

		if (iPos == iStart)
		{
			return false;
		}
	}

	switch (sValue.size() - iPos)
	{
		case 1:
			sFormat += 'Z';
			break;

		case 6:
			sFormat += "ZZZ:ZZ";
			break;

		default:
			return false;
	}

	auto Parsed = kParseTimestamp(sFormat, sValue);

	if (!Parsed.ok())
	{
		return false;
	}

	if (sValue[17] == '6')
	{
		// a leap second is the last second of a day in UTC: it converts to midnight
		KUTCTime UTC(Parsed);

		if (UTC.hours().count() != 0 || UTC.minutes().count() != 0 || UTC.seconds().count() != 0)
		{
			return false;
		}
	}

	return true;

} // IsDateTime

} // end of anonymous namespace

//-----------------------------------------------------------------------------
struct KJSONSchema::Builder
//-----------------------------------------------------------------------------
{
	// schemas nested deeper than this, also through references, make a schema unusable
	static constexpr std::size_t MaxSchemaDepth { 256 };

	Builder(const LJSON& jSchema)
	: jRoot(jSchema)
	{
	}

	const LJSON&                  jRoot;
	// the nodes by the JSON Pointer of their schema
	KUnorderedMap<KString, Index> Known;
	std::size_t                   iDepth    { 0 };
	// before draft 2019-09 the keywords next to a $ref were ignored
	bool                          bRefAlone { false };
	// up to draft-04 the keyword $id was id
	bool                          bOldId    { false };

}; // Builder

//-----------------------------------------------------------------------------
struct KJSONSchema::Context
//-----------------------------------------------------------------------------
{
	Context(Findings& Found, std::size_t iMaxFindings, bool bCollect)
	: Found(Found)
	, iMaxFindings(iMaxFindings)
	, bCollect(bCollect)
	{
	}

	//-----------------------------------------------------------------------------
	/// true when only the result counts, and a check may stop at the first violation
	bool Quiet() const
	//-----------------------------------------------------------------------------
	{
		return !bCollect || Found.size() >= iMaxFindings;
	}

	//-----------------------------------------------------------------------------
	void Add(KStringView sSchemaPointer, KStringView sKeyword, KString sMessage)
	//-----------------------------------------------------------------------------
	{
		if (!Quiet())
		{
			Finding NewFinding;
			NewFinding.sPointer       = sPointer;
			NewFinding.sSchemaPointer = sSchemaPointer;

			if (!sKeyword.empty())
			{
				AppendToken(NewFinding.sSchemaPointer, sKeyword);
			}

			NewFinding.sMessage = std::move(sMessage);
			Found.push_back(std::move(NewFinding));
		}
	}

	//-----------------------------------------------------------------------------
	/// steps into a property of the document
	/// @return what Leave() needs
	std::size_t Enter(KStringView sName)
	//-----------------------------------------------------------------------------
	{
		auto iSize = sPointer.size();

		if (bCollect)
		{
			AppendToken(sPointer, sName);
		}

		return iSize;
	}

	//-----------------------------------------------------------------------------
	/// steps into an element of the document
	/// @return what Leave() needs
	std::size_t Enter(std::size_t iIndex)
	//-----------------------------------------------------------------------------
	{
		auto iSize = sPointer.size();

		if (bCollect)
		{
			sPointer += '/';
			sPointer += KString::to_string(iIndex);
		}

		return iSize;
	}

	//-----------------------------------------------------------------------------
	void Leave(std::size_t iSize)
	//-----------------------------------------------------------------------------
	{
		sPointer.resize(iSize);
	}

	Findings&   Found;
	std::size_t iMaxFindings;
	// false when only the result counts
	bool        bCollect;
	// the too deep nesting is reported once
	bool        bTooDeep { false };
	// true while the first violation of an alternative is looked up: alternatives inside of it
	// are then reported without such a lookup, which else would multiply with every level
	bool        bBrief   { false };
	std::size_t iDepth   { 0 };
	// the place in the document
	KString     sPointer;

}; // Context

//-----------------------------------------------------------------------------
struct KJSONSchema::Traits
//-----------------------------------------------------------------------------
{
	/// a property that permits one value only, which the node iHolder has as const or enum
	struct Single
	{
		KString sName;
		Index   iHolder;
	};

	std::uint8_t         iTypes { 0 };
	std::vector<Single>  Singles;
	std::vector<KString> Required;
	bool                 bRuledOut { false };

}; // Traits

//-----------------------------------------------------------------------------
KJSONSchema::KJSONSchema()
//-----------------------------------------------------------------------------
{
	AddError("", "there is no schema");
}

//-----------------------------------------------------------------------------
KJSONSchema::KJSONSchema(const KJSON& jSchema)
//-----------------------------------------------------------------------------
{
	Build(ToLJSON(jSchema));
}

//-----------------------------------------------------------------------------
void KJSONSchema::Parse(KStringView sSchema)
//-----------------------------------------------------------------------------
{
	LJSON   jSchema;
	KString sError;

	if (kjson::Parse(jSchema, sSchema, sError))
	{
		Build(jSchema);
	}
	else
	{
		AddError("", kFormat("the schema is no JSON: {}", sError));
	}
}

//-----------------------------------------------------------------------------
void KJSONSchema::AddError(KStringView sPointer, KString sMessage)
//-----------------------------------------------------------------------------
{
	Finding Error;
	Error.sPointer = sPointer;
	Error.sMessage = std::move(sMessage);
	m_Errors.push_back(std::move(Error));
}

//-----------------------------------------------------------------------------
void KJSONSchema::AddNote(KStringView sPointer, KString sMessage)
//-----------------------------------------------------------------------------
{
	Finding Note;
	Note.sPointer = sPointer;
	Note.sMessage = std::move(sMessage);
	m_Notes.push_back(std::move(Note));
}

//-----------------------------------------------------------------------------
void KJSONSchema::Build(const LJSON& jSchema)
//-----------------------------------------------------------------------------
{
	Builder Build(jSchema);

	if (jSchema.is_object())
	{
		auto it = jSchema.find("$schema");

		if (it != jSchema.end() && it->is_string())
		{
			const auto& sDialect = it->get_ref<const KString&>();

			if (!sDialect.contains("2020-12"))
			{
				Build.bOldId    = sDialect.contains("draft-03") || sDialect.contains("draft-04");
				Build.bRefAlone = Build.bOldId || sDialect.contains("draft-06") || sDialect.contains("draft-07");

				AddNote("/$schema", kFormat("the schema names the dialect {}, it is read with the rules of draft 2020-12", sDialect));
			}
		}
	}

	DEKAF2_TRY
	{
		Compile(Build, jSchema, "");

		if (m_Errors.empty())
		{
			FindReferenceCycles();
		}
	}
	DEKAF2_CATCH (const std::exception& ex)
	{
		AddError("", kFormat("the schema cannot be read: {}", ex.what()));
	}

	if (!m_Errors.empty())
	{
		// a schema with errors is never run
		m_Nodes.clear();
		m_Patterns.clear();
	}

} // Build

//-----------------------------------------------------------------------------
KJSONSchema::Index KJSONSchema::Compile(Builder& Build, const LJSON& jSchema, KStringView sPointer)
//-----------------------------------------------------------------------------
{
	auto it = Build.Known.find(sPointer);

	if (it != Build.Known.end())
	{
		// this schema is translated already, or is on the way: a reference to an enclosing schema
		return it->second;
	}

	auto iNode = static_cast<Index>(m_Nodes.size());
	m_Nodes.emplace_back();
	Build.Known.insert({ KString(sPointer), iNode });

	// a deque keeps this reference valid while the subschemas are added
	auto& Schema    = m_Nodes[iNode];
	Schema.sPointer = sPointer;

	if (jSchema.is_boolean())
	{
		Schema.bNever = !jSchema.get<bool>();
	}
	else if (!jSchema.is_object())
	{
		AddError(sPointer, kFormat("a schema has to be an object or a boolean, this is {}", GetTypeName(jSchema)));
	}
	else if (Build.iDepth >= Builder::MaxSchemaDepth)
	{
		AddError(sPointer, kFormat("the schema is nested deeper than {} levels", Builder::MaxSchemaDepth));
	}
	else
	{
		++Build.iDepth;

		for (auto itKeyword = jSchema.begin(); itKeyword != jSchema.end(); ++itKeyword)
		{
			CompileKeyword(Build, Schema, jSchema, itKeyword.key(), itKeyword.value());
		}

		--Build.iDepth;

		// the properties are searched by name
		std::sort(Schema.Properties.begin(), Schema.Properties.end(), [](const Property& left, const Property& right)
		{
			return left.sName < right.sName;
		});
	}

	return iNode;

} // Compile

//-----------------------------------------------------------------------------
KJSONSchema::Index KJSONSchema::CompileChild(Builder& Build, const Node& Schema, KStringView sKeyword, const LJSON& jValue)
//-----------------------------------------------------------------------------
{
	return Compile(Build, jValue, JoinPointer(Schema.sPointer, sKeyword));
}

//-----------------------------------------------------------------------------
bool KJSONSchema::CompileList(Builder& Build, const Node& Schema, KStringView sKeyword, const LJSON& jValue, std::vector<Index>& List)
//-----------------------------------------------------------------------------
{
	auto sPointer = JoinPointer(Schema.sPointer, sKeyword);

	if (!jValue.is_array())
	{
		AddError(sPointer, kFormat("{} has to be a list of schemas", sKeyword));
		return false;
	}

	std::size_t iIndex = 0;

	for (const auto& jSchema : jValue)
	{
		List.push_back(Compile(Build, jSchema, JoinPointer(sPointer, iIndex++)));
	}

	return true;

} // CompileList

//-----------------------------------------------------------------------------
bool KJSONSchema::CompileProperties(Builder& Build, const Node& Schema, KStringView sKeyword, const LJSON& jValue, std::vector<Property>& List)
//-----------------------------------------------------------------------------
{
	auto sPointer = JoinPointer(Schema.sPointer, sKeyword);

	if (!jValue.is_object())
	{
		AddError(sPointer, kFormat("{} has to be an object with a schema for each name", sKeyword));
		return false;
	}

	for (auto it = jValue.begin(); it != jValue.end(); ++it)
	{
		List.push_back({ it.key(), Compile(Build, it.value(), JoinPointer(sPointer, it.key())) });
	}

	return true;

} // CompileProperties

//-----------------------------------------------------------------------------
KJSONSchema::Index KJSONSchema::CompilePattern(const KString& sExpression, KStringView sPointer)
//-----------------------------------------------------------------------------
{
	KRegex Regex(sExpression, KRegex::Syntax::ECMAScript);

	if (!Regex.Good())
	{
		AddError(sPointer, kFormat("the pattern {} does not compile: {}", sExpression, Regex.Error()));
	}

	auto iPattern = static_cast<Index>(m_Patterns.size());
	m_Patterns.push_back({ std::move(Regex), sExpression });

	return iPattern;

} // CompilePattern

//-----------------------------------------------------------------------------
KJSONSchema::Index KJSONSchema::Resolve(Builder& Build, KStringView sReference, KStringView sPointer)
//-----------------------------------------------------------------------------
{
	if (!sReference.starts_with('#'))
	{
		AddError(sPointer, kFormat("the reference {} leads out of this document, which is not supported", sReference));
		return None;
	}

	// the fragment of a URI is percent-encoded
	auto sFragment = kUrlDecode(sReference.substr(1));

	if (!sFragment.empty() && !sFragment.starts_with('/'))
	{
		AddError(sPointer, kFormat("the reference {} names an anchor, which is not supported", sReference));
		return None;
	}

	std::reference_wrapper<const LJSON> jTarget(Build.jRoot);
	// the pointer is built anew, so that one schema has one pointer however a reference spells it
	KString     sTargetPointer;
	KStringView sRest(sFragment);

	while (!sRest.empty())
	{
		// every token starts with a slash
		sRest.remove_prefix(1);

		auto    iEnd = sRest.find('/');
		KString sToken(sRest.substr(0, iEnd));

		sRest.remove_prefix(sToken.size());
		sToken.Replace("~1", "/");
		sToken.Replace("~0", "~");

		const LJSON& jCurrent = jTarget;
		bool         bFound   = false;

		if (jCurrent.is_object())
		{
			auto it = jCurrent.find(sToken);

			if (it != jCurrent.end())
			{
				jTarget = std::cref(*it);
				bFound  = true;
			}
		}
		else if (jCurrent.is_array() && !sToken.empty() && sToken.size() < 10)
		{
			std::size_t iIndex    = 0;
			bool        bIsNumber = true;

			for (auto ch : sToken)
			{
				bIsNumber = bIsNumber && KASCII::kIsDigit(ch);
				iIndex    = iIndex * 10 + static_cast<std::size_t>(ch - '0');
			}

			if (bIsNumber && iIndex < jCurrent.size())
			{
				jTarget = std::cref(jCurrent[iIndex]);
				bFound  = true;
			}
		}

		if (!bFound)
		{
			AddError(sPointer, kFormat("the reference {} leads to nothing", sReference));
			return None;
		}

		AppendToken(sTargetPointer, sToken);
	}

	return Compile(Build, jTarget, sTargetPointer);

} // Resolve

//-----------------------------------------------------------------------------
void KJSONSchema::CompileKeyword(Builder& Build, Node& Schema, const LJSON& jSchema, const KString& sKeyword, const LJSON& jValue)
//-----------------------------------------------------------------------------
{
	//-----------------------------------------------------------------------------
	auto Pointer = [&Schema, &sKeyword]() -> KString
	//-----------------------------------------------------------------------------
	{
		return JoinPointer(Schema.sPointer, sKeyword);
	};

	//-----------------------------------------------------------------------------
	auto SetCount = [&](std::size_t& iCount)
	//-----------------------------------------------------------------------------
	{
		if (!GetCount(jValue, iCount))
		{
			AddError(Pointer(), kFormat("{} has to be an integer that is not negative", sKeyword));
		}
	};

	//-----------------------------------------------------------------------------
	auto SetNumber = [&](LJSON& jNumber)
	//-----------------------------------------------------------------------------
	{
		if (jValue.is_number())
		{
			jNumber = jValue;
		}
		else if (jValue.is_boolean())
		{
			AddError(Pointer(), kFormat("a boolean {} is from draft-04, in draft 2020-12 it is the limit itself", sKeyword));
		}
		else
		{
			AddError(Pointer(), kFormat("{} has to be a number", sKeyword));
		}
	};

	//-----------------------------------------------------------------------------
	auto SetNames = [&](const LJSON& jNames, KStringView sPointer, std::vector<KString>& Names)
	//-----------------------------------------------------------------------------
	{
		bool bGood = jNames.is_array();

		if (bGood)
		{
			for (const auto& jName : jNames)
			{
				if (jName.is_string())
				{
					Names.push_back(jName.get_ref<const KString&>());
				}
				else
				{
					bGood = false;
				}
			}
		}

		if (!bGood)
		{
			AddError(sPointer, kFormat("{} has to be a list of property names", sKeyword));
		}
	};

	switch (GetKeyword(sKeyword))
	{
		case Keyword::Type:
		{
			//-----------------------------------------------------------------------------
			auto AddType = [&](const LJSON& jName)
			//-----------------------------------------------------------------------------
			{
				if (jName.is_string())
				{
					for (const auto& Name : s_TypeNames)
					{
						if (Name.sName == jName.get_ref<const KString&>())
						{
							Schema.iTypes |= Name.iType;
							return;
						}
					}
				}

				AddError(Pointer(), kFormat("{} is no type", Show(jName)));
			};

			if (jValue.is_array())
			{
				for (const auto& jName : jValue)
				{
					AddType(jName);
				}
			}
			else
			{
				AddType(jValue);
			}
			break;
		}

		case Keyword::Enum:
			if (jValue.is_array())
			{
				Schema.Enum     = jValue;
				Schema.bHasEnum = true;
			}
			else
			{
				AddError(Pointer(), "enum has to be a list of values");
			}
			break;

		case Keyword::Const:
			Schema.Const     = jValue;
			Schema.bHasConst = true;
			break;

		case Keyword::Minimum:
			SetNumber(Schema.Minimum);
			break;

		case Keyword::Maximum:
			SetNumber(Schema.Maximum);
			break;

		case Keyword::ExclusiveMinimum:
			SetNumber(Schema.ExclusiveMinimum);
			break;

		case Keyword::ExclusiveMaximum:
			SetNumber(Schema.ExclusiveMaximum);
			break;

		case Keyword::MultipleOf:
			if (jValue.is_number() && jValue.get<double>() > 0)
			{
				Schema.MultipleOf = jValue;
			}
			else
			{
				AddError(Pointer(), "multipleOf has to be a number greater than 0");
			}
			break;

		case Keyword::MinLength:
			SetCount(Schema.iMinLength);
			break;

		case Keyword::MaxLength:
			SetCount(Schema.iMaxLength);
			break;

		case Keyword::Pattern:
			if (jValue.is_string())
			{
				Schema.iPattern = CompilePattern(jValue.get_ref<const KString&>(), Pointer());
			}
			else
			{
				AddError(Pointer(), "pattern has to be a string");
			}
			break;

		case Keyword::Format:
			if (!jValue.is_string())
			{
				AddError(Pointer(), "format has to be a string");
			}
			else if (jValue.get_ref<const KString&>() == "date-time")
			{
				Schema.StringFormat = Format::DateTime;
			}
			else
			{
				AddNote(Pointer(), kFormat("the format {} is not known and is not checked", jValue.get_ref<const KString&>()));
			}
			break;

		case Keyword::MinItems:
			SetCount(Schema.iMinItems);
			break;

		case Keyword::MaxItems:
			SetCount(Schema.iMaxItems);
			break;

		case Keyword::UniqueItems:
			if (jValue.is_boolean())
			{
				Schema.bUniqueItems = jValue.get<bool>();
			}
			else
			{
				AddError(Pointer(), "uniqueItems has to be a boolean");
			}
			break;

		case Keyword::PrefixItems:
			CompileList(Build, Schema, sKeyword, jValue, Schema.PrefixItems);
			break;

		case Keyword::Items:
			if (jValue.is_array())
			{
				AddError(Pointer(), "items as a list is from an older draft, in draft 2020-12 the list is prefixItems");
			}
			else
			{
				Schema.iItems = CompileChild(Build, Schema, sKeyword, jValue);
			}
			break;

		case Keyword::Contains:
			Schema.iContains = CompileChild(Build, Schema, sKeyword, jValue);
			break;

		case Keyword::MinContains:
			SetCount(Schema.iMinContains);
			break;

		case Keyword::MaxContains:
			SetCount(Schema.iMaxContains);
			break;

		case Keyword::MinProperties:
			SetCount(Schema.iMinProperties);
			break;

		case Keyword::MaxProperties:
			SetCount(Schema.iMaxProperties);
			break;

		case Keyword::Required:
			SetNames(jValue, Pointer(), Schema.Required);
			break;

		case Keyword::Properties:
			CompileProperties(Build, Schema, sKeyword, jValue, Schema.Properties);
			break;

		case Keyword::PatternProperties:
		{
			auto sPointer = Pointer();

			if (!jValue.is_object())
			{
				AddError(sPointer, "patternProperties has to be an object with a schema for each pattern");
				break;
			}

			for (auto it = jValue.begin(); it != jValue.end(); ++it)
			{
				auto sPatternPointer = JoinPointer(sPointer, it.key());
				auto iPattern        = CompilePattern(it.key(), sPatternPointer);

				Schema.PatternProperties.push_back({ iPattern, Compile(Build, it.value(), sPatternPointer) });
			}
			break;
		}

		case Keyword::AdditionalProperties:
			Schema.iAdditionalProperties = CompileChild(Build, Schema, sKeyword, jValue);
			break;

		case Keyword::PropertyNames:
			Schema.iPropertyNames = CompileChild(Build, Schema, sKeyword, jValue);
			break;

		case Keyword::DependentRequired:
		{
			auto sPointer = Pointer();

			if (!jValue.is_object())
			{
				AddError(sPointer, "dependentRequired has to be an object with a list of property names for each name");
				break;
			}

			for (auto it = jValue.begin(); it != jValue.end(); ++it)
			{
				Dependency Dependent;
				Dependent.sName = it.key();
				SetNames(it.value(), JoinPointer(sPointer, it.key()), Dependent.Required);
				Schema.DependentRequired.push_back(std::move(Dependent));
			}
			break;
		}

		case Keyword::DependentSchemas:
			CompileProperties(Build, Schema, sKeyword, jValue, Schema.DependentSchemas);
			break;

		case Keyword::AllOf:
			if (CompileList(Build, Schema, sKeyword, jValue, Schema.AllOf) && Schema.AllOf.empty())
			{
				AddError(Pointer(), "allOf needs at least one schema");
			}
			break;

		case Keyword::AnyOf:
			if (CompileList(Build, Schema, sKeyword, jValue, Schema.AnyOf) && Schema.AnyOf.empty())
			{
				AddError(Pointer(), "anyOf needs at least one schema");
			}
			break;

		case Keyword::OneOf:
			if (CompileList(Build, Schema, sKeyword, jValue, Schema.OneOf) && Schema.OneOf.empty())
			{
				AddError(Pointer(), "oneOf needs at least one schema");
			}
			break;

		case Keyword::Not:
			Schema.iNot = CompileChild(Build, Schema, sKeyword, jValue);
			break;

		case Keyword::If:
			Schema.iIf = CompileChild(Build, Schema, sKeyword, jValue);
			break;

		case Keyword::Then:
			Schema.iThen = CompileChild(Build, Schema, sKeyword, jValue);
			break;

		case Keyword::Else:
			Schema.iElse = CompileChild(Build, Schema, sKeyword, jValue);
			break;

		case Keyword::Ref:
			if (!jValue.is_string())
			{
				AddError(Pointer(), "$ref has to be a string");
				break;
			}

			if (Build.bRefAlone)
			{
				// what stands next to the reference was ignored in the draft of this schema, and is not in 2020-12
				for (auto it = jSchema.begin(); it != jSchema.end(); ++it)
				{
					switch (GetKeyword(it.key()))
					{
						case Keyword::Ref:
						case Keyword::Definitions:
						case Keyword::Id:
						case Keyword::OldId:
						case Keyword::Schema:
						case Keyword::Annotation:
						case Keyword::Unknown:
							break;

						case Keyword::Type:
						case Keyword::Enum:
						case Keyword::Const:
						case Keyword::Minimum:
						case Keyword::Maximum:
						case Keyword::ExclusiveMinimum:
						case Keyword::ExclusiveMaximum:
						case Keyword::MultipleOf:
						case Keyword::MinLength:
						case Keyword::MaxLength:
						case Keyword::Pattern:
						case Keyword::Format:
						case Keyword::MinItems:
						case Keyword::MaxItems:
						case Keyword::UniqueItems:
						case Keyword::PrefixItems:
						case Keyword::Items:
						case Keyword::Contains:
						case Keyword::MinContains:
						case Keyword::MaxContains:
						case Keyword::MinProperties:
						case Keyword::MaxProperties:
						case Keyword::Required:
						case Keyword::Properties:
						case Keyword::PatternProperties:
						case Keyword::AdditionalProperties:
						case Keyword::PropertyNames:
						case Keyword::DependentRequired:
						case Keyword::DependentSchemas:
						case Keyword::AllOf:
						case Keyword::AnyOf:
						case Keyword::OneOf:
						case Keyword::Not:
						case Keyword::If:
						case Keyword::Then:
						case Keyword::Else:
						case Keyword::Anchor:
						case Keyword::Unsupported:
						case Keyword::AdditionalItems:
						case Keyword::Dependencies:
							AddError(JoinPointer(Schema.sPointer, it.key()), kFormat("{} stands next to a $ref: the draft of this schema ignores it there, draft 2020-12 does not", it.key()));
							break;
					}
				}
			}

			Schema.iRef = Resolve(Build, jValue.get_ref<const KString&>(), Pointer());
			break;

		case Keyword::Definitions:
		{
			// translated also when nothing refers to them, to report what is wrong in them
			std::vector<Property> Unused;
			CompileProperties(Build, Schema, sKeyword, jValue, Unused);
			break;
		}

		case Keyword::OldId:
			if (!Build.bOldId)
			{
				AddNote(Pointer(), kFormat("the keyword {} is not known and is ignored", sKeyword));
				break;
			}
			DEKAF2_FALLTHROUGH;

		case Keyword::Id:
			if (!Schema.sPointer.empty())
			{
				AddError(Pointer(), kFormat("{} below the root of a schema is not supported: it changes where the references of its schema lead", sKeyword));
			}
			break;

		case Keyword::Schema:
		case Keyword::Annotation:
			break;

		case Keyword::Anchor:
			AddNote(Pointer(), kFormat("the keyword {} is ignored", sKeyword));
			break;

		case Keyword::Unsupported:
			AddError(Pointer(), kFormat("the keyword {} is not supported", sKeyword));
			break;

		case Keyword::AdditionalItems:
			AddError(Pointer(), "additionalItems is from an older draft, in draft 2020-12 it is items next to prefixItems");
			break;

		case Keyword::Dependencies:
			AddError(Pointer(), "dependencies is from an older draft, in draft 2020-12 it is dependentRequired and dependentSchemas");
			break;

		case Keyword::Unknown:
			AddNote(Pointer(), kFormat("the keyword {} is not known and is ignored", sKeyword));
			break;
	}

} // CompileKeyword

//-----------------------------------------------------------------------------
void KJSONSchema::FindReferenceCycles()
//-----------------------------------------------------------------------------
{
	// A schema that applies itself to the same value, directly or through other schemas, never
	// ends: a $ref to itself, or one inside its allOf. Such a cycle is a schema that is visited
	// again while it is still open in a search along the schemas for the same value.

	enum State : std::uint8_t { New, Open, Done };

	struct Step
	{
		Index              iNode;
		std::vector<Index> Next;
		std::size_t        iPos;
	};

	//-----------------------------------------------------------------------------
	auto GetSchemasForSameValue = [this](Index iNode)
	//-----------------------------------------------------------------------------
	{
		const auto&        Schema = m_Nodes[iNode];
		std::vector<Index> Next;

		for (auto iNext : { Schema.iRef, Schema.iNot, Schema.iIf, Schema.iThen, Schema.iElse })
		{
			if (iNext != None)
			{
				Next.push_back(iNext);
			}
		}

		Next.insert(Next.end(), Schema.AllOf.begin(), Schema.AllOf.end());
		Next.insert(Next.end(), Schema.AnyOf.begin(), Schema.AnyOf.end());
		Next.insert(Next.end(), Schema.OneOf.begin(), Schema.OneOf.end());

		for (const auto& Dependent : Schema.DependentSchemas)
		{
			Next.push_back(Dependent.iNode);
		}

		return Next;
	};

	std::vector<State> States(m_Nodes.size(), State::New);
	std::vector<Step>  Path;

	for (Index iStart = 0; iStart < m_Nodes.size(); ++iStart)
	{
		if (States[iStart] != State::New)
		{
			continue;
		}

		States[iStart] = State::Open;
		Path.push_back({ iStart, GetSchemasForSameValue(iStart), 0 });

		while (!Path.empty())
		{
			auto& Current = Path.back();

			if (Current.iPos == Current.Next.size())
			{
				States[Current.iNode] = State::Done;
				Path.pop_back();
				continue;
			}

			auto iNext = Current.Next[Current.iPos++];

			switch (States[iNext])
			{
				case State::New:
					States[iNext] = State::Open;
					Path.push_back({ iNext, GetSchemasForSameValue(iNext), 0 });
					break;

				case State::Open:
					AddError(m_Nodes[iNext].sPointer, "the schema applies itself to the same value again, a validation would never end");
					return;

				case State::Done:
					break;
			}
		}
	}

} // FindReferenceCycles

//-----------------------------------------------------------------------------
KJSONSchema::Findings KJSONSchema::Validate(const KJSON& jDocument, std::size_t iMaxFindings) const
//-----------------------------------------------------------------------------
{
	Findings Found;

	if (!Good())
	{
		Finding NotUsable;
		NotUsable.sMessage = kFormat("the schema is not usable: {}", m_Errors.front().sMessage);
		Found.push_back(std::move(NotUsable));
		return Found;
	}

	// without a finding an invalid document would look valid
	Context Run(Found, std::max(iMaxFindings, std::size_t(1)), true);
	bool    bValid { false };

	DEKAF2_TRY
	{
		bValid = Check(0, ToLJSON(jDocument), Run);
	}
	DEKAF2_CATCH (const std::exception& ex)
	{
		Run.Add("", "", kFormat("the document cannot be validated: {}", ex.what()));
	}

	if (!bValid && Found.empty())
	{
		Finding NotValid;
		NotValid.sMessage = "the document does not match the schema";
		Found.push_back(std::move(NotValid));
	}

	return Found;

} // Validate

//-----------------------------------------------------------------------------
bool KJSONSchema::Matches(const KJSON& jDocument) const
//-----------------------------------------------------------------------------
{
	if (!Good())
	{
		return false;
	}

	Findings Unused;
	Context  Run(Unused, 0, false);

	DEKAF2_TRY
	{
		return Check(0, ToLJSON(jDocument), Run);
	}
	DEKAF2_CATCH (const std::exception& ex)
	{
		kDebug(1, "{}", ex.what());
	}

	return false;

} // Matches

//-----------------------------------------------------------------------------
bool KJSONSchema::Check(Index iNode, const LJSON& jValue, Context& Run) const
//-----------------------------------------------------------------------------
{
	const auto& Schema = m_Nodes[iNode];

	if (Schema.bNever)
	{
		Run.Add(Schema.sPointer, "", "no value is allowed here");
		return false;
	}

	if (Run.iDepth >= MaxDepth)
	{
		if (!Run.bTooDeep)
		{
			Run.bTooDeep = true;
			Run.Add(Schema.sPointer, "", kFormat("the document is nested too deep, the validation stops after {} levels", MaxDepth));
		}

		return false;
	}

	++Run.iDepth;

	bool bValid = CheckAnyType(Schema, jValue, Run);

	if (bValid || !Run.Quiet())
	{
		switch (jValue.type())
		{
			case LJSON::value_t::number_integer:
			case LJSON::value_t::number_unsigned:
			case LJSON::value_t::number_float:
				bValid = CheckNumber(Schema, jValue, Run) && bValid;
				break;

			case LJSON::value_t::string:
				bValid = CheckString(Schema, jValue, Run) && bValid;
				break;

			case LJSON::value_t::array:
				bValid = CheckArray(Schema, jValue, Run) && bValid;
				break;

			case LJSON::value_t::object:
				bValid = CheckObject(Schema, jValue, Run) && bValid;
				break;

			case LJSON::value_t::null:
			case LJSON::value_t::boolean:
			case LJSON::value_t::binary:
			case LJSON::value_t::discarded:
				break;
		}
	}

	if (bValid || !Run.Quiet())
	{
		bValid = CheckSchemas(Schema, jValue, Run) && bValid;
	}

	--Run.iDepth;

	return bValid;

} // Check

//-----------------------------------------------------------------------------
bool KJSONSchema::CheckQuietly(Index iNode, const LJSON& jValue, Context& Run) const
//-----------------------------------------------------------------------------
{
	auto bCollect = Run.bCollect;
	Run.bCollect  = false;
	auto bValid   = Check(iNode, jValue, Run);
	Run.bCollect  = bCollect;

	return bValid;

} // CheckQuietly

//-----------------------------------------------------------------------------
bool KJSONSchema::CheckAnyType(const Node& Schema, const LJSON& jValue, Context& Run) const
//-----------------------------------------------------------------------------
{
	bool bValid = true;

	if (Schema.iTypes != 0 && (Schema.iTypes & GetTypes(jValue)) == 0)
	{
		if (Run.Quiet())
		{
			return false;
		}

		Run.Add(Schema.sPointer, "type", kFormat("is {}, but has to be {}", GetTypeName(jValue), ListTypes(Schema.iTypes)));
		bValid = false;
	}

	if (Schema.bHasConst && !(jValue == Schema.Const))
	{
		if (Run.Quiet())
		{
			return false;
		}

		Run.Add(Schema.sPointer, "const", kFormat("is {}, but has to be {}", Show(jValue), Show(Schema.Const)));
		bValid = false;
	}

	if (Schema.bHasEnum)
	{
		bool bFound = false;

		for (const auto& jPermitted : Schema.Enum)
		{
			if (jValue == jPermitted)
			{
				bFound = true;
				break;
			}
		}

		if (!bFound)
		{
			if (Run.Quiet())
			{
				return false;
			}

			Run.Add(Schema.sPointer, "enum", kFormat("is {}, but has to be one of {}", Show(jValue), ShowList(Schema.Enum)));
			bValid = false;
		}
	}

	return bValid;

} // CheckAnyType

//-----------------------------------------------------------------------------
bool KJSONSchema::CheckNumber(const Node& Schema, const LJSON& jValue, Context& Run) const
//-----------------------------------------------------------------------------
{
	bool bValid = true;

	if (!Schema.Minimum.is_null() && jValue < Schema.Minimum)
	{
		if (Run.Quiet())
		{
			return false;
		}

		Run.Add(Schema.sPointer, "minimum", kFormat("is {}, but has to be at least {}", Show(jValue), Show(Schema.Minimum)));
		bValid = false;
	}

	if (!Schema.Maximum.is_null() && jValue > Schema.Maximum)
	{
		if (Run.Quiet())
		{
			return false;
		}

		Run.Add(Schema.sPointer, "maximum", kFormat("is {}, but has to be at most {}", Show(jValue), Show(Schema.Maximum)));
		bValid = false;
	}

	if (!Schema.ExclusiveMinimum.is_null() && jValue <= Schema.ExclusiveMinimum)
	{
		if (Run.Quiet())
		{
			return false;
		}

		Run.Add(Schema.sPointer, "exclusiveMinimum", kFormat("is {}, but has to be greater than {}", Show(jValue), Show(Schema.ExclusiveMinimum)));
		bValid = false;
	}

	if (!Schema.ExclusiveMaximum.is_null() && jValue >= Schema.ExclusiveMaximum)
	{
		if (Run.Quiet())
		{
			return false;
		}

		Run.Add(Schema.sPointer, "exclusiveMaximum", kFormat("is {}, but has to be less than {}", Show(jValue), Show(Schema.ExclusiveMaximum)));
		bValid = false;
	}

	if (!Schema.MultipleOf.is_null() && !IsMultipleOf(jValue, Schema.MultipleOf))
	{
		if (Run.Quiet())
		{
			return false;
		}

		Run.Add(Schema.sPointer, "multipleOf", kFormat("is {}, but has to be a multiple of {}", Show(jValue), Show(Schema.MultipleOf)));
		bValid = false;
	}

	return bValid;

} // CheckNumber

//-----------------------------------------------------------------------------
bool KJSONSchema::CheckString(const Node& Schema, const LJSON& jValue, Context& Run) const
//-----------------------------------------------------------------------------
{
	bool        bValid = true;
	const auto& sValue = jValue.get_ref<const KString&>();

	if (Schema.iMinLength > 0 || Schema.iMaxLength != npos)
	{
		// the length of a string is its count of codepoints
		auto iLength = kutf::Count(sValue);

		if (iLength < Schema.iMinLength)
		{
			if (Run.Quiet())
			{
				return false;
			}

			Run.Add(Schema.sPointer, "minLength", kFormat("has {} characters, but needs at least {}", iLength, Schema.iMinLength));
			bValid = false;
		}

		if (iLength > Schema.iMaxLength)
		{
			if (Run.Quiet())
			{
				return false;
			}

			Run.Add(Schema.sPointer, "maxLength", kFormat("has {} characters, but may have at most {}", iLength, Schema.iMaxLength));
			bValid = false;
		}
	}

	if (Schema.iPattern != None && !m_Patterns[Schema.iPattern].Regex.Matches(sValue))
	{
		if (Run.Quiet())
		{
			return false;
		}

		Run.Add(Schema.sPointer, "pattern", kFormat("is {}, which does not match the pattern {}", Show(jValue), m_Patterns[Schema.iPattern].sExpression));
		bValid = false;
	}

	switch (Schema.StringFormat)
	{
		case Format::None:
			break;

		case Format::DateTime:
			if (!IsDateTime(sValue))
			{
				if (Run.Quiet())
				{
					return false;
				}

				Run.Add(Schema.sPointer, "format", kFormat("is {}, which is no date and time like 2026-12-07T15:30:00Z or 2026-12-07T16:30:00.25+01:00", Show(jValue)));
				bValid = false;
			}
			break;
	}

	return bValid;

} // CheckString

//-----------------------------------------------------------------------------
bool KJSONSchema::CheckArray(const Node& Schema, const LJSON& jValue, Context& Run) const
//-----------------------------------------------------------------------------
{
	bool bValid = true;
	auto iSize  = jValue.size();

	if (iSize < Schema.iMinItems)
	{
		if (Run.Quiet())
		{
			return false;
		}

		Run.Add(Schema.sPointer, "minItems", kFormat("has {} elements, but needs at least {}", iSize, Schema.iMinItems));
		bValid = false;
	}

	if (iSize > Schema.iMaxItems)
	{
		if (Run.Quiet())
		{
			return false;
		}

		Run.Add(Schema.sPointer, "maxItems", kFormat("has {} elements, but may have at most {}", iSize, Schema.iMaxItems));
		bValid = false;
	}

	if (Schema.bUniqueItems)
	{
		bool bUnique = true;

		for (std::size_t iFirst = 0; bUnique && iFirst < iSize; ++iFirst)
		{
			for (std::size_t iSecond = iFirst + 1; iSecond < iSize; ++iSecond)
			{
				if (jValue[iFirst] == jValue[iSecond])
				{
					if (Run.Quiet())
					{
						return false;
					}

					Run.Add(Schema.sPointer, "uniqueItems", kFormat("the elements {} and {} are equal, but all elements have to differ", iFirst, iSecond));
					bValid  = false;
					bUnique = false;
					break;
				}
			}
		}
	}

	if (!Schema.PrefixItems.empty() || Schema.iItems != None)
	{
		for (std::size_t iIndex = 0; iIndex < iSize; ++iIndex)
		{
			auto iNode = (iIndex < Schema.PrefixItems.size()) ? Schema.PrefixItems[iIndex] : Schema.iItems;

			if (iNode == None)
			{
				// no schema for the elements after the prefix
				break;
			}

			auto iPointerSize = Run.Enter(iIndex);
			auto bElement     = Check(iNode, jValue[iIndex], Run);
			Run.Leave(iPointerSize);

			if (!bElement)
			{
				if (Run.Quiet())
				{
					return false;
				}

				bValid = false;
			}
		}
	}

	if (Schema.iContains != None)
	{
		std::size_t iMatches = 0;

		for (const auto& jElement : jValue)
		{
			if (CheckQuietly(Schema.iContains, jElement, Run))
			{
				++iMatches;
			}
		}

		if (iMatches < Schema.iMinContains)
		{
			if (Run.Quiet())
			{
				return false;
			}

			Run.Add(Schema.sPointer, "contains", kFormat("{} of the elements match the schema of contains, but at least {} have to", iMatches, Schema.iMinContains));
			bValid = false;
		}

		if (iMatches > Schema.iMaxContains)
		{
			if (Run.Quiet())
			{
				return false;
			}

			Run.Add(Schema.sPointer, "contains", kFormat("{} of the elements match the schema of contains, but at most {} may", iMatches, Schema.iMaxContains));
			bValid = false;
		}
	}

	return bValid;

} // CheckArray

//-----------------------------------------------------------------------------
bool KJSONSchema::CheckObject(const Node& Schema, const LJSON& jValue, Context& Run) const
//-----------------------------------------------------------------------------
{
	bool bValid = true;
	auto iSize  = jValue.size();

	if (iSize < Schema.iMinProperties)
	{
		if (Run.Quiet())
		{
			return false;
		}

		Run.Add(Schema.sPointer, "minProperties", kFormat("has {} properties, but needs at least {}", iSize, Schema.iMinProperties));
		bValid = false;
	}

	if (iSize > Schema.iMaxProperties)
	{
		if (Run.Quiet())
		{
			return false;
		}

		Run.Add(Schema.sPointer, "maxProperties", kFormat("has {} properties, but may have at most {}", iSize, Schema.iMaxProperties));
		bValid = false;
	}

	for (const auto& sName : Schema.Required)
	{
		if (jValue.find(sName) == jValue.end())
		{
			if (Run.Quiet())
			{
				return false;
			}

			Run.Add(Schema.sPointer, "required", kFormat("the property {} is missing", sName));
			bValid = false;
		}
	}

	for (const auto& Dependent : Schema.DependentRequired)
	{
		if (jValue.find(Dependent.sName) == jValue.end())
		{
			continue;
		}

		for (const auto& sName : Dependent.Required)
		{
			if (jValue.find(sName) == jValue.end())
			{
				if (Run.Quiet())
				{
					return false;
				}

				Run.Add(Schema.sPointer, "dependentRequired", kFormat("the property {} is missing, which the property {} requires", sName, Dependent.sName));
				bValid = false;
			}
		}
	}

	if (!Schema.Properties.empty() || !Schema.PatternProperties.empty() || Schema.iAdditionalProperties != None)
	{
		for (auto it = jValue.begin(); it != jValue.end(); ++it)
		{
			const auto& sName  = it.key();
			bool        bKnown = false;
			bool        bGood  = true;

			auto itProperty = std::lower_bound(Schema.Properties.begin(), Schema.Properties.end(), sName, [](const Property& left, const KString& sRight)
			{
				return left.sName < sRight;
			});

			if (itProperty != Schema.Properties.end() && itProperty->sName == sName)
			{
				bKnown = true;

				auto iPointerSize = Run.Enter(sName);
				bGood = Check(itProperty->iNode, it.value(), Run);
				Run.Leave(iPointerSize);
			}

			for (const auto& Matching : Schema.PatternProperties)
			{
				if (!bGood && Run.Quiet())
				{
					break;
				}

				if (m_Patterns[Matching.iPattern].Regex.Matches(sName))
				{
					bKnown = true;

					auto iPointerSize = Run.Enter(sName);
					bGood = Check(Matching.iNode, it.value(), Run) && bGood;
					Run.Leave(iPointerSize);
				}
			}

			if (!bKnown && Schema.iAdditionalProperties != None)
			{
				auto iPointerSize = Run.Enter(sName);

				if (m_Nodes[Schema.iAdditionalProperties].bNever)
				{
					// the usual case gets a message of its own
					Run.Add(Schema.sPointer, "additionalProperties", "this property is not allowed");
					bGood = false;
				}
				else
				{
					bGood = Check(Schema.iAdditionalProperties, it.value(), Run);
				}

				Run.Leave(iPointerSize);
			}

			if (!bGood)
			{
				if (Run.Quiet())
				{
					return false;
				}

				bValid = false;
			}
		}
	}

	if (Schema.iPropertyNames != None)
	{
		for (auto it = jValue.begin(); it != jValue.end(); ++it)
		{
			if (!CheckQuietly(Schema.iPropertyNames, LJSON(it.key()), Run))
			{
				if (Run.Quiet())
				{
					return false;
				}

				Run.Add(Schema.sPointer, "propertyNames", kFormat("the property name {} is not allowed", it.key()));
				bValid = false;
			}
		}
	}

	for (const auto& Dependent : Schema.DependentSchemas)
	{
		if (jValue.find(Dependent.sName) != jValue.end() && !Check(Dependent.iNode, jValue, Run))
		{
			if (Run.Quiet())
			{
				return false;
			}

			bValid = false;
		}
	}

	return bValid;

} // CheckObject

//-----------------------------------------------------------------------------
bool KJSONSchema::CheckSchemas(const Node& Schema, const LJSON& jValue, Context& Run) const
//-----------------------------------------------------------------------------
{
	bool bValid = true;

	if (Schema.iRef != None && !Check(Schema.iRef, jValue, Run))
	{
		if (Run.Quiet())
		{
			return false;
		}

		bValid = false;
	}

	for (auto iNode : Schema.AllOf)
	{
		if (!Check(iNode, jValue, Run))
		{
			if (Run.Quiet())
			{
				return false;
			}

			bValid = false;
		}
	}

	if (!Schema.AnyOf.empty())
	{
		bool bFound = false;

		for (auto iNode : Schema.AnyOf)
		{
			if (CheckQuietly(iNode, jValue, Run))
			{
				bFound = true;
				break;
			}
		}

		if (!bFound)
		{
			if (Run.Quiet())
			{
				return false;
			}

			ReportAlternatives(Schema, "anyOf", Schema.AnyOf, jValue, Run);
			bValid = false;
		}
	}

	if (!Schema.OneOf.empty())
	{
		std::size_t iMatches = 0;
		KString     sMatches;

		for (std::size_t iIndex = 0; iIndex < Schema.OneOf.size(); ++iIndex)
		{
			if (CheckQuietly(Schema.OneOf[iIndex], jValue, Run))
			{
				if (++iMatches > 1 && Run.Quiet())
				{
					return false;
				}

				if (!Run.Quiet())
				{
					if (!sMatches.empty())
					{
						sMatches += ", ";
					}

					sMatches += KString::to_string(iIndex);
				}
			}
		}

		if (iMatches != 1)
		{
			if (Run.Quiet())
			{
				return false;
			}

			if (iMatches == 0)
			{
				ReportAlternatives(Schema, "oneOf", Schema.OneOf, jValue, Run);
			}
			else
			{
				Run.Add(Schema.sPointer, "oneOf", kFormat("matches {} of the alternatives ({}), but has to match exactly one", iMatches, sMatches));
			}

			bValid = false;
		}
	}

	if (Schema.iNot != None && CheckQuietly(Schema.iNot, jValue, Run))
	{
		if (Run.Quiet())
		{
			return false;
		}

		Run.Add(Schema.sPointer, "not", "matches the schema of not, which it must not match");
		bValid = false;
	}

	if (Schema.iIf != None)
	{
		auto iNode = CheckQuietly(Schema.iIf, jValue, Run) ? Schema.iThen : Schema.iElse;

		if (iNode != None && !Check(iNode, jValue, Run))
		{
			if (Run.Quiet())
			{
				return false;
			}

			bValid = false;
		}
	}

	return bValid;

} // CheckSchemas

//-----------------------------------------------------------------------------
bool KJSONSchema::GetSingleValue(Index iNode, Index& iHolder) const
//-----------------------------------------------------------------------------
{
	const auto& Schema = m_Nodes[iNode];

	if (Schema.bHasConst || (Schema.bHasEnum && Schema.Enum.size() == 1))
	{
		iHolder = iNode;
		return true;
	}

	if (Schema.iRef != None && GetSingleValue(Schema.iRef, iHolder))
	{
		return true;
	}

	for (auto iPart : Schema.AllOf)
	{
		if (GetSingleValue(iPart, iHolder))
		{
			return true;
		}
	}

	return false;

} // GetSingleValue

//-----------------------------------------------------------------------------
void KJSONSchema::GetTraits(Index iNode, Traits& Found) const
//-----------------------------------------------------------------------------
{
	const auto& Schema = m_Nodes[iNode];

	if (Schema.iTypes != 0)
	{
		// several type keywords for one value all have to hold
		Found.iTypes = (Found.iTypes == 0) ? Schema.iTypes : (Found.iTypes & Schema.iTypes);
	}

	Found.Required.insert(Found.Required.end(), Schema.Required.begin(), Schema.Required.end());

	for (const auto& Named : Schema.Properties)
	{
		Index iHolder { None };

		if (GetSingleValue(Named.iNode, iHolder))
		{
			Found.Singles.push_back({ Named.sName, iHolder });
		}
	}

	if (Schema.iRef != None)
	{
		GetTraits(Schema.iRef, Found);
	}

	for (auto iPart : Schema.AllOf)
	{
		GetTraits(iPart, Found);
	}

} // GetTraits

//-----------------------------------------------------------------------------
void KJSONSchema::ReportAlternatives(const Node& Schema, KStringView sKeyword, const std::vector<Index>& Alternatives, const LJSON& jValue, Context& Run) const
//-----------------------------------------------------------------------------
{
	// The value matches none of the alternatives. That alone does not help the author of the
	// document: the findings of the alternative that was meant do. An alternative is ruled out
	// as the one that was meant when the value has another type, or when a property that the
	// alternative fixes to one value (by const, or by an enum with one value) has another value
	// in the document or is missing.

	//-----------------------------------------------------------------------------
	auto GetSingle = [this](Index iHolder) -> const LJSON&
	//-----------------------------------------------------------------------------
	{
		const auto& Holder = m_Nodes[iHolder];
		return Holder.bHasConst ? Holder.Const : Holder.Enum[0];
	};

	if (Run.bBrief)
	{
		Run.Add(Schema.sPointer, sKeyword, kFormat("matches none of the {} alternatives", Alternatives.size()));
		return;
	}

	auto iValueTypes = GetTypes(jValue);
	bool bIsObject   = jValue.is_object();

	std::vector<Traits> All(Alternatives.size());
	// the alternatives that are not ruled out, and those of them that fix a property
	std::vector<Index>  Remaining;
	std::vector<Index>  Specific;
	std::uint8_t        iAllTypes     = 0;
	bool                bAllOutByType = true;

	for (std::size_t iIndex = 0; iIndex < Alternatives.size(); ++iIndex)
	{
		auto& Alternative = All[iIndex];
		GetTraits(Alternatives[iIndex], Alternative);

		if (Alternative.iTypes != 0 && (Alternative.iTypes & iValueTypes) == 0)
		{
			Alternative.bRuledOut = true;
			iAllTypes            |= Alternative.iTypes;
			continue;
		}

		bAllOutByType = false;

		if (bIsObject)
		{
			for (const auto& Single : Alternative.Singles)
			{
				auto it = jValue.find(Single.sName);

				if (it == jValue.end() || !(*it == GetSingle(Single.iHolder)))
				{
					Alternative.bRuledOut = true;
					break;
				}
			}
		}

		if (!Alternative.bRuledOut)
		{
			Remaining.push_back(static_cast<Index>(iIndex));

			if (bIsObject && !Alternative.Singles.empty())
			{
				Specific.push_back(static_cast<Index>(iIndex));
			}
		}
	}

	//-----------------------------------------------------------------------------
	// the values that the alternatives permit for a property, empty when not all of the
	// alternatives that have to fix it do so
	auto GetPermitted = [&All, &GetSingle](const KString& sName, bool bInAll) -> LJSON
	//-----------------------------------------------------------------------------
	{
		LJSON jPermitted = LJSON::array();

		for (const auto& Alternative : All)
		{
			auto it = std::find_if(Alternative.Singles.begin(), Alternative.Singles.end(), [&sName](const Traits::Single& Single)
			{
				return Single.sName == sName;
			});

			if (it == Alternative.Singles.end())
			{
				if (bInAll)
				{
					return LJSON::array();
				}

				continue;
			}

			const auto& jSingle = GetSingle(it->iHolder);

			// several alternatives may fix the property to the same value
			if (std::find(jPermitted.begin(), jPermitted.end(), jSingle) == jPermitted.end())
			{
				jPermitted.push_back(jSingle);
			}
		}

		return jPermitted;
	};

	if (bAllOutByType)
	{
		Run.Add(Schema.sPointer, sKeyword, kFormat("is {}, but has to be {}", GetTypeName(jValue), ListTypes(iAllTypes)));
		return;
	}

	if (Specific.empty() && bIsObject)
	{
		// No alternative is selected by a property. When the document has a property that
		// alternatives use to tell themselves apart, its value is one that none of them knows.
		for (auto it = jValue.begin(); it != jValue.end(); ++it)
		{
			auto jPermitted = GetPermitted(it.key(), false);

			if (!jPermitted.empty())
			{
				Run.Add(Schema.sPointer, sKeyword, kFormat("the property {} is {}, but has to be one of {}", it.key(), Show(it.value()), ShowList(jPermitted)));
				return;
			}
		}
	}

	if (Specific.size() == 1)
	{
		Remaining = Specific;
	}
	else if (Remaining.size() > 1 && bIsObject)
	{
		// several remain: is there exactly one that has all its required properties
		std::vector<Index> Complete;

		for (auto iIndex : Remaining)
		{
			const auto& Required = All[iIndex].Required;

			bool bComplete = !Required.empty() && std::all_of(Required.begin(), Required.end(), [&jValue](const KString& sName)
			{
				return jValue.find(sName) != jValue.end();
			});

			if (bComplete)
			{
				Complete.push_back(iIndex);
			}
		}

		if (Complete.size() == 1)
		{
			Remaining = std::move(Complete);
		}
	}

	if (Remaining.size() == 1)
	{
		// the findings of the alternative that was meant
		auto iBefore = Run.Found.size();

		Check(Alternatives[Remaining.front()], jValue, Run);

		if (Run.Found.size() > iBefore || Run.Quiet())
		{
			return;
		}
	}

	if (Remaining.empty() && bIsObject)
	{
		// all alternatives are told apart by a property that the document lacks
		for (const auto& Single : All.front().Singles)
		{
			auto jPermitted = GetPermitted(Single.sName, true);

			if (!jPermitted.empty() && jValue.find(Single.sName) == jValue.end())
			{
				Run.Add(Schema.sPointer, sKeyword, kFormat("the property {} is missing, it has to be one of {}", Single.sName, ShowList(jPermitted)));
				return;
			}
		}
	}

	// no alternative stands out: name the first violation of each that remains, or of all
	static constexpr std::size_t iMaxListed = 6;

	if (Remaining.empty())
	{
		for (std::size_t iIndex = 0; iIndex < Alternatives.size(); ++iIndex)
		{
			Remaining.push_back(static_cast<Index>(iIndex));
		}
	}

	auto sMessage = kFormat("matches none of the {} alternatives", Alternatives.size());

	for (std::size_t iListed = 0; iListed < Remaining.size(); ++iListed)
	{
		if (iListed == iMaxListed)
		{
			sMessage += "; ...";
			break;
		}

		Findings First;
		Context  Alone(First, 1, true);
		Alone.sPointer = Run.sPointer;
		Alone.iDepth   = Run.iDepth;
		Alone.bTooDeep = Run.bTooDeep;
		Alone.bBrief   = true;

		Check(Alternatives[Remaining[iListed]], jValue, Alone);

		if (!First.empty())
		{
			// the place of the violation, seen from this value
			auto sWhere = KStringView(First.front().sPointer).substr(Run.sPointer.size());

			sMessage += kFormat("; alternative {}: {}{}{}", Remaining[iListed], sWhere, sWhere.empty() ? "" : " ", First.front().sMessage);
		}
	}

	Run.Add(Schema.sPointer, sKeyword, std::move(sMessage));

} // ReportAlternatives

#ifdef DEKAF2_REPEAT_CONSTEXPR_VARIABLE
constexpr std::size_t        KJSONSchema::DefaultMaxFindings;
constexpr std::size_t        KJSONSchema::MaxDepth;
constexpr KJSONSchema::Index KJSONSchema::None;
constexpr std::size_t        KJSONSchema::npos;
constexpr std::size_t        KJSONSchema::Builder::MaxSchemaDepth;
#endif

DEKAF2_NAMESPACE_END
