// ---------------------------------------------------------------------------------------------------------------------
// OkayRenderer's image-based light and GPU light probes (EnvironmentLight.hpp, docs/rendering/okay_renderer.md
// "Physically based light"). Device-only code: no graphics API here. Our own code; the maths is in envlight.okayshader and
// Pbr.hpp (Walter et al. 2007, Heitz 2014, Karis 2013, Cigolle et al. 2014).
// ---------------------------------------------------------------------------------------------------------------------
#include "okay/Render/OkayRenderer/EnvironmentLight.hpp"
#include "okay/Render/OkayRenderer/Pbr.hpp"

#include "okay/Core/StringId.hpp"
#include "okay/Render/Atmosphere.hpp"
#include "okay/Render/LightProbes.hpp"
#include "okay/Scene/Scene.hpp"

#include <cmath>
#include <string_view>

namespace okay {
namespace okr {

void EnvironmentLight::TileTexels(int k, int& x, int& y, int& size) {
    // Six levels side by side (128, 64, 32, 16, 8, 4), then the irradiance (32), the table (32) and the mean (4), all at
    // the top of the 320 x 128 atlas.
    static const int kX[kTiles] = {0, 128, 192, 224, 240, 248, 252, 284, 316};
    static const int kSize[kTiles] = {128, 64, 32, 16, 8, 4, 32, 32, 4};
    if (k < 0 || k >= kTiles) k = 0;
    x = kX[k];
    y = 0;
    size = kSize[k];
}

bool EnvironmentLight::Init(Device& dev) {
    Destroy();
    m_dev = &dev;
    m_error.clear();
    m_originBottomLeft = dev.GetCaps().originBottomLeft;
    if (!m_prog.Build(dev, "envlight")) { m_error = m_prog.Error(); return false; }
    RenderTargetDesc d;
    d.color = true;
    d.colorFormat = TextureFormat::RGBA16F;
    d.depth = false;
    d.width = d.height = kSourceSize;
    m_src = dev.CreateRenderTarget(d);
    d.width = d.height = kSmallSize;
    m_small = dev.CreateRenderTarget(d);
    d.width = kAtlasWidth;
    d.height = kAtlasHeight;
    m_atlas = dev.CreateRenderTarget(d);
    const std::uint8_t black[4] = {0, 0, 0, 255};
    TextureDesc td;
    td.width = td.height = 1;
    m_dummy = dev.CreateTexture(td, black);
    if (!m_src.Valid() || !m_small.Valid() || !m_atlas.Valid() || !m_dummy.Valid()) {
        m_error = "the environment's float targets could not be made: " + dev.LastError();
        Destroy();
        m_dev = &dev;
        return false;
    }
    return true;
}

void EnvironmentLight::Destroy() {
    if (m_dev) {
        m_dev->Destroy(m_src);
        m_dev->Destroy(m_small);
        m_dev->Destroy(m_atlas);
        m_dev->Destroy(m_dummy);
    }
    m_src = m_small = m_atlas = RenderTargetHandle{};
    m_dummy = TextureHandle{};
    m_prog.Destroy();
    m_key.clear();
    m_ready = false;
}

TextureHandle EnvironmentLight::Atlas() const {
    return (m_dev && m_ready) ? m_dev->RenderTargetColor(m_atlas) : TextureHandle{};
}

void EnvironmentLight::TileRects(float* r, float atlas4[4]) const {
    for (int k = 0; k < kTiles; ++k) {
        int x, y, s;
        TileTexels(k, x, y, s);
        r[k * 4 + 0] = (float)x / (float)kAtlasWidth;
        // Texture v of the tile's first row: from the bottom where texture rows start at the bottom (OpenGL).
        r[k * 4 + 1] = m_originBottomLeft ? (float)(kAtlasHeight - y - s) / (float)kAtlasHeight : (float)y / (float)kAtlasHeight;
        r[k * 4 + 2] = (float)s / (float)kAtlasWidth;
        r[k * 4 + 3] = (float)s / (float)kAtlasHeight;
    }
    atlas4[0] = (float)kAtlasWidth;
    atlas4[1] = (float)kAtlasHeight;
    atlas4[2] = atlas4[3] = 0.0f;
}

void EnvironmentLight::Bind(PassProgram& prog, bool on, TextureHandle fallback) const {
    on = on && Atlas().Valid();
    float rects[kTiles * 4], atlas[4];
    TileRects(rects, atlas);
    prog.Uniform4("u_env", on ? 1.0f : 0.0f, (float)(kLevels - 1));
    prog.Uniform("u_envRect", rects, kTiles);
    prog.Uniform("u_envAtlas", atlas);
    SamplerDesc smp; smp.clamp = true; smp.linear = true;   // as lit binds it: bilinear, no mips
    prog.Texture("envMap", on ? Atlas() : fallback, smp);
}

bool EnvironmentLight::Update(const Scene& scene, const Vec3& ambSky, const Vec3& ambGround, SkyPass& sky,
                              const ScreenQuad& quad) {
    if (!m_dev || !m_prog.Valid() || !m_atlas.Valid() || !quad.Valid()) return false;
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
        q(rs.skyStarDensity), q(rs.skyStarBright), m_originBottomLeft ? 1.0f : 0.0f};
    if (m_ready && key == m_key) return true;

