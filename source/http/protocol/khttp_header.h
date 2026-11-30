/*
//
// DEKAF(tm): Lighter, Faster, Smarter (tm)
//
// Copyright (c) 2017, Ridgeware, Inc.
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
*/

#pragma once


/// @file khttp_header.h
#include <dekaf2/core/init/kdefinitions.h>
#include <dekaf2/core/strings/kstringview.h>
#include <dekaf2/core/strings/kstring.h>
#include <dekaf2/core/strings/kcaseless.h>
#include <dekaf2/containers/associative/kprops.h>
#include <dekaf2/core/errors/kcrashexit.h>
#include <dekaf2/core/format/kformat.h>
#include <dekaf2/http/protocol/khttp_method.h>
#include <dekaf2/http/protocol/khttp_version.h>
#include <dekaf2/web/url/kmime.h>
#include <dekaf2/core/errors/kerror.h>
#include <dekaf2/net/address/kipnetwork.h>
#include <dekaf2/web/url/kurl.h>
#include <memory>

#if (!defined(DEKAF2_IS_GCC) || DEKAF2_GCC_VERSION >= 90000) \
	&& !defined(DEKAF2_IS_MSC) \
	&& defined(DEKAF2_HAS_CPP_14)
		#define DEKAF2_KHTTP_HEADER_CONSTEXPR_14 constexpr
#else
		#define DEKAF2_KHTTP_HEADER_CONSTEXPR_14 inline
#endif

DEKAF2_NAMESPACE_BEGIN

/// @addtogroup http_protocol
/// @{

//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
class DEKAF2_PUBLIC KHTTPHeader
//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{

