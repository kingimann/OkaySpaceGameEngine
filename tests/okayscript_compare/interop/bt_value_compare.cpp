// Behavior-tree values and the blackboard (engine/src/AI/BtValue.cpp: okay::BtValue's AsNumber, AsBool, AsString,
// AsVector, IsSet, ==, ToText, FromText, Infer, Converted, TypeName and TypeFromName; okay::Blackboard's Set, Declare,
// Remove, Clear, the getters and the version) against their OkayScript port (okayscript/engine/ai/bt_value.okay,
// compiled with `okayscript build --emit obj` and linked here through bt_value_c.okay). Both sides get the same live
// objects (ids with names, some with a position; this file's BtLiveObjectName and BtLiveObjectPosition answer for the
// C++, a World handle for the port) and the same values: numbers (whole, fractional, huge, tiny, -0, NaN, infinities),
// bools, texts made of numbers in every form strtof and the stream read (signs, points, exponents, hexadecimal, inf,
// nan, white space of every kind around them, a 0 byte inside, bytes of any value), vectors and object references
// (live, dead and named). Every result must be the same: numbers by their bits, texts byte for byte, and after every
// blackboard step the same entries, version and getter answers. Our own code.
#include "c_abi.hpp"

#include "../../../engine/src/AI/BtValue.cpp"   // BtValue and Blackboard without the scene

#include "compare_util.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

using okay::Blackboard;
using okay::BtValue;
using okay::Vec3;

struct CValue {
    int32_t type;
    float number;
    int32_t boolean;
    float x, y, z;
    uint64_t objectId;
    const char* text;
    uint64_t textLen;
};
struct COut {
    int32_t type;
    float number;
    int32_t boolean;
    float x, y, z;
    uint64_t objectId;
    uint64_t textLen;
};
static_assert(sizeof(CValue) == 48 && sizeof(COut) == 40, "bt_value_c.okay's CValue and COut have these layouts");

extern "C" {
OKAY_C uint64_t okay_bt_world_create(const uint64_t* ids, uint64_t n1, const char* names, uint64_t namesLen,
                                     const uint64_t* nameEnds, uint64_t n2, const Vec3* positions, uint64_t n3,
                                     const int32_t* hasTransform, uint64_t n4);
OKAY_C void okay_bt_world_destroy(uint64_t w);
OKAY_C float okay_bt_as_number(const CValue* v);
OKAY_C bool okay_bt_as_bool(const CValue* v);
OKAY_C bool okay_bt_is_set(const CValue* v);
OKAY_C uint64_t okay_bt_as_string(uint64_t w, const CValue* v, char* out, uint64_t room);
OKAY_C void okay_bt_as_vector(uint64_t w, const CValue* v, Vec3* out);
OKAY_C bool okay_bt_equals(uint64_t w, const CValue* a, const CValue* b);
OKAY_C uint64_t okay_bt_to_text(uint64_t w, const CValue* v, char* out, uint64_t room);
OKAY_C void okay_bt_from_text(int32_t type, const char* s, uint64_t n, COut* out, char* text, uint64_t room);
OKAY_C void okay_bt_infer(const char* s, uint64_t n, COut* out, char* text, uint64_t room);
OKAY_C void okay_bt_converted(uint64_t w, const CValue* self, const CValue* v, COut* out, char* text, uint64_t room);
OKAY_C uint64_t okay_bt_type_name(int32_t t, char* out, uint64_t room);
OKAY_C bool okay_bt_type_from_name(const char* s, uint64_t n, int32_t* out);
OKAY_C uint64_t okay_bt_board_create();
OKAY_C void okay_bt_board_destroy(uint64_t b);
OKAY_C void okay_bt_board_set(uint64_t b, uint64_t w, const char* name, uint64_t n, const CValue* v);
OKAY_C void okay_bt_board_declare(uint64_t b, const char* name, uint64_t n, const CValue* v);
OKAY_C void okay_bt_board_remove(uint64_t b, const char* name, uint64_t n);
OKAY_C void okay_bt_board_clear(uint64_t b);
OKAY_C uint64_t okay_bt_board_count(uint64_t b);
OKAY_C uint32_t okay_bt_board_version(uint64_t b);
OKAY_C uint64_t okay_bt_board_entry(uint64_t b, uint64_t i, char* name, uint64_t nameRoom, COut* out, char* text,
                                    uint64_t room);
OKAY_C float okay_bt_board_get_number(uint64_t b, const char* name, uint64_t n, float fallback);
OKAY_C bool okay_bt_board_get_bool(uint64_t b, const char* name, uint64_t n, bool fallback);
OKAY_C uint64_t okay_bt_board_get_string(uint64_t b, uint64_t w, const char* name, uint64_t n, const char* fallback,
                                         uint64_t fn, char* out, uint64_t room);
OKAY_C void okay_bt_board_get_vector(uint64_t b, uint64_t w, const char* name, uint64_t n, Vec3 fallback, Vec3* out);
}

