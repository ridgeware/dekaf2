#include "catch.hpp"

#include <dekaf2/crypto/rsa/krsacert.h>
#include <dekaf2/crypto/rsa/krsakey.h>
#include <dekaf2/crypto/ec/keckey.h>
#include <dekaf2/time/clock/ktime.h>
#include <dekaf2/time/duration/kduration.h>
#include <openssl/evp.h>
#include <openssl/objects.h>
#include <openssl/x509.h>

using namespace dekaf2;

TEST_CASE("KRSACert")
{
	SECTION("CreateAndVerify")
	{
		KRSAKey Key(1024);
		CHECK ( Key.empty() == false );

		KRSACert Cert(Key, "localhost", "US", "TestOrg");
		CHECK ( Cert.empty() == false );
		CHECK ( Cert.IsValidNow() == true );
		CHECK ( Cert.CheckDomain(KString("localhost")) == true );
		CHECK ( Cert.CheckCountryCode(KString("US")) == true );
		CHECK ( Cert.CheckOrganization(KString("TestOrg")) == true );
	}

	SECTION("MoveConstructCert")
	{
		KRSAKey Key(1024);
		KRSACert Cert(Key, "localhost", "US");
		CHECK ( Cert.empty() == false );

		KRSACert Moved(std::move(Cert));
		CHECK ( Moved.empty() == false );
		CHECK ( Cert.empty()  == true  );
		CHECK ( Moved.IsValidNow() == true );
	}

	SECTION("MoveAssignOverExisting")
	{
		// move assign over an existing cert must not leak
		KRSAKey Key1(1024);
		KRSACert Cert1(Key1, "example.com", "US");
		CHECK ( Cert1.empty() == false );

		KRSAKey Key2(1024);
		KRSACert Cert2(Key2, "other.com", "DE");
		CHECK ( Cert2.empty() == false );

		Cert2 = std::move(Cert1);
		CHECK ( Cert2.empty() == false );
		CHECK ( Cert1.empty() == true  );
		CHECK ( Cert2.CheckDomain(KString("example.com")) == true );
	}

	SECTION("throw-on-error flag survives a cert move (KErrorBase state is transferred)")
	{
		// regression: the move ctor only transferred m_X509Cert, so the KErrorBase
		// subobject (incl. the throw-on-error flag) was dropped on move.
		KRSAKey Key(1024);
		KRSACert Cert(Key, "localhost", "US");
		Cert.SetThrowOnError(true);
		REQUIRE ( Cert.WouldThrowOnError() );

		KRSACert Moved(std::move(Cert));
		CHECK ( Moved.WouldThrowOnError() );
	}

	SECTION("CheckDomain is length-aware (an embedded NUL does not cause a false match)")
	{
		// regression: CheckByNID compared the cert field as a NUL-terminated C-string,
		// ignoring its real length. A CN of "localhost\0evil.example" would then match
		// the truncated "localhost". A length-aware compare must reject it.
		KRSAKey Key(1024);
		KString sCN(KStringView("localhost\0evil.example", 22)); // embedded NUL
		KRSACert Cert(Key, sCN, "US");
		REQUIRE ( Cert.empty() == false );

		// the actual CN is the full 22-byte string, not "localhost"
		CHECK_FALSE ( Cert.CheckDomain("localhost") );
	}

	SECTION("ValidFromFuture")
	{
		// notAfter must be ValidFrom + ValidFor, not now + ValidFor
		KRSAKey Key(1024);

		auto FutureStart = KUnixTime::now() + chrono::hours(24 * 30); // 30 days from now
		auto ValidFor    = chrono::hours(24 * 365); // 1 year

		KRSACert Cert(Key, "localhost", "US", "", "", KDuration(ValidFor), FutureStart);
		CHECK ( Cert.empty() == false );

		// the cert should NOT be valid now (starts 30 days from now)
		CHECK ( Cert.IsValidNow() == false );

		// the cert should be valid at FutureStart
		CHECK ( Cert.IsValidAt(FutureStart + chrono::hours(1)) == true );

		// the cert should be valid near the end: FutureStart + ValidFor - 1 day
		CHECK ( Cert.IsValidAt(FutureStart + ValidFor - chrono::hours(24)) == true );

		// the cert should NOT be valid beyond FutureStart + ValidFor
		CHECK ( Cert.IsValidAt(FutureStart + ValidFor + chrono::hours(24)) == false );
	}

	SECTION("CheckOrCreateKeyAndCertErrorOnBadKey")
	{
		// CheckOrCreateKeyAndCert must return error on key load failure
		KString sKey  = "INVALID PEM KEY DATA";
		KString sCert;

		auto sError = KRSACert::CheckOrCreateKeyAndCert(false, sKey, sCert);
		CHECK ( sError.empty() == false );
	}

	SECTION("CertSerialUnique")
	{
		// serial numbers should not all be identical
		KRSAKey Key(1024);

		KRSACert Cert1(Key, "localhost", "US");
		KRSACert Cert2(Key, "localhost", "US");

		auto sPEM1 = Cert1.GetPEM();
		auto sPEM2 = Cert2.GetPEM();

		CHECK ( sPEM1.size() > 0 );
		CHECK ( sPEM2.size() > 0 );
		// with random serials, the PEMs should differ
		CHECK ( sPEM1 != sPEM2 );
	}

	SECTION("PEMRoundTrip")
	{
		KRSAKey Key(1024);
		KRSACert Cert(Key, "myhost.local", "DE", "MyOrg");
		CHECK ( Cert.empty() == false );

		auto sPEM = Cert.GetPEM();
		CHECK ( sPEM.size() > 0 );

		KRSACert Cert2(sPEM);
		CHECK ( Cert2.empty() == false );
		CHECK ( Cert2.CheckDomain("myhost.local") == true );
		CHECK ( Cert2.CheckCountryCode("DE") == true );
		CHECK ( Cert2.CheckOrganization("MyOrg") == true );
		CHECK ( Cert2.IsValidNow() == true );
	}

	SECTION("a cert for an EC key")
	{
		// a key on P-256 signs with SHA-256, a key on P-384 with SHA-384, a key on P-521 with SHA-512
		auto CheckCert = [](KECKey::Curve Curve, int iKeyBits, int iSignatureNID)
		{
			KECKey Key(Curve);
			REQUIRE ( Key.empty() == false );

			KRSACert Cert(Key, "localhost", "US", "TestOrg");
			REQUIRE ( Cert.empty() == false );
			CHECK   ( Cert.IsValidNow()                 == true );
			CHECK   ( Cert.CheckDomain("localhost")     == true );
			CHECK   ( Cert.CheckOrganization("TestOrg") == true );

			auto* PubKey = ::X509_get_pubkey(Cert.GetCert());
			REQUIRE ( PubKey != nullptr );
			CHECK   ( ::EVP_PKEY_base_id(PubKey) == EVP_PKEY_EC );
			CHECK   ( ::EVP_PKEY_bits(PubKey)    == iKeyBits    );
			::EVP_PKEY_free(PubKey);

			CHECK ( ::X509_get_signature_nid(Cert.GetCert())        == iSignatureNID );
			CHECK ( ::X509_verify(Cert.GetCert(), Key.GetEVPPKey()) == 1             );

			// signing again, as after AddExtension(), keeps the digest
			CHECK ( Cert.Sign(Key)                                  == true          );
			CHECK ( ::X509_get_signature_nid(Cert.GetCert())        == iSignatureNID );
			CHECK ( ::X509_verify(Cert.GetCert(), Key.GetEVPPKey()) == 1             );

			// the cert of another key does not verify with this key
			KECKey   Other(Curve);
			KRSACert OtherCert(Other, "localhost", "US");
			REQUIRE ( OtherCert.empty() == false );
			CHECK   ( ::X509_verify(OtherCert.GetCert(), Key.GetEVPPKey()) != 1 );

			// the PEM of the cert loads again
			KRSACert Loaded(Cert.GetPEM());
			REQUIRE ( Loaded.empty() == false );
			CHECK   ( Loaded.CheckDomain("localhost") == true );
		};

		CheckCert(KECKey::Curve::P256, 256, NID_ecdsa_with_SHA256);
		CheckCert(KECKey::Curve::P384, 384, NID_ecdsa_with_SHA384);
		CheckCert(KECKey::Curve::P521, 521, NID_ecdsa_with_SHA512);
	}

	SECTION("a cert for an EC key that is not set")
	{
		KECKey   Key;
		KRSACert Cert(Key, "localhost", "US");
		CHECK ( Cert.empty()    == true  );
		CHECK ( Cert.HasError() == true  );
		CHECK ( Cert.Sign(Key)  == false );
	}
}
