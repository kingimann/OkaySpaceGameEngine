// ---------------------------------------------------------------------------------------------------------------------
// OkayRenderer's reflection probes (ReflectionProbe component; docs/rendering/okay_renderer.md, "Reflection probes").
// SceneRenderer's part: per probe a cube drawn from the probe's position (the scene through SceneRenderer::Draw, once per
// face, each picture laid into its face by envlight.okayshader's picture pass), then prefiltered by roughness like the sky's
// environment (CubePrefilter). Device-only code: no graphics API here. Our own code, written from the idea of
// parallax-corrected local cubemaps (Lagarde and Zanuttini, SIGGRAPH 2012); the reading side is lit.okayshader.
// ---------------------------------------------------------------------------------------------------------------------
#include "okay/Render/OkayRenderer/SceneRenderer.hpp"

#include "okay/Components/ReflectionProbe.hpp"
#include "okay/Core/Log.hpp"
#include "okay/Optimize/MipBudget.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/Transform.hpp"

#include <algorithm>
#include <cmath>

namespace okay {
namespace okr {

namespace {
// The capture cameras: one per cube face, looking along the face's centre direction (Pbr.hpp CubeDirection(f, 0.5, 0.5))
// with any up that is not along it. The picture pass projects each texel's direction itself, so the cameras need not match
// the faces' own s / t axes; their field of view is a little over 90 degrees so every texel lands inside the picture.
const Vec3 kFaceDir[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
const Vec3 kFaceUp[6] = {{0, 1, 0}, {0, 1, 0}, {0, 0, 1}, {0, 0, 1}, {0, 1, 0}, {0, 1, 0}};
constexpr float kCaptureFov = 95.0f;
// After every view a Draw uses: the cascades 0..3, the local tiles 4..67 (up to 8 x 8 with the light clusters), the colour
// pass 68, the linear depth 69 and the passes from 70 (at most 22 post passes); before the occluder, present and read-back
// views at the end (CheckCaps asks for 128). bgfx runs views in order, so a copy in an earlier view would read the face
// before its colour pass drew it.
constexpr std::uint16_t kProbeCopyView = 120;
constexpr int kMaxBakesPerFrame = 4;
}

void SceneRenderer::UpdateReflectionProbes(const Scene& scene) {
    m_frameProbes.clear();
    m_probeBakesThisFrame = 0;
    const bool can = m_envOk && m_env.Prefilter().Valid() && (m_quad.Valid() || m_quad.Make(m_dev)) &&
                     ((m_dev.GetCaps().cubeTargetFormats >> (unsigned)TextureFormat::RGBA16F) & 1u) != 0;
    for (const auto& goPtr : scene.Objects()) {
        const GameObject* go = goPtr.get();
        if (!go || !go->active) continue;
        for (const ReflectionProbe* rp : go->GetComponents<ReflectionProbe>()) {
            if (!rp || !rp->enabled) continue;
            ProbeCube& pc = m_reflProbes[rp];
            const Vec3 pos = go->transform->Position();
            const Vec3 half{std::fabs(rp->size.x) * 0.5f, std::fabs(rp->size.y) * 0.5f, std::fabs(rp->size.z) * 0.5f};
            const int size = rp->FaceSize();
            const bool moved = (pos - pc.centre).Magnitude() > 1e-4f || (half - pc.half).Magnitude() > 1e-4f;
            const bool dirty = !pc.baked || pc.size != size || moved || pc.bakeVersion != rp->bakeVersion;
            pc.centre = pos;
            pc.half = half;
            pc.blend = std::max(0.0f, rp->blendDistance);
            pc.intensity = std::max(0.0f, rp->intensity);
            pc.boxProjection = rp->boxProjection;
            pc.lastUse = m_frame;
            if (dirty && can && (int)m_probeBakesThisFrame < kMaxBakesPerFrame) {
                pc.bakeVersion = rp->bakeVersion;
                if (BakeReflectionProbe(scene, pc, size)) ++m_probeBakesThisFrame;
            }
            if (pc.baked && pc.cube.Valid()) m_frameProbes.push_back(&pc);
        }
    }
    // Forget probes not seen for a while (deleted components).
    for (auto it = m_reflProbes.begin(); it != m_reflProbes.end();) {
        if (m_frame - it->second.lastUse > 120u) { m_dev.Destroy(it->second.cube); it = m_reflProbes.erase(it); }
        else ++it;
    }
    std::sort(m_frameProbes.begin(), m_frameProbes.end(), [](const ProbeCube* a, const ProbeCube* b) {
        return a->half.x * a->half.y * a->half.z < b->half.x * b->half.y * b->half.z;
    });
}

bool SceneRenderer::CaptureCube(const Scene& scene, const Vec3& pos, int size, TextureHandle cube, bool lightProbe, float skyScale) {
    std::vector<RenderTargetHandle> temp;
    const float farPlane = 1000.0f;
    const Mat4 proj = Mat4::Perspective(kCaptureFov, 1.0f, 0.05f, farPlane);
    const float clear[4] = {0, 0, 0, 0};
    bool ok = true;
    const bool wasBaking = m_bakingProbe, wasLight = m_bakingLightProbe;
    m_bakingProbe = true;
    m_bakingLightProbe = lightProbe;
    for (int f = 0; f < 6 && ok; ++f) {
        const Mat4 vp = proj * Mat4::LookAt(pos, pos + kFaceDir[f], kFaceUp[f]);
        RenderTargetHandle picture;
        ok = Draw(scene, vp, pos, size, size, clear, nullptr, 1, picture);
        if (!ok) break;
        const Mat4 vpOrigin = proj * Mat4::LookAt(Vec3{0, 0, 0}, kFaceDir[f], kFaceUp[f]);
        const TextureHandle background = m_env.Ready() ? m_env.Cube() : m_env.BlackCube();
        m_env.Prefilter().SubmitPicture(m_dev.RenderTargetColor(picture), vpOrigin.m, !lightProbe, background, cube, f, size,
                                        kProbeCopyView, m_quad, temp, lightProbe ? skyScale : 1.0f);
        m_dev.Frame();
    }
    m_bakingProbe = wasBaking;
    m_bakingLightProbe = wasLight;
    for (RenderTargetHandle t : temp) m_dev.Destroy(t);
    return ok && !m_dev.Failed();
}

bool SceneRenderer::BakeReflectionProbe(const Scene& scene, ProbeCube& pc, int size) {
    // The probe's cube, with its whole chain (the levels the prefilter fills), and a one-level cube for the six pictures.
    if (!pc.cube.Valid() || pc.size != size) {
        m_dev.Destroy(pc.cube);
        pc.cube = m_dev.CreateCubeTarget(size, TextureFormat::RGBA16F, optimize::FullMipCount(size, size));
        pc.size = size;
        pc.baked = false;
    }
    const TextureHandle capture = m_dev.CreateCubeTarget(size, TextureFormat::RGBA16F, 1);
    if (!pc.cube.Valid() || !capture.Valid()) {
        Log::Warning("[OkayRenderer] reflection probe: ", m_dev.LastError());
        m_dev.Destroy(capture);
        return false;
    }
    std::vector<RenderTargetHandle> temp;
    const bool ok = CaptureCube(scene, pc.centre, size, capture, false, 1.0f);
    if (ok) {   // the prefiltered levels, and the irradiance for the diffuse light inside the box (size 64 and up)
        m_env.Prefilter().Submit(capture, pc.cube, size, true, 0, m_quad, temp);
        m_dev.Frame();
    }
    for (RenderTargetHandle t : temp) m_dev.Destroy(t);
    m_dev.Destroy(capture);
    if (!ok || m_dev.Failed()) { Log::Warning("[OkayRenderer] reflection probe: the scene could not be drawn into it: ", m_error); return false; }
    pc.baked = true;
    return true;
}

int SceneRenderer::ProbesAt(const Vec3& p, const ProbeCube* out[2]) const {
    int n = 0;
    for (const ProbeCube* pc : m_frameProbes) {
        const Vec3 d = p - pc->centre;
        if (std::fabs(d.x) <= pc->half.x && std::fabs(d.y) <= pc->half.y && std::fabs(d.z) <= pc->half.z) {
            out[n++] = pc;
            if (n == 2) break;
        }
    }
    return n;
}

} // namespace okr
} // namespace okay
