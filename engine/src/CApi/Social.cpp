// Engine C interface, the social part (okay/CApi/okay.h): Messages (direct chats and group chats with unread counts), the
// forums (sections, threads, posts, a new thread and a reply), the game server list, and reporting and blocking, for another
// front end (the Rust app in rust/). Every call goes to the code the launcher already uses: okay::Messages (the messages,
// group_convos / group_members / group_messages tables and their functions), okay::chat::CountUnread with the launcher's
// chat_seen_<account>.cfg marks (shared/ChatSeen.hpp, the same file the launcher and OkayConsole read and write), okay::Forums
// (forum_sections, forum_threads, forum_posts), okay::Matchmaking::BrowseWith (game_sessions, the launcher's Multiplayer >
// Internet listing) with okay::JoinLink for each server's okay://join link, okayrep (shared/UserReports.hpp: the reports table)
// and okay::BlockList (the blocks table). Nothing here is a second copy of them: this file only carries their answers across
// and keeps the people you blocked out of every list. Requests go through the account's transport (okay_account_set_http).
// Our own code.
#include "AccountState.hpp"

#include "ChatSeen.hpp"       // shared/: which messages were read (chat_seen_<account>.cfg)
#include "UserReports.hpp"    // shared/: report a player, a message, a forum post or comment
#include "okay/Net/JoinLink.hpp"
#include "okay/Net/Matchmaking.hpp"
#include "okay/Platform/BlockList.hpp"
#include "okay/Platform/ChatDelivery.hpp"
#include "okay/Platform/Messages.hpp"
#include "okay/Platform/Parties.hpp"   // okay::Parties::ParseInvite: the launcher's "[Party] <id>" invites in chat
#include "okay/Platform/Privacy.hpp"

#include <algorithm>
#include <cstdlib>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using okay::capi::ChatRow;
using okay::capi::Fail;
using okay::capi::Guard;
using okay::capi::MessageRow;
using okay::capi::SectionRow;
using okay::capi::ServerRow;

namespace {

/// My account id (okay::Messages::MyUserId: looked up by username once per sign-in).
const std::string& MyId(okay_account* a) {
    if (a->myId.empty() && a->svc->IsLoggedIn()) a->myId = okay::Messages(*a->svc).MyUserId();
    return a->myId;
}

/// The people I blocked (okay::BlockList::Fetch), read once per sign-in and kept up to date by block and unblock.
void ReadBlocks(okay_account* a) {
    if (a->blocksRead || !a->svc->IsLoggedIn()) return;
    std::set<std::string> ids;
    std::map<std::string, std::string> names;
    if (okay::BlockList(*a->svc).Fetch(ids, names).ok) { a->blocked = ids; a->blockedNames = names; }
    a->blocksRead = true;   // a server without blocks.sql blocks nobody; it is not asked again until the next sign-in
}

/// A name (a forum author, a group sender) belongs to someone I blocked.
bool BlockedName(const okay_account* a, const std::string& name) {
    if (name.empty()) return false;
    for (const auto& kv : a->blockedNames)
        if (okay::account::PublicName(kv.second) == name) return true;
    return false;
}

fs::path ChatSeenFile(const okay_account* a) { return okaychat::SeenFile(a->dir, a->username); }

/// The Messages list's order: the newest conversation first (as a phone's messages app), then the newest message id.
void SortChats(std::vector<ChatRow>& rows) {
    std::stable_sort(rows.begin(), rows.end(), [](const ChatRow& x, const ChatRow& y) {
        if (x.when != y.when) return x.when > y.when;
        return x.lastId > y.lastId;
    });
}

/// "d:<id>" / "g:<id>" into its parts; false for anything else.
bool ParseKey(const char* key, bool& group, std::string& peer, long& groupId) {
    if (!key) return false;
    const std::string k = key;
    if (k.size() < 3 || k[1] != ':') return false;
    if (k[0] == 'd') { group = false; peer = k.substr(2); return true; }
    if (k[0] == 'g') {
        group = true;
        char* end = nullptr;
        groupId = std::strtol(k.c_str() + 2, &end, 10);
        return end && *end == 0 && groupId > 0;
    }
    return false;
}

/// Add up the unread numbers of the list.
void Total(okay_account* a) {
    a->chatUnread = 0;
    for (const ChatRow& r : a->chats) a->chatUnread += r.unread;
}

/// A message's kind and the words it shows: a party invite (okay::Parties::InviteBody) shows as "Party invite" with who sent it,
/// never its raw party id; anything else is text as it was written.
void Classify(MessageRow& r) {
    std::string party, from;
    if (okay::Parties::ParseInvite(r.body, party, from)) {
        r.kind = OKAY_MESSAGE_PARTY_INVITE;
        r.inviteFrom = from;
        r.body = "Party invite";
    }
}

/// The words for a chat's last line: "You: ..." when I sent it, "sam: ..." in a group (a party invite as "Party invite").
std::string LastLine(const std::string& who, const std::string& body) {
    std::string party, from;
    const std::string shown = okay::Parties::ParseInvite(body, party, from) ? std::string("Party invite") : body;
    return who.empty() ? shown : who + ": " + shown;
}

}  // namespace

