#pragma once
// Visual Script layout with no graph and no drawing (docs/feature_map/14-visual-scripting.md 14.1, 14.10.5): auto-arrange puts blocks
// in columns by how far along the flow they are. The editor's Arrange command and OkayBuilder's layout use it. Moved from
// editor/VsCanvasTools.hpp unchanged (OkayBuilder Stage 2). Written for this project.
#include <algorithm>
#include <cstddef>
#include <utility>
#include <vector>

namespace okay::vs {

/// One wire for auto-arrange: `from` runs or feeds `to`.
struct VsArrangeEdge { int from = 0, to = 0; };

/// Auto-arrange: blocks in columns by how far along the flow they are (a block's column is one more than the furthest
/// block wired into it), each column stacked top to bottom in the order the blocks were in, the whole group keeping
/// its top-left corner. A value block lands in the column just before the first block that reads it. Wires that loop
/// back are ignored. Returns the new positions in the order of `ids`.
inline std::vector<std::pair<float, float>> VsAutoArrange(const std::vector<int>& ids, const std::vector<float>& xs,
                                                          const std::vector<float>& ys, const std::vector<float>& widths,
                                                          const std::vector<float>& heights,
                                                          const std::vector<VsArrangeEdge>& edges,
                                                          float gapX = 80.0f, float gapY = 30.0f) {
    const std::size_t n = ids.size();
    std::vector<std::pair<float, float>> out(n);
    if (n == 0 || xs.size() != n || ys.size() != n) return out;
    auto idx = [&](int id) { for (std::size_t i = 0; i < n; ++i) if (ids[i] == id) return (int)i; return -1; };
    std::vector<int> col(n, 0);
    // Longest path from the starts, at most n rounds (a loop back can't push a column forever).
    for (std::size_t round = 0; round < n; ++round) {
        bool moved = false;
        for (const VsArrangeEdge& e : edges) {
            const int a = idx(e.from), b = idx(e.to);
            if (a < 0 || b < 0 || a == b) continue;
            if (col[(std::size_t)b] < col[(std::size_t)a] + 1 && col[(std::size_t)a] + 1 < (int)n) { col[(std::size_t)b] = col[(std::size_t)a] + 1; moved = true; }
        }
        if (!moved) break;
    }
    // A value block with no inputs sits just before its first reader, not at the far left.
    for (std::size_t i = 0; i < n; ++i) {
        bool hasIn = false; int firstReader = 1 << 30;
        for (const VsArrangeEdge& e : edges) {
            if (idx(e.to) == (int)i && idx(e.from) >= 0) hasIn = true;
            if (idx(e.from) == (int)i && idx(e.to) >= 0) firstReader = std::min(firstReader, col[(std::size_t)idx(e.to)]);
        }
        if (!hasIn && firstReader < (1 << 30) && firstReader - 1 > col[i]) col[i] = firstReader - 1;
    }
    float x0 = xs[0], y0 = ys[0];
    for (std::size_t i = 0; i < n; ++i) { x0 = std::min(x0, xs[i]); y0 = std::min(y0, ys[i]); }
    int maxCol = 0;
    for (int c : col) maxCol = std::max(maxCol, c);
    float x = x0;
    for (int c = 0; c <= maxCol; ++c) {
        std::vector<std::size_t> here;
        for (std::size_t i = 0; i < n; ++i) if (col[i] == c) here.push_back(i);
        if (here.empty()) continue;
        std::stable_sort(here.begin(), here.end(), [&](std::size_t a, std::size_t b) { return ys[a] < ys[b]; });
        float y = y0, w = 0.0f;
        for (std::size_t i : here) {
            out[i] = {x, y};
            y += (i < heights.size() ? heights[i] : 0.0f) + gapY;
            w = std::max(w, i < widths.size() ? widths[i] : 0.0f);
        }
        x += w + gapX;
    }
    return out;
}

}  // namespace okay::vs
