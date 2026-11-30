// C# game scripts (language "csharp"): the typed pipeline reading C# (see CSharpScriptVM.hpp), and what the
// Script Editor and the Inspector need from it - the settings, the keywords, completion names and docs.
// Keywords from the C# language specification (ECMA-334 6.4.4); the rest from the engine's binding table.
#include "okay/Scripting/CSharpScriptVM.hpp"
#include "okay/Scripting/ScriptHotReload.hpp"
#include "ScriptInternal.hpp"
#include <cmath>
#include <cstdio>
#include <set>

namespace okay {

using namespace script;

CSharpScriptVM::CSharpScriptVM() : NextScriptVM(CSharpTag{}) {}

namespace {
// A field type whose values mean the same in the new version of the script: numbers, text, vectors, engine objects,
// enums and lists / dictionaries / arrays of them (an object of one of the script's classes belongs to the old
// version's classes, so it starts fresh).
bool Portable(const Program& p, const Type& t, int depth = 0) {
    if (depth > 8) return false;
    switch (t.kind) {
        case TK::Int: case TK::Float: case TK::Bool: case TK::String: case TK::Vector3: case TK::Object: case TK::Enum: case TK::Char:
            return true;
        case TK::Array: return t.id >= 0 && Portable(p, p.arrays[(std::size_t)t.id], depth + 1);
        case TK::List: case TK::Dict: case TK::Pair: {
            const Program::Generic& g = p.generics[(std::size_t)t.id];
            return Portable(p, g.a, depth + 1) && (t.kind == TK::List || Portable(p, g.b, depth + 1));
        }
        default: return false;
    }
}
// C#'s hot reload carrier (ScriptHotReload.hpp): every field of the script class whose name and type are the same in
// the new version keeps its value as it is, lists and dictionaries included (the default carrier only knows values
// the engine can hold, so it would lose those).
void CarryCSharp(IScriptVM& from, IScriptVM& to, HotReloadResult& r) {
    auto* a = dynamic_cast<NextScriptVM*>(&from);
    auto* b = dynamic_cast<NextScriptVM*>(&to);
    Instance* ia = a ? a->RunningInstance() : nullptr;
    Instance* ib = b ? b->RunningInstance() : nullptr;
    if (!ia || !ib || !ia->program().Component() || !ib->program().Component()) { hotreload::CarryGlobals(from, to, r); return; }
    const Program& pa = ia->program();
    const Program& pb = ib->program();
    const ClassDecl& ca = *pa.Component();
    const ClassDecl& cb = *pb.Component();
    std::vector<bool> used(ca.fields.size(), false);
    for (std::size_t i = 0; i < cb.fields.size(); ++i) {
        const FieldDecl& f = cb.fields[i];
        if (f.isStatic || f.isConst) continue;
        bool found = false;
        for (std::size_t j = 0; j < ca.fields.size(); ++j) {
            const FieldDecl& g = ca.fields[j];
            if (g.name != f.name || g.isStatic || g.isConst) continue;
            found = true;
            used[j] = true;
            if (pa.NameOf(g.resolved) == pb.NameOf(f.resolved) && Portable(pb, f.resolved) && j < ia->Fields().size() && i < ib->Fields().size()) {
                ib->Fields()[i] = ia->Fields()[j];
                r.kept.push_back(f.name);
            } else {
                r.dropped.push_back(f.name);
            }
        }
        if (!found) r.added.push_back(f.name);
    }
    for (std::size_t j = 0; j < ca.fields.size(); ++j)
        if (!used[j] && !ca.fields[j].isStatic && !ca.fields[j].isConst) r.dropped.push_back(ca.fields[j].name);
}
[[maybe_unused]] const bool g_carrierRegistered = (hotreload::RegisterStateCarrier(CSharpScriptVM::kLanguage, CarryCSharp), true);
} // namespace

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
    (void)t; (void)prog;
    return "";
}
// A "// setting ..." line (docs/scripting/okay_api.md, Settings): group="..." label="..." tip="..." unit="..."
// range=low..high, in any order, every word optional. False when the line isn't one.
bool SettingLine(const std::string& raw, CSharpScriptVM::Setting& s) {
    std::size_t i = raw.find_first_not_of(" \t");
    if (i == std::string::npos || raw.compare(i, 2, "//") != 0) return false;
    i = raw.find_first_not_of(" \t", i + 2);
    if (i == std::string::npos || raw.compare(i, 7, "setting") != 0) return false;
    i += 7;
    if (i < raw.size() && !std::isspace((unsigned char)raw[i])) return false;
    while (i < raw.size()) {
        while (i < raw.size() && std::isspace((unsigned char)raw[i])) ++i;
        std::string key;
        while (i < raw.size() && (std::isalnum((unsigned char)raw[i]) || raw[i] == '_')) key += raw[i++];
        if (key.empty() || i >= raw.size() || raw[i] != '=') break;
        ++i;
        std::string val;
        if (i < raw.size() && raw[i] == '"') {
            ++i;
            while (i < raw.size() && raw[i] != '"') val += raw[i++];
            ++i;
        } else {
            while (i < raw.size() && !std::isspace((unsigned char)raw[i])) val += raw[i++];
        }
        if (key == "group") s.header = val;
        else if (key == "tip") s.tooltip = val;
        else if (key == "unit") s.unit = val;
        else if (key == "label") s.label = val;
        else if (key == "range") {
            const std::size_t dots = val.find("..");
            if (dots != std::string::npos) {
                char* e1 = nullptr; char* e2 = nullptr;
                const std::string lo = val.substr(0, dots), hi = val.substr(dots + 2);
                const float a = std::strtof(lo.c_str(), &e1), b = std::strtof(hi.c_str(), &e2);
                if (e1 && !*e1 && e2 && !*e2 && !lo.empty() && !hi.empty()) { s.hasRange = true; s.rangeMin = a; s.rangeMax = b; }
            }
        }
    }
    return true;
}
} // namespace

