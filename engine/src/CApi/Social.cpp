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
#include "okay/Platform/TextFilter.hpp"
#include "ChatEmoji.hpp"      // shared/: the reaction palette (its keys)

#include "okay/Core/StringId.hpp"
#include "okay/Core/StringUtil.hpp"
#include "okay/Core/Utf8.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using okay::capi::ChatRow;
using okay::capi::Fail;
using okay::capi::Guard;
using okay::capi::MemberRow;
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

/// The Messages list's order: pinned conversations first, then the newest conversation first (as a phone's messages app),
/// then the newest message id.
void SortChats(std::vector<ChatRow>& rows) {
    std::stable_sort(rows.begin(), rows.end(), [](const ChatRow& x, const ChatRow& y) {
        if (x.pinned != y.pinned) return x.pinned > y.pinned;
        if (x.when != y.when) return x.when > y.when;
        return x.lastId > y.lastId;
    });
}

// ---- this device's marks on conversations: pinned, muted, marked unread, archived ----
// chat_flags_<account>.cfg beside the seen marks (shared/ChatSeen.hpp): one line per mark, "pin <key>", "mute <key>",
// "unread <key>", "archive <key>". The launcher keeps its pins, mutes and archive in launcher.cfg (pinchat=, mutechat=,
// archivechat=); a phone has no launcher.
struct ChatFlags { std::set<std::string> pin, mute, unread, archive; };
fs::path ChatFlagsFile(const okay_account* a) { return a->dir / ("chat_flags_" + okaychat::SafeUserFileName(a->username) + ".cfg"); }
ChatFlags ReadFlags(const okay_account* a) {
    ChatFlags f;
    std::ifstream in(ChatFlagsFile(a));
    std::string word, key;
    while (in >> word >> key) {
        if (word == "pin") f.pin.insert(key);
        else if (word == "mute") f.mute.insert(key);
        else if (word == "unread") f.unread.insert(key);
        else if (word == "archive") f.archive.insert(key);
    }
    return f;
}
/// Write `text` to `file` through a temporary file renamed over it.
bool WriteWhole(const okay_account* a, const fs::path& file, const std::string& text) {
    std::error_code ec;
    fs::create_directories(a->dir, ec);
    const fs::path tmp = file.string() + ".tmp";
    {
        std::ofstream out(tmp, std::ios::trunc | std::ios::binary);
        if (!out) return false;
        out << text;
        if (!out) return false;
    }
    fs::rename(tmp, file, ec);
    return !ec;
}
bool WriteFlags(const okay_account* a, const ChatFlags& f) {
    std::string t;
    for (const auto& k : f.pin) t += "pin " + k + "\n";
    for (const auto& k : f.mute) t += "mute " + k + "\n";
    for (const auto& k : f.unread) t += "unread " + k + "\n";
    for (const auto& k : f.archive) t += "archive " + k + "\n";
    return WriteWhole(a, ChatFlagsFile(a), t);
}
void ApplyFlags(okay_account* a) {
    const ChatFlags f = ReadFlags(a);
    for (ChatRow& r : a->chats) {
        r.pinned = f.pin.count(r.key) ? 1 : 0;
        r.muted = f.mute.count(r.key) ? 1 : 0;
        r.markedUnread = f.unread.count(r.key) ? 1 : 0;
        r.archived = f.archive.count(r.key) ? 1 : 0;
    }
}

