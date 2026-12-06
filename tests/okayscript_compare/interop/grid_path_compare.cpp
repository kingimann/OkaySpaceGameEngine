// The engine's 2D grid paths (engine/src/AI/NavigationGrid.cpp: Navigation::GridPath, GridLineClear and
// SmoothGridPath, over the dense A* of engine/include/okay/AI/GridAStar.hpp) against their OkayScript port
// (okayscript/engine/ai/grid_path.okay, compiled with `okayscript build --emit obj` and linked here). Both get the same
// grids: random sizes and wall densities, four and eight directions, with and without per-cell prices (also prices of
// 0, below 0, infinite and NaN, and price lists of the wrong length), with and without smoothing; start and goal on
// open cells, on walls, outside the grid and on the same cell; walled-off goals (no path); open grids where many
// routes cost the same (ties); bad sizes. Each path must be the same cells in the same order; the line test and the
// string pulling are also compared on their own. With OKAY_INTEROP_TIMING=1 it also times both sides. Our own code.
#include "c_abi.hpp"

#include "../../../engine/src/AI/NavigationGrid.cpp"   // the grid paths (header-only engine parts; Tilemap is inline)

#include "compare_util.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <vector>

using okay::GridCell;
using okay::Navigation;

extern "C" {
OKAY_C int64_t okay_gridpath_find(const uint8_t* walkable, uint64_t n, int32_t width, int32_t height, int32_t sx,
                                  int32_t sy, int32_t gx, int32_t gy, bool diagonal, const float* costs, uint64_t nc,
                                  bool smooth, GridCell* out, uint64_t room);
OKAY_C bool okay_gridpath_line_clear(const uint8_t* walkable, uint64_t n, int32_t width, int32_t height, GridCell a,
                                     GridCell b);
OKAY_C int64_t okay_gridpath_smooth(const uint8_t* walkable, uint64_t n, int32_t width, int32_t height,
                                    const GridCell* path, uint64_t np, GridCell* out, uint64_t room);
}

