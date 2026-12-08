// OkayGuard's rule packs and enforcement (engine/include/okay/AntiCheat/RulePack.hpp and Enforcement.hpp) against the
// OkayScript port (okayscript/engine/okayguard/rule_pack.okay and enforcement.okay through rule_pack_c.okay and
// enforcement_c.okay, compiled with `okayscript build --emit obj` and linked here).
// Rule pack texts built from every key with right and wrong values (numbers in many forms, hashes in any case, masks,
// sections, thresholds, signature lines right and wrong, text after them, comments, \r, padding, duplicate and missing
// lines, damaged bytes): both read them to the same pack or the same error and line; the canonical text, read again;
// the pack merged over the built-in rules; Find, Matching and OfKind on it; ForGame. The value checks and number
// readers on their own. Then the enforcement settings (.okayac "enforce.*" lines right and wrong, and their text) and
// random sessions of findings (players, rules of the pack and unknown ones, client and server, times with exact edges,
// developer mode, forgetting players) through both policies, and one long run past the 4,096 tracked players: every
// decision the same, its reasons word for word. The signature is never checked here: that is Ed25519 and stays C++.
// Our own code.
#include "c_abi.hpp"

#include "okay/AntiCheat/Enforcement.hpp"

#include "compare_util.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

extern "C" {
OKAY_C bool okay_guard_rules_parse(const uint8_t* t, uint64_t nt, uint8_t* out, uint64_t room);
OKAY_C bool okay_guard_rules_text(const uint8_t* t, uint64_t nt, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_rules_merged(const uint8_t* t, uint64_t nt, uint8_t* out, uint64_t room);
OKAY_C int64_t okay_guard_rules_find(const uint8_t* t, uint64_t nt, const uint8_t* id, uint64_t nid);
OKAY_C uint64_t okay_guard_rules_matching(const uint8_t* t, uint64_t nt, int32_t kind, const uint8_t* v, uint64_t nv, uint8_t* out,
                                          uint64_t room);
OKAY_C uint64_t okay_guard_rules_of_kind(const uint8_t* t, uint64_t nt, int32_t kind, uint8_t* out, uint64_t room);
OKAY_C bool okay_guard_rules_for_game(const uint8_t* t, uint64_t nt, const uint8_t* g, uint64_t ng);
OKAY_C bool okay_guard_rules_valid_match(int32_t kind, const uint8_t* v, uint64_t nv, uint8_t* out, uint64_t room);
OKAY_C bool okay_guard_rules_parse_number(const uint8_t* t, uint64_t nt, double lo, double hi, double* out);
OKAY_C bool okay_guard_rules_parse_uint(const uint8_t* t, uint64_t nt, uint64_t max, uint64_t* out);
OKAY_C uint64_t okay_guard_rules_names(uint8_t* out, uint64_t room);
OKAY_C int32_t okay_guard_rules_parse_level(const uint8_t* t, uint64_t nt);
OKAY_C int32_t okay_guard_rules_parse_category(const uint8_t* t, uint64_t nt);
OKAY_C int32_t okay_guard_rules_kind_from_name(const uint8_t* t, uint64_t nt);
OKAY_C bool okay_guard_rules_valid_id(const uint8_t* t, uint64_t nt);
OKAY_C bool okay_guard_rules_is_hex(const uint8_t* t, uint64_t nt, uint64_t len);
OKAY_C bool okay_guard_rules_valid_file_name(const uint8_t* t, uint64_t nt);
OKAY_C bool okay_guard_rules_printable(const uint8_t* t, uint64_t nt, uint64_t cap);
OKAY_C uint64_t okay_guard_rules_object_path(const uint8_t* g, uint64_t ng, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_rules_signed_bytes(const uint8_t* b, uint64_t nb, uint8_t* out, uint64_t room);

OKAY_C uint64_t okay_guard_enforce_new();
OKAY_C void okay_guard_enforce_free(uint64_t h);
OKAY_C bool okay_guard_enforce_line(uint64_t h, const uint8_t* k, uint64_t nk, const uint8_t* v, uint64_t nv, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_enforce_text(uint64_t h, uint8_t* out, uint64_t room);
OKAY_C void okay_guard_enforce_covers_everyone(uint64_t h, bool on);
OKAY_C bool okay_guard_enforce_rules(uint64_t h, const uint8_t* t, uint64_t nt);
OKAY_C uint64_t okay_guard_enforce_decide(uint64_t h, const uint8_t* s, uint64_t ns, const uint8_t* r, uint64_t nr, int32_t source,
                                          double t, const uint8_t* e, uint64_t ne, bool serverConfirmed, uint8_t* out, uint64_t room);
OKAY_C void okay_guard_enforce_forget(uint64_t h, const uint8_t* s, uint64_t ns);
OKAY_C uint64_t okay_guard_enforce_subjects(uint64_t h);
}

namespace {

using namespace okayac;

std::string HexBits(double d) {
    uint64_t b;
    std::memcpy(&b, &d, 8);
    char s[20];
    std::snprintf(s, sizeof s, "%016llx", (unsigned long long)b);
    return s;
}

// The pack as rule_pack_c.okay's Dump writes it.
std::string Dump(const RulePack& p) {
    std::string s = "version " + std::to_string(p.version) + "\ngame " + p.game + "\nbody " + std::to_string(p.body.size()) + " " +
                    p.body + "\nkey " + p.keyId + "\nsig " + p.signature + "\n";
    for (const Rule& r : p.rules) {
        s += "rule " + r.id + "|" + std::to_string((int)r.category) + "|" + std::to_string(r.severity) + "|" +
             std::to_string((int)r.action) + (r.devtool ? "|1|" : "|0|") + std::to_string(r.repeat) + "|" + HexBits(r.window) + "|" +
             HexBits(r.cooldown) + "|" + r.desc + (r.builtIn ? "|1\n" : "|0\n");
        for (const Match& m : r.matches) s += " m " + std::to_string((int)m.kind) + " " + m.value + "\n";
    }
    return s;
}

// A text from a C function that answers a bool and fills a buffer (a large one: packs are at most 256 KiB).
template <class F>
std::string OkText(F f, const std::string& t, bool& ok) {
    std::string buf(t.size() * 2 + 300000, '\0');
    ok = f(CBytes(t), t.size(), reinterpret_cast<uint8_t*>(&buf[0]), buf.size());
    buf.resize(std::strlen(buf.c_str()));
    return buf;
}

// ---- inputs

const char* kIds[] = {"srv.fly", "srv.speed_window", "srv.damage_exceeds", "srv.input_regularity", "srv.macro_pattern",
                      "ac.debugger.attached", "ac.memory.code_patched", "ac.file.changed", "ac.inject.exec_private",
                      "ac.process.memory_handle", "inject.speedhack_dll", "my.rule", "x", "rule-2", "a_b.c-d"};
std::string RuleId(InputRandom& r) {
    const uint32_t k = r.Below(20);
    if (k < 15) return kIds[k];
    if (k == 15) return "Bad.Id";
    if (k == 16) return "";
    if (k == 17) return std::string(65, 'a');
    if (k == 18) return std::string(64, 'z');
    return "rule" + std::to_string(r.Below(1000));
}
std::string HexText(InputRandom& r, size_t n, bool upperToo) {
    std::string s;
    for (size_t i = 0; i < n; ++i) {
        const uint32_t d = r.Below(16);
        const bool up = upperToo && r.Below(4) == 0;
        s += (up ? "0123456789ABCDEF" : "0123456789abcdef")[d];
    }
    return s;
}
std::string NumberText(InputRandom& r) {
    static const char* fixed[] = {"300", "1", "0", "604800", "604801", "1e2", "0.5", "1.5e5", "-1", "+3", "1e", ".", "1..2", "",
                                  "123.456789", "86400.25", "6.048e5", "1E1", "00012", "1e-400", "9999999999999999999999999",
                                  "0.000001", "3.14159265358979", "1e+5", "5.", ".5", "-0", "inf", "nan", "0x10", "12 3"};
    const uint32_t k = r.Below(5);
    if (k < 3) return fixed[r.Below(sizeof fixed / sizeof fixed[0])];
    if (k == 3) {
        std::string s = std::to_string(r.Below(700000));
        if (r.Below(2)) s += "." + std::to_string(r.Below(1000000));
        return s;
    }
    std::string s;
    const uint32_t n = 1 + r.Below(10);
    for (uint32_t i = 0; i < n; ++i) s += "0123456789.+-eE"[r.Below(15)];
    return s;
}
std::string MatchValue(InputRandom& r, uint32_t kind, bool good = false) {
    if (good) {   // a value the kind takes
        switch (kind) {
        case 0: case 3: case 4: return HexText(r, 64, true);
        case 1: return PickFrom(r, std::vector<std::string>{"cheat.dll", "Speed.DLL", "inject.so"});
        case 2: return "badcheat.sys";
        case 5: return PickFrom(r, std::vector<std::string>{"0038", "0x1F", "FFFFFFFF"});
        case 6: return ".text";
        case 7: return std::to_string(r.Below(5000));
        case 8: case 9: case 10: return "1";
        default: return "regularityMaxCv 0." + std::to_string(r.Below(1000));
        }
    }
    const uint32_t k = r.Below(6);
    switch (kind) {
    case 0: case 3: case 4: return k == 0 ? HexText(r, 63, true) : HexText(r, 64, k == 1);
    case 1: case 2: {
        static const char* names[] = {"cheat.dll", "Speed.DLL", "a/b.dll", "x:y", ".", "..", "badcheat.sys", "with space.dll", "ok_name"};
        return names[r.Below(9)];
    }
    case 5: {
        static const char* m[] = {"0038", "0x0038", "0X38", "FFFFFFFF", "123456789", "", "0x", "zz", "1f"};
        return m[r.Below(9)];
    }
    case 6: {
        static const char* m[] = {".text", ".TEXT", ".data1234", "a b", "", ".text\x01", "verylongname"};
        return m[r.Below(7)];
    }
    case 7: return k == 0 ? "16777217" : std::to_string(r.Below(100000));
    case 8: case 9: case 10: return k == 0 ? "0" : (k == 1 ? "true" : "1");
    default: {
        if (k == 0) return "regularityMaxCv";
        if (k == 1) return " 0.03";
        return "regularityMaxCv " + NumberText(r);
    }
    }
}
const char* kKeys[] = {"category", "severity", "action", "devtool", "repeat", "window", "cooldown", "desc", "match", "match",
                       "match", "end", "bogus", "rule", "version", "signature"};
std::string RuleBody(InputRandom& r, bool good) {
    std::string s;
    const uint32_t lines = r.Below(12);
    for (uint32_t i = 0; i < lines; ++i) {
        const uint32_t which = r.Below(good ? 11 : 16);
        const std::string key = kKeys[which];
        std::string v;
        if (key == "category") {
            static const char* c[] = {"injection", "memory", "process", "file", "automation", "driver", "debugger", "gameplay",
                                      "other", "Other", "none"};
            v = c[r.Below(good ? 9 : 11)];
        } else if (key == "severity") {
            v = std::to_string(good ? 1 + r.Below(5) : r.Below(8));
        } else if (key == "action") {
            static const char* a[] = {"log", "warn", "block", "disconnect", "ban", "kick"};
            v = a[r.Below(good ? 5 : 6)];
        } else if (key == "devtool") {
            v = r.Below(2) ? "true" : (good || r.Below(2) ? "false" : "True");
        } else if (key == "repeat") {
            v = good ? std::to_string(1 + r.Below(5)) : std::to_string(r.Below(1100));
        } else if (key == "window" || key == "cooldown") {
            if (good) {
                v = std::to_string(1 + r.Below(1000));
                if (r.Below(3) == 0) v += ".5";
            } else {
                v = NumberText(r);
            }
            if (good && r.Below(5) == 0) v = "123.4567891";
        } else if (key == "desc") {
            v = r.Below(10) == 0 && !good ? std::string(201, 'd') : "a known tool, " + std::to_string(r.Below(100));
        } else if (key == "match") {
            static const char* kinds[] = {"module_sha256", "module_name", "driver_name", "driver_sha256", "holder_sha256", "access_mask",
                                          "code_section", "exec_private_kib", "thread_outside", "tracer", "file_changed", "threshold"};
            const uint32_t kind = r.Below(12);
            v = std::string(good || r.Below(10) ? kinds[kind] : "speed") + " ";
            v += MatchValue(r, kind, good);
            if (!good && r.Below(20) == 0) v = kinds[kind];
        } else if (key == "end") {
            v = r.Below(4) == 0 ? "now" : "";
        } else {
            v = "x";
        }
        s += key + (v.empty() ? "" : " " + v) + "\n";
    }
    return s;
}
std::string PackText(InputRandom& r) {
    std::string s;
    const uint32_t kind = r.Below(10);
    const bool good = kind < 6;
    if (kind == 6 && r.Below(2)) s += "okayac-rules/2\n";
    else if (r.Below(3) == 0) s += "# a pack\n\n  okayac-rules/1  \n";
    else s += "okayac-rules/1\n";
    if (good || r.Below(4)) s += "version " + (good ? std::to_string(1 + r.Below(100)) : NumberText(r)) + "\n";
    if (!good && r.Below(6) == 0) s += "version 3\n";
    if (r.Below(3) == 0) s += "game " + (r.Below(4) ? std::string("*") : RuleId(r)) + "\n";
    const uint32_t rules = r.Below(r.Below(10) == 0 ? 40 : 8);
    for (uint32_t i = 0; i < rules; ++i) {
        // a good pack names each rule once: one of the known ids the first time, else a new one
        std::string id = good ? std::string(kIds[r.Below(15)]) : RuleId(r);
        if (good && s.find("rule " + id + "\n") != std::string::npos) id = "new" + std::to_string(i);
        s += "rule " + id + "\n";
        s += RuleBody(r, good);
        if (good || r.Below(8)) s += "end\n";
        if (r.Below(6) == 0) s += "# comment\n\t\n";
    }
    if (r.Below(3) == 0) {
        const uint32_t sk = r.Below(good ? 2 : 6);
        std::string sig = "signature " + HexText(r, 16, sk == 1) + " ";
        sig += HexText(r, 128, sk == 1);
        if (sk == 2) sig += " extra";
        if (sk == 3) {
            sig = "signature " + HexText(r, 15, false) + " ";
            sig += HexText(r, 128, false);
        }
        if (sk == 4) sig = "signature";
        s += sig + "\n";
        if (!good && r.Below(3) == 0) s += "game x\n";
        if (r.Below(3) == 0) s += "\n  \n";
    }
    if (r.Below(4) == 0) {   // Windows line ends, padding
        std::string t;
        for (char c : s) { if (c == '\n') t += r.Below(2) ? "\r\n" : " \t\n"; else t += c; }
        s = t;
    }
    if (kind >= 8) s = DamagedText(r, s, "\n \t#ab0", 7, true);
    if (kind == 9 && r.Below(10) == 0) s += std::string(1, '\0');
    return s;
}

// Decide changes the policy, so it is called once, into a buffer large enough for any decision.
template <class F>
std::string OnceText(F f) {
    std::string buf(4096, '\0');
    const uint64_t n = f(reinterpret_cast<uint8_t*>(&buf[0]), buf.size());
    buf.resize(n);
    return buf;
}

std::string DecisionText(const Decision& d) {
    return std::to_string((int)d.level) + " " + std::to_string((int)d.wanted) + " " + std::to_string((int)d.category) + " " +
           std::to_string(d.severity) + (d.devtool ? " 1 " : " 0 ") + HexBits(d.banHours) + (d.reviewQueued ? " 1" : " 0") +
           (d.permanent ? " 1|" : " 0|") + d.rule + "|" + d.WhyText();
}

struct Both {
    EnforcementPolicy cpp;
    uint64_t h = okay_guard_enforce_new();
    ~Both() { okay_guard_enforce_free(h); }
};

std::string ConfigKey(InputRandom& r, std::string& value) {
    static const char* levels[] = {"log", "warn", "block", "disconnect", "ban", "kick", ""};
    const uint32_t k = r.Below(12);
    value = levels[r.Below(7)];
    switch (k) {
    case 0: value = r.Below(4) ? "true" : (r.Below(2) ? "false" : "yes"); return "enabled";
    case 1: value = r.Below(3) ? "true" : (r.Below(2) ? "false" : "1"); return "devMode";
    case 2: {
        static const char* ids[] = {"p1", "p2", "dev", "", "a b", "p3\t"};
        value = ids[r.Below(6)];
        return "devAccount";
    }
    case 3: return "clientCap";
    case 4: value = NumberText(r); return "banHours";
    case 5: value = NumberText(r); return "blockMinutes";
    case 6: {
        static const char* c[] = {"injection", "memory", "process", "file", "automation", "driver", "debugger", "gameplay", "other", "x", ""};
        return std::string("category.") + c[r.Below(11)];
    }
    case 7: return "Bad Key";
    default: return RuleId(r);
    }
}

std::vector<std::string> g_subjects = {"p1", "p2", "p3", "dev", "u:1", "u:2", "a:77", "x", "y", "z"};

}  // namespace

int main() {
    InputRandom r(0x67756172645f7275ULL);

    // ---- names and value checks
    int compared = 0, bad = 0;
    {
        std::string c;
        for (int i = 0; i < 14; ++i) {
            Level l = Level::Log;
            Category cat = Category::Other;
            MatchKind k = MatchKind::Tracer;
            const bool hl = ParseLevel(LevelName((Level)i), l);
            const bool hk = rules_detail::MatchKindFromName(MatchKindName((MatchKind)i), k);
            c += std::to_string(i) + " " + LevelName((Level)i) + " " + std::to_string(hl ? (int)l : -1) + " " + MatchKindName((MatchKind)i) +
                 " " + std::to_string(hk ? (int)k : -1) + " " + std::to_string((int)MinLevel((Level)i, Level::Disconnect)) + "\n";
            if (i <= (int)Category::Other) {
                const bool hc = ParseCategory(CategoryName((Category)i), cat);
                c += std::string(CategoryName((Category)i)) + " " + std::to_string(hc ? (int)cat : -1) + "\n";
            }
        }
        ++compared;
        if (!SameTextShown(c, CBufferText([](uint8_t* o, uint64_t n) { return okay_guard_rules_names(o, n); }), "names", 0)) ++bad;
    }
    int numbersRead = 0;
    for (int i = 0; i < 60000; ++i) {
        std::string t = NumberText(r);
        if (r.Below(8) == 0) t = DamagedText(r, t, "0.e+-", 5, true);
        const double lo = r.Below(2) ? 0.0 : -1e9;
        const double hi = r.Below(2) ? 604800.0 : 1e6;
        double c = -7, o = -7;
        const bool cb = rules_detail::ParseNumber(t, c, lo, hi);
        const bool ob = okay_guard_rules_parse_number(CBytes(t), t.size(), lo, hi, &o);
        ++compared;
        if (!SameIntShown(cb, ob, "parse number", i) || !SameTextShown(HexBits(c), HexBits(o), "number", i)) ++bad;
        numbersRead += cb;
        uint64_t cu = 9, ou = 9;
        const uint64_t max = r.Below(2) ? 1000 : (1ull << 53);
        const bool cub = rules_detail::ParseUint(t, cu, max);
        const bool oub = okay_guard_rules_parse_uint(CBytes(t), t.size(), max, &ou);
        ++compared;
        if (!SameIntShown(cub, oub, "parse uint", i) || !SameIntShown((long long)cu, (long long)ou, "uint", i)) ++bad;
        const uint32_t kind = r.Below(13);
        std::string v = MatchValue(r, kind);
        if (r.Below(6) == 0) v = DamagedText(r, v, "aA0x .", 6, true);
        std::string cv = v;
        const bool cm = kind < 12 && rules_detail::ValidMatchValue((MatchKind)kind, cv);
        if (kind >= 12) cv = v;
        std::string ov(v.size() + 8, '\0');
        const bool om = okay_guard_rules_valid_match((int32_t)kind, CBytes(v), v.size(), reinterpret_cast<uint8_t*>(&ov[0]), ov.size());
        ov.resize(ov.find('\0') == std::string::npos ? ov.size() : ov.find('\0'));
        ++compared;
        if (!SameIntShown(cm, om, "valid match", i) || (cm && !SameTextShown(cv, ov, "match value", i))) ++bad;
        const std::string id = r.Below(2) ? RuleId(r) : DamagedText(r, RuleId(r), "aZ._-/ ", 7, true);
        ++compared;
        bool same = SameIntShown(rules_detail::ValidId(id), okay_guard_rules_valid_id(CBytes(id), id.size()), "valid id", i);
        const uint64_t len = r.Below(3) == 0 ? 0 : id.size() + r.Below(2);
        same = SameIntShown(rules_detail::IsHex(id, len), okay_guard_rules_is_hex(CBytes(id), id.size(), len), "is hex", i) && same;
        same = SameIntShown(rules_detail::ValidFileName(id), okay_guard_rules_valid_file_name(CBytes(id), id.size()), "file name", i) && same;
        const uint64_t cap = r.Below(70);
        same = SameIntShown(rules_detail::PrintableAscii(id, cap), okay_guard_rules_printable(CBytes(id), id.size(), cap), "printable", i) && same;
        Level l{}; Category c2{}; MatchKind mk{};
        same = SameIntShown(ParseLevel(id, l) ? (int)l : -1, okay_guard_rules_parse_level(CBytes(id), id.size()), "parse level", i) && same;
        same = SameIntShown(ParseCategory(id, c2) ? (int)c2 : -1, okay_guard_rules_parse_category(CBytes(id), id.size()), "parse category", i) && same;
        same = SameIntShown(rules_detail::MatchKindFromName(id, mk) ? (int)mk : -1, okay_guard_rules_kind_from_name(CBytes(id), id.size()),
                            "kind name", i) && same;
        same = SameTextShown(RulePackObjectPath(id), CBufferText([&](uint8_t* o, uint64_t n) { return okay_guard_rules_object_path(CBytes(id), id.size(), o, n); }),
                             "object path", i) && same;
        same = SameTextShown(RuleSignedBytes(id), CBufferText([&](uint8_t* o, uint64_t n) { return okay_guard_rules_signed_bytes(CBytes(id), id.size(), o, n); }),
                             "signed bytes", i) && same;
        if (!same) ++bad;
    }
    ReportCount("names, numbers and value checks", compared, bad);
    std::printf("numbers read: %d of 60000\n", numbersRead);

    // ---- packs
    compared = bad = 0;
    int read = 0, reread = 0, totalRules = 0;
    for (int i = 0; i < 12000; ++i) {
        const std::string t = PackText(r);
        RulePack p;
        std::string err;
        const bool cok = ParseRulePack(t, p, &err);
        bool ook = false;
        const std::string got = OkText(okay_guard_rules_parse, t, ook);   // (a text with a NUL byte is refused: no NUL in a dump)
        ++compared;
        if (!SameIntShown(cok, ook, "pack read", i) || !SameTextShown(cok ? Dump(p) : err, got, "pack", i)) ++bad;
        if (!cok) {
            // the merged pack of an unreadable text is the built-in rules
            ++compared;
            if (!SameTextShown(Dump(WithBuiltIns(RulePack{})),
                               CBufferText([&](uint8_t* o, uint64_t n) { return okay_guard_rules_merged(CBytes(t), t.size(), o, n); }), "merged", i)) ++bad;
            continue;
        }
        ++read;
        totalRules += (int)p.rules.size();
        // the canonical text, and that text read again
        const std::string canon = RulePackText(p);
        bool tok = false;
        const std::string otext = OkText(okay_guard_rules_text, t, tok);
        ++compared;
        if (!SameTextShown(canon, otext, "canonical text", i)) ++bad;
        RulePack p2;
        std::string err2;
        const bool c2 = ParseRulePack(canon, p2, &err2);
        bool o2 = false;
        const std::string got2 = OkText(okay_guard_rules_parse, canon, o2);
        ++compared;
        if (!SameIntShown(c2, o2, "reread", i) || !SameTextShown(c2 ? Dump(p2) : err2, got2, "reread pack", i)) ++bad;
        reread += c2;
        const RulePack m = WithBuiltIns(p);
        ++compared;
        if (!SameTextShown(Dump(m), CBufferText([&](uint8_t* o, uint64_t n) { return okay_guard_rules_merged(CBytes(t), t.size(), o, n); }), "merged", i)) ++bad;
        for (int q = 0; q < 4; ++q) {
            const std::string id = RuleId(r);
            const Rule* f = m.Find(id);
            ++compared;
            if (!SameIntShown(f ? (long long)(f - m.rules.data()) : -1, okay_guard_rules_find(CBytes(t), t.size(), CBytes(id), id.size()), "find", i)) ++bad;
        }
        for (int q = 0; q < 3; ++q) {
            const uint32_t kind = r.Below(12);
            std::string value;
            const auto all = m.OfKind((MatchKind)kind);
            if (!all.empty() && r.Below(4)) value = all[r.Below((uint32_t)all.size())].second->value;
            else value = MatchValue(r, kind);
            std::string c;
            for (const Rule* x : m.Matching((MatchKind)kind, value)) c += x->id + "\n";
            ++compared;
            if (!SameTextShown(c, CBufferText([&](uint8_t* o, uint64_t n) {
                    return okay_guard_rules_matching(CBytes(t), t.size(), (int32_t)kind, CBytes(value), value.size(), o, n); }), "matching", i)) ++bad;
            std::string k;
            for (const auto& pr : all) k += pr.first->id + " " + pr.second->value + "\n";
            ++compared;
            if (!SameTextShown(k, CBufferText([&](uint8_t* o, uint64_t n) { return okay_guard_rules_of_kind(CBytes(t), t.size(), (int32_t)kind, o, n); }),
                               "of kind", i)) ++bad;
        }
        const std::string game = r.Below(2) ? RuleId(r) : p.game;
        ++compared;
        if (!SameIntShown(p.ForGame(game), okay_guard_rules_for_game(CBytes(t), t.size(), CBytes(game), game.size()), "for game", i)) ++bad;
    }
    ReportCount("rule packs", compared, bad);
    std::printf("packs read: %d of 12000 (%d rules), canonical texts read again: %d\n", read, totalRules, reread);

    // ---- enforcement settings
    compared = bad = 0;
    int linesOk = 0;
    for (int s = 0; s < 3000; ++s) {
        Both b;
        const uint32_t n = r.Below(12);
        for (uint32_t i = 0; i < n; ++i) {
            std::string value;
            const std::string key = ConfigKey(r, value);
            std::string err;
            const bool c = b.cpp.config.ParseLine(key, value, &err);
            std::string oerr(400, '\0');
            const bool o = okay_guard_enforce_line(b.h, CBytes(key), key.size(), CBytes(value), value.size(), reinterpret_cast<uint8_t*>(&oerr[0]), oerr.size());
            oerr.resize(std::strlen(oerr.c_str()));
            ++compared;
            if (!SameIntShown(c, o, "config line", s) || (!c && !SameTextShown(err, oerr, "config error", s))) ++bad;
            linesOk += c;
        }
        ++compared;
        if (!SameTextShown(b.cpp.config.ToText(), CBufferText([&](uint8_t* o, uint64_t k) { return okay_guard_enforce_text(b.h, o, k); }), "config text", s)) ++bad;
    }
    ReportCount("enforcement settings", compared, bad);
    std::printf("setting lines taken: %d\n", linesOk);

    // ---- decisions
    compared = bad = 0;
    int levels[5] = {0, 0, 0, 0, 0}, decisions = 0;
    for (int s = 0; s < 1500; ++s) {
        Both b;
        const uint32_t lines = r.Below(10);
        for (uint32_t i = 0; i < lines; ++i) {
            std::string value;
            std::string key = ConfigKey(r, value);
            const uint32_t pick = r.Below(4);
            if (pick == 0) { key = "enabled"; value = "true"; }
            else if (pick == 1) { key = kIds[r.Below(15)]; value = r.Below(2) ? "ban" : "disconnect"; }
            b.cpp.config.ParseLine(key, value, nullptr);
            okay_guard_enforce_line(b.h, CBytes(key), key.size(), CBytes(value), value.size(), nullptr, 0);
        }
        if (r.Below(4) == 0) {
            const bool on = r.Below(2) == 0;
            b.cpp.config.devModeCoversEveryone = on;
            okay_guard_enforce_covers_everyone(b.h, on);
        }
        if (r.Below(2) == 0) {
            const std::string t = PackText(r);
            RulePack p;
            if (ParseRulePack(t, p, nullptr)) b.cpp.SetRules(WithBuiltIns(p));
            okay_guard_enforce_rules(b.h, CBytes(t), t.size());
        }
        if (r.Below(5) != 0) {
            b.cpp.config.ParseLine("enabled", "true", nullptr);
            okay_guard_enforce_line(b.h, CBytes(std::string("enabled")), 7, CBytes(std::string("true")), 4, nullptr, 0);
        }
        std::vector<std::string> ids;
        for (const Rule& x : b.cpp.Rules().rules) ids.push_back(x.id);
        // the players' findings mostly come from a few rules, so repeats, cooldowns and two-rule evidence happen
        std::vector<std::string> hot;
        for (int i = 0; i < 4; ++i) hot.push_back(PickFrom(r, ids));
        for (int i = 0; i < 4; ++i) {   // and the game asks more of most of them
            if (r.Below(4) == 0) continue;
            static const char* lv[] = {"warn", "block", "disconnect", "ban", "ban"};
            const std::string key = hot[(size_t)i], value = lv[r.Below(5)];
            b.cpp.config.ParseLine(key, value, nullptr);
            okay_guard_enforce_line(b.h, CBytes(key), key.size(), CBytes(value), value.size(), nullptr, 0);
        }
        double t = (double)r.Below(1000);
        const int findings = 20 + (int)r.Below(100);
        for (int f = 0; f < findings; ++f) {
            const uint32_t step = r.Below(10);
            if (step < 5) t += (double)r.Below(60);
            else if (step < 7) t += (double)r.Below(1000) / 8.0;
            else if (step == 7) t += 600.0;
            else if (step == 8) t += (double)r.Below(4000);
            else t -= (double)r.Below(50);
            RuleFinding fd;
            fd.subject = PickFrom(r, g_subjects);
            const uint32_t which = r.Below(12);
            fd.rule = which == 0 ? RuleId(r) : (which < 4 ? PickFrom(r, ids) : PickFrom(r, hot));
            fd.source = r.Below(3) == 0 ? Source::Client : Source::Server;
            fd.t = t;
            fd.evidence = "e";
            fd.serverConfirmed = r.Below(8) == 0;
            const Decision d = b.cpp.Decide(fd);
            ++compared;
            if (!SameTextShown(DecisionText(d), OnceText([&](uint8_t* o, uint64_t n) {
                    return okay_guard_enforce_decide(b.h, CBytes(fd.subject), fd.subject.size(), CBytes(fd.rule), fd.rule.size(),
                                                     fd.source == Source::Client ? 0 : 1, fd.t, CBytes(fd.evidence), fd.evidence.size(),
                                                     fd.serverConfirmed, o, n); }), "decision", s)) ++bad;
            ++levels[(int)d.level];
            ++decisions;
            if (r.Below(40) == 0) {
                const std::string who = PickFrom(r, g_subjects);
                b.cpp.Forget(who);
                okay_guard_enforce_forget(b.h, CBytes(who), who.size());
                ++compared;
                if (!SameIntShown((long long)b.cpp.Subjects(), (long long)okay_guard_enforce_subjects(b.h), "subjects", s)) ++bad;
            }
        }
    }
    ReportCount("decisions", compared, bad);
    std::printf("decisions: %d (log %d, warn %d, block %d, disconnect %d, ban %d)\n", decisions, levels[0], levels[1], levels[2],
                levels[3], levels[4]);

    // ---- long repeats: a rule's track keeps its last 64 findings, so a repeat above 64 never acts
    compared = bad = 0;
    {
        int acted = 0;
        for (int need : {63, 64, 65, 200}) {
            Both b;
            const std::string pack = "okayac-rules/1\nversion 1\nrule long.repeat\naction ban\nseverity 5\nrepeat " + std::to_string(need) +
                                     "\nwindow 604800\ncooldown 0\nend\n";
            RulePack p;
            ParseRulePack(pack, p, nullptr);
            b.cpp.SetRules(WithBuiltIns(p));
            okay_guard_enforce_rules(b.h, CBytes(pack), pack.size());
            b.cpp.config.ParseLine("enabled", "true", nullptr);
            okay_guard_enforce_line(b.h, CBytes(std::string("enabled")), 7, CBytes(std::string("true")), 4, nullptr, 0);
            for (int i = 0; i < 150; ++i) {
                RuleFinding fd;
                fd.subject = "p1";
                fd.rule = "long.repeat";
                fd.t = 10.0 * i;
                const Decision d = b.cpp.Decide(fd);
                acted += d.level != Level::Log;
                ++compared;
                if (!SameTextShown(DecisionText(d), OnceText([&](uint8_t* o, uint64_t n) {
                        return okay_guard_enforce_decide(b.h, CBytes(fd.subject), fd.subject.size(), CBytes(fd.rule), fd.rule.size(), 1, fd.t,
                                                         nullptr, 0, false, o, n); }), "long repeat", i)) ++bad;
            }
        }
        std::printf("long repeats: %d decisions acted\n", acted);
    }
    ReportCount("long repeats", compared, bad);

    // ---- past the tracked players' cap: each finding later than the last, so the quietest is one player
    compared = bad = 0;
    {
        Both b;
        for (const char* l : {"enabled", "srv.fly"}) {
            const std::string key = l, value = key == "enabled" ? "true" : "ban";
            b.cpp.config.ParseLine(key, value, nullptr);
            okay_guard_enforce_line(b.h, CBytes(key), key.size(), CBytes(value), value.size(), nullptr, 0);
        }
        double t = 0;
        for (int i = 0; i < 9000; ++i) {
            t += i == 6000 ? 4000.0 : 1.0;
            RuleFinding fd;
            fd.subject = "player" + std::to_string(i < 5000 ? i : i % 700);
            fd.rule = i % 3 == 0 ? "srv.fly" : "srv.teleport";
            fd.t = t;
            const Decision d = b.cpp.Decide(fd);
            ++compared;
            if (!SameTextShown(DecisionText(d), OnceText([&](uint8_t* o, uint64_t n) {
                    return okay_guard_enforce_decide(b.h, CBytes(fd.subject), fd.subject.size(), CBytes(fd.rule), fd.rule.size(), 1, fd.t,
                                                     nullptr, 0, false, o, n); }), "cap decision", i)) ++bad;
            ++compared;
            if (!SameIntShown((long long)b.cpp.Subjects(), (long long)okay_guard_enforce_subjects(b.h), "cap subjects", i)) ++bad;
        }
        std::printf("tracked players at the end: %zu\n", b.cpp.Subjects());
    }
    ReportCount("past the players' cap", compared, bad);

    if (TimingWanted()) {
        std::vector<std::string> texts;
        InputRandom tr(11);
        for (int i = 0; i < 300; ++i) texts.push_back(PackText(tr));
        const double c = BestSeconds([&] {
            size_t k = 0;
            for (const auto& t : texts) { RulePack p; std::string e; if (ParseRulePack(t, p, &e)) k += Dump(p).size(); else k += e.size(); }
            if (k == 1) std::printf("x");
        });
        const double o = BestSeconds([&] {
            std::string buf(300000, '\0');
            for (const auto& t : texts) okay_guard_rules_parse(CBytes(t), t.size(), reinterpret_cast<uint8_t*>(&buf[0]), buf.size());
        });
        TimingLine("pack read", c, o, 300, "pack");
        Both b;
        b.cpp.config.ParseLine("enabled", "true", nullptr);
        okay_guard_enforce_line(b.h, CBytes(std::string("enabled")), 7, CBytes(std::string("true")), 4, nullptr, 0);
        double t = 0;
        const double cd = BestSeconds([&] {
            for (int i = 0; i < 2000; ++i) {
                RuleFinding fd; fd.subject = g_subjects[(size_t)i % 10]; fd.rule = kIds[i % 15]; fd.t = (t += 1.0);
                const Decision d = b.cpp.Decide(fd);
                if (DecisionText(d).empty()) std::printf("x");
            }
        });
        const double od = BestSeconds([&] {
            uint8_t buf[600];
            for (int i = 0; i < 2000; ++i) {
                const std::string sub = g_subjects[(size_t)i % 10], rule = kIds[i % 15];
                okay_guard_enforce_decide(b.h, CBytes(sub), sub.size(), CBytes(rule), rule.size(), 1, (t += 1.0), nullptr, 0, false, buf, sizeof buf);
            }
        });
        TimingLine("decision", cd, od, 2000, "call");
    }

    std::printf(DifferTotal() == 0 ? "identical\n" : "DIFFERENT\n");
    return DifferTotal() == 0 ? 0 : 1;
}
