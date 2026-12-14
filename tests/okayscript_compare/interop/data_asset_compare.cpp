// A comparative port (design note 90): the engine's data assets (engine/src/Core/DataAsset.cpp: okay::DataAsset's
// fields and the `.okaydata` text) against their OkayScript port (okayscript/engine/core/data_asset.okay through
// data_asset_c.okay, compiled with `okayscript build --emit obj` and linked here). The same results, byte for byte and
// bit for bit:
// - Set and Remove in random order, then the fields in order;
// - Has, GetString, GetNumber, GetInt, GetBool and TryGetNumber on present and missing keys, with values that are
//   decimal, hexadecimal, inf and nan words, numbers with blanks and junk around them, past the int and double ranges,
//   0 bytes, and the true/false words in any case;
// - ToText of random fields (blanks at the ends, '#', '=', backslashes, line breaks, tabs, 0 bytes), and FromText of
//   that text (every field back);
// - FromText of hand-written texts (no header, a byte order mark, "\r\n", comments, blank lines, lines with no '=',
//   escaped and plain '=') and of damaged copies of written texts.
// glibc's strtod, which the port follows, so this runs where the C++ is built with it (see the .only file). Every random
// draw is in a statement of its own (C++ leaves the order of a call's arguments and of operands open). Our own code.
#include "c_abi.hpp"
#include "../../../engine/src/Core/SaveFile.cpp"
#include "../../../engine/src/Core/DataAsset.cpp"

#include "compare_util.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using okay::DataAsset;

extern "C" {
OKAY_C uint64_t okay_data_new();
OKAY_C void okay_data_destroy(uint64_t h);
OKAY_C void okay_data_set(uint64_t h, const char* k, uint64_t kn, const char* v, uint64_t vn);
OKAY_C void okay_data_remove(uint64_t h, const char* k, uint64_t kn);
OKAY_C bool okay_data_has(uint64_t h, const char* k, uint64_t kn);
OKAY_C uint64_t okay_data_get_string(uint64_t h, const char* k, uint64_t kn, const char* d, uint64_t dn, char* out,
                                     uint64_t room);
OKAY_C double okay_data_get_number(uint64_t h, const char* k, uint64_t kn, double def);
OKAY_C int32_t okay_data_get_int(uint64_t h, const char* k, uint64_t kn, int32_t def);
OKAY_C bool okay_data_get_bool(uint64_t h, const char* k, uint64_t kn, bool def);
OKAY_C bool okay_data_try_get_number(uint64_t h, const char* k, uint64_t kn, double* out);
OKAY_C uint64_t okay_data_to_text(uint64_t h, char* out, uint64_t room);
OKAY_C void okay_data_from_text(uint64_t h, const char* t, uint64_t n);
OKAY_C uint64_t okay_data_fields(uint64_t h, char* out, uint64_t room);
}

