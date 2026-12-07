#pragma once
// ---------------------------------------------------------------------------------------------------------------------
// OkayRenderer's image-based light and light probes on the GPU (docs/rendering/okay_renderer.md, "Physically based light").
//
// EnvironmentLight bakes the scene's environment into one RGBA16F atlas the lit program reads (lit.okayshader u_env*):
//   * the source: the sky in every direction as a 128 x 128 octahedral map (SkyPass::DrawDirections, the Procedural sky's
//     maths; the Colour gradient when the scene's sky is not procedural; the hemisphere ambient when it has no sky);
//   * its 32 x 32 copy (each texel the solid-angle weighted mean of 4 x 4 source texels);
//   * the atlas (envlight.okayshader), 320 x 128, every tile at the top: six specular levels for roughness 0, 0.2 .. 1
//     (128, 64, 32, 16, 8, 4 texels), the irradiance (32), the split-sum table (32: x n.v, y roughness) and the mean (4).
// The bake is done on the GPU in its own device frame, before the scene's frame is submitted, and only when the
// environment changed (the sun moved, a sky setting or the ambient changed); otherwise the last atlas is kept. Written for
// okr::Device with 2D render targets (cubemaps are not used yet: the octahedral layout is the interim form until the
// device has them, and the maths does not change with the layout).
//
// ProbeGridTexture uploads the scene's baked LightProbeGrid (LightProbes.hpp, baked by LightProbeBake.hpp) as one RGBA8
// picture (Pbr.hpp PackProbeGrid) for the lit program's diffuse ambient; again only when the grid changed.
// Our own code, written from the papers listed in Pbr.hpp.
// ---------------------------------------------------------------------------------------------------------------------
#include "okay/Render/OkayRenderer/Device.hpp"
#include "okay/Render/OkayRenderer/FramePasses.hpp"
#include "okay/Math/Vec3.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace okay {

class Scene;
struct LightProbeGrid;

namespace okr {

class EnvironmentLight {
public:
    static constexpr int kSourceSize = 128;   ///< the source map (and level 0)
    static constexpr int kSmallSize = 32;     ///< the copy the summed passes read (envlight.okayshader loops over it)
    static constexpr int kLevels = 6;         ///< specular levels, roughness k / (kLevels - 1)
    static constexpr int kTiles = 9;          ///< the levels, the irradiance, the split-sum table, the mean
    static constexpr int kAtlasWidth = 320, kAtlasHeight = 128;
    static constexpr std::uint16_t kViews = 11;   ///< views 0..10 of the bake's own frame

    EnvironmentLight() = default;
    ~EnvironmentLight() { Destroy(); }
    EnvironmentLight(const EnvironmentLight&) = delete;
    EnvironmentLight& operator=(const EnvironmentLight&) = delete;

    /// Build the program and the targets. False (Error()) when the device cannot: then the lit program falls back to the
    /// sky gradient for reflections (u_env.x = 0).
    bool Init(Device& dev);
    void Destroy();
    const std::string& Error() const { return m_error; }

    /// Bake `scene`'s environment when it changed since the last bake: submits views 0..kViews-1 and runs a device frame,
    /// so call it before anything of the scene's frame is submitted. `ambSky` / `ambGround`: the hemisphere ambient (the
    /// environment of a scene without a sky). True when the atlas is ready (baked now or before).
    bool Update(const Scene& scene, const Vec3& ambSky, const Vec3& ambGround, SkyPass& sky, const ScreenQuad& quad);
    bool Ready() const { return m_ready; }
    TextureHandle Atlas() const;
    /// The lit program's u_envRect[9] (36 floats: per tile xy origin, zw size in texture coordinates) and u_envAtlas.
    void TileRects(float* rects36, float atlas4[4]) const;
    /// A pass that reads the atlas as lit does (u_env x on and y the last level, u_envRect, u_envAtlas, texture envMap;
    /// the screen-space reflections and their weight pass): `on` false binds `fallback` and says so in u_env.x.
    void Bind(PassProgram& prog, bool on, TextureHandle fallback) const;
    /// Bakes done so far (tests: a still scene bakes once).
    std::uint32_t Bakes() const { return m_bakes; }
    /// Where tile `k` lies in the atlas, in texels from the top-left (as view rectangles count).
    static void TileTexels(int k, int& x, int& y, int& size);

private:
    Device* m_dev = nullptr;
    PassProgram m_prog;
    RenderTargetHandle m_src, m_small, m_atlas;
    TextureHandle m_dummy;
    std::vector<float> m_key;   // what the last bake was made from
    bool m_ready = false;
    bool m_originBottomLeft = true;
    std::uint32_t m_bakes = 0;
    std::string m_error;
};

/// The scene's baked light probes as a picture for the lit program (u_probe*, texture probeGrid).
class ProbeGridTexture {
public:
    ~ProbeGridTexture() { Destroy(); }
    void Destroy();
    /// Upload `grid` when it differs from the last one (null or not baked: no probes). True when probes are bound.
    bool Update(Device& dev, const LightProbeGrid* grid);
    TextureHandle Texture() const { return m_tex; }
    /// u_probeOrigin, u_probeDims, u_probeTex (12 floats); u_probeDims.w is 0 without probes.
    void Uniforms(float origin4[4], float dims4[4], float tex4[4]) const;
    std::uint32_t Uploads() const { return m_uploads; }

private:
    Device* m_dev = nullptr;
    TextureHandle m_tex;
    std::uint64_t m_hash = 0;
    float m_origin[4] = {0, 0, 0, 1}, m_dims[4] = {0, 0, 0, 0}, m_texInfo[4] = {1, 1, 1, 0};
    std::uint32_t m_uploads = 0;
};

} // namespace okr
} // namespace okay
