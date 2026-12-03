/*
 //
 // DEKAF(tm): Lighter, Faster, Smarter (tm)
 //
 // Copyright (c) 2025, Ridgeware, Inc.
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

// KTunnel knows three roles, named after the direction the traffic flows:
//
//   inlet -> relay -> outlet
//
// The RELAY is the publicly reachable rendezvous point: it accepts the
// control connections of the other roles, holds the configuration DB and
// the admin UI, and forwards traffic. Traffic enters either through TCP
// forward ports the relay opens itself, or through an INLET - an
// operator-side ktunnel that offers local ports and asks the relay for a
// channel to a tunnel BY NAME (the `ssh -L` equivalent). The OUTLET runs
// inside the target network (typically behind a firewall or a mobile IP
// network that does not allow incoming connections), dials OUT to the
// relay, and opens the final connections to the targets.
//
// The outlet connects via HTTPS (upgrading to websockets) to the relay and
// opens more data streams inside the websocket connection as requested by
// the relay, typically on request of incoming TCP connections there, raw
// or TLS or whatever encoded - the connection is fully transparent.
//
//         e.g. port 1234         e.g. port 443
//                                              |
// app    >>--TCP/TLS-->> KTunnel <<----TLS websocket----<< KTunnel >>--TCP/TLS-->> target(s)
//            data in     (relay)               |          (outlet)     data in
//          any protocol                        |                     any protocol
//                                     firewall |
//                       or e.g. mobile network |
//
// The control and data streams between the tunnel endpoints are multiplexed
// by a simple protocol over a TLS websocket connection, initiated from the
// outlet resp. inlet side.
//
// The tunnel connection can transport up to 16 million tunneled streams.

#include "ktunnel.h"
#include "ktunnel_admin.h"
#include "ktunnel_store.h"
#include <dekaf2/core/init/dekaf2.h> // KInit() + Dekaf::getInstance().Signals()
#include <dekaf2/core/types/kscopeguard.h>
#include <dekaf2/system/os/kservice.h>
#include <dekaf2/system/os/ksignals.h> // SIGINT/SIGTERM chain in RelayServer ctor
#include <dekaf2/system/filesystem/kfilesystem.h> // kReadAll for -pass-file
#include <dekaf2/crypto/auth/kpasswordhash.h>
#include <dekaf2/core/strings/kstringutils.h> // kSafeErase
#include <dekaf2/system/process/kpty.h>       // interactive shell login
#include <dekaf2/threading/execution/kthreads.h>
#include <dekaf2/io/readwrite/kreader.h>
#include <dekaf2/io/readwrite/kwriter.h>
#include <dekaf2/net/tcp/ktcpstream.h>  // CreateKTCPStream for the REPL 'check' command
#include <dekaf2/net/tls/ktlscontext.h>
#include <dekaf2/time/clock/ktime.h>
#include <dekaf2/time/duration/kbackoff.h>
#include <dekaf2/util/cli/kxterm.h>  // kPromptForPassword for -set-admin / -install
#include <dekaf2/containers/associative/kassociative.h>
#include <algorithm>
#include <csignal> // SIGINT, SIGTERM
#include <future>
#include <thread>
#include <atomic>
#include <array>

#if !defined(DEKAF2_IS_WINDOWS)
	#include <unistd.h>      // ::isatty check in CapturePassword
	#include <sys/stat.h>    // ::chmod for the persisted identity-key file
#endif

using namespace dekaf2;

thread_local int LogRing::s_iSuppressed { 0 };

// ==========================================================================
// AES handshake helpers (Ed25519 server identity, X25519 ECDH, HKDF-SHA256)
// ==========================================================================
//
// These live in an early anonymous namespace because both RelayServer's
// ctor (loading the server identity) and OutletHost::Run (installing the
// trust callback) need them. The bootstrap helpers in the late anonymous
// namespace at the bottom of this file (RunPrintFingerprint etc.) also use
// them. C++ lookup permits the late helpers to call the early ones; not the
// other way round.

namespace {

#if DEKAF2_HAS_ED25519

//-----------------------------------------------------------------------------
/// Resolve the default path for the Ed25519 server-identity PEM file.
/// Empty result means "AdHoc without -persist — generate ephemerally and
/// keep in memory only".
///
/// Otherwise the path lives next to the SQLite admin DB so a single backup
/// of $HOME/.config/ktunnel/ (or /var/lib/ktunnel/) captures both. AdHoc
/// installs with -persist that have no DB fall back to the user config dir,
/// which is where the DB *would* be — keeps the layout symmetric.
KString DefaultIdentityKeyPath(KStringView sDatabasePath, bool bAdHoc, bool bPersist)
//-----------------------------------------------------------------------------
{
	if (bAdHoc && !bPersist)
	{
		return KString{};   // ephemeral identity
	}

	if (!sDatabasePath.empty())
	{
		KString sDir{kDirname(sDatabasePath)};
		return kFormat("{}{}ktunnel_ed25519.pem", sDir, kDirSep);
	}

	return kFormat("{}{}ktunnel_ed25519.pem", kGetConfigPath(true), kDirSep);

} // DefaultIdentityKeyPath

//-----------------------------------------------------------------------------
/// Load an Ed25519 private key from @p sPath, or generate a fresh one if
/// the file does not exist and @p bGenerateIfMissing is true. When a key is
/// freshly generated AND @p sPath is non-empty, write it back as PEM with
/// mode 0600 so it survives across restarts. Empty @p sPath plus
/// @p bGenerateIfMissing means "give me an ephemeral key".
///
/// Returns null on any failure (parse error, write error, generation error).
std::shared_ptr<KEd25519Key> LoadOrGenerateIdentity(KStringViewZ sPath, bool bGenerateIfMissing)
//-----------------------------------------------------------------------------
{
	auto Key = std::make_shared<KEd25519Key>();

	if (!sPath.empty() && kFileExists(sPath))
	{
		KString sPEM;
		if (!kReadAll(sPath, sPEM))
		{
			KErr.FormatLine(">> ktunnel: cannot read identity key '{}'", sPath);
			return nullptr;
		}
		if (!Key->CreateFromPEM(sPEM))
		{
			KErr.FormatLine(">> ktunnel: cannot parse identity key '{}': {}",
			                sPath, Key->Error());
			return nullptr;
		}
		if (!Key->IsPrivateKey())
		{
			KErr.FormatLine(">> ktunnel: identity key at '{}' is a public key only "
			                "(need a private key to sign handshake frames)", sPath);
			return nullptr;
		}
		return Key;
	}

	if (!bGenerateIfMissing)
	{
		// Caller asked us to load only — missing file is not an error here,
		// just signal it by returning null. The caller (e.g. -fingerprint)
		// prints its own context-specific message.
		return nullptr;
	}

	if (!Key->Generate())
	{
		KErr.FormatLine(">> ktunnel: cannot generate Ed25519 identity: {}", Key->Error());
		return nullptr;
	}

	if (sPath.empty())
	{
		return Key;   // ephemeral, do not persist
	}

	KString sDir{kDirname(sPath)};
	if (!sDir.empty() && !kDirExists(sDir))
	{
		kCreateDir(sDir, DEKAF2_MODE_CREATE_CONFIG_DIR, true);
	}

	auto sPEM = Key->GetPEM(true);
	if (sPEM.empty() || !kWriteFile(sPath, sPEM))
	{
		KErr.FormatLine(">> ktunnel: cannot write identity key to '{}'", sPath);
		return nullptr;
	}

#if !defined(DEKAF2_IS_WINDOWS)
	// Lock down to user-only. kCreateDir already gave the parent dir 0700,
	// but kWriteFile uses the umask for the file itself — force 0600 here
	// so the private key cannot leak via a wide umask.
	::chmod(sPath.c_str(), 0600);
#endif

	return Key;

} // LoadOrGenerateIdentity

//-----------------------------------------------------------------------------
/// Trust-store backing the outlet's / inlet's `-trust-on-first-use` flow.
/// Tiny line-oriented file at $HOME/.config/ktunnel/known_servers, format
///   `<host>:<port> ed25519 <base64-of-32-byte-pubkey>`
/// per line. Comments (`#`) and blank lines are tolerated. Lookup keys are
/// the host:port string of the relay (matching
/// KTCPEndPoint::Serialize() output).
class KnownServers
{
public:

	explicit KnownServers(KString sPath) : m_sPath(std::move(sPath))
	{
		Load();
	}

	/// Returns the raw 32-byte public key associated with sHostPort, or
	/// an empty KString if no entry is known.
	DEKAF2_NODISCARD
	KString Lookup(KStringView sHostPort) const
	{
		auto it = m_Entries.find(sHostPort);
		return (it != m_Entries.end()) ? it->second : KString{};
	}

	/// Append (host, raw-pubkey) to the file. Creates the parent dir if
	/// missing. Returns false on any IO error.
	bool Add(KStringView sHostPort, KStringView sRawPubKey)
	{
		if (m_sPath.empty()) return false;

		KString sDir{kDirname(m_sPath)};
		if (!sDir.empty() && !kDirExists(sDir))
		{
			kCreateDir(sDir, DEKAF2_MODE_CREATE_CONFIG_DIR, true);
		}

		KString sContent;
		kReadAll(m_sPath, sContent);   // ok if file is missing
		if (!sContent.empty() && sContent.back() != '\n')
		{
			sContent.push_back('\n');
		}
		sContent += kFormat("{} ed25519 {}\n",
		                    sHostPort, KEncode::Base64(sRawPubKey));

		if (!kWriteFile(m_sPath, sContent)) return false;

		m_Entries[sHostPort] = sRawPubKey;
		return true;
	}

private:

	void Load()
	{
		if (m_sPath.empty() || !kFileExists(m_sPath)) return;

		KString sContent;
		if (!kReadAll(m_sPath, sContent)) return;

		for (auto sLine : sContent.Split('\n'))
		{
			while (!sLine.empty() && (sLine.front() == ' ' || sLine.front() == '\t'))
			{
				sLine.remove_prefix(1);
			}

			if (sLine.empty() || sLine.front() == '#') continue;

			auto vTokens = sLine.Split(' ');

			if (vTokens.size() < 3) continue;
			if (vTokens[1] != "ed25519") continue;

			auto sRaw = KDecode::Base64(vTokens[2]);
			if (sRaw.size() != 32) continue;

			m_Entries[vTokens[0]] = std::move(sRaw);
		}
	}

	KString                                m_sPath;
	KUnorderedMap<KString, KString>        m_Entries;

}; // KnownServers

//-----------------------------------------------------------------------------
/// Read a yes/no answer from stdin, with prompt. Defaults to false on any
/// unparseable input. Refuses to prompt at all if stdin is not a TTY (so a
/// systemd / launchd / cron context cannot silently accept a forged identity
/// just because the operator forgot -trust-fingerprint).
bool PromptYesNo(KStringView sPrompt)
//-----------------------------------------------------------------------------
{
#if !defined(DEKAF2_IS_WINDOWS)
	if (!::isatty(STDIN_FILENO)) return false;
#endif
	KOut.Write(sPrompt).Flush();
	KString sLine;
	kReadLine(KIn, sLine);
	sLine.Trim();
	sLine.MakeLower();
	return (sLine == "y" || sLine == "yes");

} // PromptYesNo

//-----------------------------------------------------------------------------
/// Build the initiator-side TrustCallback for KTunnel::Config. Captures the
/// trust policy by value so it remains valid for the lifetime of every
/// per-connection KTunnel::Config copy made in OutletHost::Run.
///
/// Trust decision precedence (matches the table in the design doc):
///   1. Explicit -trust-fingerprint:  match → accept; mismatch → reject
///   2. known_servers entry:          match → accept; mismatch → reject loudly
///   3. -trust-on-first-use:          interactive prompt; on "yes" persist
///   4. otherwise:                    reject with a Hilfe-text on stderr
KTunnel::TrustChecker BuildClientTrustCallback(const ExtendedConfig& Config)
//-----------------------------------------------------------------------------
{
	KString sExplicitFingerprint = Config.sTrustFingerprint;
	bool    bTOFU                = Config.bTrustOnFirstUse;
	KString sKnownServersPath    = Config.sKnownServersPath.empty()
	                             ? kFormat("{}{}known_servers",
	                                       kGetConfigPath(true), kDirSep)
	                             : Config.sKnownServersPath;

	return [sExplicitFingerprint, bTOFU, sKnownServersPath]
	       (KStringView sHostPort,
	        KStringView sRawPubKey,
	        KStringView sFingerprint) -> bool
	{
		if (!sExplicitFingerprint.empty())
		{
			if (sExplicitFingerprint == sFingerprint) return true;
			KErr.FormatLine(">> ktunnel: server fingerprint MISMATCH for {}", sHostPort);
			KErr.FormatLine(">>   expected: {}", sExplicitFingerprint);
			KErr.FormatLine(">>   received: {}", sFingerprint);
			return false;
		}

		KnownServers Store(sKnownServersPath);
		auto sStored = Store.Lookup(sHostPort);

		if (!sStored.empty())
		{
			if (sStored == sRawPubKey) return true;

			KErr.FormatLine(">> ktunnel: server identity for {} HAS CHANGED", sHostPort);
			KErr.FormatLine(">>   stored fingerprint:   {}", KTunnel::FormatFingerprint(sStored));
			KErr.FormatLine(">>   received fingerprint: {}", sFingerprint);
			KErr.FormatLine(">>   refusing to connect — possible man-in-the-middle.");
			KErr.FormatLine(">>   if the server identity was rotated intentionally,");
			KErr.FormatLine(">>   edit '{}' to remove the", sKnownServersPath);
			KErr.FormatLine(">>   stale line and reconnect with -trust-on-first-use.");
			return false;
		}

		if (!bTOFU)
		{
			KErr.FormatLine(">> ktunnel: server {} is not in known_servers", sHostPort);
			KErr.FormatLine(">>   fingerprint: {}", sFingerprint);
			KErr.FormatLine(">>   to accept this server, run again with one of:");
			KErr.FormatLine(">>     -trust-fingerprint '{}'", sFingerprint);
			KErr.FormatLine(">>     -trust-on-first-use   (writes to {})", sKnownServersPath);
			return false;
		}

		KOut.FormatLine("");
		KOut.FormatLine("The authenticity of '{}' cannot be established.", sHostPort);
		KOut.FormatLine("Ed25519 fingerprint is {}.", sFingerprint);

		if (!PromptYesNo("Are you sure you want to continue connecting (yes/no)? "))
		{
			KErr.FormatLine(">> ktunnel: connection refused by user");
			return false;
		}

		if (!Store.Add(sHostPort, sRawPubKey))
		{
			KErr.FormatLine(">> ktunnel: warning, could not write '{}' — will prompt again",
			                sKnownServersPath);
		}
		else
		{
			KOut.FormatLine("Permanently added '{}' to {}", sHostPort, sKnownServersPath);
		}
		return true;
	};

} // BuildClientTrustCallback

#endif // DEKAF2_HAS_ED25519

} // anonymous namespace (v2 handshake helpers)

//-----------------------------------------------------------------------------
void ExtendedConfig::PrintMessage(KStringView sMessage) const
//-----------------------------------------------------------------------------
{
	if (!bQuiet)
	{
		kWriteLine(sMessage);
	}
	else
	{
		kDebug(1, sMessage);
	}

} // ExtendedConfig::PrintMessage

//-----------------------------------------------------------------------------
bool RelayServer::VerifyOutletLogin (KStringView sOutlet, KStringView sSecret,
                                     const KTCPEndPoint& RemoteAddr)
//-----------------------------------------------------------------------------
{
	// AdHoc mode has no persistent `nodes` table, no password hashes. The
	// operator supplies one or more shared secrets on the CLI via
	// `-s <comma-separated>`; any of them grants access. sOutlet is
	// accepted but not verified — it is only used for log lines.
	if (!m_Store)
	{
		if (m_Config.Secrets.empty())
		{
			kDebug(1, "ad-hoc: tunnel login from {} rejected: no secrets configured", RemoteAddr);
			return false;
		}
		const bool bOk = m_Config.Secrets.contains(sSecret);
		kDebug(1, "ad-hoc: tunnel login from {} outlet '{}' {}",
		       RemoteAddr, sOutlet, bOk ? "accepted" : "rejected");
		return bOk;
	}

	// Rejection-path events are logged even for unknown nodes, so that an
	// operator looking at the events table can spot brute-force attempts.
	auto LogFail = [&](KStringView sDetail)
	{
		KTunnelStore::Event ev;
		ev.sKind     = "node_login_fail";
		ev.sOutlet     = sOutlet;
		ev.sRemoteIP = RemoteAddr.Serialize();
		ev.sDetail   = sDetail;
		m_Store->LogEvent(ev);
	};

	if (sOutlet.empty())
	{
		LogFail("empty outlet name");
		return false;
	}

	auto oOutlet = m_Store->GetOutlet(sOutlet);

	// A missing or disabled row spends the time of a password check, so that it
	// cannot be distinguished from a wrong password by response time.
	KString sPassword(sSecret);

	if (!oOutlet)
	{
		m_PasswordHash->SpendValidationTime(sPassword);
		LogFail("unknown outlet");
		return false;
	}

	if (!oOutlet->bEnabled)
	{
		m_PasswordHash->SpendValidationTime(sPassword);
		LogFail("outlet disabled");
		return false;
	}

	KString sNewHash;

	if (!m_PasswordHash->ValidatePassword(sPassword, oOutlet->sPasswordHash, sNewHash))
	{
		LogFail("bad password");
		return false;
	}

	if (!sNewHash.empty())
	{
		// the stored hash was one of bcrypt, or of a lower cost
		m_Store->UpdateOutletPasswordHash(sOutlet, sNewHash);
	}

	m_Store->SetOutletLastLogin(sOutlet, KUnixTime::now());

	KTunnelStore::Event ev;
	ev.sKind     = "node_login_ok";
	ev.sOutlet   = sOutlet;
	ev.sRemoteIP = RemoteAddr.Serialize();
	ev.sDetail   = "tunnel";
	m_Store->LogEvent(ev);

	return true;

} // VerifyOutletLogin

//-----------------------------------------------------------------------------
bool RelayServer::VerifyInletLogin (KStringView sInlet, KStringView sSecret,
                                       const KTCPEndPoint& RemoteAddr)
//-----------------------------------------------------------------------------
{
	// inlet identities live only in the stateful store - AdHoc mode has
	// no inlet store and therefore no inlet role at all
	if (!m_Store)
	{
		kDebug(1, "inlet login from {} rejected: ad-hoc mode has no inlet accounts", RemoteAddr);
		return false;
	}

	auto LogFail = [&](KStringView sDetail)
	{
		KTunnelStore::Event ev;
		ev.sKind     = "inlet_login_fail";
		ev.sAdmin    = sInlet;   // the inlet name is the actor here
		ev.sRemoteIP = RemoteAddr.Serialize();
		ev.sDetail   = sDetail;
		m_Store->LogEvent(ev);
	};

	if (sInlet.empty())
	{
		LogFail("empty inlet name");
		return false;
	}

	auto oInlet = m_Store->GetInlet(sInlet);

	// as in VerifyOutletLogin, a missing or disabled row spends the time of a
	// password check
	KString sPassword(sSecret);

	if (!oInlet)
	{
		m_PasswordHash->SpendValidationTime(sPassword);
		LogFail("unknown inlet");
		return false;
	}

	if (!oInlet->bEnabled)
	{
		m_PasswordHash->SpendValidationTime(sPassword);
		LogFail("inlet disabled");
		return false;
	}

	KString sNewHash;

	if (!m_PasswordHash->ValidatePassword(sPassword, oInlet->sPasswordHash, sNewHash))
	{
		LogFail("bad password");
		return false;
	}

	if (!sNewHash.empty())
	{
		// the stored hash was one of bcrypt, or of a lower cost
		m_Store->UpdateInletPasswordHash(sInlet, sNewHash);
	}

	m_Store->SetInletLastLogin(sInlet, KUnixTime::now());

	KTunnelStore::Event ev;
	ev.sKind     = "inlet_login_ok";
	ev.sAdmin    = sInlet;
	ev.sRemoteIP = RemoteAddr.Serialize();
	ev.sDetail   = "inlet tunnel";
	m_Store->LogEvent(ev);

	return true;

} // VerifyInletLogin

//-----------------------------------------------------------------------------
void RelayServer::RegisterActiveTunnel (KStringView sOutlet,
                                          const KTCPEndPoint& RemoteAddr,
                                          std::shared_ptr<KTunnel> Tunnel)
//-----------------------------------------------------------------------------
{
	std::shared_ptr<KTunnel> Prev; // destroy outside the lock

	{
		auto Tunnels = m_ActiveTunnels.unique();

		auto it = Tunnels->find(sOutlet);
		if (it != Tunnels->end())
		{
			// Same outlet logged in twice: evict the old tunnel. Dropping
			// it outside the lock keeps us from holding the mutex while
			// the previous Run()-thread tears things down.
			Prev = std::move(it->second.Tunnel);
			it->second.Tunnel       = std::move(Tunnel);
			it->second.EndpointAddr = RemoteAddr;
			it->second.tConnected   = KUnixTime::now();
		}
		else
		{
			ActiveTunnel at;
			at.sOutlet        = sOutlet;
			at.EndpointAddr = RemoteAddr;
			at.tConnected   = KUnixTime::now();
			at.Tunnel       = std::move(Tunnel);
			Tunnels->emplace(at.sOutlet, std::move(at));
		}
	}

	if (Prev)
	{
		kDebug(1, "evicting previous tunnel for outlet '{}'", sOutlet);
		Prev->Stop();
	}

} // RegisterActiveTunnel

//-----------------------------------------------------------------------------
void RelayServer::UnregisterActiveTunnel (KStringView sOutlet,
                                            const std::shared_ptr<KTunnel>& Tunnel)
//-----------------------------------------------------------------------------
{
	auto Tunnels = m_ActiveTunnels.unique();

	auto it = Tunnels->find(sOutlet);
	if (it != Tunnels->end() && it->second.Tunnel == Tunnel)
	{
		Tunnels->erase(it);
	}

} // UnregisterActiveTunnel

//-----------------------------------------------------------------------------
std::shared_ptr<KTunnel> RelayServer::PickDefaultTunnel () const
//-----------------------------------------------------------------------------
{
	auto Tunnels = m_ActiveTunnels.shared();

	if (Tunnels->empty())
	{
		return {};
	}
	// Stable "first by outlet-name" — used for the wildcard-owner path
	// (CLI-synthesised "cli" listener). DB-configured tunnels always
	// supply a concrete owner and take the GetTunnelForOutlet() branch
	// in ForwardStreamForOwner instead.
	return Tunnels->begin()->second.Tunnel;

} // PickDefaultTunnel

//-----------------------------------------------------------------------------
std::vector<RelayServer::ActiveTunnel> RelayServer::SnapshotActiveTunnels () const
//-----------------------------------------------------------------------------
{
	std::vector<ActiveTunnel> out;

	auto Tunnels = m_ActiveTunnels.shared();
	out.reserve(Tunnels->size());
	for (const auto& kv : *Tunnels)
	{
		out.push_back(kv.second);
	}
	return out;

} // SnapshotActiveTunnels

//-----------------------------------------------------------------------------
std::shared_ptr<KTunnel> RelayServer::GetTunnelForOutlet (KStringView sOutlet) const
//-----------------------------------------------------------------------------
{
	auto Tunnels = m_ActiveTunnels.shared();
	auto it = Tunnels->find(sOutlet);
	return (it == Tunnels->end()) ? std::shared_ptr<KTunnel>{} : it->second.Tunnel;

} // GetTunnelForOutlet

//-----------------------------------------------------------------------------
bool RelayServer::ConfigureACME (KStringView sDomains,
                                   KStringView sContact,
                                   KStringView sDirectory,
                                   bool        bNoVerify)
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_ACMEMutex);

	if (m_AcmeManager)
	{
		m_AcmeManager->Stop();
		m_AcmeManager.reset();
	}

	m_sACMEDomains   = sDomains;
	m_sACMEContact   = sContact;
	m_sACMEDirectory = sDirectory;
	m_bACMENoVerify  = bNoVerify;
	m_sACMEError.clear();

	if (sDomains.empty())
	{
		return true;
	}

	if (!m_TLSContext)
	{
		m_sACMEError = "no TLS context - is the server running with TLS?";
		return false;
	}

	KAcmeManager::Options Options;

	for (const auto sDomain : sDomains.Split(","))
	{
		Options.Domains.push_back(KString(sDomain));
	}

	Options.Acme.sContact   = sContact;
	Options.Acme.bVerifyTLS = !bNoVerify;

	if (!sDirectory.empty())
	{
		Options.Acme.sDirectoryURL = sDirectory;
	}

	m_AcmeManager = std::make_unique<KAcmeManager>(std::move(Options));

	if (!m_AcmeManager->Start(*m_TLSContext))
	{
		m_sACMEError = m_AcmeManager->Error();
		m_AcmeManager.reset();
		return false;
	}

	m_Config.Message("ACME certificates for {} - the tls-alpn-01 validation "
	                 "connects to port 443 of these domains and must reach "
	                 "this server (local port {})",
	                 sDomains, m_Config.iPort);

	return true;

} // ConfigureACME

//-----------------------------------------------------------------------------
void RelayServer::SetLogLevel (int iLevel)
//-----------------------------------------------------------------------------
{
	KLog::getInstance().SetLevel(iLevel);

	if (m_Store)
	{
		m_Store->SetSetting("log_level", KString::to_string(iLevel));
	}

} // SetLogLevel

//-----------------------------------------------------------------------------
RelayServer::ACMEStatus RelayServer::GetACMEStatus () const
//-----------------------------------------------------------------------------
{
	std::lock_guard<std::mutex> Lock(m_ACMEMutex);

	ACMEStatus Status;
	Status.bEnabled   = (m_AcmeManager != nullptr);
	Status.sDomains   = m_sACMEDomains;
	Status.sContact   = m_sACMEContact;
	Status.sDirectory = m_sACMEDirectory;
	Status.sError     = m_sACMEError;
	Status.bNoVerify  = m_bACMENoVerify;

	if (m_AcmeManager)
	{
		Status.ValidUntil = m_AcmeManager->ValidUntil();

		// while no certificate is installed, surface what the last order said
		if (Status.ValidUntil == KUnixTime() && m_AcmeManager->HasError())
		{
			Status.sError = m_AcmeManager->Error();
		}
	}

	return Status;

} // GetACMEStatus

//-----------------------------------------------------------------------------
void RelayServer::ControlStream(std::unique_ptr<KIOStreamSocket> Stream)
//-----------------------------------------------------------------------------
{
	// Capture the peer address before we hand the stream to KTunnel (the
	// ctor moves the unique_ptr in, so we cannot read GetEndPointAddress()
	// off it afterwards without going through the tunnel).
	const auto EndpointAddress = Stream->GetEndPointAddress();

	// We copy the server-wide KTunnel::Config (slicing ExtendedConfig down
	// to its KTunnel::Config base) so that per-connection AuthCallback
	// captures do not race across parallel clients.
	KTunnel::Config TunnelCfg = m_Config;

	// overlay the runtime-tunable settings - they may have been changed
	// in the admin UI since process start
	{
		auto Tunables = m_Tunables.shared();
		TunnelCfg.Timeout                 = Tunables->Timeout;
		TunnelCfg.ConnectTimeout          = Tunables->ConnectTimeout;
		TunnelCfg.ControlPing             = Tunables->ControlPing;
		TunnelCfg.iMaxTunneledConnections = Tunables->iMaxTunneledConnections;
	}

	// The auth callback runs inside KTunnel::WaitForLogin on the tunnel's
	// Run() thread. To get the verified outlet name back onto this
	// (ControlStream) thread so we can register the tunnel in the
	// per-outlet map, we hand the outcome through a shared promise. An
	// atomic guard keeps set_value() from being called twice if the
	// tunnel ever retries the auth step.
	auto LoginPromise = std::make_shared<std::promise<KString>>();
	auto LoginFuture  = LoginPromise->get_future();
	auto LoginFired   = std::make_shared<std::atomic<bool>>(false);

#if DEKAF2_HAS_ED25519
	// Hand the loaded server identity to KTunnel so its WaitForLogin
	// can sign the v2 hello-ack with it. Null-pointer is fine when
	// bAESPayload is false — the core code only dereferences it inside
	// the v2 handshake path.
	TunnelCfg.ServerIdentity = m_ServerIdentity;
#endif

	TunnelCfg.AuthCallback = [this, LoginPromise, LoginFired, EndpointAddress]
	                         (KStringView sOutlet, KStringView sSecret) -> bool
	{
		const bool bOK = VerifyOutletLogin(sOutlet, sSecret, EndpointAddress);

		if (!LoginFired->exchange(true))
		{
			if (bOK) LoginPromise->set_value(sOutlet);
			else     LoginPromise->set_value({});
		}

		return bOK;
	};

	auto Tunnel = std::make_shared<KTunnel>(TunnelCfg, std::move(Stream));

	// Register the tunnel in m_ControlTunnels *before* we spawn the Run()
	// thread, so a SIGINT landing between std::make_shared and the spawn
	// still reaches this peer via Shutdown(). Removal on the way out goes
	// through a scope guard and also purges any stale expired weak_ptrs
	// that accumulated since the last ControlStream finished — cheap
	// opportunistic cleanup so the vector does not grow unbounded.
	{
		m_ControlTunnels.unique()->emplace_back(Tunnel);
	}
	KAtScopeEnd(
		auto Tunnels = m_ControlTunnels.unique();

		for (auto it = Tunnels->begin(); it != Tunnels->end(); )
		{
			auto Locked = it->lock();

			if (!Locked || Locked == Tunnel)
			{
				it = Tunnels->erase(it);
			}
			else
			{
				++it;
			}
		}
	);

	m_Config.Message("[control]: opened control stream from {}", EndpointAddress);

	// Run the tunnel on a dedicated thread so this method can observe the
	// login outcome and keep the per-user registry in sync.
	std::thread TunnelThread = kMakeThread([this, Tunnel, EndpointAddress]()
	{
		// tunnel disconnects are expected business-as-usual (peer gone,
		// bad frame, etc.) and not exceptions - log at debug severity and
		// let the thread exit normally. Anything that escapes this catch
		// will still be caught by kMakeThread()'s outer handler.
		try
		{
			Tunnel->Run();
		}
		catch (const std::exception& ex)
		{
			kDebug(1, "tunnel run: {}", ex.what());

			// In Stateful mode also persist a "handshake_fail" event for
			// every v2-handshake exception, so the operator can see the
			// actual reason on the admin UI / via direct DB inspection
			// instead of having to crank up kDebug. We key off the
			// "v2 handshake:" prefix that KTunnel::SetupEncryption
			// consistently uses; "login rejected ..." is already logged
			// from VerifyOutletLogin as a "node_login_fail" event so it does
			// NOT need a duplicate entry here.
			if (m_Store)
			{
				KStringView sWhat = ex.what();
				if (sWhat.starts_with("v2 handshake:"))
				{
					KTunnelStore::Event ev;
					ev.sKind     = "handshake_fail";
					ev.sOutlet     = Tunnel->GetLoginNode();   // empty if hello frame never parsed
					ev.sRemoteIP = EndpointAddress.Serialize();
					ev.sDetail   = sWhat;
					m_Store->LogEvent(ev);
				}
			}
		}
	});

	// Wait up to ConnectTimeout for the auth callback to fire. If the
	// login never arrives (peer gone, bad frame, etc.) the tunnel's
	// Run() will have thrown by then and we fall through to join().
	KString sOutlet;
	auto tWait = std::chrono::milliseconds(m_Config.ConnectTimeout.milliseconds().count());

	if (LoginFuture.wait_for(tWait) == std::future_status::ready)
	{
		sOutlet = LoginFuture.get();
	}

	bool bRegistered = false;

	if (!sOutlet.empty())
	{
		RegisterActiveTunnel(sOutlet, EndpointAddress, Tunnel);
		bRegistered = true;

		if (TunnelCfg.bAESPayload)
		{
			m_Config.Message("[control]: tunnel '{}' active from {}, key exchange {}",
			                 sOutlet, EndpointAddress, Tunnel->GetKeyExchange());
		}
		else
		{
			m_Config.Message("[control]: tunnel '{}' active from {}", sOutlet, EndpointAddress);
		}
	}
	else
	{
		m_Config.Message("[control]: login failed or timed out from {}", EndpointAddress);
	}

	TunnelThread.join();

	if (bRegistered)
	{
		UnregisterActiveTunnel(sOutlet, Tunnel);

		if (m_Store)
		{
			KTunnelStore::Event ev;
			ev.sKind     = "tunnel_disconnect";
			ev.sOutlet   = sOutlet;
			ev.sRemoteIP = EndpointAddress.Serialize();
			ev.sDetail   = kFormat("rx={} tx={}", Tunnel->GetBytesRx(), Tunnel->GetBytesTx());
			m_Store->LogEvent(ev);
		}
	}

	m_Config.Message("[control]: closed control stream from {}", EndpointAddress);

} // ControlStream

//-----------------------------------------------------------------------------
void RelayServer::InletStream (std::unique_ptr<KIOStreamSocket> Stream)
//-----------------------------------------------------------------------------
{
	const auto EndpointAddress = Stream->GetEndPointAddress();

	kDebug(1, "[inlet]: opened inlet stream from {}", EndpointAddress);

	KTunnel::Config TunnelCfg = m_Config;

	{
		auto Tunables = m_Tunables.shared();
		TunnelCfg.Timeout                 = Tunables->Timeout;
		TunnelCfg.ConnectTimeout          = Tunables->ConnectTimeout;
		TunnelCfg.ControlPing             = Tunables->ControlPing;
		TunnelCfg.iMaxTunneledConnections = Tunables->iMaxTunneledConnections;
	}

#if DEKAF2_HAS_ED25519
	TunnelCfg.ServerIdentity = m_ServerIdentity;
#endif

	// the verified inlet name, needed by the relay below for its
	// authorisation check. Written by the auth callback on the tunnel's
	// Run() thread before any Connect frame can arrive
	auto sInletName = std::make_shared<KThreadSafe<KString>>();
	// filled right after the tunnel exists - the auth callback only runs
	// once Run() is going, so it always sees the assigned pointer
	auto TunnelHolder = std::make_shared<std::weak_ptr<KTunnel>>();

	TunnelCfg.AuthCallback = [this, sInletName, TunnelHolder, EndpointAddress]
	                         (KStringView sInlet, KStringView sSecret) -> bool
	{
		if (!VerifyInletLogin(sInlet, sSecret, EndpointAddress)) return false;

		*sInletName->unique() = sInlet;

		// make the session visible to the admin UI
		if (auto Live = TunnelHolder->lock())
		{
			ActiveInletEntry entry;
			entry.sName        = sInlet;
			entry.EndpointAddr = EndpointAddress;
			entry.tConnected   = KUnixTime::now();
			entry.Tunnel       = Live;

			m_ActiveInlets.unique()->emplace(Live.get(), std::move(entry));
		}

		return true;
	};

	// An inlet never dials a host: it names a tunnel, and we relay the
	// channel into the tunnel of the outlet that owns that row. This is
	// what keeps an inlet account from turning the relay into an
	// open proxy.
	TunnelCfg.ConnectCallback = [this, sInletName, EndpointAddress]
	                            (std::shared_ptr<KTunnel::Connection> InletChannel,
	                             KTCPEndPoint Requested)
	{
		const KString sInlet    = *sInletName->shared();
		// the "endpoint" carries the tunnel name in its domain part -
		// KTCPEndPoint round-trips a bare name with port 0
		const KString sTunnelName(Requested.Domain.get());

		auto Reject = [&](KStringView sReason)
		{
			kDebug(1, "[inlet {}]: refusing '{}': {}", sInlet, sTunnelName, sReason);

			if (m_Store)
			{
				KTunnelStore::Event ev;
				ev.sKind       = "inlet_reject";
				ev.sAdmin      = sInlet;
				ev.sTunnelName = sTunnelName;
				ev.sRemoteIP   = EndpointAddress.Serialize();
				ev.sDetail     = sReason;
				m_Store->LogEvent(ev);
			}
		};

		if (!m_Store)                { Reject("no store");            return; }
		if (sTunnelName.empty())     { Reject("no tunnel requested"); return; }

		auto oInlet = m_Store->GetInlet(sInlet);

		if (!oInlet || !oInlet->bEnabled)
		{
			Reject("inlet account is gone or disabled");
			return;
		}

		// empty allow list means every configured tunnel
		if (!oInlet->sAllowTunnels.empty())
		{
			bool bAllowed { false };

			for (auto sAllowed : oInlet->sAllowTunnels.Split(","))
			{
				if (sAllowed == sTunnelName) { bAllowed = true; break; }
			}

			if (!bAllowed)
			{
				Reject(kFormat("tunnel '{}' is not in the inlet's allow list", sTunnelName));
				return;
			}
		}

		auto oTunnel = m_Store->GetTunnel(sTunnelName);

		if (!oTunnel)            { Reject("no such tunnel");        return; }
		if (!oTunnel->bEnabled)  { Reject("tunnel is disabled");    return; }

		auto OutletTunnel = GetTunnelForOutlet(oTunnel->sOutlet);

		if (!OutletTunnel)
		{
			Reject(kFormat("outlet '{}' is not currently connected", oTunnel->sOutlet));
			return;
		}

		const KTCPEndPoint Target(oTunnel->sTargetHost, oTunnel->iTargetPort);

		auto OutletChannel = OutletTunnel->OpenForward(Target);

		if (!OutletChannel)
		{
			Reject(kFormat("cannot open a channel on outlet '{}'", oTunnel->sOutlet));
			return;
		}

		const auto sPeerLabel = kFormat("inlet {} @ {}", sInlet, EndpointAddress);
		InletChannel->SetPeer(sPeerLabel);
		InletChannel->SetTarget(Target);
		// the outlet-side channel is the one the admin UI lists under the
		// outlet's tunnel - without this it would show an empty source
		OutletChannel->SetPeer(sPeerLabel);

		kDebug(1, "[inlet {}]: relaying '{}' to {} via outlet '{}'",
		       sInlet, sTunnelName, Target, oTunnel->sOutlet);

		if (m_Store)
		{
			KTunnelStore::Event ev;
			ev.sKind       = "inlet_forward";
			ev.sAdmin      = sInlet;
			ev.sOutlet     = oTunnel->sOutlet;
			ev.sTunnelName = sTunnelName;
			ev.sRemoteIP   = EndpointAddress.Serialize();
			ev.sDetail     = kFormat("forwarding to {}", Target);
			m_Store->LogEvent(ev);
		}

		// Bridge the two channels. One direction runs on this thread, the
		// other on a helper - both end as soon as either side closes.
		std::atomic<bool> bQuit { false };

		auto OutletToInlet = kMakeThread(KThreadName("clientrelay"), [&bQuit, OutletChannel, InletChannel]()
		{
			KString sData;
			while (!bQuit.load(std::memory_order_acquire) && OutletChannel->ReadData(sData))
			{
				InletChannel->WriteData(std::move(sData));
			}
			bQuit.store(true, std::memory_order_release);
			// unblock the other direction
			InletChannel->Disconnect();
		});

		KString sData;
		while (!bQuit.load(std::memory_order_acquire) && InletChannel->ReadData(sData))
		{
			OutletChannel->WriteData(std::move(sData));
		}
		bQuit.store(true, std::memory_order_release);

		OutletTunnel->CloseRepl(OutletChannel);   // Disconnect + free the channel slot
		OutletToInlet.join();

		kDebug(1, "[inlet {}]: relay for '{}' closed", sInlet, sTunnelName);
	};

	auto Tunnel = std::make_shared<KTunnel>(TunnelCfg, std::move(Stream));

	*TunnelHolder = Tunnel;

	{
		m_ControlTunnels.unique()->emplace_back(Tunnel);
	}

	KAtScopeEnd( m_ActiveInlets.unique()->erase(Tunnel.get()) );

	DEKAF2_TRY
	{
		Tunnel->Run();
	}
	DEKAF2_CATCH (const std::exception& ex)
	{
		kDebug(1, "[inlet]: {}", ex.what());

		// Mirror what ControlStream does for outlets: persist the
		// v2-handshake reason so the operator sees WHY an inlet could not
		// get in - without this, a mismatched -aes setting looks like
		// complete silence on the admin UI. A rejected login is already
		// logged from VerifyInletLogin as inlet_login_fail and needs no
		// duplicate here.
		if (m_Store)
		{
			KStringView sWhat = ex.what();

			if (sWhat.starts_with("v2 handshake:"))
			{
				KTunnelStore::Event ev;
				ev.sKind     = "inlet_handshake_fail";
				ev.sAdmin    = *sInletName->shared();   // empty if never authenticated
				ev.sRemoteIP = EndpointAddress.Serialize();
				ev.sDetail   = sWhat;
				m_Store->LogEvent(ev);
			}
		}
	}

	kDebug(1, "[inlet]: closed inlet stream from {}", EndpointAddress);

} // InletStream

//-----------------------------------------------------------------------------
KTunnel::ConnectResult
RelayServer::ForwardStreamForOwner (KIOStreamSocket&    Downstream,
                                      const KTCPEndPoint& Endpoint,
                                      KStringView         sOwner)
//-----------------------------------------------------------------------------
{
	kDebug(1, "per-owner forward: from={} owner={} target={}",
	       Downstream.GetEndPointAddress(), sOwner, Endpoint);

	if (Endpoint.empty())
	{
		throw KError("missing target endpoint definition with domain:port");
	}

	// Wildcard owner ("*" or empty) → first-come-first-served across
	// all currently-connected tunnels. This is the path used by the
	// synthetic "cli" listener that mirrors the legacy
	// `-f <port> -t <target>` CLI configuration.
	const bool bWildcard = sOwner.empty() || sOwner == "*";

	auto Tunnel = bWildcard ? PickDefaultTunnel() : GetTunnelForOutlet(sOwner);

	if (!Tunnel)
	{
		// The peer for this owner is not connected right now (or no
		// tunnel at all, for the wildcard case). Close cleanly — we
		// prefer that over letting the caller's TCP half-open the
		// socket. The caller (TunnelListener::Session) records the
		// failure and logs the event.
		throw KError(bWildcard
			? KString("no tunnel established")
			: kFormat("no active tunnel for owner outlet '{}' - dropped connection", sOwner));
	}

	Downstream.SetTimeout(m_Tunables.shared()->Timeout);
	return Tunnel->Connect(&Downstream, Endpoint);

} // ForwardStreamForOwner

//-----------------------------------------------------------------------------
void TunnelListener::SetAllowedFrom (KStringView sAllowFrom)
//-----------------------------------------------------------------------------
{
	std::vector<KIPNetwork> Networks;

	for (auto sPart : sAllowFrom.Split(","))
	{
		if (sPart.empty()) continue;

		KIPError ec;
		// bAcceptSingleHost: a bare address is a /32 resp. /128
		KIPNetwork Net(sPart, true, ec);

		if (ec)
		{
			// ReconcileListeners validated the list before it got here, so
			// this can only happen through a hand-edited DB - drop the
			// entry rather than silently widening or closing the listener
			kDebug(1, "tunnel '{}': ignoring bad source '{}': {}",
			       m_sName, sPart, ec.message());
			continue;
		}

		Networks.push_back(std::move(Net));
	}

	*m_AllowFrom.unique()  = std::move(Networks);
	*m_sAllowFrom.unique() = sAllowFrom;

} // TunnelListener::SetAllowedFrom

//-----------------------------------------------------------------------------
bool TunnelListener::IsAllowed (const KIPAddress& Peer) const
//-----------------------------------------------------------------------------
{
	auto Networks = m_AllowFrom.shared();

	// no whitelist configured means no restriction
	if (Networks->empty()) return true;

	for (const auto& Net : *Networks)
	{
		if (Net.Contains(Peer)) return true;
	}

	return false;

} // TunnelListener::IsAllowed

//-----------------------------------------------------------------------------
void TunnelListener::Session (std::unique_ptr<KIOStreamSocket>& Stream)
//-----------------------------------------------------------------------------
{
	// KTCPServer calls this on its accept thread for every connection —
	// delegate to the RelayServer so the tunnel lookup happens under
	// the right mutex. Exceptions bubble back into KTCPServer where they
	// close the stream and log a warning.
	KString sRemoteIP = Stream->GetEndPointAddress().Serialize();

	// access control comes first: an unauthorised source must not even
	// cause a channel to be opened on the outlet
	{
		KIPError ec;
		KIPAddress Peer(Stream->GetEndPointAddress().Domain.get(), ec);

		if (ec || !IsAllowed(Peer))
		{
			++m_iRejected;

			{
				auto LastError = m_LastError.unique();
				LastError->first  = ec
					? kFormat("cannot parse source address '{}': {}", sRemoteIP, ec.message())
					: kFormat("source {} is not on the allow list", sRemoteIP);
				LastError->second = KUnixTime::now();
			}

			m_RelayServer.LogConnReject(m_sName, m_sOwner, sRemoteIP,
			                              ec ? KStringView("unparseable source address")
			                                 : KStringView("source not on the allow list"));

			// close quietly - no need to tell a scanner why
			return;
		}
	}

	try
	{
		auto Result = m_RelayServer.ForwardStreamForOwner(*Stream, m_Target, m_sOwner);

		if (!Result.sDisconnectReason.empty())
		{
			// the outlet told us why the channel died (e.g. it cannot
			// reach the target)
			RecordFailure(Result.sDisconnectReason, sRemoteIP);
		}
		else if (Result.iBytesFromTarget == 0)
		{
			// no error reported, but the target never sent a byte -
			// either the target closed instantly, or the outlet runs an
			// older ktunnel that does not report connect errors yet
			RecordFailure(kFormat("target {} sent no data before the connection closed "
			                      "({} bytes sent to it)",
			                      m_Target, Result.iBytesToTarget),
			              sRemoteIP);
		}
		else
		{
			++m_iForwarded;
		}
	}
	catch (const std::exception& ex)
	{
		// no tunnel for the owner, or the forward setup failed
		RecordFailure(ex.what(), sRemoteIP);
		throw;
	}

} // TunnelListener::Session

//-----------------------------------------------------------------------------
void TunnelListener::RecordFailure (KStringView sReason, KStringView sRemoteIP)
//-----------------------------------------------------------------------------
{
	++m_iFailed;

	{
		auto LastError = m_LastError.unique();
		LastError->first  = sReason;
		LastError->second = KUnixTime::now();
	}

	m_RelayServer.LogConnFailure(m_sName, m_sOwner, m_Target, sRemoteIP, sReason);

} // TunnelListener::RecordFailure

//-----------------------------------------------------------------------------
KUnorderedMap<KString, RelayServer::ListenerInfo>
RelayServer::SnapshotListenerStates () const
//-----------------------------------------------------------------------------
{
	KUnorderedMap<KString, ListenerInfo> out;

	// One snapshot for the listener registry, one for the active
	// tunnels — taken separately to keep the critical sections short.
	KUnorderedSet<KString> LiveNodes;
	{
		auto Tunnels = m_ActiveTunnels.shared();
		LiveNodes.reserve(Tunnels->size());
		for (const auto& kv : *Tunnels) LiveNodes.insert(kv.first);
	}

	auto Listeners = m_Listeners.shared();
	out.reserve(Listeners->size());
	for (const auto& kv : *Listeners)
	{
		ListenerInfo info;
		info.sName  = kv.first;
		info.sError = kv.second.sError;

		if      (!kv.second.sError.empty())          info.eState = ListenerState::PortError;
		else if (!kv.second.Listener)                info.eState = ListenerState::Stopped;
		else if (!kv.second.Listener->IsRunning())   info.eState = ListenerState::Stopped;
		else if (!LiveNodes.count(kv.second.Key.sOwnerOutlet))
		                                             info.eState = ListenerState::OwnerOffline;
		else                                         info.eState = ListenerState::Listening;

		if (kv.second.Listener)
		{
			info.iForwarded     = kv.second.Listener->GetForwardedCount();
			info.iFailed        = kv.second.Listener->GetFailedCount();
			info.iRejected      = kv.second.Listener->GetRejectedCount();
			auto LastError      = kv.second.Listener->GetLastError();
			info.sLastConnError = std::move(LastError.first);
			info.tLastConnError = LastError.second;
		}

		out.emplace(kv.first, std::move(info));
	}
	return out;

} // SnapshotListenerStates

//-----------------------------------------------------------------------------
std::vector<RelayServer::ActiveConnection> RelayServer::SnapshotConnections () const
//-----------------------------------------------------------------------------
{
	std::vector<ActiveConnection> out;

	for (const auto& at : SnapshotActiveTunnels())
	{
		for (const auto& Connection : at.Tunnel->GetConnectionSnapshot())
		{
			ActiveConnection conn;
			conn.sOutlet          = at.sOutlet;
			conn.iChannel         = Connection->GetID();
			conn.sTarget          = Connection->GetTarget().Serialize();
			conn.sPeer            = Connection->GetPeer();
			conn.tStart           = Connection->GetStartTime();
			// on the relay side the direct stream is the downstream
			// peer: bytes read from it went to the target
			conn.iBytesToTarget   = Connection->GetBytesFromDirect();
			conn.iBytesFromTarget = Connection->GetBytesToDirect();
			out.push_back(std::move(conn));
		}
	}

	return out;

} // SnapshotConnections

//-----------------------------------------------------------------------------
KString RelayServer::GetServerFingerprint () const
//-----------------------------------------------------------------------------
{
#if DEKAF2_HAS_ED25519
	if (m_ServerIdentity)
	{
		return KTunnel::FormatFingerprint(m_ServerIdentity->GetPublicKeyRaw());
	}
#endif
	return {};

} // GetServerFingerprint

//-----------------------------------------------------------------------------
bool RelayServer::SetTunnelSettings (const TunnelSettings& Settings, KStringView sActor)
//-----------------------------------------------------------------------------
{
	if (Settings.Timeout        < chrono::seconds(1)
	 || Settings.ConnectTimeout < chrono::seconds(1)
	 || Settings.ControlPing    < chrono::seconds(5)
	 || Settings.iMaxTunneledConnections < 1)
	{
		return false;
	}

	*m_Tunables.unique() = Settings;

	if (m_Store)
	{
		m_Store->SetSetting("tunnel_timeout_s",
		                    KString::to_string(Settings.Timeout.seconds().count()));
		m_Store->SetSetting("tunnel_connect_timeout_s",
		                    KString::to_string(Settings.ConnectTimeout.seconds().count()));
		m_Store->SetSetting("tunnel_control_ping_s",
		                    KString::to_string(Settings.ControlPing.seconds().count()));
		m_Store->SetSetting("tunnel_max_connections",
		                    KString::to_string(Settings.iMaxTunneledConnections));

		KTunnelStore::Event ev;
		ev.sKind   = "config_change";
		ev.sAdmin  = sActor;
		ev.sDetail = kFormat("tunnel settings: timeout {}, connect timeout {}, "
		                     "control ping {}, max connections {}",
		                     Settings.Timeout, Settings.ConnectTimeout,
		                     Settings.ControlPing, Settings.iMaxTunneledConnections);
		m_Store->LogEvent(ev);
	}

	return true;

} // SetTunnelSettings

//-----------------------------------------------------------------------------
std::vector<RelayServer::ActiveInlet> RelayServer::SnapshotActiveInlets () const
//-----------------------------------------------------------------------------
{
	std::vector<ActiveInlet> out;

	auto Clients = m_ActiveInlets.shared();
	out.reserve(Clients->size());

	for (const auto& kv : *Clients)
	{
		auto Live = kv.second.Tunnel.lock();

		if (!Live) continue;   // torn down between erase and snapshot

		ActiveInlet c;
		c.sName        = kv.second.sName;
		c.EndpointAddr = kv.second.EndpointAddr;
		c.tConnected   = kv.second.tConnected;
		c.Tunnel       = std::move(Live);
		out.push_back(std::move(c));
	}

	return out;

} // SnapshotActiveInlets

//-----------------------------------------------------------------------------
void RelayServer::LogConnReject (KStringView sTunnelName,
                                   KStringView sOwner,
                                   KStringView sRemoteIP,
                                   KStringView sReason)
//-----------------------------------------------------------------------------
{
	kDebug(1, "tunnel '{}': rejected connection from {}: {}", sTunnelName, sRemoteIP, sReason);

	if (m_Store)
	{
		KTunnelStore::Event ev;
		ev.sKind       = "conn_reject";
		ev.sOutlet       = sOwner;
		ev.sTunnelName = sTunnelName;
		ev.sRemoteIP   = sRemoteIP;
		ev.sDetail     = sReason;
		m_Store->LogEvent(ev);
	}

} // LogConnReject

//-----------------------------------------------------------------------------
void RelayServer::LogConnFailure (KStringView sTunnelName,
                                    KStringView sOwner,
                                    const KTCPEndPoint& Target,
                                    KStringView sRemoteIP,
                                    KStringView sReason)
//-----------------------------------------------------------------------------
{
	if (m_Store)
	{
		KTunnelStore::Event ev;
		ev.sKind       = "conn_fail";
		ev.sOutlet     = sOwner;
		ev.sTunnelName = sTunnelName;
		ev.sRemoteIP   = sRemoteIP;
		ev.sDetail     = kFormat("forward to {} failed: {}", Target, sReason);
		m_Store->LogEvent(ev);
	}

} // LogConnFailure

//-----------------------------------------------------------------------------
std::vector<RelayServer::DesiredTunnel> RelayServer::GatherDesiredTunnels () const
//-----------------------------------------------------------------------------
{
	std::vector<DesiredTunnel> out;

	// Enabled rows from the persistent store (admin UI / API configured).
	if (m_Store)
	{
		auto DBTunnels = m_Store->GetEnabledTunnels();
		out.reserve(DBTunnels.size() + 1);
		for (const auto& t : DBTunnels)
		{
			DesiredTunnel d;
			d.sName           = t.sName;
			d.Key.iListenPort = t.iListenPort;
			d.Key.sTargetHost = t.sTargetHost;
			d.Key.iTargetPort  = t.iTargetPort;
			d.Key.sOwnerOutlet = t.sOutlet;
			d.Key.sBindAddress = t.sBindAddress;
			d.sAllowFrom       = t.sAllowFrom;
			out.push_back(std::move(d));
		}
	}

	// Synthetic CLI-driven tunnel: the legacy `-f <port> -t <target>`
	// CLI configuration becomes a single extra row with wildcard owner
	// ("*"), routed via PickDefaultTunnel() in ForwardStreamForOwner.
	// The name "cli" is reserved so the admin UI cannot create a DB
	// row that collides with it (see AddTunnel validation).
	if (m_Config.iRawPort && !m_Config.DefaultTarget.empty())
	{
		DesiredTunnel d;
		d.sName            = "cli";
		d.Key.iListenPort  = m_Config.iRawPort;
		d.Key.sTargetHost  = m_Config.DefaultTarget.Domain.get();
		d.Key.iTargetPort  = m_Config.DefaultTarget.Port.get();
		d.Key.sOwnerOutlet = "*";
		out.push_back(std::move(d));
	}

	return out;

} // GatherDesiredTunnels

//-----------------------------------------------------------------------------
void RelayServer::ReconcileListeners (KStringView sActor)
//-----------------------------------------------------------------------------
{
	// Unified desired state — covers both DB rows and the optional
	// CLI-synthesised tunnel.
	auto Desired = GatherDesiredTunnels();

	// Pre-flight port-conflict detection: catch colliding iListenPort
	// values before ever calling bind(), so the operator sees a clear
	// error message (with both tunnel names) instead of an EADDRINUSE
	// from the OS.
	//
	//   - sError "conflicts with admin HTTPS port N" for any desired
	//     tunnel that wants to bind the same port as the KREST server.
	//   - sError "conflicts with tunnel '<first>' on port N" for the
	//     second (and later) tunnel that wants a port already claimed
	//     by another desired tunnel. The first-seen tunnel wins.
	KUnorderedMap<KString, KString> PreflightError;   // tunnel name → error detail
	// port → the (bind address, tunnel name) pairs already claiming it.
	// Two tunnels may share a port on *different* addresses, but a
	// wildcard bind takes the port on every interface and therefore
	// conflicts with any other bind on it.
	KUnorderedMap<uint16_t, std::vector<std::pair<KString, KString>>> PortOwners;

	for (const auto& t : Desired)
	{
		if (m_Config.iPort != 0 && t.Key.iListenPort == m_Config.iPort)
		{
			// the admin server binds the wildcard, so this collides
			// regardless of the tunnel's bind address
			PreflightError.emplace(t.sName,
				kFormat("port {} conflicts with admin HTTPS port",
				        t.Key.iListenPort));
			continue;
		}

		auto& Owners = PortOwners[t.Key.iListenPort];
		bool  bTaken { false };

		for (const auto& Owner : Owners)
		{
			if (Owner.first == t.Key.sBindAddress
			 || Owner.first.empty() || t.Key.sBindAddress.empty())
			{
				PreflightError.emplace(t.sName,
					kFormat("{}port {} already claimed by tunnel '{}'{}",
					        t.Key.sBindAddress.empty() ? "" : kFormat("{}:", t.Key.sBindAddress),
					        t.Key.iListenPort, Owner.second,
					        Owner.first.empty() ? " on all interfaces" : ""));
				bTaken = true;
				break;
			}
		}

		if (!bTaken)
		{
			Owners.emplace_back(t.Key.sBindAddress, t.sName);
		}
	}

	auto Listeners = m_Listeners.unique();

	// Build a quick lookup of what we want after reconciling.
	KUnorderedMap<KString, ListenerKey> DesiredByName;
	DesiredByName.reserve(Desired.size());
	for (const auto& t : Desired)
	{
		DesiredByName.emplace(t.sName, t.Key);
	}

	// 1. Stop + drop registry entries that are no longer desired or
	//    whose key changed. Key-change restarts so the new target /
	//    owner / port takes effect immediately.
	for (auto it = Listeners->begin(); it != Listeners->end(); )
	{
		auto di = DesiredByName.find(it->first);
		const bool bGone    = (di == DesiredByName.end());
		const bool bChanged = !bGone && !(di->second == it->second.Key);

		if (bGone || bChanged)
		{
			if (it->second.Listener && it->second.Listener->IsRunning())
			{
				it->second.Listener->Stop();
			}

			if (m_Store)
			{
				KTunnelStore::Event ev;
				ev.sKind       = "tunnel_stop";
				ev.sAdmin      = sActor;
				ev.sTunnelName = it->first;
				ev.sDetail     = bGone ? "removed from registry"
				                       : "restarting due to config change";
				m_Store->LogEvent(ev);
			}

			it = Listeners->erase(it);
		}
		else
		{
			// unchanged key - but the allow list is not part of the key,
			// so push a possibly edited one into the running listener.
			// That keeps live connections alive across a whitelist edit.
			if (it->second.Listener)
			{
				auto ai = std::find_if(Desired.begin(), Desired.end(),
				                       [&](const DesiredTunnel& d) { return d.sName == it->first; });

				if (ai != Desired.end() && it->second.Listener->GetAllowedFrom() != ai->sAllowFrom)
				{
					it->second.Listener->SetAllowedFrom(ai->sAllowFrom);

					if (m_Store)
					{
						KTunnelStore::Event ev;
						ev.sKind       = "config_change";
						ev.sAdmin      = sActor;
						ev.sTunnelName = it->first;
						ev.sDetail     = ai->sAllowFrom.empty()
							? KString("allow list cleared - the listener now accepts any source")
							: kFormat("allow list set to {}", ai->sAllowFrom);
						m_Store->LogEvent(ev);
					}
				}
			}
			++it;
		}
	}

	// 2. Start listeners for all desired rows that are not yet in the
	//    registry. Bind failures (or pre-flight conflicts) are captured
	//    as sError but do NOT throw so a single bad row can't take the
	//    admin UI down.
	for (const auto& t : Desired)
	{
		if (Listeners->count(t.sName)) continue;   // already up (unchanged)

		ListenerEntry entry;
		entry.Key = t.Key;

		// Check pre-flight conflicts first — if we know this one is
		// going to fail we do not even attempt to bind.
		auto pfe = PreflightError.find(t.sName);
		if (pfe != PreflightError.end())
		{
			entry.sError = pfe->second;
		}
		else
		{
			KTCPEndPoint Target(t.Key.sTargetHost, t.Key.iTargetPort);

			try
			{
				const auto Tunables = GetTunnelSettings();

				entry.Listener = std::make_unique<TunnelListener>
				(
					this,
					t.sName,
					t.Key.sOwnerOutlet,
					Target,
					t.Key.iListenPort,        // KTCPServer ctor: port
					/* bSSL        = */ false,
					/* iMaxConns   = */ Tunables.iMaxTunneledConnections
				);

				// empty bind address keeps the dual-stack wildcard bind
				if (!t.Key.sBindAddress.empty())
				{
					entry.Listener->SetBindAddress(t.Key.sBindAddress);
				}

				entry.Listener->SetAllowedFrom(t.sAllowFrom);

				// Non-blocking: Start() returns after the accept
				// thread is up and running.
				if (!entry.Listener->Start(Tunables.Timeout, /*bBlock=*/false))
				{
					entry.sError = kFormat("Start() failed on {}:{}: {}",
					                       t.Key.sBindAddress.empty()
					                           ? KStringView("*")
					                           : KStringView(t.Key.sBindAddress),
					                       t.Key.iListenPort,
					                       entry.Listener->Error());
				}
			}
			catch (const std::exception& ex)
			{
				entry.sError   = ex.what();
				entry.Listener.reset();
			}
		}

		if (m_Store)
		{
			KTunnelStore::Event ev;
			ev.sKind       = entry.sError.empty() ? "tunnel_start" : "tunnel_error";
			ev.sAdmin      = sActor;
			ev.sTunnelName = t.sName;
			ev.sDetail     = entry.sError.empty()
				? kFormat("listening on [::]:{} -> {}:{} (owner outlet {})",
				          t.Key.iListenPort,
				          t.Key.sTargetHost, t.Key.iTargetPort, t.Key.sOwnerOutlet)
				: kFormat("port {} bind failed: {}",
				          t.Key.iListenPort, entry.sError);
			m_Store->LogEvent(ev);
		}

		if (!entry.sError.empty())
		{
			m_Config.Message("tunnel '{}': {}", t.sName, entry.sError);
		}

		Listeners->emplace(t.sName, std::move(entry));
	}

} // ReconcileListeners

