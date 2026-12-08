// The render statistics and the stats overlay (engine/src/Debug/RenderStats.cpp: okay::GpuFrameStats,
// okay::RenderStatsCollector; engine/src/Debug/DebugStatsOverlay.cpp: okay::DebugStatsOverlay) against the OkayScript port
// (okayscript/engine/debug/render_stats.okay and stats_overlay.okay through render_stats_c.okay, compiled with
// `okayscript build --emit obj` and linked here). Random sessions: frames begun and ended with draw calls (instances 0
// and many, counts near 2^64), dispatches, binds of four kinds (repeated ids), texture and mesh bytes created and
// destroyed past zero, uploads, read-backs, constants, GPU times (NaN, infinity, huge: the text's 479-byte cut), resets;
// the current and last frame's text and JSON and the history after each step. The overlay on the same collector, a
// frame history (frame, CPU and GPU times) and a memory tracker (categories, adds, removes, frames): every option at
// random, its lines plain and detailed with each source there or not and providers' lines, and the frame and memory
// graphs; FormatCount and EstimateTextureBytes at their edges. The C++'s leak lines come from std::sort (equal growth in
// no set order), so a run of "Possible leak:" lines is compared sorted. Every answer: the same text and bits. Our own
// code.
#include "c_abi.hpp"

#include "okay/Debug/RenderStats.hpp"
#include "okay/Debug/DebugStatsOverlay.hpp"
#include "../../../engine/src/Debug/RenderStats.cpp"
#include "../../../engine/src/Debug/DebugStatsOverlay.cpp"
#include "../../../engine/src/Debug/FrameHistory.cpp"
#include "../../../engine/src/Debug/MemoryTracker.cpp"

#include "compare_util.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

// The Profiler asks the job system what ran in a frame (engine/src/Core/Jobs.cpp); here no jobs run.
okay::JobFrameNote okay::NoteRunningJobs() { return okay::JobFrameNote{}; }

