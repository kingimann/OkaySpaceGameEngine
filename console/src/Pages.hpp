#pragma once
// OkayConsole's Friends, Messages and Store pages (stage 2): the models, with no UI, and where each piece goes. Home.hpp's model
// hands a page every press while the focus is in it (Cmd::Page); the page answers with a PageResult (what the host should do)
// or LeaveUp (the focus goes back to the tabs) / LeaveBack (B on the page's first column: back to Home). PagesDraw.cpp draws
// them; console/main.cpp fills them from the launcher's own data code (okay::Friends, okay::Messages and okay::Workshop over
// the same account session; the friend list's rules are launcher/FriendsList.hpp's; downloads are shared/DownloadQueue's).
// tests/test_okayconsole_pages.cpp checks them headless. Our own design and wording.
//
//   Friends   the list on the left ("Add a friend" first, then the launcher's groups: requests, in a game, online, away,
//             offline, sent), the focused person's profile on the right with their buttons (the launcher's friend menu, the
//             parts OkayConsole does: Send message, Accept, Decline, Cancel request, Remove friend).
//   Messages  conversations and group chats on the left with their unread numbers, the open one on the right: its messages,
//             newest at the bottom, and "Write a message" (the on-screen keyboard). Up / down on the right scroll.
//   Store     Browse (a grid of the Marketplace's games; A opens one: details and Get) and Downloads (the install queue:
//             queued, downloading, paused, failed, done, with progress and time left; Pause / Resume / Cancel / Retry).
#include <cstdint>
#include "Home.hpp"
#include "FriendsList.hpp"   // launcher/: okayfriends::Person, GroupFriends, StatusLine, FriendMenu, ConfirmText

#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <vector>

namespace okay::console {

/// Store, Friends and Messages are pages of their own: the presses go to them (Home.hpp Model, Cmd::Page).
inline bool IsPageSection(Section s) { return s == Section::Store || s == Section::Friends || s == Section::Messages; }

/// What a page asks the host to do.
enum class PageCmd : int {
    None, Moved, LeaveUp, LeaveBack,
    AddFriend,        ///< open the keyboard for a friend's name
    FriendAction,     ///< `act` on `key` (a person's id)
    OpenConversation, ///< `key` ("d:<uid>" / "g:<id>")
    Compose,          ///< open the keyboard to write in the open conversation
    OpenItem,         ///< Store: `index` was opened (the host may fetch more about it)
    Get,              ///< Store: get / install / update item `index`
    QueueAction,      ///< Store downloads: `act` (a QueueAct) on download `id`
    SwitchView,       ///< Store: Browse <-> Downloads
};
struct PageResult {
    PageCmd cmd = PageCmd::None;
    int index = -1, act = 0, id = 0;
    std::string key;
    PageResult() = default;
    explicit PageResult(PageCmd c) : cmd(c) {}
};

// ---- Friends -----------------------------------------------------------------------------------------------------------

/// More about a person for the profile panel (okay::Friend's public profile fields).
struct FriendProfile { std::string bio, favoriteGame, location; };
/// The friend menu's actions OkayConsole does (the rest are the launcher's: inviting, parties, blocking).
inline bool ConsoleDoes(okayfriends::Act a) {
    using A = okayfriends::Act;
    return a == A::Message || a == A::Accept || a == A::Decline || a == A::Cancel || a == A::Remove;
}

class FriendsPage {
public:
    /// One line of the list: a heading, the "Add a friend" button, or a person.
    struct Line { enum Kind { Add, Heading, Person } kind = Person; okayfriends::Group group = okayfriends::Group::Online; okayfriends::Person p; };

