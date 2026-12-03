#include "catch.hpp"

#include <dekaf2/crypto/ec/keckey.h>
#include <dekaf2/crypto/ec/kecsign.h>
#include <dekaf2/crypto/encoding/khex.h>
#include <dekaf2/crypto/encoding/kbase64.h>

using namespace dekaf2;

namespace {

// the P-384 key of RFC 6979 Appendix A.2.6: the private key and the two
// coordinates of the public key
constexpr KStringView sRFC6979Private = "6B9D3DAD2E1B8C1C05B19875B6659F4DE23C3B667BF297BA"
                                        "9AA47740787137D896D5724E4C70A825F872C9EA60D2EDF5";
constexpr KStringView sRFC6979X       = "EC3A4E415B4E19A4568618029F427FA5DA9A8BC4AE92E02E"
                                        "06AAE5286B300C64DEF8F0EA9055866064A254515480BC13";
constexpr KStringView sRFC6979Y       = "8015D9B72D7D57244EA8EF9AC0C621896708A59367F9DFB9"
                                        "F54CA84B3F1C9DB1288B231C3AE0D4FE7344FD2533264720";

// the P-521 key of RFC 6979 Appendix A.2.7, each number in its 66 bytes
constexpr KStringView sRFC6979Private521 = "00FAD06DAA62BA3B25D2FB40133DA757205DE67F5BB0"
                                           "018FEE8C86E1B68C7E75CAA896EB32F1F47C70855836"
                                           "A6D16FCC1466F6D8FBEC67DB89EC0C08B0E996B83538";
constexpr KStringView sRFC6979X521       = "01894550D0785932E00EAA23B694F213F8C3121F86DC"
                                           "97A04E5A7167DB4E5BCD371123D46E45DB6B5D5370A7"
                                           "F20FB633155D38FFA16D2BD761DCAC474B9A2F5023A4";
constexpr KStringView sRFC6979Y521       = "00493101C962CD4D2FDDF782285E64584139C2F91B47"
                                           "F87FF82354D6630F746A28A0DB25741B5B34A828008B"
                                           "22ACC23F924FAAFBD4D33F81EA66956DFEAA2BFDFCF5";

//-----------------------------------------------------------------------------
/// the P-521 key of RFC 7515 Appendix A.4
const KJSON& RFC7515Key()
//-----------------------------------------------------------------------------
{
	static const KJSON s_jKey
	{
		{ "kty", "EC"    },
		{ "crv", "P-521" },
		{ "x"  , "AekpBQ8ST8a8VcfVOTNl353vSrDCLLJXmPk06wTjxrrjcBpXp5EOnYG_NjFZ6OvLFV1jSfS9tsz4qUxcWceqwQGk" },
		{ "y"  , "ADSmRA43Z1DSNx_RvcLI87cdL07l6jQyyBXMoxVg_l2Th-x3S1WDhjDly79ajL4Kkd0AZMaZmh9ubmf63e3kyMj2" },
		{ "d"  , "AY5pb7A0UFiB3RELSD64fTLOSV_jazdF7fLYyuTw8lOfRhWg6Y6rUrPAxerEzgdRhajnu0ferB0d53vM9mE15j2C" }
	};

	return s_jKey;
}

} // end of anonymous namespace

