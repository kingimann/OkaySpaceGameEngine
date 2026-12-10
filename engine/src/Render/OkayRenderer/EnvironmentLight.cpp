// ---------------------------------------------------------------------------------------------------------------------
// OkayRenderer's image-based light and GPU light probes (EnvironmentLight.hpp, docs/rendering/okay_renderer.md
// "Physically based light"). Device-only code: no graphics API here. Our own code; the maths is in envlight.okayshader and
// Pbr.hpp (Walter et al. 2007, Heitz 2014, Karis 2013, the OpenGL cube face table).
// ---------------------------------------------------------------------------------------------------------------------
#include "okay/Render/OkayRenderer/EnvironmentLight.hpp"
#include "okay/Render/OkayRenderer/Pbr.hpp"

#include "okay/Core/StringId.hpp"
#include "okay/Optimize/MipBudget.hpp"
#include "okay/Render/Atmosphere.hpp"
#include "okay/Render/LightProbes.hpp"
#include "okay/Scene/Scene.hpp"

#include <algorithm>
#include <cmath>
#include <string_view>

namespace okay {
namespace okr {

namespace {
bool CanDrawFloatCubes(const Caps& c) { return ((c.cubeTargetFormats >> (unsigned)TextureFormat::RGBA16F) & 1u) != 0; }
RenderState PassState() {
    RenderState st;
    st.depth = RenderState::Depth::Off;
    st.depthWrite = false;
    st.cull = RenderState::Cull::None;
    return st;
}
} // namespace

// ---- CubePrefilter ------------------------------------------------------------------------------------------------

bool CubePrefilter::Init(Device& dev) {
    Destroy();
    m_dev = &dev;
    m_error.clear();
    if (!m_prog.Build(dev, "envlight")) { m_error = m_prog.Error(); return false; }
    m_small = dev.CreateCubeTarget(kSmallSize, TextureFormat::RGBA16F, 1);
    const std::uint8_t black[4] = {0, 0, 0, 255};
    TextureDesc td;
    td.width = td.height = 1;
    m_flat = dev.CreateTexture(td, black);
    if (!m_small.Valid() || !m_flat.Valid()) { m_error = dev.LastError(); Destroy(); m_dev = &dev; return false; }
    return true;
}

void CubePrefilter::Destroy() {
    if (m_dev) { m_dev->Destroy(m_small); m_dev->Destroy(m_flat); }
    m_small = m_flat = TextureHandle{};
    m_prog.Destroy();
}

std::uint16_t CubePrefilter::Submit(TextureHandle src, TextureHandle dst, int dstSize, bool irradiance, std::uint16_t view,
                                    const ScreenQuad& quad, std::vector<RenderTargetHandle>& temp) {
    if (!Valid() || !m_dev) return view;
    const bool fromTop = !m_dev->GetCaps().originBottomLeft;
    SamplerDesc smp;
    smp.clamp = true;
    smp.linear = true;
    const RenderState st = PassState();
    // One view per face and level: the face target, then the pass.
    auto pass = [&](TextureHandle into, int mip, int size, float mode, float alpha) {
        for (int f = 0; f < 6; ++f) {
            const RenderTargetHandle t = m_dev->CubeFaceTarget(into, f, mip, false);
            if (!t.Valid()) continue;
            temp.push_back(t);
            ViewDesc v;
            v.target = t;
            v.width = v.height = size;
            m_dev->SetView(view, v);
            m_prog.Uniform4("u_envMode", mode, alpha, fromTop ? 1.0f : 0.0f, 0.0f);
            m_prog.Uniform4("u_envFace", (float)f);
            m_prog.Texture("envSource", src, smp);
            m_prog.Texture("envSmall", mode > 4.5f ? src : m_small, smp);   // the small copy is being drawn: not read
            m_prog.Texture("envPicture", m_flat, smp);
            quad.Bind();
            m_prog.Submit(view, st);
            ++view;
        }
    };
    pass(m_small, 0, kSmallSize, 5.0f, 0.0f);   // the 16 x 16 copy the summed passes read
    for (int k = 0; k < kSpecLevels; ++k) {
        const int size = std::max(1, dstSize >> k);
        const float rough = (float)k / (float)(kSpecLevels - 1);
        pass(dst, k, size, k == 0 ? 0.0f : (k == 1 ? 1.0f : 2.0f), rough * rough);
    }
    if (irradiance && (dstSize >> kSpecLevels) >= 1) {
        pass(dst, kSpecLevels, std::max(1, dstSize >> kSpecLevels), 3.0f, 0.0f);                // irradiance
        if ((dstSize >> (kSpecLevels + 1)) >= 1)
            pass(dst, kSpecLevels + 1, std::max(1, dstSize >> (kSpecLevels + 1)), 4.0f, 0.0f);  // mean
    }
    return view;
}

void CubePrefilter::SubmitPicture(TextureHandle picture, const float vpAtOrigin[16], bool displayColours, TextureHandle background, TextureHandle dst,
                                  int face, int size, std::uint16_t view, const ScreenQuad& quad,
                                  std::vector<RenderTargetHandle>& temp, float backgroundScale) {
    if (!Valid() || !m_dev) return;
    const RenderTargetHandle t = m_dev->CubeFaceTarget(dst, face, 0, false);
    if (!t.Valid()) return;
    temp.push_back(t);
    ViewDesc v;
    v.target = t;
    v.width = v.height = size;
    m_dev->SetView(view, v);
    SamplerDesc smp;
    smp.clamp = true;
    smp.linear = true;
    m_prog.Uniform4("u_envMode", 6.0f, 0.0f, m_dev->GetCaps().originBottomLeft ? 0.0f : 1.0f, displayColours ? 1.0f : 0.0f);
    m_prog.Uniform4("u_envFace", (float)face, 0.0f, backgroundScale);
    m_prog.Uniform("u_envVP", vpAtOrigin);
    m_prog.Texture("envSource", background, smp);   // where the picture is empty (never the cube being drawn)
    m_prog.Texture("envSmall", m_small, smp);
    m_prog.Texture("envPicture", picture, smp);
    quad.Bind();
    m_prog.Submit(view, PassState());
}

void CubePrefilter::SubmitRect(std::uint16_t view, RenderTargetHandle target, int targetW, int targetH, int x, int y, int w,
                               int h, float mode, TextureHandle picture, TextureHandle cube, float channel, const ScreenQuad& quad) {
    if (!Valid() || !m_dev || !target.Valid()) return;
    ViewDesc v;
    v.target = target;
    v.x = x; v.y = y; v.width = w; v.height = h;
    (void)targetW; (void)targetH;
    m_dev->SetView(view, v);
    SamplerDesc nearest;
    nearest.clamp = true;
    nearest.linear = false;
    m_prog.Uniform4("u_envMode", mode, 0.0f, m_dev->GetCaps().originBottomLeft ? 0.0f : 1.0f, 0.0f);
    m_prog.Uniform4("u_envFace", 0.0f, channel, 1.0f);
    SamplerDesc bilinear;
    bilinear.clamp = true;
    bilinear.linear = true;   // mode 9 reads between four texels of the capture: their mean
    m_prog.Texture("envSource", cube.Valid() ? cube : m_small, mode > 8.5f ? bilinear : nearest);
    m_prog.Texture("envSmall", m_small, nearest);
    m_prog.Texture("envPicture", picture.Valid() ? picture : m_flat, nearest);
    quad.Bind();
    m_prog.Submit(view, PassState());
}

// ---- EnvironmentLight -----------------------------------------------------------------------------------------------

bool EnvironmentLight::MakeBlackCube(Device& dev) {
    if (m_black.Valid()) return true;
    const std::uint8_t black[4] = {0, 0, 0, 255};
    TextureLevel faces[6];
    for (TextureLevel& f : faces) { f.data = black; f.bytes = 4; }
    TextureDesc td;
    td.width = td.height = 1;
    td.cube = true;
    m_black = dev.CreateTextureLevels(td, faces, 1);
    if (m_black.Valid()) m_dev = &dev;
    return m_black.Valid();
}

bool EnvironmentLight::Init(Device& dev) {
    const TextureHandle black = m_black;
    m_black = TextureHandle{};   // kept across Destroy: it does not depend on the rest
    Destroy();
    m_black = black;
    m_dev = &dev;
    m_error.clear();
    m_originBottomLeft = dev.GetCaps().originBottomLeft;
    if (!CanDrawFloatCubes(dev.GetCaps())) { m_error = dev.GetCaps().rendererName + " cannot draw into RGBA16F cube textures"; return false; }
    if (!m_filter.Init(dev)) { m_error = m_filter.Error(); return false; }
    m_src = dev.CreateCubeTarget(kSourceSize, TextureFormat::RGBA16F, 1);
    m_env = dev.CreateCubeTarget(kEnvSize, TextureFormat::RGBA16F, optimize::FullMipCount(kEnvSize, kEnvSize));
    if (!m_src.Valid() || !m_env.Valid()) {
        m_error = "the environment's cubes could not be made: " + dev.LastError();
        const TextureHandle keep = m_black;
        m_black = TextureHandle{};
        Destroy();
        m_black = keep;
        m_dev = &dev;
        return false;
    }
    return true;
}

void EnvironmentLight::Destroy() {
    if (m_dev) {
        m_dev->Destroy(m_src);
        m_dev->Destroy(m_env);
        m_dev->Destroy(m_black);
    }
    m_src = m_env = m_black = TextureHandle{};
    m_filter.Destroy();
    m_key.clear();
    m_ready = false;
}

bool EnvironmentLight::Update(const Scene& scene, const Vec3& ambSky, const Vec3& ambGround, SkyPass& sky,
                              const ScreenQuad& quad) {
    if (!m_dev || !m_filter.Valid() || !m_env.Valid() || !quad.Valid()) return false;
    const auto& rs = scene.renderSettings;
    // What the environment is made of: the sky's gradient and sun (Procedural), the Colour gradient, or the ambient.
    Vec3 zenith, horizon, ground;
    bool sunOn = false, clouds = false;
    if (rs.skybox) {
        EffectiveSkyColors(rs, zenith, horizon, ground);   // the sun's palette (Procedural) or the Colour gradient
        const bool procedural = rs.skyMode == Scene::RenderSettings::SkyProcedural;
        sunOn = procedural;
        clouds = procedural && rs.cloudCover > 0.0f;
    } else {
        zenith = ambSky;
        ground = ambGround;
        horizon = (ambSky + ambGround) * 0.5f;
    }
    const Vec3 sun = SunDirection();
    // Small steps (a sun that moves less than about a quarter of a degree, colour changes below 1/1000) keep the last bake.
    auto q = [](float v) { return std::round(v * 1000.0f); };
    const std::vector<float> key = {
        q(zenith.x), q(zenith.y), q(zenith.z), q(horizon.x), q(horizon.y), q(horizon.z), q(ground.x), q(ground.y), q(ground.z),
        sunOn ? 1.0f : 0.0f, clouds ? 1.0f : 0.0f, std::round(sun.x * 250.0f), std::round(sun.y * 250.0f), std::round(sun.z * 250.0f),
        q(rs.skySunDisc), q(rs.skySunHalo), q(rs.skyHaze), q(rs.cloudCover), q(rs.cloudDensity), q(rs.cloudScale),
        q(rs.skyStarDensity), q(rs.skyStarBright), sky.Physical() ? 1.0f : 0.0f,
        sky.CloudsInEnvironment() ? 1.0f : 0.0f};   // the physical atmosphere's sky (Sky.hpp)
    if (m_ready && key == m_key) return true;

    const bool fromTop = !m_originBottomLeft;
    std::vector<RenderTargetHandle> temp;
    // Views 0..5: the sky into the source cube's faces.
    std::uint16_t view = 0;
    bool drew = true;
    for (int f = 0; f < 6 && drew; ++f) {
        const RenderTargetHandle t = m_dev->CubeFaceTarget(m_src, f, 0, false);
        if (!t.Valid()) { drew = false; break; }
        temp.push_back(t);
        ViewDesc v;
        v.target = t;
        v.width = v.height = kSourceSize;
        m_dev->SetView(view, v);
        drew = sky.DrawDirections(view, scene, zenith, horizon, ground, sunOn, clouds, f, fromTop, quad);
        ++view;
    }
    if (drew) m_filter.Submit(m_src, m_env, kEnvSize, true, view, quad, temp);
    m_dev->Frame();
    for (RenderTargetHandle t : temp) m_dev->Destroy(t);
    // bgfx frees destroyed frame buffers only at the end of the next frame, and a bake makes about 60 (one per cube face and
    // level) of its 128: an empty frame now gives them back before this frame makes its own targets (a resized frame
    // remakes dozens; without it they ran out).
    if (!temp.empty()) m_dev->Frame();
    if (!drew) { m_error = "the sky could not be drawn into the cube: " + m_dev->LastError(); return m_ready; }
    if (m_dev->Failed()) { m_error = "the device failed while baking the environment"; m_ready = false; return false; }
    m_key = key;
    m_ready = true;
    ++m_bakes;
    return true;
}

// ---- LightDataTarget ----------------------------------------------------------------------------------------------

void LightDataTarget::Destroy() {
    if (m_dev) m_dev->Destroy(m_rt);
    m_rt = RenderTargetHandle{};
    m_w = m_h = m_nx = m_ny = m_nz = 0;
    decalTiles.clear();
    tableDrawn = false;
    maskCount = (std::size_t)-1;
    cpuProbeHash = 0;
}

bool LightDataTarget::Ensure(Device& dev, int nx, int ny, int nz) {
    nx = std::max(0, nx); ny = std::max(0, ny); nz = std::max(0, nz);
    if (nx * ny * nz == 0) nx = ny = nz = 0;
    if (m_rt.Valid() && m_dev == &dev && nx == m_nx && ny == m_ny && nz == m_nz) return false;
    Destroy();
    m_dev = &dev;
    m_originBottomLeft = dev.GetCaps().originBottomLeft;
    m_nx = nx; m_ny = ny; m_nz = nz;
    // The shadow tint maps, then the clouds' square, right of the decal tiles and the probes.
    m_w = std::max(kDecalWidth, 3 * nx) + kTintWidth + kClouds;
    m_h = kProbeRow + std::max(1, ny * nz);
    RenderTargetDesc d;
    d.width = m_w;
    d.height = m_h;
    d.color = true;
    d.colorFormat = TextureFormat::RGBA16F;
    d.depth = false;
    m_rt = dev.CreateRenderTarget(d);
    if (!m_rt.Valid()) { m_w = m_h = 0; return false; }
    return true;
}

void LightDataTarget::DecalRect(float d4[4]) const {
    int x, y, w, h;
    Region(3, x, y, w, h);
    const float W = (float)std::max(1, m_w), H = (float)std::max(1, m_h);
    d4[0] = (float)x / W;
    d4[1] = m_originBottomLeft ? (float)(m_h - y - h) / H : (float)y / H;
    d4[2] = (float)w / W;
    d4[3] = (float)h / H;
}

void LightDataTarget::DecalTileView(int tile, int& x, int& y) const {
    int rx, ry, rw, rh;
    Region(3, rx, ry, rw, rh);
    const int col = tile % kDecalCols, row = tile / kDecalCols;
    x = rx + col * kDecalTile;
    // Where texture rows start at the bottom (OpenGL), the region's first tile row as the program reads it is its lower one.
    y = m_originBottomLeft ? ry + rh - (row + 1) * kDecalTile : ry + row * kDecalTile;
}

TextureHandle LightDataTarget::Texture() const { return (m_dev && m_rt.Valid()) ? m_dev->RenderTargetColor(m_rt) : TextureHandle{}; }

void LightDataTarget::Region(int r, int& x, int& y, int& w, int& h) const {
    x = 0;
    if (r == 0) { y = 0; w = kTable; h = kTable; }
    else if (r == 1) { y = kTable; w = kMaskWidth; h = kMaskHeight; }
    else if (r == 3) { y = kDecalRow; w = kDecalWidth; h = kDecalHeight; }
    else if (r == 2) { y = kProbeRow; w = std::max(1, 3 * m_nx); h = std::max(1, m_ny * m_nz); }
    else if (r == 5) { x = m_w - kClouds - kTintWidth; y = 0; w = kTintWidth; h = kTintSun; }
    else if (r == 6) { x = m_w - kClouds - kTintWidth; y = kTintSun; w = h = kTintLocal; }
    else { x = m_w - kClouds; y = 0; w = h = kClouds; }
}

void LightDataTarget::ProbeTexel(int col, int row, int& x, int& y) const {
    int rx, ry, rw, rh;
    Region(2, rx, ry, rw, rh);
    x = rx + col;
    // Where texture rows start at the bottom (OpenGL), a region's first row as the program reads it is its lowest one.
    y = m_originBottomLeft ? ry + (rh - 1 - row) : ry + row;
}

void LightDataTarget::RectOf(int r, float out[4]) const {
    int x, y, w, h;
    Region(r, x, y, w, h);
    const float W = (float)std::max(1, m_w), H = (float)std::max(1, m_h);
    out[0] = (float)x / W;
    out[1] = m_originBottomLeft ? (float)(m_h - y - h) / H : (float)y / H;
    out[2] = (float)w / W;
    out[3] = (float)h / H;
}

void LightDataTarget::Rects(float t4[4], float m4[4], float p4[4]) const {
    RectOf(0, t4);
    RectOf(1, m4);
    RectOf(2, p4);
}

} // namespace okr
} // namespace okay
