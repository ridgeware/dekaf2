/*
//
// DEKAF(tm): Lighter, Faster, Smarter(tm)
//
// Copyright (c) 2017, Ridgeware, Inc.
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
//
*/

#include <dekaf2/core/init/kdefinitions.h>
#include <dekaf2/time/clock/ktime.h>
#include <dekaf2/system/filesystem/bits/kfilesystem.h>
#include <dekaf2/core/init/dekaf2.h>
#include <dekaf2/core/init/kcompatibility.h>
#include <dekaf2/system/filesystem/kfilesystem.h>
#include <dekaf2/system/os/ksystem.h>
#include <dekaf2/core/strings/kstringutils.h>
#include <dekaf2/core/strings/kstringview.h>
#include <dekaf2/core/strings/kstring.h>
#include <dekaf2/core/logging/klog.h>
#include <dekaf2/core/strings/kregex.h>
#include <dekaf2/system/process/kinshell.h>
#include <dekaf2/io/readwrite/kwriter.h>
#include <dekaf2/core/types/kctype.h>
#include <dekaf2/core/strings/kutf.h>
#include <dekaf2/core/types/keraseremove.h>
#include <dekaf2/util/id/kuuid.h>
#include <algorithm>
#ifdef DEKAF2_IS_WINDOWS
	#include <windows.h>
	#include <array>
#else
	#include <sys/file.h>  // flock()
	#include <fcntl.h>     // open()
	#include <unistd.h>    // close()
	#if DEKAF2_IS_MACOS
		#include <sys/param.h>
		#include <sys/mount.h>     // statfs()
		#include <sys/stat.h>
		#include <sys/acl.h>       // acl_get_link_np()
		#include <sys/attr.h>      // setattrlist()
		#include <sys/clonefile.h> // clonefile()
		#include <sys/xattr.h>     // listxattr(), removexattr()
		#include <cstdio>          // rename(), renamex_np()
	#else
		#include <sys/vfs.h>   // statfs()
		#include <sys/ioctl.h> // ioctl()
		#include <linux/fs.h>  // FICLONE
	#endif
#endif

DEKAF2_NAMESPACE_BEGIN

//-----------------------------------------------------------------------------
bool kChangeMode(KStringViewZ sPath, int iMode)
//-----------------------------------------------------------------------------
{
#ifdef DEKAF2_HAS_STD_FILESYSTEM

	std::error_code ec;

	fs::permissions(kToFilesystemPath(sPath), static_cast<fs::perms>(iMode), ec);

	if (ec)
	{
		kDebug(1, "{}: {}", sPath, ec.message());
		return false;
	}

#else

	if (::chmod(sPath.c_str(), iMode))
	{
		kDebug (1, "{}: {}", sPath, strerror (errno));
		return false;
	}

#endif

	return true;

} // kChangeMode

//-----------------------------------------------------------------------------
KFileLock::KFileLock(KStringViewZ sPath, Mode mode, bool bWait)
//-----------------------------------------------------------------------------
{
#ifdef DEKAF2_IS_WINDOWS
	auto wsPath = kutf::Convert<std::wstring>(sPath);

	m_hFile = CreateFileW(
		wsPath.c_str(),
		GENERIC_READ | (mode == Exclusive ? GENERIC_WRITE : 0),
		FILE_SHARE_READ | FILE_SHARE_WRITE,
		nullptr,
		OPEN_EXISTING,
		FILE_ATTRIBUTE_NORMAL,
		nullptr
	);

	if (m_hFile != INVALID_HANDLE_VALUE)
	{
		// Windows LockFileEx is MANDATORY locking (POSIX flock is advisory): locking the data
		// range would block our own (and any other) handle from reading/writing the file. Every
		// caller uses KFileLock advisorily and does its file I/O through separate handles, so we
		// lock a single sentinel byte far beyond any real content instead. That turns the lock
		// into a pure advisory cross-process mutex and leaves data I/O unaffected, matching flock().
		OVERLAPPED ov{};
		ov.Offset     = 0xFFFFFFFF;
		ov.OffsetHigh = 0x7FFFFFFF;   // sentinel offset ~2^63-1, never part of file data
		DWORD dwFlags = (mode == Exclusive ? LOCKFILE_EXCLUSIVE_LOCK : 0) | (bWait ? 0 : LOCKFILE_FAIL_IMMEDIATELY);

		if (!LockFileEx(m_hFile, dwFlags, 0, 1, 0, &ov))
		{
			// taken by another process, or failed - either way not ours
			CloseHandle(m_hFile);
			m_hFile = INVALID_HANDLE_VALUE;
		}
	}
#else
	m_fd = ::open(sPath.c_str(), O_RDONLY);

	if (m_fd >= 0)
	{
		if (::flock(m_fd, (mode == Exclusive ? LOCK_EX : LOCK_SH) | (bWait ? 0 : LOCK_NB)) != 0)
		{
			// taken by another process, or failed - either way not ours
			::close(m_fd);
			m_fd = -1;
		}
	}
#endif

} // ctor

//-----------------------------------------------------------------------------
KFileLock::~KFileLock()
//-----------------------------------------------------------------------------
{
#ifdef DEKAF2_IS_WINDOWS
	if (m_hFile != INVALID_HANDLE_VALUE)
	{
		OVERLAPPED ov{};
		ov.Offset     = 0xFFFFFFFF;
		ov.OffsetHigh = 0x7FFFFFFF;   // must match the sentinel byte locked in the ctor
		UnlockFileEx(m_hFile, 0, 1, 0, &ov);
		CloseHandle(m_hFile);
	}
#else
	if (m_fd >= 0)
	{
		::flock(m_fd, LOCK_UN);
		::close(m_fd);
	}
#endif

} // dtor

//-----------------------------------------------------------------------------
KFileLock::operator bool() const
//-----------------------------------------------------------------------------
{
#ifdef DEKAF2_IS_WINDOWS
	return m_hFile != INVALID_HANDLE_VALUE;
#else
	return m_fd >= 0;
#endif

} // operator bool

//-----------------------------------------------------------------------------
int kGetMode(KStringViewZ sPath)
//-----------------------------------------------------------------------------
{
#ifdef DEKAF2_FILESTAT_USE_STD_FILESYSTEM

	std::error_code ec;

	auto iMode = fs::status(kToFilesystemPath(sPath)).permissions();

	if (ec)
	{
		kDebug(1, "{}: {}", sPath, ec.message());
		return 0;
	}

	return static_cast<int>(iMode);

#else

	KFileStat Stat(sPath);

	return Stat.AccessMode();

#endif

} // kGetMode

//-----------------------------------------------------------------------------
bool kChangeOwnerAndGroup(KStringViewZ sPath, uid_t iOwner, uid_t iGroup)
//-----------------------------------------------------------------------------
{
#ifdef DEKAF2_FILESTAT_USE_STD_FILESYSTEM

#define DEKAF2_INT_CANNOT_CHANGE_OWNER_AND_GROUP 1

	// there is no way in std::filesystem to set user or group
	return false;

#else
	if (::chown(sPath.c_str(), iOwner, iGroup))
	{
		kDebug (1, "{}: {}", sPath, strerror (errno));
		return false;
	}
#endif

	return true;

} // kChangeOwnerAndGroup

//-----------------------------------------------------------------------------
bool kChangeGroup(KStringViewZ sPath, uid_t iGroup)
//-----------------------------------------------------------------------------
{
#ifdef DEKAF2_FILESTAT_USE_STD_FILESYSTEM

#define DEKAF2_INT_CANNOT_CHANGE_GROUP 1

	// there is no way in std::filesystem to set user or group
	return false;

#else
	if (::chown(sPath.c_str(), kGetUid(), iGroup))
	{
		kDebug (1, "{}: {}", sPath, strerror (errno));
		return false;
	}
#endif

	return true;

} // kChangeGroup

//-----------------------------------------------------------------------------
bool kExists (KStringViewZ sPath)
//-----------------------------------------------------------------------------
{
	KFileStat Stat(sPath);

	return Stat.Exists();

} // kExists

namespace {

//-----------------------------------------------------------------------------
bool kFileExists (KStringViewZ sPath, bool bTestForEmptyFile)
//-----------------------------------------------------------------------------
{
	KFileStat Stat(sPath);

	if (Stat.IsFile())
	{
		if (bTestForEmptyFile && Stat.Size() == 0)
		{
			kDebug (3, "entry exists, but is empty: {}", sPath);
			return false;    // <-- exists, is a file but is zero length
		}

		kDebug (3, "file exists: {}", sPath);
		return true;    // <-- exists and is a file
	}

	if (Stat.Exists())
	{
		kDebug (3, "entry exists, but is a {}, not a {}: {}", Stat.Type().Serialize(), "file", sPath);
	}

	return false;

} // kFileExists

} // end of anonymous namespace

//-----------------------------------------------------------------------------
bool kNonEmptyFileExists (KStringViewZ sPath)
//-----------------------------------------------------------------------------
{
	return kFileExists(sPath, true);

} // kNonEmptyFileExists

//-----------------------------------------------------------------------------
bool kFileExists (KStringViewZ sPath)
//-----------------------------------------------------------------------------
{
	return kFileExists(sPath, false);

} // kFileExists

//-----------------------------------------------------------------------------
bool kDirExists (KStringViewZ sPath)
//-----------------------------------------------------------------------------
{
	KFileStat Stat(sPath);

	if (Stat.IsDirectory())
	{
		kDebug (3, "directory exists: {}", sPath);
		return true;
	}

	if (Stat.Exists())
	{
		kDebug (3, "entry exists, but is a {}, not a {}: {}", Stat.Type().Serialize(), "directory", sPath);
	}

	return false;

} // kDirExists

//-----------------------------------------------------------------------------
bool kIsCaseInsensitiveFileSystem (KStringViewZ sPath)
//-----------------------------------------------------------------------------
{
	KString sProbe = sPath;
	sProbe.TrimRight(detail::kAllowedDirSep);

	for (;;)
	{
		if (sProbe.empty())
		{
			return false;
		}

		KFileStat Original(sProbe);

		if (!Original.Exists())
		{
			kDebug(2, "path does not exist: {}", sProbe);
			return false;
		}

		// swap the case of the ASCII letters in the last path component
		auto    iSep      = sProbe.find_last_of(detail::kAllowedDirSep);
		auto    iStart    = (iSep == KString::npos) ? 0 : iSep + 1;
		bool    bLetters  = false;
		KString sSwapped  = sProbe;

		for (auto i = iStart; i < sSwapped.size(); ++i)
		{
			auto ch = sSwapped[i];

			if (KASCII::kIsAlpha(ch))
			{
				sSwapped[i] = static_cast<char>(ch ^ 0x20);
				bLetters    = true;
			}
		}

		if (bLetters)
		{
			KFileStat Swapped(sSwapped);

			if (!Swapped.Exists())
			{
				return false;
			}

			// the same entry? where the file system reports inodes compare them,
			// else the existence of the other spelling has to suffice
			return Original.Inode() == 0 || Swapped.Inode() == Original.Inode();
		}

		// no letters in this component - probe the parent
		if (iSep == KString::npos || iSep == 0)
		{
			return false;
		}

		sProbe.erase(iSep);
	}

} // kIsCaseInsensitiveFileSystem

//-----------------------------------------------------------------------------
KStringView kExtension(KStringView sFilePath)
//-----------------------------------------------------------------------------
{
	// Given a filesystem path, return the file extension
	if (!sFilePath.empty())
	{
#ifdef DEKAF2_IS_WINDOWS
		auto pos = sFilePath.find_last_of("/\\:.");
#else
		auto pos = sFilePath.find_last_of("/.");
#endif

		if (pos != KStringView::npos && sFilePath[pos] == '.')
		{
			// a file like ".hidden" or "tmp/.hidden" is not an extension
			if (pos > 0 && detail::kAllowedDirSep.find(sFilePath[pos-1]) == KStringView::npos)
			{
				return sFilePath.substr(pos + 1);
			}
		}
	}

	return KStringView{};

} // kExtension

//-----------------------------------------------------------------------------
KStringView kRemoveExtension(KStringView sFilePath)
//-----------------------------------------------------------------------------
{
	// Given a filesystem path, remove the file extension
	if (!sFilePath.empty())
	{
#ifdef DEKAF2_IS_WINDOWS
		auto pos = sFilePath.find_last_of("/\\:.");
#else
		auto pos = sFilePath.find_last_of("/.");
#endif

		if (pos != KStringView::npos && sFilePath[pos] == '.')
		{
			// a file like ".hidden" or "tmp/.hidden" is not an extension
			if (pos > 0 && detail::kAllowedDirSep.find(sFilePath[pos-1]) == KStringView::npos)
			{
				return sFilePath.substr(0, pos);
			}
		}
	}

	return sFilePath;

} // kRemoveExtension

//-----------------------------------------------------------------------------
KStringView kBasename(KStringView sFilePath)
//-----------------------------------------------------------------------------
{
	// Given a filesystem path, return the "basename":
	// that is, just the filename itself without any directory elements
	if (!sFilePath.empty())
	{
#if DEKAF2_IS_WINDOWS
		auto pos = sFilePath.find_last_of(detail::kAllowedDirSep);
#else
		auto pos = sFilePath.find_last_of(kDirSep);
#endif
		if (pos != KStringView::npos)
		{
			return sFilePath.substr(pos + 1);
		}
	}

	return sFilePath;

} // kBasename

