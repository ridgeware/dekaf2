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

#include <dekaf2/system/filesystem/kfilewatch.h>
#include <dekaf2/system/filesystem/bits/kfilewatchsystem.h>
#include <dekaf2/system/filesystem/kfilesystem.h>
#include <dekaf2/core/format/kformat.h>
#include <dekaf2/core/logging/klog.h>
#include <dekaf2/threading/execution/kthreads.h>
#include <dekaf2/time/clock/ktime.h>

#if DEKAF2_IS_WINDOWS
	#include <dekaf2/core/strings/kutf.h>
	#include <windows.h>
	#include <array>
	#include <string>
#elif DEKAF2_IS_MACOS
	#include <sys/param.h>
	#include <sys/mount.h>
#else
	#include <sys/vfs.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <utility>

DEKAF2_NAMESPACE_BEGIN

namespace {

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// what is remembered about a path, to tell what happened to it
struct PathState
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{
	bool      bExists { false };
	uint64_t  iInode  { 0 };
	uint64_t  iSize   { 0 };
	KUnixTime tModified;

	/// the state of a path right now
	static PathState Of(KStringViewZ sPath)
	{
		PathState State;
		KFileStat Stat(sPath);

		if (Stat.Exists())
		{
			State.bExists   = true;
			State.iInode    = Stat.Inode();
			State.iSize     = Stat.Size();
			State.tModified = Stat.ModificationTime();
		}

		return State;
	}

	/// @return false if nothing happened between the two states, else What is set
	static bool Compare(const PathState& Before, const PathState& Now, KFileWatch::Event& What)
	{
		if (!Before.bExists && !Now.bExists)
		{
			return false;
		}

		if (!Now.bExists)
		{
			What = KFileWatch::Event::Removed;
		}
		else if (!Before.bExists || Before.iInode != Now.iInode)
		{
			// also another file under the same name
			What = KFileWatch::Event::Created;
		}
		else if (Before.iSize != Now.iSize || Before.tModified != Now.tModified)
		{
			What = KFileWatch::Event::Modified;
		}
		else
		{
			return false;
		}

		return true;
	}

}; // PathState

//-----------------------------------------------------------------------------
/// a path without separators at its end - but not without the one after a drive
/// letter of Windows, "C:" is another directory than "C:\"
KString TrimPath(KStringView sPath)
//-----------------------------------------------------------------------------
{
	while (sPath.size() > 1
	       && detail::kAllowedDirSep.contains(sPath.back())
	       && sPath.back() != ':'
	       && sPath[sPath.size() - 2] != ':')
	{
		sPath.remove_suffix(1);
	}

	return sPath;

} // TrimPath

//-----------------------------------------------------------------------------
/// Whether a path is on a filesystem that other machines change as well. The systems
/// report only the changes that are made on this machine.
bool IsOnNetwork(KStringViewZ sPath)
//-----------------------------------------------------------------------------
{
#if DEKAF2_IS_WINDOWS

	std::array<wchar_t, MAX_PATH + 1> Volume;

	if (!::GetVolumePathNameW(kutf::Convert<std::wstring>(sPath).c_str(), Volume.data(), static_cast<DWORD>(Volume.size())))
	{
		return false;
	}

	return ::GetDriveTypeW(Volume.data()) == DRIVE_REMOTE;

#elif DEKAF2_IS_MACOS

	struct statfs Info;

	if (::statfs(sPath.c_str(), &Info) != 0)
	{
		return false;
	}

	return (Info.f_flags & MNT_LOCAL) == 0;

#else

	struct statfs Info;

	if (::statfs(sPath.c_str(), &Info) != 0)
	{
		return false;
	}

	// the numbers of linux/magic.h and of the headers of the filesystems
	switch (static_cast<uint32_t>(Info.f_type))
	{
		case 0x00006969: // NFS
		case 0x0000517B: // SMB
		case 0xFF534D42: // CIFS
		case 0xFE534D42: // SMB 2 and 3
		case 0x00C36400: // Ceph
		case 0x01021997: // 9p
		case 0x5346414F: // AFS
		case 0x47504653: // GPFS
		case 0x0BD00BD0: // Lustre
		case 0x65735546: // FUSE, which may reach over a network or into another machine
			return true;

		default:
			return false;
	}

#endif

} // IsOnNetwork

//-----------------------------------------------------------------------------
/// the entries of a directory with their states
KUnorderedMap<KString, PathState> ReadEntries(const KString& sDirectory)
//-----------------------------------------------------------------------------
{
	KUnorderedMap<KString, PathState> Entries;

	KDirectory Directory(sDirectory);

	for (const auto& Entry : Directory)
	{
		Entries.insert({ Entry.Filename(), PathState::Of(kFormat("{}{}{}", sDirectory, kDirSep, Entry.Filename())) });
	}

	return Entries;

} // ReadEntries

} // end of anonymous namespace

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// One watch of the user. After it is added, its state is only used by the thread
/// that calls the callbacks.
struct KFileWatch::Watch
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{
	Kind              What       { Kind::Tree };
	Callback          Notify;
	KString           sPath;                // the tree, the file or the directory, without separators at the end
	KString           sDirectory;           // Tree and Directory: the directory that the system part watches
	KDuration         SettleTime;           // how long a path has to be quiet before its change is told
	Handle            iFeed      { 0 };     // the watch of the system part, 0 if there is none
	bool              bPolled    { false }; // compared in the poll interval
	std::atomic<bool> bRemoved   { false }; // set by Remove(), no callback starts afterwards
	PathState         File;                 // File: its state
	KUnorderedMap<KString, PathState> Entries; // Directory: the states of its entries

	/// calls the callback, unless the watch was removed meanwhile
	void Tell(Event What, KStringViewZ sPath) const
	{
		if (!bRemoved)
		{
			Notify(What, sPath);
		}
	}

}; // Watch

