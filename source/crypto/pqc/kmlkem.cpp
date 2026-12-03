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

#include <dekaf2/crypto/pqc/kmlkem.h>

#if DEKAF2_HAS_MLKEM

#include <dekaf2/core/logging/klog.h>
#include <dekaf2/core/types/bits/kunique_deleter.h>
#include <dekaf2/crypto/hash/bits/kdigest.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/err.h>
#include <array>

DEKAF2_NAMESPACE_BEGIN

namespace {

// all values of KMLKEM::ParameterSet
constexpr std::array<KMLKEM::ParameterSet, 3> AllSets {{ KMLKEM::MLKEM512, KMLKEM::MLKEM768, KMLKEM::MLKEM1024 }};

//---------------------------------------------------------------------------
struct SetInfo
//---------------------------------------------------------------------------
{
	KStringViewZ sName;           // the name OpenSSL and FIPS 203 have for the parameter set
	std::size_t  iPublicKeySize;  // bytes of the encapsulation key
	std::size_t  iCiphertextSize; // bytes of a ciphertext

}; // SetInfo

//---------------------------------------------------------------------------
SetInfo GetSetInfo(KMLKEM::ParameterSet Set)
//---------------------------------------------------------------------------
{
	switch (Set)
	{
		case KMLKEM::MLKEM512:
			return { "ML-KEM-512", 800, 768 };

		case KMLKEM::MLKEM1024:
			return { "ML-KEM-1024", 1568, 1568 };

		case KMLKEM::MLKEM768:
			break;
	}

	return { "ML-KEM-768", 1184, 1088 };

} // GetSetInfo

} // end of anonymous namespace

//---------------------------------------------------------------------------
KMLKEM::KMLKEM(KMLKEM&& other) noexcept
//---------------------------------------------------------------------------
: m_EVPPKey(other.m_EVPPKey)
, m_Set(other.m_Set)
, m_bIsPrivateKey(other.m_bIsPrivateKey)
{
	other.m_EVPPKey       = nullptr;
	other.m_Set           = MLKEM768;
	other.m_bIsPrivateKey = false;
}

//---------------------------------------------------------------------------
KMLKEM& KMLKEM::operator=(KMLKEM&& other) noexcept
//---------------------------------------------------------------------------
{
	if (this != &other)
	{
		clear();
		m_EVPPKey             = other.m_EVPPKey;
		m_Set                 = other.m_Set;
		m_bIsPrivateKey       = other.m_bIsPrivateKey;
		other.m_EVPPKey       = nullptr;
		other.m_Set           = MLKEM768;
		other.m_bIsPrivateKey = false;
	}
	return *this;
}

//---------------------------------------------------------------------------
void KMLKEM::clear()
//---------------------------------------------------------------------------
{
	if (m_EVPPKey)
	{
		::EVP_PKEY_free(m_EVPPKey);
		m_EVPPKey = nullptr;
	}

	m_Set           = MLKEM768;
	m_bIsPrivateKey = false;

} // clear

//---------------------------------------------------------------------------
KStringViewZ KMLKEM::GetName(ParameterSet Set)
//---------------------------------------------------------------------------
{
	return GetSetInfo(Set).sName;

} // GetName

//---------------------------------------------------------------------------
std::size_t KMLKEM::GetPublicKeySize(ParameterSet Set)
//---------------------------------------------------------------------------
{
	return GetSetInfo(Set).iPublicKeySize;

} // GetPublicKeySize

//---------------------------------------------------------------------------
std::size_t KMLKEM::GetCiphertextSize(ParameterSet Set)
//---------------------------------------------------------------------------
{
	return GetSetInfo(Set).iCiphertextSize;

} // GetCiphertextSize

//---------------------------------------------------------------------------
bool KMLKEM::SetParameterSetFromKey()
//---------------------------------------------------------------------------
{
	for (auto Candidate : AllSets)
	{
		if (::EVP_PKEY_is_a(m_EVPPKey, GetSetInfo(Candidate).sName.c_str()) == 1)
		{
			m_Set = Candidate;
			return true;
		}
	}

	clear();

	return SetError("key is no ML-KEM key");

} // SetParameterSetFromKey

