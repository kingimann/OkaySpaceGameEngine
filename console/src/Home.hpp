#pragma once
// OkayConsole's home screen (console/, its own program: the fullscreen, controller-first home for a TV; owner 2026-11-30). This file
// is the model, with no UI: the sections and their rows, where the focus is, what each button does, the Settings page's categories
// and rows, and where every piece goes on a screen of any size. tests/test_okayconsole_home.cpp checks it headless. The drawing is
// HomeDraw.cpp; console/main.cpp fills the rows from the shared game library (shared/GameLibrary.hpp, the launcher's own code)
// and runs the commands this model returns. (It began as the launcher's in-window "console mode" the same day.)
//
// The screen, top to bottom: a top bar (section tabs on the left; the signed-in name, picture and clock on the right), a row of
// game tiles (the focused one bigger, with a ring), the focused game's title, a line about it and a big Play button with an
// options button beside it, a row of smaller cards, and a strip of button hints. Behind it all, the focused game's art fills the
// screen, darkened. Settings is its own page: categories on the left, big rows with their values on the right. Our own design and
// wording, written from plain box-layout arithmetic; no artwork, names or measurements taken from any console's interface.
//
// The pad: D-pad / left stick move the focus (rows clamp at their ends, the tabs and menus wrap), A selects, B goes back, LB / RB
// switch sections, Start (or Guide) opens the menu (Back to Home, Settings, Return to desktop), Y opens the focused game's options,
// X changes the Library's order and View its filter. The keyboard: arrows, Enter, Backspace, Tab / Shift+Tab, Escape (closes what
// is open, else opens the menu).
#include "PageLayout.hpp"   // Rect, Overlaps, Inside (pure maths, no ImGui)

#include <algorithm>
#include <cmath>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace okay::console {
namespace L = okay::launcherlayout;

// ---- What is on the screen -------------------------------------------------------------------------------------------

enum class Section : int { Home, Library, Store, Friends, Messages, Settings, Count };
/// Store, Friends and Messages are pages of their own (console/src/Pages.hpp): the presses go to them (Cmd::Page).
inline bool SectionIsPage(Section s) { return s == Section::Store || s == Section::Friends || s == Section::Messages; }
inline const char* SectionName(Section s) {
    switch (s) {
        case Section::Home: return "Home";
        case Section::Library: return "Library";
        case Section::Store: return "Store";
        case Section::Friends: return "Friends";
        case Section::Messages: return "Messages";
        case Section::Settings: return "Settings";
        default: return "";
    }
}

/// What the big button of a tile does (and says).
enum class TileAction : int { Play, PlayWeb, Install, Update, Running, Working, Open, Toggle, None };
/// The big button's words; a Toggle says what pressing it does ("Turn on" / "Turn off").
inline const char* ActionLabel(TileAction a, bool on = false) {
    switch (a) {
        case TileAction::Play: return "Play";
        case TileAction::PlayWeb: return "Play in browser";
        case TileAction::Install: return "Install";
        case TileAction::Update: return "Update";
        case TileAction::Running: return "Running";
        case TileAction::Working: return "Installing";
        case TileAction::Open: return "Open";
        case TileAction::Toggle: return on ? "Turn off" : "Turn on";
        default: return "";
    }
}
/// Can the big button be pressed (Running and Working are shown greyed; None has no button)?
inline bool ActionPressable(TileAction a) { return a != TileAction::Running && a != TileAction::Working && a != TileAction::None; }

/// One tile of the big row: a game, a friend or a setting. `key` stays the same while the list changes (the focus follows it).
struct Tile {
    std::string key, title;
    std::string line;    ///< under the title, in the accent colour: "Played 2 days ago · 3 h", "Online · Playing X"
    std::string about;   ///< one more line: the game's news or notes, a setting's explanation
    TileAction action = TileAction::Play;
    float progress = -1.0f;   ///< 0..1 while installing or updating (a bar under the button); -1 = none
    bool on = false;          ///< a Toggle's state
};
/// One small card of the lower row. kind: 0 news, 1 friend.
struct Card { std::string key, title, line; int kind = 0; bool online = false; };
/// One entry of a tile's options list (Y). `id` is the host's own number for it.
struct Option { std::string label; int id = 0; bool enabled = true; };

enum class Row : int { Tabs, Tiles, Actions, Cards };
enum class Overlay : int { None, Menu, Options };
enum class MenuItem : int { Resume, Settings, Power, Desktop, Exit, Count };
inline MenuItem MenuItemAt(int i) { return (i >= 0 && i < (int)MenuItem::Count) ? (MenuItem)i : MenuItem::Resume; }
inline const char* MenuLabel(MenuItem m) {
    switch (m) {
        case MenuItem::Resume: return "Back to Home";
        case MenuItem::Settings: return "Settings";
        case MenuItem::Power: return "Power";
        case MenuItem::Desktop: return "Return to desktop";   // OkayConsole keeps running in the background
        case MenuItem::Exit: return "Exit OkayConsole";       // it ends; the launcher comes back
        default: return "";
    }
}

