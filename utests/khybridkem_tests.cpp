#include "catch.hpp"

#include <dekaf2/crypto/pqc/khybridkem.h>

#if DEKAF2_HAS_HYBRIDKEM

#include <dekaf2/crypto/kdf/khkdf.h>
#include <dekaf2/crypto/hash/kmessagedigest.h>
#include <dekaf2/crypto/encoding/kbase64.h>
#include <dekaf2/crypto/encoding/khex.h>
#include <array>

using namespace dekaf2;

namespace {

constexpr std::array<KMLKEM::ParameterSet, 3> s_AllSets {{ KMLKEM::MLKEM512, KMLKEM::MLKEM768, KMLKEM::MLKEM1024 }};

// The known answers below were computed with an independent implementation of the
// combiner and of the transcript (Python: hashlib, hmac, and X25519 after RFC 7748).

// The ML-KEM-1024 key from the seed 00 01 02 .. 3f, a ciphertext for it and the
// shared secret of that ciphertext, as in the tests of KMLKEM.
constexpr KStringView s_sSeedKey1024 =
	"-----BEGIN PRIVATE KEY-----\n"
	"MFQCAQAwCwYJYIZIAWUDBAQDBEKAQAABAgMEBQYHCAkKCwwNDg8QERITFBUWFxgZ\n"
	"GhscHR4fICEiIyQlJicoKSorLC0uLzAxMjM0NTY3ODk6Ozw9Pj8=\n"
	"-----END PRIVATE KEY-----\n";

// base64 encoded
constexpr KStringView s_sCiphertext1024 =
	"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";

constexpr KStringView s_sMLKEMSecret = "59f072717f01f9e50fd21f1e190b7c88c1f1b0b76fff7c0a064c0a5d32e69031";

// the keys of RFC 7748 section 6.1: Alice has the key pair of the recipient, Bob's is the ephemeral one
constexpr KStringView s_sX25519Private   = "77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a";
constexpr KStringView s_sX25519Public    = "8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a";
constexpr KStringView s_sEphemeralPublic = "de9edb7d7b7dc1b4d35b61c2ece435373f8343c85b78674dadfc7e146f882b4f";
constexpr KStringView s_sX25519Secret    = "4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742";

// the shared secrets of the hybrid for the values above, with the info "khybridkem test" and without one
constexpr KStringView s_sHybridSecret       = "d5ccbc643c4ab28d0b7522137694a6948540157020bfc6eeeb7753f389856670";
constexpr KStringView s_sHybridSecretNoInfo = "c52f1d45a689ce9e40be2f6e4b94de4a386ec46023532a524fb8be108c95eeec";

//-----------------------------------------------------------------------------
KString Bytes(std::size_t iFrom, std::size_t iCount)
//-----------------------------------------------------------------------------
{
	KString sBytes;

	for (std::size_t i = 0; i < iCount; ++i)
	{
		sBytes += static_cast<char>(iFrom + i);
	}

	return sBytes;
}

//-----------------------------------------------------------------------------
/// the key of the known answers
KHybridKEM SeedKey()
//-----------------------------------------------------------------------------
{
	KX25519 X25519;
	X25519.CreateFromRaw(kUnHex(s_sX25519Private), true);

	return KHybridKEM(std::move(X25519), KMLKEM(s_sSeedKey1024));
}

} // end of anonymous namespace