std::vector<CSharpScriptVM::Setting> CSharpScriptVM::Settings(const std::string& source) {
    std::vector<Setting> out;
    std::shared_ptr<Program> prog = Compile(source, Dialect::CSharp);
    if (!prog->ok()) return out;
    const ClassDecl* c = prog->Component();
    Instance inst(prog, nullptr);
    try { inst.Init(); } catch (const RuntimeError&) {}   // starting values only (they can't use the object)
    std::vector<std::string> lines;
    for (std::size_t a = 0, b; a <= source.size(); a = b + 1) {
        b = source.find('\n', a);
        if (b == std::string::npos) b = source.size();
        lines.push_back(source.substr(a, b - a));
    }
    for (const FieldDecl& f : c->fields) {
        if (f.isConst || f.isStatic || f.isProperty || f.isEvent) continue;
        Setting s;
        // the "// setting ..." line right above the field (or above the comments and attributes before it)
        bool described = false;
        for (int ln = f.loc.line - 2; ln >= 0 && ln >= f.loc.line - 4 && ln < (int)lines.size(); --ln) {
            if (SettingLine(lines[(std::size_t)ln], s)) { described = true; break; }
            const std::string& t = lines[(std::size_t)ln];
            const std::size_t k = t.find_first_not_of(" \t");
            if (k == std::string::npos || t.compare(k, 2, "//") != 0) break;   // only other comment lines in between
        }
        if (!f.isPublic && !described) continue;   // a private field is a setting only with a setting line
        s.name = f.name;
        s.type = prog->NameOf(f.resolved);
        s.defaultText = DefaultText(inst.GetField(f.name), f.resolved, *prog);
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
        "partial", "typeof", "async", "await"};
    return k;
}

std::vector<std::string> CSharpScriptVM::CompletionNames() {
    std::set<std::string> names;
    for (const std::string& k : Keywords()) names.insert(k);
    CSharpScriptVM vm;
    for (const std::string& n : vm.BuiltinNames()) names.insert(n);
    for (const char* n : {"List", "Dictionary", "Func", "Action", "Exception", "Okay", "Script", "Math", "string.Join", "string.Format",
                          "int.Parse", "int.TryParse", "float.Parse", "char.IsDigit"})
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
        {"Script", "public class Name : Script { ... }: a script you put on an object (Okay.Script)"},
        {"Okay", "Okay.<Area>.<Function>(...): the OkayEngine API (Okay.Transform.MoveBy, Okay.Input.KeyHeld, Okay.Log ...)"},
        {"using", "using Okay;: lets you write Script for Okay.Script; other using lines name C#'s own namespaces"},
        {"setting", "// setting group=\"Movement\" range=0..20 unit=\"m/s\" tip=\"...\": the line above a field describes it in the Inspector"},
        {"Exception", "throw new Exception(\"...\"); catch (Exception e) { ... e.Message ... }"},
    };
    for (const auto& d : kDocs) if (name == d.n) return d.d;
    if (const CSharpHook* h = CSharpHookNamed(name))
        return std::string("void ") + name + (h->arg == 1 ? "(float dt)" : h->arg == 2 ? "(GameObject other)" : "()") + ": " + h->when;
    for (const std::string& k : Keywords()) if (name == k) return "C# keyword";
    const EngineApi& api = EngineApi::CSharp();
    const std::size_t dot = name.find('.');
    if (dot != std::string::npos) {
        const std::string tn = name.substr(0, dot), m = name.substr(dot + 1);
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


std::vector<std::string> CSharpScriptVM::CompletionMembers(const std::string& typeName) {
    std::vector<std::string> out;
    const EngineApi& api = EngineApi::CSharp();
    std::string last = typeName;
    if (std::size_t d = last.find_last_of('.'); d != std::string::npos) last = last.substr(d + 1);
    int idx = api.Find(typeName);
    bool statics = idx >= 0;
    if (idx < 0 && typeName.rfind("Okay.", 0) != 0) idx = api.Find("Okay." + typeName);   // Transform. after Okay.
    if (idx < 0 && last == "other") idx = api.gameObject;   // the other object in a hit or overlap hook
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
    if (idx == api.vector3 && !statics) { names.insert("x"); names.insert("y"); names.insert("z"); }
    return {names.begin(), names.end()};
}

} // namespace okay