//---------------------------------------------------------------------------
bool KMLKEM::Generate(ParameterSet Set)
//---------------------------------------------------------------------------
{
	clear();

	auto Info = GetSetInfo(Set);

	m_EVPPKey = ::EVP_PKEY_Q_keygen(nullptr, nullptr, Info.sName.c_str());

	if (!m_EVPPKey)
	{
		return SetError(KDigest::GetOpenSSLError(kFormat("{} keygen failed", Info.sName)));
	}

	m_Set           = Set;
	m_bIsPrivateKey = true;

	kDebug(2, "generated new {} key pair", Info.sName);

	return true;

} // Generate

//---------------------------------------------------------------------------
bool KMLKEM::CreateFromPEM(KStringView sPEM, KStringViewZ sPassword)
//---------------------------------------------------------------------------
{
	clear();

	KUniquePtr<BIO, ::BIO_free_all> bio(::BIO_new_mem_buf(sPEM.data(), static_cast<int>(sPEM.size())));

	if (!bio)
	{
		return SetError(KDigest::GetOpenSSLError("cannot create BIO for PEM"));
	}

	// try private key first
	m_EVPPKey = ::PEM_read_bio_PrivateKey(bio.get(), nullptr, nullptr,
	                                     sPassword.empty() ? nullptr : const_cast<char*>(sPassword.c_str()));

	if (m_EVPPKey)
	{
		if (!SetParameterSetFromKey())
		{
			return false;
		}

		m_bIsPrivateKey = true;
		return true;
	}

	// try public key
	BIO_reset(bio.get());

	m_EVPPKey = ::PEM_read_bio_PUBKEY(bio.get(), nullptr, nullptr, nullptr);

	if (m_EVPPKey)
	{
		return SetParameterSetFromKey();
	}

	return SetError(KDigest::GetOpenSSLError("cannot read PEM key"));

} // CreateFromPEM

//---------------------------------------------------------------------------
bool KMLKEM::CreateFromRaw(KStringView sRawPublicKey, ParameterSet Set)
//---------------------------------------------------------------------------
{
	clear();

	auto Info = GetSetInfo(Set);

	if (sRawPublicKey.size() != Info.iPublicKeySize)
	{
		return SetError(kFormat("{} public key must be {} bytes, got {}", Info.sName, Info.iPublicKeySize, sRawPublicKey.size()));
	}

	m_EVPPKey = ::EVP_PKEY_new_raw_public_key_ex(nullptr, Info.sName.c_str(), nullptr,
	                                            reinterpret_cast<const unsigned char*>(sRawPublicKey.data()),
	                                            sRawPublicKey.size());

	if (!m_EVPPKey)
	{
		return SetError(KDigest::GetOpenSSLError(kFormat("cannot create {} key from raw data", Info.sName)));
	}

	m_Set = Set;

	return true;

} // CreateFromRaw

//---------------------------------------------------------------------------
KString KMLKEM::GetPublicKeyRaw() const
//---------------------------------------------------------------------------
{
	if (!m_EVPPKey)
	{
		return {};
	}

	KString     sKey(GetSetInfo(m_Set).iPublicKeySize, '\0');
	std::size_t iLen = sKey.size();

	if (::EVP_PKEY_get_raw_public_key(m_EVPPKey, reinterpret_cast<unsigned char*>(sKey.data()), &iLen) != 1)
	{
		kDebug(1, "cannot extract ML-KEM public key: {}", KDigest::GetOpenSSLError());
		return {};
	}

	sKey.resize(iLen);

	return sKey;

} // GetPublicKeyRaw

//---------------------------------------------------------------------------
KString KMLKEM::GetPEM(bool bPrivateKey) const
//---------------------------------------------------------------------------
{
	if (!m_EVPPKey)
	{
		return {};
	}

	KUniquePtr<BIO, ::BIO_free_all> bio(::BIO_new(::BIO_s_mem()));

	if (!bio)
	{
		return {};
	}

	int iResult;

	if (bPrivateKey && m_bIsPrivateKey)
	{
		iResult = ::PEM_write_bio_PrivateKey(bio.get(), m_EVPPKey, nullptr, nullptr, 0, nullptr, nullptr);
	}
	else
	{
		iResult = ::PEM_write_bio_PUBKEY(bio.get(), m_EVPPKey);
	}

	if (iResult != 1)
	{
		kDebug(1, "cannot write PEM: {}", KDigest::GetOpenSSLError());
		return {};
	}

	char* pPEM = nullptr;
	long  iLen = BIO_get_mem_data(bio.get(), &pPEM);

	return KString(pPEM, static_cast<std::size_t>(iLen));

} // GetPEM

