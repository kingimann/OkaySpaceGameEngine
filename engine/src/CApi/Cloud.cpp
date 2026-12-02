// Engine C interface, the cloud part (okay/CApi/okay.h okay_cloud_* and okay_share_*): projects backed up to the account
// and kept the same on every device, and games shared to test with a private code, for another front end (the Rust app in
// rust/). Every call goes to the code that already does it: okay::projectsync::ProjectSync (the three-way sync, conflict
// copies, the offline queue, the trash; okay/Platform/ProjectSync.hpp over docs/sql/project_sync.sql) and okay::TestSessions
// (publish, join, the snapshot's download checked file by file, revoke; okay/Platform/TestSessions.hpp over
// docs/sql/test_sessions.sql). Reports and blocks are Social.cpp's calls. Nothing here is a second copy of them: this file
// carries their answers across, names the device for conflict copies and picks new folder names. Requests go through the
// account's transport (okay_account_set_http). Our own code.
#include "AccountState.hpp"

#include "okay/Platform/ProjectSync.hpp"
#include "okay/Platform/TestSessions.hpp"

#include <algorithm>
#include <cctype>
#include <ctime>
#include <fstream>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using okay::capi::CloudRow;
using okay::capi::Fail;
using okay::capi::Guard;
using okay::capi::ShareRow;

