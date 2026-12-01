/*
// DEKAF(tm): Lighter, Faster, Smarter (tm)
//
// Copyright (c) 2021, Ridgeware, Inc.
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

#include <dekaf2/net/util/kpoll.h>
#include <dekaf2/net/util/ksocketerror.h>
#include <dekaf2/core/logging/klog.h>
#include <dekaf2/system/os/ksystem.h>
#include <dekaf2/core/init/kcompatibility.h>
#include <dekaf2/time/duration/kduration.h>
#include <dekaf2/threading/execution/kthreads.h>
#include <limits>

#if !DEKAF2_IS_WINDOWS
	#include <sys/types.h>
	#include <sys/socket.h>
	#include <netinet/in.h>
#endif

DEKAF2_NAMESPACE_BEGIN

//-----------------------------------------------------------------------------
int kPoll(KSpan<pollfd> fds, KDuration Timeout)
//-----------------------------------------------------------------------------
{
#if DEKAF2_IS_WINDOWS
	// WSAPoll rejects output-only flags in events — strip them once
	for (auto& pfd : fds)
	{
		pfd.events &= (POLLPRI | POLLRDBAND | POLLRDNORM | POLLWRNORM);
	}
#endif

	auto Remaining = Timeout;

	for (;;)
	{
		auto Start = KSteadyTime::now();

		// poll() takes the timeout as int milliseconds, and a negative value
		// waits without a limit - use that for timeouts that do not fit into an int
		auto iMilliseconds = Remaining.milliseconds().count();
		int  iTimeout      = iMilliseconds > std::numeric_limits<int>::max() ? -1 : static_cast<int>(iMilliseconds);

#if !DEKAF2_IS_WINDOWS
		int iResult = ::poll(fds.data(), static_cast<nfds_t>(fds.size()), iTimeout);
#else
		int iResult = WSAPoll(fds.data(), static_cast<ULONG>(fds.size()), iTimeout);
#endif

		if (iResult == 0)
		{
			// timed out, no events
			return 0;
		}

#if !DEKAF2_IS_WINDOWS
		if (iResult < 0)
		{
			if (errno == EINTR)
			{
				// adjust remaining timeout after interrupt
				auto Elapsed = KDuration(KSteadyTime::now() - Start);

				if (Elapsed >= Remaining)
				{
					return 0;
				}

				Remaining -= Elapsed;
				continue;
			}

			kDebug(3, kGetSocketError());
			return -errno;
		}
#else
		if (iResult == SOCKET_ERROR)
		{
			kDebug(3, kGetSocketError());
			return -1;
		}
#endif
		return iResult;
	}

} // kPoll

//-----------------------------------------------------------------------------
int kPoll(int handle, int what, KDuration Timeout)
//-----------------------------------------------------------------------------
{
	struct pollfd pfd{};
	pfd.fd     = handle;
	pfd.events = what;

	// Windows event mask sanitization happens inside kPoll(KSpan<pollfd>, ..)
	int iResult = kPoll(KSpan<pollfd>(&pfd, 1), Timeout);

	return iResult > 0 ? pfd.revents : iResult;

} // kPoll


//-----------------------------------------------------------------------------
KPoll::~KPoll()
//-----------------------------------------------------------------------------
{
	Stop();

} // dtor

//-----------------------------------------------------------------------------
void KPoll::StartLocked()
//-----------------------------------------------------------------------------
{
	// check if the watcher thread is already running
	if (!m_Thread)
	{
		kDebug(1, "starting watcher");
		m_bStop  = false;
		// the name is for debugging tools like ps, top, or gdb, and for the log
		m_Thread = std::make_unique<std::thread>(kMakeThread(KThreadName(m_sThreadName), &KPoll::Watch, this));
	}

} // Start

//-----------------------------------------------------------------------------
void KPoll::Start()
//-----------------------------------------------------------------------------
{
	std::unique_lock<std::shared_mutex> Lock(m_Mutex);
	StartLocked();

} // Start

//-----------------------------------------------------------------------------
void KPoll::Stop()
//-----------------------------------------------------------------------------
{
	std::unique_ptr<std::thread> Thread;

	{
		std::unique_lock<std::shared_mutex> Lock(m_Mutex);

		if (m_Thread)
		{
			kDebug(1, "stopping watcher");
			m_bStop = true;
			Thread = std::move(m_Thread);
		}
	}

	if (Thread)
	{
		// wake the watcher from its poll - else it notices the stop only at the next timeout
		m_Interruptor.Wake();
		Thread->join();
		kDebug(1, "watcher stopped");
	}

} // Stop

//-----------------------------------------------------------------------------
void KPoll::SetThreadName(KStringView sName)
//-----------------------------------------------------------------------------
{
	// the name is read under m_Mutex when the watcher thread is started
	std::unique_lock<std::shared_mutex> Lock(m_Mutex);

	m_sThreadName = sName;

} // SetThreadName

//-----------------------------------------------------------------------------
void KPoll::Add(int fd, Parameters Parms)
//-----------------------------------------------------------------------------
{
	{
		std::unique_lock<std::shared_mutex> Lock(m_Mutex);

		// a fresh entry is armed by default
		Parms.bArmed = true;
		// and no poll has seen it yet
		Parms.bPolled = false;

#ifdef __cpp_lib_map_try_emplace
		m_FileDescriptors.insert_or_assign(fd, std::move(Parms));
#else
		auto it = m_FileDescriptors.find(fd);

		if (it != m_FileDescriptors.end())
		{
			it->second = std::move(Parms);
		}
		else
		{
			m_FileDescriptors.emplace(fd, std::move(Parms));
		}
#endif

		kDebug(2, "added file descriptor {}", fd);

		m_bModified = true;

		if (!m_Thread && m_bAutoStart)
		{
			StartLocked();
		}
	}

	// wake the watcher so it rebuilds the poll vector without waiting for the timeout
	m_Interruptor.Wake();

} // Add

//-----------------------------------------------------------------------------
bool KPoll::Remove(int fd)
//-----------------------------------------------------------------------------
{
	{
		std::unique_lock<std::shared_mutex> Lock(m_Mutex);

		if (m_FileDescriptors.erase(fd) != 1)
		{
			kDebug(2, "cannot remove file descriptor {}: not found", fd);
			return false;
		}

		kDebug(2, "removed file descriptor {}", fd);
		m_bModified = true;
	}

	m_Interruptor.Wake();

	return true;

} // Remove

//-----------------------------------------------------------------------------
void KPoll::Arm(int fd)
//-----------------------------------------------------------------------------
{
	{
		std::unique_lock<std::shared_mutex> Lock(m_Mutex);

		auto it = m_FileDescriptors.find(fd);

		if (it == m_FileDescriptors.end())
		{
			kDebug(2, "cannot arm file descriptor {}: not found", fd);
			return;
		}

		it->second.bArmed = true;
		m_ArmQueue.push_back(fd);
		m_bArmPending = true;
	}

	m_Interruptor.Wake();

} // Arm

//-----------------------------------------------------------------------------
void KPoll::BuildPollVec()
//-----------------------------------------------------------------------------
{
	m_Fds.clear();
	m_FdIndex.clear();

	// the interruptor always sits at index 0 (if available) and is never
	// swap-removed, so socket indices in m_FdIndex stay valid
	if (m_Interruptor.IsValid())
	{
		pollfd pfd{};
		pfd.fd     = m_Interruptor.GetFD();
		pfd.events = POLLIN;
		m_Fds.push_back(pfd);
	}

	std::unique_lock<std::shared_mutex> Lock(m_Mutex);

	// a rebuild subsumes any pending re-arms
	m_bModified   = false;
	m_bArmPending = false;
	m_ArmQueue.clear();

	m_Fds.reserve(m_Fds.size() + m_FileDescriptors.size());

	for (auto& FileDescriptor : m_FileDescriptors)
	{
		if (!FileDescriptor.second.bArmed)
		{
			// disarmed (currently processed by a worker)
			continue;
		}

		// the events of the next poll belong to this entry
		FileDescriptor.second.bPolled = true;

		// an fd without events is watched as well: poll() always reports POLLHUP,
		// POLLERR and POLLNVAL, and the disconnect watch of KREST relies on that

		pollfd pfd{};
		pfd.fd     = FileDescriptor.first;
		pfd.events = AdjustEvents(FileDescriptor.first, FileDescriptor.second.iEvents);
		m_FdIndex[FileDescriptor.first] = m_Fds.size();
		m_Fds.push_back(pfd);
	}

	kDebug(2, "built new poll fd vector with {} elements", m_FdIndex.size());

} // BuildPollVec

//-----------------------------------------------------------------------------
void KPoll::DrainArmQueue()
//-----------------------------------------------------------------------------
{
	std::unique_lock<std::shared_mutex> Lock(m_Mutex);

	m_bArmPending = false;

	for (auto fd : m_ArmQueue)
	{
		auto it = m_FileDescriptors.find(fd);

		if (it == m_FileDescriptors.end() || !it->second.bArmed)
		{
			continue;
		}

		if (m_FdIndex.find(fd) != m_FdIndex.end())
		{
			// already in the poll vector
			continue;
		}

		it->second.bPolled = true;

		pollfd pfd{};
		pfd.fd     = fd;
		pfd.events = AdjustEvents(fd, it->second.iEvents);
		m_FdIndex[fd] = m_Fds.size();
		m_Fds.push_back(pfd);
	}

	m_ArmQueue.clear();

} // DrainArmQueue

//-----------------------------------------------------------------------------
void KPoll::RemoveFromPollVec(int fd)
//-----------------------------------------------------------------------------
{
	auto it = m_FdIndex.find(fd);

	if (it == m_FdIndex.end())
	{
		return;
	}

	auto iIndex = it->second;
	auto iLast  = m_Fds.size() - 1;

	if (iIndex != iLast)
	{
		// swap the last entry into the freed slot and fix its index
		m_Fds[iIndex] = m_Fds[iLast];
		m_FdIndex[static_cast<int>(m_Fds[iIndex].fd)] = iIndex;
	}

	m_Fds.pop_back();
	m_FdIndex.erase(it);

} // RemoveFromPollVec

//-----------------------------------------------------------------------------
void KPoll::DispatchTriggered(int fd, uint16_t events)
//-----------------------------------------------------------------------------
{
	kDebug(2, "fd {}: event {}", fd, events);

	Parameters CBP;
	bool       bRemoveFromVec { false };

	{
		// lock the map
		std::unique_lock<std::shared_mutex> Lock(m_Mutex);

		// find the associated map entry
		auto it = m_FileDescriptors.find(fd);

		if (it == m_FileDescriptors.end())
		{
			// this fd is no more existing in the map - drop it from the poll vector
			kDebug(2, "could not find fd {}", fd);
			bRemoveFromVec = true;
		}
		else if (!it->second.bPolled)
		{
			// The entry was added after the poll vector was built: the event belongs
			// to a previous use of this fd number, which the system gives to the next
			// socket as soon as it is free. Add() has requested a new poll vector, the
			// next poll reports what is pending for this entry.
			kDebug(2, "fd {}: event for a previous use of the fd number, ignored", fd);
			return;
		}
		else if (it->second.bOnce)
		{
			// get callback and parm, and remove the file descriptor from the map
			CBP = std::move(it->second);
			m_FileDescriptors.erase(it);
			bRemoveFromVec = true;
		}
		else
		{
			// copy callback and parm
			CBP = it->second;

			if (it->second.bRearm)
			{
				// disarm until the consumer calls Arm() again - this serializes
				// dispatch of this fd while a worker processes the event
				it->second.bArmed = false;
				bRemoveFromVec    = true;
			}
		}
	}

	if (bRemoveFromVec)
	{
		RemoveFromPollVec(fd);
	}

	if (CBP.Callback)
	{
		kDebug(2, "calling callback for fd {}, param {}", fd, CBP.iParameter);

		// an exception from a callback must not end the watcher thread - all other
		// watched descriptors would go unserviced for the rest of the process lifetime
		DEKAF2_TRY
		{
			CBP.Callback(fd, events, CBP.iParameter);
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

} // DispatchTriggered

//-----------------------------------------------------------------------------
void KPoll::Watch()
//-----------------------------------------------------------------------------
{
	// force an initial build so the interruptor gets into the poll vector
	m_bModified = true;

	while (!m_bStop)
	{
		if (m_bModified)
		{
			BuildPollVec();
		}
		else if (m_bArmPending)
		{
			DrainArmQueue();
		}

		if (m_Fds.empty())
		{
			// no interruptor (e.g. Windows) and no fds to watch: sleep-wait for a change
			while (!m_bModified && !m_bArmPending && !m_bStop)
			{
				kSleep(m_Timeout ? m_Timeout : chrono::milliseconds(100));
			}
			continue;
		}

		auto iEvents = kPoll(m_Fds, m_Timeout);

		if (iEvents < 0)
		{
			kDebug(1, "stopping watcher: poll returned with error: {}", kGetSocketError());
			return;
		}

		if (iEvents <= 0)
		{
			continue;
		}

		// collect the fired socket fds first - dispatch and disarm may modify m_Fds
		std::vector<std::pair<int, uint16_t>> Fired;
		Fired.reserve(iEvents);

		for (const auto& pfd : m_Fds)
		{
			if (!pfd.revents)
			{
				continue;
			}

			if (m_Interruptor.IsValid() && pfd.fd == m_Interruptor.GetFD())
			{
				// just a wakeup - drain it and do not dispatch
				m_Interruptor.Clear();
			}
			else
			{
				// pfd.fd is SOCKET (unsigned, 64-bit) on Windows; dekaf2 tracks fds as int
				Fired.emplace_back(static_cast<int>(pfd.fd), static_cast<uint16_t>(pfd.revents));
			}

			if (--iEvents == 0)
			{
				break;
			}
		}

		for (const auto& Fire : Fired)
		{
			DispatchTriggered(Fire.first, Fire.second);
		}
	}

} // Watch

//-----------------------------------------------------------------------------
uint16_t KPoll::AdjustEvents(int fd, uint16_t iEvents) const
//-----------------------------------------------------------------------------
{
	return iEvents;

} // AdjustEvents

//-----------------------------------------------------------------------------
uint16_t KSocketWatch::AdjustEvents(int fd, uint16_t iEvents) const
//-----------------------------------------------------------------------------
{
#if DEKAF2_IS_MACOS
	// needed on macOS to detect disconnects
	// (this looks silly, but test it - it is needed - it is a known BSD quirk)
	iEvents |= POLLHUP;
#elif defined(POLLRDHUP)
	// Linux reports a reset of the connection with POLLHUP and POLLERR, which
	// poll() always reports, but the close of the remote end (a FIN) only with
	// POLLRDHUP - a remote end that only shuts down its writing side counts as
	// gone as well
	iEvents |= POLLRDHUP;
#endif

	return iEvents;

} // AdjustEvents

#if DEKAF2_IS_WINDOWS

namespace {

//-----------------------------------------------------------------------------
/// create a pair of connected loopback TCP sockets as a self-pipe - on Windows
/// the only fd type WSAPoll can wait on is a socket, so eventfd or pipes are
/// no option there. The code itself is platform independent.
bool kCreateLoopbackPair(int& iReadFd, int& iWriteFd)
//-----------------------------------------------------------------------------
{
	iReadFd  = -1;
	iWriteFd = -1;

#if DEKAF2_IS_WINDOWS
	using socket_t = SOCKET;
	const socket_t iInvalid = INVALID_SOCKET;
#else
	using socket_t = int;
	const socket_t iInvalid = -1;
#endif

	auto CloseSocket = [&](socket_t socket)
	{
		if (socket != iInvalid)
		{
#if DEKAF2_IS_WINDOWS
			::closesocket(socket);
#else
			::close(socket);
#endif
		}
	};

	auto SetNonBlocking = [](socket_t socket) -> bool
	{
#if DEKAF2_IS_WINDOWS
		u_long iMode = 1;
		return ::ioctlsocket(socket, FIONBIO, &iMode) == 0;
#else
		auto iFlags = ::fcntl(socket, F_GETFL, 0);
		return iFlags >= 0 && ::fcntl(socket, F_SETFL, iFlags | O_NONBLOCK) >= 0;
#endif
	};

	socket_t Listener = ::socket(AF_INET, SOCK_STREAM, 0);

	if (Listener == iInvalid)
	{
		return false;
	}

	socket_t Writer = iInvalid;
	socket_t Reader = iInvalid;
	bool     bOK    = false;

	do
	{
		sockaddr_in Address {};
		Address.sin_family      = AF_INET;
		Address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		Address.sin_port        = 0;

		if (::bind(Listener, reinterpret_cast<sockaddr*>(&Address), sizeof(Address)) != 0) break;
		if (::listen(Listener, 1) != 0) break;

		socklen_t iLen = sizeof(Address);
		if (::getsockname(Listener, reinterpret_cast<sockaddr*>(&Address), &iLen) != 0) break;

		Writer = ::socket(AF_INET, SOCK_STREAM, 0);
		if (Writer == iInvalid) break;
		if (::connect(Writer, reinterpret_cast<sockaddr*>(&Address), sizeof(Address)) != 0) break;

		Reader = ::accept(Listener, nullptr, nullptr);
		if (Reader == iInvalid) break;

		// make sure we accepted our own connect and not that of another local
		// process that raced us onto the listener port
		sockaddr_in Local {};
		sockaddr_in Peer  {};
		socklen_t   iLocalLen = sizeof(Local);
		socklen_t   iPeerLen  = sizeof(Peer);
		if (::getsockname(Writer, reinterpret_cast<sockaddr*>(&Local), &iLocalLen) != 0) break;
		if (::getpeername(Reader, reinterpret_cast<sockaddr*>(&Peer ), &iPeerLen ) != 0) break;
		if (Local.sin_port != Peer.sin_port) break;

		if (!SetNonBlocking(Reader) || !SetNonBlocking(Writer)) break;

		bOK = true;
	}
	while (false);

	CloseSocket(Listener);

	if (!bOK)
	{
		CloseSocket(Reader);
		CloseSocket(Writer);
		return false;
	}

	iReadFd  = static_cast<int>(Reader);
	iWriteFd = static_cast<int>(Writer);

	return true;

} // kCreateLoopbackPair

} // end of anonymous namespace

#endif // DEKAF2_IS_WINDOWS

//-----------------------------------------------------------------------------
KPollInterruptor::KPollInterruptor()
//-----------------------------------------------------------------------------
{
#if DEKAF2_IS_WINDOWS
	if (!kCreateLoopbackPair(m_fd, m_write_fd))
	{
		kDebug(2, "failed to create loopback socket pair: {}", kGetSocketError());
		m_fd       = -1;
		m_write_fd = -1;
	}
#elif DEKAF2_IS_LINUX
	m_fd = ::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
	if (m_fd < 0)
	{
		kDebug(2, "failed to create eventfd: {}", strerror(errno));
		m_fd = -1;
	}
#else
	int fds[2];
	if (::pipe(fds) == 0)
	{
		// Set both ends non-blocking and close-on-exec
		for (int fd : fds)
		{
			int flags = ::fcntl(fd, F_GETFL, 0);
			if (flags >= 0)
			{
				::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
			}
			flags = ::fcntl(fd, F_GETFD, 0);
			if (flags >= 0)
			{
				::fcntl(fd, F_SETFD, flags | FD_CLOEXEC);
			}
		}
		m_fd = fds[0];  // read end
		m_write_fd = fds[1];  // write end
	}
	else
	{
		kDebug(2, "failed to create pipe: {}", strerror(errno));
		m_fd = -1;
		m_write_fd = -1;
	}
#endif
} // ctor

//-----------------------------------------------------------------------------
KPollInterruptor::~KPollInterruptor()
//-----------------------------------------------------------------------------
{
	Close();
} // dtor

//-----------------------------------------------------------------------------
void KPollInterruptor::Wake()
//-----------------------------------------------------------------------------
{
	if (m_fd < 0) return;
#if DEKAF2_IS_LINUX
	eventfd_t value = 1;
	::eventfd_write(m_fd, value);
#elif DEKAF2_IS_WINDOWS
	char byte = 1;
	::send(static_cast<SOCKET>(m_write_fd), &byte, 1, 0);
#else
	char byte = 1;
	::write(m_write_fd, &byte, 1);
#endif
} // Wake

//-----------------------------------------------------------------------------
void KPollInterruptor::Clear()
//-----------------------------------------------------------------------------
{
	if (m_fd < 0) return;
#if DEKAF2_IS_LINUX
	eventfd_t value;
	::eventfd_read(m_fd, &value);
#elif DEKAF2_IS_WINDOWS
	char buf[16];
	while (::recv(static_cast<SOCKET>(m_fd), buf, sizeof(buf), 0) > 0) {}
#else
	char buf[16];
	while (::read(m_fd, buf, sizeof(buf)) > 0) {}
#endif
} // Clear

//-----------------------------------------------------------------------------
void KPollInterruptor::Close()
//-----------------------------------------------------------------------------
{
#if DEKAF2_IS_LINUX
	if (m_fd >= 0)
	{
		::close(m_fd);
		m_fd = -1;
	}
#elif DEKAF2_IS_WINDOWS
	if (m_fd >= 0)
	{
		::closesocket(static_cast<SOCKET>(m_fd));
		m_fd = -1;
	}
	if (m_write_fd >= 0)
	{
		::closesocket(static_cast<SOCKET>(m_write_fd));
		m_write_fd = -1;
	}
#else
	if (m_fd >= 0)
	{
		::close(m_fd);
		m_fd = -1;
	}
	if (m_write_fd >= 0)
	{
		::close(m_write_fd);
		m_write_fd = -1;
	}
#endif
} // Close

DEKAF2_NAMESPACE_END
