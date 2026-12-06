// The mobile app's server clients, against a fake server: project cloud sync (okay/Platform/ProjectSync.hpp) with every
// three-way case, conflicts, offline and resumed syncs and a refused (stale) commit; private test sessions
// (okay/Platform/TestSessions.hpp); server notifications (okay/Platform/Notifications.hpp) folded into the one feed
// (shared/NotificationFeed.hpp); the text filter (okay/Platform/TextFilter.hpp) and where it is applied; avatar upload
// (okay::Friends); the workshop's platform field (okay::Workshop). The server side is docs/sql/*.sql (tested in
// tests/sql/test_mobile_backend.sql); here the fake answers the way those tables and functions do.
//
// No request ever leaves the process: every call goes to a RecordingTransport or the account service's test transport. The
// address, key, names and tokens are made up.
#include "test_framework.hpp"
#include "fake_cloud_rows.hpp"       // the cloud tables' rows, as the fakes answer them
#include "okay_backend_golden.hpp"   // made-up tokens, the account service fake
#include "okay/Backend/Backend.hpp"
#include "okay/Platform/Account/AccountService.hpp"
#include "okay/Platform/Friends.hpp"
#include "okay/Platform/Messages.hpp"
#include "okay/Platform/Notifications.hpp"
#include "okay/Platform/ProjectSync.hpp"
#include "okay/Platform/TestSessions.hpp"
#include "okay/Platform/TextFilter.hpp"
#include "okay/Platform/Workshop.hpp"
#include "NotificationFeed.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
namespace ps = okay::projectsync;
using okay::backend::Request;
using okay::backend::Response;

// ---- small helpers ---------------------------------------------------------------------------------------------------------
static fs::path g_tmp;
static fs::path Dir(const std::string& name) {
    const fs::path p = g_tmp / name;
    std::error_code ec;
    fs::remove_all(p, ec);
    fs::create_directories(p);
    return p;
}
static void Put(const fs::path& root, const std::string& rel, const std::string& text) {
    const fs::path p = root / fs::u8path(rel);
    fs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f << text;
}
static std::string Get(const fs::path& root, const std::string& rel) {
    std::ifstream f(root / fs::u8path(rel), std::ios::binary);
    if (!f) return "<missing>";
    std::ostringstream s;
    s << f.rdbuf();
    return s.str();
}
static bool Has(const fs::path& root, const std::string& rel) { std::error_code ec; return fs::exists(root / fs::u8path(rel), ec); }
static Response Ok(const std::string& body, long status = 200) { Response r; r.ok = true; r.reached = true; r.status = status; r.body = body; return r; }
static Response Err(long status, const std::string& body) { Response r; r.reached = true; r.status = status; r.body = body; return r; }
static Response Offline() { Response r; r.error = "test: offline"; return r; }
static std::string Decode(const std::string& s) {
    std::string o;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) { o += (char)std::stoi(s.substr(i + 1, 2), nullptr, 16); i += 2; }
        else o += s[i];
    }
    return o;
}
static std::string Sha(const std::string& s) { return okay::account::detail::Sha256Hex(s); }
static std::string JStr(const okay::json::Value& o, const char* k) { const auto* f = o.Get(k); return f && f->IsString() ? f->string : ""; }
static long long JNum(const okay::json::Value& o, const char* k) { const auto* f = o.Get(k); std::uint64_t n = 0; return f && f->AsIndex(n) ? (long long)n : -1; }

// ---- the fake server --------------------------------------------------------------------------------------------------------
/// What docs/sql/project_sync.sql, test_sessions.sql and notifications.sql keep, in memory, answering PostgREST's and Storage's
/// routes the way the real ones answer them. The caller is told apart by the access token (u1, u2, ...).
struct FakeCloud {
    struct Row { std::string sha; std::uint64_t size = 0; bool deleted = false; long long rev = 0; std::string device; };
    struct Project { std::string owner, name; long long rev = 0; std::map<std::string, Row> files; };
    struct Session { long long id = 0; std::string owner, project, title, code, access; long long rev = 0; bool revoked = false;
                     std::vector<std::pair<std::string, Row>> files; std::set<std::string> joined; };
    struct Feedback { long long id = 0, session = 0; std::string tester, note, log; bool crashed = false; };

    bool online = true;
    int uploadsLeft = -1;            ///< uploads answered before the network "drops" (-1: no limit)
    int uploads = 0, commits = 0, reads = 0;
    std::function<void()> beforeCommit;   ///< runs once before the next commit is answered (another device syncs first)
    bool corruptReads = false;       ///< answer reads with the wrong bytes
    std::map<std::string, std::string> blobs;   ///< "<owner>/<project>/<sha>" -> bytes
    std::map<std::string, Project> projects;
    std::map<long long, Session> sessions;
    std::vector<Feedback> feedback;
    int nextProject = 1;
    long long nextSession = 1, nextFeedback = 1;

    static std::string UserOf(const Request& r) {
        for (const std::string& h : r.headers)
            if (h.rfind("Authorization: Bearer ", 0) == 0) return okay::backend::TokenClaim(h.substr(22), "sub");
        return {};
    }
    std::string NewProject(const std::string& owner, const std::string& name) {
        char id[40];
        std::snprintf(id, sizeof(id), "00000000-0000-4000-8000-%012d", nextProject++);
        projects[id] = Project{owner, name, 0, {}};
        return id;
    }
    /// Commit as the server's project_commit does (no auth checks beyond ownership; the SQL tests check the rest).
    Response Commit(const std::string& user, const okay::json::Value& a) {
        const std::string pid = JStr(a, "p_project");
        auto it = projects.find(pid);
        if (it == projects.end() || it->second.owner != user) return Err(404, R"({"code":"PT404","message":"okay_rule:no_such_project"})");
        if (JNum(a, "p_base_revision") != it->second.rev) return Err(409, R"({"code":"PT409","message":"okay_rule:stale_revision"})");
        const auto* ch = a.Get("p_changes");
        if (!ch || !ch->IsArray() || ch->array.empty()) return Err(400, R"({"message":"okay_rule:no_changes"})");
        const long long next = it->second.rev + 1;
        std::map<std::string, Row> files = it->second.files;
        for (const auto& c : ch->array) {
            const std::string path = JStr(c, "path");
            const auto* del = c.Get("deleted");
            if (del && del->IsBool() && del->boolean) {
                auto f = files.find(path);
                if (f != files.end()) f->second = Row{"", 0, true, next, JStr(a, "p_device")};
                continue;
            }
            const std::string sha = JStr(c, "sha256");
            if (!blobs.count(user + "/" + pid + "/" + sha)) return Err(409, R"({"code":"PT409","message":"okay_rule:content_missing"})");
            files[path] = Row{sha, (std::uint64_t)JNum(c, "size"), false, next, JStr(a, "p_device")};
        }
        it->second.files = files;
        it->second.rev = next;
        ++commits;
        return Ok(std::to_string(next));
    }