namespace {

/// This device's word in conflict copy names ("phone-3fa2"): made once and kept in the data folder (cloud_device.txt), so two
/// phones of one person never name their copies alike.
std::string DeviceWord(const okay_account* a) {
    const fs::path file = a->dir / "cloud_device.txt";
    std::ifstream in(file, std::ios::binary);
    std::string word;
    std::getline(in, word);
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

okay::projectsync::Options SyncOptions(const okay_account* a, okay_cloud_progress_fn progress, void* user) {
    okay::projectsync::Options o;
    o.deviceName = DeviceWord(a);
    o.merge = okay::projectsync::SceneMergeHook();   // two devices' scene edits that do not touch each other merge
#if defined(OKAY_IOS) || defined(__ANDROID__)
    o.skipNativeDownloads = true;   // a phone never takes program files from the cloud (App Store 2.5.2)
#endif
    if (progress)
        o.progress = [progress, user](int done, int total, const std::string& path) { progress(user, done, total, path.c_str()); };
    return o;
}

/// A folder name for `name` inside `parent` that is not taken: letters, digits, spaces, "-" and "_" kept, "Project" when
/// nothing is left, then " 2", " 3"...
fs::path NewFolder(const fs::path& parent, const std::string& name) {
    std::string clean;
    for (char c : name) {
        const unsigned char u = (unsigned char)c;
        if (std::isalnum(u) || c == '-' || c == '_' || (c == ' ' && !clean.empty() && clean.back() != ' ')) clean += c;
        if (clean.size() >= 60) break;
    }
    while (!clean.empty() && clean.back() == ' ') clean.pop_back();
    if (clean.empty()) clean = "Project";
    std::error_code ec;
    fs::path p = parent / fs::u8path(clean);
    for (int n = 2; fs::exists(p, ec); ++n) p = parent / fs::u8path(clean + " " + std::to_string(n));
    return p;
}

std::string Plural(int n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

/// The sync's answer in plain words.
std::string SyncWords(const okay::projectsync::Report& r) {
    if (!r.ok) return r.error;
    std::string w;
    if (r.uploaded) w += Plural(r.uploaded, "file", "files") + " backed up";
    if (r.downloaded) w += (w.empty() ? "" : ", ") + Plural(r.downloaded, "file", "files") + " brought down";
    if (r.deletedRemote) w += (w.empty() ? "" : ", ") + Plural(r.deletedRemote, "removal", "removals") + " sent";
    if (r.movedToTrash) w += (w.empty() ? "" : ", ") + Plural(r.movedToTrash, "file", "files") + " moved to the trash";
    if (r.merged) w += (w.empty() ? "" : ", ") + Plural(r.merged, "scene", "scenes") + " merged";
    w = w.empty() ? std::string("Up to date.") : "Synced: " + w + ".";
    if (!r.conflicts.empty())
        w += " " + Plural((int)r.conflicts.size(), "file was", "files were") +
             " changed on two devices: both copies are kept, choose which to keep.";
    if (!r.skipped.empty()) w += " " + Plural((int)r.skipped.size(), "file was", "files were") + " left out (too big or a name the server can't store).";
    return w;
}

void Fill(okay_cloud_sync_info* out, const okay::projectsync::Report& r) {
    if (!out) return;
    *out = okay_cloud_sync_info{};
    out->ok = r.ok ? 1 : 0;
    out->offline = r.offline ? 1 : 0;
    out->revision = r.revision;
    out->uploaded = r.uploaded;
    out->downloaded = r.downloaded;
    out->deleted = r.deletedRemote;
    out->trashed = r.movedToTrash;
    out->merged = r.merged;
    out->conflicts = (int)r.conflicts.size();
    out->skipped = (int)r.skipped.size();
}

ShareRow RowOf(const okay::TestSession& s, const std::string& me) {
    ShareRow r;
    r.id = s.id;
    r.revision = s.revision;
    r.expires = s.expires;
    r.code = s.code;
    r.link = okay::TestSessions::Link(s.code);
    r.title = s.title;
    r.access = s.access;
    r.ownerId = s.ownerId;
    r.ownerName = s.ownerName;
    r.live = !s.revoked && (s.expires == 0 || s.expires > (long long)std::time(nullptr)) ? 1 : 0;
    r.mine = !me.empty() && s.ownerId == me ? 1 : 0;
    return r;
}

void Give(const ShareRow& r, okay_share_info* out) {
    out->id = r.id;
    out->code = r.code.c_str();
    out->link = r.link.c_str();
    out->title = r.title.c_str();
    out->access = r.access.c_str();
    out->owner_id = r.ownerId.c_str();
    out->owner_name = r.ownerName.c_str();
    out->revision = r.revision;
    out->expires = r.expires;
    out->live = r.live;
    out->mine = r.mine;
}

int SignedIn(okay_account* a, const char* words) {
    return a->svc->IsLoggedIn() ? (int)OKAY_OK : a->Say(OKAY_ERR_REFUSED, words);
}

/// One sync of `dir` (made a cloud project called `name` first when it is not one yet).
int SyncFolder(okay_account* a, const fs::path& dir, const std::string& name, okay_cloud_progress_fn progress, void* user,
               okay_cloud_sync_info* out, std::string* projectId = nullptr) {
    if (out) *out = okay_cloud_sync_info{};
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return a->Say(OKAY_ERR_NOT_FOUND, "That project folder is not there.");
    auto db = a->svc->Db();
    auto st = a->svc->Storage();
    okay::projectsync::ProjectSync ps(dir, db, st, a->svc->UserId(), SyncOptions(a, progress, user));
    if (ps.LinkedProject().empty()) {
        std::string err;
        const std::string nm = name.empty() ? dir.filename().u8string() : name;
        if (ps.CreateProject(nm.empty() ? std::string("Project") : nm, &err).empty()) return a->Say(OKAY_ERR, err);
    }
    if (projectId) *projectId = ps.LinkedProject();
    const okay::projectsync::Report r = ps.Sync();
    Fill(out, r);
    return a->Say(r.ok ? OKAY_OK : OKAY_ERR, SyncWords(r));
}

}  // namespace

extern "C" {

int okay_cloud_status(okay_account* a, const char* project_dir, okay_cloud_status_info* out) {
    return Guard([&] {
        if (!a || !project_dir || !out) return Fail(OKAY_ERR_ARGUMENT, "null account, folder or out");
        *out = okay_cloud_status_info{};
        a->cloudStatusId.clear();
        out->project_id = a->cloudStatusId.c_str();
        const fs::path dir = fs::u8path(project_dir);
        std::error_code ec;
        if (!fs::is_directory(dir, ec)) return Fail(OKAY_ERR_NOT_FOUND, "no such folder");
        auto db = a->svc->Db();
        auto st = a->svc->Storage();
        okay::projectsync::ProjectSync ps(dir, db, st, a->svc->UserId());
        a->cloudStatusId = ps.LinkedProject();
        out->project_id = a->cloudStatusId.c_str();
        if (a->cloudStatusId.empty()) { out->state = OKAY_CLOUD_NOT_BACKED_UP; return (int)OKAY_OK; }
        out->revision = ps.SyncedRevision();
        const std::vector<std::string> conflicts = ps.ConflictCopies();
        out->conflicts = (int)conflicts.size();
        out->changes = (int)ps.PendingChanges().size();
        out->queued = ps.HasQueue() ? 1 : 0;
        out->state = out->conflicts ? OKAY_CLOUD_CONFLICT
                   : (out->changes || out->queued || out->revision == 0) ? OKAY_CLOUD_CHANGES : OKAY_CLOUD_SYNCED;
        return (int)OKAY_OK;
    });
}

int okay_cloud_sync(okay_account* a, const char* project_dir, const char* name, okay_cloud_progress_fn progress, void* user,
                    okay_cloud_sync_info* out) {
    return Guard([&] {
        if (!a || !project_dir) return Fail(OKAY_ERR_ARGUMENT, "null account or folder");
        if (out) *out = okay_cloud_sync_info{};
        if (int r = SignedIn(a, "Sign in to back up your projects.")) return r;
        return SyncFolder(a, fs::u8path(project_dir), name ? name : "", progress, user, out);
    });
}

int okay_cloud_projects_refresh(okay_account* a) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        if (int r = SignedIn(a, "Sign in to see your cloud projects.")) { a->cloudProjects.clear(); return r; }
        auto db = a->svc->Db();
        bool reached = false;
        const okay::capi::ReadWatch watch(a);
        const auto list = okay::projectsync::ListProjects(db, &reached);
        if (!reached) return a->Say(OKAY_ERR, "Couldn't reach the server. Check your connection and try again.");
        if (watch.Failed()) return watch.Error();   // the projects read before stay
        a->cloudProjects.clear();
        for (const okay::projectsync::CloudProject& p : list)
            a->cloudProjects.push_back(CloudRow{p.id, p.name, p.revision, p.updated});
        return a->Say(OKAY_OK, "");
    });
}