//-----------------------------------------------------------------------------
RelayServer::~RelayServer()
//-----------------------------------------------------------------------------
{
	// Stop per-tunnel listeners up front — their accept threads hold
	// references to *this via TunnelListener::m_RelayServer, so they
	// must die before the RelayServer members are torn down.
	auto Listeners = m_Listeners.unique();

	for (auto& kv : *Listeners)
	{
		if (kv.second.Listener && kv.second.Listener->IsRunning())
		{
			kv.second.Listener->Stop();
		}
	}
	Listeners->clear();

	if (m_LogRing)
	{
		KLog::getInstance().SetMirror(nullptr);
	}
}

//-----------------------------------------------------------------------------
void RelayServer::Shutdown()
//-----------------------------------------------------------------------------
{
	// first stop the long-running request handlers (SSE live-log, REPL
	// websocket) - they poll this flag and end their loops within a few
	// seconds, so KREST's worker drain does not have to wait for their
	// browsers to disconnect
	m_bShuttingDown = true;

	// Shared lock is enough — we only read the vector and dereference
	// weak_ptrs; the erase pass in ControlStream's scope guard will run
	// once each session unwinds, which cannot happen before KTunnel::Stop()
	// returns.
	auto Tunnels = m_ControlTunnels.shared();

	for (const auto& Weak : *Tunnels)
	{
		if (auto Live = Weak.lock())
		{
			Live->Stop();
		}
	}

} // Shutdown

