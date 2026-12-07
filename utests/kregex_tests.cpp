#include "catch.hpp"

#include <dekaf2/core/strings/kregex.h>
#include <dekaf2/threading/execution/kparallel.h>
#include <dekaf2/time/duration/kduration.h>
#include <dekaf2/core/strings/kstring.h>
#include <vector>
#include <atomic>

#if DEKAF2_HAS_INCLUDE(<dekaf2/libs/re2/re2/re2.h>)
#include <dekaf2/libs/re2/re2/re2.h>
#define DEKAF2_HAVE_RE2_INTERNAL
#endif

using namespace dekaf2;

static constexpr KStringView sString { "736f6d6520626f72696e6720616e64206c656e6774687920737472696e6720776974686f757420616e79207265616c206d656137536e69679e67" };

TEST_CASE("KRegex")
{
	SECTION("Growth")
	{
		auto iOrigSize = KRegex::GetMaxCacheSize();
		KRegex::ClearCache();
		KRegex::SetMaxCacheSize(3);

		CHECK ( KRegex::GetCacheSize() == 0 );
		CHECK ( KRegex::Matches(sString, "^[0-9A-Fa-f]*$") == true  );
		CHECK ( KRegex::Matches(sString, "^[0-6A-Fa-f]*$") == false );
		CHECK ( KRegex::Matches(sString, "^[0-6A-Ca-c]*$") == false );
		CHECK ( KRegex::GetCacheSize() == 3 );
		KRegex::SetMaxCacheSize(5);
		CHECK ( KRegex::Matches(sString, "^[0-9A-Fa-f]*$") == true  );
		CHECK ( KRegex::Matches(sString, "^[0-4A-Ca-c]*$") == false );
		CHECK ( KRegex::GetCacheSize() == 4 );
		CHECK ( KRegex::Matches(sString, "^[0-9A-Fa-f]*$") == true  );

		KRegex::SetMaxCacheSize(iOrigSize);
		KRegex::ClearCache();
	}

	SECTION("Shrink")
	{
		auto iOrigSize = KRegex::GetMaxCacheSize();
		KRegex::ClearCache();
		KRegex::SetMaxCacheSize(3);

		CHECK ( KRegex::GetCacheSize() == 0 );
		CHECK ( KRegex::Matches(sString, "^[0-9A-Fa-f]*$") == true  );
		CHECK ( KRegex::Matches(sString, "^[0-6A-Fa-f]*$") == false );
		CHECK ( KRegex::Matches(sString, "^[0-6A-Ca-c]*$") == false );
		CHECK ( KRegex::GetCacheSize() == 3 );
		KRegex::SetMaxCacheSize(2);
		CHECK ( KRegex::GetCacheSize() == 2 );
		CHECK ( KRegex::Matches(sString, "^[0-4A-Ca-c]*$") == false );
		CHECK ( KRegex::Matches(sString, "^[0-9A-Fa-f]*$") == true  );
		CHECK ( KRegex::GetCacheSize() == 2 );

		KRegex::SetMaxCacheSize(iOrigSize);
		KRegex::ClearCache();
	}

	SECTION("MRU")
	{
		auto iOrigSize = KRegex::GetMaxCacheSize();
		KRegex::ClearCache();
		KRegex::SetMaxCacheSize(3);

		CHECK ( KRegex::GetCacheSize() == 0 );
		CHECK ( KRegex::Matches(sString, "^[0-9A-Fa-f]*$") == true  );
		CHECK ( KRegex::Matches(sString, "^[0-6A-Fa-f]*$") == false );
		CHECK ( KRegex::Matches(sString, "^[0-6A-Ca-c]*$") == false );
		CHECK ( KRegex::GetCacheSize() == 3 );
		CHECK ( KRegex::Matches(sString, "^[0-4A-Ca-c]*$") == false );
		CHECK ( KRegex::Matches(sString, "^[0-9A-Fa-f]*$") == true  );
		CHECK ( KRegex::GetCacheSize() == 3 );

		KRegex::SetMaxCacheSize(iOrigSize);
		KRegex::ClearCache();
	}

	SECTION("MT")
	{
		auto iOrigSize = KRegex::GetMaxCacheSize();
		KRegex::ClearCache();
		KRegex::SetMaxCacheSize(10);

		std::atomic<uint32_t> iErrors { 0 };

		if (KRegex::Matches(sString, "^[0-9A-Fa-f]*$") == false) { ++iErrors; }
		if (KRegex::Matches(sString, "^[0-6A-Fa-f]*$") == true ) { ++iErrors; }
		if (KRegex::Matches(sString, "^[0-6A-Ca-c]*$") == true ) { ++iErrors; }

		KRunThreads().Create([&iErrors]()
		{
			for (int i = 0; i < 300; ++i)
			{
				if (KRegex::Matches(sString, "^[0-9A-Fa-f]*$") == false) { ++iErrors; }
				if (KRegex::Matches(sString, "^[0-6A-Fa-f]*$") == true ) { ++iErrors; }
				if (KRegex::Matches(sString, "^[0-6A-Ca-c]*$") == true ) { ++iErrors; }
			}
		});

		CHECK ( iErrors == 0 );

		KRegex::SetMaxCacheSize(iOrigSize);
		KRegex::ClearCache();
	}

	SECTION("MT with overflow")
	{
		auto iOrigSize = KRegex::GetMaxCacheSize();
		KRegex::ClearCache();
		KRegex::SetMaxCacheSize(2);

		std::atomic<uint32_t> iErrors { 0 };

		if (KRegex::Matches(sString, "^[0-9A-Fa-f]*$") == false) { ++iErrors; }
		if (KRegex::Matches(sString, "^[0-6A-Fa-f]*$") == true ) { ++iErrors; }
		if (KRegex::Matches(sString, "^[0-6A-Ca-c]*$") == true ) { ++iErrors; }

		KRunThreads().Create([&iErrors]()
		{
			for (int i = 0; i < 300; ++i)
			{
				if (KRegex::Matches(sString, "^[0-9A-Fa-f]*$") == false) { ++iErrors; }
				if (KRegex::Matches(sString, "^[0-6A-Fa-f]*$") == true ) { ++iErrors; }
				if (KRegex::Matches(sString, "^[0-6A-Ca-c]*$") == true ) { ++iErrors; }
			}
		});

		CHECK ( iErrors == 0 );

		KRegex::SetMaxCacheSize(iOrigSize);
		KRegex::ClearCache();
	}

	SECTION("KString")
	{
		KString sTest("SomeTextHere");

		auto MatchGroup = sTest.MatchRegex("SomeText.*");

		CHECK ( MatchGroup == "SomeTextHere");
	}

	SECTION("EscapeText")
	{
		CHECK ( KRegex::EscapeText("")            == ""                );
		CHECK ( KRegex::EscapeText("0123-234")    == "0123-234"        );
		CHECK ( KRegex::EscapeText("Test. Here")  == "Test\\. Here"    );
		CHECK ( KRegex::EscapeText("Test (here)") == "Test \\(here\\)" );
	}

#ifdef DEKAF2_HAVE_RE2_INTERNAL
	SECTION("RE2")
	{
		KString sTest("Some Other Text");
		re2::RE2 Regex("SomeText.*");
		re2::StringPiece MatchGroup;

		bool bMatched = Regex.Match(re2::StringPiece(sTest.data()),
									0,
									sTest.size(),
									re2::RE2::UNANCHORED,
									&MatchGroup,
									1
								);
		CHECK ( bMatched == false );

		sTest = "SomeTextHere";

		bMatched = Regex.Match(re2::StringPiece(sTest.data()),
								0,
								sTest.size(),
								re2::RE2::UNANCHORED,
								&MatchGroup,
								1
							);

		CHECK ( bMatched == true );
		CHECK ( MatchGroup == "SomeTextHere" );

	}
#endif

#if 0
	SECTION("Performance")
	{
		KStopWatch Watch1;
		for (int i = 0; i < 1000; ++i)
		{
			re2::RE2("^[0-9A-Fa-f]*$").Match(re2::StringPiece(sString.data(), sString.size()), 0, sString.size(), re2::RE2::UNANCHORED, nullptr, 0);
		}
		Watch1.halt();

		re2::RE2 Regex2("^[0-9A-Fa-f]*$");
		KStopWatch Watch2;
		for (int i = 0; i < 1000; ++i)
		{
			Regex2.Match(re2::StringPiece(sString.data(), sString.size()), 0, sString.size(), re2::RE2::UNANCHORED, nullptr, 0);
		}
		Watch2.halt();

		KStopWatch Watch3;
		for (int i = 0; i < 1000; ++i)
		{
			KRegex("^[0-9A-Fa-f]*$").Match(sString.data());
		}
		Watch3.halt();

		KStopWatch Watch4;
		KRegex Regex4("^[0-9A-Fa-f]*$");
		for (int i = 0; i < 1000; ++i)
		{
			Regex4.Match(sString.data());
		}
		Watch4.halt();

		INFO ("check that cached KRegex is at least 5 times faster than uncached regex use");
		CHECK ( Watch1.nanoseconds() > 5 * Watch3.nanoseconds() );

		INFO ("check that KRegex is faster than cached KRegex use");
		CHECK ( Watch3.nanoseconds() > Watch4.nanoseconds() );

//		KOut.FormatLine("elapsed 1: {} ns", Watch1.nanoseconds());
//		KOut.FormatLine("elapsed 2: {} ns", Watch2.nanoseconds());
//		KOut.FormatLine("elapsed 3: {} ns", Watch3.nanoseconds());
//		KOut.FormatLine("elapsed 4: {} ns", Watch4.nanoseconds());
	}
#endif
/*
	SECTION("Performance2")
	{
		KStopWatch Watch1;
		for (int i = 0; i < 10000; ++i)
		{
			auto iPos = sString.contains("6137536e69679e67");
		}
		Watch1.halt();

		KRegex regex1("6137536e69679e67");
		KStopWatch Watch2;
		for (int i = 0; i < 10000; ++i)
		{
			regex1.Match(sString);
//			auto sMatched = sString.MatchRegex("6137536e69679e67");
		}
		Watch2.halt();

		KStopWatch Watch3;
		for (int i = 0; i < 10000; ++i)
		{
			auto result = sString.contains("6d6UU561375") | sString.contains("36e69679e67");
		}
		Watch3.halt();

		KRegex regex2("(6d6UU561375|36e69679e67)");
		KStopWatch Watch4;
		for (int i = 0; i < 10000; ++i)
		{
			regex2.Match(sString);
//			auto sMatched = sString.MatchRegex("(6d6UU561375|36e69679e67)");
		}
		Watch4.halt();

		KOut.FormatLine("string length: {}", sString.size());
		KOut.FormatLine("elapsed 1: {} ns", Watch1.nanoseconds() / 10000);
		KOut.FormatLine("elapsed 2: {} ns", Watch2.nanoseconds() / 10000);
		KOut.FormatLine("elapsed 3: {} ns", Watch3.nanoseconds() / 10000);
		KOut.FormatLine("elapsed 4: {} ns", Watch4.nanoseconds() / 10000);
	}
*/
}