int okay_cloud_project_count(okay_account* a) { return a ? (int)a->cloudProjects.size() : 0; }

int okay_cloud_project(okay_account* a, int index, okay_cloud_project_info* out) {
    if (!a || !out || index < 0 || index >= (int)a->cloudProjects.size()) return Fail(OKAY_ERR_ARGUMENT, "no such cloud project");
    const CloudRow& r = a->cloudProjects[(size_t)index];
    out->id = r.id.c_str();
    out->name = r.name.c_str();
    out->revision = r.revision;
    out->updated = r.updated;
    return OKAY_OK;
}

char* okay_cloud_download(okay_account* a, const char* project_id, const char* parent_dir, okay_cloud_progress_fn progress,
                          void* user) {
    return okay::capi::GuardPtr<char>([&]() -> char* {
        if (!a || !project_id || !parent_dir) { Fail(OKAY_ERR_ARGUMENT, "null account, project or folder"); return nullptr; }
        if (SignedIn(a, "Sign in to get your projects from the cloud.")) return nullptr;
        if (!okay::modmember::LooksLikeUuid(project_id)) { a->Say(OKAY_ERR_ARGUMENT, "That isn't a cloud project."); return nullptr; }
        std::string name;
        for (const CloudRow& r : a->cloudProjects) if (r.id == project_id) name = r.name;
        const fs::path parent = fs::u8path(parent_dir);
        std::error_code ec;
        fs::create_directories(parent, ec);
        const fs::path dir = NewFolder(parent, name.empty() ? std::string("Cloud project") : name);
        if (!fs::create_directories(dir, ec)) { a->Say(OKAY_ERR, "Couldn't make a folder for the project."); return nullptr; }
        auto db = a->svc->Db();
        auto st = a->svc->Storage();
        okay::projectsync::ProjectSync ps(dir, db, st, a->svc->UserId(), SyncOptions(a, progress, user));
        okay::projectsync::Report r;
        if (ps.Link(project_id)) r = ps.Sync();
        else r.error = "Couldn't save the link in the project folder.";
        if (!r.ok) {   // nothing half-made is left behind (the folder is new: only what this call wrote is in it)
            fs::remove_all(dir, ec);
            a->Say(OKAY_ERR, r.offline ? std::string("Couldn't reach the server.") : r.error);
            return nullptr;
        }
        a->Say(OKAY_OK, "Got " + (name.empty() ? std::string("the project") : name) + " from the cloud (" +
                            Plural(r.downloaded, "file", "files") + ").");
        return okay::capi::Dup(dir.u8string());
    });
}