/// This frame's presses (edges and repeats, from OkayUI::GamepadNavRepeat and the keyboard).
struct Input {
    bool up = false, down = false, left = false, right = false;
    bool accept = false, back = false, prevTab = false, nextTab = false;
    bool menu = false, options = false, escape = false;
    bool sort = false, filter = false;   ///< X and View: the Library's order and filter
    bool Any() const { return up || down || left || right || accept || back || prevTab || nextTab || menu || options || escape || sort || filter; }
};

/// What the host should do after a press. Moved / Section only say the picture changed.
/// Page: the focus is in a page section (Store, Friends, Messages) and `input` is for that page (console/src/Pages.hpp).
/// Leave: Return to desktop (OkayConsole keeps running). Exit: the top bar's Exit button or the menu's Exit OkayConsole (it ends).
enum class Cmd : int { None, Moved, Section, Primary, OpenOptions, Option, Card, Leave, Sort, Filter, Setting, Power, Page, Exit };
struct Command {
    Cmd cmd = Cmd::None; int tile = -1, option = -1, card = -1;
    std::string setting;   ///< Cmd::Setting: the row's key
    Input input;           ///< Cmd::Page: the presses for the page
    Command() = default;
    explicit Command(Cmd c, int t = -1, int o = -1, int k = -1) : cmd(c), tile(t), option(o), card(k) {}
};

/// One row of the Settings page: its words, its value on the right ("125%", "On"), and whether A changes it.
struct SettingRow { std::string key, label, value; bool enabled = true; };
struct SettingCategory { std::string name; std::vector<SettingRow> rows; };

/// The launcher window's place and size before console mode made it fullscreen.
struct WindowRect { int x = 0, y = 0, w = 0, h = 0; bool Valid() const { return w > 0 && h > 0; } };

// ---- The model --------------------------------------------------------------------------------------------------------

class Model {
public:
    bool Active() const { return active_; }
    /// Console mode starts: remember where the window was (a second Enter keeps the first place), start at Home, first tile.
    void Enter(const WindowRect& now) {
        if (!active_) saved_ = now;
        active_ = true;
        section_ = Section::Home;
        for (int& t : tile_) t = 0;
        for (std::string& k : tileKey_) k.clear();
        row_ = Row::Tiles; action_ = 0; card_ = 0; overlay_ = Overlay::None; overlayIndex_ = 0; options_.clear(); optionsTile_ = -1;
        autoRow_ = false;   // (no FixRow: the tiles come with the first SetContent)
    }
    /// Console mode ends: the place to give the window back (invalid when it was not on).
    WindowRect Leave() {
        if (!active_) return WindowRect();
        active_ = false; overlay_ = Overlay::None;
        WindowRect r = saved_; saved_ = WindowRect();
        return r;
    }
    const WindowRect& Saved() const { return saved_; }

    /// A section's tiles and cards for this frame. The focus stays on the same tile (by key) when the list changes.
    void SetContent(Section s, std::vector<Tile> tiles, std::vector<Card> cards) {
        const int si = (int)s;
        if (si < 0 || si >= kSections) return;
        tiles_[si] = std::move(tiles); cards_[si] = std::move(cards);
        int& t = tile_[si];
        if (!tileKey_[si].empty()) {
            for (std::size_t i = 0; i < tiles_[si].size(); ++i) if (tiles_[si][i].key == tileKey_[si]) { t = (int)i; break; }
        }
        t = tiles_[si].empty() ? 0 : std::clamp(t, 0, (int)tiles_[si].size() - 1);
        tileKey_[si] = tiles_[si].empty() ? std::string() : tiles_[si][(std::size_t)t].key;
        if (s == section_) {
            if (autoRow_ && HasTiles()) { row_ = Row::Tiles; autoRow_ = false; }   // the games arrived after the focus had to wait on the tabs
            FixRow();
        }
    }
    /// The Settings page's categories and rows. The focus stays on the same category and row by position.
    void SetSettings(std::vector<SettingCategory> cats) {
        settings_ = std::move(cats);
        setCat_ = settings_.empty() ? 0 : std::clamp(setCat_, 0, (int)settings_.size() - 1);
        const int n = settings_.empty() ? 0 : (int)settings_[(std::size_t)setCat_].rows.size();
        setRow_ = n ? std::clamp(setRow_, 0, n - 1) : 0;
        if (setCol_ == 1 && n == 0) setCol_ = 0;
    }
    const std::vector<SettingCategory>& Settings() const { return settings_; }
    int SettingsColumn() const { return setCol_; }   ///< 0 the categories, 1 the rows
    int SettingsCategory() const { return setCat_; }
    int SettingsRow() const { return setRow_; }
    void FocusSettingsCategory(int i) { if (i >= 0 && i < (int)settings_.size()) { section_ = Section::Settings; row_ = Row::Tiles; setCat_ = i; setCol_ = 0; setRow_ = 0; } }
    void FocusSettingsRow(int i) {
        if (settings_.empty() || i < 0 || i >= (int)settings_[(std::size_t)setCat_].rows.size()) return;
        section_ = Section::Settings; row_ = Row::Tiles; setCol_ = 1; setRow_ = i;
    }
    const std::vector<Tile>& Tiles(Section s) const { return tiles_[(int)s]; }
    const std::vector<Card>& Cards(Section s) const { return cards_[(int)s]; }

