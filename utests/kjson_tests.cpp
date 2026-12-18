#include "catch.hpp"
#include <dekaf2/data/json/kjson.h>
#include <dekaf2/data/sql/krow.h>
#include <dekaf2/io/streams/kstringstream.h>
#include <limits>
#include <vector>

// we use implicit conversions in the tests, which we switch off in LJSON when we wrap it
// therefore these tests only complete without wrapped JSON
#ifndef DEKAF2_WRAPPED_KJSON

using namespace dekaf2;

namespace {
LJSON jsonAsPar(const LJSON& json = LJSON{})
{
	return json;
}
}

TEST_CASE("LJSON")
{
	SECTION("Basic construction")
	{
		LJSON j1;
		kjson::Parse(j1, R"(
	{
	 "key1": "val1",
	 "key2": "val2",
	 "list": [1, 0, 2],
	 "object": {
	  "currency": "USD",
	  "value": 42.99
	 }
	}
	)");

		KString value;
		value = j1["key1"];
		const KString& sref = j1["key1"];
		CHECK ( sref == "val1" );
		CHECK ( value == "val1" );
		value = j1["key2"_ksz];
		CHECK ( value == "val2" );

		value = j1["object"]["currency"];
		CHECK ( value == "USD" );
		double d = j1["object"]["value"];
		CHECK ( d == 42.99 );
		LJSON j2 = j1["object"_ksv];
		value = j2["currency"];
		CHECK ( value == "USD" );
		d = j2["value"];
		CHECK ( d == 42.99 );
		KString sKey;
		sKey = "key1";
		value = j1[sKey];
		CHECK ( value == "val1" );
		if (!kjson::IsObject(j1, "object"))
		{
			CHECK ( false );
		}
		if (!kjson::IsObject(j1, "object"_ks))
		{
			CHECK ( false );
		}
		if (!kjson::IsObject(j1, "object"_ksv))
		{
			CHECK ( false );
		}
		if (!kjson::IsObject(j1, "object"_ksz))
		{
			CHECK ( false );
		}
		if (j1.is_object())
		{
			LJSON obj = j1["object"];
			if (!obj.is_object())
			{
				CHECK ( false );
			}
			value = obj["currency"];
			CHECK ( value == "USD" );
		}
		else
		{
			CHECK ( false );
		}

		value = kjson::GetString(j1, "key2");
		CHECK ( value == "val2" );

		value = kjson::GetString(j1, "not existing");
		CHECK ( value == "" );
	}

	SECTION("Initializer list construction")
	{
		LJSON j1 = {
			{"pi", 3.141},
			{"happy", true},
			{"key1", "val1"},
			{"key2", "val2"},
			{"nothing", nullptr},
			{"answer", {
				{"everything", 42}
			}},
			{"list", {1, 0, 2}},
			{"object", {
				{"currency", "USD"},
				{"value", 42.99}
			}}
		};

		KString value = j1["key1"];
		CHECK ( value == "val1" );
		value = j1["key2"];
		CHECK ( value == "val2" );

		value = j1["object"]["currency"];
		CHECK ( value == "USD" );
		double d = j1["object"]["value"];
		CHECK ( d == 42.99 );
		LJSON j2 = j1["object"];
		value = j2["currency"];
		CHECK ( value == "USD" );
		d = j2["value"];
		CHECK ( d == 42.99 );
	}

	SECTION("LJSON basic ops")
	{
		LJSON obj;
		obj["one"] = 1;
		obj["two"] = 2;
		LJSON child;
		child["duck"] = "donald";
		child["pig"]  = "porky";
		LJSON arr1 = LJSON::array();
		LJSON arr2 = LJSON::array();
		arr1 += child;
		arr1 += child;
		obj["three"] = arr1;
		obj["four"] = arr2;
	}

	SECTION("LJSON - KROW interoperability")
	{
		KROW row;
		row.AddCol("first", "value1");
		row.AddCol("second", "value2");
		row.AddCol("third", 12345);

		CHECK( row["first"] == "value1" );
		CHECK( row["second"] == "value2" );
		CHECK( row["third"].Int64() == 12345 );

		LJSON obj = row;
		CHECK( obj["first"] == "value1" );
		CHECK( obj["second"] == "value2" );
		CHECK( obj["third"] == 12345 );
	}

	SECTION("KROW - LJSON interoperability")
	{
		LJSON json;
		json["first"] = "value1";
		json["second"] = "value2";
		json["third"] = 12345;

		KROW row = json;
		CHECK( row["first"] == "value1" );
		CHECK( row["second"] == "value2" );
		CHECK( row["third"].Int64() == 12345 );

		LJSON json2 = row;

		CHECK ( json == json2 );

		KROW row2;
		row2.AddCol("fourth", "value4");

		row2 += json;
		CHECK( row2["first"] == "value1" );
		CHECK( row2["second"] == "value2" );
		CHECK( row2["third"].Int64() == 12345 );
		CHECK( row2["fourth"] == "value4" );
	}

	SECTION("Implicit merge")
	{
		LJSON obj1, obj2;
		obj1["key1"] = 14;
		obj2["key2"] += obj1;
		CHECK ( obj2.dump() == R"({"key2":[{"key1":14}]})" );

		LJSON  tjson;
		LJSON& jheaders = tjson["headers"] = LJSON::object();
		jheaders += { "one", "oneval" };
		jheaders += { "two", "twoval" };
		CHECK ( tjson.dump() == R"({"headers":{"one":"oneval","two":"twoval"}})" );

		LJSON a1, a2;
		a2 = LJSON::array();
		a2 += "1";
		a2 += "2";
		a2 += "3";
		a1["e"] += a2;
		CHECK ( a1.dump() == R"({"e":[["1","2","3"]]})" );

		a1 = LJSON();
		a2 = LJSON::array();
		a2.push_back("1");
		a2.push_back("2");
		a2.push_back("3");
		a1["e"] += a2;
		CHECK ( a1.dump() == R"({"e":[["1","2","3"]]})" );
	}

	SECTION("Print")
	{
		LJSON json = {
			{"pi", 3.141529},
			{"happy", true},
			{"key1", "val1"},
			{"key2", "val2"},
			{"days", 365 },
			{"nothing", nullptr},
			{"answer", {
				{"everything", 42}
			}},
			{"list", {1, 0, 2}},
			{"object", {
				{"currency", "USD"},
				{"value", 42.99}
			}}
		};

		KString sString = Print(json);
		static constexpr KStringView sExpected1 = R"({"answer":{"everything":42},"days":365,"happy":true,"key1":"val1","key2":"val2","list":[1,0,2],"nothing":null,"object":{"currency":"USD","value":42.99},"pi":3.141529})";
		CHECK ( sString == sExpected1 );

		sString = Print(json["key1"]);
		static constexpr KStringView sExpected2 = "val1";
		CHECK ( sString == sExpected2 );

		sString = Print(json["days"]);
		static constexpr KStringView sExpected3 = "365";
		CHECK ( sString == sExpected3 );

		sString = Print(json["pi"]);
		static constexpr KStringView sExpected4 = "3.141529";
		CHECK ( sString == sExpected4 );

		sString = Print(json["wrong"]);
		static constexpr KStringView sExpected5 = "NULL";
		CHECK ( sString == sExpected5 );

		sString = Print(json["nothing"]);
		static constexpr KStringView sExpected6 = "NULL";
		CHECK ( sString == sExpected6 );

		sString = Print(json["list"]);
		static constexpr KStringView sExpected7 = "[1,0,2]";
		CHECK ( sString == sExpected7 );

		sString = Print(json["answer"]);
		static constexpr KStringView sExpected8 = "{\"everything\":42}";
		CHECK ( sString == sExpected8 );

	}

	SECTION("Contains (array)")
	{
		LJSON json;
		json = LJSON::array();
		json += "value1";
		json += "value2";
		json += "value3";
		json += "value4";
		json += "value6";
		json += "value7";

		CHECK ( Contains(json, "value3") == true  );
		CHECK ( Contains(json, "value9") == false );
	}

	SECTION("Contains (object)")
	{
		LJSON json;
		json = LJSON::object();
		json += { "key1", "value1" };
		json += { "key2", "value2" };
		json += { "key3", "value3" };
		json += { "key4", "value4" };
		json += { "key5", "value5" };
		json += { "key6", "value6" };
		json += { "key7", "value7" };

		CHECK ( Contains(json, "key3") == true  );
		CHECK ( Contains(json, "key9") == false );
	}

	SECTION("GetObjectRef")
	{
		LJSON json = {
			{"pi", 3.141529},
			{"happy", true},
			{"key1", "val1"},
			{"key2", "val2"},
			{"days", 365 },
			{"nothing", nullptr},
			{"answer", {
				{"everything", 42}
			}},
			{"list", {1, 0, 2}},
			{"object", {
				{"currency", "USD"},
				{"value", 42.99}
			}}
		};

		const LJSON& object = kjson::GetObjectRef(json, "object");

		CHECK ( object["currency"] == "USD" );
		CHECK ( object["value"]    == 42.99 );
	}

	SECTION("implicit instantiation")
	{
		KString sVal1 { "val1" };
		auto json = jsonAsPar(
							  {
								  {"pi", 3.141529},
								  {"happy", true},
								  {"key1", sVal1},
								  {"key2", "val2"},
								  {"days", 365 }
							  });

		CHECK ( json.dump() == R"({"days":365,"happy":true,"key1":"val1","key2":"val2","pi":3.141529})" );

		json = jsonAsPar(
						 {{
							 {"pi", 3.141529},
							 {"happy", true},
							 {"key1", sVal1},
							 {"key2", "val2"},
							 {"days", 365 }
						 },
							 {
								 {"pa", 3.141529},
								 {"happy", false},
								 {"key1", "val3"},
								 {"key2", "val4"},
								 {"days", 180 }
							 }});

		CHECK ( json.dump() == R"([{"days":365,"happy":true,"key1":"val1","key2":"val2","pi":3.141529},{"days":180,"happy":false,"key1":"val3","key2":"val4","pa":3.141529}])" );
	}

	SECTION("Increment")
	{
		LJSON json;
		json["val1"] = "string";
		Increment(json, "val1",  5);
		Increment(json, "val1", 10);
		Increment(json, "val1");
		CHECK ( json["val1"] == 16 );
	}

	SECTION("Decrement")
	{
		LJSON json;
		Increment(json, "val1", 10);
		Decrement(json, "val1",  2);
		Decrement(json, "val1");
		CHECK ( json["val1"] == 7 );
	}

	SECTION("null")
	{
		LJSON json;
		CHECK ( json.is_null() );
		CHECK ( json.dump(-1) == "null" );
		json = LJSON::object();
		CHECK ( json.is_object() );
		CHECK ( json.dump(-1) == "{}" );
		json = LJSON::parse("null");
		CHECK ( json.is_null() );
		CHECK ( json.dump(-1) == "null" );
	}

	SECTION("KStringView")
	{
		std::vector<KStringView> View { "one", "two", "three", "four", "five" };
		LJSON json
		{
			{ "view", View   }
		};
		CHECK ( json.dump(-1) == R"({"view":["one","two","three","four","five"]})" );
	}

	SECTION("Select")
	{
		LJSON j1 = {
			{"pi", 3.141},
			{"happy", true},
			{"key1", "val1"},
			{"key2", "val2"},
			{"nothing", nullptr},
			{"answer", {
				{"everything", 42},
				{"nothing", "naught"},
				{"few", { "one", "two", "three"}}
			}},
			{"ilist", {1, 0, 2}},
			{"slist", {"one", "two", "three"}},
			{"object", {
				{"currency", "USD"},
				{"value", 42.99}
			}}
		};

		CHECK ( kjson::Select(j1, "/key2") == "val2" );
		CHECK ( kjson::Select(j1, "key2" ) == "val2" );
		CHECK ( kjson::Select(j1, "/answer/nothing") == "naught" );
		CHECK ( kjson::Select(j1, ".answer.nothing" ) == "naught" );
		CHECK ( kjson::Select(j1, "/answer/few/1"  ) == "two" );
		CHECK ( kjson::Select(j1, ".answer.few[0]"  ) == "one" );
		CHECK ( kjson::Select(j1, "/slist/0") == "one" );
		CHECK ( kjson::Select(j1, "/slist/1") == "two" );
		CHECK ( kjson::Select(j1, ".slist[0]") == "one" );
		CHECK ( kjson::Select(j1, ".slist[1]") == "two" );
		CHECK ( kjson::Select(j1, ".slist[4]") == LJSON() );
		CHECK ( kjson::Select(j1, "/answer/unknown") == LJSON() );
		CHECK ( kjson::Select(j1, "/answer/unknown") != "something" );
	}

	SECTION("SelectString")
	{
		LJSON j1 = {
			{"pi", 3.141},
			{"happy", true},
			{"key1", "val1"},
			{"key2", "val2"},
			{"nothing", nullptr},
			{"answer", {
				{"everything", 42},
				{"nothing", "naught"},
				{"few", { "one", "two", "three"}}
			}},
			{"ilist", {1, 0, 2}},
			{"slist", {"one", "two", "three"}},
			{"object", {
				{"currency", "USD"},
				{"value", 42.99}
			}}
		};

		CHECK ( kjson::SelectString(j1, "/key2") == "val2" );
		CHECK ( kjson::SelectString(j1, "key2" ) == "val2" );
		CHECK ( kjson::SelectString(j1, "/answer/nothing") == "naught" );
		CHECK ( kjson::SelectString(j1, ".answer.nothing" ) == "naught" );
		CHECK ( kjson::SelectString(j1, "/answer/few/1"  ) == "two" );
		CHECK ( kjson::SelectString(j1, ".answer.few[0]"  ) == "one" );
		CHECK ( kjson::SelectString(j1, "/slist/0") == "one" );
		CHECK ( kjson::SelectString(j1, "/slist/1") == "two" );
		CHECK ( kjson::SelectString(j1, ".slist[0]") == "one" );
		CHECK ( kjson::SelectString(j1, ".slist[1]") == "two" );
		CHECK ( kjson::SelectString(j1, ".slist[4]") == "" );
		CHECK ( kjson::SelectString(j1, "/answer/unknown") == "" );
	}

	SECTION("SelectObject")
	{
		LJSON j1 = {
			{"pi", 3.141},
			{"happy", true},
			{"key1", "val1"},
			{"key2", "val2"},
			{"nothing", nullptr},
			{"answer", {
				{"everything", 42},
				{"nothing", "naught"},
				{"few", { "one", "two", "three"}}
			}},
			{"ilist", {1, 0, 2}},
			{"slist", {"one", "two", "three"}},
			{"object", {
				{"currency", "USD"},
				{"value", 42.99}
			}}
		};

		CHECK ( kjson::SelectObject(j1, "/answer").dump() == R"({"everything":42,"few":["one","two","three"],"nothing":"naught"})" );
		CHECK ( kjson::SelectObject(j1, "/answer/nothing") == LJSON() );
		CHECK ( kjson::SelectObject(j1, "/pi") == LJSON() );
	}

	SECTION("Implicit conversion")
	{
		LJSON j1 = {
			{"pi", 3.141},
			{"happy", true},
			{"key1", "val1"},
			{"key2", "val2"},
			{"nothing", nullptr},
			{"answer", {
				{"everything", 42},
				{"nothing", "naught"},
				{"few", { "one", "two", "three"}}
			}},
			{"ilist", {1, 0, 2}},
			{"slist", {"one", "two", "three"}},
			{"object", {
				{"currency", "USD"},
				{"value", 42.99}
			}}
		};

		uint64_t                 iAnswer = j1["answer"]["everything"];
		double                        pi = j1["pi"];
		bool                      bHappy = j1["happy"];
		KString                     sVal = j1["key1"];
		std::vector<int>             Vec = j1["ilist"];
//		std::map<std::string, LJSON> Map = j1["slist"];

		CHECK ( iAnswer == 42 );
		CHECK ( pi == 3.141 );
		CHECK ( bHappy == true );
		CHECK ( sVal == "val1" );
		CHECK ( Vec == (std::vector<int>{ 1, 0, 2 }) );
	}

	SECTION("Assignment")
	{
		LJSON j1;
		j1["Key1"] = "Value1";
		j1["Key2"] = 0.2435;
		j1["Key3"] = std::numeric_limits<uint64_t>::max();
		j1["Key4"] = 2435;
		j1["Key5"] = {
			{"answer", {
				{"everything", 42},
				{"nothing", "naught"},
				{"few", { "one", "two", "three"}}
			}}
		};
		CHECK ( j1["Key1"] == "Value1" );
		CHECK ( j1["Key2"] == 0.2435 );
		CHECK ( j1["Key3"] == std::numeric_limits<uint64_t>::max() );
		CHECK ( j1["Key4"] == 2435 );
	}

	SECTION("Primitives")
	{
		{
			LJSON j = 123;
			uint64_t i = j;
			CHECK ( i == 123 );
		}
		{
			LJSON j = 1.23;
			double d = j;
			CHECK ( d == 1.23 );
		}
		{
			LJSON j = true;
			bool b = j;
			CHECK ( b == true );
		}
		{
			LJSON j = "string";
			KString s = j;
			CHECK ( s == "string" );
		}
	}

	SECTION("Merge")
	{
		{
			LJSON j1 = {
				{"answer", {
					{"everything", 42},
					{"nothing", "naught"},
					{"few", { "one", "two", "three"}}
				}}
			};
			LJSON j2 = {{
				"object", {
					{"currency", "USD"},
					{"value", 42.99}
				}
			}};
			kjson::Merge(j1, j2);
			CHECK (j1.dump() == R"({"answer":{"everything":42,"few":["one","two","three"],"nothing":"naught"},"object":{"currency":"USD","value":42.99}})" );
		}
		{
			LJSON j1;
			LJSON j2 = { 1, 2, 3, 4 };
			kjson::Merge(j1, j2);
			CHECK (j1.dump() == R"([1,2,3,4])" );
		}
		{
			LJSON j1;
			LJSON j2 = "hello world";
			kjson::Merge(j1, j2);
			CHECK (j1.dump() == R"("hello world")" );
		}
		{
			LJSON j1;
			LJSON j2 = 46;
			kjson::Merge(j1, j2);
			CHECK (j1.dump() == R"(46)" );
		}
		{
			LJSON j1 = { 1, 2, 3, 4 };
			LJSON j2 = { 5, 6, 7, 8 };
			kjson::Merge(j1, j2);
			CHECK (j1.dump() == R"([1,2,3,4,5,6,7,8])" );
		}
		{
			LJSON j1 = { 1, 2, 3, 4 };
			LJSON j2 = 55;
			kjson::Merge(j1, j2);
			CHECK (j1.dump() == R"([1,2,3,4,55])" );
		}
		{
			LJSON j1 = { 1, 2, 3, 4 };
			LJSON j2 = "hello";
			kjson::Merge(j1, j2);
			CHECK (j1.dump() == R"([1,2,3,4,"hello"])" );
		}
		{
			LJSON j1 = { 1, 2, 3, 4 };
			LJSON j2 = { "hello", 5, "world" };
			kjson::Merge(j1, j2);
			CHECK (j1.dump() == R"([1,2,3,4,"hello",5,"world"])" );
		}
		{
			LJSON j1 = { 1, 2, 3, 4 };
			LJSON j2 = {{
				"object", {
					{"currency", "USD"},
					{"value", 42.99}
				}
			}};
			kjson::Merge(j1, j2);
			CHECK (j1.dump() == R"([1,2,3,4,{"object":{"currency":"USD","value":42.99}}])" );
		}
	}

	SECTION("format")
	{
		LJSON j1 = "hello world";
		CHECK ( kFormat("{}", j1) == "hello world" );
		j1 = 123;
		CHECK ( kFormat("{}", j1) == "123" );
		j1 = 1.23;
		CHECK ( kFormat("{}", j1) == "1.23" );
		j1 = true;
		CHECK ( kFormat("{}", j1) == "true" );
		j1 = nullptr;
		CHECK ( kFormat("{}", j1) == "NULL" );
		j1 = { 1, 2, 3, 4,
			{
				{ "object",
					{
						{"currency", "USD"},
						{"value",    42.99}
					}
				}
			}
		};
		CHECK ( kFormat("{}", j1) == R"([1,2,3,4,{"object":{"currency":"USD","value":42.99}}])" );
	}
}
#endif

