// The modeling benchmark (docs/design/modeling_expansion.md section 3, tracker row MV-19): 45 models in nine categories,
// each built ONLY through the one command table (model.template.make, model.build, model.shape, model.apply ...: no vertex
// lists), then scored automatically with the plan's measures and hard gates:
//   integrity     model.check's rows open_edges (unless the model is meant to be open), shared_edges, inside_out,
//                 zero_area_faces, self_intersections, spikes, on every mesh of the model           gate: no failing row
//   proportions   overall height / long side / short side and per-part ranges (parts found by their names on the faces,
//                 Mesh::triPart, or by the part objects' names) against hand-typed real-world ranges  gate: every range met
//   topology      (rigged models) quad share >= 0.90, mean smallest quad corner >= 70 degrees, slivers <= 1%   gate
//   silhouette    front, side (right) and top outlines against our own hand-typed outlines (SilhouetteFromText),
//                 overlap after fitting each to its bounds                                          gate: each >= 0.80
//   materials/UVs UVs present (gate), uv_stretch faces <= 2%, texel density spread (coefficient of variation) <= 0.25,
//                 every slot has a colour
//   game ready    triangle budget per category and 3 levels of detail below the full one (gate), LOD outlines 0.95 /
//                 0.90 / 0.80, collision boxes at most 25% over the model, pivot at the foot centre
//   deformation   (rigged models) model.rig.test: every joint bent 90 degrees keeps its volume within 10% and adds no
//                 crossing face                                                                    gate
//   editability   one recipe change (model.template.set, or model.apply on one part): faces of the parts it should not
//                 touch stay where they were (share >= 0.95)                                        gate
//   appearance    (no gate) smooth shading where round, colour set
//   cost          commands per model and answer bytes (reported, not gated)
// A model passes when every hard gate passes and the weighted score is at least 0.75.
//
// This is the BASELINE of today's tools: most models fail, and that does not fail the test. The test records each
// model's scores and failing gates in a table (stdout; with OKAY_BENCH_OUT set, also as Markdown in that file) and
// asserts only that the harness works: every recipe's commands run, and two fixtures score as expected (a box measured
// against its own true sizes and outlines passes the measures it should; a box with a hole, the wrong sizes and the
// wrong outline fails exactly those). With OKAY_SHOT_DIR set, a front and a corner picture (model.views' picture look)
// of every model are saved there (never in the repo).
//
// The recipes, real-world sizes and outlines are in tests/model_bench/<category>.json: hand-typed from general knowledge
// of the real things (no table, product, picture or other program was used), in our own words. Our own code.
#include "test_framework.hpp"
#include "automation_modeling_driver.hpp"

#include "okay/Components/LODGroup.hpp"
#include "okay/Components/MeshRenderer.hpp"
#include "okay/Components/SkinnedMesh.hpp"
#include "okay/Core/Game.hpp"
#include "okay/Core/Log.hpp"
#include "okay/Core/StringUtil.hpp"
#include "okay/Math/Bounds.hpp"
#include "okay/Core/Time.hpp"
#include "okay/Modeling/MeshDescribe.hpp"
#include "okay/Modeling/ModelViews.hpp"
#include "okay/Modeling/PolyMesh.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/Transform.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace okay;
using namespace okay::modeling;
using automation::Result;
using json::Value;
using modeltest::Driver;

namespace {

using Clock = std::chrono::steady_clock;
double Secs(Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); }

bool Contains(const std::string& hay, const std::string& needle) { return str::LowerAscii(hay).find(str::LowerAscii(needle)) != std::string::npos; }
double Num(const Value* v, double def = 0) { return v && v->IsNumber() ? v->number : def; }
std::string Str(const Value* v, const std::string& def = {}) { return v && v->IsString() ? v->string : def; }
bool Range(const Value* v, float& lo, float& hi) {
    if (!v || !v->IsArray() || v->array.size() != 2 || !v->array[0].IsNumber() || !v->array[1].IsNumber()) return false;
    lo = (float)v->array[0].number; hi = (float)v->array[1].number;
    return true;
}
std::vector<std::string> Rows(const Value* v) {
    std::vector<std::string> out;
    if (v && v->IsArray()) for (const Value& r : v->array) if (r.IsString()) out.push_back(r.string);
    return out;
}

// ---- Reading a model back -----------------------------------------------------------------------------------------------

/// Every active object with a model at or under `root`.
void MeshObjects(GameObject* g, std::vector<GameObject*>& out) {
    if (!g || g->IsDestroyed() || !g->ActiveInHierarchy()) return;
    if (auto* mr = g->GetComponent<MeshRenderer>()) if (!mr->mesh.vertices.empty()) out.push_back(g);
    if (g->transform) for (Transform* ch : g->transform->Children()) if (ch) MeshObjects(ch->gameObject, out);
}

