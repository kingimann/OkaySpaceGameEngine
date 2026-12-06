// The engine's input glue (engine/include/okay/Input/InputLogic.hpp, the `...Cpp` functions: what TapHold.hpp,
// PlatformKeys.hpp, engine/src/Input/TouchControls.cpp and engine/src/Input/GameInput.cpp decide) against its
// OkayScript port (okayscript/engine/input/input.okay, compiled with `okayscript build --emit obj` and linked here), on
// random input sequences: tap-and-hold presses frame by frame; every letter on every key report; key presses, held
// keys and extended keys on random keyboard layouts; mouse masks and the editor's Game-view buttons over random frames;
// touch controls (buttons, pads, fixed and floating sticks) with fingers that land, move, lift and come back and a
// mouse, frame by frame; the block reasons for every mask; the Interact action's bindings against random device
// states; pickup, drop and lean key owners on random scenes. Each side's results must be the same, floats bit for bit,
// and a callback (a device read, a scene question) must be asked the same questions in the same order. With
// OKAY_INTEROP_TIMING=1 it also times both sides. Our own code.
#include "c_abi.hpp"
#include "okay/Input/InputLogic.hpp"

#include "compare_util.hpp"

#include <cstdint>
#include <cstdio>
#include <cmath>
#include <cstring>
#include <vector>

using namespace okay::inputlogic;

extern "C" {
OKAY_C int okay_input_tap_hold_update(TapHoldState* s, bool isDown, float dt, float holdTime);
OKAY_C float okay_input_tap_hold_progress(const TapHoldState* s, float holdTime);
OKAY_C int okay_input_key_for_letter(int found, int c, bool byPosition);
OKAY_C long long okay_input_tap_chars(int key, void* ctx, OKAY_C int (*charKey)(void*, int), unsigned char* out);
OKAY_C long long okay_input_held_main_keys(void* ctx, OKAY_C bool (*held)(void*, int), OKAY_C int (*charKey)(void*, int), bool escape,
                                           unsigned char* out);
OKAY_C long long okay_input_extended_keys(void* ctx, OKAY_C bool (*held)(void*, int), unsigned char* out);
OKAY_C unsigned okay_input_mouse_mask(unsigned platformMask);
OKAY_C int okay_input_mouse_button(int platformButton);
OKAY_C unsigned okay_input_game_view_buttons(unsigned down, unsigned pressed, bool overGame, unsigned* fromGame);
OKAY_C long long okay_input_touch_sample(const TouchFinger* fingers, long long nf, TouchControlState* controls, long long nc,
                                         const TouchPointer* p, long long* used, long long* claims);
OKAY_C int okay_input_block_reason(unsigned mask, void* ctx, OKAY_C bool (*probe)(void*, int));
OKAY_C bool okay_input_interact_read(const UseBinding* b, long long n, int what, bool pads, void* ctx,
                                     OKAY_C bool (*read)(void*, int, int, int, int));
OKAY_C bool okay_input_is_interact_key(const UseBinding* b, long long n, int key);
OKAY_C bool okay_input_use_key_down(int componentKey, bool pads, const UseBinding* b, long long n, void* ctx,
                                    OKAY_C bool (*read)(void*, int, int, int, int));
OKAY_C bool okay_input_use_key_is(int componentKey, int key, const UseBinding* b, long long n);
OKAY_C long long okay_input_use_key_name_binding(int componentKey, const UseBinding* b, long long n);
OKAY_C bool okay_input_interact_claims_key(const ClaimFacts* f, const HoldFact* holds, long long nh, const PickupFact* pickups,
                                           long long np, const UseBinding* b, long long n);
OKAY_C bool okay_input_lean_key_taken(const LeanFacts* f, const signed char* buildKeys, long long nBuild, const UseBinding* b,
                                      long long n, const SeatFact* seats, long long ns, const int* toggles, long long nt);
}

