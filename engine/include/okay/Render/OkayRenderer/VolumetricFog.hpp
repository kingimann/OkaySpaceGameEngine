#pragma once
// ---------------------------------------------------------------------------------------------------------------------
// OkayRenderer's volumetric fog and light shafts (docs/rendering/okay_renderer.md, "Volumetric fog"), on okr::Device's
// compute (Device.hpp, the compute block): the camera's view as a froxel grid in a compute buffer, filled by
// assets/shaders/okr/volfog.okayshader (MODE 0: each cell's fog density and the light it scatters: the fog colour, the sun
// through its shadow cascades, the point and spot lights; MODE 1: integrated front to back along each view ray), copied into
// an atlas picture by volfog_atlas.okayshader (the cells as per-instance data straight from the compute buffer) and applied
// to the frame by distance in volfog_apply.okayshader, before the post chain. Where it runs it replaces lit's analytic fog;
// without compute the analytic fog stays. Our own code.
// ---------------------------------------------------------------------------------------------------------------------
#include "okay/Render/OkayRenderer/Device.hpp"
#include "okay/Render/OkayRenderer/FramePasses.hpp"
#include "okay/Render/OkayRenderer/Sky.hpp"
#include "okay/Math/Mat4.hpp"
#include "okay/Render/Lighting.hpp"   // LightSample
#include "okay/Math/Vec3.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace okay {
namespace okr {

struct VolumetricFogSettings {
    bool on = true;                 ///< with the scene's fog on and compute on the device; OKAY_VOLUMETRIC_FOG=0 turns it off
    int columns = 32, rows = 18;    ///< cells across and up
    int slices = 48;                ///< depth slices (at most 64), spaced exponentially from nearDistance to the far one
    float nearDistance = 0.5f;
    float farDistance = 0.0f;       ///< 0: the fog's own (linear: its end; else where 2 % of the light gets through, at most 200)
    float lightStrength = 0.35f;    ///< how much of the sun and the lights the fog scatters towards the camera
    float sunPhase = 0.5f;          ///< the Henyey-Greenstein g: 0 the same all round, towards 1 brighter looking at the sun
};

/// What one frame's fog needs from the scene renderer (the frame's light: linear when the frame is).
struct VolumetricFogInput {
    Mat4 vp;                        ///< the camera without the jitter, OpenGL clip space
    Vec3 eye;
    float fogColor[3] = {0, 0, 0};
    int fogMode = 0;                ///< 0 linear, 1 exponential, 2 height
    float fogStart = 0, fogEnd = 1, fogDensity = 0, fogHeight = 0, fogFalloff = 0;
    bool sun = false;
    Vec3 toSun{0, 1, 0};
    float sunColor[3] = {0, 0, 0};
    int cascades = 0;               ///< 0: no shadow
    const float* cascadeMatrices = nullptr;   ///< 16 floats each: world -> (u, v, depth) of the cascade
    const float* cascadeSpheres = nullptr;    ///< 4 floats each
    TextureHandle shadowMap;        ///< the cascades' atlas (a compare texture)
    int lights = 0;                 ///< point / spot lights, at most 8
    float lightPos[8 * 4] = {}, lightDir[8 * 4] = {}, lightColor[8 * 4] = {}, lightCone[8 * 4] = {};
    /// Per light: x its first tile in the local shadow atlas (-1: no shadow), y tiles (1 a spot, 6 a point light), z strength.
    float lightShadow[8 * 4] = {-1, 0, 0, 0, -1, 0, 0, 0, -1, 0, 0, 0, -1, 0, 0, 0, -1, 0, 0, 0, -1, 0, 0, 0, -1, 0, 0, 0, -1, 0, 0, 0};
    const float* localMatrices = nullptr;   ///< 16 tiles x 16 floats: world -> a tile's (u, v, depth); only lights whose
                                            ///< tiles are all among the first 16 get shadows in the fog
    int localGrid = 4;                      ///< tiles per side of the local atlas (4; 8 when the light clusters grow it)
    TextureHandle localShadowMap;           ///< the local atlas (a compare texture); invalid: no local shadows
    bool localRowsFromBottom = true;        ///< texture rows start at the bottom (OpenGL)
    float depthFar = 1.0f;          ///< the distance the linear depth picture's 1.0 stands for
    /// Ray-traced global illumination (SceneRenderer, "Ray-traced global illumination"): its probes' mean radiance scales the
    /// fog colour's scattered light where they are (a dark closed room's fog is dark, a lit corridor's bright), relative to
    /// `giAmbient` (the luminance of the ambient light the fog colour stands for). Invalid `giProbes`: the fog colour as is.
    ComputeBufferHandle giProbes;
    float giGrid[4] = {0, 0, 0, 0};     ///< xyz probe counts, w the probes' first record
    float giOrigin[4] = {0, 0, 0, 1};   ///< xyz probe (0, 0, 0), w the spacing
    float giStride = 0.0f;              ///< records per probe
    float giAmbient = 1.0f;
    /// The physical atmosphere (Sky.hpp; null: none): its air scatters the sun (through the transmittance table) and the
    /// sky's light (the multiple scattering table) in every cell, the aerial perspective.
    const AtmosphereLuts* atmosphere = nullptr;
    /// The clouds' shadow on the sun's light (invalid: none): the texture holding it, its square on the ground (x, z of
    /// the corner and the side, world units) and its region in the texture (origin and size, texture coordinates).
    TextureHandle cloudShadow;
    float cloudRect[3] = {0, 0, 1};
    float cloudUv[4] = {0, 0, 1, 1};
    const SkySettings* sky = nullptr;
    /// The shadow pictures the fog reads hold what they held last frame (SceneRenderer: no cascade and no local tile drawn
    /// again). With this, the same camera, lights and settings, and no GI probes or cloud shadow (they change on their own),
    /// Apply keeps last frame's cells and only applies them: a still camera in the editor runs no froxel passes.
    bool shadowsKept = false;
};

class VolumetricFog {
public:
    /// The point and spot lights the froxel pass takes (at most `cap`, kMaxLights): ChooseLights' order among them
    /// (ShadowSetup.hpp: brightness, reach and distance to this view; a light kept last frame counts 1.25 times, so the
    /// choice is steady). Returns their places in `lights`, most important first; `kept` carries last frame's choice.
    static constexpr std::size_t kMaxLights = 8;
    static std::vector<int> ChooseLights(const std::vector<LightSample>& lights, const Mat4& vp, const Vec3& eye,
                                         std::vector<std::uint8_t>& kept, std::size_t cap = kMaxLights);