//-----------------------------------------------------------------------------
KStringView kDirname(KStringView sFilePath, bool bWithTrailingSlash, bool bReturnDotForNoDir)
//-----------------------------------------------------------------------------
{
	// Given a filesystem path, return the "dirname":
	// that is, the directory name component of the file path
	if (!sFilePath.empty())
	{
#if DEKAF2_IS_WINDOWS
		auto pos = sFilePath.find_last_of(detail::kAllowedDirSep);
#else
		auto pos = sFilePath.find_last_of(kDirSep);
#endif

		if (pos != KStringView::npos)
		{
			return sFilePath.substr(0, (bWithTrailingSlash) ? pos + 1 : pos);
		}
	}

	return (bReturnDotForNoDir) ? (bWithTrailingSlash) ? detail::kCurrentDirWithSep : detail::kCurrentDir : "";

}  // kDirname()

//-----------------------------------------------------------------------------
/// rename a file or directory
bool kRename (KStringViewZ sOldPath, KStringViewZ sNewPath)
//-----------------------------------------------------------------------------
{
#ifdef DEKAF2_HAS_STD_FILESYSTEM

	std::error_code ec;

	fs::rename(kToFilesystemPath(sOldPath), kToFilesystemPath(sNewPath), ec);

	if (ec)
	{
		kDebug(2, ec.message());
		return false;
	}

	return true;

#else

	if (std::rename(sOldPath.c_str(), sNewPath.c_str()))
	{
		kDebug (1, "failed: {} > {}: {}", sOldPath, sNewPath, strerror (errno));
		return false;
	}

	return true;

#endif

} // kRename

#if DEKAF2_IS_LINUX && defined(FICLONE)

namespace {

//-----------------------------------------------------------------------------
/// Have the filesystem share the data of a file with another file. Both are
/// independent afterwards: the filesystem stores what is changed in either of them.
/// It needs no time and no space for the copy. Only some filesystems can do it
/// (XFS, Btrfs, bcachefs), and only for two files in the same filesystem.
/// @param sFrom the file with the data
/// @param sTo an existing file, which gets the data instead of its own
/// @return false if the filesystem cannot do it - sTo is unchanged then
bool CloneFileData (KStringViewZ sFrom, KStringViewZ sTo)
//-----------------------------------------------------------------------------
{
	auto fdFrom = ::open(sFrom.c_str(), O_RDONLY | O_CLOEXEC);

	if (fdFrom < 0)
	{
		return false;
	}

	auto fdTo    = ::open(sTo.c_str(), O_WRONLY | O_CLOEXEC);
	auto bCloned = fdTo >= 0 && ::ioctl(fdTo, FICLONE, fdFrom) == 0;

	if (fdTo >= 0)
	{
		::close(fdTo);
	}

	::close(fdFrom);

	return bCloned;

} // CloneFileData

} // end of anonymous namespace

#endif

#if DEKAF2_IS_MACOS

namespace {

/// Below this size the bytes of a file are copied faster than a clone is set up,
/// which takes the same time for any size.
constexpr std::size_t s_iMinCloneSize = 160 * 1024;

//-----------------------------------------------------------------------------
/// get the names of the extended attributes of a file
/// @param sNames takes the names, each with a zero at its end
/// @return false if they cannot be read
bool GetExtendedAttributeNames (KStringViewZ sPath, KString& sNames)
//-----------------------------------------------------------------------------
{
	sNames.clear();

	auto iSize = ::listxattr(sPath.c_str(), nullptr, 0, XATTR_NOFOLLOW);

	if (iSize <= 0)
	{
		return iSize == 0;
	}

	sNames.resize(static_cast<std::size_t>(iSize));

	iSize = ::listxattr(sPath.c_str(), &sNames[0], sNames.size(), XATTR_NOFOLLOW);

	if (iSize < 0)
	{
		return false;
	}

	sNames.resize(static_cast<std::size_t>(iSize));

	return true;

} // GetExtendedAttributeNames

//-----------------------------------------------------------------------------
/// Remove the extended attributes of a file. The system keeps some of its own, and
/// does not report that as an error.
/// @param sLeft takes the names of the attributes that the file still has
/// @return false on an error
bool RemoveExtendedAttributes (KStringViewZ sPath, KString& sLeft)
//-----------------------------------------------------------------------------
{
	KString sNames;

	if (!GetExtendedAttributeNames(sPath, sNames))
	{
		return false;
	}

	if (sNames.empty())
	{
		sLeft.clear();
		return true;
	}

	for (std::size_t iPos = 0; iPos < sNames.size();)
	{
		KStringViewZ sName(&sNames[iPos]);

		if (::removexattr(sPath.c_str(), sName.c_str(), XATTR_NOFOLLOW) != 0)
		{
			return false;
		}

		iPos += sName.size() + 1;
	}

	return GetExtendedAttributeNames(sPath, sLeft);

} // RemoveExtendedAttributes

//-----------------------------------------------------------------------------
/// @return true if a file has an access control list, or if that cannot be told
bool HasAccessControlList (KStringViewZ sPath)
//-----------------------------------------------------------------------------
{
	auto ACL = ::acl_get_link_np(sPath.c_str(), ACL_TYPE_EXTENDED);

	if (ACL == nullptr)
	{
		return errno != ENOENT;
	}

	::acl_free(ACL);

	return true;

} // HasAccessControlList

//-----------------------------------------------------------------------------
/// set the time of the creation of a file, and the times of its last change and
/// its last access
bool SetTimes (KStringViewZ sPath, const struct timespec& Created, const struct timespec& Changed)
//-----------------------------------------------------------------------------
{
	// the values in the order of the bits that ask for them
	struct
	{
		struct timespec Created;
		struct timespec Modified;
		struct timespec Accessed;
	}
	Times { Created, Changed, Changed };

	struct attrlist Attributes {};

	Attributes.bitmapcount = ATTR_BIT_MAP_COUNT;
	Attributes.commonattr  = ATTR_CMN_CRTIME | ATTR_CMN_MODTIME | ATTR_CMN_ACCTIME;

	return ::setattrlist(sPath.c_str(), &Attributes, &Times, sizeof(Times), 0) == 0;

} // SetTimes

//-----------------------------------------------------------------------------
/// Make a file a copy of another file that shares its data with it. macOS cannot
/// give the data to a file that exists, as Linux does: it clones a whole file, with
/// all it has, into a name that is not used yet. So the clone gets a hidden temporary
/// name in the directory of sTo first. There it loses what a copy does not take over
/// from its source - the mode, the times, the extended attributes - and only then it
/// gets its name, in one step.
/// @param sFrom the file with the data
/// @param sTo the name of the copy
/// @param bReplace sTo exists, and the clone takes its place. Otherwise the clone
/// gets the name only if it is still free.
/// @return false if that is not possible - nothing is changed then
bool CloneFile (KStringViewZ sFrom, KStringViewZ sTo, bool bReplace)
//-----------------------------------------------------------------------------
{
	struct stat Source;

	if (::stat(sFrom.c_str(), &Source) != 0
	    || !S_ISREG(Source.st_mode)
	    || static_cast<std::size_t>(Source.st_size) < s_iMinCloneSize)
	{
		return false;
	}

	if (Source.st_flags != 0)
	{
		// The clone would have the flags as well: a file that must not be changed
		// could not be made a copy, and a file that the system stores compressed
		// keeps its data in an attribute.
		return false;
	}

	KString sTemp = kFormat("{}{}.dekaf2-clone-{}", kDirname(sTo), kDirSep, KUUID().ToString());

	struct timespec Now;

	if (::clock_gettime(CLOCK_REALTIME, &Now) != 0)
	{
		return false;
	}

	struct stat Target;
	KString     sTargetAttributes;

	if (bReplace)
	{
		// The file is not written, another file takes its name. Apart from the file
		// number that makes no difference only for a file that has one name, that
		// the caller may write, and that has nothing which the clone will not have.
		if (::lstat(sTo.c_str(), &Target) != 0
		    || !S_ISREG(Target.st_mode)
		    || Target.st_nlink != 1
		    || Target.st_flags != 0
		    || ::faccessat(AT_FDCWD, sTo.c_str(), W_OK, AT_EACCESS) != 0
		    || !GetExtendedAttributeNames(sTo, sTargetAttributes)
		    || HasAccessControlList(sTo))
		{
			return false;
		}
	}
	else
	{
		// the mode that a new file gets here - asked with the name that the clone takes
		auto fd = ::open(sTemp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, DEKAF2_MODE_CREATE_FILE);

		if (fd < 0)
		{
			return false;
		}

		auto bHaveMode = ::fstat(fd, &Target) == 0;

		::close(fd);
		::unlink(sTemp.c_str());

		if (!bHaveMode)
		{
			return false;
		}

		Target.st_birthtimespec = Now;
	}

	// fails on a filesystem that cannot clone, and for a file on another volume
	if (::clonefile(sFrom.c_str(), sTemp.c_str(), CLONE_NOOWNERCOPY) != 0)
	{
		return false;
	}

	struct stat Clone;
	KString     sCloneAttributes;

	auto bGood = ::lstat(sTemp.c_str(), &Clone) == 0
	          && RemoveExtendedAttributes(sTemp, sCloneAttributes);

	if (bGood && bReplace)
	{
		// The clone has the owner and the group of a new file, and the access control
		// list that the directory hands down. The system may have given it attributes
		// that cannot be removed - then the file has to have the same ones.
		bGood = Clone.st_uid == Target.st_uid
		     && Clone.st_gid == Target.st_gid
		     && sCloneAttributes == sTargetAttributes
		     && !HasAccessControlList(sTemp);
	}

	bGood = bGood
	     && ((Clone.st_mode & 07777) == (Target.st_mode & 07777) || ::chmod(sTemp.c_str(), Target.st_mode & 07777) == 0)
	     && SetTimes(sTemp, Target.st_birthtimespec, Now)
	     && (bReplace ? ::rename(sTemp.c_str(), sTo.c_str())
	                  : ::renamex_np(sTemp.c_str(), sTo.c_str(), RENAME_EXCL)) == 0;

	if (!bGood)
	{
		::unlink(sTemp.c_str());
	}

	return bGood;

} // CloneFile

} // end of anonymous namespace

#endif

//-----------------------------------------------------------------------------
bool kCopyFile (KStringViewZ sOldPath, KStringViewZ sNewPath, KCopyOptions Options)
//-----------------------------------------------------------------------------
{
	if (sOldPath == sNewPath)
	{
		kDebug(1, "old and new path are the same: {}", sOldPath);
		return false;
	}

	auto NewStats = KFileStat(sNewPath);
	auto OldStats = KFileStat(sOldPath);

	if (!OldStats.IsFile())
	{
		if (!OldStats.Exists())
		{
			kDebug(1, "file does not exist: {}", sOldPath);
		}
		else
		{
			kDebug(1, "source is not a {}, but a {}", "file", OldStats.Type().Serialize());
		}
		return false;
	}

	if ((Options & KCopyOptions::SkipExistingFile) == KCopyOptions::SkipExistingFile)
	{
		if (NewStats.Exists())
		{
			return true;
		}
	}

	if ((Options & KCopyOptions::UpdateExistingFile) == KCopyOptions::UpdateExistingFile)
	{
		if (NewStats.ModificationTime() > OldStats.ModificationTime())
		{
			return true;
		}
	}

	if ((Options & KCopyOptions::OverwriteExistingFile) != KCopyOptions::OverwriteExistingFile)
	{
		if (NewStats.Exists())
		{
			return false;
		}
	}

	KInFile InFile(sOldPath);

	if (!InFile.is_open())
	{
		kDebug(1, "cannot open input file: {}", sOldPath);
		return false;
	}

	bool bCloned { false };

#if DEKAF2_IS_MACOS
	// A file that exists is replaced by the clone, where that cannot be told from
	// writing it. Its file number changes: who has it open keeps the old content.
	bCloned = CloneFile(sOldPath, sNewPath, NewStats.Exists());

	if (bCloned)
	{
		kDebug(2, "cloned {} to {}", sOldPath, sNewPath);
	}
#endif

	KOutFile OutFile;

	if (!bCloned)
	{
		OutFile.open(sNewPath);

		if (!OutFile.is_open())
		{
			if ((Options & KCopyOptions::CreateMissingPath) == KCopyOptions::CreateMissingPath)
			{
				if (kCreateDir(KString(kDirname(sNewPath))))
				{
					OutFile.open(sNewPath);
				}
			}

			if (!OutFile.is_open())
			{
				kDebug(1, "cannot open output file: {}", sNewPath);
				return false;
			}
		}
	}

#if DEKAF2_IS_LINUX && defined(FICLONE)
	// The output file exists now, empty and with the mode of a new file: it only
	// gets the data. Where the filesystem cannot share data the bytes are copied.
	bCloned = CloneFileData(sOldPath, sNewPath);

	if (bCloned)
	{
		kDebug(2, "cloned {} to {}", sOldPath, sNewPath);
	}
#endif

	if (!bCloned && !OutFile.Write(InFile).Good())
	{
		kDebug(1, "cannot write to output file: {}", sNewPath);
		return false;
	}

	OutFile.close();

	if ((Options & KCopyOptions::KeepMode) == KCopyOptions::KeepMode)
	{
		if (OldStats.AccessMode() != DEKAF2_MODE_CREATE_FILE)
		{
			// try to change mode, but skip any error
			kChangeMode(sNewPath, OldStats.AccessMode());
		}
	}

#if !DEKAF2_INT_CANNOT_CHANGE_GROUP
	if ((Options & KCopyOptions::KeepOwner) == KCopyOptions::KeepOwner)
	{
		// try to change owner and group, but skip any error
		kChangeOwnerAndGroup(sNewPath, OldStats.UID(), OldStats.GID());
	}
	else if ((Options & KCopyOptions::KeepGroup) == KCopyOptions::KeepGroup)
	{
		// try to change and group, but skip any error
		kChangeGroup(sNewPath, OldStats.GID());
	}
#endif

	return true;

} // KCopyFile