//-----------------------------------------------------------------------------
RelayServer::RelayServer (const Config& config)
//-----------------------------------------------------------------------------
: m_Config(config)
{
	// seed the tunable settings from the CLI/compile-time defaults -
	// persisted values from the settings table override them below
	{
		auto Tunables = m_Tunables.unique();
		Tunables->Timeout                 = m_Config.Timeout;
		Tunables->ConnectTimeout          = m_Config.ConnectTimeout;
		Tunables->ControlPing             = m_Config.ControlPing;
		Tunables->iMaxTunneledConnections = m_Config.iMaxTunneledConnections;
	}

	const bool bStateful = (m_Config.eMode == ExtendedConfig::Mode::Stateful);

	if (bStateful)
	{
		// Persistent store: sqlite file under the config dir (or wherever
		// -db put it). The ctor creates the parent directory (mode 0700)
		// and runs the schema migration. HasError() surfaces migration
		// issues.
		m_Store = std::make_unique<KTunnelStore>(m_Config.sDatabasePath);

		if (m_Store->HasError())
		{
			throw KError(kFormat("cannot open store '{}': {}",
			                     m_Store->GetDatabasePath(),
			                     m_Store->GetLastError()));
		}

		m_Config.Message("admin store: {}", m_Store->GetDatabasePath());

		// Shared password hasher used for both tunnel-login
		// (VerifyOutletLogin) and the admin UI login. New hashes are
		// Argon2id, hashes of bcrypt from before still validate. One
		// common instance, so that the cost is calibrated once per
		// process - right here, before several threads use it.
		m_PasswordHash = std::make_unique<KPasswordHash>(std::chrono::milliseconds(100), KPasswordHash::Algorithm::Argon2, false);

		// Friendly hint when the operator forgot to seed an admin
		// user: the runtime keeps going so existing tunnels still
		// pass traffic, but the admin UI is unreachable until either
		// `ktunnel -set-admin` is run or a row is inserted out-of-
		// band.
		if (m_Store->CountAdmins() == 0)
		{
			m_Config.Message("warning: no admins in {} — run `ktunnel -set-admin` "
			                 "to create the admin login (admin UI is unreachable "
			                 "until then)",
			                 m_Store->GetDatabasePath());
		}

		// tunable tunnel settings: values persisted from the admin UI
		// override the CLI/compile-time defaults captured above
		{
			auto Tunables = m_Tunables.unique();

			auto sValue = m_Store->GetSetting("tunnel_timeout_s");
			if (!sValue.empty()) Tunables->Timeout        = chrono::seconds(sValue.UInt64());
			sValue = m_Store->GetSetting("tunnel_connect_timeout_s");
			if (!sValue.empty()) Tunables->ConnectTimeout = chrono::seconds(sValue.UInt64());
			sValue = m_Store->GetSetting("tunnel_control_ping_s");
			if (!sValue.empty()) Tunables->ControlPing    = chrono::seconds(sValue.UInt64());
			sValue = m_Store->GetSetting("tunnel_max_connections");
			if (!sValue.empty()) Tunables->iMaxTunneledConnections = sValue.UInt64();
		}

		// live log view for the admin UI: mirror all serialized log lines
		// into a ring buffer, and apply a persisted debug level
		m_LogRing = std::make_shared<LogRing>();
		KLog::getInstance().SetMirror(m_LogRing);

		auto sLogLevel = m_Store->GetSetting("log_level");

		if (!sLogLevel.empty())
		{
			KLog::getInstance().SetLevel(sLogLevel.Int32());
		}
	}
	else
	{
		// AdHoc: no SQLite file, no password hashes, no admin UI. Peer
		// authentication falls back to `-s <secret>` in
		// VerifyOutletLogin. The synthetic "cli" tunnel produced by
		// GatherDesiredTunnels() is the only listener.
		m_Config.Message("ad-hoc mode: no persistent store, no admin UI, "
		                 "peer authentication via -s secret(s)");
	}

#if DEKAF2_HAS_ED25519
	// Load (or generate, in AdHoc with -persist) the Ed25519 server
	// identity used by the v2 AES handshake. We do this unconditionally
	// so a Stateful service can be later switched to -aes by editing the
	// unit file without having to first run `ktunnel -fingerprint` to
	// bootstrap the key. The cost is one PEM read at start-up.
	//
	// AdHoc without -persist intentionally leaves sIdentityKeyPath
	// empty: LoadOrGenerateIdentity() generates an ephemeral key in
	// memory only and we print its fingerprint to stdout so the
	// operator can hand it to the connecting peers.
	if (m_Config.bAESPayload)
	{
		m_ServerIdentity = LoadOrGenerateIdentity(m_Config.sIdentityKeyPath, /*bGenerateIfMissing=*/true);

		if (!m_ServerIdentity)
		{
			throw KError(kFormat("cannot load or generate Ed25519 identity (path '{}')",
			                     m_Config.sIdentityKeyPath));
		}

		auto sFingerprint = KTunnel::FormatFingerprint(m_ServerIdentity->GetPublicKeyRaw());

		if (m_Config.sIdentityKeyPath.empty())
		{
			m_Config.Message("server identity: ephemeral, fingerprint {}", sFingerprint);
		}
		else
		{
			m_Config.Message("server identity: {}, fingerprint {}",
			                 m_Config.sIdentityKeyPath, sFingerprint);
		}

		if (m_Config.bNoTLS)
		{
			m_Config.Message("warning: -aes -notls — the v2 handshake itself is "
			                 "visible on the wire (DH-pubkeys, signature). The "
			                 "AES-protected payload is still confidential, but "
			                 "the operator should treat this as debug-only.");
		}
	}
#endif

	KREST::Options Settings;

	Settings.Type                     = KREST::HTTP;
	Settings.iPort                    = m_Config.iPort;
	Settings.iMaxConnections          = m_Config.iMaxTunneledConnections * 2 + 20;
	Settings.Timeout                  = m_Config.Timeout;
	Settings.KLogHeader               = "";
	Settings.bBlocking                = false;
	Settings.bMicrosecondTimerHeader  = true;
	Settings.TimerHeader              = "x-microseconds";

	if (m_Config.bNoTLS)
	{
		Settings.bCreateEphemeralCert = false;
	}
	else
	{
		Settings.sCert                = m_Config.sCertFile;
		Settings.sKey                 = m_Config.sKeyFile;
		Settings.sTLSPassword         = m_Config.sTLSPassword;
		Settings.bCreateEphemeralCert = true;
		Settings.bStoreEphemeralCert  = m_Config.bPersistCert;

		if (!m_Config.sCipherSuites.empty())
		{
			// without the option the default of the settings stays, which is "PFS"
			Settings.sAllowedCipherSuites = m_Config.sCipherSuites;
		}
	}

	Settings.AddHeader(KHTTPHeader::SERVER, "ktunnel");

	KRESTRoutes Routes;

	Routes.AddRoute("/Version").Get([](KRESTServer& HTTP)
	{
		html::Page Page("Version", "en_US");
		Page.Body().AddText("ktunnel v1.0");
		HTTP.SetRawOutput(Page.Serialize());
		HTTP.Response.Headers.Set(KHTTPHeader::CONTENT_TYPE , KMIME::HTML_UTF8);

	}).Parse(KRESTRoute::ParserType::NOREAD);

	// Instantiate the admin UI (cookie-session auth, HTML via
	// KWebObjects) and register its routes under /Configure/.. — see
	// ktunnel_admin.cpp. We pass a pointer to this RelayServer so
	// the UI can look up live tunnels, persisted admins/nodes/tunnels,
	// and share the password hasher. In AdHoc mode there is no
	// persistent store to drive the UI off of, so we simply do not
	// register it.
	if (bStateful)
	{
		m_AdminUI = std::make_unique<AdminUI>(*this);
		m_AdminUI->RegisterRoutes(Routes);
	}

	Routes.AddRoute("/Tunnel").Get([this](KRESTServer& HTTP)
	{
		// check user/secret - NOT!
		// we do this now with the first frame coming through the tunnel,
		// as this allows us to encrypt the login even on non-TLS connections
#if 0
		auto Creds = HTTP.Request.GetBasicAuthParms();

		if (m_Config.Secrets.empty() || !m_Config.Secrets.contains(Creds.sPassword))
		{
			throw KError(kFormat("invalid secret from {}: {}", HTTP.GetRemoteIP(), Creds.sPassword));
		}
#endif

		// set the handler for websockets in the REST server instance
		HTTP.SetWebSocketHandler([this](KWebSocket& WebSocket)
		{
			ControlStream(WebSocket.MoveStream());
		});

		// ask for per-thread execution in the REST server instance
		HTTP.SetKeepWebSocketInRunningThread();

	}).Parse(KRESTRoute::ParserType::NOREAD).Options(KRESTRoute::Options::WEBSOCKET);

	// The inlet endpoint: an operator-side ktunnel connects here,
	// authenticates against the `clients` table with the first frame
	// (same login mechanics as /Tunnel) and then asks for forwarding
	// channels by tunnel NAME. Stateful mode only - AdHoc has no inlet
	// accounts.
	if (bStateful)
	{
		Routes.AddRoute("/Inlet").Get([this](KRESTServer& HTTP)
		{
			HTTP.SetWebSocketHandler([this](KWebSocket& WebSocket)
			{
				InletStream(WebSocket.MoveStream());
			});

			HTTP.SetKeepWebSocketInRunningThread();

		}).Parse(KRESTRoute::ParserType::NOREAD).Options(KRESTRoute::Options::WEBSOCKET);
	}

	// set a default route — in Stateful mode we redirect unknown
	// paths to the admin UI, in AdHoc mode there is no admin UI so
	// we just 404 (with the robots.txt and favicon shortcuts intact).
	Routes.SetDefaultRoute([bStateful](KRESTServer& HTTP)
	{
		if (HTTP.RequestPath.sRoute == "/favicon.ico" ||
			HTTP.RequestPath.sRoute.starts_with("/apple-touch-icon"))
		{
			HTTP.Response.SetStatus(KHTTPError::H4xx_NOTFOUND);
		}
		else if (HTTP.RequestPath.sRoute == "/robots.txt")
		{
			HTTP.SetRawOutput("User-agent: *\nDisallow: /\n");
			HTTP.Response.SetStatus(KHTTPError::H2xx_OK);
			HTTP.Response.Headers.Set(KHTTPHeader::CONTENT_TYPE, KMIME::TEXT_UTF8);
		}
		else if (bStateful)
		{
			HTTP.Response.SetStatus(KHTTPError::H302_MOVED_TEMPORARILY);
			HTTP.Response.Headers.Set(KHTTPHeader::LOCATION, "/Configure/");
		}
		else
		{
			HTTP.Response.SetStatus(KHTTPError::H4xx_NOTFOUND);
		}
	});

	// create the REST server instance
	KREST Http;

	// and run it
	m_Config.Message("starting {} server on port {}",
	                 m_Config.bNoTLS ? "TCP" : "TLS REST",
	                 Settings.iPort);

	if (!Http.Execute(Settings, Routes)) throw KError(Http.Error());

	// ACME certificate management runs against the live TLS context of the
	// REST server we just started. In stateful mode the store is the source
	// of truth and CLI flags seed/update it, so the admin UI shows and edits
	// what is actually in effect; in ad-hoc mode the CLI flags apply directly.
	if (!m_Config.bNoTLS)
	{
		m_TLSContext    = Http.GetTLSContext();
		m_bACMENoVerify = m_Config.bACMENoVerify;

		KString sDomains   = m_Config.sACMEDomains;
		KString sContact   = m_Config.sACMEContact;
		KString sDirectory = m_Config.sACMEDirectory;

		if (bStateful)
		{
			if (!sDomains.empty())
			{
				m_Store->SetSetting("acme_domains"  , sDomains);
				m_Store->SetSetting("acme_contact"  , sContact);
				m_Store->SetSetting("acme_directory", sDirectory);
			}
			else
			{
				sDomains   = m_Store->GetSetting("acme_domains");
				sContact   = m_Store->GetSetting("acme_contact");
				sDirectory = m_Store->GetSetting("acme_directory");
			}
		}

		if (!ConfigureACME(sDomains, sContact, sDirectory, m_bACMENoVerify))
		{
			// the server keeps running with its bootstrap cert - the error is
			// shown on the certificate page of the admin UI
			m_Config.Message("ACME setup failed: {}", GetACMEStatus().sError);
		}
	}

	// Start per-tunnel listeners — this is the single path that handles
	// both DB-configured tunnels (enabled rows in `tunnels`) and the
	// optional CLI-driven tunnel (`-f <port>` + `-t <target>`). See
	// GatherDesiredTunnels() for the source-of-truth merge. Each
	// desired entry becomes a non-blocking KTCPServer. Bind failures
	// (e.g. port in use) are captured as per-row errors in the registry
	// and surfaced on the Tunnels admin page — they do not prevent the
	// process from coming up. A pre-flight port-conflict check inside
	// ReconcileListeners makes sure a collision with the admin HTTPS
	// port, or between two desired tunnels, is reported with clear
	// tunnel names instead of letting the OS return EADDRINUSE.
	ReconcileListeners("bootstrap");

	// Chain our own SIGINT/SIGTERM handler *in front of* KREST's, so the
	// first Ctrl+C (or `systemctl stop`) unblocks the live /Tunnel
	// WebSocket threads before KREST tries to drain its worker pool. Without
	// this chain Http.Wait() below hangs: KREST stops the acceptor, but its
	// per-session thread is still join()ing a TunnelThread that is itself
	// stuck in KTunnel::Run() → poll(). Our handler calls Shutdown() which
	// fans out KTunnel::Stop() to every live control-stream tunnel; the
	// captured previous handler (KREST's) then runs and tears down the
	// REST acceptor. Result: Http.Wait() returns within milliseconds and
	// main() unwinds cleanly on the first signal.
	//
	// We deliberately do NOT take the KService::SetShutdownHandler route
	// that OutletHost uses: that one only hooks SIGTERM, but the user-
	// visible bug is interactive Ctrl+C (SIGINT).
	auto Signals = Dekaf::getInstance().Signals();

	if (Signals)
	{
		auto PrevSIGINT  = Signals->GetSignalHandler(SIGINT);
		auto PrevSIGTERM = Signals->GetSignalHandler(SIGTERM);

		Signals->SetSignalHandler(SIGINT,  [this, PrevSIGINT ](int iSig)
		{
			Shutdown();
			if (PrevSIGINT)
			{
				PrevSIGINT (iSig);
			}
		});

		Signals->SetSignalHandler(SIGTERM, [this, PrevSIGTERM](int iSig)
		{
			Shutdown();
			if (PrevSIGTERM)
			{
				PrevSIGTERM(iSig);
			}
		});
	}
	else
	{
		kWarning("RelayServer: no central signal-handler thread (KInit(true) "
		         "missing?) — /Tunnel sessions will not be stopped on signal, "
		         "Ctrl+C may need to be pressed twice");
	}

	// Restore the default handler before this stack frame unwinds, so a
	// late signal that arrives after Http.Wait() returns cannot dereference
	// `this` through the chained lambda.
	KAtScopeEnd(
		if (auto S = Dekaf::getInstance().Signals())
		{
			S->SetDefaultHandler(SIGINT);
			S->SetDefaultHandler(SIGTERM);
		}
	);

	// Block the main thread until shutdown. KREST owns the downstream
	// signal handler for SIGINT/SIGTERM (via bBlocking=false +
	// RegisterSignalsForShutdown default), and Wait() returns once that
	// handler fires. Our chained handler above runs first and stops every
	// live control-stream tunnel, so Http.Wait() does not get stuck in a
	// worker-pool drain. The TunnelListener instances are torn down by the
	// RelayServer destructor after Wait() returns.
	Http.Wait();

} // RelayServer::RelayServer