namespace {

InputRandom rnd(0x9E3779B97F4A7C15ULL);

struct Case {
    int w = 0, h = 0;
    std::vector<bool> walk;
    std::vector<uint8_t> bytes;   // the same cells as bytes, for the C side
    std::vector<float> costs;
    bool priced = false;          // pass `costs` at all
    int sx = 0, sy = 0, gx = 0, gy = 0;
    bool diag = false, smooth = false;
};

void Bytes(Case& c) {
    c.bytes.assign(c.walk.size(), 0);
    for (size_t i = 0; i < c.walk.size(); ++i) c.bytes[i] = c.walk[i] ? 1 : 0;
}

// A cell on the grid, or now and then one just outside it.
void PickEnds(Case& c) {
    auto pick = [&](int& x, int& y) {
        if (rnd.Below(25) == 0) {
            x = int(rnd.Below(uint32_t(c.w + 4))) - 2;
            y = int(rnd.Below(uint32_t(c.h + 4))) - 2;
        } else {
            x = int(rnd.Below(uint32_t(c.w)));
            y = int(rnd.Below(uint32_t(c.h)));
            // Mostly open ends, so most searches have something to do.
            if (rnd.Below(10) != 0) c.walk[size_t(y) * c.w + x] = true;
        }
    };
    pick(c.sx, c.sy);
    if (rnd.Below(20) == 0) { c.gx = c.sx; c.gy = c.sy; }   // start == goal
    else pick(c.gx, c.gy);
}

float Price() {
    switch (rnd.Below(40)) {
    case 0: return 0.0f;
    case 1: return -1.0f;
    case 2: return std::numeric_limits<float>::infinity();
    case 3: return std::numeric_limits<float>::quiet_NaN();
    case 4: return 1e30f;
    default: {
        // A few whole prices (many equal routes) or any price from 0.1 to 10.
        if (rnd.Below(2) == 0) return float(1 + rnd.Below(4));
        return 0.1f + float(rnd.Below(10000)) * 0.001f;
    }
    }
}

Case RandomCase(int kind) {
    Case c;
    c.w = 1 + int(rnd.Below(kind == 2 ? 80 : 30));
    c.h = 1 + int(rnd.Below(kind == 2 ? 80 : 30));
    const uint32_t wallPct = kind == 1 ? 0 : rnd.Below(55);   // kind 1: open grids, all ties
    c.walk.assign(size_t(c.w) * c.h, true);
    for (size_t i = 0; i < c.walk.size(); ++i) c.walk[i] = rnd.Below(100) >= wallPct;
    c.diag = rnd.Below(2) == 0;
    c.smooth = rnd.Below(3) == 0;
    const uint32_t p = rnd.Below(6);
    if (p >= 3) {
        c.priced = true;
        c.costs.resize(c.walk.size());
        for (float& f : c.costs) f = Price();
        if (p == 5 && rnd.Below(4) == 0) c.costs.pop_back();   // the wrong length: no prices
        if (p == 5 && rnd.Below(8) == 0) c.costs.push_back(1.0f);
    }
    PickEnds(c);
    // kind 3: a full wall across the middle (column or row), so the goal is cut off unless both ends are on one side.
    if (kind == 3 && c.w > 2 && c.h > 2) {
        if (rnd.Below(2) == 0) { const int x = c.w / 2; for (int y = 0; y < c.h; ++y) c.walk[size_t(y) * c.w + x] = false; }
        else { const int y = c.h / 2; for (int x = 0; x < c.w; ++x) c.walk[size_t(y) * c.w + x] = false; }
    }
    Bytes(c);
    return c;
}

std::vector<GridCell> CppPath(const Case& c) {
    return Navigation::GridPath(c.walk, c.w, c.h, c.sx, c.sy, c.gx, c.gy, c.diag, c.priced ? &c.costs : nullptr,
                                c.smooth);
}
std::vector<GridCell> OkayPath(const Case& c) {
    std::vector<GridCell> out(c.bytes.size() + 1);
    const int64_t n = okay_gridpath_find(c.bytes.data(), c.bytes.size(), c.w, c.h, c.sx, c.sy, c.gx, c.gy, c.diag,
                                         c.priced ? c.costs.data() : nullptr, c.priced ? c.costs.size() : 0, c.smooth,
                                         out.data(), out.size());
    out.resize(size_t(n < 0 ? 0 : n));
    return out;
}

bool SamePath(const std::vector<GridCell>& a, const std::vector<GridCell>& b, const char* name, int i) {
    bool same = a.size() == b.size();
    for (size_t k = 0; same && k < a.size(); ++k) same = a[k].x == b[k].x && a[k].y == b[k].y;
    if (same) return true;
    static int shown = 0;
    if (shown++ < 10) {
        std::printf("  %s #%d: C++ %zu cells, OkayScript %zu cells\n", name, i, a.size(), b.size());
        size_t k = 0;
        while (k < a.size() && k < b.size() && a[k].x == b[k].x && a[k].y == b[k].y) ++k;
        if (k < a.size()) std::printf("    C++ cell %zu: (%d, %d)\n", k, a[k].x, a[k].y);
        if (k < b.size()) std::printf("    OkayScript cell %zu: (%d, %d)\n", k, b[k].x, b[k].y);
    }
    return false;
}

}  // namespace