//------
public:
//------

	enum Header
	{
		NONE,
		ACCEPT,
		ACCEPT_CHARSET,
		ACCEPT_DATETIME,
		ACCEPT_ENCODING,
		ACCEPT_LANGUAGE,
		ACCEPT_PATCH,
		ACCEPT_RANGES,
		ACCESS_CONTROL_ALLOW_CREDENTIALS,
		ACCESS_CONTROL_ALLOW_HEADERS,
		ACCESS_CONTROL_ALLOW_METHODS,
		ACCESS_CONTROL_ALLOW_ORIGIN,
		ACCESS_CONTROL_EXPOSE_HEADERS,
		ACCESS_CONTROL_MAX_AGE,
		ACCESS_CONTROL_REQUEST_HEADERS,
		ACCESS_CONTROL_REQUEST_METHOD,
		AGE,
		ALLOW,
		ALT_SVC,
		AUTHORIZATION,
		CACHE_CONTROL,
		CONNECTION,
		CONTENT_DISPOSITION,
		CONTENT_ENCODING,
		CONTENT_LANGUAGE,
		CONTENT_LENGTH,
		CONTENT_LOCATION,
		CONTENT_MD5,
		CONTENT_RANGE,
		CONTENT_SECURITY_POLICY_REPORT_ONLY,
		CONTENT_TYPE,
		COOKIE,
		CROSS_ORIGIN_EMBEDDER_POLICY,
		CROSS_ORIGIN_OPENER_POLICY,
		DAV,
		DATE,
		DEPTH,
		DESTINATION,
		ETAG,
		EXPECT,
		EXPIRES,
		FORWARDED,
		FROM,
		HOST,
		HOST_OVERRIDE,
		IF_MATCH,
		IF_MODIFIED_SINCE,
		IF_NONE_MATCH,
		IF_RANGE,
		IF_UNMODIFIED_SINCE,
		KEEP_ALIVE,
		LAST_EVENT_ID,
		LAST_MODIFIED,
		LINK,
		LOCATION,
		MAX_FORWARDS,
		ORIGIN,
		OVERWRITE,
		P3P,
		PRAGMA,
		PROXY_AUTHENTICATE,
		PROXY_AUTHORIZATION,
		PROXY_CONNECTION,
		PUBLIC_KEY_PINS,
		RANGE,
		REFERER,
		REFRESH,
		RETRY_AFTER,
		SEC_WEBSOCKET_ACCEPT,
		SEC_WEBSOCKET_KEY,
		SEC_WEBSOCKET_EXTENSIONS,
		SEC_WEBSOCKET_VERSION,
		SEC_WEBSOCKET_PROTOCOL,
		SERVER,
		SET_COOKIE,
		STRICT_TRANSPORT_SECURITY,
		TRACEPARENT,
		TRACESTATE,
		TRAILER,
		TRANSFER_ENCODING,
		UPGRADE,
		USER_AGENT,
		VARY,
		VIA,
		WARNING,
		WWW_AUTHENTICATE,
		X_CONTENT_TYPE_OPTIONS,
		X_FORWARDED_FOR,
		X_FORWARDED_HOST,
		X_FORWARDED_PROTO,
		X_FORWARDED_SERVER,
		X_FRAME_OPTIONS,
		X_POWERED_BY,
		X_SERVER,
		X_XSS_PROTECTION,
		OTHER
	};

	static_assert(static_cast<uint16_t>(OTHER) < 256, "more than 256 Header enum values, modify Hash() calculations");

	//-----------------------------------------------------------------------------
	DEKAF2_KHTTP_HEADER_CONSTEXPR_14
	KHTTPHeader() = default;
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	KHTTPHeader(const KHTTPHeader& other)
	//-----------------------------------------------------------------------------
	: m_header(other.m_header)
	{
		if (other.m_sHeader)
		{
			m_sHeader = std::make_unique<KString>(*other.m_sHeader);
		}
	}

	//-----------------------------------------------------------------------------
	KHTTPHeader(KHTTPHeader&&) = default;
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	KHTTPHeader& operator=(KHTTPHeader other) noexcept
	//-----------------------------------------------------------------------------
	{
		m_header  = std::move(other.m_header);
		m_sHeader = std::move(other.m_sHeader);
		return *this;
	}

	//-----------------------------------------------------------------------------
	friend void swap(KHTTPHeader& left, KHTTPHeader& right) noexcept
	//-----------------------------------------------------------------------------
	{
		using std::swap;
		swap(left.m_header,  right.m_header);
		swap(left.m_sHeader, right.m_sHeader);
	}

	//-----------------------------------------------------------------------------
	DEKAF2_KHTTP_HEADER_CONSTEXPR_14
	KHTTPHeader(Header header) noexcept
	//-----------------------------------------------------------------------------
	: m_header(header)
	{}

	//-----------------------------------------------------------------------------
	template<typename T,
			 typename std::enable_if<detail::is_kstringview_assignable<T, true>::value == true, int>::type = 0>
	DEKAF2_KHTTP_HEADER_CONSTEXPR_14
	KHTTPHeader(T&& sHeader)
	//-----------------------------------------------------------------------------
	: m_header(Parse(sHeader))
	{
		if (m_header == OTHER)
		{
			m_sHeader = std::make_unique<KString>(std::forward<T>(sHeader));
			m_sHeader->MakeLowerASCII();
		}
	}

	//-------------------------------------------------------------------------
	template<typename T,
			 typename std::enable_if<detail::is_kstringview_assignable<T, true>::value == true, int>::type = 0>
	DEKAF2_KHTTP_HEADER_CONSTEXPR_14
	KHTTPHeader& operator=(T&& sv)
	//-------------------------------------------------------------------------
	{
		*this = KHTTPHeader(std::forward<T>(sv));
		return *this;
	}

	//-----------------------------------------------------------------------------
	/// serialize the header name to lowercase, as required by http/2 and http/3
	DEKAF2_KHTTP_HEADER_CONSTEXPR_14
	KStringViewZ Serialize() const
	//-----------------------------------------------------------------------------
	{
		switch (m_header)
		{
			case NONE:
				return "";
			case OTHER:
				kAssert(m_sHeader.get(), "m_sHeader must not be nullptr");
				return *m_sHeader ? m_sHeader->ToView() : "";
			case ACCEPT:
				return "accept";
			case ACCEPT_CHARSET:
				return "accept-charset";
			case ACCEPT_DATETIME:
				return "accept-datetime";
			case ACCEPT_ENCODING:
				return "accept-encoding";
			case ACCEPT_LANGUAGE:
				return "accept-language";
			case ACCEPT_PATCH:
				return "accept-patch";
			case ACCEPT_RANGES:
				return "accept-ranges";
			case ACCESS_CONTROL_ALLOW_CREDENTIALS:
				return "access-control-allow-credentials";
			case ACCESS_CONTROL_ALLOW_HEADERS:
				return "access-control-allow-headers";
			case ACCESS_CONTROL_ALLOW_METHODS:
				return "access-control-allow-methods";
			case ACCESS_CONTROL_ALLOW_ORIGIN:
				return "access-control-allow-origin";
			case ACCESS_CONTROL_EXPOSE_HEADERS:
				return "access-control-expose-headers";
			case ACCESS_CONTROL_MAX_AGE:
				return "access-control-max-age";
			case ACCESS_CONTROL_REQUEST_HEADERS:
				return "access-control-request-headers";
			case ACCESS_CONTROL_REQUEST_METHOD:
				return "access-control-request-method";
			case AGE:
				return "age";
			case ALLOW:
				return "allow";
			case ALT_SVC:
				return "alt-svc";
			case AUTHORIZATION:
				return "authorization";
			case CACHE_CONTROL:
				return "cache-control";
			case CONNECTION:
				return "connection";
			case CONTENT_DISPOSITION:
				return "content-disposition";
			case CONTENT_ENCODING:
				return "content-encoding";
			case CONTENT_LANGUAGE:
				return "content-language";
			case CONTENT_LENGTH:
				return "content-length";
			case CONTENT_LOCATION:
				return "content-location";
			case CONTENT_MD5:
				return "content-md5";
			case CONTENT_RANGE:
				return "content-range";
			case CONTENT_SECURITY_POLICY_REPORT_ONLY:
				return "content-security-policy-report-only";
			case CONTENT_TYPE:
				return "content-type";
			case COOKIE:
				return "cookie";
			case CROSS_ORIGIN_EMBEDDER_POLICY:
				return "cross-origin-embedder-policy";
			case CROSS_ORIGIN_OPENER_POLICY:
				return "cross-origin-opener-policy";
			case DAV:
				return "dav";
			case DATE:
				return "date";
			case DEPTH:
				return "depth";
			case DESTINATION:
				return "destination";
			case ETAG:
				return "etag";
			case EXPECT:
				return "expect";
			case EXPIRES:
				return "expires";
			case FORWARDED:
				return "forwarded";
			case FROM:
				return "from";
			case HOST:
				return "host";
			case HOST_OVERRIDE:
				return "hostoverride";
			case IF_MATCH:
				return "if-match";
			case IF_MODIFIED_SINCE:
				return "if-modified-since";
			case IF_NONE_MATCH:
				return "if-none-match";
			case IF_RANGE:
				return "if-range";
			case IF_UNMODIFIED_SINCE:
				return "if-unmodified-since";
			case KEEP_ALIVE:
				return "keep-alive";
			case LAST_EVENT_ID:
				return "last-event-id";
			case LAST_MODIFIED:
				return "last-modified";
			case LINK:
				return "link";
			case LOCATION:
				return "location";
			case MAX_FORWARDS:
				return "max-forwards";
			case ORIGIN:
				return "origin";
			case OVERWRITE:
				return "overwrite";
			case P3P:
				return "p3p";
			case PRAGMA:
				return "pragma";
			case PROXY_AUTHENTICATE:
				return "proxy-authenticate";
			case PROXY_AUTHORIZATION:
				return "proxy-authorization";
			case PROXY_CONNECTION:
				return "proxy-connection";
			case PUBLIC_KEY_PINS:
				return "public-key-pins";
			case RANGE:
				return "range";
			case REFERER:
				return "referer";
			case REFRESH:
				return "refresh";
			case RETRY_AFTER:
				return "retry-after";
			case SEC_WEBSOCKET_ACCEPT:
				return "sec-websocket-accept";
			case SEC_WEBSOCKET_KEY:
				return "sec-websocket-key";
			case SEC_WEBSOCKET_EXTENSIONS:
				return "sec-websocket-extensions";
			case SEC_WEBSOCKET_VERSION:
				return "sec-websocket-version";
			case SEC_WEBSOCKET_PROTOCOL:
				return "sec-websocket-protocol";
			case SERVER:
				return "server";
			case SET_COOKIE:
				return "set-cookie";
			case STRICT_TRANSPORT_SECURITY:
				return "strict-transport-security";
			case TRACEPARENT:
				return "traceparent";
			case TRACESTATE:
				return "tracestate";
			case TRAILER:
				return "trailer";
			case TRANSFER_ENCODING:
				return "transfer-encoding";
			case UPGRADE:
				return "upgrade";
			case USER_AGENT:
				return "user-agent";
			case VARY:
				return "vary";
			case VIA:
				return "via";
			case WARNING:
				return "warning";
			case WWW_AUTHENTICATE:
				return "www-authenticate";
			case X_CONTENT_TYPE_OPTIONS:
				return "x-content-type-options";
			case X_FORWARDED_FOR:
				return "x-forwarded-for";
			case X_FORWARDED_HOST:
				return "x-forwarded-host";
			case X_FORWARDED_PROTO:
				return "x-forwarded-proto";
			case X_FORWARDED_SERVER:
				return "x-forwarded-server";
			case X_FRAME_OPTIONS:
				return "x-frame-options";
			case X_POWERED_BY:
				return "x-powered-by";
			case X_SERVER:
				return "x-server";
			case X_XSS_PROTECTION:
				return "x-xss-protection";
		}

		// not found..
		kDebug(0, "missing switch case: {}", static_cast<std::underlying_type<Header>::type>(m_header));

		return "";
	}

	//-----------------------------------------------------------------------------
	DEKAF2_KHTTP_HEADER_CONSTEXPR_14
	operator KStringView() const
	//-----------------------------------------------------------------------------
	{
		return Serialize();
	}

	//-----------------------------------------------------------------------------
	DEKAF2_KHTTP_HEADER_CONSTEXPR_14
	bool empty() const
	//-----------------------------------------------------------------------------
	{
		return m_header == NONE;
	}

	//-----------------------------------------------------------------------------
	void clear()
	//-----------------------------------------------------------------------------
	{
		m_header = NONE;
		m_sHeader.reset();
	}

	//-----------------------------------------------------------------------------
	DEKAF2_KHTTP_HEADER_CONSTEXPR_14
	std::size_t Hash() const
	//-----------------------------------------------------------------------------
	{
		if (m_header == OTHER && m_sHeader)
		{
			return m_sHeader->Hash();
		}
		else
		{
			// make sure we spread across buckets..
			return kHash(static_cast<char>(m_header));
		}
	}

	//-----------------------------------------------------------------------------
	DEKAF2_KHTTP_HEADER_CONSTEXPR_14
	friend bool operator==(const KHTTPHeader& left, const KHTTPHeader& right)
	//-----------------------------------------------------------------------------
	{
		if (left.m_header != right.m_header)
		{
			return false;
		}

		if (left.m_header != KHTTPHeader::OTHER)
		{
			return true;
		}

		return (left.m_sHeader && right.m_sHeader &&
				*left.m_sHeader == *right.m_sHeader);
	}

	//-----------------------------------------------------------------------------
	template<typename T,
		typename std::enable_if<detail::is_kstringview_assignable<const T&, true>::value == true, int>::type = 0>
	friend bool operator==(const KHTTPHeader& left, const T& right)
	//-----------------------------------------------------------------------------
	{
		return left==KHTTPHeader(right);
	}

	//-----------------------------------------------------------------------------
	template<typename T,
	typename std::enable_if<detail::is_kstringview_assignable<const T&, true>::value == true, int>::type = 0>
	friend bool operator==(const T& left, const KHTTPHeader& right)
	//-----------------------------------------------------------------------------
	{
		return right==KHTTPHeader(left);
	}

	//-----------------------------------------------------------------------------
	DEKAF2_KHTTP_HEADER_CONSTEXPR_14
	static Header Parse(KStringView sHeader)
	//-----------------------------------------------------------------------------
	{
		switch (sHeader.CaseHash())
		{
			case ""_casehash:
				return NONE;
			case "Accept"_casehash:
				return ACCEPT;
			case "Accept-Charset"_casehash:
				return ACCEPT_CHARSET;
			case "Accept-Datetime"_casehash:
				return ACCEPT_DATETIME;
			case "Accept-Encoding"_casehash:
				return ACCEPT_ENCODING;
			case "Accept-Language"_casehash:
				return ACCEPT_LANGUAGE;
			case "Accept-Patch"_casehash:
				return ACCEPT_PATCH;
			case "Accept-Ranges"_casehash:
				return ACCEPT_RANGES;
			case "Access-Control-Allow-Credentials"_casehash:
				return ACCESS_CONTROL_ALLOW_CREDENTIALS;
			case "Access-Control-Allow-Headers"_casehash:
				return ACCESS_CONTROL_ALLOW_HEADERS;
			case "Access-Control-Allow-Methods"_casehash:
				return ACCESS_CONTROL_ALLOW_METHODS;
			case "Access-Control-Allow-Origin"_casehash:
				return ACCESS_CONTROL_ALLOW_ORIGIN;
			case "Access-Control-Expose-Headers"_casehash:
				return ACCESS_CONTROL_EXPOSE_HEADERS;
			case "Access-Control-Max-Age"_casehash:
				return ACCESS_CONTROL_MAX_AGE;
			case "Access-Control-Request-Headers"_casehash:
				return ACCESS_CONTROL_REQUEST_HEADERS;
			case "Access-Control-Request-Method"_casehash:
				return ACCESS_CONTROL_REQUEST_METHOD;
			case "Age"_casehash:
				return AGE;
			case "Allow"_casehash:
				return ALLOW;
			case "Alt-Svc"_casehash:
				return ALT_SVC;
			case "Authorization"_casehash:
				return AUTHORIZATION;
			case "Cache-Control"_casehash:
				return CACHE_CONTROL;
			case "Connection"_casehash:
				return CONNECTION;
			case "Content-Disposition"_casehash:
				return CONTENT_DISPOSITION;
			case "Content-Encoding"_casehash:
				return CONTENT_ENCODING;
			case "Content-Language"_casehash:
				return CONTENT_LANGUAGE;
			case "Content-Length"_casehash:
				return CONTENT_LENGTH;
			case "Content-Location"_casehash:
				return CONTENT_LOCATION;
			case "Content-MD5"_casehash:
				return CONTENT_MD5;
			case "Content-Range"_casehash:
				return CONTENT_RANGE;
			case "content-security-policy-report-only"_casehash:
				return CONTENT_SECURITY_POLICY_REPORT_ONLY;
			case "Content-Type"_casehash:
				return CONTENT_TYPE;
			case "Cookie"_casehash:
				return COOKIE;
			case "Cross-Origin-Embedder-Policy"_casehash:
				return CROSS_ORIGIN_EMBEDDER_POLICY;
			case "Cross-Origin-Opener-Policy"_casehash:
				return CROSS_ORIGIN_OPENER_POLICY;
			case "DAV"_casehash:
				return DAV;
			case "Date"_casehash:
				return DATE;
			case "Depth"_casehash:
				return DEPTH;
			case "Destination"_casehash:
				return DESTINATION;
			case "ETag"_casehash:
				return ETAG;
			case "Expect"_casehash:
				return EXPECT;
			case "Expires"_casehash:
				return EXPIRES;
			case "Forwarded"_casehash:
				return FORWARDED;
			case "From"_casehash:
				return FROM;
			case "Host"_casehash:
				return HOST;
			case "HostOverride"_casehash:
				return HOST_OVERRIDE;
			case "If-Match"_casehash:
				return IF_MATCH;
			case "If-Modified-Since"_casehash:
				return IF_MODIFIED_SINCE;
			case "If-None-Match"_casehash:
				return IF_NONE_MATCH;
			case "If-Range"_casehash:
				return IF_RANGE;
			case "If-Unmodified-Since"_casehash:
				return IF_UNMODIFIED_SINCE;
			case "Keep-Alive"_casehash:
				return KEEP_ALIVE;
			case "Last-Event-ID"_casehash:
				return LAST_EVENT_ID;
			case "Last-Modified"_casehash:
				return LAST_MODIFIED;
			case "Link"_casehash:
				return LINK;
			case "Location"_casehash:
				return LOCATION;
			case "Max-Forwards"_casehash:
				return MAX_FORWARDS;
			case "Origin"_casehash:
				return ORIGIN;
			case "Overwrite"_casehash:
				return OVERWRITE;
			case "P3P"_casehash:
				return P3P;
			case "Pragma"_casehash:
				return PRAGMA;
			case "Proxy-Authenticate"_casehash:
				return PROXY_AUTHENTICATE;
			case "Proxy-Authorization"_casehash:
				return PROXY_AUTHORIZATION;
			case "Proxy-Connection"_casehash:
				return PROXY_CONNECTION;
			case "Public-Key-Pins"_casehash:
				return PUBLIC_KEY_PINS;
			case "Range"_casehash:
				return RANGE;
			case "Referer"_casehash:
				return REFERER;
			case "Refresh"_casehash:
				return REFRESH;
			case "Retry-After"_casehash:
				return RETRY_AFTER;
			case "Sec-WebSocket-Accept"_casehash:
				return SEC_WEBSOCKET_ACCEPT;
			case "Sec-WebSocket-Key"_casehash:
				return SEC_WEBSOCKET_KEY;
			case "Sec-WebSocket-Extensions"_casehash:
				return SEC_WEBSOCKET_EXTENSIONS;
			case "Sec-WebSocket-Version"_casehash:
				return SEC_WEBSOCKET_VERSION;
			case "Sec-WebSocket-Protocol"_casehash:
				return SEC_WEBSOCKET_PROTOCOL;
			case "Server"_casehash:
				return SERVER;
			case "Set-Cookie"_casehash:
				return SET_COOKIE;
			case "Strict-Transport-Security"_casehash:
				return STRICT_TRANSPORT_SECURITY;
			case "Traceparent"_casehash:
				return TRACEPARENT;
			case "Tracestate"_casehash:
				return TRACESTATE;
			case "Trailer"_casehash:
				return TRAILER;
			case "Transfer-Encoding"_casehash:
				return TRANSFER_ENCODING;
			case "Upgrade"_casehash:
				return UPGRADE;
			case "User-Agent"_casehash:
				return USER_AGENT;
			case "Vary"_casehash:
				return VARY;
			case "Via"_casehash:
				return VIA;
			case "Warning"_casehash:
				return WARNING;
			case "WWW-Authenticate"_casehash:
				return WWW_AUTHENTICATE;
			case "X-Content-Type-Options"_casehash:
				return X_CONTENT_TYPE_OPTIONS;
			case "X-Forwarded-For"_casehash:
				return X_FORWARDED_FOR;
			case "X-Forwarded-Host"_casehash:
				return X_FORWARDED_HOST;
			case "X-Forwarded-Proto"_casehash:
				return X_FORWARDED_PROTO;
			case "X-Forwarded-Server"_casehash:
				return X_FORWARDED_SERVER;
			case "X-Frame-Options"_casehash:
				return X_FRAME_OPTIONS;
			case "X-Powered-By"_casehash:
				return X_POWERED_BY;
			case "X-Server"_casehash:
				return X_SERVER;
			case "x-xss-protection"_casehash:
				return X_XSS_PROTECTION;
		}

		// not found..
		return OTHER;

	} // Parse

	//-----------------------------------------------------------------------------
	/// create a string with correct HTTP date formatting
	static KString DateToString(KUnixTime tTime);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// read a date from a string with  HTTP date formatting
	static KUnixTime StringToDate(KStringView sTime);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// return the quality value for a parameter, in percent
	/// @param sContent the input string, including the ";q=" start of a quality value (it will be searched for)
	/// @param bRemoveQuality if true, the quality value and all spaces around it are removed
	/// from the input string. Defaults to false.
	/// @return Quality in percent. Default is 100.
	template<class String = KStringView>
	static uint16_t GetQualityValue(String& sContent, bool bRemoveQuality = false)
	//-----------------------------------------------------------------------------
	{
		auto iQualPos = sContent.find(";q=");

		uint16_t iPercent { 100 };

		if (iQualPos != npos)
		{
			iPercent = CalcQualityValue(sContent, iQualPos+3);

			if (bRemoveQuality)
			{
				while (iQualPos > 0 && sContent[iQualPos-1] == ' ')
				{
					--iQualPos;
				}

				sContent.erase(iQualPos, String::npos);
			}
		}

		return iPercent;
	}

	//-----------------------------------------------------------------------------
	/// return the quality value for a string, iStartPos points to first character of a fixed number, like "0.81"
	/// @param sContent the input string, with or without the ";q=" start of a quality value
	/// @param iStartPos the first position of a fixed number like "0.81" that is returned as the quality percent
	static uint16_t CalcQualityValue(KStringView sContent, KStringView::size_type iStartPos = 0);
	//-----------------------------------------------------------------------------

	//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
	/// value type for a container of string/quality pairs
	template<class String = KStringView>
	struct QualVal
	//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
	{
		QualVal() = default;
		QualVal(String sValue, KStringView sQuality)
		: sValue(std::move(sValue))
		, iQuality(CalcQualityValue(sQuality))
		{
		}
		// the adaptor for kSplit
		QualVal(KStringViewPair Pair)
		: QualVal(Pair.first, Pair.second)
		{
		}

		operator String&()             { return sValue;   }
		operator const String&() const { return sValue;   }
		operator uint16_t()      const { return iQuality; }

		String   sValue;
		uint16_t iQuality;

	}; // QualVal

	//-----------------------------------------------------------------------------
	/// split a string in a (stable) sorted vector of string/quality pairs - better quality comes first
	/// @param sContent the input string, may contain multiple comma separated values and their quality,
	/// like "deflate, gzip;q=1.0, *;q=0.5"
	/// @param bSort if true container is stable sorted by quality descending. Default is true
	/// @return a (sorted) container of string/quality pairs
	template<class String = KStringView, typename T = std::vector<QualVal<String>>>
	static T Split(KStringView sContent, bool bSort = true)
	//-----------------------------------------------------------------------------
	{
		T Container;

		kSplit(Container, sContent, ",", ";q=");

		if (bSort)
		{
			std::stable_sort(Container.begin(), Container.end(),
							 [](const typename T::value_type& left, const typename T::value_type& right)
			{
				return left.iQuality > right.iQuality;
			});
		}

		return Container;
	}

	//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
	class Range
	//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
	{
	//------
	public:
	//------

		Range() = default;
		Range(uint64_t iStart, uint64_t iEnd) : m_iStart(iStart), m_iEnd(iEnd) {}

		uint64_t  GetStart() const { return m_iStart;          }
		uint64_t  GetEnd()   const { return m_iEnd;            }
		uint64_t  GetSize()  const { return (m_iEnd - m_iStart) + 1; }

		void SetStart(uint64_t iStart) { m_iStart = iStart;    }
		void SetEnd  (uint64_t iEnd  ) { m_iEnd   = iEnd;      }

	//------
	private:
	//------

		uint64_t  m_iStart { 0 };
		uint64_t  m_iEnd   { 0 };

	}; // Range

	/// Split the value of a Range header into its ranges, limited to the size of the
	/// resource. The positions are digits only (RFC 9110 14.1.2), and the ranges must not
	/// overlap.
	/// @param sContent the value of the Range header
	/// @param iResourceSize the size of the resource
	/// @param bThrow throw a KHTTPError with status 416 for ranges that are not valid, or
	/// that the resource cannot satisfy. Without it these give no ranges, like a header that
	/// is ignored.
	/// @return the ranges. None for an empty header, and for a range unit other than
	/// "bytes", which has to be ignored (RFC 9110 14.2).
	static std::vector<Range> GetRanges(KStringView sContent, uint64_t iResourceSize, bool bThrow = false);

