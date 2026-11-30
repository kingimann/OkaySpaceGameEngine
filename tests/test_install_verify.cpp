// "Verify files" (launcher/InstallVerify.cpp): reading the per-file list (install-manifest.json) and refusing bad ones, the fallback to the
// programs in versions.json, scanning a fake install folder (OK, missing, changed, extra, read-only, a file that cannot be read, cancel),
// repairing with a fake download source (a bad download is refused and the file left alone, temp name then rename, a file in use is
// skipped, cancel mid-way), taking a file out of a release zip, and that user data (projects, saves, settings, other editor versions) is
// never read as extra or written. Temp folders only, no network.
#include "test_framework.hpp"
#include "InstallVerify.hpp"
#include "OfficialGame.hpp"   // the bundled SHA-256 (the same one the launcher checks downloads with)
#include "ZipLite.hpp"        // the CRC-32 for the hand-made test zip

#include <chrono>
#include <fstream>
#include <map>
#include <sstream>

namespace fs = std::filesystem;
using namespace okayverify;

namespace {

// A fresh folder under the system temp folder, removed (read-only files included) when the test block ends.
struct TempDir {
    fs::path path;
    TempDir() : path(fs::temp_directory_path() / ("okay_verify_" + Unique())) { std::error_code ec; fs::create_directories(path, ec); }
    ~TempDir() { Wipe(path); }
    static std::string Unique() {
        static unsigned serial = 0;
        return std::to_string(std::chrono::system_clock::now().time_since_epoch().count()) + "_" + std::to_string(++serial);
    }
    static void Wipe(const fs::path& p) {
        std::error_code ec;
        fs::recursive_directory_iterator it(p, ec), end;
        for (; !ec && it != end; it.increment(ec)) fs::permissions(it->path(), fs::perms::owner_write, fs::perm_options::add, ec);
        fs::remove_all(p, ec);
    }
};

void Write(const fs::path& p, const std::string& text) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    std::ofstream(p, std::ios::binary | std::ios::trunc) << text;
}
std::string Read(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::ostringstream ss; ss << in.rdbuf();
    return ss.str();
}
std::string Sha(const std::string& text) {
    okay::account::detail::Sha256 h;
    h.Update(reinterpret_cast<const std::uint8_t*>(text.data()), text.size());
    const auto d = h.Digest();
    return okay::account::detail::ToHex(d.data(), d.size());
}

// The published release: path -> contents. The test install starts as an exact copy.
std::map<std::string, std::string> Release() {
    return {
        {"OkaySpace.exe", "MZ launcher bytes v2.905.0"},
        {"README.txt", "OkaySpace readme"},
        {"VERSION.txt", "2.905.0\n"},
        {"Tools/OkayEngine.exe", "MZ editor bytes v2.905.0 ................................"},
        {"Tools/OkaySpacePlayer.exe", "MZ player bytes"},
        {"Tools/VERSION.txt", "2.905.0\n"},
        {"examples/boat/boat_lake.okayscene", "{\"scene\": \"boat\"}"},
        {"Assets/Fonts/DejaVuSans.ttf", "font bytes"},
    };
}
const std::map<std::string, std::string> kSources = {{"OkaySpace.exe", "OkaySpace.exe"}, {"Tools/OkayEngine.exe", "OkayEngine.exe"},
                                                     {"Tools/OkaySpacePlayer.exe", "OkaySpacePlayer.exe"}};

std::string ManifestFor(const std::map<std::string, std::string>& files, const std::string& extraEntry = "") {
    std::ostringstream o;
    o << "{\"schema\": 1, \"kind\": \"okayspace-install\", \"version\": \"2.905.0\", \"package\": \"OkaySpace-windows-v2.905.0.zip\", "
         "\"packageRoot\": \"OkaySpace-windows-v2.905.0/\", \"files\": [";
    bool first = true;
    for (const auto& kv : files) {
        o << (first ? "" : ",") << "{\"path\": \"" << kv.first << "\", \"size\": " << kv.second.size() << ", \"sha256\": \"" << Sha(kv.second) << "\"";
        const auto s = kSources.find(kv.first);
        if (s != kSources.end()) o << ", \"source\": \"" << s->second << "\"";
        o << "}";
        first = false;
    }
    if (!extraEntry.empty()) o << "," << extraEntry;
    o << "]}";
    return o.str();
}