//---------------------------------------------------------------------------
KMLKEM::Encapsulation KMLKEM::Encapsulate() const
//---------------------------------------------------------------------------
{
	Encapsulation Result;

	if (!m_EVPPKey)
	{
		kDebug(1, "ML-KEM encapsulation requires a key");
		return Result;
	}

	KUniquePtr<EVP_PKEY_CTX, ::EVP_PKEY_CTX_free> ctx(::EVP_PKEY_CTX_new_from_pkey(nullptr, m_EVPPKey, nullptr));

	if (!ctx || ::EVP_PKEY_encapsulate_init(ctx.get(), nullptr) <= 0)
	{
		kDebug(1, "ML-KEM encapsulate_init failed: {}", KDigest::GetOpenSSLError());
		return Result;
	}

	std::size_t iCiphertextLen = 0;
	std::size_t iSecretLen     = 0;

	if (::EVP_PKEY_encapsulate(ctx.get(), nullptr, &iCiphertextLen, nullptr, &iSecretLen) <= 0)
	{
		kDebug(1, "ML-KEM encapsulate (size) failed: {}", KDigest::GetOpenSSLError());
		return Result;
	}

	KString sCiphertext(iCiphertextLen, '\0');
	KString sSecret(iSecretLen, '\0');

	if (::EVP_PKEY_encapsulate(ctx.get(),
	                           reinterpret_cast<unsigned char*>(sCiphertext.data()), &iCiphertextLen,
	                           reinterpret_cast<unsigned char*>(sSecret.data()), &iSecretLen) <= 0)
	{
		kDebug(1, "ML-KEM encapsulate failed: {}", KDigest::GetOpenSSLError());
		return Result;
	}

	sCiphertext.resize(iCiphertextLen);
	sSecret.resize(iSecretLen);

	Result.sCiphertext   = std::move(sCiphertext);
	Result.sSharedSecret = std::move(sSecret);

	return Result;

} // Encapsulate

//---------------------------------------------------------------------------
KString KMLKEM::Decapsulate(KStringView sCiphertext) const
//---------------------------------------------------------------------------
{
	if (!m_EVPPKey || !m_bIsPrivateKey)
	{
		kDebug(1, "ML-KEM decapsulation requires a private key");
		return {};
	}

	auto Info = GetSetInfo(m_Set);

	if (sCiphertext.size() != Info.iCiphertextSize)
	{
		kDebug(1, "{} ciphertext must be {} bytes, got {}", Info.sName, Info.iCiphertextSize, sCiphertext.size());
		return {};
	}

	KUniquePtr<EVP_PKEY_CTX, ::EVP_PKEY_CTX_free> ctx(::EVP_PKEY_CTX_new_from_pkey(nullptr, m_EVPPKey, nullptr));

	if (!ctx || ::EVP_PKEY_decapsulate_init(ctx.get(), nullptr) <= 0)
	{
		kDebug(1, "ML-KEM decapsulate_init failed: {}", KDigest::GetOpenSSLError());
		return {};
	}

	std::size_t iSecretLen = 0;

	if (::EVP_PKEY_decapsulate(ctx.get(), nullptr, &iSecretLen,
	                           reinterpret_cast<const unsigned char*>(sCiphertext.data()), sCiphertext.size()) <= 0)
	{
		kDebug(1, "ML-KEM decapsulate (size) failed: {}", KDigest::GetOpenSSLError());
		return {};
	}

	KString sSecret(iSecretLen, '\0');

	if (::EVP_PKEY_decapsulate(ctx.get(), reinterpret_cast<unsigned char*>(sSecret.data()), &iSecretLen,
	                           reinterpret_cast<const unsigned char*>(sCiphertext.data()), sCiphertext.size()) <= 0)
	{
		kDebug(1, "ML-KEM decapsulate failed: {}", KDigest::GetOpenSSLError());
		return {};
	}

	sSecret.resize(iSecretLen);

	return sSecret;

} // Decapsulate

DEKAF2_NAMESPACE_END

#endif // DEKAF2_HAS_MLKEM