namespace {

InputRandom rnd(0x510E527FADE682D1ULL);
float Range(float lo, float hi) { return RandomRange(rnd, lo, hi); }

// The live objects both sides see.
struct Live {
    uint64_t id;
    std::string name;
    bool hasTransform;
    Vec3 position;
};
std::vector<Live> g_live;

}  // namespace

namespace okay {
bool BtLiveObjectName(std::uint64_t id, std::string& name) {
    for (const Live& l : g_live)
        if (id != 0 && l.id == id) { name = l.name; return true; }
    return false;
}
bool BtLiveObjectPosition(std::uint64_t id, Vec3& position) {
    for (const Live& l : g_live)
        if (id != 0 && l.id == id) {
            if (!l.hasTransform) return false;
            position = l.position;
            return true;
        }
    return false;
}
}  // namespace okay

namespace {

uint64_t g_world = 0;

float OddFloat() {
    switch (rnd.Below(24)) {
    case 0: return std::numeric_limits<float>::quiet_NaN();
    case 1: return -std::numeric_limits<float>::quiet_NaN();
    case 2: return std::numeric_limits<float>::infinity();
    case 3: return -std::numeric_limits<float>::infinity();
    case 4: return 0.0f;
    case 5: return -0.0f;
    case 6: return float(int(rnd.Below(2000)) - 1000);
    case 7: return Range(-1, 1) * 1e19f;
    case 8: return Range(-1, 1) * 1e-6f;
    case 9: return Range(-1, 1) * 3e38f;
    case 10: return 9.0e18f * (rnd.Below(2) ? 1.0f : -1.0f);
    case 11: return float(int(rnd.Below(200)) - 100) + 0.5f;
    default: return Range(-100, 100);
    }
}

// Number texts in the forms strtof and a stream read, and some they refuse.
std::string NumberText() {
    static const char* const kOdd[] = {"1e", "1e+", "-", "+", ".", "-.5", "+.5e-3", "0x1p3", "0X1.8P-2", "-0x.8p1",
                                       "0x", "0x1.fffffffffffffffffp0", "0x1.000001000000000001p0", "0x1p-149",
                                       "0x1p-150", "0x1.8p-149", "0x1p128", "nan", "NaN", "-nan", "nan(abc_1)", "nan(",
                                       "inf", "-Infinity", "infin", "1e99", "-1e99", "1e-50", "1e-45", "3.4028236e38",
                                       "99999999999", "007", "1.5.3", "3e4.5", "1E5", "12abc", "0", "-0", "00.5e0001",
                                       "1.", ".5", "5.e3", "16777217", "0.1000000000000000055511151231257827"};
    char b[64];
    switch (rnd.Below(6)) {
    case 0: return kOdd[rnd.Below(sizeof kOdd / sizeof kOdd[0])];
    case 1: std::snprintf(b, sizeof b, "%d", int(rnd.Below(400)) - 200); return b;
    case 2: std::snprintf(b, sizeof b, "%.4f", double(Range(-60, 60))); return b;
    case 3: {   // finite only: C runtimes write a NaN's sign differently, and the texts must be the same everywhere
        const float f = OddFloat();
        std::snprintf(b, sizeof b, "%.9g", std::isfinite(f) ? double(f) : 0.25);
        return b;
    }
    case 4: std::snprintf(b, sizeof b, "%.3e", double(Range(-1e6f, 1e6f))); return b;
    default: std::snprintf(b, sizeof b, "%.12g", double(Range(-5, 5))); return b;
    }
}
std::string Space() {
    static const char* const kSpace[] = {"", " ", " ", "  ", "\t", "\n", "\r", "\v", "\f", " \t\n"};
    return kSpace[rnd.Below(sizeof kSpace / sizeof kSpace[0])];
}
// A text a blackboard key or a node parameter might hold.
std::string ValueText() {
    static const char* const kWords[] = {"true", "TRUE", "False", "false", "0", "1", "yes", "On", "off", "no", "",
                                         "Player", "enemy 2", "number", "vec3", "abc"};
    std::string t;
    switch (rnd.Below(7)) {
    case 0: t = kWords[rnd.Below(sizeof kWords / sizeof kWords[0])]; break;
    case 1: case 2: t = NumberText(); break;
    case 3: {   // a vector in one of its spellings
        const char* seps[] = {" ", ", ", ",", "  ", "\t"};
        const bool paren = rnd.Below(3) == 0;
        const int n = rnd.Below(6) == 0 ? int(rnd.Below(5)) : 3;
        if (paren) t += "(";
        for (int k = 0; k < n; ++k) {
            if (k) t += seps[rnd.Below(5)];
            t += NumberText();
        }
        if (paren) t += ")";
        break;
    }
    case 4: t = g_live.empty() ? "x" : g_live[rnd.Below(uint32_t(g_live.size()))].name; break;
    case 5: {   // bytes of any value
        const uint32_t n = rnd.Below(12);
        for (uint32_t k = 0; k < n; ++k) t += char(rnd.Next() >> 56);
        break;
    }
    default: t = NumberText() + std::string(1, '\0') + "junk"; break;
    }
    if (rnd.Below(3) == 0) {   // one draw per statement: the order of two in one expression is not fixed
        const std::string before = Space();
        t = before + t + Space();
    }
    if (rnd.Below(20) == 0) t = DamagedText(rnd, t, "0123456789 .-+eExnai", 20, true);
    return t;
}

BtValue RandomValue() {
    switch (rnd.Below(5)) {
    case 0: return BtValue::Number(OddFloat());
    case 1: return BtValue::Bool(rnd.Below(2) == 0);
    case 2: return BtValue::String(ValueText());
    case 3: return BtValue::Vector(Vec3{OddFloat(), OddFloat(), OddFloat()});
    default: {
        const uint32_t k = rnd.Below(4);
        uint64_t id = 0;
        std::string name;
        if (k == 0 && !g_live.empty()) id = g_live[rnd.Below(uint32_t(g_live.size()))].id;   // live
        if (k == 1) id = 900000 + rnd.Below(50);                                               // dead
        if (rnd.Below(2) == 0) name = rnd.Below(3) == 0 ? ValueText() : (g_live.empty() ? "" : g_live[0].name);
        return BtValue::Object(name, id);
    }
    }
}

CValue In(const BtValue& v) {
    CValue c;
    c.type = int32_t(v.type);
    c.number = v.number;
    c.boolean = v.boolean ? 1 : 0;
    c.x = v.vector.x;
    c.y = v.vector.y;
    c.z = v.vector.z;
    c.objectId = v.objectId;
    c.text = v.text.data();
    c.textLen = v.text.size();
    return c;
}

// The result of a call that gives a value: COut and its text.
template <class Run>
BtValue OkayValue(Run run) {
    COut o{};
    std::string text(256, '\0');
    run(&o, &text[0], uint64_t(text.size()));
    if (o.textLen > text.size()) {
        text.assign(size_t(o.textLen), '\0');
        run(&o, &text[0], uint64_t(text.size()));
    }
    text.resize(size_t(o.textLen));
    BtValue v;
    v.type = BtValue::Type(o.type);
    v.number = o.number;
    v.boolean = o.boolean != 0;
    v.vector = Vec3{o.x, o.y, o.z};
    v.objectId = o.objectId;
    v.text = text;
    return v;
}
template <class Run>
std::string OkayText(Run run) {
    std::string t(64, '\0');
    uint64_t n = run(&t[0], uint64_t(t.size()));
    if (n > t.size()) {
        t.assign(size_t(n), '\0');
        n = run(&t[0], uint64_t(t.size()));
    }
    t.resize(size_t(n));
    return t;
}

// A number by its bits, or both a NaN: a vector's length with NaNs of both signs in it is a NaN of either sign, as the
// instruction that adds them keeps one operand's NaN and which operand comes first is the compiler's choice (IEEE 754
// does not say which NaN a sum keeps), so the sign of that NaN is not the source's to decide.
bool SameNumber(float a, float b) { return Bits(a) == Bits(b) || (a != a && b != b); }

bool SameValue(const BtValue& a, const BtValue& b) {
    return a.type == b.type && SameNumber(a.number, b.number) && a.boolean == b.boolean && a.text == b.text &&
           Bits(a.vector.x) == Bits(b.vector.x) && Bits(a.vector.y) == Bits(b.vector.y) &&
           Bits(a.vector.z) == Bits(b.vector.z) && a.objectId == b.objectId;
}
// (A number value whose NaN came from a vector's length is read back as a vector of that NaN: see SameNumber.)
bool SameV(const Vec3& a, const Vec3& b) { return SameNumber(a.x, b.x) && SameNumber(a.y, b.y) && SameNumber(a.z, b.z); }
std::string Shown(const std::string& s) {
    std::string o;
    for (unsigned char c : s) {
        if (c >= 32 && c < 127) o += char(c);
        else { char b[8]; std::snprintf(b, sizeof b, "\\x%02x", c); o += b; }
    }
    return o;
}
void ShowValue(const char* who, const BtValue& v) {
    std::printf("    %s type %d number %.9g (%08x) bool %d text '%s' vector %.9g %.9g %.9g id %llu\n", who, int(v.type), v.number,
                Bits(v.number), v.boolean, Shown(v.text).c_str(), v.vector.x, v.vector.y, v.vector.z,
                (unsigned long long)v.objectId);
}

int shownDiffs = 0;
bool Check(bool same, const char* what, int i) {
    if (!same && shownDiffs++ < 12) std::printf("  %s #%d differs\n", what, i);
    return same;
}

}  // namespace