namespace {

InputRandom rnd(0xA54FF53A5F1D36F1ULL);

std::string FieldItems(const std::vector<DataAsset::Field>& f) {
    std::string out;
    for (const auto& kv : f) out += std::to_string(kv.first.size()) + ":" + kv.first + std::to_string(kv.second.size()) + ":" + kv.second;
    return out;
}

std::string PortFields(uint64_t h) {
    return BufferText([&](char* o, uint64_t r) { return okay_data_fields(h, o, r); });
}

bool SameDoubleBits(double a, double b, const char* what, int i) {
    uint64_t x, y;
    std::memcpy(&x, &a, 8);
    std::memcpy(&y, &b, 8);
    if (x == y) return true;
    static int shown = 0;
    if (shown++ < 10) std::printf("  %s #%d: C++ %.17g, OkayScript %.17g\n", what, i, a, b);
    return false;
}

// ---- random input

std::string Bytes(int maxLen, const char* alphabet) {
    const int n = int(rnd.Below(uint32_t(maxLen + 1)));
    std::string s;
    const size_t na = std::strlen(alphabet);
    for (int i = 0; i < n; ++i) {
        if (rnd.Below(12) == 0) s += char(rnd.Below(256));
        else s += alphabet[rnd.Below(uint32_t(na))];
    }
    return s;
}

std::string Key() {
    static const char* const keys[] = {"hp", "speed", "name", "flag", "count", "#tag", " pad ", "a=b", "x\\y", "", "\t"};
    if (rnd.Below(4) == 0) return Bytes(6, "ab =#\\\n\t\r ");
    return keys[rnd.Below(sizeof keys / sizeof keys[0])];
}

std::string NumberValue() {
    static const char* const words[] = {"30", " 3.5 ", "-0", "1e999", "-1e999", "1e-400", "inf", "-Infinity", "nan",
                                        "NaN(12)", "0x1p4", "0x1.8p1", "0x", "0X.8", "12abc", "abc", "", " ", "2147483647",
                                        "2147483648", "-2147483649", "-2147483648.5", "2147483646.99", "1e9", ".5",
                                        "5.", "+7", "--7", "1e", "1e+", "\t\n42\r", "0x1p-1074", "0x1p1024",
                                        "4.9e-324", "1.7976931348623159e308", "7 8"};
    const uint32_t kind = rnd.Below(4);
    if (kind == 0) return words[rnd.Below(sizeof words / sizeof words[0])];
    char b[64];
    if (kind == 1) {
        const int64_t v = int64_t(rnd.Next()) >> rnd.Below(64);
        std::snprintf(b, sizeof b, "%lld", (long long)v);
        return b;
    }
    if (kind == 2) {
        const uint64_t bits = rnd.Next();
        double d;
        std::memcpy(&d, &bits, 8);
        const int p = 1 + int(rnd.Below(17));
        if (rnd.Below(4) == 0) std::snprintf(b, sizeof b, "%a", d);
        else std::snprintf(b, sizeof b, "%.*g", p, d);
        std::string s = b;
        const uint32_t tail = rnd.Below(5);
        if (tail == 0) s += " ";
        if (tail == 1) s += std::string(1, '\0') + "9";
        if (tail == 2) s = std::string(1, '\0') + s;
        return s;
    }
    return Bytes(8, "0123456789.e+-x ");
}

std::string BoolValue() {
    static const char* const words[] = {"true", "TRUE", "Yes", "no", "On", "off", "1", "0", " true ", "\tno\r", "2",
                                        "", "truex", "y", "t r u e", "FaLsE"};
    return words[rnd.Below(sizeof words / sizeof words[0])];
}

std::string Value() {
    const uint32_t k = rnd.Below(10);
    if (k < 4) return NumberValue();
    if (k < 6) return BoolValue();
    return Bytes(12, "ab =#\\\n\t\r s");
}

// A text as a person or an old version may have written it.
std::string HandText() {
    std::string t;
    const uint32_t head = rnd.Below(6);
    if (head == 0) t += "# okaydata 2\n";
    if (head == 1) t += "\xEF\xBB\xBF# okaydata 2\r\n";
    if (head == 2) t += "  # okaydata 2  \n";
    if (head == 3) t += "\xEF\xBB\xBF";
    const int lines = int(rnd.Below(8));
    for (int l = 0; l < lines; ++l) {
        const uint32_t kind = rnd.Below(8);
        if (rnd.Below(10) == 0) t += "\xEF\xBB\xBF";   // a byte order mark on a later line is part of the key
        if (kind == 0) t += "# a comment";
        else if (kind == 1) t += "";
        else if (kind == 2) t += Bytes(10, "ab \t");
        else {
            std::string k = Key();
            std::string v = Value();
            t += k + (rnd.Below(3) == 0 ? "=" : " = ") + v;
        }
        t += rnd.Below(4) == 0 ? "\r\n" : "\n";
    }
    if (rnd.Below(3) == 0 && !t.empty()) t.pop_back();   // no line end after the last line
    return t;
}

std::string Damage(std::string t) {
    const int edits = 1 + int(rnd.Below(4));
    for (int e = 0; e < edits && !t.empty(); ++e) {
        const uint32_t kind = rnd.Below(4);
        const size_t at = rnd.Below(uint32_t(t.size()));
        if (kind == 0) t[at] = char(rnd.Below(256));
        if (kind == 1) t.erase(at, 1);
        if (kind == 2) {
            const char* ins[] = {"\\", "=", "\n", "\r", " ", "#", "\\s", "\\="};
            t.insert(at, ins[rnd.Below(8)]);
        }
        if (kind == 3) t.resize(at);
    }
    return t;
}

// ---- comparisons

void BuildBoth(DataAsset& a, uint64_t h) {
    const int ops = int(rnd.Below(10));
    for (int o = 0; o < ops; ++o) {
        std::string k = Key();
        if (rnd.Below(5) == 0) {
            a.Remove(k);
            okay_data_remove(h, k.data(), k.size());
        } else {
            std::string v = Value();
            a.Set(k, v);
            okay_data_set(h, k.data(), k.size(), v.data(), v.size());
        }
    }
}

int CompareFields(int& count) {
    int bad = 0;
    for (int i = 0; i < 20000; ++i) {
        ++count;
        DataAsset a;
        const uint64_t h = okay_data_new();
        BuildBoth(a, h);
        bool same = SameTextShown(FieldItems(a.Fields()), PortFields(h), "fields after Set and Remove", i);
        for (int q = 0; q < 8; ++q) {
            std::string k = Key();
            std::string d = Value();
            same = SameIntShown(a.Has(k), okay_data_has(h, k.data(), k.size()), "Has", i) && same;
            const std::string sb = BufferText([&](char* o, uint64_t r) {
                return okay_data_get_string(h, k.data(), k.size(), d.data(), d.size(), o, r);
            });
            same = SameTextShown(a.GetString(k, d), sb, "GetString", i) && same;
            const double def = q == 0 ? std::nan("") : double(int(rnd.Below(100)) - 50);
            same = SameDoubleBits(a.GetNumber(k, def), okay_data_get_number(h, k.data(), k.size(), def), "GetNumber", i) && same;
            const int idef = int(rnd.Below(100)) - 50;
            same = SameIntShown(a.GetInt(k, idef), okay_data_get_int(h, k.data(), k.size(), idef), "GetInt", i) && same;
            const bool bdef = rnd.Below(2) == 0;
            same = SameIntShown(a.GetBool(k, bdef), okay_data_get_bool(h, k.data(), k.size(), bdef), "GetBool", i) && same;
            double ta = -7.0, tb = -7.0;
            const bool ra = a.TryGetNumber(k, ta);
            const bool rb = okay_data_try_get_number(h, k.data(), k.size(), &tb);
            same = SameIntShown(ra, rb, "TryGetNumber", i) && SameDoubleBits(ta, tb, "TryGetNumber value", i) && same;
        }
        okay_data_destroy(h);
        if (!same) ++bad;
    }
    return bad;
}

bool SameRead(const std::string& text, const char* what, int i) {
    DataAsset a;
    a.Set("stale", "1");   // FromText replaces what was there
    a.FromText(text);
    const uint64_t h = okay_data_new();
    okay_data_set(h, "stale", 5, "1", 1);
    okay_data_from_text(h, text.data(), text.size());
    const bool same = SameTextShown(FieldItems(a.Fields()), PortFields(h), what, i);
    okay_data_destroy(h);
    return same;
}

int CompareTexts(int& count, std::vector<std::string>& written) {
    int bad = 0;
    for (int i = 0; i < 10000; ++i) {
        ++count;
        DataAsset a;
        const uint64_t h = okay_data_new();
        BuildBoth(a, h);
        const std::string ta = a.ToText();
        const std::string tb = BufferText([&](char* o, uint64_t r) { return okay_data_to_text(h, o, r); });
        bool same = SameTextShown(ta, tb, "ToText", i);
        same = SameRead(ta, "FromText of ToText", i) && same;
        DataAsset back;
        back.FromText(ta);
        if (back.Fields() != a.Fields()) {   // the C++'s own round trip, which the port must then share
            static int shown = 0;
            if (shown++ < 3) std::printf("  note: the C++ round trip changed the fields (#%d)\n", i);
        }
        written.push_back(ta);
        okay_data_destroy(h);
        if (!same) ++bad;
    }
    return bad;
}

} // namespace

int main() {
    int count = 0;
    int bad = CompareFields(count);
    ReportCount("fields (Set, Remove, Has, GetString, GetNumber, GetInt, GetBool, TryGetNumber)", count, bad);
    count = 0;
    std::vector<std::string> written;
    bad = CompareTexts(count, written);
    ReportCount("ToText, and FromText of it", count, bad);
    count = 0;
    bad = 0;
    for (int i = 0; i < 20000; ++i, ++count) {
        const std::string t = HandText();
        if (!SameRead(t, "hand-written text", i)) ++bad;
    }
    ReportCount("FromText of hand-written texts", count, bad);
    count = 0;
    bad = 0;
    for (int i = 0; i < 20000; ++i, ++count) {
        const std::string& src = written[rnd.Below(uint32_t(written.size()))];
        const std::string t = Damage(src);
        if (!SameRead(t, "damaged text", i)) ++bad;
    }
    ReportCount("FromText of damaged texts", count, bad);
    std::printf("%s\n", DifferTotal() == 0 ? "identical" : "DIFFERENT");
    return DifferTotal() == 0 ? 0 : 1;
}
