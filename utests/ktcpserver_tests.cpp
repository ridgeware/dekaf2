#include "catch.hpp"

#include <dekaf2/net/tcp/ktcpserver.h>
#include <dekaf2/net/tcp/ktcpstream.h>
#include <dekaf2/net/tls/ktlsstream.h>
#include <dekaf2/net/tls/ktlscontext.h>
#include <dekaf2/crypto/rsa/krsacert.h>
#include <dekaf2/crypto/rsa/krsakey.h>
#include <dekaf2/core/format/kformat.h>
#include <dekaf2/time/duration/kduration.h>
#include <dekaf2/system/os/ksystem.h>
#include <dekaf2/threading/primitives/kthreadsafe.h>
#include <openssl/opensslv.h>
#include <atomic>
#include <memory>
#include <thread>
#include <vector>

using namespace dekaf2;

// This test works, but somehow the signal gets the catch framework into
// a bad state so that other tests spuriously fail when this test is run.
// Therefore it is in general disabled, except when we want to explicitly
// test this use case.

TEST_CASE("KTCPServer::IsPortAvailable")
{
	// wildcard and explicit loopback must both be bindable on an unused port
	CHECK ( KTCPServer::IsPortAvailable(30306)              == true  );
	CHECK ( KTCPServer::IsPortAvailable(30306, "127.0.0.1") == true  );
	// an invalid address is not available, whatever the port
	CHECK ( KTCPServer::IsPortAvailable(30306, "not.an.ip.address") == false );
	CHECK ( KTCPServer::IsPortAvailable(30306, "127.0.0.1x")        == false );
	CHECK ( KTCPServer::IsPortAvailable(30306, "127.0.0.1:80")      == false );
	// the address as KIPAddress: an unspecified address is the wildcard
	CHECK ( KTCPServer::IsPortAvailable(30306, KIPAddress())                   == true );
	CHECK ( KTCPServer::IsPortAvailable(30306, KIPAddress(KIPAddress4(127,0,0,1))) == true );
	// an address that is none of this host (TEST-NET-1, RFC 5737)
	CHECK ( KTCPServer::IsPortAvailable(30306, KIPAddress(KIPAddress4(192,0,2,1))) == false );
}

namespace {

// answers the first request line with the same line
class EchoServer : public KTCPServer
{

public:

	EchoServer(uint16_t iPort, bool bTLS = false)
	: KTCPServer(iPort, bTLS, 5)
	{
	}

protected:

	void Session(KStream& stream, KStringView sRemoteEndPoint, int iSocketFd) override
	{
		KString sLine;

		if (stream.ReadLine(sLine))
		{
			stream.WriteLine(sLine).Flush();
		}
	}

}; // EchoServer

// connects to sEndpoint and returns true if the server echoes a line
bool Echo(KStringView sEndpoint)
{
	KTCPStream Stream(KTCPEndPoint(sEndpoint),
	                  KStreamOptions(KStreamOptions::CancelOnTimeout, chrono::milliseconds(500)));

	if (!Stream.Good())
	{
		return false;
	}

	Stream.WriteLine("ping").Flush();

	KString sLine;
	return Stream.ReadLine(sLine) && sLine == "ping";
}

#if OPENSSL_VERSION_NUMBER >= 0x30000000L
// connects with a TLS client that offers sGroups, and returns the key exchange
// group of the connection if the server echoes a line, else an empty string
KString EchoTLS(uint16_t iPort, KStringView sGroups)
{
	KTLSContext Client(false);

	if (!Client.SetGroups(sGroups))
	{
		return {};
	}

	KTLSStream Stream(Client, chrono::seconds(2));

	if (!Stream.Connect(KTCPEndPoint(kFormat("127.0.0.1:{}", iPort)), KStreamOptions(chrono::seconds(2))))
	{
		return {};
	}

	Stream.WriteLine("ping").Flush();

	KString sLine;

	if (!Stream.ReadLine(sLine) || sLine != "ping")
	{
		return {};
	}

	return Stream.GetTLSGroup();
}
#endif

} // end of anonymous namespace

