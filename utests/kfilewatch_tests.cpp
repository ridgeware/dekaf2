#include "catch.hpp"

#include <dekaf2/system/filesystem/kfilewatch.h>
#include <dekaf2/system/filesystem/kfilesystem.h>
#include <dekaf2/system/os/ksystem.h>
#include <dekaf2/core/format/kformat.h>
#include <dekaf2/time/duration/kduration.h>
#include <atomic>
#include <mutex>
#include <utility>
#include <vector>

using namespace dekaf2;

namespace {

// a path below a directory, with the separator of the system: the reports use it
KString Below(KStringView sDirectory, KStringView sName)
{
	return kFormat("{}{}{}", sDirectory, kDirSep, sName);
}

// collects what a watch reports
class WatchLog
{

public:

	void Add(KFileWatch::Event What, KStringViewZ sPath)
	{
		std::lock_guard<std::mutex> Lock(m_Mutex);
		m_Reports.emplace_back(What, sPath);
	}

	std::size_t size() const
	{
		std::lock_guard<std::mutex> Lock(m_Mutex);
		return m_Reports.size();
	}

	// whether a path was reported with this event
	bool Has(KStringView sPath, KFileWatch::Event What = KFileWatch::Event::Changed) const
	{
		std::lock_guard<std::mutex> Lock(m_Mutex);

		for (const auto& Report : m_Reports)
		{
			if (Report.first == What && Report.second == sPath)
			{
				return true;
			}
		}

		return false;
	}

	// Whether the receiver was told to look at a path: with a report for the path, or
	// with the request to compare a directory above it. A directory that appears with
	// content may be reported in that second way.
	bool Covers(KStringView sPath) const
	{
		std::lock_guard<std::mutex> Lock(m_Mutex);

		for (const auto& Report : m_Reports)
		{
			if (Report.second == sPath)
			{
				return true;
			}

			if (Report.first == KFileWatch::Event::Rescan
				&& sPath.starts_with(Report.second)
				&& sPath[Report.second.size()] == kDirSep)
			{
				return true;
			}
		}

		return false;
	}

	// waits until the receiver was told to look at a path, see Covers() - the system
	// collects events for a moment before it delivers them
	bool WaitFor(KStringView sPath) const
	{
		for (int i = 0; i < 5000; ++i)
		{
			if (Covers(sPath))
			{
				return true;
			}

			kSleep(chrono::milliseconds(1));
		}

		return false;
	}

	// waits until exactly this event was reported for exactly this path
	bool WaitForReport(KStringView sPath, KFileWatch::Event What) const
	{
		for (int i = 0; i < 5000; ++i)
		{
			if (Has(sPath, What))
			{
				return true;
			}

			kSleep(chrono::milliseconds(1));
		}

		return false;
	}

	// waits until a change of exactly this path was reported
	bool WaitForChange(KStringView sPath) const
	{
		return WaitForReport(sPath, KFileWatch::Event::Changed);
	}

	// waits until the request to compare everything below this path was reported
	bool WaitForRescan(KStringView sPath) const
	{
		return WaitForReport(sPath, KFileWatch::Event::Rescan);
	}

	void clear()
	{
		std::lock_guard<std::mutex> Lock(m_Mutex);
		m_Reports.clear();
	}

private:

	mutable std::mutex                                   m_Mutex;
	std::vector<std::pair<KFileWatch::Event, KString>>   m_Reports;

}; // WatchLog

} // end of anonymous namespace

