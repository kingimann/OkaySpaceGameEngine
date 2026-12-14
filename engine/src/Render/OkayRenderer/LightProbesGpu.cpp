// ---------------------------------------------------------------------------------------------------------------------
// OkayRenderer: the lit program's data picture (LightDataTarget: the split-sum table, the light masks, the light probes)
// and the light probes drawn on the GPU (LightProbeGrid::realtime). docs/rendering/okay_renderer.md, "Light probes on the
// GPU". Device-only code: no graphics API here.
//
// A GPU probe: the scene seen from the probe's position is drawn into a 32 x 32 cube (CaptureCube, with the light probes'
// rules: lit without the probes themselves, without the filmic curve and the screen AO, so a probe holds one bounce as the
// CPU bake does; the sky scaled to the scene's ambient level as LightProbeBake.hpp scales it), then projected onto the
// first-order harmonics by envlight mode 9 straight into the probe's three texels of the data picture. The CPU bake
// (BakeLightProbes) sets the grid and is the starting value and the reference the test compares against. Probes are drawn
// again, LightProbeBudget() a frame, whenever the scene's objects, lights, sky or ambient change; none while it is still.
// Our own code (the projection is the definition of spherical-harmonic coefficients, as LightProbes.hpp).
// ---------------------------------------------------------------------------------------------------------------------
#include "okay/Render/OkayRenderer/SceneRenderer.hpp"
#include "okay/Render/OkayRenderer/Pbr.hpp"

#include "okay/Components/Light.hpp"
#include "okay/Components/MeshRenderer.hpp"
#include "okay/Core/Log.hpp"
#include "okay/Core/StringId.hpp"
#include "okay/Render/Atmosphere.hpp"
#include "okay/Render/LightProbeBake.hpp"
#include "okay/Render/Lighting.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/Transform.hpp"
#include "okay/Texture/Convert.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string_view>

