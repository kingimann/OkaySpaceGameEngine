// A comparative port (design note 90): the engine's asset kinds and import settings (engine/src/Core/ImportSettings.cpp)
// against their OkayScript port (okayscript/engine/core/import_settings.okay through import_settings_c.okay, compiled
// with `okayscript build --emit obj` and linked here). The same results, byte for byte and bit for bit:
// - the kinds: AssetTypeName on every kind and on values outside them, AssetTypeFromName, AssetTypeFromExtension,
//   AssetTypeFromPath, AssetExtension and AssetFileName on names and paths in any case with dots, slashes and
//   backslashes in odd places, ExtensionsOfType, CurrentVersion and Defaults;
// - FromPairs on random stored blocks of every kind and version (known keys in any case, the older layout's names,
//   unknown keys; values that are good, bad, at and past the limits, with white space, junk and 0 bytes): every field,
//   the kept unknown keys, ToPairs, Describe, Fingerprint and every note;
// - FromPairs again on the pairs ToPairs wrote (the round trip a `.okaymeta` file makes);
// - Migrate (v1 texture and audio blocks, the quality percent written back as the shortest float text) and
//   AcceptOlderKeys, with their notes;
// - SameAs on pairs of blocks, equal and not;
// - ParseMetaBlock on `.okaymeta` texts: blocks of several kinds and versions, repeated blocks and keys, `set` lines
//   with spaces, tabs, escapes and no key, "\r\n" line ends, near-miss lines and random bytes.
// The C++'s number reading is GCC's library's (strtol, `stream >> float`, printf, strtof), which the port follows, so
// this runs where the C++ is built with it (see the .only file). Every random draw is in a statement of its own (C++
// leaves the order of a call's arguments and of operands open). Our own code.
#include "c_abi.hpp"
#include "../../../engine/src/Core/ImportSettings.cpp"

#include "compare_util.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using okay::AssetType;
using okay::ImportSettings;

extern "C" {
OKAY_C uint64_t okay_imp_type_name(int32_t kind, char* out, uint64_t room);
OKAY_C int32_t okay_imp_type_from_name(const char* s, uint64_t n);
OKAY_C int32_t okay_imp_type_from_extension(const char* s, uint64_t n);
OKAY_C int32_t okay_imp_type_from_path(const char* s, uint64_t n);
OKAY_C uint64_t okay_imp_extension(const char* s, uint64_t n, char* out, uint64_t room);
OKAY_C uint64_t okay_imp_file_name(const char* s, uint64_t n, char* out, uint64_t room);
OKAY_C uint64_t okay_imp_extensions_of_type(int32_t kind, char* out, uint64_t room);
OKAY_C int32_t okay_imp_current_version(int32_t kind);
OKAY_C uint64_t okay_imp_defaults(int32_t kind, char* out, uint64_t room);
OKAY_C uint64_t okay_imp_from_pairs(int32_t kind, int32_t version, const char* pairs, uint64_t n, char* out, uint64_t room);
OKAY_C uint64_t okay_imp_migrate(int32_t kind, int32_t from, const char* pairs, uint64_t n, char* out, uint64_t room);
OKAY_C uint64_t okay_imp_accept_older(int32_t kind, const char* pairs, uint64_t n, char* out, uint64_t room);
OKAY_C uint64_t okay_imp_parse_meta(const char* text, uint64_t n, const char* kindName, uint64_t nn, int32_t version,
                                    char* out, uint64_t room);
OKAY_C bool okay_imp_same_as(int32_t kindA, int32_t verA, const char* a, uint64_t na, int32_t kindB, int32_t verB,
                             const char* b, uint64_t nb);
}

