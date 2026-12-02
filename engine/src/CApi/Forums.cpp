// Engine C interface, the forums (okay/CApi/okay.h okay_account_forum*, okay_account_player*): the sections with their latest
// activity and my role, every thread with its votes, reply count and newest reply, a thread's replies with their votes, a new
// post and a reply, voting, joining a section, editing and removing my own posts, the moderators' pin, lock and remove, and a
// forum author's public profile. Every call is the launcher's own code: okay::Forums (forum_sections, forum_threads,
// forum_posts, forum_votes, forum_section_members; docs/sql/social.sql, forum_sections.sql, forum_edits.sql) and okay::Profiles
// (the launcher's public profile page). Moved out of Social.cpp (the forums part) and extended; this file only carries their
// answers across and keeps the people you blocked out of every list. Our own code.
#include "AccountState.hpp"

#include <algorithm>
#include <string>
#include <vector>

using okay::capi::BlockedName;
using okay::capi::Fail;
using okay::capi::Guard;
using okay::capi::MyId;
using okay::capi::ReadBlocks;
using okay::capi::SectionRow;

namespace {

int RoleOf(const std::string& r) {
    if (r == "admin") return OKAY_FORUM_ROLE_ADMIN;
    if (r == "moderator") return OKAY_FORUM_ROLE_MODERATOR;
    if (r == "member") return OKAY_FORUM_ROLE_MEMBER;
    return OKAY_FORUM_ROLE_NONE;
}

const SectionRow* SectionOf(const okay_account* a, long long id) {
    for (const SectionRow& s : a->sections)
        if (s.id == id) return &s;
    return nullptr;
}

/// I may pin, lock and remove in this section (its moderators and admin; staff everywhere, the general board too).
bool CanModerate(const okay_account* a, long long section) {
    if (a->forumStaff) return true;
    const SectionRow* s = SectionOf(a, section);
    return s && s->canModerate;
}

bool Mine(okay_account* a, const std::string& authorId, const std::string& author) {
    if (!authorId.empty()) return authorId == MyId(a);
    return !author.empty() && author == okay::account::PublicName(a->username);
}

okay::ForumThread* ThreadById(okay_account* a, long long id) {
    for (okay::ForumThread& t : a->forumThreads)
        if (t.id == (long)id) return &t;
    return nullptr;
}

void FillThread(okay_account* a, const okay::ForumThread& t, okay_forum_thread_info* out) {
    out->id = t.id; out->section = t.sectionId; out->title = t.title.c_str(); out->author = t.author.c_str();
    out->body = t.body.c_str(); out->when = t.when; out->replies = t.comments; out->pinned = t.pinned; out->locked = t.locked;
    out->author_id = t.authorId.c_str(); out->score = t.score; out->my_vote = t.myVote;
    out->latest = std::max(t.when, t.latest); out->mine = Mine(a, t.authorId, t.author) ? 1 : 0; out->edited = t.edited ? 1 : 0;
    out->can_moderate = CanModerate(a, t.sectionId) ? 1 : 0;
}

/// The server's answer to a change, in words (okay::Forums::Change).
int SayChange(okay_account* a, okay::Forums::Change c, const std::string& done, const std::string& refused) {
    if (c == okay::Forums::Change::Changed) return a->Say(OKAY_OK, done);
    if (c == okay::Forums::Change::NotAllowed) return a->Say(OKAY_ERR_REFUSED, refused);
    return a->Say(OKAY_ERR, "The server did not answer. Check the connection and try again.");
}

}  // namespace

