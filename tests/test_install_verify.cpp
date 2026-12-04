// "Verify files" (launcher/InstallVerify.cpp): reading the per-file list (install-manifest.json) and refusing bad ones, the fallback to the
// programs in versions.json, scanning a fake install folder (OK, missing, changed, extra, read-only, a file that cannot be read, cancel),
// repairing with a fake download source (a bad download is refused and the file left alone, temp name then rename, a file in use is
// skipped, cancel mid-way), taking a file out of a release zip, and that user data (projects, saves, settings, other editor versions) is
// never read as extra or written. Temp folders only, no network.
#include "test_framework.hpp"
#include "InstallVerify.hpp"
#include "OfficialGame.hpp"   // the bundled SHA-256 (the same one the launcher checks downloads with)
#include "ZipLite.hpp"        // the CRC-32 for the hand-made test zip
#include "okayinstall/Durable.hpp"       // WriteDurable: a hand-made install record
#include "okayinstall/LongPath.hpp"      // SysPath / MakeDirs: the test's own file helpers work past 260 characters on Windows
#include "LongPathForm.hpp"              // WalkTree / RemoveAll: the temp folders are wiped without std::filesystem's walks (see TempDir)
#include "okayinstall/Transaction.hpp"   // HasPending: the journal a cut-off repair leaves
#include "okayinstall/Verify.hpp"        // the core's repair, run with a power cut to leave a journal behind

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
    // Through okaylongpath's walks, never std::filesystem's: on Windows (MinGW) recursive_directory_iterator and remove_all list a
    // folder past MAX_PATH as if it were another folder (see LongPathForm.hpp, "folders"), so wiping the long-path block's
    // 300-character install never ended and the test was killed after 300 s on the Windows test machine.
    static void Wipe(const fs::path& p) {
        std::error_code ec;
        okaylongpath::WalkTree(p, [](const okaylongpath::DirEntry& e) {
            std::error_code pe;
            if (!e.link) fs::permissions(okayinstall::SysPath(e.path), fs::perms::owner_write, fs::perm_options::add, pe);
            return true;
        }, ec);
        okaylongpath::RemoveAll(p, ec);
    }
};

