#include "catch.hpp"

#include <dekaf2/core/logging/klog.h>
#include <dekaf2/core/logging/bits/klogwriter.h>
#include <dekaf2/core/strings/kstring.h>
#include <dekaf2/system/filesystem/kfilesystem.h>
#include <dekaf2/io/readwrite/kreader.h>
#include <dekaf2/system/os/ksystem.h>
#include <dekaf2/time/duration/kduration.h>

using namespace dekaf2;

int neverBeCalled()
{
	static int iCallCount = 0;
	return iCallCount++;
}


TEST_CASE("KLog credential redaction") {

	// The log writer strips bearer credentials before anything is written. This
	// exists because per-site discipline demonstrably fails: one sweep of a single
	// application found SIX places logging a live credential, including two that
	// wrote the CONFIGURED token on a failed auth -- so a deliberately wrong guess
	// made the server log the right answer. These tests drive the REAL logging
	// path rather than the helper directly, because what matters is that the text
	// is redacted by the time it reaches a file, not that a function works alone.

	KTempDir TmpDir;
	auto sLogFile = kFormat("{}/klog-redact.log", TmpDir.Name());

	auto Restore = KLog::getInstance().GetLevel();
	KLog::getInstance().SetDebugLog(sLogFile);
	KLog::getInstance().SetLevel(1);

	auto LoggedText = [&sLogFile](KStringView sWhat) -> KString
	{
		kDebug(1, "{}", sWhat);
		KString sOut;
		kReadAll(sLogFile, sOut);
		return sOut;
	};

	SECTION("a JWT is redacted")
	{
		// a real-shaped JWT: three base64url runs, dot separated
		auto sOut = LoggedText("got token: eyJhbGciOiJIUzI1NiIsInR5cCI6IkpXVCJ9.eyJzdWIiOiIxMjM0NTY3ODkwIn0.dBjftJeZ4CVPmB92K27uhbUJU1p1r_wW1gFWFOEjXk");
		CHECK ( sOut.contains("got token: eyJ...redacted...jXk") );
		CHECK ( !sOut.contains("dBjftJeZ4CVPmB92K27uhbUJU1p1r_wW1gFWFOEjXk") );
		CHECK ( sOut.contains("got token:") );   // the surrounding prose survives
	}

	SECTION("a Bearer value is redacted but the scheme is kept")
	{
		auto sOut = LoggedText("sent header Authorization: Bearer sk-live-abcdef1234567890 to upstream");
		CHECK ( !sOut.contains("sk-live-abcdef1234567890") );
		CHECK ( sOut.contains("Bearer sk-...redacted...890") );   // "which auth did it try" still answerable
		CHECK ( sOut.contains("to upstream") );
	}

	SECTION("a JWT as a Bearer value is redacted, the scheme is kept")
	{
		// the JWT pass runs first, then the Authorization pass finds its value
		auto sOut = LoggedText("Authorization: Bearer eyJhbGciOiJIUzI1NiJ9.eyJzdWIiOiJhIn0.c2lnbmF0dXJlc2lnbmF0dXJl");
		CHECK ( sOut.contains("Authorization: Bearer eyJ...redacted...XJl") );
		CHECK ( !sOut.contains("c2lnbmF0dXJlc2lnbmF0dXJl") );
	}

	SECTION("prose mentioning eyJ is NOT mangled")
	{
		// the shape test matters: a line that merely says "eyJ" must survive, or
		// the net starts eating ordinary debugging output
		auto sOut = LoggedText("token should start with eyJ and it did not");
		CHECK ( sOut.contains("token should start with eyJ and it did not") );
		CHECK ( !sOut.contains("[redacted]") );
	}

	SECTION("a JWT is only redacted at the start of a word")
	{
		// a dotted name that holds "eyJ" inside a word is not a JWT
		auto sOut = LoggedText("loading keyJar.settings.production.eu");
		CHECK ( sOut.contains("loading keyJar.settings.production.eu") );
		CHECK ( !sOut.contains("[redacted]") );

		// after a separator it is, and the text around it stays
		sOut = LoggedText("callback id_token=eyJhbGciOiJIUzI1NiJ9.eyJzdWIiOiJhIn0.c2lnbmF0dXJlc2lnbmF0dXJl&state=xyz");
		CHECK ( sOut.contains("id_token=eyJ...redacted...XJl&state=xyz") );
		CHECK ( !sOut.contains("c2lnbmF0dXJlc2lnbmF0dXJl") );
	}

	SECTION("Authorization and Bearer are recognised in any case")
	{
		auto sOut = LoggedText("AuTHoRiZaTiOn: BaSiC dXNlcjpzZWNyZXQ=");
		CHECK ( sOut.contains("AuTHoRiZaTiOn: BaSiC dXN...redacted...XQ=") );
		CHECK ( !sOut.contains("dXNlcjpzZWNyZXQ=") );

		sOut = LoggedText("calling with BEARER sk-live-abcdef1234567890");
		CHECK ( sOut.contains("BEARER sk-...redacted...890") );
		CHECK ( !sOut.contains("sk-live-abcdef1234567890") );

		// the colon of the header may be followed by no white space at all
		sOut = LoggedText("proxy-authorization:Bearer sk-live-0987654321fedcba");
		CHECK ( sOut.contains("proxy-authorization:Bearer sk-...redacted...cba") );
		CHECK ( !sOut.contains("sk-live-0987654321fedcba") );
	}

	SECTION("the word authorization without the colon of a header is untouched")
	{
		auto sOut = LoggedText("Authorization failed for user bob");
		CHECK ( sOut.contains("Authorization failed for user bob") );
		CHECK ( !sOut.contains("[redacted]") );
	}

	SECTION("a parameter with the name of a credential is redacted, its name is kept")
	{
		auto sOut = LoggedText("GET /login?user=bob&Password=hunter2&next=/home");
		CHECK ( sOut.contains("/login?user=bob&Password=[redacted]&next=/home") );
		CHECK ( !sOut.contains("hunter2") );

		sOut = LoggedText("connecting with db_password=s3cr3t host=db1");
		CHECK ( sOut.contains("db_password=[redacted] host=db1") );
		CHECK ( !sOut.contains("s3cr3t") );

		// short names count only in a URL
		sOut = LoggedText("GET /callback?code=4/0AY0e-g7&state=xyz");
		CHECK ( sOut.contains("/callback?code=[redacted]&state=xyz") );
		CHECK ( !sOut.contains("0AY0e-g7") );

		// a JWT as the value is redacted by the JWT pass
		sOut = LoggedText("redirect to /app#access_token=eyJhbGciOiJIUzI1NiJ9.eyJzdWIiOiJhIn0.c2lnbmF0dXJlc2lnbmF0dXJl");
		CHECK ( sOut.contains("access_token=eyJ...redacted...XJl") );
	}

	SECTION("short parameter names outside of a URL are untouched")
	{
		auto sOut = LoggedText("tests: pass=12 fail=0 key=customer_17");
		CHECK ( sOut.contains("tests: pass=12 fail=0 key=customer_17") );
		CHECK ( !sOut.contains("[redacted]") );
	}

	SECTION("the password in the userinfo of a URL is redacted")
	{
		auto sOut = LoggedText("fetching https://bob:hunter2@example.com/path");
		CHECK ( sOut.contains("https://bob:[redacted]@example.com/path") );
		CHECK ( !sOut.contains("hunter2") );

		// also without a scheme
		sOut = LoggedText("mysql bob:s3cr3t@db1:3306/app");
		CHECK ( sOut.contains("mysql bob:[redacted]@db1:3306/app") );
		CHECK ( !sOut.contains("s3cr3t") );
	}

	SECTION("addresses with an '@' but without a password are untouched")
	{
		auto sOut = LoggedText("mail to bob@example.com via ssh://git@github.com/repo and https://host/@user/repo or mailto:bob@example.com");
		CHECK ( sOut.contains("mail to bob@example.com via ssh://git@github.com/repo and https://host/@user/repo or mailto:bob@example.com") );
		CHECK ( !sOut.contains("[redacted]") );
	}

	SECTION("an ordinary line is untouched")
	{
		auto sOut = LoggedText("content 1234-5678 moved to FINAL_EYE in 240ms");
		CHECK ( sOut.contains("content 1234-5678 moved to FINAL_EYE in 240ms") );
		CHECK ( !sOut.contains("[redacted]") );
	}

	KLog::getInstance().SetLevel(Restore);
	KLog::getInstance().SetDebugLog("");
}

