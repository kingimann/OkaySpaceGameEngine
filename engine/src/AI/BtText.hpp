#pragma once
// The text helpers of behavior-tree values (BtValue.cpp) that the tree asset's reader and writer (BehaviorTree.cpp) use
// too: a number and a vector from text, and a number written as the visual scripts write it (trimming and lower case
// are okay::str's Trim and LowerAscii, Core/StringUtil.hpp: the "C" locale's isspace and tolower).
// Numbers are read by our own code (numparse, okay/Core/NumberParse.hpp), so a tree reads the same on every platform.
// The OkayScript port is okayscript/engine/ai/bt_value.okay. Our own code.
#include "okay/Math/Vec3.hpp"

#include <string>

namespace okay::btdetail {

/// The whole of Trim(s) as strtof reads it (the text ends at its first 0 byte, as a C string does). False when empty or
/// when anything is left over.
bool ParseNumber(const std::string& s, float& out);
/// "x y z", with ',', '(' and ')' read as spaces, as std::istringstream's >> reads three floats (numparse::StreamReader).
bool ParseVector(const std::string& s, Vec3& out);
/// vs::VsValue::FormatNumber: a whole number as an integer, else "%f" without trailing zeros; nan, inf, -inf.
std::string NumText(float f);
/// The three numbers of `v` with NumText, between spaces.
std::string VecText(const Vec3& v);

} // namespace okay::btdetail
