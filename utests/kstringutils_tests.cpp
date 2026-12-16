#include "catch.hpp"

#include <dekaf2/core/strings/kstring.h>
#include <dekaf2/core/strings/kstringutils.h>
#include <dekaf2/containers/sequential/kstack.h>
#include <dekaf2/io/streams/kinstringstream.h>
#include <dekaf2/system/os/ksystem.h>
#include <dekaf2/time/duration/kduration.h>
#include <vector>
#include <set>
#include <list>
#include <array>
#include <clocale>
#include <cmath>
#include <locale>

using namespace dekaf2;

TEST_CASE("KStringUtils") {

	SECTION("Freestanding Replace on KString")
	{
		// source, search, replace, target
		std::vector<std::vector<KString>> stest
		{
			{ "", "abc", "def", "" },
			{ " ", "abc", "def", " " },
			{ "   ", "abc", "def", "   " },
			{ "    ", "abc", "def", "    " },
			{ "    ", "abc", "defgh", "    " },

			{ "0123abcdefghijklmnopqrstuvwxyz", "0123", "56", "56abcdefghijklmnopqrstuvwxyz" },
			{ "0123abcdefghijklmnopqrstuvwxyz", "0123", "5678", "5678abcdefghijklmnopqrstuvwxyz" },
			{ "0123abcdefghijklmnopqrstuvwxyz", "0123", "567890", "567890abcdefghijklmnopqrstuvwxyz" },

			{ "abcd0123efghijklmnopqrstuvwxyz", "0123", "56", "abcd56efghijklmnopqrstuvwxyz" },
			{ "abcd0123efghijklmnopqrstuvwxyz", "0123", "5678", "abcd5678efghijklmnopqrstuvwxyz" },
			{ "abcd0123efghijklmnopqrstuvwxyz", "0123", "567890", "abcd567890efghijklmnopqrstuvwxyz" },

			{ "abcdefghijklmnopqrstuvwxyz0123", "0123", "56", "abcdefghijklmnopqrstuvwxyz56" },
			{ "abcdefghijklmnopqrstuvwxyz0123", "0123", "5678", "abcdefghijklmnopqrstuvwxyz5678" },
			{ "abcdefghijklmnopqrstuvwxyz0123", "0123", "567890", "abcdefghijklmnopqrstuvwxyz567890" },

			{ "0123abcdefg0123hij01230123klmnopqrstuvwxyz0123", "0123", "56", "56abcdefg56hij5656klmnopqrstuvwxyz56" },
			{ "0123abcdefg0123hij01230123klmnopqrstuvwxyz0123", "0123", "5678", "5678abcdefg5678hij56785678klmnopqrstuvwxyz5678" },
			{ "0123abcdefg0123hij01230123klmnopqrstuvwxyz0123", "0123", "567890", "567890abcdefg567890hij567890567890klmnopqrstuvwxyz567890" },

			{ "0123", "0123", "56", "56" },
			{ "0123", "0123", "5678", "5678" },
			{ "0123", "0123", "567890", "567890" },

			{ "01230123", "0123", "56", "5656" },
			{ "01230123", "0123", "5678", "56785678" },
			{ "01230123", "0123", "567890", "567890567890" },
		};

		for (auto& it : stest)
		{
			dekaf2::kReplace(it[0], it[1], it[2], 0, true);
			CHECK( it[0] == it[3] );
		}

	}

	/*
	 * wide strings are not yet supported for Replace()
	SECTION("Freestanding Replace on std::wstring")
	{
		// source, search, replace, target
		std::vector<std::vector<std::wstring>> stest
		{
			{ L"", L"abc", L"def", L"" },
			{ L" ", L"abc", L"def", L" " },
			{ L"   ", L"abc", L"def", L"   " },
			{ L"    ", L"abc", L"def", L"    " },
			{ L"    ", L"abc", L"defgh", L"    " },

			{ L"0123abcdefghijklmnopqrstuvwxyz", L"0123", L"56", L"56abcdefghijklmnopqrstuvwxyz" },
			{ L"0123abcdefghijklmnopqrstuvwxyz", L"0123", L"5678", L"5678abcdefghijklmnopqrstuvwxyz" },
			{ L"0123abcdefghijklmnopqrstuvwxyz", L"0123", L"567890", L"567890abcdefghijklmnopqrstuvwxyz" },

			{ L"abcd0123efghijklmnopqrstuvwxyz", L"0123", L"56", L"abcd56efghijklmnopqrstuvwxyz" },
			{ L"abcd0123efghijklmnopqrstuvwxyz", L"0123", L"5678", L"abcd5678efghijklmnopqrstuvwxyz" },
			{ L"abcd0123efghijklmnopqrstuvwxyz", L"0123", L"567890", L"abcd567890efghijklmnopqrstuvwxyz" },

			{ L"abcdefghijklmnopqrstuvwxyz0123", L"0123", L"56", L"abcdefghijklmnopqrstuvwxyz56" },
			{ L"abcdefghijklmnopqrstuvwxyz0123", L"0123", L"5678", L"abcdefghijklmnopqrstuvwxyz5678" },
			{ L"abcdefghijklmnopqrstuvwxyz0123", L"0123", L"567890", L"abcdefghijklmnopqrstuvwxyz567890" },

			{ L"0123abcdefg0123hij01230123klmnopqrstuvwxyz0123", L"0123", L"56", L"56abcdefg56hij5656klmnopqrstuvwxyz56" },
			{ L"0123abcdefg0123hij01230123klmnopqrstuvwxyz0123", L"0123", L"5678", L"5678abcdefg5678hij56785678klmnopqrstuvwxyz5678" },
			{ L"0123abcdefg0123hij01230123klmnopqrstuvwxyz0123", L"0123", L"567890", L"567890abcdefg567890hij567890567890klmnopqrstuvwxyz567890" },

			{ L"0123", L"0123", L"56", L"56" },
			{ L"0123", L"0123", L"5678", L"5678" },
			{ L"0123", L"0123", L"567890", L"567890" },

			{ L"01230123", L"0123", L"56", L"5656" },
			{ L"01230123", L"0123", L"5678", L"56785678" },
			{ L"01230123", L"0123", L"567890", L"567890567890" },
		};

		for (auto& it : stest)
		{
			dekaf2::Replace(it[0], it[1].data(), it[1].length(), it[2].data(), it[2].length(), 0, true);
			CHECK( it[0] == it[3] );
		}

	}
	*/

#ifdef DEKAF2_HAS_FULL_CPP_17
	SECTION("Freestanding Trimming on std::string")
	{
		std::vector<std::string> stest
		{
			"",
			" ",
			"\t \r\n",
			"abcde",
			" abcde",
			"  abcde",
			"\t abcde",
			"\n\r\t abcde",
			"a abcde",
			" a abcde",
			"a\t abcde",
			"\na\r\t abcde",
			" abcde ",
			"  abcde  ",
			"\t abcde \t",
			"\n\r\t abcde \t\r\n",
			"a abcde a",
			" a abcde a ",
			"a\t abcde \t a",
			"\na\r\t abcde \t\ra\n",
		};

		SECTION("Left")
		{
			std::vector<std::string> sexpect
			{
				"",
				"",
				"",
				"abcde",
				"abcde",
				"abcde",
				"abcde",
				"abcde",
				"a abcde",
				"a abcde",
				"a\t abcde",
				"a\r\t abcde",
				"abcde ",
				"abcde  ",
				"abcde \t",
				"abcde \t\r\n",
				"a abcde a",
				"a abcde a ",
				"a\t abcde \t a",
				"a\r\t abcde \t\ra\n",
			};

			SECTION("isspace()") {

				CHECK( sexpect.size() == stest.size() );
				for (size_t iCount = 0; iCount < stest.size(); ++iCount)
				{
					dekaf2::kTrimLeft(stest[iCount]);
					CHECK( stest[iCount] == sexpect[iCount] );
				}

			}

		}

		SECTION("Right")
		{
			std::vector<std::string> sexpect
			{
				"",
				"",
				"",
				"abcde",
				" abcde",
				"  abcde",
				"\t abcde",
				"\n\r\t abcde",
				"a abcde",
				" a abcde",
				"a\t abcde",
				"\na\r\t abcde",
				" abcde",
				"  abcde",
				"\t abcde",
				"\n\r\t abcde",
				"a abcde a",
				" a abcde a",
				"a\t abcde \t a",
				"\na\r\t abcde \t\ra",
			};

			SECTION("isspace()") {

				CHECK( sexpect.size() == stest.size() );
				for (size_t iCount = 0; iCount < stest.size(); ++iCount)
				{
					dekaf2::kTrimRight(stest[iCount]);
					CHECK( stest[iCount] == sexpect[iCount] );
				}

			}

		}

		SECTION("Left and Right")
		{
			std::vector<std::string> sexpect
			{
				"",
				"",
				"",
				"abcde",
				"abcde",
				"abcde",
				"abcde",
				"abcde",
				"a abcde",
				"a abcde",
				"a\t abcde",
				"a\r\t abcde",
				"abcde",
				"abcde",
				"abcde",
				"abcde",
				"a abcde a",
				"a abcde a",
				"a\t abcde \t a",
				"a\r\t abcde \t\ra",
			};

			SECTION("isspace()") {

				CHECK( sexpect.size() == stest.size() );
				for (size_t iCount = 0; iCount < stest.size(); ++iCount)
				{
					dekaf2::kTrim(stest[iCount]);
					CHECK( stest[iCount] == sexpect[iCount] );
				}

			}

		}
	}
#endif

	SECTION("Freestanding Trimming on std::wstring")
	{
		std::vector<std::wstring> stest
		{
			L"",
			L" ",
			L"\t \r\n",
			L"abcde",
			L" abcde",
			L"  abcde",
			L"\t abcde",
			L"\n\r\t abcde",
			L"a abcde",
			L" a abcde",
			L"a\t abcde",
			L"\na\r\t abcde",
			L" abcde ",
			L"  abcde  ",
			L"\t abcde \t",
			L"\n\r\t abcde \t\r\n",
			L"a abcde a",
			L" a abcde a ",
			L"a\t abcde \t a",
			L"\na\r\t abcde \t\ra\n",
		};

		SECTION("Left")
		{
			std::vector<std::wstring> sexpect
			{
				L"",
				L"",
				L"",
				L"abcde",
				L"abcde",
				L"abcde",
				L"abcde",
				L"abcde",
				L"a abcde",
				L"a abcde",
				L"a\t abcde",
				L"a\r\t abcde",
				L"abcde ",
				L"abcde  ",
				L"abcde \t",
				L"abcde \t\r\n",
				L"a abcde a",
				L"a abcde a ",
				L"a\t abcde \t a",
				L"a\r\t abcde \t\ra\n",
			};

			SECTION("isspace()") {

				CHECK( sexpect.size() == stest.size() );
				for (size_t iCount = 0; iCount < stest.size(); ++iCount)
				{
					dekaf2::kTrimLeft(stest[iCount]);
					CHECK( stest[iCount] == sexpect[iCount] );
				}

			}

		}

		SECTION("Right")
		{
			std::vector<std::wstring> sexpect
			{
				L"",
				L"",
				L"",
				L"abcde",
				L" abcde",
				L"  abcde",
				L"\t abcde",
				L"\n\r\t abcde",
				L"a abcde",
				L" a abcde",
				L"a\t abcde",
				L"\na\r\t abcde",
				L" abcde",
				L"  abcde",
				L"\t abcde",
				L"\n\r\t abcde",
				L"a abcde a",
				L" a abcde a",
				L"a\t abcde \t a",
				L"\na\r\t abcde \t\ra",
			};

			SECTION("isspace()") {

				CHECK( sexpect.size() == stest.size() );
				for (size_t iCount = 0; iCount < stest.size(); ++iCount)
				{
					dekaf2::kTrimRight(stest[iCount]);
					CHECK( stest[iCount] == sexpect[iCount] );
				}

			}

		}

		SECTION("Left and Right")
		{
			std::vector<std::wstring> sexpect
			{
				L"",
				L"",
				L"",
				L"abcde",
				L"abcde",
				L"abcde",
				L"abcde",
				L"abcde",
				L"a abcde",
				L"a abcde",
				L"a\t abcde",
				L"a\r\t abcde",
				L"abcde",
				L"abcde",
				L"abcde",
				L"abcde",
				L"a abcde a",
				L"a abcde a",
				L"a\t abcde \t a",
				L"a\r\t abcde \t\ra",
			};

			SECTION("isspace()") {

				CHECK( sexpect.size() == stest.size() );
				for (size_t iCount = 0; iCount < stest.size(); ++iCount)
				{
					dekaf2::kTrim(stest[iCount]);
					CHECK( stest[iCount] == sexpect[iCount] );
				}
			}
		}
	}

	SECTION("Freestanding Collapse on std::string")
	{
		std::vector<std::vector<std::string>> stest
		{
			{ "", " \f\n\r\t\v\b", " ", "" },
			{ " ", " \f\n\r\t\v\b", " ", " " },
			{ " ", " \f\n\r\t\v\b", "-", "-" },
			{ "\t \r\n", " \f\n\r\t\v\b", " ", " " },
			{ "abcde", " \f\n\r\t\v\b", " ", "abcde" },
			{ " abcde", " \f\n\r\t\v\b", " ", " abcde" },
			{ "  abcde", " \f\n\r\t\v\b", " ", " abcde" },
			{ "\t abcde", " \f\n\r\t\v\b", " ", " abcde" },
			{ "\n\r\t abcde", " \f\n\r\t\v\b", " ", " abcde" },
			{ "a abcde", " \f\n\r\t\v\b", " ", "a abcde" },
			{ "a  abcde", " \f\n\r\t\v\b", " ", "a abcde" },
			{ " a  abcde", " \f\n\r\t\v\b", " ", " a abcde" },
			{ "  a  abcde", " \f\n\r\t\v\b", " ", " a abcde" },
			{ "a\t abcde", " \f\n\r\t\v\b", " ", "a abcde" },
			{ "\na\r\t abcde", " \f\n\r\t\v\b", " ", " a abcde" },
			{ " abcde ", " \f\n\r\t\v\b", " ", " abcde " },
			{ "  abcde  ", " \f\n\r\t\v\b", " ", " abcde " },
			{ "\t abcde \t", " \f\n\r\t\v\b", " ", " abcde " },
			{ "\n\r\t abcde \t\r\n", " \f\n\r\t\v\b", " ", " abcde " },
			{ "a abcde a", " \f\n\r\t\v\b", " ", "a abcde a" },
			{ "a  abcde  a", " \f\n\r\t\v\b", " ", "a abcde a" },
			{ " a abcde a ", " \f\n\r\t\v\b", " ", " a abcde a " },
			{ "  a  abcde  a  ", " \f\n\r\t\v\b", " ", " a abcde a " },
			{ "  a  abcde  a  ", " \f\n\r\t\v\b", "-", "-a-abcde-a-" },
			{ "a\t abcde \t a", " \f\n\r\t\v\b", " ", "a abcde a" },
			{ "\na\r\t abcde \t\ra\n", " \f\n\r\t\v\b", " ", " a abcde a " }
		};

		for (size_t iCount = 0; iCount < stest.size(); ++iCount)
		{
			std::string sCollapse{ stest[iCount][0] };
			dekaf2::kCollapse(sCollapse, stest[iCount][1], stest[iCount][2][0]);
			INFO ( std::to_string(iCount) );
			CHECK( stest[iCount][3] == sCollapse );
		}
	}

	SECTION("Freestanding Collapse with whitespace on std::string")
	{
		std::vector<std::vector<std::string>> stest
		{
			{ "", " \f\n\r\t\v\b", " ", "" },
			{ " ", " \f\n\r\t\v\b", " ", " " },
			{ "\t \r\n", " \f\n\r\t\v\b", " ", " " },
			{ "abcde", " \f\n\r\t\v\b", " ", "abcde" },
			{ " abcde", " \f\n\r\t\v\b", " ", " abcde" },
			{ "  abcde", " \f\n\r\t\v\b", " ", " abcde" },
			{ "\t abcde", " \f\n\r\t\v\b", " ", " abcde" },
			{ "\n\r\t abcde", " \f\n\r\t\v\b", " ", " abcde" },
			{ "a abcde", " \f\n\r\t\v\b", " ", "a abcde" },
			{ "a  abcde", " \f\n\r\t\v\b", " ", "a abcde" },
			{ " a  abcde", " \f\n\r\t\v\b", " ", " a abcde" },
			{ "  a  abcde", " \f\n\r\t\v\b", " ", " a abcde" },
			{ "a\t abcde", " \f\n\r\t\v\b", " ", "a abcde" },
			{ "\na\r\t abcde", " \f\n\r\t\v\b", " ", " a abcde" },
			{ " abcde ", " \f\n\r\t\v\b", " ", " abcde " },
			{ "  abcde  ", " \f\n\r\t\v\b", " ", " abcde " },
			{ "\t abcde \t", " \f\n\r\t\v\b", " ", " abcde " },
			{ "\n\r\t abcde \t\r\n", " \f\n\r\t\v\b", " ", " abcde " },
			{ "a abcde a", " \f\n\r\t\v\b", " ", "a abcde a" },
			{ "a  abcde  a", " \f\n\r\t\v\b", " ", "a abcde a" },
			{ " a abcde a ", " \f\n\r\t\v\b", " ", " a abcde a " },
			{ "  a  abcde  a  ", " \f\n\r\t\v\b", " ", " a abcde a " },
			{ "a\t abcde \t a", " \f\n\r\t\v\b", " ", "a abcde a" },
			{ "\na\r\t abcde \t\ra\n", " \f\n\r\t\v\b", " ", " a abcde a " }
		};

		for (size_t iCount = 0; iCount < stest.size(); ++iCount)
		{
			std::string sCollapse{ stest[iCount][0] };
			dekaf2::kCollapse(sCollapse);
			INFO ( std::to_string(iCount) );
			CHECK( stest[iCount][3] == sCollapse );
		}
	}

	SECTION("Freestanding CollapseAndTrim on std::string")
	{
		std::vector<std::vector<std::string>> stest
		{
			{ "", " \f\n\r\t\v\b", " ", "" },
			{ " ", " \f\n\r\t\v\b", " ", "" },
			{ " ", " \f\n\r\t\v\b", "-", "" },
			{ "\t \r\n", " \f\n\r\t\v\b", " ", "" },
			{ "abcde", " \f\n\r\t\v\b", " ", "abcde" },
			{ " abcde", " \f\n\r\t\v\b", " ", "abcde" },
			{ "  abcde", " \f\n\r\t\v\b", " ", "abcde" },
			{ "\t abcde", " \f\n\r\t\v\b", " ", "abcde" },
			{ "\n\r\t abcde", " \f\n\r\t\v\b", " ", "abcde" },
			{ "a abcde", " \f\n\r\t\v\b", " ", "a abcde" },
			{ "a  abcde", " \f\n\r\t\v\b", " ", "a abcde" },
			{ " a  abcde", " \f\n\r\t\v\b", " ", "a abcde" },
			{ "  a  abcde", " \f\n\r\t\v\b", " ", "a abcde" },
			{ "a\t abcde", " \f\n\r\t\v\b", " ", "a abcde" },
			{ "\na\r\t abcde", " \f\n\r\t\v\b", " ", "a abcde" },
			{ " abcde ", " \f\n\r\t\v\b", " ", "abcde" },
			{ "  abcde  ", " \f\n\r\t\v\b", " ", "abcde" },
			{ "\t abcde \t", " \f\n\r\t\v\b", " ", "abcde" },
			{ "\n\r\t abcde \t\r\n", " \f\n\r\t\v\b", " ", "abcde" },
			{ "a abcde a", " \f\n\r\t\v\b", " ", "a abcde a" },
			{ "a  abcde  a", " \f\n\r\t\v\b", " ", "a abcde a" },
			{ " a abcde a ", " \f\n\r\t\v\b", " ", "a abcde a" },
			{ "  a  abcde  a  ", " \f\n\r\t\v\b", " ", "a abcde a" },
			{ "  a  abcde  a  ", " \f\n\r\t\v\b", "-", "a-abcde-a" },
			{ "a\t abcde \t a", " \f\n\r\t\v\b", " ", "a abcde a" },
			{ "\na\r\t abcde \t\ra\n", " \f\n\r\t\v\b", " ", "a abcde a" }
		};

		for (size_t iCount = 0; iCount < stest.size(); ++iCount)
		{
			std::string sCollapse{ stest[iCount][0] };
			dekaf2::kCollapseAndTrim(sCollapse, stest[iCount][1], stest[iCount][2][0]);
			INFO ( std::to_string(iCount) );
			CHECK( stest[iCount][3] == sCollapse );
		}
	}

	SECTION("Freestanding CollapseAndTrim with whitespace on std::string")
	{
		std::vector<std::vector<std::string>> stest
		{
			{ "", " \f\n\r\t\v\b", " ", "" },
			{ " ", " \f\n\r\t\v\b", " ", "" },
			{ "\t \r\n", " \f\n\r\t\v\b", " ", "" },
			{ "abcde", " \f\n\r\t\v\b", " ", "abcde" },
			{ " abcde", " \f\n\r\t\v\b", " ", "abcde" },
			{ "  abcde", " \f\n\r\t\v\b", " ", "abcde" },
			{ "\t abcde", " \f\n\r\t\v\b", " ", "abcde" },
			{ "\n\r\t abcde", " \f\n\r\t\v\b", " ", "abcde" },
			{ "a abcde", " \f\n\r\t\v\b", " ", "a abcde" },
			{ "a  abcde", " \f\n\r\t\v\b", " ", "a abcde" },
			{ " a  abcde", " \f\n\r\t\v\b", " ", "a abcde" },
			{ "  a  abcde", " \f\n\r\t\v\b", " ", "a abcde" },
			{ "a\t abcde", " \f\n\r\t\v\b", " ", "a abcde" },
			{ "\na\r\t abcde", " \f\n\r\t\v\b", " ", "a abcde" },
			{ " abcde ", " \f\n\r\t\v\b", " ", "abcde" },
			{ "  abcde  ", " \f\n\r\t\v\b", " ", "abcde" },
			{ "\t abcde \t", " \f\n\r\t\v\b", " ", "abcde" },
			{ "\n\r\t abcde \t\r\n", " \f\n\r\t\v\b", " ", "abcde" },
			{ "a abcde a", " \f\n\r\t\v\b", " ", "a abcde a" },
			{ "a  abcde  a", " \f\n\r\t\v\b", " ", "a abcde a" },
			{ " a abcde a ", " \f\n\r\t\v\b", " ", "a abcde a" },
			{ "  a  abcde  a  ", " \f\n\r\t\v\b", " ", "a abcde a" },
			{ "a\t abcde \t a", " \f\n\r\t\v\b", " ", "a abcde a" },
			{ "\na\r\t abcde \t\ra\n", " \f\n\r\t\v\b", " ", "a abcde a" }
		};

		for (size_t iCount = 0; iCount < stest.size(); ++iCount)
		{
			std::string sCollapse{ stest[iCount][0] };
			dekaf2::kCollapseAndTrim(sCollapse);
			INFO ( std::to_string(iCount) );
			CHECK( stest[iCount][3] == sCollapse );
		}
	}

	SECTION("kIsInteger on strings")
	{
		KString s;
		s = "0";
		CHECK( kIsInteger(s) );
		s = "1";
		CHECK( kIsInteger(s) );
		s = "-1";
		CHECK( kIsInteger(s) );
		s = "123456";
		CHECK( kIsInteger(s) );
		s = "-123456";
		CHECK( kIsInteger(s) );
		s = "+123456";
		CHECK( kIsInteger(s) );
		s = "123a456";
		CHECK( !kIsInteger(s) );
		s = "aa";
		CHECK( !kIsInteger(s) );
		s = "";
		CHECK( !kIsInteger(s) );
		s = "+";
		CHECK( !kIsInteger(s) );
		s = "-";
		CHECK( !kIsInteger(s) );
	}

	SECTION("kIsInteger on char*")
	{
		const char* s;
		s = "0";
		CHECK( kIsInteger(s) );
		s = "1";
		CHECK( kIsInteger(s) );
		s = "-1";
		CHECK( kIsInteger(s) );
		s = "123456";
		CHECK( kIsInteger(s) );
		s = "-123456";
		CHECK( kIsInteger(s) );
		s = "+123456";
		CHECK( kIsInteger(s) );
		s = "123a456";
		CHECK( !kIsInteger(s) );
		s = "aa";
		CHECK( !kIsInteger(s) );
		s = "";
		CHECK( !kIsInteger(s) );
		s = "+";
		CHECK( !kIsInteger(s) );
		s = "-";
		CHECK( !kIsInteger(s) );
	}

	SECTION("kIsInteger and the place of the sign")
	{
		// a sign counts at the start only, and only once
		CHECK_FALSE ( kIsInteger("5+")   );
		CHECK_FALSE ( kIsInteger("5-")   );
		CHECK_FALSE ( kIsInteger("1+2")  );
		CHECK_FALSE ( kIsInteger("+-5")  );
		CHECK_FALSE ( kIsInteger("--5")  );
		CHECK_FALSE ( kIsInteger("++5")  );
		CHECK_FALSE ( kIsInteger(" 5")   );
		CHECK_FALSE ( kIsInteger("5 ")   );

		// an unsigned integer may have a plus, but no minus
		CHECK       ( kIsUnsigned("+5")  );
		CHECK_FALSE ( kIsUnsigned("-5")  );
		CHECK_FALSE ( kIsUnsigned("+")   );
		CHECK_FALSE ( kIsUnsigned("")    );
	}

	SECTION("kIsDigits")
	{
		CHECK       ( kIsDigits("0")          );
		CHECK       ( kIsDigits("007")        );
		CHECK       ( kIsDigits("1234567890") );
		// more digits than any integer type holds
		CHECK       ( kIsDigits(KString(100, '9')) );

		CHECK_FALSE ( kIsDigits("")           );
		CHECK_FALSE ( kIsDigits("+5")         );
		CHECK_FALSE ( kIsDigits("-5")         );
		CHECK_FALSE ( kIsDigits(" 5")         );
		CHECK_FALSE ( kIsDigits("5 ")         );
		CHECK_FALSE ( kIsDigits("1.5")        );
		CHECK_FALSE ( kIsDigits("12a")        );
		CHECK_FALSE ( kIsDigits("a12")        );
		CHECK_FALSE ( kIsDigits(KStringView("1\0002", 3)) );
		// digits of other scripts are no ASCII digits: fullwidth and Arabic-Indic
		CHECK_FALSE ( kIsDigits("\xef\xbc\x91") );
		CHECK_FALSE ( kIsDigits("\xd9\xa1")     );
	}

	SECTION("kFromDigits")
	{
		uint64_t iValue { 42 };

		CHECK ( kFromDigits(iValue, "0")    );
		CHECK ( iValue == 0 );
		CHECK ( kFromDigits(iValue, "007")  );
		CHECK ( iValue == 7 );
		CHECK ( kFromDigits(iValue, "1234567890") );
		CHECK ( iValue == 1234567890 );
		// leading zeros do not count for the range
		CHECK ( kFromDigits(iValue, KString(100, '0') + "5") );
		CHECK ( iValue == 5 );

		// the value remains unchanged if the conversion fails
		iValue = 42;

		for (KStringView sInput : { "", "+5", "-5", " 5", "5 ", "1.5", "12a", "a12", "0x10", "\xef\xbc\x91", "\xd9\xa1" })
		{
			INFO ( sInput );
			CHECK_FALSE ( kFromDigits(iValue, sInput) );
			CHECK ( iValue == 42 );
		}

		CHECK_FALSE ( kFromDigits(iValue, KStringView("1\0002", 3)) );
		CHECK ( iValue == 42 );
	}

	SECTION("kFromDigits at the limits of the integer types")
	{
		// the largest value of each type converts, the next one fails
		{
			uint8_t iValue { 1 };
			CHECK ( kFromDigits(iValue, KString::to_string(std::numeric_limits<uint8_t>::max())) );
			CHECK ( iValue == std::numeric_limits<uint8_t>::max() );
			iValue = 1;
			CHECK_FALSE ( kFromDigits(iValue, KString::to_string(static_cast<unsigned>(std::numeric_limits<uint8_t>::max()) + 1)) );
			CHECK_FALSE ( kFromDigits(iValue, "1000") );
			CHECK ( iValue == 1 );
		}
		{
			int8_t iValue { 1 };
			CHECK ( kFromDigits(iValue, KString::to_string(std::numeric_limits<int8_t>::max())) );
			CHECK ( iValue == std::numeric_limits<int8_t>::max() );
			iValue = 1;
			CHECK_FALSE ( kFromDigits(iValue, KString::to_string(static_cast<int>(std::numeric_limits<int8_t>::max()) + 1)) );
			CHECK ( iValue == 1 );
		}
		{
			uint16_t iValue { 1 };
			CHECK ( kFromDigits(iValue, KString::to_string(std::numeric_limits<uint16_t>::max())) );
			CHECK ( iValue == std::numeric_limits<uint16_t>::max() );
			iValue = 1;
			CHECK_FALSE ( kFromDigits(iValue, KString::to_string(static_cast<unsigned>(std::numeric_limits<uint16_t>::max()) + 1)) );
			CHECK ( iValue == 1 );
		}
		{
			int32_t iValue { 1 };
			CHECK ( kFromDigits(iValue, KString::to_string(std::numeric_limits<int32_t>::max())) );
			CHECK ( iValue == std::numeric_limits<int32_t>::max() );
			iValue = 1;
			CHECK_FALSE ( kFromDigits(iValue, KString::to_string(static_cast<int64_t>(std::numeric_limits<int32_t>::max()) + 1)) );
			CHECK ( iValue == 1 );
		}
		{
			uint32_t iValue { 1 };
			CHECK ( kFromDigits(iValue, KString::to_string(std::numeric_limits<uint32_t>::max())) );
			CHECK ( iValue == std::numeric_limits<uint32_t>::max() );
			iValue = 1;
			CHECK_FALSE ( kFromDigits(iValue, KString::to_string(static_cast<uint64_t>(std::numeric_limits<uint32_t>::max()) + 1)) );
			CHECK ( iValue == 1 );
		}
		{
			int64_t iValue { 1 };
			auto sMax = KString::to_string(std::numeric_limits<int64_t>::max());
			CHECK ( kFromDigits(iValue, sMax) );
			CHECK ( iValue == std::numeric_limits<int64_t>::max() );
			iValue = 1;
			CHECK_FALSE ( kFromDigits(iValue, KString::to_string(static_cast<uint64_t>(std::numeric_limits<int64_t>::max()) + 1)) );
			// one digit more
			CHECK_FALSE ( kFromDigits(iValue, sMax + "0") );
			CHECK ( iValue == 1 );
		}
		{
			uint64_t iValue { 1 };
			auto sMax = KString::to_string(std::numeric_limits<uint64_t>::max());
			CHECK ( kFromDigits(iValue, sMax) );
			CHECK ( iValue == std::numeric_limits<uint64_t>::max() );
			iValue = 1;
			// the last digit one higher, and one digit more
			auto sNext = sMax;
			++sNext.back();
			CHECK_FALSE ( kFromDigits(iValue, sNext) );
			CHECK_FALSE ( kFromDigits(iValue, sMax + "0") );
			CHECK_FALSE ( kFromDigits(iValue, KString(100, '9')) );
			CHECK ( iValue == 1 );
		}
		{
			std::size_t iValue { 1 };
			CHECK ( kFromDigits(iValue, KString::to_string(std::numeric_limits<std::size_t>::max())) );
			CHECK ( iValue == std::numeric_limits<std::size_t>::max() );
		}
	}

	SECTION("kIsUnsigned on strings")
	{
		KString s;
		s = "0";
		CHECK( kIsUnsigned(s) );
		s = "1";
		CHECK( kIsUnsigned(s) );
		s = "-1";
		CHECK( !kIsUnsigned(s) );
		s = "123456";
		CHECK( kIsUnsigned(s) );
		s = "-123456";
		CHECK( !kIsUnsigned(s) );
		s = "+123456";
		CHECK( kIsUnsigned(s) );
		s = "123a456";
		CHECK( !kIsUnsigned(s) );
		s = "aa";
		CHECK( !kIsUnsigned(s) );
		s = "";
		CHECK( !kIsUnsigned(s) );
		s = "+";
		CHECK( !kIsUnsigned(s) );
		s = "-";
		CHECK( !kIsUnsigned(s) );
	}

	SECTION("kIsUnsigned on char*")
	{
		const char* s;
		s = "0";
		CHECK( kIsUnsigned(s) );
		s = "1";
		CHECK( kIsUnsigned(s) );
		s = "-1";
		CHECK( !kIsUnsigned(s) );
		s = "123456";
		CHECK( kIsUnsigned(s) );
		s = "-123456";
		CHECK( !kIsUnsigned(s) );
		s = "+123456";
		CHECK( kIsUnsigned(s) );
		s = "123a456";
		CHECK( !kIsUnsigned(s) );
		s = "aa";
		CHECK( !kIsUnsigned(s) );
		s = "";
		CHECK( !kIsUnsigned(s) );
		s = "+";
		CHECK( !kIsUnsigned(s) );
		s = "-";
		CHECK( !kIsUnsigned(s) );
	}

	SECTION("kIsFloat on strings")
	{
		KString s;
		s = "1";
		CHECK( !kIsFloat(s) );
		s = "123456";
		CHECK( !kIsFloat(s) );
		s = "-123456";
		CHECK( !kIsFloat(s) );
		s = "+123456";
		CHECK( !kIsFloat(s) );
		s = "123a456";
		CHECK( !kIsFloat(s) );
		s = "aa";
		CHECK( !kIsFloat(s) );
		s = "";
		CHECK( !kIsFloat(s) );
		s = "+";
		CHECK( !kIsFloat(s) );
		s = "-";
		CHECK( !kIsFloat(s) );
		s = "+.";
		CHECK( !kIsFloat(s) );
		s = "-.";
		CHECK( !kIsFloat(s) );
		s = "1.1";
		CHECK( kIsFloat(s) );
		s = "123.456";
		CHECK( kIsFloat(s) );
		s = "-123.456";
		CHECK( kIsFloat(s) );
		s = "+123.456";
		CHECK( kIsFloat(s) );
		s = "12.3a456";
		CHECK( !kIsFloat(s) );
	}

	SECTION("kCountChar on strings")
	{
		KString s;
		s = "abcdeahgzaldkaakf";
		CHECK( kCountChar(s, 'a') == 5 );
		CHECK( kCountChar(s, 'x') == 0 );
		s = "a";
		CHECK( kCountChar(s, 'a') == 1 );
		s = "aaaaa";
		CHECK( kCountChar(s, 'a') == 5 );
		s = "";
		CHECK( kCountChar(s, 'a') == 0 );
	}

	SECTION("kCountChar on char*")
	{
		const char* s;
		s = "abcdeahgzaldkaakf";
		CHECK( kCountChar(s, 'a') == 5 );
		CHECK( kCountChar(s, 'x') == 0 );
		s = "a";
		CHECK( kCountChar(s, 'a') == 1 );
		s = "aaaaa";
		CHECK( kCountChar(s, 'a') == 5 );
		s = "";
		CHECK( kCountChar(s, 'a') == 0 );
		CHECK( kCountChar(s,  0 ) == 0 );
	}

	SECTION("kFormNumber")
	{
		KString s;
		s = kFormNumber(1);
		CHECK( s == "1");
		s = kFormNumber(12);
		CHECK( s == "12");
		s = kFormNumber(123);
		CHECK( s == "123");
		s = kFormNumber(1234);
		CHECK( s == "1,234");
		s = kFormNumber(123456789);
		CHECK( s == "123,456,789");
		s = kFormNumber(123456789, '.');
		CHECK( s == "123.456.789");
		s = kFormNumber(123456789, '-', 1);
		CHECK( s == "1-2-3-4-5-6-7-8-9");
		s = kFormNumber(123456789, '-', 3);
		CHECK( s == "123-456-789");
		s = kFormNumber(123456789, '-', 76);
		CHECK( s == "123456789");
		s = kFormNumber(123456789, '-', 0, 2);
		CHECK( s == "123456789.00");
		s = kFormNumber(0, '-', 0);
		CHECK( s == "0");

		s = kFormNumber(-1234, ',', 3);
		CHECK( s == "-1,234");
		s = kFormNumber(-123, ',', 3);
		CHECK( s == "-123");
		s = kFormNumber(-12, ',', 3);
		CHECK( s == "-12");
		s = kFormNumber(-1, ',', 3);
		CHECK( s == "-1");

		s = kFormNumber(12345.3456, ',', 3, 2, false);
		CHECK( s == "12,345.34");
		s = kFormNumber(12345.3456, ',', 3, 2, true);
		CHECK( s == "12,345.35");
		s = kFormNumber(-12345.3456, ',', 3, 2, false);
		CHECK( s == "-12,345.34");
		s = kFormNumber(-12345.3456, ',', 3, 2, true);
		CHECK( s == "-12,345.35");
		s = kFormNumber(12345.3456, '.', 3, 2, false);
		CHECK( s == "12.345,34");
		s = kFormNumber(12345.3456, '.', 3, 2, true);
		CHECK( s == "12.345,35");
		s = kFormNumber(12345.3456, ',', 3, 0);
		CHECK( s == "12,345");
		s = kFormNumber(12345.3456, '.', 3, 0);
		CHECK( s == "12.345");
		s = kFormNumber(12345.3456, ',', 3, 6);
		CHECK( s == "12,345.345,600");
		s = kFormNumber(12345.3456, '.', 3, 6);
		CHECK( s == "12.345,345.600");
		s = kFormNumber(12345.3456, '.', 3, 2, false);
		CHECK( s == "12.345,34" );
		s = kFormNumber(12345.3456, '.', 3, 2, true);
		CHECK( s == "12.345,35" );
		s = kFormNumber(123456789, ',', 3, 2);
		CHECK( s == "123,456,789.00");
		s = kFormNumber(123456789, '.', 3, 2);
		CHECK( s == "123.456.789,00");

		s = kFormNumber(0.60, ',', 3, 0, false);
		CHECK( s == "0");
		s = kFormNumber(0.60, ',', 3, 0, true);
		CHECK( s == "1");
		s = kFormNumber(0.60, ',', 3, 1);
		CHECK( s == "0.6");
		s = kFormNumber(0.60, ',', 3, 2);
		CHECK( s == "0.60");
		s = kFormNumber(0.60, ',', 3, 3);
		CHECK( s == "0.600");
		s = kFormNumber(0.60, ',', 3, 4);
		CHECK( s == "0.600,0");
		s = kFormNumber(0.60, ',', 3, 5);
		CHECK( s == "0.600,00");
		s = kFormNumber(0.60, ',', 3, 6);
		CHECK( s == "0.600,000");
		s = kFormNumber(0.60, ',', 3, 7);
		CHECK( s == "0.600,000,0");
		s = kFormNumber(0.60, ',', 3, 8);
		CHECK( s == "0.600,000,00");
		s = kFormNumber(0.60, ',', 3, 9);
		CHECK( s == "0.600,000,000");
		s = kFormNumber(0.60, ',', 3, 10);
		CHECK( s == "0.600,000,000,0");

		s = kFormNumber(-0.60, ',', 3, 0, false);
		CHECK( s == "-0");
		s = kFormNumber(-0.60, ',', 3, 0, true);
		CHECK( s == "-1");
		s = kFormNumber(-0.60, ',', 3, 1);
		CHECK( s == "-0.6");
		s = kFormNumber(-0.60, ',', 3, 2);
		CHECK( s == "-0.60");
		s = kFormNumber(-0.60, ',', 3, 3);
		CHECK( s == "-0.600");
		s = kFormNumber(-0.60, ',', 3, 4);
		CHECK( s == "-0.600,0");
		s = kFormNumber(-0.60, ',', 3, 5);
		CHECK( s == "-0.600,00");
		s = kFormNumber(-0.60, ',', 3, 6);
		CHECK( s == "-0.600,000");
		s = kFormNumber(-0.60, ',', 3, 7);
		CHECK( s == "-0.600,000,0");
		s = kFormNumber(-0.60, ',', 3, 8);
		CHECK( s == "-0.600,000,00");
		s = kFormNumber(-0.60, ',', 3, 9);
		CHECK( s == "-0.600,000,000");
		s = kFormNumber(-0.60, ',', 3, 10);
		CHECK( s == "-0.600,000,000,0");

		s = kFormNumber(60, ',', 3, 0);
		CHECK( s == "60");
		s = kFormNumber(60, ',', 3, 1);
		CHECK( s == "60.0");
		s = kFormNumber(60, ',', 3, 2);
		CHECK( s == "60.00");
		s = kFormNumber(60, ',', 3, 3);
		CHECK( s == "60.000");
		s = kFormNumber(60, ',', 3, 4);
		CHECK( s == "60.000,0");
		s = kFormNumber(60, ',', 3, 5);
		CHECK( s == "60.000,00");
		s = kFormNumber(60, ',', 3, 6);
		CHECK( s == "60.000,000");
		s = kFormNumber(60, ',', 3, 7);
		CHECK( s == "60.000,000,0");
		s = kFormNumber(60, ',', 3, 8);
		CHECK( s == "60.000,000,00");
		s = kFormNumber(60, ',', 3, 9);
		CHECK( s == "60.000,000,000");
		s = kFormNumber(60, ',', 3, 10);
		CHECK( s == "60.000,000,000,0");

		s = kFormNumber (0,       ',', 3, 2);
		CHECK( s == "0.00");
		s = kFormNumber (1234,    ',', 3, 2);
		CHECK( s == "1,234.00");
		s = kFormNumber (-0,      ',', 3, 2);
		CHECK( s == "0.00");
		s = kFormNumber (-1234,   ',', 3, 2);
		CHECK( s == "-1,234.00");
		s = kFormNumber (0.0,     ',', 3, 2);
		CHECK( s == "0.00");
		s = kFormNumber (1234.0,  ',', 3, 2);
		CHECK( s == "1,234.00");
		s = kFormNumber (-0.0,    ',', 3, 2);
		CHECK( s == "-0.00");
		s = kFormNumber (-1234.0, ',', 3, 2);
		CHECK( s == "-1,234.00");

		s = kFormNumber (999.9999, ',', 3, 3, false);
		CHECK( s == "999.999");
		s = kFormNumber (999.9999, ',', 3, 3, true);
		CHECK( s == "1,000.000");
		s = kFormNumber (999.9999, ',', 3, 1, false);
		CHECK( s == "999.9");
		s = kFormNumber (999.9999, ',', 3, 1, true);
		CHECK( s == "1,000.0");
		s = kFormNumber (999.9999, ',', 3, 0, false);
		CHECK( s == "999");
		s = kFormNumber (999.9999, ',', 3, 0, true);
		CHECK( s == "1,000");

		s = kFormNumber (-999.9999, ',', 3, 3, false);
		CHECK( s == "-999.999");
		s = kFormNumber (-999.9999, ',', 3, 3, true);
		CHECK( s == "-1,000.000");
		s = kFormNumber (-999.9999, ',', 3, 1, false);
		CHECK( s == "-999.9");
		s = kFormNumber (-999.9999, ',', 3, 1, true);
		CHECK( s == "-1,000.0");
		s = kFormNumber (-999.9999, ',', 3, 0, false);
		CHECK( s == "-999");
		s = kFormNumber (-999.9999, ',', 3, 0, true);
		CHECK( s == "-1,000");

		s = kFormNumber(12345.3456, 0, 0, 2, false);
		CHECK( s == "12345.34" );
		s = kFormNumber(12345.3456, 0, 0, 2, true);
		CHECK( s == "12345.35" );
		s = kFormNumber(12345.3444445, 0, 0, 2, false);
		CHECK( s == "12345.34" );
		s = kFormNumber(12345.3444445, 0, 0, 2, true);
		CHECK( s == "12345.35" );
		s = kFormNumber(99.99444445, 0, 0, 2, false);
		CHECK( s == "99.99" );
		s = kFormNumber(99.99444445, 0, 0, 2, true);
		CHECK( s == "100.00" );

		s = kFormNumber(-99.99444445, 0, 0, 2, false);
		CHECK( s == "-99.99" );
		s = kFormNumber(-99.99444445, 0, 0, 2, true);
		CHECK( s == "-100.00" );
		s = kFormNumber(99.99444414, 0, 0, 2, false);
		CHECK( s == "99.99" );
		s = kFormNumber(99.99444414, 0, 0, 2, true);
		CHECK( s == "99.99" );
		s = kFormNumber(-99.99444414, 0, 0, 2, false);
		CHECK( s == "-99.99" );
		s = kFormNumber(-99.99444414, 0, 0, 2, true);
		CHECK( s == "-99.99" );
	}

	SECTION("kFormScaledNumber")
	{
		std::vector<std::pair<KStringView, uint64_t>> svector1 {
			{    "10M",   10123456 },
			{     "2M",    1678987 },
			{    "10K",      10123 },
			{   "123M",  123453462 },
			{     "12",         12 }
		};

		std::vector<std::pair<KStringView, uint64_t>> svector2 {
			{  "10.1M",   10123456 },
			{   "1.7M",    1678987 },
			{  "10.1K",      10123 },
			{ "123.5M",  123453462 },
			{   "12.0",         12 }
		};

		std::vector<std::pair<KStringView, uint64_t>> svector3 {
			{   "9.7M",   10123456 },
			{   "1.6M",    1678987 },
			{   "9.9K",      10123 },
			{ "117.7M",  123453462 },
			{    "12B",         12 }
		};

		std::vector<std::pair<KStringView, uint64_t>> svector4 {
			{   "9.65 M",   10123456 },
			{    "1.6 M",    1678987 },
			{   "9.89 K",      10123 },
			{ "117.73 M",  123453462 },
			{     "12 B",         12 }
		};

		std::vector<std::pair<KStringView, uint64_t>> svector5 {
			{ "10123K",   10123456 },
			{  "1679K",    1678987 },
			{  "10123",      10123 },
			{   "123M",  123453462 },
			{     "12",         12 }
		};

		for (auto& p : svector1)
		{
			KString s;
			s = kFormRoundedNumber(p.second);
			CHECK ( s == p.first );
		}

		for (auto& p : svector2)
		{
			KString s;
			s = kFormRoundedNumber(p.second, 1);
			CHECK ( s == p.first );
		}

		for (auto& p : svector1)
		{
			KString s;
			s = kFormScaledNumber(p.second, 0);
			CHECK ( s == p.first );
		}

		for (auto& p : svector2)
		{
			KString s;
			s = kFormScaledNumber(p.second);
			CHECK ( s == p.first );
		}

		for (auto& p : svector3)
		{
			KString s;
			s = kFormBytes(p.second);
			CHECK ( s == p.first );
		}

		for (auto& p : svector4)
		{
			KString s;
			s = kFormBytes(p.second, 2, " ");
			CHECK ( s == p.first );
		}

		for (auto& p : svector5)
		{
			KString s;
			s = kFormScaledNumber(p.second, 0, "", false, 1000, 5);
			CHECK ( s == p.first );
		}
	}

	SECTION("kFormScaledNumber bDeleteZeroDecimals")
	{
		// regression: bDeleteZeroDecimals must be respected
		KString s;
		// bDeleteZeroDecimals = false (default) — trailing zeros preserved
		s = kFormScaledNumber(uint64_t(12), 1);
		CHECK ( s == "12.0" );
		s = kFormScaledNumber(uint64_t(1000), 2);
		CHECK ( s == "1.00K" );
		// bDeleteZeroDecimals = true — trailing zeros stripped
		s = kFormScaledNumber(uint64_t(12), 1, KStringView{}, true);
		CHECK ( s == "12" );
		s = kFormScaledNumber(uint64_t(1000), 2, KStringView{}, true);
		CHECK ( s == "1K" );
		s = kFormScaledNumber(uint64_t(1500), 2, KStringView{}, true);
		CHECK ( s == "1.5K" );
		// kFormBytes defaults to bDeleteZeroDecimals = true
		s = kFormBytes(std::size_t(12));
		CHECK ( s == "12B" );
		s = kFormBytes(std::size_t(1024));
		CHECK ( s == "1K" );
	}

	SECTION("kFormNumber rounding carry")
	{
		// regression: rounding carry propagation must work correctly
		// with signed loop variable (was unsigned >= 0 always-true)
		KString s;
		s = kFormNumber(9.99, ',', 3, 1, true);
		CHECK ( s == "10.0" );
		s = kFormNumber(99.99, ',', 3, 1, true);
		CHECK ( s == "100.0" );
		s = kFormNumber(999.9999, ',', 3, 0, true);
		CHECK ( s == "1,000" );
		s = kFormNumber(-9.99, ',', 3, 1, true);
		CHECK ( s == "-10.0" );
		s = kFormNumber(-999.9999, ',', 3, 0, true);
		CHECK ( s == "-1,000" );
	}

	SECTION("kToInt")
	{
		SECTION("std::string")
		{
			using stype = std::string;
			std::vector<std::pair<stype, int64_t>> svector = {
			    {  "123456789",  123456789 },
			    { "-123456789", -123456789 },
				{ "+123456789",  123456789 },
			    { "12345abcd2",  12345     },
			    {   "abcde123",  0         }
			};

			for (const auto& it : svector)
			{
				CHECK ( kToInt<int64_t>(it.first) == it.second );
			}
		}

		SECTION("KString")
		{
			using stype = KString;
			std::vector<std::pair<stype, int64_t>> svector = {
			    {  "123456789",  123456789 },
			    { "-123456789", -123456789 },
				{ "+123456789",  123456789 },
			    { "12345abcd2",  12345     },
			    {   "abcde123",  0         }
			};

			for (const auto& it : svector)
			{
				CHECK ( kToInt<int64_t>(it.first) == it.second );
			}
		}

		SECTION("Types")
		{
			CHECK ( kToInt<uint16_t>("12345"  ) == 12345     );
			CHECK ( kToInt<float>   ("1234567") == 1234567.0 );
			CHECK ( kToInt<double>  ("1234567") == 1234567.0 );
		}
	}

	SECTION("kToInt Hex")
	{
		SECTION("std::string")
		{
			using stype = std::string;
			std::vector<std::pair<stype, int64_t>> svector = {
			    {         "ff",  255         },
			    {   "    ff  ",  255         },
			    {       "- ff",  0           },
			    {         "Ff",  255         },
			    {         "FF",  255         },
			    {        "0FF",  255         },
			    {       "00FF",  255         },
			    {  "123456789",  4886718345  },
			    { "-123456789", -4886718345  },
				{ "+123456789",  4886718345  },
			    { "12345abcd2",  78187773138 },
			    {   "abcde123",  2882396451  }
			};

			for (const auto& it : svector)
			{
				CHECK ( kToInt<int64_t>(it.first, 16) == it.second );
			}
		}

		SECTION("KString")
		{
			using stype = KString;
			std::vector<std::pair<stype, int64_t>> svector = {
			    {         "ff",  255         },
			    {   "    ff  ",  255         },
			    {       "- ff",  0           },
			    {         "Ff",  255         },
			    {         "FF",  255         },
			    {        "0FF",  255         },
			    {       "00FF",  255         },
			    {  "123456789",  4886718345  },
			    { "-123456789", -4886718345  },
				{ "+123456789",  4886718345  },
			    { "12345abcd2",  78187773138 },
			    {   "abcde123",  2882396451  }
			};

			for (const auto& it : svector)
			{
				CHECK ( kToInt<int64_t>(it.first, 16) == it.second );
			}
		}
	}

	SECTION("kIsEmail")
	{

		SECTION("valid addresses")
		{
			std::vector<KStringView> Valid = {
				"email@example.com",
				"Email@example.com",
				"email@Example.com",
				"firstname.lastname@example.com",
				"email@subdomain.example.com",
				"firstname+lastname@example.com",
				"Joe Smith <email@example.com>",
				"email@example.com (Joe Smith)",
				"email@123.123.123.123",
				"email@[123.123.123.123]",
				"\"email\"@example.com",
				"1234567890@example.com",
				"email@example-one.com",
				"_______@example.com",
				"email@example.name",
				"email@example.museum",
				"email@example.co.jp",
				"firstname-lastname@example.com",
				"much.\"more\\ unusual\"@example.com",
				"very.unusual.”@”.unusual.com@example.com",
				"very.”(),:;<>[]”.VERY.”very@\\\\ \"very”.unusual@strange.example.com",
			};

			for (const auto& it : Valid)
			{
				INFO ( it );
				CHECK ( kIsEmail(it) );
			}

		}

		SECTION("invalid addresses")
		{
			std::vector<KStringView> Invalid = {
				"email @example.com",
				"plainaddress",
				"just some text",
				"#@%^%#$@#$@#.com",
				"@example.com",
//				"email.example.com",
				"email@@example.com",
//				"email@example@example.com",
//				".email@example.com",
				"email.@example.com",
//				"email..email@example.com",
				"あいうえお@example.com",
				"email@example",
				"email@-example.com",
//				"email@111.222.333.44444",
				"email@example..com",
//				"Abc..123@example.com",
				"”(),:;<>[\\]@example.com",
//				"just”not”right@example.com",
//				"this\\ is\"really\"not\\allowed@example.com",
			};

			for (const auto& it : Invalid)
			{
				INFO ( it );
				CHECK ( !kIsEmail(it) );
			}

		}
	}

	SECTION("kStrIn 1")
	{
		const char* sNeedle = "needle";
		const char* sHaystack = "find a needle in a haystack";
		CHECK ( kStrIn (sNeedle, sHaystack, ' ') == true  );
		CHECK ( kStrIn (sNeedle, sHaystack, ',') == false );
	}

	SECTION("kStrIn 2")
	{
		const char* sNeedle = "needle";
		const char* sHaystack1[] = {"find","a","needle","in","a","haystack",""};
		const char* sHaystack2[] = {"find","a","needle","in","a","haystack",nullptr};
		CHECK ( kStrIn (sNeedle, sHaystack1) == true  );
		CHECK ( kStrIn (sNeedle, sHaystack2) == true  );
		CHECK ( kStrIn ("needles", sHaystack1) == false );
		CHECK ( kStrIn ("needles", sHaystack2) == false );
		// regression: must be exact match, not prefix match
		CHECK ( kStrIn ("need", sHaystack1) == false );
		CHECK ( kStrIn ("need", sHaystack2) == false );
		CHECK ( kStrIn ("needl", sHaystack1) == false );
		CHECK ( kStrIn ("fin", sHaystack1) == false );
	}

	SECTION("kStrIn 3")
	{
		const char* sNeedle = "needle";
		KStack<KStringView> sHaystack = {"find","a","needle","in","a","haystack"};
		CHECK ( kStrIn (sNeedle, sHaystack) == true  );
		CHECK ( kStrIn ("needles", sHaystack) == false );
	}

	SECTION("kStrIn 4")
	{
		const char* sNeedle = "needle";
		std::vector<KStringView> sHaystack = {"find","a","needle","in","a","haystack"};
		CHECK ( kStrIn (sNeedle, sHaystack) == true  );
		CHECK ( kStrIn ("needles", sHaystack) == false );
	}

	SECTION("kStrIn 5")
	{
		const char* sNeedle = "needle";
		std::set<KString> sHaystack = {"find","a","needle","in","a","haystack"};
		CHECK ( kStrIn (sNeedle, sHaystack) == true  );
		CHECK ( kStrIn ("needles", sHaystack) == false );
	}

	SECTION("kStrIn 6")
	{
		KStringView sNeedle = "needle";
		const char* sHaystack = "find a needle in a haystack";
		CHECK ( kStrIn (sNeedle, sHaystack, ' ') == true  );
		CHECK ( kStrIn (sNeedle, sHaystack, ',') == false );
	}

	SECTION("kStrIn 7")
	{
		KStringView sNeedle = "needle";
		KStringView sHaystack = "find a needle in a haystack";
		CHECK ( kStrIn (sNeedle, sHaystack, ' ') == true  );
		CHECK ( kStrIn (sNeedle, sHaystack, ',') == false );
	}

	SECTION("kStrIn 8")
	{
		const char* sNeedle = "needle";
		KStringView sHaystack = "find a needle in a haystack";
		CHECK ( kStrIn (sNeedle, sHaystack, ' ') == true  );
		CHECK ( kStrIn (sNeedle, sHaystack, ',') == false );
	}

	SECTION("kStrIn 8")
	{
		const char* sNeedle = "needle";
		KStringViewZ sHaystack = "find a needle in a haystack";
		CHECK ( kStrIn (sNeedle, sHaystack, ' ') == true  );
		CHECK ( kStrIn (sNeedle, sHaystack, ',') == false );
	}

	SECTION("kStrIn 9")
	{
		KStringViewZ sNeedle = "needle";
		KStringViewZ sHaystack = "find a needle in a haystack";
		CHECK ( kStrIn (sNeedle, sHaystack, ' ') == true  );
		CHECK ( kStrIn (sNeedle, sHaystack, ',') == false );
	}

	SECTION("kStrIn 10")
	{
		KStringViewZ sNeedle = "needle";
		const char* sHaystack = "find a needle in a haystack";
		CHECK ( kStrIn (sNeedle, sHaystack, ' ') == true  );
		CHECK ( kStrIn (sNeedle, sHaystack, ',') == false );
	}

	SECTION("kStrIn 11")
	{
		const char* sNeedle = "needle";
		KString sHaystack = "find a needle in a haystack";
		CHECK ( kStrIn (sNeedle, sHaystack, ' ') == true  );
		CHECK ( kStrIn (sNeedle, sHaystack, ',') == false );
	}

	SECTION("kStrIn 12")
	{
		KString sNeedle = "needle";
		KString sHaystack = "find a needle in a haystack";
		CHECK ( kStrIn (sNeedle, sHaystack, ' ') == true  );
		CHECK ( kStrIn (sNeedle, sHaystack, ',') == false );
	}

	SECTION("kStrIn 13")
	{
		KString sNeedle = "needle";
		const char* sHaystack = "find a needle in a haystack";
		CHECK ( kStrIn (sNeedle, sHaystack, ' ') == true  );
		CHECK ( kStrIn (sNeedle, sHaystack, ',') == false );
	}

	SECTION("kStrIn 14")
	{
		const char* sNeedle = "a very large needle";
		std::vector<KStringView> sHaystack = {"find","a","needle","in","a","haystack"};
		CHECK ( kStrIn (sNeedle, sHaystack) == false  );
	}

	SECTION("kFirstNonEmpty")
	{
		KString sEmpty;
		KStringView svEmpty;
		KString sRet = kFirstNonEmpty<KStringView>("", svEmpty, "", sEmpty, "hello", "again");
		CHECK ( sRet == "hello" );
	}

	SECTION("kFirstTrue")
	{
		auto sResult = kFirstTrue<KStringViewZ>(kFileExists, "/ueyajf/dfthis1", "/ueyajf/rthjthat", "/ueyajf/fthjsomething");
		CHECK ( sResult == "" );

		auto sResult2 = kFirstTrue<KStringView>([](KStringView sParm){ return sParm == "correct"; }, "false", "true", "correct", "not so");
		CHECK ( sResult2 == "correct" );
	}

	SECTION("kFirstFalse")
	{
		auto sResult = kFirstFalse<KStringViewZ>(kFileExists, "/ueyajf/sddfsgthis", "/ueyajf/osdijgfthat", "/ueyajf/dksfgsomething");
		CHECK ( sResult == "/ueyajf/sddfsgthis" );

		auto sResult2 = kFirstFalse<KStringView>([](KStringView sParm){ return sParm == "correct"; }, "correct", "true", "false", "not so");
		CHECK ( sResult2 == "true" );
	}

	SECTION("kFromString")
	{
		{
			auto iVal = kFromString<int>("12345");
			CHECK ( iVal == 12345 );
		}
		{
			auto iVal = kFromString<uint16_t>("12345");
			CHECK ( iVal == 12345 );
		}
		{
			auto iVal = kFromString<int16_t>("-12345");
			CHECK ( iVal == -12345 );
		}
		{
			auto iVal = kFromString<double>("12345.123");
			CHECK ( iVal == 12345.123 );
		}
		{
			auto iVal = kFromString<double>("12345,123");
			CHECK ( iVal == 12345.0 );
		}
		{
			auto iVal = kFromString<float>("12345.123");
			CHECK ( iVal == 12345.12305f );
		}
		{
			auto iVal = kFromString<float>("12345,123");
			CHECK ( iVal == 12345.0 );
		}
		{
			auto iVal = kFromString<double>("-12345.123");
			CHECK ( iVal == -12345.123 );
		}
		{
			auto iVal = kFromString<double>("-12345,123");
			CHECK ( iVal == -12345.0 );
		}
		{
			auto iVal = kFromString<float>("-12345.123");
			CHECK ( iVal == -12345.12305f );
		}
		{
			auto iVal = kFromString<float>("-12345,123");
			CHECK ( iVal == -12345.0 );
		}
	}

	SECTION("kIsAtStartofWordASCII")
	{
		KStringView sHaystack = "that (is) a string";
		auto iPos = sHaystack.find("is");
		if (iPos != KStringView::npos)
		{
			CHECK ( kIsAtStartofWordASCII(sHaystack.begin(), sHaystack.begin()+iPos) == true  );
		}
		iPos = sHaystack.find("that");
		if (iPos != KStringView::npos)
		{
			CHECK ( kIsAtStartofWordASCII(sHaystack.begin(), sHaystack.begin()+iPos) == true  );
		}
		iPos = sHaystack.find("hat");
		if (iPos != KStringView::npos)
		{
			CHECK ( kIsAtStartofWordASCII(sHaystack.begin(), sHaystack.begin()+iPos) == false );
		}
		iPos = sHaystack.find("is");
		CHECK ( kIsAtStartofWordASCII(sHaystack, iPos) == true  );
		iPos = sHaystack.find("that");
		CHECK ( kIsAtStartofWordASCII(sHaystack, iPos) == true  );
		iPos = sHaystack.find("hat");
		CHECK ( kIsAtStartofWordASCII(sHaystack, iPos) == false );
	}

	SECTION("kIsAtEndofWordASCII")
	{
		KStringView sHaystack = "that (is) a string";
		auto iPos = sHaystack.find("is");
		std::size_t iSize = 2;
		if (iPos != KStringView::npos)
		{
			CHECK ( kIsAtEndofWordASCII(sHaystack.end(), sHaystack.begin()+iPos+iSize) == true  );
		}
		iPos = sHaystack.find("that");
		iSize = 4;
		if (iPos != KStringView::npos)
		{
			CHECK ( kIsAtEndofWordASCII(sHaystack.end(), sHaystack.begin()+iPos+iSize) == true  );
		}
		iPos = sHaystack.find("ring");
		iSize = 4;
		if (iPos != KStringView::npos)
		{
			CHECK ( kIsAtEndofWordASCII(sHaystack.end(), sHaystack.begin()+iPos+iSize) == true  );
		}
		iPos = sHaystack.find("str");
		iSize = 3;
		if (iPos != KStringView::npos)
		{
			CHECK ( kIsAtEndofWordASCII(sHaystack.end(), sHaystack.begin()+iPos+iSize) == false );
		}
		iPos = sHaystack.find("is");
		iSize = 2;
		CHECK ( kIsAtEndofWordASCII(sHaystack, iPos+iSize) == true  );
		iPos = sHaystack.find("that");
		iSize = 4;
		CHECK ( kIsAtEndofWordASCII(sHaystack, iPos+iSize) == true  );
		iPos = sHaystack.find("ring");
		iSize = 4;
		CHECK ( kIsAtEndofWordASCII(sHaystack, iPos+iSize) == true  );
		iPos = sHaystack.find("str");
		iSize = 3;
		CHECK ( kIsAtEndofWordASCII(sHaystack, iPos+iSize) == false );
	}

	SECTION("kLimitSize")
	{
		KString sStr = "123456789-1234567890";
		sStr = kLimitSize(sStr, 20);
		CHECK ( sStr ==  "123456789-1234567890" );
		sStr = kLimitSize(sStr, 10);
		CHECK ( sStr == "1234...890");
		sStr = kLimitSize(sStr, 10);
		CHECK ( sStr == "1234...890");
		sStr = "12345";
		sStr = kLimitSize(sStr, 10);
		CHECK ( sStr == "12345" );
		sStr = kLimitSize(sStr, 5);
		CHECK ( sStr == "12345" );
		sStr = kLimitSize(sStr, 4);
		CHECK ( sStr == "1245" );
		sStr = kLimitSize(sStr, 1);
		CHECK ( sStr == "1" );
		sStr = kLimitSize(sStr, 0);
		CHECK ( sStr == "" );

		std::string stdStr = "123456789-1234567890";
#ifdef __cpp_lib_string_view
		stdStr = kLimitSize(stdStr, 10);
#else
		stdStr = kLimitSize(stdStr, 10).ToStdString(); // for C++ < 17 we need the ToStdString here - the template receives bad types through the default
#endif
		CHECK ( stdStr == "1234...890");
	}

	SECTION("kLimitSizeInPlace")
	{
		KString sStr = "123456789-1234567890";
		kLimitSizeInPlace(sStr, 20);
		CHECK ( sStr ==  "123456789-1234567890" );
		kLimitSizeInPlace(sStr, 10);
		CHECK ( sStr == "1234...890");
		kLimitSizeInPlace(sStr, 10);
		CHECK ( sStr == "1234...890");
		sStr = "12345";
		kLimitSizeInPlace(sStr, 10);
		CHECK ( sStr == "12345" );
		kLimitSizeInPlace(sStr, 5);
		CHECK ( sStr == "12345" );
		kLimitSizeInPlace(sStr, 4);
		CHECK ( sStr == "1245" );
		kLimitSizeInPlace(sStr, 1);
		CHECK ( sStr == "1" );
		kLimitSizeInPlace(sStr, 0);
		CHECK ( sStr == "" );

		std::string stdStr = "123456789-1234567890";
		kLimitSizeInPlace(stdStr, 10);
		CHECK ( stdStr == "1234...890");
	}

	SECTION("kLimitSizeUTF8")
	{
		KString sStr = "œꜿęϧϯꜻꜿⱥⱡ";
		CHECK (sStr.size() == 23 );
		CHECK ( kutf::Valid(sStr) );

		sStr = kLimitSizeUTF8(sStr, 23);
		CHECK ( sStr ==  "œꜿęϧϯꜻꜿⱥⱡ" );
		CHECK ( kutf::Valid(sStr) );
		CHECK ( sStr.size() == 23 );

		sStr = kLimitSizeUTF8(sStr, 11);
		CHECK ( sStr == "œ…ⱥⱡ");
		CHECK ( kutf::Valid(sStr) );
		CHECK ( sStr.size() == 11 );

		sStr = kLimitSizeUTF8(sStr, 11);
		CHECK ( sStr == "œ…ⱥⱡ");
		CHECK ( kutf::Valid(sStr) );

		sStr = "œꜿęϧϯꜻꜿⱥⱡ";

		sStr = kLimitSizeUTF8(sStr, 5);
		CHECK ( sStr == "œⱡ" );
		CHECK ( kutf::Valid(sStr) );
		CHECK ( sStr.size() == 5 );

		sStr = "œꜿęϧϯꜻꜿⱥⱡ";

		sStr = kLimitSizeUTF8(sStr, 4);
		CHECK ( sStr == "œ" );
		CHECK ( kutf::Valid(sStr) );
		CHECK ( sStr.size() == 2 );

		sStr = kLimitSizeUTF8(sStr, 1);
		CHECK ( sStr == "" );
		CHECK ( kutf::Valid(sStr) );
		CHECK ( sStr.size() == 0 );

		sStr = kLimitSizeUTF8(sStr, 0);
		CHECK ( sStr == "" );
		CHECK ( kutf::Valid(sStr) );

		std::string stdStr = "œpęϧϯꜻꜿⱥⱡ";
#ifdef __cpp_lib_string_view
		stdStr = kLimitSizeUTF8(stdStr, 11);
#else
		stdStr = kLimitSizeUTF8(stdStr, 11).ToStdString(); // for C++ < 17 we need the ToStdString here - the template receives bad types through the default
#endif
		CHECK ( stdStr == "œp…ⱡ");
		CHECK ( kutf::Valid(stdStr) );
	}

	SECTION("kLimitSizeUTF8InPlace")
	{
		KString sStr = "œꜿęϧϯꜻꜿⱥⱡ";
		CHECK (sStr.size() == 23 );
		CHECK ( kutf::Valid(sStr) );

		kLimitSizeUTF8InPlace(sStr, 23);
		CHECK ( sStr ==  "œꜿęϧϯꜻꜿⱥⱡ" );
		CHECK ( kutf::Valid(sStr) );
		CHECK ( sStr.size() == 23 );

		kLimitSizeUTF8InPlace(sStr, 11);
		CHECK ( sStr == "œ…ⱥⱡ");
		CHECK ( kutf::Valid(sStr) );
		CHECK ( sStr.size() == 11 );

		kLimitSizeUTF8InPlace(sStr, 11);
		CHECK ( sStr == "œ…ⱥⱡ");
		CHECK ( kutf::Valid(sStr) );

		sStr = "œꜿęϧϯꜻꜿⱥⱡ";

		kLimitSizeUTF8InPlace(sStr, 5);
		CHECK ( sStr == "œⱡ" );
		CHECK ( kutf::Valid(sStr) );
		CHECK ( sStr.size() == 5 );

		sStr = "œꜿęϧϯꜻꜿⱥⱡ";

		kLimitSizeUTF8InPlace(sStr, 4);
		CHECK ( sStr == "œ" );
		CHECK ( kutf::Valid(sStr) );
		CHECK ( sStr.size() == 2 );

		kLimitSizeUTF8InPlace(sStr, 1);
		CHECK ( sStr == "" );
		CHECK ( kutf::Valid(sStr) );
		CHECK ( sStr.size() == 0 );

		kLimitSizeUTF8InPlace(sStr, 0);
		CHECK ( sStr == "" );
		CHECK ( kutf::Valid(sStr) );

		std::string stdStr = "œpęϧϯꜻꜿⱥⱡ";
		kLimitSizeUTF8InPlace(stdStr, 11);
		CHECK ( stdStr == "œp…ⱡ");
		CHECK ( kutf::Valid(stdStr) );
	}

	SECTION("kHasUTF8BOM")
	{
		std::vector<std::pair<KStringView, bool>> tests
		{{
			{ ""                    , false },
			{ "abcdefg"             , false },
			{ "\xef\xbb\xbf"        , true  },
			{ "a\xef\xbb\xbf"       , false },
			{ "\xef \xbb\xbf"       , false },
			{ "\xef\xbb \xbf"       , false },
			{ "\xef\xbb\xbf abcdef" , true  },
		}};

		for (auto& test : tests)
		{
			CHECK ( kHasUTF8BOM(test.first) == test.second );
		}
	}

	SECTION("kSkipUTF8BOM")
	{
		std::vector<std::pair<KStringView, KStringView>> tests
		{{
			{ ""                    , ""              },
			{ "abcdefg"             , "abcdefg"       },
			{ "\xef\xbb\xbf"        , ""              },
			{ "a\xef\xbb\xbf"       , "a\xef\xbb\xbf" },
			{ "\xef \xbb\xbf"       , "\xef \xbb\xbf" },
			{ "\xef\xbb \xbf"       , "\xef\xbb \xbf" },
			{ "\xef\xbb\xbf abcdef" , " abcdef"       },
		}};

		for (auto& test : tests)
		{
			CHECK ( kSkipUTF8BOM(test.first) == test.second );
		}
	}

	SECTION("kSkipUTF8BOM Stream")
	{
		std::vector<std::pair<KStringView, KStringView>> tests
		{{
			{ ""                    , ""              },
			{ "abcdefg"             , "abcdefg"       },
			{ "\xef\xbb\xbf"        , ""              },
			{ "a\xef\xbb\xbf"       , "a\xef\xbb\xbf" },
			{ "\xef \xbb\xbf"       , "\xef \xbb\xbf" },
			{ "\xef\xbb \xbf"       , "\xef\xbb \xbf" },
			{ "\xef\xbb\xbf abcdef" , " abcdef"       },
		}};

		for (auto& test : tests)
		{
			KInStringStream iss(test.first);
			kSkipUTF8BOM(iss);
			CHECK ( kReadAll(iss) == test.second );
		}
	}

	SECTION("kGetBOM Stream")
	{
		struct Test { KString sInput; kutf::Encoding Enc; KString sRest; };

		std::vector<Test> tests
		{
			{ ""                                   , kutf::Encoding::UTF8   , ""                              },
			{ "abcdefg"                            , kutf::Encoding::UTF8   , "abcdefg"                       },
			{ "\xef\xbb\xbf"                       , kutf::Encoding::UTF8   , ""                              },
			{ "\xef\xbb\xbf abc"                   , kutf::Encoding::UTF8   , " abc"                          },
			{ "\xef \xbb\xbf"                      , kutf::Encoding::UTF8   , "\xef \xbb\xbf"                 },
			{ "\xef\xbb"                           , kutf::Encoding::UTF8   , "\xef\xbb"                      },
			{ KString("\xff\xfe" "ab")             , kutf::Encoding::UTF16LE, "ab"                            },
			{ KString("\xff\xfe")                  , kutf::Encoding::UTF16LE, ""                              },
			{ KString("\xfe\xff" "ab")             , kutf::Encoding::UTF16BE, "ab"                            },
			{ KString("\xff\xfe\x00\x00" "ab", 6)  , kutf::Encoding::UTF32LE, "ab"                            },
			{ KString("\x00\x00\xfe\xff" "ab", 6)  , kutf::Encoding::UTF32BE, "ab"                            },
			{ KString("\x00\x00\xfe" "ab", 5)      , kutf::Encoding::UTF8   , KString("\x00\x00\xfe" "ab", 5) },
			{ "\xff" "A"                           , kutf::Encoding::UTF8   , "\xff" "A"                      },
		};

		std::size_t iTest = 0;

		for (auto& test : tests)
		{
			INFO ( "test " << iTest++ );

			// the BOM is consumed, the text follows
			KInStringStream iss(test.sInput);
			CHECK ( kGetBOM(iss, true) == test.Enc );
			CHECK ( kReadAll(iss) == test.sRest );

			// without skipping every byte stays in the stream
			KInStringStream iss2(test.sInput);
			CHECK ( kGetBOM(iss2, false) == test.Enc );
			CHECK ( kReadAll(iss2) == test.sInput );
		}

		// a seekable stream that is further on: the BOM at the start tells, the position stays
		{
			KString sBytes("\xff\xfe" "abcd");
			KSeekableIStringStream StringStream(sBytes);
			KInStream siss(StringStream);
			CHECK ( siss.Read() == 0xff );
			CHECK ( siss.Read() == 0xfe );
			CHECK ( siss.Read() == 'a'  );
			CHECK ( siss.GetReadPosition() == 3 );
			CHECK ( kGetBOM(siss, true) == kutf::Encoding::UTF16LE );
			CHECK ( siss.GetReadPosition() == 3 );
			CHECK ( siss.ReadRemaining() == "bcd" );
		}

		// a stream that cannot seek is examined where it is
		{
			KInStringStream iss("ab\xff\xfe" "cd");
			CHECK ( iss.Read() == 'a' );
			CHECK ( iss.Read() == 'b' );
			CHECK ( kGetBOM(iss, true) == kutf::Encoding::UTF16LE );
			CHECK ( kReadAll(iss) == "cd" );
		}
	}

	SECTION("kSkipUTF8BOMInPlace")
	{
		std::vector<std::pair<KStringView, KStringView>> tests
		{{
			{ ""                    , ""              },
			{ "abcdefg"             , "abcdefg"       },
			{ "\xef\xbb\xbf"        , ""              },
			{ "a\xef\xbb\xbf"       , "a\xef\xbb\xbf" },
			{ "\xef \xbb\xbf"       , "\xef \xbb\xbf" },
			{ "\xef\xbb \xbf"       , "\xef\xbb \xbf" },
			{ "\xef\xbb\xbf abcdef" , " abcdef"       },
		}};

		for (auto& test : tests)
		{
			KString s { test.first };
			kSkipUTF8BOMInPlace(s);
			CHECK ( s == test.second );
		}
	}

	SECTION("kGetWord KStringView")
	{
		struct tvals
		{
			using String = KStringView;
			String sInput;
			String sWord;
			String sRemainder;
		};

		std::vector<tvals> tests
		{{
			{ ""                    , ""              , ""             },
			{ "word"                , "word"          , ""             },
			{ " word \t"            , "word"          , " \t"          },
			{ "\t hello world"      , "hello"         , " world"       },
		}};

		for (auto& test : tests)
		{
			CHECK ( kGetWord(test.sInput) == test.sWord );
			CHECK ( test.sInput == test.sRemainder      );
		}
	}

#if DEKAF2_HAS_STD_STRING_VIEW
	SECTION("kGetWord std::string_view")
	{
		struct tvals
		{
			using String = std::string_view;
			String sInput;
			String sWord;
			String sRemainder;
		};

		std::vector<tvals> tests
		{{
			{ ""                    , ""              , ""             },
			{ "word"                , "word"          , ""             },
			{ " word \t"            , "word"          , " \t"          },
			{ "\t hello world"      , "hello"         , " world"       },
		}};

		for (auto& test : tests)
		{
			CHECK ( kGetWord(test.sInput) == test.sWord );
			CHECK ( test.sInput == test.sRemainder      );
		}
	}
#endif

	SECTION("kGetWord KString")
	{
		struct tvals
		{
			using String = KString;
			String sInput;
			String sWord;
			String sRemainder;
		};

		std::vector<tvals> tests
		{{
			{ ""                    , ""              , ""             },
			{ "word"                , "word"          , ""             },
			{ " word \t"            , "word"          , " \t"          },
			{ "\t hello world"      , "hello"         , " world"       },
		}};

		for (auto& test : tests)
		{
			CHECK ( kGetWord(test.sInput) == test.sWord );
			CHECK ( test.sInput == test.sRemainder      );
		}
	}

	SECTION("kGetWord std::wstring")
	{
		struct tvals
		{
			using String = std::wstring;
			String sInput;
			String sWord;
			String sRemainder;
		};

		std::vector<tvals> tests
		{{
			{ L""                    , L""              , L""             },
			{ L"word"                , L"word"          , L""             },
			{ L" word \t"            , L"word"          , L" \t"          },
			{ L"\t hello world"      , L"hello"         , L" world"       },
		}};

		for (auto& test : tests)
		{
			CHECK ( kGetWord(test.sInput) == test.sWord );
			CHECK ( test.sInput == test.sRemainder      );
		}
	}

	SECTION("kFirstWord")
	{
		struct tvals
		{
			using String = KStringView;
			String sInput;
			String sWord;
			String sRemainder;
		};

		std::vector<tvals> tests
		{{
			{ ""                    , ""              , ""               },
			{ "word"                , "word"          , "word"           },
			{ " word \t"            , "word"          , " word \t"       },
			{ "\t hello world"      , "hello"         , "\t hello world" },
		}};

		for (auto& test : tests)
		{
			CHECK ( kFirstWord(test.sInput) == test.sWord );
			CHECK ( test.sInput == test.sRemainder        );
		}
	}

	SECTION("kMakeLowerASCII")
	{
		struct parms_t
		{
			KString input;
			KString output;
		};

		std::vector<parms_t> pvector = {
			{ ""     , ""      },
			{ "hello", "hello" },
			{ "öäü"  , "öäü"   },
			{ "Hello", "hello" },
			{ "HELLO", "hello" },
			{ "öäü"  , "öäü"   },
			{ "ÖÄÜ"  , "ÖÄÜ"   },
			{ "ⴀⴃ"     , "ⴀⴃ"     },
		};

		for (const auto& it : pvector)
		{
			KString s(it.input);
			kMakeLowerASCII(s);
			CHECK ( s == it.output );
		}
	}

	SECTION("kMakeUpperASCII")
	{
		struct parms_t
		{
			KString input;
			KString output;
		};

		std::vector<parms_t> pvector = {
			{ ""         , ""        },
			{ "hello"    , "HELLO"   },
			{ "öäü"      , "öäü"     },
			{ "HELLO"    , "HELLO"   },
			{ "ÖÄÜ"      , "ÖÄÜ"     },
			{ "öäü"      , "öäü"     },
			{ "ⴀⴃ"     , "ⴀⴃ"     },
		};

		for (const auto& it : pvector)
		{
			KString s(it.input);
			kMakeUpperASCII(s);
			CHECK ( s == it.output );
		}
	}

	SECTION("kMakeLowerLocale")
	{
		struct parms_t
		{
			KString input;
			KString output;
		};

		std::vector<parms_t> pvector = {
			{ ""            , ""             },
			{ " "           , " "            },
			{ "*+,-./"      , "*+,-./"       },
			{ "!\"#$%&'()"  , "!\"#$%&'()"   },
			{ "[\\]^_`{|}~" , "[\\]^_`{|}~"  },
			{ "0123346789"  , "0123346789"   },
			{ ":;<=>?@"     , ":;<=>?@"      },
			{ "hello"       , "hello"        },
			{ "Hello"       , "hello"        },
			{ "hELLO"       , "hello"        },
			{ "HELLO"       , "hello"        },
#ifndef DEKAF2_HAS_MUSL // musl has no byte charsets, its tolower/toupper stay ASCII
			{ "Ä"           , "\xE3\x84"     },
			{ "Ü"           , "\xE3\x9C"     },
			{ "ä"           , "\xE3\xA4"     },
			{ "ü"           , "\xE3\xBC"     },
			{ "\xC4"        , "\xE4"         },
			{ "\xD6"        , "\xF6"         },
#endif
		};

		auto oldLoc = kGetGlobalLocale();

		if (kSetGlobalLocale("de_DE"))
		{
			for (const auto& it : pvector)
			{
				KString s(it.input);
				kMakeLowerLocale(s);
				CHECK ( s == it.output );
			}

			kSetGlobalLocale(oldLoc);
		}
	}

	SECTION("kMakeUpperLocale")
	{
		struct parms_t
		{
			KString input;
			KString output;
		};

		std::vector<parms_t> pvector = {
			{ ""            , ""             },
			{ " "           , " "            },
			{ "*+,-./"      , "*+,-./"       },
			{ "!\"#$%&'()"  , "!\"#$%&'()"   },
			{ "[\\]^_`{|}~" , "[\\]^_`{|}~"  },
			{ "0123346789"  , "0123346789"   },
			{ ":;<=>?@"     , ":;<=>?@"      },
			{ "hello"       , "HELLO"        },
			{ "Hello"       , "HELLO"        },
			{ "hELLO"       , "HELLO"        },
			{ "HELLO"       , "HELLO"        },
#ifndef DEKAF2_HAS_MUSL // musl has no byte charsets, its tolower/toupper stay ASCII
			{ "Ä"           , "\xC3\x84"     },
			{ "Ö"           , "\xC3\x96"     },
			{ "ä"           , "\xC3\xA4"     },
			{ "ü"           , "\xC3\xBC"     },
			{ "\xE4"        , "\xC4"         },
			{ "\xF6"        , "\xD6"         },
#endif
		};

		auto oldLoc = kGetGlobalLocale();

		if (kSetGlobalLocale("de_DE"))
		{
			for (const auto& it : pvector)
			{
				KString s(it.input);
				kMakeUpperLocale(s);
				CHECK ( s == it.output );
			}

			kSetGlobalLocale(oldLoc);
		}
	}

	SECTION("kToLowerLocale")
	{
		struct parms_t
		{
			KString input;
			KString output;
		};

		std::vector<parms_t> pvector = {
			{ ""            , ""             },
			{ "hello"       , "hello"        },
			{ "Hello"       , "hello"        },
			{ "HELLO"       , "hello"        },
#ifndef DEKAF2_HAS_MUSL
			{ "\xE4\xF6\xFC", "\xE4\xF6\xFC" },
			{ "\xC4\xD6\xDC", "\xE4\xF6\xFC" }
#endif
		};

		auto oldLoc = kGetGlobalLocale();

		if (kSetGlobalLocale("de_DE"))
		{
			for (const auto& it : pvector)
			{
				CHECK ( kToLowerLocale (it.input) == it.output );
			}

			kSetGlobalLocale(oldLoc);
		}
	}

	SECTION("kToUpperLocale")
	{
		struct parms_t
		{
			KString input;
			KString output;
		};

		std::vector<parms_t> pvector = {
			{ ""         , ""        },
			{ "hello"    , "HELLO"   },
			{ "Hello"    , "HELLO"   },
			{ "HELLO"    , "HELLO"   },
#ifndef DEKAF2_HAS_MUSL
			{ "\xE4\xF6\xFC", "\xC4\xD6\xDC" },
			{ "\xC4\xD6\xDC", "\xC4\xD6\xDC" },
#endif
		};

		auto oldLoc = kGetGlobalLocale();

		if (kSetGlobalLocale("de_DE"))
		{
			for (const auto& it : pvector)
			{
				CHECK ( kToUpperLocale(it.input) == it.output );
			}

			kSetGlobalLocale(oldLoc);
		}
	}

	SECTION("kSafeErase string")
	{
		KString str { "This is a simple non-SSO string that will be zeroed out" };
		kSafeErase(str);
		CHECK ( str.empty() );
	}

	SECTION("kSafeErase vector")
	{
		KString str { "This is a simple non-SSO string that will be zeroed out" };
		std::vector<char> vec;
		std::copy(str.begin(), str.end(), std::back_inserter(vec));
		kSafeErase(vec);
		CHECK ( vec.empty() );
	}

	SECTION("kSafeErase list")
	{
		KString str { "This is a simple non-SSO string that will be zeroed out" };
		std::list<char> list;
		std::copy(str.begin(), str.end(), std::back_inserter(list));
		kSafeErase(list);
		CHECK ( list.empty() );
	}

	SECTION("kSafeErase array")
	{
		KString str { "This is a simple non-SSO string that will be zeroed out" };
		std::array<char, 55> array;
		std::copy(str.begin(), str.end(), array.begin());
		kSafeZeroize(array);
	}

	SECTION("kToStringView")
	{
		KStopTime Stop1;
		KString s1 = kToStringView(Stop1);
		CHECK ( s1.size() == sizeof(KStopTime) );
		auto Stop2 = kFromStringView<KStopTime>(s1);
		CHECK ( Stop1.getStart() == Stop2.getStart() );
		KStopTime Stop3;
		kFromStringView(Stop3, s1);
		CHECK ( Stop3.getStart() == Stop1.getStart() );
	}

	SECTION("kReplace with a longer replacement")
	{
		// the plain way: search from the front, hits do not overlap
		auto Expected = [](KStringView sText, KStringView sSearch, KStringView sReplace, std::size_t iPos, bool bAll)
		{
			KString sOut(sText.substr(0, iPos));

			for (bool bFirst = true;; bFirst = false)
			{
				auto iHit = (bAll || bFirst) ? sText.find(sSearch, iPos) : KStringView::npos;

				if (iHit == KStringView::npos)
				{
					break;
				}

				sOut += sText.substr(iPos, iHit - iPos);
				sOut += sReplace;
				iPos  = iHit + sSearch.size();
			}

			sOut += sText.substr(iPos);

			return sOut;
		};

		// from one hit to more hits than kReplace() remembers
		for (std::size_t iHits : { 1, 2, 127, 128, 129, 130, 500, 5000 })
		{
			KString sText;

			for (std::size_t i = 0; i < iHits; ++i)
			{
				sText += KString(i % 7, '-');
				sText += "abc";
			}

			sText += "tail";

			for (KStringView sReplace : { "abcd", "0123456789012345678901234567890123456789" })
			{
				for (std::size_t iPos : { std::size_t(0), std::size_t(1), sText.size() / 2 })
				{
					for (bool bAll : { true, false })
					{
						INFO ( kFormat("{} hits, replacement of {} bytes, from {}, all {}", iHits, sReplace.size(), iPos, bAll) );

						auto sExpected = Expected(sText, "abc", sReplace, iPos, bAll);

						// a string of just its size
						KString s1(sText);
						auto n1 = kReplace(s1, "abc", sReplace, iPos, bAll);
						CHECK ( s1 == sExpected );
						CHECK ( s1.size() == strlen(s1.c_str()) );

						// a string with the room for the result
						KString s2;
						s2.reserve(sExpected.size());
						// appended, as an assignment may give up the room
						s2 += sText;
						auto pBuffer = s2.data();
						auto n2 = kReplace(s2, "abc", sReplace, iPos, bAll);
						CHECK ( s2 == sExpected );
						CHECK ( n2 == n1 );

						if (n2 <= 128)
						{
							// all hits are known before the first move: no new buffer
							bool bSameBuffer = s2.data() == pBuffer;
							CHECK ( bSameBuffer );
						}

						// through std::string and KString::Replace()
						std::string s3(sText.c_str(), sText.size());
						kReplace(s3, "abc", sReplace, iPos, bAll);
						CHECK ( KStringView(s3) == sExpected );

						KString s4(sText);
						s4.Replace("abc", sReplace, iPos, bAll);
						CHECK ( s4 == sExpected );
					}
				}
			}
		}

		// no hit, and with room that is not needed
		KString s("no hit in here");
		s.reserve(200);
		CHECK ( kReplace(s, "abc", "abcdef") == 0 );
		CHECK ( s == "no hit in here" );

		// hits that would overlap: the first one from the front counts
		s = "aaaaa";
		CHECK ( kReplace(s, "aa", "bbb") == 2 );
		CHECK ( s == "bbbbbba" );
	}

	SECTION("kReplace with parts of the string itself")
	{
		// search and replacement are views into the string that changes
		KString s("abcabcabc-xyz");
		CHECK ( kReplace(s, s.ToView(0, 3), "Q") == 3 );
		CHECK ( s == "QQQ-xyz" );

		s = "abcabcabc-xyz";
		CHECK ( kReplace(s, s.ToView(0, 3), s.ToView(9, 4)) == 3 );
		CHECK ( s == "-xyz-xyz-xyz-xyz" );

		s = "abcabcabc-xyz";
		CHECK ( kReplace(s, "abc", s.ToView(10, 3)) == 3 );
		CHECK ( s == "xyzxyzxyz-xyz" );

		s = "abcabcabc-xyz";
		s.reserve(100);
		CHECK ( kReplace(s, "bc", s.ToView(0, 5)) == 3 );
		CHECK ( s == "aabcabaabcabaabcab-xyz" );

		s = "xyz-abcabcabc";
		CHECK ( kReplace(s, "abc", s.ToView(0, 2)) == 3 );
		CHECK ( s == "xyz-xyxyxy" );

		// the whole string for itself
		s = "abc";
		CHECK ( kReplace(s, s.ToView(), s.ToView()) == 1 );
		CHECK ( s == "abc" );
	}

	SECTION("kReplace with searches and replacements of many sizes")
	{
		// the plain way with std::string, which does not use the search of dekaf2
		auto Expected = [](const std::string& sText, const std::string& sSearch, const std::string& sReplace, std::size_t iPos, bool bAll, std::size_t& iHits)
		{
			std::string sOut(sText, 0, iPos);

			iHits = 0;

			for (;;)
			{
				auto iHit = (bAll || iHits == 0) ? sText.find(sSearch, iPos) : std::string::npos;

				if (iHit == std::string::npos)
				{
					break;
				}

				sOut.append(sText, iPos, iHit - iPos);
				sOut.append(sReplace);
				iPos = iHit + sSearch.size();
				++iHits;
			}

			sOut.append(sText, iPos, std::string::npos);

			return sOut;
		};

		// a string of the given size, of letters and punctuation
		auto Make = [](std::size_t iSize, KStringView sAlphabet)
		{
			std::string sOut;

			for (std::size_t i = 0; i < iSize; ++i)
			{
				sOut += sAlphabet[(i * 3 + iSize) % sAlphabet.size()];
			}

			return sOut;
		};

		// the search with one byte changed: it has most of the bytes that kReplace() scans for
		auto NearMiss = [](const std::string& sSearch, std::size_t iChange)
		{
			std::string sOut(sSearch);
			auto& ch = sOut[iChange % sOut.size()];

			ch = (ch == '~') ? '^' : '~';

			return sOut;
		};

		// one byte, two bytes, the sizes around 16 bytes, a long one, and two with bytes above 0x7f
		std::vector<std::string> Searches;

		for (std::size_t iSize : { 1, 2, 3, 4, 5, 8, 9, 16, 17, 40 })
		{
			Searches.push_back(Make(iSize, "e,t;a.o:n-"));
		}

		Searches.push_back("\xC3\xA4");
		Searches.push_back("\xE2\x86\x92\xC3\xB6\xC3\xBC");

		// none, and the sizes around 2, 4, 8 and 16 bytes
		std::vector<std::string> Replacements;

		for (std::size_t iSize : { 0, 1, 2, 3, 4, 7, 8, 9, 16, 17, 40 })
		{
			Replacements.push_back(Make(iSize, "XY\xC3\x9C" "Z=+"));
		}

		for (const auto& sSearch : Searches)
		{
			std::string sMisses;

			for (std::size_t i = 0; i < 24; ++i)
			{
				sMisses += NearMiss(sSearch, i);
			}

			std::vector<std::string> Texts;

			// no hit
			Texts.push_back(sMisses);

			// two hits between more wrong candidates than kReplace() accepts from memchr(), the last one at the end
			Texts.push_back(sMisses + sSearch + sMisses + sSearch);

			// more hits than kReplace() remembers, one after the other
			{
				std::string sText;

				for (std::size_t i = 0; i < 300; ++i)
				{
					sText += sSearch;
				}

				Texts.push_back(sText);
			}

			// few hits at the start, many after them: the estimate of the size is too low
			{
				std::string sText;

				for (std::size_t i = 0; i < 130; ++i)
				{
					sText += sSearch;
					sText += NearMiss(sSearch, i);
					sText += "----------------";
				}

				for (std::size_t i = 0; i < 600; ++i)
				{
					sText += sSearch;
				}

				sText += "tail";

				Texts.push_back(sText);
			}

			// many hits at the start, none after them: the estimate of the size is too high
			{
				std::string sText;

				for (std::size_t i = 0; i < 200; ++i)
				{
					sText += sSearch;
				}

				for (std::size_t i = 0; i < 400; ++i)
				{
					sText += NearMiss(sSearch, i);
					sText += "--";
				}

				Texts.push_back(sText);
			}

			for (const auto& sReplace : Replacements)
			{
				for (std::size_t iText = 0; iText < Texts.size(); ++iText)
				{
					const auto& sText = Texts[iText];

					for (std::size_t iPos : { std::size_t(0), sSearch.size() + 1 })
					{
						for (bool bAll : { true, false })
						{
							if (iPos > 0 && iText > 1)
							{
								// a start inside of the string is checked with the short texts
								continue;
							}

							INFO ( kFormat("search of {} bytes, replacement of {} bytes, text {}, from {}, all {}", sSearch.size(), sReplace.size(), iText, iPos, bAll) );

							std::size_t iHits;
							auto sExpected = Expected(sText, sSearch, sReplace, iPos, bAll, iHits);

							KString s(sText);
							auto n = kReplace(s, sSearch, sReplace, iPos, bAll);
							bool bSame = KStringView(s) == KStringView(sExpected);
							CHECK ( bSame );
							CHECK ( n == iHits );
						}
					}
				}
			}
		}
	}

	SECTION("kReplace char char")
	{
		KString s = "hello world";
		auto n = kReplace(s, 'l', 'r');
		CHECK ( s == "herro worrd" );
		CHECK ( n == 3 );

		s = "hello world";
		n = kReplace(s, 'l', 'r', 0, false);
		CHECK ( s == "herlo world" );
		CHECK ( n == 1 );

		s = "hello world";
		n = kReplace(s, 'x', 'y');
		CHECK ( s == "hello world" );
		CHECK ( n == 0 );

		s = "";
		n = kReplace(s, 'a', 'b');
		CHECK ( s == "" );
		CHECK ( n == 0 );

		s = "aaa";
		n = kReplace(s, 'a', 'b');
		CHECK ( s == "bbb" );
		CHECK ( n == 3 );
	}

	SECTION("kReplace char char with hits at many distances")
	{
		// the plain way, one byte after the other
		auto Expected = [](const std::string& sText, char chSearch, char chReplace, std::size_t iPos, bool bAll, std::size_t& iHits)
		{
			std::string sOut(sText);

			iHits = 0;

			for (std::size_t i = iPos; i < sOut.size(); ++i)
			{
				if (sOut[i] == chSearch)
				{
					sOut[i] = chReplace;
					++iHits;

					if (!bAll)
					{
						break;
					}
				}
			}

			return sOut;
		};

		// the texts, with a '#' for every hit
		std::vector<std::string> Patterns;

		// hits at the same distance from each other. kReplace() replaces hits that are close
		// to each other in blocks of 192 bytes, so the sizes and distances are those around
		// a block, around half a block, and around the vectors in a block
		for (std::size_t iSize : { 0, 1, 15, 16, 17, 95, 96, 97, 191, 192, 193, 385, 700 })
		{
			for (std::size_t iDistance : { 1, 2, 7, 95, 96, 97, 191, 192, 193, 500 })
			{
				for (std::size_t iFirst : { 0, 5 })
				{
					std::string sPattern(iSize, 'x');

					for (std::size_t i = iFirst; i < iSize; i += iDistance)
					{
						sPattern[i] = '#';
					}

					Patterns.push_back(sPattern);
				}
			}
		}

		// single hits, and hits that make a block have one hit or two
		std::vector<std::vector<std::size_t>> HitsIn600 =
		{
			{ 0 }, { 599 }, { 95 }, { 96 }, { 10, 201 }, { 10, 202 }, { 100, 150, 500 },
			{ 0, 96, 192, 288 }, { 0, 95, 190, 285, 380 }, { 300, 301, 598, 599 }
		};

		for (const auto& Hits : HitsIn600)
		{
			std::string sPattern(600, 'x');

			for (auto iHit : Hits)
			{
				sPattern[iHit] = '#';
			}

			Patterns.push_back(sPattern);
		}

		{
			// many hits, a stretch without one, a single hit, a pair, and many hits up to the end
			std::string sPattern(2000, 'x');

			for (std::size_t i = 0; i < 500; i += 3)
			{
				sPattern[i] = '#';
			}

			sPattern[ 900] = '#';
			sPattern[1100] = '#';
			sPattern[1110] = '#';

			for (std::size_t i = 1500; i < sPattern.size(); i += 2)
			{
				sPattern[i] = '#';
			}

			Patterns.push_back(sPattern);
		}

		// a space for an underscore, two bytes above 0x7f, and a char for itself
		for (KStringView sChars : { " _", "\xE4\xF6", "aa" })
		{
			auto chSearch  = sChars[0];
			auto chReplace = sChars[1];

			for (std::size_t iPattern = 0; iPattern < Patterns.size(); ++iPattern)
			{
				std::string sText(Patterns[iPattern]);

				for (auto& ch : sText)
				{
					if (ch == '#')
					{
						ch = chSearch;
					}
				}

				for (std::size_t iPos : { std::size_t(0), std::size_t(1), sText.size() / 2, sText.size(), sText.size() + 1, KString::npos })
				{
					for (bool bAll : { true, false })
					{
						INFO ( kFormat("pattern {}, search for char {}, from {}, all {}", iPattern, static_cast<int>(chSearch), iPos, bAll) );

						std::size_t iHits;
						auto sExpected = Expected(sText, chSearch, chReplace, iPos, bAll, iHits);

						KString s(sText);
						auto n = kReplace(s, chSearch, chReplace, iPos, bAll);
						bool bSame = KStringView(s) == KStringView(sExpected);
						CHECK ( bSame );
						CHECK ( n == iHits );
					}
				}
			}
		}
	}

	SECTION("kToUpper and kToLower")
	{
		CHECK ( kToUpper("hello") == "HELLO" );
		CHECK ( kToUpper("Hello World") == "HELLO WORLD" );
		CHECK ( kToUpper("") == "" );
		CHECK ( kToUpper("123") == "123" );

		CHECK ( kToLower("HELLO") == "hello" );
		CHECK ( kToLower("Hello World") == "hello world" );
		CHECK ( kToLower("") == "" );
		CHECK ( kToLower("123") == "123" );
	}

	SECTION("kToUpperASCII and kToLowerASCII")
	{
		CHECK ( kToUpperASCII("hello") == "HELLO" );
		CHECK ( kToUpperASCII("Hello World") == "HELLO WORLD" );
		CHECK ( kToUpperASCII("") == "" );
		CHECK ( kToUpperASCII("123abc") == "123ABC" );

		CHECK ( kToLowerASCII("HELLO") == "hello" );
		CHECK ( kToLowerASCII("Hello World") == "hello world" );
		CHECK ( kToLowerASCII("") == "" );
		CHECK ( kToLowerASCII("123ABC") == "123abc" );
	}

	SECTION("kMakeUpper and kMakeLower")
	{
		KString s = "Hello World";
		kMakeUpper(s);
		CHECK ( s == "HELLO WORLD" );

		s = "Hello World";
		kMakeLower(s);
		CHECK ( s == "hello world" );

		s = "";
		kMakeUpper(s);
		CHECK ( s == "" );

		s = "";
		kMakeLower(s);
		CHECK ( s == "" );
	}

	SECTION("ASCII case of all byte values")
	{
		// every byte value several times, in a string longer than one block
		// of a vectorized loop, with all values next to each other
		KString sAll;

		for (int iRound = 0; iRound < 3; ++iRound)
		{
			for (int iByte = 0; iByte < 256; ++iByte)
			{
				sAll += static_cast<char>(iByte);
			}
		}

		KString sLower = sAll;
		KString sUpper = sAll;

		for (auto& ch : sLower)
		{
			if (ch >= 'A' && ch <= 'Z')
			{
				ch = static_cast<char>(ch + ('a' - 'A'));
			}
		}

		for (auto& ch : sUpper)
		{
			if (ch >= 'a' && ch <= 'z')
			{
				ch = static_cast<char>(ch - ('a' - 'A'));
			}
		}

		CHECK ( kToLowerASCII(sAll) == sLower );
		CHECK ( kToUpperASCII(sAll) == sUpper );

		KString s = sAll;
		kMakeLowerASCII(s);
		CHECK ( s == sLower );

		s = sAll;
		kMakeUpperASCII(s);
		CHECK ( s == sUpper );

		// into another buffer
		KString sOut(sAll.size(), 'x');
		kMakeLowerASCII(sAll.begin(), sAll.end(), sOut.begin());
		CHECK ( sOut == sLower );

		sOut.assign(sAll.size(), 'x');
		kMakeUpperASCII(sAll.begin(), sAll.end(), sOut.begin());
		CHECK ( sOut == sUpper );
	}

	SECTION("case of ASCII strings of all lengths")
	{
		KStringView sMixed { "aZ09 @[`{~Qq-Mm_Xx.Kk/Bb:Yy!" };

		KString sInput;
		KString sLower;
		KString sUpper;

		// from the empty string up to more than four blocks of 32 bytes
		for (std::size_t iSize = 0; iSize <= 150; ++iSize)
		{
			INFO ( iSize );

			CHECK ( kToLower(sInput)      == sLower );
			CHECK ( kToUpper(sInput)      == sUpper );
			CHECK ( kToLowerASCII(sInput) == sLower );
			CHECK ( kToUpperASCII(sInput) == sUpper );

			KString s = sInput;
			kMakeLower(s);
			CHECK ( s == sLower );

			s = sInput;
			kMakeUpper(s);
			CHECK ( s == sUpper );

			auto ch = sMixed[iSize % sMixed.size()];
			sInput += ch;
			sLower += KASCII::kToLower(ch);
			sUpper += KASCII::kToUpper(ch);
		}
	}

	SECTION("case of a long string with one non ASCII character")
	{
		// the character sits at each position of a string of several blocks
		for (std::size_t iPos = 0; iPos <= 70; ++iPos)
		{
			KString sInput(iPos, 'A');
			sInput += "Ä";
			sInput.append(70 - iPos, 'b');

			KString sLower(iPos, 'a');
			sLower += "ä";
			sLower.append(70 - iPos, 'b');

			KString sUpper(iPos, 'A');
			sUpper += "Ä";
			sUpper.append(70 - iPos, 'B');

			INFO ( iPos );

			CHECK ( kToLower(sInput) == sLower );
			CHECK ( kToUpper(sInput) == sUpper );

			// the ASCII functions leave the character as it is
			KString sLowerASCII(iPos, 'a');
			sLowerASCII += "Ä";
			sLowerASCII.append(70 - iPos, 'b');

			CHECK ( kToLowerASCII(sInput) == sLowerASCII );
			CHECK ( kToUpperASCII(sInput) == sUpper      );
		}
	}

	SECTION("kLeft")
	{
		KString s = "Hello World";
		CHECK ( kLeft(s, 5)  == "Hello" );
		CHECK ( kLeft(s, 0)  == "" );
		CHECK ( kLeft(s, 11) == "Hello World" );
		CHECK ( kLeft(s, 20) == "Hello World" );

		KString empty;
		CHECK ( kLeft(empty, 5) == "" );
	}

	SECTION("kMakeLeft")
	{
		KString s = "Hello World";
		kMakeLeft(s, 5);
		CHECK ( s == "Hello" );

		s = "Hello World";
		kMakeLeft(s, 0);
		CHECK ( s == "" );

		s = "Hello World";
		kMakeLeft(s, 20);
		CHECK ( s == "Hello World" );
	}

	SECTION("kMid")
	{
		KString s = "Hello World";
		CHECK ( kMid(s, 6)    == "World" );
		CHECK ( kMid(s, 0)    == "Hello World" );
		CHECK ( kMid(s, 11)   == "" );
		CHECK ( kMid(s, 20)   == "" );
		CHECK ( kMid(s, 6, 3) == "Wor" );
		CHECK ( kMid(s, 6, 0) == "" );
		CHECK ( kMid(s, 6, 100) == "World" );
		CHECK ( kMid(s, 0, 5) == "Hello" );
	}

	SECTION("kMakeMid")
	{
		KString s = "Hello World";
		kMakeMid(s, 6);
		CHECK ( s == "World" );

		s = "Hello World";
		kMakeMid(s, 6, 3);
		CHECK ( s == "Wor" );

		s = "Hello World";
		kMakeMid(s, 0);
		CHECK ( s == "Hello World" );

		s = "Hello World";
		kMakeMid(s, 20);
		CHECK ( s == "" );
	}

	SECTION("kRight")
	{
		KString s = "Hello World";
		CHECK ( kRight(s, 5)  == "World" );
		CHECK ( kRight(s, 0)  == "" );
		CHECK ( kRight(s, 11) == "Hello World" );
		CHECK ( kRight(s, 20) == "Hello World" );

		KString empty;
		CHECK ( kRight(empty, 5) == "" );
	}

	SECTION("kMakeRight")
	{
		KString s = "Hello World";
		kMakeRight(s, 5);
		CHECK ( s == "World" );

		s = "Hello World";
		kMakeRight(s, 0);
		CHECK ( s == "" );

		s = "Hello World";
		kMakeRight(s, 20);
		CHECK ( s == "Hello World" );
	}

	SECTION("kLeftUTF")
	{
		KString s = "Héllo Wörld";
		CHECK ( kLeftUTF(s, 5)  == "Héllo" );
		CHECK ( kLeftUTF(s, 0)  == "" );
		CHECK ( kLeftUTF(s, 100) == s );

		KString utf8 = "œꜿęϧ";
		CHECK ( kLeftUTF(utf8, 2) == "œꜿ" );
	}

	SECTION("kMakeLeftUTF")
	{
		KString s = "Héllo Wörld";
		kMakeLeftUTF(s, 5);
		CHECK ( s == "Héllo" );

		s = "œꜿęϧ";
		kMakeLeftUTF(s, 2);
		CHECK ( s == "œꜿ" );
	}

	SECTION("kMidUTF")
	{
		KString s = "Héllo Wörld";
		CHECK ( kMidUTF(s, 6)    == "Wörld" );
		CHECK ( kMidUTF(s, 6, 3) == "Wör" );
		CHECK ( kMidUTF(s, 0)    == s );
	}

	SECTION("kMakeMidUTF")
	{
		KString s = "Héllo Wörld";
		kMakeMidUTF(s, 6, 3);
		CHECK ( s == "Wör" );
	}

	SECTION("kRightUTF")
	{
		KString s = "Héllo Wörld";
		CHECK ( kRightUTF(s, 5) == "Wörld" );
		CHECK ( kRightUTF(s, 0) == "" );
		CHECK ( kRightUTF(s, 100) == s );
	}

	SECTION("kMakeRightUTF")
	{
		KString s = "Héllo Wörld";
		kMakeRightUTF(s, 5);
		CHECK ( s == "Wörld" );
	}

	SECTION("kAtUTF")
	{
		KString s = "Héllo";
		CHECK ( static_cast<uint32_t>(kAtUTF(s, 0).value()) == static_cast<uint32_t>('H') );
		CHECK ( static_cast<uint32_t>(kAtUTF(s, 1).value()) == static_cast<uint32_t>(0xE9) ); // é
		CHECK ( static_cast<uint32_t>(kAtUTF(s, 2).value()) == static_cast<uint32_t>('l') );
	}

	SECTION("kHasUTF8")
	{
		CHECK ( kHasUTF8(KString("hello")) == false );
		CHECK ( kHasUTF8(KString("héllo")) == true );
		CHECK ( kHasUTF8(KString(""))      == false );
		CHECK ( kHasUTF8(KString("œꜿę"))   == true );
	}

	SECTION("kSizeUTF")
	{
		CHECK ( kSizeUTF(KString("hello")) == 5 );
		CHECK ( kSizeUTF(KString("héllo")) == 5 );
		CHECK ( kSizeUTF(KString(""))      == 0 );
		CHECK ( kSizeUTF(KString("œꜿę"))   == 3 );
	}

	SECTION("kPadLeft")
	{
		KString s = "42";
		kPadLeft(s, 5, '0');
		CHECK ( s == "00042" );

		s = "hello";
		kPadLeft(s, 5, '0');
		CHECK ( s == "hello" );

		s = "hello";
		kPadLeft(s, 3, '0');
		CHECK ( s == "hello" );

		s = "";
		kPadLeft(s, 3, 'x');
		CHECK ( s == "xxx" );

		s = "ab";
		kPadLeft(s, 5);
		CHECK ( s == "   ab" );
	}

	SECTION("kPadRight")
	{
		KString s = "42";
		kPadRight(s, 5, '0');
		CHECK ( s == "42000" );

		s = "hello";
		kPadRight(s, 5, '0');
		CHECK ( s == "hello" );

		s = "hello";
		kPadRight(s, 3, '0');
		CHECK ( s == "hello" );

		s = "";
		kPadRight(s, 3, 'x');
		CHECK ( s == "xxx" );

		s = "ab";
		kPadRight(s, 5);
		CHECK ( s == "ab   " );
	}

	SECTION("kTrim with custom set")
	{
		KString s = "---hello---";
		kTrim(s, KFindSetOfChars("-"));
		CHECK ( s == "hello" );

		s = "xxhelloxx";
		kTrim(s, KFindSetOfChars("x"));
		CHECK ( s == "hello" );

		s = "hello";
		kTrim(s, KFindSetOfChars("x"));
		CHECK ( s == "hello" );

		s = "xxx";
		kTrim(s, KFindSetOfChars("x"));
		CHECK ( s == "" );
	}

	SECTION("kTrim with comparator")
	{
		KString s = "123hello456";
		kTrim(s, [](char ch){ return KASCII::kIsDigit(ch); });
		CHECK ( s == "hello" );
	}

	SECTION("kReplaceVariables")
	{
		KString s = "Hello ${NAME}, welcome to ${PLACE}!";
		std::map<KStringView, KStringView> vars = {
			{ "NAME", "World" },
			{ "PLACE", "Earth" }
		};
		auto n = kReplaceVariables(s, KStringView("${"), KStringView("}"), false, vars);
		CHECK ( s == "Hello World, welcome to Earth!" );
		CHECK ( n == 2 );

		s = "No variables here";
		n = kReplaceVariables(s, KStringView("${"), KStringView("}"), false, vars);
		CHECK ( s == "No variables here" );
		CHECK ( n == 0 );

		s = "${UNKNOWN}";
		n = kReplaceVariables(s, KStringView("${"), KStringView("}"), false, vars);
		CHECK ( s == "${UNKNOWN}" );
		CHECK ( n == 0 );

		s = "${NAME}${NAME}";
		n = kReplaceVariables(s, KStringView("${"), KStringView("}"), false, vars);
		CHECK ( s == "WorldWorld" );
		CHECK ( n == 2 );

		s = "test";
		n = kReplaceVariables(s, KStringView(""), KStringView("}"), false, vars);
		CHECK ( n == 0 );
	}

	SECTION("kIsBinary")
	{
		CHECK ( kIsBinary("hello world") == false );
		CHECK ( kIsBinary("") == false );
		CHECK ( kIsBinary(KStringView("\x80\x81\x82", 3)) == true );
		CHECK ( kIsBinary("héllo") == false );
	}

	SECTION("kFormString")
	{
		CHECK ( kFormString("1234567890") == "1,234,567,890" );
		CHECK ( kFormString("123")        == "123" );
		CHECK ( kFormString("12")         == "12" );
		CHECK ( kFormString("1234")       == "1,234" );
		CHECK ( kFormString("")           == "" );
		CHECK ( kFormString("1234567890", '-', 4) == "12-3456-7890" );
	}

	SECTION("kIsURL")
	{
		CHECK ( kIsURL("https://example.com") == true );
		CHECK ( kIsURL("http://example.com/path?q=1") == true );
		CHECK ( kIsURL("not a url") == false );
		CHECK ( kIsURL("") == false );
	}

	SECTION("kFromBase36")
	{
		CHECK ( kFromBase36('0') == 0 );
		CHECK ( kFromBase36('9') == 9 );
		CHECK ( kFromBase36('a') == 10 );
		CHECK ( kFromBase36('A') == 10 );
		CHECK ( kFromBase36('z') == 35 );
		CHECK ( kFromBase36('Z') == 35 );
		CHECK ( kFromBase36(' ') == 0xFF );
		CHECK ( kFromBase36('!') == 0xFF );
	}

	SECTION("kFromHexChar")
	{
		CHECK ( kFromHexChar('0') == 0 );
		CHECK ( kFromHexChar('9') == 9 );
		CHECK ( kFromHexChar('a') == 10 );
		CHECK ( kFromHexChar('A') == 10 );
		CHECK ( kFromHexChar('f') == 15 );
		CHECK ( kFromHexChar('F') == 15 );
		CHECK ( kFromHexChar('g') == 16 );
		CHECK ( kFromHexChar('x') > 15 );
	}

	SECTION("kFirstNonZero")
	{
		CHECK ( kFirstNonZero(0, 0, 42, 7) == 42 );
		CHECK ( kFirstNonZero(0, 0, 0)     == 0 );
		CHECK ( kFirstNonZero(1, 2, 3)     == 1 );
		CHECK ( kFirstNonZero(0, 5)        == 5 );
		CHECK ( kFirstNonZero(7)           == 7 );
	}

	SECTION("kUnsignedToString")
	{
		CHECK ( kUnsignedToString(0)        == "0" );
		CHECK ( kUnsignedToString(123)      == "123" );
		CHECK ( kUnsignedToString(255, 16)  == "ff" );
		CHECK ( kUnsignedToString(255, 16, false, true) == "FF" );
		CHECK ( kUnsignedToString(15, 16, true) == "0f" );
		CHECK ( kUnsignedToString(7, 2)     == "111" );
	}

	SECTION("kSignedToString")
	{
		CHECK ( kSignedToString(0)    == "0" );
		CHECK ( kSignedToString(123)  == "123" );
		CHECK ( kSignedToString(-123) == "-123" );
		CHECK ( kSignedToString(-1, 16) == "-1" );
	}

	SECTION("kIntToString")
	{
		CHECK ( kIntToString(42u)  == "42" );
		CHECK ( kIntToString(-42)  == "-42" );
		CHECK ( kIntToString(255u, 16) == "ff" );
		CHECK ( kIntToString(255u, 16, false, true) == "FF" );
	}

	SECTION("integers of all digit counts to string")
	{
		// the values around each power of ten
		uint64_t iPower { 1 };

		for (int iDigits = 1; iDigits <= 20; ++iDigits)
		{
			for (uint64_t iValue : { iPower - 1, iPower, iPower + 1, iPower + iPower / 3, iPower * 9 + iPower / 7 })
			{
				INFO ( iValue );

				CHECK ( kUnsignedToString(iValue)              == std::to_string(iValue) );
				CHECK ( kUnsignedToString<std::string>(iValue) == std::to_string(iValue) );
				CHECK ( KString::to_string(iValue)             == std::to_string(iValue) );

				auto iSigned = static_cast<int64_t>(iValue);

				CHECK ( kSignedToString(iSigned)               == std::to_string(iSigned) );
				CHECK ( kSignedToString(-iSigned)              == std::to_string(-iSigned) );
				CHECK ( KString::to_string(-iSigned)           == std::to_string(-iSigned) );
			}

			if (iDigits < 20)
			{
				iPower *= 10;
			}
		}

		CHECK ( kUnsignedToString(std::numeric_limits<uint64_t>::max()) == "18446744073709551615"  );
		CHECK ( kSignedToString(std::numeric_limits<int64_t>::max())    == "9223372036854775807"   );
		CHECK ( kSignedToString(std::numeric_limits<int64_t>::min())    == "-9223372036854775808"  );
		CHECK ( KString::to_string(std::numeric_limits<int64_t>::min()) == "-9223372036854775808"  );
		CHECK ( KString::to_string(static_cast<int8_t>(-128))           == "-128"                  );
		CHECK ( KString::to_string(static_cast<uint8_t>(255))           == "255"                   );

		// a string of wide characters
		CHECK ( kSignedToString<std::wstring>(-1234567)                 == L"-1234567"             );
		CHECK ( kUnsignedToString<std::wstring>(255, 16, true, true)    == L"FF"                   );
	}

	SECTION("integers to string in all bases")
	{
		std::array<uint64_t, 9> Values
		{{
			0, 1, 35, 36, 255, 65536, 123456789, 7021572290552076995u, std::numeric_limits<uint64_t>::max()
		}};

		for (uint16_t iBase = 2; iBase <= 36; ++iBase)
		{
			for (auto iValue : Values)
			{
				INFO ( iBase );
				INFO ( iValue );

				auto sLower = kUnsignedToString<std::string>(iValue, iBase);
				auto sUpper = kUnsignedToString<std::string>(iValue, iBase, false, true);

				// read back by the standard library
				CHECK ( std::stoull(sLower, nullptr, iBase) == iValue );
				CHECK ( std::stoull(sUpper, nullptr, iBase) == iValue );
				CHECK ( kToLowerASCII(sUpper)               == sLower );
				CHECK ( kToUpperASCII(sLower)               == sUpper );
				CHECK ( (sLower.size() == 1 || sLower.front() != '0') );

				// padded to an even count of digits
				auto sPadded = kUnsignedToString<std::string>(iValue, iBase, true);

				CHECK ( sPadded.size() % 2 == 0 );
				CHECK ( sPadded.size() - sLower.size() <= 1 );
				CHECK ( std::stoull(sPadded, nullptr, iBase) == iValue );
			}
		}

		// the longest results
		CHECK ( kUnsignedToString(std::numeric_limits<uint64_t>::max(), 2)
		        == "1111111111111111111111111111111111111111111111111111111111111111" );
		CHECK ( kSignedToString(std::numeric_limits<int64_t>::min(), 2)
		        == "-1000000000000000000000000000000000000000000000000000000000000000" );
		CHECK ( kSignedToString(-15, 16, true)        == "-0f"    );
		CHECK ( kSignedToString(-255, 16, true, true) == "-FF"    );
		CHECK ( kUnsignedToString(5, 10, true)        == "05"     );
		CHECK ( kUnsignedToString(0, 16, true)        == "00"     );
		CHECK ( KString::to_hexstring(0xabc)          == "0ABC"   );
		CHECK ( KString::to_hexstring(0xabc, false, false) == "abc" );

		// no result for a base out of range
		CHECK ( kUnsignedToString(42, 0)  == "" );
		CHECK ( kUnsignedToString(42, 1)  == "" );
		CHECK ( kUnsignedToString(42, 37) == "" );
	}

	SECTION("kEscapeChars")
	{
		CHECK ( kEscapeChars("hello", "'\"", '\\') == "hello" );
		CHECK ( kEscapeChars("he'lo", "'\"", '\\') == "he\\'lo" );
		CHECK ( kEscapeChars("he\"lo", "'\"", '\\') == "he\\\"lo" );
		CHECK ( kEscapeChars("", "'\"", '\\') == "" );
		CHECK ( kEscapeChars("abc", "b", '\0') == "abbc" );
	}

	SECTION("kEscapeForQuotedCommands")
	{
		CHECK ( kEscapeForQuotedCommands("hello") == "hello" );
		CHECK ( kEscapeForQuotedCommands("it's") == "it's" );
		CHECK ( kEscapeForQuotedCommands("say \"hi\"") == "say \\\"hi\\\"" );
		CHECK ( kEscapeForQuotedCommands("$(rm -rf /)") == "\\$(rm -rf /)" );
		CHECK ( kEscapeForQuotedCommands("back\\slash") == "back\\\\slash" );
		CHECK ( kEscapeForQuotedCommands("`uname`") == "\\`uname\\`" );
	}

	SECTION("kEscapeForCommands")
	{
		CHECK ( kEscapeForCommands("hello") == "hello" );
		CHECK ( kEscapeForCommands("it's") == "it\\'s" );
		CHECK ( kEscapeForCommands("say \"hi\"") == "say\\ \\\"hi\\\"" );
		CHECK ( kEscapeForCommands("$(rm -rf /)") == "\\$\\(rm\\ -rf\\ /\\)" );
		CHECK ( kEscapeForCommands("a|b&c;d") == "a\\|b\\&c\\;d" );
		CHECK ( kEscapeForCommands("file*.txt") == "file\\*.txt" );
		CHECK ( kEscapeForCommands("a b\tc") == "a\\ b\\\tc" );
	}

	SECTION("kEscapeForLogging")
	{
		CHECK ( kEscapeForLogging("hello") == "hello" );
		CHECK ( kEscapeForLogging("hello\nworld") == "hello\\nworld" );
		CHECK ( kEscapeForLogging("tab\there") == "tab\\there" );
		CHECK ( kEscapeForLogging("cr\rhere") == "cr\\rhere" );
		CHECK ( kEscapeForLogging("quote\"here") == "quote\\\"here" );
		CHECK ( kEscapeForLogging("back\\slash") == "back\\\\slash" );
		CHECK ( kEscapeForLogging("") == "" );
		CHECK ( kEscapeForLogging("bell\x07" "del\x7f") == "bell\\x07del\\x7f" );
		CHECK ( kEscapeForLogging(KStringView("nul\0here", 8)) == "nul\\x00here" );
		CHECK ( kEscapeForLogging("\b\v\f\x1f") == "\\x08\\v\\f\\x1f" );
		CHECK ( kEscapeForLogging("caf\xc3\xa9 \xe2\x82\xac") == "caf\xc3\xa9 \xe2\x82\xac" );
		// runs longer than one block of the SIMD search, with escapes at both ends
		CHECK ( kEscapeForLogging("\"a run of more than sixteen characters\tand a second run of more than sixteen\\")
		                      == "\\\"a run of more than sixteen characters\\tand a second run of more than sixteen\\\\" );
		KString sLog("prefix ");
		kEscapeForLogging(sLog, "\"appended\"");
		CHECK ( sLog == "prefix \\\"appended\\\"" );
	}

	SECTION("kUnescapeFromLogging")
	{
		{
			// An output with enough room is not moved: a caller may hold views into
			// what it appended before, as the parser of the HTTP log does.
			KString sOutput;
			sOutput.reserve(200);
			sOutput = "an earlier field";
			KStringView sEarlier(sOutput);

			kUnescapeFromLogging(sOutput, " and a \\\"later\\\" one");

			CHECK ( sOutput == "an earlier field and a \"later\" one" );
			CHECK ( sEarlier.data() == sOutput.data() );
			CHECK ( sEarlier == "an earlier field" );
		}

		CHECK ( kUnescapeFromLogging("hello") == "hello" );
		CHECK ( kUnescapeFromLogging("") == "" );
		CHECK ( kUnescapeFromLogging("hello\\nworld") == "hello\nworld" );
		CHECK ( kUnescapeFromLogging("\\r\\n\\t\\v\\f") == "\r\n\t\v\f" );
		CHECK ( kUnescapeFromLogging("quote\\\"here back\\\\slash") == "quote\"here back\\slash" );
		CHECK ( kUnescapeFromLogging("nul\\x00here") == KStringView("nul\0here", 8) );
		CHECK ( kUnescapeFromLogging("\\x7F\\x7f\\x1b") == "\x7f\x7f\x1b" );
		// any other escaped character stands for itself
		CHECK ( kUnescapeFromLogging("\\a\\'") == "a'" );
		// an incomplete hex escape and a trailing backslash stay
		CHECK ( kUnescapeFromLogging("\\xg1 \\x1") == "\\xg1 \\x1" );
		CHECK ( kUnescapeFromLogging("end\\") == "end\\" );
		KString sOutput("prefix ");
		kUnescapeFromLogging(sOutput, "\\\"appended\\\"");
		CHECK ( sOutput == "prefix \"appended\"" );

		// the round trip gives the original for every single byte
		for (int i = 0; i < 256; ++i)
		{
			auto ch = static_cast<char>(i);
			KString sOriginal("a");
			sOriginal += ch;
			sOriginal += "b";
			CHECK ( kUnescapeFromLogging(kEscapeForLogging(sOriginal)) == sOriginal );
		}

		KStringView sMixed("\"GET /path?a=b\\c HTTP/1.1\"\r\n\tcaf\xc3\xa9\x00\x7f end\\", 41);
		CHECK ( kUnescapeFromLogging(kEscapeForLogging(sMixed)) == sMixed );
	}

	SECTION("kResizeUninitialized")
	{
		// -- KString overload --

		// grow: size changes, existing content preserved
		KString s = "hello";
		kResizeUninitialized(s, 10);
		CHECK ( s.size() == 10 );
		CHECK ( s.substr(0, 5) == "hello" );

		// shrink: size changes, remaining content preserved
		kResizeUninitialized(s, 3);
		CHECK ( s.size() == 3 );
		CHECK ( s == "hel" );

		// same size: no-op
		kResizeUninitialized(s, 3);
		CHECK ( s.size() == 3 );
		CHECK ( s == "hel" );

		// from empty
		KString sEmpty;
		kResizeUninitialized(sEmpty, 100);
		CHECK ( sEmpty.size() == 100 );

		// to empty
		kResizeUninitialized(sEmpty, 0);
		CHECK ( sEmpty.size() == 0 );
		CHECK ( sEmpty.empty() );

		// large resize (well beyond SSO threshold of 23)
		KString sLarge = "prefix";
		kResizeUninitialized(sLarge, 1024);
		CHECK ( sLarge.size() == 1024 );
		CHECK ( sLarge.substr(0, 6) == "prefix" );

		// -- std::string overload --

		// grow: size changes, existing content preserved
		std::string ss = "hello";
		kResizeUninitialized(ss, 10);
		CHECK ( ss.size() == 10 );
		CHECK ( ss.substr(0, 5) == "hello" );

		// shrink
		kResizeUninitialized(ss, 2);
		CHECK ( ss.size() == 2 );
		CHECK ( ss == "he" );

		// to empty
		kResizeUninitialized(ss, 0);
		CHECK ( ss.size() == 0 );

		// from empty
		kResizeUninitialized(ss, 50);
		CHECK ( ss.size() == 50 );

		// large resize (beyond SSO)
		std::string ssLarge = "prefix";
		kResizeUninitialized(ssLarge, 1024);
		CHECK ( ssLarge.size() == 1024 );
		CHECK ( ssLarge.substr(0, 6) == "prefix" );

		// -- KString::resize_uninitialized member --

		KString sMember = "world";
		sMember.resize_uninitialized(20);
		CHECK ( sMember.size() == 20 );
		CHECK ( sMember.substr(0, 5) == "world" );

		sMember.resize_uninitialized(2);
		CHECK ( sMember.size() == 2 );
		CHECK ( sMember == "wo" );
	}

	SECTION("constexpr kToInt")
	{
		// compile-time integer parsing via KStringView (constexpr since C++14)
		static_assert(kToInt<int>(KStringView("42")) == 42);
		static_assert(kToInt<int>(KStringView("-17")) == -17);
		static_assert(kToInt<int>(KStringView("FF"), 16) == 255);
		static_assert(kToInt<unsigned>(KStringView("101"), 2) == 5);
	}

	SECTION("kCurlyToStraight")
	{
		CHECK ( kCurlyToStraight("hello") == "hello" );
		CHECK ( kCurlyToStraight("") == "" );
		// left single quote U+2018 -> '
		CHECK ( kCurlyToStraight("\xe2\x80\x98test\xe2\x80\x99") == "'test'" );
		// left double quote U+201C -> "
		CHECK ( kCurlyToStraight("\xe2\x80\x9ctest\xe2\x80\x9d") == "\"test\"" );
		// tilde U+223C -> ~
		CHECK ( kCurlyToStraight("\xe2\x88\xbc") == "~" );
		// non-breaking space U+00A0 -> space
		CHECK ( kCurlyToStraight("\xc2\xa0") == " " );
		// hyphen U+2010 -> -
		CHECK ( kCurlyToStraight("\xe2\x80\x90") == "-" );
	}

	SECTION("kWriteUTF8BOM stringview")
	{
		auto bom = kWriteUTF8BOM();
		CHECK ( bom.size() == 3 );
		CHECK ( static_cast<uint8_t>(bom[0]) == 0xef );
		CHECK ( static_cast<uint8_t>(bom[1]) == 0xbb );
		CHECK ( static_cast<uint8_t>(bom[2]) == 0xbf );
	}

	SECTION("kSafeZeroize string")
	{
		KString str { "sensitive data here" };
		auto iSize = str.size();
		kSafeZeroize(str);
		CHECK ( str.size() == iSize );
		bool allZero = true;
		for (auto ch : str)
		{
			if (ch != '\0') allZero = false;
		}
		CHECK ( allZero );
	}

	SECTION("kFromBinarySize")
	{
		// empty
		CHECK ( kFromBinarySize("")  == 0 );
		// plain numbers
		CHECK ( kFromBinarySize("0") == 0 );
		CHECK ( kFromBinarySize("1") == 1 );
		CHECK ( kFromBinarySize("65536") == 65536 );
		// B suffix
		CHECK ( kFromBinarySize("100B") == 100 );
		CHECK ( kFromBinarySize("100b") == 100 );
		// K suffix
		CHECK ( kFromBinarySize("1K")  == 1024 );
		CHECK ( kFromBinarySize("1k")  == 1024 );
		CHECK ( kFromBinarySize("10K") == 10240 );
		// M suffix
		CHECK ( kFromBinarySize("1M")   == 1024ULL * 1024 );
		CHECK ( kFromBinarySize("1m")   == 1024ULL * 1024 );
		CHECK ( kFromBinarySize("256M") == 256ULL * 1024 * 1024 );
		// G suffix
		CHECK ( kFromBinarySize("1G")  == 1024ULL * 1024 * 1024 );
		CHECK ( kFromBinarySize("1g")  == 1024ULL * 1024 * 1024 );
		CHECK ( kFromBinarySize("2G")  == 2ULL * 1024 * 1024 * 1024 );
		// T suffix
		CHECK ( kFromBinarySize("1T")  == 1024ULL * 1024 * 1024 * 1024 );
		CHECK ( kFromBinarySize("1t")  == 1024ULL * 1024 * 1024 * 1024 );
		// P suffix
		CHECK ( kFromBinarySize("1P")  == 1024ULL * 1024 * 1024 * 1024 * 1024 );
		// E suffix
		CHECK ( kFromBinarySize("1E")  == 1024ULL * 1024 * 1024 * 1024 * 1024 * 1024 );
		// SI mode (divisor = 1000)
		CHECK ( kFromBinarySize("1K", 1000) == 1000 );
		CHECK ( kFromBinarySize("1M", 1000) == 1000000 );
		CHECK ( kFromBinarySize("1G", 1000) == 1000000000 );
		// unknown suffix throws
		CHECK_THROWS_AS ( kFromBinarySize("10x"), const KException& );
		CHECK_THROWS_AS ( kFromBinarySize("5Z"), const KException& );
	}

	SECTION("kStripComments - Cpp")
	{
		// basic line comment
		CHECK ( kStripComments("a // comment\nb") == "a \nb" );

		// line comment at start of line — entire line removed
		CHECK ( kStripComments("a\n// comment\nb") == "a\nb" );

		// line comment with leading whitespace — entire line removed
		CHECK ( kStripComments("a\n   // comment\nb") == "a\nb" );

		// line comment as only content (no trailing newline)
		CHECK ( kStripComments("// comment") == "" );

		// line comment as only content on first line
		CHECK ( kStripComments("// comment\nnext") == "next" );

		// block comment on single line
		CHECK ( kStripComments("a /* block */ b") == "a  b" );

		// block comment as only content — entire line removed
		CHECK ( kStripComments("/* only block */\nb") == "b" );

		// block comment with leading whitespace — entire line removed
		CHECK ( kStripComments("   /* only block */\nb") == "b" );

		// block comment spanning multiple lines — all spanned lines removed
		CHECK ( kStripComments("a\n/* multi\nline\n*/\nb") == "a\nb" );

		// block comment spanning multiple lines with content before on first line
		CHECK ( kStripComments("a /* multi\nline */ b\nc") == "a \n b\nc" );

		// comment inside a double-quoted string — preserved verbatim
		CHECK ( kStripComments("\"// not a comment\"") == "\"// not a comment\"" );

		// comment inside single-quoted string — preserved verbatim
		CHECK ( kStripComments("'/* not a comment */'") == "'/* not a comment */'" );

		// comment inside backtick string — preserved verbatim
		CHECK ( kStripComments("`// not a comment`") == "`// not a comment`" );

		// escaped quote inside string does not end it prematurely
		CHECK ( kStripComments("\"a\\\"// still in string\"") == "\"a\\\"// still in string\"" );

		// unterminated block comment — consumed until end, no output
		CHECK ( kStripComments("x\n/* unterminated") == "x" );

		// slash alone (not a comment) — passed through
		CHECK ( kStripComments("a/b") == "a/b" );

		// empty input
		CHECK ( kStripComments("") == "" );

		// no comments at all
		CHECK ( kStripComments("hello\nworld") == "hello\nworld" );

		// multiple consecutive comment-only lines
		CHECK ( kStripComments("a\n// c1\n// c2\nb") == "a\nb" );

		// trailing content after comment removal — no trailing newline added
		CHECK ( kStripComments("a\n// comment") == "a" );

		// whitespace-only lines are reduced to a blank line (whitespace stripped, line kept)
		CHECK ( kStripComments("a\n   \nb") == "a\n\nb" );

		// empty lines (just \n) are kept as blank lines
		CHECK ( kStripComments("a\n\nb") == "a\n\nb" );

		// multiple whitespace-only lines each become one blank line
		CHECK ( kStripComments("a\n   \n\t\nb") == "a\n\n\nb" );
	}

	SECTION("kStripComments - Cpp bReduceWhitespace")
	{
		// leading whitespace removed
		CHECK ( kStripComments("   a", CommentStyle::Cpp, true) == "a" );

		// comment-only line with leading ws — removed
		CHECK ( kStripComments("a\n   // comment\nb", CommentStyle::Cpp, true) == "a\nb" );

		// whitespace-only line — removed when bReduceWhitespace
		CHECK ( kStripComments("a\n   \nb", CommentStyle::Cpp, true) == "a\nb" );

		// empty line — also removed when bReduceWhitespace
		CHECK ( kStripComments("a\n\nb", CommentStyle::Cpp, true) == "a\nb" );

		// inline trailing whitespace after comment removal preserved
		// (only leading ws is stripped in bReduceWhitespace mode)
		CHECK ( kStripComments("  a  // comment\n  b  ", CommentStyle::Cpp, true) == "a  \nb  " );
	}

	SECTION("kStripComments - HTML")
	{
		// basic HTML comment — single line
		CHECK ( kStripComments("a <!-- comment --> b", CommentStyle::HTML) == "a  b" );

		// HTML comment as only content — entire line removed
		CHECK ( kStripComments("<!-- comment -->\nb", CommentStyle::HTML) == "b" );

		// HTML comment with leading whitespace — entire line removed
		CHECK ( kStripComments("  <!-- comment -->\nb", CommentStyle::HTML) == "b" );

		// multi-line HTML comment — all spanned lines removed
		CHECK ( kStripComments("a\n<!-- multi\nline -->\nb", CommentStyle::HTML) == "a\nb" );

		// DOCTYPE and similar <!X constructs — NOT treated as comments (only <!-- is)
		CHECK ( kStripComments("<!DOCTYPE html>\nb", CommentStyle::HTML) == "<!DOCTYPE html>\nb" );

		// <! without -- — not a comment
		CHECK ( kStripComments("<!\nb", CommentStyle::HTML) == "<!\nb" );

		// <!-- without closing --> — consumed to end
		CHECK ( kStripComments("a\n<!-- unterminated", CommentStyle::HTML) == "a" );

		// C++ comments not stripped when only HTML requested
		CHECK ( kStripComments("a // not stripped\nb", CommentStyle::HTML) == "a // not stripped\nb" );
	}

	SECTION("kStripComments - quotes cross-contamination")
	{
		// single quote inside double-quoted string — does not open a new string
		CHECK ( kStripComments("\"it's fine\" // comment") == "\"it's fine\" " );

		// double quote inside single-quoted string — does not open a new string
		// input:  'say "hello"' // comment
		// output: 'say "hello"'<space>
		CHECK ( kStripComments(R"('say "hello"' // comment)") == R"('say "hello"' )" );

		// comment sequence inside double-quoted string — not stripped
		CHECK ( kStripComments("\"a // b\" c") == "\"a // b\" c" );

		// comment sequence inside single-quoted string — not stripped
		CHECK ( kStripComments("'a // b' c") == "'a // b' c" );

		// block comment sequence inside double-quoted string — not stripped
		CHECK ( kStripComments("\"a /* b */ c\"") == "\"a /* b */ c\"" );

		// double quote after real comment — ignored (comment already consumes it)
		CHECK ( kStripComments("code // \"not a string\"") == "code " );

		// two adjacent strings — both preserved
		CHECK ( kStripComments("\"ab\"'cd'") == "\"ab\"'cd'" );

		// backtick string containing single and double quotes — preserved
		CHECK ( kStripComments("`it's a \"test\"` // comment") == "`it's a \"test\"` " );
	}

	SECTION("kStripComments - Shell")
	{
		// basic shell comment
		CHECK ( kStripComments("a # comment\nb", CommentStyle::Shell) == "a \nb" );

		// shell comment as only content — entire line removed
		CHECK ( kStripComments("# comment\nb", CommentStyle::Shell) == "b" );

		// shell comment with leading whitespace — entire line removed
		CHECK ( kStripComments("  # comment\nb", CommentStyle::Shell) == "b" );

		// # inside double-quoted string — preserved
		CHECK ( kStripComments("\"# not a comment\"", CommentStyle::Shell) == "\"# not a comment\"" );

		// # inside single-quoted string — preserved
		CHECK ( kStripComments("'# not a comment'", CommentStyle::Shell) == "'# not a comment'" );

		// C++ comments not stripped when only Shell requested
		CHECK ( kStripComments("a // not stripped\nb", CommentStyle::Shell) == "a // not stripped\nb" );
	}

	SECTION("kStripComments - SQL")
	{
		// basic SQL line comment
		CHECK ( kStripComments("SELECT 1 -- comment\nFROM t", CommentStyle::SQL) == "SELECT 1 \nFROM t" );

		// SQL comment as only content — entire line removed
		CHECK ( kStripComments("-- comment\nSELECT 1", CommentStyle::SQL) == "SELECT 1" );

		// SQL comment with leading whitespace — entire line removed
		CHECK ( kStripComments("  -- comment\nSELECT 1", CommentStyle::SQL) == "SELECT 1" );

		// single dash — NOT a comment
		CHECK ( kStripComments("a-b", CommentStyle::SQL) == "a-b" );

		// C++ comments not stripped when only SQL requested
		CHECK ( kStripComments("a // not stripped", CommentStyle::SQL) == "a // not stripped" );
	}

	SECTION("kStripComments - combined styles")
	{
		auto const style = CommentStyle::Cpp | CommentStyle::HTML;

		// C++ comment stripped
		CHECK ( kStripComments("a // cpp\nb", style) == "a \nb" );

		// HTML comment stripped
		CHECK ( kStripComments("a <!-- html --> b", style) == "a  b" );

		// both on different lines
		CHECK ( kStripComments("// cpp\n<!-- html -->\ncode", style) == "code" );

		// CommentStyle::All strips everything
		CHECK ( kStripComments("a // cpp\nb # shell\nc -- sql\nd <!-- html --> e",
		                       CommentStyle::All) == "a \nb \nc \nd  e" );

		// CommentStyle::None strips nothing
		CHECK ( kStripComments("a // cpp\nb # shell", CommentStyle::None) == "a // cpp\nb # shell" );
	}
}

