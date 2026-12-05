// OkayInput.exe's tray (okayinputapp/AppTray.hpp, stage 7) over the shared tray code (shared/TrayIcon.hpp), with a fake
// shell: the menu (Open, Profile, Virtual output, the panic hotkey line, Start with Windows, Quit), what each item does,
// greyed items never act, the tool tip that shows when remapping is on, hide to the tray only with an icon, the icon lost
// while hidden brings the window back, Explorer restarting, and the icon's raw messages (version 4 and the old layout).
// Our own test; expected values from the headers.
#include "test_framework.hpp"
#include "AppTray.hpp"
#include <string>
#include <vector>

using namespace okay::inputapp::tray;
using okaytray::MenuItem;

namespace {

class FakeShell final : public okaytray::TrayShell {
public:
    bool addOk = true, alive = true, hidden = false;
    int adds = 0, removes = 0, shows = 0, balloons = 0, menus = 0;
    int next = okaytray::kMenuNone;   // what the next RunMenu returns
    std::string tip;
    std::vector<MenuItem> lastMenu;
    bool AddIcon(const std::string& t) override { ++adds; if (addOk) tip = t; return addOk; }
    void RemoveIcon() override { ++removes; }
    bool IconAlive() override { return alive; }
    void HideWindow() override { hidden = true; }
    void ShowWindow() override { hidden = false; ++shows; }
    int RunMenu(const std::vector<MenuItem>& items) override { ++menus; lastMenu = items; return next; }
    void Balloon(const std::string&, const std::string&) override { ++balloons; }
};

const MenuItem* FindId(const std::vector<MenuItem>& items, int id) {
    for (const MenuItem& it : items) {
        if (it.id == id && it.sub.empty()) return &it;
        if (const MenuItem* s = FindId(it.sub, id)) return s;
    }
    return nullptr;
}

MenuState State() {
    MenuState st;
    st.profiles = {"Default", "Racing"};
    st.profile = 1;
    st.autostartSupported = true;
    return st;
}

void Menu() {
    RUN_SUITE("the menu");
    MenuState st = State();
    std::vector<MenuItem> m = BuildMenu(st);
    CHECK(!m.empty() && m[0].id == kIdOpen && m[0].isDefault);
    CHECK(m.size() >= 2 && m[1].label == "Profile: Racing" && m[1].sub.size() == 2);
    if (m.size() >= 2 && m[1].sub.size() == 2) {
        CHECK(m[1].sub[0].radio && !m[1].sub[0].checked && m[1].sub[1].checked);
        CHECK(m[1].sub[1].id == kProfileBase + 1);
    }
    const MenuItem* out = FindId(m, kIdOutput);
    CHECK(out && !out->checked && out->enabled && out->label.find("off") != std::string::npos);
    const MenuItem* panic = FindId(m, kIdPanicInfo);
    CHECK(panic && !panic->enabled && panic->label.find("Ctrl+Alt+Pause") != std::string::npos);
    const MenuItem* autostart = FindId(m, kIdAutostart);
    CHECK(autostart && autostart->enabled && !autostart->checked);   // off until ticked
    CHECK(m.back().id == kIdQuit);
    // On, autostart on.
    st.outputOn = true;
    st.autostart = true;
    m = BuildMenu(st);
    out = FindId(m, kIdOutput);
    CHECK(out && out->checked && out->label.find("ON") != std::string::npos);
    autostart = FindId(m, kIdAutostart);
    CHECK(autostart && autostart->checked);
    // No profile: output cannot be turned on from the menu (but can be turned off).
    st = MenuState();
    m = BuildMenu(st);
    out = FindId(m, kIdOutput);
    CHECK(out && out->enabled);   // outputAllowed defaults to true
    st.outputAllowed = false;
    m = BuildMenu(st);
    CHECK(!okaytray::HasEnabledId(m, kIdOutput));
    CHECK(m[1].sub.size() == 1 && !m[1].sub[0].enabled && !m[1].enabled);   // "No profiles yet"
    st.outputOn = true;
    m = BuildMenu(st);
    CHECK(okaytray::HasEnabledId(m, kIdOutput));
    // Not on Windows: Start with Windows is greyed and never ticked.
    st = State();
    st.autostartSupported = false;
    st.autostart = true;
    m = BuildMenu(st);
    autostart = FindId(m, kIdAutostart);
    CHECK(autostart && !autostart->enabled && !autostart->checked);
    // At most kMaxProfilesInMenu profiles in the menu.
    st = State();
    st.profiles.assign(30, "p");
    m = BuildMenu(st);
    CHECK(m[1].sub.size() == (size_t)kMaxProfilesInMenu);
}

void Effects() {
    RUN_SUITE("what the items do");
    Effect e = EffectOf(kIdOpen);         CHECK(e.show && !e.quit && !e.toggleOutput);
    e = EffectOf(kIdOutput);              CHECK(e.toggleOutput && !e.show);
    e = EffectOf(kIdAutostart);           CHECK(e.toggleAutostart && !e.show);
    e = EffectOf(kIdQuit);                CHECK(e.quit && !e.show);
    e = EffectOf(kProfileBase + 3);       CHECK(e.selectProfile == 3 && !e.show);
    e = EffectOf(kProfileBase + kMaxProfilesInMenu); CHECK(e.selectProfile < 0);
    e = EffectOf(kIdPanicInfo);           CHECK(!e.show && !e.quit && !e.toggleOutput && e.selectProfile < 0);
    e = EffectOf(okaytray::kMenuNone);    CHECK(!e.show && !e.quit);
    // Through the controller: the shell's choice is acted on only when it is an enabled item.
    FakeShell sh;
    Controller c(&sh, true);
    CHECK(c.Show(TipText(false, "")));
    MenuState st = State();
    sh.next = kIdOutput;
    e = c.OnIconEvent(IconEvent::ShowMenu, st);
    CHECK(e.toggleOutput && sh.menus == 1);
    sh.next = kIdPanicInfo;   // greyed: ignored
    e = c.OnIconEvent(IconEvent::ShowMenu, st);
    CHECK(!e.toggleOutput && !e.show && !e.quit);
    sh.next = 999;            // not in the menu
    e = c.OnIconEvent(IconEvent::ShowMenu, st);
    CHECK(!e.show && !e.quit && e.selectProfile < 0);
    sh.next = kProfileBase + 0;
    e = c.OnIconEvent(IconEvent::ShowMenu, st);
    CHECK(e.selectProfile == 0);
    st.autostartSupported = false;
    sh.next = kIdAutostart;
    e = c.OnIconEvent(IconEvent::ShowMenu, st);
    CHECK(!e.toggleAutostart);
    sh.next = kIdQuit;
    e = c.OnIconEvent(IconEvent::ShowMenu, st);
    CHECK(e.quit);
}

void TipAndIcon() {
    RUN_SUITE("the tool tip and the icon");
    CHECK(TipText(false, "Racing") == "OkayInput - virtual output off");
    const std::string on = TipText(true, "Racing");
    CHECK(on.find("ON") != std::string::npos && on.find("Racing") != std::string::npos && on.find("Ctrl+Alt+Pause") != std::string::npos);
    CHECK(TipText(true, std::string(200, 'x')).size() <= 127);
    FakeShell sh;
    Controller c(&sh, true);
    CHECK(c.Show(TipText(false, "")) && c.IconShown() && sh.adds == 1);
    CHECK(c.Show(TipText(false, "")) && sh.adds == 1);   // the same tip: no call
    CHECK(c.Show(on) && sh.tip == on && sh.adds == 2);   // SetTip adds again (NIM_MODIFY on Windows)
    c.Shutdown();
    CHECK(!c.IconShown() && sh.removes == 1);
    // Not supported (no tray here): nothing shown, nothing called.
    Controller none(nullptr, true);
    CHECK(!none.Supported() && !none.Show("x") && !none.IconShown());
    // The shell refuses the icon.
    FakeShell bad;
    bad.addOk = false;
    Controller c2(&bad, true);
    CHECK(!c2.Show("x") && !c2.IconShown());
}

void CloseAndHide() {
    RUN_SUITE("closing hides to the tray only with an icon");
    FakeShell sh;
    Controller c(&sh, true);
    CHECK(c.OnClose() == CloseAction::Quit);   // no icon yet: the X ends the program
    CHECK(c.Show("tip"));
    CHECK(c.OnClose() == CloseAction::HideToTray && c.Hidden() && sh.hidden);
    CHECK(sh.balloons == 1 && c.HintShown());   // the "still running" note, once
    c.Restore();
    CHECK(!c.Hidden() && !sh.hidden);
    CHECK(c.OnClose() == CloseAction::HideToTray && sh.balloons == 1);
    // A click on the icon brings it back.
    Effect e = c.OnIconEvent(IconEvent::Restore, State());
    CHECK(e.show && !c.Hidden() && !sh.hidden);
    // Open in the menu too.
    c.HideToTray();
    sh.next = kIdOpen;
    e = c.OnIconEvent(IconEvent::ShowMenu, State());
    CHECK(e.show && !c.Hidden());
    // Without a tray (Linux): the X quits, --tray does nothing.
    Controller none(nullptr, false);
    CHECK(none.OnClose() == CloseAction::Quit && !none.HideToTray() && !none.Hidden());
}

void IconLost() {
    RUN_SUITE("the icon lost while hidden brings the window back");
    FakeShell sh;
    Controller c(&sh, true);
    c.Show("tip");
    c.HideToTray();
    CHECK(!c.Watchdog() && c.Hidden());   // the icon is there
    sh.alive = false;                     // Explorer dropped it, and it comes back when added again
    CHECK(!c.Watchdog() && c.Hidden() && c.IconShown());
    sh.addOk = false;                     // and now it cannot be added
    CHECK(c.Watchdog() && !c.Hidden() && !sh.hidden);
    // Explorer restarted: added again; if that fails while hidden, the window comes back.
    sh.addOk = true; sh.alive = true;
    c.Show("tip2");
    c.HideToTray();
    c.OnTaskbarCreated();
    CHECK(c.IconShown() && c.Hidden());
    sh.addOk = false;
    c.OnTaskbarCreated();
    CHECK(!c.IconShown() && !c.Hidden());
}

void RawMessages() {
    RUN_SUITE("the icon's raw messages (shared decoding)");
    FakeShell sh;
    Controller c(&sh, true);
    c.Show("tip");
    c.HideToTray();
    // Version 4: LOWORD(lParam) = NIN_SELECT, HIWORD = icon id 1.
    Effect e = c.OnIconMessage(okaytray::kIconVersion4, 0, (std::int64_t)((1u << 16) | okaytray::kNinSelect), State());
    CHECK(e.show && !c.Hidden());
    sh.next = kIdQuit;
    e = c.OnIconMessage(okaytray::kIconVersion4, 0, (std::int64_t)((1u << 16) | okaytray::kWmContextMenu), State());
    CHECK(e.quit && sh.menus == 1);
    // Version 4 ignores the raw button messages (one action per click).
    e = c.OnIconMessage(okaytray::kIconVersion4, 0, (std::int64_t)((1u << 16) | okaytray::kWmRButtonUp), State());
    CHECK(!e.quit && sh.menus == 1);
    // The old layout: lParam is the message.
    e = c.OnIconMessage(okaytray::kIconVersionOld, 1, (std::int64_t)okaytray::kWmRButtonUp, State());
    CHECK(e.quit && sh.menus == 2);
    c.HideToTray();
    e = c.OnIconMessage(okaytray::kIconVersionOld, 1, (std::int64_t)okaytray::kWmLButtonDblClk, State());
    CHECK(e.show && !c.Hidden());
}

} // namespace

int main() {
    Menu();
    Effects();
    TipAndIcon();
    CloseAndHide();
    IconLost();
    RawMessages();
    TEST_MAIN_RESULT();
}
