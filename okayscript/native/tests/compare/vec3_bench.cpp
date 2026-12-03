// Comparative test (docs/scripting/okayscript_systems_design.md sections 22 and 32): the same work as vec3_bench.okay,
// written as C++ game code writes it; it must print the same checksums. Built with g++ -O2. Our own code.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

struct V3 {
    float x, y, z;
    V3 operator+(V3 o) const { return {x + o.x, y + o.y, z + o.z}; }
    V3 operator-(V3 o) const { return {x - o.x, y - o.y, z - o.z}; }
    V3 operator*(float s) const { return {x * s, y * s, z * s}; }
    V3 operator-() const { return {-x, -y, -z}; }
    float Length() const { return std::sqrt(x * x + y * y + z * z); }
    V3 Unit() const {
        float m = Length();
        if (m > 0.000001f) return {x / m, y / m, z / m};
        return {0.0f, 0.0f, 0.0f};
    }
};
static float Dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static V3 Cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
static V3 Reflect(V3 v, V3 n) { return v - n * (2.0f * Dot(v, n)); }
static V3 Spring(V3 p, V3 target, V3& vel, float k, float dt) {
    V3 force = (target - p) * k - vel * 0.5f;
    vel = vel + force * dt;
    return p + vel * dt;
}
static unsigned Bits(float f) {
    std::uint32_t u;
    std::memcpy(&u, &f, 4);
    return u;
}
int main() {
    V3 p{1.0f, 2.0f, 3.0f}, vel{0.0f, 0.0f, 0.0f}, target{10.0f, -4.0f, 7.5f}, up{0.0f, 1.0f, 0.0f};
    float acc = 0.0f;
    for (int i = 0; i < 2000000; ++i) {
        p = Spring(p, target, vel, 3.0f, 0.016f);
        V3 n = Cross(p, target).Unit();
        acc = acc + Dot(n, Reflect(p, up)) * 0.001f + (p - target).Length() * 0.0001f;
        if (i % 64 == 0) target = -target;
    }
    std::printf("%u\n%u\n%u\n", Bits(acc), Bits(p.x), Bits(vel.z));
    return 0;
}
