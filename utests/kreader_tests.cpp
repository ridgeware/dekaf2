#include "catch.hpp"

#include <dekaf2/io/streams/kstream.h>
#include <dekaf2/io/streams/kfdstream.h>
#include <dekaf2/system/os/ksystem.h>
#include <dekaf2/system/filesystem/kfilesystem.h>
#include <dekaf2/core/strings/kutf.h>
#include <dekaf2/core/strings/kstringutils.h>
#include <dekaf2/io/streams/kinstringstream.h>
#include <dekaf2/io/streams/kstreambuf.h>
#include <dekaf2/io/compression/kcompression.h>
#include <dekaf2/io/readwrite/kread.h>
#include <algorithm>
#include <array>
#include <cstring>
#include <sstream>
#include <vector>
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#ifdef DEKAF2_IS_WINDOWS
	#include <io.h>
#else
	#include <unistd.h>
#endif


using namespace dekaf2;

namespace {
KTempDir TempDir;
}

TEST_CASE("KReader") {

	SECTION("KInFile exception safety")
	{
		KString buf;

		SECTION("default constructor")
		{
			KInFile File;
			CHECK ( File.ReadLine(buf) == false );
			CHECK ( buf.empty()        == true  );
		}

		SECTION("nonexisting file")
		{
			KInFile File(TempDir.Name() + "/this_file_should_not_exist_ASKJFHsdkfgj37r6");
			CHECK ( File.ReadLine(buf) == false );
			CHECK ( buf.empty()        == true  );
		}

	}

	SECTION("KFDReader exception safety")
	{
		KString buf;

		SECTION("default constructor")
		{
			KFDReader File;
			CHECK ( File.ReadLine(buf) == false );
			CHECK ( buf.empty()        == true  );
		}

		SECTION("nonexisting file")
		{
			KFDReader File(-3);
			CHECK ( File.ReadLine(buf) == false );
			CHECK ( buf.empty()        == true  );
		}

	}

	SECTION("KFPReader exception safety")
	{
		KString buf;

		SECTION("default constructor")
		{
			KFPReader File;
			CHECK ( File.ReadLine(buf) == false );
			CHECK ( buf.empty()        == true  );
		}

		SECTION("nonexisting file")
		{
			FILE* fp = nullptr;
			KFPReader File(fp);
			CHECK ( File.ReadLine(buf) == false );
			CHECK ( buf.empty()        == true  );
		}

	}

	KString sFile = TempDir.Name();
	sFile += kDirSep;
	sFile += "KReader.test";

	KString sOut {
		"line 1\n"
		"line 2\n"
		"line 3\n"
		"line 4\n"
		"line 5\n"
		"line 6\n"
		"line 7\n"
		"line 8\n"
		"line 9"
	};

	size_t iSize = sOut.size();

	SECTION("create test file")
	{
		KOutFile fWriter(sFile, std::ios_base::trunc);
		CHECK( fWriter.is_open() == true );

		if (fWriter.is_open())
		{
			fWriter.Write(sOut);
		}
		CHECK ( fWriter.good() );
		CHECK ( fWriter        );
		fWriter.close();
		CHECK( fWriter.is_open() == false );
	}

	SECTION("KFileReader read all 1")
	{
		KInFile File(sFile);
		KString sRead;
		CHECK( File.eof() == false);
		CHECK( File.GetContent(sRead) == true );
		CHECK( sRead == sOut );
		CHECK( File.eof() == true);
		File.close();
		CHECK( File.is_open() == false );
	}

	SECTION("KFileReader read all 2")
	{
		KInFile File(sFile);
		CHECK( File.eof() == false);
		KString sRead;
		for (;;)
		{
			auto ch = File.Read();
			if (ch == std::istream::traits_type::eof())
			{
				break;
			}
			sRead += static_cast<KString::value_type>(ch);
		}
		CHECK( sRead == sOut );
		CHECK( File.eof() == true);
		File.close();
		CHECK( File.is_open() == false );
	}

	SECTION("KFileReader read iterator 1")
	{
		KInFile File(sFile);
		File.SetReaderRightTrim("");
		auto it = File.begin();
		KString s1;
		s1 = *it;
		CHECK( s1 == "line 1\n" );
		s1 = *it;
		CHECK( s1 == "line 1\n" );
		++it;
		s1 = std::move(*it);
		CHECK( s1 == "line 2\n" );
		s1 = *it;
		CHECK( s1 != "line 2\n" );
		s1 = *++it;
		CHECK( s1 == "line 3\n" );
		s1 = *it++;
		CHECK( s1 == "line 3\n" );
		s1 = *it++;
		CHECK( s1 == "line 4\n" );
		s1 = *it;
		CHECK( s1 == "line 5\n" );
		s1 = *++it;
		CHECK( s1 == "line 6\n" );
		s1 = *++it;
		CHECK( s1 == "line 7\n" );
		s1 = *++it;
		CHECK( s1 == "line 8\n" );
		s1 = *++it;
		CHECK( s1 == "line 9" );
		File.close();
		CHECK( File.is_open() == false );
	}

	SECTION("KFileReader read iterator 2")
	{
		KInFile File(sFile, std::ios_base::in);
		File.SetReaderRightTrim("\r\n4 ");
		auto it = File.begin();
		KString s1;
		s1 = *it;
		CHECK( s1 == "line 1" );
		s1 = *it;
		CHECK( s1 == "line 1" );
		++it;
		s1 = std::move(*it);
		CHECK( s1 == "line 2" );
		s1 = *it;
		CHECK( s1 != "line 2" );
		s1 = *++it;
		CHECK( s1 == "line 3" );
		s1 = *it++;
		CHECK( s1 == "line 3" );
		s1 = *it++;
		CHECK( s1 == "line" );
		s1 = *it;
		CHECK( s1 == "line 5" );
		s1 = *++it;
		CHECK( s1 == "line 6" );
		s1 = *++it;
		CHECK( s1 == "line 7" );
		s1 = *++it;
		CHECK( s1 == "line 8" );
		s1 = *++it;
		CHECK( s1 == "line 9" );
		File.close();
		CHECK( File.is_open() == false );
	}

	SECTION("KFileReader read iterator 3")
	{
		KInFile File(sFile);
		CHECK( File.eof() == false);
		auto it = File.begin();
		for (int iCount = 0; iCount < 9; ++iCount)
		{
			++it;
		}
		CHECK( File.eof() == true);
		File.close();
		CHECK( File.is_open() == false );
	}

	SECTION("KFileReader read iterator 4")
	{
		KInFile File(sFile, std::ios_base::in);
		CHECK( File.eof() == false);
		CHECK( File.GetSize() == iSize );
		CHECK( File.GetRemainingSize() == iSize );
		CHECK( File.GetRemainingSize() == iSize );
		int iCount = 0;
		for (const auto& it : File)
		{
			++iCount;
			CHECK( File.eof() == (iCount == 9)     );
			CHECK( it.starts_with("line ") == true  );
			CHECK( it.ends_with  ("\n")    == false );
		}
		CHECK( File.eof() == true );
		CHECK( iCount == 9 );
		File.close();
		CHECK( File.is_open() == false );
	}

	SECTION("KFileReader char read iterator 1")
	{
		KInFile File(sFile, std::ios_base::in);
		auto it = File.char_begin();
		for (int iCount = 0; iCount < 9; ++iCount)
		{
			CHECK( *it++ == 'l' );
			CHECK( *it   == 'i' );
			CHECK( *++it == 'n' );
			++it;
			CHECK( *it   == 'e' );
			it++;
			CHECK( *it++ == ' ' );
			CHECK( *it++ == ('1' + iCount) );
			if (iCount < 8)
			{
				CHECK( *it++ == '\n' );
			}
		}
		CHECK( it == File.char_end() );
		File.close();
		CHECK( File.is_open() == false );
	}

	SECTION("KInFile via KInStream")
	{
		std::unique_ptr<KInStream> File = std::make_unique<KInFile>(sFile);
		File->SetReaderRightTrim("");
		auto it = File->begin();
		KString s1;
		s1 = *it;
		CHECK( s1 == "line 1\n" );
		s1 = *it;
		CHECK( s1 == "line 1\n" );
		++it;
		s1 = std::move(*it);
		CHECK( s1 == "line 2\n" );
		s1 = *it;
		CHECK( s1 != "line 2\n" );
		s1 = *++it;
		CHECK( s1 == "line 3\n" );
		s1 = *it++;
		CHECK( s1 == "line 3\n" );
		s1 = *it++;
		CHECK( s1 == "line 4\n" );
		s1 = *it;
		CHECK( s1 == "line 5\n" );
		s1 = *++it;
		CHECK( s1 == "line 6\n" );
		s1 = *++it;
		CHECK( s1 == "line 7\n" );
		s1 = *++it;
		CHECK( s1 == "line 8\n" );
		s1 = *++it;
		CHECK( s1 == "line 9" );
	}

	SECTION("KFDReader test 1")
	{
		int fd = ::open(sFile.c_str(), O_RDONLY);
		KFDReader File(fd);
		KString sRead;
		CHECK( File.eof() == false);
		CHECK( File.ReadRemaining(sRead) == true );
		CHECK( sRead == sOut );
		CHECK( File.eof() == true);
		File.close();
		CHECK( File.is_open() == false );
	}

	SECTION("KFDReader read iterator 1")
	{
		int fd = ::open(sFile.c_str(), O_RDONLY);
		KFDReader File(fd);
		KString sRead;
		auto it = File.begin();
		KString s1;
		s1 = *it;
		CHECK( s1 == "line 1" );
		s1 = *it;
		CHECK( s1 == "line 1" );
		++it;
		s1 = std::move(*it);
		CHECK( s1 == "line 2" );
		s1 = *it;
		CHECK( s1 != "line 2" );
		s1 = *++it;
		CHECK( s1 == "line 3" );
		s1 = *it++;
		CHECK( s1 == "line 3" );
		s1 = *it++;
		CHECK( s1 == "line 4" );
		s1 = *it;
		CHECK( s1 == "line 5" );
		File.close();
		CHECK( File.is_open() == false );
	}

	SECTION("KFDReader read iterator 2")
	{
		int fd = ::open(sFile.c_str(), O_RDONLY);
		KFDReader File(fd);
		KString sRead;
		CHECK( File.eof() == false);
		int iCount = 0;
		for (const auto& it : File)
		{
			++iCount;
			CHECK( File.eof() == (iCount == 9)     );
			CHECK( it.starts_with("line ") == true  );
			CHECK( it.ends_with  ("\n")    == false );
		}
		CHECK( File.eof() == true );
		CHECK( iCount == 9 );
		File.close();
		CHECK( File.is_open() == false );
	}


	SECTION("KFPReader test 1")
	{
		FILE* fp = std::fopen(sFile.c_str(), "r");
		KFPReader File(fp);
		KString sRead;
		CHECK( File.eof() == false);
		CHECK( File.ReadRemaining(sRead) == true );
		CHECK( sRead == sOut );
		CHECK( File.eof() == true);
		File.close();
		CHECK( File.is_open() == false );
	}

	SECTION("KFPReader read iterator 1")
	{
		FILE* fp = std::fopen(sFile.c_str(), "r");
		KFPReader File(fp);
		KString sRead;
		auto it = File.begin();
		KString s1;
		s1 = *it;
		CHECK( s1 == "line 1" );
		s1 = *it;
		CHECK( s1 == "line 1" );
		++it;
		s1 = std::move(*it);
		CHECK( s1 == "line 2" );
		s1 = *it;
		CHECK( s1 != "line 2" );
		s1 = *++it;
		CHECK( s1 == "line 3" );
		s1 = *it++;
		CHECK( s1 == "line 3" );
		s1 = *it++;
		CHECK( s1 == "line 4" );
		s1 = *it;
		CHECK( s1 == "line 5" );
		File.close();
		CHECK( File.is_open() == false );
	}

	SECTION("KFPReader read iterator 2")
	{
		FILE* fp = std::fopen(sFile.c_str(), "r");
		KFPReader File(fp);
		File.SetReaderRightTrim("\n");
		KString sRead;
		CHECK( File.eof() == false);
		int iCount = 0;
		for (const auto& it : File)
		{
			++iCount;
			CHECK( File.eof() == (iCount == 9)     );
			CHECK( it.starts_with("line ") == true  );
			CHECK( it.ends_with  ("\n")    == false );
		}
		CHECK( File.eof() == true );
		CHECK( iCount == 9 );
		File.close();
		CHECK( File.is_open() == false );
	}


	SECTION("KFile read all")
	{
		KInFile File(sFile);
		KString sRead;
		CHECK( File.GetContent(sRead) == true );
		CHECK( sRead == sOut );
	}

	SECTION("KFile read iterator 1")
	{
		KInFile File(sFile);
		auto it = File.begin();
		KString s1;
		s1 = *it;
		CHECK( s1 == "line 1" );
		s1 = *it;
		CHECK( s1 == "line 1" );
		++it;
		s1 = std::move(*it);
		CHECK( s1 == "line 2" );
		s1 = *it;
		CHECK( s1 != "line 2" );
		s1 = *++it;
		CHECK( s1 == "line 3" );
		s1 = *it++;
		CHECK( s1 == "line 3" );
		s1 = *it++;
		CHECK( s1 == "line 4" );
		s1 = *it;
		CHECK( s1 == "line 5" );

	}

	SECTION("KFile read iterator 2")
	{
		KInFile File(sFile);
		for (const auto& it : File)
		{
			CHECK( it.starts_with("line ") == true );
		}
	}

	SECTION("readline with limit")
	{
		KInFile File(sFile);
		File.SetReaderEndOfLine('|');
		File.SetReaderRightTrim("|");
		auto sLine = File.ReadLine(0);
		CHECK ( sLine.size() == 0 );
		sLine = File.ReadLine(1);
		CHECK ( sLine.size() == 1 );
		sLine = File.ReadLine(20);
		CHECK ( sLine.size() == 20 );
		sLine = File.ReadLine();
		CHECK ( sLine.size() == 41 );
		File.close();

		File.open(sFile);
		File.SetReaderEndOfLine('|');
		File.SetReaderRightTrim("");
		sLine = File.ReadLine(0);
		CHECK ( sLine.size() == 0 );
		sLine = File.ReadLine(1);
		CHECK ( sLine.size() == 1 );
		sLine = File.ReadLine(20);
		CHECK ( sLine.size() == 20 );
		sLine = File.ReadLine();
		CHECK ( sLine.size() == 41 );
	}

	SECTION("move")
	{
		static_assert(std::is_move_constructible<std::ifstream>::value, "std::ifstream has to be move constructible");

		{
			std::ifstream F1;
			F1.open(sFile.c_str());
			CHECK ( F1.is_open() );

			auto F2 = std::move(F1);
			CHECK ( F2.is_open() );

			KInStream instream(F2);
			KInStream instream2 = std::move(instream);
			KInStream& instream3 = instream2;
			auto s = instream2.ReadLine();
			CHECK ( s == "line 1" );
		}
		{
			KReader<std::ifstream> File(sFile);
			CHECK ( File.is_open() );
			auto s = File.ReadLine();
			CHECK ( s == "line 1" );
			auto File2 = std::move(File);
			CHECK ( File2.is_open() );
			s = File2.ReadLine();
			CHECK ( s == "line 2" );
			File2.close();
		}
		{
			KInFile InFile(sFile);
			CHECK ( InFile.is_open() );
			auto s = InFile.ReadLine();
			CHECK ( s == "line 1" );
			auto InFile2 = std::move(InFile);
			CHECK ( InFile2.is_open() );
			s = InFile2.ReadLine();
			CHECK ( s == "line 2" );
			InFile2.close();
		}
		{
			KInFile InFile(sFile);
			CHECK ( InFile.is_open() );
			auto s = InFile.ReadLine();
			CHECK ( s == "line 1" );
			KInStream InStream(InFile.InStream());
			CHECK ( InStream.Good() );
			s = InStream.ReadLine();
			CHECK ( s == "line 2" );
			auto InStream2 = std::move(InStream);
			CHECK ( InStream2.Good() );
			s = InStream2.ReadLine();
			CHECK ( s == "line 3" );
			auto InFile2 = std::move(InFile);
			CHECK ( InFile2.is_open() );
			s = InFile2.ReadLine();
			CHECK ( s == "line 4" );
			InFile2.close();
		}
	}

	SECTION("Seek")
	{
		KString sFile = kFormat("{}{}seek-tests", TempDir.Name(), kDirSep);
		kWriteFile(sFile, "0123456789012345678901234567890123456789012345678901234567890123456789");
		KInFile File(sFile);
		KString sBuffer;

		CHECK ( kGetReadPosition(File)     == 0    );
		CHECK ( kSetReadPosition(File, 55) == true );
		CHECK ( kGetReadPosition(File)     == 55   );
		CHECK ( kReadAll(File, false, 10)  == "5678901234" );
		CHECK ( kGetReadPosition(File)     == 65   );
		CHECK ( kRewind(File, 5)           == true );
		CHECK ( kGetReadPosition(File)     == 60   );
		CHECK ( kForward(File, 5)          == true );
		CHECK ( kGetReadPosition(File)     == 65   );
		CHECK ( kForward(File)             == true );
		CHECK ( kGetReadPosition(File)     == 70   );
		CHECK ( kRewind(File)              == true );
		CHECK ( kGetReadPosition(File)     == 0    );

		CHECK ( File.GetReadPosition()     == 0    );
		CHECK ( File.SetReadPosition(54)   == true );
		CHECK ( kGetReadPosition(File)     == 54   );
		CHECK ( File.Read(sBuffer, 10)     == 10   );
		CHECK ( sBuffer == "4567890123" );
		CHECK ( File.GetReadPosition()     == 64   );
		CHECK ( File.Rewind(5)             == true );
		CHECK ( File.GetReadPosition()     == 59   );
		CHECK ( File.Forward(5)            == true );
		CHECK ( File.GetReadPosition()     == 64   );
		CHECK ( File.Forward()             == true );
		CHECK ( File.GetReadPosition()     == 70   );
		CHECK ( File.Rewind()              == true );
		CHECK ( File.GetReadPosition()     == 0    );
	}

	SECTION("kGoToLine forward")
	{
		// 5 lines: "aaa\nbbb\nccc\nddd\neee"
		// line starts at byte: 0, 4, 8, 12, 16
		KString sPath = kFormat("{}{}gotoline-tests", TempDir.Name(), kDirSep);
		kWriteFile(sPath, "aaa\nbbb\nccc\nddd\neee");
		KInFile File(sPath);

		KString sLine;

		CHECK ( kGoToLine(File, 0) == true  );
		CHECK ( kGetReadPosition(File) == 0 );
		kReadLine(File, sLine);
		CHECK ( sLine == "aaa" );

		CHECK ( kGoToLine(File, 1) == true  );
		CHECK ( kGetReadPosition(File) == 4 );
		File.ReadLine(sLine);
		CHECK ( sLine == "bbb" );

		CHECK ( kGoToLine(File, 2) == true  );
		CHECK ( kGetReadPosition(File) == 8 );
		kReadLine(File, sLine);
		CHECK ( sLine == "ccc" );

		CHECK ( kGoToLine(File, 3) == true  );
		CHECK ( kGetReadPosition(File) == 12 );
		File.ReadLine(sLine);
		CHECK ( sLine == "ddd" );

		CHECK ( kGoToLine(File, 4) == true  );
		CHECK ( kGetReadPosition(File) == 16 );
		kReadLine(File, sLine);
		CHECK ( sLine == "eee" );

		CHECK ( kGoToLine(File, 5) == false );
	}

	SECTION("kGoToLine backward")
	{
		KString sPath = kFormat("{}{}gotoline-back-tests", TempDir.Name(), kDirSep);
		kWriteFile(sPath, "aaa\nbbb\nccc\nddd\neee");
		KInFile File(sPath);

		KString sLine;

		// line 0 from end = last line ("eee") at pos 16
		CHECK ( kGoToLine(File, 0, true) == true  );
		CHECK ( kGetReadPosition(File) == 16 );
		kReadLine(File, sLine);
		CHECK ( sLine == "eee" );

		// line 1 from end = "ddd" at pos 12
		CHECK ( kGoToLine(File, 1, true) == true  );
		CHECK ( kGetReadPosition(File) == 12 );
		File.ReadLine(sLine);
		CHECK ( sLine == "ddd" );

		// line 2 from end = "ccc" at pos 8
		CHECK ( kGoToLine(File, 2, true) == true  );
		CHECK ( kGetReadPosition(File) == 8 );
		kReadLine(File, sLine);
		CHECK ( sLine == "ccc" );

		// line 3 from end = "bbb" at pos 4
		CHECK ( kGoToLine(File, 3, true) == true  );
		CHECK ( kGetReadPosition(File) == 4 );
		File.ReadLine(sLine);
		CHECK ( sLine == "bbb" );

		// line 4 from end = "aaa" at pos 0
		CHECK ( kGoToLine(File, 4, true) == true  );
		CHECK ( kGetReadPosition(File) == 0 );
		kReadLine(File, sLine);
		CHECK ( sLine == "aaa" );

		// line 5 from end = out of range
		CHECK ( kGoToLine(File, 5, true) == false );
	}

	SECTION("kMoveToLine forward")
	{
		KString sPath = kFormat("{}{}movetoline-tests", TempDir.Name(), kDirSep);
		kWriteFile(sPath, "aaa\nbbb\nccc\nddd\neee");
		KInFile File(sPath);

		KString sLine;

		// move 0 lines = stay at current position
		CHECK ( kMoveToLine(File, 0) == true );
		CHECK ( kGetReadPosition(File) == 0 );
		kReadLine(File, sLine);
		CHECK ( sLine == "aaa" );

		// move forward 2 lines from start
		kRewind(File);
		CHECK ( kMoveToLine(File, 2) == true );
		CHECK ( kGetReadPosition(File) == 8 );
		File.ReadLine(sLine);
		CHECK ( sLine == "ccc" );

		// move forward 1 more line (ReadLine consumed up to pos 12)
		CHECK ( kMoveToLine(File, 1) == true );
		CHECK ( kGetReadPosition(File) == 16 );
		kReadLine(File, sLine);
		CHECK ( sLine == "eee" );

		// try to move forward from last line - should fail
		CHECK ( kGoToLine(File, 4) == true );
		CHECK ( kMoveToLine(File, 2) == false );
	}

	SECTION("kMoveToLine backward")
	{
		KString sPath = kFormat("{}{}movetoline-back-tests", TempDir.Name(), kDirSep);
		kWriteFile(sPath, "aaa\nbbb\nccc\nddd\neee");
		KInFile File(sPath);

		KString sLine;

		// seek to end, then backward 0 = seek to end (special case)
		kForward(File);
		CHECK ( kMoveToLine(File, 0, true) == true );
		CHECK ( kGetReadPosition(File) == 19 );

		// seek to end, then backward 1 = start of last line
		kForward(File);
		CHECK ( kMoveToLine(File, 1, true) == true );
		CHECK ( kGetReadPosition(File) == 16 );
		kReadLine(File, sLine);
		CHECK ( sLine == "eee" );

		// seek to end, then backward 3
		kForward(File);
		CHECK ( kMoveToLine(File, 3, true) == true );
		CHECK ( kGetReadPosition(File) == 8 );
		File.ReadLine(sLine);
		CHECK ( sLine == "ccc" );

		// from beginning, backward should fail
		kRewind(File);
		CHECK ( kMoveToLine(File, 1, true) == false );
	}

	SECTION("kGoToLine with trailing newline")
	{
		// file ends with newline: "aaa\nbbb\nccc\n"
		// lines: "aaa", "bbb", "ccc", and arguably an empty trailing line
		KString sPath = kFormat("{}{}gotoline-trailing-tests", TempDir.Name(), kDirSep);
		kWriteFile(sPath, "aaa\nbbb\nccc\n");
		KInFile File(sPath);

		KString sLine;

		CHECK ( kGoToLine(File, 0) == true );
		CHECK ( kGetReadPosition(File) == 0 );
		kReadLine(File, sLine);
		CHECK ( sLine == "aaa" );

		CHECK ( kGoToLine(File, 2) == true );
		CHECK ( kGetReadPosition(File) == 8 );
		File.ReadLine(sLine);
		CHECK ( sLine == "ccc" );

		CHECK ( kGoToLine(File, 3) == true );
		CHECK ( kGetReadPosition(File) == 12 );
		kReadLine(File, sLine);
		CHECK ( sLine == "" );

		// from end, line 0 = empty trailing content at pos 12
		CHECK ( kGoToLine(File, 0, true) == true );
		CHECK ( kGetReadPosition(File) == 12 );
		File.ReadLine(sLine);
		CHECK ( sLine == "" );

		// from end, line 1 = "ccc" at pos 8
		CHECK ( kGoToLine(File, 1, true) == true );
		CHECK ( kGetReadPosition(File) == 8 );
		kReadLine(File, sLine);
		CHECK ( sLine == "ccc" );
	}

	SECTION("kGoToLine single line")
	{
		KString sPath = kFormat("{}{}gotoline-single-tests", TempDir.Name(), kDirSep);
		kWriteFile(sPath, "hello");
		KInFile File(sPath);

		KString sLine;

		CHECK ( kGoToLine(File, 0) == true );
		CHECK ( kGetReadPosition(File) == 0 );
		kReadLine(File, sLine);
		CHECK ( sLine == "hello" );

		CHECK ( kGoToLine(File, 1) == false );

		CHECK ( kGoToLine(File, 0, true) == true );
		CHECK ( kGetReadPosition(File) == 0 );
		File.ReadLine(sLine);
		CHECK ( sLine == "hello" );

		CHECK ( kGoToLine(File, 1, true) == false );
	}

	SECTION("kGoToLine empty file")
	{
		KString sPath = kFormat("{}{}gotoline-empty-tests", TempDir.Name(), kDirSep);
		kWriteFile(sPath, "");
		KInFile File(sPath);

		CHECK ( kGoToLine(File, 0) == true );
		CHECK ( kGetReadPosition(File) == 0 );

		CHECK ( kGoToLine(File, 1) == false );
	}

	SECTION("KInStream::Read with count")
	{
		// exercises the resize_and_overwrite path in KInStream::Read
		KString sPath = kFormat("{}{}read-count-tests", TempDir.Name(), kDirSep);
		kWriteFile(sPath, "abcdefghijklmnopqrstuvwxyz");
		KInFile File(sPath);

		KString sBuffer;
		auto iRead = File.Read(sBuffer, 10);
		CHECK ( iRead == 10 );
		CHECK ( sBuffer.size() == 10 );
		CHECK ( sBuffer == "abcdefghij" );

		// append more
		iRead = File.Read(sBuffer, 5);
		CHECK ( iRead == 5 );
		CHECK ( sBuffer.size() == 15 );
		CHECK ( sBuffer == "abcdefghijklmno" );

		// read beyond remaining content
		iRead = File.Read(sBuffer, 100);
		CHECK ( iRead == 11 );
		CHECK ( sBuffer.size() == 26 );
		CHECK ( sBuffer == "abcdefghijklmnopqrstuvwxyz" );
	}

	SECTION("KInStream::Read SSO transition")
	{
		// regression test: reading 16-29 bytes from a fresh (SSO) buffer
		// triggers the libstdc++ resize_and_overwrite growth factor bug
		// where _M_create() modifies the count parameter by reference,
		// causing size() to return the allocated capacity (30) instead
		// of the requested size (20)
		KString sPath = kFormat("{}{}read-sso-transition", TempDir.Name(), kDirSep);
		kWriteFile(sPath, "abcdefghijklmnopqrstuvwxyz0123");
		KInFile File(sPath);

		KString sBuffer;
		auto iRead = File.Read(sBuffer, 20);
		CHECK ( iRead == 20 );
		CHECK ( sBuffer.size() == 20 );
		CHECK ( sBuffer == "abcdefghijklmnopqrst" );
	}

	SECTION("KInStream::Read large")
	{
		// exercises resize_and_overwrite with a buffer beyond SSO
		KString sPath = kFormat("{}{}read-large-tests", TempDir.Name(), kDirSep);
		KString sExpected;
		for (int i = 0; i < 100; ++i)
		{
			sExpected += "0123456789";
		}
		kWriteFile(sPath, sExpected);
		KInFile File(sPath);

		KString sBuffer;
		auto iRead = File.Read(sBuffer, 1000);
		CHECK ( iRead == 1000 );
		CHECK ( sBuffer == sExpected );
	}

	SECTION("kReadAll from file")
	{
		// exercises the resize_and_overwrite path in kAppendAll
		KString sPath = kFormat("{}{}readall-tests", TempDir.Name(), kDirSep);
		kWriteFile(sPath, "the quick brown fox");

		KString sContent = kReadAll(sPath);
		CHECK ( sContent == "the quick brown fox" );
	}

	SECTION("kAppendAll preserves existing content")
	{
		KString sPath = kFormat("{}{}appendall-tests", TempDir.Name(), kDirSep);
		kWriteFile(sPath, " jumps over the lazy dog");

		KString sContent = "the quick brown fox";
		KInFile File(sPath);
		kAppendAll(File.istream(), sContent, true);
		CHECK ( sContent == "the quick brown fox jumps over the lazy dog" );
	}

	SECTION("kReadText")
	{
		// "A é € 😀 text" in every encoding a byte order mark can announce
		const KString sText("A\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80 text\n");

		struct Test { KStringView sName; KString sBytes; };

		std::vector<Test> Tests
		{
			{ "utf8",     sText                                                   },
			{ "utf8-bom", KString("\xEF\xBB\xBF") + sText                         },
			{ "utf16le",  kutf::Encode<KString>(sText, kutf::Encoding::UTF16LE)   },
			{ "utf16be",  kutf::Encode<KString>(sText, kutf::Encoding::UTF16BE)   },
			{ "utf32le",  kutf::Encode<KString>(sText, kutf::Encoding::UTF32LE)   },
			{ "utf32be",  kutf::Encode<KString>(sText, kutf::Encoding::UTF32BE)   },
		};

		for (auto& Test : Tests)
		{
			INFO ( Test.sName );

			KString sPath = kFormat("{}{}readtext-{}", TempDir.Name(), kDirSep, Test.sName);
			CHECK ( kWriteFile(sPath, Test.sBytes) == true );

			KString sContent = "stale";
			CHECK ( kReadText(sPath, sContent) == true );
			CHECK ( sContent == sText );
			CHECK ( kReadText(sPath) == sText );

			KInFile File(sPath);
			CHECK ( File.ReadText() == sText );
		}

		// the encoding comes from the byte order mark at the start of the stream, the text from its position
		{
			// the UTF-16 LE file, positioned behind the BOM and the first character
			KInFile File(kFormat("{}{}readtext-utf16le", TempDir.Name(), kDirSep));
			for (int i = 0; i < 4; ++i) CHECK ( File.Read() != EOF );
			CHECK ( File.GetReadPosition() == 4 );
			CHECK ( File.ReadText() == sText.substr(1) );

			// at the start the BOM is skipped, also after a first look at it that left it in place
			KInFile File2(kFormat("{}{}readtext-utf8-bom", TempDir.Name(), kDirSep));
			CHECK ( kGetBOM(File2, false) == kutf::Encoding::UTF8 );
			CHECK ( File2.GetReadPosition() == 0 );
			CHECK ( File2.ReadText() == sText );

			// read to the end: nothing is left
			KInFile File3(kFormat("{}{}readtext-utf16be", TempDir.Name(), kDirSep));
			CHECK ( File3.ReadText() == sText );
			CHECK ( File3.ReadText().empty() );

			// a seekable string stream, wrapped into a KInStream, behaves like the file
			KSeekableIStringStream StringStream(Tests[2].sBytes);
			KInStream siss(StringStream);
			for (int i = 0; i < 4; ++i) CHECK ( siss.Read() != EOF );
			CHECK ( siss.ReadText() == sText.substr(1) );

			// the seekable string stream keeps its position across the size query of ReadRemaining()
			KSeekableIStringStream StringStream2(Tests[0].sBytes);
			KInStream siss2(StringStream2);
			CHECK ( siss2.Read() == 'A' );
			CHECK ( siss2.ReadRemaining() == sText.substr(1) );
		}

		// a stream that cannot seek is examined where it is: at its start when nothing was read before
		{
			KInStringStream iss(Tests[2].sBytes);
			CHECK ( iss.GetReadPosition() == -1 );
			CHECK ( iss.ReadText() == sText );
		}

		// a given encoding is taken as it is, nothing is probed or skipped
		{
			KString sPath = kFormat("{}{}readtext-utf16le-nobom", TempDir.Name(), kDirSep);
			kWriteFile(sPath, kutf::Encode<KString>(sText, kutf::Encoding::UTF16LE, /*bWithBOM*/false));
			CHECK ( kReadText(sPath) != sText ); // without a BOM the bytes count as UTF-8, which they are not
			CHECK ( kReadText(sPath, KString::npos, kutf::Encoding::UTF16LE) == sText );

			KString sContent;
			CHECK ( kReadText(sPath, sContent, KString::npos, kutf::Encoding::UTF16LE) == true );
			CHECK ( sContent == sText );

			KInFile File(sPath);
			CHECK ( File.ReadText(kutf::Encoding::UTF16LE) == sText );

			// with the BOM in the file and the encoding given, the BOM stays in the text as U+FEFF
			KInFile File2(kFormat("{}{}readtext-utf16le", TempDir.Name(), kDirSep));
			CHECK ( File2.ReadText(kutf::Encoding::UTF16LE) == KString("\xEF\xBB\xBF") + sText );
		}

		// UTF-8 without BOM: the same as kReadAll()
		{
			KString sPath = kFormat("{}{}readtext-utf8", TempDir.Name(), kDirSep);
			CHECK ( kReadText(sPath) == kReadAll(sPath) );
		}

		// a BOM alone is an empty text
		{
			KString sPath = kFormat("{}{}readtext-bom-only", TempDir.Name(), kDirSep);
			kWriteFile(sPath, KString("\xFF\xFE"));
			KString sContent = "stale";
			CHECK ( kReadText(sPath, sContent) == true );
			CHECK ( sContent.empty() );
		}

		// a truncated UTF-16 file is no text
		{
			KString sPath = kFormat("{}{}readtext-truncated", TempDir.Name(), kDirSep);
			kWriteFile(sPath, KString("\xFF\xFE" "A\x00" "B", 5));
			KString sContent = "stale";
			CHECK ( kReadText(sPath, sContent) == false );
			CHECK ( sContent.empty() );
		}

		// a missing file
		{
			KString sContent = "stale";
			CHECK ( kReadText(TempDir.Name() + "/readtext-missing", sContent) == false );
			CHECK ( sContent.empty() );
		}
	}
}

