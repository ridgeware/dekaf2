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

/// @file kmlkem.h
/// @brief ML-KEM key encapsulation (FIPS 203)
///
/// KMLKEM provides key generation, import/export, encapsulation and
/// decapsulation with ML-KEM, the key encapsulation mechanism that NIST
/// standardized as FIPS 203 (it was submitted as CRYSTALS-Kyber). Its
/// security rests on the module learning with errors problem, for which
/// no efficient quantum algorithm is known.
///
/// @par Key encapsulation
/// A KEM transports a shared secret with a public key. Unlike with a
/// Diffie-Hellman exchange the two sides do different things: one side
/// generates a key pair and publishes the public key, the other side
/// encapsulates against that key, which gives a ciphertext and the shared
/// secret. The owner of the private key gets the same secret from the
/// ciphertext.
///
/// @code
///   Alice                                    Bob
///   ─────                                    ───
///   KMLKEM Alice(KMLKEM::MLKEM1024);
///   KString sPublic = Alice.GetPublicKeyRaw();
///                         ── sPublic ──▶
///                                            KMLKEM Peer;
///                                            Peer.CreateFromRaw(sPublic, KMLKEM::MLKEM1024);
///                                            auto Result = Peer.Encapsulate();
///                       ◀── Result.sCiphertext ──
///   KString sSecret = Alice.Decapsulate(sCiphertext);
///   // sSecret == Result.sSharedSecret
/// @endcode
///
/// The shared secret should be fed into a KDF (e.g. KHKDF) to derive
/// purpose-specific keys. In a hybrid key exchange it is one input of the
/// KDF next to the secret of a classical exchange such as KX25519, so that
/// the derived keys hold as long as one of the two schemes holds.
///
/// @par Parameter sets
/// | Parameter set | Security category | Public key | Ciphertext | Shared secret |
/// |---------------|-------------------|------------|------------|---------------|
/// | ML-KEM-512    | 1 (as AES-128)    |  800 bytes |  768 bytes | 32 bytes      |
/// | ML-KEM-768    | 3 (as AES-192)    | 1184 bytes | 1088 bytes | 32 bytes      |
/// | ML-KEM-1024   | 5 (as AES-256)    | 1568 bytes | 1568 bytes | 32 bytes      |
///
/// @note Requires OpenSSL >= 3.5.
/// @note Move-only type — copy construction/assignment is deleted.
///
/// @see KX25519 — the classical key exchange for a hybrid with ML-KEM
/// @see KHKDF — key derivation from shared secrets

#include <dekaf2/core/strings/kstringview.h>
#include <dekaf2/core/strings/kstring.h>
#include <dekaf2/core/errors/kerror.h>

#include <openssl/opensslv.h>
#include <openssl/opensslconf.h>

// ML-KEM came with OpenSSL 3.5, and a build of the library can leave it out
#if OPENSSL_VERSION_NUMBER >= 0x30500000L \
 && !defined(LIBRESSL_VERSION_NUMBER) \
 && !defined(OPENSSL_NO_ML_KEM)
#define DEKAF2_HAS_MLKEM 1
#endif

#if DEKAF2_HAS_MLKEM

struct evp_pkey_st;

DEKAF2_NAMESPACE_BEGIN

/// @addtogroup crypto_pqc
/// @{

//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// ML-KEM key class (FIPS 203).
///
/// Supports key generation, PEM import/export, raw import/export of the
/// public key, encapsulation and decapsulation. All operations report
/// errors through the KErrorBase interface (HasError(), Error()).
class DEKAF2_PUBLIC KMLKEM : public KErrorBase
//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{