    VolumetricFog() = default;
    ~VolumetricFog() { Destroy(); }
    VolumetricFog(const VolumetricFog&) = delete;
    VolumetricFog& operator=(const VolumetricFog&) = delete;

    /// Build the programs. False (Error()) without compute or when one does not build.
    bool Init(Device& dev);
    void Destroy();
    bool Ready() const { return m_dev != nullptr; }
    const std::string& Error() const { return m_error; }

    /// The fog's far distance for these settings (VolumetricFogSettings::farDistance, or the fog's own).
    static float FarDistance(const VolumetricFogSettings& s, const VolumetricFogInput& in);

    /// The froxel passes and the apply pass: `frame` (w x h, `format`) with `depth` (the linear depth picture) into a new
    /// target of the same size and format, returned (invalid on failure: Error()). Views from `view` on (three).
    RenderTargetHandle Apply(std::uint16_t& view, const VolumetricFogSettings& s, const VolumetricFogInput& in, TextureHandle frame,
                             TextureHandle depth, int w, int h, TextureFormat format);
    int LastPasses() const { return m_passes; }
    /// The last Apply kept the frame before's cells (no froxel passes ran: VolumetricFogInput::shadowsKept).
    bool LastReused() const { return m_reused; }
    /// The atlas of the last frame (L rgb, T per cell; slices in tiles): for tests.
    RenderTargetHandle Atlas() const { return m_atlas; }
    int AtlasWidth() const { return m_aw; }
    int AtlasHeight() const { return m_ah; }
    /// Diagnostics for tests: the last frame's atlas copied into RGBA8 (L rgb and T in alpha, 0..1 as 0..255; rows from
    /// the bottom as the atlas is addressed) and read back. False when it cannot be.
    bool DebugReadAtlas(std::vector<std::uint8_t>& rgba);

private:
    bool EnsureResources(const VolumetricFogSettings& s, int w, int h, TextureFormat format);
    Device* m_dev = nullptr;
    ProgramHandle m_scatter, m_integrate;
    int m_probesStage = -1;               // the scatter program's `probes` buffer (ray-traced GI)
    int m_stage[2][2] = {{0, 1}, {0, 1}};   // per program: the stage of the cells (cellsOut / cellsIn) and of `result`
    PassProgram m_atlasProg, m_apply;
    PassProgram m_debugCopy;      // DebugReadAtlas's copy (post.okayshader with a copy surface), made on first use
    ScreenQuad m_quad;
    ComputeBufferHandle m_cells, m_result;
    std::uint32_t m_cellCount = 0;
    RenderTargetHandle m_atlas, m_out;
    int m_aw = 0, m_ah = 0, m_ow = 0, m_oh = 0, m_tiles = 1;
    TextureFormat m_of = TextureFormat::RGBA8;
    int m_passes = 0;
    std::uint64_t m_key = 0;      // what the atlas holds (0: nothing that can be kept)
    std::uint64_t m_made = 0;     // counts EnsureResources' new buffers and atlases (part of the key)
    bool m_reused = false;
    std::string m_error;
};

} // namespace okr
} // namespace okay