// ---- starred (saved) messages, kept on this device ----
// chat_starred_<account>.cfg: one tab-separated line per message, "<chat key>\t<id>\t<when>\t<chat title>\t<sender>\t<words>"
// (tabs and line breaks in the words become spaces). The launcher keeps its own in launcher.cfg (star=); a phone has none.
fs::path StarFile(const okay_account* a) { return a->dir / ("chat_starred_" + okaychat::SafeUserFileName(a->username) + ".cfg"); }
std::string OneLine(std::string s) {
    for (char& c : s) if (c == '\t' || c == '\n' || c == '\r') c = ' ';
    return s;
}
std::vector<okay::capi::StarRow> ReadStars(const okay_account* a) {
    std::vector<okay::capi::StarRow> out;
    std::ifstream in(StarFile(a));
    std::string line;
    while (std::getline(in, line)) {
        std::vector<std::string> p;
        std::size_t at = 0;
        for (int i = 0; i < 5; ++i) {
            const std::size_t t = line.find('\t', at);
            if (t == std::string::npos) break;
            p.push_back(line.substr(at, t - at));
            at = t + 1;
        }
        if (p.size() < 5) continue;
        okay::capi::StarRow r;
        r.key = p[0]; r.id = std::atoll(p[1].c_str()); r.when = std::atoll(p[2].c_str()); r.chat = p[3]; r.sender = p[4];
        r.body = line.substr(at);
        if (r.id > 0) out.push_back(r);
    }
    return out;
}
bool WriteStars(const okay_account* a, const std::vector<okay::capi::StarRow>& rows) {
    std::string t;
    for (const auto& r : rows)
        t += OneLine(r.key) + "\t" + std::to_string(r.id) + "\t" + std::to_string(r.when) + "\t" + OneLine(r.chat) + "\t" +
             OneLine(r.sender) + "\t" + OneLine(r.body) + "\n";
    return WriteWhole(a, StarFile(a), t);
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

/// Add up the unread numbers of the list: a muted or archived conversation does not count; one marked unread by hand counts one.
void Total(okay_account* a) {
    a->chatUnread = 0;
    for (const ChatRow& r : a->chats)
        if (!r.muted && !r.archived) a->chatUnread += std::max(r.unread, r.markedUnread);
}

/// A message's kind and the words it shows: a party invite (okay::Parties::InviteBody) shows as "Party invite" with who sent it,
/// never its raw party id; anything else is text as it was written.
void Classify(MessageRow& r) {
    r.raw = r.body;
    r.kind = OKAY_MESSAGE_TEXT;
    r.inviteFrom.clear(); r.mediaUrl.clear(); r.fileName.clear(); r.fileSize.clear();
    std::string party, from;
    okay::chat::FileMessage file;
    std::string t = r.body;
    while (!t.empty() && (t.back() == ' ' || t.back() == '\n')) t.pop_back();
    while (!t.empty() && (t.front() == ' ' || t.front() == '\n')) t.erase(0, 1);
    if (okay::Parties::ParseInvite(r.body, party, from)) {
        r.kind = OKAY_MESSAGE_PARTY_INVITE;
        r.inviteFrom = from;
        r.body = "Party invite";
    } else if (okay::chat::ParseFileMessage(t, file)) {   // "[File] name (size) url" (okay::Messages::FileMessageBody)
        r.kind = OKAY_MESSAGE_FILE;
        r.mediaUrl = file.url; r.fileName = file.name; r.fileSize = file.size;
    } else if (!t.empty() && okay::chat::FirstImageUrl(t) == t) {   // a picture sent as its bare address, as the launcher sends one
        r.kind = OKAY_MESSAGE_IMAGE;
        r.mediaUrl = t;
    }
}

/// What a quote of a message says: its words on one line, at most 90 characters ("Photo", "File: name", "Party invite").
std::string QuoteOf(const MessageRow& m) {
    if (m.kind == OKAY_MESSAGE_IMAGE) return "Photo";
    if (m.kind == OKAY_MESSAGE_FILE) return "File: " + m.fileName;
    std::string s;
    for (char c : m.body) s += (c == '\n' || c == '\r') ? ' ' : c;
    if (okay::utf8::Length(s) > 90) s = okay::utf8::Truncate(s, 89) + "\xE2\x80\xA6";
    return s;
}

/// The scope a reaction, an edit or a pin of the open conversation is stored under ("dm" or "group").
std::string ScopeOf(const okay_account* a) { return a->openChat.rfind("g:", 0) == 0 ? "group" : "dm"; }

/// A downloaded chat picture's place on this device: chat_images/<a hash of its address><its ending> in the account's folder.
fs::path ImageCacheFile(const okay_account* a, const std::string& url) {
    const unsigned long long h = okay::StringId::HashOf(url);   // a file name, not a secret
    std::string low = url;
    for (auto& c : low) c = (char)std::tolower((unsigned char)c);
    const std::size_t q = low.find('?');
    if (q != std::string::npos) low.erase(q);
    std::string ext = fs::path(low).extension().string();
    if (ext.size() > 5) ext.clear();
    char name[32];
    std::snprintf(name, sizeof name, "%016llx", h);
    return a->dir / "chat_images" / (std::string(name) + ext);
}

/// Download the pictures of the messages read (once: kept in chat_images/), only from this server's chat files: a picture
/// address somewhere else is not fetched (it would tell that site who reads the chat), the app shows it as a link.
void FetchImages(okay_account* a) {
    const auto storage = a->svc->Storage();
    const std::string prefix = storage.PublicUrl("chat", "");
    std::error_code ec;
    for (MessageRow& r : a->chatMessages) {
        if (r.kind != OKAY_MESSAGE_IMAGE || !r.mediaPath.empty()) continue;
        const fs::path file = ImageCacheFile(a, r.mediaUrl);
        if (fs::exists(file, ec)) { r.mediaPath = file.string(); continue; }
        if (prefix.empty() || r.mediaUrl.rfind(prefix, 0) != 0) continue;
        const okay::backend::Response got = a->svc->Storage().ReadPublic("chat", r.mediaUrl.substr(prefix.size()));
        if (!got.ok || got.body.empty() || got.body.size() > 26214400) continue;   // the bucket's own limit (chat_media.sql)
        fs::create_directories(file.parent_path(), ec);
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        out.write(got.body.data(), (std::streamsize)got.body.size());
        if (out) r.mediaPath = file.string();
    }
}

/// The quotes, the reactions (one request for the messages held), the pictures and, in a direct chat, Sent / Delivered /
/// Seen and whether they are typing.
void Decorate(okay_account* a, bool group, const std::string& peer) {
    okay::Messages m(*a->svc);
    const std::string me = MyId(a);
    std::map<long long, const MessageRow*> byId;
    for (const MessageRow& r : a->chatMessages) byId[r.id] = &r;
    std::vector<long> ids;
    for (MessageRow& r : a->chatMessages) {
        ids.push_back((long)r.id);
        r.replySender.clear(); r.replyBody.clear();
        const auto q = r.replyTo > 0 ? byId.find(r.replyTo) : byId.end();
        if (q != byId.end()) { r.replySender = q->second->mine ? "You" : q->second->sender; r.replyBody = QuoteOf(*q->second); }
    }
    // reactions: counted per key (the most first, then the palette's order), mine apart
    std::map<long long, std::map<std::string, int>> counts;
    std::map<long long, std::set<std::string>> mine;
    for (const auto& x : m.ReactionsFor(group ? "group" : "dm", ids)) {
        if (!x.reactor.empty() && x.reactor != me && a->blocked.count(x.reactor)) continue;
        ++counts[x.target][x.emoji];
        if (!me.empty() && x.reactor == me) mine[x.target].insert(x.emoji);
    }
    auto rank = [](const std::string& k) {
        int i = 0;
        for (const auto& d : okaychat::kReactions) { if (k == d.key) return i; ++i; }
        return i;
    };
    for (MessageRow& r : a->chatMessages) {
        r.reactions.clear(); r.myReactions.clear();
        const auto c = counts.find(r.id);
        if (c != counts.end()) {
            std::vector<std::pair<std::string, int>> v(c->second.begin(), c->second.end());
            std::stable_sort(v.begin(), v.end(), [&](const auto& x, const auto& y) {
                return x.second != y.second ? x.second > y.second : rank(x.first) < rank(y.first);
            });
            for (const auto& kv : v) r.reactions += (r.reactions.empty() ? "" : ",") + kv.first + ":" + std::to_string(kv.second);
        }
        const auto my = mine.find(r.id);
        if (my != mine.end())
            for (const auto& k : my->second) r.myReactions += (r.myReactions.empty() ? "" : ",") + k;
    }
    // pinned in this chat (message_pins, shared by everyone in it; chat_extras.sql) and starred on this device
    std::set<long long> pinned, starred;
    bool pinsKnown = true;
    for (const auto& p : m.Pins(group ? "group" : "dm", &pinsKnown)) pinned.insert(p.id);
    for (const auto& st : ReadStars(a))
        if (st.key == a->openChat) starred.insert(st.id);
    for (MessageRow& r : a->chatMessages) { r.pinned = pinned.count(r.id) ? 1 : 0; r.starred = starred.count(r.id) ? 1 : 0; }
    FetchImages(a);
    a->peerTyping = 0;
    if (group || peer.empty()) {
        for (MessageRow& r : a->chatMessages) r.receipt = OKAY_RECEIPT_NONE;
        return;
    }
    bool waiting = false;   // a message of mine they have not read yet: only then is their last time online asked
    const okay::Messages::PeerState st = m.PeerStateOf(peer, false);
    a->peerRead = st.readId;
    for (const MessageRow& r : a->chatMessages) waiting = waiting || (r.mine && r.id > a->peerRead);
    if (waiting && st.ok) a->peerSeenAt = m.PeerStateOf(peer, true).lastSeen;
    for (MessageRow& r : a->chatMessages) {
        if (!r.mine) { r.receipt = OKAY_RECEIPT_NONE; continue; }
        r.receipt = r.id <= a->peerRead ? OKAY_RECEIPT_SEEN : a->peerSeenAt >= r.when ? OKAY_RECEIPT_DELIVERED : OKAY_RECEIPT_SENT;
    }
    if (m.TypingSupport() != okay::Messages::Support::Missing) a->peerTyping = m.PeerTyping(peer) ? 1 : 0;
}

/// One page of the open conversation as rows: up to `limit` messages before `beforeId` (0 = the newest), oldest first, the
/// people I blocked left out of a group.
std::vector<MessageRow> ReadPage(okay_account* a, bool group, const std::string& peer, long gid, long beforeId, int limit,
                                 bool* hasMore, const std::string& title) {
    okay::Messages m(*a->svc);
    const std::string me = MyId(a);
    std::vector<MessageRow> out;
    if (!group) {
        for (const okay::DirectMessage& d : m.WithPage(peer, beforeId, limit, hasMore)) {
            MessageRow r;
            r.id = d.id; r.when = d.when; r.body = d.body; r.mine = d.mine; r.edited = d.edited; r.replyTo = d.replyTo;
            r.sender = d.mine ? okay::account::PublicName(a->username) : title;
            r.senderId = d.mine ? me : peer;
            Classify(r);
            out.push_back(r);
        }
    } else {
        for (const auto& g : m.GroupPage(gid, beforeId, limit, hasMore)) {
            if (!g.mine && (a->blocked.count(g.sender) || BlockedName(a, g.senderName))) continue;
            MessageRow r;
            r.id = g.id; r.when = g.when; r.body = g.body; r.mine = g.mine; r.edited = g.edited; r.replyTo = g.replyTo;
            r.sender = g.senderName; r.senderId = g.sender;
            Classify(r);
            out.push_back(r);
        }
    }
    return out;
}

/// The open conversation's title (from the list, or the friend's name).
std::string OpenTitle(okay_account* a, bool group, const std::string& peer) {
    for (const ChatRow& r : a->chats)
        if (r.key == a->openChat) return r.title;
    if (!group)
        for (const auto& f : a->friends)
            if (f.id == peer) return f.name;
    return std::string();
}

/// Mark the open conversation seen up to `newest`: the launcher's marks file and the server's read mark.
void MarkSeen(okay_account* a, bool group, const std::string& peer, long gid, long long newest) {
    if (newest <= 0) return;
    okaychat::SeenMarks marks;
    if (group) marks.group[gid] = (long)newest; else marks.dm[peer] = (long)newest;
    okaychat::WriteSeen(ChatSeenFile(a), marks);   // folds in the file's own marks first (the newer id wins)
    okay::Messages m(*a->svc);
    if (group) m.MarkGroupRead(gid, (long)newest); else m.MarkRead(peer, (long)newest);
}

/// Read the newest page again and fold it into what is held (new messages, edits; a message of that page that is gone was
/// taken back), then the quotes, reactions and receipts. A text that changes when anything shown changed.
std::string Signature(const okay_account* a) {
    std::string s = std::to_string(a->peerTyping);
    for (const MessageRow& r : a->chatMessages)
        s += "|" + std::to_string(r.id) + ":" + std::to_string(r.edited) + ":" + std::to_string(r.receipt) + ":" + std::to_string(r.pinned) + ":" + r.reactions + ":" +
             r.myReactions + ":" + std::to_string(r.raw.size()) + r.raw.substr(0, 32) + ":" + (r.mediaPath.empty() ? "" : "p");
    return s;
}
void Reload(okay_account* a) {
    bool group = false; std::string peer; long gid = 0;
    if (!ParseKey(a->openChat.c_str(), group, peer, gid)) return;
    bool more = false;
    std::vector<MessageRow> fresh = ReadPage(a, group, peer, gid, 0, 50, &more, OpenTitle(a, group, peer));
    if (!fresh.empty()) {   // nothing read (no answer): what is held stays
        const long long low = fresh.empty() ? 0 : fresh.front().id;
        std::set<long long> got;
        for (const MessageRow& r : fresh) got.insert(r.id);
        a->chatMessages.erase(std::remove_if(a->chatMessages.begin(), a->chatMessages.end(),
                                             [&](const MessageRow& r) { return r.id >= low && !got.count(r.id); }),
                              a->chatMessages.end());
        okay::chat::MergeById(a->chatMessages, fresh);   // the older pages read before stay
        if (a->chatMessages.size() == fresh.size()) a->chatHasOlder = more;
    }
    long long newest = 0;
    for (const MessageRow& r : a->chatMessages) newest = std::max(newest, r.id);
    MarkSeen(a, group, peer, gid, newest);
    Decorate(a, group, peer);
}

/// The row of the open conversation with this id (nullptr when none).
MessageRow* HeldMessage(okay_account* a, long long id) {
    for (MessageRow& r : a->chatMessages)
        if (r.id == id) return &r;
    return nullptr;
}

/// The group's row of the list for "g:<id>" (nullptr when the list has none).
ChatRow* ChatOf(okay_account* a, const std::string& key) {
    for (ChatRow& r : a->chats)
        if (r.key == key) return &r;
    return nullptr;
}

/// The words for a chat's last line: "You: ..." when I sent it, "sam: ..." in a group (a party invite as "Party invite").
std::string LastLine(const std::string& who, const std::string& body) {
    std::string party, from;
    okay::chat::FileMessage file;
    std::string t = body;
    while (!t.empty() && (t.back() == ' ' || t.back() == '\n')) t.pop_back();
    const std::string shown = okay::Parties::ParseInvite(body, party, from) ? std::string("Party invite")
                            : okay::chat::ParseFileMessage(t, file)        ? "File: " + file.name
                            : (!t.empty() && okay::chat::FirstImageUrl(t) == t) ? std::string("Photo")
                                                                            : body;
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
            r.owner = g.owner;
            r.mine = !me.empty() && g.owner == me ? 1 : 0;
            const auto seen = marks.group.find(g.id);
            const long mark = std::max(g.lastRead, std::max(marks.floor, seen == marks.group.end() ? 0L : seen->second));
            r.unread = g.lastId > mark && who != myName && !BlockedName(a, who) ? 1 : 0;
            a->chats.push_back(r);
        }
        ApplyFlags(a);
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
    out->pinned = r.pinned; out->muted = r.muted; out->marked_unread = r.markedUnread; out->owner = r.mine;
    out->archived = r.archived;
    return OKAY_OK;
}
int okay_account_chat_unread(okay_account* a) { return a ? a->chatUnread : 0; }