//------
private:
//------

	Header m_header { NONE };
	std::unique_ptr<KString> m_sHeader;

}; // KHTTPHeader

//-----------------------------------------------------------------------------
DEKAF2_KHTTP_HEADER_CONSTEXPR_14
DEKAF2_PUBLIC
bool operator!=(const KHTTPHeader& left, const KHTTPHeader& right)
//-----------------------------------------------------------------------------
{
	return !operator==(left, right);
}

//-----------------------------------------------------------------------------
template<typename T,
	typename std::enable_if<detail::is_kstringview_assignable<const T&, true>::value == true, int>::type = 0>
bool operator!=(const KHTTPHeader& left, const T& right)
//-----------------------------------------------------------------------------
{
	return left!=KHTTPHeader(right);
}

//-----------------------------------------------------------------------------
template<typename T,
typename std::enable_if<detail::is_kstringview_assignable<const T&, true>::value == true, int>::type = 0>
bool operator!=(const T& left, const KHTTPHeader& right)
//-----------------------------------------------------------------------------
{
	return right!=KHTTPHeader(left);
}

DEKAF2_NAMESPACE_END

namespace DEKAF2_FORMAT_NAMESPACE
{

template <>
struct formatter<DEKAF2_PREFIX KHTTPHeader::Header> : formatter<string_view>
{
	template <typename FormatContext>
	auto format(const DEKAF2_PREFIX KHTTPHeader::Header& Header, FormatContext& ctx) const
	{
		return formatter<string_view>::format(DEKAF2_PREFIX KHTTPHeader(Header).Serialize(), ctx);
	}
};

template <>
struct formatter<DEKAF2_PREFIX KHTTPHeader> : formatter<string_view>
{
	template <typename FormatContext>
	auto format(const DEKAF2_PREFIX KHTTPHeader& Header, FormatContext& ctx) const
	{
		return formatter<string_view>::format(Header.Serialize(), ctx);
	}
};

} // end of namespace DEKAF2_FORMAT_NAMESPACE

