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

#include <dekaf2/crypto/pqc/khybridkem.h>

#if DEKAF2_HAS_HYBRIDKEM

#include <dekaf2/crypto/kdf/khkdf.h>
#include <dekaf2/crypto/hash/kmessagedigest.h>
#include <dekaf2/core/strings/kstringutils.h>
#include <dekaf2/core/logging/klog.h>

DEKAF2_NAMESPACE_BEGIN

namespace {

// the size of a key, and of a shared secret, of X25519, and of a shared secret of ML-KEM
constexpr std::size_t s_iX25519Size { 32 };
constexpr std::size_t s_iSecretSize { 32 };

// what HKDF gives at most: 255 blocks of its digest (RFC 5869 section 2.3), here SHA-384
constexpr std::size_t s_iMaxLength  { 255 * 48 };

// starts the transcript of Encapsulate() and Decapsulate(), with a zero byte after it
constexpr KStringView s_sLabel { "KHybridKEM-v1" };

constexpr KStringView s_sPEMBegin { "-----BEGIN " };

//---------------------------------------------------------------------------
/// the transcript of an encapsulation: every public value of it
KString BuildTranscript(KMLKEM::ParameterSet Set,
                        KStringView          sMLKEMPublic,
                        KStringView          sX25519Public,
                        KStringView          sMLKEMCiphertext,
                        KStringView          sEphemeralPublic)
//---------------------------------------------------------------------------
{
	auto sName = KHybridKEM::GetName(Set);

	KString sTranscript;
	sTranscript.reserve(s_sLabel.size() + 1 + 5 * 4 + sName.size() + sMLKEMPublic.size()
	                    + sX25519Public.size() + sMLKEMCiphertext.size() + sEphemeralPublic.size());
	sTranscript.append(s_sLabel);
	sTranscript.push_back('\0');
	KHybridKEM::AppendField(sTranscript, sName);
	KHybridKEM::AppendField(sTranscript, sMLKEMPublic);
	KHybridKEM::AppendField(sTranscript, sX25519Public);
	KHybridKEM::AppendField(sTranscript, sMLKEMCiphertext);
	KHybridKEM::AppendField(sTranscript, sEphemeralPublic);

	return sTranscript;

} // BuildTranscript

} // end of anonymous namespace

//---------------------------------------------------------------------------
KStringViewZ KHybridKEM::GetName(ParameterSet Set)
//---------------------------------------------------------------------------
{
	switch (Set)
	{
		case KMLKEM::MLKEM512:
			return "X25519+ML-KEM-512";

		case KMLKEM::MLKEM1024:
			return "X25519+ML-KEM-1024";

		case KMLKEM::MLKEM768:
			break;
	}

	return "X25519+ML-KEM-768";

} // GetName

//---------------------------------------------------------------------------
std::size_t KHybridKEM::GetPublicKeySize(ParameterSet Set)
//---------------------------------------------------------------------------
{
	return KMLKEM::GetPublicKeySize(Set) + s_iX25519Size;

} // GetPublicKeySize

//---------------------------------------------------------------------------
std::size_t KHybridKEM::GetCiphertextSize(ParameterSet Set)
//---------------------------------------------------------------------------
{
	return KMLKEM::GetCiphertextSize(Set) + s_iX25519Size;

} // GetCiphertextSize

//---------------------------------------------------------------------------
void KHybridKEM::AppendField(KString& sTranscript, KStringView sField)
//---------------------------------------------------------------------------
{
	auto iSize = sField.size();

	for (int iShift = 24; iShift >= 0; iShift -= 8)
	{
		sTranscript.push_back(static_cast<char>((iSize >> iShift) & 0xff));
	}

	sTranscript.append(sField);

} // AppendField

//---------------------------------------------------------------------------
KString KHybridKEM::Combine(KStringView sMLKEMSecret,
                            KStringView sX25519Secret,
                            KStringView sTranscript,
                            KStringView sInfo,
                            std::size_t iLength)
//---------------------------------------------------------------------------
{
	if (sMLKEMSecret.size() != s_iSecretSize || sX25519Secret.size() != s_iSecretSize)
	{
		kDebug(1, "both shared secrets must be {} bytes, got {} of ML-KEM and {} of X25519",
		       s_iSecretSize, sMLKEMSecret.size(), sX25519Secret.size());
		return {};
	}

	if (!iLength || iLength > s_iMaxLength)
	{
		kDebug(1, "the size of the secret must be 1 to {} bytes, got {}", s_iMaxLength, iLength);
		return {};
	}

	// the secret of ML-KEM comes first, as in the hybrid groups of TLS 1.3
	KString sIKM;
	sIKM.reserve(2 * s_iSecretSize);
	sIKM += sMLKEMSecret;
	sIKM += sX25519Secret;

	auto sSecret = KHKDF::DeriveKey(KSHA384(sTranscript).Digest(), sIKM, sInfo, iLength, KHKDF::SHA384);

	kSafeZeroize(sIKM);

	return sSecret;

} // Combine

