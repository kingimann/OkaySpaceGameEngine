#pragma once
// ---------------------------------------------------------------------------------------------------------------------
// OkayRenderer's scene path: a Scene drawn through an okr::Device (docs/rendering/okay_renderer.md, "Stage 1").
//
// Written only against Device.hpp: no graphics API and no bgfx here. Per frame:
//   view 0..n-1  the sun's shadow cascades (PlanShadows, ShadowSetup.hpp), side by side in one depth atlas;
//   view 4       the colour pass: every visible item (visibility::Build), opaque first, then transparent;
//   view 5       the read-back copy (inside the device).
// The lit material is the GL renderer's standard material (GLRendererShaders.cpp): base colour x vertex colour x picture,
// hemisphere ambient, up to 16 directional / point / spot lights with the same attenuation and cone, Blinn-Phong highlights
// tinted by metalness, sky reflection, emission, fog, the filmic (ACES) path and unlit materials.
// Shaders: SceneShaders.cpp (GLSL 4.30 and HLSL 5, the same maths).
// ---------------------------------------------------------------------------------------------------------------------
#include "okay/Render/OkayRenderer/Device.hpp"
#include "okay/Math/Mat4.hpp"
#include "okay/Math/Vec3.hpp"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace okay {

class Scene;
class GameObject;
class Mesh;

namespace okr {

/// The scene program's sources (SceneShaders.cpp), for the device and for tests that check them.
ProgramDesc SceneProgramDesc();
ProgramDesc ShadowProgramDesc();
/// The vertex layout the scene program reads: position 3, normal 3, uv 2, colour 4 floats.
VertexLayout SceneVertexLayout();

/// One mesh expanded for the scene program: three vertices per triangle (flat face normals where the mesh has none,
/// box-projected uv where it has no uv, face colour times vertex colour). 12 floats per vertex.
void ExpandMesh(const Mesh& mesh, std::vector<float>& out);

class SceneRenderer {
public:
    explicit SceneRenderer(Device& dev);
    ~SceneRenderer();
    /// Build the programs. False (with Error()) when the device cannot run them: its language has no source yet,
    /// or the driver refused them.
    bool Init();
    const std::string& Error() const { return m_error; }

    /// Draw into the renderer's own w*h target and read it back into `rgbaTopDown` (w*h*4 bytes). False on failure.
    bool Render(const Scene& scene, const Mat4& vp, const Vec3& eye, int w, int h, const float clear[4],
                const GameObject* ignore, std::uint8_t* rgbaTopDown);

    struct Stats {
        std::uint32_t items = 0;           ///< visible items drawn in the colour pass
        std::uint32_t shadowCasters = 0;   ///< draws in the shadow views
        std::uint32_t cascades = 0;
        std::uint32_t lights = 0;
        std::uint32_t meshUploads = 0;     ///< static meshes uploaded this frame
        std::uint32_t textures = 0;        ///< pictures on the device
    };
    const Stats& LastStats() const { return m_stats; }

private:
    struct MeshEntry {
        VertexBufferHandle vb;
        std::uint32_t vertexCount = 0;
        const void* vp = nullptr; std::size_t vn = 0;
        const void* tp = nullptr; std::size_t tn = 0;
        const void* np = nullptr; std::size_t nn = 0;
        const void* up = nullptr; std::size_t un = 0;
        std::uint64_t sampleHash = 0;
        std::uint64_t lastUse = 0;
    };
    const MeshEntry* MeshFor(const Mesh& mesh, bool dynamic);
    TextureHandle TextureFor(const std::string& name);
    bool EnsureTargets(int w, int h);
    bool EnsureShadowAtlas(int w, int h);
    void Uniform(const char* name, const float* v, std::uint16_t n = 1);

    Device& m_dev;
    std::string m_error;
    ProgramHandle m_prog, m_shadowProg;
    std::unordered_map<std::string, UniformHandle> m_u;
    UniformHandle m_uShadowDepthMvp;
    std::unordered_map<const Mesh*, MeshEntry> m_meshes;
    std::unordered_map<std::string, TextureHandle> m_textures;
    std::unordered_map<std::string, std::uint64_t> m_textureSerials;
    TextureHandle m_white;
    RenderTargetHandle m_target, m_shadow, m_noShadow;
    int m_tw = 0, m_th = 0, m_sw = 0, m_sh = 0;
    std::vector<float> m_scratch;
    std::uint64_t m_frame = 0;
    Stats m_stats;
};

} // namespace okr
} // namespace okay
