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

// The Linux side, with inotify. It watches single files and single directories.
//
// All watches of files and of the entries of one directory share one inotify instance.
// The instances are scarce, a system may allow as few as 128 per user. In one instance
// the system has one watch descriptor per file or directory, however often it is
// watched, so each descriptor has a list of the watches that want to hear from it.
//
// A tree needs a watch for every directory in it, also for the ones that appear later.
// Each tree has an instance of its own: ending the tree is closing the instance.

#include <dekaf2/core/format/kformat.h>
#include <dekaf2/core/logging/klog.h>
#include <dekaf2/net/util/kpoll.h>
#include <dekaf2/system/filesystem/kfilesystem.h>
#include <dekaf2/threading/execution/kthreads.h>
#include <sys/inotify.h>
#include <unistd.h>
#include <algorithm>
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
		KString                     sPath;             // as given to Add(), without a slash at the end
		int                         fd         { -1 };
		int                         iRootWatch { -1 }; // the watch descriptor of sPath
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

	/// a file, or the entries of one directory, watched in the shared instance
	struct Single
	{
		KString sPath;               // the file or the directory, as given
		KString sFileName;           // a file: its name in its directory, else empty
		int     iDirectory { -1 };   // the watch descriptor of the directory
		int     iFile      { -1 };   // a file: its watch descriptor, -1 while there is no file with that name
	};

	/// what a watch wants to hear from a watch descriptor of the shared instance
	enum class Role : uint8_t
	{
		Entries, ///< the watch of a directory: all that happens to its entries
		Names,   ///< the watch of a file: the names that come and go in its directory
		Content  ///< the watch of a file: the file itself
	};

	/// one of the watches that share a watch descriptor
	struct Subscriber
	{
		KFileWatch::Handle iWatch;
		Role               What;
	};

	/// what is watched in a directory for a file in it: the names
	static constexpr uint32_t s_iNameEvents = IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO
	                                        | IN_DELETE_SELF | IN_MOVE_SELF;

	/// what is watched on a file: its content, and whether it keeps its name
	static constexpr uint32_t s_iFileEvents = IN_MODIFY | IN_ATTRIB | IN_DELETE_SELF | IN_MOVE_SELF;

	/// what is watched in a directory for its entries, and in every directory of a tree
	static constexpr uint32_t s_iEvents = IN_CREATE | IN_DELETE | IN_MODIFY | IN_ATTRIB
	                                    | IN_MOVED_FROM | IN_MOVED_TO
	                                    | IN_DELETE_SELF | IN_MOVE_SELF;

	/// why the system does not give a watch or an instance
	static KString Refusal (KStringView sPath, int iError);

	/// set a watch on a directory of a tree and on all directories below it
	Scan WatchDirectory  (Tree& Tree, const KString& sDirectory, KStringRef& sError);
	/// remove the watches of a directory of a tree and of all directories below it
	void ForgetDirectory (Tree& Tree, const KString& sDirectory);
	/// handle one event of a tree
	void OnTreeEvent     (Tree& Tree, const inotify_event& Event, KStringView sName);

	/// open the shared instance, if it is not open yet
	bool OpenShared      (KStringView sPath, KStringRef& sError);
	/// have a watch hear from a file or directory in the shared instance
	/// @return the watch descriptor, or -1 with errno
	int  Subscribe       (KFileWatch::Handle iWatch, Role What, const KString& sPath, uint32_t iEvents);
	/// a watch no longer hears from a watch descriptor, which ends with its last watch
	void Unsubscribe     (KFileWatch::Handle iWatch, int iDescriptor);
	/// watch the file that the name of a file watch stands for now, if any
	void WatchFile       (KFileWatch::Handle iWatch, Single& File);
	/// handle one event of the shared instance
	void OnSharedEvent   (const inotify_event& Event, KStringView sName);

	/// read all events that are pending in an instance, and hand them to a handler
	template<typename Handler>
	void Read            (int fd, Handler OnEvent);
	/// the thread that reads the events
	void Run             ();

	Reporter          m_Report;
	std::mutex        m_Mutex;   // all below - held by Run() while it handles events and reports
	KUnorderedMap<KFileWatch::Handle, std::unique_ptr<Tree>> m_Trees;
	KUnorderedMap<KFileWatch::Handle, Single>                m_Singles;
	KUnorderedMap<int, std::vector<Subscriber>>              m_Descriptors; // the watch descriptors of the shared instance
	int               m_iShared { -1 };                                     // the shared instance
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

	if (m_iShared >= 0)
	{
		::close(m_iShared);
	}

} // dtor

