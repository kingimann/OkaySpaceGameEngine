// OkayUI docking: the dock space, tab strips, splitters, drag to float / dock, drop-target preview.
// The data model is in OkayUIDockLayout.cpp. See okay/UI/OkayUIDock.hpp.
#include "OkayUI_ContextState.hpp"
#include "okay/UI/OkayUIDock.hpp"
#include "okay/UI/OkayUIDockBuilder.hpp"
#include "OkayUIInternal.hpp"   // g_framePadX: a pushed StyleVar_FramePadding (x) is the tabs' text inset
#include "okay/UI/OkayUITabFit.hpp"   // SetDockTabIcons: which tabs show their icon only

#include <algorithm>
#include <cstring>
#include <cmath>
#include <map>

namespace OkayUI {

namespace {

bool In(const Rect& r, Vec2 p) { return p.x >= r.x && p.y >= r.y && p.x < r.x + r.w && p.y < r.y + r.h; }
Vec2 V(float x, float y) { return Vec2{x, y}; }

unsigned HashName(const std::string& s) {
    unsigned h = 2166136261u;
    for (unsigned char c : s) { h ^= c; h *= 16777619u; }
    return h;
}
/// The visible part of a window name: ImGui style "Title##id" shows "Title".
std::string Display(const std::string& name) {
    const size_t p = name.find("##");
    return p == std::string::npos ? name : name.substr(0, p);
}

struct TabRect { std::string name; int node = 0; int index = 0; Rect r, close; float ideal = 0.0f; float shownX = 0.0f; bool iconOnly = false; };   // shownX: where it is drawn (DockTabInfo::shown); iconOnly: no label (SetDockTabIcons)

float TabTextInset();
// The room a tab's label has (before its close box), and whether the label is longer than that (it is drawn ending in "...").
float TabLabelRoom(const TabRect& t) { return t.r.w - t.close.w - TabTextInset(); }
bool TabLabelCut(const TabRect& t) { return t.iconOnly || ui_core::labelW(Display(t.name).c_str()) > TabLabelRoom(t); }

struct Ctx {
    DockLayout layout;
    long long spaceFrame = -10;
    Rect area;
    float tabH = 24.0f;
    std::vector<TabRect> tabs;
    std::vector<std::pair<int, float>> reserve;   // leaf -> width kept free at the right end of its strip (SetDockTrailingReserve)
    std::vector<Rect> floatPrev, floatCur;
    std::vector<std::string> closed;
    bool tabIcons = false;   // SetDockTabIcons: the host draws an icon on each tab, so a tab whose label does not fit shows its icon only
    DockLook look;           // SetDockLook: the seamless look, the gap between tabs and the strip's insets (all off by default)

    // TabPress: a tab is held (a move inside its strip reorders); TabDrag: a docked tab pulled out of its strip, still docked where it was
    // until the button comes up (a drop docks it, a release away from every target floats it, Escape or the right button cancels);
    // WinDrag: a floating window dragged by its title; Cancelled: waiting for the left button to come up after a cancel.
    enum Kind { None, Splitter, TabPress, TabDrag, WinDrag, Cancelled } kind = None;
    Vec2 dragSize{0, 0};          // the size a dragged tab's window would float at
    float tabW = 0.0f;            // the dragged tab's width (its ghost under the pointer)
    int splitNode = 0;
    float grabOff = 0.0f;
    std::string dragWin;
    Vec2 press, grab;
    bool moving = false, fromTab = false;
    int pressNode = 0;
    DockDropInfo drop;

