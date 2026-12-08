#pragma once
// Direct messages over Supabase (messages table; see docs/sql/social.sql).
// Drives an okay::account::AccountService (same pattern as Friends/Workshop).
// Every table request and database function call goes through OkayBackend's
// Database (acct_.Db(); round 6), byte for byte what it sent before
// (tests/test_okay_backend_golden_community2.cpp; docs/platform/okay_backend.md
// section 19 lists the values that are sent unencoded, as they always were).
// RLS limits every row to the two parties, so a conversation with one friend is
// just "messages where that friend is sender or recipient" — and whichever side
// isn't the friend is me, so we never need our own uuid.
#include "okay/Platform/Account/AccountService.hpp"
#include "okay/Platform/Privacy.hpp"
#include "okay/Platform/ChatDelivery.hpp"
#include "okay/Platform/TextFilter.hpp"   // checked before a name, bio, status, message or listing is sent
#include <cstdint>
#include <string>
#include <vector>
#include <map>
#include <set>
#include <cstdlib>
#include <ctime>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <algorithm>

namespace okay {

struct DirectMessage {
    std::int64_t        id = 0;
    std::string body;
    std::int64_t        when = 0;
    bool        mine = false;   // true when I sent it
    bool        edited = false; // body was edited after sending
    std::int64_t        likes = 0;      // ❤ reaction count (filled by the UI)
    bool        liked = false;  // I reacted (filled by the UI)
    std::int64_t        replyTo = 0;    // id of the message this one replies to (0 = none)
};

class Messages {
public:
    using Query = okay::backend::Query;
    explicit Messages(okay::account::AccountService& acct) : acct_(acct) {}

    bool Available() const { return acct_.IsLoggedIn(); }

    // Send a message to a friend (their profile/user uuid). Optionally a reply
    // to an earlier message (Messenger/Telegram-style quoting), by its id.
    // `clientId` (okay::chat::MakeClientId, picked once per message and kept across retries) makes a resend
    // safe: the server stores (sender, client_id) once (docs/sql/chat_invites.sql). Until that SQL has run
    // the column is missing and the message is sent without it (remembered for the session).
    bool Send(const std::string& friendUid, const std::string& body, std::int64_t replyTo = 0, const std::string& clientId = {}) {
        if (!acct_.IsLoggedIn() || friendUid.empty() || body.empty()) return false;
        if (!textfilter::Default().Allowed(body)) { lastSendError_ = textfilter::RefusalText(); lastSend_ = {}; return false; }
        std::string j = "{\"recipient\":" + JStr(friendUid) + ",\"body\":" + JStr(body);
        if (replyTo > 0) j += ",\"reply_to\":" + std::to_string(replyTo);
        auto r = PostWithClientId("messages", j, clientId);
        // Why it failed, in words (a server privacy rule, or no connection); empty
        // when the cause is unknown or it worked. See docs/sql/blocks.sql.
        lastSendError_ = r.ok ? std::string() : privacy::FailureText(r, "");
        lastSend_ = r;
        return r.ok;
    }
    const std::string& LastSendError() const { return lastSendError_; }
    /// The whole answer to the last Send / SendGroup (for okay::chat::IsRetryable).
    const okay::account::ApiResponse& LastSendResponse() const { return lastSend_; }

    // ---- delivery helpers (pure; tests/test_chat_invites.cpp) ----
    /// The address a send to `table` goes to (the same Query PostWithClientId sends).
    static std::string SendPath(const std::string& table, const std::string& clientId) {
        return PathOf(table, [&](Query& q) { if (chat::IsClientId(clientId)) WithClientId(q); });
    }
    /// A send that carries a client id: the server keeps (sender, client_id) once and ignores a resend.
    static void WithClientId(Query& q) { q.OnConflict("sender,client_id").Prefer("resolution=ignore-duplicates"); }
    static std::string ClientIdField(const std::string& clientId) {
        return chat::IsClientId(clientId) ? ",\"client_id\":\"" + clientId + "\"" : std::string();
    }
    /// The server has no client_id column yet (chat_invites.sql not run): PGRST204 or 42703 naming it.
    static bool ClientIdColumnMissing(std::int64_t status, const std::string& body) {
        if (status != 400) return false;
        return body.find("client_id") != std::string::npos &&
               (body.find("PGRST204") != std::string::npos || body.find("42703") != std::string::npos);
    }
    /// One page of the conversation with `friendUid` on a Query of "messages": the newest `limit` messages
    /// below `beforeId` (0 = the newest), newest first, plus one extra row that says whether there is more.
    /// The id is percent-encoded with "~" encoded too (%7E), as this request always sent it.
    static void ShapePage(Query& q, const std::string& friendUid, std::int64_t beforeId, int limit) {
        if (limit < 1) limit = 1;
        if (limit > 200) limit = 200;
        std::string u;
        for (char c : okay::account::detail::PercentEncode(friendUid)) u += c == '~' ? std::string("%7E") : std::string(1, c);
        q.Select("id,sender,body,created_at,edited,reply_to")
            .Or({Query::Cond("sender", "eq", u, kAsIs), Query::Cond("recipient", "eq", u, kAsIs)});
        if (beforeId > 0) q.Lt("id", std::to_string(beforeId));
        q.Order("id", true).Limit(limit + 1);
    }
    /// The address of that page (pure; tests/test_chat_invites.cpp).
    static std::string PageQuery(const std::string& friendUid, std::int64_t beforeId, int limit) {
        return PathOf("messages", [&](Query& q) { ShapePage(q, friendUid, beforeId, limit); });
    }

    /// One page of history (oldest first) for "load older messages": up to `limit` messages older than
    /// `beforeId` (0 = the newest page). `hasMore` says whether an older page exists. Merge into the log
    /// with okay::chat::MergeById; the next cursor is okay::chat::OldestId.
    std::vector<DirectMessage> WithPage(const std::string& friendUid, std::int64_t beforeId, int limit, bool* hasMore = nullptr) {
        std::vector<DirectMessage> out;
        if (hasMore) *hasMore = false;
        if (!acct_.IsLoggedIn() || friendUid.empty()) return out;
        auto db = acct_.Db();
        Query page = db.From("messages");
        ShapePage(page, friendUid, beforeId, limit);
        auto r = page.Get();
        if (!r.ok) return out;
        for (const auto& obj : SplitObjects(r.body)) out.push_back(DmFromRow(obj, friendUid));
        const int cap = limit < 1 ? 1 : limit > 200 ? 200 : limit;
        if ((int)out.size() > cap) { out.resize(cap); if (hasMore) *hasMore = true; }
        std::reverse(out.begin(), out.end());
        return out;
    }
    /// The recent rows (id, sender, recipient) for okay::chat::CountUnread: unread counts per conversation
    /// and in total from one query (the newest `limit` messages I can see).
    std::vector<chat::UnreadRow> UnreadRows(int limit = 300) {
        std::vector<chat::UnreadRow> out;
        if (!acct_.IsLoggedIn()) return out;
        auto r = acct_.Db().From("messages").Select("id,sender,recipient").Order("id", true).Limit(limit).Get();
        if (!r.ok) return out;
        for (const auto& o : SplitObjects(r.body))
            out.push_back({okay::numparse::Atol(Field(o, "id").c_str()), Field(o, "sender"), Field(o, "recipient")});
        return out;
    }
    /// My own account id (looked up once), for CountUnread.
    std::string MyUserId() { return MyId(); }

