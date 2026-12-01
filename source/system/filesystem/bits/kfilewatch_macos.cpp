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

#if DEKAF2_IS_MACOS

// the macOS side, with FSEvents: one event stream per tree, all on one serial queue

#include <dekaf2/core/format/kformat.h>
#include <dekaf2/core/logging/klog.h>
#include <dekaf2/containers/sequential/kspan.h>
#include <dekaf2/system/filesystem/kfilesystem.h>
#include <CoreServices/CoreServices.h>
#include <dispatch/dispatch.h>
#include <array>
#include <cerrno>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <mutex>

DEKAF2_NAMESPACE_BEGIN

namespace detail {

namespace {

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
class KFileWatchFSEvents : public KFileWatchSystem
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{

//----------
public:
//----------

	KFileWatchFSEvents (Reporter Report);
	~KFileWatchFSEvents () override;

	bool Add    (KFileWatch::Handle iWatch, KStringViewZ sPath, bool bRecursive, KStringRef& sError) override;
	void Remove (KFileWatch::Handle iWatch) override;

//----------
private:
//----------

	/// one watched tree - the event stream holds its address
	struct Tree
	{
		const Reporter&    Report;
		KFileWatch::Handle iWatch;
		bool               bRecursive; // if false, what is below subdirectories is not reported
		KString            sPath;      // as given to Add()
		KString            sRealPath;  // without symbolic links, as the system reports it
		FSEventStreamRef   Stream { nullptr };
	};

	/// the callback of the event streams, runs in the queue
	static void OnEvents (ConstFSEventStreamRef          Stream,
	                      void*                          pTree,
	                      size_t                         iCount,
	                      void*                          pPaths,
	                      const FSEventStreamEventFlags* pFlags,
	                      const FSEventStreamEventId*    pIDs);

	/// ends the stream of a tree, and returns when none of its callbacks runs any more
	void Close (Tree& Tree);

	Reporter         m_Report;
	dispatch_queue_t m_Queue;
	std::mutex       m_Mutex;
	KUnorderedMap<KFileWatch::Handle, std::unique_ptr<Tree>> m_Trees;

}; // KFileWatchFSEvents

//-----------------------------------------------------------------------------
KFileWatchFSEvents::KFileWatchFSEvents(Reporter Report)
//-----------------------------------------------------------------------------
: m_Report(std::move(Report))
, m_Queue(dispatch_queue_create("dekaf2.filewatch", DISPATCH_QUEUE_SERIAL))
{
} // ctor

//-----------------------------------------------------------------------------
KFileWatchFSEvents::~KFileWatchFSEvents()
//-----------------------------------------------------------------------------
{
	for (auto& Entry : m_Trees)
	{
		Close(*Entry.second);
	}

	m_Trees.clear();

	dispatch_release(m_Queue);

} // dtor

//-----------------------------------------------------------------------------
bool KFileWatchFSEvents::Add(KFileWatch::Handle iWatch, KStringViewZ sPath, bool bRecursive, KStringRef& sError)
//-----------------------------------------------------------------------------
{
	if (!kDirExists(sPath))
	{
		sError = kFormat("cannot watch {}: not a directory", sPath);
		return false;
	}

	// the system reports paths without symbolic links, e.g. /private/tmp for /tmp
	std::array<char, PATH_MAX> RealPath;

	if (::realpath(sPath.c_str(), RealPath.data()) == nullptr)
	{
		sError = kFormat("cannot watch {}: {}", sPath, std::strerror(errno));
		return false;
	}

	auto NewTree = std::unique_ptr<Tree>(new Tree { m_Report, iWatch, bRecursive, sPath, RealPath.data() });

	// the reported paths are built from the given one
	while (NewTree->sPath.size() > 1 && NewTree->sPath.back() == '/')
	{
		NewTree->sPath.remove_suffix(1);
	}

	auto Path = CFStringCreateWithCString(kCFAllocatorDefault, RealPath.data(), kCFStringEncodingUTF8);

	if (!Path)
	{
		sError = kFormat("cannot watch {}: the path is not valid UTF-8", sPath);
		return false;
	}

	const void* pPath = Path;
	auto Paths = CFArrayCreate(kCFAllocatorDefault, &pPath, 1, &kCFTypeArrayCallBacks);

	FSEventStreamContext Context { 0, NewTree.get(), nullptr, nullptr, nullptr };

	// File events instead of one event per directory, the first event of a burst at once,
	// and a report when the directory itself is moved or removed. The latency is the time
	// over which the system collects the events that follow.
	NewTree->Stream = FSEventStreamCreate(kCFAllocatorDefault,
	                                      &KFileWatchFSEvents::OnEvents,
	                                      &Context,
	                                      Paths,
	                                      kFSEventStreamEventIdSinceNow,
	                                      0.05,
	                                      kFSEventStreamCreateFlagFileEvents
	                                      | kFSEventStreamCreateFlagNoDefer
	                                      | kFSEventStreamCreateFlagWatchRoot);

	CFRelease(Paths);
	CFRelease(Path);

	if (!NewTree->Stream)
	{
		sError = kFormat("cannot watch {}: no event stream", sPath);
		return false;
	}

	FSEventStreamSetDispatchQueue(NewTree->Stream, m_Queue);

	if (!FSEventStreamStart(NewTree->Stream))
	{
		FSEventStreamInvalidate(NewTree->Stream);
		FSEventStreamRelease(NewTree->Stream);
		sError = kFormat("cannot watch {}: the event stream does not start", sPath);
		return false;
	}

	{
		std::lock_guard<std::mutex> Lock(m_Mutex);
		m_Trees.insert({ iWatch, std::move(NewTree) });
	}

	return true;

} // Add

//-----------------------------------------------------------------------------
void KFileWatchFSEvents::Remove(KFileWatch::Handle iWatch)
//-----------------------------------------------------------------------------
{
	std::unique_ptr<Tree> Removed;

	{
		std::lock_guard<std::mutex> Lock(m_Mutex);

		auto it = m_Trees.find(iWatch);

		if (it != m_Trees.end())
		{
			Removed = std::move(it->second);
			m_Trees.erase(it);
		}
	}

	if (Removed)
	{
		Close(*Removed);
	}

} // Remove

//-----------------------------------------------------------------------------
void KFileWatchFSEvents::Close(Tree& Tree)
//-----------------------------------------------------------------------------
{
	FSEventStreamStop(Tree.Stream);
	FSEventStreamInvalidate(Tree.Stream);
	FSEventStreamRelease(Tree.Stream);
	Tree.Stream = nullptr;

	// A callback of the stream may run right now, with the address of the tree. The
	// queue is serial: when this empty function ran, that callback has returned.
	dispatch_sync_f(m_Queue, nullptr, [](void*) {});

} // Close

//-----------------------------------------------------------------------------
void KFileWatchFSEvents::OnEvents(ConstFSEventStreamRef          Stream,
                                  void*                          pTree,
                                  size_t                         iCount,
                                  void*                          pPaths,
                                  const FSEventStreamEventFlags* pFlags,
                                  const FSEventStreamEventId*    pIDs)
//-----------------------------------------------------------------------------
{
	auto& Tree = *static_cast<KFileWatchFSEvents::Tree*>(pTree);

	// without kFSEventStreamCreateFlagUseCFTypes the paths are C strings
	KSpan<char*>                         Paths(static_cast<char**>(pPaths), iCount);
	KSpan<const FSEventStreamEventFlags> Flags(pFlags, iCount);

	for (std::size_t i = 0; i < iCount; ++i)
	{
		if (Flags[i] & kFSEventStreamEventFlagHistoryDone)
		{
			// a marker, not a change
			continue;
		}

		if (Flags[i] & kFSEventStreamEventFlagRootChanged)
		{
			// the watched directory itself was moved or removed, or one above it
			Tree.Report(Tree.iWatch, KFileWatch::Event::Rescan, Tree.sPath);
			continue;
		}

		KStringView sReported(Paths[i]);

		while (sReported.size() > 1 && sReported.back() == '/')
		{
			sReported.remove_suffix(1);
		}

		// give the path the start that Add() got
		KString sPath;

		if (sReported.starts_with(Tree.sRealPath)
		    && (sReported.size() == Tree.sRealPath.size() || sReported[Tree.sRealPath.size()] == '/'))
		{
			auto sBelow = sReported.substr(Tree.sRealPath.size());

			if (!Tree.bRecursive && sBelow.find('/', 1) != KStringView::npos)
			{
				// the system always reports the whole tree: this is below a subdirectory
				continue;
			}

			sPath  = Tree.sPath;
			sPath += sBelow;
		}
		else
		{
			sPath = sReported;
		}

		// the system dropped events, or collected so many that it only names a directory
		auto bRescan = (Flags[i] & (kFSEventStreamEventFlagMustScanSubDirs
		                            | kFSEventStreamEventFlagUserDropped
		                            | kFSEventStreamEventFlagKernelDropped)) != 0;

		Tree.Report(Tree.iWatch, bRescan ? KFileWatch::Event::Rescan : KFileWatch::Event::Changed, std::move(sPath));
	}

} // OnEvents

} // end of anonymous namespace

//-----------------------------------------------------------------------------
std::unique_ptr<KFileWatchSystem> KFileWatchSystem::Create(Reporter Report)
//-----------------------------------------------------------------------------
{
	return std::make_unique<KFileWatchFSEvents>(std::move(Report));

} // Create

} // end of namespace detail

DEKAF2_NAMESPACE_END

#endif // DEKAF2_IS_MACOS
