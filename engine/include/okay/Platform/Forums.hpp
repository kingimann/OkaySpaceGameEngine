#pragma once
// Community forums over Supabase (forum_threads + forum_posts; see
// docs/sql/social.sql). Drives an okay::account::AccountService (same pattern as
// Friends/Workshop). Threads and posts are world-readable; writing needs a
// signed-in account. Gracefully no-ops offline / signed out.
#include "okay/Platform/Account/AccountService.hpp"
#include "okay/Platform/Admin.hpp"   // verify and badges: one path, through the gateway
#include "okay/Platform/TextFilter.hpp"   // checked before a name, bio, status, message or listing is sent
#include <cstdint>
#include <string>
#include <vector>
#include <map>
#include <set>
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <ctime>
#include <cstdio>

namespace okay {

struct ForumThread {
    std::int64_t id = 0; std::string title; std::string author; std::int64_t when = 0;
    std::string body;        // optional self-text (Reddit-style)
    std::string category;    // optional topic / "subforum"
    std::int64_t score = 0;          // net votes (filled by the UI from Scores())
    int  comments = 0;       // reply count (filled by the UI)
    int  myVote = 0;         // -1 / 0 / +1 for the signed-in player
    std::int64_t sectionId = 0;      // forum_sections.id (0 = the general board)
    bool pinned = false, locked = false;   // set by the section's moderators
    std::string authorId;    // forum_threads.author (the account id)
    bool edited = false;     // its author changed it (docs/sql/forum_edits.sql's edited_at)
    std::int64_t latest = 0;         // the newest reply's time (0 = none; filled from CommentCounts' latest)
};
// A Reddit-style community (docs/sql/forum_sections.sql). Its creator is admin.
struct ForumSection {
    std::int64_t id = 0; std::string slug, name, description, rules, owner;
    int color = 0; std::int64_t members = 0, threads = 0;
    std::string myRole;      // "" (not joined) | member | moderator | admin
    bool banned = false;     // I'm banned from posting here
};
struct ForumMember { std::string uid, name, role; std::int64_t since = 0; };
struct ForumBan { std::string uid, name, reason; std::int64_t when = 0; };
struct ForumPost {
    std::int64_t id = 0; std::string author; std::string body; std::int64_t when = 0;
    std::int64_t score = 0; int myVote = 0;
    std::string authorId;    // forum_posts.author (the account id)
    bool edited = false;     // its author changed it (docs/sql/forum_edits.sql's edited_at)
};

class Forums {
public:
    explicit Forums(okay::account::AccountService& acct) : acct_(acct) {}

    bool Available() const { return acct_.IsLoggedIn(); }

    std::vector<ForumThread> Threads() {
        std::vector<ForumThread> out;
        auto r = acct_.Api("/rest/v1/forum_threads?select=id,title,author,author_name,created_at,body,category,section_id,pinned,locked"
                           "&order=created_at.desc", "GET");
        if (!r.ok) r = acct_.Api("/rest/v1/forum_threads?select=id,title,author,author_name,created_at,body,category"
                                 "&order=created_at.desc", "GET");   // before forum_sections.sql
        if (!r.ok) return out;
        for (const auto& o : SplitObjects(r.body)) {
            ForumThread t;
            t.id = okay::numparse::Atol(Field(o, "id").c_str());
            t.title = Field(o, "title");
            t.author = okay::account::PublicName(Field(o, "author_name"));
            t.authorId = Field(o, "author");
            t.when = ParseIso(Field(o, "created_at"));
            t.body = Field(o, "body");
            t.category = Field(o, "category");
            t.sectionId = okay::numparse::Atol(Field(o, "section_id").c_str());
            t.pinned = Field(o, "pinned") == "true"; t.locked = Field(o, "locked") == "true";
            if (!t.title.empty()) out.push_back(t);
        }
        return out;
    }