//---------------------------------------------------------------------------
void KHybridKEM::clear()
//---------------------------------------------------------------------------
{
	m_X25519.clear();
	m_MLKEM.clear();

} // clear

//---------------------------------------------------------------------------
bool KHybridKEM::Generate(ParameterSet Set)
//---------------------------------------------------------------------------
{
	clear();

	KX25519 X25519;

	if (!X25519.Generate())
	{
		return SetError(X25519.CopyLastError());
	}

	KMLKEM MLKEM;

	if (!MLKEM.Generate(Set))
	{
		return SetError(MLKEM.CopyLastError());
	}

	return Create(std::move(X25519), std::move(MLKEM));

} // Generate

//---------------------------------------------------------------------------
bool KHybridKEM::Create(KX25519 X25519, KMLKEM MLKEM)
//---------------------------------------------------------------------------
{
	clear();

	if (X25519.empty() || MLKEM.empty())
	{
		return SetError("a hybrid key needs an X25519 key and an ML-KEM key");
	}

	m_X25519 = std::move(X25519);
	m_MLKEM  = std::move(MLKEM);

	return true;

} // Create

//---------------------------------------------------------------------------
bool KHybridKEM::CreateFromPEM(KStringView sPEM, KStringViewZ sPassword)
//---------------------------------------------------------------------------
{
	clear();

	KX25519     X25519;
	KMLKEM      MLKEM;
	std::size_t iBlocks { 0 };

	for (auto iPos = sPEM.find(s_sPEMBegin); iPos != KStringView::npos; ++iBlocks)
	{
		auto iNext  = sPEM.find(s_sPEMBegin, iPos + s_sPEMBegin.size());
		auto sBlock = sPEM.substr(iPos, iNext == KStringView::npos ? KStringView::npos : iNext - iPos);
		iPos        = iNext;

		KMLKEM OneMLKEM;

		if (OneMLKEM.CreateFromPEM(sBlock, sPassword))
		{
			if (!MLKEM.empty())
			{
				return SetError("PEM has more than one ML-KEM key");
			}

			MLKEM = std::move(OneMLKEM);
			continue;
		}

		KX25519 OneX25519;

		if (OneX25519.CreateFromPEM(sBlock, sPassword))
		{
			if (!X25519.empty())
			{
				return SetError("PEM has more than one X25519 key");
			}

			X25519 = std::move(OneX25519);
			continue;
		}

		return SetError("PEM has a block that is neither an ML-KEM key nor an X25519 key");
	}

	if (iBlocks != 2)
	{
		return SetError(kFormat("PEM of a hybrid key has two blocks, got {}", iBlocks));
	}

	return Create(std::move(X25519), std::move(MLKEM));

} // CreateFromPEM

//---------------------------------------------------------------------------
bool KHybridKEM::CreateFromRaw(KStringView sRawPublicKey, ParameterSet Set)
//---------------------------------------------------------------------------
{
	clear();

	if (sRawPublicKey.size() != GetPublicKeySize(Set))
	{
		return SetError(kFormat("{} public key must be {} bytes, got {}", GetName(Set), GetPublicKeySize(Set), sRawPublicKey.size()));
	}

	auto iMLKEMSize = KMLKEM::GetPublicKeySize(Set);

	KMLKEM MLKEM;

	if (!MLKEM.CreateFromRaw(sRawPublicKey.substr(0, iMLKEMSize), Set))
	{
		return SetError(MLKEM.CopyLastError());
	}

	KX25519 X25519;

	if (!X25519.CreateFromRaw(sRawPublicKey.substr(iMLKEMSize), false))
	{
		return SetError(X25519.CopyLastError());
	}

	return Create(std::move(X25519), std::move(MLKEM));

} // CreateFromRaw

//---------------------------------------------------------------------------
KString KHybridKEM::GetPublicKeyRaw() const
//---------------------------------------------------------------------------
{
	if (empty())
	{
		return {};
	}

	auto sMLKEM  = m_MLKEM.GetPublicKeyRaw();
	auto sX25519 = m_X25519.GetPublicKeyRaw();

	if (sMLKEM.empty() || sX25519.size() != s_iX25519Size)
	{
		return {};
	}

	sMLKEM += sX25519;

	return sMLKEM;

} // GetPublicKeyRaw

