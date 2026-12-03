#pragma once
// What the frame benchmarks share to build their fixed scenes: a tiny deterministic random source (the scenes must be
// identical on every run) and "add an object with a mesh". Used by bench_frame.cpp (software frames) and
// bench_gpu_frame.cpp (OpenGL frames). Written for this repository.
#include <Okay.hpp>
#include <cstdint>

namespace benchutil {

struct Lcg {
    std::uint64_t s;
    explicit Lcg(std::uint64_t seed) : s(seed) {}
    // Moved here from bench_frame.cpp; okay::Random would change every scene and the hashes recorded for them.
    std::uint32_t Next() { s = s * 6364136223846793005ULL + 1442695040888963407ULL; return (std::uint32_t)(s >> 33); }   // dup-allow: the benchmarks' one scene RNG
    float Unit() { return (float)(Next() & 0xFFFFFF) / 16777216.0f; }
    float Range(float a, float b) { return a + (b - a) * Unit(); }
};

inline okay::GameObject* AddMesh(okay::Scene& s, const char* name, const okay::Mesh& m, okay::Vec3 pos, okay::Color col,
                                 okay::Vec3 scale = {1, 1, 1}) {
    okay::GameObject* go = s.CreateGameObject(name);
    go->transform->localPosition = pos;
    go->transform->localScale = scale;
    auto* mr = go->AddComponent<okay::MeshRenderer>();
    mr->mesh = m;
    mr->color = col;
    return go;
}

} // namespace benchutil