// LOrderedJSON is independent of the KJSON wrapping - test it unconditionally
TEST_CASE("LOrderedJSON")
{
	using namespace dekaf2;

	SECTION("insertion order is preserved")
	{
		LOrderedJSON j;
		j["type"]                 = "PROJECT";
		j["key"]["projectId"]     = "6a38a";
		j["config"]["name"]       = "Test";
		j["config"]["autoStart"]  = true;
		j["state"]["status"]      = "IN_PROGRESS";
		// would sort first in a std::map backed object
		j["aardvark"]             = 1;

		CHECK ( j.dump() == R"({"type":"PROJECT","key":{"projectId":"6a38a"},"config":{"name":"Test","autoStart":true},"state":{"status":"IN_PROGRESS"},"aardvark":1})" );
	}

	SECTION("parse and dump keep the document order")
	{
		KStringView sDoc = R"({"zulu":1,"alpha":{"november":2,"charlie":3},"mike":[{"yankee":4,"bravo":5}]})";

		auto j = LOrderedJSON::parse(sDoc.begin(), sDoc.end());

		CHECK ( j.dump() == sDoc );
	}

	SECTION("dekaf2 string types interoperate")
	{
		KString     sKey  = "first";
		KStringView svVal = "value1";

		LOrderedJSON j;
		j[sKey]     = svVal;
		j["second"] = KString("value2");

		CHECK ( j.dump() == R"({"first":"value1","second":"value2"})" );
		CHECK ( j["first"].get<KString>() == "value1" );
	}
}