namespace {

InputRandom rnd(0x0123456789ABCDEFULL);

// A random float: mostly ordinary values in [lo, hi), sometimes an edge (0, -0, the bounds, tiny, huge).
float RandF(float lo, float hi) {
    switch (rnd.Below(24)) {
        case 0: return 0.0f;
        case 1: return -0.0f;
        case 2: return lo;
        case 3: return hi;
        case 4: return 1.0e-6f;
        case 5: return float(rnd.Below(2000)) - 1000.0f;   // whole pixels
        default: return lo + (hi - lo) * float(rnd.Next() >> 40) / float(1ull << 24);
    }
}

// ---- Callbacks: a keyboard layout and a held-key set, with a log of every question asked ---------------------------
struct Keyboard {
    int layout[256];      // the key of each char (signed char + 128)
    bool held[512];
    std::vector<int> log; // every question, in order: chars as 1000 + c, keys as themselves
    int CharKey(char c) { log.push_back(1000 + c); return layout[(unsigned char)c]; }
    bool Held(int k) { log.push_back(k); return k >= 0 && k < 512 && held[k]; }
};
OKAY_C int KbChar(void* ctx, int c) { return static_cast<Keyboard*>(ctx)->CharKey((char)c); }
OKAY_C bool KbHeld(void* ctx, int k) { return static_cast<Keyboard*>(ctx)->Held(k); }

void RandomKeyboard(Keyboard& kb) {
    const int kind = int(rnd.Below(4));
    for (int c = 0; c < 256; ++c) {
        const char ch = (char)c;
        int k = KeyForLetterCpp(0, ch, false);                       // US
        if (kind == 1 && k) k = 4 + int(rnd.Below(36));               // a shuffled Latin layout (keys may repeat)
        if (kind == 2 && ch >= 'a' && ch <= 'z') k = 0;               // no Latin letters (Russian, Greek...)
        if (kind == 3) k = int(rnd.Below(300));                       // anything
        kb.layout[c] = k;
    }
    const int density = int(rnd.Below(5));
    for (int k = 0; k < 512; ++k) kb.held[k] = density == 0 ? false : density == 4 ? true : rnd.Below(8) < unsigned(density);
}

bool SameChars(const char* a, int na, const unsigned char* b, long long nb) {
    if (na != nb) return false;
    for (int i = 0; i < na; ++i) if ((unsigned char)a[i] != b[i]) return false;
    return true;
}

// ---- Device reads for the Interact action ------------------------------------------------------------------------
struct Devices {
    uint64_t seed;
    std::vector<int> log;
    bool Read(int device, int what, int code, int player) {
        log.push_back(device); log.push_back(what); log.push_back(code); log.push_back(player);
        // Each question gets its own fixed answer: the first draw of the input sequence started from the question.
        InputRandom r(seed ^ (uint64_t(device) << 8) ^ (uint64_t(what + 7) << 20) ^ (uint64_t(code & 0xFFFF) << 32) ^
                      (uint64_t(player) << 50) ^ 1);
        return (r.Next() & 7) == 0;
    }
};
// A scene's answers to the block-reason questions, with the questions asked.
struct Scene {
    const bool* facts;
    std::vector<int> log;
    bool Probe(int r) { log.push_back(r); return facts[r]; }
};
OKAY_C bool SceneProbe(void* ctx, int r) { return static_cast<Scene*>(ctx)->Probe(r); }

OKAY_C bool DevRead(void* ctx, int d, int w, int c, int p) { return static_cast<Devices*>(ctx)->Read(d, w, c, p); }

int RandomKeyChar() {
    switch (rnd.Below(6)) {
        case 0: return 'e';
        case 1: return 0;
        case 2: return 'a' + int(rnd.Below(26));
        case 3: return int(rnd.Below(256)) - 128;   // any char, negative ones too
        default: return "eqxrf "[rnd.Below(6)];
    }
}
std::vector<UseBinding> RandomBindings() {
    std::vector<UseBinding> b(rnd.Below(6));
    for (auto& x : b) {
        x.kind = int(rnd.Below(5));   // 4: something else (a direction, a chord)
        if (x.kind == 4) x.kind = kBindOther;
        x.code = x.kind == kBindKey ? (rnd.Below(4) ? RandomKeyChar() : int(rnd.Below(1000)) - 500) : int(rnd.Below(20));
        x.player = int(rnd.Below(4));
    }
    return b;
}

// ---- Touch ------------------------------------------------------------------------------------------------------
TouchControlState RandomControl() {
    TouchControlState c;
    std::memset(&c, 0, sizeof c);
    c.kind = int(rnd.Below(3));
    c.originX = RandF(-50.0f, 900.0f);
    c.originY = RandF(-50.0f, 700.0f);
    c.sizeX = rnd.Below(10) == 0 ? RandF(-5.0f, 3.0f) : RandF(20.0f, 300.0f);
    c.sizeY = rnd.Below(10) == 0 ? RandF(-5.0f, 3.0f) : RandF(20.0f, 300.0f);
    c.deadZone = rnd.Below(6) == 0 ? RandF(-1.0f, 2.0f) : RandF(0.0f, 0.5f);
    c.floating = rnd.Below(2);
    c.diagonals = rnd.Below(2);
    c.fingerId = rnd.Below(4) == 0 ? (long long)rnd.Below(6) : 0;
    c.hasFinger = c.fingerId != 0 && rnd.Below(2);
    c.mouseHeld = rnd.Below(5) == 0;
    c.tracking = rnd.Below(3) == 0;
    c.floatX = RandF(0.0f, 800.0f);
    c.floatY = RandF(0.0f, 600.0f);
    return c;
}
bool SameControl(const TouchControlState& a, const TouchControlState& b) {
    return a.fingerId == b.fingerId && Bits(a.valueX) == Bits(b.valueX) && Bits(a.valueY) == Bits(b.valueY) &&
           Bits(a.knobX) == Bits(b.knobX) && Bits(a.knobY) == Bits(b.knobY) && Bits(a.floatX) == Bits(b.floatX) &&
           Bits(a.floatY) == Bits(b.floatY) && a.tracking == b.tracking && a.hasFinger == b.hasFinger &&
           a.mouseHeld == b.mouseHeld && a.pressed == b.pressed;
}

// One scene of controls, played for many frames by both sides.
int CompareTouchScenes(int scenes, int frames, long long& controlFrames) {
    int bad = 0;
    for (int s = 0; s < scenes; ++s) {
        std::vector<TouchControlState> a(rnd.Below(9));
        for (auto& c : a) c = RandomControl();
        std::vector<TouchControlState> b = a;
        // Fingers: ids 1..6 that land somewhere (often on a control), move, lift and come back.
        struct Live { bool on; float x, y; };
        Live live[7] = {};
        for (int f = 0; f < frames; ++f) {
            std::vector<TouchFinger> fingers;
            for (int id = 1; id <= 6; ++id) {
                Live& l = live[id];
                TouchFinger t{};
                t.id = id;
                if (!l.on) {
                    if (rnd.Below(6) != 0) continue;
                    l.on = true;
                    if (!a.empty() && rnd.Below(3) != 0) {   // land on a control
                        const auto& c = a[rnd.Below(uint32_t(a.size()))];
                        l.x = c.originX + c.sizeX * float(rnd.Below(1000)) / 1000.0f;
                        l.y = c.originY + c.sizeY * float(rnd.Below(1000)) / 1000.0f;
                    } else {
                        l.x = RandF(-20.0f, 1000.0f);
                        l.y = RandF(-20.0f, 800.0f);
                    }
                    t.began = 1;
                } else {
                    l.x += RandF(-60.0f, 60.0f);
                    l.y += RandF(-60.0f, 60.0f);
                }
                t.x = l.x; t.y = l.y;
                if (rnd.Below(7) == 0) { t.ended = 1; l.on = false; }
                fingers.push_back(t);
            }
            if (rnd.Below(5) == 0 && fingers.size() > 1) std::swap(fingers[0], fingers[fingers.size() - 1]);
            if (rnd.Below(9) == 0 && !fingers.empty()) fingers.push_back(fingers[0]);   // the same id twice
            TouchPointer p{};
            p.x = RandF(-20.0f, 1000.0f);
            p.y = RandF(-20.0f, 800.0f);
            p.down = rnd.Below(2);
            p.pressed = p.down && rnd.Below(3) == 0;
            p.isTouch = rnd.Below(6) == 0;
            for (auto& c : a) if (rnd.Below(20) == 0) c.hidden = !c.hidden;
            for (size_t i = 0; i < a.size(); ++i) b[i].hidden = a[i].hidden;
            const long long nc = (long long)a.size();
            std::vector<long long> usedA(2 * nc + 1), claimsA(2 * nc + 1), usedB(2 * nc + 1), claimsB(2 * nc + 1);
            const long long ca = TouchSampleCpp(fingers.data(), (long long)fingers.size(), a.data(), nc, p, usedA.data(), claimsA.data());
            const long long cb = okay_input_touch_sample(fingers.data(), (long long)fingers.size(), b.data(), nc, &p, usedB.data(), claimsB.data());
            bool same = ca == cb;
            for (long long i = 0; same && i < ca; ++i) same = claimsA[i] == claimsB[i];
            for (size_t i = 0; i < a.size(); ++i) {
                if (!SameControl(a[i], b[i])) {
                    if (bad < 10)
                        std::printf("  touch scene %d frame %d control %zu (kind %d): C++ value %g %g knob %g %g tracking %d; "
                                    "OkayScript value %g %g knob %g %g tracking %d\n", s, f, i, a[i].kind, a[i].valueX, a[i].valueY,
                                    a[i].knobX, a[i].knobY, a[i].tracking, b[i].valueX, b[i].valueY, b[i].knobX, b[i].knobY, b[i].tracking);
                    same = false;
                    b[i] = a[i];   // go on from the same state
                }
            }
            if (!same) ++bad;
            controlFrames += nc;
        }
    }
    return bad;
}

} // namespace

