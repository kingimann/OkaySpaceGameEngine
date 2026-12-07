// A UI widget's turn and scale (engine/src/UI/UIFrameTransform.cpp: UIFrameTransformed, UIFrameLayoutToScreen,
// UIFramePointToLocal, UIFrameCorners and the affine helpers Mul, RotateScaleAround and Invert) against their OkayScript
// port (okayscript/engine/ui/frame_transform.okay through frame_transform_c.okay, compiled with `okayscript build --emit
// obj` and linked here). The engine's own .cpp is compiled here unchanged, with the three scene facts it reads
// (GetUIScreenRect, OwningUIParent and GameObject::GetComponent<UIFrame>) answered from a table of random widgets by
// macros that rename them before it is included: every widget has a parent (or none, or a loop back to itself or an
// ancestor, which the 64-step guards end), a rect (or none), and a frame (or none) with rotations, scales and pivots
// that are ordinary, zero, negative, huge, NaN or infinite. For every widget: whether it is transformed, its layout to
// screen map, its corners and random screen points brought into it must be the same bits (or both a NaN). The helpers
// are compared on their own too. The C++ is compiled with correctly rounded sinf and cosf (below).
// With OKAY_INTEROP_TIMING=1 it also times both sides. Our own code.
#include "c_abi.hpp"

#include "okay/Components/UIElement.hpp"
#include "okay/Components/UIFrame.hpp"
#include "okay/UI/UIFrameTransform.hpp"

#include <cmath>
#include <cstdint>
#include <vector>

// The table of widgets the renamed scene calls read.
namespace okay {
struct TestFrame {
    float rotation;
    Vec2 scale;
    Vec2 pivot;
};
struct TestGO {
    int index;
    template <class T>
    TestFrame* GetComponent() const;
};
bool TestRect(TestGO* go, float sw, float sh, Vec2& o, Vec2& sz);
TestGO* TestParent(TestGO* go);
} // namespace okay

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
#define GameObject TestGO
#define GetUIScreenRect TestRect
#define OwningUIParent TestParent
#include "../../../engine/src/UI/UIFrameTransform.cpp"
#undef GameObject
#undef GetUIScreenRect
#undef OwningUIParent
#undef sin
#undef cos

#include "compare_util.hpp"

#include <cmath>
#include <cstdio>
#include <limits>

namespace {
// frame_transform.okay's Frame (48 bytes).
struct Frame {
    int32_t parent;
    bool hasRect;
    float ox, oy, sw, sh;
    bool hasFrame;
    float rotation, scaleX, scaleY, pivotX, pivotY;
};
static_assert(sizeof(Frame) == 48 && sizeof(okay::UIFrameAffine) == 24, "frame_transform.okay's Frame and Affine");

std::vector<Frame> g_frames;
std::vector<okay::TestGO> g_gos;
std::vector<okay::TestFrame> g_tf;
} // namespace

namespace okay {
template <class T>
TestFrame* TestGO::GetComponent() const {
    return g_frames[(size_t)index].hasFrame ? &g_tf[(size_t)index] : nullptr;
}
bool TestRect(TestGO* go, float, float, Vec2& o, Vec2& sz) {
    const Frame& f = g_frames[(size_t)go->index];
    if (!f.hasRect) return false;
    o = Vec2{f.ox, f.oy};
    sz = Vec2{f.sw, f.sh};
    return true;
}
TestGO* TestParent(TestGO* go) {
    const int p = g_frames[(size_t)go->index].parent;
    return p < 0 ? nullptr : &g_gos[(size_t)p];
}
} // namespace okay

using okay::Vec2;
using okay::UIFrameAffine;
using Aff = okay::Aff;

