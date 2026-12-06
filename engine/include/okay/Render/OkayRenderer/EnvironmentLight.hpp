#pragma once
// ---------------------------------------------------------------------------------------------------------------------
// OkayRenderer's image-based light and light probes on the GPU (docs/rendering/okay_renderer.md, "Physically based light").
//
// EnvironmentLight bakes the scene's environment into one RGBA16F cube the lit program reads (lit.okayshader u_env, envMap):
//   * the source: the sky in every direction, a 256 x 256 cube (SkyPass::DrawDirections, the Procedural sky's maths; the
//     Colour gradient when the scene's sky is not procedural; the hemisphere ambient when it has no sky);
//   * its 16 x 16 copy (each texel the solid-angle weighted mean of 16 x 16 source directions);
//   * the environment cube, 256 x 256 with its whole chain (envlight.okayshader): levels 0..5 the sky prefiltered for
//     roughness 0, 0.2 .. 1 (256 .. 8 texels), level 6 (4 x 4) its irradiance, level 7 (2 x 2) its mean colour (every
//     texel the same). 256 so the irradiance has 4 x 4 texels a face (at 128 it had 2 x 2, visibly coarser).
// Drawn on the GPU into cube faces (Device::CreateCubeTarget / CubeFaceTarget) in a device frame of its own, before the scene's
// frame is submitted, and only when the environment changed (the sun moved, a sky setting or the ambient changed);
// otherwise the last cube is kept. Every bgfx backend we use can draw into RGBA16F cubes; on a device that cannot
// (Caps::cubeTargetFormats) Init fails and the lit program falls back to the plain sky gradient for reflections.
//
// LightDataTexture is the lit program's RGBA8 data picture (Pbr.hpp PackLightData): the split-sum table and the scene's
// baked LightProbeGrid (LightProbes.hpp, baked by LightProbeBake.hpp), uploaded again only when the grid changes.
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

/// The prefiltering passes shared by the environment and the reflection probes (envlight.okayshader).
class CubePrefilter {
public:
    static constexpr int kSmallSize = 16;     ///< the copy the summed passes read (envlight.okayshader loops over it)
    static constexpr int kSpecLevels = 6;     ///< roughness k / (kSpecLevels - 1) in level k
    bool Init(Device& dev);
    void Destroy();
    bool Valid() const { return m_prog.Valid() && m_small.Valid(); }
    const std::string& Error() const { return m_error; }
    /// Submit, from view `firstView` on, the passes that fill `dst` (a cube made by CreateCubeTarget, `dstSize` with its whole
    /// chain) from `src` (a cube of any size, level 0 drawn): its 16 x 16 copy, the specular levels and, with `irradiance`,
    /// the irradiance and mean levels after them. The face targets made are added to `temp` (destroy them after the frame).
    /// Returns the next free view.
    std::uint16_t Submit(TextureHandle src, TextureHandle dst, int dstSize, bool irradiance, std::uint16_t firstView,
                         const ScreenQuad& quad, std::vector<RenderTargetHandle>& temp);
    /// Submit into view `view` the pass that fills face `face` (level 0, `size` texels) of the cube `dst` from `picture`, the
    /// scene drawn by a camera whose view-projection with its eye at the origin is `vpAtOrigin` (envlight mode 6);
    /// `displayColours`: the picture holds display colours (turned back into linear light). The face target goes to `temp`.
    /// `background`: a cube seen where the picture is empty (the environment, or BlackCube()).
    void SubmitPicture(TextureHandle picture, const float vpAtOrigin[16], bool displayColours, TextureHandle background, TextureHandle dst, int face, int size,
                       std::uint16_t view, const ScreenQuad& quad, std::vector<RenderTargetHandle>& temp);
private:
    Device* m_dev = nullptr;
    PassProgram m_prog;
    TextureHandle m_small, m_flat;   // the 16 x 16 copy; a 1 x 1 picture for envPicture when no pass reads it
    std::string m_error;
};

class EnvironmentLight {
public:
    static constexpr int kSourceSize = 256;   ///< the sky's cube
    static constexpr int kEnvSize = 256;      ///< the environment cube's level 0
    static constexpr int kIrradianceLevel = CubePrefilter::kSpecLevels;   ///< 6 (4 x 4); the mean is level 7

    EnvironmentLight() = default;
    ~EnvironmentLight() { Destroy(); }
    EnvironmentLight(const EnvironmentLight&) = delete;
    EnvironmentLight& operator=(const EnvironmentLight&) = delete;

    /// Build the program and the cubes. False (Error()) when the device cannot draw into RGBA16F cubes: then the lit program
    /// falls back to the sky gradient for reflections (u_env.x = 0).
    bool Init(Device& dev);
    void Destroy();
    const std::string& Error() const { return m_error; }

    /// Bake `scene`'s environment when it changed since the last bake: submits its views from 0 on and runs a device
    /// frame, so call it before anything of the scene's frame is submitted. `ambSky` / `ambGround`: the hemisphere ambient
    /// (the environment of a scene without a sky). True when the cube is ready (baked now or before).
    bool Update(const Scene& scene, const Vec3& ambSky, const Vec3& ambGround, SkyPass& sky, const ScreenQuad& quad);
    bool Ready() const { return m_ready; }
    TextureHandle Cube() const { return m_ready ? m_env : TextureHandle{}; }
    /// A 1 x 1 black cube to bind where no cube is (every sampler a program declares is bound; a 2D picture on a cube
    /// sampler is an error on OpenGL). Made by MakeBlackCube, kept apart from Init so it exists when the rest failed.
    TextureHandle BlackCube() const { return m_black; }
    bool MakeBlackCube(Device& dev);
    /// The prefiltering passes (the reflection probes use them too).
    CubePrefilter& Prefilter() { return m_filter; }
    /// Bakes done so far (tests: a still scene bakes once).
    std::uint32_t Bakes() const { return m_bakes; }

private:
    Device* m_dev = nullptr;
    CubePrefilter m_filter;
    TextureHandle m_src, m_env, m_black;
    std::vector<float> m_key;   // what the last bake was made from
    bool m_ready = false;
    bool m_originBottomLeft = true;
    std::uint32_t m_bakes = 0;
    std::string m_error;
};

/// The lit program's data picture (texture lightData): the split-sum table, and the scene's baked light probes.
class LightDataTexture {
public:
    ~LightDataTexture() { Destroy(); }
    void Destroy();
    /// Make the picture (the table alone, or with `grid` when it is baked), again only when the grid changed. True when
    /// probes are in it.
    bool Update(Device& dev, const LightProbeGrid* grid);
    TextureHandle Texture() const { return m_tex; }
    /// u_probeOrigin, u_probeDims (w 0 without probes), u_lightData.
    void Uniforms(float origin4[4], float dims4[4], float data4[4]) const;
    std::uint32_t Uploads() const { return m_uploads; }

private:
    Device* m_dev = nullptr;
    TextureHandle m_tex;
    std::uint64_t m_hash = 0;
    bool m_probes = false;
    float m_origin[4] = {0, 0, 0, 1}, m_dims[4] = {0, 0, 0, 0}, m_data[4] = {32, 32, 1, 0};
    std::uint32_t m_uploads = 0;
};

} // namespace okr
} // namespace okay