TEST_CASE("kReadSome from a stream")
{
	SECTION("what the buffer of the stream holds, then the end")
	{
		std::istringstream iss("abcdef");
		std::array<char, 4> Buffer;

		auto iRead = kReadSome(iss, Buffer.data(), Buffer.size());
		CHECK ( KStringView(Buffer.data(), iRead) == "abcd" );
		CHECK_FALSE ( iss.eof() );

		iRead = kReadSome(iss, Buffer.data(), Buffer.size());
		CHECK ( KStringView(Buffer.data(), iRead) == "ef" );

		CHECK ( kReadSome(iss, Buffer.data(), Buffer.size()) == 0 );
		CHECK ( iss.eof() );
		CHECK ( kReadSome(iss, Buffer.data(), 0) == 0 );
	}

#ifndef DEKAF2_IS_WINDOWS
	SECTION("it does not wait for more input than has arrived")
	{
		std::array<int, 2> Pipe;
		REQUIRE ( ::pipe(Pipe.data()) == 0 );

		KFDReader Reader(Pipe[0]);

		REQUIRE ( ::write(Pipe[1], "abc", 3) == 3 );

		// the write end stays open - kRead() would wait here for 100 chars
		std::array<char, 100> Buffer;
		auto iRead = kReadSome(Reader.istream(), Buffer.data(), Buffer.size());
		CHECK ( KStringView(Buffer.data(), iRead) == "abc" );

		REQUIRE ( ::write(Pipe[1], "de", 2) == 2 );
		::close(Pipe[1]);

		iRead = kReadSome(Reader.istream(), Buffer.data(), Buffer.size());
		CHECK ( KStringView(Buffer.data(), iRead) == "de" );
		CHECK ( kReadSome(Reader.istream(), Buffer.data(), Buffer.size()) == 0 );

		Reader.close();
	}
#endif
}