int okay_cloud_usage(okay_account* a, okay_cloud_usage_info* out) {
    return Guard([&] {
        if (!a || !out) return Fail(OKAY_ERR_ARGUMENT, "null account or out");
        *out = okay_cloud_usage_info{};
        out->project_bytes = okay::projectsync::kMaxProjectBytes;
        out->file_bytes = okay::projectsync::kMaxFileBytes;
        out->project_limit = okay::projectsync::kMaxProjects;
        if (int r = SignedIn(a, "Sign in to see your cloud storage.")) return r;
        auto db = a->svc->Db();
        bool reached = false;
        out->projects = (int)okay::projectsync::ListProjects(db, &reached).size();
        long long bytes = 0;
        if (!reached || !okay::projectsync::UsedBytes(db, bytes)) return a->Say(OKAY_ERR, "Couldn't reach the server.");
        out->bytes = bytes;
        return a->Say(OKAY_OK, "");
    });
}

char* okay_cloud_conflicts(okay_account* a, const char* project_dir) {
    return okay::capi::GuardPtr<char>([&]() -> char* {
        if (!a || !project_dir) { Fail(OKAY_ERR_ARGUMENT, "null account or folder"); return nullptr; }
        auto db = a->svc->Db();
        auto st = a->svc->Storage();
        okay::projectsync::ProjectSync ps(fs::u8path(project_dir), db, st, a->svc->UserId());
        std::string lines;
        for (const std::string& c : ps.ConflictCopies()) lines += (lines.empty() ? "" : "\n") + c;
        return okay::capi::Dup(lines);
    });
}

int okay_cloud_resolve(okay_account* a, const char* project_dir, const char* copy_path, int keep) {
    return Guard([&] {
        if (!a || !project_dir || !copy_path) return Fail(OKAY_ERR_ARGUMENT, "null account, folder or copy");
        if (keep < OKAY_CLOUD_KEEP_OTHER || keep > OKAY_CLOUD_KEEP_BOTH) return Fail(OKAY_ERR_ARGUMENT, "keep is 0, 1 or 2");
        auto db = a->svc->Db();
        auto st = a->svc->Storage();
        okay::projectsync::ProjectSync ps(fs::u8path(project_dir), db, st, a->svc->UserId());
        std::string err;
        if (!ps.ResolveConflict(copy_path, keep, &err)) return a->Say(OKAY_ERR, err);
        static const char* const kWords[] = {"Kept the other version; your copy is in the project's trash.",
                                             "Kept your version; the other one is in the project's trash.",
                                             "Kept both versions."};
        return a->Say(OKAY_OK, std::string(kWords[keep]) + " Back up to send it.");
    });
}

// ---- share to test ---------------------------------------------------------------------------------------------------------