    Response Answer(const Request& r) {
        if (!online) return Offline();
        const std::string user = UserOf(r);
        std::string url = r.url.substr(std::string("https://backend.example.test").size());
        const std::size_t q = url.find('?');
        const std::string path = url.substr(0, q);
        std::map<std::string, std::string> qp;
        if (q != std::string::npos) {
            std::stringstream ss(url.substr(q + 1));
            std::string part;
            while (std::getline(ss, part, '&')) { const std::size_t e = part.find('='); qp[part.substr(0, e)] = Decode(part.substr(e + 1)); }
        }
        okay::json::Value body;
        okay::json::Parse(r.body, body);
        // ---- Storage
        const std::string up = "/storage/v1/object/projects/", rd = "/storage/v1/object/authenticated/projects/";
        if (r.method == "POST" && path.rfind(up, 0) == 0) {
            if (uploadsLeft == 0) { online = false; return Offline(); }
            if (uploadsLeft > 0) --uploadsLeft;
            const std::string obj = path.substr(up.size());
            if (obj.rfind(user + "/", 0) != 0) return Err(403, R"({"message":"new row violates row-level security policy"})");
            std::ifstream f(r.bodyFile, std::ios::binary);
            std::ostringstream s;
            s << f.rdbuf();
            blobs[obj] = s.str();
            ++uploads;
            return Ok(R"({"Key":"projects/)" + obj + "\"}");
        }
        if (r.method == "GET" && path.rfind(rd, 0) == 0) {
            const std::string obj = path.substr(rd.size());
            bool allowed = obj.rfind(user + "/", 0) == 0;
            for (const auto& s : sessions)
                if (!s.second.revoked && s.second.joined.count(user))
                    for (const auto& f : s.second.files) allowed = allowed || s.second.owner + "/" + s.second.project + "/" + f.second.sha == obj;
            auto b = blobs.find(obj);
            if (!allowed || b == blobs.end()) return Err(400, R"({"statusCode":"404","error":"not_found"})");
            ++reads;
            return Ok(corruptReads ? b->second + "x" : b->second);
        }
        // ---- PostgREST
        if (path == "/rest/v1/cloud_projects" && r.method == "POST") {
            const std::string id = NewProject(user, JStr(body, "name"));
            return Ok("[{\"id\":\"" + id + "\"}]", 201);
        }
        if (path == "/rest/v1/cloud_projects" && r.method == "GET") {
            std::string out;
            for (const auto& p : projects) {
                if (p.second.owner != user) continue;
                if (qp.count("id") && qp["id"] != "eq." + p.first) continue;
                out += (out.empty() ? "" : ",") + std::string("{\"id\":\"") + p.first + "\",\"name\":\"" + p.second.name +
                       "\",\"revision\":" + std::to_string(p.second.rev) + ",\"updated_at\":\"2026-12-01T10:00:00+00:00\"}";
            }
            return Ok("[" + out + "]");
        }
        if (path == "/rest/v1/cloud_project_files" && r.method == "GET") {
            const std::string pid = qp["project_id"].substr(3);
            auto it = projects.find(pid);
            if (it == projects.end() || it->second.owner != user) return Ok("[]");
            const long long offset = std::atoll(qp["offset"].c_str()), limit = std::atoll(qp["limit"].c_str());
            std::string out;
            long long i = 0;
            for (const auto& f : it->second.files) {
                if (i++ < offset || i > offset + limit) continue;
                out += (out.empty() ? "" : ",") + fakecloud::FileRow(okay::json::Quoted(f.first), f.second.sha, f.second.size, f.second.deleted,
                                                                     f.second.rev, okay::json::Quoted(f.second.device));
            }
            return Ok("[" + out + "]");
        }
        if (path == "/rest/v1/rpc/project_commit") {
            if (beforeCommit) { auto f = beforeCommit; beforeCommit = nullptr; f(); }
            return Commit(user, body);
        }
        if (path == "/rest/v1/rpc/test_session_publish") {
            auto it = projects.find(JStr(body, "p_project"));
            if (it == projects.end() || it->second.owner != user) return Err(404, R"({"message":"okay_rule:no_such_project"})");
            if (it->second.rev == 0) return Err(409, R"({"message":"okay_rule:nothing_synced"})");
            Session s;
            s.id = nextSession++;
            s.owner = user; s.project = it->first; s.title = JStr(body, "p_title"); s.access = JStr(body, "p_access");
            s.rev = it->second.rev;
            s.code = "ABCD" + std::to_string(1000 + s.id).substr(0, 4);
            for (char& c : s.code) if (c == '0' || c == '1') c = 'Z';
            for (const auto& f : it->second.files) if (!f.second.deleted) s.files.push_back(f);
            sessions[s.id] = s;
            return Ok("{\"id\":" + std::to_string(s.id) + ",\"code\":\"" + s.code + "\",\"revision\":" + std::to_string(s.rev) +
                      ",\"expires_at\":\"2026-12-03T10:00:00+00:00\"}");
        }
        if (path == "/rest/v1/rpc/test_session_join") {
            for (auto& s : sessions)
                if (s.second.code == JStr(body, "p_code") && !s.second.revoked) {
                    s.second.joined.insert(user);
                    return Ok("{\"id\":" + std::to_string(s.first) + ",\"title\":" + okay::json::Quoted(s.second.title) +
                              ",\"revision\":" + std::to_string(s.second.rev) + ",\"expires_at\":\"2026-12-03T10:00:00+00:00\",\"owner_name\":\"alice\"}");
                }
            return Ok("null");
        }
        if (path == "/rest/v1/rpc/test_session_revoke") {
            auto it = sessions.find(JNum(body, "p_session"));
            if (it == sessions.end() || it->second.owner != user || it->second.revoked) return Ok("false");
            it->second.revoked = true;
            return Ok("true");
        }
        if (path == "/rest/v1/rpc/test_session_invite") return Err(403, R"({"code":"PT403","message":"okay_rule:invite_friends"})");
        if (path == "/rest/v1/test_session_files") {
            auto it = sessions.find(std::atoll(qp["session_id"].substr(3).c_str()));
            if (it == sessions.end() || it->second.revoked || (it->second.owner != user && !it->second.joined.count(user))) return Ok("[]");
            std::string out;
            for (const auto& f : it->second.files)
                out += (out.empty() ? "" : ",") + fakecloud::SessionFileRow(okay::json::Quoted(f.first), f.second.sha, f.second.size,
                                                                            it->second.owner + "/" + it->second.project + "/" + f.second.sha);
            return Ok("[" + out + "]");
        }
        if (path == "/rest/v1/test_feedback" && r.method == "POST") {
            auto it = sessions.find(JNum(body, "session_id"));
            if (it == sessions.end() || it->second.revoked || !it->second.joined.count(user))
                return Err(403, R"({"code":"42501","message":"new row violates row-level security policy for table \"test_feedback\""})");
            Feedback f;
            f.id = nextFeedback++; f.session = it->first; f.tester = user; f.note = JStr(body, "note"); f.log = JStr(body, "log");
            f.crashed = body.Get("crashed") && body.Get("crashed")->boolean;
            feedback.push_back(f);
            return Ok("", 201);
        }
        if (path == "/rest/v1/test_feedback" && r.method == "GET") {
            const long long sid = std::atoll(qp["session_id"].substr(3).c_str());
            std::string out;
            for (const auto& f : feedback)
                if (f.session == sid && (f.tester == user || sessions[sid].owner == user))
                    out += (out.empty() ? "" : ",") + std::string("{\"id\":") + std::to_string(f.id) + ",\"session_id\":" + std::to_string(sid) +
                           ",\"note\":" + okay::json::Quoted(f.note) + ",\"log\":" + okay::json::Quoted(f.log) + ",\"crashed\":" +
                           (f.crashed ? "true" : "false") + ",\"device\":\"\",\"created_at\":\"2026-12-01T10:00:00+00:00\"}";
            return Ok("[" + out + "]");
        }
        return Err(404, "{\"message\":\"fake: no route " + r.method + " " + path + "\"}");
    }
};

/// One device of one player: its own transport, Database and Storage (made-up address and key, a token for `user`).
struct Device {
    okay::backend::RecordingTransport t;
    okay::backend::supabase::Database db;
    okay::backend::supabase::Storage st;
    Device(FakeCloud& cloud, int user)
        : db(golden::kUrl, golden::kKey, t, golden::Tok(user)), st(golden::kUrl, golden::kKey, t, golden::Tok(user)) {
        t.answer = [&cloud](const Request& r) { return cloud.Answer(r); };
    }
};
static ps::ProjectSync Sync(Device& d, const fs::path& root, const std::string& name, ps::MergeFn merge = {}) {
    ps::Options o;
    o.deviceName = name;
    o.merge = std::move(merge);
    return ps::ProjectSync(root, d.db, d.st, "u1", o);
}