//-----------------------------------------------------------------------------
KString KFileWatchINotify::Refusal(KStringView sPath, int iError)
//-----------------------------------------------------------------------------
{
	switch (iError)
	{
		case EMFILE:
			return kFormat("cannot watch {}: the limit of inotify instances per user is reached (fs.inotify.max_user_instances)", sPath);

		case ENOSPC:
			return kFormat("cannot watch {}: the limit of inotify watches per user is reached (fs.inotify.max_user_watches)", sPath);

		default:
			return kFormat("cannot watch {}: {}", sPath, std::strerror(iError));
	}

} // Refusal

//-----------------------------------------------------------------------------
bool KFileWatchINotify::Add(KFileWatch::Handle iWatch, KStringViewZ sPath, bool bRecursive, KStringRef& sError)
//-----------------------------------------------------------------------------
{
	KString sDirectory = sPath;

	while (sDirectory.size() > 1 && sDirectory.back() == '/')
	{
		sDirectory.remove_suffix(1);
	}

	if (!bRecursive)
	{
		// the entries of one directory, in the shared instance
		std::lock_guard<std::mutex> Lock(m_Mutex);

		if (!OpenShared(sPath, sError))
		{
			return false;
		}

		Single Entries;

		Entries.sPath      = sDirectory;
		Entries.iDirectory = Subscribe(iWatch, Role::Entries, sDirectory, s_iEvents | IN_ONLYDIR);

		if (Entries.iDirectory < 0)
		{
			sError = Refusal(sPath, errno);
			return false;
		}

		m_Singles.insert({ iWatch, std::move(Entries) });

		return true;
	}

	if (!kDirExists(sPath))
	{
		sError = kFormat("cannot watch {}: not a directory", sPath);
		return false;
	}

	auto NewTree = std::make_unique<Tree>();

	NewTree->iWatch = iWatch;
	NewTree->sPath  = sDirectory;
	NewTree->fd     = ::inotify_init1(IN_NONBLOCK | IN_CLOEXEC);

	if (NewTree->fd < 0)
	{
		sError = Refusal(sPath, errno);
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
	std::lock_guard<std::mutex> Lock(m_Mutex);

	if (!OpenShared(sPath, sError))
	{
		return false;
	}

	Single File;

	File.sPath     = sPath;
	File.sFileName = kBasename(sPath);

	KString sDirectory = kDirname(sPath);

	// the directory first: a file that appears while the file itself is looked at is reported
	File.iDirectory = Subscribe(iWatch, Role::Names, sDirectory, s_iNameEvents | IN_ONLYDIR);

	if (File.iDirectory < 0)
	{
		sError = Refusal(sPath, errno);
		return false;
	}

	WatchFile(iWatch, File);

	m_Singles.insert({ iWatch, std::move(File) });

	return true;

} // AddFile

//-----------------------------------------------------------------------------
void KFileWatchINotify::Remove(KFileWatch::Handle iWatch)
//-----------------------------------------------------------------------------
{
	{
		// Run() reports under this mutex: no report for the watch is on its way afterwards
		std::lock_guard<std::mutex> Lock(m_Mutex);

		auto it = m_Trees.find(iWatch);

		if (it != m_Trees.end())
		{
			// closes the inotify instance, and with it all watches of the tree
			m_Trees.erase(it);
		}
		else
		{
			auto itSingle = m_Singles.find(iWatch);

			if (itSingle != m_Singles.end())
			{
				auto Ended = std::move(itSingle->second);
				m_Singles.erase(itSingle);

				Unsubscribe(iWatch, Ended.iDirectory);
				Unsubscribe(iWatch, Ended.iFile);
			}
		}
	}

	m_Wakeup.Wake();

} // Remove

//-----------------------------------------------------------------------------
bool KFileWatchINotify::OpenShared(KStringView sPath, KStringRef& sError)
//-----------------------------------------------------------------------------
{
	if (m_iShared < 0)
	{
		m_iShared = ::inotify_init1(IN_NONBLOCK | IN_CLOEXEC);

		if (m_iShared < 0)
		{
			sError = Refusal(sPath, errno);
			return false;
		}

		// Run() has to poll it from now on
		m_Wakeup.Wake();
	}

	return true;

} // OpenShared

//-----------------------------------------------------------------------------
int KFileWatchINotify::Subscribe(KFileWatch::Handle iWatch, Role What, const KString& sPath, uint32_t iEvents)
//-----------------------------------------------------------------------------
{
	// If the file or directory is watched already, this returns its descriptor, and
	// adds the events to the ones that it is watched for.
	auto iDescriptor = ::inotify_add_watch(m_iShared, sPath.c_str(), iEvents | IN_MASK_ADD);

	if (iDescriptor < 0)
	{
		return -1;
	}

	auto it = m_Descriptors.find(iDescriptor);

	if (it == m_Descriptors.end())
	{
		m_Descriptors.insert({ iDescriptor, std::vector<Subscriber>{ Subscriber { iWatch, What } } });
	}
	else
	{
		it->second.push_back(Subscriber { iWatch, What });
	}

	return iDescriptor;

} // Subscribe

//-----------------------------------------------------------------------------
void KFileWatchINotify::Unsubscribe(KFileWatch::Handle iWatch, int iDescriptor)
//-----------------------------------------------------------------------------
{
	auto it = m_Descriptors.find(iDescriptor);

	if (it == m_Descriptors.end())
	{
		// none, or the system has removed it already
		return;
	}

	auto& Subscribers = it->second;

	Subscribers.erase(std::remove_if(Subscribers.begin(), Subscribers.end(), [iWatch](const Subscriber& Other)
	{
		return Other.iWatch == iWatch;
	}),
	Subscribers.end());

	if (Subscribers.empty())
	{
		// The events that are pending for it find no descriptor any more. With other
		// watches left the descriptor keeps all its events, they filter by their role.
		::inotify_rm_watch(m_iShared, iDescriptor);
		m_Descriptors.erase(it);
	}

} // Unsubscribe

//-----------------------------------------------------------------------------
void KFileWatchINotify::WatchFile(KFileWatch::Handle iWatch, Single& File)
//-----------------------------------------------------------------------------
{
	// a watch follows its file, also when that has another name now, or none
	Unsubscribe(iWatch, File.iFile);

	// fails if there is no file with that name right now
	File.iFile = Subscribe(iWatch, Role::Content, File.sPath, s_iFileEvents);

} // WatchFile

//-----------------------------------------------------------------------------
void KFileWatchINotify::OnSharedEvent(const inotify_event& Event, KStringView sName)
//-----------------------------------------------------------------------------
{
	if (Event.mask & IN_Q_OVERFLOW)
	{
		// events were lost, for any of the watches
		kDebug(1, "the system dropped events");

		for (auto& Entry : m_Singles)
		{
			if (Entry.second.sFileName.empty())
			{
				m_Report(Entry.first, KFileWatch::Event::Rescan, Entry.second.sPath);
			}
			else
			{
				// the name may stand for another file now
				WatchFile(Entry.first, Entry.second);
				m_Report(Entry.first, KFileWatch::Event::Changed, Entry.second.sPath);
			}
		}

		return;
	}

	auto it = m_Descriptors.find(Event.wd);

	if (it == m_Descriptors.end())
	{
		// an event that was pending when its descriptor was removed
		return;
	}

	// a copy: the watches below may subscribe and unsubscribe
	auto Subscribers = it->second;

	auto bGone = (Event.mask & IN_IGNORED) != 0;

	if (bGone)
	{
		// the system removed the descriptor, its file or directory is gone
		m_Descriptors.erase(it);
	}

	for (const auto& Subscriber : Subscribers)
	{
		auto itSingle = m_Singles.find(Subscriber.iWatch);

		if (itSingle == m_Singles.end())
		{
			continue;
		}

		auto  iWatch = Subscriber.iWatch;
		auto& Single = itSingle->second;

		switch (Subscriber.What)
		{
			case Role::Entries:
				if (bGone)
				{
					// reported before, when the directory was removed
					Single.iDirectory = -1;
				}
				else if (Event.mask & (IN_DELETE_SELF | IN_MOVE_SELF))
				{
					// the directory itself was removed or moved
					m_Report(iWatch, KFileWatch::Event::Rescan, Single.sPath);
				}
				else if (!sName.empty())
				{
					m_Report(iWatch, KFileWatch::Event::Changed, kFormat("{}/{}", Single.sPath, sName));
				}
				break;

			case Role::Names:
				if (bGone)
				{
					// reported before, when the directory was removed
					Single.iDirectory = -1;
					break;
				}

				if (!(Event.mask & (IN_DELETE_SELF | IN_MOVE_SELF)))
				{
					if (sName != Single.sFileName)
					{
						// another entry of the directory
						break;
					}

					if (Event.mask & (IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO))
					{
						// the name stands for another file now, or for none
						WatchFile(iWatch, Single);
					}

					// else a watch of the entries shares the descriptor, and this is a change
					// of the content - the descriptor of the file reports the same
				}

				m_Report(iWatch, KFileWatch::Event::Changed, Single.sPath);
				break;

			case Role::Content:
				if (bGone)
				{
					if (Single.iFile == Event.wd)
					{
						Single.iFile = -1;
					}
				}

				if (bGone || (Event.mask & (IN_DELETE_SELF | IN_MOVE_SELF)))
				{
					// The file lost this name, or is gone. Another file may have the name
					// now, also behind a symbolic link.
					WatchFile(iWatch, Single);
				}

				m_Report(iWatch, KFileWatch::Event::Changed, Single.sPath);
				break;
		}
	}

} // OnSharedEvent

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
			case ENOMEM:
				sError = Refusal(sDirectory, errno);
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
void KFileWatchINotify::OnTreeEvent(Tree& Tree, const inotify_event& Event, KStringView sName)
//-----------------------------------------------------------------------------
{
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

	if (Event.mask & IN_ISDIR)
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

} // OnTreeEvent

//-----------------------------------------------------------------------------
template<typename Handler>
void KFileWatchINotify::Read(int fd, Handler OnEvent)
//-----------------------------------------------------------------------------
{
	alignas(inotify_event) std::array<char, 16 * 1024> Buffer;

	for (;;)
	{
		auto iRead = ::read(fd, Buffer.data(), Buffer.size());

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

			OnEvent(Event, sName);
		}
	}

} // Read