TEST_CASE("KTCPServer bind address")
{
	SECTION("as KIPAddress")
	{
		EchoServer Server(0);
		CHECK   ( Server.SetBindAddress(KIPAddress(KIPAddress4(127,0,0,1))) == true );
		REQUIRE ( Server.Start(chrono::seconds(2), false) == true );
		CHECK   ( Echo(kFormat("127.0.0.1:{}", Server.GetPort())) == true );
		Server.Stop();
	}

	SECTION("an unspecified KIPAddress is refused")
	{
		// this is what a failed conversion from a string leaves: the server must
		// not listen on all interfaces then
		KIPError ec;
		KIPAddress Failed("not.an.ip.address", ec);
		CHECK ( ec );

		EchoServer Server(0);
		CHECK ( Server.SetBindAddress(Failed) == false );
		CHECK ( Server.Start(chrono::seconds(2), false) == false );
		CHECK ( Server.Error().contains("invalid bind address") );
		// a failed start still has to be stopped before the next one
		Server.Stop();

		// a valid address after that makes the server start
		CHECK   ( Server.SetBindAddress(KIPAddress(KIPAddress4(127,0,0,1))) == true );
		REQUIRE ( Server.Start(chrono::seconds(2), false) == true );
		Server.Stop();
	}

	SECTION("as text")
	{
		EchoServer Server(0);
		CHECK ( Server.SetBindAddress("not.an.ip.address") == false );
		CHECK ( Server.Start(chrono::seconds(2), false) == false );
		CHECK ( Server.Error().contains("invalid bind address 'not.an.ip.address'") );
		// a failed start still has to be stopped before the next one
		Server.Stop();

		// text behind an address makes it invalid
		CHECK ( Server.SetBindAddress("127.0.0.1x")    == false );
		CHECK ( Server.SetBindAddress("127.0.0.1:80")  == false );
		CHECK ( Server.SetBindAddress("127.0.0.1/8")   == false );

		// the wildcard address of a family is a valid bind address as text
		CHECK   ( Server.SetBindAddress("0.0.0.0") == true );
		REQUIRE ( Server.Start(chrono::seconds(2), false) == true );
		CHECK   ( Echo(kFormat("127.0.0.1:{}", Server.GetPort())) == true );
		Server.Stop();
	}

	SECTION("an empty text is all interfaces")
	{
		EchoServer Server(0);
		CHECK   ( Server.SetBindAddress("127.0.0.1") == true );
		CHECK   ( Server.SetBindAddress("")          == true );
		REQUIRE ( Server.Start(chrono::seconds(2), false) == true );
		CHECK   ( Echo(kFormat("127.0.0.1:{}", Server.GetPort())) == true );
		Server.Stop();
	}
}

TEST_CASE("KTCPServer ephemeral port")
{
	bool bHaveIPv6Loopback { false };

	// wildcard listener, dual stack where available
	{
		EchoServer Server(0);
		CHECK   ( Server.GetPort() == 0 );
		REQUIRE ( Server.Start(chrono::seconds(2), false) == true );

		auto iPort = Server.GetPort();
		CHECK ( iPort != 0 );
		CHECK ( Echo(kFormat("127.0.0.1:{}", iPort)) == true );
		bHaveIPv6Loopback = Echo(kFormat("[::1]:{}", iPort));

		Server.Stop();
	}

	// loopback-only listener on an ephemeral port
	{
		EchoServer Server(0);
		Server.SetBindAddress("127.0.0.1");
		REQUIRE ( Server.Start(chrono::seconds(2), false) == true );

		auto iPort = Server.GetPort();
		CHECK ( iPort != 0 );
		CHECK ( Echo(kFormat("127.0.0.1:{}", iPort)) == true );

		if (bHaveIPv6Loopback)
		{
			// the same port on another interface address must not connect
			CHECK ( Echo(kFormat("[::1]:{}", iPort)) == false );
		}

		Server.Stop();
	}
}

#ifdef DEKAF2_IS_MACOS

namespace {

// takes a connection and closes it without an answer
class SilentServer : public KTCPServer
{

public:

	SilentServer(uint16_t iPort)
	: KTCPServer(iPort, false, 2)
	{
	}

protected:

	void Session(KStream& stream, KStringView sRemoteEndPoint, int iSocketFd) override
	{
	}

}; // SilentServer

} // end of anonymous namespace