//-----------------------------------------------------------------------------
OutletHost::OutletHost(const ExtendedConfig& Config)
//-----------------------------------------------------------------------------
: m_Config(Config)
{
} // OutletHost::ctor

//-----------------------------------------------------------------------------
void OutletHost::Shutdown()
//-----------------------------------------------------------------------------
{
	// latch the quit flag first so a concurrent Run() that has just finished
	// Tunnel.Run() and is about to re-check the flag will see it
	m_bQuit.store(true, std::memory_order_release);

	// tear down any currently active tunnel so its blocking Run() returns
	// promptly; also wake up the inter-retry sleep (the wait_for below
	// keys off m_bQuit via the predicate)
	{
		std::lock_guard<std::mutex> Lock(m_Mutex);

		if (m_pCurrentTunnel)
		{
			m_pCurrentTunnel->Stop();
		}
	}

	m_CV.notify_all();

} // OutletHost::Shutdown

//-----------------------------------------------------------------------------
void OutletHost::RunRepl(std::shared_ptr<KTunnel::Connection> Connection)
//-----------------------------------------------------------------------------
{
	if (!Connection) return;

	// Banner — identical newline convention as the rest of the handler
	// so the Browser-side REPL view can just append to a <pre>.
	Connection->WriteData("ktunnel peer REPL\ntype 'help' for commands\n\n> ");

	for (;;)
	{
		KString sLineBuf;
		if (!Connection->ReadData(sLineBuf)) break;   // channel closed by remote or tunnel teardown

		// Frames may arrive in chunks or with or without trailing
		// newlines (depending on how the initiator batches). Split on
		// newlines and process each non-empty line individually.
		KStringView sFrame = sLineBuf;
		while (!sFrame.empty())
		{
			auto iNL = sFrame.find('\n');
			KStringView sLine = (iNL == KStringView::npos) ? sFrame : sFrame.substr(0, iNL);
			sFrame = (iNL == KStringView::npos) ? KStringView{} : sFrame.substr(iNL + 1);

			KString sCmd(sLine);
			sCmd.TrimLeft(" \t\r");
			sCmd.TrimRight(" \t\r");

			if (sCmd.empty())
			{
				Connection->WriteData("> ");
				continue;
			}

			KString sReply;
			bool    bBye = false;

			if (sCmd == "help" || sCmd == "?")
			{
				sReply =
					"Commands:\n"
					"  help              - this help\n"
					"  status            - tunnel status and traffic counters\n"
					"  check <host:port> - test a TCP connect to a target from this host\n"
					"  version           - build version\n";

#ifdef DEKAF2_HAS_PTY
				if (!m_Config.sShellPasswordHash.empty())
				{
					sReply += "  shell             - open an interactive shell (asks for a password)\n";
				}
#endif

				sReply += "  exit              - close this REPL session\n";
			}
			else if (sCmd == "shell")
			{
#ifndef DEKAF2_HAS_PTY
				// the shell runs on a pseudo-terminal, which this platform does not have
				sReply = "shell login is not available on this platform\n";
#else
				if (m_Config.sShellPasswordHash.empty())
				{
					sReply = "shell login is not enabled on this host\n";
				}
				else
				{
					// prompt, read one line as the password, verify, and on
					// success hand the whole channel to the PTY pump
					Connection->WriteData("Password: ");

					KString sPrompt;
					if (!Connection->ReadData(sPrompt))
					{
						return; // channel closed during the prompt
					}

					KString sPassword(sPrompt);
					sPassword.TrimRight("\r\n");

					// the cost of the check is the one of the hash
					const bool bOk = KPasswordHash().ValidatePassword(sPassword, m_Config.sShellPasswordHash);
					kSafeErase(sPassword);
					kSafeErase(sPrompt);

					if (!bOk)
					{
						kWarning("ktunnel: failed shell login attempt");
						Connection->WriteData("access denied\n> ");
						continue;
					}

					kDebug(1, "ktunnel: shell login accepted");
					RunShell(*Connection);

					// the shell has ended - back to the REPL prompt
					Connection->WriteData("[shell closed]\n> ");
					continue;
				}
#endif // DEKAF2_HAS_PTY
			}
			else if (sCmd == "status")
			{
				std::lock_guard<std::mutex> Lock(m_Mutex);
				if (!m_pCurrentTunnel)
				{
					sReply = "no active tunnel\n";
				}
				else
				{
					sReply = kFormat(
						"connected to : {}\n"
						"peer name    : {}\n"
						"streams      : {}\n"
						"bytes rx     : {}\n"
						"bytes tx     : {}\n",
						m_pCurrentTunnel->GetEndPointAddress(),
						m_Config.sPeerName,
						m_pCurrentTunnel->GetConnectionCount(),
						m_pCurrentTunnel->GetBytesRx(),
						m_pCurrentTunnel->GetBytesTx());
				}
			}
			else if (sCmd.starts_with("check ") || sCmd == "check")
			{
				// test a TCP connect from THIS host to the given target -
				// the fastest way to tell whether a tunnel target is
				// actually reachable from the outlet
				KStringView sTarget = sCmd;
				sTarget.remove_prefix("check");
				sTarget.Trim();

				if (sTarget.empty())
				{
					sReply = "usage: check <host:port>\n";
				}
				else
				{
					KTCPEndPoint Target(sTarget);

					if (Target.Port.get() == 0)
					{
						sReply = kFormat("'{}' has no port - use host:port\n", sTarget);
					}
					else
					{
						KStreamOptions Options;
						Options.SetTimeout(m_Config.ConnectTimeout);

						KStopTime Took;
						auto TargetStream = CreateKTCPStream(Target, Options);

						if (TargetStream->Good())
						{
							sReply = kFormat("OK: connected to {} in {}\n", Target, Took.elapsed());
						}
						else
						{
							sReply = kFormat("FAIL: cannot connect to {}: {}\n",
							                 Target, TargetStream->Error());
						}
					}
				}
			}
			else if (sCmd == "version")
			{
				sReply = "ktunnel peer (dekaf2)\n";
			}
			else if (sCmd == "exit" || sCmd == "quit")
			{
				Connection->WriteData("bye\n");
				bBye = true;
			}
			else
			{
				sReply = kFormat("unknown command: '{}' (try 'help')\n", sCmd);
			}

			if (bBye)
			{
				return;
			}

			Connection->WriteData(std::move(sReply));
			Connection->WriteData("> ");
		}
	}

} // OutletHost::RunRepl

