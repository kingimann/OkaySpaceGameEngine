// The C++ side of abi.okay: calls every exported function with known values, and is called back. Our own code.
#include "c_abi.hpp"
#include <cstdint>
#include <cstdio>
#include <cstring>

struct Vec3 { float x, y, z; };
struct Pair { int64_t a, b; };
struct Mixed { int32_t n; float w; double d; };
struct FirstFloat { double d; int32_t n; };
struct Big { int64_t a, b, c; double d; };
struct Small { uint8_t a; bool b; int16_t c; };

extern "C" {
OKAY_C int32_t okay_add_i32(int32_t, int32_t);
OKAY_C uint8_t okay_narrow(uint8_t, int8_t, uint16_t, bool);
OKAY_C float okay_mix(int32_t, float, int64_t, double);
OKAY_C Vec3 okay_vec_add(Vec3, Vec3);
OKAY_C float okay_vec_dot(const Vec3*, const Vec3*);
OKAY_C Pair okay_pair(int64_t, int64_t);
OKAY_C Mixed okay_mixed(Mixed);
OKAY_C FirstFloat okay_first_float(FirstFloat);
OKAY_C Big okay_big(Big);
OKAY_C Small okay_small(Small);
OKAY_C int64_t okay_many(int64_t, int64_t, int64_t, int64_t, int64_t, int64_t, int64_t, int64_t, double, double, double,
                         double, double, double, double, double, double, double, int32_t, int32_t);
OKAY_C int64_t okay_late_struct(int64_t, int64_t, int64_t, int64_t, int64_t, Pair);
OKAY_C int32_t okay_calls_host();
OKAY_C uint64_t okay_count();

OKAY_C int32_t host_add(int32_t a, int32_t b) { return a + b; }
OKAY_C double host_scale(double v, float by) { return v * by; }
OKAY_C Vec3 host_cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
OKAY_C Big host_big(Big b, int64_t extra) { return {b.a + extra, b.b + extra, b.c + extra, b.d + double(extra)}; }
OKAY_C uint8_t host_narrow(uint8_t v) { return uint8_t(v / 2); }
OKAY_C void host_note(const uint8_t* text, uint64_t length) { std::printf("note: %.*s\n", int(length), (const char*)text); }
}

static int failures = 0;
#define CHECK(c)                                                       \
    do {                                                               \
        if (!(c)) {                                                    \
            std::printf("FAIL line %d: %s\n", __LINE__, #c);           \
            ++failures;                                                \
        }                                                              \
    } while (0)

int main() {
    CHECK(okay_add_i32(2, 3) == 5);
    CHECK(okay_add_i32(-7, 3) == -4);
    CHECK(okay_narrow(250, -3, 10, true) == uint8_t(257));
    CHECK(okay_narrow(1, 1, 1, false) == 7);
    CHECK(okay_mix(3, 1.5f, 4, 0.25) == 5.5f);
    Vec3 v = okay_vec_add({1, 2, 3}, {10, 20, 30});
    CHECK(v.x == 11 && v.y == 22 && v.z == 33);
    Vec3 a{1, 2, 3}, b{4, 5, 6};
    CHECK(okay_vec_dot(&a, &b) == 32.0f);
    Pair p = okay_pair(5, -9);
    CHECK(p.a == -9 && p.b == 5);
    Mixed m = okay_mixed({21, 1.25f, -3.5});
    CHECK(m.n == 42 && m.w == 2.5f && m.d == -7.0);
    FirstFloat ff = okay_first_float({0.5, 41});
    CHECK(ff.d == 1.5 && ff.n == 42);
    Big g = okay_big({1, 2, 3, 77.9});
    CHECK(g.a == 77 && g.b == 3 && g.c == 3 && g.d == 1.0);
    Small s = okay_small({254, true, -300});
    CHECK(s.a == 255 && s.b == false && s.c == -600);
    CHECK(okay_many(1, 2, 3, 4, 5, 6, 7, 8, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1) == 204 + 19 + 55);
    CHECK(okay_late_struct(1, 2, 3, 4, 5, {6, 7}) == 15 + 600 + 7000);
    CHECK(okay_calls_host() == 0);
    std::fflush(stdout);  // okay_count prints with write(2), past C's buffer
    CHECK(okay_count() == 1);
    CHECK(okay_count() == 2);
    std::printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
