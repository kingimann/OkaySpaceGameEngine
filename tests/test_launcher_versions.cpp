// The launcher's Versions logic (launcher/VersionsManager.cpp, launcher/VersionsNet.cpp): the shared version comparison, reading
// versions.json (garbage, missing fields, unknown schema, huge numbers) and the fallback to VERSION.txt / LTS.txt, where a download
// comes from, installing / removing / pruning on a temp folder with an injected downloader (cancel, checksum mismatch, a full disk
// at every step: nothing is ever left half installed), keeping the current editor when the launcher updates, the Latest / LTS
// channel, project badges, "Open with" command lines, the hand-off for `--versions`, and the cancellable curl runner (with a stub
// curl: no network). No window, no sleeping on a clock, nothing outside temp folders.
#include "test_framework.hpp"
#include "VersionsManager.hpp"
#include "VersionsNet.hpp"
#include "UpdaterCore.hpp"   // the self-updater rules: checksum required, stage then swap, reasons
#include "LongPathForm.hpp"   // SysPath / MakeDirs: the test's own file helpers reach the long-path install below on Windows
#include "OfficialGame.hpp"   // the bundled SHA-256 (the same one the launcher checks downloads with)
#include "versions_list_fixture.hpp"
#include "okayinstall/Manifest.hpp"      // the install record OkayInstaller's core keeps for each version
#include "okayinstall/Transaction.hpp"   // HasPending, InspectJournal, SetAsideDamagedJournal (stage 7)
#include "ProjectVersion.hpp"   // okayver::HasOpenChange: a journal that a crash left   // version lists for the Versions page tests (shared with okayui/tests/test_okayui_port_versions.cpp)

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

#if !defined(_WIN32)
#  include <sys/stat.h>
#  include <unistd.h>
#endif

namespace fs = std::filesystem;
using namespace okayversions;