TEST_CASE("kColumnWidth")
{
	SECTION("kColumnWidth")
	{
		CHECK ( kColumnWidth(""        ) == 0 );
		CHECK ( kColumnWidth("Anna"    ) == 4 );
		CHECK ( kColumnWidth("Köln"    ) == 4 );
		CHECK ( kColumnWidth("李"      ) == 2 );
		CHECK ( kColumnWidth("北京"    ) == 4 );
		CHECK ( kColumnWidth("a\tb"    ) == 2 );  // control characters take no column
		CHECK ( kColumnWidth("e\xCC\x81") == 1 );  // e + combining acute accent
		CHECK ( kColumnWidth("ＡＢ"    ) == 4 );  // fullwidth letters
	}

	SECTION("kLeftColumns")
	{
		CHECK ( kLeftColumns("Köln"    , 2) == "Kö"     );
		CHECK ( kLeftColumns("北京"    , 4) == "北京"   );
		CHECK ( kLeftColumns("北京"    , 3) == "北"     );  // the second character does not fit
		CHECK ( kLeftColumns("北京"    , 1) == ""       );
		CHECK ( kLeftColumns("北京"    , 0) == ""       );
		CHECK ( kLeftColumns("e\xCC\x81x", 1) == "e\xCC\x81" );  // the combining mark stays with its base
		CHECK ( kLeftColumns("abc"     , 9) == "abc"    );
	}

	SECTION("codepoint overload")
	{
		// integral types go to the codepoint version, strings to the string version
		CHECK ( kColumnWidth('a'      ) == 1 );
		CHECK ( kColumnWidth(U'李'    ) == 2 );
		CHECK ( kColumnWidth(0x1F600  ) == 2 );
		CHECK ( kColumnWidth("李"     ) == 2 );
		CHECK ( kColumnWidth("ab"     ) == 2 );
	}

	SECTION("string members")
	{
		KStringView  sv("北京x");
		KStringViewZ svz("北京x");
		KString      s("北京x");

		CHECK ( sv .ColumnWidth()   == 5    );
		CHECK ( svz.ColumnWidth()   == 5    );
		CHECK ( s  .ColumnWidth()   == 5    );
		CHECK ( sv .LeftColumns(3)  == "北" );
		CHECK ( svz.LeftColumns(4)  == "北京" );
		CHECK ( s  .LeftColumns(5)  == "北京x" );
		CHECK ( KString("北京x").LeftColumns(3) == "北" );
	}
}