    Section CurrentSection() const { return section_; }
    Row CurrentRow() const { return row_; }
    int TileIndex() const { return tile_[(int)section_]; }
    int ActionIndex() const { return action_; }
    int CardIndex() const { return card_; }
    Overlay CurrentOverlay() const { return overlay_; }
    int OverlayIndex() const { return overlayIndex_; }
    const std::vector<Option>& Options() const { return options_; }
    int OptionsTile() const { return optionsTile_; }
    const Tile* FocusedTile() const {
        const auto& v = tiles_[(int)section_];
        const int t = tile_[(int)section_];
        return (t >= 0 && t < (int)v.size()) ? &v[(std::size_t)t] : nullptr;
    }

    /// The host's answer to Cmd::OpenOptions: the list for that tile. An empty list opens nothing.
    /// `title` / `note`: the sheet's own heading and a line under it (the Power list, a confirmation); "" = the tile's title.
    /// `focus`: the entry that has the focus first (a confirmation of Restart / Shut down / Sign out opens on Cancel, so a
    /// double press cannot do it).
    void ShowOptions(int tile, std::vector<Option> opts, std::string title = {}, std::string note = {}, int focus = 0) {
        if (opts.empty()) return;
        const int n = (int)opts.size();
        options_ = std::move(opts); optionsTile_ = tile; overlay_ = Overlay::Options; overlayIndex_ = std::clamp(focus, 0, n - 1);
        sheetTitle_ = std::move(title); sheetNote_ = std::move(note);
    }
    const std::string& SheetTitle() const { return sheetTitle_; }
    const std::string& SheetNote() const { return sheetNote_; }
    void OpenMenu() { overlay_ = Overlay::Menu; overlayIndex_ = 0; }
    void CloseOverlay() { overlay_ = Overlay::None; options_.clear(); optionsTile_ = -1; }

    // The mouse focuses directly (hover), then Activate() does what A would.
    void FocusSection(Section s) {
        if ((int)s < 0 || (int)s >= kSections) return;
        section_ = s; exitFocus_ = false; FixRow();
    }
    void FocusTab() { row_ = Row::Tabs; autoRow_ = false; exitFocus_ = false; }
    /// The top bar's Exit button (always there, right of the clock): on the tabs row after the last tab (left / right wrap
    /// through it); the mouse focuses it too. A on it is Cmd::Exit.
    void FocusExit() { row_ = Row::Tabs; autoRow_ = false; exitFocus_ = true; }
    bool ExitFocused() const { return row_ == Row::Tabs && exitFocus_ && overlay_ == Overlay::None; }
    /// A page's body has the focus (it came down from the tabs, or the host opened it).
    void FocusPage(Section s) { if (SectionIsPage(s)) { section_ = s; row_ = Row::Tiles; autoRow_ = false; } }
    /// B on a page's first column: back to Home.
    void GoHome() { section_ = Section::Home; row_ = Row::Tiles; FixRow(); }
    void FocusTile(int i) {
        const auto& v = tiles_[(int)section_];
        if (i < 0 || i >= (int)v.size()) return;
        SetTile(i); row_ = Row::Tiles; autoRow_ = false;
    }
    void FocusAction(int i) {
        const Tile* t = FocusedTile();
        if (!t || t->action == TileAction::None) return;   // a tile with no buttons
        row_ = Row::Actions; action_ = std::clamp(i, 0, 1); autoRow_ = false;
    }
    void FocusCard(int i) { const auto& c = cards_[(int)section_]; if (i >= 0 && i < (int)c.size()) { row_ = Row::Cards; card_ = i; autoRow_ = false; } }
    void FocusOverlayItem(int i) { if (i >= 0 && i < OverlayCount()) overlayIndex_ = i; }

