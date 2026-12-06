// A comparative port (design note 90): the engine's save-file text (engine/include/okay/Core/SaveData.hpp and
// engine/src/Core/SaveFile.cpp: okay::savefmt and okay::SaveFile's typed values) against its OkayScript port
// (okayscript/engine/core/save_text.okay through save_text_c.okay, compiled with `okayscript build --emit obj` and linked
// here). The same results, byte for byte and bit for bit:
// - Escape (with and without `key`), Unescape and FindSeparator on random bytes rich in backslashes, '=', newlines,
//   carriage returns and tabs;
// - FormatFloat on random float bits (NaN, infinities, subnormals, zeros) and TryParseFloat on those texts and on
//   number-like and damaged texts (signs, points, exponents, white space, the words for infinity and NaN in any case);
// - ParseInt (strtoll, then a float's text read whole) on digits, signs, white space, overflow, float texts and junk;
// - Fnv1a on random bytes;
// - stores built the same way on both sides (Set of every type and raw values, Delete), every Get with random keys and
//   defaults, Has, Count, and the text Save writes (SaveText);
// - ParseSaveText of those texts, of files in the older formats (okaysave 2, okaysave 1, no header), of damaged copies
//   (bytes changed, removed, added; cut short; carriage returns; headers changed; checksum lines changed) and of random
//   text: the same answer, the same reason, the same keys and values.
// Linux C++ only (the C++ reads numbers with GCC's library, which the port follows). Every random draw is in a
// statement of its own (C++ leaves the order of a call's arguments and of operands open). Our own code.
#include "c_abi.hpp"
#include "../../../engine/src/Core/SaveFile.cpp"

#include "compare_util.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

using okay::SaveFile;
using okay::Vec3;
namespace savefmt = okay::savefmt;

extern "C" {
OKAY_C uint64_t okay_save_escape(const char* s, uint64_t n, bool key, char* out, uint64_t room);
OKAY_C uint64_t okay_save_unescape(const char* s, uint64_t n, char* out, uint64_t room);
OKAY_C int64_t okay_save_find_separator(const char* s, uint64_t n);
OKAY_C uint64_t okay_save_format_float(float v, char* out, uint64_t room);
OKAY_C bool okay_save_try_parse_float(const char* s, uint64_t n, float* v);
OKAY_C int32_t okay_save_parse_int(const char* s, uint64_t n, bool* ok);
OKAY_C uint64_t okay_save_fnv1a(const char* s, uint64_t n);
OKAY_C uint64_t okay_save_new();
OKAY_C void okay_save_destroy(uint64_t h);
OKAY_C void okay_save_set_raw(uint64_t h, const char* k, uint64_t kn, const char* v, uint64_t vn);
OKAY_C void okay_save_set_float(uint64_t h, const char* k, uint64_t kn, float v);
OKAY_C void okay_save_set_int(uint64_t h, const char* k, uint64_t kn, int32_t v);
OKAY_C void okay_save_set_bool(uint64_t h, const char* k, uint64_t kn, bool v);
OKAY_C void okay_save_set_string(uint64_t h, const char* k, uint64_t kn, const char* v, uint64_t vn);
OKAY_C void okay_save_set_vec3(uint64_t h, const char* k, uint64_t kn, Vec3 v);
OKAY_C float okay_save_get_float(uint64_t h, const char* k, uint64_t kn, float def);
OKAY_C int32_t okay_save_get_int(uint64_t h, const char* k, uint64_t kn, int32_t def);
OKAY_C bool okay_save_get_bool(uint64_t h, const char* k, uint64_t kn, bool def);
OKAY_C uint64_t okay_save_get_string(uint64_t h, const char* k, uint64_t kn, const char* d, uint64_t dn, char* out, uint64_t room);
OKAY_C Vec3 okay_save_get_vec3(uint64_t h, const char* k, uint64_t kn, Vec3 def);
OKAY_C bool okay_save_has(uint64_t h, const char* k, uint64_t kn);
OKAY_C void okay_save_delete(uint64_t h, const char* k, uint64_t kn);
OKAY_C uint64_t okay_save_count(uint64_t h);
OKAY_C uint64_t okay_save_text(uint64_t h, char* out, uint64_t room);
OKAY_C bool okay_save_read(uint64_t h, const char* t, uint64_t n, char* why, uint64_t room, uint64_t* whyLen);
}

