#pragma once
// The Notifications feed behind the sidebar bell: items, kinds, read and cleared state, grouping by day and by sender,
// filters, the "seen" rule, the relative time text and the notifications.cfg text. Part of the Launcher system (feature
// map 17.1.12), beside DesktopNotify.hpp (which decides what pops up on the desktop; every pop-up is also an item here).
// No window system and no clock of its own (the caller passes the time), so tests/test_launcher_notify.cpp runs it
// on Linux; launcher/main.cpp only draws it. Our own code, written from the owner's requests (2026-11-25, 2026-11-29).
#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace okl {
namespace feed {

/// What an item is about. The numbers are saved in notifications.cfg (0 to 3 are the old values).
enum Kind : int { kSystem = 0, kFriend = 1, kMessage = 2, kUpdate = 3, kNews = 4, kAccount = 5 };
constexpr int kKindCount = 6;
inline int ClampKind(int k) { return (k >= 0 && k < kKindCount) ? k : (int)kSystem; }

/// The filter chips. All and Unread are always there; a kind's chip shows only when the list has something of that kind.
enum class Filter : int { All = 0, Unread, Friends, Messages, Updates, News, Account, System };
inline const char* FilterLabel(Filter f) {
    static const char* const l[] = {"All", "Unread", "Friends", "Messages", "Updates", "News", "Account", "System"};
    return l[(int)f];
}
inline int FilterKind(Filter f) {   // the kind a kind filter shows, -1 for All and Unread
    switch (f) {
        case Filter::Friends:  return kFriend;
        case Filter::Messages: return kMessage;
        case Filter::Updates:  return kUpdate;
        case Filter::News:     return kNews;
        case Filter::Account:  return kAccount;
        case Filter::System:   return kSystem;
        default:               return -1;
    }
}
inline bool Matches(Filter f, int kind, bool unread) {
    if (f == Filter::All) return true;
    if (f == Filter::Unread) return unread;
    return FilterKind(f) == kind;
}

struct Item {
    std::string key;       // stable identity (de-dup, read and cleared marks)
    std::string title, body;
    int kind = kSystem;
    int gotoTab = -1;      // where a click goes (-1 = nowhere)
    bool read = false;
    long wall = 0;         // unix time it arrived (ages survive a restart)
    std::string group;     // items with the same group, kind and day fold into one row ("msg:<uid>"); "" = never folded
    std::string who;       // the sender's name, for "3 new messages from Sam"
    int count = 1;         // how many events this item stands for
};

enum class Day : int { Today = 0, Yesterday, Earlier };
inline const char* DayLabel(Day d) { return d == Day::Today ? "Today" : d == Day::Yesterday ? "Yesterday" : "Earlier"; }
using DayKeyFn = long (*)(long unixTime);   // a local-calendar day number for a unix time (launcher: DayKey)
inline Day DayOf(long now, long when, DayKeyFn dk) {
    const long d = dk(when);
    if (d == dk(now)) return Day::Today;
    if (d == dk(now - 86400)) return Day::Yesterday;
    return Day::Earlier;
}

/// "Just now", "5 min ago", "1 hour ago", "3 days ago", "2 weeks ago", "4 months ago".
inline std::string AgeText(long seconds) {
    if (seconds < 0) seconds = 0;
    auto n = [](long v, const char* one, const char* many) { return std::to_string(v) + " " + (v == 1 ? one : many) + " ago"; };
    if (seconds < 45) return "Just now";
    if (seconds < 3600) return n(std::max(1L, (seconds + 30) / 60), "min", "min");
    if (seconds < 86400) return n(seconds / 3600, "hour", "hours");
    if (seconds < 14 * 86400L) return n(seconds / 86400, "day", "days");
    if (seconds < 60 * 86400L) return n(seconds / (7 * 86400L), "week", "weeks");
    return n(seconds / (30 * 86400L), "month", "months");
}
/// The bell's number: nothing for 0, "99+" past 99.
inline std::string BadgeText(int unread) { return unread <= 0 ? "" : unread > 99 ? "99+" : std::to_string(unread); }

/// The title of a row that folds `count` events: "3 new messages from Sam".
inline std::string GroupTitle(const Item& it, int count) {
    if (count <= 1) return it.title;
    const std::string c = std::to_string(count);
    switch (it.kind) {
        case kMessage: return c + " new messages" + (it.who.empty() ? "" : " from " + it.who);
        case kFriend:  return c + " friend requests";
        default:       return it.title + " (" + c + ")";
    }
}

/// One line of the list: one item, or several items folded together.
struct Row {
    std::vector<std::string> keys;   // every item folded into the row (the newest first)
    std::string title, body;         // of the newest item (the title says the count when folded)
    int kind = kSystem, gotoTab = -1, count = 1;
    bool unread = false;             // any folded item is unread
    long wall = 0;                   // the newest item's time
    Day day = Day::Today;
};

/// The search box: every word of `query` appears (any case) in the row's title or body.
inline bool TextMatches(const Row& r, const std::string& query) {
    auto lower = [](std::string v) { for (char& c : v) if (c >= 'A' && c <= 'Z') c = (char)(c + 32); return v; };
    const std::string hay = lower(r.title + " " + r.body);
    const std::string q = lower(query);
    std::size_t i = 0;
    while (i < q.size()) {
        while (i < q.size() && q[i] == ' ') ++i;
        std::size_t e = i;
        while (e < q.size() && q[e] != ' ') ++e;
        if (e > i && hay.find(q.substr(i, e - i)) == std::string::npos) return false;
        i = e;
    }
    return true;
}

/// The items, as a plain value so it can be saved and tested.
class Feed {
public:
    static constexpr std::size_t kMaxItems = 50;
    std::vector<Item> items;                      // newest first
    std::set<std::string> readSigs, goneSigs;     // "key\nbody": what was read and what was cleared, kept across launches