// ---- the tests ----------------------------------------------------------------------------------------------------------------
static void TestPlan() {
    RUN_SUITE("three-way plan");
    using A = ps::Action;
    ps::Manifest local;
    std::map<std::string, std::string> base;
    std::map<std::string, ps::RemoteFile> remote;
    auto L = [&](const std::string& p, const std::string& s) { local[p] = ps::FileState{s, 1, 0}; };
    auto R = [&](const std::string& p, const std::string& s, bool del = false) { ps::RemoteFile f; f.sha256 = s; f.deleted = del; remote[p] = f; };
    L("same", "a"); base["same"] = "a"; R("same", "a");
    L("mine", "b"); base["mine"] = "a"; R("mine", "a");
    L("theirs", "a"); base["theirs"] = "a"; R("theirs", "c");
    L("both", "b"); base["both"] = "a"; R("both", "c");
    L("bothsame", "b"); base["bothsame"] = "a"; R("bothsame", "b");
    base["deletedhere"] = "a"; R("deletedhere", "a");
    L("deletedthere", "a"); base["deletedthere"] = "a"; R("deletedthere", "", true);
    base["delhere_edit"] = "a"; R("delhere_edit", "c");
    L("edit_delthere", "b"); base["edit_delthere"] = "a"; R("edit_delthere", "", true);
    L("newhere", "n");
    R("newthere", "m");
    L("bothnew", "x"); R("bothnew", "y");
    base["gone"] = "a"; R("gone", "", true);
    std::map<std::string, A> got;
    for (const ps::Step& s : ps::Plan(local, base, remote)) got[s.path] = s.action;
    CHECK(!got.count("same"));
    CHECK(!got.count("bothsame"));
    CHECK(!got.count("gone"));
    CHECK(got["mine"] == A::Upload);
    CHECK(got["theirs"] == A::Download);
    CHECK(got["both"] == A::Clash);
    CHECK(got["deletedhere"] == A::DeleteRemote);
    CHECK(got["deletedthere"] == A::TrashLocal);
    CHECK(got["delhere_edit"] == A::Download);       // an edit wins over a deletion
    CHECK(got["edit_delthere"] == A::Upload);        // the same the other way round
    CHECK(got["newhere"] == A::Upload);
    CHECK(got["newthere"] == A::Download);
    CHECK(got["bothnew"] == A::Clash);
    CHECK(got.size() == 10);

    CHECK(ps::ConflictName("Assets/Scenes/Main.okayscene", "Pixel 8") == "Assets/Scenes/Main.conflict-Pixel-8.okayscene");
    CHECK(ps::ConflictName("notes", "phone") == "notes.conflict-phone");
    CHECK(ps::ConflictName("a.b/readme", "x") == "a.b/readme.conflict-x");
    CHECK(ps::ConflictName("x.txt", "../../evil") == "x.conflict-evil.txt");
    CHECK(ps::ConflictName("x.txt", "") == "x.conflict-device.txt");
}

static void TestSyncTwoDevices() {
    RUN_SUITE("sync between two devices");
    FakeCloud cloud;
    Device phone(cloud, 1), pc(cloud, 1);
    const fs::path a = Dir("dev_a"), b = Dir("dev_b");
    Put(a, "Assets/Scenes/Main.okayscene", "scene v1\n");
    Put(a, "ProjectSettings/project.okayproj", "name=Space\n");
    Put(a, ".git/config", "never synced\n");
    Put(a, ".okaysync/hashes.txt", "");   // (the state folder itself is never synced)
    auto sa = Sync(phone, a, "phone");
    std::string err;
    const std::string pid = sa.CreateProject("Space Game", &err);
    CHECK(!pid.empty());
    CHECK(sa.LinkedProject() == pid);
    CHECK(sa.PendingChanges().size() == 2);
    ps::Report r = sa.Sync();
    CHECK(r.ok);
    CHECK(r.uploaded == 2 && r.revision == 1);
    CHECK(cloud.projects[pid].files.size() == 2);
    CHECK(!cloud.projects[pid].files.count(".git/config"));
    CHECK(sa.PendingChanges().empty());
    // the exact requests: the commit and a stored content
    bool sawCommit = false, sawUpload = false;
    for (const Request& q : phone.t.sent) {
        if (q.url == "https://backend.example.test/rest/v1/rpc/project_commit") {
            sawCommit = q.method == "POST" && q.body.find("\"p_project\":\"" + pid + "\",\"p_base_revision\":0,\"p_device\":\"phone\",\"p_changes\":[") == 1 &&
                        q.headers.size() == 3 && q.headers[0] == "apikey: test-publishable-key-0000" &&
                        q.headers[2] == "Content-Type: application/json";
        }
        if (q.url == "https://backend.example.test/storage/v1/object/projects/u1/" + pid + "/" + Sha("scene v1\n"))
            sawUpload = q.method == "POST" && !q.bodyFile.empty() && q.headers.back() == "Content-Type: application/octet-stream" &&
                        q.headers[2] == "x-upsert: true";
    }
    CHECK(sawCommit);
    CHECK(sawUpload);
    CHECK(!Has(a, ".okaysync/upload.okaysync-tmp"));   // the send copy is removed

    // the second device clones it
    auto sb = Sync(pc, b, "pc");
    CHECK(sb.Link(pid));
    r = sb.Sync();
    CHECK(r.ok && r.downloaded == 2 && r.uploaded == 0);
    CHECK(Get(b, "Assets/Scenes/Main.okayscene") == "scene v1\n");
    bool sawRead = false;
    for (const Request& q : pc.t.sent)
        sawRead = sawRead || (q.method == "GET" && q.url == "https://backend.example.test/storage/v1/object/authenticated/projects/u1/" + pid + "/" + Sha("scene v1\n"));
    CHECK(sawRead);

    // different files on each side: both land everywhere, no conflicts
    Put(a, "Assets/a.txt", "from phone");
    Put(b, "Assets/b.txt", "from pc");
    CHECK(sa.Sync().ok);
    r = sb.Sync();
    CHECK(r.ok && r.downloaded == 1 && r.uploaded == 1 && r.conflicts.empty());
    CHECK(sa.Sync().ok);
    CHECK(Get(a, "Assets/b.txt") == "from pc" && Get(b, "Assets/a.txt") == "from phone");
    CHECK(cloud.projects[pid].rev == 3);

    // an unchanged file is not uploaded again; a sync with nothing to do sends no commit
    const int commits = cloud.commits, uploads = cloud.uploads;
    r = sa.Sync();
    CHECK(r.ok && r.uploaded == 0 && r.downloaded == 0 && cloud.commits == commits && cloud.uploads == uploads);
    // the same content under a second name is stored once
    Put(a, "Assets/copy.txt", "from phone");
    r = sa.Sync();
    CHECK(r.ok && r.uploaded == 1 && cloud.uploads == uploads);

    // both edit the same file: both copies are kept
    Put(a, "Assets/a.txt", "phone edit");
    Put(b, "Assets/a.txt", "pc edit");
    CHECK(sa.Sync().ok);
    r = sb.Sync();
    CHECK(r.ok && r.conflicts.size() == 1);
    CHECK(r.conflicts.size() == 1 && r.conflicts[0] == "Assets/a.conflict-pc.txt");
    CHECK(Get(b, "Assets/a.txt") == "phone edit");
    CHECK(Get(b, "Assets/a.conflict-pc.txt") == "pc edit");
    r = sa.Sync();
    CHECK(r.ok && Get(a, "Assets/a.conflict-pc.txt") == "pc edit");
    // a second clash on the same file does not overwrite the first copy
    Put(a, "Assets/a.txt", "phone 2");
    Put(b, "Assets/a.txt", "pc 2");
    CHECK(sa.Sync().ok);
    r = sb.Sync();
    CHECK(r.conflicts.size() == 1 && r.conflicts[0] == "Assets/a.conflict-pc-2.txt");
    CHECK(Get(b, "Assets/a.conflict-pc.txt") == "pc edit" && Get(b, "Assets/a.conflict-pc-2.txt") == "pc 2");

    // deleted on one device: moved to the other device's trash, never deleted
    fs::remove(a / "Assets/copy.txt");
    r = sa.Sync();
    CHECK(r.ok && r.deletedRemote == 1);
    CHECK(cloud.projects[pid].files["Assets/copy.txt"].deleted);
    r = sb.Sync();
    CHECK(r.ok && r.movedToTrash == 1 && !Has(b, "Assets/copy.txt"));
    bool inTrash = false;
    for (auto& e : fs::recursive_directory_iterator(b / ".okaysync" / "trash"))
        inTrash = inTrash || (e.path().filename() == "copy.txt" && Get(e.path().parent_path(), "copy.txt") == "from phone");
    CHECK(inTrash);

    // deleted here, edited there: the edit comes back
    fs::remove(a / "Assets/b.txt");
    Put(b, "Assets/b.txt", "pc edited b");
    CHECK(sb.Sync().ok);
    r = sa.Sync();
    CHECK(r.ok && Get(a, "Assets/b.txt") == "pc edited b" && !cloud.projects[pid].files["Assets/b.txt"].deleted);
}