/// One mesh in `root`'s own space from the meshes of `objects` (`lod` > 0: their LOD Group's level instead, the full
/// model where an object has none). A part object whose mesh has no parts on its faces becomes one part named after it.
Mesh Combined(GameObject* root, const std::vector<GameObject*>& objects, int lod = 0, bool* allHaveLod = nullptr) {
    Mesh all;
    if (allHaveLod) *allHaveLod = true;
    for (GameObject* g : objects) {
        auto* mr = g->GetComponent<MeshRenderer>();
        Mesh m = mr->mesh;
        if (lod > 0) {
            auto* group = g->GetComponent<LODGroup>();
            if (group && (int)group->lodMeshes.size() >= lod) m = group->lodMeshes[(std::size_t)lod - 1];
            else if (allHaveLod) *allHaveLod = false;
        }
        if (m.HasHidden()) m.RevealHidden();
        if (!m.HasParts()) m.SetWholePart(g->name);
        for (Vec3& v : m.vertices) v = root->transform->InverseTransformPoint(g->transform->TransformPoint(v));
        m.normals.clear();
        if (all.vertices.empty()) all = std::move(m);   // the first one whole (Combine into an empty mesh drops polyFace)
        else all.Combine(m);
    }
    return all;
}

/// A box round points (okay::Bounds), with its corners as lo / hi.
struct Box {
    Bounds b;
    Vec3 lo{0, 0, 0}, hi{0, 0, 0};
    bool any = false;
    void Add(const Vec3& p) { b.Encapsulate(p); lo = b.Min(); hi = b.Max(); any = true; }
    Vec3 Size() const { return any ? hi - lo : Vec3{0, 0, 0}; }
};

/// Only the faces whose part name contains one of `names` (any case); the whole mesh when `names` is empty.
Mesh OnlyParts(const Mesh& m, const std::vector<std::string>& names) {
    if (names.empty()) return m;
    std::vector<int> keep;
    for (int t = 0; t < m.TriangleCount(); ++t)
        for (const std::string& n : names) if (Contains(m.PartNameOf(t), n)) { keep.push_back(t); break; }
    Mesh copy = m;
    return copy.SeparateFaces(keep);
}

/// The box of the faces whose part name contains `part` (any case).
Box PartBox(const Mesh& m, const std::string& part) {
    Box b;
    for (int t = 0; t < m.TriangleCount(); ++t)
        if (Contains(m.PartNameOf(t), part))
            for (int k = 0; k < 3; ++k) b.Add(m.vertices[(std::size_t)m.triangles[(std::size_t)t * 3 + k]]);
    return b;
}

// ---- The score card -------------------------------------------------------------------------------------------------------

struct Measure {
    const char* name;
    float weight;
    bool applies = true;
    bool gated = false;       ///< has a hard gate
    bool gatePassed = true;
    float score = 0;          ///< 0..1
    std::string note;         ///< what failed, in a few words
};
struct Card {
    std::string id, category;
    bool built = false;
    std::string buildError;
    std::vector<Measure> m;
    float total = 0;
    bool passed = false;
    int commands = 0;
    std::size_t answerBytes = 0;
    int triangles = 0;
    double seconds = 0;
    Measure& Get(const char* name) { for (Measure& x : m) if (std::string(x.name) == name) return x; return m.front(); }
    void Finish() {
        float w = 0, s = 0;
        bool gates = true;
        for (const Measure& x : m) {
            if (!x.applies) continue;
            w += x.weight; s += x.weight * x.score;
            if (x.gated && !x.gatePassed) gates = false;
        }
        total = w > 0 ? s / w : 0;
        passed = built && gates && total >= 0.75f;
    }
    std::string FailedGates() const {
        std::string out;
        for (const Measure& x : m) if (x.applies && x.gated && !x.gatePassed) out += (out.empty() ? "" : ", ") + std::string(x.name);
        return out.empty() ? "-" : out;
    }
};
Card NewCard() {
    Card c;
    c.m = {{"integrity", 0.20f}, {"proportions", 0.20f}, {"topology", 0.05f}, {"silhouette", 0.20f}, {"materials", 0.10f},
           {"game_ready", 0.10f}, {"deformation", 0.05f}, {"editability", 0.10f}, {"appearance", 0.05f}};
    for (Measure& x : c.m) x.gated = std::string(x.name) != "appearance";
    return c;
}

// Fill the measures of `card` for the model at `root` (already built), from its spec.
struct Scorer {
    Driver& d;
    Card& card;
    const Value& spec;
    int budget = 5000;
    std::vector<std::string> only;   ///< the spec's "only": score just these parts (clothing on the benchmark adult)

    Result Run(const std::string& command, const Value& args) {
        Result r = automation::Commands().Run(d.host, command, args);
        ++card.commands;
        card.answerBytes += r.ok ? json::Write(r.data).size() : r.error.message.size();
        if (!r.ok) std::printf("    (%s: %s)\n", command.c_str(), r.error.message.c_str());
        return r;
    }

    void Integrity(const std::vector<GameObject*>& objects) {
        Measure& x = card.Get("integrity");
        const bool open = spec.Get("open") && spec.Get("open")->IsBool() && spec.Get("open")->boolean;
        const char* rows[] = {"open_edges", "shared_edges", "inside_out", "zero_area_faces", "self_intersections", "spikes"};
        std::map<std::string, int> found;
        for (GameObject* g : objects) {
            MeshCheckLimits lim;
            lim.highDetail = true;
            lim.allowOpenEdges = open;
            Mesh m = g->GetComponent<MeshRenderer>()->mesh;
            if (m.HasHidden()) m.RevealHidden();
            if (!only.empty()) { if (!m.HasParts()) m.SetWholePart(g->name); m = OnlyParts(m, only); if (m.triangles.empty()) continue; }
            const MeshCheckReport rep = CheckMesh(m, lim);
            for (const char* r : rows) if (const MeshCheckRow* row = rep.Find(r)) if (!row->passed) found[r] += row->count;
        }
        int passed = 0;
        for (const char* r : rows) {
            if (!found.count(r)) { ++passed; continue; }
            x.note += (x.note.empty() ? "" : " ") + std::string(r) + "=" + std::to_string(found[r]);
        }
        x.score = (float)passed / 6.0f;
        x.gatePassed = passed == 6;
    }