    static std::string Sig(const Item& n) { return n.key + "\n" + n.body; }

    /// Add or update by key. New ones land on top, unread unless this text was read before. A cleared text never comes back.
    /// Returns true when a brand-new item was made (a toast can be shown once). A changed text counts as new (unread again).
    bool Upsert(const std::string& key, const std::string& title, const std::string& body, int kind, int gotoTab, long now,
                const std::string& group = "", const std::string& who = "", int count = 1) {
        const std::string sig = key + "\n" + body;
        for (auto it = items.begin(); it != items.end(); ++it)
            if (it->key == key) {
                if (goneSigs.count(sig)) { items.erase(it); return false; }
                if (it->body != body) { it->read = readSigs.count(sig) != 0; if (!it->read) it->wall = now; }
                it->title = title; it->body = body; it->gotoTab = gotoTab; it->kind = ClampKind(kind);
                it->group = group; it->who = who; it->count = std::max(1, count);
                return false;
            }
        if (goneSigs.count(sig)) return false;
        Item n; n.key = key; n.title = title; n.body = body; n.kind = ClampKind(kind); n.gotoTab = gotoTab; n.wall = now;
        n.group = group; n.who = who; n.count = std::max(1, count);
        n.read = readSigs.count(sig) != 0;
        items.insert(items.begin(), n);
        if (items.size() > kMaxItems) items.pop_back();
        return true;
    }
    /// Drop an item whose condition no longer holds (the last friend request was answered). It is not "cleared".
    void Remove(const std::string& key) {
        items.erase(std::remove_if(items.begin(), items.end(), [&](const Item& n) { return n.key == key; }), items.end());
    }

    int Unread() const { int c = 0; for (const auto& n : items) if (!n.read) ++c; return c; }
    int Total() const { return (int)items.size(); }
    bool HasKind(int kind) const { for (const auto& n : items) if (n.kind == kind) return true; return false; }

