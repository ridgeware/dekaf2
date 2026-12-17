#include "catch.hpp"

#include <dekaf2/web/html/khtmlentities.h>
#include <dekaf2/io/streams/koutstringstream.h>
#include <utility>
#include <vector>

using namespace dekaf2;

namespace {

// replaces the characters of sSet in sIn one by one
KString EscapeOneByOne(KStringView sIn, KStringView sSet)
{
	KString sOut;

	for (auto ch : sIn)
	{
		if (sSet.contains(ch))
		{
			KHTMLEntity::ToMandatoryEntity(static_cast<unsigned char>(ch), sOut);
		}
		else
		{
			sOut += ch;
		}
	}

	return sOut;
}

// checks the three forms of the mandatory escaping against the replacement one by one
void CheckMandatory(KStringView sIn)
{
	std::vector<std::pair<KHTMLEntity::Context, KStringView>> Contexts
	{
		{ KHTMLEntity::Context::Any,          "<>&\"'" },
		{ KHTMLEntity::Context::Content,      "<>&"     },
		{ KHTMLEntity::Context::DoubleQuoted, "<>&\""   },
		{ KHTMLEntity::Context::SingleQuoted, "<>&'"    }
	};

	for (const auto& Context : Contexts)
	{
		auto sExpected = EscapeOneByOne(sIn, Context.second);

		CHECK ( KHTMLEntity::EncodeMandatory(sIn, Context.first) == sExpected );

		KString sAppended = "<start>";
		KHTMLEntity::AppendMandatory(sAppended, sIn, Context.first);
		CHECK ( sAppended.starts_with("<start>") );
		CHECK ( sAppended.ToView(7) == sExpected );

		KString sStreamed;
		{
			KOutStringStream oss(sStreamed);
			KHTMLEntity::EncodeMandatory(oss, sIn, Context.first);
		}
		CHECK ( sStreamed == sExpected );
	}
}

} // end of anonymous namespace