void Install(const fs::path& root, const std::map<std::string, std::string>& files) {
    for (const auto& kv : files) Write(root / fs::u8path(kv.first), kv.second);
}

// A fake server: serves the release's bytes (by source name or zip path), optionally wrong for one file, counting calls.
struct FakeServer {
    std::map<std::string, std::string> release = Release();
    std::string corrupt;               // this path is served with the wrong bytes
    std::string unreachable;           // this path fails to download
    int calls = 0;
    std::vector<std::string> fetched;
    FetchFn Fn() {
        return [this](const ExpectedFile& f, const fs::path& dest, std::string& err) {
            ++calls;
            fetched.push_back(f.path);
            // The file must be written to a temp name beside the real one, never the real one.
            CHECK(dest.filename().u8string() == fs::u8path(f.path).filename().u8string() + kStageSuffix);
            if (f.path == unreachable) { err = "404 not found"; return false; }
            const auto it = release.find(f.path);
            if (it == release.end()) { err = "not published"; return false; }
            Write(dest, f.path == corrupt ? it->second + "tampered" : it->second);
            return true;
        };
    }
};

// A stored (uncompressed) zip, written by hand from the ZIP format's description: local headers, the central directory, the end record.
std::string StoredZip(const std::map<std::string, std::string>& files) {
    std::string out, cd;
    auto u16 = [](std::string& s, unsigned v) { s += (char)(v & 0xFF); s += (char)((v >> 8) & 0xFF); };
    auto u32 = [&](std::string& s, std::uint32_t v) { u16(s, v & 0xFFFF); u16(s, v >> 16); };
    for (const auto& kv : files) {
        const std::uint32_t crc = okay::detail::zip::Archive::Crc32(kv.second), off = (std::uint32_t)out.size(), n = (std::uint32_t)kv.second.size();
        u32(out, 0x04034b50u); u16(out, 20); u16(out, 0); u16(out, 0); u16(out, 0); u16(out, 0);
        u32(out, crc); u32(out, n); u32(out, n); u16(out, (unsigned)kv.first.size()); u16(out, 0);
        out += kv.first; out += kv.second;
        u32(cd, 0x02014b50u); u16(cd, 20); u16(cd, 20); u16(cd, 0); u16(cd, 0); u16(cd, 0); u16(cd, 0);
        u32(cd, crc); u32(cd, n); u32(cd, n); u16(cd, (unsigned)kv.first.size()); u16(cd, 0); u16(cd, 0); u16(cd, 0); u16(cd, 0);
        u32(cd, 0); u32(cd, off); cd += kv.first;
    }
    const std::uint32_t cdOff = (std::uint32_t)out.size();
    out += cd;
    u32(out, 0x06054b50u); u16(out, 0); u16(out, 0); u16(out, (unsigned)files.size()); u16(out, (unsigned)files.size());
    u32(out, (std::uint32_t)cd.size()); u32(out, cdOff); u16(out, 0);
    return out;
}

Expected Parse(const std::string& text) {
    Expected e; std::string err;
    CHECK(ParseManifest(text, e, err));
    if (!err.empty()) std::cout << "  parse error: " << err << "\n";
    return e;
}

}  // namespace