TEST_CASE("KRegex cache")
{
	SECTION("a cache hit returns the cached regex")
	{
		KRegex::ClearCache();

		KRegex Regex("^[0-9]+$");
		// Pattern() returns a reference into the compiled regex object
		CHECK ( &KRegex("^[0-9]+$").Pattern() == &Regex.Pattern() );
		CHECK ( KRegex::GetCacheSize() == 1 );

		KRegex::ClearCache();
	}

	SECTION("a used regex gets a second chance")
	{
		auto iOrigSize = KRegex::GetMaxCacheSize();
		KRegex::ClearCache();
		KRegex::SetMaxCacheSize(3);

		// RegexA and RegexB keep their compiled objects alive after an eviction from
		// the cache, so a new compilation of their patterns gets a different address
		KRegex RegexA("^a+$");
		KRegex RegexB("^b+$");
		CHECK ( KRegex::Matches("ccc", "^c+$") == true );
		CHECK ( KRegex::GetCacheSize() == 3 );

		// marks "^a+$" as used
		CHECK ( KRegex::Matches("aaa", "^a+$") == true );

		// "^a+$" is the oldest element, but was used, therefore "^b+$" is removed
		CHECK ( KRegex::Matches("ddd", "^d+$") == true );
		CHECK ( KRegex::GetCacheSize() == 3 );

		CHECK ( &KRegex("^a+$").Pattern() == &RegexA.Pattern() );
		CHECK ( &KRegex("^b+$").Pattern() != &RegexB.Pattern() );

		KRegex::SetMaxCacheSize(iOrigSize);
		KRegex::ClearCache();
	}

	SECTION("move")
	{
		KRegex Regex1("^a+$");
		KRegex Regex2(std::move(Regex1));
		CHECK ( Regex2.Matches("aaa") == true   );

		KRegex Regex3("^b+$");
		CHECK ( Regex3.Matches("aaa") == false  );
		Regex3 = std::move(Regex2);
		CHECK ( Regex3.Matches("aaa") == true   );
		CHECK ( Regex3.Pattern()      == "^a+$" );

		static_assert(!std::is_copy_constructible<KRegex>::value, "KRegex should not be copy constructible");
		static_assert(std::is_nothrow_move_assignable<KRegex>::value, "KRegex should be nothrow move assignable");
	}

	SECTION("invalid pattern")
	{
		KRegex Regex("(abc");
		CHECK ( Regex.Good() == false );
		CHECK ( Regex.Error().empty() == false );
		CHECK ( Regex.Matches("abc")  == false );
		CHECK ( KRegex::Matches("abc", "(abc") == false );
	}

	SECTION("MT with eviction")
	{
		auto iOrigSize = KRegex::GetMaxCacheSize();
		KRegex::ClearCache();
		KRegex::SetMaxCacheSize(8);

		std::vector<KString> Patterns;

		for (int i = 0; i < 40; ++i)
		{
			Patterns.push_back(KString("^p") + KString::to_string(i) + "/[a-z]+$");
		}

		std::atomic<uint32_t> iErrors { 0 };

		KRunThreads(10).Create([&iErrors, &Patterns]()
		{
			for (int i = 0; i < 500; ++i)
			{
				auto iIndex = static_cast<std::size_t>(i * 7) % Patterns.size();
				KString sInput = KString("p") + KString::to_string(iIndex) + "/abc";

				if (KRegex::Matches(sInput, Patterns[iIndex]) == false) { ++iErrors; }
				if (KRegex::Matches("p999/abc", Patterns[iIndex]) == true) { ++iErrors; }
				if (KStringView(sString).MatchRegex("^[0-9a-f]+$") != sString) { ++iErrors; }
			}
		});

		CHECK ( iErrors == 0 );
		CHECK ( KRegex::GetCacheSize() <= 8 );

		KRegex::SetMaxCacheSize(iOrigSize);
		KRegex::ClearCache();
	}
}

