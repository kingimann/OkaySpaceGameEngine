#pragma once
// Server notifications: the rows the server writes when something happens to a player (a friend request, a message, a game
// or test-session invite, test feedback; docs/sql/notifications.sql), read here and shown in the one notification feed
// (shared/NotificationFeed.hpp, Feed::AddServer). Only the recipient can read, mark or delete their rows (the server's rules).
//
// Push delivery to a phone that is asleep (Apple's APNs, Google's FCM) is NOT here: it needs the owner's keys with Apple and
// Google and a server function to send them. Until then a phone sees new rows when the app opens or polls.
//
// Everything goes through OkayBackend's Database (okay/Backend/Database.hpp), so tests answer from a fake transport and the
// account service's Db() carries the signed-in token. Header-only, no <mutex>/<thread> (CLAUDE.md rule 21a). Our own code,
// written from the table it reads and PostgREST's documented URL interface.
#include "okay/Backend/Database.hpp"
#include "okay/Core/Json.hpp"
#include "okay/Platform/Account/AccountDetail.hpp"   // detail::ParseIsoUtc, PublicName

#include <string>
#include <utility>
#include <vector>

namespace okay {

/// One row of docs/sql/notifications.sql.
struct ServerNotification {
    long long   id = 0;
    std::string kind;          ///< friend_request, friend_accepted, game_invite, message, test_invite, test_feedback
    std::string actorName;     ///< who caused it (a public name, never an email)
    std::string title;         ///< payload "title": the game, or the test session
    std::string code;          ///< payload "code": a test session's share code
    long long   sessionId = 0; ///< payload "session_id"
    int         count = 1;     ///< payload "count": messages folded into one row
    bool        crashed = false;
    long long   created = 0;   ///< unix seconds
    bool        read = false;
};

class Notifications {
public:
    explicit Notifications(okay::backend::Database& db) : db_(db) {}

    /// My newest notifications, newest first (at most `limit`, 1..200). `reached` (optional) is false when the server could
    /// not be asked or refused (offline, signed out, notifications.sql not run).
    std::vector<ServerNotification> Fetch(int limit = 50, bool* reached = nullptr) {
        if (limit < 1) limit = 1;
        if (limit > 200) limit = 200;
        const auto r = db_.From("notifications").Select("id,kind,actor_name,payload,created_at,read_at")
                           .Order("id", true).Limit(limit).Get();
        if (reached) *reached = r.ok;
        return r.ok ? Parse(r.body) : std::vector<ServerNotification>();
    }
    /// Mark these read on the server (every device then shows them read). True when the server took it.
    bool MarkRead(const std::vector<long long>& ids) {
        if (ids.empty()) return true;
        std::string list;
        for (long long id : ids) list += (list.empty() ? "" : ",") + std::to_string(id);
        return db_.Rpc("notifications_mark_read", "{\"p_ids\":[" + list + "]}").ok;
    }
    bool MarkAllRead() { return db_.Rpc("notifications_mark_read", "{\"p_ids\":null}").ok; }
    /// Delete one of mine.
    bool Remove(long long id) {
        return id > 0 && db_.From("notifications").Eq("id", std::to_string(id)).Delete().ok;
    }

    /// The rows of a PostgREST answer (a JSON array). Unknown kinds are kept (shown as "System"); rows without an id are
    /// dropped. Names go through PublicName (never an email).
    static std::vector<ServerNotification> Parse(const std::string& body) {
        std::vector<ServerNotification> out;
        okay::json::Value v;
        if (!okay::json::Parse(body, v) || !v.IsArray()) return out;
        for (const auto& row : v.array) {
            ServerNotification n;
            std::uint64_t id = 0;
            const okay::json::Value* f = row.Get("id");
            if (!f || !f->AsIndex(id) || id == 0) continue;
            n.id = (long long)id;
            n.kind = Str(row, "kind");
            n.actorName = okay::account::PublicName(Str(row, "actor_name"));
            n.created = okay::account::detail::ParseIsoUtc(Str(row, "created_at"));
            const okay::json::Value* readAt = row.Get("read_at");
            n.read = readAt && !readAt->IsNull();
            if (const okay::json::Value* p = row.Get("payload"); p && p->IsObject()) {
                n.title = Str(*p, "title");
                n.code = Str(*p, "code");
                std::uint64_t u = 0;
                if (const okay::json::Value* s = p->Get("session_id"); s && s->AsIndex(u)) n.sessionId = (long long)u;
                if (const okay::json::Value* c = p->Get("count"); c && c->AsIndex(u) && u > 0 && u < 1000000) n.count = (int)u;
                if (const okay::json::Value* c = p->Get("crashed"); c && c->IsBool()) n.crashed = c->boolean;
            }
            out.push_back(std::move(n));
        }
        return out;
    }

    /// The title and line shown in the feed, in plain words.
    static std::pair<std::string, std::string> Text(const ServerNotification& n) {
        const std::string who = n.actorName.empty() ? std::string("Someone") : n.actorName;
        if (n.kind == "friend_request") return {"Friend request", who + " wants to be your friend."};
        if (n.kind == "friend_accepted") return {"New friend", who + " accepted your friend request."};
        if (n.kind == "message")
            return {"New message", n.count > 1 ? who + " sent you " + std::to_string(n.count) + " messages." : who + " sent you a message."};
        if (n.kind == "game_invite")
            return {"Game invite", who + " invited you to play" + (n.title.empty() ? std::string(".") : " " + n.title + ".")};
        if (n.kind == "test_invite")
            return {"Test invite", who + " invited you to test " + (n.title.empty() ? std::string("a game") : n.title) +
                                   (n.code.empty() ? std::string(".") : ". Code: " + n.code)};
        if (n.kind == "test_feedback")
            return {n.crashed ? "Crash report" : "Test feedback",
                    who + (n.crashed ? " sent a crash report on " : " sent feedback on ") + (n.title.empty() ? std::string("your test") : n.title) + "."};
        return {"Notification", who.empty() ? std::string() : "From " + who + "."};
    }

private:
    okay::backend::Database& db_;

    static std::string Str(const okay::json::Value& o, const char* key) {
        const okay::json::Value* f = o.Get(key);
        return f && f->IsString() ? f->string : std::string();
    }
};

}  // namespace okay