int main() {
    // Paths: four kinds of grids (mixed, open, larger, cut in two).
    const int kCases = 6000;
    std::vector<Case> cases;
    cases.reserve(kCases);
    for (int i = 0; i < kCases; ++i) cases.push_back(RandomCase(i % 4));
    int bad = 0, found = 0, empty = 0;
    for (int i = 0; i < kCases; ++i) {
        const std::vector<GridCell> a = CppPath(cases[i]);
        if (!SamePath(a, OkayPath(cases[i]), "path", i)) ++bad;
        if (a.empty()) ++empty; else ++found;
    }
    ReportCount("paths", kCases, bad);
    // How many had a route (fixed by the input sequence; printed so a change in the cases shows).
    std::printf("paths with a route: %d, without: %d\n", found, empty);

    // Bad sizes and short walkable lists: no path on either side.
    bad = 0;
    int compared = 0;
    {
        const int sizes[][2] = {{0, 5}, {5, 0}, {-3, 4}, {4, -1}, {4097, 4097}, {1 << 24, 2}};
        for (auto& s : sizes) {
            Case c;
            c.w = s[0];
            c.h = s[1];
            c.walk.assign(16, true);
            Bytes(c);
            if (!SamePath(CppPath(c), OkayPath(c), "bad size", compared)) ++bad;
            ++compared;
        }
        Case c;
        c.w = 5; c.h = 5; c.walk.assign(24, true); c.gx = 4; c.gy = 3;   // one cell short
        Bytes(c);
        if (!SamePath(CppPath(c), OkayPath(c), "short list", compared)) ++bad;
        ++compared;
    }
    ReportCount("bad sizes", compared, bad);

    // The line test on its own: random grids, random pairs of cells (some outside the grid).
    bad = 0;
    const int kLines = 50000;
    for (int i = 0; i < kLines; ++i) {
        const Case& c = cases[size_t(i) % cases.size()];
        auto cell = [&] {
            return GridCell{int(rnd.Below(uint32_t(c.w + 2))) - 1, int(rnd.Below(uint32_t(c.h + 2))) - 1};
        };
        const GridCell a = cell(), b = cell();
        const bool x = Navigation::GridLineClear(c.walk, c.w, c.h, a, b);
        const bool y = okay_gridpath_line_clear(c.bytes.data(), c.bytes.size(), c.w, c.h, a, b);
        if (x != y) {
            ++bad;
            if (bad <= 10) std::printf("  line #%d: (%d,%d)-(%d,%d) C++ %d, OkayScript %d\n", i, a.x, a.y, b.x, b.y, x, y);
        }
    }
    ReportCount("line tests", kLines, bad);

    // String pulling on its own: the unsmoothed paths found above, and random walks of cells.
    bad = 0;
    int pulls = 0;
    for (int i = 0; i < kCases; ++i) {
        Case c = cases[i];
        c.smooth = false;
        std::vector<GridCell> path = CppPath(c);
        if (i % 3 == 0) {   // a random walk instead (cells next to each other, walls or not)
            path.clear();
            GridCell p{int(rnd.Below(uint32_t(c.w))), int(rnd.Below(uint32_t(c.h)))};
            const int len = int(rnd.Below(12));
            for (int k = 0; k < len; ++k) {
                path.push_back(p);
                p.x += int(rnd.Below(3)) - 1;
                p.y += int(rnd.Below(3)) - 1;
            }
        }
        const std::vector<GridCell> a = Navigation::SmoothGridPath(c.walk, c.w, c.h, path);
        std::vector<GridCell> b(path.size() + 1);
        const int64_t n = okay_gridpath_smooth(c.bytes.data(), c.bytes.size(), c.w, c.h, path.data(), path.size(),
                                               b.data(), b.size());
        b.resize(size_t(n < 0 ? 0 : n));
        if (!SamePath(a, b, "smooth", i)) ++bad;
        ++pulls;
    }
    ReportCount("smoothing", pulls, bad);

    if (TimingWanted()) {
        // The same 6000 searches on both sides (smoothing as each case asks), best of 5.
        volatile size_t sink = 0;
        const double a = BestSeconds([&] { size_t s = 0; for (const Case& c : cases) s += CppPath(c).size(); sink = s; });
        const double b = BestSeconds([&] { size_t s = 0; for (const Case& c : cases) s += OkayPath(c).size(); sink = s; });
        TimingLine("grid paths", a, b, double(kCases), "path");
        // One larger search: a 200 x 200 grid with 25% walls, eight directions, priced.
        Case big;
        big.w = big.h = 200;
        big.walk.assign(40000, true);
        InputRandom r2(42);
        for (size_t i = 0; i < big.walk.size(); ++i) big.walk[i] = r2.Below(100) >= 25;
        big.walk[0] = big.walk[39999] = true;
        big.costs.resize(40000);
        for (float& f : big.costs) f = 1.0f + float(r2.Below(4));
        big.priced = true;
        big.diag = true;
        big.gx = big.gy = 199;
        Bytes(big);
        const double c = BestSeconds([&] { sink = CppPath(big).size(); });
        const double d = BestSeconds([&] { sink = OkayPath(big).size(); });
        TimingLine("200x200 path", c, d, 1.0, "path");
        (void)sink;
    }
    std::printf("%s\n", DifferTotal() ? "DIFFERENT" : "identical");
    return DifferTotal() ? 1 : 0;
}
