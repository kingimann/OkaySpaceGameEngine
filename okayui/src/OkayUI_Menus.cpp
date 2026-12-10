#include "OkayUI_ContextState.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "OkayUIInternal.hpp"
#include "okay/UI/OkayUI.hpp"
#include "okay/UI/OkayUICompat.hpp"
#include "okay/UI/OkayUIInternals.hpp"
#include "okay/UI/OkayUIPopupFit.hpp"

namespace OkayUI {
using namespace ui_core;

namespace { float g_popupRowH = 0.0f; }   // SetPopupRowHeight: a plain popup's row height in Dear ImGui's look; 0 = a text line and the item spacing
void SetPopupRowHeight(float px) { g_popupRowH = std::isfinite(px) && px > 0.0f ? std::min(px, 4096.0f) : 0.0f; }
float GetPopupRowHeight() { return g_popupRowH; }
namespace { float g_popupPadAsk = 0.0f; }  // SetPopupPadding: a plain popup's padding; 0 = 6 px (UI round 11, audit item 41)
void SetPopupPadding(float px) { g_popupPadAsk = std::isfinite(px) && px > 0.0f ? std::min(px, 40.0f) : 0.0f; }
float GetPopupPadding() { return popfit::Padding(g_popupPadAsk); }

Vec2 GetMousePosOnOpeningCurrentPopup() {
    if (g_popupTop > 0) { const PopupSlot* p = popupSlot(g_popupStack[g_popupTop - 1].id, false); if (p) return Vec2{p->x, p->y}; }
    return Vec2{g_in.mouseX, g_in.mouseY};
}
bool AnyPopupOpen() { for (const PopupSlot& p : g_popups) if (p.used && p.open) return true; return false; }
void ClosePopupToLevel(int level, bool) { if (level <= 0) for (PopupSlot& p : g_popups) p.open = false; else if (level == 1) for (PopupSlot& p : g_popups) if (p.open && !p.modal) p.open = false; }
int ListOpenPopups(PopupSlotInfo* out, int cap) {
    int n = 0;
    for (const PopupSlot& p : g_popups) {
        if (!p.used || !p.open || n >= cap) continue;
        PopupSlotInfo& o = out[n++];
        o.id = (unsigned)p.id; o.pos = Vec2{p.x, p.y}; o.modal = p.modal;
        std::snprintf(o.name, sizeof o.name, "%s", p.name); o.openedFrame = p.opened; o.drawnFrame = p.drawn;
        o.size = Vec2{p.w > 0.0f ? p.w : 200.0f, *floatState(p.id ^ 0x9090, rowH() * 3.0f) + 12.0f};
    }
    return n;
}
bool ClosePopup(const char* name) {
    if (!name) return false;
    PopupSlot* p = popupSlot(hashLabel(name), false);
    if (!p || !p->open) return false;
    p->open = false;
    return true;
}
bool ClosePopupById(unsigned id) {
    PopupSlot* p = popupSlot((int)id, false);
    if (!p || !p->open) return false;
    p->open = false;
    return true;
}
int CurrentPopupDepth() { return g_popupTop; }
WindowRef* GetTopMostPopupModal() {
    static WindowRef ref;
    for (const PopupSlot& p : g_popups) if (p.used && p.open && p.modal) { ref = WindowRef(); ref.ID = (unsigned)p.id; ref.Pos = Vec2{p.x, p.y}; ref.Size = Vec2{p.w, 0.0f}; ref.Active = ref.WasActive = true; ref.RootWindow = &ref; return &ref; }
    return nullptr;
}
namespace { bool g_barReserved = false; LayoutState g_barSavedLay; }   // a Window_MenuBar row in use: the layout to give back at EndMenuBar
// The bottom of a menu bar drawn at the top of the display (this frame, and last frame's, which is what a combo's list uses): a list
// opened above its box stays under it, as Dear ImGui keeps popups in the work area under the main menu bar.
namespace { float g_topBarNow = 0.0f, g_topBarPrev = 0.0f; }
void ui_core::menuBarReset(bool newFrame) {
    g_barReserved = false;
    g_topBarPrev = newFrame ? g_topBarNow : 0.0f; g_topBarNow = 0.0f;
}

// The menu bars' buttons, as drawn this frame and last frame, so a bar behaves as one control (standard menu-bar behaviour): while one
// of its menus is open, moving the pointer onto another of its buttons switches to that menu without a click; Left / Right in an open menu
// (with no sub-menu taking the key) go to the neighbouring menu; a tap of Alt alone opens the first menu of the first bar, keyboard-ready.
namespace {
struct BarBtn { unsigned bar; int id; float x, y, w, h; bool open; };
constexpr int kBarBtnMax = 48;
struct BarMem { BarBtn b[kBarBtnMax]; int n = 0; };
BarMem g_barPrev, g_barNow;
unsigned long long g_barFrame = ~0ull;
unsigned g_curBar = 0;                 // the bar being drawn (from its place on screen)
bool g_altAlone = false;               // Alt went down and nothing else happened since
int g_barOpenReq = 0;                  // a menu to open when its button is drawn (Alt, Left / Right)
int g_barKbOpen = 0;                   // that menu was opened from the keyboard: highlight its first row
unsigned long long g_barKeyFrame = ~0ull;   // the frame Left / Right last switched menus (one switch per key press)
void barFrame() {
    if (g_barFrame == g_frameCount) return;
    g_barFrame = g_frameCount;
    g_barPrev = g_barNow; g_barNow.n = 0;
}
const BarBtn* barPrevOpen(unsigned bar) {
    for (int i = 0; i < g_barPrev.n; ++i) if (g_barPrev.b[i].bar == bar && g_barPrev.b[i].open) return &g_barPrev.b[i];
    return nullptr;
}
// The neighbour of menu `id` on its bar (last frame's order), `dir` -1 or +1, wrapping round.
int barNeighbour(unsigned bar, int id, int dir) {
    int idx[kBarBtnMax]; int n = 0, at = -1;
    for (int i = 0; i < g_barPrev.n; ++i) if (g_barPrev.b[i].bar == bar) { if (g_barPrev.b[i].id == id) at = n; idx[n++] = i; }
    if (at < 0 || n < 2) return 0;
    return g_barPrev.b[idx[(at + dir + n) % n]].id;
}
}
bool BeginMenuBar() {
    if (!g_lay.active) return false;
    const float h = rowH();
    float x, y, bw = fullW();
    if (g_we.open && g_we.menuBarH > 0.0f && g_childTop == 0 && g_popupTop == 0 && !g_barReserved) {
        // the window kept a row for its menu bar: draw it there, wherever the window's cursor is, and lay the bar's items out on it
        g_barSavedLay = g_lay; g_barReserved = true;
        x = g_we.x; y = g_we.y + g_we.titleH; bw = g_we.w;
        g_lay.cx = x; g_lay.cy = y; g_lay.pendingSameLine = false; g_lay.hasLineTop = false;
        g_lay.prevX = x; g_lay.prevY = y; g_lay.prevW = 0.0f; g_lay.prevH = h;
        g_lay.ox = x; g_lay.bottom = y + h;
    } else {
        place(bw, h, x, y);
    }
    barFrame();
    {   // the bar's id from where it is drawn; a far-away place (a hidden window lays out at 1e30) is clamped first, because
        // turning a float larger than any int into an int is undefined (UBSan: "1e+30 is outside the range of ... 'int'")
        const auto cell = [](float v) { return (unsigned)(int)std::floor(std::fmax(-1.0e9f, std::fmin(1.0e9f, v))); };
        g_curBar = (cell(x) * 73856093u) ^ (cell(y) * 19349663u) ^ 0x6ba5u;
    }
    {   // Alt tapped alone: open the first menu of the first bar (Windows' menu key); Alt again or Escape closes it
        bool other = g_pressed || g_rPressed || g_mPressed || g_in.wheel != 0.0f || g_in.mouseDown || g_in.ctrl || g_in.shift
                  || g_in.enter || g_in.escape || g_in.up || g_in.down || g_in.left || g_in.right || g_in.backspace || g_in.del || (g_in.text && *g_in.text);
        for (int k = 1; k < KeyId_COUNT && !other; ++k) if (k != KeyId_Alt && k != KeyId_RightAlt && k != KeyId_ModAlt && IsKeyDown((KeyId)k)) other = true;   // any other key held with it: a chord
        if (IsKeyPressed(KeyId_Alt, false) || IsKeyPressed(KeyId_RightAlt, false)) g_altAlone = !other;
        else if (other) g_altAlone = false;
        if (g_altAlone && !IsKeyDown(KeyId_Alt) && !IsKeyDown(KeyId_RightAlt) && (IsKeyReleased(KeyId_Alt) || IsKeyReleased(KeyId_RightAlt))) {
            g_altAlone = false;
            const bool firstBar = g_barNow.n == 0;
            if (firstBar && g_popupTop == 0) {
                if (const BarBtn* o = barPrevOpen(g_curBar)) *openState(o->id, false) = false;   // a bar menu is open: Alt closes it
                else for (int i = 0; i < g_barPrev.n; ++i) if (g_barPrev.b[i].bar == g_curBar) { g_barOpenReq = g_barKbOpen = g_barPrev.b[i].id; break; }
            }
        }
    }
    if (colorIsSet(Col_MenuBarBg)) quad(x, y, bw, h, pick(Col_MenuBarBg, g_theme.track));
    quad(x, y + h - 1.0f, bw, 1.0f, g_theme.border);   // a hairline under the bar
    g_inMenuBar = true; g_barX = x; g_barY = y; g_barH = h;
    if (g_popupTop == 0 && y < 2.0f * h && y + h > g_topBarNow) g_topBarNow = y + h;   // a bar at the top of the display (see g_topBarPrev)
    return true;
}

void EndMenuBar() {
    g_inMenuBar = false;
    if (g_barReserved) { g_barReserved = false; g_lay = g_barSavedLay; }
}


namespace {
// The height of the open list's rows.
float menuRowH() { return g_curMenu.rowH > 0.0f ? g_curMenu.rowH : rowH(); }
// The open list starts at `y` (level with its row, or under its bar button). Moved up when last frame's height would run past the
// display's bottom (Input::displayH), as Dear ImGui keeps a menu inside its viewport; taller than the display, it starts at the top
// and scrolls. Sets itemStartY (the visible top), virtTop and itemY (row 0, scroll included).
void menuBodyBegin();
void popupScrollBar(float px, float py, float w, float boxH, float padY, float contentH, float scroll);   // below: a tall popup's bar
void menuListBegin(int id, float y, bool nested) {
    // As wide as last frame's widest row or widget (Dear ImGui fits a menu to its content); kept inside the display.
    float* wide = floatState(id ^ 0x6d1c0d, 0.0f);
    g_curMenu.widthSlot = wide; g_curMenu.wantW = 0.0f;
    if (*wide > g_curMenu.w) {
        g_curMenu.w = *wide;
        if (nested && g_curMenu.leftward) g_curMenu.x = std::max(0.0f, g_curMenu.anchorR - g_curMenu.w);   // a list on the left keeps its right edge
        else if (nested && g_dispW > 0.0f && g_curMenu.x + g_curMenu.w > g_dispW) {   // grown past the edge: to the left of its parent list
            g_curMenu.x = std::max(0.0f, g_curMenu.parentX0 - g_curMenu.w); g_curMenu.leftward = true; g_curMenu.anchorR = g_curMenu.x + g_curMenu.w;
        }
    }
    // A menu bar's list stays inside the display: a bar button near the right edge (a window's menu bar at the right of the editor)
    // opened a 180 px list that ran past the edge, because only a list wider than 180 px was moved in.
    if (!nested && g_dispW > 0.0f && g_curMenu.x + g_curMenu.w > g_dispW) g_curMenu.x = std::max(0.0f, g_dispW - g_curMenu.w);
    float* full = floatState(id ^ 0x6d1a0b, 0.0f);
    float* scroll = floatState(id ^ 0x6d1b0c, 0.0f);
    g_curMenu.heightSlot = full; g_curMenu.scrollSlot = scroll;
    g_curMenu.clipY0 = g_curMenu.clipY1 = 0.0f;
    g_curMenu.barRoom = 0.0f;
    float top = y, off = 0.0f;
    // A menu bar's list that is taller than the room under the bar (the editor's File menu at 150% in a 1280 x 800 window, UI round 8)
    // stays under the bar and scrolls in that room, as a combo's list does (round 9), instead of being pushed up over the bar and its
    // own button. A sub-menu is moved up to fit; taller than the display, it used to take the whole display, its first line against the
    // display's top and its last against the bottom, with no bar to say it scrolls (the editor's Edit > Appearance at 150%). Now (UI
    // round 10, audit item 38) its box keeps 8 px clear of the top and the bottom, as a tall plain popup does (round 9), and shows a thin
    // scroll bar in 10 px of its own at the right (okay/UI/OkayUIPopupFit.hpp FitTallPopup). A sub-menu that fits is not touched.
    const bool underBar = !nested && y > 0.0f && g_dispH - y > menuRowH() * 3.0f;
    const float edge = nested ? 12.0f : 0.0f;   // the rows 12 px from the edges: the box (4 px past them) 8 px clear
    const popfit::TallBox tall = popfit::FitTallPopup(top, *full, 0.0f, g_dispH, edge);
    const bool subTall = nested && tall.scrolls;
    const float bandTop = underBar ? y : subTall ? tall.y : 0.0f, bandBottom = subTall ? tall.y + tall.contentH : g_dispH, band = bandBottom - bandTop;
    if (g_dispH > 0.0f && *full > 0.0f) {
        if (*full > g_dispH || subTall || (underBar && *full > band)) {   // does not fit: the band it may use, scrolled
            top = bandTop;
            g_curMenu.clipY0 = bandTop; g_curMenu.clipY1 = bandBottom;
            if (subTall) {   // the bar's own room: the list grows 10 px, on the side away from the row it was opened from
                g_curMenu.barRoom = 10.0f;
                g_curMenu.w += g_curMenu.barRoom;
                if (g_curMenu.leftward) g_curMenu.x = std::max(0.0f, g_curMenu.anchorR - g_curMenu.w);
                else if (g_dispW > 0.0f && g_curMenu.x + g_curMenu.w > g_dispW) g_curMenu.x = std::max(0.0f, g_dispW - g_curMenu.w);
            }
            const float maxOff = *full - band, rh = menuRowH();
            *scroll = std::clamp(*scroll, 0.0f, maxOff);
            off = *scroll >= maxOff ? maxOff : std::floor(*scroll / rh + 0.5f) * rh;   // whole rows (the last step shows the end)
            off = std::min(off, maxOff);
        } else {
            if (top + *full > g_dispH) top = g_dispH - *full;
            *scroll = 0.0f;
        }
    } else *scroll = 0.0f;
    g_curMenu.itemStartY = top; g_curMenu.virtTop = top - off; g_curMenu.itemY = top - off;
    // The list's popover box, from last frame's height (the first frame of a new list has none: its rows paint their own
    // background, as before).
    g_curMenu.boxed = *full > 0.0f;
    if (g_curMenu.boxed) {
        const bool wasOverlay = g_toOverlay;
        g_toOverlay = true;
        // A sub-menu opened from a row of a popup whose content scrolls (round 9): the popup's box clip is still on here, and it cut this
        // list's box away (its rows were drawn with nothing behind them). The box is drawn unclipped; the popup's clip comes back after.
        // The same for a sub-menu opened from a row of a sub-menu that scrolls (round 10): that list's body is cut to its band.
        const bool inScrolledPopup = nested && g_popupTop > 0 && ((g_popupStack[g_popupTop - 1].scrolls && !g_popupStack[g_popupTop - 1].menu) ||
                                                                  (g_menuDepth > 0 && g_menuStack[g_menuDepth - 1].clipY1 > g_menuStack[g_menuDepth - 1].clipY0));
        if (inScrolledPopup) overlayClipOff();
        const float bh = g_curMenu.clipY1 > g_curMenu.clipY0 ? g_curMenu.clipY1 - g_curMenu.clipY0 : *full;
        popoverBox(g_curMenu.x, top - 4.0f, g_curMenu.w, bh + 8.0f, pick(Col_PopupBg, g_theme.overlay));
        if (g_curMenu.clipY1 > g_curMenu.clipY0 && (underBar || subTall)) popupScrollBar(g_curMenu.x, top - 4.0f, g_curMenu.w, bh, 4.0f, *full, off);   // where the rows are
        if (inScrolledPopup) overlayClipToStack();
        g_toOverlay = wasOverlay;
    }
    menuBodyBegin();
}
// The open list's body: a popup-window layout at the list (Dear ImGui's menus are popup windows), so any widget drawn between BeginMenu and
// EndMenu is laid out in the list, below the rows before it, drawn on top, unclipped by the window under it, and takes the pointer by the
// popup rules. Its rows keep their own cursor (itemY); menuRowSync keeps the two in step.
void menuBodyBegin() {
    g_curMenu.body = false;
    if (g_popupTop >= kPopupStackMax) return;
    PopupCtx& c = g_popupStack[g_popupTop++];
    c = PopupCtx{};
    c.lay = g_lay; c.id = g_curMenu.menuId; c.x = g_curMenu.x; c.y = g_curMenu.itemStartY; c.w = g_curMenu.w;
    c.hSlot = g_curMenu.heightSlot; c.wSlot = g_curMenu.widthSlot; c.padX = g_curMenu.textInset; c.padY = 0.0f; c.exact = false;
    c.menu = true; c.wasOverlay = g_toOverlay; c.childTop = g_childTop;
    c.clipBase = g_clipBase; g_clipBase = g_clipTop; overlayClipOff();
    g_toOverlay = true;
    g_curMenu.body = true;
    const float ox = g_curMenu.x + g_curMenu.textInset;
    g_lay.active = true;
    g_lay.ox = ox; g_lay.oy = g_curMenu.itemY;
    g_lay.winX = g_curMenu.x; g_lay.winY = g_curMenu.itemStartY; g_lay.winW = g_curMenu.w;
    g_lay.winH = g_curMenu.heightSlot ? *g_curMenu.heightSlot : 0.0f; g_lay.baseX = g_curMenu.x; g_lay.baseY = g_curMenu.itemStartY;
    g_lay.cx = ox; g_lay.cy = g_curMenu.itemY;
    g_lay.contentW = g_curMenu.w - 2.0f * g_curMenu.textInset - g_curMenu.barRoom;
    g_lay.indent = 0.0f; g_lay.seed = g_curMenu.menuId;
    g_lay.pendingSameLine = false; g_lay.hasLineTop = false;
    // GetItemRect right after BeginMenu is the menu's row (or bar button), as in Dear ImGui
    g_lay.prevX = g_curMenu.bx; g_lay.prevY = g_curMenu.by; g_lay.prevW = g_curMenu.bw; g_lay.prevH = g_curMenu.bh;
    g_lay.maxRight = g_curMenu.x;
    if (g_dispH > 0.0f) g_lay.bottom = g_dispH;   // a menu reaches down to the display's bottom at most
    // A list that scrolls: the widgets in it (not only its rows, which are drawn whole or not at all) are cut to the band it shows, so a
    // scrolled-away widget is not drawn over the menu bar or in the margin above and below the list (round 10). menuBodyEnd pops it.
    if (g_curMenu.clipY1 > g_curMenu.clipY0) PushClipRect(g_curMenu.x, g_curMenu.clipY0, g_curMenu.w, g_curMenu.clipY1 - g_curMenu.clipY0);
}
// The body ends (EndMenu): the list's height and width for next frame take in the widgets, the layout of what the menu was opened from
// comes back.
void menuBodyEnd() {
    if (!g_curMenu.body || g_popupTop <= 0 || !g_popupStack[g_popupTop - 1].menu) return;
    g_curMenu.itemY = std::max(g_curMenu.itemY, g_lay.cy - g_lay.spacingY * 0.5f);   // widgets after the last row
    const float wide = std::max(g_curMenu.wantW, g_lay.maxRight > g_curMenu.x ? g_lay.maxRight - g_curMenu.x + g_curMenu.textInset : 0.0f);
    if (g_curMenu.widthSlot) *g_curMenu.widthSlot = wide;
    PopupCtx& c = g_popupStack[--g_popupTop];
    while (g_clipTop > g_clipBase) PopClipRect();   // a child left open inside the list
    g_clipBase = c.clipBase;
    g_toOverlay = c.wasOverlay;
    if (g_popupTop > 0) overlayClipToStack(); else overlayClipOff();
    g_lay = c.lay;
    g_curMenu.body = false;
}
// A row of the list (MenuItem, a sub-menu's row, a menu separator) is about to take the row cursor: it goes under any widget drawn since
// the last row. `after` (once the row is placed): the widgets that follow go under it.
void menuRowSync(bool after) {
    if (!g_curMenu.body) return;
    if (!after) { g_curMenu.itemY = std::max(g_curMenu.itemY, g_lay.cy - g_lay.spacingY * 0.5f); return; }
    g_lay.cy = g_curMenu.itemY; g_lay.cx = g_lay.ox; g_lay.pendingSameLine = false; g_lay.hasLineTop = false;
}
// The width a row of the list needs: its label, a gap and its shortcut, the arrow of a sub-menu, the insets.
void menuRowWant(const char* label, const char* shortcut, bool arrow) {
    float w = g_curMenu.textInset * 2.0f + (label ? visW(label) : 0.0f);
    if (shortcut && shortcut[0]) w += labelW(shortcut) + 24.0f;
    if (arrow) w += 20.0f;
    if (w > g_curMenu.wantW) g_curMenu.wantW = w;
}
// Close every menu of the open chain (and the popup a chain opened from a popup's row started from), as picking an item does.
void closeMenuChain() {
    *openState(g_curMenu.menuId, false) = false;
    for (int i = 0; i < g_menuDepth; ++i) *openState(g_menuStack[i].menuId, false) = false;
    for (int i = 0; i < g_menuDepth; ++i)
        if (g_menuStack[i].popupId != 0) { if (PopupSlot* ps = popupSlot(g_menuStack[i].popupId, false)) ps->open = false; }
}
// A row of the open list: a soft rounded highlight inset from the box's edges (or, in an unboxed first frame, the row's own
// background with the highlight on it).
void menuRowBg(float x, float y, float w, float h, bool lit) {
    if (!g_curMenu.boxed) quad(x, y, w, h, pick(Col_PopupBg, g_theme.overlay));
    if (lit) rrect(x + 4.0f, y + 1.0f, w - 8.0f, h - 2.0f, g_theme.radiusSmall, pick(Col_HeaderHovered, g_theme.bgHover));
}
// Is a row at (y, h) of the open list inside its visible band? (always, unless the list scrolls)
bool menuRowShown(float y, float h) {
    if (g_curMenu.clipY1 <= g_curMenu.clipY0) return true;
    return y >= g_curMenu.clipY0 - 0.5f && y + h <= g_curMenu.clipY1 + 0.5f;
}
// The keyboard highlight is on a row outside the band: scroll it into view next frame.
void menuRowReveal(float y, float h) {
    if (g_curMenu.clipY1 <= g_curMenu.clipY0 || !g_curMenu.scrollSlot) return;
    const float rowTop = y - g_curMenu.virtTop;
    if (y < g_curMenu.clipY0) *g_curMenu.scrollSlot = rowTop;
    else if (y + h > g_curMenu.clipY1) *g_curMenu.scrollSlot = rowTop + h - (g_curMenu.clipY1 - g_curMenu.clipY0);
}
// Per-menu keyboard handling at the start of its item list. Only the innermost open menu reacts (the one with no open child).
void menuKeysBegin(int menuId, bool nestedMenu) {
    MenuKb* kb = kbSlot(menuId);
    kb->childOpen = kb->childOpenNext; kb->childOpenNext = false;
    g_curMenu.kb = kb; g_curMenu.n = 0; g_curMenu.mask = 0; g_curMenu.activate = false;
    kb->keyMoved = false;
    if (kb->childOpen) return;
    const int cnt = kb->count;
    auto enabledAt = [&](int i) { return i >= 0 && i < cnt && i < 64 && ((kb->mask >> i) & 1ull); };
    if ((g_in.down || g_in.up) && cnt > 0) {
        kb->keyMoved = true;
        int i = kb->idx;
        for (int step = 0; step < cnt; ++step) {
            i = g_in.down ? (i < 0 ? 0 : (i + 1) % cnt) : (i <= 0 ? cnt - 1 : i - 1);
            if (enabledAt(i)) { kb->idx = i; break; }
        }
    }
    if (g_in.enter && enabledAt(kb->idx)) g_curMenu.activate = true;
    // Escape (as an edge, or as the held key a host passes while no field types) closes the innermost list.
    if (((g_in.escape || IsKeyPressed(KeyId_Escape, false)) && !g_escapeUsed) || (nestedMenu && g_in.left)) {
        *openState(menuId, false) = false;
        if (!(nestedMenu && g_in.left)) g_escapeUsed = true;
    }
}
}

namespace { bool popupRow(const char* label, const char* shortcut, bool selected, bool enabled, bool lit, bool arrow, float& x, float& y, float& w, float& h); }
namespace {
// Where sub-menu `id`'s list goes, beside its own parent list [parentX0, parentX1) (popfit::PlaceSubMenu). It used to go beside the
// whole chain, so a third list that did not fit on the right went to the left of the FIRST list, far from its row and over the panel
// under the menu (owner's report 2026-12-10). It is placed at last frame's width (a list fitted to its content is often wider than
// the 180 px it starts at), so the side is chosen for the width it will have.
void placeSubList(int id, float parentX0, float parentX1) {
    CurMenu& m = g_curMenu;
    m.w = std::max(m.w, *floatState(id ^ 0x6d1c0d, 0.0f));
    const popfit::SubSide side = popfit::PlaceSubMenu(parentX0, parentX1, m.w, g_dispW, m.leftward);
    m.x = side.x; m.leftward = side.leftward;
    m.parentX0 = parentX0; m.anchorR = m.x + m.w;
}
// A list's rows (MenuItem, a sub-menu's row) take the pointer only where no deeper list of the chain lies on them: a list flipped to the
// left of its parent can lie on an older list (a third list on the first), whose rows are under it.
bool coveredByDeeperList() {
    for (int i = 0; i < g_popPrevN; ++i) {
        const PopRect& r = g_popPrev[i];
        if (r.depth > g_popupTop && pointIn(g_in.mouseX, g_in.mouseY, r.x, r.y, r.w, r.h)) return true;
    }
    return false;
}
bool menuHit(float x, float y, float w, float h) { return hitOverlay(x, y, w, h) && !coveredByDeeperList(); }
// A sub-menu's list begins: the overlay triangles from here on (to its EndMenu) are raised over the later rows of `raiseI0`'s owner.
void noteSubListStart(int& raiseI0) { if (raiseI0 < 0) raiseI0 = g_oni; }
}
bool BeginMenu(const char* label) {
    if (g_lay.active && !g_curMenu.active && !g_inMenuBar && label && g_popupTop > 0 && !g_framedWidgets) {   // a submenu of a plain popup: expands in place, indented
        if (!TreeNode(label)) return false;
        ++g_popupSubOpen;
        return true;
    }
    // With StyleVar_FramedWidgets (Dear ImGui's look): a sub-menu row inside a popup (a context menu) that opens a list to its right.
    if (g_lay.active && !g_curMenu.active && g_popupTop > 0 && label) {
        if (g_menuDepth >= 4) return false;
        const int id = hashLabel(label) ^ 0x7e11;
        bool* open = openState(id, false);
        float x, y, w, h;
        const bool ih = popupRow(label, nullptr, false, true, *open, true, x, y, w, h);
        g_lastId = id;
        if (ih) { g_hot = id; *open = true; }   // hovering the row opens its list
        // the popup's rows scroll under a still pointer (the wheel, round 9): a list opened from a row that moved away closes, as moving
        // the pointer off the row would close it
        else if (*open && g_in.wheel != 0.0f && g_popupStack[g_popupTop - 1].scrolls) *open = false;
        if (!*open) return false;
        CurMenu from;                           // the popup's row: an inactive menu the sub-menu returns to
        from.popupId = g_popupStack[g_popupTop - 1].id;
        from.bx = x; from.by = y; from.bw = w; from.bh = h;
        g_menuStack[g_menuDepth++] = from;
        g_curMenu = CurMenu();
        g_curMenu.active = true; g_curMenu.menuId = id;
        g_curMenu.w = g_popupW > 0.0f ? g_popupW : 180.0f;
        {   // beside the popup's box (its row is inset from the box's edges)
            const PopupCtx& pc = g_popupStack[g_popupTop - 1];
            placeSubList(id, pc.x, pc.x + pc.w);
        }
        noteSubListStart(g_popupStack[g_popupTop - 1].raiseI0);
        g_curMenu.bx = x; g_curMenu.by = y; g_curMenu.bw = w; g_curMenu.bh = h;
        g_curMenu.fromPopup = true;
        g_curMenu.rowH = h;   // the popup's own row height (a text line and the item spacing)
        g_curMenu.textInset = (g_popupPadX >= 0.0f ? g_popupPadX : g_lay.spacingX * 0.5f + 4.0f);
        menuListBegin(id, y, true);
        menuKeysBegin(id, true);
        return true;
    }
    if (g_lay.active && g_curMenu.active && label) {   // a sub-menu: a row of the open menu that opens a list to its right
        if (g_menuDepth >= 4) return false;
        const int id = hashLabel(label) ^ g_curMenu.menuId ^ 0x5bu;
        bool* open = openState(id, false);
        menuRowSync(false);
        menuRowWant(label, nullptr, true);
        const float h = menuRowH(), s = g_theme.textScale;
        const float x = g_curMenu.x, w = g_curMenu.w - g_curMenu.barRoom, y = g_curMenu.itemY;
        g_curMenu.itemY += h;
        menuRowSync(true);
        g_lay.prevX = x; g_lay.prevY = y; g_lay.prevW = w; g_lay.prevH = h; g_lastId = id; g_prevInOverlay = true;
        const bool shown = menuRowShown(y, h);
        const bool ih = shown && menuHit(x, y, w, h);
        const int ord = g_curMenu.n++;
        if (ord < 64) g_curMenu.mask |= 1ull << ord;
        MenuKb* pk = g_curMenu.kb;
        if (ih) { g_hot = id; *open = true; if (pk) pk->idx = ord; }          // hovering the row opens it (and highlights it)
        const bool ksel = pk && pk->idx == ord && !pk->childOpen;
        if (ksel && !shown && pk->keyMoved) menuRowReveal(y, h);
        if (ksel && (g_in.right || g_curMenu.activate)) *open = true;          // Right or Enter on the highlighted row opens it
        if (shown) {
            const bool wasOverlay = g_toOverlay;   // inside a popup (a context menu's sub-menu) the popup's later rows stay on top too
            g_toOverlay = true;
            const float ty = y + (h - textH()) * 0.5f;
            menuRowBg(x, y, w, h, ih || *open || ksel);
            drawText(x + g_curMenu.textInset, ty, label, s, g_theme.text);
            if (g_curMenu.fromPopup) {   // Dear ImGui's arrow, as on the popup's own sub-menu rows
                const float th = textH(), cx = x + w - g_curMenu.textInset - th * 0.5f, cy = ty + th * 0.5f;
                chevronDir(cx, cy, std::min(8.0f, th * 0.5f), 0, pick(Col_TextDisabled, g_theme.textDim));
            } else chevron(x + w - 16.0f, y + h * 0.5f, 7.0f, false, pick(Col_TextDisabled, g_theme.textDim));
            g_toOverlay = wasOverlay;
        }
        if (!*open) { kbSlot(id)->idx = -1; return false; }
        if (pk) pk->childOpenNext = true;
        const float parentX0 = g_curMenu.x, parentX1 = g_curMenu.x + g_curMenu.w;   // the list this row is in
        noteSubListStart(g_curMenu.raiseI0);
        g_menuStack[g_menuDepth++] = g_curMenu;
        g_curMenu.menuId = id;
        g_curMenu.raiseI0 = g_curMenu.raiseI1 = -1;   // (the parent's; this list's own start from none)
        g_curMenu.w = (g_curMenu.fromPopup && g_popupW > 0.0f) ? g_popupW : 180.0f;
        placeSubList(id, parentX0, parentX1);   // beside its own parent list
        g_curMenu.bx = x; g_curMenu.by = y; g_curMenu.bw = w; g_curMenu.bh = h;
        g_curMenu.subX = g_curMenu.subY = g_curMenu.subW = g_curMenu.subH = 0.0f;
        g_curMenu.body = false; g_curMenu.widthSlot = nullptr; g_curMenu.wantW = 0.0f;
        menuListBegin(id, y, true);
        menuKeysBegin(id, true);
        return true;
    }
    if (!g_lay.active || !g_inMenuBar) return false;
    const int id = hashLabel(label);
    bool* open = openState(id, false);
    const float h = g_barH, s = g_theme.textScale;
    const float bw = visW(label) + 16.0f;
    const float x = g_barX, y = g_barY;
    g_barX += bw;   // advance the bar cursor for the next menu
    g_lay.prevX = x; g_lay.prevY = y; g_lay.prevW = bw; g_lay.prevH = h; g_lay.pendingSameLine = false;   // SameLine after a menu continues after it

    const bool inside = hit(x, y, bw, h);
    g_lastId = id; if (inside) g_hot = id;
    barFrame();
    {   // the bar as one control: hovering another button while a menu of this bar is open switches to it
        const BarBtn* was = barPrevOpen(g_curBar);
        if (inside && !*open && was && was->id != id) *open = true;
        if (*open && !inside) {   // this menu is open and the pointer moved onto another button of the bar: it closes
            for (int i = 0; i < g_barPrev.n; ++i) {
                const BarBtn& o = g_barPrev.b[i];
                if (o.bar == g_curBar && o.id != id && pointIn(g_in.mouseX, g_in.mouseY, o.x, o.y, o.w, o.h) && (g_mouseDX != 0.0f || g_mouseDY != 0.0f)) { *open = false; break; }
            }
        }
        if (g_barOpenReq == id) { g_barOpenReq = 0; *open = true; }
    }
    if (g_active == id) { if (g_released) { if (inside) *open = !*open; g_active = 0; } }
    else if (inside && g_pressed) g_active = id;
    if (g_barNow.n < kBarBtnMax) g_barNow.b[g_barNow.n++] = BarBtn{g_curBar, id, x, y, bw, h, *open};
    {   // a soft rounded chip under the pointer or while its menu is open
        unsigned char tmp[4];
        const float over = anim(id, 0, *open || inside);
        if (over > 0.0f) rrect(x + 2.0f, y + 3.0f, bw - 4.0f, h - 6.0f, g_theme.radiusSmall, withAlpha(g_theme.bgHover, over, tmp));
    }
    drawText(x + 8.0f, y + (h - textH()) * 0.5f, VisLabel(label).b, s, g_theme.text);

    if (*open) {
        g_curMenu = CurMenu();
        g_curMenu.active = true; g_curMenu.menuId = id;
        g_curMenu.x = x; g_curMenu.w = 180.0f;
        g_curMenu.bx = x; g_curMenu.by = y; g_curMenu.bw = bw; g_curMenu.bh = h;
        if (g_barKbOpen == id) { g_barKbOpen = 0; kbSlot(id)->idx = 0; }   // opened from the keyboard: its first row is highlighted
        menuListBegin(id, y + h, false);
        menuKeysBegin(id, false);
    } else kbSlot(id)->idx = -1;
    return *open;
}

namespace {
// A menu row inside a popup body (a context menu), Dear ImGui's way: the item is one text line in the popup's layout and its highlight
// reaches half the item spacing past it on each side, so consecutive rows touch. The label starts at the row; a shortcut is right-aligned
// and dim; a checked item has a tick at the right end; a disabled one is dim and takes no clicks. `arrow` draws a sub-menu's arrow.
// With SetPopupRowHeight (UI round 9, audit item 29) the row is that tall (never shorter than before) and its text is centred in it.
// Returns whether the row is under the pointer; (x, y, w, h) is the highlight rectangle.
bool popupRow(const char* label, const char* shortcut, bool selected, bool enabled, bool lit, bool arrow, float& x, float& y, float& w, float& h) {
    const float s = g_theme.textScale, th = textH();
    const float rh = popfit::RowHeight(g_popupRowH, th, g_lay.spacingY);   // the row, highlight included
    const bool taller = rh > th + g_lay.spacingY;                           // (not: every number exactly as before)
    float ix, iy; w = fullW(); place(w, taller ? rh - g_lay.spacingY : th, ix, iy);
    x = ix - g_lay.spacingX * 0.5f; y = iy - g_lay.spacingY * 0.5f; w += g_lay.spacingX; h = taller ? rh : th + g_lay.spacingY;
    if (taller) iy = y + std::floor((h - th) * 0.5f + 0.5f);               // the text line, centred in the row
    const bool ih = enabled && hit(x, y, w, h);
    g_lay.prevX = x; g_lay.prevY = y; g_lay.prevW = w; g_lay.prevH = h;
    {   // the row's real need (label, a gap and the shortcut, the tick or arrow): the popup grows to it, so a long row keeps a margin
        // on the right instead of running into the edge ("Find References in Scene")
        const float need = labelW(label) + (shortcut && shortcut[0] ? labelW(shortcut) + 24.0f : 0.0f) + (selected || arrow ? th + 4.0f : 0.0f) + g_lay.spacingX * 0.5f;
        if (ix + need > g_lay.maxRight) g_lay.maxRight = ix + need;
    }
    if (ih || lit) rrect(x + 2.0f, y, w - 4.0f, h, std::min(g_theme.radiusSmall, h * 0.3f), pick(Col_HeaderHovered, g_theme.bgHover));   // a rounded highlight inset from the popup's sides
    const unsigned char* col = enabled ? g_theme.text : pick(Col_TextDisabled, g_theme.textDim);
    drawText(ix, iy, label, s, col);
    const float right = ix + w - g_lay.spacingX;
    if (shortcut && shortcut[0]) {
        const float sw = labelW(shortcut), sx = right - sw - (selected || arrow ? th + 4.0f : 0.0f);
        if (sx > ix + labelW(label) + 12.0f) drawText(sx, iy, shortcut, s, pick(Col_TextDisabled, g_theme.textDim));
    }
    if (selected) {   // a tick in the text colour, a text line wide
        const float a = th * 0.25f, cx = right - th * 0.5f, cy = iy + th * 0.5f;
        line(cx - a * 1.2f, cy, cx - a * 0.3f, cy + a * 0.9f, 2.0f, col);
        line(cx - a * 0.3f, cy + a * 0.9f, cx + a * 1.3f, cy - a * 0.9f, 2.0f, col);
    }
    if (arrow) {      // a right-pointing triangle a text line tall at the right end, as Dear ImGui's sub-menu rows have
        const float cx = right - th * 0.5f, cy = iy + th * 0.5f;
        chevronDir(cx, cy, std::min(8.0f, th * 0.5f), 0, col);
    }
    return ih;
}
bool popupMenuItem(const char* label, const char* shortcut, bool selected, bool enabled) {
    float x, y, w, h;
    const int iid = hashLabel(label) ^ 0x31a7;
    const bool ih = popupRow(label, shortcut, selected, enabled, false, false, x, y, w, h);
    g_lastId = iid; if (ih) g_hot = iid;
    bool clicked = false;
    if (g_active == iid) { if (g_released) { if (ih) clicked = true; g_active = 0; } }
    else if (ih && g_pressed) g_active = iid;
    if (enabled && navRow(iid, x, y, w, h, g_theme.radiusSmall, NavKind::Row)) clicked = true;   // the arrows walk the menu; Enter or Space picks
    if (enabled) navRowRing(iid, x, y, w, h, std::min(g_theme.radiusSmall, h * 0.3f));
    if (clicked) CloseCurrentPopup();
    return clicked;
}
bool menuItemImpl(const char* label, const char* shortcut, bool selected, bool enabled) {
    if (g_lay.active && !g_curMenu.active && !g_inMenuBar && label && g_popupTop > 0 && !g_framedWidgets) {   // inside a plain popup (a context menu): a selectable row
        const float wantW = labelW(label) + (shortcut && *shortcut ? labelW(shortcut) + 40.0f : 0.0f) + 24.0f;   // room for the label, a gap and the shortcut
        const bool clicked = Selectable(label, selected, (unsigned)(Selectable_ClosePopup | (enabled ? 0 : Selectable_Disabled)), Vec2{ wantW, 0.0f });
        if (shortcut && *shortcut) {
            const Rect r = GetItemRect();
            const float tw = labelW(shortcut);
            if (tw < r.w - 24.0f) GetWindowDrawList().AddText(Vec2{ r.x + r.w - tw - 8.0f, r.y + (r.h - textH()) * 0.5f }, 0xff000000u | ((unsigned)g_theme.textDim[2] << 16) | ((unsigned)g_theme.textDim[1] << 8) | g_theme.textDim[0], shortcut);
        }
        return clicked;
    }
    // With StyleVar_FramedWidgets: Dear ImGui's menu row (one text line, the highlight reaching half the item spacing past it).
    if (g_lay.active && !g_curMenu.active && g_popupTop > 0 && label) return popupMenuItem(label, shortcut, selected, enabled);
    if (!g_lay.active || !g_curMenu.active || !label) return false;
    menuRowSync(false);
    menuRowWant(label, shortcut, selected && g_framedWidgets);   // (a tick at the right end needs the room an arrow does)
    const float h = menuRowH(), s = g_theme.textScale;
    const float x = g_curMenu.x, w = g_curMenu.w - g_curMenu.barRoom, y = g_curMenu.itemY;
    g_curMenu.itemY += h;
    menuRowSync(true);
    const int iid = hashLabel(label) ^ g_curMenu.menuId;
    const bool shown = menuRowShown(y, h);
    const bool ih = shown && enabled && menuHit(x, y, w, h);
    // the row is the last item: IsItemHovered / GetItemRect after MenuItem ask about it (a tooltip on a menu row), as in Dear ImGui
    g_lay.prevX = x; g_lay.prevY = y; g_lay.prevW = w; g_lay.prevH = h; g_lastId = iid; g_prevInOverlay = true;
    if (ih) g_hot = iid;
    const int ord = g_curMenu.n++;
    if (enabled && ord < 64) g_curMenu.mask |= 1ull << ord;
    MenuKb* kb = g_curMenu.kb;
    if (ih && kb) kb->idx = ord;
    const bool ksel = kb && kb->idx == ord && enabled && !kb->childOpen;
    if (ksel && !shown && kb->keyMoved) menuRowReveal(y, h);
    bool clicked = false;
    if (ksel && g_curMenu.activate) clicked = true;   // Enter on the highlighted item
    if (g_active == iid) {
        if (g_released) { if (ih) clicked = true; g_active = 0; }
    } else if (ih && g_pressed) g_active = iid;
    if (clicked) closeMenuChain();   // the whole chain closes (and a popup it was opened from, as a context menu does)
    if (!shown) return clicked;
    const unsigned char* col = enabled ? g_theme.text : pick(Col_TextDisabled, g_theme.textDim);
    const bool wasOverlay = g_toOverlay;   // a sub-menu of a popup: the popup's rows after it must stay on top
    g_toOverlay = true;
    const float in = g_curMenu.textInset;
    menuRowBg(x, y, w, h, ih || ksel);
    if (selected) {   // a tick marks a checked item: in the left inset, or at the right end in Dear ImGui's look (the inset there is too narrow: it covered the label)
        const float tk = g_framedWidgets ? std::min(h - 6.0f, textH()) : std::min(h - 6.0f, in + 2.0f);
        tickMark(g_framedWidgets ? x + w - in - tk : x + (in - tk) * 0.5f + 1.0f, y + (h - tk) * 0.5f, tk, g_theme.accent);
    }
    drawText(x + in, y + (h - textH()) * 0.5f, VisLabel(label).b, s, col);
    if (shortcut && shortcut[0]) {   // right-aligned, faint; skipped when it would run into the label
        const float sw = labelW(shortcut), sx = x + w - sw - in - (selected && g_framedWidgets ? textH() + 6.0f : 0.0f);
        if (sx > x + in + visW(label) + 12.0f) drawText(sx, y + (h - textH()) * 0.5f, shortcut, s, pick(Col_TextDisabled, g_theme.textFaint));
    }
    g_toOverlay = wasOverlay;
    return clicked;
}
} // namespace

bool MenuItem(const char* label) { return menuItemImpl(label, nullptr, false, true); }
bool MenuItem(const char* label, const char* shortcut, bool selected, bool enabled) { return menuItemImpl(label, shortcut, selected, enabled); }

void MenuSeparator() {
    if (!g_lay.active || !g_curMenu.active) return;
    menuRowSync(false);
    const float x = g_curMenu.x, w = g_curMenu.w - g_curMenu.barRoom, y = g_curMenu.itemY, h = 8.0f;
    g_curMenu.itemY += h;
    menuRowSync(true);
    if (!menuRowShown(y, h)) return;
    const bool wasOverlay = g_toOverlay;
    g_toOverlay = true;
    if (!g_curMenu.boxed) quad(x, y, w, h, pick(Col_PopupBg, g_theme.overlay));
    quad(x + 8.0f, y + h * 0.5f, w - 16.0f, 1.0f, pick(Col_Separator, g_theme.border));
    g_toOverlay = wasOverlay;
}

void EndMenu() {
    if (!g_curMenu.active) { if (g_popupSubOpen > 0) { --g_popupSubOpen; TreePop(); } return; }
    menuBodyEnd();
    overlayRaise(g_curMenu.raiseI0, g_curMenu.raiseI1);   // a sub-menu list opened from its rows: over its later rows
    const bool nested = g_menuDepth > 0;
    // A press outside both the menu button (or the sub-menu's row) and its item list closes the menu.
    // The list as drawn: from its visible top to its last row, or the band it scrolls in.
    const bool scrolls = g_curMenu.clipY1 > g_curMenu.clipY0;
    const float fullH = g_curMenu.itemY - g_curMenu.virtTop;
    if (g_curMenu.heightSlot) *g_curMenu.heightSlot = fullH;   // where next frame's list starts depends on it
    const float listY0 = g_curMenu.itemStartY;
    const float listY1 = scrolls ? std::min(g_curMenu.itemY, g_curMenu.clipY1) : g_curMenu.itemY;
    const bool inBtn  = pointIn(g_in.mouseX, g_in.mouseY, g_curMenu.bx, g_curMenu.by, g_curMenu.bw, g_curMenu.bh);
    const bool inList = pointIn(g_in.mouseX, g_in.mouseY, g_curMenu.x, listY0, g_curMenu.w, listY1 - listY0);
    if (scrolls && g_curMenu.scrollSlot && g_in.wheel != 0.0f && !g_wheelUsed && hitOverlay(g_curMenu.x, listY0, g_curMenu.w, listY1 - listY0)) {
        *g_curMenu.scrollSlot -= g_in.wheel * menuRowH() * 3.0f;   // three rows a notch
        g_wheelUsed = true;
    }
    const bool inSub  = g_curMenu.subW > 0.0f && pointIn(g_in.mouseX, g_in.mouseY, g_curMenu.subX, g_curMenu.subY, g_curMenu.subW, g_curMenu.subH);
    if (g_pressed && !inBtn && !inList && !inSub) *openState(g_curMenu.menuId, false) = false;
    // A sub-menu also closes when the pointer leaves its row, its list and any list opened from it.
    // (only while the mouse is moving: a sub-menu opened from the keyboard stays open under a parked pointer)
    if (nested && !inBtn && !inList && !inSub && (g_mouseDX != 0.0f || g_mouseDY != 0.0f)) *openState(g_curMenu.menuId, false) = false;
    if (g_curMenu.kb) { g_curMenu.kb->count = g_curMenu.n; g_curMenu.kb->mask = g_curMenu.mask; }
    const bool hasItems = listY1 > listY0;
    if (hasItems) {
        registerOverlay(g_curMenu.x, listY0, g_curMenu.w, listY1 - listY0, false);
        // a deeper layer than the list (or popup) it was opened from: rows of that one under it do not take the pointer (coveredByDeeperList)
        if (nested && g_popCurN < 8) g_popCur[g_popCurN++] = PopRect{g_curMenu.x, listY0 - 4.0f, g_curMenu.w, listY1 - listY0 + 8.0f, g_popupTop + 1};
    }
    if (nested) {   // back to the menu this one was opened from; it needs to know where this list is
        const CurMenu child = g_curMenu;
        g_curMenu = g_menuStack[--g_menuDepth];
        if (g_curMenu.active) { if (g_curMenu.raiseI0 >= 0) g_curMenu.raiseI1 = g_oni; }   // where its list's triangles end
        else if (g_popupTop > 0 && g_popupStack[g_popupTop - 1].raiseI0 >= 0) g_popupStack[g_popupTop - 1].raiseI1 = g_oni;
        // the sub-menu's row in the list it was opened from is the last item again (not the last row of its own list)
        g_lay.prevX = child.bx; g_lay.prevY = child.by; g_lay.prevW = child.bw; g_lay.prevH = child.bh; g_prevInOverlay = true;
        if (hasItems) {   // the bounding box of its list and of any list opened from it (a press in either is "inside" for the outer menus)
            float x0 = child.x, y0 = listY0, x1 = child.x + child.w, y1 = listY1;
            if (child.subW > 0.0f) { x0 = std::min(x0, child.subX); y0 = std::min(y0, child.subY); x1 = std::max(x1, child.subX + child.subW); y1 = std::max(y1, child.subY + child.subH); }
            g_curMenu.subX = x0; g_curMenu.subY = y0; g_curMenu.subW = x1 - x0; g_curMenu.subH = y1 - y0;
            if (!g_curMenu.active && g_popupTop > 0) {   // back in the popup the chain started from: a press in these lists is inside it
                PopupCtx& pc = g_popupStack[g_popupTop - 1];
                if (pc.subX1 <= pc.subX0) { pc.subX0 = x0; pc.subY0 = y0; pc.subX1 = x1; pc.subY1 = y1; }
                else { pc.subX0 = std::min(pc.subX0, x0); pc.subY0 = std::min(pc.subY0, y0); pc.subX1 = std::max(pc.subX1, x1); pc.subY1 = std::max(pc.subY1, y1); }
            }
        }
        return;
    }
    // Left / Right in an open bar menu that no sub-menu took: the neighbouring menu of the bar opens instead (Escape closes, as before)
    if (g_inMenuBar && g_curMenu.kb && !g_curMenu.kb->childOpen && !g_curMenu.kb->childOpenNext && (g_in.left || g_in.right) && *openState(g_curMenu.menuId, false)
        && g_barKeyFrame != g_frameCount) {
        const int nb = barNeighbour(g_curBar, g_curMenu.menuId, g_in.right ? 1 : -1);
        if (nb != 0) { *openState(g_curMenu.menuId, false) = false; g_barOpenReq = g_barKbOpen = nb; *openState(nb, false) = true; g_barKeyFrame = g_frameCount; }
    }
    g_curMenu.active = false;
    // a bar menu ends: its button is the last item again (SameLine in the bar continues after it, not after the list's last row)
    g_lay.prevX = g_curMenu.bx; g_lay.prevY = g_curMenu.by; g_lay.prevW = g_curMenu.bw; g_lay.prevH = g_curMenu.bh; g_prevInOverlay = !g_inMenuBar && g_popupTop > 0;
}

static bool selectableImpl(const char* label, bool selected, unsigned flags, Vec2 size, bool* p_sel) {
    if (!g_lay.active) return false;
    if (p_sel) selected = *p_sel;
    const int id = hashLabel(label);
    const bool disabled = (flags & Selectable_Disabled) != 0;
    const float s = g_theme.textScale;
    // Dear ImGui's Selectable (StyleVar_FramedWidgets): a text line tall unless a height is given, the label at the item, and its highlight
    // and hit box reach half the item spacing past it on every side, so consecutive rows touch (Selectable_Header keeps its own box).
    const bool imguiRow = g_framedWidgets && !(flags & Selectable_Header);
    const float h = (size.y > 0.0f && std::isfinite(size.y)) ? size.y : (imguiRow ? textH() : rowH());
    const bool sized = size.x > 0.0f && std::isfinite(size.x);
    float w = sized ? size.x : fullW();
    const float reachBefore = g_lay.maxRight;
    float x, y; place(w, h, x, y);
    const float textX = x;                        // the label starts at the cell, even when the highlight spans the table
    // A row right in a list that fits its rows (a combo's list, a popup; not a modal, not in a child or a table): its highlight fills the
    // row, but the width it needs is its label's, with the gap the row draws around it (Dear ImGui's Selectable reports its label's size).
    // The list then grows to its longest label (round 9: the Game view's Zoom list was as narrow as its "Fit" box, its long rows ran past
    // its edge over the scene) and a full row never widens it.
    if (!sized && g_popupTop > 0 && g_popupStack[g_popupTop - 1].natural && g_childTop == g_popupStack[g_popupTop - 1].childTop &&
        (!g_tbl.active || g_tbl.id == g_popupStack[g_popupTop - 1].tblId)) {
        const float gap = imguiRow ? g_lay.spacingX * 0.5f : (g_look ? 10.0f : 6.0f);
        g_lay.maxRight = std::max(reachBefore, textX + (imguiRow ? 0.0f : gap) + visW(label) + gap);
    }
    const float itemY = y, itemH = h;
    if ((flags & Selectable_SpanAllColumns) && g_tbl.active) {
        x = g_tbl.x0 - (g_tbl.scrollX ? g_tbl.sx : 0.0f); w = g_tbl.fullW;
        g_lay.prevX = x; g_lay.prevW = w;
    }
    float bx = x, by = y, bw = w, bh = h;   // the highlight and hit box
    if (imguiRow) { bx -= g_lay.spacingX * 0.5f; by -= g_lay.spacingY * 0.5f; bw += g_lay.spacingX; bh += g_lay.spacingY; }
    x = bx; y = by; w = bw;
    const float hh = bh;
    const bool inside = !disabled && hit(x, y, w, hh);
    g_lastId = id; if (inside) g_hot = id;
    bool clicked = false;
    const bool dblOnly = (flags & Selectable_DoubleClickOnly) != 0;
    if (g_active == id) { if (g_released) { if (inside && !dblOnly) clicked = true; g_active = 0; } }
    else if (inside && g_pressed) { g_active = id; if (dblOnly && g_dblClick) clicked = true; }
    const unsigned char* tcol = disabled ? pick(Col_TextDisabled, g_theme.textDim) : g_theme.text;
    const float ty = itemY + (itemH - textH()) * 0.5f;
    if ((flags & Selectable_Header) || imguiRow) {   // Dear ImGui's rows in their places, drawn OkayUI's way: the header colours on a rounded
                                                     // highlight that eases in under the pointer; a selected row has an accent bar at its left end
        unsigned char tmp[4], hv[4];
        const unsigned char* bg = nullptr;
        const float over = anim(id, 0, inside && g_active != id);
        if (inside && g_active == id) bg = pick(Col_HeaderActive, g_theme.accent);
        else if (selected)            bg = pick(Col_Header, withAlpha(g_theme.accent, 0.28f, tmp));
        else if (over > 0.0f)         bg = withAlpha(pick(Col_HeaderHovered, g_theme.bgHover), over, hv);
        const float rd = std::min(g_theme.radiusSmall, hh * 0.3f);
        if (bg) rrect(x, y, w, hh, rd, bg);
        if (selected && inside && g_active != id && over > 0.0f) rrect(x, y, w, hh, rd, withAlpha(g_theme.ink, 0.06f * over, hv));   // a selected row still reacts
        if (selected && imguiRow && hh >= 10.0f) rrect(x + 1.0f, y + 3.0f, 2.0f, hh - 6.0f, 1.0f, g_theme.accent);
        drawText(imguiRow ? textX : textX + g_lay.spacingX * 0.5f, ty, imguiRow ? VisLabel(label).b : label, s, tcol);
    } else {   // the design's rows: a soft accent tint and a bar on the left when selected, a faint ink wash under the pointer
        unsigned char tmp[4];
        const float over = anim(id, 0, inside && !selected);
        const float rd = std::min(g_theme.radiusSmall + 1.0f, h * 0.5f);
        if (selected) { rrect(x, y, w, h, rd, pick(Col_HeaderActive, g_theme.selection)); rrect(x, y + 5.0f, 3.0f, h - 10.0f, 1.5f, g_theme.accent); }
        else if (over > 0.0f) rrect(x, y, w, h, rd, pick(Col_HeaderHovered, withAlpha(g_theme.ink, 0.07f * over, tmp)));
        drawText(textX + (g_look ? 10.0f : 6.0f), ty, VisLabel(label).b, s, tcol);
    }
    if (!disabled) {   // Tab reaches the list, the arrows walk its rows; Space or Enter picks the row
        if (navRow(id, x, y, w, hh, g_theme.radiusSmall, NavKind::Row)) clicked = true;
        navRowRing(id, x, y, w, hh, std::min(g_theme.radiusSmall, hh * 0.3f));
    }
    if (clicked) {
        if (p_sel) *p_sel = !*p_sel;
        if (flags & Selectable_ClosePopup) CloseCurrentPopup();
        else if (imguiRow && !(flags & Selectable_DontClosePopups) && g_popupTop > 0 && g_childTop == g_popupStack[g_popupTop - 1].childTop)
            CloseCurrentPopup();   // Dear ImGui: a Selectable right in a popup (a combo's list, a context menu) closes it; one in a child of it does not
    }
    return clicked;
}
bool Selectable(const char* label, bool selected) { return selectableImpl(label, selected, 0, Vec2{}, nullptr); }
bool Selectable(const char* label) { return selectableImpl(label, false, 0, Vec2{}, nullptr); }
bool Selectable(const char* label, bool selected, unsigned flags, Vec2 size) { return selectableImpl(label, selected, flags, size, nullptr); }
bool Selectable(const char* label, bool* p_selected, unsigned flags, Vec2 size) { return selectableImpl(label, false, flags, size, p_selected); }

void OpenPopup(const char* id) {
    PopupSlot* p = popupSlot(hashLabel(id), true);
    if (p && id && !p->open) { std::snprintf(p->name, sizeof p->name, "%s", id); p->opened = g_frameCount; }
    if (p) openPopupAtPointer(*p);
}

void CloseCurrentPopup() {
    if (g_popupTop <= 0) return;
    if (g_popupStack[g_popupTop - 1].menu && g_curMenu.active) { closeMenuChain(); return; }   // inside a menu's list: the menus close, as in Dear ImGui
    PopupSlot* p = popupSlot(g_popupStack[g_popupTop - 1].id, false); if (p) p->open = false;
}

namespace {
// A popup box whose content is taller than the box drawn (a modal taller than the display, a combo's long list): the wheel over the box
// scrolls it, kept between the top and the content's end. Returns how far it is scrolled (kept with the popup's id; navReveal moves it
// to bring a row the keys walked to into view).
float popupWheelScroll(int id, float px, float py, float w, float boxH, float padY, float contentH) {
    float* sc = floatState(id ^ 0x9093, 0.0f);
    if (g_in.wheel != 0.0f && !g_wheelUsed && pointIn(g_in.mouseX, g_in.mouseY, px, py, w, boxH + 2.0f * padY)) { *sc -= g_in.wheel * rowH() * 2.0f; g_wheelUsed = true; }
    *sc = std::clamp(*sc, 0.0f, std::max(0.0f, contentH - boxH));
    return *sc;
}
// Its bar: a track inside the right padding and a thumb as long as the share shown.
void popupScrollBar(float px, float py, float w, float boxH, float padY, float contentH, float scroll) {
    const float tx = px + w - 6.0f, ty = py + 6.0f, th = boxH + 2.0f * padY - 12.0f;
    const float thumbH = std::max(24.0f, th * boxH / std::max(1.0f, contentH)), thumbY = ty + (th - thumbH) * (scroll / std::max(1.0f, contentH - boxH));
    unsigned char tr[4], tb[4];
    rrect(tx, ty, 3.0f, th, 1.5f, withAlpha(g_theme.ink, 0.06f, tr));
    rrect(tx, thumbY, 3.0f, thumbH, 1.5f, withAlpha(g_theme.ink, 0.35f, tb));
}
} // namespace

// How far below and right of the pointer a popup opened at it starts (popfit::PlaceAtPointer): none, its corner is the pointer's tip (the
// first row starts inside the padding, so it is not lit by the pointer that opened it).
constexpr float kPopupPointerGap = 0.0f;
void ui_core::openPopupAtPointer(PopupSlot& p) {
    p.open = true; p.x = g_in.mouseX; p.y = g_in.mouseY; p.w = 0.0f; p.modal = false; p.fixedW = false; p.fixedH = 0.0f; p.shownW = 0.0f;
    p.combo = false; p.atPointer = true; g_openPopupThisFrame = p.id;
}
// SetNextWindowSize / SetNextWindowPos for a plain popup (not a modal, not a combo's list), as Dear ImGui's BeginPopup takes them. A
// condition of Cond_Appearing, Cond_Once or Cond_FirstUseEver applies in the frame the popup was opened and the one after (the second
// has last frame's measured height, so a pivot centres it on its real height); Cond_Always (or none) every frame. A width of 0 or less
// keeps the content's width, a height of 0 or less the content's height. Both are kept inside the display.
static void applyNextPopupGeometry(PopupSlot& p) {
    const bool appearing = g_frameCount <= p.opened + 1;
    auto applies = [&](int cond) { return cond == 0 || (cond & Cond_Always) != 0 || appearing; };
    if (g_nextWinSize.set && applies(g_nextWinSize.cond)) {
        if (g_nextWinSize.x > 0.0f && std::isfinite(g_nextWinSize.x)) {
            p.w = g_dispW > 32.0f ? std::min(g_nextWinSize.x, g_dispW - 16.0f) : g_nextWinSize.x;
            p.fixedW = true;
        } else {
            p.fixedW = false;
        }
        p.fixedH = g_nextWinSize.y > 0.0f && std::isfinite(g_nextWinSize.y)
                       ? (g_dispH > 32.0f ? std::min(g_nextWinSize.y, g_dispH - 16.0f) : g_nextWinSize.y) : 0.0f;
    }
    if (g_nextWinPos.set && applies(g_nextWinPos.cond) && std::isfinite(g_nextWinPos.x) && std::isfinite(g_nextWinPos.y)) {
        const float padY = g_popupPadY >= 0.0f ? g_popupPadY : (p.modal ? 6.0f : popfit::Padding(g_popupPadAsk));
        const float w = p.w > 0.0f ? p.w : (p.shownW > 0.0f ? p.shownW : 160.0f);
        const float h = p.fixedH > 0.0f ? p.fixedH : *floatState(p.id ^ 0x9090, rowH() * 3.0f) + 2.0f * padY;
        p.x = g_nextWinPos.x - w * g_nextWinPos.pivX;
        p.y = g_nextWinPos.y - h * g_nextWinPos.pivY;
        p.atPointer = false;   // a place was asked for: it is used as given (kept inside the display)
    }
}

// Shared popup body setup: redirect layout into a floating overlay box at (px,py),
// drawing the background using last frame's measured height. Returns true if open.
bool ui_core::beginPopupBody(int id) {
    // A plain popup takes the size and place SetNextWindowSize / SetNextWindowPos gave it. They used to be dropped: a popup asked to be
    // 680 wide was only as wide as its content, so a child "the rest of the row" wide after SetCursorPos had no width at all. The
    // Inspector's Add Part browser drew its rows with no width, and a click on one did nothing (owner, 2026-12-06).
    if (PopupSlot* q = popupSlot(id, false); q && q->open && !q->modal && !q->combo) applyNextPopupGeometry(*q);
    clearNextWindowData();   // a popup uses up what SetNextWindow* set before it, open or not: it must not move or size the next window
    // Depth guard first: past the popup-stack capacity the parent layout cannot
    // be saved, so the popup cannot begin -- otherwise EndPopup would restore a
    // state that was never saved and stomp another popup's measured height.
    if (g_popupTop >= kPopupStackMax) return false;
    PopupSlot* p = popupSlot(id, false);
    if (!p || !p->open) return false;
    const bool appearing = p->drawn + 1 < g_frameCount || p->opened == g_frameCount;   // not shown in the frame before, or opened again now
    p->drawn = g_frameCount;
    // StyleVar_PopupWidth / StyleVar_PopupPadding (when pushed) give the size; with a pushed padding the height is the content's
    // exactly (no item spacing after the last item), as in Dear ImGui.
    // A modal is a window: its padding is the window padding in force when it begins (Dear ImGui's WindowPadding, which the launcher's
    // dialogs push; without it a dialog's text sat 6 pixels from its edge and the Software Update dialog's notes touched it).
    const float modalPadX = std::clamp(std::isfinite(g_theme.windowPadding) ? g_theme.windowPadding : 14.0f, 6.0f, 40.0f);
    const float modalPadY = std::clamp(g_childPadY >= 0.0f && std::isfinite(g_childPadY) ? g_childPadY : modalPadX, 6.0f, 40.0f);
    // A plain popup's padding is 6 px unless SetPopupPadding asked for more (the editor: 6 px times its UI scale; UI round 11).
    const float plainPad = popfit::Padding(g_popupPadAsk);
    const float padX = g_popupPadX >= 0.0f ? g_popupPadX : (p->modal ? modalPadX : plainPad), padY = g_popupPadY >= 0.0f ? g_popupPadY : (p->modal ? modalPadY : plainPad);
    float* hSlot = floatState(id ^ 0x9090, rowH() * 3.0f);
    float* wSlot = floatState(id ^ 0x9091, 0.0f);   // the widest line of last frame's content (plus padding): the popup grows to fit it
    if (p->fixedH > 0.0f) *hSlot = std::max(0.0f, p->fixedH - 2.0f * padY);   // a height asked for: the box keeps it
    float w = p->w > 0.0f ? p->w : (g_popupW > 0.0f ? g_popupW : 160.0f);
    // A modal with a least width grows to its content in the frames after it opens; later only for a line that is clearly longer (more than
    // 24 px over): a control sized from the space left (a field filling the row, a suffix after it) would otherwise widen it a little every frame.
    const bool mayGrow = !p->leastW || g_frameCount <= p->opened + 3 || *wSlot > w + 24.0f;
    if (!p->fixedW && !(g_popupW > 0.0f) && *wSlot > w && mayGrow) w = *wSlot;
    // A modal given a width keeps it, unless its content clearly does not fit (more than 24 px over, so a field filling the row cannot
    // widen it): then it is as wide as its content (round 8: at 150% the editor's 460-wide sign-in dialog had its "Forgot password?"
    // button past its right edge). The display cap below still holds.
    else if (p->fixedW && p->modal && !(g_popupW > 0.0f) && *wSlot > w + 24.0f) w = *wSlot;   // a pushed StyleVar_PopupWidth is the width (the Dear ImGui-looking menus); a popup with a width asked for (SetNextWindowSize before a modal) keeps it: items that fill the width would make it grow every frame
    bool capped = false;   // as wide as the display allows: a longer line of text wraps (it used to run past the dialog's edge)
    if (g_dispW > 32.0f && w >= g_dispW - 16.5f) { w = std::min(w, g_dispW - 16.0f); capped = true; }   // (grown there, or kept there from before)
    if (p->modal && g_dispW > 0.0f) { p->x = (g_dispW - w) * 0.5f; if (!p->fixedW) p->w = w; }
    p->shownW = w;   // a modal stays centred when it grew (and reports the width it has)
    float px = p->x, py = p->y;
    float boxH = *hSlot, scroll = 0.0f, barRoom = 0.0f;
    bool scrolls = false;
    // A combo's list goes where Dear ImGui's documented combo placement puts it: under the box toward the right; if that does not fit
    // in the display, above the box toward the right; then under it toward the left (its right edge on the box's right edge); then
    // above it toward the left. Only when none fits is it pushed inside like any popup. Above the box it stays under a menu bar at the
    // top of the display (Dear ImGui's work area).
    bool placed = false;
    if (p->combo && g_dispW > 0.0f && g_dispH > 0.0f) {
        const float ph = *hSlot + padY * 2.0f, top = std::min(g_topBarPrev, p->boxTop);
        const float roomBelow = g_dispH - p->y - 8.0f, roomAbove = p->boxTop - top - 8.0f;   // (8 px clear of the edge)
        if (g_dispH > 64.0f && p->y + ph > g_dispH && p->boxTop - ph < top && std::max(roomBelow, roomAbove) > rowH() + 2.0f * padY) {
            // Taller than the room on either side (round 9: the device picker's 160 rows ran off the display's bottom and were pushed up
            // over the menu bar): on the side with more room, as tall as that room, and its rows scroll as a tall modal's do.
            const bool below = roomBelow >= roomAbove;
            boxH = (below ? roomBelow : roomAbove) - 2.0f * padY;
            scrolls = true;
            py = below ? p->y : p->boxTop - (boxH + 2.0f * padY);
            px = p->x + w <= g_dispW ? p->x : std::max(0.0f, std::min(p->boxRight - w, g_dispW - w));
            placed = true;
        } else {
            const float cand[4][2] = {{p->x, p->y}, {p->x, p->boxTop - ph}, {p->boxRight - w, p->y}, {p->boxRight - w, p->boxTop - ph}};
            for (const auto& c : cand)
                if (c[0] >= 0.0f && c[1] >= top && c[0] + w <= g_dispW && c[1] + ph <= g_dispH) { px = c[0]; py = c[1]; placed = true; break; }
        }
    }
    // A popup opened at the pointer (a right-click menu) starts below and right of the pointer, and flips to the left of it or above it only
    // on an axis that does not fit (popfit::PlaceAtPointer). Near the right or bottom edge it used to be pushed in under the pointer, over
    // what was right-clicked (owner's report 2026-12-10, the editor's tab menu); a place given with SetNextWindowPos is used as given.
    if (!placed && p->atPointer && !p->modal && !p->combo && g_dispW > 0.0f && g_dispH > 0.0f) {
        const popfit::PointerBox at = popfit::PlaceAtPointer(p->x, p->y, w, *hSlot + padY * 2.0f, g_dispW, g_dispH, kPopupPointerGap);
        px = at.x; py = at.y;
    }
    // Kept inside the display (Input::displayW/H), as Dear ImGui keeps a popup inside its viewport: moved left and up as needed.
    if (!placed && g_framedWidgets && g_dispW > 0.0f && px + w > g_dispW) px = std::max(0.0f, g_dispW - w);
    if (!placed && g_framedWidgets && g_dispH > 0.0f && py + *hSlot + padY * 2.0f > g_dispH) py = std::max(0.0f, g_dispH - (*hSlot + padY * 2.0f));
    // A modal taller than the display (round 7: the launcher's game details with its cover on a short window ran off the bottom, its
    // Close button out of reach): the box is as tall as the display allows (less 16 pixels), and its content scrolls with the wheel, cut
    // to the box, with a thin bar at the right showing where it is.
    if (p->modal && !(p->fixedH > 0.0f) && g_dispH > 64.0f && *hSlot > g_dispH - 16.0f - 2.0f * padY + 0.5f) {
        boxH = g_dispH - 16.0f - 2.0f * padY;
        scrolls = true;
    } else if (!p->modal && !p->combo && !(p->fixedH > 0.0f) && !placed) {
        // A plain popup taller than the display (round 9, audit item 29: the editor's Hierarchy right-click menu, with its roomier rows,
        // at 150% in a 1280 x 800 window) ran off the display's bottom with no way to reach its last rows. Now it is as tall as the display
        // allows (8 px clear of the top and the bottom), and its content scrolls with the wheel, cut to the box, as a tall modal's does
        // (okay/UI/OkayUIPopupFit.hpp). A popup that fits is not touched.
        const popfit::TallBox tb = popfit::FitTallPopup(py, *hSlot, padY, g_dispH, 8.0f);
        if (tb.scrolls) {
            boxH = tb.contentH; py = tb.y; scrolls = true;
            barRoom = 10.0f;   // its scroll bar gets its own room at the right, so it never covers a row's shortcut
            w += barRoom;
            if (g_dispW > 0.0f && px + w > g_dispW) px = std::max(0.0f, g_dispW - w);
        }
    }
    if (scrolls) {
        scroll = popupWheelScroll(id, px, py, w, boxH, padY, *hSlot);
        if (p->modal && py + boxH + 2.0f * padY > g_dispH) py = std::max(0.0f, g_dispH - (boxH + 2.0f * padY));
    }
    // Frame (overlay so it sits above everything). Height is last frame's content.
    registerOverlay(px, py, w, boxH + padY * 2.0f, true);
    g_toOverlay = true;
    popoverBox(px, py, w, boxH + padY * 2.0f, pick(Col_PopupBg, pick(Col_WindowBg, g_theme.overlay)));
    if (scrolls) popupScrollBar(px, py, w, boxH, padY, *hSlot, scroll);
    // Save parent layout; set up the popup's inner layout.
    PopupCtx& c = g_popupStack[g_popupTop++];
    c.lay = g_lay; c.id = id; c.x = px; c.y = py; c.w = w; c.hSlot = hSlot; c.wSlot = wSlot;
    // A popup is a top-level window: the clips of what it was opened over do not cut it; a child region inside it clips in the overlay.
    c.clipBase = g_clipBase; g_clipBase = g_clipTop; overlayClipOff();
    c.padX = padX; c.padY = padY; c.exact = g_popupPadY >= 0.0f; c.childTop = g_childTop; c.capped = capped && p->modal;
    c.scrolls = scrolls; c.boxH = boxH; c.scroll = scroll; c.natural = !p->modal; c.tblId = g_tbl.active ? g_tbl.id : 0;
    c.appearing = appearing;
    c.subX0 = c.subY0 = c.subX1 = c.subY1 = 0.0f;
    c.raiseI0 = c.raiseI1 = -1;
    g_lay.active = true;
    g_lay.ox = px + padX; g_lay.oy = py + padY;
    g_lay.winX = px; g_lay.winY = py; g_lay.winW = w; g_lay.winH = boxH + padY * 2.0f; g_lay.baseX = px; g_lay.baseY = py - scroll;
    g_lay.cx = g_lay.ox; g_lay.cy = g_lay.oy - scroll;
    g_lay.contentW = w - 2.0f * padX - barRoom;
    g_lay.indent = 0.0f; g_lay.seed = id;
    g_lay.pendingSameLine = false;
    g_lay.prevX = g_lay.ox; g_lay.prevY = g_lay.oy; g_lay.prevW = 0.0f; g_lay.prevH = 0.0f;
    g_lay.maxRight = px;   // measure how far the content reaches
    if (p->fixedH > 0.0f) g_lay.bottom = py + *hSlot + padY;   // GetContentRegionAvail ends at the box's inner bottom
    if (scrolls) PushClipRect(px, py + 1.0f, w, boxH + 2.0f * padY - 2.0f);   // the content is cut to the box (EndPopup pops it)
    return true;
}

void EndPopup() {
    if (g_popupTop <= 0) return;
    PopupCtx& c = g_popupStack[--g_popupTop];
    overlayRaise(c.raiseI0, c.raiseI1);   // a sub-menu list opened from its rows: drawn over its later rows
    PopupSlot* fixedP = popupSlot(c.id, false);
    if (!(fixedP && fixedP->fixedH > 0.0f)) {
        *c.hSlot = g_lay.cy + c.scroll - (c.y + c.padY) - (c.exact ? g_lay.spacingY : 0.0f);   // measured content height for next frame (unscrolled)
        if (*c.hSlot < 0.0f) *c.hSlot = 0.0f;
    }
    *c.wSlot = g_lay.maxRight > c.x ? (g_lay.maxRight - c.x) + c.padX : 0.0f;   // and the width it needs, plus padding
    const float shownH = c.scrolls ? c.boxH : *c.hSlot;   // the box's content height as drawn
    while (g_clipTop > g_clipBase) PopClipRect();   // a child left open inside the popup
    g_clipBase = c.clipBase;
    g_toOverlay = g_popupTop > 0;   // back in the popup this one was opened from: still on top
    if (g_toOverlay) overlayClipToStack();
    else overlayClipOff();
    // Dismiss on a left-click outside the popup box (but not the click that opened it).
    PopupSlot* p = popupSlot(c.id, false);
    // Escape closes the innermost popup, as in Dear ImGui: not while a text field in it has the keyboard (Escape gives the field up),
    // nor while a sub-menu list is open from one of its rows (that list closes first).
    if (p && p->open && !p->modal && !g_escapeUsed && (g_in.escape || IsKeyPressed(KeyId_Escape, false)) &&
        g_focusAtFrameStart == 0 && g_editId == 0 && !(c.subX1 > c.subX0)) {
        p->open = false;
        g_escapeUsed = true;
    }
    if (p && p->open && !p->modal && g_pressed && g_openPopupThisFrame != c.id) {
        const bool inside = pointIn(g_in.mouseX, g_in.mouseY, c.x, c.y, c.w, shownH + c.padY * 2.0f);
        const bool inSub = c.subX1 > c.subX0 && pointIn(g_in.mouseX, g_in.mouseY, c.subX0, c.subY0, c.subX1 - c.subX0, c.subY1 - c.subY0);
        if (!inside && !inSub) p->open = false;
    }
    if (p && p->open && g_popCurN < 8) g_popCur[g_popCurN++] = PopRect{c.x, c.y, c.w, shownH + c.padY * 2.0f, g_popupTop + 1};
    // A popup opened from inside another one (a right-click menu on a row of an open list): a press in it is inside its parent too,
    // so the parent stays open while it is used, as in Dear ImGui.
    if (p && p->open && g_popupTop > 0) {
        PopupCtx& pc = g_popupStack[g_popupTop - 1];
        const float x0 = c.x, y0 = c.y, x1 = c.x + c.w, y1 = c.y + shownH + c.padY * 2.0f;
        if (pc.subX1 <= pc.subX0) { pc.subX0 = x0; pc.subY0 = y0; pc.subX1 = x1; pc.subY1 = y1; }
        else { pc.subX0 = std::min(pc.subX0, x0); pc.subY0 = std::min(pc.subY0, y0); pc.subX1 = std::max(pc.subX1, x1); pc.subY1 = std::max(pc.subY1, y1); }
    }
    g_lay = c.lay;   // restore parent layout
}

bool BeginPopup(const char* id) {
    const int pid = hashLabel(id);
    if (id) if (PopupSlot* p = popupSlot(pid, false); p && p->open && !p->name[0]) std::snprintf(p->name, sizeof p->name, "%s", id);   // (opened by id: the name for IsPopupOpen)
    return beginPopupBody(pid);   // (which uses up the SetNextWindow* calls made for it, open or not: Dear ImGui's rule)
}
// By id (what GetID(name) gives, which is also how a named popup is keyed): the popup opened with the same name or id.
void OpenPopup(unsigned id, int) {
    PopupSlot* p = popupSlot((int)id, true);
    if (p && !p->open) p->opened = g_frameCount;
    if (p) openPopupAtPointer(*p);
}
bool BeginPopupEx(unsigned id, int flags) { (void)flags; return beginPopupBody((int)id); }

bool IsPopupOpen(const char* name) {
    if (!name) return false;
    const PopupSlot* p = popupSlot(hashLabel(name), false);
    if (p && p->open) return true;
    // Asked outside every window (after the frame, as tests and hosts do) about a popup opened inside one: its id took in that window, so it
    // is found by the name it was opened or begun with.
    if (!g_lay.active) for (const PopupSlot& q : g_popups) if (q.used && q.open && q.name[0] && std::strcmp(q.name, name) == 0) return true;
    return false;
}

static bool g_modalNoTitle = false;   // BeginPopupModal(.., Window_NoTitleBar): no title line
static bool g_modalAutoFit = false;   // BeginPopupModal(.., Window_AlwaysAutoResize): the box is its content's size
bool BeginPopupModal(const char* name, bool* open, int flags) {
    g_modalNoTitle = (flags & Window_NoTitleBar) != 0; g_modalAutoFit = (flags & Window_AlwaysAutoResize) != 0;
    const bool r = BeginPopupModal(name, open);
    g_modalNoTitle = false; g_modalAutoFit = false;
    return r;
}
bool BeginPopupModal(const char* name, bool* open) {
    if (!name) return false;   // (outside any window too: a modal is a top-level window in Dear ImGui, begun wherever the code is)
    const int id = hashLabel(name);
    PopupSlot* p = popupSlot(id, false);
    // Not open: the SetNextWindow* calls made for it are used up all the same, as Dear ImGui's BeginPopupModal does; they reached the
    // next modal instead (the launcher's closed New Project dialog left 820 x 680 for "Close OkaySpace?", and for the corner toast).
    if (!p || !p->open) { clearNextWindowData(); if (open) *open = false; return false; }
    p->modal = true;
    if (!p->name[0]) std::snprintf(p->name, sizeof p->name, "%s", name);
    if (g_modalAutoFit) {
        // AlwaysAutoResize: the box is as big as last frame's content in both directions (no 320-pixel floor, no size left over from a
        // SetNextWindowSize meant for something else); only a size given to it in this frame's SetNextWindowSize counts, axis by axis,
        // as in Dear ImGui. (The launcher's "Close OkaySpace?" box was 820 x 680 around one line and three buttons.)
        p->fixedW = false; p->fixedH = 0.0f; p->leastW = false;
        const float* wSlot = floatState(id ^ 0x9091, 0.0f);
        p->w = *wSlot > 0.0f ? *wSlot : 320.0f;
    }
    if (g_nextWinSize.set) {   // SetNextWindowSize before a modal sets its width (the height follows the content); the position is always the centre
        // An AlwaysAutoResize modal takes the width as its least: a longer line makes it grow to hold the line (beginPopupBody), as Dear
        // ImGui's auto-fit does after the frame the size is given on (the editor's Project panel Delete dialog ran its text past the edge).
        if (g_nextWinSize.x > 0.0f && std::isfinite(g_nextWinSize.x)) { p->w = g_nextWinSize.x < 120.0f ? 120.0f : (g_dispW > 0.0f && g_nextWinSize.x > g_dispW - 16.0f ? g_dispW - 16.0f : g_nextWinSize.x); p->fixedW = !g_modalAutoFit; p->leastW = g_modalAutoFit; if (p->leastW && p->shownW > p->w) p->w = std::min(p->shownW, g_dispW > 32.0f ? g_dispW - 16.0f : p->shownW); }
        // a height too (Dear ImGui sizes the modal to it; the editor's file browser lays its list out from GetContentRegionAvail().y)
        if (g_nextWinSize.y > 0.0f && std::isfinite(g_nextWinSize.y)) p->fixedH = g_dispH > 0.0f && g_nextWinSize.y > g_dispH - 16.0f ? g_dispH - 16.0f : g_nextWinSize.y;
        g_nextWinSize.set = false;
    }
    g_nextWinPos.set = false;   // consumed: it must not move the next window
    if (p->w <= 0.0f) p->w = 320.0f;
    if (g_in.escape) { p->open = false; if (open) *open = false; return false; }
    const float pad = g_popupPadY >= 0.0f ? g_popupPadY : std::clamp(g_childPadY >= 0.0f && std::isfinite(g_childPadY) ? g_childPadY : (std::isfinite(g_theme.windowPadding) ? g_theme.windowPadding : 14.0f), 6.0f, 40.0f);   // as beginPopupBody pads it
    float* hSlot = floatState(id ^ 0x9090, rowH() * 3.0f);
    if (p->fixedH > 0.0f) *hSlot = std::max(0.0f, p->fixedH - 2.0f * pad);   // centred by the height it was given
    const float titleH = rowH() + 4.0f;
    if (g_dispW > 0.0f && g_dispH > 0.0f) {   // centre it, using last frame's measured height
        p->x = (g_dispW - p->w) * 0.5f;
        const float shown = (p->fixedH > 0.0f || g_dispH <= 64.0f) ? *hSlot : std::min(*hSlot, g_dispH - 16.0f - 2.0f * pad);   // a taller one scrolls (beginPopupBody)
        p->y = (g_dispH - (shown + pad * 2.0f)) * 0.5f;
        if (p->y < 0.0f) p->y = 0.0f;
    }
    // Dim and block everything behind it.
    if (g_dispW > 0.0f && g_dispH > 0.0f) {
        registerOverlay(0.0f, 0.0f, g_dispW, g_dispH, true);
        g_toOverlay = true;
        const unsigned char dim[4] = {0, 0, 0, 140};
        quad(0.0f, 0.0f, g_dispW, g_dispH, pick(Col_ModalWindowDimBg, dim));
        g_toOverlay = false;
    }
    if (!beginPopupBody(id)) return false;
    (void)titleH;
    const VisLabel shown(name);
    const bool showTitle = !g_modalNoTitle && shown.b[0] != 0;   // an empty title ("##id") or NoTitleBar: no title line and no rule under it
    if (showTitle) Text(static_cast<const char*>(shown.b));
    if (open && showTitle) {   // a close button at the top-right of the title line
        const float bx = p->x + p->w - pad - rowH(), by = p->y + pad;
        if (Button(id ^ 0x58, bx, by, rowH(), rowH(), "x")) { p->open = false; *open = false; }
    }
    if (showTitle) Separator();
    return true;
}


namespace { int g_comboCloseId = 0; }   // a press on an open combo's box: the release closes it instead of reopening it

// A combo whose list is whatever the caller draws: the box shows `preview`; while it is open the content between
// BeginCombo and EndCombo (usually Selectable rows) fills a popup under the box, at least as wide as the box and as wide as its longest row
// (Dear ImGui's combo; capped to the display), and as tall as its rows, or as the room beside the box with its rows scrolling.
bool BeginCombo(const char* label, const char* preview) {
    if (!g_lay.active) return false;
    const int id = hashLabel(label);
    const VisLabel vis(label);   // the "##id" part is not shown
    LabelColumn lc(label);       // StyleVar_LabelColumn: the label in the column, the box after it
    const float h = rowH(), s = g_theme.textScale, b = g_theme.borderPx;
    const float lw = !lc.on && visW(label) > 0.0f ? visW(label) + 8.0f : 0.0f;
    float w = availW();
    // an explicit width is the box's; the label is extra (with StyleVar_FramedWidgets the views pass the whole row's width, label included)
    if (lw > 0.0f && widthOverridden() && !g_framedWidgets) { const float room = realAvailW(); w = w + lw < room ? w + lw : room; }
    float x, y; place(w, h, x, y);
    lc.placed(y, h);
    float boxW = w - lw; if (boxW < 48.0f) boxW = 48.0f;
    PopupSlot* ps = popupSlot(id ^ 0x77ca, true);
    // A press counts only when nothing lies over the box (hit()): a popup over it (an Inspector field's prefab menu over the Axis list
    // below the field) takes the click; the box used to open its list under the menu and the menu's row never got it (seen in the real
    // editor). The hover look stays the pointer in the box, as before.
    const bool insideBox = hitOverlay(x, y, boxW, h) && inClip();
    const bool takesPress = insideBox && ((ps && ps->open) || hit(x, y, boxW, h));   // its own open list may lie over it: it still closes it
    g_lastId = id; if (insideBox) g_hot = id;
    if (g_active == id) {
        if (g_released) {
            if (insideBox && ps) {
                if (g_comboCloseId == id) ps->open = false;
                else if (!ps->open) {
                    ps->open = true; ps->x = x; ps->y = y + h; ps->w = std::max(boxW, g_popupW); g_openPopupThisFrame = ps->id;
                    ps->combo = true; ps->atPointer = false; ps->boxTop = y; ps->boxRight = x + boxW;
                }   // a pushed PopupWidth wider than the box widens the list (Dear ImGui fits it to its content)
            }
            g_comboCloseId = 0; g_active = 0;
        }
    } else if (takesPress && g_pressed) { g_active = id; g_comboCloseId = (ps && ps->open) ? id : 0; }
    if (navItem(id, x, y, boxW, h, rnd()) && ps) {   // Tab reaches it; Space or Enter opens (or closes) its list
        if (ps->open) ps->open = false;
        else { ps->open = true; ps->x = x; ps->y = y + h; ps->w = std::max(boxW, g_popupW); g_openPopupThisFrame = ps->id; ps->combo = true; ps->atPointer = false; ps->boxTop = y; ps->boxRight = x + boxW; }
    }
    const bool open = ps && ps->open;
    if (g_framedWidgets) framedComboBox(x, y, boxW, h, insideBox, preview);
    else comboBox(id, x, y, boxW, h, insideBox, open, preview);
    (void)b;
    if (lw > 0.0f) drawText(x + boxW + 8.0f, y + (h - textH()) * 0.5f, vis.b, s, g_theme.text);
    lc.finish();   // (before the list's body begins: it has its own layout)
    if (!ps) return false;
    const bool shown = beginPopupBody(ps->id);
    if (shown) { g_lay.prevX = x; g_lay.prevY = y; g_lay.prevW = boxW; g_lay.prevH = h; }   // GetItemRect right after BeginCombo is the box
    return shown;
}

void EndCombo() { EndPopup(); }

bool BeginPopupContextItem(const char* id) {
    const int pid = id ? hashLabel(id) : (hashLabel("##ctxitem") ^ g_lastId);
    // Right-click on the last-issued widget opens the popup at the cursor.
    // hit() is the test a left click on that widget passes: inside it, inside the clip (not scrolled out of its child), not
    // under a window in front, not in a disabled block, not under an open overlay.
    if (g_lay.active && g_rPressed && hit(g_lay.prevX, g_lay.prevY, g_lay.prevW, g_lay.prevH)) {
        PopupSlot* p = popupSlot(pid, true);
        if (p) { openPopupAtPointer(*p); std::snprintf(p->name, sizeof p->name, "%s", id ? id : ""); }
    }
    return beginPopupBody(pid);
}

} // namespace OkayUI

