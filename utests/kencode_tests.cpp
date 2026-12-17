#include "catch.hpp"

#include <dekaf2/crypto/encoding/kencode.h>
#include <dekaf2/web/url/kurlencode.h>
#include <dekaf2/core/strings/kstring.h>
#include <vector>

using namespace dekaf2;

TEST_CASE("KEncoding") {

	SECTION("KEncode / KDecode")
	{
		SECTION("AllHex")
		{
			for (uint16_t i = 0; i < 256; ++i)
			{
				char ch = static_cast<char>(i);
				KStringView s(&ch, 1);
				KString sEncoded = KEncode::Hex(s);
				CHECK ( sEncoded == KString::to_hexstring(i, true, false) );
				KString sDecoded = KDecode::Hex(sEncoded);
				CHECK ( sDecoded == s );
			}
		}

		SECTION("Hex")
		{
			KString s = "café garçon dîner";
			KString sEncoded = KEncode::Hex(s);
			CHECK ( sEncoded == "636166c3a920676172c3a76f6e2064c3ae6e6572" );
			KString sDecoded = KDecode::Hex(sEncoded);
			CHECK ( sDecoded == s );
		}

		SECTION("Hex high")
		{
			KString s = "随着确诊人数持续激增";
			KString sEncoded = KEncode::Hex(s);
			CHECK ( sEncoded == "e99a8fe79d80e7a1aee8af8ae4babae695b0e68c81e7bbade6bf80e5a29e" );
			KString sDecoded = KDecode::Hex(sEncoded);
			CHECK ( sDecoded == s );
		}

		SECTION("Base64")
		{
			std::vector<std::vector<KString>> tests = {
			    { "", "" },
			    { "T", "VA==" },
			    { "Th", "VGg=" },
			    { "Thi", "VGhp" },
			    { "随着确诊人数持续激增", "6ZqP552A56Gu6K+K5Lq65pWw5oyB57ut5r+A5aKe" },
				{ "café garçon dîner", "Y2Fmw6kgZ2Fyw6dvbiBkw65uZXI=" },
			    { "This is a test.", "VGhpcyBpcyBhIHRlc3Qu" },
			    { "his is a test.", "aGlzIGlzIGEgdGVzdC4=" },
			    { "is is a test.", "aXMgaXMgYSB0ZXN0Lg==" },
			    { "s is a test.", "cyBpcyBhIHRlc3Qu" },
			    { " is a test.", "IGlzIGEgdGVzdC4=" },
			    { "is a test.", "aXMgYSB0ZXN0Lg==" },
			    { "And here we go with a really long line to verify automatic line break insertion ==",
			      "QW5kIGhlcmUgd2UgZ28gd2l0aCBhIHJlYWxseSBsb25nIGxpbmUgdG8gdmVyaWZ5IGF1dG9tYXRp\n"
			      "YyBsaW5lIGJyZWFrIGluc2VydGlvbiA9PQ==" }
			};

			for (const auto& it : tests)
			{
				KString sEncoded = KEncode::Base64(it[0]);
				CHECK ( sEncoded == it[1] );
				KString sDecoded = KDecode::Base64(it[1]);
				CHECK ( sDecoded == it[0] );
			}

			for (const auto& it : tests)
			{
				KString sEncoded = it[0];
				KEncode::Base64InPlace(sEncoded);
				CHECK ( sEncoded == it[1] );
				KDecode::Base64InPlace(sEncoded);
				CHECK ( sEncoded == it[0] );
			}
		}

		SECTION("Base64Url")
		{
			std::vector<std::vector<KString>> tests = {
			    { "", "" },
			    { "T", "VA" },
			    { "Th", "VGg" },
			    { "Thi", "VGhp" },
			    { "随着确诊人数持续激增", "6ZqP552A56Gu6K-K5Lq65pWw5oyB57ut5r-A5aKe" },
				{ "café garçon dîner", "Y2Fmw6kgZ2Fyw6dvbiBkw65uZXI" },
			    { "This is a test.", "VGhpcyBpcyBhIHRlc3Qu" },
			    { "his is a test.", "aGlzIGlzIGEgdGVzdC4" },
			    { "is is a test.", "aXMgaXMgYSB0ZXN0Lg" },
			    { "s is a test.", "cyBpcyBhIHRlc3Qu" },
			    { " is a test.", "IGlzIGEgdGVzdC4" },
			    { "is a test.", "aXMgYSB0ZXN0Lg" },
			    { "And here we go with a really long line to verify automatic line break insertion ==",
			      "QW5kIGhlcmUgd2UgZ28gd2l0aCBhIHJlYWxseSBsb25nIGxpbmUgdG8gdmVyaWZ5IGF1dG9tYXRp"
			      "YyBsaW5lIGJyZWFrIGluc2VydGlvbiA9PQ" }
			};

			for (const auto& it : tests)
			{
				KString sEncoded = KEncode::Base64Url(it[0]);
				CHECK ( sEncoded == it[1] );
				KString sDecoded = KDecode::Base64Url(it[1]);
				CHECK ( sDecoded == it[0] );
			}

			for (const auto& it : tests)
			{
				KString sEncoded = it[0];
				KEncode::Base64UrlInPlace(sEncoded);
				CHECK ( sEncoded == it[1] );
				KDecode::Base64UrlInPlace(sEncoded);
				CHECK ( sEncoded == it[0] );
			}
		}

		SECTION("QuotedPrintable")
		{
			std::vector<std::vector<KString>> tests = {
				{ "café garçon dîner", "caf=C3=A9 gar=C3=A7on d=C3=AEner" },
			    { "And here we go with a really long line to verify automatic line break insertion ==",
			      "And here we go with a really long line to verify automatic line break inser=\r\n"
				  "tion =3D=3D" }
			};

			for (const auto& it : tests)
			{
				KString sEncoded = KEncode::QuotedPrintable(it[0], false);
				CHECK ( sEncoded == it[1] );
				KString sDecoded = KDecode::QuotedPrintable(it[1]);
				CHECK ( sDecoded == it[0] );
			}

			for (const auto& it : tests)
			{
				KString sEncoded = it[0];
				KEncode::QuotedPrintableInPlace(sEncoded, false);
				CHECK ( sEncoded == it[1] );
				KDecode::QuotedPrintableInPlace(sEncoded);
				CHECK ( sEncoded == it[0] );
			}

			std::vector<std::vector<KString>> mtests = {
				{ "café (garçon) dîner", "=?UTF-8?Q?caf=C3=A9=20=28gar=C3=A7on=29=20d=C3=AEner?=" },
			    { "And here we go with a really long line to verify automatic line break insertion ==",
			      "=?UTF-8?Q?And=20here=20we=20go=20with=20a=20really=20long=20?=\r\n"
				  " =?UTF-8?Q?line=20to=20verify=20automatic=20line=20break=20insertion=20=3D?=\r\n"
				  " =?UTF-8?Q?=3D?=" }
			};

			for (const auto& it : mtests)
			{
				KString sEncoded = KEncode::QuotedPrintable(it[0], true);
				CHECK ( sEncoded == it[1] );
				// we do not support round trip on mail header encoding
			}

			for (const auto& it : mtests)
			{
				KString sEncoded = it[0];
				KEncode::QuotedPrintableInPlace(sEncoded, true);
				CHECK ( sEncoded == it[1] );
				// we do not support round trip on mail header encoding
			}
		}

		SECTION("URL")
		{
			KString sEncoded = KEncode::URL("café garçon dîner");
			CHECK ( sEncoded == "caf%C3%A9+gar%C3%A7on+d%C3%AEner");
			CHECK ( KDecode::URL(sEncoded) == "café garçon dîner");

			sEncoded = KEncode::URL("随着确诊人数持续激增");
			CHECK ( sEncoded == "%E9%9A%8F%E7%9D%80%E7%A1%AE%E8%AF%8A%E4%BA%BA%E6%95%B0%E6%8C%81%E7%BB%AD%E6%BF%80%E5%A2%9E");
			CHECK ( KDecode::URL(sEncoded) == "随着确诊人数持续激增");

			sEncoded = KEncode::URL("test here");
			CHECK ( sEncoded == "test+here");
			CHECK ( KDecode::URL(sEncoded) == "test here");

			sEncoded = "test here";
			KEncode::URLInPlace(sEncoded);
			CHECK ( sEncoded == "test+here");
			KDecode::URLInPlace(sEncoded);
			CHECK ( sEncoded == "test here");

			sEncoded = KEncode::URL("test here", URIPart::Path);
			CHECK ( sEncoded == "test%20here");
			CHECK ( KDecode::URL(sEncoded) == "test here");

			sEncoded = "test here";
			KEncode::URLInPlace(sEncoded, URIPart::Path);
			CHECK ( sEncoded == "test%20here");
			KDecode::URLInPlace(sEncoded);
			CHECK ( sEncoded == "test here");

			sEncoded = KEncode::URL("test here", URIPart::Path);
			CHECK ( sEncoded == "test%20here");
			CHECK ( KDecode::URL(sEncoded, URIPart::Path) == "test here");

			sEncoded = "test here";
			KEncode::URLInPlace(sEncoded, URIPart::Path);
			CHECK ( sEncoded == "test%20here");
			KDecode::URLInPlace(sEncoded, URIPart::Path);
			CHECK ( sEncoded == "test here");
		}

		SECTION("URL with sources of any length")
		{
			for (std::size_t iSize : { 0, 1, 2, 3, 4, 5, 6, 7, 8, 127, 128, 129, 255, 256, 257, 383, 384, 385, 600 })
			{
				INFO ( iSize );

				KString sPlain;
				KString sBlanks;
				KString sPlus;
				KString sPercent20;
				KString sMixed;
				KString sMixedQuery;
				KString sMixedPath;

				sPlain    .append(iSize, 'a');
				sBlanks   .append(iSize, ' ');
				sPlus     .append(iSize, '+');

				for (std::size_t iCount = 0; iCount < iSize; ++iCount)
				{
					sPercent20  += "%20";
					sMixed      += "aä %";
					sMixedQuery += "a%C3%A4+%25";
					sMixedPath  += "a%C3%A4%20%25";
				}

				CHECK ( KEncode::URL(sPlain,  URIPart::Query) == sPlain      );
				CHECK ( KEncode::URL(sPlain,  URIPart::Path ) == sPlain      );
				CHECK ( KEncode::URL(sBlanks, URIPart::Query) == sPlus       );
				CHECK ( KEncode::URL(sBlanks, URIPart::Path ) == sPercent20  );
				CHECK ( KEncode::URL(sMixed,  URIPart::Query) == sMixedQuery );
				CHECK ( KEncode::URL(sMixed,  URIPart::Path ) == sMixedPath  );

				CHECK ( KDecode::URL(sPlain,      URIPart::Query) == sPlain  );
				CHECK ( KDecode::URL(sPlain,      URIPart::Path ) == sPlain  );
				CHECK ( KDecode::URL(sPlus,       URIPart::Query) == sBlanks );
				CHECK ( KDecode::URL(sPlus,       URIPart::Path ) == sPlus   );
				CHECK ( KDecode::URL(sPercent20,  URIPart::Query) == sBlanks );
				CHECK ( KDecode::URL(sPercent20,  URIPart::Path ) == sBlanks );
				CHECK ( KDecode::URL(sMixedQuery, URIPart::Query) == sMixed  );
				CHECK ( KDecode::URL(sMixedPath,  URIPart::Path ) == sMixed  );

				// appends to the target
				KString sTarget = "a b";
				kUrlEncode(sMixed, sTarget, URIPart::Query);
				CHECK ( sTarget.starts_with("a b") );
				CHECK ( sTarget.ToView(3) == sMixedQuery );

				sTarget = "%41";
				kUrlDecode(sMixedQuery, sTarget, URIPart::Query);
				CHECK ( sTarget.starts_with("%41") );
				CHECK ( sTarget.ToView(3) == sMixed );

				// in place
				KString sInPlace = sMixedPath;
				kUrlDecode(sInPlace, URIPart::Path);
				CHECK ( sInPlace == sMixed );
			}
		}

		SECTION("URL decoding with an escape at any position")
		{
			for (std::size_t iBefore : { 0, 1, 2, 3, 4, 5, 249, 250, 251, 252, 253, 254, 255, 256, 257, 507, 508, 509, 510, 511, 512, 513 })
			{
				INFO ( iBefore );

				KString sIn = "%41";
				sIn.append(iBefore, 'a');
				sIn += "%42+%43";
				sIn.append(300, 'b');

				KString sQuery = "A";
				sQuery.append(iBefore, 'a');
				sQuery += "B C";
				sQuery.append(300, 'b');

				KString sPath = "A";
				sPath.append(iBefore, 'a');
				sPath += "B+C";
				sPath.append(300, 'b');

				CHECK ( KDecode::URL(sIn, URIPart::Query) == sQuery );
				CHECK ( KDecode::URL(sIn, URIPart::Path ) == sPath  );

				KString sInPlace = sIn;
				kUrlDecode(sInPlace, URIPart::Query);
				CHECK ( sInPlace == sQuery );

				sInPlace = sIn;
				kUrlDecode(sInPlace, URIPart::Path);
				CHECK ( sInPlace == sPath );
			}
		}

		SECTION("URL decoding keeps an escape that is not complete")
		{
			// a text without hex digits
			KString sLong;
			sLong.append(300, 'x');

			std::vector<KString> tests = {
				"%", "%4", "a%", "ab%4", "%zz", "%4z", "%z4", "abcdef%", "abcdef%4",
				sLong + "%", sLong + "%4", "%" + sLong, "%4" + sLong, "%zz" + sLong
			};

			for (const auto& sIn : tests)
			{
				INFO ( sIn );

				CHECK ( KDecode::URL(sIn, URIPart::Query) == sIn );
				CHECK ( KDecode::URL(sIn, URIPart::Path ) == sIn );

				KString sInPlace = sIn;
				kUrlDecode(sInPlace, URIPart::Query);
				CHECK ( sInPlace == sIn );
			}

			// a complete escape behind a percent sign gets decoded
			CHECK ( KDecode::URL("%%41",   URIPart::Query) == "%A"  );
			CHECK ( KDecode::URL("%4%41",  URIPart::Path ) == "%4A" );
			CHECK ( KDecode::URL(sLong + "%%41", URIPart::Path) == sLong + "%A" );
		}

		SECTION("HTML")
		{
			std::vector<std::vector<KString>> tests = {
			    { "", "" },
			    { "abcdefghijklmnopqrstuvwxyz .,:;/", "abcdefghijklmnopqrstuvwxyz .,:;/" },
			    { "test<ab>&", "test&lt;ab&gt;&amp;" }
			};

			for (const auto& it : tests)
			{
				KString sEncoded = KEncode::HTML(it[0]);
				CHECK ( sEncoded == it[1] );
				KString sDecoded = KDecode::HTML(it[1]);
				CHECK ( sDecoded == it[0] );
			}

			for (const auto& it : tests)
			{
				KString sEncoded = it[0];
				KEncode::HTMLInPlace(sEncoded);
				CHECK ( sEncoded == it[1] );
				KDecode::HTMLInPlace(sEncoded);
				CHECK ( sEncoded == it[0] );
			}
		}

		SECTION("XML")
		{
			std::vector<std::vector<KString>> tests = {
			    { "", "" },
			    { "abcdefghijklmnopqrstuvwxyz .,:;/", "abcdefghijklmnopqrstuvwxyz .,:;/" },
			    { "test<ab>&", "test&lt;ab&gt;&amp;" }
			};

			for (const auto& it : tests)
			{
				KString sEncoded = KEncode::XML(it[0]);
				CHECK ( sEncoded == it[1] );
				KString sDecoded = KDecode::XML(it[1]);
				CHECK ( sDecoded == it[0] );
			}

			for (const auto& it : tests)
			{
				KString sEncoded = it[0];
				KEncode::XMLInPlace(sEncoded);
				CHECK ( sEncoded == it[1] );
				KDecode::XMLInPlace(sEncoded);
				CHECK ( sEncoded == it[0] );
			}
		}

	}

}
