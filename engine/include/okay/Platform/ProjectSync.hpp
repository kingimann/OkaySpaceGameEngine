#pragma once
// Project cloud sync: a project folder kept the same on every device of one player, offline first
// (docs/sql/project_sync.sql is the server side; docs/platform/okay_backend_audit.md lists it).
//
// How it works:
//   - The folder's files are listed with their SHA-256 (okayofficial::FileSha256, the shared hash of a file; a file whose size
//     and time did not change is not hashed again).
//   - The server keeps the project's file list at its latest revision, and each content once in the private "projects"
//     bucket under <owner>/<project>/<sha256>.
//   - The last list both sides agreed on is kept in <project>/.okaysync/base.txt. Each file is decided three ways:
//       only this device changed it         -> upload (or record its deletion)
//       only the server changed it          -> download (or move the local copy to .okaysync/trash/)
//       both changed it to different things -> a scene is merged with the engine's scene merge when that is clean;
//                                              anything else keeps BOTH copies: this device's version is renamed
//                                              "name.conflict-<device>.ext" and uploaded too, the server's takes the name.
//       an edit always wins over a deletion, so nothing is lost.
//   - Local work is never deleted: a file the server removed is moved to .okaysync/trash/<time>/, a file overwritten by a
//     download had no local changes (it equals the agreed version, which stays on the server).
//   - Offline it does nothing on the network and keeps the changes in .okaysync/pending.txt; uploads that finished are
//     remembered there too, so a sync that was cut off resumes without sending them again. A commit made from an old
//     revision is refused by the server (someone synced first), and the sync starts over from the newer revision.
//
// Requests go through OkayBackend (Database, Storage), so tests answer from a fake transport and the account service's Db() /
// Storage() carry the signed-in token. Header-only, no <mutex>/<thread> (CLAUDE.md rule 21a). Our own code, written from the
// three-way merge idea (a common ancestor decides who changed what), FIPS 180-4 (SHA-256, through the engine's one copy),
// PostgREST's and Supabase Storage's public HTTP documentation.
#include "okay/Backend/Database.hpp"
#include "okay/Backend/Storage.hpp"
#include "okay/Core/Json.hpp"
#include "okay/Core/StringUtil.hpp"                 // okay::str::Trim, SplitExact
#include "okay/Platform/Account/AccountDetail.hpp"   // detail::Sha256Hex, WriteFileAtomic, RandomHex
#include "okay/Scene/SceneMerge.hpp"                  // SceneMergeHook (only when called: then link the engine)
#include "OfficialGame.hpp"                           // okayofficial::FileSha256, SafeRelPath, ResolveInside (shared/)
#include "MemberModeration.hpp"                       // okay::modmember::LooksLikeUuid (shared/)

#include <algorithm>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace okay::projectsync {

namespace fs = std::filesystem;

/// One local file: its content hash, size and modification time (the time only decides whether to hash again).
struct FileState {
    std::string sha256;
    std::uint64_t size = 0;
    long long mtime = 0;
};
using Manifest = std::map<std::string, FileState>;   ///< project-relative path ("Assets/Scenes/Main.okayscene") -> state

/// One row of cloud_project_files.
struct RemoteFile {
    std::string sha256;
    std::uint64_t size = 0;
    bool deleted = false;
    long long revision = 0;
    std::string device;
};

/// A project on the server.
struct CloudProject {
    std::string id, name;
    long long revision = 0;
    long long updated = 0;   ///< unix seconds
};

/// (base, ours, theirs) -> merged; false when the merge is not clean (then both copies are kept).
using MergeFn = std::function<bool(const std::string&, const std::string&, const std::string&, std::string&)>;

/// The engine's scene merge (okay::SceneMerge), accepted only when it is clean. Calling this needs the engine linked.
inline MergeFn SceneMergeHook() {
    return [](const std::string& base, const std::string& ours, const std::string& theirs, std::string& merged) {
        const okay::SceneMerge::Result r = okay::SceneMerge::Merge(base, ours, theirs);
        if (!r.Clean()) return false;
        merged = r.text;
        return true;
    };
}

struct Options {
    std::string deviceName = "device";                   ///< in conflict copy names; cleaned to letters, digits, - and _
    std::uint64_t maxFileBytes = 50ull * 1024 * 1024;    ///< the server's limit; bigger files are skipped (and reported)
    std::uint64_t maxBaseCopyBytes = 4ull * 1024 * 1024; ///< scenes up to this size keep their agreed version for merging
    std::vector<std::string> ignoreTop = {".okaysync", ".git", "Temp", "Library", "Builds"};   ///< top-level folders left out
    std::vector<std::string> mergeExtensions = {".okayscene", ".okayprefab"};
    MergeFn merge;                                       ///< empty: no merging, a clash always keeps both copies
    /// Phones: program files (IsNativeCode) on the server are not downloaded (reported in Report::skipped).
    bool skipNativeDownloads = false;
    /// Called after each file that went up or came down: (done, total, path). Empty = no progress. From the syncing thread.
    std::function<void(int, int, const std::string&)> progress;
};

/// What one Sync did, in counts and paths.
struct Report {
    bool ok = false;
    bool offline = false;      ///< no answer from the server: nothing was lost, the changes wait in pending.txt
    long long revision = 0;    ///< the project's revision afterwards
    int uploaded = 0, downloaded = 0, deletedRemote = 0, movedToTrash = 0, merged = 0;
    std::vector<std::string> conflicts;   ///< the conflict copies made ("name.conflict-<device>.ext")
    std::vector<std::string> skipped;     ///< left out: too big or a path the server cannot store
    std::string error;
};

/// This device's name in conflict copy names ("pc-3fa2", "phone-3fa2"): made once and kept in the account's data folder
/// (cloud_device.txt), so two devices of one person never name their copies alike. The app and the launcher share it.
inline std::string CloudDeviceName(const fs::path& dataDir) {
    const fs::path file = dataDir / "cloud_device.txt";
    std::string word;
    {
        std::ifstream in(file, std::ios::binary);
        std::getline(in, word);
    }
    word = okay::str::Trim(word);
    if (!word.empty()) return word;
#if defined(OKAY_IOS) || defined(__ANDROID__)
    word = "phone-";
#else
    word = "pc-";
#endif
    word += okay::account::detail::RandomHex(2);
    okay::account::detail::WriteFileAtomic(file, word + "\n");
    return word;
}