extern "C" {

// ---- Messages ----------------------------------------------------------------------------------------------------------

int okay_account_chats_refresh(okay_account* a) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        a->chats.clear();
        a->chatUnread = 0;
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        a->ReadFriends();   // the names and who is online
        ReadBlocks(a);
        okay::Messages m(*a->svc);
        const std::string me = MyId(a);
        okaychat::SeenMarks marks = okaychat::ReadSeen(ChatSeenFile(a));
        // direct chats: the newest message with each person, and how many of theirs I have not seen
        const std::vector<okay::chat::UnreadRow> rows = m.UnreadRows();
        const okay::chat::UnreadSummary sum =
            okay::chat::CountUnread(rows, me, okay::chat::SeenWithFloor(marks.dm, rows, marks.floor), a->blocked);
        std::vector<std::string> unknown;
        for (const auto& p : m.Conversations()) {
            if (a->blocked.count(p.uid)) continue;
            ChatRow r;
            r.key = "d:" + p.uid;
            r.peer = p.uid;
            r.title = p.uid;
            for (const auto& f : a->friends)
                if (f.id == p.uid) { r.title = f.name; r.online = f.online; }
            if (r.title == p.uid) unknown.push_back(p.uid);
            r.line = LastLine(p.lastMine ? "You" : "", p.lastBody);
            r.when = p.when;
            r.lastId = p.lastId;
            const auto u = sum.perPeer.find(p.uid);
            r.unread = u == sum.perPeer.end() ? 0 : u->second;
            a->chats.push_back(r);
        }
        if (!unknown.empty()) {   // people who are not friends (any more): their names from their profiles
            const okay::account::ApiResponse pr = okay::privacy::ProfilesGet(*a->svc, [&unknown](okay::backend::Query& q) {
                q.Select("id,username,display_name").In("id", unknown, okay::backend::ValueText::AsIs);
            });
            if (pr.ok)
                for (const std::string& o : okay::Messages::SplitObjects(pr.body)) {
                    const std::string id = okay::Messages::Field(o, "id");
                    std::string name = okay::account::PublicName(okay::Messages::Field(o, "display_name"));
                    if (name.empty()) name = okay::account::PublicName(okay::Messages::Field(o, "username"));
                    for (ChatRow& r : a->chats)
                        if (r.peer == id && !name.empty()) r.title = name;
                }
            for (ChatRow& r : a->chats)
                if (r.title == r.peer) r.title = "Someone";
        }
        // group chats: the last message and my last-read mark (the server keeps only that, so a group with something new
        // counts as one)
        const std::string myName = okay::account::PublicName(a->username);
        for (const auto& g : m.MyGroups()) {
            ChatRow r;
            r.key = "g:" + std::to_string(g.id);
            r.group = 1;
            r.groupId = g.id;
            r.members = g.members;
            r.title = g.title.empty() ? "Group of " + std::to_string(g.members) : g.title;
            const std::string who = okay::account::PublicName(g.lastSender);
            if (!g.lastBody.empty()) r.line = LastLine(who == myName ? "You" : who, g.lastBody);
            r.when = g.when;
            r.lastId = g.lastId;
            const auto seen = marks.group.find(g.id);
            const long mark = std::max(g.lastRead, std::max(marks.floor, seen == marks.group.end() ? 0L : seen->second));
            r.unread = g.lastId > mark && who != myName && !BlockedName(a, who) ? 1 : 0;
            a->chats.push_back(r);
        }
        SortChats(a->chats);
        Total(a);
        return (int)OKAY_OK;
    });
}
int okay_account_chat_count(okay_account* a) { return a ? (int)a->chats.size() : 0; }
int okay_account_chat(okay_account* a, int index, okay_chat_info* out) {
    if (!a || !out || index < 0 || index >= (int)a->chats.size()) return Fail(OKAY_ERR_ARGUMENT, "no such conversation");
    const ChatRow& r = a->chats[(std::size_t)index];
    out->key = r.key.c_str(); out->title = r.title.c_str(); out->line = r.line.c_str(); out->peer = r.peer.c_str();
    out->when = r.when; out->unread = r.unread; out->group = r.group; out->members = r.members; out->online = r.online;
    return OKAY_OK;
}
int okay_account_chat_unread(okay_account* a) { return a ? a->chatUnread : 0; }