int okay_account_chat_set_flag(okay_account* a, const char* key, int flag, int on) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        bool group = false; std::string peer; long gid = 0;
        if (!ParseKey(key, group, peer, gid)) return Fail(OKAY_ERR_ARGUMENT, "not a conversation");
        if (flag != OKAY_CHAT_PINNED && flag != OKAY_CHAT_MUTED && flag != OKAY_CHAT_MARKED_UNREAD && flag != OKAY_CHAT_ARCHIVED)
            return Fail(OKAY_ERR_ARGUMENT, "no such mark");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        ChatFlags f = ReadFlags(a);
        std::set<std::string>& set = flag == OKAY_CHAT_PINNED ? f.pin : flag == OKAY_CHAT_MUTED ? f.mute
                                   : flag == OKAY_CHAT_ARCHIVED ? f.archive : f.unread;
        if (on) set.insert(key); else set.erase(key);
        if (!WriteFlags(a, f)) return a->Say(OKAY_ERR, "That could not be saved on this device.");
        ApplyFlags(a);
        SortChats(a->chats);
        Total(a);
        const char* words = flag == OKAY_CHAT_PINNED ? (on ? "Pinned." : "Unpinned.")
                          : flag == OKAY_CHAT_MUTED  ? (on ? "Muted." : "Unmuted.")
                          : flag == OKAY_CHAT_ARCHIVED ? (on ? "Archived." : "Moved back to your chats.")
                                                     : (on ? "Marked unread." : "Marked read.");
        return a->Say(OKAY_OK, words);
    });
}

