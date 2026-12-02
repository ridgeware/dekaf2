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

#include <dekaf2/core/logging/klog.h>

//===========================================================================
#ifdef DEKAF2_WITH_KLOG
//===========================================================================

#include <dekaf2/core/logging/bits/klogwriter.h>
#include <dekaf2/core/logging/bits/klogserializer.h>
#include <dekaf2/core/init/dekaf2.h>
#include <dekaf2/core/strings/kstring.h>
#include <dekaf2/system/os/kgetruntimestack.h>
#include <dekaf2/core/strings/kstringutils.h>
#include <dekaf2/core/strings/kcaseless.h>
#include <dekaf2/core/logging/kredact.h>
#include <dekaf2/system/os/ksystem.h>
#include <dekaf2/system/filesystem/kfilesystem.h>
#include <dekaf2/system/filesystem/kfilewatch.h>
#include <dekaf2/http/server/kcgistream.h>
#include <mutex>
#include <iostream>

#ifndef DEKAF2_IS_WINDOWS
	#include <syslog.h>
#endif

#ifdef DEKAF2_KLOG_WITH_TCP
	#include <dekaf2/web/url/kurl.h>
#endif

DEKAF2_NAMESPACE_BEGIN

constexpr KStringViewZ s_sEnvLog      = "DEKAFLOG";
constexpr KStringViewZ s_sEnvFlag     = "DEKAFDBG";
constexpr KStringViewZ s_sEnvTrace    = "DEKAFTRC";
constexpr KStringViewZ s_sEnvLevel    = "DEKAFLEV";
constexpr KStringViewZ s_sEnvLogDir   = "DEKAFDIR";
constexpr KStringViewZ s_sJSONTrace   = "DEKAFJSONTRACE";

constexpr KStringViewZ s_sLogName     = "dekaf.log";
constexpr KStringViewZ s_sFlagName    = "dekaf.dbg";

thread_local std::unique_ptr<KLogSerializer> KLog::s_PerThreadSerializer;
thread_local std::unique_ptr<KLogWriter> KLog::s_PerThreadWriter;
thread_local KString KLog::s_sPerThreadGrepExpression;
thread_local bool KLog::s_bShouldShowStackOnJsonError { true };
#ifdef DEKAF2_KLOG_WITH_TCP
thread_local bool KLog::s_bPrintTimeStampOnClose { false };
#endif
thread_local bool KLog::s_bPerThreadEGrep { false };
thread_local bool KLog::PreventRecursion::s_bCalledFromInsideKlog { false };

// do not initialize this static var - it risks to override a value set by KLog()'s
// initialization before..
std::atomic<int> KLog::s_iLogLevel;

// a constant initializer, so that reading the variable from another translation
// unit does not need a call of the initialization function of thread_locals
thread_local int KLog::s_iThreadLogLevel { s_iNoThreadLevel };
std::atomic<int> KLog::s_iGateLevel;
int KLog::s_iThreadsWithOwnLevel { 0 };
int KLog::s_iHighestThreadLevel { s_iNoThreadLevel };
thread_local KLog::ThreadLevelGuard KLog::s_ThreadLevelGuard;

namespace {

//---------------------------------------------------------------------------
// protects the bookkeeping of the thread log levels - it is never destroyed, as
// a thread that ends after the static destruction may still remove its level
std::mutex& LevelMutex()
//---------------------------------------------------------------------------
{
	static auto* s_Mutex = new std::mutex;
	return *s_Mutex;
}

// set when the message buffer of the thread is destroyed - this flag is trivially
// destructible and therefore still valid for log calls from destructors that run
// after the thread_local objects of the thread, e.g. of static objects at program exit
thread_local bool s_bMessageBufferDestroyed { false };

//---------------------------------------------------------------------------
/// the buffer of a thread for the formatted log message, reused for the next message
struct MessageBuffer
//---------------------------------------------------------------------------
{
	~MessageBuffer() { s_bMessageBufferDestroyed = true; }

	KString sMessage;

}; // MessageBuffer

thread_local MessageBuffer s_MessageBuffer;

// a message buffer with a larger capacity is released after the message was
// logged, so that a thread does not keep the capacity of a large message
constexpr std::size_t iMaxMessageBufferCapacity = 4 * 1024;

//---------------------------------------------------------------------------
/// formats the log message into the empty sMessage
void FormatLogMessage(KString& sMessage, DEKAF2_FORMAT_NAMESPACE::string_view svFormat, const DEKAF2_FORMAT_NAMESPACE::format_args& Args) noexcept
//---------------------------------------------------------------------------
{
#if !DEKAF2_FORMAT_INLINE || !DEKAF2_HAS_FORMAT_RUNTIME
	kformat_detail::FormatAppend(sMessage, svFormat, Args);
#else
	DEKAF2_TRY
	{
		DEKAF2_FORMAT_NAMESPACE::vformat_to(std::back_inserter(sMessage.str()), svFormat, Args);
	}
	DEKAF2_CATCH (...)
	{
		sMessage = "bad format arguments for: ";
		sMessage.append(svFormat.data(), svFormat.size());
	}
#endif

} // FormatLogMessage

} // end of anonymous namespace

#if DEKAF2_REPEAT_CONSTEXPR_VARIABLE
constexpr int KLog::s_iNoThreadLevel;
#endif

