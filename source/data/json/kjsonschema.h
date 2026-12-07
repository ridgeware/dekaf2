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

/// @file kjsonschema.h
/// a validator for JSON documents against a JSON Schema of draft 2020-12

#include <dekaf2/core/init/kdefinitions.h>
#include <dekaf2/core/strings/kstring.h>
#include <dekaf2/core/strings/kstringview.h>
#include <dekaf2/core/strings/kregex.h>
#include <dekaf2/data/json/kjson.h>
#include <cstdint>
#include <deque>
#include <vector>

DEKAF2_NAMESPACE_BEGIN

/// @addtogroup data_json
/// @{

//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
/// Validates JSON documents against a JSON Schema of draft 2020-12.
///
/// The constructor translates the schema once: it resolves the references and
/// compiles the patterns. Validate() and Matches() are const and may be called
/// from several threads at the same time.
///
/// @code
/// KJSONSchema Schema(kjson::Parse(sSchema));
///
/// if (!Schema.Good())
/// {
///     // Schema.GetErrors() says why the schema is not usable
/// }
///
/// for (const auto& Finding : Schema.Validate(jDocument))
/// {
///     // Finding.sPointer is the place in the document, Finding.sMessage what is wrong there
/// }
/// @endcode
///
/// Implemented keywords: type, enum, const, minimum, maximum, exclusiveMinimum,
/// exclusiveMaximum, multipleOf, minLength, maxLength, pattern, format, minItems,
/// maxItems, uniqueItems, prefixItems, items, contains, minContains, maxContains,
/// minProperties, maxProperties, required, properties, patternProperties,
/// additionalProperties, propertyNames, dependentRequired, dependentSchemas,
/// allOf, anyOf, oneOf, not, if, then, else, $ref, $defs and definitions.
///
/// What differs from the standard:
/// - A reference has to point into the same document, as "#" or as a JSON
///   Pointer like "#/$defs/name". References to other documents, $anchor,
///   $dynamicRef, a $id below the root, unevaluatedProperties and
///   unevaluatedItems make a schema unusable.
/// - A keyword that is not known is reported as a note (GetNotes()), and is
///   ignored as the standard demands. A note points out a typing error like
///   additionalProperty, which otherwise weakens a schema without notice.
/// - format is checked for date-time (RFC 3339). Any other format is reported
///   as a note and not checked.
/// - A schema that names an older draft in $schema is read with the rules of
///   2020-12. The constructs that changed their meaning since (items as a list,
///   additionalItems, dependencies, a boolean exclusiveMinimum or
///   exclusiveMaximum, keywords next to $ref before 2019-09) make it unusable.
/// - A pattern is an expression in the syntax of ECMA-262, translated for RE2
///   (KRegex::Syntax::ECMAScript). A pattern that RE2 cannot compile, like one
///   with a lookahead or a back reference, makes the schema unusable.
/// - A document that is nested deeper than MaxDepth fails.
class DEKAF2_PUBLIC KJSONSchema
//::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::::
{

//------
public:
//------

	/// one finding of a validation, or about the schema itself
	struct Finding
	{
		/// the place in the document as a JSON Pointer, empty for the document itself.
		/// For a finding about the schema this is the place in the schema.
		KString sPointer;
		/// the keyword in the schema that the document violates, as a JSON Pointer.
		/// Empty for a finding about the schema.
		KString sSchemaPointer;
		/// what is wrong
		KString sMessage;
	};

	using Findings = std::vector<Finding>;

	/// the default for the largest count of findings that Validate() returns
	static constexpr std::size_t DefaultMaxFindings { 100 };

	/// the deepest nesting of arrays and objects in a document that is validated
	static constexpr std::size_t MaxDepth { 256 };

	//-----------------------------------------------------------------------------
	/// A validator without schema: it is not usable, and no document matches
	KJSONSchema();
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// @param jSchema the schema, an object or a boolean
	explicit KJSONSchema(const KJSON& jSchema);
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// @param sSchema the schema as JSON text
	template<typename String,
	         typename std::enable_if<detail::is_narrow_str<String>::value, int>::type = 0>
	explicit KJSONSchema(const String& sSchema)
	//-----------------------------------------------------------------------------
	{
		Parse(sSchema);
	}

	//-----------------------------------------------------------------------------
	/// @return false when the schema is not usable. Then GetErrors() says why,
	/// and no document matches.
	DEKAF2_NODISCARD
	bool Good() const noexcept
	//-----------------------------------------------------------------------------
	{
		return m_Errors.empty();
	}

	//-----------------------------------------------------------------------------
	/// @return what makes the schema unusable, empty for a usable schema
	DEKAF2_NODISCARD
	const Findings& GetErrors() const noexcept
	//-----------------------------------------------------------------------------
	{
		return m_Errors;
	}

	//-----------------------------------------------------------------------------
	/// @return what the validator ignores in the schema: keywords and formats it
	/// does not know
	DEKAF2_NODISCARD
	const Findings& GetNotes() const noexcept
	//-----------------------------------------------------------------------------
	{
		return m_Notes;
	}

	//-----------------------------------------------------------------------------
	/// Validates a document
	/// @param jDocument the document
	/// @param iMaxFindings the largest count of findings to return
	/// @return the findings, empty when the document is valid. With a schema that
	/// is not usable the one finding says so.
	DEKAF2_NODISCARD
	Findings Validate(const KJSON& jDocument, std::size_t iMaxFindings = DefaultMaxFindings) const;
	//-----------------------------------------------------------------------------

	//-----------------------------------------------------------------------------
	/// Validates a document without collecting findings, and stops at the first
	/// violation
	/// @param jDocument the document
	/// @return true when the document is valid
	DEKAF2_NODISCARD
	bool Matches(const KJSON& jDocument) const;
	//-----------------------------------------------------------------------------

//------
private:
//------

	using Index = std::uint32_t;

	/// the index for no node and no pattern
	static constexpr Index       None { static_cast<Index>(-1) };
	/// the value for no limit
	static constexpr std::size_t npos { static_cast<std::size_t>(-1) };

	enum class Format : std::uint8_t
	{
		None,
		DateTime
	};

	/// a compiled pattern and the expression as the schema has it
	struct Pattern
	{
		KRegex  Regex;
		KString sExpression;
	};

	/// a subschema for a property name
	struct Property
	{
		KString sName;
		Index   iNode;
	};

	/// a subschema for the property names that match a pattern
	struct PatternProperty
	{
		Index iPattern;
		Index iNode;
	};

	/// the properties that a property requires
	struct Dependency
	{
		KString              sName;
		std::vector<KString> Required;
	};

	/// one schema or subschema, with its subschemas as indexes into m_Nodes
	struct Node
	{
		/// the place of this schema in the schema document
		KString                      sPointer;
		/// a boolean schema that is false
		bool                         bNever           { false };
		// any type - the types as bits, 0 when absent
		std::uint8_t                 iTypes           { 0 };
		bool                         bHasConst        { false };
		bool                         bHasEnum         { false };
		LJSON                        Const;
		LJSON                        Enum;
		// numbers - null when absent
		LJSON                        Minimum;
		LJSON                        Maximum;
		LJSON                        ExclusiveMinimum;
		LJSON                        ExclusiveMaximum;
		LJSON                        MultipleOf;
		// strings
		std::size_t                  iMinLength       { 0 };
		std::size_t                  iMaxLength       { npos };
		Index                        iPattern         { None };
		Format                       StringFormat     { Format::None };
		// arrays
		bool                         bUniqueItems     { false };
		std::size_t                  iMinItems        { 0 };
		std::size_t                  iMaxItems        { npos };
		std::size_t                  iMinContains     { 1 };
		std::size_t                  iMaxContains     { npos };
		std::vector<Index>           PrefixItems;
		Index                        iItems           { None };
		Index                        iContains        { None };
		// objects
		std::size_t                  iMinProperties   { 0 };
		std::size_t                  iMaxProperties   { npos };
		std::vector<KString>         Required;
		std::vector<Property>        Properties;
		std::vector<PatternProperty> PatternProperties;
		Index                        iAdditionalProperties { None };
		Index                        iPropertyNames   { None };
		std::vector<Dependency>      DependentRequired;
		std::vector<Property>        DependentSchemas;
		// schemas for the same value
		Index                        iRef             { None };
		Index                        iNot             { None };
		Index                        iIf              { None };
		Index                        iThen            { None };
		Index                        iElse            { None };
		std::vector<Index>           AllOf;
		std::vector<Index>           AnyOf;
		std::vector<Index>           OneOf;
	};

	/// what the constructor needs while it translates the schema
	struct Builder;
	/// the state of one validation
	struct Context;
	/// what tells the alternatives of anyOf and oneOf apart
	struct Traits;

	void  Parse              (KStringView sSchema);
	void  Build              (const LJSON& jSchema);
	Index Compile            (Builder& Build, const LJSON& jSchema, KStringView sPointer);
	void  CompileKeyword     (Builder& Build, Node& Schema, const LJSON& jSchema, const KString& sKeyword, const LJSON& jValue);
	Index CompileChild       (Builder& Build, const Node& Schema, KStringView sKeyword, const LJSON& jValue);
	bool  CompileList        (Builder& Build, const Node& Schema, KStringView sKeyword, const LJSON& jValue, std::vector<Index>& List);
	bool  CompileProperties  (Builder& Build, const Node& Schema, KStringView sKeyword, const LJSON& jValue, std::vector<Property>& List);
	Index CompilePattern     (const KString& sExpression, KStringView sPointer);
	Index Resolve            (Builder& Build, KStringView sReference, KStringView sPointer);
	void  FindReferenceCycles();
	void  AddError           (KStringView sPointer, KString sMessage);
	void  AddNote            (KStringView sPointer, KString sMessage);

	bool  Check              (Index iNode, const LJSON& jValue, Context& Run) const;
	bool  CheckQuietly       (Index iNode, const LJSON& jValue, Context& Run) const;
	bool  CheckAnyType       (const Node& Schema, const LJSON& jValue, Context& Run) const;
	bool  CheckNumber        (const Node& Schema, const LJSON& jValue, Context& Run) const;
	bool  CheckString        (const Node& Schema, const LJSON& jValue, Context& Run) const;
	bool  CheckArray         (const Node& Schema, const LJSON& jValue, Context& Run) const;
	bool  CheckObject        (const Node& Schema, const LJSON& jValue, Context& Run) const;
	bool  CheckSchemas       (const Node& Schema, const LJSON& jValue, Context& Run) const;
	void  ReportAlternatives (const Node& Schema, KStringView sKeyword, const std::vector<Index>& Alternatives, const LJSON& jValue, Context& Run) const;
	void  GetTraits          (Index iNode, Traits& Found) const;
	bool  GetSingleValue     (Index iNode, Index& iHolder) const;

	// a deque, as a node is filled while its subschemas are added
	std::deque<Node>     m_Nodes;
	std::vector<Pattern> m_Patterns;
	Findings             m_Errors;
	Findings             m_Notes;

}; // KJSONSchema

/// @}

DEKAF2_NAMESPACE_END