int okay_account_chat_open(okay_account* a, const char* key) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        bool group = false; std::string peer; long gid = 0;
        if (!ParseKey(key, group, peer, gid)) return Fail(OKAY_ERR_ARGUMENT, "not a conversation");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        ReadBlocks(a);
        a->openChat = key;
        a->chatMessages.clear();
        a->peerTyping = 0; a->peerRead = a->peerSeenAt = 0;
        bool more = false;
        a->chatMessages = ReadPage(a, group, peer, gid, 0, 50, &more, OpenTitle(a, group, peer));
        a->chatHasOlder = more;
        long long newest = 0;
        for (const MessageRow& r : a->chatMessages) newest = std::max(newest, r.id);
        // seen: the launcher's marks file (shared with the launcher and OkayConsole) and the server's read mark
        MarkSeen(a, group, peer, gid, newest);
        Decorate(a, group, peer);
        // opened: no longer marked unread by hand
        ChatFlags f = ReadFlags(a);
        if (f.unread.erase(a->openChat)) WriteFlags(a, f);
        for (ChatRow& r : a->chats)
            if (r.key == a->openChat) { r.unread = 0; r.markedUnread = 0; }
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
    out->reply_to = r.replyTo; out->reply_sender = r.replySender.c_str(); out->reply_body = r.replyBody.c_str();
    out->reactions = r.reactions.c_str(); out->my_reactions = r.myReactions.c_str();
    out->media_url = r.mediaUrl.c_str(); out->media_path = r.mediaPath.c_str();
    out->file_name = r.fileName.c_str(); out->file_size = r.fileSize.c_str();
    out->receipt = r.receipt;
    out->pinned = r.pinned; out->starred = r.starred;
    return OKAY_OK;
}

