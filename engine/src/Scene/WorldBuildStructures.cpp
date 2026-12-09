// World Building, structures and light (okay/Scene/WorldBuild.hpp): a building made of shapes under one parent object,
// a street of buildings along a road with every door facing it, and a report of the scene's lighting. Each part calls the
// engine's own Scene, Mesh shapes (Cube, Wedge, Pyramid through MakeShape), Terrain and Light; nothing here knows about the
// editor or an AI. The building's layout is hand-worked: walls meet edge to edge (the side walls fit between the front and
// back walls), the doorway is a gap in the front wall filled by a door set into it, windows lie on the outer faces, the
// gable is two wedges back to back on the ceiling slab. Brightness uses the Rec. 709 luma weights. Our own code.
#include "okay/Scene/WorldBuild.hpp"

#include "okay/Components/Light.hpp"
#include "okay/Components/MeshRenderer.hpp"
#include "okay/Components/Terrain.hpp"
#include "okay/Core/StringUtil.hpp"
#include "okay/Math/Mathf.hpp"
#include "okay/Math/Quat.hpp"
#include "okay/Physics/Collider3D.hpp"
#include "okay/Physics/ColliderFit.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/Transform.hpp"
#include "WorldBuildInternal.hpp"

#include <algorithm>
#include <cmath>

