// ---------------------------------------------------------------------------------------------------------------------
// OkayRenderer's projected decals (Decal component; docs/rendering/okay_renderer.md, "Decals"). SceneRenderer's part:
// each frame the decals the camera can see are ranked (how large they look: their box's radius over their distance, as
// ShadowSetup.hpp ranks lights by their reach seen from the eye) and the DecalBudget() most important are handed to the lit
// program as uniforms; their pictures are copied once into 128 x 128 tiles of the lit program's data picture
// (LightDataTarget), so decals cost no sampler of their own. The lit program projects them (lit.okayshader "decals").
// Device-only code: no graphics API here. Our own code.
// ---------------------------------------------------------------------------------------------------------------------
#include "okay/Render/OkayRenderer/SceneRenderer.hpp"

#include "okay/Components/Decal.hpp"
#include "okay/Render/Culling.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/Transform.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace okay {
namespace okr {

void SceneRenderer::UpdateDecals(const Scene& scene, const Mat4& vp, const Vec3& eye) {
    m_decals = FrameDecals{};
    if (!m_lightData.Valid() || !m_env.Prefilter().Valid() || !(m_quad.Valid() || m_quad.Make(m_dev))) return;
    struct Cand { const Decal* d; const GameObject* go; float importance; };
    std::vector<Cand> cands;
    const Frustum view = Frustum::FromVP(vp);
    for (const auto& goPtr : scene.Objects()) {
        const GameObject* go = goPtr.get();
        if (!go || !go->active || !go->transform) continue;
        for (const Decal* d : go->GetComponents<Decal>()) {
            if (!d || !d->enabled || d->tint.a <= 0.0f) continue;
            const Mat4 W = go->transform->LocalToWorldMatrix();
            const Vec3 c = W.MultiplyPoint(Vec3{0.0f, 0.0f, d->size.z * 0.5f});
            const Vec3 corner = W.MultiplyVector(Vec3{d->size.x * 0.5f, d->size.y * 0.5f, d->size.z * 0.5f});
            const float r = std::max(corner.Magnitude(), 0.001f);
            if (!view.SphereVisible(c, r)) continue;
            cands.push_back({d, go, r / std::max((c - eye).Magnitude(), 0.1f)});
        }
    }
    std::stable_sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.importance > b.importance; });
    const std::size_t keep = (std::size_t)std::max(0, std::min(DecalBudget(), FrameDecals::kMax));
    if (cands.size() > keep) cands.resize(keep);

    // The pictures: a tile each (kept while the data picture lives), copied in when first used; a full set of tiles
    // gives its least recently used ones away (a decal whose picture has no tile draws its plain tint).
    std::vector<std::string>& tiles = m_lightData.decalTiles;
    const int tileCount = LightDataTarget::kDecalCols * LightDataTarget::kDecalRowsOfTiles;
    if ((int)tiles.size() != tileCount) { tiles.assign((std::size_t)tileCount, std::string()); m_decalTileUse.assign((std::size_t)tileCount, 0); }
    if ((int)m_decalTileUse.size() != tileCount) m_decalTileUse.assign((std::size_t)tileCount, 0);
    std::uint16_t view0 = 0;
    auto tileFor = [&](const std::string& name) -> int {
        if (name.empty()) return -1;
        for (int t = 0; t < tileCount; ++t) if (tiles[(std::size_t)t] == name) { m_decalTileUse[(std::size_t)t] = m_frame; return t; }
        const TextureHandle src = TextureFor(name);
        if (!src.Valid()) return -1;
        int slot = 0;
        for (int t = 1; t < tileCount; ++t) if (m_decalTileUse[(std::size_t)t] < m_decalTileUse[(std::size_t)slot]) slot = t;
        if (m_decalTileUse[(std::size_t)slot] == m_frame) return -1;   // every tile is used this frame
        int x, y;
        m_lightData.DecalTileView(slot, x, y);
        m_env.Prefilter().SubmitRect(view0++, m_lightData.Target(), m_lightData.Width(), m_lightData.Height(), x, y,
                                     LightDataTarget::kDecalTile, LightDataTarget::kDecalTile, 8.0f, src, TextureHandle{}, 0.0f, m_quad);
        tiles[(std::size_t)slot] = name;
        m_decalTileUse[(std::size_t)slot] = m_frame;
        return slot;
    };
    for (const Cand& c : cands) {
        const int k = m_decals.count;
        const Decal* d = c.d;
        const Mat4 W = c.go->transform->LocalToWorldMatrix();
        // World -> the box: x, y over the picture -0.5..0.5, z along the projection 0..1.
        Mat4 S;
        S.m[0] = 1.0f / std::max(d->size.x, 0.001f);
        S.m[5] = 1.0f / std::max(d->size.y, 0.001f);
        S.m[10] = 1.0f / std::max(d->size.z, 0.001f);
        const Mat4 toBox = S * W.Inverse();
        std::memcpy(&m_decals.toBox[k * 16], toBox.m, sizeof(float) * 16);
        const int ct = tileFor(d->texture), nt = tileFor(d->normalMap);
        // No colour picture but a normal picture: a bump-only decal, the surface keeps its colour (-2).
        m_decals.tex[k * 4 + 0] = d->texture.empty() && !d->normalMap.empty() ? -2.0f : (float)ct;
        m_decals.tex[k * 4 + 1] = (float)nt;
        m_decals.tex[k * 4 + 2] = d->roughness >= 0.0f ? std::min(d->roughness, 1.0f) : -1.0f;
        m_decals.tex[k * 4 + 3] = std::max(0.0f, d->normalStrength);
        m_decals.tint[k * 4 + 0] = d->tint.r; m_decals.tint[k * 4 + 1] = d->tint.g; m_decals.tint[k * 4 + 2] = d->tint.b;
        m_decals.tint[k * 4 + 3] = std::min(1.0f, std::max(0.0f, d->tint.a));
        const float maxA = std::min(89.9f, std::max(0.0f, d->maxAngle)), fullA = std::max(0.0f, maxA - std::max(0.0f, d->angleFade));
        m_decals.fade[k * 4 + 0] = std::cos(maxA * 0.0174532925f);
        m_decals.fade[k * 4 + 1] = std::max(m_decals.fade[k * 4 + 0] + 1e-4f, std::cos(fullA * 0.0174532925f));
        m_decals.fade[k * 4 + 2] = std::max(0.0f, d->fadeDistance);
        const Vec3 right = W.MultiplyVector(Vec3{1, 0, 0}).Normalized(), up = W.MultiplyVector(Vec3{0, 1, 0}).Normalized(),
                   fwd = W.MultiplyVector(Vec3{0, 0, 1}).Normalized();
        const Vec3* axes[3] = {&fwd, &right, &up};
        float* outs[3] = {&m_decals.fwd[k * 4], &m_decals.right[k * 4], &m_decals.up[k * 4]};
        for (int a = 0; a < 3; ++a) { outs[a][0] = axes[a]->x; outs[a][1] = axes[a]->y; outs[a][2] = axes[a]->z; outs[a][3] = 0.0f; }
        ++m_decals.count;
    }
    if (view0 > 0) m_dev.Frame();   // the pictures copied in before this frame uses them
}

} // namespace okr
} // namespace okay
