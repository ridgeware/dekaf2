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

/// @file kfilewatchsystem.h
/// the system specific part of KFileWatch

#include <dekaf2/system/filesystem/kfilewatch.h>

DEKAF2_NAMESPACE_BEGIN

namespace detail {

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// What a system has to offer to KFileWatch: it watches directories, with or without
/// what is below them, and single files, and reports the paths that change. The reports
/// come from threads of the implementation.
class KFileWatchSystem
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{

//----------
public:
//----------

	/// takes the reports: the watch, the event, the path
	using Reporter = std::function<void(KFileWatch::Handle, KFileWatch::Event, KString)>;

	virtual ~KFileWatchSystem () = default;

	/// Start to watch a directory.
	/// @param iWatch the handle that the reports for this directory carry
	/// @param sPath the directory
	/// @param bRecursive if true, everything below the directory is watched, else only
	/// the directory itself and its entries
	/// @param sError set if the return value is false
	/// @return false if the directory cannot be watched
	virtual bool Add     (KFileWatch::Handle iWatch, KStringViewZ sPath, bool bRecursive, KStringRef& sError) = 0;

	/// Start to watch one file. The file need not exist, its directory has to. Reports
	/// Changed with sPath when the file is written or gets other attributes, and when its
	/// name gets a file, loses it, or gets another one. Other files of the directory are
	/// not reported.
	/// @param iWatch the handle that the reports for this file carry
	/// @param sPath the file
	/// @param sError set if the return value is false
	/// @return false if the file cannot be watched
	virtual bool AddFile (KFileWatch::Handle iWatch, KStringViewZ sPath, KStringRef& sError) = 0;

	/// End a watch. No report for it is on its way when this returns.
	virtual void Remove  (KFileWatch::Handle iWatch) = 0;

	/// @return the implementation for this system
	static std::unique_ptr<KFileWatchSystem> Create (Reporter Report);

}; // KFileWatchSystem

} // end of namespace detail

DEKAF2_NAMESPACE_END