int okay_account_chat_pin(okay_account* a, int64_t id, int on) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        MessageRow* r = HeldMessage(a, id);
        if (!r) return a->Say(OKAY_ERR_NOT_FOUND, "That message is not in this conversation.");
        okay::Messages m(*a->svc);
        if (!m.Pin(ScopeOf(a), (long)id, on != 0)) {
            bool known = true;
            m.Pins(ScopeOf(a), &known);
            return a->Say(OKAY_ERR, known ? "The pin could not be saved. Check the connection and try again."
                                           : "Pinned messages aren't set up on the server yet (docs/sql/chat_extras.sql).");
        }
        r->pinned = on ? 1 : 0;
        return a->Say(OKAY_OK, on ? "Pinned for everyone in this chat." : "Unpinned.");
    });
}

int okay_account_chat_star(okay_account* a, int64_t id, int on) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        MessageRow* r = HeldMessage(a, id);
        if (!r) return a->Say(OKAY_ERR_NOT_FOUND, "That message is not in this conversation.");
        std::vector<okay::capi::StarRow> rows = ReadStars(a);
        rows.erase(std::remove_if(rows.begin(), rows.end(), [&](const okay::capi::StarRow& x) { return x.key == a->openChat && x.id == id; }),
                   rows.end());
        if (on) {
            okay::capi::StarRow x;
            x.key = a->openChat; x.id = id; x.when = r->when; x.sender = r->sender; x.body = QuoteOf(*r);
            const ChatRow* c = ChatOf(a, a->openChat);
            x.chat = c ? c->title : r->sender;
            rows.insert(rows.begin(), x);   // the newest saved first
        }
        if (!WriteStars(a, rows)) return a->Say(OKAY_ERR, "That could not be saved on this device.");
        r->starred = on ? 1 : 0;
        return a->Say(OKAY_OK, on ? "Saved." : "Removed from saved messages.");
    });
}

int okay_account_starred_count(okay_account* a) {
    if (!a) return 0;
    a->stars = ReadStars(a);
    return (int)a->stars.size();
}
int okay_account_starred(okay_account* a, int index, okay_starred_info* out) {
    if (!a || !out || index < 0 || index >= (int)a->stars.size()) return Fail(OKAY_ERR_ARGUMENT, "no such saved message");
    const okay::capi::StarRow& r = a->stars[(std::size_t)index];
    out->key = r.key.c_str(); out->id = r.id; out->when = r.when; out->chat = r.chat.c_str(); out->sender = r.sender.c_str();
    out->body = r.body.c_str();
    return OKAY_OK;
}

int okay_account_chat_forward(okay_account* a, int64_t id, const char* to_key) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        bool group = false; std::string peer; long gid = 0;
        if (!ParseKey(to_key, group, peer, gid)) return Fail(OKAY_ERR_ARGUMENT, "not a conversation");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        const MessageRow* r = HeldMessage(a, id);
        if (!r) return a->Say(OKAY_ERR_NOT_FOUND, "That message is not in this conversation.");
        if (r->kind == OKAY_MESSAGE_PARTY_INVITE) return a->Say(OKAY_ERR_REFUSED, "A party invite can't be forwarded.");
        const std::string body = r->raw;   // the words, the picture's or the file's address as they were sent
        okay::Messages m(*a->svc);
        const bool ok = group ? m.SendGroup(gid, body, 0, okay::chat::MakeClientId()) : m.Send(peer, body, 0, okay::chat::MakeClientId());
        if (!ok) return a->Say(OKAY_ERR, m.LastSendError().empty() ? "The message could not be forwarded. Check the connection and try again." : m.LastSendError());
        if (a->openChat == to_key) Reload(a);
        return a->Say(OKAY_OK, "Forwarded.");
    });
}

