#pragma once
// The start screen of the Visual Script window: when a graph is new or empty it shows big recipe cards instead of
// a blank canvas. This header holds the cards (the existing recipes, VisualScriptRecipes.hpp, one plain sentence
// each), when the screen shows, and how the cards are laid out. No ImGui: the canvas draws, tests check the rules.
#include "VisualScriptRecipes.hpp"
#include <algorithm>
#include <string>
#include <vector>

namespace okay::editor::vsed {

struct VsStartCard {
    int recipe = 0;          ///< index into VsRecipes()
    std::string title;
    std::string line;        ///< one plain sentence
};

/// One sentence of a recipe blurb: the part before " Example:".
inline std::string VsStartSentence(const char* blurb) {
    std::string s = blurb ? blurb : "";
    const auto e = s.find(" Example:");
    if (e != std::string::npos) s.erase(e);
    return s;
}

/// The cards, in the order the recipes are listed. At most `maxCards` (8 by default).
inline std::vector<VsStartCard> VsStartCards(int maxCards = 8) {
    std::vector<VsStartCard> out;
    const auto& r = VsRecipes();
    for (int i = 0; i < (int)r.size() && (int)out.size() < maxCards; ++i)
        out.push_back({i, r[(std::size_t)i].name, VsStartSentence(r[(std::size_t)i].blurb)});
    return out;
}

/// Show the start screen? Only for a graph with no blocks, and not when the person chose "Start empty" for this
/// graph, hid it for good, or the file could not be opened.
inline bool VsStartVisible(int nodeCount, bool hiddenForGood, bool startedEmpty, bool fileMissing) {
    return nodeCount == 0 && !hiddenForGood && !startedEmpty && !fileMissing;
}

struct VsStartRect { float x = 0, y = 0, w = 0, h = 0; };

/// Positions for `count` cards in a canvas `w` x `h` wide (with a header of `headerH` above and `footerH` below
/// for the title and the buttons). Cards in rows of up to `perRow`, each with the same size, centred.
/// UI round 24 (audit item VS-12): `scale` is the UI scale (every size here is written for 100% and grows with it), and the
/// columns follow the width: `perRow` (4) while a card can be at least 180 px times the scale, else 2, else 1. In a wide
/// canvas at 100% the cards are where they were.
inline std::vector<VsStartRect> VsStartLayout(int count, float w, float h, float headerH = 110.0f, float footerH = 70.0f,
                                              int perRow = 4, float gap = 14.0f, float scale = 1.0f) {
    std::vector<VsStartRect> r;
    if (count <= 0) return r;
    if (!(scale > 0.0f) || !(scale < 100.0f)) scale = 1.0f;
    const float g = gap * scale, side = 48.0f * scale, minCard = 180.0f * scale;
    int cols = std::max(1, std::min(perRow, count));
    while (cols > 1 && (w - side - g * (float)(cols - 1)) / (float)cols < minCard) cols = cols > 2 ? std::max(2, cols / 2) : 1;
    const int rows = (count + cols - 1) / cols;
    float cw = std::min(250.0f * scale, (w - side - g * (cols - 1)) / (float)cols);
    float ch = std::min(150.0f * scale, (h - (headerH + footerH) * scale - g * (rows - 1)) / (float)rows);
    cw = std::max(cw, 60.0f * scale); ch = std::max(ch, 50.0f * scale);
    const float totalW = cw * cols + g * (cols - 1), totalH = ch * rows + g * (rows - 1);
    const float x0 = (w - totalW) * 0.5f;
    const float y0 = std::max(headerH * scale, (h - totalH) * 0.5f - 10.0f * scale);
    for (int i = 0; i < count; ++i) {
        const int c = i % cols, row = i / cols;
        r.push_back({x0 + c * (cw + g), y0 + row * (ch + g), cw, ch});
    }
    return r;
}

} // namespace okay::editor::vsed
