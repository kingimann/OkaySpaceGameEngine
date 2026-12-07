// Game UI focus (engine/src/UI/FocusGraph.cpp: okay::FocusGraph and FocusScore; engine/src/UI/UIFocus.cpp: UIFocus's
// source and pulse clock, UIFocusPulseAlpha and ResolveUIFocusStyle's accessibility rules) against their OkayScript port
// (okayscript/engine/ui/focus.okay through focus_c.okay, compiled with `okayscript build --emit obj` and linked here).
// Random graphs are built and changed by random sequences of calls on both sides (adds with new, automatic and repeated
// ids, rectangles on grids so rows and columns tie, removes, enabling, links, focus traps pushed and popped, focus set
// and moved by every direction with random wrap options); after every call the result and the focus must be equal, and
// every few calls the whole graph: its nodes field by field, the candidates, the tab and reading orders, First, Last
// and a move from every node (and from no node) in all six directions. FocusScore is compared bit for bit on random
// rectangles with NaN, infinities and -0; the ring's pulse alpha on random times; the accessibility rules on random
// settings (the C++ with no widget, so with the default ring); UIFocus's calls as random sequences.
// The positions are finite: std::stable_sort's order is only defined for a strict weak order, which NaN breaks.
// The pulse calls sin, correctly rounded on both sides here (below).
// With OKAY_INTEROP_TIMING=1 it also times both sides. Our own code.
#include "c_abi.hpp"

#include "../../../engine/src/UI/FocusGraph.cpp"
#include "okay/UI/UIFocus.hpp"
#include "okay/Core/AccessibilitySettings.hpp"
#include "okay/Components/UITheme.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/Transform.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>

// The engine's code below calls the C library's float sinf and cosf, which glibc rounds to within one unit but not
// always correctly (about 1 call in 80 for these angles differs from the correctly rounded result); the port calls
// okay.math's, which are correctly rounded. So that the check stays bit for bit, the C++ is compiled here with sin and
// cos of a float computed in double and rounded once (the same result as okay.math's on 2,000,000 probed angles), on
// every platform. The engine itself keeps the C library's.
namespace std {
inline float OkayTestSin(float x) { return float(std::sin(double(x))); }
inline float OkayTestCos(float x) { return float(std::cos(double(x))); }
inline double OkayTestSin(double x) { return std::sin(x); }
inline double OkayTestCos(double x) { return std::cos(x); }
}  // namespace std
#define sin OkayTestSin
#define cos OkayTestCos
#include "../../../engine/src/UI/UIFocus.cpp"
#undef sin
#undef cos

#include "compare_util.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <vector>

using namespace okay;

// UIFocus.cpp reads the accessibility settings; the rest of the engine is not linked, so the test holds them.
namespace {
AccessibilitySettings g_access;
}
const AccessibilitySettings& okay::Accessibility::Get() { return g_access; }

namespace {
struct Access {
    float focusThicknessScale;
    bool reduceMotion, reduceFlashing, focusHighVisibility;
};
struct RingState {
    int32_t source;
    bool manualPulse;
    float pulseTime;
};
} // namespace