TEST_CASE("KLog") {

	SECTION("KLog inline optimization")
	{
		kDebug(100, "this should never be output {}", neverBeCalled());
		CHECK ( neverBeCalled() == 0 );
	}

	SECTION("Program name")
	{
#ifdef DEKAF2_WITH_KLOG
		CHECK ( KLog::getInstance().GetName().empty() == false );
#else
		CHECK ( KLog::getInstance().GetName().empty() == true );
#endif
	}
}

#ifdef DEKAF2_WITH_KLOG

namespace {

// an argument whose formatter logs a message itself
struct SelfLoggingArg {};

} // end of anonymous namespace

namespace DEKAF2_FORMAT_NAMESPACE
{

template <>
struct formatter<SelfLoggingArg> : formatter<string_view>
{
	template <typename FormatContext>
	auto format(const SelfLoggingArg&, FormatContext& ctx) const
	{
		kDebug(1, "message from inside the formatter");
		return formatter<string_view>::format("argument", ctx);
	}
};

} // end of namespace DEKAF2_FORMAT_NAMESPACE

TEST_CASE("KLog message buffer")
{
	KTempDir TmpDir;
	auto sLogFile = kFormat("{}/klog-buffer.log", TmpDir.Name());

	auto Restore = KLog::getInstance().GetLevel();
	KLog::getInstance().SetDebugLog(sLogFile);
	KLog::getInstance().SetLevel(1);

	SECTION("a log call from a formatter is dropped, the message stays intact")
	{
		kDebug(1, "outer message with an {} that logs itself", SelfLoggingArg{});
		KString sOut;
		kReadAll(sLogFile, sOut);
		CHECK (  sOut.contains("outer message with an argument that logs itself") );
		CHECK ( !sOut.contains("message from inside the formatter") );
	}

	SECTION("each message starts with an empty buffer")
	{
		kDebug(1, "first message {}", "with some more text");
		kDebug(1, "second message {}", 2);
		KString sOut;
		kReadAll(sLogFile, sOut);
		CHECK (  sOut.contains("first message with some more text") );
		CHECK (  sOut.contains("second message 2") );
		CHECK ( !sOut.contains("textsecond") );
	}

	SECTION("a message larger than the kept buffer, and a short one after it")
	{
		// KLog removes trailing spaces, so the text ends without one
		KString sLarge = "large message";
		for (int i = 0; i < 500; ++i)
		{
			sLarge += " large message";
		}
		kDebug(1, "{}", sLarge);
		kDebug(1, "short message {}", 42);
		KString sOut;
		kReadAll(sLogFile, sOut);
		CHECK ( sOut.contains(sLarge) );
		CHECK ( sOut.contains("short message 42") );
	}

	KLog::getInstance().SetLevel(Restore);
	KLog::getInstance().SetDebugLog("");
}

