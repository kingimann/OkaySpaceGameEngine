// C# game scripts (language "csharp"): the typed pipeline reading C# (see CSharpScriptVM.hpp), and what the
// Script Editor and the Inspector need from it - the settings, the keywords, completion names and docs.
// Keywords from the C# language specification (ECMA-334 6.4.4); the rest from the engine's binding table.
#include "okay/Scripting/CSharpScriptVM.hpp"
#include "ScriptInternal.hpp"
#include <cmath>
#include <cstdio>
#include <set>

namespace okay {

using namespace script;

CSharpScriptVM::CSharpScriptVM() : NextScriptVM(CSharpTag{}) {}

namespace {
std::string Number(float f) {
    if (!std::isfinite(f)) return "0";
    char b[48];
    std::snprintf(b, sizeof b, "%g", (double)f);
    return b;
}
// A field's starting value as the Inspector writes it (ScriptComponent's field overrides read it back).
std::string DefaultText(const Value& v, const Type& t, const Program& prog) {
    if (auto* b = std::get_if<bool>(&v)) return *b ? "true" : "false";
    if (auto* i = std::get_if<std::int32_t>(&v)) return std::to_string(*i);
    if (auto* f = std::get_if<float>(&v)) return Number(*f);
    if (auto* s = std::get_if<std::string>(&v)) return "\"" + *s + "\"";
    if (auto* p = std::get_if<Vec3>(&v)) return "new Vector3(" + Number(p->x) + ", " + Number(p->y) + ", " + Number(p->z) + ")";
    if (auto* p = std::get_if<SmallVal>(&v)) {   // C#: new Vector2(x, y), new Quaternion(x, y, z, w), new Color(r, g, b, a)
        if (p->kind == (std::uint8_t)SmallKind::Vector2) return "new Vector2(" + Number(p->x) + ", " + Number(p->y) + ")";
        return std::string("new ") + SmallKindName(p->kind) + "(" + Number(p->x) + ", " + Number(p->y) + ", " + Number(p->z) + ", " + Number(p->w) + ")";
    }
    (void)t; (void)prog;
    return "";
}
std::string AttrText(const Attribute& a) {
    if (a.args.size() == 1 && a.args[0]->kind == EK::StringLit) return a.args[0]->sval;
    return "";
}
bool AttrNumber(const Expr& e, float& out) {
    if (e.kind == EK::IntLit) { out = (float)e.ival; return true; }
    if (e.kind == EK::FloatLit) { out = e.fval; return true; }
    if (e.kind == EK::Unary && e.op == T::Minus && e.lhs && AttrNumber(*e.lhs, out)) { out = -out; return true; }
    return false;
}
} // namespace

std::vector<CSharpScriptVM::Setting> CSharpScriptVM::Settings(const std::string& source) {
    std::vector<Setting> out;
    std::shared_ptr<Program> prog = Compile(source, Dialect::CSharp);
    if (!prog->ok()) return out;
    const ClassDecl* c = prog->Component();
    Instance inst(prog, nullptr);
    try { inst.Init(); } catch (const RuntimeError&) {}   // starting values only (they can't use the object)
    for (const FieldDecl& f : c->fields) {
        bool serialized = false, hidden = false;
        for (const Attribute& a : f.attrs) {
            if (a.name == "SerializeField") serialized = true;
            if (a.name == "HideInInspector" || a.name == "NonSerialized") hidden = true;
        }
        if (f.isConst || f.isStatic || f.isProperty || hidden || !(f.isPublic || serialized)) continue;
        Setting s;
        s.name = f.name;
        s.type = prog->NameOf(f.resolved);
        s.defaultText = DefaultText(inst.GetField(f.name), f.resolved, *prog);
        for (const Attribute& a : f.attrs) {
            if (a.name == "Header") s.header = AttrText(a);
            else if (a.name == "Tooltip") s.tooltip = AttrText(a);
            else if (a.name == "Range" && a.args.size() == 2 && AttrNumber(*a.args[0], s.rangeMin) && AttrNumber(*a.args[1], s.rangeMax))
                s.hasRange = true;
        }
        out.push_back(std::move(s));
    }
    return out;
}

const std::vector<std::string>& CSharpScriptVM::Keywords() {
    static const std::vector<std::string> k = {
        "abstract", "as", "base", "bool", "break", "case", "catch", "char", "class", "const", "continue", "default",
        "delegate", "do", "double", "else", "enum", "event", "false", "finally", "float", "for", "foreach", "get",
        "if", "in", "int", "interface", "internal", "is", "long", "namespace", "new", "null", "object", "override",
        "private", "protected", "public", "readonly", "return", "sealed", "set", "static", "string", "struct",
        "switch", "this", "throw", "true", "try", "using", "value", "var", "virtual", "void", "while", "yield",
        "partial", "typeof", "async", "await", "out", "ref", "params", "nameof"};
    return k;
}

std::vector<std::string> CSharpScriptVM::CompletionNames() {
    std::set<std::string> names;
    for (const std::string& k : Keywords()) names.insert(k);
    CSharpScriptVM vm;
    for (const std::string& n : vm.BuiltinNames()) names.insert(n);
    for (const char* n : {"List", "Dictionary", "Func", "Action", "Mathf", "SerializeField", "Header", "Range", "Tooltip",
                          "UnityEngine", "System.Collections", "System.Collections.Generic"})
        names.insert(n);
    return {names.begin(), names.end()};
}

namespace {
std::string TypeWord(const Type& t) { return TypeName(t) == "any value" ? "object" : TypeName(t); }
std::string Signature(const ApiType& owner, const ApiMethod& m, bool isStatic) {
    std::string s = TypeWord(m.ret) + " " + (isStatic ? owner.name + "." : std::string()) + m.name + "(";
    for (std::size_t i = 0; i < m.params.size(); ++i)
        s += (i ? ", " : "") + TypeWord(m.params[i]) + " " + (i < m.paramNames.size() ? m.paramNames[i] : std::string("x"));
    return s + ")";
}
} // namespace

std::string CSharpScriptVM::CompletionDoc(const std::string& name) {
    static const struct { const char* n; const char* d; } kDocs[] = {
        {"MonoBehaviour", "public class Name : MonoBehaviour { ... }: a script you put on an object (the same as Behaviour)"},
        {"StartCoroutine", "StartCoroutine(Routine()): run a coroutine (a method that returns IEnumerator) beside the game"},
        {"StopCoroutine", "StopCoroutine(c) or StopCoroutine(\"Routine\"): stop a coroutine"},
        {"StopAllCoroutines", "StopAllCoroutines(): stop every coroutine this script started"},
        {"IEnumerator", "IEnumerator Routine() { ... yield return ...; }: a coroutine"},
        {"WaitForSeconds", "yield return new WaitForSeconds(seconds): wait that long (game time)"},
        {"WaitForSecondsRealtime", "yield return new WaitForSecondsRealtime(seconds): wait that long (real time)"},
        {"WaitUntil", "yield return new WaitUntil(() => condition): wait until it is true"},
        {"WaitWhile", "yield return new WaitWhile(() => condition): wait while it is true"},
        {"WaitForEndOfFrame", "yield return new WaitForEndOfFrame(): wait until after this frame's LateUpdate"},
        {"WaitForFixedUpdate", "yield return new WaitForFixedUpdate(): wait for the next physics step"},
        {"yield", "yield return null; waits a frame; yield break; ends the coroutine"},
        {"KeyCode", "KeyCode.Space, KeyCode.W, KeyCode.LeftShift...: a key for Input.GetKey"},
        {"print", "print(message): the same as Debug.Log"},
        {"SerializeField", "[SerializeField] private float speed = 2f;: a private field the Inspector shows"},
        {"Header", "[Header(\"Movement\")]: a heading above the next field in the Inspector"},
        {"Range", "[Range(0, 10)]: the field is a slider in the Inspector"},
        {"Tooltip", "[Tooltip(\"...\")]: help text for the field in the Inspector"},
        {"Start", "void Start(): once, before the first Update (IEnumerator Start() runs as a coroutine)"},
        {"Update", "void Update(): every frame (Time.deltaTime is the frame's seconds)"},
        {"FixedUpdate", "void FixedUpdate(): 50 times a second"},
        {"LateUpdate", "void LateUpdate(): every frame, after every Update"},
        {"Awake", "void Awake(): once, when the scene starts, before Start"},
        {"OnEnable", "void OnEnable(): when the object is switched on"},
        {"OnDisable", "void OnDisable(): when the object is switched off (its coroutines stop)"},
        {"OnDestroy", "void OnDestroy(): when the object is destroyed"},
        {"using", "using UnityEngine;: accepted; the engine's types are always there"},
        {"Instantiate", "Instantiate(prefab) or Instantiate(prefab, position, rotation[, parent]): a copy of an object (a public GameObject field set in the Inspector)"},
        {"Destroy", "Destroy(gameObject) at the end of this frame, or Destroy(gameObject, seconds) later"},
        {"Invoke", "Invoke(\"Method\", seconds): call a method of this script once, later"},
        {"InvokeRepeating", "InvokeRepeating(\"Method\", delay, every): call a method of this script again and again"},
        {"CancelInvoke", "CancelInvoke() or CancelInvoke(\"Method\"): stop the Invoke calls still waiting"},
        {"IsInvoking", "IsInvoking() or IsInvoking(\"Method\"): true while an Invoke call is waiting"},
        {"AddComponent", "AddComponent<Rigidbody>(): add a component to the object (Rigidbody, SpriteRenderer, LineRenderer)"},
        {"nameof", "nameof(Method): the name as text, e.g. Invoke(nameof(Spawn), 1f)"},
        {"try", "try { ... } catch (Exception e) { ... } finally { ... }: catch an error instead of stopping"},
        {"catch", "catch (Exception e) { Debug.Log(e.Message); }: runs when the try throws that kind of exception"},
        {"finally", "finally { ... }: always runs after the try (and any catch)"},
        {"throw", "throw new InvalidOperationException(\"why\");: stop with an error a catch can catch"},
        {"out", "int.TryParse(text, out int n) or void Get(out int x): the method sets the variable"},
        {"ref", "Mathf.SmoothDamp(a, b, ref velocity, 0.3f): the method reads and changes the variable"},
        {"params", "void Add(params int[] xs): any number of values become an array"},
        {"char", "'a': one letter (a one-letter string here); s[i] is one; char.IsDigit(c)"},
    };
    for (const auto& d : kDocs) if (name == d.n) return d.d;
    for (int i = 0; i < CSharpExceptionCount(); ++i)
        if (name == CSharpExceptionName(i)) return std::string("exception ") + name + ": throw new " + name + "(\"message\"); catch (" + name + " e) { e.Message }";
    for (const auto& e : CSharpEventMethods())
        if (name == e.name) return "void " + name + "(Collider other): " + e.when;
    for (const std::string& k : Keywords()) if (name == k) return "C# keyword";
    const EngineApi& api = EngineApi::CSharp();
    const std::size_t dot = name.find('.');
    if (dot != std::string::npos) {
        const std::string tn = name.substr(0, dot), m = name.substr(dot + 1);
        if (tn == "KeyCode") { const std::string k = CSharpKeyName(m); return k.empty() ? "" : "KeyCode." + m + ": the \"" + k + "\" key"; }
        const int idx = api.Find(tn);
        if (idx < 0) return "";
        const ApiType& t = api.types[(std::size_t)idx];
        for (const auto& p : t.staticProps) if (p.name == m) return TypeWord(p.type) + " " + t.name + "." + p.name + ": " + p.doc;
        for (const auto& f : t.staticMethods) if (f.name == m) return Signature(t, f, true) + ": " + f.doc;
        for (const auto& p : t.props) if (p.name == m) return TypeWord(p.type) + " " + p.name + ": " + p.doc;
        for (const auto& f : t.methods) if (f.name == m) return Signature(t, f, false) + ": " + f.doc;
        return "";
    }
    if (int idx = api.Find(name); idx >= 0) return "engine type " + name + ": " + api.types[(std::size_t)idx].doc;
    for (const ApiType& t : api.types) {
        for (const auto& p : t.props) if (p.name == name) return TypeWord(p.type) + " " + t.name + "." + p.name + ": " + p.doc;
        for (const auto& f : t.methods) if (f.name == name) return Signature(t, f, false) + ": " + f.doc;
    }
    for (const ApiType& t : api.types) {
        for (const auto& p : t.staticProps) if (p.name == name) return TypeWord(p.type) + " " + t.name + "." + p.name + ": " + p.doc;
        for (const auto& f : t.staticMethods) if (f.name == name) return Signature(t, f, true) + ": " + f.doc;
    }
    return "";
}

std::string CSharpScriptVM::KeyName(const std::string& keyCode) { return CSharpKeyName(keyCode); }
const std::vector<std::string>& CSharpScriptVM::KeyCodes() { return CSharpKeyCodes(); }

std::vector<std::string> CSharpScriptVM::CompletionMembers(const std::string& typeName) {
    std::vector<std::string> out;
    if (typeName == "KeyCode") return CSharpKeyCodes();
    const EngineApi& api = EngineApi::CSharp();
    std::string last = typeName;
    if (std::size_t d = last.find_last_of('.'); d != std::string::npos) last = last.substr(d + 1);
    int idx = api.Find(typeName);
    bool statics = idx >= 0;
    if (idx < 0) {   // a value: transform., gameObject., other.
        if (last == "transform") idx = api.transform;
        else if (last == "gameObject") idx = api.gameObject;
        else if (last == "other" || last == "collision" || last == "col") idx = api.collider;
    }
    if (idx < 0) return out;
    std::set<std::string> names;
    const ApiType& t = api.types[(std::size_t)idx];
    if (statics) {
        for (const auto& p : t.staticProps) names.insert(p.name);
        for (const auto& m : t.staticMethods) names.insert(m.name);
    }
    if (!statics || t.isValueType) {
        for (const auto& p : t.props) names.insert(p.name);
        for (const auto& m : t.methods) names.insert(m.name);
    }
    if (!statics && (idx == api.gameObject || idx == api.transform)) names.insert("GetComponent");
    if (idx == api.vector3 && !statics) { names.insert("x"); names.insert("y"); names.insert("z"); }
    return {names.begin(), names.end()};
}

} // namespace okay