int okay_account_chat_older(okay_account* a) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        bool group = false; std::string peer; long gid = 0;
        if (!ParseKey(a->openChat.c_str(), group, peer, gid)) return Fail(OKAY_ERR_ARGUMENT, "no conversation is open");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        if (!a->chatHasOlder) return (int)OKAY_OK;
        bool more = false;
        const std::vector<MessageRow> older =
            ReadPage(a, group, peer, gid, okay::chat::OldestId(a->chatMessages), 50, &more, OpenTitle(a, group, peer));
        okay::chat::MergeById(a->chatMessages, older);
        a->chatHasOlder = more;
        Decorate(a, group, peer);
        return (int)OKAY_OK;
    });
}
int okay_account_chat_has_older(okay_account* a) { return a && a->chatHasOlder ? 1 : 0; }

int okay_account_chat_poll(okay_account* a) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        if (a->openChat.empty()) return Fail(OKAY_ERR_ARGUMENT, "no conversation is open");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        const std::string before = Signature(a);
        Reload(a);
        for (ChatRow& r : a->chats)
            if (r.key == a->openChat) r.unread = 0;
        Total(a);
        return Signature(a) == before ? 0 : 1;
    });
}

int okay_account_chat_typing(okay_account* a) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        bool group = false; std::string peer; long gid = 0;
        if (!ParseKey(a->openChat.c_str(), group, peer, gid) || group) return Fail(OKAY_ERR_ARGUMENT, "not a direct chat");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        return okay::Messages(*a->svc).SetTyping(peer) ? (int)OKAY_OK : (int)OKAY_ERR;
    });
}
int okay_account_chat_peer_typing(okay_account* a) { return a ? a->peerTyping : 0; }

int okay_account_chat_edit(okay_account* a, int64_t id, const char* body) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        std::string text = body ? body : "";
        while (!text.empty() && (text.back() == ' ' || text.back() == '\n')) text.pop_back();
        if (text.empty()) return a->Say(OKAY_ERR_ARGUMENT, "Write something first, or delete the message.");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        MessageRow* r = HeldMessage(a, id);
        if (!r) return a->Say(OKAY_ERR_NOT_FOUND, "That message is not in this conversation.");
        if (!r->mine) return a->Say(OKAY_ERR_REFUSED, "Only your own messages can be edited.");
        if (r->kind == OKAY_MESSAGE_PARTY_INVITE) return a->Say(OKAY_ERR_REFUSED, "An invite can't be edited.");
        if (text == r->raw) return a->Say(OKAY_OK, "");
        okay::Messages m(*a->svc);
        const std::string scope = ScopeOf(a);
        m.RecordEdit(scope, (long)id, r->raw);   // the edit history (chat_extras.sql); a server without it keeps none
        const bool ok = scope == "group" ? m.EditGroup((long)id, text) : m.Edit((long)id, text);
        if (!ok) {
            if (!okay::textfilter::Default().Allowed(text)) return a->Say(OKAY_ERR_REFUSED, okay::textfilter::RefusalText());
            return a->Say(OKAY_ERR, "The message could not be changed. Check the connection and try again.");
        }
        r->body = text; r->edited = 1;
        Classify(*r);
        bool group = false; std::string peer; long gid = 0;
        ParseKey(a->openChat.c_str(), group, peer, gid);
        Decorate(a, group, peer);
        return a->Say(OKAY_OK, "Edited.");
    });
}

int okay_account_chat_delete(okay_account* a, int64_t id) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        MessageRow* r = HeldMessage(a, id);
        if (!r) return a->Say(OKAY_ERR_NOT_FOUND, "That message is not in this conversation.");
        if (!r->mine) return a->Say(OKAY_ERR_REFUSED, "Only your own messages can be deleted for everyone.");
        okay::Messages m(*a->svc);
        const bool ok = ScopeOf(a) == "group" ? m.DeleteGroup((long)id) : m.Delete((long)id);
        if (!ok) return a->Say(OKAY_ERR, "The message could not be deleted. Check the connection and try again.");
        a->chatMessages.erase(std::remove_if(a->chatMessages.begin(), a->chatMessages.end(),
                                             [&](const MessageRow& x) { return x.id == id; }),
                              a->chatMessages.end());
        bool group = false; std::string peer; long gid = 0;
        ParseKey(a->openChat.c_str(), group, peer, gid);
        Decorate(a, group, peer);
        return a->Say(OKAY_OK, "Deleted for everyone.");
    });
}

int okay_account_chat_react(okay_account* a, int64_t id, const char* emoji, int on) {
    return Guard([&] {
        if (!a || !emoji) return Fail(OKAY_ERR_ARGUMENT, "null account or emoji");
        bool known = false;
        for (const auto& d : okaychat::kReactions) known = known || std::string(d.key) == emoji;
        if (!known) return Fail(OKAY_ERR_ARGUMENT, "not a reaction of the palette");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        if (!HeldMessage(a, id)) return a->Say(OKAY_ERR_NOT_FOUND, "That message is not in this conversation.");
        okay::Messages m(*a->svc);
        const bool ok = ScopeOf(a) == "group" ? m.GroupReact((long)id, emoji, on != 0) : m.React((long)id, emoji, on != 0);
        if (!ok) return a->Say(OKAY_ERR, "The reaction could not be saved. Check the connection and try again.");
        bool group = false; std::string peer; long gid = 0;
        ParseKey(a->openChat.c_str(), group, peer, gid);
        Decorate(a, group, peer);
        return a->Say(OKAY_OK, "");
    });
}