namespace {

//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
class KIntCopy
//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{

//------
public:
//------

	KIntCopy(KCopyOptions Options)
	: m_Options(Options)
	{
	}

	bool Copy (
		KStringViewZ sOldPath,
		KStringViewZ sNewPath
	)
	{
		if (sOldPath == sNewPath)
		{
			kDebug(2, "old and new path are the same: {}", sOldPath);
			return true;
		}

		KFileStat FileStat(sOldPath);

		if (FileStat.Type() == KFileType::DIRECTORY)
		{
			m_sOldBaseDir = sOldPath;
			m_sNewBaseDir = sNewPath;
#ifdef DEKAF2_IS_WINDOWS
			while (m_sOldBaseDir.size() > 1 && (m_sOldBaseDir.back() == kDirSep || m_sOldBaseDir.back() == '/')) m_sOldBaseDir.remove_suffix(1);
			// make sure the old base dir is entirely in windows dirsep notation - we try to remove it
			// from a normalized windows path below for copied symlinks
			m_sOldBaseDir.Replace('/', '\\', true);
			while (m_sNewBaseDir.size() > 1 && (m_sNewBaseDir.back() == kDirSep || m_sNewBaseDir.back() == '/')) m_sNewBaseDir.remove_suffix(1);
#else
			while (m_sOldBaseDir.size() > 1 && m_sOldBaseDir.back() == kDirSep) m_sOldBaseDir.remove_suffix(1);
			while (m_sNewBaseDir.size() > 1 && m_sNewBaseDir.back() == kDirSep) m_sNewBaseDir.remove_suffix(1);
#endif
		}

		if (!IntCopy(sOldPath, sNewPath, FileStat.Type()))
		{
			return false;
		}

		// revert the order for symlink creation - we could have a symlink pointing to
		// a symlink and need to make sure the target exists before the earlier link is
		// created
		std::reverse(m_PendingSymLinks.begin(), m_PendingSymLinks.end());

		for (auto& Pending : m_PendingSymLinks)
		{
			if (!kCreateSymlink(Pending.first, Pending.second))
			{
				return false;
			}
		}

		if ((m_Options & KCopyOptions::DeleteAfterCopy) == KCopyOptions::DeleteAfterCopy)
		{
			switch (FileStat.Type())
			{
				case KFileType::DIRECTORY:
					return kRemoveDir(sOldPath);

				case KFileType::FILE:
				case KFileType::SYMLINK:
					return kRemoveFile(sOldPath);

				default:
					break;
			}
		}

		return true;
	}

//------
private:
//------

	bool IntCopy (
			   KStringViewZ sOldPath,
			   KString      sNewPath,
			   KFileType    FileType
			)
	{
		switch (FileType)
		{
			case KFileType::DIRECTORY:
			{
				int       iMode = DEKAF2_MODE_CREATE_DIR;
				KFileStat OldStats;

				if ((m_Options & (KCopyOptions::KeepMode | KCopyOptions::KeepOwner | KCopyOptions::KeepGroup)) != KCopyOptions::None)
				{
					OldStats = KFileStat(sOldPath);
				}

				if ((m_Options & KCopyOptions::KeepMode) == KCopyOptions::KeepMode)
				{
					iMode = OldStats.AccessMode();
				}

				if (!kCreateDir(sNewPath, iMode))
				{
					return false;
				}

#if !DEKAF2_INT_CANNOT_CHANGE_GROUP
				if ((m_Options & KCopyOptions::KeepOwner) == KCopyOptions::KeepOwner)
				{
					// try to change owner and group, but skip any error
					kChangeOwnerAndGroup(sNewPath, OldStats.UID(), OldStats.GID());
				}
				else if ((m_Options & KCopyOptions::KeepGroup) == KCopyOptions::KeepGroup)
				{
					// try to change and group, but skip any error
					kChangeGroup(sNewPath, OldStats.GID());
				}
#endif
				if ((m_Options & KCopyOptions::Recursive) == KCopyOptions::Recursive)
				{
					for (auto& Item : KDirectory(sOldPath, KFileTypes::ALL, /*bRecursive=*/false))
					{
						if (!IntCopy(Item.Path(), kFormat("{}{}{}", sNewPath, kDirSep, Item.Filename()), Item.Type()))
						{
							return false;
						}
					}
				}

				return true;
			}

			case KFileType::FILE:
			{
				if ((m_Options & KCopyOptions::DirectoriesOnly) == KCopyOptions::DirectoriesOnly)
				{
					kDebug(2, "skipped {}: {}", FileType.Serialize(), sOldPath);
					return true;
				}
				else if ((m_Options & KCopyOptions::CreateSymLinks) == KCopyOptions::CreateSymLinks)
				{
					return kCreateSymlink(sOldPath, sNewPath);
				}
				else if ((m_Options & KCopyOptions::CreateHardLinks) == KCopyOptions::CreateHardLinks)
				{
					return kCreateHardlink(sOldPath, sNewPath);
				}
				else
				{
					return kCopyFile(sOldPath, sNewPath, m_Options);
				}
			}

			case KFileType::SYMLINK:
			{
				if ((m_Options & KCopyOptions::SkipSymLinks) == KCopyOptions::SkipSymLinks)
				{
					kDebug(2, "skipped {}: {}", FileType.Serialize(), sOldPath);
					return true;
				}
				else if ((m_Options & KCopyOptions::CreateHardLinks) == KCopyOptions::CreateHardLinks)
				{
					auto sOrigin = kReadLink(sOldPath, true);
					if (sOrigin.empty()) return false;
					return kCreateHardlink(sOrigin, sNewPath);
				}
				else if ((m_Options & KCopyOptions::CopySymLinks) == KCopyOptions::CopySymLinks)
				{
					auto sOrigin = kReadLink(sOldPath, false);
					if (sOrigin.empty()) return false;

					if (!m_sOldBaseDir.empty() && sOrigin.remove_prefix(m_sOldBaseDir))
					{
						// mark this symlink for later, it points into
						// the directory structure we are about to copy
						// (so do not link the old file, but the new, later)
						m_PendingSymLinks.push_back({ kFormat("{}{}", m_sNewBaseDir, sOrigin), sNewPath });
						return true;
					}
					else
					{
						// this symlink points outside the directory structure,
						// create it right now
						return kCreateSymlink(sOrigin, sNewPath);
					}
				}
				else
				{
					return kCopyFile(sOldPath, sNewPath, m_Options);
				}
			}

			default:
				kDebug(2, "skipped {}: {}", FileType.Serialize(), sOldPath);
				return true;
		}

		return false;

	} // Copy

#if DEKAF2_IS_WINDOWS
	KString      m_sOldBaseDir;
#else
	KStringView  m_sOldBaseDir;
#endif
	KStringView  m_sNewBaseDir;
	std::vector<std::pair<KString, KString>> m_PendingSymLinks;
	KCopyOptions m_Options;

}; // KIntCopy

} // end of anonymous namespace

//-----------------------------------------------------------------------------
/// copy a file or directory
bool kCopy (KStringViewZ sOldPath, KStringViewZ sNewPath, KCopyOptions Options)
//-----------------------------------------------------------------------------
{
	KIntCopy Copy(Options);

	return Copy.Copy(sOldPath, sNewPath);

} // kCopy

//-----------------------------------------------------------------------------
/// move a file or directory
bool kMove (KStringViewZ sOldPath, KStringViewZ sNewPath, KCopyOptions Options)
//-----------------------------------------------------------------------------
{
	if (kRename(sOldPath, sNewPath))
	{
		// rename worked
		return true;
	}

	// else copy and delete
	KIntCopy Copy(Options | KCopyOptions::DeleteAfterCopy);

	return Copy.Copy(sOldPath, sNewPath);

} // kMove

//-----------------------------------------------------------------------------
bool kRemove (KStringViewZ sPath, KFileTypes Types)
//-----------------------------------------------------------------------------
{
	KFileStat Stat(sPath);

	if (Stat.Type() == KFileType::UNEXISTING)
	{
		kDebug(2, "file does not exist, return success: {}", sPath);
		return true;
	}

	if (!Types.contains(Stat.Type()))
	{
		kDebug(1, "cannot remove fs entity: bad type {} for {}, requested was {}",
			   Stat.Type().Serialize(),
			   sPath,
			   kJoined(Types.Serialize()));
		return false;
	}

#ifdef DEKAF2_HAS_STD_FILESYSTEM

	std::error_code ec;
	fs::path Path(kToFilesystemPath(sPath));
	fs::permissions (Path, fs::perms::all, ec); // chmod (ignore failures)
	ec.clear();

	if (Stat.Type() == KFileType::DIRECTORY)
	{
		fs::remove_all (Path, ec);
	}
	else
	{
		fs::remove (Path, ec);
	}
	if (ec)
	{
		kDebug (1, "failed: {}: {}", sPath, ec.message());
		return false;
	}

#else

	if (::unlink (sPath.c_str()) != 0)
	{
		kChangeMode (sPath, S_IRUSR|S_IWUSR|S_IXUSR | S_IRGRP|S_IWGRP|S_IXGRP | S_IROTH|S_IWOTH|S_IXOTH);

		if (::unlink (sPath.c_str()) != 0)
		{
			if (Stat.Type() == KFileType::DIRECTORY)
			{
				if (::rmdir (sPath.c_str()) == 0)
				{
					return true;
				}

				if (std::system (kFormat("rm -rf \"{}\"", sPath).c_str()) == 0)
				{
					return (true);
				}
			}
			kDebug (1, "failed: {}: {}", sPath, strerror (errno));
			return false;
		}
	}

#endif

	return (true);

} // kRemove

//-----------------------------------------------------------------------------
bool kCreateDir(KStringViewZ sPath,
                int  iMode /* = DEKAF2_MODE_CREATE_DIR */,
                bool bCreateIntermediates   /* = true  */,
                bool bCreateExclusively     /* = false */)
//-----------------------------------------------------------------------------
{
#ifdef DEKAF2_HAS_STD_FILESYSTEM

	std::error_code ec;
	bool bIsNew;

	fs::path fsPath;
	// make the KStringViewZ a KStringView, we do not need the NUL for std::filesystem,
	// and we want to remove trailing slashes
	KStringView sIntPath { sPath };

	while (sIntPath.size() > 1 && (sIntPath.back() == '/'
#ifdef DEKAF2_IS_WINDOWS
			|| sIntPath.back() == '\\'
#endif
		))
	{
		// unfortunately fs::create_directories chokes on trailing slashes, so we remove them
		sIntPath.remove_suffix(1);
	}

	fsPath = kToFilesystemPath(sIntPath);

	if (bCreateIntermediates)
	{
		bIsNew = fs::create_directories(fsPath, ec);
	}
	else
	{
		bIsNew = fs::create_directory(fsPath, ec);
	}

	if (ec)
	{
		kDebug(1, "{}: {}", sPath, ec.message());
		return false;
	}

	if (bCreateExclusively && !bIsNew)
	{
		return false;
	}

	if (bIsNew && iMode != DEKAF2_MODE_CREATE_DIR)
	{
		fs::permissions(fsPath, static_cast<fs::perms>(iMode), ec);

		if (ec)
		{
			kDebug(1, "{}: {}", sPath, ec.message());
			return false;
		}
	}

	return true;

#else

	if (sPath.empty())
	{
		return false;
	}

	KFileStat Stat(sPath);

	if (Stat.IsDirectory())
	{
		return !bCreateExclusively;
	}

	if (Stat.Exists())
	{
		kDebug (3, "entry exists, but is a {}, not a {}: {}", Stat.Type().Serialize(), "directory", sPath);
		return false;
	}

	// just try to create the full path right away
	if (!::mkdir(sPath.c_str(), iMode))
	{
		return true;
	}

	// and return false here if we are not supposed to create intermediate directories
	if (!bCreateIntermediates)
	{
		kDebug(2, "{}: {}", sPath, strerror(errno));
		return false;
	}

	// else test each part of the directory chain

	auto PathVec = sPath.Split(detail::kAllowedDirSep, "", 0, true, false);

	KString sNewPath;

	for (auto it = PathVec.begin(); it != PathVec.end();)
	{
		if (!it->empty())
		{
			if (sNewPath.empty())
			{
				if (sPath.front() == '/'
#ifdef DEKAF2_IS_WINDOWS
					|| sPath.front() == '\\'
#endif
					)
				{
					sNewPath += kDirSep;
				}
			}
			else
			{
				sNewPath += kDirSep;
			}
			sNewPath += *it++;

			Stat = KFileStat(sNewPath);

			if (Stat.IsDirectory())
			{
				if (bCreateExclusively && it == PathVec.end())
				{
					// this was the last part of the path, and it existed
					// already => fail in exclusive mode
					return false;
				}
				// else continue looping
				continue;
			}

			if (Stat.Exists())
			{
				kDebug (2, "entry exists, but is a {}, not a {}: {}", Stat.Type().Serialize(), "directory", sNewPath);
				return false;
			}

			// like std::filesystem::create_directories() and cli mkdir -p create
			// intermediate directories always with 0777, only the last directory
			// with the chosen mode
			int iThisMode = (it == PathVec.end()) ? iMode : DEKAF2_MODE_CREATE_DIR;

			if (::mkdir(sNewPath.c_str(), iThisMode))
			{
				kDebug(2, "{}: {}", sNewPath, strerror(errno));
				return false;
			}
		}
		else
		{
			// step over empty element
			++it;
		}
	}

	return true;

#endif

} // kCreateDir

