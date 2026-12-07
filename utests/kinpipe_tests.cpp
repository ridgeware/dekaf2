#include "catch.hpp"

#include <dekaf2/io/pipes/kinpipe.h>

#ifdef DEKAF2_HAS_PIPES

#include <dekaf2/core/strings/kstring.h>
#include <dekaf2/system/os/ksystem.h>
#include <dekaf2/io/readwrite/kreader.h>

#include <iostream>
#include <ostream>
#include <stdio.h>
#ifdef DEKAF2_IS_UNIX
	#include <fcntl.h>
	#include <pthread.h>
	#include <unistd.h>
	#include <atomic>
	#include <csignal>
	#include <mutex>
#endif

#define KInPipeCleanup 1

using namespace dekaf2;

#ifdef DEKAF2_IS_UNIX

namespace {

KTempDir TempDir;

// counts the open file descriptors of this process
std::size_t CountOpenFileDescriptors()
{
	std::size_t iCount { 0 };

	for (int fd = 0; fd < 1024; ++fd)
	{
		if (::fcntl(fd, F_GETFD) != -1)
		{
			++iCount;
		}
	}

	return iCount;
}

} // end of anonymous namespace

TEST_CASE("KInPipe")
{
	SECTION("KInPipe environment for the child")
	{
		KInPipe pipe("echo $DEKAF2_PIPE_TEST", "/bin/sh", {{ "DEKAF2_PIPE_TEST", "set for the child" }});
		CHECK ( pipe.is_open() );
		KString sLine;
		CHECK ( pipe.ReadLine(sLine) );
		CHECK ( sLine == "set for the child" );
		CHECK ( 0 == pipe.Close() );
	}

	SECTION("KInPipe closes its pipe also after the child has ended")
	{
		auto iOpenFileDescriptors = CountOpenFileDescriptors();

		for (int i = 0; i < 20; ++i)
		{
			KInPipe pipe("true");
			REQUIRE ( pipe.is_open() );

			// IsRunning() reaps the child once it has ended
			while (pipe.IsRunning())
			{
				kSleep(chrono::milliseconds(1));
			}

			CHECK ( pipe.Close() == 0 );
		}

		CHECK ( CountOpenFileDescriptors() <= iOpenFileDescriptors );
	}

	SECTION("KInPipe normal Open and Close")
	{
		KInPipe pipe;
		pipe.SetReaderTrim("");

		CHECK(pipe.Open(kFormat("/bin/sh -c \"echo 'some random datum' > {}/kinpipetest.file\"", TempDir.Name())));
		pipe.Wait(chrono::seconds(1));
		CHECK_FALSE(pipe.IsRunning());
		CHECK(0 == pipe.Close());
		CHECK(pipe.Open(kFormat("ls -al {}/kinpipetest.file | grep kinpipetest | wc -l", TempDir.Name()), "/bin/sh"));

		KString sCurrentLine;

		CHECK(pipe.IsRunning());
		bool output = pipe.ReadLine(sCurrentLine);
		sCurrentLine.TrimLeft();
		CHECK(output);
		CHECK("1\n" == sCurrentLine);
		CHECK(pipe.is_open());
		CHECK(0 == pipe.Close());
	}

	SECTION("KInPipe argument vector")
	{
		// the vector goes to the child as is - whitespace and quotes are no delimiters
		KInPipe pipe({ "echo", "a b", "c'd\"e", "-n" });
		CHECK ( pipe.is_open() );
		KString sLine;
		CHECK ( pipe.ReadLine(sLine) );
		CHECK ( sLine == "a b c'd\"e -n" );
		CHECK ( 0 == pipe.Close() );

		// an empty vector cannot be executed
		KInPipe pipe2;
		CHECK ( pipe2.Open(std::vector<KString>{}) == false );
	}

	SECTION("KInPipe stderr of the child")
	{
		{
			// into the stream of stdout
			KInPipe pipe;
			pipe.SetStderr(KInPipe::Stderr::Join);
			REQUIRE ( pipe.Open(std::vector<KString>{ "/bin/sh", "-c", "echo out; echo err >&2" }) );
			CHECK ( pipe.ReadRemaining() == "out\nerr\n" );
			CHECK ( 0 == pipe.Close() );

			// the setting stays for the next Open(), also for the one with a shell
			REQUIRE ( pipe.Open("echo err >&2; echo out", "/bin/sh") );
			CHECK ( pipe.ReadRemaining() == "err\nout\n" );
			CHECK ( 0 == pipe.Close() );
		}

		{
			// discarded: the stderr of the child is the null device
			KInPipe pipe;
			pipe.SetStderr(KInPipe::Stderr::Discard);
			REQUIRE ( pipe.Open(std::vector<KString>{ "/bin/sh", "-c", "echo err >&2; test /dev/stderr -ef /dev/null && echo discarded" }) );
			CHECK ( pipe.ReadRemaining() == "discarded\n" );
			CHECK ( 0 == pipe.Close() );
		}

		{
			// the default: the stderr of this process, which is a file while the child runs
			KTempDir StderrDir;
			auto sFile = kFormat("{}/stderr.txt", StderrDir.Name());
			int iFile  = ::open(sFile.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
			REQUIRE ( iFile >= 0 );

			::fflush(stderr);
			int iSaved = ::dup(STDERR_FILENO);
			::dup2(iFile, STDERR_FILENO);

			KInPipe pipe;
			bool bOpened = pipe.Open(std::vector<KString>{ "/bin/sh", "-c", "echo err >&2; echo out" });
			auto sOutput = pipe.ReadRemaining();
			int  iExit   = pipe.Close();

			::dup2(iSaved, STDERR_FILENO);
			::close(iSaved);
			::close(iFile);

			CHECK ( bOpened );
			CHECK ( sOutput == "out\n" );
			CHECK ( iExit == 0 );
			CHECK ( kReadAll(sFile).contains("err\n") );
		}
	}

	SECTION("KInPipe fail_to_open")
	{
		KInPipe pipe;
		CHECK_FALSE(pipe.Open(""));
		CHECK_FALSE(pipe.IsRunning());
		CHECK(EINVAL == pipe.Close());
	}

#ifdef DEKAF2_HAS_ASAN
	SECTION("KInPipe with a child that ends inside fork()")
	{
		// with AddressSanitizer a child can end inside fork(), in the fork handlers of the
		// system, when another thread holds a lock of the sanitizer. A fork handler of
		// this test does the same to the child
		static std::atomic<bool> s_bEndInFork { false };
		static std::once_flag    s_Once;

		std::call_once(s_Once, []()
		{
			::pthread_atfork(nullptr, nullptr, []()
			{
				if (s_bEndInFork)
				{
					::kill(::getpid(), SIGKILL);
				}
			});
		});

		s_bEndInFork = true;

		KInPipe pipe;
		bool bOpened = pipe.Open(std::vector<KString>{ "echo", "hello" });

		s_bEndInFork = false;

		// the pipe reports the lost child instead of an output that ends at once
		CHECK ( bOpened == false );
		CHECK ( pipe.IsRunning() == false );
		CHECK ( pipe.GetProcessID() == 0 );
		CHECK ( pipe.Close() == -1 );

		// the next child is not affected
		KInPipe pipe2(std::vector<KString>{ "echo", "hello" });
		CHECK ( pipe2.is_open() );
		KString sLine;
		CHECK ( pipe2.ReadLine(sLine) );
		CHECK ( sLine == "hello" );
		CHECK ( 0 == pipe2.Close() );
	}
#endif

#if KInPipeCleanup
	SECTION("KInPipe cleanup test")
	{
		KInPipe pipe;
		pipe.SetReaderTrim("");
		KString sCurrentLine;

		// Double check test files are there
		CHECK(pipe.Open(kFormat("/bin/sh -c \"ls {}/ | wc -l\"", TempDir.Name())));
		CHECK(pipe.is_open());
		CHECK(pipe.IsRunning());
		bool output = pipe.ReadLine(sCurrentLine);
		sCurrentLine.TrimLeft();
		CHECK(output);
		CHECK("1\n" == sCurrentLine);
		CHECK(0 == pipe.Close());
		CHECK_FALSE(pipe.IsRunning());

		// Remove test files
		CHECK(pipe.Open(kFormat("/bin/sh -c \"rm -rf {}/\"", TempDir.Name())));
		CHECK(pipe.is_open());
		CHECK(pipe.IsRunning());
		CHECK(0 == pipe.Close());
		CHECK_FALSE(pipe.IsRunning());

		// Double check they're gone
		CHECK(pipe.Open(kFormat("/bin/sh -c \"ls {}/ 2>/dev/null | wc -l\"", TempDir.Name())));
		CHECK(pipe.is_open());
		CHECK(pipe.IsRunning());
		output = pipe.ReadLine(sCurrentLine);
		sCurrentLine.TrimLeft();
		CHECK(output);
		CHECK("0\n" == sCurrentLine);
		CHECK(0 == pipe.Close());
		CHECK_FALSE(pipe.IsRunning());
	}
#endif

}

#endif // DEKAF2_IS_UNIX

#ifdef DEKAF2_IS_WINDOWS

TEST_CASE("KInPipe Windows")
{
	SECTION("output of a program")
	{
		KInPipe pipe("cmd.exe /d /c echo some text");
		REQUIRE ( pipe.is_open() );
		// binary, unlike KInShell: the line end of cmd.exe stays CRLF
		CHECK ( pipe.ReadRemaining() == "some text\r\n" );
		CHECK ( pipe.Close() == 0 );
	}

	SECTION("exit code")
	{
		KInPipe pipe("cmd.exe /d /c exit 3");
		REQUIRE ( pipe.is_open() );
		CHECK ( pipe.Close() == 3 );
	}

	SECTION("argument vector")
	{
		// the argument with the blank reaches cmd.exe in quotes, and echo prints them
		KInPipe pipe({ "cmd.exe", "/d", "/c", "echo", "a b" });
		REQUIRE ( pipe.is_open() );
		CHECK ( pipe.ReadRemaining() == "\"a b\"\r\n" );
		CHECK ( pipe.Close() == 0 );
	}

	SECTION("with the command interpreter")
	{
		KInPipe pipe("echo one& echo two", "/bin/sh");
		REQUIRE ( pipe.is_open() );
		CHECK ( pipe.ReadRemaining() == "one\r\ntwo\r\n" );
		CHECK ( pipe.Close() == 0 );
	}

	SECTION("environment for the child")
	{
		KInPipe pipe("echo [%DEKAF2_PIPE_TEST%]", "/bin/sh", {{ "DEKAF2_PIPE_TEST", "set for the child" }});
		REQUIRE ( pipe.is_open() );
		CHECK ( pipe.ReadRemaining() == "[set for the child]\r\n" );
		CHECK ( pipe.Close() == 0 );
	}

	SECTION("stderr of the child")
	{
		{
			// into the stream of stdout
			KInPipe pipe;
			pipe.SetStderr(KInPipe::Stderr::Join);
			REQUIRE ( pipe.Open("echo out& echo err>&2", "/bin/sh") );
			CHECK ( pipe.ReadRemaining() == "out\r\nerr\r\n" );
			CHECK ( pipe.Close() == 0 );
		}

		{
			KInPipe pipe;
			pipe.SetStderr(KInPipe::Stderr::Discard);
			REQUIRE ( pipe.Open("echo err>&2& echo out", "/bin/sh") );
			CHECK ( pipe.ReadRemaining() == "out\r\n" );
			CHECK ( pipe.Close() == 0 );
		}
	}

	SECTION("missing program")
	{
		KInPipe pipe;
		CHECK ( pipe.Open("dekaf2_this_program_does_not_exist.exe") == false );
		CHECK ( pipe.GetErrno() == DEKAF2_POPEN_COMMAND_NOT_FOUND );
		CHECK ( pipe.IsRunning() == false );
	}

	SECTION("empty command")
	{
		KInPipe pipe;
		CHECK ( pipe.Open("") == false );
		CHECK ( pipe.Close() == EINVAL );
	}

	SECTION("Wait() and IsRunning()")
	{
		KInPipe pipe("cmd.exe /d /c exit 0");
		REQUIRE ( pipe.is_open() );
		CHECK ( pipe.Wait(chrono::seconds(5)) );
		CHECK ( pipe.IsRunning() == false );
		CHECK ( pipe.GetProcessID() == 0 );
		CHECK ( pipe.Close() == 0 );
	}

	SECTION("Kill() terminates the child together with the processes it started")
	{
		// ping waits about one second between its echo requests
		KInPipe pipe("ping -n 30 127.0.0.1 > nul", "/bin/sh");
		REQUIRE ( pipe.is_open() );
		CHECK   ( pipe.IsRunning() );

		KStopTime Timer;
		CHECK ( pipe.Kill(chrono::seconds(5)) );
		CHECK ( Timer.elapsed().milliseconds().count() < 5000 );
		CHECK ( pipe.GetExitCode() == -1 );
		CHECK ( pipe.IsRunning() == false );
	}
}

#endif // DEKAF2_IS_WINDOWS

#endif