namespace std
{
	/// provide a std::hash for KHTTPHeader
	template<> struct hash<DEKAF2_PREFIX KHTTPHeader>
	{
		DEKAF2_KHTTP_HEADER_CONSTEXPR_14
		std::size_t operator()(const DEKAF2_PREFIX KHTTPHeader& header) const noexcept
		{
			return header.Hash();
		}
	};

} // end of namespace std

DEKAF2_NAMESPACE_BEGIN

//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
class DEKAF2_PUBLIC KHTTPHeaders : public KErrorBase
//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{

//------
public:
//------

	using KHeaderMap = KProps<KHTTPHeader, KString, /*Sequential =*/ true, /*Unique =*/ false>; // case insensitive map for header info

	//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
	/// the limits for one received header block, a value of 0 means unlimited. They
	/// apply to HTTP/1.1, HTTP/2 and HTTP/3 alike: on HTTP/2 and HTTP/3 the pseudo
	/// header fields count as fields, and each block of a response - an interim
	/// response, the final response - is counted on its own.
	/// @see @ref http_header_limits "HTTP Header Limits"
	struct Limits
	//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
	{
		/// the maximum length of one field, counted as name plus value. On HTTP/1.1
		/// it is also the maximum length of a header line as read, and of the status
		/// line of a response.
		std::size_t iMaxFieldLength { 0 };
		/// the maximum number of fields
		std::size_t iMaxFieldCount  { 0 };
		/// the maximum size of the block, counted as RFC 9113 section 6.5.2 and RFC 9114
		/// section 4.2.2 define it: the sum over all fields of name length plus value
		/// length plus 32. On HTTP/1.1 a dropped line that is no valid field counts with
		/// its length plus 32.
		std::size_t iMaxSectionSize { 0 };
	};

	/// the default limits for requests received by a server
	static constexpr Limits DefaultRequestLimits  {  8 * 1024, 500,  64 * 1024 };
	/// the default limits for responses received by a client
	static constexpr Limits DefaultResponseLimits { 64 * 1024, 500, 256 * 1024 };

	/// the reason why a received header block was rejected
	enum ParseError : uint8_t
	{
		NoError,                 ///< the block was not rejected
		Incomplete,              ///< the input ended before the block was complete: the connection closed or a read timed out
		StartLineTooLong,        ///< the request line or the status line exceeded its limit
		FieldTooLong,            ///< a field exceeded Limits::iMaxFieldLength
		TooManyFields,           ///< the block had more fields than Limits::iMaxFieldCount
		SectionTooLarge,         ///< the block exceeded Limits::iMaxSectionSize
		TooManyInterimResponses, ///< a response had more than 16 1xx interim responses
		Malformed                ///< the block or its start line was malformed, the error text names the cause
	};

	//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
	/// counts the fields of one received header block and checks them against
	/// the Limits - HTTP/1.1, HTTP/2 and HTTP/3 use the same counter
	class DEKAF2_PUBLIC Counter
	//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
	{

	//------
	public:
	//------

		/// construct with the limits to check
		explicit Counter(const Limits& Limits) noexcept : m_Limits(Limits) {}

		//-----------------------------------------------------------------------------
		/// adds a field to the block
		/// @param sName the field name
		/// @param sValue the field value
		/// @return false if a limit is exceeded, GetParseError() then names it
		bool Add(KStringView sName, KStringView sValue) noexcept;
		//-----------------------------------------------------------------------------

		//-----------------------------------------------------------------------------
		/// adds bytes to the value of the last added field, as an HTTP/1.1
		/// continuation line does
		/// @param iSize the number of bytes added to the value
		/// @return false if a limit is exceeded, GetParseError() then names it
		bool Extend(std::size_t iSize) noexcept;
		//-----------------------------------------------------------------------------

		//-----------------------------------------------------------------------------
		/// counts a line that is dropped because it is no valid field, as on HTTP/1.1
		/// a line without a colon, toward the section size: with its length plus 32,
		/// as a field would count. The field count does not change.
		/// @param iLength the length of the dropped line
		/// @return false if a limit is exceeded, GetParseError() then names it
		bool AddDropped(std::size_t iLength) noexcept;
		//-----------------------------------------------------------------------------

		//-----------------------------------------------------------------------------
		/// starts the count of a new header block with the same limits
		void clear() noexcept;
		//-----------------------------------------------------------------------------

		//-----------------------------------------------------------------------------
		/// returns the first limit that was exceeded, or NoError
		ParseError GetParseError() const noexcept { return m_ParseError; }
		//-----------------------------------------------------------------------------

		//-----------------------------------------------------------------------------
		/// returns an error text that names the exceeded limit and the size that
		/// exceeded it, or an empty string if no limit was exceeded
		KString GetErrorText() const;
		//-----------------------------------------------------------------------------

		//-----------------------------------------------------------------------------
		/// returns the number of fields added
		std::size_t GetFieldCount() const noexcept { return m_iFieldCount; }
		//-----------------------------------------------------------------------------

		//-----------------------------------------------------------------------------
		/// returns the size of the block as counted for Limits::iMaxSectionSize
		std::size_t GetSectionSize() const noexcept { return m_iSectionSize; }
		//-----------------------------------------------------------------------------

		//-----------------------------------------------------------------------------
		/// returns the limits
		const Limits& GetLimits() const noexcept { return m_Limits; }
		//-----------------------------------------------------------------------------

	//------
	private:
	//------

		bool Check() noexcept;
		bool SetParseError(ParseError Error, std::size_t iSize) noexcept;

		Limits      m_Limits;
		std::size_t m_iFieldCount  { 0 };
		std::size_t m_iSectionSize { 0 };
		std::size_t m_iFieldLength { 0 }; // of the last added field
		std::size_t m_iErrorSize   { 0 }; // the size that exceeded the limit
		ParseError  m_ParseError   { NoError };

	}; // Counter

	//-----------------------------------------------------------------------------
	/// parses from Stream into headers
	/// @param Stream the input stream
	/// @param Limits the limits for the header block, default DefaultRequestLimits
	/// @param bStrict fail on every line that is no valid HTTP field: whitespace between
	/// a header name and its colon (mandatory for HTTP requests, RFC 9112 5.1), a line
	/// without a colon, a name that is no token, whitespace before the first field and
	/// continuation lines (obsolete line folding). Use it for HTTP requests: a proxy in
	/// front may have read such a line differently, and diverging views of the message
	/// framing open a request smuggling desync. In lenient mode, for responses and MIME
	/// headers, such lines are dropped or trimmed, names may contain all visible ASCII
	/// characters as in mail headers, and continuation lines are appended to the
	/// previous field.
	bool Parse(KInStream& Stream, const Limits& Limits = DefaultRequestLimits, bool bStrict = false);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// returns the reason why the last Parse() failed, or NoError
	ParseError GetParseError() const { return m_ParseError; }
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// sets the reason and the error text of a rejected header block - for the
	/// protocols that fill the headers themselves (HTTP/2, HTTP/3)
	/// @return always false
	bool SetParseError(ParseError Error, KStringViewZ sError);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// sets the reason and the error text from a counter that exceeded a limit
	/// @return always false
	bool SetParseError(const Counter& Counter);
	//-----------------------------------------------------------------------------

	/// what Serialize() does with a header whose value contains a CR or LF
	enum LineBreakAction
	{
		DropHeader,  ///< the header is not written, all others are
		ReturnError  ///< Serialize() fails with EINVAL, and Error() names the header
	};

	//-----------------------------------------------------------------------------
	/// serializes from headers into Stream
	/// @param Stream the output stream
	/// @param OnLineBreak what to do with a header whose value contains a CR or LF, default DropHeader
	bool Serialize(KOutStream& Stream, LineBreakAction OnLineBreak = DropHeader) const;
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// returns true if sValue contains a CR or LF - written into a header line, it would end
	/// the line early and let the remainder pass as further headers
	DEKAF2_NODISCARD
	static bool HasLineBreak(KStringView sValue)
	//-----------------------------------------------------------------------------
	{
		return sValue.find_first_of(detail::kLineBreaksSet) != KStringView::npos;
	}

	//-----------------------------------------------------------------------------
	/// clear all headers
	void clear();
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// returns the content type
	const KMIME& ContentType() const;
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// returns the character set
	const KString& Charset() const;
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	bool HasKeepAlive() const;
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// strictly parse a Content-Length header value per RFC 7230 3.3.2 (1*DIGIT).
	/// Returns the value, or -1 if empty, not all digits, or out of the range of
	/// a signed std::streamsize. Does NOT accept a sign, whitespace or trailing
	/// characters - unlike the general purpose KStringView::UInt64().
	static std::streamsize ParseContentLength(KStringView sValue) noexcept;
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// returns -1 for chunked content, 0 for no content, > 0 = size of content
	std::streamsize ContentLength() const;
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	bool HasContent(KHTTPMethod Method) const;
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	std::vector<KHTTPHeader::Range> GetRanges(uint64_t iResourceSize) const;
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// The ranges of a resource that these request headers ask for: evaluates the headers
	/// Range and If-Range. To be called for a GET request only, ranges are defined for no
	/// other method (RFC 9110 14.2).
	/// @param iResourceSize the size of the resource
	/// @param tLastModified the time that the response tells in its header Last-Modified - not
	/// ok() if it tells none
	/// @param sETag the entity tag that the response tells in its header ETag, empty if it
	/// tells none
	/// @return the ranges to send as a partial response. None if the whole resource is the
	/// response: without a Range header, with a range unit that is not understood, or with
	/// an If-Range header that does not match the time or the entity tag.
	/// Throws a KHTTPError with status 416 for ranges that are not valid or that the
	/// resource cannot satisfy.
	std::vector<KHTTPHeader::Range> GetRequestedRanges(uint64_t iResourceSize, KUnixTime tLastModified = KUnixTime(), KStringView sETag = KStringView{}) const;
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// adds a request header name to the Vary header of a response, unless it is
	/// already listed or Vary is *
	/// @param Header the request header that the response depends on
	void AddVary(const KHTTPHeader& Header);
	//-----------------------------------------------------------------------------

	struct BasicAuthParms
	{
		KString sUsername;
		KString sPassword;

		operator bool() const { return !sUsername.empty(); }
	};

	//-----------------------------------------------------------------------------
	/// decodes, if existing, a Basic Authentication header and returns the clear text
	/// username and password
	BasicAuthParms GetBasicAuthParms() const;
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// return the HTTP version
	KHTTPVersion GetHTTPVersion() const
	//-----------------------------------------------------------------------------
	{
		return m_HTTPVersion;
	}

	//-----------------------------------------------------------------------------
	/// set the HTTP version
	void SetHTTPVersion(KHTTPVersion Version)
	//-----------------------------------------------------------------------------
	{
		m_HTTPVersion = Version;
	}

	//-----------------------------------------------------------------------------
	/// static method to return a basic auth user/pass struct from an input string (including the leading "Basic ")
	static BasicAuthParms DecodeBasicAuthFromString(KStringView sInput);
	//-----------------------------------------------------------------------------