    /// The people (the launcher's okayfriends::Person, filled from okay::Friend). The focus stays on the same person.
    void SetPeople(std::vector<okayfriends::Person> people, std::map<std::string, FriendProfile> profiles = {}) {
        const std::string keep = FocusedId();
        people_ = std::move(people); profiles_ = std::move(profiles);
        lines_.clear();
        Line add; add.kind = Line::Add; lines_.push_back(add);
        for (const okayfriends::Section& s : okayfriends::GroupFriends(people_, "")) {
            Line h; h.kind = Line::Heading; h.group = s.group; lines_.push_back(h);
            for (const okayfriends::Person& p : s.people) { Line l; l.kind = Line::Person; l.group = s.group; l.p = p; lines_.push_back(l); }
        }
        if (!keep.empty()) for (std::size_t i = 0; i < lines_.size(); ++i) if (lines_[i].kind == Line::Person && lines_[i].p.id == keep) line_ = (int)i;
        line_ = std::clamp(line_, 0, (int)lines_.size() - 1);
        if (lines_[(std::size_t)line_].kind == Line::Heading) line_ = NextFocusable(line_, 1);
        if (col_ == 1 && Actions().empty()) col_ = 0;
        action_ = std::clamp(action_, 0, std::max(0, (int)Actions().size() - 1));
    }
    const std::vector<Line>& Lines() const { return lines_; }
    const std::vector<okayfriends::Person>& People() const { return people_; }
    int LineIndex() const { return line_; }
    int Column() const { return col_; }        ///< 0 the list, 1 the focused person's buttons
    int ActionIndex() const { return action_; }
    const okayfriends::Person* Focused() const {
        return line_ >= 0 && line_ < (int)lines_.size() && lines_[(std::size_t)line_].kind == Line::Person ? &lines_[(std::size_t)line_].p : nullptr;
    }
    std::string FocusedId() const { const okayfriends::Person* p = Focused(); return p ? p->id : std::string(); }
    const FriendProfile* ProfileOf(const std::string& id) const { auto it = profiles_.find(id); return it == profiles_.end() ? nullptr : &it->second; }
    /// The focused person's buttons: the launcher's friend menu, the parts OkayConsole does.
    std::vector<okayfriends::MenuItem> Actions() const {
        std::vector<okayfriends::MenuItem> out;
        if (const okayfriends::Person* p = Focused())
            for (const okayfriends::MenuItem& it : okayfriends::FriendMenu(*p, okayfriends::Me())) if (ConsoleDoes(it.act)) out.push_back(it);
        return out;
    }
    // The mouse: focus a line or a button, then Activate().
    void FocusLine(int i) { if (i >= 0 && i < (int)lines_.size() && lines_[(std::size_t)i].kind != Line::Heading) { line_ = i; col_ = 0; } }
    void FocusAction(int i) { if (i >= 0 && i < (int)Actions().size()) { col_ = 1; action_ = i; } }
    PageResult Activate() { Input in; in.accept = true; return Step(in); }