TEST_CASE("KFileWatch")
{
	SECTION("errors")
	{
		KFileWatch Watch;

		KTempDir Tmp;

		CHECK ( Watch.AddTree(Below(Tmp.Name(), "missing"), [](KFileWatch::Event, KStringViewZ) {}) == 0 );
		CHECK ( Watch.GetLastError() != "" );
		CHECK ( Watch.AddTree(Tmp.Name(), KFileWatch::Callback{}) == 0 );
		CHECK ( Watch.Remove(1) == false );
	}

	SECTION("changes in a tree")
	{
		KTempDir Tmp;
		WatchLog Log;

		KFileWatch Watch;

		auto iWatch = Watch.AddTree(Tmp.Name(), [&Log](KFileWatch::Event What, KStringViewZ sPath)
		{
			Log.Add(What, sPath);
		});

		REQUIRE ( iWatch != 0 );

		// the paths start with the directory as it was given - on macOS the temp
		// directory is reached through a symbolic link
		auto sFile = Below(Tmp.Name(), "one.txt");

		// a new file
		REQUIRE ( kWriteFile(sFile, "one") );
		CHECK   ( Log.WaitForChange(sFile) );

		// a change of the file
		Log.clear();
		REQUIRE ( kAppendFile(sFile, "more") );
		CHECK   ( Log.WaitForChange(sFile) );

		// a new directory, and a file in it
		auto sDir   = Below(Below(Tmp.Name(), "sub"), "deeper");
		auto sBelow = Below(sDir, "two.txt");

		REQUIRE ( kCreateDir(sDir) );
		CHECK   ( Log.WaitFor(sDir) );
		REQUIRE ( kWriteFile(sBelow, "two") );
		CHECK   ( Log.WaitForChange(sBelow) );

		// the end of a file
		Log.clear();
		REQUIRE ( kRemoveFile(sBelow) );
		CHECK   ( Log.WaitForChange(sBelow) );

		// nothing is reported after the watch ended
		CHECK ( Watch.Remove(iWatch) );

		auto iReports = Log.size();

		REQUIRE ( kWriteFile(Below(Tmp.Name(), "three.txt"), "three") );
		kSleep(chrono::milliseconds(200));

		CHECK ( Log.size() == iReports );
		CHECK ( Watch.Remove(iWatch) == false );
	}

	SECTION("directories that move")
	{
		KTempDir Tmp;
		KTempDir Outside;
		WatchLog Log;

		// a directory with content, not watched
		auto sOutside = Below(Outside.Name(), "moved");

		REQUIRE ( kCreateDir(Below(sOutside, "inner")) );
		REQUIRE ( kWriteFile(Below(Below(sOutside, "inner"), "old.txt"), "old") );

		KFileWatch Watch;

		auto iWatch = Watch.AddTree(Tmp.Name(), [&Log](KFileWatch::Event What, KStringViewZ sPath)
		{
			Log.Add(What, sPath);
		});

		REQUIRE ( iWatch != 0 );

		// it moves into the tree: the directory is reported, and what happens in its
		// directories from then on
		auto sMoved = Below(Tmp.Name(), "moved");

		REQUIRE ( kRename(sOutside, sMoved) );
		CHECK   ( Log.WaitForChange(sMoved) );

#if DEKAF2_IS_LINUX
		// inotify has no events for what the directory contained already, the
		// receiver is asked to look
		CHECK   ( Log.WaitForRescan(sMoved) );
#endif

		auto sNew = Below(Below(sMoved, "inner"), "new.txt");

		Log.clear();
		REQUIRE ( kWriteFile(sNew, "new") );
		CHECK   ( Log.WaitForChange(sNew) );

		// it gets another name: both names are reported, and changes come with the new one
		auto sRenamed = Below(Tmp.Name(), "renamed");

		Log.clear();
		REQUIRE ( kRename(sMoved, sRenamed) );
		CHECK   ( Log.WaitForChange(sMoved)   );
		CHECK   ( Log.WaitForChange(sRenamed) );

		auto sLater = Below(Below(sRenamed, "inner"), "later.txt");

		Log.clear();
		REQUIRE ( kWriteFile(sLater, "later") );
		CHECK   ( Log.WaitForChange(sLater) );
	}

	SECTION("the watched directory is removed")
	{
		KTempDir Tmp;
		WatchLog Log;

		auto sRoot = Below(Tmp.Name(), "root");

		REQUIRE ( kCreateDir(sRoot) );

		KFileWatch Watch;

		auto iWatch = Watch.AddTree(sRoot, [&Log](KFileWatch::Event What, KStringViewZ sPath)
		{
			Log.Add(What, sPath);
		});

		REQUIRE ( iWatch != 0 );
		REQUIRE ( kRemoveDir(sRoot) );
		CHECK   ( Log.WaitForRescan(sRoot) );
	}

	SECTION("two trees")
	{
		KTempDir TmpOne;
		KTempDir TmpTwo;
		WatchLog LogOne;
		WatchLog LogTwo;

		KFileWatch Watch;

		auto iOne = Watch.AddTree(TmpOne.Name(), [&LogOne](KFileWatch::Event What, KStringViewZ sPath)
		{
			LogOne.Add(What, sPath);
		});

		auto iTwo = Watch.AddTree(TmpTwo.Name(), [&LogTwo](KFileWatch::Event What, KStringViewZ sPath)
		{
			LogTwo.Add(What, sPath);
		});

		REQUIRE ( iOne != 0    );
		REQUIRE ( iTwo != 0    );
		CHECK   ( iOne != iTwo );

		auto sOne = Below(TmpOne.Name(), "file.txt");
		auto sTwo = Below(TmpTwo.Name(), "file.txt");

		REQUIRE ( kWriteFile(sOne, "one") );
		REQUIRE ( kWriteFile(sTwo, "two") );

		CHECK ( LogOne.WaitForChange(sOne) );
		CHECK ( LogTwo.WaitForChange(sTwo) );
		CHECK ( LogOne.Has(sTwo) == false );
		CHECK ( LogTwo.Has(sOne) == false );

		// the watches end with the instance
	}

	SECTION("Remove() waits for a running callback")
	{
		KTempDir Tmp;

		std::atomic<bool> bEntered { false };
		std::atomic<bool> bDone    { false };

		KFileWatch Watch;

		auto iWatch = Watch.AddTree(Tmp.Name(), [&](KFileWatch::Event, KStringViewZ)
		{
			bEntered = true;
			kSleep(chrono::milliseconds(200));
			bDone = true;
		});

		REQUIRE ( iWatch != 0 );
		REQUIRE ( kWriteFile(Below(Tmp.Name(), "file.txt"), "x") );

		for (int i = 0; i < 5000 && !bEntered; ++i)
		{
			kSleep(chrono::milliseconds(1));
		}

		REQUIRE ( bEntered );

		CHECK ( Watch.Remove(iWatch) );
		CHECK ( bDone );
	}

	SECTION("a callback removes its own watch")
	{
		KTempDir Tmp;

		std::atomic<int>          iCalled  { 0 };
		std::atomic<bool>         bRemoved { false };
		std::atomic<std::size_t>  iWatch   { 0 };

		KFileWatch Watch;

		iWatch = Watch.AddTree(Tmp.Name(), [&](KFileWatch::Event, KStringViewZ)
		{
			++iCalled;

			// the handle is stored after AddTree() returned
			while (!iWatch)
			{
				kSleep(chrono::milliseconds(1));
			}

			bRemoved = Watch.Remove(iWatch);
		});

		REQUIRE ( iWatch != 0 );
		REQUIRE ( kWriteFile(Below(Tmp.Name(), "one.txt"), "x") );

		for (int i = 0; i < 5000 && !bRemoved; ++i)
		{
			kSleep(chrono::milliseconds(1));
		}

		CHECK ( bRemoved );

		REQUIRE ( kWriteFile(Below(Tmp.Name(), "two.txt"), "x") );
		kSleep(chrono::milliseconds(200));

		CHECK ( iCalled == 1 );
	}

	SECTION("a path that changes often while a callback runs")
	{
		// reports that say the same do not pile up behind a callback that takes long
		KTempDir Tmp;

		auto sFile = Below(Tmp.Name(), "busy.txt");

		REQUIRE ( kWriteFile(sFile, "x") );

		std::atomic<int>  iCalled  { 0 };
		std::atomic<bool> bRelease { false };

		KFileWatch Watch;

		auto iWatch = Watch.AddTree(Tmp.Name(), [&](KFileWatch::Event, KStringViewZ)
		{
			if (++iCalled == 1)
			{
				// the first callback holds the thread until all changes are made
				for (int i = 0; i < 5000 && !bRelease; ++i)
				{
					kSleep(chrono::milliseconds(1));
				}
			}
		});

		REQUIRE ( iWatch != 0 );
		REQUIRE ( kAppendFile(sFile, "x") );

		for (int i = 0; i < 5000 && iCalled == 0; ++i)
		{
			kSleep(chrono::milliseconds(1));
		}

		REQUIRE ( iCalled == 1 );

		for (int i = 0; i < 100; ++i)
		{
			REQUIRE ( kAppendFile(sFile, "x") );
		}

		// the system collects events for a moment before it delivers them
		kSleep(chrono::milliseconds(100));

		bRelease = true;

		for (int i = 0; i < 5000 && iCalled < 2; ++i)
		{
			kSleep(chrono::milliseconds(1));
		}

		kSleep(chrono::milliseconds(50));

		CHECK ( iCalled >= 2  );
		CHECK ( iCalled <= 10 );
	}
}