#ifdef DEKAF2_HAS_PTY

//-----------------------------------------------------------------------------
void OutletHost::RunShell(KTunnel::Connection& Connection)
//-----------------------------------------------------------------------------
{
	// spawn an interactive shell on a pseudo-terminal. NoLogin because the
	// caller already authenticated with the shell password - we just want a
	// shell with the ktunnel process's privileges. The short read timeout
	// lets the reader loop notice both new output and the child's exit.
	KPTY Shell(KPTY::NoLogin, /*sShell*/{}, chrono::milliseconds(250));

	if (!Shell.is_open())
	{
		Connection.WriteData("cannot open shell\n");
		return;
	}

	std::atomic<bool> bDone { false };

	// PTY -> Connection: forward shell output to the remote admin
	auto Reader = std::thread([&]()
	{
		std::array<char, 4096> Buffer;

		while (!bDone.load())
		{
			auto iRead = Shell.Read(Buffer.data(), Buffer.size());

			if (iRead > 0)
			{
				Connection.WriteData(KString(Buffer.data(), iRead));
			}
			else if (!Shell.IsRunning())
			{
				// no data and the child is gone - the shell has exited
				break;
			}
			// otherwise it was just a read timeout - loop and try again
		}

		bDone.store(true);

		// wake the ReadData() below so the main loop returns
		Connection.Disconnect();
	});

	// Connection -> PTY: feed remote keystrokes into the shell
	KString sInput;

	while (!bDone.load() && Connection.ReadData(sInput))
	{
		if (!sInput.empty())
		{
			Shell.Write(sInput).Flush();
		}
		sInput.clear();
	}

	// either the remote closed the channel or the shell exited - tear both down.
	// The reader ends with its next read timeout, and is joined before Close(): it
	// calls IsRunning(), which must not run concurrently with Close()
	bDone.store(true);

	if (Reader.joinable())
	{
		Reader.join();
	}

	Shell.Close();

} // RunShell

#endif // DEKAF2_HAS_PTY

//-----------------------------------------------------------------------------
void OutletHost::Run()
//-----------------------------------------------------------------------------
{
	KHTTPStreamOptions StreamOptions;
	// connect timeout to the relay, also wait timeout between two tries
	StreamOptions.SetTimeout(m_Config.ConnectTimeout);
	// only do HTTP/1.1, we haven't implemented websockets for any later protocol
	// (but as we are not a browser that doesn't mean any disadvantage)
	StreamOptions.Unset(KStreamOptions::RequestHTTP2);

	// the wait before the next connect try: a second after the first failure,
	// doubling up to the connect timeout, each with a random share - the outlets
	// of a relay that restarts then do not all return at the same moment
	KBackoff Backoff(std::min(KDuration(chrono::seconds(1)), m_Config.ConnectTimeout), m_Config.ConnectTimeout);

	while (!m_bQuit.load(std::memory_order_acquire))
	{
		// started when the tunnel is open
		KStopTime Connected(KStopTime::Halted);
		bool      bConnected { false };

		try
		{
			// Peer login identity: the `-n <name>` CLI flag. The default
			// ("node") almost certainly needs to be overridden — the admin
			// must have seeded a matching outlet account in the relay's
			// `nodes` table via `ktunnel -add-node` or the admin UI.
			KString sOutletName = m_Config.sPeerName;
			KString sSecret     = *m_Config.Secrets.begin();

			if (sSecret.empty())
			{
				kPrintLine("need a secret to login at {}", m_Config.ExposedHost);
				return;
			}

			KURL ExposedHost;
			ExposedHost.Protocol = m_Config.bNoTLS ? url::KProtocol::HTTP : url::KProtocol::HTTPS;
			ExposedHost.Domain   = m_Config.ExposedHost.Domain;
			ExposedHost.Port     = m_Config.ExposedHost.Port;
			ExposedHost.Path     = "/Tunnel";

			KWebSocketClient WebSocket(ExposedHost, StreamOptions);

			WebSocket.SetTimeout(m_Config.ConnectTimeout);
			WebSocket.SetBinary();

			m_Config.Message("connecting {}..", ExposedHost);

			if (!WebSocket.Connect())
			{
				throw KError("cannot establish tunnel connection");
			}

			// Per-connection KTunnel::Config copy (sliced from
			// ExtendedConfig) so we can inject the REPL callback and
			// trust callback without mutating the shared m_Config.
			KTunnel::Config TunnelCfg = m_Config;

			TunnelCfg.OpenReplCallback =
				[this](std::shared_ptr<KTunnel::Connection> conn)
				{
					RunRepl(std::move(conn));
				};

#if DEKAF2_HAS_ED25519
			// In AES mode the v2 handshake fans the trust decision out
			// to the embedder so it can consult known_servers, the
			// -trust-fingerprint flag, or prompt interactively. We
			// install the callback unconditionally — it is harmless
			// when bAESPayload is false because the core code only
			// invokes it during the v2 handshake.
			TunnelCfg.TrustCallback = BuildClientTrustCallback(m_Config);
#endif

			// we are the initiating side of the tunnel and have to login with name/secret
			KTunnel Tunnel(TunnelCfg, std::move(WebSocket.GetStream()), sOutletName, sSecret);

			// publish the tunnel pointer so Shutdown() can stop it while
			// Run() is blocked in Tunnel.Run(). If Shutdown() was called
			// in the tiny window between the quit-check above and here,
			// honor it immediately.
			{
				std::lock_guard<std::mutex> Lock(m_Mutex);

				if (m_bQuit.load(std::memory_order_acquire))
				{
					break;
				}

				m_pCurrentTunnel = &Tunnel;
			}

			// ensure the tunnel pointer is cleared no matter how Run()
			// returns (normal, exception, or Shutdown-induced disconnect)
			auto ClearTunnel = [this]() noexcept
			{
				std::lock_guard<std::mutex> Lock(m_Mutex);
				m_pCurrentTunnel = nullptr;
			};
			auto Guard = KScopeGuard<decltype(ClearTunnel)>(ClearTunnel);

			if (TunnelCfg.bAESPayload)
			{
				m_Config.Message("key exchange: {}", Tunnel.GetKeyExchange());
			}

			m_Config.Message("control stream opened - now waiting for data streams");

			Connected.clear();
			bConnected = true;

			Tunnel.Run();

			if (m_bQuit.load(std::memory_order_acquire))
			{
				break;
			}
		}
		catch(const std::exception& ex)
		{
			if (m_bQuit.load(std::memory_order_acquire))
			{
				break;
			}

			m_Config.Message("{}", ex.what());
		}

		if (bConnected && Connected.elapsed() >= m_Config.ConnectTimeout)
		{
			// a tunnel that held for a while starts with short waits again - one
			// that breaks right after its start counts as a failed try
			Backoff.Reset();
		}

		auto Wait = Backoff.Next();

		m_Config.Message("{} - now sleeping for {} and retrying",
		                 bConnected ? "lost connection" : "could not connect", Wait);

		// interruptible sleep until the next connect try — wait_for returns
		// early when Shutdown() sets m_bQuit and notifies the CV
		{
			std::unique_lock<std::mutex> Lock(m_Mutex);
			m_CV.wait_for(Lock, Wait.duration(), [this]()
			{
				return m_bQuit.load(std::memory_order_acquire);
			});
		}
	}

	m_Config.Message("outlet shut down");

} // OutletHost::Run

// ======================== inlet role ====================================

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// One local port of a InletHost. Every accepted connection asks the
/// relay for a channel to the mapped tunnel name.
class InletHost::LocalListener : public KTCPServer
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{

//----------
public:
//----------

	LocalListener (InletHost& Inlet, Forward Fwd, std::size_t iMaxConns)
	: KTCPServer     (Fwd.iLocalPort, /*bSSL=*/false, iMaxConns)
	, m_Inlet        (Inlet)
	, m_Forward      (std::move(Fwd))
	{
		// a local forward that anyone on the network could use would
		// undo the point of the exercise - loopback unless asked otherwise
		SetBindAddress(m_Forward.sBindAddress.empty() ? KString("127.0.0.1")
		                                              : m_Forward.sBindAddress);
	}

	const Forward& GetForward () const { return m_Forward; }

//----------
protected:
//----------

	void Session (std::unique_ptr<KIOStreamSocket>& Stream) override final
	{
		auto Tunnel = m_Inlet.GetTunnel();

		if (!Tunnel)
		{
			kDebug(1, "local port {}: no tunnel to the relay", m_Forward.iLocalPort);
			return;
		}

		// the endpoint carries the TUNNEL NAME - the relay resolves
		// it to outlet + target, we never name a host ourselves
		Tunnel->Connect(Stream.get(), KTCPEndPoint(m_Forward.sTunnel, 0));
	}

//----------
private:
//----------

	InletHost& m_Inlet;
	Forward     m_Forward;

}; // InletHost::LocalListener

//-----------------------------------------------------------------------------
InletHost::InletHost (const ExtendedConfig& Config)
//-----------------------------------------------------------------------------
: m_Config(Config)
{
}

//-----------------------------------------------------------------------------
InletHost::~InletHost ()
//-----------------------------------------------------------------------------
{
	for (auto& Listener : m_Listeners)
	{
		if (Listener && Listener->IsRunning()) Listener->Stop();
	}
}

//-----------------------------------------------------------------------------
void InletHost::Shutdown ()
//-----------------------------------------------------------------------------
{
	m_bQuit.store(true, std::memory_order_release);

	if (auto Tunnel = *m_Tunnel.shared())
	{
		Tunnel->Stop();
	}

	m_CV.notify_all();

} // InletHost::Shutdown

//-----------------------------------------------------------------------------
void InletHost::Run ()
//-----------------------------------------------------------------------------
{
	// start the local listeners once - they survive reconnects and simply
	// refuse connections while the control tunnel is down
	for (const auto& Fwd : m_Config.LocalForwards)
	{
		auto Listener = std::make_unique<LocalListener>(*this, Fwd, m_Config.iMaxTunneledConnections);

		const auto sBind = Fwd.sBindAddress.empty() ? KStringView("127.0.0.1")
		                                            : KStringView(Fwd.sBindAddress);

		if (!Listener->Start(m_Config.Timeout, /*bBlock=*/false))
		{
			m_Config.Message("cannot listen on {}:{}: {}", sBind, Fwd.iLocalPort, Listener->Error());
			continue;
		}

		m_Config.Message("forwarding {}:{} -> tunnel '{}' at {}",
		                 sBind, Fwd.iLocalPort, Fwd.sTunnel, m_Config.ExposedHost);

		m_Listeners.push_back(std::move(Listener));
	}

	if (m_Listeners.empty())
	{
		m_Config.Message("no local forward could be started - nothing to do");
		return;
	}

	KHTTPStreamOptions StreamOptions;
	StreamOptions.SetTimeout(m_Config.ConnectTimeout);
	StreamOptions.Unset(KStreamOptions::RequestHTTP2);

	// the wait before the next connect try, see OutletHost::Run()
	KBackoff Backoff(std::min(KDuration(chrono::seconds(1)), m_Config.ConnectTimeout), m_Config.ConnectTimeout);

	while (!m_bQuit.load(std::memory_order_acquire))
	{
		// started when the tunnel is open
		KStopTime Connected(KStopTime::Halted);
		bool      bConnected { false };

		try
		{
			KURL ExposedHost;
			ExposedHost.Protocol = m_Config.bNoTLS ? url::KProtocol::HTTP : url::KProtocol::HTTPS;
			ExposedHost.Domain   = m_Config.ExposedHost.Domain;
			ExposedHost.Port     = m_Config.ExposedHost.Port;
			ExposedHost.Path     = "/Inlet";

			KWebSocketClient WebSocket(ExposedHost, StreamOptions);
			WebSocket.SetTimeout(m_Config.ConnectTimeout);
			WebSocket.SetBinary();

			m_Config.Message("connecting {}..", ExposedHost);

			if (!WebSocket.Connect())
			{
				throw KError("cannot establish inlet connection");
			}

			KTunnel::Config TunnelCfg = m_Config;

#if DEKAF2_HAS_ED25519
			TunnelCfg.TrustCallback = BuildClientTrustCallback(m_Config);
#endif

			// we are the initiating side and log in with the inlet identity
			auto Tunnel = std::make_shared<KTunnel>(TunnelCfg, std::move(WebSocket.GetStream()),
			                                        m_Config.sPeerName, *m_Config.Secrets.begin());

			*m_Tunnel.unique() = Tunnel;

			auto ClearTunnel = [this]() noexcept { m_Tunnel.unique()->reset(); };
			auto Guard = KScopeGuard<decltype(ClearTunnel)>(ClearTunnel);

			if (TunnelCfg.bAESPayload)
			{
				m_Config.Message("key exchange: {}", Tunnel->GetKeyExchange());
			}

			m_Config.Message("inlet connected - local ports are live");

			Connected.clear();
			bConnected = true;

			Tunnel->Run();

			if (m_bQuit.load(std::memory_order_acquire)) break;
		}
		catch (const std::exception& ex)
		{
			if (m_bQuit.load(std::memory_order_acquire)) break;

			m_Config.Message("{}", ex.what());
		}

		if (bConnected && Connected.elapsed() >= m_Config.ConnectTimeout)
		{
			// see OutletHost::Run()
			Backoff.Reset();
		}

		auto Wait = Backoff.Next();

		m_Config.Message("{} - now sleeping for {} and retrying",
		                 bConnected ? "lost connection" : "could not connect", Wait);

		{
			std::unique_lock<std::mutex> Lock(m_Mutex);
			m_CV.wait_for(Lock, Wait.duration(), [this]()
			{
				return m_bQuit.load(std::memory_order_acquire);
			});
		}
	}

	for (auto& Listener : m_Listeners)
	{
		if (Listener && Listener->IsRunning()) Listener->Stop();
	}

	m_Config.Message("inlet shut down");

} // InletHost::Run