static void TestOfflineAndResume() {
    RUN_SUITE("offline first, resumed uploads");
    FakeCloud cloud;
    Device d(cloud, 1);
    const fs::path a = Dir("off_a");
    auto s = Sync(d, a, "phone");
    const std::string pid = s.CreateProject("Offline", nullptr);
    Put(a, "one.txt", "1");
    Put(a, "two.txt", "2");
    Put(a, "three.txt", "3");
    cloud.online = false;
    ps::Report r = s.Sync();
    CHECK(!r.ok && r.offline);
    CHECK(Get(a, "one.txt") == "1");
    const std::string pending = Get(a, ".okaysync/pending.txt");
    CHECK(pending.find("q\t" + Sha("1") + "\t1\tone.txt") != std::string::npos);
    CHECK(pending.find("three.txt") != std::string::npos);
    // back online, but the network drops after the first upload
    cloud.online = true;
    cloud.uploadsLeft = 1;
    r = s.Sync();
    CHECK(r.offline && cloud.uploads == 1 && cloud.commits == 0);
    CHECK(Get(a, ".okaysync/pending.txt").find("u\t") != std::string::npos);
    // resumed: the content that landed is not sent again
    cloud.online = true;
    cloud.uploadsLeft = -1;
    r = s.Sync();
    CHECK(r.ok && r.uploaded == 3 && cloud.uploads == 3 && cloud.projects[pid].rev == 1);
    CHECK(!Has(a, ".okaysync/pending.txt"));
    // a content we thought was uploaded but the server lost: the sync starts over and sends it
    Put(a, "four.txt", "4");
    { std::ofstream f(a / ".okaysync" / "pending.txt"); f << "u\t" << Sha("4") << "\n"; }
    r = s.Sync();
    CHECK(r.ok && cloud.blobs.count("u1/" + pid + "/" + Sha("4")));
}

static void TestStaleAndBadDownloads() {
    RUN_SUITE("a refused (stale) commit and a bad download");
    FakeCloud cloud;
    Device phone(cloud, 1), pc(cloud, 1);
    const fs::path a = Dir("st_a"), b = Dir("st_b");
    auto sa = Sync(phone, a, "phone");
    const std::string pid = sa.CreateProject("Stale", nullptr);
    Put(a, "x.txt", "x1");
    CHECK(sa.Sync().ok);
    auto sb = Sync(pc, b, "pc");
    sb.Link(pid);
    CHECK(sb.Sync().ok);
    // pc syncs a change just before the phone's commit lands: the phone's first commit is refused, it reads again and wins
    Put(a, "y.txt", "phone y");
    Put(b, "z.txt", "pc z");
    cloud.beforeCommit = [&]() { CHECK(sb.Sync().ok); };
    ps::Report r = sa.Sync();
    CHECK(r.ok && r.revision == 3);
    CHECK(Get(a, "z.txt") == "pc z");
    CHECK(cloud.projects[pid].files.count("y.txt") && cloud.projects[pid].files.count("z.txt"));
    // a download whose bytes do not match their hash is never written
    Put(b, "x.txt", "x2");
    CHECK(sb.Sync().ok);
    cloud.corruptReads = true;
    r = sa.Sync();
    CHECK(r.ok && r.downloaded == 0 && Get(a, "x.txt") == "x1" && !r.skipped.empty());
    cloud.corruptReads = false;
    r = sa.Sync();
    CHECK(r.ok && Get(a, "x.txt") == "x2");
    // not linked, not signed in
    FakeCloud c2;
    Device d2(c2, 1);
    auto none = Sync(d2, Dir("st_none"), "x");
    CHECK(!none.Sync().ok);
    CHECK(!none.Link("not-a-uuid"));
}

static void TestSceneMerge() {
    RUN_SUITE("scenes merge when clean, keep both copies when not");
    FakeCloud cloud;
    Device phone(cloud, 1), pc(cloud, 1);
    const fs::path a = Dir("sm_a"), b = Dir("sm_b");
    // A stand-in for the engine's scene merge: lines added on either side are kept; a changed line on both sides is a clash.
    int calls = 0;
    std::string lastBase;
    ps::MergeFn merge = [&](const std::string& base, const std::string& ours, const std::string& theirs, std::string& out) {
        ++calls;
        lastBase = base;
        if (ours.rfind(base, 0) != 0 || theirs.rfind(base, 0) != 0) return false;
        out = base + ours.substr(base.size()) + theirs.substr(base.size());
        return true;
    };
    auto sa = Sync(phone, a, "phone", merge), sb = Sync(pc, b, "pc", merge);
    Put(a, "Main.okayscene", "root\n");
    const std::string pid = sa.CreateProject("Merge", nullptr);
    CHECK(sa.Sync().ok);
    CHECK(Has(a, ".okaysync/base/" + Sha("root\n")));   // the agreed version is kept for the next merge
    sb.Link(pid);
    CHECK(sb.Sync().ok);
    Put(a, "Main.okayscene", "root\nphone obj\n");
    Put(b, "Main.okayscene", "root\npc obj\n");
    CHECK(sa.Sync().ok);
    ps::Report r = sb.Sync();
    CHECK(r.ok && r.merged == 1 && r.conflicts.empty() && calls == 1 && lastBase == "root\n");
    CHECK(Get(b, "Main.okayscene") == "root\npc obj\nphone obj\n");
    CHECK(sa.Sync().ok && Get(a, "Main.okayscene") == "root\npc obj\nphone obj\n");
    // a real clash: both copies
    Put(a, "Main.okayscene", "ROOT\n");
    Put(b, "Main.okayscene", "Root\n");
    CHECK(sa.Sync().ok);
    r = sb.Sync();
    CHECK(r.ok && r.merged == 0 && r.conflicts.size() == 1 && Get(b, "Main.conflict-pc.okayscene") == "Root\n" && Get(b, "Main.okayscene") == "ROOT\n");
    // a text file is never merged, even with a hook
    Put(a, "notes.txt", "n");
    CHECK(sa.Sync().ok && sb.Sync().ok);
    Put(a, "notes.txt", "n phone");
    Put(b, "notes.txt", "n pc");
    CHECK(sa.Sync().ok);
    const int before = calls;
    r = sb.Sync();
    CHECK(calls == before && r.conflicts.size() == 1);
}

