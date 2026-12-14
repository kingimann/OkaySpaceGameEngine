// okay::shaderbundle::CompileCache (ShaderBundle.hpp): the Direct3D 11 renderer's compiled shaders kept between runs. The owner's
// okay_editor_perf.log (2026-11-25, Windows, Direct3D 11) shows the first 3D frame at 7-9 s; the desktop build ran D3DCompile over
// the whole renderer text once per entry point at every start. The bound is the number of compiles: every entry the first start,
// none the next, all again when the HLSL text changes, and a damaged file is compiled again instead of being used. A map stands in
// for the folder and a counter for D3DCompile, so this runs on Linux; the real D3DCompile path is unverified here.
#include "test_framework.hpp"
#include "okay/Render/ShaderBundle.hpp"

#include <filesystem>
#include <map>
#include <string>
#include <vector>

using namespace okay::shaderbundle;

namespace {
struct Folder {
    std::map<std::string, std::vector<unsigned char>> files;
    Bundle::ReadFn Reader() {
        return [this](const std::string& n, std::vector<unsigned char>& out) {
            auto it = files.find(n);
            if (it == files.end()) return false;
            out = it->second;
            return true;
        };
    }
    CompileCache::WriteFn Writer() {
        return [this](const std::string& n, const std::vector<unsigned char>& b) { files[n] = b; return true; };
    }
};

int g_compiles = 0;
bool FakeCompile(const char* entry, const char* profile, std::vector<unsigned char>& out) {
    ++g_compiles;
    const std::string s = std::string("DXBC") + entry + "/" + profile;
    out.assign(s.begin(), s.end());
    return true;
}

// One start of the renderer: it asks for every entry point it uses (the table plus two entries the table does not list).
int Start(Folder& f, const char* hlsl, CompileCache& cache) {
    g_compiles = 0;
    cache.Open(f.Reader(), f.Writer(), hlsl);
    for (const EntryReq& q : Entries()) {
        const std::vector<unsigned char>* b = cache.Get(q.entry, q.profile, FakeCompile);
        CHECK(b && std::string(b->begin(), b->end()) == std::string("DXBC") + q.entry + "/" + q.profile);
    }
    CHECK(cache.Get("PSDofCopy", "ps_4_0", FakeCompile) != nullptr);
    CHECK(cache.Get("PSDofBlur", "ps_4_0", FakeCompile) != nullptr);
    CHECK(cache.Get("PSDofCopy", "ps_4_0", FakeCompile) != nullptr);   // asked twice in one start: compiled once
    return g_compiles;
}
}  // namespace