    bool StartThread(const std::string& title, std::string* err = nullptr) {
        return StartThread(title, "", "", err);
    }
    // Reddit-style: a post has a title, optional self-text body, and a category.
    bool StartThread(const std::string& title, const std::string& body,
                     const std::string& category, std::string* err, std::int64_t sectionId = 0) {
        if (!acct_.IsLoggedIn()) { if (err) *err = "Sign in to post."; return false; }
        if (title.empty())       { if (err) *err = "Enter a title.";   return false; }
        if (!textfilter::Default().Allowed(title) || !textfilter::Default().Allowed(body)) { if (err) *err = textfilter::RefusalText(); return false; }
        auto r = acct_.Api("/rest/v1/forum_threads", "POST",
                           "{\"title\":" + JStr(title) +
                           ",\"body\":" + JStr(body) +
                           ",\"category\":" + JStr(category) +
                           (sectionId > 0 ? ",\"section_id\":" + std::to_string(sectionId) : std::string()) +
                           ",\"author_name\":" + JStr(acct_.CurrentSession().username) + "}");
        if (!r.ok && err && r.body.find("row-level security") != std::string::npos) { *err = "You can't post here (banned or locked)."; return false; }
        if (!r.ok && err) *err = r.body.empty() ? "Failed to create thread." : r.body;
        return r.ok;
    }

    // ---- Voting (Reddit-style up/down) ------------------------------------
    // value: +1 up, -1 down, 0 clears my vote. Replaces any prior vote of mine.
    bool Vote(const std::string& kind, std::int64_t targetId, int value) {
        if (!acct_.IsLoggedIn() || targetId <= 0) return false;
        // Remove my existing vote for this target (RLS scopes the delete to me).
        acct_.Api("/rest/v1/forum_votes?target_kind=eq." + kind +
                  "&target_id=eq." + std::to_string(targetId), "DELETE");
        if (value == 0) return true;
        return acct_.Api("/rest/v1/forum_votes", "POST",
                         "{\"target_kind\":" + JStr(kind) +
                         ",\"target_id\":" + std::to_string(targetId) +
                         ",\"value\":" + std::to_string(value > 0 ? 1 : -1) + "}").ok;
    }
    // Net score per target of a kind ('thread'|'post'): id -> sum(value).
    std::map<std::int64_t, std::int64_t> Scores(const std::string& kind) {
        std::map<std::int64_t, std::int64_t> out;
        auto r = acct_.Api("/rest/v1/forum_votes?select=target_id,value&target_kind=eq." + kind, "GET");
        if (!r.ok) return out;
        for (const auto& o : SplitObjects(r.body))
            out[okay::numparse::Atol(Field(o, "target_id").c_str())] += okay::numparse::Atol(Field(o, "value").c_str());
        return out;
    }
    // My own vote per target of a kind: id -> (-1|+1). Empty when signed out.
    std::map<std::int64_t, int> MyVotes(const std::string& kind) {
        std::map<std::int64_t, int> out;
        std::string uid = MyUid();
        if (uid.empty()) return out;
        auto r = acct_.Api("/rest/v1/forum_votes?select=target_id,value&target_kind=eq." + kind +
                           "&voter=eq." + uid, "GET");
        if (!r.ok) return out;
        for (const auto& o : SplitObjects(r.body))
            out[okay::numparse::Atol(Field(o, "target_id").c_str())] = (int)okay::numparse::Atol(Field(o, "value").c_str());
        return out;
    }
    // Reply count per thread (one GET of all post thread_ids, counted here). With `latest`, also each thread's newest
    // reply time (the same GET with created_at).
    std::map<std::int64_t, int> CommentCounts(std::map<std::int64_t, std::int64_t>* latest = nullptr) {
        std::map<std::int64_t, int> out;
        auto r = acct_.Api(latest ? "/rest/v1/forum_posts?select=thread_id,created_at" : "/rest/v1/forum_posts?select=thread_id", "GET");
        if (!r.ok) return out;
        for (const auto& o : SplitObjects(r.body)) {
            const std::int64_t id = okay::numparse::Atol(Field(o, "thread_id").c_str());
            out[id] += 1;
            if (latest) { std::int64_t& l = (*latest)[id]; l = std::max(l, ParseIso(Field(o, "created_at"))); }
        }
        return out;
    }
    // Delete my own thread (RLS blocks deleting others'; moderators may remove any in their section).
    bool DeleteThread(std::int64_t id) {
        if (!acct_.IsLoggedIn() || id <= 0) return false;
        return acct_.Api("/rest/v1/forum_threads?id=eq." + std::to_string(id), "DELETE").ok;
    }
    // ---- Removing and editing, honestly: the server answers with the rows it changed ----------------------------------
    // RLS does not refuse a delete or an update it does not allow; it changes no rows. These ask for the changed rows back
    // (Prefer: return=representation) and say Changed only when there was one.
    enum class Change { Changed, NotAllowed, Failed };
    Change RemoveThread(std::int64_t id) { return Changed(acct_.Api("/rest/v1/forum_threads?id=eq." + std::to_string(id), "DELETE", "", kReturnRows)); }
    Change RemovePost(std::int64_t id) { return Changed(acct_.Api("/rest/v1/forum_posts?id=eq." + std::to_string(id), "DELETE", "", kReturnRows)); }
    Change SetThreadFlag(std::int64_t id, const char* flag, bool on) {
        return Changed(acct_.Api("/rest/v1/forum_threads?id=eq." + std::to_string(id), "PATCH",
                                 std::string("{\"") + flag + "\":" + (on ? "true" : "false") + "}", kReturnRows));
    }
    // Change my own post's title and text, or my reply's text (docs/sql/forum_edits.sql lets authors do it).
    Change EditThread(std::int64_t id, const std::string& title, const std::string& body, std::string* err) {
        if (title.empty()) { if (err) *err = "Enter a title."; return Change::Failed; }
        if (!textfilter::Default().Allowed(title) || !textfilter::Default().Allowed(body)) { if (err) *err = textfilter::RefusalText(); return Change::Failed; }
        return Changed(acct_.Api("/rest/v1/forum_threads?id=eq." + std::to_string(id), "PATCH",
                                 "{\"title\":" + JStr(title) + ",\"body\":" + JStr(body) + "}", kReturnRows));
    }
    // The ids of the posts (threadId 0) or of one thread's replies that their authors edited; empty on a server without
    // docs/sql/forum_edits.sql (a separate read, so the lists above work there).
    std::set<std::int64_t> Edited(std::int64_t threadId = 0) {
        std::set<std::int64_t> out;
        auto r = threadId > 0 ? acct_.Api("/rest/v1/forum_posts?select=id,edited_at&edited_at=not.is.null&thread_id=eq." + std::to_string(threadId), "GET")
                              : acct_.Api("/rest/v1/forum_threads?select=id,edited_at&edited_at=not.is.null", "GET");
        if (r.ok)
            for (const auto& o : SplitObjects(r.body))
                if (!Field(o, "edited_at").empty()) out.insert(okay::numparse::Atol(Field(o, "id").c_str()));   // only rows that say when
        return out;
    }
    Change EditPost(std::int64_t id, const std::string& body, std::string* err) {
        if (body.empty()) { if (err) *err = "Write a message."; return Change::Failed; }
        if (!textfilter::Default().Allowed(body)) { if (err) *err = textfilter::RefusalText(); return Change::Failed; }
        return Changed(acct_.Api("/rest/v1/forum_posts?id=eq." + std::to_string(id), "PATCH", "{\"body\":" + JStr(body) + "}", kReturnRows));
    }