//-----------------------------------------------------------------------------
int Tunnel::Main(int argc, char** argv)
//-----------------------------------------------------------------------------
{
	// initialize with signal handler thread
	KInit(true).SetName("KTUNL").KeepCLIMode();

	// we will throw when setting errors
	SetThrowOnError(true);

	// setup CLI option parsing - classic mode: define all options first
	// (which is what enables the sectioned help), then parse
	KOptions Options(true, KLog::STDOUT, /*bThrow*/true);

	Options.SetBriefDescription("secure reverse tunnel");

	// defaults, overwritten by the option callbacks below when given
	m_Config.iPort                   = 443;
	m_Config.iMaxTunneledConnections = 10;
	m_Config.sPeerName               = "outlet";

	KString  sSecrets;
	KString  sSecretFile;
	KString  sShellPassword;
	KString  sShellPassFile;
	uint32_t iTimeoutSecs = 30;

	Options.Option("p,port <port>").Section("options for both roles")
	       .Help("port number to listen at (relay) or to connect to (outlet / inlet) - defaults to 443.")
	       .Set(m_Config.iPort);
	Options.Option("s,secret <secret>")
	       .Help("outlet / inlet: REQUIRED, the password used to log in at the relay (must match the hashed password of the matching outlet resp. inlet account there). Relay: only used in ad-hoc mode (with -f / -t), where it is the comma-separated list of pre-shared secrets for peer authentication; in stateful mode it is ignored — manage the admin password via `ktunnel -set-admin` and outlet accounts via the admin UI.")
	       .Set(sSecrets);
	Options.Option("secret-file <path>")
	       .Help("runtime alternative to -s: read the login secret from <path> instead of putting it on the command line. The whole file content is used as a single secret (one trailing newline is stripped). Unlike the bootstrap-only -pass-file, this flag is read on every start, so a service can be installed without the secret ending up in the systemd unit / SCM ImagePath. Mutually exclusive with -s.")
	       .Set(sSecretFile);
	Options.Option("aes")
	       .Help("encrypt payload with AES on top of the websocket. Engages the v2 X25519+Ed25519+HKDF handshake — the server signs every handshake with its long-term identity key, and the connecting side checks the fingerprint against -trust-fingerprint or known_servers (or, with -trust-on-first-use, prompts interactively). Provides forward secrecy and protects against an active TLS-intercepting middlebox even where the local TLS trust store itself cannot be trusted.")
	       .Set(m_Config.bAESPayload, true);
	Options.Option("key-exchange <mode>")
	       .Help("with -aes: the key exchange of the handshake. 'prefer-hybrid' (the default) takes X25519 together with ML-KEM-1024 when the other side has it too, and X25519 alone otherwise. 'require-hybrid' opens no tunnel with a side that does not have it. 'classic' takes X25519 alone. The hybrid exchange needs a ktunnel built with OpenSSL 3.5 or newer on both sides.")
	       .Callback([this](KStringViewZ sValue)
	       {
	           if (sValue == "prefer-hybrid")
	           {
	               m_Config.KeyExchange = KTunnel::Config::PreferHybrid;
	           }
	           else if (sValue == "require-hybrid")
	           {
#if DEKAF2_HAS_MLKEM
	               m_Config.KeyExchange = KTunnel::Config::RequireHybrid;
#else
	               throw KOptions::WrongParameterError("require-hybrid needs a ktunnel built with OpenSSL 3.5 or newer");
#endif
	           }
	           else if (sValue == "classic")
	           {
	               m_Config.KeyExchange = KTunnel::Config::Classic;
	           }
	           else
	           {
	               throw KOptions::WrongParameterError(
	                   kFormat("bad key exchange '{}' - expected prefer-hybrid, require-hybrid or classic", sValue));
	           }
	       });
	Options.Option("to,timeout <seconds>")
	       .Help("data connection timeout in seconds (default 30). Stateful relay: a value saved on the admin "
	             "UI's settings page overrides this at the next start.")
	       .Set(iTimeoutSecs);
	Options.Option("notls")
	       .Help("do not use TLS, but unencrypted HTTP. Both ends of the tunnel must use the same setting.")
	       .Set(m_Config.bNoTLS, true);
	Options.Option("q,quiet")
	       .Help("do not output status to stdout.")
	       .Set(m_Config.bQuiet, true);

	Options.Option("f,forward <port>").Section("relay (the default role - without -relay)")
	       .Help("port number to listen at for raw TCP connections that will be forwarded (ad-hoc mode, together with -t).")
	       .Set(m_Config.iRawPort);
	Options.Option("t,target <host:port>")
	       .Help("default target for forwarded connections when the incoming data connect does not specify one (ad-hoc mode, together with -f).")
	       .Callback([this](KStringViewZ sValue) { m_Config.DefaultTarget = sValue; });
	Options.Option("m,maxtunnels <count>")
	       .Help("maximum number of tunnels to open, defaults to 10. Stateful relay: a value saved on the "
	             "admin UI's settings page overrides this at the next start.")
	       .Set(m_Config.iMaxTunneledConnections);
	Options.Option("cert <file>")
	       .Help("TLS certificate filepath (.pem) - without this option a self-signed cert is created.")
	       .Set(m_Config.sCertFile);
	Options.Option("key <file>")
	       .Help("TLS private key filepath (.pem) - without this option a new key is created.")
	       .Set(m_Config.sKeyFile);
	Options.Option("tlspass <pass>")
	       .Help("TLS certificate password, if any.")
	       .Set(m_Config.sTLSPassword);
	Options.Option("persist")
	       .Help("persist a self-signed cert (and, in ad-hoc mode, the Ed25519 server identity used for -aes) to disk and reuse it at the next start. Without this flag the ad-hoc identity is regenerated at every start, forcing connecting peers to re-confirm the new fingerprint each time.")
	       .Set(m_Config.bPersistCert, true);
	Options.Option("ciphers <suites>")
	       .Help("colon delimited list of permitted cipher suites for TLS (check your OpenSSL documentation for values), defaults to \"PFS\", which selects all suites with Perfect Forward Secrecy and GCM or POLY1305.")
	       .Set(m_Config.sCipherSuites);
	Options.Option("acme <domains>")
	       .Help("comma separated domains for an automatic TLS certificate via ACME (default CA: Let's Encrypt), proven with the tls-alpn-01 challenge. The relay must be reachable from the internet on port 443 of these domains. The server starts with a self-signed cert and switches once the certificate is issued; renewal is automatic, key and cert persist in the TLS config directory. Mutually exclusive with -cert, -key and -notls.")
	       .Set(m_Config.sACMEDomains);
	Options.Option("acme-contact <mail>")
	       .Help("optional contact for the ACME account, e.g. \"mailto:admin@example.com\".")
	       .Set(m_Config.sACMEContact);
	Options.Option("acme-dir <url>")
	       .Help("alternative ACME directory URL, e.g. the Let's Encrypt staging directory for tests. Defaults to Let's Encrypt production.")
	       .Set(m_Config.sACMEDirectory);
	Options.Option("acme-noverify")
	       .Help("do not verify the TLS certificate of the ACME directory - only for test servers like Pebble with their own CA.")
	       .Set(m_Config.bACMENoVerify, true);
	Options.Option("db <path>")
	       .Help("path to the SQLite admin/config DB (stateful mode). Defaults to /var/lib/ktunnel/ktunnel.db when running as root (or as a system service), $HOME/.config/ktunnel/ktunnel.db otherwise. Not used in ad-hoc mode (with -f / -t).")
	       .Set(m_Config.sDatabasePath);
	Options.Option("identity-key <path>")
	       .Help("with -aes: path to the Ed25519 server-identity PEM file. Defaults to ktunnel_ed25519.pem next to the admin DB (stateful) or to $HOME/.config/ktunnel/ktunnel_ed25519.pem (ad-hoc with -persist). In ad-hoc mode without -persist this is ignored and an ephemeral key is generated at start-up. Auto-created by `-install`.")
	       .Set(m_Config.sIdentityKeyPath);

	Options.Option("relay,e,exposed <host>").Section("outlet (the role selected by -relay)")
	       .Help("the relay to keep an ongoing control connection to, as domain name or IP address. This option selects the outlet role (or, together with -L, the inlet role) - without it, this ktunnel is the relay itself. -e/-exposed are the legacy names for this option.")
	       .Callback([this](KStringViewZ sValue) { m_Config.ExposedHost = sValue; });
	Options.Option("n,name,node <name>")
	       .Help("identity name to log in with at the relay: an outlet account, or an inlet account when -L forwards are given - defaults to 'outlet'. -node is the legacy name for this option.")
	       .Set(m_Config.sPeerName);
	Options.Option("trust-fingerprint <hex>")
	       .Help("with -aes: accept exactly this server fingerprint (lowercase hex with colons, as printed by `ktunnel -fingerprint`). One-shot, not persisted; takes precedence over known_servers.")
	       .Set(m_Config.sTrustFingerprint);
	Options.Option("trust-on-first-use")
	       .Help("with -aes: when the server's identity is not yet in known_servers, prompt the operator interactively (TTY required) to accept the presented fingerprint and persist it for next time. Without this flag an unknown server is rejected outright.")
	       .Set(m_Config.bTrustOnFirstUse, true);
	Options.Option("known-servers <path>")
	       .Help("with -aes: override the path to the trust store (default: $HOME/.config/ktunnel/known_servers).")
	       .Set(m_Config.sKnownServersPath);
	Options.Option("shell-pass-file <path>")
	       .Help("outlet: enable an interactive shell over the admin REPL, unlocked by the password read from <path> (the whole file, one trailing newline stripped). The password is hashed at start-up and never stored in the clear. Without this (or -shell-password) the shell is disabled. The shell runs with the privileges of the ktunnel process - protect the file and use -aes.")
	       .Set(sShellPassFile);
	Options.Option("shell-password <password>")
	       .Help("outlet: like -shell-pass-file but takes the plaintext password directly on the command line (visible in the process list - prefer -shell-pass-file for anything but a quick test).")
	       .Set(sShellPassword);

	Options.Option("client").Section("inlet (the role selected by giving -L forwards, needs -relay)")
	       .Help("legacy alias: giving -L forwards already selects the inlet role, this flag is no longer needed.")
	       .Set(m_Config.bInletRole, true);
	Options.Option("L,forward-local <[bindaddr:]localport:tunnel>")
	       .Help("inlet: listen on <localport> and forward every connection to the tunnel named <tunnel> on the relay (the `ssh -L` equivalent) - giving this option selects the inlet role. Repeatable. Log in with -n <inlet-name> and -s/-secret-file, using an inlet identity, not an outlet account. Binds 127.0.0.1 unless an explicit bind address is given. The tunnel name is resolved on the relay; an inlet never names a target host itself. With this the relay needs no publicly reachable forward port at all.")
	       .Callback([this](KStringViewZ sValue)
	       {
	           // parse from the right, so an IPv6 bind address (full of
	           // colons itself) needs no quoting: [bindaddr:]port:tunnel
	           KStringView sRest(sValue);

	           auto iLastColon = sRest.rfind(':');

	           if (iLastColon == KStringView::npos)
	           {
	               throw KOptions::WrongParameterError("expected [<bindaddr>:]<localport>:<tunnelname>");
	           }

	           ExtendedConfig::LocalForward Fwd;
	           Fwd.sTunnel = sRest.substr(iLastColon + 1);
	           sRest.remove_suffix(sRest.size() - iLastColon);

	           auto iPortColon = sRest.rfind(':');
	           KStringView sPort;

	           if (iPortColon == KStringView::npos)
	           {
	               sPort = sRest;
	           }
	           else
	           {
	               sPort            = sRest.substr(iPortColon + 1);
	               Fwd.sBindAddress = sRest.substr(0, iPortColon);
	           }

	           const auto iPort = sPort.UInt64();

	           if (Fwd.sTunnel.empty() || iPort == 0 || iPort > 65535)
	           {
	               throw KOptions::WrongParameterError(
	                   kFormat("bad forward '{}' - expected [<bindaddr>:]<localport>:<tunnelname>", sValue));
	           }

	           if (!Fwd.sBindAddress.empty())
	           {
	               KIPError ec;
	               KIPAddress Address(Fwd.sBindAddress, ec);

	               if (ec)
	               {
	                   throw KOptions::WrongParameterError(
	                       kFormat("'{}' is not a valid bind address: {}", Fwd.sBindAddress, ec.message()));
	               }
	           }

	           Fwd.iLocalPort = static_cast<uint16_t>(iPort);
	           m_Config.LocalForwards.push_back(std::move(Fwd));
	       });

	// The following options never reach this parser: the service-management
	// flags are consumed by KService::Run() (which then does not call into
	// here), and the admin-bootstrap flags are evaluated and stripped in
	// main() before KService::Run(). They are registered without callbacks
	// so that the generated help documents them in one consistent format.

	Options.Option("install").Section("service management (evaluated before all other options)")
	       .Help("install ktunnel as a system service. All further arguments on the command line are baked into the generated unit / plist / SCM record and replayed on every service start. Falls back to a user-scoped unit when not run as root (Linux/macOS). With -relay <host> (outlet / inlet role) the admin bootstrap below is skipped - only the relay has an admin DB and server identity.");
	Options.Option("uninstall")
	       .Help("remove a previously installed service");
	Options.Option("start")
	       .Help("ask the service manager to start the service");
	Options.Option("stop")
	       .Help("ask the service manager to stop the service");
	Options.Option("status")
	       .Help("print the current service state");

	Options.Option("set-admin").Section("admin bootstrap (one-shot, evaluated before service registration)")
	       .Help("create or rotate the admin login in the config DB, then exit. Use before the first interactive launch, or to rotate the password.");
	Options.Option("add-outlet,add-node")
	       .Help("create or rotate an outlet login in the config DB, then exit. Combine with -outlet-name and -pass-file to seed an outlet non-interactively. -add-node is the legacy name.");
	Options.Option("add-inlet,add-client")
	       .Help("create or rotate an inlet login in the config DB, then exit. Combine with -inlet-name, optionally -inlet-tunnels, and -pass-file to seed an inlet non-interactively. -add-client is the legacy name.");
#if DEKAF2_HAS_ED25519
	Options.Option("fingerprint")
	       .Help("print the SHA-256 fingerprint of the relay's Ed25519 identity - the value outlets and inlets pin with -trust-fingerprint - then exit. Reads -identity-key or the default path next to the admin DB.");
#endif
	Options.Option("admin-user <name>")
	       .Help("user name for -set-admin (default: admin) and for -install on a fresh DB. Ignored by -install when admins already exist. Not persisted into the generated unit / plist / SCM record.");
	Options.Option("outlet-name,node-name <name>")
	       .Help("outlet name for -add-outlet, required there. Not persisted into the generated unit / plist / SCM record.");
	Options.Option("inlet-name,client-name <name>")
	       .Help("inlet name for -add-inlet, required there.");
	Options.Option("inlet-tunnels,client-tunnels <list>")
	       .Help("comma separated tunnel names an inlet created with -add-inlet may open. Empty (the default) allows every configured tunnel.");
	Options.Option("pass-file <path>")
	       .Help("read the admin / outlet / inlet password from <path> instead of prompting on the TTY, for non-interactive provisioning. The file is read once and never referenced by the running service.");

	// parse - this runs the option callbacks, verifies that all required
	// options were given, and rejects unknown ones
	auto iParseError = Options.Parse(argc, argv);

	if (iParseError)
	{
		// -1 means the help was requested and printed - not an error
		return (iParseError < 0) ? 0 : iParseError;
	}

	// relay, outlet and inlet take the key exchange groups of OpenSSL for TLS, not those
	// of a TLS policy of the system: the list of OpenSSL has the hybrid group
	// X25519MLKEM768. An OpenSSL before 3.5 does not know the name DEFAULT and keeps
	// its groups.
	KTLSContext::SetDefaultGroups("DEFAULT");

	m_Config.Timeout = chrono::seconds(iTimeoutSecs);

	if (!m_Config.iPort)
	{
		SetError("need valid port number");
	}

	if (m_Config.ExposedHost.Port.empty())
	{
		m_Config.ExposedHost.Port.get() = m_Config.iPort;
	}

	if (!IsRelay() && (!m_Config.sCertFile.empty() || !m_Config.sKeyFile.empty()))
	{
		SetError("only the relay may have a cert or key option");
	}

	if (!m_Config.sACMEDomains.empty())
	{
		if (!IsRelay())
		{
			SetError("only the relay may have an acme option");
		}
		else if (m_Config.bNoTLS)
		{
			SetError("-acme needs TLS, do not combine it with -notls");
		}
		else if (!m_Config.sCertFile.empty() || !m_Config.sKeyFile.empty())
		{
			SetError("use either -acme or -cert/-key");
		}
	}

	// split and store list of secrets
	for (auto& sSecret : sSecrets.Split())
	{
		m_Config.Secrets.insert(sSecret);
	}

	// A runtime secret file (-secret-file) is the service-safe alternative to
	// -s: the secret stays out of the persisted unit / ImagePath and is read
	// on every start. The whole file is one secret; strip a trailing newline
	// so an editor-written file works. -s and -secret-file are exclusive.
	if (!sSecretFile.empty())
	{
		if (!m_Config.Secrets.empty())
		{
			SetError("use either -s / -secret or -secret-file, not both");
		}

		KString sFileSecret;

		if (!kReadAll(sSecretFile, sFileSecret))
		{
			SetError(kFormat("cannot read secret file '{}'", sSecretFile));
		}

		while (!sFileSecret.empty()
		       && (sFileSecret.back() == '\n' || sFileSecret.back() == '\r'))
		{
			sFileSecret.pop_back();
		}

		if (sFileSecret.empty())
		{
			SetError(kFormat("secret file '{}' is empty", sSecretFile));
		}

		m_Config.Secrets.insert(std::move(sFileSecret));
	}

	// Outlet shell login: take the plaintext from -shell-pass-file
	// or -shell-password, hash it once here, and keep only the hash. The
	// shell is opt-in and outlet-only.
	{
		if (!sShellPassword.empty() && !sShellPassFile.empty())
		{
			SetError("use either -shell-password or -shell-pass-file, not both");
		}

		if (!sShellPassFile.empty())
		{
			if (!kReadAll(sShellPassFile, sShellPassword))
			{
				SetError(kFormat("cannot read shell password file '{}'", sShellPassFile));
			}

			while (!sShellPassword.empty()
			       && (sShellPassword.back() == '\n' || sShellPassword.back() == '\r'))
			{
				sShellPassword.pop_back();
			}
		}

		if (!sShellPassword.empty())
		{
			if (IsRelay())
			{
				SetError("the shell login is an outlet option (use with -relay and without -L)");
			}
			else
			{
				KPasswordHash Hasher(std::chrono::milliseconds(100), KPasswordHash::Algorithm::Argon2, /*bComputeAtFirstUse=*/false);
				m_Config.sShellPasswordHash = Hasher.GenerateHash(sShellPassword);
				kSafeErase(sShellPassword);
			}
		}
	}

	if (!m_Config.iMaxTunneledConnections) SetError("maxtunnels should be at least 1");

	// On the outlet and inlet a secret is required to authenticate against
	// the relay. On the relay it is optional: without -s,
	// the bootstrap admin user is not seeded and peer logins must be
	// authenticated entirely against the users table in the store.
	// giving -L forwards selects the inlet role (the -client flag stays
	// as a compatibility alias for the same)
	if (!m_Config.LocalForwards.empty())
	{
		m_Config.bInletRole = true;
	}

	if (!IsRelay() && m_Config.Secrets.empty())
	{
		SetError(m_Config.bInletRole ? "an inlet needs a secret (-s or -secret-file)"
		                             : "an outlet needs a secret (-s or -secret-file)");
	}

	if (m_Config.bInletRole)
	{
		if (IsRelay())
		{
			SetError("-L needs -relay <host>");
		}
		if (m_Config.LocalForwards.empty())
		{
			SetError("an inlet needs at least one -L <localport>:<tunnelname>");
		}
		if (!m_Config.sShellPasswordHash.empty())
		{
			SetError("-shell-pass-file / -shell-password are outlet options, not inlet options");
		}
	}

	if (IsRelay())
	{
		if (!m_Config.DefaultTarget.empty()
		    && m_Config.DefaultTarget.Port.get() == 0)
		{
			SetError("-t / -target needs an explicit port number");
		}

		// --------------------------------------------------------------
		// Mode detection — see ExtendedConfig::Mode.
		//
		// Rules:
		//   * Launched by a service manager (systemd / launchd / SCM)
		//     → Stateful. -f / -t / -s are forbidden: they would
		//     either land in the generated unit file (security risk:
		//     secrets on disk, world-readable) or silently compete
		//     with DB rows. Configure tunnels via the admin UI and
		//     seed the admin password via `-install` (Phase 3) or
		//     `-set-admin` (Phase 3).
		//   * Interactive launch with -f and -t on the CLI
		//     → AdHoc. No SQLite file is opened, no admin UI, peer
		//     auth uses -s only. Intended for recovery / bootstrap
		//     on an SSH session when the admin UI is unreachable.
		//   * Interactive launch without -f / -t
		//     → Stateful. Everything comes from the DB; the operator
		//     uses the admin UI at /Configure/ to add tunnels. -s
		//     optionally bootstraps the admin password on first run
		//     (legacy behaviour, to be removed in Phase 3).
		// --------------------------------------------------------------
		const bool bIsService     = KService::IsRunningAsService();
		const bool bHasCliTunnel  = (m_Config.iRawPort != 0)
		                         || !m_Config.DefaultTarget.empty();
		const bool bHasCliSecret  = !m_Config.Secrets.empty();
		const bool bHasExplicitDB = !m_Config.sDatabasePath.empty();

		if (bIsService)
		{
			m_Config.eMode = ExtendedConfig::Mode::Stateful;

			if (bHasCliTunnel)
			{
				SetError("in service mode, -f / -t are not allowed; "
				         "configure tunnels via the admin UI");
			}
			if (bHasCliSecret)
			{
				SetError("in service mode, -s is not allowed; "
				         "the `nodes` table in the admin DB is "
				         "authoritative for peer authentication");
			}
		}
		else if (bHasCliTunnel)
		{
			m_Config.eMode = ExtendedConfig::Mode::AdHoc;

			if (!bHasCliSecret)
			{
				SetError("ad-hoc mode (-f / -t on the CLI) requires "
				         "-s <secret> for tunnel authentication");
			}
			if (bHasExplicitDB)
			{
				SetError("-db is not compatible with -f / -t ad-hoc "
				         "mode; either drop -db (ad-hoc) or drop "
				         "-f / -t (stateful via admin UI)");
			}
			if (m_Config.iRawPort == 0 || m_Config.DefaultTarget.empty())
			{
				SetError("-f and -t must both be given to define the "
				         "ad-hoc tunnel");
			}
		}
		else
		{
			m_Config.eMode = ExtendedConfig::Mode::Stateful;
		}

		// Resolve the DB path for Stateful mode. AdHoc leaves
		// sDatabasePath empty so RelayServer skips opening a store.
		if (m_Config.eMode == ExtendedConfig::Mode::Stateful
		    && !bHasExplicitDB)
		{
			// Prefer the system-wide path only when running as a
			// root-equivalent service (UID 0 on POSIX, LocalSystem
			// assumption on Windows: kGetUid() returns 0 there
			// regardless). Interactive root launches also get the
			// system path, which matches `sudo ktunnel ...` intent.
			const bool bSystemScope = (kGetUid() == 0);
			m_Config.sDatabasePath = KTunnelStore::DefaultDatabasePath(bSystemScope);
		}

#if DEKAF2_HAS_ED25519
		// Resolve the default identity-key path the same way (Stateful
		// puts it next to the DB; AdHoc with -persist puts it in the
		// user config dir; AdHoc without -persist leaves it empty so
		// RelayServer's ctor generates an ephemeral key in RAM).
		// An explicit `-identity-key <path>` always wins.
		if (m_Config.bAESPayload && m_Config.sIdentityKeyPath.empty())
		{
			m_Config.sIdentityKeyPath = DefaultIdentityKeyPath(
				m_Config.sDatabasePath,
				m_Config.eMode == ExtendedConfig::Mode::AdHoc,
				m_Config.bPersistCert);
		}
#endif

		// In interactive Stateful mode, -s no longer does anything (the
		// `nodes` table is the only authority for tunnel logins, the
		// `admins` table for the UI). We accept it without error but log
		// a warning so an operator who pasted the old CLI sees what
		// changed and how to migrate.
		if (m_Config.eMode == ExtendedConfig::Mode::Stateful
		    && !m_Config.Secrets.empty())
		{
			m_Config.Message("note: -s is ignored in stateful mode; "
			                 "use `ktunnel -set-admin` to set the admin "
			                 "password and `ktunnel -add-node` (or the "
			                 "admin UI) for tunnel-endpoint accounts");
			m_Config.Secrets.clear();   // make sure no code path picks
			                            // it up by accident
		}

		m_Config.Message("starting as relay with{} TLS in {} mode",
		                 m_Config.bNoTLS ? "out" : "",
		                 m_Config.eMode == ExtendedConfig::Mode::AdHoc ? "ad-hoc" : "stateful");

		if (m_Config.eMode == ExtendedConfig::Mode::Stateful)
		{
			m_Config.Message("admin UI available at {}://<host>:{}/Configure/",
			                 m_Config.bNoTLS ? "http" : "https", m_Config.iPort);
		}

		RelayServer Relay(m_Config);
	}
	else if (m_Config.bInletRole)
	{
		m_Config.Message("starting as inlet, connecting relay with{} TLS at {}",
		                 m_Config.bNoTLS ? "out" : "",
		                 m_Config.ExposedHost);

		InletHost Client(m_Config);

		KService::SetShutdownHandler([&Client]() { Client.Shutdown(); });

		Client.Run();

		KService::SetShutdownHandler(nullptr);
	}
	else
	{
		m_Config.Message("starting as outlet, connecting relay with{} TLS at {}",
		                 m_Config.bNoTLS ? "out" : "",
		                 m_Config.ExposedHost);

		OutletHost Outlet(m_Config);

		// Service-manager shutdown is now routed through
		// OutletHost::Shutdown() on every platform:
		//
		//   * Windows SCM stop: KService::SetShutdownHandler is the
		//     ONLY path (the SCM does not deliver SIGINT / SIGTERM).
		//   * POSIX systemctl stop / launchctl stop / launchctl unload:
		//     KService::SetShutdownHandler hooks SIGTERM specifically;
		//     SIGINT (interactive Ctrl+C) is deliberately left at the
		//     KSignals default (std::exit(EXIT_SUCCESS)) for an instant
		//     exit, since that matches user expectation for Ctrl+C.
		//
		// Why this is now safe (and was not before): KTunnel::Stop()
		// closes the tunnel stream which calls SignalDisconnecting() on
		// KIOStreamSocket. That sets the disconnecting flag AND wakes
		// the KPollInterruptor (eventfd on Linux, pipe on other POSIX,
		// no-op on Windows because WSAPoll auto-unblocks on socket
		// close), so a blocked poll() inside KTunnel::ReadMessage()
		// returns promptly instead of sitting out a full ControlPing
		// timeout. This means a SIGTERM from the service manager
		// produces a clean disconnect within milliseconds — no risk
		// of systemd's TimeoutStopSec firing SIGKILL.
		KService::SetShutdownHandler([&Outlet]()
		{
			Outlet.Shutdown();
		});

		Outlet.Run();

		// Detach the handler before Protected goes out of scope so a
		// late stop event from the service manager (or, on POSIX, a
		// belated SIGTERM from a parent shell) cannot dereference a
		// dangling reference.
		KService::SetShutdownHandler({});
	}

	return 0;

} // Main