    /// One frame of presses.
    Command Step(const Input& in) {
        if (!in.Any()) return {};
        if (overlay_ != Overlay::None) return StepOverlay(in);
        if (in.escape) { OpenMenu(); return Command{Cmd::Moved}; }   // Escape opens the menu (Return to desktop is in it)
        if (in.menu) { OpenMenu(); return Command{Cmd::Moved}; }
        if (in.prevTab || in.nextTab) { StepSection(in.nextTab ? 1 : -1); return Command{Cmd::Section}; }
        if (SectionIsPage(section_) && row_ != Row::Tabs) { Command c{Cmd::Page}; c.input = in; return c; }
        if (in.options) {
            if (FocusedTile() && (row_ == Row::Tiles || row_ == Row::Actions)) return Command{Cmd::OpenOptions, TileIndex()};
            return {};
        }
        if (section_ == Section::Library && row_ != Row::Tabs && (in.sort || in.filter)) return Command{in.sort ? Cmd::Sort : Cmd::Filter};
        if (section_ == Section::Settings && row_ != Row::Tabs) return StepSettings(in);
        if (in.accept) return Activate();
        if (in.back) return Back();
        const int dx = in.left ? -1 : in.right ? 1 : 0, dy = in.up ? -1 : in.down ? 1 : 0;
        if (dy) return MoveRow(dy);
        if (dx) return MoveInRow(dx);
        return {};
    }
    /// What A does on the current focus (also a mouse click after Focus*).
    Command Activate() {
        if (overlay_ != Overlay::None) return StepOverlay(Accept());
        if (section_ == Section::Settings && row_ != Row::Tabs) return StepSettings(Accept());
        const Tile* t = FocusedTile();
        switch (row_) {
            case Row::Tabs:
                if (exitFocus_) return Command{Cmd::Exit};
                if (t || SectionIsPage(section_) || (section_ == Section::Settings && !settings_.empty())) { row_ = Row::Tiles; return Command{Cmd::Moved}; }
                return {};
            case Row::Tiles: return t && ActionPressable(t->action) ? Command{Cmd::Primary, TileIndex()} : Command{};
            case Row::Actions:
                if (!t) return {};
                if (action_ == 1) return Command{Cmd::OpenOptions, TileIndex()};
                return ActionPressable(t->action) ? Command{Cmd::Primary, TileIndex()} : Command{};
            case Row::Cards: return card_ < (int)cards_[(int)section_].size() ? Command{Cmd::Card, -1, -1, card_} : Command{};
        }
        return {};
    }

private:
    static constexpr int kSections = (int)Section::Count;
    static Input Accept() { Input i; i.accept = true; return i; }
    int OverlayCount() const { return overlay_ == Overlay::Menu ? (int)MenuItem::Count : (int)options_.size(); }
    bool HasTiles() const { return SectionIsPage(section_) || (section_ == Section::Settings ? !settings_.empty() : !tiles_[(int)section_].empty()); }
    bool HasCards() const { return !cards_[(int)section_].empty(); }
    bool HasActions() const { return FocusedTile() && FocusedTile()->action != TileAction::None; }   // a tile with no buttons (a friend) has no button row
    void SetTile(int i) {
        tile_[(int)section_] = i;
        const auto& v = tiles_[(int)section_];
        tileKey_[(int)section_] = (i >= 0 && i < (int)v.size()) ? v[(std::size_t)i].key : std::string();
    }
    // The focused row must exist in this section: else the nearest one that does.
    void FixRow() {
        if (row_ == Row::Cards && !HasCards()) row_ = Row::Tiles;
        if (row_ == Row::Actions && !HasActions()) row_ = Row::Tiles;
        if (row_ == Row::Tiles && !HasTiles()) { row_ = HasCards() ? Row::Cards : Row::Tabs; autoRow_ = true; }
        if (row_ == Row::Cards) card_ = std::clamp(card_, 0, std::max(0, (int)cards_[(int)section_].size() - 1));
    }
    void StepSection(int d) {
        section_ = (Section)(((int)section_ + d + kSections) % kSections);
        exitFocus_ = false;
        if (row_ != Row::Tabs || autoRow_) row_ = Row::Tiles;
        autoRow_ = false;
        action_ = 0;
        FixRow();
    }
    Command MoveRow(int dy) {
        const Tile* t = FocusedTile();
        const bool actions = t && t->action != TileAction::None;
        Row order[4]; int n = 0;   // the rows this section has, top to bottom
        order[n++] = Row::Tabs;
        if (HasTiles()) order[n++] = Row::Tiles;
        if (actions) order[n++] = Row::Actions;
        if (HasCards()) order[n++] = Row::Cards;
        int at = 0;
        for (int i = 0; i < n; ++i) if (order[i] == row_) at = i;
        const int to = std::clamp(at + dy, 0, n - 1);
        if (to == at) return {};
        row_ = order[to]; autoRow_ = false; exitFocus_ = false;
        if (row_ == Row::Actions) action_ = 0;
        return Command{Cmd::Moved};
    }
    Command MoveInRow(int dx) {
        switch (row_) {
            case Row::Tabs:
                if (exitFocus_) {   // from Exit: right wraps to the first tab, left goes back to the last
                    section_ = dx > 0 ? (Section)0 : (Section)(kSections - 1);
                    exitFocus_ = false; row_ = Row::Tabs; autoRow_ = false; action_ = 0; FixRow(); row_ = Row::Tabs;
                    return Command{Cmd::Section};
                }
                if ((dx > 0 && (int)section_ == kSections - 1) || (dx < 0 && (int)section_ == 0)) {   // past the end: the Exit button
                    exitFocus_ = true; return Command{Cmd::Moved};
                }
                StepSection(dx); row_ = Row::Tabs; autoRow_ = false; return Command{Cmd::Section};
            case Row::Tiles: {
                const int n = (int)tiles_[(int)section_].size(), to = std::clamp(TileIndex() + dx, 0, std::max(0, n - 1));
                if (to == TileIndex()) return {};
                SetTile(to); return Command{Cmd::Moved};
            }
            case Row::Actions: {
                const int to = std::clamp(action_ + dx, 0, 1);
                if (to == action_) return {};
                action_ = to; return Command{Cmd::Moved};
            }
            case Row::Cards: {
                const int n = (int)cards_[(int)section_].size(), to = std::clamp(card_ + dx, 0, std::max(0, n - 1));
                if (to == card_) return {};
                card_ = to; return Command{Cmd::Moved};
            }
        }
        return {};
    }
    // The Settings page: up / down in the column, right (or A) from a category into its rows, left (or B) back to the
    // categories, B from the categories back to Home; up from the top goes to the tabs. A on a row asks to change it.
    Command StepSettings(const Input& in) {
        const int nCat = (int)settings_.size();
        const int nRow = nCat ? (int)settings_[(std::size_t)setCat_].rows.size() : 0;
        if (in.up || in.down) {
            int& at = setCol_ == 0 ? setCat_ : setRow_;
            const int n = setCol_ == 0 ? nCat : nRow, to = at + (in.down ? 1 : -1);
            if (to < 0) { row_ = Row::Tabs; return Command{Cmd::Moved}; }
            if (to >= n) return {};
            at = to;
            if (setCol_ == 0) setRow_ = 0;
            return Command{Cmd::Moved};
        }
        if ((in.right || (in.accept && setCol_ == 0)) && setCol_ == 0) {
            if (nRow == 0) return {};
            setCol_ = 1; setRow_ = 0; return Command{Cmd::Moved};
        }
        if ((in.left || in.back) && setCol_ == 1) { setCol_ = 0; return Command{Cmd::Moved}; }
        if (in.back) { section_ = Section::Home; row_ = Row::Tiles; FixRow(); return Command{Cmd::Section}; }
        if (in.accept && setCol_ == 1 && setRow_ < nRow) {
            const SettingRow& r = settings_[(std::size_t)setCat_].rows[(std::size_t)setRow_];
            if (!r.enabled) return {};
            Command c{Cmd::Setting}; c.setting = r.key; return c;
        }
        return {};
    }
    // B: back to the tiles, then to the first tile, then to Home. Never out of console mode (that is the menu, or Escape).
    Command Back() {
        if (row_ != Row::Tiles && HasTiles()) { row_ = Row::Tiles; return Command{Cmd::Moved}; }
        if (row_ == Row::Tiles && TileIndex() > 0) { SetTile(0); return Command{Cmd::Moved}; }
        if (section_ != Section::Home) { section_ = Section::Home; row_ = Row::Tiles; FixRow(); return Command{Cmd::Section}; }
        return {};
    }
    Command StepOverlay(const Input& in) {
        const int n = OverlayCount();
        if (in.back || in.escape || (overlay_ == Overlay::Menu && in.menu) || (overlay_ == Overlay::Options && in.options)) {
            CloseOverlay(); return Command{Cmd::Moved};
        }
        if ((in.up || in.down) && n > 0) { overlayIndex_ = (overlayIndex_ + (in.down ? 1 : -1) + n) % n; return Command{Cmd::Moved}; }
        if (!in.accept || n == 0) return {};
        if (overlay_ == Overlay::Menu) {
            const MenuItem m = MenuItemAt(overlayIndex_);
            CloseOverlay();
            switch (m) {
                case MenuItem::Resume: return Command{Cmd::Moved};
                case MenuItem::Settings: section_ = Section::Settings; row_ = Row::Tiles; setCol_ = 0; FixRow(); return Command{Cmd::Section};
                case MenuItem::Power: return Command{Cmd::Power};   // the host shows the power list (console/system's PowerMenu)
                case MenuItem::Desktop: return Command{Cmd::Leave};
                case MenuItem::Exit: return Command{Cmd::Exit};
                default: return {};
            }
        }
        const Option o = options_[(std::size_t)overlayIndex_];
        if (!o.enabled) return {};
        const int tile = optionsTile_;
        CloseOverlay();
        return Command{Cmd::Option, tile, o.id};
    }