    void MarkRead(const std::vector<std::string>& keys, bool read) {
        for (auto& n : items)
            if (std::find(keys.begin(), keys.end(), n.key) != keys.end()) {
                n.read = read;
                if (read) readSigs.insert(Sig(n)); else readSigs.erase(Sig(n));
            }
    }
    void MarkRead(const std::string& key, bool read) { MarkRead(std::vector<std::string>{key}, read); }
    void MarkAllRead() { for (auto& n : items) { n.read = true; readSigs.insert(Sig(n)); } }
    void Clear(const std::vector<std::string>& keys) {
        for (auto it = items.begin(); it != items.end();)
            if (std::find(keys.begin(), keys.end(), it->key) != keys.end()) { goneSigs.insert(Sig(*it)); it = items.erase(it); }
            else ++it;
    }
    void Clear(const std::string& key) { Clear(std::vector<std::string>{key}); }
    void ClearAll() { for (const auto& n : items) goneSigs.insert(Sig(n)); items.clear(); }

    /// The chips to show: All and Unread, then each kind that has an item (and the chosen one, so it can be left again).
    std::vector<Filter> VisibleFilters(Filter chosen) const {
        std::vector<Filter> v{Filter::All, Filter::Unread};
        for (int f = (int)Filter::Friends; f <= (int)Filter::System; ++f)
            if ((Filter)f == chosen || HasKind(FilterKind((Filter)f))) v.push_back((Filter)f);
        return v;
    }

    /// The list for a filter: newest first, items of one sender (same group, kind and day) folded into one row.
    std::vector<Row> View(Filter f, long now, DayKeyFn dk) const {
        std::vector<const Item*> order;
        for (const auto& n : items) order.push_back(&n);
        std::stable_sort(order.begin(), order.end(), [](const Item* a, const Item* b) { return a->wall > b->wall; });
        std::vector<Row> rows;
        std::vector<const Item*> first;   // the newest item of each row
        for (const Item* n : order) {
            const Day d = DayOf(now, n->wall, dk);
            std::size_t into = rows.size();
            if (!n->group.empty())
                for (std::size_t i = 0; i < rows.size(); ++i)
                    if (first[i]->group == n->group && first[i]->kind == n->kind && rows[i].day == d) { into = i; break; }
            if (into < rows.size()) {
                rows[into].keys.push_back(n->key); rows[into].count += n->count; rows[into].unread = rows[into].unread || !n->read;
                continue;
            }
            Row r; r.keys.push_back(n->key); r.title = n->title; r.body = n->body; r.kind = n->kind; r.gotoTab = n->gotoTab;
            r.count = n->count; r.unread = !n->read; r.wall = n->wall; r.day = d;
            rows.push_back(r); first.push_back(n);
        }
        for (std::size_t i = 0; i < rows.size(); ++i)
            if (rows[i].count > 1) rows[i].title = GroupTitle(*first[i], rows[i].count);
        rows.erase(std::remove_if(rows.begin(), rows.end(), [&](const Row& r) { return !Matches(f, r.kind, r.unread); }), rows.end());
        return rows;
    }

