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

// kjsonschema: derives a JSON schema from samples, and validates JSON documents against a schema

#include <dekaf2/core/init/kdefinitions.h>
#include <dekaf2/core/init/dekaf2.h>
#include <dekaf2/core/strings/kstring.h>
#include <dekaf2/core/strings/kstringview.h>
#include <dekaf2/core/format/kformat.h>
#include <dekaf2/core/errors/kerror.h>
#include <dekaf2/data/json/kjson.h>
#include <dekaf2/data/json/kjsonsample.h>
#include <dekaf2/data/json/kjsonschema.h>
#include <dekaf2/io/readwrite/kreader.h>
#include <dekaf2/io/readwrite/kwriter.h>
#include <dekaf2/util/cli/koptions.h>
#include <vector>

using namespace DEKAF2_NAMESPACE_NAME;

namespace {

// a part of a file that may hold samples: a comment of a source file, or the whole of any other file
struct Block
{
	std::size_t iLine { 1 };  // the line of the file at which the block starts
	KString     sText;        // the text without the comment marks, with the same count of lines
};

// a sample found in a file
struct Found
{
	KString     sFile;
	std::size_t iLine { 0 };
	KString     sSample;      // empty if the sample is not readable
	KString     sError;
	std::size_t iErrorLine { 0 };
};

//-----------------------------------------------------------------------------
KString ReadFile(KStringViewZ sFile)
//-----------------------------------------------------------------------------
{
	KString sContent;

	if (sFile == "-")
	{
		KIn.ReadAll(sContent);
	}
	else if (!kReadAll(sFile, sContent))
	{
		throw KError(kFormat("cannot read file '{}'", sFile));
	}

	return sContent;

} // ReadFile

//-----------------------------------------------------------------------------
// returns true for a file in a language with comments in the syntax of C
bool IsSourceFile(KStringView sFile)
//-----------------------------------------------------------------------------
{
	auto iDot = sFile.rfind('.');

	if (iDot == KStringView::npos)
	{
		return false;
	}

	return sFile.substr(iDot + 1).ToLowerASCII().In("c,cc,cpp,cxx,h,hh,hpp,hxx,inl,m,mm,js,mjs,ts,tsx,jsx,java,kt,cs,go,rs,swift,php,scala,dart");

} // IsSourceFile

//-----------------------------------------------------------------------------
// removes the marks of a line comment from the start of a line
void RemoveLineCommentMark(KStringView& sLine)
//-----------------------------------------------------------------------------
{
	auto sTrimmed = sLine;
	sTrimmed.TrimLeft();

	if (sTrimmed.starts_with("//"))
	{
		sTrimmed.remove_prefix(sTrimmed.find_first_not_of('/'));
		sTrimmed.remove_prefix(" ");
		sLine = sTrimmed;
	}

} // RemoveLineCommentMark

//-----------------------------------------------------------------------------
// removes the marks of a block comment from a line
void RemoveBlockCommentMarks(KStringView& sLine)
//-----------------------------------------------------------------------------
{
	auto sTrimmed = sLine;
	sTrimmed.TrimLeft();

	if (sTrimmed.starts_with("/*"))
	{
		sTrimmed.remove_prefix(1);
		sTrimmed.remove_prefix(sTrimmed.find_first_not_of('*'));
		sLine = sTrimmed;
	}

	auto iEnd = sLine.rfind("*/");

	if (iEnd != KStringView::npos)
	{
		sLine.remove_suffix(sLine.size() - iEnd);
		sLine.TrimRight('*');
	}

	sTrimmed = sLine;
	sTrimmed.TrimLeft();

	if (sTrimmed.starts_with('*') && (sTrimmed.size() == 1 || sTrimmed[1] == ' ' || sTrimmed[1] == '\t'))
	{
		// the star that starts each line of the comment
		sTrimmed.remove_prefix(1);
		sTrimmed.remove_prefix(" ");
		sLine = sTrimmed;
	}
	else
	{
		RemoveLineCommentMark(sLine);
	}

} // RemoveBlockCommentMarks

//-----------------------------------------------------------------------------
// returns the comments of a source file, or the whole text of any other file
std::vector<Block> GetBlocks(KStringView sContent, bool bIsSource)
//-----------------------------------------------------------------------------
{
	enum class In { Code, LineComments, BlockComment };

	std::vector<Block> Blocks;
	auto               State = bIsSource ? In::Code : In::BlockComment;
	std::size_t        iLine { 0 };

	if (!bIsSource)
	{
		Blocks.emplace_back();
	}

	while (!sContent.empty())
	{
		auto iEnd  = sContent.find('\n');
		auto sLine = sContent.substr(0, iEnd);
		sContent.remove_prefix(iEnd == KStringView::npos ? sContent.size() : iEnd + 1);
		sLine.TrimRight('\r');
		++iLine;

		if (!bIsSource)
		{
			RemoveBlockCommentMarks(sLine);
			Blocks.back().sText += sLine;
			Blocks.back().sText += '\n';
			continue;
		}

		auto sTrimmed = sLine;
		sTrimmed.TrimLeft();

		switch (State)
		{
			case In::LineComments:
				if (sTrimmed.starts_with("//"))
				{
					break;
				}

				State = In::Code;
				DEKAF2_FALLTHROUGH;

			case In::Code:
				if (sTrimmed.starts_with("//"))
				{
					State = In::LineComments;
					Blocks.emplace_back();
					Blocks.back().iLine = iLine;
				}
				else if (sTrimmed.starts_with("/*") && !sTrimmed.contains("*/"))
				{
					State = In::BlockComment;
					Blocks.emplace_back();
					Blocks.back().iLine = iLine;
				}
				break;

			case In::BlockComment:
				break;
		}

		switch (State)
		{
			case In::Code:
				break;

			case In::LineComments:
				RemoveLineCommentMark(sLine);
				Blocks.back().sText += sLine;
				Blocks.back().sText += '\n';
				break;

			case In::BlockComment:
			{
				auto bLast = sLine.contains("*/") && Blocks.back().iLine != iLine;
				RemoveBlockCommentMarks(sLine);
				Blocks.back().sText += sLine;
				Blocks.back().sText += '\n';

				if (bLast)
				{
					State = In::Code;
				}
				break;
			}
		}
	}

	return Blocks;

} // GetBlocks

//-----------------------------------------------------------------------------
// returns the position behind the brackets that open at the start of the text, without regard to strings
std::size_t BehindBrackets(KStringView sText)
//-----------------------------------------------------------------------------
{
	std::size_t iDepth { 0 };

	for (auto iPos = sText.find_first_of("{}[]"); iPos != KStringView::npos; iPos = sText.find_first_of("{}[]", iPos + 1))
	{
		if (sText[iPos] == '{' || sText[iPos] == '[')
		{
			++iDepth;
		}
		else if (--iDepth == 0)
		{
			return iPos + 1;
		}
	}

	return sText.size();

} // BehindBrackets

//-----------------------------------------------------------------------------
// returns true if the text has a key: a quoted string followed by a colon
bool HasKey(KStringView sText)
//-----------------------------------------------------------------------------
{
	for (auto iPos = sText.find('"'); iPos != KStringView::npos; iPos = sText.find('"', iPos + 1))
	{
		auto iNext = sText.find_first_not_of(" \t", iPos + 1);

		if (iNext != KStringView::npos && sText[iNext] == ':')
		{
			return true;
		}
	}

	return false;

} // HasKey

//-----------------------------------------------------------------------------
// Tells a sample from other text in brackets: it has an object with keys, or
// it is an array with elements that spans more than one line.
bool IsSample(const KJSONSample& Sample, KStringView sText)
//-----------------------------------------------------------------------------
{
	auto jSchema = kjson::Parse(Sample.GetSchema(false));

	if (jSchema("type") == "array" && jSchema.contains("items") && sText.contains('\n'))
	{
		return true;
	}

	jSchema.erase("examples");

	auto sSchema = jSchema.Dump();

	return sSchema.contains("\"properties\":") || sSchema.contains("\"additionalProperties\":");

} // IsSample

//-----------------------------------------------------------------------------
// finds the samples of a file
void FindSamples(KStringViewZ sFile, std::vector<Found>& Samples)
//-----------------------------------------------------------------------------
{
	auto sContent = ReadFile(sFile);

	for (const auto& Block : GetBlocks(sContent, IsSourceFile(sFile)))
	{
		KStringView sText = Block.sText;

		if (!HasKey(sText))
		{
			continue;
		}

		auto LineOf = [&Block, sText](std::size_t iPos)
		{
			return Block.iLine + kCountChar(sText.substr(0, iPos), '\n');
		};

		for (auto iPos = sText.find_first_of("{["); iPos != KStringView::npos; iPos = sText.find_first_of("{[", iPos))
		{
			auto        sRest = sText.substr(iPos);
			KJSONSample Sample;
			auto        iRead = Sample.Add(sRest);

			if (iRead)
			{
				if (IsSample(Sample, sRest.substr(0, iRead)))
				{
					Found Good;
					Good.sFile   = sFile;
					Good.iLine   = LineOf(iPos);
					Good.sSample = sRest.substr(0, iRead);
					Samples.push_back(std::move(Good));
				}

				iPos += iRead;
			}
			else
			{
				auto iEnd    = BehindBrackets(sRest);
				auto sRegion = sRest.substr(0, iEnd);

				// brackets in other text are not reported
				if (HasKey(sRegion) && sRegion.contains('\n'))
				{
					Found Bad;
					Bad.sFile      = sFile;
					Bad.iLine      = LineOf(iPos);
					Bad.sError     = Sample.GetError();
					Bad.iErrorLine = Bad.iLine + Sample.GetErrorLine() - 1;
					Samples.push_back(std::move(Bad));
				}

				iPos += iEnd;
			}
		}
	}

} // FindSamples

//-----------------------------------------------------------------------------
int Infer(const std::vector<KStringViewZ>& Files, std::size_t iLine, bool bMerge)
//-----------------------------------------------------------------------------
{
	std::vector<Found> Samples;

	for (const auto& sFile : Files)
	{
		FindSamples(sFile, Samples);
	}

	if (iLine)
	{
		// only the sample that starts at this line, or the first one behind it
		auto it = std::find_if(Samples.begin(), Samples.end(), [iLine](const Found& Sample)
		{
			return Sample.iLine >= iLine;
		});

		if (it == Samples.end())
		{
			Samples.clear();
		}
		else
		{
			auto Selected = std::move(*it);
			Samples.clear();
			Samples.push_back(std::move(Selected));
		}
	}

	KJSONSample Merged;
	std::size_t iGood { 0 };

	for (const auto& Sample : Samples)
	{
		if (Sample.sSample.empty())
		{
			KErr.FormatLine("{}:{}: {}", Sample.sFile, Sample.iErrorLine, Sample.sError);
			continue;
		}

		++iGood;

		if (bMerge)
		{
			Merged.Add(Sample.sSample);
			continue;
		}

		if (Samples.size() > 1)
		{
			KOut.FormatLine("--- {}:{}", Sample.sFile, Sample.iLine);
		}

		KOut.WriteLine(KJSONSample(Sample.sSample).GetSchema());
	}

	if (!iGood)
	{
		KErr.WriteLine("no readable sample found");
		return 1;
	}

	if (bMerge)
	{
		KOut.WriteLine(Merged.GetSchema());
	}

	return 0;

} // Infer

//-----------------------------------------------------------------------------
// prints the findings for a document, returns true if there are none
bool Report(KStringView sName, const KJSONSchema::Findings& Findings)
//-----------------------------------------------------------------------------
{
	for (const auto& Finding : Findings)
	{
		KErr.FormatLine("{}: {}: {}", sName, Finding.sPointer.empty() ? KStringView("/") : KStringView(Finding.sPointer), Finding.sMessage);
	}

	return Findings.empty();

} // Report

//-----------------------------------------------------------------------------
int Check(const std::vector<KStringViewZ>& Files)
//-----------------------------------------------------------------------------
{
	auto        sSchemaFile = Files.front();
	auto        sSchema     = ReadFile(sSchemaFile);
	KJSONSchema Schema(sSchema);

	for (const auto& Note : Schema.GetNotes())
	{
		KErr.FormatLine("{}: note: {}: {}", sSchemaFile, Note.sPointer.empty() ? KStringView("/") : KStringView(Note.sPointer), Note.sMessage);
	}

	if (!Report(sSchemaFile, Schema.GetErrors()))
	{
		return 1;
	}

	std::size_t iInvalid { 0 };

	if (Files.size() == 1)
	{
		// no documents: check the examples of the schema
		auto        jSchema   = kjson::Parse(sSchema);
		const auto& jExamples = jSchema("examples");
		std::size_t iExample { 0 };

		for (const auto& jExample : jExamples)
		{
			if (!Report(kFormat("{}: /examples/{}", sSchemaFile, iExample++), Schema.Validate(jExample)))
			{
				++iInvalid;
			}
		}

		if (iExample)
		{
			KOut.FormatLine("{}: schema is usable, {} of {} examples match", sSchemaFile, iExample - iInvalid, iExample);
		}
		else
		{
			KOut.FormatLine("{}: schema is usable, it has no examples", sSchemaFile);
		}
	}

	for (auto it = Files.begin() + 1; it != Files.end(); ++it)
	{
		KJSON   jDocument;
		KString sError;

		if (!kjson::Parse(jDocument, ReadFile(*it), sError))
		{
			KErr.FormatLine("{}: {}", *it, sError);
			++iInvalid;
		}
		else if (!Report(*it, Schema.Validate(jDocument)))
		{
			++iInvalid;
		}
		else
		{
			KOut.FormatLine("{}: matches", *it);
		}
	}

	return iInvalid ? 1 : 0;

} // Check

//-----------------------------------------------------------------------------
int Main(int argc, char* argv[])
//-----------------------------------------------------------------------------
{
	KInit(false)
		.SetName("KJSC")
		.SetMultiThreading(false);

	std::size_t               iLine  { 0 };
	bool                      bMerge { false };
	std::vector<KStringViewZ> Arguments;

	KOptions CLI(true);

	CLI
		.Throw()
		.SetBriefDescription("derive a JSON schema from samples, and validate JSON documents against a schema")
		.SetAdditionalArgDescription(
			"infer <file> [<file> ...]\n"
			"       kjsonschema [<options>] check <schema> [<document> ...]\n"
			"\n"
			"   infer : prints a schema for each JSON sample in the files. Of a source file, only\n"
			"           the comments are searched. A sample may have ellipses, placeholders and\n"
			"           comments. Use - to read from stdin.\n"
			"   check : validates the documents against the schema. Without documents, the\n"
			"           examples of the schema are validated.");

	CLI
		.Option("l,line <line>")
		.Type(KOptions::Unsigned)
		.Set(iLine)
		.Help("infer: take only the sample that starts at this line, or the first one behind it");

	CLI
		.Option("m,merge")
		.Set(bMerge, true)
		.Help("infer: print one schema that covers all samples");

	CLI
		.UnknownCommand
	([&Arguments](KOptions::ArgList& Commands)
	{
		while (!Commands.empty())
		{
			Arguments.push_back(Commands.pop());
		}
	});

	auto iRetVal = CLI.Parse(argc, argv);

	if (iRetVal || CLI.Terminate())
	{
		// either error or completed - a printed help (-1) is no error
		return (iRetVal < 0) ? 0 : iRetVal;
	}

	if (Arguments.size() < 2 || (Arguments.front() != "infer" && Arguments.front() != "check"))
	{
		CLI.Help(KOut);
		return 1;
	}

	auto sCommand = Arguments.front();
	Arguments.erase(Arguments.begin());

	return sCommand == "infer" ? Infer(Arguments, iLine, bMerge) : Check(Arguments);

} // Main

} // end of anonymous namespace

//-----------------------------------------------------------------------------
int main(int argc, char** argv)
//-----------------------------------------------------------------------------
{
	try
	{
		return Main(argc, argv);
	}
	catch (const std::exception& ex)
	{
		KErr.FormatLine(">> kjsonschema: {}", ex.what());
	}

	return 1;

} // main