extern "C" {
OKAY_C uint64_t okay_ui_focus_create();
OKAY_C void okay_ui_focus_destroy(uint64_t h);
OKAY_C void okay_ui_focus_clear(uint64_t h);
OKAY_C int32_t okay_ui_focus_add(uint64_t h, FocusNode n);
OKAY_C int32_t okay_ui_focus_add_rect(uint64_t h, float x, float y, float w, float hgt, int32_t group);
OKAY_C bool okay_ui_focus_remove(uint64_t h, int32_t id);
OKAY_C bool okay_ui_focus_set_enabled(uint64_t h, int32_t id, bool on);
OKAY_C bool okay_ui_focus_set_link(uint64_t h, int32_t id, int32_t dir, int32_t target);
OKAY_C uint64_t okay_ui_focus_nodes(uint64_t h, FocusNode* out, uint64_t room);
OKAY_C void okay_ui_focus_push_trap(uint64_t h, int32_t group);
OKAY_C int32_t okay_ui_focus_pop_trap(uint64_t h);
OKAY_C bool okay_ui_focus_trapped(uint64_t h);
OKAY_C int32_t okay_ui_focus_active_trap(uint64_t h);
OKAY_C uint64_t okay_ui_focus_candidates(uint64_t h, int32_t* out, uint64_t room);
OKAY_C uint64_t okay_ui_focus_tab_order(uint64_t h, int32_t* out, uint64_t room);
OKAY_C uint64_t okay_ui_focus_reading_order(uint64_t h, int32_t* out, uint64_t room);
OKAY_C int32_t okay_ui_focus_first(uint64_t h);
OKAY_C int32_t okay_ui_focus_last(uint64_t h);
OKAY_C int32_t okay_ui_focus_move(uint64_t h, int32_t from, int32_t dir, FocusOptions o);
OKAY_C int32_t okay_ui_focus_focus(uint64_t h);
OKAY_C bool okay_ui_focus_set_focus(uint64_t h, int32_t id);
OKAY_C void okay_ui_focus_clear_focus(uint64_t h);
OKAY_C int32_t okay_ui_focus_navigate(uint64_t h, int32_t dir, FocusOptions o);
OKAY_C float okay_ui_focus_score(FocusNode from, FocusNode to, float dx, float dy, float w);
OKAY_C UIFocusStyle okay_ui_focus_apply_access(UIFocusStyle s, Access a);
OKAY_C float okay_ui_focus_pulse_alpha(UIFocusStyle s, float t);
OKAY_C bool okay_ui_focus_ring_step(RingState* s, int32_t op, float t);
}
static_assert(sizeof(FocusNode) == 48 && sizeof(FocusOptions) == 16 && sizeof(UIFocusStyle) == 28 &&
              sizeof(Access) == 8 && sizeof(RingState) == 12, "focus.okay's Node, Options, Style, Access and RingState");

