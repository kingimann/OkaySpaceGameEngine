#pragma once
// Shared by the Visual Scripting ports' tests (visualscript_values_compare.cpp, visualscript_types_compare.cpp,
// visualscript_text_compare.cpp; design note 100): the port's text pieces (a 4-byte little-endian length and the
// bytes), a type in decl.okay's binary form, a text the port writes into a buffer, and the first-ten difference lines.
// Included after the engine's Visual Scripting files and compare_util.hpp. Our own code.
#include <cstdint>
#include <cstdio>
#include <string>

namespace vstest {

inline const uint8_t* P(const std::string& s) { return reinterpret_cast<const uint8_t*>(s.data()); }

inline void U32(std::string& o, uint32_t x) {
    for (int k = 0; k < 4; ++k) o.push_back(char((x >> (8 * k)) & 255));
}
inline void Piece(std::string& o, const std::string& s) {
    U32(o, uint32_t(s.size()));
    o += s;
}
inline void EncodeType(std::string& o, const okay::vs::VarType& t) {
    o.push_back(char(t.base));
    o.push_back(char(t.elem));
    Piece(o, t.structName);
}

// The text a port function writes into a buffer (compare_util's BufferText, for functions that take uint8_t*).
template <class F>
std::string Out(F f) {
    return BufferText([&](char* o, uint64_t r) { return f(reinterpret_cast<uint8_t*>(o), r); });
}

// `same`, else (the first 10 times) a line naming the check and the start of its input.
inline bool Same(bool same, const char* what, const std::string& input) {
    static int shown = 0;
    if (!same && shown++ < 10)
        std::printf("  %s differs on \"%s\" (%zu bytes)\n", what, ShownBytes(input.substr(0, 70)).c_str(), input.size());
    return same;
}

} // namespace vstest
