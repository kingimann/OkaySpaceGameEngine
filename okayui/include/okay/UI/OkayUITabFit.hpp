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
// icon-only tab therefore gives it its name back and the others move, but the tab still covers the pointer. When the
// chosen tab would lose its title too (or icons only do not fit), the other tabs leave the strip from the right until its whole title
// fits or no other is left, and it shows its title, cut with "..." when it must (UI round 22); with no chosen tab, or when it alone is
// too wide, every tab is made narrower by the same factor.
#include <algorithm>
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
    // UI round 22: the chosen tab lost its title, or icons only are still too wide (the Tall layout's Project strip at 150%: three tabs
    // of 64 px in about 175). Before, every
    // tab was made narrower by the same factor, too narrow for its icon, so the strip showed nothing but the chosen tab's close cross.
    // Now the other tabs leave the strip, the rightmost first (width 0: not drawn; the host's tab list still has them), until the chosen
    // tab's whole title fits or no other tab is left; the chosen tab gets its title back with the room there is (the strip cuts a title
    // that is still too long with "...").
    if (keep < n && (total > room || out.iconOnly[keep])) {
        const float keepFull = full[keep] > 0.0f ? full[keep] : 0.0f;
        auto keepShort = [&] { return out.iconOnly[keep] && total - out.width[keep] + keepFull > room; };   // its whole title does not fit
        for (std::size_t j = n; j-- > 0 && (total > room || keepShort());) {   // (the chosen tab's name comes before the others' icons)
            if (j == keep || out.width[j] <= 0.0f) continue;
            total -= out.width[j];
            out.width[j] = 0.0f;
            out.iconOnly[j] = true;
        }
        if (out.iconOnly[keep] && total - out.width[keep] + keepFull > room) {   // its whole title does not fit: what there is, cut
            const float give = std::max(out.width[keep], room - (total - out.width[keep]));
            total += give - out.width[keep];
            out.width[keep] = give;
            out.iconOnly[keep] = false;
        } else if (out.iconOnly[keep]) {   // the whole title fits again
            total += keepFull - out.width[keep];
            out.width[keep] = keepFull;
            out.iconOnly[keep] = false;
        }
    }
    if (total > room && total > 0.0f) {   // still too wide (no chosen tab, or it alone is wider): every tab narrower by the same factor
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