TEST_CASE("KFileWatch files and directories")
{
	SECTION("a file")
	{
		KTempDir Tmp;
		WatchLog Log;

		// the file does not exist yet
		auto sFile  = Below(Tmp.Name(), "config.txt");
		auto sOther = Below(Tmp.Name(), "other.txt");

		KFileWatch Watch;

		auto iWatch = Watch.AddFile(sFile, [&Log](KFileWatch::Event What, KStringViewZ sPath)
		{
			Log.Add(What, sPath);
		});

		REQUIRE ( iWatch != 0 );

		REQUIRE ( kWriteFile(sFile, "one") );
		CHECK   ( Log.WaitForReport(sFile, KFileWatch::Event::Created) );

		REQUIRE ( kAppendFile(sFile, " and more") );
		CHECK   ( Log.WaitForReport(sFile, KFileWatch::Event::Modified) );

		// another file takes its place, as editors and log rotations do it
		Log.clear();
		REQUIRE ( kWriteFile(sOther, "replacement") );
		REQUIRE ( kRename(sOther, sFile) );
		CHECK   ( Log.WaitForReport(sFile, KFileWatch::Event::Created) );

		REQUIRE ( kRemoveFile(sFile) );
		CHECK   ( Log.WaitForReport(sFile, KFileWatch::Event::Removed) );

		// the other files of the directory are not reported
		CHECK   ( Log.Has(sOther, KFileWatch::Event::Created) == false );
		CHECK   ( Log.Has(sOther, KFileWatch::Event::Removed) == false );

		CHECK   ( Watch.Remove(iWatch) );
	}

	SECTION("the entries of a directory")
	{
		KTempDir Tmp;
		WatchLog Log;

		auto sOld = Below(Tmp.Name(), "old.txt");

		REQUIRE ( kWriteFile(sOld, "old") );

		KFileWatch Watch;

		auto iWatch = Watch.AddDirectory(Tmp.Name(), [&Log](KFileWatch::Event What, KStringViewZ sPath)
		{
			Log.Add(What, sPath);
		});

		REQUIRE ( iWatch != 0 );

		auto sNew = Below(Tmp.Name(), "new.txt");

		REQUIRE ( kWriteFile(sNew, "new") );
		CHECK   ( Log.WaitForReport(sNew, KFileWatch::Event::Created) );

		REQUIRE ( kAppendFile(sOld, " and more") );
		CHECK   ( Log.WaitForReport(sOld, KFileWatch::Event::Modified) );

		// a subdirectory is an entry, what happens in it is not reported
		auto sSub    = Below(Tmp.Name(), "sub");
		auto sInside = Below(sSub, "inside.txt");

		REQUIRE ( kCreateDir(sSub) );
		CHECK   ( Log.WaitForReport(sSub, KFileWatch::Event::Created) );
		REQUIRE ( kWriteFile(sInside, "inside") );

		REQUIRE ( kRemoveFile(sOld) );
		CHECK   ( Log.WaitForReport(sOld, KFileWatch::Event::Removed) );

		CHECK   ( Log.Has(sInside, KFileWatch::Event::Created) == false );
		// the file that was there before the watch was never reported as new
		CHECK   ( Log.Has(sOld, KFileWatch::Event::Created) == false );
	}

	SECTION("several watches in one directory")
	{
		KTempDir Tmp;
		WatchLog LogOne;
		WatchLog LogTwo;
		WatchLog LogAll;

		auto sOne = Below(Tmp.Name(), "one.txt");
		auto sTwo = Below(Tmp.Name(), "two.txt");

		KFileWatch Watch;

		auto iOne = Watch.AddFile(sOne, [&LogOne](KFileWatch::Event What, KStringViewZ sPath)
		{
			LogOne.Add(What, sPath);
		});

		auto iTwo = Watch.AddFile(sTwo, [&LogTwo](KFileWatch::Event What, KStringViewZ sPath)
		{
			LogTwo.Add(What, sPath);
		});

		auto iAll = Watch.AddDirectory(Tmp.Name(), [&LogAll](KFileWatch::Event What, KStringViewZ sPath)
		{
			LogAll.Add(What, sPath);
		});

		REQUIRE ( iOne != 0 );
		REQUIRE ( iTwo != 0 );
		REQUIRE ( iAll != 0 );

		REQUIRE ( kWriteFile(sOne, "one") );
		REQUIRE ( kWriteFile(sTwo, "two") );

		CHECK ( LogOne.WaitForReport(sOne, KFileWatch::Event::Created) );
		CHECK ( LogTwo.WaitForReport(sTwo, KFileWatch::Event::Created) );
		CHECK ( LogAll.WaitForReport(sOne, KFileWatch::Event::Created) );
		CHECK ( LogAll.WaitForReport(sTwo, KFileWatch::Event::Created) );
		CHECK ( LogOne.Has(sTwo, KFileWatch::Event::Created) == false );
		CHECK ( LogTwo.Has(sOne, KFileWatch::Event::Created) == false );

		// the others go on when one of them ends
		CHECK ( Watch.Remove(iOne) );
		CHECK ( Watch.Remove(iAll) );

		REQUIRE ( kRemoveFile(sTwo) );
		CHECK   ( LogTwo.WaitForReport(sTwo, KFileWatch::Event::Removed) );
	}

	SECTION("a file in a directory with other files that change")
	{
		KTempDir Tmp;

		std::atomic<int> iCalled { 0 };

		auto sFile  = Below(Tmp.Name(), "watched.txt");
		auto sOther = Below(Tmp.Name(), "busy.txt");

		REQUIRE ( kWriteFile(sFile, "x") );

		KFileWatch Watch;

		auto iWatch = Watch.AddFile(sFile, [&iCalled](KFileWatch::Event, KStringViewZ)
		{
			++iCalled;
		});

		REQUIRE ( iWatch != 0 );

		// what happens to its neighbours is not its business
		for (int i = 0; i < 20; ++i)
		{
			REQUIRE ( kAppendFile(sOther, "line\n") );
		}

		REQUIRE ( kRemoveFile(sOther) );

		// its own change comes last, and is the only one that is told
		REQUIRE ( kAppendFile(sFile, "y") );

		for (int i = 0; i < 5000 && iCalled == 0; ++i)
		{
			kSleep(chrono::milliseconds(1));
		}

		kSleep(chrono::milliseconds(50));

		CHECK ( iCalled == 1 );
	}

	SECTION("a settle time")
	{
		KTempDir Tmp;
		WatchLog Log;

		auto sFile = Below(Tmp.Name(), "written-in-steps.txt");

		KFileWatch Watch;

		auto iWatch = Watch.AddFile(sFile, [&Log](KFileWatch::Event What, KStringViewZ sPath)
		{
			Log.Add(What, sPath);
		},
		chrono::milliseconds(150));

		REQUIRE ( iWatch != 0 );

		// three steps, each within the settle time of the one before
		REQUIRE ( kWriteFile (sFile, "one") );
		kSleep(chrono::milliseconds(50));
		REQUIRE ( kAppendFile(sFile, " two") );
		kSleep(chrono::milliseconds(50));
		REQUIRE ( kAppendFile(sFile, " three") );

		KStopTime Timer;

		// nothing is told while the file is still being written
		CHECK ( Log.size() == 0 );
		CHECK ( Log.WaitForReport(sFile, KFileWatch::Event::Created) );
		CHECK ( Timer.elapsed() >= chrono::milliseconds(100) );

		// and then all steps are one report
		kSleep(chrono::milliseconds(200));
		CHECK ( Log.size() == 1 );
	}

	SECTION("the shared instance")
	{
		KTempDir Tmp;
		WatchLog Log;

		auto sFile = Below(Tmp.Name(), "shared.txt");

		CHECK ( &KFileWatch::Shared() == &KFileWatch::Shared() );

		auto iWatch = KFileWatch::Shared().AddFile(sFile, [&Log](KFileWatch::Event What, KStringViewZ sPath)
		{
			Log.Add(What, sPath);
		});

		REQUIRE ( iWatch != 0 );
		REQUIRE ( kWriteFile(sFile, "x") );
		CHECK   ( Log.WaitForReport(sFile, KFileWatch::Event::Created) );

		// the instance outlives this test, the watch must not
		CHECK   ( KFileWatch::Shared().Remove(iWatch) );
	}
}