#if DEKAF2_IS_GCC
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"
#endif
//-----------------------------------------------------------------------------
KString kReadLink(KStringViewZ sSymlink, bool bRealPath)
//-----------------------------------------------------------------------------
{
#ifdef DEKAF2_HAS_STD_FILESYSTEM

	std::error_code ec;
	fs::path sTarget;

	if (bRealPath)
	{
		sTarget = fs::canonical(kToFilesystemPath(sSymlink), ec);
	}
	else
	{
		sTarget = fs::read_symlink(kToFilesystemPath(sSymlink), ec);
	}

	if (ec)
	{
		kDebug(2, ec.message());
		return {};
	}

	return sTarget.string();

#else

	std::array<char, PATH_MAX> Buffer;

	if (bRealPath)
	{
		if (!::realpath(sSymlink.c_str(), Buffer.data()))
		{
			kDebug (1, "failed: {}: {}", sSymlink, strerror (errno));
			return {};
		}
		return { Buffer.data() };
	}
	else
	{
		auto iSize = ::readlink(sSymlink.c_str(), Buffer.data(), Buffer.size());

		if (iSize < 0)
		{
			kDebug (1, "failed: {}: {}", sSymlink, strerror (errno));
			return {};
		}
		return { Buffer.data(), static_cast<KString::size_type>(iSize) };
	}

#endif

} // kReadLink
#if DEKAF2_IS_GCC
#pragma GCC diagnostic pop
#endif

//-----------------------------------------------------------------------------
bool kCreateSymlink(KStringViewZ sOrigin, KStringViewZ sSymlink)
//-----------------------------------------------------------------------------
{
#ifdef DEKAF2_HAS_STD_FILESYSTEM

	std::error_code ec;

#ifdef DEKAF2_IS_UNIX
	fs::create_symlink(kToFilesystemPath(sOrigin), kToFilesystemPath(sSymlink), ec);
#else
	// find out if the origin is a directory, and use a special API call if it is
	if (kDirExists(sOrigin))
	{
		fs::create_directory_symlink(kToFilesystemPath(sOrigin), kToFilesystemPath(sSymlink), ec);
	}
	else
	{
		fs::create_symlink(kToFilesystemPath(sOrigin), kToFilesystemPath(sSymlink), ec);
	}
#endif

	if (ec)
	{
		kDebug(2, ec.message());
		return false;
	}

	return true;

#else

	if (::symlink(sOrigin.c_str(), sSymlink.c_str()))
	{
		kDebug (1, "failed: {} > {}: {}", sOrigin, sSymlink, strerror (errno));
		return false;
	}

	return true;

#endif

} // kCreateSymlink

//-----------------------------------------------------------------------------
bool kCreateHardlink(KStringViewZ sOrigin, KStringViewZ sHardlink)
//-----------------------------------------------------------------------------
{
#ifdef DEKAF2_HAS_STD_FILESYSTEM

	std::error_code ec;

	fs::create_hard_link(kToFilesystemPath(sOrigin), kToFilesystemPath(sHardlink), ec);

	if (ec)
	{
		kDebug(2, ec.message());
		return false;
	}

	return true;

#else

	if (::link(sOrigin.c_str(), sHardlink.c_str()))
	{
		kDebug (1, "failed: {} > {}: {}", sOrigin, sHardlink, strerror (errno));
		return false;
	}

	return true;

#endif

} // kCreateHardlink

//-----------------------------------------------------------------------------
bool kTouchFile(KStringViewZ sPath, int iMode /* = DEKAF2_MODE_CREATE_FILE */)
//-----------------------------------------------------------------------------
{
	// check if file exists
	if (kFileExists(sPath))
	{
#ifdef DEKAF2_HAS_STD_FILESYSTEM
		std::error_code ec;

		fs::last_write_time(kToFilesystemPath(sPath), fs::file_time_type::clock::now(), ec);

		if (ec)
		{
			kDebug(2, ec.message());
			return false;
		}
#else
		// try to manipulate the times with nanosecond precision
		if (::utimensat(AT_FDCWD, sPath.c_str(), nullptr, 0))
		{
			kDebug(1, "cannot touch '{}': {}", sPath, strerror(errno));
			return false;
		}
#endif
	}
	else
	{
		// Create a new file
		// we need to use a KOutFile here, as FILE* on Windows does not understand
		// UTF8 file names
		KOutFile File(sPath);

		if (!File.is_open())
		{
			// else we may miss a path component
			KString sDir = kDirname(sPath);

			if (kCreateDir(sDir))
			{
				File.open(sPath);

				if (!File.is_open())
				{
					// give up
					return false;
				}
			}
			else
			{
				return false;
			}
		}

		File.close();

		// the mode counts for every new file, not only for one in a new directory
		if (iMode != DEKAF2_MODE_CREATE_FILE)
		{
			return kChangeMode(sPath, iMode);
		}
	}

	return true;

} // kTouchFile

//-----------------------------------------------------------------------------
KUnixTime kGetLastMod(KStringViewZ sFilePath)
//-----------------------------------------------------------------------------
{
	KFileStat Stat(sFilePath);

	if (!Stat.Exists())
	{
		return KUnixTime(-1);  // <-- file doesn't exist
	}

	return Stat.ModificationTime();

} // kGetLastMod

//-----------------------------------------------------------------------------
bool kSetLastMod(KStringViewZ sFilePath, KUnixTime mtime)
//-----------------------------------------------------------------------------
{
#ifdef DEKAF2_HAS_STD_FILESYSTEM
	auto ftime = fs::file_time_type::clock::now()
	           + (chrono::system_clock::time_point(mtime) - chrono::system_clock::now());
	std::error_code ec;
	fs::last_write_time(kToFilesystemPath(sFilePath), ftime, ec);

	if (ec)
	{
		kDebug(2, "{}: {}", sFilePath, ec.message());
		return false;
	}

	return true;
#else
	struct timespec times[2];
	times[0].tv_sec  = 0;
	times[0].tv_nsec = UTIME_OMIT; // keep access time unchanged
	times[1].tv_sec  = mtime.to_time_t();
	times[1].tv_nsec = 0;

	if (::utimensat(AT_FDCWD, sFilePath.c_str(), times, 0) != 0)
	{
		kDebug(1, "cannot set modification time on '{}': {}", sFilePath, strerror(errno));
		return false;
	}

	return true;
#endif

} // kSetLastMod

//-----------------------------------------------------------------------------
size_t kFileSize(KStringViewZ sFilePath)
//-----------------------------------------------------------------------------
{
	KFileStat Stat(sFilePath);

	if (!Stat.IsFile())
	{
		return npos;  // <-- file doesn't exist or is not a regular file
	}

	return Stat.Size();

} // kFileSize

//-----------------------------------------------------------------------------
std::unique_ptr<KOutFile> kCreateFileWithBackup(KStringView sOrigname, KStringView sBackupExtension)
//-----------------------------------------------------------------------------
{
	std::unique_ptr<KOutFile> OutFile;

	if (sBackupExtension.empty())
	{
		kDebug(1, "backup extension is empty")
	}
	else if(sBackupExtension.find_first_of(detail::kUnsafeFileExtensionChars) != npos)
	{
		kDebug(1, "backup extension '{}' contains one of {}", sBackupExtension, detail::kUnsafeFileExtensionChars);
	}
	else
	{
		KString sFilename = sOrigname;

		// only rename files, not directories..
		if (kFileExists(sFilename))
		{
			KString sBakExt(1, '.');
			sBakExt += sBackupExtension;
			sFilename += sBakExt;

			while (kFileExists(sFilename))
			{
				sFilename += sBakExt;
			}

			while (sFilename.size() > sOrigname.size())
			{
				KString sLastname = sFilename.Left(sFilename.size() - sBakExt.size());
				kDebug(2, "renaming '{}' to '{}'", sLastname, sFilename);

				if (!kRename(sLastname, sFilename))
				{
					// rename failed, bail out
					return OutFile;
				}

				sFilename.erase(sFilename.end() - sBakExt.size(), sFilename.end());
			}
		}

		if (!kExists(sFilename))
		{
			OutFile = std::make_unique<KOutFile>(sFilename, std::ios::trunc);
		}

		if (OutFile && !OutFile->is_open())
		{
			kDebug(1, "cannot create file '{}'", sFilename);
			OutFile.reset();
		}
	}

	return OutFile;

} // kCreateFileWithBackup

namespace {

#ifdef DEKAF2_IS_UNIX

//-----------------------------------------------------------------------------
KFileType KFileTypeFromUnixMode(uint32_t mode)
//-----------------------------------------------------------------------------
{
	switch ((mode & S_IFMT))
	{
		case S_IFREG:
			return KFileType::FILE;

		case S_IFDIR:
			return KFileType::DIRECTORY;

		case S_IFLNK:
			return KFileType::SYMLINK;

		case S_IFSOCK:
			return KFileType::SOCKET;

		case S_IFIFO:
			return KFileType::PIPE;

		case S_IFBLK:
			return KFileType::BLOCK;

		case S_IFCHR:
			return KFileType::CHARACTER;

		default:
			return KFileType::UNKNOWN;
	}

	return KFileType::UNKNOWN;

} // KFileTypeFromUnixMode

#endif // of DEKAF2_IS_UNIX

#ifdef DEKAF2_HAS_STD_FILESYSTEM

//-----------------------------------------------------------------------------
KFileType KFileTypeFromStdFilesystem(fs::file_type ftype)
//-----------------------------------------------------------------------------
{
	switch (ftype)
	{
#ifdef DEKAF2_HAS_STD_FILESYSTEM
		case fs::file_type::block:
			return KFileType::BLOCK;
#endif
		case fs::file_type::none:
		case fs::file_type::not_found:
			return KFileType::UNEXISTING;

		case fs::file_type::character:
			return KFileType::CHARACTER;

		case fs::file_type::directory:
			return KFileType::DIRECTORY;

		case fs::file_type::fifo:
			return KFileType::PIPE;

		case fs::file_type::symlink:
			return KFileType::SYMLINK;

		case fs::file_type::regular:
			return KFileType::FILE;

		case fs::file_type::socket:
			return KFileType::SOCKET;

		default:
		case fs::file_type::unknown:
			return KFileType::UNKNOWN;
	}

	return KFileType::UNKNOWN;

} // KFileTypeFromStdFilesystem

#else // of DEKAF2_HAS_STD_FILESYSTEM

//-----------------------------------------------------------------------------
KFileType KFileTypeFromDirentry(uint8_t d_type)
//-----------------------------------------------------------------------------
{
	switch (d_type)
	{
		case DT_BLK:
			return KFileType::BLOCK;

		case DT_CHR:
			return KFileType::CHARACTER;

		case DT_DIR:
			return KFileType::DIRECTORY;

		case DT_FIFO:
			return KFileType::PIPE;

		case DT_LNK:
			return KFileType::SYMLINK;

		case DT_REG:
			return KFileType::FILE;

		case DT_SOCK:
			return KFileType::SOCKET;

		default:
		case DT_UNKNOWN:
			return KFileType::UNKNOWN;
	}

	return KFileType::UNKNOWN;

} // KFileTypeFromDirentry

#endif // of DEKAF2_HAS_STD_FILESYSTEM

} // end of anonymous namespace

//-----------------------------------------------------------------------------
KStringViewZ KFileType::Serialize() const
//-----------------------------------------------------------------------------
{
	switch (m_FType)
	{
		case UNEXISTING:
			return "unexisting";
		case FILE:
			return "file";
		case DIRECTORY:
			return "directory";
		case SYMLINK:
			return "symlink";
		case PIPE:
			return "pipe";
		case BLOCK:
			return "block";
		case CHARACTER:
			return "character";
		case SOCKET:
			return "socket";
		case UNKNOWN:
			return "unknown";
	}

	return "error";

} // Serialize

