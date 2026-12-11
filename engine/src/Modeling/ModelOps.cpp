// ModelOps.cpp: the table of modeling operations (see ModelOps.hpp) and the four low-poly building blocks.
// The rows only call mesh functions that already exist; the checking, the "put it back on failure" rule and the
// step list live here once, for every caller.
#include "ModelOpsRows.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <set>

namespace okay::modeling {

using namespace oprows;   // the shared helpers (ModelOpsRows.hpp)

namespace {

void Say(std::string* error, const char* text) { if (error) *error = text; }


} // namespace

// ---- Building blocks ----------------------------------------------------------------------------------------

bool ExtrudeFacesAlong(Mesh& m, const std::vector<int>& tris, const Vec3& direction, float distance, float endScale,
                       std::string* error) {
    if (!std::isfinite(distance) || !std::isfinite(endScale) || !Finite3(direction)) { Say(error, "The distance, direction and end size must be numbers."); return false; }
    const Vec3 dir = Unit(direction);
    const bool straightOut = dir.x == 0.0f && dir.y == 0.0f && dir.z == 0.0f;
    // Mesh::ExtrudeFaces does the cutting loose and the side walls. For a given direction it is run with a
    // distance of 0 (the moved face starts on top of the old one) and the moved face is then slid along `dir`.
    std::string why;
    if (!m.ExtrudeFaces(tris, straightOut ? distance : 0.0f, &why)) {
        Say(error, why.empty() ? "None of the picked faces can be used." : why.c_str());
        return false;
    }
    if (straightOut && endScale == 1.0f) return true;
    const std::vector<int> cap = CornersOfFaces(m, m.UsableFaces(tris));
    if (!straightOut) for (int v : cap) m.vertices[(std::size_t)v] += dir * distance;
    if (endScale != 1.0f && !cap.empty()) {
        Vec3 mid{0, 0, 0};
        for (int v : cap) mid += m.vertices[(std::size_t)v];
        mid = mid * (1.0f / (float)cap.size());
        for (int v : cap) m.vertices[(std::size_t)v] = mid + (m.vertices[(std::size_t)v] - mid) * endScale;
    }
    m.RefreshNormals();
    return true;
}

bool InsetFacesByWidth(Mesh& m, const std::vector<int>& tris, float width, float depth, std::string* error, float* usedWidth) {
    if (usedWidth) *usedWidth = 0.0f;
    if (!std::isfinite(width) || !std::isfinite(depth) || width < 0.0f) { Say(error, "The width must be 0 or more and the depth a number."); return false; }
    // Mesh::InsetFaces with an amount of 0 makes the inner copy of the rim and the border faces, with the copy
    // still sitting on the old outline. Only the placing of that copy is new here.
    std::string why;
    if (!m.InsetFaces(tris, 0.0f, &why)) {
        Say(error, why.empty() ? "None of the picked faces can be used." : why.c_str());
        return false;
    }
    const std::vector<int> faces = m.UsableFaces(tris);
    // The rim: edges used by exactly one picked face, each in the direction its face runs it. With the face
    // seen from outside (corners anticlockwise) the inside of the face is on the left of the edge, which is
    // (face direction) x (edge direction).
    std::map<std::pair<int, int>, int> uses;
    for (int f : faces)
        for (int k = 0; k < 3; ++k) {
            const int a = m.triangles[(std::size_t)f * 3 + k], b = m.triangles[(std::size_t)f * 3 + (k + 1) % 3];
            ++uses[{std::min(a, b), std::max(a, b)}];
        }
    struct RimEdge { int a, b; Vec3 inward; };
    std::vector<RimEdge> rim;
    Vec3 out{0, 0, 0};
    for (int f : faces) {
        const Vec3 cr = FaceCross(m, f);
        out += cr;
        const Vec3 n = Unit(cr);
        for (int k = 0; k < 3; ++k) {
            const int a = m.triangles[(std::size_t)f * 3 + k], b = m.triangles[(std::size_t)f * 3 + (k + 1) % 3];
            if (uses[{std::min(a, b), std::max(a, b)}] != 1) continue;
            const Vec3 in = Unit(Vec3::Cross(n, Unit(m.vertices[(std::size_t)b] - m.vertices[(std::size_t)a])));
            if (in.x != 0.0f || in.y != 0.0f || in.z != 0.0f) rim.push_back({a, b, in});
        }
    }
    out = Unit(out);
    const std::vector<int> cap = CornersOfFaces(m, faces);
    // Each rim corner sits between an edge that arrives and an edge that leaves. Moving it by
    // w * (in1 + in2) / (1 + in1 . in2) puts it exactly w from both edge lines (a mitre). `slide` is that move
    // for a width of 1.
    std::map<int, std::pair<Vec3, Vec3>> at;   // corner -> (inward of one edge, inward of the other)
    std::map<int, int> have;
    for (const RimEdge& e : rim)
        for (int v : {e.a, e.b}) {
            int& n = have[v];
            if (n == 0) at[v].first = e.inward; else if (n == 1) at[v].second = e.inward;
            ++n;
        }
    std::map<int, Vec3> slide;
    for (const auto& kv : at) {
        const Vec3 i1 = kv.second.first;
        Vec3 move = i1;
        if (have[kv.first] >= 2) {
            const Vec3 i2 = kv.second.second;
            const float d = std::max(0.1f, 1.0f + Vec3::Dot(i1, i2));   // a hairpin corner is not pushed to infinity
            move = (i1 + i2) * (1.0f / d);
        }
        slide[kv.first] = move;
    }
    // Two things stop the border. (1) Opposite sides meet: how far in each rim edge can see is the width of the
    // region there, and half the narrowest of those is where two opposite sides would touch. (2) A side runs
    // out: the two ends of a rim edge slide toward each other as the border widens, and at some width the edge
    // has no length left. Past that the inner face is turned inside out. On a triangle all three sides run out
    // together at the radius of the circle that fits inside it, well before half its height; a short side of a
    // longer outline runs out even sooner. The width used stays just under both.
    float narrow = -1.0f, runsOut = -1.0f;
    for (const RimEdge& e : rim) {
        float deep = 0.0f;
        for (int v : cap) deep = std::max(deep, Vec3::Dot(m.vertices[(std::size_t)v] - m.vertices[(std::size_t)e.a], e.inward));
        if (narrow < 0.0f || deep < narrow) narrow = deep;
        const Vec3 along = m.vertices[(std::size_t)e.b] - m.vertices[(std::size_t)e.a];
        const float length = along.Magnitude();
        if (!(length > 1e-12f)) continue;
        const float closing = -Vec3::Dot(slide[e.b] - slide[e.a], along) / length;   // length lost for each unit of width
        if (closing > 1e-6f && (runsOut < 0.0f || length / closing < runsOut)) runsOut = length / closing;
    }
    float w = width;
    if (narrow >= 0.0f) w = std::min(w, narrow * 0.49f);
    if (runsOut >= 0.0f) w = std::min(w, runsOut * 0.98f);
    if (usedWidth) *usedWidth = w;
    for (const auto& kv : slide) m.vertices[(std::size_t)kv.first] += kv.second * w;
    if (depth != 0.0f) for (int v : cap) m.vertices[(std::size_t)v] -= out * depth;
    m.RefreshNormals();
    return true;
}

bool RadialArray(Mesh& m, int count, int axis, float totalDegrees, const Vec3& centre, std::string* error) {
    if (count < 2 || axis < 0 || axis > 2 || m.vertices.empty()) { Say(error, "A circle of copies needs at least 2 copies, an axis of X, Y or Z and a model."); return false; }
    if (!std::isfinite(totalDegrees) || !Finite3(centre)) { Say(error, "The angle and the centre must be numbers."); return false; }
    if (!m.CopiesFit(count)) { Say(error, Mesh::BudgetText()); return false; }
    const Mesh base = m;
    const std::size_t nv = base.vertices.size(), nt = (std::size_t)base.TriangleCount();
    const bool full = std::fabs(totalDegrees) >= 360.0f;
    const float step = totalDegrees / (float)(full ? count : count - 1);
    Vec3 ax{0, 0, 0};
    (&ax.x)[axis] = 1.0f;
    for (int i = 1; i < count; ++i) {
        const Quat q = Quat::AngleAxis(step * (float)i, ax);
        m.Add(base, Vec3{0, 0, 0});
        for (std::size_t v = nv * (std::size_t)i; v < m.vertices.size(); ++v) m.vertices[v] = centre + q * (m.vertices[v] - centre);
    }
    // The copies are exact, so the lists that go with vertices, triangles and triangle corners repeat exactly.
    auto repeat = [&](auto& list, const auto& from, std::size_t per) {
        if (from.size() != per || per == 0) return;
        list.reserve(per * (std::size_t)count);
        for (int i = 1; i < count; ++i) list.insert(list.end(), from.begin(), from.end());
    };
    repeat(m.uvs, base.uvs, nv);
    repeat(m.vertexColors, base.vertexColors, nv);
    repeat(m.triColors, base.triColors, nt);
    repeat(m.triSlot, base.triSlot, nt);
    repeat(m.triPart, base.triPart, nt);
    repeat(m.cornerUVs, base.cornerUVs, nt * 3);
    m.polyFace.clear();   // polygon ids are rebuilt from the triangles by whoever needs them
    m.name = "";
    m.RefreshNormals();
    return true;
}

bool GridArray(Mesh& m, int countX, int countY, int countZ, const Vec3& spacing, std::string* error) {
    if (countX < 1 || countY < 1 || countZ < 1 || m.vertices.empty()) { Say(error, "Every count must be 1 or more, and there must be a model."); return false; }
    if (!Finite3(spacing)) { Say(error, "The spacing must be numbers."); return false; }
    const long long total = (long long)countX * (long long)countY * (long long)countZ;   // three ints: cannot overflow 64 bits
    if (total <= 1) { Say(error, "Nothing to copy: every count is 1."); return false; }
    if ((countX > Mesh::kMaxTriangles) || (countY > Mesh::kMaxTriangles) || (countZ > Mesh::kMaxTriangles) || !m.CopiesFit(total)) { Say(error, Mesh::BudgetText()); return false; }
    const bool flat = m.normals.empty();
    m.Array(countX, Vec3{spacing.x, 0, 0});
    m.Array(countY, Vec3{0, spacing.y, 0});
    m.Array(countZ, Vec3{0, 0, spacing.z});
    if (flat) m.normals.clear();   // a flat-shaded model stays flat-shaded
    return true;
}

// ---- The table ------------------------------------------------------------------------------------------------

const char* ModelOpNeedsWord(ModelOpNeeds n) {
    switch (n) {
        case ModelOpNeeds::Faces:   return "faces";
        case ModelOpNeeds::Edges:   return "edges";
        case ModelOpNeeds::Corners: return "corners";
        default:                    return "nothing";
    }
}
const char* ModelOpUnitWord(ModelOpUnit u) {
    switch (u) {
        case ModelOpUnit::Units:    return "units";
        case ModelOpUnit::Degrees:  return "degrees";
        case ModelOpUnit::Count:    return "count";
        case ModelOpUnit::Axis:     return "axis";
        case ModelOpUnit::Fraction: return "fraction";
        case ModelOpUnit::Factor:   return "factor";
        default:                    return "choice";
    }
}

double ModelOpCall::Num(const char* id) const {
    if (!def) return 0;
    for (std::size_t i = 0; i < def->params.size() && i < values.size(); ++i)
        if (std::strcmp(def->params[i].id, id) == 0) return values[i];
    return 0;
}
const ModelOpParam* ModelOpDef::Param(const std::string& paramId) const {
    for (const ModelOpParam& p : params) if (paramId == p.id) return &p;
    return nullptr;
}

namespace {

// The one table, gathered from the area files in a fixed order (ModelOpsRows.hpp).
std::vector<ModelOpDef> BuildTable() {
    std::vector<ModelOpDef> t;
    AddFaceRows(t);
    AddSculptRows(t);
    AddRemeshRows(t);
    AddCopyRows(t);
    AddBooleanRows(t);
    AddCleanupRows(t);
    AddLookRows(t);
    AddDeformRows(t);
    return t;
}

ModelOpResult Refuse(const Mesh& m, std::string why) {
    ModelOpResult r;
    r.message = std::move(why);
    r.vertices = (int)m.vertices.size();
    r.triangles = m.TriangleCount();
    return r;
}
bool Whole(double v) { return v == std::floor(v); }
// `limit`: the most triangles allowed (the game budget, or the high-detail one).
bool UsableResult(const Mesh& m, long long limit = Mesh::kMaxDetailTriangles) {
    if (m.triangles.size() % 3 != 0 || (long long)m.TriangleCount() > limit) return false;
    for (const Vec3& v : m.vertices) if (!Finite3(v)) return false;
    const std::size_t nv = m.vertices.size();
    for (int i : m.triangles) if ((std::size_t)i >= nv) return false;
    return true;
}
std::string Range(const ModelOpParam& p) { return Num(p.min) + " to " + Num(p.max); }

// Turn the caller's numbers and words into one checked value per setting. False with `why` naming the setting.
bool CheckArgs(const ModelOpDef& d, const ModelOpArgs& a, std::vector<double>& values, std::string& why) {
    values.clear();
    for (const ModelOpParam& p : d.params) values.push_back(p.def);
    auto slot = [&](const std::string& id) -> int {
        for (std::size_t i = 0; i < d.params.size(); ++i) if (id == d.params[i].id) return (int)i;
        return -1;
    };
    for (const auto& kv : a.numbers) {
        const int i = slot(kv.first);
        if (i < 0) { why = std::string(d.name) + " has no setting called '" + kv.first + "'."; return false; }
        const ModelOpParam& p = d.params[(std::size_t)i];
        const double v = kv.second;
        const std::string what = std::string("'") + p.id + "' (" + p.label + ")";
        if (!std::isfinite(v)) { why = what + " must be a number."; return false; }
        if (v < p.min || v > p.max) { why = what + " must be from " + Range(p) + ", not " + Num(v) + "."; return false; }
        const bool whole = p.unit == U::Count || p.unit == U::Axis || p.unit == U::Choice;
        if (whole && !Whole(v)) { why = what + " must be a whole number, not " + Num(v) + "."; return false; }
        values[(std::size_t)i] = v;
    }
    for (const auto& kv : a.words) {
        const int i = slot(kv.first);
        if (i < 0) { why = std::string(d.name) + " has no setting called '" + kv.first + "'."; return false; }
        const ModelOpParam& p = d.params[(std::size_t)i];
        int found = -1;
        for (std::size_t k = 0; k < p.choices.size(); ++k) if (SameWord(kv.second, p.choices[k])) found = (int)k;
        if (found < 0) {
            std::string list;
            for (const char* w : p.choices) { if (!list.empty()) list += ", "; list += w; }
            why = std::string("'") + p.id + "' (" + p.label + ")" + (p.choices.empty() ? " takes a number, not a word." : " must be one of: " + list + ".");
            return false;
        }
        values[(std::size_t)i] = found;
    }
    return true;
}

// Each picked number once and in range, or false with `why`.
bool CheckPicked(const Mesh& m, const ModelOpDef& d, const ModelOpSelection& in, ModelOpSelection& out, std::string& why) {
    const N reads[2] = {d.needs, d.alsoUses};
    auto wants = [&](N kind) { return reads[0] == kind || reads[1] == kind; };
    if (d.needs != N::Nothing) {
        const bool have = d.needs == N::Faces ? !in.faces.empty() : d.needs == N::Edges ? !in.edges.empty() : !in.corners.empty();
        if (!have) {
            why = std::string(d.name) + " works on " + ModelOpNeedsWord(d.needs) + ": pick at least one " +
                  (d.needs == N::Faces ? "face" : d.needs == N::Edges ? "edge" : "corner") + " first.";
            return false;
        }
    }
    const int nt = m.TriangleCount(), nv = (int)m.vertices.size();
    if (wants(N::Faces)) {
        for (int f : in.faces) if (!m.TriangleUsable(f)) { why = "Face " + std::to_string(f) + " does not exist: this model's faces are numbered 0 to " + std::to_string(nt - 1) + "."; return false; }
        out.faces = m.UsableFaces(in.faces);
    }
    if (wants(N::Corners)) {
        std::set<int> seen;
        for (int v : in.corners) {
            if (v < 0 || v >= nv) { why = "Corner " + std::to_string(v) + " does not exist: this model's corners are numbered 0 to " + std::to_string(nv - 1) + "."; return false; }
            if (seen.insert(v).second) out.corners.push_back(v);
        }
    }
    if (wants(N::Edges)) {
        std::set<std::pair<int, int>> seen;
        for (const auto& e : in.edges) {
            if (e.first < 0 || e.first >= nv || e.second < 0 || e.second >= nv || e.first == e.second) {
                why = "Edge " + std::to_string(e.first) + "-" + std::to_string(e.second) + " does not exist: an edge is two different corner numbers from 0 to " + std::to_string(nv - 1) + ".";
                return false;
            }
            if (seen.insert({std::min(e.first, e.second), std::max(e.first, e.second)}).second) out.edges.push_back(e);
        }
    }
    return true;
}

} // namespace

const std::vector<ModelOpDef>& ModelOps() {
    static const std::vector<ModelOpDef> table = BuildTable();
    return table;
}

const ModelOpDef* FindModelOp(const std::string& idOrAlias) {
    for (const ModelOpDef& d : ModelOps()) if (idOrAlias == d.id) return &d;
    for (const ModelOpDef& d : ModelOps()) for (const char* a : d.aliases) if (idOrAlias == a) return &d;
    return nullptr;
}

ModelOpResult RunModelOp(Mesh& m, const std::string& id, const ModelOpArgs& args, const ModelOpSelection& picked) {
    const ModelOpDef* d = FindModelOp(id);
    if (!d || !d->run) return Refuse(m, "There is no modeling operation called '" + id + "'.");
    ModelOpCall call;
    call.def = d;
    call.other = args.other;
    std::string why;
    if (!CheckArgs(*d, args, call.values, why)) return Refuse(m, why);
    if (!CheckPicked(m, *d, picked, call.picked, why)) return Refuse(m, why);
    if (d->needsOther && (!args.other || args.other->triangles.empty() || !UsableResult(*args.other)))
        return Refuse(m, std::string(d->name) + " needs a second model to work with.");
    if (m.triangles.empty() || !UsableResult(m)) return Refuse(m, "The model is empty or damaged, so nothing was changed.");

    ModelOpResult r;
    Mesh before;
    bool copied = false;
    std::vector<int> made;   // filled by a row that numbers the faces again (subdivide)
    call.made = &made;
    try {
        before = m;
        copied = true;
        std::string said;
        const bool ok = d->run(m, call, said);
        // A row may not grow a model past the game budget (the high-detail rows past their own); one that was already
        // above it (a sculpt being simplified, smoothed or cut) may stay at its size.
        const long long limit = d->highDetail ? (long long)Mesh::kMaxDetailTriangles
                                              : std::max<long long>(Mesh::kMaxTriangles, before.TriangleCount());
        if (!ok || !UsableResult(m, limit)) {
            m = std::move(before);
            if (ok) return Refuse(m, "The result was not a usable model (too many triangles, or numbers that broke), so nothing was changed.");
            return Refuse(m, !said.empty() ? said : std::string(d->name) + " could not be done on this model.");
        }
        // Parts (Mesh::triPart) go with every row: faces a row's code left in no part take the part of the face they grew
        // from (with a second model, its faces count too, so a cut's new walls take the cutter's part).
        m.InheritParts(before, d->needsOther ? call.other : nullptr);
        r.ok = true;
        r.changed = !SameMesh(before, m);
        r.message = !said.empty() ? said : std::string(d->name) + (r.changed ? ": done." : ": nothing needed changing.");
        if (d->keepsFaceNumbers) for (int f = before.TriangleCount(); f < m.TriangleCount(); ++f) r.newFaces.push_back(f);
        else for (int f : made) if (f >= 0 && f < m.TriangleCount()) r.newFaces.push_back(f);
    } catch (...) {
        // Out of memory or anything else a mesh function threw: the copy taken first goes back.
        if (copied) m = std::move(before);
        return Refuse(m, std::string(d->name) + " ran out of room, so nothing was changed.");
    }
    r.vertices = (int)m.vertices.size();
    r.triangles = m.TriangleCount();
    return r;
}

std::vector<ModelOpResult> RunModelSteps(Mesh& m, const std::vector<ModelStep>& steps) {
    std::vector<ModelOpResult> out;
    if (steps.empty()) return out;
    Mesh start;
    try { start = m; } catch (...) { out.push_back(Refuse(m, "The model is too big to change in steps.")); return out; }
    for (std::size_t i = 0; i < steps.size(); ++i) {
        out.push_back(RunModelOp(m, steps[i].op, steps[i].args, steps[i].picked));
        if (out.back().ok) continue;
        m = std::move(start);
        out.back().message = "Step " + std::to_string(i + 1) + " of " + std::to_string(steps.size()) + " (" + steps[i].op + ") failed, so none of the steps were kept. " + out.back().message;
        out.back().vertices = (int)m.vertices.size();
        out.back().triangles = m.TriangleCount();
        break;
    }
    return out;
}

double DefaultAmountFor(const std::string& op, const std::string& param, const Vec3& meshSize) {
    const ModelOpDef* d = FindModelOp(op);
    const ModelOpParam* p = d ? d->Param(param) : nullptr;
    if (!p) return 0;
    const float longest = std::fmax(meshSize.x, std::fmax(meshSize.y, meshSize.z));
    if (!(p->sizeShare > 0) || !std::isfinite(longest) || !(longest > 1e-6f)) return p->def;
    return std::min(p->max, std::max(p->min, p->sizeShare * (double)longest));
}

} // namespace okay::modeling