    PageResult Step(const Input& in) {
        if (col_ == 1) {
            const std::vector<okayfriends::MenuItem> acts = Actions();
            if (in.back || in.left || acts.empty()) { col_ = 0; return PageResult(PageCmd::Moved); }
            if (in.up || in.down) {
                const int to = std::clamp(action_ + (in.down ? 1 : -1), 0, (int)acts.size() - 1);
                if (to == action_) return {};
                action_ = to; return PageResult(PageCmd::Moved);
            }
            if (in.accept) {
                const okayfriends::MenuItem& it = acts[(std::size_t)std::clamp(action_, 0, (int)acts.size() - 1)];
                if (!it.enabled) return {};
                PageResult r(PageCmd::FriendAction); r.act = (int)it.act; r.key = FocusedId(); return r;
            }
            return {};
        }
        if (in.back) return PageResult(PageCmd::LeaveBack);
        if (in.up || in.down) {
            const int to = NextFocusable(line_, in.down ? 1 : -1);
            if (to == line_) return in.up ? PageResult(PageCmd::LeaveUp) : PageResult();
            line_ = to; action_ = 0; return PageResult(PageCmd::Moved);
        }
        if (in.accept || in.right) {
            if (line_ < (int)lines_.size() && lines_[(std::size_t)line_].kind == Line::Add) return in.accept ? PageResult(PageCmd::AddFriend) : PageResult();
            if (Focused() && !Actions().empty()) { col_ = 1; action_ = 0; return PageResult(PageCmd::Moved); }
        }
        return {};
    }

private:
    int NextFocusable(int from, int d) const {
        for (int i = from + d; i >= 0 && i < (int)lines_.size(); i += d) if (lines_[(std::size_t)i].kind != Line::Heading) return i;
        return from;
    }
    std::vector<okayfriends::Person> people_;
    std::map<std::string, FriendProfile> profiles_;
    std::vector<Line> lines_ = std::vector<Line>(1, AddLine());   // "Add a friend" until the list comes
    static Line AddLine() { Line l; l.kind = Line::Add; return l; }
    int line_ = 0, col_ = 0, action_ = 0;
};

// ---- Messages ----------------------------------------------------------------------------------------------------------

/// One conversation in the list.
struct Conversation {
    std::string key;     ///< "d:<friend uid>" or "g:<group id>"
    std::string title;   ///< the friend's name, or the group's title
    std::string preview; ///< the last message, one line ("You: ..." for your own)
    std::int64_t when = 0;       ///< the last message's time (unix seconds)
    std::int64_t lastId = 0;     ///< the last message's id (marked read when opened)
    int unread = 0;      ///< messages not read yet
    bool group = false, online = false;
    int members = 0;     ///< a group's member count
};
/// One message of the open conversation.
struct ChatLine { std::int64_t id = 0; bool mine = false; std::string sender, body; std::int64_t when = 0; };

class MessagesPage {
public:
    void SetConversations(std::vector<Conversation> convs) {
        const std::string keep = FocusedKey();
        convs_ = std::move(convs);
        for (std::size_t i = 0; i < convs_.size(); ++i) if (convs_[i].key == keep) conv_ = (int)i;
        conv_ = convs_.empty() ? 0 : std::clamp(conv_, 0, (int)convs_.size() - 1);
        if (convs_.empty()) col_ = 0;
    }
    /// The open conversation's messages (oldest first). A new message scrolls back to the bottom.
    void SetThread(const std::string& key, std::vector<ChatLine> lines) {
        const bool grew = key == openKey_ && !lines.empty() && (thread_.empty() || lines.back().id != thread_.back().id);
        if (key != openKey_ || grew) scroll_ = 0;
        openKey_ = key; thread_ = std::move(lines);
        scroll_ = std::clamp(scroll_, 0, std::max(0, (int)thread_.size() - 1));
    }
    const std::vector<Conversation>& Conversations() const { return convs_; }
    const std::vector<ChatLine>& Thread() const { return thread_; }
    const std::string& OpenKey() const { return openKey_; }
    int ConversationIndex() const { return conv_; }
    int Column() const { return col_; }    ///< 0 the conversations, 1 the open one ("Write a message")
    int Scroll() const { return scroll_; } ///< messages scrolled up from the newest (0 = at the bottom)
    std::string FocusedKey() const { return conv_ >= 0 && conv_ < (int)convs_.size() ? convs_[(std::size_t)conv_].key : std::string(); }
    const Conversation* Open() const { for (const Conversation& c : convs_) if (c.key == openKey_) return &c; return nullptr; }
    /// Open a conversation from elsewhere (a friend's "Send message"): it is focused, and the right side has the focus.
    PageResult OpenFor(const std::string& key) {
        for (std::size_t i = 0; i < convs_.size(); ++i) if (convs_[i].key == key) conv_ = (int)i;
        col_ = 1; scroll_ = 0;
        if (key != openKey_) { openKey_ = key; thread_.clear(); }
        PageResult r(PageCmd::OpenConversation); r.key = key; return r;
    }
    void FocusConversation(int i) { if (i >= 0 && i < (int)convs_.size()) { conv_ = i; col_ = 0; } }
    void FocusCompose() { if (!openKey_.empty()) col_ = 1; }
    PageResult Activate() { Input in; in.accept = true; return Step(in); }

