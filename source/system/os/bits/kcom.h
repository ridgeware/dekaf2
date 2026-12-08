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

#pragma once

/// @file kcom.h
/// Scope objects for COM on Windows: the initialization of COM for a thread,
/// an interface pointer, a string and a variant.

#include <dekaf2/core/init/kdefinitions.h>

#ifdef DEKAF2_IS_WINDOWS

#include <dekaf2/core/strings/kstring.h>
#include <dekaf2/core/strings/kstringview.h>
#include <dekaf2/core/strings/kutf.h>
// windows.h includes the old winsock.h, which clashes with the winsock2.h that
// other headers of dekaf2 include after this one, unless winsock2.h comes first
#include <winsock2.h>
#include <windows.h>
#include <objbase.h>
#include <oleauto.h>
#include <string>

DEKAF2_NAMESPACE_BEGIN

namespace detail {
namespace kcom {

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// Initializes COM for the calling thread until the scope ends. A thread that
/// has COM already keeps it as it is, also with the other threading model.
class ComScope
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{

//------
public:
//------

	explicit ComScope(DWORD iModel = COINIT_MULTITHREADED)
	: m_Result(::CoInitializeEx(nullptr, iModel))
	{
	}

	~ComScope()
	{
		if (SUCCEEDED(m_Result))
		{
			::CoUninitialize();
		}
	}

	ComScope(const ComScope&) = delete;
	ComScope& operator=(const ComScope&) = delete;

//------
private:
//------

	HRESULT m_Result;

}; // ComScope

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// An interface pointer, released when the scope ends
template<typename T>
class ComPtr
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{

//------
public:
//------

	ComPtr() = default;

	~ComPtr()
	{
		if (m_p)
		{
			m_p->Release();
		}
	}

	ComPtr(const ComPtr&) = delete;
	ComPtr& operator=(const ComPtr&) = delete;

	/// for a call that hands out the interface - the object must be empty
	T** operator&()        { return &m_p; }
	T*  operator->() const { return m_p;  }
	T*  get()        const { return m_p;  }
	explicit operator bool() const { return m_p != nullptr; }

//------
private:
//------

	T* m_p { nullptr };

}; // ComPtr

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// A string of COM (BSTR), freed when the scope ends
class ComString
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{

//------
public:
//------

	ComString() = default;

	explicit ComString(KStringView sText)
	{
		auto sWide = kutf::Convert<std::wstring>(sText);
		m_sText    = ::SysAllocStringLen(sWide.data(), static_cast<UINT>(sWide.size()));
	}

	~ComString() { ::SysFreeString(m_sText); }

	ComString(const ComString&) = delete;
	ComString& operator=(const ComString&) = delete;

	/// for a call that takes a string
	operator BSTR() const { return m_sText; }
	/// for a call that hands out a string - the object must be empty
	BSTR* operator&()     { return &m_sText; }

	/// the string as UTF-8
	KString str() const
	{
		return m_sText ? kutf::Convert<KString>(std::wstring(m_sText, ::SysStringLen(m_sText))) : KString();
	}

//------
private:
//------

	BSTR m_sText { nullptr };

}; // ComString

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// A variant of COM, empty or with a string, cleared when the scope ends
class ComVariant
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{

//------
public:
//------

	ComVariant() { ::VariantInit(&m_Value); }

	explicit ComVariant(KStringView sText)
	{
		::VariantInit(&m_Value);
		*this = sText;
	}

	~ComVariant() { ::VariantClear(&m_Value); }

	ComVariant(const ComVariant&) = delete;
	ComVariant& operator=(const ComVariant&) = delete;

	/// makes the variant a string
	ComVariant& operator=(KStringView sText)
	{
		auto sWide = kutf::Convert<std::wstring>(sText);

		::VariantClear(&m_Value);
		m_Value.vt      = VT_BSTR;
		m_Value.bstrVal = ::SysAllocStringLen(sWide.data(), static_cast<UINT>(sWide.size()));

		return *this;
	}

	/// for a call that takes a variant by value: the copy shares the string
	/// with this object and is valid as long as it
	operator VARIANT() const { return m_Value; }

//------
private:
//------

	VARIANT m_Value;

}; // ComVariant

} // end of namespace kcom
} // end of namespace detail

DEKAF2_NAMESPACE_END

#endif // DEKAF2_IS_WINDOWS