#ifndef DEKAF2_IS_WINDOWS
// on Windows, the runtime opens file streams without FILE_SHARE_DELETE, so that the log
// file cannot be renamed while KLog has it open
TEST_CASE("KLog follows a replaced log file")
{
	// a log rotation renames the log file and creates a new, empty one with the same
	// name - the periodic check has to notice that and reopen the log
	KTempDir TmpDir;
	auto sLogFile  = kFormat("{}/klog-replaced.log"  , TmpDir.Name());
	auto sRotated  = kFormat("{}/klog-replaced.log.1", TmpDir.Name());
	// a flag file that does not exist, so that the check does not change the level
	auto sFlagFile = kFormat("{}/klog-replaced.dbg"  , TmpDir.Name());

	auto&   Log          = KLog::getInstance();
	auto    RestoreMode  = Log.GetMode();
	auto    RestoreLevel = Log.GetLevel();
	KString sRestoreLog  = Log.GetDebugLog();
	KString sRestoreFlag = Log.GetDebugFlag();

	// the check only runs in server mode - with KeepCLIMode(true), which the unit
	// tests set, SetMode() neither opens the default log nor reads the default flag file
	Log.SetMode(KLog::SERVER);
	Log.SetDebugFlag(sFlagFile);
	Log.SetDebugLog(sLogFile);
	Log.SetLevel(1);

	kDebug(1, "line before the rotation");
	REQUIRE ( kRename(sLogFile, sRotated) );
	REQUIRE ( kTouchFile(sLogFile) );
	Log.CheckDebugFlag(true);
	kDebug(1, "line after the rotation");

	CHECK (  kReadAll(sRotated).contains("line before the rotation") );
	CHECK ( !kReadAll(sRotated).contains("line after the rotation") );
	CHECK (  kReadAll(sLogFile).contains("line after the rotation") );

	// Without the periodic check: a line that is written looks at the log file itself,
	// but not more often than once per second.
	auto sRotatedAgain = kFormat("{}/klog-replaced.log.2", TmpDir.Name());

	REQUIRE ( kRename(sLogFile, sRotatedAgain) );
	REQUIRE ( kTouchFile(sLogFile) );
	kSleep(chrono::milliseconds(1050));
	kDebug(1, "line after the second rotation");

	CHECK ( !kReadAll(sRotatedAgain).contains("line after the second rotation") );
	CHECK (  kReadAll(sLogFile).contains("line after the second rotation") );

	Log.SetMode(RestoreMode);
	Log.SetDebugFlag(sRestoreFlag);
	Log.SetDebugLog(sRestoreLog);
	Log.SetLevel(RestoreLevel);
}
#endif

