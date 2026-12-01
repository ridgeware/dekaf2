#include "catch.hpp"

#include <dekaf2/system/filesystem/kfilesystem.h>
#include <dekaf2/system/os/ksystem.h>
#include <dekaf2/io/readwrite/kreader.h>
#include <dekaf2/io/readwrite/kwriter.h>
#include <dekaf2/io/streams/kstream.h>
#include <vector>
#include <fstream>
#include <thread>
#include <atomic>
#include <chrono>
#ifndef DEKAF2_IS_WINDOWS
	#include <unistd.h>    // link()
#endif
#if DEKAF2_IS_MACOS
	#include <sys/xattr.h>
#endif


using namespace dekaf2;

// make this a global, as otherwise the different test sections would create
// and remove the temp dir again and again, but we want persistence for the tests
namespace {
KTempDir TempDir;
}

TEST_CASE("KFilesystem")
{
	KString sDirectory = TempDir.Name();
	sDirectory += "/test/depth/three";

	KString sDirectorySlash = sDirectory;
	sDirectorySlash += kDirSep;

	KString sFile = sDirectory;
	sFile += kDirSep;
	sFile += "KFilesystem.test";

	KString sOut {
		"line 1\n"
		"line 2\n"
		"line 3\n"
		"line 4\n"
		"line 5\n"
		"line 6\n"
		"line 7\n"
		"line 8\n"
		"line 9\n"
	};

	SECTION("create existing dir")
	{
		CHECK ( kDirExists(TempDir.Name()) == true );
		CHECK ( kCreateDir(TempDir.Name()) == true );
	}

	SECTION("create nested dir")
	{
		kCreateDir(sDirectory);
		CHECK ( kDirExists(sDirectory) == true );
	}

 	SECTION("openmode")
	{
		{
			KOutFile fWriter(sFile, std::ios_base::trunc);
			CHECK( fWriter.is_open() == true );

			if (fWriter.is_open())
			{
				fWriter.Write(sOut);
			}
		}

		{
			KOutFile fWriter(sFile, std::ios_base::app);
			CHECK( fWriter.is_open() == true );

			if (fWriter.is_open())
			{
				fWriter.Write(sOut);
			}
		}

		CHECK( kNonEmptyFileExists(sFile) == true );
		CHECK( kGetSize(sFile) == 63 * 2 );

		kRemoveFile(sFile);
		CHECK( kFileExists(sFile) == false );
	}

	SECTION("setup test file")
	{
		auto now = KUnixTime::now();

		KOutFile fWriter(sFile, std::ios_base::trunc);
		CHECK( fWriter.is_open() == true );

		CHECK ( kGetLastMod(sFile) - now < chrono::seconds(2) );

		if (fWriter.is_open())
		{
			fWriter.Write(sOut);
		}

		KOutFile fOut(sDirectory + "/test.txt");
	}

	SECTION("change mode")
	{
		CHECK( kNonEmptyFileExists(sFile) == true );

		auto iOldMode = kGetMode(sFile);
		auto iNewMode = iOldMode | 0700;

		CHECK ( kChangeMode(sFile, iNewMode) );

		auto iVerifyMode = kGetMode(sFile);

		CHECK ( iVerifyMode == iNewMode );

		CHECK ( kChangeMode(sFile, iOldMode) );

		iVerifyMode = kGetMode(sFile);

		CHECK ( iVerifyMode == iOldMode );
	}

#ifndef DEKAF2_IS_WINDOWS
	SECTION("kWriteFile applies a requested mode atomically (LOW-4)")
	{
		kCreateDir(sDirectory); // self-contained: do not depend on earlier sections
		// a dedicated path so we never clobber the shared sFile other sections rely on
		KString sModeFile = sDirectory; sModeFile += kDirSep; sModeFile += "modetest.secret";

		// a secret-style write must end up exactly 0600 - never group/other-readable,
		// not even for the brief window the old open-then-chmod sequence allowed
		CHECK ( kWriteFile(sModeFile, "secret-bytes", 0600) );
		CHECK ( kNonEmptyFileExists(sModeFile) );
		CHECK ( (kGetMode(sModeFile) & 0777) == 0600 );

		// overwriting a file that currently has broader perms still enforces 0600
		CHECK ( kChangeMode(sModeFile, 0644) );
		CHECK ( kWriteFile(sModeFile, "again", 0600) );
		CHECK ( (kGetMode(sModeFile) & 0777) == 0600 );

		// a public mode round-trips as well
		CHECK ( kWriteFile(sModeFile, "public", 0644) );
		CHECK ( (kGetMode(sModeFile) & 0777) == 0644 );

		kRemoveFile(sModeFile);
	}
#endif

	SECTION("KFile stats")
	{
		CHECK( kNonEmptyFileExists(sFile) == true );
		CHECK( kDirExists(sDirectory)   == true );
		CHECK( kGetSize(sFile)          == 63   );
#ifndef DEKAF2_IS_WINDOWS
		CHECK( kGetSize(sDirectory)     == ssize_t(npos) );
#else
		CHECK( kGetSize(sDirectory)     == -1   );
#endif
		CHECK( kFileSize(sFile)         == 63   );
		CHECK( kFileSize(sDirectory)    == npos );
	}

	SECTION("KFileType")
	{
		KFileType ft(KFileType::DIRECTORY);
		CHECK ( ft == KFileType::DIRECTORY );
		ft = KFileType::PIPE;
		CHECK ( ft == KFileType::PIPE );
		CHECK ( ft.Serialize() == "pipe" );
	}

	SECTION("KFileTypes")
	{
		auto ft3(KFileType::PIPE | KFileType::BLOCK);
		CHECK ( kJoined(ft3.Serialize(), "|") == "pipe|block" );
		auto ft4 = KFileType::DIRECTORY | KFileType::FILE;
		CHECK ( kJoined(ft4.Serialize(), "|") == "file|directory" );
		auto ft5(KFileType::PIPE | KFileType::BLOCK | KFileType::CHARACTER);
		CHECK ( kJoined(ft5.Serialize(), "|") == "pipe|block|character" );
		auto ft6(KFileTypes::ALL);
		CHECK ( kJoined(ft6.Serialize(), "|") == "all" );
		auto ft8(KFileType::PIPE | KFileType::BLOCK | KFileType::CHARACTER | KFileType::FILE);
		CHECK ( kJoined(ft8.Serialize(), "|") == "file|pipe|block|character" );
	}

	SECTION("KFileStat")
	{
		KFileStat fs(sFile);
		CHECK( fs.Exists()      == true  );
		CHECK( fs.Type()        == KFileType::FILE );
		CHECK( fs.IsFile()      == true  );
		CHECK( fs.IsDirectory() == false );
		CHECK( fs.Size()        == 63    );

		fs = KFileStat(sDirectory);
		CHECK( fs.Exists()      == true  );
		CHECK( fs.Type()        == KFileType::DIRECTORY );
		CHECK( fs.IsFile()      == false );
		CHECK( fs.IsDirectory() == true  );
		CHECK( fs.Size()        == 0     );
	}

	SECTION("name manipulations")
	{
		CHECK ( kDirname("") == "." );
#ifdef DEKAF2_IS_WINDOWS
		CHECK ( kDirname("", true) == ".\\" );
#else
		CHECK ( kDirname("", true) == "./" );
#endif
		CHECK ( kDirname("",  true, false) == "" );
		CHECK ( kDirname("", false, false) == "" );
		KStringView sPathname = "/this/is/a/name.txt";
		CHECK ( kExtension(sPathname) == "txt" );
		CHECK ( kExtension("/this.is/a./name") == "" );
		CHECK ( kExtension("/this.is/a./.name") == "" );
		CHECK ( kBasename(sPathname) == "name.txt" );
		CHECK ( kDirname(sPathname) == "/this/is/a" );
		CHECK ( kDirname(sPathname, true) == "/this/is/a/" );
		CHECK ( kRemoveExtension(sPathname) == "/this/is/a/name" );
		CHECK ( kRemoveExtension("/this.is/a./name") == "/this.is/a./name" );
		CHECK ( kRemoveExtension("/this.is/a./.name") == "/this.is/a./.name" );
#ifdef DEKAF2_IS_WINDOWS
		CHECK ( kNormalizePath("/this.is/a./.name") == "\\this.is\\a.\\.name" );
		CHECK ( kNormalizePath("//this.is/a./name") == "\\\\this.is\\a.\\name" );
		CHECK ( kNormalizePath("/this..is////a/.././name") == "\\this..is\\name" );
		CHECK ( kNormalizePath("/this.is/../../../wrong") == "" );
		auto sCWD = kGetCWD();
		KString sCompare (sCWD);
		sCompare += "\\this..is\\name";
		CHECK ( kNormalizePath("this..is////a/.././name") == sCompare );

		CHECK ( kNormalizePath("\\this.is\\a.\\.name") == "\\this.is\\a.\\.name" );
		CHECK ( kNormalizePath("\\this..is\\\\\\\\a\\..\\.\\name") == "\\this..is\\name" );
		CHECK ( kNormalizePath("\\this.is\\..\\..\\..\\wrong") == "" );
		sCWD = kGetCWD();
		sCompare = sCWD;
		sCompare += "\\this..is\\name";
		CHECK ( kNormalizePath("this..is\\\\\\\\a\\..\\.\\name") == sCompare );

		CHECK ( kNormalizePath("C:\\this.is\\a.\\.name") == "C:\\this.is\\a.\\.name" );
		CHECK ( kNormalizePath("c:\\this..is\\\\\\\\a\\..\\.\\name") == "C:\\this..is\\name" );
		CHECK ( kNormalizePath("C:\\this.is\\..\\..\\..\\wrong") == "" );
		sCWD = kGetCWD();
#else
		CHECK ( kNormalizePath("/this.is/a./.name") == "/this.is/a./.name" );
		CHECK ( kNormalizePath("/this..is////a/.././name") == "/this..is/name" );
		CHECK ( kNormalizePath("/this.is/../../../wrong") == "" );
		auto sCWD = kGetCWD();
		KString sCompare (sCWD);
		sCompare += "/this..is/name";
		CHECK ( kNormalizePath("this..is////a/.././name") == sCompare );
		CHECK ( kNormalizePath("this..is/../..//a/.././name", true) == "" );
#endif
	}

	SECTION("KDirectory")
	{
		KDirectory Dir(sDirectory);
		CHECK ( Dir.size() == 2 );
		CHECK ( Dir.Match( KFileType::FILE) == 2);
		CHECK ( Dir.Match( KFileType::FILE, true) == 2);
		CHECK ( Dir.empty() == true );
		CHECK ( Dir.Open(sDirectory) == 2 );
		Dir.RemoveHidden();
		CHECK ( Dir.size() == 2 );
		CHECK ( Dir.Match(".*\\.test") == 1 );
		CHECK ( Dir.Match(".*\\.test", true) == 1 );
		CHECK ( Dir.empty() == true );
		CHECK ( Dir.Open(sDirectory, KFileType::FILE) == 2 );
		CHECK ( Dir.size() == 2 );
		CHECK ( Dir.Find("KFilesystem.test") != Dir.end() );
		CHECK ( Dir.Find("KFilesystem.test")->FileStat().Size() == 63 );
		CHECK ( Dir.Find("KFilesystem.test")->FileStat().Type() == KFileType::FILE );
		CHECK ( Dir.Find("KFilesystem.test")->Type() == KFileType::FILE );
		CHECK ( Dir.Find("test.txt") != Dir.end() );
		CHECK ( Dir.Find("KFi*ystem.t?st") != Dir.end() );
		CHECK ( Dir.WildCardMatch("KFilesystem.test") == 1 );
		CHECK ( Dir.WildCardMatch("*.t?st") == 1 );
		CHECK ( Dir.WildCardMatch("*.t?st", true) == 1 );
		CHECK ( Dir.empty() == true );
	}

	SECTION("KDirectory2")
	{
		KDirectory Dir(sDirectorySlash);
		CHECK ( Dir.size() == 2 );
		CHECK ( Dir.Match( KFileType::FILE) == 2);
		Dir.Sort(KDirectory::SortBy::SIZE, true);
		CHECK ( Dir[0].Filename() == "KFilesystem.test" );
		CHECK ( Dir[0].Size() == 63 );
		CHECK ( Dir[1].Filename() == "test.txt" );
		CHECK ( Dir[1].Size() == 0 );
		CHECK ( Dir[2].Filename() == "" );
		CHECK ( Dir[2].Size() == 0 );
		CHECK ( Dir.begin()->Path().find(kFormat("{}{}", kDirSep, kDirSep)) == KString::npos );
	}

	SECTION("KDirectory3")
	{
		KDirectory Dir(sDirectory);
		CHECK ( Dir.size() == 2 );
		Dir.Sort(KDirectory::SortBy::SIZE, true);
		CHECK ( Dir[0].Filename() == "KFilesystem.test" );
		CHECK ( Dir[1].Filename() == "test.txt" );
		Dir.push_back({ "/a/b/c", "new.txt", KFileType::FILE});
		CHECK ( Dir.size() == 3 );
		auto it = Dir.Find("test.txt");
		CHECK ( it != Dir.end() );
		it = Dir.erase(it);
		CHECK ( Dir.size() == 2 );
		CHECK ( it != Dir.end() );
		CHECK ( it->Filename() == "new.txt" );

		KDirectory Dir2;
		Dir2.push_back({ "/a/b/c/d", "new.txt", KFileType::FILE});
		Dir2.push_back({ "/a/b/c/d", "new2.txt", KFileType::FILE});
		Dir2.push_back({ "/a/b/c/d", "new3.txt", KFileType::FILE});

		Dir += std::move(Dir2);
		CHECK ( Dir.size() == 5 );
		Dir.erase(Dir.begin(), Dir.begin() + 2);
		CHECK ( Dir.size() == 3 );
		// note that this is one after the end
		Dir.erase(Dir.begin(), Dir.end());
		CHECK ( Dir.size() == 0 );
		CHECK ( Dir.empty() );
	}

	SECTION("KTempFile")
	{
		KString sFilename;
		{
			KTempFile<KOutFile> TempFile;
			sFilename = TempFile.Name();
			CHECK ( kFileExists(TempFile.Name()) );
			CHECK ( TempFile.Name().empty() == false );
			CHECK ( TempFile->Write("test").Flush().Good() );
			TempFile.Close();
			CHECK ( kFileExists(TempFile.Name()) );
			CHECK ( TempFile.Reopen() == true );
			CHECK ( kFileExists(TempFile.Name()) );
		}
		CHECK ( kFileExists(sFilename) == false );

		{
			KTempFile<KOutFile> TempFile("txt");
			sFilename = TempFile.Name();
			CHECK ( kExtension(TempFile.Name()) == "txt" );
			CHECK ( kFileExists(TempFile.Name()) );
			CHECK ( TempFile.Name().empty() == false );
			CHECK ( TempFile->Write("test").Flush().Good() );
			TempFile.Close();
			CHECK ( kFileExists(TempFile.Name()) );
			CHECK ( TempFile.Reopen() == true );
			CHECK ( kFileExists(TempFile.Name()) );
		}
		CHECK ( kFileExists(sFilename) == false );

		{
			KTempFile<KOutFile> TempFile("txt", false);
			sFilename = TempFile.Name();
			CHECK ( kExtension(TempFile.Name()) == "txt" );
			CHECK ( kFileExists(TempFile.Name()) );
			CHECK ( TempFile.Name().empty() == false );
			CHECK ( TempFile->Write("test").Flush().Good() );
			TempFile.Close();
			CHECK ( kFileExists(TempFile.Name()) );
			CHECK ( TempFile.Reopen() == true );
			CHECK ( kFileExists(TempFile.Name()) );
		}
		CHECK ( kFileExists(sFilename) == true );
		CHECK ( kRemoveFile(sFilename) == true );

		{
			KTempFile<> TempFile;
			CHECK ( kFileExists(TempFile.Name()) );
		}

		{
			KTempFile<KFile> TempFile;
			CHECK ( kFileExists(TempFile.Name()) );
		}

		{
			KTempFile<std::ofstream> TempFile;
			CHECK ( kFileExists(TempFile.Name()) );
		}
	}

	SECTION("KDiskStat")
	{
		KDiskStat Stat(sDirectory);
		CHECK ( Stat.Total() > 100000ULL );
		CHECK ( Stat.Error() == "" );
	}

	SECTION("kTouchFile")
	{
		KString sNested { sDirectory };
		sNested += "/far/down/here.txt";

		auto tNow1 = kNow();
#if !DEKAF2_HAS_MUSL && !DEKAF2_IS_WINDOWS
		kSleep(chrono::milliseconds(100));
#else
		// musl and windows may miss milliseconds
		// in the timestamp
		kSleep(chrono::milliseconds(1500));
#endif
		CHECK ( kTouchFile(sNested)   );
		auto tNow2 = kNow();
		CHECK ( kFileExists(sNested)  );
		auto tFirstTouch = KFileStat(sNested).ModificationTime();
		CHECK ( tNow1 < tFirstTouch  );
		CHECK ( tNow2 > tFirstTouch  );
#if !DEKAF2_HAS_MUSL && !DEKAF2_IS_WINDOWS
		kSleep(chrono::milliseconds(100));
#else
		kSleep(chrono::milliseconds(1500));
#endif
		CHECK ( kTouchFile(sNested)   );
		auto tSecondTouch = KFileStat(sNested).ModificationTime();
		CHECK ( tFirstTouch < tSecondTouch );
		CHECK ( kRemoveFile(sNested)  );
		CHECK ( !kFileExists(sNested) );
		CHECK ( kTouchFile(sNested)   );
		CHECK ( kFileExists(sNested)  );
	}

#ifndef DEKAF2_IS_WINDOWS
	SECTION("kTouchFile with a mode")
	{
		// in a directory that exists
		KString sFile { sDirectory };
		sFile += "/touched-for-owner.txt";

		CHECK ( kTouchFile(sFile, 0600) );
		CHECK ( kFileExists(sFile) );
		CHECK ( (kGetMode(sFile) & 0777) == 0600 );

		// and in one that has to be created
		KString sNested { sDirectory };
		sNested += "/far/away/touched-for-owner.txt";

		CHECK ( kTouchFile(sNested, 0600) );
		CHECK ( kFileExists(sNested) );
		CHECK ( (kGetMode(sNested) & 0777) == 0600 );

		// touching a file that exists leaves its mode
		CHECK ( kChangeMode(sFile, 0640) );
		CHECK ( kTouchFile(sFile, 0600) );
		CHECK ( (kGetMode(sFile) & 0777) == 0640 );

		CHECK ( kRemoveFile(sFile)   );
		CHECK ( kRemoveFile(sNested) );
	}
#endif

	SECTION("kTouchFile existing")
	{
		KString sNested { sDirectory };
		sNested += "/far/down/here2.txt";
		kWriteFile(sNested, "this is a test file");
		CHECK ( kFileExists(sNested)  );
		auto tFirstTouch = KFileStat(sNested).ModificationTime();
#if !DEKAF2_HAS_MUSL && !DEKAF2_IS_WINDOWS
		kSleep(chrono::milliseconds(100));
#else
		kSleep(chrono::milliseconds(1500));
#endif
		CHECK ( kTouchFile(sNested)   );
		CHECK ( KFileStat(sNested).Size() == 19 );
		auto tSecondTouch = KFileStat(sNested).ModificationTime();
		CHECK ( tFirstTouch < tSecondTouch );
		CHECK ( kRemoveFile(sNested)  );
		CHECK ( !kFileExists(sNested) );
		CHECK ( kTouchFile(sNested)   );
		CHECK ( kFileExists(sNested)  );
	}

	SECTION("kRename")
	{
		KString sBaseDir { sDirectory };
		sBaseDir += kDirSep;
		sBaseDir += "fs9238w78";

		KString sNested { sBaseDir };
		sNested += "/farer/down/here.txt";

		KString sRenamed { kDirname(sNested) + "/new.txt" };

		KString sNestedDir { sBaseDir };
		sNestedDir += "/farer/down";

		KString sRenamedDir { sBaseDir };
		sRenamedDir += "/farer/up";

		KString sFileinRenamedDir { sBaseDir };
		sFileinRenamedDir += "/farer/up/new.txt";

		CHECK ( kTouchFile(sNested)              );
		CHECK ( kFileExists(sNested)             );
		CHECK ( kRename(sNested, sRenamed)       );
		CHECK ( kFileExists(sRenamed)            );
		CHECK ( kRename(sNestedDir, sRenamedDir) );
		CHECK ( kFileExists(sFileinRenamedDir)   );
		CHECK ( kRemoveDir(sBaseDir) == true     );
	}

	SECTION("kCopy")
	{
		KString sBaseDir { sDirectory };
		sBaseDir += kDirSep;
		sBaseDir += "fs9238w79";

		KString sNested { sBaseDir };
		sNested += "/farer/down/here.txt";

		KString sRenamed { kDirname(sNested) + "/new.txt" };

		KString sFileinRenamedDir { sBaseDir };
		sFileinRenamedDir += "/farer/up/new.txt";

		KString sSymlink = sBaseDir;
		sSymlink += "/mysymlink";

		CHECK ( kTouchFile(sNested)              );
		CHECK ( kFileExists(sNested)             );
		CHECK ( kCreateSymlink(sNested, sSymlink));
		CHECK ( kCopy(sNested, sRenamed)         );
		CHECK ( kFileExists(sNested)             );
		CHECK ( kFileExists(sSymlink)            );
		CHECK ( kFileExists(sRenamed)            );
		CHECK ( kRemoveDir(sBaseDir) == true     );
	}

	SECTION("kCopyFile")
	{
		KString sBaseDir { sDirectory };
		sBaseDir += kDirSep;
		sBaseDir += "fs9238w79a";

		KString sNested { sBaseDir };
		sNested += "/farer/down/here.txt";

		KString sRenamed { kDirname(sNested) + "/new.txt" };

		KString sFileinRenamedDir { sBaseDir };
		sFileinRenamedDir += "/farer/up/new.txt";

		KString sSymlink = sBaseDir;
		sSymlink += "/mysymlink";

		CHECK ( kTouchFile(sNested)              );
		CHECK ( kFileExists(sNested)             );
		CHECK ( kCreateSymlink(sNested, sSymlink));
		CHECK ( kCopyFile(sNested, sRenamed)     );
		CHECK ( kCopyFile(kFormat("{}{}", sBaseDir, "/does/not/exist.txt"), kFormat("{}{}", sBaseDir, "some.txt")) == false );
		CHECK ( kFileExists(sNested)             );
		CHECK ( kFileExists(sSymlink)            );
		CHECK ( kFileExists(sRenamed)            );
		CHECK ( kRemoveDir(sBaseDir) == true     );
	}

	SECTION("kCopy Directory")
	{
		KString sBaseDir { sDirectory };
		sBaseDir += kDirSep;
		sBaseDir += "fs9238w7b";
#if DEKAF2_IS_WINDOWS
		CHECK ( kCreateDir(kFormat("{}{}", sBaseDir, "\\farer\\down\\and\\even\\more"           )) );
		CHECK ( kTouchFile(kFormat("{}{}", sBaseDir, "\\farer\\down\\test1.txt"               )) );
		CHECK ( kTouchFile(kFormat("{}{}", sBaseDir, "\\farer\\down\\and\\test2.txt"           )) );
		CHECK ( kWriteFile(kFormat("{}{}", sBaseDir, "\\farer\\down\\and\\even\\test3.txt"      ), "12345678901234567890123456789012345") );
		CHECK ( kTouchFile(kFormat("{}{}", sBaseDir, "\\farer\\down\\and\\even\\more\\test4.txt" )) );
		CHECK ( kCreateSymlink(kFormat("{}{}", sBaseDir, "\\farer\\down\\and\\even\\test3.txt"), kFormat("{}{}", sBaseDir, "\\farer\\down\\symlink1")) );
		CHECK ( kCopy(kFormat("{}{}", sBaseDir, "\\farer\\down"), kFormat("{}{}", sBaseDir, "\\farer\\up")) );
		CHECK ( kFileExists(kFormat("{}{}", sBaseDir, "\\farer\\up\\and\\even\\test3.txt"  )) );
		CHECK ( kFileExists(kFormat("{}{}", sBaseDir, "\\farer\\up\\and\\even\\more\\test4.txt"  )) );
		CHECK ( kFileExists(kFormat("{}{}", sBaseDir, "\\farer\\up\\symlink1"                 )) );
		CHECK ( KFileStat  (kFormat("{}{}", sBaseDir, "\\farer\\up\\symlink1"), false).Type() == KFileType::FILE    );
		CHECK ( KFileStat  (kFormat("{}{}", sBaseDir, "\\farer\\up\\symlink1"), true ).Type() == KFileType::SYMLINK );
		CHECK ( KFileStat  (kFormat("{}{}", sBaseDir, "\\farer\\up\\symlink1"), false).Size() == 35 );
		CHECK ( KFileStat  (kFormat("{}{}", sBaseDir, "\\farer\\up\\symlink1"), true ).Size() == 35 );
		auto sTarget = kReadLink(kFormat("{}{}", sBaseDir, "\\farer\\up\\symlink1"), false);
		sBaseDir.Replace('/', '\\');
		CHECK ( sTarget.remove_prefix(sBaseDir) );
		CHECK ( sTarget == "\\farer\\up\\and\\even\\test3.txt" );
		auto sCanonicalBaseDir = kReadLink(sBaseDir, true);
		sTarget = kReadLink(kFormat("{}{}", sBaseDir, "\\farer\\up\\symlink1"), true);
		CHECK ( sTarget.remove_prefix(sCanonicalBaseDir) );
		CHECK ( sTarget == "\\farer\\up\\and\\even\\test3.txt" );
		CHECK ( kRemoveDir(sBaseDir) == true );
#else
		CHECK ( kCreateDir(kFormat("{}{}", sBaseDir, "/farer/down/and/even/more"           )) );
		CHECK ( kTouchFile(kFormat("{}{}", sBaseDir, "/farer/down/test1.txt"               )) );
		CHECK ( kTouchFile(kFormat("{}{}", sBaseDir, "/farer/down/and/test2.txt"           )) );
		CHECK ( kWriteFile(kFormat("{}{}", sBaseDir, "/farer/down/and/even/test3.txt"      ), "12345678901234567890123456789012345") );
		CHECK ( kTouchFile(kFormat("{}{}", sBaseDir, "/farer/down/and/even/more/test4.txt" )) );
		CHECK ( kCreateSymlink(kFormat("{}{}", sBaseDir, "/farer/down/and/even/test3.txt"), kFormat("{}{}", sBaseDir, "/farer/down/symlink1")) );
		CHECK ( kCopy(kFormat("{}{}", sBaseDir, "/farer/down"), kFormat("{}{}", sBaseDir, "/farer/up")) );
		CHECK ( kFileExists(kFormat("{}{}", sBaseDir, "/farer/up/and/even/test3.txt"  )) );
		CHECK ( kFileExists(kFormat("{}{}", sBaseDir, "/farer/up/and/even/more/test4.txt"  )) );
		CHECK ( kFileExists(kFormat("{}{}", sBaseDir, "/farer/up/symlink1"                 )) );
		CHECK ( KFileStat  (kFormat("{}{}", sBaseDir, "/farer/up/symlink1"), false).Type() == KFileType::FILE    );
		CHECK ( KFileStat  (kFormat("{}{}", sBaseDir, "/farer/up/symlink1"), true ).Type() == KFileType::SYMLINK );
		CHECK ( KFileStat  (kFormat("{}{}", sBaseDir, "/farer/up/symlink1"), false).Size() == 35 );
		CHECK ( KFileStat  (kFormat("{}{}", sBaseDir, "/farer/up/symlink1"), true ).Size() == 35 );
		auto sTarget = kReadLink(kFormat("{}{}", sBaseDir, "/farer/up/symlink1"), false);
		CHECK ( sTarget.remove_prefix(sBaseDir) );
		CHECK ( sTarget == "/farer/up/and/even/test3.txt" );
		auto sCanonicalBaseDir = kReadLink(sBaseDir, true);
		sTarget = kReadLink(kFormat("{}{}", sBaseDir, "/farer/up/symlink1"), true);
		CHECK ( sTarget.remove_prefix(sCanonicalBaseDir) );
		CHECK ( sTarget == "/farer/up/and/even/test3.txt" );
		CHECK ( kRemoveDir(sBaseDir) == true );
#endif
	}

	SECTION("kMove")
	{
		KString sBaseDir { sDirectory };
		sBaseDir += kDirSep;
		sBaseDir += "fs9238w75";

		KString sNested { sBaseDir };
		sNested += "/farer/down/here.txt";

		KString sRenamed { kDirname(sNested) + "/new.txt" };

		KString sFileinRenamedDir { sBaseDir };
		sFileinRenamedDir += "/farer/up/new.txt";

		CHECK ( kTouchFile(sNested)              );
		CHECK ( kFileExists(sNested)             );
		CHECK ( kMove(sNested, sRenamed)         );
		CHECK ( kFileExists(sRenamed)            );
		CHECK ( kRemoveDir(sBaseDir) == true     );
	}

	SECTION("kIsSafeFilename")
	{
		CHECK ( kIsSafeFilename("hello-world.txt")       == true  );
		CHECK ( kIsSafeFilename("hel.l-o-wor-ld.txt")    == true  );
		CHECK ( kIsSafeFilename("hello/world.txt")       == false );
		CHECK ( kIsSafeFilename("hel.l-o/wor-ld.txt")    == false );
		CHECK ( kIsSafeFilename("hel.l-o/wor_ld.txt")    == false );
		CHECK ( kIsSafeFilename("hel.-lo/wor-ld.txt")    == false );
		CHECK ( kIsSafeFilename("")                      == false );
		CHECK ( kIsSafeFilename("/hello/world.txt")      == false );
		CHECK ( kIsSafeFilename("hello/../../world.txt") == false );
		CHECK ( kIsSafeFilename("../../world.txt")       == false );
		CHECK ( kIsSafeFilename("world.txt/")            == false );
		CHECK ( kIsSafeFilename("world.txt..")           == false );
	}

	SECTION("kIsSafePathname")
	{
		CHECK ( kIsSafePathname("hello-world.txt")       == true  );
		CHECK ( kIsSafePathname("hel.l-o-wor-ld.txt")    == true  );
#ifdef DEKAF2_IS_WINDOWS
		CHECK ( kIsSafePathname("hello/world.txt")       == false ); // we should allow forward slashes
		CHECK ( kIsSafePathname("hel.l-o/wor-ld.txt")    == false ); // we should allow forward slashes
		CHECK ( kIsSafePathname("hello\\world.txt")      == true  );
		CHECK ( kIsSafePathname("hel.l-o\\wor-ld.txt")   == true  );
		CHECK ( kIsSafePathname("hel.l-o\\wor_ld.txt")   == true  );
		CHECK ( kIsSafePathname("\\hello\\world.txt", true)== true  );
		CHECK ( kIsSafePathname("hello\\world\\", false, true) == true  );
		CHECK ( kIsSafePathname("\\hello\\world\\", true, true) == true  );
		CHECK ( kIsSafePathname("\\hello\\world\\\\", true, true) == false );
#else
		CHECK ( kIsSafePathname("hello/world.txt")       == true  );
		CHECK ( kIsSafePathname("hel.l-o/wor-ld.txt")    == true  );
		CHECK ( kIsSafePathname("hel.l-o/wor_ld.txt")    == true  );
		CHECK ( kIsSafePathname("/hello/world.txt")      == false );
		CHECK ( kIsSafePathname("hello/world/", false, true) == true  );
		CHECK ( kIsSafePathname("/hello/world/", true, true) == true  );
		CHECK ( kIsSafePathname("/hello/world//", true, true) == false );
#endif
		CHECK ( kIsSafePathname("hel.-lo/wor-ld.txt")    == false );
		CHECK ( kIsSafePathname("")                      == false );
		CHECK ( kIsSafePathname("//hello/world.txt", true)== false );
		CHECK ( kIsSafePathname("hello/../../world.txt") == false );
		CHECK ( kIsSafePathname("../../world.txt")       == false );
		CHECK ( kIsSafePathname("world.txt/")            == false );
		CHECK ( kIsSafePathname("world.txt..")           == false );
	}

	SECTION("kMakeSafeFilename")
	{
#ifdef DEKAF2_IS_WINDOWS
		CHECK ( kMakeSafeFilename("C:hello/world.txt")     == "hello-world.txt"      );
		CHECK ( kMakeSafeFilename("C:\\hello\\world.txt")  == "hello-world.txt"      );
		CHECK ( kMakeSafeFilename("hello/world.txt")       == "hello-world.txt"      );
		CHECK ( kMakeSafeFilename("C:/hello/world.txt")    == "hello-world.txt"      );
		CHECK ( kMakeSafeFilename("hel.-lo/wÖr_ld.txt")    == "hel.lo-wör_ld.txt"    );
		CHECK ( kMakeSafeFilename("?hel.-lo/wo?r_ld.txt")  == "hel.lo-wo-r_ld.txt"   );
		CHECK ( kMakeSafeFilename("/hello/world.txt")      == "hello-world.txt"      );
		CHECK ( kMakeSafeFilename("///hello/world.txt")    == "hello-world.txt"      );
		CHECK ( kMakeSafeFilename("hello/../../world.txt") == "hello.world.txt"      );
#else
		CHECK ( kMakeSafeFilename("hello/world.txt")       == "hello-world.txt"      );
		CHECK ( kMakeSafeFilename("C:/hello/world.txt")    == "c-hello-world.txt"    );
		CHECK ( kMakeSafeFilename("hel.-lo/wÖr_ld.txt")    == "hel.lo-wör_ld.txt"    );
		CHECK ( kMakeSafeFilename("?hel.-lo/wo?r_ld.txt")  == "hel.lo-wo-r_ld.txt"   );
		CHECK ( kMakeSafeFilename("/hello/world.txt")      == "hello-world.txt"      );
		CHECK ( kMakeSafeFilename("///hello/world.txt")    == "hello-world.txt"      );
		CHECK ( kMakeSafeFilename("hello/../../world.txt") == "hello.world.txt"      );
#endif
		CHECK ( kMakeSafeFilename("")                      == "none"                 );
		CHECK ( kMakeSafeFilename("&*&^%$#")               == "none"                 );
		CHECK ( kMakeSafeFilename("&*&^%$#", false, "default") == "default"          );
		CHECK ( kMakeSafeFilename("../../world.txt")       == "world.txt"            );
		CHECK ( kMakeSafeFilename("world.txt/")            == "world.txt"            );
		CHECK ( kMakeSafeFilename("WÖRLD.txt..")           == "wörld.txt"            );
		CHECK ( kMakeSafeFilename("world.txt.*.")          == "world.txt"            );
		CHECK ( kMakeSafeFilename("world.txt..")           == "world.txt"            );
		CHECK ( kMakeSafeFilename("WÖRLD.txt..", false)    == "WÖRLD.txt"            );
	}

	SECTION("kMakeSafePathname")
	{
#ifdef DEKAF2_IS_WINDOWS
		CHECK ( kMakeSafePathname("C:hello/world.txt")     == "hello\\world.txt"     );
		CHECK ( kMakeSafePathname("C:\\hello\\world.txt")  == "hello\\world.txt"     );
		CHECK ( kMakeSafePathname("hello/world.txt")       == "hello\\world.txt"     );
		CHECK ( kMakeSafePathname("C:/hello/world.txt")    == "hello\\world.txt"     );
		CHECK ( kMakeSafePathname("hel.-lo/wÖr_ld.txt")    == "hel.lo\\wör_ld.txt"   );
		CHECK ( kMakeSafePathname("?hel.-lo/wo?r_ld.txt")  == "hel.lo\\wo-r_ld.txt"  );
		CHECK ( kMakeSafePathname("/hello/world.txt")      == "hello\\world.txt"     );
		CHECK ( kMakeSafePathname("///hello/world.txt")    == "hello\\world.txt"     );
		CHECK ( kMakeSafePathname("hello/../../world.txt") == "hello\\world.txt"     );
#else
		CHECK ( kMakeSafePathname("hello/world.txt")       == "hello/world.txt"      );
		CHECK ( kMakeSafePathname("C:/hello/world.txt")    == "c/hello/world.txt"    );
		CHECK ( kMakeSafePathname("hel.-lo/wÖr_ld.txt")    == "hel.lo/wör_ld.txt"    );
		CHECK ( kMakeSafePathname("?hel.-lo/wo?r_ld.txt")  == "hel.lo/wo-r_ld.txt"   );
		CHECK ( kMakeSafePathname("/hello/world.txt")      == "hello/world.txt"      );
		CHECK ( kMakeSafePathname("///hello/world.txt")    == "hello/world.txt"      );
		CHECK ( kMakeSafePathname("hello/../../world.txt") == "hello/world.txt"      );
#endif
		CHECK ( kMakeSafePathname("")                      == "none"                 );
		CHECK ( kMakeSafePathname("&*&^%$#")               == "none"                 );
		CHECK ( kMakeSafePathname("&*&^%$#", false, "default") == "default"          );
		CHECK ( kMakeSafePathname("../../world.txt")       == "world.txt"            );
		CHECK ( kMakeSafePathname("world.txt/")            == "world.txt"            );
		CHECK ( kMakeSafePathname("WÖRLD.txt..")           == "wörld.txt"            );
		CHECK ( kMakeSafePathname("world.txt.*.")          == "world.txt"            );
		CHECK ( kMakeSafePathname("world.txt..")           == "world.txt"            );
		CHECK ( kMakeSafePathname("WÖRLD.txt..", false)    == "WÖRLD.txt"            );
	}

	SECTION("kCreateBackupFile")
	{
		KString sDirectory = TempDir.Name();
		sDirectory += kDirSep;
		sDirectory += "backups";
		sDirectory += kDirSep;

		KString sFilename = sDirectory;
		sFilename += "test.txt";
		kTouchFile(sFilename);
		sFilename += ".old";
		kTouchFile(sFilename);
		sFilename += ".old";
		kTouchFile(sFilename);

		sFilename = sDirectory;
		sFilename += "test.txt";

		auto File = kCreateFileWithBackup(sFilename);
		CHECK ( File != nullptr );

		if (File != nullptr)
		{
			CHECK ( File->is_open() );
			File->Write("new content");
			File->close();
			KString sNewFile = kReadAll(sFilename);
			CHECK (sNewFile == "new content");
		}

		KDirectory Dir(sDirectory);

		CHECK ( Dir.size() == 4 );
		CHECK ( Dir.Find("test.txt") != Dir.end() );
		CHECK ( Dir.Find("test.txt.old") != Dir.end() );
		CHECK ( Dir.Find("test.txt.old.old") != Dir.end() );
		CHECK ( Dir.Find("test.txt.old.old.old") != Dir.end() );

		File = kCreateFileWithBackup(sFilename, "s.df");
		CHECK ( File == nullptr );
		File = kCreateFileWithBackup(sFilename, "s\\df");
		CHECK ( File == nullptr );
		File = kCreateFileWithBackup(sFilename, "s/df");
		CHECK ( File == nullptr );
		File = kCreateFileWithBackup(sFilename, "");
		CHECK ( File == nullptr );

		sFilename = sDirectory;
		sFilename += "new.txt";

		File = kCreateFileWithBackup(sFilename);
		CHECK ( File != nullptr );
		if (File != nullptr)
		{
			File->close();
		}

		Dir.Open(sDirectory);
		CHECK ( Dir.size() == 5 );
		CHECK ( Dir.Find("new.txt") != Dir.end() );

		CHECK ( kRemoveFile(sFilename) );
		CHECK ( kCreateDir(sFilename) );

		File = kCreateFileWithBackup(sFilename);
		CHECK ( File == nullptr );
		Dir.Open(sDirectory);
		CHECK ( Dir.size() == 5 );

		CHECK ( kRemoveDir(sFilename) );
		CHECK ( kTouchFile(sFilename) );
		CHECK ( kCreateDir(sFilename + ".old") );

		File = kCreateFileWithBackup(sFilename);
		CHECK ( File == nullptr );
		Dir.Open(sDirectory);
		CHECK ( Dir.size() == 6 );
	}

	SECTION("KFileLock on existing file")
	{
		KString sLockFile = TempDir.Name();
		sLockFile += "/locktest.dat";
		kWriteFile(sLockFile, "test");

		KFileLock lock(sLockFile, KFileLock::Shared);
		CHECK ( static_cast<bool>(lock) == true );
	}

	SECTION("KFileLock on non-existent file")
	{
		KString sLockFile = TempDir.Name();
		sLockFile += "/locktest_nonexistent.dat";

		KFileLock lock(sLockFile, KFileLock::Shared);
		CHECK ( static_cast<bool>(lock) == false );
	}

	SECTION("KFileLock exclusive on existing file")
	{
		KString sLockFile = TempDir.Name();
		sLockFile += "/locktest.dat";
		kWriteFile(sLockFile, "test");

		KFileLock lock(sLockFile, KFileLock::Exclusive);
		CHECK ( static_cast<bool>(lock) == true );
	}

	SECTION("KFileLock multiple shared locks")
	{
		KString sLockFile = TempDir.Name();
		sLockFile += "/locktest.dat";
		kWriteFile(sLockFile, "test");

		KFileLock lock1(sLockFile, KFileLock::Shared);
		CHECK ( static_cast<bool>(lock1) == true );

		KFileLock lock2(sLockFile, KFileLock::Shared);
		CHECK ( static_cast<bool>(lock2) == true );
	}

	SECTION("KFileLock RAII release")
	{
		KString sLockFile = TempDir.Name();
		sLockFile += "/locktest.dat";
		kWriteFile(sLockFile, "test");

		{
			KFileLock lock1(sLockFile, KFileLock::Exclusive);
			CHECK ( static_cast<bool>(lock1) == true );
		}
		// lock1 is released here

		KFileLock lock2(sLockFile, KFileLock::Exclusive);
		CHECK ( static_cast<bool>(lock2) == true );
	}

	SECTION("KFileLock exclusive blocks exclusive")
	{
		KString sLockFile = TempDir.Name();
		sLockFile += "/locktest.dat";
		kWriteFile(sLockFile, "test");

		std::atomic<bool> bLockAcquired { false };
		std::atomic<bool> bThreadStarted { false };

		std::thread t;

		{
			// hold an exclusive lock in an inner scope
			KFileLock lock(sLockFile, KFileLock::Exclusive);
			CHECK ( static_cast<bool>(lock) == true );

			// try to acquire exclusive lock in another thread
			t = std::thread([&]()
			{
				bThreadStarted = true;

				// this will block until the main thread releases the lock
				KFileLock lock2(sLockFile, KFileLock::Exclusive);

				bLockAcquired = true;
			});

			// give the thread time to start and attempt the lock
			while (!bThreadStarted)
			{
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
			std::this_thread::sleep_for(std::chrono::milliseconds(50));

			// the thread should be blocked, so bLockAcquired should still be false
			CHECK ( bLockAcquired == false );
		}
		// lock released here - thread should unblock

		t.join();

		// after join, the thread must have acquired and released the lock
		CHECK ( bLockAcquired == true );
	}
}

TEST_CASE("kIsCaseInsensitiveFileSystem")
{
	KTempDir Dir;
	REQUIRE ( kDirExists(Dir.Name()) );

	auto sFile = kFormat("{}/CaseProbe.txt", Dir.Name());
	REQUIRE ( kWriteFile(sFile, "x") );

	// the oracle: does the other spelling of the file resolve?
	bool bIgnoresCase = kFileExists(kFormat("{}/caseprobe.txt", Dir.Name()));

	CHECK ( kIsCaseInsensitiveFileSystem(sFile)      == bIgnoresCase );
	CHECK ( kIsCaseInsensitiveFileSystem(Dir.Name()) == bIgnoresCase );

	// unknown paths cannot be probed
	CHECK ( kIsCaseInsensitiveFileSystem(kFormat("{}/does-not-exist", Dir.Name())) == false );
	CHECK ( kIsCaseInsensitiveFileSystem("") == false );
}

TEST_CASE("KFileStat identity")
{
	KTempDir Dir;
	auto sFile  = kFormat("{}/file.txt",  Dir.Name());
	auto sOther = kFormat("{}/other.txt", Dir.Name());

	SECTION("inode and links")
	{
		CHECK ( kWriteFile(sFile, "content") );

		KFileStat Stat(sFile);
		CHECK ( Stat.IsFile() );
		CHECK ( Stat.Size()  == 7 );
		CHECK ( Stat.Inode() != 0 );
		CHECK ( Stat.Links() >= 1 );
		// the same file keeps its inode
		CHECK ( KFileStat(sFile).Inode() == Stat.Inode() );

		KFileStat DirStat(Dir.Name());
		CHECK ( DirStat.IsDirectory() );
		CHECK ( DirStat.Inode() != 0 );
		CHECK ( DirStat.Inode() != Stat.Inode() );
	}

	SECTION("a file that is replaced by a rename gets another inode")
	{
		CHECK ( kWriteFile(sFile,  "first") );
		CHECK ( kWriteFile(sOther, "other") );

		auto iInode      = KFileStat(sFile ).Inode();
		auto iOtherInode = KFileStat(sOther).Inode();
		CHECK ( iInode != iOtherInode );

		CHECK ( kRename(sOther, sFile) );
		CHECK ( KFileStat(sFile).Inode() == iOtherInode );
	}

	SECTION("setting back the modification time does not set back the change time")
	{
		auto tBefore = KUnixTime::now() - chrono::seconds(2);

		CHECK ( kWriteFile(sFile, "content") );

		KUnixTime tPast = KUnixTime::from_time_t(946684800); // 2000-01-01
		CHECK ( kSetLastMod(sFile, tPast) );

		KFileStat Stat(sFile);
		auto Difference = Stat.ModificationTime() - tPast;
		CHECK ( Difference <  chrono::seconds(2) );
		CHECK ( Difference > -chrono::seconds(2) );
		CHECK ( Stat.ChangeTime() > tBefore );
	}

	SECTION("a missing file")
	{
		KFileStat Stat(kFormat("{}/missing.txt", Dir.Name()));
		CHECK_FALSE ( Stat.Exists() );
		CHECK_FALSE ( Stat.HasError() );
	}
}

TEST_CASE("kGetFilesystemLocation")
{
	KTempDir Dir;

	// local on a build machine, and not to tell where the temp directory is on a
	// FUSE filesystem, as in some containers, or on one that the library does not know
	CHECK ( kGetFilesystemLocation(Dir.Name()) != KFilesystemLocation::Network );

	auto sFile = kFormat("{}{}file.txt", Dir.Name(), kDirSep);

	REQUIRE ( kWriteFile(sFile, "x") );
	CHECK   ( kGetFilesystemLocation(sFile) == kGetFilesystemLocation(Dir.Name()) );

#if !DEKAF2_IS_WINDOWS
	// Windows asks for the volume, which a path that does not exist has as well
	CHECK ( kGetFilesystemLocation(kFormat("{}{}missing{}file.txt", Dir.Name(), kDirSep, kDirSep)) == KFilesystemLocation::Unknown );
#endif
}

TEST_CASE("kCopyFile keeps the copy independent")
{
	// a filesystem may share the data of the two files - the copy has to behave
	// as if it was written byte by byte
	KTempDir Dir;

	auto sSource = kFormat("{}{}source.bin", Dir.Name(), kDirSep);
	auto sCopy   = kFormat("{}{}copy.bin",   Dir.Name(), kDirSep);
	auto sFresh  = kFormat("{}{}fresh.bin",  Dir.Name(), kDirSep);

	KString sData(2 * 1024 * 1024, 'x');

	for (std::size_t i = 0; i < sData.size(); i += 4099)
	{
		sData[i] = static_cast<char>('a' + (i % 26));
	}

	REQUIRE ( kWriteFile(sSource, sData) );
	REQUIRE ( kWriteFile(sFresh, "x") );

	// the source is from yesterday - the copy is from now
	REQUIRE ( kSetLastMod(sSource, KUnixTime::now() - chrono::hours(24)) );

#if DEKAF2_IS_MACOS
	// and it has an extended attribute, which a copy does not take over
	REQUIRE ( ::setxattr(sSource.c_str(), "com.example.dekaf2test", "marker", 6, 0, 0) == 0 );
#endif

	REQUIRE ( kCopyFile(sSource, sCopy, KCopyOptions::OverwriteExistingFile) );

	CHECK ( KFileStat(sCopy).ModificationTime() > KFileStat(sSource).ModificationTime() + chrono::hours(23) );

#if DEKAF2_IS_MACOS
	CHECK ( ::getxattr(sCopy.c_str(), "com.example.dekaf2test", nullptr, 0, 0, 0) < 0 );
#endif

	// nothing else is left in the directory
	CHECK ( KDirectory(Dir.Name()).size() == 3 );

	// compared outside of the macro, which would print both megabytes on a failure
	bool bSame = kReadAll(sCopy) == sData;
	CHECK ( bSame );

	// a change of the copy leaves the source alone
	REQUIRE ( kAppendFile(sCopy, "tail") );
	CHECK   ( kFileSize(sCopy)   == sData.size() + 4 );
	CHECK   ( kFileSize(sSource) == sData.size()     );
	bSame = kReadAll(sSource) == sData;
	CHECK ( bSame );

	// over an existing file
	REQUIRE ( kCopyFile(sSource, sCopy, KCopyOptions::OverwriteExistingFile) );
	bSame = kReadAll(sCopy) == sData;
	CHECK ( bSame );
	CHECK ( KDirectory(Dir.Name()).size() == 3 );

	// again a change of the copy leaves the source alone
	REQUIRE ( kAppendFile(sCopy, "tail") );
	CHECK   ( kFileSize(sSource) == sData.size() );

#ifndef DEKAF2_IS_WINDOWS
	// the mode is the one of a new file, or the one of the source if that is asked for
	REQUIRE ( kChangeMode(sSource, 0600) );
	REQUIRE ( kRemoveFile(sCopy) );
	REQUIRE ( kCopyFile(sSource, sCopy, KCopyOptions::OverwriteExistingFile) );
	CHECK   ( KFileStat(sCopy).AccessMode() == KFileStat(sFresh).AccessMode() );
	REQUIRE ( kCopyFile(sSource, sCopy, KCopyOptions::OverwriteExistingFile | KCopyOptions::KeepMode) );
	CHECK   ( KFileStat(sCopy).AccessMode() == 0600 );

	// a file that is overwritten keeps its mode
	REQUIRE ( kChangeMode(sCopy, 0640) );
	REQUIRE ( kCopyFile(sSource, sCopy, KCopyOptions::OverwriteExistingFile) );
	CHECK   ( KFileStat(sCopy).AccessMode() == 0640 );

#if DEKAF2_IS_MACOS
	// and its extended attributes
	REQUIRE ( ::setxattr(sCopy.c_str(), "com.example.dekaf2test", "marker", 6, 0, 0) == 0 );
	REQUIRE ( kCopyFile(sSource, sCopy, KCopyOptions::OverwriteExistingFile) );
	CHECK   ( ::getxattr(sCopy.c_str(), "com.example.dekaf2test", nullptr, 0, 0, 0) == 6 );
#endif

	// and it is written through all of its names
	auto sLink     = kFormat("{}{}link.bin",     Dir.Name(), kDirSep);
	auto sHardLink = kFormat("{}{}hardlink.bin", Dir.Name(), kDirSep);

	REQUIRE ( kWriteFile(sCopy, "old") );
	REQUIRE ( kCreateSymlink(sCopy, sLink) );
	REQUIRE ( kCopyFile(sSource, sLink, KCopyOptions::OverwriteExistingFile) );
	CHECK   ( KFileStat(sLink, true).IsSymlink() );
	CHECK   ( kFileSize(sCopy) == sData.size() );

	REQUIRE ( kWriteFile(sCopy, "old") );
	REQUIRE ( ::link(sCopy.c_str(), sHardLink.c_str()) == 0 );
	REQUIRE ( kCopyFile(sSource, sCopy, KCopyOptions::OverwriteExistingFile) );
	CHECK   ( kFileSize(sCopy)     == sData.size() );
	CHECK   ( kFileSize(sHardLink) == sData.size() );

	// a file that must not be written is not replaced either
	if (kGetUid() != 0)
	{
		REQUIRE ( kRemoveFile(sHardLink) );
		REQUIRE ( kWriteFile(sCopy, "old") );
		REQUIRE ( kChangeMode(sCopy, 0400) );
		CHECK_FALSE ( kCopyFile(sSource, sCopy, KCopyOptions::OverwriteExistingFile) );
		CHECK   ( kFileSize(sCopy) == 3 );
	}
#endif
}
