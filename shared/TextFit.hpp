#pragma once
// A line of text shortened with "…" to fit a width, at the current font size (Dear ImGui's names over OkayUI). Moved out of
// launcher/main.cpp (FitText, 2026-11-30) so OkayConsole shortens text the same way. Our own code.
#include "imgui.h"
#include <string>

namespace okaytext {

/// `s` as is when it fits `maxW`, else cut at a whole UTF-8 character and ended with "…" ("" when nothing fits).
inline std::string FitText(const std::string& s, float maxW) {
    if (maxW <= 0.0f) return std::string();
    if (ImGui::CalcTextSize(s.c_str()).x <= maxW) return s;
    const char* ell = "\xE2\x80\xA6";
    const float ew = ImGui::CalcTextSize(ell).x;
    std::size_t n = s.size();
    while (n > 0) {
        --n;
        while (n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80) --n;
        if (ImGui::CalcTextSize(s.c_str(), s.c_str() + n).x + ew <= maxW) break;
    }
    return s.substr(0, n) + ell;
}

}  // namespace okaytext
