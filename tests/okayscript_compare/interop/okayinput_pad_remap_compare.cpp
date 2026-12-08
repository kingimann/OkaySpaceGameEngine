// OkayInput's controller remapping as it runs every frame (okayinput/src/Input.cpp: Input::ProcessStick and
// Input::ProcessTrigger; okayinput/src/PadRemap.cpp: RemapControls, ProcessRemapped, ProcessWithOutputs,
// PadRemapEntry::HasOutputs and PadPointer::Apply) against the OkayScript port (okayscript/engine/okayinput/pad_remap.okay
// through pad_remap_c.okay, compiled with `okayscript build --emit obj` and linked here).
// Random blocks: buttons sent to other buttons, to the triggers, off and to numbers that are no button; swapped and
// inverted sticks; the block's own dead zones, outer zones, curves (also zero and negative), shapes and sensitivities
// on each stick and trigger; buttons sent to keys (any byte) and to mouse buttons (also ones that do not exist); sticks
// sent to four keys or to the mouse; up to three layers held by a button (also by none or a number that is no button).
// Random player settings (the defaults, random ones and odd ones) and random frames (sticks past full, triggers below 0
// and past 1, every button bit, NaN and infinities) and frame times (also zero, negative and long stalls): the same
// fed frame (the same bits), the same keys in the same order, mouse buttons, mouse movement (a NaN there only as a NaN) and layer, from
// RemapControls, ProcessRemapped and ProcessWithOutputs; ProcessStick and ProcessTrigger alone on their own random
// settings; PadPointer::Apply over runs of frames with and without the real mouse moving, in a window and without one.
// The curve is powf. okay.math's float pow is correctly rounded; glibc's (and MinGW's) powf is sometimes one unit in the
// last place off (in the first runs: 11 of 60,000 stick and trigger calls). So the C++ side here computes it in double
// and rounds once, on every platform (as physics_collide_compare does on Windows): the check stays exact, and the
// engine's C++ with the C library's powf can differ from the port in that last bit. Our own code.
#include "c_abi.hpp"

#include <cctype>
#include <cmath>
#include "okay/Math/Vec2.hpp"
#include "okay/Math/Mathf.hpp"
#include "okay/Input/Input.hpp"
#include "okay/Input/Haptics.hpp"
#include "okay/Input/InputHost.hpp"
namespace std {
inline float OkayTestPow(float x, float y) { return float(std::pow(double(x), double(y))); }
}  // namespace std
#define pow OkayTestPow
#include "../../../okayinput/src/Input.cpp"
#undef pow
#include "../../../okayinput/src/PadRemap.cpp"
#include "../../../okayinput/src/DeviceModel.cpp"
#include "../../../okayinput/src/InputHost.cpp"
#include "../../../okayinput/src/GamepadInfo.cpp"
#include "../../../okayinput/src/Haptics.cpp"

#include "compare_util.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <vector>

using namespace okay;

namespace {
struct V2C { float x, y; };
struct AxisC { bool hasInner, hasOuter, hasCurve, hasShape; float inner, outer, curve, sensitivity; int32_t shape; };
struct PadOutC { uint8_t kind; uint8_t key; int32_t mouse; };
struct StickOutC { uint8_t kind; uint8_t keys[4]; float speed; };
struct EntryC {
    int32_t target[17];
    bool swapSticks;
    bool invert[4];
    AxisC stick[2], trigger[2];
    PadOutC out[17];
    StickOutC stickOut[2];
};
struct LayerC {
    int32_t hold;
    bool set[17];
    int32_t target[17];
    PadOutC out[17];
    bool stickSet[2];
    StickOutC stick[2];
};
struct FrameC { V2C left, right; float lt, rt; uint32_t mask; };
struct EmitC { FrameC fed; uint32_t mouse; V2C mouseMove; int32_t layer; int32_t keyCount; uint8_t keys[32]; };
struct PointerC { V2C offset, lastSystem; bool seen; };
static_assert(sizeof(EntryC) == 332 && sizeof(LayerC) == 256 && sizeof(EmitC) == 80 && sizeof(FrameC) == 28 &&
              sizeof(PointerC) == 20, "pad_remap.okay's structs have these layouts");
static_assert(sizeof(Input::StickSettings) == 16 && sizeof(Input::TriggerSettings) == 12 &&
              sizeof(Input::PadSettings) == 44 && Input::PadButtonCount == 17 && Input::PadLT == 14 && Input::PadRT == 15,
              "pad_remap.okay's StickSettings, TriggerSettings and PadSettings are laid out as Input's");
}  // namespace

