
#include <cinttypes>
#include <dekaf2/time/duration/kprof.h>
#include <dekaf2/core/strings/kstring.h>
#include <dekaf2/core/strings/kstringview.h>
#include <dekaf2/core/strings/kstringutils.h>

using namespace dekaf2;

void kreplace_bench()
{
	dekaf2::KProf ps("-kReplace");

	KStringView svSource = "The quick brown fox jumps over the lazy dog and the quick brown fox rests";

	KString sLong(5000, '-');
	for (std::size_t i = 0; i < sLong.size(); i += 50)
	{
		sLong.replace(i, 5, "hello");
	}

	// like sLong, with a tenth of the hits
	KString sFewHits(5000, '-');
	for (std::size_t i = 0; i < sFewHits.size(); i += 500)
	{
		sFewHits.replace(i, 5, "hello");
	}

	// a text file of 10 MB: 200.000 lines of 50 bytes
	static constexpr std::size_t iLines = 200000;
	KString sText;
	sText.reserve(iLines * 50);
	for (std::size_t i = 0; i < iLines; ++i)
	{
		sText += "The quick brown fox jumps over the lazy dog 12345\n";
	}
	KString sTextCRLF(sText);
	kReplace(sTextCRLF, "\n", "\r\n");

	{
		dekaf2::KProf prof("kReplace string few hits");
		prof.SetMultiplier(50000);
		for (int ct = 0; ct < 50000; ++ct)
		{
			KString s(svSource);
			kReplace(s, "quick", "slow");
			KProf::Force(&s);
		}
	}
	{
		dekaf2::KProf prof("kReplace string no hit");
		prof.SetMultiplier(50000);
		for (int ct = 0; ct < 50000; ++ct)
		{
			KString s(svSource);
			kReplace(s, "xyz123", "replaced");
			KProf::Force(&s);
		}
	}
	{
		dekaf2::KProf prof("kReplace string many hits");
		prof.SetMultiplier(50000);
		for (int ct = 0; ct < 50000; ++ct)
		{
			KString s(svSource);
			kReplace(s, "the", "THE");
			KProf::Force(&s);
		}
	}
	{
		dekaf2::KProf prof("kReplace string grow");
		prof.SetMultiplier(50000);
		for (int ct = 0; ct < 50000; ++ct)
		{
			KString s(svSource);
			kReplace(s, "the", "a very long replacement string");
			KProf::Force(&s);
		}
	}
	{
		dekaf2::KProf prof("kReplace string shrink");
		prof.SetMultiplier(50000);
		for (int ct = 0; ct < 50000; ++ct)
		{
			KString s(svSource);
			kReplace(s, "the quick brown fox", "X");
			KProf::Force(&s);
		}
	}
	{
		dekaf2::KProf prof("kReplace char");
		prof.SetMultiplier(50000);
		for (int ct = 0; ct < 50000; ++ct)
		{
			KString s(svSource);
			kReplace(s, ' ', '_');
			KProf::Force(&s);
		}
	}
	{
		dekaf2::KProf prof("kReplace long many hits");
		prof.SetMultiplier(5000);
		for (int ct = 0; ct < 5000; ++ct)
		{
			KString s(sLong);
			kReplace(s, "hello", "world!");
			KProf::Force(&s);
		}
	}
	{
		// the string has room for the result already
		dekaf2::KProf prof("kReplace long many hits, reserved");
		prof.SetMultiplier(5000);
		for (int ct = 0; ct < 5000; ++ct)
		{
			KString s;
			s.reserve(sLong.size() + 100);
			s = sLong;
			kReplace(s, "hello", "world!");
			KProf::Force(&s);
		}
	}
	{
		dekaf2::KProf prof("kReplace long few hits grow");
		prof.SetMultiplier(5000);
		for (int ct = 0; ct < 5000; ++ct)
		{
			KString s(sFewHits);
			kReplace(s, "hello", "world!");
			KProf::Force(&s);
		}
	}
	{
		dekaf2::KProf prof("kReplace long few hits grow, reserved");
		prof.SetMultiplier(5000);
		for (int ct = 0; ct < 5000; ++ct)
		{
			KString s;
			s.reserve(sFewHits.size() + 10);
			s = sFewHits;
			kReplace(s, "hello", "world!");
			KProf::Force(&s);
		}
	}
	{
		dekaf2::KProf prof("kReplace long grow, first hit only");
		prof.SetMultiplier(5000);
		for (int ct = 0; ct < 5000; ++ct)
		{
			KString s(sLong);
			kReplace(s, "hello", "world!", 0, false);
			KProf::Force(&s);
		}
	}
	{
		dekaf2::KProf prof("kReplace long same size");
		prof.SetMultiplier(5000);
		for (int ct = 0; ct < 5000; ++ct)
		{
			KString s(sLong);
			kReplace(s, "hello", "world");
			KProf::Force(&s);
		}
	}
	{
		dekaf2::KProf prof("kReplace long shrink");
		prof.SetMultiplier(5000);
		for (int ct = 0; ct < 5000; ++ct)
		{
			KString s(sLong);
			kReplace(s, "hello", "hi");
			KProf::Force(&s);
		}
	}
	{
		// what the cases below spend outside of kReplace()
		dekaf2::KProf prof("kReplace 10MB copy only");
		prof.SetMultiplier(20);
		for (int ct = 0; ct < 20; ++ct)
		{
			KString s(sText);
			KProf::Force(&s);
		}
	}
	{
		dekaf2::KProf prof("kReplace 10MB LF to CRLF");
		prof.SetMultiplier(20);
		for (int ct = 0; ct < 20; ++ct)
		{
			KString s(sText);
			kReplace(s, "\n", "\r\n");
			KProf::Force(&s);
		}
	}
	{
		dekaf2::KProf prof("kReplace 10MB LF to CRLF, reserved");
		prof.SetMultiplier(20);
		for (int ct = 0; ct < 20; ++ct)
		{
			KString s;
			s.reserve(sText.size() + iLines);
			s = sText;
			kReplace(s, "\n", "\r\n");
			KProf::Force(&s);
		}
	}
	{
		// the same result as LF to CRLF, but with a search of two bytes: compares with CRLF to LF
		dekaf2::KProf prof("kReplace 10MB LF to CRLF, 2 byte search");
		prof.SetMultiplier(20);
		for (int ct = 0; ct < 20; ++ct)
		{
			KString s(sText);
			kReplace(s, "5\n", "5\r\n");
			KProf::Force(&s);
		}
	}
	{
		dekaf2::KProf prof("kReplace 10MB CRLF to LF");
		prof.SetMultiplier(20);
		for (int ct = 0; ct < 20; ++ct)
		{
			KString s(sTextCRLF);
			kReplace(s, "\r\n", "\n");
			KProf::Force(&s);
		}
	}
	{
		// the same result as CRLF to LF, but with a search of one byte: compares with LF to CRLF
		dekaf2::KProf prof("kReplace 10MB CRLF to LF, 1 byte search");
		prof.SetMultiplier(20);
		for (int ct = 0; ct < 20; ++ct)
		{
			KString s(sTextCRLF);
			kReplace(s, "\r", "");
			KProf::Force(&s);
		}
	}
	{
		dekaf2::KProf prof("kReplace 10MB word grow");
		prof.SetMultiplier(20);
		for (int ct = 0; ct < 20; ++ct)
		{
			KString s(sText);
			kReplace(s, "fox", "vixen");
			KProf::Force(&s);
		}
	}
}