//-----------------------------------------------------------------------------
KFileWatch::KFileWatch() = default;
//-----------------------------------------------------------------------------

//-----------------------------------------------------------------------------
KFileWatch& KFileWatch::Shared()
//-----------------------------------------------------------------------------
{
	// Never destroyed: objects that live until the very end of the process, like KLog,
	// have their watches here and remove them when they end themselves.
	static auto* s_Shared = new KFileWatch();

	return *s_Shared;

} // Shared

//-----------------------------------------------------------------------------
void KFileWatch::SetPollInterval(KDuration Interval)
//-----------------------------------------------------------------------------
{
	{
		std::lock_guard<std::mutex> Lock(m_Mutex);

		// not without any pause
		m_PollInterval = std::max<KDuration>(Interval, chrono::milliseconds(10));
		m_bPollChanged = true;
	}

	m_Wakeup.notify_one();

} // SetPollInterval

//-----------------------------------------------------------------------------
void KFileWatch::SetPollOnly(bool bYesNo)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	m_bPollOnly = bYesNo;

} // SetPollOnly

//-----------------------------------------------------------------------------
KFileWatch::~KFileWatch()
//-----------------------------------------------------------------------------
{
	// the system part reports into this object - end it first
	m_System.reset();

	{
		std::lock_guard<std::mutex> Lock(m_Mutex);
		m_bStop = true;
	}

	m_Wakeup.notify_all();

	if (m_Thread.joinable())
	{
		m_Thread.join();
	}

} // dtor

//-----------------------------------------------------------------------------
KFileWatch::Handle KFileWatch::AddTree(KStringViewZ sPath, Callback Notify)
//-----------------------------------------------------------------------------
{
	return Add(Kind::Tree, sPath, std::move(Notify), KDuration());

} // AddTree

//-----------------------------------------------------------------------------
KFileWatch::Handle KFileWatch::AddFile(KStringViewZ sPath, Callback Notify, KDuration SettleTime)
//-----------------------------------------------------------------------------
{
	return Add(Kind::File, sPath, std::move(Notify), SettleTime);

} // AddFile