//-----------------------------------------------------------------------------
std::vector<KStringViewZ> KFileTypes::Serialize() const
//-----------------------------------------------------------------------------
{
	std::vector<KStringViewZ> Result;

	if (m_Types == 255)
	{
		Result.emplace_back("all");
	}
	else
	{
		uint8_t mask = 1;

		for (;;)
		{
			auto iMasked = m_Types & mask;

			if (iMasked != 0)
			{
				Result.push_back(KFileType(KFileType::FileType(iMasked)).Serialize());
			}

			if (mask >= KFileType::MAX)
			{
				break;
			}

			mask <<= 1;
		}
	}
	
	return Result;

} // Serialize

const KFileTypes KFileTypes::ALL = static_cast<KFileType::FileType>(255);

#ifdef DEKAF2_FILESTAT_USE_STAT
//-----------------------------------------------------------------------------
void KFileStat::FromStat(struct stat& StatStruct, bool bAddForSymlinks)
//-----------------------------------------------------------------------------
{
	// when this is called after a stat() that follows an initial lstat() of
	// which the file type was a symbolic link, we copy all of the values from
	// the link target EXCEPT the file type..
	m_inode = StatStruct.st_ino;
#if DEKAF2_IS_MACOS
	m_atime = KUnixTime(StatStruct.st_atimespec);
	m_mtime = KUnixTime(StatStruct.st_mtimespec);
	m_ctime = KUnixTime(StatStruct.st_ctimespec);
#elif _POSIX_C_SOURCE >= 200809L || _XOPEN_SOURCE >= 700
	m_atime = KUnixTime(StatStruct.st_atim);
	m_mtime = KUnixTime(StatStruct.st_mtim);
	m_ctime = KUnixTime(StatStruct.st_ctim);
#else
	m_atime = KUnixTime(StatStruct.st_atime);
	m_mtime = KUnixTime(StatStruct.st_mtime);
	m_ctime = KUnixTime(StatStruct.st_ctime);
#endif
	m_mode  = StatStruct.st_mode & ~S_IFMT;
	m_uid   = StatStruct.st_uid;
	m_gid   = StatStruct.st_gid;
	m_links = StatStruct.st_nlink;

	if (!bAddForSymlinks)
	{
		m_ftype = KFileTypeFromUnixMode(StatStruct.st_mode);
	}

	if (!IsDirectory())
	{
		m_size = StatStruct.st_size;
	}

} // FromStat

//-----------------------------------------------------------------------------
KFileStat::KFileStat(int iFileDescriptor)
//-----------------------------------------------------------------------------
{
	// use the good ole fstat() system call, it fetches all information with one call

	struct stat StatStruct;

	if (!fstat(iFileDescriptor, &StatStruct))
	{
		FromStat(StatStruct, false);
	}
	else if (errno != ENOENT)
	{
		// only log errors other than not existing (that is expected)
		SetError(kFormat("failed: {}: {}", iFileDescriptor, strerror(errno)));
	}

} // ctor
#endif

