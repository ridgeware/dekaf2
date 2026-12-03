#include "catch.hpp"

#include <dekaf2/crypto/pqc/kmlkem.h>

#if DEKAF2_HAS_MLKEM

#include <dekaf2/crypto/ec/kx25519.h>
#include <dekaf2/crypto/hash/kmessagedigest.h>
#include <dekaf2/crypto/encoding/kbase64.h>
#include <dekaf2/crypto/encoding/khex.h>
#include <array>

using namespace dekaf2;

namespace {

constexpr std::array<KMLKEM::ParameterSet, 3> s_AllSets {{ KMLKEM::MLKEM512, KMLKEM::MLKEM768, KMLKEM::MLKEM1024 }};

// Private keys from the seed 00 01 02 .. 3f, in the PKCS#8 form that holds the seed only.
// The digests of their public keys, the ciphertext and its shared secret were computed
// from the same seed with another implementation of ML-KEM (Apple CryptoKit).
constexpr KStringView s_sSeedKey768 =
	"-----BEGIN PRIVATE KEY-----\n"
	"MFQCAQAwCwYJYIZIAWUDBAQCBEKAQAABAgMEBQYHCAkKCwwNDg8QERITFBUWFxgZ\n"
	"GhscHR4fICEiIyQlJicoKSorLC0uLzAxMjM0NTY3ODk6Ozw9Pj8=\n"
	"-----END PRIVATE KEY-----\n";

constexpr KStringView s_sSeedKey1024 =
	"-----BEGIN PRIVATE KEY-----\n"
	"MFQCAQAwCwYJYIZIAWUDBAQDBEKAQAABAgMEBQYHCAkKCwwNDg8QERITFBUWFxgZ\n"
	"GhscHR4fICEiIyQlJicoKSorLC0uLzAxMjM0NTY3ODk6Ozw9Pj8=\n"
	"-----END PRIVATE KEY-----\n";

constexpr KStringView s_sPublicKeyDigest768  = "0b7934c83125c788995e2ba6bd761e33046b3e40571be53e023309a29f398cc9";
constexpr KStringView s_sPublicKeyDigest1024 = "c7b8fa0aa471d5ae18922d6ccad5b31e1d84f92ae723abfd13747018740a8530";

// a ciphertext for s_sSeedKey1024, base64 encoded
constexpr KStringView s_sCiphertext1024 =
	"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";

constexpr KStringView s_sSharedSecret1024 = "59f072717f01f9e50fd21f1e190b7c88c1f1b0b76fff7c0a064c0a5d32e69031";

} // end of anonymous namespace

