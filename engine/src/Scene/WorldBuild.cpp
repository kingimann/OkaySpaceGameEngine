// World Building (okay/Scene/WorldBuild.hpp): kinds with measured sizes, the scene read back compactly, ground and box
// queries, batch placing, the placement check and view framing. Each part calls the engine's own classes (Scene,
// Physics3D, Terrain, Water, Mesh, FitColliders); nothing here knows about the editor or an AI. Our own code.
#include "okay/Scene/WorldBuild.hpp"

#include "okay/Components/Camera.hpp"
#include "okay/Core/StringUtil.hpp"
#include "okay/Components/Foliage.hpp"
#include "okay/Components/Light.hpp"
#include "okay/Components/MeshRenderer.hpp"
#include "okay/Components/Terrain.hpp"
#include "okay/Components/SplineMesh.hpp"
#include "okay/Components/Water.hpp"
#include "okay/Math/Mathf.hpp"
#include "okay/Math/Quat.hpp"
#include "okay/Physics/Collider3D.hpp"
#include "okay/Physics/ColliderFit.hpp"
#include "okay/Physics/Physics3D.hpp"
#include "okay/Render/Mesh.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/SceneSerializer.hpp"
#include "okay/Scene/Transform.hpp"
#include "okay/Scene/WorldKinds.hpp"
#include "WorldBuildInternal.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