TEST_CASE("KECKey")
{
	SECTION("default ctor is empty")
	{
		KECKey Key;
		CHECK ( Key.empty() );
		CHECK_FALSE ( Key.IsPrivateKey() );
	}

	SECTION("a PEM string as a pointer to char and as a string literal")
	{
		KECKey Original(true);
		REQUIRE_FALSE ( Original.empty() );

		auto sPEM = Original.GetPEM(false);

		// this is the PEM string, not the request to generate a key
		KECKey FromPointer(sPEM.c_str());

		CHECK_FALSE ( FromPointer.empty()        );
		CHECK_FALSE ( FromPointer.IsPrivateKey() );
		CHECK       ( FromPointer.GetPublicKeyRaw() == Original.GetPublicKeyRaw() );

		// and a string literal that is no PEM gives no key
		KECKey FromLiteral("this is not a key");

		CHECK ( FromLiteral.empty() );
	}

	SECTION("Generate creates a valid key pair")
	{
		KECKey Key(true);
		CHECK_FALSE ( Key.empty() );
		CHECK       ( Key.IsPrivateKey() );
		CHECK_FALSE ( Key.HasError() );
	}

	SECTION("GetPrivateKeyRaw returns 32 bytes")
	{
		KECKey Key(true);
		REQUIRE_FALSE ( Key.empty() );

		auto sPriv = Key.GetPrivateKeyRaw();
		CHECK ( sPriv.size() == 32 );
	}

	SECTION("GetPublicKeyRaw returns 65 bytes with 0x04 prefix")
	{
		KECKey Key(true);
		REQUIRE_FALSE ( Key.empty() );

		auto sPub = Key.GetPublicKeyRaw();
		REQUIRE ( sPub.size() == 65 );
		CHECK   ( static_cast<unsigned char>(sPub[0]) == 0x04 );
	}

	SECTION("PEM round-trip (private key)")
	{
		KECKey Key1(true);
		REQUIRE_FALSE ( Key1.empty() );

		KString sPEM = Key1.GetPEM(true);
		CHECK_FALSE ( sPEM.empty() );
		CHECK ( sPEM.starts_with("-----BEGIN") );

		KECKey Key2(sPEM);
		REQUIRE_FALSE ( Key2.empty() );
		CHECK ( Key2.IsPrivateKey() );
		CHECK ( Key2.GetPrivateKeyRaw() == Key1.GetPrivateKeyRaw() );
		CHECK ( Key2.GetPublicKeyRaw()  == Key1.GetPublicKeyRaw() );
	}

	SECTION("PEM round-trip (public key)")
	{
		KECKey Key1(true);
		REQUIRE_FALSE ( Key1.empty() );

		KString sPubPEM = Key1.GetPEM(false);
		CHECK_FALSE ( sPubPEM.empty() );

		KECKey Key2(sPubPEM);
		REQUIRE_FALSE ( Key2.empty() );
		CHECK_FALSE ( Key2.IsPrivateKey() );
		CHECK ( Key2.GetPublicKeyRaw() == Key1.GetPublicKeyRaw() );
	}

	SECTION("raw key round-trip (private)")
	{
		KECKey Key1(true);
		REQUIRE_FALSE ( Key1.empty() );

		auto sPrivRaw = Key1.GetPrivateKeyRaw();
		auto sPubRaw  = Key1.GetPublicKeyRaw();

		KECKey Key2;
		CHECK ( Key2.CreateFromRaw(sPrivRaw, true) );
		CHECK ( Key2.IsPrivateKey() );
		CHECK ( Key2.GetPublicKeyRaw() == sPubRaw );
	}

	SECTION("raw key round-trip (public)")
	{
		KECKey Key1(true);
		REQUIRE_FALSE ( Key1.empty() );

		auto sPubRaw = Key1.GetPublicKeyRaw();

		KECKey Key2;
		CHECK ( Key2.CreateFromRaw(sPubRaw, false) );
		CHECK_FALSE ( Key2.IsPrivateKey() );
		CHECK ( Key2.GetPublicKeyRaw() == sPubRaw );
	}

	SECTION("clear resets the key")
	{
		KECKey Key(true);
		REQUIRE_FALSE ( Key.empty() );

		Key.clear();
		CHECK ( Key.empty() );
	}

	SECTION("move construction")
	{
		KECKey Key1(true);
		REQUIRE_FALSE ( Key1.empty() );

		auto sPub = Key1.GetPublicKeyRaw();

		KECKey Key2(std::move(Key1));
		CHECK_FALSE ( Key2.empty() );
		CHECK       ( Key1.empty() );
		CHECK       ( Key2.GetPublicKeyRaw() == sPub );
	}

	SECTION("move assignment")
	{
		KECKey Key1(true);
		REQUIRE_FALSE ( Key1.empty() );

		auto sPub = Key1.GetPublicKeyRaw();

		KECKey Key2;
		Key2 = std::move(Key1);
		CHECK_FALSE ( Key2.empty() );
		CHECK       ( Key1.empty() );
		CHECK       ( Key2.GetPublicKeyRaw() == sPub );
	}

	SECTION("ECDH shared secret: both sides agree")
	{
		KECKey Alice(true);
		KECKey Bob(true);
		REQUIRE_FALSE ( Alice.empty() );
		REQUIRE_FALSE ( Bob.empty() );

		KString sSecretA = Alice.DeriveSharedSecret(Bob.GetPublicKeyRaw());
		KString sSecretB = Bob.DeriveSharedSecret(Alice.GetPublicKeyRaw());

		REQUIRE ( sSecretA.size() == 32 );
		REQUIRE ( sSecretB.size() == 32 );
		CHECK   ( sSecretA == sSecretB );
	}

	SECTION("ECDH with wrong key size fails")
	{
		KECKey Key(true);
		REQUIRE_FALSE ( Key.empty() );

		auto sSecret = Key.DeriveSharedSecret("too_short");
		CHECK ( sSecret.empty() );
	}

	SECTION("CreateFromPEM with invalid PEM fails")
	{
		KECKey Key;
		CHECK_FALSE ( Key.CreateFromPEM("not a PEM") );
		CHECK       ( Key.empty() );
	}

	SECTION("CreateFromRaw with wrong size fails")
	{
		KECKey Key;
		CHECK_FALSE ( Key.CreateFromRaw("wrong_size", true) );
		CHECK       ( Key.empty() );
	}

	SECTION("two generated keys are different")
	{
		KECKey Key1(true);
		KECKey Key2(true);
		CHECK ( Key1.GetPublicKeyRaw() != Key2.GetPublicKeyRaw() );
	}

	SECTION("ECDH with a peer key that is not on the curve fails")
	{
		KECKey Key(true);
		REQUIRE_FALSE ( Key.empty() );

		// (0, 0) is no point of P-256
		KString sPeer(65, '\0');
		sPeer[0] = '\x04';
		CHECK ( Key.DeriveSharedSecret(sPeer).empty() );

		// a proper point with one bit of y changed
		sPeer = KECKey(true).GetPublicKeyRaw();
		REQUIRE ( sPeer.size() == 65 );
		sPeer[64] ^= 0x01;
		CHECK ( Key.DeriveSharedSecret(sPeer).empty() );
	}

	SECTION("JWK round-trip (public key)")
	{
		KECKey Key(true);
		auto sRaw = Key.GetPublicKeyRaw();
		REQUIRE ( sRaw.size() == 65 );

		auto jJWK = Key.GetPublicJWK();
		CHECK ( jJWK.size() == 4 );
		CHECK ( jJWK["kty"] == "EC"    );
		CHECK ( jJWK["crv"] == "P-256" );
		CHECK ( KBase64Url::Decode(jJWK["x"].String()) == sRaw.ToView( 1, 32) );
		CHECK ( KBase64Url::Decode(jJWK["y"].String()) == sRaw.ToView(33, 32) );

		KECKey Key2;
		REQUIRE     ( Key2.CreateFromJWK(jJWK) );
		CHECK_FALSE ( Key2.IsPrivateKey() );
		CHECK       ( Key2.GetPublicKeyRaw() == sRaw );
		CHECK       ( Key2.GetPrivateJWK().empty() );
	}

	SECTION("JWK round-trip (private key)")
	{
		KECKey Key(true);

		auto jJWK = Key.GetPrivateJWK();
		CHECK ( jJWK.size() == 5 );
		CHECK ( KBase64Url::Decode(jJWK["d"].String()) == Key.GetPrivateKeyRaw() );

		KECKey Key2;
		REQUIRE ( Key2.CreateFromJWK(jJWK) );
		CHECK   ( Key2.IsPrivateKey() );
		CHECK   ( Key2.GetPrivateKeyRaw() == Key.GetPrivateKeyRaw() );
		CHECK   ( Key2.GetPublicKeyRaw()  == Key.GetPublicKeyRaw()  );
	}

	SECTION("JWK with key id and algorithm is the bare JWK plus three members")
	{
		KECKey Key(true);

		auto jBare = Key.GetPublicJWK();
		auto jFull = Key.GetPublicJWK("key-1");
		CHECK ( jFull.size()  == 7       );
		CHECK ( jFull["kid"]  == "key-1" );
		CHECK ( jFull["alg"]  == "ES256" );
		CHECK ( jFull["use"]  == "sig"   );
		CHECK ( jFull["x"]    == jBare["x"] );
		CHECK ( jFull["y"]    == jBare["y"] );

		// the additional members do not disturb the import
		KECKey Key2;
		REQUIRE ( Key2.CreateFromJWK(jFull) );
		CHECK   ( Key2.GetPublicKeyRaw() == Key.GetPublicKeyRaw() );
	}

	SECTION("JWK known-answer test (RFC 7517 Appendix A.2)")
	{
		KJSON jJWK {
			{ "kty", "EC"    },
			{ "crv", "P-256" },
			{ "x"  , "MKBCTNIcKUSDii11ySs3526iDZ8AiTo7Tu6KPAqv7D4" },
			{ "y"  , "4Etl6SRW2YiLUrN5vfvVHuhp7x8PxltmWWlbbM4IFyM" },
			{ "d"  , "870MB6gfuTJ4HtUnUvYMyJpr5eUZNP4Bk43bVdj3eAE" },
			{ "use", "enc"   },
			{ "kid", "1"     }
		};

		// the import computes the point from d and compares it with x and y
		KECKey Key;
		REQUIRE ( Key.CreateFromJWK(jJWK) );
		CHECK   ( Key.IsPrivateKey() );

		auto jOut = Key.GetPrivateJWK();
		CHECK ( jOut["x"] == jJWK["x"] );
		CHECK ( jOut["y"] == jJWK["y"] );
		CHECK ( jOut["d"] == jJWK["d"] );
	}

	SECTION("CreateFromJWK refuses what is no key on its curve")
	{
		KECKey Good(true);
		auto jGood = Good.GetPrivateJWK();

		KECKey Key;
		CHECK_FALSE ( Key.CreateFromJWK(KJSON{}) );
		CHECK_FALSE ( Key.CreateFromJWK(KJSON::array()) );
		CHECK_FALSE ( Key.CreateFromJWK(KJSON{{ "kty", "EC" }, { "crv", "P-256" }, { "x", jGood["x"] }}) );

		auto jBad = jGood;
		jBad["kty"] = "OKP";
		CHECK_FALSE ( Key.CreateFromJWK(jBad) );

		jBad = jGood;
		jBad["crv"] = "P-384";
		CHECK_FALSE ( Key.CreateFromJWK(jBad) );

		// no curve at all is no curve of KECKey either
		jBad = jGood;
		jBad.erase("crv");
		CHECK_FALSE ( Key.CreateFromJWK(jBad) );

		// a public key that is not on the curve
		jBad = Good.GetPublicJWK();
		jBad["y"] = jBad["x"];
		CHECK_FALSE ( Key.CreateFromJWK(jBad) );

		// a private key that does not belong to the public key
		jBad = jGood;
		jBad["d"] = KECKey(true).GetPrivateJWK()["d"];
		CHECK_FALSE ( Key.CreateFromJWK(jBad) );
		CHECK       ( Key.empty() );
		CHECK       ( Key.HasError() );

		// and a failed load leaves no earlier key behind
		REQUIRE     ( Key.CreateFromJWK(jGood) );
		CHECK_FALSE ( Key.CreateFromJWK(KJSON{}) );
		CHECK       ( Key.empty() );
	}

	SECTION("the curve of a key")
	{
		// P-256 unless another curve is asked for
		KECKey Key(true);
		CHECK ( Key.GetCurve()        == KECKey::Curve::P256 );
		CHECK ( Key.GetJWSAlgorithm() == "ES256"             );

		REQUIRE ( Key.Generate(KECKey::Curve::P384) );
		CHECK   ( Key.IsPrivateKey()                         );
		CHECK   ( Key.GetCurve()        == KECKey::Curve::P384 );
		CHECK   ( Key.GetJWSAlgorithm() == "ES384"             );

		// the private key and both coordinates have 48 bytes
		CHECK   ( Key.GetPrivateKeyRaw().size() == 48 );

		auto sPub = Key.GetPublicKeyRaw();
		REQUIRE ( sPub.size() == 97 );
		CHECK   ( static_cast<unsigned char>(sPub[0]) == 0x04 );

		// the constructor with a curve generates a key as well
		KECKey Second(KECKey::Curve::P384);
		REQUIRE_FALSE ( Second.empty() );
		CHECK ( Second.GetCurve()        == KECKey::Curve::P384 );
		CHECK ( Second.GetPublicKeyRaw() != sPub                );

		// and a key that is generated anew takes the new curve
		REQUIRE ( Key.Generate() );
		CHECK   ( Key.GetCurve()               == KECKey::Curve::P256 );
		CHECK   ( Key.GetPublicKeyRaw().size() == 65                  );
	}

	SECTION("P-384: PEM, raw and moved keys keep the curve")
	{
		KECKey Key(KECKey::Curve::P384);
		REQUIRE_FALSE ( Key.empty() );

		auto sPrivRaw = Key.GetPrivateKeyRaw();
		auto sPubRaw  = Key.GetPublicKeyRaw();

		// a PEM key brings its curve
		KECKey FromPEM(Key.GetPEM(true));
		REQUIRE_FALSE ( FromPEM.empty() );
		CHECK ( FromPEM.IsPrivateKey() );
		CHECK ( FromPEM.GetCurve()         == KECKey::Curve::P384 );
		CHECK ( FromPEM.GetPrivateKeyRaw() == sPrivRaw            );
		CHECK ( FromPEM.GetPublicKeyRaw()  == sPubRaw             );

		KECKey FromPublicPEM(Key.GetPEM(false));
		REQUIRE_FALSE ( FromPublicPEM.empty()        );
		CHECK_FALSE   ( FromPublicPEM.IsPrivateKey() );
		CHECK ( FromPublicPEM.GetCurve()        == KECKey::Curve::P384 );
		CHECK ( FromPublicPEM.GetPublicKeyRaw() == sPubRaw             );

		// a raw key has its curve named
		KECKey FromRaw;
		REQUIRE ( FromRaw.CreateFromRaw(sPrivRaw, true, KECKey::Curve::P384) );
		CHECK   ( FromRaw.IsPrivateKey() );
		CHECK   ( FromRaw.GetCurve()        == KECKey::Curve::P384 );
		CHECK   ( FromRaw.GetPublicKeyRaw() == sPubRaw             );

		REQUIRE     ( FromRaw.CreateFromRaw(sPubRaw, false, KECKey::Curve::P384) );
		CHECK_FALSE ( FromRaw.IsPrivateKey() );
		CHECK       ( FromRaw.GetPublicKeyRaw() == sPubRaw );

		// the bytes of a key on one curve are no key on the other
		KECKey P256(true);
		CHECK_FALSE ( FromRaw.CreateFromRaw(sPrivRaw, true ) );
		CHECK_FALSE ( FromRaw.CreateFromRaw(sPubRaw , false) );
		CHECK_FALSE ( FromRaw.CreateFromRaw(P256.GetPrivateKeyRaw(), true , KECKey::Curve::P384) );
		CHECK_FALSE ( FromRaw.CreateFromRaw(P256.GetPublicKeyRaw() , false, KECKey::Curve::P384) );
		CHECK       ( FromRaw.empty() );

		// a moved key
		KECKey Moved(std::move(Key));
		CHECK ( Moved.GetCurve()        == KECKey::Curve::P384 );
		CHECK ( Moved.GetPublicKeyRaw() == sPubRaw             );

		KECKey Assigned;
		Assigned = std::move(Moved);
		CHECK ( Assigned.GetCurve()         == KECKey::Curve::P384 );
		CHECK ( Assigned.GetPrivateKeyRaw() == sPrivRaw            );
	}

	SECTION("P-384: known-answer test (RFC 6979 Appendix A.2.6)")
	{
		// the import computes the public key from the private key
		KECKey Key;
		REQUIRE ( Key.CreateFromRaw(kUnHex(sRFC6979Private), true, KECKey::Curve::P384) );
		CHECK   ( Key.GetPublicKeyRaw() == KString("\x04") + kUnHex(sRFC6979X) + kUnHex(sRFC6979Y) );

		// the same three numbers in base64url
		auto jJWK = Key.GetPrivateJWK();
		CHECK ( jJWK.size() == 5       );
		CHECK ( jJWK["kty"] == "EC"    );
		CHECK ( jJWK["crv"] == "P-384" );
		CHECK ( jJWK["x"]   == "7DpOQVtOGaRWhhgCn0J_pdqai8SukuAuBqrlKGswDGTe-PDqkFWGYGSiVFFUgLwT" );
		CHECK ( jJWK["y"]   == "gBXZty19VyROqO-awMYhiWcIpZNn-d-59UyoSz8cnbEoiyMcOuDU_nNE_SUzJkcg" );
		CHECK ( jJWK["d"]   == "a509rS4bjBwFsZh1tmWfTeI8O2Z78pe6mqR3QHhxN9iW1XJOTHCoJfhyyepg0u31" );
	}

	SECTION("JWK thumbprint (RFC 7638)")
	{
		// no key, no thumbprint
		CHECK ( KECKey().GetJWKThumbprint() == "" );

		// The expected values are the SHA-256 of {"crv":..,"kty":"EC","x":..,"y":..},
		// computed with another implementation. The key of RFC 7517 Appendix A.2:
		KECKey Key256;
		REQUIRE ( Key256.CreateFromJWK(KJSON {
			{ "kty", "EC"    },
			{ "crv", "P-256" },
			{ "x"  , "MKBCTNIcKUSDii11ySs3526iDZ8AiTo7Tu6KPAqv7D4" },
			{ "y"  , "4Etl6SRW2YiLUrN5vfvVHuhp7x8PxltmWWlbbM4IFyM" }
		}) );
		CHECK ( Key256.GetJWKThumbprint() == "cn-I_WNMClehiVp51i_0VpOENW1upEerA8sEam5hn-s" );

		// the key of RFC 6979 Appendix A.2.6: SHA-256 also for a key on P-384
		KECKey Key384;
		REQUIRE ( Key384.CreateFromRaw(kUnHex(sRFC6979Private), true, KECKey::Curve::P384) );
		CHECK ( Key384.GetJWKThumbprint() == "l2tfkSzhekdOr24I18E1O_-49AlK14MTo7OxJMS7-HI" );
	}

	SECTION("P-384: JWK round-trip")
	{
		KECKey Key(KECKey::Curve::P384);
		REQUIRE_FALSE ( Key.empty() );

		auto jPublic = Key.GetPublicJWK();
		CHECK ( jPublic.size() == 4       );
		CHECK ( jPublic["crv"] == "P-384" );

		KECKey Public;
		REQUIRE     ( Public.CreateFromJWK(jPublic) );
		CHECK_FALSE ( Public.IsPrivateKey() );
		CHECK       ( Public.GetCurve()        == KECKey::Curve::P384   );
		CHECK       ( Public.GetPublicKeyRaw() == Key.GetPublicKeyRaw() );

		KECKey Private;
		REQUIRE ( Private.CreateFromJWK(Key.GetPrivateJWK()) );
		CHECK   ( Private.IsPrivateKey() );
		CHECK   ( Private.GetCurve()         == KECKey::Curve::P384    );
		CHECK   ( Private.GetPrivateKeyRaw() == Key.GetPrivateKeyRaw() );

		// the algorithm of a JWKS entry is the one of the curve, unless it is named
		auto jDefault = Key.GetPublicJWK("key-1");
		auto jNamed   = Key.GetPublicJWK("key-1", "other");
		CHECK ( jDefault["alg"] == "ES384" );
		CHECK ( jNamed["alg"]   == "other" );

		// the coordinates of one curve under the name of the other
		auto jBad = jPublic;
		jBad["crv"] = "P-256";
		CHECK_FALSE ( Public.CreateFromJWK(jBad) );

		jBad["crv"] = "P-521";
		CHECK_FALSE ( Public.CreateFromJWK(jBad) );

		// and a curve that KECKey does not have
		jBad["crv"] = "secp256k1";
		CHECK_FALSE ( Public.CreateFromJWK(jBad) );
		CHECK       ( Public.empty() );
	}

	SECTION("P-384: ECDH shared secret")
	{
		KECKey Alice(KECKey::Curve::P384);
		KECKey Bob  (KECKey::Curve::P384);
		REQUIRE_FALSE ( Alice.empty() );
		REQUIRE_FALSE ( Bob.empty()   );

		auto sSecretA = Alice.DeriveSharedSecret(Bob.GetPublicKeyRaw());
		auto sSecretB = Bob.DeriveSharedSecret(Alice.GetPublicKeyRaw());

		REQUIRE ( sSecretA.size() == 48 );
		CHECK   ( sSecretA == sSecretB  );

		// keys on two curves have no shared secret
		KECKey Carol(true);
		CHECK ( Alice.DeriveSharedSecret(Carol.GetPublicKeyRaw()).empty() );
		CHECK ( Carol.DeriveSharedSecret(Alice.GetPublicKeyRaw()).empty() );
	}

	SECTION("P-521: generated, PEM, raw and moved keys keep the curve")
	{
		KECKey Key(KECKey::Curve::P521);
		REQUIRE_FALSE ( Key.empty() );
		CHECK ( Key.IsPrivateKey()                           );
		CHECK ( Key.GetCurve()        == KECKey::Curve::P521 );
		CHECK ( Key.GetJWSAlgorithm() == "ES512"             );

		// 521 bits: the private key and both coordinates have 66 bytes
		auto sPrivRaw = Key.GetPrivateKeyRaw();
		auto sPubRaw  = Key.GetPublicKeyRaw();

		REQUIRE ( sPrivRaw.size() == 66  );
		REQUIRE ( sPubRaw.size()  == 133 );
		CHECK   ( static_cast<unsigned char>(sPubRaw[0]) == 0x04 );

		// a PEM key brings its curve
		KECKey FromPEM(Key.GetPEM(true));
		REQUIRE_FALSE ( FromPEM.empty() );
		CHECK ( FromPEM.IsPrivateKey() );
		CHECK ( FromPEM.GetCurve()         == KECKey::Curve::P521 );
		CHECK ( FromPEM.GetPrivateKeyRaw() == sPrivRaw            );
		CHECK ( FromPEM.GetPublicKeyRaw()  == sPubRaw             );

		KECKey FromPublicPEM(Key.GetPEM(false));
		REQUIRE_FALSE ( FromPublicPEM.empty()        );
		CHECK_FALSE   ( FromPublicPEM.IsPrivateKey() );
		CHECK ( FromPublicPEM.GetCurve()        == KECKey::Curve::P521 );
		CHECK ( FromPublicPEM.GetPublicKeyRaw() == sPubRaw             );

		// a public key of the openssl command
		KECKey FromCommand(R"(-----BEGIN PUBLIC KEY-----
MIGbMBAGByqGSM49AgEGBSuBBAAjA4GGAAQBoHYuz3RB5FI2TvGF1qrLgAZqTD50
PGkq0Rxk+N6CblZjcE3E9i02Up37E1gKE1SuzgjS+RJlhsYMv5YuiPtMmOIBnjji
2Js1gtocogFclZ5fms+gz9m9xdwcynALuiSeEFxVP1/sUfiGAVWgidUMPNkjRazQ
f3egWCJ8wdVtrCFtew8=
-----END PUBLIC KEY-----
)");
		REQUIRE_FALSE ( FromCommand.empty() );
		CHECK ( FromCommand.GetCurve()               == KECKey::Curve::P521 );
		CHECK ( FromCommand.GetPublicKeyRaw().size() == 133                 );

		// a raw key has its curve named
		KECKey FromRaw;
		REQUIRE ( FromRaw.CreateFromRaw(sPrivRaw, true, KECKey::Curve::P521) );
		CHECK   ( FromRaw.IsPrivateKey() );
		CHECK   ( FromRaw.GetCurve()        == KECKey::Curve::P521 );
		CHECK   ( FromRaw.GetPublicKeyRaw() == sPubRaw             );

		REQUIRE     ( FromRaw.CreateFromRaw(sPubRaw, false, KECKey::Curve::P521) );
		CHECK_FALSE ( FromRaw.IsPrivateKey() );
		CHECK       ( FromRaw.GetPublicKeyRaw() == sPubRaw );

		// the bytes of a key on one curve are no key on another
		KECKey P384(KECKey::Curve::P384);
		CHECK_FALSE ( FromRaw.CreateFromRaw(sPrivRaw, true ) );
		CHECK_FALSE ( FromRaw.CreateFromRaw(sPubRaw , false, KECKey::Curve::P384) );
		CHECK_FALSE ( FromRaw.CreateFromRaw(P384.GetPrivateKeyRaw(), true , KECKey::Curve::P521) );
		CHECK_FALSE ( FromRaw.CreateFromRaw(P384.GetPublicKeyRaw() , false, KECKey::Curve::P521) );
		CHECK       ( FromRaw.empty() );

		// a moved key
		KECKey Moved(std::move(Key));
		CHECK ( Moved.GetCurve()        == KECKey::Curve::P521 );
		CHECK ( Moved.GetPublicKeyRaw() == sPubRaw             );

		KECKey Assigned;
		Assigned = std::move(Moved);
		CHECK ( Assigned.GetCurve()         == KECKey::Curve::P521 );
		CHECK ( Assigned.GetPrivateKeyRaw() == sPrivRaw            );
	}

	SECTION("P-521: known-answer test (RFC 6979 Appendix A.2.7)")
	{
		// the import computes the public key from the private key
		KECKey Key;
		REQUIRE ( Key.CreateFromRaw(kUnHex(sRFC6979Private521), true, KECKey::Curve::P521) );
		CHECK   ( Key.GetPublicKeyRaw() == KString("\x04") + kUnHex(sRFC6979X521) + kUnHex(sRFC6979Y521) );

		// the same three numbers in base64url, with their leading zero bits
		auto jJWK = Key.GetPrivateJWK();
		CHECK ( jJWK.size() == 5       );
		CHECK ( jJWK["kty"] == "EC"    );
		CHECK ( jJWK["crv"] == "P-521" );
		CHECK ( jJWK["x"]   == "AYlFUNB4WTLgDqojtpTyE_jDEh-G3JegTlpxZ9tOW803ESPUbkXba11TcKfyD7YzFV04_6FtK9dh3KxHS5ovUCOk" );
		CHECK ( jJWK["y"]   == "AEkxAclizU0v3feCKF5kWEE5wvkbR_h_-CNU1mMPdGoooNsldBtbNKgoAIsirMI_kk-q-9TTP4HqZpVt_qor_fz1" );
		CHECK ( jJWK["d"]   == "APrQbapiujsl0vtAEz2nVyBd5n9bsAGP7oyG4baMfnXKqJbrMvH0fHCFWDam0W_MFGb22PvsZ9uJ7AwIsOmWuDU4" );

		// the thumbprint is a SHA-256 for this curve as well, computed with another implementation
		CHECK ( Key.GetJWKThumbprint() == "YEV1EIv9vYLGY_GThCEOLkeymqP0eeXUU7MmlJhqgGA" );
	}

	SECTION("P-521: JWK (RFC 7515 Appendix A.4)")
	{
		auto& jJWK = RFC7515Key();

		// the import computes the point from d and compares it with x and y
		KECKey Private;
		REQUIRE ( Private.CreateFromJWK(jJWK) );
		CHECK   ( Private.IsPrivateKey() );
		CHECK   ( Private.GetCurve() == KECKey::Curve::P521 );

		auto jOut = Private.GetPrivateJWK();
		CHECK ( jOut["x"] == jJWK["x"] );
		CHECK ( jOut["y"] == jJWK["y"] );
		CHECK ( jOut["d"] == jJWK["d"] );

		KECKey Public;
		REQUIRE     ( Public.CreateFromJWK(Private.GetPublicJWK()) );
		CHECK_FALSE ( Public.IsPrivateKey() );
		CHECK       ( Public.GetCurve()        == KECKey::Curve::P521       );
		CHECK       ( Public.GetPublicKeyRaw() == Private.GetPublicKeyRaw() );

		// the algorithm of a JWKS entry is the one of the curve
		CHECK ( Private.GetPublicJWK("key-1")["alg"] == "ES512" );

		// The y of this key starts with a zero byte. A coordinate has the full
		// size of the curve (RFC 7518 section 6.2.1), without that byte it is refused.
		auto sY = KBase64Url::Decode(jJWK["y"].String());
		REQUIRE ( sY.size() == 66 );
		REQUIRE ( sY[0]     == 0  );

		auto jBad = Private.GetPublicJWK();
		jBad["y"] = KBase64Url::Encode(sY.Mid(1));
		CHECK_FALSE ( Public.CreateFromJWK(jBad) );

		// the coordinates of one curve under the name of another
		jBad = Private.GetPublicJWK();
		jBad["crv"] = "P-384";
		CHECK_FALSE ( Public.CreateFromJWK(jBad) );
		CHECK       ( Public.empty() );
	}

	SECTION("P-521: ECDH shared secret")
	{
		KECKey Alice(KECKey::Curve::P521);
		KECKey Bob  (KECKey::Curve::P521);
		REQUIRE_FALSE ( Alice.empty() );
		REQUIRE_FALSE ( Bob.empty()   );

		auto sSecretA = Alice.DeriveSharedSecret(Bob.GetPublicKeyRaw());
		auto sSecretB = Bob.DeriveSharedSecret(Alice.GetPublicKeyRaw());

		REQUIRE ( sSecretA.size() == 66 );
		CHECK   ( sSecretA == sSecretB  );

		// keys on two curves have no shared secret
		KECKey Carol(KECKey::Curve::P384);
		CHECK ( Alice.DeriveSharedSecret(Carol.GetPublicKeyRaw()).empty() );
		CHECK ( Carol.DeriveSharedSecret(Alice.GetPublicKeyRaw()).empty() );
	}

	SECTION("CreateFromPEM refuses a key that is on no curve of KECKey")
	{
		// a public key on the curve secp256k1
		constexpr KStringView sSecp256k1 = R"(-----BEGIN PUBLIC KEY-----
MFYwEAYHKoZIzj0CAQYFK4EEAAoDQgAEjenBFgpRO6b8SdWHrgy9+usScg91xler
bc7px+ueWeIaOfjHd97J4GZGBkIqRdGfIC5YzvMCU7fZGGaxHNt44Q==
-----END PUBLIC KEY-----
)";

		// an Ed25519 public key
		constexpr KStringView sEd25519 = R"(-----BEGIN PUBLIC KEY-----
MCowBQYDK2VwAyEAtgUbiLoH8/mXVTulGDV6uT6bdQXBwUtX6PKwjRDx2uo=
-----END PUBLIC KEY-----
)";

		KECKey Key(true);
		REQUIRE_FALSE ( Key.empty() );

		CHECK_FALSE ( Key.CreateFromPEM(sSecp256k1) );
		CHECK       ( Key.empty()    );
		CHECK       ( Key.HasError() );

		CHECK_FALSE ( Key.CreateFromPEM(sEd25519) );
		CHECK       ( Key.empty() );
	}
}

