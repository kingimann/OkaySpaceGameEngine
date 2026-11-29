#pragma once
// UTF-16 (Windows' wide strings, WCHAR) and UTF-8 (Linux), for every DLL file of okay-winrun. Written from the Unicode
// Standard's definitions of the two encoding forms (surrogate pairs for code points above U+FFFF); an unpaired
// surrogate or a bad UTF-8 byte becomes U+FFFD. Our own code.
#include <cstdint>
#include <string>

namespace okaywinrun {

// `s` up to its terminating zero (or `count` units when count >= 0).
std::string Utf16ToUtf8(const char16_t* s, long count = -1);
std::u16string Utf8ToUtf16(const std::string& s);

}  // namespace okaywinrun