//---------------------------------------------------------------------------
KLog::KLog()
//---------------------------------------------------------------------------
	// if we do not start up in CGI mode, per default we log into stdout
	: m_bIsCGI       (!kGetEnv(KCGIInStream::REQUEST_METHOD).empty())
	, m_Logmode      (m_bIsCGI ? SERVER : CLI)
{
	// check if we have an environment setting for the preferred output directory
	m_sLogDir = kGetEnv(s_sEnvLogDir, "/shared");
	
	if (!m_sLogDir.empty())
	{
		if (kDirExists(m_sLogDir))
		{
			// construct default name for log file
			KString sTest = m_sLogDir;
			sTest += kDirSep;
			sTest += s_sLogName;

			// test if the file already exists
			bool bHaveExistingLog = kFileExists(sTest);

			// check if we can write in this directory
			if (!kTouchFile(sTest))
			{
				// no - fall back to the temp folder
				m_sLogDir.clear();
			}
			else if (!bHaveExistingLog)
			{
				// clean up
				kRemoveFile(sTest);
			}
		}
		else
		{
			m_sLogDir.clear();
		}
	}

	if (m_sLogDir.empty())
	{
		// find temp directory (which differs among systems and OSs)
#ifdef DEKAF2_IS_OSX
		// we do not want the /var/folders/wy/lz00g9_s27b2nmyfc52pjrjh0000gn/T - style temp dir on the Mac
		m_sLogDir = "/tmp";
#else
		m_sLogDir = kGetTemp();
#endif
	}

	// construct default name for log file
	m_sDefaultLog = m_sLogDir;
	m_sDefaultLog += kDirSep;
	m_sDefaultLog += s_sLogName;

	// construct default name for flag file
	m_sDefaultFlag = m_sLogDir;
	m_sDefaultFlag += kDirSep;
	m_sDefaultFlag += s_sFlagName;

	m_sPathName =  kGetOwnPathname();

	SetName(Dekaf::getInstance().GetProgName());

	m_sFlagfile = m_sDefaultFlag;

	SetDefaults();

	CheckDebugFlag();

	// starts the regular check of the flag file for a CGI process, which is in server
	// mode from the start
	WatchDebugFlag(m_bWatchFlag);

} // ctor

//---------------------------------------------------------------------------
KLog::~KLog()
//---------------------------------------------------------------------------
{
	// we need the dtor in the cpp, as otherwise the compiler would not have
	// access to KLogWriter / KLogSerializer type information..

	if (m_iFlagWatch)
	{
		// the shared file watch lives on, and would call into this object
		KFileWatch::Shared().Remove(m_iFlagWatch);
	}

} // dtor

//---------------------------------------------------------------------------
KLog& KLog::SetDefaults()
//---------------------------------------------------------------------------
{
	// reset to defaults

	// resets to s_sDefaultLog if empty
	SetDebugLog(kGetEnv(s_sEnvLog, (m_bIsCGI || m_Logmode == LOGMODE::SERVER) ? "" : STDOUT));

	// A flag file named by the environment has priority over one set with SetDebugFlag(),
	// which stays otherwise. Do not use SetDebugFlag() as it forces an immediate read of
	// the flagfile, which would loop..
	auto sEnvFlag = kGetEnv(s_sEnvFlag);

	if (!sEnvFlag.empty())
	{
		m_sFlagfile = sEnvFlag;
	}

#ifdef NDEBUG
	SetLevel(kGetEnv(s_sEnvLevel, "-1").Int16());
	SetBackTraceLevel(kGetEnv(s_sEnvTrace, "-3").Int16());
#else
	SetLevel(kGetEnv(s_sEnvLevel, "0").Int16());
	SetBackTraceLevel(kGetEnv(s_sEnvTrace, "-2").Int16());
#endif

	SetJSONTrace(kGetEnv(s_sJSONTrace));

	std::lock_guard<std::recursive_mutex> Lock(m_LogMutex);

	m_Traces.clear();

	return *this;

} // SetDefaults

//---------------------------------------------------------------------------
void KLog::SetThreadLevel(int iLevel)
//---------------------------------------------------------------------------
{
	bool bOwnLevel = iLevel != s_iNoThreadLevel;

	// a thread without a level of its own that keeps it that way changes
	// nothing in the bookkeeping - this is the common call of SyncLevel()
	if (bOwnLevel || s_ThreadLevelGuard.bCounted)
	{
		std::lock_guard<std::mutex> Lock(LevelMutex());

		if (bOwnLevel != s_ThreadLevelGuard.bCounted)
		{
			s_iThreadsWithOwnLevel += bOwnLevel ? 1 : -1;
			s_ThreadLevelGuard.bCounted = bOwnLevel;
		}

		if (s_iThreadsWithOwnLevel == 0)
		{
			s_iHighestThreadLevel = s_iNoThreadLevel;
		}
		else if (iLevel > s_iHighestThreadLevel)
		{
			s_iHighestThreadLevel = iLevel;
		}

		UpdateGateLevel();
	}

	s_iThreadLogLevel = iLevel;

} // SetThreadLevel

//---------------------------------------------------------------------------
void KLog::UpdateGateLevel()
//---------------------------------------------------------------------------
{
	auto iGate = s_iLogLevel.load(std::memory_order_relaxed);

	if (s_iThreadsWithOwnLevel > 0 && s_iHighestThreadLevel > iGate)
	{
		iGate = s_iHighestThreadLevel;
	}

	s_iGateLevel.store(iGate, std::memory_order_relaxed);

} // UpdateGateLevel

//---------------------------------------------------------------------------
KLog::ThreadLevelGuard::~ThreadLevelGuard()
//---------------------------------------------------------------------------
{
	if (bCounted)
	{
		SetThreadLevel(s_iNoThreadLevel);
	}

} // ~ThreadLevelGuard

