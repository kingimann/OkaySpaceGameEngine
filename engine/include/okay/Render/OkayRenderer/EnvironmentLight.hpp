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
                       std::uint16_t view, const ScreenQuad& quad, std::vector<RenderTargetHandle>& temp, float backgroundScale = 1.0f);
    /// One envlight pass (`mode` 7 table, 8 copy, 9 light probe) into the rectangle (x, y, w, h) (view coordinates) of the
    /// 2D target `target`: `picture` bound as envPicture, `cube` as envSource (a black cube when none), `channel` for mode 9.
    void SubmitRect(std::uint16_t view, RenderTargetHandle target, int targetW, int targetH, int x, int y, int w, int h,
                    float mode, TextureHandle picture, TextureHandle cube, float channel, const ScreenQuad& quad);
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

/// The lit program's data picture (texture lightData): one RGBA16F render target holding, in its own regions (rows from the
/// top, as view rectangles count):
///   rows 0..31, columns 0..31:  the split-sum table (x n.v, y roughness -> A, B), drawn once on the GPU (envlight mode 7);
///   rows 32..543, columns 0..63: the light masks (LightCookies, 64 x 64 each, eight one under the other), copied from
///                               their picture when they change (envlight mode 8);
///   rows 544..1055, columns 0..1023: picture tiles, 8 x 4 of 128: the decals' pictures and the visible materials' maps
///                               (clear coat, sheen, anisotropy), copied in when first used;
///   rows 0..127, the 128 columns at the right edge (right of the picture tiles and the probes): the volumetric clouds'
///                               shadow map (Sky.hpp CloudLayer), drawn when the clouds move;
///   rows 0..1023, the 896 columns left of the clouds' square (right of the picture tiles and the probes): the shadow
///                               tint maps (round 11, shadow_tint.okayshader): what the see-through shadow casters let
///                               through of the sun (rows 0..223: its cascades side by side) and of the local lights
///                               (rows 224..1023, 800 columns: their tiles in the depth atlas's own layout), drawn each
///                               frame that has such casters. (896: the picture is then 2048 wide, the smallest
///                               largest-texture size the renderer accepts;)
///   from row 1056:               the light-probe grid's first-order harmonics, raw floats: per probe and colour channel one
///                               texel (L00, L1y, L1z, L1x) at column c nx + x, row z ny + y of the region (Pbr.hpp
///                               PackLightData's layout), copied from the CPU bake (an RGBA16F picture of the grid) or
///                               written probe by probe by the GPU bake (envlight mode 9 from a capture of the scene).
/// One sampler for all three keeps lit within bgfx's 16 with a surface's own pictures. The lit program reads each region
/// through its rectangle in texture coordinates (Rects), which accounts for where the device's texture rows start.
class LightDataTarget {
public:
    static constexpr int kTable = 32, kMaskWidth = 64, kMaskRows = 8, kMaskHeight = 64 * 8;
    /// The picture tiles (Decal colour and normal pictures, MeshRenderer's clear coat / sheen / anisotropy maps), 8 x 4
    /// tiles of 128, under the masks.
    static constexpr int kDecalTile = 128, kDecalCols = 8, kDecalRowsOfTiles = 4, kDecalRow = 32 + 64 * 8,
                         kDecalWidth = kDecalTile * kDecalCols, kDecalHeight = kDecalTile * kDecalRowsOfTiles;
    static constexpr int kProbeRow = kDecalRow + kDecalHeight;
    static constexpr int kClouds = 128;   ///< region 4: the volumetric clouds' shadow map (Sky.hpp CloudLayer), at the right edge
    /// Regions 5 and 6: the shadow tint maps (shadow_tint.okayshader): the sun's cascades in a row, kTintSun rows high (four
    /// cascades: 224 x 224 each); the local lights' tiles in a square of kTintLocal (4 x 4 tiles: 200 each; 8 x 8: 100).
    static constexpr int kTintWidth = 896, kTintSun = 224, kTintLocal = 800;
    ~LightDataTarget() { Destroy(); }
    void Destroy();
    /// The target for a grid of nx x ny x nz probes (0: none). True when it was made (again): every region must be drawn.
    bool Ensure(Device& dev, int nx, int ny, int nz);
    bool Valid() const { return m_rt.Valid(); }
    RenderTargetHandle Target() const { return m_rt; }
    TextureHandle Texture() const;
    int Width() const { return m_w; }
    int Height() const { return m_h; }
    /// Region `r` (0 table, 1 masks, 2 probes, 3 decal pictures, 4 the clouds' shadow, 5 the sun's shadow tint, 6 the local
    /// lights' shadow tint) in view coordinates.
    void Region(int r, int& x, int& y, int& w, int& h) const;
    /// The view rectangle (1 x 1) of logical texel (col, row) of the probe region (row 0 = the region's first row as the
    /// lit program counts it).
    void ProbeTexel(int col, int row, int& x, int& y) const;
    /// The lit program's u_ldTable, u_ldMasks, u_ldProbes: each region's origin (xy) and size (zw) in texture coordinates.
    void Rects(float table4[4], float masks4[4], float probes4[4]) const;
    /// The decal region's rectangle (u_ldDecals), and the view rectangle (kDecalTile square) of picture tile `tile` (0..31:
    /// column tile % 8, row tile / 8 as the lit program counts them).
    void DecalRect(float decals4[4]) const;
    void DecalTileView(int tile, int& x, int& y) const;
    std::vector<std::string> decalTiles;   ///< the picture in each picture tile ("" free), kept while the target lives
    /// Region `r`'s origin and size in texture coordinates (Rects' for one region; lit's u_ldClouds for region 4).
    void RectOf(int r, float out4[4]) const;

    bool tableDrawn = false;           ///< the split-sum table is in place
    std::size_t maskCount = (std::size_t)-1;   ///< the light masks copied (LightCookies::Store().size(); -1: none yet)
    std::uint64_t cpuProbeHash = 0;    ///< the CPU-baked grid copied in (0: none)
    std::uint32_t uploads = 0;         ///< CPU grids copied in so far
private:
    Device* m_dev = nullptr;
    RenderTargetHandle m_rt;
    int m_w = 0, m_h = 0, m_nx = 0, m_ny = 0, m_nz = 0;
    bool m_originBottomLeft = true;
};

} // namespace okr
} // namespace okay
