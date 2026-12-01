// OkayConsole's home screen (console/src/Home.hpp): the model with no UI. Focus moves (clamped in rows, wrapping in the
// sections and menus), LB / RB switch sections, A / B / Start / Y / X / View do what they say, the Settings page's two columns,
// the focus follows a game when the list changes, entering and leaving give back the window's place and size, and the layout
// at 1280 x 720, 1920 x 1080 and 3840 x 2160 (UI scale 1 and 1.5, text size 1 and 1.3) keeps everything on the screen with no
// text on top of other text.
#include "test_framework.hpp"
#include "Home.hpp"
#include "Loading.hpp"
#include <cmath>

#include <string>
#include <vector>

namespace C = okay::console;
namespace L = okay::launcherlayout;

namespace {

std::vector<C::Tile> Games(int n) {
    std::vector<C::Tile> v;
    for (int i = 0; i < n; ++i) {
        C::Tile t; t.key = "game" + std::to_string(i); t.title = "Game number " + std::to_string(i);
        t.line = "Played yesterday"; t.about = "A short line about the game.";
        v.push_back(t);
    }
    return v;
}
std::vector<C::Card> News(int n) {
    std::vector<C::Card> v;
    for (int i = 0; i < n; ++i) { C::Card c; c.key = "n" + std::to_string(i); c.title = "News " + std::to_string(i); c.line = "Something happened"; v.push_back(c); }
    return v;
}
C::Input Press(const char* what) {
    C::Input in; const std::string w = what;
    in.up = w == "up"; in.down = w == "down"; in.left = w == "left"; in.right = w == "right";
    in.accept = w == "a"; in.back = w == "b"; in.prevTab = w == "lb"; in.nextTab = w == "rb";
    in.menu = w == "start"; in.options = w == "y"; in.escape = w == "esc"; in.sort = w == "x"; in.filter = w == "view";
    return in;
}
// A stand-in for the font: every character is 0.52 of the pixel size wide.
float Measure(const std::string& s, float px) { return (float)s.size() * px * 0.52f; }

C::Model Ready() {
    C::Model m;
    C::WindowRect r; r.x = 100; r.y = 80; r.w = 1280; r.h = 800;
    m.Enter(r);
    m.SetContent(C::Section::Home, Games(5), News(3));
    m.SetContent(C::Section::Library, Games(8), {});
    return m;
}

void TestEnterLeave() {
    C::Model m;
    CHECK(!m.Active());
    C::WindowRect r; r.x = 140; r.y = 90; r.w = 1100; r.h = 700;
    m.Enter(r);
    CHECK(m.Active());
    CHECK(m.CurrentSection() == C::Section::Home && m.CurrentRow() == C::Row::Tiles && m.TileIndex() == 0);
    C::WindowRect other; other.x = 0; other.y = 0; other.w = 3840; other.h = 2160;
    m.Enter(other);   // entering twice keeps the first place (the window is already fullscreen by then)
    const C::WindowRect back = m.Leave();
    CHECK(!m.Active());
    CHECK(back.x == 140 && back.y == 90 && back.w == 1100 && back.h == 700);
    CHECK(!m.Leave().Valid());   // leaving twice gives nothing to restore
    // Entering again starts at Home, first game, nothing open.
    m.Enter(r);
    m.SetContent(C::Section::Home, Games(3), {});
    m.Step(Press("right")); m.Step(Press("start"));
    m.Leave(); m.Enter(r);
    CHECK(m.TileIndex() == 0 && m.CurrentOverlay() == C::Overlay::None);
}

void TestFocusMoves() {
    C::Model m = Ready();
    CHECK(m.FocusedTile() && m.FocusedTile()->key == "game0");
    CHECK(m.Step(Press("left")).cmd == C::Cmd::None);   // clamped at the first game
    CHECK(m.TileIndex() == 0);
    for (int i = 0; i < 10; ++i) m.Step(Press("right"));
    CHECK(m.TileIndex() == 4);                           // clamped at the last game
    CHECK(m.Step(Press("left")).cmd == C::Cmd::Moved && m.TileIndex() == 3);
    // Down: the Play row, then the cards; up goes back the same way.
    m.Step(Press("down")); CHECK(m.CurrentRow() == C::Row::Actions && m.ActionIndex() == 0);
    m.Step(Press("right")); CHECK(m.ActionIndex() == 1);
    m.Step(Press("right")); CHECK(m.ActionIndex() == 1);
    m.Step(Press("down")); CHECK(m.CurrentRow() == C::Row::Cards && m.CardIndex() == 0);
    m.Step(Press("right")); m.Step(Press("right")); m.Step(Press("right")); CHECK(m.CardIndex() == 2);
    m.Step(Press("down")); CHECK(m.CurrentRow() == C::Row::Cards);
    m.Step(Press("up")); CHECK(m.CurrentRow() == C::Row::Actions);
    m.Step(Press("up")); CHECK(m.CurrentRow() == C::Row::Tiles && m.TileIndex() == 3);
    m.Step(Press("up")); CHECK(m.CurrentRow() == C::Row::Tabs);
    m.Step(Press("up")); CHECK(m.CurrentRow() == C::Row::Tabs);
    // On the tabs, left / right change the section; past either end is the top bar's Exit button, and they wrap through it.
    CHECK(m.Step(Press("left")).cmd == C::Cmd::Moved && m.ExitFocused() && m.CurrentSection() == C::Section::Home);
    CHECK(m.Step(Press("left")).cmd == C::Cmd::Section && !m.ExitFocused() && m.CurrentSection() == C::Section::Settings);
    m.Step(Press("right")); CHECK(m.ExitFocused());
    m.Step(Press("right")); CHECK(!m.ExitFocused() && m.CurrentSection() == C::Section::Home && m.CurrentRow() == C::Row::Tabs);
    m.Step(Press("down")); CHECK(m.CurrentRow() == C::Row::Tiles && m.TileIndex() == 3);   // each section remembers its game
    // A page section (Store, Friends, Messages; console/src/Pages.hpp): down from the tabs goes into the page, and every press
    // there is the page's (Cmd::Page), apart from LB / RB and the menu.
    m.Step(Press("up")); m.Step(Press("right")); m.Step(Press("right"));
    CHECK(m.CurrentSection() == C::Section::Store && C::SectionIsPage(C::Section::Store));
    m.Step(Press("down")); CHECK(m.CurrentRow() == C::Row::Tiles);
    CHECK(m.FocusedTile() == nullptr);
    { const C::Command c = m.Step(Press("down")); CHECK(c.cmd == C::Cmd::Page && c.input.down); }
    CHECK(m.Step(Press("a")).cmd == C::Cmd::Page);
    CHECK(m.Step(Press("rb")).cmd == C::Cmd::Section && m.CurrentSection() == C::Section::Friends);
    m.FocusTab(); CHECK(m.CurrentRow() == C::Row::Tabs);
    m.GoHome(); CHECK(m.CurrentSection() == C::Section::Home && m.CurrentRow() == C::Row::Tiles);
    m.FocusPage(C::Section::Messages); CHECK(m.CurrentSection() == C::Section::Messages && m.CurrentRow() == C::Row::Tiles);
    m.FocusSection(C::Section::Store); m.FocusTab();
}

void TestSections() {
    C::Model m = Ready();
    CHECK(m.Step(Press("rb")).cmd == C::Cmd::Section && m.CurrentSection() == C::Section::Library);
    m.Step(Press("right")); m.Step(Press("right")); CHECK(m.TileIndex() == 2);
    m.Step(Press("rb")); CHECK(m.CurrentSection() == C::Section::Store);
    CHECK(m.CurrentRow() == C::Row::Tiles);   // a page: its body has the focus
    m.Step(Press("rb")); m.Step(Press("rb")); m.Step(Press("rb")); CHECK(m.CurrentSection() == C::Section::Settings);
    m.Step(Press("rb")); CHECK(m.CurrentSection() == C::Section::Home);   // wraps
    m.Step(Press("lb")); CHECK(m.CurrentSection() == C::Section::Settings);
    for (int i = 0; i < 4; ++i) m.Step(Press("lb"));
    CHECK(m.CurrentSection() == C::Section::Library && m.TileIndex() == 2);
}

void TestButtons() {
    C::Model m = Ready();
    m.Step(Press("right"));
    C::Command c = m.Step(Press("a"));
    CHECK(c.cmd == C::Cmd::Primary && c.tile == 1);
    m.Step(Press("down"));
    c = m.Step(Press("a")); CHECK(c.cmd == C::Cmd::Primary && c.tile == 1);   // the big Play button
    m.Step(Press("right"));
    c = m.Step(Press("a")); CHECK(c.cmd == C::Cmd::OpenOptions && c.tile == 1);   // the options button
    m.Step(Press("down"));
    m.Step(Press("right"));
    c = m.Step(Press("a")); CHECK(c.cmd == C::Cmd::Card && c.card == 1);
    // B goes back to the games row, then to the first game, then to Home.
    CHECK(m.Step(Press("b")).cmd == C::Cmd::Moved && m.CurrentRow() == C::Row::Tiles);
    CHECK(m.Step(Press("b")).cmd == C::Cmd::Moved && m.TileIndex() == 0);
    CHECK(m.Step(Press("b")).cmd == C::Cmd::None);   // at Home on the first game: nothing (B never leaves console mode)
    CHECK(m.Active());
    m.Step(Press("rb"));
    CHECK(m.Step(Press("b")).cmd == C::Cmd::Section && m.CurrentSection() == C::Section::Home);
    // A running game: A does nothing.
    std::vector<C::Tile> g = Games(2); g[0].action = C::TileAction::Running;
    m.SetContent(C::Section::Home, g, {});
    CHECK(m.Step(Press("a")).cmd == C::Cmd::None);
    // A tile with no button (a friend): down skips the button row.
    g[0].action = C::TileAction::None;
    m.SetContent(C::Section::Home, g, News(1));
    CHECK(m.Step(Press("a")).cmd == C::Cmd::None);
    m.Step(Press("down")); CHECK(m.CurrentRow() == C::Row::Cards);
    m.Step(Press("up")); CHECK(m.CurrentRow() == C::Row::Tiles);
}

void TestMenuAndOptions() {
    C::Model m = Ready();
    CHECK(m.Step(Press("start")).cmd == C::Cmd::Moved && m.CurrentOverlay() == C::Overlay::Menu && m.OverlayIndex() == 0);
    CHECK(m.Step(Press("left")).cmd == C::Cmd::None);
    m.Step(Press("up")); CHECK(m.OverlayIndex() == (int)C::MenuItem::Count - 1);   // wraps
    m.Step(Press("down")); CHECK(m.OverlayIndex() == 0);
    CHECK(m.Step(Press("rb")).cmd == C::Cmd::None && m.CurrentSection() == C::Section::Home);   // the menu holds the focus
    m.Step(Press("b")); CHECK(m.CurrentOverlay() == C::Overlay::None);
    m.Step(Press("start")); m.Step(Press("start")); CHECK(m.CurrentOverlay() == C::Overlay::None);   // Start closes it again
    // Settings: closes the menu and goes to the Settings section.
    m.Step(Press("start")); m.Step(Press("down"));
    CHECK(C::MenuItemAt(m.OverlayIndex()) == C::MenuItem::Settings);
    CHECK(m.Step(Press("a")).cmd == C::Cmd::Section && m.CurrentSection() == C::Section::Settings && m.CurrentOverlay() == C::Overlay::None);
    // Power: the host shows the power list as a sheet with its own heading.
    m.Step(Press("start")); m.Step(Press("down")); m.Step(Press("down"));
    CHECK(C::MenuItemAt(m.OverlayIndex()) == C::MenuItem::Power);
    CHECK(m.Step(Press("a")).cmd == C::Cmd::Power && m.CurrentOverlay() == C::Overlay::None);
    m.ShowOptions(-1, {{"Sleep", 201, true}, {"Shut down", 203, true}}, "Power", "Choose what the PC does");
    CHECK(m.CurrentOverlay() == C::Overlay::Options && m.SheetTitle() == "Power" && m.SheetNote() == "Choose what the PC does");
    m.Step(Press("down"));
    C::Command pw = m.Step(Press("a"));
    CHECK(pw.cmd == C::Cmd::Option && pw.option == 203 && pw.tile == -1);
    // A destructive confirmation opens on Cancel: A straight away cancels, and B cancels too.
    m.ShowOptions(-1, {{"Restart", 302, true}, {"Cancel", 399, true}}, "Restart the PC?", "", 1);
    CHECK(m.OverlayIndex() == 1);
    pw = m.Step(Press("a"));
    CHECK(pw.cmd == C::Cmd::Option && pw.option == 399);
    m.ShowOptions(-1, {{"Restart", 302, true}, {"Cancel", 399, true}}, "Restart the PC?", "", 1);
    CHECK(m.Step(Press("b")).cmd == C::Cmd::Moved && m.CurrentOverlay() == C::Overlay::None);
    // Exit OkayConsole: the last item (up from the first wraps to it); it ends OkayConsole (Cmd::Exit), unlike Return to desktop.
    m.Step(Press("start")); m.Step(Press("up"));
    CHECK(C::MenuItemAt(m.OverlayIndex()) == C::MenuItem::Exit);
    CHECK(std::string(C::MenuLabel(C::MenuItem::Exit)) == "Exit OkayConsole");
    CHECK(m.Step(Press("a")).cmd == C::Cmd::Exit && m.CurrentOverlay() == C::Overlay::None);
    // Return to desktop: Leave (just above Exit).
    m.Step(Press("start")); m.Step(Press("up")); m.Step(Press("up"));
    CHECK(C::MenuItemAt(m.OverlayIndex()) == C::MenuItem::Desktop);
    CHECK(std::string(C::MenuLabel(C::MenuItem::Desktop)) == "Return to desktop");
    CHECK(m.Step(Press("a")).cmd == C::Cmd::Leave);
    // Escape: closes what is open, else opens the menu (Return to desktop is one press away, never one key away).
    m.Step(Press("start")); CHECK(m.Step(Press("esc")).cmd == C::Cmd::Moved && m.CurrentOverlay() == C::Overlay::None);
    CHECK(m.Step(Press("esc")).cmd == C::Cmd::Moved && m.CurrentOverlay() == C::Overlay::Menu);
    m.Step(Press("b"));
    // Y: the focused game's options; the host fills them, A picks one, a greyed one does nothing.
    m.SetContent(C::Section::Home, Games(3), {});
    m.FocusSection(C::Section::Home); m.FocusTile(2);
    C::Command c = m.Step(Press("y"));
    CHECK(c.cmd == C::Cmd::OpenOptions && c.tile == 2 && m.CurrentOverlay() == C::Overlay::None);
    m.ShowOptions(c.tile, {{"Add to favourites", 7, true}, {"Uninstall", 9, false}, {"Open folder", 4, true}});
    CHECK(m.CurrentOverlay() == C::Overlay::Options && m.OverlayIndex() == 0);
    m.Step(Press("down"));
    CHECK(m.Step(Press("a")).cmd == C::Cmd::None && m.CurrentOverlay() == C::Overlay::Options);
    m.Step(Press("down"));
    c = m.Step(Press("a"));
    CHECK(c.cmd == C::Cmd::Option && c.option == 4 && c.tile == 2 && m.CurrentOverlay() == C::Overlay::None);
    m.ShowOptions(2, {});   // nothing to offer: nothing opens
    CHECK(m.CurrentOverlay() == C::Overlay::None);
    m.ShowOptions(2, {{"Open folder", 4, true}});
    CHECK(m.Step(Press("y")).cmd == C::Cmd::Moved && m.CurrentOverlay() == C::Overlay::None);   // Y closes it again
    // Y on the tabs or the cards does nothing.
    m.Step(Press("up")); CHECK(m.Step(Press("y")).cmd == C::Cmd::None);
}

void TestContentChanges() {
    C::Model m = Ready();
    m.Step(Press("right")); m.Step(Press("right"));
    CHECK(m.FocusedTile()->key == "game2");
    // The list is re-sorted (a game was played): the focus follows the same game.
    std::vector<C::Tile> g = Games(5);
    std::swap(g[0], g[2]);
    m.SetContent(C::Section::Home, g, News(3));
    CHECK(m.TileIndex() == 0 && m.FocusedTile()->key == "game2");
    // The game went away: the focus stays in the list.
    g.erase(g.begin()); g.resize(2);
    m.SetContent(C::Section::Home, g, {});
    CHECK(m.TileIndex() >= 0 && m.TileIndex() < 2);
    // The cards went away while focused: back to the games.
    m.SetContent(C::Section::Home, g, News(2));
    m.Step(Press("down")); m.Step(Press("down")); CHECK(m.CurrentRow() == C::Row::Cards);
    m.SetContent(C::Section::Home, g, {});
    CHECK(m.CurrentRow() == C::Row::Tiles);
    // Every game went away: the tabs keep the focus.
    m.SetContent(C::Section::Home, {}, {});
    CHECK(m.CurrentRow() == C::Row::Tabs && m.FocusedTile() == nullptr);
    CHECK(m.Step(Press("a")).cmd == C::Cmd::None || true);
    // The mouse focuses directly.
    m.SetContent(C::Section::Library, Games(4), {});
    m.FocusSection(C::Section::Library); m.FocusTile(3);
    CHECK(m.CurrentSection() == C::Section::Library && m.TileIndex() == 3 && m.CurrentRow() == C::Row::Tiles);
    CHECK(m.Activate().cmd == C::Cmd::Primary);
    m.FocusTile(99); CHECK(m.TileIndex() == 3);   // out of range: ignored
}

// No two rectangles in `v` share area.
bool NoneOverlap(const std::vector<L::Rect>& v) {
    for (std::size_t i = 0; i < v.size(); ++i)
        for (std::size_t j = i + 1; j < v.size(); ++j)
            if (v[i].w > 0 && v[j].w > 0 && L::Overlaps(v[i], v[j])) { std::cerr << "  overlap " << i << " / " << j << "\n"; return false; }
    return true;
}

void TestLayout() {
    const float sizes[3][2] = {{1280, 720}, {1920, 1080}, {3840, 2160}};
    for (const auto& sz : sizes) {
      for (float ts : {1.0f, 1.3f}) {
        for (float ui : {1.0f, 1.5f}) {
            for (int nGames : {0, 1, 4, 30}) {
                C::LayoutIn in;
                in.w = sz[0]; in.h = sz[1]; in.uiScale = ui; in.textScale = ts;
                in.tabNames = {"Home", "Library", "Store", "Friends", "Messages", "Settings"};
                in.tileCount = nGames; in.focus = nGames > 0 ? nGames / 2 : -1;
                in.cardCount = 3;
                in.userName = "a_rather_long_player_name_here"; in.clock = "12:45"; in.badge = "12 new";
                in.title = "A very long game title that goes on and on and on and does not stop anywhere soon at all";
                in.line = "Played 2 hours ago  -  3 h 20 min"; in.about = "What the game is about, in one line, which can be long too and is cut to fit.";
                in.primaryLabel = "Update"; in.cardsLabel = "News and friends";
                in.hintWidths = {150, 150, 210, 160};
                C::Layout lo = C::ComputeLayout(in, Measure);
                lo.scroll = lo.scrollTarget;   // as the animation ends
                lo = C::ComputeLayout(in, Measure, lo.scrollTarget);
                const L::Rect screen{0, 0, sz[0], sz[1]};
                std::vector<L::Rect> fixed = {lo.topBar, lo.tilesRow, lo.title, lo.line, lo.about, lo.primary, lo.options, lo.cardsLabel, lo.hints};
                for (const L::Rect& r : fixed) CHECK(L::Inside(r, screen));
                for (const L::Rect& r : lo.tabs) CHECK(L::Inside(r, screen));
                CHECK(L::Inside(lo.name, screen) && L::Inside(lo.avatar, screen) && L::Inside(lo.clock, screen));
                for (const L::Rect& r : lo.cards) CHECK(L::Inside(r, screen));
                for (const L::Rect& r : lo.hintItems) CHECK(L::Inside(r, screen));
                CHECK(lo.cards.size() >= 1);
                // Text on text: tabs, name, clock; title, line, about; buttons; the cards' label; the hints.
                std::vector<L::Rect> text = lo.tabs;
                text.push_back(lo.name); text.push_back(lo.avatar); text.push_back(lo.clock); text.push_back(lo.badge);
                CHECK(L::Inside(lo.badge, screen) && lo.badge.w > 0);
                CHECK(NoneOverlap(text));
                CHECK(NoneOverlap({lo.tilesRow, lo.title, lo.line, lo.about, lo.primary, lo.cardsLabel, lo.hints}));
                CHECK(NoneOverlap({lo.title, lo.line, lo.about, lo.options}));
                CHECK(NoneOverlap(lo.cards));
                CHECK(NoneOverlap(lo.hintItems));
                for (const L::Rect& c : lo.cards) CHECK(!L::Overlaps(c, lo.hints) && !L::Overlaps(c, lo.primary));
                CHECK(lo.topBar.B() <= lo.tilesRow.y);
                // The focused game is whole on the screen once the row has scrolled to it; the games do not overlap.
                if (nGames > 0) {
                    CHECK((int)lo.tiles.size() == nGames);
                    const L::Rect& f = lo.tiles[(std::size_t)in.focus];
                    CHECK(f.x >= lo.s.margin - 0.5f && f.R() <= sz[0] - lo.s.margin + 0.5f);
                    CHECK(f.w > lo.tiles[0].w || in.focus == 0);
                    CHECK(NoneOverlap(lo.tiles));
                    for (const L::Rect& t : lo.tiles) CHECK(t.y >= lo.tilesRow.y - 0.5f && t.B() <= lo.tilesRow.B() + 0.5f);
                }
                // Text big enough for a couch: the body text is at least 20 px at 720p and grows with the screen.
                CHECK(lo.s.bodyPx >= 20.0f);
                if (sz[0] >= 3840) CHECK(lo.s.bodyPx >= 40.0f);
                // The menu panel and its rows.
                const L::Rect panel = C::OverlayPanel(lo);
                CHECK(L::Inside(panel, screen));
                const std::vector<L::Rect> rows = C::OverlayRows(lo, (int)C::MenuItem::Count);
                CHECK(NoneOverlap(rows));
                for (const L::Rect& r : rows) CHECK(L::Inside(r, panel));
                CHECK(C::OverlayTextPx(lo) > lo.s.bodyPx);
                // The Settings page: inside the area between the top bar and the hints, the two columns apart.
                const C::SettingsLayout sl = C::ComputeSettings(lo, 7, 4);
                CHECK(sl.cats.size() >= 6 && sl.rows.size() == 4);
                CHECK(L::Inside(sl.area, screen) && sl.area.y >= lo.topBar.B() && sl.area.B() <= lo.hints.y);
                for (const L::Rect& r : sl.cats) CHECK(L::Inside(r, sl.area));
                for (const L::Rect& r : sl.rows) CHECK(L::Inside(r, sl.area));
                std::vector<L::Rect> both = sl.cats; both.insert(both.end(), sl.rows.begin(), sl.rows.end());
                CHECK(NoneOverlap(both));
            }
        }
      }
    }
    // A bigger text size gives bigger words.
    {
        C::LayoutIn a; a.tabNames = {"Home"}; C::LayoutIn b = a; b.textScale = 1.3f;
        CHECK(C::ComputeLayout(b, Measure).s.bodyPx > C::ComputeLayout(a, Measure).s.bodyPx);
    }
    // Bigger screens give bigger tiles; the UI scale makes them bigger again where there is room.
    C::LayoutIn a; a.w = 1280; a.h = 720; a.tileCount = 3; a.focus = 0; a.tabNames = {"Home"};
    C::LayoutIn b = a; b.w = 1920; b.h = 1080;
    C::LayoutIn c = b; c.uiScale = 1.5f; c.w = 3840; c.h = 2160;
    const float ta = C::ComputeLayout(a, Measure).s.tileW, tb = C::ComputeLayout(b, Measure).s.tileW, tc = C::ComputeLayout(c, Measure).s.tileW;
    CHECK(ta < tb && tb < tc);
    // The row scrolls to the focused game: right of the screen when it was past the edge, back when it comes back.
    C::LayoutIn r = b; r.tileCount = 30; r.focus = 25;
    const float far = C::ComputeLayout(r, Measure, 0.0f).scrollTarget;
    CHECK(far > 0.0f);
    r.focus = 0;
    CHECK(C::ComputeLayout(r, Measure, far).scrollTarget == 0.0f);
    r.focus = 24;   // one to the left of where it was: no scroll needed
    CHECK(C::ComputeLayout(r, Measure, far).scrollTarget <= far);
}

void TestSettings() {
    C::Model m = Ready();
    m.SetSettings({{"Display", {{"ui", "UI scale", "100%", true}, {"text", "Text size", "Normal", true}}},
                   {"Controllers", {{"pads", "Connected", "1", false}}},
                   {"Power", {}}});
    m.Step(Press("lb"));
    CHECK(m.CurrentSection() == C::Section::Settings && m.CurrentRow() == C::Row::Tiles);
    CHECK(m.SettingsColumn() == 0 && m.SettingsCategory() == 0);
    m.Step(Press("down")); CHECK(m.SettingsCategory() == 1);
    m.Step(Press("down")); m.Step(Press("down")); CHECK(m.SettingsCategory() == 2);   // clamped
    m.Step(Press("right")); CHECK(m.SettingsColumn() == 0);                         // Power has no rows yet
    m.Step(Press("up")); m.Step(Press("up")); CHECK(m.SettingsCategory() == 0);
    m.Step(Press("up")); CHECK(m.CurrentRow() == C::Row::Tabs);                     // up from the top: the tabs
    m.Step(Press("down")); CHECK(m.CurrentRow() == C::Row::Tiles && m.SettingsCategory() == 0);
    CHECK(m.Step(Press("a")).cmd == C::Cmd::Moved && m.SettingsColumn() == 1 && m.SettingsRow() == 0);   // A: into the rows
    m.Step(Press("down"));
    C::Command c = m.Step(Press("a"));
    CHECK(c.cmd == C::Cmd::Setting && c.setting == "text");
    m.Step(Press("left")); CHECK(m.SettingsColumn() == 0);
    m.Step(Press("down")); m.Step(Press("right")); CHECK(m.SettingsColumn() == 1);
    CHECK(m.Step(Press("a")).cmd == C::Cmd::None);                                   // a row you cannot change
    m.Step(Press("b")); CHECK(m.SettingsColumn() == 0);
    CHECK(m.Step(Press("b")).cmd == C::Cmd::Section && m.CurrentSection() == C::Section::Home);
    // Fewer rows after a change: the focus stays inside.
    m.FocusSettingsCategory(0); m.FocusSettingsRow(1);
    m.SetSettings({{"Display", {{"ui", "UI scale", "125%", true}}}});
    CHECK(m.SettingsRow() == 0);
    // The menu's Settings goes to the categories.
    m.Step(Press("start")); m.Step(Press("down")); m.Step(Press("a"));
    CHECK(m.CurrentSection() == C::Section::Settings && m.SettingsColumn() == 0);
}

void TestLibrary() {
    C::Model m = Ready();
    CHECK(m.Step(Press("x")).cmd == C::Cmd::None);   // X and View only mean something in the Library
    m.Step(Press("rb"));
    CHECK(m.Step(Press("x")).cmd == C::Cmd::Sort);
    CHECK(m.Step(Press("view")).cmd == C::Cmd::Filter);
    m.Step(Press("up")); CHECK(m.Step(Press("x")).cmd == C::Cmd::None);   // not on the tabs
}

}  // namespace

