#pragma once
// Private test sessions: a developer shares one revision of a cloud project (okay/Platform/ProjectSync.hpp) with testers, who
// join with a short code, download that exact snapshot, play it and send feedback with an optional log or crash text
// (docs/sql/test_sessions.sql is the server side and its rules: testers read only the snapshot, only while the session is
// neither revoked nor expired).
//
// Requests go through OkayBackend (Database for the tables and functions, Storage for the snapshot's files), so tests answer
// from a fake transport and the account service's Db() / Storage() carry the signed-in token. Header-only, no <mutex>/<thread>
// (CLAUDE.md rule 21a). Our own code, written from the tables it uses and PostgREST's documented RPC interface.
#include "okay/Platform/ProjectSync.hpp"   // FetchVerified, WriteInside (one way to read and write a stored content)
#include "okay/Platform/TextFilter.hpp"    // the note a tester writes is checked like any other text people post

#include <functional>
#include <string>
#include <vector>

namespace okay {

struct TestSession {
    long long   id = 0;
    std::string projectId;
    long long   revision = 0;
    std::string title, code;
    std::string access;        ///< "friends" (friends and people invited) or "code" (anyone with the code)
    long long   created = 0, expires = 0;   ///< unix seconds
    bool        revoked = false;
    std::string ownerName;     ///< filled by Join
    std::string ownerId;       ///< the sharing account's id (List; for report and block)
};

struct TestFile {
    std::string path, sha256, objectPath;
    std::uint64_t size = 0;
};

struct TestFeedback {
    long long   id = 0, sessionId = 0;
    std::string note, log, device;
    bool        crashed = false;
    long long   created = 0;
};

class TestSessions {
public:
    static constexpr std::size_t kMaxNote = 4000, kMaxLog = 65536;

    TestSessions(okay::backend::Database& db, okay::backend::Storage& storage) : db_(db), st_(storage) {}

    // ---- the developer ----------------------------------------------------------------------------------------------------
    /// Share the project's current revision. `access` "friends" or "code"; `hours` 1..720. id 0 with *err on failure.
    TestSession Publish(const std::string& projectId, const std::string& title, const std::string& access, int hours,
                        std::string* err = nullptr) {
        TestSession s;
        if (access != "friends" && access != "code") { if (err) *err = "Choose who may join: friends, or anyone with the code."; return s; }
        if (hours < 1 || hours > 720) { if (err) *err = "A test session lasts 1 hour to 30 days."; return s; }
        if (!textfilter::Default().Allowed(title)) { if (err) *err = textfilter::RefusalText(); return s; }
        const auto r = db_.Rpc("test_session_publish", "{\"p_project\":" + okay::json::Quoted(projectId) + ",\"p_title\":" +
                               okay::json::Quoted(title) + ",\"p_access\":" + okay::json::Quoted(access) + ",\"p_hours\":" + std::to_string(hours) + "}");
        okay::json::Value v;
        std::uint64_t n = 0;
        if (!r.ok || !okay::json::Parse(r.body, v) || !v.Get("id") || !v.Get("id")->AsIndex(n)) {
            if (err) *err = Why(r, "The server refused the test session.");
            return s;
        }
        s.id = (long long)n;
        s.projectId = projectId;
        s.title = title;
        s.access = access;
        s.code = Str(v, "code");
        if (const auto* rv = v.Get("revision"); rv && rv->AsIndex(n)) s.revision = (long long)n;
        s.expires = okay::account::detail::ParseIsoUtc(Str(v, "expires_at"));
        return s;
    }
    /// Stop a session now: testers lose access to its files at once.
    bool Revoke(long long sessionId) {
        const auto r = db_.Rpc("test_session_revoke", "{\"p_session\":" + std::to_string(sessionId) + "}");
        return r.ok && r.body.find("true") != std::string::npos;
    }
    /// Invite a friend (they get a notification with the code).
    bool Invite(long long sessionId, const std::string& userId, std::string* err = nullptr) {
        const auto r = db_.Rpc("test_session_invite", "{\"p_session\":" + std::to_string(sessionId) + ",\"p_user\":" + okay::json::Quoted(userId) + "}");
        if (!r.ok && err) *err = Why(r, "The invite could not be sent.");
        return r.ok;
    }
    /// The sessions I can see (mine, and those I was invited to or joined), newest first.
    std::vector<TestSession> List(bool* reached = nullptr) {
        const auto r = db_.From("test_sessions").Select("id,owner,project_id,revision,title,code,access,created_at,expires_at,revoked_at")
                           .Order("created_at", true).Get();
        if (reached) *reached = r.ok;
        return r.ok ? ParseSessions(r.body) : std::vector<TestSession>();
    }
    /// The feedback on one of my sessions (or what I sent), oldest first.
    std::vector<TestFeedback> Feedback(long long sessionId, bool* reached = nullptr) {
        std::vector<TestFeedback> out;
        const auto r = db_.From("test_feedback").Select("id,session_id,note,log,crashed,device,created_at")
                           .Eq("session_id", std::to_string(sessionId)).Order("id").Get();
        if (reached) *reached = r.ok;
        okay::json::Value v;
        if (!r.ok || !okay::json::Parse(r.body, v) || !v.IsArray()) return out;
        for (const auto& row : v.array) {
            TestFeedback f;
            std::uint64_t n = 0;
            if (const auto* id = row.Get("id"); !id || !id->AsIndex(n)) continue;
            f.id = (long long)n;
            if (const auto* s = row.Get("session_id"); s && s->AsIndex(n)) f.sessionId = (long long)n;
            f.note = Str(row, "note");
            f.log = Str(row, "log");
            f.device = Str(row, "device");
            if (const auto* c = row.Get("crashed"); c && c->IsBool()) f.crashed = c->boolean;
            f.created = okay::account::detail::ParseIsoUtc(Str(row, "created_at"));
            out.push_back(f);
        }
        return out;
    }

