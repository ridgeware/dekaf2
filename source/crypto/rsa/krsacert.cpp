/*
 //
 // DEKAF(tm): Lighter, Faster, Smarter(tm)
 //
 // Copyright (c) 2025, Ridgeware, Inc.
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

#include <dekaf2/crypto/rsa/krsacert.h>
#include <dekaf2/core/strings/kstring.h>
#include <dekaf2/core/strings/kstringutils.h>
#include <dekaf2/core/format/kformat.h>
#include <dekaf2/core/logging/klog.h>
#include <dekaf2/system/os/ksystem.h>
#include <dekaf2/core/types/kscopeguard.h>
#include <dekaf2/core/types/bits/kunique_deleter.h>
#include <dekaf2/crypto/hash/bits/kdigest.h> // for Digest::GetOpenSSLError()
#include <dekaf2/net/address/kipaddress.h>   // for kIsIPv4Address(), kIsIPv6Address()
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rsa.h>
#include <openssl/err.h>
#include <openssl/bio.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>
#include <openssl/bn.h>
#include <openssl/rand.h>
#include <array>

DEKAF2_NAMESPACE_BEGIN

namespace {

//---------------------------------------------------------------------------
KStringView from_ASN1_string(const ASN1_STRING* asn1_string)
//---------------------------------------------------------------------------
{
	if (!asn1_string) return {};

#if OPENSSL_VERSION_NUMBER >= 0x10100000L
	auto asn1_data   = ::ASN1_STRING_get0_data(asn1_string);
#else
	auto asn1_data   = asn1_string->data;
#endif
#if OPENSSL_VERSION_NUMBER >= 0x40100000L
	// ASN1_STRING_length() is deprecated since OpenSSL 4.1
	auto asn1_length = ::ASN1_STRING_get_length(asn1_string);

	if (!asn1_data)
	{
		return {};
	}
#else
	auto asn1_length = ::ASN1_STRING_length(asn1_string);

	if (!asn1_data || asn1_length < 0)
	{
		return {};
	}
#endif

	return { reinterpret_cast<const char*>(asn1_data), static_cast<std::size_t>(asn1_length) };

} // from_ASN1_string

//---------------------------------------------------------------------------
KUnixTime from_ASN1_time(const ASN1_TIME* asn1_time)
//---------------------------------------------------------------------------
{
	auto sTime = from_ASN1_string(asn1_time);

	if (sTime.size() < 13) return {};

	KStringView sFormat = "YYYYMMDDhhmmss";

	if (sTime.size() > 14 && sTime[14] == 'Z')
	{
		sTime = sTime.Left(14);
	}
	else if (sTime[12] == 'Z')
	{
		sFormat.remove_prefix(2);
		sTime = sTime.Left(12);
	}
	else
	{
		// error
		return {};
	}

	return kParseTimestamp(sFormat, sTime);

} // from_ASN1_time

#if 0

// this only works starting with openssl 1.1.1, and it outputs into struct tm
// so we go with our own code atm

//---------------------------------------------------------------------------
KUnixTime from_ASN1_time(const ASN1_TIME* asn1_time)
//---------------------------------------------------------------------------
{
	if (asn1_time)
	{
		struct tm tm;

		if (ASN1_TIME_to_tm(asn1_time, &tm))
		{
			return KUnixTime::from_tm(tm);
		}
	}

	return {};

} // from_ASN1_time

#endif

//---------------------------------------------------------------------------
// The digest for the signature of a cert. SHA-256, not SHA3: browsers
// (BoringSSL, WebKit, NSS) cannot verify RSA-SHA3 signatures - Chrome
// answers such a cert with the non-bypassable ERR_CERT_INVALID.
// An EC key on a larger curve than P-256 signs with SHA-384, one on a larger
// curve than P-384 with SHA-512.
const EVP_MD* SignatureDigest(EVP_PKEY* pKey)
//---------------------------------------------------------------------------
{
	if (::EVP_PKEY_base_id(pKey) == EVP_PKEY_EC)
	{
		auto iBits = ::EVP_PKEY_bits(pKey);

		if (iBits > 384)
		{
			return ::EVP_sha512();
		}

		if (iBits > 256)
		{
			return ::EVP_sha384();
		}
	}

	return ::EVP_sha256();

} // SignatureDigest

} // end of anonymous namespace

//---------------------------------------------------------------------------
KRSACert::KRSACert(KRSACert&& other) noexcept
//---------------------------------------------------------------------------
// move the KErrorBase subobject too, otherwise it is default-constructed and the
// throw-on-error flag (and any error state) is silently dropped on move
: KErrorBase(std::move(other))
, m_X509Cert(other.m_X509Cert)
{
	other.m_X509Cert = nullptr;
}

//---------------------------------------------------------------------------
KRSACert& KRSACert::operator=(KRSACert&& other) noexcept
//---------------------------------------------------------------------------
{
	if (this != &other)
	{
		clear();
		KErrorBase::operator=(std::move(other));
		m_X509Cert       = other.m_X509Cert;
		other.m_X509Cert = nullptr;
	}
	return *this;
}

//---------------------------------------------------------------------------
void KRSACert::clear()
//---------------------------------------------------------------------------
{
	ClearError();

	if (m_X509Cert)
	{
		::X509_free(m_X509Cert);
		m_X509Cert = nullptr;
	}

} // clear

//---------------------------------------------------------------------------
bool KRSACert::Create
(
	const KRSAKey& Key,
	KStringView    sDomain,
	KStringView    sCountryCode,
	KStringView    sOrganization,
	KStringView    sSANs,
	KDuration      ValidFor,
	KUnixTime      ValidFrom
)
//---------------------------------------------------------------------------
{
	return Create(Key.GetEVPPKey(), sDomain, sCountryCode, sOrganization, sSANs, ValidFor, ValidFrom);

} // Create

//---------------------------------------------------------------------------
bool KRSACert::Create
(
	const KECKey&  Key,
	KStringView    sDomain,
	KStringView    sCountryCode,
	KStringView    sOrganization,
	KStringView    sSANs,
	KDuration      ValidFor,
	KUnixTime      ValidFrom
)
//---------------------------------------------------------------------------
{
	return Create(Key.GetEVPPKey(), sDomain, sCountryCode, sOrganization, sSANs, ValidFor, ValidFrom);

} // Create

//---------------------------------------------------------------------------
bool KRSACert::Create
(
	evp_pkey_st*   pKey,
	KStringView    sDomain,
	KStringView    sCountryCode,
	KStringView    sOrganization,
	KStringView    sSANs,
	KDuration      ValidFor,
	KUnixTime      ValidFrom
)
//---------------------------------------------------------------------------
{
	clear();

	if (pKey == nullptr)
	{
		return SetError("no key");
	}

	m_X509Cert = ::X509_new();

	if (!m_X509Cert)
	{
		return SetError(KDigest::GetOpenSSLError("cannot create X509 struct"));
	}

	// set serial number to a random value
	{
		std::array<unsigned char, 16> serial_bytes;
		if (::RAND_bytes(serial_bytes.data(), static_cast<int>(serial_bytes.size())) != 1)
		{
			return SetError(KDigest::GetOpenSSLError("cannot generate random serial"));
		}
		// ensure the serial is positive (clear high bit per RFC 5280)
		serial_bytes[0] &= 0x7F;

		KUniquePtr<BIGNUM, ::BN_free> bn(::BN_bin2bn(serial_bytes.data(), static_cast<int>(serial_bytes.size()), nullptr));

		if (!bn || !::BN_to_ASN1_INTEGER(bn.get(), X509_get_serialNumber(m_X509Cert)))
		{
			return SetError(KDigest::GetOpenSSLError("cannot set random serial"));
		}
	}

	if (ValidFrom.time_since_epoch().count() == 0)
	{
		// validity starts now
		if (!::X509_gmtime_adj(X509_getm_notBefore(m_X509Cert), 0))
		{
			return SetError(KDigest::GetOpenSSLError("error setting start time to now"));
		}
	}
	else
	{
		// validity starts at a certain point in time
		if (!::X509_gmtime_adj(X509_getm_notBefore(m_X509Cert), (ValidFrom - KUnixTime::now()).seconds().count()))
		{
			return SetError(KDigest::GetOpenSSLError(kFormat("error setting start time to {:%F %T}", ValidFrom)));
		}
	}

	// validity ends at ValidFrom + ValidFor
	{
		long iNotAfterAdj = ValidFor.seconds().count();

		if (ValidFrom.time_since_epoch().count() != 0)
		{
			// add the ValidFrom offset so notAfter = ValidFrom + ValidFor
			iNotAfterAdj += (ValidFrom - KUnixTime::now()).seconds().count();
		}

		if (!::X509_gmtime_adj(X509_getm_notAfter(m_X509Cert), iNotAfterAdj))
		{
			return SetError(KDigest::GetOpenSSLError(kFormat("error setting validity to {}", ValidFor)));
		}
	}

	// public key for cert
	if (!::X509_set_pubkey(m_X509Cert, pKey))
	{
		return SetError(KDigest::GetOpenSSLError("error setting public key"));
	}

	// subject name = issuer name - built as a separate name and copied into the
	// cert, as OpenSSL >= 4 returns the subject name of a cert only as const
	KUniquePtr<X509_NAME, ::X509_NAME_free> name(::X509_NAME_new());

	if (!name)
	{
		return SetError(KDigest::GetOpenSSLError("cannot create name"));
	}

	if (!sOrganization.empty() && !::X509_NAME_add_entry_by_txt(name.get(), "O", MBSTRING_UTF8, reinterpret_cast<unsigned char*>(const_cast<KStringView::value_type*>(&sOrganization[0]))    , static_cast<int>(sOrganization.size())    , -1, 0))
	{
		return SetError(KDigest::GetOpenSSLError("error setting organization"));
	}

	// country code and common name (domain)
	auto sUpperCountryCode = sCountryCode.ToUpperASCII();
	if (!sUpperCountryCode.empty() && !::X509_NAME_add_entry_by_txt(name.get(), "C", MBSTRING_UTF8, reinterpret_cast<unsigned char*>(const_cast<KStringView::value_type*>(&sUpperCountryCode[0])), static_cast<int>(sUpperCountryCode.size()), -1, 0))
	{
		return SetError(KDigest::GetOpenSSLError("error setting country code"));
	}

	if (!::X509_NAME_add_entry_by_txt(name.get(), "CN", MBSTRING_UTF8, reinterpret_cast<unsigned char*>(const_cast<KStringView::value_type*>(&sDomain[0])), static_cast<int>(sDomain.size()), -1, 0))
	{
		return SetError(KDigest::GetOpenSSLError("error creating name"));
	}

	// subject name
	if (!::X509_set_subject_name(m_X509Cert, name.get()))
	{
		return SetError(KDigest::GetOpenSSLError("error setting subject name"));
	}

	// issuer name
	if (!::X509_set_issuer_name(m_X509Cert, name.get()))
	{
		return SetError(KDigest::GetOpenSSLError("error setting name"));
	}

	// add Subject Alternative Name (SAN) - required by macOS since Catalina (10.15)
	// and by Chrome since version 58 for TLS trust overrides to work
	{
		X509V3_CTX ctx;
		X509V3_set_ctx_nodb(&ctx);
		X509V3_set_ctx(&ctx, m_X509Cert, m_X509Cert, nullptr, nullptr, 0);

		// if sSANs is provided, use it directly (pre-formatted X509v3 SAN string
		// like "DNS:localhost,IP:192.168.1.1,IP:10.0.0.1")
		// otherwise derive from sDomain using IP: for IP addresses, DNS: for hostnames
		KString sSAN;

		if (!sSANs.empty())
		{
			sSAN = sSANs;
		}
		else if (kIsIPv4Address(sDomain) || kIsIPv6Address(sDomain, false))
		{
			sSAN = kFormat("IP:{}", sDomain);
		}
		else
		{
			sSAN = kFormat("DNS:{}", sDomain);
		}

		auto* ext = ::X509V3_EXT_nconf_nid(nullptr, &ctx, NID_subject_alt_name, sSAN.c_str());

		if (!ext)
		{
			return SetError(KDigest::GetOpenSSLError("error creating SAN extension"));
		}

		if (!::X509_add_ext(m_X509Cert, ext, -1))
		{
			::X509_EXTENSION_free(ext);
			return SetError(KDigest::GetOpenSSLError("error adding SAN extension"));
		}

		::X509_EXTENSION_free(ext);
	}

	// sign the certificate with the private key
	if (!::X509_sign(m_X509Cert, pKey, SignatureDigest(pKey)))
	{
		return SetError(KDigest::GetOpenSSLError("error signing cert"));
	}

	return true;

} // Create

//---------------------------------------------------------------------------
bool KRSACert::AddExtension(KStringViewZ sOID, KStringView sDER, bool bCritical)
//---------------------------------------------------------------------------
{
	if (!m_X509Cert)
	{
		return SetError("no cert");
	}

	KUniquePtr<ASN1_OBJECT, ::ASN1_OBJECT_free> obj(::OBJ_txt2obj(sOID.c_str(), 1));

	if (!obj)
	{
		return SetError(KDigest::GetOpenSSLError(kFormat("invalid OID: {}", sOID)));
	}

	KUniquePtr<ASN1_OCTET_STRING, ::ASN1_OCTET_STRING_free> data(::ASN1_OCTET_STRING_new());

	if (!data || !::ASN1_OCTET_STRING_set(data.get(), reinterpret_cast<const unsigned char*>(sDER.data()), static_cast<int>(sDER.size())))
	{
		return SetError(KDigest::GetOpenSSLError("cannot create extension data"));
	}

	KUniquePtr<X509_EXTENSION, ::X509_EXTENSION_free> ext(::X509_EXTENSION_create_by_OBJ(nullptr, obj.get(), bCritical, data.get()));

	if (!ext)
	{
		return SetError(KDigest::GetOpenSSLError("cannot create extension"));
	}

	if (!::X509_add_ext(m_X509Cert, ext.get(), -1))
	{
		return SetError(KDigest::GetOpenSSLError("cannot add extension"));
	}

	return true;

} // AddExtension

//---------------------------------------------------------------------------
bool KRSACert::Sign(const KRSAKey& Key)
//---------------------------------------------------------------------------
{
	return Sign(Key.GetEVPPKey());

} // Sign

//---------------------------------------------------------------------------
bool KRSACert::Sign(const KECKey& Key)
//---------------------------------------------------------------------------
{
	return Sign(Key.GetEVPPKey());

} // Sign

//---------------------------------------------------------------------------
bool KRSACert::Sign(evp_pkey_st* pKey)
//---------------------------------------------------------------------------
{
	if (!m_X509Cert)
	{
		return SetError("no cert");
	}

	if (pKey == nullptr)
	{
		return SetError("no key");
	}

	if (!::X509_sign(m_X509Cert, pKey, SignatureDigest(pKey)))
	{
		return SetError(KDigest::GetOpenSSLError("error signing cert"));
	}

	return true;

} // Sign

//---------------------------------------------------------------------------
bool KRSACert::Create(KStringView sPEMCert)
//---------------------------------------------------------------------------
{
	clear();

	KUniquePtr<BIO, ::BIO_free_all> cert_bio(::BIO_new(::BIO_s_mem()));

	if (static_cast<size_t>(::BIO_write(cert_bio.get(), sPEMCert.data(), static_cast<int>(sPEMCert.size()))) != sPEMCert.size())
	{
		return SetError(KDigest::GetOpenSSLError("cannot load cert"));
	}

	m_X509Cert = ::PEM_read_bio_X509(cert_bio.get(), nullptr, nullptr, nullptr);

	if (!m_X509Cert)
	{
		return SetError(KDigest::GetOpenSSLError("cannot load cert"));
	}

	return true;

} // Create

//---------------------------------------------------------------------------
x509_st* KRSACert::GetCert() const
//---------------------------------------------------------------------------
{
	if (!m_X509Cert)
	{
		// do not SetError() from a const observer (surprising side effect, and it would
		// clobber a prior error); just log - mirrors KRSAKey::GetEVPPKey(). The
		// caller (GetPEM) still surfaces an error via the subsequent write failure.
		kDebug(1, "X509 cert not yet created..");
	}

	return m_X509Cert;

} // GetCert

//---------------------------------------------------------------------------
KString KRSACert::GetPEM()
//---------------------------------------------------------------------------
{
	KString sPEMCert;

	KUniquePtr<BIO, ::BIO_free_all> key_bio(::BIO_new(::BIO_s_mem()));

	int ec = ::PEM_write_bio_X509(key_bio.get(), GetCert());

	if (ec != 1)
	{
		SetError(KDigest::GetOpenSSLError());
	}
	else
	{
		auto iCertLen = BIO_pending(key_bio.get());
		sPEMCert.resize(iCertLen);

		if (::BIO_read(key_bio.get(), &sPEMCert[0], iCertLen) != iCertLen)
		{
			sPEMCert.clear();
			SetError(KDigest::GetOpenSSLError("cannot read cert"));
		}
	}

	return sPEMCert;

} // GetPEM

//---------------------------------------------------------------------------
bool KRSACert::Load(KStringViewZ sFilename)
//---------------------------------------------------------------------------
{
	return Create(kReadAll(sFilename));

} // Load

//---------------------------------------------------------------------------
bool KRSACert::Save(KStringViewZ sFilename)
//---------------------------------------------------------------------------
{
	return kWriteFile(sFilename, GetPEM());

} // Save

//---------------------------------------------------------------------------
std::vector<KString> KRSACert::GetSANs() const
//---------------------------------------------------------------------------
{
	std::vector<KString> SANs;

	if (!m_X509Cert)
	{
		return SANs;
	}

	auto* Names = static_cast<GENERAL_NAMES*>(::X509_get_ext_d2i(m_X509Cert, NID_subject_alt_name, nullptr, nullptr));

	if (!Names)
	{
		return SANs;
	}

	for (int i = 0; i < sk_GENERAL_NAME_num(Names); ++i)
	{
		auto* Name = sk_GENERAL_NAME_value(Names, i);

		if (Name->type == GEN_DNS)
		{
			SANs.push_back(KString(from_ASN1_string(Name->d.dNSName)));
		}
		else if (Name->type == GEN_IPADD)
		{
			auto sIPBytes = from_ASN1_string(Name->d.iPAddress);
			auto* pIP     = reinterpret_cast<const unsigned char*>(sIPBytes.data());

			if (sIPBytes.size() == 4)
			{
				SANs.push_back(kFormat("{}.{}.{}.{}", pIP[0], pIP[1], pIP[2], pIP[3]));
			}
			else if (sIPBytes.size() == 16)
			{
				KString sIP;
				for (int b = 0; b < 16; b += 2)
				{
					if (!sIP.empty()) sIP += ':';
					kFormatAppend(sIP, "{:02x}{:02x}", pIP[b], pIP[b + 1]);
				}
				SANs.push_back(std::move(sIP));
			}
		}
	}

	sk_GENERAL_NAME_pop_free(Names, GENERAL_NAME_free);

	return SANs;

} // GetSANs

//---------------------------------------------------------------------------
KString KRSACert::GetSerialBytes() const
//---------------------------------------------------------------------------
{
	KString sSerial;

	if (!m_X509Cert)
	{
		return sSerial;
	}

	// take the DER encoding to get the exact integer bytes, including a
	// possible leading zero byte for a set high bit
	unsigned char* pDER { nullptr };

	auto iLen = ::i2d_ASN1_INTEGER(X509_get_serialNumber(m_X509Cert), &pDER);

	if (iLen > 2)
	{
		// skip the tag and length header
		std::size_t iHeader = 2;

		if (pDER[1] & 0x80)
		{
			iHeader += pDER[1] & 0x7f;
		}

		if (static_cast<std::size_t>(iLen) > iHeader)
		{
			sSerial.assign(reinterpret_cast<const char*>(pDER) + iHeader, iLen - iHeader);
		}
	}

	::OPENSSL_free(pDER);

	return sSerial;

} // GetSerialBytes

//---------------------------------------------------------------------------
KString KRSACert::GetAuthorityKeyIdentifier() const
//---------------------------------------------------------------------------
{
	KString sKeyID;

	if (!m_X509Cert)
	{
		return sKeyID;
	}

	auto* AKID = static_cast<AUTHORITY_KEYID*>(::X509_get_ext_d2i(m_X509Cert, NID_authority_key_identifier, nullptr, nullptr));

	if (AKID)
	{
		if (AKID->keyid)
		{
			sKeyID = from_ASN1_string(AKID->keyid);
		}

		::AUTHORITY_KEYID_free(AKID);
	}

	return sKeyID;

} // GetAuthorityKeyIdentifier

//---------------------------------------------------------------------------
KUnixTime KRSACert::ValidFrom() const
//---------------------------------------------------------------------------
{
	if (m_X509Cert)
	{
		return from_ASN1_time(X509_get0_notBefore(m_X509Cert));
	}

	return {};

} // ValidFrom

//---------------------------------------------------------------------------
KUnixTime KRSACert::ValidUntil() const
//---------------------------------------------------------------------------
{
	if (m_X509Cert)
	{
		return from_ASN1_time(X509_get0_notAfter(m_X509Cert));
	}

	return {};

} // ValidUntil

//---------------------------------------------------------------------------
bool KRSACert::IsValidAt(KUnixTime Time) const
//---------------------------------------------------------------------------
{
	return (ValidFrom() <= Time && ValidUntil() >= Time);
}

//---------------------------------------------------------------------------
bool KRSACert::IsValidNow() const
//---------------------------------------------------------------------------
{
	return IsValidAt(KUnixTime::now());
}

//---------------------------------------------------------------------------
bool KRSACert::CheckByNID(KStringViewZ sCheckme, int nid) const
//---------------------------------------------------------------------------
{
	if (!m_X509Cert)
	{
		return false;
	}

	auto* name = ::X509_get_subject_name(m_X509Cert);

	if (!name)
	{
		return SetError(KDigest::GetOpenSSLError("cannot read subject"));
	}

	int idx = -1;

	for (;;)
	{
		idx = ::X509_NAME_get_index_by_NID(name, nid, idx);

		if (idx < 0)
		{
			return false;
		}

		auto* name_entry = ::X509_NAME_get_entry(name, idx);

		if (name_entry == nullptr)
		{
			return SetError(KDigest::GetOpenSSLError("cannot read name entry"));
		}

		auto* value = ::X509_NAME_ENTRY_get_data(name_entry);

		if (value == nullptr)
		{
			return SetError(KDigest::GetOpenSSLError("cannot read data"));
		}

		unsigned char* utf8 { nullptr };

		auto ec = ::ASN1_STRING_to_UTF8(&utf8, value);

		if (utf8)
		{
			if (ec >= 0)
			{
				// compare length-aware: ASN.1 strings may contain embedded NUL bytes,
				// so a C-string compare could truncate and yield a false match (e.g. a
				// CN of "host\0evil" matching "host")
				if (sCheckme == KStringView(reinterpret_cast<const char*>(utf8), static_cast<std::size_t>(ec)))
				{
					OPENSSL_free(utf8);
					return true;
				}
			}
			OPENSSL_free(utf8);
		}

		if (ec < 0)
		{
			return SetError(KDigest::GetOpenSSLError());
		}
	}

	return false;

} // CheckDomain

//---------------------------------------------------------------------------
bool KRSACert::CheckDomain(KStringViewZ sDomain) const
//---------------------------------------------------------------------------
{
	return CheckByNID(sDomain, NID_commonName);
}

//---------------------------------------------------------------------------
bool KRSACert::CheckCountryCode(KStringViewZ sCountryCode) const
//---------------------------------------------------------------------------
{
	return CheckByNID(sCountryCode, NID_countryName);
}

//---------------------------------------------------------------------------
bool KRSACert::CheckOrganization(KStringViewZ sOrganization) const
//---------------------------------------------------------------------------
{
	return CheckByNID(sOrganization, NID_organizationName);
}

//---------------------------------------------------------------------------
KString KRSACert::GetDefaultPrivateKeyFilename()
//---------------------------------------------------------------------------
{
	return kFormat("{}{}privkey.pem", GetDefaultTLSDirectory(), kDirSep);
}

//---------------------------------------------------------------------------
KString KRSACert::GetDefaultCertFilename()
//---------------------------------------------------------------------------
{
	return kFormat("{}{}cert.pem", GetDefaultTLSDirectory(), kDirSep);
}

//---------------------------------------------------------------------------
KString KRSACert::GetDefaultTLSDirectory()
//---------------------------------------------------------------------------
{
	return kFormat("{}{}tls", kGetConfigPath(), kDirSep);
}

//---------------------------------------------------------------------------
KString KRSACert::CheckOrCreateKeyAndCert
(
	bool        bThrowOnError,
	KStringRef& sKey,
	KStringRef& sCert,
	KString     sPassword,
	KStringView sDomain,
	KStringView sCountryCode,
	KStringView sOrganization,
	KStringView sSANs,
	KDuration   ValidFor,
	KUnixTime   ValidFrom,
	uint16_t    iKeyLength
)
//---------------------------------------------------------------------------
{
	//---------------------------------------------------------------------------
	auto SetError = [bThrowOnError, &sKey, &sCert](KString sError) -> KString
	//---------------------------------------------------------------------------
	{
		kDebug(1, sError);

		kSafeErase(sKey);
		kSafeErase(sCert);

		if (bThrowOnError)
		{
			throw KError(sError);
		}

		return sError;
	};

	// if the key is empty, create a new key
	if (sKey.empty())
	{
		// create a new key if TLS was requested but no key given
		KRSAKey Key(iKeyLength);

		Key.SetThrowOnError(bThrowOnError);

		if (Key.HasError())
		{
			return SetError(Key.GetLastError());
		}

		// get key
		sKey = Key.GetPEM(true, sPassword);

		if (Key.HasError())
		{
			return SetError(Key.GetLastError());
		}

		// we have to invalidate any existing cert with a new key
		sCert.clear();
	}

	// if a cert exists, check its validity
	if (!sCert.empty())
	{
		KRSACert Cert(sCert);

		Cert.SetThrowOnError(bThrowOnError);

		if (Cert.HasError())
		{
			return SetError(Cert.GetLastError());
		}

		if (!Cert.CheckDomain(KString(sDomain)))
		{
			return SetError(kFormat("given cert is not valid for domain '{}'", sDomain));
		}

		if (!Cert.CheckCountryCode(KString(sCountryCode)))
		{
			return SetError(kFormat("given cert is not valid for country code '{}'", sCountryCode));
		}

		if (!sOrganization.empty() && !Cert.CheckOrganization(KString(sOrganization)))
		{
			return SetError(kFormat("given cert is not valid for organization '{}'", sOrganization));
		}

		auto now = KUnixTime::now();

		if (Cert.ValidFrom() > now)
		{
			return SetError(kFormat("given cert is not yet valid: {:%F %T}", Cert.ValidFrom()));
		}

		if (Cert.ValidUntil() < (now + chrono::weeks(1)))
		{
			if (Cert.ValidUntil() <= now)
			{
				kDebug(1, "cert expired at {:%F %T}. We will renew it.", Cert.ValidUntil());
			}
			else
			{
				kDebug(1, "cert expires at {:%F %T}, which is in less than a week. We will renew it.", Cert.ValidUntil());
			}

			sCert.clear();
		}
	}

	// generate a self-signed cert if it does not exist
	if (sCert.empty())
	{
		KRSAKey Key(sKey, sPassword);

		Key.SetThrowOnError(bThrowOnError);

		if (Key.HasError())
		{
			return SetError(Key.GetLastError());
		}

		KRSACert Cert;

		Cert.SetThrowOnError(bThrowOnError);

		// create a self signed cert
		if (!Cert.Create(Key, sDomain, sCountryCode, sOrganization, sSANs, ValidFor, ValidFrom))
		{
			return SetError(Cert.GetLastError());
		}

		// get cert as PEM
		sCert = Cert.GetPEM();

		if (Cert.HasError())
		{
			return SetError(Cert.GetLastError());
		}
	}

	// success
	return {};

} // CheckOrCreateKeyAndCert

//---------------------------------------------------------------------------
KString KRSACert::CheckOrCreateKeyAndCertFile
(
	bool        bThrowOnError,
	KString     sKeyFile,
	KString     sCertFile,
	KString     sPassword,
	KStringView sDomain,
	KStringView sCountryCode,
	KStringView sOrganization,
	KStringView sSANs,
	KDuration   ValidFor,
	KUnixTime   ValidFrom,
	uint16_t    iKeyLength
)
//---------------------------------------------------------------------------
{
	//---------------------------------------------------------------------------
	auto SetError = [bThrowOnError](KString sError) -> KString
	//---------------------------------------------------------------------------
	{
		kDebug(1, sError);

		if (bThrowOnError)
		{
			throw KError(sError);
		}

		return sError;
	};

	//---------------------------------------------------------------------------
	auto CreateDirForFile = [](KStringViewZ sFilename) -> KString
	//---------------------------------------------------------------------------
	{
		KString sDirname = kDirname(sFilename, false);

		if (!kDirExists(sDirname))
		{
			if (!kCreateDir(sDirname, 0700, true))
			{
				return kFormat("cannot create tls config dir: {}", sDirname);
			}
		}

		return {};
	};

	bool bNewKey  { false };
	bool bHadCert { false };

	KString sKey;
	KString sCert;
	KString sExistingCert;
	KString sError;

	// we use a named lambda because we want compatibility with C++11, which needs
	// a type for KScopeGuard..
	auto namedLambdaGuard = [&sKey, &sCert, &sExistingCert]() noexcept
	{
		// safe erase all key and cert buffers on exit
		kSafeErase(sKey);
		kSafeErase(sCert);
		kSafeErase(sExistingCert);
	};

	auto Guard = KScopeGuard<decltype(namedLambdaGuard)>(namedLambdaGuard);

	if (sKeyFile.empty())
	{
		sKeyFile = GetDefaultPrivateKeyFilename();
	}

	// if the key file exists already, read its content
	if (kNonEmptyFileExists(sKeyFile))
	{
		sKey = kReadAll(sKeyFile);
	}
	else
	{
		sError = CreateDirForFile(sKeyFile);

		if (!sError.empty())
		{
			return SetError(sError);
		}

		bNewKey = true;
	}

	if (sCertFile.empty())
	{
		sCertFile = GetDefaultCertFilename();
	}

	// if the cert file exists already, read its content
	if (kNonEmptyFileExists(sCertFile))
	{
		sCert = kReadAll(sCertFile);
		bHadCert = true;
	}
	else
	{
		sError = CreateDirForFile(sCertFile);

		if (!sError.empty())
		{
			return SetError(sError);
		}
	}

	sExistingCert = sCert;

	sError = CheckOrCreateKeyAndCert
	(
		bThrowOnError,
		sKey,
		sCert,
		sPassword,
		sDomain,
		sCountryCode,
		sOrganization,
		sSANs,
		ValidFor,
		ValidFrom,
		iKeyLength
	);

	if (!sError.empty())
	{
		return SetError(sError);
	}

	if (bNewKey && !kWriteFile(sKeyFile, sKey, 0600))
	{
		return SetError(kFormat("cannot write key file {}", sKeyFile));
	}

	if (sExistingCert != sCert)
	{
		if (bHadCert)
		{
			KStringView sReason;

			if (bNewKey)
			{
				sReason = "we had to create a new key";
			}
			else
			{
				sReason = "it expired";
			}

			if (kRename(sCertFile, kFormat("{}.bak", sCertFile)))
			{
				kDebug(1, "renamed old cert to {}.bak because {}", sCertFile, sReason);
			}
			else
			{
				return SetError(kFormat("cannot rename cert file: {}", sCertFile));
			}
		}

		if (!kWriteFile(sCertFile, sCert, 0644))
		{
			return SetError(kFormat("cannot write cert file {}", sCertFile));
		}
	}

	// success
	return {};

} // CheckOrCreateKeyAndCertFile

DEKAF2_NAMESPACE_END