    bool active_ = false;
    WindowRect saved_;
    Section section_ = Section::Home;
    Row row_ = Row::Tiles;
    int tile_[kSections] = {0, 0, 0, 0, 0, 0};
    std::string tileKey_[kSections];
    int action_ = 0, card_ = 0;
    std::vector<Tile> tiles_[kSections];
    std::vector<Card> cards_[kSections];
    Overlay overlay_ = Overlay::None;
    int overlayIndex_ = 0;
    std::vector<Option> options_;
    int optionsTile_ = -1;
    bool autoRow_ = false;
    bool exitFocus_ = false;   ///< on the tabs row: the Exit button has the focus, not a tab
    std::string sheetTitle_, sheetNote_;
    std::vector<SettingCategory> settings_;
    int setCol_ = 0, setCat_ = 0, setRow_ = 0;   ///< the focus is on the tabs / cards only because the section had no tiles (it goes to them when they come)
};

// ---- Where things go --------------------------------------------------------------------------------------------------

/// A text's width at a pixel size (the drawing passes the real font; the tests a stand-in).
using Measure = std::function<float(const std::string&, float)>;

/// Every size on the screen, from one unit `u` (1 at 1920 x 1080 and UI scale 1).
struct Sizes {
    float u = 1.0f, margin = 64.0f;
    float tabPx = 32, titlePx = 64, bodyPx = 30, smallPx = 26, hintPx = 26;
    float tileW = 176, tileH = 176, tileFocusW = 220, tileFocusH = 220, tileGap = 20, ring = 6;
    float cardW = 380, cardH = 132, cardGap = 20;
    float buttonH = 68, avatar = 52, rounding = 18;
};
/// The heights of the stacked pieces, in units (Sizes at u = 1): what ComputeLayout places, top to bottom.
inline float StackUnits() {
    const Sizes s;
    const float top = 28 + 64;                                     // the top bar
    const float row = 40 + s.tileFocusH + 2 * s.ring;              // the tiles
    const float hero = 36 + s.titlePx * 1.25f + 10 + s.smallPx * 1.25f + 8 + s.bodyPx * 1.25f + 28 + s.buttonH + 18;
    const float cards = 30 + s.smallPx * 1.25f + 12 + s.cardH;
    const float hints = 28 + 48 + 24;
    return top + row + hero + cards + hints;
}
/// `textScale` (Settings > Display > Text size) makes the words bigger (1, 1.15, 1.3); the stack still fits.
inline Sizes SizesFor(float w, float h, float uiScale, float textScale = 1.0f) {
    textScale = std::clamp(textScale, 0.8f, 1.6f);
    float u = std::min(w / 1920.0f, h / 1080.0f) * std::max(0.5f, uiScale);
    const Sizes base;
    const float textExtra = (textScale - 1.0f) * 1.25f * (base.titlePx + base.smallPx * 2 + base.bodyPx);   // the taller text lines
    u = std::min(u, h / (StackUnits() + textExtra));   // the UI scale never pushes the stack off the screen
    u = std::min(u, w / 1300.0f);               // nor the top bar off its width (the tabs, the name, the clock and the Exit button)
    u = std::max(u, 0.25f);
    Sizes s;
    auto k = [&](float& v) { v = std::round(v * u); };
    s.u = u;
    for (float* v : {&s.margin, &s.tabPx, &s.titlePx, &s.bodyPx, &s.smallPx, &s.hintPx, &s.tileW, &s.tileH, &s.tileFocusW, &s.tileFocusH,
                     &s.tileGap, &s.ring, &s.cardW, &s.cardH, &s.cardGap, &s.buttonH, &s.avatar, &s.rounding}) k(*v);
    s.ring = std::max(2.0f, s.ring);
    for (float* v : {&s.tabPx, &s.titlePx, &s.bodyPx, &s.smallPx, &s.hintPx}) *v = std::round(*v * textScale);
    return s;
}