    void Proportions(const Mesh& all) {
        Measure& x = card.Get("proportions");
        Box b;
        for (const Vec3& v : all.vertices) b.Add(v);
        const Vec3 s = b.Size();
        const float foot = b.lo.y;
        int n = 0, met = 0;
        auto judge = [&](const std::string& what, float v, float lo, float hi) {
            ++n;
            if (v >= lo && v <= hi) { ++met; return; }
            char buf[96];
            std::snprintf(buf, sizeof buf, "%s %.2f not %.2f-%.2f", what.c_str(), (double)v, (double)lo, (double)hi);
            x.note += (x.note.empty() ? "" : "; ") + std::string(buf);
        };
        float lo = 0, hi = 0;
        if (const Value* size = spec.Get("size")) {
            if (Range(size->Get("height"), lo, hi)) judge("height", s.y, lo, hi);
            if (Range(size->Get("long"), lo, hi)) judge("long", std::max(s.x, s.z), lo, hi);
            if (Range(size->Get("short"), lo, hi)) judge("short", std::min(s.x, s.z), lo, hi);
        }
        if (const Value* parts = spec.Get("parts"))
            for (const Value& p : parts->array) {
                const std::string part = Str(p.Get("part")), what = Str(p.Get("measure"), "top");
                if (!Range(p.Get("range"), lo, hi)) continue;
                const Box pb = PartBox(all, part);
                if (!pb.any) { ++n; x.note += (x.note.empty() ? "" : "; ") + std::string("no part '") + part + "'"; continue; }
                const Vec3 ps = pb.Size();
                float v = 0;
                if (what == "top") v = pb.hi.y - foot;
                else if (what == "bottom") v = pb.lo.y - foot;
                else if (what == "height") v = ps.y;
                else if (what == "width") v = ps.x;
                else if (what == "depth") v = ps.z;
                else if (what == "across") v = std::max(ps.x, ps.z);
                else if (what == "share_of_height") v = s.y > 0 ? ps.y / s.y : 0;
                judge(part + "." + what, v, lo, hi);
            }
        x.score = n ? (float)met / (float)n : 0.0f;
        x.gatePassed = n > 0 && met == n;
        if (n == 0) x.note = "no ranges";
    }

    void Topology(const Mesh& all, bool rigged) {
        Measure& x = card.Get("topology");
        x.applies = rigged;
        if (!rigged) return;
        const PolyMesh pm = PolyMesh::FromMesh(all);
        int quads = 0;
        double cornerSum = 0;
        for (int f = 0; f < (int)pm.faces.size(); ++f) {
            const PolyFace& face = pm.faces[(std::size_t)f];
            if (face.Size() != 4) continue;
            ++quads;
            float smallest = 180.0f;
            for (int k = 0; k < 4; ++k) {
                const Vec3 a = pm.verts[(std::size_t)face.verts[(std::size_t)((k + 3) % 4)]], b = pm.verts[(std::size_t)face.verts[(std::size_t)k]], c = pm.verts[(std::size_t)face.verts[(std::size_t)((k + 1) % 4)]];
                const Vec3 u = a - b, v = c - b;
                const float lu = u.Magnitude(), lv = v.Magnitude();
                if (lu < 1e-12f || lv < 1e-12f) { smallest = 0; continue; }
                smallest = std::min(smallest, std::acos(std::clamp(Vec3::Dot(u, v) / (lu * lv), -1.0f, 1.0f)) * 57.2957795f);
            }
            cornerSum += smallest;
        }
        int slivers = 0;
        for (int t = 0; t < all.TriangleCount(); ++t) {
            const Vec3 p[3] = {all.vertices[(std::size_t)all.triangles[(std::size_t)t * 3]], all.vertices[(std::size_t)all.triangles[(std::size_t)t * 3 + 1]], all.vertices[(std::size_t)all.triangles[(std::size_t)t * 3 + 2]]};
            float smallest = 180.0f;
            for (int k = 0; k < 3; ++k) {
                const Vec3 u = p[(k + 1) % 3] - p[k], v = p[(k + 2) % 3] - p[k];
                const float lu = u.Magnitude(), lv = v.Magnitude();
                smallest = lu < 1e-12f || lv < 1e-12f ? 0.0f : std::min(smallest, std::acos(std::clamp(Vec3::Dot(u, v) / (lu * lv), -1.0f, 1.0f)) * 57.2957795f);
            }
            if (smallest < 10.0f) ++slivers;
        }
        const float quadShare = pm.faces.empty() ? 0.0f : (float)quads / (float)pm.faces.size();
        const float meanCorner = quads ? (float)(cornerSum / quads) : 0.0f;
        const float sliverShare = all.TriangleCount() ? (float)slivers / (float)all.TriangleCount() : 1.0f;
        const bool q = quadShare >= 0.90f, c = meanCorner >= 70.0f, s = sliverShare <= 0.01f;
        x.score = ((q ? 1 : 0) + (c ? 1 : 0) + (s ? 1 : 0)) / 3.0f;
        x.gatePassed = q && c && s;
        char buf[128];
        std::snprintf(buf, sizeof buf, "quads %.2f corner %.0f slivers %.3f", (double)quadShare, (double)meanCorner, (double)sliverShare);
        x.note = buf;
    }