//-----------------------------------------------------------------------------
KFileWatch::Handle KFileWatch::AddDirectory(KStringViewZ sPath, Callback Notify, KDuration SettleTime)
//-----------------------------------------------------------------------------
{
	return Add(Kind::Directory, sPath, std::move(Notify), SettleTime);

} // AddDirectory

//-----------------------------------------------------------------------------
KFileWatch::Handle KFileWatch::Add(Kind What, KStringViewZ sPath, Callback Notify, KDuration SettleTime)
//-----------------------------------------------------------------------------
{
	if (!Notify)
	{
		SetError("no callback for the watch");
		return 0;
	}

	auto NewWatch = std::make_shared<Watch>();

	NewWatch->What       = What;
	NewWatch->Notify     = std::move(Notify);
	NewWatch->sPath      = TrimPath(sPath);
	NewWatch->SettleTime = SettleTime;

	// a file or directory can also be compared in an interval, a tree needs the system
	auto bCanPoll = What != Kind::Tree;

	switch (What)
	{
		case Kind::Tree:
			NewWatch->sDirectory = NewWatch->sPath;
			break;

		case Kind::Directory:
			NewWatch->sDirectory = NewWatch->sPath;

			if (!kDirExists(NewWatch->sDirectory))
			{
				SetError(kFormat("cannot watch {}: not a directory", sPath));
				return 0;
			}
			break;

		case Kind::File:
			if (!kDirExists(KString(kDirname(NewWatch->sPath))))
			{
				SetError(kFormat("cannot watch {}: its directory does not exist", sPath));
				return 0;
			}
			break;
	}

	// only the watches of the entries of one directory share a watch of the system part
	auto bShared = What == Kind::Directory;

	std::lock_guard<std::mutex> Change(m_ChangeMutex);

	Handle iFeed    { 0 };
	bool   bNewFeed { false };
	bool   bSystem  { true  };

	{
		std::lock_guard<std::mutex> Lock(m_Mutex);

		if (!m_Thread.joinable())
		{
			m_Thread = kMakeThread(KThreadName("filewatch"), &KFileWatch::Dispatch, this);
		}

		bSystem = !(bCanPoll && m_bPollOnly);
	}

	if (bSystem)
	{
		std::lock_guard<std::mutex> Lock(m_Mutex);

		if (!m_System)
		{
			m_System = detail::KFileWatchSystem::Create([this](Handle iFeed, Event What, KString sPath)
			{
				Enqueue(iFeed, What, std::move(sPath));
			});
		}

		if (bShared)
		{
			auto it = m_DirectoryFeeds.find(NewWatch->sDirectory);

			if (it != m_DirectoryFeeds.end())
			{
				iFeed = it->second;
			}
		}

		if (!iFeed)
		{
			// known before the system part starts to report
			iFeed    = ++m_iLastHandle;
			bNewFeed = true;
			m_Feeds.insert({ iFeed, std::vector<Handle>{} });
		}
	}

	if (bNewFeed)
	{
		KString sError;

		// not under the mutex: the system part reports from its own threads, which take it
		auto bAdded = What == Kind::File
			? m_System->AddFile(iFeed, NewWatch->sPath, sError)
			: m_System->Add(iFeed, NewWatch->sDirectory, What == Kind::Tree, sError);

		if (!bAdded)
		{
			{
				std::lock_guard<std::mutex> Lock(m_Mutex);
				m_Feeds.erase(iFeed);
			}

			if (!bCanPoll)
			{
				SetError(sError);
				return 0;
			}

			// the watch keeps its promise without the system, only later
			kDebug(1, "{} - comparing it in an interval instead", sError);

			iFeed    = 0;
			bNewFeed = false;
		}
	}

	// without the system, and where the system does not see all changes
	NewWatch->bPolled = bCanPoll && (!iFeed || IsOnNetwork(What == Kind::File ? KString(kDirname(NewWatch->sPath)) : NewWatch->sDirectory));

	Handle iWatch { 0 };

	{
		// The state is taken under the mutex, and after the system part watches: a
		// change from here on waits as a report until this watch is known, and is then
		// compared with this state.
		std::lock_guard<std::mutex> Lock(m_Mutex);

		switch (What)
		{
			case Kind::Tree:
				break;

			case Kind::File:
				NewWatch->File = PathState::Of(NewWatch->sPath);
				break;

			case Kind::Directory:
				NewWatch->Entries = ReadEntries(NewWatch->sDirectory);
				break;
		}

		// a watch that has a watch of the system part for itself takes its handle
		iWatch          = (bShared || !iFeed) ? ++m_iLastHandle : iFeed;
		NewWatch->iFeed = iFeed;

		m_Watches.insert({ iWatch, NewWatch });

		if (iFeed)
		{
			m_Feeds.find(iFeed)->second.push_back(iWatch);
		}

		if (bNewFeed && bShared)
		{
			m_DirectoryFeeds.insert({ NewWatch->sDirectory, iFeed });
		}

		if (NewWatch->bPolled)
		{
			m_Polled.push_back(iWatch);
			m_bPollChanged = true;
		}
	}

	if (NewWatch->bPolled)
	{
		// the thread has to start its timer
		m_Wakeup.notify_one();
	}

	kDebug(2, "watch {}: {}", iWatch, sPath);

	return iWatch;

} // Add

