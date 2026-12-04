// A comparative port (docs/scripting/okayscript_systems_design.md section 56): the engine's axis-aligned box
// (engine/include/okay/Math/Bounds.hpp, okay::Bounds / okay::AABB) and its ray test against their OkayScript port
// (okayscript/engine/math/bounds.okay, compiled with `okayscript build --emit obj` and linked here). Every function is
// called on the same pseudo-random boxes (empty ones, flat ones, huge ones), points, rays (zero and axis-parallel
// directions, starts inside and outside) and matrices (rotations, scales, projections): the float results must be the
// same bits (a NaN result only has to be a NaN: which operand's NaN an operation keeps is the instruction's choice),
// the true/false answers the same. With OKAY_INTEROP_TIMING=1 it also times a loop of ray tests. Our own code.
#include "c_abi.hpp"
#include "okay/Math/Bounds.hpp"

#include "compare_util.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

using okay::Bounds;
using okay::Mat4;
using okay::Ray;
using okay::Vec3;

extern "C" {
OKAY_C bool okay_bounds_is_empty(Bounds b);
OKAY_C Vec3 okay_bounds_size(Bounds b);
OKAY_C Bounds okay_bounds_from_center_size(Vec3 c, Vec3 s);
OKAY_C Bounds okay_bounds_from_min_max(Vec3 mn, Vec3 mx);
OKAY_C bool okay_bounds_contains(Bounds b, Vec3 p);
OKAY_C bool okay_bounds_intersects(Bounds a, Bounds b);
OKAY_C void okay_bounds_encapsulate_point(Bounds* b, Vec3 p);
OKAY_C void okay_bounds_encapsulate(Bounds* b, Bounds o);
OKAY_C void okay_bounds_expand(Bounds* b, float amount);
OKAY_C void okay_bounds_expand_by(Bounds* b, Vec3 amount);
OKAY_C Vec3 okay_bounds_closest_point(Bounds b, Vec3 p);
OKAY_C float okay_bounds_sqr_distance(Bounds b, Vec3 p);
OKAY_C bool okay_bounds_raycast(Bounds b, Ray ray, float* distance, float maxDistance);
OKAY_C Bounds okay_bounds_transform(Bounds b, const Mat4* m);
OKAY_C float okay_bounds_ray_bench(const Bounds* boxes, const Ray* rays, int32_t count, int32_t rounds);
}

namespace {

InputRandom rnd(0x3C6EF372FE94F82BULL);

float Num() {
    uint64_t r = rnd.Next();
    switch (r % 32) {
    case 0: return 0.0f;
    case 1: return -0.0f;
    case 2: return float(int64_t(r >> 40) % 2001 - 1000) * 1e-7f;          // around Mathf::Epsilon
    case 3: return float(int64_t(r >> 20) % 2000000 - 1000000) * 37.5f;    // large
    case 4: return float(int64_t(r >> 40) % 21 - 10);                      // whole numbers: faces that touch
    case 5: return r % 3 == 0 ? NAN : (r % 3 == 1 ? INFINITY : -INFINITY);
    default: return float(int64_t(r >> 16) % 2000000 - 1000000) * 0.0001f;
    }
}
Vec3 V() {
    if (rnd.Below(32) == 0) return Vec3{};
    return Vec3{Num(), Num(), Num()};
}
Bounds Box() {
    switch (rnd.Below(10)) {
    case 0: return Bounds{};                                   // empty
    case 1: { Bounds b; b.center = V(); b.extents = Vec3{Num(), Num(), Num()}; return b; }  // any extents, some negative
    case 2: return Bounds(V(), Vec3{Num(), 0.0f, Num()});      // flat
    default: return Bounds(V(), V());
    }
}
Ray MakeRay() {
    Ray r;
    r.origin = V();
    switch (rnd.Below(6)) {
    case 0: r.direction = Vec3{}; break;                                    // zero: never hits
    case 1: r.direction = Vec3{0.0f, float(rnd.Below(3)) - 1.0f, 0.0f}; break;  // along an axis
    case 2: r.direction = Vec3{1e-13f, 1.0f, -1e-13f}; break;               // almost parallel to two slabs
    default: r.direction = V(); break;                                      // not normalised
    }
    return r;
}
Mat4 Matrix() {
    Mat4 m;
    switch (rnd.Below(4)) {
    case 0: return Mat4::TRS(V(), okay::Quat::Euler(Num(), Num(), Num()), Vec3{Num(), Num(), Num()});
    case 1: for (float& f : m.m) f = Num(); return m;         // anything, w included (the divide)
    case 2: return Mat4::Perspective(60.0f, 1.5f, 0.1f, 100.0f);
    default: return Mat4::Translate(V());
    }
}

bool SameF(float a, float b, const char* name, int i) {
    if (std::isnan(a) && std::isnan(b)) return true;
    return SameBits(a, b, name, i);
}
bool SameV(const Vec3& a, const Vec3& b, const char* name, int i) {
    bool ok = SameF(a.x, b.x, name, i);
    ok = SameF(a.y, b.y, name, i) && ok;
    return SameF(a.z, b.z, name, i) && ok;
}
bool SameB(const Bounds& a, const Bounds& b, const char* name, int i) {
    bool ok = SameV(a.center, b.center, name, i);
    return SameV(a.extents, b.extents, name, i) && ok;
}

constexpr int kCount = 100000;
struct Case {
    Bounds a, b;
    Vec3 p, q;
    float amount, maxDistance;
    Ray ray;
    Mat4 m;
};
std::vector<Case> cases;

template <class Fn>
void Check(const char* name, Fn same) {
    int bad = 0;
    for (int i = 0; i < kCount; ++i)
        if (!same(cases[size_t(i)], i)) ++bad;
    ReportCount(name, kCount, bad);
}

}  // namespace