/// A Report in plain words for the person (the app's cloud page and the launcher's project menu show the same sentence).
inline std::string ReportWords(const Report& r) {
    if (!r.ok) return r.error;
    auto n = [](int k, const char* one, const char* many) { return std::to_string(k) + " " + (k == 1 ? one : many); };
    std::string w;
    if (r.uploaded) w += n(r.uploaded, "file", "files") + " backed up";
    if (r.downloaded) w += (w.empty() ? "" : ", ") + n(r.downloaded, "file", "files") + " brought down";
    if (r.deletedRemote) w += (w.empty() ? "" : ", ") + n(r.deletedRemote, "removal", "removals") + " sent";
    if (r.movedToTrash) w += (w.empty() ? "" : ", ") + n(r.movedToTrash, "file", "files") + " moved to the trash";
    if (r.merged) w += (w.empty() ? "" : ", ") + n(r.merged, "scene", "scenes") + " merged";
    w = w.empty() ? std::string("Up to date.") : "Synced: " + w + ".";
    if (!r.conflicts.empty())
        w += " " + n((int)r.conflicts.size(), "file was", "files were") +
             " changed on two devices: both copies are kept, choose which to keep.";
    if (!r.skipped.empty()) w += " " + n((int)r.skipped.size(), "file was", "files were") + " left out (too big or a name the server can't store).";
    return w;
}

/// What to do with one path.
enum class Action { Upload, DeleteRemote, Download, TrashLocal, Clash };
struct Step {
    std::string path;
    Action action = Action::Upload;
    std::string localSha, baseSha, remoteSha;
    std::uint64_t localSize = 0, remoteSize = 0;
};

/// The three-way decision for every path (pure). `base` is path -> the agreed hash; `remote` holds every row (deleted ones
/// read as absent). Paths that agree on both sides need no step.
inline std::vector<Step> Plan(const Manifest& local, const std::map<std::string, std::string>& base,
                              const std::map<std::string, RemoteFile>& remote) {
    std::set<std::string> paths;
    for (const auto& kv : local) paths.insert(kv.first);
    for (const auto& kv : base) paths.insert(kv.first);
    for (const auto& kv : remote) if (!kv.second.deleted) paths.insert(kv.first);
    std::vector<Step> out;
    for (const std::string& p : paths) {
        Step s;
        s.path = p;
        if (auto it = local.find(p); it != local.end()) { s.localSha = it->second.sha256; s.localSize = it->second.size; }
        if (auto it = base.find(p); it != base.end()) s.baseSha = it->second;
        if (auto it = remote.find(p); it != remote.end() && !it->second.deleted) { s.remoteSha = it->second.sha256; s.remoteSize = it->second.size; }
        if (s.localSha == s.remoteSha) continue;   // the same on both sides
        const bool localChanged = s.localSha != s.baseSha, remoteChanged = s.remoteSha != s.baseSha;
        if (localChanged && !remoteChanged) s.action = s.localSha.empty() ? Action::DeleteRemote : Action::Upload;
        else if (!localChanged && remoteChanged) s.action = s.remoteSha.empty() ? Action::TrashLocal : Action::Download;
        else if (s.localSha.empty()) s.action = Action::Download;    // deleted here, edited there: keep the edit
        else if (s.remoteSha.empty()) s.action = Action::Upload;     // edited here, deleted there: keep the edit
        else s.action = Action::Clash;
        out.push_back(s);
    }
    return out;
}

