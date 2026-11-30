#pragma once
// OkayLive text helpers: clean chat text, display-safe names and simple case folding. Plan: docs/engine/okaylive_plan.md
// 4.3 and 4.5. Walking UTF-8 uses the engine's own okay/Core/Utf8.hpp. The folded ranges were typed in from the Unicode
// code charts for those blocks (no outside code, no Unicode data files) and are checked by tests/test_okaylive_parser.cpp.
#include <cstddef>
#include <string>
#include <string_view>

namespace okay::stream {

/// Clean text from a platform: bad UTF-8 becomes U+FFFD, control characters (C0, DEL, C1) and the bidi override and
/// isolate marks (U+202A..U+202E, U+2066..U+2069) become a space, and the result is cut to at most maxBytes on a code
/// point boundary. Tabs and new lines become spaces too: chat is one line.
std::string SanitizeText(std::string_view in, std::size_t maxBytes);

/// A name for drawing as plain text: SanitizeText, spaces at both ends trimmed, at most maxCodePoints code points.
/// Never empty (an empty or all-space name becomes "viewer").
std::string SafeDisplayName(std::string_view in, std::size_t maxCodePoints = 25);

/// Simple case folding for matching, "where simple": ASCII, Latin-1 letters (U+00C0..U+00DE but not U+00D7), Greek
/// capitals (U+0391..U+03A9, not the empty U+03A2), Cyrillic capitals (U+0400..U+042F) map to small letters; full-width
/// ASCII (U+FF01..U+FF5E) maps to plain ASCII. Look-alikes from other scripts are not folded (plan 4.3).
char32_t FoldCodePoint(char32_t cp);
std::string FoldCase(std::string_view in);

inline bool IsAsciiSpace(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; }

} // namespace okay::stream
