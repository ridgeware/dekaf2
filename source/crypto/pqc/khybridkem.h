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

/// @file khybridkem.h
/// @brief Hybrid key encapsulation with X25519 and ML-KEM
///
/// KHybridKEM is one key encapsulation mechanism made of two: X25519
/// (KX25519) and ML-KEM (KMLKEM, FIPS 203). The shared secret is derived
/// from the secrets of both, so that it holds as long as one of the two
/// schemes holds: X25519 against a failure of the lattice problem under
/// ML-KEM, ML-KEM against a quantum computer.
///
/// It has the interface of a KEM, as KMLKEM has: one side has a key pair
/// and publishes the public key, the other side encapsulates against it.
///
/// @code
///   Alice                                    Bob
///   ─────                                    ───
///   KHybridKEM Alice(KMLKEM::MLKEM1024);
///   KString sPublic = Alice.GetPublicKeyRaw();
///                         ── sPublic ──▶
///                                            KHybridKEM Peer;
///                                            Peer.CreateFromRaw(sPublic, KMLKEM::MLKEM1024);
///                                            auto Result = Peer.Encapsulate("my-protocol key v1");
///                       ◀── Result.sCiphertext ──
///   KString sSecret = Alice.Decapsulate(sCiphertext, "my-protocol key v1");
///   // sSecret == Result.sSharedSecret, 32 bytes, ready to use as a key
/// @endcode
///
/// @par The combiner
/// Combine() is the one place that says how the two secrets become one:
///
/// @code
///   salt   = SHA-384(transcript)
///   IKM    = secret of ML-KEM (32 bytes) || secret of X25519 (32 bytes)
///   secret = HKDF-SHA-384(salt, IKM, info, length)
/// @endcode
///
/// The secret of ML-KEM comes first, as in the hybrid groups of TLS 1.3
/// (X25519MLKEM768). The transcript holds every public value of the
/// exchange, so that both sides only get the same secret if they saw the
/// same keys and ciphertexts. A protocol with an exchange of its own (two
/// ephemeral keys, a handshake with nonces and identities) calls Combine()
/// with its own transcript, and Encapsulate() / Decapsulate() call it with
/// the transcript below. HKDF with SHA-384 is in WebCrypto, so that a
/// browser can do the same computation.
///
/// @par Formats
/// All sizes in bytes, for ML-KEM-1024 / ML-KEM-768:
/// | Value      | Layout                                       | Size        |
/// |------------|----------------------------------------------|-------------|
/// | Public key | public key of ML-KEM \|\| public key of X25519 | 1600 / 1216 |
/// | Ciphertext | ciphertext of ML-KEM \|\| ephemeral public key of X25519 | 1600 / 1120 |
///
/// The transcript of Encapsulate() and Decapsulate() is the label
/// "KHybridKEM-v1", a zero byte, and five fields, each with its size in
/// front (32 bits, most significant byte first, see AppendField()):
/// the name of the KEM (GetName(), e.g. "X25519+ML-KEM-1024"), the public
/// key of ML-KEM, the public key of X25519, the ciphertext of ML-KEM, and
/// the ephemeral public key of X25519.
///
/// @par The private key
/// GetPEM() gives the two keys as two PEM blocks in one string, and
/// CreateFromPEM() reads them again, in any order.
///
/// @note Requires OpenSSL >= 3.5 (for ML-KEM).
/// @note Move-only type — copy construction/assignment is deleted.
///
/// @see KMLKEM, KX25519 — the two parts
/// @see KHKDF — the key derivation of the combiner

#include <dekaf2/crypto/ec/kx25519.h>
#include <dekaf2/crypto/pqc/kmlkem.h>
#include <dekaf2/core/strings/kstringview.h>
#include <dekaf2/core/strings/kstring.h>
#include <dekaf2/core/errors/kerror.h>

#if DEKAF2_HAS_MLKEM && DEKAF2_HAS_X25519
#define DEKAF2_HAS_HYBRIDKEM 1
#endif

