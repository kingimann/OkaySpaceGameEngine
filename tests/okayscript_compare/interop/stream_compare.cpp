// The engine's streaming and optimization logic (engine/src/Optimize/StreamingGrid.cpp, LodGroup.cpp with
// MeshSimplify.cpp's LodScreenHeightFor and LodDistanceFor, MipBudget.cpp) against their OkayScript ports
// (okayscript/engine/stream/streaming_grid.okay, lod.okay, mip_budget.okay, through their *_c.okay C interfaces,
// compiled with `okayscript build --emit obj` and linked here). Every float must be the same bits, every list the same
// cells in the same order.
//
// - The cell grid: CellOf, DistanceToCell, Reach and Priority on random grids and points; then whole worlds run frame by
//   frame on both sides at once (each its own grid): the viewer walks, jumps, stands on cell edges, looks around and
//   looks ahead; cells are registered, unregistered, loaded, failed and re-configured between frames. The world's hooks
//   are C++ functions on both sides that write each call (which hook, the cell, the asset name) into a log and answer
//   from a hash of the call and the frame number (loads refused now and then, cells kept now and then), so the logs,
//   each frame's lists and counts, the loaded and loading cells, the resident cost, the states and the failure counts
//   must all agree.
// - LOD: SelectLodByHeight, SelectLod, LodSwitchDistance, SelectLodByDistance, Valid, FovHeightPx and the screen height
//   on random groups (valid and broken), views, distances, biases and previous levels, and 200-frame walks that feed the
//   state back.
// - Mips: FullMipCount, MipChainBytes, DesiredMip and whole PlanMips runs (budgets from none to far too small).
//
// One exception, checked rather than ignored: the C++ calls the C library's tanf (LOD) and log2f (DesiredMip), which
// are not correctly rounded (glibc 2.39: tanf is off by one unit in the last place for about 5% of these angles), while
// okay.math computes in double and rounds once. The engine's .cpp files are included here with std::tan and std::log2
// sent through a switch (OkayTestTan, OkayTestLog2) that calls the C library as before unless `g_roundedLibm` is set,
// when it gives the correctly rounded value ((float)tan(double), (float)log2(double)). When an answer differs, the C++ is
// run again with the switch set, and that answer must equal OkayScript's exactly; such cases are counted apart and printed
// with OKAY_INTEROP_TIMING=1 (the count depends on the C library). Any other difference fails. Our own code.
#include "c_abi.hpp"

#include <cmath>
#include "okay/Optimize/LodGroup.hpp"
#include "okay/Optimize/MeshSimplify.hpp"
#include "okay/Optimize/MipBudget.hpp"
#include "okay/Optimize/StreamingGrid.hpp"

// The C library's tangent and base-2 logarithm, or with g_roundedLibm the correctly rounded ones (see the top).
bool g_roundedLibm = false;
namespace std {
inline float OkayTestTan(float x) { return ::g_roundedLibm ? float(std::tan(double(x))) : std::tan(x); }
inline double OkayTestTan(double x) { return std::tan(x); }
inline float OkayTestLog2(float x) { return ::g_roundedLibm ? float(std::log2(double(x))) : std::log2(x); }
inline double OkayTestLog2(double x) { return std::log2(x); }
}  // namespace std
#define tan OkayTestTan
#define log2 OkayTestLog2
#include "../../../engine/src/Optimize/StreamingGrid.cpp"
#include "../../../engine/src/Optimize/LodGroup.cpp"
#include "../../../engine/src/Optimize/MeshSimplify.cpp"   // LodScreenHeightFor, LodDistanceFor
#include "../../../engine/src/Optimize/MipBudget.cpp"
#undef tan
#undef log2

#include "compare_util.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using okay::Vec3;
using namespace okay::optimize;

struct FrameCounts {
    int64_t loadRequested, unloadRequested, loadCancelled;
    int32_t wanted, loaded, loading, deferredByBudget, deferredByLimit, evictedForBudget;
};
typedef bool (OKAY_C* HookFn)(int32_t kind, int32_t x, int32_t y, int32_t z, const unsigned char* asset, uint64_t len,
                              uint64_t user);
struct GroupParams {
    float size, cullScreenHeight, minPixelHeight;
    int32_t fadeMode;
    float fadeWidth, hysteresis;
};
struct PlanTotals {
    float totalBytes, desiredBytes, fullBytes, budgetBytes;
    int32_t demotions;
    bool overBudget;
};