extern "C" {

int okay_account_forums_refresh(okay_account* a) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        ReadBlocks(a);
        okay::Forums f(*a->svc);
        bool supported = false;
        const std::vector<okay::ForumSection> secs = f.Sections(&supported);
        std::vector<okay::ForumThread> threads = f.Threads();
        std::map<long, long> latest;
        const std::map<long, int> replies = f.CommentCounts(&latest);
        const std::map<long, long> scores = f.Scores("thread");
        const std::map<long, int> mine = f.MyVotes("thread");
        const std::set<long> edited = f.Edited();
        a->forumStaff = a->svc->IsLoggedIn() && f.AmStaff();
        a->forumThreads.clear();
        for (okay::ForumThread& t : threads) {
            if (BlockedName(a, t.author) || (!t.authorId.empty() && a->blocked.count(t.authorId))) continue;
            const auto c = replies.find(t.id);
            t.comments = c == replies.end() ? 0 : c->second;
            const auto l = latest.find(t.id);
            t.latest = l == latest.end() ? 0 : l->second;
            const auto sc = scores.find(t.id);
            t.score = sc == scores.end() ? 0 : sc->second;
            const auto mv = mine.find(t.id);
            t.myVote = mv == mine.end() ? 0 : mv->second;
            t.edited = edited.count(t.id) > 0;
            // a thread in a section that is gone (or before forum_sections.sql) is on the general board
            bool known = t.sectionId == 0;
            for (const auto& s : secs) known = known || s.id == t.sectionId;
            if (!known) t.sectionId = 0;
            a->forumThreads.push_back(t);
        }
        a->sections.clear();
        SectionRow general;
        general.id = 0;
        general.name = "General";
        general.description = "Anything about OkaySpace and its games.";
        general.canModerate = a->forumStaff ? 1 : 0;
        a->sections.push_back(general);
        for (const okay::ForumSection& s : secs) {
            SectionRow r;
            r.id = s.id; r.name = s.name.empty() ? s.slug : s.name; r.description = s.description;
            r.members = s.members; r.joined = s.myRole.empty() ? 0 : 1; r.banned = s.banned ? 1 : 0;
            r.role = RoleOf(s.myRole); r.color = s.color;
            r.canModerate = (r.role >= OKAY_FORUM_ROLE_MODERATOR || a->forumStaff) ? 1 : 0;
            a->sections.push_back(r);
        }
        for (SectionRow& r : a->sections) {
            r.threads = 0; r.latest = 0;
            for (const auto& t : a->forumThreads)
                if (t.sectionId == r.id) { ++r.threads; r.latest = std::max<long long>(r.latest, std::max(t.when, t.latest)); }
        }
        a->threadView.clear();
        return (int)OKAY_OK;
    });
}
int okay_account_forum_section_count(okay_account* a) { return a ? (int)a->sections.size() : 0; }
int okay_account_forum_section(okay_account* a, int index, okay_forum_section_info* out) {
    if (!a || !out || index < 0 || index >= (int)a->sections.size()) return Fail(OKAY_ERR_ARGUMENT, "no such section");
    const SectionRow& r = a->sections[(std::size_t)index];
    out->id = r.id; out->name = r.name.c_str(); out->description = r.description.c_str();
    out->threads = r.threads; out->members = r.members; out->joined = r.joined; out->banned = r.banned;
    out->role = r.role; out->can_moderate = r.canModerate; out->latest = r.latest; out->color = r.color;
    return OKAY_OK;
}

int okay_account_forum_threads_in(okay_account* a, int64_t section) {
    if (!a) return 0;
    a->threadView.clear();
    for (const auto& t : a->forumThreads)
        if (section == OKAY_FORUM_ALL_SECTIONS || t.sectionId == (long)section) a->threadView.push_back(t);
    // pinned first, then the newest
    std::stable_sort(a->threadView.begin(), a->threadView.end(), [](const okay::ForumThread& x, const okay::ForumThread& y) {
        if (x.pinned != y.pinned) return x.pinned;
        if (x.when != y.when) return x.when > y.when;
        return x.id > y.id;
    });
    return (int)a->threadView.size();
}
int okay_account_forum_thread(okay_account* a, int index, okay_forum_thread_info* out) {
    if (!a || !out || index < 0 || index >= (int)a->threadView.size()) return Fail(OKAY_ERR_ARGUMENT, "no such thread");
    FillThread(a, a->threadView[(std::size_t)index], out);
    return OKAY_OK;
}
int okay_account_forum_thread_get(okay_account* a, int64_t thread, okay_forum_thread_info* out) {
    if (!a || !out) return Fail(OKAY_ERR_ARGUMENT, "null account or out");
    const okay::ForumThread* t = ThreadById(a, thread);
    if (!t) return Fail(OKAY_ERR_NOT_FOUND, "no such thread");
    FillThread(a, *t, out);
    return OKAY_OK;
}