//------
public:
//------

	KHeaderMap Headers;

//------
protected:
//------

	//-----------------------------------------------------------------------------
	void SplitContentType() const;
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// resets the reason of a failed parse, at the start of a new parse
	void ClearParseError() { m_ParseError = NoError; }
	//-----------------------------------------------------------------------------

//------
private:
//------

	// we store the http version here as it is a shared property
	// of request and response headers
	KHTTPVersion    m_HTTPVersion;
	mutable KString m_sCharset;
	mutable KMIME   m_sContentType;
	ParseError      m_ParseError { NoError };

}; // KHTTPHeaders

//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// analyses KHTTPHeaders to find out about trustworthy information in FORWARDED, X-FORWARDED-FOR,
/// X-FORWARDED-HOST, X-FORWARDED-PROTO, X-FORWARDED-SERVER, X-SERVER
class DEKAF2_PUBLIC KHTTPTrustedRemoteEndpoint
//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{

//------
public:
//------

	KHTTPTrustedRemoteEndpoint() = default;

	explicit
	KHTTPTrustedRemoteEndpoint(
		const KHTTPHeaders&            Headers,
		uint16_t                       iTrustedProxyCount = 0
	);

	KHTTPTrustedRemoteEndpoint(
		const KHTTPHeaders&            Headers,
		const std::vector<KIPNetwork>& TrustedProxies
	);

	/// returns the trusted remote endpoint
	const KTCPEndPoint& GetRemoteEndpoint() const
	{
		return m_RemoteEndpoint;
	}

	/// returns the trusted remote protocol
	url::KProtocol GetRemoteProto() const
	{
		return m_RemoteProto;
	}

	/// returns the trusted original requester's host header in the Forwarded or X-Forwarded-Host header
	const KTCPEndPoint& GetRemoteHost() const
	{
		return m_RemoteHost;
	}

	/// returns the most remote trusted proxy found in the headers
	const KIPAddress& GetRemoteProxy() const
	{
		return m_RemoteProxy;
	}