extern "C" {
OKAY_C uint64_t okay_stream_grid_create(StreamingConfig cfg, uint32_t present, HookFn hook, uint64_t user);
OKAY_C void okay_stream_grid_destroy(uint64_t h);
OKAY_C void okay_stream_grid_set_config(uint64_t h, StreamingConfig cfg);
OKAY_C bool okay_stream_grid_register(uint64_t h, CellCoord c, const char* asset, uint64_t len, float cost);
OKAY_C int32_t okay_stream_grid_register_range(uint64_t h, CellCoord lo, CellCoord hi, float cost);
OKAY_C bool okay_stream_grid_unregister(uint64_t h, CellCoord c);
OKAY_C bool okay_stream_grid_is_registered(uint64_t h, CellCoord c);
OKAY_C int32_t okay_stream_grid_registered_count(uint64_t h);
OKAY_C CellCoord okay_stream_grid_cell_of(uint64_t h, Vec3 p);
OKAY_C float okay_stream_grid_distance_to_cell(uint64_t h, Vec3 p, CellCoord c);
OKAY_C float okay_stream_grid_reach(uint64_t h, Vec3 p, CellCoord c);
OKAY_C float okay_stream_grid_priority(uint64_t h, Vec3 pos, Vec3 dir, CellCoord c);
OKAY_C void okay_stream_grid_update(uint64_t h, Vec3 pos, Vec3 dir, Vec3 look, FrameCounts* counts, CellCoord* loads,
                                    uint64_t nl, CellCoord* unloads, uint64_t nu, CellCoord* cancels, uint64_t nc);
OKAY_C bool okay_stream_grid_notify_loaded(uint64_t h, CellCoord c);
OKAY_C void okay_stream_grid_notify_failed(uint64_t h, CellCoord c);
OKAY_C int32_t okay_stream_grid_state(uint64_t h, CellCoord c);
OKAY_C uint64_t okay_stream_grid_loaded_cells(uint64_t h, CellCoord* out, uint64_t room);
OKAY_C uint64_t okay_stream_grid_loading_cells(uint64_t h, CellCoord* out, uint64_t room);
OKAY_C float okay_stream_grid_resident_cost(uint64_t h);
OKAY_C uint64_t okay_stream_grid_frame(uint64_t h);
OKAY_C int32_t okay_stream_grid_failure_count(uint64_t h, CellCoord c);

OKAY_C bool okay_lod_valid(const float* t, uint64_t n, GroupParams p);
OKAY_C float okay_lod_fov_height_px(LodView v);
OKAY_C float okay_lod_screen_height_for(float size, float distance, float fov);
OKAY_C float okay_lod_distance_for(float size, float h, float fov);
OKAY_C float okay_lod_group_screen_height(const float* t, uint64_t n, GroupParams p, float distance, LodView v, float bias);
OKAY_C LodSelection okay_lod_select_by_height(const float* t, uint64_t n, GroupParams p, float h, int32_t prev,
                                              float cullHeight);
OKAY_C LodSelection okay_lod_select(const float* t, uint64_t n, GroupParams p, float distance, LodView v, float bias,
                                    int32_t prev);
OKAY_C float okay_lod_switch_distance(const float* t, uint64_t n, GroupParams p, int32_t level, LodView v, float bias);
OKAY_C LodSelection okay_lod_select_by_distance(const float* d, uint64_t n, float cullDistance, float hysteresis,
                                                float distance, int32_t prev);

OKAY_C int32_t okay_mip_full_mip_count(int32_t w, int32_t h);
OKAY_C float okay_mip_chain_bytes(int32_t w, int32_t h, float bpp, int32_t from, int32_t count);
OKAY_C int32_t okay_mip_desired_mip(MipTexture t, MipOptions opt);
OKAY_C void okay_mip_plan(const MipTexture* t, uint64_t n, MipOptions opt, MipChoice* out, uint64_t room, PlanTotals* totals);
}