namespace okay::world {

using detail::Live;
using detail::Num;

namespace {

bool Finite(const Vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
bool In(float v, float lo, float hi) { return v >= lo && v <= hi; }

/// Turn (x, z) by `yaw` degrees around the up axis (the same turn Quat::Euler(0, yaw, 0) gives).
Vec3 Turn(const Vec3& v, float yaw) {
    const float r = yaw * Mathf::Deg2Rad, c = std::cos(r), s = std::sin(r);
    return Vec3{v.x * c + v.z * s, v.y, -v.x * s + v.z * c};
}

/// The yaw that turns local +Z towards the flat direction (dx, dz).
float YawToward(float dx, float dz) { return std::atan2(dx, dz) * Mathf::Rad2Deg; }

/// One part: a shape under the building, in its frame.
GameObject* Part(Scene& scene, GameObject* parent, const char* mesh, const std::string& name, const Vec3& pos, const Vec3& scale, const Color& color,
                 bool collider = true, float yaw = 0.0f) {
    GameObject* g = MakeShape(scene, mesh, name, collider);
    if (!g) return nullptr;
    Transform& t = *g->transform;
    t.SetParent(parent->transform, false);
    t.localPosition = pos;
    t.localRotation = Quat::Euler(0.0f, yaw, 0.0f);
    t.localScale = scale;
    if (auto* box = g->GetComponent<BoxCollider3D>(); box && box->autoFit) FitColliders(g);
    if (auto* mr = g->GetComponent<MeshRenderer>()) mr->color = color;
    return g;
}

/// Level the terrain under a turned rectangle (half sizes hw, hd around `c`, turned by `yaw`) to `height`: fully inside
/// the rectangle grown by `margin`, easing back over `skirt` metres outside it.
void LevelRectangle(Scene& scene, const Vec3& c, float yaw, float hw, float hd, float height, float margin, float skirt) {
    const float reach = std::sqrt(hw * hw + hd * hd) + margin + skirt;
    const std::vector<detail::RoadLine> roads = detail::CollectRoads(scene);   // a road beside it keeps its ground
    std::vector<Terrain*> done;
    for (float ox : {-reach, 0.0f, reach})
        for (float oz : {-reach, 0.0f, reach})
            for (Terrain* t : detail::TerrainsAt(scene, c.x + ox, c.z + oz)) {
                if (std::find(done.begin(), done.end(), t) != done.end()) continue;
                done.push_back(t);
                const Transform& tr = *t->gameObject->transform;
                const int dim = t->Dim();
                const float cell = t->CellSize(), half = t->size * 0.5f;
                const Vec3 lc = tr.InverseTransformPoint(c);
                const float target = tr.InverseTransformPoint(Vec3{c.x, height, c.z}).y;
                const int gx0 = std::max(0, (int)std::floor((lc.x - reach + half) / cell)), gx1 = std::min(dim - 1, (int)std::ceil((lc.x + reach + half) / cell));
                const int gz0 = std::max(0, (int)std::floor((lc.z - reach + half) / cell)), gz1 = std::min(dim - 1, (int)std::ceil((lc.z + reach + half) / cell));
                for (int gz = gz0; gz <= gz1; ++gz)
                    for (int gx = gx0; gx <= gx1; ++gx) {
                        const Vec3 world = tr.TransformPoint(Vec3{gx * cell - half, 0.0f, gz * cell - half});
                        const Vec3 in = Turn(Vec3{world.x - c.x, 0.0f, world.z - c.z}, -yaw);   // into the building's frame
                        const float ex = std::max(0.0f, std::fabs(in.x) - hw - margin), ez = std::max(0.0f, std::fabs(in.z) - hd - margin);
                        const float out = std::sqrt(ex * ex + ez * ez);
                        if (out > skirt) continue;
                        bool road = false;
                        for (const detail::RoadLine& r : roads) road |= detail::DistanceToRoad(r, world.x, world.z) < r.halfWidth + cell;
                        if (road) continue;
                        float w = 1.0f;
                        if (out > 0.0f) { const float s = 1.0f - out / skirt; w = s * s * (3.0f - 2.0f * s); }
                        const float h = t->GetHeight(gx, gz);
                        t->SetHeight(gx, gz, h + (target - h) * w);
                    }
                t->Apply();
            }
}

} // namespace

// ---- Buildings -----------------------------------------------------------------------------------------------------------

std::string CheckBuilding(const BuildingOptions& o) {
    if (!Finite(o.position) || o.position.Magnitude() > 1000000.0f) return "position must be finite and within 1,000,000 of the origin";
    if (!In(o.width, 3.0f, 100.0f) || !In(o.depth, 3.0f, 100.0f)) return "width and depth must be 3 to 100 metres";
    if (o.floors < 1 || o.floors > 30) return "floors must be 1 to 30";
    if (!In(o.floorHeight, 2.4f, 8.0f)) return "floorHeight must be 2.4 to 8 metres";
    if (!std::isfinite(o.yaw)) return "yaw must be a finite number of degrees";
    const std::string door = str::LowerAscii(o.door);
    if (!door.empty() && door != "north" && door != "south" && door != "east" && door != "west") return "door must be north, south, east or west";
    if (o.faceToward && !Finite(o.toward)) return "toward must be finite";
    const std::string roof = str::LowerAscii(o.roof);
    if (roof != "gable" && roof != "hip" && roof != "flat") return "roof must be gable, hip or flat";
    return std::string();
}

BuildingResult MakeBuilding(Scene& scene, const BuildingOptions& o) {
    BuildingResult out;
    out.error = CheckBuilding(o);
    if (!out.error.empty()) return out;
    // Which way the door faces.
    float yaw = o.yaw;
    const std::string door = str::LowerAscii(o.door);
    if (door == "north") yaw = 0.0f;
    else if (door == "south") yaw = 180.0f;
    else if (door == "east") yaw = 90.0f;
    else if (door == "west") yaw = -90.0f;
    if (o.faceToward) {
        const float dx = o.toward.x - o.position.x, dz = o.toward.z - o.position.z;
        if (dx * dx + dz * dz > 1e-6f) yaw = YawToward(dx, dz);
    }
    const float W = o.width, D = o.depth, fh = o.floorHeight, H = fh * (float)o.floors;
    const float hw = W * 0.5f, hd = D * 0.5f;

    // The ground: a terrain under it is levelled to the middle of its corners' heights; on anything else the house
    // stands on the highest corner and a plinth reaches down to the lowest.
    float base = o.position.y, plinth = 0.0f;
    if (o.onGround) {
        float lo = 1e30f, hi = -1e30f, sum = 0.0f;
        int n = 0;
        bool terrain = false;
        for (const Vec3& corner : {Vec3{-hw, 0, -hd}, Vec3{hw, 0, -hd}, Vec3{-hw, 0, hd}, Vec3{hw, 0, hd}, Vec3{0, 0, 0}}) {
            const Vec3 p = o.position + Turn(corner, yaw);
            float h = 0.0f;
            if (!LandHeight(scene, p.x, p.z, h)) continue;
            lo = std::min(lo, h); hi = std::max(hi, h); sum += h; ++n;
            terrain |= !detail::TerrainsAt(scene, p.x, p.z).empty();
        }
        if (n == 0) { base = o.position.y; }
        else if (terrain) {
            base = sum / (float)n;
            LevelRectangle(scene, Vec3{o.position.x, 0.0f, o.position.z}, yaw, hw, hd, base, 0.75f, 3.0f);
            base += o.position.y;
        } else {
            base = hi + o.position.y;
            plinth = hi - lo > 0.05f ? hi - lo : 0.0f;
        }
    }

    GameObject* root = scene.CreateGameObject(o.name.empty() ? "Building" : o.name);
    if (!root) { out.error = "the object could not be made"; return out; }
    root->transform->SetPosition(Vec3{o.position.x, base, o.position.z});
    root->transform->SetEulerAngles(Vec3{0.0f, yaw, 0.0f});

    const Color wall = o.hasWallColor ? o.wallColor : BuildingOptions().wallColor;
    const Color roofC = o.hasRoofColor ? o.roofColor : BuildingOptions().roofColor;
    const Color doorC = Color::FromBytes(107, 66, 38), glass = Color::FromBytes(60, 90, 120), stone = Color::FromBytes(128, 124, 118);
    const Color ceiling = Color{wall.r * 0.85f, wall.g * 0.85f, wall.b * 0.85f, 1.0f};
    int parts = 0;
    auto add = [&](const char* mesh, const std::string& name, const Vec3& pos, const Vec3& scale, const Color& c, bool collider = true, float turn = 0.0f) {
        if (Part(scene, root, mesh, name, pos, scale, c, collider, turn)) ++parts;
    };

    // Walls: front and back run the full width; the sides fit between them. Front (+Z) has the doorway.
    const float t = std::min(0.3f, std::min(W, D) * 0.05f);
    const float dw = std::min(1.4f, W - 2.0f * t - 1.0f), dh = std::min(2.2f, fh - 0.4f);
    if (plinth > 0.0f) add("Cube", "Plinth", Vec3{0, -plinth * 0.5f, 0}, Vec3{W, plinth, D}, stone);
    add("Cube", "Wall Back", Vec3{0, H * 0.5f, -hd + t * 0.5f}, Vec3{W, H, t}, wall);
    add("Cube", "Wall Left", Vec3{-hw + t * 0.5f, H * 0.5f, 0}, Vec3{t, H, D - 2.0f * t}, wall);
    add("Cube", "Wall Right", Vec3{hw - t * 0.5f, H * 0.5f, 0}, Vec3{t, H, D - 2.0f * t}, wall);
    const float side = (W - dw) * 0.5f;
    add("Cube", "Wall Front Left", Vec3{-(dw * 0.5f + side * 0.5f), H * 0.5f, hd - t * 0.5f}, Vec3{side, H, t}, wall);
    add("Cube", "Wall Front Right", Vec3{dw * 0.5f + side * 0.5f, H * 0.5f, hd - t * 0.5f}, Vec3{side, H, t}, wall);
    add("Cube", "Wall Over Door", Vec3{0, dh + (H - dh) * 0.5f, hd - t * 0.5f}, Vec3{dw, H - dh, t}, wall);
    add("Cube", "Door", Vec3{0, dh * 0.5f, hd - t * 0.3f}, Vec3{dw, dh, t * 0.4f}, doorC, false);

    // Windows on the outer faces, a row per floor, kept clear of the corners and the doorway (at most 240 of them).
    if (o.windows) {
        const float ww = 1.0f, wh = std::min(1.3f, fh * 0.4f), wt = 0.05f;
        int made = 0;
        struct Face { float len; bool front; Vec3 origin; Vec3 along; Vec3 out; };
        const Face faces[] = {{W, true, Vec3{0, 0, hd}, Vec3{1, 0, 0}, Vec3{0, 0, 1}}, {W, false, Vec3{0, 0, -hd}, Vec3{1, 0, 0}, Vec3{0, 0, -1}},
                              {D, false, Vec3{hw, 0, 0}, Vec3{0, 0, 1}, Vec3{1, 0, 0}}, {D, false, Vec3{-hw, 0, 0}, Vec3{0, 0, 1}, Vec3{-1, 0, 0}}};
        for (int f = 0; f < o.floors && made < 240; ++f)
            for (const Face& face : faces) {
                const int count = (int)std::floor((face.len - 1.6f) / 2.6f);
                for (int i = 0; i < count && made < 240; ++i) {
                    // Evenly over the wall, 0.8 m clear of each corner.
                    const float a = (face.len - 1.6f) * ((float)i + 0.5f) / (float)count - (face.len - 1.6f) * 0.5f;
                    if (face.front && f == 0 && std::fabs(a) < dw * 0.5f + ww * 0.5f + 0.3f) continue;   // the doorway
                    const Vec3 at = face.origin + face.along * a + face.out * (wt * 0.5f) + Vec3{0, (float)f * fh + fh * 0.55f, 0};
                    const Vec3 size = face.along.x != 0.0f ? Vec3{ww, wh, wt} : Vec3{wt, wh, ww};
                    add("Cube", "Window", at, size, glass, false);
                    ++made;
                }
            }
    }

    // The ceiling slab, then the roof on it.
    add("Cube", "Ceiling", Vec3{0, H + 0.1f, 0}, Vec3{W, 0.2f, D}, ceiling);
    const float r0 = H + 0.2f;
    const std::string roof = str::LowerAscii(o.roof);
    float rh = 0.3f;
    if (roof == "flat") {
        add("Cube", "Roof", Vec3{0, r0 + 0.15f, 0}, Vec3{W, 0.3f, D}, roofC);
    } else {
        rh = std::min(6.0f, std::max(1.0f, std::min(W, D) * 0.35f));
        if (roof == "hip") add("Pyramid", "Roof", Vec3{0, r0 + rh * 0.5f, 0}, Vec3{W, rh, D}, roofC);
        else {
            // Two wedges back to back along the width: each rises from its eave to the ridge over the middle.
            add("Wedge", "Roof Back", Vec3{0, r0 + rh * 0.5f, -D * 0.25f}, Vec3{W, rh, D * 0.5f}, roofC);
            add("Wedge", "Roof Front", Vec3{0, r0 + rh * 0.5f, D * 0.25f}, Vec3{W, rh, D * 0.5f}, roofC, true, 180.0f);
        }
    }
    // The whole building as one thing for the placement check, ObjectsInBox and trigger hooks (entering it).
    const float top = r0 + rh;
    auto* area = root->AddComponent<BoxCollider3D>();
    area->isTrigger = true;
    area->autoFit = false;
    area->size = Vec3{W, top + plinth, D};
    area->offset = Vec3{0, (top - plinth) * 0.5f, 0};
    if (o.parent && o.parent->transform && o.parent != root) root->transform->SetParent(o.parent->transform, true);

    out.building = root;
    out.parts = parts;
    out.box = ObjectBounds(*root);
    out.doorFacing = Turn(Vec3{0, 0, 1}, yaw);
    out.door = Vec3{o.position.x, base, o.position.z} + out.doorFacing * hd;
    return out;
}

// ---- Streets -------------------------------------------------------------------------------------------------------------

StreetResult MakeStreet(Scene& scene, const StreetOptions& o) {
    StreetResult out;
    if (!o.road) { out.error = "give the road to build along"; return out; }
    if (!In(o.spacing, 0.0f, 100.0f) || !In(o.setback, 0.0f, 100.0f)) { out.error = "spacing and setback must be 0 to 100 metres"; return out; }
    if (o.maxCount < 1 || o.maxCount > 200) { out.error = "maxCount must be 1 to 200"; return out; }
    const std::string sides = str::LowerAscii(o.sides);
    if (sides != "left" && sides != "right" && sides != "both") { out.error = "sides must be left, right or both"; return out; }
    BuildingOptions proto = o.building;
    proto.position = Vec3{0, 0, 0};
    proto.door.clear();
    proto.faceToward = false;
    const std::string bad = CheckBuilding(proto);
    if (!bad.empty()) { out.error = bad; return out; }
    const detail::RoadLine* line = nullptr;
    const std::vector<detail::RoadLine> roads = detail::CollectRoads(scene);
    for (const detail::RoadLine& r : roads) if (r.road == o.road) line = &r;
    if (!line) { out.error = "'" + o.road->name + "' is not a road (a Spline with a SplineMesh sweeping a road or strip)"; return out; }

    // Distances along the middle line.
    std::vector<float> at(line->points.size(), 0.0f);
    for (std::size_t i = 1; i < line->points.size(); ++i) {
        const Vec3 d = line->points[i] - line->points[i - 1];
        at[i] = at[i - 1] + std::sqrt(d.x * d.x + d.z * d.z);
    }
    const float length = at.back();
    const float lot = proto.width + o.spacing;
    const float hw = proto.width * 0.5f, hd = proto.depth * 0.5f;
    static const Color kWalls[] = {Color::FromBytes(222, 208, 182), Color::FromBytes(236, 226, 206), Color::FromBytes(196, 168, 140),
                                   Color::FromBytes(214, 196, 170), Color::FromBytes(186, 196, 204), Color::FromBytes(230, 214, 160)};
    static const Color kRoofs[] = {Color::FromBytes(150, 64, 48), Color::FromBytes(92, 72, 64), Color::FromBytes(120, 84, 60), Color::FromBytes(70, 80, 96)};
    unsigned rng = o.seed * 2654435761u + 12345u;
    auto next = [&]() { rng = rng * 1664525u + 1013904223u; return rng >> 8; };
    int index = 0;
    for (float d = lot * 0.5f; d <= length - lot * 0.5f + 1e-3f && (int)out.buildings.size() < o.maxCount; d += lot) {
        std::size_t k = 1;
        while (k + 1 < at.size() && at[k] < d) ++k;
        const float u = at[k] > at[k - 1] ? (d - at[k - 1]) / (at[k] - at[k - 1]) : 0.0f;
        const Vec3 a = line->points[k - 1], b = line->points[k];
        const Vec3 mid = a + (b - a) * u;
        float tx = b.x - a.x, tz = b.z - a.z;
        const float tl = std::sqrt(tx * tx + tz * tz);
        if (tl < 1e-5f) continue;
        tx /= tl; tz /= tl;
        for (int s : {1, -1}) {   // right of the direction of travel, then left
            if ((s == 1 && sides == "left") || (s == -1 && sides == "right") || (int)out.buildings.size() >= o.maxCount) continue;
            const Vec3 normal{tz * (float)s, 0.0f, -tx * (float)s};
            const Vec3 c = mid + normal * (line->halfWidth + o.setback + hd);
            BuildingOptions b2 = proto;
            b2.name = proto.name + " " + std::to_string(++index);
            b2.position = Vec3{c.x, proto.position.y, c.z};
            b2.faceToward = true;
            b2.toward = Vec3{mid.x, 0.0f, mid.z};
            if (o.vary) {
                if (!o.building.hasWallColor) { b2.hasWallColor = true; b2.wallColor = kWalls[next() % 6]; }
                if (!o.building.hasRoofColor) { b2.hasRoofColor = true; b2.roofColor = kRoofs[next() % 4]; }
                if (proto.floors < 30 && next() % 3 == 0) b2.floors = proto.floors + 1;
            }
            // The lot must be free, on ground, not too steep, and off every road.
            const float yaw = YawToward(mid.x - c.x, mid.z - c.z);
            float lo = 1e30f, hi = -1e30f;
            bool ground = true, road = false;
            Bounds foot;
            for (const Vec3& corner : {Vec3{-hw, 0, -hd}, Vec3{hw, 0, -hd}, Vec3{-hw, 0, hd}, Vec3{hw, 0, hd}}) {
                const Vec3 p = c + Turn(corner, yaw);
                float h = 0.0f;
                if (!LandHeight(scene, p.x, p.z, h)) { ground = false; break; }
                const GroundHit wet = GroundAt(scene, p.x, p.z);
                if (wet.underWater && wet.waterHeight > h - 0.2f) { ground = false; break; }   // a lot in the lake
                lo = std::min(lo, h); hi = std::max(hi, h);
                foot.Encapsulate(p);
                for (const detail::RoadLine& r : roads) if (detail::DistanceToRoad(r, p.x, p.z) < r.halfWidth + 0.2f) road = true;
            }
            const float diag = std::sqrt(proto.width * proto.width + proto.depth * proto.depth);
            if (!ground || road || std::atan2(hi - lo, diag) * Mathf::Rad2Deg > 20.0f) { ++out.skipped; continue; }
            bool taken = false;
            for (GameObject* g : ObjectsInBox(scene, Vec3{foot.Min().x + 0.1f, lo - 0.5f, foot.Min().z + 0.1f},
                                              Vec3{foot.Max().x - 0.1f, hi + proto.floorHeight * (float)(proto.floors + 1) + 6.0f, foot.Max().z - 0.1f}))
                if (!detail::IsGround(*g, ObjectBounds(*g))) taken = true;
            if (taken) { ++out.skipped; continue; }
            BuildingResult r = MakeBuilding(scene, b2);
            if (!r.building) { ++out.skipped; continue; }
            out.buildings.push_back(std::move(r));
        }
    }
    return out;
}

// ---- Lighting ------------------------------------------------------------------------------------------------------------

LightingReport Lighting(Scene& scene, const unsigned char* rgba, int width, int height) {
    LightingReport rep;
    float bestSun = -1.0f;
    for (const auto& up : scene.Objects()) {
        GameObject* g = up.get();
        if (!Live(g) || !g->ActiveInHierarchy() || !g->transform) continue;
        const auto* l = g->GetComponent<Light>();
        if (!l || !l->enabled) continue;
        if (l->type != Light::Type::Directional) { ++rep.otherLights; continue; }
        if (l->intensity <= bestSun) continue;
        bestSun = l->intensity;
        rep.sun = g;
        const Vec3 f = g->transform->Forward();   // the way the light travels
        const float len = f.Magnitude();
        const Vec3 dir = len > 1e-6f ? f * (1.0f / len) : Vec3{0, -1, 0};
        rep.sunElevation = std::asin(std::min(1.0f, std::max(-1.0f, -dir.y))) * Mathf::Rad2Deg;
        rep.sunHeading = std::atan2(-dir.x, -dir.z) * Mathf::Rad2Deg;
        rep.sunIntensity = l->intensity;
        rep.sunShadows = l->castShadows && l->shadowStrength > 0.05f;
    }
    const Scene::RenderSettings& rs = scene.renderSettings;
    rep.ambient = rs.ambient;
    rep.fog = rs.fog;
    rep.sky = rs.skybox;
    if (rgba && width > 0 && height > 0) {
        std::size_t dark = 0, bright = 0;
        double sum = 0.0;
        const std::size_t n = (std::size_t)width * (std::size_t)height;
        for (std::size_t i = 0; i < n; ++i) {
            const float y = (0.2126f * rgba[i * 4] + 0.7152f * rgba[i * 4 + 1] + 0.0722f * rgba[i * 4 + 2]) / 255.0f;
            sum += y;
            if (y < 0.08f) ++dark;
            else if (y > 0.96f) ++bright;
        }
        rep.hasPicture = true;
        rep.darkShare = (float)dark / (float)n;
        rep.brightShare = (float)bright / (float)n;
        rep.meanLuma = (float)(sum / (double)n);
    }
    // Advice, in the order it matters.
    auto say = [&](const std::string& s) { rep.advice.push_back(s); };
    if (!rep.sun) say("There is no sun: add a directional light (light:directional) and turn it to about 40 degrees above the horizon.");
    else {
        if (rep.sunElevation < 0.0f) say("The sun is below the horizon (" + Num(rep.sunElevation, 0) + " degrees): it lights nothing from above. Turn it to point down.");
        else if (rep.sunElevation < 12.0f) say("The sun is very low (" + Num(rep.sunElevation, 0) + " degrees): long shadows and dark ground. Fine for an evening look; raise it to 30 to 60 degrees for daylight.");
        else if (rep.sunElevation > 80.0f) say("The sun is straight overhead (" + Num(rep.sunElevation, 0) + " degrees): shapes look flat. Tilt it to 40 to 60 degrees for shape and shadow.");
        if (!rep.sunShadows) say("The sun casts no shadows: turn castShadows on so things sit on the ground.");
        if (rep.sunIntensity < 0.4f) say("The sun is weak (intensity " + Num(rep.sunIntensity) + "): raise it towards 1.");
        else if (rep.sunIntensity > 3.0f) say("The sun is very strong (intensity " + Num(rep.sunIntensity) + "): lower it towards 1 to keep colours from washing out.");
    }
    if (rep.ambient < 0.08f) say("The base light is very low (" + Num(rep.ambient) + "): shadows will be black. 0.15 to 0.35 looks natural outdoors.");
    else if (rep.ambient > 0.6f) say("The base light is high (" + Num(rep.ambient) + "): everything looks flat. 0.15 to 0.35 looks natural outdoors.");
    if (rep.hasPicture) {
        if (rep.darkShare > 0.35f) say(Num(rep.darkShare * 100.0f, 0) + "% of the picture is nearly black: raise the sun or the base light, or add lights.");
        if (rep.brightShare > 0.15f) say(Num(rep.brightShare * 100.0f, 0) + "% of the picture is blown out to white: lower the sun's intensity or use darker colours.");
    }
    return rep;
}

} // namespace okay::world
