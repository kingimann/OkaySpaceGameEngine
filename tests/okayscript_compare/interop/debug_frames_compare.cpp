// The CPU frame timeline (engine/src/Debug/FrameHistory.cpp: okay::FrameHistory, FrameRecord, Distribution,
// FlameGraph) against the OkayScript port (okayscript/engine/debug/frame_history.okay through frame_history_c.okay,
// compiled with `okayscript build --emit obj` and linked here). Random frames with scope trees (names repeated and
// nested in themselves, depths that jump, negative depths, zero, negative and large times) pushed into rings of random
// capacity, with capacity changes and clears; after each step random checks over random ranges (past the end, first
// after last, kEnd): records, self and inclusive time of a name, series and their distributions, FPS, one scope's and
// every scope's statistics (self and inclusive, absent frames as zero or not), spikes with their culprits, the call tree
// (nodes, self time, text at random depths and percents, folded stacks, JSON, layout), and the text, JSON and Chrome
// trace exports. Profiler frames with tied start times and depths through FromProfiler, and a real Profiler (two of
// them, one paused for a while) through Capture. Every answer: the same text, numbers by their bits. Our own code.
#include "c_abi.hpp"

#include "okay/Debug/FrameHistory.hpp"
#include "../../../engine/src/Debug/FrameHistory.cpp"

#include "compare_util.hpp"

#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

// The Profiler asks the job system what ran in a frame (engine/src/Core/Jobs.cpp); here no jobs run.
okay::JobFrameNote okay::NoteRunningJobs() { return okay::JobFrameNote{}; }

