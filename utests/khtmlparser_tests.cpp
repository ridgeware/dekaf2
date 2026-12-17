#include "catch.hpp"

#include <dekaf2/web/html/khtmlparser.h>
#include <dekaf2/io/streams/kstringstream.h>
#include <dekaf2/io/streams/koutstringstream.h>
#include <vector>

using namespace dekaf2;

TEST_CASE("KHTMLParser")
{
	constexpr KStringView sHTML = (R"(
	<?xml-stylesheet type="text/xsl" href="style.xsl"?>
	<!DOCTYPE HTML PUBLIC "-//W3C//DTD HTML 4.01//EN"
	"http://www.w3.org/TR/html4/strict.dtd">
	<html>
	<head><!-- with a comment here! >> -> until here --><!--- just one more --->
	<title>A study of population dynamics</title>
	</head>
	<body>
			 <tr><td align="center" nowrap>hi</td></tr>
			 <!----- another comment here until here ---> <!--really?>-->
			 <script> this is <a <new <a href="www.w3c.org">scripting</a> language> </script>
			 <img checked href="http://www.xyz.com/my/image.png" title=Ñicé />
			 <p class='fancy' id=self style="curly">And finally <i class='shallow&amp;close'>some</i> content</p>
	</body>
	</html>
	)");

	constexpr KStringView sScript = " this is <a <new <a href=\"www.w3c.org\">scripting</a> language> ";

	constexpr KStringView sEntities_in = (R"(
	&amp; &aring;&oslash; &amp &amp! &amp< i &am</i &<i<mg> &am<body>some content</body>
	)");

	constexpr KStringView sEntities_out = (R"(
	& åø & &! &< i &am</i &<i<mg> &am<body>some content</body>
	)");

	SECTION("basic parsing")
	{
		KHTMLParser HTML;
		bool ret = HTML.Parse(sHTML);
		CHECK ( ret == true );
	}

	SECTION("rebuilding into stream")
	{
		class KHTMLSerializer : public KHTMLParser
		{
		public:

			KHTMLSerializer(KOutStream& OutStream)
			: m_OutStream(OutStream)
			{}

		protected:

			virtual void Object(KHTMLObject& Object) override
			{
				Object.Serialize(m_OutStream);
			}

			virtual void Content(char ch) override
			{
				m_OutStream.Write(ch);
			}

			virtual void Script(char ch) override
			{
				m_OutStream.Write(ch);
			}

			virtual void Invalid(char ch) override
			{
				m_OutStream.Write(ch);
			}

		private:

			KOutStream& m_OutStream;

		};

		KString sOutput;
		{
			KOutStringStream oss(sOutput);
			KHTMLSerializer HTMLSerializer(oss);
			HTMLSerializer.Parse(sHTML);
		}
		CHECK ( sHTML == sOutput );

	}

	SECTION("rebuilding into string")
	{
		class KHTMLSerializer : public KHTMLParser
		{
		public:

			KHTMLSerializer(KString& OutString)
			: m_OutString(OutString)
			{}

		protected:

			virtual void Object(KHTMLObject& Object) override
			{
				Object.Serialize(m_OutString);
			}

			virtual void Content(char ch) override
			{
				m_OutString += ch;
			}

			virtual void Script(char ch) override
			{
				m_OutString += ch;
			}

			virtual void Invalid(char ch) override
			{
				m_OutString += ch;
			}

		private:

			KString& m_OutString;

		};

		KString sOutput;
		{
			KHTMLSerializer HTMLSerializer(sOutput);
			HTMLSerializer.Parse(sHTML);
		}
		CHECK ( sHTML == sOutput );

	}

	SECTION("transforming entities")
	{
		class KHTMLSerializer : public KHTMLParser
		{
		public:

			KHTMLSerializer(KString& OutString)
			: m_OutString(OutString)
			{}

			bool Found() const { return m_bFound; }

		protected:

			virtual void Object(KHTMLObject& Object) override
			{
				if (Object.Type() == KHTMLTag::TYPE)
				{
					KHTMLTag& tag = static_cast<KHTMLTag&>(Object);
					if (tag.Name() == "body" && tag.IsOpening())
					{
						m_bFound = true;
					}
				}
				Object.Serialize(m_OutString);
			}

			virtual void Content(char ch) override
			{
				m_OutString += ch;
			}

			virtual void Script(char ch) override
			{
				m_OutString += ch;
			}

			virtual void Invalid(char ch) override
			{
				m_OutString += ch;
			}

		private:

			bool m_bFound { false };
			KString& m_OutString;

		};

		KString sOutput;
		KHTMLSerializer HTMLSerializer(sOutput);
		HTMLSerializer.EmitEntitiesAsUTF8();
		HTMLSerializer.Parse(sEntities_in);
		CHECK ( sEntities_out == sOutput );
		CHECK ( HTMLSerializer.Found() == true );
	}

	SECTION("attribute extraction")
	{
		class KHTMLScanner : public KHTMLParser
		{
		public:

			bool Found() const { return m_bFound; }

		protected:

			virtual void Object(KHTMLObject& Object) override
			{
				if (Object.Type() == KHTMLTag::TYPE)
				{
					KHTMLTag& tag = static_cast<KHTMLTag&>(Object);
					if (tag.Attribute("class") == "shallow&amp;close")
					{
						m_bFound = true;
					}
				}
			}

		private:

			bool m_bFound { false };

		};

		KHTMLScanner HTMLScanner;
		HTMLScanner.Parse(sHTML);
		CHECK ( HTMLScanner.Found() == true );
	}

	SECTION("attribute extraction decoded")
	{
		class KHTMLScanner : public KHTMLParser
		{
		public:

			bool Found() const { return m_bFound; }

		protected:

			virtual void Object(KHTMLObject& Object) override
			{
				if (Object.Type() == KHTMLTag::TYPE)
				{
					KHTMLTag& tag = static_cast<KHTMLTag&>(Object);
					if (tag.Attribute("class") == "shallow&close")
					{
						m_bFound = true;
					}
				}
			}

		private:

			bool m_bFound { false };

		};

		KHTMLScanner HTMLScanner;
		HTMLScanner.EmitEntitiesAsUTF8();
		HTMLScanner.Parse(sHTML);
		CHECK ( HTMLScanner.Found() == true );
	}

	SECTION("script extraction")
	{
		class KHTMLScanner : public KHTMLParser
		{
		public:

			const KString& GetScript() const { return m_sScript; }

		protected:

			virtual void Script(char ch) override
			{
				m_sScript += ch;
			}

		private:

			KString m_sScript;

		};

		KHTMLScanner HTMLScanner;
		HTMLScanner.Parse(sHTML);
		CHECK ( HTMLScanner.GetScript() == sScript );
	}

	SECTION("bad tag")
	{
		class KHTMLScanner : public KHTMLParser
		{
		public:

			const KString& GetInvalid() const { return m_sInvalid; }

		protected:

			virtual void Invalid(char ch) override
			{
				m_sInvalid += ch;
			}

		private:

			KString m_sInvalid;

		};

		KHTMLScanner HTML;
		bool bOK = HTML.Parse("<html><body>test<br/ name='value'></body></html>");
		CHECK ( bOK == true );
		CHECK ( HTML.GetInvalid() == "<br/ name='value'>" );
	}

	SECTION("serialization escapes text")
	{
		KStringView sIn = "a<b>&\"'c";

		KHTMLText Text(sIn);
		KString sOut;
		Text.Serialize(sOut);
		CHECK ( sOut == "a&lt;b&gt;&amp;\"'c" );

		KString sStreamed;
		{
			KOutStringStream oss(sStreamed);
			Text.Serialize(oss);
		}
		CHECK ( sStreamed == sOut );

		// text that is marked as entity encoded stays as it is
		KHTMLText Encoded("a &lt; b", true);
		sOut.clear();
		Encoded.Serialize(sOut);
		CHECK ( sOut == "a &lt; b" );

		// text that is longer than one block of output
		KString sLong;
		KString sExpected;

		for (std::size_t iCount = 0; iCount < 100; ++iCount)
		{
			sLong     += "some text & <more> of it, ";
			sExpected += "some text &amp; &lt;more&gt; of it, ";
		}

		KHTMLText Long(sLong);
		sOut.clear();
		Long.Serialize(sOut);
		CHECK ( sOut == sExpected );

		sStreamed.clear();
		{
			KOutStringStream oss(sStreamed);
			Long.Serialize(oss);
		}
		CHECK ( sStreamed == sExpected );
	}

	SECTION("serialization escapes attribute values")
	{
		KStringView sIn = "a<b>&\"'c";
		KString sOut;

		// the quote character that does not delimit the value stays as it is
		KHTMLAttribute DoubleQuoted("title", sIn, '"');
		DoubleQuoted.Serialize(sOut);
		CHECK ( sOut == "title=\"a&lt;b&gt;&amp;&quot;'c\"" );

		KHTMLAttribute SingleQuoted("title", sIn, '\'');
		sOut.clear();
		SingleQuoted.Serialize(sOut);
		CHECK ( sOut == "title='a&lt;b&gt;&amp;\"&apos;c'" );

		// a value that is marked as entity encoded stays as it is
		KHTMLAttribute Encoded("title", "a &lt; b", '"', true);
		sOut.clear();
		Encoded.Serialize(sOut);
		CHECK ( sOut == "title=\"a &lt; b\"" );
	}
}