    const bool fromTop = !m_originBottomLeft;
    // View 0: the source map.
    ViewDesc v;
    v.target = m_src;
    v.width = v.height = kSourceSize;
    m_dev->SetView(0, v);
    if (!sky.DrawDirections(0, scene, zenith, horizon, ground, sunOn, clouds, fromTop, quad)) { m_error = "no sky directions program"; return m_ready; }
    RenderState st;
    st.depth = RenderState::Depth::Off;
    st.depthWrite = false;
    st.cull = RenderState::Cull::None;
    SamplerDesc smp;
    smp.clamp = true;
    smp.linear = true;
    const TextureHandle srcTex = m_dev->RenderTargetColor(m_src), smallTex = m_dev->RenderTargetColor(m_small);
    auto pass = [&](std::uint16_t view, float mode, float alpha, TextureHandle src, TextureHandle shrunk) {
        m_prog.Uniform4("u_envMode", mode, alpha, fromTop ? 1.0f : 0.0f, (float)kSourceSize);
        m_prog.Texture("envSource", src, smp);
        m_prog.Texture("envSmall", shrunk, smp);
        quad.Bind();
        m_prog.Submit(view, st);
    };
    // View 1: the small copy.
    v.target = m_small;
    v.width = v.height = kSmallSize;
    m_dev->SetView(1, v);
    pass(1, 6.0f, 0.0f, srcTex, m_dummy);
    // Views 2..10: the atlas's tiles.
    for (int k = 0; k < kTiles; ++k) {
        int x, y, s;
        TileTexels(k, x, y, s);
        ViewDesc t;
        t.target = m_atlas;
        t.x = x; t.y = y; t.width = s; t.height = s;
        const std::uint16_t view = (std::uint16_t)(2 + k);
        m_dev->SetView(view, t);
        if (k < kLevels) {
            const float rough = (float)k / (float)(kLevels - 1);
            const float alpha = rough * rough;
            pass(view, k == 0 ? 0.0f : (k == 1 ? 1.0f : 2.0f), alpha, srcTex, smallTex);
        } else if (k == 6) {
            pass(view, 3.0f, 0.0f, srcTex, smallTex);
        } else if (k == 7) {
            pass(view, 5.0f, 0.0f, srcTex, smallTex);
        } else {
            pass(view, 4.0f, 0.0f, srcTex, smallTex);
        }
    }
    m_dev->Frame();
    if (m_dev->Failed()) { m_error = "the device failed while baking the environment"; m_ready = false; return false; }
    m_key = key;
    m_ready = true;
    ++m_bakes;
    return true;
}

// ---- ProbeGridTexture ---------------------------------------------------------------------------------------------

void ProbeGridTexture::Destroy() {
    if (m_dev) m_dev->Destroy(m_tex);
    m_tex = TextureHandle{};
    m_hash = 0;
    m_dims[3] = 0.0f;
}

bool ProbeGridTexture::Update(Device& dev, const LightProbeGrid* grid) {
    if (m_dev && m_dev != &dev) Destroy();
    m_dev = &dev;
    if (!grid || !grid->enabled || !grid->Baked()) {
        if (m_tex.Valid()) Destroy();
        return false;
    }
    // The grid's identity: its size, place and every coefficient.
    const float head[7] = {(float)grid->nx, (float)grid->ny, (float)grid->nz, grid->origin.x, grid->origin.y, grid->origin.z, grid->spacing};
    std::uint64_t h = StringId::HashOf(std::string_view((const char*)head, sizeof head));
    h = (h << 1 | h >> 63) ^ StringId::HashOf(std::string_view((const char*)grid->sh.data(), grid->sh.size() * sizeof(float)));
    if (m_tex.Valid() && h == m_hash) return true;
    pbr::ProbeTexture pt;
    if (!pbr::PackProbeGrid(*grid, pt)) { Destroy(); return false; }
    dev.Destroy(m_tex);
    TextureDesc td;
    td.width = pt.width;
    td.height = pt.height;
    td.sampler.linear = true;
    td.sampler.clamp = true;
    m_tex = dev.CreateTexture(td, pt.rgba.data());
    if (!m_tex.Valid()) { m_hash = 0; m_dims[3] = 0.0f; return false; }
    m_hash = h;
    ++m_uploads;
    const float spacing = grid->spacing > 1e-4f ? grid->spacing : 1.0f;
    m_origin[0] = grid->origin.x; m_origin[1] = grid->origin.y; m_origin[2] = grid->origin.z; m_origin[3] = 1.0f / spacing;
    m_dims[0] = (float)grid->nx; m_dims[1] = (float)grid->ny; m_dims[2] = (float)grid->nz; m_dims[3] = 1.0f;
    m_texInfo[0] = pt.scale; m_texInfo[1] = (float)pt.width; m_texInfo[2] = (float)pt.height; m_texInfo[3] = 0.0f;
    return true;
}

void ProbeGridTexture::Uniforms(float origin4[4], float dims4[4], float tex4[4]) const {
    for (int i = 0; i < 4; ++i) {
        origin4[i] = m_origin[i];
        dims4[i] = m_tex.Valid() ? m_dims[i] : 0.0f;
        tex4[i] = m_texInfo[i];
    }
}

} // namespace okr
} // namespace okay