namespace {

InputRandom rnd(0x5EED57AE4A11ULL);


bool SameCell(const CellCoord& a, const CellCoord& b, const char* what, int i) {
    if (a == b) return true;
    static int shown = 0;
    if (shown++ < 10)
        std::printf("  %s #%d: C++ (%d,%d,%d), OkayScript (%d,%d,%d)\n", what, i, a.x, a.y, a.z, b.x, b.y, b.z);
    return false;
}
bool SameInt(long long a, long long b, const char* what, int i) { return SameIntShown(a, b, what, i); }
bool SameCells(const std::vector<CellCoord>& a, const CellCoord* b, uint64_t nb, const char* what, int i) {
    if (!SameInt((long long)a.size(), (long long)nb, what, i)) return false;
    bool ok = true;
    for (size_t k = 0; k < a.size(); ++k) ok = SameCell(a[k], b[k], what, i) && ok;
    return ok;
}

// ---------------------------------------------------------------- the cell grid

StreamingConfig RandomConfig() {
    StreamingConfig c;
    const uint32_t kind = rnd.Below(10);
    c.cellSize = kind == 0 ? rnd.Range(0.0f, 0.002f) : (kind == 1 ? float(rnd.Between(1, 4) * 16) : rnd.Range(0.5f, 64.0f));
    c.plane = GridPlane(rnd.Below(3));
    c.loadRadius = rnd.OneIn(12) ? rnd.Range(-5.0f, 0.0f) : c.cellSize * rnd.Range(0.0f, 4.0f);
    c.unloadRadius = rnd.OneIn(8) ? c.loadRadius * rnd.Range(0.0f, 1.0f) : c.loadRadius + c.cellSize * rnd.Range(0.0f, 2.0f);
    if (rnd.OneIn(10)) c.unloadRadius = c.loadRadius;
    c.maxLoadsPerFrame = rnd.Between(-1, 6);
    c.maxLoadCostPerFrame = rnd.OneIn(2) ? 0.0f : rnd.Range(0.5f, 6.0f);
    c.maxInFlight = rnd.Between(-1, 8);
    c.maxUnloadsPerFrame = rnd.Between(-1, 5);
    c.memoryBudget = rnd.OneIn(2) ? 0.0f : rnd.Range(0.5f, 30.0f);
    c.viewDirectionWeight = rnd.OneIn(5) ? 0.0f : (rnd.OneIn(10) ? rnd.Range(-1.0f, 0.0f) : rnd.Range(0.0f, 2.0f));
    c.retryDelayFrames = rnd.Between(-2, 8);
    c.ringDistance = rnd.OneIn(3);
    return c;
}

Vec3 RandomPoint(const StreamingConfig& c, float span) {
    Vec3 p{rnd.Range(-span, span), rnd.Range(-span, span), rnd.Range(-span, span)};
    if (rnd.OneIn(5)) {   // right on a cell edge
        const float s = c.cellSize < 1e-3f ? 1e-3f : c.cellSize;
        p.x = float(rnd.Between(-20, 20)) * s;
        if (rnd.OneIn(2)) p.z = float(rnd.Between(-20, 20)) * s;
        if (rnd.OneIn(2)) p.y = float(rnd.Between(-20, 20)) * s;
    }
    return p;
}
Vec3 RandomDir() {
    switch (rnd.Below(6)) {
    case 0: return {0, 0, 0};
    case 1: return {0, rnd.Range(-1, 1), 0};   // straight up or down
    case 2: return {1e-7f, 0, 0};          // too short to count
    default: return {rnd.Range(-1, 1), rnd.Range(-1, 1), rnd.Range(-1, 1)};
    }
}

int pureBad = 0;
int pureCount = 0;

void ComparePure() {
    for (int g = 0; g < 2000; ++g) {
        const StreamingConfig cfg = RandomConfig();
        StreamingGrid a(cfg);
        const uint64_t h = okay_stream_grid_create(cfg, 0, nullptr, 0);
        const float span = (cfg.cellSize < 1e-3f ? 1e-3f : cfg.cellSize) * 12.0f;
        for (int q = 0; q < 100; ++q, ++pureCount) {
            const Vec3 p = RandomPoint(cfg, span), d = RandomDir();
            CellCoord c = a.CellOf(p);
            c.x += rnd.Between(-5, 5);
            c.y += rnd.Between(-5, 5);
            c.z += rnd.Between(-5, 5);
            bool ok = SameCell(a.CellOf(p), okay_stream_grid_cell_of(h, p), "CellOf", pureCount);
            ok = SameBits(a.DistanceToCell(p, c), okay_stream_grid_distance_to_cell(h, p, c), "DistanceToCell", pureCount) && ok;
            ok = SameBits(a.Reach(p, c), okay_stream_grid_reach(h, p, c), "Reach", pureCount) && ok;
            ok = SameBits(a.Priority(p, d, c), okay_stream_grid_priority(h, p, d, c), "Priority", pureCount) && ok;
            if (!ok) ++pureBad;
        }
        okay_stream_grid_destroy(h);
    }
}

// The hooks: one log per side, answers from a hash of the call and the test's frame number.
struct HookCall {
    int kind, x, y, z;
    std::string asset;
    bool operator==(const HookCall& o) const {
        return kind == o.kind && x == o.x && y == o.y && z == o.z && asset == o.asset;
    }
};
struct HookLog {
    std::vector<HookCall> calls;
    uint64_t tick = 0;      // set by the test before each update
    uint32_t refuse = 0;    // 1 in `refuse` loads refused (0: never)
    uint32_t keep = 0;      // 1 in `keep` keepLoaded asks answered yes (0: never)
};
// The answer's number: compare_util's xorshift64* started from the call (x, y, z, which hook) and the frame.
uint64_t CallNumber(int kind, int x, int y, int z, uint64_t tick) {
    InputRandom r((uint64_t(uint32_t(x)) << 32 | uint32_t(y)) ^ (uint64_t(uint32_t(z)) << 20) ^ (tick << 3) ^ uint64_t(kind) ^ 1);
    r.Next();
    return r.Next();
}
bool Answer(HookLog& log, int kind, int x, int y, int z, const std::string& asset) {
    log.calls.push_back({kind, x, y, z, asset});
    const uint64_t k = CallNumber(kind, x, y, z, log.tick);
    if (kind == 0) return log.refuse == 0 || k % log.refuse != 0;
    if (kind == 3) return log.keep != 0 && k % log.keep == 0;
    return false;
}
OKAY_C bool OkayHook(int32_t kind, int32_t x, int32_t y, int32_t z, const unsigned char* asset, uint64_t len,
                     uint64_t user) {
    return Answer(*reinterpret_cast<HookLog*>(user), kind, x, y, z,
                  std::string(reinterpret_cast<const char*>(asset), size_t(len)));
}
StreamingHooks CppHooks(HookLog& log, uint32_t present) {
    StreamingHooks hk;
    if (present & 1)
        hk.requestLoad = [&log](const CellCoord& c, const std::string& s) { return Answer(log, 0, c.x, c.y, c.z, s); };
    if (present & 2)
        hk.requestUnload = [&log](const CellCoord& c, const std::string& s) { Answer(log, 1, c.x, c.y, c.z, s); };
    if (present & 4)
        hk.cancelLoad = [&log](const CellCoord& c, const std::string& s) { Answer(log, 2, c.x, c.y, c.z, s); };
    if (present & 8)
        hk.keepLoaded = [&log](const CellCoord& c, const std::string& s) { return Answer(log, 3, c.x, c.y, c.z, s); };
    return hk;
}

struct WorldStats {
    int worlds = 0, frames = 0, bad = 0;
    long long loads = 0, unloads = 0, cancels = 0, evictions = 0, deferredBudget = 0, deferredLimit = 0, hookCalls = 0;
    long long notified = 0, failed = 0;
};

CellCoord RandomCellNear(const StreamingGrid& g, const Vec3& p, int spread) {
    CellCoord c = g.CellOf(p);
    c.x += rnd.Between(-spread, spread);
    c.y += rnd.Between(-spread, spread);
    c.z += rnd.Between(-spread, spread);
    return c;
}

bool RunWorld(int w, WorldStats& st) {
    StreamingConfig cfg = RandomConfig();
    if (cfg.cellSize < 0.5f) cfg.cellSize = 0.5f + float(w % 7);   // worlds of usable cells
    HookLog la, lb;
    la.refuse = lb.refuse = rnd.OneIn(3) ? 0 : rnd.Between(2, 9);
    la.keep = lb.keep = rnd.OneIn(3) ? 0 : rnd.Between(2, 9);
    const uint32_t present = rnd.OneIn(6) ? 15u : rnd.Below(16);
    StreamingGrid a(cfg);
    a.SetHooks(CppHooks(la, present));
    const uint64_t h = okay_stream_grid_create(cfg, present, OkayHook, uint64_t(reinterpret_cast<uintptr_t>(&lb)));
    bool ok = true;
    int bad = 0;
    auto check = [&](bool same) {
        if (!same) {
            ok = false;
            ++bad;
        }
    };

    // The world's cells: a box (named cell_x_y_z), some single cells with their own names and costs, a repeat.
    const int ext = rnd.Between(2, 12), ey = cfg.plane == GridPlane::XZ ? rnd.Between(0, 2) : rnd.Between(0, 4);
    const CellCoord lo{-ext, -ey, -ext}, hi{ext + rnd.Between(0, 6), ey, ext + rnd.Between(0, 6)};
    const float rangeCost = rnd.OneIn(3) ? rnd.Range(0.0f, 3.0f) : 1.0f;
    check(SameInt(a.RegisterRange(lo, hi, rangeCost), okay_stream_grid_register_range(h, lo, hi, rangeCost), "RegisterRange", w));
    const int singles = rnd.Between(0, 40);
    for (int i = 0; i < singles; ++i) {
        const CellCoord c{rnd.Between(-ext - 8, ext + 8), rnd.Between(-4, 4), rnd.Between(-ext - 8, ext + 8)};
        const std::string name = rnd.OneIn(4) ? std::string() : "single_" + std::to_string(i) + "_w" + std::to_string(w);
        const float cost = rnd.OneIn(8) ? rnd.Range(-2.0f, 0.0f) : rnd.Range(0.0f, 4.0f);
        check(SameInt(a.RegisterCell(c, name, cost), okay_stream_grid_register(h, c, name.data(), name.size(), cost), "RegisterCell", w));
    }
    check(SameInt(a.RegisteredCount(), okay_stream_grid_registered_count(h), "RegisteredCount", w));

    Vec3 pos{rnd.Range(-10, 10) * cfg.cellSize, rnd.Range(-2, 2) * cfg.cellSize, rnd.Range(-10, 10) * cfg.cellSize};
    std::vector<CellCoord> ol(4096), ou(4096), oc(4096);
    const int frames = 200;
    for (int f = 0; f < frames; ++f) {
        // Move: walk, run, jump, or stand on an edge.
        const uint32_t move = rnd.Below(20);
        if (move == 0) pos = Vec3{rnd.Range(-14, 14) * cfg.cellSize, rnd.Range(-4, 4) * cfg.cellSize, rnd.Range(-14, 14) * cfg.cellSize};
        else if (move == 1) pos.x = std::floor(pos.x / cfg.cellSize) * cfg.cellSize;
        else if (move < 12) pos = pos + Vec3{rnd.Range(-0.3f, 0.3f), rnd.Range(-0.1f, 0.1f), rnd.Range(-0.3f, 0.3f)} * cfg.cellSize;
        else pos = pos + Vec3{rnd.Range(-1.5f, 1.5f), rnd.Range(-0.5f, 0.5f), rnd.Range(-1.5f, 1.5f)} * cfg.cellSize;
        const Vec3 dir = RandomDir();
        Vec3 look{0, 0, 0};
        if (rnd.OneIn(3)) look = Vec3{rnd.Range(-3, 3), rnd.Range(-1, 1), rnd.Range(-3, 3)} * cfg.cellSize;
        if (rnd.OneIn(40)) look = Vec3{0, 0, 1e-6f};   // a tiny look-ahead still takes the full-scan path
        la.tick = lb.tick = uint64_t(w) * 1000 + uint64_t(f);
        la.calls.clear();
        lb.calls.clear();

        const StreamingFrame fa = a.Update(pos, dir, look);
        FrameCounts fb{};
        okay_stream_grid_update(h, pos, dir, look, &fb, ol.data(), ol.size(), ou.data(), ou.size(), oc.data(), oc.size());
        const int id = w * 1000 + f;
        check(SameCells(fa.loadRequested, ol.data(), uint64_t(fb.loadRequested), "loadRequested", id));
        check(SameCells(fa.unloadRequested, ou.data(), uint64_t(fb.unloadRequested), "unloadRequested", id));
        check(SameCells(fa.loadCancelled, oc.data(), uint64_t(fb.loadCancelled), "loadCancelled", id));
        check(SameInt(fa.wanted, fb.wanted, "wanted", id));
        check(SameInt(fa.loaded, fb.loaded, "loaded", id));
        check(SameInt(fa.loading, fb.loading, "loading", id));
        check(SameInt(fa.deferredByBudget, fb.deferredByBudget, "deferredByBudget", id));
        check(SameInt(fa.deferredByLimit, fb.deferredByLimit, "deferredByLimit", id));
        check(SameInt(fa.evictedForBudget, fb.evictedForBudget, "evictedForBudget", id));
        check(SameInt((long long)la.calls.size(), (long long)lb.calls.size(), "hook calls", id));
        if (la.calls.size() == lb.calls.size())
            for (size_t k = 0; k < la.calls.size(); ++k)
                if (!(la.calls[k] == lb.calls[k])) {
                    check(SameInt(k, -1, "hook call differs at", id));
                    break;
                }
        st.loads += (long long)fa.loadRequested.size();
        st.unloads += (long long)fa.unloadRequested.size();
        st.cancels += (long long)fa.loadCancelled.size();
        st.evictions += fa.evictedForBudget;
        st.deferredBudget += fa.deferredByBudget;
        st.deferredLimit += fa.deferredByLimit;
        st.hookCalls += (long long)la.calls.size();

        // After the update: the lists, the cost, the frame number.
        const std::vector<CellCoord> loaded = a.LoadedCells(), loading = a.LoadingCells();
        check(SameCells(loaded, ol.data(), okay_stream_grid_loaded_cells(h, ol.data(), ol.size()), "LoadedCells", id));
        check(SameCells(loading, ol.data(), okay_stream_grid_loading_cells(h, ol.data(), ol.size()), "LoadingCells", id));
        check(SameBits(a.ResidentCost(), okay_stream_grid_resident_cost(h), "ResidentCost", id));
        check(SameInt((long long)a.Frame(), (long long)okay_stream_grid_frame(h), "Frame", id));

        // The loader: finish, fail or keep loading each cell; now and then a notice for a cell that is not loading.
        la.calls.clear();
        lb.calls.clear();
        for (const CellCoord& c : loading) {
            const uint32_t r = rnd.Below(6);
            if (r < 3) {
                check(SameInt(a.NotifyLoaded(c), okay_stream_grid_notify_loaded(h, c), "NotifyLoaded", id));
                ++st.notified;
            } else if (r == 3) {
                a.NotifyLoadFailed(c);
                okay_stream_grid_notify_failed(h, c);
                ++st.failed;
            }
        }
        if (rnd.OneIn(4)) {
            const CellCoord c = RandomCellNear(a, pos, 4);
            check(SameInt(a.NotifyLoaded(c), okay_stream_grid_notify_loaded(h, c), "NotifyLoaded (not loading)", id));
            a.NotifyLoadFailed(c);
            okay_stream_grid_notify_failed(h, c);
        }
        // The world changes now and then: a cell removed (hooks called), a cell added, the settings changed.
        if (rnd.OneIn(10)) {
            const CellCoord c = rnd.OneIn(2) && !loaded.empty() ? loaded[rnd.Below(uint32_t(loaded.size()))] : RandomCellNear(a, pos, 3);
            check(SameInt(a.UnregisterCell(c), okay_stream_grid_unregister(h, c), "UnregisterCell", id));
        }
        if (rnd.OneIn(10)) {
            const CellCoord c = RandomCellNear(a, pos, 6);
            const std::string name = "late_" + std::to_string(f);
            const float cost = rnd.Range(0.0f, 3.0f);
            check(SameInt(a.RegisterCell(c, name, cost), okay_stream_grid_register(h, c, name.data(), name.size(), cost), "RegisterCell late", id));
        }
        if (rnd.OneIn(40)) {
            StreamingConfig nc = RandomConfig();
            nc.cellSize = cfg.cellSize;
            nc.plane = cfg.plane;   // the stored cells were folded for this plane
            a.SetConfig(nc);
            okay_stream_grid_set_config(h, nc);
        }
        check(SameInt((long long)la.calls.size(), (long long)lb.calls.size(), "hook calls between frames", id));
        if (la.calls.size() == lb.calls.size())
            for (size_t k = 0; k < la.calls.size(); ++k)
                if (!(la.calls[k] == lb.calls[k])) {
                    check(SameInt(k, -1, "hook call between frames differs at", id));
                    break;
                }
        // States and failure counts of cells around the viewer.
        for (int q = 0; q < 6; ++q) {
            const CellCoord c = RandomCellNear(a, pos, 5);
            check(SameInt(int(a.State(c)), okay_stream_grid_state(h, c), "State", id));
            check(SameInt(a.FailureCount(c), okay_stream_grid_failure_count(h, c), "FailureCount", id));
            check(SameInt(a.IsRegistered(c), okay_stream_grid_is_registered(h, c), "IsRegistered", id));
        }
        ++st.frames;
        if (bad > 20) break;   // one broken world is enough to show
    }
    okay_stream_grid_destroy(h);
    ++st.worlds;
    if (!ok) ++st.bad;
    return ok;
}

// ---------------------------------------------------------------- LOD

int tanEdges = 0;    // answers where the C library's tanf decided, checked against the correctly rounded tangent
int log2Edges = 0;   // the same for log2f

// f() run once with the correctly rounded tangent and logarithm.
template <class F>
auto Rounded(F f) {
    g_roundedLibm = true;
    auto r = f();
    g_roundedLibm = false;
    return r;
}

struct LodGroupCase {
    std::vector<float> thr;
    GroupParams p;
    LodGroup g;
    LodView v;
};

LodGroupCase RandomLod() {
    LodGroupCase c;
    const int n = rnd.Between(0, 5);
    float t = rnd.OneIn(6) ? rnd.Range(0.5f, 1.5f) : rnd.Range(0.3f, 1.0f);
    for (int i = 0; i < n; ++i) {
        if (rnd.OneIn(8)) t = rnd.Range(-0.2f, 1.2f);          // out of order or out of range: an invalid group
        else t *= rnd.Range(0.2f, 0.9f);
        c.thr.push_back(rnd.OneIn(12) ? 0.0f : t);
    }
    c.p.size = rnd.OneIn(10) ? rnd.Range(-1.0f, 0.0f) : rnd.Range(0.01f, 50.0f);
    c.p.cullScreenHeight = rnd.OneIn(3) ? 0.0f : (rnd.OneIn(10) ? rnd.Range(-0.1f, 0.0f) : rnd.Range(0.0f, 0.1f));
    c.p.minPixelHeight = rnd.OneIn(2) ? 0.0f : rnd.Range(0.0f, 40.0f);
    c.p.fadeMode = int32_t(rnd.Below(2));
    c.p.fadeWidth = rnd.OneIn(6) ? rnd.Range(-0.5f, 0.0f) : rnd.Range(0.0f, 0.6f);
    c.p.hysteresis = rnd.OneIn(6) ? (rnd.OneIn(2) ? rnd.Range(-0.5f, 0.0f) : rnd.Range(0.9f, 1.5f)) : rnd.Range(0.0f, 0.3f);
    for (int i = 0; i < n; ++i) {
        LodLevel l;
        l.screenHeight = c.thr[size_t(i)];
        l.meshIndex = i;
        c.g.levels.push_back(l);
    }
    c.g.size = c.p.size;
    c.g.cullScreenHeight = c.p.cullScreenHeight;
    c.g.minPixelHeight = c.p.minPixelHeight;
    c.g.fadeMode = c.p.fadeMode ? LodFadeMode::CrossFade : LodFadeMode::None;
    c.g.fadeWidth = c.p.fadeWidth;
    c.g.hysteresis = c.p.hysteresis;
    switch (rnd.Below(8)) {
    case 0: c.v.fovYDeg = 0.0f; break;
    case 1: c.v.fovYDeg = float(rnd.Between(-1, 4) * 90); break;
    case 2: c.v.fovYDeg = rnd.Range(-10.0f, 0.01f); break;
    default: c.v.fovYDeg = rnd.Range(20.0f, 120.0f); break;
    }
    c.v.viewportHeightPx = rnd.OneIn(10) ? (rnd.OneIn(2) ? 0.0f : -100.0f) : rnd.Range(100.0f, 2200.0f);
    return c;
}
float RandomDistance() {
    switch (rnd.Below(10)) {
    case 0: return 0.0f;
    case 1: return rnd.Range(-5.0f, 0.0f);
    case 2: return rnd.Range(0.0f, 1e-5f);
    case 3: return rnd.Range(1000.0f, 1e6f);
    default: return rnd.Range(0.0f, 300.0f);
    }
}
float RandomBias() { return rnd.OneIn(8) ? rnd.Range(-1.0f, 0.0f) : (rnd.OneIn(3) ? 1.0f : rnd.Range(0.2f, 3.0f)); }

bool SameSel(const LodSelection& a, const LodSelection& b, const char* what, int i) {
    bool ok = SameInt(a.level, b.level, what, i);
    ok = SameInt(a.state, b.state, what, i) && ok;
    ok = SameInt(a.culled, b.culled, what, i) && ok;
    ok = SameInt(a.fadeTo, b.fadeTo, what, i) && ok;
    ok = SameBits(a.fade, b.fade, what, i) && ok;
    return SameBits(a.screenHeight, b.screenHeight, what, i) && ok;
}

bool SameSelQuiet(const LodSelection& x, const LodSelection& y) {
    return x.level == y.level && x.state == y.state && x.culled == y.culled && x.fadeTo == y.fadeTo &&
           Bits(x.fade) == Bits(y.fade) && Bits(x.screenHeight) == Bits(y.screenHeight);
}
// A result through a tangent: the C++ answer f() must equal OkayScript's `b`, or else the C++ answer with the correctly
// rounded tangent must (an edge of the C library's tanf, counted apart).
template <class F>
bool TanFloat(F f, float b, const char* what, int i) {
    const float a = f();
    if (Bits(a) == Bits(b)) return true;
    const float r = Rounded(f);
    if (Bits(r) == Bits(b)) {
        ++tanEdges;
        return true;
    }
    return SameBits(a, b, what, i);
}
template <class F>
bool TanSel(F f, const LodSelection& b, const char* what, int i, LodSelection* used = nullptr) {
    const LodSelection a = f();
    if (used) *used = a;
    if (SameSelQuiet(a, b)) return true;
    const LodSelection r = Rounded(f);
    if (used) *used = r;
    if (SameSelQuiet(r, b)) {
        ++tanEdges;
        return true;
    }
    return SameSel(a, b, what, i);
}

void CompareLod(int& cases, int& bad, int& walks, int& walkBad, int& byDistance, int& byDistanceBad) {
    for (int i = 0; i < 40000; ++i) {
        const LodGroupCase c = RandomLod();
        const float* t = c.thr.data();
        const uint64_t n = c.thr.size();
        bool ok = SameInt(c.g.Valid(), okay_lod_valid(t, n, c.p), "Valid", i);
        ok = TanFloat([&] { return c.v.FovHeightPx(); }, okay_lod_fov_height_px(c.v), "FovHeightPx", i) && ok;
        for (int k = 0; k < 4; ++k) {
            const float d = RandomDistance(), bias = RandomBias();
            const int prev = rnd.Between(-2, int(n) + 2);
            ok = TanFloat([&] { return LodGroupScreenHeight(c.g, d, c.v, bias); },
                          okay_lod_group_screen_height(t, n, c.p, d, c.v, bias), "LodGroupScreenHeight", i) && ok;
            const float sz = rnd.Range(0.0f, 30.0f), sh = rnd.OneIn(8) ? 0.0f : rnd.Range(0.0f, 1.2f);
            ok = TanFloat([&] { return LodScreenHeightFor(sz, d, c.v.fovYDeg); },
                          okay_lod_screen_height_for(sz, d, c.v.fovYDeg), "LodScreenHeightFor", i) && ok;
            ok = TanFloat([&] { return LodDistanceFor(sz, sh, c.v.fovYDeg); }, okay_lod_distance_for(sz, sh, c.v.fovYDeg),
                          "LodDistanceFor", i) && ok;
            ok = TanSel([&] { return SelectLod(c.g, d, c.v, bias, prev); }, okay_lod_select(t, n, c.p, d, c.v, bias, prev),
                        "SelectLod", i) && ok;
            // By height: no tangent, so exact.
            const float hgt = rnd.OneIn(10) ? rnd.Range(-0.5f, 0.0f) : rnd.Range(0.0f, 1.2f);
            const float cullH = rnd.OneIn(2) ? -1.0f : rnd.Range(-0.05f, 0.2f);
            ok = SameSel(SelectLodByHeight(c.g, hgt, prev, cullH), okay_lod_select_by_height(t, n, c.p, hgt, prev, cullH),
                         "SelectLodByHeight", i) && ok;
            const int level = rnd.Between(-1, int(n));
            ok = TanFloat([&] { return LodSwitchDistance(c.g, level, c.v, bias); },
                          okay_lod_switch_distance(t, n, c.p, level, c.v, bias), "LodSwitchDistance", i) && ok;
        }
        ++cases;
        if (!ok) ++bad;
    }
    // Walks: an object approaching and leaving, each side feeding its own state back.
    for (int i = 0; i < 2000; ++i) {
        const LodGroupCase c = RandomLod();
        const float* t = c.thr.data();
        const uint64_t n = c.thr.size();
        int sa = -1, sb = -1;
        float d = rnd.Range(0.0f, 200.0f);
        const float step = rnd.Range(0.1f, 8.0f);
        bool ok = true;
        for (int f = 0; f < 200; ++f) {
            d += (f < 100 ? -step : step) * rnd.Range(0.0f, 1.0f);
            const LodSelection b = okay_lod_select(t, n, c.p, d, c.v, 1.0f, sb);
            LodSelection a;
            if (!TanSel([&] { return SelectLod(c.g, d, c.v, 1.0f, sa); }, b, "SelectLod walk", i, &a)) {
                ok = false;
                break;
            }
            sa = a.state;   // where the C library's tanf decided, the C++ walk goes on from the rounded answer
            sb = b.state;
        }
        ++walks;
        if (!ok) ++walkBad;
    }
    // Distance mode.
    for (int i = 0; i < 60000; ++i) {
        std::vector<float> sd;
        const int n = rnd.Between(0, 6);
        float v = rnd.Range(0.0f, 20.0f);
        for (int k = 0; k < n; ++k) {
            if (rnd.OneIn(6)) v = rnd.Range(-5.0f, 40.0f);   // not rising, or below the 0.05 floor
            else v += rnd.Range(0.0f, 40.0f);
            sd.push_back(rnd.OneIn(15) ? 0.0f : v);
        }
        const float cull = rnd.OneIn(3) ? 0.0f : (rnd.OneIn(8) ? rnd.Range(0.0f, 0.1f) : rnd.Range(0.0f, 200.0f));
        const float hy = rnd.OneIn(6) ? rnd.Range(-0.5f, 1.5f) : rnd.Range(0.0f, 0.3f);
        const float d = rnd.OneIn(10) ? rnd.Range(-3.0f, 1e-4f) : rnd.Range(0.0f, 300.0f);
        const int prev = rnd.Between(-2, n + 2);
        const bool ok = SameSel(SelectLodByDistance(sd, cull, hy, d, prev),
                                okay_lod_select_by_distance(sd.data(), sd.size(), cull, hy, d, prev), "SelectLodByDistance", i);
        ++byDistance;
        if (!ok) ++byDistanceBad;
    }
}

// ---------------------------------------------------------------- mips

bool SamePlan(const MipPlan& a, const std::vector<MipChoice>& out, const PlanTotals& tb) {
    bool same = Bits(a.totalBytes) == Bits(tb.totalBytes) && Bits(a.desiredBytes) == Bits(tb.desiredBytes) &&
                Bits(a.fullBytes) == Bits(tb.fullBytes) && Bits(a.budgetBytes) == Bits(tb.budgetBytes) &&
                a.demotions == tb.demotions && a.overBudget == tb.overBudget;
    for (size_t k = 0; k < a.choices.size(); ++k) {
        const MipChoice& x = a.choices[k];
        const MipChoice& y = out[k];
        same = same && x.id == y.id && x.desiredMip == y.desiredMip && x.mip == y.mip && x.width == y.width &&
               x.height == y.height && Bits(x.bytes) == Bits(y.bytes) && Bits(x.fullBytes) == Bits(y.fullBytes) &&
               x.demotedForBudget == y.demotedForBudget;
    }
    return same;
}

MipTexture RandomTexture(int id) {
    MipTexture t;
    t.id = id;
    auto dim = [] {
        switch (rnd.Below(6)) {
        case 0: return 1 << rnd.Between(0, 13);
        case 1: return rnd.Between(0, 3);
        default: return rnd.Between(1, 4096);
        }
    };
    t.width = dim();
    t.height = rnd.OneIn(3) ? t.width : dim();
    t.mipCount = rnd.OneIn(2) ? 0 : rnd.Between(-1, 15);
    const float bpps[] = {0.5f, 1.0f, 4.0f, 8.0f, 16.0f};
    t.bytesPerPixel = rnd.OneIn(6) ? rnd.Range(0.0f, 6.0f) : bpps[rnd.Below(5)];
    switch (rnd.Below(6)) {
    case 0: t.screenPixels = 0.0f; break;
    case 1: t.screenPixels = rnd.Range(-10.0f, 0.0f); break;
    case 2: t.screenPixels = float(1 << rnd.Between(0, 12)); break;   // exact powers of two: log2 lands on whole numbers
    default: t.screenPixels = rnd.Range(0.01f, 3000.0f); break;
    }
    t.uvScale = rnd.OneIn(8) ? rnd.Range(-1.0f, 0.0f) : (rnd.OneIn(2) ? 1.0f : rnd.Range(0.1f, 8.0f));
    t.importance = rnd.OneIn(8) ? rnd.Range(-1.0f, 0.0f) : rnd.Range(0.0f, 5.0f);
    t.previousMip = rnd.OneIn(2) ? -1 : rnd.Between(-1, 14);
    t.pinned = rnd.OneIn(12);
    return t;
}
MipOptions RandomOptions() {
    MipOptions o;
    o.budgetBytes = 0.0f;
    o.mipBias = rnd.OneIn(3) ? 0.0f : rnd.Range(-2.0f, 2.0f);
    o.minDimension = rnd.OneIn(4) ? rnd.Between(-2, 1) : 1 << rnd.Between(0, 7);
    o.hysteresis = rnd.OneIn(6) ? rnd.Range(-0.5f, 0.0f) : rnd.Range(0.0f, 1.0f);
    return o;
}

void CompareMips(int& singles, int& singleBad, int& plans, int& planBad, long long& demotions, int& overBudget) {
    for (int i = 0; i < 100000; ++i, ++singles) {
        const MipTexture t = RandomTexture(i);
        const MipOptions o = RandomOptions();
        bool ok = SameInt(FullMipCount(t.width, t.height), okay_mip_full_mip_count(t.width, t.height), "FullMipCount", i);
        const int from = rnd.Between(-2, 16), count = rnd.Between(0, 16);
        ok = SameBits(MipChainBytes(t.width, t.height, t.bytesPerPixel, from, count),
                      okay_mip_chain_bytes(t.width, t.height, t.bytesPerPixel, from, count), "MipChainBytes", i) && ok;
        const int a = DesiredMip(t, o), b = okay_mip_desired_mip(t, o);
        if (a != b && Rounded([&] { return DesiredMip(t, o); }) == b) ++log2Edges;
        else ok = SameInt(a, b, "DesiredMip", i) && ok;
        if (!ok) ++singleBad;
    }
    std::vector<MipChoice> out(64);
    for (int i = 0; i < 20000; ++i, ++plans) {
        const int n = rnd.OneIn(20) ? 0 : rnd.Between(1, 48);
        std::vector<MipTexture> tex;
        for (int k = 0; k < n; ++k) tex.push_back(RandomTexture(k * 3 + 1));
        if (n > 1 && rnd.OneIn(4)) {   // copies of a few textures: equal scores, so the smaller index must go first
            const int m = rnd.Between(1, std::min(n - 1, 4));
            for (int k = m; k < n; ++k) {
                const int id = tex[size_t(k)].id;
                tex[size_t(k)] = tex[size_t(k % m)];
                tex[size_t(k)].id = id;
            }
        }
        MipOptions o = RandomOptions();
        const MipPlan free = PlanMips(tex, o);
        // Budgets: none, roomy, tight, impossible.
        switch (rnd.Below(5)) {
        case 0: o.budgetBytes = 0.0f; break;
        case 1: o.budgetBytes = free.desiredBytes * rnd.Range(1.0f, 1.5f); break;
        case 2: o.budgetBytes = free.desiredBytes * rnd.Range(0.001f, 0.05f); break;
        default: o.budgetBytes = free.desiredBytes * rnd.Range(0.05f, 1.0f); break;
        }
        const MipPlan a = PlanMips(tex, o);
        PlanTotals tb{};
        okay_mip_plan(tex.data(), tex.size(), o, out.data(), out.size(), &tb);
        bool same = SamePlan(a, out, tb);
        const bool edge = !same && SamePlan(Rounded([&] { return PlanMips(tex, o); }), out, tb);
        demotions += tb.demotions;   // OkayScript's counts: the C++ ones can depend on the C library's log2f
        overBudget += tb.overBudget ? 1 : 0;
        if (!same && edge) {
            ++log2Edges;
        } else if (!same) {
            ++planBad;
            static int shown = 0;
            if (shown++ < 10)
                std::printf("  PlanMips #%d: C++ total %.9g demotions %d, OkayScript total %.9g demotions %d\n", i,
                            a.totalBytes, a.demotions, tb.totalBytes, tb.demotions);
        }
    }
}

}  // namespace