    // Delete one of my own sent messages (RLS blocks deleting others').
    bool Delete(std::int64_t messageId) {
        if (!acct_.IsLoggedIn() || messageId <= 0) return false;
        return acct_.Db().From("messages").Eq("id", std::to_string(messageId)).Delete().ok;
    }

    // Count incoming messages (addressed to me) newer than sinceId, and report
    // the newest incoming id via newestOut. Used for an unread-DM nav badge.
    // ---- Voice call signalling ---------------------------------------------
    // A call is announced with an ordinary DM, "[Call] <code> <key>", and closed
    // with "[CallEnd] <code> <seconds>"; the ringer polls the recent ones sent
    // to me. (The audio itself goes over the UDP relay, not through here.)
    struct CallSignal { std::int64_t id = 0; std::string from, body; std::int64_t when = 0; };
    std::vector<CallSignal> RecentCallSignals(int maxAgeSecs = 90) {
        std::vector<CallSignal> out;
        if (!acct_.IsLoggedIn()) return out;
        std::string mine = MyId(); if (mine.empty()) return out;
        auto r = acct_.Db().From("messages").Select("id,sender,body,created_at").Eq("recipient", mine, kAsIs)
                     .Like("body", "%5BCall*", kAsIs).Gte("created_at", IsoAt(std::time(nullptr) - maxAgeSecs), kAsIs)
                     .Order("id", true).Limit(10).Get();
        if (!r.ok) return out;
        for (const auto& o : SplitObjects(r.body)) {
            CallSignal c; c.id = okay::numparse::Atol(Field(o, "id").c_str()); c.from = Field(o, "sender");
            c.body = Field(o, "body"); c.when = ParseIso(Field(o, "created_at"));
            out.push_back(c);
        }
        return out;
    }

    // Game and party invites sent to me ("[Invite] ..." / "[Party] ..."), newest
    // first: id > sinceId and no older than maxAgeSecs. Drives the launcher's
    // "X invited you to play" pop-up even when the chat isn't open.
    std::vector<CallSignal> InvitesSince(std::int64_t sinceId, int maxAgeSecs = 900) {
        std::vector<CallSignal> out;
        if (!acct_.IsLoggedIn()) return out;
        std::string mine = MyId(); if (mine.empty()) return out;
        auto r = acct_.Db().From("messages").Select("id,sender,body,created_at").Eq("recipient", mine, kAsIs)
                     .Or({Query::Cond("body", "like", "%5BInvite%5D*", kAsIs), Query::Cond("body", "like", "%5BParty%5D*", kAsIs)})
                     .Gt("id", std::to_string(sinceId)).Gte("created_at", IsoAt(std::time(nullptr) - maxAgeSecs), kAsIs)
                     .Order("id", true).Limit(10).Get();
        if (!r.ok) return out;
        for (const auto& o : SplitObjects(r.body)) {
            CallSignal c; c.id = okay::numparse::Atol(Field(o, "id").c_str()); c.from = Field(o, "sender");
            c.body = Field(o, "body"); c.when = ParseIso(Field(o, "created_at"));
            out.push_back(c);
        }
        return out;
    }

    // One incoming message, for the launcher's desktop notifications (UnreadSince with `incoming`).
    struct IncomingMessage { std::int64_t id = 0; std::string from, body; };
    // `incoming` (optional): the unread incoming messages themselves (sender and text), oldest first, so a new one can
    // pop up as "Sam: are you there?". The same query, with the sender and body columns added.
    int UnreadSince(std::int64_t sinceId, std::int64_t& newestOut, std::vector<IncomingMessage>* incoming = nullptr) {
        newestOut = sinceId;
        if (incoming) incoming->clear();
        if (!acct_.IsLoggedIn()) return 0;
        std::string mine = MyId();
        if (mine.empty()) return 0;
        auto r = acct_.Db().From("messages").Select(incoming ? "id,recipient,sender,body" : "id,recipient").Order("id", true).Limit(60).Get();
        if (!r.ok) return 0;
        int n = 0;
        for (const auto& obj : SplitObjects(r.body)) {
            if (Field(obj, "recipient") != mine) continue;   // only messages sent TO me
            std::int64_t id = okay::numparse::Atol(Field(obj, "id").c_str());
            if (id > newestOut) newestOut = id;
            if (id > sinceId) {
                ++n;
                if (incoming) incoming->push_back({id, Field(obj, "sender"), Field(obj, "body")});
            }
        }
        if (incoming) std::reverse(incoming->begin(), incoming->end());   // newest-first from the server: oldest first
        return n;
    }

    // A per-conversation preview (newest message with each other party) for the
    // Messenger-style conversation list: who, the last line, when, its id, and
    // whether I sent it. Most-recent conversation first. One query.
    struct ConversationPreview {
        std::string uid;
        std::string lastBody;
        std::int64_t        when = 0;
        std::int64_t        lastId = 0;
        bool        lastMine = false;
    };
    std::vector<ConversationPreview> Conversations() {
        std::vector<ConversationPreview> out;
        if (!acct_.IsLoggedIn()) return out;
        std::string mine = MyId();
        if (mine.empty()) return out;
        auto r = acct_.Db().From("messages").Select("id,sender,recipient,body,created_at").Order("id", true).Limit(300).Get();
        if (!r.ok) return out;
        std::set<std::string> seen;
        for (const auto& o : SplitObjects(r.body)) {
            std::string s = Field(o, "sender"), rc = Field(o, "recipient");
            std::string other = (s == mine) ? rc : s;
            if (other.empty() || seen.count(other)) continue;   // first seen = newest
            seen.insert(other);
            ConversationPreview c;
            c.uid = other;
            c.lastBody = Field(o, "body");
            c.when = ParseIso(Field(o, "created_at"));
            c.lastId = okay::numparse::Atol(Field(o, "id").c_str());
            c.lastMine = (s == mine);
            out.push_back(c);
        }
        return out;
    }

    // The conversation with one friend, oldest first.
    std::vector<DirectMessage> With(const std::string& friendUid) {
        std::vector<DirectMessage> out;
        if (!acct_.IsLoggedIn() || friendUid.empty()) return out;
        auto r = acct_.Db().From("messages").Select("id,sender,body,created_at,edited,reply_to")
                     .Or({Query::Cond("sender", "eq", friendUid, kAsIs), Query::Cond("recipient", "eq", friendUid, kAsIs)})
                     .Order("created_at").Get();
        if (!r.ok) return out;
        for (const auto& obj : SplitObjects(r.body)) out.push_back(DmFromRow(obj, friendUid));
        return out;
    }
    /// One messages row as a DirectMessage; the other party is `friendUid`, so any other sender is me.
    static DirectMessage DmFromRow(const std::string& obj, const std::string& friendUid) {
        DirectMessage m;
        m.id   = okay::numparse::Atol(Field(obj, "id").c_str());
        m.body = Field(obj, "body");
        m.when = ParseIso(Field(obj, "created_at"));
        m.mine = Field(obj, "sender") != friendUid;
        m.edited = Field(obj, "edited") == "true";
        m.replyTo = okay::numparse::Atol(Field(obj, "reply_to").c_str());
        return m;
    }