namespace {

// sets the global locale of a German user for the lifetime of the object, if
// it is installed, and restores the previous C and C++ locales afterwards
class GermanLocale
{
public:

	GermanLocale()
	: m_OldLocale(std::locale())
	, m_sOldCLocale(std::setlocale(LC_ALL, nullptr))
	{
		try
		{
			std::locale::global(std::locale("de_DE.UTF-8"));
			m_bIsSet = true;
		}
		catch (const std::exception&)
		{
		}
	}

	~GermanLocale()
	{
		std::locale::global(m_OldLocale);
		std::setlocale(LC_ALL, m_sOldCLocale.c_str());
	}

	bool IsSet() const { return m_bIsSet; }

private:

	std::locale m_OldLocale;
	std::string m_sOldCLocale;
	bool        m_bIsSet { false };

}; // GermanLocale

} // end of anonymous namespace

TEST_CASE("kToDouble")
{
	SECTION("numbers")
	{
		CHECK ( kToDouble("0.5")      == 0.5    );
		CHECK ( kToDouble(" \t1.5")   == 1.5    );
		CHECK ( kToDouble("+2.5")     == 2.5    );
		CHECK ( kToDouble("-3.5e2")   == -350.0 );
		CHECK ( kToDouble(".5")       == 0.5    );
		CHECK ( kToFloat ("0.25")     == 0.25f  );
		CHECK ( std::isinf(kToDouble("1e999"    )) );
		CHECK ( std::isinf(kToDouble("-Infinity")) );
		CHECK ( std::isnan(kToDouble("nan"      )) );
	}

	SECTION("the end of the number")
	{
		std::size_t iPos { 99 };

		CHECK ( kToDouble("1.5 apples", '.', &iPos) == 1.5 );
		CHECK ( iPos == 3 );
		CHECK ( kToDouble("  2"       , '.', &iPos) == 2.0 );
		CHECK ( iPos == 3 );
		CHECK ( kToDouble("apples"    , '.', &iPos) == 0.0 );
		CHECK ( iPos == 0 );
		CHECK ( kToDouble("   "       , '.', &iPos) == 0.0 );
		CHECK ( iPos == 0 );
		CHECK ( kToDouble(""          , '.', &iPos) == 0.0 );
		CHECK ( iPos == 0 );

		// a view without a terminating NUL
		KStringView sDigits("3.25999");
		CHECK ( kToDouble(sDigits.substr(0, 4)) == 3.25 );
		CHECK ( sDigits.substr(0, 4).Double()   == 3.25 );
	}

	SECTION("another decimal separator")
	{
		std::size_t iPos { 99 };

		CHECK ( kToDouble("12,75"   , ',')        == 12.75 );
		CHECK ( kToFloat ("-0,5e1"  , ',')        == -5.0f );
		CHECK ( kToDouble("0.5"     , ',', &iPos) == 0.0   );
		CHECK ( iPos == 1 );
		CHECK ( kToDouble("1.234,56", ',', &iPos) == 1.0   );
		CHECK ( iPos == 1 );
		CHECK ( KString    ("3,25").Double(',')   == 3.25  );
		CHECK ( KStringView("3,25").Float(',')    == 3.25f );
		CHECK ( KStringView("3,25").Double()      == 3.0   );
	}

	SECTION("independent of the locale")
	{
		GermanLocale Locale;

		if (Locale.IsSet())
		{
			// this locale has a decimal comma - the conversions still read a '.'
			CHECK ( kToDouble("0.5")                 == 0.5  );
			CHECK ( kToDouble("0,5")                 == 0.0  );
			CHECK ( KString("0.5").Double()          == 0.5  );
			CHECK ( KStringView("0.5").Float()       == 0.5f );
			CHECK ( kFromString<double>("0.5")       == 0.5  );
			CHECK ( KString::to_string(0.5).Double() == 0.5  );
		}
	}
}