namespace {

InputRandom rnd(0x3C6EF372FE94F82BULL);

// ---- the items both sides write (import_settings_c.okay's "<length>:<bytes>")

void Item(std::string& out, const std::string& s) { out += std::to_string(s.size()) + ":" + s; }
void Num(std::string& out, long long v) { Item(out, std::to_string(v)); }
void FloatBits(std::string& out, float v) {
    char b[16];
    std::snprintf(b, sizeof b, "%08x", (unsigned)Bits(v));
    Item(out, b);
}
void PairItems(std::string& out, const ImportSettings::Pairs& p) {
    Num(out, (long long)p.size());
    for (const auto& kv : p) { Item(out, kv.first); Item(out, kv.second); }
}
void TextItems(std::string& out, const std::vector<std::string>& t) {
    Num(out, (long long)t.size());
    for (const auto& s : t) Item(out, s);
}
std::string Encode(const ImportSettings::Pairs& p) {
    std::string out;
    for (const auto& kv : p) { Item(out, kv.first); Item(out, kv.second); }
    return out;
}
void Report(std::string& out, const ImportSettings& s) {
    Num(out, int(s.kind));
    Num(out, s.version);
    Num(out, s.fromNewerVersion ? 1 : 0);
    Num(out, s.texture.sRGB ? 1 : 0);
    Num(out, int(s.texture.filter));
    Num(out, int(s.texture.wrap));
    Num(out, s.texture.maxSize);
    Num(out, s.texture.mipmaps ? 1 : 0);
    Num(out, s.texture.compress ? 1 : 0);
    FloatBits(out, s.model.scale);
    Num(out, int(s.model.normals));
    Num(out, s.model.importAnimations ? 1 : 0);
    FloatBits(out, s.model.smoothingAngle);
    Num(out, int(s.audio.loadMode));
    Num(out, s.audio.forceMono ? 1 : 0);
    FloatBits(out, s.audio.quality);
    ImportSettings::Pairs extra(s.extra.begin(), s.extra.end());
    PairItems(out, extra);
    PairItems(out, s.ToPairs());
    Item(out, s.Describe());
    Item(out, s.Fingerprint());
}

// ---- random input

std::string Bytes(int maxLen, const char* alphabet) {
    const int n = int(rnd.Below(uint32_t(maxLen + 1)));
    std::string s;
    const size_t na = std::strlen(alphabet);
    for (int i = 0; i < n; ++i) {
        if (rnd.Below(10) == 0) s += char(rnd.Below(256));
        else s += alphabet[rnd.Below(uint32_t(na))];
    }
    return s;
}

// Each letter in upper case one time in four.
std::string MixCase(std::string s) {
    for (char& c : s) {
        const bool up = rnd.Below(4) == 0;
        if (up && c >= 'a' && c <= 'z') c = char(c - 32);
    }
    return s;
}

int RandomKind() {
    const uint32_t k = rnd.Below(10);
    if (k < 6) return int(1 + rnd.Below(3));   // the kinds with settings, most of the time
    if (k < 9) return int(rnd.Below(18));
    const int odd[] = {-1, 18, 99, -100};
    return odd[rnd.Below(4)];
}

int RandomVersion() { return int(rnd.Below(6)) - 1; }

float RandomFloat() {
    const uint32_t kind = rnd.Below(6);
    if (kind == 0) {
        const uint32_t b = uint32_t(rnd.Next() >> 32);
        float f;
        std::memcpy(&f, &b, 4);
        return f;
    }
    if (kind == 1) {
        const float specials[] = {0.0f, -0.0f, 1e-45f, 0.0001f, 10000.0f, 180.0f, 1.0f, 0.7f, 100.0f, 3.4e38f};
        return specials[rnd.Below(10)];
    }
    if (kind == 2) return float(int32_t(rnd.Below(401)) - 200);
    if (kind == 3) return RandIn(rnd, -0.01f, 0.01f);
    return RandIn(rnd, -300.0f, 300.0f);
}

std::string FloatValue() {
    const uint32_t kind = rnd.Below(4);
    char b[64];
    if (kind == 0) {
        const float f = RandomFloat();
        const int p = 1 + int(rnd.Below(12));
        std::snprintf(b, sizeof b, "%.*g", p, double(f));
        return b;
    }
    if (kind == 1) {
        static const char* const words[] = {"1.5", " 2.5", "2.5 ", "2.5\t\n", "2.5 x", "2.5x", "1e40", "-1e40", "1e-50",
                                            "nan", "inf", "-inf", "0x1p3", "1e", "1e+", ".", "-", "+.5", "5.", ".5e1",
                                            "1,5", "", " ", "--1", "1e5e5", "00012.5", "-0", "+0.0", "1.5\v", "\f1"};
        return words[rnd.Below(sizeof words / sizeof words[0])];
    }
    if (kind == 2) {
        std::string s = Bytes(12, "0123456789.e+- ");
        return s;
    }
    const float f = RandomFloat();
    std::snprintf(b, sizeof b, "%.9g", double(f));
    std::string s = b;
    const uint32_t tail = rnd.Below(4);
    if (tail == 0) s += ' ';
    if (tail == 1) s += std::string(1, '\0');
    return s;
}

std::string IntValue() {
    const uint32_t kind = rnd.Below(4);
    if (kind == 0) {
        static const char* const words[] = {"0", "32", "16384", "16385", "31", "1000000000", "1000000001", "-1000000001",
                                            "99999999999999999999", "-99999999999999999999", " 64", "64 ", "\t-7",
                                            "+128", "1e3", "0x40", "", "-", "+", " ", "12abc", "007", "-0"};
        return words[rnd.Below(sizeof words / sizeof words[0])];
    }
    if (kind == 1) {
        const int64_t v = int64_t(rnd.Next()) >> rnd.Below(64);
        return std::to_string(v);
    }
    if (kind == 2) {
        std::string s = std::to_string(int(rnd.Below(20000)) - 2000);
        const uint32_t where = rnd.Below(3);
        if (where == 0) s = std::string(1, '\0') + s;
        if (where == 1) s += std::string(1, '\0') + "x";
        return s;
    }
    return Bytes(8, "0123456789 +-");
}

std::string WordValue() {
    static const char* const words[] = {"1", "0", "true", "false", "yes", "no", "on", "off", "2", "", " 1", "1 ", "t",
                                        "point", "bilinear", "trilinear", "nearest", "linear", "repeat", "clamp",
                                        "mirror", "import", "calculate", "flat", "decode", "stream", "x", "Point "};
    return MixCase(words[rnd.Below(sizeof words / sizeof words[0])]);
}

std::string Value() {
    const uint32_t k = rnd.Below(10);
    if (k < 4) return WordValue();
    if (k < 6) return IntValue();
    if (k < 9) return FloatValue();
    return Bytes(10, "ab'= \n");
}

std::string Key() {
    static const char* const keys[] = {"srgb", "filter", "wrap", "maxSize", "mipmaps", "compress", "scale", "normals",
                                       "importAnimations", "smoothingAngle", "loadMode", "forceMono", "quality",
                                       "linear", "maxsize", "mips", "stream", "mono", "custom.lod", "plugin", ""};
    if (rnd.Below(12) == 0) return Bytes(6, "abc.=");
    return MixCase(keys[rnd.Below(sizeof keys / sizeof keys[0])]);
}

ImportSettings::Pairs RandomPairs() {
    ImportSettings::Pairs p;
    const int n = int(rnd.Below(9));
    for (int i = 0; i < n; ++i) {
        std::string k = Key();
        std::string v = Value();
        p.emplace_back(std::move(k), std::move(v));
    }
    return p;
}

// ---- comparisons

int CompareKinds(int& count) {
    int bad = 0;
    for (int k = -3; k <= 25; ++k) {
        ++count;
        const std::string a = okay::AssetTypeName(AssetType(k));
        const std::string b = BufferText([&](char* o, uint64_t r) { return okay_imp_type_name(k, o, r); });
        bool same = SameTextShown(a, b, "AssetTypeName", k);
        same = SameIntShown(ImportSettings::CurrentVersion(AssetType(k)), okay_imp_current_version(k), "CurrentVersion", k) && same;
        std::string ea;
        std::vector<std::string> list = okay::ExtensionsOfType(AssetType(k));
        TextItems(ea, list);
        const std::string eb = BufferText([&](char* o, uint64_t r) { return okay_imp_extensions_of_type(k, o, r); });
        same = SameTextShown(ea, eb, "ExtensionsOfType", k) && same;
        std::string da;
        Report(da, ImportSettings::Defaults(AssetType(k)));
        const std::string db = BufferText([&](char* o, uint64_t r) { return okay_imp_defaults(k, o, r); });
        same = SameTextShown(da, db, "Defaults", k) && same;
        if (!same) ++bad;
    }
    static const char* const parts[] = {"png", "PNG", "jpeg", "okaymesh", "okayClip", "bvh", "MJS", "otf", "ttf", "json",
                                        "x", "", ".", "..", "tar.gz", "okay", "pngx", "scene", "Texture", "texture",
                                        "behaviorTree", "unknown", "other", "OTHER", "a/b", "c\\d", "font "};
    for (int i = 0; i < 20000; ++i) {
        ++count;
        std::string s;
        const int pieces = 1 + int(rnd.Below(4));
        for (int p = 0; p < pieces; ++p) {
            const uint32_t sep = rnd.Below(6);
            if (sep == 0) s += '/';
            if (sep == 1) s += '\\';
            if (sep == 2) s += '.';
            const uint32_t which = rnd.Below(sizeof parts / sizeof parts[0]);
            s += MixCase(parts[which]);
        }
        if (rnd.Below(8) == 0) s = Bytes(12, "a./\\P");
        bool same = SameIntShown(int(okay::AssetTypeFromName(s)), okay_imp_type_from_name(s.data(), s.size()), "AssetTypeFromName", i);
        same = SameIntShown(int(okay::AssetTypeFromExtension(s)), okay_imp_type_from_extension(s.data(), s.size()), "AssetTypeFromExtension", i) && same;
        same = SameIntShown(int(okay::AssetTypeFromPath(s)), okay_imp_type_from_path(s.data(), s.size()), "AssetTypeFromPath", i) && same;
        const std::string ea = okay::AssetExtension(s);
        const std::string eb = BufferText([&](char* o, uint64_t r) { return okay_imp_extension(s.data(), s.size(), o, r); });
        same = SameTextShown(ea, eb, "AssetExtension", i) && same;
        const std::string fa = okay::AssetFileName(s);
        const std::string fb = BufferText([&](char* o, uint64_t r) { return okay_imp_file_name(s.data(), s.size(), o, r); });
        same = SameTextShown(fa, fb, "AssetFileName", i) && same;
        if (!same) ++bad;
    }
    return bad;
}

bool SameFromPairs(int kind, int version, const ImportSettings::Pairs& p, const char* what, int i,
                   ImportSettings* result = nullptr) {
    std::vector<std::string> notes;
    const ImportSettings s = ImportSettings::FromPairs(AssetType(kind), version, p, &notes);
    std::string a;
    Report(a, s);
    TextItems(a, notes);
    const std::string enc = Encode(p);
    const std::string b = BufferText([&](char* o, uint64_t r) {
        return okay_imp_from_pairs(kind, version, enc.data(), enc.size(), o, r);
    });
    if (result) *result = s;
    return SameTextShown(a, b, what, i);
}

int CompareFromPairs(int& count, int& roundTrips) {
    int bad = 0;
    for (int i = 0; i < 40000; ++i) {
        ++count;
        const int kind = RandomKind();
        const int version = RandomVersion();
        const ImportSettings::Pairs p = RandomPairs();
        ImportSettings s;
        bool same = SameFromPairs(kind, version, p, "FromPairs", i, &s);
        if (i % 4 == 0) {
            // what a .okaymeta file stores, read back at the version it was written with
            ++roundTrips;
            same = SameFromPairs(kind, s.version, s.ToPairs(), "FromPairs of ToPairs", i) && same;
        }
        if (!same) ++bad;
    }
    return bad;
}

int CompareMigrate(int& count) {
    int bad = 0;
    for (int i = 0; i < 30000; ++i) {
        ++count;
        const int kind = rnd.Below(3) == 0 ? RandomKind() : (rnd.Below(2) == 0 ? 1 : 3);
        const int from = RandomVersion();
        ImportSettings::Pairs p = RandomPairs();
        if (rnd.Below(2) == 0) {
            // an audio v1 quality percent: its value / 100 is written back as the shortest float text
            std::string v = FloatValue();
            p.emplace_back("quality", std::move(v));
        }
        std::vector<std::string> notes;
        std::string a;
        PairItems(a, ImportSettings::Migrate(AssetType(kind), from, p, &notes));
        TextItems(a, notes);
        const std::string enc = Encode(p);
        const std::string b = BufferText([&](char* o, uint64_t r) { return okay_imp_migrate(kind, from, enc.data(), enc.size(), o, r); });
        bool same = SameTextShown(a, b, "Migrate", i);
        std::string oa;
        PairItems(oa, ImportSettings::AcceptOlderKeys(AssetType(kind), p));
        const std::string ob = BufferText([&](char* o, uint64_t r) { return okay_imp_accept_older(kind, enc.data(), enc.size(), o, r); });
        same = SameTextShown(oa, ob, "AcceptOlderKeys", i) && same;
        if (!same) ++bad;
    }
    return bad;
}

int CompareSameAs(int& count, int& equal) {
    int bad = 0;
    for (int i = 0; i < 10000; ++i) {
        ++count;
        const int kindA = RandomKind();
        const int verA = RandomVersion();
        const ImportSettings::Pairs a = RandomPairs();
        int kindB = kindA;
        int verB = verA;
        ImportSettings::Pairs b = a;
        const uint32_t change = rnd.Below(6);
        if (change == 0) kindB = RandomKind();
        if (change == 1) verB = RandomVersion();
        if (change == 2) b = RandomPairs();
        if (change == 3 && !b.empty()) b[rnd.Below(uint32_t(b.size()))].second = Value();
        if (change == 4 && b.size() > 1) std::swap(b[0], b[b.size() - 1]);
        const bool sa = ImportSettings::FromPairs(AssetType(kindA), verA, a).SameAs(ImportSettings::FromPairs(AssetType(kindB), verB, b));
        const std::string ea = Encode(a), eb = Encode(b);
        const bool sb = okay_imp_same_as(kindA, verA, ea.data(), ea.size(), kindB, verB, eb.data(), eb.size());
        if (sa) ++equal;
        if (!SameIntShown(sa, sb, "SameAs", i)) ++bad;
    }
    return bad;
}

std::string MetaText() {
    static const char* const kinds[] = {"texture", "TEXTURE", "Model", "audio", "mesh", "texturex", "", "tex ture"};
    static const char* const versions[] = {"", " 1", " 2", " 3", " -1", " x", " 2x", " 99999999999", "\t2", "  0"};
    static const char* const odd[] = {"set", "set ", "set  x 1", "settings 1", " set a 1", "importer", "importer ",
                                      "Importer texture", "# comment", "", "set \t", "importer\ttexture"};
    std::string t;
    const int lines = int(rnd.Below(12));
    for (int l = 0; l < lines; ++l) {
        const uint32_t kind = rnd.Below(10);
        if (kind < 2) {
            t += "importer ";
            t += kinds[rnd.Below(8)];
            t += versions[rnd.Below(10)];
        } else if (kind < 8) {
            t += "set ";
            std::string k = Key();
            t += k;
            const uint32_t gap = rnd.Below(4);
            if (gap == 0) t += " ";
            if (gap == 1) t += "\t";
            if (gap == 2) t += " \t ";
            std::string v = Value();
            t += okay::savefmt::Escape(v);
        } else if (kind == 8) {
            t += odd[rnd.Below(12)];
        } else {
            t += Bytes(10, "set imp\\ \t");
        }
        const uint32_t end = rnd.Below(5);
        t += end == 0 ? "\r\n" : "\n";
    }
    if (rnd.Below(3) == 0 && !t.empty()) t.pop_back();
    return t;
}

int CompareMeta(int& count, int& found) {
    int bad = 0;
    static const char* const names[] = {"texture", "model", "audio", "Texture", "", "mesh"};
    for (int i = 0; i < 30000; ++i) {
        ++count;
        const std::string text = MetaText();
        const std::string name = names[rnd.Below(6)];
        const int start = int(rnd.Below(4));
        int version = start;
        ImportSettings::Pairs pairs;
        const bool ok = okay::ParseMetaBlock(text, name, version, pairs);
        if (ok) ++found;
        std::string a;
        Num(a, ok ? 1 : 0);
        Num(a, version);
        PairItems(a, pairs);
        const std::string b = BufferText([&](char* o, uint64_t r) {
            return okay_imp_parse_meta(text.data(), text.size(), name.data(), name.size(), start, o, r);
        });
        if (!SameTextShown(a, b, "ParseMetaBlock", i)) ++bad;
    }
    return bad;
}

} // namespace

int main() {
    int count = 0;
    int bad = CompareKinds(count);
    ReportCount("kinds (names, extensions, paths, versions, defaults)", count, bad);
    count = 0;
    int roundTrips = 0;
    bad = CompareFromPairs(count, roundTrips);
    ReportCount("FromPairs (fields, extra, ToPairs, Describe, Fingerprint, notes)", count, bad);
    std::printf("  of which read back from their own ToPairs: %d\n", roundTrips);
    count = 0;
    bad = CompareMigrate(count);
    ReportCount("Migrate and AcceptOlderKeys", count, bad);
    count = 0;
    int equal = 0;
    bad = CompareSameAs(count, equal);
    ReportCount("SameAs", count, bad);
    std::printf("  of which the same: %d\n", equal);
    count = 0;
    int found = 0;
    bad = CompareMeta(count, found);
    ReportCount("ParseMetaBlock (.okaymeta texts)", count, bad);
    std::printf("  of which with the block: %d\n", found);
    std::printf("%s\n", DifferTotal() == 0 ? "identical" : "DIFFERENT");
    return DifferTotal() == 0 ? 0 : 1;
}