TEST_CASE("KFileWatch many watches")
{
	SECTION("more files than a system may have inotify instances")
	{
		KTempDir Tmp;

		std::atomic<int> iFirst  { 0 };
		std::atomic<int> iLast   { 0 };
		std::atomic<int> iOthers { 0 };

		KFileWatch Watch;

		std::vector<KFileWatch::Handle> Handles;

		for (int i = 0; i < 200; ++i)
		{
			Handles.push_back(Watch.AddFile(Below(Tmp.Name(), kFormat("file-{}.txt", i)), [&iFirst, &iLast, &iOthers, i](KFileWatch::Event, KStringViewZ)
			{
				if (i == 0)
				{
					++iFirst;
				}
				else if (i == 199)
				{
					++iLast;
				}
				else
				{
					++iOthers;
				}
			}));

			REQUIRE ( Handles.back() != 0 );
		}

		// each of them hears of its own file only
		REQUIRE ( kWriteFile(Below(Tmp.Name(), "file-0.txt"),   "x") );
		REQUIRE ( kWriteFile(Below(Tmp.Name(), "file-199.txt"), "x") );

		for (int i = 0; i < 5000 && (iFirst == 0 || iLast == 0); ++i)
		{
			kSleep(chrono::milliseconds(1));
		}

		kSleep(chrono::milliseconds(50));

		// A new file may be told twice, as created and as modified, when the watch
		// looks at it before its content is written.
		CHECK ( iFirst  >= 1 );
		CHECK ( iLast   >= 1 );
		CHECK ( iOthers == 0 );

		for (auto iWatch : Handles)
		{
			CHECK ( Watch.Remove(iWatch) );
		}
	}

	SECTION("two watches of one file")
	{
		KTempDir Tmp;
		WatchLog LogOne;
		WatchLog LogTwo;

		auto sFile = Below(Tmp.Name(), "both.txt");

		KFileWatch Watch;

		auto iOne = Watch.AddFile(sFile, [&LogOne](KFileWatch::Event What, KStringViewZ sPath)
		{
			LogOne.Add(What, sPath);
		});

		auto iTwo = Watch.AddFile(sFile, [&LogTwo](KFileWatch::Event What, KStringViewZ sPath)
		{
			LogTwo.Add(What, sPath);
		});

		REQUIRE ( iOne != 0 );
		REQUIRE ( iTwo != 0 );

		REQUIRE ( kWriteFile(sFile, "one") );
		CHECK   ( LogOne.WaitForReport(sFile, KFileWatch::Event::Created) );
		CHECK   ( LogTwo.WaitForReport(sFile, KFileWatch::Event::Created) );

		// the second one goes on when the first one ends
		CHECK   ( Watch.Remove(iOne) );
		REQUIRE ( kAppendFile(sFile, " and more") );
		CHECK   ( LogTwo.WaitForReport(sFile, KFileWatch::Event::Modified) );
		REQUIRE ( kRemoveFile(sFile) );
		CHECK   ( LogTwo.WaitForReport(sFile, KFileWatch::Event::Removed) );
		CHECK   ( LogOne.Has(sFile, KFileWatch::Event::Removed) == false );
	}
}