namespace {

struct TempDir {
    fs::path path;
    TempDir() {
        static int n = 0;
        path = fs::temp_directory_path() / ("okay_lver_" + std::to_string(++n) + "_" +
               std::to_string((long long)std::chrono::steady_clock::now().time_since_epoch().count()));
        std::error_code ec;
        fs::remove_all(path, ec);
        fs::create_directories(path, ec);
    }
    // Through okaylongpath's walks, never std::filesystem's: on Windows (MinGW) directory_iterator, recursive_directory_iterator
    // and remove_all list a folder past MAX_PATH as if it were another folder (see LongPathForm.hpp, "folders"), so walking the
    // stage 8 block's 300-character install never ended and the test was killed after 300 s on the Windows test machine.
    ~TempDir() {
        std::error_code ec;
        fs::permissions(okaylongpath::SysPath(path), fs::perms::all, ec);
        okaylongpath::WalkTree(path, [](const okaylongpath::DirEntry& e) {
            std::error_code pe;
            if (!e.link) fs::permissions(okaylongpath::SysPath(e.path), fs::perms::all, pe);
            return true;
        }, ec);
        okaylongpath::RemoveAll(path, ec);
    }
};

// launcher.cfg: `s` written by WriteSettings and read back line by line with ApplySettingLine (every line must be one of ours).
Settings RoundTrip(const Settings& s) {
    std::ostringstream out;
    WriteSettings(s, out);
    Settings back;
    std::istringstream in(out.str());
    std::string line;
    while (std::getline(in, line)) { const auto eq = line.find('='); CHECK(eq != std::string::npos && ApplySettingLine(back, line.substr(0, eq), line.substr(eq + 1))); }
    return back;
}

// The test's own file helpers go through SysPath as the launcher's code does: the stage 8 block puts the launcher in a folder
// of more than 300 characters, which plain create_directories / ofstream cannot reach on Windows (the fake launcher was never
// written there, so every check of that block failed on the Windows test machine). Elsewhere SysPath is the path itself.
void Put(const fs::path& p, const std::string& text) {
    std::error_code ec;
    okaylongpath::MakeDirs(p.parent_path(), ec);
    std::ofstream(okaylongpath::SysPath(p), std::ios::binary | std::ios::trunc) << text;
}
std::string Get(const fs::path& p) {
    std::ifstream in(okaylongpath::SysPath(p), std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}
std::string Sha(const std::string& s) { return okay::account::detail::Sha256Hex(s); }
bool Has(const std::string& hay, const std::string& needle) { return hay.find(needle) != std::string::npos; }

/// Every file and folder under `root` with its size (a content hash for files): two snapshots are equal when nothing changed.
std::map<std::string, std::string> Snapshot(const fs::path& root) {
    std::map<std::string, std::string> out;
    std::error_code ec;
    okaylongpath::WalkTree(root, [&](const okaylongpath::DirEntry& e) {
        out[e.path.lexically_relative(root).generic_string()] = e.directory ? "<dir>" : Sha(Get(e.path));
        return true;
    }, ec);
    return out;
}
// (These walks go through okaylongpath too, for the same reason as TempDir's.)
bool NoScratch(const fs::path& launcherDir) {
    std::error_code ec;
    std::vector<okaylongpath::DirEntry> entries;
    okaylongpath::ListDir(okayver::VersionsDir(launcherDir), entries, ec);
    for (const okaylongpath::DirEntry& e : entries) {
        const std::string n = e.path.filename().string();
        if (n.rfind(".partial-", 0) == 0 || n.rfind(".removing-", 0) == 0) return false;
    }
    return true;
}
bool NoPartFiles(const fs::path& root) {
    std::error_code ec;
    bool none = true;
    okaylongpath::WalkTree(root, [&](const okaylongpath::DirEntry& e) { if (e.path.extension() == ".part") none = false; return none; }, ec);
    return none;
}

// ---- a fake release ------------------------------------------------------------------------------------------------------

std::string Body(const std::string& ver, const std::string& file) { return "MZ fake " + file + " v" + ver + std::string(700 + ver.size() * 3 + file.size(), 'x'); }
std::string EditorOf(const std::string& ver) { return Body(ver, "OkayEngine.exe"); }

std::string FileJson(const std::string& ver, const char* file) {
    const std::string b = Body(ver, file);
    return std::string("\"") + file + "\": {\"size\": " + std::to_string(b.size()) + ", \"sha256\": \"" + Sha(b) + "\"}";
}
std::string EntryJson(const std::string& ver, const char* channel, bool inBucket, bool withSdl = false) {
    std::string s = "{\"version\": \"" + ver + "\", \"channel\": \"" + channel + "\", \"date\": \"2026-11-10\", \"inBucket\": " +
                    (inBucket ? "true" : "false") + ", \"files\": {" + FileJson(ver, "OkayEngine.exe") + ", " + FileJson(ver, "OkaySpacePlayer.exe") + ", " +
                    FileJson(ver, "OkaySpace.exe");
    if (withSdl) s += ", " + FileJson(ver, "SDL2.dll");
    return s + "}}";
}
const char* kBucket = "https://example.test/storage/v1/object/public/releases/";
const char* kArchive = "https://github.example/o/r/releases/download/v{version}/{file}";

std::string IndexJson(const std::vector<std::string>& entries, const std::string& latest, const std::string& lts) {
    std::string s = "{\"schema\": 1, \"latest\": \"" + latest + "\", \"lts\": \"" + lts + "\", \"archive\": \"" + kArchive +
                    "\", \"bucketPath\": \"v{version}/{file}\", \"versions\": [";
    for (std::size_t i = 0; i < entries.size(); ++i) s += (i ? ", " : "") + entries[i];
    return s + "]}";
}

/// What the "server" has: url -> bytes. The downloader writes in two chunks and tells the caller after each.
struct Server {
    std::map<std::string, std::string> files;
    std::vector<std::string> requested;
    int cancelAfterChunks = -1;       // call `cancel` after this many chunks in total
    int chunks = 0;
    bool diskFullOnNth = false;
    int nth = 0, failNth = -1;
    void AddRelease(const std::string& ver, bool bucket, bool archive, bool withSdl = false) {
        for (const char* f : {"OkayEngine.exe", "OkaySpacePlayer.exe", "SDL2.dll"}) {
            if (std::string(f) == "SDL2.dll" && !withSdl) continue;
            if (bucket) files[kBucket + std::string("v") + ver + "/" + f] = Body(ver, f);
            if (archive) files["https://github.example/o/r/releases/download/v" + ver + "/" + f] = Body(ver, f);
        }
    }
    Server Clone() const { Server c; c.files = files; return c; }      // the same files, fresh counters
    DownloadFn Fn(std::function<bool()> cancel = {}) {
        return [this, cancel](const std::string& url, const fs::path& dest, std::uint64_t maxBytes,
                              const std::function<void(std::uint64_t)>& onBytes, const std::function<bool()>& cancelled) {
            DownloadResult r;
            requested.push_back(url);
            if (nth++ == failNth) { r.status = diskFullOnNth ? DownloadStatus::DiskFull : DownloadStatus::Failed; r.error = "boom"; return r; }
            const auto it = files.find(url);
            if (it == files.end()) { r.error = "404"; return r; }
            const std::string& body = it->second;
            if (body.size() > maxBytes) { r.error = "too big"; return r; }
            const std::size_t half = body.size() / 2;
            std::ofstream out(okaylongpath::SysPath(dest), std::ios::binary | std::ios::trunc);   // (the real download does the same)
            out.write(body.data(), (std::streamsize)half);
            out.flush();
            onBytes(half);
            ++chunks;
            if ((cancelAfterChunks >= 0 && chunks > cancelAfterChunks) || cancelled()) { r.status = DownloadStatus::Cancelled; return r; }
            out.write(body.data() + half, (std::streamsize)(body.size() - half));
            out.flush();
            onBytes(body.size());
            r.status = DownloadStatus::Ok;
            return r;
        };
    }
};

IO MakeIO(Server& s) {
    IO io;
    io.download = s.Fn();
    io.availableSpace = [](const fs::path&, std::error_code& ec) { ec.clear(); return (std::uintmax_t)64 * 1024 * kMiB; };
    return io;
}

/// A launcher folder with a current install (the running version) in Tools/.
fs::path MakeLauncher(const fs::path& root, const std::string& ver, bool withSdl = true) {
    fs::path dir = root / "Okay Space L\xC3\xA4uncher \xE6\x97\xA5\xE6\x9C\xAC";   // spaces and unicode
    Put(dir / "Tools" / okayver::EditorExeName(), EditorOf(ver));
    Put(dir / "Tools" / "OkaySpacePlayer.exe", Body(ver, "OkaySpacePlayer.exe"));
    if (withSdl) Put(dir / "Tools" / "SDL2.dll", Body("sdl", "SDL2.dll"));
    Put(dir / "OkaySpace.exe", Body(ver, "OkaySpace.exe"));
    return dir;
}

/// The Install plan for `ver` out of `index`, with the launcher's own SDL2.dll as the local copy.
InstallPlan PlanFor(const Index& idx, const std::string& ver, const fs::path& launcher, bool bucket = true) {
    return PlanInstall(idx, ver, bucket ? kBucket : "", launcher / "Tools" / "SDL2.dll", true);
}

/// versions.json with 2.850.1 (LTS) and 2.850.0, and a server that has both in the bucket only (one address per file).
struct TwoReleases {
    Index idx;
    Server srv;
};
TwoReleases MakeTwoReleases() {
    TwoReleases r;
    r.idx = ParseIndex(IndexJson({EntryJson("2.850.1", "lts", true), EntryJson("2.850.0", "latest", true)}, "2.856.0", "2.850.1"));
    r.srv.AddRelease("2.850.1", true, false);
    r.srv.AddRelease("2.850.0", true, false);
    return r;
}

bool Complete(const fs::path& launcher, const std::string& ver) {
    const fs::path tools = okayver::VersionsDir(launcher) / ver / "Tools";
    return okayver::IsInstalled(launcher, ver) && fs::is_regular_file(okaylongpath::SysPath(tools / "OkaySpacePlayer.exe")) &&
           fs::is_regular_file(okaylongpath::SysPath(tools / "SDL2.dll")) &&
           Get(tools / okayver::EditorExeName()) == EditorOf(ver) && Get(tools / "OkaySpacePlayer.exe") == Body(ver, "OkaySpacePlayer.exe");
}

// The old launcher's own comparison, kept here as the reference for "behaviour for every current caller".
int OldCompareVersions(const std::string& a, const std::string& b) {
    auto parse = [](const std::string& s) {
        std::vector<int> v; std::stringstream ss(s); std::string tok;
        while (std::getline(ss, tok, '.')) { int n = 0; try { n = std::stoi(tok); } catch (...) { n = 0; } v.push_back(n); }
        return v;
    };
    std::vector<int> va = parse(a), vb = parse(b);
    std::size_t n = std::max(va.size(), vb.size());
    for (std::size_t i = 0; i < n; ++i) {
        int x = i < va.size() ? va[i] : 0, y = i < vb.size() ? vb[i] : 0;
        if (x != y) return x < y ? -1 : 1;
    }
    return 0;
}

}  // namespace

int main() {
    RUN_SUITE("launcher_versions");

    // ---- the shared comparison replaces the launcher's own --------------------------------------------------------------------
    TEST_STEP("the shared comparison replaces the launcher's own");
    {
        // Every value the launcher compares: published versions (VERSION.txt, LTS.txt: digits and dots), the compiled version, and "dev".
        const std::vector<std::string> shapes = {"2.855.0", "2.855", "2", "2.9.0", "2.10.0", "2.850.1", "2.850.10", "2.850.2", "1.5.0", "1.05", "0.0.0", "10.0.1",
                                                 "2.855.0.0", "2.855.0.1", "2026.10.24.1", "123456789.1", "dev", ""};
        for (const std::string& a : shapes)
            for (const std::string& b : shapes) {
                // One deliberate difference: "0.0.0" used to equal text that is no version ("dev", ""); a real version is now newer than that.
                const bool zeroVsText = (a == "0.0.0" && (b == "dev" || b.empty())) || (b == "0.0.0" && (a == "dev" || a.empty()));
                if (zeroVsText) { CHECK(okayver::CompareVersions(a, b) != 0); continue; }
                CHECK(okayver::CompareVersions(a, b) == OldCompareVersions(a, b));
            }
        CHECK(okayver::CompareVersions("2.855.0", "dev") == 1 && okayver::CompareVersions("dev", "2.855.0") == -1 && okayver::CompareVersions("dev", "dev") == 0);
        // Callers that strip a leading "v" (the What's New history) and callers that compare VERSION.txt text with a trailing newline.
        CHECK(okayver::CompareVersions("2.855.0\r\n", "2.855.0") == 0 && okayver::CompareVersions(" 2.856.0 ", "2.855.0") == 1);
        // A deliberate difference: a number too big for an int was 0 before; now it is just a big number (never an exception, never wrong sign).
        CHECK(okayver::CompareVersions("99999999999.1", "2.0") == 1);
        CHECK(okayver::CompareVersions("2.855.0-rc1", "2.855.0") == 0);
    }

    // ---- versions.json ---------------------------------------------------------------------------------------------------------
    TEST_STEP("versions.json");
    {
        const std::string json = IndexJson({EntryJson("2.850.1", "lts", true), EntryJson("2.856.0", "latest", true), EntryJson("2.855.0", "latest", false)}, "2.856.0", "2.850.1");
        const Index idx = ParseIndex(json);
        CHECK(idx.ok && idx.schema == 1 && idx.error.empty() && !idx.fallback);
        CHECK(idx.latest == "2.856.0" && idx.lts == "2.850.1");
        CHECK(idx.versions.size() == 3 && idx.versions[0].version == "2.856.0" && idx.versions[1].version == "2.855.0" && idx.versions[2].version == "2.850.1");   // sorted, newest first
        CHECK(idx.bucketPath == "v{version}/{file}");   // (the index's GitHub "archive" field is ignored: nothing is ever downloaded from GitHub)
        const Entry* e = idx.Find("v2.850.1");
        CHECK(e && e->channel == "lts" && e->inBucket && e->date == "2026-11-10" && e->files.size() == 3);
        CHECK(e && e->files.at("OkayEngine.exe").size == EditorOf("2.850.1").size() && e->files.at("OkayEngine.exe").sha256 == Sha(EditorOf("2.850.1")));
        CHECK(idx.Find("2.855") && !idx.Find("2.855")->inBucket && !idx.Find("9.9.9") && !idx.Find("junk") && !idx.Find(""));
        CHECK(ParseIndex("\xEF\xBB\xBF" + json).ok);                                  // a BOM
        CHECK(ParseIndex(json + "\n\n").ok);

        // Garbage never throws and always says why.
        for (const char* bad : {"", " ", "garbage", "[]", "null", "42", "\"x\"", "{", "{\"schema\": 1", "{\"schema\": 1,}", "{'schema': 1}", "{\"schema\": 1} trailing",
                                "\xFF\xFE\x00\x01", "<html>404 Not Found</html>", "{\"schema\":", "{\"schema\": [1]}"}) {
            const Index g = ParseIndex(std::string_view(bad, std::strlen(bad)));
            CHECK(!g.ok && !g.error.empty() && g.versions.empty());
        }
        CHECK(!ParseIndex(std::string("{\"schema\": 1, \"versions\": [") + std::string(4 * 1024 * 1024 + 1, ' ') + "]}").ok);   // far too big
        std::string deep = "{\"schema\": 1, \"x\": ";
        for (int i = 0; i < 100; ++i) deep += "[";
        CHECK(!ParseIndex(deep).ok);                                                  // nesting is limited, not recursed to the end

        // Schema: only exactly 1.
        CHECK(!ParseIndex("{\"versions\": []}").ok);
        for (const char* s : {"0", "2", "3", "-1", "1.0", "1e0", "\"1\"", "true", "null", "99999999999999999999", "1e30", "18446744073709551616"}) {
            const Index g = ParseIndex(std::string("{\"schema\": ") + s + ", \"latest\": \"2.856.0\", \"versions\": []}");
            CHECK(!g.ok && !g.error.empty());
        }
        CHECK(Has(ParseIndex("{\"schema\": 2, \"versions\": []}").error, "format 2") && Has(ParseIndex("{\"schema\": 2, \"versions\": []}").error, "Update the launcher"));
        CHECK(ParseIndex("{\"schema\": 1}").ok && ParseIndex("{\"schema\": 1, \"versions\": []}").versions.empty());   // no versions yet is fine

        // Unknown extra fields are ignored; what it can't use is skipped, the rest stays.
        const std::string odd = "{\"schema\": 1, \"future\": {\"a\": [1, 2, {\"b\": null}]}, \"latest\": \"2.856.0\", \"lts\": \"dev\", \"versions\": ["
                                "7, null, \"x\", [], {}, {\"version\": 5}, {\"version\": \"nope\"}, {\"version\": \"\"}, {\"version\": \"dev\"}, {\"version\": \"v2.856.0\"}, "
                                "{\"version\": \"2.856.0-evil\"}, {\"version\": \"2.856.0 (x)\"}, "
                                "{\"version\": \"2.856.0\", \"channel\": \"banana\", \"date\": \"2026-11-10\", \"extra\": 1, \"inBucket\": \"yes\", \"files\": {"
                                "\"OkayEngine.exe\": {\"size\": 10, \"sha256\": \"" + std::string(64, 'A') + "\", \"future\": true}, "
                                "\"../evil\": {\"size\": 10}, \"a/b.exe\": {\"size\": 10}, \"\": {\"size\": 10}, \"x y.exe\": {\"size\": 10}, "
                                "\"neg.exe\": {\"size\": -5}, \"huge.exe\": {\"size\": 1e30}, \"big.exe\": {\"size\": 99999999999999}, \"zero.exe\": {\"size\": 0}, "
                                "\"str.exe\": {\"size\": \"10\"}, \"frac.exe\": {\"size\": 10.5}, \"nosize.exe\": {\"sha256\": \"" + std::string(64, 'b') + "\"}, "
                                "\"badsha.exe\": {\"size\": 10, \"sha256\": \"xyz\"}, \"notobj.exe\": 5, "
                                "\"Player.exe\": {\"size\": 20}}}, "
                                "{\"version\": \"2.856.0\", \"channel\": \"lts\"}, "                       // a duplicate: the first one stays
                                "{\"version\": \"2.850.1\", \"channel\": \"lts\", \"files\": 7}]}";
        const Index o = ParseIndex(odd);
        CHECK(o.ok && o.versions.size() == 2 && o.versions[0].version == "2.856.0" && o.versions[1].version == "2.850.1");
        CHECK(o.latest == "2.856.0" && o.lts == "2.850.1");                              // "dev" is no head: the lts head is derived from the entries
        const Entry* oe = o.Find("2.856.0");
        CHECK(oe && oe->channel == "" && !oe->inBucket && oe->date == "2026-11-10");
        CHECK(oe && oe->files.size() == 3 && oe->files.count("OkayEngine.exe") && oe->files.count("badsha.exe") && oe->files.count("Player.exe"));
        CHECK(oe && !oe->files.count("big.exe") && !oe->files.count("frac.exe") && !oe->files.count("nosize.exe") && !oe->files.count("notobj.exe"));
        CHECK(oe && oe->files.at("OkayEngine.exe").sha256 == std::string(64, 'a'));      // upper-case hex is lowered
        CHECK(oe && oe->files.at("Player.exe").sha256.empty() && oe->files.at("Player.exe").size == 20);
        CHECK(oe && !oe->files.count("../evil") && !oe->files.count("neg.exe") && !oe->files.count("huge.exe") && !oe->files.count("zero.exe") && !oe->files.count("str.exe"));
        CHECK(oe && oe->files.count("badsha.exe") == 1 && oe->files.at("badsha.exe").sha256.empty());   // a bad checksum is dropped from the entry, the size alone stays

        // Templates cannot leave their place.
        auto withTemplates = [&](const std::string& archive, const std::string& bucketPath) {
            return ParseIndex("{\"schema\": 1, \"archive\": \"" + archive + "\", \"bucketPath\": \"" + bucketPath + "\", \"versions\": []}");
        };
        CHECK(withTemplates("https://x.example/{file}", "v{version}/{file}").ok);   // an archive pattern is read past (and never used)
        for (const char* bp : {"../{file}", "v{version}/../../{file}", "/abs/{file}", "https://evil.example/{file}", "v{version}/nofile", "v{version}/{file} x"})
            CHECK(withTemplates("https://x.example/{file}", bp).bucketPath == "v{version}/{file}");                   // falls back to the default
        CHECK(withTemplates("https://x.example/{file}", "bucket/{version}/{file}").bucketPath == "bucket/{version}/{file}");

        // Many entries are capped, not trusted.
        std::string many = "{\"schema\": 1, \"versions\": [";
        for (int i = 0; i < 700; ++i) many += std::string(i ? "," : "") + "{\"version\": \"2." + std::to_string(i + 1) + ".0\"}";
        CHECK(ParseIndex(many + "]}").versions.size() == kMaxIndexVersions);

        CHECK(ExpandTemplate("v{version}/{file}", "2.850.1", "OkayEngine.exe") == "v2.850.1/OkayEngine.exe");
        CHECK(ExpandTemplate("{file}{file}{version}{x}", "1.0.0", "a") == "aa1.0.0{x}");
        CHECK(IsSafeFileName("OkayEngine.exe") && IsSafeFileName("SDL2.dll") && !IsSafeFileName("") && !IsSafeFileName("..") && !IsSafeFileName(".") &&
              !IsSafeFileName("a/b") && !IsSafeFileName("a\\b") && !IsSafeFileName("a b") && !IsSafeFileName(std::string(65, 'a')));
        CHECK(IsAcceptableUrl("https://x.example/a/b.exe") && IsAcceptableUrl("http://127.0.0.1:8080/x") && IsAcceptableUrl("http://localhost/x"));
        CHECK(!IsAcceptableUrl("http://x.example/a") && !IsAcceptableUrl("ftp://x.example/a") && !IsAcceptableUrl("file:///etc/passwd") &&
              !IsAcceptableUrl("https://x.example/a b") && !IsAcceptableUrl("https://x.example/\"") && !IsAcceptableUrl("https://x.example/\x01") &&
              !IsAcceptableUrl("https://x.example/\xC3\xA4") && !IsAcceptableUrl("https://x.example/$(id)") && !IsAcceptableUrl("https://x.example/a*b") && !IsAcceptableUrl("") && !IsAcceptableUrl("https://") && !IsAcceptableUrl("https://x.example/`x`"));
    }

    // ---- no versions.json: VERSION.txt / LTS.txt ------------------------------------------------------------------------------
    TEST_STEP("no versions.json: VERSION.txt / LTS.txt");
    {
        CHECK(ParseVersionTxt("2.856.0\n") == "2.856.0" && ParseVersionTxt("  2.850.1 \r\n") == "2.850.1" && ParseVersionTxt("\n\n2.856\n") == "2.856.0" &&
              ParseVersionTxt("\xEF\xBB\xBF" "2.856.0") == "2.856.0");
        const std::string longText(100, '1');
        for (const char* bad : {"", "\n", "dev", "garbage", "2", "v2.856.0", "2.856.0-rc1", "2.856.0 extra", "<html>", "2..3", ".5", longText.c_str(), "1.2.x"})
            CHECK(ParseVersionTxt(bad).empty());
        const Index f = FallbackIndex("2.856.0\n", "2.850.1\n", true);
        CHECK(f.ok && f.fallback && f.latest == "2.856.0" && f.lts == "2.850.1" && f.versions.size() == 2 && f.versions[0].version == "2.856.0");
        CHECK(f.versions[0].files.empty() && f.versions[0].inBucket && f.versions[0].channel == "latest" && f.versions[1].channel == "lts");
        CHECK(FallbackIndex("2.856.0\n", "", true).versions.size() == 1 && FallbackIndex("2.856.0\n", "2.856.0", true).versions.size() == 1);
        CHECK(!FallbackIndex("", "", true).ok && !FallbackIndex("garbage", "<html>", true).ok && !FallbackIndex("garbage", "", true).error.empty());
        CHECK(!FallbackIndex("2.856.0", "", false).versions[0].inBucket);                 // no bucket to use

        // PickHighlight: what `--versions <ver>` selects.
        const Index idx = ParseIndex(IndexJson({EntryJson("2.856.0", "latest", true), EntryJson("2.850.1", "lts", true), EntryJson("2.850.0", "latest", false)}, "2.856.0", "2.850.1"));
        CHECK(PickHighlight(idx, "2.850.0") == "2.850.0" && PickHighlight(idx, "v2.856.0") == "2.856.0");
        CHECK(PickHighlight(idx, "2.850.7") == "2.850.1");                                           // not listed: the LTS head of that line
        CHECK(PickHighlight(idx, "2.856.3") == "2.856.0");                                           // not listed: the newest of the line
        CHECK(PickHighlight(idx, "2.700.0").empty() && PickHighlight(idx, "").empty() && PickHighlight(idx, "junk").empty() && PickHighlight(Index{}, "2.850.0").empty());
    }

    // ---- finding out what exists (versions.json, then the small text files) ------------------------------------------------------------
    TEST_STEP("finding out what exists (versions.json, then the small text files)");
    {
        const std::string json = IndexJson({EntryJson("2.856.0", "latest", true), EntryJson("2.850.1", "lts", true)}, "2.856.0", "2.850.1");
        std::map<std::string, std::string> web;
        std::vector<std::string> asked;
        FetchTextFn fetch = [&](const std::string& url, std::string& out) { asked.push_back(url); const auto it = web.find(url); if (it == web.end()) return false; out = it->second; return true; };
        Sources src;
        src.bucketBase = "https://example.test/storage/v1/object/public/releases";      // no trailing slash: added
        const std::string B = "https://example.test/storage/v1/object/public/releases/";

        // A good index, in step with the text files: used as it is.
        web[B + "versions.json"] = json;
        web[B + "VERSION.txt"] = "2.856.0\n";
        web[B + "LTS.txt"] = "2.850.1\n";
        Index idx = LoadIndex(src, fetch);
        CHECK(idx.ok && !idx.fallback && idx.note.empty() && idx.latest == "2.856.0" && idx.lts == "2.850.1" && idx.versions.size() == 2 && idx.versions[0].files.size() == 3);
        CHECK(asked[0] == B + "versions.json");
        // The index lags (written last, and a failure there only warns): the newer head from VERSION.txt / LTS.txt is added, unchecked.
        web[B + "VERSION.txt"] = "2.857.0\n";
        web[B + "LTS.txt"] = "2.850.2\n";
        idx = LoadIndex(src, fetch);
        CHECK(idx.ok && idx.latest == "2.857.0" && idx.lts == "2.850.2" && idx.versions.size() == 4 && idx.versions[0].version == "2.857.0" && idx.versions[0].files.empty() &&
              idx.Find("2.850.2") && idx.Find("2.850.2")->channel == "lts" && idx.Find("2.856.0")->files.size() == 3);
        web[B + "VERSION.txt"] = "2.800.0\n";                                           // an older text file never lowers a head
        web.erase(B + "LTS.txt");
        idx = LoadIndex(src, fetch);
        CHECK(idx.ok && idx.latest == "2.856.0" && idx.lts == "2.850.1" && idx.versions.size() == 2);
        // Only the bucket is ever asked: never a GitHub address (owner decision 2026-11-20).
        for (const std::string& u : asked) CHECK(u.rfind(B, 0) == 0 && !IsGitHubUrl(u));
        // No usable index: garbage, a newer schema, a 404 page, nothing at all.
        for (const char* bad : {"garbage", "{\"schema\": 2, \"versions\": []}", "<html>Not Found</html>", ""}) {
            web[B + "versions.json"] = bad;
            if (!*bad) web.erase(B + "versions.json");
            web[B + "VERSION.txt"] = "2.856.0\n";
            web[B + "LTS.txt"] = "2.850.1\n";
            idx = LoadIndex(src, fetch);
            CHECK(idx.ok && idx.fallback && idx.latest == "2.856.0" && idx.lts == "2.850.1" && idx.versions.size() == 2 && idx.versions[0].files.empty() && idx.versions[0].inBucket);
            CHECK(Has(idx.note, "can't be checked automatically") && Has(idx.note, "Only the newest"));
            if (std::string(bad) == "{\"schema\": 2, \"versions\": []}") CHECK(Has(idx.note, "format 2"));
        }
        // No bucket at all (no update server built in): a clear error, nothing fetched from anywhere (never a silent "nothing to install").
        Sources noBucket = src;
        noBucket.bucketBase.clear();
        asked.clear();
        idx = LoadIndex(noBucket, fetch);
        CHECK(!idx.ok && idx.error == kNoUpdateServer && idx.versions.empty() && asked.empty());
        noBucket.bucketBase = "http://evil.example/";                                       // a bucket that is not https is not used
        idx = LoadIndex(noBucket, fetch);
        CHECK(!idx.ok && idx.error == kNoUpdateServer && asked.empty());
        // Nothing reachable: not ok, with the words to show.
        web.clear();
        idx = LoadIndex(src, fetch);
        CHECK(!idx.ok && Has(idx.error, "Couldn't reach") && idx.versions.empty());
        CHECK(!LoadIndex(src, FetchTextFn{}).ok && !LoadIndex(Sources{}, fetch).ok);
        // A body that is far too big is not read.
        web[B + "versions.json"] = std::string(kMaxIndexBytes + 1, ' ');
        CHECK(!LoadIndex(src, fetch).ok);
        // Text files that are no versions are ignored.
        web.clear();
        web[B + "VERSION.txt"] = "<html>oops</html>";
        idx = LoadIndex(src, fetch);
        CHECK(!idx.ok && Has(idx.error, "Couldn't reach"));
    }

    // ---- the one place updates come from: the releases bucket, never GitHub (owner decision 2026-11-20) --------------------------
    TEST_STEP("the one place updates come from: the releases bucket, never GitHub (owner decision 2026-11-20)");
    {
        const std::string B = "https://abc123.supabase.co/storage/v1/object/public/releases/";
        CHECK(ReleasesBucketBase("", "https://abc123.supabase.co") == B && ReleasesBucketBase("", "https://abc123.supabase.co///") == B);
        CHECK(ReleasesBucketBase("https://other.supabase.co", "https://abc123.supabase.co") == "https://other.supabase.co/storage/v1/object/public/releases/");   // the override wins
        CHECK(ReleasesBucketBase("http://127.0.0.1:9000", "").rfind("http://127.0.0.1:9000/", 0) == 0);                   // the local test server
        CHECK(ReleasesBucketBase("", "").empty() && ReleasesBucketBase("", "http://abc.supabase.co").empty() && ReleasesBucketBase("", "junk").empty());
        CHECK(ReleasesBucketBase("", "https://github.com/o/r").empty() && ReleasesBucketBase("https://api.github.com", "").empty() &&
              ReleasesBucketBase("", "https://raw.githubusercontent.com/o/r").empty());                                   // never GitHub, even by mistake
        CHECK(IsGitHubUrl("https://github.com/o/r/releases/latest/download/VERSION.txt") && IsGitHubUrl("https://API.GitHub.com/repos/x") &&
              IsGitHubUrl("https://raw.githubusercontent.com/x") && IsGitHubUrl("https://objects.githubusercontent.com/x") && IsGitHubUrl("github.com/x") &&
              IsGitHubUrl("https://user@github.com:443/x") && IsGitHubUrl("https://o.github.io/x"));
        // Every GitHub host and mirror (rule 19b): downloads, the container registry, its assets, jsDelivr's GitHub route.
        CHECK(IsGitHubUrl("https://codeload.github.com/o/r/zip/main") && IsGitHubUrl("https://ghcr.io/o/img") && IsGitHubUrl("https://github.githubassets.com/x") &&
              IsGitHubUrl("https://GITHUB.COM./x") && IsGitHubUrl("https://cdn.jsdelivr.net/gh/o/r@1/x.png") && IsGitHubUrl("https://fastly.jsdelivr.net/gh/o/r/x") &&
              IsGitHubUrl("https://github.com?x") && IsGitHubUrl("https://github.com#x"));
        CHECK(!IsGitHubUrl("https://cdn.jsdelivr.net/npm/emoji-datasource@15.1.2/emoji.json") && !IsGitHubUrl("https://notghcr.io/x") &&
              !IsGitHubUrl("https://x.com/gh/o") && !IsGitHubUrl("https://x.com/?u=ghcr.io"));
        CHECK(!IsGitHubUrl(B) && !IsGitHubUrl("https://github.example/x") && !IsGitHubUrl("https://notgithub.com/x") && !IsGitHubUrl("https://x.com/?u=github.com"));

        std::map<std::string, std::string> web;
        std::vector<std::string> asked;
        FetchTextFn fetch = [&](const std::string& url, std::string& out) { asked.push_back(url); const auto it = web.find(url); if (it == web.end()) return false; out = it->second; return true; };
        // No bucket built in: a clear error, never a silent "up to date", and nothing is fetched (from GitHub or anywhere).
        LatestRelease r = ResolveLatestRelease("", fetch);
        CHECK(r.version.empty() && r.base.empty() && r.error == kNoUpdateServer && asked.empty());
        CHECK(ResolveLatestRelease("https://github.com/o/r/releases/latest/download/", fetch).error == kNoUpdateServer && asked.empty());
        // Unreachable: "offline?", not "no server".
        r = ResolveLatestRelease(B, fetch);
        CHECK(r.version.empty() && Has(r.error, "offline") && asked.size() == 1 && asked[0] == B + "VERSION.txt");
        // The bucket answers: its version, its folder, nothing else asked.
        web[B + "VERSION.txt"] = "2.894.0\n";
        asked.clear();
        r = ResolveLatestRelease("https://abc123.supabase.co/storage/v1/object/public/releases", fetch);   // (no trailing slash: added)
        CHECK(r.version == "2.894.0" && r.base == B + "v2.894.0/" && r.error.empty() && asked.size() == 1 && !IsGitHubUrl(asked[0]));
        // A test build (four numbers) or garbage in VERSION.txt is never "the newest release".
        web[B + "VERSION.txt"] = "2.894.0.12\n";
        CHECK(ResolveLatestRelease(B, fetch).version.empty() && !ResolveLatestRelease(B, fetch).error.empty());
        web[B + "VERSION.txt"] = "<html>Not Found</html>";
        CHECK(ResolveLatestRelease(B, fetch).version.empty());
        CHECK(ResolveLatestRelease(B, FetchTextFn{}).version.empty());
    }

    // ---- where a download comes from ------------------------------------------------------------------------------------------
    TEST_STEP("where a download comes from");
    {
        TempDir t;
        const fs::path launcher = MakeLauncher(t.path, "2.856.0");
        const Index idx = ParseIndex(IndexJson({EntryJson("2.856.0", "latest", true), EntryJson("2.850.1", "lts", true), EntryJson("2.800.0", "latest", false)}, "2.856.0", "2.850.1"));

        InstallPlan p = PlanFor(idx, "2.850.1", launcher);
        CHECK(p.ok && p.version == "2.850.1" && p.files.size() == 3);
        CHECK(p.files[0].asset == Asset::Editor && p.files[0].indexName == "OkayEngine.exe" && p.files[0].diskName == okayver::EditorExeName());
        CHECK(p.files[0].urls.size() == 1 && p.files[0].urls[0] == std::string(kBucket) + "v2.850.1/OkayEngine.exe");   // the bucket only (the index's GitHub pattern is ignored)
        CHECK(p.files[0].verified && p.files[0].sha256 == Sha(EditorOf("2.850.1")) && p.files[0].size == EditorOf("2.850.1").size());
        CHECK(p.files[2].asset == Asset::Sdl && p.files[2].localCopy == launcher / "Tools" / "SDL2.dll" && p.files[2].verified && p.files[2].urls.empty());   // not in the index: the launcher's own copy
        CHECK(p.totalBytes() == EditorOf("2.850.1").size() + Body("2.850.1", "OkaySpacePlayer.exe").size() + Body("sdl", "SDL2.dll").size());

        const InstallPlan old = PlanFor(idx, "2.800.0", launcher);                                    // not in the bucket: it can't be downloaded (GitHub is never used)
        CHECK(!old.ok && old.files.empty() && Has(old.error, "not on the OkaySpace download server") && Has(old.error, "can't be downloaded"));
        const InstallPlan nobucket = PlanFor(idx, "2.850.1", launcher, false);                        // no bucket at all (no update server built in)
        CHECK(!nobucket.ok && Has(nobucket.error, "no update server"));
        const InstallPlan slash = PlanInstall(idx, "2.850.1", "https://example.test/releases", launcher / "Tools" / "SDL2.dll", true);   // base without its slash
        CHECK(slash.ok && slash.files[0].urls[0] == "https://example.test/releases/v2.850.1/OkayEngine.exe");

        for (const PlanFile& f : p.files) for (const std::string& u : f.urls) CHECK(!IsGitHubUrl(u));

        CHECK(!PlanFor(idx, "9.9.9", launcher).ok && Has(PlanFor(idx, "9.9.9", launcher).error, "not in the version list"));
        CHECK(!PlanFor(idx, "junk", launcher).ok && !PlanFor(idx, "", launcher).ok && !PlanFor(idx, "../2.850.1", launcher).ok && !PlanFor(Index{}, "2.850.1", launcher).ok);
        CHECK(!PlanInstall(idx, "2.850.1", kBucket, t.path / "nowhere" / "SDL2.dll", true).ok);        // SDL2.dll needed and nowhere to get it
        const InstallPlan nosdl = PlanInstall(idx, "2.850.1", kBucket, t.path / "nowhere" / "SDL2.dll", false);
        CHECK(nosdl.ok && nosdl.files.size() == 2);                                                     // elsewhere the system's SDL is used

        // A head that the index has no entry for (versions.json is written last and can lag): REFUSED, never planned without checksums.
        Index lag = idx;
        lag.latest = "2.857.0";
        const InstallPlan lp = PlanFor(lag, "2.857.0", launcher);
        CHECK(!lp.ok && lp.files.empty() && Has(lp.error, "no checksum") && Has(lp.error, "not in versions.json yet") && Has(lp.error, "never installed without a checksum"));
        CHECK(!PlanFor(lag, "2.858.0", launcher).ok);

        // The fallback index (no versions.json) has no checksums either: refused, with the reason named.
        const Index fb = FallbackIndex("2.856.0", "2.850.1", true);
        const InstallPlan fp = PlanFor(fb, "2.850.1", launcher);
        CHECK(!fp.ok && Has(fp.error, "no checksum") && Has(fp.error, "versions.json could not be read"));
        // A listed file whose checksum is missing or not 64 hex digits is refused too.
        for (const char* bad : {"", "abc", "ZZ", "0123456789012345678901234567890123456789012345678901234567890123x"}) {
            Index weak = idx;
            for (Entry& e : weak.versions) if (e.version == "2.850.1") e.files["OkayEngine.exe"].sha256 = bad;
            const InstallPlan wp = PlanFor(weak, "2.850.1", launcher);
            CHECK(!wp.ok && Has(wp.error, "OkayEngine.exe has no checksum"));
        }
    }

    // ---- installing: the good path, and the folder layout ---------------------------------------------------------------------
    TEST_STEP("installing: the good path, and the folder layout");
    {
        TempDir t;
        const fs::path launcher = MakeLauncher(t.path, "2.856.0");
        const Index idx = ParseIndex(IndexJson({EntryJson("2.856.0", "latest", true), EntryJson("2.850.1", "lts", true)}, "2.856.0", "2.850.1"));
        Server srv;
        srv.AddRelease("2.850.1", true, true);
        IO io = MakeIO(srv);
        std::vector<Progress> seen;
        io.progress = [&](const Progress& p) { seen.push_back(p); };
        const auto before = Snapshot(t.path);

        const Result r = Install(launcher, PlanFor(idx, "2.850.1", launcher), {}, io);
        CHECK(r.outcome == Outcome::Installed && r.ok() && r.path == okayver::VersionsDir(launcher) / "2.850.1" && Has(r.message, "2.850.1"));
        CHECK(Complete(launcher, "2.850.1") && NoScratch(launcher) && NoPartFiles(launcher));
        CHECK(Get(okayver::VersionsDir(launcher) / "2.850.1" / "Tools" / "SDL2.dll") == Body("sdl", "SDL2.dll"));
        CHECK(okayver::InstalledVersions(launcher) == std::vector<std::string>{"2.850.1"});
        CHECK(srv.requested.size() == 2 && srv.requested[0].rfind(kBucket, 0) == 0);                    // from the bucket: nothing was fetched from GitHub
        CHECK(!seen.empty() && seen.front().fileCount == 3 && seen.back().doneBytes >= seen.front().totalBytes - 4);
        std::uint64_t last = 0;
        bool monotone = true;
        for (const Progress& p : seen) { if (p.doneBytes < last) monotone = false; last = p.doneBytes; }
        CHECK(monotone);
        const std::vector<Installed> list = ListInstalled(launcher);
        CHECK(list.size() == 1 && list[0].version == "2.850.1" && list[0].source == "installed" && list[0].bytes > 2000 && !list[0].date.empty());
        CHECK(DiskUsage(launcher) >= list[0].bytes);

        // Only the Versions folder changed: the running install, the launcher and everything else are as they were.
        auto after = Snapshot(t.path);
        for (const auto& kv : before) CHECK(after.count(kv.first) && after[kv.first] == kv.second);
        const std::string versionsRel = fs::relative(okayver::VersionsDir(launcher), t.path).generic_string();
        for (const auto& kv : after) CHECK(before.count(kv.first) || kv.first.rfind(versionsRel, 0) == 0);

        // Again: nothing is downloaded twice.
        srv.requested.clear();
        CHECK(Install(launcher, PlanFor(idx, "2.850.1", launcher), {}, io).outcome == Outcome::AlreadyInstalled && srv.requested.empty());

        // An empty folder of that name (no editor in it) is not "installed": it is replaced whole.
        fs::remove_all(okayver::VersionsDir(launcher) / "2.850.1");
        Put(okayver::VersionsDir(launcher) / "2.850.1" / "junk.txt", "leftover");
        CHECK(Install(launcher, PlanFor(idx, "2.850.1", launcher), {}, io).ok() && Complete(launcher, "2.850.1") && !fs::exists(okayver::VersionsDir(launcher) / "2.850.1" / "junk.txt"));

        // A plan that was not made by PlanInstall is checked too.
        InstallPlan evil = PlanFor(idx, "2.850.0", launcher);
        evil.ok = true; evil.version = "2.850.0";
        PlanFile pf; pf.indexName = "../evil"; pf.diskName = "../evil"; pf.urls = {"https://x.example/a"}; pf.size = 3; pf.sha256 = Sha("abc"); pf.verified = true;
        evil.files = {pf};
        CHECK(Install(launcher, evil, {}, io).outcome == Outcome::Failed && !fs::exists(t.path / "evil"));
        InstallPlan badVer = PlanFor(idx, "2.850.1", launcher);
        badVer.version = "../../escape";
        CHECK(Install(launcher, badVer, {}, io).outcome == Outcome::Failed && !fs::exists(launcher / ".." / "escape"));
        badVer.version = "v2.850.1";                                                                    // not the canonical spelling
        CHECK(Install(launcher, badVer, {}, io).outcome == Outcome::Failed);
        CHECK(Install(launcher, InstallPlan{}, {}, io).outcome == Outcome::Failed);
        CHECK(Install(launcher, PlanFor(Index{}, "2.850.1", launcher), {}, io).outcome == Outcome::Failed);
    }

    // ---- installing: checksums, sizes, sources --------------------------------------------------------------------------------
    TEST_STEP("installing: checksums, sizes, sources");
    {
        TempDir t;
        const fs::path launcher = MakeLauncher(t.path, "2.856.0");
        const Index idx = ParseIndex(IndexJson({EntryJson("2.850.1", "lts", true)}, "2.856.0", "2.850.1"));
        const std::string bucketEditor = std::string(kBucket) + "v2.850.1/OkayEngine.exe", gitEditor = "https://github.example/o/r/releases/download/v2.850.1/OkayEngine.exe";

        // The bucket serves a damaged editor; GitHub has the right one but is never asked (owner decision 2026-11-20): refused.
        Server srv;
        srv.AddRelease("2.850.1", true, true);
        srv.files[bucketEditor] = EditorOf("2.850.1").substr(0, 100) + "TAMPERED" + EditorOf("2.850.1").substr(108);   // same size, different bytes
        const Result r = Install(launcher, PlanFor(idx, "2.850.1", launcher), {}, MakeIO(srv));
        CHECK(!r.ok() && std::find(srv.requested.begin(), srv.requested.end(), gitEditor) == srv.requested.end());
        for (const std::string& u : srv.requested) CHECK(!IsGitHubUrl(u) && u.find("github") == std::string::npos);

        // Both sources damaged: refused, with the words the Versions page shows, and nothing is left behind.
        TempDir t2;
        const fs::path l2 = MakeLauncher(t2.path, "2.856.0");
        Server bad;
        bad.AddRelease("2.850.1", true, true);
        bad.files[bucketEditor] = std::string(EditorOf("2.850.1").size(), 'Z');
        bad.files[gitEditor] = std::string(EditorOf("2.850.1").size(), 'Y');
        const Result rb = Install(l2, PlanFor(idx, "2.850.1", l2), {}, MakeIO(bad));
        CHECK(rb.outcome == Outcome::Failed && Has(rb.message, "did not match its checksum") && Has(rb.message, "OkayEngine.exe") && Has(rb.message, "was not installed"));
        CHECK(!okayver::IsInstalled(l2, "2.850.1") && !fs::exists(okayver::VersionsDir(l2) / "2.850.1") && NoScratch(l2) && NoPartFiles(l2));
        CHECK(ListInstalled(l2).empty());

        // Wrong size (truncated, and too long).
        Server sz;
        sz.AddRelease("2.850.1", true, true);
        sz.files[bucketEditor] = EditorOf("2.850.1").substr(0, 500);
        sz.files[gitEditor] = EditorOf("2.850.1") + "extra";
        const Result rs = Install(l2, PlanFor(idx, "2.850.1", l2), {}, MakeIO(sz));
        CHECK(rs.outcome == Outcome::Failed && Has(rs.message, "bytes") && !fs::exists(okayver::VersionsDir(l2) / "2.850.1") && NoScratch(l2));

        // The bucket serves a damaged editor and GitHub cannot be reached: the damaged file is what is reported (not the later "no connection").
        Server onlyBucket;
        onlyBucket.AddRelease("2.850.1", true, false);
        onlyBucket.files[bucketEditor] = std::string(EditorOf("2.850.1").size(), 'Z');
        const Result ro = Install(l2, PlanFor(idx, "2.850.1", l2), {}, MakeIO(onlyBucket));
        CHECK(ro.outcome == Outcome::Failed && Has(ro.message, "did not match its checksum") && !fs::exists(okayver::VersionsDir(l2) / "2.850.1") && NoScratch(l2));

        // A server that has nothing: the 404 is reported, nothing is made.
        Server none;
        const Result rn = Install(l2, PlanFor(idx, "2.850.1", l2), {}, MakeIO(none));
        CHECK(rn.outcome == Outcome::Failed && Has(rn.message, "404") && NoScratch(l2) && ListInstalled(l2).empty());

        // The second file is the damaged one: the first (good) file does not make a half-installed folder.
        Server second;
        second.AddRelease("2.850.1", true, true);
        second.files[std::string(kBucket) + "v2.850.1/OkaySpacePlayer.exe"] = "wrong";
        second.files["https://github.example/o/r/releases/download/v2.850.1/OkaySpacePlayer.exe"] = "wrong";
        CHECK(!Install(l2, PlanFor(idx, "2.850.1", l2), {}, MakeIO(second)).ok() && !fs::exists(okayver::VersionsDir(l2) / "2.850.1") && NoScratch(l2));
    }

    // ---- installing: cancel -----------------------------------------------------------------------------------------------------
    TEST_STEP("installing: cancel");
    {
        TempDir t;
        const fs::path launcher = MakeLauncher(t.path, "2.856.0");
        const Index idx = ParseIndex(IndexJson({EntryJson("2.850.1", "lts", true), EntryJson("2.850.0", "latest", true)}, "2.856.0", "2.850.1"));
        Server srv;
        srv.AddRelease("2.850.1", true, true);
        srv.AddRelease("2.850.0", true, true);
        IO good = MakeIO(srv);
        CHECK(Install(launcher, PlanFor(idx, "2.850.0", launcher), {}, good).ok());               // another version already installed: it must survive
        const auto others = Snapshot(okayver::VersionsDir(launcher) / "2.850.0");

        // Cancelled before the first byte, between files, and in the middle of a download.
        for (int when = 0; when < 5; ++when) {
            Server s2 = srv.Clone();
            IO io = MakeIO(s2);
            int polls = 0;
            io.cancelled = [&]() { return when == 0 ? true : (when == 4 ? false : ++polls > when * 2); };
            if (when == 4) s2.cancelAfterChunks = 1;                                                   // the downloader stops by itself
            const Result r = Install(launcher, PlanFor(idx, "2.850.1", launcher), {}, io);
            CHECK(r.outcome == Outcome::Cancelled && Has(r.message, "Nothing was installed") && !r.ok());
            CHECK(!fs::exists(okayver::VersionsDir(launcher) / "2.850.1") && NoScratch(launcher) && NoPartFiles(launcher));
            CHECK(Snapshot(okayver::VersionsDir(launcher) / "2.850.0") == others && okayver::InstalledVersions(launcher) == std::vector<std::string>{"2.850.0"});
            if (when == 0) CHECK(s2.requested.empty());                                                // cancelled at once: nothing was asked for
        }
        // After a cancel the same install goes through.
        CHECK(Install(launcher, PlanFor(idx, "2.850.1", launcher), {}, good).ok() && Complete(launcher, "2.850.1"));
    }

    // ---- installing: a full disk, and a failure at every step ---------------------------------------------------------------------
    TEST_STEP("installing: a full disk, and a failure at every step");
    {
        TempDir t;
        const fs::path launcher = MakeLauncher(t.path, "2.856.0");
        TwoReleases rel = MakeTwoReleases();   // the bucket: one address per file
        const Index& idx = rel.idx;
        Server& srv = rel.srv;
        CHECK(Install(launcher, PlanFor(idx, "2.850.0", launcher), {}, MakeIO(srv)).ok());
        const auto others = Snapshot(okayver::VersionsDir(launcher) / "2.850.0");
        auto Untouched = [&]() {
            const bool a = Snapshot(okayver::VersionsDir(launcher) / "2.850.0") == others, b = NoScratch(launcher), c = NoPartFiles(launcher),
                       d = !fs::exists(okayver::VersionsDir(launcher) / "2.850.1"), e = okayver::InstalledVersions(launcher) == std::vector<std::string>{"2.850.0"};
            if (!(a && b && c && d && e)) std::cerr << "    Untouched: snapshot " << a << " scratch " << b << " parts " << c << " no-new-folder " << d << " list " << e << "\n";
            return a && b && c && d && e; };

        // Not enough space is noticed before anything is downloaded.
        {
            Server s2 = srv.Clone();
            IO io = MakeIO(s2);
            io.availableSpace = [](const fs::path&, std::error_code& ec) { ec.clear(); return (std::uintmax_t)1000; };
            const Result r = Install(launcher, PlanFor(idx, "2.850.1", launcher), {}, io);
            CHECK(r.outcome == Outcome::NotEnoughSpace && Has(r.message, "free") && s2.requested.empty() && Untouched());
            io.availableSpace = [](const fs::path&, std::error_code& ec) { ec = std::make_error_code(std::errc::io_error); return (std::uintmax_t)0; };   // can't even tell
            CHECK(Install(launcher, PlanFor(idx, "2.850.1", launcher), {}, io).outcome == Outcome::NotEnoughSpace && Untouched());
        }
        // The disk fills while a file is being written (the downloader says so), at the first, second and third file.
        for (int at = 0; at < 2; ++at) {
            Server s2 = srv.Clone();
            s2.failNth = at;
            s2.diskFullOnNth = true;
            const Result r = Install(launcher, PlanFor(idx, "2.850.1", launcher), {}, MakeIO(s2));
            CHECK(r.outcome == Outcome::NotEnoughSpace && Has(r.message, "disk filled up") && Untouched());
            Server s3 = srv.Clone();
            s3.failNth = at;                                                                           // a plain failure too
            CHECK(Install(launcher, PlanFor(idx, "2.850.1", launcher), {}, MakeIO(s3)).outcome == Outcome::Failed);
            CHECK(Untouched());
        }
        // The Versions folder cannot be made (a file is in the way): a plain failure, not a crash.
        {
            TempDir t3;
            const fs::path l3 = MakeLauncher(t3.path, "2.856.0");
            Put(okayver::VersionsDir(l3), "not a folder");
            Server s2 = srv.Clone();
            const Result r = Install(l3, PlanFor(idx, "2.850.1", l3), {}, MakeIO(s2));
            CHECK(r.outcome == Outcome::Failed && s2.requested.empty() && Get(okayver::VersionsDir(l3)) == "not a folder");
        }

        // A failure at every single step of an install, in turn: it never leaves anything and never damages what was there.
        std::vector<std::string> steps;
        {
            TempDir t4;
            const fs::path l4 = MakeLauncher(t4.path, "2.856.0");
            Server s2 = srv.Clone();
            IO io = MakeIO(s2);
            io.fail = [&](const std::string& s) { steps.push_back(s); return false; };
            CHECK(Install(l4, PlanFor(idx, "2.850.1", l4), {}, io).ok());
        }
        CHECK(steps.size() == 13);                                                                     // create, space, scratch, 2 x (download/verify/move), copy + move of SDL2.dll, marker, commit
        for (const char* must : {"create-versions", "space", "create-scratch", "download:OkayEngine.exe", "verify:OkayEngine.exe", "move:OkayEngine.exe",
                                 "download:OkaySpacePlayer.exe", "copy:SDL2.dll", "move:SDL2.dll", "marker", "commit"})
            CHECK(std::find(steps.begin(), steps.end(), must) != steps.end());
        for (std::size_t failAt = 0; failAt < steps.size(); ++failAt) {
            Server s2 = srv.Clone();
            IO io = MakeIO(s2);
            std::size_t n = 0;
            io.fail = [&](const std::string&) { return n++ == failAt; };
            const Result r = Install(launcher, PlanFor(idx, "2.850.1", launcher), {}, io);
            CHECK(!r.ok() && !r.message.empty());
            CHECK(Untouched());
            if (!Untouched()) std::cerr << "    (failed at step " << failAt << ": " << steps[failAt] << ")\n";
        }
        CHECK(Install(launcher, PlanFor(idx, "2.850.1", launcher), {}, MakeIO(srv)).ok() && Complete(launcher, "2.850.1"));   // and afterwards it works
    }

    // ---- installing without a checksum is never possible -------------------------------------------------------------------------
    TEST_STEP("installing without a checksum is never possible");
    {
        TempDir t;
        const fs::path launcher = MakeLauncher(t.path, "2.856.0");
        const Index fb = FallbackIndex("2.856.0", "2.850.1", true);                       // no versions.json
        Server srv;
        srv.AddRelease("2.850.1", true, true);
        CHECK(!PlanFor(fb, "2.850.1", launcher).ok);
        // A hand-built plan (the struct is plain data) that lists a downloaded file without a checksum or size: Install refuses, fetches nothing.
        InstallPlan plan = PlanFor(Index{}, "2.850.1", launcher);
        plan.ok = true; plan.version = "2.850.1";
        PlanFile pf; pf.asset = Asset::Editor; pf.indexName = "OkayEngine.exe"; pf.diskName = "OkayEngine.exe";
        pf.urls = {std::string(kBucket) + "v2.850.1/OkayEngine.exe"}; pf.size = 1234; pf.verified = false;
        plan.files = {pf};
        Result r = Install(launcher, plan, {}, MakeIO(srv));
        CHECK(r.outcome == Outcome::Refused && Has(r.message, "no checksum") && srv.requested.empty() && !fs::exists(okayver::VersionsDir(launcher) / "2.850.1") && NoScratch(launcher));
        plan.files[0].verified = true;   // "verified" without the digest itself is not enough
        r = Install(launcher, plan, {}, MakeIO(srv));
        CHECK(r.outcome == Outcome::Refused && srv.requested.empty());
        plan.files[0].sha256 = Sha("something else"); plan.files[0].size = 0;
        r = Install(launcher, plan, {}, MakeIO(srv));
        CHECK(r.outcome == Outcome::Refused && srv.requested.empty());
    }

    // ---- stage 8, follow-up 15: an install folder of more than 300 characters: Versions install, list, remove, self-update ---------
    TEST_STEP("stage 8, follow-up 15: an install folder of more than 300 characters: Versions install, list, remove, self-update");
    {
        TempDir t;
        const fs::path deep = t.path / ("Okay " + std::string(150, 'L')) / ("Space " + std::string(150, 'M'));
        const fs::path launcher = MakeLauncher(deep, "2.856.0");
        CHECK(launcher.u8string().size() > 300);
        const Index idx = ParseIndex(IndexJson({EntryJson("2.856.0", "latest", true), EntryJson("2.850.1", "lts", true)}, "2.856.0", "2.850.1"));
        Server srv;
        srv.AddRelease("2.850.1", true, true);
        IO io = MakeIO(srv);
        const Result r = Install(launcher, PlanFor(idx, "2.850.1", launcher), {}, io);
        CHECK(r.ok() && Complete(launcher, "2.850.1") && NoScratch(launcher) && NoPartFiles(launcher));
        CHECK(okayver::InstalledVersions(launcher) == std::vector<std::string>{"2.850.1"});
        const std::vector<Installed> list = ListInstalled(launcher);
        CHECK(list.size() == 1 && list[0].bytes > 2000 && list[0].source == "installed");
        CHECK(VersionsNeedingCheck(launcher).empty() && CutOffInstalls(launcher).empty());
        RemoveGuards g;
        g.running = g.launcher = "2.856.0";
        CHECK(Remove(launcher, "2.850.1", g).ok() && okayver::InstalledVersions(launcher).empty() && NoScratch(launcher));
        // The self-updater's stage and swap in the same folder.
        const fs::path dest = launcher / "Tools" / "OkayEngine.exe";
        Put(dest, std::string(200, 'O'));
        const std::string newBody(300, 'N');
        FileInfo good; good.size = newBody.size(); good.sha256 = Sha(newBody);
        okayupdater::FetchFn fetch = [&](const std::string&, const fs::path& to, std::string&) { Put(to, newBody); return true; };
        CHECK(okayupdater::Stage("OkayEngine.exe", "https://example.invalid/OkayEngine.exe", dest, &good, fetch).ok);
        CHECK(okayupdater::CommitAll({{"OkayEngine.exe", dest, true}}, 1).ok && Get(dest) == newBody);
        CHECK(fs::exists(okaylongpath::SysPath(fs::path(dest.string() + ".old"))));
    }

    // ---- removing ----------------------------------------------------------------------------------------------------------------
    TEST_STEP("removing");
    {
        TempDir t;
        const fs::path launcher = MakeLauncher(t.path, "2.856.0");
        const Index idx = ParseIndex(IndexJson({EntryJson("2.850.1", "lts", true), EntryJson("2.800.0", "latest", true), EntryJson("2.700.0", "latest", true)}, "2.856.0", "2.850.1"));
        Server srv;
        for (const char* v : {"2.850.1", "2.800.0", "2.700.0"}) srv.AddRelease(v, true, true);
        IO io = MakeIO(srv);
        for (const char* v : {"2.850.1", "2.800.0", "2.700.0"}) CHECK(Install(launcher, PlanFor(idx, v, launcher), {}, io).ok());

        RemoveGuards g;
        g.running = "2.856.0";
        g.launcher = "2.856.0";
        CHECK(Remove(launcher, "2.856.0", g).outcome == Outcome::Refused);                              // not in Versions/ at all
        CHECK(Remove(launcher, "junk", g).outcome == Outcome::Refused && Remove(launcher, "", g).outcome == Outcome::Refused && Remove(launcher, "../x", g).outcome == Outcome::Refused);
        CHECK(Complete(launcher, "2.850.1") && Complete(launcher, "2.800.0"));
        // The version being run, and the version the launcher is, are never removed (a copy of them can be in Versions/ too).
        Put(okayver::VersionsDir(launcher) / "2.856.0" / "Tools" / okayver::EditorExeName(), "copy");
        Result r = Remove(launcher, "2.856.0", g);
        CHECK(r.outcome == Outcome::Refused && Has(r.message, "running") && fs::exists(okayver::VersionsDir(launcher) / "2.856.0"));
        g.running = "2.800.0";
        r = Remove(launcher, "2.856.0", g);
        CHECK(r.outcome == Outcome::Refused && Has(r.message, "this launcher") && fs::exists(okayver::VersionsDir(launcher) / "2.856.0"));
        fs::remove_all(okayver::VersionsDir(launcher) / "2.856.0");
        r = Remove(launcher, "2.800.0", g);
        CHECK(r.outcome == Outcome::Refused && Has(r.message, "running") && Complete(launcher, "2.800.0"));
        g.running = "2.856.0";
        // Protected for a reason (the default editor), and in use (an editor of that version is open).
        g.keep = {{"2.850.1", "it is your default editor"}};
        r = Remove(launcher, "v2.850.1", g);
        CHECK(r.outcome == Outcome::Refused && Has(r.message, "default editor") && Complete(launcher, "2.850.1"));
        g.keep.clear();
        g.inUse = [](const std::string& v) { return v == "2.850.1"; };
        r = Remove(launcher, "2.850.1", g);
        CHECK(r.outcome == Outcome::Refused && Has(r.message, "open") && Complete(launcher, "2.850.1"));
        g.inUse = {};
        // The folder cannot be renamed (a file in use): it stays whole and listed.
        IO fi;
        fi.fail = [](const std::string& s) { return s == "remove-rename"; };
        r = Remove(launcher, "2.700.0", g, fi);
        CHECK(r.outcome == Outcome::Failed && Complete(launcher, "2.700.0") && NoScratch(launcher));
        // Removed: gone at once, and nothing else changes.
        const auto keepSnap = Snapshot(okayver::VersionsDir(launcher) / "2.850.1");
        r = Remove(launcher, "2.700.0", g);
        CHECK(r.outcome == Outcome::Removed && r.ok() && !fs::exists(okayver::VersionsDir(launcher) / "2.700.0") && NoScratch(launcher));
        CHECK(Snapshot(okayver::VersionsDir(launcher) / "2.850.1") == keepSnap && okayver::InstalledVersions(launcher) == (std::vector<std::string>{"2.850.1", "2.800.0"}));
        CHECK(Remove(launcher, "2.700.0", g).outcome == Outcome::Refused);                              // twice
        // The delete after the rename fails: the version is already gone from the list, the scratch folder is kept for the next start.
        fi.fail = [](const std::string& s) { return s == "remove-delete"; };
        r = Remove(launcher, "2.800.0", g, fi);
        CHECK(r.outcome == Outcome::Removed && Has(r.message, "next time") && !okayver::IsInstalled(launcher, "2.800.0") && !NoScratch(launcher));
        CHECK(okayver::InstalledVersions(launcher) == std::vector<std::string>{"2.850.1"});
        CHECK(CleanStale(launcher) == 1 && NoScratch(launcher) && Complete(launcher, "2.850.1"));
        // Stale scratch folders of a crash are cleaned, and nothing else is.
        fs::create_directories(okayver::VersionsDir(launcher) / ".partial-2.9.9-1" / "Tools");
        Put(okayver::VersionsDir(launcher) / ".partial-2.9.9-1" / "Tools" / "x.part", "x");
        fs::create_directories(okayver::VersionsDir(launcher) / "notes");
        CHECK(CleanStale(launcher) == 1 && NoScratch(launcher) && fs::exists(okayver::VersionsDir(launcher) / "notes") && Complete(launcher, "2.850.1"));
        CHECK(CleanStale(t.path / "no such launcher") == 0);
        // A scratch folder something is still being written into (the update's KeepCurrent on its own thread, an install) is not "stale": the
        // page's start-up clean-up must leave it (owner, 2026-11-26: the installed list was empty after updates). One untouched for an hour goes.
        {
            const fs::path busyDir = okayver::VersionsDir(launcher) / ".partial-2.9.9-2";
            Put(busyDir / "Tools" / "OkayEngine.exe.part", "being copied");
            CHECK(CleanStale(launcher, std::chrono::minutes(15)) == 0 && fs::exists(busyDir));
            // An hour later (the clock moves, not the files: Windows cannot set a folder's time, and fs::last_write_time on
            // one threw there and stopped this test).
            const auto later = fs::file_time_type::clock::now() + std::chrono::hours(1);
            CHECK(CleanStale(launcher, std::chrono::minutes(15), later - std::chrono::hours(1)) == 0 && fs::exists(busyDir));
            CHECK(CleanStale(launcher, std::chrono::minutes(15), later) == 1 && !fs::exists(busyDir) && Complete(launcher, "2.850.1"));
        }
        // Paths with spaces and unicode all the way (the launcher folder has both).
        CHECK(launcher.string().find(' ') != std::string::npos && launcher.string().find("\xC3\xA4") != std::string::npos);
    }

    // ---- keeping the current editor when the launcher updates ---------------------------------------------------------------------
    TEST_STEP("keeping the current editor when the launcher updates");
    {
        TempDir t;
        const fs::path launcher = MakeLauncher(t.path, "2.855.0");
        IO io;
        io.availableSpace = [](const fs::path&, std::error_code& ec) { ec.clear(); return (std::uintmax_t)64 * 1024 * kMiB; };
        const CurrentInstall cur = FindCurrentInstall(launcher);
        CHECK(cur.editor == launcher / "Tools" / okayver::EditorExeName() && cur.player == launcher / "Tools" / "OkaySpacePlayer.exe" && cur.sdl == launcher / "Tools" / "SDL2.dll");
        const auto before = Snapshot(launcher);

        Result r = KeepCurrent(launcher, "2.855.0", cur, 1, true, io);
        CHECK(r.outcome == Outcome::Installed && Has(r.message, "2.855.0") && Complete(launcher, "2.855.0") && NoScratch(launcher));
        CHECK(Get(okayver::VersionsDir(launcher) / "2.855.0" / "Tools" / "SDL2.dll") == Body("sdl", "SDL2.dll"));
        const std::vector<Installed> l = ListInstalled(launcher);
        CHECK(l.size() == 1 && l[0].source == "kept");
        // The running install is exactly as it was: the update can now replace it.
        for (const auto& kv : before) CHECK(Snapshot(launcher).count(kv.first) && Snapshot(launcher)[kv.first] == kv.second);
        CHECK(KeepCurrent(launcher, "2.855.0", cur, 1, true, io).outcome == Outcome::AlreadyInstalled);   // the second update: already there

        // Reasons to skip: the update goes on, and nothing is made.
        TempDir t2;
        const fs::path l2 = MakeLauncher(t2.path, "2.855.0");
        const CurrentInstall c2 = FindCurrentInstall(l2);
        CHECK(KeepCurrent(l2, "2.855.0", c2, 0, true, io).outcome == Outcome::Skipped);                  // the setting is 0
        CHECK(KeepCurrent(l2, "dev", c2, 1, true, io).outcome == Outcome::Skipped && Has(KeepCurrent(l2, "dev", c2, 1, true, io).message, "development"));
        CHECK(KeepCurrent(l2, "", c2, 1, true, io).outcome == Outcome::Skipped && KeepCurrent(l2, "garbage", c2, 1, true, io).outcome == Outcome::Skipped);
        CHECK(KeepCurrent(l2, "../x", c2, 1, true, io).outcome == Outcome::Skipped);
        CHECK(KeepCurrent(l2, "2.855.0", CurrentInstall{}, 1, true, io).outcome == Outcome::Skipped);   // no editor found
        CurrentInstall nosdl = c2;
        nosdl.sdl.clear();
        CHECK(KeepCurrent(l2, "2.855.0", nosdl, 1, true, io).outcome == Outcome::Skipped && Has(KeepCurrent(l2, "2.855.0", nosdl, 1, true, io).message, "SDL2.dll"));
        CHECK(!fs::exists(okayver::VersionsDir(l2)) || ListInstalled(l2).empty());
        // A nearly full disk: skipped, and it says so.
        IO full = io;
        full.availableSpace = [](const fs::path&, std::error_code& ec) { ec.clear(); return (std::uintmax_t)(100 * kMiB); };   // less than the 256 MB that stays free
        r = KeepCurrent(l2, "2.855.0", c2, 1, true, full);
        CHECK(r.outcome == Outcome::Skipped && Has(r.message, "free disk space") && Has(r.message, "update goes on") && NoScratch(l2) && ListInstalled(l2).empty());
        full.availableSpace = [](const fs::path&, std::error_code& ec) { ec = std::make_error_code(std::errc::io_error); return (std::uintmax_t)0; };
        CHECK(KeepCurrent(l2, "2.855.0", c2, 1, true, full).outcome == Outcome::Skipped && ListInstalled(l2).empty());
        // No SDL2.dll needed outside Windows: kept without it.
        CHECK(KeepCurrent(l2, "2.855.0", nosdl, 1, false, io).outcome == Outcome::Installed && okayver::IsInstalled(l2, "2.855.0") && !fs::exists(okayver::VersionsDir(l2) / "2.855.0" / "Tools" / "SDL2.dll"));
        // An editor that sits beside the launcher (no Tools folder) is found.
        TempDir t3;
        const fs::path l3 = t3.path / "flat";
        Put(l3 / okayver::EditorExeName(), EditorOf("2.855.0"));
        CHECK(FindCurrentInstall(l3).editor == l3 / okayver::EditorExeName() && FindCurrentInstall(l3).player.empty());
        CHECK(FindCurrentInstall(t3.path / "none").editor.empty());

        // A failure at every step (a full disk in the middle of the copy): nothing is left, the running install is untouched.
        std::vector<std::string> steps;
        {
            TempDir t4;
            const fs::path l4 = MakeLauncher(t4.path, "2.855.0");
            IO rec = io;
            rec.fail = [&](const std::string& s) { steps.push_back(s); return false; };
            CHECK(KeepCurrent(l4, "2.855.0", FindCurrentInstall(l4), 1, true, rec).outcome == Outcome::Installed);
        }
        CHECK(steps.size() == 7);                                                                       // space, create, 3 copies, marker, commit
        for (std::size_t failAt = 0; failAt < steps.size(); ++failAt) {
            TempDir t5;
            const fs::path l5 = MakeLauncher(t5.path, "2.855.0");
            const auto snap = Snapshot(l5);
            IO ff = io;
            std::size_t n = 0;
            ff.fail = [&](const std::string&) { return n++ == failAt; };
            const Result rr = KeepCurrent(l5, "2.855.0", FindCurrentInstall(l5), 1, true, ff);
            CHECK(!rr.ok() && (rr.outcome == Outcome::Failed || rr.outcome == Outcome::Skipped));
            CHECK(!fs::exists(okayver::VersionsDir(l5) / "2.855.0") && NoScratch(l5) && ListInstalled(l5).empty());
            for (const auto& kv : snap) CHECK(Snapshot(l5).count(kv.first) && Snapshot(l5)[kv.first] == kv.second);
        }

        // The update that the copy was made for fails: the copy is dropped (it only duplicates what is running), but only if it is ours.
        DiscardKept(launcher, "2.855.0");
        CHECK(!fs::exists(okayver::VersionsDir(launcher) / "2.855.0"));
        TempDir t6;
        const fs::path l6 = MakeLauncher(t6.path, "2.855.0");
        Put(okayver::VersionsDir(l6) / "2.700.0" / "Tools" / okayver::EditorExeName(), "mine");   // put there by hand: no marker
        DiscardKept(l6, "2.700.0");
        CHECK(okayver::IsInstalled(l6, "2.700.0"));
        DiscardKept(l6, "junk"); DiscardKept(l6, "");
    }

    // ---- pruning: Keep previous versions: N ---------------------------------------------------------------------------------------
    TEST_STEP("pruning: Keep previous versions: N");
    {
        auto Inst = [](const char* v, const char* source) { Installed i; i.version = v; i.source = source; return i; };
        const std::vector<Installed> all = {Inst("2.855.0", "kept"), Inst("2.854.0", "kept"), Inst("2.853.0", "kept"), Inst("2.852.0", "kept"),
                                            Inst("2.800.0", "installed"), Inst("2.790.0", ""), Inst("2.850.1", "kept"), Inst("2.850.0", "kept")};
        CHECK(PlanPrune(all, 1, "", {}) == (std::vector<std::string>{"2.854.0", "2.853.0", "2.852.0", "2.850.1", "2.850.0"}));   // the newest kept copy stays; what the person installed never goes
        CHECK(PlanPrune(all, 2, "", {}) == (std::vector<std::string>{"2.853.0", "2.852.0", "2.850.1", "2.850.0"}));
        CHECK(PlanPrune(all, 9, "", {}).empty());
        CHECK(PlanPrune(all, 0, "", {}).size() == 6);                                                    // 0 keeps none of the automatic copies, still never the person's
        CHECK(PlanPrune(all, -3, "", {}).size() == 6);
        // The newest installed patch of the LTS line is never pruned, even over the limit; older patches of it are.
        CHECK(PlanPrune(all, 1, "2.850.1", {}) == (std::vector<std::string>{"2.854.0", "2.853.0", "2.852.0", "2.850.0"}));
        CHECK(PlanPrune(all, 1, "2.850", {}) == PlanPrune(all, 1, "2.850.9", {}));                       // the LTS head may be a line or a version
        const std::vector<std::string> none = PlanPrune(all, 0, "2.850.1", {});
        CHECK(none.size() == 5 && std::find(none.begin(), none.end(), "2.850.1") == none.end());
        // Nothing of the LTS line installed: nothing to protect. An explicit keep list is honoured.
        CHECK(PlanPrune(all, 1, "2.700.0", {}).size() == 5);
        CHECK(PlanPrune(all, 1, "", {"2.853.0", "v2.852.0", "junk"}) == (std::vector<std::string>{"2.854.0", "2.850.1", "2.850.0"}));
        CHECK(PlanPrune({}, 1, "2.850.1", {}).empty());
        std::vector<Installed> shuffled = all;
        std::reverse(shuffled.begin(), shuffled.end());
        CHECK(PlanPrune(shuffled, 1, "", {}) == PlanPrune(all, 1, "", {}));                              // the order of the list does not matter

        // On disk: the real folders go, the guards still apply.
        TempDir t;
        const fs::path launcher = MakeLauncher(t.path, "2.856.0");
        IO io;
        io.availableSpace = [](const fs::path&, std::error_code& ec) { ec.clear(); return (std::uintmax_t)64 * 1024 * kMiB; };
        for (const char* v : {"2.855.0", "2.854.0", "2.853.0", "2.850.1"}) {
            Put(okayver::VersionsDir(launcher) / v / "Tools" / okayver::EditorExeName(), EditorOf(v));
            Put(okayver::VersionsDir(launcher) / v / "install.txt", std::string("okayspace install 1\nversion=") + v + "\nsource=kept\n");
        }
        Put(okayver::VersionsDir(launcher) / "2.700.0" / "Tools" / okayver::EditorExeName(), EditorOf("2.700.0"));   // no install.txt: by hand
        RemoveGuards g;
        g.running = "2.856.0";
        g.keep = {{"2.853.0", "it is your default editor"}};
        const PruneResult pr = Prune(launcher, 1, "2.850.1", g, io);
        CHECK(pr.removed == std::vector<std::string>{"2.854.0"} && pr.failed.empty());
        CHECK(okayver::InstalledVersions(launcher) == (std::vector<std::string>{"2.855.0", "2.853.0", "2.850.1", "2.700.0"}) && NoScratch(launcher));
        g.inUse = [](const std::string& v) { return v == "2.855.0"; };
        const PruneResult p2 = Prune(launcher, 0, "2.850.1", g, io);                                       // 2.855.0 is open: cannot go; the rest are protected or the person's
        CHECK(p2.removed.empty() && p2.failed == std::vector<std::string>{"2.855.0"} && okayver::InstalledVersions(launcher).size() == 4);
        CHECK(Prune(t.path / "none", 1, "", {}, io).removed.empty());
    }

    // ---- the channel ---------------------------------------------------------------------------------------------------------------
    TEST_STEP("the channel");
    {
        using K = ChannelDecision;
        CHECK(ParseChannel("lts") == Channel::Lts && ParseChannel(" LTS\n") == Channel::Lts && ParseChannel("latest") == Channel::Latest && ParseChannel("") == Channel::Latest && ParseChannel("banana") == Channel::Latest);
        CHECK(std::string(ChannelName(Channel::Lts)) == "lts" && std::string(ChannelName(Channel::Latest)) == "latest");

        // Latest: today's behaviour (update when the head is newer, a development build always is).
        ChannelDecision d = DecideChannel(Channel::Latest, "2.855.0", "2.856.0", "2.850.1", {});
        CHECK(d.kind == K::UpdateInPlace && d.version == "2.856.0");
        CHECK(DecideChannel(Channel::Latest, "2.856.0", "2.856.0", "2.850.1", {}).kind == K::None);
        CHECK(DecideChannel(Channel::Latest, "2.860.0", "2.856.0", "2.850.1", {}).kind == K::None);        // never a downgrade
        CHECK(DecideChannel(Channel::Latest, "dev", "2.856.0", "", {}).kind == K::UpdateInPlace);
        CHECK(DecideChannel(Channel::Latest, "2.855.0", "", "2.850.1", {}).kind == K::NoInfo);               // offline: nothing changes
        CHECK(DecideChannel(Channel::Latest, "2.855.0", "2.856.0", "", {}).kind == K::UpdateInPlace);        // LTS plays no part

        // LTS, on the line: patches are normal updates.
        d = DecideChannel(Channel::Lts, "2.850.0", "2.856.0", "2.850.2", {});
        CHECK(d.kind == K::UpdateInPlace && d.version == "2.850.2" && Has(d.note, "v2.850.x"));
        CHECK(DecideChannel(Channel::Lts, "2.850.2", "2.856.0", "2.850.2", {}).kind == K::None);
        CHECK(DecideChannel(Channel::Lts, "2.850.3", "2.856.0", "2.850.2", {}).kind == K::None);
        // LTS, no LTS information: never falls back to the latest version (that would move the person off the line they chose).
        d = DecideChannel(Channel::Lts, "2.850.0", "2.856.0", "", {});
        CHECK(d.kind == K::NoInfo && d.version.empty() && Has(d.note, "nothing was changed"));
        // LTS, the launcher is newer than the line: never changed in place; the LTS editor goes next to it.
        d = DecideChannel(Channel::Lts, "2.855.0", "2.856.0", "2.850.1", {});
        CHECK(d.kind == K::InstallSideBySide && d.version == "2.850.1");
        d = DecideChannel(Channel::Lts, "2.855.0", "2.856.0", "2.850.1", {"2.855.0", "2.850.0"});
        CHECK(d.kind == K::UpdateSideBySide && d.version == "2.850.1");                                     // an older patch of the line is installed
        d = DecideChannel(Channel::Lts, "2.855.0", "2.856.0", "2.850.1", {"2.850.1", "2.700.0"});
        CHECK(d.kind == K::None && d.version == "2.850.1" && Has(d.note, "installed"));
        CHECK(DecideChannel(Channel::Lts, "2.855.0", "2.856.0", "2.850.1", {"2.850.2"}).kind == K::None);   // a newer patch than the head: leave it
        CHECK(DecideChannel(Channel::Lts, "dev", "2.856.0", "2.850.1", {}).kind == K::InstallSideBySide);   // a development build is not replaced in place
        // LTS, an older line than the LTS one: moving up to it is an ordinary update.
        d = DecideChannel(Channel::Lts, "2.800.0", "2.856.0", "2.850.1", {});
        CHECK(d.kind == K::UpdateInPlace && d.version == "2.850.1");
        // The rule that matters most, over every combination: an in-place update never goes to a version older than what runs.
        const std::vector<std::string> vs = {"dev", "", "2.700.0", "2.800.0", "2.849.9", "2.850.0", "2.850.1", "2.850.2", "2.851.0", "2.855.0", "2.856.0", "3.0.0"};
        for (Channel c : {Channel::Latest, Channel::Lts})
            for (const std::string& local : vs)
                for (const std::string& lat : vs)
                    for (const std::string& lts : vs)
                        for (const std::vector<std::string>& inst : {std::vector<std::string>{}, std::vector<std::string>{"2.850.0"}, std::vector<std::string>{"2.850.1", "2.855.0"}}) {
                            const ChannelDecision x = DecideChannel(c, local, lat, lts, inst);
                            if (x.kind == K::UpdateInPlace) CHECK(okayver::CompareVersions(x.version, local) > 0 && !x.version.empty());
                            if (c == Channel::Lts && (x.kind == K::UpdateInPlace || x.kind == K::InstallSideBySide || x.kind == K::UpdateSideBySide)) CHECK(x.version == okayver::NormalizeVersion(lts));
                            if (c == Channel::Latest) CHECK(x.kind != K::InstallSideBySide && x.kind != K::UpdateSideBySide);
                            if (x.kind == K::InstallSideBySide || x.kind == K::UpdateSideBySide) CHECK(okayver::CompareVersions(local, x.version) > 0 || okayver::NormalizeVersion(local).empty());
                        }

        // launcher.cfg lines.
        Settings s;
        CHECK(s.channel == Channel::Latest && s.keepPrevious == 1 && s.defaultEditor.empty());              // the defaults
        CHECK(ApplySettingLine(s, "update_channel", "lts") && s.channel == Channel::Lts);
        CHECK(ApplySettingLine(s, "keep_previous", "3") && s.keepPrevious == 3);
        CHECK(ApplySettingLine(s, "keep_previous", "99") && s.keepPrevious == kMaxKeepPrevious && ApplySettingLine(s, "keep_previous", "-4") && s.keepPrevious == 0);
        CHECK(ApplySettingLine(s, "keep_previous", "banana") && s.keepPrevious == kDefaultKeepPrevious && ApplySettingLine(s, "keep_previous", "") && s.keepPrevious == kDefaultKeepPrevious);
        CHECK(ApplySettingLine(s, "keep_previous", "99999999999999999999999") && s.keepPrevious == kDefaultKeepPrevious);
        CHECK(ApplySettingLine(s, "default_editor", "v2.850.1") && s.defaultEditor == "2.850.1" && ApplySettingLine(s, "default_editor", "junk") && s.defaultEditor.empty());
        CHECK(ApplySettingLine(s, "lts_line", "2.850.1") && s.ltsLine == "2.850" && ApplySettingLine(s, "lts_line", "x") && s.ltsLine.empty());
        CHECK(!ApplySettingLine(s, "accent", "3") && !ApplySettingLine(s, "update_on_launch", "1") && !ApplySettingLine(s, "", ""));   // other keys are not ours
        s.channel = Channel::Lts; s.keepPrevious = 4; s.defaultEditor = "2.850.1"; s.ltsLine = "2.850";
        const Settings back = RoundTrip(s);
        CHECK(back.channel == Channel::Lts && back.keepPrevious == 4 && back.defaultEditor == "2.850.1" && back.ltsLine == "2.850");
        std::ostringstream dflt;
        WriteSettings(Settings{}, dflt);
        CHECK(dflt.str() == "update_channel=latest\nkeep_previous=1\n");
        CHECK(&GlobalSettings() == &GlobalSettings());
    }

    // ---- projects: the badge, "Open with", and what a plain Open starts ----------------------------------------------------------------
    TEST_STEP("projects: the badge, \"Open with\", and what a plain Open starts");
    {
        ProjectBadge b = BadgeFor("2.850.1", "2.855.0");
        CHECK(b.version == "v2.850.1" && b.text == "older: v2.850.x" && b.tone == ProjectBadge::Older && Has(b.tip, "2.850.1"));
        b = BadgeFor("2.860.0", "2.855.0");
        CHECK(b.version == "v2.860.0" && b.text == "newer" && b.tone == ProjectBadge::Newer && Has(b.tip, "newer"));
        for (const char* same : {"2.855.0", "2.855", "v2.855.0"}) { b = BadgeFor(same, "2.855.0"); CHECK(b.text.empty() && b.tone == ProjectBadge::None && b.tip.empty() && b.version == "v2.855.0"); }
        b = BadgeFor("2.855.0", "2.855.4");
        CHECK(b.text.empty() && b.version == "v2.855.0");                                                  // another patch of this line: no badge
        b = BadgeFor("", "2.855.0");
        CHECK(b.version == "unknown" && b.text.empty() && b.tone == ProjectBadge::None);
        b = BadgeFor("garbage", "2.855.0");
        CHECK(b.version == "unknown" && b.text.empty());
        b = BadgeFor("2.850.1", "dev");                                                                    // a development launcher never badges
        CHECK(b.version == "v2.850.1" && b.text.empty());
        b = BadgeFor("2.850.1", "");
        CHECK(b.text.empty());

        const std::vector<std::string> inst = {"2.800.0", "2.850.1", "2.850.0", "2.700.0", "2.855.0", "2.850.1", "junk"};
        const std::vector<EditorChoice> oc = OpenWithChoices("2.850.0", inst, "2.855.0");
        CHECK(oc.size() == 4 && oc[0].version == "2.850.1" && oc[0].sameLine && oc[1].version == "2.850.0" && oc[1].sameLine &&
              oc[2].version == "2.800.0" && !oc[2].sameLine && oc[3].version == "2.700.0");                // the project's line first; the current editor is not repeated; no duplicates, no junk
        CHECK(OpenWithChoices("", inst, "2.855.0").size() == 4 && !OpenWithChoices("", inst, "2.855.0")[0].sameLine);
        CHECK(OpenWithChoices("2.850.0", {}, "2.855.0").empty() && OpenWithChoices("2.850.0", {"2.855.0"}, "2.855").empty());

        const std::string scene = "/home/u/My Projects/Spa\xC3\x9F-Spiel \"2\"/Assets/main.okayscene";
        const std::vector<std::string> args = OpenWithArgs(4242, scene);
        CHECK(args == (std::vector<std::string>{"--launcher", "4242", "--open", scene, "--keep-version"}));
        // Quoting: spaces, unicode, quotes, `$`, back-slashes and nothing at all each stay one argument.
        CHECK(QuoteArgWindows("plain") == "plain" && QuoteArgWindows("") == "\"\"" && QuoteArgWindows("a b") == "\"a b\"" &&
              QuoteArgWindows("C:\\My Games\\x.okayscene") == "\"C:\\My Games\\x.okayscene\"" && QuoteArgWindows("a\"b") == "\"a\\\"b\"" &&
              QuoteArgWindows("C:\\dir with space\\") == "\"C:\\dir with space\\\\\"" && QuoteArgWindows("Spa\xC3\x9F") == "Spa\xC3\x9F" &&
              QuoteArgWindows("q\\\"x") == "\"q\\\\\\\"x\"");
        CHECK(QuoteArgPosix("plain") == "'plain'" && QuoteArgPosix("") == "''" && QuoteArgPosix("a b") == "'a b'" && QuoteArgPosix("it's") == "'it'\\''s'" &&
              QuoteArgPosix("$HOME `x` \"y\" \\z") == "'$HOME `x` \"y\" \\z'" && QuoteArgPosix("Spa\xC3\x9F") == "'Spa\xC3\x9F'");
        CHECK(JoinArgs({"--open", "a b"}) == QuoteArg("--open") + " " + QuoteArg("a b") && JoinArgs({}).empty());
#if !defined(_WIN32)
        // The POSIX form really is one argument to a shell, whatever is in it.
        {
            TempDir t;
            const std::string tricky = "a b $HOME `echo x` 'q' \"d\" \\ \xC3\xA4\xE6\x97\xA5; echo pwned";
            const fs::path out = t.path / "argv.txt";
            const std::string cmd = "printf '%s' " + QuoteArgPosix(tricky) + " > " + QuoteArgPosix(out.string());
            CHECK(std::system(cmd.c_str()) == 0 && Get(out) == tricky);
        }
#endif

        const std::vector<std::string> inst2 = {"2.850.1", "2.700.0"};
        OpenTarget ot = ChooseEditorForOpen("", "2.855.0", inst2, "2.850.1");                               // no stamp + a default editor: that editor, with --keep-version
        CHECK(ot.version == "2.850.1" && ot.keepFlag);
        ot = ChooseEditorForOpen("2.850.0", "2.855.0", inst2, "2.850.1");                                    // a stamped project: the plain Open (the editor asks its own question)
        CHECK(ot.version.empty() && !ot.keepFlag);
        CHECK(ChooseEditorForOpen("", "2.855.0", inst2, "").version.empty());                                // no default
        CHECK(ChooseEditorForOpen("", "2.855.0", inst2, "2.850.7").version.empty());                          // the default is not installed (any more)
        CHECK(ChooseEditorForOpen("", "2.850.1", inst2, "2.850.1").version.empty());                          // the default is this editor
        CHECK(ChooseEditorForOpen("garbage", "2.855.0", inst2, "2.700.0").version == "2.700.0");              // an unreadable stamp counts as none

        // One editor at a time: another version means the open one has to close first.
        CHECK(!MustCloseEditorFirst(false, "2.700.0", "2.855.0", "2.850.1"));                                // none open
        CHECK(MustCloseEditorFirst(true, "2.855.0", "2.855.0", "2.850.1"));                                   // this version's editor is open, another wanted
        CHECK(!MustCloseEditorFirst(true, "2.850.1", "2.855.0", "2.850.1"));                                  // the wanted version is open: the project is handed to it
        CHECK(!MustCloseEditorFirst(true, "", "2.855.0", ""));                                                // unknown, the plain Open: assumed to be this one
        CHECK(MustCloseEditorFirst(true, "", "2.855.0", "2.850.1"));                                          // unknown, another wanted
        CHECK(MustCloseEditorFirst(true, "2.850.1", "2.855.0", ""));                                          // an older editor open, a plain Open: close it first
        CHECK(!MustCloseEditorFirst(true, "v2.855", "2.855.0", "2.855.0"));
    }

    // ---- the project folder is never written -----------------------------------------------------------------------------------------
    TEST_STEP("the project folder is never written");
    {
        TempDir t;
        const fs::path proj = t.path / "My Project \xC3\xA4";
        Put(proj / "project.okayproj", "engine_version=2.850.1\nname=Test\n");
        Put(proj / "Assets" / "main.okayscene", "okayscene 3\n");
        Put(proj / "notes.txt", "hello");
        const fs::path launcher = MakeLauncher(t.path, "2.855.0");
        const auto before = Snapshot(proj);
        // Reading the version, the badge, the choices, the arguments, keeping and pruning: none of it writes into the project.
        const std::string pv = okayver::ReadProjectVersion(proj.string());
        CHECK(pv == "2.850.1");
        (void)BadgeFor(pv, "2.855.0");
        (void)OpenWithChoices(pv, okayver::InstalledVersions(launcher), "2.855.0");
        (void)OpenWithArgs(1, (proj / "Assets" / "main.okayscene").string());
        (void)ChooseEditorForOpen(pv, "2.855.0", {}, "");
        IO io;
        io.availableSpace = [](const fs::path&, std::error_code& ec) { ec.clear(); return (std::uintmax_t)64 * 1024 * kMiB; };
        CHECK(KeepCurrent(launcher, "2.855.0", FindCurrentInstall(launcher), 1, true, io).ok());
        (void)Prune(launcher, 0, "", RemoveGuards{}, io);
        CHECK(Snapshot(proj) == before);
        CHECK(okayver::ReadProjectVersion(proj.string()) == "2.850.1");
        // A project without a stamp stays without one (the launcher never stamps).
        Put(proj / "project.okayproj", "name=Old\n");
        CHECK(okayver::ReadProjectVersion(proj.string()).empty() && BadgeFor(okayver::ReadProjectVersion(proj.string()), "2.855.0").version == "unknown" &&
              Get(proj / "project.okayproj") == "name=Old\n");
    }

    // ---- `--versions` on the command line, and the hand-off to the running launcher ---------------------------------------------------
    TEST_STEP("`--versions` on the command line, and the hand-off to the running launcher");
    {
        CHECK(!ParseLauncherArgs({}).versions && !ParseLauncherArgs({"--launcher", "123"}).versions);
        LauncherArgs a = ParseLauncherArgs({"--versions", "2.850.1"});
        CHECK(a.versions && a.version == "2.850.1");
        a = ParseLauncherArgs({"--versions", "v2.850"});
        CHECK(a.versions && a.version == "2.850.0");
        a = ParseLauncherArgs({"--versions"});
        CHECK(a.versions && a.version.empty());
        a = ParseLauncherArgs({"--versions", "--other"});
        CHECK(a.versions && a.version.empty());
        a = ParseLauncherArgs({"--versions=2.850.1"});
        CHECK(a.versions && a.version == "2.850.1");
        a = ParseLauncherArgs({"--versions", "garbage"});
        CHECK(a.versions && a.version.empty());                                                             // the page opens, nothing is highlighted
        a = ParseLauncherArgs({"--foo", "--versions", "2.850.1", "--bar"});
        CHECK(a.versions && a.version == "2.850.1");

        TempDir t;
        const fs::path f = t.path / "open.txt";
        CHECK(!HandoffFile().empty() && HandoffFile().filename() == "okayspace_launcher_open.txt");
        LauncherArgs got;
        CHECK(!TakeHandoff(f, 1000, &got));                                                                 // nothing there
        LauncherArgs send;
        send.versions = true; send.version = "2.850.1";
        CHECK(WriteHandoff(f, send, 1000));
        CHECK(TakeHandoff(f, 1010, &got) && got.versions && got.version == "2.850.1" && !fs::exists(f));    // read once, then gone
        CHECK(!TakeHandoff(f, 1010, &got));
        send.version.clear();
        CHECK(WriteHandoff(f, send, 1000) && TakeHandoff(f, 1000, &got) && got.versions && got.version.empty());
        CHECK(WriteHandoff(f, send, 1000) && !TakeHandoff(f, 1000 + 121, &got) && !fs::exists(f));          // a crash left it: ignored and deleted
        CHECK(WriteHandoff(f, send, 5000) && !TakeHandoff(f, 1000, &got) && !fs::exists(f));                 // from the future: ignored too
        for (const char* junk : {"", "\n", "garbage", "versions", "versions 2.850.1", "versions 2.850.1 notanumber", "open 2.850.1 1000"}) {
            Put(f, junk);
            CHECK(!TakeHandoff(f, 1000, &got) && !fs::exists(f));
        }
        Put(f, "versions ../../etc 1000\n");
        CHECK(TakeHandoff(f, 1000, &got) && got.version.empty());                                           // a version that is not one is not highlighted
        Put(f, "versions \x01\x02 1000\n");
        CHECK(TakeHandoff(f, 1000, &got) && got.version.empty());
        CHECK(TakeHandoff(f, 1000, nullptr) == false);
        Put(f, "versions 2.850.1 1000\n");
        CHECK(TakeHandoff(f, 1000, nullptr));                                                               // the caller may not care about the content
        CHECK(!WriteHandoff(t.path / "no" / "such" / "dir" / "x.txt", send, 1000));
    }

    // ---- words -------------------------------------------------------------------------------------------------------------------------
    TEST_STEP("words");
    {
        CHECK(HumanSize(0) == "0 B" && HumanSize(1023) == "1023 B" && HumanSize(1024) == "1 KB" && HumanSize(1536) == "1 KB" && HumanSize(kMiB) == "1.0 MB" &&
              HumanSize(41 * kMiB + 300 * 1024) == "41.3 MB" && HumanSize(2048 * kMiB) == "2.0 GB" && HumanSize(~0ull).find("GB") != std::string::npos);
        CHECK(LtsSentence("2.850.1") == "v2.850.x is the long-term-support version: it only gets fixes." && !LtsSentence("junk").empty());
        CHECK(std::string(OutcomeName(Outcome::Installed)) == "Installed" && std::string(OutcomeName(Outcome::Skipped)) == "Skipped");
        CHECK(std::string(IndexName(Asset::Editor)) == "OkayEngine.exe" && DiskName(Asset::Editor) == okayver::EditorExeName() && DiskName(Asset::Sdl) == "SDL2.dll");
        CHECK(DirectorySize("/no/such/dir/at/all") == 0 && DiskUsage("/no/such/launcher") == 0);
    }

#if !defined(_WIN32)
    // ---- the real download in a build with no HTTP client (this test is built without OKAY_OWN_HTTP): DownloadFile fails with
    // the reason and starts nothing. A stub curl on PATH records any run: it must never run (no curl fallback any more). The
    // download itself is tested against a loopback server by test_launcher_download_own (our own client) and
    // test_winhttp_loopback (WinHTTP).
    {
        using namespace okayversions::net;
        TempDir t;
        const fs::path bin = t.path / "bin dir";
        const fs::path log = t.path / "curl.log";
        Put(bin / "curl", "#!/bin/sh\necho run >> '" + log.string() + "'\nexit 0\n");
        fs::permissions(bin / "curl", fs::perms::owner_all);
        const char* oldPath = std::getenv("PATH");
        const std::string saved = oldPath ? oldPath : "";
        setenv("PATH", (bin.string() + ":" + saved).c_str(), 1);
        const fs::path dest = t.path / "dl dir \xC3\xA4" / "file.part";
        Put(dest, "old");
        std::vector<std::uint64_t> bytes;
        auto onBytes = [&](std::uint64_t b) { bytes.push_back(b); };
        DownloadResult r = DownloadFile("https://example.test/v2.850.1/OkayEngine.exe", dest, 1000, onBytes, [] { return false; });
        CHECK(r.status == DownloadStatus::Failed && Has(r.error, "no-client") && !fs::exists(dest) && bytes.empty());
        r = DownloadFile("http://127.0.0.1:8080/a.exe", dest, 1000, onBytes, [] { return false; });
        CHECK(r.status == DownloadStatus::Failed && Has(r.error, "no-client"));
        // Not allowed addresses never reach any client.
        for (const char* url : {"http://example.test/x", "file:///etc/passwd", "https://example.test/a b", "https://example.test/$(id)", ""}) {
            CHECK(DownloadFile(url, dest, 1000, onBytes, [] { return false; }).status == DownloadStatus::Failed);
        }
        // The real download function inside a real install: it fails cleanly and leaves nothing behind.
        const fs::path launcher = MakeLauncher(t.path, "2.856.0");
        const Index idx = ParseIndex(IndexJson({EntryJson("2.850.1", "lts", true)}, "2.856.0", "2.850.1"));
        IO io;
        io.download = &DownloadFile;
        const Result res = Install(launcher, PlanFor(idx, "2.850.1", launcher), {}, io);
        CHECK(res.outcome == Outcome::Failed && !fs::exists(okayver::VersionsDir(launcher) / "2.850.1") && NoScratch(launcher));
        CHECK(!fs::exists(log));   // curl never ran

        // RunProcess on its own.
        RunResult rr = RunProcess({"sh", "-c", "exit 3"}, [] { return true; });
        CHECK(rr.started && !rr.stopped && rr.exitCode == 3);
        rr = RunProcess({"no-such-program-okay-versions"}, [] { return true; });
        CHECK(!rr.started);
        rr = RunProcess({}, [] { return true; });
        CHECK(!rr.started);
        rr = RunProcess({"sleep", "60"}, [] { return false; }, 10);
        CHECK(rr.started && rr.stopped);

        setenv("PATH", saved.c_str(), 1);
    }
#endif

    // ---- the self-updater (launcher/UpdaterCore.hpp): a fake server, every failure mode, the install is never touched ----------
    TEST_STEP("the self-updater (launcher/UpdaterCore.hpp): a fake server, every failure mode, the install is never touched");
    RUN_SUITE("updater requires checksums and fails loudly");
    {
        TempDir t;
        const fs::path dest = t.path / "Tools" / "OkayEngine.exe";
        const std::string oldBody(200, 'O'), newBody(300, 'N');
        auto reset = [&] { std::error_code ec; fs::remove_all(t.path / "Tools", ec); Put(dest, oldBody); };
        auto untouched = [&] {
            std::error_code ec;
            return Get(dest) == oldBody && !fs::exists(fs::path(dest.string() + ".new"), ec) && !fs::exists(fs::path(dest.string() + ".old"), ec);
        };
        std::map<std::string, std::string> server;     // url -> body; a url that is absent is a 404
        okayupdater::FetchFn fetch = [&](const std::string& url, const fs::path& to, std::string& err) {
            auto it = server.find(url);
            if (it == server.end()) { err = "HTTP 404 not found"; return false; }
            Put(to, it->second);
            return true;
        };
        FileInfo good; good.size = newBody.size(); good.sha256 = Sha(newBody);
        const std::string url = "https://example.invalid/v/OkayEngine.exe";

        // 1. the happy path: staged, verified, swapped, old file kept aside only when asked.
        reset(); server[url] = newBody;
        okayupdater::Outcome st = okayupdater::Stage("OkayEngine.exe", url, dest, &good, fetch);
        CHECK(st.ok && Get(dest) == oldBody);                                   // staging alone never replaces
        okayupdater::Outcome cm = okayupdater::Commit("OkayEngine.exe", dest, 1, false);
        CHECK(cm.ok && Get(dest) == newBody);

        // 2. checksum mismatch (right size, wrong bytes: a corrupt or swapped file)
        reset(); server[url] = std::string(newBody.size(), 'X');
        st = okayupdater::Stage("OkayEngine.exe", url, dest, &good, fetch);
        CHECK(!st.ok && Has(st.reason, "OkayEngine.exe") && Has(st.reason, "checksum does not match") && Has(st.reason, "unchanged") && untouched());

        // 3. truncated download (size mismatch)
        reset(); server[url] = newBody.substr(0, 120);
        st = okayupdater::Stage("OkayEngine.exe", url, dest, &good, fetch);
        CHECK(!st.ok && Has(st.reason, "120 bytes") && Has(st.reason, "300") && untouched());

        // 4. 404 / unreachable: the reason from the server is in the message
        reset(); server.erase(url);
        st = okayupdater::Stage("OkayEngine.exe", url, dest, &good, fetch);
        CHECK(!st.ok && Has(st.reason, "Could not download OkayEngine.exe") && Has(st.reason, "404") && untouched());

        // 5. missing checksum: refused BEFORE any download (the fake server must not even be asked)
        reset(); server[url] = newBody;
        int asked = 0;
        okayupdater::FetchFn counting = [&](const std::string& u, const fs::path& to, std::string& e) { ++asked; return fetch(u, to, e); };
        FileInfo noHash; noHash.size = newBody.size();
        st = okayupdater::Stage("OkayEngine.exe", url, dest, &noHash, counting);
        CHECK(!st.ok && Has(st.reason, "no valid SHA-256") && Has(st.reason, "publish-supabase.sh") && asked == 0 && untouched());
        FileInfo badHash = noHash; badHash.sha256 = "abc123";                    // not 64 hex digits
        st = okayupdater::Stage("OkayEngine.exe", url, dest, &badHash, counting);
        CHECK(!st.ok && asked == 0 && untouched());
        st = okayupdater::Stage("OkayEngine.exe", url, dest, nullptr, counting);   // the file is not in the index at all
        CHECK(!st.ok && Has(st.reason, "does not list this file") && asked == 0 && untouched());

        // 6. a hash with the right size but nothing else is still refused when the size is unlisted (0) and bytes differ
        reset(); server[url] = std::string(300, 'Z');
        FileInfo hashOnly; hashOnly.sha256 = Sha(newBody);
        st = okayupdater::Stage("OkayEngine.exe", url, dest, &hashOnly, fetch);
        CHECK(!st.ok && Has(st.reason, "checksum does not match") && untouched());

        // 7. a corrupt / empty archive body served with a 200
        reset(); server[url] = "";
        st = okayupdater::Stage("OkayEngine.exe", url, dest, &good, fetch);
        CHECK(!st.ok && untouched());

        // 8. the replace itself fails: the old file is put back, the reason is reported
        reset(); server[url] = newBody;
        st = okayupdater::Stage("OkayEngine.exe", url, dest, &good, fetch);
        CHECK(st.ok);
        cm = okayupdater::Commit("OkayEngine.exe", dest, 100000, false);          // staged file is below the minimum size: refused
        CHECK(!cm.ok && Has(cm.reason, "Could not replace OkayEngine.exe") && Has(cm.reason, "too small") && Get(dest) == oldBody);
        CHECK(!fs::exists(fs::path(dest.string() + ".new")));
#if !defined(_WIN32)
        reset(); server[url] = newBody;
        CHECK(okayupdater::Stage("OkayEngine.exe", url, dest, &good, fetch).ok);
        setenv(okay::restart::kFailAfterBackupEnv, "1", 1);                       // fail after the old file was moved aside
        cm = okayupdater::Commit("OkayEngine.exe", dest, 1, true);
        unsetenv(okay::restart::kFailAfterBackupEnv);
        CHECK(!cm.ok && Has(cm.reason, "previous") && Get(dest) == oldBody && !fs::exists(fs::path(dest.string() + ".old")));
        okayupdater::Discard(dest);
        CHECK(untouched());
#endif

        // 9. the index itself: not loaded, fallback (no checksums), version missing
        Index none;                                                                // ok = false
        none.error = "no versions.json";
        CHECK(Has(okayupdater::IndexProblem(none, nullptr, "2.9.0"), "never installed without checksums"));
        const Index good_idx = ParseIndex("{\"schema\":1,\"latest\":\"2.9.0\",\"versions\":[{\"version\":\"2.9.0\",\"files\":{\"OkayEngine.exe\":{\"size\":300,\"sha256\":\"" + Sha(newBody) + "\"}}}]}");
        CHECK(good_idx.ok && okayupdater::IndexProblem(good_idx, good_idx.Find("2.9.0"), "2.9.0").empty());
        CHECK(Has(okayupdater::IndexProblem(good_idx, good_idx.Find("9.9.9"), "9.9.9"), "does not list v9.9.9"));
        const Index fb = FallbackIndex("2.9.0\n", "", false);                   // built from VERSION.txt: no checksums
        const Entry* fe = fb.Find("2.9.0");
        CHECK(!fb.ok || !fe || !okayupdater::RequireChecksum("OkayEngine.exe", fe->files.count("OkayEngine.exe") ? &fe->files.at("OkayEngine.exe") : nullptr).empty());
    }

    // ---- the Versions page: the request banner and test builds in "Available to install" ----------------------------------------------
    TEST_STEP("the Versions page: the request banner and test builds in \"Available to install\"");
    {
        // The banner (owner, 2026-11-25): a test build v2.903.8.114 was running and a request for a v2.903.x project said "The editor needs
        // v2.903.x ... Install v2.903.8 below." The running editor IS of that line, so it opens those projects: nothing to install.
        CHECK(okayver::SameLine("2.903.8.114", "2.903.6") && okayver::LineOf("2.903.8.114") == "2.903");
        RequestBanner b = DescribeRequest("2.903.8.114", "2.903.8.114", {}, true, true, "2.903.8");
        CHECK(b.kind == RequestBanner::Running && b.Satisfied());
        CHECK(!Has(b.text, "The editor needs") && !Has(b.text, "Install ") && Has(b.text, "v2.903.8.114 (test build)") && Has(b.text, "v2.903.x"));
        b = DescribeRequest("2.903.6", "2.903.8.114", {}, true, true, "2.903.6");           // an older patch of the running line
        CHECK(b.kind == RequestBanner::Running && !Has(b.text, "Install"));
        b = DescribeRequest("2.903.6", "2.903.8", {}, false, false, "");                    // a release of the line, list not read yet: still nothing to wait for
        CHECK(b.kind == RequestBanner::Running);
        b = DescribeRequest("2.903.6", "2.904.0", {}, true, true, "2.903.8");               // another line: install it
        CHECK(b.kind == RequestBanner::Install && !b.Satisfied() && Has(b.text, "needs v2.903.x") && Has(b.text, "Install v2.903.8 below"));
        b = DescribeRequest("2.903.6", "2.904.0", {"2.903.7"}, true, true, "2.903.8");      // installed next to it
        CHECK(b.kind == RequestBanner::Installed && b.Satisfied() && Has(b.text, "v2.903.7"));
        b = DescribeRequest("2.903.6", "", {}, true, true, "2.903.8");                      // a development build is no line
        CHECK(b.kind == RequestBanner::Install);
        CHECK(DescribeRequest("2.903.6", "2.904.0", {}, false, false, "").kind == RequestBanner::Looking);
        CHECK(DescribeRequest("2.903.6", "2.904.0", {}, true, false, "").kind == RequestBanner::Unreadable);
        CHECK(DescribeRequest("2.903.6", "2.904.0", {}, true, true, "").kind == RequestBanner::NotListed);
        CHECK(DescribeRequest("", "2.904.0", {}, true, true, "").kind == RequestBanner::None);

        // Test builds next to releases.
        using namespace okaytestlists;
        const std::string e1 = std::string(64, 'a');
        const Index rel = ParseIndex(List({ListEntry("2.903.8", "2026-11-24", true, Files(e1), ",\"channel\":\"latest\""),
                                           ListEntry("2.903.7", "2026-11-23", true, Files(e1)),
                                           ListEntry("2.903.5", "2026-11-21", false, Files(e1))}, "2.903.8"));
        const Index dev = ParseIndex(List({ListEntry("2.903.8.112", "2026-11-25", true, Files(e1, false), ",\"branch\":\"claude/x\""),
                                           ListEntry("2.903.8.114", "2026-11-25", true, Files(e1), ",\"branch\":\"claude/launcher-fix\",\"sha\":\"abcdef1234\""),
                                           ListEntry("2.903.8.113", "2026-11-25", false, Files(e1))}), IndexKind::TestBuilds);
        CHECK(rel.ok && rel.versions.size() == 3 && dev.ok && dev.versions.size() == 3);

        std::vector<AvailableRow> rows = AvailableRows(rel, Index{}, "2.903.8", {});        // test builds off: releases only, as before
        CHECK(rows.size() == 2 && rows[0].entry->version == "2.903.7" && rows[1].entry->version == "2.903.5" && !rows[0].testBuild);
        CHECK(rows.size() == 2 && rows[0].downloadable && !rows[1].downloadable && Has(rows[1].detail, "can't be downloaded any more"));
        CHECK(rows.size() == 2 && Has(rows[0].detail, "2026-11-23") && Has(rows[0].detail, "about ") && rows[0].checkable);

        rows = AvailableRows(rel, dev, "2.903.7", {"2.903.5"});                             // on: releases, then test builds, running and installed left out
        std::vector<std::string> order;
        for (const AvailableRow& r : rows) order.push_back(r.entry->version + (r.testBuild ? "t" : ""));
        CHECK((order == std::vector<std::string>{"2.903.8", "2.903.8.114t", "2.903.8.113t", "2.903.8.112t"}));
        CHECK(rows.size() == 4 && rows[1].downloadable && rows[1].checkable && Has(rows[1].detail, "Test build of launcher-fix (abcdef1)") && Has(rows[1].detail, "2026-11-25"));
        CHECK(rows.size() == 4 && !rows[2].downloadable && Has(rows[2].detail, "can't be downloaded any more"));   // pruned from the bucket
        CHECK(rows.size() == 4 && !rows[3].checkable && Has(rows[3].detail, "no checksum"));
        rows = AvailableRows(rel, dev, "2.903.8.114", {});                                  // the running test build is not offered again
        for (const AvailableRow& r : rows) CHECK(r.entry->version != "2.903.8.114");

        // Installing one: from <bucket>/dev/, the same checksum rules as a release.
        const std::string bucket = "https://example.invalid/storage/v1/object/public/releases/";
        InstallPlan pl = PlanInstall(rel, dev, "2.903.8.114", bucket, fs::path(), false);
        CHECK(pl.ok && pl.version == "2.903.8.114" && pl.files.size() == 2);
        CHECK(pl.ok && pl.files[0].urls.size() == 1 && pl.files[0].urls[0] == bucket + "dev/v2.903.8.114/OkayEngine.exe" && pl.files[0].sha256 == e1 && pl.files[0].verified);
        pl = PlanInstall(rel, dev, "2.903.8.113", bucket, fs::path(), false);              // not in the bucket any more
        CHECK(!pl.ok && Has(pl.error, "can't be downloaded any more"));
        pl = PlanInstall(rel, dev, "2.903.8.112", bucket, fs::path(), false);              // no checksum: REQUIRED
        CHECK(!pl.ok && Has(pl.error, "no checksum"));
        pl = PlanInstall(rel, Index{}, "2.903.8.114", bucket, fs::path(), false);          // test builds off: never planned
        CHECK(!pl.ok && Has(pl.error, "test build"));
        pl = PlanInstall(rel, dev, "2.903.7", bucket, fs::path(), false);                  // a release still comes from the releases list
        CHECK(pl.ok && pl.files[0].urls[0] == bucket + "v2.903.7/OkayEngine.exe");
        CHECK(!PlanInstall(dev, dev, "2.903.7", bucket, fs::path(), false).ok);           // the test builds' list can never plan a release

        // The whole store with test builds, on a temp launcher folder (owner, 2026-11-26: "glitched where you manage what you have installed and
        // uninstall"): install one from dev/, it is listed with its size and "installed"; keeping the running test build on an update; pruning
        // removes only kept copies; Remove takes exactly that folder, refuses the running one and one in use, and the list follows.
        {
            TempDir tt;
            const fs::path launcher = MakeLauncher(tt.path, "2.903.8.115");
            Server srv;
            for (const std::string v : {"2.903.8.114", "2.903.8.113"})
                for (const char* f : {"OkayEngine.exe", "OkaySpacePlayer.exe"}) srv.files[kBucket + std::string("dev/v") + v + "/" + f] = Body(v, f);
            const Index devList = ParseIndex(IndexJson({EntryJson("2.903.8.115", "", true), EntryJson("2.903.8.114", "", true), EntryJson("2.903.8.113", "", true)}, "", ""), IndexKind::TestBuilds);
            const Index noReleases = ParseIndex(IndexJson({EntryJson("2.903.8", "latest", true)}, "2.903.8", ""));
            CHECK(devList.ok && devList.versions.size() == 3 && noReleases.ok);
            const InstallPlan tp = PlanInstall(noReleases, devList, "2.903.8.114", kBucket, launcher / "Tools" / "SDL2.dll", true);
            CHECK(tp.ok && tp.files.size() == 3 && tp.files[0].urls.size() == 1 && tp.files[0].urls[0] == kBucket + std::string("dev/v2.903.8.114/OkayEngine.exe"));
            Result ir = Install(launcher, tp, {}, MakeIO(srv));
            CHECK(ir.outcome == Outcome::Installed && Complete(launcher, "2.903.8.114") && NoScratch(launcher) && NoPartFiles(launcher));
            std::vector<Installed> li = ListInstalled(launcher);
            CHECK(li.size() == 1 && li[0].version == "2.903.8.114" && li[0].source == "installed" && li[0].bytes > 0 && DiskUsage(launcher) >= li[0].bytes);
            // A failed test-build install (the player is not on the server) leaves no folder and nothing listed.
            srv.files.erase(kBucket + std::string("dev/v2.903.8.113/OkaySpacePlayer.exe"));
            ir = Install(launcher, PlanInstall(noReleases, devList, "2.903.8.113", kBucket, launcher / "Tools" / "SDL2.dll", true), {}, MakeIO(srv));
            CHECK(ir.outcome == Outcome::Failed && !fs::exists(okayver::VersionsDir(launcher) / "2.903.8.113") && NoScratch(launcher) && ListInstalled(launcher).size() == 1);
            // The update from 115 keeps 115 (a test build has a version to keep), and pruning with "keep 1" never takes what the person installed.
            const Result kr = KeepCurrent(launcher, "2.903.8.115", FindCurrentInstall(launcher), 1, true);
            CHECK(kr.outcome == Outcome::Installed && okayver::IsInstalled(launcher, "2.903.8.115"));
            li = ListInstalled(launcher);
            CHECK(li.size() == 2 && li[0].version == "2.903.8.115" && li[0].source == "kept" && li[1].source == "installed");
            CHECK(PlanPrune(li, 0, "", {}) == std::vector<std::string>{"2.903.8.115"});            // keep 0: only the kept copy is a candidate
            CHECK(PlanPrune(li, 1, "", {}).empty());
            // Remove: refused for the running version and one in use; otherwise exactly that folder goes and the list follows.
            RemoveGuards g;
            g.running = "2.903.8.115";
            CHECK(Remove(launcher, "2.903.8.115", g).outcome == Outcome::Refused && okayver::IsInstalled(launcher, "2.903.8.115"));
            g.inUse = [](const std::string& v) { return v == "2.903.8.114"; };
            CHECK(Remove(launcher, "2.903.8.114", g).outcome == Outcome::Refused && okayver::IsInstalled(launcher, "2.903.8.114"));
            g.inUse = nullptr;
            const auto toolsSnap = Snapshot(launcher / "Tools");
            const Result rr = Remove(launcher, "2.903.8.114", g);
            CHECK(rr.outcome == Outcome::Removed && !fs::exists(okayver::VersionsDir(launcher) / "2.903.8.114") && NoScratch(launcher));
            CHECK(Snapshot(launcher / "Tools") == toolsSnap && okayver::IsInstalled(launcher, "2.903.8.115") && ListInstalled(launcher).size() == 1);
            // "Open with" that version: the kept editor's path and the arguments.
            CHECK(okayver::InstalledEditorPath(launcher, "2.903.8.115") == okayver::VersionsDir(launcher) / "2.903.8.115" / "Tools" / okayver::EditorExeName());
            const auto choices = OpenWithChoices("2.903.8.114", okayver::InstalledVersions(launcher), "2.903.8.116");
            CHECK(choices.size() == 1 && choices[0].version == "2.903.8.115" && choices[0].sameLine);
        }

        // Only the newest 3 releases and the newest 3 test builds are offered and installed (owner, 2026-11-26); installed ones stay installed.
        {
            std::vector<std::string> re, te;
            for (int i = 1; i <= 5; ++i) re.push_back(ListEntry("2.90" + std::to_string(i) + ".0", "2026-11-2" + std::to_string(i), true, Files(e1)));
            for (int i = 1; i <= 5; ++i) te.push_back(ListEntry("2.905.0." + std::to_string(i), "2026-11-26", true, Files(e1)));
            const Index r5 = ParseIndex(List(re, "2.905.0")), t5 = ParseIndex(List(te), IndexKind::TestBuilds);
            CHECK(r5.ok && r5.versions.size() == 5 && t5.ok && t5.versions.size() == 5);
            CHECK(InstallableWindow(r5, false).size() == 3 && InstallableWindow(t5, true).size() == (std::size_t)okay::testbuild::kKept && okay::testbuild::kKept == 3);
            std::vector<std::string> got;
            for (const AvailableRow& r : AvailableRows(r5, t5, "", {})) got.push_back(r.entry->version);
            CHECK((got == std::vector<std::string>{"2.905.0", "2.904.0", "2.903.0", "2.905.0.5", "2.905.0.4", "2.905.0.3"}));
            got.clear();                                                                       // running the newest and having one installed: fewer rows, never older ones
            for (const AvailableRow& r : AvailableRows(r5, t5, "2.905.0.5", {"2.904.0"})) got.push_back(r.entry->version);
            CHECK((got == std::vector<std::string>{"2.905.0", "2.903.0", "2.905.0.4", "2.905.0.3"}));
            got.clear();
            for (const AvailableRow& r : AvailableRows(r5, Index{}, "", {})) got.push_back(r.entry->version);   // test builds off: the 3 releases only
            CHECK((got == std::vector<std::string>{"2.905.0", "2.904.0", "2.903.0"}));
            CHECK(PlanInstall(r5, t5, "2.903.0", bucket, fs::path(), false).ok);
            InstallPlan old = PlanInstall(r5, t5, "2.902.0", bucket, fs::path(), false);        // the 4th newest release
            CHECK(!old.ok && Has(old.error, "newest 3 releases"));
            old = PlanInstall(r5, t5, "2.905.0.2", bucket, fs::path(), false);                 // the 4th newest test build
            CHECK(!old.ok && Has(old.error, "newest 3 test builds"));
            Index lts5 = r5;                                                                    // the LTS head is installed by the channel card whatever its age
            lts5.lts = "2.901.0";
            CHECK(PlanInstall(lts5, t5, "2.901.0", bucket, fs::path(), false).ok);
            // A request for an old line: it is not offered, and the banner says so instead of "Install ... below".
            CHECK(Has(DescribeRequest("2.901.0", "2.905.0", {}, true, true, "").text, "newest 3 releases"));
        }

        // The automatic test-build update follows main only (owner, 2026-11-26: "fix that so updates are installed in order or together"). Branch build 127
        // (claude/okaycc-29) finished after main build 126 and replaced it; it must stay installable by hand, but never be the automatic update.
        {
            const std::string m = ",\"branch\":\"main\"", b = ",\"branch\":\"claude/okaycc-29\"";
            const Index d = ParseIndex(List({ListEntry("2.903.8.127", "2026-11-26", true, Files(e1), b),
                                             ListEntry("2.903.8.126", "2026-11-26", true, Files(e1), m)}), IndexKind::TestBuilds);
            CHECK(d.ok && d.versions.size() == 2);
            CHECK(TestBuildHead(d, "2.903.8.125") == "2.903.8.126");       // on 125: the newest main build, not the newer branch build
            CHECK(TestBuildHead(d, "2.903.8") == "2.903.8.126");           // on the release: the same
            CHECK(TestBuildHead(d, "") == "2.903.8.126");
            CHECK(TestBuildHead(d, "2.903.8.126").empty());                // already on it
            CHECK(TestBuildHead(d, "2.903.8.127").empty());                // on the branch build: nothing until a newer main build exists (never lower)
            std::vector<std::string> got;                                  // the branch build stays listed and installable by hand
            for (const Entry* e : InstallableWindow(d, true)) got.push_back(e->version);
            CHECK((got == std::vector<std::string>{"2.903.8.127", "2.903.8.126"}));
            CHECK(PlanInstall(Index{}, d, "2.903.8.127", bucket, fs::path(), false).ok);
            const Index d2 = ParseIndex(List({ListEntry("2.903.8.128", "2026-11-26", true, Files(e1), m), ListEntry("2.903.8.127", "2026-11-26", true, Files(e1), b),
                                              ListEntry("2.903.8.126", "2026-11-26", true, Files(e1), m)}), IndexKind::TestBuilds);
            CHECK(TestBuildHead(d2, "2.903.8.127") == "2.903.8.128" && TestBuildHead(d2, "2.903.8.125") == "2.903.8.128");
            // Branch builds only: no automatic update at all (never a fall back to a branch build).
            const Index br = ParseIndex(List({ListEntry("2.903.8.127", "2026-11-26", true, Files(e1), b), ListEntry("2.903.8.120", "2026-11-26", true, Files(e1))}),
                                        IndexKind::TestBuilds);
            CHECK(br.ok && br.versions.size() == 2 && TestBuildHead(br, "2.903.8.100").empty());
            // Only an installable main build counts: pruned (not in the bucket) or missing a checksum is skipped, the next main build is offered.
            const Index gone = ParseIndex(List({ListEntry("2.903.8.130", "2026-11-26", false, Files(e1), m), ListEntry("2.903.8.129", "2026-11-26", true, Files(e1, false), m),
                                                ListEntry("2.903.8.128", "2026-11-26", true, Files(e1), m)}), IndexKind::TestBuilds);
            CHECK(TestBuildHead(gone, "2.903.8.127") == "2.903.8.128" && TestBuildHead(gone, "2.903.8.128").empty());
            CHECK(TestBuildHead(Index{}, "").empty());
            // "main" exactly: a branch called main-fix or claude/main is a branch build.
            const Index lookalike = ParseIndex(List({ListEntry("2.903.8.131", "2026-11-26", true, Files(e1), ",\"branch\":\"main-fix\""),
                                                     ListEntry("2.903.8.130", "2026-11-26", true, Files(e1), ",\"branch\":\"claude/main\"")}), IndexKind::TestBuilds);
            CHECK(TestBuildHead(lookalike, "").empty());
        }
    }

    // ---- which version a program really is (owner, 2026-11-25: "the launcher is on 115 but the editor is on 114") ------------------------
    TEST_STEP("which version a program really is (owner, 2026-11-25: \"the launcher is on 115 but the editor is on 114\")");
    {
        // A version resource's String block as cmake/okay_version.rc.in makes it: wLength, wValueLength, wType = 1, "ProductVersion" + 0 in UTF-16LE,
        // padding to 4 bytes, the value + 0 in UTF-16LE.
        auto u16 = [](const std::string& t) { std::string o; for (char c : t) { o += c; o += '\0'; } return o; };
        auto block = [&](const std::string& value, unsigned type = 1) {
            std::string key = u16("ProductVersion") + std::string(2, '\0');
            std::string val = u16(value) + std::string(2, '\0');
            std::string b(6, '\0');
            b += key;
            while (b.size() % 4) b += '\0';
            b += val;
            while (b.size() % 4) b += '\0';
            const unsigned len = (unsigned)b.size(), vlen = (unsigned)value.size() + 1;
            b[0] = (char)(len & 0xFF); b[1] = (char)(len >> 8); b[2] = (char)(vlen & 0xFF); b[3] = (char)(vlen >> 8); b[4] = (char)type;
            return b;
        };
        const std::string junk(1000, 'x');
        CHECK(okayupdater::ProgramVersionInBytes(junk + block("2.903.8.115") + junk) == "2.903.8.115");
        CHECK(okayupdater::ProgramVersionInBytes(junk + block("2.903.8") + junk + block("2.903.8.115")) == "2.903.8.115");   // the last one wins
        CHECK(okayupdater::ProgramVersionInBytes(junk).empty());
        CHECK(okayupdater::ProgramVersionInBytes(junk + block("2.903.8.115", 0)).empty());     // not a text value
        CHECK(okayupdater::ProgramVersionInBytes(junk + block("not a version")).empty());
        CHECK(okayupdater::ProgramVersionInBytes(block("2.903.8.115").substr(0, 40)).empty());  // cut off before the value ends
        TempDir td;
        const fs::path exe = td.path / "OkayEngine.exe";
        // The block straddles the first two 4 MiB pieces the file reader takes (they overlap by 512 bytes, the second starts at 4 MiB - 512).
        std::string body((4u << 20) - 40, 'M');
        body += block("2.903.8.114");
        body += std::string(3u << 20, 'Z');
        Put(exe, body);
        CHECK(okayupdater::ProgramVersion(exe) == "2.903.8.114");
        CHECK(okayupdater::ProgramVersion(td.path / "missing.exe").empty());
        Put(exe, std::string(5000, 'L'));                                                      // a program without a version resource (a Linux build)
        CHECK(okayupdater::ProgramVersion(exe).empty());

        // The launcher says 115; the editor really is 114: it is found, said plainly, and what fixes it is named. Unknown never counts as wrong.
        const auto mm = okayupdater::MismatchedPrograms("2.903.8.115", {{"OkayEngine.exe", "2.903.8.114"}, {"OkaySpacePlayer.exe", "2.903.8.115"}, {"OkaySpace.exe", ""}});
        CHECK(mm.size() == 1 && mm[0].first == "OkayEngine.exe" && mm[0].second == "2.903.8.114");
        CHECK(okayupdater::MismatchedPrograms("2.903.8.115", {{"OkayEngine.exe", ""}, {"OkaySpacePlayer.exe", "2.903.8.115"}}).empty());
        CHECK(okayupdater::MismatchedPrograms("", {{"OkayEngine.exe", "2.903.8.114"}}).empty());          // a development build: nothing to compare
        const std::string why = okayupdater::MismatchSentence("2.903.8.115", mm);
        CHECK(Has(why, "v2.903.8.115 (test build)") && Has(why, "the editor is still v2.903.8.114 (test build)") && Has(why, "Repair"));
        CHECK(okayupdater::MismatchSentence("2.903.8.115", {}).empty());
    }

    // ---- "Skip this version" and "a test build can be ahead of a release" (owner, 2026-11-26) ----------------------------------------------
    TEST_STEP("\"Skip this version\" and \"a test build can be ahead of a release\" (owner, 2026-11-26)");
    RUN_SUITE("skip a version, and a release behind a test build");
    {
        // launcher.cfg: the skipped version goes round, normalized; a default launcher.cfg is unchanged; junk is not a version.
        Settings s;
        CHECK(s.skippedVersion.empty());
        CHECK(ApplySettingLine(s, "skipped_version", "v2.904.0") && s.skippedVersion == "2.904.0");
        CHECK(ApplySettingLine(s, "skipped_version", "junk") && s.skippedVersion.empty());
        CHECK(ApplySettingLine(s, "skipped_version", "2.904.0.7") && s.skippedVersion == "2.904.0.7");   // a test build is skipped by its version too
        std::ostringstream out;
        WriteSettings(s, out);
        CHECK(Has(out.str(), "skipped_version=2.904.0.7\n"));
        CHECK(RoundTrip(s).skippedVersion == "2.904.0.7");
        std::ostringstream dflt;
        WriteSettings(Settings{}, dflt);
        CHECK(!Has(dflt.str(), "skipped_version"));

        // versions.json and dev/versions.json: "mainCount" (the build's place on main, git rev-list --count) and "mainSha"; old lists have neither.
        using namespace okaytestlists;
        const std::string e1 = std::string(64, 'a'), sha40 = std::string(40, 'c');
        const Index rel = ParseIndex(List({ListEntry("2.904.0", "2026-11-26", true, Files(e1), ",\"mainCount\":1490,\"mainSha\":\"" + sha40 + "\""),
                                           ListEntry("2.903.8", "2026-11-25", true, Files(e1)),
                                           ListEntry("2.903.7", "2026-11-24", true, Files(e1), ",\"mainCount\":\"12\""),
                                           ListEntry("2.903.6", "2026-11-23", true, Files(e1), ",\"mainCount\":-5")}, "2.904.0"));
        CHECK(rel.ok && rel.versions.size() == 4);
        CHECK(rel.Find("2.904.0") && rel.Find("2.904.0")->mainCount == 1490 && rel.Find("2.904.0")->mainSha == sha40);
        CHECK(rel.Find("2.903.8") && rel.Find("2.903.8")->mainCount == 0 && rel.Find("2.903.8")->mainSha.empty());   // old entry: not known
        CHECK(rel.Find("2.903.7") && rel.Find("2.903.7")->mainCount == 0);                                            // not a number: not known
        CHECK(rel.Find("2.903.6") && rel.Find("2.903.6")->mainCount == 0);
        const Index dev = ParseIndex(List({ListEntry("2.903.8.140", "2026-11-26", true, Files(e1), ",\"branch\":\"main\",\"mainCount\":1500"),
                                           ListEntry("2.903.8.139", "2026-11-26", true, Files(e1), ",\"branch\":\"main\"")}), IndexKind::TestBuilds);
        CHECK(dev.ok && dev.Find("2.903.8.140") && dev.Find("2.903.8.140")->mainCount == 1500 && dev.Find("2.903.8.139")->mainCount == 0);

        // The decision: what the update check does with the version it found.
        using okayupdater::Offer;
        using okayupdater::OfferInputs;
        auto decide = [](const std::string& local, const std::string& target, std::uint64_t lm, std::uint64_t tm, const std::string& skipped = "",
                         const std::string& confirmed = "", bool goBack = false) {
            OfferInputs i; i.local = local; i.target = target; i.localMainCount = lm; i.targetMainCount = tm; i.skipped = skipped; i.confirmed = confirmed; i.goBack = goBack;
            return okayupdater::DecideOffer(i);
        };
        CHECK(decide("2.903.8", "2.904.0", 0, 0).kind == Offer::Install);                     // a release over a release: by number, as always
        CHECK(decide("2.904.0", "2.904.0", 0, 0).kind == Offer::Nothing);
        CHECK(decide("2.904.1", "2.904.0", 0, 0).kind == Offer::Nothing);
        CHECK(decide("2.904.0", "", 0, 0).kind == Offer::Nothing);
        // Skipped: never installed by itself, a NEWER one is offered as usual, and pressing Install on it installs it.
        CHECK(decide("2.903.8", "2.904.0", 0, 0, "2.904.0").kind == Offer::Skipped);
        CHECK(Has(decide("2.903.8", "2.904.0", 0, 0, "2.904.0").note, "v2.904.0 is available (skipped)"));
        CHECK(decide("2.903.8", "2.904.1", 0, 0, "2.904.0").kind == Offer::Install);
        CHECK(decide("2.903.8", "2.904.0", 0, 0, "2.904.0", "2.904.0").kind == Offer::Install);
        CHECK(decide("2.904.0.5", "2.904.0.7", 0, 0, "2.904.0.7").kind == Offer::Skipped);     // a test build is skipped the same way
        CHECK(decide("2.904.0.5", "2.904.0.8", 0, 0, "2.904.0.7").kind == Offer::Install);
        // A test build that is AHEAD of the release (more of main in it): no offer, and the plain line instead.
        const Offer behind = decide("2.903.8.140", "2.904.0", 1500, 1490);
        CHECK(behind.kind == Offer::AlreadyHave);
        CHECK(behind.note == "You already have everything in v2.904.0 (your test build is newer).");
        CHECK(decide("2.903.8.140", "2.904.0", 1500, 1500).kind == Offer::AlreadyHave);       // the same commit: nothing new
        CHECK(decide("2.903.8.140", "2.904.0", 1500, 1490, "", "2.904.0").kind == Offer::AlreadyHave);   // not even on a click (the Versions page installs it side by side)
        // The release is ahead: offered and installed as usual.
        CHECK(decide("2.903.8.140", "2.904.0", 1490, 1500).kind == Offer::Install);
        // Either count unknown: today's rule (the number) but never installed by itself: the person is asked.
        for (const auto& lt : {std::pair<std::uint64_t, std::uint64_t>{0, 1490}, {1500, 0}, {0, 0}}) {
            const Offer o = decide("2.903.8.140", "2.904.0", lt.first, lt.second);
            CHECK(o.kind == Offer::Ask);
            CHECK(!o.note.empty());
            CHECK(decide("2.903.8.140", "2.904.0", lt.first, lt.second, "", "2.904.0").kind == Offer::Install);   // they chose Install now
            CHECK(decide("2.903.8.140", "2.904.0", lt.first, lt.second, "2.904.0").kind == Offer::Skipped);      // skipped wins over asking
        }
        CHECK(decide("2.903.8.140", "2.903.8.139", 1500, 1499).kind == Offer::Nothing);
        // The deliberate way back from a test build is never held back (Settings > Go back to the stable version).
        CHECK(decide("2.903.8.140", "2.904.0", 1500, 1490, "2.904.0", "", true).kind == Offer::Install);
        CHECK(decide("2.904.0.3", "2.904.0", 1500, 1490, "", "", true).kind == Offer::Install);

        // The Versions page: a release that is behind the running test build says so; the skipped version says so.
        const std::vector<AvailableRow> rows = AvailableRows(rel, Index{}, "2.903.8.140", {}, 1500, "2.903.8");
        auto rowOf = [&](const std::string& v) -> const AvailableRow* { for (const AvailableRow& r : rows) if (r.entry->version == v) return &r; return nullptr; };
        CHECK(rowOf("2.904.0") && Has(rowOf("2.904.0")->detail, "older than your test build"));
        CHECK(rowOf("2.903.8") && Has(rowOf("2.903.8")->detail, "skipped") && !Has(rowOf("2.903.8")->detail, "older than your test build"));   // count not known: no claim
        const std::vector<AvailableRow> ahead = AvailableRows(rel, Index{}, "2.903.8.140", {}, 1480, "");
        for (const AvailableRow& r : ahead) CHECK(!Has(r.detail, "older than your test build") && !Has(r.detail, "skipped"));
        const std::vector<AvailableRow> onRelease = AvailableRows(rel, Index{}, "2.903.5", {}, 1500, "");   // a release is running: no test-build words
        for (const AvailableRow& r : onRelease) CHECK(!Has(r.detail, "older than your test build"));
    }

    // ---- the Browser, Script Editor and Visual Script programs (owner, 2026-11-28: "Browser is not installed") ---------------------------
    TEST_STEP("the Browser, Script Editor and Visual Script programs (owner, 2026-11-28: \"Browser is not installed\")");
    // Updates and the Versions page install them when the version list has them with a checksum; an older list without them is no error.
    {
        // OkayConsole.exe (the launcher's Console mode, owner 2026-11-30: "OkayConsole is missing") is the fourth, by the same rules.
        // okay.exe (the engine's command line, tools/okay-cli; owner 2026-12-01: the editor's "Connect to Claude" said "okay program: (not
        // found)" on an updater-made install) is the fifth: the editor's Automation Link and Claude Code start `okay mcp` from Tools/.
        const char* kTools[] = {"OkaySpaceBrowser.exe", "OkaySpaceScriptEditor.exe", "OkaySpaceVisualScript.exe", "OkayConsole.exe", "okay.exe"};
        constexpr std::size_t kNumTools = sizeof(kTools) / sizeof(kTools[0]);
        CHECK(std::string(IndexName(Asset::Browser)) == kTools[0] && std::string(IndexName(Asset::ScriptEditor)) == kTools[1] &&
              std::string(IndexName(Asset::VisualScript)) == kTools[2] && std::string(IndexName(Asset::Console)) == kTools[3] &&
              std::string(IndexName(Asset::CommandLine)) == kTools[4]);
        CHECK(DiskName(Asset::CommandLine) == kTools[4] && IsToolAsset(Asset::CommandLine) && IsSafeFileName(kTools[4]));
        CHECK(okayupdater::ToolLabel(kTools[4]) == "the okay command line");
        CHECK(DiskName(Asset::Browser) == kTools[0] && DiskName(Asset::Console) == kTools[3] && IsToolAsset(Asset::VisualScript) &&
              IsToolAsset(Asset::Console) && !IsToolAsset(Asset::Player) && !IsToolAsset(Asset::Sdl));
        CHECK(std::size(kToolAssets) == kNumTools);
        for (std::size_t i = 0; i < kNumTools; ++i) CHECK(std::string(IndexName(kToolAssets[i])) == kTools[i]);
        // `upTo`: how many of kTools the version lists (3 = a version made before OkayConsole shipped, 4 = one made before okay.exe shipped).
        auto entryWithTools = [&](const std::string& ver, bool tools, const char* badShaFor = nullptr, std::size_t upTo = 5) {
            std::string files = FileJson(ver, "OkayEngine.exe") + ", " + FileJson(ver, "OkaySpacePlayer.exe") + ", " + FileJson(ver, "OkaySpace.exe");
            if (tools)
                for (std::size_t i = 0; i < upTo && i < kNumTools; ++i) {
                    const char* n = kTools[i];
                    if (badShaFor && std::string(badShaFor) == n) files += std::string(", \"") + n + "\": {\"size\": 5, \"sha256\": \"\"}";
                    else files += ", " + FileJson(ver, n);
                }
            return "{\"version\": \"" + ver + "\", \"channel\": \"latest\", \"date\": \"2026-11-28\", \"inBucket\": true, \"files\": {" + files + "}}";
        };
        const Index withTools = ParseIndex(IndexJson({entryWithTools("2.910.0", true), entryWithTools("2.909.8", true, nullptr, 4),
                                                      entryWithTools("2.909.5", true, nullptr, 3), entryWithTools("2.909.0", false)}, "2.910.0", ""));
        const Index oneBad = ParseIndex(IndexJson({entryWithTools("2.910.0", true, "OkaySpaceScriptEditor.exe")}, "2.910.0", ""));
        CHECK(withTools.ok && withTools.Find("2.910.0") && withTools.Find("2.909.8") && withTools.Find("2.909.5") && withTools.Find("2.909.0") && oneBad.ok);

        TempDir t;
        const fs::path launcher = MakeLauncher(t.path, "2.909.0", false);
        // None of the tools is there yet: all five are missing; a version without them cannot give them, one with them can.
        CHECK(okayupdater::MissingTools(launcher).size() == kNumTools);
        CHECK(okayupdater::ToolsNotInVersion(withTools.Find("2.909.0"), launcher).size() == kNumTools);
        CHECK(okayupdater::ToolsNotInVersion(nullptr, launcher).size() == kNumTools);
        CHECK(okayupdater::ToolsNotInVersion(withTools.Find("2.910.0"), launcher).empty());
        {
            const std::vector<std::string> notIn = okayupdater::ToolsNotInVersion(withTools.Find("2.909.8"), launcher);   // made before okay.exe
            CHECK(notIn.size() == 1 && notIn[0] == "okay.exe");
            CHECK(Has(okayupdater::NotInVersionSentence("2.909.8", notIn), "v2.909.8 doesn't include the okay command line"));
            CHECK(Has(okayupdater::MissingToolsSentence("2.909.8", notIn), "Not in this install: the okay command line."));
            // An update to it plans its four tools and no okay.exe (never an error); the Versions page installs it without okay.exe.
            const std::vector<okayupdater::ToolDownload> four = okayupdater::PlanTools(withTools.Find("2.909.8"), launcher, false);
            CHECK(four.size() == 4 && four[3].name == kTools[3]);
            const InstallPlan ip8 = PlanInstall(withTools, "2.909.8", kBucket, fs::path(), false);
            int tools8 = 0;
            for (const PlanFile& f : ip8.files) { if (IsToolAsset(f.asset)) ++tools8; CHECK(f.asset != Asset::CommandLine); }
            CHECK(ip8.ok && tools8 == 4);
        }
        {
            const std::vector<std::string> notIn = okayupdater::ToolsNotInVersion(withTools.Find("2.909.5"), launcher);   // made before OkayConsole
            CHECK(notIn.size() == 2 && notIn[0] == "OkayConsole.exe" && notIn[1] == "okay.exe");
            const std::string say = okayupdater::NotInVersionSentence("2.909.5", notIn);
            CHECK(Has(say, "v2.909.5 doesn't include OkayConsole") && Has(say, "newer test build"));
            CHECK(okayupdater::NotInVersionSentence("2.909.5", {}).empty() && okayupdater::MissingToolsSentence("2.909.5", {}).empty());
            const std::string note = okayupdater::MissingToolsSentence("2.909.5", {"OkayConsole.exe"});
            CHECK(Has(note, "Not in this install: OkayConsole.") && Has(note, "Repair downloads it") && Has(note, "newer test build"));
            CHECK(Has(okayupdater::MissingToolsSentence("2.909.5", {"OkaySpaceBrowser.exe", "OkayConsole.exe"}), "the Browser and OkayConsole. Repair downloads them"));
            // An update to that older version plans its three tools and no OkayConsole or okay.exe (never an error).
            const std::vector<okayupdater::ToolDownload> old = okayupdater::PlanTools(withTools.Find("2.909.5"), launcher, false);
            CHECK(old.size() == 3 && old[2].name == kTools[2]);
        }

        // The update: an older list (no tools) plans none; a new one plans all three into Tools/; a repair only the missing ones.
        CHECK(okayupdater::PlanTools(nullptr, launcher, false).empty());
        CHECK(okayupdater::PlanTools(withTools.Find("2.909.0"), launcher, false).empty());
        CHECK(okayupdater::PlanTools(withTools.Find("2.909.0"), launcher, true).empty());
        std::vector<okayupdater::ToolDownload> plan = okayupdater::PlanTools(withTools.Find("2.910.0"), launcher, false);
        CHECK(plan.size() == kNumTools);
        for (std::size_t i = 0; i < plan.size() && i < kNumTools; ++i)
            CHECK(plan[i].name == kTools[i] && plan[i].dest == launcher / "Tools" / kTools[i] && plan[i].check && plan[i].check->sha256.size() == 64);
        const std::vector<okayupdater::ToolDownload> bad = okayupdater::PlanTools(oneBad.Find("2.910.0"), launcher, false);
        CHECK(bad.size() == kNumTools - 1 && bad[0].name == kTools[0] && bad[1].name == kTools[2] && bad[2].name == kTools[3] && bad[3].name == kTools[4]);   // no usable checksum: that tool is left out, never fetched unchecked

        // Stage every planned tool from a fake server and commit them (the player's rules): they land in Tools/, checked.
        Server srv;
        for (const char* n : kTools) srv.files[kBucket + std::string("v2.910.0/") + n] = Body("2.910.0", n);
        okayupdater::FetchFn fetch = [&](const std::string& url, const fs::path& to, std::string& err) {
            const auto it = srv.files.find(url);
            if (it == srv.files.end()) { err = "404"; return false; }
            Put(to, it->second);
            return true;
        };
        std::vector<okayupdater::CommitItem> items;
        for (const okayupdater::ToolDownload& td : plan) {
            const okayupdater::Outcome st = okayupdater::Stage(td.name, kBucket + std::string("v2.910.0/") + td.name, td.dest, td.check, fetch);
            CHECK(st.ok);
            items.push_back({td.name, td.dest, false});
        }
        CHECK(okayupdater::CommitAll(items, 1).ok);
        for (const char* n : kTools) CHECK(Get(launcher / "Tools" / n) == Body("2.910.0", n) && !fs::exists(launcher / "Tools" / (std::string(n) + ".new")));
        CHECK(okayupdater::MissingTools(launcher).empty() && okayupdater::ToolsNotInVersion(withTools.Find("2.909.0"), launcher).empty());
        // A damaged download is refused and nothing is replaced.
        srv.files[kBucket + std::string("v2.910.0/") + kTools[0]] = "MZ not the published file";
        CHECK(!okayupdater::Stage(kTools[0], kBucket + std::string("v2.910.0/") + kTools[0], plan[0].dest, plan[0].check, fetch).ok);
        CHECK(Get(launcher / "Tools" / kTools[0]) == Body("2.910.0", kTools[0]) && !fs::exists(launcher / "Tools" / (std::string(kTools[0]) + ".new")));

        // A repair: the tools that are there are kept, the missing one is downloaded. One beside the launcher (not in Tools) is replaced where it is.
        fs::remove(launcher / "Tools" / kTools[1]);
        fs::rename(launcher / "Tools" / kTools[2], launcher / kTools[2]);
        plan = okayupdater::PlanTools(withTools.Find("2.910.0"), launcher, true);
        CHECK(plan.size() == 1 && plan[0].name == kTools[1] && plan[0].dest == launcher / "Tools" / kTools[1]);
        plan = okayupdater::PlanTools(withTools.Find("2.910.0"), launcher, false);
        CHECK(plan.size() == kNumTools && plan[2].dest == launcher / kTools[2]);
        // The one beside the launcher counts as there; only the removed one is missing.
        CHECK(okayupdater::MissingTools(launcher) == std::vector<std::string>{kTools[1]});

        // The Versions page: a version that lists them installs them into Versions/<v>/Tools; one that does not installs without them.
        InstallPlan ip = PlanInstall(withTools, "2.910.0", kBucket, fs::path(), false);
        int toolFiles = 0;
        for (const PlanFile& f : ip.files) if (IsToolAsset(f.asset)) { ++toolFiles; CHECK(f.verified && f.sha256.size() == 64 && f.urls.size() == 1); }
        CHECK(ip.ok && toolFiles == (int)kNumTools);
        Server vs;
        vs.AddRelease("2.910.0", true, false);
        for (const char* n : kTools) vs.files[kBucket + std::string("v2.910.0/") + n] = Body("2.910.0", n);
        Result ir = Install(launcher, ip, {}, MakeIO(vs));
        CHECK(ir.outcome == Outcome::Installed);
        for (const char* n : kTools) CHECK(Get(okayver::VersionsDir(launcher) / "2.910.0" / "Tools" / n) == Body("2.910.0", n));
        ip = PlanInstall(withTools, "2.909.0", kBucket, fs::path(), false);
        CHECK(ip.ok && ip.files.size() == 2);   // the editor and the player: an older list without the tools is no error
        ip = PlanInstall(oneBad, "2.910.0", kBucket, fs::path(), false);
        toolFiles = 0;
        for (const PlanFile& f : ip.files) if (IsToolAsset(f.asset)) ++toolFiles;
        CHECK(ip.ok && toolFiles == (int)kNumTools - 1);   // a tool without a usable checksum is left out, the version still installs
        ip = PlanInstall(withTools, "2.909.5", kBucket, fs::path(), false);
        toolFiles = 0;
        for (const PlanFile& f : ip.files) { if (IsToolAsset(f.asset)) ++toolFiles; CHECK(f.asset != Asset::Console && f.asset != Asset::CommandLine); }
        CHECK(ip.ok && toolFiles == 3);         // a version made before OkayConsole installs without it

        // Keeping the current version on update copies the tools that are there (optional).
        const CurrentInstall cur = FindCurrentInstall(launcher);
        CHECK(cur.tools.size() == 4 && cur.tools[0].first == Asset::Browser && cur.tools[1].first == Asset::VisualScript && cur.tools[1].second == launcher / kTools[2] &&
              cur.tools[2].first == Asset::Console && cur.tools[3].first == Asset::CommandLine);
        IO io = MakeIO(vs);
        CHECK(KeepCurrent(launcher, "2.909.0", cur, 1, false, io).outcome == Outcome::Installed);
        const fs::path kept = okayver::VersionsDir(launcher) / "2.909.0" / "Tools";
        CHECK(fs::is_regular_file(kept / kTools[0]) && !fs::exists(kept / kTools[1]) && fs::is_regular_file(kept / kTools[2]) && fs::is_regular_file(kept / kTools[3]) &&
              fs::is_regular_file(kept / kTools[4]));
        CHECK(FindCurrentInstall(t.path / "none").tools.empty());
    }

    // ---- installing through OkayInstaller's core: the record, a crash at every point, the next start's recovery -------------------
    TEST_STEP("installing through OkayInstaller's core: the record, a crash at every point, the next start's recovery");
    {
        TempDir t;
        const fs::path launcher = MakeLauncher(t.path, "2.856.0");
        TwoReleases rel = MakeTwoReleases();
        const Index& idx = rel.idx;
        Server& srv = rel.srv;
        CHECK(Install(launcher, PlanFor(idx, "2.850.0", launcher), {}, MakeIO(srv)).ok());
        const fs::path v0 = okayver::VersionsDir(launcher) / "2.850.0";
        // The record lists every file with its size, SHA-256 and the name it is published under; the editor is put in place last.
        okayinstall::Record rec;
        std::string err;
        CHECK(okayinstall::ParseRecord(Get(v0 / ".okayinstall" / "record.json"), rec, err));
        CHECK(rec.manifest.version == "2.850.0" && rec.manifest.files.size() == 3 && rec.manifest.product == "okayspace-editor");
        CHECK(!rec.manifest.files.empty() && rec.manifest.files.back().path == std::string("Tools/") + okayver::EditorExeName() &&
              rec.manifest.files.back().source == "OkayEngine.exe" && rec.manifest.files.back().sha256 == Sha(EditorOf("2.850.0")));
        CHECK(!okayinstall::HasPending(v0) && !fs::exists(v0 / ".okayinstall" / "staging") && !fs::exists(v0 / ".okayinstall" / "txn"));
        const auto others = Snapshot(v0);

        // Every point of the journal where a power cut can land, and then the next start.
        std::vector<std::string> points;
        {
            TempDir t2;
            const fs::path l2 = MakeLauncher(t2.path, "2.856.0");
            Server s2 = srv.Clone();
            IO io = MakeIO(s2);
            io.crash = [&](const std::string& p) { points.push_back(p); return false; };
            CHECK(Install(l2, PlanFor(idx, "2.850.1", l2), {}, io).ok());
        }
        CHECK(points.size() > 10);
        int rolledBack = 0, finished = 0, editorInPlace = 0, atStart = 0;
        for (std::size_t k = 0; k < points.size(); ++k) {
            const std::string& at = points[k];
            Server s2 = srv.Clone();
            IO io = MakeIO(s2);
            io.crash = [&](const std::string& p) { return p == at; };
            const Result r = Install(launcher, PlanFor(idx, "2.850.1", launcher), {}, io);
            CHECK(!r.ok());
            const fs::path v1 = okayver::VersionsDir(launcher) / "2.850.1";
            CHECK(okayinstall::HasPending(v1));
            // Until the next start the cut-off version is not listed, even when its editor is already in place: not by the Versions page,
            // and not by okayver::InstalledVersions, which the editor's "Open with" reads (stage 7, follow-up 14).
            for (const Installed& i : ListInstalled(launcher)) CHECK(i.version != "2.850.1");
            if (okayver::IsInstalled(launcher, "2.850.1")) ++editorInPlace;
            CHECK(okayver::InstalledVersions(launcher) == std::vector<std::string>{"2.850.0"});
            CHECK(okayver::HasOpenChange(v1));
            CHECK(CutOffInstalls(launcher) == std::vector<fs::path>{v1});
            if (k % 2 == 0) {
                CleanStale(launcher);   // the Versions page opens again
            } else {                    // the launcher starts: the recovery runs on its own thread before any list is shown
                ++atStart;
                StartupRecovery* sr = StartStartupRecovery(launcher);
                CHECK(sr != nullptr);
                FinishStartupRecovery(sr);
                CHECK(StartupRecoveryDone(nullptr));
            }
            CHECK(!okayinstall::HasPending(v1) && NoScratch(launcher));
            if (Complete(launcher, "2.850.1")) {   // the crash came after the commit: finished
                ++finished;
                CHECK(fs::exists(v1 / ".okayinstall" / "record.json"));
                CHECK(Remove(launcher, "2.850.1", RemoveGuards{}).ok());
            } else {                               // rolled back: nothing is left of it
                ++rolledBack;
                CHECK(!fs::exists(v1));
            }
            CHECK(Snapshot(v0) == others && okayver::InstalledVersions(launcher) == std::vector<std::string>{"2.850.0"});
            if (!(Snapshot(v0) == others)) std::cerr << "    (crash at " << at << ")\n";
        }
        CHECK(rolledBack > 0 && finished > 0 && editorInPlace > 0 && atStart > 0);
        // With nothing cut off, the start-up recovery does nothing at all (no thread).
        CHECK(StartStartupRecovery(launcher) == nullptr && CutOffInstalls(launcher).empty() && FinishStartupRecovery(nullptr) == 0);
        // An install of 2.850.1 cut off half-way by a power cut (used twice below).
        auto crashMidInstall = [&]() {
            Server s2 = srv.Clone();
            IO io = MakeIO(s2);
            io.crash = [&](const std::string& p) { return p == points[points.size() / 2]; };
            return !Install(launcher, PlanFor(idx, "2.850.1", launcher), {}, io).ok();
        };
        // okayver::HasOpenChange (header-only, used by the editor) names the core's own files.
        {
            const fs::path vx = okayver::VersionsDir(launcher) / "9.9.9";
            CHECK(okayinstall::JournalPath(vx) == vx / ".okayinstall" / "txn" / "plan.json");
            CHECK(okayinstall::TxnFolder(vx) == vx / ".okayinstall" / "txn");
            CHECK(okayinstall::FullCheckMarker(vx) == vx / ".okayinstall" / "full-check-owed");
        }
        // A version whose journal is damaged beyond reading (stage 7, follow-up 13): the start-up recovery and CleanStale leave it as it is;
        // no list shows it; VersionsNeedingCheck does, until it is set aside and fully checked.
        {
            CHECK(crashMidInstall());
            const fs::path v1 = okayver::VersionsDir(launcher) / "2.850.1";
            Put(okayinstall::JournalPath(v1), "{\"id\": broken");
            const auto before = Snapshot(v1);
            FinishStartupRecovery(StartStartupRecovery(launcher));
            CleanStale(launcher);
            CHECK(Snapshot(v1) == before && okayinstall::HasPending(v1));
            CHECK(okayver::InstalledVersions(launcher) == std::vector<std::string>{"2.850.0"});
            std::vector<NeedsCheck> nc = VersionsNeedingCheck(launcher);
            CHECK(nc.size() == 1 && nc[0].version == "2.850.1" && nc[0].damagedJournal && nc[0].journalFile == okayinstall::JournalPath(v1));
            const okayinstall::SetAsideResult sa = okayinstall::SetAsideDamagedJournal(v1);
            CHECK(sa.ok && !okayinstall::HasPending(v1) && okayinstall::FullCheckOwed(v1));
            nc = VersionsNeedingCheck(launcher);
            CHECK(nc.size() == 1 && !nc[0].damagedJournal);
            CHECK(okayver::InstalledVersions(launcher) == std::vector<std::string>{"2.850.0"});   // still not listed: the check is owed
            CHECK(okayinstall::ClearFullCheckOwed(v1) && VersionsNeedingCheck(launcher).empty());
            fs::remove_all(v1);
        }
        // A crash, then the same install again without a restart in between: it recovers first and goes through.
        {
            CHECK(crashMidInstall());
            CHECK(Install(launcher, PlanFor(idx, "2.850.1", launcher), {}, MakeIO(srv)).ok() && Complete(launcher, "2.850.1"));
            CHECK(!okayinstall::HasPending(okayver::VersionsDir(launcher) / "2.850.1"));
        }
        // Keeping the current editor goes through the core too: its copy has a record, and a crash in it is recovered the same way.
        TempDir t3;
        const fs::path l3 = MakeLauncher(t3.path, "2.855.0");
        IO kio;
        kio.availableSpace = [](const fs::path&, std::error_code& ec) { ec.clear(); return (std::uintmax_t)64 * 1024 * kMiB; };
        kio.crash = [](const std::string& p) { return p == "op2:mid"; };
        CHECK(!KeepCurrent(l3, "2.855.0", FindCurrentInstall(l3), 1, true, kio).ok());
        CHECK(ListInstalled(l3).empty());
        CHECK(CleanStale(l3) == 1 && !fs::exists(okayver::VersionsDir(l3) / "2.855.0"));
        kio.crash = {};
        CHECK(KeepCurrent(l3, "2.855.0", FindCurrentInstall(l3), 1, true, kio).outcome == Outcome::Installed);
        CHECK(fs::exists(okayver::VersionsDir(l3) / "2.855.0" / ".okayinstall" / "record.json") && ListInstalled(l3).size() == 1);
        // A copy cut short (the source changes while it is copied, as a full disk would cut it): refused by the core's check, nothing kept.
        TempDir t4;
        const fs::path l4 = MakeLauncher(t4.path, "2.855.0");
        IO cut = kio;
        cut.fail = [&](const std::string& s) {
            if (s == "keep-copy:OkaySpacePlayer.exe") Put(l4 / "Tools" / "OkaySpacePlayer.exe", "changed under the copy");
            return false;
        };
        const Result kr = KeepCurrent(l4, "2.855.0", FindCurrentInstall(l4), 1, true, cut);
        CHECK(!kr.ok() && !fs::exists(okayver::VersionsDir(l4) / "2.855.0") && ListInstalled(l4).empty());
    }

    // ---- a test build's list names its installer and its file list (2026-11-30): both are read, and neither is ever installed as a program ----
    TEST_STEP("a test build's list names its installer and its file list (2026-11-30): both are read, and neither is ever installed as a program");
    {
        const std::string ver = "2.904.0.540";
        std::string entry = EntryJson(ver, "", true);
        entry.insert(entry.size() - 2, ", " + FileJson(ver, "OkaySpace-Setup.exe") + ", " + FileJson(ver, "install-manifest.json"));
        const Index dev = ParseIndex(IndexJson({entry}, "", ""), IndexKind::TestBuilds);
        CHECK(dev.ok && dev.Find(ver));
        if (const Entry* e = dev.Find(ver)) {
            const auto it = e->files.find("OkaySpace-Setup.exe");
            CHECK(it != e->files.end() && it->second.sha256.size() == 64 && it->second.size > 0);
            CHECK(e->files.count("install-manifest.json") == 1);
        }
        TempDir t;
        const fs::path launcher = MakeLauncher(t.path, "2.904.0");
        const InstallPlan plan = PlanInstall(Index{}, dev, ver, kBucket, launcher / "Tools" / "SDL2.dll", false);
        CHECK(plan.ok);
        for (const PlanFile& f : plan.files) CHECK(f.indexName != "OkaySpace-Setup.exe" && f.indexName != "install-manifest.json");
    }

    // ---- the Versions page, each installed version and each available one (owner, 2026-11-30: "upgrade verify files and version to work better") ----
    TEST_STEP("the Versions page, each installed version and each available one (owner, 2026-11-30: \"upgrade verify files and version to work better\")");
    {
        // Last used: written when the launcher starts that version's editor, read back with the list; a dot-file, so Verify files never lists it as extra.
        TempDir t;
        const fs::path launcher = MakeLauncher(t.path, "2.905.0");
        for (const char* v : {"2.904.0", "2.903.0"}) Put(okayver::InstalledEditorPath(launcher, v), EditorOf(v));
        CHECK(MarkUsed(launcher, "2.904.0", 1800000000));
        CHECK(!MarkUsed(launcher, "2.902.0", 1800000000));                       // not installed: nothing written, no folder made
        CHECK(!fs::exists(okayver::VersionsDir(launcher) / "2.902.0"));
        CHECK(!MarkUsed(launcher, "../evil", 1800000000));
        const std::vector<Installed> inst = ListInstalled(launcher);
        CHECK(inst.size() == 2);
        for (const Installed& i : inst) CHECK(i.lastUsed == (i.version == "2.904.0" ? 1800000000 : 0));
        CHECK(std::string(kLastUsedFile)[0] == '.');
        CHECK(LastUsedText(0, 1800000000) == "Last used: not recorded yet");
        CHECK(LastUsedText(1800000000 - 600, 1800000000) == "Last used today");
        CHECK(LastUsedText(1800000000 - 86400 - 60, 1800000000) == "Last used yesterday");
        CHECK(LastUsedText(1800000000 - 5 * 86400, 1800000000) == "Last used 5 days ago");
        CHECK(LastUsedText(1800000000 + 999, 1800000000) == "Last used today");   // a clock that moved back is not "in the future"

        // Which projects were saved with a version's line.
        const std::vector<ProjectStamp> projects = {{"Boat", "2.904.0"}, {"Racer", "2.904.1"}, {"Old", "2.850.2"}, {"Fresh", ""}, {"Cave", "2.904.0"}};
        CHECK((ProjectsMadeWith("2.904.0", projects) == std::vector<std::string>{"Boat", "Racer", "Cave"}));
        CHECK(ProjectsMadeWith("2.903.0", projects).empty());
        CHECK(ProjectsLine("2.904.0", {"Boat", "Racer", "Cave", "Lake", "Sky"}) == "Projects saved with v2.904.x: Boat, Racer, Cave and 2 more");
        CHECK(ProjectsLine("2.904.0", {"Boat"}) == "Projects saved with v2.904.x: Boat");
        CHECK(ProjectsLine("2.903.0", {}) == "No projects saved with v2.903.x in your project list");

        // Remove: the running version never; an open editor's version not now; the default editor only after a new default is chosen.
        RemoveGuards g;
        g.running = "2.905.0";
        g.launcher = "2.905.0";
        g.inUse = [](const std::string& v) { return v == "2.903.0"; };
        const std::vector<std::string> installed = {"2.904.0", "2.903.0", "2.902.0"};
        RemoveCheck rc = CheckRemove("2.905.0", g, "", installed);
        CHECK(rc.kind == RemoveCheck::Blocked && Has(rc.reason, "running"));
        rc = CheckRemove("2.903.0", g, "", installed);
        CHECK(rc.kind == RemoveCheck::Blocked && Has(rc.reason, "Close it"));
        rc = CheckRemove("2.904.0", g, "", installed);
        CHECK(rc.kind == RemoveCheck::Allowed && rc.reason.empty());
        rc = CheckRemove("2.904.0", g, "2.904.0", installed);
        CHECK(rc.kind == RemoveCheck::NeedsNewDefault && Has(rc.reason, "default editor"));
        CHECK((rc.newDefaults == std::vector<std::string>{"", "2.903.0", "2.902.0"}));   // this version's editor first, never the one being removed
        g.keep.push_back({"2.902.0", "it is the long-term-support copy."});
        rc = CheckRemove("2.902.0", g, "", installed);
        CHECK(rc.kind == RemoveCheck::Blocked && Has(rc.reason, "long-term-support"));

        // Disk space: an install that will not fit (with the space the launcher keeps free) is said before it starts.
        SpaceCheck sc = CheckSpace(120 * kMiB, 80 * kMiB, true);
        CHECK(!sc.fits && Has(sc.text, "136.0 MB") && Has(sc.text, "80.0 MB"));   // (120 MB + the 16 MB margin Install keeps)
        sc = CheckSpace(120 * kMiB, 120 * kMiB + kInstallMargin - 1, true);
        CHECK(!sc.fits);                                                          // the margin counts, the same one Install uses
        sc = CheckSpace(120 * kMiB, 120 * kMiB + kInstallMargin, true);
        CHECK(sc.fits && sc.text.empty());
        sc = CheckSpace(120 * kMiB, 0, false);
        CHECK(sc.fits && sc.text.empty());                                        // free space not known: not blocked (the install checks again)
        CHECK(DiskSummaryText(3ull * 1024 * kMiB, 3, 45ull * 1024 * kMiB, true) == "Installed versions use 3.0 GB (3 versions). 45.0 GB is free on this drive.");
        CHECK(DiskSummaryText(0, 0, 45ull * 1024 * kMiB, true) == "No other versions are installed. 45.0 GB is free on this drive.");
        CHECK(DiskSummaryText(2 * kMiB, 1, 0, false) == "Installed versions use 2.0 MB (1 version).");

        // The status at the top: one of a few states, one short sentence; the matching row's button is "Update to", every other one "Install beside".
        {
            using namespace okaytestlists;
            const std::string s1(64, 'a');
            const Index list = ParseIndex(List({ListEntry("2.906.0", "2026-12-02", true, Files(s1)), ListEntry("2.905.0", "2026-11-30", true, Files(s1))}, "2.906.0"));
            TopStatus top = DescribeTop("2.905.0", false, true, list, Channel::Latest, "", "");
            CHECK(top.kind == TopStatus::UpdateAvailable && top.version == "2.906.0" && top.label == "Update available: v2.906.0");
            CHECK(AvailableAction("2.906.0", top) == "Update to v2.906.0" && AvailableAction("2.904.0", top) == "Install beside");
            CHECK(DescribeTop("2.905.0", false, true, list, Channel::Latest, "", "2.906.0").kind == TopStatus::UpToDate);   // skipped: not offered here
            CHECK(DescribeTop("2.906.0", false, true, list, Channel::Latest, "", "").kind == TopStatus::UpToDate);
            CHECK(DescribeTop("2.906.0", true, true, list, Channel::Latest, "", "").kind == TopStatus::NeedsRepair);       // a repair comes first
            CHECK(DescribeTop("2.906.0", false, false, list, Channel::Latest, "", "").kind == TopStatus::Checking);
            CHECK(DescribeTop("2.906.0", false, true, Index{}, Channel::Latest, "", "").kind == TopStatus::Unknown);
            CHECK(DescribeTop("", false, true, list, Channel::Latest, "", "").kind == TopStatus::DevBuild);
            top = DescribeTop("2.906.0", false, true, list, Channel::Latest, "2.906.0.12", "");                            // a newer main test build
            CHECK(top.kind == TopStatus::UpdateAvailable && top.version == "2.906.0.12" && Has(top.label, "(test build)"));
            CHECK(AvailableAction("2.906.0", DescribeTop("2.906.0", false, true, list, Channel::Latest, "", "")) == "Install beside");
        }
        // Available rows say how big a download is, and an older release than the running one says so.
        using namespace okaytestlists;
        const std::string e1(64, 'a');
        const Index rel = ParseIndex(List({ListEntry("2.906.0", "2026-12-02", true, Files(e1)), ListEntry("2.905.0", "2026-11-30", true, Files(e1)),
                                           ListEntry("2.904.0", "2026-11-28", true, Files(e1))}, "2.906.0"));
        const std::vector<AvailableRow> rows = AvailableRows(rel, Index{}, "2.905.0", {});
        CHECK(rows.size() == 2 && !rows[0].older && rows[1].older && Has(rows[1].detail, "older than the version you're running"));
        CHECK(rows.size() == 2 && rows[0].bytes == 1500);   // editor 1000 + player 500 (the launcher is not installed next to this one)
        // What's New for a row: a release's own notes (never another version's), a test build's one-line note.
        const std::vector<std::pair<std::string, std::vector<std::string>>> history = {{"v2.906.0", {"New: a thing."}}, {"v2.904", {"Old notes."}}};
        CHECK((ReleaseNotesFor("2.906.0", history) == std::vector<std::string>{"New: a thing."}));
        CHECK((ReleaseNotesFor("2.904.0", history) == std::vector<std::string>{"Old notes."}));
        CHECK(ReleaseNotesFor("2.905.0", history).empty());
    }

    // Only update when the programs changed (owner, 2026-12-05): okaychanged::Decide (shared/ChangedFiles.hpp) through
    // okayupdater::ChangedPrograms, with a fake versions.json entry and fake installed files.
    {
        using okaychanged::Verdict;
        TempDir t;
        const std::map<std::string, std::string> bytes = {{"OkayEngine.exe", "editor bytes"}, {"OkaySpacePlayer.exe", "player bytes"},
                                                          {"OkaySpace.exe", "launcher bytes"}, {"OkayConsole.exe", "console bytes"}};
        for (const auto& b : bytes) Put(t.path / (b.first == "OkayConsole.exe" ? "Tools/" + b.first : b.first), b.second);
        auto makeIndex = [&](const std::map<std::string, std::string>& published) {
            Index idx;
            idx.ok = true;
            idx.schema = 1;
            Entry e;
            e.version = "2.910.0";
            for (const auto& b : published) e.files[b.first] = FileInfo{b.second.size(), Sha(b.second)};
            idx.versions.push_back(e);
            idx.latest = "2.910.0";
            return idx;
        };
        auto locate = [&](const std::string& name) {
            const fs::path tools = t.path / "Tools" / name;
            return fs::exists(tools) ? tools : t.path / name;
        };
        // Nothing changed: no download, and the log line the owner can look for.
        {
            const Index idx = makeIndex(bytes);
            const okaychanged::Decision d = okayupdater::ChangedPrograms(idx, idx.Find("2.910.0"), locate);
            CHECK(d.verdict == Verdict::NothingChanged && d.changed.empty());
            CHECK(okaychanged::DecisionLogLine("2.910.0", d) == "update check: v2.910.0 has no changed program files; nothing to download");
        }
        // One file changed: only that one is downloaded.
        {
            std::map<std::string, std::string> pub = bytes;
            pub["OkaySpacePlayer.exe"] = "player bytes, new";
            const Index idx = makeIndex(pub);
            const okaychanged::Decision d = okayupdater::ChangedPrograms(idx, idx.Find("2.910.0"), locate);
            CHECK(d.verdict == Verdict::SomeChanged && d.changed == std::vector<std::string>{"OkaySpacePlayer.exe"});
            CHECK(d.Changed("OkaySpacePlayer.exe") && !d.Changed("OkayEngine.exe"));
            CHECK(Has(okaychanged::DecisionLogLine("2.910.0", d), "changes 1 program file: OkaySpacePlayer.exe"));
        }
        // A program that is not installed counts as changed; a tool the list has without a checksum is left out (not an error).
        {
            std::map<std::string, std::string> pub = bytes;
            pub["OkaySpaceBrowser.exe"] = "browser bytes";   // not installed here
            Index idx = makeIndex(pub);
            idx.versions[0].files["OkaySpaceScriptEditor.exe"] = FileInfo{10, ""};
            const okaychanged::Decision d = okayupdater::ChangedPrograms(idx, idx.Find("2.910.0"), locate);
            CHECK(d.verdict == Verdict::SomeChanged && d.changed == std::vector<std::string>{"OkaySpaceBrowser.exe"});
        }
        // The list is missing: never "nothing changed" (the update is asked about as before).
        {
            const okaychanged::Decision none = okayupdater::ChangedPrograms(Index{}, nullptr, locate);
            CHECK(none.verdict == Verdict::Unknown && !none.why.empty());
            CHECK(Has(okaychanged::DecisionLogLine("2.910.0", none), "could not be compared"));
            Index fb = makeIndex(bytes);
            fb.fallback = true;   // VERSION.txt only: no checksums
            CHECK(okayupdater::ChangedPrograms(fb, fb.Find("2.910.0"), locate).verdict == Verdict::Unknown);
            const Index idx = makeIndex(bytes);
            CHECK(okayupdater::ChangedPrograms(idx, nullptr, locate).verdict == Verdict::Unknown);   // the version is not in the list
            Index refused = makeIndex(bytes);
            refused.signatureRefused = true;
            CHECK(okayupdater::ChangedPrograms(refused, refused.Find("2.910.0"), locate).verdict == Verdict::Unknown);
        }
        // The checksum list is wrong: a program without a usable SHA-256, or not listed at all, is Unknown, even though the files are there.
        {
            Index idx = makeIndex(bytes);
            idx.versions[0].files["OkayEngine.exe"].sha256 = "not-a-checksum";
            CHECK(okayupdater::ChangedPrograms(idx, idx.Find("2.910.0"), locate).verdict == Verdict::Unknown);
            std::map<std::string, std::string> pub = bytes;
            pub.erase("OkaySpace.exe");
            const Index missing = makeIndex(pub);
            const okaychanged::Decision d = okayupdater::ChangedPrograms(missing, missing.Find("2.910.0"), locate);
            CHECK(d.verdict == Verdict::Unknown && Has(d.why, "OkaySpace.exe"));
        }
        // The decision on its own: an unreadable file is changed (the safe side); a list that could not be read is Unknown.
        {
            const std::vector<okaychanged::Published> list = {{"a.exe", 3, std::string(64, 'a')}, {"b.exe", 3, std::string(64, 'B')}};
            const okaychanged::Decision d = okaychanged::Decide(list, true, [](const okaychanged::Published& p) {
                return p.name == "a.exe" ? okaychanged::InstalledFile::Same : okaychanged::InstalledFile::Unreadable;
            });
            CHECK(d.verdict == Verdict::SomeChanged && d.changed == std::vector<std::string>{"b.exe"});
            CHECK(okaychanged::Decide(list, false, nullptr).verdict == Verdict::Unknown);
            CHECK(okaychanged::Decide({}, true, nullptr).verdict == Verdict::Unknown);
        }
    }

    // A program a release left unchanged keeps its old label inside the file. After an update that did not download it (or a quiet label move)
    // the Versions page must not say "needs a repair" for it for ever: the launcher writes what it checked (okayupdater::kSameProgramsFile)
    // and okayupdater::DropRecordedSame reads it back, still checking the file's size and SHA-256.
    {
        TempDir t;
        Put(t.path / "OkayEngine.exe", "editor bytes");
        const std::vector<std::pair<std::string, std::string>> labels = {{"OkayEngine.exe", "2.909.0"}, {"OkaySpacePlayer.exe", "2.910.0"}};
        const auto mism = okayupdater::MismatchedPrograms("2.910.0", labels);
        CHECK(mism.size() == 1);
        const std::vector<okayupdater::SameProgram> rec = {{"2.910.0", "OkayEngine.exe", 12, Sha("editor bytes")}};
        const auto back = okayupdater::ParseSamePrograms(okayupdater::FormatSamePrograms(rec));
        CHECK(back.size() == 1 && back[0].version == "2.910.0" && back[0].name == "OkayEngine.exe" && back[0].size == 12 &&
              back[0].sha256 == Sha("editor bytes"));
        auto look = [&](const okaychanged::Published& p) { return okayupdater::ProgramFileState(t.path / p.name, p); };
        auto m = mism;
        okayupdater::DropRecordedSame(m, back, "v2.910.0", look);
        CHECK(m.empty());                                   // byte for byte the published editor of 2.910.0: not a mismatch
        m = mism;
        okayupdater::DropRecordedSame(m, back, "2.911.0", look);
        CHECK(m.size() == 1);                               // a record for another version does not count
        Put(t.path / "OkayEngine.exe", "editor bytes, damaged");
        m = mism;
        okayupdater::DropRecordedSame(m, back, "2.910.0", look);
        CHECK(m.size() == 1);                               // the file changed since: the mismatch is said again
        CHECK(okayupdater::ParseSamePrograms("garbage\n2.910.0\tOkayEngine.exe\t12\tnot-a-checksum\n\t\t\t\n").empty());   // never hides one
    }

    TEST_MAIN_RESULT();
}
