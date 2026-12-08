// Visual Scripting's pin types, function signatures, type names and declared variable types (the pure parts of
// engine/src/VisualScript/VsTypes.cpp and VsDecl.cpp) against their OkayScript port
// (okayscript/engine/visualscript/pin_types.okay and decl.okay, through pin_types_c.okay; design note 100). The
// engine's .cpp files are compiled here unchanged; the node table and the graph checker of VsTypes.cpp are not called
// and the linker drops them (.cxxflags: one section per function, --gc-sections; GNU linker on ELF only, so no
// windows-x64 run, .only). Inputs: every pair of pin letters (and letters that are no type), type names in every
// spelling, random and damaged signature texts, Const texts in every strtod form, scope names, type texts with struct
// tables, random declaration lists. The same answers and bytes on every input. Our own code.
#include "c_abi.hpp"

#include "../../../engine/src/VisualScript/VsDecl.cpp"
#include "../../../engine/src/VisualScript/VsTypes.cpp"

#include "compare_util.hpp"
#include "visualscript_compare.hpp"

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace okay::vs {
std::string VsObjectName(std::uint64_t id) { return "Obj" + std::to_string(id); }
bool VsObjectAlive(std::uint64_t) { return true; }
bool VsComponentAlive(const VsObject&) { return true; }
std::string VsComponentName(const VsObject&) { return "C"; }
} // namespace okay::vs