//---------------------------------------------------------------------------
void KLog::SyncLevel()
//---------------------------------------------------------------------------
{
	SetThreadLevel(s_iNoThreadLevel);

} // SyncLevel

//---------------------------------------------------------------------------
KLog& KLog::LogThisThreadToKLog(int iLevel)
//---------------------------------------------------------------------------
{
	if (iLevel > 0)
	{
		SetThreadLevel(iLevel);
	}
	else
	{
		SetThreadLevel(s_iNoThreadLevel);
	}

#ifdef DEKAF2_KLOG_WITH_TCP
	if (s_bPrintTimeStampOnClose)
	{
		if (s_PerThreadSerializer && s_PerThreadWriter)
		{
			auto pSerializerInstance = static_cast<KLogHTTPHeaderSerializer*>(s_PerThreadSerializer.get());
			auto sStop = pSerializerInstance->GetTimeStamp("Stop");
			auto tStop = pSerializerInstance->GetTime();
			s_PerThreadWriter->Write(0, false, sStop, tStop);
			s_PerThreadWriter->Write(0, true,  KLogHTTPHeaderSerializer::GetFooter(), tStop);
		}
	}
#endif

	s_PerThreadWriter.reset();
	s_PerThreadSerializer.reset();

	return *this;

} // LogThisThreadToKLog

#ifdef DEKAF2_KLOG_WITH_TCP

//---------------------------------------------------------------------------
KLog& KLog::LogThisThreadToResponseHeaders(int iLevel, KHTTPHeaders& Response, KStringView sHeader)
//---------------------------------------------------------------------------
{
	if (iLevel > 0)
	{
		SetThreadLevel(iLevel);
		s_PerThreadWriter = std::make_unique<KLogHTTPHeaderWriter>(Response, sHeader);
		s_PerThreadSerializer = std::make_unique<KLogHTTPHeaderSerializer>();
		auto pSerializerInstance = static_cast<KLogHTTPHeaderSerializer*>(s_PerThreadSerializer.get());
		auto sStart = pSerializerInstance->GetTimeStamp("Start");
		auto tStart = pSerializerInstance->GetTime();
		s_PerThreadWriter->Write(0, true,  KLogHTTPHeaderSerializer::GetHeader(), tStart);
		s_PerThreadWriter->Write(0, false, sStart, tStart);
		s_bPrintTimeStampOnClose = true;
	}
	else
	{
		SetThreadLevel(s_iNoThreadLevel);
		s_PerThreadWriter.reset();
		s_PerThreadSerializer.reset();
	}

	return *this;

} // LogThisThreadToResponseHeaders

//---------------------------------------------------------------------------
KLog& KLog::LogThisThreadToJSON(int iLevel, void* pjson)
//---------------------------------------------------------------------------
{
	if (iLevel > 0 && pjson)
	{
		KJSON* json = static_cast<KJSON*>(pjson);
		SetThreadLevel(iLevel);
		s_PerThreadWriter = std::make_unique<KLogNullWriter>();
		s_PerThreadSerializer = std::make_unique<KLogJSONArraySerializer>(*json);
	}
	else
	{
		SetThreadLevel(s_iNoThreadLevel);
		s_PerThreadWriter.reset();
		s_PerThreadSerializer.reset();
	}

	return *this;

} // LogThisThreadToJSON

#endif // DEKAF2_KLOG_WITH_TCP


//---------------------------------------------------------------------------
KLog& KLog::LogThisThreadWithGrepExpression(bool bEGrep, KStringView sGrepExpression)
//---------------------------------------------------------------------------
{
	kDebug(2, "using {}grep expression '{}'", bEGrep ? "e" : "", sGrepExpression);
	s_sPerThreadGrepExpression = sGrepExpression.ToLower();
	s_bPerThreadEGrep = bEGrep;

	return *this;

} //  LogThisThreadWithGrepExpression

//---------------------------------------------------------------------------
KLog& KLog::SetJSONTrace(KStringView sJSONTrace)
//---------------------------------------------------------------------------
{
	if (!sJSONTrace.empty())
	{
		auto sJSONTraceLower = sJSONTrace.ToLower();
		
		if (sJSONTraceLower.In("off,false,no,0"))
		{
			m_bGlobalShouldShowStackOnJsonError = false;
		}
		else
		{
			m_bGlobalShouldShowStackOnJsonError = true;

			if (sJSONTraceLower.In("caller,short"))
			{
				m_bGlobalShouldOnlyShowCallerOnJsonError = true;
			}
		}
	}

	return *this;

} // SetJSONTrace

//---------------------------------------------------------------------------
KStringView KLog::GetJSONTrace() const
//---------------------------------------------------------------------------
{
	if (!m_bGlobalShouldShowStackOnJsonError)
	{
		return "off";
	}
	else if (m_bGlobalShouldOnlyShowCallerOnJsonError)
	{
		return "short";
	}
	else
	{
		return "full";
	}

} // GetJSONTrace

//---------------------------------------------------------------------------
KLog& KLog::SetLevel(int iLevel)
//---------------------------------------------------------------------------
{
	if (iLevel <= 0)
	{
		iLevel = 0;
	}
	else if (iLevel > 4)
	{
		iLevel = 4;
	}

	if (s_iLogLevel > 0 || iLevel > 0)
	{
		IntDebug(0, DEKAF2_FUNCTION_NAME, kFormat("setting debug {} to {}", "level", iLevel));
	}

	{
		std::lock_guard<std::mutex> Lock(LevelMutex());
		s_iLogLevel = iLevel;
		UpdateGateLevel();
	}

/*
 * don't write anymore to the flag file - let this be done by external
 * application code
 *
 */

	return *this;

} // SetLevel