int okay_account_forum_posts_refresh(okay_account* a, int64_t thread) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        if (thread <= 0) return Fail(OKAY_ERR_ARGUMENT, "no such thread");
        ReadBlocks(a);
        a->openThread = thread;
        a->forumPosts.clear();
        okay::Forums f(*a->svc);
        const std::vector<okay::ForumPost> posts = f.Posts((long)thread);
        const std::map<long, long> scores = posts.empty() ? std::map<long, long>{} : f.Scores("post");
        const std::map<long, int> mine = posts.empty() ? std::map<long, int>{} : f.MyVotes("post");
        const std::set<long> edited = posts.empty() ? std::set<long>{} : f.Edited((long)thread);
        for (okay::ForumPost p : posts) {
            if (BlockedName(a, p.author) || (!p.authorId.empty() && a->blocked.count(p.authorId))) continue;
            const auto sc = scores.find(p.id);
            p.score = sc == scores.end() ? 0 : sc->second;
            const auto mv = mine.find(p.id);
            p.myVote = mv == mine.end() ? 0 : mv->second;
            p.edited = edited.count(p.id) > 0;
            a->forumPosts.push_back(p);
        }
        return (int)OKAY_OK;
    });
}
int okay_account_forum_post_count(okay_account* a) { return a ? (int)a->forumPosts.size() : 0; }
int okay_account_forum_post(okay_account* a, int index, okay_forum_post_info* out) {
    if (!a || !out || index < 0 || index >= (int)a->forumPosts.size()) return Fail(OKAY_ERR_ARGUMENT, "no such post");
    const okay::ForumPost& p = a->forumPosts[(std::size_t)index];
    out->id = p.id; out->author = p.author.c_str(); out->body = p.body.c_str(); out->when = p.when;
    out->author_id = p.authorId.c_str(); out->score = p.score; out->my_vote = p.myVote;
    out->mine = Mine(a, p.authorId, p.author) ? 1 : 0; out->edited = p.edited ? 1 : 0;
    const okay::ForumThread* t = ThreadById(a, a->openThread);
    out->can_remove = (out->mine || CanModerate(a, t ? t->sectionId : 0)) ? 1 : 0;
    return OKAY_OK;
}

int okay_account_forum_start_thread(okay_account* a, int64_t section, const char* title, const char* body) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        std::string err;
        if (!okay::Forums(*a->svc).StartThread(title ? title : "", body ? body : "", "", &err, (long)section))
            return a->Say(a->svc->IsLoggedIn() ? OKAY_ERR : OKAY_ERR_REFUSED, err.empty() ? "The post could not be made." : err);
        okay_account_forums_refresh(a);
        return a->Say(OKAY_OK, "Posted.");
    });
}

int okay_account_forum_reply(okay_account* a, int64_t thread, const char* body) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        std::string err;
        if (!okay::Forums(*a->svc).Reply((long)thread, body ? body : "", &err))
            return a->Say(a->svc->IsLoggedIn() ? OKAY_ERR : OKAY_ERR_REFUSED, err.empty() ? "The reply could not be posted." : err);
        okay_account_forum_posts_refresh(a, thread);
        if (okay::ForumThread* t = ThreadById(a, thread)) {
            t->comments = (int)a->forumPosts.size();
            for (const auto& p : a->forumPosts) t->latest = std::max(t->latest, p.when);
        }
        return a->Say(OKAY_OK, "Replied.");
    });
}