int okay_account_chat_open(okay_account* a, const char* key) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        bool group = false; std::string peer; long gid = 0;
        if (!ParseKey(key, group, peer, gid)) return Fail(OKAY_ERR_ARGUMENT, "not a conversation");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        ReadBlocks(a);
        a->openChat = key;
        a->chatMessages.clear();
        okay::Messages m(*a->svc);
        const std::string me = MyId(a);
        std::string title;
        for (const ChatRow& r : a->chats)
            if (r.key == a->openChat) title = r.title;
        long newest = 0;
        if (!group) {
            if (title.empty())
                for (const auto& f : a->friends)
                    if (f.id == peer) title = f.name;
            for (const okay::DirectMessage& d : m.WithPage(peer, 0, 100)) {
                MessageRow r;
                r.id = d.id; r.when = d.when; r.body = d.body; r.mine = d.mine; r.edited = d.edited;
                r.sender = d.mine ? okay::account::PublicName(a->username) : title;
                r.senderId = d.mine ? me : peer;
                Classify(r);
                a->chatMessages.push_back(r);
                newest = std::max(newest, d.id);
            }
        } else {
            for (const auto& g : m.GroupThread(gid)) {
                if (!g.mine && (a->blocked.count(g.sender) || BlockedName(a, g.senderName))) continue;
                MessageRow r;
                r.id = g.id; r.when = g.when; r.body = g.body; r.mine = g.mine; r.edited = g.edited;
                r.sender = g.senderName; r.senderId = g.sender;
                Classify(r);
                a->chatMessages.push_back(r);
                newest = std::max(newest, g.id);
            }
        }
        // seen: the launcher's marks file (shared with the launcher and OkayConsole) and the server's read mark
        if (newest > 0) {
            okaychat::SeenMarks marks;
            if (group) marks.group[gid] = newest; else marks.dm[peer] = newest;
            okaychat::WriteSeen(ChatSeenFile(a), marks);   // folds in the file's own marks first (the newer id wins)
            if (group) m.MarkGroupRead(gid, newest); else m.MarkRead(peer, newest);
        }
        for (ChatRow& r : a->chats)
            if (r.key == a->openChat) r.unread = 0;
        Total(a);
        return (int)OKAY_OK;
    });
}
const char* okay_account_chat_current(okay_account* a) { return a ? a->openChat.c_str() : ""; }
int okay_account_chat_message_count(okay_account* a) { return a ? (int)a->chatMessages.size() : 0; }
int okay_account_chat_message(okay_account* a, int index, okay_message_info* out) {
    if (!a || !out || index < 0 || index >= (int)a->chatMessages.size()) return Fail(OKAY_ERR_ARGUMENT, "no such message");
    const MessageRow& r = a->chatMessages[(std::size_t)index];
    out->id = r.id; out->sender = r.sender.c_str(); out->sender_id = r.senderId.c_str(); out->body = r.body.c_str();
    out->when = r.when; out->mine = r.mine; out->edited = r.edited;
    out->kind = r.kind; out->invite_from = r.inviteFrom.c_str();
    return OKAY_OK;
}

