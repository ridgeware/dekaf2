/*
 //
 // DEKAF(tm): Lighter, Faster, Smarter (tm)
 //
 // Copyright (c) 2022, Ridgeware, Inc.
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

#include "kurl.h"
#include <dekaf2/core/init/kdefinitions.h>
#include <dekaf2/core/init/dekaf2.h>
#include <dekaf2/core/strings/kstring.h>
#include <dekaf2/core/strings/kstringview.h>
#include <dekaf2/io/streams/kstream.h>
#include <dekaf2/core/errors/kexception.h>
#include <dekaf2/core/strings/ksplit.h>
#include <dekaf2/http/client/kwebclient.h>
#if DEKAF2_HAS_NGHTTP3
	#include <dekaf2/net/quic/kquicconnection.h>
#endif
#include <dekaf2/data/xml/kxml.h>
#include <dekaf2/data/json/kndjson.h>
#include <dekaf2/crypto/encoding/kencode.h>
#include <dekaf2/crypto/auth/kawsauth.h>
#include <dekaf2/threading/execution/kparallel.h>
#include <dekaf2/io/streams/kmodifyingstreambuf.h>
#include <dekaf2/net/address/kresolve.h>
#include <dekaf2/net/tls/ktlscontext.h>
#include <dekaf2/system/filesystem/kfilesystem.h>

using namespace DEKAF2_NAMESPACE_NAME;

//-----------------------------------------------------------------------------
inline bool kurl::BaseRequest::HasFlag(enum Flags flag) const
//-----------------------------------------------------------------------------
{
	return (Flags & flag) != 0;
}

//-----------------------------------------------------------------------------
inline void kurl::BaseRequest::SetFlag(enum Flags flag)
//-----------------------------------------------------------------------------
{
	Flags |= flag;
}

//-----------------------------------------------------------------------------
kurl::kurl ()
//-----------------------------------------------------------------------------
{
	KInit(true) // we want a signal handler thread
		.SetName(s_sProjectName)
		.SetMultiThreading(false)
		.SetOnlyShowCallerOnJsonError();

	m_CLI
		.Throw()
		.SetBriefDescription("dekaf2 based HTTP query tool")
		.SetAdditionalArgDescription("<URL>");

	m_CLI
		.Option(":,next")
		.Help("open next config section")
	([&]()
	{
		m_RequestList.Add(std::move(BuildMRQ));
		BuildMRQ.clear();
	});

	m_CLI
		.Option("i,include")
		.Help("show http response headers in output")
	([&]()
	{
		BuildMRQ.SetFlag(Flags::RESPONSE_HEADERS);
	});

	m_CLI
		.Option("k,insecure")
		.Help("do not verify TLS certificates")
	([&]()
	{
		BuildMRQ.SetFlag(Flags::INSECURE_CERTS);
	});

	m_CLI
		.Option("p,pretty")
		.Help("pretty print XML or JSON data")
	([&]()
	{
		BuildMRQ.SetFlag(Flags::PRETTY);
	});

	m_CLI
		.Option("v,verbose")
		.Help("verbose status output")
	([&]()
	{
		BuildMRQ.SetFlag(Flags::VERBOSE | Flags::REQUEST_HEADERS | Flags::RESPONSE_HEADERS);
	});

	m_CLI
		.Option("K,config")
		.Type(KOptions::ArgTypes::File)
		.Help("specify file to read kurl arguments from")
	([&](KStringViewZ sArg)
	{
		// load defaults first
		LoadConfig();
		m_CLI.ParseFile(sArg);
	});

	m_CLI
		.Option("q,disable")
		.Help("do not read kurlrc")
		.Set(m_bLoadDefaultConfig, false);

	m_CLI
		.Option("s,silent")
		.Help("quiet (silent) operation")
	([&]()
	{
		BuildMRQ.SetFlag(Flags::QUIET);
	});

	m_CLI
		.Option("u,user <USER:PASS>", "username and password")
		.Help("set username and password for the request, for either basic authentication or AWS type authorization")
	([&](KStringViewZ sUserPass)
	{
		auto Pieces = sUserPass.Split(":");
		if (Pieces.size() != 2)
		{
			throw KOptions::Error("user option must have username and password concatenated by a colon");
		}
		BuildMRQ.sUsername = Pieces[0];
		BuildMRQ.sPassword = Pieces[1];
	});

	m_CLI
		.Option("aws-sigv4 <provider1[:provider2\n            [:region[:service]]]>")
		.Help("set authorization with AWS signature type 4 (requires ID and key set with -u,user). "
			  "provider1 = aws,goog,osc,.., "
			  "provider2 = amz,goog,osc, "
			  "region = e.g. us-west-1, "
			  "service = e.g. translate. "
			  "region and service will be deduced from the URL if missing.")
		.Set(BuildMRQ.sAWSProvider);

	m_CLI
		.Option("basic")
		.Hidden();
//		.Help("force basic authentication for username/password set with -u, --user (default anyway)");

	m_CLI
		.Option("V,version")
		.Help("show version information")
		.Final()
	([&]()
	{
		ShowVersion();
	});

	m_CLI
		.Option("X,request <method>", "request method")
		.Help(kFormat("set request method ({}), default = GET", KHTTPMethod::REQUEST_METHODS))
	([&](KStringViewZ sMethod)
	{
		BuildMRQ.Method = sMethod.ToUpperASCII();

		if (!BuildMRQ.Method.Serialize().In(KHTTPMethod::REQUEST_METHODS))
		{
			throw KOptions::WrongParameterError(kFormat("invalid request method '{}', legal ones are: {}", sMethod, KHTTPMethod::REQUEST_METHODS));
		}

		BuildMRQ.bMethodExplicitlySet = true;
	});

	m_CLI
		.Option("I,head")
		.Help("issue a HEAD request")
		.Set(BuildMRQ.Method, KHTTPMethod(KHTTPMethod::HEAD))
		.Set(BuildMRQ.bMethodExplicitlySet, true);

	m_CLI
		.Option("G,get")
		.Help("issue a GET request, even if there is request data")
		.Set(BuildMRQ.Method, KHTTPMethod(KHTTPMethod::GET))
		.Set(BuildMRQ.bMethodExplicitlySet, true);

	m_CLI
		.Option("d,data,data-ascii <content>", "request body")
		.Help("add content as HTML form, or with prefixed @ take contents of file")
	([&](KStringViewZ sArg)
	{
		AddRequestData(sArg, true, true);
	});

	m_CLI
		.Option("data-binary <content>", "request body")
		.Help("add unconverted, binary content, or with prefixed @ take contents of file")
	([&](KStringViewZ sArg)
	{
		AddRequestData(sArg, false, true);
	});

	m_CLI
		.Option("data-raw <content>", "request body")
		.Help("add content as HTML form, do not treat prefixed @ as file")
	([&](KStringViewZ sArg)
	{
		AddRequestData(sArg, true, false);
	});

	m_CLI
		.Option("H,header <key:value>", "request header with key:value")
		.Help("add HTTP header to the request (can be used multiple times)"
			  " or load a file with @filename with one header per line")
	([&](KStringViewZ sHeaderOrFile)
	{
		if (sHeaderOrFile.front() == '@')
		{
			auto sHeaderFile = sHeaderOrFile;
			sHeaderFile.TrimLeft('@');

			KString sHeaders;

			if (!kAppendAll (sHeaderFile, sHeaders))
			{
				throw KOptions::WrongParameterError(kFormat("invalid filename: {}", sHeaderFile));
			}

			for (auto sHeader : sHeaders.Split("\n"))
			{
				auto Pair = kSplitToPair (sHeader, ":");
				if (!Pair.first.empty())
				{
					BuildMRQ.Headers.insert ({Pair.first, Pair.second});
				}
			}
		}
		else
		{
			auto Pair = kSplitToPair (sHeaderOrFile, ":");
			if (!Pair.first.empty())
			{
				// use a pre-C++17-safe insert_or_assign
				auto p = BuildMRQ.Headers.insert ({Pair.first, Pair.second});
				if (!p.second)
				{
					p.first->second = Pair.second;
				}
			}
		}
	});

	m_CLI
		.Option("referer,referrer <referrer>", "referrer URL")
		.Help("set refer(r)er header for the request")
	([&](KStringViewZ sReferer)
	{
		if (BuildMRQ.Headers.insert ({KHTTPHeader(KHTTPHeader::REFERER).Serialize(), sReferer}).second == false)
		{
			throw KOptions::Error("referer header already set");
		}
	});

	m_CLI
		.Option("A,user-agent <useragent>", "user agent string")
		.Help("set user agent header for the request")
	([&](KStringViewZ sUserAgent)
	{
		if (BuildMRQ.Headers.insert ({KHTTPHeader(KHTTPHeader::USER_AGENT).Serialize(), sUserAgent}).second == false)
		{
			throw KOptions::Error("user agent header already set");
		}
	});

	m_CLI
		.Option("close")
		.Help("set Connection: Close header, and disconnect after RX")
	([&]()
	{
		if (BuildMRQ.Headers.insert ({"Connection", "close"}).second == false)
		{
			throw KOptions::Error("Connection header already set");
		}
		BuildMRQ.SetFlag(Flags::CONNECTION_CLOSE);
	});

	m_CLI
		.Option("progress <Wheel|Bar>")
		.MinArgs(0).MaxArgs(1)
		.Help("show progress either as spinning wheel (default), or as a progress bar")
	([&](KOptions::ArgList& Commands)
	{
		if (Commands.empty())
		{
			m_Progress.SetType(Progress::None);
		}
		else if (Commands.pop().ToLower() == "wheel")
		{
			m_Progress.SetType(Progress::Wheel);
		}
		else
		{
			m_Progress.SetType(Progress::Bar);
		}
	});

	m_CLI
		.Option("stats")
		.Help("show statistics")
		.Set(m_Config.bShowStats, true);

	m_CLI
		.Option("timeout,to <n>")
		.MinArgs(1).MaxArgs(1)
		.Type(KOptions::ArgTypes::Unsigned)
		.Range(0, 1000000)
		.Help("timeout in seconds, default 5")
	([&](KStringViewZ sArg)
	{
		BuildMRQ.iSecondsTimeout = sArg.UInt64();
	});

	m_CLI
		.Option("repeat <n>")
		.MinArgs(1).MaxArgs(1)
		.Type(KOptions::ArgTypes::Unsigned)
		.Help("repeat request <n> times (and show statistics)")
	([&](KStringViewZ sArg)
	{
		m_Config.iRepeat    = sArg.UInt64();
		m_Config.bShowStats = true;
	});

	m_CLI
		.Option("resolve <hostname:IP-address>")
		.MinArgs(1).MaxArgs(1)
		.Help("resolves <hostname> in the URLs to the given IP address, use it to satisfy SNI in test setups")
	([&](KStringViewZ sArg)
	{
		auto iPos = sArg.find(':');
		if (iPos == KStringView::npos)
		{
			throw KOptions::Error("need hostname:IP-address combination");
		}
		KResolve::AddKnownHostAddress(sArg.ToView(0, iPos), sArg.ToView(iPos+1));
	});

	m_CLI
		.Option("Z,parallel <n>")
		.MinArgs(1).MaxArgs(1)
		.Range(1, 10000)
		.Type(KOptions::ArgTypes::Unsigned)
		.Help("send <n> parallel requests")
		.Set(m_Config.iParallel);

	m_CLI
		.Option("m,mime <MIME>", "request MIME type")
		.Help("set MIME type for the request")
		.Set(BuildMRQ.sRequestMIME);

	m_CLI
		.Option("o,output <file>", "output file name")
		.Help("set output file name for the request")
	([&](KStringViewZ sFile)
	{
		BuildMRQ.AddOutput(sFile);
	});

	m_CLI
		.Option("O")
		.Help("sets output file name to last path part of the URL")
	([&]()
	{
		BuildMRQ.AddOutput(sOutputToLastPathComponent);
	});

	m_CLI
		.Option("b,cookie <data|filename>")
		.Help("sets cookies as if sent by the server with set-cookie. If value does not contain a '=' "
			  "it is supposed to be a filename in netscape cookie format to load")
	([&](KStringViewZ sCookie)
	{
		BuildMRQ.SetFlag(Flags::ALLOW_SET_COOKIE);

		if (sCookie.find('=') == KStringViewZ::npos)
		{
			if (!sCookie.empty())
			{
				// treat this as a file name
				if (!kFileExists(sCookie))
				{
					throw KOptions::Error(kFormat("cookie file does not exist: {}", sCookie));
				}
				BuildMRQ.sLoadCookieJar = sCookie;
			}
		}
		else
		{
			// TBD treat this as a literal set-cookie request
			throw KOptions::Error(kFormat("set-cookie not yet implemented: {}", sCookie));
		}
	});

	m_CLI
		.Option("c,cookie-jar <filename>")
		.Help("saves cookies sent by the server with set-cookie in netscape cookie format")
	([&](KStringViewZ sCookieJar)
	{
		BuildMRQ.SetFlag(Flags::ALLOW_SET_COOKIE);
		BuildMRQ.sStoreCookieJar = sCookieJar;
	});

	m_CLI
		.Option("compressed")
		.Help("requests compressed response (with default compressors - this is the default with kurl")
		// empty method string means default compressors
		.Set(BuildMRQ.sRequestCompression, "");

	m_CLI
		.Option("compression <method>", "requested compression")
		.Help(kFormat("set accepted compressions/encodings ({}), or - for no compression",
					  KHTTPCompression::GetImplementedCompressors()))
		.Set(BuildMRQ.sRequestCompression);

	m_CLI
		.Option("no-compressed,no-compression,\n uncompressed")
		.Help("do not request a compressed response")
		.Set(BuildMRQ.sRequestCompression, "-");

#ifdef DEKAF2_HAS_UNIX_SOCKETS
	m_CLI
		.Option("unix-socket <socket path>", "path to unix socket")
		.Type(KOptions::ArgTypes::Socket)
		.Help("use <socket path> to connect to unix domain socket. Use 'localhost' as domain name in the URL.")
		.Set(BuildMRQ.sUnixSocket);
#endif

	m_CLI
		.Option("url <URL>", "requested URL")
		.Help("set requested URL")
	([&](KStringViewZ sURL)
	{
		KURL URL(sURL);

		if (URL.Protocol == url::KProtocol::UNDEFINED)
		{
			kDebug(2, "no protocol specified - assuming HTTP");
			URL.Protocol = url::KProtocol::HTTP;
		}

		BuildMRQ.AddURL(std::move(URL));
	});

	m_CLI
		.Option("sim <file>", "input file name")
		.Help("input <file> used as server response")
		.Type(KOptions::ArgTypes::File)
	([&](KStringViewZ sFile)
	{
		BuildMRQ.AddURL(kFormat("file://{}", kNormalizePath(sFile)));
	});

	m_CLI
		.Option("v4,ipv4")
		.Help("force IPv4 connection")
	([&]()
	{
		if (BuildMRQ.HasFlag(FORCE_IPV6))
		{
			throw KOptions::Error("--ipv4 and --ipv6 options are mutually exclusive");
		}
		BuildMRQ.SetFlag(Flags::FORCE_IPV4);
	});

	m_CLI
		.Option("v6,ipv6")
		.Help("force IPv6 connection")
	([&]()
	{
		if (BuildMRQ.HasFlag(FORCE_IPV4))
		{
			throw KOptions::Error("--ipv4 and --ipv6 options are mutually exclusive");
		}
		BuildMRQ.SetFlag(Flags::FORCE_IPV6);
	});

	m_CLI
		.Option("http1,http1.1")
		.Help("force http/1.1 protocol, do not allow upgrade to http/2")
	([&]()
	{
		if (BuildMRQ.HasFlag(FORCE_HTTP_2 | FORCE_HTTP_3))
		{
			throw KOptions::Error("--http1, --http2 and --http3 options are mutually exclusive");
		}
		BuildMRQ.SetFlag(Flags::FORCE_HTTP_1);
	});

	m_CLI
		.Option("http2")
		.Help("force http/2 protocol, do not allow downgrade to http/1.1")
	([&]()
	{
		if (BuildMRQ.HasFlag(FORCE_HTTP_1 | FORCE_HTTP_3))
		{
			throw KOptions::Error("--http1, --http2 and --http3 options are mutually exclusive");
		}
		BuildMRQ.SetFlag(Flags::FORCE_HTTP_2);
	});

#if DEKAF2_HAS_NGHTTP3
	m_CLI
		.Option("http3")
		.Help("force http/3 protocol, do not allow downgrade to http/1.1 or http/2")
	([&]()
	{
		if (BuildMRQ.HasFlag(FORCE_HTTP_1 | FORCE_HTTP_2))
		{
			throw KOptions::Error("--http1, --http2 and --http3 options are mutually exclusive");
		}
		BuildMRQ.SetFlag(Flags::FORCE_HTTP_3);
	});

	m_CLI
		.Option("quic-cc <cubic|bbr|reno>", "congestion control algorithm")
		.Help("set the QUIC congestion control algorithm for http/3 connections (default: cubic)")
	([&](KStringViewZ sAlgorithm)
	{
		KQuicConnection::CongestionControl cc;

		if (!KQuicConnection::FromString(sAlgorithm, cc))
		{
			throw KOptions::Error(kFormat("unknown congestion control algorithm: {}", sAlgorithm));
		}

		KQuicConnection::SetDefaultCongestionControl(cc);
	});
#endif

	m_CLI
		.Option("L,location")
		.Hidden()
	([&]()
	{
		// -L (follow redirects) is the default with kurl, just skip it
	});

	m_CLI
		.Option("max-redirs <n>")
		.MinArgs(1).MaxArgs(1)
		.Range(0, 1000)
		.Type(KOptions::ArgTypes::Unsigned)
		.Help("follow up to <n> HTTP redirects (default 20, 0 switches off)")
		.Set(BuildMRQ.iMaxRedirects);

	m_CLI
		.Option("path-as-is")
		.Help("do not normalize a request path like \"/a/../b\" to \"/b\"")
	([&]()
	{
		BuildMRQ.SetFlag(Flags::KEEP_PATH_AS_IS);
	});

	m_CLI
		.Option("keepalive-time <n>")
		.MinArgs(1).MaxArgs(1)
		.Range(0, 60*60*24)
		.Type(KOptions::ArgTypes::Unsigned)
		.Help("send TCP keepalive requests on idle every <n> seconds (default 60, 0 switches off)")
		.Set(BuildMRQ.iSecondsKeepAlive);

	m_CLI
		.Option("no-keepalive")
		.Help("do not send TCP keepalive requests")
		.Set(BuildMRQ.iSecondsKeepAlive, "0");

	m_CLI
		.Command("dns <hostname>\n"
				 "    [4|6 [<maxresults>]]")
		.Help("run a hostname lookup and exit, either for IP v4, v6 or both")
		.MinArgs(1)
		.MaxArgs(3)
		.Stop()
	([&](KOptions::ArgList& Args)
	{
		KStringViewZ sHostname;
		bool bv4 { true };
		bool bv6 { true };
		std::size_t iMax { npos };
		std::reverse(Args.begin(), Args.end());

		switch (Args.size())
		{
			case 3:
				iMax = Args.pop().UInt64();
				DEKAF2_FALLTHROUGH;
			case 2:
				bv4 = (Args.pop().UInt16() == 4);
				bv6 = !bv4;
				DEKAF2_FALLTHROUGH;
			case 1:
				sHostname = Args.pop();
				break;
		}

		auto Hosts = kResolveHostToList(sHostname, bv4, bv6, iMax);

		for (auto& it : Hosts)
		{
			KOut.WriteLine(it);
		}
	});

	m_CLI
		.Command("reverse <IP address>")
		.Help("run a reverse lookup on an IP address")
		.Stop()
	([&](KStringViewZ sAddress)
	{
		for (auto& sHost : kReverseLookupToList(sAddress))
		{
			KOut.WriteLine(sHost);
		}
	});

	m_CLI
		.UnknownCommand([&](KOptions::ArgList& Commands)
	{
		while (!Commands.empty())
		{
			KURL URL(Commands.pop());

			if (URL.Protocol == url::KProtocol::UNDEFINED)
			{
				kDebug(2, "no protocol specified - assuming HTTPS");
				URL.Protocol = url::KProtocol::HTTPS;
			}

			BuildMRQ.AddURL(std::move(URL));
		}
	});

} // ctor

//-----------------------------------------------------------------------------
void kurl::AddRequestData(KStringViewZ sArg, bool bEncodeAsForm, bool bTakeFile)
//-----------------------------------------------------------------------------
{
	KString sData;

	if (bTakeFile && sArg.StartsWith("@"))
	{
		sArg.TrimLeft('@');

		if (!kReadAll(sArg, sData))
		{
			throw KOptions::WrongParameterError(kFormat("invalid filename: {}", sArg));
		}
	}
	else
	{
		if (bEncodeAsForm)
		{
			// TODO
			sData = sArg;
		}
		else
		{
			sData = sArg;
		}
	}

	if (!BuildMRQ.sRequestBody.empty() && !sData.empty())
	{
		BuildMRQ.sRequestBody += '&';
	}

	BuildMRQ.sRequestBody += sData;

	if (!BuildMRQ.bMethodExplicitlySet)
	{
		BuildMRQ.Method = KHTTPMethod::POST;
	}

	if (!BuildMRQ.Headers.contains(KHTTPHeader(KHTTPHeader::CONTENT_TYPE).Serialize()))
	{
		BuildMRQ.Headers.insert({KHTTPHeader(KHTTPHeader::CONTENT_TYPE).Serialize(), KMIME::WWW_FORM_URLENCODED});
	}

} // AddRequestData

//-----------------------------------------------------------------------------
void kurl::LoadConfig ()
//-----------------------------------------------------------------------------
{
	if (!m_bLoadDefaultConfig) return;
	static bool s_bIsLoaded = false;
	if (s_bIsLoaded) return;
	s_bIsLoaded = true;

	// check for default config file:
	// KURL_HOME/.kurlrc
	// HOME/.kurlrc
	// CURL_HOME/.curlrc
	// HOME/.curlrc

	auto CheckForConfig = [&](KStringView sDir, KStringView sFile) -> bool
	{
		if (!sDir.empty())
		{
			auto sPathname = kFormat("{}{}{}", sDir, kDirSep, sFile);
			if (kFileExists(sPathname))
			{
				kDebug(2, "loading config from: {}", sPathname);
				m_CLI.ParseFile(sPathname);
				return true;
			}
		}
		return false;
	};

	if (CheckForConfig(kGetEnv("KURL_HOME"), ".kurlrc")) return;
	if (CheckForConfig(kGetHome()          , ".kurlrc")) return;
//	if (CheckForConfig(kGetEnv("CURL_HOME"), ".curlrc")) return;
//	if (CheckForConfig(kGetHome()          , ".curlrc")) return;

} // LoadConfig

//-----------------------------------------------------------------------------
void kurl::ServerQuery ()
//-----------------------------------------------------------------------------
{
	KWebClient HTTP;

	for (;;)
	{
		auto RQ = m_RequestList.GetNextRequest();

		if (!RQ)
		{
			break;
		}

		if (!RQ->Config.sLoadCookieJar.empty())
		{
			// load cookies from a file
			KInFile CookieJar(RQ->Config.sLoadCookieJar);
			HTTP.GetCookies().Read(CookieJar);
		}

		if (!RQ->Config.Cookies.empty())
		{
			// load cookies from preset
			HTTP.GetCookies().Add(RQ->Config.Cookies);
		}

		// overwrite default - KWebClient per default accepts all set-cookies
		HTTP.AcceptCookies(RQ->Config.HasFlag(Flags::ALLOW_SET_COOKIE));

		KOutFile OutFile;

		// prepare the output
		if (!RQ->sOutput.empty())
		{
			OutFile.open(RQ->sOutput);
		}

		KOutStream Out(!RQ->sOutput.empty() ? OutFile : std::cout);

		// write all line endings that _we_ provoke (with .WriteLine()) in canonical form
		Out.SetWriterEndOfLine("\r\n");

		{
			KHTTPStreamOptions Options = (RQ->URL.Protocol == url::KProtocol::HTTPS)
			                             ? KHTTPStreamOptions::DefaultsForHTTP
			                             : KHTTPStreamOptions::None;

#if DEKAF2_HAS_NGHTTP3
			if (RQ->Config.HasFlag(Flags::FORCE_HTTP_3))
			{
				Options = KHTTPStreamOptions::RequestHTTP3;
			}
			else 
#endif
			if (RQ->Config.HasFlag(Flags::FORCE_HTTP_2))
			{
				Options = KHTTPStreamOptions::RequestHTTP2;
			}
			else if (RQ->Config.HasFlag(Flags::FORCE_HTTP_1))
			{
				Options = KHTTPStreamOptions::None;
			}

			Options.SetKeepAliveInterval(chrono::seconds(RQ->Config.iSecondsKeepAlive));

			if (RQ->Config.HasFlag(Flags::INSECURE_CERTS) == false)
			{
				Options.Set(KHTTPStreamOptions::VerifyCert);
			}

			if (RQ->Config.HasFlag(Flags::FORCE_IPV4))
			{
				Options.Set(KHTTPStreamOptions::ForceIPv4);
			}

			if (RQ->Config.HasFlag(Flags::FORCE_IPV6))
			{
				Options.Set(KHTTPStreamOptions::ForceIPv6);
			}

			Options.SetTimeout(chrono::seconds(RQ->Config.iSecondsTimeout));

			HTTP.SetStreamOptions(Options);
		}
		
		if (RQ->Config.sRequestCompression == "-")
		{
			HTTP.RequestCompression(false);
		}
		else
		{
			HTTP.RequestCompression(true, RQ->Config.sRequestCompression);
		}

		HTTP.AllowRedirects(RQ->Config.iMaxRedirects);

		for (const auto& Header : RQ->Config.Headers)
		{
			HTTP.AddHeader (Header.first, Header.second);
		}

		if (HTTP.Request.Headers.Contains(KHTTPHeader::USER_AGENT) == false)
		{
			HTTP.AddHeader (KHTTPHeader::USER_AGENT, kFormat("{}/{}", s_sProjectName, s_sProjectVersion));
		}

		KURL SocketURL;

		if (!RQ->Config.sUnixSocket.empty())
		{
			SocketURL.Protocol = url::KProtocol::UNIX;
			SocketURL.Path.get() = RQ->Config.sUnixSocket;
		}

		KURL RequestURL = RQ->URL;

		if (RQ->Config.HasFlag(Flags::KEEP_PATH_AS_IS) == false)
		{
			// normalize the query path
			if (kNormalizeURL(RequestURL))
			{
				if (RQ->Config.HasFlag(Flags::VERBOSE))
				{
					kPrintLine("* Rebuilt URL path to: {}", RequestURL.Path);
				}
			}
		}

		KString   sResponse;
		KStopTime tDuration;

		if (RQ->URL.Protocol != url::KProtocol::FILE)
		{
			sResponse = HTTP.HttpRequest2Host(SocketURL, RequestURL, RQ->Config.Method, RQ->Config.sRequestBody, RQ->Config.sRequestMIME);
		}
		else
		{
			if (!RequestURL.Domain.get().empty() && !(RequestURL.Domain.get() == "localhost" || RequestURL.Domain.get() == "127.0.0.1"))
			{
				throw KError(kFormat("cannot read non-local file: {}", RequestURL.Domain.get()));
			}
			KStringViewZ sPath = RequestURL.Path.get();
			sResponse = kReadAll(sPath);
			HTTP.Response.Headers.Set(KHTTPHeader::CONTENT_TYPE, KMIME::CreateByInspection(sPath).Serialize());
		}

		// a response that did not arrive complete counts as no response
		m_Results.Add(HTTP.GetTransportError() == KHTTPClient::TransportError::None ? HTTP.Response.iStatusCode : 0, tDuration.elapsed());

		m_Progress.ProgressOne();

		if (!RQ->Config.sStoreCookieJar.empty())
		{
			KOutFile CookieJar(RQ->Config.sStoreCookieJar);
			HTTP.GetCookies().Write(CookieJar);
		}

		if (HTTP.Response.iStatusCode == 0 ||
		    (HTTP.GetTransportError() != KHTTPClient::TransportError::None && HTTP.Response.Headers.empty()))
		{
			// no connection, or no response - during the transition of the status
			// to what the server sent, a missing response still shows as 598
			if (HTTP.GetTransportError() != KHTTPClient::TransportError::None)
			{
				KErr.FormatLine("{}: {}: {}", RequestURL, KHTTPClient::ToString(HTTP.GetTransportError()), HTTP.Error());
			}
			else
			{
				KErr.FormatLine("{}: {}", RequestURL, HTTP.Error());
			}
			continue;
		}

		if (RQ->Config.HasFlag(Flags::REQUEST_HEADERS))
		{
			KModifyingOutputStreamBuf Modifier(KErr.ostream());
			Modifier.Replace("", "> ");
			HTTP.Request.KHTTPRequestHeaders::Serialize(KErr);
			// actually curl prints both request and response headers on stderr with -v
			Modifier.Replace("", "< ");
			HTTP.Response.KHTTPResponseHeaders::Serialize(KErr);
		}

		if (RQ->Config.HasFlag(Flags::RESPONSE_HEADERS))
		{
			HTTP.Response.KHTTPResponseHeaders::Serialize(Out);
		}

		bool bPrinted = false;

		if (RQ->Config.HasFlag(Flags::PRETTY))
		{
			if (HTTP.Response.ContentType() == KMIME::JSON)
			{
				KJSON json;

#if !DEKAF2_KJSON2_IS_DISABLED
				if (json.Parse(sResponse))
#else
				KString sError;
				if (kjson::Parse(json, sResponse, sError))
#endif
				{
#if !DEKAF2_KJSON2_IS_DISABLED
					json.Serialize(Out, true);
#else
					Out.ostream() << std::setw(1) << std::setfill('\t') << json;
#endif
					Out.Write('\n');
					bPrinted = true;
				}
			}
			else if (HTTP.Response.ContentType() == KMIME::NDJSON)
			{
				// one JSON value per line: each value is printed like a JSON response. The
				// output is collected first, a response with a line that is no JSON is
				// printed as it came.
				KNDJSONParser Lines(sResponse);
				KJSON         Value;
				KString       sPretty;

				while (Lines.Next(Value))
				{
					sPretty += Value.dump(1, '\t');
					sPretty += '\n';
				}

				if (!Lines.HasError())
				{
					Out.Write(sPretty);
					bPrinted = true;
				}
			}
			else if (HTTP.Response.ContentType() == KMIME::XML)
			{
				KXML XML;

				if (XML.Parse(sResponse))
				{
					XML.Serialize(Out);
					bPrinted = true;
				}
			}
		}

		if (!bPrinted)
		{
			Out.Write (sResponse);
		}

		if (HTTP.GetTransportError() != KHTTPClient::TransportError::None)
		{
			// the status line above is what the server sent, but the response did not
			// arrive complete
			KErr.FormatLine("{}: {}: {}", RequestURL, KHTTPClient::ToString(HTTP.GetTransportError()), HTTP.Error());
		}

		if (RQ->Config.HasFlag(Flags::CONNECTION_CLOSE))
		{
			HTTP.Disconnect();
		}
	}

} // ServerQuery

//-----------------------------------------------------------------------------
void kurl::ShowVersion ()
//-----------------------------------------------------------------------------
{
	KOut.FormatLine(":: {} v{}", s_sProjectName, s_sProjectVersion);
	KOut.FormatLine(":: {}", Dekaf::GetVersionInformation());

} // ShowVersion

//-----------------------------------------------------------------------------
void kurl::ShowStats (KDuration tTotal, std::size_t iTotalRequests)
//-----------------------------------------------------------------------------
{
	KErr.WriteLine();
	KErr.FormatLine("{:=<50}", "");
	KErr.FormatLine("running with {} threads in parallel", m_Config.iParallel);
	KErr.FormatLine("total {} for {} requests, {:.0f} req/sec",
					tTotal,
					iTotalRequests,
					iTotalRequests / (tTotal.microseconds().count() / 1000000.0));
	KErr.WriteLine();
	KErr.WriteLine(m_Results.Print());
	KErr.FormatLine("{:=<50}", "");

} // ShowStats

//-----------------------------------------------------------------------------
int kurl::Main (int argc, char** argv)
//-----------------------------------------------------------------------------
{
	{
		auto iRetVal = m_CLI.Parse(argc, argv, KOut);

		if (iRetVal	|| m_CLI.Terminate())
		{
			// either error or completed - a printed help (-1) is no error
			return (iRetVal < 0) ? 0 : iRetVal;
		}

		// load default config if not already done..
		LoadConfig();
	}

	// the TLS and QUIC clients of this process take the key exchange groups of
	// OpenSSL, not those of a TLS policy of the system: the list of OpenSSL has the
	// hybrid group X25519MLKEM768. An OpenSSL before 3.5 does not know the name
	// DEFAULT and keeps its groups.
	KTLSContext::SetDefaultGroups("DEFAULT");

	m_RequestList.Add(std::move(BuildMRQ));
	m_RequestList.CreateRequestList(m_Config.iRepeat);

	if (m_RequestList.empty())
	{
		throw KException ("missing URL");
	}

	auto iTotalRequests = m_Config.iRepeat * m_RequestList.size();

	kDebug(2, "have {} queries for {} threads",
		   iTotalRequests,
		   m_Config.iParallel );

	m_Progress.Start(iTotalRequests);

	KStopTime tStopTotal;

	if (m_Config.iParallel == 1)
	{
		ServerQuery ();
	}
	else
	{
		KRunThreads Threads(m_Config.iParallel);
		Threads.Create(&kurl::ServerQuery, this);
	}

	m_Progress.Finish();

	if (m_Config.bShowStats)
	{
		ShowStats(tStopTotal.elapsed(), iTotalRequests);
	}

	return (m_Results.GetLastStatus() / 100 != 2);

} // Main

//-----------------------------------------------------------------------------
int main (int argc, char** argv)
//-----------------------------------------------------------------------------
{
	try
	{
		return kurl().Main (argc, argv);
	}
	catch (const KException& ex)
	{
		KErr.FormatLine(">> {}: {}", kurl::s_sProjectName, ex.what());
	}
	catch (const std::exception& ex)
	{
		KErr.FormatLine(">> {}: {}", kurl::s_sProjectName, ex.what());
	}
	return 1;

} // main

//-----------------------------------------------------------------------------
void kurl::MultiRequest::BuildAuthenticationHeader()
//-----------------------------------------------------------------------------
{
	if (!sUsername.empty())
	{
		if (sAWSProvider.empty())
		{
			// basic authentication
			if (Headers.emplace (
				KHTTPHeader(KHTTPHeader::AUTHORIZATION).Serialize(),
				kFormat("Basic {}", KEnc::Base64(kFormat("{}:{}", sUsername, sPassword), false))
			).second == false)
			{
				throw KError("basic auth: authentication header already set");
			}
		}
		else
		{
			// AWS Auth v4
			if (URLs.size() != 1)
			{
				throw KError("cannot query multiple URLs with aws-sigv4 option");
			}

			auto Pieces = sAWSProvider.Split(":");

			switch (Pieces.size())
			{
				case 0: 
					Pieces = { "aws", "amz" };
					break;

				case 1: 
					if (Pieces[0] == "aws") 
					{
						Pieces.push_back("amz");
					}
					else
					{
						Pieces.push_back(Pieces[0]);
					}
					break;

				default:
					break;
			}

			while (Pieces.size() < 4)
			{
				Pieces.push_back("");
			}

			AWSAuth4::SignedRequest AWS(URLs.front().first,
										Method,
										"",
										sRequestBody,
										sRequestMIME.Serialize(),
										Pieces[1]);

			auto AHeaders = AWS.Authorize(sUsername,
										  sPassword,
										  Pieces[2],
										  Pieces[3],
										  Pieces[0]);

			for (const auto& Header : AHeaders)
			{
				Headers.emplace(Header);
			}
		}
	}

} // MultiRequest::BuildAuthenticationHeader

//-----------------------------------------------------------------------------
void kurl::BuildMultiRequest::BuildPairsOfURLAndOutput()
//-----------------------------------------------------------------------------
{
	KStringView sLastOut;
	auto it = m_BuildOutputs.begin();

	for (auto& URL : m_BuildURLs)
	{
		if (it != m_BuildOutputs.end())
		{
			sLastOut = *it++;
		}
		if (sLastOut == sOutputToLastPathComponent)
		{
			KString sComponent = kBasename(URL.Path.get());
			URLs.emplace_back(std::move(URL), sComponent);
		}
		else
		{
			URLs.emplace_back(std::move(URL), sLastOut);
		}
	}

	m_BuildURLs.clear();
	m_BuildOutputs.clear();

} // BuildMultiRequest::BuildPairsOfURLAndOutput

//-----------------------------------------------------------------------------
void kurl::RequestList::Add(BuildMultiRequest BMRQ)
//-----------------------------------------------------------------------------
{
	BMRQ.BuildPairsOfURLAndOutput();
	BMRQ.BuildAuthenticationHeader();

	if (!BMRQ.URLs.empty())
	{
		m_MultiRequests.push_back(std::move(BMRQ));
	}

} // RequestList::Add

//-----------------------------------------------------------------------------
void kurl::RequestList::CreateRequestList(std::size_t iRepeat)
//-----------------------------------------------------------------------------
{
	m_iRepeat = iRepeat;

	// now create the single request list out of the multi-requests that may have
	// been configured - we keep the MultiRequests as the data store, and only
	// create references to it in the RequestList
	for (auto& MRQ : m_MultiRequests)
	{
		for (auto& URL : MRQ.URLs)
		{
			m_RequestList.emplace_back(URL.first, URL.second, MRQ);
		}
	}
	it.unique().get() = m_RequestList.begin();

} // RequestList::CreateRequestList

//-----------------------------------------------------------------------------
const kurl::SingleRequest* kurl::RequestList::GetNextRequest()
//-----------------------------------------------------------------------------
{
	auto p = it.unique();

	if (*p == m_RequestList.end())
	{
		if (m_iRepeat == 1)
		{
			return nullptr;
		}
		else
		{
			--m_iRepeat;
			*p = m_RequestList.begin();
		}
	}

	return &*(*p)++;

} // RequestList::GetNextRequest

//-----------------------------------------------------------------------------
void kurl::Results::Add(uint16_t iResultCode, KDuration tDuration)
//-----------------------------------------------------------------------------
{
	auto Codes = m_ResultCodes.unique();

	m_iLastStatus = iResultCode; // we use the mutex from above

	auto it    = Codes->find(iResultCode);

	if (it == Codes->end())
	{
		auto pair = Codes->insert({iResultCode, Result{}});
		it = pair.first;
	}

	it->second.Add(tDuration);

} // Results::Add

//-----------------------------------------------------------------------------
KString kurl::Results::Print() const
//-----------------------------------------------------------------------------
{
	auto Codes = m_ResultCodes.shared();

	KString sResult;

	for (const auto& it : *Codes)
	{
		sResult += kFormat("HTTP {}: count {}, avg {}\n",
						   it.first,
						   kFormNumber(it.second.m_tDuration.Rounds()),
						   it.second.m_tDuration.average());
	}

	return sResult;

} // Results::Print

//-----------------------------------------------------------------------------
uint16_t kurl::Results::GetLastStatus() const
//-----------------------------------------------------------------------------
{
	auto Codes = m_ResultCodes.shared();

	return m_iLastStatus; // using the mutex from above..

} // Results::GetLastStatus

//-----------------------------------------------------------------------------
void kurl::Progress::Start(std::size_t iSize)
//-----------------------------------------------------------------------------
{
	if (m_ProgressType == Type::Bar)
	{
		m_Bar = std::make_unique<KBAR>(iSize,
									   KBAR::DEFAULT_WIDTH,
									   KBAR::SLIDER,
									   KBAR::DEFAULT_DONE_CHAR,
									   KErr);
	}

} // Progress::Start

//-----------------------------------------------------------------------------
void kurl::Progress::ProgressOne()
//-----------------------------------------------------------------------------
{
	switch (m_ProgressType)
	{
		case Type::None:
			break;
		case Type::Wheel:
			PrintNextWheel();
			break;
		case Type::Bar:
			if (m_Bar)
			{
				m_Bar->Move();
			}
			break;
	}

} // Progress::ProgressOne

//-----------------------------------------------------------------------------
void kurl::Progress::Finish()
//-----------------------------------------------------------------------------
{
	switch (m_ProgressType)
	{
		case Type::None:
		case Type::Wheel:
			break;
		case Type::Bar:
			if (m_Bar)
			{
				m_Bar->Finish();
			}
			break;
	}

} // Progress::Finish

//-----------------------------------------------------------------------------
void kurl::Progress::PrintNextWheel()
//-----------------------------------------------------------------------------
{
	static std::mutex mutex;
	std::lock_guard<std::mutex> lock(mutex);

	KErr.Format("\b{:c}", GetNextWheelChar());

} // Progress::PrintNextWheel

//-----------------------------------------------------------------------------
char kurl::Progress::GetNextWheelChar()
//-----------------------------------------------------------------------------
{
	static constexpr std::array<char, 8> m_Wheel = {'/', '-', '\\', '|', '/', '-', '\\', '|'};

	if (m_WheelChar > 6) m_WheelChar = 0;
	else ++m_WheelChar;
	return m_Wheel[m_WheelChar];

} // Progress::GetNextWheelChar


#ifdef DEKAF2_REPEAT_CONSTEXPR_VARIABLE
constexpr KStringView  kurl::sOutputToLastPathComponent;
constexpr KStringViewZ kurl::s_sProjectName;
constexpr KStringViewZ kurl::s_sProjectVersion;
#endif