int okay_account_forum_vote(okay_account* a, int64_t thread, int64_t post, int value) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in to vote.");
        value = value > 0 ? 1 : value < 0 ? -1 : 0;
        const bool onPost = post > 0;
        const long id = (long)(onPost ? post : thread);
        if (!okay::Forums(*a->svc).Vote(onPost ? "post" : "thread", id, value))
            return a->Say(OKAY_ERR, "The vote did not go through. Check the connection and try again.");
        auto apply = [&](long& score, int& mine) { score += value - mine; mine = value; };
        if (onPost) {
            for (okay::ForumPost& p : a->forumPosts)
                if (p.id == id) apply(p.score, p.myVote);
        } else {
            if (okay::ForumThread* t = ThreadById(a, id)) apply(t->score, t->myVote);
            for (okay::ForumThread& t : a->threadView)
                if (t.id == id) { t.score = ThreadById(a, id) ? ThreadById(a, id)->score : t.score; t.myVote = value; }
        }
        return a->Say(OKAY_OK, value == 0 ? "Vote taken back." : value > 0 ? "Voted up." : "Voted down.");
    });
}

int okay_account_forum_join(okay_account* a, int64_t section, int join) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in to join a section.");
        if (section <= 0) return a->Say(OKAY_ERR_ARGUMENT, "Everyone is in General.");
        okay::Forums f(*a->svc);
        if (!(join ? f.Join((long)section) : f.Leave((long)section)))
            return a->Say(OKAY_ERR, join ? "You could not join it (the moderators may have stopped you posting there)."
                                         : "You could not leave it. Check the connection and try again.");
        for (SectionRow& s : a->sections)
            if (s.id == section) {
                s.joined = join ? 1 : 0;
                s.members += join ? 1 : -1;
                if (s.members < 0) s.members = 0;
                if (!join) { s.role = OKAY_FORUM_ROLE_NONE; s.canModerate = a->forumStaff ? 1 : 0; }
                else if (s.role == OKAY_FORUM_ROLE_NONE) s.role = OKAY_FORUM_ROLE_MEMBER;
            }
        return a->Say(OKAY_OK, join ? "Joined." : "Left the section.");
    });
}

int okay_account_forum_edit_thread(okay_account* a, int64_t thread, const char* title, const char* body) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        std::string err;
        const std::string t = title ? title : "", b = body ? body : "";
        const okay::Forums::Change c = okay::Forums(*a->svc).EditThread((long)thread, t, b, &err);
        if (!err.empty()) return a->Say(OKAY_ERR_ARGUMENT, err);
        const int r = SayChange(a, c, "Saved.", "The server did not let you change it (only your own posts can be edited, "
                                                "and the server needs its forum update for that).");
        if (r == OKAY_OK)
            if (okay::ForumThread* x = ThreadById(a, thread)) { x->title = t; x->body = b; x->edited = true; }
        return r;
    });
}

int okay_account_forum_edit_post(okay_account* a, int64_t post, const char* body) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        std::string err;
        const std::string b = body ? body : "";
        const okay::Forums::Change c = okay::Forums(*a->svc).EditPost((long)post, b, &err);
        if (!err.empty()) return a->Say(OKAY_ERR_ARGUMENT, err);
        const int r = SayChange(a, c, "Saved.", "The server did not let you change it (only your own replies can be edited, "
                                                "and the server needs its forum update for that).");
        if (r == OKAY_OK)
            for (okay::ForumPost& p : a->forumPosts)
                if (p.id == (long)post) { p.body = b; p.edited = true; }
        return r;
    });
}

int okay_account_forum_remove_thread(okay_account* a, int64_t thread) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        const int r = SayChange(a, okay::Forums(*a->svc).RemoveThread((long)thread), "Post removed.",
                                "The server did not remove it (only its author and the section's moderators can).");
        if (r == OKAY_OK) {
            const okay::ForumThread* t = ThreadById(a, thread);
            const long long sec = t ? t->sectionId : -2;
            a->forumThreads.erase(std::remove_if(a->forumThreads.begin(), a->forumThreads.end(),
                                                 [&](const okay::ForumThread& x) { return x.id == (long)thread; }),
                                  a->forumThreads.end());
            a->threadView.erase(std::remove_if(a->threadView.begin(), a->threadView.end(),
                                               [&](const okay::ForumThread& x) { return x.id == (long)thread; }),
                                a->threadView.end());
            for (SectionRow& s : a->sections)
                if (s.id == sec && s.threads > 0) --s.threads;
        }
        return r;
    });
}