static void TestTestSessions() {
    RUN_SUITE("private test sessions");
    FakeCloud cloud;
    Device dev(cloud, 1), tester(cloud, 2), stranger(cloud, 3);
    const fs::path a = Dir("ts_a");
    auto s = Sync(dev, a, "pc");
    const std::string pid = s.CreateProject("Beta", nullptr);
    okay::TestSessions own(dev.db, dev.st);
    std::string err;
    CHECK(own.Publish(pid, "Beta 1", "friends", 48, &err).id == 0 && err.find("Sync the project once") == 0);   // nothing synced yet
    Put(a, "Assets/Scenes/Main.okayscene", "level 1\n");
    Put(a, "game.okayproj", "name=Beta\n");
    CHECK(s.Sync().ok);
    CHECK(own.Publish(pid, "x", "everyone", 48, &err).id == 0);
    CHECK(own.Publish(pid, "x", "code", 0, &err).id == 0);
    const okay::TestSession pub = own.Publish(pid, "Beta 1", "code", 48, &err);
    CHECK(pub.id == 1 && pub.code.size() == 8 && pub.revision == 1 && pub.expires > 0);
    bool sawPublish = false;
    for (const Request& q : dev.t.sent)
        sawPublish = sawPublish || (q.url == "https://backend.example.test/rest/v1/rpc/test_session_publish" &&
                                    q.body == "{\"p_project\":\"" + pid + "\",\"p_title\":\"Beta 1\",\"p_access\":\"code\",\"p_hours\":48}");
    CHECK(sawPublish);
    // the developer keeps working: the snapshot stays at revision 1
    Put(a, "Assets/Scenes/Main.okayscene", "level 2\n");
    CHECK(s.Sync().ok);

    okay::TestSessions t(tester.db, tester.st);
    CHECK(okay::TestSessions::NormalizeCode(" ab-cd ef12 ") == "ABCDEF12");
    CHECK(t.Join("short", &err).id == 0 && err.find("8 letters") != std::string::npos);
    CHECK(t.Join("ZZZZZZZZ", &err).id == 0 && err.find("isn't valid") != std::string::npos);
    CHECK(t.Files(pub.id).empty());   // not joined yet
    const okay::TestSession joined = t.Join(pub.code.substr(0, 4) + " " + pub.code.substr(4), &err);
    CHECK(joined.id == pub.id && joined.title == "Beta 1" && joined.ownerName == "alice");
    CHECK(t.Files(pub.id).size() == 2);
    const fs::path play = Dir("ts_play");
    std::size_t lastDone = 0;
    CHECK(t.Download(pub.id, play.u8string(), &err, [&](std::size_t done, std::size_t) { lastDone = done; }));
    CHECK(lastDone == 2 && Get(play, "Assets/Scenes/Main.okayscene") == "level 1\n");   // the snapshot, not the live project
    // feedback (the note goes through the text filter; the log does not)
    CHECK(!t.SendFeedback(pub.id, "", "", false, "Pixel", &err));
    CHECK(!t.SendFeedback(pub.id, "this is fucking broken", "", false, "Pixel", &err) && err == okay::textfilter::RefusalText());
    CHECK(t.SendFeedback(pub.id, "jump is floaty", std::string(70000, 'L') + "END", true, "Pixel", &err));
    CHECK(cloud.feedback.size() == 1 && cloud.feedback[0].log.size() == okay::TestSessions::kMaxLog &&
          cloud.feedback[0].log.substr(cloud.feedback[0].log.size() - 3) == "END" && cloud.feedback[0].crashed);
    const auto fb = own.Feedback(pub.id);
    CHECK(fb.size() == 1 && fb[0].note == "jump is floaty" && fb[0].crashed);
    // a stranger who never joined reads nothing and cannot send feedback
    okay::TestSessions x(stranger.db, stranger.st);
    CHECK(x.Files(pub.id).empty());
    CHECK(!x.SendFeedback(pub.id, "hi", "", false, "", &err) && err.find("haven't joined") != std::string::npos);
    CHECK(!x.Download(pub.id, Dir("ts_x").u8string(), &err));
    // invite answers in plain words; revoke ends it
    CHECK(!own.Invite(pub.id, "00000000-0000-0000-0000-000000000003", &err) && err == "You can invite only your friends.");
    CHECK(!t.Revoke(pub.id));
    CHECK(own.Revoke(pub.id));
    CHECK(t.Files(pub.id).empty());
    CHECK(!t.Download(pub.id, Dir("ts_late").u8string(), &err));
    CHECK(!t.SendFeedback(pub.id, "late", "", false, "", &err));
    // the list reader
    const auto list = okay::TestSessions::ParseSessions(
        R"([{"id":7,"project_id":"p","revision":3,"title":"T","code":"ABCDEFGH","access":"friends","created_at":"2026-12-01T00:00:00+00:00","expires_at":"2026-12-02T00:00:00+00:00","revoked_at":null},
            {"id":8,"revoked_at":"2026-12-01T01:00:00+00:00"},{"title":"no id"}])");
    CHECK(list.size() == 2 && list[0].id == 7 && !list[0].revoked && list[1].revoked && list[0].expires - list[0].created == 86400);
}

static void TestNotifications() {
    RUN_SUITE("server notifications into the one feed");
    okay::backend::RecordingTransport t;
    t.answer = [](const Request& r) {
        if (r.url.find("/rpc/notifications_mark_read") != std::string::npos) return Ok("2");
        return Ok(R"([{"id":12,"kind":"message","actor_name":"bob","payload":{"message_id":5,"count":3},"created_at":"2026-12-01T10:00:00.5+00:00","read_at":null},
                     {"id":11,"kind":"test_invite","actor_name":"alice@example.com","payload":{"session_id":4,"title":"Beta","code":"ABCDEFGH"},"created_at":"2026-12-01T09:00:00+00:00","read_at":"2026-12-01T09:30:00+00:00"},
                     {"id":10,"kind":"game_invite","actor_name":"carol","payload":{"title":"Space"},"created_at":"2026-12-01T08:00:00+00:00","read_at":null},
                     {"id":9,"kind":"test_feedback","actor_name":"dave","payload":{"title":"Beta","crashed":true},"created_at":"2026-12-01T07:00:00+00:00","read_at":null},
                     {"kind":"message"}])");
    };
    okay::backend::supabase::Database db(golden::kUrl, golden::kKey, t, golden::Tok(1));
    okay::Notifications n(db);
    bool reached = false;
    const auto rows = n.Fetch(500, &reached);
    CHECK(reached && rows.size() == 4);
    CHECK(t.sent.size() == 1 && t.sent[0].method == "GET" &&
          t.sent[0].url == "https://backend.example.test/rest/v1/notifications?select=id,kind,actor_name,payload,created_at,read_at&order=id.desc&limit=200");
    CHECK(rows[0].id == 12 && rows[0].count == 3 && !rows[0].read && rows[0].created == 1796119200);
    CHECK(rows[1].read && rows[1].code == "ABCDEFGH" && rows[1].sessionId == 4 && rows[1].actorName == "alice");   // never an email
    CHECK(okay::Notifications::Text(rows[0]).second == "bob sent you 3 messages.");
    CHECK(okay::Notifications::Text(rows[1]).second == "alice invited you to test Beta. Code: ABCDEFGH");
    CHECK(okay::Notifications::Text(rows[2]).second == "carol invited you to play Space.");
    CHECK(okay::Notifications::Text(rows[3]).first == "Crash report");
    CHECK(n.MarkRead({12, 10}));
    CHECK(t.sent.back().url == "https://backend.example.test/rest/v1/rpc/notifications_mark_read" && t.sent.back().body == "{\"p_ids\":[12,10]}");
    CHECK(n.MarkAllRead() && t.sent.back().body == "{\"p_ids\":null}");
    CHECK(n.MarkRead({}));   // nothing to send
    // into the one feed
    okay::feed::Feed feed;
    for (const auto& row : rows) {
        const auto text = okay::Notifications::Text(row);
        feed.AddServer(row.id, row.kind, text.first, text.second, row.read, -1, 1000, (long)row.created);
    }
    CHECK(feed.items.size() == 4 && feed.Unread() == 3);
    CHECK(feed.items[0].kind == okay::feed::TestSession && feed.items[0].key == "srv:9");   // (each new one lands on top)
    CHECK(okay::feed::ServerIdOf("srv:12") == 12 && okay::feed::ServerIdOf("dyn:12") == 0 && okay::feed::ServerIdOf("srv:1x") == 0);
    feed.MarkRead("srv:12");
    feed.Clear("srv:10");
    const auto toMark = feed.ServerIdsReadHere({12, 10, 9});
    CHECK(toMark.size() == 2 && toMark[0] == 12 && toMark[1] == 10);
    // a folded message row with a new count is new again; a cleared text never comes back
    CHECK(feed.AddServer(12, "message", "New message", "bob sent you 4 messages.", false, -1, 2000, 1764583300) == false);
    CHECK(feed.Unread() == 2);
    CHECK(!feed.AddServer(10, "game_invite", "Game invite", "carol invited you to play Space.", false, -1, 2000, 0));
    CHECK(feed.items.size() == 3);
    // the feed file keeps them like any other
    okay::feed::Feed back;
    back.FromText(feed.ToText(), 3000, 1764583400);
    CHECK(back.items.size() == 3 && back.Unread() == feed.Unread());
}