    // Edit one of my own sent messages (RLS blocks editing others').
    bool Edit(std::int64_t messageId, const std::string& body) {
        if (!acct_.IsLoggedIn() || messageId <= 0 || body.empty() || !textfilter::Default().Allowed(body)) return false;
        return acct_.Db().From("messages").Eq("id", std::to_string(messageId)).Update("{\"body\":" + JStr(body) + ",\"edited\":true}").ok;
    }

    // ---- Reactions ("likes") ----------------------------------------------
    // Toggle my ❤ on a message. Insert when `on`, delete when off.
    bool Like(std::int64_t messageId, bool on) {
        if (!acct_.IsLoggedIn() || messageId <= 0) return false;
        return React(messageId, "heart", on);
    }
    // Like count per message id across this conversation.
    std::map<std::int64_t,std::int64_t> Likes() {
        std::map<std::int64_t,std::int64_t> out;
        auto r = acct_.Db().From("message_reactions").Select("target_id").Eq("scope", "dm").Eq("emoji", "heart").Get();
        if (!r.ok) return out;
        for (const auto& o : SplitObjects(r.body)) out[okay::numparse::Atol(Field(o,"target_id").c_str())] += 1;
        return out;
    }
    // Message ids I've liked.
    std::map<std::int64_t,bool> MyLikes() {
        std::map<std::int64_t,bool> out;
        std::string mine = MyId();
        if (mine.empty()) return out;
        auto r = acct_.Db().From("message_reactions").Select("target_id").Eq("scope", "dm").Eq("emoji", "heart").Eq("reactor", mine, kAsIs).Get();
        if (!r.ok) return out;
        for (const auto& o : SplitObjects(r.body)) out[okay::numparse::Atol(Field(o,"target_id").c_str())] = true;
        return out;
    }

    // ---- Reactions (any emoji, Messenger/Telegram-style) ------------------
    // Toggle my `emoji` reaction (a short key like "heart","laugh","fire") on a
    // message. The table keys on (reactor,scope,target_id,emoji), so each person
    // may leave several different reactions on the same message.
    bool React(std::int64_t messageId, const std::string& emoji, bool on) {
        if (!acct_.IsLoggedIn() || messageId <= 0 || emoji.empty()) return false;
        return ReactIn("dm", messageId, emoji, on);
    }
    // Reaction counts per message: id -> (emoji -> count).
    std::map<std::int64_t, std::map<std::string,std::int64_t>> Reactions() {
        std::map<std::int64_t, std::map<std::string,std::int64_t>> out;
        auto r = acct_.Db().From("message_reactions").Select("target_id,emoji").Eq("scope", "dm").Get();
        if (!r.ok) return out;
        for (const auto& o : SplitObjects(r.body))
            out[okay::numparse::Atol(Field(o,"target_id").c_str())][Field(o,"emoji")] += 1;
        return out;
    }
    // The emojis I've reacted with, per message: id -> set<emoji>.
    std::map<std::int64_t, std::set<std::string>> MyReactions() {
        std::map<std::int64_t, std::set<std::string>> out;
        std::string mine = MyId(); if (mine.empty()) return out;
        auto r = acct_.Db().From("message_reactions").Select("target_id,emoji").Eq("scope", "dm").Eq("reactor", mine, kAsIs).Get();
        if (!r.ok) return out;
        for (const auto& o : SplitObjects(r.body))
            out[okay::numparse::Atol(Field(o,"target_id").c_str())].insert(Field(o,"emoji"));
        return out;
    }

    // ---- Server support for typing / read marks ---------------------------
    // Both features need the tables from docs/sql/chat_receipts.sql. When the
    // server answers "no such table" the launcher must say so instead of
    // silently showing nothing, so every call below records what it saw.
    // IsMissingTable is the pure decision (unit tested): 404 (PostgREST
    // PGRST205 "not in the schema cache") or a 400 whose body names a missing
    // relation (42P01). 401/403/5xx and "couldn't reach the server" are NOT
    // "missing": an RLS refusal or an outage must not be reported as an
    // un-run migration.
    static bool IsMissingTable(std::int64_t status, const std::string& body) {
        if (status == 404) return true;
        if (status == 400)
            return body.find("42P01") != std::string::npos || body.find("PGRST205") != std::string::npos ||
                   body.find("does not exist") != std::string::npos;
        return false;
    }
    enum class Support { Unknown, Yes, Missing };
    // Yes once a call succeeded, Missing once the table was reported missing,
    // Unknown until then (e.g. offline).
    Support TypingSupport() const { return typingState_; }
    Support ReadMarksSupport() const { return messageReads_; }
    static const char* ReceiptsSetupNote() {
        return "Not set up on the server yet: the server owner must run docs/sql/chat_receipts.sql once.";
    }

    // ---- Typing indicator -------------------------------------------------
    // Tell `peer` I'm typing to them right now (upsert a fresh timestamp). Call
    // this throttled while the composer has text.
    bool SetTyping(const std::string& peerUid) {
        if (!acct_.IsLoggedIn() || peerUid.empty()) return false;
        auto r = acct_.Db().From("typing_state").OnConflict("sender").Upsert("{\"peer\":" + JStr(peerUid) + ",\"at\":" + JStr(IsoNow()) + "}");
        NoteTable(typingState_, r);
        return r.ok;
    }
    // Is `peer` currently typing to me? True when their row is fresh (<6s old).
    bool PeerTyping(const std::string& peerUid) {
        if (!acct_.IsLoggedIn() || peerUid.empty()) return false;
        std::string mine = MyId(); if (mine.empty()) return false;
        auto r = acct_.Db().From("typing_state").Select("at").Eq("sender", peerUid, kAsIs).Eq("peer", mine, kAsIs).Get();
        NoteTable(typingState_, r);
        if (!r.ok) return false;
        auto o = SplitObjects(r.body);
        if (o.empty()) return false;
        std::int64_t at = ParseIso(Field(o[0], "at"));
        std::int64_t now = (std::int64_t)std::time(nullptr);
        return at > 0 && (now - at) >= -2 && (now - at) < 6;   // fresh (allow small skew)
    }