int main() {
    const int listed = (int)Entries().size();
    RUN_SUITE("compiled once, then read back on every later start");
    {
        Folder f;
        { CompileCache c; CHECK(Start(f, "hlsl text v1", c) == listed + 2); CHECK(c.Hits() == 0); }
        CHECK(f.files.count("shaders.manifest") == 1);
        { CompileCache c; CHECK(Start(f, "hlsl text v1", c) == 2); CHECK(c.Hits() == listed); }   // only the two unlisted entries
        { CompileCache c; CHECK(Start(f, "hlsl text v2", c) == listed + 2); }                    // the renderer changed: all again
        { CompileCache c; CHECK(Start(f, "hlsl text v2", c) == 2); }
    }

    RUN_SUITE("a damaged or missing file is compiled again, never used");
    {
        Folder f;
        { CompileCache c; Start(f, "hlsl", c); }
        f.files[FileNameFor("PSSky")].back() ^= 0x5a;   // an optional entry: only it is compiled again
        { CompileCache c; CHECK(Start(f, "hlsl", c) == 1 + 2); }
        { CompileCache c; CHECK(Start(f, "hlsl", c) == 2); }   // and stored right again
        f.files.erase(FileNameFor("VSMain"));               // a required entry gone: the folder is not trusted, all compiled
        { CompileCache c; CHECK(Start(f, "hlsl", c) == listed + 2); }
        { CompileCache c; CHECK(Start(f, "hlsl", c) == 2); }
    }

    RUN_SUITE("no folder: compiles as before and keeps nothing; a failed compile is not stored");
    {
        CompileCache c;
        g_compiles = 0;
        c.Open(nullptr, nullptr, "hlsl");
        CHECK(c.Get("VSMain", "vs_4_0", FakeCompile) != nullptr && g_compiles == 1);
        CHECK(c.Get("VSMain", "vs_4_0", FakeCompile) != nullptr && g_compiles == 1);
        Folder f;
        CompileCache d;
        d.Open(f.Reader(), f.Writer(), "hlsl");
        CHECK(d.Get("PSMain", "ps_4_0", [](const char*, const char*, std::vector<unsigned char>&) { return false; }) == nullptr);
        CHECK(f.files.empty());
    }

    // TextCache: OkayRenderer's programs and the RHI's stages, keyed by their whole HLSL text (the owner's okay_hang.txt, 2.904.0.925:
    // the editor's first frame sat in D3DCompile for over 5 s at every start). A counter stands in for D3DCompile.
    int textCompiles = 0;
    auto fakeText = [&textCompiles](const std::string& tag) {
        return TextCache::CompileFn([&textCompiles, tag](std::vector<unsigned char>& out, std::string&) {
            ++textCompiles;
            const std::string s = "DXBC" + tag;
            out.assign(s.begin(), s.end());
            return true;
        });
    };
    // One start of OkayRenderer: lit, shadow and a pass, each vertex and pixel (6 compiles when nothing is kept).
    auto startRenderer = [&](TextCache& c, const std::string& version) {
        textCompiles = 0;
        for (const char* prog : {"lit", "shadow", "fxaa"})
            for (const char* prof : {"vs_5_0", "ps_5_0"}) {
                std::vector<unsigned char> out; std::string err;
                const std::string text = std::string("// ") + prog + " " + version;
                CHECK(c.Get(text, "okayshader", "main", prof, 1u << 15, fakeText(text + prof), out, err));
                CHECK(std::string(out.begin(), out.end()) == "DXBC" + text + prof);
            }
        return textCompiles;
    };

    RUN_SUITE("text cache: compiled on the first start only, read back on the next");
    {
        Folder f;
        { TextCache c(f.Reader(), f.Writer()); CHECK(startRenderer(c, "v1") == 6); CHECK(c.Hits() == 0 && c.Compiled() == 6); }
        CHECK(f.files.size() == 6);
        { TextCache c(f.Reader(), f.Writer()); CHECK(startRenderer(c, "v1") == 0); CHECK(c.Hits() == 6); }
        // A changed text (a newer engine, an edited .okayshader) is another entry: compiled, never the old bytecode.
        { TextCache c(f.Reader(), f.Writer()); CHECK(startRenderer(c, "v2") == 6); }
        { TextCache c(f.Reader(), f.Writer()); CHECK(startRenderer(c, "v2") == 0); }
    }

    RUN_SUITE("text cache: the key covers the text, source name, entry point, profile and flags");
    {
        const std::uint64_t k = TextCache::Key("float4 main() : SV_Target { return 1; }", "okayshader", "main", "ps_5_0", 0);
        CHECK(k == TextCache::Key("float4 main() : SV_Target { return 1; }", "okayshader", "main", "ps_5_0", 0));
        CHECK(k != TextCache::Key("float4 main() : SV_Target { return 0; }", "okayshader", "main", "ps_5_0", 0));
        CHECK(k != TextCache::Key("float4 main() : SV_Target { return 1; }", "okaypost", "main", "ps_5_0", 0));
        CHECK(k != TextCache::Key("float4 main() : SV_Target { return 1; }", "okayshader", "PSMain", "ps_5_0", 0));
        CHECK(k != TextCache::Key("float4 main() : SV_Target { return 1; }", "okayshader", "main", "ps_4_0", 0));
        CHECK(k != TextCache::Key("float4 main() : SV_Target { return 1; }", "okayshader", "main", "ps_5_0", 1u << 15));
        // Fields are kept apart: "ab"+"c" is not "a"+"bc".
        CHECK(TextCache::Key("t", "ab", "c", "p", 0) != TextCache::Key("t", "a", "bc", "p", 0));
        CHECK(TextCache::FileName(k).find('/') == std::string::npos && TextCache::FileName(k).find("..") == std::string::npos);
    }

    RUN_SUITE("text cache: a damaged, cut, foreign or non-DXBC file is compiled again, never used");
    {
        const std::vector<unsigned char> code = {'D', 'X', 'B', 'C', 1, 2, 3, 4, 5};
        const std::uint64_t key = TextCache::Key("text", "n", "main", "vs_5_0", 0);
        std::vector<unsigned char> out;
        const std::vector<unsigned char> good = TextCache::Encode(key, code);
        CHECK(TextCache::Decode(good, key, out) && out == code);
        CHECK(!TextCache::Decode(good, key + 1, out) && out.empty());              // another text's entry
        std::vector<unsigned char> bad = good; bad.back() ^= 0x40;
        CHECK(!TextCache::Decode(bad, key, out));                                   // a flipped byte: the hash differs
        bad = good; bad.pop_back();
        CHECK(!TextCache::Decode(bad, key, out));                                   // cut short
        bad = good; bad.push_back(0);
        CHECK(!TextCache::Decode(bad, key, out));                                   // extra bytes
        CHECK(!TextCache::Decode(std::vector<unsigned char>(good.begin(), good.begin() + 10), key, out));   // header only in part
        bad = good; bad[4] = 9;
        CHECK(!TextCache::Decode(bad, key, out));                                   // a newer file version
        const std::vector<unsigned char> notDxbc = {'M', 'Z', 0, 0};
        CHECK(!TextCache::Decode(TextCache::Encode(key, notDxbc), key, out));      // not bytecode at all

        Folder f;
        { TextCache c(f.Reader(), f.Writer()); startRenderer(c, "v1"); }
        f.files.begin()->second[TextCache::kHeader] ^= 0x5a;   // one entry damaged
        { TextCache c(f.Reader(), f.Writer()); CHECK(startRenderer(c, "v1") == 1); CHECK(c.Rejected() == 1); }
        { TextCache c(f.Reader(), f.Writer()); CHECK(startRenderer(c, "v1") == 0); }   // written right again
    }

    RUN_SUITE("text cache: no folder compiles every time; a failed compile is not kept; non-DXBC output is not kept");
    {
        TextCache none;
        CHECK(startRenderer(none, "v1") == 6);
        CHECK(startRenderer(none, "v1") == 6);
        Folder f;
        TextCache c(f.Reader(), f.Writer());
        std::vector<unsigned char> out; std::string err;
        CHECK(!c.Get("bad", "okayshader", "main", "ps_5_0", 0,
                     [](std::vector<unsigned char>&, std::string& e) { e = "error X3000: syntax error"; return false; }, out, err));
        CHECK(err == "error X3000: syntax error" && out.empty() && f.files.empty());
        CHECK(c.Get("odd", "okayshader", "main", "ps_5_0", 0,
                    [](std::vector<unsigned char>& o, std::string&) { o = {'x', 'y', 'z', 'w'}; return true; }, out, err));
        CHECK(f.files.empty());
    }

    RUN_SUITE("text cache: a real folder on disk (FolderReader / FolderWriter), as the editor sets it");
    {
        namespace fs = std::filesystem;
        const fs::path dir = fs::temp_directory_path() / ("okay_text_cache_test_" + std::to_string((unsigned long long)TextCache::Key(__FILE__, __DATE__, __TIME__, "", 0)));
        std::error_code ec;
        fs::remove_all(dir, ec);
        SetTextCacheDir(dir.u8string());
        CHECK(SharedTextCache().HasFolder());
        CHECK(startRenderer(SharedTextCache(), "disk") == 6);
        SetTextCacheDir(dir.u8string());   // the next start of the editor
        CHECK(startRenderer(SharedTextCache(), "disk") == 0);
        CHECK(SharedTextCache().Hits() == 6);
        int tmpLeft = 0;
        for (const auto& e : fs::directory_iterator(dir, ec)) if (e.path().extension() == ".tmp") ++tmpLeft;
        CHECK(tmpLeft == 0);
        SetTextCacheDir(std::string());
        CHECK(!SharedTextCache().HasFolder());
        fs::remove_all(dir, ec);
    }
    TEST_MAIN_RESULT();
}