#if DEKAF2_HAS_HYBRIDKEM

DEKAF2_NAMESPACE_BEGIN

/// @addtogroup crypto_pqc
/// @{

//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// Hybrid key encapsulation with X25519 and ML-KEM.
///
/// Supports key generation, composition of existing keys, PEM import/export,
/// raw import/export of the public key, encapsulation and decapsulation.
/// All operations report errors through the KErrorBase interface
/// (HasError(), Error()).
class DEKAF2_PUBLIC KHybridKEM : public KErrorBase
//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{

//------
public:
//------

	/// the parameter sets of ML-KEM
	using ParameterSet = KMLKEM::ParameterSet;

	/// what Encapsulate() returns
	struct Encapsulation
	{
		/// the ciphertext to send to the owner of the private key
		KString sCiphertext;
		/// the shared secret, empty on error
		KString sSharedSecret;
	};

	/// default ctor (empty key)
	KHybridKEM() = default;

	/// generate a new key pair of X25519 and ML-KEM
	/// @param Set the parameter set of ML-KEM
	explicit KHybridKEM(ParameterSet Set)
	{
		Generate(Set);
	}

	/// construct from a PEM string with the two keys
	/// @param sPEM the PEM-encoded private or public keys, as GetPEM() writes them
	/// @param sPassword optional password for encrypted PEM keys
	explicit KHybridKEM(KStringView sPEM, KStringViewZ sPassword = KStringViewZ{})
	{
		CreateFromPEM(sPEM, sPassword);
	}

	/// construct from two existing keys, see Create()
	KHybridKEM(KX25519 X25519, KMLKEM MLKEM)
	{
		Create(std::move(X25519), std::move(MLKEM));
	}

	/// copy construction not allowed (the keys are move-only)
	KHybridKEM(const KHybridKEM&) = delete;
	/// move construction
	KHybridKEM(KHybridKEM&&) = default;
	/// copy assignment not allowed
	KHybridKEM& operator=(const KHybridKEM&) = delete;
	/// move assignment
	KHybridKEM& operator=(KHybridKEM&&) = default;

	/// generate a new key pair of X25519 and ML-KEM
	/// @param Set the parameter set of ML-KEM
	/// @return true on success
	bool Generate(ParameterSet Set = KMLKEM::MLKEM1024);

	/// Take two existing keys, e.g. an X25519 key that is in use already and
	/// an ML-KEM key that was added to it. Two private keys make a private
	/// key; if one of them is a public key, the result is a public key.
	/// @return true if both keys are set
	bool Create(KX25519 X25519, KMLKEM MLKEM);

	/// load the two keys from a PEM string, the parameter set is the one of
	/// the ML-KEM key
	/// @param sPEM two PEM blocks, one with an ML-KEM key and one with an X25519 key
	/// @param sPassword optional password for encrypted PEM keys
	/// @return true on success
	bool CreateFromPEM(KStringView sPEM, KStringViewZ sPassword = KStringViewZ{});

	/// load a public key from raw bytes
	/// @param sRawPublicKey the raw public key, GetPublicKeySize(Set) bytes
	/// @param Set the parameter set of ML-KEM
	/// @return true on success
	bool CreateFromRaw(KStringView sRawPublicKey, ParameterSet Set = KMLKEM::MLKEM1024);

	/// test if key is set
	DEKAF2_NODISCARD
	bool empty() const { return m_X25519.empty() || m_MLKEM.empty(); }
	/// reset the key
	void clear();

	/// is this a private key?
	DEKAF2_NODISCARD
	bool IsPrivateKey() const { return m_X25519.IsPrivateKey() && m_MLKEM.IsPrivateKey(); }

	/// @return the parameter set of the ML-KEM key, MLKEM768 for an empty key
	DEKAF2_NODISCARD
	ParameterSet GetParameterSet() const { return m_MLKEM.GetParameterSet(); }

	/// @return the X25519 key
	DEKAF2_NODISCARD
	const KX25519& GetX25519() const { return m_X25519; }

	/// @return the ML-KEM key
	DEKAF2_NODISCARD
	const KMLKEM& GetMLKEM() const { return m_MLKEM; }

	/// get the raw public key: the public key of ML-KEM, then the public key of X25519
	/// @return raw public key bytes, empty on error
	DEKAF2_NODISCARD
	KString GetPublicKeyRaw() const;

	/// get the two keys as PEM blocks in one string, the ML-KEM key first
	/// @param bPrivateKey if true, exports the private keys; otherwise the public keys
	/// @return PEM string, empty on error
	DEKAF2_NODISCARD
	KString GetPEM(bool bPrivateKey = true) const;

	/// Create a shared secret and its ciphertext for the owner of the private
	/// key. Needs the public key only.
	/// @param sInfo names the purpose of the secret, both sides have to give
	/// the same. Different values give independent secrets.
	/// @param iLength size of the shared secret in bytes
	/// @return ciphertext and shared secret, both empty on error
	DEKAF2_NODISCARD
	Encapsulation Encapsulate(KStringView sInfo = KStringView{}, std::size_t iLength = 32) const;

	/// Get the shared secret from a ciphertext, needs the private key.
	///
	/// A ciphertext of the right size that was changed, or made for another
	/// key, is no error: it gives a secret that differs from the one of the
	/// sender. The two sides notice when they use the keys derived from it.
	/// @param sCiphertext the ciphertext, GetCiphertextSize(Set) bytes
	/// @param sInfo the purpose of the secret, as the sender gave it
	/// @param iLength size of the shared secret in bytes
	/// @return the shared secret, empty on error
	DEKAF2_NODISCARD
	KString Decapsulate(KStringView sCiphertext, KStringView sInfo = KStringView{}, std::size_t iLength = 32) const;

	/// The combiner: derives one secret from the shared secrets of an ML-KEM
	/// encapsulation and of an X25519 exchange, see the description of the
	/// file. For protocols with an exchange of their own.
	///
	/// An empty secret is refused, and so is one of another size than 32
	/// bytes: KX25519 and KMLKEM return an empty string on error, and a
	/// derivation that took it would stand on one scheme alone.
	/// @param sMLKEMSecret the shared secret of ML-KEM, 32 bytes
	/// @param sX25519Secret the shared secret of X25519, 32 bytes
	/// @param sTranscript every public value of the exchange: the public
	/// keys, the ciphertext, and what else both sides have to agree on.
	/// Build it with AppendField(), so that its parts cannot run into each
	/// other.
	/// @param sInfo names the purpose of the secret. Different values give
	/// independent secrets of the same exchange, e.g. one key per direction.
	/// @param iLength size of the secret in bytes, up to 255 * 48
	/// @return the secret, empty on error
	DEKAF2_NODISCARD
	static KString Combine(KStringView sMLKEMSecret,
	                       KStringView sX25519Secret,
	                       KStringView sTranscript,
	                       KStringView sInfo,
	                       std::size_t iLength = 32);

	/// appends a field to a transcript, with its size in front (32 bits,
	/// most significant byte first)
	static void AppendField(KString& sTranscript, KStringView sField);

	/// @return the name of the hybrid with a parameter set, e.g. "X25519+ML-KEM-1024"
	DEKAF2_NODISCARD
	static KStringViewZ GetName(ParameterSet Set);

	/// @return the size of a raw public key in bytes
	DEKAF2_NODISCARD
	static std::size_t GetPublicKeySize(ParameterSet Set);

	/// @return the size of a ciphertext in bytes
	DEKAF2_NODISCARD
	static std::size_t GetCiphertextSize(ParameterSet Set);

//------
private:
//------

	KX25519 m_X25519;
	KMLKEM  m_MLKEM;

}; // KHybridKEM

/// @}

DEKAF2_NAMESPACE_END

#endif // DEKAF2_HAS_HYBRIDKEM