    // ---- Read receipts ----------------------------------------------------
    // Record that I've read up to message `lastId` in my conversation with
    // `peer` (upsert on (reader, peer)); drives the other side's "Seen" marker.
    // Also stamps updated_at: re-sent every few seconds while the conversation
    // is open and focused, that doubles as "I'm in the chat" presence.
    bool MarkRead(const std::string& peerUid, std::int64_t lastId) {
        if (!acct_.IsLoggedIn() || peerUid.empty() || lastId <= 0) return false;
        auto r = acct_.Db().From("message_reads").OnConflict("reader,peer")
                     .Upsert("{\"peer\":" + JStr(peerUid) + ",\"last_read_id\":" + std::to_string(lastId) + ",\"updated_at\":" + JStr(IsoNow()) + "}");
        NoteTable(messageReads_, r);
        return r.ok;
    }
    // Everything the sender side shows about `peer` in one place: how far they
    // have read, when their read row was last refreshed (fresh = they have our
    // chat open right now), and when their launcher was last online (a message
    // older than that has reached them: "Delivered").
    struct PeerState { std::int64_t readId = 0; std::int64_t viewingAt = 0; std::int64_t lastSeen = 0; bool ok = false; };
    PeerState PeerStateOf(const std::string& peerUid, bool withLastSeen) {
        PeerState st;
        if (!acct_.IsLoggedIn() || peerUid.empty()) return st;
        std::string mine = MyId(); if (mine.empty()) return st;
        auto r = acct_.Db().From("message_reads").Select("last_read_id,updated_at").Eq("reader", peerUid, kAsIs).Eq("peer", mine, kAsIs).Get();
        NoteTable(messageReads_, r);
        if (!r.ok) return st;
        st.ok = true;
        auto o = SplitObjects(r.body);
        if (!o.empty()) {
            st.readId = okay::numparse::Atol(Field(o[0], "last_read_id").c_str());
            st.viewingAt = ParseIso(Field(o[0], "updated_at"));
        }
        if (withLastSeen) {
            auto p = privacy::ProfilesGet(acct_, [&peerUid](Query& q) { q.Select("last_seen").Eq("id", peerUid, kAsIs); });
            if (p.ok) { auto po = SplitObjects(p.body); if (!po.empty()) st.lastSeen = ParseIso(Field(po[0], "last_seen")); }
        }
        return st;
    }
    // The id up to which `peer` has read OUR conversation (0 = not read yet).
    std::int64_t PeerReadId(const std::string& peerUid) {
        if (!acct_.IsLoggedIn() || peerUid.empty()) return 0;
        std::string mine = MyId(); if (mine.empty()) return 0;
        auto r = acct_.Db().From("message_reads").Select("last_read_id").Eq("reader", peerUid, kAsIs).Eq("peer", mine, kAsIs).Get();
        if (!r.ok) return 0;
        auto o = SplitObjects(r.body);
        return o.empty() ? 0 : okay::numparse::Atol(Field(o[0], "last_read_id").c_str());
    }

    // ---- Group chats (multi-person DMs; see docs/sql/group_chats.sql) ------
    // A group is a membership-gated conversation (group_convos / group_members /
    // group_messages), modelled on the Servers stack rather than the 1:1
    // `messages` table, so existing DMs are untouched.
    struct GroupConvo {
        std::int64_t        id = 0;
        std::string title;          // may be empty -> the UI derives one from members
        std::string owner;          // owner uuid
        int         members = 0;    // member count
        std::string lastBody;
        std::string lastSender;     // sender_name of the last message
        std::int64_t        when = 0;
        std::int64_t        lastId = 0;
        std::int64_t        lastRead = 0;   // my last_read marker (unread = lastId > lastRead)
    };
    struct GroupMessage {
        std::int64_t        id = 0;
        std::string body;
        std::string sender;         // sender uuid
        std::string senderName;     // denormalized display name
        std::int64_t        when = 0;
        bool        mine = false;
        bool        edited = false;
        std::int64_t        replyTo = 0;
    };

    // Create a group with an initial member set (uuids, excluding me — the RPC
    // adds me as owner). Returns the new conversation id (0 on failure).
    std::int64_t CreateGroup(const std::string& title, const std::vector<std::string>& memberUids) {
        if (!acct_.IsLoggedIn()) return 0;
        std::string arr = "[";
        for (std::size_t i = 0; i < memberUids.size(); ++i) { if (i) arr += ","; arr += JStr(memberUids[i]); }
        arr += "]";
        auto r = acct_.Db().Rpc("create_group", "{\"p_title\":" + JStr(title) + ",\"p_members\":" + arr + "}");
        if (!r.ok) return 0;
        auto o = SplitObjects(r.body);
        return o.empty() ? 0 : okay::numparse::Atol(Field(o[0], "id").c_str());
    }

    // Every group I'm in, with its last message + my unread marker, most-recent
    // first. One RPC round-trip (my_groups).
    std::vector<GroupConvo> MyGroups() {
        std::vector<GroupConvo> out;
        if (!acct_.IsLoggedIn()) return out;
        auto r = acct_.Db().Rpc("my_groups", "{}");
        if (!r.ok) return out;
        for (const auto& o : SplitObjects(r.body)) {
            GroupConvo g;
            g.id        = okay::numparse::Atol(Field(o, "convo_id").c_str());
            g.title     = Field(o, "title");
            g.owner     = Field(o, "owner");
            g.members   = okay::numparse::Atoi(Field(o, "member_count").c_str());
            g.lastId    = okay::numparse::Atol(Field(o, "last_id").c_str());
            g.lastBody  = Field(o, "last_body");
            g.lastSender= Field(o, "last_sender");
            g.when      = ParseIso(Field(o, "last_when"));
            g.lastRead  = okay::numparse::Atol(Field(o, "last_read").c_str());
            if (g.id) out.push_back(g);
        }
        return out;
    }

    // Member uuids of a group.
    std::vector<std::string> GroupMemberIds(std::int64_t convoId) {
        std::vector<std::string> out;
        if (!acct_.IsLoggedIn() || convoId <= 0) return out;
        auto r = acct_.Db().From("group_members").Eq("convo_id", std::to_string(convoId)).Select("member").Get();
        if (!r.ok) return out;
        for (const auto& o : SplitObjects(r.body)) { std::string u = Field(o, "member"); if (!u.empty()) out.push_back(u); }
        return out;
    }