TEST_CASE("KFileWatch without the system")
{
	// what a watch does when the system cannot serve it: it compares in an interval
	KFileWatch Watch;

	Watch.SetPollInterval(chrono::milliseconds(20));
	Watch.SetPollOnly();

	SECTION("a file")
	{
		KTempDir Tmp;
		WatchLog Log;

		auto sFile = Below(Tmp.Name(), "polled.txt");

		auto iWatch = Watch.AddFile(sFile, [&Log](KFileWatch::Event What, KStringViewZ sPath)
		{
			Log.Add(What, sPath);
		});

		REQUIRE ( iWatch != 0 );

		REQUIRE ( kWriteFile(sFile, "one") );
		CHECK   ( Log.WaitForReport(sFile, KFileWatch::Event::Created) );
		REQUIRE ( kAppendFile(sFile, " and more") );
		CHECK   ( Log.WaitForReport(sFile, KFileWatch::Event::Modified) );
		REQUIRE ( kRemoveFile(sFile) );
		CHECK   ( Log.WaitForReport(sFile, KFileWatch::Event::Removed) );

		CHECK   ( Watch.Remove(iWatch) );

		auto iReports = Log.size();

		REQUIRE ( kWriteFile(sFile, "again") );
		kSleep(chrono::milliseconds(100));
		CHECK   ( Log.size() == iReports );
	}

	SECTION("the entries of a directory")
	{
		KTempDir Tmp;
		WatchLog Log;

		auto sOld = Below(Tmp.Name(), "old.txt");
		auto sNew = Below(Tmp.Name(), "new.txt");

		REQUIRE ( kWriteFile(sOld, "old") );

		auto iWatch = Watch.AddDirectory(Tmp.Name(), [&Log](KFileWatch::Event What, KStringViewZ sPath)
		{
			Log.Add(What, sPath);
		});

		REQUIRE ( iWatch != 0 );

		REQUIRE ( kWriteFile(sNew, "new") );
		CHECK   ( Log.WaitForReport(sNew, KFileWatch::Event::Created) );
		REQUIRE ( kRemoveFile(sOld) );
		CHECK   ( Log.WaitForReport(sOld, KFileWatch::Event::Removed) );
		CHECK   ( Log.Has(sOld, KFileWatch::Event::Created) == false );
	}

	SECTION("a missing directory is still an error")
	{
		KTempDir Tmp;

		auto sMissing = Below(Tmp.Name(), "missing");

		CHECK ( Watch.AddDirectory(sMissing, [](KFileWatch::Event, KStringViewZ) {}) == 0 );
		CHECK ( Watch.AddFile(Below(sMissing, "file.txt"), [](KFileWatch::Event, KStringViewZ) {}) == 0 );
		CHECK ( Watch.GetLastError() != "" );
	}
}