    void Silhouette(const Mesh& all) {
        Measure& x = card.Get("silhouette");
        const Value* outline = spec.Get("outline");
        const std::pair<const char*, ViewSide> sides[] = {{"front", ViewSide::Front}, {"side", ViewSide::Right}, {"top", ViewSide::Top}};
        float sum = 0;
        int n = 0;
        bool all3 = true;
        for (const auto& s : sides) {
            const std::vector<std::string> rows = Rows(outline ? outline->Get(s.first) : nullptr);
            ++n;
            if (rows.empty()) { all3 = false; x.note += std::string(x.note.empty() ? "" : " ") + s.first + "=none"; continue; }
            const SilhouetteMatch match = CompareSilhouettes(ViewModel(all, s.second, 64), SilhouetteFromText(rows));
            sum += match.overlap;
            if (match.overlap < 0.80f) all3 = false;
            char buf[48];
            std::snprintf(buf, sizeof buf, "%s=%.2f", s.first, (double)match.overlap);
            x.note += (x.note.empty() ? "" : " ") + std::string(buf);
        }
        x.score = n ? sum / (float)n : 0.0f;
        x.gatePassed = all3;
    }

    void Materials(const std::vector<GameObject*>& objects) {
        Measure& x = card.Get("materials");
        bool uvs = true, slotsOk = true;
        int stretched = 0, tris = 0;
        std::vector<double> density;   // sqrt(uv area / surface area) per triangle, weighted by area
        std::vector<double> weight;
        for (GameObject* g : objects) {
            const Mesh& m = g->GetComponent<MeshRenderer>()->mesh;
            const bool cu = m.HasCornerUVs(), vu = m.HasUVs();
            if (!cu && !vu) { uvs = false; continue; }
            MeshCheckLimits lim;
            lim.allowOpenEdges = true;
            const MeshCheckReport rep = CheckMesh(m, lim);
            if (const MeshCheckRow* row = rep.Find("uv_stretch")) stretched += row->count;
            tris += m.TriangleCount();
            for (int t = 0; t < m.TriangleCount(); ++t) {
                Vec2 uv[3];
                Vec3 p[3];
                for (int k = 0; k < 3; ++k) {
                    const int v = m.triangles[(std::size_t)t * 3 + k];
                    p[k] = m.vertices[(std::size_t)v];
                    uv[k] = cu ? m.cornerUVs[(std::size_t)t * 3 + k] : m.uvs[(std::size_t)v];
                }
                const double area = 0.5 * Vec3::Cross(p[1] - p[0], p[2] - p[0]).Magnitude();
                const double uvArea = 0.5 * std::fabs((double)(uv[1].x - uv[0].x) * (uv[2].y - uv[0].y) - (double)(uv[2].x - uv[0].x) * (uv[1].y - uv[0].y));
                if (area < 1e-12) continue;
                density.push_back(std::sqrt(uvArea / area));
                weight.push_back(area);
            }
            if (m.HasSlots() && m.SlotCount() > (int)m.slotColors.size()) slotsOk = false;
        }
        double cv = 1.0;
        if (!density.empty()) {
            double w = 0, mean = 0, var = 0;
            for (std::size_t i = 0; i < density.size(); ++i) { w += weight[i]; mean += weight[i] * density[i]; }
            mean /= w;
            for (std::size_t i = 0; i < density.size(); ++i) var += weight[i] * (density[i] - mean) * (density[i] - mean);
            var /= w;
            cv = mean > 1e-12 ? std::sqrt(var) / mean : 1.0;
        }
        const float stretchShare = tris ? (float)stretched / (float)tris : 1.0f;
        const bool s = uvs && stretchShare <= 0.02f, d = uvs && cv <= 0.25;
        x.score = ((uvs ? 1 : 0) + (s ? 1 : 0) + (d ? 1 : 0) + (slotsOk ? 1 : 0)) / 4.0f;
        x.gatePassed = uvs;
        char buf[128];
        std::snprintf(buf, sizeof buf, "uvs %s stretch %.3f density_cv %.2f%s", uvs ? "yes" : "NO", (double)stretchShare, cv, slotsOk ? "" : " slot_without_colour");
        x.note = buf;
    }