int main() {
    for (int i = 0; i < kCount; ++i) {
        Case c;
        c.a = Box();
        c.b = rnd.Below(4) == 0 ? c.a : Box();
        c.p = V();
        c.q = V();
        c.amount = Num();
        c.maxDistance = rnd.Below(3) == 0 ? INFINITY : std::fabs(Num());
        c.ray = MakeRay();
        if (rnd.Below(3) == 0 && !c.a.IsEmpty()) c.ray.origin = c.a.center;  // starts inside
        c.m = Matrix();
        cases.push_back(c);
    }
    Check("is_empty", [](const Case& c, int) { return c.a.IsEmpty() == okay_bounds_is_empty(c.a); });
    Check("size", [](const Case& c, int i) { return SameV(c.a.Size(), okay_bounds_size(c.a), "size", i); });
    Check("from_center_size", [](const Case& c, int i) {
        return SameB(Bounds(c.p, c.q), okay_bounds_from_center_size(c.p, c.q), "from_center_size", i);
    });
    Check("from_min_max", [](const Case& c, int i) {
        return SameB(Bounds::FromMinMax(c.p, c.q), okay_bounds_from_min_max(c.p, c.q), "from_min_max", i);
    });
    Check("contains", [](const Case& c, int) { return c.a.Contains(c.p) == okay_bounds_contains(c.a, c.p); });
    Check("intersects", [](const Case& c, int) { return c.a.Intersects(c.b) == okay_bounds_intersects(c.a, c.b); });
    Check("encapsulate_point", [](const Case& c, int i) {
        Bounds a = c.a, b = c.a;
        a.Encapsulate(c.p);
        a.Encapsulate(c.q);
        okay_bounds_encapsulate_point(&b, c.p);
        okay_bounds_encapsulate_point(&b, c.q);
        return SameB(a, b, "encapsulate_point", i);
    });
    Check("encapsulate", [](const Case& c, int i) {
        Bounds a = c.a, b = c.a;
        a.Encapsulate(c.b);
        okay_bounds_encapsulate(&b, c.b);
        return SameB(a, b, "encapsulate", i);
    });
    Check("expand", [](const Case& c, int i) {
        Bounds a = c.a, b = c.a;
        a.Expand(c.amount);
        okay_bounds_expand(&b, c.amount);
        return SameB(a, b, "expand", i);
    });
    Check("expand_by", [](const Case& c, int i) {
        Bounds a = c.a, b = c.a;
        a.Expand(c.q);
        okay_bounds_expand_by(&b, c.q);
        return SameB(a, b, "expand_by", i);
    });
    Check("closest_point", [](const Case& c, int i) {
        return SameV(c.a.ClosestPoint(c.p), okay_bounds_closest_point(c.a, c.p), "closest_point", i);
    });
    Check("sqr_distance", [](const Case& c, int i) {
        return SameF(c.a.SqrDistance(c.p), okay_bounds_sqr_distance(c.a, c.p), "sqr_distance", i);
    });
    int hits = 0;
    Check("raycast", [&hits](const Case& c, int i) {
        float da = -7.0f, db = -7.0f;
        bool ha = c.a.Raycast(c.ray, da, c.maxDistance);
        bool hb = okay_bounds_raycast(c.a, c.ray, &db, c.maxDistance);
        hits += ha;
        return ha == hb && SameF(da, db, "raycast", i);
    });
    std::printf("  (raycast: %s)\n", hits > 1000 && hits < kCount - 1000 ? "hits and misses both seen" : "too few hits or misses");
    Check("transform", [](const Case& c, int i) {
        return SameB(c.a.Transform(c.m), okay_bounds_transform(c.a, &c.m), "transform", i);
    });

    if (TimingWanted()) {
        // Rays from outside towards boxes around the origin: about half hit.
        std::vector<Bounds> boxes;
        std::vector<Ray> rays;
        InputRandom t(7);
        auto f = [&t](float lo, float hi) { return lo + (hi - lo) * float(t.Next() >> 40) / float(1 << 24); };
        for (int i = 0; i < 4096; ++i) {
            boxes.push_back(Bounds(Vec3{f(-5, 5), f(-5, 5), f(-5, 5)}, Vec3{f(0.5f, 4), f(0.5f, 4), f(0.5f, 4)}));
            rays.push_back(Ray(Vec3{f(-50, 50), f(-50, 50), -60.0f}, Vec3{f(-1, 1), f(-1, 1), 1.0f}));
        }
        const int rounds = 100;
        volatile float sink = 0;
        double a = BestSeconds([&] {
            float sum = 0.0f;
            for (int r = 0; r < rounds; ++r)
                for (size_t i = 0; i < boxes.size(); ++i) {
                    float d;
                    if (boxes[i].Raycast(rays[i], d)) sum += d + 1.0f;
                }
            sink = sum;
        });
        float cpp = sink;
        double b = BestSeconds([&] { sink = okay_bounds_ray_bench(boxes.data(), rays.data(), int32_t(boxes.size()), rounds); });
        TimingLine("raycast", a, b, double(boxes.size()) * rounds, "call");
        if (cpp != sink) std::fprintf(stderr, "raycast loop sums differ: %.9g and %.9g\n", cpp, (float)sink);
    }
    std::printf("%s\n", DifferTotal() ? "DIFFERENT" : "identical");
    return DifferTotal() ? 1 : 0;
}
