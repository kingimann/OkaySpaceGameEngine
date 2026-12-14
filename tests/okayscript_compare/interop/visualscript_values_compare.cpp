// Visual Scripting's values and declared types (engine/include/okay/VisualScript/VsValue.hpp and
// engine/src/VisualScript/VsDecl.cpp) against their OkayScript port (okayscript/engine/visualscript/value.okay and
// decl.okay, through value_c.okay, compiled with `okayscript build --emit obj` and linked here; design note 100).
// The engine's .cpp files are compiled here unchanged. VsDecl.cpp calls PinTypeName of VsTypes.cpp, which is compiled
// too; the rest of VsTypes.cpp (the node table, the checker) is not called, and the linker drops it
// (visualscript_values_compare.cxxflags: one section per function, --gc-sections). That works with the GNU linker on
// ELF only, so this program is not in the windows-x64 run (.only); the windows-x64 code runs through the stand-ins.
// The scene lookups a value makes (an object's name, whether it is alive) are stand-ins below, and the port is given
// what they answer, as the engine's glue would give it. Values cross in the port's binary form (Encode below, the same
// layout as value.okay's), so every float keeps its bits. Inputs: random values (every kind, NaN and other odd floats,
// texts made of the characters the readers treat specially, objects alive, gone and with components, lists and maps
// nested past the 16-level literal limit and the 64-level copy limit), literal texts written from them and damaged,
// numbers in every strtod form, random type and struct tables. The same bytes on every input. With
// OKAY_INTEROP_TIMING=1 it also times both. Our own code.
#include "c_abi.hpp"

#include "../../../engine/src/VisualScript/VsDecl.cpp"
#include "../../../engine/src/VisualScript/VsTypes.cpp"

#include "compare_util.hpp"
#include "visualscript_compare.hpp"

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

// The scene lookups VsValue makes (NodeGraph.cpp and ScriptBindings.cpp in the engine): fixed stand-ins.
namespace okay::vs {
std::string VsObjectName(std::uint64_t id) {
    if (id % 7 == 0) return "";   // destroyed
    if (id % 5 == 1) return "Odd \"name\" #" + std::to_string(id);
    return "Obj" + std::to_string(id);
}
bool VsObjectAlive(std::uint64_t id) { return id % 7 != 0 && id % 11 != 3; }
bool VsComponentAlive(const VsObject& o) { return o.comp % 3 != 0; }
std::string VsComponentName(const VsObject& o) { return "Light(" + VsObjectName(o.id) + ")#" + std::to_string(o.index); }
} // namespace okay::vs