    void GameReady(GameObject* root, const std::vector<GameObject*>& objects, const Mesh& all) {
        Measure& x = card.Get("game_ready");
        const int tris = all.TriangleCount();
        card.triangles = tris;
        const bool inBudget = tris <= budget;
        // Levels of detail: three levels below the full model on every part.
        int levels = 99;
        for (GameObject* g : objects) {
            auto* group = g->GetComponent<LODGroup>();
            levels = std::min(levels, group ? (int)group->lodMeshes.size() : 0);
        }
        if (objects.empty()) levels = 0;
        const bool lodCount = levels >= 3;
        bool lodShape = lodCount;
        std::string lodNote;
        const float need[3] = {0.95f, 0.90f, 0.80f};
        const ModelView full = ViewModel(all, ViewSide::Front, 64);
        for (int l = 1; l <= std::min(levels, 3); ++l) {
            const Mesh lm = OnlyParts(Combined(root, objects, l), only);
            const float o = CompareSilhouettes(ViewModel(lm, ViewSide::Front, 64), full).overlap;
            if (o < need[l - 1]) lodShape = false;
            char buf[24];
            std::snprintf(buf, sizeof buf, " L%d=%.2f", l, (double)o);
            lodNote += buf;
        }
        // Collision: one box per separate part, on every part object, at most 25% over the model's volume.
        double model = 0, shape = 0;
        for (GameObject* g : objects) {
            const Result r = Run("model.collision", Value::Obj().Set("object", Value::Str(g->Guid())).Set("kind", Value::Str("parts")));
            if (r.ok) { model += Num(r.data.Get("modelVolume")); shape += Num(r.data.Get("shapeVolume")); }
        }
        const double fit = model > 1e-9 ? shape / model : 99.0;
        const bool collision = fit <= 1.25;
        // Pivot at the foot centre: the root's own origin at the middle of the bottom (within 5% of the size, 1 cm up).
        Box b;
        for (const Vec3& v : all.vertices) b.Add(v);
        const Vec3 s = b.Size(), mid = (b.lo + b.hi) * 0.5f;
        const bool pivot = std::fabs(mid.x) <= 0.05f * std::max(s.x, 0.01f) && std::fabs(mid.z) <= 0.05f * std::max(s.z, 0.01f) && std::fabs(b.lo.y) <= std::max(0.01f, 0.01f * s.y);
        x.score = ((inBudget ? 1 : 0) + (lodCount ? 1 : 0) + (lodShape ? 1 : 0) + (collision ? 1 : 0) + (pivot ? 1 : 0)) / 5.0f;
        x.gatePassed = inBudget && lodCount;
        char buf[200];
        std::snprintf(buf, sizeof buf, "tris %d/%d lods %d%s collision x%.2f pivot %s", tris, budget, levels == 99 ? 0 : levels, lodNote.c_str(), fit, pivot ? "foot" : "off");
        x.note = buf;
    }

    void Deformation(bool rigged, const std::vector<GameObject*>& objects) {
        Measure& x = card.Get("deformation");
        x.applies = rigged;
        if (!rigged) return;
        // model.rig.test on every skinned object: each joint bent 90 degrees, volume kept within 10%, no new crossing faces.
        int tested = 0, passed = 0, crossings = 0, skins = 0;
        double worst = 0;
        bool ran = true;
        for (GameObject* g : objects) {
            if (!g->GetComponent<SkinnedMesh>()) continue;
            ++skins;
            const Result r = Run("model.rig.test", Value::Obj().Set("object", Value::Str(g->Guid())));
            if (!r.ok) { ran = false; continue; }
            tested += (int)Num(r.data.Get("tested"));
            if (const Value* js = r.data.Get("joints")) for (const Value& j : js->array) if (j.Get("passed") && j.Get("passed")->boolean) ++passed;
            crossings += (int)Num(r.data.Get("newCrossings"));
            worst = std::max(worst, Num(r.data.Get("worstVolumeChange")));
        }
        x.score = tested ? (float)passed / (float)tested : 0.0f;
        x.gatePassed = ran && skins > 0 && tested > 0 && passed == tested;
        char buf[128];
        std::snprintf(buf, sizeof buf, "%d/%d joints keep their shape bent 90 degrees (worst volume %.1f%%, %d new crossing faces)%s", passed, tested, worst * 100.0, crossings, skins ? "" : "; no skin");
        x.note = buf;
    }

    void Appearance(const std::vector<GameObject*>& objects) {
        Measure& x = card.Get("appearance");
        int smooth = 0, coloured = 0;
        for (GameObject* g : objects) {
            auto* mr = g->GetComponent<MeshRenderer>();
            if (mr->mesh.HasNormals()) ++smooth;
            if (mr->mesh.HasFaceColors() || mr->mesh.HasSlots() || !(mr->color.r == 1 && mr->color.g == 1 && mr->color.b == 1)) ++coloured;
        }
        const float n = objects.empty() ? 1.0f : (float)objects.size();
        x.score = 0.5f * (float)smooth / n + 0.5f * (float)coloured / n;
        char buf[64];
        std::snprintf(buf, sizeof buf, "smooth %d/%d coloured %d/%d", smooth, (int)objects.size(), coloured, (int)objects.size());
        x.note = buf;
    }
};

// Faces of each part as a set of rounded middles, to see which parts an edit moved.
std::map<std::string, std::vector<std::array<long, 3>>> PartFaces(const Mesh& m) {
    std::map<std::string, std::vector<std::array<long, 3>>> out;
    for (int t = 0; t < m.TriangleCount(); ++t) {
        Vec3 c{0, 0, 0};
        for (int k = 0; k < 3; ++k) c = c + m.vertices[(std::size_t)m.triangles[(std::size_t)t * 3 + k]];
        c = c * (1.0f / 3.0f);
        out[m.PartNameOf(t)].push_back({std::lround(c.x * 1000.0f), std::lround(c.y * 1000.0f), std::lround(c.z * 1000.0f)});
    }
    for (auto& kv : out) std::sort(kv.second.begin(), kv.second.end());
    return out;
}

// ---- One model ------------------------------------------------------------------------------------------------------------

GameObject* RootOf(Driver& d, const std::string& name) { return d.ed.scene().Find(name); }

