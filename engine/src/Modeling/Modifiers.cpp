#include <chrono>
#include "okay/Modeling/Modifiers.hpp"
#include "okay/Modeling/Measure.hpp"
#include "okay/Modeling/PolyMesh.hpp"
#include "okay/Modeling/PolyOps.hpp"
#include "okay/Components/MeshRenderer.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/Transform.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>

namespace okay {

const char* MeshModifier::TypeName(Type t) {
    switch (t) {
        case Type::Mirror:      return "Mirror";
        case Type::Array:       return "Array";
        case Type::Subdivision: return "Subdivision Surface";
        case Type::Solidify:    return "Solidify";
        case Type::Bevel:       return "Bevel";
        case Type::Boolean:     return "Boolean";
        case Type::Decimate:    return "Decimate";
        case Type::Displace:    return "Displace";
        case Type::CurveArray:  return "Array Along Curve";
        case Type::Weld:        return "Weld";
        case Type::Smooth:      return "Smooth";
        case Type::Shrinkwrap:  return "Shrink Wrap";
        case Type::Lattice:     return "Lattice";
        case Type::WeightedNormals: return "Weighted Normals";
        case Type::UVProject:   return "UV Project";
        case Type::Triangulate: return "Triangulate";
        case Type::EdgeSplit:   return "Edge Split";
        default:                return "?";
    }
}

bool SameModifiers(const std::vector<MeshModifier>& a, const std::vector<MeshModifier>& b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        const MeshModifier& x = a[i];
        const MeshModifier& y = b[i];
        if (x.type != y.type || x.enabled != y.enabled || x.showInEditMode != y.showInEditMode ||
            x.mirrorX != y.mirrorX || x.mirrorY != y.mirrorY || x.mirrorZ != y.mirrorZ || x.mirrorMerge != y.mirrorMerge ||
            x.count != y.count || x.relative != y.relative ||
            x.offset.x != y.offset.x || x.offset.y != y.offset.y || x.offset.z != y.offset.z ||
            x.levels != y.levels || x.smoothShading != y.smoothShading || x.thickness != y.thickness ||
            x.width != y.width || x.segments != y.segments || x.angle != y.angle ||
            x.target != y.target || x.boolOp != y.boolOp || x.voxel != y.voxel || x.cellSize != y.cellSize ||
            x.strength != y.strength || x.frequency != y.frequency || x.seed != y.seed ||
            x.align != y.align || x.useBevelWeights != y.useBevelWeights || x.path.size() != y.path.size() ||
            x.distance != y.distance || x.iterations != y.iterations || x.factor != y.factor || x.mode != y.mode || x.parts != y.parts ||
            !std::equal(x.path.begin(), x.path.end(), y.path.begin(), [](const Vec3& a, const Vec3& b) { return a.x == b.x && a.y == b.y && a.z == b.z; }))
            return false;
    }
    return true;
}

MeshModifier MeshModifier::Make(Type t) {
    MeshModifier m;
    m.type = t;
    if (t == Type::CurveArray) {
        m.count = 8;
        m.path = {{0, 0, 0}, {1, 0.6f, 0}, {2, 0.9f, 0}, {3, 0.6f, 0}, {4, 0, 0}};
    }
    if (t == Type::Lattice) { m.path.assign(8, Vec3{0, 0, 0}); m.factor = 1.0f; }
    if (t == Type::Shrinkwrap) { m.distance = 0.0f; m.factor = 1.0f; }
    if (t == Type::WeightedNormals) m.factor = 1.0f;
    if (t == Type::UVProject) { m.factor = 1.0f; m.levels = 1; }
    if (t == Type::Smooth) m.iterations = 5;
    return m;
}

