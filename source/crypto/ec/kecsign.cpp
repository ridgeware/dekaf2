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

#include <dekaf2/crypto/ec/kecsign.h>
#include <dekaf2/core/format/kformat.h>
#include <dekaf2/core/logging/klog.h>
#include <dekaf2/core/types/bits/kunique_deleter.h>
#include <dekaf2/crypto/hash/bits/kdigest.h>
#include <openssl/evp.h>
#include <openssl/bn.h>
#include <openssl/ecdsa.h>
#include <openssl/err.h>
#include <vector>

DEKAF2_NAMESPACE_BEGIN

namespace {

// bytes of r and of s on the largest curve
constexpr std::size_t MaxNumberSize = 66;

//---------------------------------------------------------------------------
struct SignatureScheme
//---------------------------------------------------------------------------
{
	const EVP_MD* Digest; // the digest of the message
	std::size_t   iSize;  // bytes of r and of s

}; // SignatureScheme

//---------------------------------------------------------------------------
// ES256, ES384 and ES512 (RFC 7518 section 3.4): the digest has the size of the
// curve, for P-521 it is the largest one of SHA-2
SignatureScheme GetScheme(const KECKey& Key)
//---------------------------------------------------------------------------
{
	switch (Key.GetCurve())
	{
		case KECKey::Curve::P384:
			return { ::EVP_sha384(), 48 };

		case KECKey::Curve::P521:
			return { ::EVP_sha512(), 66 };

		case KECKey::Curve::P256:
			break;
	}

	return { ::EVP_sha256(), 32 };

} // GetScheme

} // end of anonymous namespace

//---------------------------------------------------------------------------
KString KECSign::Sign(const KECKey& Key, KStringView sData, Format format) const
//---------------------------------------------------------------------------
{
	if (Key.empty() || !Key.IsPrivateKey())
	{
		SetError("signing requires a private key");
		return {};
	}

	auto Scheme = GetScheme(Key);

	KUniquePtr<EVP_MD_CTX, ::EVP_MD_CTX_free> mdCtx(::EVP_MD_CTX_new());

	if (!mdCtx)
	{
		SetError(KDigest::GetOpenSSLError("cannot create MD context"));
		return {};
	}

	if (::EVP_DigestSignInit(mdCtx.get(), nullptr, Scheme.Digest, nullptr, Key.GetEVPPKey()) != 1)
	{
		SetError(KDigest::GetOpenSSLError("DigestSignInit failed"));
		return {};
	}

	if (::EVP_DigestSignUpdate(mdCtx.get(),
	                         reinterpret_cast<const unsigned char*>(sData.data()),
	                         sData.size()) != 1)
	{
		SetError(KDigest::GetOpenSSLError("DigestSignUpdate failed"));
		return {};
	}

	std::size_t iDERLen = 0;

	if (::EVP_DigestSignFinal(mdCtx.get(), nullptr, &iDERLen) != 1)
	{
		SetError(KDigest::GetOpenSSLError("DigestSignFinal (size) failed"));
		return {};
	}

	std::vector<unsigned char> aDER(iDERLen);

	if (::EVP_DigestSignFinal(mdCtx.get(), aDER.data(), &iDERLen) != 1)
	{
		SetError(KDigest::GetOpenSSLError("DigestSignFinal failed"));
		return {};
	}

	aDER.resize(iDERLen);

	switch (format)
	{
		case Format::Der:
			return KString(reinterpret_cast<const char*>(aDER.data()), aDER.size());

		case Format::Raw:
			break;
	}

	// convert DER-encoded ECDSA signature to raw r||s
	const unsigned char* pDER = aDER.data();
	ECDSA_SIG* pSig = ::d2i_ECDSA_SIG(nullptr, &pDER, static_cast<long>(iDERLen));

	if (!pSig)
	{
		SetError(KDigest::GetOpenSSLError("cannot decode ECDSA signature"));
		return {};
	}

	const BIGNUM* pR = nullptr;
	const BIGNUM* pS = nullptr;
	::ECDSA_SIG_get0(pSig, &pR, &pS);

	unsigned char aRawSig[2 * MaxNumberSize] = {};
	::BN_bn2binpad(pR, aRawSig,                static_cast<int>(Scheme.iSize));
	::BN_bn2binpad(pS, aRawSig + Scheme.iSize, static_cast<int>(Scheme.iSize));

	::ECDSA_SIG_free(pSig);

	return KString(reinterpret_cast<const char*>(aRawSig), 2 * Scheme.iSize);

} // Sign

