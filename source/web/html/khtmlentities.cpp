/*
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

// This file implements all of khtmlentities.h that does not need the large
// named entity list. The other functions are implemented in khtmlentities5.cpp.

#include <dekaf2/web/html/khtmlentities.h>
#include <dekaf2/core/strings/kutf.h>
#include <dekaf2/core/strings/kstringutils.h>
#include <dekaf2/core/types/kctype.h>
#include <dekaf2/io/readwrite/kwrite.h>
#include <dekaf2/core/strings/bits/kfindsetofchars.h>
#include <algorithm>
#include <array>

DEKAF2_NAMESPACE_BEGIN

namespace {

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// A set out of the characters <>&"', with a test for one character and a search
/// in a string
class MandatorySet
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{

//------
public:
//------

	//-----------------------------------------------------------------------------
	constexpr MandatorySet(const char* sChars)
	//-----------------------------------------------------------------------------
	: m_Set(sChars)
	, m_iBits(Bits(sChars))
	{
	}

	//-----------------------------------------------------------------------------
	/// returns true if ch is in the set
	constexpr bool contains(char ch) const
	//-----------------------------------------------------------------------------
	{
		// all five characters lie in the 32 codes from the double quote on
		return (static_cast<unsigned char>(ch) - static_cast<unsigned int>('"')) < 32u
			&& ((m_iBits >> (static_cast<unsigned char>(ch) - static_cast<unsigned int>('"'))) & 1u) != 0;
	}

	//-----------------------------------------------------------------------------
	/// returns the position of the first character of the set in sText, or npos
	KStringView::size_type find_first_in(KStringView sText) const
	//-----------------------------------------------------------------------------
	{
		return m_Set.find_first_in(sText);
	}

//------
private:
//------

	//-----------------------------------------------------------------------------
	static constexpr uint32_t Bits(const char* sChars)
	//-----------------------------------------------------------------------------
	{
		return (*sChars == 0) ? 0u : ((1u << (*sChars - '"')) | Bits(sChars + 1));
	}

	KFindSetOfChars m_Set;
	uint32_t        m_iBits;

}; // MandatorySet

constexpr MandatorySet s_Any          { "<>&\"'" };
constexpr MandatorySet s_Content      { "<>&"    };
constexpr MandatorySet s_DoubleQuoted { "<>&\""  };
constexpr MandatorySet s_SingleQuoted { "<>&'"   };

//-----------------------------------------------------------------------------
/// returns the characters that get replaced in a context
inline const MandatorySet& GetSet(KHTMLEntity::Context context)
//-----------------------------------------------------------------------------
{
	switch (context)
	{
		case KHTMLEntity::Context::Any:
			return s_Any;

		case KHTMLEntity::Context::Content:
			return s_Content;

		case KHTMLEntity::Context::DoubleQuoted:
			return s_DoubleQuoted;

		case KHTMLEntity::Context::SingleQuoted:
			return s_SingleQuoted;
	}

	return s_Any;

} // GetSet

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// An entity, filled up to eight characters: it gets copied with all eight, which
/// takes one move instead of a call for a copy of varying size.
struct PaddedEntity
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{
	//-----------------------------------------------------------------------------
	/// writes all eight characters to it, and returns the position behind the entity
	template<class Iterator>
	Iterator CopyTo(Iterator it) const
	//-----------------------------------------------------------------------------
	{
		std::copy_n(Chars.begin(), Chars.size(), it);
		return it + iSize;
	}

	std::array<char, 8> Chars;
	std::size_t         iSize;
};

//-----------------------------------------------------------------------------
/// returns the entity for one of the characters <>&"'
inline const PaddedEntity& MandatoryEntity(char ch)
//-----------------------------------------------------------------------------
{
	static constexpr PaddedEntity s_Quot { {{ '&', 'q', 'u', 'o', 't', ';', 0, 0 }}, 6 };
	static constexpr PaddedEntity s_Amp  { {{ '&', 'a', 'm', 'p', ';', 0, 0, 0 }}  , 5 };
	static constexpr PaddedEntity s_Apos { {{ '&', 'a', 'p', 'o', 's', ';', 0, 0 }}, 6 };
	static constexpr PaddedEntity s_Lt   { {{ '&', 'l', 't', ';', 0, 0, 0, 0 }}    , 4 };
	static constexpr PaddedEntity s_Gt   { {{ '&', 'g', 't', ';', 0, 0, 0, 0 }}    , 4 };

	switch (ch)
	{
		case '"':
			return s_Quot;

		case '&':
			return s_Amp;

		case '\'':
			return s_Apos;

		case '<':
			return s_Lt;

		default:
			// the remaining character is >
			return s_Gt;
	}

} // MandatoryEntity

//-----------------------------------------------------------------------------
inline void Write(KStringRef& sOut, KStringView sText)
//-----------------------------------------------------------------------------
{
	sOut.append(sText.begin(), sText.end());
}

//-----------------------------------------------------------------------------
inline void Write(std::ostream& Out, KStringView sText)
//-----------------------------------------------------------------------------
{
	kWrite(Out, sText.data(), sText.size());
}

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// Collects the output for a string or a stream in a buffer, and writes it in
/// pieces of the size of the buffer. Text that is dense with entities takes few
/// calls for the output that way.
template<class Output>
class BufferedOutput
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{

//------
public:
//------

	using Buffer = std::array<char, 256>;

	//-----------------------------------------------------------------------------
	BufferedOutput(Output& Out)
	//-----------------------------------------------------------------------------
	: m_Out(Out)
	{
		// the buffer stays without initial values
		m_it = m_Buffer.begin();
	}

	//-----------------------------------------------------------------------------
	/// Makes room for iSize characters, and returns the position to write them to.
	/// The caller writes through its own iterator and passes it to Written(): a
	/// position that is kept in this object would be read again after each character,
	/// as a character written into the buffer could have changed it.
	Buffer::iterator MakeRoom(std::size_t iSize)
	//-----------------------------------------------------------------------------
	{
		if (Room() < iSize)
		{
			Flush();
		}

		return m_it;
	}

	//-----------------------------------------------------------------------------
	/// sets the end of the characters that were written to the position from MakeRoom()
	void Written(Buffer::iterator it)
	//-----------------------------------------------------------------------------
	{
		m_it = it;
	}

	//-----------------------------------------------------------------------------
	/// adds an entity
	void Add(const PaddedEntity& Entity)
	//-----------------------------------------------------------------------------
	{
		m_it = Entity.CopyTo(MakeRoom(Entity.Chars.size()));
	}

	//-----------------------------------------------------------------------------
	/// adds text. Text that is larger than the room in the buffer is written at once.
	void Add(KStringView sText)
	//-----------------------------------------------------------------------------
	{
		if (sText.size() <= Room())
		{
			m_it = std::copy(sText.begin(), sText.end(), m_it);
		}
		else
		{
			Flush();
			Write(m_Out, sText);
		}
	}

	//-----------------------------------------------------------------------------
	/// writes the content of the buffer
	void Flush()
	//-----------------------------------------------------------------------------
	{
		Write(m_Out, KStringView(m_Buffer.data(), static_cast<std::size_t>(m_it - m_Buffer.begin())));
		m_it = m_Buffer.begin();
	}

//------
private:
//------

	//-----------------------------------------------------------------------------
	std::size_t Room() const
	//-----------------------------------------------------------------------------
	{
		return static_cast<std::size_t>(m_Buffer.end() - m_it);
	}

	Output&          m_Out;
	Buffer           m_Buffer;
	Buffer::iterator m_it;

}; // BufferedOutput

//-----------------------------------------------------------------------------
/// Writes sIn with the characters of the set replaced by their entities.
template<class Output>
void Escape(Output& Out, KStringView sIn, const MandatorySet& Set)
//-----------------------------------------------------------------------------
{
	auto iPos = Set.find_first_in(sIn);

	if (iPos == KStringView::npos)
	{
		// nothing to replace
		Write(Out, sIn);
		return;
	}

	BufferedOutput<Output> Buffered(Out);

	Buffered.Add(sIn.substr(0, iPos));
	sIn.remove_prefix(iPos);

	// a piece of text between two replaced characters counts as short below this size
	static constexpr std::size_t iShortPiece = 16;
	// true after a short piece
	bool bDense = false;

	do
	{
		// sIn starts with a character to replace
		const auto& Entity = MandatoryEntity(sIn.front());
		auto it = Entity.CopyTo(Buffered.MakeRoom(Entity.Chars.size() + iShortPiece));
		sIn.remove_prefix(1);

		if (bDense)
		{
			// The last piece was short: expect the next one to be short as well, and
			// copy it character by character. For a short piece that takes less time
			// than a search with the set.
			auto iShort = std::min(sIn.size(), iShortPiece);
			std::size_t iCopied = 0;

			while (iCopied < iShort && !Set.contains(sIn[iCopied]))
			{
				*it++ = sIn[iCopied++];
			}

			sIn.remove_prefix(iCopied);
			bDense = iCopied < iShortPiece;
		}

		Buffered.Written(it);

		if (!bDense)
		{
			// search the next character to replace with the set, and copy the text in front of it
			auto iPiece = std::min(Set.find_first_in(sIn), sIn.size());

			Buffered.Add(sIn.substr(0, iPiece));
			sIn.remove_prefix(iPiece);
			bDense = iPiece < iShortPiece;
		}
	}
	while (!sIn.empty());

	Buffered.Flush();

} // Escape

/// what Encode() does with a character
enum class Action : uint8_t
{
	Keep,   ///< stays as it is
	Entity, ///< is replaced by its named entity
	Hex     ///< is replaced by a numerical entity
};

//-----------------------------------------------------------------------------
/// returns what Encode() does with a codepoint
Action GetAction(uint32_t ch)
//-----------------------------------------------------------------------------
{
	auto Property = KCodePoint(ch).GetProperty();

	if (Property.IsAlNum() || Property.IsSpace())
	{
		return Action::Keep;
	}

	if (Property.IsPunct())
	{
		return (ch < 128 && s_Any.contains(static_cast<char>(ch))) ? Action::Entity : Action::Keep;
	}

	return Action::Hex;

} // GetAction

using ASCIIActions = std::array<Action, 128>;

//-----------------------------------------------------------------------------
/// returns the actions for the ASCII characters, to get them with one lookup
const ASCIIActions& GetASCIIActions()
//-----------------------------------------------------------------------------
{
	static const ASCIIActions s_Actions = []
	{
		ASCIIActions Actions;

		for (uint32_t ch = 0; ch < Actions.size(); ++ch)
		{
			Actions[ch] = GetAction(ch);
		}

		return Actions;
	}();

	return s_Actions;

} // GetASCIIActions

} // end of anonymous namespace

//-----------------------------------------------------------------------------
void KHTMLEntity::ToHex(uint32_t ch, KStringRef& sOut)
//-----------------------------------------------------------------------------
{
	sOut += "&#x";
	sOut += kUnsignedToString<KStringRef>(ch, 16, true, false);
	sOut += ';';
}

//-----------------------------------------------------------------------------
void KHTMLEntity::ToMandatoryEntity(uint32_t ch, KStringRef& sOut)
//-----------------------------------------------------------------------------
{
	switch (ch)
	{
		case '"':
			sOut += "&quot;";
			return;
		case '&':
			sOut += "&amp;";
			return;
		case '\'':
			sOut += "&apos;";
			return;
		case '<':
			sOut += "&lt;";
			return;
		case '>':
			sOut += "&gt;";
			return;
		default:
			kutf::ToUTF(ch, sOut);
			return;
	}

} // kMandatoryEntity

//-----------------------------------------------------------------------------
void KHTMLEntity::AppendMandatory(KStringRef& sAppendTo, KStringView sIn, Context context)
//-----------------------------------------------------------------------------
{
	Escape(sAppendTo, sIn, GetSet(context));

} // AppendMandatory

//-----------------------------------------------------------------------------
void KHTMLEntity::EncodeMandatory(std::ostream& Out, KStringView sIn, Context context)
//-----------------------------------------------------------------------------
{
	Escape(Out, sIn, GetSet(context));

} // EncodeMandatory

//-----------------------------------------------------------------------------
KString KHTMLEntity::EncodeMandatory(KStringView sIn, Context context)
//-----------------------------------------------------------------------------
{
	KString sOut;
	AppendMandatory(sOut, sIn, context);
	return sOut;

} // EncodeMandatory

//-----------------------------------------------------------------------------
KString KHTMLEntity::Encode(KStringView sIn)
//-----------------------------------------------------------------------------
{
	KString sRet;

	BufferedOutput<KStringRef> Buffered(sRet.str());

	const auto& ASCII = GetASCIIActions();

	auto it = sIn.begin();
	auto ie = sIn.end();
	// the start of the text that stays as it is, and gets copied in one piece
	std::size_t iStart = 0;

	while (it != ie)
	{
		auto iChar = static_cast<std::size_t>(it - sIn.begin());
		auto ch    = kutf::CodepointFromUTF8(it, ie);

		// a sequence that is not UTF8 stays as it is
		auto action = (ch < ASCII.size())             ? ASCII[ch]
		            : (ch == kutf::INVALID_CODEPOINT) ? Action::Keep
		            :                                   GetAction(ch);

		if (action == Action::Keep)
		{
			continue;
		}

		Buffered.Add(sIn.substr(iStart, iChar - iStart));
		iStart = static_cast<std::size_t>(it - sIn.begin());

		if (action == Action::Entity)
		{
			Buffered.Add(MandatoryEntity(static_cast<char>(ch)));
		}
		else
		{
			Buffered.Flush();
			ToHex(ch, sRet.str());
		}
	}

	Buffered.Add(sIn.substr(iStart));
	Buffered.Flush();

	return sRet;

} // kHTMLEntityEncode

DEKAF2_NAMESPACE_END