    // ---- the tester -------------------------------------------------------------------------------------------------------
    /// "ab cd-ef gh" -> "ABCDEFGH": letters and digits only, upper case (pure).
    static std::string NormalizeCode(const std::string& code) {
        std::string o;
        for (char c : code) {
            if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
            if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) o += c;
        }
        return o;
    }
    /// The link that opens a code in the app: "okay://play?code=ABCD2345" (pure).
    static std::string Link(const std::string& code) { return "okay://play?code=" + NormalizeCode(code); }
    /// The code in what a person typed or tapped: a code ("abcd-2345"), or a link ("okay://play?code=ABCD2345", also with
    /// other parameters around it). "" when there is no 8-character code in it (pure).
    static std::string CodeFromText(const std::string& text) {
        std::string t = okay::str::Trim(text);
        if (t.rfind("okay://play", 0) == 0) {
            const std::size_t q = t.find("code=");
            if (q == std::string::npos) return {};
            std::size_t end = t.find('&', q);
            t = t.substr(q + 5, end == std::string::npos ? std::string::npos : end - q - 5);
        } else if (t.find("://") != std::string::npos) {
            return {};
        }
        const std::string c = NormalizeCode(t);
        if (c.size() != 8) return {};
        for (char ch : c) if (ch == '0' || ch == '1' || ch == 'I' || ch == 'O') return {};   // never in a code
        return c;
    }
    /// Join with a code. id 0 with *err when the code is wrong, expired, revoked or not for me (the server gives one answer
    /// for all of them, so a code cannot be probed).
    TestSession Join(const std::string& code, std::string* err = nullptr) {
        TestSession s;
        const std::string c = NormalizeCode(code);
        if (c.size() != 8) { if (err) *err = "A test code has 8 letters and digits."; return s; }
        const auto r = db_.Rpc("test_session_join", "{\"p_code\":" + okay::json::Quoted(c) + "}");
        okay::json::Value v;
        std::uint64_t n = 0;
        if (!r.ok || !okay::json::Parse(r.body, v) || !v.IsObject() || !v.Get("id") || !v.Get("id")->AsIndex(n)) {
            if (err) *err = !r.reached ? "Couldn't reach the server." : r.ok ? "That code isn't valid, or the test has ended."
                          : Why(r, "That code isn't valid, or the test has ended.");
            return s;
        }
        s.id = (long long)n;
        s.code = c;
        s.title = Str(v, "title");
        s.ownerName = okay::account::PublicName(Str(v, "owner_name"));
        if (const auto* rv = v.Get("revision"); rv && rv->AsIndex(n)) s.revision = (long long)n;
        s.expires = okay::account::detail::ParseIsoUtc(Str(v, "expires_at"));
        return s;
    }
    /// The snapshot's file list (empty when the session is over or not mine to read).
    std::vector<TestFile> Files(long long sessionId, bool* reached = nullptr) {
        std::vector<TestFile> out;
        const auto r = db_.From("test_session_files").Select("path,sha256,size,object_path")
                           .Eq("session_id", std::to_string(sessionId)).Order("path").Get();
        if (reached) *reached = r.ok;
        okay::json::Value v;
        if (!r.ok || !okay::json::Parse(r.body, v) || !v.IsArray()) return out;
        for (const auto& row : v.array) {
            TestFile f;
            f.path = Str(row, "path");
            f.sha256 = Str(row, "sha256");
            f.objectPath = Str(row, "object_path");
            std::uint64_t n = 0;
            if (const auto* s = row.Get("size"); s && s->AsIndex(n)) f.size = n;
            if (!f.path.empty() && !f.sha256.empty() && !f.objectPath.empty()) out.push_back(f);
        }
        return out;
    }
    /// Download the snapshot into `dest` (made if missing). Every file is checked against its SHA-256 before it is written,
    /// and no path may leave `dest`. `progress(done, total)` after each file. False with *err at the first failure.
    /// Program files (okay::projectsync::IsNativeCode, by name or first bytes) are never written: they are left out and named
    /// in `skipped` (optional).
    bool Download(long long sessionId, const std::string& dest, std::string* err = nullptr,
                  const std::function<void(std::size_t, std::size_t)>& progress = {}, std::vector<std::string>* skipped = nullptr) {
        bool reached = false;
        const std::vector<TestFile> files = Files(sessionId, &reached);
        if (!reached) { if (err) *err = "Couldn't read the test's file list."; return false; }
        if (files.empty()) { if (err) *err = "The test has no files, or it has ended."; return false; }
        const std::filesystem::path root = std::filesystem::u8path(dest);
        for (std::size_t i = 0; i < files.size(); ++i) {
            std::string bytes, why;
            if (okay::projectsync::IsNativeCode(files[i].path)) {
                if (skipped) skipped->push_back(files[i].path);
                if (progress) progress(i + 1, files.size());
                continue;
            }
            if (!okay::projectsync::FetchVerified(st_, files[i].objectPath, files[i].sha256, bytes, &why)) {
                if (err) *err = files[i].path + ": " + why;
                return false;
            }
            if (okay::projectsync::IsNativeCode(files[i].path, bytes.substr(0, 64))) {
                if (skipped) skipped->push_back(files[i].path);
                if (progress) progress(i + 1, files.size());
                continue;
            }
            if (!okay::projectsync::WriteInside(root, files[i].path, bytes)) { if (err) *err = files[i].path + ": could not be written"; return false; }
            if (progress) progress(i + 1, files.size());
        }
        return true;
    }
    /// Send feedback: a note, and optionally a log or crash text (its last kMaxLog characters are kept). The note is checked
    /// by the text filter; the log is not (it is the program's own text).
    bool SendFeedback(long long sessionId, const std::string& note, const std::string& log, bool crashed,
                      const std::string& device, std::string* err = nullptr) {
        if (note.empty() && log.empty() && !crashed) { if (err) *err = "Write a note or attach a log."; return false; }
        if (note.size() > kMaxNote) { if (err) *err = "The note is too long (4000 characters at most)."; return false; }
        if (!textfilter::Default().Allowed(note)) { if (err) *err = textfilter::RefusalText(); return false; }
        const std::string tail = log.size() > kMaxLog ? log.substr(log.size() - kMaxLog) : log;
        const auto r = db_.From("test_feedback").Returning(okay::backend::Return::Minimal)
                           .Insert("{\"session_id\":" + std::to_string(sessionId) + ",\"note\":" + okay::json::Quoted(note) +
                                   ",\"log\":" + okay::json::Quoted(tail) + ",\"crashed\":" + (crashed ? "true" : "false") +
                                   ",\"device\":" + okay::json::Quoted(device.substr(0, 120)) + "}");
        if (!r.ok && err) *err = Why(r, "The test has ended, or you haven't joined it.");
        return r.ok;
    }

