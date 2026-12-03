#include "catch.hpp"

#include <dekaf2/crypto/ec/keckey.h>
#include <dekaf2/crypto/rsa/kcsr.h>
#include <dekaf2/crypto/rsa/krsakey.h>
#include <openssl/evp.h>
#include <openssl/bio.h>
#include <openssl/pem.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>

using namespace dekaf2;

namespace {

//-----------------------------------------------------------------------------
// ASN1_STRING_get0_data() only exists from OpenSSL 1.1.0 on, ASN1_STRING_get_length() from
// OpenSSL 4.1 on, which deprecates ASN1_STRING_length()
KStringView Asn1View(const ASN1_STRING* String)
//-----------------------------------------------------------------------------
{
#if OPENSSL_VERSION_NUMBER >= 0x40100000L
	return { reinterpret_cast<const char*>(::ASN1_STRING_get0_data(String)),
	         ::ASN1_STRING_get_length(String) };
#elif OPENSSL_VERSION_NUMBER >= 0x10100000L
	return { reinterpret_cast<const char*>(::ASN1_STRING_get0_data(String)),
	         static_cast<std::size_t>(::ASN1_STRING_length(String)) };
#else
	return { reinterpret_cast<const char*>(String->data),
	         static_cast<std::size_t>(String->length) };
#endif
}

//-----------------------------------------------------------------------------
// the first entry of a name with the given NID - X509_NAME_get_text_by_NID()
// is deprecated with OpenSSL 4
KStringView NameEntry(const X509_NAME* Name, int iNID)
//-----------------------------------------------------------------------------
{
	for (int i = 0; i < ::X509_NAME_entry_count(Name); ++i)
	{
		auto* Entry = ::X509_NAME_get_entry(Name, i);

		if (::OBJ_obj2nid(::X509_NAME_ENTRY_get_object(Entry)) == iNID)
		{
			return Asn1View(::X509_NAME_ENTRY_get_data(Entry));
		}
	}

	return {};
}

} // end of anonymous namespace