TEST_CASE("KLog watches its flag file")
{
	// with the watch a change of the flag file takes effect at once, and not only with
	// the regular check every five seconds
	KTempDir TmpDir;
	auto sLogFile  = kFormat("{}{}klog-watch.log", TmpDir.Name(), kDirSep);
	auto sFlagFile = kFormat("{}{}klog-watch.dbg", TmpDir.Name(), kDirSep);

	auto&   Log          = KLog::getInstance();
	auto    RestoreMode  = Log.GetMode();
	auto    RestoreLevel = Log.GetLevel();
	KString sRestoreLog  = Log.GetDebugLog();
	KString sRestoreFlag = Log.GetDebugFlag();
	KString sEnvLog      = kGetEnv("DEKAFLOG");
	KString sEnvFlag     = kGetEnv("DEKAFDBG");

	// a new flag file makes KLog return to its defaults first. The log comes from the
	// environment then - keep it inside of the test directory. A flag file named by the
	// environment would have priority over the one that is set below.
	kSetEnv("DEKAFLOG", sLogFile);
	kUnsetEnv("DEKAFDBG");

	// quiet and into the test directory before anything else, the switches below log
	Log.SetLevel(0);
	Log.SetDebugLog(sLogFile);
	// the check only runs in server mode
	Log.SetMode(KLog::SERVER);
	Log.SetDebugFlag(sFlagFile);

	REQUIRE ( Log.WatchDebugFlag(true) );
	REQUIRE ( kWriteFile(sFlagFile, "2\n") );

	for (int i = 0; i < 2000 && Log.GetLevel() != 2; ++i)
	{
		kSleep(chrono::milliseconds(1));
	}

	CHECK ( Log.GetLevel() == 2 );

	// and another change - the flag file is still the one that was set
	CHECK ( Log.GetDebugFlag() == sFlagFile );
	REQUIRE ( kWriteFile(sFlagFile, "1\n") );

	for (int i = 0; i < 2000 && Log.GetLevel() != 1; ++i)
	{
		kSleep(chrono::milliseconds(1));
	}

	CHECK ( Log.GetLevel() == 1 );
	CHECK ( Log.WatchDebugFlag(false) );

	if (sEnvLog.empty())
	{
		kUnsetEnv("DEKAFLOG");
	}
	else
	{
		kSetEnv("DEKAFLOG", sEnvLog);
	}

	if (sEnvFlag.empty())
	{
		kUnsetEnv("DEKAFDBG");
	}
	else
	{
		kSetEnv("DEKAFDBG", sEnvFlag);
	}

	Log.SetMode(RestoreMode);
	Log.SetDebugFlag(sRestoreFlag);
	Log.SetDebugLog(sRestoreLog);
	Log.SetLevel(RestoreLevel);
}

