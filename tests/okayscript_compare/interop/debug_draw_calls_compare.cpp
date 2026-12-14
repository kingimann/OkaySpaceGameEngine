// The frame debugger's capture model (engine/src/Debug/DrawCallRecorder.cpp: okay::DrawCallRecorder) against the
// OkayScript port (okayscript/engine/debug/draw_calls.okay through draw_calls_c.okay, compiled with `okayscript build
// --emit obj` and linked here). Random sessions on both: capture requests, cancels and clears, frames begun and ended,
// calls of every kind recorded (texts from small pools so filters and switches match, JSON escapes, extra pairs, huge
// counts), the call limit changed (truncation), breaks set and stepped, replay on and off; after each step the status,
// counts, frame, break, executed count, current index and replay's skip answers, and now and then random filters'
// orders, both summaries' text, and the JSON and text exports (with and without a filter). Every answer: the same text.
// Our own code.
#include "c_abi.hpp"

#include "okay/Debug/DrawCallRecorder.hpp"
#include "../../../engine/src/Debug/DrawCallRecorder.cpp"

#include "compare_util.hpp"

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

extern "C" {
OKAY_C uint64_t okay_debug_draws_new(uint64_t maxCalls);
OKAY_C void okay_debug_draws_free(uint64_t h);
OKAY_C void okay_debug_draws_request(uint64_t h);
OKAY_C void okay_debug_draws_cancel(uint64_t h);
OKAY_C void okay_debug_draws_clear(uint64_t h);
OKAY_C int32_t okay_debug_draws_status(uint64_t h);
OKAY_C void okay_debug_draws_max_calls(uint64_t h, uint64_t n);
OKAY_C void okay_debug_draws_begin(uint64_t h, uint64_t frame);
OKAY_C void okay_debug_draws_end(uint64_t h);
OKAY_C int32_t okay_debug_draws_record(uint64_t h, const uint8_t* c, uint64_t nc);
OKAY_C bool okay_debug_draws_skip(uint64_t h, uint32_t order);
OKAY_C uint64_t okay_debug_draws_count(uint64_t h);
OKAY_C uint64_t okay_debug_draws_frame(uint64_t h);
OKAY_C bool okay_debug_draws_truncated(uint64_t h);
OKAY_C void okay_debug_draws_set_break(uint64_t h, int32_t n);
OKAY_C int32_t okay_debug_draws_break_after(uint64_t h);
OKAY_C bool okay_debug_draws_forward(uint64_t h);
OKAY_C bool okay_debug_draws_back(uint64_t h);
OKAY_C uint64_t okay_debug_draws_executed(uint64_t h);
OKAY_C int32_t okay_debug_draws_current(uint64_t h);
OKAY_C void okay_debug_draws_replay(uint64_t h, bool on);
OKAY_C uint64_t okay_debug_draws_filter(uint64_t h, const uint8_t* f, uint64_t nf, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_draws_summary(uint64_t h, bool executedOnly, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_draws_export_json(uint64_t h, const uint8_t* f, uint64_t nf, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_draws_export_text(uint64_t h, const uint8_t* f, uint64_t nf, uint8_t* out, uint64_t room);
}

namespace {

using namespace okay;

std::string Pick(InputRandom& r, std::initializer_list<const char*> v) {
    const uint32_t i = r.Below((uint32_t)v.size());
    return *(v.begin() + i);
}
std::string Sep() { return "\x1f"; }
std::string B(bool b) { return b ? "1" : "0"; }

uint64_t Huge(InputRandom& r, uint64_t small) {
    if (r.Below(30) == 0) return r.Next();
    return r.Below((uint32_t)small);
}
DrawCallRecord RandomCall(InputRandom& r) {
    DrawCallRecord c;
    c.kind = (DrawCallKind)r.Below(7);
    c.name = Pick(r, {"Crate", "crate", "Tree \"big\"", "", "Sky\\box", "Line\nTwo", "\xc3\xa9t\xc3\xa9"});
    c.pass = Pick(r, {"Opaque", "Shadows", "", "Post"});
    c.objectPath = Pick(r, {"World/Props/Crate", "", "World/Tree"});
    c.material = Pick(r, {"Wood", "Bark", "", "wood"});
    c.mesh = Pick(r, {"Cube", "", "Tree", "Quad"});
    c.renderTarget = Pick(r, {"", "", "Shadow", "HDR"});
    c.shaderState.shader = Pick(r, {"Lit", "Unlit", "", "Depth"});
    c.shaderState.blend = Pick(r, {"opaque", "alpha", "additive", "\t"});
    c.shaderState.depthTest = r.Below(2) == 0;
    c.shaderState.depthWrite = r.Below(2) == 0;
    c.shaderState.cullBack = r.Below(2) == 0;
    c.shaderState.wireframe = r.Below(5) == 0;
    const uint32_t nx = r.Below(3);
    for (uint32_t i = 0; i < nx; ++i) {
        std::string k = Pick(r, {"color", "tint", "\x01"});
        std::string v = Pick(r, {"1,0,0", "", "\"q\""});
        c.shaderState.extra.push_back({k, v});
    }
    c.viewport.x = RandInt(r, -5, 100);
    c.viewport.y = RandInt(r, -5, 100);
    c.viewport.width = RandInt(r, 0, 1920);
    c.viewport.height = RandInt(r, 0, 1080);
    c.vertexCount = (uint32_t)Huge(r, 5000);
    c.indexCount = (uint32_t)Huge(r, 9000);
    c.instanceCount = (uint32_t)(r.Below(6) == 0 ? 0 : Huge(r, 40));
    c.triangleCount = Huge(r, 100000);
    c.groupsX = (uint32_t)r.Below(64);
    c.groupsY = (uint32_t)r.Below(8);
    c.groupsZ = (uint32_t)r.Below(2);
    return c;
}
std::string CallText(const DrawCallRecord& c) {
    std::string s = std::to_string((int)c.kind) + Sep() + c.name + Sep() + c.pass + Sep() + c.objectPath + Sep() + c.material +
                    Sep() + c.mesh + Sep() + c.renderTarget + Sep() + c.shaderState.shader + Sep() + c.shaderState.blend + Sep() +
                    B(c.shaderState.depthTest) + Sep() + B(c.shaderState.depthWrite) + Sep() + B(c.shaderState.cullBack) + Sep() +
                    B(c.shaderState.wireframe) + Sep();
    for (const auto& kv : c.shaderState.extra) s += kv.first + "\x1c" + kv.second + "\x1d";
    s += Sep() + std::to_string(c.viewport.x) + Sep() + std::to_string(c.viewport.y) + Sep() + std::to_string(c.viewport.width) +
         Sep() + std::to_string(c.viewport.height) + Sep() + std::to_string(c.vertexCount) + Sep() + std::to_string(c.indexCount) +
         Sep() + std::to_string(c.instanceCount) + Sep() + std::to_string(c.triangleCount) + Sep() + std::to_string(c.groupsX) +
         Sep() + std::to_string(c.groupsY) + Sep() + std::to_string(c.groupsZ);
    return s;
}
DrawCallFilter RandomFilter(InputRandom& r) {
    DrawCallFilter f;
    f.text = r.Below(3) == 0 ? std::string() : Pick(r, {"cr", "CRATE", "o", "Wood", "\xc3\xa9", "hdr", "x"});
    f.caseSensitive = r.Below(2) == 0;
    f.kindMask = r.Below(3) == 0 ? ~0u : (uint32_t)(r.Next() >> 32);
    if (r.Below(4) == 0) f.pass = Pick(r, {"Opaque", "Post"});
    if (r.Below(4) == 0) f.material = Pick(r, {"Wood", "Bark"});
    if (r.Below(5) == 0) f.mesh = Pick(r, {"Cube", "Tree"});
    if (r.Below(5) == 0) f.shader = Pick(r, {"Lit", "Depth"});
    f.minTriangles = r.Below(4) == 0 ? r.Below(60000) : 0;
    f.executedOnly = r.Below(3) == 0;
    return f;
}
// The filter as draw_calls_c.okay reads it.
std::string FilterText(const DrawCallFilter& f) {
    return f.text + Sep() + B(f.caseSensitive) + Sep() + std::to_string(f.kindMask) + Sep() + f.pass + Sep() + f.material + Sep() +
           f.mesh + Sep() + f.shader + Sep() + std::to_string(f.minTriangles) + Sep() + B(f.executedOnly);
}

}  // namespace

int main() {
    InputRandom rnd(0xd4a3c0de);
    int bad = 0, n = 0, calls = 0, truncated = 0, exports = 0;
    for (int session = 0; session < 800; ++session) {
        const size_t maxCalls = rnd.Below(4) == 0 ? rnd.Below(6) : 100000;
        DrawCallRecorder cpp(maxCalls);
        const uint64_t h = okay_debug_draws_new(maxCalls);
        uint64_t frame = rnd.Below(5);
        const uint32_t steps = 20 + rnd.Below(120);
        for (uint32_t step = 0; step < steps; ++step) {
            const uint32_t op = rnd.Below(40);
            if (op < 2) { cpp.RequestCapture(); okay_debug_draws_request(h); }
            else if (op == 2) { cpp.CancelCapture(); okay_debug_draws_cancel(h); }
            else if (op == 3 && rnd.Below(4) == 0) { cpp.ClearCapture(); okay_debug_draws_clear(h); }
            else if (op == 4) { cpp.BeginFrame(frame); okay_debug_draws_begin(h, frame); frame += 1 + rnd.Below(3); }
            else if (op == 5) { cpp.EndFrame(); okay_debug_draws_end(h); }
            else if (op == 6 && rnd.Below(5) == 0) {
                const size_t m = rnd.Below(8);
                cpp.SetMaxCalls(m);
                okay_debug_draws_max_calls(h, m);
            } else if (op < 22) {
                const DrawCallRecord c = RandomCall(rnd);
                const std::string t = CallText(c);
                ++calls;
                ++n;
                if (!SameIntShown(cpp.Record(c), okay_debug_draws_record(h, CBytes(t), t.size()), "record", session)) ++bad;
            } else if (op < 26) {
                const int b = RandInt(rnd, -3, 30);
                cpp.SetBreakAfter(b);
                okay_debug_draws_set_break(h, b);
            } else if (op < 29) {
                ++n;
                if (!SameIntShown(cpp.StepForward(), okay_debug_draws_forward(h), "forward", session)) ++bad;
            } else if (op < 31) {
                ++n;
                if (!SameIntShown(cpp.StepBack(), okay_debug_draws_back(h), "back", session)) ++bad;
            } else if (op == 31) {
                const bool on = rnd.Below(2) == 0;
                if (on) cpp.BeginReplay(); else cpp.EndReplay();
                okay_debug_draws_replay(h, on);
            } else if (op < 35) {
                const DrawCallFilter f = RandomFilter(rnd);
                const std::string ft = FilterText(f);
                std::string want;
                for (uint32_t o : cpp.Filter(f)) want += std::to_string(o) + "\n";
                ++n;
                if (!SameTextShown(want, CBufferText([&](uint8_t* o, uint64_t room) {
                        return okay_debug_draws_filter(h, CBytes(ft), ft.size(), o, room);
                    }), "filter", session)) ++bad;
            } else {
                const bool useFilter = rnd.Below(2) == 0;
                const DrawCallFilter f = RandomFilter(rnd);
                // An empty filter text is "no filter" for the C interface: a filter is sent with a text.
                DrawCallFilter g = f;
                if (useFilter && g.text.empty()) g.text = "o";
                const std::string ft = useFilter ? FilterText(g) : std::string();
                ++exports;
                n += 4;
                if (!SameTextShown(cpp.ExportJson(useFilter ? &g : nullptr), CBufferText([&](uint8_t* o, uint64_t room) {
                        return okay_debug_draws_export_json(h, CBytes(ft), ft.size(), o, room);
                    }), "json", session)) ++bad;
                if (!SameTextShown(cpp.ExportText(useFilter ? &g : nullptr), CBufferText([&](uint8_t* o, uint64_t room) {
                        return okay_debug_draws_export_text(h, CBytes(ft), ft.size(), o, room);
                    }), "text", session)) ++bad;
                for (int e = 0; e < 2; ++e)
                    if (!SameTextShown(cpp.Summarize(e != 0).ToText(), CBufferText([&](uint8_t* o, uint64_t room) {
                            return okay_debug_draws_summary(h, e != 0, o, room);
                        }), "summary", session)) ++bad;
            }
            // the state after every step
            ++n;
            bool ok = SameIntShown((int)cpp.GetStatus(), okay_debug_draws_status(h), "status", session);
            ok = SameIntShown((long long)cpp.Count(), (long long)okay_debug_draws_count(h), "count", session) && ok;
            ok = SameIntShown((long long)cpp.CapturedFrame(), (long long)okay_debug_draws_frame(h), "frame", session) && ok;
            ok = SameIntShown(cpp.Truncated(), okay_debug_draws_truncated(h), "truncated", session) && ok;
            ok = SameIntShown(cpp.BreakAfter(), okay_debug_draws_break_after(h), "break", session) && ok;
            ok = SameIntShown((long long)cpp.ExecutedCount(), (long long)okay_debug_draws_executed(h), "executed", session) && ok;
            ok = SameIntShown(cpp.CurrentIndex(), okay_debug_draws_current(h), "current", session) && ok;
            const uint32_t order = rnd.Below(12);
            ok = SameIntShown(cpp.ShouldSkipDraw(order), okay_debug_draws_skip(h, order), "skip", session) && ok;
            if (!ok) ++bad;
            if (cpp.Truncated()) ++truncated;
        }
        okay_debug_draws_free(h);
    }
    ReportCount("recorder sessions", n, bad);
    std::printf("calls recorded: %d, exports: %d, steps with a truncated capture: %d\n", calls, exports, truncated);

    if (TimingWanted()) {
        DrawCallRecorder cpp;
        const uint64_t h = okay_debug_draws_new(100000);
        cpp.RequestCapture();
        cpp.BeginFrame(1);
        okay_debug_draws_request(h);
        okay_debug_draws_begin(h, 1);
        for (int i = 0; i < 2000; ++i) {
            const DrawCallRecord c = RandomCall(rnd);
            const std::string t = CallText(c);
            cpp.Record(c);
            okay_debug_draws_record(h, CBytes(t), t.size());
        }
        cpp.EndFrame();
        okay_debug_draws_end(h);
        std::string room(1 << 22, '\0');
        const double c = BestSeconds([&] { (void)cpp.ExportJson(); });
        const double o = BestSeconds([&] { okay_debug_draws_export_json(h, nullptr, 0, reinterpret_cast<uint8_t*>(&room[0]), room.size()); });
        TimingLine("json 2000 calls", c, o, 1, "export");
        okay_debug_draws_free(h);
    }
    std::printf("%s\n", DifferTotal() == 0 ? "identical" : "DIFFERENT");
    return DifferTotal() == 0 ? 0 : 1;
}
