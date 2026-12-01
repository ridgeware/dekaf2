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

#if DEKAF2_IS_WINDOWS

// The Windows side, with ReadDirectoryChangesW: it reports a directory, or a whole tree,
// through one handle of the directory. The reads of all watches complete on one I/O
// completion port. It cannot report one file alone: a single file is watched through
// its directory, and the changes of the other entries are dropped here.

#include <dekaf2/core/format/kformat.h>
#include <dekaf2/core/logging/klog.h>
#include <dekaf2/core/strings/kutf.h>
#include <dekaf2/system/filesystem/kfilesystem.h>
#include <dekaf2/threading/execution/kthreads.h>
#include <windows.h>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>

DEKAF2_NAMESPACE_BEGIN

namespace detail {

namespace {

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
class KFileWatchDirectoryChanges : public KFileWatchSystem
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{

//----------
public:
//----------

	KFileWatchDirectoryChanges (Reporter Report);
	~KFileWatchDirectoryChanges () override;

	bool Add     (KFileWatch::Handle iWatch, KStringViewZ sPath, bool bRecursive, KStringRef& sError) override;
	bool AddFile (KFileWatch::Handle iWatch, KStringViewZ sPath, KStringRef& sError) override;
	void Remove  (KFileWatch::Handle iWatch) override;

//----------
private:
//----------

	/// one watched tree with the handle of its directory
	struct Tree
	{
		~Tree ()
		{
			if (hDirectory != INVALID_HANDLE_VALUE)
			{
				::CloseHandle(hDirectory);
			}
		}

		KFileWatch::Handle iWatch     { 0 };
		bool               bRecursive { true };               // if false, only the entries of the directory are reported
		KString            sPath;                             // the directory, without a separator at the end
		KString            sFile;                             // a single file: its path as given to AddFile(), else empty
		std::wstring       sFileName;                         // a single file: its name in the directory
		HANDLE             hDirectory { INVALID_HANDLE_VALUE };
		OVERLAPPED         Overlapped {};
		bool               bPending   { false };              // a read is with the system, which uses Overlapped and Buffer until it completes
		alignas(DWORD) std::array<char, 64 * 1024> Buffer;    // a larger buffer fails for directories on a network
	};

	/// the changes that are reported
	static constexpr DWORD s_iChanges = FILE_NOTIFY_CHANGE_FILE_NAME  | FILE_NOTIFY_CHANGE_DIR_NAME
	                                  | FILE_NOTIFY_CHANGE_ATTRIBUTES | FILE_NOTIFY_CHANGE_SIZE
	                                  | FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_CREATION;

	/// the completion key that ends Run() - the keys of the trees are their handles, which start at 1
	static constexpr ULONG_PTR s_iStopKey = 0;

	/// start to watch a directory, for all of its changes or for the ones of sFile
	bool Watch        (KFileWatch::Handle iWatch, KStringViewZ sDirectory, bool bRecursive, KStringView sFile, KStringRef& sError);
	/// ask the system for the next changes of a tree
	bool Issue        (Tree& Tree);
	/// close the directory of a tree, and keep the tree until its pending read has completed
	void End          (std::unique_ptr<Tree> Ended);
	/// handle a completed read
	void OnCompletion (Tree& Tree, DWORD iError, DWORD iBytes);
	/// the thread that takes the completed reads
	void Run          ();

	Reporter          m_Report;
	std::mutex        m_Mutex;   // held by Run() while it handles a completion and reports
	KUnorderedMap<KFileWatch::Handle, std::unique_ptr<Tree>> m_Trees;
	KUnorderedMap<KFileWatch::Handle, std::unique_ptr<Tree>> m_Ending; // removed, with a read that has not completed yet
	HANDLE            m_hPort { nullptr };
	std::atomic<bool> m_bStop { false };
	std::thread       m_Thread;

}; // KFileWatchDirectoryChanges

//-----------------------------------------------------------------------------
KFileWatchDirectoryChanges::KFileWatchDirectoryChanges(Reporter Report)
//-----------------------------------------------------------------------------
: m_Report(std::move(Report))
, m_hPort(::CreateIoCompletionPort(INVALID_HANDLE_VALUE, nullptr, 0, 1))
{
	if (m_hPort)
	{
		m_Thread = kMakeThread(KThreadName("dirchanges"), &KFileWatchDirectoryChanges::Run, this);
	}

} // ctor

//-----------------------------------------------------------------------------
KFileWatchDirectoryChanges::~KFileWatchDirectoryChanges()
//-----------------------------------------------------------------------------
{
	if (m_hPort)
	{
		m_bStop = true;
		::PostQueuedCompletionStatus(m_hPort, 0, s_iStopKey, nullptr);

		if (m_Thread.joinable())
		{
			m_Thread.join();
		}

		::CloseHandle(m_hPort);
	}

} // dtor

//-----------------------------------------------------------------------------
bool KFileWatchDirectoryChanges::Add(KFileWatch::Handle iWatch, KStringViewZ sPath, bool bRecursive, KStringRef& sError)
//-----------------------------------------------------------------------------
{
	return Watch(iWatch, sPath, bRecursive, KStringView{}, sError);

} // Add

//-----------------------------------------------------------------------------
bool KFileWatchDirectoryChanges::AddFile(KFileWatch::Handle iWatch, KStringViewZ sPath, KStringRef& sError)
//-----------------------------------------------------------------------------
{
	KString sDirectory = kDirname(sPath);

	return Watch(iWatch, sDirectory, false, sPath, sError);

} // AddFile

//-----------------------------------------------------------------------------
bool KFileWatchDirectoryChanges::Watch(KFileWatch::Handle iWatch, KStringViewZ sPath, bool bRecursive, KStringView sFile, KStringRef& sError)
//-----------------------------------------------------------------------------
{
	if (!m_hPort)
	{
		sError = kFormat("cannot watch {}: no completion port", sPath);
		return false;
	}

	if (!kDirExists(sPath))
	{
		sError = kFormat("cannot watch {}: not a directory", sPath);
		return false;
	}

	auto NewTree = std::make_unique<Tree>();

	NewTree->iWatch     = iWatch;
	NewTree->bRecursive = bRecursive;
	NewTree->sPath      = sPath;

	if (!sFile.empty())
	{
		NewTree->sFile     = sFile;
		NewTree->sFileName = kutf::Convert<std::wstring>(kBasename(sFile));
	}

	// not the separator after a drive letter: "C:" is another directory than "C:\"
	while (NewTree->sPath.size() > 1
	       && (NewTree->sPath.back() == '\\' || NewTree->sPath.back() == '/')
	       && NewTree->sPath[NewTree->sPath.size() - 2] != ':')
	{
		NewTree->sPath.remove_suffix(1);
	}

	// with the sharing flags others may still change, rename and remove what is watched
	NewTree->hDirectory = ::CreateFileW(kutf::Convert<std::wstring>(NewTree->sPath).c_str(),
	                                    FILE_LIST_DIRECTORY,
	                                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
	                                    nullptr,
	                                    OPEN_EXISTING,
	                                    FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED,
	                                    nullptr);

	if (NewTree->hDirectory == INVALID_HANDLE_VALUE)
	{
		sError = kFormat("cannot watch {}: cannot open the directory, error {}", sPath, ::GetLastError());
		return false;
	}

	if (!::CreateIoCompletionPort(NewTree->hDirectory, m_hPort, static_cast<ULONG_PTR>(iWatch), 0))
	{
		sError = kFormat("cannot watch {}: error {}", sPath, ::GetLastError());
		return false;
	}

	// Run() takes the mutex before it handles a completion: the tree is known to it
	// when the first read completes
	std::lock_guard<std::mutex> Lock(m_Mutex);

	if (!Issue(*NewTree))
	{
		sError = kFormat("cannot watch {}: error {}", sPath, ::GetLastError());
		return false;
	}

	m_Trees.insert({ iWatch, std::move(NewTree) });

	return true;

} // Watch

//-----------------------------------------------------------------------------
void KFileWatchDirectoryChanges::Remove(KFileWatch::Handle iWatch)
//-----------------------------------------------------------------------------
{
	// Run() reports under this mutex: no report for the tree is on its way afterwards
	std::lock_guard<std::mutex> Lock(m_Mutex);

	auto it = m_Trees.find(iWatch);

	if (it != m_Trees.end())
	{
		auto Ended = std::move(it->second);
		m_Trees.erase(it);
		End(std::move(Ended));
	}

} // Remove

//-----------------------------------------------------------------------------
bool KFileWatchDirectoryChanges::Issue(Tree& Tree)
//-----------------------------------------------------------------------------
{
	Tree.Overlapped = OVERLAPPED {};

	Tree.bPending = ::ReadDirectoryChangesW(Tree.hDirectory,
	                                        Tree.Buffer.data(),
	                                        static_cast<DWORD>(Tree.Buffer.size()),
	                                        Tree.bRecursive ? TRUE : FALSE,
	                                        s_iChanges,
	                                        nullptr,
	                                        &Tree.Overlapped,
	                                        nullptr) != FALSE;

	return Tree.bPending;

} // Issue

//-----------------------------------------------------------------------------
void KFileWatchDirectoryChanges::End(std::unique_ptr<Tree> Ended)
//-----------------------------------------------------------------------------
{
	// this cancels the pending read, which then completes with an error
	::CancelIoEx(Ended->hDirectory, nullptr);
	::CloseHandle(Ended->hDirectory);
	Ended->hDirectory = INVALID_HANDLE_VALUE;

	if (Ended->bPending)
	{
		// the system uses the tree until Run() has taken that completion
		auto iWatch = Ended->iWatch;
		m_Ending.insert({ iWatch, std::move(Ended) });
	}

} // End

//-----------------------------------------------------------------------------
void KFileWatchDirectoryChanges::OnCompletion(Tree& Tree, DWORD iError, DWORD iBytes)
//-----------------------------------------------------------------------------
{
	// what the reports are about: the directory, or the single file in it
	const auto& sWatched = Tree.sFile.empty() ? Tree.sPath : Tree.sFile;

	if (iError != ERROR_SUCCESS)
	{
		m_Report(Tree.iWatch, KFileWatch::Event::Rescan, sWatched);

		if (iError != ERROR_NOTIFY_ENUM_DIR)
		{
			// the directory itself is gone, or cannot be read any longer
			kDebug(1, "watch {}: reading the changes of {} failed with error {}, the watch ends", Tree.iWatch, Tree.sPath, iError);
			return;
		}

		// else the system lost changes, and goes on
	}
	else if (iBytes == 0)
	{
		// more changes than the buffer holds: the system dropped them all
		m_Report(Tree.iWatch, KFileWatch::Event::Rescan, sWatched);
	}
	else
	{
		// the fixed part of a record, its name follows without a zero at the end
		constexpr auto iHeader = offsetof(FILE_NOTIFY_INFORMATION, FileName);

		bool bFileChanged { false };

		for (std::size_t iPos = 0; iPos + iHeader <= iBytes;)
		{
			FILE_NOTIFY_INFORMATION Record;
			std::memcpy(&Record, &Tree.Buffer[iPos], iHeader);

			if (iPos + iHeader + Record.FileNameLength > iBytes)
			{
				break;
			}

			// the name is relative to the directory of the tree, FileNameLength counts bytes
			std::wstring sWide(Record.FileNameLength / sizeof(wchar_t), L'\0');
			std::memcpy(&sWide[0], &Tree.Buffer[iPos + iHeader], sWide.size() * sizeof(wchar_t));

			if (!Tree.sFileName.empty())
			{
				// a single file: only its own name counts, in any case of the letters
				if (::CompareStringOrdinal(sWide.c_str(), static_cast<int>(sWide.size()),
				                           Tree.sFileName.c_str(), static_cast<int>(Tree.sFileName.size()),
				                           TRUE) == CSTR_EQUAL)
				{
					bFileChanged = true;
				}
			}
			else
			{
				KString sPath = Tree.sPath;
				sPath += kDirSep;
				sPath += kutf::Convert<KString>(sWide);

				// added, removed, modified, old name and new name: all say "look at this path"
				m_Report(Tree.iWatch, KFileWatch::Event::Changed, std::move(sPath));
			}

			if (!Record.NextEntryOffset)
			{
				break;
			}

			iPos += Record.NextEntryOffset;
		}

		if (bFileChanged)
		{
			// once for all of its changes in this read
			m_Report(Tree.iWatch, KFileWatch::Event::Changed, Tree.sFile);
		}
	}

	if (!Issue(Tree))
	{
		kDebug(1, "watch {}: cannot read the changes of {}, error {}, the watch ends", Tree.iWatch, Tree.sPath, ::GetLastError());
		m_Report(Tree.iWatch, KFileWatch::Event::Rescan, sWatched);
	}

} // OnCompletion

//-----------------------------------------------------------------------------
void KFileWatchDirectoryChanges::Run()
//-----------------------------------------------------------------------------
{
	for (;;)
	{
		DWORD        iBytes      { 0 };
		ULONG_PTR    iKey        { 0 };
		LPOVERLAPPED pOverlapped { nullptr };

		// once the end is asked for, only the reads that were cancelled are waited for
		auto bOK    = ::GetQueuedCompletionStatus(m_hPort, &iBytes, &iKey, &pOverlapped, m_bStop ? 2000 : INFINITE);
		auto iError = bOK ? static_cast<DWORD>(ERROR_SUCCESS) : ::GetLastError();

		if (!bOK && !pOverlapped)
		{
			// nothing was taken from the port: a timeout, or the port failed
			if (m_bStop || iError != WAIT_TIMEOUT)
			{
				break;
			}

			continue;
		}

		std::lock_guard<std::mutex> Lock(m_Mutex);

		if (iKey == s_iStopKey)
		{
			// the end of this object: end all trees, and stay for their cancelled reads
			for (auto& Entry : m_Trees)
			{
				End(std::move(Entry.second));
			}

			m_Trees.clear();
		}
		else
		{
			auto ie = m_Ending.find(static_cast<KFileWatch::Handle>(iKey));

			if (ie != m_Ending.end())
			{
				// the cancelled read of a removed tree, the system is done with it
				m_Ending.erase(ie);
			}
			else
			{
				auto it = m_Trees.find(static_cast<KFileWatch::Handle>(iKey));

				if (it != m_Trees.end())
				{
					it->second->bPending = false;
					OnCompletion(*it->second, iError, iBytes);
				}
			}
		}

		if (m_bStop && m_Ending.empty())
		{
			break;
		}
	}

} // Run

} // end of anonymous namespace

//-----------------------------------------------------------------------------
std::unique_ptr<KFileWatchSystem> KFileWatchSystem::Create(Reporter Report)
//-----------------------------------------------------------------------------
{
	return std::make_unique<KFileWatchDirectoryChanges>(std::move(Report));

} // Create

} // end of namespace detail

DEKAF2_NAMESPACE_END

#endif // DEKAF2_IS_WINDOWS