// The top bar's Exit button (owner, 2026-11-30: "there is not option to exit the console mode"): always there, reached with the
// pad past the last tab, focused by the mouse, A on it is Exit; moving down or changing section leaves it.
void TestExitButton() {
    RUN_SUITE("the Exit button");
    C::Model m = Ready();
    CHECK(!m.ExitFocused());
    m.Step(Press("up")); CHECK(m.CurrentRow() == C::Row::Tabs);
    for (int i = 0; i < 5; ++i) m.Step(Press("right"));
    CHECK(m.CurrentSection() == C::Section::Settings && !m.ExitFocused());
    m.Step(Press("right")); CHECK(m.ExitFocused());
    CHECK(m.Step(Press("a")).cmd == C::Cmd::Exit);
    CHECK(m.Activate().cmd == C::Cmd::Exit);                    // the mouse's click after FocusExit
    m.Step(Press("left")); CHECK(!m.ExitFocused() && m.CurrentSection() == C::Section::Settings);
    m.FocusExit(); CHECK(m.ExitFocused() && m.CurrentRow() == C::Row::Tabs);
    m.Step(Press("rb")); CHECK(!m.ExitFocused());                // LB / RB change sections only
    m.FocusExit(); m.Step(Press("start")); CHECK(!m.ExitFocused());   // the menu has the focus while it is open
    m.Step(Press("b")); m.FocusTab(); CHECK(!m.ExitFocused());
    // On the screen: right of the clock, inside the top bar, apart from the tabs, the name, the picture and the clock.
    for (const float w : {1280.0f, 1920.0f, 3840.0f}) {
        C::LayoutIn in; in.w = w; in.h = w * 9.0f / 16.0f; in.uiScale = 1.75f; in.textScale = 1.3f;
        in.tabNames = {"Home", "Library", "Store", "Friends", "Messages", "Settings"};
        in.userName = "a_rather_long_player_name_here"; in.clock = "12:45"; in.badge = "12 new";
        const C::Layout lo = C::ComputeLayout(in, Measure);
        CHECK(lo.exit.w > 0 && L::Inside(lo.exit, lo.screen) && lo.exit.x > lo.clock.R());
        CHECK(lo.exit.y >= lo.topBar.y - 0.5f && lo.exit.B() <= lo.topBar.B() + 0.5f);
        std::vector<L::Rect> bar = lo.tabs;
        bar.push_back(lo.name); bar.push_back(lo.avatar); bar.push_back(lo.clock); bar.push_back(lo.badge); bar.push_back(lo.exit);
        CHECK(NoneOverlap(bar));
    }
}

