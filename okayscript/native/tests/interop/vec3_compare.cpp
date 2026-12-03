// The second comparative port (docs/scripting/okayscript_systems_design.md section 29): okay::Vec3
// (engine/include/okay/Math/Vec3.hpp, the C++ original) against its OkayScript port (okayscript/engine/math/vec3.okay,
// compiled with `okayscript build --emit obj` and linked here). Every function is called on the same pseudo-random
// inputs; the float results must be the same bits. With OKAY_INTEROP_TIMING=1 it also times a small simulation loop
// on both sides (to standard error, so the expected output stays fixed). Our own code.
#include "okay/Math/Vec3.hpp"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

using okay::Vec3;

extern "C" {
Vec3 okay_vec3_add(Vec3 a, Vec3 b);
Vec3 okay_vec3_sub(Vec3 a, Vec3 b);
Vec3 okay_vec3_mul(Vec3 a, float s);
Vec3 okay_vec3_div(Vec3 a, float s);
Vec3 okay_vec3_neg(Vec3 a);
bool okay_vec3_equals(Vec3 a, Vec3 b);
float okay_vec3_dot(Vec3 a, Vec3 b);
Vec3 okay_vec3_cross(Vec3 a, Vec3 b);
float okay_vec3_magnitude(Vec3 a);
Vec3 okay_vec3_normalized(Vec3 a);
float okay_vec3_distance(Vec3 a, Vec3 b);
Vec3 okay_vec3_lerp(Vec3 a, Vec3 b, float t);
Vec3 okay_vec3_lerp_unclamped(Vec3 a, Vec3 b, float t);
Vec3 okay_vec3_move_towards(Vec3 a, Vec3 b, float d);
Vec3 okay_vec3_reflect(Vec3 v, Vec3 n);
Vec3 okay_vec3_project(Vec3 a, Vec3 b);
Vec3 okay_vec3_project_on_plane(Vec3 a, Vec3 n);
Vec3 okay_vec3_clamp_magnitude(Vec3 v, float m);
Vec3 okay_vec3_scale(Vec3 a, Vec3 b);
Vec3 okay_vec3_min(Vec3 a, Vec3 b);
Vec3 okay_vec3_max(Vec3 a, Vec3 b);
Vec3 okay_vec3_abs(Vec3 a);
Vec3 okay_vec3_smooth_damp(Vec3 current, Vec3 target, Vec3* velocity, float smoothTime, float deltaTime, float maxSpeed);
float okay_vec3_bench(int32_t n);
}

