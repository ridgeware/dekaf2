#include "catch.hpp"

#include <dekaf2/data/json/kjsonschema.h>
#include <dekaf2/data/json/kjson.h>
#include <dekaf2/core/format/kformat.h>
#include <dekaf2/core/strings/kstring.h>
#include <dekaf2/core/strings/kstringview.h>

using namespace dekaf2;

namespace {

//-----------------------------------------------------------------------------
// validates a document given as JSON text, and checks that Matches() and Validate() agree
bool Valid(const KJSONSchema& Schema, KStringView sDocument)
//-----------------------------------------------------------------------------
{
	KJSON   jDocument;
	KString sError;

	// the documents of the tests are JSON
	REQUIRE ( kjson::Parse(jDocument, sDocument, sError) );

	auto bMatches = Schema.Matches(jDocument);
	auto Found    = Schema.Validate(jDocument);

	CHECK ( Found.empty() == bMatches );

	return bMatches;
}

//-----------------------------------------------------------------------------
// the findings for a document as lines of "pointer | schema pointer | message"
KString Findings(const KJSONSchema& Schema, KStringView sDocument, std::size_t iMaxFindings = KJSONSchema::DefaultMaxFindings)
//-----------------------------------------------------------------------------
{
	KString sFindings;

	for (const auto& Finding : Schema.Validate(kjson::Parse(sDocument), iMaxFindings))
	{
		sFindings += kFormat("{} | {} | {}\n", Finding.sPointer, Finding.sSchemaPointer, Finding.sMessage);
	}

	return sFindings;
}

//-----------------------------------------------------------------------------
// the first error of a schema as "pointer | message", empty for a usable schema
KString Error(KStringView sSchema)
//-----------------------------------------------------------------------------
{
	KJSONSchema Schema(sSchema);

	if (Schema.Good())
	{
		return {};
	}

	// a schema that is not usable matches nothing
	CHECK ( Schema.Matches(KJSON()) == false );
	CHECK ( Schema.Validate(KJSON()).size() == 1 );

	return kFormat("{} | {}", Schema.GetErrors().front().sPointer, Schema.GetErrors().front().sMessage);
}

//-----------------------------------------------------------------------------
// the notes of a schema as lines of "pointer | message"
KString Notes(KStringView sSchema)
//-----------------------------------------------------------------------------
{
	KJSONSchema Schema(sSchema);
	KString     sNotes;

	CHECK ( Schema.Good() );

	for (const auto& Note : Schema.GetNotes())
	{
		sNotes += kFormat("{} | {}\n", Note.sPointer, Note.sMessage);
	}

	return sNotes;
}

} // end of anonymous namespace