extern "C" {
OKAY_C uint64_t okay_vs_value_read(const uint8_t* v, uint64_t n, int32_t literalDepth, int32_t maxItems, int32_t copyDepth,
                                   uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_vs_parse_literal(const uint8_t* p, uint64_t n, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_vs_format_number(float f, uint8_t* out, uint64_t room);
OKAY_C bool okay_vs_parse_finite(const uint8_t* p, uint64_t n, float* out);
OKAY_C int32_t okay_vs_compare(const uint8_t* a, uint64_t na, const uint8_t* b, uint64_t nb);
OKAY_C uint64_t okay_vs_coerce(const uint8_t* t, uint64_t nt, const uint8_t* v, uint64_t nv, const uint8_t* s, uint64_t ns,
                               uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_vs_parse_typed(const uint8_t* t, uint64_t nt, const uint8_t* x, uint64_t nx, const uint8_t* s,
                                    uint64_t ns, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_vs_default_for(const uint8_t* t, uint64_t nt, const uint8_t* s, uint64_t ns, uint8_t* out,
                                    uint64_t room);
}

namespace {

using namespace okay::vs;
using namespace vstest;
InputRandom rnd(0x51A7E0C3D2B49F17ULL);

// ---- value.okay's binary form

void F32(std::string& o, float f) { U32(o, Bits(f)); }

void Encode(std::string& o, const VsValue& v) {
    if (v.IsNumber()) { o += 'N'; F32(o, v.AsFloat()); }
    else if (v.IsBool()) { o += 'B'; o.push_back(v.AsBool() ? 1 : 0); }
    else if (v.IsString()) { o += 'T'; Piece(o, v.AsString()); }
    else if (v.IsVec3()) { const okay::Vec3 p = v.AsVec3(); o += 'V'; F32(o, p.x); F32(o, p.y); F32(o, p.z); }
    else if (v.IsColor()) { const VsColor c = v.AsColor(); o += 'C'; F32(o, c.r); F32(o, c.g); F32(o, c.b); F32(o, c.a); }
    else if (v.IsObject()) {
        // what the port is told: the name AsString gives and whether AsBool finds it alive
        const VsObject r = v.AsObjectRef();
        o += 'O';
        U32(o, uint32_t(r.id));
        U32(o, uint32_t(r.id >> 32));
        U32(o, r.comp);
        U32(o, r.index);
        o.push_back(v.AsBool() ? 1 : 0);
        Piece(o, v.AsString());
    } else if (v.IsArray()) {
        auto a = v.AsArray();
        o += 'L';
        U32(o, uint32_t(a->size()));
        for (const auto& e : *a) Encode(o, e);
    } else {
        auto m = v.AsMap();
        o += 'M';
        U32(o, uint32_t(m->size()));
        for (const auto& kv : *m) { Piece(o, kv.first); Encode(o, kv.second); }
    }
}
std::string Enc(const VsValue& v) {
    std::string o;
    Encode(o, v);
    return o;
}

std::string EncodeStructs(const std::vector<StructDef>& structs) {
    std::string o;
    U32(o, uint32_t(structs.size()));
    for (const auto& s : structs) {
        Piece(o, s.name);
        U32(o, uint32_t(s.fields.size()));
        for (const auto& f : s.fields) { Piece(o, f.name); EncodeType(o, f.type); Encode(o, f.def); }
    }
    return o;
}

// ---- random inputs (each draw in its own statement: the order of draws must not depend on the compiler)

float OddFloat() {
    switch (rnd.Below(24)) {
    case 0: return std::numeric_limits<float>::quiet_NaN();
    case 1: {   // a NaN with a payload and either sign
        const uint32_t payload = uint32_t(rnd.Next() & 0x7fffff);
        const uint32_t sign = rnd.Below(2) << 31;
        const uint32_t b = 0x7f800001u | payload | sign;
        float f;
        std::memcpy(&f, &b, 4);
        return f;
    }
    case 2: return std::numeric_limits<float>::infinity();
    case 3: return -std::numeric_limits<float>::infinity();
    case 4: return 0.0f;
    case 5: return -0.0f;
    case 6: { uint32_t b = uint32_t(rnd.Next()); float f; std::memcpy(&f, &b, 4); return f; }   // any bits
    case 7: return float(int(rnd.Below(2001)) - 1000);
    case 8: {   // large whole numbers (and quarters of them)
        const float whole = float(int64_t(rnd.Next() >> 1) - (1LL << 62));
        return rnd.Below(2) ? whole : whole * 0.25f;
    }
    case 9: return 9.0e18f;
    case 10: return -9.0e18f;
    case 11: { uint32_t b = uint32_t(rnd.Below(0x800000)); float f; std::memcpy(&f, &b, 4); return f; }   // subnormal
    case 12: return float(int(rnd.Below(200)) - 100) / 8.0f;
    case 13: return float(int(rnd.Below(2000000)) - 1000000) / 1000.0f;
    case 14: return 1.0e30f;
    default: return RandIn(rnd, -1000.0f, 1000.0f);
    }
}

const char kTextChars[] = "abcXYZ019 \t\n\"\\#@,:[]{}()-+.eExp_'\r\v\f";
std::string RandomText(uint32_t maxLen) {
    static const char* const words[] = {"true", "false", "yes", "no", " 12 ", "0x1p3", "#ff00ff", "#11223344", "1e5",
                                        "-.5", "nan", "inf", "  ", "TRUE", " No ", "3abc", "0x", "1e400", "1e-50",
                                        "0x1.8p-140", "@Name", "(1, 2, 3)", "[1, 2]", "{a: 1}", "\"q\"", "Number",
                                        "List<Text>", "0", "-0", "+7", "1.5e-45", "3.4028236e38", "\t-2.5\n"};
    if (rnd.Below(3) == 0) {
        std::string w = words[rnd.Below(uint32_t(sizeof(words) / sizeof(words[0])))];
        if (rnd.Below(4) == 0) w = DamagedText(rnd, w, kTextChars, uint32_t(sizeof(kTextChars) - 1), true);
        return w;
    }
    const uint32_t n = rnd.Below(maxLen + 1);
    std::string s;
    for (uint32_t i = 0; i < n; ++i) {
        if (rnd.Below(16) == 0) s.push_back(char(rnd.Next() >> 56));
        else s.push_back(kTextChars[rnd.Below(uint32_t(sizeof(kTextChars) - 1))]);
    }
    return s;
}

std::string RandomKey() {
    static const char* const keys[] = {"a", "b", "hp", "name", "pos", "x_1", "_", "with space", "9lives", "", "k-1",
                                       "a.b", "\"q\"", "Ünï", "z"};
    if (rnd.Below(4) == 0) return RandomText(6);
    return keys[rnd.Below(uint32_t(sizeof(keys) / sizeof(keys[0])))];
}

VsValue RandomValue(int depth, int maxDepth) {
    const uint32_t pick = depth >= maxDepth ? rnd.Below(6) : rnd.Below(9);
    switch (pick) {
    case 0: return VsValue(OddFloat());
    case 1: return VsValue(rnd.Below(2) == 1);
    case 2: { std::string t = RandomText(rnd.Below(8) == 0 ? 60 : 10); return VsValue(t); }
    case 3: {
        const float x = OddFloat();
        const float y = OddFloat();
        const float z = OddFloat();
        return VsValue(okay::Vec3{x, y, z});
    }
    case 4: {
        const float r = rnd.Below(3) ? RandIn(rnd, -0.2f, 1.2f) : OddFloat();
        const float g = rnd.Below(3) ? RandIn(rnd, -0.2f, 1.2f) : OddFloat();
        const float b = rnd.Below(3) ? RandIn(rnd, -0.2f, 1.2f) : OddFloat();
        const float a = rnd.Below(3) ? RandIn(rnd, -0.2f, 1.2f) : OddFloat();
        return VsValue::Color(r, g, b, a);
    }
    case 5: {
        const uint64_t id = rnd.Below(4) == 0 ? 0 : (rnd.Below(8) == 0 ? rnd.Next() : rnd.Below(60));
        if (rnd.Below(4) == 0) {
            const uint32_t comp = rnd.Below(6);
            const uint32_t index = rnd.Below(3);
            return VsValue::ComponentHandle(id, comp, index);
        }
        return VsValue::Object(id);
    }
    case 6: case 7: {
        VsValue a = VsValue::MakeArray();
        const uint32_t n = rnd.Below(5);
        for (uint32_t i = 0; i < n; ++i) a.AsArray()->push_back(RandomValue(depth + 1, maxDepth));
        return a;
    }
    default: {
        VsValue m = VsValue::MakeMap();
        const uint32_t n = rnd.Below(5);
        for (uint32_t i = 0; i < n; ++i) {
            std::string k = RandomKey();
            (*m.AsMap())[k] = RandomValue(depth + 1, maxDepth);
        }
        return m;
    }
    }
}

// A chain of lists and maps `levels` deep with a value at the bottom (the depth limits).
VsValue DeepValue(int levels) {
    VsValue v = RandomValue(0, 1);
    for (int i = 0; i < levels; ++i) {
        if (rnd.Below(2)) {
            VsValue a = VsValue::MakeArray();
            a.AsArray()->push_back(v);
            if (rnd.Below(3) == 0) a.AsArray()->push_back(VsValue(1.5f));
            v = a;
        } else {
            VsValue m = VsValue::MakeMap();
            (*m.AsMap())["k"] = v;
            v = m;
        }
    }
    return v;
}

VsValue AnyValue() {
    if (rnd.Below(20) == 0) {
        const int levels = 10 + int(rnd.Below(65));
        return DeepValue(levels);
    }
    const int maxDepth = 1 + int(rnd.Below(4));
    return RandomValue(0, maxDepth);
}

const PinType kTypes[] = {PinType::Any, PinType::Number, PinType::Bool, PinType::Text, PinType::Vec3,
                          PinType::Object, PinType::List, PinType::Map, PinType::Color};
PinType AnyPin() { return kTypes[rnd.Below(9)]; }

VarType RandomType(const std::vector<StructDef>& structs) {
    VarType t;
    if (rnd.Below(5) == 0) {
        t.base = PinType::Map;
        if (!structs.empty() && rnd.Below(4) != 0) t.structName = structs[rnd.Below(uint32_t(structs.size()))].name;
        else t.structName = rnd.Below(2) ? "Missing" : "s0";
        return t;
    }
    t.base = AnyPin();
    if (t.base == PinType::List || t.base == PinType::Map || rnd.Below(10) == 0) t.elem = AnyPin();
    return t;
}

std::vector<StructDef> RandomStructs() {
    std::vector<StructDef> structs;
    const uint32_t n = rnd.Below(4);
    for (uint32_t i = 0; i < n; ++i) {
        StructDef s;
        s.name = "s" + std::to_string(i);
        structs.push_back(s);
    }
    for (auto& s : structs) {
        const uint32_t nf = rnd.Below(4);
        for (uint32_t k = 0; k < nf; ++k) {
            StructField f;
            static const char* const names[] = {"a", "b", "hp", "name", "pos", "a"};
            f.name = names[rnd.Below(6)];
            f.type = RandomType(structs);
            f.def = rnd.Below(2) ? VsDefaultFor(f.type, {}) : RandomValue(0, 2);
            s.fields.push_back(f);
        }
    }
    return structs;
}

// A value that fits `t` more often than a random one: its default, maybe changed a little, or a converted one.
VsValue ValueFor(const VarType& t, const std::vector<StructDef>& structs) {
    switch (rnd.Below(4)) {
    case 0: return AnyValue();
    case 1: {
        VsValue v = VsDefaultFor(t, structs);
        if (v.IsArray()) {
            const uint32_t n = rnd.Below(4);
            for (uint32_t i = 0; i < n; ++i) v.AsArray()->push_back(RandomValue(1, 2));
        } else if (v.IsMap()) {
            const uint32_t n = rnd.Below(3);
            for (uint32_t i = 0; i < n; ++i) {
                std::string k = RandomKey();
                (*v.AsMap())[k] = RandomValue(1, 2);
            }
            if (rnd.Below(2) && !v.AsMap()->empty()) v.AsMap()->erase(v.AsMap()->begin());
        }
        return v;
    }
    case 2: {
        std::string t2 = RandomText(12);
        return VsValue(t2);
    }
    default: {
        VsValue v = VsValue::MakeArray();
        const uint32_t n = rnd.Below(4);
        for (uint32_t i = 0; i < n; ++i) v.AsArray()->push_back(RandomValue(1, 2));
        return v;
    }
    }
}

// Literal texts: written from random values, damaged, numbers in every form, limits.
std::string RandomLiteral() {
    switch (rnd.Below(10)) {
    case 0: case 1: case 2: {
        const int d = int(rnd.Below(20)) - 2;
        return VsToLiteral(AnyValue(), d);
    }
    case 3: case 4: {
        std::string t = VsToLiteral(AnyValue(), 0);
        return DamagedText(rnd, t, kTextChars, uint32_t(sizeof(kTextChars) - 1), true);
    }
    case 5: return RandomText(rnd.Below(4) == 0 ? 80 : 12);
    case 6: {   // nesting near the limit
        const uint32_t n = 14 + rnd.Below(5);
        std::string s;
        for (uint32_t i = 0; i < n; ++i) s += rnd.Below(2) ? "[" : "{k:";
        s += "1";
        for (uint32_t i = n; i-- > 0;) s += s[0] == '[' ? "]" : "}";
        return rnd.Below(3) == 0 ? DamagedText(rnd, s, "[]{}:,", 6, false) : s;
    }
    case 7: {   // colours
        std::string s = "#";
        const uint32_t n = 4 + rnd.Below(7);
        for (uint32_t i = 0; i < n; ++i) s.push_back("0123456789abcdefABCDEFg"[rnd.Below(23)]);
        if (rnd.Below(2)) s = "[" + s + ", " + s + "]";
        return s;
    }
    case 8: {   // vectors and numbers
        static const char* const nums[] = {"1", "-2.5", "+3", ".5", "5.", "1e5", "1e+38", "3.5e38", "1e400", "-1e-50",
                                           "0x1A", "0x1p-130", "-0x.8p2", "nan", "inf", "-inf", "1e", "0x", "+", "-",
                                           ".", "1.5e-45", "7e-46", "0x1.fffffep127", "0x1.ffffffp127", "00012"};
        std::string s;
        if (rnd.Below(2)) {
            s = "(";
            for (int k = 0; k < 3; ++k) {
                if (k) s += rnd.Below(10) == 0 ? " " : ", ";
                s += nums[rnd.Below(uint32_t(sizeof(nums) / sizeof(nums[0])))];
            }
            s += rnd.Below(10) == 0 ? "" : ")";
        } else {
            s = nums[rnd.Below(uint32_t(sizeof(nums) / sizeof(nums[0])))];
        }
        return s;
    }
    default: {   // words, objects, strings with escapes
        static const char* const bits[] = {"true", "false", "truex", "false1", "tru", "@Player", "@", "@a b", "\"a\\\"b\"",
                                           "\"tab\\tnl\\n\"", "\"open", "\"\\", "{\"k k\": 1}", "{a: 1, a: 2}",
                                           "{: 1}", "{a 1}", "[1 2]", "[1,]", "[,]", "  [ ]  ", "{ }", "x"};
        return bits[rnd.Below(uint32_t(sizeof(bits) / sizeof(bits[0])))];
    }
    }
}

std::string ExpectedRead(const VsValue& v, int literalDepth, int maxItems, int copyDepth) {
    std::string o;
    F32(o, v.AsFloat());
    o.push_back(v.AsBool() ? 1 : 0);
    const okay::Vec3 p = v.AsVec3();
    F32(o, p.x);
    F32(o, p.y);
    F32(o, p.z);
    const VsColor c = v.AsColor();
    F32(o, c.r);
    F32(o, c.g);
    F32(o, c.b);
    F32(o, c.a);
    Piece(o, VsKindName(v));
    Piece(o, v.AsString());
    Piece(o, VsToLiteral(v, literalDepth));
    Piece(o, VsDescribe(v, maxItems));
    Encode(o, VsDeepCopy(v, copyDepth));
    return o;
}

std::string ExpectedLiteral(const std::string& text) {
    VsValue v;
    std::string err;
    if (!VsParseLiteral(text, v, &err)) return "E" + err;
    return "D" + Enc(v);
}

std::string ExpectedCoerce(const VarType& t, VsValue v, const std::vector<StructDef>& structs) {
    std::string err;
    const bool ok = VsCoerce(t, v, structs, &err);
    std::string o(1, ok ? 'T' : 'F');
    Piece(o, err);
    Encode(o, v);
    return o;
}

std::string ExpectedTyped(const VarType& t, const std::string& text, const std::vector<StructDef>& structs) {
    VsValue v("unchanged");
    std::string err;
    if (VsParseTyped(t, text, structs, v, &err)) return "T" + Enc(v);
    std::string o = "F";
    Piece(o, err);
    return o;
}

} // namespace

int main() {
    // Values: every conversion, the literal, the description and the deep copy.
    int bad = 0;
    const int nValues = 40000;
    int deep = 0;
    for (int i = 0; i < nValues; ++i) {
        VsValue v = AnyValue();
        const int literalDepth = rnd.Below(4) == 0 ? int(rnd.Below(20)) - 2 : 0;
        const int maxItems = rnd.Below(4) == 0 ? int(rnd.Below(9)) - 1 : 6;
        const int copyDepth = rnd.Below(4) == 0 ? int(rnd.Below(70)) - 2 : 0;
        const std::string in = Enc(v);
        const std::string want = ExpectedRead(v, literalDepth, maxItems, copyDepth);
        std::string got = Out([&](uint8_t* o, uint64_t r) {
            return okay_vs_value_read(P(in), in.size(), literalDepth, maxItems, copyDepth, o, r);
        });
        // A vector's length from NaN components is a NaN; which operand's NaN an addition keeps is not the source's
        // choice (x86 keeps the first, and the compiler may swap the operands of +), so any NaN matches any NaN there.
        if (got.size() >= 4 && want.size() >= 4) {
            float a = 0.0f;
            float b = 0.0f;
            std::memcpy(&a, want.data(), 4);
            std::memcpy(&b, got.data(), 4);
            if (a != a && b != b) got.replace(0, 4, want, 0, 4);
        }
        if (in.size() > 400) ++deep;
        bad += !Same(got == want, "value_read", VsToLiteral(v));
    }
    std::printf("values: %d (%d large or deep)\n", nValues, deep);
    ReportCount("conversions, literal, describe, deep copy", nValues, bad);

    // Literal texts read.
    bad = 0;
    int parsed = 0;
    const int nLiterals = 60000;
    for (int i = 0; i < nLiterals; ++i) {
        const std::string text = RandomLiteral();
        const std::string want = ExpectedLiteral(text);
        const std::string got = Out([&](uint8_t* o, uint64_t r) { return okay_vs_parse_literal(P(text), text.size(), o, r); });
        if (!want.empty() && want[0] == 'D') ++parsed;
        bad += !Same(got == want, "parse_literal", text);
    }
    // the limits: 100,001 items, a text past 1 MB, a long text, nesting 16 and 17
    std::vector<std::string> limits;
    {
        std::string s = "[";
        for (int k = 0; k < 100001; ++k) s += k ? ",0" : "0";
        limits.push_back(s + "]");
        limits.push_back(std::string(1048577, ' '));
        limits.push_back("\"" + std::string(1048000, 'x') + "\"");
        limits.push_back(std::string(16, '[') + std::string(16, ']'));
        limits.push_back(std::string(17, '[') + std::string(17, ']'));
        limits.push_back(std::string(18, '[') + std::string(18, ']'));
    }
    for (const auto& text : limits) {
        const std::string want = ExpectedLiteral(text);
        const std::string got = Out([&](uint8_t* o, uint64_t r) { return okay_vs_parse_literal(P(text), text.size(), o, r); });
        if (!want.empty() && want[0] == 'D') ++parsed;
        bad += !Same(got == want, "parse_literal (limits)", text);
    }
    std::printf("literal texts: %d (read: %d)\n", nLiterals + int(limits.size()), parsed);
    ReportCount("literal texts", nLiterals + int(limits.size()), bad);

    // Numbers as text, and texts as finite numbers.
    bad = 0;
    const int nNumbers = 200000;
    for (int i = 0; i < nNumbers; ++i) {
        const float f = OddFloat();
        const std::string got = Out([&](uint8_t* o, uint64_t r) { return okay_vs_format_number(f, o, r); });
        bad += !Same(got == VsValue::FormatNumber(f), "format_number", VsValue::FormatNumber(f));
    }
    ReportCount("numbers written", nNumbers, bad);
    bad = 0;
    int finite = 0;
    const int nFinite = 100000;
    for (int i = 0; i < nFinite; ++i) {
        std::string text;
        switch (rnd.Below(5)) {
        case 0: text = VsValue::FormatNumber(OddFloat()); break;
        case 1: {
            char buf[64];
            const float f = OddFloat();
            const int prec = int(rnd.Below(12));
            std::snprintf(buf, sizeof buf, rnd.Below(2) ? "%.*e" : "%.*a", prec, double(f));
            text = buf;
            break;
        }
        case 2: {
            char buf[64];
            const uint32_t bits = uint32_t(rnd.Next());
            float f;
            std::memcpy(&f, &bits, 4);
            std::snprintf(buf, sizeof buf, "%.12a", double(f) * (1.0 + double(rnd.Below(1000)) * 1e-12));
            text = buf;
            break;
        }
        case 3: {   // long hexadecimal numbers: more digits than a float (or a double) keeps, near the float's ends
            text = rnd.Below(2) ? "0x" : "-0X";
            const uint32_t digits = 1 + rnd.Below(26);
            for (uint32_t k = 0; k < digits; ++k) text.push_back("0123456789abcdefABCDEF"[rnd.Below(22)]);
            if (rnd.Below(3) == 0) text.insert(2 + rnd.Below(digits), ".");
            const int e = int(rnd.Below(300)) - 250;
            text += "p" + std::to_string(e);
            break;
        }
        default: text = RandomText(10); break;
        }
        if (rnd.Below(5) == 0) text = DamagedText(rnd, text, " \t-+.eEpPx0x", 12, false);
        float want = -7.0f;
        float got = -7.0f;
        const bool a = VsParseFinite(text, want);
        const bool b = okay_vs_parse_finite(P(text), text.size(), &got);
        if (a) ++finite;
        bad += !Same(a == b && Bits(want) == Bits(got), "parse_finite", text);
    }
    std::printf("finite number texts: %d (numbers: %d)\n", nFinite, finite);
    ReportCount("texts read as numbers", nFinite, bad);

    // The total order.
    bad = 0;
    const int nCompare = 60000;
    for (int i = 0; i < nCompare; ++i) {
        VsValue a = AnyValue();
        VsValue b = rnd.Below(5) == 0 ? VsDeepCopy(a) : AnyValue();
        if (rnd.Below(3) == 0 && a.IsNumber() && b.IsNumber()) b = VsValue(OddFloat());
        const std::string ea = Enc(a);
        const std::string eb = Enc(b);
        const int want = VsCompare(a, b);
        const int got = okay_vs_compare(P(ea), ea.size(), P(eb), eb.size());
        bad += !Same(want == got, "compare", VsToLiteral(a) + " <> " + VsToLiteral(b));
    }
    ReportCount("compares", nCompare, bad);

    // Fitting values to types, typed literals, defaults.
    bad = 0;
    int fitted = 0;
    const int nCoerce = 40000;
    for (int i = 0; i < nCoerce; ++i) {
        const std::vector<StructDef> structs = RandomStructs();
        const VarType t = RandomType(structs);
        const VsValue v = VsDeepCopy(ValueFor(t, structs));   // (lists past 64 levels end there, on both sides)
        std::string et;
        EncodeType(et, t);
        const std::string ev = Enc(v);
        const std::string es = EncodeStructs(structs);
        const std::string want = ExpectedCoerce(t, VsDeepCopy(v), structs);
        const std::string got = Out([&](uint8_t* o, uint64_t r) {
            return okay_vs_coerce(P(et), et.size(), P(ev), ev.size(), P(es), es.size(), o, r);
        });
        if (want[0] == 'T') ++fitted;
        bad += !Same(got == want, "coerce", VarTypeText(t) + " <- " + VsToLiteral(v));
    }
    // A struct whose field is the struct itself, filled 20 to 45 levels deep (fitting stops past 32).
    for (int i = 0; i < 400; ++i) {
        std::vector<StructDef> structs(1);
        structs[0].name = "Node";
        StructField f;
        f.name = "next";
        f.type.base = PinType::Map;
        f.type.structName = "Node";
        f.def = VsValue::MakeMap();
        structs[0].fields.push_back(f);
        StructField g;
        g.name = "hp";
        g.type.base = PinType::Number;
        g.def = VsValue(5.0f);
        structs[0].fields.push_back(g);
        VsValue v = VsValue::MakeMap();
        const int levels = 20 + int(rnd.Below(26));
        for (int k = 0; k < levels; ++k) {
            VsValue up = VsValue::MakeMap();
            (*up.AsMap())["next"] = v;
            if (rnd.Below(3) == 0) (*up.AsMap())["hp"] = VsValue(rnd.Below(2) ? "7" : "x");
            v = up;
        }
        VarType t;
        t.base = PinType::Map;
        t.structName = "Node";
        std::string et;
        EncodeType(et, t);
        const std::string ev = Enc(v);
        const std::string es = EncodeStructs(structs);
        const std::string want = ExpectedCoerce(t, VsDeepCopy(v), structs);
        const std::string got = Out([&](uint8_t* o, uint64_t r) {
            return okay_vs_coerce(P(et), et.size(), P(ev), ev.size(), P(es), es.size(), o, r);
        });
        if (want[0] == 'T') ++fitted;
        bad += !Same(got == want, "coerce (nested struct)", std::to_string(levels));
    }
    std::printf("values fitted to types: %d (fit: %d)\n", nCoerce + 400, fitted);
    ReportCount("coerce", nCoerce + 400, bad);

    bad = 0;
    fitted = 0;
    const int nTyped = 40000;
    for (int i = 0; i < nTyped; ++i) {
        const std::vector<StructDef> structs = RandomStructs();
        const VarType t = RandomType(structs);
        const std::string text = rnd.Below(2) ? VsToLiteral(ValueFor(t, structs)) : RandomLiteral();
        std::string et;
        EncodeType(et, t);
        const std::string es = EncodeStructs(structs);
        const std::string want = ExpectedTyped(t, text, structs);
        const std::string got = Out([&](uint8_t* o, uint64_t r) {
            return okay_vs_parse_typed(P(et), et.size(), P(text), text.size(), P(es), es.size(), o, r);
        });
        if (want[0] == 'T') ++fitted;
        bad += !Same(got == want, "parse_typed", VarTypeText(t) + " <- " + text);
    }
    std::printf("typed literals: %d (read: %d)\n", nTyped, fitted);
    ReportCount("parse typed", nTyped, bad);

    bad = 0;
    const int nDefaults = 20000;
    for (int i = 0; i < nDefaults; ++i) {
        const std::vector<StructDef> structs = RandomStructs();
        const VarType t = RandomType(structs);
        std::string et;
        EncodeType(et, t);
        const std::string es = EncodeStructs(structs);
        const std::string want = Enc(VsDefaultFor(t, structs));
        const std::string got = Out([&](uint8_t* o, uint64_t r) { return okay_vs_default_for(P(et), et.size(), P(es), es.size(), o, r); });
        bad += !Same(got == want, "default_for", VarTypeText(t));
    }
    ReportCount("defaults", nDefaults, bad);

    if (TimingWanted()) {
        std::vector<std::string> texts;
        for (int i = 0; i < 2000; ++i) texts.push_back(VsToLiteral(RandomValue(0, 3)));
        std::string sink(1 << 16, '\0');
        double units = double(texts.size());
        const double cpp = BestSeconds([&] {
            for (const auto& t : texts) sink[0] ^= char(ExpectedLiteral(t).size());
        });
        const double okay = BestSeconds([&] {
            for (const auto& t : texts) {
                // both read the text and write the value in the binary form
                uint64_t n = okay_vs_parse_literal(P(t), t.size(), reinterpret_cast<uint8_t*>(&sink[0]), sink.size());
                sink[1] ^= char(n);
            }
        });
        TimingLine("parse literal", cpp, okay, units, "text");
        std::vector<std::string> encoded;
        std::vector<VsValue> values;
        for (int i = 0; i < 2000; ++i) { values.push_back(RandomValue(0, 3)); encoded.push_back(Enc(values.back())); }
        const double cpp2 = BestSeconds([&] {
            for (const auto& v : values) sink[2] ^= char(ExpectedRead(v, 0, 6, 0).size());
        });
        const double okay2 = BestSeconds([&] {
            for (const auto& e : encoded)
                sink[3] ^= char(okay_vs_value_read(P(e), e.size(), 0, 6, 0, reinterpret_cast<uint8_t*>(&sink[0]), sink.size()));
        });
        TimingLine("value read", cpp2, okay2, units, "value");
    }
    std::printf("%s\n", DifferTotal() == 0 ? "identical" : "DIFFERENT");
    return DifferTotal() == 0 ? 0 : 1;
}