int main() {
    // The live objects: ids, names (some empty, some with spaces or any bytes), some without a position.
    for (int i = 0; i < 30; ++i) {
        Live l;
        l.id = 1000 + uint64_t(i) * 7;
        l.name = i % 5 == 0 ? ValueText() : "Npc" + std::to_string(i);
        l.hasTransform = rnd.Below(4) != 0;
        l.position = Vec3{Range(-50, 50), Range(-5, 5), Range(-50, 50)};
        g_live.push_back(l);
    }
    {
        std::vector<uint64_t> ids, ends;
        std::vector<Vec3> pos;
        std::vector<int32_t> has;
        std::string names;
        for (const Live& l : g_live) {
            ids.push_back(l.id);
            names += l.name;
            ends.push_back(names.size());
            pos.push_back(l.position);
            has.push_back(l.hasTransform ? 1 : 0);
        }
        g_world = okay_bt_world_create(ids.data(), ids.size(), names.data(), names.size(), ends.data(), ends.size(),
                                       pos.data(), pos.size(), has.data(), has.size());
    }

    // Each value read every way.
    const int kValues = 60000;
    int bad = 0, numbersFromText = 0;
    std::vector<BtValue> values;
    for (int i = 0; i < kValues; ++i) {
        const BtValue v = RandomValue();
        values.push_back(v);
        const CValue c = In(v);
        bool same = Check(SameNumber(v.AsNumber(), okay_bt_as_number(&c)), "AsNumber", i);
        same = Check(v.AsBool() == okay_bt_as_bool(&c), "AsBool", i) && same;
        same = Check(v.IsSet() == okay_bt_is_set(&c), "IsSet", i) && same;
        const std::string s1 = v.AsString(), s2 = OkayText([&](char* o, uint64_t r) { return okay_bt_as_string(g_world, &c, o, r); });
        same = Check(s1 == s2, "AsString", i) && same;
        Vec3 w{-7, -7, -7};
        okay_bt_as_vector(g_world, &c, &w);
        same = Check(SameV(v.AsVector(), w), "AsVector", i) && same;
        const std::string t1 = v.ToText(), t2 = OkayText([&](char* o, uint64_t r) { return okay_bt_to_text(g_world, &c, o, r); });
        same = Check(t1 == t2, "ToText", i) && same;
        if (!same) {
            ++bad;
            if (bad <= 6) {
                ShowValue("value", v);
                std::printf("    AsString C++ '%s' OkayScript '%s'; AsNumber C++ %08x OkayScript %08x\n", Shown(s1).c_str(),
                            Shown(s2).c_str(), Bits(v.AsNumber()), Bits(okay_bt_as_number(&c)));
            }
        }
        if (v.type == BtValue::Type::String) {
            float f = 0;
            numbersFromText += okay::btdetail::ParseNumber(v.text, f) ? 1 : 0;
        }
    }
    ReportCount("values read as number, bool, text, vector, set, file text", kValues, bad);
    std::printf("texts that are a number: %d\n", numbersFromText);

    // Two values compared, and one converted to the other's type (Converted, as Blackboard::Set does).
    bad = 0;
    const int kPairs = 60000;
    for (int i = 0; i < kPairs; ++i) {
        const BtValue& a = values[rnd.Below(uint32_t(values.size()))];
        BtValue b = rnd.Below(5) == 0 ? a : values[rnd.Below(uint32_t(values.size()))];
        if (rnd.Below(5) == 0) b = BtValue::FromText(a.type, b.AsString());
        const CValue ca = In(a), cb = In(b);
        bool same = Check((a == b) == okay_bt_equals(g_world, &ca, &cb), "==", i);
        const BtValue c1 = a.Converted(b);
        const BtValue c2 = OkayValue([&](COut* o, char* t, uint64_t r) { okay_bt_converted(g_world, &ca, &cb, o, t, r); });
        same = Check(SameValue(c1, c2), "Converted", i) && same;
        if (!same && ++bad <= 6) {
            ShowValue("self", a);
            ShowValue("value", b);
            ShowValue("C++", c1);
            ShowValue("OkayScript", c2);
        }
    }
    ReportCount("pairs compared and converted", kPairs, bad);

    // Text read as each type, and inferred.
    bad = 0;
    const int kTexts = 60000;
    int inferred[5] = {};
    for (int i = 0; i < kTexts; ++i) {
        const std::string t = ValueText();
        bool same = true;
        for (int type = 0; type < 5; ++type) {
            const BtValue a = BtValue::FromText(BtValue::Type(type), t);
            const BtValue b = OkayValue([&](COut* o, char* x, uint64_t r) { okay_bt_from_text(type, t.data(), t.size(), o, x, r); });
            if (!SameValue(a, b)) {
                same = false;
                if (shownDiffs++ < 12) {
                    std::printf("  FromText #%d type %d of '%s'\n", i, type, Shown(t).c_str());
                    ShowValue("C++", a);
                    ShowValue("OkayScript", b);
                }
            }
        }
        const BtValue a = BtValue::Infer(t);
        const BtValue b = OkayValue([&](COut* o, char* x, uint64_t r) { okay_bt_infer(t.data(), t.size(), o, x, r); });
        if (!SameValue(a, b)) {
            same = false;
            if (shownDiffs++ < 12) {
                std::printf("  Infer #%d of '%s'\n", i, Shown(t).c_str());
                ShowValue("C++", a);
                ShowValue("OkayScript", b);
            }
        }
        ++inferred[int(a.type) % 5];
        bad += same ? 0 : 1;
    }
    ReportCount("texts read as each type and inferred", kTexts, bad);
    std::printf("inferred: %d numbers, %d bools, %d strings, %d vectors\n", inferred[0], inferred[1], inferred[2],
                inferred[3]);

    // Type names both ways.
    bad = 0;
    static const char* const kNames[] = {"number", "Float", " int ", "bool", "BOOLEAN", "string", "text", "Vector",
                                         "vec3", "position", "object", "GameObject", "", "num", "vec 3", "objects",
                                         "\tstring\n", "texts", "int\x01"};
    int named = 0;
    for (int i = 0; i < 2000; ++i) {
        std::string n = kNames[rnd.Below(sizeof kNames / sizeof kNames[0])];
        if (rnd.Below(4) == 0) n = DamagedText(rnd, n, "aeiou ", 6, false);
        BtValue::Type t1 = BtValue::Type(7);
        int32_t t2 = 7;
        const bool r1 = BtValue::TypeFromName(n, t1), r2 = okay_bt_type_from_name(n.data(), n.size(), &t2);
        named += r1 ? 1 : 0;
        bad += Check(r1 == r2 && int32_t(t1) == t2, "TypeFromName", i) ? 0 : 1;
    }
    for (int t = 0; t < 7; ++t) {
        const std::string a = BtValue::TypeName(BtValue::Type(t));
        const std::string b = OkayText([&](char* o, uint64_t r) { return okay_bt_type_name(t, o, r); });
        bad += Check(a == b, "TypeName", t) ? 0 : 1;
    }
    ReportCount("type names", 2007, bad);
    std::printf("names read as a type: %d of 2000\n", named);

    // Blackboards: random steps (Set, Declare, Remove, Clear) on keys from a small pool (the empty name too); after each
    // step the entries, the version and the getters on every key and a missing one.
    bad = 0;
    int steps = 0;
    static const char* const kKeys[] = {"hp", "target", "home", "alert", "name", "", "speed", "HP"};
    const int nKeys = int(sizeof kKeys / sizeof kKeys[0]);
    for (int board = 0; board < 300; ++board) {
        Blackboard bb;
        const uint64_t h = okay_bt_board_create();
        const int n = 10 + int(rnd.Below(60));
        for (int s = 0; s < n; ++s, ++steps) {
            const std::string key = kKeys[rnd.Below(uint32_t(nKeys))];
            const BtValue v = values[rnd.Below(uint32_t(values.size()))];
            const CValue cv = In(v);
            const uint32_t op = rnd.Below(20);
            if (op < 10) { bb.Set(key, v); okay_bt_board_set(h, g_world, key.data(), key.size(), &cv); }
            else if (op < 16) { bb.Declare(key, v); okay_bt_board_declare(h, key.data(), key.size(), &cv); }
            else if (op < 19) { bb.Remove(key); okay_bt_board_remove(h, key.data(), key.size()); }
            else { bb.Clear(); okay_bt_board_clear(h); }
            bool same = bb.Version() == okay_bt_board_version(h) && bb.Entries().size() == okay_bt_board_count(h);
            for (size_t e = 0; same && e < bb.Entries().size(); ++e) {
                std::string name(64, '\0');
                const BtValue ov = OkayValue([&](COut* o, char* t, uint64_t r) {
                    name.resize(okay_bt_board_entry(h, e, &name[0], 64, o, t, r));
                });
                same = bb.Entries()[e].name == name && SameValue(bb.Entries()[e].value, ov);
            }
            for (int k = 0; same && k <= nKeys; ++k) {
                const std::string key2 = k < nKeys ? kKeys[k] : "missing";
                const float fb = OddFloat();
                same = SameNumber(bb.GetNumber(key2, fb), okay_bt_board_get_number(h, key2.data(), key2.size(), fb)) &&
                       bb.GetBool(key2, k & 1) == okay_bt_board_get_bool(h, key2.data(), key2.size(), k & 1);
                const std::string fs = "fallback";
                const std::string s2 = OkayText([&](char* o, uint64_t r) {
                    return okay_bt_board_get_string(h, g_world, key2.data(), key2.size(), fs.data(), fs.size(), o, r);
                });
                same = same && bb.GetString(key2, fs) == s2;
                const Vec3 fv{1, 2, 3};
                Vec3 v2{-7, -7, -7};
                okay_bt_board_get_vector(h, g_world, key2.data(), key2.size(), fv, &v2);
                same = same && SameV(bb.GetVector(key2, fv), v2);
            }
            if (!same) {
                ++bad;
                if (shownDiffs++ < 12) std::printf("  blackboard %d step %d (op %u on '%s') differs\n", board, s, op, key.c_str());
                break;
            }
        }
        okay_bt_board_destroy(h);
    }
    ReportCount("blackboard steps", steps, bad);

    if (TimingWanted()) {
        volatile size_t sink = 0;
        std::vector<std::string> texts;
        for (int i = 0; i < 20000; ++i) texts.push_back(ValueText());
        const double a = BestSeconds([&] {
            size_t s = 0;
            for (const std::string& t : texts) s += size_t(BtValue::Infer(t).type);
            sink = s;
        });
        const double b = BestSeconds([&] {
            size_t s = 0;
            for (const std::string& t : texts)
                s += size_t(OkayValue([&](COut* o, char* x, uint64_t r) { okay_bt_infer(t.data(), t.size(), o, x, r); }).type);
            sink = s;
        });
        TimingLine("bt value infer", a, b, double(texts.size()), "text");
        const double c = BestSeconds([&] {
            size_t s = 0;
            for (const BtValue& v : values) s += v.AsString().size();
            sink = s;
        });
        const double d = BestSeconds([&] {
            size_t s = 0;
            for (const BtValue& v : values) {
                const CValue cv = In(v);
                s += OkayText([&](char* o, uint64_t r) { return okay_bt_as_string(g_world, &cv, o, r); }).size();
            }
            sink = s;
        });
        TimingLine("bt value as string", c, d, double(values.size()), "value");
        (void)sink;
    }
    okay_bt_world_destroy(g_world);
    std::printf("%s\n", DifferTotal() ? "DIFFERENT" : "identical");
    return DifferTotal() ? 1 : 0;
}