    // the DockBegin in progress
    bool inBegin = false, began = false, clipped = false, floating = false;
    // A DockBegin that opened no window (a tab that is not the chosen one, a closed window, a leaf with no room) holds an empty clip
    // until its DockEnd. A host that ignores the result and goes on (Dear ImGui lets it: the window is hidden, its items are skipped)
    // makes no widget here either, but what it draws straight onto the draw list had no window and no clip: it landed at the display's
    // top-left corner, over everything (the editor's Inspector behind the Lighting tab, owner 2026-12-09).
    bool noWindowClip = false;
    std::string curName;
    bool* pOpen = nullptr;
    // Dear ImGui's rule: a docked window that is not submitted (its Begin not called) has no tab that frame. The frame each window last
    // called DockBegin; a window seen this frame or the one before is "submitted".
    // Keyed by the window's "###" id when it has one ("Console  [x 3]###Console" and "Console###Console" are one window whose title text
    // changes), so a title that changes between frames does not make its window look closed for a frame.
    std::map<std::string, long long> seen;
    // Where each tab was drawn last frame (its leaf and x): a tab whose slot moved slides there over a few frames instead of jumping.
    struct Slide { int node = 0; float x = 0.0f; long long frame = 0; };
    std::map<std::string, Slide> slide;
    // A docked tab closed with its cross leaves the layout; the tabs it shared its leaf with are kept here, so when the window is opened
    // again (its DockBegin runs once more) it goes back into that group as a tab, as Dear ImGui's closed windows keep their dock node.
    std::map<std::string, std::vector<std::string>> closedHome;
    int runFrames = 0;                  // frames in a row DockSpace has run (the first one comes before any DockBegin: nothing is known closed)
    // A splitter lights on hover only once the pointer has moved since the splitters last moved: after a drop, a divider that lands under
    // a pointer standing still is not lit as if it were being dragged (owner's picture, 2026-11-29).
    bool hoverArmed = false;
    Vec2 lastMouse{-1.0e9f, -1.0e9f};
    std::vector<Rect> lastSplitters;
    // The tabs of a leaf the person sees (its windows drawn now): a leaf whose only visible tab is dragged is no target for that tab.
    int VisibleTabs(const DockLayout::Node& n) const { int k = 0; for (const std::string& t : n.tabs) if (Submitted(t)) ++k; return k; }
    static std::string SeenKey(const std::string& name) { const size_t at = name.find("###"); return at == std::string::npos ? name : name.substr(at); }
    bool Submitted(const std::string& name) const {
        const auto it = seen.find(SeenKey(name));
        return it != seen.end() && it->second >= (long long)GetFrameCount() - 1;
    }
};
Ctx& C() { static Ctx c; return c; }
// A step from colour `a` toward `b` (each byte, alpha too): the seamless strip's shade.
Color32 ColorLerp(Color32 a, Color32 b, float t) {
    Color32 out = 0;
    for (int k = 0; k < 32; k += 8) {
        const float x = (float)((a >> k) & 0xffu), y = (float)((b >> k) & 0xffu);
        out |= ((Color32)(x + (y - x) * t + 0.5f) & 0xffu) << k;
    }
    return out;
}
float TabTextInset() { return ui_core::g_framePadX >= 0.0f && std::isfinite(ui_core::g_framePadX) ? std::min(ui_core::g_framePadX, 64.0f) : 10.0f; }

void BuildTabs(Ctx& c) {
    c.tabs.clear();
    // a pushed StyleVar_FramePadding (x) is the text's inset on each side of a tab (Dear ImGui's tabs: room for an icon the host draws there)
    const float pad = TabTextInset(), closeW = c.look.tabCloseWidth > 0.0f ? std::min(c.look.tabCloseWidth, c.tabH) : c.tabH * 0.7f;
    // Windows not submitted get no tab, as in Dear ImGui, not even on a layout's first frame (DockSpace runs before the DockBegin calls, so
    // the strips are empty for that one frame): a tab of a closed window has nothing behind it. The editor's right column showed empty Stats
    // and Lighting tabs once the Inspector was closed, and on a slow first frame at launch.
    for (const DockLayout::Node& n : c.layout.Nodes()) {
        if (n.IsSplit() || n.tabs.empty() || n.noTabBar || n.rect.w <= 0.0f || n.rect.h <= 0.0f) continue;   // no strip in a leaf with no room
        float keep = 0.0f;
        for (const auto& rv : c.reserve) if (rv.first == n.id) keep = rv.second;
        keep = std::max(0.0f, std::min(keep, n.rect.w * 0.5f));
        std::vector<float> w;
        float total = 0.0f;
        auto shown = [&](const std::string& t) { return c.Submitted(t); };
        float rpad = c.look.tabRightPad > 0.0f ? c.look.tabRightPad : pad;   // SetDockLook: the room after the text
        auto measure = [&] {
            w.clear(); total = 0.0f;
            for (const std::string& t : n.tabs) { const float tw = shown(t) ? CalcTextSize(Display(t).c_str()).x + pad + rpad + closeW : 0.0f; w.push_back(tw); total += tw; }
        };
        measure();
        // SetDockLook: the first tab starts `stripInset` in and tabs stand `tabGap` apart; that room is taken off what the tabs share.
        int shownCount = 0;
        for (const std::string& t : n.tabs) if (shown(t)) ++shownCount;
        const float inset = std::min(c.look.stripInset, n.rect.w * 0.25f);
        float tabGap = c.look.tabGap;
        if (total + tabGap * (float)std::max(0, shownCount - 1) > n.rect.w - keep - inset && (tabGap > 0.0f || c.look.tabRightPad > 0.0f)) {
            // squeezed: the look's extra room (the gaps between tabs, the room after each name) goes before any name is cut or dropped
            tabGap = 0.0f;
            rpad = std::min(rpad, 4.0f);
            measure();
        }
        const float gaps = shownCount > 1 ? tabGap * (float)(shownCount - 1) : 0.0f;
        const float room = std::max(1.0f, n.rect.w - keep - inset - std::min(gaps, n.rect.w * 0.25f));
        const float gap = shownCount > 1 ? std::min(gaps, n.rect.w * 0.25f) / (float)(shownCount - 1) : 0.0f;
        const float scale = total > room && total > 0.0f ? room / total : 1.0f;
        // With the host's icons (SetDockTabIcons): a tab whose whole label does not fit drops its label and keeps the icon's room (the
        // left inset, which holds the icon) and the close box; the room it gives back keeps the other labels whole (editor UI audit, item 9).
        tabfit::TabFit fit;
        if (c.tabIcons && total > room) {
            std::vector<float> icon;
            for (size_t i = 0; i < n.tabs.size(); ++i) icon.push_back(w[i] > 0.0f ? std::min(w[i], pad + closeW) : 0.0f);
            fit = tabfit::FitTabs(w, icon, room, (std::size_t)std::max(0, n.active));   // the chosen tab keeps its name
        }
        float x = n.rect.x + inset;
        const float stripH = std::min(c.tabH, n.rect.h), top = std::min(c.look.tabTopGap, stripH * 0.4f);
        for (size_t i = 0; i < n.tabs.size(); ++i) {
            if (!shown(n.tabs[i])) continue;
            TabRect t;
            t.name = n.tabs[i]; t.node = n.id; t.index = (int)i;
            const bool fitted = i < fit.width.size();
            const float tw = fitted ? fit.width[i] : w[i] * scale;
            t.iconOnly = fitted && fit.iconOnly[i];
            t.r = Rect{x, n.rect.y + top, tw, stripH - top};
            const float cw = std::min(closeW, tw * 0.4f);
            t.close = Rect{x + tw - cw, t.r.y, cw, t.r.h};
            t.ideal = w[i];
            t.shownX = x;
            c.tabs.push_back(t);
            x += tw + gap;
        }
    }
}
// A leaf none of whose windows is drawn (closed panels kept in the layout so they come back to their group) takes no room: its sibling has
// the whole split, and it comes back in its place when one of them is drawn again. Owner, 2026-11-29: after a tab was moved out of such a
// leaf, an empty area with a bare tab strip was left in the bottom row. Worked out at every rebuild, so a drop that empties a leaf hides it
// in the same frame. Until the dock has run two frames in a row nothing is known closed (DockSpace comes before the first DockBegin).
void UpdateHidden(Ctx& c) {
    const bool know = c.runFrames >= 2;
    std::vector<std::pair<int, bool>> hide;
    for (const DockLayout::Node& n : c.layout.Nodes()) {
        if (n.IsSplit()) continue;
        bool drawn = !know || n.tabs.empty();
        for (const std::string& t : n.tabs) if (c.Submitted(t)) { drawn = true; break; }
        hide.push_back({n.id, !drawn});
    }
    for (const auto& h : hide) c.layout.SetHidden(h.first, h.second);
}
void Rebuild(Ctx& c) { UpdateHidden(c); c.layout.Compute(c.area, c.tabH); BuildTabs(c); }
// A window opened again after its tab was closed goes back into the group it was closed from (when one of that group's tabs is still
// docked), chosen. True when it did.
bool ReturnHome(Ctx& c, const std::string& name) {
    const auto home = c.closedHome.find(name);
    if (home == c.closedHome.end()) return false;
    bool back = false;
    for (const std::string& o : home->second) {
        const int leaf = c.layout.NodeOf(o);
        if (leaf && c.layout.Dock(name, leaf, DockSide_Center)) { c.layout.SetActive(name); Rebuild(c); back = true; break; }
    }
    c.closedHome.erase(home);
    return back;
}

// The guide tiles a drag shows: five over the leaf under the pointer (centre = join its tabs, the four sides = split it) and four at the
// middle of the dock area's edges (dock along the whole edge). The tile under the pointer is the target; elsewhere the leaf's region
// decides (its outer quarter on each side splits, the rest joins).
float GuideTile(const Rect& r) { return std::max(14.0f, std::min(30.0f, std::min(r.w, r.h) / 5.0f)); }
Rect LeafGuide(const Rect& r, DockSide side) {
    const float s = GuideTile(r), g = s + 5.0f;
    const float cx = r.x + r.w * 0.5f, cy = r.y + r.h * 0.5f;
    const float dx = side == DockSide_Left ? -g : side == DockSide_Right ? g : 0.0f, dy = side == DockSide_Top ? -g : side == DockSide_Bottom ? g : 0.0f;
    return Rect{cx + dx - s * 0.5f, cy + dy - s * 0.5f, s, s};
}
Rect RootGuide(const Rect& a, DockSide side) {
    const float s = std::max(14.0f, std::min(30.0f, std::min(a.w, a.h) / 8.0f)), m = 8.0f;
    switch (side) {
        case DockSide_Left:  return Rect{a.x + m, a.y + a.h * 0.5f - s * 0.5f, s, s};
        case DockSide_Right: return Rect{a.x + a.w - m - s, a.y + a.h * 0.5f - s * 0.5f, s, s};
        case DockSide_Top:   return Rect{a.x + a.w * 0.5f - s * 0.5f, a.y + m, s, s};
        default:             return Rect{a.x + a.w * 0.5f - s * 0.5f, a.y + a.h - m - s, s, s};
    }
}
Rect RootPreview(const Rect& a, DockSide s) {
    const float fw = a.w * 0.25f, fh = a.h * 0.25f;
    return s == DockSide_Left ? Rect{a.x, a.y, fw, a.h} : s == DockSide_Right ? Rect{a.x + a.w - fw, a.y, fw, a.h}
         : s == DockSide_Top ? Rect{a.x, a.y, a.w, fh} : Rect{a.x, a.y + a.h - fh, a.w, fh};
}
Rect LeafPreview(Ctx& c, const DockLayout::Node* n, DockSide side) {
    const Rect& r = n->rect;
    const Rect cr = c.layout.ContentRect(n->id);
    switch (side) {
        case DockSide_Left:   return Rect{r.x, cr.y, r.w * 0.5f, cr.h};
        case DockSide_Right:  return Rect{r.x + r.w * 0.5f, cr.y, r.w * 0.5f, cr.h};
        case DockSide_Top:    return Rect{r.x, cr.y, r.w, cr.h * 0.5f};
        case DockSide_Bottom: return Rect{r.x, cr.y + cr.h * 0.5f, r.w, cr.h * 0.5f};
        default:              return r;
    }
}
bool RootSplit(const Ctx& c) {
    const DockLayout::Node* r = c.layout.Find(c.layout.Root());
    return r && !(!r->IsSplit() && r->tabs.empty());
}

DockDropInfo EvalDrop(Ctx& c, Vec2 m) {
    DockDropInfo d;
    d.window = c.dragWin;
    const Rect& a = c.area;
    if (!In(a, m)) return d;
    const int root = c.layout.Root();
    if (!c.layout.Shown(root)) {   // every window of the dock is closed: the whole area is one target, the window fills it
        d.active = true; d.node = root; d.side = DockSide_Left; d.rootEdge = true; d.preview = a;
        return d;
    }
    if (RootSplit(c)) {
        DockSide s = DockSide_Center;
        const float band = 10.0f;   // the guide tiles at the middle of each edge, and a thin band along the edge
        for (DockSide e : {DockSide_Left, DockSide_Right, DockSide_Top, DockSide_Bottom}) if (In(RootGuide(a, e), m)) s = e;
        if (s == DockSide_Center) {
            if (m.x < a.x + band) s = DockSide_Left;
            else if (m.x >= a.x + a.w - band) s = DockSide_Right;
            else if (m.y < a.y + band) s = DockSide_Top;
            else if (m.y >= a.y + a.h - band) s = DockSide_Bottom;
        }
        if (s != DockSide_Center) { d.active = true; d.node = root; d.side = s; d.rootEdge = true; d.preview = RootPreview(a, s); return d; }
    }
    const int leaf = c.layout.LeafAt(m.x, m.y);
    if (!leaf) return d;
    const DockLayout::Node* n = c.layout.Find(leaf);
    const Rect& r = n->rect;
    d.active = true; d.node = leaf; d.side = DockSide_Center; d.preview = r;
    if (n->tabs.empty()) return d;
    const Rect cr = c.layout.ContentRect(leaf);
    for (DockSide e : {DockSide_Center, DockSide_Left, DockSide_Right, DockSide_Top, DockSide_Bottom})
        if (In(LeafGuide(cr, e), m)) { d.side = e; d.preview = LeafPreview(c, n, e); return d; }
    const float th = n->noTabBar ? 0.0f : c.tabH;
    if (m.y < r.y + th) return d;                   // over the tab strip: join the tabs
    const float u = (m.x - r.x) / std::max(1.0f, r.w), v = (m.y - (r.y + th)) / std::max(1.0f, r.h - th);
    const float dl = u, dr = 1.0f - u, dt = v, db = 1.0f - v;
    const float best = std::min(std::min(dl, dr), std::min(dt, db));
    if (best >= 0.25f) return d;
    d.side = best == dl ? DockSide_Left : best == dr ? DockSide_Right : best == dt ? DockSide_Top : DockSide_Bottom;
    d.preview = LeafPreview(c, n, d.side);
    return d;
}

// One guide tile: a rounded card with a small picture of the result (the pane it would fill, or a tab strip for the centre), lit in the
// accent when it is the target.
void GuideTileDraw(const DrawList& fg, const Rect& t, DockSide side, bool on) {
    const Color32 acc = GetColorU32(Col_Accent), card = GetColorU32(Col_PopupBg), line = GetColorU32(Col_Border), ink = GetColorU32(Col_Text, 0.55f);
    const float rd = std::min(6.0f, t.w * 0.22f);
    fg.AddRectFilled(V(t.x + 1.0f, t.y + 2.0f), V(t.x + t.w + 1.0f, t.y + t.h + 2.0f), 0x40000000u, rd);   // a soft shadow
    fg.AddRectFilled(V(t.x, t.y), V(t.x + t.w, t.y + t.h), on ? acc : card, rd);
    fg.AddRect(V(t.x, t.y), V(t.x + t.w, t.y + t.h), on ? acc : line, rd, 1.0f);
    const float p = std::max(3.0f, t.w * 0.18f);
    const Rect in{t.x + p, t.y + p, t.w - 2.0f * p, t.h - 2.0f * p};
    const Color32 fillC = on ? GetColorU32(Col_PopupBg) : acc, edge = on ? GetColorU32(Col_PopupBg) : ink;
    fg.AddRect(V(in.x, in.y), V(in.x + in.w, in.y + in.h), edge, 2.0f, 1.0f);
    Rect f = in;
    switch (side) {
        case DockSide_Left:   f.w *= 0.5f; break;
        case DockSide_Right:  f.x += f.w * 0.5f; f.w *= 0.5f; break;
        case DockSide_Top:    f.h *= 0.5f; break;
        case DockSide_Bottom: f.y += f.h * 0.5f; f.h *= 0.5f; break;
        default:              f.h = std::max(2.0f, in.h * 0.3f); break;   // the centre: a tab strip on top
    }
    fg.AddRectFilled(V(f.x, f.y), V(f.x + f.w, f.y + f.h), fillC, 1.5f);
}

void DrawGuides(Ctx& c, const DockDropInfo& d) {
    const DrawList& fg = GetForegroundDrawList();
    const Color32 acc = GetColorU32(Col_Accent);
    const float rr = std::min(8.0f, std::max(2.0f, Style().radiusSmall));
    if (d.floats) {   // no target: the window would float here (a lighter, outlined rectangle under the pointer)
        const Rect& f = d.preview;
        fg.AddRectFilled(V(f.x, f.y), V(f.x + f.w, f.y + f.h), ColorMulAlpha(acc, 0.10f), rr);
        fg.AddRect(V(f.x, f.y), V(f.x + f.w, f.y + f.h), ColorMulAlpha(acc, 0.85f), rr, 1.5f);
    } else {          // the exact area the window will fill, inset a little so the panes around it stay readable
        const Rect& p = d.preview;
        fg.AddRectFilled(V(p.x + 3.0f, p.y + 3.0f), V(p.x + p.w - 3.0f, p.y + p.h - 3.0f), GetColorU32(Col_DockingPreview), rr);   // the accent at 30% unless a program set it
        fg.AddRect(V(p.x + 3.0f, p.y + 3.0f), V(p.x + p.w - 3.0f, p.y + p.h - 3.0f), acc, rr, 2.0f);
    }
    // the guide tiles: at the dock area's edges, and over the leaf under the pointer
    const Vec2 m = GetMousePos();
    if (!In(c.area, m) || !c.layout.Shown(c.layout.Root())) return;
    if (RootSplit(c))
        for (DockSide e : {DockSide_Left, DockSide_Right, DockSide_Top, DockSide_Bottom})
            GuideTileDraw(fg, RootGuide(c.area, e), e, d.active && d.rootEdge && d.side == e);
    const int leaf = c.layout.LeafAt(m.x, m.y);
    const DockLayout::Node* n = leaf ? c.layout.Find(leaf) : nullptr;
    if (!n || n->IsSplit() || n->tabs.empty()) return;
    if (!d.active && !d.floats) return;
    const Rect cr = c.layout.ContentRect(n->id);
    const bool ownOnly = c.layout.NodeOf(c.dragWin) == n->id && c.VisibleTabs(*n) <= 1;   // its own leaf with no other tab shown: nothing to show
    if (ownOnly) return;
    {   // a card behind the cross of five tiles
        const Rect l = LeafGuide(cr, DockSide_Left), r = LeafGuide(cr, DockSide_Right), t = LeafGuide(cr, DockSide_Top), b = LeafGuide(cr, DockSide_Bottom);
        const float pad = 5.0f;
        fg.AddRectFilled(V(l.x - pad, t.y - pad), V(r.x + r.w + pad, b.y + b.h + pad), ColorMulAlpha(GetColorU32(Col_PopupBg), 0.72f), 10.0f);
    }
    for (DockSide e : {DockSide_Center, DockSide_Left, DockSide_Right, DockSide_Top, DockSide_Bottom})
        GuideTileDraw(fg, LeafGuide(cr, e), e, d.active && !d.rootEdge && d.node == n->id && d.side == e);
}

// The dragged tab, under the pointer: a raised chip with its name, so it is clear what is being moved.
void DrawTabGhost(Ctx& c, Vec2 m) {
    const DrawList& fg = GetForegroundDrawList();
    const std::string label = Display(c.dragWin);
    const Vec2 ts = CalcTextSize(label.c_str());
    const float w = std::max(c.tabW, ts.x + 2.0f * TabTextInset()), h = c.tabH;
    const float x = m.x - std::min(c.grab.x, w - 8.0f), y = m.y - std::min(c.grab.y, h - 4.0f);
    const float rd = std::min(6.0f, h * 0.3f);
    fg.AddRectFilled(V(x + 2.0f, y + 3.0f), V(x + w + 2.0f, y + h + 3.0f), 0x50000000u, rd);
    fg.AddRectFilled(V(x, y), V(x + w, y + h), ColorMulAlpha(GetColorU32(Col_PopupBg), 0.94f), rd);
    fg.AddRect(V(x, y), V(x + w, y + h), GetColorU32(Col_Accent), rd, 1.5f);
    fg.AddText(V(x + (w - ts.x) * 0.5f, y + (h - ts.y) * 0.5f), GetColorU32(Col_Text), label.c_str());
}

} // namespace

DockLayout& GetDockLayout() { return C().layout; }
DockDropInfo GetDockDrop() { return C().drop; }

void DockReset() {
    Ctx& c = C();
    c = Ctx();
    DockBuilderReset();
}

std::string DockSaveLayout() { return C().layout.Save(); }
bool DockLoadLayout(const std::string& blob, int* repairs) {
    Ctx& c = C();
    const bool ok = c.layout.Load(blob, repairs);
    if (ok) { c.kind = Ctx::None; c.drop = DockDropInfo(); c.closedHome.clear(); }   // a new layout: groups of tabs closed before do not apply
    return ok;
}

void ApplyDockNodeEdits();   // OkayUIDockNodes.cpp
void DockSpace(Rect area) {
    ApplyDockNodeEdits();   // writes ported code made to dock-node snapshots since the last frame
    Ctx& c = C();
    const long long frame = GetFrameCount();
    if (c.spaceFrame != frame - 1 && c.spaceFrame != frame) { c.kind = Ctx::None; c.drop = DockDropInfo(); c.runFrames = 0; }   // the dock was not drawn last frame
    if (c.spaceFrame != frame) ++c.runFrames;
    c.spaceFrame = frame;
    c.closed.clear();
    c.floatPrev.swap(c.floatCur);
    c.floatCur.clear();

    const Input& in = GetFrameInput();
    // clip to the display
    float x0 = std::isfinite(area.x) ? area.x : 0.0f, y0 = std::isfinite(area.y) ? area.y : 0.0f;
    float x1 = x0 + (std::isfinite(area.w) ? std::max(0.0f, area.w) : 0.0f), y1 = y0 + (std::isfinite(area.h) ? std::max(0.0f, area.h) : 0.0f);
    if (in.displayW > 0.0f) { x0 = std::max(0.0f, std::min(x0, in.displayW)); x1 = std::max(0.0f, std::min(x1, in.displayW)); }
    if (in.displayH > 0.0f) { y0 = std::max(0.0f, std::min(y0, in.displayH)); y1 = std::max(0.0f, std::min(y1, in.displayH)); }
    c.area = Rect{x0, y0, std::max(0.0f, x1 - x0), std::max(0.0f, y1 - y0)};
    c.tabH = GetFrameHeight();
    for (size_t i = c.reserve.size(); i-- > 0;) if (!c.layout.Find(c.reserve[i].first)) c.reserve.erase(c.reserve.begin() + (std::ptrdiff_t)i);
    if (c.seen.size() > 256)   // (titles with counts in them come and go: forget names not seen for a while)
        for (auto it = c.seen.begin(); it != c.seen.end();) { if (it->second < frame - 600) it = c.seen.erase(it); else ++it; }
    {   // a leaf whose chosen window is not submitted shows its first submitted one instead, as Dear ImGui's dock does; the choice is held
        // (saved as the leaf's choice) and comes back once that window is drawn again (round 7: a panel drawn only after a project opens
        // lost its place as the shown side tab at every restart)
        std::vector<std::string> pick, back;
        for (const DockLayout::Node& n : c.layout.Nodes()) {
            if (n.IsSplit() || n.tabs.empty()) continue;
            const std::string held = c.layout.ChosenHeld(n.id);
            if (!held.empty() && c.Submitted(held)) { back.push_back(held); continue; }
            if (c.Submitted(n.tabs[(size_t)n.active])) continue;
            for (const std::string& t : n.tabs) if (c.Submitted(t)) { pick.push_back(t); break; }
        }
        for (const std::string& t : back) c.layout.SetActive(t);
        for (const std::string& t : pick) c.layout.ShowInstead(t);
    }
    Rebuild(c);

    const Vec2 m = GetMousePos();
    const bool down = in.mouseDown && !in.blocked;
    const bool pressed = IsMouseClicked(0);
    const bool released = IsMouseReleased(0);
    bool underFloat = in.blocked;
    for (const Rect& f : c.floatPrev) if (In(f, m)) underFloat = true;

    // ---- start something ----
    if (c.kind == Ctx::None && pressed && !underFloat) {
        bool done = false;
        for (const TabRect& t : c.tabs) {
            if (In(t.close, m)) {
                const std::string n = t.name;
                if (c.closedHome.size() >= 64) c.closedHome.clear();   // (titles with counts in them come and go)
                std::vector<std::string>& home = c.closedHome[n];
                home.clear();
                if (const DockLayout::Node* leaf = c.layout.Find(t.node)) for (const std::string& o : leaf->tabs) if (o != n) home.push_back(o);
                c.layout.Close(n); c.closed.push_back(n); Rebuild(c); done = true; break;
            }
        }
        if (!done) for (const TabRect& t : c.tabs) {
            if (In(t.r, m)) {
                c.kind = Ctx::TabPress; c.dragWin = t.name; c.pressNode = t.node; c.press = m; c.grab = V(m.x - t.r.x, m.y - t.r.y);
                c.moving = false; c.fromTab = true; done = true; break;
            }
        }
        if (!done) for (const DockLayout::Node& n : c.layout.Nodes()) {
            if (!n.IsSplit()) continue;
            Rect s = c.layout.SplitterRect(n.id);
            if (s.w <= 0.0f || s.h <= 0.0f) continue;   // a half with no room: nothing to drag
            if (n.horizontal) { s.x -= 2.0f; s.w += 4.0f; } else { s.y -= 2.0f; s.h += 4.0f; }
            if (In(s, m)) {
                c.kind = Ctx::Splitter; c.splitNode = n.id;
                const Rect sp = c.layout.SplitterRect(n.id);
                c.grabOff = n.horizontal ? m.x - sp.x : m.y - sp.y;
                break;
            }
        }
    }

    // ---- continue / finish ----
    c.drop = DockDropInfo();
    if (c.kind == Ctx::Splitter) {
        if (!down) c.kind = Ctx::None;
        else {
            const DockLayout::Node* n = c.layout.Find(c.splitNode);
            if (!n || !n->IsSplit()) c.kind = Ctx::None;
            else { c.layout.SetSplitterPos(c.splitNode, (n->horizontal ? m.x : m.y) - c.grabOff); Rebuild(c); }
        }
    } else if (c.kind == Ctx::TabPress) {
        if (!down || !c.layout.Contains(c.dragWin)) c.kind = Ctx::None;
        else if (std::fabs(m.x - c.press.x) > 5.0f || std::fabs(m.y - c.press.y) > 5.0f || c.moving) {
            const DockLayout::Node* n = c.layout.Find(c.layout.NodeOf(c.dragWin));
            if (!n) c.kind = Ctx::None;
            else {
                const Rect strip{n->rect.x, n->rect.y - 4.0f, n->rect.w, c.tabH + 8.0f};
                if (In(strip, m)) {
                    c.moving = true;
                    // the shown tabs (not the dragged one) whose centre is left of the pointer: the dragged tab goes after them. The leaf may also
                    // hold tabs of windows not drawn now (no tab on screen), so the place is found among the leaf's tabs, not counted on screen.
                    std::vector<std::string> others, rest;
                    int k = 0;
                    for (const TabRect& t : c.tabs) if (t.node == n->id && t.name != c.dragWin) { others.push_back(t.name); if (t.r.x + t.r.w * 0.5f < m.x) ++k; }
                    for (const std::string& t : n->tabs) if (t != c.dragWin) rest.push_back(t);
                    auto at = [&](const std::string& w) { return (int)(std::find(rest.begin(), rest.end(), w) - rest.begin()); };
                    if (!others.empty()) c.layout.MoveTab(c.dragWin, k < (int)others.size() ? at(others[(size_t)k]) : at(others.back()) + 1);
                    Rebuild(c);
                } else {   // pulled out of the strip: a drag that docks or floats on release; the window stays where it is until then
                    const Rect cr = c.layout.ContentRect(n->id);
                    c.dragSize = V(std::max(220.0f, cr.w), std::max(160.0f, cr.h));
                    c.tabW = 0.0f;
                    for (const TabRect& t : c.tabs) if (t.name == c.dragWin) c.tabW = t.r.w;
                    c.kind = Ctx::TabDrag; c.moving = true; c.fromTab = true;
                }
            }
        }
    }
    const bool cancelKey = in.escape || IsKeyPressed(KeyId_Escape, false) || IsMouseClicked(1);
    if ((c.kind == Ctx::TabDrag || (c.kind == Ctx::WinDrag && c.moving)) && cancelKey) c.kind = Ctx::Cancelled;   // Escape / right button: nothing changes
    if (c.kind == Ctx::Cancelled && !down) c.kind = Ctx::None;
    if (c.kind == Ctx::TabDrag) {
        const DockLayout::Node* own = c.layout.Find(c.layout.NodeOf(c.dragWin));
        if (!own || !c.layout.Contains(c.dragWin)) c.kind = Ctx::None;
        else if (down && In(Rect{own->rect.x, own->rect.y - 4.0f, own->rect.w, c.tabH + 8.0f}, m)) c.kind = Ctx::TabPress;   // back over its strip: reorder again
        else {
            DockDropInfo d = underFloat ? DockDropInfo() : EvalDrop(c, m);
            // its own leaf, when it is that leaf's only tab, is no target (docking there changes nothing)
            const bool alone = c.VisibleTabs(*own) <= 1;   // the only tab the person sees in its leaf (closed panels' tabs are not shown)
            if (d.active && !d.rootEdge && d.node == own->id && alone) d = DockDropInfo();
            if (!down) {
                if (released) {
                    if (d.active) { if (d.rootEdge) c.layout.DockRoot(c.dragWin, d.side); else c.layout.Dock(c.dragWin, d.node, d.side); }
                    else if (!(In(own->rect, m) && alone)) c.layout.Float(c.dragWin, Rect{m.x - c.grab.x, m.y - c.grab.y, c.dragSize.x, c.dragSize.y});
                    Rebuild(c);
                }
                c.kind = Ctx::None;
            } else {
                c.drop = d;
                if (!d.active && !(In(own->rect, m) && alone)) { c.drop.floats = true; c.drop.preview = Rect{m.x - c.grab.x, m.y - c.grab.y, c.dragSize.x, c.dragSize.y}; }
                c.drop.window = c.dragWin; c.drop.fromTab = true;
            }
        }
    }
    if (c.kind == Ctx::WinDrag) {
        if (!c.moving && (std::fabs(m.x - c.press.x) > 4.0f || std::fabs(m.y - c.press.y) > 4.0f)) c.moving = true;
        if (!down) {
            if (c.moving && released) {
                const DockDropInfo d = EvalDrop(c, m);
                if (d.active) {
                    if (d.rootEdge) c.layout.DockRoot(c.dragWin, d.side);
                    else c.layout.Dock(c.dragWin, d.node, d.side);
                    Rebuild(c);
                }
            }
            c.kind = Ctx::None;
        } else if (c.moving) {
            c.drop = EvalDrop(c, m);
        }
    }
    if (c.kind == Ctx::None && !down && !released) { /* idle */ }

    // ---- draw ----
    const DrawList& dl = GetWindowDrawList();
    const Color32 panel = GetColorU32(Col_Panel), track = GetColorU32(Col_Track), emptyBg = GetColorU32(Col_DockingEmptyBg), border = GetColorU32(Col_Border), acc = GetColorU32(Col_Accent);
    const Color32 dim = GetColorU32(Col_Text, 0.62f), txt = GetColorU32(Col_Text);
    const char* dropHint = "Drop windows here";
    // SetDockLook seamless: the strip is the panel a step toward the empty-dock colour; panels have softly rounded corners
    const bool seamless = c.look.seamless;
    const Color32 strip = ColorLerp(panel, emptyBg, 0.45f);
    const float panelRound = seamless ? std::min(6.0f, ui_core::g_theme.rounding) : 0.0f;
    if (!c.layout.Shown(c.layout.Root()) && c.area.w > 0.0f && c.area.h > 0.0f) {   // every window of the dock is closed: an empty dock space
        const Rect& r = c.area;
        dl.AddRectFilled(V(r.x, r.y), V(r.x + r.w, r.y + r.h), emptyBg);
        const Vec2 ts = CalcTextSize(dropHint);
        dl.AddText(V(r.x + (r.w - ts.x) * 0.5f, r.y + (r.h - ts.y) * 0.5f), dim, dropHint);
    }
    for (const DockLayout::Node& n : c.layout.Nodes()) {
        if (n.IsSplit()) continue;
        const Rect& r = n.rect;
        if (r.w <= 0.0f || r.h <= 0.0f) continue;   // no room (none of its windows is drawn)
        dl.AddRectFilled(V(r.x, r.y), V(r.x + r.w, r.y + r.h), n.tabs.empty() ? emptyBg : panel, seamless ? panelRound : 0.0f);
        if (!n.noTabBar) {
            if (seamless) dl.AddRectFilled(V(r.x, r.y), V(r.x + r.w, r.y + std::min(c.tabH, r.h)), strip, panelRound, DrawFlags_RoundCornersTop);
            else dl.AddRectFilled(V(r.x, r.y), V(r.x + r.w, r.y + std::min(c.tabH, r.h)), track);
        }
        if (!seamless) dl.AddRect(V(r.x, r.y), V(r.x + r.w, r.y + r.h), border);
        if (n.tabs.empty()) {
            const Vec2 ts = CalcTextSize(dropHint);
            dl.AddText(V(r.x + (r.w - ts.x) * 0.5f, r.y + (r.h - ts.y) * 0.5f), dim, dropHint);
        }
    }
    {   // where each tab is drawn: a tab held and moved along its strip follows the pointer (where it was grabbed, kept inside the strip);
        // the others slide from where they were drawn last frame to their slots (ui_core::tabSlideX, shared with reorderable tab bars), so
        // a tab that makes room moves aside instead of jumping. A tab that is new, changed leaf or was not drawn last frame starts at its slot.
        const bool held = c.kind == Ctx::TabPress && c.moving;
        std::map<std::string, Ctx::Slide> next;
        for (TabRect& t : c.tabs) {
            float x = t.r.x;
            const DockLayout::Node* n = c.layout.Find(t.node);
            if (held && t.name == c.dragWin && n) {
                x = ui_core::tabHeldX(m.x, c.grab.x, n->rect.x, n->rect.w, t.r.w);
            } else {
                const auto it = c.slide.find(t.name);
                if (it != c.slide.end() && it->second.node == t.node && it->second.frame >= frame - 1) x = ui_core::tabSlideX(it->second.x, t.r.x);
            }
            t.shownX = x;
            next[t.name] = Ctx::Slide{t.node, x, frame};
        }
        c.slide.swap(next);
    }
    const std::string heldTab = c.kind == Ctx::TabPress && c.moving ? c.dragWin : std::string();
    for (int pass = 0; pass < 2; ++pass) for (const TabRect& tl : c.tabs) {
        if ((tl.name == heldTab) != (pass == 1)) continue;   // the held tab is drawn last, over the ones sliding under it
        TabRect t = tl;
        { const float dx = t.shownX - t.r.x; t.r.x += dx; t.close.x += dx; }
        const DockLayout::Node* n = c.layout.Find(t.node);
        int cur = n ? n->active : 0;
        const bool occluded = underFloat && In(t.r, m);
        if (occluded) BeginDisabled(true);
        const std::string label = Display(t.name);
        if (seamless && n && n->active == t.index && !(c.kind == Ctx::TabDrag && c.dragWin == t.name)) {
            // the chosen tab is the panel's own colour from its top to the strip's bottom edge, round at the top: it runs into the panel
            const float bottom = n->rect.y + std::min(c.tabH, n->rect.h);
            dl.AddRectFilled(V(t.r.x, t.r.y), V(t.r.x + t.r.w, bottom), panel, std::min(6.0f, t.r.h * 0.3f), DrawFlags_RoundCornersTop);
        }
        if (seamless) { PushStyleColor(Col_Tab, RGBA(0, 0, 0, 0)); PushStyleColor(Col_TabActive, RGBA(0, 0, 0, 0)); }   // the chip above is the chosen tab
        Tab((int)(HashName(t.name) | 0x20000000u), t.r.x, t.r.y, t.r.w, t.r.h, "", &cur, t.index);
        if (seamless) PopStyleColor(2);   // the tab body; the label is ours, so it clears the close box
        if (occluded) EndDisabled();
        const bool chosen = n && n->active == t.index, overTab = !underFloat && c.kind == Ctx::None && In(t.r, m);
        const bool dragged = c.kind == Ctx::TabDrag && c.dragWin == t.name;
        {   // the label, clipped to the tab minus its close box: the chosen tab and the one under the pointer in the text colour, the others dimmer
            // a label longer than the room before the close box ends in "..." (round 7: narrow strips at 150% cut "Problems" to "Problen")
            char shown[160];
            if (t.iconOnly) shown[0] = '\0';   // the host's icon stands for it (SetDockTabIcons); the tooltip below has the whole name
            else ui_core::fitWithDots(label.c_str(), TabLabelRoom(t), shown, sizeof shown);
            if (overTab && !dragged && c.kind == Ctx::None && std::strcmp(shown, label.c_str()) != 0) SetTooltip("%s", label.c_str());   // the whole name
            const Vec2 ts = CalcTextSize(shown);
            PushClipRect(t.r.x, t.r.y, std::max(1.0f, t.r.w - t.close.w), t.r.h);
            if (shown[0]) dl.AddText(V(t.r.x + TabTextInset(), t.r.y + (t.r.h - ts.y) * 0.5f), (chosen || overTab) && !dragged ? txt : dim, shown);
            PopClipRect();
        }
        if (dragged) dl.AddRectFilled(V(t.r.x, t.r.y), V(t.r.x + t.r.w, t.r.y + t.r.h), ColorMulAlpha(track, 0.55f));   // its place while it is dragged away
        if (n && cur != n->active && c.kind != Ctx::WinDrag && c.kind != Ctx::TabDrag) c.layout.SetActive(n->tabs[(size_t)cur]);
        const bool hotClose = !underFloat && In(t.close, m);
        if (chosen || overTab || hotClose) {   // the close cross: on the chosen tab and the one under the pointer, a soft round chip under the pointer
            const float cx = t.close.x + t.close.w * 0.5f, cy = t.close.y + t.close.h * 0.5f, k = 3.5f;
            if (hotClose) dl.AddCircleFilled(V(cx, cy), std::min(8.0f, t.close.h * 0.4f), ColorMulAlpha(txt, 0.14f), 20);
            dl.AddLine(V(cx - k, cy - k), V(cx + k, cy + k), hotClose ? txt : dim, 1.6f);
            dl.AddLine(V(cx - k, cy + k), V(cx + k, cy - k), hotClose ? txt : dim, 1.6f);
        }
    }
    // the layout may have changed from a tab click; the content rectangles do not move, so no rebuild is needed
    {   // hover is armed by a pointer move made while the splitters stood still (see Ctx::hoverArmed)
        std::vector<Rect> now;
        for (const DockLayout::Node& n : c.layout.Nodes()) if (n.IsSplit()) now.push_back(c.layout.SplitterRect(n.id));
        bool same = now.size() == c.lastSplitters.size();
        for (size_t i = 0; same && i < now.size(); ++i) {
            const Rect& p = now[i]; const Rect& q = c.lastSplitters[i];
            same = p.x == q.x && p.y == q.y && p.w == q.w && p.h == q.h;
        }
        const bool moved = m.x != c.lastMouse.x || m.y != c.lastMouse.y;
        if (!same && c.kind != Ctx::Splitter) c.hoverArmed = false;
        else if (moved) c.hoverArmed = true;
        c.lastSplitters.swap(now);
        c.lastMouse = m;
    }
    for (const DockLayout::Node& n : c.layout.Nodes()) {
        if (!n.IsSplit()) continue;
        const Rect s = c.layout.SplitterRect(n.id);
        if (s.w <= 0.0f || s.h <= 0.0f) continue;   // a half with no room: no splitter
        Rect hot = s;
        if (n.horizontal) { hot.x -= 2.0f; hot.w += 4.0f; } else { hot.y -= 2.0f; hot.h += 4.0f; }
        const bool over = (c.kind == Ctx::None && !underFloat && c.hoverArmed && In(hot, m)) || (c.kind == Ctx::Splitter && c.splitNode == n.id);
        dl.AddRectFilled(V(s.x, s.y), V(s.x + s.w, s.y + s.h), over ? acc : (seamless ? emptyBg : border));
        if (over) SetMouseCursor(n.horizontal ? MouseCursor_ResizeEW : MouseCursor_ResizeNS);
    }
    if (c.drop.active || c.drop.floats) DrawGuides(c, c.drop);
    if (c.kind == Ctx::TabDrag) DrawTabGhost(c, m);
}
bool DockDragging() { const Ctx& c = C(); return c.kind == Ctx::TabDrag || (c.kind == Ctx::WinDrag && c.moving); }

// No window opens for this DockBegin: nothing the host draws before its DockEnd shows (see Ctx::noWindowClip). Always false.
static bool NoWindow(Ctx& c) {
    PushClipRect(0.0f, 0.0f, 0.0f, 0.0f);
    c.noWindowClip = true;
    return false;
}
bool DockBegin(const char* title, bool* p_open, int flags) {
    Ctx& c = C();
    if (c.inBegin) DockEnd();   // an unmatched DockBegin
    c.inBegin = true; c.began = c.clipped = c.floating = false; c.curName.clear(); c.pOpen = p_open;
    if (!title || !*title) { DockBuilderDropNext(); return NoWindow(c); }
    std::string name = title;
    if ((int)name.size() > DockLayout::kMaxNameLen) name.resize((size_t)DockLayout::kMaxNameLen);
    c.curName = name;
    for (size_t i = 0; i < c.closed.size(); ++i) if (c.closed[i] == name) {
        c.closed.erase(c.closed.begin() + (long)i);
        if (p_open) *p_open = false;
        DockBuilderDropNext();
        return NoWindow(c);
    }
    if (p_open && !*p_open) { DockBuilderDropNext(); return NoWindow(c); }
    c.seen[Ctx::SeenKey(name)] = GetFrameCount();   // submitted this frame: it has a tab
    DockBuilderApplyNext(name);   // SetNextWindowDockID
    if (!c.layout.Contains(name)) ReturnHome(c, name);
    if (!c.layout.Contains(name)) {
        const float k = (float)(c.layout.FloatingWindows().size() % 8) * 26.0f;
        if (!c.layout.AddFloating(name, Rect{c.area.x + 40.0f + k, c.area.y + 40.0f + k, 320.0f, 240.0f})) return NoWindow(c);   // layout full
    }
    const int node = c.layout.NodeOf(name);
    if (node) {
        const DockLayout::Node* n = c.layout.Find(node);
        if (!n || n->tabs.empty() || n->tabs[(size_t)n->active] != name) return NoWindow(c);   // not the chosen tab
        // drawn again into a leaf that has no room this frame: it gets its room (and its tab) at the next DockSpace. Not laid out again here:
        // the windows begun before it this frame would keep the old places and overlap it for a frame
        if (n->hidden) return NoWindow(c);
        const Rect r = c.layout.ContentRect(node);
        SetNextWindowPos(V(r.x, r.y), Cond_Always);
        SetNextWindowSize(V(std::max(1.0f, r.w), std::max(1.0f, r.h)), Cond_Always);
        Begin(title, nullptr, flags | Window_NoMove | Window_NoResize | Window_NoTitleBar | Window_NoBringToFront);   // docked content sits below every floating window
        c.began = true;
        PushClipRect(r.x, r.y, std::max(1.0f, r.w), std::max(1.0f, r.h));
        c.clipped = true;
        return true;
    }
    // floating
    c.floating = true;
    const Vec2 m = GetMousePos();
    Rect pr;
    const bool place = c.layout.TakeDirty(name, &pr);
    const bool tear = c.kind == Ctx::WinDrag && c.fromTab && c.dragWin == name && GetFrameInput().mouseDown;
    if (tear) {
        SetNextWindowPos(V(m.x - c.grab.x, m.y - c.grab.y), Cond_Always);
        if (place) SetNextWindowSize(V(pr.w, pr.h), Cond_Always);
    } else if (place) {
        SetNextWindowPos(V(pr.x, pr.y), Cond_Always);
        SetNextWindowSize(V(pr.w, pr.h), Cond_Always);
    }
    const bool vis = Begin(title, p_open, flags);
    c.began = true;
    const Vec2 wp = GetWindowPos(), ws = GetWindowSize();
    const float th = GetFrameHeight();
    // a press on the title strip (between the collapse caret and the close button, and not through a window in front) starts a drag that can dock
    if (c.kind == Ctx::None && IsMouseClicked(0)) {
        const float caret = (flags & Window_NoCollapse) ? 0.0f : th;
        const Rect strip{wp.x + caret, wp.y, ws.x - caret - (p_open ? th : 0.0f), th};
        if (In(strip, m) && IsWindowHovered()) { c.kind = Ctx::WinDrag; c.dragWin = name; c.press = m; c.grab = V(m.x - wp.x, m.y - wp.y); c.moving = false; c.fromTab = false; }
    }
    return vis;
}

// Has the window a tab (its DockBegin ran this frame or the one before)? The node snapshots ported code reads (OkayUIDockNodes.cpp) list
// only these, as Dear ImGui's nodes hold only windows that are submitted: a strip the host hides (side tabs) must not list closed windows.
bool DockWindowSubmitted(const std::string& name) { return C().Submitted(name); }

std::vector<DockTabInfo> GetDockTabs() {
    const Ctx& c = C();
    std::vector<DockTabInfo> out;
    for (const TabRect& t : c.tabs) {
        const DockLayout::Node* n = c.layout.Find(t.node);
        DockTabInfo i; i.window = t.name; i.node = t.node; i.index = t.index; i.rect = t.r; i.idealWidth = t.ideal; i.shown = t.r; i.shown.x = t.shownX;
        i.selected = n && n->active == t.index;
        i.held = c.kind == Ctx::TabPress && c.moving && t.name == c.dragWin;
        i.cut = TabLabelCut(t);
        i.iconOnly = t.iconOnly;
        out.push_back(i);
    }
    return out;
}
void SetDockTabIcons(bool on) { C().tabIcons = on; }
void SetDockLook(const DockLook& look) {
    DockLook l = look;
    auto sane = [](float v) { return std::isfinite(v) && v > 0.0f ? std::min(v, 64.0f) : 0.0f; };
    l.tabGap = sane(l.tabGap); l.stripInset = sane(l.stripInset); l.tabTopGap = sane(l.tabTopGap); l.tabRightPad = sane(l.tabRightPad);
    l.tabCloseWidth = sane(l.tabCloseWidth);
    Ctx& c = C();
    const bool moved = l.tabGap != c.look.tabGap || l.stripInset != c.look.stripInset || l.tabTopGap != c.look.tabTopGap ||
                       l.tabRightPad != c.look.tabRightPad || l.tabCloseWidth != c.look.tabCloseWidth;
    c.look = l;
    if (moved) BuildTabs(c);
}
DockLook GetDockLook() { return C().look; }
bool DockTabIcons() { return C().tabIcons; }
Rect GetDockArea() { return C().area; }
float GetDockTabHeight() { return C().tabH; }
void SetDockTrailingReserve(int leaf, float width) {
    Ctx& c = C();
    if (!(width > 0.0f) || !std::isfinite(width)) width = 0.0f;
    for (size_t i = 0; i < c.reserve.size(); ++i) if (c.reserve[i].first == leaf) { if (width == 0.0f) c.reserve.erase(c.reserve.begin() + (std::ptrdiff_t)i); else c.reserve[i].second = width; return; }
    if (width > 0.0f && c.reserve.size() < 64) c.reserve.push_back({leaf, width});
}
Rect GetDockStripRect(int leaf) {
    const Ctx& c = C();
    const DockLayout::Node* n = c.layout.Find(leaf);
    if (!n || n->IsSplit() || n->noTabBar || n->tabs.empty() || n->rect.w <= 0.0f || n->rect.h <= 0.0f) return Rect{};
    return Rect{n->rect.x, n->rect.y, n->rect.w, std::min(c.tabH, n->rect.h)};
}

bool DockAdoptTitle(const char* title) {
    if (!title || !*title) return false;
    DockLayout& L = C().layout;
    const std::string have = L.SameWindowName(title);   // the title itself, or the same "###" id under its earlier text
    if (have == title) return true;
    if (!have.empty()) return L.Rename(have, title);
    return ReturnHome(C(), title);   // a closed tab's window opened again: its ordinary Begin docks it where it was
}
bool DockClosedPending(const char* title) { if (!title) return false; for (const std::string& n : C().closed) if (n == title) return true; return false; }   // a tab was closed and its DockBegin has not been told yet
bool DockInsideBegin() { const Ctx& c = C(); return c.inBegin && !c.began; }   // DockBegin is in its own call to Begin: that Begin must not be routed back (SetDockAwareBegin)

void DockEnd() {
    Ctx& c = C();
    if (!c.inBegin) return;
    if (c.began) {
        if (c.floating) {
            const Vec2 wp = GetWindowPos(), ws = GetWindowSize();
            c.layout.SetFloatingRect(c.curName, Rect{wp.x, wp.y, ws.x, ws.y}, false);
            c.floatCur.push_back(Rect{wp.x, wp.y, ws.x, ws.y});
            if (c.pOpen && !*c.pOpen) c.layout.Close(c.curName);
        }
        if (c.clipped) PopClipRect();
        End();
    }
    if (c.noWindowClip) { PopClipRect(); c.noWindowClip = false; }
    c.inBegin = c.began = c.clipped = c.floating = false;
    c.pOpen = nullptr;
}

} // namespace OkayUI

// ---- What belongs to one context (OkayUI_ContextState.hpp: each context keeps its own copy of these) ----
namespace OkayUI {
OKAYUI_CONTEXT_STATE(
    OKAYUI_CTX_VAR(C()))
} // namespace OkayUI
