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
    if (irradiance && (dstSize >> (kSpecLevels + 1)) >= 1) {
        pass(dst, kSpecLevels, std::max(1, dstSize >> kSpecLevels), 3.0f, 0.0f);            // irradiance
        pass(dst, kSpecLevels + 1, std::max(1, dstSize >> (kSpecLevels + 1)), 4.0f, 0.0f);  // mean
    }
    return view;
}

void CubePrefilter::SubmitPicture(TextureHandle picture, const float vpAtOrigin[16], bool displayColours, TextureHandle background, TextureHandle dst,
                                  int face, int size, std::uint16_t view, const ScreenQuad& quad,
                                  std::vector<RenderTargetHandle>& temp) {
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
    m_prog.Uniform4("u_envFace", (float)face);
    m_prog.Uniform("u_envVP", vpAtOrigin);
    m_prog.Texture("envSource", background, smp);   // where the picture is empty (never the cube being drawn)
    m_prog.Texture("envSmall", m_small, smp);
    m_prog.Texture("envPicture", picture, smp);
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
        q(rs.skyStarDensity), q(rs.skyStarBright)};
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
    if (!drew) { m_error = "the sky could not be drawn into the cube: " + m_dev->LastError(); return m_ready; }
    if (m_dev->Failed()) { m_error = "the device failed while baking the environment"; m_ready = false; return false; }
    m_key = key;
    m_ready = true;
    ++m_bakes;
    return true;
}

// ---- LightDataTexture ---------------------------------------------------------------------------------------------

void LightDataTexture::Destroy() {
    if (m_dev) m_dev->Destroy(m_tex);
    m_tex = TextureHandle{};
    m_hash = 0;
    m_probes = false;
}

bool LightDataTexture::Update(Device& dev, const LightProbeGrid* grid) {
    if (m_dev && m_dev != &dev) Destroy();
    m_dev = &dev;
    const bool want = grid && grid->enabled && grid->Baked();
    // The picture's identity: no grid (1), or the grid's size, place and every coefficient.
    std::uint64_t h = 1;
    if (want) {
        const float head[7] = {(float)grid->nx, (float)grid->ny, (float)grid->nz, grid->origin.x, grid->origin.y, grid->origin.z, grid->spacing};
        h = StringId::HashOf(std::string_view((const char*)head, sizeof head));
        h = (h << 1 | h >> 63) ^ StringId::HashOf(std::string_view((const char*)grid->sh.data(), grid->sh.size() * sizeof(float)));
    }
    if (m_tex.Valid() && h == m_hash) return m_probes;
    pbr::LightData ld;
    pbr::PackLightData(want ? grid : nullptr, ld);
    dev.Destroy(m_tex);
    TextureDesc td;
    td.width = ld.width;
    td.height = ld.height;
    td.sampler.linear = true;
    td.sampler.clamp = true;
    m_tex = dev.CreateTexture(td, ld.rgba.data());
    if (!m_tex.Valid()) { m_hash = 0; m_probes = false; return false; }
    m_hash = h;
    m_probes = ld.probes;
    ++m_uploads;
    if (ld.probes) {
        const float spacing = grid->spacing > 1e-4f ? grid->spacing : 1.0f;
        m_origin[0] = grid->origin.x; m_origin[1] = grid->origin.y; m_origin[2] = grid->origin.z; m_origin[3] = 1.0f / spacing;
        m_dims[0] = (float)grid->nx; m_dims[1] = (float)grid->ny; m_dims[2] = (float)grid->nz; m_dims[3] = 1.0f;
    } else {
        m_dims[3] = 0.0f;
    }
    m_data[0] = (float)ld.width; m_data[1] = (float)ld.height; m_data[2] = ld.probeScale; m_data[3] = 0.0f;
    return m_probes;
}

void LightDataTexture::Uniforms(float origin4[4], float dims4[4], float data4[4]) const {
    for (int i = 0; i < 4; ++i) {
        origin4[i] = m_origin[i];
        dims4[i] = m_probes ? m_dims[i] : 0.0f;
        data4[i] = m_data[i];
    }
}

} // namespace okr
} // namespace okay