namespace {

// xorshift64* (a fixed sequence, so every run checks the same inputs).
uint64_t state = 0x9E3779B97F4A7C15ULL;
uint64_t Next() {
    state ^= state >> 12;
    state ^= state << 25;
    state ^= state >> 27;
    return state * 0x2545F4914F6CDD1DULL;
}
// A number: mostly in [-100, 100) with fractions; some zero, tiny (near Epsilon), large, whole or negative zero.
float Num() {
    uint64_t r = Next();
    switch (r % 16) {
    case 0: return 0.0f;
    case 1: return -0.0f;
    case 2: return float(int64_t(r >> 40) % 2001 - 1000) * 1e-7f;  // around Mathf::Epsilon
    case 3: return float(int64_t(r >> 20) % 2000000 - 1000000) * 37.5f;
    case 4: return float(int64_t(r >> 40) % 21 - 10);
    default: return float(int64_t(r >> 16) % 2000000 - 1000000) * 0.0001f;
    }
}
Vec3 V() {
    uint64_t r = Next();
    if (r % 32 == 0) return Vec3{};  // the zero vector
    return Vec3{Num(), Num(), Num()};
}
uint32_t Bits(float f) {
    uint32_t b;
    std::memcpy(&b, &f, 4);
    return b;
}

constexpr int kCount = 100000;
int differ = 0;

void Report(const char* name, int bad) {
    std::printf("%s: %d compared, %d differ\n", name, kCount, bad);
    differ += bad;
}
bool SameF(float a, float b, const char* name, int i) {
    if (Bits(a) == Bits(b)) return true;
    static int shown = 0;
    if (shown++ < 10) std::printf("  %s #%d: C++ %.9g (%08x), OkayScript %.9g (%08x)\n", name, i, a, Bits(a), b, Bits(b));
    return false;
}
bool SameV(const Vec3& a, const Vec3& b, const char* name, int i) {
    bool ok = SameF(a.x, b.x, name, i);
    ok = SameF(a.y, b.y, name, i) && ok;
    return SameF(a.z, b.z, name, i) && ok;
}

struct Case {
    Vec3 a, b, c;
    float s, t;
};
Case cases[kCount];

template <class Fn>
void Check(const char* name, Fn same) {
    int bad = 0;
    for (int i = 0; i < kCount; ++i)
        if (!same(cases[i], i)) ++bad;
    Report(name, bad);
}

// The same loop as okay_vec3_bench in vec3.okay.
float Bench(int n) {
    Vec3 p{1.0f, 2.0f, 3.0f};
    Vec3 vel{};
    Vec3 target{10.0f, -4.0f, 7.5f};
    float acc = 0.0f;
    for (int i = 0; i < n; i++) {
        p = Vec3::SmoothDamp(p, target, vel, 0.3f, 0.016f);
        Vec3 n2 = Vec3::Cross(p, target).Normalized();
        acc = acc + Vec3::Dot(n2, Vec3::Reflect(p, Vec3{0.0f, 1.0f, 0.0f})) + Vec3::Distance(p, target) * 0.001f;
        if (i % 64 == 0) target = -target;
    }
    return acc;
}

template <class Fn>
double Seconds(Fn run) {
    auto t0 = std::chrono::steady_clock::now();
    run();
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
}

}  // namespace