namespace {

InputRandom rnd(0xBB67AE8584CAA73BULL);

// A text out of one of the okay_save_* functions that fill a buffer (called twice: the length, then the bytes).
template <class F>
std::string Out(F f) {
    const uint64_t n = f(nullptr, 0);
    std::string s(n, '\0');
    if (n) f(&s[0], n);
    return s;
}

bool SameText(const std::string& a, const std::string& b, const char* what, int i) {
    if (a == b) return true;
    static int shown = 0;
    if (shown++ < 10) {
        size_t k = 0;
        while (k < a.size() && k < b.size() && a[k] == b[k]) ++k;
        const size_t from = k > 30 ? k - 30 : 0;
        std::printf("  %s #%d: differ at byte %zu (C++ %zu bytes, OkayScript %zu)\n    C++:        [%s]\n    OkayScript: [%s]\n",
                    what, i, k, a.size(), b.size(), a.substr(from, 70).c_str(), b.substr(from, 70).c_str());
    }
    return false;
}

// ---- random texts

std::string Bytes(int maxLen, const char* alphabet) {
    const int n = int(rnd.Below(uint32_t(maxLen + 1)));
    std::string s;
    const size_t na = std::strlen(alphabet);
    for (int i = 0; i < n; ++i) {
        if (rnd.Below(8) == 0) s += char(rnd.Below(256));
        else s += alphabet[rnd.Below(uint32_t(na))];
    }
    return s;
}
std::string EscapeText() { return Bytes(24, "ab=\\\\\\nrt\n\r\t s=x"); }

float RandomFloat() {
    const uint32_t kind = rnd.Below(6);
    if (kind == 0) {
        const uint32_t b = uint32_t(rnd.Next() >> 32);
        float f;
        std::memcpy(&f, &b, 4);
        return f;
    }
    if (kind == 1) {
        const uint32_t which = rnd.Below(6);
        const float specials[] = {0.0f, -0.0f, INFINITY, -INFINITY, NAN, 1e-45f};
        return specials[which];
    }
    if (kind == 2) return float(int32_t(rnd.Below(2001)) - 1000);
    return RandIn(rnd, -1000.0f, 1000.0f);
}

// A number-like text: digits, signs, points, exponents, white space, words, junk.
std::string NumberText() {
    static const char* const words[] = {"inf", "-INF", "+Infinity", "nan", "-NaN", "+nan", " inf ", "\tnan\n", "in f",
                                        "infinity", "-infinityx", "1e", "1e+", ".", "-", "+.5", "1.", "0x10", "\v5",
                                        "\f-3", "1,5", "99999999999999999999", "-9223372036854775808",
                                        "9223372036854775808", "1e999", "-1e999", "1e-999", "2147483647.5",
                                        "-2147483648.9", "2147483648", "3.7", "-3.7", "1e+09", "  42abc", "\x80" "1"};
    const uint32_t kind = rnd.Below(5);
    if (kind == 0) return words[rnd.Below(sizeof words / sizeof words[0])];
    if (kind == 1) {
        char b[48];
        const float f = RandomFloat();
        const int p = 1 + int(rnd.Below(12));
        std::snprintf(b, sizeof b, "%.*g", p, double(f));
        return b;
    }
    if (kind == 2) {
        char b[48];
        const int64_t v = int64_t(rnd.Next()) >> rnd.Below(64);
        std::snprintf(b, sizeof b, "%lld", (long long)v);
        return b;
    }
    return Bytes(14, " \t+-.eE0123456789");
}

// ---- the parts

int CompareText(int& count) {
    int bad = 0;
    for (int i = 0; i < 40000; ++i, ++count) {
        const std::string s = EscapeText();
        const bool key = rnd.Below(2) == 0;
        bool ok = SameText(savefmt::Escape(s, key), Out([&](char* o, uint64_t r) { return okay_save_escape(s.data(), s.size(), key, o, r); }),
                           "Escape", i);
        ok = SameText(savefmt::Unescape(s), Out([&](char* o, uint64_t r) { return okay_save_unescape(s.data(), s.size(), o, r); }),
                      "Unescape", i) && ok;
        const size_t sep = savefmt::FindSeparator(s);
        ok = SameIntShown(sep == std::string::npos ? -1 : (long long)sep, okay_save_find_separator(s.data(), s.size()),
                          "FindSeparator", i) && ok;
        ok = SameIntShown((long long)savefmt::Fnv1a(s.data(), s.size()), (long long)okay_save_fnv1a(s.data(), s.size()), "Fnv1a", i) &&
             ok;
        if (!ok) ++bad;
    }
    return bad;
}

int CompareNumbers(int& count) {
    int bad = 0;
    for (int i = 0; i < 60000; ++i, ++count) {
        const float f = RandomFloat();
        const std::string ft = savefmt::FormatFloat(f);
        bool ok = SameText(ft, Out([&](char* o, uint64_t r) { return okay_save_format_float(f, o, r); }), "FormatFloat", i);
        const std::string t = rnd.Below(3) == 0 ? ft : NumberText();
        float a = 12.5f, b = 12.5f;
        const bool ra = savefmt::TryParseFloat(t, a), rb = okay_save_try_parse_float(t.data(), t.size(), &b);
        ok = SameIntShown(ra, rb, "TryParseFloat result", i) && SameFloat(a, b, "TryParseFloat", i, true) && ok;
        bool oa = false, ob = false;
        const int ia = savefmt::ParseInt(t, &oa), ib = okay_save_parse_int(t.data(), t.size(), &ob);
        ok = SameIntShown(ia, ib, "ParseInt", i) && SameIntShown(oa, ob, "ParseInt ok", i) && ok;
        if (!ok) {
            ++bad;
            static int shown = 0;
            if (shown++ < 10) std::printf("    (text [%s])\n", t.c_str());
        }
    }
    return bad;
}

std::string Key() {
    if (rnd.Below(3) == 0) {
        static const char* const keys[] = {"coins", "name", "spawn", "flag", "a=b", "x\ny", "", "\\", "k:v", "\xc3\xa9t\xc3\xa9"};
        return keys[rnd.Below(10)];
    }
    return Bytes(8, "abk=:\\\n\r\t ");
}
std::string Value() {
    const uint32_t kind = rnd.Below(6);
    if (kind == 0) return "f:" + NumberText();
    if (kind == 1) return "i:" + NumberText();
    if (kind == 2) {
        const std::string a = NumberText(), b = NumberText(), c = NumberText();
        return "v:" + a + (rnd.Below(4) ? "," : " ") + b + "," + c;
    }
    if (kind == 3) return rnd.Below(2) ? "b:1" : (rnd.Below(2) ? "b:true" : "b:0");
    if (kind == 4) return Bytes(10, "s:ab1,= \\\n");
    return "s:" + Bytes(16, "ab=\\\n\r\t :,");
}

// One store, built the same way on both sides.
uint64_t BuildStore(SaveFile& sf) {
    const uint64_t h = okay_save_new();
    const int ops = int(rnd.Below(30));
    for (int k = 0; k < ops; ++k) {
        const std::string key = Key();
        switch (rnd.Below(8)) {
        case 0: { const float v = RandomFloat(); sf.SetFloat(key, v); okay_save_set_float(h, key.data(), key.size(), v); break; }
        case 1: { const int v = int(int32_t(rnd.Next())); sf.SetInt(key, v); okay_save_set_int(h, key.data(), key.size(), v); break; }
        case 2: { const bool v = rnd.Below(2) == 0; sf.SetBool(key, v); okay_save_set_bool(h, key.data(), key.size(), v); break; }
        case 3: {
            const std::string v = Bytes(16, "ab=\\\n\r\t :,");
            sf.SetString(key, v);
            okay_save_set_string(h, key.data(), key.size(), v.data(), v.size());
            break;
        }
        case 4: {
            const float x = RandomFloat(), y = RandomFloat(), z = RandomFloat();
            sf.SetVec3(key, Vec3(x, y, z));
            okay_save_set_vec3(h, key.data(), key.size(), Vec3(x, y, z));
            break;
        }
        case 5: { sf.Delete(key); okay_save_delete(h, key.data(), key.size()); break; }
        default: {
            const std::string v = Value();
            sf.SetRaw(key, v);
            okay_save_set_raw(h, key.data(), key.size(), v.data(), v.size());
            break;
        }
        }
    }
    return h;
}

std::string TextOf(uint64_t h) {
    return Out([&](char* o, uint64_t r) { return okay_save_text(h, o, r); });
}

int CompareStores(int& count, std::vector<std::string>& texts) {
    int bad = 0;
    for (int i = 0; i < 6000; ++i, ++count) {
        SaveFile sf;
        const uint64_t h = BuildStore(sf);
        const std::string text = savefmt::SaveText(sf.Raw());
        bool ok = SameText(text, TextOf(h), "SaveText", i);
        ok = SameIntShown((long long)sf.Count(), (long long)okay_save_count(h), "Count", i) && ok;
        std::vector<std::string> keys = sf.Keys();
        for (int q = 0; q < 6; ++q) keys.push_back(Key());
        for (size_t q = 0; q < keys.size(); ++q) {
            const std::string& k = keys[q];
            const float df = RandomFloat();
            const int di = int(int32_t(rnd.Next()));
            const bool db = rnd.Below(2) == 0;
            const std::string ds = Bytes(4, "dz");
            const float dx = RandomFloat(), dy = RandomFloat(), dz = RandomFloat();
            const Vec3 dv(dx, dy, dz);
            ok = SameFloat(sf.GetFloat(k, df), okay_save_get_float(h, k.data(), k.size(), df), "GetFloat", i, true) && ok;
            ok = SameIntShown(sf.GetInt(k, di), okay_save_get_int(h, k.data(), k.size(), di), "GetInt", i) && ok;
            ok = SameIntShown(sf.GetBool(k, db), okay_save_get_bool(h, k.data(), k.size(), db), "GetBool", i) && ok;
            ok = SameText(sf.GetString(k, ds),
                          Out([&](char* o, uint64_t r) { return okay_save_get_string(h, k.data(), k.size(), ds.data(), ds.size(), o, r); }),
                          "GetString", i) && ok;
            ok = SameVec3(sf.GetVec3(k, dv), okay_save_get_vec3(h, k.data(), k.size(), dv), "GetVec3", i, true) && ok;
            ok = SameIntShown(sf.Has(k), okay_save_has(h, k.data(), k.size()), "Has", i) && ok;
        }
        okay_save_destroy(h);
        if (i % 3 == 0) texts.push_back(text);
        if (!ok) ++bad;
    }
    return bad;
}

// ---- reading save texts

struct ReadCounts {
    int texts = 0, refused = 0, bad = 0;
};

void CompareRead(const std::string& text, const char* what, int i, ReadCounts& c) {
    ++c.texts;
    std::unordered_map<std::string, std::string> m;
    std::string why;
    const bool ok = savefmt::ParseSaveText(text, m, &why);
    const uint64_t h = okay_save_new();
    char buf[256];
    uint64_t whyLen = 0;
    const bool okB = okay_save_read(h, text.data(), text.size(), buf, sizeof buf, &whyLen);
    const std::string whyB(buf, std::min<uint64_t>(whyLen, sizeof buf));
    bool same = SameIntShown(ok, okB, what, i);
    if (same && ok) {
        same = SameText(savefmt::SaveText(m), TextOf(h), what, i) && SameIntShown((long long)m.size(), (long long)okay_save_count(h), what, i);
    } else if (same) {
        ++c.refused;
        same = SameText(why, whyB, what, i);
    }
    okay_save_destroy(h);
    if (!same) ++c.bad;
}

// A file in an older format: `okaysave 2` (escaped lines, no end marker), `okaysave 1` or no header (plain lines).
std::string OldFormat(const std::string& current) {
    std::unordered_map<std::string, std::string> m;
    savefmt::ParseSaveText(current, m);
    std::vector<std::string> keys;
    for (const auto& kv : m) keys.push_back(kv.first);
    std::sort(keys.begin(), keys.end());
    const uint32_t v = rnd.Below(3);
    std::string t = v == 0 ? "okaysave 2\n" : (v == 1 ? "okaysave 1\n" : "");
    for (const std::string& k : keys) {
        if (v == 0) t += savefmt::Escape(k, true) + "=" + savefmt::Escape(m[k]) + "\n";
        else t += k + "=" + m[k] + "\n";
    }
    if (rnd.Below(5) == 0) t += "junk line without a separator\n\n";
    return t;
}

std::string Damage(std::string t) {
    const int edits = 1 + int(rnd.Below(3));
    for (int e = 0; e < edits && !t.empty(); ++e) {
        const size_t at = rnd.Below(uint32_t(t.size()));
        switch (rnd.Below(9)) {
        case 0: t[at] = char(rnd.Below(256)); break;
        case 1: { const uint32_t n = 1 + rnd.Below(4); t.erase(at, n); break; }
        case 2: t.insert(at, 1, "=\\\n\r#e 0"[rnd.Below(8)]); break;
        case 3: t.resize(at); break;
        case 4: t.insert(at, "\r"); break;
        case 5: {   // the header line changed
            static const char* const heads[] = {"okaysave 3x\n", "okaysave 4\n", "okaysave 0\n", "okaysave  3\n", "okaysave3\n",
                                                "okaysave 2\n", "okaysave 1\n", "", "okaysav 3\n", "okaysave 9\n"};
            const size_t nl = t.find('\n');
            t = heads[rnd.Below(10)] + (nl == std::string::npos ? std::string() : t.substr(nl + 1));
            break;
        }
        case 6: {   // the checksum line changed
            const size_t s = t.rfind("#sum ");
            if (s != std::string::npos && s + 5 < t.size()) t[s + 5 + rnd.Below(uint32_t(std::min<size_t>(16, t.size() - s - 5)))] ^= 1;
            break;
        }
        case 7: t += rnd.Below(2) ? "\n" : "\n\n"; break;
        default: t.insert(at, "\n"); break;
        }
    }
    return t;
}

std::string RandomSaveText() {
    std::string t;
    const uint32_t head = rnd.Below(5);
    if (head < 3) t = "okaysave " + std::to_string(head + 1) + "\n";
    const int lines = int(rnd.Below(8));
    for (int l = 0; l < lines; ++l) {
        const std::string k = Key();
        t += k + "=" + Value() + "\n";
    }
    if (rnd.Below(3) == 0) t += "#end\n#sum " + savefmt::Hex16(rnd.Next()) + "\n";
    if (rnd.Below(10) == 0) t = std::string(rnd.Below(40), '\0');
    if (rnd.Below(10) == 0) t = Bytes(40, " \t\n");
    return t;
}

} // namespace