// ---- What belongs to one context (OkayUI_ContextState.hpp: each context keeps its own copy of these) ----
namespace OkayUI {
OKAYUI_CONTEXT_STATE(
    OKAYUI_CTX_VAR(g_barReserved),
    OKAYUI_CTX_VAR(g_topBarNow),
    OKAYUI_CTX_VAR(g_topBarPrev),
    OKAYUI_CTX_VAR(g_barPrev),
    OKAYUI_CTX_VAR(g_barNow),
    OKAYUI_CTX_VAR(g_barFrame),
    OKAYUI_CTX_VAR(g_curBar),
    OKAYUI_CTX_VAR(g_altAlone),
    OKAYUI_CTX_VAR(g_barOpenReq),
    OKAYUI_CTX_VAR(g_barKbOpen),
    OKAYUI_CTX_VAR(g_barKeyFrame),
    OKAYUI_CTX_VAR(g_barSavedLay),
    OKAYUI_CTX_VAR(g_comboCloseId),
    OKAYUI_CTX_VAR(g_popupRowH),
    OKAYUI_CTX_VAR(g_popupPadAsk),
    OKAYUI_CTX_VAR(g_modalNoTitle),
    OKAYUI_CTX_VAR(g_modalAutoFit))
} // namespace OkayUI