TEST_CASE("KTCPServer ephemeral port next to IPv4 listeners")
{
	// macOS picks the port of a dual stack listener without a look at the IPv4
	// listeners of other programs, and it hands the ports out in ascending order.
	// So listeners at the loopback address on every second port ahead are in the
	// way of the next picks.
	uint16_t iNext { 0 };

	{
		EchoServer Probe(0);
		REQUIRE ( Probe.Start(chrono::seconds(2), false) == true );
		iNext = Probe.GetPort();
		Probe.Stop();
	}

	std::vector<std::unique_ptr<SilentServer>> Others;

	for (uint32_t iPort = iNext + 2u; iPort < iNext + 40u && iPort <= 65535; iPort += 2)
	{
		auto Other = std::make_unique<SilentServer>(static_cast<uint16_t>(iPort));
		Other->SetBindAddress("127.0.0.1");

		// a port that somebody else has is left out
		if (Other->Start(chrono::seconds(2), false))
		{
			Others.push_back(std::move(Other));
		}
		else
		{
			Other->Stop();
		}
	}

	for (int iServer = 0; iServer < 8; ++iServer)
	{
		EchoServer Server(0);
		REQUIRE ( Server.Start(chrono::seconds(2), false) == true );
		// the answer comes from this server, and not from one of the others
		CHECK   ( Echo(kFormat("127.0.0.1:{}", Server.GetPort())) == true );
		Server.Stop();
	}

	for (auto& Other : Others)
	{
		Other->Stop();
	}
}

#endif // DEKAF2_IS_MACOS

#if OPENSSL_VERSION_NUMBER >= 0x30000000L
TEST_CASE("KTCPServer TLS groups")
{
	KRSAKey  Key(2048);
	KRSACert Cert;
	REQUIRE ( Cert.Create(Key, "localhost", "US", "", "DNS:localhost,IP:127.0.0.1") );

	// without a setting the server takes the groups of the TLS library
	{
		EchoServer Server(0, true);
		REQUIRE ( Server.SetTLSCertificates(Cert.GetPEM(), Key.GetPEM(true)) );
		REQUIRE ( Server.Start(chrono::seconds(2), false) == true );

		CHECK ( EchoTLS(Server.GetPort(), "secp256r1") == "secp256r1" );
		CHECK ( EchoTLS(Server.GetPort(), "secp384r1") == "secp384r1" );
	}

	// with a setting it accepts these groups only
	{
		EchoServer Server(0, true);
		REQUIRE ( Server.SetTLSCertificates(Cert.GetPEM(), Key.GetPEM(true)) );
		Server.SetTLSGroups("secp384r1");
		REQUIRE ( Server.Start(chrono::seconds(2), false) == true );

		CHECK ( EchoTLS(Server.GetPort(), "secp384r1")           == "secp384r1" );
		CHECK ( EchoTLS(Server.GetPort(), "secp256r1")           == ""          );
		// the client sends a key share for its first group, and the server asks for the second
		CHECK ( EchoTLS(Server.GetPort(), "secp256r1:secp384r1") == "secp384r1" );
	}

	// a list that the TLS library refuses
	{
		EchoServer Server(0, true);
		REQUIRE ( Server.SetTLSCertificates(Cert.GetPEM(), Key.GetPEM(true)) );
		Server.SetTLSGroups("secp384r1:NoSuchGroup");

		CHECK ( Server.Start(chrono::seconds(2), false) == false );
		CHECK ( Server.GetLastError().contains("NoSuchGroup") );
	}

	// a hybrid group with ML-KEM, if the TLS library has it - the TLS policy of
	// a system may leave it out of its defaults, the setting of the server adds it
	KTLSContext Probe(false);
	bool bHaveHybrid = Probe.SetGroups("X25519MLKEM768");

	if (bHaveHybrid)
	{
		EchoServer Server(0, true);
		REQUIRE ( Server.SetTLSCertificates(Cert.GetPEM(), Key.GetPEM(true)) );
		Server.SetTLSGroups("X25519MLKEM768:secp384r1");
		REQUIRE ( Server.Start(chrono::seconds(2), false) == true );

		CHECK ( EchoTLS(Server.GetPort(), "X25519MLKEM768") == "X25519MLKEM768" );
		CHECK ( EchoTLS(Server.GetPort(), "secp384r1")      == "secp384r1"      );
		CHECK ( EchoTLS(Server.GetPort(), "secp256r1")      == ""               );
	}

	// the name DEFAULT (OpenSSL >= 3.5) selects the built-in list of the TLS library, which
	// has the hybrid group, also where the TLS policy of the system has replaced that list
	if (bHaveHybrid && Probe.SetGroups("DEFAULT"))
	{
		EchoServer Server(0, true);
		REQUIRE ( Server.SetTLSCertificates(Cert.GetPEM(), Key.GetPEM(true)) );
		Server.SetTLSGroups("DEFAULT");
		REQUIRE ( Server.Start(chrono::seconds(2), false) == true );

		CHECK ( EchoTLS(Server.GetPort(), "X25519MLKEM768") == "X25519MLKEM768" );
		CHECK ( EchoTLS(Server.GetPort(), "secp384r1")      == "secp384r1"      );
	}
}
#endif