namespace okay {
namespace okr {

namespace {
constexpr int kProbeCapture = 32;   // texels per face of a light probe's capture (envlight mode 9 loops over 32 x 32 x 6)

std::uint64_t HashBytes(std::uint64_t h, const void* p, std::size_t n) {
    return (h << 1 | h >> 63) ^ StringId::HashOf(std::string_view((const char*)p, n));
}

// What a light probe sees: every active object's place and look, the lights, the sky and the ambient. Changes here make
// the GPU probes draw again.
std::uint64_t SceneLightHash(const Scene& scene) {
    std::uint64_t h = 1;
    std::vector<float> buf;
    buf.reserve(64);
    for (const auto& goPtr : scene.Objects()) {
        const GameObject* go = goPtr.get();
        if (!go || !go->active) continue;
        buf.clear();
        const Mat4 m = go->transform->LocalToWorldMatrix();
        buf.insert(buf.end(), m.m, m.m + 16);
        for (const MeshRenderer* mr : go->GetComponents<MeshRenderer>()) {
            if (!mr || !mr->enabled) continue;
            const float v[10] = {mr->color.r, mr->color.g, mr->color.b, mr->color.a, mr->emissive.r, mr->emissive.g, mr->emissive.b,
                                 mr->metallic, mr->specular, (float)mr->DisplayMesh().vertices.size()};
            buf.insert(buf.end(), v, v + 10);
        }
        for (const Light* l : go->GetComponents<Light>()) {
            if (!l || !l->enabled) continue;
            const float v[8] = {(float)l->type, l->color.r, l->color.g, l->color.b, l->intensity, l->range, l->spotAngle, l->ambient};
            buf.insert(buf.end(), v, v + 8);
        }
        h = HashBytes(h, buf.data(), buf.size() * sizeof(float));
    }
    const auto& rs = scene.renderSettings;
    Vec3 top, hor, bot;
    EffectiveSkyColors(rs, top, hor, bot);
    const Vec3 amb = SceneLights::AmbientColor();
    const float sky[13] = {top.x, top.y, top.z, hor.x, hor.y, hor.z, bot.x, bot.y, bot.z, amb.x, amb.y, amb.z, rs.skybox ? 1.0f : 0.0f};
    return HashBytes(h, sky, sizeof sky);
}

// The CPU bake's sky scale (LightProbeBake.hpp LightProbeSkyScale): a fully open sky gives the scene's ambient level.
float ProbeSkyScale(const Scene& scene) {
    Vec3 top, hor, bot;
    EffectiveSkyColors(scene.renderSettings, top, hor, bot);
    return LightProbeSkyScale(top, hor, bot, SceneLights::AmbientColor());
}
} // namespace

bool SceneRenderer::UpdateLightData(const Scene& scene) {
    m_lightProbeBakesThisFrame = 0;
    CubePrefilter& pf = m_env.Prefilter();
    if (!m_envOk || !pf.Valid() || !(m_quad.Valid() || m_quad.Make(m_dev))) return false;
    const LightProbeGrid& g = scene.renderSettings.probes;
    const bool baked = g.enabled && g.Baked();
    const bool gpu = baked && g.realtime;
    const bool remade = m_lightData.Ensure(m_dev, baked ? g.nx : 0, baked ? g.ny : 0, baked ? g.nz : 0);
    if (!m_lightData.Valid()) return false;
    if (remade) m_gpuProbes = GpuProbeState{m_gpuProbes.dirty, 0, 0, 0, false, false, m_gpuProbes.bakedTotal, m_gpuProbes.capture};
    const RenderTargetHandle rt = m_lightData.Target();
    const int W = m_lightData.Width(), H = m_lightData.Height();
    std::uint16_t view = 0;
    std::vector<TextureHandle> temp;
    int x, y, w, h;
    // The split-sum table, once per target.
    if (!m_lightData.tableDrawn) {
        m_lightData.Region(0, x, y, w, h);
        pf.SubmitRect(view++, rt, W, H, x, y, w, h, 7.0f, TextureHandle{}, TextureHandle{}, 0.0f, m_quad);
        m_lightData.tableDrawn = true;
    }
    // The light masks, when the store changed.
    const std::size_t masks = LightCookies::Store().size();
    if (m_lightData.maskCount != masks) {
        if (masks > 0) {
            m_lightData.Region(1, x, y, w, h);
            pf.SubmitRect(view++, rt, W, H, x, y, w, h, 8.0f, MaskAtlas(), TextureHandle{}, 0.0f, m_quad);
        }
        m_lightData.maskCount = masks;
    }
    // The CPU bake (also the GPU probes' starting value), when it changed.
    if (baked) {
        const float head[7] = {(float)g.nx, (float)g.ny, (float)g.nz, g.origin.x, g.origin.y, g.origin.z, g.spacing};
        std::uint64_t key = HashBytes(1, head, sizeof head);
        key = HashBytes(key, g.sh.data(), g.sh.size() * sizeof(float));
        if (key != m_lightData.cpuProbeHash) {
            std::vector<float> pic;
            int pw = 0, ph = 0;
            pbr::ProbeGridPicture(g, pic, pw, ph);
            std::vector<std::uint16_t> half(pic.size());
            for (std::size_t i = 0; i < pic.size(); ++i) half[i] = tex::FloatToHalf(pic[i]);
            TextureDesc td;
            td.width = pw;
            td.height = ph;
            td.format = TextureFormat::RGBA16F;
            td.sampler.linear = false;
            td.sampler.clamp = true;
            TextureLevel lv;
            lv.data = half.data();
            lv.bytes = (std::uint32_t)(half.size() * sizeof(std::uint16_t));
            const TextureHandle t = m_dev.CreateTextureLevels(td, &lv, 1);
            if (t.Valid()) {
                m_lightData.Region(2, x, y, w, h);
                pf.SubmitRect(view++, rt, W, H, x, y, w, h, 8.0f, t, TextureHandle{}, 0.0f, m_quad);
                temp.push_back(t);
                m_lightData.cpuProbeHash = key;
                ++m_lightData.uploads;
                m_gpuProbes.started = true;
                m_gpuProbes.sceneHash = 0;   // a new starting value: the GPU probes look again
            } else {
                Log::Warning("[OkayRenderer] light probes: ", m_dev.LastError());
            }
        }
    } else {
        m_lightData.cpuProbeHash = 0;
    }
    if (view > 0) m_dev.Frame();
    for (TextureHandle t : temp) m_dev.Destroy(t);

    // The GPU probes: all of them again when the scene changed, LightProbeBudget() a frame.
    if (gpu && m_gpuProbes.started) {
        const std::size_t count = (std::size_t)g.nx * g.ny * g.nz;
        if (m_gpuProbes.dirty.size() != count) m_gpuProbes.dirty.assign(count, 1);
        const std::uint64_t sh = SceneLightHash(scene);
        if (sh != m_gpuProbes.sceneHash) {
            m_gpuProbes.sceneHash = sh;
            std::fill(m_gpuProbes.dirty.begin(), m_gpuProbes.dirty.end(), 1);
        }
        if (!m_gpuProbes.capture.Valid()) m_gpuProbes.capture = m_dev.CreateCubeTarget(kProbeCapture, TextureFormat::RGBA16F, 1);
        const float skyScale = ProbeSkyScale(scene);
        int budget = std::max(0, LightProbeBudget());
        const std::size_t start = m_gpuProbes.next;
        for (std::size_t n = 0; n < count && budget > 0 && m_gpuProbes.capture.Valid(); ++n) {
            const std::size_t i = (start + n) % count;
            if (!m_gpuProbes.dirty[i]) continue;
            const int px = (int)(i % (std::size_t)g.nx), py = (int)((i / (std::size_t)g.nx) % (std::size_t)g.ny),
                      pz = (int)(i / ((std::size_t)g.nx * g.ny));
            const Vec3 pos = g.origin + Vec3{(float)px, (float)py, (float)pz} * g.spacing;
            if (!CaptureCube(scene, pos, kProbeCapture, m_gpuProbes.capture, true, skyScale)) {
                // The CPU bake stays in place (said once): the probes still light the scene, only not kept up to date.
                static bool said = false;
                if (!said) { said = true; Log::Info("[OkayRenderer] light probes: drawn on the CPU only here (", m_dev.LastError(), ")"); }
                break;
            }
            for (int c = 0; c < 3; ++c) {   // the probe's three texels: one per colour channel
                int tx, ty;
                m_lightData.ProbeTexel(c * g.nx + px, pz * g.ny + py, tx, ty);
                pf.SubmitRect((std::uint16_t)c, rt, W, H, tx, ty, 1, 1, 9.0f, TextureHandle{}, m_gpuProbes.capture, (float)c, m_quad);
            }
            m_dev.Frame();
            m_gpuProbes.dirty[i] = 0;
            m_gpuProbes.next = (i + 1) % count;
            ++m_gpuProbes.bakedTotal;
            ++m_lightProbeBakesThisFrame;
            --budget;
        }
    }
    return baked && m_gpuProbes.started;
}

} // namespace okr
} // namespace okay
