/*
//
// DEKAF(tm): Lighter, Faster, Smarter(tm)
//
// Copyright (c) 2022, Ridgeware, Inc.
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

#include <dekaf2/data/json/kjson2.h>

#if !DEKAF2_KJSON2_IS_DISABLED

#ifdef DEKAF2
	#include <dekaf2/core/logging/klog.h>
	#include <dekaf2/core/strings/kstringutils.h>
#else
	#include <cctype>
#endif

#include <cstdlib>
#include <cerrno>
#include <cmath>
#include <cfloat>
#include <limits>

namespace DEKAF2_KJSON_NAMESPACE {

namespace config {

// configuration points

//-----------------------------------------------------------------------------
const char* StripJSONExceptionMessage(const char* sMessage) noexcept
//-----------------------------------------------------------------------------
{
#ifdef DEKAF2
	return kjson::kStripJSONExceptionMessage(sMessage);
#else
	return sMessage;
#endif
}

//-----------------------------------------------------------------------------
void TrimLeft(KJSON2::StringViewT& sView) noexcept
//-----------------------------------------------------------------------------
{
#ifdef DEKAF2
	kTrimLeft(sView);
#else
	while (!sView.empty()) { if (std::isspace(sView.front())) { sView.remove_prefix(1); } else break; }
#endif
}

//-----------------------------------------------------------------------------
bool SkipLeadingSpace(KJSON2::IStreamT& InStream) noexcept
//-----------------------------------------------------------------------------
{
#ifdef DEKAF2
	return kjson::SkipLeadingSpace(InStream);
#else
	// ultimately we should implement a logic like in kjson::SkipLeadingSpace()
	// here, but it is not mission critical, as json is expected to start without
	// leading spaces
	return true;
#endif
}

//-----------------------------------------------------------------------------
bool IsUnsigned(const KJSON2::StringT& sUnsigned) noexcept
//-----------------------------------------------------------------------------
{
	return std::all_of(sUnsigned.begin(), sUnsigned.end(), [](KJSON2::StringT::value_type ch)
	{
#ifdef DEKAF2
		return KASCII::kIsDigit(ch);
#else
		return std::isdigit(ch);
#endif
	});
}

//-----------------------------------------------------------------------------
// bInRange is false if the value is outside of the range of the integer - Unsigned is then the nearest limit of the range
bool ToInteger(const KJSON2::StringT& sInteger, uint64_t& Unsigned, bool& bInRange) noexcept
//-----------------------------------------------------------------------------
{
	bInRange = true;
	if (sInteger.empty()) return false;
	char* pos;
	// some C libraries leave errno untouched if the string has no number
	errno = 0;
	Unsigned = std::strtoull(sInteger.c_str(), &pos, 10);
	// strtoull() accepts a leading minus and negates the value - a negative value is below the range
	auto iFirst = sInteger.find_first_not_of(" \t\n\v\f\r");
	if (iFirst != KJSON2::StringT::npos && sInteger[iFirst] == '-')
	{
		bInRange = (Unsigned == 0);
		Unsigned = 0;
	}
	// we DO want to return ULLONG_MAX in case of an overflow - hence we return true on errno == ERANGE
	if (errno == ERANGE)
	{
		bInRange = false;
		return true;
	}
	return static_cast<KJSON2::StringT::size_type>(pos - sInteger.c_str()) == sInteger.size();
}

//-----------------------------------------------------------------------------
bool ToInteger(const KJSON2::StringT& sInteger, uint64_t& Unsigned) noexcept
//-----------------------------------------------------------------------------
{
	bool bInRange;
	return ToInteger(sInteger, Unsigned, bInRange);
}

//-----------------------------------------------------------------------------
// bInRange is false if the value is outside of the range of the integer - Signed is then the nearest limit of the range
bool ToInteger(const KJSON2::StringT& sInteger, int64_t& Signed, bool& bInRange) noexcept
//-----------------------------------------------------------------------------
{
	bInRange = true;
	if (sInteger.empty()) return false;
	char* pos;
	// some C libraries leave errno untouched if the string has no number
	errno = 0;
	Signed = std::strtoll(sInteger.c_str(), &pos, 10);
	// we DO want to return LLONG_MAX/LLONG_MIN in case of an overflow - hence we return true on errno == ERANGE
	if (errno == ERANGE)
	{
		bInRange = false;
		return true;
	}
	return static_cast<KJSON2::StringT::size_type>(pos - sInteger.c_str()) == sInteger.size();
}

//-----------------------------------------------------------------------------
bool ToInteger(const KJSON2::StringT& sInteger, int64_t& Signed) noexcept
//-----------------------------------------------------------------------------
{
	bool bInRange;
	return ToInteger(sInteger, Signed, bInRange);
}

//-----------------------------------------------------------------------------
bool ToDouble(const KJSON2::StringT& sFloat, double& Double) noexcept
//-----------------------------------------------------------------------------
{
	if (sFloat.empty()) return false;
#ifdef DEKAF2
	// the decimal separator is '.', whatever the locale - a number beyond the
	// range of double is read as +/- infinity
	std::size_t iPos;
	Double = kToDouble(sFloat, '.', &iPos);
	return iPos == sFloat.size();
#else
	char* pos;
	Double = std::strtod(sFloat.c_str(), &pos);
	// we DO want to return HUGE_VAL in case of an overflow - hence we return true on errno == ERANGE
	return (errno == ERANGE) || static_cast<KJSON2::StringT::size_type>(pos - sFloat.c_str()) == sFloat.size();
#endif
}

//-----------------------------------------------------------------------------
bool ToBool(const KJSON2::StringT& sBool) noexcept
//-----------------------------------------------------------------------------
{
	int64_t iInteger;
	if (ToInteger(sBool, iInteger)) return iInteger != 0;
	return (sBool == "true" || sBool == "yes" || sBool == "TRUE" || sBool == "YES");
}

//-----------------------------------------------------------------------------
KJSON2::StringT ToString(bool val)
//-----------------------------------------------------------------------------
{
	return val ? "true" : "false";
}

//-----------------------------------------------------------------------------
template<typename T>
KJSON2::StringT ToString(T val)
//-----------------------------------------------------------------------------
{
#ifdef DEKAF2
	return KString::to_string(val);
#else
	return std::to_string(val);
#endif
}

//-----------------------------------------------------------------------------
KJSON2::StringViewT::value_type GetFront(KJSON2::StringViewT sString)
//-----------------------------------------------------------------------------
{
#ifdef DEKAF2
	return sString.front();
#else
	return !sString.empty() ? sString.front() : 0;
#endif
}

//-----------------------------------------------------------------------------
bool RemovePrefix (KJSON2::StringViewT& sString, const KJSON2::StringViewT::value_type ch)
//-----------------------------------------------------------------------------
{
#ifdef DEKAF2
	return sString.remove_prefix(ch);
#else
	if (GetFront(sString) == ch)
	{
		sString.remove_prefix(1);
		return true;
	}
	return false;
#endif
}

} // end of namespace config

namespace {

// 2^63 and 2^64 are exact as a double, the largest values of the 64 bit integers are not
constexpr double s_dTwoPow63 = 9223372036854775808.0;
constexpr double s_dTwoPow64 = 18446744073709551616.0;

// the outcome of reading a json element as an integer
enum class IntegerRead
{
	None,     // the element holds no number
	Limited,  // the number is outside of the range of the integer, the value read is the nearest limit of the range
	InRange   // the number is within the range of the integer
};

//-----------------------------------------------------------------------------
// Reads a json element as an unsigned integer, and converts a float or a string. iValue is 0 if
// the element holds no number. The conversion of a float outside of the range of the integer is
// undefined behavior, therefore the range is checked first.
IntegerRead ReadUnsigned(const BasicJSON& json, uint64_t& iValue) noexcept
//-----------------------------------------------------------------------------
{
	iValue = 0;

	if (json.is_number_unsigned())
	{
		iValue = json.get<uint64_t>();

		return IntegerRead::InRange;
	}

	if (json.is_number_integer())
	{
		auto iSigned = json.get<int64_t>();

		if (iSigned < 0)
		{
			return IntegerRead::Limited;
		}

		iValue = static_cast<uint64_t>(iSigned);

		return IntegerRead::InRange;
	}

	if (json.is_number_float())
	{
		auto dValue = json.get<double>();

		if (std::isnan(dValue))
		{
			return IntegerRead::None;
		}

		if (dValue >= s_dTwoPow64)
		{
			iValue = std::numeric_limits<uint64_t>::max();

			return IntegerRead::Limited;
		}

		if (dValue <= -1.0)
		{
			return IntegerRead::Limited;
		}

		iValue = static_cast<uint64_t>(dValue);

		return IntegerRead::InRange;
	}

	if (json.is_string())
	{
		bool bInRange;

		if (config::ToInteger(json.get_ref<const KJSON2::StringT&>(), iValue, bInRange))
		{
			return bInRange ? IntegerRead::InRange : IntegerRead::Limited;
		}

		iValue = 0;
	}

	return IntegerRead::None;
}

//-----------------------------------------------------------------------------
// Reads a json element as a signed integer, in the same way as ReadUnsigned()
IntegerRead ReadSigned(const BasicJSON& json, int64_t& iValue) noexcept
//-----------------------------------------------------------------------------
{
	iValue = 0;

	if (json.is_number_unsigned())
	{
		auto iUnsigned = json.get<uint64_t>();

		if (iUnsigned > static_cast<uint64_t>(std::numeric_limits<int64_t>::max()))
		{
			iValue = std::numeric_limits<int64_t>::max();

			return IntegerRead::Limited;
		}

		iValue = static_cast<int64_t>(iUnsigned);

		return IntegerRead::InRange;
	}

	if (json.is_number_integer())
	{
		iValue = json.get<int64_t>();

		return IntegerRead::InRange;
	}

	if (json.is_number_float())
	{
		auto dValue = json.get<double>();

		if (std::isnan(dValue))
		{
			return IntegerRead::None;
		}

		if (dValue >= s_dTwoPow63)
		{
			iValue = std::numeric_limits<int64_t>::max();

			return IntegerRead::Limited;
		}

		if (dValue < -s_dTwoPow63)
		{
			iValue = std::numeric_limits<int64_t>::min();

			return IntegerRead::Limited;
		}

		iValue = static_cast<int64_t>(dValue);

		return IntegerRead::InRange;
	}

	if (json.is_string())
	{
		bool bInRange;

		if (config::ToInteger(json.get_ref<const KJSON2::StringT&>(), iValue, bInRange))
		{
			return bInRange ? IntegerRead::InRange : IntegerRead::Limited;
		}

		iValue = 0;
	}

	return IntegerRead::None;
}

} // end of anonymous namespace

const KJSON2::StringT KJSON2::s_sEmpty;
const KJSON2          KJSON2::s_oEmpty;

//-----------------------------------------------------------------------------
KJSON2 KJSON2::diff(const KJSON2& left, const KJSON2& right)
//-----------------------------------------------------------------------------
{
	return base::diff(left.ToBase(), right.ToBase());
}

//-----------------------------------------------------------------------------
KJSON2::StringT KJSON2::dump(int iIndent, char chIndent, bool bEnsureASCII, const KJSON2::base::error_handler_t error_handler) const
//-----------------------------------------------------------------------------
{
#ifdef DEKAF2
	return kjson::Dump(ToBase(), iIndent, chIndent, bEnsureASCII, error_handler);
#else
	return base::dump(iIndent, chIndent, bEnsureASCII, error_handler);
#endif
}

//-----------------------------------------------------------------------------
void KJSON2::Serialize (OStreamT& ostream, bool bPretty) const
//-----------------------------------------------------------------------------
{
	if (!bPretty)
	{
#ifdef DEKAF2
		ostream.ostream() << ToBase();
#else
		ostream << ToBase();
#endif
	}
	else
	{
#ifdef DEKAF2
		ostream.ostream() << std::setw(1) << std::setfill('\t') << ToBase();
#else
		ostream << std::setw(1) << std::setfill('\t') << ToBase();
#endif
	}

} // Serialize

//-----------------------------------------------------------------------------
bool KJSON2::Parse(StringViewT sJson, bool bThrow)
//-----------------------------------------------------------------------------
{
	// reset the json object
	*this = KJSON2{};

	config::TrimLeft(sJson);

	// avoid throwing an exception for empty input - JSON will simply
	// be empty too, so no error.

	if (!sJson.empty())
	{
		DEKAF2_TRY
		{
			// the kjson parser enforces kjson::MaxParseDepth
			kjson::Parse(ToBase(), sJson);
		}

		DEKAF2_CATCH (const exception& ex)
		{
			kDebug(2, config::StripJSONExceptionMessage(ex.what()));

			if (bThrow)
			{
				throw ex;
			}

			*this = KJSON2{};
		}
	}

	return !is_null();

} // Parse

//-----------------------------------------------------------------------------
bool KJSON2::Parse(IStreamT& istream, bool bThrow)
//-----------------------------------------------------------------------------
{
	*this = KJSON2{};

	if (!config::SkipLeadingSpace(istream))
	{
		// empty input == empty json
		return true;
	}

	DEKAF2_TRY
	{
		// the kjson parser enforces kjson::MaxParseDepth
		kjson::Parse(ToBase(), istream);
		return true;
	}

	DEKAF2_CATCH (const exception& ex)
	{
		kDebug(2, config::StripJSONExceptionMessage(ex.what()));

		if (bThrow)
		{
			throw ex;
		}

		*this = KJSON2{};
	}

	return !is_null();

} // Parse

//-----------------------------------------------------------------------------
KJSON2::const_reference KJSON2::Object(const_reference Default) const noexcept
//-----------------------------------------------------------------------------
{
	if (is_object())
	{
		return *this;
	}

	return Default;

} // Object

//-----------------------------------------------------------------------------
KJSON2::const_reference KJSON2::Array(const_reference Default) const noexcept
//-----------------------------------------------------------------------------
{
	if (is_array())
	{
		return *this;
	}

	return Default;

} // Array

//-----------------------------------------------------------------------------
const KJSON2::StringT& KJSON2::ConstString() const noexcept
//-----------------------------------------------------------------------------
{
	if (is_string())
	{
		return base::get_ref<const KJSON2::StringT&>();
	}

	return s_sEmpty;

} // ConstString

//-----------------------------------------------------------------------------
KJSON2::StringT& KJSON2::String(StringViewT sDefault)
//-----------------------------------------------------------------------------
{
	if (!is_string())
	{
		*this = Print(sDefault, false);
	}

	return base::get_ref<KJSON2::StringT&>();

} // String

//-----------------------------------------------------------------------------
KJSON2::StringT KJSON2::Print(StringViewT sDefault, bool bSerializeAll) const
//-----------------------------------------------------------------------------
{
	switch (type())
	{
		case value_t::string:
			return base::get<KJSON2::StringT>();

		case value_t::number_integer:
			return config::ToString(base::get<int64_t>());

		case value_t::number_unsigned:
			return config::ToString(base::get<uint64_t>());

		case value_t::number_float:
			return config::ToString(base::get<double>());

		case value_t::boolean:
			return config::ToString(base::get<bool>());

		// We only dump objects and arrays or output NULL for null
		// if bSerializeAll is true
		case value_t::object:
		case value_t::array:
		case value_t::binary:
		case value_t::discarded:
			if (bSerializeAll) return Serialize();
			break;

		case value_t::null:
			if (bSerializeAll) return "NULL";
			break;
	}

	return StringT(sDefault);

} // Print

//-----------------------------------------------------------------------------
uint64_t KJSON2::UInt64() const noexcept
//-----------------------------------------------------------------------------
{
	uint64_t iValue;

	ReadUnsigned(ToBase(), iValue);

	return iValue;

} // UInt64

//-----------------------------------------------------------------------------
uint64_t KJSON2::UInt64(uint64_t iDefault) const noexcept
//-----------------------------------------------------------------------------
{
	uint64_t iValue;

	return ReadUnsigned(ToBase(), iValue) == IntegerRead::InRange ? iValue : iDefault;

} // UInt64

//-----------------------------------------------------------------------------
int64_t KJSON2::Int64() const noexcept
//-----------------------------------------------------------------------------
{
	int64_t iValue;

	ReadSigned(ToBase(), iValue);

	return iValue;

} // Int64

//-----------------------------------------------------------------------------
int64_t KJSON2::Int64(int64_t iDefault) const noexcept
//-----------------------------------------------------------------------------
{
	int64_t iValue;

	return ReadSigned(ToBase(), iValue) == IntegerRead::InRange ? iValue : iDefault;

} // Int64

//-----------------------------------------------------------------------------
bool KJSON2::Bool(bool bDefault) const noexcept
//-----------------------------------------------------------------------------
{
	if (is_boolean())
	{
		return base::get<bool>();
	}
	else if (is_number_integer())
	{
		return base::get<uint64_t>();
	}
	else if (is_string())
	{
		return config::ToBool(base::get_ref<const KJSON2::StringT&>());
	}

	return bDefault;

} // Bool

//-----------------------------------------------------------------------------
double KJSON2::Float(double dDefault) const noexcept
//-----------------------------------------------------------------------------
{
	if (is_number_float())
	{
		return base::get<double>();
	}
	else if (is_number_unsigned())
	{
		return static_cast<double>(base::get<uint64_t>());
	}
	else if (is_number_integer())
	{
		return static_cast<double>(base::get<int64_t>());
	}
	else if (is_string())
	{
		auto& sFloat = base::get_ref<const KJSON2::StringT&>();

		double Double;

		if (config::ToDouble(sFloat, Double))
		{
			return Double;
		}
	}

	return dDefault;

} // Float

//-----------------------------------------------------------------------------
bool KJSON2::GetUnsigned(uint64_t& iValue, uint64_t iMax) const noexcept
//-----------------------------------------------------------------------------
{
	uint64_t iFound;

	if (is_number_unsigned())
	{
		iFound = base::get<uint64_t>();
	}
	else if (is_number_integer())
	{
		auto iSigned = base::get<int64_t>();

		if (iSigned < 0)
		{
			return false;
		}

		iFound = static_cast<uint64_t>(iSigned);
	}
	else if (is_number_float())
	{
		auto dFound = base::get<double>();

		// an integer in floating point notation, like 1.0 or 1e3 (the first test fails for NaN)
		if (!(dFound >= 0.0 && dFound < s_dTwoPow64) || dFound != std::trunc(dFound))
		{
			return false;
		}

		iFound = static_cast<uint64_t>(dFound);
	}
	else
	{
		return false;
	}

	if (iFound > iMax)
	{
		return false;
	}

	iValue = iFound;

	return true;

} // GetUnsigned

//-----------------------------------------------------------------------------
bool KJSON2::GetSigned(int64_t& iValue, int64_t iMin, int64_t iMax) const noexcept
//-----------------------------------------------------------------------------
{
	int64_t iFound;

	if (is_number_unsigned())
	{
		auto iUnsigned = base::get<uint64_t>();

		if (iUnsigned > static_cast<uint64_t>(std::numeric_limits<int64_t>::max()))
		{
			return false;
		}

		iFound = static_cast<int64_t>(iUnsigned);
	}
	else if (is_number_integer())
	{
		iFound = base::get<int64_t>();
	}
	else if (is_number_float())
	{
		auto dFound = base::get<double>();

		// an integer in floating point notation, like 1.0 or 1e3 (the first test fails for NaN)
		if (!(dFound >= -s_dTwoPow63 && dFound < s_dTwoPow63) || dFound != std::trunc(dFound))
		{
			return false;
		}

		iFound = static_cast<int64_t>(dFound);
	}
	else
	{
		return false;
	}

	if (iFound < iMin || iFound > iMax)
	{
		return false;
	}

	iValue = iFound;

	return true;

} // GetSigned

//-----------------------------------------------------------------------------
bool KJSON2::Get(bool& bValue) const noexcept
//-----------------------------------------------------------------------------
{
	if (!is_boolean())
	{
		return false;
	}

	bValue = base::get<bool>();

	return true;

} // Get

//-----------------------------------------------------------------------------
bool KJSON2::Get(double& dValue) const noexcept
//-----------------------------------------------------------------------------
{
	if (is_number_float())
	{
		dValue = base::get<double>();
	}
	else if (is_number_unsigned())
	{
		dValue = static_cast<double>(base::get<uint64_t>());
	}
	else if (is_number_integer())
	{
		dValue = static_cast<double>(base::get<int64_t>());
	}
	else
	{
		return false;
	}

	return true;

} // Get

//-----------------------------------------------------------------------------
bool KJSON2::Get(float& fValue) const noexcept
//-----------------------------------------------------------------------------
{
	double dValue;

	// a finite double outside of the range of a float has no float value
	if (!Get(dValue) || (std::isfinite(dValue) && std::fabs(dValue) > FLT_MAX))
	{
		return false;
	}

	fValue = static_cast<float>(dValue);

	return true;

} // Get

//-----------------------------------------------------------------------------
bool KJSON2::Get(StringT& sValue) const
//-----------------------------------------------------------------------------
{
	if (!is_string())
	{
		return false;
	}

	sValue = base::get_ref<const StringT&>();

	return true;

} // Get

//-----------------------------------------------------------------------------
bool KJSON2::Get(StringViewT& sValue) const noexcept
//-----------------------------------------------------------------------------
{
	if (!is_string())
	{
		return false;
	}

	sValue = base::get_ref<const StringT&>();

	return true;

} // Get

#ifdef DEKAF2
//-----------------------------------------------------------------------------
bool KJSON2::Get(KStringViewZ& sValue) const noexcept
//-----------------------------------------------------------------------------
{
	if (!is_string())
	{
		return false;
	}

	sValue = base::get_ref<const StringT&>();

	return true;

} // Get

//-----------------------------------------------------------------------------
bool KJSON2::Get(std::string& sValue) const
//-----------------------------------------------------------------------------
{
	if (!is_string())
	{
		return false;
	}

	sValue = base::get_ref<const StringT&>().ToStdString();

	return true;

} // Get
#endif

//-----------------------------------------------------------------------------
KJSON2::const_reference	KJSON2::ConstElement(StringViewT sElement) const noexcept
//-----------------------------------------------------------------------------
{
	DEKAF2_TRY
	{
		if (DEKAF2_LIKELY(is_object()))
		{
			auto it = find(sElement);

			if (DEKAF2_LIKELY(it != end()))
			{
				return it.value();
			}
		}

		return s_oEmpty;
	}

	DEKAF2_CATCH (const exception& exc)
	{
		kDebug(2, config::StripJSONExceptionMessage(exc.what()));
	}

	return s_oEmpty;

} // ConstElement

//-----------------------------------------------------------------------------
KJSON2::reference KJSON2::Element(StringViewT sElement) noexcept
//-----------------------------------------------------------------------------
{
	DEKAF2_TRY
	{
		// direct element access
		if (DEKAF2_LIKELY(is_object()))
		{
			// need an object key here
			auto it = find(sElement);

			if (DEKAF2_LIKELY(it != end()))
			{
				return it.value();
			}
			else
			{
				// insert a new json null object here
				return MakeRef(ToBase()[sElement]);
			}
		}

		// this is an array, a primitive, or null..
		// make this an object
		*this = object();
		// and create a new null object
		return MakeRef(ToBase()[sElement]);
	}

	DEKAF2_CATCH (const exception& exc)
	{
		kDebug(2, config::StripJSONExceptionMessage(exc.what()));
	}

	return *this;

} // Element

//-----------------------------------------------------------------------------
KJSON2::const_reference	KJSON2::ConstElement(size_type iElement) const noexcept
//-----------------------------------------------------------------------------
{
	DEKAF2_TRY
	{
		if (is_array())
		{
			return MakeRef(base::at(iElement));
		}
	}

	DEKAF2_CATCH (const exception& exc)
	{
		kDebug(2, config::StripJSONExceptionMessage(exc.what()));
	}

	return s_oEmpty;

} // ConstElement

//-----------------------------------------------------------------------------
KJSON2::reference KJSON2::Element(size_type iElement) noexcept
//-----------------------------------------------------------------------------
{
	DEKAF2_TRY
	{
		if (!is_array())
		{
			// make this an array
			*this = array();
		}

		if (iElement >= size() && iElement - size() >= iMaxArrayExpansion)
		{
			// the index may come from input, and the expansion fills the gap with null elements
			kWarning("index {} is too far past the end of an array of {} elements", iElement, size());
			return *this;
		}

		// expand array if necessary
		return MakeRef(ToBase()[iElement]);
	}

	DEKAF2_CATCH (const exception& exc)
	{
		kDebug(2, config::StripJSONExceptionMessage(exc.what()));
	}

	return *this;

} // Element

//-----------------------------------------------------------------------------
KJSON2::reference KJSON2::Append (KJSON2 other)
//-----------------------------------------------------------------------------
{
	// this operation will always succeed

	DEKAF2_TRY
	{
		if (is_null())
		{
			// make it an array
			*this = array();
		}
		else if (!is_array())
		{
			if (is_object() && other.is_object())
			{
				// merge both objects
				base::update(other.ToBase());
				return *this;
			}

			// we have to make left an array to be able to append and
			// move the existing value into the first element of the (new) array
			KJSON2 copy = array();
			copy.base::push_back(std::move(*this));
			*this = std::move(copy);
		}

		base::push_back(std::move(other));
	}

	DEKAF2_CATCH (const exception& exc)
	{
		kDebug(2, config::StripJSONExceptionMessage(exc.what()));
	}

	return *this;

} // Append

//-----------------------------------------------------------------------------
KJSON2::reference KJSON2::EmplaceBack (KJSON2 other)
//-----------------------------------------------------------------------------
{
	Append(std::move(other));

	if (is_array())
	{
		// the new element
		return back();
	}

	// two objects were merged
	return *this;

} // EmplaceBack

#ifdef DEKAF2
namespace {

//-----------------------------------------------------------------------------
KString ToJsonPointer(KStringView sSelector)
//-----------------------------------------------------------------------------
{
	// TODO make this a char loop
	// assumes we have a json path in sSelector
	KString sPointer;
	sPointer.reserve(sSelector.size());

	static const KFindSetOfChars Trim(" \f\n\r\t\v]");
	static const KFindSetOfChars Dots(".[");

	for (const auto& sElement : sSelector.Split(Dots, Trim))
	{
		if (!sElement.empty())
		{
			sPointer += '/';
			sPointer += sElement;
		}
	}

	return sPointer;

} // ToJsonPointer

} // end of anonymous namespace
#endif

//-----------------------------------------------------------------------------
KJSON2::const_reference KJSON2::RecurseJSONPointer(const_reference json, StringViewT sSelector, uint16_t iRecursions)
//-----------------------------------------------------------------------------
{
	// -> /segment/moreSegment/object/array/2/object/property
	// we are wrapped in a catch/try that will return an empty object on failure

	if (iRecursions > iMaxJSONPointerDepth)
	{
		kWarning("recursion depth > {}", iMaxJSONPointerDepth);
		return s_oEmpty;
	}

	if (DEKAF2_UNLIKELY(config::RemovePrefix(sSelector, '/') == false))
	{
		kDebug(2, "expected a leading '/', but none found");
	}

	// isolate the next segment
	auto iNext    = sSelector.find('/');
	auto sSegment = sSelector.substr(0, iNext);

	const KJSON2* next;

	if (json.is_object())
	{
		// need an object key here
		auto it = json.find(sSegment);

		if (DEKAF2_UNLIKELY(it == json.end()))
		{
			// abort traversal here - we are const and cannot add missing segments
			return s_oEmpty;
		}

		next = &it.value();
	}
	else if (json.is_array())
	{
		// need an array index here
		uint64_t iIndex;

		if (!config::ToInteger(sSegment, iIndex))
		{
			return s_oEmpty;
		}
		// if this will throw it will be caught in the caller and return an empty object
		next = MakePtr(&json.at(iIndex));
	}
	else
	{
		// further segment requested, but this is a primitive (or null)..
		return s_oEmpty;
	}

	if (iNext == KStringView::npos)
	{
		return *next;
	}

	sSelector.remove_prefix(iNext);

	return RecurseJSONPointer(*next, sSelector, ++iRecursions);

} // RecurseJSONPointer

//-----------------------------------------------------------------------------
KJSON2::const_reference& KJSON2::ConstSelect (StringViewT sSelector) const noexcept
//-----------------------------------------------------------------------------
{
	DEKAF2_TRY
	{
		switch (config::GetFront(sSelector))
		{
#ifdef DEKAF2
			case '.': // a dotted notation
				return RecurseJSONPointer(*this, ToJsonPointer(sSelector));
#endif
			case '/': // a json pointer
				return RecurseJSONPointer(*this, sSelector);

			default:
				return ConstElement(sSelector);
		}
	}

	DEKAF2_CATCH (const exception& exc)
	{
		kDebug(1, config::StripJSONExceptionMessage(exc.what()));
	}

	return s_oEmpty;

} // ConstSelect

//-----------------------------------------------------------------------------
KJSON2::reference KJSON2::RecurseJSONPointer(reference json, StringViewT sSelector, uint16_t iRecursions)
//-----------------------------------------------------------------------------
{
	// -> /segment/moreSegment/object/array/2/object/property

	if (DEKAF2_UNLIKELY(iRecursions > iMaxJSONPointerDepth))
	{
		kWarning("recursion depth > {}", iMaxJSONPointerDepth);
		return json;
	}

	if (DEKAF2_UNLIKELY(config::RemovePrefix(sSelector, '/') == false))
	{
		kDebug(2, "expected a leading '/', but none found");
	}

	// isolate the next segment
	auto iNext      = sSelector.find('/');
	auto sSegment   = sSelector.substr(0, iNext);

	KJSON2* next;

	if (DEKAF2_LIKELY(json.is_object()))
	{
		// need an object key here
		auto it = json.find(sSegment);

		if (DEKAF2_LIKELY(it != json.end()))
		{
			next = &it.value();
		}
		else
		{
			// insert a new json null object here
			next = &json[sSegment];
		}
	}
	else if (json.is_array())
	{
		uint64_t iIndex;

		if (!config::ToInteger(sSegment, iIndex))
		{
			// make this an object
			json = LJSON::object();
			// and create a new null object
			next = &json[sSegment];
		}
		else
		{
			// expand array if necessary
			next = &json[iIndex];
		}
	}
	else
	{
		// further segment requested, but this is a primitive or null..
		uint64_t iIndex;

		if (!config::ToInteger(sSegment, iIndex))
		{
			// make this an object
			json = LJSON::object();
			// and create a new null object
			next = &json[sSegment];
		}
		else
		{
			// make this an array
			json = array();
			// and create a new null object
			next = &json[iIndex];
		}
	}

	if (iNext == KStringView::npos)
	{
		return *next;
	}

	sSelector.remove_prefix(iNext);

	return RecurseJSONPointer(*next, sSelector, ++iRecursions);

} // RecurseJSONPointer

//-----------------------------------------------------------------------------
KJSON2::reference KJSON2::Select (StringViewT sSelector) noexcept
//-----------------------------------------------------------------------------
{
	DEKAF2_TRY
	{
		switch (config::GetFront(sSelector))
		{
#ifdef DEKAF2
			case '.': // a dotted notation
				return RecurseJSONPointer(*this, ToJsonPointer(sSelector));
#endif
			case '/': // a json pointer
				return RecurseJSONPointer(*this, sSelector);

			default:
				return Element(sSelector);
		}
	}

	DEKAF2_CATCH (const exception& exc)
	{
		kDebug(1, config::StripJSONExceptionMessage(exc.what()));
	}

	return *this;

} // Select

#ifdef DEKAF2_REPEAT_CONSTEXPR_VARIABLE
constexpr uint16_t KJSON2::iMaxJSONPointerDepth;
constexpr KJSON2::size_type KJSON2::iMaxArrayExpansion;
#endif

} // end of DEKAF2_KJSON_NAMESPACE

#endif // of !DEKAF2_KJSON2_IS_DISABLED