extern "C" {
OKAY_C uint64_t okay_debug_frames_new(uint64_t capacity);
OKAY_C void okay_debug_frames_free(uint64_t h);
OKAY_C int32_t okay_debug_frames_scope(uint64_t h, const uint8_t* n, uint64_t nn, int32_t depth, double incl, double self,
                                       int32_t calls, double start);
OKAY_C uint64_t okay_debug_frames_push(uint64_t h, double start, double total, double cpu, double gpu, int32_t objects,
                                       int32_t triangles, int32_t particles);
OKAY_C void okay_debug_frames_capacity(uint64_t h, uint64_t n);
OKAY_C void okay_debug_frames_clear(uint64_t h);
OKAY_C uint64_t okay_debug_frames_size(uint64_t h);
OKAY_C uint64_t okay_debug_frames_pushed(uint64_t h);
OKAY_C int64_t okay_debug_frames_index_of(uint64_t h, uint64_t seq);
OKAY_C uint64_t okay_debug_frames_record(uint64_t h, uint64_t i, uint8_t* out, uint64_t room);
OKAY_C double okay_debug_frames_record_self(uint64_t h, uint64_t i, const uint8_t* n, uint64_t nn);
OKAY_C double okay_debug_frames_record_inclusive(uint64_t h, uint64_t i, const uint8_t* n, uint64_t nn);
OKAY_C bool okay_debug_frames_record_has(uint64_t h, uint64_t i, const uint8_t* n, uint64_t nn);
OKAY_C void okay_debug_frames_bucket(uint64_t h, const uint8_t* n, uint64_t nn, double self, double incl, int32_t calls,
                                     int32_t depth, double start);
OKAY_C void okay_debug_frames_prof_frame(uint64_t h, double total, double cpu, double gpu, double start, int32_t objects,
                                         int32_t triangles, int32_t particles);
OKAY_C void okay_debug_frames_prof_clear(uint64_t h);
OKAY_C uint64_t okay_debug_frames_capture(uint64_t h);
OKAY_C void okay_debug_frames_reset_capture(uint64_t h);
OKAY_C uint64_t okay_debug_frames_series(uint64_t h, int32_t s, uint64_t first, uint64_t last, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_frames_stats(uint64_t h, int32_t s, uint64_t first, uint64_t last, uint8_t* out, uint64_t room);
OKAY_C double okay_debug_frames_fps(uint64_t h, uint64_t first, uint64_t last);
OKAY_C uint64_t okay_debug_frames_scope_stat(uint64_t h, const uint8_t* n, uint64_t nn, int32_t metric, uint64_t first,
                                             uint64_t last, bool zero, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_frames_all_stats(uint64_t h, int32_t metric, uint64_t first, uint64_t last, bool zero, uint8_t* out,
                                            uint64_t room);
OKAY_C uint64_t okay_debug_frames_spikes(uint64_t h, double k, uint64_t first, uint64_t last, double minMs, uint8_t* out,
                                         uint64_t room);
OKAY_C void okay_debug_frames_flame(uint64_t h, uint64_t first, uint64_t last);
OKAY_C uint64_t okay_debug_frames_flame_nodes(uint64_t h, uint8_t* out, uint64_t room);
OKAY_C double okay_debug_frames_flame_self(uint64_t h, const uint8_t* n, uint64_t nn);
OKAY_C uint64_t okay_debug_frames_flame_text(uint64_t h, int32_t maxDepth, double minPercent, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_frames_flame_folded(uint64_t h, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_frames_flame_json(uint64_t h, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_frames_flame_layout(uint64_t h, double minFraction, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_frames_export_text(uint64_t h, uint64_t first, uint64_t last, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_frames_export_json(uint64_t h, uint64_t first, uint64_t last, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_frames_export_chrome(uint64_t h, uint64_t first, uint64_t last, uint8_t* out, uint64_t room);
}

namespace {

using okay::FrameHistory;

std::string Hex(double v) {
    uint64_t b;
    std::memcpy(&b, &v, 8);
    char t[20];
    std::snprintf(t, sizeof t, "%016" PRIx64, b);
    return t;
}
std::string RecordText(const okay::FrameRecord& r) {
    std::string s = std::to_string(r.sequence) + " " + Hex(r.startMs) + " " + Hex(r.totalMs) + " " + Hex(r.cpuMs) + " " +
                    Hex(r.gpuMs) + " " + std::to_string(r.objects) + " " + std::to_string(r.triangles) + " " +
                    std::to_string(r.particles) + "\n";
    for (const okay::FrameScope& c : r.scopes)
        s += c.name + "\x1f" + Hex(c.inclusiveMs) + " " + Hex(c.selfMs) + " " + Hex(c.startMs) + " " + std::to_string(c.calls) +
             " " + std::to_string(c.depth) + " " + std::to_string(c.parent) + "\n";
    return s;
}
std::string DistText(const okay::Distribution& d) {
    return std::to_string(d.count) + " " + Hex(d.sum) + " " + Hex(d.min) + " " + Hex(d.avg) + " " + Hex(d.max) + " " +
           Hex(d.p50) + " " + Hex(d.p90) + " " + Hex(d.p95) + " " + Hex(d.p99);
}
std::string StatText(const okay::ScopeStats& s) {
    return s.name + "\x1f" + DistText(s.dist) + " " + std::to_string(s.framesPresent) + " " + std::to_string(s.framesTotal) + "\n";
}
std::string NodesText(const okay::FlameGraph& g) {
    std::string s = std::to_string(g.frames) + "\n";
    for (const okay::FlameNode& n : g.nodes) {
        s += n.name + "\x1f" + std::to_string(n.parent) + " " + std::to_string(n.depth) + " " + Hex(n.inclusiveMs) + " " +
             Hex(n.selfMs) + " " + std::to_string(n.calls);
        for (int c : n.children) s += " " + std::to_string(c);
        s += "\n";
    }
    return s;
}

// ---- inputs

const char* kNames[] = {"Update", "Physics", "Broadphase", "Render", "Shadows", "Update", "a;b", "line\nbreak", "\"q\"", "",
                        "UI", "Script", "Audio", "Jobs", "Ren\x01" "der", "Physics"};
std::string NameOf(InputRandom& r) { return kNames[r.Below(sizeof kNames / sizeof kNames[0])]; }
double Ms(InputRandom& r) {
    const uint32_t k = r.Below(30);
    if (k == 0) return 0.0;
    if (k == 1) return -0.0;
    if (k == 2) return -(double)r.Below(1000) / 64.0;
    if (k == 3) return 1e9 + (double)r.Below(1000);
    if (k == 4) return 0.0005;
    if (k == 5) return 2.0625;
    if (k == 6) return 0.00049999999999999999;
    return (double)r.Below(1u << 20) / 8192.0;
}
int Calls(InputRandom& r) {
    const uint32_t k = r.Below(20);
    if (k == 0) return -1 - (int)r.Below(3);
    if (k == 1) return 0;
    return 1 + (int)r.Below(5);
}
void BuildFrame(InputRandom& r, okay::FrameRecord& rec, uint64_t h) {
    const uint32_t n = r.Below(5) == 0 ? 0 : 1 + r.Below(12);
    int depth = 0;
    for (uint32_t i = 0; i < n; ++i) {
        const uint32_t k = r.Below(10);
        if (k < 4 && depth < 6) ++depth;
        else if (k < 7 && depth > 0) depth -= 1 + (int)r.Below((uint32_t)depth);
        else if (k == 7) depth = (int)r.Below(8);
        const int d = r.Below(25) == 0 ? -1 - (int)r.Below(3) : depth;
        const std::string name = NameOf(r);
        const double incl = Ms(r);
        const double self = r.Below(3) == 0 ? incl : Ms(r);
        const int calls = Calls(r);
        const double start = Ms(r);
        const int a = rec.AddScope(name, d, incl, self, calls, start);
        const int b = okay_debug_frames_scope(h, CBytes(name), name.size(), d, incl, self, calls, start);
        if (a != b) std::printf("  scope index C++ %d, OkayScript %d\n", a, b);
    }
    rec.startMs = Ms(r);
    rec.totalMs = Ms(r);
    rec.cpuMs = Ms(r);
    rec.gpuMs = Ms(r);
    rec.objects = (int)r.Below(1000) - 10;
    rec.triangles = (int)r.Below(100000);
    rec.particles = (int)r.Below(50);
}
size_t Index(InputRandom& r, size_t size) {
    const uint32_t k = r.Below(8);
    if (k == 0) return FrameHistory::kEnd;
    if (k == 1) return size + r.Below(3);
    return r.Below((uint32_t)size + 1);
}

}  // namespace

int main() {
    InputRandom rnd(0xf8a3e5f11e5ULL);
    int compared = 0, bad = 0;
    long long frames = 0, spikesSeen = 0, checks = 0, nodesSeen = 0;
    auto Check = [&](const std::string& a, const std::string& b, const char* what, int i) {
        ++compared;
        if (!SameTextShown(a, b, what, i)) ++bad;
    };
    for (int session = 0; session < 600; ++session) {
        const size_t cap = rnd.Below(8) == 0 ? rnd.Below(3) : 1 + rnd.Below(30);
        FrameHistory cpp(cap);
        const uint64_t h = okay_debug_frames_new(cap);
        const int steps = 10 + (int)rnd.Below(60);
        for (int step = 0; step < steps; ++step) {
            const uint32_t op = rnd.Below(30);
            if (op < 14) {
                okay::FrameRecord rec;
                BuildFrame(rnd, rec, h);
                const uint64_t a = cpp.Push(rec);
                const uint64_t b = okay_debug_frames_push(h, rec.startMs, rec.totalMs, rec.cpuMs, rec.gpuMs, rec.objects,
                                                          rec.triangles, rec.particles);
                Check(std::to_string(a), std::to_string(b), "push", step);
                ++frames;
                continue;
            }
            if (op == 14) {
                const size_t n = rnd.Below(6) == 0 ? 0 : rnd.Below(40);
                cpp.SetCapacity(n);
                okay_debug_frames_capacity(h, n);
                continue;
            }
            if (op == 15) {
                if (rnd.Below(3) == 0) {
                    cpp.Clear();
                    okay_debug_frames_clear(h);
                }
                continue;
            }
            ++checks;
            const size_t size = cpp.Size();
            const size_t first = Index(rnd, size);
            const size_t last = Index(rnd, size);
            const uint32_t c = rnd.Below(16);
            std::string a, b;
            if (c == 0) {
                const size_t i = Index(rnd, size);
                const std::string name = NameOf(rnd);
                a = RecordText(cpp.At(i)) + Hex(cpp.At(i).SelfMs(name)) + " " + Hex(cpp.At(i).InclusiveMs(name)) + " " +
                    std::to_string(cpp.At(i).Has(name));
                b = CBufferText([&](uint8_t* o, uint64_t n) { return okay_debug_frames_record(h, i, o, n); }) +
                    Hex(okay_debug_frames_record_self(h, i, CBytes(name), name.size())) + " " +
                    Hex(okay_debug_frames_record_inclusive(h, i, CBytes(name), name.size())) + " " +
                    std::to_string(okay_debug_frames_record_has(h, i, CBytes(name), name.size()));
            } else if (c == 1) {
                const uint64_t seq = cpp.TotalPushed() > 0 ? rnd.Below((uint32_t)cpp.TotalPushed() + 3) : rnd.Below(3);
                a = std::to_string(cpp.Size()) + " " + std::to_string(cpp.TotalPushed()) + " " +
                    std::to_string(cpp.IndexOfSequence(seq));
                b = std::to_string(okay_debug_frames_size(h)) + " " + std::to_string(okay_debug_frames_pushed(h)) + " " +
                    std::to_string(okay_debug_frames_index_of(h, seq));
            } else if (c == 2) {
                const int s = (int)rnd.Below(3);
                for (double v : cpp.SeriesValues((FrameHistory::Series)s, first, last)) a += Hex(v) + " ";
                a += DistText(cpp.SeriesStats((FrameHistory::Series)s, first, last)) + " " + Hex(cpp.Fps(first, last));
                b = CBufferText([&](uint8_t* o, uint64_t n) { return okay_debug_frames_series(h, s, first, last, o, n); }) +
                    CBufferText([&](uint8_t* o, uint64_t n) { return okay_debug_frames_stats(h, s, first, last, o, n); }) + " " +
                    Hex(okay_debug_frames_fps(h, first, last));
            } else if (c == 3) {
                const std::string name = NameOf(rnd);
                const int m = (int)rnd.Below(2);
                const bool zero = rnd.Below(2) == 0;
                a = StatText(cpp.ScopeStat(name, (FrameHistory::Metric)m, first, last, zero));
                b = CBufferText([&](uint8_t* o, uint64_t n) {
                    return okay_debug_frames_scope_stat(h, CBytes(name), name.size(), m, first, last, zero, o, n);
                });
            } else if (c == 4) {
                const int m = (int)rnd.Below(2);
                const bool zero = rnd.Below(2) == 0;
                for (const auto& s : cpp.AllScopeStats((FrameHistory::Metric)m, first, last, zero)) a += StatText(s);
                b = CBufferText([&](uint8_t* o, uint64_t n) { return okay_debug_frames_all_stats(h, m, first, last, zero, o, n); });
            } else if (c == 5 || c == 6) {
                static const double ks[] = {0.5, 1.0, 1.25, 2.0, 3.0, 0.0};
                const double k = ks[rnd.Below(6)];
                const double minMs = rnd.Below(3) == 0 ? Ms(rnd) : 0.0;
                for (const okay::FrameSpike& sp : cpp.FindSpikes(k, first, last, minMs)) {
                    a += std::to_string(sp.frame) + " " + std::to_string(sp.sequence) + " " + Hex(sp.totalMs) + " " +
                         Hex(sp.medianMs) + " " + Hex(sp.ratio) + " " + Hex(sp.culpritExtraMs) + " " + sp.culprit + "\n";
                    ++spikesSeen;
                }
                b = CBufferText([&](uint8_t* o, uint64_t n) { return okay_debug_frames_spikes(h, k, first, last, minMs, o, n); });
            } else if (c >= 7 && c <= 11) {
                const okay::FlameGraph g = cpp.BuildFlameGraph(first, last);
                okay_debug_frames_flame(h, first, last);
                nodesSeen += (long long)g.nodes.size();
                const std::string name = NameOf(rnd);
                const int maxDepth = (int)rnd.Below(6) - 1;
                const double pct = rnd.Below(2) == 0 ? 0.0 : (double)rnd.Below(40);
                const double minFraction = rnd.Below(2) == 0 ? 0.0 : (double)rnd.Below(30) / 100.0;
                a = NodesText(g) + Hex(g.SelfMs(name)) + "\n" + g.ToText(maxDepth, pct) + g.ToFolded() + g.ToJson() + "\n";
                for (const auto& rc : g.Layout(minFraction))
                    a += std::to_string(rc.node) + " " + std::to_string(rc.depth) + " " + Hex(rc.x0) + " " + Hex(rc.x1) + "\n";
                b = CBufferText([&](uint8_t* o, uint64_t n) { return okay_debug_frames_flame_nodes(h, o, n); }) +
                    Hex(okay_debug_frames_flame_self(h, CBytes(name), name.size())) + "\n" +
                    CBufferText([&](uint8_t* o, uint64_t n) { return okay_debug_frames_flame_text(h, maxDepth, pct, o, n); }) +
                    CBufferText([&](uint8_t* o, uint64_t n) { return okay_debug_frames_flame_folded(h, o, n); }) +
                    CBufferText([&](uint8_t* o, uint64_t n) { return okay_debug_frames_flame_json(h, o, n); }) + "\n" +
                    CBufferText([&](uint8_t* o, uint64_t n) { return okay_debug_frames_flame_layout(h, minFraction, o, n); });
            } else if (c == 12 || c == 13) {
                a = cpp.ExportText(first, last) + cpp.ExportJson(first, last);
                b = CBufferText([&](uint8_t* o, uint64_t n) { return okay_debug_frames_export_text(h, first, last, o, n); }) +
                    CBufferText([&](uint8_t* o, uint64_t n) { return okay_debug_frames_export_json(h, first, last, o, n); });
            } else {
                std::string t;
                const int events = cpp.ExportChromeTrace(t, first, last);
                a = std::to_string(events) + "\n" + t;
                b = CBufferText([&](uint8_t* o, uint64_t n) { return okay_debug_frames_export_chrome(h, first, last, o, n); });
            }
            Check(a, b, "check", (int)c);
        }
        okay_debug_frames_free(h);
    }
    ReportCount("frame histories", compared, bad);
    std::printf("frames pushed: %lld, checks: %lld, spikes found: %lld, call tree nodes: %lld\n", frames, checks, spikesSeen,
                nodesSeen);

    // ---- FromProfiler: buckets with tied start times and depths (the sort is stable)
    compared = bad = 0;
    for (int i = 0; i < 20000; ++i) {
        okay::Profiler::Frame f;
        const uint32_t n = rnd.Below(10);
        const uint64_t h = okay_debug_frames_new(4);
        for (uint32_t k = 0; k < n; ++k) {
            okay::Profiler::Bucket b;
            b.name = NameOf(rnd);
            b.self = Ms(rnd);
            b.inclusive = Ms(rnd);
            b.calls = Calls(rnd);
            b.depth = (int)rnd.Below(4);
            if (rnd.Below(10) == 0) b.depth -= 2;
            b.startMs = (double)rnd.Below(4) / 2.0;
            okay_debug_frames_bucket(h, CBytes(b.name), b.name.size(), b.self, b.inclusive, b.calls, b.depth, b.startMs);
            f.buckets.push_back(b);
        }
        f.total = Ms(rnd);
        f.cpu = Ms(rnd);
        f.gpu = Ms(rnd);
        f.startMs = Ms(rnd);
        f.objects = (int)rnd.Below(100);
        f.triangles = (int)rnd.Below(100);
        f.particles = (int)rnd.Below(100);
        okay_debug_frames_prof_frame(h, f.total, f.cpu, f.gpu, f.startMs, f.objects, f.triangles, f.particles);
        const uint64_t captured = okay_debug_frames_capture(h);   // before the record is read
        Check(std::to_string(1) + "\n" + RecordText(okay::FrameRecord::FromProfiler(f)),
              std::to_string(captured) + "\n" +
                  CBufferText([&](uint8_t* o, uint64_t m) { return okay_debug_frames_record(h, 0, o, m); }),
              "from profiler", i);
        okay_debug_frames_free(h);
    }
    ReportCount("profiler frames", compared, bad);

    // ---- Capture from real Profilers (their times are the clock's, so the counts change from run to run; both sides
    //      get the same frames)
    compared = bad = 0;
    {
        static const char* sections[] = {"Update", "Physics", "Render", "UI"};
        okay::Profiler p1, p2;
        p1.enabled = p2.enabled = true;
        FrameHistory cpp(100);
        const uint64_t h = okay_debug_frames_new(100);
        for (int f = 0; f < 600; ++f) {
            const bool second = (f / 150) % 2 == 1;
            okay::Profiler& p = second ? p2 : p1;
            p.paused = f % 97 < 10;
            const uint32_t frames = 1 + rnd.Below(3);
            for (uint32_t k = 0; k < frames; ++k) {
                p.BeginFrame();
                const uint32_t scopes = rnd.Below(5);
                for (uint32_t s = 0; s < scopes; ++s) {
                    p.Begin(sections[rnd.Below(4)]);
                    if (rnd.Below(2) == 0) {
                        p.Begin(sections[rnd.Below(4)]);
                        p.End();
                    }
                    p.End();
                }
                p.EndFrame((double)rnd.Below(1000) / 37.0);
            }
            if (rnd.Below(40) == 0) {
                cpp.ResetCapture();
                okay_debug_frames_reset_capture(h);
            }
            okay_debug_frames_prof_clear(h);
            for (int i = 0; i < p.Count(); ++i) {
                const okay::Profiler::Frame& pf = p.FrameAt(i);
                for (const auto& b : pf.buckets)
                    okay_debug_frames_bucket(h, CBytes(b.name), b.name.size(), b.self, b.inclusive, b.calls, b.depth, b.startMs);
                okay_debug_frames_prof_frame(h, pf.total, pf.cpu, pf.gpu, pf.startMs, pf.objects, pf.triangles, pf.particles);
            }
            const size_t a = cpp.Capture(p);
            const uint64_t b = okay_debug_frames_capture(h);
            Check(std::to_string(a), std::to_string(b), "capture", f);
            if (f % 50 == 49)
                Check(cpp.ExportJson() + cpp.ExportText(),
                      CBufferText([&](uint8_t* o, uint64_t n) { return okay_debug_frames_export_json(h, 0, FrameHistory::kEnd, o, n); }) +
                          CBufferText([&](uint8_t* o, uint64_t n) { return okay_debug_frames_export_text(h, 0, FrameHistory::kEnd, o, n); }),
                      "captured", f);
        }
        okay_debug_frames_free(h);
    }
    ReportCount("captures", compared, bad);

    if (TimingWanted()) {
        InputRandom tr(7);
        FrameHistory c1(600);
        const uint64_t h = okay_debug_frames_new(600);
        for (int i = 0; i < 600; ++i) {
            okay::FrameRecord rec;
            BuildFrame(tr, rec, h);
            c1.Push(rec);
            okay_debug_frames_push(h, rec.startMs, rec.totalMs, rec.cpuMs, rec.gpuMs, rec.objects, rec.triangles, rec.particles);
        }
        const double c = BestSeconds([&] {
            size_t k = c1.ExportJson().size() + c1.BuildFlameGraph().ToText().size();
            if (k == 1) std::printf("x");
        });
        const double o = BestSeconds([&] {
            uint8_t one[1];
            okay_debug_frames_export_json(h, 0, FrameHistory::kEnd, one, 0);
            okay_debug_frames_flame(h, 0, FrameHistory::kEnd);
            okay_debug_frames_flame_text(h, -1, 0.0, one, 0);
        });
        TimingLine("600-frame export", c, o, 600, "frame");
        okay_debug_frames_free(h);
    }

    std::printf(DifferTotal() == 0 ? "identical\n" : "DIFFERENT\n");
    return DifferTotal() == 0 ? 0 : 1;
}