int main() {
    int count = 0;
    int bad = CompareText(count);
    ReportCount("Escape, Unescape, FindSeparator, Fnv1a", count, bad);
    count = 0;
    bad = CompareNumbers(count);
    ReportCount("FormatFloat, TryParseFloat, ParseInt", count, bad);
    count = 0;
    std::vector<std::string> texts;
    bad = CompareStores(count, texts);
    ReportCount("stores (Set, Get, Has, Delete, Count, SaveText)", count, bad);

    ReadCounts written, old, damaged, random;
    for (size_t i = 0; i < texts.size(); ++i) CompareRead(texts[i], "written text", int(i), written);
    for (int i = 0; i < 3000; ++i) CompareRead(OldFormat(texts[rnd.Below(uint32_t(texts.size()))]), "older format", i, old);
    for (int i = 0; i < 12000; ++i) {
        const std::string& src = texts[rnd.Below(uint32_t(texts.size()))];
        CompareRead(Damage(rnd.Below(4) == 0 ? OldFormat(src) : src), "damaged copy", i, damaged);
    }
    for (int i = 0; i < 12000; ++i) CompareRead(RandomSaveText(), "random text", i, random);
    std::printf("written texts read back: %d texts, %d refused, %d differ\n", written.texts, written.refused, written.bad);
    std::printf("older formats: %d texts, %d refused, %d differ\n", old.texts, old.refused, old.bad);
    std::printf("damaged copies: %d texts, %d refused, %d differ\n", damaged.texts, damaged.refused, damaged.bad);
    std::printf("random texts: %d texts, %d refused, %d differ\n", random.texts, random.refused, random.bad);
    DifferTotal() += written.bad + old.bad + damaged.bad + random.bad;
    std::printf("%s\n", DifferTotal() == 0 ? "identical" : "DIFFERENT");
    return DifferTotal() == 0 ? 0 : 1;
}