TEST_CASE("KHybridKEM")
{
	SECTION("default ctor is empty")
	{
		KHybridKEM Key;
		CHECK       ( Key.empty() );
		CHECK_FALSE ( Key.IsPrivateKey() );
		CHECK       ( Key.GetPublicKeyRaw() == "" );
		CHECK       ( Key.GetPEM() == "" );
		CHECK       ( Key.Encapsulate().sSharedSecret == "" );
		CHECK       ( Key.Encapsulate().sCiphertext   == "" );
		CHECK       ( Key.Decapsulate("") == "" );
	}

	SECTION("names and sizes")
	{
		CHECK ( KHybridKEM::GetName(KMLKEM::MLKEM512)  == "X25519+ML-KEM-512"  );
		CHECK ( KHybridKEM::GetName(KMLKEM::MLKEM768)  == "X25519+ML-KEM-768"  );
		CHECK ( KHybridKEM::GetName(KMLKEM::MLKEM1024) == "X25519+ML-KEM-1024" );
		CHECK ( KHybridKEM::GetPublicKeySize(KMLKEM::MLKEM512)   ==  832 );
		CHECK ( KHybridKEM::GetPublicKeySize(KMLKEM::MLKEM768)   == 1216 );
		CHECK ( KHybridKEM::GetPublicKeySize(KMLKEM::MLKEM1024)  == 1600 );
		CHECK ( KHybridKEM::GetCiphertextSize(KMLKEM::MLKEM512)  ==  800 );
		CHECK ( KHybridKEM::GetCiphertextSize(KMLKEM::MLKEM768)  == 1120 );
		CHECK ( KHybridKEM::GetCiphertextSize(KMLKEM::MLKEM1024) == 1600 );
	}

	SECTION("the combiner: known answers")
	{
		auto sMLKEM  = Bytes(0, 32);
		auto sX25519 = Bytes(32, 32);

		CHECK ( kHex(KHybridKEM::Combine(sMLKEM, sX25519, "transcript", "info"))
		        == "58994f8405d2766f0ce835edbdc61bbf8155b1674c4ca17b1349c3770b2e8a1f" );

		// no transcript, no info, and more than one block of SHA-384
		CHECK ( kHex(KHybridKEM::Combine(sMLKEM, sX25519, "", "", 80))
		        == "cdd3a6848fadd291ee2ab1a36b50911102657a2b3277543363b3ed9dd5ee54c0aa1b57ac910d14eeb130dc0f9fdc050f"
		           "cde12be55e25341907b98ea5f12fd2e6c6a6602fa5edd78d695017fb220721f7" );
	}

	SECTION("the combiner: every input counts")
	{
		auto sMLKEM  = Bytes(0, 32);
		auto sX25519 = Bytes(32, 32);
		auto sSecret = KHybridKEM::Combine(sMLKEM, sX25519, "transcript", "info");

		CHECK ( sSecret.size() == 32 );
		CHECK ( KHybridKEM::Combine(sMLKEM, sX25519, "transcript", "info")  == sSecret );
		CHECK ( KHybridKEM::Combine(sMLKEM, sX25519, "transcript", "info2") != sSecret );
		CHECK ( KHybridKEM::Combine(sMLKEM, sX25519, "transcripT", "info")  != sSecret );
		// the two secrets do not change places
		CHECK ( KHybridKEM::Combine(sX25519, sMLKEM, "transcript", "info")  != sSecret );

		auto sChanged = sMLKEM;
		sChanged[31] ^= 0x01;
		CHECK ( KHybridKEM::Combine(sChanged, sX25519, "transcript", "info") != sSecret );

		sChanged = sX25519;
		sChanged[0] ^= 0x01;
		CHECK ( KHybridKEM::Combine(sMLKEM, sChanged, "transcript", "info")  != sSecret );

		// a longer secret starts with the shorter one, as with any HKDF
		CHECK ( KHybridKEM::Combine(sMLKEM, sX25519, "transcript", "info", 64).Left(32) == sSecret );
	}

	SECTION("the combiner refuses a missing secret")
	{
		auto sMLKEM  = Bytes(0, 32);
		auto sX25519 = Bytes(32, 32);

		// what KX25519 and KMLKEM return on error
		CHECK ( KHybridKEM::Combine("", sX25519, "transcript", "info") == "" );
		CHECK ( KHybridKEM::Combine(sMLKEM, "", "transcript", "info")  == "" );
		CHECK ( KHybridKEM::Combine("", "", "transcript", "info")      == "" );
		CHECK ( KHybridKEM::Combine(sMLKEM.Left(31), sX25519, "transcript", "info")  == "" );
		CHECK ( KHybridKEM::Combine(sMLKEM, sX25519 + "x", "transcript", "info")     == "" );
		// one secret of 64 bytes is not two of 32
		CHECK ( KHybridKEM::Combine(sMLKEM + sX25519, "", "transcript", "info")      == "" );
		CHECK ( KHybridKEM::Combine(sMLKEM, sX25519, "transcript", "info", 0)        == "" );
		// HKDF with SHA-384 gives 255 * 48 bytes at most
		CHECK ( KHybridKEM::Combine(sMLKEM, sX25519, "transcript", "info", 255 * 48).size() == 255 * 48 );
		CHECK ( KHybridKEM::Combine(sMLKEM, sX25519, "transcript", "info", 255 * 48 + 1)    == "" );
	}

	SECTION("the combiner is the key derivation of a handshake with a transcript")
	{
		// the derivation that KTunnel does for its hybrid key exchange, written out
		auto sMLKEM      = Bytes(100, 32);
		auto sX25519     = Bytes(200, 32);
		KString sTranscript = "ktunnel-v3";
		sTranscript += '\0';
		KHybridKEM::AppendField(sTranscript, "a field");

		auto sPRK = KHKDF::Extract(KSHA384(sTranscript).Digest(), sMLKEM + sX25519, KHKDF::SHA384);

		CHECK ( KHybridKEM::Combine(sMLKEM, sX25519, sTranscript, "ktunnel-v3 c2s")
		        == KHKDF::Expand(sPRK, "ktunnel-v3 c2s", 32, KHKDF::SHA384) );
		CHECK ( KHybridKEM::Combine(sMLKEM, sX25519, sTranscript, "ktunnel-v3 s2c")
		        == KHKDF::Expand(sPRK, "ktunnel-v3 s2c", 32, KHKDF::SHA384) );
	}

	SECTION("fields of a transcript carry their size")
	{
		KString sTranscript;
		KHybridKEM::AppendField(sTranscript, "abc");
		KHybridKEM::AppendField(sTranscript, "");
		KHybridKEM::AppendField(sTranscript, KString(258, 'x'));

		CHECK ( sTranscript.size() == 4 + 3 + 4 + 4 + 258 );
		CHECK ( kHex(sTranscript.Left(15)) == "00000003616263" "00000000" "00000102" );

		// the same bytes, cut at another place, are another transcript
		KString sOne, sOther;
		KHybridKEM::AppendField(sOne,   "ab");
		KHybridKEM::AppendField(sOne,   "c");
		KHybridKEM::AppendField(sOther, "a");
		KHybridKEM::AppendField(sOther, "bc");
		CHECK ( sOne != sOther );
	}

	SECTION("both sides get the same secret")
	{
		for (auto Set : s_AllSets)
		{
			INFO ( KHybridKEM::GetName(Set) );

			KHybridKEM Key(Set);
			REQUIRE_FALSE ( Key.empty() );
			CHECK ( Key.IsPrivateKey()    == true  );
			CHECK ( Key.HasError()        == false );
			CHECK ( Key.GetParameterSet() == Set   );

			auto sPublic = Key.GetPublicKeyRaw();
			CHECK ( sPublic.size() == KHybridKEM::GetPublicKeySize(Set) );
			// the public key of ML-KEM, then the one of X25519
			CHECK ( sPublic == Key.GetMLKEM().GetPublicKeyRaw() + Key.GetX25519().GetPublicKeyRaw() );

			// the other side has the public key only
			KHybridKEM Peer;
			REQUIRE ( Peer.CreateFromRaw(sPublic, Set) == true );
			CHECK   ( Peer.IsPrivateKey()    == false   );
			CHECK   ( Peer.GetParameterSet() == Set     );
			CHECK   ( Peer.GetPublicKeyRaw() == sPublic );

			auto Sent = Peer.Encapsulate("info");
			CHECK ( Sent.sCiphertext.size()   == KHybridKEM::GetCiphertextSize(Set) );
			CHECK ( Sent.sSharedSecret.size() == 32 );
			CHECK ( Key.Decapsulate(Sent.sCiphertext, "info") == Sent.sSharedSecret );

			// another purpose, another secret
			CHECK ( Key.Decapsulate(Sent.sCiphertext, "info2").size() == 32 );
			CHECK ( Key.Decapsulate(Sent.sCiphertext, "info2") != Sent.sSharedSecret );
			CHECK ( Key.Decapsulate(Sent.sCiphertext)          != Sent.sSharedSecret );

			// another size
			CHECK ( Key.Decapsulate(Sent.sCiphertext, "info", 48).size()   == 48 );
			CHECK ( Key.Decapsulate(Sent.sCiphertext, "info", 48).Left(32) == Sent.sSharedSecret );
			CHECK ( Peer.Encapsulate("info", 64).sSharedSecret.size()      == 64 );
			CHECK ( Peer.Encapsulate("info", 0).sSharedSecret              == "" );
			CHECK ( Peer.Encapsulate("info", 0).sCiphertext                == "" );

			// every encapsulation makes a new secret
			auto Second = Peer.Encapsulate("info");
			CHECK ( Second.sSharedSecret.size() == 32 );
			CHECK ( Second.sSharedSecret != Sent.sSharedSecret );
			CHECK ( Second.sCiphertext   != Sent.sCiphertext   );
			CHECK ( Key.Decapsulate(Second.sCiphertext, "info") == Second.sSharedSecret );

			// the public key alone does not decapsulate
			CHECK ( Peer.Decapsulate(Sent.sCiphertext, "info") == "" );
		}
	}

	SECTION("known answer for a decapsulation")
	{
		auto Key = SeedKey();
		REQUIRE_FALSE ( Key.empty() );
		CHECK ( Key.IsPrivateKey()    == true );
		CHECK ( Key.GetParameterSet() == KMLKEM::MLKEM1024 );
		CHECK ( kHex(Key.GetX25519().GetPublicKeyRaw()) == s_sX25519Public );

		// the parts are what the known answer was computed from
		auto sMLKEMCiphertext = KBase64::Decode(s_sCiphertext1024);
		CHECK ( kHex(Key.GetMLKEM().Decapsulate(sMLKEMCiphertext)) == s_sMLKEMSecret );
		CHECK ( kHex(Key.GetX25519().DeriveSharedSecret(kUnHex(s_sEphemeralPublic))) == s_sX25519Secret );

		auto sCiphertext = sMLKEMCiphertext + kUnHex(s_sEphemeralPublic);
		CHECK ( sCiphertext.size() == 1600 );

		CHECK ( kHex(Key.Decapsulate(sCiphertext, "khybridkem test")) == s_sHybridSecret       );
		CHECK ( kHex(Key.Decapsulate(sCiphertext))                    == s_sHybridSecretNoInfo );
	}

	SECTION("a changed ciphertext gives another secret, in either part")
	{
		KHybridKEM Key(KMLKEM::MLKEM1024);
		REQUIRE_FALSE ( Key.empty() );

		auto Sent = Key.Encapsulate("info");
		REQUIRE ( Sent.sSharedSecret.size() == 32 );

		// in the ciphertext of ML-KEM
		auto sChanged = Sent.sCiphertext;
		sChanged[100] ^= 0x01;
		auto sSecret = Key.Decapsulate(sChanged, "info");
		CHECK ( sSecret.size() == 32 );
		CHECK ( sSecret != Sent.sSharedSecret );

		// in the ephemeral key of X25519
		sChanged = Sent.sCiphertext;
		sChanged[1568 + 5] ^= 0x01;
		sSecret = Key.Decapsulate(sChanged, "info");
		CHECK ( sSecret.size() == 32 );
		CHECK ( sSecret != Sent.sSharedSecret );

		// a ciphertext for another key
		KHybridKEM Other(KMLKEM::MLKEM1024);
		sSecret = Other.Decapsulate(Sent.sCiphertext, "info");
		CHECK ( sSecret.size() == 32 );
		CHECK ( sSecret != Sent.sSharedSecret );

		CHECK ( Key.Decapsulate(Sent.sCiphertext.Left(1599), "info") == "" );
		CHECK ( Key.Decapsulate(Sent.sCiphertext + "x", "info")      == "" );
		CHECK ( Key.Decapsulate("", "info")                          == "" );

		// a ciphertext of the hybrid with ML-KEM-768
		KHybridKEM Smaller(KMLKEM::MLKEM768);
		CHECK ( Key.Decapsulate(Smaller.Encapsulate("info").sCiphertext, "info") == "" );
	}

	SECTION("the secret depends on both keys of the recipient")
	{
		// Two recipients that share one of the two keys: a sender that got the
		// right key of one scheme and a wrong key of the other does not arrive
		// at the secret of the recipient.
		KHybridKEM Key(KMLKEM::MLKEM1024);
		REQUIRE_FALSE ( Key.empty() );

		KX25519 SameX25519;
		REQUIRE ( SameX25519.CreateFromRaw(Key.GetX25519().GetPublicKeyRaw(), false) );
		KHybridKEM OtherMLKEM(std::move(SameX25519), KMLKEM(KMLKEM::MLKEM1024));
		REQUIRE_FALSE ( OtherMLKEM.empty() );

		auto Sent = OtherMLKEM.Encapsulate("info");
		REQUIRE ( Sent.sSharedSecret.size() == 32 );
		auto sSecret = Key.Decapsulate(Sent.sCiphertext, "info");
		CHECK ( sSecret.size() == 32 );
		CHECK ( sSecret != Sent.sSharedSecret );

		KMLKEM SameMLKEM;
		REQUIRE ( SameMLKEM.CreateFromRaw(Key.GetMLKEM().GetPublicKeyRaw(), KMLKEM::MLKEM1024) );
		KHybridKEM OtherX25519(KX25519(true), std::move(SameMLKEM));
		REQUIRE_FALSE ( OtherX25519.empty() );

		Sent = OtherX25519.Encapsulate("info");
		REQUIRE ( Sent.sSharedSecret.size() == 32 );
		sSecret = Key.Decapsulate(Sent.sCiphertext, "info");
		CHECK ( sSecret.size() == 32 );
		CHECK ( sSecret != Sent.sSharedSecret );
	}

	SECTION("an X25519 key of small order is refused")
	{
		KHybridKEM Key(KMLKEM::MLKEM768);
		REQUIRE_FALSE ( Key.empty() );

		// as the ephemeral key of a ciphertext: the X25519 secret would be all
		// zeros, and the hybrid would stand on ML-KEM alone
		auto Sent = Key.Encapsulate("info");
		REQUIRE ( Sent.sCiphertext.size() == 1120 );

		auto sZero = Sent.sCiphertext.Left(1088) + KString(32, '\0');
		CHECK ( Key.Decapsulate(sZero, "info") == "" );

		auto sOne = Sent.sCiphertext.Left(1088) + '\x01' + KString(31, '\0');
		CHECK ( Key.Decapsulate(sOne, "info") == "" );

		// as the key of the recipient
		KHybridKEM Peer;
		if (Peer.CreateFromRaw(Key.GetMLKEM().GetPublicKeyRaw() + KString(32, '\0'), KMLKEM::MLKEM768))
		{
			CHECK ( Peer.Encapsulate("info").sSharedSecret == "" );
			CHECK ( Peer.Encapsulate("info").sCiphertext   == "" );
		}
	}

	SECTION("a raw public key has to fit its parameter set")
	{
		KHybridKEM Key(KMLKEM::MLKEM768);
		REQUIRE_FALSE ( Key.empty() );

		auto sPublic = Key.GetPublicKeyRaw();

		KHybridKEM Peer;
		CHECK ( Peer.CreateFromRaw(sPublic, KMLKEM::MLKEM1024) == false );
		CHECK ( Peer.empty()    == true );
		CHECK ( Peer.HasError() == true );
		CHECK ( Peer.CreateFromRaw(sPublic)                    == false ); // ML-KEM-1024 is the default
		CHECK ( Peer.CreateFromRaw(sPublic, KMLKEM::MLKEM512)  == false );
		CHECK ( Peer.CreateFromRaw(sPublic.Left(1215), KMLKEM::MLKEM768) == false );
		CHECK ( Peer.CreateFromRaw(sPublic.Left(1184), KMLKEM::MLKEM768) == false ); // the ML-KEM key alone
		CHECK ( Peer.CreateFromRaw("", KMLKEM::MLKEM768)       == false );
		CHECK ( Peer.CreateFromRaw(sPublic, KMLKEM::MLKEM768)  == true  );
		CHECK ( Peer.empty()    == false );

		// bytes of the right size that are no key of ML-KEM
		KString sNoKey(1184, '\xff');
		sNoKey.append(sPublic.data() + 1184, 32);
		CHECK ( Peer.CreateFromRaw(sNoKey, KMLKEM::MLKEM768) == false );
		CHECK ( Peer.empty()    == true );
	}

	SECTION("composing existing keys")
	{
		KHybridKEM Key;
		CHECK ( Key.Create(KX25519(), KMLKEM(KMLKEM::MLKEM768)) == false );
		CHECK ( Key.empty()    == true );
		CHECK ( Key.HasError() == true );
		CHECK ( Key.Create(KX25519(true), KMLKEM())             == false );
		CHECK ( Key.empty()    == true );

		CHECK ( Key.Create(KX25519(true), KMLKEM(KMLKEM::MLKEM768)) == true );
		CHECK ( Key.empty()           == false );
		CHECK ( Key.IsPrivateKey()    == true  );
		CHECK ( Key.GetParameterSet() == KMLKEM::MLKEM768 );

		// a private and a public key make a public key
		KX25519 Private(true);
		KMLKEM  Public;
		REQUIRE ( Public.CreateFromRaw(Key.GetMLKEM().GetPublicKeyRaw(), KMLKEM::MLKEM768) );
		KHybridKEM Mixed(std::move(Private), std::move(Public));
		CHECK ( Mixed.empty()        == false );
		CHECK ( Mixed.IsPrivateKey() == false );
		CHECK ( Mixed.Encapsulate("info").sSharedSecret.size() == 32 );
		CHECK ( Mixed.Decapsulate(Mixed.Encapsulate("info").sCiphertext, "info") == "" );
		// and its PEM has no private key
		CHECK ( Mixed.GetPEM(true).contains("PRIVATE") == false );
	}

	SECTION("PEM round-trip (private key)")
	{
		for (auto Set : s_AllSets)
		{
			INFO ( KHybridKEM::GetName(Set) );

			KHybridKEM Key(Set);
			REQUIRE_FALSE ( Key.empty() );

			auto sPEM = Key.GetPEM(true);
			CHECK ( sPEM.starts_with("-----BEGIN PRIVATE KEY-----") );
			// the key of ML-KEM, then the key of X25519
			CHECK ( sPEM == Key.GetMLKEM().GetPEM(true) + Key.GetX25519().GetPEM(true) );

			KHybridKEM Loaded(sPEM);
			REQUIRE_FALSE ( Loaded.empty() );
			CHECK ( Loaded.IsPrivateKey()    == true );
			CHECK ( Loaded.GetParameterSet() == Set  );
			CHECK ( Loaded.GetPublicKeyRaw() == Key.GetPublicKeyRaw() );

			auto Sent = Key.Encapsulate("info");
			CHECK ( Sent.sSharedSecret.size() == 32 );
			CHECK ( Loaded.Decapsulate(Sent.sCiphertext, "info") == Sent.sSharedSecret );

			// the two blocks in the other order
			KHybridKEM Swapped;
			CHECK ( Swapped.CreateFromPEM(Key.GetX25519().GetPEM(true) + Key.GetMLKEM().GetPEM(true)) == true );
			CHECK ( Swapped.IsPrivateKey() == true );
			CHECK ( Swapped.Decapsulate(Sent.sCiphertext, "info") == Sent.sSharedSecret );
		}
	}

	SECTION("PEM round-trip (public key)")
	{
		KHybridKEM Key(KMLKEM::MLKEM1024);
		REQUIRE_FALSE ( Key.empty() );

		auto sPEM = Key.GetPEM(false);
		CHECK ( sPEM.starts_with("-----BEGIN PUBLIC KEY-----") );
		CHECK ( sPEM.contains("PRIVATE") == false );

		KHybridKEM Loaded;
		REQUIRE ( Loaded.CreateFromPEM(sPEM) == true );
		CHECK ( Loaded.IsPrivateKey()    == false );
		CHECK ( Loaded.GetParameterSet() == KMLKEM::MLKEM1024 );
		CHECK ( Loaded.GetPublicKeyRaw() == Key.GetPublicKeyRaw() );

		auto Sent = Loaded.Encapsulate("info");
		CHECK ( Sent.sSharedSecret.size() == 32 );
		CHECK ( Key.Decapsulate(Sent.sCiphertext, "info") == Sent.sSharedSecret );
	}

	SECTION("a PEM that is no pair of keys")
	{
		KHybridKEM Key(KMLKEM::MLKEM768);
		REQUIRE_FALSE ( Key.empty() );

		auto sMLKEM  = Key.GetMLKEM().GetPEM(true);
		auto sX25519 = Key.GetX25519().GetPEM(true);

		KHybridKEM Loaded;
		CHECK ( Loaded.CreateFromPEM("")                 == false );
		CHECK ( Loaded.HasError()                        == true  );
		CHECK ( Loaded.CreateFromPEM("no PEM at all")    == false );
		CHECK ( Loaded.CreateFromPEM(sMLKEM)             == false );
		CHECK ( Loaded.CreateFromPEM(sX25519)            == false );
		CHECK ( Loaded.CreateFromPEM(sMLKEM + sMLKEM)    == false );
		CHECK ( Loaded.CreateFromPEM(sX25519 + sX25519)  == false );
		CHECK ( Loaded.CreateFromPEM(sMLKEM + sX25519 + sX25519) == false );
		CHECK ( Loaded.empty()                           == true  );
		CHECK ( Loaded.CreateFromPEM(sMLKEM + sX25519)   == true  );
		CHECK ( Loaded.empty()                           == false );
	}

	SECTION("move")
	{
		KHybridKEM Key(KMLKEM::MLKEM768);
		REQUIRE_FALSE ( Key.empty() );

		auto sPublic = Key.GetPublicKeyRaw();
		auto Sent    = Key.Encapsulate("info");

		KHybridKEM Moved(std::move(Key));
		CHECK ( Moved.empty()           == false   );
		CHECK ( Moved.IsPrivateKey()    == true    );
		CHECK ( Moved.GetPublicKeyRaw() == sPublic );
		CHECK ( Moved.Decapsulate(Sent.sCiphertext, "info") == Sent.sSharedSecret );

		KHybridKEM Assigned;
		Assigned = std::move(Moved);
		CHECK ( Assigned.GetPublicKeyRaw() == sPublic );
		CHECK ( Assigned.Decapsulate(Sent.sCiphertext, "info") == Sent.sSharedSecret );

		Assigned.clear();
		CHECK ( Assigned.empty() == true );
		CHECK ( Assigned.GetPublicKeyRaw() == "" );
	}
}

#endif // DEKAF2_HAS_HYBRIDKEM
