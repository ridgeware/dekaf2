/*
//
// DEKAF(tm): Lighter, Faster, Smarter(tm)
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
//
*/

#pragma once


/// @file kjson.h
#include "kconfiguration.h"
#include <dekaf2/core/logging/klog.h> // needed for JSON_THROW_USER

#ifndef DEKAF2_WRAPPED_KJSON
	// When we define DEKAF2_WRAPPED_KJSON we effectively switch off stack trace
	// generation for JSON exceptions, as we do not need it anymore for error search
	#define JSON_THROW_USER(exception) { kJSONTrace(); throw exception; }

	// we definitely want to use implicit conversions, else all hell breaks loose
	#define JSON_USE_IMPLICIT_CONVERSIONS 1

	// and set the define that KJSON2 is disabled!
	#ifdef DEKAF2_KJSON2_IS_DISABLED
		#undef DEKAF2_KJSON2_IS_DISABLED
	#endif
	#define DEKAF2_KJSON2_IS_DISABLED 1
#else
	// we do _not_ want to use implicit conversions, because otherwise, with gcc,
	// the converting operator of LJSON creates ambiguities with KJSON2 even
	// when the overload would not resolve (because it is private). This does
	// not happen with clang though, so we could make this a conditional based
	// on the compiler, but that would make the code behave differently depending
	// on the compiler.
	#define JSON_USE_IMPLICIT_CONVERSIONS 0
	// also, disable three way comparison, it does not work currently
	// with KString and JSON
	#define JSON_HAS_THREE_WAY_COMPARISON 0
#endif

#include <dekaf2/core/errors/kcrashexit.h>

#define JSON_ASSERT(bMustBeTrue) { DEKAF2_PREFIX kAssert(bMustBeTrue, "crash in KJSON"); }

#if !defined(NDEBUG) \
 && !defined(DEKAF2_USE_PRECOMPILED_HEADERS) \
 && !defined(DEKAF2_WRAPPED_KJSON)
	// add exact location to json exceptions in debug mode - we switch them off
	// in release mode because they come with a modest cost
	// This works starting with nlohmann::json v3.10.0
	// Unfortunately NDEBUG is set when precompiling headers - do not use
	// this with PCH, the symbols will not match when linking from external code
	#define JSON_DIAGNOSTICS 1
	// Note: switching diagnostics to 1 changes the debug output, so tests may
	// need to be readjusted
#endif

// disable _json literals in global namespace
#define JSON_USE_GLOBAL_UDLS 0

#if __cplusplus > 201402L && !defined(__cpp_lib_optional)
	// this is needed for some gcc 6.x versions which do
	// have a __cplusplus > 201402L but do not support
	// all C++17 features, e.g. no <optional> and inline
	// variables - nlohmann::json starting with v3.12.0
	// would break the build on those old gcc by its own
	// C++ detection - we override it here
	#define JSON_HAS_CPP_14
	#define JSON_HAS_CPP_11
#endif

// with -fvisibility=hidden the type_info of the nlohmann exceptions would be
// hidden, and a shared libdekaf2 and the program would each have their own: an
// exception thrown in the library, e.g. by kjson::Parse(), would not be caught
// as LJSON::exception in the program on macOS
#if defined(__GNUC__) && !DEKAF2_IS_WINDOWS
	#pragma GCC visibility push(default)
#endif
#include <nlohmann/json.hpp>
#if defined(__GNUC__) && !DEKAF2_IS_WINDOWS
	#pragma GCC visibility pop
#endif

#include <dekaf2/core/strings/kstring.h>
#include <dekaf2/core/strings/kstringview.h>
#include <dekaf2/io/readwrite/kreader.h>

#if DEKAF2_IS_WINDOWS
	// macros are evil
	#if defined(GetObject)
		#undef GetObject
	#endif
#endif

DEKAF2_NAMESPACE_BEGIN

/// @addtogroup data_json
/// @{

#ifndef DEKAF2_KJSON_UNCONSTRAINED_SERIALIZER
	#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ < 7
		#define DEKAF2_KJSON_UNCONSTRAINED_SERIALIZER 1
	#else
		#define DEKAF2_KJSON_UNCONSTRAINED_SERIALIZER 0
	#endif
#endif