int okay_account_chat_send(okay_account* a, const char* key, const char* body) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        bool group = false; std::string peer; long gid = 0;
        if (!ParseKey(key, group, peer, gid)) return Fail(OKAY_ERR_ARGUMENT, "not a conversation");
        std::string text = body ? body : "";
        while (!text.empty() && (text.back() == ' ' || text.back() == '\n')) text.pop_back();
        if (text.empty()) return a->Say(OKAY_ERR_ARGUMENT, "Write a message first.");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        okay::Messages m(*a->svc);
        // a client id makes a resend safe: the server keeps (sender, client id) once (docs/sql/chat_invites.sql)
        const bool ok = group ? m.SendGroup(gid, text, 0, okay::chat::MakeClientId()) : m.Send(peer, text, 0, okay::chat::MakeClientId());
        if (!ok) return a->Say(OKAY_ERR, m.LastSendError().empty() ? "The message could not be sent. Check the connection and try again." : m.LastSendError());
        if (a->openChat == key) okay_account_chat_open(a, key);   // the conversation again, with the new message in it
        return a->Say(OKAY_OK, "Sent.");
    });
}

int okay_account_chat_start(okay_account* a, int64_t friend_row) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        if (a->friends.empty()) a->ReadFriends();
        for (const auto& f : a->friends)
            if (f.row == friend_row && !f.pending && !f.id.empty()) {
                const std::string key = "d:" + f.id;
                return okay_account_chat_open(a, key.c_str());
            }
        return Fail(OKAY_ERR_NOT_FOUND, "Only friends can be messaged from here.");
    });
}

int okay_account_group_create(okay_account* a, const char* title, const int64_t* friend_rows, int count) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        if (!friend_rows || count < 1) return a->Say(OKAY_ERR_ARGUMENT, "Pick at least one friend.");
        if (a->friends.empty()) a->ReadFriends();
        std::vector<std::string> uids;
        for (int i = 0; i < count; ++i)
            for (const auto& f : a->friends)
                if (f.row == friend_rows[i] && !f.pending && !f.id.empty() &&
                    std::find(uids.begin(), uids.end(), f.id) == uids.end())
                    uids.push_back(f.id);
        if (uids.empty()) return a->Say(OKAY_ERR_ARGUMENT, "Pick at least one friend.");
        const long id = okay::Messages(*a->svc).CreateGroup(title ? title : "", uids);
        if (id <= 0) return a->Say(OKAY_ERR, "The group could not be made. Check the connection and try again.");
        const std::string key = "g:" + std::to_string(id);
        okay_account_chats_refresh(a);
        okay_account_chat_open(a, key.c_str());
        return a->Say(OKAY_OK, "Group made.");
    });
}

// ---- reports and blocks ------------------------------------------------------------------------------------------------

int okay_report_reason_count(void) { int n = 0; okayrep::Reasons(n); return n; }
const char* okay_report_reason_key(int index) {
    int n = 0; const okayrep::Reason* r = okayrep::Reasons(n);
    return index >= 0 && index < n ? r[index].key : "";
}
const char* okay_report_reason_label(int index) {
    int n = 0; const okayrep::Reason* r = okayrep::Reasons(n);
    return index >= 0 && index < n ? r[index].label : "";
}

