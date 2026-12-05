#pragma once
// OkayInput.exe's tray icon (stage 7, docs/engine/input_plan.md section 8): the menu (Open, Profile, Virtual output on/off,
// the panic hotkey shown, Start with Windows, Quit), what each item does, the icon's tool tip that says when remapping
// is active, and what the window's X does. The icon, its messages and the Win32 calls are the launcher's, shared:
// shared/TrayIcon.hpp (MenuItem, DecodeIconMessage, ClassifyIconMessage, TrayShell) and shared/TrayWin32.cpp. Only the
// decisions below are OkayInput's own. No window system here; tested by okayinput_app_tray with a fake shell.
//
// Safety rules (plan section 11):
//  - the icon is shown the whole time the app runs (when the shell has a tray), so remapping is never hidden;
//  - the window only hides to the tray when the icon is really there; without a tray (Linux, or the shell refused it)
//    the X ends the program, which turns virtual output off and releases everything;
//  - when the icon is lost while hidden (Explorer crashed) and cannot be added again, the window comes back.
#include "TrayIcon.hpp"
#include <string>
#include <vector>

namespace okay::inputapp::tray {

using okaytray::MenuItem;
using okaytray::TrayShell;
using okaytray::IconEvent;

enum MenuId : int {
    kIdOpen = 1, kIdOutput = 2, kIdPanicInfo = 3, kIdAutostart = 4, kIdQuit = 5,
    kProfileBase = 100,
};
constexpr int kMaxProfilesInMenu = 20;

/// What the menu shows, read from the app when it opens.
struct MenuState {
    std::vector<std::string> profiles;   ///< profile names, in the app's order
    int profile = -1;                    ///< the chosen one (index), -1 none
    bool outputOn = false;
    bool outputAllowed = true;           ///< false: the output cannot be turned on (no profile chosen)
    bool autostart = false;
    bool autostartSupported = false;     ///< Windows only
};

inline MenuItem Item(int id, const std::string& label, bool sepBefore = false, bool enabled = true) {
    return okaytray::Item(id, label, sepBefore, enabled);
}

inline std::vector<MenuItem> BuildMenu(const MenuState& st) {
    std::vector<MenuItem> m;
    MenuItem open = Item(kIdOpen, "Open OkayInput");
    open.isDefault = true;
    m.push_back(open);
    const bool have = st.profile >= 0 && st.profile < (int)st.profiles.size();
    MenuItem prof = Item(okaytray::kMenuNone, have ? "Profile: " + st.profiles[(size_t)st.profile] : std::string("Profile"), true,
                         !st.profiles.empty());
    for (int i = 0; i < (int)st.profiles.size() && i < kMaxProfilesInMenu; ++i) {
        MenuItem it = Item(kProfileBase + i, st.profiles[(size_t)i]);
        it.radio = true;
        it.checked = i == st.profile;
        prof.sub.push_back(it);
    }
    if (prof.sub.empty()) prof.sub.push_back(Item(okaytray::kMenuNone, "No profiles yet", false, false));
    m.push_back(prof);
    MenuItem out = Item(kIdOutput, st.outputOn ? "Virtual output: ON (click to turn off)" : "Virtual output: off (click to turn on)",
                        true, st.outputOn || st.outputAllowed);
    out.checked = st.outputOn;
    m.push_back(out);
    m.push_back(Item(kIdPanicInfo, "Panic hotkey Ctrl+Alt+Pause turns it off", false, false));
    MenuItem autostart = Item(kIdAutostart, "Start with Windows", true, st.autostartSupported);
    autostart.checked = st.autostart && st.autostartSupported;
    m.push_back(autostart);
    m.push_back(Item(kIdQuit, "Quit OkayInput", true));
    return m;
}

/// What a menu command asks the app to do.
struct Effect {
    bool show = false;          ///< bring the window back
    bool toggleOutput = false;  ///< turn virtual output on when off, off when on
    bool toggleAutostart = false;
    int selectProfile = -1;     ///< index into MenuState::profiles
    bool quit = false;
};
inline Effect EffectOf(int id) {
    Effect e;
    if (id >= kProfileBase && id < kProfileBase + kMaxProfilesInMenu) { e.selectProfile = id - kProfileBase; return e; }
    switch (id) {
        case kIdOpen:      e.show = true; break;
        case kIdOutput:    e.toggleOutput = true; break;
        case kIdAutostart: e.toggleAutostart = true; break;
        case kIdQuit:      e.quit = true; break;
        default:           break;   // kIdPanicInfo is greyed out: never chosen
    }
    return e;
}

/// The icon's tool tip: says plainly when remapping is active (plan section 11, "nothing hidden").
inline std::string TipText(bool outputOn, const std::string& profile) {
    if (!outputOn) return "OkayInput - virtual output off";
    std::string t = "OkayInput - virtual output ON";
    if (!profile.empty()) t += " (" + profile + ")";
    t += ". Ctrl+Alt+Pause turns it off";
    if (t.size() > 127) t.resize(127);   // szTip holds 128 UTF-16 units with the end
    return t;
}

enum class CloseAction { HideToTray, Quit };

/// The tray state machine. One per app; every call on the main thread.
class Controller {
public:
    Controller(TrayShell* shell, bool supported) : m_shell(shell), m_supported(supported && shell) {}