int okay_share_create(okay_account* a, const char* project_dir, const char* title, const char* access, int hours,
                      okay_share_info* out) {
    return Guard([&] {
        if (!a || !project_dir || !access) return Fail(OKAY_ERR_ARGUMENT, "null account, folder or access");
        if (int r = SignedIn(a, "Sign in to share a game.")) return r;
        const std::string t = title ? title : "";
        {   // a shared game is data and our own scripts: a project with program files in it is not shared
            auto db0 = a->svc->Db();
            auto st0 = a->svc->Storage();
            const std::vector<std::string> native = okay::projectsync::ProjectSync(fs::u8path(project_dir), db0, st0, a->svc->UserId()).NativeFiles();
            if (!native.empty())
                return a->Say(OKAY_ERR_REFUSED, "This project has program files (" + native.front() +
                                                    (native.size() > 1 ? " and " + std::to_string(native.size() - 1) + " more" : std::string()) +
                                                    "). Shared games can't contain them: remove them, then share again.");
        }
        std::string pid;
        okay_cloud_sync_info si{};
        if (SyncFolder(a, fs::u8path(project_dir), t, nullptr, nullptr, &si, &pid) != OKAY_OK)
            return a->Say(OKAY_ERR, "Back up the project first: " + a->message);
        auto db = a->svc->Db();
        auto st = a->svc->Storage();
        std::string err;
        const okay::TestSession s = okay::TestSessions(db, st).Publish(pid, t, access, hours, &err);
        if (s.id == 0) return a->Say(OKAY_ERR, err);
        okay::TestSession mine = s;
        mine.ownerId = a->svc->UserId();
        a->lastShare = RowOf(mine, a->svc->UserId());
        if (out) Give(a->lastShare, out);
        return a->Say(OKAY_OK, "Shared. Send the code " + s.code + " to the people who should test it.");
    });
}

int okay_share_refresh(okay_account* a) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        if (int r = SignedIn(a, "Sign in to see shared games.")) { a->shares.clear(); return r; }
        auto db = a->svc->Db();
        auto st = a->svc->Storage();
        bool reached = false;
        const okay::capi::ReadWatch watch(a);
        const std::vector<okay::TestSession> list = okay::TestSessions(db, st).List(&reached);
        if (!reached) return a->Say(OKAY_ERR, "Couldn't reach the server. Check your connection and try again.");
        if (watch.Failed()) return watch.Error();   // the shared games read before stay
        a->shares.clear();
        const std::string me = a->svc->UserId();
        std::map<std::string, std::string> names;   // the sharers' public names, asked once each (profiles.username)
        for (const okay::TestSession& s : list) {
            if (s.ownerId != me && !s.ownerId.empty() && okay_account_is_blocked(a, s.ownerId.c_str())) continue;
            ShareRow row = RowOf(s, me);
            if (!row.mine && !row.ownerId.empty()) {
                auto n = names.find(row.ownerId);
                if (n == names.end()) {
                    std::string name;
                    const auto r = db.From("profiles").Select("username").Eq("id", row.ownerId).Get();
                    okay::json::Value v;
                    if (r.ok && okay::json::Parse(r.body, v) && v.IsArray() && !v.array.empty())
                        if (const auto* u = v.array[0].Get("username"); u && u->IsString()) name = okay::account::PublicName(u->string);
                    n = names.emplace(row.ownerId, name).first;
                }
                row.ownerName = n->second;
            }
            a->shares.push_back(row);
        }
        return a->Say(OKAY_OK, "");
    });
}

int okay_share_count(okay_account* a) { return a ? (int)a->shares.size() : 0; }

int okay_share(okay_account* a, int index, okay_share_info* out) {
    if (!a || !out || index < 0 || index >= (int)a->shares.size()) return Fail(OKAY_ERR_ARGUMENT, "no such shared game");
    Give(a->shares[(size_t)index], out);
    return OKAY_OK;
}

int okay_share_stop(okay_account* a, int64_t id) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        if (int r = SignedIn(a, "Sign in first.")) return r;
        auto db = a->svc->Db();
        auto st = a->svc->Storage();
        if (!okay::TestSessions(db, st).Revoke((long long)id)) return a->Say(OKAY_ERR, "That share was already stopped, or it isn't yours.");
        for (ShareRow& r : a->shares) if (r.id == id) r.live = 0;
        return a->Say(OKAY_OK, "Stopped sharing. Testers can't download it any more.");
    });
}

char* okay_share_code_of(const char* text) {
    return okay::capi::GuardPtr<char>([&]() -> char* {
        const std::string c = text ? okay::TestSessions::CodeFromText(text) : std::string();
        return c.empty() ? nullptr : okay::capi::Dup(c);
    });
}

