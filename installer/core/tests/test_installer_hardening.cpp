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
//   stage 7 (follow-ups 12 and 13): the extended-length path form ("\\?\", a pure function), an install, check and repair
//     under a folder of more than 300 characters, and a journal damaged beyond reading: reported with its file, never undone
//     from, set aside (with a crash at each point of that), then every file checked and repaired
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
#include "okayinstall/LongPath.hpp"
#include "LongPathForm.hpp"   // the shared helper the core wraps (stage 8): its pure decisions
#include "okayinstall/Manifest.hpp"
#include "okayinstall/Operations.hpp"
#include "okayinstall/SafePath.hpp"
#include "okayinstall/Transaction.hpp"
#include "okayinstall/Verify.hpp"

using namespace okayinstall;
using namespace okayinstall::test;

namespace {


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

// ---- stage 7, follow-up 12: long paths ------------------------------------------------------------------------------------

void TestExtendedLengthForm() {
    std::string why;
    auto ok = [&](const std::wstring& in, const std::wstring& want) {
        why.clear();
        const std::wstring got = ToExtendedLength(in, &why);
        CHECK_MSG(got == want, why);
        CHECK(FromExtendedLength(got) != got || got.empty());   // the prefix comes off again
    };
    auto refused = [&](const std::wstring& in) {
        why.clear();
        CHECK(ToExtendedLength(in, &why).empty());
        CHECK(!why.empty());
    };
    // Drive paths, either slash, repeated and trailing separators.
    ok(L"C:\\Games\\OkaySpace", L"\\\\?\\C:\\Games\\OkaySpace");
    ok(L"c:/Games//OkaySpace/", L"\\\\?\\c:\\Games\\OkaySpace");
    ok(L"D:\\Games/mixed\\slashes/file.txt", L"\\\\?\\D:\\Games\\mixed\\slashes\\file.txt");
    ok(L"C:\\", L"\\\\?\\C:\\");
    ok(L"C:/", L"\\\\?\\C:\\");
    // Network (UNC) paths.
    ok(L"\\\\server\\share\\dir\\f.txt", L"\\\\?\\UNC\\server\\share\\dir\\f.txt");
    ok(L"//server/share/dir/", L"\\\\?\\UNC\\server\\share\\dir");
    ok(L"\\\\server\\share", L"\\\\?\\UNC\\server\\share");
    // Already in the extended form: unchanged.
    CHECK(ToExtendedLength(L"\\\\?\\C:\\already\\there") == L"\\\\?\\C:\\already\\there");
    CHECK(ToExtendedLength(L"\\\\?\\UNC\\s\\x\\y") == L"\\\\?\\UNC\\s\\x\\y");
    // Refused: relative, drive-relative, rooted without a drive, devices, a bad UNC path, "." and "..", trailing dots or
    // spaces, NUL, empty.
    refused(L"relative\\path");
    refused(L"relative/path");
    refused(L"file.txt");
    refused(L"C:relative");
    refused(L"C:");
    refused(L"\\rooted\\no\\drive");
    refused(L"/rooted");
    refused(L"\\\\server");
    refused(L"\\\\server\\");
    refused(L"\\\\.\\COM1");
    refused(L"//./PhysicalDrive0");
    refused(L"//?/C:/written/with/slashes");
    refused(L"C:\\a\\..\\b");
    refused(L"C:\\a\\.\\b");
    refused(L"\\\\server\\share\\..\\other");
    refused(L"C:\\trailing.\\x");
    refused(L"C:\\space \\x");
    refused(std::wstring(L"C:\\a") + L'\0' + L"b");
    refused(L"");
    // Back to the ordinary form.
    CHECK(FromExtendedLength(L"\\\\?\\C:\\a\\b") == L"C:\\a\\b");
    CHECK(FromExtendedLength(L"\\\\?\\UNC\\server\\share\\a") == L"\\\\server\\share\\a");
    CHECK(FromExtendedLength(L"C:\\plain") == L"C:\\plain");
    CHECK(FromExtendedLength(L"/home/x") == L"/home/x");
    // A long Windows path of 400 characters converts, and its parts are kept as they are.
    std::wstring longPath = L"C:\\Games";
    for (int i = 0; i < 20; ++i) longPath += L"\\part-" + std::wstring(16, wchar_t(L'a' + i));
    CHECK(longPath.size() > 400);
    CHECK(ToExtendedLength(longPath) == L"\\\\?\\" + longPath);
#if !defined(_WIN32)
    // Off Windows the core's paths are handed over as they are.
    const fs::path p = fs::path("/tmp") / std::string(300, 'z') / "f";
    CHECK(SysPath(p) == p);
#endif
}

// ---- stage 8, follow-up 15: the shared helper's decisions (shared/LongPathForm.hpp) ---------------------------------------

void TestSharedLongPathDecisions() {
    namespace lp = okaylongpath;
    // SysPath's decision on an absolute, normalised Windows path: short ones as they are, long ones in the extended form,
    // ones that cannot be converted as they are, prefixed ones unchanged.
    std::wstring longPath = L"C:\\Games";
    while (longPath.size() < lp::kExtendedFrom) longPath += L"\\part-abcdefgh";
    const std::wstring shortPath = L"C:\\Games\\OkaySpace";
    CHECK(lp::ExtendedIfLong(shortPath) == shortPath);
    CHECK(lp::ExtendedIfLong(longPath) == L"\\\\?\\" + longPath);
    CHECK(lp::ExtendedIfLong(longPath.substr(0, lp::kExtendedFrom - 1)) == longPath.substr(0, lp::kExtendedFrom - 1));
    CHECK(lp::ExtendedIfLong(longPath.substr(0, lp::kExtendedFrom)) == L"\\\\?\\" + longPath.substr(0, lp::kExtendedFrom));
    CHECK(lp::ExtendedIfLong(L"\\\\?\\" + longPath) == L"\\\\?\\" + longPath);
    const std::wstring withDots = longPath + L"\\..\\x";
    CHECK(lp::ExtendedIfLong(withDots) == withDots);   // not normalised: refused, used as it is
    const std::wstring unc = L"\\\\server\\share" + longPath.substr(2);
    CHECK(lp::ExtendedIfLong(unc) == L"\\\\?\\UNC\\server\\share" + longPath.substr(2));
    // The core's names are the shared helper's.
    CHECK(ToExtendedLength(longPath) == lp::ToExtendedLength(longPath));
    CHECK(kExtendedFrom == lp::kExtendedFrom);
    // MAX_PATH: 259 characters still fit, 260 do not; the prefix does not count (the ordinary form is what is stored).
    const std::wstring p259 = L"C:\\" + std::wstring(256, L'x');
    CHECK(p259.size() == 259);
    CHECK(!lp::PastMaxPath(std::wstring_view(p259)));
    CHECK(lp::PastMaxPath(std::wstring_view(p259 + L"y")));
    CHECK(!lp::PastMaxPath(std::wstring_view(L"\\\\?\\" + p259)));
    // Counted as Windows counts, on every OS: one UTF-16 unit per character, two above U+FFFF.
    CHECK(lp::WindowsLength(fs::u8path("C:/" + std::string(10, 'a'))) == 13);
    CHECK(lp::WindowsLength(fs::u8path("\xC3\xA9\xE2\x82\xAC")) == 2);          // e-acute and the euro sign: one unit each
    CHECK(lp::WindowsLength(fs::u8path("\xF0\x9F\x8E\xAE")) == 2);                // a game controller emoji: a surrogate pair
    CHECK(!PastMaxPath(fs::u8path("C:/" + std::string(256, 'a'))));
    CHECK(PastMaxPath(fs::u8path("C:/" + std::string(257, 'a'))));
    std::string emoji;
    for (int i = 0; i < 129; ++i) emoji += "\xF0\x9F\x8E\xAE";               // 129 characters, 258 units
    CHECK(PastMaxPath(fs::u8path("C:/" + emoji)));
    // PlainPath and SysPath leave paths alone off Windows; on Windows PlainPath undoes SysPath.
    const fs::path deep = fs::u8path("/tmp/" + std::string(300, 'q'));
#if defined(_WIN32)
    CHECK(PlainPath(SysPath(deep)) == fs::absolute(deep).lexically_normal());
#else
    CHECK(PlainPath(deep) == deep && SysPath(deep) == deep);
#endif
}

void TestLongPathRoundTrip() {
    Base b("long");
    Context ctx = b.Ctx();
    // The install folder alone is more than 300 characters (each part stays under the 255 a file system allows).
    const fs::path root = b.path / "home" / "programs" / ("Okay " + std::string(150, 'L')) / ("Space " + std::string(150, 'M'));
    CHECK(PathText(root).size() > 300);
    std::string deep;
    for (int i = 0; i < 6; ++i) deep += "folder-" + std::to_string(i) + "-" + std::string(20, char('a' + i)) + "/";
    const std::map<std::string, std::string> files = {{"App.exe", "the program"}, {"Tools/Engine.exe", "the engine"},
                                                      {deep + "data.bin", "deep data"}, {"Docs/readme.txt", "readme"}};
    Manifest m;
    m.product = "long";
    m.displayName = "Long";
    m.version = "1.0.0";
    m.components = {{"core", "Core", "", true, true}};
    for (const auto& kv : files) m.files.push_back(Entry(kv.first, kv.second));
    // MakeDirs makes the whole chain, and answers true when it is already there.
    std::error_code ec;
    CHECK(MakeDirs(root / RelPath(deep), ec) && !ec);
    CHECK(fs::is_directory(root / RelPath(deep)));
    CHECK(MakeDirs(root / RelPath(deep), ec) && !ec);
    Put(root / "a-file", "x");
    CHECK(!MakeDirs(root / "a-file" / "below", ec) && ec);
    fs::remove_all(root, ec);

    ctx.payload = MapPayload(files);
    InstallRequest req;
    req.manifest = m;
    req.root = root;
    const OpReport r = Install(req, ctx);
    CHECK_MSG(r.ok(), r.error);
    CHECK(PathText(root / RelPath(deep + "data.bin")).size() > 450);
    for (const auto& kv : files) CHECK_MSG(Get(root / RelPath(kv.first)) == kv.second, kv.first);
    // Verify (the check), then both repairs: with the record, and without one (the launcher's Verify files).
    CHECK(CheckFiles(root, m.files).bad.empty());
    Put(root / RelPath(deep + "data.bin"), "damaged");
    fs::remove(root / "Tools" / "Engine.exe", ec);
    const CheckReport bad = CheckFiles(root, m.files);
    CHECK(bad.bad.size() == 2);
    const OpReport rep = Repair(root, ctx);
    CHECK_MSG(rep.ok() && rep.badFiles.size() == 2, rep.error);
    CHECK(CheckFiles(root, m.files).bad.empty());
    Put(root / "Docs" / "readme.txt", "changed");
    FileRepairOptions ro;
    ro.payload = MapPayload(files);
    ro.stageSuffix = ".verify-new";
    std::vector<std::size_t> which;
    for (const FileCheck& c : CheckFiles(root, m.files).bad) which.push_back(c.index);
    CHECK(which.size() == 1);
    const FileRepairResult fr = RepairFiles(root, m.files, which, ro);
    CHECK(fr.ok() && fr.repaired.size() == 1);
    CHECK(Get(root / "Docs" / "readme.txt") == "readme");
    // A crash in the middle of a repair under the long folder is put back by the next recovery.
    Put(root / "App.exe", "damaged again");
    FileRepairOptions crash = ro;
    crash.fault = [](const std::string& pt) { return pt == "op0:mid" ? Fault::Crash : Fault::None; };
    which.clear();
    for (const FileCheck& c : CheckFiles(root, m.files).bad) which.push_back(c.index);
    CHECK(RepairFiles(root, m.files, which, crash).crashed);
    CHECK(HasPending(root));
    const RecoverResult rec = RecoverFolder(root);
    CHECK(rec.found && rec.outcome == Outcome::RolledBack);
    CHECK(Get(root / "App.exe") == "damaged again");
    CHECK(Repair(root, ctx).ok());
    CHECK(CheckFiles(root, m.files).bad.empty());
    const OpReport un = Uninstall(root, ctx);
    CHECK_MSG(un.ok() && !fs::exists(root), un.error);
}

// ---- stage 7, follow-up 13: a journal damaged beyond reading ------------------------------------------------------------

std::vector<fs::path> DamagedFolders(const fs::path& root) {
    std::vector<fs::path> out;
    std::error_code ec;
    for (fs::directory_iterator it(MetaFolder(root), ec), end; !ec && it != end; it.increment(ec)) {
        const std::string n = it->path().filename().u8string();
        if (n.rfind("txn-", 0) == 0 && n.size() > 8 && n.compare(n.size() - 8, 8, ".damaged") == 0) out.push_back(it->path());
    }
    return out;
}

void TestDamagedJournal() {
    Base b("damaged");
    Context ctx = b.Ctx();
    const std::map<std::string, std::string> v1 = {{"App.exe", "app 1"}, {"Data/a.dat", "a 1"}, {"Data/b.dat", "b 1"}, {"Tools/E.exe", "e 1"}};
    const std::map<std::string, std::string> v2 = {{"App.exe", "app 2"}, {"Data/a.dat", "a 2"}, {"Data/b.dat", "b 2"}, {"Tools/E.exe", "e 2"},
                                                   {"Data/new.dat", "new in 2"}};
    auto manifest = [](const std::string& version, const std::map<std::string, std::string>& files) {
        Manifest m;
        m.product = "dmg";
        m.displayName = "Damaged";
        m.version = version;
        m.components = {{"core", "Core", "", true, true}};
        for (const auto& kv : files) m.files.push_back(Entry(kv.first, kv.second));
        return m;
    };
    const Manifest m1 = manifest("1.0.0", v1), m2 = manifest("2.0.0", v2);
    // The template: 1.0.0 installed, then an update to 2.0.0 cut off half-way (two files new, the record still 1.0.0).
    const fs::path tmpl = b.path / "home" / "programs" / "template";
    ctx.payload = MapPayload(v1);
    InstallRequest req;
    req.manifest = m1;
    req.root = tmpl;
    CHECK(Install(req, ctx).ok());
    Put(tmpl / "mine.txt", "the person's file");
    ctx.payload = MapPayload(v2);
    ctx.hooks.fault = [](const std::string& pt) { return pt == "op3:mid" ? Fault::Crash : Fault::None; };
    CHECK(Update(tmpl, m2, ctx).outcome == Outcome::Crashed);
    ctx.hooks.fault = nullptr;
    CHECK(HasPending(tmpl));
    {
        const JournalCheck jc = InspectJournal(tmpl);
        CHECK(jc.pending && !jc.damaged);   // a readable journal is never called damaged
    }
    const std::string goodPlan = Get(JournalPath(tmpl));
    const std::string damagedPlan = goodPlan.substr(0, goodPlan.size() / 2) + "\x01 not json";
    std::error_code ec;
    int counter = 0;
    auto fresh = [&](const std::string& planText) {
        const fs::path root = b.path / "home" / "programs" / ("case" + std::to_string(counter++));
        fs::remove_all(root, ec);
        fs::copy(tmpl, root, fs::copy_options::recursive, ec);
        Put(JournalPath(root), planText);
        // The list of installs knows the copy (Detect reads it).
        Index index;
        std::string e;
        LoadIndex(ctx.userIndexFolder, index, e);
        IndexEntry en;
        en.product = "dmg";
        en.displayName = "Damaged";
        en.version = "1.0.0";
        en.root = root;
        index.Upsert(en);
        SaveIndex(ctx.userIndexFolder, index, e);
        return root;
    };
    auto snapshotOf = [](const fs::path& root) { return Snap(root); };

    // 1. The damage is reported, with the file, and nothing is touched: not by Recover, Repair, Update or RecoverFolder.
    {
        const fs::path root = fresh(damagedPlan);
        const auto before = snapshotOf(root);
        const JournalCheck jc = InspectJournal(root);
        CHECK(jc.pending && jc.damaged && jc.file == JournalPath(root) && !jc.why.empty());
        TxnHooks hooks;
        const RecoverResult rr = Recover(root, RecoverMode::RollBack, hooks);
        CHECK(rr.outcome == Outcome::RollbackFailed && rr.damaged && rr.journalFile == JournalPath(root));
        ctx.payload = MapPayload(v1);
        const OpReport rep = Repair(root, ctx);
        CHECK(!rep.ok() && rep.journalDamaged && rep.journalFile == JournalPath(root));
        CHECK_MSG(rep.error.find("damaged") != std::string::npos && rep.error.find("plan.json") != std::string::npos, rep.error);
        CHECK(!Update(root, m2, ctx).ok());
        const RecoverResult rf = RecoverFolder(root);
        CHECK(rf.outcome == Outcome::RollbackFailed && rf.damaged);
        CHECK(snapshotOf(root) == before);
        CHECK(Get(JournalPath(root)) == damagedPlan);
        bool seen = false;
        for (const Installation& in : Detect({ctx.userIndexFolder}))
            if (in.entry.root == root) {
                seen = true;
                CHECK(in.state == InstallState::Pending && in.journalDamaged && in.journalFile == JournalPath(root));
            }
        CHECK(seen);
        // A readable journal is refused by the set-aside (it is recovered, never set aside).
        const fs::path good = fresh(goodPlan);
        const SetAsideResult sr = SetAsideDamagedJournal(good);
        CHECK(!sr.ok && !sr.error.empty());
        CHECK(Get(JournalPath(good)) == goodPlan && !FullCheckOwed(good));
        // And a folder without any journal.
        CHECK(!SetAsideDamagedJournal(b.path / "home" / "programs" / "nothing-here").ok);
    }
    // 2. Other kinds of damage: the state file, a plan that names an unsafe path, a state without its plan.
    {
        const fs::path root = fresh(goodPlan);
        Put(TxnFolder(root) / "state.json", "{\"id\": 12");
        const JournalCheck jc = InspectJournal(root);
        CHECK(jc.damaged && jc.file == TxnFolder(root) / "state.json");
        const fs::path root2 = fresh(goodPlan);
        std::string unsafe = goodPlan;
        const std::size_t at = unsafe.find("\"path\":\"");
        CHECK(at != std::string::npos);
        if (at != std::string::npos) unsafe.insert(at + 8, "../../");
        Put(JournalPath(root2), unsafe);
        CHECK(InspectJournal(root2).damaged);
        const fs::path root3 = fresh(goodPlan);
        fs::remove(JournalPath(root3), ec);
        const JournalCheck j3 = InspectJournal(root3);
        CHECK(j3.damaged && j3.why.find("missing") != std::string::npos);
        TxnHooks hooks;
        const RecoverResult r3 = Recover(root3, RecoverMode::RollBack, hooks);
        CHECK(r3.outcome == Outcome::RollbackFailed && r3.damaged);
        const fs::path root4 = fresh(goodPlan);
        Put(JournalPath(root4), std::string(64, ' ') + "{");   // not JSON
        CHECK(InspectJournal(root4).damaged);
    }
    // 3. Set aside, with a failure and a crash at each point; then the full check and repair puts every file right.
    for (const std::string& point : {std::string(), std::string("set-aside:begin"), std::string("set-aside:marked"), std::string("set-aside:moved")}) {
        for (const Fault how : {Fault::Crash, Fault::Fail}) {
            if (point.empty() && how == Fault::Fail) continue;
            const fs::path root = fresh(damagedPlan);
            const auto filesBefore = snapshotOf(root);
            FaultHook hook = [&](const std::string& pt) { return pt == point ? how : Fault::None; };
            SetAsideResult sr = SetAsideDamagedJournal(root, hook);
            CHECK(snapshotOf(root) == filesBefore);   // setting aside never touches an installed file
            CHECK(Get(root / "mine.txt") == "the person's file");
            const bool moved = point.empty() || point == "set-aside:moved";
            CHECK_MSG(sr.ok == point.empty(), point);
            CHECK_MSG(sr.crashed == (!point.empty() && how == Fault::Crash), point);
            CHECK_MSG(HasPending(root) == !moved, point);
            CHECK_MSG(FullCheckOwed(root) == (point != "set-aside:begin"), point);
            if (!moved) {
                CHECK(InspectJournal(root).damaged && Get(JournalPath(root)) == damagedPlan);   // still there, still refused
                sr = SetAsideDamagedJournal(root);                                             // asked again: it works now
                CHECK_MSG(sr.ok, sr.error);
            }
            CHECK(!HasPending(root) && FullCheckOwed(root));
            const std::vector<fs::path> aside = DamagedFolders(root);
            CHECK(aside.size() == 1);
            if (aside.size() == 1) {
                CHECK(Get(aside[0] / "plan.json") == damagedPlan);   // kept, never deleted
                CHECK(fs::exists(aside[0] / "state.json"));
                CHECK(fs::is_directory(aside[0] / "backup"));        // with its backups
                if (sr.ok) CHECK(sr.movedTo == aside[0]);
            }
            // Detect says the full check is owed.
            for (const Installation& in : Detect({ctx.userIndexFolder}))
                if (in.entry.root == root) CHECK(in.fullCheckOwed && !in.journalDamaged && !in.problem.empty());
            // The full check and repair against the record (1.0.0: the update never committed).
            ctx.payload = MapPayload(v1);
            Record rec;
            std::string e;
            CHECK(ReadRecordAt(root, rec, e) && rec.manifest.version == "1.0.0");
            const CheckReport check = CheckFiles(root, rec.manifest.files);
            CHECK(!check.bad.empty());   // the update had replaced some files
            const OpReport rep = Repair(root, ctx);
            CHECK_MSG(rep.ok(), rep.error);
            CHECK(CheckFiles(root, rec.manifest.files).bad.empty());
            for (const auto& kv : v1) CHECK(Get(root / RelPath(kv.first)) == kv.second);
            CHECK(Get(root / "mine.txt") == "the person's file");
            CHECK(ClearFullCheckOwed(root) && !FullCheckOwed(root));
            CHECK(DamagedFolders(root).size() == 1);   // the repair kept it too
            // Later changes work again, and an uninstall keeps the set-aside journal (only the person deletes it).
            ctx.payload = MapPayload(v2);
            CHECK(Update(root, m2, ctx).ok());
            CHECK(Uninstall(root, ctx).ok());
            CHECK(DamagedFolders(root).size() == 1);
            CHECK(!fs::exists(root / "App.exe") && Get(root / "mine.txt") == "the person's file");
        }
    }
    // 4. Another program holds the folder's lock: the set-aside waits (busy) and changes nothing.
    {
        const fs::path root = fresh(damagedPlan);
        FileLock held;
        std::string e;
        CHECK(held.Acquire(MetaFolder(root) / "lock", e));
        const SetAsideResult sr = SetAsideDamagedJournal(root);
        CHECK(!sr.ok && sr.busy);
        CHECK(HasPending(root) && !FullCheckOwed(root));
        held.Release();
        CHECK(SetAsideDamagedJournal(root).ok);
    }
    // 5. Two set-asides in one second get two names.
    {
        const fs::path root = fresh(damagedPlan);
        CHECK(SetAsideDamagedJournal(root).ok);
        fs::create_directories(TxnFolder(root));
        Put(JournalPath(root), damagedPlan);
        CHECK(SetAsideDamagedJournal(root).ok);
        CHECK(DamagedFolders(root).size() == 2);
    }
}

// ---- fuzzing ------------------------------------------------------------------------------------------------------------

const std::vector<std::string> kTokens = {"1e309", "-1", "18446744073709551616", "99999999999999999999999999", "1.5", "0", "-0", "null",
                               "true", "\"\"", "[]", "{}", "\"../x\"", "\"C:/x\"", "\"a\\\\b\"", "\"con\"", "\"\\u0000\"",
                               "\"\\ud800\"", "[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[", "\"2.0.0\"", "\"okayspace-install\"", "\"okay-install\"",
                               "\"core\"", "\"editor\"", "4294967296", "9007199254740993", "\"" "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa" "\""};
const std::vector<std::string> kHuge = {"-1", "18446744073709551616", "99999999999999999999999999"};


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
        const std::string text = Mutate(seeds[std::size_t(i) % seeds.size()], rng, kTokens, kHuge);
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
        Put(IndexFile(folder), Mutate(seed, rng, kTokens, kHuge));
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
    int finished = 0, kept = 0, setAside = 0;
    for (int i = 0; i < rounds; ++i) {
        const fs::path root = b.path / "home" / "programs" / "case";
        std::error_code ec;
        fs::remove_all(root, ec);
        fs::copy(tmpl, root, fs::copy_options::recursive, ec);
        const int which = int(rng.Below(3));
        if (which != 1) Put(JournalPath(root), Mutate(plan, rng, kTokens, kHuge));
        if (which != 0) Put(TxnFolder(root) / "state.json", Mutate(state, rng, kTokens, kHuge));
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
            // Stage 7: a journal that cannot be used is either reported as damaged (and can be set aside, after which
            // nothing is pending) or it is not (a step's undo failed): then setting it aside is refused.
            const JournalCheck jc = InspectJournal(root);
            CHECK(jc.damaged == rr.damaged);
            const SetAsideResult sr = SetAsideDamagedJournal(root);
            CHECK(sr.ok == rr.damaged);
            CHECK(HasPending(root) == !rr.damaged);
            if (rr.damaged) { ++setAside; CHECK(FullCheckOwed(root)); }
        }
        CHECK(Get(root / "mine.txt") == "the person's file");
        CHECK(Get(b.path / "home" / "programs" / "outside" / "sentinel.txt") == "outside");
        CHECK(Get(b.path / "home" / "programs" / "App.exe") == "outside 2");
    }
    std::printf("fuzz journal: %d rounds, %d recovered, %d kept for later (%d of them damaged and set aside)\n", rounds, finished, kept, setAside);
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
    TestExtendedLengthForm();
    TestSharedLongPathDecisions();
    TestLongPathRoundTrip();
    TestDamagedJournal();
    const int fuzz = EnvInt("OKAY_FUZZ_ROUNDS", 3000);
    FuzzManifestsAndRecords(fuzz);
    FuzzIndex(fuzz / 3);
    FuzzJournal(fuzz / 3);
    Soak(EnvInt("OKAY_SOAK_ROUNDS", 400));
    std::printf("%d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