int main() {
    RUN_SUITE("install_verify");

    // ---- reading the per-file list ----------------------------------------------------------------------------------------------------
    {
        const Expected e = Parse(ManifestFor(Release()));
        CHECK(e.full && e.version == "2.905.0" && e.files.size() == Release().size());
        CHECK(e.package == "OkaySpace-windows-v2.905.0.zip" && e.packageRoot == "OkaySpace-windows-v2.905.0/");
        int editor = 0, withSource = 0;
        for (const ExpectedFile& f : e.files) { if (f.part == "editor") ++editor; if (!f.source.empty()) ++withSource; }
        CHECK(editor == 3 && withSource == 3);   // Tools/ is the editor's part; the three programs download on their own

        auto refused = [](const std::string& text, const char* what) {
            Expected e; std::string err;
            const bool ok = ParseManifest(text, e, err);
            CHECK(!ok && !err.empty());
            if (ok) std::cout << "  accepted: " << what << "\n";
        };
        const std::string sha(64, 'a');
        refused("", "empty");
        refused("[]", "not an object");
        refused("{\"schema\": 2, \"version\": \"2.905.0\", \"files\": [{\"path\": \"a\", \"size\": 1, \"sha256\": \"" + sha + "\"}]}", "schema 2");
        refused("{\"schema\": 1, \"version\": \"x\", \"files\": [{\"path\": \"a\", \"size\": 1, \"sha256\": \"" + sha + "\"}]}", "bad version");
        refused("{\"schema\": 1, \"version\": \"2.905.0\", \"files\": []}", "no files");
        for (const char* bad : {"../evil.exe", "/abs", "C:/x", "a\\\\b", "Tools/../../x", "con.txt", "a/./b", "trailing."})
            refused("{\"schema\": 1, \"version\": \"2.905.0\", \"files\": [{\"path\": \"" + std::string(bad) + "\", \"size\": 1, \"sha256\": \"" + sha + "\"}]}", bad);
        refused("{\"schema\": 1, \"version\": \"2.905.0\", \"files\": [{\"path\": \"a\", \"size\": 1, \"sha256\": \"xyz\"}]}", "bad sha");
        refused("{\"schema\": 1, \"version\": \"2.905.0\", \"files\": [{\"path\": \"a\", \"size\": -1, \"sha256\": \"" + sha + "\"}]}", "bad size");
        refused("{\"schema\": 1, \"version\": \"2.905.0\", \"files\": [{\"path\": \"a\", \"size\": 1, \"sha256\": \"" + sha + "\"},"
                "{\"path\": \"A\", \"size\": 1, \"sha256\": \"" + sha + "\"}]}", "the same path twice (case)");
        refused("{\"schema\": 1, \"version\": \"2.905.0\", \"files\": [{\"path\": \"a\", \"size\": 1, \"sha256\": \"" + sha + "\"},"
                "{\"path\": \"a/b\", \"size\": 1, \"sha256\": \"" + sha + "\"}]}", "a file inside a file");
        refused("{\"schema\": 1, \"version\": \"2.905.0\", \"package\": \"../x.zip\", \"files\": [{\"path\": \"a\", \"size\": 1, \"sha256\": \"" + sha + "\"}]}", "unsafe package");
        refused("{\"schema\": 1, \"version\": \"2.905.0\", \"files\": [{\"path\": \"a\", \"size\": 1, \"sha256\": \"" + sha + "\", \"source\": \"../a\"}]}", "unsafe source");

        // Entries that point at user data are left out (never written), and the rest still loads.
        const std::string userEntries =
            "{\"path\": \"launcher.cfg\", \"size\": 1, \"sha256\": \"" + sha + "\"},"
            "{\"path\": \"Versions/2.900.0/Tools/OkayEngine.exe\", \"size\": 1, \"sha256\": \"" + sha + "\"},"
            "{\"path\": \"Projects/MyGame/scene.okayscene\", \"size\": 1, \"sha256\": \"" + sha + "\"}";
        const Expected u = Parse(ManifestFor(Release(), userEntries));
        CHECK(u.ignored == 3 && u.files.size() == Release().size());
    }

    // ---- what counts as user data -------------------------------------------------------------------------------------------------------
    {
        for (const char* p : {"launcher.cfg", "news.cfg", "okay_update.log", "Versions/2.900.0/Tools/OkayEngine.exe", "Games/Official/game.exe",
                              "Projects/A/b.okayscene", "Saves/slot1.sav", ".okayofficial/manifest.json", "Tools/imgui.ini", "Tools/.cache/x", "logs/a.txt"})
            CHECK(IsUserData(p));
        for (const char* p : {"OkaySpace.exe", "README.txt", "VERSION.txt", "Tools/OkayEngine.exe", "examples/boat/boat_lake.okayscene",
                              "Assets/Fonts/DejaVuSans.ttf", "xbox-src/engine/src/Core/Image.cpp", "Versions.txt"})
            CHECK(!IsUserData(p));
    }

    // ---- an intact install --------------------------------------------------------------------------------------------------------------
    {
        TempDir t;
        Install(t.path, Release());
        const Expected e = Parse(ManifestFor(Release()));
        std::size_t lastCount = 0; std::uint64_t lastTotal = 0;
        ScanIO io;
        io.progress = [&](const ScanProgress& p) { lastCount = p.count; lastTotal = p.totalBytes; };
        const Report r = Scan(t.path, e, io);
        CHECK(r.full && !r.cancelled && r.checked == Release().size() && r.ok == r.checked && r.bad.empty() && r.extra.empty());
        CHECK(lastCount == Release().size() && lastTotal > 0);
        CHECK(ScanSummary(r) == "All 8 files OK.");
    }

    // ---- missing, changed, extra, read-only, unreadable; then repair -----------------------------------------------------------------
    {
        TempDir t;
        Install(t.path, Release());
        // The user's things beside the install: none of these may be read as extra, changed or deleted.
        const std::map<std::string, std::string> userData = {
            {"launcher.cfg", "update_channel=latest\n"}, {"okay_update.log", "log"}, {"Projects/MyGame/main.okayscene", "my scene"},
            {"Versions/2.900.0/Tools/OkayEngine.exe", "an older editor"}, {"Games/Official/save.dat", "save"}, {"Tools/imgui.ini", "[Window]"}};
        Install(t.path, userData);
        fs::remove(t.path / "Tools/OkaySpacePlayer.exe");                                   // missing
        Write(t.path / "examples/boat/boat_lake.okayscene", "{\"scene\": \"BOAT\"}");      // changed, same size
        Write(t.path / "README.txt", "short");                                              // changed, other size
        Write(t.path / "Tools/notes.txt", "mine");                                          // extra
        Write(t.path / "Tools/OkayEngine.exe.verify-new", "a repair that crashed");         // our own leftover
        Write(t.path / "Assets/Fonts/DejaVuSans.ttf", "font bytez");                        // changed, and read-only
        fs::permissions(t.path / "Assets/Fonts/DejaVuSans.ttf", fs::perms::owner_read | fs::perms::group_read | fs::perms::others_read);
        const Expected e = Parse(ManifestFor(Release()));

        // VERSION.txt cannot be read (locked by another program): reported, never treated as fine.
        ScanIO io;
        io.hash = [](const fs::path& p, std::string& sha, const std::function<bool()>& c, const std::function<void(std::uint64_t)>& b) {
            if (p.filename() == "VERSION.txt" && p.parent_path().filename() != "Tools") return false;
            return HashFile(p, sha, c, b);
        };
        const Report r = Scan(t.path, e, io);
        CHECK(r.checked == 8 && r.ok == 3 && r.bad.size() == 5);
        std::map<std::string, State> states;
        for (const FileCheck& c : r.bad) states[e.files[c.index].path] = c.state;
        CHECK(states["Tools/OkaySpacePlayer.exe"] == State::Missing);
        CHECK(states["examples/boat/boat_lake.okayscene"] == State::Changed);
        CHECK(states["README.txt"] == State::Changed);
        CHECK(states["Assets/Fonts/DejaVuSans.ttf"] == State::Changed);
        CHECK(states["VERSION.txt"] == State::Unreadable);
        CHECK(r.extra.size() == 1 && r.extra[0] == "Tools/notes.txt");
        CHECK(r.leftovers.size() == 1 && !fs::exists(t.path / "Tools/OkayEngine.exe.verify-new"));
        CHECK(ScanSummary(r).find("5 of 8 files are missing or damaged.") == 0);
        CHECK(ScanSummary(r).find("1 extra file is there") != std::string::npos);
        CHECK(DetailLines(e, r).size() == 5);

        // Repair: one download is tampered with (refused, the file left as it was), the rest are fixed.
        FakeServer server;
        server.corrupt = "README.txt";
        RepairIO rio;
        rio.fetch = server.Fn();
        const RepairResult rr = Repair(t.path, e, r, rio);
        CHECK(rr.repaired.size() == 4 && rr.failed.size() == 1 && rr.failed[0].first == "README.txt");
        CHECK(rr.failed[0].second.find("not the published file") != std::string::npos);
        CHECK(Read(t.path / "README.txt") == "short");                                       // untouched after the bad download
        CHECK(!fs::exists(t.path / "README.txt.verify-new"));                                // and the bad download is gone
        CHECK(Read(t.path / "Tools/OkaySpacePlayer.exe") == Release()["Tools/OkaySpacePlayer.exe"]);
        CHECK(Read(t.path / "examples/boat/boat_lake.okayscene") == Release()["examples/boat/boat_lake.okayscene"]);
        CHECK(Read(t.path / "Assets/Fonts/DejaVuSans.ttf") == Release()["Assets/Fonts/DejaVuSans.ttf"]);   // the read-only one too
        CHECK(server.calls == 5);                                                            // only the bad files were downloaded
        CHECK(RepairSummary(r, rr).find("4 of 5 damaged files were repaired; 1 could not be: README.txt") == 0);
        for (const auto& kv : Release()) {   // no temp or backup file is left anywhere
            CHECK(!fs::exists(t.path / fs::u8path(kv.first + kStageSuffix)));
            CHECK(!fs::exists(t.path / fs::u8path(kv.first + kBackupSuffix)));
        }

        // The download is fixed: the next verify and repair finish the job.
        server.corrupt.clear();
        const Report r2 = Scan(t.path, e);
        CHECK(r2.bad.size() == 1);
        const RepairResult rr2 = Repair(t.path, e, r2, rio);
        CHECK(rr2.ok() && RepairSummary(r2, rr2) == "1 file was damaged and has been repaired.");
        const Report r3 = Scan(t.path, e);
        CHECK(r3.bad.empty() && ScanSummary(r3).find("All 8 files OK.") == 0);

        // The user's things are exactly as they were.
        for (const auto& kv : userData) CHECK(fs::exists(t.path / fs::u8path(kv.first)) && Read(t.path / fs::u8path(kv.first)) == kv.second);
        CHECK(Read(t.path / "Tools/notes.txt") == "mine");                                  // extra files are only listed
    }

    // ---- a file in use, a download that fails, and the plural words ------------------------------------------------------------------
    {
        TempDir t;
        Install(t.path, Release());
        Write(t.path / "Tools/OkayEngine.exe", "MZ an editor that was damaged");
        Write(t.path / "Tools/OkaySpacePlayer.exe", "MZ damaged player");
        Write(t.path / "VERSION.txt", "2.904.0\n");
        const Expected e = Parse(ManifestFor(Release()));
        const Report r = Scan(t.path, e);
        CHECK(r.bad.size() == 3);
        FakeServer server;
        server.unreachable = "VERSION.txt";
        RepairIO rio;
        rio.fetch = server.Fn();
        rio.inUse = [](const ExpectedFile& f) { return f.path == "Tools/OkayEngine.exe"; };   // the editor is open
        const RepairResult rr = Repair(t.path, e, r, rio);
        CHECK(rr.repaired.size() == 1 && rr.failed.size() == 2);
        CHECK(Read(t.path / "Tools/OkayEngine.exe") == "MZ an editor that was damaged");    // not touched while it runs
        bool sawInUse = false, saw404 = false;
        for (const auto& f : rr.failed) { if (f.second.find("close it") != std::string::npos) sawInUse = true; if (f.second.find("404") != std::string::npos) saw404 = true; }
        CHECK(sawInUse && saw404);
        CHECK(server.calls == 2);   // the running editor's file was never downloaded
    }

    // ---- cancel: while scanning, and half way through a repair --------------------------------------------------------------------
    {
        TempDir t;
        Install(t.path, Release());
        const Expected e = Parse(ManifestFor(Release()));
        int seen = 0;
        ScanIO io;
        io.cancelled = [&] { return seen >= 3; };
        io.progress = [&](const ScanProgress& p) { seen = (int)p.index + 1; };
        const Report r = Scan(t.path, e, io);
        CHECK(r.cancelled && r.checked < e.files.size());
        CHECK(ScanSummary(r).find("Stopped after") == 0);

        for (const auto& kv : Release()) Write(t.path / fs::u8path(kv.first), kv.second + "!");   // every file damaged
        const Report all = Scan(t.path, e);
        CHECK(all.bad.size() == 8);
        FakeServer server;
        bool stop = false;
        RepairIO rio;
        rio.fetch = [&](const ExpectedFile& f, const fs::path& dest, std::string& err) {
            const bool ok = server.Fn()(f, dest, err);
            if (server.calls == 3) stop = true;   // the person presses Cancel during the third download
            return ok;
        };
        rio.cancelled = [&] { return stop; };
        const RepairResult rr = Repair(t.path, e, all, rio);
        CHECK(rr.cancelled && rr.repaired.size() == 3 && rr.notTried == 5);
        // What was repaired is correct, what was not is untouched (no half-written file anywhere).
        const Report after = Scan(t.path, e);
        CHECK(after.bad.size() == 5 && after.ok == 3);
        for (const auto& kv : Release()) CHECK(!fs::exists(t.path / fs::u8path(kv.first + kStageSuffix)));
        CHECK(RepairSummary(all, rr).find("3 of 8 damaged files were repaired; stopped before 5 files.") == 0);
    }

    // ---- the running launcher keeps its backup (the restart cleans it up) -------------------------------------------------------------
    {
        TempDir t;
        Install(t.path, Release());
        Write(t.path / "OkaySpace.exe", "MZ damaged launcher");
        const Expected e = Parse(ManifestFor(Release()));
        const Report r = Scan(t.path, e);
        FakeServer server;
        RepairIO rio;
        rio.fetch = server.Fn();
        rio.backupFor = [](const fs::path& p) { fs::path b = p; b += ".old"; return b; };
        rio.keepBackup = [](const fs::path& p) { return p.filename() == "OkaySpace.exe"; };
        const RepairResult rr = Repair(t.path, e, r, rio);
        CHECK(rr.ok() && Read(t.path / "OkaySpace.exe") == Release()["OkaySpace.exe"] && Read(t.path / "OkaySpace.exe.old") == "MZ damaged launcher");
    }

    // ---- no per-file list: the programs from versions.json ------------------------------------------------------------------------
    {
        TempDir t;
        Install(t.path, Release());
        okayversions::Entry entry;
        entry.version = "2.905.0";
        for (const auto& kv : kSources) entry.files[kv.second] = {Release()[kv.first].size(), Sha(Release()[kv.first])};
        entry.files[kManifestName] = {10, std::string(64, 'b')};   // never one of the programs
        const Expected e = FromIndexEntry(entry, [&](const std::string& name) { return MainInstallPlace(t.path, name); });
        CHECK(!e.full && e.files.size() == 3);
        const Report r = Scan(t.path, e);
        CHECK(r.ok == 3 && r.bad.empty());
        CHECK(ScanSummary(r).find("All 3 files OK. Full check not available for this version") == 0);
        CHECK(CheckAgainstIndex(Parse(ManifestFor(Release())), entry).empty());
        okayversions::Entry other = entry;
        other.files["OkayEngine.exe"].sha256 = std::string(64, 'c');
        CHECK(!CheckAgainstIndex(Parse(ManifestFor(Release())), other).empty());   // a list that disagrees with the signed index is refused
        other.version = "2.904.0";
        CHECK(CheckAgainstIndex(Parse(ManifestFor(Release())), other).find("not v2.904.0") != std::string::npos);

        // An editor version under Versions/<v>/: its programs in Tools/, the launcher is not one of them.
        const Expected side = FromIndexEntry(entry, &SideBySidePlace);
        CHECK(side.files.size() == 2);
        for (const ExpectedFile& f : side.files) CHECK(f.path.rfind("Tools/", 0) == 0 && f.source != "OkaySpace.exe");
        // An old install with the editor beside the launcher is checked where it is.
        TempDir old;
        Write(old.path / "OkayEngine.exe", "x");
        CHECK(MainInstallPlace(old.path, "OkayEngine.exe") == "OkayEngine.exe" && MainInstallPlace(old.path, "OkaySpacePlayer.exe") == "Tools/OkaySpacePlayer.exe");
    }

    // ---- choosing what to check against, and where files download from ------------------------------------------------------------
    {
        TempDir t;
        Install(t.path, Release());
        okayversions::Entry entry;
        entry.version = "2.905.0";
        for (const auto& kv : kSources) entry.files[kv.second] = {Release()[kv.first].size(), Sha(Release()[kv.first])};
        const std::string good = ManifestFor(Release());
        const Expected full = ChooseExpected(entry, false, t.path, &good, "");
        CHECK(full.full && full.files.size() == 8 && full.note.empty());
        const Expected none = ChooseExpected(entry, false, t.path, nullptr, "");
        CHECK(!none.full && none.files.size() == 3 && none.note.find("published without") != std::string::npos);
        const Expected unreachable = ChooseExpected(entry, false, t.path, nullptr, "it could not be downloaded (404)");
        CHECK(!unreachable.full && unreachable.note.find("404") != std::string::npos);
        const std::string junk = "{not json";
        const Expected bad = ChooseExpected(entry, false, t.path, &junk, "");
        CHECK(!bad.full && bad.note.find("could not be read") != std::string::npos);
        okayversions::Entry other = entry;
        other.files["OkaySpace.exe"].sha256 = std::string(64, 'd');   // the list does not match the signed index: refused, programs only
        const Expected refused = ChooseExpected(other, false, t.path, &good, "");
        CHECK(!refused.full && refused.note.find("refused") != std::string::npos && refused.files.size() == 3);
        const Expected side = ChooseExpected(entry, true, t.path / "Versions/2.905.0", &good, "");
        CHECK(side.full && side.files.size() == 2);   // the editor version's own programs, whatever the list says

        const std::string bucket = "https://abc.supabase.co/storage/v1/object/public/releases/";
        CHECK(FileUrl(bucket, "v{version}/{file}", "2.905.0", "OkayEngine.exe") == bucket + "v2.905.0/OkayEngine.exe");
        CHECK(FileUrl(bucket, "", "2.905.0", kManifestName) == bucket + "v2.905.0/install-manifest.json");
        CHECK(FileUrl(bucket, "v{version}/{file}", "2.905.0.12", "OkayEngine.exe") == bucket + "dev/v2.905.0.12/OkayEngine.exe");
        CHECK(FileUrl("", "v{version}/{file}", "2.905.0", "OkayEngine.exe").empty());
        CHECK(FileUrl(bucket, "v{version}/{file}", "2.905.0", "../x").empty());
        CHECK(FileUrl("http://evil.example/", "v{version}/{file}", "2.905.0", "a.exe").empty());   // https only
    }

    // ---- taking files out of the release zip ------------------------------------------------------------------------------------------
    {
        std::map<std::string, std::string> zipped;
        for (const auto& kv : Release()) zipped["OkaySpace-windows-v2.905.0/" + kv.first] = kv.second;
        const std::string zip = StoredZip(zipped);
        std::string out, err;
        CHECK(ExtractFromZip(zip, "OkaySpace-windows-v2.905.0/examples/boat/boat_lake.okayscene", out, err) && out == Release()["examples/boat/boat_lake.okayscene"]);
        CHECK(!ExtractFromZip(zip, "OkaySpace-windows-v2.905.0/nope.txt", out, err) && err.find("no ") != std::string::npos);
        CHECK(!ExtractFromZip("not a zip at all, just text that is long enough", "x", out, err) && !err.empty());

        // A repair whose source is the zip (files without a source of their own).
        TempDir t;
        Install(t.path, Release());
        Write(t.path / "examples/boat/boat_lake.okayscene", "broken");
        fs::remove(t.path / "Assets/Fonts/DejaVuSans.ttf");
        const Expected e = Parse(ManifestFor(Release()));
        const Report r = Scan(t.path, e);
        RepairIO rio;
        int zipReads = 0;
        rio.fetch = [&](const ExpectedFile& f, const fs::path& dest, std::string& error) {
            CHECK(f.source.empty());
            ++zipReads;
            std::string bytes;
            if (!ExtractFromZip(zip, e.packageRoot + f.path, bytes, error)) return false;
            Write(dest, bytes);
            return true;
        };
        const RepairResult rr = Repair(t.path, e, r, rio);
        CHECK(rr.ok() && rr.repaired.size() == 2 && zipReads == 2 && Scan(t.path, e).bad.empty());
    }

    // ---- the editor's Help > Verify Files starts the launcher with --verify-files [<version>] ------------------------------------------
    {
        const okayversions::LauncherArgs a = okayversions::ParseLauncherArgs({"--verify-files", "2.905.0"});
        CHECK(a.verify && a.versions && a.version == "2.905.0");
        const okayversions::LauncherArgs b = okayversions::ParseLauncherArgs({"--verify-files"});
        CHECK(b.verify && b.versions && b.version.empty());
        CHECK(!okayversions::ParseLauncherArgs({"--versions", "2.905.0"}).verify);
        // A launcher that is already running gets it through the hand-off note, verify flag included.
        TempDir t;
        const fs::path note = t.path / "handoff.txt";
        CHECK(okayversions::WriteHandoff(note, a, 1000));
        okayversions::LauncherArgs back;
        CHECK(okayversions::TakeHandoff(note, 1000, &back) && back.verify && back.version == "2.905.0");
        CHECK(okayversions::WriteHandoff(note, okayversions::ParseLauncherArgs({"--versions"}), 1000));
        CHECK(okayversions::TakeHandoff(note, 1000, &back) && !back.verify);   // (and an old note without the word reads as before)
    }

    TEST_MAIN_RESULT();
}
