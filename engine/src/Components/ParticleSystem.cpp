// Particle System: the parts that need other components (terrain collision). Written for this engine from the
// height-field sampling Terrain already offers; the response is the usual split of the velocity into the part
// along the surface normal and the part along the ground.
#include "okay/Components/ParticleSystem.hpp"
#include "okay/Components/Terrain.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/Scene.hpp"

#include <algorithm>
#include <cmath>

namespace okay {

void ParticleSystem::GatherGround() {
    m_ground.clear();
    Scene* sc = gameObject ? gameObject->scene() : nullptr;
    if (!sc) return;
    for (Terrain* t : sc->FindObjectsOfType<Terrain>()) {
        if (!t || !t->gameObject || !t->gameObject->ActiveInHierarchy() || !t->transform) continue;
        if (t->heights.empty() || !(t->size > 0.0f)) continue;
        ParticleGround g;
        g.terrain = t;
        g.toWorld = t->transform->LocalToWorldMatrix();
        g.toLocal = g.toWorld.Inverse();
        g.half = t->size * 0.5f;
        m_ground.push_back(g);
    }
}

bool ParticleSystem::GroundHit(const Vec3& pos, Vec3& surface, Vec3& normal) const {
    bool hit = false;
    float bestY = 0.0f;
    for (const ParticleGround& g : m_ground) {
        const Vec3 l = g.toLocal.MultiplyPoint(pos);
        if (!(std::fabs(l.x) <= g.half) || !(std::fabs(l.z) <= g.half)) continue;   // off the terrain (or NaN)
        const float h = g.terrain->SampleHeight(l.x, l.z);
        if (!(l.y < h)) continue;                                                     // above the ground
        const Vec3 w = g.toWorld.MultiplyPoint({l.x, h, l.z});
        if (hit && w.y <= bestY) continue;                                            // a higher terrain wins
        // A normal goes to world space by the transpose of the world-to-local matrix (right under any scale).
        const Vec3 ln = g.terrain->NormalAt(l.x, l.z);
        const Mat4& M = g.toLocal;
        const Vec3 n{M.at(0, 0) * ln.x + M.at(0, 1) * ln.y + M.at(0, 2) * ln.z,
                     M.at(1, 0) * ln.x + M.at(1, 1) * ln.y + M.at(1, 2) * ln.z,
                     M.at(2, 0) * ln.x + M.at(2, 1) * ln.y + M.at(2, 2) * ln.z};
        const float m = n.Magnitude();
        normal = m > 1e-6f ? n * (1.0f / m) : Vec3{0.0f, 1.0f, 0.0f};
        surface = w;
        bestY = w.y;
        hit = true;
    }
    return hit;
}

bool ParticleSystem::SeenReady() const {
    const ParticleSeenDepth& d = ParticleSeenDepth::Current();
    const Scene* sc = gameObject ? gameObject->scene() : nullptr;
    return sc && d.scene == (const void*)sc && d.width > 1 && d.height > 1 && d.distance.size() == (std::size_t)d.width * d.height;
}

bool ParticleSystem::SeenHit(const Vec3& pos, Vec3& surface, Vec3& normal) const {
    // Round 16: the particle's place in the picture the camera drew last (its texel's centre), the surface's distance there
    // against the particle's; a surface's point from a texel by the inverse view-projection (its ray) and its distance.
    const ParticleSeenDepth& D = ParticleSeenDepth::Current();
    const Vec4 c = D.viewProj * Vec4{pos, 1.0f};
    if (!(c.w > 1e-4f)) return false;   // behind the camera (or NaN)
    const float nx = c.x / c.w, ny = c.y / c.w;
    if (!(std::fabs(nx) < 1.0f) || !(std::fabs(ny) < 1.0f)) return false;   // off the picture
    const int W = D.width, H = D.height;
    const int ix = std::min(W - 1, std::max(0, (int)((nx * 0.5f + 0.5f) * (float)W)));
    const int iy = std::min(H - 1, std::max(0, (int)((ny * 0.5f + 0.5f) * (float)H)));
    const float sd = D.distance[(std::size_t)iy * W + ix];
    if (!(sd > 0.0f)) return false;   // nothing drawn there
    const Vec3 toP = pos - D.eye;
    const float pd = toP.Magnitude();
    if (!(pd > sd) || pd > sd * 1.25f + 0.3f) return false;   // in front of the surface, or far behind it (another place)
    const Vec3 dir = toP * (1.0f / pd);
    surface = D.eye + dir * std::max(sd - 0.01f, 0.0f);
    // The surface's point at texel (x, y): its ray through the texel's centre, at its distance.
    auto at = [&](int x, int y, Vec3& out) {
        if (x < 0 || y < 0 || x >= W || y >= H) return false;
        const float d = D.distance[(std::size_t)y * W + x];
        if (!(d > 0.0f)) return false;
        const float cx = ((float)x + 0.5f) / (float)W * 2.0f - 1.0f, cy = ((float)y + 0.5f) / (float)H * 2.0f - 1.0f;
        const Vec4 f = D.invViewProj * Vec4{cx, cy, 1.0f, 1.0f};
        if (!(std::fabs(f.w) > 1e-8f)) return false;
        const Vec3 r = (Vec3{f.x, f.y, f.z} * (1.0f / f.w) - D.eye).Normalized();
        out = D.eye + r * d;
        return true;
    };
    // The normal from the neighbours across (the nearer side's difference where a neighbour is missing or far off).
    Vec3 p0, px0, px1, py0, py1;
    const bool have = at(ix, iy, p0);
    const bool hx0 = have && at(ix - 1, iy, px0) && std::fabs((px0 - p0).Magnitude()) < sd * 0.2f;
    const bool hx1 = have && at(ix + 1, iy, px1) && std::fabs((px1 - p0).Magnitude()) < sd * 0.2f;
    const bool hy0 = have && at(ix, iy - 1, py0) && std::fabs((py0 - p0).Magnitude()) < sd * 0.2f;
    const bool hy1 = have && at(ix, iy + 1, py1) && std::fabs((py1 - p0).Magnitude()) < sd * 0.2f;
    normal = dir * -1.0f;   // without neighbours: back toward the camera
    if ((hx0 || hx1) && (hy0 || hy1)) {
        const Vec3 ex = (hx1 ? px1 : p0) - (hx0 ? px0 : p0);
        const Vec3 ey = (hy1 ? py1 : p0) - (hy0 ? py0 : p0);
        Vec3 n = Vec3::Cross(ex, ey);
        const float m = n.Magnitude();
        if (m > 1e-8f) {
            n = n * (1.0f / m);
            if (Vec3::Dot(n, dir) > 0.0f) n = n * -1.0f;   // facing the camera
            normal = n;
        }
    }
    return true;
}

} // namespace okay