TEST_CASE("a seek that fails leaves the read position")
{
	// every 8 bytes of the text hold their own offset
	KString sPlain;

	for (std::size_t i = 0; i < 20000; ++i)
	{
		sPlain += kFormat("{:07}\n", i * 8);
	}

	KString sCompressed;

	{
		KGZip Compressor(sCompressed);
		Compressor.Write(sPlain);
	}

	// the offset that the next 8 bytes of the stream tell
	auto NextOffset = [](KInStream& Stream) -> std::size_t
	{
		char Buffer[8];

		if (Stream.Read(Buffer, sizeof(Buffer)) != sizeof(Buffer))
		{
			return KString::npos;
		}

		return KStringView(Buffer, 7).UInt64();
	};

	SECTION("a stream that decompresses cannot seek")
	{
		// with the read position at the start of what the stream has buffered, in its
		// middle, and with a target inside and outside of it
		for (std::size_t iRead : { std::size_t(0), std::size_t(512), std::size_t(8000) })
		{
			for (std::size_t iCount : { std::size_t(8), std::size_t(512), std::size_t(4096), std::size_t(100000) })
			{
				KUnGZip Stream(sCompressed);
				KString sSkip;

				REQUIRE ( Stream.Read(sSkip, iRead) == iRead );

				INFO ( iRead  );
				INFO ( iCount );

				CHECK_FALSE ( kForward(Stream.istream(), iCount) );
				CHECK ( NextOffset(Stream) == iRead );

				CHECK_FALSE ( kRewind(Stream.istream(), std::min(iCount, iRead)) );
				CHECK ( NextOffset(Stream) == iRead + 8 );

				CHECK_FALSE ( kSetReadPosition(Stream.istream(), iCount) );
				CHECK ( NextOffset(Stream) == iRead + 16 );

				CHECK_FALSE ( kForward(Stream.istream()) );
				CHECK ( NextOffset(Stream) == iRead + 24 );

				CHECK_FALSE ( kGoToLine(Stream.istream(), 3, false) );
				CHECK ( NextOffset(Stream) == iRead + 32 );

				CHECK ( kGetSize(Stream.istream(), false) < 0 );
				CHECK ( NextOffset(Stream) == iRead + 40 );
			}
		}
	}

	SECTION("a stream that can seek still does")
	{
		std::istringstream Source(std::string(sPlain.data(), sPlain.size()));
		KInStream          Stream(Source);

		CHECK ( kForward(Stream.istream(), 512) );
		CHECK ( NextOffset(Stream) == 512 );

		CHECK ( kRewind(Stream.istream(), 16) );
		CHECK ( NextOffset(Stream) == 504 );

		CHECK ( kSetReadPosition(Stream.istream(), 8000) );
		CHECK ( NextOffset(Stream) == 8000 );
	}
}