//---------------------------------------------------------------------------
KLog& KLog::SetName(KStringView sName)
//---------------------------------------------------------------------------
{
#if DEKAF2_IS_WINDOWS
	sName.remove_suffix(".exe");
#endif

	if (sName.size() > 5)
	{
		sName.erase(5, KStringView::npos);
	}

	m_sShortName = kToUpper(sName);

	return *this;

} // SetName

// name schemes:
// http://host.name/path
// https://host.name/path
// host.name:port
// path
//---------------------------------------------------------------------------
bool KLog::SetDebugLog(KStringView sLogfile)
//---------------------------------------------------------------------------
{
	if (sLogfile.empty())
	{
		sLogfile = m_sDefaultLog; // restore default
	}

	if (sLogfile == m_sLogName)
	{
		return true;
	}

	IntDebug(1, DEKAF2_FUNCTION_NAME, kFormat("setting debug {} to {}", "log", sLogfile));

	m_sLogName = sLogfile;

	return IntOpenLog();

} // SetDebugLog

//---------------------------------------------------------------------------
KLog& KLog::SetDebugLogPeriod(KDatedLogFile::Interval Period, std::size_t iMaxSize, std::size_t iRotations)
//---------------------------------------------------------------------------
{
	std::lock_guard<std::recursive_mutex> Lock(m_LogMutex);

	if (!m_bDatedLog || m_DatedPeriod != Period || m_iDatedMaxSize != iMaxSize || m_iDatedRotations != iRotations)
	{
		m_bDatedLog       = true;
		m_DatedPeriod     = Period;
		m_iDatedMaxSize   = iMaxSize;
		m_iDatedRotations = iRotations;
		ReopenFileWriter();
	}

	return *this;

} // SetDebugLogPeriod

//---------------------------------------------------------------------------
KLog& KLog::ClearDebugLogPeriod()
//---------------------------------------------------------------------------
{
	std::lock_guard<std::recursive_mutex> Lock(m_LogMutex);

	if (m_bDatedLog)
	{
		m_bDatedLog = false;
		ReopenFileWriter();
	}

	return *this;

} // ClearDebugLogPeriod

//---------------------------------------------------------------------------
std::unique_ptr<KLogWriter> KLog::CreateFileWriter() const
//---------------------------------------------------------------------------
{
	if (m_bDatedLog)
	{
		return std::make_unique<KLogDatedFileWriter>(m_sLogName, m_DatedPeriod, m_iDatedMaxSize, m_iDatedRotations);
	}

	return CreateWriter(Writer::FILE, m_sLogName);

} // CreateFileWriter

//---------------------------------------------------------------------------
void KLog::ReopenFileWriter()
//---------------------------------------------------------------------------
{
	if (m_bLogIsRegularFile)
	{
		SetWriter(CreateFileWriter());
		m_iLogInode = KFileStat(m_sLogName).Inode();
	}

} // ReopenFileWriter

//---------------------------------------------------------------------------
KLog& KLog::SetWriter(std::unique_ptr<KLogWriter> logger)
//---------------------------------------------------------------------------
{
	m_Logger = std::move(logger);
	return *this;

} // SetWriter

//---------------------------------------------------------------------------
KLog& KLog::SetMirror(std::shared_ptr<KLogWriter> Mirror)
//---------------------------------------------------------------------------
{
	std::lock_guard<std::recursive_mutex> Lock(m_LogMutex);
	m_Mirror = std::move(Mirror);
	return *this;

} // SetMirror

//---------------------------------------------------------------------------
KLog& KLog::SetWriter(Writer writer, KStringViewZ sLogname)
//---------------------------------------------------------------------------
{
	return SetWriter(CreateWriter(writer, sLogname));

} // SetWriter

//---------------------------------------------------------------------------
KLog& KLog::SetSerializer(std::unique_ptr<KLogSerializer> serializer)
//---------------------------------------------------------------------------
{
	m_Serializer = std::move(serializer);
	return *this;

} // SetSerializer

//---------------------------------------------------------------------------
KLog& KLog::SetSerializer(Serializer serializer)
//---------------------------------------------------------------------------
{
	return SetSerializer(CreateSerializer(serializer));

} // SetSerializer

//---------------------------------------------------------------------------
std::unique_ptr<KLogWriter> KLog::CreateWriter(Writer writer, KStringViewZ sLogname)
//---------------------------------------------------------------------------
{
	switch (writer)
	{
		default:
		case Writer::NONE:
			return std::make_unique<KLogNullWriter>();
		case Writer::STDOUT:
			return std::make_unique<KLogStdWriter>(std::cout);
		case Writer::STDERR:
			return std::make_unique<KLogStdWriter>(std::cerr);
		case Writer::FILE:
			return std::make_unique<KLogFileWriter>(sLogname);
		case Writer::SYSLOG:
			return std::make_unique<KLogSyslogWriter>();
#ifdef DEKAF2_KLOG_WITH_TCP
		case Writer::TCP:
			return std::make_unique<KLogTCPWriter>(sLogname);
		case Writer::HTTP:
			return std::make_unique<KLogHTTPWriter>(sLogname);
#endif
	}

} // CreateWriter