//---------------------------------------------------------------------------
KString KHybridKEM::GetPEM(bool bPrivateKey) const
//---------------------------------------------------------------------------
{
	if (empty())
	{
		return {};
	}

	// both blocks of the same kind: without both private keys both are public
	bPrivateKey = bPrivateKey && IsPrivateKey();

	auto sMLKEM  = m_MLKEM.GetPEM(bPrivateKey);
	auto sX25519 = m_X25519.GetPEM(bPrivateKey);

	if (sMLKEM.empty() || sX25519.empty())
	{
		return {};
	}

	sMLKEM += sX25519;

	return sMLKEM;

} // GetPEM

//---------------------------------------------------------------------------
KHybridKEM::Encapsulation KHybridKEM::Encapsulate(KStringView sInfo, std::size_t iLength) const
//---------------------------------------------------------------------------
{
	Encapsulation Result;

	if (empty())
	{
		kDebug(1, "hybrid encapsulation requires a key");
		return Result;
	}

	auto sMLKEMPublic  = m_MLKEM.GetPublicKeyRaw();
	auto sX25519Public = m_X25519.GetPublicKeyRaw();

	// the X25519 part: a key pair for this encapsulation alone
	KX25519 Ephemeral(true);
	auto sEphemeralPublic = Ephemeral.GetPublicKeyRaw();
	// empty for a public key of small order
	auto sX25519Secret    = Ephemeral.DeriveSharedSecret(sX25519Public);

	auto MLKEM = m_MLKEM.Encapsulate();

	if (sMLKEMPublic.empty()
	 || sEphemeralPublic.size()    != s_iX25519Size
	 || sX25519Secret.size()       != s_iSecretSize
	 || MLKEM.sSharedSecret.size() != s_iSecretSize)
	{
		kDebug(1, "hybrid encapsulation failed in the {} part",
		       MLKEM.sSharedSecret.size() != s_iSecretSize ? "ML-KEM" : "X25519");
		kSafeZeroize(sX25519Secret);
		kSafeZeroize(MLKEM.sSharedSecret);
		return Result;
	}

	auto sSecret = Combine(MLKEM.sSharedSecret,
	                       sX25519Secret,
	                       BuildTranscript(GetParameterSet(), sMLKEMPublic, sX25519Public, MLKEM.sCiphertext, sEphemeralPublic),
	                       sInfo,
	                       iLength);

	kSafeZeroize(sX25519Secret);
	kSafeZeroize(MLKEM.sSharedSecret);

	if (sSecret.empty())
	{
		return Result;
	}

	Result.sCiphertext    = std::move(MLKEM.sCiphertext);
	Result.sCiphertext   += sEphemeralPublic;
	Result.sSharedSecret  = std::move(sSecret);

	return Result;

} // Encapsulate

//---------------------------------------------------------------------------
KString KHybridKEM::Decapsulate(KStringView sCiphertext, KStringView sInfo, std::size_t iLength) const
//---------------------------------------------------------------------------
{
	if (empty() || !IsPrivateKey())
	{
		kDebug(1, "hybrid decapsulation requires a private key");
		return {};
	}

	auto Set = GetParameterSet();

	if (sCiphertext.size() != GetCiphertextSize(Set))
	{
		kDebug(1, "{} ciphertext must be {} bytes, got {}", GetName(Set), GetCiphertextSize(Set), sCiphertext.size());
		return {};
	}

	auto iMLKEMSize       = KMLKEM::GetCiphertextSize(Set);
	auto sMLKEMCiphertext = sCiphertext.substr(0, iMLKEMSize);
	auto sEphemeralPublic = sCiphertext.substr(iMLKEMSize);

	auto sMLKEMPublic     = m_MLKEM.GetPublicKeyRaw();
	auto sX25519Public    = m_X25519.GetPublicKeyRaw();

	// empty for an ephemeral key of small order
	auto sX25519Secret    = m_X25519.DeriveSharedSecret(sEphemeralPublic);
	auto sMLKEMSecret     = m_MLKEM.Decapsulate(sMLKEMCiphertext);

	KString sSecret;

	if (!sMLKEMPublic.empty()
	 && sX25519Public.size() == s_iX25519Size
	 && sX25519Secret.size() == s_iSecretSize
	 && sMLKEMSecret.size()  == s_iSecretSize)
	{
		sSecret = Combine(sMLKEMSecret,
		                  sX25519Secret,
		                  BuildTranscript(Set, sMLKEMPublic, sX25519Public, sMLKEMCiphertext, sEphemeralPublic),
		                  sInfo,
		                  iLength);
	}
	else
	{
		kDebug(1, "hybrid decapsulation failed in the {} part",
		       sMLKEMSecret.size() != s_iSecretSize ? "ML-KEM" : "X25519");
	}

	kSafeZeroize(sX25519Secret);
	kSafeZeroize(sMLKEMSecret);

	return sSecret;

} // Decapsulate

DEKAF2_NAMESPACE_END

#endif // DEKAF2_HAS_HYBRIDKEM
