// The .okayvs text of a visual script (engine/src/VisualScript/VsQuote.cpp: TokenizeLine, QuoteText, QuoteIfNeeded,
// ParseQuoted; engine/include/okay/VisualScript/VsRefs.hpp: object and asset references) against their OkayScript port
// (okayscript/engine/visualscript/okayvs_text.okay, through okayvs_text_c.okay; design note 100). The engine's files
// are compiled here unchanged. Inputs: random lines made of the characters the tokenizer treats specially (quotes,
// backslashes, '#', white space, any byte), quoted fields of random texts, the repository's own .okayvs files line by
// line, and references of every kind with odd paths and extensions. VsUpgradeRefString is called with no scene (the
// port has no scene lookup). The same bytes on every input. Our own code.
#include "c_abi.hpp"

#include "okay/VisualScript/VsRefs.hpp"
#include "../../../engine/src/VisualScript/VsQuote.cpp"

#include "compare_util.hpp"
#include "visualscript_compare.hpp"

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

// VsUpgradeRefString looks a name up in the scene; the port has no scene, so both are called with none, and the
// scene's Find (engine/src/Scene/Scene.cpp, not linked here) is a stand-in that is never reached.
okay::GameObject* okay::Scene::Find(const std::string&) const { return nullptr; }

extern "C" {
OKAY_C uint64_t okay_vs_tokenize_line(const uint8_t* p, uint64_t n, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_vs_quote_text(const uint8_t* p, uint64_t n, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_vs_quote_if_needed(const uint8_t* p, uint64_t n, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_vs_parse_quoted(const uint8_t* p, uint64_t n, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_vs_refs(const uint8_t* p, uint64_t n, int32_t kind, uint8_t* out, uint64_t room);
}

namespace {

using namespace okay::vs;
using namespace vstest;
InputRandom rnd(0x8F1BBCDCCA62C1D6ULL);


const char kLineChars[] = "ab9 \t\"\\#=.:-_\r\n\v\f";

std::string RandomLine() {
    const uint32_t n = rnd.Below(rnd.Below(5) == 0 ? 80 : 20);
    std::string s;
    for (uint32_t i = 0; i < n; ++i) {
        if (rnd.Below(12) == 0) s.push_back(char(rnd.Next() >> 56));
        else s.push_back(kLineChars[rnd.Below(uint32_t(sizeof(kLineChars) - 1))]);
    }
    if (rnd.Below(4) == 0) {   // a line the editor writes: type, id, quoted fields
        std::string t = "node 3 Print " + QuoteIfNeeded(s) + " " + QuoteText(s);
        s = rnd.Below(3) == 0 ? DamagedText(rnd, t, kLineChars, uint32_t(sizeof(kLineChars) - 1), true) : t;
    }
    return s;
}

int CheckLine(const std::string& s) {
    int bad = 0;
    std::string want;
    for (const auto& t : TokenizeLine(s)) Piece(want, t);
    bad += !Same(Out([&](uint8_t* o, uint64_t r) { return okay_vs_tokenize_line(P(s), s.size(), o, r); }) == want,
                 "TokenizeLine", s);
    bad += !Same(Out([&](uint8_t* o, uint64_t r) { return okay_vs_quote_text(P(s), s.size(), o, r); }) == QuoteText(s),
                 "QuoteText", s);
    bad += !Same(Out([&](uint8_t* o, uint64_t r) { return okay_vs_quote_if_needed(P(s), s.size(), o, r); }) ==
                     QuoteIfNeeded(s), "QuoteIfNeeded", s);
    for (const std::string& f : {s, QuoteText(s), QuoteIfNeeded(s)}) {
        std::string out = "kept";
        const bool ok = ParseQuoted(f, out);
        const std::string q = std::string(1, ok ? 1 : 0) + out;
        bad += !Same(Out([&](uint8_t* o, uint64_t r) { return okay_vs_parse_quoted(P(f), f.size(), o, r); }) == q,
                     "ParseQuoted", f);
    }
    return bad;
}

std::string RandomRef() {
    static const char* const t[] = {"@self", "@other", "@guid:0123abcd", "@guid:", "@prefab:enemies/orc.okayprefab",
                                    "@material:a.okaymat", "@audio:boom.WAV", "@anim:walk.okayanim", "@scene:main.okayscene",
                                    "@graph:ai.okaybt", "@asset:x", "self", "other", "Player", "orc.okayprefab",
                                    "dir/orc", "dir\\walk.Anim", "walk.anim", ".anim", "a.b/c", "boom.mp3", "song.ogg",
                                    "x.OKAYVS", "", "file.", "@", "@pref", "a/b/.okayanim", "noext", "@self2"};
    std::string s = t[rnd.Below(uint32_t(sizeof(t) / sizeof(t[0])))];
    if (rnd.Below(4) == 0) s = DamagedText(rnd, s, "@:./\\aA", 7, true);
    return s;
}

std::string ExpectedRefs(const std::string& s, int kind) {
    const auto k = VsRefKind(kind);
    std::string up = s;
    const bool changed = VsUpgradeRefString(up, k, nullptr);
    std::string o;
    o.push_back(VsIsObjectRef(s) ? 1 : 0);
    o.push_back(VsIsAssetRef(s) ? 1 : 0);
    o.push_back(VsExtOk(k, s) ? 1 : 0);
    o.push_back(changed ? 1 : 0);
    Piece(o, VsRefPrefix(k));
    Piece(o, VsGuidRef(s));
    Piece(o, VsAssetRef(k, s));
    Piece(o, VsBareAsset(s));
    Piece(o, VsClipToken(s));
    Piece(o, VsRefKindName(k));
    Piece(o, VsExtOf(s));
    Piece(o, up);
    return o;
}

} // namespace

int main() {
    int bad = 0;
    const int nLines = 60000;
    for (int i = 0; i < nLines; ++i) bad += CheckLine(RandomLine());
    ReportCount("random lines", nLines, bad);

    // The repository's own graphs, line by line.
    if (RepoHere()) {
        long long lines = 0;
        long long fileBad = 0;
        int files = 0;
        for (const char* folder : {"examples", "tests"}) {
            for (const auto& e : std::filesystem::recursive_directory_iterator(RepoRoot() + "/" + folder)) {
                if (!e.is_regular_file() || e.path().extension() != ".okayvs") continue;
                std::string text;
                if (!ReadRepoFile(std::filesystem::relative(e.path(), RepoRoot()).string(), text)) continue;
                ++files;
                size_t a = 0;
                while (a <= text.size()) {
                    size_t b = text.find('\n', a);
                    if (b == std::string::npos) b = text.size();
                    fileBad += CheckLine(text.substr(a, b - a));
                    ++lines;
                    a = b + 1;
                }
            }
        }
        std::printf("repository graphs: %s\n", files >= 5 ? "read" : "too few");
        ReportRepo("repository graph lines", lines, fileBad, 100);
    } else {
        RepoNotHere();
    }

    bad = 0;
    const int nRefs = 40000;
    for (int i = 0; i < nRefs; ++i) {
        const std::string s = RandomRef();
        const int base = int(rnd.Below(10));
        const int kind = rnd.Below(20) == 0 ? -1 : base;
        const std::string got = Out([&](uint8_t* o, uint64_t r) { return okay_vs_refs(P(s), s.size(), kind, o, r); });
        bad += !Same(got == ExpectedRefs(s, kind), "references", s + " kind " + std::to_string(kind));
    }
    ReportCount("references", nRefs, bad);

    std::printf("%s\n", DifferTotal() == 0 ? "identical" : "DIFFERENT");
    return DifferTotal() == 0 ? 0 : 1;
}