void SavePictures(const Card& card, const Mesh& all) {
    const char* shots = modeltest::ShotDir();
    if (!shots) return;
    std::error_code ec;
    const std::string dir = std::string(shots) + "/bench/" + card.category;
    fs::create_directories(fs::u8path(dir), ec);
    ViewModel(all, ViewSide::Front, 192, ViewLook::Picture()).ToImage(2).SavePNG(dir + "/" + card.id + "_front.png");
    ViewModel(all, ViewSide::Corner, 192, ViewLook::Picture()).ToImage(2).SavePNG(dir + "/" + card.id + "_corner.png");
}

/// Build one model from its spec's steps, then score it.
Card BuildAndScore(Driver& d, const std::string& category, int budget, const Value& spec) {
    Card card = NewCard();
    card.category = category;
    card.id = Str(spec.Get("id"), "?");
    const std::string object = Str(spec.Get("object"));
    const Clock::time_point t0 = Clock::now();
    Scorer sc{d, card, spec, (int)Num(spec.Get("budget"), budget)};
    // Build: the spec's commands, in order.
    card.built = true;
    if (const Value* steps = spec.Get("steps"))
        for (const Value& st : steps->array) {
            const Result r = sc.Run(Str(st.Get("command")), st.Get("args") ? *st.Get("args") : Value::Obj());
            if (!r.ok) { card.built = false; card.buildError = Str(st.Get("command")) + ": " + r.error.message; break; }
        }
    GameObject* root = card.built ? RootOf(d, object) : nullptr;
    if (card.built && !root) { card.built = false; card.buildError = "no object called " + object; }
    std::vector<GameObject*> objects;
    if (root) MeshObjects(root, objects);
    if (card.built && objects.empty()) { card.built = false; card.buildError = object + " has no model"; }
    if (!card.built) {
        for (Measure& x : card.m) { x.score = 0; x.gatePassed = !x.gated; x.note = "not built"; }
        card.Finish();
        return card;
    }
    // The finish every model gets (counted as its commands): picture wrap on every part, then levels of detail.
    const bool finish = !spec.Get("finish") || !spec.Get("finish")->IsBool() || spec.Get("finish")->boolean;
    // OKAY_BENCH_REPAIR=1: run model.repair (which cuts parts that pass through each other) on every part first, to
    // measure what the repair fixes; not part of the scored recipe.
    const bool repairFirst = std::getenv("OKAY_BENCH_REPAIR") != nullptr;
    if (repairFirst)
        for (GameObject* g : objects) {
            const Result r = sc.Run("model.repair", Value::Obj().Set("object", Value::Str(g->Guid())));
            if (r.ok && r.data.Get("left")) for (const Value& l : r.data.Get("left")->array) std::printf("    repair left: %s\n", Str(&l).c_str());
        }
    if (finish)
        for (GameObject* g : objects) {
            sc.Run("model.apply", Value::Obj().Set("object", Value::Str(g->Guid())).Set("op", Value::Str("unwrap")));
            sc.Run("model.lod", Value::Obj().Set("object", Value::Str(g->Guid())));
        }
    if (const Value* o = spec.Get("only")) for (const Value& v : o->array) sc.only.push_back(Str(&v));
    const Mesh whole = Combined(root, objects);
    const Mesh all = OnlyParts(whole, sc.only);
    if (std::getenv("OKAY_BENCH_PARTS")) {
        std::map<std::string, int> names;
        for (const std::string& n : whole.partNames) names[n.substr(0, n.find('/'))]++;
        Box b;
        for (const Vec3& v : all.vertices) b.Add(v);
        std::printf("    parts of %s (%d triangles, %.2f x %.2f x %.2f):", card.id.c_str(), all.TriangleCount(), (double)b.Size().x, (double)b.Size().y, (double)b.Size().z);
        for (const auto& kv : names) std::printf(" %s(%d)", kv.first.c_str(), kv.second);
        std::printf("\n");
    }
    const bool rigged = spec.Get("rigged") && spec.Get("rigged")->IsBool() && spec.Get("rigged")->boolean;
    sc.Integrity(objects);
    sc.Proportions(all);
    sc.Topology(all, rigged);
    sc.Silhouette(all);
    sc.Materials(objects);
    sc.GameReady(root, objects, all);
    sc.Deformation(rigged, objects);
    sc.Appearance(objects);
    SavePictures(card, all);
    // Editability last (it changes the model): one change, and the parts it should not touch must stay.
    Measure& ed = card.Get("editability");
    if (const Value* edit = spec.Get("edit")) {
        const auto before = PartFaces(whole);
        Value args = edit->Get("args") ? *edit->Get("args") : Value::Obj();
        const Result r = sc.Run(Str(edit->Get("command")), args);
        std::vector<GameObject*> after;
        MeshObjects(RootOf(d, object), after);
        const auto now = PartFaces(Combined(root, after));
        std::vector<std::string> changes;
        if (const Value* ch = edit->Get("changes")) for (const Value& v : ch->array) changes.push_back(Str(&v));
        std::size_t kept = 0, total = 0;
        bool movedSomething = false;
        for (const auto& kv : before) {
            bool expected = false;
            for (const std::string& c : changes) if (Contains(kv.first, c)) expected = true;
            auto it = now.find(kv.first);
            const bool same = it != now.end() && it->second == kv.second;
            if (expected) { if (!same) movedSomething = true; continue; }
            total += kv.second.size();
            if (same) kept += kv.second.size();
        }
        for (const auto& kv : now) if (!before.count(kv.first)) for (const std::string& c : changes) if (Contains(kv.first, c)) movedSomething = true;   // a new part
        const float share = total ? (float)kept / (float)total : (movedSomething ? 1.0f : 0.0f);
        ed.score = r.ok && movedSomething ? share : 0.0f;
        ed.gatePassed = r.ok && movedSomething && share >= 0.95f;
        char buf[96];
        std::snprintf(buf, sizeof buf, "%s; untouched parts kept %.2f%s", r.ok ? "ran" : "refused", (double)share, movedSomething ? "" : "; the change moved nothing");
        ed.note = buf;
    } else {
        ed.score = 0;
        ed.gatePassed = false;
        ed.note = "no edit possible";
    }
    card.seconds = Secs(t0);
    card.Finish();
    return card;
}