    // Everyone in a group with their name, avatar, how far they've read
    // (last_read: drives "Seen by") and when they were last online. Two
    // round-trips: the member rows, then their profiles.
    struct GroupMemberInfo { std::string uid, username, name, avatar, role; std::int64_t lastRead = 0; std::int64_t lastSeen = 0; };   // role: owner/admin/member ("" before member_moderation.sql)
    std::vector<GroupMemberInfo> GroupMembersInfo(std::int64_t convoId) {
        std::vector<GroupMemberInfo> out;
        if (!acct_.IsLoggedIn() || convoId <= 0) return out;
        // `role` exists only after docs/sql/member_moderation.sql; fall back without it.
        auto members = [&](const char* columns) {
            return acct_.Db().From("group_members").Eq("convo_id", std::to_string(convoId)).Select(columns).Get();
        };
        auto r = members("member,last_read,role");
        if (!r.ok) r = members("member,last_read");
        if (!r.ok) return out;
        std::vector<std::string> ids;
        for (const auto& o : SplitObjects(r.body)) {
            GroupMemberInfo m; m.uid = Field(o, "member"); m.lastRead = okay::numparse::Atol(Field(o, "last_read").c_str());
            m.role = Field(o, "role");
            if (m.uid.empty()) continue;
            ids.push_back(m.uid);
            out.push_back(m);
        }
        if (ids.empty()) return out;
        auto p = privacy::ProfilesGet(acct_, [&ids](Query& q) {   // the ids as they are, as always (section 19)
            q.Select("id,username,display_name,avatar_url,last_seen").In("id", ids, kAsIs);
        });
        if (p.ok)
            for (const auto& o : SplitObjects(p.body)) {
                const std::string id = Field(o, "id");
                for (auto& m : out) if (m.uid == id) {
                    m.username = okay::account::PublicName(Field(o, "username"));
                    m.name = okay::account::PublicName(Field(o, "display_name")); if (m.name.empty()) m.name = m.username;
                    m.avatar = Field(o, "avatar_url");
                    m.lastSeen = ParseIso(Field(o, "last_seen"));
                }
            }
        return out;
    }

    /// A group_messages row as a GroupMessage (`mine`: my account id).
    static GroupMessage GroupFromRow(const std::string& o, const std::string& mine) {
        GroupMessage m;
        m.id        = okay::numparse::Atol(Field(o, "id").c_str());
        m.sender    = Field(o, "sender");
        m.senderName= okay::account::PublicName(Field(o, "sender_name"));
        m.body      = Field(o, "body");
        m.when      = ParseIso(Field(o, "created_at"));
        m.edited    = Field(o, "edited") == "true";
        m.replyTo   = okay::numparse::Atol(Field(o, "reply_to").c_str());
        m.mine      = !mine.empty() && m.sender == mine;
        return m;
    }
    // The messages of a group, oldest first.
    std::vector<GroupMessage> GroupThread(std::int64_t convoId) {
        std::vector<GroupMessage> out;
        if (!acct_.IsLoggedIn() || convoId <= 0) return out;
        std::string mine = MyId();
        auto r = acct_.Db().From("group_messages").Eq("convo_id", std::to_string(convoId))
                     .Select("id,sender,sender_name,body,created_at,edited,reply_to").Order("created_at").Get();
        if (!r.ok) return out;
        for (const auto& o : SplitObjects(r.body)) out.push_back(GroupFromRow(o, mine));
        return out;
    }

    // Send a message to a group (optionally a reply). sender_name is denormalized
    // so the UI can show the author without a profiles join per row.
    bool SendGroup(std::int64_t convoId, const std::string& body, std::int64_t replyTo = 0, const std::string& clientId = {}) {
        if (!acct_.IsLoggedIn() || convoId <= 0 || body.empty()) return false;
        if (!textfilter::Default().Allowed(body)) { lastSendError_ = textfilter::RefusalText(); lastSend_ = {}; return false; }
        std::string j = "{\"convo_id\":" + std::to_string(convoId) + ",\"body\":" + JStr(body) +
                        ",\"sender_name\":" + JStr(acct_.CurrentSession().username);
        if (replyTo > 0) j += ",\"reply_to\":" + std::to_string(replyTo);
        auto r = PostWithClientId("group_messages", j, clientId);
        lastSendError_ = r.ok ? std::string() : privacy::FailureText(r, "");
        lastSend_ = r;
        return r.ok;
    }
    bool EditGroup(std::int64_t messageId, const std::string& body) {
        if (!acct_.IsLoggedIn() || messageId <= 0 || body.empty() || !textfilter::Default().Allowed(body)) return false;
        return acct_.Db().From("group_messages").Eq("id", std::to_string(messageId)).Update("{\"body\":" + JStr(body) + ",\"edited\":true}").ok;
    }
    bool DeleteGroup(std::int64_t messageId) {
        if (!acct_.IsLoggedIn() || messageId <= 0) return false;
        return acct_.Db().From("group_messages").Eq("id", std::to_string(messageId)).Delete().ok;
    }

    // Membership management: add (owner only, via RPC), leave (self), rename (owner).
    bool AddGroupMember(std::int64_t convoId, const std::string& uid) {
        if (!acct_.IsLoggedIn() || convoId <= 0 || uid.empty()) return false;
        return acct_.Db().Rpc("add_group_member", "{\"p_convo\":" + std::to_string(convoId) + ",\"p_member\":" + JStr(uid) + "}").ok;
    }
    bool LeaveGroup(std::int64_t convoId) {
        if (!acct_.IsLoggedIn() || convoId <= 0) return false;
        std::string mine = MyId(); if (mine.empty()) return false;
        return acct_.Db().From("group_members").Eq("convo_id", std::to_string(convoId)).Eq("member", mine, kAsIs).Delete().ok;
    }
    /// Take someone out of a group (the group's owner only: the "leave or kick" rule of docs/sql/group_chats.sql).
    bool RemoveGroupMember(std::int64_t convoId, const std::string& uid) {
        if (!acct_.IsLoggedIn() || convoId <= 0 || uid.empty()) return false;
        return acct_.Db().From("group_members").Eq("convo_id", std::to_string(convoId)).Eq("member", uid, kAsIs).Delete().ok;
    }
    bool RenameGroup(std::int64_t convoId, const std::string& title) {
        if (!acct_.IsLoggedIn() || convoId <= 0) return false;
        return acct_.Db().From("group_convos").Eq("id", std::to_string(convoId)).Update("{\"title\":" + JStr(title) + "}").ok;
    }

    // Mark the group read up to lastId (updates my last_read row).
    bool MarkGroupRead(std::int64_t convoId, std::int64_t lastId) {
        if (!acct_.IsLoggedIn() || convoId <= 0 || lastId <= 0) return false;
        std::string mine = MyId(); if (mine.empty()) return false;
        return acct_.Db().From("group_members").Eq("convo_id", std::to_string(convoId)).Eq("member", mine, kAsIs)
            .Update("{\"last_read\":" + std::to_string(lastId) + "}").ok;
    }

    // Group reactions (scope 'group'; shares the message_reactions table). Mirror
    // the DM React/Reactions/MyReactions API.
    bool GroupReact(std::int64_t messageId, const std::string& emoji, bool on) {
        if (!acct_.IsLoggedIn() || messageId <= 0 || emoji.empty()) return false;
        return ReactIn("group", messageId, emoji, on);
    }
    std::map<std::int64_t, std::map<std::string,std::int64_t>> GroupReactions() {
        std::map<std::int64_t, std::map<std::string,std::int64_t>> out;
        auto r = acct_.Db().From("message_reactions").Select("target_id,emoji").Eq("scope", "group").Get();
        if (!r.ok) return out;
        for (const auto& o : SplitObjects(r.body))
            out[okay::numparse::Atol(Field(o,"target_id").c_str())][Field(o,"emoji")] += 1;
        return out;
    }
    std::map<std::int64_t, std::set<std::string>> GroupMyReactions() {
        std::map<std::int64_t, std::set<std::string>> out;
        std::string mine = MyId(); if (mine.empty()) return out;
        auto r = acct_.Db().From("message_reactions").Select("target_id,emoji").Eq("scope", "group").Eq("reactor", mine, kAsIs).Get();
        if (!r.ok) return out;
        for (const auto& o : SplitObjects(r.body))
            out[okay::numparse::Atol(Field(o,"target_id").c_str())].insert(Field(o,"emoji"));
        return out;
    }

