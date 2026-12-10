#include "catch.hpp"

#include <dekaf2/data/json/kjsonsample.h>
#include <dekaf2/data/json/kjsonschema.h>
#include <dekaf2/data/json/kjson.h>
#include <dekaf2/core/strings/kstring.h>
#include <dekaf2/core/strings/kstringview.h>

using namespace dekaf2;

namespace {

//-----------------------------------------------------------------------------
// returns the schema of a sample on one line, without the $schema keyword and without the examples
KString Derive(KStringView sSample)
//-----------------------------------------------------------------------------
{
	KJSONSample Sample(sSample);

	CHECK ( Sample.Good() );
	CHECK ( Sample.GetError() == "" );

	auto sSchema = Sample.GetSchema(false);

	REQUIRE ( sSchema.remove_prefix("{\"$schema\":\"https://json-schema.org/draft/2020-12/schema\",") );

	auto iExamples = sSchema.find(",\"examples\":");

	if (iExamples != KString::npos)
	{
		sSchema.erase(iExamples);
		sSchema += '}';
	}

	sSchema.insert(0, "{");

	return sSchema;
}

} // end of anonymous namespace

TEST_CASE("KJSONSample")
{
	SECTION("types and required keys")
	{
		CHECK ( Derive(R"({ "name": "Jane", "age": 42, "ratio": 1.5, "active": true })")
			== R"({"type":"object","properties":{"name":{"type":"string"},"age":{"type":"integer"},"ratio":{"type":"number"},"active":{"type":"boolean"}},"required":["name","age","ratio","active"]})" );

		// the keys keep the order of the sample
		CHECK ( Derive(R"({ "zebra": 1, "apple": 2 })")
			== R"({"type":"object","properties":{"zebra":{"type":"integer"},"apple":{"type":"integer"}},"required":["zebra","apple"]})" );

		// a null puts no constraint on the value
		CHECK ( Derive(R"({ "phone": null })")
			== R"({"type":"object","properties":{"phone":{}},"required":["phone"]})" );

		CHECK ( Derive("{}")         == R"({"type":"object"})" );
		CHECK ( Derive("[]")         == R"({"type":"array"})"  );
		CHECK ( Derive("[ -1, 2 ]")  == R"({"type":"array","items":{"type":"integer"}})" );
		CHECK ( Derive("[ 1e3 ]")    == R"({"type":"array","items":{"type":"number"}})"  );
	}

	SECTION("nested")
	{
		CHECK ( Derive(R"({
			"url": "https://example.com/",
			"text": [
				{
					"source": [ [ { "text": "Some random text" } ] ],
					"block_hash": "16790792941139576199"
				}
			]
		})")
			== R"({"type":"object","properties":{"url":{"type":"string"},"text":{"type":"array","items":{"type":"object","properties":{"source":{"type":"array","items":{"type":"array","items":{"type":"object","properties":{"text":{"type":"string"}},"required":["text"]}}},"block_hash":{"type":"string"}},"required":["source","block_hash"]}}},"required":["url","text"]})" );
	}

	SECTION("items are the union of the elements")
	{
		CHECK ( Derive(R"([ 1, 2.5 ])")      == R"({"type":"array","items":{"type":"number"}})" );
		CHECK ( Derive(R"([ 1, "a", 2 ])")   == R"({"type":"array","items":{"type":["integer","string"]}})" );
		CHECK ( Derive(R"([ 1, null ])")     == R"({"type":"array","items":{}})" );

		// a key that one of the elements does not have is not required
		CHECK ( Derive(R"([ { "id": 1, "name": "a" }, { "id": 2, "note": "b" } ])")
			== R"({"type":"array","items":{"type":"object","properties":{"id":{"type":"integer"},"name":{"type":"string"},"note":{"type":"string"}},"required":["id"]}})" );

		CHECK ( Derive(R"([ [ 1 ], [ "a" ], [] ])")
			== R"({"type":"array","items":{"type":"array","items":{"type":["integer","string"]}}})" );

		// nothing in common
		CHECK ( Derive(R"([ { "id": 1 }, "text" ])")
			== R"({"type":"array","items":{"anyOf":[{"type":"object","properties":{"id":{"type":"integer"}},"required":["id"]},{"type":"string"}]}})" );
	}

	SECTION("what is accepted beyond JSON")
	{
		auto sExpected = R"({"type":"object","properties":{"name":{"type":"string"},"list":{"type":"array","items":{"type":"integer"}}},"required":["name","list"]})";

		CHECK ( Derive("{ \"name\": \"x\", // the name\n \"list\": [ 1, 2 ] /* numbers */ }") == sExpected );
		CHECK ( Derive(R"({ "name": "x", "list": [ 1, 2, ], })")                              == sExpected );
		CHECK ( Derive(R"({ 'name': 'x', 'list': [ 1 ] })")                                   == sExpected );
		CHECK ( Derive(R"({ name: "x", list: [ 1 ] })")                                       == sExpected );
		CHECK ( Derive("{ \"name\": \"x\",   (informational)\n \"list\": [ 1 ] }")            == sExpected );
	}

	SECTION("ellipsis")
	{
		CHECK ( Derive(R"([ { "id": 1 }, ... ])")
			== R"({"type":"array","items":{"type":"object","properties":{"id":{"type":"integer"}},"required":["id"]}})" );
		CHECK ( Derive("[ { \"id\": 1 }\n ... ]")
			== R"({"type":"array","items":{"type":"object","properties":{"id":{"type":"integer"}},"required":["id"]}})" );
		CHECK ( Derive(R"([ "a", etc. ])")                 == R"({"type":"array","items":{"type":"string"}})" );
		CHECK ( Derive("[ \"a\", \xE2\x80\xA6 ]")          == R"({"type":"array","items":{"type":"string"}})" );
		CHECK ( Derive(R"([...])")                         == R"({"type":"array"})" );
		CHECK ( Derive(R"({ "id": 1, ... })")              == R"({"type":"object","properties":{"id":{"type":"integer"}},"required":["id"]})" );
		CHECK ( Derive("{ \"id\": 1\n ...\n \"name\": \"x\" }")
			== R"({"type":"object","properties":{"id":{"type":"integer"},"name":{"type":"string"}},"required":["id","name"]})" );
		// as a value
		CHECK ( Derive(R"({ "id": ... })")                 == R"({"type":"object","properties":{"id":{}},"required":["id"]})" );
		// in a string it stays a string
		CHECK ( Derive(R"({ "id": "..." })")               == R"({"type":"object","properties":{"id":{"type":"string"}},"required":["id"]})" );
	}

	SECTION("placeholders, type names and words")
	{
		CHECK ( Derive(R"({ "grade": <grade> })")          == R"({"type":"object","properties":{"grade":{}},"required":["grade"]})" );
		CHECK ( Derive(R"({ "hash": xxxxxx })")            == R"({"type":"object","properties":{"hash":{}},"required":["hash"]})" );
		CHECK ( Derive(R"({ "key": 1EA7-7AC0 })")          == R"({"type":"object","properties":{"key":{}},"required":["key"]})" );
		CHECK ( Derive(R"({ "a": bool, "b": string, "c": int, "d": Number, "e": array, "f": object })")
			== R"({"type":"object","properties":{"a":{"type":"boolean"},"b":{"type":"string"},"c":{"type":"integer"},"d":{"type":"number"},"e":{"type":"array"},"f":{"type":"object"}},"required":["a","b","c","d","e","f"]})" );

		// a placeholder as a key stands for arbitrary keys
		CHECK ( Derive(R"({ "<host>": 10, ... })")         == R"({"type":"object","additionalProperties":{"type":"integer"}})" );
		CHECK ( Derive(R"({ <host>: { "port": 80 } })")
			== R"({"type":"object","additionalProperties":{"type":"object","properties":{"port":{"type":"integer"}},"required":["port"]}})" );
		CHECK ( Derive(R"({ "name": "x", "<other>": "y" })")
			== R"({"type":"object","properties":{"name":{"type":"string"}},"required":["name"],"additionalProperties":{"type":"string"}})" );
	}

	SECTION("keys in the form of data")
	{
		// a URL, a path, a media type
		CHECK ( Derive(R"({ "https://example.com/a.jpg": "x", "https://example.com/b.jpg": "" })")
			== R"({"type":"object","$comment":"keys taken as data, not as names of properties: https://example.com/a.jpg https://example.com/b.jpg","additionalProperties":{"type":"string"}})" );
		CHECK ( Derive(R"({ "text/html": 1 })")
			== R"({"type":"object","$comment":"keys taken as data, not as names of properties: text/html","additionalProperties":{"type":"integer"}})" );

		// a number, a date, a hash
		CHECK ( Derive(R"({ "8192060332526898801": [ { "text": "a" } ], "17744524098734197171": [] })")
			== R"({"type":"object","$comment":"keys taken as data, not as names of properties: 8192060332526898801 17744524098734197171","additionalProperties":{"type":"array","items":{"type":"object","properties":{"text":{"type":"string"}},"required":["text"]}}})" );
		CHECK ( Derive(R"({ "2026-12-10": 1.5 })")
			== R"({"type":"object","$comment":"keys taken as data, not as names of properties: 2026-12-10","additionalProperties":{"type":"number"}})" );

		// groups of hex digits
		CHECK ( Derive(R"({ "FE16-A4BA-3858-60E5": 1 })")
			== R"({"type":"object","$comment":"keys taken as data, not as names of properties: FE16-A4BA-3858-60E5","additionalProperties":{"type":"integer"}})" );
		CHECK ( Derive(R"({ "f81d4fae-7dec-11d0-a765-00a0c91e6bf6": true })")
			== R"({"type":"object","$comment":"keys taken as data, not as names of properties: f81d4fae-7dec-11d0-a765-00a0c91e6bf6","additionalProperties":{"type":"boolean"}})" );

		// names and data in one object, and no more than three keys in the comment
		CHECK ( Derive(R"([ { "url": "/a", "3B0F-4446": 1, "60E5-FE16": 1 }, { "url": "/b", "60E5-FE16": 4, "838F-EB71": "x", "9000-0000": 2 } ])")
			== R"({"type":"array","items":{"type":"object","properties":{"url":{"type":"string"}},"required":["url"],"$comment":"keys taken as data, not as names of properties: 3B0F-4446 60E5-FE16 838F-EB71","additionalProperties":{"type":["integer","string"]}}})" );

		// these are names
		CHECK ( Derive(R"({ "dead-beef": 1, "AAAA-BBBB-CCCC-DDDD": 2, "abc-1234": 3, "a1": 4, "content-type": 5, "mx:regex": 6, "@type": 7, "$ref": 8, "größe": 9, "first name": 10, "": 11 })")
			== R"({"type":"object","properties":{"dead-beef":{"type":"integer"},"AAAA-BBBB-CCCC-DDDD":{"type":"integer"},"abc-1234":{"type":"integer"},"a1":{"type":"integer"},"content-type":{"type":"integer"},"mx:regex":{"type":"integer"},"@type":{"type":"integer"},"$ref":{"type":"integer"},"größe":{"type":"integer"},"first name":{"type":"integer"},"":{"type":"integer"}},"required":["dead-beef","AAAA-BBBB-CCCC-DDDD","abc-1234","a1","content-type","mx:regex","@type","$ref","größe","first name",""]})" );

		// the sample stays an example, and matches the schema
		KJSONSample Sample(R"({ "id": 7, "200": { "ok": true }, "404": { "ok": false } })");
		KJSONSchema Schema(Sample.GetSchema());

		CHECK ( Schema.Good() );
		CHECK ( Schema.GetNotes().empty() );
		CHECK ( Schema.Matches(kjson::Parse(R"({ "id": 7, "200": { "ok": true }, "404": { "ok": false } })")) );
		CHECK ( Schema.Matches(kjson::Parse(R"({ "id": 7, "500": { "ok": 1 } })")) == false );
		CHECK ( Sample.GetSchema(false).contains("\"examples\":[{\"id\":7,") );
	}

	SECTION("alternatives")
	{
		CHECK ( Derive(R"({ "mode": "fast" | "slow" })")   == R"({"type":"object","properties":{"mode":{"enum":["fast","slow"]}},"required":["mode"]})" );
		CHECK ( Derive(R"({ "flag": 0|1 })")               == R"({"type":"object","properties":{"flag":{"enum":[0,1]}},"required":["flag"]})" );
		CHECK ( Derive(R"({ "flag": {0|1} })")             == R"({"type":"object","properties":{"flag":{"enum":[0,1]}},"required":["flag"]})" );
		CHECK ( Derive(R"({ "mode": {"a"|"b"|"a"} })")     == R"({"type":"object","properties":{"mode":{"enum":["a","b"]}},"required":["mode"]})" );
		CHECK ( Derive(R"({ "error": null | "some text" })")
			== R"({"type":"object","properties":{"error":{"type":["null","string"]}},"required":["error"]})" );
		CHECK ( Derive(R"({ "to": "host" | { "to": "host", "status": 301 } })")
			== R"({"type":"object","properties":{"to":{"anyOf":[{"type":"string"},{"type":"object","properties":{"to":{"type":"string"},"status":{"type":"integer"}},"required":["to","status"]}]}},"required":["to"]})" );
		CHECK ( Derive(R"({ "id": int | string })")        == R"({"type":"object","properties":{"id":{"type":["integer","string"]}},"required":["id"]})" );
	}

	SECTION("optional keys")
	{
		CHECK ( Derive(R"({ "name": "x", "comment"?: "y" })")
			== R"({"type":"object","properties":{"name":{"type":"string"},"comment":{"type":"string"}},"required":["name"]})" );
		CHECK ( Derive(R"({ comment ? : "y" })")
			== R"({"type":"object","properties":{"comment":{"type":"string"}}})" );
	}

	SECTION("several samples")
	{
		KJSONSample Sample;

		CHECK ( Sample.empty() );
		CHECK ( Sample.Good()  );
		CHECK ( Sample.GetSchema(false) == R"({"$schema":"https://json-schema.org/draft/2020-12/schema"})" );

		CHECK ( Sample.Add(R"({ "id": 1, "name": "a" })")            > 0 );
		CHECK ( Sample.Add(R"({ "id": "x", "tags": [ "t" ] })")      > 0 );
		CHECK ( Sample.size() == 2 );

		CHECK ( Sample.GetSchema(false) == R"({"$schema":"https://json-schema.org/draft/2020-12/schema","type":"object","properties":{"id":{"type":["integer","string"]},"name":{"type":"string"},"tags":{"type":"array","items":{"type":"string"}}},"required":["id"],"examples":[{"id":1,"name":"a"},{"id":"x","tags":["t"]}]})" );

		// a sample that is not readable changes nothing
		auto sBefore = Sample.GetSchema(false);

		CHECK ( Sample.Add(R"({ "id": )") == 0 );
		CHECK ( Sample.Good() == false );
		CHECK ( Sample.size() == 2 );
		CHECK ( Sample.GetSchema(false) == sBefore );

		CHECK ( Sample.Add(R"({ "id": 2 })") > 0 );
		CHECK ( Sample.Good() );
		CHECK ( Sample.size() == 3 );
	}

	SECTION("examples")
	{
		// a complete document becomes an example
		KJSONSample Complete(R"({ 'name': "Jäne", "list": [ 1, 2, ], })");
		CHECK ( Complete.GetSchema(false).ends_with(R"("examples":[{"name":"Jäne","list":[1,2]}]})") );

		// a string that is not valid UTF-8 does not stop the output
		CHECK ( KJSONSample("{ \"name\": \"a\xff\" }").GetSchema(false).contains("\"examples\":[{\"name\":\"a") );

		// numbers keep their value
		CHECK ( KJSONSample(R"([ 18446744073709551615, -5, 1.5 ])").GetSchema(false).ends_with(R"("examples":[[18446744073709551615,-5,1.5]]})") );

		// a sample with a placeholder does not
		CHECK ( KJSONSample(R"({ "name": "...", "list": [ 1 ] })"    ).GetSchema(false).contains("examples") == false );
		CHECK ( KJSONSample(R"({ "name": "<the name>" })"            ).GetSchema(false).contains("examples") == false );
		CHECK ( KJSONSample(R"({ "name": "x", ... })"                ).GetSchema(false).contains("examples") == false );
		CHECK ( KJSONSample(R"({ "name": string })"                  ).GetSchema(false).contains("examples") == false );
		CHECK ( KJSONSample(R"({ "name"?: "x" })"                    ).GetSchema(false).contains("examples") == false );
		CHECK ( KJSONSample(R"({ "mode": "a" | "b" })"               ).GetSchema(false).contains("examples") == false );
	}

	SECTION("the schema is usable")
	{
		KJSONSample Sample(R"({
			"url": "https://example.com/",
			"count": 3,
			"error": null,
			"text": [ { "source": [ [ { "text": "Some random text" } ] ], "block_hash": "16790792941139576199" } ]
		})");

		REQUIRE ( Sample.Good() );

		KJSONSchema Schema(Sample.GetSchema());

		CHECK ( Schema.Good() );
		CHECK ( Schema.GetNotes().empty() );

		// the sample matches its own schema
		auto jSchema = kjson::Parse(Sample.GetSchema());

		REQUIRE ( jSchema("examples").is_array() );
		REQUIRE ( jSchema("examples").size() == 1 );
		CHECK   ( Schema.Matches(jSchema("examples")[0]) );

		CHECK   ( Schema.Matches(kjson::Parse(R"({ "url": "x", "count": 1, "error": "failed", "text": [] })")) );
		CHECK   ( Schema.Matches(kjson::Parse(R"({ "url": "x", "count": "1", "error": null, "text": [] })")) == false );
		CHECK   ( Schema.Matches(kjson::Parse(R"({ "url": "x", "error": null, "text": [] })"))               == false );
	}

	SECTION("pretty")
	{
		KJSONSample Sample(R"({ "zebra": "a:b,c", "apple": [ { "id": 1 } ] })");

		auto sPretty = Sample.GetSchema();

		CHECK ( sPretty.starts_with("{\n\t\"$schema\": \"https://json-schema.org/draft/2020-12/schema\",\n\t\"type\": \"object\",\n\t\"properties\": {\n\t\t\"zebra\": {\n") );
		CHECK ( sPretty.ends_with("\n}") );

		// the same schema as on one line
		sPretty.Replace("\n", "");
		sPretty.Replace("\t", "");
		sPretty.Replace("\": ", "\":");

		CHECK ( sPretty == Sample.GetSchema(false) );
	}

	SECTION("text around the sample")
	{
		KJSONSample Sample;

		// the text behind the sample is not read
		KStringView sText = "  { \"id\": 1 } and more text (which is not closed";

		CHECK ( Sample.Add(sText) == 13 );
		CHECK ( Sample.Good() );

		// a sample starts with a bracket
		CHECK ( Sample.Add("text { \"id\": 1 }") == 0 );
		CHECK ( Sample.GetError() == "a sample starts with { or [" );
	}

	SECTION("errors")
	{
		struct Bad
		{
			KStringView sSample;
			KStringView sError;
			std::size_t iLine;
		};

		static constexpr std::array<Bad, 14> Samples
		{{
			{ "{\n \"source\": [\n  {\n   [ { \"text\": \"x\" } ]\n  }\n ]\n}",  "value without a key in an object",                 4 },
			{ "{\n \"lines\": [\n  \"a\"\n  \"b\"\n ]\n}",                        "expected , or ] in array",                        4 },
			{ "{ \"a\": 1 \"b\": 2 }",                                            "expected , or } in object",                       1 },
			{ "{\n \"full_name\",\n \"links\": 1\n}",                             "expected : after key 'full_name'",                2 },
			{ "{ \"kind\": \"ph\": \"equiv\" }",                                  "expected , or } in object",                       1 },
			{ "[\n 1,\n ,,,\n]",                                                  "unexpected character ','",                        3 },
			{ "{\n \"a\": \"...\n}",                                              "string is not closed on its line",                2 },
			{ "{\n \"a\": [\n  1,\n",                                             "array is not closed",                             2 },
			{ "[\n {\n  \"a\": 1,\n",                                             "object is not closed",                            2 },
			{ "{ \"a\": <name\n }",                                               "placeholder is not closed on its line",           1 },
			{ "{ \"a\": 1, (a remark\n \"b\": 2 }",                               "remark in parentheses is not closed on its line", 1 },
			{ "{ \"a\": 1, -- a remark\n \"b\": 2 }",                             "expected a key, found '-'",                       1 },
			{ "{ \"a\": }",                                                       "unexpected character '}'",                        1 },
			{ "{ { \"a\": 1 } }",                                                 "value without a key in an object",                1 }
		}};

		for (const auto& Sample : Samples)
		{
			INFO ( Sample.sSample );

			KJSONSample Read(Sample.sSample);

			CHECK ( Read.Good()         == false         );
			CHECK ( Read.empty()                         );
			CHECK ( Read.GetError()     == Sample.sError );
			CHECK ( Read.GetErrorLine() == Sample.iLine  );
		}
	}

	SECTION("nesting depth")
	{
		KString sDeep(KJSONSample::MaxDepth, '[');
		sDeep.append(KJSONSample::MaxDepth, ']');

		CHECK ( KJSONSample(sDeep).Good() );

		sDeep.insert(0, "[");
		sDeep += ']';

		KJSONSample TooDeep(sDeep);

		CHECK ( TooDeep.Good()     == false );
		CHECK ( TooDeep.GetError() == "the sample is nested too deep" );
	}
}