    std::vector<ForumPost> Posts(std::int64_t threadId) {
        std::vector<ForumPost> out;
        if (threadId <= 0) return out;
        auto r = acct_.Api("/rest/v1/forum_posts?select=id,author,author_name,body,created_at"
                           "&thread_id=eq." + std::to_string(threadId) +
                           "&order=created_at.asc", "GET");
        if (!r.ok) return out;
        for (const auto& o : SplitObjects(r.body)) {
            ForumPost p;
            p.id = okay::numparse::Atol(Field(o, "id").c_str());
            p.author = okay::account::PublicName(Field(o, "author_name"));
            p.authorId = Field(o, "author");
            p.body = Field(o, "body");
            p.when = ParseIso(Field(o, "created_at"));
            out.push_back(p);
        }
        return out;
    }

    bool Reply(std::int64_t threadId, const std::string& body, std::string* err = nullptr) {
        if (!acct_.IsLoggedIn()) { if (err) *err = "Sign in to post."; return false; }
        if (threadId <= 0 || body.empty()) { if (err) *err = "Write a message."; return false; }
        if (!textfilter::Default().Allowed(body)) { if (err) *err = textfilter::RefusalText(); return false; }
        auto r = acct_.Api("/rest/v1/forum_posts", "POST",
                           "{\"thread_id\":" + std::to_string(threadId) +
                           ",\"body\":" + JStr(body) +
                           ",\"author_name\":" + JStr(acct_.CurrentSession().username) + "}");
        if (!r.ok && err) *err = r.body.empty() ? "Failed to post." : r.body;
        return r.ok;
    }

