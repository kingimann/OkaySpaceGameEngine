// Memory tracking by category (engine/src/Debug/MemoryTracker.cpp: okay::MemoryTracker, MemorySnapshot, MemoryDiff)
// against the OkayScript port (okayscript/engine/debug/memory_tracker.okay through memory_tracker_c.okay, compiled with
// `okayscript build --emit obj` and linked here). Random sessions on both trackers: categories made by name (up to the
// 64 cap, long names, names with quotes and control bytes), Add / Remove / Resize / Set with negative, oversized and
// zero amounts, frames closed with categories that grow, jump, stay flat or wander, peaks reset, the whole tracker
// reset; after each step a random check: the live figures, frame deltas, histories (all or the last N), leak suspects
// with random windows, growth, tolerance and rising share, snapshots (text and JSON) and the diff of any two of them in
// either order. FormatBytes on its own, at every unit's edges. Every answer: the same text. Leak suspects with equal
// growth are compared in category order (the C++'s std::sort leaves their order open). Our own code.
#include "c_abi.hpp"

#include "okay/Debug/MemoryTracker.hpp"
#include "../../../engine/src/Debug/MemoryTracker.cpp"

#include "compare_util.hpp"

#include <algorithm>
#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <memory>
#include <string>
#include <vector>

extern "C" {
OKAY_C uint64_t okay_debug_memory_new(int32_t historyFrames);
OKAY_C void okay_debug_memory_free(uint64_t h);
OKAY_C int32_t okay_debug_memory_category(uint64_t h, const uint8_t* n, uint64_t nn);
OKAY_C int32_t okay_debug_memory_find(uint64_t h, const uint8_t* n, uint64_t nn);
OKAY_C uint64_t okay_debug_memory_name(uint64_t h, int32_t id, uint8_t* out, uint64_t room);
OKAY_C int32_t okay_debug_memory_categories(uint64_t h);
OKAY_C void okay_debug_memory_add(uint64_t h, int32_t id, int64_t bytes, int64_t count);
OKAY_C void okay_debug_memory_remove(uint64_t h, int32_t id, int64_t bytes, int64_t count);
OKAY_C void okay_debug_memory_resize(uint64_t h, int32_t id, int64_t oldBytes, int64_t newBytes);
OKAY_C void okay_debug_memory_set(uint64_t h, int32_t id, int64_t bytes, int64_t count);
OKAY_C int64_t okay_debug_memory_bytes(uint64_t h, int32_t id);
OKAY_C int64_t okay_debug_memory_count(uint64_t h, int32_t id);
OKAY_C int64_t okay_debug_memory_peak(uint64_t h, int32_t id);
OKAY_C int64_t okay_debug_memory_total(uint64_t h);
OKAY_C int64_t okay_debug_memory_peak_total(uint64_t h);
OKAY_C int64_t okay_debug_memory_underflows(uint64_t h);
OKAY_C void okay_debug_memory_reset_peaks(uint64_t h);
OKAY_C void okay_debug_memory_reset(uint64_t h);
OKAY_C void okay_debug_memory_end_frame(uint64_t h);
OKAY_C uint64_t okay_debug_memory_frame(uint64_t h);
OKAY_C int64_t okay_debug_memory_frame_delta(uint64_t h, int32_t id);
OKAY_C int64_t okay_debug_memory_total_frame_delta(uint64_t h);
OKAY_C uint64_t okay_debug_memory_history(uint64_t h, int32_t id, uint64_t max, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_memory_total_history(uint64_t h, uint64_t max, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_memory_leaks(uint64_t h, int32_t window, int64_t minGrowth, int64_t tolerance, double minRising,
                                        uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_memory_snapshot(uint64_t h, const uint8_t* l, uint64_t nl);
OKAY_C uint64_t okay_debug_memory_snapshot_text(uint64_t h, uint64_t i, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_memory_snapshot_json(uint64_t h, uint64_t i, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_memory_diff(uint64_t h, uint64_t before, uint64_t after, bool includeUnchanged, uint8_t* out,
                                       uint64_t room);
OKAY_C uint64_t okay_debug_memory_format_bytes(int64_t v, uint8_t* out, uint64_t room);
}

namespace {

std::string Hex(double v) {
    uint64_t b;
    std::memcpy(&b, &v, 8);
    char t[20];
    std::snprintf(t, sizeof t, "%016" PRIx64, b);
    return t;
}
std::string ListText(const std::vector<int64_t>& v) {
    std::string s;
    for (int64_t x : v) s += std::to_string(x) + " ";
    return s;
}
std::string LeakText(std::vector<okay::MemoryLeakSuspect> v) {
    std::stable_sort(v.begin(), v.end(), [](const okay::MemoryLeakSuspect& a, const okay::MemoryLeakSuspect& b) {
        return a.growthBytes != b.growthBytes ? a.growthBytes > b.growthBytes : a.category < b.category;
    });
    std::string s;
    for (const auto& p : v)
        s += std::to_string(p.category) + "\x1f" + p.name + "\x1f" + std::to_string(p.startBytes) + " " +
             std::to_string(p.endBytes) + " " + std::to_string(p.growthBytes) + " " + std::to_string(p.startCount) + " " +
             std::to_string(p.endCount) + " " + std::to_string(p.windowFrames) + " " + std::to_string(p.risingFrames) + " " +
             Hex(p.bytesPerFrame) + "\n";
    return s;
}

std::string CategoryName(InputRandom& r) {
    static const char* names[] = {"Textures", "Meshes", "Audio", "Pools", "Cache \"warm\"", "a\tb", "x", "Very Long Category Name Here",
                                  "", "Scene Objects", "\x01\x7f", "Network buffers"};
    const uint32_t k = r.Below(16);
    if (k < 12) return names[k];
    if (k == 12) return std::string(150 + r.Below(60), 'n');
    return "cat" + std::to_string(r.Below(70));
}
int64_t Amount(InputRandom& r) {
    const uint32_t k = r.Below(20);
    if (k == 0) return 0;
    if (k == 1) return -(int64_t)r.Below(5000);
    if (k == 2) return (int64_t)r.Below(1u << 30) * 1024;
    if (k == 3) return 1024;
    if (k == 4) return 1023;
    return (int64_t)r.Below(1u << 20);
}

// A category's way of changing at each frame: grows, jumps once, stays flat or wanders.
struct Plan { int id; int mode; };

}  // namespace

int main() {
    InputRandom rnd(0x3e3091d5ULL);

    // ---- FormatBytes
    int compared = 0, bad = 0;
    {
        std::vector<int64_t> vs = {0, 1, -1, 1023, 1024, -1024, 1025, 1048575, 1048576, 1073741823, 1073741824,
                                   (int64_t)1 << 40, ((int64_t)1 << 50) - 1, std::numeric_limits<int64_t>::max(),
                                   std::numeric_limits<int64_t>::min(), std::numeric_limits<int64_t>::min() + 1};
        for (int i = 0; i < 100000; ++i) {
            const uint32_t shift = rnd.Below(64);
            const int64_t base = (int64_t)(rnd.Next() >> shift);
            vs.push_back(rnd.Below(2) == 0 ? base : -base);
        }
        for (size_t i = 0; i < vs.size(); ++i) {
            ++compared;
            if (!SameTextShown(okay::debugutil::FormatBytes(vs[i]),
                               CBufferText([&](uint8_t* o, uint64_t n) { return okay_debug_memory_format_bytes(vs[i], o, n); }),
                               "format bytes", (int)i))
                ++bad;
        }
    }
    ReportCount("byte texts", compared, bad);

    // ---- sessions
    compared = bad = 0;
    long long ops = 0, framesClosed = 0, suspects = 0, underflows = 0, capped = 0;
    auto Check = [&](const std::string& a, const std::string& b, const char* what, int i) {
        ++compared;
        if (!SameTextShown(a, b, what, i)) ++bad;
    };
    for (int session = 0; session < 500; ++session) {
        const int hist = (int)rnd.Below(40) - 2;
        auto cpp = std::make_unique<okay::MemoryTracker>(hist);
        const uint64_t h = okay_debug_memory_new(hist);
        std::vector<Plan> plans;
        int snaps = 0;
        const int steps = 30 + (int)rnd.Below(200);
        for (int step = 0; step < steps; ++step) {
            const uint32_t op = rnd.Below(40);
            const int ids = cpp->CategoryCount();
            const int id = rnd.Below(15) == 0 ? (int)rnd.Below(80) - 5 : (int)rnd.Below((uint32_t)ids);
            ++ops;
            if (op < 3) {
                const std::string n = CategoryName(rnd);
                const int a = cpp->Category(n);
                capped += a < 0;
                Check(std::to_string(a), std::to_string(okay_debug_memory_category(h, CBytes(n), n.size())), "category", step);
                if (a >= 0 && rnd.Below(2) == 0) plans.push_back({a, (int)rnd.Below(4)});
            } else if (op < 9) {
                const int64_t b = Amount(rnd);
                const int64_t c = (int64_t)rnd.Below(5) - 1;
                cpp->Add(id, b, c);
                okay_debug_memory_add(h, id, b, c);
            } else if (op < 13) {
                const int64_t b = Amount(rnd);
                const int64_t c = (int64_t)rnd.Below(5) - 1;
                cpp->Remove(id, b, c);
                okay_debug_memory_remove(h, id, b, c);
            } else if (op < 15) {
                const int64_t o = Amount(rnd);
                const int64_t n = Amount(rnd);
                cpp->Resize(id, o, n);
                okay_debug_memory_resize(h, id, o, n);
            } else if (op < 17) {
                const int64_t b = Amount(rnd);
                const int64_t c = (int64_t)rnd.Below(10) - 2;
                cpp->Set(id, b, c);
                okay_debug_memory_set(h, id, b, c);
            } else if (op < 25) {   // frames, with the planned categories changing between them
                const int n = 1 + (int)rnd.Below(12);
                for (int f = 0; f < n; ++f) {
                    for (const Plan& p : plans) {
                        if (p.mode == 0) {
                            const int64_t g = rnd.Below(4) == 0 ? 0 : (int64_t)rnd.Below(1u << 18);
                            cpp->Add(p.id, g, 1);
                            okay_debug_memory_add(h, p.id, g, 1);
                        } else if (p.mode == 1 && rnd.Below(20) == 0) {
                            cpp->Add(p.id, 4 << 20, 1);
                            okay_debug_memory_add(h, p.id, 4 << 20, 1);
                        } else if (p.mode == 3) {
                            const int64_t g = (int64_t)rnd.Below(1u << 16) - (1 << 15);
                            cpp->Add(p.id, g, 0);
                            okay_debug_memory_add(h, p.id, g, 0);
                        }
                    }
                    cpp->EndFrame();
                    okay_debug_memory_end_frame(h);
                    ++framesClosed;
                }
            } else if (op == 25) {
                cpp->ResetPeaks();
                okay_debug_memory_reset_peaks(h);
            } else if (op == 26) {
                if (rnd.Below(5) == 0) {
                    cpp->Reset();
                    okay_debug_memory_reset(h);
                }
            } else if (op < 30) {
                static const char* labels[] = {"", "before", "after \"level 2\"", "x\ny", "load"};
                const std::string l = labels[rnd.Below(5)];
                const okay::MemorySnapshot s = cpp->Snapshot(l);
                const uint64_t i = okay_debug_memory_snapshot(h, CBytes(l), l.size());
                Check(s.ToText() + s.ToJson(),
                      CBufferText([&](uint8_t* o, uint64_t n) { return okay_debug_memory_snapshot_text(h, i, o, n); }) +
                          CBufferText([&](uint8_t* o, uint64_t n) { return okay_debug_memory_snapshot_json(h, i, o, n); }),
                      "snapshot", step);
                ++snaps;
            } else {   // a check
                const uint32_t c = rnd.Below(6);
                std::string a, b;
                if (c == 0) {
                    a = std::to_string(cpp->Bytes(id)) + " " + std::to_string(cpp->Count(id)) + " " + std::to_string(cpp->PeakBytes(id)) +
                        " " + std::to_string(cpp->TotalBytes()) + " " + std::to_string(cpp->PeakTotalBytes()) + " " +
                        std::to_string(cpp->Underflows()) + " " + std::to_string(cpp->Frame()) + " " +
                        std::to_string(cpp->FrameDelta(id)) + " " + std::to_string(cpp->TotalFrameDelta()) + " " +
                        std::to_string(cpp->CategoryCount()) + " " + cpp->CategoryName(id);
                    b = std::to_string(okay_debug_memory_bytes(h, id)) + " " + std::to_string(okay_debug_memory_count(h, id)) + " " +
                        std::to_string(okay_debug_memory_peak(h, id)) + " " + std::to_string(okay_debug_memory_total(h)) + " " +
                        std::to_string(okay_debug_memory_peak_total(h)) + " " + std::to_string(okay_debug_memory_underflows(h)) +
                        " " + std::to_string(okay_debug_memory_frame(h)) + " " + std::to_string(okay_debug_memory_frame_delta(h, id)) +
                        " " + std::to_string(okay_debug_memory_total_frame_delta(h)) + " " +
                        std::to_string(okay_debug_memory_categories(h)) + " " +
                        CBufferText([&](uint8_t* o, uint64_t n) { return okay_debug_memory_name(h, id, o, n); });
                    underflows = std::max<long long>(underflows, cpp->Underflows());
                } else if (c == 1) {
                    const size_t m = rnd.Below(3) == 0 ? 0 : rnd.Below(50);
                    a = ListText(cpp->History(id, m)) + "|" + ListText(cpp->TotalHistory(m));
                    b = CBufferText([&](uint8_t* o, uint64_t n) { return okay_debug_memory_history(h, id, m, o, n); }) + "|" +
                        CBufferText([&](uint8_t* o, uint64_t n) { return okay_debug_memory_total_history(h, m, o, n); });
                } else if (c == 2 || c == 3) {
                    okay::MemoryLeakOptions opt;
                    opt.windowFrames = (int)rnd.Below(30) - 1;
                    opt.minGrowthBytes = rnd.Below(2) == 0 ? (int64_t)rnd.Below(1u << 22) : 0;
                    opt.toleranceBytes = rnd.Below(2) == 0 ? (int64_t)rnd.Below(1u << 15) : 0;
                    static const double fr[] = {0.0, 0.25, 0.5, 0.9, 1.0, 1.5};
                    opt.minRisingFraction = fr[rnd.Below(6)];
                    const auto v = cpp->LeakSuspects(opt);
                    suspects += (long long)v.size();
                    a = LeakText(v);
                    b = CBufferText([&](uint8_t* o, uint64_t n) {
                        return okay_debug_memory_leaks(h, opt.windowFrames, opt.minGrowthBytes, opt.toleranceBytes,
                                                       opt.minRisingFraction, o, n);
                    });
                } else if (c == 4) {
                    const std::string n = CategoryName(rnd);
                    a = std::to_string(cpp->FindCategory(n));
                    b = std::to_string(okay_debug_memory_find(h, CBytes(n), n.size()));
                } else {
                    continue;
                }
                Check(a, b, "check", (int)c);
            }
        }
        okay_debug_memory_free(h);
    }
    ReportCount("tracker sessions", compared, bad);
    std::printf("operations: %lld, frames closed: %lld, leak suspects: %lld, refused categories: %lld\n", ops, framesClosed,
                suspects, capped);

    // ---- diffs: snapshots kept on both sides, diffed in every order
    compared = bad = 0;
    long long entries = 0;
    for (int session = 0; session < 300; ++session) {
        auto cpp = std::make_unique<okay::MemoryTracker>(8);
        const uint64_t h = okay_debug_memory_new(8);
        std::vector<okay::MemorySnapshot> snaps;
        for (int s = 0; s < 6; ++s) {
            const int moves = (int)rnd.Below(12);
            for (int m = 0; m < moves; ++m) {
                const uint32_t k = rnd.Below(4);
                if (k == 0) {
                    const std::string n = CategoryName(rnd);
                    cpp->Category(n);
                    okay_debug_memory_category(h, CBytes(n), n.size());
                    continue;
                }
                const int id = (int)rnd.Below((uint32_t)cpp->CategoryCount());
                const int64_t b = Amount(rnd);
                const int64_t c = (int64_t)rnd.Below(4);
                if (k == 1) {
                    cpp->Add(id, b, c);
                    okay_debug_memory_add(h, id, b, c);
                } else if (k == 2) {
                    cpp->Remove(id, b, c);
                    okay_debug_memory_remove(h, id, b, c);
                } else {
                    cpp->EndFrame();
                    okay_debug_memory_end_frame(h);
                }
            }
            const std::string label = rnd.Below(3) == 0 ? "" : "s" + std::to_string(s);
            snaps.push_back(cpp->Snapshot(label));
            okay_debug_memory_snapshot(h, CBytes(label), label.size());
        }
        for (size_t a = 0; a < snaps.size(); ++a)
            for (size_t b = 0; b < snaps.size(); ++b) {
                const bool all = rnd.Below(2) == 0;
                const okay::MemoryDiff d = okay::MemoryTracker::Diff(snaps[a], snaps[b], all);
                entries += (long long)d.entries.size();
                Check(d.ToText() + d.ToJson(),
                      CBufferText([&](uint8_t* o, uint64_t n) { return okay_debug_memory_diff(h, a, b, all, o, n); }), "diff",
                      (int)(a * 10 + b));
            }
        okay_debug_memory_free(h);
    }
    // the 64-category cap
    {
        auto cpp = std::make_unique<okay::MemoryTracker>(4);
        const uint64_t h = okay_debug_memory_new(4);
        for (int i = 0; i < 70; ++i) {
            const std::string n = i % 9 == 0 ? "Audio" : "pool " + std::to_string(i);
            const int a = cpp->Category(n);
            capped += a < 0;
            Check(std::to_string(a), std::to_string(okay_debug_memory_category(h, CBytes(n), n.size())), "cap", i);
            cpp->Add(n, i, 1);
            okay_debug_memory_add(h, okay_debug_memory_find(h, CBytes(n), n.size()), i, 1);
        }
        const uint64_t si = okay_debug_memory_snapshot(h, nullptr, 0);
        Check(cpp->Snapshot().ToJson(), CBufferText([&](uint8_t* o, uint64_t n) { return okay_debug_memory_snapshot_json(h, si, o, n); }),
              "cap snapshot", 0);
        okay_debug_memory_free(h);
    }
    ReportCount("snapshot diffs", compared, bad);
    std::printf("refused at the cap: %lld\n", capped);
    std::printf("diff entries: %lld\n", entries);

    if (TimingWanted()) {
        auto c1 = std::make_unique<okay::MemoryTracker>(600);
        const uint64_t h = okay_debug_memory_new(600);
        const double c = BestSeconds([&] {
            for (int i = 0; i < 100000; ++i) { c1->Add(i % 10, 64, 1); c1->Remove(i % 10, 32, 0); }
            c1->EndFrame();
        });
        const double o = BestSeconds([&] {
            for (int i = 0; i < 100000; ++i) { okay_debug_memory_add(h, i % 10, 64, 1); okay_debug_memory_remove(h, i % 10, 32, 0); }
            okay_debug_memory_end_frame(h);
        });
        TimingLine("add and remove", c, o, 200000, "call");
        okay_debug_memory_free(h);
    }

    std::printf(DifferTotal() == 0 ? "identical\n" : "DIFFERENT\n");
    return DifferTotal() == 0 ? 0 : 1;
}