#if DEKAF2_KJSON_UNCONSTRAINED_SERIALIZER

namespace kjson { namespace detail {

/// LJSON's serializer for GCC < 7: an nlohmann::adl_serializer whose to_json() is
/// shadowed by an unconstrained overload without noexcept specifier.
///
/// Background: GCC < 7 (like MSVC) instantiates the noexcept specifier of constructor
/// candidates already during overload resolution, e.g. for any is_constructible<LJSON, T>
/// check. nlohmann's CompatibleType constructor computes both its enable_if constraint
/// (through has_to_json) and its noexcept specifier by resolving json_serializer<U>::to_json(),
/// and adl_serializer's to_json() declaration in turn resolves ::nlohmann::to_json() with
/// all its constrained overloads, whose type traits run is_constructible<LJSON, X> for
/// nested value types X - on GCC < 7 this instantiates the constructor's noexcept specifier
/// again, now for X, and recurses infinitely once the chain revisits a type.
///
/// The unconstrained shadow makes both the constraint and the noexcept specifier resolve
/// immediately, without looking into ::nlohmann::to_json()'s overload set. The net effect
/// equals patching the constructor in json.hpp down to a !is_basic_json<U> constraint
/// without noexcept specifier (as dekaf2 did on the vendored copy before this serializer
/// existed): the constructor is never noexcept, and construction from a really incompatible
/// type fails with a hard error in the constructor's body instead of being SFINAEd away -
/// acceptable for such old compilers. from_json() and the type-aware to_json() resolution
/// in the constructor's body are inherited unchanged.
/// see notes/gcc6-kjsonserializer-repro.cpp for a compiler explorer reproduction.
template<typename ValueType, typename SFINAE = void>
struct KJsonSerializer : nlohmann::adl_serializer<ValueType, SFINAE>
{
	template<typename BasicJsonType, typename TargetType = ValueType>
	static void to_json(BasicJsonType& j, TargetType&& val)
	{
		::nlohmann::to_json(j, std::forward<TargetType>(val));
	}
};

} } // end of namespace kjson::detail

// the native nlohmann::json type, using KString instead of std::string though, and, for
// GCC < 7 only, our own serializer, which lets an unpatched nlohmann::json build there
using LJSON = nlohmann::basic_json<std::map, std::vector, DEKAF2_PREFIX KString,
                                   bool, std::int64_t, std::uint64_t, double,
                                   std::allocator, kjson::detail::KJsonSerializer>;

// LJSON with objects that keep their keys in insertion order - for building payloads
// for (spec violating) APIs that expect object keys in a fixed order. Key lookup is
// linear, so this is a type for building and serializing, not a general replacement
// for KJSON
using LOrderedJSON = nlohmann::basic_json<nlohmann::ordered_map, std::vector, DEKAF2_PREFIX KString,
                                          bool, std::int64_t, std::uint64_t, double,
                                          std::allocator, kjson::detail::KJsonSerializer>;

#else

// the native nlohmann::json type, using KString instead of std::string though
using LJSON = nlohmann::basic_json<std::map, std::vector, DEKAF2_PREFIX KString>;

// LJSON with objects that keep their keys in insertion order - for building payloads
// for (spec violating) APIs that expect object keys in a fixed order. Key lookup is
// linear, so this is a type for building and serializing, not a general replacement
// for KJSON
using LOrderedJSON = nlohmann::basic_json<nlohmann::ordered_map, std::vector, DEKAF2_PREFIX KString>;

#endif

#ifdef DEKAF2_WRAPPED_KJSON
	class KJSON2;
	using KJSON = KJSON2;
#else
	using KJSON = LJSON;
#endif