TEST_CASE("kjson::Parse nesting depth")
{
	using namespace dekaf2;

	auto Nested = [](std::size_t iDepth) -> KString
	{
		KString sJSON;
		sJSON.reserve(iDepth * 2);
		for (std::size_t i = 0; i < iDepth; ++i) sJSON += '[';
		for (std::size_t i = 0; i < iDepth; ++i) sJSON += ']';
		return sJSON;
	};

	SECTION("depth at the limit is accepted")
	{
		LJSON   json;
		KString sError;
		CHECK ( kjson::Parse(json, Nested(kjson::MaxParseDepth), sError) == true );
		CHECK ( sError.empty() );
		CHECK ( json.is_array() );
	}

	SECTION("depth beyond the limit is a parse error, from a string")
	{
		LJSON   json;
		KString sError;
		CHECK ( kjson::Parse(json, Nested(kjson::MaxParseDepth + 1), sError) == false );
		CHECK ( sError.contains("nesting depth") );
		CHECK ( json.is_null() );
	}

	SECTION("depth beyond the limit is a parse error, from a stream")
	{
		LJSON   json;
		KString sError;
		auto sJSON = Nested(kjson::MaxParseDepth + 1);
		KInStringStream iss(sJSON);
		CHECK ( kjson::Parse(json, iss, sError) == false );
		CHECK ( sError.contains("nesting depth") );
	}

	SECTION("depth beyond the limit throws in the throwing variant")
	{
		LJSON json;
		CHECK_THROWS_AS ( kjson::Parse(json, Nested(kjson::MaxParseDepth + 1)), const LJSON::exception& );
	}

	SECTION("objects count as levels, too")
	{
		LJSON   json;
		KString sError;
		KString sJSON;
		for (std::size_t i = 0; i < kjson::MaxParseDepth + 1; ++i) sJSON += "{\"a\":";
		sJSON += "1";
		for (std::size_t i = 0; i < kjson::MaxParseDepth + 1; ++i) sJSON += '}';
		CHECK ( kjson::Parse(json, sJSON, sError) == false );
		CHECK ( sError.contains("nesting depth") );
	}
}

