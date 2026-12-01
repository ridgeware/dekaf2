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

#include <dekaf2/system/filesystem/bits/kfilewatchsystem.h>

#if DEKAF2_IS_LINUX

// The Linux side, with inotify. It watches single directories, so for a recursive watch
// every directory of the tree gets a watch of its own, also the ones that appear later.
// Each watch of KFileWatch has its own inotify instance: ending it is closing the
// instance, and watches that overlap do not share watch descriptors.
// A single file gets two watches: one on its directory for the changes of names only,
// and one on the file itself for its content.

#include <dekaf2/core/format/kformat.h>
#include <dekaf2/core/logging/klog.h>
#include <dekaf2/net/util/kpoll.h>
#include <dekaf2/system/filesystem/kfilesystem.h>
#include <dekaf2/threading/execution/kthreads.h>
#include <sys/inotify.h>
#include <unistd.h>
#include <array>
#include <atomic>
#include <cerrno>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

DEKAF2_NAMESPACE_BEGIN

namespace detail {

namespace {

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
class KFileWatchINotify : public KFileWatchSystem
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{

//----------
public:
//----------

	KFileWatchINotify (Reporter Report);
	~KFileWatchINotify () override;

	bool Add     (KFileWatch::Handle iWatch, KStringViewZ sPath, bool bRecursive, KStringRef& sError) override;
	bool AddFile (KFileWatch::Handle iWatch, KStringViewZ sPath, KStringRef& sError) override;
	void Remove  (KFileWatch::Handle iWatch) override;

//----------
private:
//----------

	/// one watched tree with its inotify instance
	struct Tree
	{
		~Tree ()
		{
			if (fd >= 0)
			{
				::close(fd);
			}
		}

		KFileWatch::Handle          iWatch     { 0 };
		bool                        bRecursive { true }; // if false, only sPath has a watch
		KString                     sPath;             // as given to Add(), without a slash at the end
		int                         fd         { -1 };
		int                         iRootWatch { -1 }; // the watch descriptor of sPath, for a file of its directory
		KString                     sFileName;         // a single file: its name in the directory, else empty
		int                         iFileWatch { -1 }; // a single file: the watch descriptor of the file, -1 if it does not exist
		KUnorderedMap<int, KString> Directories;       // watch descriptor -> directory
		KMap<KString, int>          Watches;           // directory -> watch descriptor
	};

	/// what WatchDirectory() found
	enum class Scan : uint8_t
	{
		Failed,     ///< a limit of the system is reached, sError is set
		Empty,      ///< the directory has no entries, or cannot be watched
		HasEntries  ///< the directory has entries
	};

	/// what is watched in the directory of a single file: the names
	static constexpr uint32_t s_iNameEvents = IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO
	                                        | IN_DELETE_SELF | IN_MOVE_SELF;

	/// what is watched on a single file: its content, and whether it keeps its name
	static constexpr uint32_t s_iFileEvents = IN_MODIFY | IN_ATTRIB | IN_DELETE_SELF | IN_MOVE_SELF;

	/// what is watched in every directory
	static constexpr uint32_t s_iEvents = IN_CREATE | IN_DELETE | IN_MODIFY | IN_ATTRIB
	                                    | IN_MOVED_FROM | IN_MOVED_TO
	                                    | IN_DELETE_SELF | IN_MOVE_SELF;

	/// set a watch on a directory and, for a recursive tree, on all directories below it
	Scan WatchDirectory  (Tree& Tree, const KString& sDirectory, KStringRef& sError);
	/// remove the watches of a directory and of all directories below it
	void ForgetDirectory (Tree& Tree, const KString& sDirectory);
	/// read and handle all events that are pending for a tree
	void Read            (Tree& Tree);
	/// watch the file that the name of a single file stands for now, if any
	void WatchFile       (Tree& Tree);
	/// handle one event of a single file
	void OnFileEvent     (Tree& Tree, const inotify_event& Event, KStringView sName);
	/// handle one event
	void OnEvent         (Tree& Tree, const inotify_event& Event, KStringView sName);
	/// the thread that reads the events
	void Run             ();

	Reporter          m_Report;
	std::mutex        m_Mutex;   // held by Run() while it handles events and reports
	KUnorderedMap<KFileWatch::Handle, std::unique_ptr<Tree>> m_Trees;
	KPollInterruptor  m_Wakeup;
	std::atomic<bool> m_bStop { false };
	std::thread       m_Thread;

}; // KFileWatchINotify

//-----------------------------------------------------------------------------
KFileWatchINotify::KFileWatchINotify(Reporter Report)
//-----------------------------------------------------------------------------
: m_Report(std::move(Report))
{
	m_Thread = kMakeThread(KThreadName("inotify"), &KFileWatchINotify::Run, this);

} // ctor

//-----------------------------------------------------------------------------
KFileWatchINotify::~KFileWatchINotify()
//-----------------------------------------------------------------------------
{
	m_bStop = true;
	m_Wakeup.Wake();

	if (m_Thread.joinable())
	{
		m_Thread.join();
	}

} // dtor

//-----------------------------------------------------------------------------
bool KFileWatchINotify::Add(KFileWatch::Handle iWatch, KStringViewZ sPath, bool bRecursive, KStringRef& sError)
//-----------------------------------------------------------------------------
{
	if (!kDirExists(sPath))
	{
		sError = kFormat("cannot watch {}: not a directory", sPath);
		return false;
	}

	auto NewTree = std::make_unique<Tree>();

	NewTree->iWatch     = iWatch;
	NewTree->bRecursive = bRecursive;
	NewTree->sPath      = sPath;

	while (NewTree->sPath.size() > 1 && NewTree->sPath.back() == '/')
	{
		NewTree->sPath.remove_suffix(1);
	}

	NewTree->fd = ::inotify_init1(IN_NONBLOCK | IN_CLOEXEC);

	if (NewTree->fd < 0)
	{
		if (errno == EMFILE)
		{
			sError = kFormat("cannot watch {}: the limit of inotify instances per user is reached (fs.inotify.max_user_instances)", sPath);
		}
		else
		{
			sError = kFormat("cannot watch {}: {}", sPath, std::strerror(errno));
		}

		return false;
	}

	// the tree is not yet known to Run(): its events wait in the system until it is
	if (WatchDirectory(*NewTree, NewTree->sPath, sError) == Scan::Failed)
	{
		return false;
	}

	auto it = NewTree->Watches.find(NewTree->sPath);

	if (it == NewTree->Watches.end())
	{
		sError = kFormat("cannot watch {}", sPath);
		return false;
	}

	NewTree->iRootWatch = it->second;

	kDebug(2, "watch {}: {} directories below {}", iWatch, NewTree->Watches.size(), sPath);

	{
		std::lock_guard<std::mutex> Lock(m_Mutex);
		m_Trees.insert({ iWatch, std::move(NewTree) });
	}

	m_Wakeup.Wake();

	return true;

} // Add

//-----------------------------------------------------------------------------
bool KFileWatchINotify::AddFile(KFileWatch::Handle iWatch, KStringViewZ sPath, KStringRef& sError)
//-----------------------------------------------------------------------------
{
	auto NewTree = std::make_unique<Tree>();

	NewTree->iWatch     = iWatch;
	NewTree->bRecursive = false;
	NewTree->sPath      = sPath;
	NewTree->sFileName  = kBasename(sPath);

	KString sDirectory  = kDirname(sPath);

	NewTree->fd = ::inotify_init1(IN_NONBLOCK | IN_CLOEXEC);

	if (NewTree->fd < 0)
	{
		if (errno == EMFILE)
		{
			sError = kFormat("cannot watch {}: the limit of inotify instances per user is reached (fs.inotify.max_user_instances)", sPath);
		}
		else
		{
			sError = kFormat("cannot watch {}: {}", sPath, std::strerror(errno));
		}

		return false;
	}

	// the directory first: a file that appears while the file itself is looked at is reported
	NewTree->iRootWatch = ::inotify_add_watch(NewTree->fd, sDirectory.c_str(), s_iNameEvents | IN_ONLYDIR);

	if (NewTree->iRootWatch < 0)
	{
		if (errno == ENOSPC)
		{
			sError = kFormat("cannot watch {}: the limit of inotify watches per user is reached (fs.inotify.max_user_watches)", sPath);
		}
		else
		{
			sError = kFormat("cannot watch {}: cannot watch its directory: {}", sPath, std::strerror(errno));
		}

		return false;
	}

	WatchFile(*NewTree);

	{
		std::lock_guard<std::mutex> Lock(m_Mutex);
		m_Trees.insert({ iWatch, std::move(NewTree) });
	}

	m_Wakeup.Wake();

	return true;

} // AddFile

//-----------------------------------------------------------------------------
void KFileWatchINotify::WatchFile(Tree& Tree)
//-----------------------------------------------------------------------------
{
	if (Tree.iFileWatch >= 0)
	{
		// the watch follows the file, also when it has another name now, or none
		::inotify_rm_watch(Tree.fd, Tree.iFileWatch);
	}

	// fails if there is no file with that name right now
	Tree.iFileWatch = ::inotify_add_watch(Tree.fd, Tree.sPath.c_str(), s_iFileEvents);

} // WatchFile

//-----------------------------------------------------------------------------
void KFileWatchINotify::OnFileEvent(Tree& Tree, const inotify_event& Event, KStringView sName)
//-----------------------------------------------------------------------------
{
	if (Event.mask & IN_Q_OVERFLOW)
	{
		// events were lost: the name may stand for another file now
		WatchFile(Tree);
	}
	else if (Event.wd == Tree.iFileWatch)
	{
		if (Event.mask & (IN_DELETE_SELF | IN_MOVE_SELF | IN_IGNORED))
		{
			// The file lost this name, or is gone. If the system removed the watch,
			// the descriptor is no longer valid.
			if (Event.mask & IN_IGNORED)
			{
				Tree.iFileWatch = -1;
			}

			// another file may have the name now, also behind a symbolic link
			WatchFile(Tree);
		}
	}
	else if (Event.wd == Tree.iRootWatch)
	{
		if (Event.mask & IN_IGNORED)
		{
			// the directory is gone, which was reported before
			return;
		}

		if (!(Event.mask & (IN_DELETE_SELF | IN_MOVE_SELF)))
		{
			if (sName != Tree.sFileName)
			{
				// another entry of the directory
				return;
			}

			// the name stands for another file now, or for none
			WatchFile(Tree);
		}
	}
	else
	{
		// an event of a watch on a file that was replaced meanwhile
		return;
	}

	m_Report(Tree.iWatch, KFileWatch::Event::Changed, Tree.sPath);

} // OnFileEvent

//-----------------------------------------------------------------------------
void KFileWatchINotify::Remove(KFileWatch::Handle iWatch)
//-----------------------------------------------------------------------------
{
	{
		// Run() reports under this mutex: no report for the tree is on its way afterwards
		std::lock_guard<std::mutex> Lock(m_Mutex);

		auto it = m_Trees.find(iWatch);

		if (it != m_Trees.end())
		{
			// closes the inotify instance, and with it all watches of the tree
			m_Trees.erase(it);
		}
	}

	m_Wakeup.Wake();

} // Remove

//-----------------------------------------------------------------------------
KFileWatchINotify::Scan KFileWatchINotify::WatchDirectory(Tree& Tree, const KString& sDirectory, KStringRef& sError)
//-----------------------------------------------------------------------------
{
	// The watch first, then the content: what appears once the watch is set is reported
	// by the system, what was there before is found below.
	auto iDescriptor = ::inotify_add_watch(Tree.fd, sDirectory.c_str(), s_iEvents | IN_ONLYDIR | IN_DONT_FOLLOW);

	if (iDescriptor < 0)
	{
		switch (errno)
		{
			case ENOSPC:
				sError = kFormat("cannot watch {}: the limit of inotify watches per user is reached (fs.inotify.max_user_watches)", sDirectory);
				return Scan::Failed;

			case ENOMEM:
				sError = kFormat("cannot watch {}: {}", sDirectory, std::strerror(errno));
				return Scan::Failed;

			default:
				// gone again, a symbolic link, or not readable
				kDebug(2, "not watching {}: {}", sDirectory, std::strerror(errno));
				return Scan::Empty;
		}
	}

	auto it = Tree.Directories.find(iDescriptor);

	if (it != Tree.Directories.end() && it->second != sDirectory)
	{
		// the system knows the directory already, under a name that it had before
		Tree.Watches.erase(it->second);
		Tree.Directories.erase(it);
	}

	Tree.Directories.insert({ iDescriptor, sDirectory });
	Tree.Watches.insert({ sDirectory, iDescriptor });

	if (!Tree.bRecursive)
	{
		// the entries are reported through this one watch
		return Scan::Empty;
	}

	KDirectory Entries(sDirectory);

	auto Result = Entries.empty() ? Scan::Empty : Scan::HasEntries;

	for (const auto& Entry : Entries)
	{
		if (Entry.Type() == KFileType::DIRECTORY)
		{
			if (WatchDirectory(Tree, kFormat("{}/{}", sDirectory, Entry.Filename()), sError) == Scan::Failed)
			{
				return Scan::Failed;
			}
		}
	}

	return Result;

} // WatchDirectory

//-----------------------------------------------------------------------------
void KFileWatchINotify::ForgetDirectory(Tree& Tree, const KString& sDirectory)
//-----------------------------------------------------------------------------
{
	auto Forget = [&Tree](int iDescriptor)
	{
		::inotify_rm_watch(Tree.fd, iDescriptor);
		Tree.Directories.erase(iDescriptor);
	};

	auto it = Tree.Watches.find(sDirectory);

	if (it != Tree.Watches.end())
	{
		Forget(it->second);
		Tree.Watches.erase(it);
	}

	// all directories below it start with its name and a slash, and sort in one row
	auto sBelow = kFormat("{}/", sDirectory);

	for (it = Tree.Watches.lower_bound(sBelow); it != Tree.Watches.end() && it->first.starts_with(sBelow);)
	{
		Forget(it->second);
		it = Tree.Watches.erase(it);
	}

} // ForgetDirectory

//-----------------------------------------------------------------------------
void KFileWatchINotify::OnEvent(Tree& Tree, const inotify_event& Event, KStringView sName)
//-----------------------------------------------------------------------------
{
	if (!Tree.sFileName.empty())
	{
		OnFileEvent(Tree, Event, sName);
		return;
	}

	if (Event.mask & IN_Q_OVERFLOW)
	{
		// Events were lost, and new directories may be among them: look for those, then
		// have the receiver compare the tree.
		kDebug(1, "watch {}: the system dropped events for {}", Tree.iWatch, Tree.sPath);

		KString sError;

		if (WatchDirectory(Tree, Tree.sPath, sError) == Scan::Failed)
		{
			kDebug(1, sError);
		}

		m_Report(Tree.iWatch, KFileWatch::Event::Rescan, Tree.sPath);
		return;
	}

	auto it = Tree.Directories.find(Event.wd);

	if (it == Tree.Directories.end())
	{
		// an event that was pending when its watch was removed
		return;
	}

	if (Event.mask & IN_IGNORED)
	{
		// the system removed the watch, the directory is gone
		Tree.Watches.erase(it->second);
		Tree.Directories.erase(it);
		return;
	}

	if (Event.mask & (IN_DELETE_SELF | IN_MOVE_SELF))
	{
		if (Event.wd == Tree.iRootWatch)
		{
			// the watched directory itself was removed or moved
			m_Report(Tree.iWatch, KFileWatch::Event::Rescan, Tree.sPath);
		}

		// for all other directories the one above reports it
		return;
	}

	KString sPath = it->second;

	if (!sName.empty())
	{
		sPath += '/';
		sPath += sName;
	}

	if (Tree.bRecursive && (Event.mask & IN_ISDIR))
	{
		if (Event.mask & (IN_CREATE | IN_MOVED_TO))
		{
			// the watches first: once the receiver knows the directory, what happens in
			// it is reported
			KString sError;

			auto Found = WatchDirectory(Tree, sPath, sError);

			m_Report(Tree.iWatch, KFileWatch::Event::Changed, sPath);

			switch (Found)
			{
				case Scan::Empty:
					break;

				case Scan::HasEntries:
					// what was in it before the watches were set made no events
					m_Report(Tree.iWatch, KFileWatch::Event::Rescan, std::move(sPath));
					break;

				case Scan::Failed:
					// from here on this part of the tree is not watched
					kDebug(1, sError);
					m_Report(Tree.iWatch, KFileWatch::Event::Rescan, std::move(sPath));
					break;
			}

			return;
		}

		if (Event.mask & IN_MOVED_FROM)
		{
			// The directory lives on at another place and keeps its watches. If that place
			// is in this tree, it is reported there and gets new ones.
			ForgetDirectory(Tree, sPath);
		}
	}

	m_Report(Tree.iWatch, KFileWatch::Event::Changed, std::move(sPath));

} // OnEvent

//-----------------------------------------------------------------------------
void KFileWatchINotify::Read(Tree& Tree)
//-----------------------------------------------------------------------------
{
	alignas(inotify_event) std::array<char, 16 * 1024> Buffer;

	for (;;)
	{
		auto iRead = ::read(Tree.fd, Buffer.data(), Buffer.size());

		if (iRead <= 0)
		{
			// nothing more is pending
			break;
		}

		auto iSize = static_cast<std::size_t>(iRead);

		for (std::size_t iPos = 0; iPos + sizeof(inotify_event) <= iSize;)
		{
			inotify_event Event;
			std::memcpy(&Event, &Buffer[iPos], sizeof(inotify_event));

			KStringView sName;

			if (Event.len)
			{
				// the name follows the event, with zeroes up to len
				sName = KStringView(&Buffer[iPos + sizeof(inotify_event)]);
			}

			iPos += sizeof(inotify_event) + Event.len;

			OnEvent(Tree, Event, sName);
		}
	}

} // Read

//-----------------------------------------------------------------------------
void KFileWatchINotify::Run()
//-----------------------------------------------------------------------------
{
	std::vector<pollfd> Fds;

	while (!m_bStop)
	{
		Fds.clear();

		{
			pollfd Wakeup {};
			Wakeup.fd     = m_Wakeup.GetFD();
			Wakeup.events = POLLIN;
			Fds.push_back(Wakeup);
		}

		{
			std::lock_guard<std::mutex> Lock(m_Mutex);

			for (const auto& Entry : m_Trees)
			{
				pollfd Instance {};
				Instance.fd     = Entry.second->fd;
				Instance.events = POLLIN;
				Fds.push_back(Instance);
			}
		}

		// a change of the trees and the end of this object wake the poll
		auto iEvents = kPoll(Fds, chrono::hours(1));

		if (iEvents <= 0)
		{
			if (iEvents < 0 && iEvents != -EINTR)
			{
				kDebug(1, "poll failed: {}", std::strerror(-iEvents));
				kSleep(chrono::milliseconds(100));
			}

			continue;
		}

		if (Fds.front().revents)
		{
			m_Wakeup.Clear();
		}

		std::lock_guard<std::mutex> Lock(m_Mutex);

		for (const auto& Entry : m_Trees)
		{
			for (const auto& Fd : Fds)
			{
				// a descriptor that was closed and given out again since the poll does
				// no harm: the read does not block
				if (Fd.revents && Fd.fd == Entry.second->fd)
				{
					Read(*Entry.second);
					break;
				}
			}
		}
	}

} // Run

} // end of anonymous namespace

//-----------------------------------------------------------------------------
std::unique_ptr<KFileWatchSystem> KFileWatchSystem::Create(Reporter Report)
//-----------------------------------------------------------------------------
{
	return std::make_unique<KFileWatchINotify>(std::move(Report));

} // Create

} // end of namespace detail

DEKAF2_NAMESPACE_END

#endif // DEKAF2_IS_LINUX
