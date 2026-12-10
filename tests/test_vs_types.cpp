// Pin types and the visual-script graph checker (run before Play / Build).
#include "test_framework.hpp"
#include <Okay.hpp>
#include "okay/Components/ActionList.hpp"
#include "okay/VisualScript/ActionGraph.hpp"
#include "okay/VisualScript/VsTypes.hpp"
#include "okay/VisualScript/VsApi.hpp"
#include "okay/VisualScript/VsEditGraph.hpp"   // the editable graph, with no editor code (OkayBuilder Stage 2)
#include <algorithm>
#include <cmath>
#include <set>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <vector>
#include <string>

using namespace okay;
using namespace okay::vs;

static bool Has(const std::vector<VsIssue>& v, int sev, int node, const std::string& part) {
    for (const auto& i : v)
        if (i.severity == sev && (node < 0 || i.node == node) && i.message.find(part) != std::string::npos) return true;
    return false;
}
static int Errors(const std::vector<VsIssue>& v) { int n = 0; for (const auto& i : v) n += i.severity == 0; return n; }
static int WithCode(const std::vector<VsIssue>& v, const std::string& code, int node = -1) {
    int n = 0;
    for (const auto& i : v) n += i.code == code && (node < 0 || i.node == node);
    return n;
}

int main() {
    RUN_SUITE("vs_types");

    // ---- The table covers every node type, and every type in it builds ---------
    {
        const auto types = AllNodeTypes();
        CHECK(types.size() >= 250);
        int built = 0;
        for (const std::string& t : types) {
            std::string err;
            auto n = MakeNode(t, {}, &err);
            if (n) ++built; else std::fprintf(stderr, "  type %s doesn't build: %s\n", t.c_str(), err.c_str());
            const NodeSignature* s = SignatureFor(t);
            CHECK(s != nullptr);
            // A node with a Target input has it as its last input, typed Object.
            const int tp = TargetPinFor(t);
            if (s && tp >= 0) { CHECK(tp == (int)s->ins.size() - 1); CHECK(s->ins.back() == 'O'); }
            // Event nodes take no exec input; their runtime node has an exec output.
            if (s && t.rfind("On", 0) == 0 && t != "Once") CHECK(!s->execIn);
        }
        CHECK(built == (int)types.size());
        CHECK(SignatureFor("OnKey:space") != nullptr);
        CHECK(SignatureFor("NoSuchNode") == nullptr);
    }

    // ---- Compatibility rules ------------------------------------------------------
    {
        CHECK(PinCompatible(PinType::Number, PinType::Bool));
        CHECK(PinCompatible(PinType::Bool, PinType::Number));
        CHECK(PinCompatible(PinType::Vec3, PinType::Text));
        CHECK(PinCompatible(PinType::Object, PinType::Text));
        CHECK(PinCompatible(PinType::Text, PinType::Object));       // a name
        CHECK(PinCompatible(PinType::Object, PinType::Bool));       // still exists?
        CHECK(PinCompatible(PinType::Any, PinType::Vec3));
        CHECK(PinCompatible(PinType::Number, PinType::Any));
        CHECK(!PinCompatible(PinType::Vec3, PinType::Number));
        CHECK(!PinCompatible(PinType::Number, PinType::Vec3));
        CHECK(!PinCompatible(PinType::Text, PinType::Number));
        CHECK(!PinCompatible(PinType::Object, PinType::Vec3));
        CHECK(!PinCompatible(PinType::List, PinType::Number));
        CHECK(ConstType("3.5") == PinType::Number);
        CHECK(ConstType("true") == PinType::Bool);
        CHECK(ConstType("\"hi\"") == PinType::Text);
        CHECK(ConstType("hello") == PinType::Text);
        CHECK(OutputType("GetPosition", 0) == PinType::Vec3);
        CHECK(InputType("MoveByXYZ", 3) == PinType::Object);         // its Target
        CHECK(OutputType("Raycast3D", 4) == PinType::Object);
    }

    // ---- A correct graph has no issues -----------------------------------------
    {
        auto v = ValidateGraphText(R"VS(
node 0 OnUpdate
node 1 AxisX
node 2 Const 5
node 3 Mul
node 4 FrameTime
node 5 Mul
node 6 MoveByXYZ
data 3 0 1 0
data 3 1 2 0
data 5 0 3 0
data 5 1 4 0
data 6 0 5 0
exec 0 0 6
entry OnUpdate 0
)VS");
        CHECK(v.empty());
        for (const auto& i : v) std::fprintf(stderr, "  unexpected: %s\n", i.message.c_str());
    }
    // ---- Wires that can't work are errors, with a tip --------------------------
    {
        auto v = ValidateGraphText(R"VS(
node 0 OnStart
node 1 GetPosition
node 2 Add
node 3 SetVar s
node 4 Const "abc"
node 5 Mul
node 6 SetVar m
data 2 0 1 0
data 3 0 2 0
data 5 0 4 0
data 6 0 5 0
exec 0 0 3
exec 3 0 6
entry OnStart 0
)VS");
        CHECK(Errors(v) == 2);
        CHECK(Has(v, 0, 2, "Vector3"));
        CHECK(Has(v, 0, 2, "Vec X"));            // the tip
        CHECK(Has(v, 0, 5, "To Number"));
    }
    // ---- Number into a Bool input, object into Print, name into a Target: fine ---
    {
        auto v = ValidateGraphText(R"VS(
node 0 OnStart
node 1 Const 1
node 2 Branch
node 3 Self
node 4 Print
node 5 SetPosition
node 6 Const "Box"
data 2 0 1 0
data 4 0 3 0
data 5 3 6 0
exec 0 0 2
exec 2 0 4
exec 4 0 5
entry OnStart 0
)VS");
        CHECK(Errors(v) == 0);
    }
    // ---- Unreachable nodes, idle events, unset variables -------------------------
    {
        auto v = ValidateGraphText(R"VS(
node 0 OnStart
node 1 Print
node 2 Print
node 3 OnUpdate
node 4 GetVar speed
node 5 SetVar copy
data 5 0 4 0
exec 0 0 5
entry OnStart 0
entry OnUpdate 3
)VS");
        CHECK(Has(v, 1, 1, "nothing runs"));
        CHECK(Has(v, 1, 2, "nothing runs"));
        CHECK(Has(v, 1, 3, "does nothing"));
        CHECK(Has(v, 1, 4, "'speed' is read but"));
        CHECK(Errors(v) == 0);   // all warnings: it still runs
    }
    // ---- Key names that would silently be another key ---------------------------
    {
        auto v = ValidateGraphText("node 0 OnKey F13\nnode 1 Print\nexec 0 0 1\nentry OnKey:F13 0\n"
                                   "node 2 OnKey escape\nnode 3 Print\nexec 2 0 3\nentry OnKey:escape 2\n"
                                   "node 4 Key hyper\nnode 5 Branch\ndata 5 0 4 0\nexec 2 0 5\n");
        CHECK(Has(v, 0, 0, "'F13' isn't a key"));
        CHECK(Has(v, 0, 4, "'hyper'"));
        CHECK(!Has(v, 0, 2, "isn't a key"));
        // F1 and the left/right modifiers are real keys now, so they pass.
        auto ok = ValidateGraphText("node 0 OnKey F1\nnode 1 Print\nexec 0 0 1\nentry OnKey:F1 0\n"
                                    "node 4 Key lshift\nnode 5 Branch\ndata 5 0 4 0\nexec 0 0 5\n");
        CHECK(!Has(ok, 0, 0, "isn't a key"));
        CHECK(!Has(ok, 0, 4, "isn't a key"));
    }
    // ---- Prefabs that aren't there (checked against the project folder) ----------
    {
        { Scene t("T"); auto* b = t.CreateGameObject("B"); SceneSerializer::SaveObjectToFile(*b, "vs_types_ok.okayprefab"); }
        auto v = ValidateGraphText("node 0 OnStart\nnode 1 Spawn vs_types_ok.okayprefab\nnode 2 Spawn nope/missing.okayprefab\n"
                                   "exec 0 0 1\nexec 1 0 2\nentry OnStart 0\n", ".");
        CHECK(!Has(v, 0, 1, "doesn't exist"));
        CHECK(Has(v, 0, 2, "doesn't exist"));
        std::remove("vs_types_ok.okayprefab");
    }
    // ---- A graph that doesn't load at all ----------------------------------------
    {
        auto v = ValidateGraphText("node 0 Bogus\n");
        CHECK(Errors(v) == 1 && Has(v, 0, -1, "can't be loaded"));
    }
    // ---- Graphs made from Actions lists check clean of errors --------------------
    {
        ActionList al;
        al.trigger = ActionList::Trigger::OnKey; al.triggerKey = "e";
        al.conditions = {{"var_gt", {"coins", "0"}}};
        al.instructions = {{"add_var", {"coins", "-1"}}, {"play_sound", {}}, {"wait", {"0.5"}}};
        auto v = ValidateGraphText(ActionListToGraph(al));
        CHECK(Errors(v) == 0);
        for (const auto& i : v) if (i.severity == 0) std::fprintf(stderr, "  actions graph: %s\n", i.message.c_str());
    }

    // ---- Function signatures --------------------------------------------------
    {
        FunctionSig f; std::string err;
        CHECK(ParseFunctionSignature("Damage(amount: Number, who: Object) -> left: Number, dead: Bool", f, &err));
        CHECK(f.name == "Damage" && f.params.size() == 2 && f.returns.size() == 2);
        CHECK(f.params[1].type == PinType::Object && f.returns[1].type == PinType::Bool);
        CHECK(ParseFunctionSignature("Reset()", f) && f.params.empty() && f.returns.empty());
        CHECK(ParseFunctionSignature("Reset", f) && f.name == "Reset");
        CHECK(ParseFunctionSignature("Mix(a, b: Vector3)", f) && f.params[0].type == PinType::Any);
        CHECK(!ParseFunctionSignature("(x: Number)", f, &err) && err.find("no name") != std::string::npos);
        CHECK(!ParseFunctionSignature("F(x: Numbr)", f, &err) && err.find("unknown type 'Numbr'") != std::string::npos);
        CHECK(!ParseFunctionSignature("F(x, x)", f, &err) && err.find("twice") != std::string::npos);
        CHECK(!ParseFunctionSignature("F(x", f, &err) && err.find("')'") != std::string::npos);
        CHECK(!ParseFunctionSignature("2F()", f, &err));
    }
    // ---- Function rules in the checker -------------------------------------------
    {
        auto v = ValidateGraphText(R"VS(
node 10 FunctionStart "Double(x: Number) -> r: Number"
node 11 Mul
node 12 Return Double
data 11 0 10 0
data 12 0 11 0
exec 10 0 12
node 20 FunctionStart "Unused()"
node 21 Print
exec 20 0 21
node 30 FunctionStart "Double(y: Number)"
node 40 FunctionStart "Slow()"
node 41 Delay 1
node 42 Return Double
exec 40 0 41
exec 41 0 42
node 0 OnStart
node 1 CallFunction Double
node 2 Const "abc"
node 3 Return Double
node 4 CallFunction Nope
node 5 SetLocal t
node 6 GetLocal t
node 7 Print
node 8 CallFunction Slow
data 1 0 2 0
data 7 0 6 0
data 5 0 10 0
exec 0 0 1
exec 1 0 4
exec 4 0 5
exec 5 0 7
exec 7 0 8
exec 8 0 3
entry OnStart 0
)VS");
        CHECK(Errors(v) > 0);
        CHECK(Has(v, 0, 1, "needs a Number"));                // Text into Double's Number parameter
        CHECK(Has(v, 0, 30, "already a function named 'Double'"));
        CHECK(Has(v, 0, 4, "no function named 'Nope'"));
        CHECK(Has(v, 0, 3, "outside a function"));
        CHECK(!Has(v, 0, 41, "can't pause"));   // a Delay in a function pauses the caller
        CHECK(Has(v, 0, 42, "returns from 'Double'"));
        CHECK(Has(v, 0, 5, "Set Local only works inside a function"));
        CHECK(Has(v, 0, 6, "Get Local only works inside a function"));
        CHECK(Has(v, 0, 10, "read by an event's chain"));
        CHECK(Has(v, 1, 20, "never called"));
        CHECK(!Has(v, 1, 21, "nothing runs"));                 // its body counts as reachable
        CHECK(!Has(v, 1, 11, "nothing runs"));
    }
    {   // wires to pins a function no longer has
        auto v = ValidateGraphText("node 10 FunctionStart \"F(a: Number) -> r: Number\"\nnode 11 Return F\nnode 12 Print\n"
                                   "data 11 0 10 0\ndata 12 0 10 1\nexec 10 0 11\n"
                                   "node 0 OnStart\nnode 1 CallFunction F\nnode 2 Const 1\ndata 1 0 2 0\ndata 1 1 2 0\n"
                                   "exec 0 0 1\nentry OnStart 0\n");
        CHECK(Has(v, 0, 12, "parameter #2 of 'F'"));
        CHECK(Has(v, 0, 1, "parameter #2 of 'F'"));
    }
    {   // a correct function graph is clean
        auto v = ValidateGraphText(R"VS(
node 10 FunctionStart "Double(x: Number) -> r: Number"
node 11 Mul
node 12 Const 2
node 13 Return Double
data 11 0 10 0
data 11 1 12 0
data 13 0 11 0
exec 10 0 13
node 0 OnStart
node 1 CallFunction Double
node 2 Const 21
node 3 Print
data 1 0 2 0
data 3 0 1 0
exec 0 0 1
exec 1 0 3
entry OnStart 0
)VS");
        CHECK(v.empty());
        for (const auto& i : v) std::fprintf(stderr, "  unexpected: %s\n", i.message.c_str());
    }

    // ---- Engine-API nodes: typed from the binding table, literals checked by it ----
    {
        const NodeSignature* sig = SignatureFor("Transform.Translate/3");
        CHECK(sig && sig->execIn && sig->ins == "NNNO" && sig->outs.empty());
        CHECK(TargetPinFor("Transform.Translate/3") == 3);
        CHECK(TargetPinFor("Mathf.Clamp/3") == -1);
        CHECK(OutputType("Rigidbody.velocity", 0) == PinType::Vec3);
        CHECK(InputType("Transform.position=", 0) == PinType::Vec3);
        CHECK(OutputType("GameObject.Find/1", 0) == PinType::Object);
        bool listed = false;
        for (const auto& t : AllNodeTypes()) listed = listed || t == "Rigidbody.AddForce/1";
        CHECK(listed);

        auto keyGraph = [](const std::string& extra) {
            return "node 0 OnUpdate\nnode 1 Branch\nnode 2 Input.GetKey/1\nnode 3 Print\n" + extra +
                   "data 1 0 2 0\nexec 0 0 1\nexec 1 0 3\nentry OnUpdate 0\n";
        };
        auto bad = ValidateGraphText(keyGraph("default 2 0 \"spacebar\"\n"));
        CHECK(Has(bad, 0, 2, "isn't a key name"));
        CHECK(Errors(ValidateGraphText(keyGraph("default 2 0 \"space\"\n"))) == 0);
        CHECK(Has(ValidateGraphText(keyGraph("")), 0, 2, "input 'key'"));   // nothing typed in
        // A Const wired straight in is checked the same way; anything else is left to Play.
        auto viaConst = ValidateGraphText("node 0 OnUpdate\nnode 1 SetVar a\nnode 2 Input.GetAxis/1\nnode 3 Const \"Sideways\"\n"
                                          "data 2 0 3 0\ndata 1 0 2 0\nexec 0 0 1\nentry OnUpdate 0\n");
        CHECK(Has(viaConst, 0, 2, "isn't an axis"));
        auto dyn = ValidateGraphText("node 0 OnUpdate\nnode 1 SetVar a\nnode 2 Input.GetAxis/1\nnode 3 GetVar which\n"
                                     "node 4 SetVar which\nnode 5 Const \"Vertical\"\ndata 4 0 5 0\n"
                                     "data 2 0 3 0\ndata 1 0 2 0\nexec 0 0 4\nexec 4 0 1\nentry OnUpdate 0\n");
        CHECK(!Has(dyn, 0, 2, "isn't an axis"));
        // Wrong kinds of value are refused like on any node.
        auto mism = ValidateGraphText("node 0 OnStart\nnode 1 Transform.Translate/1\nnode 2 Const \"hello\"\n"
                                      "data 1 0 2 0\nexec 0 0 1\nentry OnStart 0\n");
        CHECK(Has(mism, 0, 1, "Text"));
        // A binding that doesn't exist (renamed in the table?) says so.
        auto gone = ValidateGraphText("node 0 OnStart\nnode 1 Transform.Bogus/1\nexec 0 0 1\nentry OnStart 0\n");
        CHECK(Has(gone, 0, -1, "no engine binding"));
    }

    // ---- Loops: Break / Continue must be inside a loop's Body ---------------------
    {
        auto inLoop = ValidateGraphText("node 0 OnStart\nnode 1 ForEach\nnode 2 AllWithTag Enemy\nnode 3 Branch\nnode 4 Break\n"
                                        "node 5 Continue\nnode 6 Print\ndata 1 0 2 0\nexec 0 0 1\nexec 1 0 3\nexec 3 0 4\n"
                                        "exec 3 1 5\nexec 1 1 6\nentry OnStart 0\n");
        CHECK(Errors(inLoop) == 0);
        for (const auto& i : inLoop) if (i.severity == 0) std::fprintf(stderr, "  unexpected: %s\n", i.message.c_str());
        auto outside = ValidateGraphText("node 0 OnStart\nnode 1 Repeat 3\nnode 2 Print\nnode 3 Break\n"
                                         "exec 0 0 1\nexec 1 0 2\nexec 0 0 3\nentry OnStart 0\n");
        CHECK(Has(outside, 0, 3, "isn't inside the Body of a loop"));
        // After the loop (its Done) isn't inside it either.
        auto afterDone = ValidateGraphText("node 0 OnStart\nnode 1 While\nnode 2 Print\nnode 3 Continue\n"
                                           "exec 0 0 1\nexec 1 0 2\nexec 1 1 3\nentry OnStart 0\n");
        CHECK(Has(afterDone, 0, 3, "isn't inside the Body of a loop"));
        // A function's body without a loop of its own: Break there is an error too.
        auto inFn = ValidateGraphText("node 10 FunctionStart \"Stop()\"\nnode 11 Break\nexec 10 0 11\n"
                                      "node 0 OnStart\nnode 1 Repeat 2\nnode 2 CallFunction Stop\nexec 0 0 1\nexec 1 0 2\nentry OnStart 0\n");
        CHECK(Has(inFn, 0, 11, "isn't inside the Body of a loop"));
        auto noBody = ValidateGraphText("node 0 OnStart\nnode 1 While\nnode 2 Print\nexec 0 0 1\nexec 1 1 2\nentry OnStart 0\n");
        CHECK(Has(noBody, 1, 1, "nothing is wired to Body"));
        // List pins are typed: a number isn't a list.
        auto notList = ValidateGraphText("node 0 OnStart\nnode 1 ForEach\nnode 2 Const 3\nnode 3 Print\n"
                                         "data 1 0 2 0\nexec 0 0 1\nexec 1 0 3\nentry OnStart 0\n");
        CHECK(Has(notList, 0, 1, "List"));
        CHECK(OutputType("ForEach", 1) == PinType::Number);
        CHECK(OutputType("AllWithTag", 0) == PinType::List);
        CHECK(SignatureFor("OnVarChanged:hp") != nullptr);
        // Variable Changed events are events: unwired ones are flagged like the rest.
        CHECK(Has(ValidateGraphText("node 0 OnGlobalVarChanged coins\nentry OnGlobalVarChanged:coins 0\n"), 1, 0,
                  "this event does nothing"));
    }

    // ---- docs/engine_api.md is generated from the binding table and up to date ----
    {
        const std::string path = std::string(OKAY_SOURCE_DIR) + "/docs/engine_api.md";
        const std::string want = VsApiReference();
        if (const char* w = std::getenv("OKAY_WRITE_API_DOCS"); w && *w == '1') {
            std::ofstream(path, std::ios::binary) << want;
        }
        std::ifstream f(path, std::ios::binary);
        std::stringstream have; have << f.rdbuf();
        CHECK(have.str() == want);
        if (have.str() != want)
            std::fprintf(stderr, "  docs/engine_api.md is out of date: run OKAY_WRITE_API_DOCS=1 ./tests/test_vs_types\n");
        CHECK(want.find("| `GetComponent<Rigidbody>().AddForce(force)` | `Rigidbody.AddForce/1` | step |") != std::string::npos);
    }

    // ---- Scene-wide check (what Play and Build run) names the object and node ----
    {
        Scene sc("S");
        GameObject* a = sc.CreateGameObject("Player");
        a->AddComponent<VisualScriptComponent>()->LoadFromText(
            "node 0 OnStart\nnode 1 GetPosition\nnode 2 Add\nnode 3 SetVar s\ndata 2 0 1 0\ndata 3 0 2 0\nexec 0 0 3\nentry OnStart 0\n");
        a->AddComponent<VisualScriptComponent>()->LoadFromText("node 0 OnStart\nnode 1 Print\nexec 0 0 1\nentry OnStart 0\n");
        auto all = ValidateSceneGraphs(sc);
        int errs = 0; for (const auto& si : all) errs += si.issue.severity == 0;
        CHECK(errs == 1);
        bool named = false;
        for (const auto& si : all)
            if (si.issue.severity == 0) named = si.object == "Player" && si.nodeType == "Add" &&
                                                si.Describe().find("Visual Script on 'Player', node 'Add' (#2)") == 0;
        CHECK(named);
    }

    // ---- Numbers too big for an integer (or not numbers) print safely ----
    {
        using vs::VsValue;
        CHECK(VsValue(1e30f).AsString().find("e+30") != std::string::npos ||
              VsValue(1e30f).AsString().size() > 20);              // a real number, not garbage from a cast
        CHECK(VsValue(std::nanf("")).AsString() == "nan");
        CHECK(VsValue(INFINITY).AsString() == "inf");
        CHECK(VsValue(-INFINITY).AsString() == "-inf");
        CHECK(VsValue(7.0f).AsString() == "7");                    // integers still print without decimals
        CHECK(VsValue(-3.0f).AsString() == "-3");
        CHECK(VsValue(2.5f).AsString() == "2.5");
        CHECK(VsValue(16777216.0f).AsString() == "16777216");
        // Through a graph: Print Pow(10, 30) and Pow(-1, 0.5).
        std::vector<std::string> printed;
        auto sink = Log::sink;
        Log::sink = [&](Log::Level, const std::string& m) { printed.push_back(m); };
        for (const char* args : {"10 30", "-1 0.5"}) {
            Scene sc("P");
            auto* v = sc.CreateGameObject("P")->AddComponent<VisualScriptComponent>();
            std::string a = args, b = a.substr(a.find(' ') + 1); a = a.substr(0, a.find(' '));
            CHECK(v->LoadFromText("node 1 OnStart\nnode 2 Print\nnode 3 Pow\nnode 4 Const " + a + "\nnode 5 Const " + b +
                                  "\ndata 3 0 4 0\ndata 3 1 5 0\ndata 2 0 3 0\nexec 1 0 2\nentry OnStart 1\n"));
            sc.Start();
        }
        Log::sink = sink;
        bool sawBig = false, sawNan = false;
        for (const auto& m : printed) { sawBig |= m.find("e+30") != std::string::npos || m.find("1000000015047466") != std::string::npos; sawNan |= m.find("nan") != std::string::npos; }
        CHECK(sawBig);
        CHECK(sawNan);
    }

    // ---- Anything can be logged: every output of every node (Bool, Number, Text, Vector3,
    // Object, List, Map, Any) can be wired into the value input of the log steps, and every
    // key / mouse input node's outputs print (Bool as true / false) ------------------------
    {
        std::vector<std::string> sinks = {"Print", "LogWarn", "LogError", "LogOnce"};
        for (const auto& e : VsApiEntries()) if (e.apiType == "Debug" && e.member.rfind("Log", 0) == 0) sinks.push_back(e.type);
        CHECK(sinks.size() >= 5);   // plus Debug.Log / LogWarning / LogError from the script API
        for (const std::string& sink : sinks) {
            const NodeSignature* ss = SignatureFor(sink);
            CHECK(ss && ss->execIn && !ss->ins.empty());
            if (!ss || ss->ins.empty()) continue;
            for (const std::string& t : AllNodeTypes()) {
                const NodeSignature* s = SignatureFor(t);
                for (int o = 0; s && o < (int)s->outs.size(); ++o)
                    if (!PinCompatible(OutputType(t, o), InputType(sink, 0)))
                        std::fprintf(stderr, "  %s output %d can't feed %s\n", t.c_str(), o, sink.c_str());
            }
        }
        int bad = 0;
        for (const std::string& sink : sinks)
            for (const std::string& t : AllNodeTypes()) {
                const NodeSignature* s = SignatureFor(t);
                for (int o = 0; s && o < (int)s->outs.size(); ++o) bad += !PinCompatible(OutputType(t, o), InputType(sink, 0));
            }
        CHECK(bad == 0);
        for (const char* t : {"Key", "KeyDown", "KeyUp", "MouseButton", "MouseButtonDown", "MouseWheel"}) {
            const NodeSignature* s = SignatureFor(t);
            CHECK(s && !s->execIn && !s->outs.empty());
        }
        CHECK(OutputType("Key", 0) == PinType::Bool && OutputType("KeyUp", 0) == PinType::Bool);
        // The log prints what it was given: a held key is "true" / "false".
        std::vector<std::string> printed;
        auto sink = Log::sink;
        Log::sink = [&](Log::Level, const std::string& m) { printed.push_back(m); };
        for (bool down : {false, true}) {
            Scene sc("KeyLog");
            auto* v = sc.CreateGameObject("K")->AddComponent<VisualScriptComponent>();
            CHECK(v->LoadFromText("node 1 OnStart\nentry OnStart 1\nnode 2 Key space\nnode 3 Print\n"
                                  "exec 1 0 3\ndata 3 0 2 0\n"));
            Input::FeedKeys(down ? std::vector<char>{' '} : std::vector<char>{});
            sc.Start();
            Input::FeedKeys({});
        }
        Log::sink = sink;
        CHECK(printed.size() == 2);
        if (printed.size() == 2) CHECK(printed[0].find("false") != std::string::npos && printed[1].find("true") != std::string::npos);
    }

    // ---- Print: typed text, an optional value, or both ----------------------------------------
    {
        auto run = [&](const std::string& body) {
            std::vector<std::string> printed;
            auto sink = Log::sink;
            Log::sink = [&](Log::Level, const std::string& m) { printed.push_back(m); };
            Scene sc("PrintTest");
            auto* v = sc.CreateGameObject("P")->AddComponent<VisualScriptComponent>();
            CHECK(v->LoadFromText("node 1 OnStart\nentry OnStart 1\nnode 3 Print\nexec 1 0 3\n" + body));
            Input::FeedKeys(std::vector<char>{' '});
            sc.Start();
            Input::FeedKeys({});
            Log::sink = sink;
            return printed.empty() ? std::string("<none>") : printed.back();
        };
        auto has = [](const std::string& m, const std::string& want) { return m.size() >= want.size() && m.compare(m.size() - want.size(), want.size(), want) == 0; };
        CHECK(SignatureFor("Print") && SignatureFor("Print")->ins == "TA");
        // Text only (pin 0 as it always was).
        CHECK(has(run("default 3 0 \"hello there\"\n"), "hello there"));
        // Value only: a held key is true.
        CHECK(has(run("node 2 Key space\ndata 3 1 2 0\n"), "true"));
        // Both: the typed message, a colon, the value.
        const std::string both = run("default 3 0 \"Space held\"\nnode 2 Key space\ndata 3 1 2 0\n");
        CHECK(has(both, "Space held: true"));
        CHECK(has(run("default 3 0 \"Hit\"\nnode 2 KeyDown z\ndata 3 1 2 0\n"), "Hit: false"));
        CHECK(has(run("default 3 0 \"n\"\ndefault 3 1 42\n"), "n: 42"));
        // An old graph: a value wired into pin 0 (and nothing on Value) prints just that value.
        CHECK(has(run("node 2 Key space\ndata 3 0 2 0\n"), "true"));
        CHECK(has(run(""), "") && run("") != "<none>");   // nothing typed prints an empty line, as before
        // Typed value in the Value box.
        CHECK(has(run("default 3 1 \"only\"\n"), "only"));
    }

    // ---- Wires to pins a block does not have (OkayBuilder Stage 0, docs/design/okaybuilder_audit.md 1.5) -------------------
    // Each problem has a code that never changes; the wording may.
    {
        const std::string base = "node 1 OnStart\nentry OnStart 1\nnode 2 Print\nexec 1 0 2\nnode 3 Const 5\n";
        // A good graph has none of them.
        const auto good = ValidateGraphText(base + "data 2 1 3 0\n");
        CHECK(WithCode(good, "wire.input.missing") == 0 && WithCode(good, "wire.output.missing") == 0 && WithCode(good, "flow.exit.missing") == 0);
        // Print has two inputs (Text, Value): a wire into input 7 goes nowhere.
        const auto in7 = ValidateGraphText(base + "data 2 7 3 0\n");
        CHECK(WithCode(in7, "wire.input.missing", 2) == 1);
        for (const auto& i : in7) if (i.code == "wire.input.missing") { CHECK(i.pin == 7 && i.pinDir == 0); }
        // A Const has one output: a wire from output 4 carries nothing.
        const auto out4 = ValidateGraphText(base + "data 2 1 3 4\n");
        CHECK(WithCode(out4, "wire.output.missing", 3) == 1);
        for (const auto& i : out4) if (i.code == "wire.output.missing") { CHECK(i.pin == 4 && i.pinDir == 1); }
        // On Start has one flow exit: a flow wire from exit 5 is never followed, so Print never runs.
        const auto exit5 = ValidateGraphText("node 1 OnStart\nentry OnStart 1\nnode 2 Print\nexec 1 5 2\n");
        CHECK(WithCode(exit5, "flow.exit.missing", 1) == 1);
        // The blocks whose pins come from their own text are not blamed: a function's parameters, a Sequence's exits, a Switch's
        // cases (and the old Default exit, 4, of a Switch with fewer cases).
        const auto dyn = ValidateGraphText(
            "node 1 OnStart\nentry OnStart 1\nnode 2 Sequence 5\nexec 1 0 2\nnode 3 Print\nexec 2 4 3\n"
            "node 4 SwitchString a,b\nexec 2 0 4\nnode 5 Print\nexec 4 4 5\nnode 6 Print\nexec 4 1 6\n");
        CHECK(WithCode(dyn, "flow.exit.missing") == 0);
        if (WithCode(dyn, "flow.exit.missing")) for (const auto& i : dyn) std::printf("  %d #%d %s\n", i.severity, i.node, i.message.c_str());
        const auto seq = ValidateGraphText("node 1 OnStart\nentry OnStart 1\nnode 2 Sequence 2\nexec 1 0 2\nnode 3 Print\nexec 2 2 3\n");
        CHECK(WithCode(seq, "flow.exit.missing", 2) == 1);   // a Sequence of 2 has exits 0 and 1
    }


    // ---- The editable graph is engine code (OkayBuilder Stage 2): a program with no editor in it builds a graph, saves it as
    // text, reads it back and runs it through the game's own parser. ----
    {
        okay::vs::VsEditGraph g;
        const int start = g.add("OnStart", 10, 20), print = g.add("Print", 300, 20), k = g.add("Const", 10, 120);
        g.find(k)->arg = "7";
        g.linkExec(start, 0, print);
        g.linkData(print, 0, k, 0);
        g.comments.push_back({0, 0, 400, 200, "Say seven", 1});
        const std::string text = g.toText();
        okay::vs::VsEditGraph back;
        back.fromText(text);
        CHECK(back.toText() == text);
        CHECK(back.nodes.size() == 3 && back.execLinks.size() == 1 && back.dataLinks.size() == 1 && back.comments.size() == 1);
        CHECK(back.nextId == 4);
        std::string err;
        CHECK(okay::vs::NodeGraph::Parse(text, &err) != nullptr);
        CHECK(okay::vs::VsEntryName("OnKey", "") == "OnKey:space");
        CHECK(okay::vs::VsOutPinType(back, k, 0) == okay::vs::PinType::Number);
        CHECK(ValidateGraphText(text).empty());
        // Paste gives fresh ids and keeps the wires between the pasted blocks.
        const std::set<int> made = okay::vs::VsPasteText(back, okay::vs::VsSelectionText(back, {start, print}), 0, 400);
        CHECK(made.size() == 2 && back.nodes.size() == 5 && back.execLinks.size() == 2);
        CHECK(!made.count(start) && !made.count(print));
    }


    // ---- One block table (OkayBuilder Stage 2): pins, labels, flow exits and required flags in one row per block ----
    {
        const auto& table = BlockTable();
        CHECK(table.size() > 1100);
        int bad = 0, targets = 0;
        for (const BlockInfo& b : table) {
            const NodeSignature* sig = SignatureFor(b.type);
            // The pin-type answers and the table are the same rows (the editor's startup warning used to say when they were not).
            if (!sig || sig->execIn != b.execIn || sig->ins.size() != b.ins.size() || sig->outs.size() != b.outs.size()) {
                ++bad;
                std::printf("  %s: the block table and SignatureFor disagree\n", b.type.c_str());
            }
            for (const BlockPin& p : b.ins) if (std::string("ANBTVOLMC").find((char)p.type) == std::string::npos) ++bad;
            for (const BlockPin& p : b.outs) if (std::string("ANBTVOLMC").find((char)p.type) == std::string::npos) ++bad;
            // A block that acts on an object has its Target input last (it was a warning on stderr; now it fails here).
            const int tp = TargetPinFor(b.type);
            if (tp >= 0) {
                ++targets;
                if (tp != (int)b.ins.size() - 1 || b.ins.back().label != "Target" || b.ins.back().type != PinType::Object) {
                    ++bad;
                    std::printf("  %s: Target expected at pin %d, the block has %d inputs\n", b.type.c_str(), tp, (int)b.ins.size());
                }
            }
            CHECK(FindBlock(b.type) == &b);
        }
        CHECK(bad == 0);
        CHECK(targets > 20);
        std::printf("  block table: %d blocks, %d with a Target input\n", (int)table.size(), targets);
        // Lookups by label.
        CHECK(PinIndex("Branch", PinSide::Input, "Condition") == 0);
        CHECK(PinIndex("Branch", PinSide::Exit, "True") == 0);
        CHECK(PinIndex("Branch", PinSide::Exit, "False") == 1);
        CHECK(PinIndex("Branch", PinSide::Input, "Cond") == -1);          // the old word is not a label any more
        CHECK(PinIndex("Branch", PinSide::Output, "Condition") == -1);
        CHECK(PinIndex("NoSuchBlock", PinSide::Input, "Condition") == -1);
        CHECK(PinIndex("OnVarChanged", PinSide::Output, "Previous") == 1);
        CHECK(PinIndex("Translate", PinSide::Input, "Target") == PinIndex("MoveByXYZ", PinSide::Input, "Target"));   // old name
        CHECK(PinIndex("MoveByXYZ", PinSide::Input, "Target") == 3);
        CHECK(FindBlock("Translate") == FindBlock("MoveByXYZ") && FindBlock("MoveByXYZ") != nullptr);
        const BlockInfo* seq = FindBlock("Sequence");
        CHECK(seq && seq->exits.size() == 2 && seq->exits[0] == "First");
        const BlockInfo* start = FindBlock("OnStart");
        CHECK(start && !start->execIn && start->exits.size() == 1 && start->exits[0].empty() && start->cat == CAT_EVENT);
        const BlockInfo* fmt = FindBlock("Format");   // labels may hold braces
        CHECK(fmt && fmt->ins.size() == 3 && fmt->ins[0].label == "{0}" && fmt->param == 1 && fmt->paramHint == "Score: {0}");
        // Quick blocks are in the table: their fields are their inputs.
        int quick = 0;
        for (const BlockInfo& b : table) if (b.quick) { ++quick; CHECK(SignatureFor(b.type) && SignatureFor(b.type)->ins.size() == b.ins.size()); }
        CHECK(quick > 50);
        // Required flags: exactly what the checker's required-input warnings cover today.
        std::set<std::string> reqPins, reqArgs;
        for (const BlockInfo& b : table) {
            for (std::size_t i = 0; i < b.ins.size(); ++i) if (b.ins[i].required) reqPins.insert(b.type + "/" + std::to_string(i));
            if (b.argRequired) reqArgs.insert(b.type);
        }
        CHECK(reqPins == (std::set<std::string>{"Branch/0", "MoveTowards/1"}));
        CHECK(reqArgs == (std::set<std::string>{"GetVar", "LoadScene", "MoveTowards", "PlayClip", "SetVar"}));
    }


    // ---- Checked edits (OkayBuilder Stage 2): a refused edit changes nothing and says why with a fixed code ----
    {
        okay::vs::VsEditGraph g;
        auto refused = [&](const okay::vs::VsEditResult& r, const char* code) {
            if (r.code != code) std::printf("  expected %s, got '%s' (%s)\n", code, r.code.c_str(), r.message.c_str());
            return r.code == code && !r.message.empty() && !r.ok();
        };
        CHECK(refused(okay::vs::VsAddChecked(g, "NoSuchBlock", 0, 0), "block.unknown"));
        CHECK(g.nodes.empty() && g.nextId == 1);
        const auto start = okay::vs::VsAddChecked(g, "OnStart", 0, 0);
        const auto branch = okay::vs::VsAddChecked(g, "Branch", 0, 0);
        const auto print = okay::vs::VsAddChecked(g, "Print", 0, 0);
        const auto add = okay::vs::VsAddChecked(g, "Add", 0, 0);
        const auto pos = okay::vs::VsAddChecked(g, "GetPosition", 0, 0);
        const auto old = okay::vs::VsAddChecked(g, "Translate", 0, 0);   // an old name is a known block
        CHECK(start.ok() && branch.ok() && print.ok() && add.ok() && pos.ok() && old.ok());
        CHECK(g.find(old.id) && g.find(old.id)->type == "MoveByXYZ");
        // Flow.
        CHECK(okay::vs::VsLinkExecChecked(g, start.id, 0, branch.id).ok());
        CHECK(okay::vs::VsLinkExecChecked(g, branch.id, 1, print.id).ok());   // False
        CHECK(refused(okay::vs::VsLinkExecChecked(g, branch.id, 2, print.id), "flow.exit.missing"));
        CHECK(refused(okay::vs::VsLinkExecChecked(g, branch.id, -1, print.id), "flow.exit.missing"));
        CHECK(refused(okay::vs::VsLinkExecChecked(g, start.id, 0, add.id), "flow.input.missing"));
        CHECK(refused(okay::vs::VsLinkExecChecked(g, start.id, 0, 99), "block.missing"));
        CHECK(refused(okay::vs::VsLinkExecChecked(g, 99, 0, print.id), "block.missing"));
        CHECK(g.execLinks.size() == 2);
        const int seq = g.add("Sequence", 0, 0);
        g.find(seq)->arg = "5";
        CHECK(okay::vs::VsLinkExecChecked(g, seq, 4, print.id).ok());   // a Sequence of 5 has exits 0 to 4
        CHECK(refused(okay::vs::VsLinkExecChecked(g, seq, 5, print.id), "flow.exit.missing"));
        // Values.
        CHECK(okay::vs::VsLinkDataChecked(g, print.id, 0, add.id, 0).ok());
        CHECK(refused(okay::vs::VsLinkDataChecked(g, branch.id, 1, add.id, 0), "wire.input.missing"));
        CHECK(refused(okay::vs::VsLinkDataChecked(g, print.id, 0, add.id, 1), "wire.output.missing"));
        CHECK(refused(okay::vs::VsLinkDataChecked(g, branch.id, 0, pos.id, 0), "wire.type.mismatch"));   // a position is not true or false
        CHECK(refused(okay::vs::VsLinkDataChecked(g, add.id, 0, add.id, 0), "wire.loop"));
        CHECK(refused(okay::vs::VsLinkDataChecked(g, add.id, 0, 99, 0), "block.missing"));
        CHECK(g.dataLinks.size() == 1);
        // A function block's pins come from its signature.
        const int fn = g.add("FunctionStart", 0, 0);
        g.find(fn)->arg = "Hurt(amount: Number) -> left: Number";
        const int call = g.add("CallFunction", 0, 0);
        g.find(call)->arg = "Hurt";
        CHECK(okay::vs::VsLinkDataChecked(g, call, 0, add.id, 0).ok());
        CHECK(refused(okay::vs::VsLinkDataChecked(g, call, 1, add.id, 0), "wire.input.missing"));
        CHECK(okay::vs::VsLinkDataChecked(g, add.id, 0, call, 0).ok());
        CHECK(refused(okay::vs::VsLinkDataChecked(g, add.id, 1, call, 1), "wire.output.missing"));
        CHECK(okay::vs::VsExitCount(*g.find(branch.id)) == 2 && okay::vs::VsExitCount(*g.find(add.id)) == 0);
    }


    // ---- VsMergeFragment (OkayBuilder Stage 2): fresh ids, the id map, clashes reported instead of hidden, frames and knots ----
    {
        okay::vs::VsEditGraph g;
        const int s1 = g.add("OnStart", 0, 0);
        std::string err;
        CHECK(g.declare("hp", "Number", "object", &err));
        CHECK(g.declare("same", "Number", "object", &err));
        okay::vs::VsEditGraph part;
        const int a = part.add("OnUpdate", 100, 50), b = part.add("Print", 300, 50), c = part.add("Add", 300, 150);
        part.linkExec(a, 0, b);
        part.linkData(b, 0, c, 0);
        part.execLinks.push_back({b, 0, 77});                         // a wire to a block that is not in the fragment
        CHECK(part.declare("hp", "Text", "object", &err));            // clashes: the graph's Number hp stays
        CHECK(part.declare("same", "Number", "object", &err));        // the same: no clash
        CHECK(part.declare("speed", "Number", "object", &err));       // new: added
        part.comments.push_back({90, 40, 400, 200, "Each frame", 2});
        part.knots.push_back({true, a, 0, b, 200, 60});
        part.knots.push_back({false, b, 0, 0, 250, 90});
        const okay::vs::VsMergeResult r = okay::vs::VsMergeFragment(g, part, 100, 50, 1000, 500);
        CHECK(r.ids.size() == 3 && r.ids.at(a) != a && r.ids.at(a) > s1);
        CHECK(g.nodes.size() == 4 && g.find(r.ids.at(b)) && g.find(r.ids.at(b))->x == 1200 && g.find(r.ids.at(b))->y == 500);
        CHECK(g.execLinks.size() == 1 && g.execLinks[0].from == r.ids.at(a) && g.execLinks[0].to == r.ids.at(b));
        CHECK(g.dataLinks.size() == 1 && g.dataLinks[0].consumer == r.ids.at(b) && g.dataLinks[0].producer == r.ids.at(c));
        CHECK(r.varClashes == std::vector<std::string>{"hp"});
        CHECK(r.structClashes.empty());
        CHECK(g.vars.size() == 3 && g.vars[0].type == "Number" && g.vars[2].name == "speed");
        CHECK(r.frames == 1 && g.comments.size() == 1 && g.comments[0].x == 990 && g.comments[0].y == 490);
        CHECK(g.knots.size() == 2 && g.knots[0].a == r.ids.at(a) && g.knots[0].c == r.ids.at(b) && g.knots[0].x == 1100);
        CHECK(g.knots[1].a == r.ids.at(b) && !g.knots[1].exec);
        CHECK(g.nextId == 5 && g.dirty);
        // Record types: the graph's own kept, a different one listed.
        okay::vs::VsEditGraph g2, p2;
        CHECK(g2.declareStruct("Hit", &err) && g2.addStructField(0, "amount", "Number", &err));
        CHECK(p2.declareStruct("Hit", &err) && p2.addStructField(0, "amount", "Text", &err));
        p2.add("OnStart", 0, 0);
        const okay::vs::VsMergeResult r2 = okay::vs::VsMergeFragment(g2, p2, 0, 0, 0, 0);
        CHECK(r2.structClashes == std::vector<std::string>{"Hit"} && g2.structs.size() == 1 && g2.structs[0].fields[0].type == "Number");
        // Paste is built on it and is unchanged: top-left block lands on the point, no knots, the graph's variable wins silently.
        okay::vs::VsEditGraph g3;
        const std::set<int> made = okay::vs::VsPasteText(g3, part.toText(), 10, 20);
        CHECK(made.size() == 3 && g3.knots.empty() && g3.comments.size() == 1 && g3.comments[0].x == 0 && g3.comments[0].y == 10);
        CHECK(g3.find(*made.begin())->x == 10 && g3.find(*made.begin())->y == 20);
    }


    // ---- Checker additions (OkayBuilder Stage 2): every problem has a code that never changes; typed values that do not fit
    // their pin; value wires in a loop; required inputs from the block table ----
    {
        auto codes = [](const std::string& text) {
            std::multiset<std::string> out;
            for (const VsIssue& i : ValidateGraphText(text)) out.insert(i.code);
            return out;
        };
        // Every check gives a code: graphs that trip most of them.
        const char* kBad[] = {
            "node 1 OnStart\nnode 2 Print\n",                                                               // event.empty, block.unreached
            "node 1 OnStart\nentry OnStart 1\nnode 2 Branch\nexec 1 0 2\nnode 3 GetPosition\ndata 2 0 3 0\n",  // wire type
            "node 1 OnStart\nentry OnStart 1\nnode 2 GetVar\nnode 3 Print\nexec 1 0 3\ndata 3 0 2 0\n",    // field.required
            "node 1 OnStart\nentry OnStart 1\nnode 2 GetVar hp\nnode 3 Print\nexec 1 0 3\ndata 3 0 2 0\n", // variable.unset
            "node 1 OnStart\nentry OnStart 1\nnode 2 Return\nexec 1 0 2\n",
            "node 1 FunctionStart \"Hurt(a: Number)\"\nnode 2 CallFunction Nope\n",
            "node 1 OnStart\nentry OnStart 1\nnode 2 Spawn\nexec 1 0 2\n",
            "node 1 OnStart\nentry OnStart 1\nnode 2 Break\nexec 1 0 2\nnode 3 While\nexec 2 0 3\n",
            "node 1 OnStart\nentry OnStart 1\nnode 2 KeyDown spacebar\nnode 3 Branch\nexec 1 0 3\ndata 3 0 2 0\n",
            "this is not a graph line at all\nnode x\n",
        };
        int uncoded = 0, total = 0;
        for (const char* t : kBad)
            for (const VsIssue& i : ValidateGraphText(t, ".")) {
                ++total;
                if (i.code.empty()) { ++uncoded; std::printf("  no code: %s\n", i.message.c_str()); }
            }
        CHECK(total >= 10);
        CHECK(uncoded == 0);
        CHECK(codes(kBad[0]).count("event.empty") == 1);
        CHECK(codes(kBad[1]).count("wire.type.mismatch") == 1);
        CHECK(codes(kBad[2]).count("field.required") == 1);
        CHECK(codes(kBad[3]).count("variable.unset") == 1);
        // A typed value that does not fit its pin: a word in a number input, a word in a true-or-false input.
        const std::string base = "node 1 OnStart\nentry OnStart 1\nnode 2 MoveByXYZ\nexec 1 0 2\n";
        CHECK(codes(base + "default 2 0 \"fast\"\n").count("value.type.mismatch") == 1);
        CHECK(codes(base + "default 2 0 3.5\ndefault 2 1 -2\ndefault 2 2 1e3\n").count("value.type.mismatch") == 0);
        const std::string br = "node 1 OnStart\nentry OnStart 1\nnode 2 Branch\nexec 1 0 2\n";
        CHECK(codes(br + "default 2 0 maybe\n").count("value.type.mismatch") == 1);
        CHECK(codes(br + "default 2 0 true\n").count("value.type.mismatch") == 0);
        CHECK(codes(br + "default 2 0 0\n").count("value.type.mismatch") == 0);   // a number counts as true or false
        // Value wires in a loop: the game would read them forever.
        const std::string loop = "node 1 OnStart\nentry OnStart 1\nnode 2 Print\nexec 1 0 2\nnode 3 Add\nnode 4 Add\n"
                                 "data 2 0 3 0\ndata 3 0 4 0\ndata 4 0 3 0\n";
        CHECK(codes(loop).count("wire.loop") == 1);
        CHECK(codes("node 1 OnStart\nentry OnStart 1\nnode 2 Print\nexec 1 0 2\nnode 3 Add\ndata 2 0 3 0\ndata 3 1 3 0\n").count("wire.loop") == 1);
        CHECK(codes("node 1 OnStart\nentry OnStart 1\nnode 2 Print\nexec 1 0 2\nnode 3 Add\nnode 4 Add\ndata 2 0 3 0\ndata 3 0 4 0\ndata 3 1 4 0\n").count("wire.loop") == 0);
        // Required inputs come from the block table: Branch's Condition.
        CHECK(codes(br).count("input.required") == 1);
        CHECK(codes(br + "default 2 0 true\n").count("input.required") == 0);
    }


    // ---- Hand-kept lists checked against the block table (OkayBuilder Stage 2) ----
    {
        // Every event block in the table gets an entry name (VsEntryName's list), or the game never runs it.
        std::vector<std::string> noEntry;
        int events = 0;
        for (const BlockInfo& b : BlockTable()) {
            if (b.cat != CAT_EVENT || b.execIn || b.quick) continue;
            ++events;
            if (okay::vs::VsEntryName(b.type, "").empty()) noEntry.push_back(b.type);
        }
        for (const std::string& t : noEntry) std::printf("  event block %s has no entry name\n", t.c_str());
        CHECK(events > 60);
        CHECK(noEntry.empty());
        // The variable blocks a rename follows: each is a block. Known gap, kept so it can only shrink: "ToggleVar" is no block
        // (the toggle block is "Toggle", which names a saved value, not a declared variable).
        std::vector<std::string> notBlocks;
        for (const std::string& t : okay::vs::VsEditGraph::VarBlockTypes()) {
            if (!FindBlock(t)) notBlocks.push_back(t);
            CHECK(std::string(okay::vs::VsEditGraph::VarBlockScope(t)).size() > 0);
        }
        CHECK(notBlocks == std::vector<std::string>{"ToggleVar"});
        CHECK(std::string(okay::vs::VsEditGraph::VarBlockScope("SetSceneVar")) == "scene");
        CHECK(std::string(okay::vs::VsEditGraph::VarBlockScope("Print")).empty());
        // A rename follows the blocks in its own scope only.
        okay::vs::VsEditGraph g;
        std::string err;
        CHECK(g.declare("hp", "Number", "object", &err) && g.declare("hp", "Number", "scene", &err));
        const int get = g.add("GetVar", 0, 0), scn = g.add("GetSceneVar", 0, 0), print = g.add("Print", 0, 0);
        g.find(get)->arg = "hp"; g.find(scn)->arg = "hp"; g.find(print)->arg = "hp";
        CHECK(g.renameVar(0, "health", &err));
        CHECK(g.find(get)->arg == "health" && g.find(scn)->arg == "hp" && g.find(print)->arg == "hp");
    }

    // ---- Pure layout helpers (OkayBuilder Stage 2): arrange blocks by flow, frame blocks ----
    {
        okay::vs::VsEditGraph g;
        const int a = g.add("OnStart", 500, 300), b = g.add("Print", 100, 100), c = g.add("Const", 400, 900);
        g.linkExec(a, 0, b);
        g.linkData(b, 0, c, 0);
        const okay::vs::VsBlockSizer size = [](const okay::vs::VsEditNode&) { return okay::vs::VsBlockSize{200, 100}; };
        CHECK(okay::vs::VsArrangeBlocks(g, {a}, size) == 0);                 // one block: nothing to arrange
        CHECK(g.find(a)->x == 500);
        CHECK(okay::vs::VsArrangeBlocks(g, {a, b, c}, size) == 3);
        // The group keeps its top-left corner (100, 100); the event, then the value block before its reader, then the reader.
        CHECK(g.find(a)->x == 100 && g.find(a)->y == 100);
        CHECK(g.find(b)->x > g.find(a)->x && g.find(c)->x < g.find(b)->x);
        bool ok = false;
        const okay::vs::VsComment f = okay::vs::VsFrameAround(g, {a, b}, &ok);
        CHECK(ok);
        CHECK(f.x == std::min(g.find(a)->x, g.find(b)->x) - 24 && f.y == std::min(g.find(a)->y, g.find(b)->y) - 42);
        CHECK(f.w == std::max(g.find(a)->x, g.find(b)->x) + 230 - std::min(g.find(a)->x, g.find(b)->x) + 48);
        okay::vs::VsFrameAround(g, {99}, &ok);
        CHECK(!ok);
    }

    TEST_MAIN_RESULT();
}