namespace okay::world {

namespace detail {

bool Live(const GameObject* g) { return g && !g->IsDestroyed() && !g->transient; }

/// What an object mainly is, for a compact listing.
std::string KindOf(const GameObject& go) {
    if (go.GetComponent<Terrain>()) return "Terrain";
    if (go.GetComponent<Water>()) return "Water";
    if (go.GetComponent<Foliage>()) return "Foliage";
    if (const auto* mr = go.GetComponent<MeshRenderer>()) return mr->mesh.name.empty() ? std::string("Mesh") : mr->mesh.name;
    if (go.GetComponent<Light>()) return "Light";
    if (go.GetComponent<Camera>()) return "Camera";
    for (const auto& c : go.Components()) if (c && dynamic_cast<const Collider3D*>(c.get())) return "Collider";
    if (go.transform) for (Transform* k : go.transform->Children()) if (k && Live(k->gameObject)) return "Group";
    return "Empty";
}

bool IsUnder(const GameObject& go, const GameObject& root) {
    for (const Transform* t = go.transform; t; t = t->Parent()) if (t->gameObject == &root) return true;
    return false;
}

std::string Num(float v, int places) {
    char buf[48];
    std::snprintf(buf, sizeof buf, "%.*f", places, (double)v);
    std::string s = buf;
    if (s.find('.') != std::string::npos) {
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
    }
    return s == "-0" ? "0" : s;
}

bool IsNatureKind(const std::string& kind) {
    for (const ShapeEntry& e : kNature) if (kind == e.mesh) return true;
    return false;
}

bool IsGround(const GameObject& go, const Bounds& box) {
    if (go.GetComponent<Terrain>() || go.GetComponent<Water>() || go.GetComponent<Foliage>() || go.GetComponent<SplineMesh>()) return true;
    if (box.IsEmpty()) return false;
    const Vec3 size = box.Size();
    return (size.y < 0.6f && size.x + size.z > 6.0f) || (size.x > 40.0f && size.z > 40.0f) ||
           (std::min(size.x, size.z) >= 15.0f && size.y <= std::min(size.x, size.z) * 0.25f);   // a wide flat slab
}

} // namespace detail

using detail::IsUnder;
using detail::KindOf;
using detail::Live;
using detail::Num;

namespace {

bool ContainsNoCase(const std::string& hay, const std::string& needle) {
    return needle.empty() || str::LowerAscii(hay).find(str::LowerAscii(needle)) != std::string::npos;
}
bool Finite(const Vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
bool EndsWith(const std::string& s, const char* tail) {
    const std::string t = tail;
    return s.size() >= t.size() && str::LowerAscii(s.substr(s.size() - t.size())) == t;
}

Kind MeshKind(const ShapeEntry& e, const char* group, const char* shortId = nullptr) {
    Kind k;
    k.id = shortId ? std::string(shortId) : std::string("mesh:") + e.mesh;
    k.label = e.label;
    k.group = group;
    k.mesh = e.mesh;
    const Mesh m = Mesh::FromName(e.mesh);
    m.Bounds(k.min, k.max);
    k.size = k.max - k.min;
    return k;
}

std::vector<Kind> BuildKinds() {
    std::vector<Kind> out;
    // The five short names object.create has always taken stand for the same meshes as their mesh: ids.
    static const char* const kShort[][2] = {{"Cube", "cube"}, {"Sphere", "sphere"}, {"Plane", "plane"}, {"Cylinder", "cylinder"}, {"Pyramid", "pyramid"}};
    for (const ShapeEntry& e : kPrimitives) {
        const char* shortId = nullptr;
        for (const auto& s : kShort) if (std::string(s[0]) == e.mesh) shortId = s[1];
        out.push_back(MeshKind(e, "Shapes", shortId));
    }
    for (const ShapeEntry& e : kNature) out.push_back(MeshKind(e, "Nature"));
    for (const ShapeEntry& e : kProps) out.push_back(MeshKind(e, "Props"));
    for (const ShapeEntry& e : kStructures) out.push_back(MeshKind(e, "Structures"));
    auto plain = [&](const char* id, const char* label, const char* group) {
        Kind k;
        k.id = id; k.label = label; k.group = group;
        out.push_back(std::move(k));
    };
    plain("light:directional", "Directional Light", "Lights");
    plain("light:point", "Point Light", "Lights");
    plain("light:spot", "Spot Light", "Lights");
    plain("empty", "Empty Object", "Empty");
    return out;
}


/// Lights, cameras and empty objects: a place, no size.
bool KindHasNoSize(const GameObject& go) {
    return !go.GetComponent<MeshRenderer>() && !go.GetComponent<Terrain>() && !go.GetComponent<Water>() && !go.GetComponent<Foliage>();
}

void GrowByColliders(const GameObject& go, Bounds& b) {
    if (!go.active) return;
    for (const auto& c : go.Components()) {
        const auto* col = dynamic_cast<const Collider3D*>(c.get());
        if (!col || col->isTrigger) continue;
        Vec3 mn, mx;
        col->WorldAABB(mn, mx);
        if (Finite(mn) && Finite(mx)) b.Encapsulate(Bounds::FromMinMax(mn, mx));
    }
    if (go.transform) for (Transform* k : go.transform->Children()) if (k && Live(k->gameObject)) GrowByColliders(*k->gameObject, b);
}

/// The top-level drawn thing `go` belongs to: the highest parent that is not just a folder of separate things. A
/// parent counts as one thing with its children when it draws or collides itself, or came from a prefab.
bool IsOneThing(const GameObject& go) {
    if (!go.prefabSource.empty()) return true;
    if (go.GetComponent<MeshRenderer>() || go.GetComponent<Terrain>() || go.GetComponent<Water>() || go.GetComponent<Foliage>()) return true;
    for (const auto& c : go.Components()) if (c && dynamic_cast<const Collider3D*>(c.get())) return true;
    return false;
}


GameObject* FindRef(Scene& scene, const std::string& ref) {
    if (ref.empty()) return nullptr;
    GameObject* byName = nullptr;
    for (const auto& up : scene.Objects()) {
        GameObject* g = up.get();
        if (!Live(g)) continue;
        if (g->Guid() == ref || g->Path() == ref) return g;
        if (!byName && g->name == ref) byName = g;
    }
    return byName;
}

/// The things the check looks at: every object that is one thing and has no ancestor that is one.
std::vector<GameObject*> Things(Scene& scene, const GameObject* under) {
    std::vector<GameObject*> out;
    for (const auto& up : scene.Objects()) {
        GameObject* g = up.get();
        if (!Live(g) || !g->ActiveInHierarchy() || !IsOneThing(*g)) continue;
        if (under && !IsUnder(*g, *under)) continue;
        bool inside = false;
        if (g->transform)
            for (const Transform* t = g->transform->Parent(); t && !inside; t = t->Parent())
                if (t->gameObject && IsOneThing(*t->gameObject)) inside = true;
        if (!inside) out.push_back(g);
    }
    return out;
}

/// The ground an object with this box rests on (or should): the first surface below its middle; when there is none
/// (it is buried: every surface is above that), the highest surface over it. Looking only from high above would take a roof
/// for the ground of the chair under it.
GroundHit GroundFor(Scene& scene, GameObject& go, const Bounds& box) {
    const Vec3 p = go.transform ? go.transform->Position() : Vec3{0, 0, 0};
    const float x = box.IsEmpty() ? p.x : box.center.x, z = box.IsEmpty() ? p.z : box.center.z;
    // From its middle, not its top: a thing standing inside another one (two barrels in one place) would take the
    // other's top for its ground and be "fixed" onto it.
    const float mid = box.IsEmpty() ? p.y : box.center.y;
    GroundHit g = GroundAt(scene, x, z, &go, mid);
    if (!g.hit) g = GroundAt(scene, x, z, &go);
    return g;
}


}  // namespace

// ---- Kinds ------------------------------------------------------------------------------------------------------------

const std::vector<Kind>& Kinds() {
    static const std::vector<Kind> kinds = BuildKinds();
    return kinds;
}

const Kind* FindKind(const std::string& id) {
    const std::string want = str::LowerAscii(id);
    for (const Kind& k : Kinds()) {
        if (str::LowerAscii(k.id) == want) return &k;
        if (!k.mesh.empty() && (want == "mesh:" + str::LowerAscii(k.mesh) || want == str::LowerAscii(k.mesh))) return &k;
    }
    return nullptr;
}

// ---- Reading the scene back -------------------------------------------------------------------------------------------

Bounds ObjectBounds(const GameObject& go) {
    Bounds b = Scene::WorldBounds(go, true);
    if (!b.IsEmpty()) return b;
    GrowByColliders(go, b);
    if (!b.IsEmpty() || !go.transform) return b;
    const Vec3 p = go.transform->Position();
    if (const auto* t = go.GetComponent<Terrain>()) {
        float lo = 0, hi = 0;
        t->HeightRange(lo, hi);
        return Bounds::FromMinMax(Vec3{p.x - t->size * 0.5f, p.y + lo, p.z - t->size * 0.5f}, Vec3{p.x + t->size * 0.5f, p.y + hi, p.z + t->size * 0.5f});
    }
    if (const auto* w = go.GetComponent<Water>())
        return Bounds::FromMinMax(Vec3{p.x - w->size * 0.5f, p.y - std::max(0.0f, w->depth), p.z - w->size * 0.5f}, Vec3{p.x + w->size * 0.5f, p.y, p.z + w->size * 0.5f});
    return b;
}

ObjectBrief Describe(GameObject& go) {
    ObjectBrief o;
    o.object = &go;
    o.id = go.Guid();
    o.name = go.name;
    o.path = go.Path();
    o.kind = KindOf(go);
    if (go.transform) {
        const Transform& t = *go.transform;
        o.position = t.Position();
        o.rotation = t.EulerAngles();
        o.scale = t.LossyScale();
        if (t.Parent() && t.Parent()->gameObject) o.parent = t.Parent()->gameObject->name;
        for (Transform* k : t.Children()) if (k && Live(k->gameObject)) ++o.children;
    }
    o.box = ObjectBounds(go);
    return o;
}

ListResult ListObjects(Scene& scene, const ListFilter& f) {
    ListResult out;
    const GameObject* under = f.under.empty() ? nullptr : FindRef(scene, f.under);
    if (!f.under.empty() && !under) return out;
    const std::string wantKind = str::LowerAscii(f.kind);
    const Bounds region = f.useBox ? Bounds::FromMinMax(f.boxMin, f.boxMax) : Bounds();
    Bounds points;
    for (const auto& up : scene.Objects()) {
        GameObject* g = up.get();
        if (!Live(g)) continue;
        if (under && (g == under || !IsUnder(*g, *under))) continue;
        if (f.rootsOnly && g->transform && g->transform->Parent() && g->transform->Parent()->gameObject != under) continue;
        if (!ContainsNoCase(g->name, f.nameContains)) continue;
        if (!wantKind.empty() && str::LowerAscii(KindOf(*g)) != wantKind) continue;
        Bounds box;
        if (f.useBox) {
            box = ObjectBounds(*g);
            const bool touches = box.IsEmpty() ? (g->transform && region.Contains(g->transform->Position())) : region.Intersects(box);
            if (!touches) continue;
        }
        ++out.total;
        const bool onPage = out.total > f.offset && (f.limit == 0 || out.objects.size() < f.limit);
        // The box around every match: the real boxes of this page (each one reads its mesh), the positions of the rest.
        if (onPage && !f.useBox) box = ObjectBounds(*g);
        // Things with a size make the box; a light high above or an empty object far away must not stretch it. Only a
        // scene with nothing sized is framed by its objects' positions.
        if (!box.IsEmpty()) out.box.Encapsulate(box);
        else if (g->transform && KindHasNoSize(*g)) points.Encapsulate(g->transform->Position());
        else if (g->transform) out.box.Encapsulate(g->transform->Position());   // a sized thing off this page: its place stands for it
        if (onPage) {
            ObjectBrief o = Describe(*g);
            out.objects.push_back(std::move(o));
        }
    }
    if (out.box.IsEmpty()) out.box = points;
    return out;
}

// ---- Spatial queries ---------------------------------------------------------------------------------------------------

GroundHit GroundAt(Scene& scene, float x, float z, GameObject* ignore, float fromY) {
    GroundHit out;
    if (!std::isfinite(x) || !std::isfinite(z) || !std::isfinite(fromY)) return out;
    Physics3D::IgnoreHierarchy own(ignore);
    const float reach = std::fabs(fromY) + 5000.0f;
    for (const RaycastHit3D& h : scene.physics3D().RaycastAll(scene, Vec3{x, fromY, z}, Vec3{0.0f, -1.0f, 0.0f}, reach, ignore, Physics3D::kAllLayers, false)) {
        if (!h.hit || !Finite(h.point)) continue;
        if (h.distance < 1e-3f) continue;   // the ray began inside this collider (a thing standing inside another): not ground
        if (ignore && h.gameObject && IsUnder(*h.gameObject, *ignore)) continue;
        const float ny = h.normal.y;
        if (ny < 0.2588f) continue;   // steeper than 75 degrees (cos 75): a wall, not ground
        out.hit = true;
        out.height = h.point.y;
        out.normal = h.normal;
        out.slopeDegrees = std::acos(std::min(1.0f, std::max(-1.0f, ny))) * Mathf::Rad2Deg;
        out.object = h.gameObject;
        break;   // nearest first from above: the highest ground
    }
    // Water over this spot: the highest Water plane that covers (x, z).
    for (const auto& up : scene.Objects()) {
        GameObject* g = up.get();
        if (!Live(g) || !g->ActiveInHierarchy() || !g->transform) continue;
        const auto* w = g->GetComponent<Water>();
        if (!w) continue;
        const Vec3 p = g->transform->Position();
        if (std::fabs(x - p.x) > w->size * 0.5f || std::fabs(z - p.z) > w->size * 0.5f) continue;
        if (out.hit && p.y <= out.height) continue;
        if (!out.underWater || p.y > out.waterHeight) { out.underWater = true; out.waterHeight = p.y; }
    }
    if (!out.hit) out.underWater = false;
    return out;
}

float OverlapDepth(const Bounds& a, const Bounds& b) {
    if (a.IsEmpty() || b.IsEmpty()) return 0.0f;
    const Vec3 amn = a.Min(), amx = a.Max(), bmn = b.Min(), bmx = b.Max();
    const float dx = std::min(amx.x, bmx.x) - std::max(amn.x, bmn.x);
    const float dy = std::min(amx.y, bmx.y) - std::max(amn.y, bmn.y);
    const float dz = std::min(amx.z, bmx.z) - std::max(amn.z, bmn.z);
    if (dx <= 0.0f || dy <= 0.0f || dz <= 0.0f) return 0.0f;
    return std::min(dx, std::min(dy, dz));
}

float Distance(const GameObject& a, const GameObject& b) {
    const Bounds ba = ObjectBounds(a), bb = ObjectBounds(b);
    if (ba.IsEmpty() || bb.IsEmpty()) {
        if (!a.transform || !b.transform) return 0.0f;
        // A thing with no size is a point: the gap from it to the other's box (or point).
        const Vec3 pa = ba.IsEmpty() ? a.transform->Position() : ba.center, pb = bb.IsEmpty() ? b.transform->Position() : bb.center;
        const Vec3 ea = ba.IsEmpty() ? Vec3{0, 0, 0} : ba.extents, eb = bb.IsEmpty() ? Vec3{0, 0, 0} : bb.extents;
        const Vec3 gap{std::max(0.0f, std::fabs(pa.x - pb.x) - ea.x - eb.x), std::max(0.0f, std::fabs(pa.y - pb.y) - ea.y - eb.y), std::max(0.0f, std::fabs(pa.z - pb.z) - ea.z - eb.z)};
        return gap.Magnitude();
    }
    const Vec3 d = ba.center - bb.center;
    const Vec3 gap{std::max(0.0f, std::fabs(d.x) - ba.extents.x - bb.extents.x), std::max(0.0f, std::fabs(d.y) - ba.extents.y - bb.extents.y),
                   std::max(0.0f, std::fabs(d.z) - ba.extents.z - bb.extents.z)};
    return gap.Magnitude();
}

std::vector<GameObject*> ObjectsInBox(Scene& scene, const Vec3& mn, const Vec3& mx) {
    std::vector<GameObject*> out;
    if (!Finite(mn) || !Finite(mx)) return out;
    const Bounds region = Bounds::FromMinMax(mn, mx);
    for (GameObject* g : Things(scene, nullptr)) {
        const Bounds b = ObjectBounds(*g);
        if (!b.IsEmpty() && region.Intersects(b)) out.push_back(g);
    }
    return out;
}

// ---- Placing -----------------------------------------------------------------------------------------------------------

std::string CheckItem(const PlaceItem& it) {
    if (!Finite(it.position) || !Finite(it.rotation) || !Finite(it.scale)) return "a number is not finite";
    if (it.position.Magnitude() > 1000000.0f) return "the position is further than 1,000,000 from the origin";
    for (float s : {it.scale.x, it.scale.y, it.scale.z})
        if (!(std::fabs(s) >= 0.0001f) || std::fabs(s) > 10000.0f) return "a scale must be between 0.0001 and 10000 (it is " + Num(s, 5) + ")";
    if (it.hasColor && !(std::isfinite(it.color.r) && std::isfinite(it.color.g) && std::isfinite(it.color.b) && std::isfinite(it.color.a))) return "the colour is not finite";
    if (EndsWith(it.kind, ".okayprefab")) return std::string();
    if (FindKind(it.kind)) return std::string();
    // A near miss gets a hint: the kind whose name contains, or is contained in, what was asked for.
    std::string want = str::LowerAscii(it.kind);
    if (want.rfind("mesh:", 0) == 0) want = want.substr(5);
    for (const Kind& k : Kinds()) {
        const std::string l = str::LowerAscii(k.mesh.empty() ? k.id : k.mesh);
        if (!want.empty() && (l.find(want) != std::string::npos || want.find(l) != std::string::npos))
            return "there is no kind '" + it.kind + "' (did you mean " + k.id + "?)";
    }
    return "there is no kind '" + it.kind + "'";
}

GameObject* MakeShape(Scene& scene, const std::string& mesh, const std::string& name, bool collider) {
    const Kind* k = FindKind(mesh);
    if (!k || k->mesh.empty()) return nullptr;
    GameObject* go = scene.CreateGameObject(name.empty() ? k->mesh : name);
    if (!go) return nullptr;
    auto* mr = go->AddComponent<MeshRenderer>();
    mr->mesh = Mesh::FromName(k->mesh);
    mr->color = Color::FromBytes(200, 200, 205);   // the editor's neutral grey for a new shape
    if (collider && !go->GetComponent<Collider3D>()) {
        auto* bc = go->AddComponent<BoxCollider3D>();
        bc->autoFit = true;
        FitColliders(go);
    }
    return go;
}

bool SnapToGround(Scene& scene, GameObject& go, float lift) {
    if (!go.transform || !std::isfinite(lift)) return false;
    const Bounds b = ObjectBounds(go);
    const Vec3 p = go.transform->Position();
    const float cx = b.IsEmpty() ? p.x : b.center.x, cz = b.IsEmpty() ? p.z : b.center.z;
    const float bottom = b.IsEmpty() ? p.y : b.Min().y;
    (void)cx; (void)cz;
    const GroundHit g = GroundFor(scene, go, b);
    if (!g.hit) return false;
    go.transform->SetPosition(Vec3{p.x, p.y + (g.height + lift - bottom), p.z});
    return true;
}

PlaceResult Place(Scene& scene, const std::vector<PlaceItem>& items) {
    PlaceResult out;
    out.objects.reserve(items.size());
    for (std::size_t i = 0; i < items.size(); ++i) {
        const PlaceItem& it = items[i];
        auto fail = [&](const std::string& why) {
            out.objects.push_back(nullptr);
            out.errors.push_back("item " + std::to_string(i) + ": " + why);
        };
        const std::string bad = CheckItem(it);
        if (!bad.empty()) { fail(bad); continue; }
        GameObject* go = nullptr;
        if (EndsWith(it.kind, ".okayprefab")) {
            std::string why;
            go = SceneSerializer::InstantiateFromFile(scene, it.kind, &why);
            if (!go) { fail(why.empty() ? "the prefab could not be read: " + it.kind : why); continue; }
            if (!it.name.empty()) go->name = it.name;
        } else {
            const Kind& k = *FindKind(it.kind);
            if (!k.mesh.empty()) {
                go = MakeShape(scene, k.mesh, it.name, it.collider);
            } else {
                go = scene.CreateGameObject(it.name.empty() ? k.label : it.name);
                if (go && k.group == "Lights") {
                    auto* l = go->AddComponent<Light>();
                    l->type = k.id == "light:point" ? Light::Type::Point : k.id == "light:spot" ? Light::Type::Spot : Light::Type::Directional;
                }
            }
            if (!go) { fail("the object could not be made"); continue; }
        }
        if (Transform* t = go->transform) {
            if (it.parent && it.parent->transform) t->SetParent(it.parent->transform, false);
            t->localScale = it.scale;
            t->SetEulerAngles(it.rotation);
            t->SetPosition(it.position);
            if (auto* box = go->GetComponent<BoxCollider3D>(); box && box->autoFit) FitColliders(go);
            if (it.onGround) {
                // position.y is the lift above the ground here; with no ground under it the object stays at that height.
                t->SetPosition(Vec3{it.position.x, 0.0f, it.position.z});
                if (!SnapToGround(scene, *go, it.position.y)) {
                    const Bounds b = ObjectBounds(*go);
                    const float bottom = b.IsEmpty() ? 0.0f : b.Min().y;
                    t->SetPosition(Vec3{it.position.x, it.position.y - bottom, it.position.z});
                }
            }
        }
        if (it.hasColor) {
            if (auto* mr = go->GetComponent<MeshRenderer>()) mr->color = it.color;
            else if (auto* l = go->GetComponent<Light>()) l->color = it.color;
        }
        out.objects.push_back(go);
    }
    return out;
}

// ---- Vegetation --------------------------------------------------------------------------------------------------------

GameObject* ScatterLayer(GameObject& terrain, const std::string& mesh) {
    if (!terrain.transform) return nullptr;
    const std::string name = "Scatter " + mesh;
    for (Transform* ch : terrain.transform->Children())
        if (ch && Live(ch->gameObject) && ch->gameObject->name == name && ch->gameObject->GetComponent<Foliage>()) return ch->gameObject;
    return nullptr;
}

ScatterResult Scatter(Scene& scene, GameObject& terrain, const ScatterOptions& o) {
    ScatterResult out;
    auto* t = terrain.GetComponent<Terrain>();
    if (!t || !terrain.transform) { out.error = "'" + terrain.name + "' has no Terrain"; return out; }
    bool nature = false;
    for (const ShapeEntry& e : kNature) nature |= o.mesh == e.mesh;
    if (!nature) { out.error = "'" + o.mesh + "' is not a nature shape (Tree, Pine, PalmTree, DeadTree, Bush, Rock, Mushroom, Cactus, Crystal)"; return out; }
    if (o.count < 1 || o.count > 20000) { out.error = "count must be 1 to 20000"; return out; }
    if (!(o.minScale > 0.0f) || !(o.maxScale >= o.minScale) || !(o.maxScale <= 100.0f)) { out.error = "the scales must be above 0, at most 100, and minScale not above maxScale"; return out; }
    if (!(o.maxSlope >= 0.0f && o.maxSlope <= 90.0f) || !std::isfinite(o.minHeight) || !std::isfinite(o.maxHeight) || o.minHeight > o.maxHeight) {
        out.error = "maxSlope must be 0 to 90 degrees and minHeight not above maxHeight";
        return out;
    }
    GameObject* layer = ScatterLayer(terrain, o.mesh);
    if (!layer) {
        layer = scene.CreateGameObject("Scatter " + o.mesh);
        layer->transform->SetParent(terrain.transform, false);
        layer->AddComponent<Foliage>()->mesh = o.mesh;
    }
    auto* f = layer->GetComponent<Foliage>();
    f->minScale = o.minScale; f->maxScale = o.maxScale; f->maxSlope = o.maxSlope;
    f->minHeight = o.minHeight; f->maxHeight = o.maxHeight;
    if (o.keepOut.size() > 1000) { out.error = "give at most 1000 keep-out areas"; return out; }
    for (const Bounds& b : o.keepOut) if (!Finite(b.center) || !Finite(b.extents)) { out.error = "a keep-out area is not finite"; return out; }
    const std::size_t before = f->instances.size();
    out.planted = f->ScatterOnTerrain(*t, o.count, o.seed);
    // Keep-out: what was just planted on a road, in or beside a building, under water or in a given area goes again.
    std::vector<detail::RoadLine> roads;
    if (o.avoidRoads) roads = detail::CollectRoads(scene);
    std::vector<Bounds> blocked;
    if (o.avoidBuildings)
        for (GameObject* g : Things(scene, nullptr)) {
            if (g == &terrain || IsUnder(*g, terrain)) continue;
            const Bounds b = ObjectBounds(*g);
            if (b.IsEmpty() || detail::IsGround(*g, b)) continue;
            const Vec3 size = b.Size();
            bool structure = size.x * size.z > 12.0f && size.y > 2.0f;
            for (const ShapeEntry& e : kStructures) structure |= KindOf(*g) == e.mesh;
            if (structure) blocked.push_back(Bounds::FromMinMax(b.Min() - Vec3{1.5f, 0.0f, 1.5f}, b.Max() + Vec3{1.5f, 0.0f, 1.5f}));
        }
    auto inArea = [](const Bounds& b, const Vec3& p) { return p.x >= b.Min().x && p.x <= b.Max().x && p.z >= b.Min().z && p.z <= b.Max().z; };
    std::vector<FoliageInstance> keep(f->instances.begin(), f->instances.begin() + (std::ptrdiff_t)std::min(before, f->instances.size()));
    for (std::size_t i = before; i < f->instances.size(); ++i) {
        const Vec3 p = layer->transform->TransformPoint(f->instances[i].position);
        bool out_ = false;
        for (const Bounds& b : o.keepOut) if (inArea(b, p)) { out_ = true; break; }
        for (std::size_t k = 0; !out_ && k < blocked.size(); ++k) out_ = inArea(blocked[k], p);
        for (std::size_t k = 0; !out_ && k < roads.size(); ++k)
            out_ = inArea(Bounds::FromMinMax(roads[k].box.Min() - Vec3{1, 0, 1}, roads[k].box.Max() + Vec3{1, 0, 1}), p) && detail::DistanceToRoad(roads[k], p.x, p.z) < roads[k].halfWidth + 1.0f;
        if (!out_ && o.avoidWater) {
            const GroundHit g = GroundAt(scene, p.x, p.z);
            out_ = g.hit && g.underWater && g.waterHeight > p.y + 0.05f;
        }
        if (out_) ++out.keptOut;
        else keep.push_back(f->instances[i]);
    }
    if (out.keptOut > 0) {
        f->instances = std::move(keep);
        out.planted -= out.keptOut;
        f->MarkAllDirty();
    }
    f->EnsureBuilt();
    out.layer = layer;
    out.total = f->Count();
    return out;
}

// ---- Checking ----------------------------------------------------------------------------------------------------------

const char* ProblemName(Problem p) {
    switch (p) {
        case Problem::Floating: return "floating";
        case Problem::Sunk: return "sunk";
        case Problem::Overlap: return "overlap";
        case Problem::SteepSlope: return "steep_slope";
        case Problem::UnderWater: return "under_water";
        case Problem::NoGround: return "no_ground";
        case Problem::FarAway: return "far_away";
        case Problem::OnRoad: return "on_road";
    }
    return "floating";
}

CheckReport Check(Scene& scene, const CheckOptions& opt) {
    CheckReport rep;
    const GameObject* under = opt.under.empty() ? nullptr : FindRef(scene, opt.under);
    if (!opt.under.empty() && !under) return rep;
    struct Thing { GameObject* go; Bounds box; Bounds core; bool ground; bool structure; bool plant; };
    std::vector<Thing> things;
    for (GameObject* g : Things(scene, nullptr)) {
        Thing t{g, ObjectBounds(*g), Bounds(), false, false, false};
        if (t.box.IsEmpty()) continue;
        t.core = t.box;
        const Vec3 size = t.box.Size();
        // The ground itself: a terrain, water, a road, or anything wide and flat (a floor) is stood on, not checked.
        t.ground = detail::IsGround(*g, t.box);
        const std::string kind = KindOf(*g);
        for (const ShapeEntry& e : kStructures) if (kind == e.mesh) t.structure = true;
        // A plant's box is its crown; crowns of neighbours may touch. What must not share a place is the trunk: the
        // middle third of the box.
        t.plant = detail::IsNatureKind(kind);
        if (t.plant) { t.core.extents.x *= 0.35f; t.core.extents.z *= 0.35f; }
        if (size.x * size.z > 12.0f && size.y > 2.0f) t.structure = true;   // anything house-sized
        things.push_back(t);
    }
    auto add = [&](Issue i) {
        ++rep.counts[(int)i.problem];
        if (rep.issues.size() < opt.maxIssues) rep.issues.push_back(std::move(i));
    };
    const bool haveGround = std::any_of(things.begin(), things.end(), [](const Thing& t) { return t.ground; });
    const std::vector<detail::RoadLine> roads = detail::CollectRoads(scene);
    for (const Thing& t : things) {
        if (t.ground) continue;
        if (under && !IsUnder(*t.go, *under)) continue;
        ++rep.checked;
        const std::string name = "'" + t.go->name + "'";
        if (!Finite(t.box.center) || t.box.center.Magnitude() > opt.farAway) {
            add({Problem::FarAway, t.go, nullptr, t.box.center.Magnitude(), false, name + " is " + Num(t.box.center.Magnitude(), 0) + " m from the origin."});
            continue;
        }
        const float bottom = t.box.Min().y, height = t.box.Size().y;
        const GroundHit g = GroundFor(scene, *t.go, t.box);
        if (!g.hit) {
            if (haveGround) add({Problem::NoGround, t.go, nullptr, 0.0f, false, name + " has no ground under it (it is past the edge of the terrain or floor)."});
        } else {
            const float gap = bottom - g.height;
            if (gap > opt.floatTolerance) {
                add({Problem::Floating, t.go, g.object, gap, true, name + " floats " + Num(gap) + " m above the ground."});
            } else if (-gap > opt.sinkTolerance && -gap > std::min(height * 0.25f, 1.0f)) {
                add({Problem::Sunk, t.go, g.object, -gap, true, name + " is sunk " + Num(-gap) + " m into the ground."});
            }
            if (t.structure && g.slopeDegrees > opt.maxSlopeDegrees)
                add({Problem::SteepSlope, t.go, g.object, g.slopeDegrees, false, name + " stands on a " + Num(g.slopeDegrees, 0) + " degree slope: move it to flatter ground or flatten the ground under it."});
            if (g.underWater && g.waterHeight - bottom > 0.3f)
                add({Problem::UnderWater, t.go, nullptr, g.waterHeight - bottom, false, name + " stands " + Num(g.waterHeight - bottom) + " m under water: move it to dry ground."});
        }
        // A tree or a building on a road or path: its trunk (or most of its footprint) is inside the road's width, at
        // the road's height (a bridge over it is fine). Props (a cart, a bench) may stand on a road.
        if (t.plant || t.structure) {
            const float reach = std::min(t.core.extents.x, t.core.extents.z) * 0.7f;
            for (const detail::RoadLine& line : roads) {
                Vec3 at;
                const float d = detail::DistanceToRoad(line, t.core.center.x, t.core.center.z, &at);
                if (d > line.halfWidth + reach || std::fabs(bottom - at.y) > 3.0f) continue;
                add({Problem::OnRoad, t.go, line.road, std::max(0.0f, line.halfWidth + reach - d), false,
                     name + " stands on the road '" + line.road->name + "': move it " + Num(line.halfWidth + reach - d + 0.5f, 1) + " m off to the side."});
                break;
            }
        }
    }
    // Overlaps: every pair once, sorted along x so far-apart things are never compared.
    std::vector<const Thing*> solid;
    for (const Thing& t : things) if (!t.ground) solid.push_back(&t);
    std::sort(solid.begin(), solid.end(), [](const Thing* a, const Thing* b) { return a->box.Min().x < b->box.Min().x; });
    for (std::size_t i = 0; i < solid.size(); ++i) {
        const Thing& a = *solid[i];
        for (std::size_t k = i + 1; k < solid.size(); ++k) {
            const Thing& b = *solid[k];
            if (b.box.Min().x > a.box.Max().x) break;
            if (under && !IsUnder(*a.go, *under) && !IsUnder(*b.go, *under)) continue;
            const float depth = OverlapDepth(a.core, b.core);
            const Vec3 sa = a.core.Size(), sb = b.core.Size();
            const float smaller = std::min(std::min(sa.x, std::min(sa.y, sa.z)), std::min(sb.x, std::min(sb.y, sb.z)));
            if (depth <= opt.overlapTolerance || depth < smaller * 0.25f) continue;
            add({Problem::Overlap, a.go, b.go, depth, false, "'" + a.go->name + "' and '" + b.go->name + "' are " + Num(depth) + " m inside each other: move one of them."});
        }
    }
    return rep;
}

int Fix(Scene& scene, const CheckReport& report) {
    int moved = 0;
    std::vector<GameObject*> done;
    for (const Issue& i : report.issues) {
        if (!i.fixable || !Live(i.object) || std::find(done.begin(), done.end(), i.object) != done.end()) continue;
        done.push_back(i.object);
        if (SnapToGround(scene, *i.object)) ++moved;
    }
    return moved;
}

// ---- Views -------------------------------------------------------------------------------------------------------------

bool ViewAngles(const std::string& preset, float& yaw, float& pitch) {
    const std::string p = str::LowerAscii(preset);
    if (p == "top") { yaw = 0.0f; pitch = 89.0f; return true; }
    if (p == "front") { yaw = 0.0f; pitch = 10.0f; return true; }
    if (p == "back") { yaw = 180.0f; pitch = 10.0f; return true; }
    if (p == "left") { yaw = -90.0f; pitch = 10.0f; return true; }
    if (p == "right") { yaw = 90.0f; pitch = 10.0f; return true; }
    if (p == "corner" || p.empty()) { yaw = 45.0f; pitch = 35.0f; return true; }
    if (p == "low") { yaw = 30.0f; pitch = 8.0f; return true; }
    return false;
}

View FrameView(const Bounds& box, float yaw, float pitch, float fovDegrees, float aspect) {
    View v;
    if (!std::isfinite(yaw)) yaw = 45.0f;
    if (!std::isfinite(pitch)) pitch = 35.0f;
    pitch = std::min(89.0f, std::max(-89.0f, pitch));
    if (!(fovDegrees >= 5.0f && fovDegrees <= 150.0f)) fovDegrees = 60.0f;
    if (!(aspect > 0.05f && aspect < 20.0f)) aspect = 16.0f / 9.0f;
    const Vec3 c = box.IsEmpty() || !Finite(box.center) ? Vec3{0, 0, 0} : box.center;
    Vec3 half = box.IsEmpty() || !Finite(box.extents) ? Vec3{5, 5, 5} : box.extents;
    for (float* h : {&half.x, &half.y, &half.z}) *h = std::min(1.0e6f, std::max(0.02f, *h));   // 2 cm: a mug or a coin still fills the picture
    const float vHalf = fovDegrees * 0.5f * Mathf::Deg2Rad;
    const float tanV = std::tan(vHalf), tanH = tanV * aspect;
    const float yr = yaw * Mathf::Deg2Rad, pr = pitch * Mathf::Deg2Rad;
    const Vec3 dir{std::cos(pr) * std::sin(yr), std::sin(pr), std::cos(pr) * std::cos(yr)};   // from the target to the eye: the Scene view's own orbit convention
    // The camera's right and up for this direction, then the distance at which each of the box's eight corners is
    // inside both fields of view: a corner `along` towards the eye and `side` / `rise` off the axis needs
    // along + side / tan(half the horizontal view) (and the same with rise). A flat level seen from above then fills
    // the picture, where its bounding sphere would leave it small in the middle.
    Vec3 right = Vec3{dir.z, 0.0f, -dir.x};
    const float rl = right.Magnitude();
    right = rl > 1e-4f ? right * (1.0f / rl) : Vec3{1, 0, 0};
    const Vec3 up{right.y * dir.z - right.z * dir.y, right.z * dir.x - right.x * dir.z, right.x * dir.y - right.y * dir.x};
    float dist = 0.05f;
    for (int i = 0; i < 8; ++i) {
        const Vec3 p{(i & 1) ? half.x : -half.x, (i & 2) ? half.y : -half.y, (i & 4) ? half.z : -half.z};
        const float along = Vec3::Dot(p, dir), side = std::fabs(Vec3::Dot(p, right)), rise = std::fabs(Vec3::Dot(p, up));
        dist = std::max(dist, along + std::max(side / tanH, rise / tanV));
    }
    dist *= 1.06f;
    v.target = c;
    v.eye = c + dir * dist;
    v.distance = dist;
    v.yawDegrees = yaw;
    v.pitchDegrees = pitch;
    return v;
}

View ViewFromEye(const Vec3& eye, const Vec3& target) {
    View v;
    v.eye = eye;
    v.target = target;
    const Vec3 d = eye - target;
    const float len = d.Magnitude();
    v.distance = len;
    if (len > 1e-5f && std::isfinite(len)) {
        v.pitchDegrees = std::asin(std::min(1.0f, std::max(-1.0f, d.y / len))) * Mathf::Rad2Deg;
        v.yawDegrees = std::atan2(d.x, d.z) * Mathf::Rad2Deg;
    }
    return v;
}

}  // namespace okay::world
