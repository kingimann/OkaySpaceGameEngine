// World Building, the land (okay/Scene/WorldBuild.hpp): make a terrain and shape the whole of it, make water, find the
// land's height for building on, lay a road or path along points on the ground, and find the scene's roads. Each part
// calls the engine's own Terrain, Water, Spline and SplineMesh; nothing here knows about the editor or an AI.
// The road's levelling is our own arithmetic: every terrain point near the road's middle line is pulled to the height
// of the closest point of that line (full strength across the road, a smoothstep shoulder outside it). Our own code.
#include "okay/Scene/WorldBuild.hpp"

#include "okay/Components/MeshRenderer.hpp"
#include "okay/Components/Spline.hpp"
#include "okay/Components/SplineMesh.hpp"
#include "okay/Components/Terrain.hpp"
#include "okay/Components/Water.hpp"
#include "okay/Core/StringUtil.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/Transform.hpp"
#include "WorldBuildInternal.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace okay::world {

using detail::Live;
using detail::Num;

namespace {

bool Finite(const Vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
bool In(float v, float lo, float hi) { return v >= lo && v <= hi; }   // false for NaN

/// Terrain::Generate's type for a shape name, or -1 ("flat" is -2).
int GenerateType(const std::string& name) {
    const std::string n = str::LowerAscii(name);
    if (n == "flat") return -2;
    static const char* const kTypes[] = {"mountains", "hills", "plains", "plateau", "islands", "ridges", "canyons"};
    for (int i = 0; i < 7; ++i) if (n == kTypes[i]) return i;
    return -1;
}

/// Put a new object under `parent` keeping where it is in the world.
void Adopt(GameObject* go, GameObject* parent) {
    if (go && parent && parent->transform && go->transform && parent != go) go->transform->SetParent(parent->transform, true);
}

} // namespace

// ---- Terrain -------------------------------------------------------------------------------------------------------------

std::string CheckTerrainShape(const TerrainShape& s) {
    if (!s.generate.empty() && GenerateType(s.generate) == -1)
        return "shape '" + s.generate + "' is not one of flat, hills, mountains, plains, plateau, islands, ridges, canyons";
    if (!In(s.height, 0.0f, 2000.0f)) return "height must be 0 to 2000 metres";
    if (!In(s.frequency, 0.2f, 64.0f)) return "frequency must be 0.2 to 64";
    if (s.octaves < 1 || s.octaves > 10) return "octaves must be 1 to 10";
    if (s.erosion < 0 || s.erosion > 300000) return "erosion must be 0 to 300000 drops";
    if (!In(s.erosionStrength, 0.0f, 1.0f)) return "erosionStrength must be 0 to 1";
    if (s.thermal < 0 || s.thermal > 200) return "thermal must be 0 to 200 passes";
    if (s.smooth < 0 || s.smooth > 50) return "smooth must be 0 to 50 passes";
    if (s.terrace != 0 && (s.terrace < 2 || s.terrace > 64)) return "terrace must be 0 (none) or 2 to 64 bands";
    if (s.fit && (!In(s.low, -10000.0f, 10000.0f) || !In(s.high, -10000.0f, 10000.0f) || s.low > s.high))
        return "low and high must be -10000 to 10000 metres and low not above high";
    return std::string();
}

std::string ShapeTerrain(GameObject& go, const TerrainShape& s) {
    auto* t = go.GetComponent<Terrain>();
    if (!t) return "'" + go.name + "' has no Terrain";
    const std::string bad = CheckTerrainShape(s);
    if (!bad.empty()) return bad;
    const int type = s.generate.empty() ? -1 : GenerateType(s.generate);
    if (type == -2) t->Flatten(s.height);
    else if (type >= 0) t->Generate(type, s.height, s.frequency, s.octaves, s.seed);
    if (s.erosion > 0) t->Erode(s.erosion, s.erosionStrength, s.seed);
    // Thermal erosion takes the steepest step a slope may keep, per cell: about 35 degrees (tan 35 = 0.7).
    if (s.thermal > 0) t->ThermalErode(s.thermal, t->CellSize() * 0.7f, 0.5f);
    for (int i = 0; i < s.smooth; ++i) t->Smooth();
    if (s.terrace >= 2) t->Terrace(s.terrace);
    if (s.fit) t->Normalize(s.low, s.high);
    t->Apply();
    return std::string();
}

GameObject* MakeTerrain(Scene& scene, const TerrainOptions& o, std::string* error) {
    auto fail = [&](const std::string& why) -> GameObject* { if (error) *error = why; return nullptr; };
    if (!Finite(o.center) || o.center.Magnitude() > 1000000.0f) return fail("center must be finite and within 1,000,000 of the origin");
    if (!In(o.size, 4.0f, 8000.0f)) return fail("size must be 4 to 8000 metres");
    if (o.resolution < 8 || o.resolution > 512) return fail("resolution must be 8 to 512 cells");
    TerrainShape shape = o.shape;
    if (shape.generate.empty()) shape.generate = "hills";
    const std::string bad = CheckTerrainShape(shape);
    if (!bad.empty()) return fail(bad);
    GameObject* go = scene.CreateGameObject(o.name.empty() ? "Terrain" : o.name);
    if (!go) return fail("the object could not be made");
    go->transform->SetPosition(o.center);
    auto* t = go->AddComponent<Terrain>();
    t->size = o.size;
    t->Resize(o.resolution);
    // The colour bands follow the land: sand at the shore, snow near the top of what was asked for.
    t->waterLevel = o.center.y + 0.5f;
    t->snowLevel = o.center.y + std::max(12.0f, shape.height * 0.8f);
    ShapeTerrain(*go, shape);
    Adopt(go, o.parent);
    return go;
}

// ---- Water ---------------------------------------------------------------------------------------------------------------

GameObject* MakeWater(Scene& scene, const WaterOptions& o, std::string* error) {
    auto fail = [&](const std::string& why) -> GameObject* { if (error) *error = why; return nullptr; };
    if (!Finite(o.center) || o.center.Magnitude() > 1000000.0f) return fail("center must be finite and within 1,000,000 of the origin");
    if (!In(o.size, 1.0f, 20000.0f)) return fail("size must be 1 to 20000 metres");
    if (!In(o.depth, 0.0f, 1000.0f)) return fail("depth must be 0 to 1000 metres");
    static const char* const kPresets[] = {"plain", "lake", "pond", "ocean", "stormy", "river", "swamp", "tropical", "icy"};
    int preset = -1;
    for (int i = 0; i < 9; ++i) if (str::LowerAscii(o.preset) == kPresets[i]) preset = i;   // 0 = plain, else Water's 1..8
    if (preset < 0) return fail("preset '" + o.preset + "' is not one of plain, lake, pond, ocean, stormy, river, swamp, tropical, icy");
    GameObject* go = scene.CreateGameObject(!o.name.empty() ? o.name : preset > 0 ? Water::PresetName(preset) : "Water");
    if (!go) return fail("the object could not be made");
    go->transform->SetPosition(o.center);
    auto* w = go->AddComponent<Water>();
    if (preset > 0) w->ApplyPreset(preset);
    w->size = o.size;
    w->depth = o.depth;
    // A big sea needs more of its grid near the camera, not a finer grid everywhere.
    w->resolution = o.size > 400.0f ? 64 : 48;
    w->Apply();
    Adopt(go, o.parent);
    return go;
}

// ---- The land's height ---------------------------------------------------------------------------------------------------

namespace detail {

std::vector<Terrain*> TerrainsAt(Scene& scene, float x, float z) {
    std::vector<Terrain*> out;
    for (const auto& up : scene.Objects()) {
        GameObject* g = up.get();
        if (!Live(g) || !g->ActiveInHierarchy() || !g->transform) continue;
        auto* t = g->GetComponent<Terrain>();
        if (!t) continue;
        const Vec3 local = g->transform->InverseTransformPoint(Vec3{x, 0.0f, z});
        const float half = t->size * 0.5f;
        if (std::fabs(local.x) <= half && std::fabs(local.z) <= half) out.push_back(t);
    }
    return out;
}

} // namespace detail

namespace {
/// The world height of terrain `t` at (x, z).
float TerrainHeight(const Terrain& t, float x, float z) {
    const Transform& tr = *t.gameObject->transform;
    const Vec3 local = tr.InverseTransformPoint(Vec3{x, 0.0f, z});
    return tr.TransformPoint(Vec3{local.x, t.SampleHeight(local.x, local.z), local.z}).y;
}
} // namespace

bool LandHeight(Scene& scene, float x, float z, float& height) {
    if (!std::isfinite(x) || !std::isfinite(z)) return false;
    bool found = false;
    for (Terrain* t : detail::TerrainsAt(scene, x, z)) {
        const float h = TerrainHeight(*t, x, z);
        if (!found || h > height) height = h;
        found = true;
    }
    if (found) return true;
    const GroundHit g = GroundAt(scene, x, z);
    if (g.hit) height = g.height;
    return g.hit;
}

// ---- Roads ---------------------------------------------------------------------------------------------------------------

namespace detail {

std::vector<RoadLine> CollectRoads(Scene& scene) {
    std::vector<RoadLine> out;
    for (const auto& up : scene.Objects()) {
        GameObject* g = up.get();
        if (!Live(g) || !g->ActiveInHierarchy()) continue;
        const auto* sm = g->GetComponent<SplineMesh>();
        if (!sm || sm->mode != SplineMesh::Mode::Extrude || (sm->profile != SplineMesh::Profile::Road && sm->profile != SplineMesh::Profile::Strip)) continue;
        const Spline* sp = sm->spline.empty() ? g->GetComponent<Spline>() : Spline::Resolve(sm, sm->spline);
        if (!sp || sp->Count() < 2) continue;
        RoadLine line;
        line.road = g;
        const Vec3 scale = g->transform ? g->transform->LossyScale() : Vec3{1, 1, 1};
        line.halfWidth = sm->width * 0.5f * std::max(std::fabs(scale.x), std::fabs(scale.z));
        const float length = sp->Length();
        if (!(length > 0.0f) || !std::isfinite(length)) continue;
        const int steps = std::max(2, std::min(20000, (int)std::ceil(length)));
        for (int i = 0; i <= steps; ++i) {
            const Vec3 p = sp->PositionAtDistance(length * (float)i / (float)steps);
            if (!Finite(p)) continue;
            line.points.push_back(p);
            line.box.Encapsulate(p);
        }
        if (line.points.size() < 2) continue;
        line.box = Bounds::FromMinMax(line.box.Min() - Vec3{line.halfWidth, 0.0f, line.halfWidth}, line.box.Max() + Vec3{line.halfWidth, 0.0f, line.halfWidth});
        out.push_back(std::move(line));
    }
    return out;
}

float DistanceToRoad(const RoadLine& line, float x, float z, Vec3* along) {
    float best = 1e30f;
    for (std::size_t i = 0; i + 1 < line.points.size(); ++i) {
        const Vec3& a = line.points[i];
        const Vec3& b = line.points[i + 1];
        const float dx = b.x - a.x, dz = b.z - a.z, len2 = dx * dx + dz * dz;
        float u = len2 > 1e-8f ? ((x - a.x) * dx + (z - a.z) * dz) / len2 : 0.0f;
        u = std::min(1.0f, std::max(0.0f, u));
        const float px = a.x + dx * u, pz = a.z + dz * u;
        const float d = std::sqrt((x - px) * (x - px) + (z - pz) * (z - pz));
        if (d < best) {
            best = d;
            if (along) *along = Vec3{px, a.y + (b.y - a.y) * u, pz};
        }
    }
    return best;
}

} // namespace detail

bool OnRoad(Scene& scene, float x, float z, float margin, GameObject** road, Vec3* along) {
    if (!std::isfinite(x) || !std::isfinite(z) || !std::isfinite(margin)) return false;
    for (const detail::RoadLine& line : detail::CollectRoads(scene)) {
        if (x < line.box.Min().x - margin || x > line.box.Max().x + margin || z < line.box.Min().z - margin || z > line.box.Max().z + margin) continue;
        Vec3 at;
        if (detail::DistanceToRoad(line, x, z, &at) <= line.halfWidth + margin) {
            if (road) *road = line.road;
            if (along) *along = at;
            return true;
        }
    }
    return false;
}

namespace {

/// Pull every vertex of `t` near the polyline `pts` (world, with the heights wanted) to the height of the closest point
/// of the line: fully within `core` metres of the middle, easing back to the old height by `reach`.
void LevelAlong(Terrain& t, const std::vector<Vec3>& pts, float core, float reach) {
    const Transform& tr = *t.gameObject->transform;
    const int dim = t.Dim();
    const float cell = t.CellSize(), half = t.size * 0.5f;
    struct Pull { float dist; float target; };
    std::unordered_map<int, Pull> best;
    for (std::size_t i = 0; i + 1 < pts.size(); ++i) {
        // The segment in the terrain's own frame (heights too: the grid's heights are local).
        const Vec3 a = tr.InverseTransformPoint(pts[i]), b = tr.InverseTransformPoint(pts[i + 1]);
        const float x0 = std::min(a.x, b.x) - reach, x1 = std::max(a.x, b.x) + reach;
        const float z0 = std::min(a.z, b.z) - reach, z1 = std::max(a.z, b.z) + reach;
        const int gx0 = std::max(0, (int)std::floor((x0 + half) / cell)), gx1 = std::min(dim - 1, (int)std::ceil((x1 + half) / cell));
        const int gz0 = std::max(0, (int)std::floor((z0 + half) / cell)), gz1 = std::min(dim - 1, (int)std::ceil((z1 + half) / cell));
        const float dx = b.x - a.x, dz = b.z - a.z, len2 = dx * dx + dz * dz;
        for (int gz = gz0; gz <= gz1; ++gz)
            for (int gx = gx0; gx <= gx1; ++gx) {
                const float vx = gx * cell - half, vz = gz * cell - half;
                float u = len2 > 1e-8f ? ((vx - a.x) * dx + (vz - a.z) * dz) / len2 : 0.0f;
                u = std::min(1.0f, std::max(0.0f, u));
                const float px = a.x + dx * u, pz = a.z + dz * u;
                const float d = std::sqrt((vx - px) * (vx - px) + (vz - pz) * (vz - pz));
                if (d > reach) continue;
                const int key = gz * dim + gx;
                auto it = best.find(key);
                if (it == best.end() || d < it->second.dist) best[key] = Pull{d, a.y + (b.y - a.y) * u};
            }
    }
    for (const auto& kv : best) {
        const int gx = kv.first % dim, gz = kv.first / dim;
        float w = 1.0f;
        if (kv.second.dist > core) {
            const float s = 1.0f - (kv.second.dist - core) / std::max(1e-4f, reach - core);
            w = s * s * (3.0f - 2.0f * s);
        }
        const float h = t.GetHeight(gx, gz);
        t.SetHeight(gx, gz, h + (kv.second.target - h) * w);
    }
}

} // namespace

RoadResult MakeRoad(Scene& scene, const RoadOptions& o) {
    RoadResult out;
    const bool path = str::LowerAscii(o.style) == "path";
    if (!path && str::LowerAscii(o.style) != "road") { out.error = "style must be road or path"; return out; }
    if (!In(o.width, 0.5f, 40.0f)) { out.error = "width must be 0.5 to 40 metres"; return out; }
    if (o.points.size() < 2 || o.points.size() > 256) { out.error = "give 2 to 256 points"; return out; }
    // The line on the ground plane, without repeated points.
    std::vector<Vec3> line;
    float length = 0.0f;
    for (const Vec3& p : o.points) {
        if (!Finite(p) || p.Magnitude() > 1000000.0f) { out.error = "every point must be finite and within 1,000,000 of the origin"; return out; }
        const Vec3 flat{p.x, 0.0f, p.z};
        if (!line.empty()) {
            const float d = (flat - line.back()).Magnitude();
            if (d < 0.05f) continue;
            length += d;
        }
        line.push_back(flat);
    }
    if (line.size() < 2) { out.error = "the points are all in one place"; return out; }
    if (length > 20000.0f) { out.error = "the road is longer than 20 km: split it"; return out; }

    // Samples every few metres (at most 1024 of them), so the road follows the ground between the given points.
    const float step = std::max({std::min(std::max(o.width * 0.5f, 1.0f), 4.0f), length / 1023.0f});
    std::vector<Vec3> samples;
    samples.push_back(line[0]);
    float carry = 0.0f;
    for (std::size_t i = 0; i + 1 < line.size(); ++i) {
        const Vec3 a = line[i], b = line[i + 1];
        const float seg = (b - a).Magnitude();
        float at = step - carry;
        for (; at < seg - 1e-3f; at += step) samples.push_back(a + (b - a) * (at / seg));
        carry = seg - (at - step);
        if (i + 2 == line.size() || (b - samples.back()).Magnitude() > step * 0.35f) { samples.push_back(b); carry = 0.0f; }
    }

    // The ground under each sample, and whether a terrain is there to level.
    std::vector<float> ground(samples.size(), 0.0f);
    std::vector<char> onTerrain(samples.size(), 0), has(samples.size(), 0);
    for (std::size_t i = 0; i < samples.size(); ++i) {
        onTerrain[i] = !detail::TerrainsAt(scene, samples[i].x, samples[i].z).empty();
        float h = 0.0f;
        if (LandHeight(scene, samples[i].x, samples[i].z, h)) { ground[i] = h; has[i] = 1; }
    }
    if (std::find(has.begin(), has.end(), 1) == has.end()) { out.error = "there is no ground under the road (make a terrain or a floor first)"; return out; }
    for (std::size_t i = 0; i < samples.size(); ++i)   // a gap in the ground takes the nearest known height
        if (!has[i]) {
            for (std::size_t k = 1; k < samples.size(); ++k) {
                if (i >= k && has[i - k]) { ground[i] = ground[i - k]; break; }
                if (i + k < samples.size() && has[i + k]) { ground[i] = ground[i + k]; break; }
            }
        }
    // On a terrain the road is smoothed along its length (a moving average over about one and a half widths) and the
    // terrain is levelled to it; elsewhere (a floor) it keeps the ground's own height.
    std::vector<float> height = ground;
    if (o.flatten) {
        const int k = std::max(1, (int)std::lround(o.width * 1.5f / step / 2.0f));
        for (std::size_t i = 0; i < samples.size(); ++i) {
            if (!onTerrain[i]) continue;
            float sum = 0.0f;
            int n = 0;
            for (int j = -k; j <= k; ++j) {
                const long long q = (long long)i + j;
                if (q < 0 || q >= (long long)samples.size() || !onTerrain[(std::size_t)q]) continue;
                sum += ground[(std::size_t)q];
                ++n;
            }
            height[i] = n ? sum / (float)n : ground[i];
        }
        std::vector<Vec3> want(samples.size());
        for (std::size_t i = 0; i < samples.size(); ++i) want[i] = Vec3{samples[i].x, height[i], samples[i].z};
        std::vector<Terrain*> touched;
        for (const Vec3& p : samples)
            for (Terrain* t : detail::TerrainsAt(scene, p.x, p.z))
                if (std::find(touched.begin(), touched.end(), t) == touched.end()) touched.push_back(t);
        for (Terrain* t : touched) {
            const float cell = t->CellSize();
            LevelAlong(*t, want, o.width * 0.5f + cell, o.width * 0.5f + cell + std::max(3.0f, o.width * 0.75f));
            t->Apply();
        }
        // What the ground is now, exactly (the grid's own interpolation), so the road rests on it.
        for (std::size_t i = 0; i < samples.size(); ++i) if (onTerrain[i]) { float h = height[i]; if (LandHeight(scene, samples[i].x, samples[i].z, h)) height[i] = h; }
    }

    // The road: a Spline through the samples (Catmull-Rom passes through every one; level across), swept by SplineMesh.
    const float lift = path ? 0.03f : 0.0f;   // the road profile already sits 2 cm above its line
    GameObject* go = scene.CreateGameObject(o.name.empty() ? (path ? "Path" : "Road") : o.name);
    if (!go) { out.error = "the object could not be made"; return out; }
    auto* sp = go->AddComponent<Spline>();
    sp->type = Spline::Type::CatmullRom;
    sp->upMode = Spline::UpMode::World;
    sp->resolution = 8;
    for (std::size_t i = 0; i < samples.size(); ++i) sp->AddPoint(Vec3{samples[i].x, height[i] + lift, samples[i].z});
    go->AddComponent<MeshRenderer>();   // before the SplineMesh, so a saved scene reads the road back built (SceneSerializerParse)
    auto* sm = go->AddComponent<SplineMesh>();
    sm->mode = SplineMesh::Mode::Extrude;
    sm->profile = SplineMesh::Profile::Road;
    sm->width = o.width;
    sm->height = path ? 0.08f : 0.25f;
    sm->segmentLength = std::min(2.0f, std::max(0.5f, step * 0.5f));
    sm->uvTileLength = std::max(1.0f, o.width);
    sm->Rebuild();
    if (auto* mr = go->GetComponent<MeshRenderer>()) mr->color = o.hasColor ? o.color : path ? Color::FromBytes(139, 115, 85) : Color::FromBytes(58, 60, 66);
    Adopt(go, o.parent);

    // How well it lies on the ground: the line's height against the land every half metre.
    out.length = sp->Length();
    float worst = 0.0f;
    for (float d = 0.0f; d <= out.length; d += 0.5f) {
        const Vec3 p = sp->PositionAtDistance(d);
        float h = 0.0f;
        if (!LandHeight(scene, p.x, p.z, h)) continue;
        worst = std::max(worst, std::fabs(p.y - lift - h));
    }
    out.road = go;
    out.samples = (int)samples.size();
    out.worstGap = worst;
    return out;
}

} // namespace okay::world