    bool Supported() const { return m_supported; }
    bool IconShown() const { return m_icon; }
    bool Hidden() const { return m_hidden; }
    bool HintShown() const { return m_hint; }

    /// Show the icon with this tip (at start, and when the output or the profile changes). False when the shell refused.
    bool Show(const std::string& tip) {
        if (!m_supported) return false;
        if (m_icon && tip == m_tip) return true;
        m_tip = tip;
        m_icon = m_icon ? (m_shell->SetTip(tip) || m_shell->AddIcon(tip)) : m_shell->AddIcon(tip);
        return m_icon;
    }
    /// The window's X: hide to the tray when the icon is there, else quit.
    CloseAction OnClose() {
        if (HideToTray()) return CloseAction::HideToTray;
        return CloseAction::Quit;
    }
    /// Hide the window (also `--tray` at start). False, and nothing hidden, without an icon.
    bool HideToTray() {
        if (!m_supported || !m_icon) return false;
        if (m_hidden) return true;
        m_shell->HideWindow();
        m_hidden = true;
        if (!m_hint) {
            m_shell->Balloon("OkayInput", "OkayInput is still running in the notification area by the clock. Right-click its "
                                          "icon for the menu; Quit there ends it.");
            m_hint = true;
        }
        return true;
    }
    void Restore() {
        m_hidden = false;
        if (m_supported) m_shell->ShowWindow();
    }
    Effect OnIconEvent(IconEvent ev, const MenuState& st) {
        Effect e;
        if (ev == IconEvent::Restore) e.show = true;
        else if (ev == IconEvent::ShowMenu && m_supported) {
            const std::vector<MenuItem> items = BuildMenu(st);
            const int id = m_shell->RunMenu(items);
            if (okaytray::HasEnabledId(items, id)) e = EffectOf(id);
        }
        if (e.show) Restore();
        return e;
    }
    Effect OnIconMessage(unsigned version, std::uint64_t wParam, std::int64_t lParam, const MenuState& st) {
        return OnIconEvent(okaytray::ClassifyIconMessage(okaytray::DecodeIconMessage(version, wParam, lParam).event, version), st);
    }
    /// Explorer restarted: add the icon again; when that fails while hidden, come back.
    void OnTaskbarCreated() {
        if (!m_supported) return;
        m_icon = m_shell->AddIcon(m_tip);
        if (!m_icon && m_hidden) Restore();
    }
    /// About once a second: the icon must still be there; if it is gone for good while hidden, the window comes back.
    bool Watchdog() {
        if (!m_supported || !m_icon) { if (m_hidden) { Restore(); return true; } return false; }
        if (m_shell->IconAlive()) return false;
        m_icon = m_shell->AddIcon(m_tip);
        if (!m_icon && m_hidden) { Restore(); return true; }
        return false;
    }
    void Shutdown() {
        if (m_icon) m_shell->RemoveIcon();
        m_icon = false;
    }

private:
    TrayShell* m_shell;
    bool m_supported;
    bool m_icon = false, m_hidden = false, m_hint = false;
    std::string m_tip;
};

} // namespace okay::inputapp::tray