    /// Rows of test_sessions (pure, for tests).
    static std::vector<TestSession> ParseSessions(const std::string& body) {
        std::vector<TestSession> out;
        okay::json::Value v;
        if (!okay::json::Parse(body, v) || !v.IsArray()) return out;
        for (const auto& row : v.array) {
            TestSession s;
            std::uint64_t n = 0;
            if (const auto* id = row.Get("id"); !id || !id->AsIndex(n)) continue;
            s.id = (long long)n;
            s.projectId = Str(row, "project_id");
            if (const auto* rv = row.Get("revision"); rv && rv->AsIndex(n)) s.revision = (long long)n;
            s.title = Str(row, "title");
            s.code = Str(row, "code");
            s.access = Str(row, "access");
            s.created = okay::account::detail::ParseIsoUtc(Str(row, "created_at"));
            s.expires = okay::account::detail::ParseIsoUtc(Str(row, "expires_at"));
            const auto* rk = row.Get("revoked_at");
            s.revoked = rk && !rk->IsNull();
            s.ownerId = Str(row, "owner");
            out.push_back(s);
        }
        return out;
    }

private:
    okay::backend::Database& db_;
    okay::backend::Storage& st_;

    static std::string Str(const okay::json::Value& o, const char* key) {
        const okay::json::Value* f = o.Get(key);
        return f && f->IsString() ? f->string : std::string();
    }
    /// A refusal in plain words: the server's okay_rule word when it gave one.
    static std::string Why(const okay::backend::Response& r, const std::string& fallback) {
        if (!r.reached) return "Couldn't reach the server.";
        static const std::pair<const char*, const char*> kRules[] = {
            {"nothing_synced", "Sync the project once before sharing it."},
            {"no_such_project", "That cloud project was not found."},
            {"too_many_sessions", "You have 20 test sessions running; stop one first."},
            {"invite_friends", "You can invite only your friends."},
            {"session_over", "That test session has ended."},
            {"rate_limited", "Too many tries; wait a few minutes."},
            {"Too many requests", "Too many tries; wait a few minutes."},
        };
        for (const auto& k : kRules) if (r.body.find(k.first) != std::string::npos) return k.second;
        return fallback;
    }
};

}  // namespace okay