    // ---- Sections (docs/sql/forum_sections.sql) -----------------------------
    // All sections with counts and my role. *supported = false before the SQL ran.
    std::vector<ForumSection> Sections(bool* supported) {
        std::vector<ForumSection> out;
        if (supported) *supported = false;
        auto r = acct_.Api("/rest/v1/forum_sections?select=id,slug,name,description,rules,color,owner&order=created_at.asc", "GET");
        if (!r.ok) return out;
        if (supported) *supported = true;
        for (const auto& o : SplitObjects(r.body)) {
            ForumSection x; x.id = okay::numparse::Atol(Field(o, "id").c_str()); x.slug = Field(o, "slug"); x.name = Field(o, "name");
            x.description = Field(o, "description"); x.rules = Field(o, "rules"); x.owner = Field(o, "owner");
            x.color = (int)okay::numparse::Atol(Field(o, "color").c_str());
            if (x.id > 0) out.push_back(x);
        }
        auto rc = acct_.Api("/rest/v1/rpc/forum_section_counts", "POST", "{}");
        if (rc.ok) for (const auto& o : SplitObjects(rc.body)) {
            const std::int64_t id = okay::numparse::Atol(Field(o, "section_id").c_str());
            for (auto& x : out) if (x.id == id) { x.members = okay::numparse::Atol(Field(o, "members").c_str()); x.threads = okay::numparse::Atol(Field(o, "threads").c_str()); }
        }
        const std::string me = MyUid();
        if (!me.empty()) {
            auto rm = acct_.Api("/rest/v1/forum_section_members?select=section_id,role&user_id=eq." + me, "GET");
            if (rm.ok) for (const auto& o : SplitObjects(rm.body)) {
                const std::int64_t id = okay::numparse::Atol(Field(o, "section_id").c_str());
                for (auto& x : out) if (x.id == id) x.myRole = Field(o, "role");
            }
            auto rb = acct_.Api("/rest/v1/forum_section_bans?select=section_id&user_id=eq." + me, "GET");
            if (rb.ok) for (const auto& o : SplitObjects(rb.body)) {
                const std::int64_t id = okay::numparse::Atol(Field(o, "section_id").c_str());
                for (auto& x : out) if (x.id == id) x.banned = true;
            }
        }
        return out;
    }
    std::int64_t CreateSection(const std::string& slug, const std::string& name, const std::string& desc, int color, std::string* err) {
        if (!acct_.IsLoggedIn()) { if (err) *err = "Sign in first."; return 0; }
        auto r = acct_.Api("/rest/v1/forum_sections", "POST",
                           "{\"slug\":" + JStr(slug) + ",\"name\":" + JStr(name) + ",\"description\":" + JStr(desc) +
                           ",\"color\":" + std::to_string(color) + "}", "Prefer: return=representation");
        if (!r.ok) {
            if (err) *err = r.body.find("duplicate") != std::string::npos ? "That name is taken." :
                            r.body.find("check") != std::string::npos ? "Use 3-24 lowercase letters, numbers or _ for the link name." : "Couldn't create the section.";
            return 0;
        }
        auto o = SplitObjects(r.body);
        return o.empty() ? 0 : okay::numparse::Atol(Field(o[0], "id").c_str());
    }
    bool UpdateSection(std::int64_t id, const std::string& desc, const std::string& rules, int color) {
        return acct_.Api("/rest/v1/forum_sections?id=eq." + std::to_string(id), "PATCH",
                         "{\"description\":" + JStr(desc) + ",\"rules\":" + JStr(rules) + ",\"color\":" + std::to_string(color) + "}").ok;
    }
    bool DeleteSection(std::int64_t id) { return acct_.Api("/rest/v1/forum_sections?id=eq." + std::to_string(id), "DELETE").ok; }
    bool Join(std::int64_t sectionId) {
        return acct_.Api("/rest/v1/forum_section_members", "POST",
                         "{\"section_id\":" + std::to_string(sectionId) + ",\"user_name\":" + JStr(acct_.CurrentSession().username) + "}").ok;
    }
    bool Leave(std::int64_t sectionId) {
        const std::string me = MyUid(); if (me.empty()) return false;
        return acct_.Api("/rest/v1/forum_section_members?section_id=eq." + std::to_string(sectionId) + "&user_id=eq." + me, "DELETE").ok;
    }
    std::vector<ForumMember> Members(std::int64_t sectionId) {
        std::vector<ForumMember> out;
        auto r = acct_.Api("/rest/v1/forum_section_members?select=user_id,user_name,role,joined_at&section_id=eq." +
                           std::to_string(sectionId) + "&order=joined_at.asc", "GET");
        if (r.ok) for (const auto& o : SplitObjects(r.body)) {
            ForumMember m; m.uid = Field(o, "user_id"); m.name = okay::account::PublicName(Field(o, "user_name"), m.uid); m.role = Field(o, "role");
            m.since = ParseIso(Field(o, "joined_at")); out.push_back(m);
        }
        return out;
    }
    // Admin tools: roles, removal, bans (RLS checks the caller's role).
    bool SetRole(std::int64_t sectionId, const std::string& uid, const std::string& role) {
        return acct_.Api("/rest/v1/forum_section_members?section_id=eq." + std::to_string(sectionId) + "&user_id=eq." + uid,
                         "PATCH", "{\"role\":" + JStr(role) + "}").ok;
    }
    bool AddMember(std::int64_t sectionId, const std::string& uid, const std::string& name, const std::string& role) {
        return acct_.Api("/rest/v1/forum_section_members?on_conflict=section_id,user_id", "POST",
                         "{\"section_id\":" + std::to_string(sectionId) + ",\"user_id\":" + JStr(uid) +
                         ",\"user_name\":" + JStr(name) + ",\"role\":" + JStr(role) + "}", "Prefer: resolution=merge-duplicates").ok;
    }
    bool RemoveMember(std::int64_t sectionId, const std::string& uid) {
        return acct_.Api("/rest/v1/forum_section_members?section_id=eq." + std::to_string(sectionId) + "&user_id=eq." + uid, "DELETE").ok;
    }
    std::vector<ForumBan> Bans(std::int64_t sectionId) {
        std::vector<ForumBan> out;
        auto r = acct_.Api("/rest/v1/forum_section_bans?select=user_id,user_name,reason,created_at&section_id=eq." +
                           std::to_string(sectionId) + "&order=created_at.desc", "GET");
        if (r.ok) for (const auto& o : SplitObjects(r.body)) {
            ForumBan b; b.uid = Field(o, "user_id"); b.name = okay::account::PublicName(Field(o, "user_name"), b.uid); b.reason = Field(o, "reason");
            b.when = ParseIso(Field(o, "created_at")); out.push_back(b);
        }
        return out;
    }
    bool Ban(std::int64_t sectionId, const std::string& uid, const std::string& name, const std::string& reason) {
        RemoveMember(sectionId, uid);
        return acct_.Api("/rest/v1/forum_section_bans", "POST",
                         "{\"section_id\":" + std::to_string(sectionId) + ",\"user_id\":" + JStr(uid) +
                         ",\"user_name\":" + JStr(name) + ",\"reason\":" + JStr(reason) + "}").ok;
    }
    bool Unban(std::int64_t sectionId, const std::string& uid) {
        return acct_.Api("/rest/v1/forum_section_bans?section_id=eq." + std::to_string(sectionId) + "&user_id=eq." + uid, "DELETE").ok;
    }
    bool SetPinned(std::int64_t threadId, bool on) {
        return acct_.Api("/rest/v1/forum_threads?id=eq." + std::to_string(threadId), "PATCH", on ? "{\"pinned\":true}" : "{\"pinned\":false}").ok;
    }
    bool SetLocked(std::int64_t threadId, bool on) {
        return acct_.Api("/rest/v1/forum_threads?id=eq." + std::to_string(threadId), "PATCH", on ? "{\"locked\":true}" : "{\"locked\":false}").ok;
    }
    bool DeletePost(std::int64_t postId) { return acct_.Api("/rest/v1/forum_posts?id=eq." + std::to_string(postId), "DELETE").ok; }
    // A user's id from their username ("" if none).
    std::string UidFor(const std::string& username) {
        std::string enc; for (char c : username) {
            if (std::isalnum((unsigned char)c)||c=='-'||c=='_'||c=='.'||c=='~') enc += c;
            else { char b[4]; std::snprintf(b,sizeof(b),"%%%02X",(unsigned char)c); enc += b; } }
        auto r = acct_.Api("/rest/v1/profiles?select=id&username=eq." + enc, "GET");
        if (!r.ok) return "";
        auto o = SplitObjects(r.body);
        return o.empty() ? "" : Field(o[0], "id");
    }
    // ---- Staff tools (profile_badges 'staff') ----------------------------------
    /// Moderator, staff or admin (admin.sql's my_role_rank); falls back to the
    /// staff badge on servers without it.
    bool AmStaff() {
        auto rr = acct_.Api("/rest/v1/rpc/my_role_rank", "POST", "{}");
        if (rr.ok) { const std::string t = rr.body; for (char c : t) if (c >= '1' && c <= '9') return true; return false; }
        const std::string me = MyUid(); if (me.empty()) return false;
        auto r = acct_.Api("/rest/v1/profile_badges?select=badge&badge=eq.staff&owner=eq." + me, "GET");
        return r.ok && !SplitObjects(r.body).empty();
    }
    // Verify and badges are admin actions: one path for both pages, through OkayGateway's admin routes first
    // (okay/Platform/Admin.hpp, docs/online/okay_gateway.md).
    bool SetVerified(const std::string& uid, bool on) { return okay::Admin(acct_).SetVerified(uid, on); }
    bool AwardBadge(const std::string& uid, const std::string& badge, bool on) { return okay::Admin(acct_).SetBadge(uid, badge, on); }

private:
    okay::account::AccountService& acct_;
    std::string myUid_;
    static constexpr const char* kReturnRows = "Prefer: return=representation";

