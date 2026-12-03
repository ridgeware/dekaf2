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
 //
 */

#pragma once

/// @file keckey.h
/// @brief Elliptic curve key management for the NIST curves P-256, P-384 and P-521
///
/// KECKey provides generation, import/export, and Elliptic Curve
/// Diffie-Hellman (ECDH) key agreement for the NIST curves P-256
/// (also known as secp256r1 or prime256v1), P-384 (secp384r1) and
/// P-521 (secp521r1).  P-256 is the default, KECKey::Curve::P384 and
/// KECKey::Curve::P521 select the other two.  It wraps
/// the OpenSSL EVP_PKEY API and supports both OpenSSL 1.x and 3.x.
///
/// @par Key formats
/// - **Raw private key**: 32 bytes for P-256, 48 bytes for P-384, 66 bytes
///   for P-521 (the scalar d)
/// - **Raw public key**: 65 bytes for P-256, 97 bytes for P-384, 133 bytes
///   for P-521, uncompressed (0x04 || x || y), where x and y are the
///   big-endian coordinates on the curve
/// - **PEM**: standard PEM-encoded EC private or public key
///
/// @par ECDH key agreement (Diffie-Hellman on elliptic curves)
/// ECDH allows two parties to establish a shared secret over an insecure
/// channel.  Each party generates a key pair and shares only the public
/// key.  Both parties then compute the same shared secret independently:
///
/// @code
///   Alice                              Bob
///   ─────                              ───
///   KECKey Alice(true);                KECKey Bob(true);
///
///   // exchange public keys (e.g. over the network)
///   KString sPubAlice = Alice.GetPublicKeyRaw();
///   KString sPubBob   = Bob.GetPublicKeyRaw();
///
///   // both sides compute the same 32-byte shared secret
///   KString sSecretA = Alice.DeriveSharedSecret(sPubBob);
///   KString sSecretB = Bob.DeriveSharedSecret(sPubAlice);
///   assert(sSecretA == sSecretB);  // always true
/// @endcode
///
/// The shared secret is typically not used directly as an encryption
/// key.  Instead it is fed into a key derivation function like HKDF
/// (see KHKDF) to produce one or more purpose-specific keys:
///
/// @code
///   // derive a 32-byte AES key and a 12-byte nonce from the shared secret
///   KString sAESKey = KHKDF::DeriveKey({}, sSecret, "aes-key", 32);
///   KString sNonce  = KHKDF::DeriveKey({}, sSecret, "nonce",   12);
/// @endcode
///
/// @par Usage in Web Push (RFC 8291)
/// KWebPush uses KECKey internally: the server generates an ephemeral
/// key pair for each push message, performs ECDH with the browser's
/// subscription public key (p256dh), and derives the content encryption
/// key via HKDF — all according to RFC 8291.
///
/// @par Key import examples
/// @code
///   // from PEM
///   KECKey FromPEM(sPrivatePEM);
///
///   // from raw bytes (e.g. stored in a database)
///   KECKey FromRaw;
///   FromRaw.CreateFromRaw(sRaw32Bytes, true);   // private key
///   FromRaw.CreateFromRaw(sRaw65Bytes, false);  // public key
///
///   // export
///   KString sPEM    = Key.GetPEM(true);           // private PEM
///   KString sPubPEM = Key.GetPEM(false);          // public PEM
///   KString sRawPub = Key.GetPublicKeyRaw();      // 65 bytes
/// @endcode
///
/// @par P-384 and P-521
/// @code
///   KECKey Key(KECKey::Curve::P384);              // generate
///   KECKey FromPEM(sPEM);                         // a PEM key brings its curve
///
///   KECKey FromRaw;
///   FromRaw.CreateFromRaw(sRaw48Bytes, true, KECKey::Curve::P384);
///   FromRaw.CreateFromRaw(sRaw66Bytes, true, KECKey::Curve::P521);
/// @endcode
///
/// @par JWK (JSON Web Key, RFC 7517 / RFC 7518)
/// @code
///   // a peer's key as it arrives from a browser (WebCrypto exportKey("jwk"))
///   KECKey Peer;
///   Peer.CreateFromJWK(jTheirKey);                // { "kty":"EC", "crv":"P-256", "x":.., "y":.. }
///
///   // the own public key with nothing but the key parameters, e.g. as the
///   // "epk" of an ECDH-ES exchange or as the "jwk" of a JWS header
///   KJSON jMine = Key.GetPublicJWK();
/// @endcode
///
/// @note Move-only type — copy construction/assignment is deleted
///       because the class owns an OpenSSL EVP_PKEY handle.
///
/// @see KECSign, KECVerify — ECDSA signatures using the same key type
/// @see KHKDF — key derivation from shared secrets
/// @see KWebPush — Web Push (uses ECDH + HKDF internally)