TEST_CASE("KECSign")
{
	SECTION("Sign produces 64-byte r||s signature")
	{
		KECKey Key(true);
		REQUIRE_FALSE ( Key.empty() );

		KECSign Signer;
		KString sSig = Signer.Sign(Key, "hello world");

		CHECK_FALSE ( sSig.empty() );
		CHECK       ( sSig.size() == 64 );
	}

	SECTION("Sign + Verify round-trip")
	{
		KECKey Key(true);
		REQUIRE_FALSE ( Key.empty() );

		KECSign   Signer;
		KECVerify Verifier;

		KString sData = "the quick brown fox";
		KString sSig  = Signer.Sign(Key, sData);
		REQUIRE ( sSig.size() == 64 );

		CHECK ( Verifier.Verify(Key, sData, sSig) );
	}

	SECTION("Verify fails with wrong data")
	{
		KECKey Key(true);
		KECSign   Signer;
		KECVerify Verifier;

		KString sSig = Signer.Sign(Key, "original data");
		REQUIRE_FALSE ( sSig.empty() );

		CHECK_FALSE ( Verifier.Verify(Key, "tampered data", sSig) );
	}

	SECTION("Verify fails with wrong key")
	{
		KECKey Key1(true);
		KECKey Key2(true);
		KECSign   Signer;
		KECVerify Verifier;

		KString sData = "some data";
		KString sSig  = Signer.Sign(Key1, sData);
		REQUIRE_FALSE ( sSig.empty() );

		CHECK_FALSE ( Verifier.Verify(Key2, sData, sSig) );
	}

	SECTION("Verify fails with corrupted signature")
	{
		KECKey Key(true);
		KECSign   Signer;
		KECVerify Verifier;

		KString sData = "integrity test";
		KString sSig  = Signer.Sign(Key, sData);
		REQUIRE ( sSig.size() == 64 );

		// flip a bit
		sSig[0] ^= 0x01;
		CHECK_FALSE ( Verifier.Verify(Key, sData, sSig) );
	}

	SECTION("Verify with public-only key")
	{
		KECKey PrivKey(true);
		REQUIRE_FALSE ( PrivKey.empty() );

		// sign with private key
		KECSign Signer;
		KString sData = "verify with pub key";
		KString sSig  = Signer.Sign(PrivKey, sData);
		REQUIRE_FALSE ( sSig.empty() );

		// load public key only
		KECKey PubKey;
		PubKey.CreateFromRaw(PrivKey.GetPublicKeyRaw(), false);
		REQUIRE_FALSE ( PubKey.IsPrivateKey() );

		KECVerify Verifier;
		CHECK ( Verifier.Verify(PubKey, sData, sSig) );
	}

	SECTION("Sign with empty key fails")
	{
		KECKey Key;
		KECSign Signer;
		KString sSig = Signer.Sign(Key, "test");
		CHECK ( sSig.empty() );
	}

	SECTION("a DER signature of the openssl command")
	{
		// openssl dgst -sha256 -sign key.pem, with a key of the curve prime256v1
		constexpr KStringView sPublicKey = R"(-----BEGIN PUBLIC KEY-----
MFkwEwYHKoZIzj0CAQYIKoZIzj0DAQcDQgAE+vBTaqGkLb+7vMaOHRkL8TFQF1SD
6g//NhYs4v869WuMnRvvpJCT3/htXVOeroUJXU+2yHVh9sLFql2X7zIwuQ==
-----END PUBLIC KEY-----
)";

		KECKey Key(sPublicKey);
		REQUIRE_FALSE ( Key.empty()        );
		REQUIRE_FALSE ( Key.IsPrivateKey() );

		KStringView sData = "a message signed with the openssl command";
		auto sSig = kUnHex("3046022100f71f2298b63e1c864fd913dc37da3104ce130495a1205cd2f71cfe54c19daba0"
		                   "022100a96a58108e377e37c2c322a9b0552917ecf234252afb736d86b728b3bfbdb252");

		KECVerify Verifier;

		CHECK       ( Verifier.Verify(Key, sData, sSig, KECVerify::Format::Der) );
		CHECK_FALSE ( Verifier.Verify(Key, "another message", sSig, KECVerify::Format::Der) );
		// the default format is r||s
		CHECK_FALSE ( Verifier.Verify(Key, sData, sSig) );

		// the same two numbers in the raw format
		auto sRaw = sSig.Mid(5, 32) + sSig.Mid(40, 32);

		CHECK       ( Verifier.Verify(Key, sData, sRaw) );
		CHECK       ( Verifier.Verify(Key, sData, sRaw, KECVerify::Format::Raw) );
		CHECK_FALSE ( Verifier.Verify(Key, sData, sRaw, KECVerify::Format::Der) );

		// a changed byte, a byte after the signature, a cut signature, and none
		auto sChanged = sSig;
		sChanged[10] ^= 0x01;

		CHECK_FALSE ( Verifier.Verify(Key, sData, sChanged, KECVerify::Format::Der) );
		CHECK_FALSE ( Verifier.Verify(Key, sData, sSig + '\0', KECVerify::Format::Der) );
		CHECK_FALSE ( Verifier.Verify(Key, sData, sSig.Left(sSig.size() - 1), KECVerify::Format::Der) );
		CHECK_FALSE ( Verifier.Verify(Key, sData, "", KECVerify::Format::Der) );
	}

	SECTION("Sign + Verify with DER signatures")
	{
		KECKey Key(true);
		REQUIRE_FALSE ( Key.empty() );

		KECSign   Signer;
		KECVerify Verifier;

		KString sData = "the quick brown fox";

		for (int iRound = 0; iRound < 20; ++iRound)
		{
			auto sSig = Signer.Sign(Key, sData, KECSign::Format::Der);

			// a sequence of two integers of 32 bytes, each with a zero byte
			// in front when its first bit is set, or shorter by its leading zero bytes
			REQUIRE ( sSig.size() >= 8  );
			CHECK   ( sSig.size() <= 72 );
			CHECK   ( sSig[0] == 0x30   );
			CHECK   ( static_cast<std::size_t>(sSig[1]) == sSig.size() - 2 );

			CHECK       ( Verifier.Verify(Key, sData, sSig, KECVerify::Format::Der) );
			CHECK_FALSE ( Verifier.Verify(Key, sData, sSig) );
			CHECK_FALSE ( Verifier.Verify(Key, "tampered data", sSig, KECVerify::Format::Der) );
		}

		// the raw format is the default of both classes
		auto sRaw = Signer.Sign(Key, sData, KECSign::Format::Raw);

		CHECK ( sRaw.size() == 64 );
		CHECK ( Verifier.Verify(Key, sData, sRaw) );
	}

	SECTION("ES384: Sign + Verify with a P-384 key")
	{
		KECKey Key(KECKey::Curve::P384);
		REQUIRE_FALSE ( Key.empty() );

		KECSign   Signer;
		KECVerify Verifier;

		KString sData = "the quick brown fox";

		// r and s have 48 bytes each
		auto sSig = Signer.Sign(Key, sData);
		REQUIRE     ( sSig.size() == 96 );
		CHECK       ( Verifier.Verify(Key, sData, sSig) );
		CHECK_FALSE ( Verifier.Verify(Key, "tampered data", sSig) );

		// with the public key only
		KECKey Public;
		REQUIRE ( Public.CreateFromRaw(Key.GetPublicKeyRaw(), false, KECKey::Curve::P384) );
		CHECK   ( Verifier.Verify(Public, sData, sSig) );

		// a changed bit
		auto sChanged = sSig;
		sChanged[95] ^= 0x01;
		CHECK_FALSE ( Verifier.Verify(Key, sData, sChanged) );

		// the DER format
		auto sDER = Signer.Sign(Key, sData, KECSign::Format::Der);
		REQUIRE     ( sDER.size() >= 8   );
		CHECK       ( sDER.size() <= 104 );
		CHECK       ( Verifier.Verify(Key, sData, sDER, KECVerify::Format::Der) );
		CHECK_FALSE ( Verifier.Verify(Key, sData, sDER) );

		// a signature does not verify with a key on the other curve
		KECKey P256(true);
		auto sSig256 = Signer.Sign(P256, sData);
		REQUIRE     ( sSig256.size() == 64 );
		CHECK_FALSE ( Verifier.Verify(Key , sData, sSig256) );
		CHECK_FALSE ( Verifier.Verify(P256, sData, sSig   ) );
	}

	SECTION("ES384: known-answer test (RFC 6979 Appendix A.2.6)")
	{
		// the public key of the RFC, and its signature of "sample" with SHA-384
		KECKey Key;
		REQUIRE ( Key.CreateFromRaw(KString("\x04") + kUnHex(sRFC6979X) + kUnHex(sRFC6979Y), false, KECKey::Curve::P384) );

		auto sSig = kUnHex("94EDBB92A5ECB8AAD4736E56C691916B3F88140666CE9FA7"
		                   "3D64C4EA95AD133C81A648152E44ACF96E36DD1E80FABE46"
		                   "99EF4AEB15F178CEA1FE40DB2603138F130E740A19624526"
		                   "203B6351D0A3A94FA329C145786E679E7B82C71A38628AC8");

		KECVerify Verifier;

		CHECK       ( Verifier.Verify(Key, "sample", sSig) );
		CHECK_FALSE ( Verifier.Verify(Key, "simple", sSig) );
	}

	SECTION("ES512: Sign + Verify with a P-521 key")
	{
		KECKey Key(KECKey::Curve::P521);
		REQUIRE_FALSE ( Key.empty() );

		KECSign   Signer;
		KECVerify Verifier;

		KString sData = "the quick brown fox";

		// r and s have 66 bytes each
		auto sSig = Signer.Sign(Key, sData);
		REQUIRE     ( sSig.size() == 132 );
		CHECK       ( Verifier.Verify(Key, sData, sSig) );
		CHECK_FALSE ( Verifier.Verify(Key, "tampered data", sSig) );

		// with the public key only
		KECKey Public;
		REQUIRE ( Public.CreateFromRaw(Key.GetPublicKeyRaw(), false, KECKey::Curve::P521) );
		CHECK   ( Verifier.Verify(Public, sData, sSig) );

		// a changed bit
		auto sChanged = sSig;
		sChanged[131] ^= 0x01;
		CHECK_FALSE ( Verifier.Verify(Key, sData, sChanged) );

		// the DER format
		auto sDER = Signer.Sign(Key, sData, KECSign::Format::Der);
		REQUIRE     ( sDER.size() >= 8   );
		CHECK       ( sDER.size() <= 139 );
		CHECK       ( Verifier.Verify(Key, sData, sDER, KECVerify::Format::Der) );
		CHECK_FALSE ( Verifier.Verify(Key, sData, sDER) );

		// a signature does not verify with a key on another curve
		KECKey P384(KECKey::Curve::P384);
		auto sSig384 = Signer.Sign(P384, sData);
		REQUIRE     ( sSig384.size() == 96 );
		CHECK_FALSE ( Verifier.Verify(Key , sData, sSig384) );
		CHECK_FALSE ( Verifier.Verify(P384, sData, sSig   ) );
	}

	SECTION("ES512: known-answer tests (RFC 6979 Appendix A.2.7, RFC 7515 Appendix A.4)")
	{
		// the public key of RFC 6979, and its signature of "sample" with SHA-512
		KECKey Key;
		REQUIRE ( Key.CreateFromRaw(KString("\x04") + kUnHex(sRFC6979X521) + kUnHex(sRFC6979Y521), false, KECKey::Curve::P521) );

		auto sSig = kUnHex("00C328FAFCBD79DD77850370C46325D987CB525569FB"
		                   "63C5D3BC53950E6D4C5F174E25A1EE9017B5D450606A"
		                   "DD152B534931D7D4E8455CC91F9B15BF05EC36E377FA"
		                   "00617CCE7CF5064806C467F678D3B4080D6F1CC50AF2"
		                   "6CA209417308281B68AF282623EAA63E5B5C0723D8B8"
		                   "C37FF0777B1A20F8CCB1DCCC43997F1EE0E44DA4A67A");

		KECVerify Verifier;

		CHECK       ( Verifier.Verify(Key, "sample", sSig) );
		CHECK_FALSE ( Verifier.Verify(Key, "simple", sSig) );

		// the JWS of RFC 7515: the header {"alg":"ES512"}, the payload "Payload" and the signature
		KECKey JWSKey;
		REQUIRE ( JWSKey.CreateFromJWK(RFC7515Key()) );

		KStringView sSigned = "eyJhbGciOiJFUzUxMiJ9.UGF5bG9hZA";
		auto sJWSSig = KBase64Url::Decode("AdwMgeerwtHoh-l192l60hp9wAHZFVJbLfD_UxMi70cwnZOYaRI1bKPWROc-mZZqwqT2SI-KGDKB34XO0aw_7Xdt"
		                                  "AG8GaSwFKdCAPZgoXD2YBJZCPEX3xKpRwcdOO8KpEHwJjyqOgzDO7iKvU8vcnwNrmxYbSW9ERBXukOXolLzeO_Jn");

		REQUIRE     ( sJWSSig.size() == 132 );
		CHECK       ( Verifier.Verify(JWSKey, sSigned, sJWSSig) );
		CHECK_FALSE ( Verifier.Verify(JWSKey, "eyJhbGciOiJFUzUxMiJ9.UGF5bG9hZB", sJWSSig) );
	}
}