int main() {
    ComparePure();
    ReportCount("grid CellOf, DistanceToCell, Reach, Priority", pureCount, pureBad);

    WorldStats st;
    for (int w = 0; w < 400; ++w) RunWorld(w, st);
    std::printf("grid worlds: %d worlds, %d frames, %lld hook calls, %lld loads, %lld unloads (%lld to make room), "
                "%lld cancels, %lld held back by the budget, %lld by the limits, %lld loads finished, %lld failed\n",
                st.worlds, st.frames, st.hookCalls, st.loads, st.unloads, st.evictions, st.cancels, st.deferredBudget,
                st.deferredLimit, st.notified, st.failed);
    ReportCount("grid worlds", st.worlds, st.bad);

    int cases = 0, bad = 0, walks = 0, walkBad = 0, byDist = 0, byDistBad = 0;
    CompareLod(cases, bad, walks, walkBad, byDist, byDistBad);
    ReportCount("lod groups (Valid, FovHeightPx, screen heights, SelectLod, SelectLodByHeight, LodSwitchDistance)", cases, bad);
    ReportCount("lod walks", walks, walkBad);
    ReportCount("lod by distance", byDist, byDistBad);

    int singles = 0, singleBad = 0, plans = 0, planBad = 0, over = 0;
    long long demotions = 0;
    CompareMips(singles, singleBad, plans, planBad, demotions, over);
    ReportCount("mip FullMipCount, MipChainBytes, DesiredMip", singles, singleBad);
    std::printf("mip plans: %lld demotions, %d still over budget\n", demotions, over);
    ReportCount("mip plans", plans, planBad);

    if (TimingWanted()) {
        std::fprintf(stderr, "lod: %d answers differ from the C library's tanf in its last bit only\n", tanEdges);
        std::fprintf(stderr, "mip: %d answers differ from the C library's log2f in its last bit only\n", log2Edges);
        // One world of 64 x 64 cells, a viewer walking a circle: both sides' updates.
        StreamingConfig cfg;
        cfg.loadRadius = 160.0f;
        cfg.unloadRadius = 200.0f;
        cfg.maxLoadsPerFrame = 8;
        cfg.maxInFlight = 0;
        cfg.memoryBudget = 60.0f;
        const int kFrames = 2000;
        auto runCpp = [&] {
            StreamingGrid g(cfg);
            g.RegisterRange({-32, 0, -32}, {31, 0, 31});
            for (int f = 0; f < kFrames; ++f) {
                const float a = float(f) * 0.01f;
                g.Update(Vec3{std::cos(a) * 600.0f, 0, std::sin(a) * 600.0f}, Vec3{-std::sin(a), 0, std::cos(a)});
                for (const CellCoord& c : g.LoadingCells()) g.NotifyLoaded(c);
            }
        };
        std::vector<CellCoord> l1(4096), l2(4096), l3(4096);
        auto runOkay = [&] {
            const uint64_t h = okay_stream_grid_create(cfg, 0, nullptr, 0);
            okay_stream_grid_register_range(h, {-32, 0, -32}, {31, 0, 31}, 1.0f);
            for (int f = 0; f < kFrames; ++f) {
                const float a = float(f) * 0.01f;
                FrameCounts fc{};
                okay_stream_grid_update(h, Vec3{std::cos(a) * 600.0f, 0, std::sin(a) * 600.0f},
                                        Vec3{-std::sin(a), 0, std::cos(a)}, Vec3{0, 0, 0}, &fc, l1.data(), l1.size(),
                                        l2.data(), l2.size(), l3.data(), l3.size());
                const uint64_t n = okay_stream_grid_loading_cells(h, l1.data(), l1.size());
                for (uint64_t k = 0; k < n; ++k) okay_stream_grid_notify_loaded(h, l1[k]);
            }
            okay_stream_grid_destroy(h);
        };
        TimingLine("grid update", BestSeconds(runCpp), BestSeconds(runOkay), double(kFrames), "frame");
        std::vector<MipTexture> tex;
        for (int k = 0; k < 500; ++k) tex.push_back(RandomTexture(k));
        MipOptions o;
        o.budgetBytes = PlanMips(tex, o).desiredBytes * 0.3f;
        std::vector<MipChoice> out(tex.size());
        PlanTotals tt{};
        TimingLine("PlanMips (500)", BestSeconds([&] { for (int r = 0; r < 20; ++r) PlanMips(tex, o); }),
                   BestSeconds([&] { for (int r = 0; r < 20; ++r) okay_mip_plan(tex.data(), tex.size(), o, out.data(), out.size(), &tt); }),
                   20.0, "plan");
    }
    std::printf("%s\n", DifferTotal() ? "DIFFERENT" : "identical");
    return DifferTotal() ? 1 : 0;
}