#include <dekaf2/core/strings/kstringview.h>
#include <dekaf2/core/strings/kstring.h>
#include <dekaf2/core/errors/kerror.h>
#include <dekaf2/data/json/kjson.h>
#include <type_traits>

struct evp_pkey_st;

DEKAF2_NAMESPACE_BEGIN

/// @addtogroup crypto_ec
/// @{

//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// Elliptic curve key class for the NIST curves P-256 (secp256r1),
/// P-384 (secp384r1) and P-521 (secp521r1).
///
/// Supports key generation, PEM and raw import/export, and ECDH shared
/// secret derivation.  All operations report errors through the
/// KErrorBase interface (HasError(), Error()).
///
/// P-256 provides ~128 bits of security and is the mandatory curve for
/// Web Push (RFC 8291), VAPID (RFC 8292), and many TLS cipher suites.
/// P-384 provides ~192 bits of security and is the curve of the CNSA 1.0 suite.
/// P-521 provides ~256 bits of security.
class DEKAF2_PUBLIC KECKey : public KErrorBase
//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{

//------
public:
//------

	/// the curves of a KECKey
	enum class Curve : uint8_t
	{
		P256, ///< NIST P-256 (secp256r1, prime256v1), signs with ES256
		P384, ///< NIST P-384 (secp384r1), signs with ES384
		P521  ///< NIST P-521 (secp521r1), signs with ES512
	};

	/// default ctor (empty key)
	KECKey() = default;

	/// generate a new P-256 key pair. Takes a bool only: a string literal or a
	/// const char* would convert to bool, too, and not reach the constructor
	/// for a PEM string.
	/// @param bGenerate if true, generates a new key pair immediately
	template<typename T, typename std::enable_if<std::is_same<T, bool>::value, int>::type = 0>
	explicit KECKey(T bGenerate)
	{
		if (bGenerate) Generate();
	}

	/// generate a new key pair on the given curve
	/// @param curve the curve of the key
	explicit KECKey(Curve curve)
	{
		Generate(curve);
	}

	/// construct from a PEM string
	/// @param sPEM the PEM-encoded private or public key
	/// @param sPassword optional password for encrypted PEM keys
	explicit KECKey(KStringView sPEM, KStringViewZ sPassword = KStringViewZ{})
	{
		CreateFromPEM(sPEM, sPassword);
	}

	/// copy construction not allowed (OpenSSL handle ownership)
	KECKey(const KECKey&) = delete;
	/// move construction
	KECKey(KECKey&& other) noexcept;
	/// dtor
	~KECKey() { clear(); }

	/// copy assignment not allowed
	KECKey& operator=(const KECKey&) = delete;
	/// move assignment
	KECKey& operator=(KECKey&& other) noexcept;

	/// generate a new key pair
	/// @param curve the curve of the key, defaults to P-256
	/// @return true on success
	bool Generate(Curve curve = Curve::P256);

	/// load a key from a PEM string. A key that is no EC key on one of the
	/// curves of Curve is refused.
	/// @param sPEM the PEM-encoded private or public key
	/// @param sPassword optional password for encrypted PEM keys
	/// @return true on success
	bool CreateFromPEM(KStringView sPEM, KStringViewZ sPassword = KStringViewZ{});

	/// load a key from raw bytes (P-256: private key 32 bytes, public key 65 bytes
	/// uncompressed, P-384: 48 and 97 bytes, P-521: 66 and 133 bytes)
	/// @param sRawKey the raw key bytes
	/// @param bIsPrivateKey true if the raw bytes represent a private key
	/// @param curve the curve of the key, defaults to P-256
	/// @return true on success
	bool CreateFromRaw(KStringView sRawKey, bool bIsPrivateKey = false, Curve curve = Curve::P256);

	/// load a key from a JWK (JSON Web Key, RFC 7518 section 6.2):
	/// { "kty":"EC", "crv":"P-256", "x":..., "y":... } is a public key, with
	/// the additional member "d" it is a private key. "crv" is "P-256",
	/// "P-384" or "P-521", and selects the curve. All other members
	/// ("kid", "alg", "use", ..) are ignored. A private key whose "d" does
	/// not belong to the point (x, y) is refused.
	/// @param jJWK the JWK object
	/// @return true on success
	bool CreateFromJWK(const KJSON& jJWK);

	/// test if key is set
	DEKAF2_NODISCARD
	bool empty() const { return !m_EVPPKey; }
	/// reset the key
	void clear();

	/// is this a private key?
	DEKAF2_NODISCARD
	bool IsPrivateKey() const { return m_bIsPrivateKey; }

	/// get the curve of the key
	/// @return the curve, Curve::P256 for an empty key
	DEKAF2_NODISCARD
	Curve GetCurve() const { return m_Curve; }

	/// get the JWS algorithm (RFC 7518) of a signature with this key
	/// @return "ES256" for a P-256 key, "ES384" for a P-384 key, "ES512" for a P-521 key
	DEKAF2_NODISCARD
	KStringView GetJWSAlgorithm() const;

	/// get the raw private key (32 bytes for P-256, 48 bytes for P-384, 66 bytes for P-521)
	/// @return raw private key bytes, empty on error
	DEKAF2_NODISCARD
	KString GetPrivateKeyRaw() const;

	/// get the raw uncompressed public key (65 bytes for P-256, 97 bytes for P-384,
	/// 133 bytes for P-521: 0x04 || x || y)
	/// @return raw public key bytes, empty on error
	DEKAF2_NODISCARD
	KString GetPublicKeyRaw() const;

	/// get the key as a PEM string
	/// @param bPrivateKey if true, exports the private key; otherwise the public key
	/// @return PEM string, empty on error
	DEKAF2_NODISCARD
	KString GetPEM(bool bPrivateKey = true) const;

	/// Export the public key as a JWK (JSON Web Key) with nothing but the key
	/// parameters: { "kty":"EC", "crv":"P-256", "x":..., "y":... }.
	/// This is the form for a key that is not (only) a signing key: the "epk"
	/// of an ECDH-ES key agreement (RFC 7518 section 4.6), the "jwk" of a JWS
	/// header, the input of a JWK thumbprint (RFC 7638), or a key exchanged
	/// with WebCrypto. The coordinates are base64url-encoded big-endian.
	/// @return the JWK object, or an empty KJSON if no key is set
	DEKAF2_NODISCARD
	KJSON GetPublicJWK() const;

	/// The JWK thumbprint of the public key (RFC 7638): the base64url-encoded
	/// SHA-256 of the canonical form of GetPublicJWK(). It identifies the key,
	/// and serves as a key id that changes with the key.
	/// @return the thumbprint, or an empty string if no key is set
	DEKAF2_NODISCARD
	KString GetJWKThumbprint() const;

	/// Export the public key as a JWK (JSON Web Key) suitable for a JWKS
	/// document: { "kty":"EC", "crv":"P-256", "x":..., "y":..., "kid":..., "alg":..., "use":"sig" }.
	/// The coordinates are base64url-encoded big-endian (JWK spec).
	/// @param sKid the key id to advertise (the JWT header "kid")
	/// @param sAlg the JWS algorithm, defaults to GetJWSAlgorithm()
	/// @return the JWK object, or an empty KJSON if no key is set
	DEKAF2_NODISCARD
	KJSON GetPublicJWK(KStringView sKid, KStringView sAlg = KStringView{}) const;

	/// Export the private key as a JWK (JSON Web Key): the key parameters of
	/// GetPublicJWK() plus the private scalar "d".
	/// @return the JWK object, or an empty KJSON if this is not a private key
	DEKAF2_NODISCARD
	KJSON GetPrivateJWK() const;

	/// perform ECDH key derivation with a peer's public key
	/// @param sPeerPublicRaw the peer's uncompressed public key on the curve of this key
	/// (65 bytes for P-256, 97 bytes for P-384, 133 bytes for P-521)
	/// @return the shared secret (32 bytes for P-256, 48 bytes for P-384, 66 bytes for P-521),
	/// empty on error
	DEKAF2_NODISCARD
	KString DeriveSharedSecret(KStringView sPeerPublicRaw) const;

	/// get the underlying OpenSSL key handle
	DEKAF2_NODISCARD
	evp_pkey_st* GetEVPPKey() const { return m_EVPPKey; }

//------
private:
//------

	// take the curve from a loaded key, and drop a key that has none of ours
	DEKAF2_PRIVATE
	bool SetCurveFromKey();

	evp_pkey_st* m_EVPPKey       { nullptr     };
	Curve        m_Curve         { Curve::P256 };
	bool         m_bIsPrivateKey { false       };

}; // KECKey

/// @}

DEKAF2_NAMESPACE_END
