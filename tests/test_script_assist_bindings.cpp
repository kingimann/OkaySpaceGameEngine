// The Script Editor's assist from the engine's binding table (editor/ScriptAssistBindings.hpp): the members listed after
// GetComponent("X"). and after a variable that holds a component, the argument hints of bound methods and the hover docs,
// all read from okay::scriptbind and the PropertyRegistry (no hand-written list).
#include "test_framework.hpp"
#include <Okay.hpp>
#include "ScriptAssistBindings.hpp"
#include "okay/Scene/PropertyRegistry.hpp"
#include "okay/Scripting/OkayApi.hpp"
#include "okay/Scripting/ScriptBindings.hpp"

#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

using namespace oked;

namespace {
bool Has(const std::vector<std::string>& v, const std::string& w) { return std::find(v.begin(), v.end(), w) != v.end(); }
}

int main() {
    RUN_SUITE("script_assist_bindings");
    // a class's members: its properties, gameObject, enabled, its methods with '('
    const std::vector<BoundMember>* light = BoundMembersOf("Light");
    CHECK(light != nullptr);
    if (light) {
        bool intensity = false, go = false;
        for (const BoundMember& m : *light) {
            if (m.name == "intensity") intensity = !m.method && m.detail.find("float intensity") == 0;
            if (m.name == "gameObject") go = true;
        }
        CHECK(intensity && go);
        for (size_t i = 1; i < light->size(); ++i) CHECK((*light)[i - 1].name < (*light)[i].name);   // sorted, one per name
    }
    CHECK(BoundMembersOf("light") != nullptr && BoundMembersOf("NoSuchThing") == nullptr && BoundMembersOf("") == nullptr);
    // every bound class has an entry, and every bound method of it is listed
    int classes = 0;
    for (const okay::scriptbind::ClassBinding& c : okay::scriptbind::AllClasses()) {
        const std::vector<BoundMember>* m = BoundMembersOf(c.name);
        CHECK(m != nullptr);
        if (!m) continue;
        ++classes;
        for (const okay::scriptbind::MethodBinding& b : c.methods) {
            bool found = false;
            for (const BoundMember& x : *m) if (x.name == b.name) found = true;
            CHECK(found);
        }
    }
    CHECK(classes > 100);
    // receivers: GetComponent in its three spellings, at the end of a chain, a variable set from one, a declared type
    const std::string src = "var rb = GetComponent(\"Rigidbody\");\nLight lamp;\nvar n = 3;\nfunction update() { }\n";
    CHECK(BoundClassOf(src, "GetComponent(\"Light\")") == "Light");
    CHECK(BoundClassOf(src, "GetComponent<Light>()") == "Light");
    CHECK(BoundClassOf(src, "gameObject.GetComponent('Camera')") == "Camera");
    CHECK(BoundClassOf(src, "rb") == "Rigidbody3D");                             // the script name of Rigidbody3D
    CHECK(BoundClassOf(src, "lamp") == "Light");
    CHECK(BoundClassOf(src, "n").empty() && BoundClassOf(src, "nobody").empty() && BoundClassOf(src, "GetComponent(\"Nope\")").empty());
    const std::vector<std::string> words = BoundMemberWords(src, "rb");
    CHECK(Has(words, "AddForce(") && Has(words, "gameObject") && !Has(words, "AddForce"));
    CHECK(BoundMemberWords(src, "n").empty());
    // the argument hint of a bound method names the class and the argument types; optional ones in brackets
    const std::string* sig = BoundMethodSignature("AddForce");
    CHECK(sig != nullptr && sig->find("Rigidbody3D.AddForce(Vector3") != std::string::npos && sig->find("Rigidbody2D.AddForce(Vector2") != std::string::npos);
    CHECK(sig && sig->find("Rigidbody2D.AddForce(Vector2, int)") != std::string::npos);   // each overload, with its enum argument
    CHECK(BoundMethodSignature("NoSuchMethodAnywhere") == nullptr);
    // hover docs: the class, and a member with its class
    const auto& docs = BoundDocs();
    CHECK(docs.count("Light") && docs.at("Light").find("Light (component)") == 0);
    CHECK(docs.count("intensity") && docs.at("intensity").find("Light: float intensity") != std::string::npos);
    {   // The Scripting Reference window's first table (ScriptReferenceHooks): the names the engine calls, from the API table that
        // scripts/okay_api.json is turned into. It named Awake(), OnEnable(), Start(), Update(), FixedUpdate(), OnDisable(),
        // OnDestroy() and Time.deltaTime, which are removed names: typed into a script they give an error (rule 19g).
        const std::vector<ScriptReferenceRow>& rows = ScriptReferenceHooks();
        std::vector<std::string> names;
        for (const ScriptReferenceRow& r : rows) { names.push_back(r.name); CHECK(!r.name.empty() && !r.when.empty()); }
        const std::vector<std::string> want = {"on_create()", "on_switch_on()", "on_start()", "on_update(dt)", "on_step(dt)", "on_switch_off()",
                                               "on_remove()", "Okay.Time.delta"};
        CHECK(names == want);                                         // the current names, in the order they happen
        // the words of a text: runs of letters, digits, '_' and '.'
        auto wordsOf = [](const std::string& t) {
            std::vector<std::string> out;
            std::string w;
            for (char c : t + " ") {
                if (std::isalnum((unsigned char)c) || c == '_' || c == '.') w += c;
                else if (!w.empty()) { while (!w.empty() && w.back() == '.') w.pop_back(); if (!w.empty()) out.push_back(w); w.clear(); }
            }
            return out;
        };
        // no name in the table is one of the removed names of the API (every one listed in scripts/okay_api.json, in any language)
        int removedSeen = 0;
        for (const okay::OkayApiRemoved& gone : okay::OkayApiRemovedNames()) {
            ++removedSeen;
            for (const ScriptReferenceRow& r : rows)
                for (const std::string& w : wordsOf(r.name)) CHECK(w != gone.old);
        }
        CHECK(removedSeen > 20);
        // and neither the names nor the explanations use the names the window had
        for (const char* old : {"Awake", "OnEnable", "Start", "Update", "FixedUpdate", "OnDisable", "OnDestroy", "Time.deltaTime", "deltaTime"})
            for (const ScriptReferenceRow& r : rows)
                for (const std::string& w : wordsOf(r.name + " " + r.when)) CHECK(w != old);
        // every hook in the table is a hook the engine really calls, and the old names really are removed ones
        for (const ScriptReferenceRow& r : rows)
            if (r.name.find("on_") == 0) CHECK(okay::IsOkayApiHook(r.name.substr(0, r.name.find('(')), okay::ApiCase::Snake));
        CHECK(okay::FindRemovedApiName("Awake", "hook", "okayscript") != nullptr && okay::FindRemovedApiName("FixedUpdate", "hook", "okayscript") != nullptr);
        CHECK(okay::FindRemovedApiName("Time.deltaTime", "name", "okayscript") != nullptr);
        CHECK(okay::FindRemovedApiName("on_update", "hook", "okayscript") == nullptr);
    }
    TEST_MAIN_RESULT();
}
