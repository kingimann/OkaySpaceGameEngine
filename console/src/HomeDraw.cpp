// OkayConsole's home screen drawn (HomeDraw.hpp) over its model (Home.hpp). Our own drawing: rounded boxes, gradients and
// text from the theme's colours; the button pictures are the input layer's own glyphs (shared/ControllersPageUI.hpp
// DrawPromptGlyph / DrawKeyCap) for the pad family used last. Written for this launcher from the model's layout; no artwork,
// sounds, fonts or wording taken from any console's interface.
#include "HomeDraw.hpp"
#include "OkayTheme.hpp"            // the theme's colours (no hard-coded colour in launcher/: tests/test_launcher_theme.cpp)
#include "ControllersPageUI.hpp"    // DrawPromptGlyph, DrawKeyCap: the input layer's own button pictures
#include "TextFit.hpp"              // okaytext::FitText (the launcher's)

#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <vector>


namespace okay::console {
namespace {

const char* const kExitLabel = "Exit";                  // the top bar's button (closes OkayConsole; the launcher comes back)
const char* const kMenuHint = "Menu: exit and more";    // the Start / Esc hint, always shown

// The animations: the row's scroll, each tile's growth toward the focused size, the background's fade after the focus moves.
struct Anim {
    bool settled = false;
    float scroll = 0.0f;
    std::map<std::string, float> grow;
    std::string heroKey;
    float heroFade = 0.0f;
    ImVec2 lastMouse = ImVec2(-1.0f, -1.0f);
};
Anim& A() { static Anim a; return a; }





// One hint: the button's picture(s) and the words after it. Returns the width (draw = false only measures).
struct Hint { std::vector<int> pad; std::vector<std::string> keys; std::string words; };
float DrawHint(ImDrawList* dl, const Pen& pen, const Host& host, const Hint& h, ImVec2 at, float hgt, float px, bool draw) {
    float x = at.x;
    const float cy = at.y + hgt * 0.5f, g = std::round(hgt * 0.80f);
    pen.Size(px * 0.72f);   // the glyphs' letters
    if (host.padActive) {
        for (int b : h.pad) {
            const okay::PromptGlyph gl = okay::PromptGlyphFor(host.padStyle, b);
            const float w = gl.shape == okay::PromptShape::Letter ? std::max(g, ImGui::CalcTextSize(gl.text.c_str()).x + g * 0.5f) : g;
            if (draw) okaycontrollers::DrawPromptGlyph(dl, ImVec2(x + w * 0.5f, cy), g, gl, false);
            x += w + g * 0.18f;
        }
    } else {
        for (const std::string& k : h.keys) {
            const float w = std::max(g, ImGui::CalcTextSize(k.c_str()).x + g * 0.5f);
            if (draw) okaycontrollers::DrawKeyCap(dl, ImVec2(x + w * 0.5f, cy), g, k.c_str());
            x += w + g * 0.18f;
        }
    }
    x += g * 0.22f;
    const float tw = pen.Width(h.words, px);
    if (draw) pen.Text(dl, px, ImVec2(x, cy - px * 0.62f), okaytheme::TextU32(0.92f), h.words);
    return x + tw - at.x;
}


// The Exit button's mark, our own drawing: a door frame open on its right side and an arrow going out through it.
void ExitMark(ImDrawList* dl, ImVec2 c, float s, ImU32 col) {
    const float t = std::max(1.5f, s * 0.11f), h = s * 0.5f;
    const ImVec2 a(c.x - h, c.y - h), b(c.x + h * 0.15f, c.y + h);
    dl->AddLine(ImVec2(b.x, a.y), a, col, t);          // the frame: top, left, bottom (the right side is the way out)
    dl->AddLine(a, ImVec2(a.x, b.y), col, t);
    dl->AddLine(ImVec2(a.x, b.y), b, col, t);
    dl->AddLine(ImVec2(b.x, a.y), ImVec2(b.x, a.y + s * 0.22f), col, t);
    dl->AddLine(ImVec2(b.x, b.y), ImVec2(b.x, b.y - s * 0.22f), col, t);
    const float ay = c.y, ax0 = c.x - h * 0.35f, ax1 = c.x + h;   // the arrow
    dl->AddLine(ImVec2(ax0, ay), ImVec2(ax1, ay), col, t);
    dl->AddLine(ImVec2(ax1, ay), ImVec2(ax1 - s * 0.26f, ay - s * 0.26f), col, t);
    dl->AddLine(ImVec2(ax1, ay), ImVec2(ax1 - s * 0.26f, ay + s * 0.26f), col, t);
}

// Three dots (the options button's mark).
void Dots(ImDrawList* dl, ImVec2 c, float s, ImU32 col) {
    for (int k = -1; k <= 1; ++k) dl->AddCircleFilled(ImVec2(c.x + k * s * 0.34f, c.y), s * 0.09f, col, 12);
}

}  // namespace

// The drawing kit the pages share (HomeDraw.hpp).
// The focus ring: a bright outline with a soft accent halo, `d` outside the box.
void Ring(ImDrawList* dl, const L::Rect& r, float d, float rounding, float thick, const ImVec4& accent) {
    const L::Rect g = Grow(r, d);
    dl->AddRect(P(Grow(g, thick)), Q(Grow(g, thick)), okaytheme::U32(accent, 0.35f), rounding + d + thick, 0, thick * 1.6f);
    dl->AddRect(P(g), Q(g), okaytheme::OnColorU32(0.95f), rounding + d, 0, thick);
}
ImU32 OnAccent(const ImVec4& acc) { return okaytheme::Luminance(acc) > 0.55f ? okaytheme::U32(okaytheme::kDeep) : okaytheme::OnColorU32(1.0f); }
void Pen::Text(ImDrawList* dl, float px, ImVec2 p, ImU32 col, const std::string& s, float maxW) const {
    Size(px);
    const std::string t = maxW > 0.0f ? okaytext::FitText(s, maxW) : s;
    dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), p, col, t.c_str());
}

