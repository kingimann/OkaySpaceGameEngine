// OkayInput's touch logic (okayinput/src/GestureRecognizer.cpp: the gesture recogniser; okayinput/src/Gestures.cpp: the
// gesture names NameIndex, NameKey, NameLabel and the event match a "gesture:" binding reads;
// okayinput/include/okay/Input/TouchMath.hpp: FlingTrack, FlingStep, TouchTargetReach) against the OkayScript port
// (okayscript/engine/okayinput/gestures.okay through gestures_c.okay, compiled with `okayscript build --emit obj` and
// linked here).
// Recogniser: generated touch streams run on both sides: fingers going down, moving a little (inside the slop) and a
// lot, lifting, held past the long-press time, a second and third finger (pinch and twist), up to ten fingers (the
// recogniser keeps eight), quick taps and double taps, moves and lifts of fingers it never saw, samples at the same time and far apart, Advance
// calls, Cancel and DropExcept, with the default settings, random ones and zero or negative ones (each falls back to
// its default). After every call both must report the same gestures (kind, position, direction and its name, amount
// and delta, the same bits) and the same Tracking, PinchScale, TwistRadians and Pinching.
// Names: every key and label, folded spellings (case, spaces, '_' and '-'), "twist", "two finger rotate" and damaged
// names; every event kind and direction against every name. Finger maths: random, zero, negative, huge, NaN and
// infinite speeds, moves, times, frictions and sizes, the same bits (or both a NaN: which NaN an instruction makes from
// two infinities is the CPU's choice, not the source's).
// The angle is atan2f and the fling's slowing expf. okay.math rounds them correctly; glibc's (and MinGW's) float versions
// are sometimes one unit in the last place off (in the first run 10,002 of 119,707 recognizer calls differed, all from
// twists that drifted by it, and 17 of 40,000 fling steps). So the C++ side computes them in double and rounds once (as
// physics_collide_compare does on Windows): the check stays exact, and the engine's C++ with the C library's float
// functions can differ from the port in that last bit.
// Gestures.cpp's calls into the device state and the action tables (Gestures::Tick, Apply, ApplyBound) are not compared
// and their targets are stubbed below; only its name functions and Matches run. Our own code.
#include "c_abi.hpp"

#include <algorithm>
#include <cmath>
#include "okay/Math/Vec2.hpp"
#include "okay/Input/GestureRecognizer.hpp"
#include "okay/Input/ActionSet.hpp"
#include "okay/Input/Input.hpp"
#include "okay/Input/InputRuntime.hpp"

namespace std {
inline float OkayTestAtan2(float y, float x) { return float(std::atan2(double(y), double(x))); }
inline float OkayTestExp(float x) { return float(std::exp(double(x))); }
}  // namespace std
#define atan2 OkayTestAtan2
#define exp OkayTestExp
#include "okay/Input/TouchMath.hpp"
#include "../../../okayinput/src/GestureRecognizer.cpp"
#undef atan2
#undef exp
#include "../../../okayinput/src/Gestures.cpp"

#include "compare_util.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

// Gestures.cpp's links to the rest of OkayInput (the finger list, the action tables): never called by this test.
namespace okay {
static Input::Touch g_noTouch;
static ActionSet* g_noSet = nullptr;
int Input::TouchCount() { return 0; }
const Input::Touch& Input::GetTouch(int) { return g_noTouch; }
void ActionSet::Contribute(const std::string&, float) {}
ActionSet& InputRuntime::Actions() { return *g_noSet; }
void InputRuntime::ForEachSet(void (*)(ActionSet&, const void*), const void*) {}
}  // namespace okay

using namespace okay;

namespace {
struct EventC {
    int32_t kind;
    float px, py, dx, dy;
    int32_t dirName;
    float amount, delta;
};
struct V2C { float x, y; };
static_assert(sizeof(EventC) == 32 && sizeof(GestureSettings) == 36 && sizeof(V2C) == 8,
              "gestures.okay's Event, Settings and V2 have these layouts");
}  // namespace