//---------------------------------------------------------------------------
std::unique_ptr<KLogSerializer> KLog::CreateSerializer(Serializer serializer)
//---------------------------------------------------------------------------
{
	switch (serializer)
	{
		default:
		case Serializer::TTY:
			return std::make_unique<KLogTTYSerializer>();
		case Serializer::SYSLOG:
			return std::make_unique<KLogSyslogSerializer>();
#ifdef DEKAF2_KLOG_WITH_TCP
		case Serializer::JSON:
			return std::make_unique<KLogJSONSerializer>();
#endif
	}

} // Create Serializer

//---------------------------------------------------------------------------
bool KLog::IntOpenLog()
//---------------------------------------------------------------------------
{
	m_bLogIsRegularFile = false;
	m_iLogInode         = 0;

#ifdef DEKAF2_KLOG_WITH_TCP
	KURL url(m_sLogName);
	if (url.IsHttpURL())
	{
		SetWriter(CreateWriter(Writer::HTTP, m_sLogName));
		SetSerializer(CreateSerializer(Serializer::JSON));
	}
	else if (!url.Port.empty() && !url.Domain.empty())
	{
		// this is a simple domain:port TCP connection
		SetWriter(CreateWriter(Writer::TCP, m_sLogName));
		SetSerializer(CreateSerializer(Serializer::TTY));
	}
	else
#endif
	if (m_sLogName == SYSLOG)
	{
		SetWriter(CreateWriter(Writer::SYSLOG));
		SetSerializer(CreateSerializer(Serializer::SYSLOG));
	}
	else
	{
		// this is a file
		if (m_sLogName == STDOUT)
		{
			SetWriter(CreateWriter(Writer::STDOUT));
		}
		else if (m_sLogName == STDERR)
		{
			SetWriter(CreateWriter(Writer::STDERR));
		}
		else
		{
			SetWriter(CreateFileWriter());
			m_bLogIsRegularFile = true;
			m_iLogInode         = KFileStat(m_sLogName).Inode();
		}
		SetSerializer(CreateSerializer(Serializer::TTY));
	}

	return m_Logger && m_Logger->Good();

} // SetDebugLog

/*
 * - new CLI MODE flag dekaf2::Klog() either has this set or not
 * - users of the Klog() like KREST can alter the mode
 * - application code should also have access to the mode switcher
 * - if CLI mode, klog flag was taken from CLI and ignores global flag file
 * - if SERVER mode, klog flag is taken from global flag file and managed with the timer
 * - if CLI mode, log file is: stderr for kWarning[Log] and stdout for all else
 * - if SERVER mode, log file is global setting (could be syslog api, a netcat socket or flat file, etc)
 */

//---------------------------------------------------------------------------
KLog& KLog::SetMode(LOGMODE logmode)
//---------------------------------------------------------------------------
{
	if (m_Logmode != logmode)
	{
		m_Logmode = logmode;

		if (logmode == SERVER)
		{
			if (!m_bKeepCLIMode)
			{
				// if new mode == SERVER, first set debug log
				SetDebugLog(kGetEnv(s_sEnvLog, m_sDefaultLog));
				// then read the debug flag
				CheckDebugFlag(true);
			}
		}
		else
		{
			// if new mode == CLI set the output to stdout
			SetDebugLog(STDOUT);
		}

		// the watch of the flag file starts with the server mode and ends with it
		WatchDebugFlag(m_bWatchFlag);
	}

	return *this;

} // SetMode

//---------------------------------------------------------------------------
bool KLog::SetDebugFlag(KStringView sFlagfile)
//---------------------------------------------------------------------------
{
	if (sFlagfile.empty())
	{
		sFlagfile = m_sDefaultFlag; // restore default
	}

	m_sFlagfile = sFlagfile;

	if (m_bWatchFlag)
	{
		// the watch follows the new flag file
		WatchDebugFlag(true);
	}

	// Because the debug flag file might have changed, we must FORCE a refresh of the log level,
	// even if it now points to an OLD file (the timestamp on the file is not relevant if we just
	// switched to it):
	CheckDebugFlag (/*bForce=*/true);

	return true;

} // SetDebugFlag

//---------------------------------------------------------------------------
bool KLog::WatchDebugFlag(bool bYesNo/*=true*/)
//---------------------------------------------------------------------------
{
	// one change of the watch at a time
	static std::mutex s_WatchMutex;
	std::lock_guard<std::mutex> Lock(s_WatchMutex);

	m_bWatchFlag = bYesNo;

	if (m_iFlagWatch)
	{
		// This waits for a check that the watch runs right now. Never call it from
		// CheckDebugFlag(): the check would wait for itself in another thread.
		KFileWatch::Shared().Remove(m_iFlagWatch);
		m_iFlagWatch = 0;
	}

	if (m_iFlagTimer)
	{
		// this waits for a running check as well
		Dekaf::getInstance().GetTimer().Cancel(m_iFlagTimer);
		m_iFlagTimer = 0;
	}

	if (m_Logmode == CLI)
	{
		// the flag file is not read in CLI mode
		return true;
	}

	if (bYesNo)
	{
		m_iFlagWatch = KFileWatch::Shared().AddFile(GetDebugFlag(), [this](KFileWatch::Event, KStringViewZ)
		{
			CheckDebugFlag();
		});

		if (!m_iFlagWatch)
		{
			kDebug(1, "cannot watch the flag file {}: {}", GetDebugFlag(), KFileWatch::Shared().GetLastError());
		}
	}

	if (!m_iFlagWatch)
	{
		// without a watch the flag file is checked in regular intervals
		m_iFlagTimer = Dekaf::getInstance().GetTimer().CallEvery(chrono::seconds(5), [this](KUnixTime)
		{
			CheckDebugFlag();

		}, false);
	}

	return !bYesNo || m_iFlagWatch != 0;

} // WatchDebugFlag