int okay_account_forum_remove_post(okay_account* a, int64_t post) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        const int r = SayChange(a, okay::Forums(*a->svc).RemovePost((long)post), "Reply removed.",
                                "The server did not remove it (only its author and the section's moderators can).");
        if (r == OKAY_OK) {
            a->forumPosts.erase(std::remove_if(a->forumPosts.begin(), a->forumPosts.end(),
                                               [&](const okay::ForumPost& p) { return p.id == (long)post; }),
                                a->forumPosts.end());
            if (okay::ForumThread* t = ThreadById(a, a->openThread)) t->comments = (int)a->forumPosts.size();
        }
        return r;
    });
}

static int SetFlag(okay_account* a, int64_t thread, const char* flag, int on) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        const bool pin = std::string(flag) == "pinned";
        const std::string done = pin ? (on ? "Pinned." : "Unpinned.") : (on ? "Locked: no new replies." : "Unlocked.");
        const int r = SayChange(a, okay::Forums(*a->svc).SetThreadFlag((long)thread, flag, on != 0), done,
                                "Only the section's moderators can do that.");
        if (r == OKAY_OK) {
            auto set = [&](okay::ForumThread& t) { (pin ? t.pinned : t.locked) = on != 0; };
            if (okay::ForumThread* t = ThreadById(a, thread)) set(*t);
            for (okay::ForumThread& t : a->threadView)
                if (t.id == (long)thread) set(t);
        }
        return r;
    });
}
int okay_account_forum_pin(okay_account* a, int64_t thread, int on) { return SetFlag(a, thread, "pinned", on); }
int okay_account_forum_lock(okay_account* a, int64_t thread, int on) { return SetFlag(a, thread, "locked", on); }

// ---- a player's public profile (a forum author tapped) ------------------------------------------------------------------

int okay_account_player_open(okay_account* a, const char* id, const char* username) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        a->player = okay::ProfileBundle{};
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in to see profiles.");
        const bool byId = id && *id;
        const std::string target = byId ? id : (username ? username : "");
        if (target.empty()) return Fail(OKAY_ERR_ARGUMENT, "no id or username");
        a->player = okay::Profiles(*a->svc).Load(target, !byId);
        if (!a->player.found)
            return a->player.failed || !a->player.reached
                       ? a->Say(OKAY_ERR, "The profile could not be read. Check the connection and try again.")
                       : a->Say(OKAY_ERR_NOT_FOUND, "That player could not be found.");
        return (int)OKAY_OK;
    });
}

int okay_account_player(okay_account* a, okay_player_info* out) {
    if (!a || !out) return Fail(OKAY_ERR_ARGUMENT, "null account or out");
    if (!a->player.found) return Fail(OKAY_ERR_NOT_FOUND, "no profile open");
    const okay::ProfileBundle& b = a->player;
    const okay::PublicProfile& p = b.p;
    out->id = p.id.c_str(); out->username = p.username.c_str(); out->display_name = p.display.c_str();
    out->bio = p.bio.c_str(); out->status = p.customStatus.c_str(); out->playing = p.playing.c_str();
    out->avatar_url = p.avatar.c_str(); out->online = p.online ? 1 : 0; out->last_seen = p.lastSeen;
    out->member_since = p.memberSince; out->friends = b.friends; out->friend_row = b.friendRow;
    out->friend_state = b.friendStatus == "accepted" ? OKAY_PLAYER_FRIEND
                        : b.friendStatus == "pending" ? (b.incoming ? OKAY_PLAYER_REQUEST_GOT : OKAY_PLAYER_REQUEST_SENT)
                                                      : OKAY_PLAYER_STRANGER;
    out->is_me = b.isMe ? 1 : 0; out->verified = p.verified ? 1 : 0;
    return OKAY_OK;
}

}  // extern "C"