//-----------------------------------------------------------------------------
bool KFileWatch::Remove(Handle iWatch)
//-----------------------------------------------------------------------------
{
	bool bFound { false };

	{
		std::lock_guard<std::mutex> Change(m_ChangeMutex);

		Handle iFeedToEnd { 0 };

		{
			std::lock_guard<std::mutex> Lock(m_Mutex);

			auto it = m_Watches.find(iWatch);

			if (it != m_Watches.end())
			{
				auto Removed = it->second;

				// from now on no callback of this watch starts
				Removed->bRemoved = true;
				m_Watches.erase(it);
				bFound = true;

				if (Removed->bPolled)
				{
					m_Polled.erase(std::remove(m_Polled.begin(), m_Polled.end(), iWatch), m_Polled.end());
				}

				auto itFeed = m_Feeds.find(Removed->iFeed);

				if (itFeed != m_Feeds.end())
				{
					auto& Fed = itFeed->second;

					Fed.erase(std::remove(Fed.begin(), Fed.end(), iWatch), Fed.end());

					if (Fed.empty())
					{
						// it was the last watch that the system part fed with this one
						iFeedToEnd = Removed->iFeed;
						m_Feeds.erase(itFeed);

						if (Removed->What == Kind::Directory)
						{
							m_DirectoryFeeds.erase(Removed->sDirectory);
						}
					}
				}
			}
		}

		if (iFeedToEnd)
		{
			// not under the mutex: the system part waits for its reports, which take it
			m_System->Remove(iFeedToEnd);
		}
	}

	if (!bFound)
	{
		return SetError(kFormat("unknown watch {}", iWatch));
	}

	if (std::this_thread::get_id() != m_Thread.get_id())
	{
		// wait for a callback of this watch that runs right now
		std::unique_lock<std::mutex> Lock(m_Mutex);

		m_CallbackDone.wait(Lock, [this, iWatch]()
		{
			return m_iRunning != iWatch;
		});
	}

	kDebug(2, "watch {}: removed", iWatch);

	return true;

} // Remove

//-----------------------------------------------------------------------------
void KFileWatch::Enqueue(Handle iFeed, Event What, KString sPath)
//-----------------------------------------------------------------------------
{
	{
		std::lock_guard<std::mutex> Lock(m_Mutex);
		m_Reports.push_back({ iFeed, What, std::move(sPath) });
	}

	m_Wakeup.notify_one();

} // Enqueue

