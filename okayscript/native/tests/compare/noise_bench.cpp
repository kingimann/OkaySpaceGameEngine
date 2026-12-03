// Comparative test (docs/scripting/okayscript_systems_design.md sections 22 and 32): the same work as
// noise_bench.okay; it must print the same checksums. Built with g++ -O2. Our own code.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

static std::uint32_t Hash2(int x, int y) {
    std::uint32_t h = static_cast<std::uint32_t>(x) * 374761393u ^ static_cast<std::uint32_t>(y) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
static double Grad(std::uint32_t h, double dx, double dy) {
    switch (h & 7) {
    case 0: return dx + dy;
    case 1: return dx - dy;
    case 2: return -dx + dy;
    case 3: return -dx - dy;
    case 4: return dx;
    case 5: return -dx;
    case 6: return dy;
    default: return -dy;
    }
}
static double Fade(double t) { return t * t * t * (t * (t * 6.0 - 15.0) + 10.0); }  // dup-allow: the benchmark's C++ twin must do the .okay side's work
static double Mix(double a, double b, double t) { return a + (b - a) * t; }
static double Noise(double x, double y) {
    double fx = std::floor(x), fy = std::floor(y);
    int ix = static_cast<int>(fx), iy = static_cast<int>(fy);
    double dx = x - fx, dy = y - fy;
    double n00 = Grad(Hash2(ix, iy), dx, dy);
    double n10 = Grad(Hash2(ix + 1, iy), dx - 1.0, dy);
    double n01 = Grad(Hash2(ix, iy + 1), dx, dy - 1.0);
    double n11 = Grad(Hash2(ix + 1, iy + 1), dx - 1.0, dy - 1.0);
    double u = Fade(dx), v = Fade(dy);
    return Mix(Mix(n00, n10, u), Mix(n01, n11, u), v);
}
static double Fbm(double x, double y) {
    double sum = 0.0, amp = 0.5, freq = 1.0;
    for (int o = 0; o < 5; ++o) {
        sum = sum + amp * Noise(x * freq, y * freq);
        amp = amp * 0.5;
        freq = freq * 2.0;
    }
    return sum;
}
static unsigned long long Bits(double d) {
    std::uint64_t u;
    std::memcpy(&u, &d, 8);
    return static_cast<unsigned long long>(u);
}
int main() {
    double total = 0.0, high = -10.0;
    for (int j = 0; j < 1024; ++j)
        for (int i = 0; i < 1024; ++i) {
            double h = Fbm(static_cast<double>(i) * 0.0137 - 3.0, static_cast<double>(j) * 0.0219 + 1.0);
            total = total + h;
            if (h > high) high = h;
        }
    std::printf("%llu\n%llu\n", Bits(total), Bits(high));
    return 0;
}