static void TestTextFilter() {
    RUN_SUITE("text filter");
    okay::textfilter::Filter f;
    for (const char* bad : {"fuck", "FUCK you", "what the f u c k", "f.u.c.k", "fuuuuck", "motherfucker", "n1gg3r", "you sluts",
                            "F4GG0T", "go away, retard", "c u n t", "$lut", "dildos", "raping"})
        CHECK(!f.Allowed(bad));
    for (const char* good : {"", "Scunthorpe", "the cockpit", "a raccoon", "analysis", "Niger and Nigeria", "assassin", "class",
                             "grapes", "my therapist", "Dickens", "Hello there, nice level!", "spice", "cocktail", "a b c d"})
        CHECK(f.Allowed(good));
    CHECK(f.Check("you dyke").term == "dyke");
    // the player's own words
    CHECK(!f.AddWord("x"));
    CHECK(f.AddWord("Grumble"));
    CHECK(!f.AddWord("grumble"));
    CHECK(!f.Allowed("no GRUMBLES here") && f.Allowed("grumpy"));
    const fs::path list = Dir("filter") / "blocked_words.txt";
    CHECK(f.SaveUserList(list.u8string()));
    okay::textfilter::Filter g;
    CHECK(g.LoadUserList(list.u8string()) && !g.Allowed("grumble") && g.UserWords().size() == 1);
    CHECK(g.RemoveWord("GRUMBLE") && g.Allowed("grumble") && !g.RemoveWord("fuck"));
    CHECK(!g.LoadUserList((Dir("filter2") / "none.txt").u8string()));
}

static void TestFilterAppliedAndAvatars() {
    RUN_SUITE("filter applied before posting; avatars on our own server");
    const fs::path dir = Dir("acct");
    golden::Fake fake;
    auto acct = golden::SignedInAccount<okay::account::AccountService>(dir, fake, "alice");
    okay::Messages msgs(*acct);
    CHECK(!msgs.Send("00000000-0000-0000-0000-000000000002", "you f a g g o t"));
    CHECK(msgs.LastSendError() == okay::textfilter::RefusalText());
    CHECK(!msgs.SendGroup(3, "nigga"));
    CHECK(!msgs.Edit(5, "cunt"));
    okay::Friends friends(*acct);
    CHECK(!friends.SetBio("whore"));
    CHECK(!friends.SetDisplayName("FuckFace"));
    okay::Workshop shop(*acct);
    std::string err;
    CHECK(!shop.Publish("Cock fight", "x", "game", "", &err) && err == okay::textfilter::RefusalText());
    CHECK(!shop.SubmitReview(3, 5, "porn", &err));
    CHECK(fake.log.empty());   // nothing was sent for any of them

    // avatars
    const std::string srv = "https://backend.example.test";
    CHECK(okay::Friends::IsOwnAvatarUrl(srv + "/", srv + "/storage/v1/object/public/avatars/u1/avatar-ab.png"));
    CHECK(!okay::Friends::IsOwnAvatarUrl(srv, srv + "/storage/v1/object/public/workshop/u1/a.png"));
    CHECK(!okay::Friends::IsOwnAvatarUrl(srv, "https://example.com/storage/v1/object/public/avatars/u1/a.png"));
    CHECK(!okay::Friends::IsOwnAvatarUrl(srv, srv + "/storage/v1/object/public/avatars/../chat/x.png"));
    CHECK(okay::Workshop::IsOwnStorageUrl(srv, srv + "/storage/v1/object/public/workshop/u1/a.zip"));   // unchanged behaviour
    CHECK(okay::Friends::AvatarContentType("me.PNG") == "image/png" && okay::Friends::AvatarContentType("a.jpeg") == "image/jpeg" &&
          okay::Friends::AvatarContentType("a.webp") == "image/webp" && okay::Friends::AvatarContentType("a.gif").empty());
    const fs::path pic = dir / "me.png";
    Put(dir, "me.png", "\x89PNG fake picture");
    Put(dir, "big.png", std::string(1024 * 1024 + 1, 'x'));
    Put(dir, "anim.gif", "GIF89a");
    CHECK(friends.UploadAvatar((dir / "big.png").u8string(), &err).empty() && err.find("1 MB") != std::string::npos);
    CHECK(friends.UploadAvatar((dir / "anim.gif").u8string(), &err).empty() && err.find("PNG, JPEG or WebP") != std::string::npos);
    CHECK(fake.log.empty());
    // my profile (the old avatar is our own), the upload, the profile change, the old picture removed
    const std::string old = srv + "/storage/v1/object/public/avatars/u1/avatar-old.png";
    fake.queue = {golden::Http(200, "[{\"id\":\"u1\"}]"), golden::Http(200, "[{\"username\":\"alice\",\"avatar_url\":\"" + old + "\"}]"),
                  golden::Http(200, "{\"Key\":\"avatars/u1/x.png\"}"), golden::Http(204, ""), golden::Http(200, "[]")};
    std::vector<okay::backend::Request> seen;
    acct->ObserveRequestsForTest([&seen](const okay::backend::Request& r) { seen.push_back(r); });
    const std::string url = friends.UploadAvatar(pic.u8string(), &err);
    CHECK(okay::Friends::IsOwnAvatarUrl(srv, url) && url.rfind(srv + "/storage/v1/object/public/avatars/u1/avatar-", 0) == 0);
    bool upload = false, patch = false, removed = false;
    for (const auto& r : seen) {
        if (r.method == "POST" && r.url.find("/storage/v1/object/avatars/u1/avatar-") != std::string::npos)
            upload = r.bodyFile == pic.u8string() && r.headers.back() == "Content-Type: image/png";
        if (r.method == "PATCH" && r.url.find("/rest/v1/profiles?id=eq.u1") != std::string::npos) patch = r.body == "{\"avatar_url\":\"" + url + "\"}";
        if (r.method == "DELETE" && r.url == srv + "/storage/v1/object/avatars/u1/avatar-old.png") removed = true;
    }
    CHECK(upload);
    CHECK(patch);
    CHECK(removed);
}