TEST_CASE("KRegex alternation")
{
	SECTION("a literal and its case insensitive variant as alternatives")
	{
		// single character alternatives are merged into one character class
		CHECK ( KRegex::Matches("0a", "^(?:0a|0[aA])$") == true  );
		CHECK ( KRegex::Matches("0A", "^(?:0a|0[aA])$") == true  );
		CHECK ( KRegex::Matches("0a", "^(?:0A|0[aA])$") == true  );
		CHECK ( KRegex::Matches("0A", "^(?:0A|0[aA])$") == true  );
		CHECK ( KRegex::Matches("0a", "^(?:0[aA]|0A)$") == true  );
		CHECK ( KRegex::Matches("0A", "^(?:0[aA]|0a)$") == true  );
		CHECK ( KRegex::Matches("0b", "^(?:0a|0[aA])$") == false );

		CHECK ( KRegex::Matches("yes", "^(?:y|(?i:y))es$") == true  );
		CHECK ( KRegex::Matches("Yes", "^(?:y|(?i:y))es$") == true  );
		CHECK ( KRegex::Matches("nes", "^(?:y|(?i:y))es$") == false );

		CHECK ( KRegex::Matches("key=a", "key=(?:a|b|(?i:b))$") == true  );
		CHECK ( KRegex::Matches("key=b", "key=(?:a|b|(?i:b))$") == true  );
		CHECK ( KRegex::Matches("key=B", "key=(?:a|b|(?i:b))$") == true  );
		CHECK ( KRegex::Matches("key=A", "key=(?:a|b|(?i:b))$") == false );
	}
}