extern "C" {
OKAY_C V2C okay_input_pad_process_stick(V2C raw, Input::StickSettings s);
OKAY_C float okay_input_pad_process_trigger(float raw, Input::TriggerSettings s);
OKAY_C bool okay_input_pad_has_outputs(const EntryC* e, uint64_t layerCount);
OKAY_C void okay_input_pad_remap_controls(const EntryC* e, FrameC raw, FrameC* out);
OKAY_C void okay_input_pad_process_remapped(const EntryC* e, const LayerC* layers, uint64_t n,
                                            const Input::PadSettings* player, FrameC raw, FrameC* out);
OKAY_C void okay_input_pad_process_with_outputs(const EntryC* e, const LayerC* layers, uint64_t n,
                                                const Input::PadSettings* player, FrameC raw, float dt, EmitC* out);
OKAY_C V2C okay_input_pad_pointer_apply(PointerC* p, V2C system, V2C move, float w, float h);
}

namespace {

float Odd(InputRandom& r, float lo, float hi) { return RandomOdd(r, lo, hi, 1e30f, true); }

// Usually in lo..hi; one time in 8 one of the odd values.
float Mostly(InputRandom& r, float lo, float hi) {
    if (r.Below(8) == 0) return Odd(r, lo, hi);
    return RandIn(r, lo, hi);
}

int RandTarget(InputRandom& r, int b) {
    if (r.Below(3) != 0) return b;
    const uint32_t k = r.Below(10);
    if (k == 0) return -1;
    if (k == 1) return 17 + (int)r.Below(3);
    if (k == 2) return -2;
    return (int)r.Below(17);
}

PadOutput RandOut(InputRandom& r, uint32_t often) {
    if (r.Below(often) != 0) return PadOutput();
    if (r.Below(2) == 0) return PadOutput::Key((char)(uint8_t)r.Below(256));
    return PadOutput::Mouse((int)r.Below(8) - 1);
}

StickOutput RandStickOut(InputRandom& r) {
    StickOutput s;
    const uint32_t k = r.Below(5);
    if (k < 2) return s;
    s.kind = k == 2 ? StickOutKind::Keys : StickOutKind::Mouse;
    for (char& c : s.keys) c = r.Below(5) == 0 ? (char)0 : (char)(uint8_t)r.Below(256);
    s.speed = Mostly(r, 50, 10000);
    return s;
}

RemapAxisShape RandAxis(InputRandom& r) {
    RemapAxisShape a;
    if (r.Below(3) == 0) return a;
    a.hasInner = r.Below(2) == 0;
    a.hasOuter = r.Below(2) == 0;
    a.hasCurve = r.Below(2) == 0;
    a.hasShape = r.Below(2) == 0;
    a.inner = Mostly(r, -0.1f, 1.0f);
    a.outer = Mostly(r, -0.1f, 1.2f);
    a.curve = r.Below(4) == 0 ? 1.0f : Mostly(r, -0.5f, 5.0f);
    a.sensitivity = r.Below(2) == 0 ? 1.0f : Mostly(r, 0.0f, 5.0f);
    a.shape = r.Below(2) == 0 ? Input::StickSettings::Shape::Radial : Input::StickSettings::Shape::Axial;
    return a;
}

void RandEntry(InputRandom& r, PadRemapEntry& e) {
    const bool outputs = r.Below(3) == 0;
    for (int b = 0; b < 17; ++b) e.target[b] = RandTarget(r, b);
    e.swapSticks = r.Below(4) == 0;
    for (bool& v : e.invert) v = r.Below(4) == 0;
    for (RemapAxisShape& a : e.stick) a = RandAxis(r);
    for (RemapAxisShape& a : e.trigger) a = RandAxis(r);
    if (outputs) {
        for (PadOutput& o : e.out) o = RandOut(r, 4);
        for (StickOutput& s : e.stickOut) s = RandStickOut(r);
        for (uint32_t i = 0, n = r.Below(4); i < n; ++i) {
            RemapLayer l;
            l.hold = r.Below(6) == 0 ? (int)r.Below(22) - 2 : (int)r.Below(17);
            for (int b = 0; b < 17; ++b) {
                l.set[b] = r.Below(3) == 0;
                l.target[b] = RandTarget(r, b);
                l.out[b] = RandOut(r, 3);
            }
            for (int s = 0; s < 2; ++s) {
                l.stickSet[s] = r.Below(3) == 0;
                l.stick[s] = RandStickOut(r);
            }
            e.layers.push_back(l);
        }
    }
}

PadOutC OutC(const PadOutput& o) { return PadOutC{(uint8_t)o.kind, (uint8_t)o.key, o.mouse}; }
StickOutC StickC(const StickOutput& s) {
    StickOutC c{};
    c.kind = (uint8_t)s.kind;
    for (int k = 0; k < 4; ++k) c.keys[k] = (uint8_t)s.keys[k];
    c.speed = s.speed;
    return c;
}
AxisC AxisOf(const RemapAxisShape& a) {
    return AxisC{a.hasInner, a.hasOuter, a.hasCurve, a.hasShape, a.inner, a.outer, a.curve, a.sensitivity, (int32_t)a.shape};
}

void ToC(const PadRemapEntry& e, EntryC& c, std::vector<LayerC>& layers) {
    std::memset(&c, 0, sizeof c);
    for (int b = 0; b < 17; ++b) { c.target[b] = e.target[b]; c.out[b] = OutC(e.out[b]); }
    c.swapSticks = e.swapSticks;
    for (int k = 0; k < 4; ++k) c.invert[k] = e.invert[k];
    for (int k = 0; k < 2; ++k) {
        c.stick[k] = AxisOf(e.stick[k]);
        c.trigger[k] = AxisOf(e.trigger[k]);
        c.stickOut[k] = StickC(e.stickOut[k]);
    }
    layers.clear();
    for (const RemapLayer& l : e.layers) {
        LayerC lc;
        std::memset(&lc, 0, sizeof lc);
        lc.hold = l.hold;
        for (int b = 0; b < 17; ++b) { lc.set[b] = l.set[b]; lc.target[b] = l.target[b]; lc.out[b] = OutC(l.out[b]); }
        for (int s = 0; s < 2; ++s) { lc.stickSet[s] = l.stickSet[s]; lc.stick[s] = StickC(l.stick[s]); }
        layers.push_back(lc);
    }
}

Input::StickSettings RandStick(InputRandom& r) {
    Input::StickSettings s;
    if (r.Below(3) == 0) return s;
    s.shape = r.Below(2) == 0 ? Input::StickSettings::Shape::Radial : Input::StickSettings::Shape::Axial;
    s.deadZone = Mostly(r, -0.1f, 1.0f);
    s.outerZone = Mostly(r, 0.0f, 1.2f);
    s.curve = r.Below(3) == 0 ? 1.0f : Mostly(r, -0.5f, 5.0f);
    return s;
}
Input::TriggerSettings RandTrigger(InputRandom& r) {
    Input::TriggerSettings s;
    if (r.Below(3) == 0) return s;
    s.deadZone = Mostly(r, -0.1f, 1.0f);
    s.threshold = Mostly(r, -0.1f, 1.1f);
    s.curve = r.Below(3) == 0 ? 1.0f : Mostly(r, -0.5f, 5.0f);
    return s;
}

PadRawFrame RandFrame(InputRandom& r) {
    PadRawFrame f;
    f.left.x = Mostly(r, -1.3f, 1.3f);
    f.left.y = Mostly(r, -1.3f, 1.3f);
    f.right.x = Mostly(r, -1.3f, 1.3f);
    f.right.y = Mostly(r, -1.3f, 1.3f);
    f.lt = r.Below(8) == 0 ? 0.5f : Mostly(r, -0.2f, 1.2f);   // exactly half: the edge of "pressed past half"
    f.rt = r.Below(8) == 0 ? 0.5f : Mostly(r, -0.2f, 1.2f);
    f.mask = r.Below(6) == 0 ? (uint32_t)r.Next() : r.Below(1u << 17);
    return f;
}
FrameC FrameOf(const PadRawFrame& f) { return FrameC{{f.left.x, f.left.y}, {f.right.x, f.right.y}, f.lt, f.rt, f.mask}; }

bool SameFrame(const PadFedFrame& a, const FrameC& b, const char* what, int i) {
    bool ok = SameBits(a.left.x, b.left.x, what, i);
    ok = SameBits(a.left.y, b.left.y, what, i) && ok;
    ok = SameBits(a.right.x, b.right.x, what, i) && ok;
    ok = SameBits(a.right.y, b.right.y, what, i) && ok;
    ok = SameBits(a.lt, b.lt, what, i) && ok;
    ok = SameBits(a.rt, b.rt, what, i) && ok;
    return SameIntShown(a.mask, b.mask, what, i) && ok;
}
bool SameRaw(const PadRawFrame& a, const FrameC& b, const char* what, int i) {
    PadFedFrame f;
    f.left = a.left;
    f.right = a.right;
    f.lt = a.lt;
    f.rt = a.rt;
    f.mask = a.mask;
    return SameFrame(f, b, what, i);
}

void CompareSettings() {
    InputRandom r(0x5E77u);
    int compared = 0, bad = 0;
    for (int i = 0; i < 60000; ++i) {
        const Input::StickSettings s = RandStick(r);
        const Input::TriggerSettings t = RandTrigger(r);
        const float x = Mostly(r, -1.3f, 1.3f);
        const float y = Mostly(r, -1.3f, 1.3f);
        const float pull = Mostly(r, -0.2f, 1.2f);
        ++compared;
        const Vec2 c = Input::ProcessStick(Vec2{x, y}, s);
        const V2C o = okay_input_pad_process_stick(V2C{x, y}, s);
        bool ok = SameBits(c.x, o.x, "process stick", i) && SameBits(c.y, o.y, "process stick", i);
        ok = SameBits(Input::ProcessTrigger(pull, t), okay_input_pad_process_trigger(pull, t), "process trigger", i) && ok;
        if (!ok) ++bad;
    }
    ReportCount("sticks and triggers", compared, bad);
}

void CompareBlocks() {
    InputRandom r(0x9AD5u);
    int compared = 0, bad = 0, withOutputs = 0, inLayer = 0, keys = 0, mice = 0, moves = 0;
    std::vector<LayerC> layers;
    for (int i = 0; i < 30000; ++i) {
        PadRemapEntry e;
        RandEntry(r, e);
        EntryC ec;
        ToC(e, ec, layers);
        Input::PadSettings player;
        if (r.Below(2) == 0) {
            player.left = RandStick(r);
            player.right = RandStick(r);
            player.triggers = RandTrigger(r);
        }
        const LayerC* lp = layers.empty() ? nullptr : layers.data();
        for (int f = 0; f < 4; ++f) {
            const PadRawFrame raw = RandFrame(r);
            const uint32_t dtKind = r.Below(6);
            const float dt = dtKind == 0 ? 0.25f : dtKind < 3 ? Odd(r, -0.1f, 0.6f) : RandIn(r, 0.0f, 0.05f);
            ++compared;
            bool ok = SameIntShown(e.HasOutputs(), okay_input_pad_has_outputs(&ec, layers.size()), "has outputs", i);
            const PadRawFrame cr = RemapControls(e, raw);
            FrameC orc;
            okay_input_pad_remap_controls(&ec, FrameOf(raw), &orc);
            ok = SameRaw(cr, orc, "remap controls", i) && ok;
            const PadFedFrame cf = ProcessRemapped(e, player, raw);
            FrameC of;
            okay_input_pad_process_remapped(&ec, lp, layers.size(), &player, FrameOf(raw), &of);
            ok = SameFrame(cf, of, "process remapped", i) && ok;
            const PadEmitFrame ce = ProcessWithOutputs(e, player, raw, dt);
            EmitC oe;
            okay_input_pad_process_with_outputs(&ec, lp, layers.size(), &player, FrameOf(raw), dt, &oe);
            ok = SameFrame(ce.fed, oe.fed, "outputs fed", i) && ok;
            ok = SameIntShown(ce.mouse, oe.mouse, "outputs mouse", i) && ok;
            // Mouse movement: the same bits, but a NaN only as a NaN. A NaN made here (0 times an infinite speed,
            // or infinities that cancel) has the CPU's sign (x86-64 sets it, AArch64 does not), and g++ on AArch64 writes
            // `y -= v * step` as y + (-(v * step)), which flips that NaN's sign; the port subtracts. IEEE 754 does
            // not give a NaN's sign here, so neither is wrong (design note: "its sign is not the source's choice").
            ok = SameFloat(ce.mouseMove.x, oe.mouseMove.x, "outputs move", i, true) && ok;
            ok = SameFloat(ce.mouseMove.y, oe.mouseMove.y, "outputs move", i, true) && ok;
            ok = SameIntShown(ce.layer, oe.layer, "outputs layer", i) && ok;
            ok = SameIntShown((long long)ce.keys.size(), oe.keyCount, "outputs keys", i) && ok;
            for (size_t k = 0; k < ce.keys.size() && k < 32; ++k)
                ok = SameIntShown((uint8_t)ce.keys[k], oe.keys[k], "outputs key", i) && ok;
            if (e.HasOutputs()) ++withOutputs;
            if (ce.layer) ++inLayer;
            keys += (int)ce.keys.size();
            if (ce.mouse) ++mice;
            if (ce.mouseMove.x != 0.0f || ce.mouseMove.y != 0.0f) ++moves;
            if (!ok) ++bad;
        }
    }
    ReportCount("frames", compared, bad);
    std::printf("with outputs: %d, in a layer: %d, keys sent: %d, mouse buttons: %d, mouse moves: %d\n", withOutputs,
                inLayer, keys, mice, moves);
}

void ComparePointer() {
    InputRandom r(0x9017u);
    int compared = 0, bad = 0;
    for (int run = 0; run < 2000; ++run) {
        PadPointer c;
        PointerC o{};
        const float w = r.Below(3) == 0 ? 0.0f : RandIn(r, 1, 2000);
        const float h = r.Below(3) == 0 ? 0.0f : RandIn(r, 1, 2000);
        Vec2 sys{RandIn(r, 0, 2000), RandIn(r, 0, 2000)};
        for (int f = 0; f < 30; ++f) {
            if (r.Below(5) == 0) {
                sys.x = RandIn(r, -10, 2000);
                sys.y = RandIn(r, -10, 2000);
            }
            Vec2 move;
            if (r.Below(3) != 0) {
                move.x = Mostly(r, -300, 300);
                move.y = Mostly(r, -300, 300);
            }
            ++compared;
            const Vec2 cp = c.Apply(sys, move, w, h);
            const V2C op = okay_input_pad_pointer_apply(&o, V2C{sys.x, sys.y}, V2C{move.x, move.y}, w, h);
            bool ok = SameBits(cp.x, op.x, "pointer", compared) && SameBits(cp.y, op.y, "pointer", compared);
            ok = SameBits(c.offset.x, o.offset.x, "pointer offset", compared) && ok;
            ok = SameBits(c.offset.y, o.offset.y, "pointer offset", compared) && ok;
            ok = SameIntShown(c.seen, o.seen, "pointer seen", compared) && ok;
            if (!ok) ++bad;
        }
    }
    ReportCount("pointer frames", compared, bad);
}

void Timing() {
    if (!TimingWanted()) return;
    InputRandom r(0x71u);
    PadRemapEntry e;
    for (int b = 0; b < 17; ++b) e.target[b] = (b + 1) % 17;
    e.stick[0].hasCurve = true;
    e.stick[0].curve = 2.0f;
    e.stick[1].sensitivity = 1.5f;
    EntryC ec;
    std::vector<LayerC> layers;
    ToC(e, ec, layers);
    Input::PadSettings player;
    std::vector<PadRawFrame> frames;
    for (int i = 0; i < 20000; ++i) frames.push_back(RandFrame(r));
    float sink = 0;
    const double c = BestSeconds([&]() { for (const PadRawFrame& f : frames) sink += ProcessRemapped(e, player, f).left.x; });
    const double o = BestSeconds([&]() {
        FrameC out;
        for (const PadRawFrame& f : frames) {
            okay_input_pad_process_remapped(&ec, nullptr, 0, &player, FrameOf(f), &out);
            sink += out.left.x;
        }
    });
    TimingLine("pad remap", c, o, double(frames.size()), "frame");
    if (sink == 42.0f) std::fprintf(stderr, "-\n");
}

}  // namespace

int main() {
    CompareSettings();
    CompareBlocks();
    ComparePointer();
    Timing();
    std::printf(DifferTotal() == 0 ? "identical\n" : "DIFFERENT\n");
    return 0;
}