int okay_account_chat_send(okay_account* a, const char* key, const char* body) { return okay_account_chat_reply(a, key, body, 0); }

int okay_account_chat_reply(okay_account* a, const char* key, const char* body, int64_t reply_to) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        bool group = false; std::string peer; long gid = 0;
        if (!ParseKey(key, group, peer, gid)) return Fail(OKAY_ERR_ARGUMENT, "not a conversation");
        std::string text = body ? body : "";
        while (!text.empty() && (text.back() == ' ' || text.back() == '\n')) text.pop_back();
        if (text.empty()) return a->Say(OKAY_ERR_ARGUMENT, "Write a message first.");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        okay::Messages m(*a->svc);
        const long reply = reply_to > 0 ? (long)reply_to : 0;
        // a client id makes a resend safe: the server keeps (sender, client id) once (docs/sql/chat_invites.sql)
        const bool ok = group ? m.SendGroup(gid, text, reply, okay::chat::MakeClientId()) : m.Send(peer, text, reply, okay::chat::MakeClientId());
        if (!ok) return a->Say(OKAY_ERR, m.LastSendError().empty() ? "The message could not be sent. Check the connection and try again." : m.LastSendError());
        if (a->openChat == key) Reload(a);   // the conversation again, with the new message in it (older pages kept)
        return a->Say(OKAY_OK, "Sent.");
    });
}

int okay_account_chat_send_file(okay_account* a, const char* key, const char* path) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        bool group = false; std::string peer; long gid = 0;
        if (!ParseKey(key, group, peer, gid)) return Fail(OKAY_ERR_ARGUMENT, "not a conversation");
        const std::string file = path ? path : "";
        std::error_code ec;
        if (file.empty() || !fs::is_regular_file(file, ec)) return a->Say(OKAY_ERR_NOT_FOUND, "That file could not be found on this device.");
        const unsigned long long bytes = (unsigned long long)fs::file_size(file, ec);
        if (ec || bytes == 0) return a->Say(OKAY_ERR_ARGUMENT, "That file is empty.");
        if (bytes > 26214400ULL) return a->Say(OKAY_ERR_ARGUMENT, "That file is too big to send (25 MB at most).");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        okay::Messages m(*a->svc);
        std::string err;
        const std::string url = m.UploadChatFile(file, &err);
        if (url.empty()) return a->Say(OKAY_ERR, err.empty() ? std::string("The file could not be uploaded.") : err);
        const bool picture = okay::chat::FirstImageUrl(url) == url;
        if (picture) {   // shown at once from this device's copy, not downloaded again
            const fs::path cached = ImageCacheFile(a, url);
            fs::create_directories(cached.parent_path(), ec);
            fs::copy_file(file, cached, fs::copy_options::overwrite_existing, ec);
        }
        const std::string body = picture ? url : okay::Messages::FileMessageBody(fs::path(file).filename().string(), bytes, url);
        const int r = okay_account_chat_reply(a, key, body.c_str(), 0);
        if (r == OKAY_OK) a->Say(OKAY_OK, picture ? "Photo sent." : "File sent.");
        return r;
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

int okay_account_group_members_refresh(okay_account* a, const char* key) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        a->members.clear();
        bool group = false; std::string peer; long gid = 0;
        if (!ParseKey(key, group, peer, gid) || !group) return Fail(OKAY_ERR_ARGUMENT, "not a group");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        const std::string me = MyId(a);
        const ChatRow* row = ChatOf(a, key);
        const std::string owner = row ? row->owner : std::string();
        for (const auto& x : okay::Messages(*a->svc).GroupMembersInfo(gid)) {
            MemberRow r;
            r.id = x.uid;
            r.name = !x.name.empty() ? x.name : !x.username.empty() ? x.username : std::string("Someone");
            r.owner = (x.uid == owner || x.role == "owner") ? 1 : 0;
            r.me = x.uid == me ? 1 : 0;
            r.lastRead = x.lastRead;
            if (r.me) r.name += " (you)";
            a->members.push_back(r);
        }
        std::stable_sort(a->members.begin(), a->members.end(), [](const MemberRow& x, const MemberRow& y) {
            if (x.owner != y.owner) return x.owner > y.owner;
            return okay::str::LowerAscii(x.name) < okay::str::LowerAscii(y.name);
        });
        if (a->members.empty()) return a->Say(OKAY_ERR, "The people in this group could not be read. Check the connection and try again.");
        return (int)OKAY_OK;
    });
}
int okay_account_group_member_count(okay_account* a) { return a ? (int)a->members.size() : 0; }
int okay_account_group_member(okay_account* a, int index, okay_member_info* out) {
    if (!a || !out || index < 0 || index >= (int)a->members.size()) return Fail(OKAY_ERR_ARGUMENT, "no such member");
    const MemberRow& r = a->members[(std::size_t)index];
    out->id = r.id.c_str(); out->name = r.name.c_str(); out->owner = r.owner; out->me = r.me; out->last_read = r.lastRead;
    return OKAY_OK;
}