static void TestWorkshopPlatforms() {
    RUN_SUITE("workshop platforms");
    const std::string srv = "https://backend.example.test";
    const std::string row = R"({"id":3,"author":"u1","author_name":"alice","title":"Phone game","kind":"game","storage_path":")" + srv +
        R"(/storage/v1/object/public/workshop/u1/g.zip","platforms":["windows","android","switch"],"package_kind":"data"})";
    const std::string old = R"({"id":4,"title":"Old game","kind":"game","storage_path":")" + srv + R"(/storage/v1/object/public/workshop/u1/g.exe"})";
    const auto items = okay::Workshop::ParseItems("[" + row + "," + old + "]", srv, true);
    CHECK(items.size() == 2);
    CHECK(items[0].platforms.size() == 2 && items[0].packageKind == "data");   // an unknown platform word is dropped
    CHECK(items[1].platforms.size() == 1 && items[1].platforms[0] == "windows" && items[1].packageKind == "windows_exe");
    CHECK(okay::Workshop::RunsOn(items[0], "android") && okay::Workshop::RunsOn(items[0], "windows"));
    CHECK(!okay::Workshop::RunsOn(items[0], "ios") && !okay::Workshop::RunsOn(items[0], "switch"));
    CHECK(!okay::Workshop::RunsOn(items[1], "android") && okay::Workshop::RunsOn(items[1], "windows"));
    okay::WorkshopItem exe = items[0];
    exe.url = srv + "/storage/v1/object/public/workshop/u1/Game.EXE";
    CHECK(!okay::Workshop::RunsOn(exe, "android"));
    std::string why;
    CHECK(okay::Workshop::PlatformFields({"windows", "android"}, "data", "x.zip", &why) == ",\"platforms\":[\"windows\",\"android\"],\"package_kind\":\"data\"");
    CHECK(okay::Workshop::PlatformFields({"android"}, "windows_exe", "x.zip", &why).empty() && why.find("data-folder") != std::string::npos);
    CHECK(okay::Workshop::PlatformFields({"ios"}, "data", "game.exe", &why).empty());
    CHECK(okay::Workshop::PlatformFields({}, "data", "", &why).empty());
    CHECK(okay::Workshop::PlatformFields({"switch"}, "data", "", &why).empty());
    // ListFor sends the platform filter and drops anything the phone cannot run
    const fs::path dir = Dir("shop");
    golden::Fake fake;
    auto acct = golden::SignedInAccount<okay::account::AccountService>(dir, fake, "alice");
    okay::Workshop shop(*acct);
    fake.queue = {golden::Http(200, "[" + row + "," + old + "]")};
    bool reached = false;
    const auto list = shop.ListFor("android", &reached);
    CHECK(reached && list.size() == 1 && list[0].id == 3);
    CHECK(fake.log.find("&kind=eq.game&platforms=cs.%7Bandroid%7D&order=featured.desc,created_at.desc") != std::string::npos);
    CHECK(shop.ListFor("switch", &reached).empty() && !reached);
}


static void TestConflictChoicesAndCodes() {
    RUN_SUITE("conflict copies settled by the person, progress, share codes and links, file bodies for a platform's HTTP");
    CHECK(ps::OriginalOfConflict("Assets/notes.conflict-phone-3fa2.txt") == "Assets/notes.txt");
    CHECK(ps::OriginalOfConflict("Main.conflict-pc.okayscene") == "Main.okayscene");
    CHECK(ps::OriginalOfConflict("README.conflict-pc") == "README");
    CHECK(ps::OriginalOfConflict(ps::ConflictName("a.b/readme", "x")) == "a.b/readme");
    CHECK(ps::OriginalOfConflict("Assets/notes.txt").empty() && ps::OriginalOfConflict(".conflict-x").empty() &&
          ps::OriginalOfConflict("a.conflict-.txt").empty());

    FakeCloud cloud;
    Device phone(cloud, 1), pc(cloud, 1);
    const fs::path a = Dir("cf_a"), b = Dir("cf_b");
    Put(a, "notes.txt", "notes\n");
    Put(a, "story.txt", "story\n");
    Put(a, "keep.txt", "keep\n");
    std::vector<std::string> ticks;
    ps::Options o;
    o.deviceName = "phone";
    o.progress = [&](int done, int total, const std::string& path) { ticks.push_back(std::to_string(done) + "/" + std::to_string(total) + path); };
    ps::ProjectSync sa(a, phone.db, phone.st, "u1", o);
    CHECK(sa.SyncedRevision() == 0 && !sa.HasQueue());
    const std::string pid = sa.CreateProject("Notes");
    CHECK(sa.Sync().ok);
    CHECK(ticks.size() == 3 && ticks.back().rfind("3/3", 0) == 0);   // one tick per file sent
    CHECK(sa.SyncedRevision() == 1);
    auto sb = Sync(pc, b, "pc");
    CHECK(sb.Link(pid) && sb.Sync().ok);
    for (const char* f : {"notes.txt", "story.txt", "keep.txt"}) { Put(a, f, std::string("phone ") + f); Put(b, f, std::string("pc ") + f); }
    CHECK(sb.Sync().ok);
    const ps::Report r = sa.Sync();
    CHECK(r.ok && r.conflicts.size() == 3);
    std::vector<std::string> copies = sa.ConflictCopies();
    CHECK(copies.size() == 3);
    auto copyOf = [&](const std::string& f) { for (const auto& c : copies) if (ps::OriginalOfConflict(c) == f) return c; return std::string(); };
    std::string err;
    CHECK(!sa.ResolveConflict("notes.txt", 1, &err) && !err.empty());
    CHECK(!sa.ResolveConflict(copyOf("notes.txt"), 5, &err));
    // keep the other: the copy goes to the trash
    CHECK(sa.ResolveConflict(copyOf("notes.txt"), 0));
    CHECK(Get(a, "notes.txt") == "pc notes.txt" && !Has(a, copyOf("notes.txt")));
    // keep mine: the copy takes the real name, the other version goes to the trash
    CHECK(sa.ResolveConflict(copyOf("story.txt"), 1));
    CHECK(Get(a, "story.txt") == "phone story.txt" && !Has(a, copyOf("story.txt")));
    // keep both: a plain file beside it
    CHECK(sa.ResolveConflict(copyOf("keep.txt"), 2));
    CHECK(Get(a, "keep.txt") == "pc keep.txt" && Get(a, "keep-phone.txt") == "phone keep.txt");
    CHECK(sa.ConflictCopies().empty());
    int trashed = 0;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(a / ".okaysync" / "trash", ec), end; !ec && it != end; it.increment(ec))
        if (it->is_regular_file()) ++trashed;
    CHECK(trashed == 2);   // nothing deleted
    CHECK(sa.Sync().ok && sb.Sync().ok);
    CHECK(Get(b, "story.txt") == "phone story.txt" && Get(b, "keep-phone.txt") == "phone keep.txt");
    // offline: the queue is there until a sync gets through
    Put(a, "late.txt", "x");
    cloud.online = false;
    CHECK(sa.Sync().offline && sa.HasQueue());
    cloud.online = true;
    CHECK(sa.Sync().ok && !sa.HasQueue());

    // program files: by name and by their first bytes; a phone's sync and a shared game's download leave them out
    CHECK(ps::IsNativeCode("Plugins/speed.DLL") && ps::IsNativeCode("lib/libfoo.so.1") && ps::IsNativeCode("Game.app/Info.plist"));
    for (const char* n : {"a.so", "a.dylib", "a.exe", "a.bat", "a.cmd", "a.sh", "a.ipa", "a.apk", "a.jar", "classes.dex"}) CHECK(ps::IsNativeCode(n));
    CHECK(!ps::IsNativeCode("Assets/Scenes/Main.okayscene") && !ps::IsNativeCode("Scripts/run.lua") && !ps::IsNativeCode("notes.txt"));
    CHECK(ps::IsNativeCode("x.bin", std::string("\x7F" "ELF", 4)) && ps::IsNativeCode("x.bin", "dex\n035"));
    CHECK(ps::IsNativeCode("x.bin", std::string("\xCF\xFA\xED\xFE", 4)) && ps::IsNativeCode("x.bin", std::string("\xCA\xFE\xBA\xBE", 4)));
    CHECK(ps::IsNativeCode("x.bin", "MZ" + std::string(62, 'x')) && !ps::IsNativeCode("x.txt", "MZ short"));
    Put(a, "Plugins/speed.dll", "MZ");
    Put(a, "Assets/tool.bin", std::string("\x7F" "ELF") + std::string(60, '\0'));
    std::vector<std::string> native = sa.NativeFiles();
    CHECK(native.size() == 2);
    CHECK(sa.Sync().ok);   // a PC backs them up
    ps::Options phoneOpt;
    phoneOpt.deviceName = "phone2";
    phoneOpt.skipNativeDownloads = true;
    const fs::path c = Dir("cf_c");
    ps::ProjectSync sc(c, pc.db, pc.st, "u1", phoneOpt);
    CHECK(sc.Link(pid));
    const ps::Report pr = sc.Sync();
    CHECK(pr.ok && !Has(c, "Plugins/speed.dll") && !Has(c, "Assets/tool.bin") && Has(c, "notes.txt") && pr.skipped.size() == 2);
    CHECK(sc.Sync().ok && !Has(c, "Plugins/speed.dll"));   // and not on the next sync either; nothing is removed from the cloud
    CHECK(cloud.projects[pid].files.count("Plugins/speed.dll") && !cloud.projects[pid].files["Plugins/speed.dll"].deleted);

    // codes and links
    CHECK(okay::TestSessions::Link("abcd-2345") == "okay://play?code=ABCD2345");
    CHECK(okay::TestSessions::CodeFromText(" abcd 2345 ") == "ABCD2345");
    CHECK(okay::TestSessions::CodeFromText("okay://play?code=ABCD2345") == "ABCD2345");
    CHECK(okay::TestSessions::CodeFromText("okay://play?from=chat&code=abcd2345&x=1") == "ABCD2345");
    CHECK(okay::TestSessions::CodeFromText("okay://play?nocode").empty());
    CHECK(okay::TestSessions::CodeFromText("https://example.com/play?code=ABCD2345").empty());
    CHECK(okay::TestSessions::CodeFromText("ABCD234").empty() && okay::TestSessions::CodeFromText("ABCD23450").empty());
    CHECK(okay::TestSessions::CodeFromText("ABCD0OI1").empty());   // never in a code
    const auto rows = okay::TestSessions::ParseSessions(R"([{"id":3,"owner":"u2","code":"ABCD2345","title":"T","revoked_at":null}])");
    CHECK(rows.size() == 1 && rows[0].ownerId == "u2" && !rows[0].revoked);

    // a platform's own HTTP (SetTransport, the C interface, the browser) gets an upload's bytes; a test function does not
    const fs::path file = Dir("hook") / "body.bin";
    Put(file.parent_path(), "body.bin", std::string("a\0b", 3));
    okay::backend::HookTransport h;
    std::string seen = "unset";
    h.SetHook([&](const std::string&, const std::string&, const std::vector<std::string>&, const std::string& body) {
        seen = body;
        okay::http::Result res;
        res.reached = true;
        res.status = 200;
        return res;
    }, /*fileBodies=*/true);
    Request up;
    up.method = "POST";
    up.url = "https://backend.example.test/storage/v1/object/projects/x";
    up.bodyFile = file.u8string();
    CHECK(h.Send(up).ok && seen == std::string("a\0b", 3));
    h.SetHook([&](const std::string&, const std::string&, const std::vector<std::string>&, const std::string& body) {
        seen = body;
        okay::http::Result res;
        res.reached = true;
        res.status = 200;
        return res;
    });
    CHECK(h.Send(up).ok && seen.empty());
    up.bodyFile = (Dir("hook") / "missing.bin").u8string();
    h.SetHook([&](const std::string&, const std::string&, const std::vector<std::string>&, const std::string&) { return okay::http::Result(); }, true);
    CHECK(!h.Send(up).reached);
}