// =============================================================================
// helpers — admin-bootstrap subcommands (`-install`, `-set-admin`, `-add-node`)
// =============================================================================
//
// These run BEFORE KService::Run() in main(): they take a quick look at argv,
// branch on whichever of our own subcommands is present, and either short-
// circuit (`-set-admin` / `-add-node`: do the DB upsert and exit) or do their
// pre-work and then fall through to KService::Run (`-install`: prompt for
// password and seed the DB before letting KService register the service unit).
//
// We do NOT use KOptions for this preliminary parse: KOptions expects to
// describe the *full* argument set and would reject the service-management
// flags. A small bespoke argv-walker is good enough for the handful of flags
// we care about here, and it leaves the eventual KOptions parse in
// Tunnel::Main untouched.

namespace {

//-----------------------------------------------------------------------------
/// Match a CLI flag with single- or double-dash prefix. Both `-install` and
/// `--install` are accepted (matches the convention used by KService::HandleCLI).
bool MatchesBootstrapFlag (KStringView sArg, KStringView sName)
//-----------------------------------------------------------------------------
{
	if      (sArg.starts_with("--")) sArg.remove_prefix(2);
	else if (sArg.starts_with("-"))  sArg.remove_prefix(1);
	else                             return false;
	return sArg == sName;

} // MatchesBootstrapFlag

//-----------------------------------------------------------------------------
/// Returns true if `sName` (without dash prefix) is anywhere in argv.
bool HasBootstrapFlag (int argc, char** argv, KStringView sName)
//-----------------------------------------------------------------------------
{
	for (int i = 1; i < argc; ++i)
	{
		if (MatchesBootstrapFlag(argv[i], sName)) return true;
	}
	return false;

} // HasBootstrapFlag

//-----------------------------------------------------------------------------
/// Returns the value following `-sName` / `--sName` in argv (i.e. argv[i+1]),
/// or an empty view if the flag is missing or has no following token.
KStringViewZ GetBootstrapFlagValue (int argc, char** argv, KStringView sName)
//-----------------------------------------------------------------------------
{
	for (int i = 1; i + 1 < argc; ++i)
	{
		if (MatchesBootstrapFlag(argv[i], sName)) return argv[i + 1];
	}
	return {};

} // GetBootstrapFlagValue

//-----------------------------------------------------------------------------
/// Read a password from `-pass-file <path>` if the operator supplied one,
/// stripping a single trailing newline (Unix or DOS). Returns true if the
/// flag was given AND the file was read successfully; on any failure we
/// emit a stderr message and return false so the caller can abort.
bool TryReadPassFile (int argc, char** argv, KString& sPasswordOut)
//-----------------------------------------------------------------------------
{
	auto sPath = GetBootstrapFlagValue(argc, argv, "pass-file");
	if (sPath.empty()) return false;

	// as UTF-8, whatever encoding a byte order mark announces - PowerShell writes UTF-16
	if (!kReadText(sPath, sPasswordOut))
	{
		KErr.FormatLine(">> ktunnel: cannot read password file '{}'", sPath);
		sPasswordOut.clear();
		return false;
	}

	// Strip exactly one trailing newline if present — many editors add
	// one automatically and we do NOT want it to become part of the
	// hashed password.
	while (!sPasswordOut.empty()
	       && (sPasswordOut.back() == '\n' || sPasswordOut.back() == '\r'))
	{
		sPasswordOut.pop_back();
	}

	if (sPasswordOut.empty())
	{
		KErr.FormatLine(">> ktunnel: password file '{}' is empty", sPath);
		return false;
	}
	return true;

} // TryReadPassFile

//-----------------------------------------------------------------------------
/// Pick the DB path the bootstrap subcommands should write to:
///   1. explicit `-db <path>` always wins
///   2. otherwise: KTunnelStore::DefaultDatabasePath(bWantSystem)
/// where `bWantSystem` follows the same rule as the runtime resolution
/// in Tunnel::Main (UID 0 → system path, else user path).
///
/// @p bForceSystem is an escape hatch for callers that know a priori
/// the admin DB must live under the machine-wide path (e.g. a future
/// OS-integration flow that runs under root after an explicit elevation
/// step). No current caller sets it; both -set-admin and -install leave
/// the UID-0 check do the work, which keeps non-root `ktunnel -install`
/// working as a user-scope install (DB under $HOME/.config/ktunnel/).
KString ResolveBootstrapDBPath (int argc, char** argv, bool bForceSystem)
//-----------------------------------------------------------------------------
{
	auto sExplicit = GetBootstrapFlagValue(argc, argv, "db");
	if (!sExplicit.empty()) return sExplicit;

	const bool bSystem = bForceSystem || (kGetUid() == 0);
	return KTunnelStore::DefaultDatabasePath(bSystem);

} // ResolveBootstrapDBPath

//-----------------------------------------------------------------------------
/// Open the store at @p sPath, hash @p sPassword, upsert (insert or
/// update) the admin row at @p sUser. Returns true on success and emits
/// success / failure messages to stdout / stderr.
bool SeedAdminUser (KStringView  sPath,
                    KStringView  sUser,
                    KStringViewZ sPassword)
//-----------------------------------------------------------------------------
{
	KTunnelStore Store(sPath);

	if (Store.HasError())
	{
		KErr.FormatLine(">> ktunnel: cannot open store '{}': {}",
		                Store.GetDatabasePath(),
		                Store.GetLastError());
		return false;
	}

	KPasswordHash Hasher(std::chrono::milliseconds(100), KPasswordHash::Algorithm::Argon2, /*bComputeAtFirstUse=*/false);

	auto sHash = Hasher.GenerateHash(sPassword);

	if (sHash.empty())
	{
		KErr.FormatLine(">> ktunnel: failed to hash admin password");
		return false;
	}

	auto oExisting = Store.GetAdmin(sUser);

	if (oExisting)
	{
		// Rotate the password.
		if (!Store.UpdateAdminPasswordHash(sUser, sHash))
		{
			KErr.FormatLine(">> ktunnel: cannot update admin '{}': {}",
			                sUser, Store.GetLastError());
			return false;
		}
		KOut.FormatLine("admin '{}' updated in {}",
		                sUser, Store.GetDatabasePath());

		KTunnelStore::Event ev;
		ev.sKind   = "admin_password_change";
		ev.sAdmin  = sUser;
		ev.sDetail = "password rotated via -set-admin / -install";
		Store.LogEvent(ev);
	}
	else
	{
		KTunnelStore::Admin a;
		a.sUsername     = sUser;
		a.sPasswordHash = sHash;
		if (!Store.AddAdmin(a))
		{
			KErr.FormatLine(">> ktunnel: cannot create admin '{}': {}",
			                sUser, Store.GetLastError());
			return false;
		}
		KOut.FormatLine("admin '{}' created in {}",
		                sUser, Store.GetDatabasePath());

		KTunnelStore::Event ev;
		ev.sKind   = "bootstrap";
		ev.sAdmin  = a.sUsername;
		ev.sDetail = "admin seeded via -set-admin / -install";
		Store.LogEvent(ev);
	}

	return true;

} // SeedAdminUser

//-----------------------------------------------------------------------------
/// Open the store at @p sPath, hash @p sPassword, upsert (insert or update)
/// the node row at @p sName. Returns true on success and emits success /
/// failure messages to stdout / stderr. New nodes are created with the
/// `enabled` flag set; existing rows keep their `enabled` state untouched.
bool SeedOutlet (KStringView  sPath,
               KStringView  sName,
               KStringViewZ sPassword)
//-----------------------------------------------------------------------------
{
	KTunnelStore Store(sPath);

	if (Store.HasError())
	{
		KErr.FormatLine(">> ktunnel: cannot open store '{}': {}",
		                Store.GetDatabasePath(),
		                Store.GetLastError());
		return false;
	}

	KPasswordHash Hasher(std::chrono::milliseconds(100), KPasswordHash::Algorithm::Argon2, /*bComputeAtFirstUse=*/false);

	auto sHash = Hasher.GenerateHash(sPassword);

	if (sHash.empty())
	{
		KErr.FormatLine(">> ktunnel: failed to hash outlet password");
		return false;
	}

	auto oExisting = Store.GetOutlet(sName);

	if (oExisting)
	{
		if (!Store.UpdateOutletPasswordHash(sName, sHash))
		{
			KErr.FormatLine(">> ktunnel: cannot update outlet '{}': {}",
			                sName, Store.GetLastError());
			return false;
		}
		KOut.FormatLine("outlet '{}' updated in {}",
		                sName, Store.GetDatabasePath());

		KTunnelStore::Event ev;
		ev.sKind   = "node_password_change";
		ev.sOutlet = sName;
		ev.sDetail = "password rotated via -add-outlet";
		Store.LogEvent(ev);
	}
	else
	{
		KTunnelStore::Outlet n;
		n.sName         = sName;
		n.sPasswordHash = sHash;
		n.bEnabled      = true;
		if (!Store.AddOutlet(n))
		{
			KErr.FormatLine(">> ktunnel: cannot create outlet '{}': {}",
			                sName, Store.GetLastError());
			return false;
		}
		KOut.FormatLine("outlet '{}' created in {}",
		                sName, Store.GetDatabasePath());

		KTunnelStore::Event ev;
		ev.sKind   = "node_add";
		ev.sOutlet   = n.sName;
		ev.sDetail = "outlet seeded via -add-outlet";
		Store.LogEvent(ev);
	}

	return true;

} // SeedOutlet

//-----------------------------------------------------------------------------
/// Open the store at @p sPath, hash @p sPassword, upsert the client row at
/// @p sName. Same contract as SeedOutlet, for the third identity realm: an
/// operator-side ktunnel that connects IN with `-client`.
bool SeedInlet (KStringView  sPath,
                 KStringView  sName,
                 KStringViewZ sPassword,
                 KStringView  sAllowTunnels)
//-----------------------------------------------------------------------------
{
	KTunnelStore Store(sPath);

	if (Store.HasError())
	{
		KErr.FormatLine(">> ktunnel: cannot open store '{}': {}",
		                Store.GetDatabasePath(), Store.GetLastError());
		return false;
	}

	KPasswordHash Hasher(std::chrono::milliseconds(100), KPasswordHash::Algorithm::Argon2, /*bComputeAtFirstUse=*/false);

	auto sHash = Hasher.GenerateHash(sPassword);

	if (sHash.empty())
	{
		KErr.FormatLine(">> ktunnel: failed to hash inlet password");
		return false;
	}

	auto oExisting = Store.GetInlet(sName);

	if (oExisting)
	{
		if (!Store.UpdateInletPasswordHash(sName, sHash))
		{
			KErr.FormatLine(">> ktunnel: cannot update inlet '{}': {}",
			                sName, Store.GetLastError());
			return false;
		}
		if (!sAllowTunnels.empty())
		{
			Store.SetInletAllowTunnels(sName, sAllowTunnels);
		}
		KOut.FormatLine("inlet '{}' updated in {}", sName, Store.GetDatabasePath());

		KTunnelStore::Event ev;
		ev.sKind   = "inlet_password_change";
		ev.sAdmin  = sName;
		ev.sDetail = "password rotated via -add-inlet";
		Store.LogEvent(ev);
	}
	else
	{
		KTunnelStore::Inlet c;
		c.sName         = sName;
		c.sPasswordHash = sHash;
		c.bEnabled      = true;
		c.sAllowTunnels = sAllowTunnels;

		if (!Store.AddInlet(c))
		{
			KErr.FormatLine(">> ktunnel: cannot create inlet '{}': {}",
			                sName, Store.GetLastError());
			return false;
		}
		KOut.FormatLine("inlet '{}' created in {}{}", sName, Store.GetDatabasePath(),
		                sAllowTunnels.empty() ? " (may use every tunnel)"
		                                      : kFormat(" (tunnels: {})", sAllowTunnels));

		KTunnelStore::Event ev;
		ev.sKind   = "inlet_add";
		ev.sAdmin  = c.sName;
		ev.sDetail = "inlet seeded via -add-inlet";
		Store.LogEvent(ev);
	}

	return true;

} // SeedInlet

//-----------------------------------------------------------------------------
/// Interactive admin-name capture for first-install bootstrap. Echoes a
/// `[default]` hint and accepts an empty Enter as "use the default". The
/// returned name has been Trim()ed; an empty return means stdin is not a
/// TTY (non-interactive callers must supply `-admin-user <name>` instead
/// — `BootstrapAdminForInstall` checks for that flag first and only calls
/// here when no flag was given).
KString PromptForAdminName (KStringView sDefault = "admin")
//-----------------------------------------------------------------------------
{
#if !defined(DEKAF2_IS_WINDOWS)
	if (!::isatty(STDIN_FILENO))
	{
		KErr.FormatLine(">> ktunnel: stdin is not a TTY; supply -admin-user <name> "
		                "for non-interactive installs");
		return {};
	}
#endif

	KOut.Write(kFormat("Admin user name [{}]: ", sDefault)).Flush();

	KString sLine;
	kReadLine(KIn, sLine);
	sLine.Trim();

	return sLine.empty() ? KString(sDefault) : sLine;

} // PromptForAdminName

//-----------------------------------------------------------------------------
/// Interactive password capture: prompt twice (echo off), require both
/// entries to match and to be non-empty. Up to @p iMaxAttempts attempts.
/// Falls back to `-pass-file` if that flag was given, in which case no
/// prompt is shown at all (TTY is not even consulted).
bool CapturePassword (int argc, char** argv, KString& sPasswordOut,
                      std::size_t iMaxAttempts = 3)
//-----------------------------------------------------------------------------
{
	if (HasBootstrapFlag(argc, argv, "pass-file"))
	{
		return TryReadPassFile(argc, argv, sPasswordOut);
	}

#if !defined(DEKAF2_IS_WINDOWS)
	if (!::isatty(STDIN_FILENO))
	{
		KErr.FormatLine(">> ktunnel: stdin is not a TTY; supply -pass-file <path> for non-interactive installs");
		return false;
	}
#endif

	for (std::size_t iAttempt = 0; iAttempt < iMaxAttempts; ++iAttempt)
	{
		auto sFirst  = kPromptForPassword("Set password:    ");
		if (sFirst.empty())
		{
			KErr.FormatLine(">> ktunnel: empty password not allowed");
			continue;
		}
		auto sSecond = kPromptForPassword("Confirm password: ");
		if (sFirst == sSecond)
		{
			sPasswordOut = std::move(sFirst);
			return true;
		}
		KErr.FormatLine(">> ktunnel: passwords do not match, please try again");
	}

	KErr.FormatLine(">> ktunnel: too many failed attempts, giving up");
	return false;

} // CapturePassword

//-----------------------------------------------------------------------------
/// Handle `-set-admin`: standalone subcommand that creates or rotates the
/// admin user in the configuration DB and exits. Intended for
///   - first-time setup on an interactive box that was never `-install`ed
///   - password rotation after installation
///   - automated provisioning via `-pass-file` (e.g. cloud-init, Ansible)
int RunSetAdmin (int argc, char** argv)
//-----------------------------------------------------------------------------
{
	// We deliberately do NOT use `-n` here — that flag belongs to the
	// runtime tunnel (`Tunnel::Main`: peer node name on the protected
	// host) and re-using it would create a footgun where the same arg
	// means different things in different contexts.
	auto sUser = GetBootstrapFlagValue(argc, argv, "admin-user");
	if (sUser.empty()) sUser = "admin";

	const auto sDBPath = ResolveBootstrapDBPath(argc, argv, /*bForceSystem=*/false);

	KString sPassword;

	if (!CapturePassword(argc, argv, sPassword))
	{
		return 1;
	}

	return SeedAdminUser(sDBPath, sUser, sPassword) ? 0 : 1;

} // RunSetAdmin

//-----------------------------------------------------------------------------
/// Handle `-add-node`: standalone subcommand that creates or rotates a
/// tunnel-endpoint (node) login in the configuration DB and exits. The
/// node name is taken from `-node-name <name>` (required). Intended for
/// non-interactive provisioning of new tunnel endpoints — the admin UI
/// covers the interactive case.
int RunAddOutlet (int argc, char** argv)
//-----------------------------------------------------------------------------
{
	auto sName = GetBootstrapFlagValue(argc, argv, "outlet-name");
	if (sName.empty()) sName = GetBootstrapFlagValue(argc, argv, "node-name");
	if (sName.empty())
	{
		KErr.FormatLine(">> ktunnel: -add-outlet requires -outlet-name <name>");
		return 1;
	}

	const auto sDBPath = ResolveBootstrapDBPath(argc, argv, /*bForceSystem=*/false);

	KString sPassword;

	if (!CapturePassword(argc, argv, sPassword))
	{
		return 1;
	}

	return SeedOutlet(sDBPath, sName, sPassword) ? 0 : 1;

} // RunAddOutlet

//-----------------------------------------------------------------------------
int RunAddInlet (int argc, char** argv)
//-----------------------------------------------------------------------------
{
	auto sName = GetBootstrapFlagValue(argc, argv, "inlet-name");
	if (sName.empty()) sName = GetBootstrapFlagValue(argc, argv, "client-name");
	if (sName.empty())
	{
		KErr.FormatLine(">> ktunnel: -add-inlet requires -inlet-name <name>");
		return 1;
	}

	const auto sDBPath = ResolveBootstrapDBPath(argc, argv, /*bForceSystem=*/false);
	auto sTunnels = GetBootstrapFlagValue(argc, argv, "inlet-tunnels");
	if (sTunnels.empty()) sTunnels = GetBootstrapFlagValue(argc, argv, "client-tunnels");

	KString sPassword;

	if (!CapturePassword(argc, argv, sPassword))
	{
		return 1;
	}

	return SeedInlet(sDBPath, sName, sPassword, sTunnels) ? 0 : 1;

} // RunAddInlet

//-----------------------------------------------------------------------------
/// Handle the bootstrap step that runs immediately before the actual
/// service registration. Same rules as RunSetAdmin, except on success we
/// DO NOT exit; main() falls through to KService::Run which then writes
/// the unit / plist / SCM record.
///
/// Scope of the admin DB follows ResolveBootstrapDBPath's normal rule:
///   * sudo ktunnel -install (UID 0) → /var/lib/ktunnel/ktunnel.db,
///     paired with the system-level service that KService::Install
///     registers under the same UID.
///   * ktunnel -install as a normal user → $HOME/.config/ktunnel/ktunnel.db,
///     paired with a user-scope service (macOS LaunchAgent under
///     ~/Library/LaunchAgents, user-systemd unit, etc.) that
///     KService::Install writes in the same scope.
///   * explicit -db <path> always wins, regardless of UID.
///
/// We used to hard-force the system path here so that a sudo-install
/// would not accidentally land the DB in /root/.config/, but that
/// case is already covered by the UID-0 branch inside
/// ResolveBootstrapDBPath and forcing system-scope broke the common
/// non-root install path (EACCES on /var/lib/ktunnel/).
bool BootstrapAdminForInstall (int argc, char** argv)
//-----------------------------------------------------------------------------
{
	const auto sDBPath = ResolveBootstrapDBPath(argc, argv, /*bForceSystem=*/false);

	KOut.FormatLine("ktunnel: pre-install admin bootstrap → {}", sDBPath);

	// Idempotency: only seed the very first admin row. If the admins
	// table is already populated, leave it alone — `-install` is a
	// service-lifecycle command (write the unit, register with the
	// service manager) and re-running it should not silently rotate
	// the admin password. Rotation / additional admins go through the
	// explicit `-set-admin` subcommand or the admin UI.
	std::size_t iAdminCount = 0;
	{
		KTunnelStore Store(sDBPath);
		if (Store.HasError())
		{
			KErr.FormatLine(">> ktunnel: cannot open store '{}': {}",
			                Store.GetDatabasePath(), Store.GetLastError());
			return false;
		}
		iAdminCount = Store.CountAdmins();
	}

	if (iAdminCount == 0)
	{
		// First install on this DB → prompt for the admin name and
		// password, then seed the row. The CLI flag wins over the
		// prompt so non-interactive provisioners (cloud-init, Ansible
		// with `-pass-file`) can name the admin without a TTY.
		KString sUser = GetBootstrapFlagValue(argc, argv, "admin-user");
		if (sUser.empty())
		{
			sUser = PromptForAdminName(/*sDefault=*/"admin");
			if (sUser.empty()) return false;   // not a TTY; PromptForAdminName already explained
		}

		KString sPassword;
		if (!CapturePassword(argc, argv, sPassword))
		{
			return false;
		}

		if (!SeedAdminUser(sDBPath, sUser, sPassword))
		{
			return false;
		}
	}
	else
	{
		KOut.FormatLine("admins table already has {} entr{} — leaving it untouched.",
		                iAdminCount, iAdminCount == 1 ? "y" : "ies");
		KOut.FormatLine("(use `ktunnel -set-admin [-admin-user <name>]` to rotate or add an admin)");

		// Surface a hint when the operator passed flags whose only
		// purpose is admin seeding — without it, the silent skip would
		// look like a bug ("I gave -pass-file and nothing happened").
		if (   HasBootstrapFlag(argc, argv, "admin-user")
		    || HasBootstrapFlag(argc, argv, "pass-file"))
		{
			KOut.FormatLine("note: -admin-user / -pass-file ignored on -install when the admins table is non-empty.");
		}
	}

#if DEKAF2_HAS_ED25519
	// Bootstrap the Ed25519 server identity at the same time so the operator
	// has the fingerprint in hand (to paste into the protected hosts'
	// `-trust-fingerprint`) before the service even starts. If an explicit
	// `-identity-key <path>` was given on the command line, honor it;
	// otherwise pair the identity with the admin DB by deriving the path
	// from the DB path's directory.
	KString sIdentityPath = GetBootstrapFlagValue(argc, argv, "identity-key");

	if (sIdentityPath.empty())
	{
		sIdentityPath = DefaultIdentityKeyPath(sDBPath, /*bAdHoc=*/false, /*bPersist=*/true);
	}

	auto Identity = LoadOrGenerateIdentity(sIdentityPath, /*bGenerateIfMissing=*/true);

	if (!Identity)
	{
		KErr.FormatLine(">> ktunnel: cannot prepare server identity — install aborted");
		return false;
	}

	auto sFingerprint = KTunnel::FormatFingerprint(Identity->GetPublicKeyRaw());

	KOut.FormatLine("");
	KOut.FormatLine("server identity: {}", sIdentityPath);
	KOut.FormatLine("fingerprint:     {}", sFingerprint);
	KOut.FormatLine("");
	KOut.FormatLine("On every protected host, run with one of:");
	KOut.FormatLine("  ktunnel ... -aes -trust-fingerprint '{}'", sFingerprint);
	KOut.FormatLine("  ktunnel ... -aes -trust-on-first-use");
	KOut.FormatLine("");
#endif

	return true;

} // BootstrapAdminForInstall

#if DEKAF2_HAS_ED25519
//-----------------------------------------------------------------------------
/// Handle `-fingerprint`: read the Ed25519 server-identity PEM (resolved
/// the same way as the admin DB — explicit `-identity-key`, else next to
/// the resolved DB path), print its SHA-256 fingerprint to stdout, exit.
/// Does NOT generate a fresh key when the file is missing — use `-install`
/// for that. This keeps `-fingerprint` a side-effect-free read.
int RunPrintFingerprint (int argc, char** argv)
//-----------------------------------------------------------------------------
{
	KString sIdentityPath = GetBootstrapFlagValue(argc, argv, "identity-key");

	if (sIdentityPath.empty())
	{
		const auto sDBPath = ResolveBootstrapDBPath(argc, argv, /*bForceSystem=*/false);
		sIdentityPath = DefaultIdentityKeyPath(sDBPath, /*bAdHoc=*/false, /*bPersist=*/true);
	}

	auto Identity = LoadOrGenerateIdentity(sIdentityPath, /*bGenerateIfMissing=*/false);

	if (!Identity)
	{
		KErr.FormatLine(">> ktunnel: no identity at '{}'", sIdentityPath);
		KErr.FormatLine(">>   run `ktunnel -install` (or copy a PEM there) to create one");
		return 1;
	}

	auto sFingerprint = KTunnel::FormatFingerprint(Identity->GetPublicKeyRaw());

	KOut.FormatLine("{}", sFingerprint);
	KErr.FormatLine("# server identity: {}", sIdentityPath);

	return 0;

} // RunPrintFingerprint
#endif

//-----------------------------------------------------------------------------
/// Build a filtered copy of argv that omits the bootstrap-only flags.
/// KService::Install() persists every argv element it sees into the
/// generated systemd unit / launchd plist / SCM record, so we MUST
/// strip the one-shot bootstrap flags here — otherwise:
///   * `-pass-file <path>` would end up in the unit file and the
///     bootstrap secret would re-execute (or fail) on every service
///     start;
///   * `-admin-user` is meaningless to the runtime and would cause a
///     KOptions parse error in Tunnel::Main on every service launch.
/// Flags that ARE meaningful at runtime (`-db`, `-p`, `-cert`, etc.)
/// pass through unmodified.
///
/// Returns a vector of pointers into the original argv array — the
/// caller keeps that vector alive for as long as the filtered argv
/// is in use. The vector is null-terminated to match argv conventions.
std::vector<char*> FilterBootstrapArgs (int& argc_inout, char** argv)
//-----------------------------------------------------------------------------
{
	static constexpr KStringView SkipFlags[] = {
		KStringView("admin-user"),
		KStringView("node-name"),
		KStringView("pass-file"),
	};

	std::vector<char*> out;
	out.reserve(static_cast<std::size_t>(argc_inout) + 1);

	for (int i = 0; i < argc_inout; ++i)
	{
		bool bSkipped = false;
		for (auto sSkip : SkipFlags)
		{
			if (MatchesBootstrapFlag(argv[i], sSkip))
			{
				// Skip the flag itself and consume its value (if any).
				if (i + 1 < argc_inout) ++i;
				bSkipped = true;
				break;
			}
		}
		if (!bSkipped) out.push_back(argv[i]);
	}

	argc_inout = static_cast<int>(out.size());
	out.push_back(nullptr);   // argv is conventionally null-terminated
	return out;

} // FilterBootstrapArgs

} // anonymous namespace