#ifdef DEKAF2_IS_WINDOWS
namespace {

//-----------------------------------------------------------------------------
// a handle for reading the attributes of a file or directory, closed when the scope ends
class AttributeHandle
//-----------------------------------------------------------------------------
{
public:
	// with bOpenReparsePoint a symbolic link or junction is opened itself, not its target
	AttributeHandle(const std::wstring& wsPath, bool bOpenReparsePoint)
	: m_hFile(::CreateFileW(wsPath.c_str(),
	                        // an access for the attributes only is not checked against the
	                        // share modes of other handles on the file
	                        FILE_READ_ATTRIBUTES,
	                        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
	                        nullptr,
	                        OPEN_EXISTING,
	                        // FILE_FLAG_BACKUP_SEMANTICS is needed to open a directory
	                        FILE_FLAG_BACKUP_SEMANTICS | (bOpenReparsePoint ? FILE_FLAG_OPEN_REPARSE_POINT : 0),
	                        nullptr))
	{
	}
	~AttributeHandle() { if (IsOpen()) ::CloseHandle(m_hFile); }
	AttributeHandle(const AttributeHandle&) = delete;
	AttributeHandle& operator=(const AttributeHandle&) = delete;
	bool   IsOpen() const { return m_hFile != INVALID_HANDLE_VALUE; }
	HANDLE Get()    const { return m_hFile; }

private:
	HANDLE m_hFile;

}; // AttributeHandle

//-----------------------------------------------------------------------------
/// converts a Windows file time (100 ns ticks since 1601-01-01) into a KUnixTime
KUnixTime FromWindowsTicks(int64_t iTicks)
//-----------------------------------------------------------------------------
{
	// the count of 100 ns ticks from 1601-01-01 to 1970-01-01
	constexpr int64_t iUnixEpochTicks = 116444736000000000LL;

	using WindowsTicks = chrono::duration<int64_t, std::ratio<1, 10000000>>;

	return KUnixTime(chrono::system_clock::time_point(
		chrono::duration_cast<chrono::system_clock::duration>(WindowsTicks(iTicks - iUnixEpochTicks))));

} // FromWindowsTicks

//-----------------------------------------------------------------------------
int64_t FromFileTime(const FILETIME& FileTime)
//-----------------------------------------------------------------------------
{
	return static_cast<int64_t>((static_cast<uint64_t>(FileTime.dwHighDateTime) << 32) | FileTime.dwLowDateTime);

} // FromFileTime

//-----------------------------------------------------------------------------
/// sets type, size and access mode from the file attributes - a read-only file has no
/// write permissions, all others have all permissions, as with std::filesystem
void SetFromAttributes(KFileStat& Stat, DWORD dwAttributes, uint64_t iSize)
//-----------------------------------------------------------------------------
{
	bool bIsDirectory = (dwAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;

	Stat.SetType(bIsDirectory ? KFileType::DIRECTORY : KFileType::FILE);
	Stat.SetSize(bIsDirectory ? 0 : static_cast<std::size_t>(iSize));
	Stat.SetAccessMode((dwAttributes & FILE_ATTRIBUTE_READONLY) ? 0555 : 0777);

} // SetFromAttributes

//-----------------------------------------------------------------------------
/// sets the times - file systems that do not keep a time report it as 0, which is
/// replaced by the modification time
void SetTimes(KFileStat& Stat, int64_t iAccessTime, int64_t iWriteTime, int64_t iChangeTime)
//-----------------------------------------------------------------------------
{
	Stat.SetModificationTime(FromWindowsTicks(iWriteTime));
	Stat.SetAccessTime      (FromWindowsTicks(iAccessTime ? iAccessTime : iWriteTime));
	Stat.SetChangeTime      (FromWindowsTicks(iChangeTime ? iChangeTime : iWriteTime));

} // SetTimes

//-----------------------------------------------------------------------------
/// reads the status of an open file into Stat
/// @return 0, or the Win32 error code
DWORD ReadFileStat(HANDLE hFile, KFileStat& Stat)
//-----------------------------------------------------------------------------
{
	BY_HANDLE_FILE_INFORMATION Info;
	FILE_BASIC_INFO            Basic;

	if (!::GetFileInformationByHandle(hFile, &Info) ||
	    !::GetFileInformationByHandleEx(hFile, FileBasicInfo, &Basic, static_cast<DWORD>(sizeof(Basic))))
	{
		return ::GetLastError();
	}

	SetFromAttributes(Stat, Info.dwFileAttributes, (static_cast<uint64_t>(Info.nFileSizeHigh) << 32) | Info.nFileSizeLow);

	// on ReFS the file index is only the lower half of the 128 bit file ID - FILE_ID_INFO
	// with the full ID needs a Windows 8 target, and dekaf2 builds for Vista
	Stat.SetInode((static_cast<uint64_t>(Info.nFileIndexHigh) << 32) | Info.nFileIndexLow);
	Stat.SetLinks(static_cast<uint16_t>(Info.nNumberOfLinks));

	// the ChangeTime changes with every change of the data or the metadata, like the POSIX
	// ctime. The CreationTime is no replacement: file tunneling restores the creation time
	// of a file that is deleted and created again under the same name within 15 seconds.
	SetTimes(Stat, Basic.LastAccessTime.QuadPart, Basic.LastWriteTime.QuadPart, Basic.ChangeTime.QuadPart);

	return 0;

} // ReadFileStat

//-----------------------------------------------------------------------------
/// reads the status of a file that cannot be opened even for its attributes (like
/// pagefile.sys) - without a file index, a link count, and a change time, and for a
/// symbolic link with the values of the link itself
/// @return 0, or the Win32 error code
DWORD ReadFileStatWithoutHandle(const std::wstring& wsPath, KFileStat& Stat)
//-----------------------------------------------------------------------------
{
	WIN32_FILE_ATTRIBUTE_DATA Data;

	if (!::GetFileAttributesExW(wsPath.c_str(), GetFileExInfoStandard, &Data))
	{
		return ::GetLastError();
	}

	SetFromAttributes(Stat, Data.dwFileAttributes, (static_cast<uint64_t>(Data.nFileSizeHigh) << 32) | Data.nFileSizeLow);
	SetTimes(Stat, FromFileTime(Data.ftLastAccessTime), FromFileTime(Data.ftLastWriteTime), 0);

	return 0;

} // ReadFileStatWithoutHandle

// the reparse tag of a unix domain socket, IO_REPARSE_TAG_AF_UNIX - older SDKs miss it
constexpr DWORD ReparseTagAFUnix = 0x80000023;

//-----------------------------------------------------------------------------
/// returns the reparse tag of hFile, opened with FILE_FLAG_OPEN_REPARSE_POINT, or 0
/// if it is no reparse point
DWORD ReparseTag(HANDLE hFile)
//-----------------------------------------------------------------------------
{
	FILE_ATTRIBUTE_TAG_INFO Tag;

	if (::GetFileInformationByHandleEx(hFile, FileAttributeTagInfo, &Tag, static_cast<DWORD>(sizeof(Tag)))
	    && (Tag.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
	{
		return Tag.ReparseTag;
	}

	return 0;

} // ReparseTag

//-----------------------------------------------------------------------------
/// returns true if the reparse tag is the one of a symbolic link or a junction
bool IsLink(DWORD dwReparseTag)
//-----------------------------------------------------------------------------
{
	return dwReparseTag == IO_REPARSE_TAG_SYMLINK || dwReparseTag == IO_REPARSE_TAG_MOUNT_POINT;

} // IsLink

//-----------------------------------------------------------------------------
/// returns true if the Win32 error code means that the file does not exist
bool IsNotFound(DWORD dwError)
//-----------------------------------------------------------------------------
{
	switch (dwError)
	{
		case ERROR_FILE_NOT_FOUND:
		case ERROR_PATH_NOT_FOUND:
		case ERROR_INVALID_NAME:
		case ERROR_INVALID_DRIVE:
		case ERROR_BAD_NETPATH:
		case ERROR_BAD_NET_NAME:
			return true;

		default:
			return false;
	}

} // IsNotFound

} // end of anonymous namespace
#endif

//-----------------------------------------------------------------------------
KFileStat::KFileStat(const KStringViewZ sFilename, bool bDetectSymlinks)
//-----------------------------------------------------------------------------
{
#ifdef DEKAF2_FILESTAT_USE_STAT

	struct stat StatStruct;

	if (bDetectSymlinks)
	{
		if (::lstat(sFilename.c_str(), &StatStruct))
		{
			if (errno != ENOENT)
			{
				// only log errors other than not existing (that is expected)
				SetErrnoError(sFilename);
			}
			return;
		}

		FromStat(StatStruct, false);

		if (!IsSymlink())
		{
			// this is not a symlink, so do not get additional data
			return;
		}
	}

	if (::stat(sFilename.c_str(), &StatStruct))
	{
		if (errno != ENOENT)
		{
			// only log errors other than not existing (that is expected)
			SetErrnoError(sFilename);
		}
		return;
	}

	FromStat(StatStruct, bDetectSymlinks);

#elif defined(DEKAF2_IS_WINDOWS)

	auto  wsFilename = kutf::Convert<std::wstring>(sFilename);
	DWORD dwError;

	{
		// with bDetectSymlinks the link itself is opened (like lstat()), otherwise its target (like stat())
		AttributeHandle File(wsFilename, bDetectSymlinks);

		dwError = File.IsOpen() ? ReadFileStat(File.Get(), *this) : ::GetLastError();

		DWORD dwReparseTag = (dwError == 0 && bDetectSymlinks) ? ReparseTag(File.Get()) : 0;

		if (dwReparseTag == ReparseTagAFUnix)
		{
			SetType(KFileType::SOCKET);
		}
		else if (IsLink(dwReparseTag))
		{
			// like stat() after lstat(): the type stays the link, all other values are
			// those of the target - a link to a missing target keeps its own values
			AttributeHandle Target(wsFilename, false);

			if (Target.IsOpen())
			{
				ReadFileStat(Target.Get(), *this);
			}

			SetType(KFileType::SYMLINK);
		}
	}

	if (dwError != 0 && !IsNotFound(dwError))
	{
		// a unix domain socket cannot be opened as a file, only the reparse point
		// that represents it
		AttributeHandle Socket(wsFilename, true);

		if (Socket.IsOpen() && ReparseTag(Socket.Get()) == ReparseTagAFUnix && ReadFileStat(Socket.Get(), *this) == 0)
		{
			SetType(KFileType::SOCKET);
			dwError = 0;
		}
	}

	if (dwError != 0 && !IsNotFound(dwError))
	{
		// some files cannot be opened even for their attributes, like pagefile.sys
		dwError = ReadFileStatWithoutHandle(wsFilename, *this);
	}

	if (dwError != 0 && !IsNotFound(dwError))
	{
		// only log errors other than not existing (that is expected)
		SetError(kFormat("{}: {}", sFilename, std::system_category().message(static_cast<int>(dwError))));
	}

	// we have no means to query user or group ID..

#else

	SetError("no implementation available for this environment");

#endif

} // KFileStat

//-----------------------------------------------------------------------------
KFileStat& KFileStat::SetDefaults()
//-----------------------------------------------------------------------------
{
	KUnixTime tNow { 0 };

	if (ModificationTime() == KUnixTime(0))
	{
		tNow = KUnixTime::now();
		SetModificationTime(tNow);
	}
	else
	{
		tNow = ModificationTime();
	}

	if (AccessTime() == KUnixTime(0))
	{
		SetAccessTime(tNow);
	}

	if (ChangeTime() == KUnixTime(0))
	{
		SetChangeTime(tNow);
	}

	if (UID() == 0)
	{
		SetUID(kGetUid());
	}

	if (GID() == 0)
	{
		SetGID(kGetGid());
	}

	if (Type() == KFileType::UNEXISTING)
	{
		SetType(KFileType::FILE);
	}

	if (AccessMode() == 0)
	{
		if (IsDirectory())
		{
			SetAccessMode(DEKAF2_MODE_CREATE_DIR);
		}
		else
		{
			SetAccessMode(DEKAF2_MODE_CREATE_FILE);
		}
	}

	return *this;

} // SetDefaults

// don't test KFileStat if its base class KErrorBase is not nothrow_move_constructible
// (this is the case with a combination of old clang and some libstdc++)
static_assert(!std::is_nothrow_move_constructible<KErrorBase>::value || std::is_nothrow_move_constructible<KFileStat>::value,
			  "KFileStat is intended to be nothrow move constructible, but is not!");

const KFileStat KDirectory::DirEntry::s_EmptyStat;


//-----------------------------------------------------------------------------
KDirectory::DirEntry::DirEntry(KStringView BasePath, KStringView Name, KFileType Type)
//-----------------------------------------------------------------------------
: m_Type(Type)
{
	if (!BasePath.empty())
	{
		BasePath.TrimRight(detail::kAllowedDirSep);
		m_Path = BasePath;
		m_Path += kDirSep;
	}
	m_iFilenameStartsAt = m_Path.size();
	m_Path += Name;

} // DirEntry ctor

//-----------------------------------------------------------------------------
const KFileStat& KDirectory::DirEntry::FileStat() const
//-----------------------------------------------------------------------------
{
	if (!m_Stat)
	{
		if (!m_Path.empty())
		{
			m_Stat = std::make_unique<KFileStat>(m_Path);
			// copy the entry type from the direntry type, it knows if
			// this is a regular file or a symlink - KFileStat() would not..
			m_Stat->SetType(Type());
		}
		else
		{
			return s_EmptyStat;
		}
	}

	return *m_Stat;

} // FileStat

static_assert(std::is_nothrow_move_constructible<KDirectory::DirEntry>::value,
			  "KDirectory::DirEntry is intended to be nothrow move constructible, but is not!");


const KDirectory::DirEntry KDirectory::s_Empty;

//-----------------------------------------------------------------------------
void KDirectory::clear()
//-----------------------------------------------------------------------------
{
	ClearError();
	m_DirEntries.clear();

} // clear

//-----------------------------------------------------------------------------
size_t KDirectory::Open(KStringViewZ sDirectory, KFileTypes Types, bool bRecursive, bool bClear)
//-----------------------------------------------------------------------------
{
	if (bClear)
	{
		clear();
	}

	if (sDirectory.empty())
	{
		SetError("directory name is empty");
		return 0;
	}

#if DEKAF2_HAS_STD_FILESYSTEM

	std::error_code ec;

	for (const auto& Entry : fs::directory_iterator(kToFilesystemPath(sDirectory), ec))
	{
		if (ec)
		{
			SetError(kFormat("{}: {}", sDirectory, ec.message()));
			break;
		}

		fs::file_type ftype = Entry.symlink_status(ec).type();

		if (ec)
		{
			SetError(kFormat("{}: {}", sDirectory, ec.message()));
			break;
		}

		KFileType FT(KFileTypeFromStdFilesystem(ftype));

		if (Types.contains(FT))
		{
			m_DirEntries.emplace_back(sDirectory, Entry.path().filename().string(), FT);
		}

		if (bRecursive && Entry.symlink_status().type() == fs::file_type::directory)
		{
			// remove trailing dir separators
			KStringView sDir = sDirectory;
			sDir.TrimRight(detail::kAllowedDirSep);
			// recurse through the subdirectories
			Open(kFormat("{}{}{}", sDir, kDirSep, Entry.path().filename().string()), Types, true, false);
		}
	}

#else

	auto d = ::opendir(sDirectory.c_str());

	if (d)
	{
		struct dirent* dir;

		while ((dir = ::readdir(d)) != nullptr)
		{
			// convert d_name immediately into a string view, as std::format()
			// would otherwise print the char array _including_ all trailing
			// bytes after the nul
#ifdef DEKAF2_IS_OSX
			KString sName(dir->d_name, dir->d_namlen);
#else
			KString sName(dir->d_name);
#endif
			// exclude . and .. as std::filesystem excludes them, too
			if (sName != "." && sName != "..")
			{
				KFileType FT = KFileTypeFromDirentry(dir->d_type);

				if (Types.contains(FT))
				{
					m_DirEntries.emplace_back(sDirectory, sName, FT);
				}

				if (bRecursive && dir->d_type == DT_DIR)
				{
					// remove trailing dir separators
					KStringView sDir = sDirectory;
					sDir.TrimRight(detail::kAllowedDirSep);
					// recurse through the subdirectories
					Open(kFormat("{}{}{}", sDir, kDirSep, sName), Types, true, false);
				}
			}
		}
		::closedir(d);
	}
	else
	{
		SetError(kFormat("could not open directory: {}", sDirectory));
	}

#endif

	return size();

} // Open

//-----------------------------------------------------------------------------
void KDirectory::RemoveHidden()
//-----------------------------------------------------------------------------
{
	// erase-remove idiom..
	kEraseRemoveIf(m_DirEntries, [](const DirEntries::value_type& elem)
	{
		return elem.Filename().empty() || elem.Filename().front() == '.';
	});

} // RemoveHidden

//-----------------------------------------------------------------------------
void KDirectory::RemoveAppleResourceFiles()
//-----------------------------------------------------------------------------
{
	// erase-remove idiom..
	kEraseRemoveIf(m_DirEntries, [](const DirEntries::value_type& elem)
	{
		return elem.Filename().starts_with("._");
	});

} // RemoveAppleResourceFiles

//-----------------------------------------------------------------------------
size_t KDirectory::Match(KFileTypes Types, bool bRemoveMatches)
//-----------------------------------------------------------------------------
{
	size_t iMatched { 0 };

	// erase-remove idiom..
	kEraseRemoveIf(m_DirEntries, [&iMatched, Types, bRemoveMatches](const DirEntries::value_type& elem)
	{
		bool bMatches = (Types.contains(elem.Type()));

		if (bMatches)
		{
			++iMatched;
		}

		return bRemoveMatches == bMatches;
	});

	return iMatched;

} // Match

//-----------------------------------------------------------------------------
size_t KDirectory::Match(KStringView sRegex, bool bRemoveMatches)
//-----------------------------------------------------------------------------
{
	KRegex Regex(sRegex);

	size_t iMatched { 0 };

	// erase-remove idiom..
	kEraseRemoveIf(m_DirEntries, [&Regex, &iMatched, bRemoveMatches](const DirEntries::value_type& elem)
	{
		bool bMatches = Regex.Matches(KStringView(elem.Filename()));

		if (bMatches)
		{
			++iMatched;
		}

		return bRemoveMatches == bMatches;
	});

	return iMatched;

} // Match

//-----------------------------------------------------------------------------
size_t KDirectory::WildCardMatch(KStringView sWildCard, bool bRemoveMatches)
//-----------------------------------------------------------------------------
{
	return Match(kWildCard2Regex(sWildCard), bRemoveMatches);

} // WildCardMatch

//-----------------------------------------------------------------------------
KDirectory::const_iterator KDirectory::Find(KStringView sWildCard) const
//-----------------------------------------------------------------------------
{
	KRegex Regex(kWildCard2Regex(sWildCard));

	for (auto it = cbegin(); it != cend(); ++it)
	{
		if (Regex.Matches(it->Filename()))
		{
			return it;
		}
	}

	return end();

} // Find

//-----------------------------------------------------------------------------
void KDirectory::Sort(SortBy SortBy, bool bReverse)
//-----------------------------------------------------------------------------
{
	switch (SortBy)
	{
		case SortBy::NAME:
			if (!bReverse)
			{
				std::sort(m_DirEntries.begin(), m_DirEntries.end(), [](const DirEntry& left, const DirEntry& right)
				{
					return left.Path() < right.Path();
				});
			}
			else
			{
				std::sort(m_DirEntries.begin(), m_DirEntries.end(), [](const DirEntry& left, const DirEntry& right)
				{
					return left.Path() > right.Path();
				});
			}
			break;

		case SortBy::SIZE:
			if (!bReverse)
			{
				std::sort(m_DirEntries.begin(), m_DirEntries.end(), [](const DirEntry& left, const DirEntry& right)
				{
					return left.Size() < right.Size();
				});
			}
			else
			{
				std::sort(m_DirEntries.begin(), m_DirEntries.end(), [](const DirEntry& left, const DirEntry& right)
				{
					return left.Size() > right.Size();
				});
			}
			break;

		case SortBy::DATE:
			if (!bReverse)
			{
				std::sort(m_DirEntries.begin(), m_DirEntries.end(), [](const DirEntry& left, const DirEntry& right)
				{
					return left.ModificationTime() < right.ModificationTime();
				});
			}
			else
			{
				std::sort(m_DirEntries.begin(), m_DirEntries.end(), [](const DirEntry& left, const DirEntry& right)
				{
					return left.ModificationTime() > right.ModificationTime();
				});
			}
			break;

		case SortBy::UID:
			if (!bReverse)
			{
				std::sort(m_DirEntries.begin(), m_DirEntries.end(), [](const DirEntry& left, const DirEntry& right)
				{
					return left.UID() < right.UID();
				});
			}
			else
			{
				std::sort(m_DirEntries.begin(), m_DirEntries.end(), [](const DirEntry& left, const DirEntry& right)
				{
					return left.UID() > right.UID();
				});
			}
			break;

		case SortBy::GID:
			if (!bReverse)
			{
				std::sort(m_DirEntries.begin(), m_DirEntries.end(), [](const DirEntry& left, const DirEntry& right)
				{
					return left.GID() < right.GID();
				});
			}
			else
			{
				std::sort(m_DirEntries.begin(), m_DirEntries.end(), [](const DirEntry& left, const DirEntry& right)
				{
					return left.GID() > right.GID();
				});
			}
			break;
	}

} // Sort

//-----------------------------------------------------------------------------
const KDirectory::DirEntry& KDirectory::at(size_type pos) const noexcept
//-----------------------------------------------------------------------------
{
	return (pos < size()) ? m_DirEntries[pos] : s_Empty;
}

//-----------------------------------------------------------------------------
const KDirectory::DirEntry& KDirectory::front() const noexcept
//-----------------------------------------------------------------------------
{
	return (!empty()) ? m_DirEntries.front() : s_Empty;
}

//-----------------------------------------------------------------------------
const KDirectory::DirEntry& KDirectory::back() const noexcept
//-----------------------------------------------------------------------------
{
	return (!empty()) ? m_DirEntries.back() : s_Empty;
}

//-----------------------------------------------------------------------------
KDirectory::iterator KDirectory::insert(const_iterator pos, value_type File)
//-----------------------------------------------------------------------------
{
	if (pos > end())
	{
		pos = end();
	}
	else if (pos < begin())
	{
		pos = begin();
	}

	return m_DirEntries.insert(pos, std::move(File));

} // insert

//-----------------------------------------------------------------------------
void KDirectory::append(KDirectory Directory)
//-----------------------------------------------------------------------------
{
	for (auto& File : Directory)
	{
		m_DirEntries.insert(end(), std::move(File));
	}

} // append

//-----------------------------------------------------------------------------
KDirectory::iterator KDirectory::erase(iterator pos)
//-----------------------------------------------------------------------------
{
	if (pos > end())
	{
		return end();
	}
	else if (pos < begin())
	{
		return end();
	}

	return m_DirEntries.erase(pos);

} // erase

//-----------------------------------------------------------------------------
KDirectory::iterator KDirectory::erase(const_iterator pos)
//-----------------------------------------------------------------------------
{
	if (pos > end())
	{
		return end();
	}
	else if (pos < begin())
	{
		return end();
	}

	return m_DirEntries.erase(pos);

} // erase

//-----------------------------------------------------------------------------
KDirectory::iterator KDirectory::erase(const_iterator first, const_iterator last)
//-----------------------------------------------------------------------------
{
	if (first > end())
	{
		return end();
	}
	else if (first < begin())
	{
		return end();
	}

	if (last > end())
	{
		return end();
	}
	else if (last < begin())
	{
		return end();
	}

	if (first >= last)
	{
		return end();
	}

	return m_DirEntries.erase(first, last);

} // erase

//-----------------------------------------------------------------------------
KDirectory::iterator KDirectory::erase(iterator first, iterator last)
//-----------------------------------------------------------------------------
{
	if (first > end())
	{
		return end();
	}
	else if (first < begin())
	{
		return end();
	}

	if (last > end())
	{
		return end();
	}
	else if (last < begin())
	{
		return end();
	}

	if (first >= last)
	{
		return end();
	}

	return m_DirEntries.erase(first, last);

} // erase

// don't test KDirectory if its base class KErrorBase is not nothrow_move_constructible
// (this is the case with a combination of old clang and some libstdc++)
static_assert(!std::is_nothrow_move_constructible<KErrorBase>::value || std::is_nothrow_move_constructible<KDirectory>::value,
			  "KDirectory is intended to be nothrow move constructible, but is not!");

//-----------------------------------------------------------------------------
void KDiskStat::clear()
//-----------------------------------------------------------------------------
{
	m_Free       = 0;
	m_Total      = 0;
	m_Used       = 0;
	m_SystemFree = 0;

	ClearError();

} // clear

//-----------------------------------------------------------------------------
KFilesystemLocation kGetFilesystemLocation(KStringViewZ sPath)
//-----------------------------------------------------------------------------
{
#if DEKAF2_IS_WINDOWS

	std::array<wchar_t, MAX_PATH + 1> Volume;

	if (!::GetVolumePathNameW(kutf::Convert<std::wstring>(sPath).c_str(), Volume.data(), static_cast<DWORD>(Volume.size())))
	{
		return KFilesystemLocation::Unknown;
	}

	switch (::GetDriveTypeW(Volume.data()))
	{
		case DRIVE_REMOTE:
			return KFilesystemLocation::Network;

		case DRIVE_UNKNOWN:
		case DRIVE_NO_ROOT_DIR:
			return KFilesystemLocation::Unknown;

		default:
			return KFilesystemLocation::Local;
	}

#elif DEKAF2_IS_MACOS

	struct statfs Info;

	if (::statfs(sPath.c_str(), &Info) != 0)
	{
		return KFilesystemLocation::Unknown;
	}

	return (Info.f_flags & MNT_LOCAL) ? KFilesystemLocation::Local : KFilesystemLocation::Network;

#else

	struct statfs Info;

	if (::statfs(sPath.c_str(), &Info) != 0)
	{
		return KFilesystemLocation::Unknown;
	}

	// The numbers of linux/magic.h, and of the own headers of the filesystems that are
	// not listed there. Only what is known to be local counts as local: a filesystem
	// that is missing here is then compared too often, and not too rarely.
	switch (static_cast<uint32_t>(Info.f_type))
	{
		case 0x0000EF53: // ext2, ext3, ext4
		case 0x58465342: // XFS
		case 0x9123683E: // Btrfs
		case 0x2FC12FC1: // ZFS
		case 0xCA451A4E: // bcachefs
		case 0xF2F52010: // F2FS
		case 0x3153464A: // JFS
		case 0x52654973: // ReiserFS
		case 0x00003434: // NILFS
		case 0x01021994: // tmpfs
		case 0x858458F6: // ramfs
		case 0x794C7630: // overlayfs
		case 0x61756673: // aufs
		case 0x0000F15F: // eCryptfs
		case 0x73717368: // squashfs
		case 0xE0F5E1E2: // EROFS
		case 0x28CD3D45: // cramfs
		case 0x00009660: // ISO 9660
		case 0x15013346: // UDF
		case 0x00004D44: // FAT
		case 0x2011BAB0: // exFAT
		case 0x5346544E: // NTFS
		case 0x7366746E: // NTFS, the driver ntfs3
		case 0x00004244: // HFS
		case 0x0000482B: // HFS+
		case 0x00004858: // HFSX
			return KFilesystemLocation::Local;

		case 0x00006969: // NFS
		case 0x0000517B: // SMB
		case 0xFF534D42: // CIFS
		case 0xFE534D42: // SMB 2 and 3
		case 0x00C36400: // Ceph
		case 0x01021997: // 9p
		case 0x5346414F: // OpenAFS
		case 0x6B414653: // AFS of the kernel
		case 0x73757245: // Coda
		case 0x0000564C: // NCP
		case 0x47504653: // GPFS
		case 0x0BD00BD0: // Lustre
		case 0x19830326: // BeeGFS
		case 0x7461636F: // OCFS2
		case 0x01161970: // GFS2
		case 0x786F4256: // shared folders of VirtualBox
			return KFilesystemLocation::Network;

		default:
			// also FUSE: all of its filesystems have one number, whatever is behind
			return KFilesystemLocation::Unknown;
	}

#endif

} // kGetFilesystemLocation

//-----------------------------------------------------------------------------
KDiskStat& KDiskStat::Check(KStringViewZ sPath)
//-----------------------------------------------------------------------------
{
	clear();

#if DEKAF2_HAS_STD_FILESYSTEM

	std::error_code ec;

	auto fsinfo = fs::space(kToFilesystemPath(sPath), ec);

	if (ec)
	{
		SetError(kFormat("cannot read file system status: {}", ec.message()));
		return *this;
	}

	m_Total       = fsinfo.capacity;
	m_Free        = fsinfo.available;
	m_SystemFree  = fsinfo.free;
	m_Used        = m_Total - m_SystemFree;

#else

	struct statvfs fsinfo;

	if (::statvfs(sPath.c_str(), &fsinfo))
	{
		SetError(kFormat("cannot read file system status: {}", strerror(errno)));
		return *this;
	}

	auto bsize     = static_cast<uint64_t>(fsinfo.f_frsize);
	m_Total        = bsize * fsinfo.f_blocks;
	m_Free         = bsize * fsinfo.f_bavail;
	m_SystemFree   = bsize * fsinfo.f_bfree;
	m_Used         = m_Total - m_SystemFree;

#endif // HAS STD FILESYSTEM

#ifdef DEKAF2_IS_UNIX

	if (m_Total == 0 || m_Free == 0)
	{
		// use a call to df, this is probably a file system that is not supported by
		// statvfs() like FAT..
		KString sCmd;
#ifdef DEKAF2_IS_OSX
		// OSX df outputs in 512 byte blocks, and we cannot change that
		sCmd.Format("df \"{}\"", sPath);
#else
		// Linux has it at 1k, and we set it also explicitly
		sCmd.Format("df -B 1024 \"{}\"", sPath);
#endif
		KInShell Shell(sCmd);

		// we expect two lines:
		// a) OSX
		// Filesystem   512-blocks      Used Available Capacity iused               ifree %iused  Mounted on
		// /dev/disk1s1  976490568 113271256 852397240    12%  891979 9223372036853883828    0%   /
		// b) Linux
		// Filesystem     1K-blocks    Used Available Use% Mounted on
		// /dev/sda1         82043328 8179584  69636776  11% /

		KString sLine;
		for (int i = 0; i < 2; ++i)
		{
			if (!Shell.ReadLine(sLine))
			{
				SetError("cannot read df output");
				return *this;
			}
		}

		auto Words = sLine.Split(" \t");

		static constexpr size_t MIN_DF_WORDS = 6;

		if (Words.size() < MIN_DF_WORDS)
		{
			SetError(kFormat("unexpected output format: {}", sLine));
			return *this;
		}

#ifdef DEKAF2_IS_OSX
		enum { iBlock = 512 };
#else
		enum { iBlock = 1024 };
#endif

		m_Total      = iBlock * Words[1].UInt64();
		m_Used       = iBlock * Words[2].UInt64();
		m_Free       = iBlock * Words[3].UInt64();
		m_SystemFree = m_Free;
	}

#endif // DEKAF2_IS_UNIX

	return *this;

} // Check

namespace {

//-----------------------------------------------------------------------------
bool IntWriteFile(KStringViewZ sPath, std::ios_base::openmode OpenMode, KStringView sContents, int iMode)
//-----------------------------------------------------------------------------
{
#ifndef DEKAF2_IS_WINDOWS
	// When a caller requests a specific mode (e.g. 0600 for a private key), create
	// the file with that mode applied ATOMICALLY at open() time, rather than opening
	// at the umask default and chmod()-ing afterwards.
	// On a fresh create, open(O_CREAT, iMode) yields exactly iMode (the bits we set
	// have no group/other component for secrets); fchmod() then also enforces the
	// mode if the file already existed (open() only applies the mode on creation).
	// O_NOFOLLOW (truncating writes only) refuses a pre-planted symlink at the path
	// for these sensitive writes; append writes keep following symlinks so a
	// legitimately symlinked target (e.g. a history file) is not broken.
	// This does not apply for Windows, which has a ACL based protection model.
	if (iMode != DEKAF2_MODE_CREATE_FILE)
	{
		const bool bAppend = (OpenMode & std::ios_base::app) != 0;
		int flags = O_WRONLY | O_CREAT | (bAppend ? O_APPEND : (O_TRUNC | O_NOFOLLOW));

		int fd = ::open(sPath.c_str(), flags, static_cast<mode_t>(iMode));
		if (fd < 0)
		{
			kDebug(1, "cannot open file: {}: {}", sPath, strerror(errno));
			return false;
		}

		// enforce the requested mode. open(O_CREAT, iMode) already applied it on a fresh
		// create, but if open() reused a pre-existing inode (O_TRUNC / O_APPEND) only
		// this fchmod() narrows it. If we cannot set the mode, do NOT write potentially
		// secret contents into a file that may be wider than requested: fail closed.
		if (::fchmod(fd, static_cast<mode_t>(iMode)) != 0)
		{
			kDebug(1, "cannot set mode on file: {}: {}", sPath, strerror(errno));
			::close(fd);
			return false;
		}

		bool        bOK = true;
		const char* p   = sContents.data();
		std::size_t n   = sContents.size();

		while (n != 0)
		{
			ssize_t iWritten = ::write(fd, p, n);
			if (iWritten < 0)
			{
				if (errno == EINTR) continue;
				kDebug(1, "cannot write file: {}: {}", sPath, strerror(errno));
				bOK = false;
				break;
			}
			p += iWritten;
			n -= static_cast<std::size_t>(iWritten);
		}

		// a close() error after a successful write can signal lost data (deferred
		// write-back failures surface here on some filesystems), so fold it into bOK.
		if (::close(fd) != 0 && bOK)
		{
			kDebug(1, "error closing file: {}: {}", sPath, strerror(errno));
			bOK = false;
		}
		return bOK;
	}
#endif

	KOutFile file(sPath, OpenMode);

	if (!file.is_open())
	{
		kDebug(1, "cannot open file: {}", sPath);
		return false;
	}

	if (iMode != DEKAF2_MODE_CREATE_FILE)
	{
		if (!kChangeMode (sPath, iMode))
		{
			return false;
		}

	}

	if (!file.Write(sContents).Good())
	{
		return false;
	}

	return true;

} // IntWriteFile

} // end of anonymous namespace

//-----------------------------------------------------------------------------
bool kWriteFile (KStringViewZ sPath, KStringView sContents, int iMode /* = DEKAF2_MODE_CREATE_FILE */)
//-----------------------------------------------------------------------------
{
	return IntWriteFile(sPath, std::ios_base::trunc, sContents, iMode);

} // kWriteFile

//-----------------------------------------------------------------------------
bool kAppendFile (KStringViewZ sPath, KStringView sContents, int iMode /* = DEKAF2_MODE_CREATE_FILE */)
//-----------------------------------------------------------------------------
{
	return IntWriteFile(sPath, std::ios_base::app, sContents, iMode);

} // kAppendFile

//-----------------------------------------------------------------------------
bool kResizeFile (KStringViewZ sPath, std::size_t iNewSize)
//-----------------------------------------------------------------------------
{
#if DEKAF2_HAS_STD_FILESYSTEM

	std::error_code ec;

	fs::resize_file(kToFilesystemPath(sPath), iNewSize, ec);

	if (ec)
	{
		kDebug(2, ec.message());
		return false;
	}

	return true;

#elif DEKAF2_IS_UNIX

	auto iResult = ::truncate(sPath.c_str(), static_cast<::off_t>(iNewSize));

	if (iResult)
	{
		kDebug(1, ::strerror(errno));
		return false;
	}

	return true;

#endif

	return false;

} // kResizeFile

//-----------------------------------------------------------------------------
bool kReadTextFile (KStringViewZ sPath, KStringRef& sContents, bool bToUnixLineFeeds/*=true*/, std::size_t iMaxRead/*=npos*/)
//-----------------------------------------------------------------------------
{
	kDebug (2, sPath);

	if (!kReadAll(sPath, sContents, iMaxRead))
	{
		return false;
	}

	if (bToUnixLineFeeds)
	{
		kReplace(sContents, "\r\n","\n"); // DOS -> UNIX
	}
	
	return true;

} // kReadTextFile

//-----------------------------------------------------------------------------
bool kReadBinaryFile (KStringViewZ sPath, KStringRef& sContents, std::size_t iMaxRead/*=npos*/)
//-----------------------------------------------------------------------------
{
	return kReadAll(sPath, sContents, iMaxRead);
}

//-----------------------------------------------------------------------------
KString kNormalizePath(KStringView sPath, bool bKeepRelative)
//-----------------------------------------------------------------------------
{
	// "/user/./test/../peter/myfile" -> "/user/peter/myfile"
	// "../peter/myfile" -> "/user/peter/myfile"

	// remove any whitespace left and right
	sPath.Trim();

#ifdef DEKAF2_HAS_STD_FILESYSTEM_NONONO
	// for the time being fs::weakly_canonical() is not stable enough
	// - it is missing on early gcc implementations of std::filesystem
	// - it does not work with relative paths on VS 2017
	// therefore we always use our discrete implementation

	std::error_code ec;

	return fs::weakly_canonical(kToFilesystemPath(sPath), ec).string();

#else

#ifdef DEKAF2_IS_WINDOWS
	char chHasDrive { 0 };
	if (sPath.size() > 1 && sPath[1] == ':' && KASCII::kIsAlpha(sPath[0]))
	{
		chHasDrive = KASCII::kToUpper(sPath[0]);
		sPath.remove_prefix(2);
	}
#endif

	std::vector<KStringView> Normalized;
	bool bToAbsolute { true };

	KString sCWD;

	if (!sPath.starts_with('/')
#ifdef DEKAF2_IS_WINDOWS
		&& !sPath.starts_with('\\')
#endif
		)
	{
#ifdef DEKAF2_IS_WINDOWS
		if (!chHasDrive)
#endif
		{
			if (!bKeepRelative)
			{
				// This is a relative path. Get current working directory
				std::vector<KStringView> CWD;
				sCWD = kGetCWD();
#ifdef DEKAF2_IS_WINDOWS
				if (sCWD.size() > 1 && sCWD[1] == ':' && KASCII::kIsAlpha(sCWD[0]))
				{
					chHasDrive = KASCII::kToUpper(sCWD[0]);
					sCWD.remove_prefix(2);
				}
#endif
				// and add it to the normalized path
				for (auto it : sCWD.Split(detail::kAllowedDirSep, ""))
				{
					if (!it.empty())
					{
						Normalized.push_back(it);
					}
				}
			}
			else
			{
				bToAbsolute = false;
			}
		}
	}
#ifdef DEKAF2_IS_WINDOWS
	else
	{
		// sPath starts with a directory separator
		sPath.remove_prefix(1);
	}
#endif

	bool bWarned { false };

	// split into path components
	for (auto it : sPath.Split(detail::kAllowedDirSep, ""))
	{
		if (it.empty())
		{
#ifdef DEKAF2_IS_WINDOWS
			if (Normalized.empty() && !chHasDrive)
			{
				// on Windows, we accept a path starting with "//" or "\\"
				Normalized.push_back(it);
			}
#endif
		}
		else if (it == ".")
		{
			// this is just junk
			continue;
		}
		else if (it == "..")
		{
			if (!Normalized.empty())
			{
				Normalized.pop_back();
			}
			else
			{
				if (!bWarned)
				{
					// emit this warning only once
					kDebug(1, "invalid normalization path: {}", sPath);
					bWarned = true;
				}
			}
		}
		else
		{
			// ordinary directory
			Normalized.push_back(it);
		}
	}

	KString sNormalized;

	if (!bWarned)
	{
		sNormalized.reserve(sPath.size());

#ifdef DEKAF2_IS_WINDOWS
		if (chHasDrive)
		{
			sNormalized = chHasDrive;
			sNormalized += ':';
		}
#endif

		for (auto it : Normalized)
		{
			if (sNormalized.empty())
			{
				if (bToAbsolute)
				{
					sNormalized += kDirSep;
				}
			}
			else
			{
				sNormalized += kDirSep;
			}
			sNormalized += it;
		}

	}

	return sNormalized;

#endif
	
} // kNormalizePath

//-----------------------------------------------------------------------------
bool kIsSafeFilename(KStringView sName)
//-----------------------------------------------------------------------------
{
	return kMakeSafeFilename(sName, false) == sName;

} // kIsSafeFilename

//-----------------------------------------------------------------------------
KString kMakeSafeFilename(KStringView sName, bool bToLowercase, KStringView sEmptyName)
//-----------------------------------------------------------------------------
{
#ifdef DEKAF2_IS_WINDOWS
	// try to get rid of the drive prefix, if any
	auto iPos = sName.find_first_of(detail::kAllowedDirSep);

	if (iPos != KStringView::npos && sName[iPos] == ':')
	{
		sName.remove_prefix(iPos + 1);
	}
#endif

	KString sSafe;
	sSafe.reserve(sName.size());

	for (auto Dotted : sName.Split(".", detail::kUnsafeLimiterChars))
	{
		if (Dotted.empty())
		{
			// drop empty fragments
			continue;
		}

		KCodePoint lastCp { 0 };

		kutf::ForEach(Dotted, [bToLowercase, &sSafe, &lastCp](KCodePoint Cp)
		{
			if (Cp.value() != '_' && !Cp.IsAlNum())
			{
				if (lastCp == 0)
				{
					// drop it..
					return true;
				}
				if (lastCp == '-')
				{
					// drop it
					return true;
				}
				// replace it (once)
				Cp = '-';
			}

			lastCp = Cp;

			if (bToLowercase)
			{
				kutf::ToUTF(Cp.ToLower().value(), sSafe);
			}
			else
			{
				kutf::ToUTF(Cp.value(), sSafe);
			}
			
			return true;
		});

		// make sure there is no trailing dash
		sSafe.TrimRight('-');

		if (!sSafe.empty() && sSafe.back() != '.')
		{
			sSafe += '.';
		}
	}

	sSafe.TrimRight('.');

	if (sSafe.empty())
	{
		sSafe = sEmptyName;
	}

	return sSafe;

} // kMakeSafeFilename

//-----------------------------------------------------------------------------
bool kIsSafePathname(KStringView sName, bool bAllowAbsolutePath, bool bAllowTrailingSlash)
//-----------------------------------------------------------------------------
{
#ifdef DEKAF2_IS_WINDOWS
	if (bAllowAbsolutePath)
	{
		// try to get rid of the drive prefix, if any
		auto iPos = sName.find_first_of(detail::kAllowedDirSep);

		if (iPos != KStringView::npos && sName[iPos] == ':')
		{
			sName.remove_prefix(iPos + 1);
		}
	}
#endif

	if (bAllowAbsolutePath && !sName.empty())
	{
		if (detail::kAllowedDirSep.find(sName.front()) != KStringView::npos)
		{
			// we allow to remove only one slash, not repeated ones
			sName.remove_prefix(1);
		}
	}

	if (bAllowTrailingSlash && !sName.empty())
	{
		if (detail::kAllowedDirSep.find(sName.back()) != KStringView::npos)
		{
			// we allow to remove only one slash, not repeated ones
			sName.remove_suffix(1);
		}
	}

	return kMakeSafePathname(sName, false) == sName;

} // kIsSafePathname

//-----------------------------------------------------------------------------
KString kMakeSafePathname(KStringView sName, bool bToLowercase, KStringView sEmptyName)
//-----------------------------------------------------------------------------
{
#ifdef DEKAF2_IS_WINDOWS
	// try to get rid of the drive prefix, if any
	auto iPos = sName.find_first_of(detail::kAllowedDirSep);

	if (iPos != KStringView::npos && sName[iPos] == ':')
	{
		sName.remove_prefix(iPos + 1);
	}
#endif

	KString sSafe;
	sSafe.reserve(sName.size());

	static const KFindSetOfChars AllowedDirSep(detail::kAllowedDirSep);
	static const KFindSetOfChars UnsafeLimiterChars(detail::kUnsafeLimiterChars);

	for (auto Part : sName.Split(AllowedDirSep, UnsafeLimiterChars))
	{
		if (Part.empty())
		{
			// drop empty fragments
			continue;
		}

		sSafe += kMakeSafeFilename(Part, bToLowercase, KStringView{});

		if (!sSafe.empty() && sSafe.back() != kDirSep)
		{
			sSafe += kDirSep;
		}
	}

	sSafe.TrimRight(kDirSep);

	if (sSafe.empty())
	{
		sSafe = sEmptyName;
	}

	return sSafe;

} // kMakeSafePathname

//-----------------------------------------------------------------------------
KString kGenerateTempPath(KStringView sExtension, uint16_t iMaxPathLen)
//-----------------------------------------------------------------------------
{
	auto sTemp   = kGetTemp();
	auto sName   = kFirstNonEmpty(Dekaf::getInstance().GetProgName(), "dekaf");
	auto iExtLen = sExtension.empty() ? 0 : sExtension.size() + 1;

	KString sPathname;

	for (int i = 0; i < 100; ++i)
	{
		sPathname   = sTemp;
		sPathname  += kDirSep;
		auto sUUID  = KUUID().ToString();

		if (iMaxPathLen > sPathname.size() + sName.length() + sUUID.size() + iExtLen)
		{
			// there is enough space for the full name scheme
			sPathname += sName;
			sPathname += '-';
			sPathname += sUUID;
		}
		else if (iMaxPathLen >= sPathname.size() + sUUID.size() + iExtLen)
		{
			// there is enough space for the full UUID
			sPathname += sUUID;
		}
		else if (iMaxPathLen > sPathname.size() + iExtLen)
		{
			// restricted space, just use some random chars
			sUUID.RemoveChars("-");

			auto iMax = iMaxPathLen - (sPathname.size() + iExtLen);

			if (sUUID.size() > iMax)
			{
				sUUID.erase(iMax, KString::npos);
			}

			sPathname += sUUID;
		}
		else
		{
			// fail..
			kDebug(1, "cannot generate temp path name with length restricted to {} chars, need a minimum of {}", iMaxPathLen, sPathname.size() + 1 + iExtLen);
			sPathname.clear();
			break;
		}

		if (iExtLen)
		{
			sPathname += '.';
			sPathname += sExtension;
		}

		if (!kExists(sPathname))
		{
			break;
		}

		sPathname.clear();
	}

	return sPathname;

} // kGenerateTempPath

//-----------------------------------------------------------------------------
const KString& KTempDir::Name()
//-----------------------------------------------------------------------------
{
	if (m_sTempDirName.empty())
	{
		m_sTempDirName = MakeDir(m_iMaxPathLen);
	}

	return m_sTempDirName;

} // Name

//-----------------------------------------------------------------------------
KString KTempDir::MakeDir (uint16_t iMaxPathLen)
//-----------------------------------------------------------------------------
{
	KString sDirName;

	for (int i = 0; i < 100; ++i)
	{
		sDirName = kGenerateTempPath(KStringView{}, iMaxPathLen);

		// create directory in exclusive mode
		if (kCreateDir (sDirName, DEKAF2_MODE_CREATE_DIR, false, true))
		{
			kDebug(2, "{}d temp directory: {}", "create", sDirName);

			return sDirName;
		}
	}

	kDebug (1, "failed to {} temp directory: {}", "create", sDirName);

	sDirName.clear();

	return sDirName;

} // MakeDir

//-----------------------------------------------------------------------------
KTempDir::~KTempDir()
//-----------------------------------------------------------------------------
{
	clear();

} // KTempDir dtor

//-----------------------------------------------------------------------------
void KTempDir::clear()
//-----------------------------------------------------------------------------
{
	if (!m_sTempDirName.empty())
	{
		if (m_bDeleteOnDestruction)
		{
			if (kRemoveDir(m_sTempDirName))
			{
				kDebug (2, "{}d temp directory: {}", "remove", m_sTempDirName);
			}
			else
			{
				kDebug (1, "failed to {} temp directory: {}", "remove", m_sTempDirName);
			}
		}

		m_sTempDirName.clear();
	}

} // clear

#ifdef DEKAF2_REPEAT_CONSTEXPR_VARS
namespace detail {
constexpr KStringViewZ kLineRightTrims;
constexpr KStringViewZ kAllowedDirSep;
constexpr KStringViewZ kCurrentDir;
constexpr KStringViewZ kCurrentDirWithSep;
constexpr KStringViewZ kUnsafeFilenameChars;
constexpr KStringViewZ kUnsafePathnameChars;
constexpr KStringViewZ kUnsafeLimiterChars;
}
#endif

DEKAF2_NAMESPACE_END