extern "C" {
OKAY_C uint64_t okay_input_gesture_create();
OKAY_C void okay_input_gesture_destroy(uint64_t h);
OKAY_C void okay_input_gesture_reset(uint64_t h);
OKAY_C void okay_input_gesture_set_settings(uint64_t h, GestureSettings s);
OKAY_C uint64_t okay_input_gesture_feed(uint64_t h, int64_t id, int32_t phase, float x, float y, double time, EventC* out,
                                        uint64_t room);
OKAY_C uint64_t okay_input_gesture_advance(uint64_t h, double time, EventC* out, uint64_t room);
OKAY_C bool okay_input_gesture_tracking(uint64_t h, int64_t id);
OKAY_C void okay_input_gesture_cancel(uint64_t h, int64_t id);
OKAY_C void okay_input_gesture_drop_except(uint64_t h, const int64_t* live, uint64_t n);
OKAY_C float okay_input_gesture_pinch_scale(uint64_t h);
OKAY_C float okay_input_gesture_twist(uint64_t h);
OKAY_C bool okay_input_gesture_pinching(uint64_t h);
OKAY_C int32_t okay_input_gesture_name_index(const uint8_t* name, uint64_t n);
OKAY_C uint64_t okay_input_gesture_name_key(int32_t index, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_input_gesture_name_label(int32_t index, uint8_t* out, uint64_t room);
OKAY_C bool okay_input_gesture_matches(int32_t kind, int32_t dirName, int32_t name);
OKAY_C V2C okay_input_fling_track(V2C velocity, V2C moved, float dt);
OKAY_C V2C okay_input_fling_step(V2C* velocity, float friction, float dt);
OKAY_C V2C okay_input_touch_target_reach(V2C drawn, float minSize);
}

namespace {

int DirNumber(const std::string& n) {
    if (n.empty()) return 0;
    if (n == "up") return 1;
    if (n == "down") return 2;
    if (n == "left") return 3;
    if (n == "right") return 4;
    return 99;
}

int kinds[6] = {};

bool SameEvents(const std::vector<GestureEvent>& c, uint64_t n, const EventC* o, const char* what, int i) {
    bool ok = SameIntShown((long long)c.size(), (long long)n, what, i);
    if (!ok) return false;
    for (size_t k = 0; k < c.size(); ++k) {
        const GestureEvent& e = c[k];
        ++kinds[(int)e.kind];
        ok = SameIntShown((int)e.kind, o[k].kind, what, i) && ok;
        ok = SameIntShown(DirNumber(e.directionName), o[k].dirName, what, i) && ok;
        ok = SameBits(e.position.x, o[k].px, what, i) && SameBits(e.position.y, o[k].py, what, i) && ok;
        ok = SameBits(e.direction.x, o[k].dx, what, i) && SameBits(e.direction.y, o[k].dy, what, i) && ok;
        ok = SameBits(e.amount, o[k].amount, what, i) && SameBits(e.delta, o[k].delta, what, i) && ok;
    }
    return ok;
}

// The settings of one stream: mostly the defaults, else random, now and then zero or negative (the fallbacks).
GestureSettings RandSettings(InputRandom& r) {
    GestureSettings s;
    const uint32_t how = r.Below(4);
    if (how == 0) return s;
    float* f = &s.moveSlop;
    const float scale[9] = {40, 0.5f, 0.5f, 80, 0.8f, 120, 600, 0.2f, 0.3f};
    for (int k = 0; k < 9; ++k) {
        if (how == 1 && r.Below(3) != 0) continue;
        const uint32_t pick = r.Below(12);
        if (pick == 0) f[k] = 0.0f;
        else if (pick == 1) f[k] = -RandIn(r, 0, 1) * scale[k];
        else f[k] = RandIn(r, 0.01f, 2.0f) * scale[k];
    }
    return s;
}

void CompareRecognizer() {
    InputRandom r(0x6E57u);
    int calls = 0, bad = 0, events = 0;
    for (int stream = 0; stream < 3000; ++stream) {
        GestureRecognizer c;
        const uint64_t o = okay_input_gesture_create();
        const GestureSettings set = RandSettings(r);
        c.SetSettings(set);
        okay_input_gesture_set_settings(o, set);
        double t = RandIn(r, 0, 100);
        std::vector<long long> down;   // the ids this stream treats as down
        float fx[11] = {}, fy[11] = {};
        const int steps = 10 + (int)r.Below(60);
        const uint32_t maxId = r.Below(5) == 0 ? 10 : 2 + r.Below(3);
        // A tapping stream: short steps, short lifts, fingers that barely move and come down again where the last one
        // lifted (taps and double taps).
        const bool tappy = r.Below(3) == 0;
        float lastUpX = 500.0f, lastUpY = 500.0f;
        for (int step = 0; step < steps; ++step) {
            // The time: often a short step, sometimes the same time, sometimes a long wait.
            const uint32_t dtKind = r.Below(10);
            if (dtKind == 0) {
            } else if (tappy && dtKind < 8) {
                t += RandIn(r, 0.0f, 0.08f);
            } else if (tappy) {   // exactly a time the settings name (after the fallbacks): the edges of <= and >=
                const float* f = &set.moveSlop;
                const int k = r.Below(2) == 0 ? 1 : r.Below(2) == 0 ? 2 : 4;   // tapMax, doubleTap, longPress
                const float dflt[5] = {24.0f, 0.30f, 0.35f, 48.0f, 0.50f};
                t += f[k] > 0.0f ? f[k] : dflt[k];
            } else if (dtKind < 7) {
                t += RandIn(r, 0.0f, 0.12f);
            } else {
                t += RandIn(r, 0.1f, 1.2f);
            }
            std::vector<GestureEvent> ce;
            EventC oe[64];
            uint64_t on = 0;
            const uint32_t op = r.Below(20);
            if (op == 0) {   // Advance
                c.Advance(t, ce);
                on = okay_input_gesture_advance(o, t, oe, 64);
            } else if (op == 1 && !down.empty()) {   // Cancel
                const long long id = down[r.Below((uint32_t)down.size())];
                c.Cancel(id);
                okay_input_gesture_cancel(o, id);
            } else if (op == 2) {   // DropExcept a random part of what is down
                std::vector<long long> live;
                for (long long id : down) if (r.Below(3) != 0) live.push_back(id);
                if (r.Below(4) == 0) live.push_back(1 + r.Below(maxId));
                c.DropExcept(live);
                const std::vector<int64_t> l64(live.begin(), live.end());
                okay_input_gesture_drop_except(o, l64.data(), l64.size());
            } else if (op == 3 && r.Below(10) == 0) {
                c.Reset();
                c.SetSettings(set);
                okay_input_gesture_reset(o);
                down.clear();
            } else {
                // A sample: down for a new finger, a move or a lift of one that is down, or now and then of any id.
                long long id;
                int phase;
                const bool any = r.Below(12) == 0 || down.empty();
                if (any) {
                    id = 1 + r.Below(maxId);
                    phase = (int)r.Below(3);
                } else {
                    id = down[r.Below((uint32_t)down.size())];
                    const uint32_t p = r.Below(10);
                    phase = tappy ? (p < 3 ? 1 : 2) : p < 6 ? 1 : p < 8 ? 2 : 0;
                    if (r.Below(maxId == 10 ? 2 : 4) == 0 && down.size() < maxId) {   // another finger goes down
                        id = 1 + r.Below(maxId);
                        phase = 0;
                    }
                }
                const int slot = (int)id;
                if (phase == 0 && tappy && r.Below(3) != 0) {
                    const float ddx = RandIn(r, -30, 30);
                    const float ddy = RandIn(r, -30, 30);
                    fx[slot] = lastUpX + ddx;
                    fy[slot] = lastUpY + ddy;
                } else if (phase == 0 || r.Below(15) == 0) {
                    fx[slot] = RandIn(r, 0, 1920);
                    fy[slot] = RandIn(r, 0, 1080);
                } else {
                    const uint32_t mv = tappy ? r.Below(2) : r.Below(4);
                    const float reach = mv == 0 ? 0.0f : mv == 1 ? 10.0f : mv == 2 ? 60.0f : 400.0f;
                    const float ddx = RandIn(r, -reach, reach);
                    const float ddy = RandIn(r, -reach, reach);
                    fx[slot] += ddx;
                    fy[slot] += ddy;
                }
                TouchSample s;
                s.id = id;
                s.phase = phase;
                s.x = fx[slot];
                s.y = fy[slot];
                s.time = t;
                c.Feed(s, ce);
                on = okay_input_gesture_feed(o, id, phase, s.x, s.y, t, oe, 64);
                bool isDown = false;
                for (long long d : down) isDown = isDown || d == id;
                if (phase == 2) {
                    lastUpX = s.x;
                    lastUpY = s.y;
                    for (size_t k = 0; k < down.size(); ++k) if (down[k] == id) { down.erase(down.begin() + (long)k); break; }
                } else if (!isDown) {
                    down.push_back(id);
                }
            }
            ++calls;
            events += (int)ce.size();
            bool ok = SameEvents(ce, on, oe, "gestures", calls);
            for (long long id = 0; id <= 10; ++id)
                ok = SameIntShown(c.Tracking(id), okay_input_gesture_tracking(o, id), "tracking", calls) && ok;
            ok = SameBits(c.PinchScale(), okay_input_gesture_pinch_scale(o), "pinch scale", calls) && ok;
            ok = SameBits(c.TwistRadians(), okay_input_gesture_twist(o), "twist", calls) && ok;
            ok = SameIntShown(c.Pinching(), okay_input_gesture_pinching(o), "pinching", calls) && ok;
            if (!ok) ++bad;
        }
        okay_input_gesture_destroy(o);
    }
    ReportCount("recognizer calls", calls, bad);
    std::printf("events: %d (tap %d, double tap %d, long press %d, swipe %d, pinch %d, rotate %d)\n", events, kinds[0],
                kinds[1], kinds[2], kinds[3], kinds[4], kinds[5]);
}

std::string OkayText(OKAY_C uint64_t (*f)(int32_t, uint8_t*, uint64_t), int index) {
    uint8_t buf[64];
    const uint64_t n = f(index, buf, sizeof buf);
    return std::string((const char*)buf, (size_t)(n < sizeof buf ? n : sizeof buf));
}

void CompareNames() {
    InputRandom r(0x4E41u);
    int compared = 0, bad = 0;
    for (int i = -3; i < 13; ++i) {
        ++compared;
        bool ok = SameTextShown(Gestures::NameKey(i), OkayText(okay_input_gesture_name_key, i), "name key", i);
        ok = SameTextShown(Gestures::NameLabel(i), OkayText(okay_input_gesture_name_label, i), "name label", i) && ok;
        if (!ok) ++bad;
    }
    const char* extra[] = {"twist", "Two Finger Rotate", "two-finger_rotate", "TWIST", "", " ", "swipe up!", "rotation",
                           "double  tap", "long_press", "Swipe-Left", "pinch "};
    std::vector<std::string> names(extra, extra + sizeof extra / sizeof extra[0]);
    for (int i = 0; i < 10; ++i) { names.push_back(Gestures::NameKey(i)); names.push_back(Gestures::NameLabel(i)); }
    const size_t base = names.size();
    for (int i = 0; i < 20000; ++i) {
        std::string t = names[r.Below((uint32_t)base)];
        const uint32_t how = r.Below(4);
        if (how == 0) {
            for (char& ch : t) if (r.Below(2) && ch >= 'a' && ch <= 'z') ch = char(ch - 32);
        } else if (how == 1) {
            const char seps[] = {' ', '_', '-'};
            // two draws, in a fixed order (C++ leaves argument order open; GCC on arm64 differs from x86-64)
            const char sep = seps[r.Below(3)];
            const uint32_t at = r.Below((uint32_t)t.size() + 1);
            t.insert(t.begin() + at, sep);
        } else if (how == 2) {
            t = DamagedText(r, t, " _-aeiouxyz", 11, true);
        }
        names.push_back(t);
    }
    for (size_t i = 0; i < names.size(); ++i) {
        ++compared;
        const std::string& n = names[i];
        if (!SameIntShown(Gestures::NameIndex(n), okay_input_gesture_name_index((const uint8_t*)n.data(), n.size()),
                          "name index", (int)i))
            ++bad;
    }
    const char* dirs[] = {"", "up", "down", "left", "right"};
    for (int kind = 0; kind < 6; ++kind)
        for (int d = 0; d < 5; ++d)
            for (int name = -1; name <= 10; ++name) {
                GestureEvent e;
                e.kind = (GestureKind)kind;
                e.directionName = dirs[d];
                ++compared;
                if (!SameIntShown(Matches(e, name), okay_input_gesture_matches(kind, d, name), "matches", kind * 100 + name))
                    ++bad;
            }
    ReportCount("names", compared, bad);
}

float OddFloat(InputRandom& r, float lo, float hi) { return RandomOdd(r, lo, hi, 1e30f, true); }

void CompareTouchMath() {
    InputRandom r(0x7A11u);
    int compared = 0, bad = 0, stopped = 0;
    for (int i = 0; i < 40000; ++i) {
        const V2C v{OddFloat(r, -3000, 3000), OddFloat(r, -3000, 3000)};
        const V2C m{OddFloat(r, -80, 80), OddFloat(r, -80, 80)};
        const float dt = OddFloat(r, -0.01f, 0.1f);
        const float friction = OddFloat(r, -2, 12);
        const V2C drawn{OddFloat(r, 0, 120), OddFloat(r, 0, 120)};
        const float minSize = OddFloat(r, -10, 100);
        ++compared;
        const Vec2 ct = FlingTrack(Vec2{v.x, v.y}, Vec2{m.x, m.y}, dt);
        const V2C ot = okay_input_fling_track(v, m, dt);
        bool ok = SameFloat(ct.x, ot.x, "fling track", i, true) && SameFloat(ct.y, ot.y, "fling track", i, true);
        Vec2 cv{v.x, v.y};
        V2C ov = v;
        const Vec2 cs = FlingStep(cv, friction, dt);
        const V2C os = okay_input_fling_step(&ov, friction, dt);
        if (cv.x == 0.0f && cv.y == 0.0f) ++stopped;
        ok = SameFloat(cs.x, os.x, "fling step", i, true) && SameFloat(cs.y, os.y, "fling step", i, true) && ok;
        ok = SameFloat(cv.x, ov.x, "fling speed", i, true) && SameFloat(cv.y, ov.y, "fling speed", i, true) && ok;
        const Vec2 cr = TouchTargetReach(Vec2{drawn.x, drawn.y}, minSize);
        const V2C orr = okay_input_touch_target_reach(drawn, minSize);
        ok = SameFloat(cr.x, orr.x, "reach", i, true) && SameFloat(cr.y, orr.y, "reach", i, true) && ok;
        if (!ok) ++bad;
    }
    ReportCount("finger maths", compared, bad);
    std::printf("flings stopped: %d\n", stopped);
}

void Timing() {
    if (!TimingWanted()) return;
    InputRandom r(0x77u);
    std::vector<TouchSample> samples;
    double t = 0;
    for (int i = 0; i < 20000; ++i) {
        TouchSample s;
        s.id = 1 + r.Below(2);
        const uint32_t p = r.Below(10);
        s.phase = p == 0 ? 0 : p == 1 ? 2 : 1;
        s.x = RandIn(r, 0, 1000);
        s.y = RandIn(r, 0, 1000);
        t += RandIn(r, 0, 0.05f);
        s.time = t;
        samples.push_back(s);
    }
    long long sink = 0;
    const double c = BestSeconds([&]() {
        GestureRecognizer g;
        std::vector<GestureEvent> ev;
        for (const TouchSample& s : samples) { ev.clear(); g.Feed(s, ev); sink += (long long)ev.size(); }
    });
    const double o = BestSeconds([&]() {
        const uint64_t h = okay_input_gesture_create();
        EventC ev[64];
        for (const TouchSample& s : samples) sink += (long long)okay_input_gesture_feed(h, s.id, s.phase, s.x, s.y, s.time, ev, 64);
        okay_input_gesture_destroy(h);
    });
    TimingLine("gesture feed", c, o, double(samples.size()), "sample");
    if (sink == 42) std::fprintf(stderr, "-\n");
}

}  // namespace

int main() {
    CompareRecognizer();
    CompareNames();
    CompareTouchMath();
    Timing();
    std::printf(DifferTotal() == 0 ? "identical\n" : "DIFFERENT\n");
    return 0;
}