//-----------------------------------------------------------------------------
int main(int argc, char** argv)
//-----------------------------------------------------------------------------
{
	// admin-bootstrap subcommands. We intercept these BEFORE
	// KService::Run() because:
	//   * `-set-admin` is purely our concern; KService doesn't know it.
	//   * `-install` is KService's, but we need to seed the admin user
	//     into the DB before KService writes the systemd unit / plist /
	//     SCM record. If the bootstrap fails (e.g. password mismatch,
	//     DB unwritable) we abort immediately so no half-installed
	//     service is left behind.
	if (HasBootstrapFlag(argc, argv, "set-admin"))
	{
		return RunSetAdmin(argc, argv);
	}

	if (HasBootstrapFlag(argc, argv, "add-inlet") || HasBootstrapFlag(argc, argv, "add-client"))
	{
		return RunAddInlet(argc, argv);
	}

	if (HasBootstrapFlag(argc, argv, "add-outlet") || HasBootstrapFlag(argc, argv, "add-node"))
	{
		return RunAddOutlet(argc, argv);
	}

#if DEKAF2_HAS_ED25519
	if (HasBootstrapFlag(argc, argv, "fingerprint"))
	{
		return RunPrintFingerprint(argc, argv);
	}
#endif

	if (HasBootstrapFlag(argc, argv, "install"))
	{
		// A protected-host install (-e/-exposed present) has no admin DB,
		// no admin UI and no server identity — the runtime never opens
		// either. Skip the bootstrap entirely so the install needs no
		// admin password and leaves no unused ktunnel.db behind.
		if (HasBootstrapFlag(argc, argv, "e") || HasBootstrapFlag(argc, argv, "exposed"))
		{
			KOut.FormatLine("ktunnel: remote-role install (-relay given) — skipping admin bootstrap");
		}
		else if (!BootstrapAdminForInstall(argc, argv))
		{
			return 1;
		}
		// Fall through: KService::Run sees -install and registers the
		// service. The runtime service launch will then read the seeded
		// admin password from the same DB.
	}

	// Strip bootstrap-only flags (-admin-user, -pass-file) so they are
	// not persisted into the unit / plist / SCM record. Done unconditionally
	// because KService::Run also dispatches things like -uninstall / -start
	// / -stop where these flags would simply be noise. The filtered argv
	// is owned by `FilteredArgv` for the rest of main().
	auto FilteredArgv = FilterBootstrapArgs(argc, argv);
	char** const filtered_argv = FilteredArgv.data();

	// KService::Run() handles service-management flags (-install / -uninstall /
	// -start / -stop / -status / --help) before fnMain runs, and engages the
	// SCM / systemd / launchd integration when the process was launched by a
	// service manager. Interactive launches fall through to the lambda.
	return KService::Run("ktunnel", argc, filtered_argv,
		[](int ac, char** av)
		{
			try
			{
				return Tunnel().Main(ac, av);
			}
			catch (const std::exception& ex)
			{
				KErr.FormatLine(">> {}: {}", "ktunnel", ex.what());
			}
			return 1;
		},
		true,
		"KTunnel",
		"Secure reverse tunnel");
}