TEST_CASE("KTCPServer stop while accepting", "[.stress]")
{
	// Stop() must not close the acceptor while the IO thread chains the next accept for a
	// connection that just came in. Every round connects and stops after a short busy
	// wait, which runs from 0 to 63 microseconds over the rounds: the accept handler of
	// the connection runs only for a few microseconds, at a time that depends on the
	// machine, and the waits move the stop across it. It takes about a thousand rounds
	// to meet that window reliably, so the test is hidden as a stress test - run it
	// with dekaf2-utests "[stress]".
	for (int iRound = 0; iRound < 1000; ++iRound)
	{
		EchoServer Server(0);
		REQUIRE ( Server.Start(chrono::seconds(2), false) == true );

		KTCPStream Stream(KTCPEndPoint(kFormat("127.0.0.1:{}", Server.GetPort())),
		                  KStreamOptions(chrono::seconds(2)));
		REQUIRE ( Stream.Good() == true );

		KStopTime Wait;

		while (Wait.elapsed() < chrono::microseconds(iRound % 64))
		{
		}

		// the session waits for the client, which is still connected
		Server.Stop(false);
	}
}

TEST_CASE("KTCPServer restart after stop while accepting")
{
	// after a restart, Start() runs the accept handlers that a stop left pending, with
	// the acceptors that the stop closed - they have to return, and the restarted server
	// has to accept again
	EchoServer Server(0);

	for (int iRound = 0; iRound < 5; ++iRound)
	{
		REQUIRE ( Server.Start(chrono::seconds(2), false) == true );

		KTCPStream Stream(KTCPEndPoint(kFormat("127.0.0.1:{}", Server.GetPort())),
		                  KStreamOptions(chrono::seconds(2)));
		REQUIRE ( Stream.Good() == true );

		// the session waits for the client, which is still connected
		Server.Stop(false);
	}

	REQUIRE ( Server.Start(chrono::seconds(2), false) == true );
	CHECK   ( Echo(kFormat("127.0.0.1:{}", Server.GetPort())) == true );
	Server.Stop();
}

namespace {

// A server whose sessions use the members of the derived class, and therefore
// waits for them in its destructor. A session echoes one line, waits until the
// test lets it go on, and writes into a member.
class MemberServer : public KTCPServer
{

public:

	MemberServer(std::atomic<bool>& bRelease, std::atomic<int>& iEnded, bool bWaitInDestructor = true)
	: KTCPServer(0, false, 5)
	, m_bRelease(bRelease)
	, m_iEnded(iEnded)
	, m_bWaitInDestructor(bWaitInDestructor)
	{
	}

	~MemberServer()
	{
		if (m_bWaitInDestructor)
		{
			// the sessions use the members of this class
			Stop();
		}
	}

	// the sessions that have started
	int Started() const { return m_iStarted; }
	// what the sessions collected
	KString Collected() const { return *m_sCollected.shared(); }

protected:

	void Session(std::unique_ptr<KIOStreamSocket>& Stream) override
	{
		++m_iStarted;

		KString sLine;

		if (Stream->ReadLine(sLine))
		{
			Stream->WriteLine(sLine).Flush();
		}

		while (!m_bRelease)
		{
			kSleep(chrono::milliseconds(1));
		}

		*m_sCollected.unique() += sLine;
		++m_iEnded;
	}

private:

	std::atomic<bool>&   m_bRelease;
	std::atomic<int>&    m_iEnded;
	bool                 m_bWaitInDestructor;
	std::atomic<int>     m_iStarted { 0 };
	KThreadSafe<KString> m_sCollected;

}; // MemberServer

// a server whose session stops its own server
class SelfStopServer : public KTCPServer
{

public:

	SelfStopServer()
	: KTCPServer(0, false, 5)
	{
	}

	~SelfStopServer()
	{
		// the session uses a member of this class
		Stop();
	}

	std::atomic<int> iResult { -1 };

protected:

	void Session(std::unique_ptr<KIOStreamSocket>& Stream) override
	{
		// a session cannot wait for its own end
		iResult = Stop(false) ? 1 : 0;
	}

}; // SelfStopServer

// sets a flag after a while, from another thread
class DelayedRelease
{

public:

	DelayedRelease(std::atomic<bool>& bRelease, KDuration Delay)
	: m_Thread([&bRelease, Delay]()
	{
		kSleep(Delay);
		bRelease = true;
	})
	{
	}

	~DelayedRelease()
	{
		m_Thread.join();
	}

private:

	std::thread m_Thread;

}; // DelayedRelease

} // end of anonymous namespace

TEST_CASE("KTCPServer Stop")
{
	std::atomic<bool> bRelease { false };
	std::atomic<int>  iEnded   { 0 };

	SECTION("Stop() waits for a running session, Stop(false) does not")
	{
		MemberServer Server(bRelease, iEnded);
		REQUIRE ( Server.Start(chrono::seconds(2), false) == true );
		CHECK   ( Echo(kFormat("127.0.0.1:{}", Server.GetPort())) == true );
		CHECK   ( Server.Started() == 1 );

		CHECK ( Server.Stop(false) );
		CHECK ( iEnded == 0 );

		{
			DelayedRelease Release(bRelease, chrono::milliseconds(200));
			KStopTime Timer;
			CHECK ( Server.Stop() );
			CHECK ( iEnded == 1 );
			CHECK ( Timer.elapsed() >= chrono::milliseconds(150) );
		}

		CHECK ( Server.Collected() == "ping" );
	}

	SECTION("without sessions it returns at once, also when the server never ran")
	{
		MemberServer Never(bRelease, iEnded);
		CHECK ( Never.Stop() );

		MemberServer Server(bRelease, iEnded);
		REQUIRE ( Server.Start(chrono::seconds(2), false) == true );

		KStopTime Timer;
		CHECK ( Server.Stop() );
		CHECK ( Server.Stop() );
		CHECK ( Timer.elapsed() < chrono::seconds(2) );
		CHECK ( iEnded == 0 );
	}

	SECTION("the destructor of a derived class waits for its sessions")
	{
		DelayedRelease Release(bRelease, chrono::milliseconds(200));

		{
			MemberServer Server(bRelease, iEnded);
			REQUIRE ( Server.Start(chrono::seconds(2), false) == true );
			CHECK   ( Echo(kFormat("127.0.0.1:{}", Server.GetPort())) == true );
			CHECK   ( Echo(kFormat("127.0.0.1:{}", Server.GetPort())) == true );
			CHECK   ( iEnded == 0 );
			// the sessions write into the members of the server after this point
		}

		CHECK ( iEnded == 2 );
	}

	SECTION("the server starts again afterwards")
	{
		bRelease = true;

		MemberServer Server(bRelease, iEnded);

		for (int iRound = 1; iRound <= 3; ++iRound)
		{
			REQUIRE ( Server.Start(chrono::seconds(2), false) == true );
			CHECK   ( Echo(kFormat("127.0.0.1:{}", Server.GetPort())) == true );
			CHECK   ( Server.Stop() );
			CHECK   ( iEnded == iRound );
		}

		CHECK ( Server.Collected() == "pingpingping" );
	}

	SECTION("a session stops its own server")
	{
		SelfStopServer Server;
		REQUIRE ( Server.Start(chrono::seconds(2), false) == true );

		{
			KTCPStream Stream(KTCPEndPoint(kFormat("127.0.0.1:{}", Server.GetPort())),
			                  KStreamOptions(chrono::seconds(2)));
			REQUIRE ( Stream.Good() == true );

			for (int i = 0; i < 2000 && Server.iResult < 0; ++i)
			{
				kSleep(chrono::milliseconds(1));
			}
		}

		CHECK ( Server.iResult == 1 );
		CHECK ( Server.IsRunning() == false );
		// from outside it waits for the session
		CHECK ( Server.Stop() );
	}
}

#ifdef DEKAF2_ENABLE_KTCPSERVER_TEST

TEST_CASE("KTCPServer")
{
	KTCPServer server(6789, false);
	server.RegisterShutdownWithSignals({ SIGTERM });

	// now start a thread that waits a bit and then sends a SIGTERM
	std::thread t1([]()
	{
		kSleep(chrono::milliseconds(100));
		kill(kGetPid(), SIGTERM);
	});

	CHECK( server.Start(chrono::seconds(5), true) == true );

	t1.join();
}

#endif
