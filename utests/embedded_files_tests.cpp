#include "catch.hpp"

#include <dekaf2/core/strings/kstring.h>
#include <dekaf2/core/strings/kstringview.h>
#include <dekaf2/core/format/kformat.h>
#include <dekaf2/io/readwrite/kreader.h>
// the files in utests/strings/, embedded by dekaf2_embed_files() in the CMake file
#include <utest_files.h>
#include <utest_files_de.h>

using namespace dekaf2;

TEST_CASE("dekaf2_embed_files")
{
	SECTION("all files of a directory")
	{
		// two files in utests/strings/, sorted by name
		CHECK ( sizeof(utest_files::kEmbeddedFiles) / sizeof(utest_files::kEmbeddedFiles[0]) == 2 );
		CHECK ( utest_files::kEmbeddedFiles[0].sName == "de-DE.json" );
		CHECK ( utest_files::kEmbeddedFiles[1].sName == "en.json"    );
	}

	SECTION("content")
	{
		// byte for byte the content of the file
		for (const auto& File : utest_files::kEmbeddedFiles)
		{
			KString sFile;
			KInFile(kFormat("{}/strings/{}", DEKAF2_UTEST_SOURCE_DIR, File.sName)).ReadRemaining(sFile);
			CHECK ( sFile.empty() == false );
			CHECK ( File.sContent == sFile );
		}
	}

	SECTION("lookup by name")
	{
		CHECK ( utest_files::GetEmbeddedFile("de-DE.json") == utest_files::kEmbeddedFiles[0].sContent );
		CHECK ( utest_files::GetEmbeddedFile("en.json"   ) == utest_files::kEmbeddedFiles[1].sContent );
		CHECK ( utest_files::GetEmbeddedFile("en.json"   ) != utest_files::kEmbeddedFiles[0].sContent );
		// the name is the whole file name
		CHECK ( utest_files::GetEmbeddedFile("en"        ).empty() == true );
		CHECK ( utest_files::GetEmbeddedFile("fr.json"   ).empty() == true );
		CHECK ( utest_files::GetEmbeddedFile(""          ).empty() == true );
	}

	SECTION("files of a pattern")
	{
		CHECK ( sizeof(utest_files_de::kEmbeddedFiles) / sizeof(utest_files_de::kEmbeddedFiles[0]) == 1 );
		CHECK ( utest_files_de::kEmbeddedFiles[0].sName == "de-DE.json" );
		CHECK ( utest_files_de::GetEmbeddedFile("de-DE.json") == utest_files::GetEmbeddedFile("de-DE.json") );
		CHECK ( utest_files_de::GetEmbeddedFile("en.json"   ).empty() == true );
	}
}