    /// The reactions on some messages only (the ones on screen), in one request: who left which emoji on which message.
    /// Reactions() / GroupReactions() read every reaction of every chat; this reads only `ids` in `scope` ("dm", "group").
    struct ReactionRow { std::int64_t target = 0; std::string emoji, reactor; };
    std::vector<ReactionRow> ReactionsFor(const std::string& scope, const std::vector<std::int64_t>& ids) {
        std::vector<ReactionRow> out;
        if (!acct_.IsLoggedIn() || ids.empty()) return out;
        std::vector<std::string> list;
        for (std::int64_t id : ids) if (id > 0) list.push_back(std::to_string(id));
        if (list.empty()) return out;
        auto r = acct_.Db().From("message_reactions").Select("target_id,emoji,reactor").Eq("scope", scope, kAsIs)
                     .In("target_id", list, kAsIs).Get();
        if (!r.ok) return out;
        for (const auto& o : SplitObjects(r.body))
            out.push_back({okay::numparse::Atol(Field(o, "target_id").c_str()), Field(o, "emoji"), Field(o, "reactor")});
        return out;
    }
    /// One page of a group's messages, as WithPage is for a direct chat: up to `limit` older than `beforeId` (0 = the
    /// newest), oldest first; `hasMore` says whether an older page exists.
    std::vector<GroupMessage> GroupPage(std::int64_t convoId, std::int64_t beforeId, int limit, bool* hasMore = nullptr) {
        std::vector<GroupMessage> out;
        if (hasMore) *hasMore = false;
        if (!acct_.IsLoggedIn() || convoId <= 0) return out;
        const int cap = limit < 1 ? 1 : limit > 200 ? 200 : limit;
        std::string mine = MyId();
        auto db = acct_.Db();
        Query q = db.From("group_messages");
        q.Eq("convo_id", std::to_string(convoId)).Select("id,sender,sender_name,body,created_at,edited,reply_to");
        if (beforeId > 0) q.Lt("id", std::to_string(beforeId));
        auto r = q.Order("id", true).Limit(cap + 1).Get();
        if (!r.ok) return out;
        for (const auto& o : SplitObjects(r.body)) out.push_back(GroupFromRow(o, mine));
        std::sort(out.begin(), out.end(), [](const GroupMessage& x, const GroupMessage& y) { return x.id > y.id; });   // newest first
        if ((int)out.size() > cap) { out.resize((std::size_t)cap); if (hasMore) *hasMore = true; }
        std::reverse(out.begin(), out.end());
        return out;
    }

    // ---- Search across every chat ------------------------------------------
    // Messages whose text contains `query` (case-insensitive), in my DMs and the
    // groups I'm in, newest first. RLS already limits both tables to what I can
    // see. scope is "dm" (uid = the other person) or "group" (groupId set).
    struct SearchHit {
        std::string scope;          // "dm" | "group"
        std::int64_t        id = 0;
        std::string uid;            // dm: the other person
        std::int64_t        groupId = 0;    // group: its conversation id
        std::string senderName;     // group: who wrote it
        std::string body;
        std::int64_t        when = 0;
        bool        mine = false;
    };
    std::vector<SearchHit> Search(const std::string& query, int limit = 40) {
        std::vector<SearchHit> out;
        if (!acct_.IsLoggedIn()) return out;
        std::string plain;   // the text without PostgREST's wildcard "*" and without "%"
        for (char c : query) if (c != '*' && c != '%') plain += c;
        if (plain.empty()) return out;
        // ilike pattern: *text*, the text percent-encoded and the two "*" kept as the wildcard (as it was always sent)
        const std::string pattern = "*" + okay::account::detail::PercentEncode(plain) + "*";
        std::string mine = MyId();
        auto r = acct_.Db().From("messages").Select("id,sender,recipient,body,created_at").Ilike("body", pattern, kAsIs)
                     .Order("id", true).Limit(limit).Get();
        if (r.ok)
            for (const auto& o : SplitObjects(r.body)) {
                SearchHit h; h.scope = "dm"; h.id = okay::numparse::Atol(Field(o, "id").c_str());
                const std::string s = Field(o, "sender"), rc = Field(o, "recipient");
                h.mine = !mine.empty() && s == mine; h.uid = h.mine ? rc : s;
                h.body = Field(o, "body"); h.when = ParseIso(Field(o, "created_at"));
                out.push_back(h);
            }
        auto g = acct_.Db().From("group_messages").Select("id,convo_id,sender,sender_name,body,created_at").Ilike("body", pattern, kAsIs)
                     .Order("id", true).Limit(limit).Get();
        if (g.ok)
            for (const auto& o : SplitObjects(g.body)) {
                SearchHit h; h.scope = "group"; h.id = okay::numparse::Atol(Field(o, "id").c_str());
                h.groupId = okay::numparse::Atol(Field(o, "convo_id").c_str());
                h.senderName = okay::account::PublicName(Field(o, "sender_name"));
                h.mine = !mine.empty() && Field(o, "sender") == mine;
                h.body = Field(o, "body"); h.when = ParseIso(Field(o, "created_at"));
                out.push_back(h);
            }
        std::sort(out.begin(), out.end(), [](const SearchHit& a, const SearchHit& b) { return a.when > b.when; });
        if ((int)out.size() > limit) out.resize((std::size_t)limit);
        return out;
    }

    // ---- Edit history (message_edits; docs/sql/chat_extras.sql) ------------
    // Before an edit is saved, the text it replaces is recorded, so anyone in
    // the chat can see earlier versions. scope: "dm" or "group".
    bool RecordEdit(const std::string& scope, std::int64_t messageId, const std::string& oldBody) {
        if (!acct_.IsLoggedIn() || messageId <= 0) return false;
        return acct_.Db().From("message_edits")
            .Insert("{\"scope\":" + JStr(scope) + ",\"target_id\":" + std::to_string(messageId) + ",\"old_body\":" + JStr(oldBody) + "}").ok;
    }
    struct EditVersion { std::string body; std::int64_t when = 0; };
    // Earlier versions of a message, oldest first. `supported` is false when the
    // server doesn't have the table yet.
    std::vector<EditVersion> EditHistory(const std::string& scope, std::int64_t messageId, bool* supported = nullptr) {
        std::vector<EditVersion> out;
        if (supported) *supported = true;
        if (!acct_.IsLoggedIn() || messageId <= 0) return out;
        auto r = acct_.Db().From("message_edits").Select("old_body,edited_at").Eq("scope", scope, kAsIs)
                     .Eq("target_id", std::to_string(messageId)).Order("id").Get();
        if (!r.ok) { if (supported) *supported = r.status != 404 && r.status != 400; return out; }
        for (const auto& o : SplitObjects(r.body)) out.push_back({Field(o, "old_body"), ParseIso(Field(o, "edited_at"))});
        return out;
    }

