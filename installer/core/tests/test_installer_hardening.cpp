// OkayInstaller stage 6, hardening (docs/engine/okayinstaller_plan.md): the core under damaged input, crashes at random
// points over many changes, unusual names and long paths, and the repair without a record (Verify.hpp) that the launcher's
// "Verify files" now runs on. Temporary folders only; no network. Written for this repository.
//
//   bugs found by this file, each with the check that failed first:
//     1. a backup left in the journal folder by an earlier change (Windows could not delete it) was taken for this change's
//        own backup and "put back" over a new file by a roll-back
//     2. two paths that Windows stores as one file because they differ only in the case of a non-ASCII letter ("É.txt",
//        "é.txt") were both accepted
//   CheckFiles and RepairFiles: every state, a bad download, a running program's old copy kept, user data refused, and a
//     crash at every point of a repair followed by recovery
//   fuzz: manifests (schema 1 and 2), records, the list of installs and the journal, damaged, truncated and with huge
//     numbers; nothing crashes, nothing outside the install folder changes, what is accepted is valid and round-trips
//   soak: many install / update / modify / repair / uninstall cycles with a crash at a random point and a random recovery;
//     after each the folder is exactly one valid state and the person's files are untouched
//   long paths and unusual names: spaces, non-ASCII, punctuation, 255-character parts, deep folders
//
// Seeds are fixed (a run is repeatable); OKAY_SOAK_ROUNDS and OKAY_FUZZ_ROUNDS make a longer run.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "TestSupport.hpp"
#include "okayinstall/Common.hpp"
#include "okayinstall/Detect.hpp"
#include "okayinstall/Durable.hpp"
#include "okayinstall/Manifest.hpp"
#include "okayinstall/Operations.hpp"
#include "okayinstall/SafePath.hpp"
#include "okayinstall/Transaction.hpp"
#include "okayinstall/Verify.hpp"

using namespace okayinstall;
using namespace okayinstall::test;

