#pragma once
// Fitting a strip of dock tabs into the room it has, when the host draws an icon on each tab (the editor does).
// Pure maths with no UI in it, so it is unit tested (tests/test_editor_layout.cpp). Written for OkayUI from the
// editor UI audit (docs/editor/editor_ui_audit.md, item 9): at 125% and 150% the tab titles in a narrow strip were
// cut to "Consol..." and "Pr...". With icons the rule is: a tab whose whole title does not fit shows only its icon
// (its full title is the tooltip), and the room it gives back lets the other tabs keep their whole titles.
//
//   full[i]  the width tab i needs with its whole title (padding, icon room, title and close box)
//   icon[i]  the width tab i needs with its icon only (padding with the icon room, and the close box)
//   room     the strip's width for the tabs
//
// Steps: if every whole title fits, nothing changes. Otherwise tabs drop their titles one at a time, the one that
// gives back the most room first (on a tie, the one further right), until the strip fits. `keep` (the chosen tab, UI
// round 5: the owner wants the open panel's name always shown) never drops its title while another tab can; clicking an
// icon-only tab therefore gives it its name back and the others move, but the tab still covers the pointer. If even icons
// only do not fit, every tab is made narrower by the same factor (as the strip did before, for every tab).
#include <cstddef>
#include <vector>

namespace OkayUI::tabfit {

struct TabFit {
    std::vector<float> width;      // the width each tab gets
    std::vector<bool> iconOnly;    // true: draw no title on this tab (the host's icon stands for it)
};

inline TabFit FitTabs(const std::vector<float>& full, const std::vector<float>& icon, float room, std::size_t keep = (std::size_t)-1) {
    TabFit out;
    const std::size_t n = full.size();
    out.width.assign(n, 0.0f);
    out.iconOnly.assign(n, false);
    if (n == 0) return out;
    if (!(room > 0.0f)) room = 0.0f;
    float total = 0.0f;
    for (std::size_t i = 0; i < n; ++i) {
        const float f = full[i] > 0.0f ? full[i] : 0.0f;
        out.width[i] = f;
        total += f;
    }
    for (int pass = 0; pass < 2 && total > room; ++pass)   // pass 0: every tab but `keep`; pass 1: `keep` too, if still too wide
    while (total > room) {
        // the tab that gives back the most room by dropping its title; ties go to the one further right
        std::size_t best = n;
        float bestSave = 0.0f;
        for (std::size_t i = 0; i < n; ++i) {
            if (out.iconOnly[i] || (pass == 0 && i == keep)) continue;
            const float ic = i < icon.size() && icon[i] > 0.0f ? icon[i] : 0.0f;
            const float save = out.width[i] - ic;
            if (save > 0.0f && save >= bestSave) { best = i; bestSave = save; }
        }
        if (best == n) break;   // no title left to drop
        out.iconOnly[best] = true;
        out.width[best] -= bestSave;
        total -= bestSave;
    }
    if (total > room && total > 0.0f) {   // icons only still too wide: every tab narrower by the same factor
        const float k = room / total;
        for (float& w : out.width) w *= k;
    }
    return out;
}

/// The sum of the widths (what the strip uses).
inline float TotalWidth(const TabFit& f) {
    float t = 0.0f;
    for (float w : f.width) t += w;
    return t;
}

} // namespace OkayUI::tabfit