extern "C" {
OKAY_C uint64_t okay_debug_render_new(uint64_t historyFrames, uint64_t frameCapacity, int32_t memoryHistory);
OKAY_C void okay_debug_render_free(uint64_t h);
OKAY_C void okay_debug_render_begin(uint64_t h);
OKAY_C void okay_debug_render_end(uint64_t h);
OKAY_C void okay_debug_render_draw(uint64_t h, uint64_t tris, uint64_t verts, uint32_t instances);
OKAY_C void okay_debug_render_dispatch(uint64_t h);
OKAY_C void okay_debug_render_bind(uint64_t h, int32_t kind, uint64_t id);
OKAY_C void okay_debug_render_texture(uint64_t h, bool created, uint64_t bytes);
OKAY_C void okay_debug_render_mesh(uint64_t h, bool created, uint64_t bytes);
OKAY_C void okay_debug_render_upload(uint64_t h, uint64_t bytes);
OKAY_C void okay_debug_render_readback(uint64_t h, uint64_t bytes);
OKAY_C void okay_debug_render_uniforms(uint64_t h, uint32_t n);
OKAY_C void okay_debug_render_gpu(uint64_t h, double ms);
OKAY_C void okay_debug_render_reset(uint64_t h);
OKAY_C uint64_t okay_debug_render_current(uint64_t h, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_render_last(uint64_t h, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_render_history(uint64_t h, uint64_t maxFrames, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_render_estimate(int32_t w, int32_t hh, int32_t bpp, bool mips, int32_t layers);
OKAY_C void okay_debug_render_frame(uint64_t h, double total, double cpu, double gpu);
OKAY_C int32_t okay_debug_render_category(uint64_t h, const uint8_t* n, uint64_t nn);
OKAY_C void okay_debug_render_memory(uint64_t h, int32_t op, int32_t category, int64_t bytes, int64_t count);
OKAY_C void okay_debug_render_memory_end(uint64_t h);
OKAY_C void okay_debug_render_options(uint64_t h, const uint8_t* t, uint64_t nt);
OKAY_C void okay_debug_render_extra(uint64_t h, const uint8_t* t, uint64_t nt);
OKAY_C uint64_t okay_debug_render_lines(uint64_t h, bool detailed, bool frames, bool memory, bool render, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_render_frame_graph(uint64_t h, bool frames, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_render_memory_graph(uint64_t h, bool memory, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_render_format_count(uint64_t n, uint8_t* out, uint64_t room);
}

namespace {

using namespace okay;

uint64_t DBits(double d) {
    uint64_t u;
    std::memcpy(&u, &d, 8);
    return u;
}
std::string StatsText(const GpuFrameStats& s) { return s.ToText() + "\n" + s.ToJson(); }
std::string GraphText(const DebugStatsOverlay::Graph& g) {
    std::string s = HexBits(g.minValue) + "\x1f" + HexBits(g.avgValue) + "\x1f" + HexBits(g.maxValue) + "\x1f" + HexBits(g.target) +
                    "\x1f" + HexBits(g.targetY) + "\x1f" + g.unit + "\x1e";
    for (const GraphPoint& p : g.points)
        s += HexBits(p.x) + "\x1f" + HexBits(p.y) + "\x1f" + HexBits(p.value) + "\x1f" + (p.overTarget ? "1" : "0") + "\x1e";
    return s;
}
// Lines joined by '\n', with each run of "Possible leak:" lines sorted (std::sort's order of equal growth is open).
std::string SortedLeaks(const std::string& text) {
    std::vector<std::string> lines;
    size_t a = 0;
    for (size_t i = 0; i < text.size(); ++i)
        if (text[i] == '\n') { lines.push_back(text.substr(a, i - a)); a = i + 1; }
    for (size_t i = 0; i < lines.size();) {
        size_t j = i;
        while (j < lines.size() && lines[j].compare(0, 15, "Possible leak: ") == 0) ++j;
        if (j > i) { std::sort(lines.begin() + (long)i, lines.begin() + (long)j); i = j; } else ++i;
    }
    std::string o;
    for (const auto& l : lines) o += l + "\n";
    return o;
}
double OddMs(InputRandom& r) {
    switch (r.Below(30)) {
    case 0: return std::numeric_limits<double>::quiet_NaN();
    case 1: return std::numeric_limits<double>::infinity();
    case 2: return 1e300;
    case 3: return -2.0;
    case 4: return 0.0;
    default: break;
    }
    return double(r.Below(1u << 20)) / 16384.0;
}
uint64_t Big(InputRandom& r, uint32_t small) {
    if (r.Below(25) == 0) return r.Next();
    return r.Below(small);
}

}  // namespace

int main() {
    InputRandom rnd(0x5eed51a7);
    int bad = 0, n = 0, frames = 0;
    long long overlayLines = 0, leakLines = 0, spikeLines = 0;
    for (int session = 0; session < 400; ++session) {
        const size_t histFrames = rnd.Below(4) == 0 ? rnd.Below(4) : 240;
        const size_t frameCap = 1 + rnd.Below(300);
        const int memHist = 1 + (int)rnd.Below(200);
        RenderStatsCollector rc(histFrames);
        FrameHistory fhist(frameCap);
        MemoryTracker mem(memHist);
        DebugStatsOverlay overlay;
        const uint64_t h = okay_debug_render_new(histFrames, frameCap, memHist);
        std::vector<std::string> extra;
        std::vector<int> cats;
        // Now and then a run of growing frames first, so the leak warnings have a window to look at.
        if (rnd.Below(3) == 0) {
            const std::string names[2] = {"leaky", "steady"};
            int ids[2];
            for (int k = 0; k < 2; ++k) {
                ids[k] = mem.Category(names[k]);
                okay_debug_render_category(h, CBytes(names[k]), names[k].size());
                cats.push_back(ids[k]);
            }
            const uint32_t warm = 110 + rnd.Below(60);
            for (uint32_t f = 0; f < warm; ++f) {
                for (int k = 0; k < 2; ++k) {
                    if (rnd.Below(3) == 0) continue;
                    const int64_t b = (int64_t)rnd.Below(1u << 16) * (k == 0 ? 1 : 0) + (k == 0 ? 0 : 4096);
                    mem.Add(ids[k], b, 1);
                    okay_debug_render_memory(h, 0, ids[k], b, 1);
                }
                mem.EndFrame();
                okay_debug_render_memory_end(h);
            }
        }
        const uint32_t steps = 30 + rnd.Below(250);
        for (uint32_t step = 0; step < steps; ++step) {
            const uint32_t op = rnd.Below(50);
            if (op < 3) { rc.BeginFrame(); okay_debug_render_begin(h); }
            else if (op < 6) { rc.EndFrame(); okay_debug_render_end(h); ++frames; }
            else if (op < 14) {
                const uint64_t t = Big(rnd, 5000);
                const uint64_t v = Big(rnd, 9000);
                const uint32_t k = rnd.Below(5) == 0 ? (uint32_t)rnd.Next() : rnd.Below(4);
                rc.DrawCall(t, v, k);
                okay_debug_render_draw(h, t, v, k);
            } else if (op == 14) { rc.Dispatch(); okay_debug_render_dispatch(h); }
            else if (op < 20) {
                const int kind = (int)rnd.Below(4);
                const uint64_t id = rnd.Below(3) == 0 ? ~0ull : rnd.Below(4);
                if (kind == 0) rc.BindMaterial(id); else if (kind == 1) rc.BindShader(id);
                else if (kind == 2) rc.BindTexture(id); else rc.BindRenderTarget(id);
                okay_debug_render_bind(h, kind, id);
            } else if (op < 23) {
                const bool created = rnd.Below(3) != 0;
                const uint64_t b = Big(rnd, 1u << 26);
                if (op == 21) { if (created) rc.MeshCreated(b); else rc.MeshDestroyed(b); okay_debug_render_mesh(h, created, b); }
                else { if (created) rc.TextureCreated(b); else rc.TextureDestroyed(b); okay_debug_render_texture(h, created, b); }
            } else if (op == 23) { const uint64_t b = Big(rnd, 1u << 20); rc.Upload(b); okay_debug_render_upload(h, b); }
            else if (op == 24) { const uint64_t b = Big(rnd, 1u << 20); rc.Readback(b); okay_debug_render_readback(h, b); }
            else if (op == 25) { const uint32_t u = rnd.Below(9); rc.UniformSets(u); okay_debug_render_uniforms(h, u); }
            else if (op == 26) { const double g = OddMs(rnd); rc.SetGpuMs(g); okay_debug_render_gpu(h, g); }
            else if (op == 27 && rnd.Below(6) == 0) { rc.Reset(); okay_debug_render_reset(h); }
            else if (op < 33) {
                FrameRecord rec;
                rec.totalMs = OddMs(rnd);
                if (rec.totalMs != rec.totalMs) rec.totalMs = 16.0;   // NaN frame times: std::sort is undefined on them
                rec.cpuMs = OddMs(rnd);
                rec.gpuMs = rnd.Below(2) == 0 ? 0.0 : OddMs(rnd);
                fhist.Push(rec);
                okay_debug_render_frame(h, rec.totalMs, rec.cpuMs, rec.gpuMs);
            } else if (op < 37) {
                if (cats.empty() || rnd.Below(6) == 0) {
                    const std::string name = std::string("cat") + std::to_string(rnd.Below(6));
                    const int a = mem.Category(name);
                    const int b = okay_debug_render_category(h, CBytes(name), name.size());
                    ++n;
                    if (!SameIntShown(a, b, "category", session)) ++bad;
                    cats.push_back(a);
                }
                const int c = cats[rnd.Below((uint32_t)cats.size())];
                const int64_t bytes = (int64_t)rnd.Below(1u << 24);
                const int64_t count = (int64_t)rnd.Below(5);
                const int o = rnd.Below(3) == 0 ? 1 : 0;
                if (o == 0) mem.Add(c, bytes, count); else mem.Remove(c, bytes, count);
                okay_debug_render_memory(h, o, c, bytes, count);
            } else if (op < 39) { mem.EndFrame(); okay_debug_render_memory_end(h); }
            else if (op == 39) {
                DebugStatsOverlay::Options& o = overlay.GetOptions();
                o.showFps = rnd.Below(4) != 0;
                o.showFrameTime = rnd.Below(4) != 0;
                o.showCpuGpu = rnd.Below(4) != 0;
                o.showMemory = rnd.Below(4) != 0;
                o.showLeakWarning = rnd.Below(4) != 0;
                o.showRender = rnd.Below(4) != 0;
                o.showSpikes = rnd.Below(2) == 0;
                o.smoothFrames = RandInt(rnd, -2, 60);
                o.topCategories = RandInt(rnd, -1, 6);
                o.spikeFactor = rnd.Below(2) == 0 ? 2.0 : 1.5;
                o.graphPoints = rnd.Below(200);
                o.graphMaxMs = rnd.Below(3) == 0 ? 50.0 : 0.0;
                o.targetMs = rnd.Below(4) == 0 ? 0.0 : (rnd.Below(2) == 0 ? 1000.0 / 60.0 : 33.3);
                const std::string t = std::string(o.showFps ? "1" : "0") + "\x1f" + (o.showFrameTime ? "1" : "0") + "\x1f" +
                                      (o.showCpuGpu ? "1" : "0") + "\x1f" + (o.showMemory ? "1" : "0") + "\x1f" +
                                      (o.showLeakWarning ? "1" : "0") + "\x1f" + (o.showRender ? "1" : "0") + "\x1f" +
                                      (o.showSpikes ? "1" : "0") + "\x1f" + std::to_string(o.smoothFrames) + "\x1f" +
                                      std::to_string(o.topCategories) + "\x1f" + std::to_string(DBits(o.spikeFactor)) + "\x1f" +
                                      std::to_string(o.graphPoints) + "\x1f" + std::to_string(DBits(o.graphMaxMs)) + "\x1f" +
                                      std::to_string(DBits(o.targetMs));
                okay_debug_render_options(h, CBytes(t), t.size());
            } else if (op == 40) {
                overlay.ClearLines();
                extra.clear();
                const uint32_t k = rnd.Below(3);
                for (uint32_t i = 0; i < k; ++i) {
                    const std::string line = rnd.Below(3) == 0 ? std::string() : "Bullets: " + std::to_string(rnd.Below(99));
                    extra.push_back(line);
                    overlay.AddLine([line] { return line; });
                }
                std::string t;
                for (const auto& l : extra) t += l + "\x1e";
                okay_debug_render_extra(h, CBytes(t), t.size());
            } else {
                // the reading side: stats texts, history, and the overlay with random sources
                n += 3;
                if (!SameTextShown(StatsText(rc.Current()), CBufferText([&](uint8_t* o, uint64_t room) {
                        return okay_debug_render_current(h, o, room);
                    }), "current", session)) ++bad;
                if (!SameTextShown(StatsText(rc.Last()), CBufferText([&](uint8_t* o, uint64_t room) {
                        return okay_debug_render_last(h, o, room);
                    }), "last", session)) ++bad;
                const size_t maxF = rnd.Below(4) == 0 ? 0 : rnd.Below(10);
                std::string hist;
                for (const GpuFrameStats& s : rc.History(maxF)) hist += s.ToJson() + "\n";
                if (!SameTextShown(hist, CBufferText([&](uint8_t* o, uint64_t room) {
                        return okay_debug_render_history(h, maxF, o, room);
                    }), "history", session)) ++bad;
                const bool useF = rnd.Below(5) != 0;
                const bool useM = rnd.Below(5) != 0;
                const bool useR = rnd.Below(5) != 0;
                const bool detailed = rnd.Below(2) == 0;
                overlay.SetSources(useF ? &fhist : nullptr, useM ? &mem : nullptr, useR ? &rc : nullptr);
                std::string want;
                for (const std::string& l : overlay.BuildLines(detailed)) {
                    want += l + "\n";
                    ++overlayLines;
                    if (l.compare(0, 15, "Possible leak: ") == 0) ++leakLines;
                    if (l.compare(0, 8, "Spikes: ") == 0 && l.compare(0, 9, "Spikes: 0") != 0) ++spikeLines;
                }
                const std::string got = CBufferText([&](uint8_t* o, uint64_t room) {
                    return okay_debug_render_lines(h, detailed, useF, useM, useR, o, room);
                });
                n += 3;
                if (!SameTextShown(SortedLeaks(want), SortedLeaks(got), "overlay lines", session)) ++bad;
                if (!SameTextShown(GraphText(overlay.BuildFrameGraph()), CBufferText([&](uint8_t* o, uint64_t room) {
                        return okay_debug_render_frame_graph(h, useF, o, room);
                    }), "frame graph", session)) ++bad;
                if (!SameTextShown(GraphText(overlay.BuildMemoryGraph()), CBufferText([&](uint8_t* o, uint64_t room) {
                        return okay_debug_render_memory_graph(h, useM, o, room);
                    }), "memory graph", session)) ++bad;
            }
        }
        okay_debug_render_free(h);
    }
    ReportCount("stats sessions", n, bad);
    std::printf("frames ended: %d, overlay lines: %lld (leak warnings %lld, spike counts above 0 %lld)\n", frames,
                overlayLines, leakLines, spikeLines);

    bad = 0;
    n = 0;
    for (int i = 0; i < 40000; ++i, ++n) {
        static const uint64_t edges[] = {9999, 10000, 999949, 999950, 999999, 1000000, 9999999999ull, ~0ull};
        uint64_t v = rnd.Below(2000000);
        if (i < 8) v = edges[i];
        else if (rnd.Below(4) == 0) {
            const uint64_t big = rnd.Next();
            v = big >> rnd.Below(64);
        }
        const std::string got = CBufferText([&](uint8_t* o, uint64_t room) { return okay_debug_render_format_count(v, o, room); });
        bool ok = SameTextShown(DebugStatsOverlay::FormatCount(v), got, "format count", i);
        const int w = RandInt(rnd, -2, 70000), hh = RandInt(rnd, -2, 70000), bpp = RandInt(rnd, -1, 16), layers = RandInt(rnd, -1, 4);
        const bool mips = rnd.Below(2) == 0;
        ok = SameIntShown((long long)GpuFrameStats::EstimateTextureBytes(w, hh, bpp, mips, layers),
                          (long long)okay_debug_render_estimate(w, hh, bpp, mips, layers), "estimate", i) && ok;
        if (!ok) ++bad;
    }
    ReportCount("counts and estimates", n, bad);

    if (TimingWanted()) {
        FrameHistory fh2(600);
        MemoryTracker m2(600);
        RenderStatsCollector r2;
        DebugStatsOverlay ov;
        const uint64_t h = okay_debug_render_new(240, 600, 600);
        for (int i = 0; i < 600; ++i) {
            FrameRecord rec;
            rec.totalMs = 16.0 + (i % 7);
            rec.cpuMs = 9.0;
            fh2.Push(rec);
            okay_debug_render_frame(h, rec.totalMs, 9.0, 0.0);
        }
        ov.SetSources(&fh2, &m2, &r2);
        std::string room(1 << 16, '\0');
        const double c = BestSeconds([&] { for (int k = 0; k < 50; ++k) (void)ov.BuildLines(true); });
        const double o = BestSeconds([&] {
            for (int k = 0; k < 50; ++k) okay_debug_render_lines(h, true, true, true, true, reinterpret_cast<uint8_t*>(&room[0]), room.size());
        });
        TimingLine("overlay lines", c, o, 50, "build");
        okay_debug_render_free(h);
    }
    std::printf("%s\n", DifferTotal() == 0 ? "identical" : "DIFFERENT");
    return DifferTotal() == 0 ? 0 : 1;
}