TEST_CASE("KMLKEM")
{
	SECTION("default ctor is empty")
	{
		KMLKEM Key;
		CHECK       ( Key.empty() );
		CHECK_FALSE ( Key.IsPrivateKey() );
		CHECK       ( Key.GetPublicKeyRaw() == "" );
		CHECK       ( Key.GetPEM() == "" );
		CHECK       ( Key.Encapsulate().sSharedSecret == "" );
		CHECK       ( Key.Decapsulate("") == "" );
	}

	SECTION("names and sizes of the parameter sets")
	{
		CHECK ( KMLKEM::GetName(KMLKEM::MLKEM512)  == "ML-KEM-512"  );
		CHECK ( KMLKEM::GetName(KMLKEM::MLKEM768)  == "ML-KEM-768"  );
		CHECK ( KMLKEM::GetName(KMLKEM::MLKEM1024) == "ML-KEM-1024" );

		CHECK ( KMLKEM::GetPublicKeySize(KMLKEM::MLKEM512)   ==  800 );
		CHECK ( KMLKEM::GetPublicKeySize(KMLKEM::MLKEM768)   == 1184 );
		CHECK ( KMLKEM::GetPublicKeySize(KMLKEM::MLKEM1024)  == 1568 );

		CHECK ( KMLKEM::GetCiphertextSize(KMLKEM::MLKEM512)  ==  768 );
		CHECK ( KMLKEM::GetCiphertextSize(KMLKEM::MLKEM768)  == 1088 );
		CHECK ( KMLKEM::GetCiphertextSize(KMLKEM::MLKEM1024) == 1568 );
	}

	SECTION("both sides get the same secret")
	{
		for (auto Set : s_AllSets)
		{
			INFO ( KMLKEM::GetName(Set) );

			KMLKEM Key(Set);
			REQUIRE_FALSE ( Key.empty() );
			CHECK ( Key.IsPrivateKey()    == true );
			CHECK ( Key.HasError()        == false );
			CHECK ( Key.GetParameterSet() == Set  );

			auto sPublic = Key.GetPublicKeyRaw();
			CHECK ( sPublic.size() == KMLKEM::GetPublicKeySize(Set) );

			// the other side has the public key only
			KMLKEM Peer;
			REQUIRE ( Peer.CreateFromRaw(sPublic, Set) == true );
			CHECK   ( Peer.IsPrivateKey()    == false   );
			CHECK   ( Peer.GetParameterSet() == Set     );
			CHECK   ( Peer.GetPublicKeyRaw() == sPublic );

			auto Sent = Peer.Encapsulate();
			CHECK ( Sent.sCiphertext.size()   == KMLKEM::GetCiphertextSize(Set) );
			CHECK ( Sent.sSharedSecret.size() == 32 );

			CHECK ( Key.Decapsulate(Sent.sCiphertext) == Sent.sSharedSecret );

			// every encapsulation makes a new secret
			auto Second = Peer.Encapsulate();
			CHECK ( Second.sSharedSecret.size() == 32 );
			CHECK ( Second.sSharedSecret != Sent.sSharedSecret );
			CHECK ( Second.sCiphertext   != Sent.sCiphertext   );
			CHECK ( Key.Decapsulate(Second.sCiphertext) == Second.sSharedSecret );

			// the public key alone does not decapsulate
			CHECK ( Peer.Decapsulate(Sent.sCiphertext) == "" );
		}
	}

	SECTION("a changed ciphertext gives another secret, a ciphertext of another size none")
	{
		KMLKEM Key(KMLKEM::MLKEM1024);
		REQUIRE_FALSE ( Key.empty() );

		auto Sent = Key.Encapsulate();
		REQUIRE ( Sent.sSharedSecret.size() == 32 );

		auto sChanged = Sent.sCiphertext;
		sChanged[100] ^= 0x01;

		auto sSecret = Key.Decapsulate(sChanged);
		CHECK ( sSecret.size() == 32 );
		CHECK ( sSecret != Sent.sSharedSecret );

		// a ciphertext for another key
		KMLKEM Other(KMLKEM::MLKEM1024);
		sSecret = Other.Decapsulate(Sent.sCiphertext);
		CHECK ( sSecret.size() == 32 );
		CHECK ( sSecret != Sent.sSharedSecret );

		CHECK ( Key.Decapsulate(Sent.sCiphertext.Left(1567)) == "" );
		CHECK ( Key.Decapsulate(Sent.sCiphertext + "x")      == "" );
		CHECK ( Key.Decapsulate("")                          == "" );

		// a ciphertext of ML-KEM-768
		KMLKEM Smaller(KMLKEM::MLKEM768);
		CHECK ( Key.Decapsulate(Smaller.Encapsulate().sCiphertext) == "" );
	}

	SECTION("a raw public key has to fit its parameter set")
	{
		KMLKEM Key(KMLKEM::MLKEM768);
		REQUIRE_FALSE ( Key.empty() );

		auto sPublic = Key.GetPublicKeyRaw();

		KMLKEM Peer;
		CHECK ( Peer.CreateFromRaw(sPublic, KMLKEM::MLKEM1024) == false );
		CHECK ( Peer.empty()    == true );
		CHECK ( Peer.HasError() == true );
		CHECK ( Peer.CreateFromRaw(sPublic, KMLKEM::MLKEM512)  == false );
		CHECK ( Peer.CreateFromRaw(sPublic.Left(1183), KMLKEM::MLKEM768) == false );
		CHECK ( Peer.CreateFromRaw("", KMLKEM::MLKEM768)       == false );
		CHECK ( Peer.CreateFromRaw(sPublic, KMLKEM::MLKEM768)  == true  );
		CHECK ( Peer.empty()    == false );

		// bytes of the right size that are no key: the values of a key are below 3329
		CHECK ( Peer.CreateFromRaw(KString(1184, '\xff'), KMLKEM::MLKEM768) == false );
		CHECK ( Peer.empty()    == true );
	}

	SECTION("PEM round-trip (private key)")
	{
		KMLKEM Key1(KMLKEM::MLKEM1024);
		REQUIRE_FALSE ( Key1.empty() );

		auto sPEM = Key1.GetPEM(true);
		CHECK ( sPEM.starts_with("-----BEGIN PRIVATE KEY-----") );

		KMLKEM Key2(sPEM);
		REQUIRE_FALSE ( Key2.empty() );
		CHECK ( Key2.IsPrivateKey()    == true              );
		CHECK ( Key2.GetParameterSet() == KMLKEM::MLKEM1024 );
		CHECK ( Key2.GetPublicKeyRaw() == Key1.GetPublicKeyRaw() );

		auto Sent = Key1.Encapsulate();
		CHECK ( Sent.sSharedSecret.size() == 32 );
		CHECK ( Key2.Decapsulate(Sent.sCiphertext) == Sent.sSharedSecret );
	}

	SECTION("PEM round-trip (public key)")
	{
		KMLKEM Key1(KMLKEM::MLKEM512);
		REQUIRE_FALSE ( Key1.empty() );

		auto sPEM = Key1.GetPEM(false);
		CHECK ( sPEM.starts_with("-----BEGIN PUBLIC KEY-----") );

		KMLKEM Key2(sPEM);
		REQUIRE_FALSE ( Key2.empty() );
		CHECK ( Key2.IsPrivateKey()    == false            );
		CHECK ( Key2.GetParameterSet() == KMLKEM::MLKEM512 );
		CHECK ( Key2.GetPublicKeyRaw() == Key1.GetPublicKeyRaw() );

		// a public key has no private PEM, it gives the public one
		CHECK ( Key2.GetPEM(true) == sPEM );

		auto Sent = Key2.Encapsulate();
		CHECK ( Sent.sSharedSecret.size() == 32 );
		CHECK ( Key1.Decapsulate(Sent.sCiphertext) == Sent.sSharedSecret );
	}

	SECTION("a PEM key of another type is refused")
	{
#if DEKAF2_HAS_X25519
		KX25519 Other(true);
		REQUIRE_FALSE ( Other.empty() );

		KMLKEM Private(Other.GetPEM(true));
		CHECK ( Private.empty()    == true );
		CHECK ( Private.HasError() == true );

		KMLKEM Public(Other.GetPEM(false));
		CHECK ( Public.empty()    == true );
		CHECK ( Public.HasError() == true );
#endif
		KMLKEM NoKey("this is not a key");
		CHECK ( NoKey.empty()    == true );
		CHECK ( NoKey.HasError() == true );
	}

	SECTION("keys and secret match another implementation")
	{
		KMLKEM Key768(s_sSeedKey768);
		REQUIRE_FALSE ( Key768.empty() );
		CHECK ( Key768.IsPrivateKey()    == true             );
		CHECK ( Key768.GetParameterSet() == KMLKEM::MLKEM768 );
		CHECK ( KSHA256(Key768.GetPublicKeyRaw()).HexDigest() == s_sPublicKeyDigest768 );

		KMLKEM Key1024(s_sSeedKey1024);
		REQUIRE_FALSE ( Key1024.empty() );
		CHECK ( Key1024.IsPrivateKey()    == true              );
		CHECK ( Key1024.GetParameterSet() == KMLKEM::MLKEM1024 );
		CHECK ( KSHA256(Key1024.GetPublicKeyRaw()).HexDigest() == s_sPublicKeyDigest1024 );

		auto sSecret = Key1024.Decapsulate(KBase64::Decode(s_sCiphertext1024));
		CHECK ( kHex(sSecret) == s_sSharedSecret1024 );
	}

	SECTION("clear resets the key")
	{
		KMLKEM Key(KMLKEM::MLKEM1024);
		REQUIRE_FALSE ( Key.empty() );

		Key.clear();
		CHECK ( Key.empty()           == true             );
		CHECK ( Key.IsPrivateKey()    == false            );
		CHECK ( Key.GetParameterSet() == KMLKEM::MLKEM768 );
	}

	SECTION("move construction and assignment")
	{
		KMLKEM Key1(KMLKEM::MLKEM1024);
		REQUIRE_FALSE ( Key1.empty() );

		auto sPublic = Key1.GetPublicKeyRaw();

		KMLKEM Key2(std::move(Key1));
		CHECK ( Key1.empty()           == true              );
		CHECK ( Key2.empty()           == false             );
		CHECK ( Key2.IsPrivateKey()    == true              );
		CHECK ( Key2.GetParameterSet() == KMLKEM::MLKEM1024 );
		CHECK ( Key2.GetPublicKeyRaw() == sPublic           );

		KMLKEM Key3;
		Key3 = std::move(Key2);
		CHECK ( Key2.empty()           == true              );
		CHECK ( Key3.IsPrivateKey()    == true              );
		CHECK ( Key3.GetParameterSet() == KMLKEM::MLKEM1024 );
		CHECK ( Key3.GetPublicKeyRaw() == sPublic           );

		auto Sent = Key3.Encapsulate();
		CHECK ( Key3.Decapsulate(Sent.sCiphertext) == Sent.sSharedSecret );
	}
}

#endif // DEKAF2_HAS_MLKEM