//-----------------------------------------------------------------------------
void KFileWatch::Deliver(Watch& Target, const Report& Next)
//-----------------------------------------------------------------------------
{
	switch (Target.What)
	{
		case Kind::Tree:
			Target.Tell(Next.What, Next.sPath);
			break;

		case Kind::File:
		{
			// the report only says to look - what happened shows the comparison
			auto  Now = PathState::Of(Target.sPath);
			Event What { Event::Modified };

			if (PathState::Compare(Target.File, Now, What))
			{
				Target.File = Now;
				Target.Tell(What, Target.sPath);
			}

			break;
		}

		case Kind::Directory:
		{
			std::vector<std::pair<Event, KString>> Events;

			if (Next.What == Event::Rescan)
			{
				// reports were lost, or the directory itself is gone: compare all entries
				auto Now = ReadEntries(Target.sDirectory);

				for (const auto& Entry : Target.Entries)
				{
					if (Now.find(Entry.first) == Now.end())
					{
						Events.emplace_back(Event::Removed, kFormat("{}{}{}", Target.sDirectory, kDirSep, Entry.first));
					}
				}

				for (const auto& Entry : Now)
				{
					auto  it = Target.Entries.find(Entry.first);
					Event What { Event::Modified };

					if (PathState::Compare(it == Target.Entries.end() ? PathState{} : it->second, Entry.second, What))
					{
						Events.emplace_back(What, kFormat("{}{}{}", Target.sDirectory, kDirSep, Entry.first));
					}
				}

				Target.Entries = std::move(Now);
			}
			else if (Next.sPath.size() > Target.sDirectory.size() + 1
			         && Next.sPath.starts_with(Target.sDirectory)
			         && Next.sPath[Target.sDirectory.size()] == kDirSep)
			{
				// an entry of the directory
				KString sName = Next.sPath.substr(Target.sDirectory.size() + 1);

				auto  Now = PathState::Of(Next.sPath);
				auto  it  = Target.Entries.find(sName);
				Event What { Event::Modified };

				if (PathState::Compare(it == Target.Entries.end() ? PathState{} : it->second, Now, What))
				{
					if (it != Target.Entries.end())
					{
						Target.Entries.erase(it);
					}

					if (Now.bExists)
					{
						Target.Entries.insert({ std::move(sName), Now });
					}

					Events.emplace_back(What, Next.sPath);
				}
			}

			for (const auto& Happened : Events)
			{
				Target.Tell(Happened.first, Happened.second);
			}

			break;
		}
	}

} // Deliver

//-----------------------------------------------------------------------------
std::shared_ptr<KFileWatch::Watch> KFileWatch::Acquire(Handle iWatch)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_Mutex);

	auto it = m_Watches.find(iWatch);

	if (it == m_Watches.end())
	{
		return {};
	}

	// Remove() waits for the watch that runs. The copy keeps the watch alive when its
	// callback removes it.
	m_iRunning = iWatch;

	return it->second;

} // Acquire

//-----------------------------------------------------------------------------
void KFileWatch::Release()
//-----------------------------------------------------------------------------
{
	{
		std::lock_guard<std::mutex> Lock(m_Mutex);
		m_iRunning = 0;
	}

	m_CallbackDone.notify_all();

} // Release