namespace {

// polyFace must stay one entry per triangle; drop it when an operation broke that,
// so PolyMesh::FromMesh falls back to recovering quads instead of misreading it.
void SyncPolyFace(Mesh& m) {
    if (!m.polyFace.empty() && (int)m.polyFace.size() != m.TriangleCount()) m.polyFace.clear();
}

Mesh ViaPoly(const Mesh& in, const std::function<bool(modeling::PolyMesh&, std::string*)>& op,
             std::string* error, bool& ok) {
    modeling::PolyMesh pm = modeling::PolyMesh::FromMesh(in);
    ok = op(pm, error);
    if (!ok) return in;
    Mesh out = pm.ToMesh();
    out.name = in.name;
    return out;
}

// The Array and Curve Array modifiers share Mesh::Array's limit (Mesh::CopiesFit): the copies together stay
// inside the triangle budget and the vertex limit. False, with the reason, when they would not.
bool CopiesAllowed(const Mesh& in, int count, std::string* error) {
    if (in.CopiesFit(count)) return true;
    if (error) *error = "Too many triangles for that many copies (" + std::to_string((long long)in.TriangleCount() * count) + ")";
    return false;
}

// Copies of `in` side by side; polyFace ids are offset per copy so polygons survive.
Mesh ArrayCopies(const Mesh& in, int count, const Vec3& step) {
    Mesh out = in;
    const bool pf = (int)in.polyFace.size() == in.TriangleCount() && !in.polyFace.empty();
    int maxId = 0;
    if (pf) for (int id : in.polyFace) maxId = std::max(maxId, id);
    const bool uv = in.uvs.size() == in.vertices.size();
    const bool nrm = in.normals.size() == in.vertices.size();
    const bool fc = in.triColors.size() * 3 == in.triangles.size() && !in.triColors.empty();
    const bool sl = in.HasSlots();
    for (int c = 1; c < count; ++c) {
        const int base = (int)out.vertices.size();
        for (const Vec3& v : in.vertices) out.vertices.push_back(v + step * (float)c);
        if (uv) out.uvs.insert(out.uvs.end(), in.uvs.begin(), in.uvs.end());
        if (in.HasVertexColors()) out.vertexColors.insert(out.vertexColors.end(), in.vertexColors.begin(), in.vertexColors.end());
        if (nrm) out.normals.insert(out.normals.end(), in.normals.begin(), in.normals.end());
        for (int t : in.triangles) out.triangles.push_back(t + base);
        if (fc) out.triColors.insert(out.triColors.end(), in.triColors.begin(), in.triColors.end());
        if (sl) out.triSlot.insert(out.triSlot.end(), in.triSlot.begin(), in.triSlot.end());   // every copy keeps its material slots
        if (in.HasParts()) out.triPart.insert(out.triPart.end(), in.triPart.begin(), in.triPart.end());   // and its parts
        if (pf) for (int id : in.polyFace) out.polyFace.push_back(id + c * (maxId + 1));
    }
    if (!uv) out.uvs.clear();
    if (!sl) out.triSlot.clear();
    if (!nrm) out.normals.clear();
    if (!fc) out.triColors.clear();
    SyncPolyFace(out);
    return out;
}

// Copies of `in`, copy c moved and turned by xf(c); polyFace ids are offset per copy.
template <class Xf> Mesh CopiesWith(const Mesh& in, int count, Xf xf) {
    Mesh out;
    out.name = in.name;
    const bool pf = (int)in.polyFace.size() == in.TriangleCount() && !in.polyFace.empty();
    int maxId = 0;
    if (pf) for (int id : in.polyFace) maxId = std::max(maxId, id);
    const bool uv = in.uvs.size() == in.vertices.size();
    const bool nrm = in.normals.size() == in.vertices.size();
    const bool fc = in.triColors.size() * 3 == in.triangles.size() && !in.triColors.empty();
    const bool sl = in.HasSlots();
    for (int c = 0; c < count; ++c) {
        const int base = (int)out.vertices.size();
        Vec3 pos; Quat rot;
        xf(c, pos, rot);
        for (const Vec3& v : in.vertices) out.vertices.push_back(pos + rot * v);
        if (uv) out.uvs.insert(out.uvs.end(), in.uvs.begin(), in.uvs.end());
        if (nrm) for (const Vec3& n : in.normals) out.normals.push_back(rot * n);
        if (in.HasVertexColors()) out.vertexColors.insert(out.vertexColors.end(), in.vertexColors.begin(), in.vertexColors.end());
        for (int t : in.triangles) out.triangles.push_back(t + base);
        if (fc) out.triColors.insert(out.triColors.end(), in.triColors.begin(), in.triColors.end());
        if (sl) out.triSlot.insert(out.triSlot.end(), in.triSlot.begin(), in.triSlot.end());
        if (in.HasParts()) out.triPart.insert(out.triPart.end(), in.triPart.begin(), in.triPart.end());
        if (pf) for (int id : in.polyFace) out.polyFace.push_back(id + c * (maxId + 1));
    }
    out.slotColors = in.slotColors;
    out.partNames = in.partNames;
    if (!sl) out.triSlot.clear();
    SyncPolyFace(out);
    return out;
}

const MeshRenderer* FindTarget(const ModifierContext& ctx, const std::string& name) {
    if (!ctx.scene || name.empty()) return nullptr;
    for (const auto& go : ctx.scene->Objects()) {
        if (!go || go.get() == ctx.owner || go->name != name) continue;
        if (auto* mr = go->GetComponent<MeshRenderer>()) return mr;
    }
    return nullptr;
}

// Target placement in the owner's local space.
Mat4 TargetToOwner(const ModifierContext& ctx, const MeshRenderer* tmr) {
    Mat4 ownerW = (ctx.owner && ctx.owner->transform) ? ctx.owner->transform->LocalToWorldMatrix() : Mat4::Identity();
    Mat4 targetW = tmr->gameObject && tmr->gameObject->transform ? tmr->gameObject->transform->LocalToWorldMatrix()
                                                                 : Mat4::Identity();
    return ownerW.Inverse() * targetW;
}

// Runs every frame per stack over the whole base mesh, so it mixes 8 bytes a step.
void HashBytes(std::uint64_t& h, const void* data, std::size_t n) {
    const unsigned char* p = (const unsigned char*)data;
    std::size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        std::uint64_t k;
        std::memcpy(&k, p + i, 8);
        k *= 0x9E3779B97F4A7C15ull; k ^= k >> 29;
        h = (h ^ k) * 1099511628211ull;
    }
    for (; i < n; ++i) { h ^= p[i]; h *= 1099511628211ull; }
}
void HashMesh(std::uint64_t& h, const Mesh& m) {
    std::size_t nv = m.vertices.size(), nt = m.triangles.size();
    HashBytes(h, &nv, sizeof nv); HashBytes(h, &nt, sizeof nt);
    if (nv) HashBytes(h, m.vertices.data(), nv * sizeof(Vec3));
    if (nt) HashBytes(h, m.triangles.data(), nt * sizeof(int));
    if (!m.uvs.empty()) HashBytes(h, m.uvs.data(), m.uvs.size() * sizeof(m.uvs[0]));
    if (!m.polyFace.empty()) HashBytes(h, m.polyFace.data(), m.polyFace.size() * sizeof(int));
    if (!m.cornerUVs.empty()) HashBytes(h, m.cornerUVs.data(), m.cornerUVs.size() * sizeof(m.cornerUVs[0]));
    if (!m.triColors.empty()) HashBytes(h, m.triColors.data(), m.triColors.size() * sizeof(m.triColors[0]));
    for (const EdgeCrease& c : m.bevelWeights) { const int ab[2] = {c.a, c.b}; HashBytes(h, ab, sizeof ab); HashBytes(h, &c.w, sizeof c.w); }
    for (const EdgeCrease& c : m.creases) { const int ab[2] = {c.a, c.b}; HashBytes(h, ab, sizeof ab); HashBytes(h, &c.w, sizeof c.w); }
    if (!m.vertexColors.empty()) HashBytes(h, m.vertexColors.data(), m.vertexColors.size() * sizeof(m.vertexColors[0]));
    if (!m.triSlot.empty()) HashBytes(h, m.triSlot.data(), m.triSlot.size() * sizeof(int));
    if (!m.slotColors.empty()) HashBytes(h, m.slotColors.data(), m.slotColors.size() * sizeof(m.slotColors[0]));
    if (!m.triPart.empty()) HashBytes(h, m.triPart.data(), m.triPart.size() * sizeof(int));
    std::size_t nn = m.normals.size(); HashBytes(h, &nn, sizeof nn);
}

} // namespace