extern "C" {
OKAY_C bool okay_ui_frame_transformed(const Frame* f, uint64_t n, int32_t i);
OKAY_C bool okay_ui_frame_layout_to_screen(const Frame* f, uint64_t n, int32_t i, UIFrameAffine* out);
OKAY_C bool okay_ui_frame_point_to_local(const Frame* f, uint64_t n, int32_t i, Vec2 screen, Vec2* local);
OKAY_C bool okay_ui_frame_corners(const Frame* f, uint64_t n, int32_t i, Vec2* out, uint64_t room);
OKAY_C UIFrameAffine okay_ui_frame_mul(UIFrameAffine p, UIFrameAffine l);
OKAY_C UIFrameAffine okay_ui_frame_rotate_scale_around(Vec2 pivot, float degrees, Vec2 scale);
OKAY_C bool okay_ui_frame_invert(UIFrameAffine m, UIFrameAffine* out);
}

namespace {

InputRandom rnd(0xF4A3E7A2B10C0DE5ULL);
const float kNaN = std::numeric_limits<float>::quiet_NaN();
const float kInf = std::numeric_limits<float>::infinity();
int g_bad = 0;

bool SameF(float a, float b, const char* what, int i) {
    if (SameFloat(a, b, what, i, true)) return true;
    ++g_bad;
    return false;
}
bool SameI(long long a, long long b, const char* what, int i) {
    if (SameIntShown(a, b, what, i)) return true;
    ++g_bad;
    return false;
}
bool SameAff(const UIFrameAffine& a, const UIFrameAffine& b, const char* what, int i) {
    bool ok = SameF(a.a, b.a, what, i);
    ok = SameF(a.b, b.b, what, i) && ok;
    ok = SameF(a.tx, b.tx, what, i) && ok;
    ok = SameF(a.c, b.c, what, i) && ok;
    ok = SameF(a.d, b.d, what, i) && ok;
    return SameF(a.ty, b.ty, what, i) && ok;
}
UIFrameAffine FromAff(const Aff& m) {
    UIFrameAffine u;
    u.a = m.a; u.b = m.b; u.tx = m.tx; u.c = m.c; u.d = m.d; u.ty = m.ty;
    return u;
}
Aff ToAff(const UIFrameAffine& u) {
    Aff m;
    m.a = u.a; m.b = u.b; m.tx = u.tx; m.c = u.c; m.d = u.d; m.ty = u.ty;
    return m;
}

float Odd(float lo, float hi, float special) {
    switch (rnd.Below(30)) {
    case 0: return kNaN;
    case 1: return kInf;
    case 2: return -kInf;
    case 3: return -0.0f;
    case 4: return 0.0f;
    case 5: return special;
    case 6: return -special;
    default: break;
    }
    return RandIn(rnd, lo, hi);
}
float Rotation() {
    switch (rnd.Below(8)) {
    case 0: case 1: return 0.0f;
    case 2: return float(int(rnd.Below(9)) - 4) * 45.0f;
    case 3: return Odd(-1.0e6f, 1.0e6f, 1.0e30f);
    default: return RandIn(rnd, -720.0f, 720.0f);
    }
}
float ScaleV() {
    switch (rnd.Below(8)) {
    case 0: case 1: case 2: return 1.0f;
    case 3: return Odd(-3.0f, 3.0f, 1.0e-30f);
    default: return RandIn(rnd, 0.1f, 3.0f);
    }
}
float PivotV() {
    switch (rnd.Below(6)) {
    case 0: return 0.0f;
    case 1: return 0.5f;
    case 2: return 1.0f;
    case 3: return Odd(-1.0f, 2.0f, 1.0e20f);
    default: return RandIn(rnd, 0.0f, 1.0f);
    }
}

void RandomForest(int n) {
    g_frames.assign((size_t)n, Frame{});
    g_gos.resize((size_t)n);
    g_tf.resize((size_t)n);
    for (int i = 0; i < n; ++i) {
        Frame& f = g_frames[(size_t)i];
        const uint32_t pk = rnd.Below(10);
        f.parent = (i == 0 || pk == 0) ? -1 : pk == 1 ? int(rnd.Below(uint32_t(n))) : int(rnd.Below(uint32_t(i)));
        f.hasRect = rnd.Below(12) != 0;
        f.ox = rnd.Below(10) == 0 ? Odd(-2000.0f, 2000.0f, 1.0e30f) : RandIn(rnd, -100.0f, 1500.0f);
        f.oy = rnd.Below(10) == 0 ? Odd(-2000.0f, 2000.0f, 1.0e30f) : RandIn(rnd, -100.0f, 900.0f);
        f.sw = rnd.Below(10) == 0 ? Odd(-50.0f, 50.0f, 1.0e30f) : RandIn(rnd, 0.0f, 600.0f);
        f.sh = rnd.Below(10) == 0 ? Odd(-50.0f, 50.0f, 1.0e30f) : RandIn(rnd, 0.0f, 400.0f);
        f.hasFrame = rnd.Below(4) != 0;
        f.rotation = Rotation();
        f.scaleX = ScaleV();
        f.scaleY = ScaleV();
        f.pivotX = PivotV();
        f.pivotY = PivotV();
        g_gos[(size_t)i].index = i;
        g_tf[(size_t)i] = okay::TestFrame{f.rotation, Vec2{f.scaleX, f.scaleY}, Vec2{f.pivotX, f.pivotY}};
    }
}

long long g_widgets = 0, g_transformed = 0, g_points = 0, g_inside = 0, g_noRect = 0, g_singular = 0;

void Widgets(int forests) {
    for (int r = 0; r < forests; ++r) {
        const int n = 1 + int(rnd.Below(14));
        RandomForest(n);
        const Frame* f = g_frames.data();
        for (int i = 0; i < n; ++i) {
            ++g_widgets;
            okay::TestGO* go = &g_gos[(size_t)i];
            const bool t = okay::UIFrameTransformed(go);
            SameI(t, okay_ui_frame_transformed(f, (uint64_t)n, i), "transformed", r);
            if (t) ++g_transformed;
            UIFrameAffine a, b;
            const bool la = okay::UIFrameLayoutToScreen(go, 1280.0f, 720.0f, a);
            const bool lb = okay_ui_frame_layout_to_screen(f, (uint64_t)n, i, &b);
            if (!la) ++g_noRect;
            if (SameI(la, lb, "layout to screen", r)) SameAff(a, b, "layout to screen map", r);
            Vec2 ca[4], cb[4];
            const bool ka = okay::UIFrameCorners(go, 1280.0f, 720.0f, ca);
            const bool kb = okay_ui_frame_corners(f, (uint64_t)n, i, cb, 4);
            if (SameI(ka, kb, "corners", r) && ka)
                for (int k = 0; k < 4; ++k) {
                    SameF(ca[k].x, cb[k].x, "corner x", r);
                    SameF(ca[k].y, cb[k].y, "corner y", r);
                }
            for (int p = 0; p < 6; ++p) {
                ++g_points;
                Vec2 s;
                s.x = p == 0 ? Odd(-100.0f, 1400.0f, 1.0e30f) : RandIn(rnd, -100.0f, 1400.0f);
                s.y = RandIn(rnd, -100.0f, 800.0f);
                Vec2 qa{-7.0f, -7.0f}, qb{-7.0f, -7.0f};
                const bool pa = okay::UIFramePointToLocal(go, s, 1280.0f, 720.0f, qa);
                const bool pb = okay_ui_frame_point_to_local(f, (uint64_t)n, i, s, &qb);
                if (!pa) ++g_singular;
                if (pa && qa.x >= 0.0f && qa.y >= 0.0f && qa.x < g_frames[(size_t)i].sw && qa.y < g_frames[(size_t)i].sh)
                    ++g_inside;
                SameI(pa, pb, "point to local", r);
                SameF(qa.x, qb.x, "local x", r);
                SameF(qa.y, qb.y, "local y", r);
            }
        }
    }
}

UIFrameAffine RandomAff() {
    UIFrameAffine m;
    m.a = Odd(-3.0f, 3.0f, 1.0e20f);
    m.b = Odd(-3.0f, 3.0f, 1.0e-20f);
    m.tx = Odd(-1000.0f, 1000.0f, 1.0e30f);
    m.c = Odd(-3.0f, 3.0f, 1.0e20f);
    m.d = Odd(-3.0f, 3.0f, 1.0e-20f);
    m.ty = Odd(-1000.0f, 1000.0f, 1.0e30f);
    if (rnd.Below(6) == 0) { m.b = 0.0f; m.c = 0.0f; m.d = m.a * 1.0e-4f; }   // near singular
    return m;
}

int Helpers(int n) {
    const int before = g_bad;
    for (int i = 0; i < n; ++i) {
        const UIFrameAffine p = RandomAff();
        const UIFrameAffine l = RandomAff();
        SameAff(FromAff(okay::Mul(ToAff(p), ToAff(l))), okay_ui_frame_mul(p, l), "mul", i);
        Vec2 pv, sc;
        pv.x = Odd(-500.0f, 500.0f, 1.0e20f);
        pv.y = Odd(-500.0f, 500.0f, 1.0e20f);
        sc.x = Odd(-3.0f, 3.0f, 1.0e-20f);
        sc.y = Odd(-3.0f, 3.0f, 1.0e-20f);
        const float deg = rnd.Below(4) == 0 ? Odd(-1.0e7f, 1.0e7f, 1.0e30f) : RandIn(rnd, -360.0f, 360.0f);
        SameAff(FromAff(okay::RotateScaleAround(pv, deg, sc)), okay_ui_frame_rotate_scale_around(pv, deg, sc), "rotate", i);
        Aff ia;
        UIFrameAffine ib;
        const bool oa = okay::Invert(ToAff(p), ia);
        const bool ob = okay_ui_frame_invert(p, &ib);
        if (SameI(oa, ob, "invert", i) && oa) SameAff(FromAff(ia), ib, "inverse", i);
    }
    return g_bad - before;
}

void Timing() {
    RandomForest(8);
    for (Frame& f : g_frames) {
        f.hasRect = true;
        f.hasFrame = true;
        f.rotation = 30.0f;
        f.scaleX = f.scaleY = 1.5f;
        f.pivotX = f.pivotY = 0.5f;
    }
    for (size_t i = 0; i < g_frames.size(); ++i) {
        g_frames[i].parent = int(i) - 1;
        g_tf[i] = okay::TestFrame{30.0f, Vec2{1.5f, 1.5f}, Vec2{0.5f, 0.5f}};
    }
    const int calls = 20000;
    volatile float sink = 0.0f;
    okay::TestGO* go = &g_gos.back();
    const double cpp = BestSeconds([&] {
        for (int i = 0; i < calls; ++i) {
            Vec2 q;
            okay::UIFramePointToLocal(go, Vec2{float(i % 640), 300.0f}, 1280.0f, 720.0f, q);
            sink = sink + q.x;
        }
    });
    const double oks = BestSeconds([&] {
        for (int i = 0; i < calls; ++i) {
            Vec2 q;
            okay_ui_frame_point_to_local(g_frames.data(), g_frames.size(), int(g_frames.size()) - 1,
                                         Vec2{float(i % 640), 300.0f}, &q);
            sink = sink + q.x;
        }
    });
    TimingLine("point to local 8", cpp, oks, calls, "call");
}

} // namespace

int main() {
    Widgets(6000);
    std::printf("widgets: %lld (transformed: %lld, no rect: %lld), screen points: %lld (inside: %lld, not mapped: %lld)\n",
                g_widgets, g_transformed, g_noRect, g_points, g_inside, g_singular);
    ReportCount("frame widgets", int(g_widgets), g_bad);
    DifferTotal() = g_bad;
    const int h = Helpers(60000);
    ReportCount("affine helpers", 60000, h);
    DifferTotal() = g_bad;
    if (TimingWanted()) Timing();
    std::printf("%s\n", DifferTotal() == 0 ? "identical" : "DIFFERENT");
    return DifferTotal() == 0 ? 0 : 1;
}