//------
public:
//------

	/// the parameter sets of FIPS 203
	enum ParameterSet : uint8_t
	{
		MLKEM512,
		MLKEM768,
		MLKEM1024
	};

	/// what Encapsulate() returns
	struct Encapsulation
	{
		/// the ciphertext to send to the owner of the private key
		KString sCiphertext;
		/// the shared secret (32 bytes), empty on error
		KString sSharedSecret;
	};

	/// default ctor (empty key)
	KMLKEM() = default;

	/// generate a new ML-KEM key pair
	/// @param Set the parameter set
	explicit KMLKEM(ParameterSet Set)
	{
		Generate(Set);
	}

	/// construct from a PEM string
	/// @param sPEM the PEM-encoded private or public key
	/// @param sPassword optional password for encrypted PEM keys
	explicit KMLKEM(KStringView sPEM, KStringViewZ sPassword = KStringViewZ{})
	{
		CreateFromPEM(sPEM, sPassword);
	}

	/// copy construction not allowed (OpenSSL handle ownership)
	KMLKEM(const KMLKEM&) = delete;
	/// move construction
	KMLKEM(KMLKEM&& other) noexcept;
	/// dtor
	~KMLKEM() { clear(); }

	/// copy assignment not allowed
	KMLKEM& operator=(const KMLKEM&) = delete;
	/// move assignment
	KMLKEM& operator=(KMLKEM&& other) noexcept;

	/// generate a new ML-KEM key pair
	/// @param Set the parameter set
	/// @return true on success
	bool Generate(ParameterSet Set);

	/// load a key from a PEM string, the parameter set is the one of the key
	/// @param sPEM the PEM-encoded private or public key
	/// @param sPassword optional password for encrypted PEM keys
	/// @return true on success
	bool CreateFromPEM(KStringView sPEM, KStringViewZ sPassword = KStringViewZ{});

	/// load a public key from raw bytes (the encapsulation key of FIPS 203)
	/// @param sRawPublicKey the raw public key, GetPublicKeySize(Set) bytes
	/// @param Set the parameter set of the key
	/// @return true on success
	bool CreateFromRaw(KStringView sRawPublicKey, ParameterSet Set);

	/// test if key is set
	DEKAF2_NODISCARD
	bool empty() const { return !m_EVPPKey; }
	/// reset the key
	void clear();

	/// is this a private key?
	DEKAF2_NODISCARD
	bool IsPrivateKey() const { return m_bIsPrivateKey; }

	/// @return the parameter set of the key, MLKEM768 for an empty key
	DEKAF2_NODISCARD
	ParameterSet GetParameterSet() const { return m_Set; }

	/// get the raw public key (the encapsulation key of FIPS 203)
	/// @return raw public key bytes, empty on error
	DEKAF2_NODISCARD
	KString GetPublicKeyRaw() const;

	/// get the key as a PEM string
	/// @param bPrivateKey if true, exports the private key; otherwise the public key
	/// @return PEM string, empty on error
	DEKAF2_NODISCARD
	KString GetPEM(bool bPrivateKey = true) const;

	/// Create a shared secret and its ciphertext for the owner of the private
	/// key. Needs the public key only.
	/// @return ciphertext and shared secret, both empty on error
	DEKAF2_NODISCARD
	Encapsulation Encapsulate() const;

	/// Get the shared secret from a ciphertext, needs the private key.
	///
	/// A ciphertext of the right size that was changed, or made for another
	/// key, is no error: by the design of ML-KEM it gives a secret that
	/// differs from the one of the sender. The two sides notice when they
	/// use the keys derived from it.
	/// @param sCiphertext the ciphertext, GetCiphertextSize(Set) bytes
	/// @return the shared secret (32 bytes), empty on error
	DEKAF2_NODISCARD
	KString Decapsulate(KStringView sCiphertext) const;

	/// @return the name of a parameter set, e.g. "ML-KEM-1024"
	DEKAF2_NODISCARD
	static KStringViewZ GetName(ParameterSet Set);

	/// @return the size of a raw public key in bytes
	DEKAF2_NODISCARD
	static std::size_t GetPublicKeySize(ParameterSet Set);

	/// @return the size of a ciphertext in bytes
	DEKAF2_NODISCARD
	static std::size_t GetCiphertextSize(ParameterSet Set);

	/// get the underlying OpenSSL key handle
	DEKAF2_NODISCARD
	evp_pkey_st* GetEVPPKey() const { return m_EVPPKey; }

//------
private:
//------

	/// takes the parameter set from m_EVPPKey, and drops a key that is no ML-KEM key
	bool SetParameterSetFromKey();

	evp_pkey_st* m_EVPPKey       { nullptr  };
	ParameterSet m_Set           { MLKEM768 };
	bool         m_bIsPrivateKey { false    };

}; // KMLKEM

/// @}

DEKAF2_NAMESPACE_END

#endif // DEKAF2_HAS_MLKEM