extern "C" {
OKAY_C bool okay_vs_pin_compatible(uint8_t from, uint8_t to);
OKAY_C uint64_t okay_vs_pin_type_name(uint8_t t, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_vs_conversion_hint(uint8_t from, uint8_t to, uint8_t* out, uint64_t room);
OKAY_C bool okay_vs_pin_type_from_name(const uint8_t* p, uint64_t n, uint8_t* out);
OKAY_C uint8_t okay_vs_const_type(const uint8_t* p, uint64_t n);
OKAY_C uint64_t okay_vs_function_name_of(const uint8_t* p, uint64_t n, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_vs_parse_function_signature(const uint8_t* p, uint64_t n, uint8_t* out, uint64_t room);
OKAY_C bool okay_vs_valid_ident(const uint8_t* p, uint64_t n);
OKAY_C bool okay_vs_scope_from_name(const uint8_t* p, uint64_t n, int32_t* out);
OKAY_C uint64_t okay_vs_scope_name(int32_t s, uint8_t* out, uint64_t room);
OKAY_C uint8_t okay_vs_decl_out_type(const uint8_t* t, uint64_t nt, const uint8_t* a, uint64_t na, int32_t pin,
                                     const uint8_t* d, uint64_t nd, uint8_t* elem);
OKAY_C uint8_t okay_vs_decl_in_type(const uint8_t* t, uint64_t nt, const uint8_t* a, uint64_t na, int32_t pin,
                                    const uint8_t* d, uint64_t nd);
OKAY_C uint64_t okay_vs_parse_var_type(const uint8_t* p, uint64_t n, const uint8_t* s, uint64_t ns, uint8_t* out,
                                       uint64_t room);
}

namespace {

using namespace okay::vs;
using namespace vstest;
InputRandom rnd(0x3C6EF372FE94F82BULL);

// A struct table with no fields (ParseVarType only looks at the names).
std::string EncodeStructNames(const std::vector<StructDef>& structs) {
    std::string o;
    U32(o, uint32_t(structs.size()));
    for (const auto& s : structs) { Piece(o, s.name); U32(o, 0); }
    return o;
}

const char kOdd[] = " \t\n:,()->_<>#\"aZ09.";

// A word with its letters' case changed at random.
std::string Recase(std::string s) {
    for (auto& c : s) {
        if (rnd.Below(3) == 0) c = char(std::toupper(static_cast<unsigned char>(c)));
    }
    return s;
}

const char* const kTypeWords[] = {"Number", "number", "float", "int", "Bool", "boolean", "Text", "string", "Vector3",
                                  "vec3", "Color", "colour", "Object", "GameObject", "List", "Map", "Dictionary", "Any",
                                  "array", "n", "b", "t", "v", "c", "o", "l", "m", "", "Num", "Vec", "Enemy", "s0",
                                  "Thing", "list<number>", "Map<Vector3>", "List<List>", "Map<>", "List<Object",
                                  "Array<Enemy>", "Foo<Number>", "<Number>", "List < Text >", " Map\t<colour> ", "<",
                                  ">", "List<>x>", "s1"};

std::string TypeWord() {
    std::string w = kTypeWords[rnd.Below(uint32_t(sizeof(kTypeWords) / sizeof(kTypeWords[0])))];
    if (rnd.Below(3) == 0) w = Recase(w);
    if (rnd.Below(6) == 0) w = DamagedText(rnd, w, kOdd, uint32_t(sizeof(kOdd) - 1), false);
    return w;
}

std::string Signature() {
    static const char* const names[] = {"Damage", "Reset", "_f", "9x", "", "a b", "Heal2", "x-y"};
    static const char* const pins[] = {"amount", "who", "left", "dead", "_", "2x", "", "a b"};
    std::string s = names[rnd.Below(8)];
    if (rnd.Below(6) == 0) return s;
    s += rnd.Below(8) == 0 ? " ( " : "(";
    const uint32_t np = rnd.Below(4);
    for (uint32_t i = 0; i < np; ++i) {
        if (i) s += rnd.Below(6) == 0 ? ",," : ", ";
        s += pins[rnd.Below(8)];
        if (rnd.Below(3)) { s += rnd.Below(4) == 0 ? " : " : ": "; s += TypeWord(); }
    }
    if (rnd.Below(12) != 0) s += ")";
    if (rnd.Below(2)) {
        s += rnd.Below(6) == 0 ? " =>" : " -> ";
        const uint32_t nr = 1 + rnd.Below(3);
        for (uint32_t i = 0; i < nr; ++i) {
            if (i) s += ", ";
            s += pins[rnd.Below(8)];
            if (rnd.Below(3)) { s += ": "; s += TypeWord(); }
        }
    }
    if (rnd.Below(5) == 0) s = "  " + s + "\t";
    if (rnd.Below(5) == 0) s = DamagedText(rnd, s, kOdd, uint32_t(sizeof(kOdd) - 1), true);
    return s;
}

std::string ExpectedSignature(const std::string& text) {
    FunctionSig sig;
    std::string err;
    const bool ok = ParseFunctionSignature(text, sig, &err);
    std::string o(1, ok ? 1 : 0);
    Piece(o, err);
    Piece(o, sig.name);
    for (const auto* list : {&sig.params, &sig.returns}) {
        U32(o, uint32_t(list->size()));
        for (const auto& p : *list) { Piece(o, p.name); o.push_back(char(p.type)); }
    }
    return o;
}

std::string ConstText() {
    static const char* const t[] = {"", "3", "-2.5", "1e5", "1e", "0x1A", "0x", "inf", "-nan", "nan(12)", "\"hi\"",
                                    "\"", "\"\"", "true", "false", "True", " 3", "3 ", "  ", ".", "+.5e-3", "abc",
                                    "1.5f", "infinity", "INF", "0x1p", "0x1p+3"};
    std::string s = t[rnd.Below(uint32_t(sizeof(t) / sizeof(t[0])))];
    if (rnd.Below(8) == 0) s.insert(s.begin() + rnd.Below(uint32_t(s.size() + 1)), '\0');
    if (rnd.Below(4) == 0) s = DamagedText(rnd, s, "0123456789.eE+-x\" ", 18, false);
    return s;
}

} // namespace

int main() {
    // Every pair of letters (the nine types and a few that are none).
    int bad = 0;
    int pairs = 0;
    const char letters[] = "ANBTVOLMC?a\0";
    for (int i = 0; i < 12; ++i) {
        for (int j = 0; j < 12; ++j) {
            const auto a = PinType(letters[i]);
            const auto b = PinType(letters[j]);
            ++pairs;
            bad += !Same(PinCompatible(a, b) == okay_vs_pin_compatible(uint8_t(a), uint8_t(b)), "PinCompatible",
                         std::string(1, letters[i]) + letters[j]);
            const std::string hint = Out([&](uint8_t* o, uint64_t r) { return okay_vs_conversion_hint(uint8_t(a), uint8_t(b), o, r); });
            bad += !Same(hint == ConversionHint(a, b), "ConversionHint", std::string(1, letters[i]) + letters[j]);
        }
        const std::string name = Out([&](uint8_t* o, uint64_t r) { return okay_vs_pin_type_name(uint8_t(letters[i]), o, r); });
        bad += !Same(name == PinTypeName(PinType(letters[i])), "PinTypeName", std::string(1, letters[i]));
    }
    ReportCount("pin type pairs", pairs, bad);

    // Type names, Const texts, names, scopes.
    bad = 0;
    const int nNames = 40000;
    for (int i = 0; i < nNames; ++i) {
        const std::string w = rnd.Below(4) == 0 ? DamagedText(rnd, TypeWord(), kOdd, uint32_t(sizeof(kOdd) - 1), true) : TypeWord();
        PinType a = PinType('?');
        uint8_t b = '?';
        const bool x = PinTypeFromName(w, a);
        const bool y = okay_vs_pin_type_from_name(P(w), w.size(), &b);
        bad += !Same(x == y && uint8_t(a) == b, "PinTypeFromName", w);
        bad += !Same(VsValidIdent(w) == okay_vs_valid_ident(P(w), w.size()), "VsValidIdent", w);
        VarScope sc = VarScope::Global;
        int32_t sp = 2;
        static const char* const scopes[] = {"object", "Scene", "GLOBAL", "graph", "local", "objects", "", "glob al"};
        const std::string sw = rnd.Below(2) ? Recase(scopes[rnd.Below(8)]) : w;
        const bool s1 = VarScopeFromName(sw, sc);
        const bool s2 = okay_vs_scope_from_name(P(sw), sw.size(), &sp);
        bad += !Same(s1 == s2 && int(sc) == sp, "VarScopeFromName", sw);
        const std::string c = ConstText();
        bad += !Same(uint8_t(ConstType(c)) == okay_vs_const_type(P(c), c.size()), "ConstType", c);
    }
    for (int s = -1; s < 4; ++s) {
        const std::string n = Out([&](uint8_t* o, uint64_t r) { return okay_vs_scope_name(s, o, r); });
        bad += !Same(n == VarScopeName(VarScope(s)), "VarScopeName", std::to_string(s));
    }
    ReportCount("names, scopes and Const texts", nNames, bad);

    // Function signatures.
    bad = 0;
    int good = 0;
    const int nSigs = 60000;
    for (int i = 0; i < nSigs; ++i) {
        const std::string s = Signature();
        const std::string want = ExpectedSignature(s);
        const std::string got = Out([&](uint8_t* o, uint64_t r) { return okay_vs_parse_function_signature(P(s), s.size(), o, r); });
        const std::string name = Out([&](uint8_t* o, uint64_t r) { return okay_vs_function_name_of(P(s), s.size(), o, r); });
        if (want[0]) ++good;
        bad += !Same(got == want, "ParseFunctionSignature", s);
        bad += !Same(name == FunctionNameOf(s), "FunctionNameOf", s);
    }
    std::printf("signatures: %d (valid: %d)\n", nSigs, good);
    ReportCount("function signatures", nSigs, bad);

    // Type texts against struct tables.
    bad = 0;
    good = 0;
    const int nTypes = 40000;
    for (int i = 0; i < nTypes; ++i) {
        std::vector<StructDef> structs;
        static const char* const sn[] = {"Enemy", "s0", "s1", "Thing", "enemy", "List"};
        const uint32_t ns = rnd.Below(4);
        for (uint32_t k = 0; k < ns; ++k) { StructDef d; d.name = sn[rnd.Below(6)]; structs.push_back(d); }
        const std::string text = TypeWord();
        const std::string es = EncodeStructNames(structs);
        VarType t;
        t.base = PinType::Text;
        std::string err;
        const bool ok = ParseVarType(text, structs, t, &err);
        std::string want(1, ok ? 1 : 0);
        EncodeType(want, t);
        Piece(want, err);
        Piece(want, VarTypeText(t));
        if (ok) ++good;
        const std::string got = Out([&](uint8_t* o, uint64_t r) { return okay_vs_parse_var_type(P(text), text.size(), P(es), es.size(), o, r); });
        bad += !Same(got == want, "ParseVarType", text);
    }
    std::printf("type texts: %d (known: %d)\n", nTypes, good);
    ReportCount("type texts", nTypes, bad);

    // The types variable nodes get from declarations.
    bad = 0;
    const int nDecls = 40000;
    for (int i = 0; i < nDecls; ++i) {
        std::vector<VarDecl> decls;
        static const char* const names[] = {"hp", "score", "items", "hp ", "Score"};
        const uint32_t nd = rnd.Below(6);
        for (uint32_t k = 0; k < nd; ++k) {
            VarDecl d;
            d.name = names[rnd.Below(5)];
            d.type.base = PinType("ANBTVOLMC"[rnd.Below(9)]);
            d.type.elem = PinType("ANBTVOLMC"[rnd.Below(9)]);
            d.scope = VarScope(rnd.Below(3));
            d.legacy = rnd.Below(5) == 0;
            decls.push_back(d);
        }
        std::string ed;
        U32(ed, uint32_t(decls.size()));
        for (const auto& d : decls) {
            Piece(ed, d.name);
            EncodeType(ed, d.type);
            ed.push_back(char(d.scope));
            ed.push_back(d.legacy ? 1 : 0);
        }
        static const char* const types[] = {"GetVar", "GetSceneVar", "GetGlobalVar", "SetVar", "SetSceneVar",
                                            "SetGlobalVar", "AddVar", "Get", "GetVarX", "getvar", "Var", ""};
        const std::string type = types[rnd.Below(12)];
        const std::string arg = names[rnd.Below(5)];
        const int pin = rnd.Below(5) == 0 ? int(rnd.Below(3)) - 1 : 0;
        PinType elemA = PinType('?');
        uint8_t elemB = '?';
        const PinType outA = DeclOutType(type, arg, pin, decls, &elemA);
        const uint8_t outB = okay_vs_decl_out_type(P(type), type.size(), P(arg), arg.size(), pin, P(ed), ed.size(), &elemB);
        bad += !Same(uint8_t(outA) == outB && uint8_t(elemA) == elemB, "DeclOutType", type + " " + arg);
        const PinType inA = DeclInType(type, arg, pin, decls);
        const uint8_t inB = okay_vs_decl_in_type(P(type), type.size(), P(arg), arg.size(), pin, P(ed), ed.size());
        bad += !Same(uint8_t(inA) == inB, "DeclInType", type + " " + arg);
    }
    ReportCount("declared variable types", nDecls, bad);

    std::printf("%s\n", DifferTotal() == 0 ? "identical" : "DIFFERENT");
    return DifferTotal() == 0 ? 0 : 1;
}
