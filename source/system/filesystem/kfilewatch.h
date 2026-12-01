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

#pragma once

/// @file kfilewatch.h
/// watching directory trees, directories and files for changes

#include <dekaf2/core/init/kdefinitions.h>
#include <dekaf2/core/errors/kerror.h>
#include <dekaf2/core/strings/kstring.h>
#include <dekaf2/core/strings/kstringview.h>
#include <dekaf2/containers/associative/kassociative.h>
#include <dekaf2/time/duration/kduration.h>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

DEKAF2_NAMESPACE_BEGIN

namespace detail {

class KFileWatchSystem;

} // end of namespace detail

/// @addtogroup system_filesystem
/// @{

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// Watches directory trees, directories and files, and reports what changes.
///
/// A watch of a tree, AddTree(), keeps no state about the files. A report says that
/// something happened to a path - it was created, modified or removed - and the receiver
/// looks at the path to find out what. That fits tools that keep their own index of a
/// tree, like a sync or a backup.
///
/// A watch of a file or of the entries of one directory, AddFile() and AddDirectory(),
/// remembers the state of each path and reports what happened to it: it was created,
/// modified or removed.
///
/// All callbacks run in one thread of the instance, one after the other.
///
/// A watch of a file or of the entries of a directory does not depend on the system:
/// when a limit of the system is reached, the paths are compared in an interval
/// instead, see SetPollInterval(). On a network filesystem, where the system only
/// reports the changes that are made on this machine, they are compared in addition,
/// and also where kGetFilesystemLocation() does not know the filesystem.
/// A watch of a tree fails when the system cannot serve it.
///
/// Implemented for macOS with FSEvents, for Linux with inotify, and for Windows with
/// ReadDirectoryChangesW.
///
/// @note Linux needs one inotify watch per directory of a tree, and one inotify instance
/// per tree, plus one for all files and directories of an instance. Both are limited
/// per user (fs.inotify.max_user_watches and fs.inotify.max_user_instances).
class DEKAF2_PUBLIC KFileWatch : public KErrorBase
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{

//----------
public:
//----------

	/// what a callback is told about a path
	enum class Event : uint8_t
	{
		Changed,  ///< AddTree(): the path was created, modified or removed
		Rescan,   ///< AddTree(): compare everything below the path again: reports were lost, or the path is a directory that appeared with content
		Created,  ///< AddFile(), AddDirectory(): there is a new file at the path, also in the place of another one
		Modified, ///< AddFile(), AddDirectory(): the size or the modification time of the file changed
		Removed   ///< AddFile(), AddDirectory(): the file is gone
	};

	/// identifies one watch of an instance, 0 is no watch
	using Handle   = std::size_t;

	/// the callback of a watch, with the event and the path it is about
	using Callback = std::function<void(Event, KStringViewZ)>;

	KFileWatch ();
	/// Ends all watches. Must not be called from a callback of this instance.
	~KFileWatch ();

	KFileWatch (const KFileWatch&)            = delete;
	KFileWatch& operator= (const KFileWatch&) = delete;

	/// The instance for all watches that need no thread of their own for their callbacks,
	/// like the ones of the library itself. It exists until the process ends. A callback
	/// that takes long delays the callbacks of all its other watches.
	static KFileWatch& Shared ();

	/// Set how often the files and directories are compared that the system does not
	/// report, or not completely. The default is two seconds.
	void SetPollInterval (KDuration Interval);

	/// Have the files and directories that are added from now on compared in the poll
	/// interval only, without the reports of the system.
	void SetPollOnly (bool bYesNo = true);

	/// Watch a directory and everything below it. Symbolic links are not followed.
	/// @param sPath the directory. The reported paths start with it as it is given here.
	/// @param Notify called for every change, in the thread of this instance, with the
	/// events Changed and Rescan
	/// @return the handle of the watch, 0 on error
	Handle AddTree      (KStringViewZ sPath, Callback Notify);

	/// Watch one file. The file need not exist, its directory has to. The watch
	/// follows the name: a file that is moved to the path is reported as Created, also
	/// when it replaces the one that was there. On a filesystem without file numbers a
	/// replaced file is reported as Modified.
	/// @param sPath the file, reported as it is given here
	/// @param Notify called for every change, in the thread of this instance, with the
	/// events Created, Modified and Removed
	/// @param SettleTime if not zero, a change is reported only when no further change
	/// of the file followed for this long - for a file that is written in several steps
	/// @return the handle of the watch, 0 on error
	Handle AddFile      (KStringViewZ sPath, Callback Notify, KDuration SettleTime = KDuration());

	/// Watch the entries of a directory - files and subdirectories, but not what is below
	/// the subdirectories. The entries that exist when the watch starts are not reported.
	/// @param sPath the directory. The reported paths start with it as it is given here.
	/// @param Notify called for every change, in the thread of this instance, with the
	/// events Created, Modified and Removed
	/// @param SettleTime if not zero, a change is reported only when no further change
	/// of the same entry followed for this long
	/// @return the handle of the watch, 0 on error
	Handle AddDirectory (KStringViewZ sPath, Callback Notify, KDuration SettleTime = KDuration());

	/// End a watch. Returns when a running callback of that watch has ended, no
	/// callback of it starts afterwards. May be called from the callback of the watch.
	/// @return false if iWatch is no watch of this instance
	bool   Remove       (Handle iWatch);

//----------
private:
//----------

	/// the three kinds of watches
	enum class Kind : uint8_t
	{
		Tree,
		File,
		Directory
	};

	/// one watch of the user, defined with the implementation
	struct Watch;

	/// what the system part reports: one of its watches, Changed or Rescan, and a path
	struct Report
	{
		Handle  iFeed;
		Event   What;
		KString sPath;
	};

	DEKAF2_PRIVATE
	Handle Add      (Kind What, KStringViewZ sPath, Callback Notify, KDuration SettleTime);

	/// @return the watch, marked as the one whose callback runs, or null if it was removed
	DEKAF2_PRIVATE
	std::shared_ptr<Watch> Acquire (Handle iWatch);

	/// the callback of the watch from Acquire() has returned
	DEKAF2_PRIVATE
	void   Release  ();

	/// takes a report of the system part, from any thread
	DEKAF2_PRIVATE
	void   Enqueue  (Handle iFeed, Event What, KString sPath);

	/// tells one watch about a report - in the thread that calls the callbacks
	DEKAF2_PRIVATE
	void   Deliver  (Watch& Target, const Report& Next);

	/// the thread that calls the callbacks
	DEKAF2_PRIVATE
	void   Dispatch ();

	std::mutex                                         m_ChangeMutex;   // one Add or Remove at a time
	std::mutex                                         m_Mutex;         // all members below
	std::condition_variable                            m_Wakeup;        // a report came in, or the instance ends
	std::condition_variable                            m_CallbackDone;  // a callback returned
	KUnorderedMap<Handle, std::shared_ptr<Watch>>      m_Watches;       // the watches of the user
	KUnorderedMap<Handle, std::vector<Handle>>         m_Feeds;         // a watch of the system part -> the watches of the user that it feeds
	KUnorderedMap<KString, Handle>                     m_DirectoryFeeds;// a directory -> the watch of the system part for its entries, shared by its AddDirectory() watches
	std::deque<Report>                                 m_Reports;
	std::vector<Handle>                                m_Polled;        // the watches that are compared in the poll interval
	KDuration                                          m_PollInterval { chrono::seconds(2) };
	std::unique_ptr<detail::KFileWatchSystem>          m_System;
	std::thread                                        m_Thread;
	Handle                                             m_iLastHandle { 0 };
	Handle                                             m_iRunning    { 0 }; // the watch whose callback runs
	bool                                               m_bStop       { false };
	bool                                               m_bPollOnly   { false };
	bool                                               m_bPollChanged{ false }; // m_Polled or m_PollInterval changed, the thread has to look at its timer

}; // KFileWatch

/// @}

DEKAF2_NAMESPACE_END