//---------------------------------------------------------------------------
void KLog::CheckLogFile(KUnixTime tNow, bool bForce/*=false*/)
//---------------------------------------------------------------------------
{
	// we check if our log file was removed (e.g. by the klog cli), or replaced by
	// another file (e.g. by a log rotation that renamed it and created a new one),
	// in which case we have to close and reopen it, as otherwise we would continue
	// to write into a deleted or renamed file.
	if (!m_bLogIsRegularFile || m_Logmode == CLI)
	{
		return;
	}

	if (!bForce && tNow - m_tLogFileChecked < chrono::seconds(1))
	{
		return;
	}

	// set before anything below logs, which would end up here again
	m_tLogFileChecked = tNow;

	KFileStat File(m_sLogName);

	// a dated log replaces its file itself with every cut, so that only a removed
	// file shows that it has to be reopened
	bool bReplaced = !m_bDatedLog && m_iLogInode != 0 && File.Inode() != 0 && File.Inode() != m_iLogInode;

	if (!File.Exists() || bReplaced)
	{
		// file was removed or replaced.. reopen
		SetWriter(CreateFileWriter());
		m_iLogInode = KFileStat(m_sLogName).Inode();
	}
	// check if file grew too big - a dated log limits its size with the maximum size and the
	// number of past files instead
	else if (!m_bDatedLog && File.Size() > 10 * 1024 * 1024)
	{
		if (GetLevel() > 1)
		{
			kDebug(1, "Logfile now too large, reducing log level from {} to 1", GetLevel());
			SetLevel(1);
		}
	}

} // CheckLogFile

//---------------------------------------------------------------------------
void KLog::CheckDebugFlag(bool bForce/*=false*/)
//---------------------------------------------------------------------------
{
	if (m_Logmode == CLI)
	{
		return;
	}

	static std::mutex s_DebugFlagMutex;
	std::lock_guard<std::mutex> Lock(s_DebugFlagMutex);

	if (bForce)
	{
		// otherwise the log file is checked when a line is written
		std::lock_guard<std::recursive_mutex> LogLock(m_LogMutex);

		CheckLogFile(kNow(), true);
	}

	// file format of the debug "flag" file:
	// line #1: "level" where level is numeric (-1 .. 4)
	// following lines are key-value pairs in ini style
	// with the keys
	// log=        :: a pathname or a domain:host or syslog, stderr, stdout
	// trace=      :: a string that, if matched in any debug message, forces a stacktrace
	// tracelevel= :: forces stacktraces for all warnings <= the numeric tracelevel
	// tracejson=  :: "OFF,off,FALSE,false,NO,no,0" :: switches off
	//             :: "CALLER,caller,SHORT,short"   :: switches to caller frame only
	//             ::                               :: all else switches full trace on

	// this format is compatible to the dekaf1 flag file format (which only reads the first line)

	KUnixTime tTouchTime = kGetLastMod(GetDebugFlag());

	if (tTouchTime == KUnixTime(-1))
	{
		// no flagfile (anymore)
		if (m_bHadConfigFromFlagFile)
		{
			m_bHadConfigFromFlagFile = false;
			SetDefaults();
		}
	}
	else if (bForce || (tTouchTime > m_sTimestampFlagfile))
	{
		m_sTimestampFlagfile = tTouchTime;

		SetDefaults();
		
		KInFile file(GetDebugFlag());
		
		if (file.is_open())
		{
			m_bHadConfigFromFlagFile = true;

			KString sLine;
			// read the first line
			if (file.ReadLine(sLine))
			{
				size_t pos = 0;

				for (auto it : sLine.Split(", "))
				{
					switch (pos)
					{
						case 0:
							{
								int iLvl = it.Int32();
								if (iLvl < 0)
								{
									iLvl = 0;
								}
								else if (iLvl > 4)
								{
									iLvl = 4;
								}
								SetLevel(iLvl);
							}
							break;
							
						case 1:
							// this was the old format of "level, log" in the first line
							SetDebugLog(it);
							break;
					}
					++pos;
				}

				// now read all following lines
				while (file.ReadLine(sLine))
				{
					auto it = kSplitToPair(sLine);

					if (!it.first.empty())
					{
						if (it.first == "log")
						{
							SetDebugLog(it.second);
						}

						else if (it.first == "trace")
						{
							std::lock_guard<std::recursive_mutex> Lock(m_LogMutex);

							bool bNewTrace { true };

							for (const auto& sTrace : m_Traces)
							{
								if (it.second.find(sTrace) != KStringView::npos)
								{
									// this trace pattern or parts of it are already known
									bNewTrace = false;
									break;
								}
							}

							if (bNewTrace)
							{
								m_Traces.push_back(it.second);
							}
						}

						else if (it.first == "tracelevel")
						{
							if (kIsInteger(it.second))
							{
								SetBackTraceLevel(it.second.Int16());
							}
						}

						else if (it.first == "tracejson")
						{
							SetJSONTrace(it.second);
						}
					}
				}
			}
			else
			{
				// empty file, set level to 1
				SetLevel(1);
			}
		}
	}

} // CheckDebugFlag

//---------------------------------------------------------------------------
KLog& KLog::LogWithGrepExpression(bool bEGrep, bool bInverted, KStringView sGrepExpression)
//---------------------------------------------------------------------------
{
	// change string values in multithreading only with a mutex
	std::lock_guard<std::recursive_mutex> Lock(m_LogMutex);
	m_bEGrep          = bEGrep;
	m_bInvertedGrep   = bInverted;
	m_sGrepExpression = sGrepExpression.ToLower();

	return *this;

} // LogWithGrepExpression