static bool ApplyModifierImpl(const Mesh& in, const MeshModifier& mod, const ModifierContext& ctx,
                              Mesh& out, std::string* error);

// ---- Helpers of the deforming modifiers (Smooth, Shrink Wrap, Lattice) ----
namespace {

// The corners a modifier limited to parts may move: those of faces in a named part (or under it). Empty `parts`: all.
std::vector<char> CornersInParts(const Mesh& m, const std::string& parts) {
    std::vector<char> on(m.vertices.size(), parts.empty() ? 1 : 0);
    if (parts.empty() || !m.HasParts()) return on;
    std::vector<std::string> names;
    std::size_t from = 0;
    while (from <= parts.size()) {
        std::size_t to = parts.find(',', from);
        if (to == std::string::npos) to = parts.size();
        std::string n = parts.substr(from, to - from);
        while (!n.empty() && n.front() == ' ') n.erase(n.begin());
        while (!n.empty() && n.back() == ' ') n.pop_back();
        if (!n.empty()) names.push_back(n);
        from = to + 1;
    }
    std::vector<char> partOn(m.partNames.size(), 0);
    for (std::size_t p = 0; p < m.partNames.size(); ++p)
        for (const std::string& n : names) {
            const std::string& id = m.partNames[p];
            if (id == n || (id.size() > n.size() && id.compare(0, n.size(), n) == 0 && id[n.size()] == '/')) partOn[p] = 1;
        }
    for (int t = 0; t < m.TriangleCount(); ++t) {
        const int p = m.triPart[(std::size_t)t];
        if (p >= 0 && p < (int)partOn.size() && partOn[(std::size_t)p])
            for (int k = 0; k < 3; ++k) on[(std::size_t)m.triangles[(std::size_t)t * 3 + k]] = 1;
    }
    return on;
}

// Normals from the faces round each corner, each face counted by its area to the power `power` (1 = by area, more =
// the big faces win, so a bevelled box's flat sides stay flat), smooth inside `angle` and split across sharper edges.
void WeightedNormals(Mesh& m, float angle, float power) {
    m.ComputeAutoSmoothNormals(angle);   // splits the corners into smoothing groups (one vertex per group)
    const int nt = m.TriangleCount();
    std::vector<Vec3> sum(m.vertices.size(), Vec3{0, 0, 0});
    for (int t = 0; t < nt; ++t) {
        const int i0 = m.triangles[(std::size_t)t * 3], i1 = m.triangles[(std::size_t)t * 3 + 1], i2 = m.triangles[(std::size_t)t * 3 + 2];
        const Vec3 n = Vec3::Cross(m.vertices[(std::size_t)i1] - m.vertices[(std::size_t)i0], m.vertices[(std::size_t)i2] - m.vertices[(std::size_t)i0]);
        const float twice = n.Magnitude();
        if (twice < 1e-12f) continue;
        const Vec3 w = n * (std::pow(twice * 0.5f, power) / twice);
        for (int k = 0; k < 3; ++k) sum[(std::size_t)m.triangles[(std::size_t)t * 3 + k]] += w;
    }
    m.normals.resize(m.vertices.size());
    for (std::size_t v = 0; v < sum.size(); ++v) if (sum[v].SqrMagnitude() > 1e-24f) m.normals[v] = sum[v].Normalized();
}
} // namespace