    // ---- Pinned messages (message_pins; docs/sql/chat_extras.sql) ----------
    // Shared pins: everyone in the chat sees them. A pin is keyed by (scope,
    // message id); Pins() returns every pin I can see (RLS: messages I can read).
    struct PinInfo { std::int64_t id = 0; std::int64_t when = 0; std::string by; };
    bool Pin(const std::string& scope, std::int64_t messageId, bool on) {
        if (!acct_.IsLoggedIn() || messageId <= 0) return false;
        if (on)
            return acct_.Db().From("message_pins").Prefer("resolution=ignore-duplicates")
                .Insert("{\"scope\":" + JStr(scope) + ",\"target_id\":" + std::to_string(messageId) + "}").ok;
        return acct_.Db().From("message_pins").Eq("scope", scope, kAsIs).Eq("target_id", std::to_string(messageId)).Delete().ok;
    }
    std::vector<PinInfo> Pins(const std::string& scope, bool* supported = nullptr) {
        std::vector<PinInfo> out;
        if (supported) *supported = true;
        if (!acct_.IsLoggedIn()) return out;
        auto r = acct_.Db().From("message_pins").Select("target_id,pinned_by,created_at").Eq("scope", scope, kAsIs)
                     .Order("created_at", true).Limit(500).Get();
        if (!r.ok) { if (supported) *supported = r.status != 404 && r.status != 400; return out; }
        for (const auto& o : SplitObjects(r.body))
            out.push_back({okay::numparse::Atol(Field(o, "target_id").c_str()), ParseIso(Field(o, "created_at")), Field(o, "pinned_by")});
        return out;
    }

    // ---- Attachments (OkayBackend Storage, bucket "chat"; docs/sql/chat_media.sql) --
    // Upload a local file to chat/<my uuid>/<random>-<name> and return its
    // public URL ("" on failure; `err` gets the reason). Images are then sent as
    // the bare URL (rendered inline); other files via FileMessageBody().
    std::string UploadChatFile(const std::string& localPath, std::string* err = nullptr) {
        if (!acct_.IsLoggedIn()) { if (err) *err = "Sign in first."; return ""; }
        std::string mine = MyId();
        if (mine.empty()) { if (err) *err = "Couldn't resolve your account."; return ""; }
        std::string name = std::filesystem::path(localPath).filename().string();
        std::string safe;
        for (char c : name) safe += (std::isalnum((unsigned char)c) || c == '.' || c == '-' || c == '_') ? c : '_';
        if (safe.empty()) safe = "file";
        char rnd[24]; std::snprintf(rnd, sizeof(rnd), "%08x%08x", (unsigned)std::rand(), (unsigned)std::time(nullptr));
        std::string obj = mine + "/" + rnd + "-" + safe;
        auto r = acct_.Storage().Upload("chat", obj, localPath, MimeFor(safe), Replace());
        if (!r.ok) {
            if (err) *err = r.status == 404 || r.body.find("Bucket not found") != std::string::npos
                ? "Attachments aren't set up on the server yet (run docs/sql/chat_media.sql)."
                : (r.body.empty() ? std::string("Upload failed.") : r.body);
            return "";
        }
        return PublicChatUrl(obj);
    }

    // ---- Personal media library (custom emoji + stickers) --------------------
    // Lives in the same public "chat" bucket under chat/<me>/<folder>/<name>.<ext>
    // (folder = "emoji" or "stickers"), so no extra table is needed: the storage
    // policies already let you write only inside your own folder, and anyone can
    // read by URL. Messages carry the URL inline, so recipients need nothing else.
    struct LibraryItem { std::string name, file, url; };

    // Upload (or replace) an item; returns its public URL ("" on failure).
    std::string UploadToLibrary(const std::string& localPath, const std::string& folder,
                                const std::string& name, std::string* err = nullptr) {
        if (!acct_.IsLoggedIn()) { if (err) *err = "Sign in first."; return ""; }
        std::string mine = MyId();
        if (mine.empty()) { if (err) *err = "Couldn't resolve your account."; return ""; }
        std::string safe;
        for (char c : name) if (std::isalnum((unsigned char)c) || c == '_' || c == '-') safe += (char)std::tolower((unsigned char)c);
        if (safe.empty()) { if (err) *err = "Pick a name (letters, numbers, _ or -)."; return ""; }
        std::string ext = std::filesystem::path(localPath).extension().string();
        for (auto& c : ext) c = (char)std::tolower((unsigned char)c);
        if (ext != ".png" && ext != ".gif" && ext != ".jpg" && ext != ".jpeg" && ext != ".webp") {
            if (err) *err = "Use a PNG, GIF, JPG or WebP image.";
            return "";
        }
        std::string obj = mine + "/" + folder + "/" + safe + ext;
        auto r = acct_.Storage().Upload("chat", obj, localPath, MimeFor(obj), Replace());
        if (!r.ok) {
            if (err) *err = r.status == 404 || r.body.find("Bucket not found") != std::string::npos
                ? "Media isn't set up on the server yet (run docs/sql/chat_media.sql)."
                : (r.body.empty() ? std::string("Upload failed.") : r.body);
            return "";
        }
        return PublicChatUrl(obj);
    }

    // My items in a folder, by name.
    std::vector<LibraryItem> ListLibrary(const std::string& folder) {
        std::vector<LibraryItem> out;
        std::string mine = MyId();
        if (mine.empty()) return out;
        okay::backend::ListOptions page;
        page.prefix = mine + "/" + folder + "/";
        page.limit = 500;
        auto r = acct_.Storage().List("chat", page);
        if (!r.ok) return out;
        for (const auto& o : SplitObjects(r.body)) {
            std::string file = Field(o, "name");
            if (file.empty() || file[0] == '.') continue;   // ".emptyFolderPlaceholder"
            LibraryItem it;
            it.file = file;
            it.name = std::filesystem::path(file).stem().string();
            it.url = PublicChatUrl(mine + "/" + folder + "/" + file);
            out.push_back(it);
        }
        return out;
    }

    bool DeleteFromLibrary(const std::string& folder, const std::string& file) {
        std::string mine = MyId();
        if (mine.empty() || file.empty()) return false;
        return acct_.Storage().RemoveObject("chat", mine + "/" + folder + "/" + file).ok;
    }

    std::string PublicChatUrl(const std::string& obj) const { return acct_.Storage().PublicUrl("chat", obj); }
    /// An upload that replaces an object of the same name (a retry, or a library item uploaded again).
    static okay::backend::UploadOptions Replace() { okay::backend::UploadOptions o; o.upsert = true; return o; }

