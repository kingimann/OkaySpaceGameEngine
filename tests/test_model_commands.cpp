// The mesh-only half of the model.* automation commands (oked::automation::modelcmd, editor/AutomationModeling.cpp):
// the command's parameters in, its answer out, on a bare Mesh with no scene and no editor. The commands themselves
// (finding the object, one undo step, the collider refit) are checked in tests/test_automation.cpp.
// What is checked here: a box with real sizes, its faces read back, the top picked by rule and pushed out by a real
// distance; a list of steps is all or nothing and equals the same steps one by one; hostile input changes nothing and
// never crashes; the older ids still run; every read-back answer stays under the AI agent's cut-off; guided
// templates give the same model for the same seed.
#include "test_framework.hpp"

#include "AutomationEditor.hpp"
#include "okay/Core/Json.hpp"
#include "okay/Modeling/MeshDescribe.hpp"
#include "okay/Modeling/ModelOpUndo.hpp"   // SameMesh
#include "okay/Modeling/ModelOps.hpp"

#include <cmath>
#include <limits>
#include <set>
#include <string>

using namespace okay;
using automation::Result;
using json::Value;
namespace mc = oked::automation::modelcmd;
namespace code = okay::automation::code;

namespace {

Value J(const std::string& text) {
    Value v;
    std::string why;
    if (!json::Parse(text, v, &why)) { std::cout << "  bad JSON in the test: " << why << "\n"; CHECK(false); }
    return v;
}
std::size_t Chars(const Result& r) { return json::Write(r.ToJson()).size(); }
const std::size_t kCutOff = 8000;   // AgentSettings::resultChars

Mesh Box234() {
    Mesh m;
    const Result r = mc::Shape(J(R"({"kind":"box","width":2,"height":3,"depth":4})"), m);
    CHECK(r.ok);
    return m;
}
float TopOf(const Mesh& m) { Vec3 lo, hi; m.Bounds(lo, hi); return hi.y; }

void ShapeFacesPickApply() {
    RUN_SUITE("A 2 x 3 x 4 box, its six faces, the top picked by rule, pushed out by 1.5");
    Mesh m = Box234();
    Vec3 lo, hi;
    m.Bounds(lo, hi);
    CHECK_NEAR(hi.x - lo.x, 2.0f, 1e-5f);
    CHECK_NEAR(hi.y - lo.y, 3.0f, 1e-5f);
    CHECK_NEAR(hi.z - lo.z, 4.0f, 1e-5f);
    CHECK(m.name.empty());   // saved as it is, not as a named shape rebuilt at the default size

    Result faces = mc::Faces(m, J("{}"));
    CHECK(faces.ok && faces.data.Get("totalFaces")->number == 6 && faces.data.Get("faces")->array.size() == 6);
    CHECK(faces.ok && !faces.data.Get("next"));   // the last page says so by having no "next"
    if (faces.ok) for (const Value& f : faces.data.Get("faces")->array) CHECK(f.Get("corners")->number == 4 && f.Get("triangles")->array.size() == 2);

    Result top = mc::Pick(m, J(R"({"rule":{"side":"+y"}})"));
    CHECK(top.ok && top.data.Get("faceCount")->number == 1 && top.data.Get("triangles")->array.size() == 2);
    std::string list;
    if (top.ok) for (const Value& t : top.data.Get("triangles")->array) list += (list.empty() ? "" : ",") + std::to_string((int)t.number);

    const Mesh before = m;
    Result pushed = mc::Apply(m, J(R"({"op":"push_out","args":{"distance":1.5},"faces":[)" + list + "]}"));
    CHECK(pushed.ok && pushed.data.Get("changed")->boolean);
    CHECK_NEAR(TopOf(m), 1.5f + 1.5f, 1e-4f);
    CHECK(pushed.ok && pushed.data.Get("summary")->string.size() > 5 && pushed.data.Get("problems")->array.empty());
    CHECK(pushed.ok && pushed.data.Get("mesh")->Get("triangles")->number == m.TriangleCount() && pushed.data.Get("mesh")->Get("openEdges")->number == 0);
    CHECK(pushed.ok && pushed.data.Get("newTriangleCount")->number == 8);   // four walls

    // The same by rule instead of numbers, with a direction and an end size.
    Mesh n = before;
    Result byRule = mc::Apply(n, J(R"({"op":"push_out","args":{"distance":1.5,"direction":"+y","end_scale":0.5},"pick":{"side":"+y"}})"));
    CHECK(byRule.ok);
    CHECK_NEAR(TopOf(n), 3.0f, 1e-4f);
    // A rule and numbers together are refused; a rule that matches nothing fails and changes nothing.
    Mesh k = before;
    Result both = mc::Apply(k, J(R"({"op":"push_out","faces":[0],"pick":{"side":"+y"}})"));
    CHECK(!both.ok && both.error.code == code::InvalidParams && modeling::SameMesh(k, before));
    Result none = mc::Apply(k, J(R"({"op":"push_out","pick":{"side":"+y","minArea":1000}})"));
    CHECK(!none.ok && none.error.code == code::Failed && modeling::SameMesh(k, before));
}

void StepsAreAllOrNothing() {
    RUN_SUITE("Steps: four operations in one call equal four single calls; a refused step keeps none of them");
    const char* kSteps[4] = {
        R"({"op":"push_out","pick":{"side":"+y"},"args":{"distance":1}})",
        R"({"op":"inset","pick":{"side":"+z"},"args":{"width":0.4}})",
        R"({"op":"stretch","args":{"axis":"x","factor":2}})",
        R"({"op":"ground"})"};
    Mesh one = Box234();
    for (const char* s : kSteps) CHECK(mc::Apply(one, J(s)).ok);
    Mesh all = Box234();
    Result r = mc::Apply(all, J(std::string(R"({"steps":[)") + kSteps[0] + "," + kSteps[1] + "," + kSteps[2] + "," + kSteps[3] + "]}"));
    CHECK(r.ok && r.data.Get("steps")->array.size() == 4 && r.data.Get("changed")->boolean);
    CHECK(modeling::SameMesh(one, all));

    // The second step asks for a million copies: over the triangle budget, so the first step is not kept either.
    const Mesh start = Box234();
    Mesh m = start;
    r = mc::Apply(m, J(std::string(R"({"steps":[)") + kSteps[0] + R"(,{"op":"grid_array","args":{"count_x":100,"count_y":100,"count_z":100}}]})"));
    CHECK(!r.ok && r.error.code == code::Failed && modeling::SameMesh(m, start));
    CHECK(!r.ok && r.error.message.find("Step 2 of 2") != std::string::npos && r.error.details.Get("step") && r.error.details.Get("step")->number == 2);
    // A step with a key that is not one is refused by name; so are an empty list and 'op' beside 'steps'.
    r = mc::Apply(m, J(R"({"steps":[{"op":"ground","distanse":1}]})"));
    CHECK(!r.ok && r.error.code == code::InvalidParams && r.error.message.find("distanse") != std::string::npos);
    CHECK(!mc::Apply(m, J(R"({"steps":[]})")).ok);
    CHECK(!mc::Apply(m, J(R"({"op":"ground","steps":[{"op":"ground"}]})")).ok);
    CHECK(modeling::SameMesh(m, start));
}

void HostileInput() {
    RUN_SUITE("Hostile input: a huge face number, a number that is not one, a half number, an unknown operation or setting");
    const Mesh start = Box234();
    Mesh m = start;
    Result r = mc::Apply(m, J(R"({"op":"push_out","faces":[1e300]})"));
    CHECK(!r.ok && r.error.code == code::Failed && modeling::SameMesh(m, start));
    r = mc::Apply(m, J(R"({"op":"push_out","faces":[-1e300]})"));
    CHECK(!r.ok && modeling::SameMesh(m, start));
    r = mc::Apply(m, J(R"({"op":"push_out","faces":[0.5]})"));
    CHECK(!r.ok && r.error.code == code::InvalidParams && modeling::SameMesh(m, start));
    r = mc::Apply(m, J(R"({"op":"push_out","faces":"all"})"));
    CHECK(!r.ok && r.error.code == code::InvalidParams);
    r = mc::Apply(m, J(R"({"op":"no_such_thing"})"));
    CHECK(!r.ok && r.error.code == code::InvalidParams && modeling::SameMesh(m, start));
    r = mc::Apply(m, J(R"({})"));
    CHECK(!r.ok && r.error.code == code::InvalidParams);
    r = mc::Apply(m, J(R"({"op":"push_out","faces":[0],"args":{"how_far":2}})"));
    CHECK(!r.ok && r.error.code == code::Failed && r.error.message.find("how_far") != std::string::npos && modeling::SameMesh(m, start));
    r = mc::Apply(m, J(R"({"op":"push_out","faces":[0],"args":{"distance":[1]}})"));
    CHECK(!r.ok && r.error.code == code::InvalidParams);
    // A distance that is not a number cannot be written in JSON, so it is built by hand (a script host can hand one over).
    for (double bad : {std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity()}) {
        Value p = Value::Obj().Set("op", Value::Str("push_out")).Set("faces", Value::Arr().Push(Value::Num(0)))
            .Set("args", Value::Obj().Set("distance", Value::Num(bad)));
        r = mc::Apply(m, p);
        CHECK(!r.ok && r.error.code == code::Failed && modeling::SameMesh(m, start));
    }
    r = mc::Apply(m, J(R"({"op":"bevel_edges","edges":[[0,1,2]]})"));
    CHECK(!r.ok && r.error.code == code::InvalidParams);
    r = mc::Apply(m, J(R"({"op":"bevel_edges","edges":[[0,99999]]})"));
    CHECK(!r.ok && r.error.code == code::Failed && modeling::SameMesh(m, start));
    r = mc::Apply(m, J(R"({"op":"boolean","other":"Nobody"})"));
    CHECK(!r.ok && r.error.code == code::NotFound && modeling::SameMesh(m, start));

    // A repeated face number counts once: the same result as the list without the repeat.
    Mesh a = start, b = start;
    CHECK(mc::Apply(a, J(R"({"op":"push_out","faces":[0,1,0,1,1],"args":{"distance":1}})")).ok);
    CHECK(mc::Apply(b, J(R"({"op":"push_out","faces":[0,1],"args":{"distance":1}})")).ok);
    CHECK(modeling::SameMesh(a, b) && !modeling::SameMesh(a, start));

    // The rules and the read-back commands refuse what they cannot read.
    CHECK(!mc::Pick(start, J(R"({"rule":{"side":"up"}})")).ok);
    CHECK(!mc::Pick(start, J(R"({"rule":{"sde":"+y"}})")).ok);
    CHECK(!mc::Pick(start, J(R"({"rule":{"like":99999}})")).ok);
    CHECK(!mc::Pick(start, J(R"({})")).ok);
    CHECK(!mc::Faces(start, J(R"({"first":-1})")).ok);
    CHECK(mc::Faces(start, J(R"({"first":1e300})")).ok);   // past the end: an empty page, not a crash
    CHECK(!mc::Check(start, J(R"({"limits":{"maxTriangels":5}})")).ok);
}

void OlderIds() {
    RUN_SUITE("The older ids still run: Easy amounts unless a setting is given; a part repair is kept");
    Mesh m = Box234();
    Result r = mc::Apply(m, J(R"({"op":"push.out","faces":[)" + std::string("0") + "]}"));
    CHECK(r.ok && r.data.Get("changed")->boolean);
    Mesh same = Box234();
    CHECK(mc::Apply(same, J(R"({"op":"push_out","faces":[0],"args":{"distance":0.3}})")).ok && modeling::SameMesh(m, same));   // push.out is 0.3 out
    Mesh further = Box234();
    CHECK(mc::Apply(further, J(R"({"op":"push.out","faces":[0],"args":{"distance":2}})")).ok && !modeling::SameMesh(further, same));     // unless a distance is given
    r = mc::Apply(m, J(R"({"op":"push.out"})"));
    CHECK(!r.ok && r.error.code == code::Failed);   // needs faces

    Mesh s = Box234();
    const int tris = s.TriangleCount();
    r = mc::Apply(s, J(R"({"op":"shape.subdivide"})"));
    CHECK(r.ok && r.data.Get("mesh")->Get("triangles")->number == tris * 4);
    CHECK(mc::Apply(s, J(R"({"op":"shape.subdiv_+_smooth"})")).ok);
    Mesh q = Box234();
    CHECK(mc::Apply(q, J(R"({"op":"squash","strength":1})")).ok);
    CHECK_NEAR(TopOf(q), 0.75f, 1e-4f);   // half as tall
    Mesh p = Box234();
    CHECK(mc::Apply(p, J(R"({"op":"paint.all","faces":[0],"color":{"r":1,"g":0,"b":0}})")).ok);
    CHECK(p.HasFaceColors() && p.triColors.size() == (std::size_t)p.TriangleCount() && p.triColors.back().r == 1.0f && p.triColors.back().g == 0.0f);

    // fix.problems: the box with its top removed is open; the repair closes it and the answer is a success with no problems.
    Mesh open = Box234();
    r = mc::Apply(open, J(R"({"op":"delete_faces","pick":{"side":"+y"}})"));
    CHECK(r.ok && !r.data.Get("problems")->array.empty());   // open edges are reported at once
    const int openTris = open.TriangleCount();
    r = mc::Apply(open, J(R"({"op":"fix.problems"})"));
    CHECK(r.ok && open.TriangleCount() > openTris && r.data.Get("mesh")->Get("openEdges")->number == 0);
    // "check": false skips the health check (a caller in the middle of many edits).
    r = mc::Apply(open, J(R"({"op":"ground","check":false})"));
    CHECK(r.ok && !r.data.Get("problems"));
}

void AnswersStayShort() {
    RUN_SUITE("Every read-back answer stays under the AI agent's cut-off, and the pages give each face once");
    const Mesh big = Mesh::Sphere(1.0f, 50, 100);   // about 5,000 faces
    Result page = mc::Faces(big, J(R"({"max":500})"));
    CHECK(page.ok && page.data.Get("totalFaces")->number >= 4900);
    CHECK(Chars(page) < kCutOff);
    CHECK(page.ok && page.data.Get("count")->number >= 20 && page.data.Get("next"));
    CHECK(Chars(mc::Faces(big, J("{}"))) < kCutOff);
    // Paging: follow "next" to the end; every face number comes exactly once.
    std::set<int> seen;
    int first = 0, pages = 0, total = page.ok ? (int)page.data.Get("totalFaces")->number : 0;
    bool tooLong = false;
    while (pages < 1000) {
        const Result p = mc::Faces(big, J("{\"max\":500,\"first\":" + std::to_string(first) + "}"));
        if (!p.ok) break;
        ++pages;
        tooLong = tooLong || Chars(p) >= kCutOff;
        for (const Value& f : p.data.Get("faces")->array) CHECK(seen.insert((int)f.Get("face")->number).second);
        const Value* next = p.data.Get("next");
        if (!next) break;
        first = (int)next->number;
    }
    CHECK(!tooLong && (int)seen.size() == total && pages > 1);
    std::cout << "  " << total << " faces in " << pages << " pages\n";

    Result picked = mc::Pick(big, J(R"({"rule":{}})"));   // everything
    // (the sphere's triangles at the two poles have no area and belong to no face, so not every triangle is picked)
    CHECK(picked.ok && picked.data.Get("truncated") && picked.data.Get("faceCount")->number == total && Chars(picked) < kCutOff);
    CHECK(picked.ok && picked.data.Get("triangleCount")->number > 9000 && picked.data.Get("triangleCount")->number <= big.TriangleCount());

    Result ops = mc::Ops(J("{}"));
    CHECK(ops.ok && ops.data.Get("ops")->array.size() >= 10 && ops.data.Get("ops")->array.size() == modeling::ModelOps().size());
    CHECK(Chars(ops) < kCutOff);
    std::size_t longest = 0;
    for (const modeling::ModelOpDef& d : modeling::ModelOps()) {
        const Result one = mc::Ops(J(std::string(R"({"op":")") + d.id + "\"}"));
        CHECK(one.ok && one.data.Get("op")->Get("settings")->array.size() == d.params.size());
        longest = std::max(longest, Chars(one));
    }
    CHECK(longest < kCutOff);
    std::cout << "  model.ops: the list is " << Chars(ops) << " characters, the longest single operation " << longest << "\n";
    Result alias = mc::Ops(J(R"({"op":"push.out"})"));
    CHECK(alias.ok && alias.data.Get("op")->Get("id")->string == "push_out");
    const Value* distance = alias.ok ? &alias.data.Get("op")->Get("settings")->array[0] : nullptr;
    CHECK(distance && distance->Get("id")->string == "distance" && distance->Get("unit")->string == "units" && distance->Get("default")->number == 0.3);
    CHECK(!mc::Ops(J(R"({"op":"nope"})")).ok);

    CHECK(std::string(mc::Guide()).size() < kCutOff - 200 && std::string(mc::Guide()).find("+y is up") != std::string::npos);
    Result check = mc::Check(big, J("{}"));
    CHECK(check.ok && Chars(check) < kCutOff && check.data.Get("checks")->array.size() == 12);
    CHECK(json::Write(mc::Info(big)).size() < kCutOff);
}

void CheckAndInfo() {
    RUN_SUITE("model.check and model.info on a sound box and on an open one");
    const Mesh box = Box234();
    Result r = mc::Check(box, J("{}"));
    CHECK(r.ok && r.data.Get("ok")->boolean && r.data.Get("faces")->number == 6);
    Mesh open = box;
    CHECK(mc::Apply(open, J(R"({"op":"delete_faces","pick":{"side":"+y"},"check":false})")).ok);
    r = mc::Check(open, J("{}"));
    CHECK(r.ok && !r.data.Get("ok")->boolean);
    r = mc::Check(open, J(R"({"limits":{"allowOpenEdges":true}})"));
    CHECK(r.ok && r.data.Get("ok")->boolean);
    r = mc::Check(box, J(R"({"limits":{"maxTriangles":4}})"));
    CHECK(r.ok && !r.data.Get("ok")->boolean);
    const Value info = mc::Info(box);
    CHECK(info.Get("triangles")->number == 12 && info.Get("faces")->number == 6 && info.Get("fourSided")->number == 6 && info.Get("openEdges")->number == 0);
    CHECK(info.Get("size")->array.size() == 3 && info.Get("size")->array[1].number == 3 && info.Get("boundsMax")->Get("z")->number == 2);
    CHECK_NEAR((float)info.Get("volume")->number, 24.0f, 1e-3f);
}

void ShapeKinds() {
    RUN_SUITE("model.shape: every kind makes a closed shape that faces out; bad sizes are refused by name");
    const char* kGood[] = {
        R"({"kind":"cylinder","radius":2,"height":5,"sides":8})",
        R"({"kind":"sphere","radius":1.5,"rings":6,"sides":10})",
        R"({"kind":"cone","radius":1,"height":2,"sides":6})",
        R"({"kind":"prism","sides":5,"radius":1,"height":3})",
        R"({"kind":"stairs","steps":4,"width":2,"height":1,"depth":3})",
        R"({"kind":"lathe","points":[[0,0],[1,0],[1,2],[0,2]],"sides":8})",
        R"({"kind":"outline","points":[[0,0],[2,0],[2,1],[0,1]],"depth":0.5})",
        R"({"kind":"outline","points":[[0,0],[0,1],[2,1],[2,0]],"depth":0.5})",   // clockwise: turned round
        R"({"kind":"pipe","points":[[0,0,0],[0,2,0],[2,2,0]],"radius":0.2,"sides":6})",
        R"({"kind":"pipe","points":[[0,0,0],[0,2,0],[2,2,0]],"radius":0.2,"straight":true})",
        R"({"kind":"box","width":1,"height":2,"depth":1,"pivot":"bottom"})"};
    for (const char* text : kGood) {
        Mesh m;
        const Result r = mc::Shape(J(text), m);
        if (!r.ok) std::cout << "  " << text << ": " << r.error.message << "\n";
        CHECK(r.ok && m.TriangleCount() > 0 && m.name.empty());
        const modeling::MeshSummary s = modeling::SummariseMesh(m);
        if (!(s.volume > 0)) std::cout << "  " << text << ": volume " << s.volume << "\n";
        CHECK(s.volume > 0);   // faces point out
    }
    Mesh m;
    CHECK(mc::Shape(J(R"({"kind":"cylinder","radius":2,"height":5,"sides":8})"), m).ok);
    Vec3 lo, hi;
    m.Bounds(lo, hi);
    CHECK_NEAR(hi.y - lo.y, 5.0f, 1e-4f);
    CHECK_NEAR(hi.x - lo.x, 4.0f, 1e-3f);
    CHECK(mc::Shape(J(R"({"kind":"box","width":1,"height":2,"depth":1,"pivot":"bottom"})"), m).ok);
    m.Bounds(lo, hi);
    CHECK_NEAR(lo.y, 0.0f, 1e-5f);
    CHECK_NEAR(hi.y, 2.0f, 1e-5f);

    const Mesh keep = m;
    const char* kBad[] = {
        R"({"kind":"box","width":-1})", R"({"kind":"box","height":0})", R"({"kind":"box","depth":1e30})", R"({"kind":"box","width":"wide"})",
        R"({"kind":"cylinder","sides":2})", R"({"kind":"cylinder","sides":100000})", R"({"kind":"cylinder","sides":6.5})",
        R"({"kind":"sphere","rings":0})", R"({"kind":"stairs","steps":0})",
        R"({"kind":"lathe"})", R"({"kind":"lathe","points":[[1,0]]})", R"({"kind":"lathe","points":[[-1,0],[1,1]]})", R"({"kind":"lathe","points":[[1,0,3],[1,1,3]]})",
        R"({"kind":"outline","points":[[0,0],[2,0],[1,0.2],[2,2],[0,2]]})",   // a dent
        R"({"kind":"outline","points":[[0,0],[1,0],[2,0]]})",                  // no area
        R"({"kind":"pipe","points":[[0,0,0]]})", R"({"kind":"pipe","points":[[0,0,0],[0,1,0]],"radius":0})",
        R"({"kind":"teapot"})"};
    for (const char* text : kBad) {
        const Result r = mc::Shape(J(text), m);
        if (r.ok) std::cout << "  accepted: " << text << "\n";
        CHECK(!r.ok && r.error.code == code::InvalidParams && r.error.message.size() > 10);
    }
    CHECK(modeling::SameMesh(m, keep));   // a refusal leaves `out` alone
}

void GuidedTemplates() {
    RUN_SUITE("Guided templates: the list and each template's settings are short; the same seed gives the same model; the check passes");
    Result list = mc::TemplateList(J("{}"));
    CHECK(list.ok && list.data.Get("templates")->array.size() >= 3 && Chars(list) < kCutOff);
    std::size_t longest = 0;
    std::string firstId;
    if (list.ok) for (const Value& t : list.data.Get("templates")->array) {
        const std::string id = t.Get("id")->string;
        if (firstId.empty()) firstId = id;
        const Result one = mc::TemplateList(J("{\"template\":\"" + id + "\"}"));
        CHECK(one.ok && one.data.Get("template")->Get("settings")->array.size() == t.Get("settings")->number);
        longest = std::max(longest, Chars(one));
        if (Chars(one) >= kCutOff) std::cout << "  too long: " << id << " " << Chars(one) << "\n";
    }
    CHECK(longest < kCutOff);
    std::cout << "  " << (list.ok ? list.data.Get("templates")->array.size() : 0) << " templates; the list is " << Chars(list) << " characters, the longest single template " << longest << "\n";
    CHECK(!mc::TemplateList(J(R"({"template":"nope"})")).ok);
    Result some = mc::TemplateList(J(R"({"category":"architecture"})"));
    CHECK(some.ok && !some.data.Get("templates")->array.empty() && some.data.Get("templates")->array.size() < list.data.Get("templates")->array.size());

    // The same seed twice: the same design and the same mesh. Another seed: another design.
    modeling::guided::Recipe a, b, c;
    CHECK(mc::TemplateDesign(J(R"({"template":"fence","seed":7})"), a).ok);
    CHECK(mc::TemplateDesign(J(R"({"template":"fence","seed":7})"), b).ok);
    CHECK(mc::TemplateDesign(J(R"({"template":"fence","seed":8})"), c).ok);
    CHECK(a.Serialize() == b.Serialize() && a.Serialize() != c.Serialize());
    Mesh ma, mb;
    Result made = mc::TemplateMesh(a, ma);
    CHECK(made.ok && mc::TemplateMesh(b, mb).ok);
    CHECK(ma.vertices.size() == mb.vertices.size() && ma.TriangleCount() > 0 && modeling::SameMesh(ma, mb) && ma.name.empty());
    CHECK(made.ok && made.data.Get("vertices")->number == (double)ma.vertices.size());
    Result check = mc::TemplateCheck(a);
    if (check.ok && !check.data.Get("ok")->boolean) std::cout << "  " << json::Write(check.data) << "\n";
    CHECK(check.ok && check.data.Get("ok")->boolean && check.data.Get("parts")->number > 0);

    // A setting that is given wins over the variation; a wrong name, value or design is refused by name.
    const modeling::guided::Template* fence = modeling::guided::Registry::Instance().Find("fence");
    CHECK(fence && !fence->params.empty());
    if (fence) {
        const modeling::guided::ParamDef* num = nullptr;
        for (const auto& p : fence->params) if (!num && p.kind == modeling::guided::ParamDef::Kind::Float && p.max > p.min) num = &p;
        CHECK(num != nullptr);
        if (num) {
            modeling::guided::Recipe d;
            CHECK(mc::TemplateDesign(J("{\"template\":\"fence\",\"seed\":7,\"values\":{\"" + num->id + "\":" + std::to_string(num->max) + "}}"), d).ok);
            CHECK_NEAR((float)d.Param(num->id), (float)num->max, 1e-4f);
            Result r = mc::TemplateDesign(J("{\"template\":\"fence\",\"values\":{\"" + num->id + "\":" + std::to_string(num->max + 1000) + "}}"), d);
            CHECK(!r.ok && r.error.code == code::InvalidParams && r.error.message.find(num->id) != std::string::npos);
            // model.template.set's half: one setting changed on a stored design, the rest kept.
            modeling::guided::Recipe next;
            CHECK(mc::TemplateChange(a, J("{\"setting\":\"" + num->id + "\",\"value\":" + std::to_string(num->min) + "}"), next).ok);
            CHECK_NEAR((float)next.Param(num->id), (float)num->min, 1e-4f);
            CHECK(next.templateId == "fence" && next.slotDesign == a.slotDesign);
            CHECK(!mc::TemplateChange(a, J(R"({"setting":"no_such_setting","value":1})"), next).ok);
            CHECK(!mc::TemplateChange(a, J("{\"setting\":\"" + num->id + "\"}"), next).ok);   // no value
        }
    }
    modeling::guided::Recipe e0;
    // A longer fence has more posts (test_automation's model.template.set check counts on it).
    modeling::guided::Recipe longer;
    Mesh mShort, mLong;
    CHECK(mc::TemplateDesign(J(R"({"template":"fence"})"), e0).ok && mc::TemplateChange(e0, J(R"({"setting":"length","value":12})"), longer).ok);
    CHECK(mc::TemplateMesh(e0, mShort).ok && mc::TemplateMesh(longer, mLong).ok && mLong.vertices.size() > mShort.vertices.size());
    modeling::guided::Recipe e;
    CHECK(!mc::TemplateDesign(J(R"({"template":"no_such_template"})"), e).ok);
    CHECK(!mc::TemplateDesign(J(R"({})"), e).ok);
    CHECK(!mc::TemplateDesign(J(R"({"template":"fence","start":"no_such_start"})"), e).ok);
    CHECK(!mc::TemplateDesign(J(R"({"template":"fence","values":{"no_such_setting":1}})"), e).ok);
    CHECK(!mc::TemplateDesign(J(R"({"template":"fence","designs":{"no_such_part":"x"}})"), e).ok);
    CHECK(!mc::TemplateDesign(J(R"({"template":"fence","seed":-1})"), e).ok);
    CHECK(!mc::TemplateDesign(J(R"({"template":"fence","seed":1,"strength":7})"), e).ok);
    // Every template builds from its defaults and passes its own check.
    if (list.ok) for (const Value& t : list.data.Get("templates")->array) {
        modeling::guided::Recipe r;
        const std::string id = t.Get("id")->string;
        CHECK(mc::TemplateDesign(J("{\"template\":\"" + id + "\",\"values\":{\"detail\":0}}"), r).ok);
        const Result ok = mc::TemplateCheck(r);
        if (!ok.ok || !ok.data.Get("ok")->boolean) std::cout << "  template " << id << ": " << (ok.ok ? json::Write(ok.data) : ok.error.message) << "\n";
        CHECK(ok.ok);
    }
}

} // namespace

int main() {
    ShapeFacesPickApply();
    StepsAreAllOrNothing();
    HostileInput();
    OlderIds();
    AnswersStayShort();
    CheckAndInfo();
    ShapeKinds();
    GuidedTemplates();
    TEST_MAIN_RESULT();
}