//-----------------------------------------------------------------------------
void KFileWatch::Dispatch()
//-----------------------------------------------------------------------------
{
	// a report for a watch with a settle time, which waits for its path to get quiet
	struct Settling
	{
		Handle                                iWatch;
		Report                                What;
		std::chrono::steady_clock::time_point Due;
	};

	// only this thread uses them
	std::vector<Settling> Waiting;

	// where a report comes from
	enum class Source : uint8_t
	{
		System,  ///< the system part saw a change
		Poll,    ///< the poll interval has passed, a change is only possible
		Settled  ///< a report that waited for its path to get quiet
	};

	// tells a watch about a report, now or when its path has settled
	auto Serve = [this, &Waiting](Handle iWatch, Report& What, Source From)
	{
		auto Target = Acquire(iWatch);

		if (!Target)
		{
			// removed meanwhile
			return;
		}

		if (From != Source::Settled && Target->SettleTime > KDuration())
		{
			auto Due = std::chrono::steady_clock::now() + Target->SettleTime.duration();
			auto it  = std::find_if(Waiting.begin(), Waiting.end(), [&](const Settling& Other)
			{
				return Other.iWatch == iWatch && Other.What.sPath == What.sPath;
			});

			if (it == Waiting.end())
			{
				Waiting.push_back({ iWatch, std::move(What), Due });
			}
			else
			{
				if (From == Source::System)
				{
					// the path is not quiet yet: wait again
					it->Due = Due;
				}

				// keep a request to compare all
				if (What.What == Event::Rescan)
				{
					it->What.What = Event::Rescan;
				}
			}
		}
		else
		{
			// an exception from a callback must not end this thread
			DEKAF2_TRY
			{
				Deliver(*Target, What);
			}
			DEKAF2_CATCH (const std::exception& ex)
			{
				kException(ex);
			}
			DEKAF2_CATCH (...)
			{
				kUnknownException();
			}
		}

		// what the callback captured may end here, not under the mutex
		Target.reset();

		Release();
	};

	constexpr auto Never = std::chrono::steady_clock::time_point::max();

	// when the polled watches are compared the next time
	auto NextPoll = Never;

	for (;;)
	{
		Report              Next;
		std::vector<Handle> Fed;
		std::vector<Handle> Polled;

		{
			std::unique_lock<std::mutex> Lock(m_Mutex);

			auto HaveWork = [this]()
			{
				return m_bStop || m_bPollChanged || !m_Reports.empty();
			};

			if (m_Polled.empty())
			{
				NextPoll = Never;
			}
			else if (NextPoll == Never || m_bPollChanged)
			{
				NextPoll = std::chrono::steady_clock::now() + m_PollInterval.duration();
			}

			m_bPollChanged = false;

			auto Deadline = NextPoll;

			for (const auto& Settled : Waiting)
			{
				Deadline = std::min(Deadline, Settled.Due);
			}

			if (Deadline == Never)
			{
				m_Wakeup.wait(Lock, HaveWork);
			}
			else
			{
				m_Wakeup.wait_until(Lock, Deadline, HaveWork);
			}

			if (m_bStop)
			{
				return;
			}

			if (NextPoll != Never && std::chrono::steady_clock::now() >= NextPoll)
			{
				Polled   = m_Polled;
				NextPoll = std::chrono::steady_clock::now() + m_PollInterval.duration();
			}

			if (!m_Reports.empty())
			{
				Next = std::move(m_Reports.front());
				m_Reports.pop_front();

				auto it = m_Feeds.find(Next.iFeed);

				if (it != m_Feeds.end())
				{
					Fed = it->second;
				}

				// else the watch was removed while the report waited
			}
		}

		for (auto iWatch : Fed)
		{
			// each watch gets its own copy, one of them may keep it while its path settles
			auto What = Next;
			Serve(iWatch, What, Source::System);
		}

		for (auto iWatch : Polled)
		{
			// the request to compare, as after lost reports
			Report Compare { 0, Event::Rescan, KString{} };
			Serve(iWatch, Compare, Source::Poll);
		}

		// the reports whose paths are quiet now
		auto Now = std::chrono::steady_clock::now();

		for (std::size_t iPos = 0; iPos < Waiting.size();)
		{
			if (Waiting[iPos].Due <= Now)
			{
				auto Settled = std::move(Waiting[iPos]);
				Waiting.erase(Waiting.begin() + static_cast<std::ptrdiff_t>(iPos));
				Serve(Settled.iWatch, Settled.What, Source::Settled);
			}
			else
			{
				++iPos;
			}
		}
	}

} // Dispatch

DEKAF2_NAMESPACE_END