    // A file message: "[File] <name> (<size>) <url>". Reads as plain text + a
    // link on older clients; newer ones render it as a file card.
    static std::string FileMessageBody(const std::string& name, unsigned long long bytes, const std::string& url) {
        return "[File] " + name + " (" + HumanSize(bytes) + ") " + url;
    }
    static std::string HumanSize(unsigned long long b) {
        char buf[32];
        if (b < 1024ULL) std::snprintf(buf, sizeof(buf), "%llu B", b);
        else if (b < 1024ULL * 1024ULL) std::snprintf(buf, sizeof(buf), "%.1f KB", b / 1024.0);
        else if (b < 1024ULL * 1024ULL * 1024ULL) std::snprintf(buf, sizeof(buf), "%.1f MB", b / (1024.0 * 1024.0));
        else std::snprintf(buf, sizeof(buf), "%.2f GB", b / (1024.0 * 1024.0 * 1024.0));
        return buf;
    }
    static std::string MimeFor(const std::string& name) {
        std::string ext = std::filesystem::path(name).extension().string();
        for (auto& c : ext) c = (char)std::tolower((unsigned char)c);
        if (ext == ".png")  return "image/png";
        if (ext == ".jpg" || ext == ".jpeg") return "image/jpeg";
        if (ext == ".gif")  return "image/gif";
        if (ext == ".webp") return "image/webp";
        if (ext == ".bmp")  return "image/bmp";
        if (ext == ".pdf")  return "application/pdf";
        if (ext == ".txt" || ext == ".log" || ext == ".md") return "text/plain";
        if (ext == ".json") return "application/json";
        if (ext == ".zip")  return "application/zip";
        if (ext == ".wav")  return "audio/wav";
        if (ext == ".mp3")  return "audio/mpeg";
        if (ext == ".ogg")  return "audio/ogg";
        return "application/octet-stream";
    }

private:
    okay::account::AccountService& acct_;
    std::string lastSendError_;
    okay::account::ApiResponse lastSend_;
    bool clientIdMissing_ = false;   // the server has no client_id column (chat_invites.sql not run)
    // POST `jsonOpen` (an object without its closing brace) with the client id when the server knows the
    // column; a resend of the same id is ignored by the server, not stored twice.
    okay::account::ApiResponse PostWithClientId(const std::string& table, const std::string& jsonOpen, const std::string& clientId) {
        const bool withId = !clientIdMissing_ && chat::IsClientId(clientId);
        auto db = acct_.Db();
        if (withId) {
            Query q = db.From(table);
            WithClientId(q);
            auto r = q.Insert(jsonOpen + ClientIdField(clientId) + "}");
            if (!(r.reached && ClientIdColumnMissing(r.status, r.body))) return r;
            clientIdMissing_ = true;
        }
        return db.From(table).Insert(jsonOpen + "}");
    }
    /// Values sent unchanged in the address (ids from the server, my own id, the scope and emoji words), as these
    /// requests always sent them (docs/platform/okay_backend.md section 19).
    static constexpr okay::backend::ValueText kAsIs = okay::backend::ValueText::AsIs;
    /// Add or take back my `emoji` reaction on a message in `scope` ("dm", "group"): the emoji is sent as it is.
    bool ReactIn(const char* scope, std::int64_t messageId, const std::string& emoji, bool on) {
        if (on)
            return acct_.Db().From("message_reactions").Prefer("resolution=ignore-duplicates")
                .Insert(std::string("{\"scope\":\"") + scope + "\",\"target_id\":" + std::to_string(messageId) + ",\"emoji\":" + JStr(emoji) + "}").ok;
        return acct_.Db().From("message_reactions").Eq("scope", scope).Eq("target_id", std::to_string(messageId))
            .Eq("emoji", emoji, kAsIs).Delete().ok;
    }
    /// The address the Supabase provider sends a Query on `table` to, shaped by `shape` (pure: nothing is sent).
    static std::string PathOf(const std::string& table, const std::function<void(Query&)>& shape) {
        okay::backend::supabase::Database none(
            [](const std::string&, const std::string&, const std::string&, const std::string&) { return okay::backend::Response{}; });
        Query q = none.From(table);
        shape(q);
        return okay::backend::supabase::Database::TablePath(q.Build("GET"));
    }
    Support typingState_ = Support::Unknown, messageReads_ = Support::Unknown;
    static void NoteTable(Support& s, const okay::account::ApiResponse& r) {
        if (r.ok) s = Support::Yes;
        else if (r.reached && IsMissingTable(r.status, r.body)) s = Support::Missing;
    }
    std::string myId_;

    // My own profile/user uuid (looked up by username, cached).
    std::string MyId() {
        if (myId_.empty()) {
            auto r = acct_.Db().From("profiles").Select("id").Eq("username", acct_.CurrentSession().username).Get();   // the name percent-encoded
            if (r.ok) { auto o = SplitObjects(r.body); if (!o.empty()) myId_ = Field(o[0], "id"); }
        }
        return myId_;
    }

    // Current UTC time as an ISO-8601 string (for timestamptz columns).
    static std::string IsoNow() { return IsoAt(std::time(nullptr)); }
    static std::string IsoAt(std::time_t t) {
        std::tm tm{};
#if defined(_WIN32)
        gmtime_s(&tm, &t);
#else
        gmtime_r(&t, &tm);
#endif
        char buf[32];
        std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tm);
        return buf;
    }

    static std::int64_t ParseIso(const std::string& ls) {
        return (std::int64_t)okay::account::detail::ParseIsoUtc(ls);   // counted by hand: the same on every platform (no sscanf, timegm or _mkgmtime)
    }
public:
    // Tiny JSON helpers (also used by the launcher's emoji/GIF code).
    // Top-level JSON objects. Braces inside strings ("a { in a message") don't count.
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

/// New group chat messages since the last look, for desktop notifications (okay::chat::Event::Kind::GroupMessage).
/// `lastSeen` (group id -> newest message id seen) is updated; a group seen for the first time only sets its mark, so
/// the first look after a start is not a burst. Messages I sent (`myName`, my public name), messages already read
/// (last_read) and muted groups (`mutedKeys` holds "g:<id>") give no event.
inline std::vector<chat::Event> GroupMessageEvents(const std::vector<Messages::GroupConvo>& groups, std::map<std::int64_t, std::int64_t>& lastSeen,
                                                   const std::string& myName, const std::set<std::string>& mutedKeys = {}) {
    std::vector<chat::Event> out;
    for (const Messages::GroupConvo& g : groups) {
        auto it = lastSeen.find(g.id);
        const bool first = it == lastSeen.end();
        const std::int64_t prev = first ? 0 : it->second;
        lastSeen[g.id] = std::max(prev, g.lastId);
        if (first || g.lastId <= prev || g.lastId <= g.lastRead) continue;
        const std::string who = okay::account::PublicName(g.lastSender);
        if (!myName.empty() && who == myName) continue;
        if (mutedKeys.count("g:" + std::to_string(g.id))) continue;
        chat::Event e; e.kind = chat::Event::Kind::GroupMessage;
        e.fromName = who; e.groupId = g.id; e.messageId = g.lastId; e.text = g.lastBody;
        out.push_back(e);
    }
    return out;
}

} // namespace okay