    static Change Changed(const okay::account::ApiResponse& r) {
        if (!r.ok) return r.status == 401 || r.status == 403 ? Change::NotAllowed : Change::Failed;
        return SplitObjects(r.body).empty() ? Change::NotAllowed : Change::Changed;
    }

    // My own profile/user uuid (looked up by username, cached) — needed to read
    // back which way I voted.
    std::string MyUid() {
        if (myUid_.empty() && acct_.IsLoggedIn()) {
            std::string enc; for (char c : acct_.CurrentSession().username) {
                if (std::isalnum((unsigned char)c)||c=='-'||c=='_'||c=='.'||c=='~') enc += c;
                else { char b[4]; std::snprintf(b,sizeof(b),"%%%02X",(unsigned char)c); enc += b; } }
            auto r = acct_.Api("/rest/v1/profiles?select=id&username=eq." + enc, "GET");
            if (r.ok) { auto o = SplitObjects(r.body); if (!o.empty()) myUid_ = Field(o[0], "id"); }
        }
        return myUid_;
    }

    static std::int64_t ParseIso(const std::string& ls) {
        return (std::int64_t)okay::account::detail::ParseIsoUtc(ls);   // counted by hand: the same on every platform (no sscanf, timegm or _mkgmtime)
    }
public:
    // Tiny JSON helpers (public so the tests can reach them).
    // Top-level JSON objects. Braces inside strings ("a { in a post") don't count.
    static std::vector<std::string> SplitObjects(const std::string& json) {
        std::vector<std::string> out; int depth = 0; std::size_t start = std::string::npos;
        bool inStr = false;
        for (std::size_t i = 0; i < json.size(); ++i) {
            char c = json[i];
            if (inStr) { if (c == '\\') ++i; else if (c == '"') inStr = false; continue; }
            if (c == '"') inStr = true;
            else if (c == '{') { if (depth == 0) start = i; ++depth; }
            else if (c == '}' && depth > 0) { if (--depth == 0 && start != std::string::npos) { out.push_back(json.substr(start, i - start + 1)); start = std::string::npos; } }
        }
        return out;
    }
    static std::string Field(const std::string& obj, const std::string& key) {
        std::string k = "\"" + key + "\"";
        std::size_t p = obj.find(k); if (p == std::string::npos) return "";
        p = obj.find(':', p + k.size()); if (p == std::string::npos) return "";
        ++p; while (p < obj.size() && obj[p] == ' ') ++p;
        if (p >= obj.size()) return "";
        if (obj[p] == '"') {
            std::string v; ++p;
            while (p < obj.size() && obj[p] != '"') {
                if (obj[p] == '\\' && p + 1 < obj.size()) { ++p; char e = obj[p]; v += (e=='n'?'\n':e=='t'?'\t':e); }
                else v += obj[p];
                ++p;
            }
            return v;
        }
        std::size_t e = p; while (e < obj.size() && obj[e] != ',' && obj[e] != '}') ++e;
        std::string v = obj.substr(p, e - p);
        while (!v.empty() && v.back() == ' ') v.pop_back();
        return v == "null" ? "" : v;
    }
    static std::string JStr(const std::string& s) {
        std::string o = "\""; for (char c : s) {
            if (c == '"' || c == '\\') { o += '\\'; o += c; }
            else if (c == '\n') o += "\\n"; else if (c == '\t') o += "\\t";
            else if (c == '\r') {} else o += c;
        } o += "\""; return o;
    }
};

} // namespace okay