namespace {

// a source in memory that hands out at most iChunk characters per call and counts the calls
struct ChunkSource
{
	KStringView sData;
	std::size_t iChunk;
	std::size_t iCalls;
};

std::streamsize ChunkReader(void* pBuffer, std::streamsize iCount, void* pSource)
{
	auto& Source = *static_cast<ChunkSource*>(pSource);
	auto  iRead  = std::min({ static_cast<std::size_t>(iCount), Source.sData.size(), Source.iChunk });

	std::memcpy(pBuffer, Source.sData.data(), iRead);
	Source.sData.remove_prefix(iRead);
	++Source.iCalls;

	return static_cast<std::streamsize>(iRead);
}

// a stream buffer without a get area: every character is a virtual call
class UnbufferedStreamBuf : public std::streambuf
{
public:

	UnbufferedStreamBuf(KStringView sData)
	: m_sData(sData)
	{
	}

protected:

	virtual int_type underflow() override
	{
		return m_sData.empty() ? traits_type::eof() : traits_type::to_int_type(m_sData.front());
	}

	virtual int_type uflow() override
	{
		if (m_sData.empty())
		{
			return traits_type::eof();
		}

		auto ch = m_sData.front();
		m_sData.remove_prefix(1);

		return traits_type::to_int_type(ch);
	}

private:

	KStringView m_sData;
};

// The lines kReadLine() has to return for sData without trimming: each line ends with its
// delimiter, and a line longer than iMaxRead comes in parts of iMaxRead characters.
std::vector<KString> ExpectedLines(KStringView sData, std::size_t iMaxRead, char chDelimiter)
{
	std::vector<KString> Lines;

	while (!sData.empty())
	{
		auto sPart = sData.substr(0, iMaxRead);
		auto iPos  = sPart.find(chDelimiter);

		if (iPos != KStringView::npos)
		{
			sPart = sPart.substr(0, iPos + 1);
		}

		Lines.push_back(sPart);
		sData.remove_prefix(sPart.size());
	}

	return Lines;
}

// reads Stream to its end with kReadLine()
std::vector<KString> ReadLines(std::istream& Stream, std::size_t iMaxRead, char chDelimiter)
{
	std::vector<KString> Lines;
	KString sLine;

	while (kReadLine(Stream, sLine, "", "", chDelimiter, iMaxRead))
	{
		Lines.push_back(sLine);
	}

	return Lines;
}

} // end of anonymous namespace

TEST_CASE("kReadLine from stream buffers")
{
	// lines of lengths around the buffer size of KInStreamBuf, empty lines, CR LF
	KString sText;

	for (std::size_t iLength : { 0, 1, 2, 0, 7, 8, 100, 254, 255, 256, 257, 300, 600 })
	{
		for (std::size_t i = 0; i < iLength; ++i)
		{
			sText += static_cast<char>('a' + (i + iLength) % 26);
		}

		sText += (iLength % 2) ? "\r\n" : "\n";
	}

	SECTION("all buffer sizes and limits")
	{
		// with and without a delimiter at the end
		for (KStringView sData : { KStringView(sText), KStringView(sText).substr(0, sText.size() - 1) })
		{
			for (std::size_t iMaxRead : { npos, std::size_t(1), std::size_t(2), std::size_t(3), std::size_t(7), std::size_t(255), std::size_t(256), std::size_t(257), std::size_t(258), std::size_t(1000) })
			{
				INFO ( sData.size() );
				INFO ( iMaxRead );

				auto Expected = ExpectedLines(sData, iMaxRead, '\n');

				{
					KInStringStreamBuf Buf(sData);
					std::istream Stream(&Buf);
					CHECK ( ReadLines(Stream, iMaxRead, '\n') == Expected );
					CHECK ( Stream.eof() );
				}

				{
					std::istringstream Stream(std::string(sData.data(), sData.size()));
					CHECK ( ReadLines(Stream, iMaxRead, '\n') == Expected );
					CHECK ( Stream.eof() );
				}

				{
					UnbufferedStreamBuf Buf(sData);
					std::istream Stream(&Buf);
					CHECK ( ReadLines(Stream, iMaxRead, '\n') == Expected );
					CHECK ( Stream.eof() );
				}

				for (std::size_t iChunk : { 1, 2, 3, 100, 256, 4096 })
				{
					INFO ( iChunk );

					ChunkSource Source { sData, iChunk, 0 };
					KInStreamBuf Buf(&ChunkReader, &Source);
					std::istream Stream(&Buf);
					CHECK ( ReadLines(Stream, iMaxRead, '\n') == Expected );
					CHECK ( Stream.eof() );
				}
			}
		}
	}

	SECTION("trimming")
	{
		for (std::size_t iChunk : { 1, 2, 3, 4, 5, 100 })
		{
			INFO ( iChunk );

			KStringView sData("one\r\ntwo\n\n  four \r\nlast");

			{
				ChunkSource Source { sData, iChunk, 0 };
				KInStreamBuf Buf(&ChunkReader, &Source);
				std::istream Stream(&Buf);
				KString sLine;

				// the default: only the delimiter is removed
				for (KStringView sExpected : { "one\r", "two", "", "  four \r", "last" })
				{
					CHECK ( kReadLine(Stream, sLine) );
					CHECK ( sLine == sExpected );
				}

				CHECK_FALSE ( kReadLine(Stream, sLine) );
				CHECK ( sLine == "" );
			}

			{
				ChunkSource Source { sData, iChunk, 0 };
				KInStreamBuf Buf(&ChunkReader, &Source);
				std::istream Stream(&Buf);
				KString sLine;

				// white space and line ends on the right, blanks on the left
				for (KStringView sExpected : { "one", "two", "", "four", "last" })
				{
					CHECK ( kReadLine(Stream, sLine, " \r\n", " ") );
					CHECK ( sLine == sExpected );
				}

				CHECK_FALSE ( kReadLine(Stream, sLine, " \r\n", " ") );
			}

			{
				// a right trim without the delimiter keeps the delimiter
				ChunkSource Source { sData, iChunk, 0 };
				KInStreamBuf Buf(&ChunkReader, &Source);
				std::istream Stream(&Buf);
				KString sLine;

				CHECK ( kReadLine(Stream, sLine, "\r") );
				CHECK ( sLine == "one\r\n" );
				CHECK ( kReadLine(Stream, sLine, "\r") );
				CHECK ( sLine == "two\n" );
			}
		}
	}

	SECTION("other delimiters and all byte values")
	{
		// all byte values, and each of them as the delimiter
		KString sBytes;

		for (int i = 0; i < 3; ++i)
		{
			for (int ch = 0; ch < 256; ++ch)
			{
				sBytes += static_cast<char>(ch);
			}
		}

		for (int ch : { 0, 1, 10, 124, 127, 128, 200, 255 })
		{
			auto chDelimiter = static_cast<char>(ch);
			INFO ( ch );

			auto Expected = ExpectedLines(sBytes, npos, chDelimiter);

			{
				KInStringStreamBuf Buf(sBytes);
				std::istream Stream(&Buf);
				CHECK ( ReadLines(Stream, npos, chDelimiter) == Expected );
			}

			{
				UnbufferedStreamBuf Buf(sBytes);
				std::istream Stream(&Buf);
				CHECK ( ReadLines(Stream, npos, chDelimiter) == Expected );
			}

			for (std::size_t iChunk : { 1, 7, 256 })
			{
				ChunkSource Source { sBytes, iChunk, 0 };
				KInStreamBuf Buf(&ChunkReader, &Source);
				std::istream Stream(&Buf);
				CHECK ( ReadLines(Stream, 100000, chDelimiter) == Expected );
			}
		}
	}

	SECTION("the source is not asked for more than a line needs")
	{
		// a socket would wait in a read that is not needed
		ChunkSource Source { "abc\ndefgh\nij", 4, 0 };
		KInStreamBuf Buf(&ChunkReader, &Source);
		std::istream Stream(&Buf);
		KString sLine;

		CHECK ( kReadLine(Stream, sLine) );
		CHECK ( sLine == "abc" );
		CHECK ( Source.iCalls == 1 );

		// a limit that ends the line inside of the buffer, and at its end
		CHECK ( kReadLine(Stream, sLine, "\n", "", '\n', 2) );
		CHECK ( sLine == "de" );
		CHECK ( Source.iCalls == 2 );

		CHECK ( kReadLine(Stream, sLine, "\n", "", '\n', 2) );
		CHECK ( sLine == "fg" );
		CHECK ( Source.iCalls == 2 );

		CHECK ( kReadLine(Stream, sLine, "\n", "", '\n', 0) );
		CHECK ( sLine == "" );
		CHECK ( Source.iCalls == 2 );

		CHECK ( kReadLine(Stream, sLine) );
		CHECK ( sLine == "h" );
		CHECK ( Source.iCalls == 3 );

		// the last line has no delimiter: it ends where the source has no more input
		CHECK ( kReadLine(Stream, sLine) );
		CHECK ( sLine == "ij" );
		CHECK ( Stream.eof() );
		CHECK ( Source.iCalls == 4 );

		CHECK_FALSE ( kReadLine(Stream, sLine) );
		CHECK ( Source.iCalls == 4 );
	}

	SECTION("a stream without a stream buffer")
	{
		std::istream Stream(nullptr);
		KString sLine("x");
		CHECK_FALSE ( kReadLine(Stream, sLine) );
		CHECK ( sLine == "" );
	}
}
