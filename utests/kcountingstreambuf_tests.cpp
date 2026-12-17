#include "catch.hpp"

#include <dekaf2/io/streams/kcountingstreambuf.h>
#include <dekaf2/io/streams/kinstringstream.h>
#include <dekaf2/io/streams/koutstringstream.h>
#include <dekaf2/io/streams/kstreambuf.h>
#include <dekaf2/io/readwrite/kreader.h>
#include <algorithm>
#include <array>
#include <cstring>
#include <iterator>
#include <sstream>

using namespace dekaf2;

namespace {

// every byte value, twice, so that 0xff is followed by more input
KString AllBytes()
{
	KString sBytes;
	for (int iRound = 0; iRound < 2; ++iRound)
	{
		for (int ch = 0; ch < 256; ++ch)
		{
			sBytes += static_cast<char>(ch);
		}
	}
	return sBytes;
}

// a source in memory that hands out at most iChunk characters per call
struct ChunkSource
{
	KStringView sData;
	std::size_t iChunk;
};

std::streamsize ChunkReader(void* pBuffer, std::streamsize iCount, void* pSource)
{
	auto& Source = *static_cast<ChunkSource*>(pSource);
	auto  iRead  = std::min({ static_cast<std::size_t>(iCount), Source.sData.size(), Source.iChunk });

	std::memcpy(pBuffer, Source.sData.data(), iRead);
	Source.sData.remove_prefix(iRead);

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

// calls Test with streams of all kinds of stream buffers over sInput
template<class Function>
void WithAllStreams(KStringView sInput, Function Test)
{
	{
		INFO ( "KInStringStreamBuf" );
		KInStringStreamBuf Buf(sInput);
		std::istream Stream(&Buf);
		Test(Stream);
	}

	{
		INFO ( "std::istringstream" );
		std::istringstream Stream(std::string(sInput.data(), sInput.size()));
		Test(Stream);
	}

	{
		INFO ( "UnbufferedStreamBuf" );
		UnbufferedStreamBuf Buf(sInput);
		std::istream Stream(&Buf);
		Test(Stream);
	}

	for (std::size_t iChunk : { 1, 2, 3, 7, 100, 4096 })
	{
		INFO ( "KInStreamBuf" );
		INFO ( iChunk );
		ChunkSource Source { sInput, iChunk };
		KInStreamBuf Buf(&ChunkReader, &Source);
		std::istream Stream(&Buf);
		Test(Stream);
	}
}

} // namespace

TEST_CASE("KCountingStreambuf")
{
	SECTION("KCountingInputStreambuf with 0xff bytes")
	{
		auto sInput = AllBytes();

		{
			// char by char, through underflow()
			KInStringStream iss(sInput);
			KCountingInputStreamBuf Counter(iss.istream());
			KString sOutput;
			for (int ch; (ch = iss.istream().get()) != std::char_traits<char>::eof(); )
			{
				sOutput += static_cast<char>(ch);
			}
			CHECK ( sOutput.size() == sInput.size() );
			CHECK ( sOutput == sInput );
			CHECK ( static_cast<KStringView::size_type>(Counter.Count()) == sInput.size() );
		}
		{
			// copied as a whole, as KOutHTTPFilter::Write copies a stream of unknown length
			KInStringStream iss(sInput);
			KCountingInputStreamBuf Counter(iss.istream());
			KString sOutput;
			KOutStringStream oss(sOutput);
			oss.ostream() << iss.istream().rdbuf();
			oss.Flush();
			CHECK ( sOutput.size() == sInput.size() );
			CHECK ( sOutput == sInput );
			CHECK ( static_cast<KStringView::size_type>(Counter.Count()) == sInput.size() );
		}
	}

	SECTION("KCountingInputStreambuf with a 0xff byte inside a line read with getline")
	{
		KString sInput = "X-Name: a\xff" "b\r\nnext\r\n";
		KInStringStream iss(sInput);
		KCountingInputStreamBuf Counter(iss.istream());
		std::string sLine;
		REQUIRE ( std::getline(iss.istream(), sLine) );
		CHECK ( sLine == "X-Name: a\xff" "b\r" );
		REQUIRE ( std::getline(iss.istream(), sLine) );
		CHECK ( sLine == "next\r" );
		CHECK ( static_cast<KStringView::size_type>(Counter.Count()) == sInput.size() );
	}

	SECTION("KCountingInputStreambuf with 0xff alone and at the end")
	{
		for (KStringView sInput : { KStringView("\xff"), KStringView("ab\xff"), KStringView("\xff\xff\xff") })
		{
			KInStringStream iss(sInput);
			KCountingInputStreamBuf Counter(iss.istream());
			KString sOutput;
			KOutStringStream oss(sOutput);
			oss.ostream() << iss.istream().rdbuf();
			oss.Flush();
			CHECK ( sOutput == sInput );
			CHECK ( static_cast<KStringView::size_type>(Counter.Count()) == sInput.size() );
		}
	}

	SECTION("KCountingInputStreambuf with read()")
	{
		auto sInput = AllBytes();
		KInStringStream iss(sInput);
		KCountingInputStreamBuf Counter(iss.istream());
		KString sOutput(10, '\0');
		iss.istream().read(&sOutput[0], 10);
		CHECK ( iss.istream().gcount() == 10 );
		CHECK ( sOutput == sInput.substr(0, 10) );
		CHECK ( Counter.Count() == 10 );
	}

	SECTION("KCountingInputStreambuf with read() after peek()")
	{
		auto sInput = AllBytes();
		KInStringStream iss(sInput);
		KCountingInputStreamBuf Counter(iss.istream());
		CHECK ( iss.istream().peek() == 0 );
		KString sOutput(10, '\0');
		iss.istream().read(&sOutput[0], 10);
		CHECK ( iss.istream().gcount() == 10 );
		CHECK ( sOutput == sInput.substr(0, 10) );
		CHECK ( Counter.Count() == 10 );
	}

	SECTION("KCountingInputStreambuf")
	{
		KStringView sInput = "abcdefghijklmnopqrstuvwxyz01234567890ABCDEFGHIJKLMNOPQRSTUVWXYZ";

		KInStringStream iss(sInput);
		KString sOutput;

		KCountingInputStreamBuf Counter(iss.istream());

		sOutput += iss.Read();
		sOutput += iss.ReadRemaining();

		CHECK ( sInput == sOutput );
		CHECK ( static_cast<KStringView::size_type>(Counter.Count()) == sInput.size() );
	}

	SECTION("KCountingOutputStreambuf")
	{
		KStringView sInput = "abcdefghijklmnopqrstuvwxyz01234567890ABCDEFGHIJKLMNOPQRSTUVWXYZ";

		KString sOutput;
		KOutStringStream oss(sOutput);

		KCountingOutputStreamBuf Counter(oss.ostream());

		oss.Write(sInput.front());
		oss.Write(sInput.data() + 1, sInput.size() - 1);

		CHECK ( sInput == sOutput );
		CHECK ( static_cast<KStringView::size_type>(Counter.Count()) == sInput.size() );
	}

}

TEST_CASE("KCountingInputStreamBuf and the stream below it")
{
	SECTION("what was not read stays in the stream and is not counted")
	{
		KStringView sHeader = "GET /index.html HTTP/1.1\r\nHost: localhost\r\nAccept: */*\r\n\r\n";
		KStringView sBody   = "the body\r\nof the request, which is read after the counter is gone";
		KString sInput(sHeader);
		sInput += sBody;

		// with and without a limit for the line
		for (std::size_t iMaxRead : { npos, std::size_t(1000) })
		{
			INFO ( iMaxRead );

			WithAllStreams(sInput, [&](std::istream& Stream)
			{
				KString sRead;
				std::streamsize iCount;

				{
					KCountingInputStreamBuf Counter(Stream);
					KString sLine;

					while (kReadLine(Stream, sLine, "", "", '\n', iMaxRead))
					{
						sRead += sLine;

						if (sLine == "\r\n")
						{
							break;
						}
					}

					iCount = Counter.Count();
				}

				CHECK ( sRead == sHeader );
				CHECK ( static_cast<KStringView::size_type>(iCount) == sHeader.size() );

				std::string sRest((std::istreambuf_iterator<char>(Stream)), std::istreambuf_iterator<char>());
				CHECK ( sRest == sBody );
			});
		}
	}

	SECTION("the count follows every character")
	{
		KStringView sInput = "abcdefghij";

		WithAllStreams(sInput, [&](std::istream& Stream)
		{
			KCountingInputStreamBuf Counter(Stream);

			for (std::size_t i = 0; i < sInput.size(); ++i)
			{
				CHECK ( Stream.get() == sInput[i] );
				CHECK ( static_cast<std::size_t>(Counter.Count()) == i + 1 );
			}

			CHECK ( Stream.get() == std::char_traits<char>::eof() );
			CHECK ( static_cast<std::size_t>(Counter.Count()) == sInput.size() );
		});
	}

	SECTION("read() after a line, and a line after read()")
	{
		KStringView sInput = "first line\nABCDEFGHIJKLMNOPQRSTUVWXYZ rest\nlast";

		WithAllStreams(sInput, [&](std::istream& Stream)
		{
			KCountingInputStreamBuf Counter(Stream);
			KString sLine;

			CHECK ( kReadLine(Stream, sLine) );
			CHECK ( sLine == "first line" );
			CHECK ( Counter.Count() == 11 );

			std::array<char, 26> Buffer;
			Stream.read(Buffer.data(), Buffer.size());
			CHECK ( Stream.gcount() == 26 );
			CHECK ( KStringView(Buffer.data(), Buffer.size()) == "ABCDEFGHIJKLMNOPQRSTUVWXYZ" );
			CHECK ( Counter.Count() == 37 );

			CHECK ( kReadLine(Stream, sLine) );
			CHECK ( sLine == " rest" );
			CHECK ( Counter.Count() == 43 );

			CHECK ( kReadLine(Stream, sLine) );
			CHECK ( sLine == "last" );
			CHECK ( Counter.Count() == 47 );
		});
	}

	SECTION("tell and seek")
	{
		KInStringStreamBuf Buf("0123456789");
		std::istream Stream(&Buf);
		KCountingInputStreamBuf Counter(Stream);

		CHECK ( Stream.get() == '0' );
		CHECK ( Stream.get() == '1' );
		CHECK ( Stream.get() == '2' );
		CHECK ( Stream.tellg() == std::streampos(3) );

		Stream.seekg(5, std::ios_base::cur);
		CHECK ( Stream.get() == '8' );

		Stream.seekg(0, std::ios_base::beg);
		CHECK ( Stream.get() == '0' );
		CHECK ( Counter.Count() == 5 );
	}

	SECTION("a counter on top of a counter")
	{
		KStringView sInput = "line one\nline two\nrest";

		WithAllStreams(sInput, [&](std::istream& Stream)
		{
			KCountingInputStreamBuf Lower(Stream);
			KString sLine;

			{
				KCountingInputStreamBuf Upper(Stream);

				CHECK ( kReadLine(Stream, sLine) );
				CHECK ( sLine == "line one" );
				CHECK ( Upper.Count() == 9 );
			}

			CHECK ( Lower.Count() == 9 );

			CHECK ( kReadLine(Stream, sLine) );
			CHECK ( sLine == "line two" );
			CHECK ( Lower.Count() == 18 );
		});
	}

	SECTION("ResetCount()")
	{
		KStringView sInput = "abc\ndefgh\nij";

		WithAllStreams(sInput, [&](std::istream& Stream)
		{
			KCountingInputStreamBuf Counter(Stream);

			CHECK ( Stream.get() == 'a' );
			CHECK ( Stream.get() == 'b' );
			CHECK ( Counter.Count() == 2 );

			Counter.ResetCount();
			CHECK ( Counter.Count() == 0 );

			KString sLine;
			CHECK ( kReadLine(Stream, sLine) );
			CHECK ( sLine == "c" );
			CHECK ( Counter.Count() == 2 );

			CHECK ( kReadLine(Stream, sLine) );
			CHECK ( sLine == "defgh" );
			CHECK ( Counter.Count() == 8 );
		});
	}
}