bool ApplyModifier(const Mesh& in, const MeshModifier& mod, const ModifierContext& ctx,
                   Mesh& out, std::string* error) {
    const bool ok = ApplyModifierImpl(in, mod, ctx, out, error);
    // Whatever list the modifier left at the wrong size (UVs, vertex colours, slots, face colours) is rebuilt from the input.
    if (ok && (in.HasUVs() || in.HasVertexColors() || in.HasSlots() || in.HasFaceColors() || in.HasCornerUVs() || in.HasParts() || !in.seams.empty())) out.InheritAttributes(in);
    return ok;
}

static bool ApplyModifierImpl(const Mesh& in, const MeshModifier& mod, const ModifierContext& ctx,
                              Mesh& out, std::string* error) {
    using T = MeshModifier::Type;
    out = in;
    // A setting that is NaN or infinite (a hand-edited scene can hold one) would turn the whole mesh into NaN.
    {
        float sum = mod.offset.x + mod.offset.y + mod.offset.z + mod.thickness + mod.width + mod.angle + mod.voxel + mod.cellSize + mod.strength + mod.frequency + mod.distance + mod.factor;
        for (const Vec3& q : mod.path) sum += q.x + q.y + q.z;
        if (!std::isfinite(sum)) { if (error) *error = "A setting is not a number"; return false; }
    }
    if (in.vertices.empty() || in.triangles.empty()) return true;
    switch (mod.type) {
        case T::Mirror: {
            const bool ax[3] = {mod.mirrorX, mod.mirrorY, mod.mirrorZ};
            for (int a = 0; a < 3; ++a)
                if (ax[a]) { out.Mirror(a, mod.mirrorMerge); SyncPolyFace(out); }
            return true;
        }
        case T::Array: {
            int n = std::clamp(mod.count, 1, 1000);
            if (!CopiesAllowed(in, n, error)) return false;
            Vec3 step = mod.offset;
            if (mod.relative) {
                Vec3 lo, hi; in.Bounds(lo, hi);
                Vec3 size = hi - lo;
                step = Vec3{size.x * mod.offset.x, size.y * mod.offset.y, size.z * mod.offset.z};
            }
            out = ArrayCopies(in, n, step);
            return true;
        }
        case T::CurveArray: {
            if (mod.path.size() < 2) {
                if (error) *error = "The curve needs at least two points";
                return false;
            }
            const int n = std::clamp(mod.count, 1, 1000);
            if (!CopiesAllowed(in, n, error)) return false;
            std::vector<Vec3> pos, dir;
            SamplePath(mod.path, n, pos, dir);
            out = CopiesWith(in, n, [&](int c, Vec3& p, Quat& r) {
                p = pos[c];
                r = mod.align ? Quat::FromToRotation(Vec3{1, 0, 0}, dir[c]) : Quat::Identity;
            });
            return true;
        }
        case T::Subdivision: {
            const int levels = std::clamp(mod.levels, 0, 4);
            if (levels == 0) return true;
            bool ok = true;
            out = ViaPoly(in, [&](modeling::PolyMesh& pm, std::string*) {
                // Each level multiplies the face count by ~4; refuse a runaway result.
                long long faces = 0;
                if (!modeling::CatmullClarkFits(pm, levels, &faces)) {
                    if (error) *error = "Too many faces for that many levels (" + std::to_string(faces) + ")";
                    return false;
                }
                pm = modeling::CatmullClark(pm, levels);
                return true;
            }, error, ok);
            if (ok && mod.smoothShading) out.ComputeSmoothNormals();
            return ok;
        }
        case T::Solidify: {
            out.Solidify(mod.thickness);
            SyncPolyFace(out);
            return true;
        }
        case T::Bevel: {
            bool ok = true;
            out = ViaPoly(in, [&](modeling::PolyMesh& pm, std::string* err) {
                std::string why;
                if (mod.useBevelWeights) {
                    // Only the weighted edges, each group of equal weight beveled with width x weight (heavier edges get a wider bevel).
                    std::vector<std::pair<int, modeling::EdgeList>> groups;                 // (weight in tenths, edges)
                    for (const auto& e : pm.Edges()) {
                        if (e.faceCount != 2) continue;
                        const float w = pm.BevelWeightOf(e.a, e.b);
                        if (!(w > 0.0f)) continue;
                        const int key = std::clamp((int)std::lround(w * 10.0f), 1, 10);
                        auto it = std::find_if(groups.begin(), groups.end(), [&](const auto& g) { return g.first == key; });
                        if (it == groups.end()) { groups.push_back({key, {}}); it = groups.end() - 1; }
                        it->second.push_back({e.a, e.b});
                    }
                    if (groups.empty()) return true;                                         // no weighted edges: unchanged
                    std::sort(groups.begin(), groups.end(), [](const auto& x, const auto& y) { return x.first > y.first; });
                    int total = 0;
                    for (const auto& g : groups) {
                        modeling::EdgeList still;                                            // an earlier bevel may have used up an edge
                        const modeling::PolyTopology T(pm);
                        for (const auto& e : g.second) if (T.IsEdge(e.first, e.second)) still.push_back(e);
                        if (still.empty()) continue;
                        total += modeling::BevelEdges(pm, still, std::max(1e-4f, mod.width * (float)g.first * 0.1f), &why, std::clamp(mod.segments, 1, 8), 0.5f);
                    }
                    if (total == 0) { if (err) *err = why.empty() ? "These edges can't be beveled" : why; return false; }
                    return true;
                }
                // Every closed edge whose faces meet sharper than `angle`.
                modeling::EdgeList edges;
                const float cosLimit = std::cos(std::clamp(mod.angle, 0.0f, 180.0f) * 3.14159265f / 180.0f);
                for (const auto& e : pm.Edges()) {
                    if (e.faceCount != 2 || e.f0 < 0 || e.f1 < 0) continue;
                    Vec3 n0 = pm.FaceNormal(e.f0), n1 = pm.FaceNormal(e.f1);
                    if (Vec3::Dot(n0, n1) <= cosLimit + 1e-4f) edges.push_back({e.a, e.b});
                }
                if (edges.empty()) return true;   // nothing sharp enough: unchanged
                int n = modeling::BevelEdges(pm, edges, std::max(1e-4f, mod.width), &why,
                                             std::clamp(mod.segments, 1, 8), 0.5f);
                if (n == 0) { if (err) *err = why.empty() ? "These edges can't be beveled" : why; return false; }
                return true;
            }, error, ok);
            return ok;
        }
        case T::Boolean: {
            const MeshRenderer* tmr = FindTarget(ctx, mod.target);
            if (!tmr) {
                if (error) *error = mod.target.empty() ? "Pick an object to cut with" : "No mesh object named \"" + mod.target + "\"";
                return false;
            }
            Mesh cutter = tmr->DisplayMesh();
            if (cutter.vertices.empty()) { if (error) *error = "The target has no mesh"; return false; }
            Mat4 m = TargetToOwner(ctx, tmr);
            for (Vec3& v : cutter.vertices) v = m.MultiplyPoint(v);
            const Mesh::BoolOp op = mod.boolOp == 0 ? Mesh::BoolOp::Union
                                  : mod.boolOp == 2 ? Mesh::BoolOp::Intersect : Mesh::BoolOp::Difference;
            Mesh r = Mesh::Boolean(in, cutter, op, std::max(0.005f, mod.voxel));
            if (r.vertices.empty() && op != Mesh::BoolOp::Intersect) {
                if (error) *error = "The boolean produced nothing";
                return false;
            }
            r.name = in.name;
            out = std::move(r);
            return true;
        }
        case T::Decimate: {
            out.Decimate(std::max(1e-4f, mod.cellSize));
            SyncPolyFace(out);
            return true;
        }
        case T::Displace: {
            out.Displace(mod.strength, mod.frequency, mod.seed);
            SyncPolyFace(out);
            return true;
        }
        case T::Weld: {
            out.WeldVertices(std::max(0.0f, mod.distance));
            SyncPolyFace(out);
            return true;
        }
        case T::Smooth: {
            const std::vector<char> on = CornersInParts(in, mod.parts);
            const int passes = std::clamp(mod.iterations, 0, 200);
            for (int i = 0; i < passes; ++i) out.Smooth(std::clamp(mod.factor, -1.0f, 1.0f));
            for (std::size_t v = 0; v < on.size() && v < out.vertices.size(); ++v) if (!on[v]) out.vertices[v] = in.vertices[v];
            if (in.HasNormals()) out.RefreshNormals();
            return true;
        }
        case T::Shrinkwrap: {
            const MeshRenderer* tmr = FindTarget(ctx, mod.target);
            if (!tmr) { if (error) *error = mod.target.empty() ? "Pick an object to wrap onto" : "No mesh object named \"" + mod.target + "\""; return false; }
            Mesh onto = tmr->DisplayMesh();
            if (onto.triangles.empty()) { if (error) *error = "The target has no mesh"; return false; }
            const Mat4 m = TargetToOwner(ctx, tmr);
            for (Vec3& v : onto.vertices) v = m.MultiplyPoint(v);
            const std::vector<char> on = CornersInParts(in, mod.parts);
            const std::size_t work = in.vertices.size() * (std::size_t)onto.TriangleCount();
            if (work > 60000000u) { if (error) *error = "The two models are too big to wrap one onto the other here (simplify one)"; return false; }
            const float k = std::clamp(mod.factor, 0.0f, 1.0f);
            for (std::size_t v = 0; v < in.vertices.size(); ++v) {
                if (!on[v]) continue;
                const Vec3 p = in.vertices[v];
                float best = 3.4e38f;
                Vec3 hit = p, nrm{0, 1, 0};
                for (int t = 0; t < onto.TriangleCount(); ++t) {
                    const Vec3& a = onto.vertices[(std::size_t)onto.triangles[(std::size_t)t * 3]];
                    const Vec3& b = onto.vertices[(std::size_t)onto.triangles[(std::size_t)t * 3 + 1]];
                    const Vec3& c = onto.vertices[(std::size_t)onto.triangles[(std::size_t)t * 3 + 2]];
                    const Vec3 q = modeling::ClosestOnTriangle(p, a, b, c);
                    const float d = (q - p).SqrMagnitude();
                    if (d < best) { best = d; hit = q; nrm = Vec3::Cross(b - a, c - a); }
                }
                if (nrm.SqrMagnitude() > 1e-24f) nrm = nrm.Normalized();
                const Vec3 target = hit + nrm * mod.distance;
                out.vertices[v] = p + (target - p) * k;
            }
            if (in.HasNormals()) out.RefreshNormals();
            return true;
        }
        case T::Lattice: {
            if (mod.path.size() != 8) { if (error) *error = "A lattice has eight corner offsets"; return false; }
            Vec3 lo, hi;
            in.Bounds(lo, hi);
            const Vec3 size = hi - lo;
            const std::vector<char> on = CornersInParts(in, mod.parts);
            for (std::size_t v = 0; v < in.vertices.size(); ++v) {
                if (!on[v]) continue;
                const Vec3& p = in.vertices[v];
                const float u[3] = {size.x > 1e-9f ? (p.x - lo.x) / size.x : 0.5f, size.y > 1e-9f ? (p.y - lo.y) / size.y : 0.5f, size.z > 1e-9f ? (p.z - lo.z) / size.z : 0.5f};
                Vec3 off{0, 0, 0};
                for (int c = 0; c < 8; ++c) {
                    const float w = ((c & 1) ? u[0] : 1 - u[0]) * ((c & 2) ? u[1] : 1 - u[1]) * ((c & 4) ? u[2] : 1 - u[2]);
                    off += mod.path[(std::size_t)c] * w;
                }
                out.vertices[v] = p + off * mod.factor;
            }
            if (in.HasNormals()) out.RefreshNormals();
            return true;
        }
        case T::WeightedNormals: {
            WeightedNormals(out, std::clamp(mod.angle, 0.0f, 180.0f), std::clamp(mod.factor, 0.0f, 8.0f));
            return true;
        }
        case T::UVProject: {
            const float tile = std::max(0.001f, mod.factor);
            switch (mod.mode) {
                case 1: out.ProjectUVPlanar(std::clamp(mod.levels, 0, 2), tile); break;
                case 2: out.ProjectUVCylinder(tile); break;
                case 3: out.ProjectUVSphere(tile); break;
                default: out.ProjectUVBox(tile); break;
            }
            return true;
        }
        case T::Triangulate: {
            out.polyFace.resize((std::size_t)out.TriangleCount());
            for (std::size_t t = 0; t < out.polyFace.size(); ++t) out.polyFace[t] = (int)t;   // every triangle a face of its own
            return true;
        }
        case T::EdgeSplit: {
            out.ComputeAutoSmoothNormals(std::clamp(mod.angle, 0.0f, 180.0f));   // corners split along the sharper edges
            return true;
        }
        default:
            if (error) *error = "Unknown modifier";
            return false;
    }
}

