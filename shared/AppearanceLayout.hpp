#pragma once
// The sizes of the appearance controls (shared/AppearanceUI.hpp: the design cards and the options under them), worked out from the
// width they are given, the text line's height and the UI scale. Pure maths with no UI in it, so it is unit tested
// (tests/test_editor_layout.cpp). Written for the editor UI audit (docs/editor/editor_ui_audit.md, item 37, UI round 10): the
// controls were drawn in fixed pixels, so at 150% in the editor's Edit > Appearance the design's name ran over its card's bottom edge,
// "Corner roundness" ran into its slider and the accent swatches stayed 22 px while everything round them grew.
// At a scale of 1 (the launcher's Settings page, and the editor at 100% with its 18 px text line) every size is what it was.
// Written by us; no code from another project.
#include <algorithm>
#include <cmath>

namespace okayappearance {

/// The design cards: how many in a row, each card's size and the strip at its bottom that holds the design's name.
/// The cards are at least 150 px (times `scale`) wide with 10 px (times the scale) between them; the picture is 0.62 of the width and
/// the name strip 22 px (times the scale), or the text line and 4 px (times the scale) when that is taller. The name sits 2 px (times
/// the scale) into the strip.
struct CardLayout { int perRow = 1; float gap = 10.0f; float w = 0.0f; float h = 0.0f; float strip = 22.0f; float nameY = 2.0f; };
inline CardLayout FitDesignCards(float width, int count, float lineH, float scale) {
    const float s = std::isfinite(scale) && scale > 0.0f ? scale : 1.0f;
    width = std::isfinite(width) && width > 0.0f ? width : 0.0f;
    lineH = std::isfinite(lineH) && lineH > 0.0f ? lineH : 0.0f;
    CardLayout c;
    c.gap = 10.0f * s;
    c.perRow = std::max(1, std::min(std::max(1, count), (int)((width + c.gap) / (150.0f * s + c.gap))));
    c.w = std::floor((width - c.gap * (float)(c.perRow - 1)) / (float)c.perRow);
    c.strip = std::max(22.0f * s, std::ceil(lineH + 4.0f * s));
    c.h = std::floor(c.w * 0.62f) + c.strip;
    c.nameY = 2.0f * s;
    return c;
}

/// The options under the cards: a label column, then the control. The label column is 170 px (times `scale`) or 36% of `width`,
/// whichever is less, but never narrower than the widest label and 12 px (times the scale), so no label runs into its control. The
/// control is up to 320 px (times the scale) wide, at least 120 px (times the scale), and ends 8 px (times the scale) before the edge
/// when it can.
struct OptionColumns { float labelW = 0.0f; float ctrlW = 0.0f; };
inline OptionColumns FitOptionColumns(float width, float widestLabel, float scale) {
    const float s = std::isfinite(scale) && scale > 0.0f ? scale : 1.0f;
    width = std::isfinite(width) && width > 0.0f ? width : 0.0f;
    widestLabel = std::isfinite(widestLabel) && widestLabel > 0.0f ? widestLabel : 0.0f;
    OptionColumns o;
    o.labelW = std::max(std::min(170.0f * s, width * 0.36f), std::ceil(widestLabel + 12.0f * s));
    o.ctrlW = std::max(120.0f * s, std::min(320.0f * s, width - o.labelW - 8.0f * s));
    return o;
}

} // namespace okayappearance