namespace {

// A small, repeatable random source (xorshift64*; not for anything secret).
struct Rng {
    std::uint64_t s;
    explicit Rng(std::uint64_t seed) : s(seed ? seed : 0x9E3779B97F4A7C15ull) {}
    std::uint64_t Next() {
        s ^= s >> 12;
        s ^= s << 25;
        s ^= s >> 27;
        return s * 0x2545F4914F6CDD1Dull;
    }
    std::size_t Below(std::size_t n) { return n ? std::size_t(Next() % n) : 0; }
    bool Chance(int percent) { return int(Next() % 100) < percent; }
};

int EnvInt(const char* name, int fallback) {
    const char* v = std::getenv(name);
    if (!v || !*v) return fallback;
    const int n = std::atoi(v);
    return n > 0 ? n : fallback;
}

struct Base {
    fs::path path;
    FakePlatform platform;
    explicit Base(const std::string& name)
        : path(fs::temp_directory_path() / ("okayinstall-hard-" + name + "-" + RandomTag())), platform(path) {
        fs::create_directories(path / "home" / "programs");
        fs::create_directories(path / "opt");
        fs::create_directories(path / "sys");
    }
    ~Base() {
        std::error_code ec;
        for (fs::recursive_directory_iterator it(path, ec), end; !ec && it != end; it.increment(ec))
            fs::permissions(it->path(), fs::perms::owner_all, fs::perm_options::add, ec);
        fs::remove_all(path, ec);
    }
    Context Ctx() {
        Context c;
        c.platform = &platform;
        c.userIndexFolder = path / "index-user";
        c.systemIndexFolder = path / "index-system";
        c.freeSpace = [](const fs::path&, std::uint64_t& f) { f = 1ull << 40; return true; };
        return c;
    }
};

std::map<std::string, std::string> Snap(const fs::path& root) {
    return TreeSnapshot(root, [](const std::string& rel) { return rel == ".okayinstall" || rel.rfind(".okayinstall/", 0) == 0; }, true);
}
FileEntry Entry(const std::string& path, const std::string& content, const std::string& component = "core") {
    FileEntry f;
    f.path = path;
    f.size = content.size();
    f.sha256 = ShaOf(content);
    f.component = component;
    return f;
}

Payload MapPayload(const std::map<std::string, std::string>& files) {
    Payload p;
    p.fetch = [files](const FileEntry& f, const fs::path& dest, std::string& err) {
        const auto it = files.find(f.path);
        if (it == files.end()) { err = "not published"; return false; }
        Put(dest, it->second);
        return true;
    };
    return p;
}

// ---- bug 1: a stale backup in the journal folder ----------------------------------------------------------------------

void TestStaleBackup() {
    Base b("stale");
    const fs::path root = b.path / "app";
    Put(root / "keep.txt", "the person's file");
    // An earlier change committed, but its clean-up could not delete one backup (on Windows: a file still open).
    Put(TxnFolder(root) / "backup" / "0", "STALE: an old copy from an earlier change");
    Put(StagingFolder(root) / "new", "brand new file");
    Plan plan;
    plan.kind = TxnKind::Repair;
    plan.root = root;
    Op put;
    put.kind = OpKind::PutFile;
    put.path = "new.txt";   // not there before: step 0 writes the "none" marker
    put.staged = "new";
    put.size = std::string("brand new file").size();
    put.sha256 = ShaOf("brand new file");
    plan.ops.push_back(put);
    TxnHooks hooks;
    hooks.fault = [](const std::string& pt) { return pt == "op0:after" ? Fault::Fail : Fault::None; };
    const TxnResult r = Apply(plan, hooks);
    // Before the fix the roll-back found backup/0, took it for this step's backup and put the stale file at new.txt.
    CHECK_MSG(r.outcome == Outcome::RolledBack || r.outcome == Outcome::Busy, OutcomeName(r.outcome));
    CHECK_MSG(!fs::exists(root / "new.txt"), "rolled back to: " + Get(root / "new.txt"));
    CHECK(Get(root / "keep.txt") == "the person's file");
    CHECK(!HasPending(root));
    // With the leftover gone, the same change works.
    hooks.fault = nullptr;
    Put(StagingFolder(root) / "new", "brand new file");
    const TxnResult again = Apply(plan, hooks);
    CHECK_MSG(again.outcome == Outcome::Ok, again.error);
    CHECK(Get(root / "new.txt") == "brand new file");
}

// ---- bug 2: names Windows stores as one file ------------------------------------------------------------------------

void TestCaseFolding() {
    Manifest m;
    m.product = "demo";
    m.displayName = "Demo";
    m.version = "1.0.0";
    m.components = {{"core", "Core", "", true, true}};
    std::string err;
    const char* pairs[][2] = {{"Donn\xC3\xA9" "es/\xC3\x89t\xC3\xA9.txt", "donn\xC3\xA9" "es/\xC3\xA9t\xC3\xA9.txt"},   // É / é
                              {"\xC3\x84rger.txt", "\xC3\xA4rger.txt"},                                                    // Ä / ä
                              {"\xD0\x9C\xD0\xB8\xD1\x80.txt", "\xD0\xBC\xD0\xB8\xD1\x80.txt"},                            // М / м (Cyrillic)
                              {"\xCE\xA9mega.txt", "\xCF\x89mega.txt"},                                                    // Ω / ω (Greek)
                              {"\xC5\x81\xC3\xB3" "d\xC5\xBA.txt", "\xC5\x82\xC3\xB3" "d\xC5\xBA.txt"}};                      // Ł / ł
    for (const auto& p : pairs) {
        m.files = {Entry(p[0], "a"), Entry(p[1], "b")};
        CHECK_MSG(!ValidateManifest(m, err), std::string("accepted: ") + p[0] + " and " + p[1]);
    }
    // Different letters stay different.
    m.files = {Entry("\xC3\xA9t\xC3\xA9.txt", "a"), Entry("\xC3\xA8t\xC3\xA8.txt", "b"), Entry("ss.txt", "c"), Entry("\xC3\x9F.txt", "d")};
    CHECK_MSG(ValidateManifest(m, err), err);
    // A file and a folder that differ only in such a letter are refused too.
    m.files = {Entry("\xC3\x89t\xC3\xA9", "a"), Entry("\xC3\xA9t\xC3\xA9/x.txt", "b")};
    CHECK(!ValidateManifest(m, err));

    // Bug 3: an update that only changes the case of such a letter ("Été.txt" in 1.0.0, "été.txt" in 2.0.0) planned
    // "put été.txt" and "remove Été.txt". On Windows that is one file: the remove deleted the new file. Planned like the
    // same name in ASCII ("Readme" -> "README"): one put, no remove.
    Base b("fold-update");
    Context ctx = b.Ctx();
    const std::map<std::string, std::string> f1 = {{"\xC3\x89t\xC3\xA9.txt", "summer"}, {"Readme.txt", "r1"}};
    const std::map<std::string, std::string> f2 = {{"\xC3\xA9t\xC3\xA9.txt", "summer, new"}, {"README.txt", "r2"}};
    Manifest v1 = m, v2 = m;
    v1.files.clear();
    v2.files.clear();
    v2.version = "2.0.0";
    for (const auto& kv : f1) v1.files.push_back(Entry(kv.first, kv.second));
    for (const auto& kv : f2) v2.files.push_back(Entry(kv.first, kv.second));
    std::map<std::string, std::string> both = f1;
    both.insert(f2.begin(), f2.end());
    ctx.payload = MapPayload(both);
    InstallRequest req;
    req.manifest = v1;
    req.root = b.path / "home" / "programs" / "fold";
    CHECK(Install(req, ctx).ok());
    std::vector<std::string> removes;
    ctx.hooks.planned = [&](const Plan& p) {
        for (const Op& op : p.ops) if (op.kind == OpKind::RemoveFile && op.path != kRecordRel) removes.push_back(op.path);
    };
    CHECK(Update(req.root, v2, ctx).ok());
    CHECK_MSG(removes.empty(), "planned to remove " + (removes.empty() ? std::string() : removes[0]));
}

// ---- CheckFiles and RepairFiles -----------------------------------------------------------------------------------------

struct Release {
    std::map<std::string, std::string> files = {
        {"App.exe", "MZ the launcher"}, {"README.txt", "read me"}, {"Tools/Engine.exe", "MZ the editor ......"},
        {"Tools/Player.exe", "MZ the player"}, {"examples/boat/lake.scene", "{\"lake\": 1}"}, {"Assets/Fonts/Sans.ttf", "font"}};
    std::vector<FileEntry> List() const {
        std::vector<FileEntry> out;
        for (const auto& kv : files) out.push_back(Entry(kv.first, kv.second));
        return out;
    }
    void InstallTo(const fs::path& root) const {
        for (const auto& kv : files) Put(root / RelPath(kv.first), kv.second);
    }
};

std::vector<std::size_t> BadIndexes(const CheckReport& r) {
    std::vector<std::size_t> v;
    for (const FileCheck& c : r.bad) v.push_back(c.index);
    return v;
}

void TestCheckAndRepair() {
    const Release rel;
    const std::vector<FileEntry> list = rel.List();
    {
        Base b("check");
        const fs::path root = b.path / "inst";
        rel.InstallTo(root);
        Put(root / "settings.cfg", "mine");
        Put(root / "Tools/notes.txt", "mine too");
        Put(root / "Tools/Engine.exe.verify-new", "a repair that crashed");
        fs::remove(root / "Tools/Player.exe");
        Put(root / "README.txt", "READ ME");                 // same size, other bytes
        Put(root / "Assets/Fonts/Sans.ttf", "font, longer");  // other size
        CheckOptions opt;
        opt.leftoverSuffix = ".verify-new";
        opt.skipExtra = [](std::string_view rel) { return rel.size() >= 4 && rel.substr(rel.size() - 4) == ".cfg"; };
        const CheckReport r = CheckFiles(root, list, opt);
        CHECK(r.checked == list.size() && r.ok == list.size() - 3 && r.bad.size() == 3);
        std::map<std::string, FileState> st;
        for (const FileCheck& c : r.bad) st[list[c.index].path] = c.state;
        CHECK(st["Tools/Player.exe"] == FileState::Missing && st["README.txt"] == FileState::Changed && st["Assets/Fonts/Sans.ttf"] == FileState::Changed);
        CHECK(r.extra == std::vector<std::string>{"Tools/notes.txt"});
        CHECK(r.leftovers.size() == 1 && !fs::exists(root / "Tools/Engine.exe.verify-new"));

        // Repair, with README's download tampered with and the running launcher's file kept as App.exe.old.
        Put(root / "App.exe", "MZ a damaged launcher");
        const CheckReport r2 = CheckFiles(root, list, opt);
        CHECK(r2.bad.size() == 4);
        std::map<std::string, std::string> served = rel.files;
        served["README.txt"] = "tampered";
        FileRepairOptions ro;
        ro.payload = MapPayload(served);
        ro.stageSuffix = ".verify-new";
        ro.keepOldAt = [](const fs::path& t) { fs::path k = t; if (t.filename() == "App.exe") k += ".old"; else k.clear(); return k; };
        const FileRepairResult rr = RepairFiles(root, list, BadIndexes(r2), ro);
        CHECK(rr.repaired.size() == 3 && rr.failed.size() == 1 && rr.failed[0].first == "README.txt");
        CHECK(rr.failed.size() == 1 && rr.failed[0].second.find("not the published file") != std::string::npos);
        CHECK(Get(root / "README.txt") == "READ ME" && !fs::exists(root / "README.txt.verify-new"));
        CHECK(Get(root / "App.exe") == rel.files.at("App.exe") && Get(root / "App.exe.old") == "MZ a damaged launcher");
        CHECK(Get(root / "Tools/Player.exe") == rel.files.at("Tools/Player.exe"));
        CHECK(Get(root / "settings.cfg") == "mine" && Get(root / "Tools/notes.txt") == "mine too");
        CHECK(!fs::exists(MetaFolder(root)));   // no record: the installer's own folder is gone again
        // An old copy from an earlier update in the kept name's place: replaced, the repair still works.
        Put(root / "App.exe", "MZ damaged again");
        const FileRepairResult rr2 = RepairFiles(root, list, BadIndexes(CheckFiles(root, list)), ro);
        CHECK(Get(root / "App.exe.old") == "MZ damaged again" && Get(root / "App.exe") == rel.files.at("App.exe"));
        CHECK(rr2.failed.size() == 1);   // README is still served tampered
        // Refused paths, running programs, nothing to fetch from.
        FileRepairOptions r3 = ro;
        r3.payload = MapPayload(rel.files);
        r3.refused = [](std::string_view p) { return p == "README.txt"; };
        r3.inUse = [](const FileEntry& f) { return f.path == "Tools/Engine.exe"; };
        Put(root / "Tools/Engine.exe", "MZ damaged editor");
        const FileRepairResult rr3 = RepairFiles(root, list, BadIndexes(CheckFiles(root, list)), r3);
        CHECK(rr3.repaired.empty() && rr3.failed.size() == 2 && Get(root / "Tools/Engine.exe") == "MZ damaged editor");
    }

    // A crash at every point of a repair (two files, one of them the running program's), then recovery: each file is the
    // old one or the new one, never a mix, the kept copy is never lost, and the next repair finishes.
    std::vector<std::string> points;
    auto setup = [&](const fs::path& root) {
        rel.InstallTo(root);
        Put(root / "App.exe", "MZ a damaged launcher");
        fs::remove(root / "examples/boat/lake.scene");
        Put(root / "mine.txt", "the person's");
    };
    FileRepairOptions ro;
    ro.payload = MapPayload(rel.files);
    ro.stageSuffix = ".verify-new";
    ro.keepOldAt = [](const fs::path& t) { fs::path k = t; if (t.filename() == "App.exe") k += ".old"; else k.clear(); return k; };
    {
        Base b("points");
        const fs::path root = b.path / "inst";
        setup(root);
        FileRepairOptions o = ro;
        o.fault = [&](const std::string& p) { points.push_back(p); return Fault::None; };
        CHECK(RepairFiles(root, list, BadIndexes(CheckFiles(root, list)), o).ok());
    }
    CHECK(points.size() >= 10);
    for (std::size_t k = 0; k < points.size(); ++k) {
        for (Fault kind : {Fault::Fail, Fault::Crash}) {
            Base b("repair-every");
            const fs::path root = b.path / "inst";
            setup(root);
            FileRepairOptions o = ro;
            std::size_t n = 0;
            o.fault = [&](const std::string&) { return n++ == k ? kind : Fault::None; };
            const FileRepairResult r = RepairFiles(root, list, BadIndexes(CheckFiles(root, list)), o);
            const std::string where = "repair " + std::string(kind == Fault::Crash ? "crash" : "fail") + " at " + points[k];
            if (kind == Fault::Crash) {
                CHECK_MSG(r.crashed, where);
                const RecoverResult rec = RecoverFolder(root);
                CHECK_MSG(rec.outcome == Outcome::Ok || rec.outcome == Outcome::RolledBack, where + ": " + rec.error);
            }
            CHECK_MSG(!HasPending(root), where);
            const std::string app = Get(root / "App.exe");
            CHECK_MSG(app == "MZ a damaged launcher" || app == rel.files.at("App.exe"), where + ": App.exe is " + app);
            if (app == rel.files.at("App.exe")) CHECK_MSG(Get(root / "App.exe.old") == "MZ a damaged launcher", where);
            CHECK_MSG(!fs::exists(root / "examples/boat/lake.scene") || Get(root / "examples/boat/lake.scene") == rel.files.at("examples/boat/lake.scene"), where);
            CHECK_MSG(Get(root / "mine.txt") == "the person's", where);
            FileRepairOptions clean = ro;
            const FileRepairResult again = RepairFiles(root, list, BadIndexes(CheckFiles(root, list)), clean);
            CHECK_MSG(again.ok(), where + (again.failed.empty() ? "" : ": " + again.failed[0].second));
            CHECK_MSG(CheckFiles(root, list).bad.empty(), where);
            CHECK_MSG(!fs::exists(MetaFolder(root)), where);
        }
    }
    std::printf("repair: %zu fault points, each failed and crashed\n", points.size());
}

// ---- long paths and unusual names ---------------------------------------------------------------------------------------

void TestUnusualNames() {
    Base b("names");
    Context ctx = b.Ctx();
    const std::string longPart(250, 'n');
    std::string deep;
    for (int i = 0; i < 30; ++i) deep += "level" + std::to_string(i) + "/";
    const std::map<std::string, std::string> files = {
        {"with space/and more spaces.txt", "spaces"},
        {"Donn\xC3\xA9" "es/\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E.txt", "utf-8"},
        {"punct/#hash% & plus+ = ;comma, 'quote' @at! ~tilde [x] {y} (z).dat", "punctuation"},
        {"emoji/\xF0\x9F\x8E\xAE game.txt", "four-byte UTF-8"},
        {"long/" + longPart + ".bin", "a part of 254 characters"},
        {deep + "bottom.txt", "thirty folders deep"},
        {"UPPER/lower.TXT", "case"},
        {".hidden-ish/not-hidden-really.txt", "a dot at the start of a part below the root"}};
    Manifest m;
    m.product = "names";
    m.displayName = "Names";
    m.version = "1.0.0";
    m.components = {{"core", "Core", "", true, true}};
    for (const auto& kv : files) m.files.push_back(Entry(kv.first, kv.second));
    std::string err;
    CHECK_MSG(ValidateManifest(m, err), err);
    // The install folder itself has a long name, spaces and non-ASCII letters (the whole path is well over 260 characters).
    const fs::path root = b.path / "home" / "programs" / ("Okay Space \xC3\x9C" + std::string(120, 'x')) / "v 1";
    CHECK(PathText(root / RelPath(deep + "bottom.txt")).size() > 260);
    ctx.payload = MapPayload(files);
    InstallRequest req;
    req.manifest = m;
    req.root = root;
    const OpReport r = Install(req, ctx);
    CHECK_MSG(r.ok(), r.error);
    for (const auto& kv : files) CHECK_MSG(Get(root / RelPath(kv.first)) == kv.second, kv.first);
    CHECK(CheckFiles(root, m.files).bad.empty());
    Put(root / RelPath("punct/#hash% & plus+ = ;comma, 'quote' @at! ~tilde [x] {y} (z).dat"), "damaged");
    const OpReport rep = Repair(root, ctx);
    CHECK_MSG(rep.ok() && rep.badFiles.size() == 1, rep.error);
    const OpReport un = Uninstall(root, ctx);
    CHECK_MSG(un.ok() && !fs::exists(root), un.error);

    // A part that the file system refuses (a 255-byte name plus our staging suffix is too long): the install fails
    // cleanly and leaves nothing.
    Manifest big = m;
    big.files = {Entry("ok.txt", "fine"), Entry("x/" + std::string(255, 'y'), "the longest name a part may have")};
    CHECK_MSG(ValidateManifest(big, err), err);
    std::map<std::string, std::string> bigFiles = {{"ok.txt", "fine"}, {"x/" + std::string(255, 'y'), "the longest name a part may have"}};
    ctx.payload = MapPayload(bigFiles);
    req.manifest = big;
    req.root = b.path / "home" / "programs" / "big";
    const OpReport rb = Install(req, ctx);
    if (rb.ok()) {
        CHECK(Get(req.root / "x" / std::string(255, 'y')) == "the longest name a part may have");
        CHECK(Uninstall(req.root, ctx).ok());
    } else {
        CHECK_MSG(rb.outcome == Outcome::RolledBack, rb.error);
    }
    CHECK(!fs::exists(req.root));
    // And with a 256-byte part the manifest itself is refused.
    big.files = {Entry("x/" + std::string(256, 'y'), "too long")};
    CHECK(!ValidateManifest(big, err));
}

// ---- fuzzing ------------------------------------------------------------------------------------------------------------

const char* const kTokens[] = {"1e309", "-1", "18446744073709551616", "99999999999999999999999999", "1.5", "0", "-0", "null",
                               "true", "\"\"", "[]", "{}", "\"../x\"", "\"C:/x\"", "\"a\\\\b\"", "\"con\"", "\"\\u0000\"",
                               "\"\\ud800\"", "[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[", "\"2.0.0\"", "\"okayspace-install\"", "\"okay-install\"",
                               "\"core\"", "\"editor\"", "4294967296", "9007199254740993", "\"" "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa" "\""};

std::string Mutate(std::string s, Rng& rng) {
    const int edits = 1 + int(rng.Below(4));
    for (int e = 0; e < edits; ++e) {
        if (s.empty()) { s = kTokens[rng.Below(sizeof kTokens / sizeof *kTokens)]; continue; }
        const std::size_t at = rng.Below(s.size());
        switch (rng.Below(7)) {
        case 0: s[at] = char(s[at] ^ (1u << rng.Below(8))); break;                           // flip a bit
        case 1: s.resize(at); break;                                                          // truncate
        case 2: s.erase(at, 1 + rng.Below(16)); break;                                        // drop a few bytes
        case 3: s.insert(at, s.substr(rng.Below(s.size()), rng.Below(64))); break;            // repeat a piece
        case 4: s.insert(at, kTokens[rng.Below(sizeof kTokens / sizeof *kTokens)]); break;    // an interesting token
        case 5: {                                                                             // replace a number with a huge one
            const std::size_t d = s.find_first_of("0123456789", at);
            if (d != std::string::npos) s.replace(d, 1, kTokens[rng.Below(3) + 1]);
            break;
        }
        default: s[at] = char(rng.Below(256)); break;                                         // any byte
        }
    }
    return s;
}

std::string GoodManifestText(int schema) {
    if (schema == 1) {
        return "{\"schema\": 1, \"kind\": \"okayspace-install\", \"version\": \"2.905.0\", \"package\": \"OkaySpace.zip\", "
               "\"packageRoot\": \"OkaySpace/\", \"files\": ["
               "{\"path\": \"OkaySpace.exe\", \"size\": 3, \"sha256\": \"" + ShaOf("abc") + "\", \"source\": \"OkaySpace.exe\"},"
               "{\"path\": \"Tools/OkayEngine.exe\", \"size\": 4, \"sha256\": \"" + ShaOf("abcd") + "\", \"part\": \"editor\"},"
               "{\"path\": \"examples/a b/c.txt\", \"size\": 0, \"sha256\": \"" + ShaOf("") + "\"}]}";
    }
    Manifest m;
    m.product = "demo";
    m.displayName = "Demo";
    m.version = "1.2.3";
    m.components = {{"core", "Core", "the program", true, true}, {"docs", "Docs", "", false, false}};
    m.files = {Entry("App.exe", "app"), Entry("Docs/readme.txt", "readme", "docs"), Entry("a/b/c/d.dat", "deep")};
    return WriteManifest(m);
}

void FuzzManifestsAndRecords(int rounds) {
    Rng rng(0x5EED0001);
    int accepted = 0;
    std::string err;
    std::vector<std::string> seeds = {GoodManifestText(1), GoodManifestText(2)};
    {
        Record rec;
        CHECK(ParseManifest(GoodManifestText(2), rec.manifest, err));
        rec.selected = {"core", "docs"};
        rec.installedAt = "2026-11-30T00:00:00Z";
        seeds.push_back(WriteRecord(rec));
    }
    for (const std::string& s : seeds) {   // the seeds themselves are good
        Manifest m;
        Record r;
        CHECK_MSG(ParseManifest(s, m, err) || ParseRecord(s, r, err), err);
    }
    for (int i = 0; i < rounds; ++i) {
        const std::string text = Mutate(seeds[std::size_t(i) % seeds.size()], rng);
        Manifest m;
        if (ParseManifest(text, m, err)) {
            ++accepted;
            CHECK_MSG(ValidateManifest(m, err), "accepted an invalid manifest: " + err);
            for (const FileEntry& f : m.files) CHECK(f.size <= kMaxFileBytes && IsSafeRelative(f.path) && IsHex64(f.sha256));
            Manifest back;
            CHECK_MSG(ParseManifest(WriteManifest(m), back, err), "does not read back: " + err);
            CHECK(WriteManifest(back) == WriteManifest(m));
        }
        Record r;
        if (ParseRecord(text, r, err)) {
            ++accepted;
            CHECK_MSG(ValidateManifest(r.manifest, err), err);
            Record back;
            CHECK_MSG(ParseRecord(WriteRecord(r), back, err), err);
            CHECK(WriteRecord(back) == WriteRecord(r));
        }
    }
    // Huge and hostile sizes are refused outright.
    for (const char* size : {"-1", "1e309", "18446744073709551616", "68719476737", "1.5", "\"3\"", "null"}) {
        const std::string t = "{\"schema\": 1, \"kind\": \"okayspace-install\", \"version\": \"1.0.0\", \"files\": [{\"path\": \"a\", \"size\": " +
                              std::string(size) + ", \"sha256\": \"" + std::string(64, 'a') + "\"}]}";
        Manifest m;
        CHECK_MSG(!ParseManifest(t, m, err), std::string("accepted size ") + size);
    }
    // A very deep nesting and a very long string do not crash the reader.
    Manifest m;
    (void)ParseManifest(std::string(100000, '[') + std::string(100000, ']'), m, err);
    (void)ParseManifest("{\"schema\": 2, \"product\": \"" + std::string(1 << 20, 'a') + "\"}", m, err);
    std::printf("fuzz manifests and records: %d rounds, %d accepted\n", rounds, accepted);
}

void FuzzIndex(int rounds) {
    Base b("fuzz-index");
    const fs::path folder = b.path / "index";
    Index good;
    for (int i = 0; i < 3; ++i) {
        IndexEntry e;
        e.product = "demo";
        e.displayName = "Demo";
        e.version = std::to_string(i + 1) + ".0.0";
        e.root = b.path / ("inst" + std::to_string(i));
        good.Upsert(e);
    }
    std::string err;
    CHECK(SaveIndex(folder, good, err));
    const std::string seed = Get(IndexFile(folder));
    Rng rng(0x5EED0002);
    int ok = 0;
    for (int i = 0; i < rounds; ++i) {
        Put(IndexFile(folder), Mutate(seed, rng));
        Index idx;
        if (LoadIndex(folder, idx, err)) {
            ++ok;
            for (const IndexEntry& e : idx.entries) CHECK(!e.root.empty());
            CHECK(SaveIndex(folder, idx, err));
        } else {
            CHECK(idx.entries.empty());
        }
    }
    std::printf("fuzz list of installs: %d rounds, %d read\n", rounds, ok);
}

// A crashed install's journal, damaged in every way: recovery never crashes, never writes outside the install folder, and
// either finishes or keeps the journal for later.
void FuzzJournal(int rounds) {
    Base b("fuzz-journal");
    Context ctx = b.Ctx();
    const std::map<std::string, std::string> files = {{"App.exe", "app"}, {"Data/a.dat", "data a"}, {"Data/deep/b.dat", "data b"},
                                                      {"Tools/E.exe", "engine"}};
    Manifest m;
    m.product = "demo";
    m.displayName = "Demo";
    m.version = "1.0.0";
    m.components = {{"core", "Core", "", true, true}};
    for (const auto& kv : files) m.files.push_back(Entry(kv.first, kv.second));
    const fs::path tmpl = b.path / "home" / "programs" / "template";
    Put(tmpl / "mine.txt", "the person's file");
    ctx.payload = MapPayload(files);
    ctx.hooks.fault = [](const std::string& pt) { return pt == "op4:mid" ? Fault::Crash : Fault::None; };
    InstallRequest req;
    req.manifest = m;
    req.root = tmpl;
    CHECK(Install(req, ctx).outcome == Outcome::Crashed);
    CHECK(HasPending(tmpl));
    const std::string plan = Get(JournalPath(tmpl)), state = Get(TxnFolder(tmpl) / "state.json");
    // A sentinel beside the install: nothing may ever touch it.
    Put(b.path / "home" / "programs" / "outside" / "sentinel.txt", "outside");
    Put(b.path / "home" / "programs" / "App.exe", "outside 2");
    Rng rng(0x5EED0003);
    int finished = 0, kept = 0;
    for (int i = 0; i < rounds; ++i) {
        const fs::path root = b.path / "home" / "programs" / "case";
        std::error_code ec;
        fs::remove_all(root, ec);
        fs::copy(tmpl, root, fs::copy_options::recursive, ec);
        const int which = int(rng.Below(3));
        if (which != 1) Put(JournalPath(root), Mutate(plan, rng));
        if (which != 0) Put(TxnFolder(root) / "state.json", Mutate(state, rng));
        if (rng.Chance(10)) fs::remove(TxnFolder(root) / "state.json", ec);
        TxnHooks hooks;
        const RecoverResult rr = Recover(root, rng.Chance(50) ? RecoverMode::RollBack : RecoverMode::Resume, hooks);
        CHECK(rr.found);
        if (rr.outcome == Outcome::Ok || rr.outcome == Outcome::RolledBack) {
            ++finished;
            CHECK_MSG(!HasPending(root), "a finished recovery left its journal");
        } else {
            ++kept;
            CHECK_MSG(rr.outcome == Outcome::RollbackFailed && HasPending(root), OutcomeName(rr.outcome));
        }
        CHECK(Get(root / "mine.txt") == "the person's file");
        CHECK(Get(b.path / "home" / "programs" / "outside" / "sentinel.txt") == "outside");
        CHECK(Get(b.path / "home" / "programs" / "App.exe") == "outside 2");
    }
    std::printf("fuzz journal: %d rounds, %d recovered, %d kept for later\n", rounds, finished, kept);
}

// ---- soak -----------------------------------------------------------------------------------------------------------------

struct Version {
    Manifest m;
    std::map<std::string, std::string> files;
};

Version MakeVersion(int n) {
    Version v;
    v.m.product = "soak";
    v.m.displayName = "Soak";
    v.m.version = std::to_string(n) + ".0.0";
    v.m.components = {{"core", "Core", "", true, true}, {"extras", "Extras", "", false, true}, {"docs", "Docs", "", false, false}};
    auto add = [&](const std::string& path, const std::string& content, const std::string& comp) {
        v.files[path] = content;
        v.m.files.push_back(Entry(path, content, comp));
    };
    add("App.exe", "app v" + std::to_string(n), "core");
    add("Tools/Engine.exe", "engine " + std::to_string(n / 2), "core");   // the same in two versions in a row
    for (int i = 0; i < 6; ++i)
        if ((i + n) % 3 != 0) add("Data/set" + std::to_string(i % 2) + "/file" + std::to_string(i) + ".dat", "data " + std::to_string(i * n), "core");
    add("Extras/x" + std::to_string(n % 2) + ".txt", "extra", "extras");
    add("Docs/readme.txt", "docs " + std::to_string(n), "docs");
    return v;
}

void Soak(int rounds) {
    Base b("soak");
    std::vector<Version> versions;
    for (int n = 1; n <= 4; ++n) versions.push_back(MakeVersion(n));
    std::map<std::string, std::string> all;
    for (const Version& v : versions)
        for (const auto& kv : v.files) all[kv.first + "@" + ShaOf(kv.second)] = kv.second;
    Payload payload;
    payload.fetch = [&all](const FileEntry& f, const fs::path& dest, std::string& err) {
        const auto it = all.find(f.path + "@" + f.sha256);
        if (it == all.end()) { err = "not published"; return false; }
        Put(dest, it->second);
        return true;
    };
    const fs::path root = b.path / "home" / "programs" / "Soak";
    const std::map<std::string, std::string> mine = {{"mine.txt", "the person's file"}, {"Data/save.sav", "a save"}, {"Tools/notes.txt", "notes"}};
    Rng rng(0x5EED0004);
    int crashes = 0, oks = 0, rolledBack = 0;
    for (int round = 0; round < rounds; ++round) {
        Context ctx = b.Ctx();
        ctx.payload = payload;
        Record rec;
        std::string err;
        const bool installed = ReadRecordAt(root, rec, err);
        if (!installed) { for (const auto& kv : mine) Put(root / RelPath(kv.first), kv.second); }
        // A crash at a random point (or none), counted over the fault points the change reaches.
        const int crashAt = rng.Chance(60) ? int(rng.Below(40)) : -1;
        int seen = 0;
        ctx.hooks.fault = [&](const std::string&) { return seen++ == crashAt ? Fault::Crash : Fault::None; };
        const Version& next = versions[rng.Below(versions.size())];
        OpReport r;
        if (!installed) {
            InstallRequest req;
            req.manifest = next.m;
            req.root = root;
            if (rng.Chance(50)) { req.components = {"docs"}; req.useDefaults = false; }
            r = Install(req, ctx);
        } else {
            switch (rng.Below(5)) {
            case 0: r = Update(root, next.m, ctx); break;
            case 1: {
                Put(root / RelPath(rec.manifest.files[rng.Below(rec.manifest.files.size())].path), "damaged by the soak");
                r = Repair(root, ctx);
                break;
            }
            case 2: {
                const Version* same = nullptr;
                for (const Version& v : versions) if (v.m.version == rec.manifest.version) same = &v;
                std::vector<std::string> comps;
                if (rng.Chance(50)) comps.push_back("docs");
                if (rng.Chance(50)) comps.push_back("extras");
                r = Modify(root, same->m, comps, ctx);
                break;
            }
            case 3: r = Uninstall(root, ctx); break;
            default: r = Update(root, next.m, ctx); break;
            }
        }
        if (r.outcome == Outcome::Crashed) {
            ++crashes;
            ctx.hooks.fault = nullptr;
            ctx.recoverMode = rng.Chance(50) ? RecoverMode::RollBack : RecoverMode::Resume;
            for (const RecoverResult& x : RecoverAll(ctx))
                CHECK_MSG(x.outcome == Outcome::Ok || x.outcome == Outcome::RolledBack, "round " + std::to_string(round) + ": " + x.error);
        } else if (r.ok()) {
            ++oks;
        } else {
            ++rolledBack;
        }
        // The folder is exactly one valid state: no journal, and either no install at all (only the person's files and
        // nothing of ours) or a record whose every file is right.
        const std::string where = "soak round " + std::to_string(round);
        CHECK_MSG(!HasPending(root), where);
        Record now;
        if (ReadRecordAt(root, now, err)) {
            const CheckReport cr = CheckFiles(root, now.manifest.files);
            bool damagedBySoak = false;
            for (const FileCheck& c : cr.bad) damagedBySoak |= Get(root / RelPath(now.manifest.files[c.index].path)) == "damaged by the soak";
            CHECK_MSG(cr.bad.empty() || damagedBySoak, where + ": " + (cr.bad.empty() ? "" : now.manifest.files[cr.bad[0].index].path));
            if (damagedBySoak) { ctx.hooks.fault = nullptr; CHECK(Repair(root, ctx).ok()); }
            for (const auto& kv : mine) CHECK_MSG(Get(root / RelPath(kv.first)) == kv.second, where + ": " + kv.first);
            std::set<std::string> expected = {"mine.txt", "Data/save.sav", "Tools/notes.txt"};
            for (const FileEntry& f : now.manifest.files) expected.insert(f.path);
            for (const auto& kv : Snap(root))
                if (kv.second != "dir") CHECK_MSG(expected.count(kv.first), where + ": stray file " + kv.first);
        } else {
            for (const auto& kv : Snap(root))
                if (kv.second != "dir") CHECK_MSG(mine.count(kv.first), where + ": left behind " + kv.first);
            for (const auto& kv : mine) CHECK_MSG(Get(root / RelPath(kv.first)) == kv.second, where + ": " + kv.first);
        }
    }
    std::printf("soak: %d rounds, %d crashed and recovered, %d finished, %d refused or rolled back\n", rounds, crashes, oks, rolledBack);
}

}  // namespace

int main() {
    TestStaleBackup();
    TestCaseFolding();
    TestCheckAndRepair();
    TestUnusualNames();
    const int fuzz = EnvInt("OKAY_FUZZ_ROUNDS", 3000);
    FuzzManifestsAndRecords(fuzz);
    FuzzIndex(fuzz / 3);
    FuzzJournal(fuzz / 3);
    Soak(EnvInt("OKAY_SOAK_ROUNDS", 400));
    std::printf("%d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