/// "Assets/Main.okayscene" + "phone" -> "Assets/Main.conflict-phone.okayscene" (pure). The device name is cleaned to letters,
/// digits, "-" and "_" (at most 32; "device" when nothing is left). A file without an ending gets the mark at its end.
inline std::string ConflictName(const std::string& path, const std::string& device) {
    std::string dev;
    for (char c : device) {
        if (dev.size() >= 32) break;
        const unsigned char u = (unsigned char)c;
        if ((u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z') || (u >= '0' && u <= '9') || c == '-' || c == '_') dev += c;
        else if (c == ' ' && !dev.empty() && dev.back() != '-') dev += '-';
    }
    while (!dev.empty() && dev.back() == '-') dev.pop_back();
    if (dev.empty()) dev = "device";
    const std::size_t slash = path.rfind('/');
    const std::size_t dot = path.rfind('.');
    const bool hasExt = dot != std::string::npos && (slash == std::string::npos || dot > slash + 1);
    if (!hasExt) return path + ".conflict-" + dev;
    return path.substr(0, dot) + ".conflict-" + dev + path.substr(dot);
}

/// The file a conflict copy was made from: "Assets/Main.conflict-phone.okayscene" -> "Assets/Main.okayscene" (pure; the inverse
/// of ConflictName). "" when `copy` is not a conflict copy.
inline std::string OriginalOfConflict(const std::string& copy) {
    const std::size_t slash = copy.rfind('/');
    const std::size_t name = slash == std::string::npos ? 0 : slash + 1;
    const std::size_t mark = copy.find(".conflict-", name);
    if (mark == std::string::npos || mark == name) return {};
    const std::size_t devEnd = copy.find('.', mark + 10);   // the device word has no dot: the next dot starts the ending
    if (mark + 10 == (devEnd == std::string::npos ? copy.size() : devEnd)) return {};   // no device word
    return copy.substr(0, mark) + (devEnd == std::string::npos ? std::string() : copy.substr(devEnd));
}

/// A program file: something a device could run as native code, never something a game made with OkaySpace needs (its
/// scripts run on the engine's own interpreters). By name (.dll .so .dylib .exe .bat .cmd .sh .app .ipa .apk .jar .dex .msi
/// .com .scr .ps1 .bundle .framework .o .a .lib) or, when `head` (the file's first bytes) is given, by its start: Windows PE
/// ("MZ" and at least 64 bytes), ELF (7F 'E' 'L' 'F'), Mach-O (FEEDFACE / FEEDFACF either way round, CAFEBABE: a universal
/// binary or a Java class), Android DEX ("dex\n"). Shared games never carry these, and phones never download them (App
/// Store 2.5.2 / 4.7: a downloaded game is data and our own interpreted scripts). Pure; written from the file formats'
/// published headers (PE/COFF, ELF, Mach-O, DEX).
inline bool IsNativeCode(const std::string& path, const std::string& head = {}) {
    const std::size_t slash = path.find_last_of("/\\");
    std::string name = path.substr(slash == std::string::npos ? 0 : slash + 1);
    for (char& c : name) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    static const char* const kEndings[] = {".dll", ".so", ".dylib", ".exe", ".bat", ".cmd", ".sh", ".app", ".ipa", ".apk", ".jar", ".dex",
                                           ".msi", ".com", ".scr", ".ps1", ".bundle", ".framework", ".o", ".a", ".lib"};
    for (const char* e : kEndings) {
        const std::size_t n = std::char_traits<char>::length(e);
        if (name.size() > n && name.compare(name.size() - n, n, e) == 0) return true;
    }
    if (name.find(".so.") != std::string::npos) return true;   // libfoo.so.1
    // a folder inside an app bundle ("Game.app/...")
    for (const char* b : {".app/", ".framework/", ".bundle/"}) {
        std::string low = path;
        for (char& c : low) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        if (low.find(b) != std::string::npos) return true;
    }
    auto starts = [&](const char* m, std::size_t n) { return head.size() >= n && head.compare(0, n, m, n) == 0; };
    if (starts("MZ", 2) && head.size() >= 64) return true;
    if (starts("\x7F" "ELF", 4) || starts("dex\n", 4)) return true;
    if (starts("\xFE\xED\xFA\xCE", 4) || starts("\xFE\xED\xFA\xCF", 4) || starts("\xCE\xFA\xED\xFE", 4) || starts("\xCF\xFA\xED\xFE", 4) ||
        starts("\xCA\xFE\xBA\xBE", 4))
        return true;
    return false;
}
/// The first bytes of a file (for IsNativeCode); "" when it cannot be read.
inline std::string FileHead(const fs::path& p, std::size_t n = 64) {
    std::ifstream f(p, std::ios::binary);
    std::string out(n, '\0');
    f.read(&out[0], (std::streamsize)n);
    out.resize((std::size_t)std::max<std::streamsize>(0, f.gcount()));
    return out;
}

/// Read a stored content of the private "projects" bucket and check it is the content `sha256` names. Shared by the sync and
/// test sessions (okay/Platform/TestSessions.hpp). `reached` (optional) is false when the server did not answer.
inline bool FetchVerified(okay::backend::Storage& storage, const std::string& objectPath, const std::string& sha256,
                          std::string& bytes, std::string* err, bool* reached = nullptr) {
    const okay::backend::Response r = storage.Read("projects", objectPath);
    if (reached) *reached = r.reached;
    if (!r.ok) { if (err) *err = r.reached ? "the server refused the file (HTTP " + std::to_string(r.status) + ")" : "no answer from the server"; return false; }
    if (okay::account::detail::Sha256Hex(r.body) != sha256) { if (err) *err = "the downloaded file did not match its checksum"; return false; }
    bytes = r.body;
    return true;
}

/// Write `bytes` as `rel` inside `root` (atomically: a temporary file renamed over), refusing any path that would leave the
/// folder (okayofficial::SafeRelPath / ResolveInside).
inline bool WriteInside(const fs::path& root, const std::string& rel, const std::string& bytes) {
    if (!okayofficial::SafeRelPath(rel)) return false;
    std::error_code ec;
    fs::create_directories(root, ec);
    const fs::path target = okayofficial::ResolveInside(root, rel);
    if (target.empty()) return false;
    return okay::account::detail::WriteFileAtomic(target, bytes);
}

/// The projects of the signed-in player, most recently changed first (cloud_projects). `reached` as in Notifications::Fetch.
inline std::vector<CloudProject> ListProjects(okay::backend::Database& db, bool* reached = nullptr) {
    std::vector<CloudProject> out;
    const auto r = db.From("cloud_projects").Select("id,name,revision,updated_at").Order("updated_at", true).Get();
    if (reached) *reached = r.ok;
    okay::json::Value v;
    if (!r.ok || !okay::json::Parse(r.body, v) || !v.IsArray()) return out;
    for (const auto& row : v.array) {
        CloudProject p;
        const okay::json::Value* id = row.Get("id");
        const okay::json::Value* name = row.Get("name");
        const okay::json::Value* rev = row.Get("revision");
        const okay::json::Value* up = row.Get("updated_at");
        if (!id || !id->IsString()) continue;
        p.id = id->string;
        if (name && name->IsString()) p.name = name->string;
        std::uint64_t n = 0;
        if (rev && rev->AsIndex(n)) p.revision = (long long)n;
        if (up && up->IsString()) p.updated = okay::account::detail::ParseIsoUtc(up->string);
        out.push_back(p);
    }
    return out;
}

/// The bytes the signed-in player's cloud projects hold (every live file of each project's latest revision; a content shared
/// by two files counts twice, as the project limits count it). False when the server did not answer.
inline bool UsedBytes(okay::backend::Database& db, long long& bytes) {
    bytes = 0;
    for (long long offset = 0;; offset += 1000) {
        const auto r = db.From("cloud_project_files").Select("size").Eq("deleted", "false").Order("project_id").Order("path")
                           .Range(offset, offset + 999).Get();
        okay::json::Value v;
        if (!r.ok || !okay::json::Parse(r.body, v) || !v.IsArray()) return false;
        for (const auto& row : v.array) {
            std::uint64_t n = 0;
            if (const auto* s = row.Get("size"); s && s->AsIndex(n)) bytes += (long long)n;
        }
        if (v.array.size() < 1000) return true;
    }
}

/// The server's limits (docs/sql/project_sync.sql): one file, one project, projects per player.
constexpr long long kMaxFileBytes = 50ll * 1024 * 1024, kMaxProjectBytes = 2048ll * 1024 * 1024;
constexpr int kMaxProjects = 50;

class ProjectSync {
public:
    /// `root`: the project folder. `userId`: the signed-in account's id (AccountService::UserId), the first folder of every
    /// stored content. `db` and `storage` must outlive this object.
    ProjectSync(fs::path root, okay::backend::Database& db, okay::backend::Storage& storage, std::string userId, Options options = {})
        : root_(std::move(root)), db_(db), st_(storage), uid_(std::move(userId)), opt_(std::move(options)) {}

    fs::path StateDir() const { return root_ / ".okaysync"; }

    /// The project this folder is linked to ("" when none).
    std::string LinkedProject() const {
        std::ifstream f(StateDir() / "link.txt", std::ios::binary);
        std::string line;
        while (std::getline(f, line)) if (line.rfind("project ", 0) == 0) return okay::str::Trim(line.substr(8));
        return {};
    }
    /// Link this folder to a project on the server. A different project than before starts from an empty agreed list
    /// (so nothing is deleted on either side: files that differ become conflict copies).
    bool Link(const std::string& projectId) {
        if (!okay::modmember::LooksLikeUuid(projectId)) return false;
        if (LinkedProject() != projectId) {
            std::error_code ec;
            fs::remove(StateDir() / "base.txt", ec);
            fs::remove(StateDir() / "pending.txt", ec);
        }
        return okay::account::detail::WriteFileAtomic(StateDir() / "link.txt", "project " + projectId + "\n");
    }
    /// Make a new project on the server named `name` and link this folder to it. Returns its id, or "" with *err.
    std::string CreateProject(const std::string& name, std::string* err = nullptr) {
        const auto r = db_.From("cloud_projects").Select("id").Returning(okay::backend::Return::Representation)
                           .Insert("{\"name\":" + okay::json::Quoted(name) + "}");
        okay::json::Value v;
        if (!r.ok || !okay::json::Parse(r.body, v) || !v.IsArray() || v.array.empty() || !v.array[0].Get("id") ||
            !v.array[0].Get("id")->IsString()) {
            if (err) *err = !r.reached ? "Couldn't reach the server." : r.body.find("too_many_projects") != std::string::npos
                ? "You have 50 cloud projects already." : "The server refused the new project.";
            return {};
        }
        const std::string id = v.array[0].Get("id")->string;
        if (!Link(id)) { if (err) *err = "Couldn't save the link in the project folder."; return {}; }
        return id;
    }

    /// The folder's files now (hashes reused when size and time did not change). `skipped` (optional) gets paths that are too
    /// big or that the server cannot store.
    Manifest Scan(std::vector<std::string>* skipped = nullptr) {
        Manifest m;
        const std::map<std::string, FileState> cache = LoadHashCache();
        std::error_code ec;
        if (!fs::is_directory(root_, ec)) return m;
        fs::recursive_directory_iterator it(root_, fs::directory_options::skip_permission_denied, ec), end;
        for (; !ec && it != end; it.increment(ec)) {
            const fs::path& p = it->path();
            const std::string rel = fs::relative(p, root_, ec).generic_u8string();
            if (ec) { ec.clear(); continue; }
            if (it.depth() == 0 && it->is_directory(ec)) {
                bool skip = false;
                for (const std::string& top : opt_.ignoreTop) skip = skip || rel == top;
                if (skip) { it.disable_recursion_pending(); continue; }
            }
            if (it->is_symlink(ec) || !it->is_regular_file(ec)) continue;
            if (rel.find(".okaysync-tmp") != std::string::npos || !okayofficial::SafeRelPath(rel)) {
                if (skipped) skipped->push_back(rel);
                continue;
            }
            FileState s;
            s.size = (std::uint64_t)it->file_size(ec);
            if (ec) { ec.clear(); continue; }
            if (s.size > opt_.maxFileBytes) { if (skipped) skipped->push_back(rel); continue; }
            s.mtime = (long long)fs::last_write_time(p, ec).time_since_epoch().count();
            auto c = cache.find(rel);
            if (c != cache.end() && c->second.size == s.size && c->second.mtime == s.mtime && !c->second.sha256.empty()) s.sha256 = c->second.sha256;
            else s.sha256 = okayofficial::FileSha256(p);
            if (s.sha256.empty()) continue;   // could not be read now; next time
            m[rel] = s;
        }
        SaveHashCache(m);
        return m;
    }

    /// The paths changed here since the last sync (new, edited or deleted), without asking the server.
    std::vector<std::string> PendingChanges() {
        const Manifest local = Scan();
        long long rev = 0;
        const std::map<std::string, std::string> base = LoadBase(rev);
        std::vector<std::string> out;
        for (const auto& kv : local) { auto b = base.find(kv.first); if (b == base.end() || b->second != kv.second.sha256) out.push_back(kv.first); }
        for (const auto& kv : base) if (!local.count(kv.first)) out.push_back(kv.first);
        return out;
    }

    /// Sync, first making this folder a cloud project called `name` when it is not linked to one yet (the "Back up" action).
    Report LinkAndSync(const std::string& name) {
        if (LinkedProject().empty()) {
            Report rep;
            if (CreateProject(name.empty() ? std::string("Project") : name, &rep.error).empty()) {
                if (rep.error.empty()) rep.error = "Could not make the cloud project.";
                return rep;
            }
        }
        return Sync();
    }

    /// Bring this folder and the server to the same files. Safe to call any time; offline it only records what waits.
    Report Sync() {
        Report rep;
        const std::string pid = LinkedProject();
        if (pid.empty()) { rep.error = "This folder is not linked to a cloud project."; return rep; }
        if (uid_.empty()) { rep.error = "Sign in to sync."; return rep; }
        for (int attempt = 0; attempt < 4; ++attempt) {
            Report r = SyncOnce(pid);
            if (r.error != "stale") return r;
        }
        rep.error = "Another device kept syncing at the same moment; try again.";
        return rep;
    }

    /// The revision the last sync agreed on (0 = never synced), read from .okaysync/base.txt without asking the server.
    long long SyncedRevision() const {
        long long rev = 0;
        LoadBase(rev);
        return rev;
    }
    /// Changes wait in the offline queue (.okaysync/pending.txt): a sync was cut off or the device was offline.
    bool HasQueue() const {
        std::error_code ec;
        return fs::exists(StateDir() / "pending.txt", ec);
    }
    /// The conflict copies in the folder now ("name.conflict-<device>.ext"), sorted.
    std::vector<std::string> ConflictCopies() {
        std::vector<std::string> out;
        for (const auto& kv : Scan()) if (!OriginalOfConflict(kv.first).empty()) out.push_back(kv.first);
        return out;
    }
    /// The program files (IsNativeCode, by name and first bytes) in the folder now: a project that has any cannot be shared.
    std::vector<std::string> NativeFiles() {
        std::vector<std::string> out;
        for (const auto& kv : Scan()) if (IsNativeCode(kv.first, FileHead(root_ / fs::u8path(kv.first)))) out.push_back(kv.first);
        return out;
    }
    /// Settle one conflict copy. `keep` 0: the version under the real name stays and the copy goes; 1: the copy (this device's
    /// version) takes the real name and the other version goes; 2: both stay, the copy renamed to "name-<device>.ext" (a plain
    /// file, no longer a conflict). Nothing is deleted: what goes is moved to .okaysync/trash/<time>/. The next sync sends the
    /// result. False with *err when the copy is not there or a file could not be moved.
    bool ResolveConflict(const std::string& copy, int keep, std::string* err = nullptr) {
        const std::string original = OriginalOfConflict(copy);
        std::error_code ec;
        if (original.empty() || !okayofficial::SafeRelPath(copy) || !fs::is_regular_file(root_ / fs::u8path(copy), ec)) {
            if (err) *err = "That conflict copy is not in the project.";
            return false;
        }
        const std::string stamp = std::to_string((long long)std::time(nullptr));
        auto fail = [&](const char* why) { if (err) *err = why; return false; };
        if (keep == 0) return MoveToTrash(copy, stamp) || fail("Couldn't move the copy aside.");
        if (keep == 1) {
            if (fs::exists(root_ / fs::u8path(original), ec) && !MoveToTrash(original, stamp)) return fail("Couldn't move the other version aside.");
            fs::rename(root_ / fs::u8path(copy), root_ / fs::u8path(original), ec);
            return !ec || fail("Couldn't rename the copy.");
        }
        if (keep == 2) {
            // "Main.conflict-phone.okayscene" -> "Main-phone.okayscene" (then -2, -3... when taken)
            const std::size_t mark = copy.rfind(".conflict-");
            const std::size_t devEnd = copy.find('.', mark + 10);
            const std::string stem = copy.substr(0, mark) + "-" + copy.substr(mark + 10, (devEnd == std::string::npos ? copy.size() : devEnd) - mark - 10);
            const std::string ext = devEnd == std::string::npos ? std::string() : copy.substr(devEnd);
            std::string name = stem + ext;
            for (int n = 2; fs::exists(root_ / fs::u8path(name), ec); ++n) name = stem + "-" + std::to_string(n) + ext;
            fs::rename(root_ / fs::u8path(copy), root_ / fs::u8path(name), ec);
            return !ec || fail("Couldn't rename the copy.");
        }
        return fail("Choose which version to keep.");
    }

    /// The object name a content is stored under (pure).
    static std::string ObjectPath(const std::string& userId, const std::string& projectId, const std::string& sha256) {
        return userId + "/" + projectId + "/" + sha256;
    }

private:
    fs::path root_;
    okay::backend::Database& db_;
    okay::backend::Storage& st_;
    std::string uid_;
    Options opt_;

    // ---- the files in .okaysync/ ----------------------------------------------------------------------------------------
    // base.txt     "revision N", then "f <sha> <size> <path>" (tab separated): the list both sides last agreed on
    // hashes.txt   "h <mtime> <size> <sha> <path>": hashes by size and time, so unchanged files are not read again
    // pending.txt  "q <sha> <size> <path>" changes waiting for the server; "u <sha>" contents already uploaded
    // base/<sha>   the agreed version of a scene (for merging); trash/<time>/<path> files the server removed
    std::map<std::string, std::string> LoadBase(long long& revision) const {
        std::map<std::string, std::string> out;
        revision = 0;
        std::ifstream f(StateDir() / "base.txt", std::ios::binary);
        std::string line;
        while (std::getline(f, line)) {
            line = okay::str::Trim(line);
            if (line.rfind("revision ", 0) == 0) { revision = std::atoll(line.c_str() + 9); continue; }
            const auto c = okay::str::SplitExact(line, '\t');
            if (c.size() == 4 && c[0] == "f") out[c[3]] = c[1];
        }
        return out;
    }
    bool SaveBase(long long revision, const std::map<std::string, std::pair<std::string, std::uint64_t>>& files) {
        std::ostringstream o;
        o << "revision " << revision << "\n";
        for (const auto& kv : files) o << "f\t" << kv.second.first << '\t' << kv.second.second << '\t' << kv.first << '\n';
        return okay::account::detail::WriteFileAtomic(StateDir() / "base.txt", o.str());
    }
    std::map<std::string, FileState> LoadHashCache() const {
        std::map<std::string, FileState> out;
        std::ifstream f(StateDir() / "hashes.txt", std::ios::binary);
        std::string line;
        while (std::getline(f, line)) {
            const auto c = okay::str::SplitExact(okay::str::Trim(line), '\t');
            if (c.size() != 5 || c[0] != "h") continue;
            FileState s;
            s.mtime = std::atoll(c[1].c_str());
            s.size = std::strtoull(c[2].c_str(), nullptr, 10);
            s.sha256 = c[3];
            out[c[4]] = s;
        }
        return out;
    }
    void SaveHashCache(const Manifest& m) {
        std::ostringstream o;
        for (const auto& kv : m) o << "h\t" << kv.second.mtime << '\t' << kv.second.size << '\t' << kv.second.sha256 << '\t' << kv.first << '\n';
        okay::account::detail::WriteFileAtomic(StateDir() / "hashes.txt", o.str());
    }
    std::set<std::string> LoadUploaded() const {
        std::set<std::string> out;
        std::ifstream f(StateDir() / "pending.txt", std::ios::binary);
        std::string line;
        while (std::getline(f, line)) { const auto c = okay::str::SplitExact(okay::str::Trim(line), '\t'); if (c.size() == 2 && c[0] == "u") out.insert(c[1]); }
        return out;
    }
    /// Rewrite pending.txt: the waiting changes and the contents already uploaded.
    void SavePending(const std::vector<Step>& waiting, const std::set<std::string>& uploaded) {
        std::ostringstream o;
        for (const Step& s : waiting)
            if (s.action == Action::Upload || s.action == Action::DeleteRemote || s.action == Action::Clash)
                o << "q\t" << (s.localSha.empty() ? "-" : s.localSha) << '\t' << s.localSize << '\t' << s.path << '\n';
        for (const std::string& u : uploaded) o << "u\t" << u << '\n';
        okay::account::detail::WriteFileAtomic(StateDir() / "pending.txt", o.str());
    }
    void ClearPending() { std::error_code ec; fs::remove(StateDir() / "pending.txt", ec); }

    bool IsMergeable(const std::string& path) const {
        for (const std::string& e : opt_.mergeExtensions)
            if (path.size() > e.size() && path.compare(path.size() - e.size(), e.size(), e) == 0) return true;
        return false;
    }
    static bool ReadFile(const fs::path& p, std::string& out) {
        std::ifstream f(p, std::ios::binary);
        if (!f) return false;
        std::ostringstream ss;
        ss << f.rdbuf();
        out = ss.str();
        return static_cast<bool>(f) || f.eof();
    }
    /// The file still has the content the plan saw (not edited while we synced).
    bool Unchanged(const std::string& rel, const std::string& sha) const {
        const fs::path p = root_ / fs::u8path(rel);
        std::error_code ec;
        if (sha.empty()) return !fs::exists(p, ec);
        return okayofficial::FileSha256(p) == sha;
    }
    /// Move a local file into .okaysync/trash/<stamp>/ (never deleted).
    bool MoveToTrash(const std::string& rel, const std::string& stamp) {
        std::error_code ec;
        const fs::path from = root_ / fs::u8path(rel);
        const fs::path to = StateDir() / "trash" / stamp / fs::u8path(rel);
        fs::create_directories(to.parent_path(), ec);
        fs::rename(from, to, ec);
        return !ec;
    }

    /// The server's project revision and file list. Returns false with `reached` false when offline.
    bool FetchRemote(const std::string& pid, long long& revision, std::map<std::string, RemoteFile>& files, bool& reached, std::string& err) {
        for (int round = 0; round < 3; ++round) {
            const auto pr = db_.From("cloud_projects").Select("revision").Eq("id", pid).Get();
            reached = pr.reached;
            if (!pr.ok) { err = pr.reached ? "The server refused the project (HTTP " + std::to_string(pr.status) + ")." : "offline"; return false; }
            okay::json::Value pv;
            std::uint64_t rev = 0;
            if (!okay::json::Parse(pr.body, pv) || !pv.IsArray() || pv.array.empty() || !pv.array[0].Get("revision") ||
                !pv.array[0].Get("revision")->AsIndex(rev)) { err = "The cloud project was not found (deleted, or another account's)."; return false; }
            revision = (long long)rev;
            files.clear();
            bool newer = false;
            for (long long offset = 0;; offset += 1000) {
                const auto fr = db_.From("cloud_project_files").Select("path,sha256,size,deleted,revision,device").Eq("project_id", pid)
                                    .Order("path").Range(offset, offset + 999).Get();
                reached = fr.reached;
                okay::json::Value fv;
                if (!fr.ok || !okay::json::Parse(fr.body, fv) || !fv.IsArray()) {
                    err = fr.reached ? "The server refused the file list." : "offline";
                    return false;
                }
                for (const auto& row : fv.array) {
                    const okay::json::Value* path = row.Get("path");
                    if (!path || !path->IsString()) continue;
                    RemoteFile f;
                    std::uint64_t n = 0;
                    if (const auto* s = row.Get("sha256"); s && s->IsString()) f.sha256 = s->string;
                    if (const auto* s = row.Get("size"); s && s->AsIndex(n)) f.size = n;
                    if (const auto* s = row.Get("deleted"); s && s->IsBool()) f.deleted = s->boolean;
                    if (const auto* s = row.Get("revision"); s && s->AsIndex(n)) f.revision = (long long)n;
                    if (const auto* s = row.Get("device"); s && s->IsString()) f.device = s->string;
                    if (f.revision > revision) newer = true;
                    files[path->string] = f;
                }
                if (fv.array.size() < 1000) break;
            }
            if (!newer) return true;   // a commit landed between the two reads: read again
        }
        err = "stale";
        return false;
    }

    Report SyncOnce(const std::string& pid) {
        Report rep;
        const Manifest local = Scan(&rep.skipped);
        long long baseRev = 0;
        const std::map<std::string, std::string> base = LoadBase(baseRev);
        (void)baseRev;   // the server's revision decides; ours is kept for the record
        std::set<std::string> uploaded = LoadUploaded();

        long long remoteRev = 0;
        std::map<std::string, RemoteFile> remote;
        bool reached = true;
        std::string err;
        if (!FetchRemote(pid, remoteRev, remote, reached, err)) {
            if (err == "stale") { rep.error = "stale"; return rep; }
            if (!reached) {   // offline: keep the local changes as the queue
                rep.offline = true;
                rep.error = "Offline: your changes are kept and will sync when you're back online.";
                SavePending(Plan(local, base, AsRemote(base)), uploaded);
                return rep;
            }
            rep.error = err;
            return rep;
        }

        std::vector<Step> plan = Plan(local, base, remote);
        SavePending(plan, uploaded);
        int moved = 0, toMove = 0;   // progress: files that go up or come down
        for (const Step& s : plan) toMove += s.action == Action::Upload ? (remote.count(s.path) && remote.at(s.path).sha256 == s.localSha ? 0 : 1)
                                           : s.action == Action::Download ? 1 : s.action == Action::Clash ? 2 : 0;
        auto tick = [&](const std::string& path) { if (opt_.progress) opt_.progress(++moved, std::max(moved, toMove), path); };
        // The agreed list after this sync: path -> (sha, size). Starts from what already agrees.
        std::map<std::string, std::pair<std::string, std::uint64_t>> agreed;
        for (const auto& kv : local) {
            auto r = remote.find(kv.first);
            if (r != remote.end() && !r->second.deleted && r->second.sha256 == kv.second.sha256) agreed[kv.first] = {kv.second.sha256, kv.second.size};
        }
        std::set<std::string> remoteShas;
        for (const auto& kv : remote) if (!kv.second.deleted) remoteShas.insert(kv.second.sha256);
        std::set<std::string> takenNames;
        for (const auto& kv : local) takenNames.insert(kv.first);
        for (const auto& kv : remote) takenNames.insert(kv.first);

        struct Change { std::string path, sha; std::uint64_t size = 0; bool deleted = false; fs::path file; bool dropped = false; };
        std::vector<Change> changes;
        const std::string stamp = std::to_string((long long)std::time(nullptr));
        auto keepBase = [&](const std::string& path) {   // a step that could not run: keep what was agreed before
            auto b = base.find(path);
            if (b == base.end()) return;
            auto l = local.find(path);
            const std::uint64_t size = l != local.end() && l->second.sha256 == b->second ? l->second.size : 0;
            agreed[path] = {b->second, size};
        };

        for (const Step& s : plan) {
            switch (s.action) {
            case Action::Upload:
                changes.push_back({s.path, s.localSha, s.localSize, false, root_ / fs::u8path(s.path)});
                break;
            case Action::DeleteRemote:
                changes.push_back({s.path, {}, 0, true, {}});
                break;
            case Action::Download: {
                std::string bytes, why;
                bool got = false;
                if (opt_.skipNativeDownloads && IsNativeCode(s.path)) { rep.skipped.push_back(s.path + " (a program file: not on phones)"); keepBase(s.path); break; }
                if (!Unchanged(s.path, s.localSha)) { keepBase(s.path); break; }   // edited meanwhile: next sync decides
                if (!FetchVerified(st_, ObjectPath(uid_, pid, s.remoteSha), s.remoteSha, bytes, &why, &got)) {
                    if (!got) return Offline(rep, plan, uploaded);
                    rep.skipped.push_back(s.path + " (" + why + ")");
                    keepBase(s.path);
                    break;
                }
                if (opt_.skipNativeDownloads && IsNativeCode(s.path, bytes.substr(0, 64))) {
                    rep.skipped.push_back(s.path + " (a program file: not on phones)");
                    keepBase(s.path);
                    break;
                }
                if (!WriteInside(root_, s.path, bytes)) { rep.skipped.push_back(s.path + " (could not write)"); keepBase(s.path); break; }
                ++rep.downloaded;
                agreed[s.path] = {s.remoteSha, s.remoteSize};
                tick(s.path);
                break;
            }
            case Action::TrashLocal:
                if (!Unchanged(s.path, s.localSha) || !MoveToTrash(s.path, stamp)) { keepBase(s.path); break; }
                ++rep.movedToTrash;
                break;
            case Action::Clash: {
                std::string theirs, why;
                bool got = false;
                if (opt_.skipNativeDownloads && IsNativeCode(s.path)) { rep.skipped.push_back(s.path + " (a program file: not on phones)"); keepBase(s.path); break; }
                if (!FetchVerified(st_, ObjectPath(uid_, pid, s.remoteSha), s.remoteSha, theirs, &why, &got)) {
                    if (!got) return Offline(rep, plan, uploaded);
                    rep.skipped.push_back(s.path + " (" + why + ")");
                    keepBase(s.path);
                    break;
                }
                if (!Unchanged(s.path, s.localSha)) { keepBase(s.path); break; }
                std::string ours;
                if (!ReadFile(root_ / fs::u8path(s.path), ours)) { keepBase(s.path); break; }
                // A scene with its agreed version kept (or created on both sides): try the engine's merge first.
                std::string baseText;
                const bool haveBase = s.baseSha.empty() || ReadFile(StateDir() / "base" / s.baseSha, baseText);
                std::string merged;
                if (opt_.merge && IsMergeable(s.path) && haveBase && opt_.merge(baseText, ours, theirs, merged)) {
                    if (!WriteInside(root_, s.path, merged)) { keepBase(s.path); break; }
                    const std::string msha = okay::account::detail::Sha256Hex(merged);
                    if (msha == s.remoteSha) agreed[s.path] = {msha, (std::uint64_t)merged.size()};
                    else changes.push_back({s.path, msha, (std::uint64_t)merged.size(), false, root_ / fs::u8path(s.path)});
                    ++rep.merged;
                    break;
                }
                // Keep both: this device's version under a conflict name, the server's under the real one.
                std::string cname = ConflictName(s.path, opt_.deviceName);
                for (int n = 2; takenNames.count(cname); ++n) cname = ConflictName(s.path, opt_.deviceName + "-" + std::to_string(n));
                takenNames.insert(cname);
                if (!WriteInside(root_, cname, ours)) { keepBase(s.path); break; }
                if (!WriteInside(root_, s.path, theirs)) { keepBase(s.path); break; }
                rep.conflicts.push_back(cname);
                agreed[s.path] = {s.remoteSha, s.remoteSize};
                changes.push_back({cname, s.localSha, s.localSize, false, root_ / fs::u8path(cname)});
                ++rep.downloaded;
                tick(s.path);
                break;
            }
            }
        }

        // Upload the contents the server does not have yet (each once), remembering each one as it lands.
        // The bytes are read once and checked against their hash before they go, so a file edited while syncing can never be
        // stored under another content's name; it waits for the next sync instead.
        const fs::path sendCopy = StateDir() / "upload.okaysync-tmp";
        for (Change& c : changes) {
            if (c.deleted || remoteShas.count(c.sha) || uploaded.count(c.sha)) continue;
            std::string bytes;
            if (!ReadFile(c.file, bytes) || okay::account::detail::Sha256Hex(bytes) != c.sha ||
                !okay::account::detail::WriteFileAtomic(sendCopy, bytes)) {
                c.dropped = true;
                rep.skipped.push_back(c.path + " (changed while syncing; it goes next time)");
                keepBase(c.path);
                continue;
            }
            okay::backend::UploadOptions o;
            o.upsert = true;
            const auto r = st_.Upload("projects", ObjectPath(uid_, pid, c.sha), sendCopy.u8string(), "application/octet-stream", o);
            std::error_code rmEc;
            fs::remove(sendCopy, rmEc);
            if (!r.reached) return Offline(rep, plan, uploaded);
            if (!r.ok) {
                rep.error = r.status == 413 ? "A file is too big for the server." : "The server refused an upload (HTTP " + std::to_string(r.status) + ").";
                SavePending(plan, uploaded);
                return rep;
            }
            uploaded.insert(c.sha);
            remoteShas.insert(c.sha);
            SavePending(plan, uploaded);
            tick(c.path);
        }

        long long newRev = remoteRev;
        std::vector<Change> sending;
        for (const Change& c : changes) if (!c.dropped) sending.push_back(c);
        if (!sending.empty()) {
            std::string list;
            for (const Change& c : sending) {
                list += list.empty() ? "" : ",";
                list += "{\"path\":" + okay::json::Quoted(c.path);
                list += c.deleted ? std::string(",\"deleted\":true}") : ",\"sha256\":\"" + c.sha + "\",\"size\":" + std::to_string(c.size) + "}";
            }
            const auto r = db_.Rpc("project_commit", "{\"p_project\":" + okay::json::Quoted(pid) + ",\"p_base_revision\":" +
                                   std::to_string(remoteRev) + ",\"p_device\":" + okay::json::Quoted(DeviceWord()) + ",\"p_changes\":[" + list + "]}");
            if (!r.reached) return Offline(rep, plan, uploaded);
            if (!r.ok) {
                // Someone synced first. What was written here already equals the server's, so the next round finds it in step.
                if (r.body.find("stale_revision") != std::string::npos) { rep.error = "stale"; return rep; }
                // A content we remembered as uploaded is not on the server (removed there): forget the list and go again.
                if (r.body.find("content_missing") != std::string::npos) { ClearPending(); rep.error = "stale"; return rep; }
                rep.error = r.body.find("too_many_files") != std::string::npos ? "The project has more files than the server keeps (5000)."
                          : r.body.find("project_too_big") != std::string::npos ? "The project is bigger than the server keeps (2 GB)."
                          : "The server refused the sync (HTTP " + std::to_string(r.status) + ").";
                return rep;
            }
            okay::json::Value v;
            std::uint64_t n = 0;
            if (okay::json::Parse(r.body, v) && v.AsIndex(n)) newRev = (long long)n;
            for (const Change& c : sending) {
                if (c.deleted) { ++rep.deletedRemote; agreed.erase(c.path); }
                else { ++rep.uploaded; agreed[c.path] = {c.sha, c.size}; }
            }
        }
        if (!SaveBaseCopies(agreed) || !SaveBase(newRev, agreed)) { rep.error = "Couldn't save the sync state in the project folder."; return rep; }
        ClearPending();
        if (opt_.progress && moved < toMove) opt_.progress(toMove, toMove, "");   // contents the server already had: done
        rep.ok = true;
        rep.revision = newRev;
        return rep;
    }

    Report Offline(Report rep, const std::vector<Step>& plan, const std::set<std::string>& uploaded) {
        rep.offline = true;
        rep.error = "Offline: your changes are kept and will sync when you're back online.";
        SavePending(plan, uploaded);
        return rep;
    }
    static std::map<std::string, RemoteFile> AsRemote(const std::map<std::string, std::string>& base) {
        std::map<std::string, RemoteFile> out;
        for (const auto& kv : base) { RemoteFile f; f.sha256 = kv.second; out[kv.first] = f; }
        return out;
    }
    std::string DeviceWord() const {
        std::string d = opt_.deviceName.substr(0, 64);
        return d.empty() ? std::string("device") : d;
    }
    /// Keep the agreed version of each mergeable file (for the next merge) and drop the copies no longer needed.
    bool SaveBaseCopies(const std::map<std::string, std::pair<std::string, std::uint64_t>>& agreed) {
        if (!opt_.merge) return true;
        const fs::path dir = StateDir() / "base";
        std::error_code ec;
        fs::create_directories(dir, ec);
        std::set<std::string> keep;
        for (const auto& kv : agreed) {
            if (!IsMergeable(kv.first)) continue;
            const fs::path copy = dir / kv.second.first;
            if (fs::exists(copy, ec)) { keep.insert(kv.second.first); continue; }
            std::string bytes;
            const fs::path src = root_ / fs::u8path(kv.first);
            if (fs::file_size(src, ec) > opt_.maxBaseCopyBytes || ec) { ec.clear(); continue; }
            if (!ReadFile(src, bytes) || okay::account::detail::Sha256Hex(bytes) != kv.second.first) continue;
            if (okay::account::detail::WriteFileAtomic(copy, bytes)) keep.insert(kv.second.first);
        }
        for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
            if (!keep.count(it->path().filename().u8string())) fs::remove(it->path(), ec);
        return true;
    }
};

}  // namespace okay::projectsync