//---------------------------------------------------------------------------
bool KLog::IntDebug(int iLevel, KStringView sFunction, KStringView sMessage)
//---------------------------------------------------------------------------
{
	// Moving this check to the first place helps to avoid
	// static deinitialization races with static instances of classes that will
	// output to KLog in their destructor.
	// It also allows to call functions with potential KLog output in the
	// constructor of KLog, because the Logger and Serializer is only set at
	// the end of construction. Until then, logging is disabled.
	if (!Available())
	{
		return false;
	}

	// another guard against init / deinit races, particularly for destructors
	// that want to log in destruction of Dekaf (e.g. KTimer)
	if (!Dekaf::IsStarted() || Dekaf::IsShutDown())
	{
		return false;
	}

	if (DEKAF2_UNLIKELY(!WouldLog(iLevel)))
	{
		// bail out early if this method was called without checking the
		// log levels before (which should be really rare thanks to the
		// debug macros)
		return false;
	}

	// Prevent recursive calling through internal calls to instrumented functions
	// like, e.g. kFormTimestamp()
	PreventRecursion PR;

	if (PR.IsRecursive())
	{
		return false;
	}

	// Strip bearer credentials before ANY serializer sees the message. Done here,
	// after the level and recursion guards, so a line that will not be logged
	// never pays for it -- and done once, so the main logger, the mirror and the
	// per-thread log all get the redacted text rather than three chances to differ.
	KString sRedactBuffer;

	if (kRedactCredentials(sMessage, sRedactBuffer))
	{
		sMessage = sRedactBuffer;
	}

	// We need a lock if we run in multithreading, as the serializers
	// have data members. We use a recursive mutex because we want to
	// protect multiple entry points that eventually call this function.
	std::lock_guard<std::recursive_mutex> Lock(m_LogMutex);

	// a thread with a level of its own and without a writer of its own logs into
	// the regular log, see LogThisThreadToKLog()
	if (DEKAF2_LIKELY(iLevel <= s_iLogLevel) || (iLevel <= s_iThreadLogLevel && !s_PerThreadWriter))
	{
		// this is the regular logging

		if (m_bLogIsRegularFile)
		{
			// before the serializer takes the line: the check may log itself
			CheckLogFile(kNow());
		}

		if (m_Serializer)
		{
			m_Serializer->Set(iLevel, m_sShortName, m_sPathName, sFunction, sMessage);
		}

		// check if we shall print a stacktrace on demand
		if (iLevel > m_iBackTrace)
		{
			for (const auto& sTrace : m_Traces)
			{
				if (sFunction.contains(sTrace) ||
					sMessage.contains(sTrace))
				{
					iLevel = m_iBackTrace;
					break;
				}
			}
		}

		// need to keep this buffer until the log record is written
		KString sStack;

		if (iLevel <= m_iBackTrace)
		{
			// we can protect the recursion without a mutex, as we
			// are already protected by a mutex..
			if (!m_bBackTraceAlreadyCalled)
			{
				m_bBackTraceAlreadyCalled = true;
				int iSkipFromStack { 2 };
				if (iLevel == -2)
				{
					// for exceptions we have to peel off one more stack frame
					// (it is of course a brittle expectation of level == -2 == exception,
					// but for now it is true)
					iSkipFromStack += 1;
				}
				sStack = kGetBacktrace(iSkipFromStack);
				m_Serializer->SetBacktrace(sStack);
				m_bBackTraceAlreadyCalled = false;
			}
		}

		if (m_Serializer->Matches(m_bEGrep, m_bInvertedGrep, m_sGrepExpression))
		{
			const auto& sSerialized = m_Serializer->Get(GetUSecMode(), GetShowTraceID());

			m_Logger->Write(iLevel, m_Serializer->IsMultiline(), sSerialized, m_Serializer->GetTime());

			if (DEKAF2_UNLIKELY(m_Mirror != nullptr))
			{
				m_Mirror->Write(iLevel, m_Serializer->IsMultiline(), sSerialized, m_Serializer->GetTime());
			}
		}
	}

	if (DEKAF2_UNLIKELY(iLevel <= s_iThreadLogLevel &&
						s_PerThreadSerializer &&
						s_PerThreadWriter))
	{
		// this is the individual per-thread-logging
		s_PerThreadSerializer->Set(iLevel, m_sShortName, m_sPathName, sFunction, sMessage);

		if (s_PerThreadSerializer->Matches(s_bPerThreadEGrep, false, s_sPerThreadGrepExpression))
		{
			s_PerThreadWriter->Write(iLevel, s_PerThreadSerializer->IsMultiline(), s_PerThreadSerializer->Get(), s_PerThreadSerializer->GetTime());
		}
	}

	return true;

} // IntDebug

//---------------------------------------------------------------------------
void KLog::IntException(KStringView sWhat, KStringView sFunction, KStringView sClass)
//---------------------------------------------------------------------------
{
	if (sFunction.empty())
	{
		sFunction = "(unknown)";
	}
	if (!sClass.empty())
	{
		IntDebug(-2, kFormat("{0}::{1}()", sClass, sFunction), kFormat("caught exception: '{0}'", sWhat));
	}
	else
	{
		IntDebug(-2, sFunction, kFormat("caught exception: '{0}'", sWhat));
	}

} // IntException

