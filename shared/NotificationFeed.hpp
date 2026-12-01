#pragma once
// The notification feed: the list behind the bell (newest first), with read / unread and cleared marks that survive a
// restart. Moved out of launcher/main.cpp (where it was `Notif`, `g_notifs`, UpsertNotif, RemoveNotif, NotifUnread,
// SaveNotifs and LoadNotifs) so the launcher and OkayConsole (console/system, docs/platform/okayconsole.md "System
// services") keep ONE feed and one file format. Part of the Launcher system's notifications (feature map 17.1.12).
//
// The file (notifications.cfg) is plain text, one record per line, fields split by tabs, with \\ \t \n escaped:
//   n <key> <kind> <gotoTab> <read 0/1> <unix time> <title> <body>     one notification (at most kMaxItems are kept)
//   r <key\nbody>                                                       "read" mark
//   x <key\nbody>                                                       "cleared" mark (a cleared text never comes back)
// Marks are keyed by key + body, so a notification whose text changes ("2 friend requests" -> "3") counts as new.
// The format is the launcher's, unchanged, so an existing notifications.cfg keeps working.
//
// Server notifications (docs/sql/notifications.sql, read by okay/Platform/Notifications.hpp) join the same feed through
// AddServer, so there is still one feed. Pure: no window, no clock (the caller passes the time), no threads (rule 21a).
// Tested in tests/test_okayconsole_system.cpp and (the server rows) tests/test_mobile_backend.cpp.
// Our own code.
#include "okay/Core/StringUtil.hpp"   // okay::str::SplitExact (the tab-split lines)
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace okay {
namespace feed {

/// What a notification is about. The launcher used 0..3 before the move; OkayConsole adds the rest.
enum Kind : int { System = 0, Friend = 1, Message = 2, Update = 3, Download = 4, Achievement = 5, FriendOnline = 6,
                  GameInvite = 7, TestSession = 8 };

/// The Kind of a server notification row's `kind` word (docs/sql/notifications.sql; okay/Platform/Notifications.hpp).
inline int KindFromServer(const std::string& kind) {
    if (kind == "friend_request" || kind == "friend_accepted") return Friend;
    if (kind == "message") return Message;
    if (kind == "game_invite") return GameInvite;
    if (kind == "test_invite" || kind == "test_feedback") return TestSession;
    return System;
}
/// The key a server notification has in the feed ("srv:<id>"), and back (0 when `key` is not one).
inline std::string ServerKey(long long id) { return "srv:" + std::to_string(id); }
inline long long ServerIdOf(const std::string& key) {
    if (key.rfind("srv:", 0) != 0 || key.size() < 5) return 0;
    long long v = 0;
    for (std::size_t i = 4; i < key.size(); ++i) {
        if (key[i] < '0' || key[i] > '9' || v > 100000000000000000LL) return 0;
        v = v * 10 + (key[i] - '0');
    }
    return v;
}

struct Item {
    std::string key;            ///< stable identity (de-dup / mark read)
    std::string title;
    std::string body;
    int kind = System;          ///< Kind
    std::uint32_t time = 0;     ///< millisecond ticks when it arrived (for "2 min ago"; wraps after ~49 days)
    bool read = false;
    int gotoTab = -1;           ///< where a click goes: the app's own page number (-1 = none)
    long wall = 0;              ///< unix time it arrived (so ages survive a restart)
};

class Feed {
public:
    static constexpr std::size_t kMaxItems = 50;   ///< oldest drop off
    static constexpr std::size_t kMaxMarks = 400;  ///< read / cleared marks kept (live ones are never dropped)

    std::vector<Item> items;                       ///< newest first
    std::set<std::string> readSigs, goneSigs;      ///< "key\nbody" of read and cleared notifications
    /// Keys starting with one of these are rebuilt each run and never saved (the launcher's "dyn:" and "demo:").
    std::vector<std::string> unsavedPrefixes;

    static std::string Sig(const Item& n) { return n.key + "\n" + n.body; }

    /// Add or update a notification by key (new ones land at the top, unread unless that text was read before).
    /// True when a brand-new one was added (so a toast is shown once). A text that was cleared never comes back.
    bool Upsert(const std::string& key, const std::string& title, const std::string& body, int kind, int gotoTab,
                std::uint32_t nowTicks, long nowWall) {
        const std::string sig = key + "\n" + body;
        for (auto it = items.begin(); it != items.end(); ++it)
            if (it->key == key) {
                if (goneSigs.count(sig)) { items.erase(it); return false; }   // this text was cleared before
                if (it->body != body) it->read = readSigs.count(sig) != 0;
                it->title = title; it->body = body; it->gotoTab = gotoTab;
                return false;
            }
        if (goneSigs.count(sig)) return false;   // cleared: don't bring it back
        Item n;
        n.key = key; n.title = title; n.body = body; n.kind = kind;
        n.time = nowTicks; n.wall = nowWall; n.gotoTab = gotoTab;
        n.read = readSigs.count(sig) != 0;       // already seen in an earlier session
        items.insert(items.begin(), n);
        if (items.size() > kMaxItems) items.pop_back();
        return true;
    }
    /// Fold in one server notification row (okay/Platform/Notifications.hpp gives the words): the same feed, keyed
    /// "srv:<id>", so it keeps its read / cleared marks like any other. `readOnServer`: marked read on another device, so it
    /// is read here too. A row whose text changed (three messages instead of two) counts as new again. True when it was new.
    bool AddServer(long long id, const std::string& kindWord, const std::string& title, const std::string& body, bool readOnServer,
                   int gotoTab, std::uint32_t nowTicks, long wall) {
        if (id <= 0) return false;
        const std::string key = ServerKey(id);
        const bool added = Upsert(key, title, body, KindFromServer(kindWord), gotoTab, nowTicks, wall);
        if (readOnServer) MarkRead(key);
        return added;
    }
    /// The ids of server notifications read here, of those in `unreadOnServer`: what to mark read on the server
    /// (Notifications::MarkRead) so the other devices agree. A cleared one counts as read.
    std::vector<long long> ServerIdsReadHere(const std::vector<long long>& unreadOnServer) const {
        std::vector<long long> out;
        for (long long id : unreadOnServer) {
            const std::string key = ServerKey(id);
            bool read = true;   // not in the list any more: cleared (or dropped as old), so read
            for (const auto& n : items)
                if (n.key == key) { read = n.read; break; }
            if (read) out.push_back(id);
        }
        return out;
    }
    /// Drop a notification whose condition no longer holds (the last friend request was accepted). Not a "clear".
    void Remove(const std::string& key) {
        for (auto it = items.begin(); it != items.end(); ++it)
            if (it->key == key) { items.erase(it); return; }
    }
    int Unread() const {
        int c = 0;
        for (const auto& n : items) if (!n.read && !goneSigs.count(Sig(n))) ++c;
        return c;
    }
    /// Mark one read (it stays read after a restart). False when there is no such key.
    bool MarkRead(const std::string& key) {
        for (auto& n : items)
            if (n.key == key) { n.read = true; readSigs.insert(Sig(n)); return true; }
        return false;
    }
    void MarkAllRead() { for (auto& n : items) { n.read = true; readSigs.insert(Sig(n)); } }
    /// Clear one / all: gone from the list and never brought back with the same text.
    void Clear(const std::string& key) {
        for (auto it = items.begin(); it != items.end(); ++it)
            if (it->key == key) { goneSigs.insert(Sig(*it)); items.erase(it); return; }
    }
    void ClearAll() { for (const auto& n : items) goneSigs.insert(Sig(n)); items.clear(); }

    /// Fold in what another program wrote to the same file (`disk`, read under the file's lock): the read and cleared marks of
    /// both, a newer text of a notification both have, and the notifications only `disk` has unless their key is in `known`
    /// (keys this program has had before: one it dropped on purpose stays dropped). The list stays newest first and at most
    /// kMaxItems long. The launcher and OkayConsole keep one notifications.cfg this way (docs/platform/okayconsole.md "One
    /// experience"). True when something changed.
    bool MergeFrom(const Feed& disk, const std::set<std::string>& known) {
        bool changed = false;
        for (const auto& sg : disk.readSigs) changed |= readSigs.insert(sg).second;
        for (const auto& sg : disk.goneSigs) changed |= goneSigs.insert(sg).second;
        for (const Item& d : disk.items) {
            if (Unsaved(d.key)) continue;
            auto it = std::find_if(items.begin(), items.end(), [&](const Item& n) { return n.key == d.key; });
            if (it == items.end()) {
                if (known.count(d.key)) continue;
                items.push_back(d);
                changed = true;
            } else if (d.wall > it->wall && (d.body != it->body || d.title != it->title)) {
                const bool wasRead = it->read && d.body == it->body;
                *it = d;
                it->read = it->read || wasRead;
                changed = true;
            } else if (d.read && !it->read && d.body == it->body) {
                it->read = true;
                changed = true;
            }
        }
        for (auto it = items.begin(); it != items.end();) {
            const std::string sg = Sig(*it);
            if (goneSigs.count(sg)) { it = items.erase(it); changed = true; continue; }
            if (!it->read && readSigs.count(sg)) { it->read = true; changed = true; }
            ++it;
        }
        std::stable_sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.wall > b.wall; });
        if (items.size() > kMaxItems) items.resize(kMaxItems);
        return changed;
    }
    /// Every key in the list now (for MergeFrom's `known`).
    void AddKeysTo(std::set<std::string>& known) const { for (const auto& n : items) known.insert(n.key); }

    // ---- the file ----------------------------------------------------------------------------------------------------
    static std::string Esc(const std::string& v) {
        std::string o;
        o.reserve(v.size());
        for (char c : v) {
            if (c == '\\') o += "\\\\"; else if (c == '\t') o += "\\t"; else if (c == '\n') o += "\\n"; else if (c != '\r') o += c;
        }
        return o;
    }
    static std::string Unesc(const std::string& v) {
        std::string o;
        o.reserve(v.size());
        for (std::size_t i = 0; i < v.size(); ++i) {
            if (v[i] == '\\' && i + 1 < v.size()) { const char c = v[++i]; o += c == 't' ? '\t' : c == 'n' ? '\n' : c; }
            else o += v[i];
        }
        return o;
    }
    bool Unsaved(const std::string& key) const {
        for (const auto& p : unsavedPrefixes) if (key.rfind(p, 0) == 0) return true;
        return false;
    }
    /// The file's text. Trims the read / cleared marks to kMaxMarks, dropping ones no longer in the feed first.
    std::string ToText() {
        std::ostringstream f;
        for (const auto& n : items) {
            if (Unsaved(n.key)) continue;   // live counts are rebuilt each run
            f << "n\t" << Esc(n.key) << '\t' << n.kind << '\t' << n.gotoTab << '\t' << (n.read ? 1 : 0) << '\t' << n.wall << '\t'
              << Esc(n.title) << '\t' << Esc(n.body) << '\n';
        }
        // (sets are sorted by text, not age, so never evict a live notification's mark)
        auto trim = [this](std::set<std::string>& sigs) {
            if (sigs.size() <= kMaxMarks) return;
            std::set<std::string> live;
            for (const auto& n : items) live.insert(Sig(n));
            for (auto it = sigs.begin(); it != sigs.end() && sigs.size() > kMaxMarks;)
                it = live.count(*it) ? std::next(it) : sigs.erase(it);
        };
        trim(readSigs);
        trim(goneSigs);
        for (const auto& sg : readSigs) f << "r\t" << Esc(sg) << '\n';
        for (const auto& sg : goneSigs) f << "x\t" << Esc(sg) << '\n';
        return f.str();
    }
    /// Read the file's text (adds to what is there). `nowTicks` / `nowWall` turn each saved unix time back into ticks.
    void FromText(const std::string& text, std::uint32_t nowTicks, long nowWall) {
        std::istringstream f(text);
        std::string line;
        while (std::getline(f, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();   // a file written in text mode on Windows
            const std::vector<std::string> c = okay::str::SplitExact(line, '\t');
            if (c.size() == 2 && c[0] == "r") readSigs.insert(Unesc(c[1]));
            else if (c.size() == 2 && c[0] == "x") goneSigs.insert(Unesc(c[1]));
            else if (c.size() == 8 && c[0] == "n" && items.size() < kMaxItems) {
                Item n;
                n.key = Unesc(c[1]); n.kind = std::atoi(c[2].c_str()); n.gotoTab = std::atoi(c[3].c_str());
                n.read = c[4] == "1"; n.wall = std::atol(c[5].c_str()); n.title = Unesc(c[6]); n.body = Unesc(c[7]);
                const long age = std::clamp(nowWall - n.wall, 0L, 40L * 86400L);   // ticks wrap after ~49 days
                n.time = nowTicks - (std::uint32_t)age * 1000u;                    // ages are (now - time) mod 2^32
                items.push_back(n);
            }
        }
        items.erase(std::remove_if(items.begin(), items.end(), [this](const Item& n) { return goneSigs.count(Sig(n)) != 0; }), items.end());
    }
    /// Save to / load from a file (UTF-8 path; the launcher's and OkayConsole's notifications.cfg in their data folders).
    bool Save(const std::string& path) {
        const std::string text = ToText();
        std::ofstream f(std::filesystem::u8path(path), std::ios::binary | std::ios::trunc);
        if (!f) return false;
        f << text;
        return static_cast<bool>(f);
    }
    bool Load(const std::string& path, std::uint32_t nowTicks, long nowWall) {
        std::ifstream f(std::filesystem::u8path(path), std::ios::binary);
        if (!f) return false;
        std::ostringstream ss;
        ss << f.rdbuf();
        FromText(ss.str(), nowTicks, nowWall);
        return true;
    }
};

}  // namespace feed
}  // namespace okay
