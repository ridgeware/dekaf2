#include "catch.hpp"

#include <dekaf2/data/json/kjsonschema.h>
#include <dekaf2/data/json/kjson.h>
#include <dekaf2/system/filesystem/kfilesystem.h>
#include <dekaf2/system/os/ksystem.h>
#include <dekaf2/core/strings/kstring.h>
#include <dekaf2/core/strings/kstringview.h>
#include <algorithm>

using namespace dekaf2;

// Runs the validation tests of the JSON-Schema-Test-Suite through KJSONSchema. The
// suite is not part of dekaf2:
//
//   git clone https://github.com/json-schema-org/JSON-Schema-Test-Suite.git
//
// Environment:
//
//   DEKAF2_JSON_SCHEMA_SUITE_DIR - the directory of the checkout
//
// The test skips itself without it. It was last run with commit e2a68a1 (2026-11-17)
// of the suite.
//
// Run are the test cases for draft 2020-12 in validation/tests and in its directory
// optional. Left out are:
//
// - the test cases with external schemas, as KJSONSchema follows no reference to
//   another document
// - the test cases for a format other than date-time that expect the format to be
//   checked, and those for date-time that expect it not to be checked
// - the optional files that IsLeftOut() lists
//
// A schema that KJSONSchema turns down has to be turned down for something that
// KJSONSchema does not support.

namespace {

//-----------------------------------------------------------------------------
// the rule of the suite that tells whether a test case applies to a release, here
// to draft 2020-12
bool IsCompatible(KStringView sCompatibility)
//-----------------------------------------------------------------------------
{
	static constexpr int iRelease = 2020;

	bool bCompatible = true;

	while (!sCompatibility.empty())
	{
		auto iEnd        = sCompatibility.find(',');
		auto sConstraint = sCompatibility.substr(0, iEnd);

		sCompatibility.remove_prefix(iEnd == KStringView::npos ? sCompatibility.size() : iEnd + 1);

		int iOther;

		if (sConstraint.starts_with("<="))
		{
			iOther      = sConstraint.substr(2).Int32();
			bCompatible = iRelease <= iOther;
		}
		else if (sConstraint.starts_with('='))
		{
			iOther      = sConstraint.substr(1).Int32();
			bCompatible = iRelease == iOther;
		}
		else
		{
			iOther      = sConstraint.Int32();
			bCompatible = iRelease >= iOther;
		}

		// the constraints are ordered, the first one that reaches the release decides
		if (iRelease <= iOther)
		{
			break;
		}
	}

	return bCompatible;
}

//-----------------------------------------------------------------------------
// the tags name a behaviour that a test case needs: that a format is checked, or
// that it is not checked. KJSONSchema checks date-time and no other format.
bool HasNeededBehaviour(const KJSON& jGroup)
//-----------------------------------------------------------------------------
{
	bool bChecked = jGroup("schema")("format").String() == "date-time";

	for (const auto& jTag : jGroup("tags"))
	{
		const auto& sTag = jTag.String();

		if (sTag == "format-assertion")
		{
			if (!bChecked)
			{
				return false;
			}
		}
		else if (sTag == "format-annotation")
		{
			if (bChecked)
			{
				return false;
			}
		}
		else
		{
			// a behaviour this test does not know
			return false;
		}
	}

	return true;
}

//-----------------------------------------------------------------------------
// the optional files that are not run
bool IsLeftOut(KStringView sFilename)
//-----------------------------------------------------------------------------
{
	// integers that do not fit into 64 bits, and decimals with more digits than a
	// double holds
	if (sFilename == "bignum.json")
	{
		return true;
	}

	// dependencies as a keyword that still works in draft 2020-12: for KJSONSchema
	// it is an error of the schema
	if (sFilename == "dependencies-compatibility.json")
	{
		return true;
	}

	return false;
}

//-----------------------------------------------------------------------------
// runs the test cases of one file, returns the count of tests that were run
std::size_t RunFile(const KString& sPath)
//-----------------------------------------------------------------------------
{
	std::size_t iTests { 0 };
	KString     sContent;
	KString     sError;
	KJSON       jFile;

	INFO ( sPath );

	REQUIRE ( kReadFile(sPath, sContent, false) );
	REQUIRE ( kjson::Parse(jFile, sContent, sError) );

	for (const auto& jGroup : jFile("tests"))
	{
		if (!IsCompatible(jGroup("compatibility").String()))
		{
			continue;
		}

		if (jGroup("externalSchemas").Exists() || !HasNeededBehaviour(jGroup))
		{
			continue;
		}

		INFO ( jGroup("description").String() );

		KJSONSchema Schema(jGroup("schema"));

		if (!Schema.Good())
		{
			const auto& Errors = Schema.GetErrors();

			INFO ( Errors.front().sPointer << ": " << Errors.front().sMessage );

			CHECK ( std::any_of(Errors.begin(), Errors.end(), [](const KJSONSchema::Finding& Error)
			{
				return Error.sMessage.contains("not supported");
			}) );

			continue;
		}

		for (const auto& jTest : jGroup("tests"))
		{
			const auto& jData = jTest("data");
			auto bExpected    = jTest("valid").Bool();
			auto bMatches     = Schema.Matches(jData);
			auto Found        = Schema.Validate(jData);

			INFO ( jTest("description").String() );
			INFO ( (Found.empty() ? KString("no finding") : Found.front().sPointer + ": " + Found.front().sMessage) );

			CHECK ( bMatches      == bExpected );
			CHECK ( Found.empty() == bMatches  );

			++iTests;
		}
	}

	return iTests;
}

//-----------------------------------------------------------------------------
// runs the files of one directory, returns the count of tests that were run
std::size_t RunDirectory(const KString& sDirectory, bool bOptional)
//-----------------------------------------------------------------------------
{
	std::size_t iTests { 0 };

	KDirectory Files(sDirectory, KFileType::FILE);
	Files.WildCardMatch("*.json");
	Files.Sort();

	for (const auto& File : Files)
	{
		if (bOptional && IsLeftOut(File.Filename()))
		{
			continue;
		}

		iTests += RunFile(File.Path());
	}

	return iTests;
}

} // end of anonymous namespace

TEST_CASE("KJSONSchema_Suite")
{
	KString sDirectory = kGetEnv("DEKAF2_JSON_SCHEMA_SUITE_DIR");

	if (sDirectory.empty())
	{
		WARN("no JSON-Schema-Test-Suite: set DEKAF2_JSON_SCHEMA_SUITE_DIR to the directory of a checkout");
		return;
	}

	sDirectory += "/validation/tests";

	auto iTests = RunDirectory(sDirectory, false);

	INFO ( sDirectory );

	// a directory that is not the suite must not pass
	CHECK ( iTests > 0 );

	if (iTests > 0)
	{
		CHECK ( RunDirectory(sDirectory + "/optional", true) > 0 );
	}
}
