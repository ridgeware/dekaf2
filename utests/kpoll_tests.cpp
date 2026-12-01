/*
 //
 // DEKAF(tm): Lighter, Faster, Smarter (tm)
 //
 // Copyright (c) 2026, Ridgeware, Inc.
 //
 // +-------------------------------------------------------------------------+
 // | /\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\|
 // |/+---------------------------------------------------------------------+/|
 // |/|                                                                     |/|
 // |\|  ** THIS NOTICE MUST NOT BE REMOVED FROM THE SOURCE CODE MODULE **  |\|
 // |/|                                                                     |/|
 // |\|   OPEN SOURCE LICENSE                                               |\|
 // |/|                                                                     |/|
 // |\|   Permission is hereby granted, free of charge, to any person       |\|
 // |/|   obtaining a copy of this software and associated                  |/|
 // |\|   documentation files (the "Software"), to deal in the              |\|
 // |/|   Software without restriction, including without limitation        |/|
 // |\|   the rights to use, copy, modify, merge, publish,                  |\|
 // |/|   distribute, sublicense, and/or sell copies of the Software,       |/|
 // |\|   and to permit persons to whom the Software is furnished to        |\|
 // |/|   do so, subject to the following conditions:                       |/|
 // |\|                                                                     |\|
 // |/|   The above copyright notice and this permission notice shall       |/|
 // |\|   be included in all copies or substantial portions of the          |\|
 // |/|   Software.                                                         |/|
 // |\|                                                                     |\|
 // |/|   THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY         |/|
 // |\|   KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE        |\|
 // |/|   WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR           |/|
 // |\|   PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS        |\|
 // |/|   OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR          |/|
 // |\|   OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR        |\|
 // |/|   OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE         |/|
 // |\|   SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.            |\|
 // |/|                                                                     |/|
 // |/+---------------------------------------------------------------------+/|
 // |\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/ |
 // +-------------------------------------------------------------------------+
 */

#include "catch.hpp"

#include <dekaf2/net/util/kpoll.h>
#include <dekaf2/time/duration/kduration.h>
#include <dekaf2/system/os/ksystem.h>
#include <atomic>
#include <thread>

using namespace dekaf2;

TEST_CASE("KPoll")
{
	SECTION("interruptor wakes a poll")
	{
		KPollInterruptor Interruptor;

		// valid on ALL platforms - on Windows through a loopback socket pair
		REQUIRE ( Interruptor.IsValid() );

		// quiet after construction
		CHECK ( kPoll(Interruptor.GetFD(), POLLIN, KDuration()) == 0 );

		// a wake makes the fd readable, a clear drains it. Test with != 0: on
		// Windows POLLIN is the composite POLLRDNORM|POLLRDBAND, and a TCP
		// socket only ever raises POLLRDNORM
		Interruptor.Wake();
		CHECK ( (kPoll(Interruptor.GetFD(), POLLIN, chrono::seconds(5)) & POLLIN) != 0 );
		Interruptor.Clear();
		CHECK ( kPoll(Interruptor.GetFD(), POLLIN, KDuration()) == 0 );

		// a wake from another thread unblocks a waiting poll well before its timeout
		std::thread Waker([&Interruptor]()
		{
			kSleep(chrono::milliseconds(50));
			Interruptor.Wake();
		});

		KStopTime Took;
		CHECK ( (kPoll(Interruptor.GetFD(), POLLIN, chrono::seconds(10)) & POLLIN) != 0 );
		CHECK ( Took.elapsed() < chrono::seconds(5) );

		Waker.join();
	}

	SECTION("timeout above INT_MAX milliseconds waits without a limit")
	{
		KPollInterruptor Interruptor;
		REQUIRE ( Interruptor.IsValid() );

		std::thread Waker([&Interruptor]()
		{
			kSleep(chrono::milliseconds(50));
			Interruptor.Wake();
		});

		// 2^32 ms, truncated to an int, would be a timeout of 0
		CHECK ( (kPoll(Interruptor.GetFD(), POLLIN, chrono::milliseconds(int64_t(1) << 32)) & POLLIN) != 0 );

		Waker.join();
	}

	SECTION("Remove() tells if the file descriptor was still watched")
	{
		KPollInterruptor Readable;
		KPollInterruptor Silent;
		REQUIRE ( Readable.IsValid() );
		REQUIRE ( Silent.IsValid()   );

		std::atomic<int> iCalled { 0 };

		KPoll Poll(chrono::milliseconds(20));

		KPoll::Parameters Params;
		Params.iEvents  = POLLIN;
		Params.bOnce    = true;
		Params.Callback = [&iCalled](int, uint16_t, std::size_t)
		{
			++iCalled;
		};

		Poll.Add(Readable.GetFD(), Params);
		Poll.Add(Silent.GetFD(),   Params);

		// an entry that did not trigger is still there, once
		CHECK ( Poll.Remove(Silent.GetFD()) == true  );
		CHECK ( Poll.Remove(Silent.GetFD()) == false );

		// an entry that triggered was taken out by the watcher
		Readable.Wake();

		for (int i = 0; i < 2000 && iCalled == 0; ++i)
		{
			kSleep(chrono::milliseconds(1));
		}

		CHECK ( iCalled == 1 );
		CHECK ( Poll.Remove(Readable.GetFD()) == false );
	}

	SECTION("an event does not reach a new entry with the same fd number")
	{
		// Two descriptors trigger in the same poll. The callback of the one that is
		// served first takes the other one out, empties it and adds it again, as a
		// connection that ended and a new one that got its fd number. The event that
		// is still pending for that number must not reach the new entry.
		KPollInterruptor One;
		KPollInterruptor Two;
		REQUIRE ( One.IsValid() );
		REQUIRE ( Two.IsValid() );

		std::atomic<int> iTriggered { 0 };
		std::atomic<int> iStale     { 0 };

		KPoll Poll(chrono::milliseconds(20), /*bAutoStart=*/false);

		KPoll::Parameters Params;
		Params.iEvents  = POLLIN;
		Params.bOnce    = true;
		Params.Callback = [&](int fd, uint16_t, std::size_t)
		{
			++iTriggered;

			auto& Other = (fd == One.GetFD()) ? Two : One;

			Poll.Remove(Other.GetFD());
			Other.Clear();

			KPoll::Parameters Next;
			Next.iEvents  = POLLIN;
			Next.bOnce    = true;
			Next.Callback = [&iStale](int, uint16_t, std::size_t)
			{
				++iStale;
			};

			Poll.Add(Other.GetFD(), Next);
		};

		Poll.Add(One.GetFD(), Params);
		Poll.Add(Two.GetFD(), Params);

		// both are readable when the watcher polls for the first time
		One.Wake();
		Two.Wake();
		Poll.Start();

		for (int i = 0; i < 2000 && iTriggered == 0; ++i)
		{
			kSleep(chrono::milliseconds(1));
		}

		// a few more polls
		kSleep(chrono::milliseconds(100));

		CHECK ( iTriggered == 1 );
		CHECK ( iStale     == 0 );
	}
}