void SamplePath(const std::vector<Vec3>& path, int count, std::vector<Vec3>& pos, std::vector<Vec3>& dir) {
    pos.clear(); dir.clear();
    count = std::max(count, 0);
    if (path.size() < 2) { pos.assign((std::size_t)count, path.empty() ? Vec3{0, 0, 0} : path[0]); dir.assign((std::size_t)count, Vec3{1, 0, 0}); return; }
    std::vector<float> cum(path.size(), 0.0f);
    for (std::size_t i = 1; i < path.size(); ++i) cum[i] = cum[i - 1] + (path[i] - path[i - 1]).Magnitude();
    const float total = cum.back();
    for (int k = 0; k < count; ++k) {
        const float s = count > 1 ? total * (float)k / (float)(count - 1) : 0.0f;
        std::size_t i = 1;
        while (i + 1 < path.size() && cum[i] < s) ++i;
        const float seg = cum[i] - cum[i - 1];
        const float t = seg > 1e-9f ? std::clamp((s - cum[i - 1]) / seg, 0.0f, 1.0f) : 0.0f;
        pos.push_back(path[i - 1] + (path[i] - path[i - 1]) * t);
        Vec3 d = path[i] - path[i - 1];
        // Skip zero-length segments so the direction is never zero.
        for (std::size_t j = i; d.SqrMagnitude() < 1e-12f && j + 1 < path.size(); ++j) d = path[j + 1] - path[j];
        for (std::size_t j = i; d.SqrMagnitude() < 1e-12f && j > 1; --j) d = path[j - 1] - path[j - 2];
        dir.push_back(d.SqrMagnitude() < 1e-12f ? Vec3{1, 0, 0} : d.Normalized());
    }
}