    PageResult Step(const Input& in) {
        if (col_ == 1) {
            if (in.back || in.left) { col_ = 0; return PageResult(PageCmd::Moved); }
            if (in.up || in.down) {   // scroll: up = older
                const int to = std::clamp(scroll_ + (in.up ? 1 : -1), 0, std::max(0, (int)thread_.size() - 1));
                if (to == scroll_) return {};
                scroll_ = to; return PageResult(PageCmd::Moved);
            }
            if (in.accept && !openKey_.empty()) { PageResult r(PageCmd::Compose); r.key = openKey_; return r; }
            return {};
        }
        if (in.back) return PageResult(PageCmd::LeaveBack);
        if (in.up || in.down) {
            const int to = conv_ + (in.down ? 1 : -1);
            if (to < 0) return PageResult(PageCmd::LeaveUp);
            if (to >= (int)convs_.size()) return {};
            conv_ = to; return PageResult(PageCmd::Moved);
        }
        if ((in.accept || in.right) && conv_ < (int)convs_.size()) {
            if (!in.accept && openKey_.empty()) return {};
            return OpenFor(convs_[(std::size_t)conv_].key);
        }
        return {};
    }

private:
    std::vector<Conversation> convs_;
    std::vector<ChatLine> thread_;
    std::string openKey_;
    int conv_ = 0, col_ = 0, scroll_ = 0;
};
/// All the conversations' unread messages (the top bar's pill counts these with the notifications).
inline int TotalUnread(const std::vector<Conversation>& convs) { int n = 0; for (const Conversation& c : convs) n += std::max(0, c.unread); return n; }

// ---- Store and the install queue ---------------------------------------------------------------------------------------

/// What the big button of a store item says (and whether it can be pressed).
enum class ItemState : int { Get, Queued, Downloading, Paused, Failed, Installed, Update, NoFile };
inline const char* ItemStateLabel(ItemState s) {
    switch (s) {
        case ItemState::Get: return "Get";
        case ItemState::Queued: return "Queued";
        case ItemState::Downloading: return "Installing";
        case ItemState::Paused: return "Paused";
        case ItemState::Failed: return "Try again";
        case ItemState::Installed: return "Installed";
        case ItemState::Update: return "Update";
        case ItemState::NoFile: return "No download";
    }
    return "";
}
inline bool ItemStatePressable(ItemState s) { return s == ItemState::Get || s == ItemState::Failed || s == ItemState::Update; }

/// One Marketplace item in the Store (okay::WorkshopItem's fields the page shows, and its state here).
struct StoreItem {
    std::int64_t id = 0;
    std::string title, author, kind, description;
    std::int64_t downloads = 0;
    bool featured = false;
    ItemState state = ItemState::Get;
    float progress = -1.0f;   ///< 0..1 while downloading
};
/// One row of the install queue (shared/DownloadQueue.hpp's View, in words).
struct QueueRow {
    int id = 0;
    std::string title;
    int status = 0;           ///< okaydl::Status
    float progress = 0.0f;
    std::string detail;       ///< "12.4 MB of 35.0 MB · About 3 min left"
};
/// The queue's buttons on a row.
enum class QueueAct : int { Pause, Resume, Cancel, Retry, Remove, MoveToFront };
inline const char* QueueActLabel(QueueAct a) {
    switch (a) {
        case QueueAct::Pause: return "Pause";
        case QueueAct::Resume: return "Resume";
        case QueueAct::Cancel: return "Cancel";
        case QueueAct::Retry: return "Try again";
        case QueueAct::Remove: return "Clear";
        case QueueAct::MoveToFront: return "Next up";
    }
    return "";
}
/// The buttons a row has for its status (okaydl::Status: 0 queued, 1 downloading, 2 done, 3 failed, 4 canceled, 5 paused).
/// Only a running download can be paused; a waiting one can go first in line ("Next up").
inline std::vector<QueueAct> QueueActsFor(int status) {
    switch (status) {
        case 0: return {QueueAct::MoveToFront, QueueAct::Cancel};
        case 1: return {QueueAct::Pause, QueueAct::Cancel};
        case 5: return {QueueAct::Resume, QueueAct::Cancel};
        case 3: case 4: return {QueueAct::Retry, QueueAct::Remove};
        default: return {QueueAct::Remove};
    }
}
inline const char* QueueStatusText(int status) {
    switch (status) {
        case 0: return "Queued";
        case 1: return "Downloading";
        case 2: return "Installed";
        case 3: return "Failed";
        case 4: return "Canceled";
        case 5: return "Paused";
        default: return "";
    }
}

class StorePage {
public:
    enum View { Browse = 0, Downloads = 1 };
    void SetItems(std::vector<StoreItem> items) {
        const std::int64_t keep = item_ >= 0 && item_ < (int)items_.size() ? items_[(std::size_t)item_].id : 0;
        items_ = std::move(items);
        for (std::size_t i = 0; i < items_.size(); ++i) if (items_[i].id == keep) item_ = (int)i;
        item_ = items_.empty() ? 0 : std::clamp(item_, 0, (int)items_.size() - 1);
        if (items_.empty()) details_ = false;
    }
    void SetQueue(std::vector<QueueRow> rows) {
        const int keep = row_ >= 0 && row_ < (int)queue_.size() ? queue_[(std::size_t)row_].id : 0;
        queue_ = std::move(rows);
        for (std::size_t i = 0; i < queue_.size(); ++i) if (queue_[i].id == keep) row_ = (int)i;
        row_ = queue_.empty() ? 0 : std::clamp(row_, 0, (int)queue_.size() - 1);
        button_ = std::clamp(button_, 0, std::max(0, (int)Buttons().size() - 1));
    }
    /// The grid's columns (the layout's, so up / down move a whole row).
    void SetColumns(int n) { cols_ = std::max(1, n); }
    const std::vector<StoreItem>& Items() const { return items_; }
    const std::vector<QueueRow>& Queue() const { return queue_; }
    View CurrentView() const { return view_; }
    bool OnSwitch() const { return onSwitch_; }   ///< the focus is on the Browse / Downloads switch
    bool Details() const { return details_; }     ///< an item's page is open
    int ItemIndex() const { return item_; }
    int RowIndex() const { return row_; }
    int ButtonIndex() const { return button_; }
    int Columns() const { return cols_; }
    std::vector<QueueAct> Buttons() const { return row_ >= 0 && row_ < (int)queue_.size() ? QueueActsFor(queue_[(std::size_t)row_].status) : std::vector<QueueAct>(); }
    const StoreItem* FocusedItem() const { return item_ >= 0 && item_ < (int)items_.size() ? &items_[(std::size_t)item_] : nullptr; }
    void ShowView(View v) { view_ = v; details_ = false; onSwitch_ = false; }
    void FocusSwitch(View v) { view_ = v; details_ = false; onSwitch_ = true; }
    void FocusItem(int i) { if (i >= 0 && i < (int)items_.size()) { item_ = i; onSwitch_ = false; } }
    void FocusRow(int i, int button = 0) { if (i >= 0 && i < (int)queue_.size()) { row_ = i; onSwitch_ = false; button_ = std::clamp(button, 0, std::max(0, (int)Buttons().size() - 1)); } }
    PageResult Activate() { Input in; in.accept = true; return Step(in); }

