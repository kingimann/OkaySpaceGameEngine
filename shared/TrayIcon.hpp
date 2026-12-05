#pragma once
// A system-tray icon with a menu, the part every OkaySpace program with a tray icon shares (the launcher, OkayInput.exe):
// the menu's items, the icon's callback messages decoded, what a click means, the balloon's messages, and the shell
// interface the Win32 calls sit behind (shared/TrayWin32.cpp on Windows; fakes in tests). No window system in it, so it is
// tested on Linux (tests/test_launcher_tray.cpp, tests/test_launcher_notify.cpp, okayinputapp/tests/test_okayinput_app_tray.cpp).
// Each program keeps its own decisions next to it: the launcher in launcher/TrayLogic.hpp, OkayInput in
// okayinputapp/AppTray.hpp. Moved here from launcher/TrayLogic.hpp (OkayInput stage 7, docs/engine/input_plan.md section 8:
// "move the shared part to shared/ and reuse it"); the code is unchanged. Written from Microsoft's Shell_NotifyIcon /
// NOTIFYICONDATA documentation for the message values and the NOTIFYICON_VERSION_4 layout; no outside code.
#include <cstdint>
#include <string>
#include <vector>

namespace okaytray {

/// The id of no command: a submenu's title, and what RunMenu returns when nothing was chosen (TrackPopupMenu returns 0).
constexpr int kMenuNone = 0;

struct MenuItem {
    int id = kMenuNone;           // 0 for a submenu's title (and "nothing chosen")
    std::string label;
    bool separatorBefore = false;
    bool isDefault = false;       // drawn bold: what a click on the icon does
    bool enabled = true;
    bool checked = false;
    std::vector<MenuItem> sub;    // non-empty: this item opens a submenu
    bool radio = false;           // one of a group of choices (drawn with a round bullet when checked)
};

inline MenuItem Item(int id, const std::string& label, bool sepBefore = false, bool enabled = true) {
    MenuItem m; m.id = id; m.label = label; m.separatorBefore = sepBefore; m.enabled = enabled; return m;
}
/// Whether `id` is an enabled command somewhere in `items` (only those ids are acted on).
inline bool HasEnabledId(const std::vector<MenuItem>& items, int id) {
    if (id == kMenuNone) return false;
    for (const MenuItem& it : items) {
        if (!it.enabled) continue;
        if (it.id == id && it.sub.empty()) return true;
        if (HasEnabledId(it.sub, id)) return true;
    }
    return false;
}

// ---- Tray icon messages ---------------------------------------------------------------------------------------------
/// Messages the tray icon sends, from Microsoft's documentation: WM_CONTEXTMENU 0x007B, WM_MOUSEMOVE 0x0200,
/// WM_LBUTTONDOWN 0x0201, WM_LBUTTONUP 0x0202, WM_LBUTTONDBLCLK 0x0203, WM_RBUTTONDOWN 0x0204, WM_RBUTTONUP 0x0205,
/// NIN_SELECT = WM_USER 0x0400, NIN_KEYSELECT = WM_USER + 1.
constexpr unsigned kWmContextMenu = 0x007B, kWmMouseMove = 0x0200, kWmLButtonDown = 0x0201, kWmLButtonUp = 0x0202,
                   kWmLButtonDblClk = 0x0203, kWmRButtonDown = 0x0204, kWmRButtonUp = 0x0205;
constexpr unsigned kNinSelect = 0x0400, kNinKeySelect = 0x0401;
/// NIM_SETVERSION values: 0 = the old layout, 3 = NOTIFYICON_VERSION, 4 = NOTIFYICON_VERSION_4.
constexpr unsigned kIconVersionOld = 0, kIconVersion3 = 3, kIconVersion4 = 4;

/// The callback message's two parameters, decoded.
struct IconMsg {
    unsigned event = 0;    // the mouse / NIN_ message
    unsigned iconId = 0;   // our uID
    int x = 0, y = 0;      // the anchor point (version 4 only; else 0)
    bool hasPoint = false;
};
/// Version 4: LOWORD(lParam) is the event, HIWORD(lParam) the icon id, and wParam holds the anchor point (signed x in
/// the low word, signed y in the high word). Older versions: lParam is the event and wParam the icon id.
inline IconMsg DecodeIconMessage(unsigned version, uint64_t wParam, int64_t lParam) {
    IconMsg m;
    const uint32_t lp = (uint32_t)(uint64_t)lParam;
    if (version >= kIconVersion4) {
        m.event = lp & 0xFFFFu;
        m.iconId = (lp >> 16) & 0xFFFFu;
        m.x = (int)(int16_t)(uint16_t)(wParam & 0xFFFFu);
        m.y = (int)(int16_t)(uint16_t)((wParam >> 16) & 0xFFFFu);
        m.hasPoint = true;
    } else {
        m.event = lp & 0xFFFFu;   // the whole lParam is the message; it always fits a word
        m.iconId = (unsigned)(wParam & 0xFFFFFFFFu);
    }
    return m;
}
enum class IconEvent { None, Restore, ShowMenu };
/// Any left click (single or double) or Enter / Space on the icon restores; right-click (or the menu key) shows the
/// menu. Version 4 sends NIN_SELECT for a left click and WM_CONTEXTMENU for a right click, each after the raw button
/// messages, so only those count there (one action per click); older versions send the raw button messages.
inline IconEvent ClassifyIconMessage(unsigned ev, unsigned version) {
    if (version >= kIconVersion4) {
        switch (ev) {
            case kNinSelect: case kNinKeySelect: case kWmLButtonDblClk: return IconEvent::Restore;
            case kWmContextMenu:                                       return IconEvent::ShowMenu;
            default:                                                   return IconEvent::None;
        }
    }
    switch (ev) {
        case kWmLButtonUp: case kWmLButtonDblClk: case kNinSelect: case kNinKeySelect: return IconEvent::Restore;
        case kWmRButtonUp: case kWmContextMenu:                                       return IconEvent::ShowMenu;
        default:                                                                      return IconEvent::None;
    }
}

/// The notify-icon balloon's own messages (the launcher's desktop notifications, launcher/DesktopNotify.hpp), from
/// Microsoft's documentation: NIN_BALLOONSHOW = WM_USER + 2, NIN_BALLOONHIDE + 3, NIN_BALLOONTIMEOUT + 4,
/// NIN_BALLOONUSERCLICK + 5. Version 4 sends them in LOWORD(lParam) like the clicks (DecodeIconMessage).
constexpr unsigned kNinBalloonShow = 0x0402, kNinBalloonHide = 0x0403, kNinBalloonTimeout = 0x0404,
                   kNinBalloonUserClick = 0x0405;
enum class BalloonEvent { None, Shown, Closed, Clicked };
inline BalloonEvent ClassifyBalloonMessage(unsigned ev) {
    switch (ev) {
        case kNinBalloonShow:      return BalloonEvent::Shown;
        case kNinBalloonHide:
        case kNinBalloonTimeout:   return BalloonEvent::Closed;
        case kNinBalloonUserClick: return BalloonEvent::Clicked;
        default:                   return BalloonEvent::None;
    }
}

/// The Win32 side (shared/TrayWin32.cpp), or a fake.
class TrayShell {
public:
    virtual ~TrayShell() = default;
    virtual bool AddIcon(const std::string& tip) = 0;   // Shell_NotifyIconW(NIM_ADD); false = refused
    virtual void RemoveIcon() = 0;                      // Shell_NotifyIconW(NIM_DELETE)
    virtual bool IconAlive() = 0;                       // the icon is still in the tray (NIM_MODIFY succeeds)
    /// Change the icon's tool tip (OkayInput shows "virtual output ON" there). Adding again with the new tip does it: an
    /// icon that is already there is modified (NIM_MODIFY).
    virtual bool SetTip(const std::string& tip) { return AddIcon(tip); }
    virtual void HideWindow() = 0;                      // ShowWindow(SW_HIDE): off the task bar and Alt+Tab
    virtual void ShowWindow() = 0;                      // SW_SHOW, SW_RESTORE if minimized, SetForegroundWindow
    virtual int RunMenu(const std::vector<MenuItem>& items) = 0;   // TrackPopupMenu; the chosen id, kMenuNone if dismissed
    virtual void Balloon(const std::string& title, const std::string& text) = 0;   // NIF_INFO notification
    /// A desktop notification (the launcher's DesktopNotify.hpp): NIF_INFO with the app's own icon, NIIF_NOSOUND when
    /// `sound` is off. False = not shown (the caller falls back to the in-app toast).
    virtual bool Notify(const std::string& title, const std::string& text, bool sound) {
        (void)sound; Balloon(title, text); return true;
    }
};

} // namespace okaytray
