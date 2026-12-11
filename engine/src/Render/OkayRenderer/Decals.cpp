// ---------------------------------------------------------------------------------------------------------------------
// OkayRenderer's projected decals (Decal component; docs/rendering/okay_renderer.md, "Decals"), and the picture tiles they
// share with the material maps. SceneRenderer's part: each frame the decals the camera can see are ranked (how large they
// look: their box's radius over their distance, as ShadowSetup.hpp ranks lights by their reach seen from the eye). The
// DecalBudget() most important go to the lit program as uniforms; with the light clusters (lit CLUSTERED) every one up to
// kMaxClusterDecals also goes into the lights buffer, 8 records each, and cluster.okayshader sorts them into the clusters
// with the lights. Their pictures, and the clear coat / sheen / anisotropy maps of the visible materials, are copied once
// into 128 x 128 tiles of the lit program's data picture (LightDataTarget), so they cost no sampler of their own.
// Device-only code: no graphics API here. Our own code.
// ---------------------------------------------------------------------------------------------------------------------
#include "okay/Render/OkayRenderer/SceneRenderer.hpp"

#include "okay/Components/Decal.hpp"
#include "okay/Components/MeshRenderer.hpp"
#include "okay/Components/Terrain.hpp"
#include "okay/Render/Culling.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/Transform.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace okay {
namespace okr {

int SceneRenderer::PictureTile(const std::string& name) {
    if (name.empty()) return -1;
    const std::vector<std::string>& tiles = m_lightData.decalTiles;
    for (std::size_t t = 0; t < tiles.size() && t < m_decalTileUse.size(); ++t)
        if (tiles[t] == name) { m_decalTileUse[t] = m_frame; return (int)t; }
    return -1;
}

void SceneRenderer::UpdateDecals(const Scene& scene, const Mat4& vp, const Vec3& eye) {
    m_decals = FrameDecals{};
    m_decalRecords.clear();
    if (!m_lightData.Valid() || !m_env.Prefilter().Valid() || !(m_quad.Valid() || m_quad.Make(m_dev))) return;
    struct Cand { const Decal* d; const GameObject* go; float importance; Vec3 centre; float radius; };
    std::vector<Cand> cands;
    std::vector<const std::string*> mapNames;   // the visible materials' maps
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
            cands.push_back({d, go, r / std::max((c - eye).Magnitude(), 0.1f), c, r});
        }
        if (const MeshRenderer* mr = go->GetComponent<MeshRenderer>())
            if (mr->enabled)
                for (const std::string* m : {&mr->clearCoatMap, &mr->clearCoatRoughnessMap, &mr->sheenColorMap, &mr->sheenRoughnessMap, &mr->anisotropyMap,
                                             &mr->heightMap})   // (round 11: the height picture of parallax occlusion mapping)
                    if (!m->empty()) mapNames.push_back(m);
        if (const Terrain* tr = go->GetComponent<Terrain>())   // round 14: the painted layers' normal pictures
            for (const TerrainLayer& l : tr->layers)
                if (!l.normalMap.empty()) mapNames.push_back(&l.normalMap);
    }
    std::stable_sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.importance > b.importance; });
    const bool toClusters = m_clusterOn && ClusteredLighting();
    // DecalBudget() 0 (DisplaySettings' "Decals" off): none, with the clusters too.
    const std::size_t keep = DecalBudget() <= 0 ? 0 : toClusters ? (std::size_t)kMaxClusterDecals
                                                                : (std::size_t)std::max(0, std::min(DecalBudget(), FrameDecals::kMax));
    if (cands.size() > keep) cands.resize(keep);

    // The pictures: a tile each (kept while the data picture lives), copied in when first used; a full set of tiles
    // gives its least recently used ones away (a decal whose picture has no tile draws its plain tint, a map none).
    std::vector<std::string>& tiles = m_lightData.decalTiles;
    const int tileCount = LightDataTarget::kDecalCols * LightDataTarget::kDecalRowsOfTiles;
    if ((int)tiles.size() != tileCount) { tiles.assign((std::size_t)tileCount, std::string()); m_decalTileUse.assign((std::size_t)tileCount, 0); }
    if ((int)m_decalTileUse.size() != tileCount) m_decalTileUse.assign((std::size_t)tileCount, 0);
    std::uint16_t view0 = 0;
    auto tileFor = [&](const std::string& name) -> int {
        if (name.empty()) return -1;
        const int have = PictureTile(name);
        if (have >= 0) return have;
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
    for (const std::string* m : mapNames) tileFor(*m);   // the materials look theirs up while drawing (PictureTile)

    float rec[32];
    for (std::size_t k = 0; k < cands.size(); ++k) {
        const Cand& c = cands[k];
        const Decal* d = c.d;
        const Mat4 W = c.go->transform->LocalToWorldMatrix();
        // World -> the box: x, y over the picture -0.5..0.5, z along the projection 0..1. Its rows are the picture's
        // right and up and the projection's way, each over the box's size (lit reads the axes from them).
        Mat4 S;
        S.m[0] = 1.0f / std::max(d->size.x, 0.001f);
        S.m[5] = 1.0f / std::max(d->size.y, 0.001f);
        S.m[10] = 1.0f / std::max(d->size.z, 0.001f);
        const Mat4 toBox = S * W.Inverse();
        const int ct = tileFor(d->texture), nt = tileFor(d->normalMap);
        // No colour picture but a normal picture: a bump-only decal, the surface keeps its colour (-2).
        const float tex[4] = {d->texture.empty() && !d->normalMap.empty() ? -2.0f : (float)ct, (float)nt,
                              d->roughness >= 0.0f ? std::min(d->roughness, 1.0f) : -1.0f, std::max(0.0f, d->normalStrength)};
        const float tint[4] = {d->tint.r, d->tint.g, d->tint.b, std::min(1.0f, std::max(0.0f, d->tint.a))};
        const float maxA = std::min(89.9f, std::max(0.0f, d->maxAngle)), fullA = std::max(0.0f, maxA - std::max(0.0f, d->angleFade));
        const float cosMax = std::cos(maxA * 0.0174532925f);
        const float fade[4] = {cosMax, std::max(cosMax + 1e-4f, std::cos(fullA * 0.0174532925f)), std::max(0.0f, d->fadeDistance), 0.0f};
        if (k < (std::size_t)FrameDecals::kMax && (int)k < DecalBudget()) {
            const int u = m_decals.count++;
            std::memcpy(&m_decals.toBox[u * 16], toBox.m, sizeof(float) * 16);
            std::memcpy(&m_decals.tex[u * 4], tex, sizeof tex);
            std::memcpy(&m_decals.tint[u * 4], tint, sizeof tint);
            std::memcpy(&m_decals.fade[u * 4], fade, sizeof fade);
        }
        if (toClusters) {   // record 0 the box's bounding sphere, 1..4 the box's columns, 5 tex, 6 tint, 7 fade
            rec[0] = c.centre.x; rec[1] = c.centre.y; rec[2] = c.centre.z; rec[3] = c.radius;
            std::memcpy(&rec[4], toBox.m, sizeof(float) * 16);
            std::memcpy(&rec[20], tex, sizeof tex);
            std::memcpy(&rec[24], tint, sizeof tint);
            std::memcpy(&rec[28], fade, sizeof fade);
            m_decalRecords.insert(m_decalRecords.end(), rec, rec + 32);
        }
    }
    if (view0 > 0) m_dev.Frame();   // the pictures copied in before this frame uses them
}

} // namespace okr
} // namespace okay