//---------------------------------------------------------------------------
bool KECVerify::Verify(const KECKey& Key, KStringView sData, KStringView sSignature, Format format) const
//---------------------------------------------------------------------------
{
	if (Key.empty())
	{
		return SetError("verification requires a key");
	}

	auto Scheme = GetScheme(Key);

	// OpenSSL verifies the DER format
	KString     sConverted;
	KStringView sDER = sSignature;

	switch (format)
	{
		case Format::Raw:
		{
			if (sSignature.size() != 2 * Scheme.iSize)
			{
				return SetError(kFormat("{} signature must be {} bytes (raw r||s)", Key.GetJWSAlgorithm(), 2 * Scheme.iSize));
			}

			// reconstruct DER from raw r||s
			KUniquePtr<BIGNUM, ::BN_free> pR(::BN_bin2bn(
				reinterpret_cast<const unsigned char*>(sSignature.data()), static_cast<int>(Scheme.iSize), nullptr));
			KUniquePtr<BIGNUM, ::BN_free> pS(::BN_bin2bn(
				reinterpret_cast<const unsigned char*>(sSignature.data() + Scheme.iSize), static_cast<int>(Scheme.iSize), nullptr));

			ECDSA_SIG* pSig = ::ECDSA_SIG_new();

			if (!pSig || ::ECDSA_SIG_set0(pSig, pR.release(), pS.release()) != 1)
			{
				if (pSig) ::ECDSA_SIG_free(pSig);
				return SetError(KDigest::GetOpenSSLError("cannot build ECDSA_SIG"));
			}

			unsigned char* pDER    = nullptr;
			int            iDERLen = ::i2d_ECDSA_SIG(pSig, &pDER);
			::ECDSA_SIG_free(pSig);

			if (iDERLen <= 0 || !pDER)
			{
				return SetError(KDigest::GetOpenSSLError("cannot encode ECDSA_SIG to DER"));
			}

			sConverted.assign(reinterpret_cast<const char*>(pDER), static_cast<std::size_t>(iDERLen));
			OPENSSL_free(pDER);

			sDER = sConverted;
			break;
		}

		case Format::Der:
			break;
	}

	// verify
	KUniquePtr<EVP_MD_CTX, ::EVP_MD_CTX_free> mdCtx(::EVP_MD_CTX_new());

	if (!mdCtx)
	{
		return SetError(KDigest::GetOpenSSLError("cannot create MD context"));
	}

	if (::EVP_DigestVerifyInit(mdCtx.get(), nullptr, Scheme.Digest, nullptr, Key.GetEVPPKey()) != 1)
	{
		return SetError(KDigest::GetOpenSSLError("DigestVerifyInit failed"));
	}

	if (::EVP_DigestVerifyUpdate(mdCtx.get(),
	                            reinterpret_cast<const unsigned char*>(sData.data()),
	                            sData.size()) != 1)
	{
		return SetError(KDigest::GetOpenSSLError("DigestVerifyUpdate failed"));
	}

	int iResult = ::EVP_DigestVerifyFinal(mdCtx.get(),
	                                     reinterpret_cast<const unsigned char*>(sDER.data()),
	                                     sDER.size());

	if (iResult != 1)
	{
		return SetError("signature verification failed");
	}

	return true;

} // Verify

DEKAF2_NAMESPACE_END