namespace {

InputRandom rnd(0x5EC0F0C05A11D00DULL);
const float kNaN = std::numeric_limits<float>::quiet_NaN();
const float kInf = std::numeric_limits<float>::infinity();

int g_bad = 0;
bool SameI(long long a, long long b, const char* what, int i) {
    if (SameIntShown(a, b, what, i)) return true;
    ++g_bad;
    return false;
}
bool SameF(float a, float b, const char* what, int i) {
    if (SameFloat(a, b, what, i, true)) return true;   // or both a NaN (its sign is not the source's choice)
    ++g_bad;
    return false;
}

// A coordinate on a coarse grid (so centres and edges tie) or anywhere.
float Coord(float lo, float hi) {
    if (rnd.Below(3) == 0) return lo + (hi - lo) * float(rnd.Below(1 << 20)) / float(1 << 20);
    const float step = 8.0f;
    const uint32_t cells = uint32_t((hi - lo) / step);
    return lo + step * float(rnd.Below(cells + 1));
}
float Size() {
    switch (rnd.Below(10)) {
    case 0: return 0.0f;
    case 1: return float(rnd.Below(4));
    default: break;
    }
    const float a = 8.0f * float(1 + rnd.Below(12));
    return a;
}

FocusNode RandomNode(int maxId) {
    FocusNode n;
    const uint32_t idPick = rnd.Below(4);
    n.id = idPick == 0 ? 0 : int(rnd.Below(uint32_t(maxId))) + (idPick == 1 ? -2 : 1);
    n.x = Coord(-50.0f, 600.0f);
    n.y = Coord(-50.0f, 400.0f);
    n.w = Size();
    n.h = Size();
    n.enabled = rnd.Below(6) != 0;
    n.group = rnd.Below(3) == 0 ? int(rnd.Below(3)) : 0;
    const int tabs[7] = {-1, 0, 0, 0, 1, 2, 3};
    n.tabIndex = tabs[rnd.Below(7)];
    for (int d = 0; d < 4; ++d) {
        const uint32_t k = rnd.Below(8);
        n.link[d] = k == 0 ? -1 : k == 1 ? int(rnd.Below(uint32_t(maxId))) + 1 : 0;
    }
    return n;
}

FocusOptions RandomOptions() {
    FocusOptions o;
    const uint32_t v = rnd.Below(3);
    const uint32_t hz = rnd.Below(3);
    o.vertical = FocusWrap(v);
    o.horizontal = FocusWrap(hz);
    const uint32_t wk = rnd.Below(6);
    o.sidewaysWeight = wk == 0 ? 0.0f : wk == 1 ? 0.5f : 2.0f;
    o.tabWraps = rnd.Below(4) != 0;
    return o;
}

bool SameNode(const FocusNode& a, const FocusNode& b, int i) {
    bool ok = SameI(a.id, b.id, "node id", i);
    ok = SameF(a.x, b.x, "node x", i) && ok;
    ok = SameF(a.y, b.y, "node y", i) && ok;
    ok = SameF(a.w, b.w, "node w", i) && ok;
    ok = SameF(a.h, b.h, "node h", i) && ok;
    ok = SameI(a.enabled, b.enabled, "node enabled", i) && ok;
    ok = SameI(a.group, b.group, "node group", i) && ok;
    ok = SameI(a.tabIndex, b.tabIndex, "node tabIndex", i) && ok;
    for (int d = 0; d < 4; ++d) ok = SameI(a.link[d], b.link[d], "node link", i) && ok;
    return ok;
}

// One of the order getters (with the calling convention of the C interface, ms_abi in the stand-ins run).
using ListGetter = OKAY_C uint64_t (*)(uint64_t, int32_t*, uint64_t);

bool SameList(const std::vector<int>& a, uint64_t h, ListGetter get, const char* what,
              int i) {
    int32_t buf[256];
    const uint64_t n = get(h, buf, 256);
    if (!SameI((long long)a.size(), (long long)n, what, i)) return false;
    for (size_t k = 0; k < a.size() && k < 256; ++k)
        if (!SameI(a[k], buf[k], what, i)) return false;
    return true;
}

long long g_graphChecks = 0, g_moves = 0, g_steps = 0, g_trapsPushed = 0, g_wrapped = 0;

// The whole graph, its orders and every move.
void CheckAll(const FocusGraph& g, uint64_t h, int step) {
    ++g_graphChecks;
    FocusNode buf[256];
    const uint64_t n = okay_ui_focus_nodes(h, buf, 256);
    if (SameI((long long)g.Size(), (long long)n, "node count", step))
        for (size_t k = 0; k < g.Size(); ++k) SameNode(g.Nodes()[k], buf[k], step);
    SameList(g.Candidates(), h, okay_ui_focus_candidates, "candidates", step);
    SameList(g.TabOrder(), h, okay_ui_focus_tab_order, "tab order", step);
    SameList(g.ReadingOrder(), h, okay_ui_focus_reading_order, "reading order", step);
    SameI(g.First(), okay_ui_focus_first(h), "first", step);
    SameI(g.Last(), okay_ui_focus_last(h), "last", step);
    std::vector<int> froms{0, 9999};
    for (const FocusNode& nd : g.Nodes()) froms.push_back(nd.id);
    for (int from : froms)
        for (int d = 0; d < 6; ++d) {
            const FocusOptions o = RandomOptions();
            const int a = g.Move(from, FocusDir(d), o);
            const int b = okay_ui_focus_move(h, from, d, o);
            SameI(a, b, "move", step);
            if (a == from && d < 4) ++g_wrapped;
            ++g_moves;
        }
}

void Graphs(int rounds, int steps) {
    for (int r = 0; r < rounds; ++r) {
        FocusGraph g;
        const uint64_t h = okay_ui_focus_create();
        const int maxId = 4 + int(rnd.Below(36));
        for (int s = 0; s < steps; ++s) {
            ++g_steps;
            const uint32_t op = rnd.Below(100);
            if (op < 30) {
                const FocusNode n = RandomNode(maxId);
                SameI(g.Add(n), okay_ui_focus_add(h, n), "add", s);
            } else if (op < 36) {
                const float x = Coord(0.0f, 500.0f);
                const float y = Coord(0.0f, 300.0f);
                const float w = Size();
                const float hh = Size();
                const int grp = int(rnd.Below(3));
                SameI(g.Add(x, y, w, hh, grp), okay_ui_focus_add_rect(h, x, y, w, hh, grp), "add rect", s);
            } else if (op < 42) {
                const int id = int(rnd.Below(uint32_t(maxId + 2)));
                SameI(g.Remove(id), okay_ui_focus_remove(h, id), "remove", s);
            } else if (op < 48) {
                const int id = int(rnd.Below(uint32_t(maxId + 2)));
                const bool on = rnd.Below(2) == 0;
                SameI(g.SetEnabled(id, on), okay_ui_focus_set_enabled(h, id, on), "set enabled", s);
            } else if (op < 54) {
                const int id = int(rnd.Below(uint32_t(maxId + 2)));
                const int d = int(rnd.Below(6));
                const int t = int(rnd.Below(uint32_t(maxId + 2))) - 1;
                SameI(g.SetLink(id, FocusDir(d), t), okay_ui_focus_set_link(h, id, d, t), "set link", s);
            } else if (op < 58) {
                const int grp = int(rnd.Below(4));
                g.PushTrap(grp);
                okay_ui_focus_push_trap(h, grp);
                ++g_trapsPushed;
            } else if (op < 62) {
                SameI(g.PopTrap(), okay_ui_focus_pop_trap(h), "pop trap", s);
            } else if (op < 68) {
                const int id = int(rnd.Below(uint32_t(maxId + 2)));
                SameI(g.SetFocus(id), okay_ui_focus_set_focus(h, id), "set focus", s);
            } else if (op < 69) {
                g.ClearFocus();
                okay_ui_focus_clear_focus(h);
            } else if (op < 98) {
                const int d = int(rnd.Below(6));
                const FocusOptions o = RandomOptions();
                SameI(g.Navigate(FocusDir(d), o), okay_ui_focus_navigate(h, d, o), "navigate", s);
            } else {
                g.Clear();
                okay_ui_focus_clear(h);
            }
            SameI(g.Focus(), okay_ui_focus_focus(h), "focus", s);
            SameI(g.Trapped(), okay_ui_focus_trapped(h), "trapped", s);
            SameI(g.ActiveTrap(), okay_ui_focus_active_trap(h), "active trap", s);
            if (s % 8 == 7) CheckAll(g, h, s);
        }
        CheckAll(g, h, steps);
        okay_ui_focus_destroy(h);
    }
}

float OddCoord() {
    switch (rnd.Below(30)) {
    case 0: return kNaN;
    case 1: return kInf;
    case 2: return -kInf;
    case 3: return -0.0f;
    case 4: return 0.0f;
    case 5: return 3.0e38f;
    default: break;
    }
    return RandIn(rnd, -500.0f, 500.0f);
}

int Scores(int n) {
    const int before = g_bad;
    for (int i = 0; i < n; ++i) {
        FocusNode a, b;
        a.x = OddCoord();
        a.y = OddCoord();
        a.w = OddCoord();
        a.h = OddCoord();
        b.x = OddCoord();
        b.y = OddCoord();
        b.w = OddCoord();
        b.h = OddCoord();
        const float dirs[4][2] = {{0, -1}, {0, 1}, {-1, 0}, {1, 0}};
        const uint32_t d = rnd.Below(4);
        const float w = rnd.Below(5) == 0 ? OddCoord() : 2.0f;
        SameF(FocusScore(a, b, dirs[d][0], dirs[d][1], w), okay_ui_focus_score(a, b, dirs[d][0], dirs[d][1], w), "score", i);
    }
    return g_bad - before;
}

bool SameStyle(const UIFocusStyle& a, const UIFocusStyle& b, int i) {
    bool ok = SameF(a.color.r, b.color.r, "style r", i);
    ok = SameF(a.color.g, b.color.g, "style g", i) && ok;
    ok = SameF(a.color.b, b.color.b, "style b", i) && ok;
    ok = SameF(a.color.a, b.color.a, "style a", i) && ok;
    ok = SameF(a.thickness, b.thickness, "style thickness", i) && ok;
    ok = SameF(a.padding, b.padding, "style padding", i) && ok;
    ok = SameI(a.pulse, b.pulse, "style pulse", i) && ok;
    return SameI(a.highVisibility, b.highVisibility, "style high visibility", i) && ok;
}

int Styles(int n) {
    const int before = g_bad;
    for (int i = 0; i < n; ++i) {
        const uint32_t k = rnd.Below(12);
        g_access.focusThicknessScale = k == 0 ? kNaN : k == 1 ? kInf : k == 2 ? -1.0f : k == 3 ? 0.0f : RandIn(rnd, 0.0f, 10.0f);
        g_access.reduceMotion = rnd.Below(3) == 0;
        g_access.reduceFlashing = rnd.Below(3) == 0;
        g_access.focusHighVisibility = rnd.Below(2) == 0;
        const Access a{g_access.focusThicknessScale, g_access.reduceMotion, g_access.reduceFlashing,
                       g_access.focusHighVisibility};
        const UIFocusStyle cpp = ResolveUIFocusStyle(nullptr);
        SameStyle(cpp, okay_ui_focus_apply_access(UIFocusStyle{}, a), i);
    }
    g_access = AccessibilitySettings{};
    return g_bad - before;
}

int Pulses(int n) {
    const int before = g_bad;
    for (int i = 0; i < n; ++i) {
        UIFocusStyle s;
        s.pulse = rnd.Below(5) != 0;
        const uint32_t k = rnd.Below(40);
        const float t = k == 0 ? kNaN : k == 1 ? kInf : k == 2 ? -0.0f : k < 10 ? RandIn(rnd, -1.0e5f, 1.0e5f)
                                                                       : RandIn(rnd, 0.0f, 600.0f);
        UIFocus::SetPulseTime(t);
        const float a = UIFocusPulseAlpha(s);
        const float b = okay_ui_focus_pulse_alpha(s, t);
        if (!(a != a && b != b)) SameF(a, b, "pulse alpha", i);
    }
    UIFocus::Reset();
    return g_bad - before;
}

int Rings(int n) {
    const int before = g_bad;
    UIFocus::Reset();
    RingState st{0, false, 0.0f};
    for (int i = 0; i < n; ++i) {
        const int op = int(rnd.Below(6));
        const float t = RandIn(rnd, 0.0f, 100.0f);
        switch (op) {
        case 0: UIFocus::NoteKeyboard(); break;
        case 1: UIFocus::NotePointer(); break;
        case 2: UIFocus::NoteScript(); break;
        case 3: UIFocus::Reset(); break;
        case 4: UIFocus::SetPulseTime(t); break;
        default: UIFocus::ClearManualPulse(); break;
        }
        const bool vis = okay_ui_focus_ring_step(&st, op, t);
        SameI(UIFocus::RingVisible(), vis, "ring visible", i);
        SameI((int)UIFocus::Current(), st.source, "ring source", i);
        if (st.manualPulse) SameF(UIFocus::PulseTime(), st.pulseTime, "pulse time", i);
    }
    UIFocus::Reset();
    return g_bad - before;
}

void Timing() {
    FocusGraph g;
    const uint64_t h = okay_ui_focus_create();
    for (int r = 0; r < 6; ++r)
        for (int c = 0; c < 8; ++c) {
            g.Add(40.0f * c, 30.0f * r, 32.0f, 24.0f);
            okay_ui_focus_add_rect(h, 40.0f * c, 30.0f * r, 32.0f, 24.0f, 0);
        }
    const FocusOptions o;
    const int calls = 20000;
    volatile int sink = 0;
    const double cpp = BestSeconds([&] {
        for (int i = 0; i < calls; ++i) sink = sink + g.Move(1 + i % 48, FocusDir(i % 6), o);
    });
    const double oks = BestSeconds([&] {
        for (int i = 0; i < calls; ++i) sink = sink + okay_ui_focus_move(h, 1 + i % 48, i % 6, o);
    });
    TimingLine("focus move (48)", cpp, oks, calls, "call");
    okay_ui_focus_destroy(h);
}

} // namespace

int main() {
    const int before = g_bad;
    Graphs(300, 120);
    std::printf("graphs: 300, steps: %lld, full checks: %lld, moves: %lld (stayed put: %lld), traps pushed: %lld\n",
                g_steps, g_graphChecks, g_moves, g_wrapped, g_trapsPushed);
    ReportCount("focus graphs", int(g_steps + g_graphChecks), g_bad - before);
    DifferTotal() = g_bad;
    ReportCount("focus scores", 50000, Scores(50000));
    ReportCount("ring styles", 20000, Styles(20000));
    ReportCount("ring pulses", 50000, Pulses(50000));
    ReportCount("ring calls", 20000, Rings(20000));
    DifferTotal() = g_bad;
    if (TimingWanted()) Timing();
    std::printf("%s\n", DifferTotal() == 0 ? "identical" : "DIFFERENT");
    return DifferTotal() == 0 ? 0 : 1;
}
