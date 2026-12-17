/*
//
// DEKAF(tm): Lighter, Faster, Smarter (tm)
//
// Copyright (c) 2020, Ridgeware, Inc.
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

#include <dekaf2/io/streams/kcountingstreambuf.h>
#include <dekaf2/io/streams/kstreambuf.h>
#include <algorithm>
#include <cstddef>
#include <limits>

DEKAF2_NAMESPACE_BEGIN

//-----------------------------------------------------------------------------
bool KCountingOutputStreamBuf::Output(char ch)
//-----------------------------------------------------------------------------
{
	if (Write(ch) == traits_type::eof())
	{
		return false;
	}
	++m_iCount;
	return true;

} // Output

//-----------------------------------------------------------------------------
bool KCountingOutputStreamBuf::Output(KStringView sOut)
//-----------------------------------------------------------------------------
{
	auto iWrote = Write(sOut);
	m_iCount   += iWrote;
	return iWrote == sOut.size();

} // Output


//-----------------------------------------------------------------------------
KCountingInputStreamBuf::int_type KCountingInputStreamBuf::Inspect(char_type ch)
//-----------------------------------------------------------------------------
{
	++m_iCount;
	// a char of 0xff must not become eof
	return traits_type::to_int_type(ch);
}

//-----------------------------------------------------------------------------
std::streamsize KCountingInputStreamBuf::Inspect(char* sBuffer, std::streamsize iSize)
//-----------------------------------------------------------------------------
{
	m_iCount += iSize;
	return iSize;
}

//-----------------------------------------------------------------------------
KCountingInputStreamBuf::~KCountingInputStreamBuf()
//-----------------------------------------------------------------------------
{
	CloseWindow();
}

//-----------------------------------------------------------------------------
void KCountingInputStreamBuf::ResetCount()
//-----------------------------------------------------------------------------
{
	CloseWindow();
	m_iCount = 0;
}

//-----------------------------------------------------------------------------
void KCountingInputStreamBuf::CloseWindow()
//-----------------------------------------------------------------------------
{
	if (m_bWindow)
	{
		// the parent still stands at the start of the window
		auto iRead = gptr() - eback();

		detail::KStreamBufGetArea::Skip(*ParentStreamBuf(), static_cast<int>(iRead));
		m_iCount += iRead;
		setg(nullptr, nullptr, nullptr);
		m_bWindow = false;
	}

} // CloseWindow

//-----------------------------------------------------------------------------
std::streambuf::int_type KCountingInputStreamBuf::underflow()
//-----------------------------------------------------------------------------
{
	if (m_bNoGetArea)
	{
		// take one character from the parent
		return KInStreamBufAdaptor::underflow();
	}

	CloseWindow();

	// have the parent fill its get area, without taking a character from it
	auto ch = ParentStreamBuf()->sgetc();

	if (traits_type::eq_int_type(traits_type::eof(), ch))
	{
		return ch;
	}

	auto it = detail::KStreamBufGetArea::Next(*ParentStreamBuf());
	auto ie = detail::KStreamBufGetArea::End (*ParentStreamBuf());

	if (it == ie)
	{
		// the parent has no get area, and is not asked for one again
		m_bNoGetArea = true;

		return KInStreamBufAdaptor::underflow();
	}

	// Show the get area of the parent as the own one. The parent stays at its start
	// until the window gets closed, and moves by what was read from it then. A stream
	// buffer skips an int at most.
	ie = it + std::min(ie - it, static_cast<std::ptrdiff_t>(std::numeric_limits<int>::max()));

	setg(it, it, ie);
	m_bWindow = true;

	return ch;

} // underflow

//-----------------------------------------------------------------------------
std::streamsize KCountingInputStreamBuf::xsgetn(char_type* s, std::streamsize n)
//-----------------------------------------------------------------------------
{
	// the base class reads from the parent, which has to stand behind what was read
	CloseWindow();

	return KInStreamBufAdaptor::xsgetn(s, n);

} // xsgetn

//-----------------------------------------------------------------------------
std::streambuf::pos_type KCountingInputStreamBuf::seekoff(off_type off,
                                                          std::ios_base::seekdir dir,
                                                          std::ios_base::openmode which)
//-----------------------------------------------------------------------------
{
	// the parent seeks from where it stands
	CloseWindow();

	return KInStreamBufAdaptor::seekoff(off, dir, which);

} // seekoff

DEKAF2_NAMESPACE_END