Mesh EvaluateModifiers(const Mesh& base, const std::vector<MeshModifier>& stack, const ModifierContext& ctx,
                       std::vector<std::string>* errors, std::vector<float>* costMs) {
    if (errors) errors->assign(stack.size(), std::string());
    if (costMs) costMs->assign(stack.size(), 0.0f);
    Mesh cur = base;
    for (std::size_t i = 0; i < stack.size(); ++i) {
        const MeshModifier& m = stack[i];
        if (!m.enabled || (ctx.editMode && !m.showInEditMode)) continue;
        Mesh next;
        std::string err;
        const auto t0 = std::chrono::steady_clock::now();
        const bool ran = ApplyModifier(cur, m, ctx, next, &err);
        if (costMs) (*costMs)[i] = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
        if (ran) cur = std::move(next);
        else if (errors) (*errors)[i] = err.empty() ? "Failed" : err;
    }
    // Keep the base's shading intent: a smooth-shaded base stays smooth.
    if (base.HasNormals() && !cur.HasNormals()) cur.ComputeSmoothNormals();
    return cur;
}

std::uint64_t ModifierInputHash(const Mesh& base, const std::vector<MeshModifier>& stack, const ModifierContext& ctx) {
    std::uint64_t h = 1469598103934665603ull;
    HashMesh(h, base);
    HashBytes(h, &ctx.editMode, sizeof ctx.editMode);
    for (const MeshModifier& m : stack) {
        int t = (int)m.type;
        HashBytes(h, &t, sizeof t);
        const bool flags[7] = {m.enabled, m.showInEditMode, m.mirrorX, m.mirrorY, m.mirrorZ, m.mirrorMerge, m.relative};
        HashBytes(h, flags, sizeof flags);
        const bool smooth = m.smoothShading; HashBytes(h, &smooth, sizeof smooth);
        const int ints[5] = {m.count, m.levels, m.segments, m.boolOp, m.seed};
        HashBytes(h, ints, sizeof ints);
        const float fl[10] = {m.offset.x, m.offset.y, m.offset.z, m.thickness, m.width, m.angle,
                              m.voxel, m.cellSize, m.strength, m.frequency};
        HashBytes(h, fl, sizeof fl);
        HashBytes(h, m.target.data(), m.target.size());
        const int more[2] = {m.iterations, m.mode};
        HashBytes(h, more, sizeof more);
        const float moref[2] = {m.distance, m.factor};
        HashBytes(h, moref, sizeof moref);
        HashBytes(h, m.parts.data(), m.parts.size());
        const bool al = m.align; HashBytes(h, &al, sizeof al);
        const bool bw = m.useBevelWeights; HashBytes(h, &bw, sizeof bw);
        if (!m.path.empty()) HashBytes(h, m.path.data(), m.path.size() * sizeof(Vec3));
        if ((m.type == MeshModifier::Type::Boolean || m.type == MeshModifier::Type::Shrinkwrap) && m.enabled) {
            if (const MeshRenderer* tmr = FindTarget(ctx, m.target)) {
                HashMesh(h, tmr->DisplayMesh());
                Mat4 rel = TargetToOwner(ctx, tmr);
                HashBytes(h, rel.m, sizeof rel.m);
            }
        }
    }
    return h;
}

} // namespace okay