// *********************************** INPUT *************************************

	/// set direct upstream's or downstream's endpoint
	void SetRemoteEndpoint(KTCPEndPoint EndPoint)
	{
		m_DirectEndpoint = std::move(EndPoint);
	}

	/// set trusted proxy count
	/// @param iTrustedProxyCount count of trusted proxies in front of this server -
	/// better use the SetTrustedProxies() method to give trust to proxies by their IP address
	void SetTrustedProxyCount(uint16_t iTrustedProxyCount)
	{
		m_iTrustedProxyCount = iTrustedProxyCount;
	}

	/// set trusted proxies by their IP addresses
	/// @param TrustedProxies  ist of proxies by address that are trusted by this server -
	/// this overrides any iTrustedProxyCount setting
	void SetTrustedProxies(const std::vector<KIPNetwork>& TrustedProxies)
	{
		m_TrustedProxies = TrustedProxies.empty() ? nullptr : &TrustedProxies;
	}

	/// check and parse Headers
	bool Analyze(const KHTTPHeaders::KHeaderMap& Headers) noexcept;

	void clear() noexcept;
//------
private:
//------

	static KString  GetConcatenatedHeaders  (const KHTTPHeader& HeaderName, const KHTTPHeaders::KHeaderMap& Headers) noexcept;
	static uint16_t GetAndRemovePortnumber  (KStringView& sAddress) noexcept;
	bool            IsTrustedProxy          (const KIPAddress& IP, uint16_t iAddresses) const noexcept;

	/// for incoming requests we need the domain and port of the direct upstream
	KTCPEndPoint       m_DirectEndpoint;
	/// for outgoing HTTPS CONNECT and proxied HTTP requests we need the domain and port
	/// of the target server,
	/// for incoming requests: the domain and port of the remote endpoint, from FORWARD or X_FORWARDED_FOR header
	KTCPEndPoint       m_RemoteEndpoint;
	/// for incoming requests: the protocol schema - from FORWARD or X-FORWARDED-PROTO header
	/// (this is not the protocol used on the direct connection to upstream)
	url::KProtocol     m_RemoteProto;
	/// for incoming requests: the original host header - from trusted FORWARD or X-FORWARDED-HOST headers
	KTCPEndPoint       m_RemoteHost;
	/// for incoming requests: the most remote trusted incoming proxy
	KIPAddress         m_RemoteProxy;

	/// the list of trusted proxies in front of us
	const std::vector<KIPNetwork>* m_TrustedProxies { nullptr };
	/// count of trusted proxies in front of us if m_TrustedProxies is empty
	uint16_t           m_iTrustedProxyCount { 0 };

}; // KHTTPTrustedRemoteEndpoint


/// @}

DEKAF2_NAMESPACE_END