struct LayoutIn {
    float w = 1920, h = 1080, uiScale = 1.0f, textScale = 1.0f;
    std::vector<std::string> tabNames;
    int tileCount = 0, focus = -1;
    std::vector<float> grow;   ///< per tile 0..1 (how far it has grown toward the focused size); empty = the focused one at 1
    int cardCount = 0;
    std::string userName, clock;
    std::string badge;   ///< the notifications pill left of the name ("3 new"); "" = none
    std::string exitLabel = "Exit";   ///< the Exit button at the right end of the top bar (always there)
    std::string title, line, about, primaryLabel, cardsLabel;
    std::vector<float> hintWidths;   ///< each hint's width (glyph and words), placed from the right
};
struct Layout {
    Sizes s;
    float scroll = 0.0f, scrollTarget = 0.0f;
    L::Rect screen, topBar, name, avatar, clock, badge;
    L::Rect exit;                    ///< the top bar's Exit button (its mark and word), right of the clock
    std::vector<L::Rect> tabs;
    L::Rect tilesRow;
    std::vector<L::Rect> tiles;      ///< every tile, scrolled (some may be off the screen; draw only those on it)
    L::Rect title, line, about, primary, options, progress;
    L::Rect cardsLabel;
    std::vector<L::Rect> cards;      ///< only the cards that fit on the screen
    L::Rect hints;
    std::vector<L::Rect> hintItems;  ///< only the hints that fit, in the order given, the group right-aligned
};