// ---- The table --------------------------------------------------------------------------------------------------------------

std::string Fixed(double v, int decimals = 2) { char b[32]; std::snprintf(b, sizeof b, "%.*f", decimals, v); return b; }

std::string Table(const std::vector<Card>& cards) {
    std::ostringstream o;
    o << "| Category | Model | Pass | Score | Integrity | Proportions | Silhouette | Materials | Game ready | Edit | Tris | Cmds | Failing gates |\n";
    o << "|---|---|---|---|---|---|---|---|---|---|---|---|---|\n";
    for (const Card& c : cards) {
        auto sc = [&](const char* n) { for (const Measure& x : c.m) if (std::string(x.name) == n) return x.applies ? Fixed(x.score) : std::string("-"); return std::string("?"); };
        o << "| " << c.category << " | " << c.id << " | " << (c.passed ? "yes" : "no") << " | " << Fixed(c.total) << " | " << sc("integrity") << " | "
          << sc("proportions") << " | " << sc("silhouette") << " | " << sc("materials") << " | " << sc("game_ready") << " | " << sc("editability") << " | "
          << c.triangles << " | " << c.commands << " | " << (c.built ? c.FailedGates() : "not built: " + c.buildError) << " |\n";
    }
    return o.str();
}

std::string Summary(const std::vector<Card>& cards) {
    std::ostringstream o;
    std::map<std::string, std::vector<const Card*>> byCat;
    for (const Card& c : cards) byCat[c.category].push_back(&c);
    int pass = 0;
    double sum = 0;
    for (const Card& c : cards) { if (c.passed) ++pass; sum += c.total; }
    o << "Models: " << cards.size() << ", passed: " << pass << ", average score: " << Fixed(cards.empty() ? 0 : sum / cards.size()) << "\n\n";
    o << "| Category | Passed | Average score | Gates failed most often |\n|---|---|---|---|\n";
    for (const auto& kv : byCat) {
        std::map<std::string, int> gates;
        int p = 0;
        double s = 0;
        for (const Card* c : kv.second) {
            if (c->passed) ++p;
            s += c->total;
            for (const Measure& x : c->m) if (x.applies && x.gated && !x.gatePassed) ++gates[x.name];
        }
        std::vector<std::pair<int, std::string>> g;
        for (const auto& kg : gates) g.push_back({-kg.second, kg.first});
        std::sort(g.begin(), g.end());
        std::string worst;
        for (std::size_t i = 0; i < g.size() && i < 3; ++i) worst += (i ? ", " : "") + g[i].second + " (" + std::to_string(-g[i].first) + ")";
        o << "| " << kv.first << " | " << p << "/" << kv.second.size() << " | " << Fixed(s / kv.second.size()) << " | " << (worst.empty() ? "-" : worst) << " |\n";
    }
    return o.str();
}

void PrintNotes(const Card& c) {
    std::printf("  %-10s %-22s %s score %.2f (%d cmds, %.1f s)\n", c.category.c_str(), c.id.c_str(), c.passed ? "PASS" : "fail", (double)c.total, c.commands, c.seconds);
    if (!c.built) { std::printf("      not built: %s\n", c.buildError.c_str()); return; }
    for (const Measure& x : c.m)
        if (x.applies) std::printf("      %-12s %.2f%s %s\n", x.name, (double)x.score, x.gated ? (x.gatePassed ? "  " : " X") : "  ", x.note.c_str());
}

// ---- The harness checks itself ------------------------------------------------------------------------------------------------