void ResetAnimations() { A() = Anim(); }

Command Draw(Model& m, const Host& host, const Input& padIn) {
    Anim& an = A();
    ImGuiIO& io = ImGui::GetIO();
    const float dt = std::clamp(io.DeltaTime, 0.0f, 0.1f);

    // ---- Input: the pad's presses, plus the keyboard's (arrows, Enter, Backspace, Tab, Escape) ----
    Input in = host.modal ? Input() : padIn;
    if (!io.WantTextInput && !host.modal) {
        in.up = in.up || ImGui::IsKeyPressed(ImGuiKey_UpArrow);
        in.down = in.down || ImGui::IsKeyPressed(ImGuiKey_DownArrow);
        in.left = in.left || ImGui::IsKeyPressed(ImGuiKey_LeftArrow);
        in.right = in.right || ImGui::IsKeyPressed(ImGuiKey_RightArrow);
        in.accept = in.accept || ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false);
        in.back = in.back || ImGui::IsKeyPressed(ImGuiKey_Backspace, false);
        if (ImGui::IsKeyPressed(ImGuiKey_Tab, false)) { if (io.KeyShift) in.prevTab = true; else in.nextTab = true; }
        in.escape = in.escape || ImGui::IsKeyPressed(ImGuiKey_Escape, false);
    }
    Command out = m.Step(in);

    // ---- The window: the whole viewport, no frame ----
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(vp->Size);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::Begin("##consolemode", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                 ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoSavedSettings);
    ImGui::PopStyleVar(3);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    Pen pen;
    ImGui::SetWindowFontScale(1.0f);
    pen.base = ImGui::GetFontSize();
    const ImVec2 o = vp->Pos;
    const float W = vp->Size.x, H = vp->Size.y;
    const ImVec4 acc = host.accent;
    const ImVec4 accText = okaytheme::AccentText(acc);

    const Section sec = m.CurrentSection();
    const std::vector<Tile>& tiles = m.Tiles(sec);
    const std::vector<Card>& cards = m.Cards(sec);
    const Tile* ft = m.FocusedTile();
    const int fi = m.TileIndex();

    // ---- Where things go (the row's scroll and the tiles' growth eased toward the focus) ----
    std::vector<float> grow(tiles.size(), 0.0f);
    for (std::size_t i = 0; i < tiles.size(); ++i) {
        float& g = an.grow[tiles[i].key];
        const float want = ((int)i == fi && ft) ? 1.0f : 0.0f;
        g = an.settled ? Ease(g, want, dt, 14.0f) : want;
        grow[i] = g;
    }
    // Hints: what the buttons do here, widest last (the layout places them from the right).
    std::vector<Hint> hints;
    {
        const bool overlay = m.CurrentOverlay() != Overlay::None;
        const char* aWords = overlay ? "Select" : (m.CurrentRow() == Row::Tiles || (m.CurrentRow() == Row::Actions && m.ActionIndex() == 0)) && ft && ActionPressable(ft->action)
                                                      ? ActionLabel(ft->action, ft->on) : "Select";
        const bool inSettings = sec == Section::Settings && m.CurrentRow() != Row::Tabs;
        if (inSettings) aWords = m.SettingsColumn() == 0 ? "Open" : "Change";
        hints.push_back(Hint{{okay::Input::PadA}, {"Enter"}, aWords});
        hints.push_back(Hint{{okay::Input::PadB}, {"Backspace"}, overlay ? "Close" : "Back"});
        if (!overlay && !inSettings && ft && (m.CurrentRow() == Row::Tiles || m.CurrentRow() == Row::Actions)) hints.push_back(Hint{{okay::Input::PadY}, {}, "Options"});
        if (!overlay && sec == Section::Library && m.CurrentRow() != Row::Tabs) {
            hints.push_back(Hint{{okay::Input::PadX}, {}, "Order"});
            hints.push_back(Hint{{okay::Input::PadBack}, {}, "Show"});
        }
        if (!overlay) hints.push_back(Hint{{okay::Input::PadLB, okay::Input::PadRB}, {"Tab"}, "Sections"});
        // The Menu hint is always there and always first (the layout drops hints from the end): it is how to get out (owner, 2026-11-30).
        hints.insert(hints.begin(), Hint{{okay::Input::PadStart}, {"Esc"}, overlay ? "Close" : kMenuHint});
        if (!overlay && SectionIsPage(sec) && m.CurrentRow() != Row::Tabs && !host.pageHints.empty()) {   // the page's own
            std::vector<Hint> page;
            for (const Host::PageHint& h : host.pageHints) page.push_back(Hint{h.pad, h.keys, h.words});
            page.push_back(Hint{{okay::Input::PadLB, okay::Input::PadRB}, {"Tab"}, "Sections"});
            page.insert(page.begin(), Hint{{okay::Input::PadStart}, {"Esc"}, kMenuHint});
            hints = page;
        }
        if (!host.padActive) hints.erase(std::remove_if(hints.begin(), hints.end(), [](const Hint& h) { return h.keys.empty(); }), hints.end());
    }
    LayoutIn li;
    li.w = W; li.h = H; li.uiScale = host.uiScale; li.textScale = host.textScale;
    for (int s = 0; s < (int)Section::Count; ++s) li.tabNames.push_back(SectionName((Section)s));
    li.tileCount = (int)tiles.size(); li.focus = ft ? fi : -1; li.grow = grow;
    li.cardCount = (int)cards.size();
    li.userName = host.userName.empty() ? std::string("Not signed in") : host.userName;
    li.clock = host.clock;
    li.exitLabel = kExitLabel;
    if (host.unread > 0) li.badge = std::to_string(host.unread) + " new";
    if (ft) { li.title = ft->title; li.line = ft->line; li.about = ft->about; li.primaryLabel = ActionLabel(ft->action, ft->on); }
    li.cardsLabel = sec == Section::Library ? host.libraryNote : "News";
    const Measure measure = [&](const std::string& s, float px) { return pen.Width(s, px); };
    Layout lo = ComputeLayout(li, measure, an.scroll);
    {
        const Sizes& s = lo.s;
        const float hh = std::round(48 * s.u);
        for (const Hint& h : hints) li.hintWidths.push_back(DrawHint(dl, pen, host, h, ImVec2(0, 0), hh, s.hintPx, false));
        an.scroll = an.settled ? Ease(an.scroll, lo.scrollTarget, dt, 12.0f) : lo.scrollTarget;
        lo = ComputeLayout(li, measure, an.scroll);
    }
    const Sizes& s = lo.s;

    // ---- Behind everything: the focused tile's picture over the whole screen, darkened toward the bottom and the left ----
    dl->AddRectFilled(o, ImVec2(o.x + W, o.y + H), okaytheme::U32(okaytheme::kDeep));
    const std::string heroKey = ft ? ft->key : std::string();
    if (heroKey != an.heroKey) { an.heroKey = heroKey; an.heroFade = an.settled ? 1.0f : 0.0f; }
    an.heroFade = Ease(an.heroFade, 0.0f, dt, 6.0f);
    if (ft && host.drawArt) host.drawArt(dl, *ft, o, ImVec2(o.x + W, o.y + H), 0.0f, true);
    {
        const ImU32 clear = okaytheme::U32(okaytheme::kDeep, 0.0f), deep = okaytheme::U32(okaytheme::kDeep, 1.0f);
        const ImU32 half = okaytheme::U32(okaytheme::kDeep, 0.55f), soft = okaytheme::U32(okaytheme::kDeep, 0.80f);
        dl->AddRectFilled(o, ImVec2(o.x + W, o.y + H), okaytheme::U32(okaytheme::kDeep, 0.30f));   // the whole picture a little darker
        dl->AddRectFilledMultiColor(o, ImVec2(o.x + W, o.y + lo.tilesRow.y), soft, soft, clear, clear);                 // the top bar
        dl->AddRectFilledMultiColor(o, ImVec2(o.x + W * 0.70f, o.y + H), half, clear, clear, half);                     // the text side
        dl->AddRectFilledMultiColor(ImVec2(o.x, o.y + lo.title.y - s.margin), ImVec2(o.x + W, o.y + lo.primary.B()), clear, clear, soft, soft);
        dl->AddRectFilled(ImVec2(o.x, o.y + lo.primary.B()), ImVec2(o.x + W, o.y + H), soft);
        dl->AddRectFilledMultiColor(ImVec2(o.x, o.y + lo.hints.y - s.margin), ImVec2(o.x + W, o.y + H), clear, clear, deep, deep);
        if (an.heroFade > 0.0f) dl->AddRectFilled(o, ImVec2(o.x + W, o.y + H), okaytheme::U32(okaytheme::kDeep, an.heroFade * 0.7f));
    }

    const bool mouseMoved = std::fabs(io.MousePos.x - an.lastMouse.x) + std::fabs(io.MousePos.y - an.lastMouse.y) > 0.5f;
    an.lastMouse = io.MousePos;
    const bool overlayOpen = m.CurrentOverlay() != Overlay::None;
    // A box the mouse can point at: hovering (after the mouse moved) focuses it, a click does what A does.
    auto pointer = [&](const char* id, int n, const L::Rect& r, const std::function<void()>& focus) {
        if (overlayOpen || host.modal || r.w <= 0 || r.h <= 0) return;
        ImGui::PushID(id); ImGui::PushID(n);
        ImGui::SetCursorScreenPos(ImVec2(o.x + r.x, o.y + r.y));
        const bool clicked = ImGui::InvisibleButton("##hit", ImVec2(r.w, r.h));
        const bool hov = ImGui::IsItemHovered();
        ImGui::PopID(); ImGui::PopID();
        if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if ((hov && mouseMoved) || clicked) focus();
        if (clicked && out.cmd == Cmd::None) out = m.Activate();
    };

    // ---- Top bar: the section tabs; the name, picture and clock ----
    for (int t = 0; t < (int)lo.tabs.size(); ++t) {
        const L::Rect r = Off(lo.tabs[(std::size_t)t], o);
        const bool cur = t == (int)sec;
        const bool focus = cur && m.CurrentRow() == Row::Tabs && !overlayOpen && !m.ExitFocused();   // (the Exit button has it instead)
        if (cur) dl->AddRectFilled(P(r), Q(r), okaytheme::OnColorU32(0.16f), r.h * 0.5f);
        if (focus) Ring(dl, r, std::round(3 * s.u), r.h * 0.5f, std::max(2.0f, std::round(3 * s.u)), acc);
        const float tw = pen.Width(SectionName((Section)t), s.tabPx);
        pen.Text(dl, s.tabPx, ImVec2(r.x + (r.w - tw) * 0.5f, r.y + (r.h - s.tabPx * 1.2f) * 0.5f),
                 cur ? okaytheme::OnColorU32(1.0f) : okaytheme::OnColorU32(0.62f), SectionName((Section)t));
        pointer("tab", t, lo.tabs[(std::size_t)t], [&] { m.FocusSection((Section)t); m.FocusTab(); });
    }
    {
        const L::Rect nm = Off(lo.name, o), av = Off(lo.avatar, o), ck = Off(lo.clock, o);
        pen.Text(dl, s.bodyPx, P(nm), okaytheme::OnColorU32(host.userName.empty() ? 0.6f : 0.92f), li.userName, nm.w + 1.0f);
        const ImVec2 ac(av.x + av.w * 0.5f, av.y + av.h * 0.5f);
        dl->AddCircleFilled(ac, av.w * 0.5f + std::max(1.5f, 2 * s.u), okaytheme::OnColorU32(0.25f), 40);
        if (host.drawProfile) host.drawProfile(dl, ac, av.w);
        else {
            dl->AddCircleFilled(ac, av.w * 0.5f, okaytheme::U32(acc, 0.85f), 40);
            const std::string ini = host.userName.empty() ? std::string("?") : host.userName.substr(0, 1);
            const float iw = pen.Width(ini, s.bodyPx);
            pen.Text(dl, s.bodyPx, ImVec2(ac.x - iw * 0.5f, ac.y - s.bodyPx * 0.6f), okaytheme::OnColorU32(1.0f), ini);
        }
        pen.Text(dl, s.bodyPx, P(ck), okaytheme::OnColorU32(0.92f), host.clock);
        {   // The Exit button: always there; the pad reaches it past the last tab, the mouse clicks it (owner, 2026-11-30:
            // "there is not option to exit the console mode").
            const L::Rect ex = Off(lo.exit, o);
            const bool focus = m.ExitFocused();
            dl->AddRectFilled(P(ex), Q(ex), okaytheme::OnColorU32(focus ? 0.30f : 0.14f), ex.h * 0.5f);
            if (focus) Ring(dl, ex, std::round(3 * s.u), ex.h * 0.5f, std::max(2.0f, std::round(3 * s.u)), acc);
            const float pad = std::round(20 * s.u), mark = std::round(s.bodyPx * 0.9f);
            ExitMark(dl, ImVec2(ex.x + pad + mark * 0.5f, ex.y + ex.h * 0.5f), mark, okaytheme::OnColorU32(0.95f));
            pen.Text(dl, s.bodyPx, ImVec2(ex.x + pad + mark + std::round(12 * s.u), ex.y + (ex.h - s.bodyPx * 1.2f) * 0.5f),
                     okaytheme::OnColorU32(0.95f), kExitLabel);
            pointer("exit", 0, lo.exit, [&] { m.FocusExit(); });
        }
        if (lo.badge.w > 0) {   // notifications not read yet: a pill in the accent colour
            const L::Rect b = Off(lo.badge, o);
            dl->AddRectFilled(P(b), Q(b), okaytheme::U32(acc), b.h * 0.5f);
            const float bw = pen.Width(li.badge, s.smallPx);
            pen.Text(dl, s.smallPx, ImVec2(b.x + (b.w - bw) * 0.5f, b.y + (b.h - s.smallPx * 1.2f) * 0.5f), OnAccent(acc), li.badge);
        }
    }

    // ---- The tiles ----
    {
        const L::Rect row = Off(lo.tilesRow, o);
        dl->PushClipRect(ImVec2(o.x, row.y - s.ring * 3), ImVec2(o.x + W, row.B() + s.ring * 3));
        for (std::size_t i = 0; i < tiles.size(); ++i) {
            const L::Rect r = Off(lo.tiles[i], o);
            if (r.R() < o.x - s.ring * 2 || r.x > o.x + W + s.ring * 2) continue;
            const Tile& t = tiles[i];
            const bool isFocus = (int)i == fi && ft;
            dl->AddRectFilled(ImVec2(r.x + 2 * s.u, r.y + 6 * s.u), ImVec2(r.R() + 2 * s.u, r.B() + 8 * s.u), okaytheme::Shade(90), s.rounding);   // shadow
            if (host.drawArt) host.drawArt(dl, t, P(r), Q(r), s.rounding, false);
            else dl->AddRectFilled(P(r), Q(r), okaytheme::U32(okaytheme::kRaised), s.rounding);
            if (!isFocus) dl->AddRectFilled(P(r), Q(r), okaytheme::Shade(70), s.rounding);   // the others a little dimmer
            if (t.progress >= 0.0f) {   // installing or updating: a bar along the bottom
                const float bh = std::max(4.0f, std::round(8 * s.u)), in = std::round(10 * s.u);
                const ImVec2 a(r.x + in, r.B() - in - bh), b(r.R() - in, r.B() - in);
                dl->AddRectFilled(a, b, okaytheme::Shade(160), bh * 0.5f);
                dl->AddRectFilled(a, ImVec2(a.x + (b.x - a.x) * std::clamp(t.progress, 0.0f, 1.0f), b.y), okaytheme::U32(acc), bh * 0.5f);
            } else if (t.action == TileAction::Update || t.action == TileAction::Install) {   // a small dot: something to do here
                const float d = std::round(14 * s.u);
                dl->AddCircleFilled(ImVec2(r.R() - d * 1.2f, r.y + d * 1.2f), d * 0.5f + 2 * s.u, okaytheme::Shade(140), 20);
                dl->AddCircleFilled(ImVec2(r.R() - d * 1.2f, r.y + d * 1.2f), d * 0.5f, okaytheme::U32(acc), 20);
            }
            if (isFocus) {
                const bool lit = m.CurrentRow() == Row::Tiles && !overlayOpen;
                if (lit) Ring(dl, r, s.ring, s.rounding, std::max(2.0f, std::round(4 * s.u)), acc);
                else dl->AddRect(P(Grow(r, s.ring * 0.5f)), Q(Grow(r, s.ring * 0.5f)), okaytheme::OnColorU32(0.35f), s.rounding + s.ring * 0.5f, 0, std::max(1.5f, 2 * s.u));
            }
            pointer("tile", (int)i, lo.tiles[i], [&, i] { m.FocusTile((int)i); });
        }
        dl->PopClipRect();
        if (tiles.empty()) {
            const char* none = "No games yet. Games you export or install show here.";
            if (sec == Section::Home || sec == Section::Library) pen.Text(dl, s.bodyPx, ImVec2(o.x + s.margin, row.y + row.h * 0.5f - s.bodyPx * 0.6f), okaytheme::OnColorU32(0.7f), none, W - 2 * s.margin);
        }
    }

    // ---- The focused tile: title, its lines, the big button and the options button ----
    if (ft) {
        pen.Text(dl, s.titlePx, P(Off(lo.title, o)), okaytheme::OnColorU32(1.0f), ft->title, lo.title.w + 1.0f);
        pen.Text(dl, s.smallPx, P(Off(lo.line, o)), ImGui::GetColorU32(accText), ft->line, lo.line.w + 1.0f);
        pen.Text(dl, s.bodyPx, P(Off(lo.about, o)), okaytheme::OnColorU32(0.78f), ft->about, lo.about.w + 1.0f);
        const bool hasPrimary = ft->action != TileAction::None;
        if (hasPrimary) {
            const L::Rect r = Off(lo.primary, o);
            const bool can = ActionPressable(ft->action);
            const bool focus = m.CurrentRow() == Row::Actions && m.ActionIndex() == 0 && !overlayOpen;
            dl->AddRectFilled(P(r), Q(r), can ? okaytheme::U32(acc) : okaytheme::OnColorU32(0.18f), r.h * 0.5f);
            if (focus) Ring(dl, r, std::round(5 * s.u), r.h * 0.5f, std::max(3.0f, std::round(5 * s.u)), acc);   // as clear as the tile's ring
            std::string lbl = ActionLabel(ft->action, ft->on);
            if (ft->action == TileAction::Working && ft->progress >= 0.0f) lbl += "  " + std::to_string((int)(std::clamp(ft->progress, 0.0f, 1.0f) * 100.0f)) + "%";
            const float lw = pen.Width(lbl, s.bodyPx);
            const ImU32 ink = can ? OnAccent(acc) : okaytheme::OnColorU32(0.7f);
            pen.Text(dl, s.bodyPx, ImVec2(r.x + (r.w - lw) * 0.5f, r.y + (r.h - s.bodyPx * 1.2f) * 0.5f), ink, lbl);
            if (ft->progress >= 0.0f) {
                const L::Rect pr = Off(lo.progress, o);
                dl->AddRectFilled(P(pr), Q(pr), okaytheme::OnColorU32(0.2f), pr.h * 0.5f);
                dl->AddRectFilled(P(pr), ImVec2(pr.x + pr.w * std::clamp(ft->progress, 0.0f, 1.0f), pr.B()), okaytheme::U32(acc), pr.h * 0.5f);
            }
            pointer("primary", 0, lo.primary, [&] { m.FocusAction(0); });
        }
        if (hasPrimary) {
            const L::Rect box = Off(lo.options, o);
            const bool focus = m.CurrentRow() == Row::Actions && m.ActionIndex() == 1 && !overlayOpen;
            dl->AddRectFilled(P(box), Q(box), okaytheme::OnColorU32(focus ? 0.30f : 0.18f), box.h * 0.5f);
            if (focus) Ring(dl, box, std::round(4 * s.u), box.h * 0.5f, std::max(2.0f, std::round(4 * s.u)), acc);
            Dots(dl, ImVec2(box.x + box.w * 0.5f, box.y + box.h * 0.5f), box.h, okaytheme::OnColorU32(0.95f));
            pointer("more", 0, L::Rect{box.x - o.x, box.y - o.y, box.w, box.h}, [&] { m.FocusAction(1); });
        }
    }

    // ---- The cards ----
    if (!lo.cards.empty()) {
        pen.Text(dl, s.smallPx, P(Off(lo.cardsLabel, o)), okaytheme::OnColorU32(0.7f), li.cardsLabel, lo.cardsLabel.w + 1.0f);
        for (std::size_t i = 0; i < lo.cards.size() && i < cards.size(); ++i) {
            const L::Rect r = Off(lo.cards[i], o);
            const Card& c = cards[i];
            const bool focus = m.CurrentRow() == Row::Cards && m.CardIndex() == (int)i && !overlayOpen;
            dl->AddRectFilled(P(r), Q(r), okaytheme::U32(okaytheme::kRaised, focus ? 0.96f : 0.82f), s.rounding);
            if (focus) Ring(dl, r, std::round(4 * s.u), s.rounding, std::max(2.0f, std::round(4 * s.u)), acc);
            const float pad = std::round(20 * s.u), d = std::round(48 * s.u);
            const ImVec2 pc(r.x + pad + d * 0.5f, r.y + r.h * 0.5f);
            bool drew = false;
            if (c.kind == 1 && host.drawCardPicture) drew = host.drawCardPicture(dl, c, pc, d);
            if (!drew) {
                dl->AddCircleFilled(pc, d * 0.5f, okaytheme::U32(acc, c.kind == 1 ? 0.55f : 0.30f), 32);
                if (c.kind == 1) {
                    const std::string ini = c.title.empty() ? std::string("?") : c.title.substr(0, 1);
                    pen.Text(dl, s.smallPx, ImVec2(pc.x - pen.Width(ini, s.smallPx) * 0.5f, pc.y - s.smallPx * 0.6f), okaytheme::OnColorU32(1.0f), ini);
                } else {   // news: a small page with lines, drawn
                    const float k = d * 0.22f;
                    dl->AddRect(ImVec2(pc.x - k, pc.y - k * 1.25f), ImVec2(pc.x + k, pc.y + k * 1.25f), okaytheme::OnColorU32(0.95f), 2.0f, 0, std::max(1.5f, 2 * s.u));
                    for (int l = -1; l <= 1; ++l) dl->AddLine(ImVec2(pc.x - k * 0.55f, pc.y + l * k * 0.6f), ImVec2(pc.x + k * 0.55f, pc.y + l * k * 0.6f), okaytheme::OnColorU32(0.95f), std::max(1.0f, 1.5f * s.u));
                }
            }
            if (c.kind == 1 && c.online) {
                const ImVec2 dc(pc.x + d * 0.36f, pc.y + d * 0.36f);
                dl->AddCircleFilled(dc, d * 0.14f, okaytheme::U32(okaytheme::kRaised), 16);
                dl->AddCircleFilled(dc, d * 0.10f, okaytheme::SuccessU32(), 16);
            }
            const float tx = pc.x + d * 0.5f + pad * 0.8f, tw = r.R() - pad - tx;
            const float lineGap = std::round(6 * s.u), block = s.smallPx * 1.2f + lineGap + s.smallPx * 0.9f * 1.2f;
            const float ty = r.y + (r.h - block) * 0.5f;
            pen.Text(dl, s.smallPx, ImVec2(tx, ty), okaytheme::OnColorU32(0.95f), c.title, tw);
            pen.Text(dl, s.smallPx * 0.9f, ImVec2(tx, ty + s.smallPx * 1.2f + lineGap), okaytheme::OnColorU32(0.66f), c.line, tw);
            pointer("card", (int)i, lo.cards[i], [&, i] { m.FocusCard((int)i); });
        }
    }

    // ---- Store, Friends, Messages: their pages (console/src/Pages.hpp, drawn by the host) ----
    if (SectionIsPage(sec) && host.drawPage) host.drawPage(dl, lo, o, m.CurrentRow() != Row::Tabs && !overlayOpen && !host.modal);

    // ---- The Library's order and filter, where Home has its cards' label ----
    if (sec == Section::Library && !host.libraryNote.empty())
        pen.Text(dl, s.smallPx, P(Off(lo.cardsLabel, o)), okaytheme::OnColorU32(0.7f), host.libraryNote, W - 2 * s.margin);

    // ---- Settings: categories on the left, the chosen one's rows on the right, each value at the right of its row ----
    if (sec == Section::Settings) {
        const std::vector<SettingCategory>& cats = m.Settings();
        const int ci = std::clamp(m.SettingsCategory(), 0, std::max(0, (int)cats.size() - 1));
        const std::vector<SettingRow> noRows;
        const std::vector<SettingRow>& rows = cats.empty() ? noRows : cats[(std::size_t)ci].rows;
        const SettingsLayout sl = ComputeSettings(lo, (int)cats.size(), (int)rows.size());
        const bool body = m.CurrentRow() != Row::Tabs && !overlayOpen;
        for (std::size_t i = 0; i < sl.cats.size(); ++i) {
            const L::Rect r = Off(sl.cats[i], o);
            const bool chosen = (int)i == ci, focus = body && chosen && m.SettingsColumn() == 0;
            if (chosen) dl->AddRectFilled(P(r), Q(r), focus ? okaytheme::U32(acc) : okaytheme::OnColorU32(0.12f), s.rounding * 0.7f);
            if (focus) Ring(dl, r, std::round(4 * s.u), s.rounding * 0.7f, std::max(3.0f, std::round(4 * s.u)), acc);
            pen.Text(dl, s.bodyPx, ImVec2(r.x + std::round(24 * s.u), r.y + (r.h - s.bodyPx * 1.2f) * 0.5f),
                     focus ? OnAccent(acc) : okaytheme::OnColorU32(chosen ? 1.0f : 0.72f), cats[i].name, r.w - std::round(48 * s.u));
            pointer("setcat", (int)i, sl.cats[i], [&, i] { m.FocusSettingsCategory((int)i); });
        }
        if (rows.empty() && !cats.empty()) {
            pen.Text(dl, s.bodyPx, ImVec2(o.x + sl.area.x + (sl.cats.empty() ? 0.0f : sl.cats[0].w) + std::round(40 * s.u), o.y + sl.area.y + std::round(12 * s.u)),
                     okaytheme::OnColorU32(0.6f), "Nothing to set here yet.");
        }
        for (std::size_t i = 0; i < sl.rows.size(); ++i) {
            const L::Rect r = Off(sl.rows[i], o);
            const SettingRow& row = rows[i];
            const bool focus = body && m.SettingsColumn() == 1 && m.SettingsRow() == (int)i;
            dl->AddRectFilled(P(r), Q(r), focus ? okaytheme::U32(acc) : okaytheme::U32(okaytheme::kRaised, 0.85f), s.rounding * 0.7f);
            if (focus) Ring(dl, r, std::round(4 * s.u), s.rounding * 0.7f, std::max(3.0f, std::round(4 * s.u)), acc);
            const ImU32 ink = focus ? OnAccent(acc) : okaytheme::OnColorU32(row.enabled ? 0.95f : 0.5f);
            const float ty = r.y + (r.h - s.bodyPx * 1.2f) * 0.5f, pad = std::round(28 * s.u);
            const float vx = o.x + sl.valueX;
            pen.Text(dl, s.bodyPx, ImVec2(r.x + pad, ty), ink, row.label, vx - r.x - 2 * pad);
            const float vw = std::min(pen.Width(row.value, s.bodyPx), r.R() - pad - vx);
            pen.Text(dl, s.bodyPx, ImVec2(r.R() - pad - vw, ty), focus ? ink : okaytheme::OnColorU32(row.enabled ? 0.75f : 0.45f), row.value, vw + 1.0f);
            pointer("setrow", (int)i, sl.rows[i], [&, i] { m.FocusSettingsRow((int)i); });
        }
    }

    // ---- The hints ----
    for (std::size_t i = 0; !host.modal && i < lo.hintItems.size() && i < hints.size(); ++i) {   // the keyboard shows only its own hints
        const L::Rect r = Off(lo.hintItems[i], o);
        DrawHint(dl, pen, host, hints[i], P(r), r.h, s.hintPx, true);
    }

    ImGui::SetWindowFontScale(1.0f);
    ImGui::End();
    // ---- The menu / the options: a sheet on the right over a darkened screen, in a window of its own above the home screen ----
    // (OkayUI draws a window's text after its shapes, so in the same window the words underneath showed through the sheet.)
    if (overlayOpen || host.escapeProgress > 0.0f) {
        ImGui::SetNextWindowPos(vp->Pos);
        ImGui::SetNextWindowSize(vp->Size);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, okaytheme::WithAlpha(okaytheme::kDeep, 0.0f));   // see-through: the darkening is drawn below
        ImGui::Begin("##consolemenu", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoSavedSettings);
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(3);
        dl = ImGui::GetWindowDrawList();
        if (overlayOpen) {
        dl->AddRectFilled(o, ImVec2(o.x + W, o.y + H), okaytheme::Shade(150));
        const L::Rect panel = Off(OverlayPanel(lo), o), hd = Off(OverlayHeader(lo), o);
        dl->AddRectFilled(P(panel), Q(panel), okaytheme::U32(okaytheme::kRaised, 1.0f));
        dl->AddLine(P(panel), ImVec2(panel.x, panel.B()), okaytheme::OnColorU32(0.12f), std::max(1.0f, s.u));
        const bool menu = m.CurrentOverlay() == Overlay::Menu;
        const std::string head = menu ? std::string("Menu") : !m.SheetTitle().empty() ? m.SheetTitle()
                               : (m.OptionsTile() >= 0 && m.OptionsTile() < (int)tiles.size() ? tiles[(std::size_t)m.OptionsTile()].title : std::string("Options"));
        pen.Text(dl, s.titlePx * 0.8f, P(hd), okaytheme::OnColorU32(1.0f), head, hd.w);
        if (!menu && !m.SheetNote().empty())   // the line under the heading (what a power action will do), in the gap above the rows
            pen.Text(dl, s.bodyPx, ImVec2(hd.x, hd.B() + std::round(4 * s.u)), okaytheme::OnColorU32(0.75f), m.SheetNote(), hd.w);
        const float otp = OverlayTextPx(lo);
        const int n = menu ? (int)MenuItem::Count : (int)m.Options().size();
        const std::vector<L::Rect> rows = OverlayRows(lo, n);
        for (int i = 0; i < (int)rows.size(); ++i) {
            const L::Rect r = Off(rows[(std::size_t)i], o);
            const bool on = m.OverlayIndex() == i;
            const bool enabled = menu || m.Options()[(std::size_t)i].enabled;
            if (on) dl->AddRectFilled(P(r), Q(r), okaytheme::U32(acc, 0.9f), s.rounding * 0.7f);
            const std::string lbl = menu ? MenuLabel(MenuItemAt(i)) : m.Options()[(std::size_t)i].label;
            const ImU32 ink = on ? OnAccent(acc) : okaytheme::OnColorU32(enabled ? 0.92f : 0.40f);
            pen.Text(dl, otp, ImVec2(r.x + std::round(24 * s.u), r.y + (r.h - otp * 1.2f) * 0.5f), ink, lbl, r.w - std::round(48 * s.u));
            ImGui::PushID("ovl"); ImGui::PushID(i);
            ImGui::SetCursorScreenPos(P(r));
            const bool clicked = ImGui::InvisibleButton("##row", ImVec2(r.w, r.h));
            const bool hov = ImGui::IsItemHovered();
            ImGui::PopID(); ImGui::PopID();
            if (hov && mouseMoved) m.FocusOverlayItem(i);
            if (clicked && out.cmd == Cmd::None) { m.FocusOverlayItem(i); out = m.Activate(); }
        }
        // A click outside the sheet closes it.
        if (ImGui::IsMouseClicked(0) && out.cmd == Cmd::None && !ImGui::IsMouseHoveringRect(P(panel), Q(panel)) && m.CurrentOverlay() != Overlay::None) {
            m.CloseOverlay(); out = Command{Cmd::Moved};
        }
        }   // overlayOpen
        if (host.escapeProgress > 0.0f) {   // holding to return to the desktop: a ring that fills, in a card in the middle
            const float cw = std::round(620 * s.u), ch = std::round(260 * s.u);
            const ImVec2 ca(o.x + (W - cw) * 0.5f, o.y + (H - ch) * 0.5f), cb(ca.x + cw, ca.y + ch);
            dl->AddRectFilled(ca, cb, okaytheme::U32(okaytheme::kRaised, 1.0f), s.rounding);
            const float R = std::round(54 * s.u), th = std::max(4.0f, std::round(10 * s.u));
            const ImVec2 c(ca.x + std::round(40 * s.u) + R, (ca.y + cb.y) * 0.5f);
            dl->AddCircle(c, R, okaytheme::OnColorU32(0.18f), 48, th);
            const int n = 2 + (int)(46 * std::clamp(host.escapeProgress, 0.0f, 1.0f));
            std::vector<ImVec2> pts;
            for (int k = 0; k < n; ++k) {
                const float ang = -1.5707963f + 6.2831853f * std::clamp(host.escapeProgress, 0.0f, 1.0f) * (float)k / (float)(n - 1);
                pts.push_back(ImVec2(c.x + std::cos(ang) * R, c.y + std::sin(ang) * R));
            }
            dl->AddPolyline(pts.data(), (int)pts.size(), okaytheme::U32(acc), false, th);
            const float tx = c.x + R + std::round(32 * s.u), tw = cb.x - tx - std::round(32 * s.u);
            pen.Text(dl, s.bodyPx, ImVec2(tx, c.y - s.bodyPx * 1.35f), okaytheme::OnColorU32(1.0f), "Keep holding", tw);
            pen.Text(dl, s.smallPx, ImVec2(tx, c.y + s.bodyPx * 0.1f), okaytheme::OnColorU32(0.75f), "to return to the desktop", tw);
        }
        ImGui::SetWindowFontScale(1.0f);
        ImGui::End();
    }
    an.settled = true;
    return out;
}

}  // namespace okay::console