/// Where every piece goes. `scroll` is how far the tile row is scrolled now (the drawing eases it toward scrollTarget).
inline Layout ComputeLayout(const LayoutIn& in, const Measure& measure, float scroll = 0.0f) {
    Layout lo;
    const Sizes s = SizesFor(in.w, in.h, in.uiScale, in.textScale);
    lo.s = s;
    const float u = s.u, W = in.w, H = in.h, M = s.margin;
    lo.screen = {0, 0, W, H};
    auto textH = [](float px) { return std::ceil(px * 1.25f); };
    auto fitW = [&](const std::string& t, float px, float maxW) { return std::max(0.0f, std::min(maxW, std::ceil(measure(t, px)))); };

    // Top bar: tabs on the left; clock, picture and name on the right (the name gives way first).
    lo.topBar = {M, std::round(28 * u), W - 2 * M, std::round(64 * u)};
    const float barMid = lo.topBar.y + lo.topBar.h * 0.5f;
    float x = M;
    const float tabPad = std::round(20 * u), tabH = std::round(56 * u), tabGap = std::round(8 * u);
    for (const std::string& t : in.tabNames) {
        const float tw = std::ceil(measure(t, s.tabPx)) + 2 * tabPad;
        lo.tabs.push_back({x, barMid - tabH * 0.5f, tw, tabH});
        x += tw + tabGap;
    }
    const float tabsR = lo.tabs.empty() ? M : lo.tabs.back().R();
    // The Exit button at the right end (a mark and its word, a pill as tall as a tab), then the clock left of it.
    const float exitH = std::round(56 * u), exitMark = std::round(s.bodyPx * 0.9f);
    const float exitW = std::ceil(measure(in.exitLabel, s.bodyPx)) + exitMark + std::round(12 * u) + 2 * std::round(20 * u);
    lo.exit = {W - M - exitW, barMid - exitH * 0.5f, exitW, exitH};
    const float clockW = fitW(in.clock, s.bodyPx, 200 * u);
    lo.clock = {lo.exit.x - std::round(28 * u) - clockW, barMid - textH(s.bodyPx) * 0.5f, clockW, textH(s.bodyPx)};
    lo.avatar = {lo.clock.x - std::round(28 * u) - s.avatar, barMid - s.avatar * 0.5f, s.avatar, s.avatar};
    const float badgeW = in.badge.empty() ? 0.0f : std::ceil(measure(in.badge, s.smallPx)) + std::round(28 * u), badgeGap = in.badge.empty() ? 0.0f : std::round(20 * u);
    const float nameRoom = std::max(0.0f, lo.avatar.x - std::round(16 * u) - badgeW - badgeGap - (tabsR + std::round(32 * u)));
    const float nameW = fitW(in.userName, s.bodyPx, std::min(nameRoom, 360 * u));
    lo.name = {lo.avatar.x - std::round(16 * u) - nameW, barMid - textH(s.bodyPx) * 0.5f, nameW, textH(s.bodyPx)};
    if (badgeW > 0.0f) {
        const float bh = textH(s.smallPx) + std::round(8 * u);
        lo.badge = {lo.name.x - badgeGap - badgeW, barMid - bh * 0.5f, badgeW, bh};
    }

    // The tiles: the focused one grows toward tileFocus size, all centred on the row's middle line.
    lo.tilesRow = {0, lo.topBar.B() + std::round(40 * u), W, s.tileFocusH + 2 * s.ring};
    const float rowMid = lo.tilesRow.y + lo.tilesRow.h * 0.5f;
    std::vector<float> widths((std::size_t)std::max(0, in.tileCount));
    float total = 0.0f, focusX = 0.0f, focusW = 0.0f;
    for (int i = 0; i < in.tileCount; ++i) {
        float g = in.grow.empty() ? (i == in.focus ? 1.0f : 0.0f) : (i < (int)in.grow.size() ? in.grow[(std::size_t)i] : 0.0f);
        g = std::clamp(g, 0.0f, 1.0f);
        widths[(std::size_t)i] = std::round(s.tileW + (s.tileFocusW - s.tileW) * g);
        if (i == in.focus) { focusX = total; focusW = s.tileFocusW; }
        total += widths[(std::size_t)i] + (i + 1 < in.tileCount ? s.tileGap + 2 * s.ring : 0.0f);
    }
    // Scroll only as far as needed to have the focused tile (at its full size) whole on the screen, ring included.
    float target = std::max(0.0f, scroll);
    if (in.focus >= 0 && in.focus < in.tileCount) {
        const float left = M + focusX - s.ring, right = M + focusX + focusW + s.ring;
        if (right - target > W - M) target = right - (W - M);
        if (left - target < M - s.ring) target = left - (M - s.ring);
    }
    target = std::clamp(target, 0.0f, std::max(0.0f, total - (W - 2 * M)));
    lo.scrollTarget = target;
    lo.scroll = scroll;
    float tx = M - scroll;
    for (int i = 0; i < in.tileCount; ++i) {
        const float tw = widths[(std::size_t)i], th = std::round(s.tileH + (s.tileFocusH - s.tileH) * ((tw - s.tileW) / std::max(1.0f, s.tileFocusW - s.tileW)));
        lo.tiles.push_back({tx, rowMid - th * 0.5f, tw, th});
        tx += tw + s.tileGap + 2 * s.ring;
    }

    // The focused thing: title, its line, one more line, the big button and the options button.
    const float heroW = std::min(W - 2 * M, std::max(560 * u, W * 0.55f));
    float y = lo.tilesRow.B() + std::round(36 * u);
    lo.title = {M, y, fitW(in.title, s.titlePx, heroW), textH(s.titlePx)};
    y = lo.title.B() + std::round(10 * u);
    lo.line = {M, y, fitW(in.line, s.smallPx, heroW), textH(s.smallPx)};
    y = lo.line.B() + std::round(8 * u);
    lo.about = {M, y, fitW(in.about, s.bodyPx, heroW), textH(s.bodyPx)};
    y = lo.about.B() + std::round(28 * u);
    const float primW = std::max(std::round(260 * u), std::ceil(measure(in.primaryLabel, s.bodyPx)) + std::round(96 * u));
    lo.primary = {M, y, std::min(primW, W - 2 * M - s.buttonH - 16 * u), s.buttonH};
    lo.options = {lo.primary.R() + std::round(16 * u), y, s.buttonH, s.buttonH};
    lo.progress = {M, lo.primary.B() + std::round(8 * u), lo.primary.w, std::max(3.0f, std::round(6 * u))};
    y = lo.primary.B() + std::round(18 * u);

    // Hints along the bottom, right to left; then the cards between the button and the hints.
    lo.hints = {M, H - std::round(24 * u) - std::round(48 * u), W - 2 * M, std::round(48 * u)};
    // The hints read left to right as given (the first is the main one), the group right-aligned; those that do not fit are dropped
    // from the end.
    const float hintGap = std::round(28 * u);
    std::size_t nh = 0; float used = 0.0f;
    for (float hw : in.hintWidths) {
        const float add = (nh ? hintGap : 0.0f) + hw;
        if (used + add > lo.hints.w) break;
        used += add; ++nh;
    }
    float hx = lo.hints.R() - used;
    for (std::size_t i = 0; i < nh; ++i) {
        lo.hintItems.push_back({hx, lo.hints.y, in.hintWidths[i], lo.hints.h});
        hx += in.hintWidths[i] + hintGap;
    }
    y += std::round(30 * u);
    lo.cardsLabel = {M, y, fitW(in.cardsLabel, s.smallPx, W - 2 * M), textH(s.smallPx)};
    y = lo.cardsLabel.B() + std::round(12 * u);
    const float cardH = std::min(s.cardH, lo.hints.y - std::round(28 * u) - y);
    float cx = M;
    for (int i = 0; i < in.cardCount && cardH > 40 * u; ++i) {
        if (cx + s.cardW > W - M) break;
        lo.cards.push_back({cx, y, s.cardW, cardH});
        cx += s.cardW + s.cardGap;
    }
    return lo;
}