//-----------------------------------------------------------------------------
void KFileWatchINotify::Run()
//-----------------------------------------------------------------------------
{
	std::vector<pollfd> Fds;

	auto Poll = [&Fds](int fd)
	{
		pollfd Instance {};
		Instance.fd     = fd;
		Instance.events = POLLIN;
		Fds.push_back(Instance);
	};

	// a descriptor that was closed and given out again since the poll does no harm:
	// the read does not block
	auto IsReadable = [&Fds](int fd)
	{
		return std::any_of(Fds.begin(), Fds.end(), [fd](const pollfd& Polled)
		{
			return Polled.revents && Polled.fd == fd;
		});
	};

	while (!m_bStop)
	{
		Fds.clear();

		Poll(m_Wakeup.GetFD());

		{
			std::lock_guard<std::mutex> Lock(m_Mutex);

			if (m_iShared >= 0)
			{
				Poll(m_iShared);
			}

			for (const auto& Entry : m_Trees)
			{
				Poll(Entry.second->fd);
			}
		}

		// a change of the watches and the end of this object wake the poll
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

		if (m_iShared >= 0 && IsReadable(m_iShared))
		{
			Read(m_iShared, [this](const inotify_event& Event, KStringView sName)
			{
				OnSharedEvent(Event, sName);
			});
		}

		for (const auto& Entry : m_Trees)
		{
			auto& Tree = *Entry.second;

			if (IsReadable(Tree.fd))
			{
				Read(Tree.fd, [this, &Tree](const inotify_event& Event, KStringView sName)
				{
					OnTreeEvent(Tree, Event, sName);
				});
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