TEST_CASE("KLogDatedFileWriter")
{
	// a record of a later day starts a new file
	KTempDir TmpDir;
	auto sLogFile = kFormat("{}/klogwriter-dated.log", TmpDir.Name());
	auto tDay29   = KUnixTime(chrono::system_clock::time_point(chrono::sys_days(chrono::year(2026) / chrono::month(10) / chrono::day(29))
	                                                           + chrono::hours(12)));
	KLogDatedFileWriter Writer(sLogFile, KDatedLogFile::Day);
	CHECK ( Writer.Write(0, false, "day 29\n", tDay29) );
	CHECK ( Writer.Write(0, false, "day 30\n", tDay29 + chrono::hours(24)) );
	CHECK ( kReadAll(sLogFile + "-20261029") == "day 29\n" );
	CHECK ( kReadAll(sLogFile)               == "day 30\n" );

	// a file that would grow beyond the maximum size is cut within the day
	auto sSizedFile = kFormat("{}/klogwriter-sized.log", TmpDir.Name());
	KLogDatedFileWriter Sized(sSizedFile, KDatedLogFile::Day, 10);
	CHECK ( Sized.Write(0, false, "first\n" , tDay29) );
	CHECK ( Sized.Write(0, false, "second\n", tDay29) );
	CHECK ( kReadAll(sSizedFile + "-20261029") == "first\n" );
	CHECK ( kReadAll(sSizedFile)               == "second\n" );
}

TEST_CASE("KLog with a dated log file")
{
	KTempDir TmpDir;
	auto sLogFile   = kFormat("{}/klog-dated.log", TmpDir.Name());
	// a flag file that does not exist, so that the check does not change the level
	auto sFlagFile  = kFormat("{}/klog-dated.dbg", TmpDir.Name());
	// a log file of an earlier day, as after a restart
	auto tYesterday = kNow() - chrono::hours(24);
	auto sYesterday = kFormat("{}-{:%Y%m%d}", sLogFile, tYesterday);

	REQUIRE ( kWriteFile(sLogFile, "a line of yesterday\n") );
	REQUIRE ( kSetLastMod(sLogFile, tYesterday) );

	auto&   Log          = KLog::getInstance();
	auto    RestoreMode  = Log.GetMode();
	auto    RestoreLevel = Log.GetLevel();
	KString sRestoreLog  = Log.GetDebugLog();
	KString sRestoreFlag = Log.GetDebugFlag();

	Log.SetMode(KLog::SERVER);
	Log.SetDebugFlag(sFlagFile);
	// the level first, as setting it writes a line into the log
	Log.SetLevel(1);
	Log.SetDebugLog(sLogFile);
	// the period applies to the open log file, and its first record of a later day cuts it
	Log.SetDebugLogPeriod(KDatedLogFile::Day);
	kDebug(1, "a line of today");

	CHECK (  kReadAll(sYesterday) == "a line of yesterday\n" );
	CHECK (  kReadAll(sLogFile).contains("a line of today") );
	CHECK ( !kReadAll(sLogFile).contains("a line of yesterday") );

	// a maximum size cuts the file within the day, here before every line, and only the newest
	// past file is kept
	Log.SetDebugLogPeriod(KDatedLogFile::Day, 1, 1);
	kDebug(1, "a line before the size cut");
	kDebug(1, "a line after the size cut");

	CHECK (  kReadAll(sLogFile).contains("a line after the size cut") );
	CHECK ( !kReadAll(sLogFile).contains("a line before the size cut") );
	CHECK (  kFileExists(sYesterday) == false );

	// without the period, the file of an earlier day is continued
	REQUIRE ( kSetLastMod(sLogFile, tYesterday) );
	Log.ClearDebugLogPeriod();
	kDebug(1, "a line without a period");

	CHECK ( kReadAll(sLogFile).contains("a line after the size cut") );
	CHECK ( kReadAll(sLogFile).contains("a line without a period") );
	CHECK ( kFileExists(sYesterday + ".1") == false );

	Log.SetMode(RestoreMode);
	Log.SetDebugFlag(sRestoreFlag);
	Log.SetDebugLog(sRestoreLog);
	Log.SetLevel(RestoreLevel);
}