char* okay_share_join(okay_account* a, const char* code_or_link, const char* parent_dir, okay_cloud_progress_fn progress,
                      void* user, okay_share_info* out) {
    return okay::capi::GuardPtr<char>([&]() -> char* {
        if (!a || !code_or_link || !parent_dir) { Fail(OKAY_ERR_ARGUMENT, "null account, code or folder"); return nullptr; }
        if (SignedIn(a, "Sign in to play a shared game.")) return nullptr;
        const std::string code = okay::TestSessions::CodeFromText(code_or_link);
        if (code.empty()) { a->Say(OKAY_ERR_ARGUMENT, "A code has 8 letters and digits, like ABCD2345."); return nullptr; }
        auto db = a->svc->Db();
        auto st = a->svc->Storage();
        okay::TestSessions ts(db, st);
        std::string err;
        okay::TestSession s = ts.Join(code, &err);
        if (s.id == 0) { a->Say(OKAY_ERR, err); return nullptr; }
        const fs::path parent = fs::u8path(parent_dir);
        std::error_code ec;
        fs::create_directories(parent, ec);
        const fs::path dir = NewFolder(parent, (s.title.empty() ? std::string("Shared game") : s.title) + " " + code);
        std::function<void(std::size_t, std::size_t)> each;
        if (progress) each = [progress, user](std::size_t done, std::size_t total) { progress(user, (int)done, (int)total, ""); };
        std::vector<std::string> left;
        if (!ts.Download(s.id, dir.u8string(), &err, each, &left)) {
            fs::remove_all(dir, ec);   // nothing half-made is left behind
            a->Say(OKAY_ERR, err);
            return nullptr;
        }
        // The owner's id, for report and block, from the list (the join answer names them only by name).
        bool reached = false;
        for (const okay::TestSession& l : ts.List(&reached)) if (l.id == s.id) s.ownerId = l.ownerId;
        a->lastShare = RowOf(s, a->svc->UserId());
        if (out) Give(a->lastShare, out);
        a->Say(OKAY_OK, "Downloaded " + (s.title.empty() ? std::string("the game") : s.title) +
                            (s.ownerName.empty() ? std::string() : " from " + s.ownerName) + "." +
                            (left.empty() ? std::string()
                                          : " " + Plural((int)left.size(), "program file was", "program files were") +
                                                " left out: shared games run only their own scripts."));
        return okay::capi::Dup(dir.u8string());
    });
}

int okay_share_report(okay_account* a, int64_t id, const char* reason, const char* note) {
    return Guard([&] {
        if (!a || !reason) return Fail(OKAY_ERR_ARGUMENT, "null account or reason");
        const ShareRow* row = a->lastShare.id == id ? &a->lastShare : nullptr;
        for (const ShareRow& r : a->shares) if (r.id == id) row = &r;
        if (!row || row->ownerId.empty()) return a->Say(OKAY_ERR_NOT_FOUND, "That shared game isn't in the list any more.");
        std::string n = "Shared game " + row->code + (row->title.empty() ? std::string() : " \"" + row->title + "\"");
        if (note && *note) n += ": " + std::string(note);
        if (n.size() > 500) n.resize(500);   // the reports table keeps 500 characters
        const std::string owner = row->ownerId;
        return okay_account_report(a, "user", owner.c_str(), reason, n.c_str());
    });
}

int okay_share_block(okay_account* a, int64_t id) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        std::string owner, name;
        if (a->lastShare.id == id) { owner = a->lastShare.ownerId; name = a->lastShare.ownerName; }
        for (const ShareRow& r : a->shares) if (r.id == id) { owner = r.ownerId; if (!r.ownerName.empty()) name = r.ownerName; }
        if (owner.empty()) return a->Say(OKAY_ERR_NOT_FOUND, "That shared game isn't in the list any more.");
        const int r = okay_account_block(a, owner.c_str(), name.c_str());
        if (r == OKAY_OK)
            a->shares.erase(std::remove_if(a->shares.begin(), a->shares.end(), [&](const ShareRow& s) { return s.ownerId == owner; }),
                            a->shares.end());
        return r;
    });
}

}  // extern "C"
