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
*/

#pragma once

/// @file kjsonsample.h
/// derives a JSON Schema from samples of JSON documents

#include <dekaf2/core/init/kdefinitions.h>
#include <dekaf2/core/strings/kstring.h>
#include <dekaf2/core/strings/kstringview.h>
#include <dekaf2/data/json/kjson.h>
#include <cstdint>
#include <vector>

DEKAF2_NAMESPACE_BEGIN

/// @addtogroup data_json
/// @{

//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// Derives a JSON Schema of draft 2020-12 from samples of JSON documents, as
/// they are written into a documentation or into a comment.
///
/// The schema is a start for a hand written one: it has the structure and the
/// types of the samples, and declares every key of an object as required.
/// Lengths, ranges, patterns and formats cannot be read from a sample.
///
/// @code
/// KJSONSample Sample(R"({ "name": "Jane", "tags": [ "a", ... ], "mode": "fast" | "slow" })");
///
/// if (Sample.Good())
/// {
///     kPrintLine("{}", Sample.GetSchema());
/// }
/// @endcode
///
/// A sample is a JSON document. Additionally accepted are:
/// - comments (// and /* */), and a remark in parentheses up to the end of the line
/// - a comma before a closing bracket, strings in single quotes, keys without quotes
/// - an ellipsis (..., or etc.) in an array or object for more of the same, and
///   as a value for any value
/// - a placeholder in angle brackets (<name>) as a value for any value, and as
///   a key for arbitrary keys (additionalProperties)
/// - the name of a type as a value: bool, boolean, string, str, int, integer,
///   uint, long, number, float, double, object, array
/// - any other word without quotes as a value, for any value
/// - alternatives, separated by |, also in braces ({0|1}): literals of one
///   type become an enum, all else the union of the types
/// - a ? after a key, for a key that is not required
///
/// A null as a value puts no constraint on the value. In an array, the schema
/// of the items is the union of all elements.
///
/// A key of an object is the name of a property, unless it has the form of
/// data. Such keys stand for arbitrary keys, like a placeholder, and the schema
/// names them in a $comment. A key has the form of data if it
/// - starts with a digit, like a number, a date or a hash
/// - contains a slash, like a URL, a path or a media type
/// - consists of groups of four or more hexadecimal digits that are joined by
///   dashes, with at least one decimal digit, like a UUID
///
/// Every further sample widens the schema: a key that is missing in one of the
/// samples is no longer required, and a value with differing types gets all of
/// them. Samples that are complete JSON documents are added to the schema as
/// examples.
class DEKAF2_PUBLIC KJSONSample
//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{

//------
public:
//------

	/// maximum nesting depth of arrays and objects in a sample
	static constexpr std::size_t MaxDepth { 256 };

	KJSONSample() = default;

	/// reads a first sample
	explicit KJSONSample(KStringView sSample)
	{
		Add(sSample);
	}

	/// Reads a sample from the start of sSample, and widens the schema by it.
	/// Text after the sample is not read.
	/// @return the count of bytes read, or 0 if the sample is not readable -
	/// GetError() and GetErrorLine() then say why, and the schema is unchanged
	std::size_t Add(KStringView sSample);

	/// returns false if the last sample was not readable
	DEKAF2_NODISCARD
	bool Good() const noexcept
	{
		return m_sError.empty();
	}

	/// returns what was wrong with the last sample, or an empty string
	DEKAF2_NODISCARD
	const KString& GetError() const noexcept
	{
		return m_sError;
	}

	/// returns the line of the last sample in which the error was found, starting at 1
	DEKAF2_NODISCARD
	std::size_t GetErrorLine() const noexcept
	{
		return m_iErrorLine;
	}

	/// returns the count of samples read
	DEKAF2_NODISCARD
	std::size_t size() const noexcept
	{
		return m_iSamples;
	}

	/// returns true if no sample was read
	DEKAF2_NODISCARD
	bool empty() const noexcept
	{
		return m_iSamples == 0;
	}

	/// Returns the schema as JSON, with the keys in the order of the samples.
	/// @param bPretty if true, the schema is written with line breaks and indents
	DEKAF2_NODISCARD
	KString GetSchema(bool bPretty = true) const;

//------
private:
//------

	struct Schema
	{
		enum Type : uint8_t
		{
			Null    = 1 << 0,
			Boolean = 1 << 1,
			Integer = 1 << 2,
			Number  = 1 << 3,
			String  = 1 << 4,
			Array   = 1 << 5,
			Object  = 1 << 6
		};

		KString                   sName;               // the key, if this is the schema of a property
		bool                      bRequired { true };  // for the schema of a property
		uint8_t                   iTypes    { 0 };     // a set of Type
		std::vector<LOrderedJSON> Enum;                // the allowed values
		std::vector<Schema>       Properties;
		std::vector<Schema>       Additional;          // none or one: the schema for arbitrary keys
		std::vector<KString>      DataKeys;            // keys of the samples that were taken as arbitrary keys
		std::vector<Schema>       Items;               // none or one
		std::vector<Schema>       AnyOf;

		bool IsAny       () const noexcept;
		bool IsTypesOnly () const noexcept;
		bool IsEnumOnly  () const noexcept;
		bool IsObjectOnly() const noexcept;
		bool IsArrayOnly () const noexcept;
	};

	class Reader;

	static Schema  Merge        (Schema Left, const Schema& Right);
	static void    MergeInto    (std::vector<Schema>& List, const Schema& Right);
	static void    AddDataKey   (Schema& schema, KStringView sKey);
	static bool    Same         (const Schema& Left, const Schema& Right);
	static void    AddKeywords  (LOrderedJSON& jSchema, const Schema& schema);

	Schema       m_Schema;
	LOrderedJSON m_jExamples;         // the samples that are complete documents, as an array
	KString      m_sError;
	std::size_t  m_iErrorLine { 0 };
	std::size_t  m_iSamples   { 0 };

}; // KJSONSample

/// @}

DEKAF2_NAMESPACE_END