//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
namespace kjson
//:::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{
	/// advance a stream over leading spaces
	/// @return false if first non-space char could not be returned into the stream, true otherwise
	DEKAF2_PUBLIC bool SkipLeadingSpace(KInStream& InStream);

	/// maximum nesting depth of arrays and objects accepted by the Parse() functions.
	/// The parser itself is iterative, but serialization and comparison of the parsed
	/// document recurse once per level - a document nested deeper than a worker thread's
	/// stack allows would crash the process there. Deeper input is a parse error.
	constexpr std::size_t MaxParseDepth = 512;

	/// Parse a string, throws with KJSON::exception in case of error
	/// @param json the json output
	/// @param sJSON the input string to parse
	DEKAF2_PUBLIC
	void Parse (LJSON& json, KStringView sJSON);

	/// Parse a string, returns error in sError if any, never throws
	/// @param json the json output
	/// @param sJSON the input string to parse
	/// @param sError the error string
	DEKAF2_PUBLIC
	bool Parse (LJSON& json, KStringView sJSON, KStringRef& sError) noexcept;

	/// Parse a stream, throws with KJSON::exception in case of error
	/// @param json the json output
	/// @param InStream the input stream to parse
	DEKAF2_PUBLIC
	void Parse (LJSON& json, KInStream& InStream);

	/// Parse a stream, returns error in sError if any, never throws
	/// @param json the json output
	/// @param InStream the input stream to parse
	/// @param sError the error string
	DEKAF2_PUBLIC
	bool Parse (LJSON& json, KInStream& InStream, KStringRef& sError) noexcept;

	/// Returns parsed string as a JSON object
	/// if invalid, just return a null object on failure
	/// does NOT throw
	DEKAF2_NODISCARD DEKAF2_PUBLIC
	KJSON Parse (KStringView sJSON) noexcept;

	/// Returns parsed string as a JSON object
	/// if invalid, throw KError
	DEKAF2_NODISCARD DEKAF2_PUBLIC
	KJSON ParseOrThrow (KStringView sJSON);

	/// Returns parsed stream as a JSON object
	/// if invalid, just return a null object on failure
	/// does NOT throw
	DEKAF2_NODISCARD DEKAF2_PUBLIC
	KJSON Parse (KInStream& istream) noexcept;

	/// Returns parsed stream as a JSON object
	/// if invalid, throw KError
	DEKAF2_NODISCARD DEKAF2_PUBLIC
	KJSON ParseOrThrow (KInStream& istream);

	/// Serializes a json value into a string, with the output and the exceptions of LJSON::dump()
	/// @param json the json input
	/// @param iIndent the count of indent characters per level, negative for output in one line
	/// @param chIndent the indent character
	/// @param bEnsureASCII if true, characters above ASCII are written as escape sequences
	/// @param ErrorHandler what to do with a string that is no UTF-8
	DEKAF2_NODISCARD DEKAF2_PUBLIC
	KString Dump (const LJSON& json,
	              int   iIndent      = -1,
	              char  chIndent     = ' ',
	              bool  bEnsureASCII = false,
	              LJSON::error_handler_t ErrorHandler = LJSON::error_handler_t::strict);

	/// returns a string representation for the KJSON object, never throws
	/// @param json the json input
	DEKAF2_NODISCARD DEKAF2_PUBLIC
	KString Print (const LJSON& json) noexcept;

	/// Sets a JSON string from a KStringView, checks if the string was
	/// valid UTF8 or converts from (assumed) Latin1 to UTF8. That is
	/// needed to avoid throws from the KJSON serializer on invalid UTF8.
	/// Use this whenever you add string data coming from unreliable
	/// input.
	/// @param json the json output
	/// @param sInput the string input
	DEKAF2_PUBLIC
	void SetStringFromUTF8orLatin1(LJSON& json, KStringView sInput);

	/// Returns a string ref for a key, never throws. Returns empty ref
	/// for non-string values.
	/// @param json the json input
	/// @param sKey the key to search for
	DEKAF2_NODISCARD DEKAF2_PUBLIC
	const KString& GetStringRef(const LJSON& json, KStringView sKey) noexcept;

	/// Returns a string value for a key, never throws. Prints non-string
	/// values into string representation.
	/// @param json the json input
	/// @param sKey the key to search for
	DEKAF2_NODISCARD DEKAF2_PUBLIC
	KString GetString(const LJSON& json, KStringView sKey) noexcept;

	/// Returns a uint value for a key, never throws. Returns 0 if value was
	/// neither an integer nor a string representation of an integer.
	/// @param json the json input
	/// @param sKey the key to search for
	DEKAF2_NODISCARD DEKAF2_PUBLIC
	uint64_t GetUInt(const LJSON& json, KStringView sKey) noexcept;

	/// Returns an int value for a key, never throws. Returns 0 if value was
	/// neither an integer nor a string representation of an integer.
	/// @param json the json input
	/// @param sKey the key to search for
	DEKAF2_NODISCARD DEKAF2_PUBLIC
	int64_t GetInt(const LJSON& json, KStringView sKey) noexcept;

	/// Returns a bool value for a key, never throws. Returns 0 if value was
	/// neither an integer nor a string representation of an integer.
	/// @param json the json input
	/// @param sKey the key to search for
	DEKAF2_NODISCARD DEKAF2_PUBLIC
	bool GetBool(const LJSON& json, KStringView sKey) noexcept;

	/// Returns a const object ref for a key, never throws. Returns empty ref
	/// for non-object values.
	/// @param json the json input
	/// @param sKey the key to search for
	DEKAF2_NODISCARD DEKAF2_PUBLIC
	const LJSON& GetObjectRef (const LJSON& json, KStringView sKey) noexcept;

	/// returns a const object ref for a key, never throws. Returns empty
	/// object for non-object values.
	/// @param json the json input
	/// @param sKey the key to search for
	DEKAF2_NODISCARD DEKAF2_PUBLIC
	const LJSON& GetObject (const LJSON& json, KStringView sKey) noexcept;

	/// returns an array value for a key, never throws. Returns empty
	/// array for non-array values.
	/// @param json the json input
	/// @param sKey the key to search for
	DEKAF2_NODISCARD DEKAF2_PUBLIC
	const LJSON& GetArray (const LJSON& json, KStringView sKey) noexcept;

	/// returns true if the key exists, never throws
	/// @param json the json input
	/// @param sKey the key to search for
	DEKAF2_NODISCARD DEKAF2_PUBLIC
	bool Exists (const LJSON& json, KStringView sKey) noexcept;

	/// returns true if the key exists and contains an object, never throws
	/// @param json the json input
	/// @param sKey the key to search for
	DEKAF2_NODISCARD DEKAF2_PUBLIC
	bool IsObject (const LJSON& json, KStringView sKey) noexcept;

	/// returns true if the key exists and contains an array, never throws
	/// @param json the json input
	/// @param sKey the key to search for
	DEKAF2_NODISCARD DEKAF2_PUBLIC
	bool IsArray (const LJSON& json, KStringView sKey) noexcept;

	/// returns true if the key exists and contains a string, never throws
	/// @param json the json input
	/// @param sKey the key to search for
	DEKAF2_NODISCARD DEKAF2_PUBLIC
	bool IsString (const LJSON& json, KStringView sKey) noexcept;

	/// returns true if the key exists and contains an integer, never throws
	/// @param json the json input
	/// @param sKey the key to search for
	DEKAF2_NODISCARD DEKAF2_PUBLIC
	bool IsInteger (const LJSON& json, KStringView sKey) noexcept;

	/// returns true if the key exists and contains a float, never throws
	/// @param json the json input
	/// @param sKey the key to search for
	DEKAF2_NODISCARD DEKAF2_PUBLIC
	bool IsFloat (const LJSON& json, KStringView sKey) noexcept;

	/// returns true if the key exists and contains null, never throws
	/// @param json the json input
	/// @param sKey the key to search for
	DEKAF2_NODISCARD DEKAF2_PUBLIC
	bool IsNull (const LJSON& json, KStringView sKey) noexcept;

	/// returns true if the key exists and contains a bool, never throws
	/// @param json the json input
	/// @param sKey the key to search for
	DEKAF2_NODISCARD DEKAF2_PUBLIC
	bool IsBoolean (const LJSON& json, KStringView sKey) noexcept;

	/// adds the given integer to the given key, creates key if it does not yet exist
	DEKAF2_PUBLIC
	void Increment (LJSON& json, KStringView sKey, uint64_t iAddMe=1) noexcept;

	/// subtracts the given integer from the given key, creates key if it does not yet exist
	DEKAF2_PUBLIC
	void Decrement (LJSON& json, KStringView sKey, uint64_t iSubstractMe=1) noexcept;

	/// proper json string escaping
	/// @param sInput the unescaped input string
	/// @param sOutput the escaped output string
	DEKAF2_PUBLIC
	void Escape (KStringView sInput, KStringRef& sOutput);

	/// proper json string escaping
	/// @param sInput the unescaped input string
	/// @returns the escaped output string
	DEKAF2_NODISCARD DEKAF2_PUBLIC
	KString Escape (KStringView sInput);

	/// returns an iterator to the found element if object is a string array or an object and contains the given string, never throws
	DEKAF2_NODISCARD DEKAF2_PUBLIC
	LJSON::const_iterator Find (const LJSON& json, KStringView sString) noexcept;

	/// returns true if object is a string array or an object and contains the given string, never throws
	DEKAF2_NODISCARD DEKAF2_PUBLIC
	bool Contains (const LJSON& json, KStringView sString) noexcept;

	/// RecursiveMatchValue (json, m_sSearchX);
	DEKAF2_NODISCARD DEKAF2_PUBLIC
	bool RecursiveMatchValue (const LJSON& json, KStringView sSearch);

	/// merges objects or arrays, or arrays and objects
	DEKAF2_PUBLIC
	void Merge (LJSON& json1, LJSON json2);

	/// returns true if a selector seems to be a json pointer
	DEKAF2_PUBLIC
	bool IsJsonPointer(KStringView sSelector);

	/// returns true if a selector seems to be a json path
	DEKAF2_NODISCARD DEKAF2_PUBLIC
	bool IsJsonPath(KStringView sSelector);

	/// converts a json path into a json pointer
	DEKAF2_NODISCARD DEKAF2_PUBLIC
	KString ToJsonPointer(KStringView sSelector);

	/// use a path-style selector to isolate any type of value inside a JSON structure, never throws
	DEKAF2_NODISCARD DEKAF2_PUBLIC
	const LJSON& Select (const LJSON& json, KStringView sSelector) noexcept;

	/// use a path-style selector to isolate any type of value inside a JSON structure, never throws
	DEKAF2_NODISCARD DEKAF2_PUBLIC
	LJSON& Select (LJSON& json, KStringView sSelector) noexcept;

	/// use an integer selector to get an array value, never throws
	DEKAF2_NODISCARD DEKAF2_PUBLIC
	const LJSON& Select (const LJSON& json, std::size_t iSelector) noexcept;

	/// use an integer selector to get an array value, throws on error
	DEKAF2_NODISCARD DEKAF2_PUBLIC
	LJSON& Select (LJSON& json, std::size_t iSelector) noexcept;

	/// use a path-style selector to isolate a string inside a JSON structure, never throws
	/// e.g. data.object.payment.sources[0].creditCard.lastFourDigits
	/// or /data/object/payment/sources/0/creditCard/lastFourDigits
	DEKAF2_NODISCARD DEKAF2_PUBLIC
	const KString& SelectString (const LJSON& json, KStringView sSelector);

	/// use a path-style selector to isolate an object reference inside a JSON structure, never throws
	/// e.g. data.object.payment.sources[0].creditCard
	/// or /data/object/payment/sources/0/creditCard
	DEKAF2_NODISCARD DEKAF2_PUBLIC
	const LJSON& SelectObject (const LJSON& json, KStringView sSelector);

	/// helper to trim down the exception message
	DEKAF2_NODISCARD DEKAF2_PUBLIC
	const char* kStripJSONExceptionMessage(const char* sMessage) noexcept;

} // end of namespace kjson

// lift a few of the static methods into dekaf2's namespace

using kjson::Parse;
using kjson::Print;
using kjson::GetStringRef;
using kjson::GetString;
using kjson::GetUInt;
using kjson::GetInt;
using kjson::GetBool;
using kjson::GetArray;
using kjson::GetObjectRef;
using kjson::GetObject;
using kjson::Contains;
using kjson::Increment;
using kjson::Decrement;


/// @}

DEKAF2_NAMESPACE_END

#include <fmt/format.h>
#include <dekaf2/data/json/kjson2.h>

namespace DEKAF2_FORMAT_NAMESPACE {

template <>
struct formatter<DEKAF2_PREFIX LJSON> : formatter<string_view>
{
	template <typename FormatContext>
	auto format(const DEKAF2_PREFIX LJSON& json, FormatContext& ctx) const
	{
		return formatter<string_view>::format(DEKAF2_PREFIX kjson::Print(json), ctx);
	}
};

} // end of namespace DEKAF2_FORMAT_NAMESPACE