TEST_CASE("kjson::Parse after the value")
{
	using namespace dekaf2;

	SECTION("white space after the value is no error")
	{
		LJSON   json;
		KString sError;

		CHECK ( kjson::Parse(json, "{\"a\":1} \t\r\n\n  \n", sError) );
		CHECK ( sError.empty() );
		CHECK ( json.dump() == R"({"a":1})" );
	}

	SECTION("a second value is an error, also in a line of its own")
	{
		LJSON   json;
		KString sError;

		// input with one value per line is read by KNDJSONParser
		CHECK ( kjson::Parse(json, "{\"a\":1}\n{\"a\":2}\n", sError) == false );
		CHECK ( sError.empty() == false );
	}
}

namespace {

// strings that are no UTF-8
const std::vector<dekaf2::KStringView> s_NoUTF8
{
	"\x80",                      // a continuation byte alone
	"\xC3",                      // the end inside of a sequence of two
	"\xE2\x82",                  // the end inside of a sequence of three
	"\xF0\x9F\x98",              // the end inside of a sequence of four
	"\xC0\x80",                  // overlong
	"\xC1\xBF",                  // overlong
	"\xE0\x80\x80",              // overlong
	"\xF0\x80\x80\x80",          // overlong
	"\xED\xA0\x80",              // a surrogate
	"\xED\xBF\xBF",              // a surrogate
	"\xF4\x90\x80\x80",          // above U+10FFFF
	"\xF8\x88\x80\x80\x80",      // a lead byte for five
	"\xFF",
	"\xFE",
	"\xC3\x28",                  // ASCII instead of the continuation byte
	"\xE2\x28\xA1",
	"abc\xC3",
	"abcdefghijklmnop\x80qrstuvwxyz",
	"gr\xC3\xB6\xC3\x9F" "er \xE4 kaputt", // valid sequences in front of a Latin-1 byte
	"plain text of some length in front of the last byte \xE4",
};

// strings that are UTF-8
const std::vector<dekaf2::KStringView> s_UTF8
{
	"",
	"a",
	"gr\xC3\xB6\xC3\x9F" "er",                                  // two bytes
	"\xE2\x82\xAC 100",                                         // three bytes
	"\xF0\x9F\x98\x80",                                         // four bytes
	"\xED\x9F\xBF\xEE\x80\x80",                                 // the codepoints next to the surrogates
	"\xF4\x8F\xBF\xBF",                                         // U+10FFFF
	"\xC2\x80\xDF\xBF\xE0\xA0\x80\xEF\xBF\xBF\xF0\x90\x80\x80", // the first and last of each length
	"\xE5\x90\xBE\xE8\xBC\xA9\xE3\x81\xAF\xE7\x8C\xAB\xE3\x81\xA7\xE3\x81\x82\xE3\x82\x8B\xE3\x80\x82",
	"Die Stra\xC3\x9F" "e f\xC3\xBChrt \xC3\xBC" "ber die Br\xC3\xBC" "cke zur M\xC3\xBChle",
	"\x7F",
};

} // end of anonymous namespace