int okay_account_report(okay_account* a, const char* kind, const char* id, const char* reason, const char* note) {
    return Guard([&] {
        if (!a || !kind || !id || !reason) return Fail(OKAY_ERR_ARGUMENT, "null account, kind, id or reason");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, okayrep::Message(okayrep::Outcome::SignedOut));
        static const okayrep::Target kinds[] = {okayrep::Target::User, okayrep::Target::Message, okayrep::Target::GroupMessage,
                                                okayrep::Target::ForumThread, okayrep::Target::ForumPost, okayrep::Target::Server,
                                                okayrep::Target::MarketItem};
        const okayrep::Target* t = nullptr;
        for (const okayrep::Target& k : kinds)
            if (std::string(okayrep::TargetKey(k)) == kind) t = &k;
        if (!t) return Fail(OKAY_ERR_ARGUMENT, std::string("no report kind ") + kind);
        okayrep::Request req;
        std::string err;
        if (!okayrep::Build(*t, id, reason, note ? note : "", MyId(a), req, &err)) return a->Say(OKAY_ERR_ARGUMENT, err);
        const okay::account::ApiResponse r = okayac::backend::Send(*a->svc, req);
        const okayrep::Outcome o = okayrep::Classify(r.reached ? r.status : 0, r.body);
        return a->Say(okayrep::Accepted(o) ? OKAY_OK : OKAY_ERR, okayrep::Message(o));
    });
}

int okay_account_block(okay_account* a, const char* account_id, const char* name) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        std::string uid = account_id ? account_id : "";
        const std::string who = name ? name : "";
        if (uid.empty() && !who.empty()) uid = okay::Forums(*a->svc).UidFor(who);   // a forum author: found by name
        if (uid.empty()) return a->Say(OKAY_ERR_NOT_FOUND, "That player could not be found.");
        if (uid == MyId(a)) return a->Say(OKAY_ERR_ARGUMENT, "You can't block yourself.");
        ReadBlocks(a);
        const okay::BlockList::Outcome o = okay::BlockList(*a->svc).Block(uid, who);
        if (!o.ok) return a->Say(OKAY_ERR, o.message);
        a->blocked.insert(uid);
        if (!who.empty()) a->blockedNames[uid] = who;
        // out of every list now
        a->chats.erase(std::remove_if(a->chats.begin(), a->chats.end(), [&](const ChatRow& r) { return r.peer == uid; }), a->chats.end());
        Total(a);
        return a->Say(OKAY_OK, "Blocked " + (who.empty() ? std::string("them") : who) +
                                   ". They can't message you, and you won't see their messages, posts or servers.");
    });
}

int okay_account_unblock(okay_account* a, const char* account_id) {
    return Guard([&] {
        if (!a || !account_id || !*account_id) return Fail(OKAY_ERR_ARGUMENT, "null account or id");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        const okay::BlockList::Outcome o = okay::BlockList(*a->svc).Unblock(account_id);
        if (!o.ok) return a->Say(OKAY_ERR, o.message);
        a->blocked.erase(account_id);
        a->blockedNames.erase(account_id);
        return a->Say(OKAY_OK, "Unblocked.");
    });
}

int okay_account_is_blocked(okay_account* a, const char* account_id) {
    if (!a || !account_id) return 0;
    Guard([&] { ReadBlocks(a); return 0; });
    return a->blocked.count(account_id) ? 1 : 0;
}

// ---- forums --------------------------------------------------------------------------------------------------------------