int okay_account_group_rename(okay_account* a, const char* key, const char* title) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        bool group = false; std::string peer; long gid = 0;
        if (!ParseKey(key, group, peer, gid) || !group) return Fail(OKAY_ERR_ARGUMENT, "not a group");
        std::string t = title ? title : "";
        while (!t.empty() && t.back() == ' ') t.pop_back();
        while (!t.empty() && t.front() == ' ') t.erase(0, 1);
        if (okay::utf8::Length(t) > 64) return a->Say(OKAY_ERR_ARGUMENT, "A group's name is 64 characters at most.");
        if (!okay::textfilter::Default().Allowed(t)) return a->Say(OKAY_ERR_REFUSED, okay::textfilter::RefusalText());
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        ChatRow* row = ChatOf(a, key);
        if (row && !row->mine) return a->Say(OKAY_ERR_REFUSED, "Only the person who made the group can rename it.");
        if (!okay::Messages(*a->svc).RenameGroup(gid, t)) return a->Say(OKAY_ERR, "The group could not be renamed. Check the connection and try again.");
        if (row) row->title = t.empty() ? "Group of " + std::to_string(row->members) : t;
        return a->Say(OKAY_OK, "Renamed.");
    });
}

int okay_account_group_add(okay_account* a, const char* key, int64_t friend_row) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        bool group = false; std::string peer; long gid = 0;
        if (!ParseKey(key, group, peer, gid) || !group) return Fail(OKAY_ERR_ARGUMENT, "not a group");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        if (a->friends.empty()) a->ReadFriends();
        std::string uid, name;
        for (const auto& f : a->friends)
            if (f.row == friend_row && !f.pending && !f.id.empty()) { uid = f.id; name = f.name; }
        if (uid.empty()) return a->Say(OKAY_ERR_NOT_FOUND, "Only friends can be added to a group.");
        ChatRow* row = ChatOf(a, key);
        if (row && !row->mine) return a->Say(OKAY_ERR_REFUSED, "Only the person who made the group can add people.");
        for (const MemberRow& m : a->members)
            if (m.id == uid) return a->Say(OKAY_ERR_ARGUMENT, name + " is already in this group.");
        if (!okay::Messages(*a->svc).AddGroupMember(gid, uid)) return a->Say(OKAY_ERR, "They could not be added. Check the connection and try again.");
        if (row) ++row->members;
        okay_account_group_members_refresh(a, key);
        return a->Say(OKAY_OK, "Added " + name + ".");
    });
}

int okay_account_group_remove(okay_account* a, const char* key, const char* member_id) {
    return Guard([&] {
        if (!a || !member_id || !*member_id) return Fail(OKAY_ERR_ARGUMENT, "null account or member");
        bool group = false; std::string peer; long gid = 0;
        if (!ParseKey(key, group, peer, gid) || !group) return Fail(OKAY_ERR_ARGUMENT, "not a group");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        if (member_id == MyId(a)) return a->Say(OKAY_ERR_ARGUMENT, "To go, leave the group instead.");
        ChatRow* row = ChatOf(a, key);
        if (row && !row->mine) return a->Say(OKAY_ERR_REFUSED, "Only the person who made the group can remove people.");
        if (!okay::Messages(*a->svc).RemoveGroupMember(gid, member_id)) return a->Say(OKAY_ERR, "They could not be removed. Check the connection and try again.");
        if (row && row->members > 0) --row->members;
        okay_account_group_members_refresh(a, key);
        return a->Say(OKAY_OK, "Removed from the group.");
    });
}

int okay_account_group_leave(okay_account* a, const char* key) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        bool group = false; std::string peer; long gid = 0;
        if (!ParseKey(key, group, peer, gid) || !group) return Fail(OKAY_ERR_ARGUMENT, "not a group");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        if (!okay::Messages(*a->svc).LeaveGroup(gid)) return a->Say(OKAY_ERR, "You could not leave the group. Check the connection and try again.");
        const std::string k = key;
        a->chats.erase(std::remove_if(a->chats.begin(), a->chats.end(), [&](const ChatRow& r) { return r.key == k; }), a->chats.end());
        if (a->openChat == k) { a->openChat.clear(); a->chatMessages.clear(); }
        a->members.clear();
        Total(a);
        return a->Say(OKAY_OK, "You left the group.");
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
                                                okayrep::Target::ForumThread, okayrep::Target::ForumPost, okayrep::Target::Server};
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

int okay_account_blocked_count(okay_account* a) {
    if (!a) return 0;
    Guard([&] { ReadBlocks(a); return 0; });
    a->blockedList.clear();
    for (const std::string& id : a->blocked) {
        const auto n = a->blockedNames.find(id);
        a->blockedList.emplace_back(id, n == a->blockedNames.end() ? std::string() : okay::account::PublicName(n->second));
    }
    std::stable_sort(a->blockedList.begin(), a->blockedList.end(), [](const auto& x, const auto& y) {
        if (x.second.empty() != y.second.empty()) return y.second.empty();   // the ones with a name first
        return okay::str::LowerAscii(x.second) < okay::str::LowerAscii(y.second);
    });
    return (int)a->blockedList.size();
}
int okay_account_blocked(okay_account* a, int index, const char** account_id, const char** name) {
    if (!a || index < 0 || index >= (int)a->blockedList.size()) return Fail(OKAY_ERR_ARGUMENT, "no such person");
    if (account_id) *account_id = a->blockedList[(std::size_t)index].first.c_str();
    if (name) *name = a->blockedList[(std::size_t)index].second.c_str();
    return OKAY_OK;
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