    PageResult Step(const Input& in) {
        if (in.sort) { view_ = view_ == Browse ? Downloads : Browse; details_ = false; return PageResult(PageCmd::SwitchView); }   // X
        if (details_) {
            if (in.back) { details_ = false; return PageResult(PageCmd::Moved); }
            if (in.accept && FocusedItem() && ItemStatePressable(FocusedItem()->state)) { PageResult r(PageCmd::Get); r.index = item_; return r; }
            return {};
        }
        if (onSwitch_) {
            if (in.left || in.right) { const View to = in.right ? Downloads : Browse; if (to == view_) return {}; view_ = to; return PageResult(PageCmd::SwitchView); }
            if (in.up) return PageResult(PageCmd::LeaveUp);
            if (in.back) return PageResult(PageCmd::LeaveBack);
            if (in.down || in.accept) { if (Count() == 0) return {}; onSwitch_ = false; return PageResult(PageCmd::Moved); }
            return {};
        }
        if (in.back) { onSwitch_ = true; return PageResult(PageCmd::Moved); }
        return view_ == Browse ? StepBrowse(in) : StepQueue(in);
    }

private:
    int Count() const { return view_ == Browse ? (int)items_.size() : (int)queue_.size(); }
    PageResult StepBrowse(const Input& in) {
        const int n = (int)items_.size();
        if (n == 0) { if (in.up) { onSwitch_ = true; return PageResult(PageCmd::Moved); } return {}; }
        if (in.left || in.right) {
            const int col = item_ % cols_, to = item_ + (in.right ? 1 : -1);
            if ((in.left && col == 0) || (in.right && (col == cols_ - 1 || to >= n))) return {};
            item_ = to; return PageResult(PageCmd::Moved);
        }
        if (in.up) {
            if (item_ - cols_ < 0) { onSwitch_ = true; return PageResult(PageCmd::Moved); }
            item_ -= cols_; return PageResult(PageCmd::Moved);
        }
        if (in.down) {
            if (item_ + cols_ >= n) {   // the last row may be short: go to its last item
                if (item_ / cols_ == (n - 1) / cols_) return {};
                item_ = n - 1; return PageResult(PageCmd::Moved);
            }
            item_ += cols_; return PageResult(PageCmd::Moved);
        }
        if (in.accept) { details_ = true; PageResult r(PageCmd::OpenItem); r.index = item_; return r; }
        return {};
    }
    PageResult StepQueue(const Input& in) {
        const int n = (int)queue_.size();
        if (n == 0) { if (in.up) { onSwitch_ = true; return PageResult(PageCmd::Moved); } return {}; }
        if (in.up || in.down) {
            const int to = row_ + (in.down ? 1 : -1);
            if (to < 0) { onSwitch_ = true; return PageResult(PageCmd::Moved); }
            if (to >= n) return {};
            row_ = to; button_ = 0; return PageResult(PageCmd::Moved);
        }
        const std::vector<QueueAct> b = Buttons();
        if (in.left || in.right) {
            const int to = std::clamp(button_ + (in.right ? 1 : -1), 0, std::max(0, (int)b.size() - 1));
            if (to == button_) return {};
            button_ = to; return PageResult(PageCmd::Moved);
        }
        if (in.accept && !b.empty()) {
            PageResult r(PageCmd::QueueAction); r.act = (int)b[(std::size_t)std::clamp(button_, 0, (int)b.size() - 1)]; r.id = queue_[(std::size_t)row_].id; return r;
        }
        return {};
    }
    std::vector<StoreItem> items_;
    std::vector<QueueRow> queue_;
    View view_ = Browse;
    bool onSwitch_ = false, details_ = false;
    int item_ = 0, row_ = 0, button_ = 0, cols_ = 4;
};

// ---- Where things go ---------------------------------------------------------------------------------------------------

/// The page's area: under the top bar, above the hints.
inline L::Rect PageArea(const Layout& lo) {
    const float u = lo.s.u, M = lo.s.margin;
    return {M, lo.tilesRow.y, lo.screen.w - 2 * M, lo.hints.y - std::round(24 * u) - lo.tilesRow.y};
}
/// Two columns: a list on the left (36%, at most 640 units) and the rest on the right.
struct TwoColumns { L::Rect list, detail; float rowH = 0; };
inline TwoColumns ComputeTwoColumns(const Layout& lo) {
    TwoColumns t;
    const L::Rect a = PageArea(lo);
    const float u = lo.s.u, gap = std::round(40 * u);
    const float lw = std::min(std::round(640 * u), std::round(a.w * 0.38f));
    t.list = {a.x, a.y, lw, a.h};
    t.detail = {a.x + lw + gap, a.y, a.w - lw - gap, a.h};
    t.rowH = std::round(std::max(lo.s.bodyPx * 1.25f + lo.s.smallPx * 1.25f + 28 * u, 96 * u));
    return t;
}
/// The first line that has to be at the top of a list of `n` lines of `rowH` in `h` so `focus` shows (it stays where it was
/// when the focus already shows).
inline int ListTop(int n, int focus, int top, float rowH, float h) {
    const int fit = std::max(1, (int)std::floor(h / std::max(1.0f, rowH)));
    if (focus < top) top = focus;
    if (focus >= top + fit) top = focus - fit + 1;
    return std::clamp(top, 0, std::max(0, n - fit));
}
/// The Store's grid: as many columns of cards as fit (at least 2), the switch above it.
struct StoreGrid { L::Rect switchRow, browse, downloads, area; int cols = 1; float cardW = 0, cardH = 0, gap = 0; };
inline StoreGrid ComputeStoreGrid(const Layout& lo) {
    StoreGrid g;
    const L::Rect a = PageArea(lo);
    const float u = lo.s.u;
    const float swH = std::round(lo.s.bodyPx * 2.0f), swW = std::round(260 * u);
    g.switchRow = {a.x, a.y, a.w, swH};
    g.browse = {a.x, a.y, swW, swH};
    g.downloads = {a.x + swW + std::round(16 * u), a.y, swW + std::round(60 * u), swH};
    g.area = {a.x, a.y + swH + std::round(28 * u), a.w, a.h - swH - std::round(28 * u)};
    g.gap = std::round(28 * u);
    const float want = std::round(380 * u);
    g.cols = std::max(2, (int)std::floor((g.area.w + g.gap) / (want + g.gap)));
    g.cardW = std::floor((g.area.w - g.gap * (float)(g.cols - 1)) / (float)g.cols);
    g.cardH = std::round(g.cardW * 0.62f);
    return g;
}

}  // namespace okay::console