TEST_CASE("KHTMLEntities")
{
	SECTION("basic lookup")
	{
		uint32_t cp1, cp2;
		
		CHECK ( KHTMLEntity::FromNamedEntity("real", cp1, cp2) );
		CHECK ( cp1 == 0x211c );
		CHECK ( cp2 == 0 );

		CHECK ( KHTMLEntity::FromNamedEntity("nLtv", cp1, cp2) );
		CHECK ( cp1 == 0x226a );
		CHECK ( cp2 == 0x0338 );
	}

	SECTION("Encode")
	{
		KString sIn = "This <i>'is\"</i> &a test™!⇐ⅇℰ";
		CHECK ( KHTMLEntity::Encode(sIn) == "This &lt;i&gt;&apos;is&quot;&lt;/i&gt; &amp;a test™!⇐ⅇℰ" );
	}

	SECTION("EncodeMandatory")
	{
		KString sIn = "This <i>'is\"</i> &a test™!⇐ⅇℰ";
		CHECK ( KHTMLEntity::EncodeMandatory(sIn) == "This &lt;i&gt;&apos;is&quot;&lt;/i&gt; &amp;a test™!⇐ⅇℰ" );
	}

	SECTION("EncodeMandatory contexts")
	{
		KStringView sIn = "a<b>c&d\"e'f";

		CHECK ( KHTMLEntity::EncodeMandatory(sIn)                                     == "a&lt;b&gt;c&amp;d&quot;e&apos;f" );
		CHECK ( KHTMLEntity::EncodeMandatory(sIn, KHTMLEntity::Context::Any)          == "a&lt;b&gt;c&amp;d&quot;e&apos;f" );
		CHECK ( KHTMLEntity::EncodeMandatory(sIn, KHTMLEntity::Context::Content)      == "a&lt;b&gt;c&amp;d\"e'f"          );
		CHECK ( KHTMLEntity::EncodeMandatory(sIn, KHTMLEntity::Context::DoubleQuoted) == "a&lt;b&gt;c&amp;d&quot;e'f"      );
		CHECK ( KHTMLEntity::EncodeMandatory(sIn, KHTMLEntity::Context::SingleQuoted) == "a&lt;b&gt;c&amp;d\"e&apos;f"     );
	}

	SECTION("EncodeMandatory without replacements")
	{
		for (std::size_t iSize : { 0, 1, 15, 16, 17, 255, 256, 257, 1000 })
		{
			INFO ( iSize );
			KString sIn;
			sIn.append(iSize, 'x');
			CheckMandatory(sIn);
		}
	}

	SECTION("EncodeMandatory with text of one length between the replacements")
	{
		KStringView sReplaced = "<>&\"'";

		for (std::size_t iPiece : { 0, 1, 2, 7, 15, 16, 17, 31, 32, 33, 100, 255, 256, 257, 300, 1000 })
		{
			INFO ( iPiece );
			KString sIn;
			std::size_t iCount = 0;

			while (sIn.size() < 2500)
			{
				sIn.append(iPiece, 'x');
				sIn += sReplaced[iCount++ % sReplaced.size()];
			}

			CheckMandatory(sIn);

			// the same with text at the end
			sIn.append(iPiece, 'y');
			CheckMandatory(sIn);
		}
	}

	SECTION("EncodeMandatory with text of changing length between the replacements")
	{
		KStringView sReplaced = "<>&\"'";
		std::vector<std::size_t> Pieces { 0, 20, 3, 16, 15, 300, 1, 17, 2, 2, 40, 0, 0, 500, 5 };
		KString sIn;
		std::size_t iCount = 0;

		while (sIn.size() < 5000)
		{
			sIn.append(Pieces[iCount % Pieces.size()], 'x');
			sIn += sReplaced[iCount++ % sReplaced.size()];
		}

		CheckMandatory(sIn);
	}

	SECTION("EncodeMandatory with UTF8")
	{
		CheckMandatory("Grüße aus Köln & <東京>, \"Zürich\" und 'Łódź'");
	}

	SECTION("Encode with characters that have no printable form")
	{
		CHECK ( KHTMLEntity::Encode("a\x01" "b\x7f" "c")              == "a&#x01;b&#x7f;c" );
		CHECK ( KHTMLEntity::Encode("Grüße aus Köln & <東京>, 1 + 1 = 2") == "Grüße aus Köln &amp; &lt;東京&gt;, 1 + 1 = 2" );
	}

	SECTION("Encode with long text")
	{
		KString sIn;
		KString sExpected;

		for (std::size_t iCount = 0; iCount < 200; ++iCount)
		{
			sIn       += "Ein Satz mit Ümlauten & <Zeichen>, ";
			sExpected += "Ein Satz mit Ümlauten &amp; &lt;Zeichen&gt;, ";

			if (iCount % 10 == 0)
			{
				sIn       += '\x02';
				sExpected += "&#x02;";
			}

			if (iCount % 30 == 0)
			{
				sIn.append(400, 'x');
				sExpected.append(400, 'x');
			}
		}

		CHECK ( KHTMLEntity::Encode(sIn) == sExpected );
	}

	SECTION("Encode keeps text with invalid UTF8")
	{
		CHECK ( KHTMLEntity::Encode("a\xff<b>\xc3<c\xe4\xb8&d") == "a\xff&lt;b&gt;\xc3&lt;c\xe4\xb8&amp;d" );
	}

	SECTION("Decode")
	{
		KString sIn = "This &lt;i&gt;is&lt;/i&gt;&#32;a&#x20;test&trade;!&DoubleLeftArrow;&exponentiale;&expectation;";
		CHECK ( KHTMLEntity::Decode(sIn) == "This <i>is</i> a test™!⇐ⅇℰ" );
	}

	SECTION("Decode lazy")
	{
		KString sIn = "This &lt;i&gt;is&lt/i&gt&#32a&#x20test&trade!";
		CHECK ( KHTMLEntity::Decode(sIn) == "This <i>is</i> a test™!" );
	}

	SECTION("Decode failed name")
	{
		KString sIn = "This &luyt;i&gat;is&lOOt;/i&greaeet; a test&trassssde;!";
		CHECK ( KHTMLEntity::Decode(sIn) == "This &luyt;i&gat;is&lOOt;/i&greaeet; a test&trassssde;!" );
	}

	SECTION("Decode failed number")
	{
		CHECK ( KHTMLEntity::Decode("A&#rt; ds"_ksv)   == "A&#rt; ds" );
		CHECK ( KHTMLEntity::Decode("A&#rt ds"_ksv)    == "A&#rt ds" );
		CHECK ( KHTMLEntity::Decode("A&#xrt; ds"_ksv)  == "A&#xrt; ds" );
		CHECK ( KHTMLEntity::Decode("A&#Xt ds"_ksv)    == "A&#Xt ds" );
		CHECK ( KHTMLEntity::Decode("A&#33rt ds"_ksv)  == "A!rt ds" );
		CHECK ( KHTMLEntity::Decode("A&#x21rt ds"_ksv) == "A!rt ds" );
		CHECK ( KHTMLEntity::Decode("A&#X21rt ds"_ksv) == "A!rt ds" );
	}

	SECTION("DecodeOne")
	{
		CHECK ( KHTMLEntity::DecodeOne("&gt;") == ">" );
		CHECK ( KHTMLEntity::DecodeOne("&gt")  == ">" );
		CHECK ( KHTMLEntity::DecodeOne("gt;")  == ">" );
		CHECK ( KHTMLEntity::DecodeOne("gt")   == ">" );
	}

}