TEST_CASE("kjson::Dump")
{
	using namespace dekaf2;

	// kjson::Dump() has the output of the serializer of the json library
	auto Same = [](const LJSON& json)
	{
		for (int iIndent : { -1, 0, 1, 4 })
		{
			for (char chIndent : { ' ', '\t' })
			{
				INFO ( iIndent );
				CHECK ( kjson::Dump(json, iIndent, chIndent) == json.dump(iIndent, chIndent) );
			}
		}
	};

	SECTION("all types of values")
	{
		LJSON j;
		j["object"]   = { { "a", 1 }, { "b", { { "c", nullptr } } } };
		j["array"]    = { 1, "two", 3.5, false, nullptr, LJSON::array(), LJSON::object() };
		j["string"]   = "text";
		j["true"]     = true;
		j["false"]    = false;
		j["null"]     = nullptr;
		j["unsigned"] = 42u;
		j["integer"]  = -42;
		j["float"]    = 0.25;
		j["empty object"] = LJSON::object();
		j["empty array"]  = LJSON::array();
		j["empty string"] = "";
		j[""]             = "empty key";

		CHECK ( kjson::Dump(j) == R"({"":"empty key","array":[1,"two",3.5,false,null,[],{}],"empty array":[],"empty object":{},"empty string":"","false":false,"float":0.25,"integer":-42,"null":null,"object":{"a":1,"b":{"c":null}},"string":"text","true":true,"unsigned":42})" );
		CHECK ( kjson::Dump(j["object"], 1, '\t') == "{\n\t\"a\": 1,\n\t\"b\": {\n\t\t\"c\": null\n\t}\n}" );
		Same(j);

		for (const auto& Element : j)
		{
			// each value on its own, too
			Same(Element);
		}

		Same(LJSON{});
		Same(LJSON::array({ LJSON::array({ LJSON::array() }) }));
	}

	SECTION("numbers")
	{
		LJSON j = LJSON::array();

		for (int64_t iValue : { int64_t(0), int64_t(-1), int64_t(9), int64_t(-10), int64_t(99), int64_t(-100), int64_t(12345678901234), std::numeric_limits<int64_t>::max(), std::numeric_limits<int64_t>::min() })
		{
			j.push_back(iValue);
		}

		for (uint64_t iValue = 1; iValue < std::numeric_limits<uint64_t>::max() / 10; iValue *= 10)
		{
			// all counts of digits
			j.push_back(iValue);
			j.push_back(iValue - 1);
		}

		j.push_back(std::numeric_limits<uint64_t>::max());

		for (double fValue : { 0.0, -0.0, 1.0, -1.5, 0.1, 1e21, 1e-7, 123456789.125, 1.7976931348623157e308, 5e-324, 2.2250738585072014e-308, 3.141592653589793 })
		{
			j.push_back(fValue);
		}

		// values that JSON does not have
		j.push_back(std::numeric_limits<double>::quiet_NaN());
		j.push_back(std::numeric_limits<double>::infinity());
		j.push_back(-std::numeric_limits<double>::infinity());

		CHECK ( kjson::Dump(LJSON(std::numeric_limits<int64_t>::min())) == "-9223372036854775808" );
		CHECK ( kjson::Dump(LJSON(std::numeric_limits<double>::quiet_NaN())) == "null" );
		Same(j);
	}

	SECTION("characters that are escaped")
	{
		for (int ch = 0; ch < 0x80; ++ch)
		{
			// alone, and at each position of a text that is longer than one step of the search
			KString sText(20, 'x');

			for (std::size_t iPos = 0; iPos < sText.size(); ++iPos)
			{
				sText[iPos] = static_cast<char>(ch);
				LJSON j = sText;
				INFO ( ch );
				CHECK ( kjson::Dump(j) == j.dump() );
				sText[iPos] = 'x';
			}

			LJSON j = KString(1, static_cast<char>(ch));
			CHECK ( kjson::Dump(j) == j.dump() );
		}

		CHECK ( kjson::Dump(LJSON("a\"b\\c\n\t\r\b\f\x01\x1f\x7f")) == R"("a\"b\\c\n\t\r\b\f\u0001\u001f)" "\x7f\"" );

		// as a key
		LJSON j;
		j["a\"b\\c\nd"] = 1;
		CHECK ( kjson::Dump(j) == R"({"a\"b\\c\nd":1})" );
		Same(j);
	}

	SECTION("UTF-8")
	{
		LJSON j = LJSON::object();

		for (auto sText : s_UTF8)
		{
			j[sText] = sText;
			// behind ASCII text of each length up to more than two steps of the search
			for (std::size_t iLength = 0; iLength < 20; ++iLength)
			{
				LJSON jText = KString(iLength, 'a') + sText + "\n" + sText;
				CHECK ( kjson::Dump(jText) == jText.dump() );
			}
		}

		Same(j);
	}

	SECTION("strings that are no UTF-8")
	{
		for (auto sText : s_NoUTF8)
		{
			for (bool bAsKey : { false, true })
			{
				LJSON j;

				if (bAsKey)
				{
					j["valid"] = 1;
					j[sText]   = 2;
				}
				else
				{
					j = { "valid", sText, "valid" };
				}

				// the exception of the json library
				KString sExpected;
				KString sError;

				try
				{
					auto s = j.dump();
				}
				catch (const LJSON::exception& ex)
				{
					sExpected = ex.what();
				}

				try
				{
					auto s = kjson::Dump(j);
				}
				catch (const LJSON::exception& ex)
				{
					sError = ex.what();
				}

				CHECK ( sExpected.empty() == false );
				CHECK ( sError == sExpected );
				CHECK_THROWS_AS ( kjson::Dump(j), const LJSON::type_error& );

				// and its output with the other error handlers
				for (auto Handler : { LJSON::error_handler_t::replace, LJSON::error_handler_t::ignore })
				{
					CHECK ( kjson::Dump(j, -1, ' ', false, Handler) == j.dump(-1, ' ', false, Handler) );
					CHECK ( kjson::Dump(j,  1, ' ', false, Handler) == j.dump( 1, ' ', false, Handler) );
				}
			}
		}

		CHECK ( kjson::Dump(LJSON("a\xE4z"), -1, ' ', false, LJSON::error_handler_t::replace) == "\"a\xEF\xBF\xBDz\"" );
		CHECK ( kjson::Dump(LJSON("a\xE4z"), -1, ' ', false, LJSON::error_handler_t::ignore ) == "\"az\"" );
	}

	SECTION("escaping to ASCII")
	{
		LJSON j = { "gr\xC3\xB6\xC3\x9F" "er", "\xF0\x9F\x98\x80", "plain", "a\xE4z" };

		CHECK ( kjson::Dump(LJSON("\xC3\xB6\xF0\x9F\x98\x80"), -1, ' ', true) == R"("\u00f6\ud83d\ude00")" );
		CHECK ( kjson::Dump(j, -1, ' ', true, LJSON::error_handler_t::replace) == j.dump(-1, ' ', true, LJSON::error_handler_t::replace) );
		CHECK_THROWS_AS ( kjson::Dump(j, -1, ' ', true), const LJSON::type_error& );
	}

	SECTION("binary values")
	{
		LJSON j;
		j["data"]  = LJSON::binary({ 1, 2, 255 });
		j["typed"] = LJSON::binary({ 3, 4 }, 42);
		j["text"]  = "text";

		CHECK ( kjson::Dump(j) == R"({"data":{"bytes":[1,2,255],"subtype":null},"text":"text","typed":{"bytes":[3,4],"subtype":42}})" );
		Same(j);
	}

	SECTION("output of any length")
	{
		// strings and documents around the sizes of blocks in the serializer
		KString sText;
		LJSON   jArray = LJSON::array();

		for (std::size_t iLength = 0; iLength < 3000; iLength += 7)
		{
			sText.resize(iLength, 'a' + static_cast<char>(iLength % 26));
			LJSON j = sText;
			CHECK ( kjson::Dump(j) == j.dump() );
			jArray.push_back(iLength);
			jArray.push_back(sText.Left(iLength % 50));
		}

		CHECK ( kjson::Dump(jArray)          == jArray.dump()         );
		CHECK ( kjson::Dump(jArray, 2)       == jArray.dump(2)        );

		// one escape in a long string
		sText[1500] = '"';
		LJSON j = { sText, sText };
		CHECK ( kjson::Dump(j) == j.dump() );
	}

	SECTION("deep indents")
	{
		// the json library changes the indent character above 512 characters of indent
		LJSON j = 1;

		for (int i = 0; i < 300; ++i)
		{
			j = (i & 1) ? LJSON::array({ j }) : LJSON::object({ { "k", j } });
		}

		CHECK ( kjson::Dump(j, 1, '\t') == j.dump(1, '\t') );
		CHECK ( kjson::Dump(j, 2, '\t') == j.dump(2, '\t') );
		CHECK ( kjson::Dump(j, 3, ' ' ) == j.dump(3, ' ' ) );
		CHECK ( kjson::Dump(j)          == j.dump()        );
	}

#ifdef DEKAF2_WRAPPED_KJSON
	SECTION("KJSON")
	{
		KJSON j;
		j["text"]  = "a\"b\n\xC3\xB6";
		j["list"]  = KJSON::array({ 1, -2, 2.5, true, nullptr });
		j["inner"] = KJSON::object({ { "key", "value" } });

		CHECK ( j.dump()         == R"({"inner":{"key":"value"},"list":[1,-2,2.5,true,null],"text":"a\"b\n)" "\xC3\xB6\"}" );
		CHECK ( j.dump()         == j.ToBase().dump()         );
		CHECK ( j.dump(1, '\t')  == j.ToBase().dump(1, '\t')  );
		CHECK ( j.Serialize()    == j.ToBase().dump()         );
		CHECK ( j.Dump(true)     == j.ToBase().dump(1, '\t')  );
		CHECK ( j.Print()        == j.ToBase().dump()         );
	}
#endif
}