#endif // of DEKAF2_WITH_KLOG

#if defined(DEKAF2_IS_WINDOWS) && defined(DEKAF2_WITH_KLOG)

#include <dekaf2/core/logging/bits/klogwriter.h>
#include <dekaf2/core/strings/kutf.h>
#include <dekaf2/util/id/kuuid.h>
#include <windows.h>
#include <vector>

namespace {

// returns true if one of the latest events of the Application log comes from
// sSource, has the type iType, and contains sText
bool HasEvent(KStringView sSource, WORD iType, KStringView sText)
{
	HANDLE hLog = ::OpenEventLogW(nullptr, L"Application");

	if (!hLog)
	{
		return false;
	}

	auto wsSource = kutf::Convert<std::wstring>(sSource);
	auto wsText   = kutf::Convert<std::wstring>(sText);

	std::vector<BYTE> Buffer(64 * 1024);
	bool bFound { false };

	// the latest events first, in up to ten buffers
	for (int iRound = 0; iRound < 10 && !bFound; ++iRound)
	{
		DWORD iRead   { 0 };
		DWORD iNeeded { 0 };

		if (!::ReadEventLogW(hLog, EVENTLOG_SEQUENTIAL_READ | EVENTLOG_BACKWARDS_READ, 0,
		                     Buffer.data(), static_cast<DWORD>(Buffer.size()), &iRead, &iNeeded))
		{
			if (::GetLastError() != ERROR_INSUFFICIENT_BUFFER || iNeeded <= Buffer.size())
			{
				break;
			}

			Buffer.resize(iNeeded);
			continue;
		}

		for (DWORD iPos = 0; iPos < iRead && !bFound; )
		{
			auto* pRecord = reinterpret_cast<const EVENTLOGRECORD*>(Buffer.data() + iPos);

			// the name of the source follows the record
			auto* sRecordSource = reinterpret_cast<const wchar_t*>(pRecord + 1);

			if (wsSource == sRecordSource && pRecord->EventType == iType && pRecord->NumStrings > 0)
			{
				auto* sString = reinterpret_cast<const wchar_t*>(reinterpret_cast<const BYTE*>(pRecord) + pRecord->StringOffset);
				bFound = std::wstring(sString).find(wsText) != std::wstring::npos;
			}

			iPos += pRecord->Length;
		}
	}

	::CloseEventLog(hLog);

	return bFound;
}

} // end of anonymous namespace

TEST_CASE("KLog Event Log")
{
	SECTION("events of the system log")
	{
		// a marker for the events of this run
		KString sMarker = kFormat("dekaf2-utests-{}", KUUID().ToString());

		KLogSyslogWriter Writer;
		REQUIRE ( Writer.Good() );

		auto sSource = KLogSyslogWriter::SourceName();
		CHECK ( sSource.empty() == false );

		KString sWarning = kFormat("a warning {}", sMarker);
		CHECK ( Writer.Write(0, false, sWarning, kNow()) );
		CHECK ( HasEvent(sSource, EVENTLOG_WARNING_TYPE, sWarning) );

		KString sError = kFormat("an error {}", sMarker);
		CHECK ( Writer.Write(-1, false, sError, kNow()) );
		CHECK ( HasEvent(sSource, EVENTLOG_ERROR_TYPE, sError) );

		// one event for several lines, which Event Viewer breaks only at CRLF
		KString sLines = kFormat("first line\nsecond line {}\n", sMarker);
		CHECK ( Writer.Write(2, true, sLines, kNow()) );
		CHECK ( HasEvent(sSource, EVENTLOG_INFORMATION_TYPE, kFormat("first line\r\nsecond line {}", sMarker)) );
	}

	SECTION("event source of a program")
	{
		CHECK ( KLogSyslogWriter::SourceName("C:\\Program Files\\app\\MyService.EXE") == "MyService" );
		CHECK ( KLogSyslogWriter::SourceName("C:/dir/tool.exe") == "tool" );
		CHECK ( KLogSyslogWriter::SourceName("tool") == "tool" );
	}
}

#endif