void Fixtures(Driver& d) {
    RUN_SUITE("The harness scores a known-good and a known-bad model as expected");
    // A 0.6 m cube: true sizes and square outlines. It is built, unwrapped and given LODs like every model.
    const Value good = modeltest::J(R"({"id":"fixture_box","object":"FixtureBox",
        "steps":[{"command":"model.shape","args":{"kind":"box","width":0.6,"height":0.6,"depth":0.6,"name":"FixtureBox","pivot":"bottom"}}],
        "size":{"height":[0.58,0.62],"long":[0.58,0.62],"short":[0.58,0.62]},
        "outline":{"front":["####","####","####","####"],"side":["####","####","####","####"],"top":["####","####","####","####"]},
        "edit":{"command":"model.apply","args":{"object":"FixtureBox","op":"stretch","args":{"axis":"y","factor":1.5}},"changes":["FixtureBox"]}})");
    Card g = BuildAndScore(d, "fixture", 5000, good);
    PrintNotes(g);
    CHECK(g.built);
    CHECK(g.Get("integrity").gatePassed && g.Get("integrity").score == 1.0f);
    CHECK(g.Get("proportions").gatePassed && g.Get("proportions").score == 1.0f);
    CHECK(g.Get("silhouette").gatePassed && g.Get("silhouette").score > 0.95f);
    CHECK(g.Get("materials").gatePassed);   // unwrapped by the finish
    CHECK(g.Get("game_ready").gatePassed);  // 12 triangles, 3 levels below the full one
    CHECK(!g.Get("topology").applies && !g.Get("deformation").applies);
    CHECK(g.commands >= 3);
    // The same box with a hole cut in its top, judged against the wrong sizes and a triangle outline.
    const Value bad = modeltest::J(R"({"id":"fixture_bad","object":"FixtureBad",
        "steps":[{"command":"model.shape","args":{"kind":"box","width":0.6,"height":0.6,"depth":0.6,"name":"FixtureBad","pivot":"bottom"}},
                 {"command":"model.apply","args":{"object":"FixtureBad","op":"delete_faces","pick":{"side":"+y"}}}],
        "size":{"height":[1.5,2.0]},
        "outline":{"front":["   #   ","  ###  "," ##### ","#######"],"side":["####","####"],"top":["####","####"]}})");
    Card b = BuildAndScore(d, "fixture", 5000, bad);
    PrintNotes(b);
    CHECK(b.built);
    if (!std::getenv("OKAY_BENCH_REPAIR"))   // (with the repair run first, its hole is filled)
        CHECK(!b.Get("integrity").gatePassed && b.Get("integrity").note.find("open_edges") != std::string::npos);
    CHECK(!b.Get("proportions").gatePassed && b.Get("proportions").score == 0.0f);
    CHECK(!b.Get("silhouette").gatePassed && b.Get("silhouette").score < g.Get("silhouette").score);
    CHECK(!b.Get("editability").gatePassed);   // no edit given
    CHECK(!b.passed && b.total < g.total);
    // A recipe whose command is refused is reported as not built, not counted as a model.
    const Value broken = modeltest::J(R"({"id":"fixture_broken","object":"Nothing","steps":[{"command":"model.template.make","args":{"template":"no_such_template"}}]})");
    Card n = BuildAndScore(d, "fixture", 5000, broken);
    CHECK(!n.built && !n.passed && n.total == 0.0f);
}

// ---- The 45 models --------------------------------------------------------------------------------------------------------------

void Benchmark(Driver& d) {
    RUN_SUITE("The benchmark: 45 models through the commands, scored (a baseline: low scores do not fail the test)");
    const std::string dir = std::string(OKAY_TESTS_DIR) + "/model_bench";
    const char* categories[] = {"humans", "animals", "vehicles", "furniture", "buildings", "machinery", "vegetation", "clothing", "unfamiliar"};
    std::vector<Card> cards;
    int models = 0;
    for (const char* cat : categories) {
        TEST_STEP(cat);
        std::ifstream f(dir + "/" + cat + ".json", std::ios::binary);
        std::stringstream ss;
        ss << f.rdbuf();
        Value doc;
        std::string why;
        const bool read = json::Parse(ss.str(), doc, &why);
        if (!read) std::printf("  %s.json does not read: %s\n", cat, why.c_str());
        CHECK(read);
        const Value* list = doc.Get("models");
        CHECK(list && list->IsArray() && list->array.size() == 5);
        if (!list) continue;
        const int budget = (int)Num(doc.Get("budget"), 5000);
        for (const Value& spec : list->array) {
            // OKAY_BENCH_ONLY=id,id: build and score only those models (for working on a few; the full run checks all 45).
            if (const char* only = std::getenv("OKAY_BENCH_ONLY")) {
                const std::string ids = std::string(",") + only + ",";
                const Value* idv = spec.Get("id");
                if (!idv || !idv->IsString() || ids.find("," + idv->string + ",") == std::string::npos) { ++models; continue; }
            }
            Card c = BuildAndScore(d, cat, budget, spec);
            PrintNotes(c);
            // The harness's own check: the recipe's commands run (a recipe that no longer builds is a data error).
            if (!c.built) std::printf("  FAILED TO BUILD: %s %s: %s\n", cat, c.id.c_str(), c.buildError.c_str());
            CHECK(c.built);
            cards.push_back(std::move(c));
            ++models;
        }
    }
    CHECK(models == 45);
    const std::string table = Table(cards), summary = Summary(cards);
    std::printf("\n%s\n%s\n", summary.c_str(), table.c_str());
    if (const char* out = std::getenv("OKAY_BENCH_OUT"))
        if (*out) { std::ofstream f(out, std::ios::binary | std::ios::trunc); f << summary << "\n" << table; }
}

} // namespace

int main() {
    RUN_SUITE("model_benchmark");
    Log::console = false;
    Game::Reset();
    Time::ResetForTesting();
    oked::automation::EnsureEditorCommands();
    Driver d;
    // A project folder of its own, so guided models keep their design and model.template.set can change them (the
    // editability measure). Removed at the end.
    std::error_code ec;
    const fs::path project = fs::temp_directory_path() / ("okay_model_bench_" + std::to_string((long long)std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(project / "Assets", ec);
    d.ed.setProjectDir(project.string());
    Fixtures(d);
    Benchmark(d);
    fs::remove_all(project, ec);
    TEST_MAIN_RESULT();
}