int main() {
    int bad = 0;

    // TapHold: 2,000 buttons, 200 frames each, random frame times and hold times (some 0 or negative).
    for (int s = 0; s < 2000; ++s) {
        TapHoldState a{RandF(0.0f, 2.0f), rnd.Below(2) != 0, rnd.Below(2) != 0}, b = a;
        const float holdTime = rnd.Below(10) == 0 ? RandF(-1.0f, 0.0f) : RandF(0.05f, 1.5f);
        bool ok = true;
        for (int f = 0; f < 200; ++f) {
            const bool down = rnd.Below(4) != 0;
            const float dt = RandF(0.0f, 0.1f);
            const int ra = TapHoldUpdateCpp(a, down, dt, holdTime);
            const int rb = okay_input_tap_hold_update(&b, down, dt, holdTime);
            const float pa = TapHoldProgressCpp(a, holdTime), pb = okay_input_tap_hold_progress(&b, holdTime);
            if (ra != rb || Bits(a.held) != Bits(b.held) || a.down != b.down || a.fired != b.fired || Bits(pa) != Bits(pb)) ok = false;
        }
        if (!ok) ++bad;
    }
    ReportCount("tap-hold buttons (200 frames each)", 2000, bad);

    // KeyForLetter: every reported key 0..299 for every char, both settings.
    bad = 0;
    int cases = 0;
    for (int found = 0; found < 300; ++found)
        for (int c = -128; c < 128; ++c)
            for (int pos = 0; pos < 2; ++pos, ++cases)
                if (KeyForLetterCpp(found, (char)c, pos != 0) != okay_input_key_for_letter(found, c, pos != 0)) ++bad;
    ReportCount("key for letter", cases, bad);

    // Key presses, held main keys and extended keys on 3,000 random keyboards.
    int badTap = 0, badMain = 0, badExt = 0, tapCases = 0;
    for (int s = 0; s < 3000; ++s) {
        Keyboard ka, kb;
        RandomKeyboard(ka);
        kb = ka;
        for (int k = 0; k < 128; ++k, ++tapCases) {
            const int key = s % 2 ? k : int(rnd.Below(300));
            ka.log.clear(); kb.log.clear();
            char outA[kMaxChars]; unsigned char outB[kMaxChars];
            const int na = TapCharsCpp(key, [&](char c) { return ka.CharKey(c); }, outA);
            const long long nb = okay_input_tap_chars(key, &kb, &KbChar, outB);
            if (!SameChars(outA, na, outB, nb) || ka.log != kb.log) ++badTap;
        }
        for (int esc = 0; esc < 2; ++esc) {
            ka.log.clear(); kb.log.clear();
            char outA[kMaxChars]; unsigned char outB[kMaxChars];
            const int na = HeldMainKeysCpp([&](int k) { return ka.Held(k); }, [&](char c) { return ka.CharKey(c); }, esc != 0, outA);
            const long long nb = okay_input_held_main_keys(&kb, &KbHeld, &KbChar, esc != 0, outB);
            if (!SameChars(outA, na, outB, nb) || ka.log != kb.log) ++badMain;
        }
        ka.log.clear(); kb.log.clear();
        char outA[kMaxChars]; unsigned char outB[kMaxChars];
        const int na = ExtendedKeysCpp([&](int k) { return ka.Held(k); }, outA);
        const long long nb = okay_input_extended_keys(&kb, &KbHeld, outB);
        if (!SameChars(outA, na, outB, nb) || ka.log != kb.log) ++badExt;
    }
    ReportCount("key press chars", tapCases, badTap);
    ReportCount("held main keys", 6000, badMain);
    ReportCount("held extended keys", 3000, badExt);

    // Mouse: every mask of the five buttons and above, random masks, every button number, Game-view frames.
    bad = 0;
    for (unsigned m = 0; m < 256; ++m) if (MouseMaskCpp(m) != okay_input_mouse_mask(m)) ++bad;
    for (int i = 0; i < 10000; ++i) { const unsigned m = unsigned(rnd.Next()); if (MouseMaskCpp(m) != okay_input_mouse_mask(m)) ++bad; }
    for (int btn = -3; btn < 10; ++btn) if (MouseButtonCpp(btn) != okay_input_mouse_button(btn)) ++bad;
    ReportCount("mouse masks and buttons", 256 + 10000 + 13, bad);
    bad = 0;
    for (int s = 0; s < 2000; ++s) {
        unsigned fa = 0, fb = 0;
        unsigned down = 0;
        bool ok = true;
        for (int f = 0; f < 100; ++f) {
            const unsigned was = down;
            down = rnd.Below(4) == 0 ? unsigned(rnd.Next()) : (down ^ (1u << rnd.Below(5))) & 31u;
            const unsigned pressed = rnd.Below(6) == 0 ? unsigned(rnd.Next()) : down & ~was;
            const bool over = rnd.Below(3) != 0;
            if (GameViewButtonsCpp(down, pressed, over, fa) != okay_input_game_view_buttons(down, pressed, over, &fb) || fa != fb) ok = false;
        }
        if (!ok) ++bad;
    }
    ReportCount("game view buttons (100 frames each)", 2000, bad);

    // Touch controls: 3,000 scenes of up to 8 controls, 120 frames each.
    long long controlFrames = 0;
    bad = CompareTouchScenes(3000, 120, controlFrames);
    ReportCount("touch frames (3000 scenes, 120 frames)", 3000 * 120, bad);

    // Edges the random frames rarely hit: a finger exactly on a pad's diagonal, a stick exactly at its dead zone, and a
    // pickup or seat exactly at its reach (3-4-5 triangles, so the distance is exact).
    bad = 0;
    cases = 0;
    for (int i = 0; i < 4000; ++i, ++cases) {
        TouchControlState c{};
        c.kind = i % 2 ? kTouchDPad : kTouchStick;
        c.originX = float(rnd.Below(500)); c.originY = float(rnd.Below(500));
        c.sizeX = c.sizeY = float(20 + 2 * rnd.Below(200));
        c.diagonals = 0;
        const float d = float(1 + rnd.Below(unsigned(c.sizeX / 2)));
        TouchFinger f{1, c.originX + c.sizeX * 0.5f + (i & 4 ? d : -d), c.originY + c.sizeY * 0.5f + (i & 8 ? d * 0.75f : -d * 0.75f), 1, 0};
        if (c.kind == kTouchDPad) f.y = c.originY + c.sizeY * 0.5f + (i & 8 ? d : -d);
        TouchPointer p{};
        long long u[4], cl[4];
        if (c.kind == kTouchStick) {   // the dead zone at exactly the stick's reading
            TouchControlState probe = c;
            TouchSampleCpp(&f, 1, &probe, 1, p, u, cl);
            c.deadZone = std::sqrt(probe.valueX * probe.valueX + probe.valueY * probe.valueY);
        } else {
            c.deadZone = 0.0f;
        }
        TouchControlState a = c, b = c;
        TouchSampleCpp(&f, 1, &a, 1, p, u, cl);
        okay_input_touch_sample(&f, 1, &b, 1, &p, u, cl);
        if (!SameControl(a, b)) ++bad;
    }
    for (int i = 0; i < 4000; ++i, ++cases) {
        const float k = float(1 + rnd.Below(20)) * (i & 1 ? 0.5f : 1.0f);
        ClaimFacts f{};
        f.atX = float(rnd.Below(100)); f.atY = float(rnd.Below(100)); f.atZ = float(rnd.Below(100));
        f.key = 'q'; f.havePlayer = 1;
        PickupFact pk{};
        pk.x = f.atX + 3.0f * k; pk.y = f.atY; pk.z = f.atZ + 4.0f * k;
        pk.range = 5.0f * k + (i & 2 ? 0.0f : -0.5f);
        pk.interactKey = 'q'; pk.usable = 1;
        if (InteractClaimsKeyCpp(f, nullptr, 0, &pk, 1, nullptr, 0) != okay_input_interact_claims_key(&f, nullptr, 0, &pk, 1, nullptr, 0)) ++bad;
        const UseBinding e{kBindKey, 'e', 0};
        LeanFacts lf{};
        lf.key = 'e'; lf.haveWho = 1;
        SeatFact st{};
        st.whoX = 3.0f * k; st.whoY = 7.0f; st.whoZ = 4.0f * k;
        st.sitY = -2.0f;
        st.useRadius = 5.0f * k + (i & 2 ? 0.0f : 0.5f);
        st.playerInRange = 1; st.measurable = 1;
        if (LeanKeyTakenCpp(lf, nullptr, 0, &e, 1, &st, 1, nullptr, 0) != okay_input_lean_key_taken(&lf, nullptr, 0, &e, 1, &st, 1, nullptr, 0)) ++bad;
    }
    ReportCount("edges (pad diagonal, dead zone, reach)", cases, bad);

    // Block reasons: every mask of the nine bits (and a few more) against 200 random scenes, with the questions asked.
    bad = 0;
    cases = 0;
    for (int s = 0; s < 200; ++s) {
        bool facts[11];
        for (bool& f : facts) f = rnd.Below(3) == 0;
        for (unsigned mask = 0; mask < 1024; ++mask, ++cases) {
            Scene sa{facts, {}}, sb{facts, {}};
            const int ra = BlockReasonCpp(mask, [&](int r) { return sa.Probe(r); });
            const int rb = okay_input_block_reason(mask, &sb, &SceneProbe);
            if (ra != rb || sa.log != sb.log) ++bad;
        }
    }
    ReportCount("block reasons", cases, bad);

    // The Interact action: 20,000 random binding lists against random device states.
    int badRead = 0, badKey = 0, badDown = 0, badIs = 0, badName = 0, keyCases = 0;
    for (int s = 0; s < 20000; ++s) {
        const std::vector<UseBinding> b = RandomBindings();
        const long long n = (long long)b.size();
        Devices da{rnd.Next(), {}}, db = da;
        for (int what = 0; what < 3; ++what)
            for (int pads = 0; pads < 2; ++pads) {
                da.log.clear(); db.log.clear();
                const bool ra = InteractReadCpp(b.data(), n, what, pads != 0, [&](int d, int w, int c, int p) { return da.Read(d, w, c, p); });
                const bool rb = okay_input_interact_read(b.data(), n, what, pads != 0, &db, &DevRead);
                if (ra != rb || da.log != db.log) ++badRead;
            }
        for (int k = 0; k < 8; ++k, ++keyCases) {
            const int key = RandomKeyChar(), ck = RandomKeyChar();
            if (IsInteractKeyCpp(b.data(), n, (char)key) != okay_input_is_interact_key(b.data(), n, key)) ++badKey;
            if (UseKeyIsCpp((char)ck, (char)key, b.data(), n) != okay_input_use_key_is(ck, key, b.data(), n)) ++badIs;
            if (UseKeyNameBindingCpp((char)ck, b.data(), n) != okay_input_use_key_name_binding(ck, b.data(), n)) ++badName;
            const bool pads = rnd.Below(2) != 0;
            da.log.clear(); db.log.clear();
            const bool ra = UseKeyDownCpp((char)ck, pads, b.data(), n, [&](int d, int w, int c, int p) { return da.Read(d, w, c, p); });
            const bool rb = okay_input_use_key_down(ck, pads, b.data(), n, &db, &DevRead);
            if (ra != rb || da.log != db.log) ++badDown;
        }
    }
    ReportCount("interact reads", 20000 * 6, badRead);
    ReportCount("interact keys", keyCases, badKey);
    ReportCount("use key down", keyCases, badDown);
    ReportCount("use key is", keyCases, badIs);
    ReportCount("use key name", keyCases, badName);
    // A key code above 127 reaches the device read as a signed char on every machine, from both sides (plain char is
    // unsigned on Linux AArch64; input_compare_uchar runs this program with -funsigned-char to check that on x86-64).
    bad = 0;
    for (int code = -128; code < 256; ++code) {
        const UseBinding one{kBindKey, code, 0};
        Devices da{rnd.Next(), {}}, db = da;
        InteractReadCpp(&one, 1, kHeld, false, [&](int d, int w, int c, int p) { return da.Read(d, w, c, p); });
        okay_input_interact_read(&one, 1, kHeld, false, &db, &DevRead);
        const int want = (int)(signed char)code;
        if (da.log.size() != 4 || da.log[2] != want || da.log != db.log) ++bad;
        da.log.clear(); db.log.clear();
        UseKeyDownCpp((char)code, false, nullptr, 0, [&](int d, int w, int c, int p) { return da.Read(d, w, c, p); });
        okay_input_use_key_down(code, false, nullptr, 0, &db, &DevRead);
        if (want != 0 && want != 'e' && (da.log.size() != 4 || da.log[2] != want)) ++bad;
        if (da.log != db.log) ++bad;
    }
    ReportCount("key codes -128 to 255 read as signed chars", 384, bad);

    // Pickup, drop and lean key owners: 50,000 random scenes.
    int badClaim = 0, badLean = 0;
    for (int s = 0; s < 50000; ++s) {
        const std::vector<UseBinding> b = RandomBindings();
        const long long n = (long long)b.size();
        ClaimFacts f{};
        f.atX = RandF(-50.0f, 50.0f); f.atY = RandF(-5.0f, 5.0f); f.atZ = RandF(-50.0f, 50.0f);
        f.key = RandomKeyChar();
        f.nearest = rnd.Below(8) == 0;
        f.havePlayer = rnd.Below(5) != 0;
        std::vector<HoldFact> holds(rnd.Below(3));
        for (auto& h : holds) { h.dropKey = RandomKeyChar(); h.altDropKey = rnd.Below(2) ? RandomKeyChar() : 0; }
        std::vector<PickupFact> pk(rnd.Below(6));
        for (auto& p : pk) {
            p = PickupFact{};
            p.x = f.atX + RandF(-6.0f, 6.0f); p.y = f.atY + RandF(-2.0f, 2.0f); p.z = f.atZ + RandF(-6.0f, 6.0f);
            p.range = RandF(0.0f, 5.0f);
            p.interactKey = RandomKeyChar();
            p.held = rnd.Below(5) == 0;
            p.usable = rnd.Below(6) != 0;
        }
        const bool ca = InteractClaimsKeyCpp(f, holds.data(), (long long)holds.size(), pk.data(), (long long)pk.size(), b.data(), n);
        const bool cb = okay_input_interact_claims_key(&f, holds.data(), (long long)holds.size(), pk.data(), (long long)pk.size(), b.data(), n);
        if (ca != cb) ++badClaim;

        LeanFacts lf{};
        lf.key = f.key;
        lf.claimed = rnd.Below(2) ? ca : 0;
        lf.haveWho = rnd.Below(2);
        lf.keyDown = rnd.Below(2);
        std::vector<signed char> build(10 * rnd.Below(3));
        for (auto& k : build) k = (signed char)(rnd.Below(4) ? 0 : RandomKeyChar());
        std::vector<SeatFact> seats(rnd.Below(4));
        for (auto& st : seats) {
            st = SeatFact{};
            st.whoX = RandF(-10.0f, 10.0f); st.whoY = RandF(-10.0f, 10.0f); st.whoZ = RandF(-10.0f, 10.0f);
            st.sitX = st.whoX + RandF(-3.0f, 3.0f); st.sitY = RandF(-10.0f, 10.0f); st.sitZ = st.whoZ + RandF(-3.0f, 3.0f);
            st.useRadius = RandF(0.0f, 3.0f);
            st.occupantIsWho = rnd.Below(6) == 0;
            st.playerInRange = rnd.Below(2);
            st.measurable = rnd.Below(5) != 0;
            st.occupantLocal = rnd.Below(6) == 0;
        }
        std::vector<int> toggles(rnd.Below(3));
        for (int& t : toggles) t = RandomKeyChar();
        const bool la = LeanKeyTakenCpp(lf, build.data(), (long long)build.size(), b.data(), n, seats.data(), (long long)seats.size(),
                                        toggles.data(), (long long)toggles.size());
        const bool lb = okay_input_lean_key_taken(&lf, build.data(), (long long)build.size(), b.data(), n, seats.data(),
                                                  (long long)seats.size(), toggles.data(), (long long)toggles.size());
        if (la != lb) ++badLean;
    }
    ReportCount("interact claims key", 50000, badClaim);
    ReportCount("lean key taken", 50000, badLean);

    if (TimingWanted()) {
        volatile long long sink = 0;
        const int kCalls = 200000;
        // Touch: 8 controls, 4 fingers, one frame, many times (the same state each run).
        std::vector<TouchControlState> base(8);
        for (int i = 0; i < 8; ++i) {
            base[i] = TouchControlState{};
            base[i].kind = i % 3;
            base[i].originX = float(i * 100); base[i].originY = 400.0f; base[i].sizeX = 90.0f; base[i].sizeY = 90.0f;
            base[i].deadZone = 0.2f; base[i].floating = i == 5;
        }
        std::vector<TouchFinger> fingers(4);
        for (int i = 0; i < 4; ++i) fingers[i] = TouchFinger{i + 1, float(i * 200 + 30), 430.0f, 1, 0};
        TouchPointer p{500.0f, 450.0f, 1, 1, 0, 0};
        std::vector<TouchControlState> work = base;
        long long used[16], claims[16];
        double a = BestSeconds([&] { for (int r = 0; r < kCalls / 10; ++r) { work = base; sink += TouchSampleCpp(fingers.data(), 4, work.data(), 8, p, used, claims); } });
        double b2 = BestSeconds([&] { for (int r = 0; r < kCalls / 10; ++r) { work = base; sink += okay_input_touch_sample(fingers.data(), 4, work.data(), 8, &p, used, claims); } });
        TimingLine("touch frame", a, b2, kCalls / 10, "frame");
        Keyboard kb;
        RandomKeyboard(kb);
        for (int k = 0; k < 512; ++k) kb.held[k] = (k % 7) == 0;
        char out[kMaxChars]; unsigned char outB[kMaxChars];
        a = BestSeconds([&] { for (int r = 0; r < kCalls / 10; ++r) { kb.log.clear(); sink += HeldMainKeysCpp([&](int k) { return kb.Held(k); }, [&](char c) { return kb.CharKey(c); }, false, out); } });
        b2 = BestSeconds([&] { for (int r = 0; r < kCalls / 10; ++r) { kb.log.clear(); sink += okay_input_held_main_keys(&kb, &KbHeld, &KbChar, false, outB); } });
        TimingLine("held main keys", a, b2, kCalls / 10, "frame");
        a = BestSeconds([&] { for (int r = 0; r < kCalls / 10; ++r) { kb.log.clear(); sink += ExtendedKeysCpp([&](int k) { return kb.Held(k); }, out); } });
        b2 = BestSeconds([&] { for (int r = 0; r < kCalls / 10; ++r) { kb.log.clear(); sink += okay_input_extended_keys(&kb, &KbHeld, outB); } });
        TimingLine("extended keys", a, b2, kCalls / 10, "frame");
        TapHoldState ta{0.0f, false, false}, tb = ta;
        a = BestSeconds([&] { for (int r = 0; r < kCalls; ++r) sink += TapHoldUpdateCpp(ta, (r & 63) < 40, 0.016f, 0.5f); });
        b2 = BestSeconds([&] { for (int r = 0; r < kCalls; ++r) sink += okay_input_tap_hold_update(&tb, (r & 63) < 40, 0.016f, 0.5f); });
        TimingLine("tap-hold update", a, b2, kCalls, "call");
        const UseBinding bind[3] = {{kBindKey, 'e', 0}, {kBindMouse, 1, 0}, {kBindPad, 2, 0}};
        a = BestSeconds([&] { for (int r = 0; r < kCalls; ++r) sink += UseKeyIsCpp('e', char('a' + (r & 15)), bind, 3); });
        b2 = BestSeconds([&] { for (int r = 0; r < kCalls; ++r) sink += okay_input_use_key_is('e', 'a' + (r & 15), bind, 3); });
        TimingLine("use key is", a, b2, kCalls, "call");
        (void)sink;
    }
    std::printf("%s\n", DifferTotal() ? "DIFFERENT" : "identical");
    return DifferTotal() ? 1 : 0;
}