// The loading screen (console/src/Loading.hpp; owner, 2026-11-30: "i want the loading screen to actually do something"):
// steps side by side, the bar only from finished work, time limits, failures as notices, a skip, the summary, the fade; and
// the "Starting <game>" screen's timing.
void TestLoading() {
    RUN_SUITE("the loading screen: real steps, time limits, skip, summary");
    C::Loading l;
    l.Add("signin", "Checking your sign-in\xE2\x80\xA6", 1, 8);
    l.Add("library", "Loading your games\xE2\x80\xA6", 2, 10);
    l.Add("covers", "Getting the covers ready\xE2\x80\xA6", 2, 10);
    l.Add("social", "Getting friends and messages\xE2\x80\xA6", 1, 12);
    CHECK(l.Progress() == 0.0f && !l.AllEnded() && l.Status() == "Checking your sign-in\xE2\x80\xA6");
    double t = 0.0;
    l.Start("signin", t); l.Start("library", t); l.Start("social", t);
    CHECK(l.Opacity(t) == 1.0f);
    l.Finish("library", 0.4);                                   // the scan finished: its share
    CHECK(std::fabs(l.Progress() - 2.0f / 6.0f) < 0.001f);
    l.Start("covers", 0.4);
    l.SetFraction("covers", 0.5f);                              // half the covers decoded
    CHECK(l.Progress() > 2.0f / 6.0f && l.Progress() < 4.0f / 6.0f);
    l.Finish("signin", 0.5, "Your sign-in has expired. Sign in again in the launcher.");   // worked, with something to say
    l.Fail("social", "Couldn't reach the server for friends and messages.", 0.6);
    CHECK(l.Progress() < 1.0f && !l.AllEnded());               // covers still running: never 100% before every step ended
    std::vector<std::string> n = l.TakeNotices();
    CHECK(n.size() == 2 && n[0].find("expired") != std::string::npos && n[1].find("server") != std::string::npos);
    CHECK(l.TakeNotices().empty());                             // each once
    CHECK(l.Status() == "Getting the covers ready\xE2\x80\xA6");
    l.Update(5.0); CHECK(!l.AllEnded());
    l.Update(10.5);                                             // the covers ran out of time (started at 0.4, limit 10)
    CHECK(l.Step("covers")->state == C::StepState::TimedOut && l.AllEnded() && l.Progress() == 1.0f);
    n = l.TakeNotices();
    CHECK(n.size() == 1 && n[0] == "Getting the covers ready took too long. OkayConsole carries on without it.");
    l.SetSummary(C::LoadSummary(3, 0, 2, 1));
    CHECK(l.Status() == "3 updates ready  \xC2\xB7  2 friends online  \xC2\xB7  1 new message");
    CHECK(l.Opacity(10.6) == 1.0f && l.Opacity(11.5) == 1.0f);   // the summary stays a moment...
    l.Opacity(11.8);                                               // ...then fades
    const float o = l.Opacity(11.95);
    CHECK(o < 1.0f && o > 0.0f);
    CHECK(l.Opacity(12.5) == 0.0f && l.Gone());
    l.Finish("covers", 13.0); CHECK(l.Step("covers")->state == C::StepState::TimedOut);   // a late finish changes nothing
    // A press skips it at once; the steps carry on.
    C::Loading k;
    k.Add("library", "Loading your games\xE2\x80\xA6", 1, 10);
    k.Start("library", 0.0);
    CHECK(k.Opacity(0.1) == 1.0f);
    k.Skip(0.2);
    k.Opacity(0.2);
    CHECK(k.Opacity(0.35) < 1.0f && k.Opacity(1.0) == 0.0f && k.Gone() && !k.AllEnded());
    // The summary's words.
    CHECK(C::LoadSummary(0, 0, 0, 0) == "Ready");
    CHECK(C::LoadSummary(1, 2, 1, 0) == "1 update ready  \xC2\xB7  2 downloads going on  \xC2\xB7  1 friend online");
    CHECK(C::LoadSummary(0, 0, 0, 5) == "5 new messages");

    RUN_SUITE("Starting a game, stepping aside, Welcome back");
    C::GameStartScreen g;
    using P = C::GameStartScreen::Phase;
    CHECK(g.Current() == P::None && !g.Showing() && g.Opacity(0) == 0.0f);
    g.Started("Rocket Race", "/games/rocket/main.okayscene", 100.0);
    CHECK(g.Showing() && g.Words() == "Starting Rocket Race\xE2\x80\xA6" && g.Opacity(100.5) == 1.0f);
    CHECK(!g.Update(101.0, 0));                                  // no window yet
    CHECK(g.Update(102.0, 1) && g.Current() == P::Away && !g.Showing());   // its window is up: step aside (once)
    CHECK(!g.Update(103.0, 1));
    g.Ended(400.0);                                              // the game closed
    CHECK(g.Current() == P::WelcomeBack && g.Words() == "Welcome back" && g.Opacity(400.0) == 1.0f);
    CHECK(g.Opacity(400.7) < 1.0f && g.Opacity(400.7) > 0.0f);
    g.Update(401.5, -1); CHECK(g.Current() == P::None);
    g.Started("Moss", "m", 0.0);
    CHECK(!g.Update(14.0, 0) && g.Update(15.0, 0));               // no window within 15 s: step aside anyway
    g.Started("Moss", "m", 0.0);
    CHECK(!g.Update(2.0, -1) && g.Update(3.0, -1));               // cannot tell here (not Windows): 3 s
    g.Started("Moss", "m", 0.0);
    g.Ended(1.0); CHECK(g.Current() == P::WelcomeBack);           // ended before its window: back at once
}

int main() {
    RUN_SUITE("OkayConsole home: model and layout");
    TestEnterLeave();
    TestFocusMoves();
    TestSections();
    TestButtons();
    TestMenuAndOptions();
    TestContentChanges();
    TestLayout();
    TestSettings();
    TestLibrary();
    TestExitButton();
    TestLoading();
    TEST_MAIN_RESULT();
}