TEST_CASE("KJSONSchema")
{
	SECTION("construction")
	{
		KJSONSchema FromText(R"({ "type": "integer" })");
		CHECK ( FromText.Good() );
		CHECK ( FromText.GetErrors().empty() );
		CHECK ( FromText.GetNotes().empty()  );
		CHECK ( Valid(FromText, "1")   == true  );
		CHECK ( Valid(FromText, "\"1\"") == false );

		KJSONSchema FromJSON(kjson::Parse(R"({ "type": "integer" })"));
		CHECK ( FromJSON.Good() );
		CHECK ( Valid(FromJSON, "1")   == true  );
		CHECK ( Valid(FromJSON, "1.5") == false );

		// without a schema nothing matches
		KJSONSchema None;
		CHECK ( None.Good() == false );
		CHECK ( None.GetErrors().size() == 1 );
		CHECK ( None.Matches(KJSON()) == false );
		CHECK ( None.Validate(KJSON()).size() == 1 );

		None = KJSONSchema("{}");
		CHECK ( None.Good() );
		CHECK ( Valid(None, "[1, null]") == true );

		// a string is JSON text in any of its types, and no JSON value
		KString sText(R"({ "type": "string" })");
		CHECK ( Valid(KJSONSchema(sText),                "\"a\"") == true  );
		CHECK ( Valid(KJSONSchema(sText),                "1"    ) == false );
		CHECK ( Valid(KJSONSchema(sText.c_str()),        "1"    ) == false );
		CHECK ( Valid(KJSONSchema(sText.ToView()),       "1"    ) == false );
		CHECK ( Valid(KJSONSchema(sText.ToStdString()),  "1"    ) == false );
		// a JSON value that is a string is no schema
		CHECK ( KJSONSchema(KJSON(sText)).Good() == false );
	}

	SECTION("boolean schemas")
	{
		KJSONSchema All("true");
		KJSONSchema Nothing("false");

		CHECK ( Valid(All,     "null") == true  );
		CHECK ( Valid(All,     "{}"  ) == true  );
		CHECK ( Valid(Nothing, "null") == false );
		CHECK ( Valid(Nothing, "{}"  ) == false );
	}

	SECTION("type")
	{
		KJSONSchema Integer(R"({ "type": "integer" })");
		CHECK ( Valid(Integer, "1"     ) == true  );
		CHECK ( Valid(Integer, "-1"    ) == true  );
		// an integer in any notation
		CHECK ( Valid(Integer, "1.0"   ) == true  );
		CHECK ( Valid(Integer, "1e3"   ) == true  );
		CHECK ( Valid(Integer, "1.5"   ) == false );
		CHECK ( Valid(Integer, "true"  ) == false );
		CHECK ( Valid(Integer, "\"1\"" ) == false );
		CHECK ( Valid(Integer, "null"  ) == false );

		KJSONSchema Number(R"({ "type": "number" })");
		CHECK ( Valid(Number, "1"      ) == true  );
		CHECK ( Valid(Number, "1.5"    ) == true  );
		// a boolean is no number
		CHECK ( Valid(Number, "true"   ) == false );
		CHECK ( Valid(Number, "false"  ) == false );

		KJSONSchema Others(R"({ "type": ["string", "null", "array", "object", "boolean"] })");
		CHECK ( Valid(Others, "\"\""   ) == true  );
		CHECK ( Valid(Others, "null"   ) == true  );
		CHECK ( Valid(Others, "[]"     ) == true  );
		CHECK ( Valid(Others, "{}"     ) == true  );
		CHECK ( Valid(Others, "false"  ) == true  );
		CHECK ( Valid(Others, "0"      ) == false );

		CHECK ( Findings(Integer, "1.5")    == " | /type | is a number, but has to be an integer\n" );
		CHECK ( Findings(Others,  "7")      == " | /type | is an integer, but has to be null, a boolean, an object, an array or a string\n" );
	}

	SECTION("enum and const")
	{
		KJSONSchema Enum(R"({ "enum": ["red", 1, null, { "a": 1, "b": [2] }, false] })");
		CHECK ( Valid(Enum, "\"red\""              ) == true  );
		CHECK ( Valid(Enum, "1"                    ) == true  );
		// the notation of a number does not matter
		CHECK ( Valid(Enum, "1.0"                  ) == true  );
		CHECK ( Valid(Enum, "null"                 ) == true  );
		// nor does the order of the properties
		CHECK ( Valid(Enum, R"({ "b": [2], "a": 1 })") == true  );
		CHECK ( Valid(Enum, "false"                ) == true  );
		// but false is not 0, and true is not 1
		CHECK ( Valid(Enum, "0"                    ) == false );
		CHECK ( Valid(Enum, "true"                 ) == false );
		CHECK ( Valid(Enum, "\"Red\""              ) == false );
		CHECK ( Valid(Enum, R"({ "a": 1 })"        ) == false );

		KJSONSchema Const(R"({ "const": [1, "a"] })");
		CHECK ( Valid(Const, R"([1, "a"])"   ) == true  );
		CHECK ( Valid(Const, R"([1.0, "a"])" ) == true  );
		CHECK ( Valid(Const, R"(["a", 1])"   ) == false );
		CHECK ( Valid(Const, R"([true, "a"])") == false );

		KJSONSchema Null(R"({ "const": null })");
		CHECK ( Valid(Null, "null") == true  );
		CHECK ( Valid(Null, "0"   ) == false );

		CHECK ( Findings(Enum,  "\"blue\"") == " | /enum | is \"blue\", but has to be one of \"red\", 1, null, {\"a\":1,\"b\":[2]}, false\n" );
		CHECK ( Findings(Const, "5"       ) == " | /const | is 5, but has to be [1,\"a\"]\n" );
	}

	SECTION("numbers")
	{
		KJSONSchema Range(R"({ "minimum": -2, "maximum": 3.5 })");
		CHECK ( Valid(Range, "-2"   ) == true  );
		CHECK ( Valid(Range, "-2.0" ) == true  );
		CHECK ( Valid(Range, "3.5"  ) == true  );
		CHECK ( Valid(Range, "0"    ) == true  );
		CHECK ( Valid(Range, "-2.1" ) == false );
		CHECK ( Valid(Range, "-3"   ) == false );
		CHECK ( Valid(Range, "3.6"  ) == false );
		CHECK ( Valid(Range, "4"    ) == false );
		// other types are not checked
		CHECK ( Valid(Range, "\"9\"") == true  );

		KJSONSchema Exclusive(R"({ "exclusiveMinimum": 0, "exclusiveMaximum": 10 })");
		CHECK ( Valid(Exclusive, "0.001") == true  );
		CHECK ( Valid(Exclusive, "9"    ) == true  );
		CHECK ( Valid(Exclusive, "0"    ) == false );
		CHECK ( Valid(Exclusive, "10"   ) == false );
		CHECK ( Valid(Exclusive, "10.0" ) == false );

		KJSONSchema Even(R"({ "multipleOf": 2 })");
		CHECK ( Valid(Even, "0"   ) == true  );
		CHECK ( Valid(Even, "8"   ) == true  );
		CHECK ( Valid(Even, "-8"  ) == true  );
		CHECK ( Valid(Even, "8.0" ) == true  );
		CHECK ( Valid(Even, "7"   ) == false );
		CHECK ( Valid(Even, "-7"  ) == false );
		CHECK ( Valid(Even, "8.5" ) == false );

		KJSONSchema Cents(R"({ "multipleOf": 0.01 })");
		CHECK ( Valid(Cents, "0.75" ) == true  );
		CHECK ( Valid(Cents, "19.99") == true  );
		CHECK ( Valid(Cents, "3"    ) == true  );
		CHECK ( Valid(Cents, "0.755") == false );

		KJSONSchema Tenth(R"({ "multipleOf": 0.1 })");
		// 0.3 / 0.1 is not 3 in binary floating point
		CHECK ( Valid(Tenth, "0.3" ) == true  );
		CHECK ( Valid(Tenth, "0.35") == false );

		CHECK ( Findings(Range,     "-3" ) == " | /minimum | is -3, but has to be at least -2\n" );
		CHECK ( Findings(Range,     "4"  ) == " | /maximum | is 4, but has to be at most 3.5\n" );
		CHECK ( Findings(Exclusive, "0"  ) == " | /exclusiveMinimum | is 0, but has to be greater than 0\n" );
		CHECK ( Findings(Exclusive, "10" ) == " | /exclusiveMaximum | is 10, but has to be less than 10\n" );
		CHECK ( Findings(Even,      "7"  ) == " | /multipleOf | is 7, but has to be a multiple of 2\n" );
	}

	SECTION("strings")
	{
		KJSONSchema Length(R"({ "minLength": 2, "maxLength": 4 })");
		CHECK ( Valid(Length, "\"ab\""   ) == true  );
		CHECK ( Valid(Length, "\"abcd\"" ) == true  );
		CHECK ( Valid(Length, "\"a\""    ) == false );
		CHECK ( Valid(Length, "\"abcde\"") == false );
		// the length counts characters, not bytes
		CHECK ( Valid(Length, "\"äöüß\"" ) == true  );
		CHECK ( Valid(Length, "\"日本語\""  ) == true  );
		CHECK ( Valid(Length, "\"ä\""    ) == false );
		CHECK ( Valid(Length, "\"😀\""    ) == false );
		CHECK ( Valid(Length, "\"😀😀\""   ) == true  );
		CHECK ( Valid(Length, "12345"    ) == true  );

		CHECK ( Findings(Length, "\"ä\""    ) == " | /minLength | has 1 characters, but needs at least 2\n" );
		CHECK ( Findings(Length, "\"äöüßä\"") == " | /maxLength | has 5 characters, but may have at most 4\n" );

		// a pattern matches anywhere in the string
		KJSONSchema Digits(R"({ "pattern": "\\d\\d" })");
		CHECK ( Valid(Digits, "\"ab12\"") == true  );
		CHECK ( Valid(Digits, "\"12ab\"") == true  );
		CHECK ( Valid(Digits, "\"a1b2\"") == false );
		CHECK ( Valid(Digits, "12"      ) == true  );

		KJSONSchema Anchored(R"({ "pattern": "^[a-z]+$" })");
		CHECK ( Valid(Anchored, "\"abc\"" ) == true  );
		CHECK ( Valid(Anchored, "\"abc1\"") == false );
		CHECK ( Valid(Anchored, "\"\""    ) == false );

		// the syntax is that of ECMA-262
		KJSONSchema Letters(R"({ "pattern": "^\\p{Letter}+$" })");
		CHECK ( Valid(Letters, "\"Größe\"") == true  );
		CHECK ( Valid(Letters, "\"日本語\""  ) == true  );
		CHECK ( Valid(Letters, "\"a1\""   ) == false );

		CHECK ( Findings(Anchored, "\"abc1\"") == " | /pattern | is \"abc1\", which does not match the pattern ^[a-z]+$\n" );
	}

	SECTION("format date-time")
	{
		KJSONSchema DateTime(R"({ "format": "date-time" })");
		CHECK ( DateTime.GetNotes().empty() );

		CHECK ( Valid(DateTime, "\"2026-12-07T15:30:00Z\""            ) == true  );
		CHECK ( Valid(DateTime, "\"2026-12-07t15:30:00z\""            ) == true  );
		CHECK ( Valid(DateTime, "\"2026-12-07T15:30:00.5Z\""          ) == true  );
		CHECK ( Valid(DateTime, "\"2026-12-07T15:30:00.123456789012Z\"") == true  );
		CHECK ( Valid(DateTime, "\"2026-12-07T15:30:00+01:00\""       ) == true  );
		CHECK ( Valid(DateTime, "\"2026-12-07T15:30:00.25-08:30\""    ) == true  );
		CHECK ( Valid(DateTime, "\"1937-01-01T12:00:27.87+00:20\""    ) == true  );
		CHECK ( Valid(DateTime, "\"2024-02-29T00:00:00Z\""            ) == true  );
		// a leap second is the last second of a day in UTC
		CHECK ( Valid(DateTime, "\"1998-12-31T23:59:60Z\""            ) == true  );
		CHECK ( Valid(DateTime, "\"1998-12-31T15:59:60.5-08:00\""     ) == true  );
		CHECK ( Valid(DateTime, "\"1998-12-31T23:58:60Z\""            ) == false );
		CHECK ( Valid(DateTime, "\"1998-12-31T22:59:60Z\""            ) == false );
		CHECK ( Valid(DateTime, "\"1998-12-31T23:59:60-08:00\""       ) == false );
		CHECK ( Valid(DateTime, "\"1998-12-31T23:59:61Z\""            ) == false );

		CHECK ( Valid(DateTime, "\"2026-12-07\""                      ) == false );
		CHECK ( Valid(DateTime, "\"2026-12-07 15:30:00Z\""            ) == false );
		CHECK ( Valid(DateTime, "\"2026-12-07T15:30:00\""             ) == false );
		CHECK ( Valid(DateTime, "\"2026-12-07T15:30Z\""               ) == false );
		CHECK ( Valid(DateTime, "\"2026-12-07T15:30:00.Z\""           ) == false );
		CHECK ( Valid(DateTime, "\"2026-12-07T15:30:00+0100\""        ) == false );
		CHECK ( Valid(DateTime, "\"2026-12-07T15:30:00+01\""          ) == false );
		CHECK ( Valid(DateTime, "\"2026-12-07T15:30:00+24:00\""       ) == false );
		CHECK ( Valid(DateTime, "\"2026-12-07T24:00:00Z\""            ) == false );
		CHECK ( Valid(DateTime, "\"2026-12-07T15:60:00Z\""            ) == false );
		CHECK ( Valid(DateTime, "\"2026-02-30T15:30:00Z\""            ) == false );
		CHECK ( Valid(DateTime, "\"2026-13-07T15:30:00Z\""            ) == false );
		CHECK ( Valid(DateTime, "\"2023-02-29T00:00:00Z\""            ) == false );
		CHECK ( Valid(DateTime, "\"26-12-07T15:30:00Z\""              ) == false );
		CHECK ( Valid(DateTime, "\"2026-12-07T15:30:00ZZ\""           ) == false );
		CHECK ( Valid(DateTime, "\"\""                                ) == false );
		// other types are not checked
		CHECK ( Valid(DateTime, "20261207"                            ) == true  );

		CHECK ( Findings(DateTime, "\"today\"") == " | /format | is \"today\", which is no date and time like 2026-12-07T15:30:00Z or 2026-12-07T16:30:00.25+01:00\n" );
	}

	SECTION("arrays")
	{
		KJSONSchema Size(R"({ "minItems": 1, "maxItems": 2 })");
		CHECK ( Valid(Size, "[1]"      ) == true  );
		CHECK ( Valid(Size, "[1, 2]"   ) == true  );
		CHECK ( Valid(Size, "[]"       ) == false );
		CHECK ( Valid(Size, "[1, 2, 3]") == false );
		CHECK ( Valid(Size, "\"\""     ) == true  );

		KJSONSchema Unique(R"({ "uniqueItems": true })");
		CHECK ( Valid(Unique, "[]"                          ) == true  );
		CHECK ( Valid(Unique, "[1, 2, \"1\"]"               ) == true  );
		CHECK ( Valid(Unique, "[1, true, 0, false]"         ) == true  );
		CHECK ( Valid(Unique, "[1, 2, 1]"                   ) == false );
		CHECK ( Valid(Unique, "[1, 2, 1.0]"                 ) == false );
		CHECK ( Valid(Unique, R"([{ "a": 1, "b": 2 }, { "b": 2, "a": 1 }])") == false );
		CHECK ( Valid(Unique, R"([{ "a": 1 }, { "a": 2 }])" ) == true  );

		KJSONSchema Items(R"({ "items": { "type": "integer" } })");
		CHECK ( Valid(Items, "[]"          ) == true  );
		CHECK ( Valid(Items, "[1, 2, 3]"   ) == true  );
		CHECK ( Valid(Items, "[1, \"2\", 3]") == false );

		KJSONSchema Prefix(R"({ "prefixItems": [{ "type": "string" }, { "type": "integer" }], "items": { "type": "boolean" } })");
		CHECK ( Valid(Prefix, "[]"                    ) == true  );
		CHECK ( Valid(Prefix, "[\"a\"]"               ) == true  );
		CHECK ( Valid(Prefix, "[\"a\", 1]"            ) == true  );
		CHECK ( Valid(Prefix, "[\"a\", 1, true, false]") == true  );
		CHECK ( Valid(Prefix, "[1, 1]"                ) == false );
		CHECK ( Valid(Prefix, "[\"a\", \"b\"]"        ) == false );
		CHECK ( Valid(Prefix, "[\"a\", 1, 2]"         ) == false );

		// the elements after the prefix are free without items
		KJSONSchema Open(R"({ "prefixItems": [{ "type": "string" }] })");
		CHECK ( Valid(Open, "[\"a\", 1, null]") == true  );

		KJSONSchema Closed(R"({ "prefixItems": [{ "type": "string" }], "items": false })");
		CHECK ( Valid(Closed, "[\"a\"]"   ) == true  );
		CHECK ( Valid(Closed, "[\"a\", 1]") == false );

		KJSONSchema Contains(R"({ "contains": { "type": "integer" } })");
		CHECK ( Valid(Contains, "[\"a\", 1]") == true  );
		CHECK ( Valid(Contains, "[\"a\"]"   ) == false );
		CHECK ( Valid(Contains, "[]"        ) == false );

		KJSONSchema Count(R"({ "contains": { "type": "integer" }, "minContains": 2, "maxContains": 3 })");
		CHECK ( Valid(Count, "[1, \"a\", 2]"   ) == true  );
		CHECK ( Valid(Count, "[1, 2, 3]"       ) == true  );
		CHECK ( Valid(Count, "[1, \"a\"]"      ) == false );
		CHECK ( Valid(Count, "[1, 2, 3, 4]"    ) == false );

		KJSONSchema Optional(R"({ "contains": { "type": "integer" }, "minContains": 0 })");
		CHECK ( Valid(Optional, "[]"     ) == true  );
		CHECK ( Valid(Optional, "[\"a\"]") == true  );

		CHECK ( Findings(Size,     "[]"           ) == " | /minItems | has 0 elements, but needs at least 1\n" );
		CHECK ( Findings(Size,     "[1, 2, 3]"    ) == " | /maxItems | has 3 elements, but may have at most 2\n" );
		CHECK ( Findings(Unique,   "[1, 2, 3, 2]" ) == " | /uniqueItems | the elements 1 and 3 are equal, but all elements have to differ\n" );
		CHECK ( Findings(Items,    "[1, \"2\", 3, null]") == "/1 | /items/type | is a string, but has to be an integer\n"
		                                                     "/3 | /items/type | is null, but has to be an integer\n" );
		CHECK ( Findings(Closed,   "[\"a\", 1]"   ) == "/1 | /items | no value is allowed here\n" );
		CHECK ( Findings(Contains, "[\"a\"]"      ) == " | /contains | 0 of the elements match the schema of contains, but at least 1 have to\n" );
		CHECK ( Findings(Count,    "[1, 2, 3, 4]" ) == " | /contains | 4 of the elements match the schema of contains, but at most 3 may\n" );
	}

	SECTION("objects")
	{
		KJSONSchema Size(R"({ "minProperties": 1, "maxProperties": 2 })");
		CHECK ( Valid(Size, R"({ "a": 1 })"                ) == true  );
		CHECK ( Valid(Size, R"({ "a": 1, "b": 2 })"        ) == true  );
		CHECK ( Valid(Size, R"({})"                        ) == false );
		CHECK ( Valid(Size, R"({ "a": 1, "b": 2, "c": 3 })") == false );
		CHECK ( Valid(Size, "[]"                           ) == true  );

		KJSONSchema Person(R"({
			"type": "object",
			"required": ["name"],
			"properties": {
				"name": { "type": "string", "minLength": 1 },
				"age":  { "type": "integer", "minimum": 0 }
			},
			"patternProperties": {
				"^x-": { "type": "string" }
			},
			"additionalProperties": false
		})");
		CHECK ( Valid(Person, R"({ "name": "Ada" })"                        ) == true  );
		CHECK ( Valid(Person, R"({ "name": "Ada", "age": 36 })"             ) == true  );
		CHECK ( Valid(Person, R"({ "name": "Ada", "x-note": "first" })"     ) == true  );
		CHECK ( Valid(Person, R"({ "age": 36 })"                            ) == false );
		CHECK ( Valid(Person, R"({ "name": "" })"                           ) == false );
		CHECK ( Valid(Person, R"({ "name": "Ada", "age": -1 })"             ) == false );
		CHECK ( Valid(Person, R"({ "name": "Ada", "x-note": 1 })"           ) == false );
		CHECK ( Valid(Person, R"({ "name": "Ada", "born": 1815 })"          ) == false );
		CHECK ( Valid(Person, R"("Ada")"                                    ) == false );

		// all violations are found, each at its place
		CHECK ( Findings(Person, R"({ "age": -1, "born": 1815, "x-note": 1 })") ==
			" | /required | the property name is missing\n"
			"/age | /properties/age/minimum | is -1, but has to be at least 0\n"
			"/born | /additionalProperties | this property is not allowed\n"
			"/x-note | /patternProperties/^x-/type | is an integer, but has to be a string\n" );

		// a property may have to match properties and patternProperties
		KJSONSchema Both(R"({ "properties": { "x-size": { "minimum": 10 } }, "patternProperties": { "^x-": { "type": "integer" } } })");
		CHECK ( Valid(Both, R"({ "x-size": 12 })"  ) == true  );
		CHECK ( Valid(Both, R"({ "x-size": 12.5 })") == false );
		CHECK ( Valid(Both, R"({ "x-size": 5 })"   ) == false );

		KJSONSchema Additional(R"({ "properties": { "id": { "type": "integer" } }, "additionalProperties": { "type": "string" } })");
		CHECK ( Valid(Additional, R"({ "id": 1, "a": "x", "b": "y" })") == true  );
		CHECK ( Valid(Additional, R"({ "id": 1, "a": 2 })"            ) == false );

		KJSONSchema Names(R"({ "propertyNames": { "pattern": "^[a-z]+$", "maxLength": 3 } })");
		CHECK ( Valid(Names, R"({ "ab": 1, "abc": 2 })") == true  );
		CHECK ( Valid(Names, R"({ "Ab": 1 })"          ) == false );
		CHECK ( Valid(Names, R"({ "abcd": 1 })"        ) == false );
		CHECK ( Findings(Names, R"({ "abcd": 1 })") == " | /propertyNames | the property name abcd is not allowed\n" );

		KJSONSchema Dependent(R"({ "dependentRequired": { "card": ["holder", "expires"] } })");
		CHECK ( Valid(Dependent, R"({ "cash": 1 })"                                 ) == true  );
		CHECK ( Valid(Dependent, R"({ "card": 1, "holder": "A", "expires": "12/27" })") == true  );
		CHECK ( Valid(Dependent, R"({ "card": 1, "holder": "A" })"                  ) == false );
		CHECK ( Findings(Dependent, R"({ "card": 1, "holder": "A" })") == " | /dependentRequired | the property expires is missing, which the property card requires\n" );

		KJSONSchema DependentSchema(R"({ "dependentSchemas": { "card": { "required": ["holder"], "properties": { "holder": { "type": "string" } } } } })");
		CHECK ( Valid(DependentSchema, R"({ "holder": 1 })"              ) == true  );
		CHECK ( Valid(DependentSchema, R"({ "card": 1, "holder": "A" })" ) == true  );
		CHECK ( Valid(DependentSchema, R"({ "card": 1 })"                ) == false );
		CHECK ( Valid(DependentSchema, R"({ "card": 1, "holder": 1 })"   ) == false );
	}

	SECTION("allOf, anyOf, oneOf, not")
	{
		KJSONSchema All(R"({ "allOf": [{ "type": "integer" }, { "minimum": 1 }, { "maximum": 5 }] })");
		CHECK ( Valid(All, "3"  ) == true  );
		CHECK ( Valid(All, "0"  ) == false );
		CHECK ( Valid(All, "6"  ) == false );
		CHECK ( Valid(All, "2.5") == false );
		CHECK ( Findings(All, "7.5") == " | /allOf/0/type | is a number, but has to be an integer\n"
		                                " | /allOf/2/maximum | is 7.5, but has to be at most 5\n" );

		KJSONSchema Any(R"({ "anyOf": [{ "type": "string" }, { "minimum": 10 }] })");
		CHECK ( Valid(Any, "\"a\"") == true  );
		CHECK ( Valid(Any, "10"   ) == true  );
		CHECK ( Valid(Any, "null" ) == true  );
		CHECK ( Valid(Any, "9"    ) == false );

		KJSONSchema One(R"({ "oneOf": [{ "type": "integer" }, { "minimum": 10 }] })");
		CHECK ( Valid(One, "5"   ) == true  );
		CHECK ( Valid(One, "10.5") == true  );
		CHECK ( Valid(One, "10"  ) == false );
		CHECK ( Valid(One, "5.5" ) == false );
		CHECK ( Findings(One, "10") == " | /oneOf | matches 2 of the alternatives (0, 1), but has to match exactly one\n" );

		KJSONSchema Not(R"({ "not": { "type": "string" } })");
		CHECK ( Valid(Not, "1"    ) == true  );
		CHECK ( Valid(Not, "\"a\"") == false );
		CHECK ( Findings(Not, "\"a\"") == " | /not | matches the schema of not, which it must not match\n" );
	}

	SECTION("if, then, else")
	{
		KJSONSchema Address(R"({
			"if":   { "properties": { "country": { "const": "US" } }, "required": ["country"] },
			"then": { "required": ["zip"] },
			"else": { "required": ["postcode"] }
		})");
		CHECK ( Valid(Address, R"({ "country": "US", "zip": "10001" })"     ) == true  );
		CHECK ( Valid(Address, R"({ "country": "DE", "postcode": "10115" })") == true  );
		CHECK ( Valid(Address, R"({ "postcode": "10115" })"                 ) == true  );
		CHECK ( Valid(Address, R"({ "country": "US", "postcode": "10001" })") == false );
		CHECK ( Valid(Address, R"({ "country": "DE", "zip": "10115" })"     ) == false );
		CHECK ( Findings(Address, R"({ "country": "US" })") == " | /then/required | the property zip is missing\n"     );
		CHECK ( Findings(Address, R"({ "country": "DE" })") == " | /else/required | the property postcode is missing\n" );

		// then and else do nothing without if, and if nothing without them
		KJSONSchema Alone(R"({ "then": { "type": "string" }, "else": { "type": "string" } })");
		CHECK ( Valid(Alone, "1") == true );

		KJSONSchema OnlyIf(R"({ "if": { "type": "string" } })");
		CHECK ( Valid(OnlyIf, "1"    ) == true );
		CHECK ( Valid(OnlyIf, "\"a\"") == true );
	}

	SECTION("references")
	{
		KJSONSchema Defs(R"({
			"type": "object",
			"properties": {
				"from": { "$ref": "#/$defs/place" },
				"to":   { "$ref": "#/$defs/place" }
			},
			"$defs": {
				"place": { "type": "object", "required": ["city"], "properties": { "city": { "$ref": "#/$defs/name" } } },
				"name":  { "type": "string", "minLength": 1 }
			}
		})");
		CHECK ( Valid(Defs, R"({ "from": { "city": "Bonn" }, "to": { "city": "Rom" } })") == true  );
		CHECK ( Valid(Defs, R"({ "from": { "city": "Bonn" }, "to": { "city": "" } })"   ) == false );
		CHECK ( Valid(Defs, R"({ "from": {} })"                                         ) == false );
		// the schema pointer is that of the schema referred to
		CHECK ( Findings(Defs, R"({ "to": { "city": "" } })") == "/to/city | /$defs/name/minLength | has 0 characters, but needs at least 1\n" );

		// a schema may refer to itself, when that leads deeper into the document
		KJSONSchema Tree(R"({
			"type": "object",
			"required": ["name"],
			"properties": {
				"name":     { "type": "string" },
				"children": { "type": "array", "items": { "$ref": "#" } }
			},
			"additionalProperties": false
		})");
		CHECK ( Valid(Tree, R"({ "name": "a", "children": [{ "name": "b", "children": [{ "name": "c" }] }, { "name": "d" }] })") == true  );
		CHECK ( Valid(Tree, R"({ "name": "a", "children": [{ "name": "b", "children": [{ "nam": "c" }] }] })"                  ) == false );
		CHECK ( Findings(Tree, R"({ "name": "a", "children": [{ "name": "b", "children": [{ "name": 1 }] }] })") == "/children/0/children/0/name | /properties/name/type | is an integer, but has to be a string\n" );

		// the older name of $defs, and the escapes of a JSON Pointer in a URI
		KJSONSchema Escaped(R"({
			"properties": {
				"a": { "$ref": "#/definitions/with~1slash" },
				"b": { "$ref": "#/definitions/with~0tilde" },
				"c": { "$ref": "#/definitions/with%25percent" },
				"d": { "$ref": "#/definitions/both/allOf/1" }
			},
			"definitions": {
				"with/slash":   { "type": "integer" },
				"with~tilde":   { "type": "string"  },
				"with%percent": { "type": "boolean" },
				"both":         { "allOf": [{ "minItems": 1 }, { "type": "array" }] }
			}
		})");
		CHECK ( Escaped.Good() );
		CHECK ( Valid(Escaped, R"({ "a": 1, "b": "x", "c": true, "d": [] })") == true  );
		CHECK ( Valid(Escaped, R"({ "a": "1" })"                           ) == false );
		CHECK ( Valid(Escaped, R"({ "b": 1 })"                             ) == false );
		CHECK ( Valid(Escaped, R"({ "c": 1 })"                             ) == false );
		CHECK ( Valid(Escaped, R"({ "d": null })"                          ) == false );
		CHECK ( Findings(Escaped, R"({ "a": "1" })") == "/a | /definitions/with~1slash/type | is a string, but has to be an integer\n" );

		// the keywords next to a $ref count as well
		KJSONSchema Beside(R"({ "$ref": "#/$defs/number", "maximum": 5, "$defs": { "number": { "type": "number" } } })");
		CHECK ( Valid(Beside, "5"    ) == true  );
		CHECK ( Valid(Beside, "6"    ) == false );
		CHECK ( Valid(Beside, "\"5\"") == false );

		// a reference to a boolean schema
		KJSONSchema Never(R"({ "properties": { "a": { "$ref": "#/$defs/never" } }, "$defs": { "never": false } })");
		CHECK ( Valid(Never, R"({ "b": 1 })") == true  );
		CHECK ( Valid(Never, R"({ "a": 1 })") == false );
	}

	SECTION("pointers in findings")
	{
		KJSONSchema Schema(R"({
			"properties": {
				"a/b": { "type": "integer" },
				"c~d": { "items": { "type": "integer" } },
				"":    { "type": "integer" }
			}
		})");
		CHECK ( Findings(Schema, R"({ "a/b": "x" })"        ) == "/a~1b | /properties/a~1b/type | is a string, but has to be an integer\n" );
		CHECK ( Findings(Schema, R"({ "c~d": [1, 2, "x"] })") == "/c~0d/2 | /properties/c~0d/items/type | is a string, but has to be an integer\n" );
		CHECK ( Findings(Schema, R"({ "": "x" })"           ) == "/ | /properties//type | is a string, but has to be an integer\n" );
	}

	SECTION("count of findings")
	{
		KJSONSchema Integers(R"({ "items": { "type": "integer" } })");

		KJSON jDocument = KJSON::array();

		for (int i = 0; i < 500; ++i)
		{
			jDocument.push_back("x");
		}

		CHECK ( Integers.Validate(jDocument).size()      == KJSONSchema::DefaultMaxFindings );
		CHECK ( Integers.Validate(jDocument, 3).size()   == 3   );
		CHECK ( Integers.Validate(jDocument, 500).size() == 500 );
		CHECK ( Integers.Validate(jDocument, 900).size() == 500 );
		// an invalid document has at least one finding
		CHECK ( Integers.Validate(jDocument, 0).size()   == 1   );
		CHECK ( Integers.Validate(jDocument, 3).back().sPointer == "/2" );
	}

	SECTION("alternatives that are told apart by a property")
	{
		// by const
		KJSONSchema Shapes(R"({
			"oneOf": [
				{ "properties": { "kind": { "const": "circle" }, "radius": { "type": "number", "exclusiveMinimum": 0 } }, "required": ["kind", "radius"] },
				{ "properties": { "kind": { "const": "square" }, "side":   { "type": "number", "exclusiveMinimum": 0 } }, "required": ["kind", "side"] }
			]
		})");
		CHECK ( Valid(Shapes, R"({ "kind": "circle", "radius": 2 })") == true  );
		CHECK ( Valid(Shapes, R"({ "kind": "square", "side": 2 })"  ) == true  );
		CHECK ( Valid(Shapes, R"({ "kind": "square", "radius": 2 })") == false );

		// the findings are those of the alternative with the kind of the document
		CHECK ( Findings(Shapes, R"({ "kind": "circle", "radius": 0 })") == "/radius | /oneOf/0/properties/radius/exclusiveMinimum | is 0, but has to be greater than 0\n" );
		CHECK ( Findings(Shapes, R"({ "kind": "square" })"             ) == " | /oneOf/1/required | the property side is missing\n" );
		// a kind that no alternative has
		CHECK ( Findings(Shapes, R"({ "kind": "sqare", "side": 2 })"   ) == " | /oneOf | the property kind is \"sqare\", but has to be one of \"circle\", \"square\"\n" );
		// no kind at all
		CHECK ( Findings(Shapes, R"({ "side": 2 })"                    ) == " | /oneOf | the property kind is missing, it has to be one of \"circle\", \"square\"\n" );

		// by an enum with one value, behind a reference
		KJSONSchema Units(R"({
			"type": "array",
			"items": { "anyOf": [{ "$ref": "#/$defs/segment" }, { "$ref": "#/$defs/ignorable" }] },
			"$defs": {
				"segment":   { "type": "object", "properties": { "kind": { "enum": ["segment"]   }, "source": { "type": "string" }, "state": { "enum": ["initial", "final"] } }, "required": ["kind", "source"], "additionalProperties": false },
				"ignorable": { "type": "object", "properties": { "kind": { "enum": ["ignorable"] }, "source": { "type": "string" } }, "required": ["kind", "source"], "additionalProperties": false }
			}
		})");
		CHECK ( Valid(Units, R"([{ "kind": "segment", "source": "a", "state": "final" }, { "kind": "ignorable", "source": " " }])") == true  );
		CHECK ( Findings(Units, R"([{ "kind": "ignorable", "source": " ", "state": "final" }, { "kind": "segment", "state": "done" }])") ==
			"/0/state | /$defs/ignorable/additionalProperties | this property is not allowed\n"
			"/1 | /$defs/segment/required | the property source is missing\n"
			"/1/state | /$defs/segment/properties/state/enum | is \"done\", but has to be one of \"initial\", \"final\"\n" );

		// by the required properties
		KJSONSchema Contact(R"({
			"oneOf": [
				{ "required": ["email"], "properties": { "email": { "type": "string", "pattern": "@" } }, "additionalProperties": false },
				{ "required": ["phone"], "properties": { "phone": { "type": "string", "pattern": "^[0-9 +]+$" } }, "additionalProperties": false }
			]
		})");
		CHECK ( Valid(Contact, R"({ "email": "a@b.example" })") == true );
		CHECK ( Findings(Contact, R"({ "phone": "none" })") == "/phone | /oneOf/1/properties/phone/pattern | is \"none\", which does not match the pattern ^[0-9 +]+$\n" );
		CHECK ( Findings(Contact, R"({})") == " | /oneOf | matches none of the 2 alternatives; alternative 0: the property email is missing; alternative 1: the property phone is missing\n" );

		// by the type
		KJSONSchema Id(R"({ "anyOf": [{ "type": "integer", "minimum": 1 }, { "type": "string", "minLength": 3 }] })");
		CHECK ( Valid(Id, "7"      ) == true );
		CHECK ( Valid(Id, "\"abc\"") == true );
		CHECK ( Findings(Id, "0"     ) == " | /anyOf/0/minimum | is 0, but has to be at least 1\n" );
		CHECK ( Findings(Id, "\"ab\"") == " | /anyOf/1/minLength | has 2 characters, but needs at least 3\n" );
		CHECK ( Findings(Id, "null"  ) == " | /anyOf | is null, but has to be a string or an integer\n" );
	}

	SECTION("schemas that are not usable")
	{
		CHECK ( Error(R"({ "type": )"                              ).starts_with(" | the schema is no JSON: ") );
		CHECK ( Error(R"("string")"                                ) == " | a schema has to be an object or a boolean, this is a string" );
		CHECK ( Error(R"({ "properties": { "a": 1 } })"            ) == "/properties/a | a schema has to be an object or a boolean, this is an integer" );
		CHECK ( Error(R"({ "type": "text" })"                      ) == "/type | \"text\" is no type" );
		CHECK ( Error(R"({ "type": ["string", 1] })"               ) == "/type | 1 is no type" );
		CHECK ( Error(R"({ "enum": "a" })"                         ) == "/enum | enum has to be a list of values" );
		CHECK ( Error(R"({ "minimum": "1" })"                      ) == "/minimum | minimum has to be a number" );
		CHECK ( Error(R"({ "multipleOf": 0 })"                     ) == "/multipleOf | multipleOf has to be a number greater than 0" );
		CHECK ( Error(R"({ "minLength": -1 })"                     ) == "/minLength | minLength has to be an integer that is not negative" );
		CHECK ( Error(R"({ "maxItems": 1.5 })"                     ) == "/maxItems | maxItems has to be an integer that is not negative" );
		CHECK ( Error(R"({ "required": "a" })"                     ) == "/required | required has to be a list of property names" );
		CHECK ( Error(R"({ "required": ["a", 1] })"                ) == "/required | required has to be a list of property names" );
		CHECK ( Error(R"({ "properties": [] })"                    ) == "/properties | properties has to be an object with a schema for each name" );
		CHECK ( Error(R"({ "uniqueItems": 1 })"                    ) == "/uniqueItems | uniqueItems has to be a boolean" );
		CHECK ( Error(R"({ "allOf": [] })"                         ) == "/allOf | allOf needs at least one schema" );
		CHECK ( Error(R"({ "oneOf": {} })"                         ) == "/oneOf | oneOf has to be a list of schemas" );
		CHECK ( Error(R"({ "pattern": 1 })"                        ) == "/pattern | pattern has to be a string" );
		CHECK ( Error(R"({ "format": 1 })"                         ) == "/format | format has to be a string" );

		// a pattern that RE2 cannot compile
		CHECK ( Error(R"js({ "pattern": "a(?=b)" })js"             ).starts_with("/pattern | the pattern a(?=b) does not compile: ") );
		CHECK ( Error(R"({ "patternProperties": { "(a)\\1": {} } })").starts_with("/patternProperties/(a)\\1 | the pattern (a)\\1 does not compile: ") );

		// references
		CHECK ( Error(R"({ "$ref": 1 })"                           ) == "/$ref | $ref has to be a string" );
		CHECK ( Error(R"({ "$ref": "#/$defs/a" })"                 ) == "/$ref | the reference #/$defs/a leads to nothing" );
		CHECK ( Error(R"({ "$ref": "#/allOf/1", "allOf": [true] })"   ) == "/$ref | the reference #/allOf/1 leads to nothing" );
		CHECK ( Error(R"({ "$ref": "other.json#/$defs/a" })"       ) == "/$ref | the reference other.json#/$defs/a leads out of this document, which is not supported" );
		CHECK ( Error(R"({ "$ref": "#a", "$defs": { "a": { "$anchor": "a" } } })") == "/$ref | the reference #a names an anchor, which is not supported" );
		CHECK ( Error(R"({ "$ref": "#/$defs/a", "$defs": { "a": 1 } })") == "/$defs/a | a schema has to be an object or a boolean, this is an integer" );

		// a schema that applies itself to the same value never ends
		CHECK ( Error(R"({ "$ref": "#" })"                         ) == " | the schema applies itself to the same value again, a validation would never end" );
		CHECK ( Error(R"({ "allOf": [{ "$ref": "#/$defs/a" }], "$defs": { "a": { "anyOf": [{ "not": { "$ref": "#/$defs/a" } }] } } })").ends_with("a validation would never end") );
		CHECK ( Error(R"({ "properties": { "a": { "$ref": "#" } } })") == "" );

		// what is not implemented
		CHECK ( Error(R"({ "unevaluatedProperties": false })"      ) == "/unevaluatedProperties | the keyword unevaluatedProperties is not supported" );
		CHECK ( Error(R"({ "items": { "unevaluatedItems": false } })") == "/items/unevaluatedItems | the keyword unevaluatedItems is not supported" );
		CHECK ( Error(R"({ "$dynamicRef": "#a" })"                 ) == "/$dynamicRef | the keyword $dynamicRef is not supported" );
		CHECK ( Error(R"({ "$id": "https://example.org/a" })"      ) == "" );
		CHECK ( Error(R"({ "$defs": { "a": { "$id": "b" } } })"    ).starts_with("/$defs/a/$id | $id below the root of a schema is not supported") );

		// constructs of older drafts that changed their meaning
		CHECK ( Error(R"({ "items": [{ "type": "string" }] })"     ) == "/items | items as a list is from an older draft, in draft 2020-12 the list is prefixItems" );
		CHECK ( Error(R"({ "additionalItems": false })"            ) == "/additionalItems | additionalItems is from an older draft, in draft 2020-12 it is items next to prefixItems" );
		CHECK ( Error(R"({ "dependencies": { "a": ["b"] } })"      ) == "/dependencies | dependencies is from an older draft, in draft 2020-12 it is dependentRequired and dependentSchemas" );
		CHECK ( Error(R"({ "minimum": 1, "exclusiveMinimum": true })") == "/exclusiveMinimum | a boolean exclusiveMinimum is from draft-04, in draft 2020-12 it is the limit itself" );

		// all errors of a schema are listed
		KJSONSchema Several(R"({ "type": "text", "properties": { "a": { "minimum": "1" } }, "$ref": "#/nothing" })");
		CHECK ( Several.Good() == false );
		CHECK ( Several.GetErrors().size() == 3 );
		CHECK ( Several.Validate(kjson::Parse("1")).front().sMessage.starts_with("the schema is not usable: ") );
	}

	SECTION("notes")
	{
		// a typing error in a keyword does not stay unnoticed
		CHECK ( Notes(R"({ "properties": { "a": { "type": "array", "minitems": 1 } }, "additionalProperty": false })") ==
			"/additionalProperty | the keyword additionalProperty is not known and is ignored\n"
			"/properties/a/minitems | the keyword minitems is not known and is ignored\n" );

		KJSONSchema Typo(R"({ "additionalProperty": false })");
		CHECK ( Valid(Typo, R"({ "a": 1 })") == true );

		CHECK ( Notes(R"({ "format": "email" })") == "/format | the format email is not known and is not checked\n" );

		KJSONSchema Email(R"({ "format": "email" })");
		CHECK ( Valid(Email, "\"no email\"") == true );

		// the annotations are known
		CHECK ( Notes(R"({
			"$schema": "https://json-schema.org/draft/2020-12/schema", "$id": "https://example.org/a", "$comment": "c",
			"title": "t", "description": "d", "default": 1, "examples": [1], "deprecated": false, "readOnly": true, "writeOnly": false,
			"contentEncoding": "base64", "contentMediaType": "image/png", "contentSchema": {}
		})") == "" );

		CHECK ( Notes(R"({ "$anchor": "a" })") == "/$anchor | the keyword $anchor is ignored\n" );

		// the definitions are read also when nothing refers to them
		CHECK ( Notes(R"({ "$defs": { "a": { "maxlength": 3 } } })") == "/$defs/a/maxlength | the keyword maxlength is not known and is ignored\n" );
	}

	SECTION("older drafts")
	{
		// a schema of draft-04 that uses nothing which changed its meaning
		KJSONSchema Old(R"({
			"$schema": "http://json-schema.org/draft-04/schema#",
			"id": "http://example.org/old",
			"$ref": "#/definitions/root",
			"definitions": {
				"root": { "type": "object", "properties": { "n": { "type": ["integer", "null"], "minimum": 0 } }, "additionalProperties": false }
			}
		})");
		CHECK ( Old.Good() );
		CHECK ( Old.GetNotes().size() == 1 );
		CHECK ( Old.GetNotes().front().sPointer == "/$schema" );
		CHECK ( Valid(Old, R"({ "n": 1 })"   ) == true  );
		CHECK ( Valid(Old, R"({ "n": null })") == true  );
		CHECK ( Valid(Old, R"({ "n": -1 })"  ) == false );
		CHECK ( Valid(Old, R"({ "m": 1 })"   ) == false );

		// up to draft-07 the keywords next to a $ref were ignored
		CHECK ( Error(R"({ "$schema": "http://json-schema.org/draft-07/schema#", "properties": { "a": { "$ref": "#/definitions/n", "maximum": 5, "description": "d" } }, "definitions": { "n": { "type": "number" } } })") ==
			"/properties/a/maximum | maximum stands next to a $ref: the draft of this schema ignores it there, draft 2020-12 does not" );
		CHECK ( Error(R"({ "$schema": "http://json-schema.org/draft-07/schema#", "properties": { "a": { "$ref": "#/definitions/n", "description": "d" } }, "definitions": { "n": { "type": "number" } } })") == "" );
		CHECK ( Error(R"({ "$schema": "https://json-schema.org/draft/2019-09/schema", "properties": { "a": { "$ref": "#/$defs/n", "maximum": 5 } }, "$defs": { "n": { "type": "number" } } })") == "" );

		// id is a keyword up to draft-04 only
		CHECK ( Notes(R"({ "id": "http://example.org/a" })") == "/id | the keyword id is not known and is ignored\n" );
		CHECK ( Error(R"({ "$schema": "http://json-schema.org/draft-04/schema#", "properties": { "a": { "id": "b" } } })").starts_with("/properties/a/id | id below the root") );
	}

	SECTION("depth of a document")
	{
		KJSONSchema Nested(R"({ "type": "array", "items": { "$ref": "#" } })");
		CHECK ( Nested.Good() );

		//-----------------------------------------------------------------------------
		auto Nest = [](std::size_t iLevels)
		//-----------------------------------------------------------------------------
		{
			KJSON jDocument = KJSON::array();

			for (std::size_t i = 1; i < iLevels; ++i)
			{
				KJSON jOuter = KJSON::array();
				jOuter.push_back(std::move(jDocument));
				jDocument = std::move(jOuter);
			}

			return jDocument;
		};

		// this schema takes two levels of the limit for each level of the document
		CHECK ( Nested.Matches(Nest(KJSONSchema::MaxDepth / 2)) == true  );
		CHECK ( Nested.Matches(Nest(KJSONSchema::MaxDepth    )) == false );

		auto Found = Nested.Validate(Nest(KJSONSchema::MaxDepth));
		CHECK ( Found.size() == 1 );
		CHECK ( Found.front().sMessage.starts_with("the document is nested too deep") );
	}
}
