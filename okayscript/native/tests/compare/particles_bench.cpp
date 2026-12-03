// Comparative test (docs/scripting/okayscript_systems_design.md sections 22 and 32): the same work as
// particles_bench.okay with std::vector of a struct; it must print the same checksums. Built with g++ -O2.
// Our own code.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

struct Particle {
    float px, py, pz, vx, vy, vz, life;
    bool Step(float dt) {
        vy = vy - 9.81f * dt;
        vx = vx * 0.999f;
        vz = vz * 0.999f;
        px = px + vx * dt;
        py = py + vy * dt;
        pz = pz + vz * dt;
        if (py < 0.0f) {
            py = -py;
            vy = -vy * 0.6f;
        }
        life = life - dt;
        if (life <= 0.0f) {
            life = 3.0f;
            px = 0.0f;
            py = 5.0f;
            pz = 0.0f;
            return true;
        }
        return false;
    }
};
static unsigned Bits(float f) {
    std::uint32_t u;
    std::memcpy(&u, &f, 4);
    return u;
}
int main() {
    std::vector<Particle> ps;
    std::uint32_t seed = 7;
    for (int i = 0; i < 20000; ++i) {
        seed = seed * 1664525u + 1013904223u;
        float r = static_cast<float>(seed >> 8) * 0.0000000596046448f;
        ps.push_back(Particle{r * 10.0f, 5.0f, r * -3.0f, r - 0.5f, r * 4.0f, 0.25f - r, 1.0f + r * 4.0f});
    }
    const float dt = 0.016f;
    int respawned = 0;
    for (int step = 0; step < 1500; ++step)
        for (std::size_t i = 0; i < ps.size(); ++i) {
            if (ps[i].Step(dt)) ++respawned;
        }
    float sx = 0.0f, sy = 0.0f;
    for (std::size_t i = 0; i < ps.size(); ++i) {
        sx = sx + ps[i].px;
        sy = sy + ps[i].py;
    }
    std::printf("%d\n%u\n%u\n", respawned, Bits(sx), Bits(sy));
    return 0;
}