/// The Settings page: a column of categories on the left and the chosen category's rows on the right, between the top bar and
/// the hints.
struct SettingsLayout { L::Rect area; std::vector<L::Rect> cats, rows; float valueX = 0; };
inline SettingsLayout ComputeSettings(const Layout& lo, int nCats, int nRows) {
    SettingsLayout sl;
    const float u = lo.s.u, M = lo.s.margin;
    sl.area = {M, lo.tilesRow.y, lo.screen.w - 2 * M, lo.hints.y - std::round(24 * u) - lo.tilesRow.y};
    const float catW = std::min(std::round(440 * u), sl.area.w * 0.36f), gap = std::round(40 * u);
    const float catH = std::round(lo.s.bodyPx * 2.3f), rowH = std::round(lo.s.bodyPx * 2.9f), step = std::round(8 * u);
    float y = sl.area.y;
    for (int i = 0; i < nCats && y + catH <= sl.area.B(); ++i) { sl.cats.push_back({sl.area.x, y, catW, catH}); y += catH + step; }
    const float rx = sl.area.x + catW + gap, rw = sl.area.R() - rx;
    y = sl.area.y;
    for (int i = 0; i < nRows && y + rowH <= sl.area.B(); ++i) { sl.rows.push_back({rx, y, rw, rowH}); y += rowH + step; }
    sl.valueX = rx + rw * 0.62f;
    return sl;
}

/// The menu / options panel: a full-height sheet on the right.
inline L::Rect OverlayPanel(const Layout& lo) {
    const float w = std::min(lo.screen.w - 2 * lo.s.margin, std::round(620 * lo.s.u));
    return {lo.screen.w - w, 0, w, lo.screen.h};
}
/// Its header line (the title of what is open).
inline L::Rect OverlayHeader(const Layout& lo) {
    const L::Rect p = OverlayPanel(lo);
    const float pad = std::round(48 * lo.s.u);
    return {p.x + pad, std::round(64 * lo.s.u), p.w - 2 * pad, std::ceil(lo.s.titlePx * 0.8f * 1.25f)};
}
/// The menu's words are a size up from the body text (read from a couch).
inline float OverlayTextPx(const Layout& lo) { return std::round(lo.s.bodyPx * 1.2f); }
inline float OverlayRowH(const Layout& lo) { return std::max(std::round(84 * lo.s.u), std::round(OverlayTextPx(lo) * 2.4f));
}
/// Its rows (as many as fit under the header).
inline std::vector<L::Rect> OverlayRows(const Layout& lo, int n) {
    const L::Rect p = OverlayPanel(lo), hd = OverlayHeader(lo);
    const float pad = std::round(32 * lo.s.u), rowH = OverlayRowH(lo), gap = std::round(8 * lo.s.u);
    std::vector<L::Rect> rows;
    float y = hd.B() + std::round(lo.s.bodyPx * 1.5f) + std::round(24 * lo.s.u);   // room for a line under the heading
    for (int i = 0; i < n; ++i) {
        if (y + rowH > p.B() - std::round(96 * lo.s.u)) break;
        rows.push_back({p.x + pad, y, p.w - 2 * pad, rowH});
        y += rowH + gap;
    }
    return rows;
}

}  // namespace okay::console
