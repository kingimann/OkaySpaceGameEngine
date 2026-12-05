// Comparative test (section 22, 32; design note 61): the software renderer's shadow depth raster, the engine's own
// RasterDepthTriangle (engine/include/okay/Render/TriangleSpan.hpp, included unchanged: its SSE2 loop does four texels at
// a time), against
// okayscript/native/tests/compare/raster_bench.okay, which does the same work with OkayScript's f32x4 and i32x4. 20,000 triangles a
// round (one in eight large, the others small), 60 rounds, into a 256 x 256 depth buffer reset to 1.0 each round. The
// checksum is the wrapping sum of the depth bits after every round; the same bits are the proof that every lane does
// the scalar loop's float operations in the same order. Our own code.
#include "okay/Render/TriangleSpan.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>

static float depthBuf[256 * 256];

int main() {
    const int S = 256;
    std::uint32_t seed = 12345;
    auto next = [&]() {  // [0, 1) in steps of 2^-24
        seed = seed * 1664525u + 1013904223u;
        return (float)(seed >> 8) * 0.0000000596046448f;
    };
    std::uint64_t sum = 0;
    int covered = 0;
    for (int round = 0; round < 60; ++round) {
        for (int i = 0; i < S * S; ++i) depthBuf[i] = 1.0f;
        for (int t = 0; t < 20000; ++t) {
            float size = (t % 8 == 0) ? 160.0f : 12.0f;
            float cx = next() * 256.0f, cy = next() * 256.0f;
            float sx[3], sy[3], sz[3];
            for (int k = 0; k < 3; ++k) {
                sx[k] = cx + (next() - 0.5f) * size;
                sy[k] = cy + (next() - 0.5f) * size;
                sz[k] = next();
            }
            okay::detail::RasterDepthTriangle(depthBuf, S, sx, sy, sz);
        }
        covered = 0;
        for (int i = 0; i < S * S; ++i) {
            std::uint32_t b;
            std::memcpy(&b, &depthBuf[i], 4);
            sum += b;
            if (depthBuf[i] < 1.0f) covered++;
        }
    }
    std::printf("%llu\n%d\n", (unsigned long long)sum, covered);
    return 0;
}