TEST_CASE("KCSR")
{
	KRSAKey Key(2048);
	REQUIRE ( Key.empty() == false );

	SECTION("CreateAndVerify")
	{
		KCSR Csr(Key, { "www.example.com", "example.com" }, "us", "TestOrg");
		REQUIRE ( Csr.empty()    == false );
		CHECK   ( Csr.HasError() == false );

		auto sPEM = Csr.GetPEM();
		CHECK ( sPEM.starts_with("-----BEGIN CERTIFICATE REQUEST-----") );

		auto sDER = Csr.GetDER();
		CHECK ( sDER.empty() == false );

		// reparse from DER and verify the self signature (proof of possession)
		const auto* pDER = reinterpret_cast<const unsigned char*>(sDER.data());
		auto* Req = ::d2i_X509_REQ(nullptr, &pDER, static_cast<long>(sDER.size()));
		REQUIRE ( Req != nullptr );

		auto* PubKey = ::X509_REQ_get_pubkey(Req);
		REQUIRE ( PubKey != nullptr );
		CHECK   ( ::X509_REQ_verify(Req, PubKey) == 1 );
		::EVP_PKEY_free(PubKey);

		// CN is the first domain
		CHECK ( NameEntry(::X509_REQ_get_subject_name(Req), NID_commonName) == "www.example.com" );

		// both domains are SAN entries
		auto* Exts = ::X509_REQ_get_extensions(Req);
		REQUIRE ( Exts != nullptr );

		auto* SANs = static_cast<GENERAL_NAMES*>(::X509V3_get_d2i(Exts, NID_subject_alt_name, nullptr, nullptr));
		REQUIRE ( SANs != nullptr );
		REQUIRE ( sk_GENERAL_NAME_num(SANs) == 2 );

		std::vector<KString> Domains;

		for (int i = 0; i < sk_GENERAL_NAME_num(SANs); ++i)
		{
			auto* Name = sk_GENERAL_NAME_value(SANs, i);
			REQUIRE ( Name->type == GEN_DNS );
			Domains.push_back(KString(Asn1View(Name->d.dNSName)));
		}

		CHECK ( Domains[0] == "www.example.com" );
		CHECK ( Domains[1] == "example.com"     );

		sk_GENERAL_NAME_pop_free(SANs, GENERAL_NAME_free);
		sk_X509_EXTENSION_pop_free(Exts, X509_EXTENSION_free);
		::X509_REQ_free(Req);
	}

	SECTION("ECKey")
	{
		KECKey ECKey(true);
		REQUIRE ( ECKey.empty() == false );

		KCSR Csr(ECKey, { "ec.example.com" });
		REQUIRE ( Csr.empty()    == false );
		CHECK   ( Csr.HasError() == false );

		auto sDER = Csr.GetDER();
		const auto* pDER = reinterpret_cast<const unsigned char*>(sDER.data());
		auto* Req = ::d2i_X509_REQ(nullptr, &pDER, static_cast<long>(sDER.size()));
		REQUIRE ( Req != nullptr );

		auto* PubKey = ::X509_REQ_get_pubkey(Req);
		REQUIRE ( PubKey != nullptr );
		CHECK   ( ::EVP_PKEY_base_id(PubKey)    == EVP_PKEY_EC );
		CHECK   ( ::X509_REQ_verify(Req, PubKey) == 1 );
		::EVP_PKEY_free(PubKey);
		::X509_REQ_free(Req);
	}

	SECTION("ECKey on P-384")
	{
		KECKey ECKey(KECKey::Curve::P384);
		REQUIRE ( ECKey.empty() == false );

		KCSR Csr(ECKey, { "ec.example.com" });
		REQUIRE ( Csr.empty()    == false );
		CHECK   ( Csr.HasError() == false );

		auto sDER = Csr.GetDER();
		const auto* pDER = reinterpret_cast<const unsigned char*>(sDER.data());
		auto* Req = ::d2i_X509_REQ(nullptr, &pDER, static_cast<long>(sDER.size()));
		REQUIRE ( Req != nullptr );

		// a P-384 key, and a signature with the digest of its size
		auto* PubKey = ::X509_REQ_get_pubkey(Req);
		REQUIRE ( PubKey != nullptr );
		CHECK   ( ::EVP_PKEY_base_id(PubKey)        == EVP_PKEY_EC           );
		CHECK   ( ::EVP_PKEY_bits(PubKey)           == 384                   );
		CHECK   ( ::X509_REQ_get_signature_nid(Req) == NID_ecdsa_with_SHA384 );
		CHECK   ( ::X509_REQ_verify(Req, PubKey)    == 1                     );
		::EVP_PKEY_free(PubKey);
		::X509_REQ_free(Req);

		// a P-256 key keeps SHA-256
		KCSR Csr256(KECKey(true), { "ec.example.com" });
		REQUIRE ( Csr256.empty() == false );
		CHECK   ( ::X509_REQ_get_signature_nid(Csr256.GetRequest()) == NID_ecdsa_with_SHA256 );

		// and a P-521 key signs with SHA-512
		KECKey ECKey521(KECKey::Curve::P521);
		KCSR   Csr521(ECKey521, { "ec.example.com" });
		REQUIRE ( Csr521.empty() == false );
		CHECK   ( ::X509_REQ_get_signature_nid(Csr521.GetRequest())         == NID_ecdsa_with_SHA512 );
		CHECK   ( ::X509_REQ_verify(Csr521.GetRequest(), ECKey521.GetEVPPKey()) == 1                 );
	}

	SECTION("Errors")
	{
		KCSR Csr;
		CHECK ( Csr.empty() == true );
		CHECK ( Csr.Create(Key, {}) == false );
		CHECK ( Csr.HasError()      == true  );

		KRSAKey NoKey;
		CHECK ( Csr.Create(NoKey, { "www.example.com" }) == false );
	}
}