    // ---- notifications.cfg ---------------------------------------------------------------------------------------
    // Lines: "n<TAB>key<TAB>kind<TAB>gotoTab<TAB>read<TAB>wall<TAB>title<TAB>body[<TAB>group<TAB>who<TAB>count]",
    // "r<TAB>sig" (read) and "x<TAB>sig" (cleared). The first 8 columns are the old format; the last 3 are new and
    // optional, so an old file loads and a new file is only extended. Live counts ("dyn:", "demo:") are not saved.
    static std::string Esc(const std::string& v) {
        std::string o; o.reserve(v.size());
        for (char c : v) { if (c == '\\') o += "\\\\"; else if (c == '\t') o += "\\t"; else if (c == '\n') o += "\\n"; else if (c != '\r') o += c; }
        return o;
    }
    static std::string Unesc(const std::string& v) {
        std::string o; o.reserve(v.size());
        for (std::size_t i = 0; i < v.size(); ++i) {
            if (v[i] == '\\' && i + 1 < v.size()) { const char c = v[++i]; o += c == 't' ? '\t' : c == 'n' ? '\n' : c; }
            else o += v[i];
        }
        return o;
    }
    /// Keeps the read marks of the items shown and returns a number that changes whenever something worth saving changed.
    std::size_t Fingerprint() {
        std::size_t h = items.size();
        for (auto& n : items) {
            if (n.read && readSigs.insert(Sig(n)).second) h += 7;
            h = h * 131 + std::hash<std::string>()(n.key) + (n.read ? 1 : 0) + std::hash<std::string>()(n.body);
        }
        return h * 131 + goneSigs.size() + readSigs.size();
    }
    std::string Save() const {
        std::string out;
        for (const auto& n : items) {
            if (n.key.rfind("dyn:", 0) == 0 || n.key.rfind("demo:", 0) == 0) continue;
            out += "n\t" + Esc(n.key) + '\t' + std::to_string(n.kind) + '\t' + std::to_string(n.gotoTab) + '\t' + (n.read ? "1" : "0") + '\t' +
                   std::to_string(n.wall) + '\t' + Esc(n.title) + '\t' + Esc(n.body) + '\t' + Esc(n.group) + '\t' + Esc(n.who) + '\t' +
                   std::to_string(n.count) + '\n';
        }
        // Keep the marks bounded, dropping ones no longer in the list first (sets are sorted by text, not age).
        auto trimmed = [&](std::set<std::string> sigs) {
            if (sigs.size() <= 400) return sigs;
            std::set<std::string> live;
            for (const auto& n : items) live.insert(Sig(n));
            for (auto it = sigs.begin(); it != sigs.end() && sigs.size() > 400;) it = live.count(*it) ? std::next(it) : sigs.erase(it);
            return sigs;
        };
        for (const auto& s : trimmed(readSigs)) out += "r\t" + Esc(s) + '\n';
        for (const auto& s : trimmed(goneSigs)) out += "x\t" + Esc(s) + '\n';
        return out;
    }
    void Load(const std::string& text, long now) {
        std::size_t pos = 0;
        while (pos < text.size()) {
            std::size_t e = text.find('\n', pos);
            if (e == std::string::npos) e = text.size();
            const std::string line = text.substr(pos, e - pos);
            pos = e + 1;
            std::vector<std::string> c;
            std::size_t st = 0;
            for (std::size_t i = 0; i <= line.size(); ++i)
                if (i == line.size() || line[i] == '\t') { c.push_back(line.substr(st, i - st)); st = i + 1; }
            if (c.size() == 2 && c[0] == "r") readSigs.insert(Unesc(c[1]));
            else if (c.size() == 2 && c[0] == "x") goneSigs.insert(Unesc(c[1]));
            else if ((c.size() == 8 || c.size() == 11) && c[0] == "n" && items.size() < kMaxItems) {
                Item n; n.key = Unesc(c[1]); n.kind = ClampKind(std::atoi(c[2].c_str())); n.gotoTab = std::atoi(c[3].c_str());
                n.read = c[4] == "1"; n.wall = std::atol(c[5].c_str()); n.title = Unesc(c[6]); n.body = Unesc(c[7]);
                if (c.size() == 11) { n.group = Unesc(c[8]); n.who = Unesc(c[9]); n.count = std::max(1, std::atoi(c[10].c_str())); }
                if (n.title.rfind("What's new in vv", 0) == 0) n.title.erase(14, 1);   // saved by an older launcher with a doubled "v"
                if (n.wall > now) n.wall = now;
                items.push_back(n);
            }
        }
        // The x lines may come after the n lines: a cleared item stays gone.
        items.erase(std::remove_if(items.begin(), items.end(), [&](const Item& n) { return goneSigs.count(Sig(n)) != 0; }), items.end());
    }
};

/// "Seen" rule: opening the list does not read everything. An unread row counts as read after it stayed on screen for
/// `needSeconds`. The page calls Tick once a frame with the unread rows currently visible.
class SeenTracker {
public:
    float needSeconds = 1.5f;
    std::vector<std::string> Tick(const std::vector<std::string>& visibleUnread, float dt) {
        std::map<std::string, float> next;
        std::vector<std::string> seen;
        for (const auto& k : visibleUnread) {
            const auto it = dwell_.find(k);
            const float t = (it == dwell_.end() ? 0.0f : it->second) + dt;
            if (t >= needSeconds) seen.push_back(k); else next[k] = t;
        }
        dwell_.swap(next);   // a row that scrolled out of view starts again
        return seen;
    }
    void Reset() { dwell_.clear(); }
private:
    std::map<std::string, float> dwell_;
};

} // namespace feed
} // namespace okl