int okay_account_forums_refresh(okay_account* a) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        ReadBlocks(a);
        okay::Forums f(*a->svc);
        bool supported = false;
        const std::vector<okay::ForumSection> secs = f.Sections(&supported);
        std::vector<okay::ForumThread> threads = f.Threads();
        const std::map<long, int> replies = f.CommentCounts();
        a->forumThreads.clear();
        for (okay::ForumThread& t : threads) {
            if (BlockedName(a, t.author)) continue;
            const auto c = replies.find(t.id);
            t.comments = c == replies.end() ? 0 : c->second;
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
        a->sections.push_back(general);
        for (const okay::ForumSection& s : secs) {
            SectionRow r;
            r.id = s.id; r.name = s.name.empty() ? s.slug : s.name; r.description = s.description;
            r.members = s.members; r.joined = s.myRole.empty() ? 0 : 1; r.banned = s.banned ? 1 : 0;
            a->sections.push_back(r);
        }
        for (SectionRow& r : a->sections) {
            r.threads = 0;
            for (const auto& t : a->forumThreads) r.threads += t.sectionId == r.id;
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
    return OKAY_OK;
}

int okay_account_forum_threads_in(okay_account* a, int64_t section) {
    if (!a) return 0;
    a->threadView.clear();
    for (const auto& t : a->forumThreads)
        if (t.sectionId == (long)section) a->threadView.push_back(t);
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
    const okay::ForumThread& t = a->threadView[(std::size_t)index];
    out->id = t.id; out->section = t.sectionId; out->title = t.title.c_str(); out->author = t.author.c_str();
    out->body = t.body.c_str(); out->when = t.when; out->replies = t.comments; out->pinned = t.pinned; out->locked = t.locked;
    return OKAY_OK;
}

int okay_account_forum_posts_refresh(okay_account* a, int64_t thread) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        if (thread <= 0) return Fail(OKAY_ERR_ARGUMENT, "no such thread");
        ReadBlocks(a);
        a->openThread = thread;
        a->forumPosts.clear();
        for (const okay::ForumPost& p : okay::Forums(*a->svc).Posts((long)thread))
            if (!BlockedName(a, p.author)) a->forumPosts.push_back(p);
        return (int)OKAY_OK;
    });
}
int okay_account_forum_post_count(okay_account* a) { return a ? (int)a->forumPosts.size() : 0; }
int okay_account_forum_post(okay_account* a, int index, okay_forum_post_info* out) {
    if (!a || !out || index < 0 || index >= (int)a->forumPosts.size()) return Fail(OKAY_ERR_ARGUMENT, "no such post");
    const okay::ForumPost& p = a->forumPosts[(std::size_t)index];
    out->id = p.id; out->author = p.author.c_str(); out->body = p.body.c_str(); out->when = p.when;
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
        for (auto& t : a->forumThreads)
            if (t.id == (long)thread) t.comments = (int)a->forumPosts.size();
        return a->Say(OKAY_OK, "Replied.");
    });
}

// ---- game servers --------------------------------------------------------------------------------------------------------

int okay_account_servers_refresh(okay_account* a, const char* game) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        a->servers.clear();
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in to see game servers.");
        ReadBlocks(a);
        for (const okay::GameSession& g : okay::Matchmaking::BrowseWith(*a->svc, game ? game : "")) {
            if (!g.hostId.empty() && a->blocked.count(g.hostId)) continue;
            ServerRow r;
            r.name = g.name.empty() ? g.hostAddr : g.name;
            r.game = g.game; r.map = g.map; r.region = g.region; r.host = g.hostId;
            r.address = g.hostAddr + ":" + std::to_string(g.port);   // as the launcher's list writes it (ServerInfo::Address)
            r.players = g.players; r.maxPlayers = g.maxPlayers; r.password = g.hasPassword; r.dedicated = g.dedicated;
            okay::JoinLink l;
            l.game = g.game; l.addr = r.address; l.room = g.room; l.name = g.name;
            l.players = g.players; l.maxPlayers = g.maxPlayers;
            l.needsPassword = g.hasPassword;
            if (g.dedicated) l.target = "dedicated";
            r.link = l.Format();
            a->servers.push_back(r);
        }
        return (int)OKAY_OK;
    });
}
int okay_account_server_count(okay_account* a) { return a ? (int)a->servers.size() : 0; }
int okay_account_server(okay_account* a, int index, okay_game_server_info* out) {
    if (!a || !out || index < 0 || index >= (int)a->servers.size()) return Fail(OKAY_ERR_ARGUMENT, "no such server");
    const ServerRow& r = a->servers[(std::size_t)index];
    out->name = r.name.c_str(); out->game = r.game.c_str(); out->map = r.map.c_str(); out->region = r.region.c_str();
    out->address = r.address.c_str(); out->join_link = r.link.c_str(); out->host_id = r.host.c_str();
    out->players = r.players; out->max_players = r.maxPlayers; out->password = r.password; out->dedicated = r.dedicated;
    return OKAY_OK;
}

}  // extern "C"

// Shared with Marketplace.cpp (AccountState.hpp): the block list and my id, read the same way for the Marketplace's lists.
void okay::capi::ReadBlocksOf(okay_account* a) { ReadBlocks(a); }
bool okay::capi::BlockedNameOf(const okay_account* a, const std::string& name) { return BlockedName(a, name); }
const std::string& okay::capi::MyIdOf(okay_account* a) { return MyId(a); }
