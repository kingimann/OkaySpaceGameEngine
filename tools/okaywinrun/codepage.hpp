#pragma once
// okay-winrun's code pages: the byte encodings kernel32's MultiByteToWideChar / WideCharToMultiByte and the C runtime
// convert to and from Windows' 16-bit wide strings. UTF-8 itself is text.hpp's; this adds the single-byte pages.
//
// CP_ACP (the program's "ANSI" page) is UTF-8 here, not 1252 as on an English Windows (Wine reports 1252): Linux file
// names, the environment and our own programs' text are UTF-8, and Windows itself lets a program choose UTF-8 as its
// ANSI page. 1252, 437, 28591 (ISO 8859-1) and 20127 (US-ASCII) are there when a program names them.
// Written from Microsoft's published code page table for 437 (OEM United States); 1252 is the engine's table
// (engine/src/Browser/Encoding.cpp).
#include <cstddef>
#include <cstdint>
#include <string>

namespace okaywinrun {

// The C runtime's and kernel32's code page numbers.
constexpr uint32_t kCpAcp = 0, kCpOemcp = 1, kCpThreadAcp = 3, kCpUtf8 = 65001;
// The program's ANSI page (UTF-8, see above) and OEM page (437, as on an English Windows).
constexpr uint32_t kAnsiCodePage = kCpUtf8, kOemCodePage = 437;

// Length of a zero-terminated wide string, in 16-bit units.
size_t WideLength(const char16_t* s);
// A program's zero-terminated wide string as a std::u16string (empty for null).
std::u16string WideString(const char16_t* s);

// The code page `cp` names (CP_ACP and CP_THREAD_ACP become UTF-8, CP_OEMCP 437); 0 when we do not know it.
uint32_t ResolveCodePage(uint32_t cp);
// Bytes in code page `cp` to UTF-16. Strict: false at the first byte sequence that is not valid (else it becomes
// U+FFFD in UTF-8, as Windows does). False also for an unknown code page.
bool DecodeBytes(uint32_t cp, const char* s, size_t n, std::u16string& out, bool strict = false);
// UTF-16 to bytes in code page `cp`. A character the code page lacks becomes `defaultChar` (or '?') and sets
// *usedDefault. False for an unknown code page.
bool EncodeWide(uint32_t cp, const char16_t* s, size_t n, std::string& out, const char* defaultChar = nullptr,
                bool* usedDefault = nullptr);

}  // namespace okaywinrun
