// Comparative test (docs/scripting/okayscript_systems_design.md sections 22 and 32): the same work as float_bench.okay,
// written as C++ code writes it; it must print the same checksums. Built with g++ -O2. Our own code.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

static unsigned Bits(float f) {
    std::uint32_t u;
    std::memcpy(&u, &f, 4);
    return u;
}
static unsigned long long Bits(double d) {
    std::uint64_t u;
    std::memcpy(&u, &d, 8);
    return u;
}
int main() {
    double sum = 0.0;
    float level = 0.0f, peak = 0.0f;
    for (int round = 0; round < 40; ++round) {
        for (int i = 0; i < 1000000; ++i) {
            int sample = ((i * 37 + round * 11) & 65535) - 32768;
            float x = static_cast<float>(sample) * 0.000030517578125f;
            float s = std::sqrt(x * x + 0.25f);
            double wide = s;
            sum = sum + wide * 0.5;
            level = level * 0.999f + static_cast<float>(wide * 0.001);
            if (s > peak) peak = s;
        }
    }
    std::printf("%llu\n%u\n%u\n", Bits(sum), Bits(level), Bits(peak));
    return 0;
}