TEST_CASE("KRegex repetition")
{
	SECTION("a repeated empty assertion compiles like a single one")
	{
		CHECK ( KRegex("(?:\\b){1000}x").Cost()     == KRegex("\\bx").Cost()          );
		CHECK ( KRegex("(?:\\b){2,1000}x").Cost()   == KRegex("\\bx").Cost()          );
		CHECK ( KRegex("a(?:\\b|\\B){500}b").Cost() == KRegex("a(?:\\b|\\B)b").Cost() );
		CHECK ( KRegex("(?:^$){1000}").Cost()       == KRegex("^$").Cost()            );
	}

	SECTION("a repeated empty assertion matches like a single one")
	{
		CHECK ( KRegex::Matches("a x", "(?:\\b){1000}x")     == true  );
		CHECK ( KRegex::Matches("ax" , "(?:\\b){1000}x")     == false );
		CHECK ( KRegex::Matches("ab" , "a(?:\\b|\\B){500}b") == true  );
		CHECK ( KRegex::Matches(""   , "(?:^$){1000}")       == true  );
		CHECK ( KRegex::Matches("a"  , "(?:^$){1000}")       == false );
		CHECK ( KRegex::Matches("a"  , "(?:^$){0,1000}a")    == true  );
	}
}

TEST_CASE("KRegex ECMAScript")
{
	auto Compiles = [](KStringView sExpression)
	{
		return KRegex(sExpression, KRegex::Syntax::ECMAScript).Good();
	};

	auto Matches = [](KStringView sExpression, KStringView sSubject)
	{
		KRegex Regex(sExpression, KRegex::Syntax::ECMAScript);
		return Regex.Good() && Regex.Matches(sSubject);
	};

	static constexpr KStringView sNBSP           = "\xc2\xa0";     // U+00A0
	static constexpr KStringView sLineSeparator  = "\xe2\x80\xa8"; // U+2028
	static constexpr KStringView sParaSeparator  = "\xe2\x80\xa9"; // U+2029
	static constexpr KStringView sIdeographicSp  = "\xe3\x80\x80"; // U+3000
	static constexpr KStringView sBOM            = "\xef\xbb\xbf"; // U+FEFF
	static constexpr KStringView sZeroWidthSpace = "\xe2\x80\x8b"; // U+200B, not white space
	static constexpr KStringView sPrivateUse     = "\xee\x80\x80"; // U+E000
	static constexpr KStringView sArabicThree    = "\xd9\xa3";     // U+0663
	static constexpr KStringView sDragon         = "\xf0\x9f\x90\xb2"; // U+1F432

	SECTION("white space")
	{
		CHECK ( Matches(R"(^\s$)", " "             ) == true  );
		CHECK ( Matches(R"(^\s$)", "\t"            ) == true  );
		CHECK ( Matches(R"(^\s$)", "\n"            ) == true  );
		CHECK ( Matches(R"(^\s$)", "\x0b"          ) == true  );
		CHECK ( Matches(R"(^\s$)", sNBSP           ) == true  );
		CHECK ( Matches(R"(^\s$)", sLineSeparator  ) == true  );
		CHECK ( Matches(R"(^\s$)", sIdeographicSp  ) == true  );
		CHECK ( Matches(R"(^\s$)", sBOM            ) == true  );
		CHECK ( Matches(R"(^\s$)", sZeroWidthSpace ) == false );
		CHECK ( Matches(R"(^\s$)", "a"             ) == false );

		CHECK ( Matches(R"(^\S$)", "a"             ) == true  );
		CHECK ( Matches(R"(^\S$)", "é"             ) == true  );
		CHECK ( Matches(R"(^\S$)", sZeroWidthSpace ) == true  );
		CHECK ( Matches(R"(^\S$)", sPrivateUse     ) == true  );
		CHECK ( Matches(R"(^\S$)", sDragon         ) == true  );
		CHECK ( Matches(R"(^\S$)", sNBSP           ) == false );
		CHECK ( Matches(R"(^\S$)", "\x0b"          ) == false );
		CHECK ( Matches(R"(^\S$)", " "             ) == false );

		// inside of a character class
		CHECK ( Matches(R"(^[\sx]$)" , sNBSP       ) == true  );
		CHECK ( Matches(R"(^[\sx]$)" , "x"         ) == true  );
		CHECK ( Matches(R"(^[\sx]$)" , "a"         ) == false );
		CHECK ( Matches(R"(^[^\s]$)" , sNBSP       ) == false );
		CHECK ( Matches(R"(^[^\s]$)" , "a"         ) == true  );
		CHECK ( Matches(R"(^[\S ]$)" , "a"         ) == true  );
		CHECK ( Matches(R"(^[\S ]$)" , sDragon     ) == true  );
		CHECK ( Matches(R"(^[\S ]$)" , " "         ) == true  );
		CHECK ( Matches(R"(^[\S ]$)" , sNBSP       ) == false );
		CHECK ( Matches(R"(^[^\S]$)" , sNBSP       ) == true  );
		CHECK ( Matches(R"(^[^\S]$)" , "a"         ) == false );

		// the default syntax keeps the white space of RE2
		CHECK ( KRegex(R"(^\s$)").Matches(sNBSP) == false );
	}

	SECTION("dot")
	{
		CHECK ( Matches("^.$", "a"            ) == true  );
		CHECK ( Matches("^.$", "é"            ) == true  );
		CHECK ( Matches("^.$", sDragon        ) == true  );
		CHECK ( Matches("^.$", "\n"           ) == false );
		CHECK ( Matches("^.$", "\r"           ) == false );
		CHECK ( Matches("^.$", sLineSeparator ) == false );
		CHECK ( Matches("^.$", sParaSeparator ) == false );

		// an escaped dot and a dot in a class are a dot
		CHECK ( Matches(R"(^a\.b$)", "a.b" ) == true  );
		CHECK ( Matches(R"(^a\.b$)", "axb" ) == false );
		CHECK ( Matches("^[.]$"    , "."   ) == true  );
		CHECK ( Matches("^[.]$"    , "a"   ) == false );
	}

	SECTION("unicode and control escapes")
	{
		CHECK ( Matches("^\\u00e9$"            , "é"     ) == true  );
		CHECK ( Matches("^\\u00E9$"            , "é"     ) == true  );
		CHECK ( Matches("^\\u00e9$"            , "e"     ) == false );
		CHECK ( Matches("^\\ud83d\\udc32$"     , sDragon ) == true  );
		CHECK ( Matches("^\\ud83d\\udc32+$"    , "\xf0\x9f\x90\xb2\xf0\x9f\x90\xb2" ) == true );
		CHECK ( Matches("^\\u{1F432}$"         , sDragon ) == true  );
		CHECK ( Matches("^\\u{41}$"            , "A"     ) == true  );
		CHECK ( Matches("^[\\u0041-\\u005a]+$" , "ABC"   ) == true  );
		CHECK ( Matches("^[\\u0041-\\u005a]+$" , "abc"   ) == false );
		// an escaped backslash does not start an escape
		CHECK ( Matches("^\\\\u0041$"          , "A"        ) == false );
		CHECK ( Matches("^\\\\u0041$"          , "\\u0041" ) == true  );

		CHECK ( Matches(R"(^\cJ$)"  , "\n"   ) == true  );
		CHECK ( Matches(R"(^\cj$)"  , "\n"   ) == true  );
		CHECK ( Matches(R"(^[\cA]$)", "\x01" ) == true  );
		CHECK ( Matches(R"(^\cJ$)"  , "J"    ) == false );

		// the default syntax does not have these escapes
		CHECK ( KRegex("^\\u0041$").Good() == false );
	}

	SECTION("unicode properties")
	{
		CHECK ( Matches(R"(^\p{Letter}+$)"                        , "aé"         ) == true  );
		CHECK ( Matches(R"(^\p{Letter}+$)"                        , "a1"         ) == false );
		CHECK ( Matches(R"(^\p{Lowercase_Letter}$)"               , "é"          ) == true  );
		CHECK ( Matches(R"(^\p{Lowercase_Letter}$)"               , "É"          ) == false );
		CHECK ( Matches(R"(^\p{digit}+$)"                         , sArabicThree ) == true  );
		CHECK ( Matches(R"(^\p{digit}+$)"                         , "a"          ) == false );
		CHECK ( Matches(R"(^\p{gc=Lu}$)"                          , "É"          ) == true  );
		CHECK ( Matches(R"(^\p{General_Category=Decimal_Number}$)", "7"          ) == true  );
		CHECK ( Matches(R"(^\p{Script=Greek}$)"                   , "α"          ) == true  );
		CHECK ( Matches(R"(^\p{Script=Greek}$)"                   , "a"          ) == false );
		CHECK ( Matches(R"(^\p{sc=Greek}$)"                       , "α"          ) == true  );
		CHECK ( Matches(R"(^\P{Letter}$)"                         , "1"          ) == true  );
		CHECK ( Matches(R"(^\P{Letter}$)"                         , "a"          ) == false );
		CHECK ( Matches(R"(^[\p{Letter}\d]+$)"                    , "a1é"        ) == true  );
		CHECK ( Matches(R"(^[\p{Letter}\d]+$)"                    , "a-1"        ) == false );
		// the short names are those of RE2
		CHECK ( Matches(R"(^\p{L}$)"                              , "é"          ) == true  );
		CHECK ( Matches(R"(^\p{Lu}$)"                             , "é"          ) == false );
	}

	SECTION("character classes")
	{
		// the negated empty class matches any character, the empty class none
		CHECK ( Matches("^[^]$" , "a"     ) == true  );
		CHECK ( Matches("^[^]$" , "\n"    ) == true  );
		CHECK ( Matches("^[^]$" , ""      ) == false );
		CHECK ( Compiles("x[]"            ) == true  );
		CHECK ( Matches("x[]"   , "x"     ) == false );
		CHECK ( Matches("x[]|y" , "y"     ) == true  );
		// so a ] directly after the opening bracket ends the class
		CHECK ( Matches("^[^]abc]$", "xabc]" ) == true  );
		CHECK ( Matches("^[^]abc]$", "x"     ) == false );

		// a [ inside of a class is a [, there are no POSIX classes
		CHECK ( Matches("^[[]$"        , "["  ) == true  );
		CHECK ( Matches("^[[:alpha:]]$", "a]" ) == true  );
		CHECK ( Matches("^[[:alpha:]]$", "a"  ) == false );
		CHECK ( Matches("^[[:alpha:]]$", "b]" ) == false );

		CHECK ( Matches(R"(^[\b]$)"  , "\x08" ) == true  );
		CHECK ( Matches(R"(^[a\]b]$)", "]"    ) == true  );
		CHECK ( Matches(R"(^[a\]b]$)", "c"    ) == false );
	}

	SECTION("named groups")
	{
		KRegex Regex(R"((?<year>\d{4})-(?<month>\d{2}))", KRegex::Syntax::ECMAScript);
		CHECK ( Regex.Good() );
		auto Groups = Regex.MatchGroups("on 2026-12-07");
		REQUIRE ( Groups.size() == 3 );
		CHECK ( Groups[0] == "2026-12" );
		CHECK ( Groups[1] == "2026"    );
		CHECK ( Groups[2] == "12"      );
	}

	SECTION("what both syntaxes share")
	{
		CHECK ( Matches(R"(^\d$)"     , "7"          ) == true  );
		CHECK ( Matches(R"(^\d$)"     , sArabicThree ) == false );
		CHECK ( Matches(R"(^\w$)"     , "a"          ) == true  );
		CHECK ( Matches(R"(^\w$)"     , "é"          ) == false );
		CHECK ( Matches("^abc$"       , "abc"        ) == true  );
		CHECK ( Matches("^abc$"       , "abc\n"      ) == false );
		CHECK ( Matches("a+"          , "xxaayy"     ) == true  );
		CHECK ( Matches(R"(\bfoo\b)"  , "a foo b"    ) == true  );
		CHECK ( Matches(R"(\bfoo\b)"  , "afoob"      ) == false );
		CHECK ( Matches("^(?:ab|c)+?$", "abc"        ) == true  );
		CHECK ( Matches(R"(^\/\$\.$)" , "/$."        ) == true  );
		CHECK ( Matches("^é+$"        , "éé"         ) == true  );
		CHECK ( Matches(""            , "anything"   ) == true  );
	}

	SECTION("what RE2 cannot express does not compile")
	{
		CHECK ( Compiles("(?=a)b"                        ) == false );
		CHECK ( Compiles("(?!a)b"                        ) == false );
		CHECK ( Compiles("(?<=a)b"                       ) == false );
		CHECK ( Compiles("(?<!a)b"                       ) == false );
		CHECK ( Compiles(R"((a)\1)"                      ) == false );
		CHECK ( Compiles(R"((?<n>a)\k<n>)"               ) == false );
		CHECK ( Compiles(R"(\p{Alphabetic})"             ) == false );
		CHECK ( Compiles(R"(\p{Script_Extensions=Greek})") == false );
		CHECK ( Compiles(R"(\p{sc=Grek})"                ) == false );
		CHECK ( Compiles("a{1,1001}"                     ) == false );
	}

	SECTION("cache")
	{
		KRegex Regex("^\\u0041+$", KRegex::Syntax::ECMAScript);
		// a second regex with the same expression shares the compiled regex
		CHECK ( &KRegex("^\\u0041+$", KRegex::Syntax::ECMAScript).Pattern() == &Regex.Pattern() );
		// the same expression is another regex in the other syntax
		CHECK ( KRegex("^.$"                            ).Matches("\r") == true  );
		CHECK ( KRegex("^.$", KRegex::Syntax::ECMAScript).Matches("\r") == false );
		CHECK ( KRegex("^.$"                            ).Matches("\r") == true  );
	}

	SECTION("Pattern() returns the translation")
	{
		CHECK ( KRegex("^\\u0041$", KRegex::Syntax::ECMAScript).Pattern() == "^\\x{41}$" );
		CHECK ( KRegex("^\\u0041$", KRegex::Syntax::RE2       ).Pattern() == "^\\u0041$" );
	}
}