static void TestHelpers() {
    RUN_SUITE("shared helpers");
    using okay::account::detail::ParseIsoUtc;
    CHECK(ParseIsoUtc("1970-01-01T00:00:00") == 0);
    CHECK(ParseIsoUtc("2000-03-01T00:00:00+00:00") == 951868800);
    CHECK(ParseIsoUtc("2024-02-29T23:59:59Z") == 1709251199);
    CHECK(ParseIsoUtc("2026-12-01 10:00:00.123+00") == 1796119200);
    CHECK(ParseIsoUtc("garbage") == 0 && ParseIsoUtc("2026-13-01T00:00:00") == 0 && ParseIsoUtc("") == 0);
    // the private read route
    okay::backend::RecordingTransport t;
    t.answer = [](const Request&) { return Ok("bytes"); };
    okay::backend::supabase::Storage st(golden::kUrl, golden::kKey, t, golden::Tok(1));
    CHECK(st.Read("projects", "u1/p/abc").body == "bytes");
    CHECK(t.sent[0].method == "GET" && t.sent[0].url == "https://backend.example.test/storage/v1/object/authenticated/projects/u1/p/abc");
    // projects list
    t.answer = [](const Request&) { return Ok(R"([{"id":"p1","name":"A","revision":4,"updated_at":"2026-12-01T10:00:00+00:00"},{"name":"no id"}])"); };
    okay::backend::supabase::Database db(golden::kUrl, golden::kKey, t, golden::Tok(1));
    bool reached = false;
    const auto projects = ps::ListProjects(db, &reached);
    CHECK(reached && projects.size() == 1 && projects[0].revision == 4 && projects[0].updated == 1796119200);
    CHECK(t.sent.back().url == "https://backend.example.test/rest/v1/cloud_projects?select=id,name,revision,updated_at&order=updated_at.desc");
    // a write outside the folder is refused
    const fs::path root = Dir("inside");
    CHECK(!ps::WriteInside(root, "../escape.txt", "x") && !ps::WriteInside(root, "/abs", "x") && ps::WriteInside(root, "a/b.txt", "x"));
    CHECK(Get(root, "a/b.txt") == "x");
}

// The launcher's "Back up to my account" and the app's "Back up now" share these (okay/Platform/ProjectSync.hpp).
static void TestBackUpHelpers() {
    RUN_SUITE("back up: link and sync, words, device name");
    FakeCloud cloud;
    Device pc(cloud, 1);
    const fs::path a = Dir("backup_a");
    Put(a, "Assets/Scenes/Main.okayscene", "scene\n");
    auto s = Sync(pc, a, "pc");
    CHECK(s.LinkedProject().empty());
    ps::Report r = s.LinkAndSync("");   // the first time: a cloud project is made (named "Project" when no name is given)
    CHECK(r.ok && r.uploaded == 1 && !s.LinkedProject().empty());
    CHECK(cloud.projects.size() == 1 && cloud.projects.begin()->second.name == "Project");
    CHECK(ps::ReportWords(r) == "Synced: 1 file backed up.");
    const std::string pid = s.LinkedProject();
    r = s.LinkAndSync("Another name");   // linked already: no second project
    CHECK(r.ok && s.LinkedProject() == pid && cloud.projects.size() == 1 && ps::ReportWords(r) == "Up to date.");
    ps::Report bad; bad.error = "Sign in to sync.";
    CHECK(ps::ReportWords(bad) == "Sign in to sync.");
    ps::Report many; many.ok = true; many.uploaded = 2; many.downloaded = 1; many.conflicts = {"x.conflict-pc.png"}; many.skipped = {"big.bin", "b2"};
    CHECK(ps::ReportWords(many) == "Synced: 2 files backed up, 1 file brought down. 1 file was changed on two devices: both copies are kept, "
                                   "choose which to keep. 2 files were left out (too big or a name the server can't store).");
    const fs::path data = Dir("backup_data");
    const std::string w = ps::CloudDeviceName(data);
    CHECK(w.size() == 7 && w.rfind("pc-", 0) == 0 && ps::CloudDeviceName(data) == w);   // made once, then kept (cloud_device.txt)
}

int main() {
    g_tmp = fs::temp_directory_path() / ("okay_mobile_backend_test_" + okay::account::detail::RandomHex(4));
    fs::create_directories(g_tmp);
    TestPlan();
    TestSyncTwoDevices();
    TestBackUpHelpers();
    TestOfflineAndResume();
    TestStaleAndBadDownloads();
    TestSceneMerge();
    TestTestSessions();
    TestNotifications();
    TestTextFilter();
    TestFilterAppliedAndAvatars();
    TestWorkshopPlatforms();
    TestConflictChoicesAndCodes();
    TestHelpers();
    std::error_code ec;
    fs::remove_all(g_tmp, ec);
    TEST_MAIN_RESULT();
}