int main() {
    for (Case& c : cases) {
        c.a = V();
        c.b = V();
        c.c = V();
        c.s = Num();
        c.t = float(int64_t(Next() >> 40) % 3001 - 1000) * 0.001f;  // [-1, 2): inside and outside [0, 1]
    }
    Check("add", [](const Case& c, int i) { return SameV(c.a + c.b, okay_vec3_add(c.a, c.b), "add", i); });
    Check("sub", [](const Case& c, int i) { return SameV(c.a - c.b, okay_vec3_sub(c.a, c.b), "sub", i); });
    Check("mul", [](const Case& c, int i) { return SameV(c.a * c.s, okay_vec3_mul(c.a, c.s), "mul", i); });
    Check("div", [](const Case& c, int i) { return SameV(c.a / c.s, okay_vec3_div(c.a, c.s), "div", i); });
    Check("neg", [](const Case& c, int i) { return SameV(-c.a, okay_vec3_neg(c.a), "neg", i); });
    Check("equals", [](const Case& c, int) {
        Vec3 near = c.a + Vec3{c.t * 1e-7f, 0.0f, 0.0f};
        return (c.a == c.b) == okay_vec3_equals(c.a, c.b) && (c.a == near) == okay_vec3_equals(c.a, near);
    });
    Check("dot", [](const Case& c, int i) { return SameF(Vec3::Dot(c.a, c.b), okay_vec3_dot(c.a, c.b), "dot", i); });
    Check("cross", [](const Case& c, int i) { return SameV(Vec3::Cross(c.a, c.b), okay_vec3_cross(c.a, c.b), "cross", i); });
    Check("magnitude", [](const Case& c, int i) { return SameF(c.a.Magnitude(), okay_vec3_magnitude(c.a), "magnitude", i); });
    Check("normalized", [](const Case& c, int i) { return SameV(c.a.Normalized(), okay_vec3_normalized(c.a), "normalized", i); });
    Check("distance", [](const Case& c, int i) {
        return SameF(Vec3::Distance(c.a, c.b), okay_vec3_distance(c.a, c.b), "distance", i);
    });
    Check("lerp", [](const Case& c, int i) { return SameV(Vec3::Lerp(c.a, c.b, c.t), okay_vec3_lerp(c.a, c.b, c.t), "lerp", i); });
    Check("lerp_unclamped", [](const Case& c, int i) {
        return SameV(Vec3::LerpUnclamped(c.a, c.b, c.t), okay_vec3_lerp_unclamped(c.a, c.b, c.t), "lerp_unclamped", i);
    });
    Check("move_towards", [](const Case& c, int i) {
        return SameV(Vec3::MoveTowards(c.a, c.b, c.s), okay_vec3_move_towards(c.a, c.b, c.s), "move_towards", i);
    });
    Check("reflect", [](const Case& c, int i) {
        return SameV(Vec3::Reflect(c.a, c.b), okay_vec3_reflect(c.a, c.b), "reflect", i);
    });
    Check("project", [](const Case& c, int i) {
        return SameV(Vec3::Project(c.a, c.b), okay_vec3_project(c.a, c.b), "project", i);
    });
    Check("project_on_plane", [](const Case& c, int i) {
        return SameV(Vec3::ProjectOnPlane(c.a, c.b), okay_vec3_project_on_plane(c.a, c.b), "project_on_plane", i);
    });
    Check("clamp_magnitude", [](const Case& c, int i) {
        return SameV(Vec3::ClampMagnitude(c.a, c.s), okay_vec3_clamp_magnitude(c.a, c.s), "clamp_magnitude", i);
    });
    Check("scale", [](const Case& c, int i) { return SameV(Vec3::Scale(c.a, c.b), okay_vec3_scale(c.a, c.b), "scale", i); });
    Check("min", [](const Case& c, int i) { return SameV(Vec3::Min(c.a, c.b), okay_vec3_min(c.a, c.b), "min", i); });
    Check("max", [](const Case& c, int i) { return SameV(Vec3::Max(c.a, c.b), okay_vec3_max(c.a, c.b), "max", i); });
    Check("abs", [](const Case& c, int i) { return SameV(Vec3::Abs(c.a), okay_vec3_abs(c.a), "abs", i); });
    Check("smooth_damp", [](const Case& c, int i) {
        Vec3 v1 = c.c, v2 = c.c;
        float smooth = c.t < 0.0f ? -c.t : c.t;
        float dt = (i % 7 == 0) ? 0.0f : 0.016f;
        float maxSpeed = (i % 3 == 0) ? okay::Mathf::Infinity : 50.0f;
        Vec3 r1 = Vec3::SmoothDamp(c.a, c.b, v1, smooth, dt, maxSpeed);
        Vec3 r2 = okay_vec3_smooth_damp(c.a, c.b, &v2, smooth, dt, maxSpeed);
        bool ok = SameV(r1, r2, "smooth_damp", i);
        return SameV(v1, v2, "smooth_damp velocity", i) && ok;
    });
    const int steps = 1000000;
    float cpp = Bench(steps), ok = okay_vec3_bench(steps);
    std::printf("bench: %s\n", Bits(cpp) == Bits(ok) ? "same result" : "different result");
    if (Bits(cpp) != Bits(ok)) {
        std::printf("  C++ %.9g, OkayScript %.9g\n", cpp, ok);
        ++differ;
    }
    if (const char* t = std::getenv("OKAY_INTEROP_TIMING"); t && t[0] == '1') {
        volatile float sink = 0;
        double best[2] = {1e9, 1e9};
        for (int round = 0; round < 5; ++round) {
            best[0] = std::min(best[0], Seconds([&] { sink = sink + Bench(steps); }));
            best[1] = std::min(best[1], Seconds([&] { sink = sink + okay_vec3_bench(steps); }));
        }
        std::fprintf(stderr, "vec3 bench (%d steps, best of 5): C++ -O2 %.3f s, OkayScript %.3f s\n", steps, best[0], best[1]);
    }
    std::printf(differ == 0 ? "identical\n" : "DIFFERENT\n");
    return differ == 0 ? 0 : 1;
}