// Through SysPath, as the launcher's own file code: the long-path test below puts the install in a folder of more than
// 300 characters, which plain create_directories / ofstream cannot reach on Windows (the install was never written, so
// every check after it failed on the Windows test machine). Elsewhere SysPath is the path itself.
void Write(const fs::path& p, const std::string& text) {
    std::error_code ec;
    okayinstall::MakeDirs(p.parent_path(), ec);
    std::ofstream(okayinstall::SysPath(p), std::ios::binary | std::ios::trunc) << text;
}
std::string Read(const fs::path& p) {
    std::ifstream in(okayinstall::SysPath(p), std::ios::binary);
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

// The launcher's repair as VerifyFilesJob sets it up: downloads from `server`, the running launcher's old file kept as OkaySpace.exe.old.
RepairIO LauncherRepair(FakeServer& server) {
    RepairIO rio;
    rio.fetch = server.Fn();
    rio.backupFor = [](const fs::path& p) { fs::path b = p; b += ".old"; return b; };
    rio.keepBackup = [](const fs::path& p) { return p.filename() == "OkaySpace.exe"; };
    return rio;
}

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

// The launcher's list as the core's file entries, and a core repair that is served the release's bytes.
std::vector<okayinstall::FileEntry> CoreFiles(const Expected& e) {
    std::vector<okayinstall::FileEntry> files;
    for (const ExpectedFile& f : e.files) {
        okayinstall::FileEntry c;
        c.path = f.path; c.size = f.size; c.sha256 = f.sha256; c.component = f.part;
        files.push_back(c);
    }
    return files;
}
okayinstall::FileRepairOptions CoreRepair() {
    okayinstall::FileRepairOptions o;
    o.payload.fetch = [](const okayinstall::FileEntry& f, const fs::path& dest, std::string&) { Write(dest, Release()[f.path]); return true; };
    return o;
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
    TEST_STEP("reading the per-file list");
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
    TEST_STEP("what counts as user data");
    {
        for (const char* p : {"launcher.cfg", "news.cfg", "okay_update.log", "Versions/2.900.0/Tools/OkayEngine.exe", "Games/Official/game.exe",
                              "Projects/A/b.okayscene", "Saves/slot1.sav", ".okayofficial/manifest.json", "Tools/imgui.ini", "Tools/.cache/x", "logs/a.txt"})
            CHECK(IsUserData(p));
        for (const char* p : {"OkaySpace.exe", "README.txt", "VERSION.txt", "Tools/OkayEngine.exe", "examples/boat/boat_lake.okayscene",
                              "Assets/Fonts/DejaVuSans.ttf", "xbox-src/engine/src/Core/Image.cpp", "Versions.txt"})
            CHECK(!IsUserData(p));
    }

    // ---- an intact install --------------------------------------------------------------------------------------------------------------
    TEST_STEP("an intact install");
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
    TEST_STEP("missing, changed, extra, read-only, unreadable; then repair");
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
        CHECK(ScanSummary(r).find("5 of 8 files need repair: 1 missing, 3 changed, 1 could not be read.") == 0);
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
    TEST_STEP("a file in use, a download that fails, and the plural words");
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
    TEST_STEP("cancel: while scanning, and half way through a repair");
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
    TEST_STEP("the running launcher keeps its backup (the restart cleans it up)");
    {
        TempDir t;
        Install(t.path, Release());
        Write(t.path / "OkaySpace.exe", "MZ damaged launcher");
        const Expected e = Parse(ManifestFor(Release()));
        const Report r = Scan(t.path, e);
        FakeServer server;
        const RepairIO rio = LauncherRepair(server);
        const RepairResult rr = Repair(t.path, e, r, rio);
        CHECK(rr.ok() && Read(t.path / "OkaySpace.exe") == Release()["OkaySpace.exe"] && Read(t.path / "OkaySpace.exe.old") == "MZ damaged launcher");
    }

    // ---- no per-file list: the programs from versions.json ------------------------------------------------------------------------
    TEST_STEP("no per-file list: the programs from versions.json");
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
        CHECK(ScanSummary(r).find("The 3 programs are OK. The other files of this install could not be checked") == 0);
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
    TEST_STEP("choosing what to check against, and where files download from");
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

        // The installer is offered only when the version list names it with a checksum (owner, v2.904.0.540: the button opened a "not found"
        // page because test builds had no installer and the address was made up).
        okayversions::Entry dev = entry;
        dev.version = "2.904.0.540";
        dev.inBucket = true;
        CHECK(InstallerUrl(dev, false, bucket, "v{version}/{file}").empty());                 // not listed: no link
        dev.files[kInstallerName] = {1234, std::string(64, 'a')};
        CHECK(InstallerUrl(dev, false, bucket, "v{version}/{file}") == bucket + "dev/v2.904.0.540/OkaySpace-Setup.exe");
        CHECK(InstallerUrl(dev, true, bucket, "v{version}/{file}").empty());                  // an editor version beside the launcher: never
        okayversions::Entry gone = dev;
        gone.inBucket = false;
        CHECK(InstallerUrl(gone, false, bucket, "v{version}/{file}").empty());                // pruned from the bucket: nothing to download
        okayversions::Entry nosum = dev;
        nosum.files[kInstallerName].sha256.clear();
        CHECK(InstallerUrl(nosum, false, bucket, "v{version}/{file}").empty());               // listed without a checksum: not offered
        okayversions::Entry rel = entry;
        rel.inBucket = true;
        rel.files[kInstallerName] = {1234, std::string(64, 'b')};
        CHECK(InstallerUrl(rel, false, bucket, "") == bucket + "v2.905.0/OkaySpace-Setup.exe");

        // Reinstalling is needed only when a file by file repair cannot put everything back.
        Report rep;
        rep.full = true;
        CHECK(!NeedsReinstall(full, rep));                                                     // all fine
        rep.full = false;
        CHECK(!NeedsReinstall(none, rep));   // only the programs were checked: Repair downloads them again, no reinstall dead end (owner, 2026-11-30)
        Expected noZip = full;
        noZip.package.clear();
        std::size_t dataIdx = 0, progIdx = 0;
        for (std::size_t k = 0; k < noZip.files.size(); ++k) (noZip.files[k].source.empty() ? dataIdx : progIdx) = k;
        CHECK(noZip.files[dataIdx].source.empty() && !noZip.files[progIdx].source.empty());
        Report broken;
        broken.full = true;
        broken.bad.push_back({progIdx, State::Changed, ""});
        CHECK(!NeedsReinstall(noZip, broken));                                                    // a program comes down on its own
        broken.bad.push_back({dataIdx, State::Missing, ""});
        CHECK(NeedsReinstall(noZip, broken));                                                     // a data file with no zip to take it from
        Expected withZip = noZip;
        withZip.package = "OkaySpace-windows-v2.905.0.zip";
        CHECK(!NeedsReinstall(withZip, broken));                                                  // the release zip has it
        broken.cancelled = true;
        CHECK(!NeedsReinstall(noZip, broken));                                                    // a stopped check says nothing
    }

    // ---- taking files out of the release zip ------------------------------------------------------------------------------------------
    TEST_STEP("taking files out of the release zip");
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
    TEST_STEP("the editor's Help > Verify Files starts the launcher with --verify-files [<version>]");
    {
        const okayversions::LauncherArgs a = okayversions::ParseLauncherArgs({"--verify-files", "2.905.0"});
        CHECK(a.verify && a.versions && a.version == "2.905.0");
        const okayversions::LauncherArgs b = okayversions::ParseLauncherArgs({"--verify-files"});
        CHECK(b.verify && b.versions && b.version.empty());
        CHECK(!okayversions::ParseLauncherArgs({"--versions", "2.905.0"}).verify);
        // --console starts the launcher in console mode (launcher/ConsoleMode.hpp) and opens no page.
        CHECK(okayversions::ParseLauncherArgs({"--console"}).console && !okayversions::ParseLauncherArgs({"--console"}).versions);
        CHECK(!okayversions::ParseLauncherArgs({"--versions", "2.905.0"}).console);
        // A launcher that is already running gets it through the hand-off note, verify flag included.
        TempDir t;
        const fs::path note = t.path / "handoff.txt";
        CHECK(okayversions::WriteHandoff(note, a, 1000));
        okayversions::LauncherArgs back;
        CHECK(okayversions::TakeHandoff(note, 1000, &back) && back.verify && back.version == "2.905.0");
        CHECK(okayversions::WriteHandoff(note, okayversions::ParseLauncherArgs({"--versions"}), 1000));
        CHECK(okayversions::TakeHandoff(note, 1000, &back) && !back.verify);   // (and an old note without the word reads as before)
    }

    // ---- the core underneath: a repair cut off by a power cut is put back first; the installer's folder goes again ----------------
    TEST_STEP("the core underneath: a repair cut off by a power cut is put back first; the installer's folder goes again");
    {
        TempDir t;
        Install(t.path, Release());
        Write(t.path / "OkaySpace.exe", "MZ damaged launcher");
        Write(t.path / "Tools/OkaySpacePlayer.exe", "MZ damaged player");
        const Expected e = Parse(ManifestFor(Release()));
        const Report r = Scan(t.path, e);
        CHECK(r.bad.size() == 2);
        // The core's own repair of the same files, stopped half-way through moving the first one (as a power cut would).
        const std::vector<okayinstall::FileEntry> files = CoreFiles(e);
        okayinstall::FileRepairOptions o = CoreRepair();
        o.keepOldAt = [](const fs::path& p) { fs::path b = p; if (p.filename() == "OkaySpace.exe") b += ".old"; else b.clear(); return b; };
        o.fault = [](const std::string& pt) { return pt == "op1:mid" ? okayinstall::Fault::Crash : okayinstall::Fault::None; };
        std::vector<std::size_t> which;
        for (const FileCheck& c : r.bad) which.push_back(c.index);
        CHECK(okayinstall::RepairFiles(t.path, files, which, o).crashed);
        CHECK(okayinstall::HasPending(t.path) && !fs::exists(t.path / "OkaySpace.exe"));   // moved aside, the new one not in yet
        // The next Verify files: its repair puts the cut-off step back first, then repairs both files.
        FakeServer server;
        const RepairIO rio = LauncherRepair(server);
        const RepairResult rr = Repair(t.path, e, Scan(t.path, e), rio);
        CHECK(rr.ok() && rr.repaired.size() == 2 && Scan(t.path, e).bad.empty());
        CHECK(Read(t.path / "OkaySpace.exe.old") == "MZ damaged launcher");
        CHECK(!okayinstall::HasPending(t.path) && !fs::exists(t.path / ".okayinstall"));   // an install without a record keeps nothing there
        // A step that cannot finish (the staged copy is gone and the journal says it was half-way): RecoverFolder rolls it back.
        Write(t.path / "VERSION.txt", "2.904.0\n");
        o.fault = [](const std::string& pt) { return pt == "op0:mid" ? okayinstall::Fault::Crash : okayinstall::Fault::None; };
        const std::size_t ver = [&] { for (std::size_t i = 0; i < files.size(); ++i) if (files[i].path == "VERSION.txt") return i; return files.size(); }();
        CHECK(okayinstall::RepairFiles(t.path, files, {ver}, o).crashed);
        const okayinstall::RecoverResult rec = okayinstall::RecoverFolder(t.path);
        CHECK(rec.found && rec.outcome == okayinstall::Outcome::RolledBack && Read(t.path / "VERSION.txt") == "2.904.0\n");
        CHECK(!fs::exists(t.path / ".okayinstall"));
    }

    // ---- stage 7, follow-up 13: a repair cut off, then its journal damaged beyond reading -------------------------------------------------
    TEST_STEP("stage 7, follow-up 13: a repair cut off, then its journal damaged beyond reading");
    // The same steps VerifyFilesJob runs: RecoverFolder says "damaged" with the file (the page shows the button), nothing is touched; then
    // "Set the damaged journal aside and check all files": the journal is renamed (kept), every file is scanned and the bad ones repaired with
    // the launcher's rules, and the owed full check is cleared. A crash during the set-aside is safe at each point.
    for (const char* crashAt : {"", "set-aside:begin", "set-aside:marked", "set-aside:moved"}) {
        TempDir t;
        Install(t.path, Release());
        Write(t.path / "OkaySpace.exe", "MZ damaged launcher");
        Write(t.path / "Tools/OkaySpacePlayer.exe", "MZ damaged player");
        Write(t.path / "Projects/mine.okayscene", "the person's scene");
        const Expected e = Parse(ManifestFor(Release()));
        const std::vector<okayinstall::FileEntry> files = CoreFiles(e);
        okayinstall::FileRepairOptions o = CoreRepair();
        o.fault = [](const std::string& pt) { return pt == "op0:mid" ? okayinstall::Fault::Crash : okayinstall::Fault::None; };
        std::vector<std::size_t> which;
        for (const FileCheck& c : Scan(t.path, e).bad) which.push_back(c.index);
        CHECK(okayinstall::RepairFiles(t.path, files, which, o).crashed);
        Write(okayinstall::JournalPath(t.path), "{\"schema\": 1, \"id\": \"0011");   // the plan, damaged
        const okayinstall::RecoverResult rec = okayinstall::RecoverFolder(t.path);
        CHECK(rec.outcome == okayinstall::Outcome::RollbackFailed && rec.damaged && rec.journalFile == okayinstall::JournalPath(t.path));
        CHECK(okayinstall::HasPending(t.path) && Read(t.path / "Tools/OkaySpacePlayer.exe") == "MZ damaged player");
        // The person clicks the button; maybe the power goes during it.
        okayinstall::SetAsideResult sa = okayinstall::SetAsideDamagedJournal(t.path, [crashAt](const std::string& pt) {
            return pt == crashAt ? okayinstall::Fault::Crash : okayinstall::Fault::None; });
        if (!sa.ok && okayinstall::HasPending(t.path)) sa = okayinstall::SetAsideDamagedJournal(t.path);   // the next click
        CHECK(!okayinstall::HasPending(t.path) && okayinstall::FullCheckOwed(t.path));
        CHECK(okayinstall::RecoverFolder(t.path).outcome == okayinstall::Outcome::Ok);   // nothing left to recover
        const Report r = Scan(t.path, e);
        CHECK(r.bad.size() >= 1 && r.extra.empty());   // (the set-aside journal is not a file the list looks at)
        FakeServer server;
        const RepairResult rr = Repair(t.path, e, r, LauncherRepair(server));
        CHECK(rr.ok() && Scan(t.path, e).bad.empty());
        CHECK(okayinstall::ClearFullCheckOwed(t.path) && !okayinstall::FullCheckOwed(t.path));
        CHECK(Read(t.path / "Projects/mine.okayscene") == "the person's scene");
        int kept = 0;
        std::error_code ec;
        for (fs::directory_iterator it(t.path / ".okayinstall", ec), end; !ec && it != end; it.increment(ec))
            if (it->path().extension() == ".damaged") { ++kept; CHECK(Read(it->path() / "plan.json") == "{\"schema\": 1, \"id\": \"0011"); }
        CHECK(kept == 1);
    }

    // ---- an editor version the Versions page installed is checked against its install record ------------------------------------------
    TEST_STEP("an editor version the Versions page installed is checked against its install record");
    {
        TempDir t;
        const fs::path root = t.path / "Versions" / "2.905.0";
        Write(root / "Tools/OkayEngine.exe", Release()["Tools/OkayEngine.exe"]);
        Write(root / "Tools/OkaySpacePlayer.exe", Release()["Tools/OkaySpacePlayer.exe"]);
        Write(root / "Tools/SDL2.dll", "sdl bytes");
        okayinstall::Record rec;
        rec.manifest.product = "okayspace-editor";
        rec.manifest.displayName = "OkaySpace editor";
        rec.manifest.version = "2.905.0";
        rec.manifest.components = {{"editor", "Editor", "", true, true}};
        for (const char* n : {"Tools/OkaySpacePlayer.exe", "Tools/SDL2.dll", "Tools/OkayEngine.exe"}) {
            okayinstall::FileEntry f;
            f.path = n;
            const std::string body = std::string(n) == "Tools/SDL2.dll" ? std::string("sdl bytes") : Release()[n];
            f.size = body.size(); f.sha256 = Sha(body); f.component = "editor";
            f.source = std::string(n) == "Tools/SDL2.dll" ? "SDL2.dll" : fs::path(n).filename().string();
            rec.manifest.files.push_back(f);
        }
        rec.selected = {"editor"};
        std::string err;
        CHECK(okayinstall::WriteDurable(root / ".okayinstall" / "record.json", okayinstall::WriteRecord(rec), err));
        okayversions::Entry entry;
        entry.version = "2.905.0";
        for (const auto& kv : kSources) entry.files[kv.second] = {Release()[kv.first].size(), Sha(Release()[kv.first])};
        const Expected side = ChooseExpected(entry, true, root, nullptr, "");
        CHECK(side.full && side.files.size() == 3 && side.note.empty());   // SDL2.dll too, which versions.json may not list
        CHECK(Scan(root, side).bad.empty() && ScanSummary(Scan(root, side)).find("All 3 files OK.") == 0);
        Write(root / "Tools/SDL2.dll", "sdl bytez");
        CHECK(Scan(root, side).bad.size() == 1);
        // A record that disagrees with the signed index is not trusted: the programs from versions.json instead.
        okayversions::Entry other = entry;
        other.files["OkayEngine.exe"].sha256 = std::string(64, 'e');
        const Expected fallback = ChooseExpected(other, true, root, nullptr, "");
        CHECK(fallback.files.size() == 2);
        // No record (an older version, or one put there by hand): the programs from versions.json, as before.
        TempDir t2;
        CHECK(ChooseExpected(entry, true, t2.path, nullptr, "").files.size() == 2);
    }

    // ---- stage 8, follow-up 15: Verify files on an install in a folder of more than 300 characters -----------------------------------
    TEST_STEP("stage 8, follow-up 15: Verify files on an install in a folder of more than 300 characters");
    {
        TempDir t;
        const fs::path root = t.path / ("Okay " + std::string(150, 'L')) / ("Space " + std::string(150, 'M'));
        CHECK(root.u8string().size() > 300);
        Install(root, Release());
        const Expected e = Parse(ManifestFor(Release()));
        CHECK(Scan(root, e).bad.empty());
        fs::remove(okayinstall::SysPath(root / "Tools/OkaySpacePlayer.exe"));
        Write(root / "README.txt", "short");
        const Report r = Scan(root, e);
        CHECK(r.bad.size() == 2);
        FakeServer server;
        const RepairResult rr = Repair(root, e, r, LauncherRepair(server));
        CHECK(rr.ok() && rr.repaired.size() == 2 && server.calls == 2);
        CHECK(Read(root / "Tools/OkaySpacePlayer.exe") == Release()["Tools/OkaySpacePlayer.exe"]);
        CHECK(Scan(root, e).bad.empty());
        for (const auto& kv : Release()) CHECK(!fs::exists(okayinstall::SysPath(root / fs::u8path(kv.first + kStageSuffix))));
    }

    // ---- install-manifest.json schema 1 through the core: the part rule, case, and a schema 2 list is still refused --------------------
    TEST_STEP("install-manifest.json schema 1 through the core: the part rule, case, and a schema 2 list is still refused");
    {
        const Expected e = Parse(ManifestFor(Release()));
        for (const ExpectedFile& f : e.files) CHECK(f.part == (f.path.rfind("Tools/", 0) == 0 ? "editor" : "launcher"));
        Expected x; std::string err;
        const std::string sha(64, 'a');
        CHECK(!ParseManifest("{\"schema\": 1, \"kind\": \"okayspace-install\", \"version\": \"2.905.0\", \"files\": ["
                             "{\"path\": \"\u00c9t\u00e9.txt\", \"size\": 1, \"sha256\": \"" + sha + "\"},"
                             "{\"path\": \"\u00e9t\u00e9.txt\", \"size\": 1, \"sha256\": \"" + sha + "\"}]}", x, err));   // one file on Windows
        CHECK(!ParseManifest("{\"schema\": 1, \"kind\": \"something-else\", \"version\": \"2.905.0\", \"files\": ["
                             "{\"path\": \"a\", \"size\": 1, \"sha256\": \"" + sha + "\"}]}", x, err));
    }

    // ---- what the page says about a check (owner, 2026-11-30: "upgrade verify files ... tons of more work") -----------------------------
    TEST_STEP("what the page says about a check (owner, 2026-11-30: \"upgrade verify files ... tons of more work\")");
    {
        TempDir t;
        Install(t.path, Release());
        // Every file fine and the check complete: green, nothing to repair.
        const Expected full = Parse(ManifestFor(Release()));
        const ResultView good = DescribeScan(full, Scan(t.path, full));
        CHECK(good.tone == Tone::Good && good.headline == "All 8 files are OK." && good.unchecked.empty() && good.lines.empty());
        CHECK(!good.canRepair && !good.offerRedownload);
        // Only the programs (no per-file list): never green, says plainly what was not checked, and offers to download the programs again
        // instead of sending the person to reinstall.
        okayversions::Entry entry;
        entry.version = "2.905.0";
        for (const auto& kv : kSources) entry.files[kv.second] = {Release()[kv.first].size(), Sha(Release()[kv.first])};
        const Expected progs = ChooseExpected(entry, false, t.path, nullptr, "");
        const ResultView part = DescribeScan(progs, Scan(t.path, progs));
        CHECK(part.tone == Tone::Partial && part.headline == "The 3 programs are OK.");
        CHECK(part.unchecked.find("could not be checked") != std::string::npos && part.unchecked.find("published without") != std::string::npos);
        CHECK(part.unchecked.find("einstall") == std::string::npos);   // no "reinstall" dead end
        CHECK(part.offerRedownload && !part.canRepair && part.redownloadLabel == "Download the 3 programs again");
        // "Download the programs again" repairs exactly those programs: every file of the check, nothing else.
        const Report all = AllAsBad(progs, Scan(t.path, progs));
        CHECK(all.bad.size() == 3);
        FakeServer server;
        const RepairResult rr = Repair(t.path, progs, all, LauncherRepair(server));
        CHECK(rr.ok() && server.calls == 3 && rr.repaired.size() == 3);
        // Missing, changed and unreadable are counted apart; each line says what Repair will do; one Repair button for all of them.
        fs::remove(t.path / "Tools/OkaySpacePlayer.exe");
        Write(t.path / "README.txt", "short");
        Write(t.path / "examples/boat/boat_lake.okayscene", "{\"scene\": \"BOAT\"}");
        const Report r = Scan(t.path, full);
        const ResultView bad = DescribeScan(full, r);
        CHECK(bad.tone == Tone::Bad && bad.missing == 1 && bad.changed == 2 && bad.unreadable == 0);
        CHECK(bad.headline == "3 of 8 files need repair: 1 missing, 2 changed.");
        CHECK(bad.lines.size() == 3 && bad.canRepair && bad.repairLabel == "Repair 3 files");
        for (const std::string& l : bad.lines) CHECK(l.find("Repair downloads it again") != std::string::npos);
        // A data file with no download of its own and no release zip: said so on its line, and Repair is not offered for what it cannot fix.
        Expected noZip = full;
        noZip.package.clear();
        const ResultView stuck = DescribeScan(noZip, Scan(t.path, noZip));
        CHECK(stuck.canRepair);   // (the missing program can still be repaired)
        bool saysCant = false;
        for (const std::string& l : stuck.lines) if (l.find("can't be repaired on its own") != std::string::npos) saysCant = true;
        CHECK(saysCant);
        // A stopped check: neither green nor a repair offer.
        Report stopped = r;
        stopped.cancelled = true;
        const ResultView st = DescribeScan(full, stopped);
        CHECK(st.tone == Tone::Stopped && !st.canRepair && !st.offerRedownload);
        // After a repair the files are checked again, and the summary says how that went.
        const RepairResult fixed = Repair(t.path, full, r, LauncherRepair(server));
        const Report again = Scan(t.path, full);
        CHECK(fixed.ok() && again.bad.empty());
        CHECK(RepairSummary(r, fixed, &again) == "3 files were repaired. Checked again: all 8 files are OK.");
        Report still = again;
        still.bad.push_back({0, State::Changed, ""});
        CHECK(RepairSummary(r, fixed, &still).find("Checked again: 1 file still needs repair.") != std::string::npos);
    }

    TEST_MAIN_RESULT();
}
