// Link-and-run test of the Visual Script value type (Round 38): engine/include/okay/VisualScript/VsValue.hpp (a
// std::variant of number, bool, Vec3, text, shared lists and maps, object references and colours, with its text forms)
// and engine/src/VisualScript/VsVariables.cpp (the scene and global variable maps and VsSameValue), compiled by
// okay-cl into objects of their own and linked with this test. It makes values of every kind, converts them, changes
// shared lists and maps through copies, keeps them in the variable maps and prints what it saw. Built by okay-cl (/O0
// /O1 /O2) and by MinGW g++, run under Wine; the exit code and the printed text must be the same.
#include "mini.hpp"
#include "okay/VisualScript/VsVariables.hpp"
#include <string>

using okay::vs::VsValue;

// NodeGraph.cpp and ScriptBindings.cpp name objects and components; this test has no scene, so the names are made here.
namespace okay::vs {
std::string VsObjectName(std::uint64_t id) { return id == 7 ? std::string("Lamp") : std::string(); }
bool VsObjectAlive(std::uint64_t id) { return id == 7; }
bool VsComponentAlive(const VsObject& o) { return o.id == 7 && o.comp == 3; }
std::string VsComponentName(const VsObject& o) { return o.comp == 3 ? std::string("Light(Lamp)") : std::string(); }
}  // namespace okay::vs

int main() {
    RUN_SUITE("vs_values");
    // Numbers, bools and text, and the conversions between them.
    VsValue n(3);
    VsValue f(2.5f);
    VsValue t(true);
    VsValue s("4.25");
    VsValue word(std::string("nope"));
    CHECK(n.IsNumber() && n.AsFloat() == 3.0f && n.AsString() == "3");
    CHECK(f.AsString() == "2.5" && f.AsBool());
    CHECK(t.IsBool() && t.AsFloat() == 1.0f && t.AsString() == "true");
    CHECK(s.IsString() && s.AsFloat() == 4.25f);
    CHECK(word.AsFloat() == 0.0f);
    float parsed = 0.0f;
    CHECK(okay::vs::VsParseFinite(" -1.5 ", parsed) && parsed == -1.5f);
    CHECK(!okay::vs::VsParseFinite("3abc", parsed) && !okay::vs::VsParseFinite("", parsed));
    n.SetNumber(7.0f);
    CHECK(n.AsFloat() == 7.0f);
    t.SetBool(false);
    CHECK(!t.AsBool() && t.AsString() == "false");
    // A vector and a colour.
    VsValue v(okay::Vec3(1.0f, -2.0f, 0.5f));
    CHECK(v.IsVec3() && v.AsVec3().y == -2.0f);
    CHECK(v.AsString() == "(1, -2, 0.5)");
    VsValue c = VsValue::Color(1.0f, 0.5f, 0.0f);
    CHECK(c.IsColor() && c.AsString() == "#ff8000ff");
    // Object references and component handles.
    VsValue o = VsValue::Object(7);
    VsValue h = VsValue::ComponentHandle(7, 3, 0);
    CHECK(o.IsObject() && o.AsObjectId() == 7 && o.AsString() == "Lamp");
    CHECK(h.IsComponentHandle() && h.AsString() == "Light(Lamp)");
    // A shared list: a copy of the value is the same list.
    VsValue list = VsValue::MakeArray();
    VsValue alias = list;
    list.AsArray()->push_back(VsValue(1));
    alias.AsArray()->push_back(VsValue("two"));
    alias.AsArray()->push_back(v);
    CHECK(list.AsArray()->size() == 3);
    CHECK(list.AsString() == "[1, two, (1, -2, 0.5)]");
    // A shared map, ordered by key.
    VsValue map = VsValue::MakeMap();
    (*map.AsMap())["b"] = VsValue(2);
    (*map.AsMap())["a"] = list;
    CHECK(map.AsString() == "{a: [1, two, (1, -2, 0.5)], b: 2}");
    // The variable maps: global ones and one per scene (any pointer stands for a scene here).
    okay::vs::ClearGlobalVariables();
    okay::vs::GlobalVariables()["score"] = VsValue(10);
    okay::vs::GlobalVariables()["name"] = VsValue("Ana");
    const okay::Scene* sceneA = reinterpret_cast<const okay::Scene*>(&n);
    const okay::Scene* sceneB = reinterpret_cast<const okay::Scene*>(&f);
    okay::vs::SceneVariables(sceneA)["list"] = list;
    okay::vs::SceneVariables(sceneB)["list"] = VsValue::MakeArray();
    CHECK(okay::vs::GlobalVariables().size() == 2 && okay::vs::GlobalVariables()["score"].AsFloat() == 10.0f);
    CHECK(okay::vs::SceneVariables(sceneA)["list"].AsArray()->size() == 3);
    CHECK(okay::vs::SceneVariables(sceneB)["list"].AsArray()->empty());
    // VsSameValue: same kind and value; lists and maps by identity.
    CHECK(okay::vs::VsSameValue(VsValue(3), VsValue(3.0f)));
    CHECK(!okay::vs::VsSameValue(VsValue(3), VsValue("3")));
    CHECK(okay::vs::VsSameValue(list, okay::vs::SceneVariables(sceneA)["list"]));
    CHECK(!okay::vs::VsSameValue(list, okay::vs::SceneVariables(sceneB)["list"]));
    CHECK(okay::vs::VsSameValue(VsValue::Color(1, 0, 0), VsValue::Color(1, 0, 0)));
    CHECK(!okay::vs::VsSameValue(VsValue::Object(7), VsValue::Object(8)));
    CHECK(okay::vs::VsSameValue(v, VsValue(okay::Vec3(1.0f, -2.0f, 0.5f))));
    okay::vs::ForgetSceneVariables(sceneA);
    CHECK(okay::vs::SceneVariables(sceneA).empty());
    // The list is still alive through `list` after its scene forgot it.
    CHECK(list.AsArray()->size() == 3 && alias.AsArray().get() == list.AsArray().get());
    okay::vs::ClearGlobalVariables();
    CHECK(okay::vs::GlobalVariables().empty());
    std::printf("values %s %s %s %s %s\n", n.AsString().c_str(), f.AsString().c_str(), v.AsString().c_str(),
                c.AsString().c_str(), h.AsString().c_str());
    std::printf("list %s map %s\n", list.AsString().c_str(), map.AsString().c_str());
    TEST_MAIN_RESULT();
}