//---------------------------------------------------------------------------
// This was originally written to print the caller of throwing JSON code.
// For JSON, the configuration would be:
// iSkipStackLines = 3
// sSkipFiles = "parser.hpp,json_sax.hpp,json.hpp,krow.cpp,to_json.hpp,from_json.hpp,adl_serializer.hpp,krow.h,kjson.hpp,kjson.cpp"
// sMessage = "JSON exception"
void KLog::TraceDownCaller(int iSkipStackLines, KStringView sSkipFiles, KStringView sMessage)
//---------------------------------------------------------------------------
{
	if (!m_Logger || !m_Serializer)
	{
		return;
	}

	// we need a lock if we run in multithreading, as the serializers
	// have data members
	std::lock_guard<std::recursive_mutex> Lock(m_LogMutex);

	// we can protect the recursion without a mutex, as we
	// are already protected by a mutex..
	if (!m_bBackTraceAlreadyCalled)
	{
		m_bBackTraceAlreadyCalled = true;
		auto Frame = kFilterTrace(iSkipStackLines, sSkipFiles);
		m_bBackTraceAlreadyCalled = false;
		auto sFunction = kNormalizeFunctionName(Frame.sFunction);
		if (!sFunction.empty())
		{
			sFunction += "()";
		}
		KString sFile = sMessage;
		sFile += " at ";
		sFile += Frame.sFile;
		sFile += ':';
		sFile += Frame.sLineNumber;

		if (m_bLogIsRegularFile)
		{
			// before the serializer takes the line: the check may log itself
			CheckLogFile(kNow());
		}

		m_Serializer->Set(-2, m_sShortName, m_sPathName, sFunction, sFile);

		const auto& sSerialized = m_Serializer->Get();

		m_Logger->Write(-2, m_Serializer->IsMultiline(), sSerialized, m_Serializer->GetTime());

		if (DEKAF2_UNLIKELY(m_Mirror != nullptr))
		{
			m_Mirror->Write(-2, m_Serializer->IsMultiline(), sSerialized, m_Serializer->GetTime());
		}
	}

} // TraceDownCaller

//---------------------------------------------------------------------------
void KLog::JSONTrace(KStringView sFunction)
//---------------------------------------------------------------------------
{
	if (m_bGlobalShouldShowStackOnJsonError && s_bShouldShowStackOnJsonError)
	{
		if (m_bGlobalShouldOnlyShowCallerOnJsonError)
		{
			static constexpr KStringView s_sJSONSkipFiles {
				"kgetruntimestack.cpp,kgetruntimestack.h,klog.cpp,klog.h,"
				"parser.hpp,json_sax.hpp,json.hpp,krow.cpp,"
				"to_json.hpp,from_json.hpp,adl_serializer.hpp,krow.h,"
				"kjson.hpp,kjson.cpp"
			};

			TraceDownCaller(1, s_sJSONSkipFiles, "JSON Exception");
		}
		else
		{
			IntDebug(-2, sFunction, "JSON Exception");
		}
	}

} // JSONTrace

//---------------------------------------------------------------------------
void detail::KLogMacros::LogMessage(int iLevel, KStringView sFunction, KStringView sMessage) noexcept
//---------------------------------------------------------------------------
{
	DEKAF2_TRY
	{
		KLog::getInstance().IntDebug(iLevel, sFunction, sMessage);
	}
	DEKAF2_CATCH (...)
	{
		// a log message must not end the code that logs it
	}

} // LogMessage

//---------------------------------------------------------------------------
void detail::KLogMacros::LogFormatArgs(int iLevel, KStringView sFunction, KStringView sFormat, const DEKAF2_FORMAT_NAMESPACE::format_args& Args) noexcept
//---------------------------------------------------------------------------
{
	if (KLog::WouldLog(iLevel))
	{
		DEKAF2_FORMAT_NAMESPACE::string_view svFormat(sFormat.data(), sFormat.size());

		if (DEKAF2_UNLIKELY(s_bMessageBufferDestroyed))
		{
			// the thread_local objects of this thread are already destroyed
			KString sMessage;
			FormatLogMessage(sMessage, svFormat, Args);
			LogMessage(iLevel, sFunction, sMessage);
			return;
		}

		auto& sMessage = s_MessageBuffer.sMessage;

		{
			// a log call from the formatting, e.g. from the formatter of an argument,
			// would overwrite the buffer while it is written - the recursion guard
			// therefore covers the formatting as well, and drops such a call like
			// any other log call from inside KLog
			KLog::PreventRecursion PR;

			if (PR.IsRecursive())
			{
				return;
			}

			sMessage.clear();
			FormatLogMessage(sMessage, svFormat, Args);
		}

		LogMessage(iLevel, sFunction, sMessage);

		if (sMessage.capacity() > iMaxMessageBufferCapacity)
		{
			// release the buffer with a swap - assigning an empty string keeps the
			// capacity, and shrink_to_fit() is non-binding
			KString().swap(sMessage);
		}
	}

} // LogFormatArgs

DEKAF2_NAMESPACE_END

//===========================================================================
#endif // of ifdef DEKAF2_WITH_KLOG
//===========================================================================

#ifdef DEKAF2_REPEAT_CONSTEXPR_VARIABLE
DEKAF2_NAMESPACE_BEGIN
constexpr KStringViewZ KLog::BAR;
constexpr KStringViewZ KLog::DASH;
constexpr KStringViewZ KLog::STDOUT;
constexpr KStringViewZ KLog::STDERR;
constexpr KStringViewZ KLog::SYSLOG;
DEKAF2_NAMESPACE_END
#endif
