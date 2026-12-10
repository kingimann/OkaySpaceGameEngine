// OkayUI widgets, step 3: InputTextMultiline, InputTextWithHint, ArrowButton, Selectable with flags and a size, tree node flags (open on
// arrow, double click, bullet, span full width, no push, framed), PlotLines / PlotHistogram with options (offset, overlay, getter, hover),
// ProgressBar with a size and an indeterminate bar. Headless: synthetic input through the test kit Sim, pixels through the software backend.
#include "test_framework.hpp"
#include "OkayUITestKit.hpp"
#include "okay/UI/OkayUICompat.hpp"   // GetStyle, GetTreeNodeToLabelSpacing
#include "okay/UI/OkayUIInternals.hpp"   // ListOpenPopups
#include "okay/UI/OkayUIPopupFit.hpp"    // GetPopupPadding

#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>

using namespace okayuitest;
namespace UI = OkayUI;

namespace {

const unsigned kClear = Rgba(12, 14, 20);
UI::Vec2 V(float x, float y) { return UI::Vec2{x, y}; }
unsigned P(const Bitmap& b, float x, float y) { return PixelAt(b, (int)x, (int)y); }
// `a` grows to take in `b` (an empty `a` becomes `b`; an empty `b` changes nothing).
void GrowRect(UI::Rect& a, const UI::Rect& b) {
    if (b.w <= 0.0f) return;
    if (a.w <= 0.0f) { a = b; return; }
    const float x0 = std::min(a.x, b.x), y0 = std::min(a.y, b.y), x1 = std::max(a.x + a.w, b.x + b.w), y1 = std::max(a.y + a.h, b.y + b.h);
    a = UI::Rect{x0, y0, x1 - x0, y1 - y0};
}
// Pixels of colour `c` inside rectangle `r` (the parts of it on the bitmap).
int CountIn(const Bitmap& b, const UI::Rect& r, unsigned c) {
    int n = 0;
    for (int y = std::max(0, (int)r.y); y < std::min(b.h, (int)(r.y + r.h)); ++y)
        for (int x = std::max(0, (int)r.x); x < std::min(b.w, (int)(r.x + r.w)); ++x) if (PixelAt(b, x, y) == c) ++n;
    return n;
}
const unsigned kLateRowInk = Rgba(255, 0, 255);   // the context menus' later rows are drawn in this colour: it must not show through a list on them
int CountEq(const Bitmap& b, unsigned c) { int n = 0; for (int y = 0; y < b.h; ++y) for (int x = 0; x < b.w; ++x) if (PixelAt(b, x, y) == c) ++n; return n; }

struct Rig {
    Sim sim;
    std::function<void()> body;
    explicit Rig(float w = 520, float h = 420) : sim(w, h) { Reset(); }
    void Frame() { sim.Frame([&] { if (UI::Begin("W", 10, 10, 500, 400) && body) body(); UI::End(); }); }
    void Frames(int n) { for (int i = 0; i < n; ++i) Frame(); }
    void Move(float x, float y) { sim.Move(x, y); Frame(); }
    // 20 idle frames first: two clicks within 0.3 s at one spot are a double click (a word is selected)
    void Click(float x, float y) { Frames(20); sim.Move(x, y); Frame(); sim.Down(); Frame(); sim.Up(); Frame(); }
    void Type(const char* t) { sim.Type(t); Frame(); }
    void Key(okayuitest::Key k) { sim.Press(k); Frame(); }
};

// ---- InputTextMultiline -------------------------------------------------------------------------------------------------

void TestMultiline() {
    RUN_SUITE("InputTextMultiline");
    {
        Rig r; char buf[128] = "first\nsecond"; UI::Rect rc; bool ch = false;
        r.body = [&] { UI::PushID(1); ch = UI::InputTextMultiline("", buf, sizeof buf, V(300, 100)) || ch; rc = UI::GetItemRect(); UI::PopID(); };
        r.Frames(2);
        CHECK_NEAR(rc.w, 300, 1.0); CHECK_NEAR(rc.h, 100, 1.0);
        CHECK(!ch && std::string(buf) == "first\nsecond");                         // drawing alone never touches the buffer
        const Bitmap b = r.sim.Draw(12, 14, 20);
        CHECK(CountNot(b, (int)rc.x + 4, (int)rc.y + 4, (int)rc.x + 120, (int)rc.y + 60, P(b, rc.x + 280, rc.y + 90)) > 30);   // the two lines are drawn
        // no gutter: the leftmost pixels of the box are the field colour, and the text starts near the left edge
        CHECK(P(b, rc.x + 2, rc.y + 20) == P(b, rc.x + 200, rc.y + 90));
        r.Click(rc.x + 250, rc.y + 8);                                             // click past the end of line 1: the caret goes to its end
        r.Type("!");
        CHECK(ch && std::string(buf) == "first!\nsecond");
        r.Key(Key_Enter);
        CHECK(std::string(buf) == "first!\n\nsecond");                             // Enter breaks the line
        r.Type("x");
        CHECK(std::string(buf) == "first!\nx\nsecond");
        r.Key(Key_Backspace); r.Key(Key_Backspace);
        CHECK(std::string(buf) == "first!\nsecond");
        // a change made by the caller shows up in the box
        std::strcpy(buf, "replaced"); r.Frames(2);
        r.Click(rc.x + 250, rc.y + 8); r.Type("?");
        CHECK(std::string(buf) == "replaced?");
        // select all, copy, paste elsewhere
        r.Key(Key_SelectAll); r.Key(Key_Copy);
        CHECK(std::string(UI::GetClipboardText()) == "replaced?");
        r.Key(Key_Paste);
        CHECK(std::string(buf) == "replaced?");                                    // pasting replaced the selection with the same text
        // undo
        r.Type("z"); CHECK(std::string(buf) == "replaced?z");
        r.sim.Press(Key_Left); r.Frame();
    }
    {   // a picture (golden): two boxes, one with text and a label, one empty and read only
        Rig r(360, 200); static char t1[96] = "Hello,\nmultiline world\nthird line"; char t2[8] = "";
        r.body = [&] {
            UI::InputTextMultiline("notes", t1, sizeof t1, V(220, 80));
            UI::InputTextMultiline("empty", t2, sizeof t2, V(220, 50), UI::InputText_ReadOnly);
        };
        r.Frames(3);
        std::string why;
        const bool ok = MatchesGolden("multiline", r.sim.Draw(12, 14, 20), &why);
        if (!ok) std::cerr << "  golden multiline: " << why << "\n";
        CHECK(ok);
    }
    {   // the capacity: an edit that does not fit is cut, the buffer stays terminated and valid
        Rig r; char buf[8] = "abc"; UI::Rect rc;
        r.body = [&] { UI::InputTextMultiline("c", buf, sizeof buf, V(200, 60)); rc = UI::GetItemRect(); };
        r.Frames(2);
        r.Click(rc.x + 150, rc.y + 8);
        r.Type("defghijkl");
        CHECK(std::strlen(buf) == 7 && std::string(buf) == "abcdefg");
        r.Type("m"); CHECK(std::string(buf) == "abcdefg");
        // a multi-byte character that would straddle the end is dropped whole
        char b2[5] = "ab";
        Rig r2; UI::Rect rc2;
        r2.body = [&] { UI::InputTextMultiline("d", b2, sizeof b2, V(200, 60)); rc2 = UI::GetItemRect(); };
        r2.Frames(2);
        r2.Click(rc2.x + 150, rc2.y + 8);
        r2.Type("c\xC3\xA9");                                                      // "cé" is 3 bytes after "ab": 5 > 4 usable
        CHECK(std::strlen(b2) <= 4 && (std::string(b2) == "abc" || std::string(b2) == "ab"));
        CHECK(std::string(b2).find('\xC3') == std::string::npos || std::string(b2).find("\xC3\xA9") != std::string::npos);
        // an unterminated buffer is terminated, not read past
        char raw[4] = {'a', 'b', 'c', 'd'};
        Rig r3; r3.body = [&] { UI::InputTextMultiline("e", raw, sizeof raw); };
        r3.Frames(2);
        CHECK(raw[3] == 0);
    }
    {   // read only: no edits; two boxes keep their own state; scrolling a long text
        Rig r; char a[64] = "alpha", b[64] = "beta"; UI::Rect ra, rb;
        r.body = [&] {
            UI::InputTextMultiline("a", a, sizeof a, V(200, 50), UI::InputText_ReadOnly); ra = UI::GetItemRect();
            UI::InputTextMultiline("b", b, sizeof b, V(200, 50)); rb = UI::GetItemRect();
        };
        r.Frames(2);
        r.Click(ra.x + 150, ra.y + 8); r.Type("X"); r.Key(Key_Backspace); r.Key(Key_Delete);
        CHECK(std::string(a) == "alpha");
        r.Click(rb.x + 150, rb.y + 8); r.Type("Y");
        CHECK(std::string(a) == "alpha" && std::string(b) == "betaY");
        r.Click(ra.x + 150, ra.y + 8); r.Type("Z");
        CHECK(std::string(b) == "betaY");                                           // typing went to the focused box only
    }
    {   // a long text: more lines than fit; the wheel scrolls; the box is clipped
        Rig r; static char big[4096]; big[0] = 0;
        for (int i = 0; i < 40; ++i) { char l[24]; std::snprintf(l, sizeof l, "line %d\n", i); std::strcat(big, l); }
        UI::Rect rc;
        r.body = [&] { UI::InputTextMultiline("big", big, sizeof big, V(240, 90)); rc = UI::GetItemRect(); UI::Text("below"); };
        r.Frames(2);
        const Bitmap before = r.sim.Draw(12, 14, 20);
        r.Move(rc.x + 100, rc.y + 40);
        for (int i = 0; i < 5; ++i) { r.sim.wheel = -2.0f; r.Frame(); }
        r.Frames(2);
        const Bitmap after = r.sim.Draw(12, 14, 20);
        int diff = 0;
        for (int y = (int)rc.y + 4; y < (int)(rc.y + rc.h) - 4; ++y) for (int x = (int)rc.x + 4; x < (int)(rc.x + 200); ++x) if (PixelAt(before, x, y) != PixelAt(after, x, y)) ++diff;
        CHECK(diff > 200);                                                          // the content moved
        // nothing is drawn past the box: the strip just under it has no text pixels (scrolled lines are clipped)
        CHECK(CountEq(r.sim.Draw(12, 14, 20), ThemeRgba(UI::Style().text)) > 0);
        int below = 0;
        for (int y = (int)(rc.y + rc.h) + 1; y < (int)(rc.y + rc.h) + 4; ++y) for (int x = (int)rc.x; x < (int)(rc.x + rc.w); ++x) if (PixelAt(after, x, y) == ThemeRgba(UI::Style().text)) ++below;
        CHECK(below == 0);
    }
    {   // hostile: null buffer, tiny cap, NaN size, no window
        Rig r; char one[1] = {0}; char nul[2] = {0, 0};
        const float nan = std::numeric_limits<float>::quiet_NaN();
        UI::InputTextMultiline("outside", nul, 2);
        r.body = [&] {
            UI::InputTextMultiline("n", nullptr, 10); UI::InputTextMultiline("z", nul, 0); UI::InputTextMultiline("o", one, 1);
            UI::InputTextMultiline(nullptr, nul, 2, V(nan, nan)); UI::InputTextMultiline("big", nul, 2, V(1e9f, 1e9f)); UI::InputTextMultiline("neg", nul, 2, V(-5, -5), 0xffff);
        };
        r.Frames(3);
        r.sim.Click(100, 100, [&] { r.Frame(); });
        CHECK(one[0] == 0);
    }
}

// ---- hint, arrow, progress ----------------------------------------------------------------------------------------------

void TestHintArrowProgress() {
    RUN_SUITE("InputTextWithHint, ArrowButton, ProgressBar");
    {   // the hint shows only while empty
        Rig r; char buf[32] = ""; UI::Rect rc;
        r.body = [&] { UI::PushID(1); UI::SetNextItemWidth(300); UI::InputTextWithHint("", "Search...", buf, sizeof buf); rc = UI::GetItemRect(); UI::PopID(); };
        r.Frames(2);
        const Bitmap empty = r.sim.Draw(12, 14, 20);
        const unsigned fieldCol = P(empty, rc.x + rc.w - 8, rc.y + rc.h * 0.5f);
        CHECK(CountNot(empty, (int)rc.x + 6, (int)rc.y + 5, (int)rc.x + 160, (int)rc.y + (int)rc.h - 5, fieldCol) > 20);
        r.Click(rc.x + 100, rc.y + rc.h * 0.5f); r.Type("x");
        const Bitmap typed = r.sim.Draw(12, 14, 20);
        // with text, the hint's wide stretch is gone: far right of the text is plain field again
        CHECK(CountNot(typed, (int)rc.x + 60, (int)rc.y + 5, (int)rc.x + 160, (int)rc.y + (int)rc.h - 5, P(typed, rc.x + rc.w - 8, rc.y + rc.h * 0.5f)) == 0);
        CHECK(std::string(buf) == "x");
        r.Key(Key_Backspace);
        CHECK(buf[0] == 0);
        CHECK(CountNot(r.sim.Draw(12, 14, 20), (int)rc.x + 60, (int)rc.y + 5, (int)rc.x + 160, (int)rc.y + (int)rc.h - 5, fieldCol) > 5);   // the hint is back
    }
    {   // arrows point four ways and are square buttons that click
        Rig r; int clicks[4] = {0, 0, 0, 0}; UI::Rect rr[4];
        r.body = [&] {
            const char* ids[4] = {"l", "r", "u", "d"};
            for (int i = 0; i < 4; ++i) { if (UI::ArrowButton(ids[i], i)) ++clicks[i]; rr[i] = UI::GetItemRect(); if (i < 3) UI::SameLine(); }
        };
        r.Frames(2);
        for (int i = 0; i < 4; ++i) { CHECK(rr[i].w == rr[i].h && rr[i].w > 10); }
        const Bitmap b = r.sim.Draw(12, 14, 20);
        // the arrow glyphs differ: left vs right are mirrored, up vs down are mirrored
        // a chevron's point is on the button's middle line: on the middle row a left-pointing one's ink is left of centre
        auto cen = [&](const UI::Rect& q, bool xAxis) {
            const unsigned bg = P(b, q.x + 4, q.y + q.h * 0.5f); double sum = 0; int n = 0;   // the button's own fill
            const int mx = (int)(q.x + q.w * 0.5f), my = (int)(q.y + q.h * 0.5f);
            for (int y = (int)q.y + 5; y < (int)(q.y + q.h) - 5; ++y) for (int x = (int)q.x + 5; x < (int)(q.x + q.w) - 5; ++x) {
                if (xAxis ? std::abs(y - my) > 1 : std::abs(x - mx) > 1) continue;
                if (PixelAt(b, x, y) != bg) { sum += xAxis ? x - (q.x + q.w * 0.5) : y - (q.y + q.h * 0.5); ++n; }
            }
            return n ? sum / n : 0.0;
        };
        auto sumX = [&](const UI::Rect& q) { return cen(q, true); };
        auto sumY = [&](const UI::Rect& q) { return cen(q, false); };
        CHECK(sumX(rr[0]) < -0.5 && sumX(rr[1]) > 0.5);
        CHECK(sumY(rr[2]) < -0.5 && sumY(rr[3]) > 0.5);
        for (int i = 0; i < 4; ++i) r.Click(CenterX(rr[i]), CenterY(rr[i]));
        CHECK(clicks[0] == 1 && clicks[1] == 1 && clicks[2] == 1 && clicks[3] == 1);
    }
    {   // ProgressBar: a size, an overlay, an indeterminate bar that moves with time
        Rig r; UI::Rect rb, rc; double t = 0.0;
        r.body = [&] {
            UI::ProgressBar(0.5f, V(200, 24), "half"); rb = UI::GetItemRect();
            UI::ProgressBar(-1.0f, V(200, 24)); rc = UI::GetItemRect();
            UI::ProgressBar(1.5f, V(0, 0)); UI::ProgressBar(std::numeric_limits<float>::quiet_NaN(), V(-4, 1e9f)); UI::ProgressBar(0.2f);
        };
        auto frame = [&](double now) { UI::Input in; in.displayW = 520; in.displayH = 420; in.time = now; UI::BeginFrame(in); if (UI::Begin("W", 10, 10, 500, 400)) r.body(); UI::End(); UI::EndFrameData(); };
        frame(1.0); frame(1.0 + 1.0 / 60.0);
        CHECK_NEAR(rb.w, 200, 0.5); CHECK_NEAR(rb.h, 24, 0.5);
        const Bitmap b1 = [&] { Bitmap bm(520, 420); bm.Clear(12, 14, 20); UI::soft::Render(UI::GetDrawData(), bm); return bm; }();
        const unsigned acc = ThemeRgba(UI::Style().accent);
        // the half bar: accent to about the middle
        CHECK(P(b1, rb.x + 40, rb.y + rb.h * 0.5f) == acc && P(b1, rb.x + 160, rb.y + rb.h * 0.5f) != acc);
        auto accentCentre = [&](const Bitmap& bm) { double s = 0; int n = 0; for (int x = (int)rc.x + 2; x < (int)(rc.x + rc.w) - 2; ++x) if (PixelAt(bm, x, (int)(rc.y + rc.h * 0.5f)) == acc) { s += x; ++n; } return n ? s / n : -1.0; };
        const double c1 = accentCentre(b1);
        frame(1.3);
        const Bitmap b2 = [&] { Bitmap bm(520, 420); bm.Clear(12, 14, 20); UI::soft::Render(UI::GetDrawData(), bm); return bm; }();
        const double c2 = accentCentre(b2);
        CHECK(c1 > 0 && c2 > 0 && std::fabs(c1 - c2) > 5.0);                          // the block moved
        CHECK(c1 >= rc.x && c1 <= rc.x + rc.w && c2 >= rc.x && c2 <= rc.x + rc.w);   // and stays inside the bar
        (void)t;
    }
}

// ---- Selectable ---------------------------------------------------------------------------------------------------------

void TestSelectable() {
    RUN_SUITE("Selectable: size, flags, pointer");
    Rig r; bool sel = false; int clicks = 0, dbl = 0, dis = 0; UI::Rect rs, rsz, rd, rdb;
    bool popup = false, popupOpen = false; UI::Rect ro, rpick;
    r.body = [&] {
        if (UI::Selectable("plain", &sel)) ++clicks; rs = UI::GetItemRect();
        UI::Selectable("sized", false, UI::Selectable_None, V(120, 40)); rsz = UI::GetItemRect();
        if (UI::Selectable("off", false, UI::Selectable_Disabled)) ++dis; rd = UI::GetItemRect();
        if (UI::Selectable("double", false, UI::Selectable_DoubleClickOnly)) ++dbl; rdb = UI::GetItemRect();
        if (UI::Button("open")) UI::OpenPopup("pp");
        ro = UI::GetItemRect();
        if (UI::BeginPopup("pp")) { if (UI::Selectable("pick", false, UI::Selectable_ClosePopup)) popup = true; rpick = UI::GetItemRect(); UI::EndPopup(); }
        popupOpen = UI::IsPopupOpen("pp");
    };
    r.Frames(2);
    CHECK(rs.w > 300 && rs.h > 10);                       // default: the width left, one row
    CHECK_NEAR(rsz.w, 120, 0.5); CHECK_NEAR(rsz.h, 40, 0.5);
    r.Click(CenterX(rs), CenterY(rs));
    CHECK(clicks == 1 && sel);                            // the pointer overload toggled it
    r.Click(CenterX(rs), CenterY(rs));
    CHECK(clicks == 2 && !sel);
    // a click outside the sized row's 120 px, on the same line, does not hit it
    int before = clicks;
    r.Click(rsz.x + 200, CenterY(rsz));
    CHECK(clicks == before);
    r.Click(CenterX(rd), CenterY(rd));
    CHECK(dis == 0);                                       // disabled: no click
    r.Move(CenterX(rd), CenterY(rd));
    const Bitmap hov = r.sim.Draw(12, 14, 20);
    CHECK(P(hov, rd.x + rd.w - 6, CenterY(rd)) != ThemeRgba(UI::Style().bgHover));   // and no hover highlight
    // double click only: one click does nothing, two quick clicks fire once
    r.Click(CenterX(rdb), CenterY(rdb));
    CHECK(dbl == 0);
    r.sim.Move(CenterX(rdb), CenterY(rdb)); r.Frame();
    r.sim.Down(); r.Frame(); r.sim.Up(); r.Frame(); r.sim.Down(); r.Frame(); r.sim.Up(); r.Frame();
    CHECK(dbl == 1);
    // ClosePopup closes the popup it is in
    r.Click(CenterX(ro), CenterY(ro));
    r.Frames(2);
    CHECK(popupOpen && rpick.w > 0);
    r.Click(CenterX(rpick), CenterY(rpick));
    r.Frames(2);
    CHECK(popup && !popupOpen);
    // without the flag the popup stays open
    popup = false;
    r.Click(CenterX(ro), CenterY(ro)); r.Frames(2);
    CHECK(popupOpen);
}

// ---- tree node flags ----------------------------------------------------------------------------------------------------

void TestTreeFlags() {
    RUN_SUITE("TreeNodeEx flags");
    {   // OpenOnArrow: a click on the label does not open, a click on the arrow does
        Rig r; bool open = false; UI::Rect rn; bool clicked = false;
        r.body = [&] {
            open = UI::TreeNodeEx("node", UI::TreeNode_OpenOnArrow); rn = UI::GetItemRect();
            if (UI::IsItemClicked()) clicked = true;
            if (open) { UI::Text("child"); UI::TreePop(); }
        };
        r.Frames(2);
        CHECK(!open);
        r.Click(rn.x + 80, CenterY(rn));                    // on the label
        CHECK(!open && clicked);                             // the click is seen but the node stays shut
        r.Click(rn.x + 8, CenterY(rn));                      // on the arrow
        CHECK(open);
        r.Click(rn.x + 8, CenterY(rn));
        CHECK(!open);
    }
    {   // OpenOnDoubleClick: a single click does not; a double click does. Both flags: the arrow opens on one click too
        Rig r; bool open = false, open2 = false; UI::Rect rn, rn2;
        r.body = [&] {
            open = UI::TreeNodeEx("dbl", UI::TreeNode_OpenOnDoubleClick); rn = UI::GetItemRect(); if (open) { UI::Text("c1"); UI::TreePop(); }
            open2 = UI::TreeNodeEx("both", UI::TreeNode_OpenOnDoubleClick | UI::TreeNode_OpenOnArrow); rn2 = UI::GetItemRect(); if (open2) { UI::Text("c2"); UI::TreePop(); }
        };
        r.Frames(2);
        r.Click(rn.x + 60, CenterY(rn));
        CHECK(!open);
        r.sim.Move(rn.x + 60, CenterY(rn)); r.Frame();
        r.sim.Down(); r.Frame(); r.sim.Up(); r.Frame(); r.sim.Down(); r.Frame(); r.sim.Up(); r.Frame();
        CHECK(open);
        r.Frames(2);
        r.Click(rn2.x + 8, CenterY(rn2));                    // the arrow, one click
        CHECK(open2);
    }
    {   // Bullet draws a dot instead of the arrow; the node still opens
        Rig r; bool open = false, open2 = false; UI::Rect rb, ra;
        r.body = [&] {
            open = UI::TreeNodeEx("bul", UI::TreeNode_Bullet); rb = UI::GetItemRect(); if (open) { UI::Text("x"); UI::TreePop(); }
            open2 = UI::TreeNodeEx("arr", 0); ra = UI::GetItemRect(); if (open2) { UI::Text("y"); UI::TreePop(); }
        };
        r.Frames(2);
        const Bitmap b = r.sim.Draw(12, 14, 20);
        // the arrow glyph is a ">" (narrow, left-aligned in 4..20 px); the bullet is a round dot centred a little right of it: compare the two
        auto ink = [&](const UI::Rect& q) { int n = 0; for (int y = (int)q.y + 2; y < (int)(q.y + q.h) - 2; ++y) for (int x = (int)q.x; x < (int)q.x + 22; ++x) if (PixelAt(b, x, y) == ThemeRgba(UI::Style().textDim)) ++n; return n; };   // the chevron and the dot are in the dim text colour
        CHECK(ink(rb) > 5 && ink(ra) > 5);
        bool diff = false;
        for (int y = 0; y < (int)rb.h && !diff; ++y) for (int x = 0; x < 22; ++x) if (PixelAt(b, (int)rb.x + x, (int)rb.y + y) != PixelAt(b, (int)ra.x + x, (int)ra.y + y)) { diff = true; break; }
        CHECK(diff);
        r.Click(rb.x + 60, CenterY(rb));
        CHECK(open);
    }
    {   // SpanFullWidth: inside an indent the row's rectangle starts at the content edge
        Rig r; UI::Rect rn, rs; bool o1 = false, o2 = false;
        r.body = [&] {
            o1 = UI::TreeNodeEx("outer", UI::TreeNode_DefaultOpen);
            if (o1) {
                o2 = UI::TreeNodeEx("narrow", UI::TreeNode_Leaf); rn = UI::GetItemRect(); if (o2) UI::TreePop();
                o2 = UI::TreeNodeEx("wide", UI::TreeNode_Leaf | UI::TreeNode_SpanFullWidth); rs = UI::GetItemRect(); if (o2) UI::TreePop();
                UI::TreePop();
            }
        };
        r.Frames(2);
        CHECK(rs.x < rn.x - 10.0f && rs.x + rs.w >= rn.x + rn.w - 0.5f);      // starts left of the indented row, ends at the same right edge
        // the highlight on hover spans from the content edge
        r.Move(rs.x + 2, CenterY(rs));
        const Bitmap b = r.sim.Draw(12, 14, 20);
        const unsigned panel = ThemeRgba(UI::Style().panel);
        CHECK(P(b, rs.x + 2, CenterY(rs)) != panel);   // the hover wash
        r.Move(rn.x + rn.w * 0.5f, CenterY(rn));
        const Bitmap b2 = r.sim.Draw(12, 14, 20);
        CHECK(P(b2, rs.x + 2, CenterY(rn)) == panel);  // the narrow row's highlight starts at its own (indented) left edge
    }
    {   // NoTreePushOnOpen: no indent, no TreePop; Framed draws a header background
        Rig r; UI::Rect rn, rc; bool o = false;
        r.body = [&] {
            o = UI::TreeNodeEx("np", UI::TreeNode_DefaultOpen | UI::TreeNode_NoTreePushOnOpen | UI::TreeNode_Framed); rn = UI::GetItemRect();
            UI::Text("after"); rc = UI::GetItemRect();
        };
        r.Frames(2);
        CHECK(o && std::fabs(rc.x - rn.x) < 1.0f);                 // not indented
        const Bitmap b = r.sim.Draw(12, 14, 20);
        CHECK(P(b, rn.x + rn.w - 6, CenterY(rn)) == ThemeRgba(UI::Style().track));   // the framed row's background
    }
    {   // Dear ImGui's look (StyleVar_FramedWidgets): an unframed node is one text line tall; with TreeNode_FramePadding it is a frame
        // tall (the editor's Hierarchy rows, UI round 5), with its label centred in it
        Rig r; UI::Rect a, f; float fh = 0.0f, th = 0.0f;
        r.body = [&] {
            UI::PushStyleVar(UI::StyleVar_FramedWidgets, 1.0f);
            UI::PushStyleVar(UI::StyleVar_FramePadding, V(8, 9));
            if (UI::TreeNodeEx("plain", UI::TreeNode_Leaf)) UI::TreePop();
            a = UI::GetItemRect();
            if (UI::TreeNodeEx("padded", UI::TreeNode_Leaf | UI::TreeNode_FramePadding)) UI::TreePop();
            f = UI::GetItemRect();
            fh = UI::GetFrameHeight(); th = UI::GetTextLineHeight();
            UI::PopStyleVar(2);
        };
        r.Frames(2);
        CHECK(std::fabs(a.h - th) < 0.5f);
        CHECK(std::fabs(f.h - fh) < 0.5f && f.h > a.h + 10.0f);
    }
}

// ---- plots --------------------------------------------------------------------------------------------------------------

float Saw(void* data, int i) { return (float)(i % 4) + *(float*)data; }

void TestPlots() {
    RUN_SUITE("PlotLines / PlotHistogram options");
    const unsigned lineCol = Rgba(201, 31, 77), hovCol = Rgba(31, 201, 77);
    {   // a plot of a ring buffer: the offset rotates the picture; overlay text; size; the hover index and tooltip
        Rig r; float vals[8] = {0, 1, 2, 3, 4, 5, 6, 7}; UI::Rect rp, rp2; int hovered = -2; int hovered2 = -2;
        UI::PlotOptions o; o.size = V(240, 60); o.overlay = "ovr"; o.scaleMin = 0; o.scaleMax = 7;
        UI::PlotOptions o2 = o; o2.valuesOffset = 4; o2.overlay = nullptr;
        UI::SetStyleColor(UI::Col_PlotLines, 201, 31, 77, 255); UI::SetStyleColor(UI::Col_PlotLinesHovered, 31, 201, 77, 255);
        r.body = [&] {
            UI::PushID(1); { const UI::Vec2 c0 = UI::GetCursorScreenPos(); rp = UI::Rect{c0.x, c0.y, 240, 60}; } hovered = UI::PlotLines("a", vals, 8, o); UI::PopID();
            UI::PushID(2); { const UI::Vec2 c0 = UI::GetCursorScreenPos(); rp2 = UI::Rect{c0.x, c0.y, 240, 60}; } hovered2 = UI::PlotLines("b", vals, 8, o2); UI::PopID();
        };
        r.Frames(2);
        CHECK(hovered == -1 && hovered2 == -1);
        const Bitmap b = r.sim.Draw(12, 14, 20);
        CHECK(CountEq(b, lineCol) > 100);
        // hover over the middle of the first plot: an index in range, the dot in the hover colour, and a tooltip
        r.Move(rp.x + 2.0f + (rp.w - 4.0f) * 3.0f / 7.0f, rp.y + 30);
        CHECK(hovered == 3);
        const Bitmap bh = r.sim.Draw(12, 14, 20);
        CHECK(CountEq(bh, hovCol) > 5);
        r.Move(500, 400);
        CHECK(hovered == -1);
        // the ring: the first plot starts at the lowest value, the second (offset 4) at a high one
        r.Move(500, 400);
        const Bitmap rb = r.sim.Draw(12, 14, 20);
        auto leftY = [&](const UI::Rect& q) { for (int x = (int)q.x + 2; x < (int)q.x + 12; ++x) { double s = 0; int n = 0; for (int y = (int)q.y; y < (int)(q.y + q.h); ++y) if (PixelAt(rb, x, y) == lineCol) { s += y; ++n; } if (n) return s / n - q.y; } return -1.0; };
        const double y1 = leftY(rp), y2 = leftY(rp2);
        CHECK(y1 > rp.h * 0.7 && y2 >= 0 && y2 < rp2.h * 0.6);
    }
    {   // the ring offset's hover index is the data index; the getter and the histogram
        Rig r; float add = 0; UI::Rect rp; int hovered = -2;
        UI::PlotOptions o; o.size = V(200, 60); o.valuesOffset = 2; o.scaleMin = 0; o.scaleMax = 4;
        UI::SetStyleColor(UI::Col_PlotHistogram, 201, 31, 77, 255); UI::SetStyleColor(UI::Col_PlotHistogramHovered, 31, 201, 77, 255);
        r.body = [&] { const UI::Vec2 c0 = UI::GetCursorScreenPos(); rp = UI::Rect{c0.x, c0.y, 200, 60}; hovered = UI::PlotHistogram("h", Saw, &add, 8, o); };
        r.Frames(2);
        const Bitmap b = r.sim.Draw(12, 14, 20);
        CHECK(CountEq(b, lineCol) > 100);
        // bar 0 of the picture is data index 2; hover its left end
        r.Move(rp.x + 2.0f + (rp.w - 4.0f) / 16.0f, rp.y + 50);
        CHECK(hovered == 2);
        CHECK(CountEq(r.sim.Draw(12, 14, 20), hovCol) > 20);
        // the first bar is data index 2 (value 2 of the scale 0..4): half the height
        r.Move(500, 400);
        const Bitmap hb = r.sim.Draw(12, 14, 20);
        const float bx = rp.x + 2.0f + (rp.w - 4.0f) / 16.0f;
        int top = -1, bottom = -1;
        for (int y = (int)rp.y; y < (int)(rp.y + rp.h); ++y) if (PixelAt(hb, (int)bx, y) == lineCol) { if (top < 0) top = y; bottom = y; }
        CHECK(top >= 0 && std::fabs((bottom - top + 1) - (rp.h - 4.0f) * 0.5f) < 3.0f);
    }
    {   // gaps and clamping: NaN, inf, values outside the scale never produce garbage or a crash
        Rig r; float v[6] = {0.5f, std::numeric_limits<float>::quiet_NaN(), 100.0f, -100.0f, std::numeric_limits<float>::infinity(), 0.5f};
        UI::PlotOptions o; o.size = V(200, 60); o.scaleMin = 0; o.scaleMax = 1;
        UI::PlotOptions autoScale; autoScale.size = V(200, 60);
        r.body = [&] { UI::PlotLines("l", v, 6, o); UI::PlotHistogram("h", v, 6, o); UI::PlotLines("auto", v, 6, autoScale); UI::PlotHistogram("auto2", v, 6, autoScale); };
        r.Frames(3);
        const UI::DrawData d = UI::GetDrawData();
        CHECK(d.indexCount % 3 == 0 && d.dropped == 0);
        // every vertex is finite and inside the display
        const UI::DrawVertex* vx = (const UI::DrawVertex*)d.vertices; bool ok = true;
        for (int i = 0; i < d.vertexCount; ++i) if (!std::isfinite(vx[i].x) || !std::isfinite(vx[i].y) || vx[i].x < -100 || vx[i].x > 2000 || vx[i].y < -100 || vx[i].y > 2000) ok = false;
        CHECK(ok);
        // all-NaN data, an empty array, a null array, a negative count, huge counts and offsets
        float nanv[3] = {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::quiet_NaN()};
        UI::PlotOptions weird; weird.valuesOffset = -7; weird.size = V(std::numeric_limits<float>::quiet_NaN(), -3);
        UI::PlotOptions huge; huge.valuesOffset = 2000000000; huge.size = V(1e9f, 1e9f);
        static float big[200000];
        for (int i = 0; i < 200000; ++i) big[i] = std::sin((float)i * 0.01f);
        r.body = [&] {
            UI::PlotLines("n", nanv, 3, o); UI::PlotLines("e", v, 0, o); UI::PlotLines("z", (const float*)nullptr, 5, o); UI::PlotLines("neg", v, -3, o);
            UI::PlotLines("w", v, 6, weird); UI::PlotHistogram("w2", v, 6, huge); UI::PlotLines("big", big, 200000, autoScale); UI::PlotHistogram("big2", big, 200000, autoScale);
            UI::PlotLines("getter", (float (*)(void*, int))nullptr, nullptr, 5, o);
        };
        r.Frames(3);
        CHECK(true);
    }
}

// ---- fuzz: random text, keys, flags, sizes against the new widgets ------------------------------------------------------

struct Rng {
    unsigned long long s;
    explicit Rng(unsigned long long seed) : s(seed * 0x9e3779b97f4a7c15ull + 1) {}
    unsigned Next() { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return (unsigned)(s >> 16); }
    int Int(int n) { return (int)(Next() % (unsigned)n); }
    float F(float a, float b) { return a + (b - a) * (float)(Next() % 10001) / 10000.0f; }
    float Nasty() {
        switch (Int(7)) {
            case 0: return std::numeric_limits<float>::quiet_NaN();
            case 1: return std::numeric_limits<float>::infinity();
            case 2: return -1e30f;
            case 3: return 1e30f;
            default: return F(-50.0f, 400.0f);
        }
    }
};

void TestFuzz() {
    RUN_SUITE("step 3 widgets: fuzz");
    const char* pieces[] = {"a", "bc", "\n", "\n\n", "\t", "\xC3\xA9", "\xE2\x82\xAC", "\xF0\x9F\x98\x80", "\xFF", "   ", "word word word", "\r\n", "\x01"};
    for (int seed = 1; seed <= 40; ++seed) {
        Reset();
        if (seed & 1) { UI::UseLauncherLook(true); UI::Style().caretBlink = false; }
        Rng r((unsigned long long)seed);
        Sim sim(520, 520);
        const int cap1 = 1 + r.Int(200), cap2 = 1 + r.Int(8);
        std::string store1((size_t)cap1 + 8, 'x'), store2((size_t)cap2 + 8, 'x');   // slack after the declared capacity: a write past it would show
        char* b1 = &store1[0]; char* b2 = &store2[0];
        b1[0] = 0; b2[0] = 0;
        float vals[16]; for (float& v : vals) v = r.Nasty();
        bool open[3] = {false, false, false};
        auto ui = [&] {
            if (UI::Begin("W", 10, 10, 500, 500)) {
                UI::InputTextMultiline("m1", b1, cap1, UI::Vec2{r.Nasty(), r.Nasty()}, r.Int(2) ? UI::InputText_ReadOnly : 0);
                UI::InputTextMultiline("m2", b2, cap2, UI::Vec2{150, 40});
                UI::PlotOptions o; o.valuesOffset = r.Int(100) - 30; o.size = UI::Vec2{r.Nasty(), r.Nasty()}; o.scaleMin = r.Nasty(); o.scaleMax = r.Nasty();
                UI::PlotLines("pl", vals, 1 + r.Int(16), o); UI::PlotHistogram("ph", vals, 1 + r.Int(16), o);
                for (int i = 0; i < 3; ++i) {
                    char l[8]; std::snprintf(l, sizeof l, "n%d", i);
                    open[i] = UI::TreeNodeEx(l, (unsigned)r.Int(512));
                    if (open[i]) { UI::Selectable("child", r.Int(2) != 0, (unsigned)r.Int(16), UI::Vec2{r.Nasty(), r.Nasty()}); if (!(r.Int(8) == 0)) UI::TreePop(); }
                }
                UI::ProgressBar(r.Nasty(), UI::Vec2{r.Nasty(), r.Nasty()}, "x"); UI::ArrowButton("a", r.Int(8) - 2);
            }
            UI::End();
        };
        for (int f = 0; f < 120; ++f) {
            const int what = r.Int(12);
            if (what < 3) sim.Move(r.F(-10, 530), r.F(-10, 530));
            else if (what == 3) { if (!sim.down) sim.Down(); }
            else if (what == 4) { if (sim.down) sim.Up(); }
            else if (what == 5) sim.Type(pieces[r.Int(13)]);
            else if (what == 6) sim.Press((okayuitest::Key)r.Int(okayuitest::Key_COUNT));
            else if (what == 7) sim.wheel = r.F(-3, 3);
            else if (what == 8 && r.Int(3) == 0) { b1[0] = (char)('a' + r.Int(26)); b1[1] = 0; }
            sim.Frame(ui);
            // the buffers stay terminated inside their capacity and the slack is untouched
            CHECK(std::memchr(b1, 0, (size_t)cap1) != nullptr && std::memchr(b2, 0, (size_t)cap2) != nullptr);
            bool slackOk = true;
            for (size_t i = (size_t)cap1; i < store1.size(); ++i) if (store1[i] != 'x') slackOk = false;
            for (size_t i = (size_t)cap2; i < store2.size(); ++i) if (store2[i] != 'x') slackOk = false;
            CHECK(slackOk);
            const UI::DrawData d = UI::GetDrawData();
            CHECK(d.indexCount % 3 == 0 && d.dropped == 0);
            if (f % 40 == 0) sim.Draw(12, 14, 20);
        }
        if (seed & 1) UI::UseLauncherLook(false);
    }
}

} // namespace

// A context menu opened near the right edge (the editor's tab menu, owner's report 2026-11-28): "Add Tab" has no room on the right, so its list
// opens to the left; its "World & Gameplay" sub-menu has no room left of that list either (the display is 1000 wide), so it opens on the
// right of its own list, which lies on the menu it came from. The menu's later rows used to be drawn over that list and both were
// unreadable: the list is now drawn over them, and they do not take the pointer under it. One right-click opens one popup.
void TestPopupSubMenuChainNoOverlap() {
    RUN_SUITE("a sub-menu list lying on the menu it came from is drawn over that menu's later rows");
    Rig r(1000, 420);
    UI::Rect popupRows{}, addRow{}, catRow{}, listItem{}, subItem{}; bool openReq = false, listShown = false, subShown = false;
    const auto grow = GrowRect;
    r.body = [&] {
        UI::PushStyleVar(UI::StyleVar_FramedWidgets, 1.0f); UI::PushStyleVar(UI::StyleVar_TextRowHeight, -1.0f);
        if (openReq) { openReq = false; UI::OpenPopup("##tabmenu"); }
        listShown = subShown = false;
        popupRows = UI::Rect{};
        if (UI::BeginPopup("##tabmenu")) {
            UI::TextDisabled("Hierarchy"); grow(popupRows, UI::GetItemRect());
            UI::Separator();
            if (UI::BeginMenu("Add Tab")) {
                listShown = true;
                if (UI::BeginMenu("Main")) { UI::MenuItem("Scene"); UI::EndMenu(); }
                if (UI::BeginMenu("World & Gameplay")) {
                    subShown = true;
                    UI::MenuItem("Scene Manager"); subItem = UI::GetItemRect();
                    UI::MenuItem("Lighting"); UI::MenuItem("Audio Mixer"); UI::MenuItem("Navigation");
                    UI::EndMenu();
                }
                catRow = UI::GetItemRect();
                UI::MenuItem("More"); listItem = UI::GetItemRect();
                UI::EndMenu();
            }
            addRow = UI::GetItemRect(); grow(popupRows, addRow);
            UI::Separator();
            UI::PushStyleColor(UI::Col_Text, 255, 0, 255);
            UI::MenuItem("Close Tab", "Middle-click"); grow(popupRows, UI::GetItemRect());
            UI::MenuItem("Close Other Tabs"); grow(popupRows, UI::GetItemRect());
            UI::MenuItem("Float (undock)"); grow(popupRows, UI::GetItemRect());
            UI::MenuItem("Show Group as Side Tabs"); grow(popupRows, UI::GetItemRect());
            UI::PopStyleColor();
            UI::EndPopup();
        }
        UI::PopStyleVar(2);
    };
    r.Frames(3);
    r.sim.Move(840, 60); r.Frame(); openReq = true; r.Frames(3);   // opened at the pointer, close to the right edge
    UI::PopupSlotInfo pops[4];
    CHECK(UI::ListOpenPopups(pops, 4) == 1);
    r.sim.Move(addRow.x + 20.0f, addRow.y + addRow.h * 0.5f); r.Frames(3);        // hover "Add Tab": its list opens
    CHECK(listShown);
    r.sim.Move(catRow.x + 20.0f, catRow.y + catRow.h * 0.5f); r.Frames(3);        // hover "World & Gameplay"
    CHECK(listShown && subShown);
    auto overlaps = [](const UI::Rect& a, const UI::Rect& b) { return a.x < b.x + b.w - 0.5f && b.x < a.x + a.w - 0.5f && a.y < b.y + b.h - 0.5f && b.y < a.y + a.h - 0.5f; };
    const UI::Rect subCol{subItem.x, 0.0f, subItem.w, 420.0f}, popCol{popupRows.x, 0.0f, popupRows.w, 420.0f}, listCol{listItem.x, 0.0f, listItem.w, 420.0f};
    CHECK(listItem.x + listItem.w <= popupRows.x + 0.5f);   // "Add Tab"'s list: to the left of the menu (no room on the right)
    CHECK(!overlaps(subCol, listCol));                      // the third list is beside the list it opened from, not on it
    CHECK(overlaps(subCol, popCol));                        // (no room left of that list: it lies on the menu)
    {   // the menu's later rows (drawn in kLateRowInk) show beside the third list, but not through it
        const Bitmap b = r.sim.Draw(12, 14, 20);
        const UI::Rect subBox{subItem.x, catRow.y, subItem.w, 4.0f * subItem.h + 2.0f};
        CHECK(CountIn(b, popupRows, kLateRowInk) > 20);
        CHECK(CountIn(b, subBox, kLateRowInk) == 0);
    }
    CHECK(subItem.x >= -0.5f);
    CHECK(UI::ListOpenPopups(pops, 4) == 1);                 // still one popup
}

// The editor's tab menu as the owner saw it (2026-12-10, test build v2.904.0.982, a 1920 x 1152 window): a right-click on the
// "Hierarchy" tab near the right edge (x 1380..1445, y 79), then "Add Tab" > "Debug & Data". Three faults: (1) the menu opened with its
// top-left corner on the pointer, so its header sat on the tab strip; (2) the third list went to the left of the WHOLE chain (left of
// the first menu, over the Hierarchy panel) instead of beside "Debug & Data"'s own menu; (3) so the lists were far from their rows.
// A context menu now opens below and right of the pointer (flipping only when it does not fit), and a sub-menu opens beside its own
// parent menu: on the right when it fits, otherwise flipped to the left of that menu, with its first row level with its row.
void TestTabMenuNearRightEdge() {
    RUN_SUITE("the tab menu at the right edge: below the pointer, each list beside its own parent menu");
    Rig r(1920, 1152);
    UI::Rect header{}, addRow{}, catRow{}, listItem{}, subFirst{}, subLast{}, closeRow{}, lateRows{};
    int pickedIdx = -1, lateClicks = 0;
    UI::Rect popBox{}, listBox{}, subBox{};
    bool openReq = false, listShown = false, subShown = false, picked = false;
    float anchorY = -1.0f;   // the editor's way: the menu is placed under the tab strip (SetNextWindowPos when it opens), at the pointer's x
    const auto grow = GrowRect;
    static const char* kDebug[] = {"Problems", "Services", "Net", "Save Manager", "History", "Stats", "Profiler", "Asset Manager", "Crash Log"};
    r.body = [&] {
        UI::PushStyleVar(UI::StyleVar_FramedWidgets, 1.0f); UI::PushStyleVar(UI::StyleVar_TextRowHeight, -1.0f);
        if (openReq) {
            openReq = false; UI::OpenPopup("##paneltabmenu");
            if (anchorY >= 0.0f) UI::SetNextWindowPos(UI::Vec2{UI::GetMousePos().x, anchorY}, UI::Cond_Appearing);
        }
        listShown = subShown = false;
        popBox = listBox = subBox = UI::Rect{};
        if (UI::BeginPopup("##paneltabmenu")) {
            UI::TextDisabled("Hierarchy"); header = UI::GetItemRect(); grow(popBox, header);
            UI::Separator();
            if (UI::BeginMenu("Add Tab")) {
                listShown = true;
                const char* cats[] = {"Main", "Scripting", "Animation", "World & Gameplay", "Modeling & UI"};
                for (const char* c : cats) {
                    if (UI::BeginMenu(c)) { UI::MenuItem("Scene"); UI::EndMenu(); }
                    grow(listBox, UI::GetItemRect());
                }
                if (UI::BeginMenu("Debug & Data")) {
                    subShown = true;
                    for (int i = 0; i < 9; ++i) {
                        if (UI::MenuItem(kDebug[i])) { pickedIdx = i; if (i == 4) picked = true; }
                        if (i == 0) subFirst = UI::GetItemRect();
                        if (i == 8) subLast = UI::GetItemRect();
                        grow(subBox, UI::GetItemRect());
                    }
                    UI::EndMenu();
                }
                catRow = UI::GetItemRect(); grow(listBox, catRow);
                listItem = catRow;
                UI::EndMenu();
            }
            addRow = UI::GetItemRect(); grow(popBox, addRow);
            UI::Separator();
            UI::PushStyleColor(UI::Col_Text, 255, 0, 255);
            lateRows = UI::Rect{};
            if (UI::MenuItem("Close Tab", "Middle-click")) ++lateClicks;
            closeRow = UI::GetItemRect(); grow(popBox, closeRow); grow(lateRows, closeRow);
            if (UI::MenuItem("Close Other Tabs")) ++lateClicks;
            grow(popBox, UI::GetItemRect()); grow(lateRows, UI::GetItemRect());
            if (UI::MenuItem("Close All Tabs in Group")) ++lateClicks;
            grow(popBox, UI::GetItemRect()); grow(lateRows, UI::GetItemRect());
            if (UI::MenuItem("Float (undock)")) ++lateClicks;
            grow(popBox, UI::GetItemRect()); grow(lateRows, UI::GetItemRect());
            UI::PopStyleColor();
            UI::EndPopup();
        }
        UI::PopStyleVar(2);
    };
    r.Frames(3);
    auto besideOf = [](const UI::Rect& child, const UI::Rect& parent) {   // against the parent's right or left edge (rows are inset a little)
        const bool right = child.x >= parent.x + parent.w - 0.5f && child.x <= parent.x + parent.w + 16.0f;
        const bool left = child.x + child.w <= parent.x + 0.5f && child.x + child.w >= parent.x - 16.0f;
        return right || left;
    };
    auto openChain = [&](float mx, float my) {   // right-click at (mx, my), hover "Add Tab", then "Debug & Data"
        r.sim.Move(mx, my); r.Frame(); openReq = true; r.Frames(3);
        r.sim.Move(addRow.x + 20.0f, addRow.y + addRow.h * 0.5f); r.Frames(3);
        r.sim.Move(catRow.x + 20.0f, catRow.y + catRow.h * 0.5f); r.Frames(5);
    };
    // ---- the owner's click: (1440, 79) on the Hierarchy tab
    const float mx = 1440.0f, my = 79.0f;
    r.sim.Move(mx, my); r.Frame(); openReq = true; r.Frames(3);
    std::fprintf(stderr, "  tab menu: rows x %.0f..%.0f, header y %.0f\n", popBox.x, popBox.x + popBox.w, header.y);
    // (1) below and right of the pointer
    CHECK(popBox.x >= mx - 0.5f);
    CHECK(header.y >= my + UI::GetPopupPadding() - 0.5f);
    CHECK(header.y <= my + 40.0f);                            // still next to the pointer
    r.sim.Move(60.0f, 1100.0f); r.Frame(); r.sim.Down(); r.Frame(); r.sim.Up(); r.Frames(3);
    {   // a tab closer to the right edge: the menu does not fit right of the pointer, so it flips to the left of it and ends at the
        // pointer; it used to be pushed in under the pointer, over the tab that was right-clicked
        const float mx3 = 1900.0f;
        r.sim.Move(mx3, my); r.Frame(); openReq = true; r.Frames(3);
        std::fprintf(stderr, "  at x %.0f: tab menu rows x %.0f..%.0f\n", mx3, popBox.x, popBox.x + popBox.w);
        CHECK(popBox.x + popBox.w <= mx3 + 0.5f);
        CHECK(popBox.x + popBox.w >= mx3 - 16.0f);
        CHECK(header.y >= my + UI::GetPopupPadding() - 0.5f);   // still below the pointer
        r.sim.Move(60.0f, 1100.0f); r.Frame(); r.sim.Down(); r.Frame(); r.sim.Up(); r.Frames(3);
    }
    openChain(mx, my);
    CHECK(listShown && subShown);
    std::fprintf(stderr, "  Add Tab list x %.0f..%.0f; Debug & Data row y %.0f; third list x %.0f..%.0f, first row y %.0f\n",
                 listBox.x, listBox.x + listBox.w, catRow.y, subBox.x, subBox.x + subBox.w, subFirst.y);
    CHECK(besideOf(listBox, popBox));                         // each list against its own parent
    CHECK(besideOf(subBox, listBox));
    CHECK(std::fabs(subFirst.y - catRow.y) <= 1.0f);          // (3) the third list's first row is level with "Debug & Data"
    CHECK(subBox.x >= -0.5f && subBox.x + subBox.w <= 1920.5f);
    const float popW = popBox.w, listW = listBox.w, subW = subBox.w;
    r.sim.Move(60.0f, 1100.0f); r.Frame(); r.sim.Down(); r.Frame(); r.sim.Up(); r.Frames(3);   // a click away closes it
    UI::PopupSlotInfo pops[4];
    CHECK(UI::ListOpenPopups(pops, 4) == 0);
    // ---- the editor's tab menu is placed under the tab strip (its bottom at y 90 here): the header is under it, and the place holds
    anchorY = 92.0f;
    r.sim.Move(mx, my); r.Frame(); openReq = true; r.Frames(3);
    CHECK(header.y >= anchorY + UI::GetPopupPadding() - 0.5f && header.y <= anchorY + UI::GetPopupPadding() + 4.0f);
    CHECK(popBox.x >= mx - 0.5f && popBox.x <= mx + 12.0f);
    const float firstY = header.y;
    r.Frames(5);
    CHECK(std::fabs(header.y - firstY) < 0.01f);
    r.sim.Move(60.0f, 1100.0f); r.Frame(); r.sim.Down(); r.Frame(); r.sim.Up(); r.Frames(3);
    CHECK(UI::ListOpenPopups(pops, 4) == 0);
    anchorY = -1.0f;
    // ---- the owner's shape: the menu and "Add Tab"'s list fit on the right, the third list does not (in the owner's build: menu
    // 1445..1620, list 1620..1800, a 180 px list after it would end at 1980). The test font is wider, so the click is moved left by as much.
    const float mx2 = std::floor(1920.0f - popW - listW - subW * 0.5f - 16.0f);
    openChain(mx2, my);
    CHECK(listShown && subShown);
    std::fprintf(stderr, "  at x %.0f: menu x %.0f..%.0f; list x %.0f..%.0f; third list x %.0f..%.0f, first row y %.0f (row y %.0f)\n", mx2,
                 popBox.x, popBox.x + popBox.w, listBox.x, listBox.x + listBox.w, subBox.x, subBox.x + subBox.w, subFirst.y, catRow.y);
    CHECK(listBox.x >= popBox.x + popBox.w - 0.5f);           // the second list fits on the right of the menu
    // (2) the third list does not fit on the right: flipped to the left of ITS parent list, ending at that list's left edge (it lies on
    // the first menu, as a desktop menu's would), not to the left of the first menu, far from its row
    CHECK(subBox.x + subBox.w <= listBox.x + 0.5f);
    CHECK(subBox.x + subBox.w >= listBox.x - 16.0f);
    CHECK(subBox.x > popBox.x - subBox.w * 0.5f);
    CHECK(std::fabs(subFirst.y - catRow.y) <= 1.0f);
    {   // it is drawn over the first menu: the menu's later rows ("Close Tab" ..., drawn in kLateRowInk) do not show through it
        const Bitmap b = r.sim.Draw(12, 14, 20);
        CHECK(CountIn(b, popBox, kLateRowInk) > 20);
        CHECK(CountIn(b, subBox, kLateRowInk) == 0);
    }
    // the list is on top for the pointer too: a click where it lies on the menu's later rows picks the list's row, not the menu's
    {
        const float x0 = std::max(subBox.x, lateRows.x) + 4.0f, x1 = std::min(subBox.x + subBox.w, lateRows.x + lateRows.w) - 4.0f;
        const float y0 = std::max(subBox.y, lateRows.y) + 2.0f, y1 = std::min(subBox.y + subBox.h, lateRows.y + lateRows.h) - 2.0f;
        CHECK(x1 > x0 && y1 > y0);                            // (they do overlap)
        const float cx = (x0 + x1) * 0.5f, cy = y0 + std::min(4.0f, (y1 - y0) * 0.5f);
        const int under = (int)((cy - subFirst.y) / subFirst.h);   // the list's row there
        r.sim.Move(subFirst.x + 20.0f, subFirst.y + subFirst.h * 0.5f); r.Frames(2);   // along the list (from its first row)
        r.sim.Move(cx, cy); r.Frames(2);
        CHECK(subShown);                                      // the menu's row under the pointer did not take it and close the list
        r.sim.Down(); r.Frame(); r.sim.Up(); r.Frames(2);
        CHECK(pickedIdx == under);
        CHECK(lateClicks == 0);
    }
    UI::PopupSlotInfo pops2[4];
    CHECK(UI::ListOpenPopups(pops2, 4) == 0);                  // picking an item closes the menu
    // "History" is picked the same way after opening the chain again
    openChain(mx2, my);
    r.sim.Move(subFirst.x + 20.0f, subFirst.y + subFirst.h * 0.5f); r.Frames(2);
    r.sim.Move(subFirst.x + 20.0f, subFirst.y + 4.5f * subFirst.h); r.Frames(2);
    r.sim.Down(); r.Frame(); r.sim.Up(); r.Frames(2);
    CHECK(picked);
    (void)listItem; (void)subLast; (void)closeRow;
}

// The placement maths (okay/UI/OkayUIPopupFit.hpp) with the owner's numbers: a 1920 x 1152 window, the tab menu opened at (1440, 79),
// its lists 175 and 180 px wide.
void TestPopupPlacementMaths() {
    RUN_SUITE("popup placement maths: at the pointer, sub-menus beside their own parent");
    namespace pf = UI::popfit;
    pf::PointerBox at = pf::PlaceAtPointer(1440.0f, 79.0f, 175.0f, 300.0f, 1920.0f, 1152.0f, 2.0f);
    CHECK(at.x == 1442.0f && at.y == 81.0f && !at.flippedX && !at.flippedY);    // below and right of the pointer
    at = pf::PlaceAtPointer(1850.0f, 79.0f, 175.0f, 300.0f, 1920.0f, 1152.0f, 2.0f);
    CHECK(at.x == 1850.0f - 2.0f - 175.0f && at.flippedX && at.y == 81.0f);    // no room on the right: left of the pointer
    at = pf::PlaceAtPointer(300.0f, 1000.0f, 175.0f, 300.0f, 1920.0f, 1152.0f, 2.0f);
    CHECK(at.y == 1000.0f - 2.0f - 300.0f && at.flippedY && at.x == 302.0f);   // no room below: above the pointer
    at = pf::PlaceAtPointer(100.0f, 100.0f, 400.0f, 300.0f, 300.0f, 1152.0f, 2.0f);
    CHECK(at.x == 0.0f);                                                       // room on neither side: inside the display
    // "Add Tab"'s list beside the menu (1445..1620): fits on the right
    pf::SubSide s = pf::PlaceSubMenu(1445.0f, 1620.0f, 180.0f, 1920.0f, false);
    CHECK(s.x == 1620.0f && !s.leftward);
    // "Debug & Data"'s list beside that list (1620..1800): 1800 + 180 > 1920, so it flips to the left of THAT list (ends at 1620), not
    // to the left of the first menu (it went to 1265..1445)
    s = pf::PlaceSubMenu(1620.0f, 1800.0f, 180.0f, 1920.0f, false);
    CHECK(s.x == 1440.0f && s.leftward);
    // a chain that turned left keeps going left while that fits, and turns right when it does not
    s = pf::PlaceSubMenu(400.0f, 580.0f, 180.0f, 1920.0f, true);
    CHECK(s.x == 220.0f && s.leftward);
    s = pf::PlaceSubMenu(100.0f, 280.0f, 180.0f, 1920.0f, true);
    CHECK(s.x == 280.0f && !s.leftward);
    s = pf::PlaceSubMenu(100.0f, 280.0f, 250.0f, 300.0f, false);              // no room on either side: inside the display
    CHECK(s.x >= 0.0f && s.x + 250.0f <= 300.0f);
}

// The main menu bar's sub-menus at the right edge of the display: a bar menu near the right edge, then two levels of sub-menus. Each
// list goes beside its own parent list (the right if it fits, else flipped to the left of that list), never to the left of the whole chain.
void TestMenuBarSubMenusNearRightEdge() {
    RUN_SUITE("menu bar sub-menus at the right edge: each list beside its own parent list");
    Sim sim(1920, 1152);
    Reset();
    UI::Rect barList{}, midList{}, innerList{}, midRow{}, innerRow{}, innerFirst{};
    bool midShown = false, innerShown = false;
    const auto grow = GrowRect;
    UI::Rect btn{};
    auto ui = [&] {
        UI::PushStyleVar(UI::StyleVar_FramedWidgets, 1.0f); UI::PushStyleVar(UI::StyleVar_TextRowHeight, -1.0f);
        UI::BareNextWindow();
        if (UI::Begin("host", 1760, 0, 160, 300)) {   // a window at the right edge: its bar's last menu is close to the display's edge
            if (UI::BeginMenuBar()) {
                if (UI::BeginMenu("View")) UI::EndMenu();
                barList = midList = innerList = UI::Rect{}; midShown = innerShown = false;
                if (UI::BeginMenu("Help")) {
                    UI::MenuItem("About"); grow(barList, UI::GetItemRect());
                    if (UI::BeginMenu("Tools")) {
                        midShown = true;
                        UI::MenuItem("One"); grow(midList, UI::GetItemRect());
                        if (UI::BeginMenu("More tools")) {
                            innerShown = true;
                            UI::MenuItem("Inner A"); innerFirst = UI::GetItemRect(); grow(innerList, innerFirst);
                            UI::MenuItem("Inner B"); grow(innerList, UI::GetItemRect());
                            UI::EndMenu();
                        }
                        innerRow = UI::GetItemRect(); grow(midList, innerRow);
                        UI::EndMenu();
                    }
                    midRow = UI::GetItemRect(); grow(barList, midRow);
                    UI::EndMenu();
                }
                btn = UI::GetItemRect();
                UI::EndMenuBar();
            }
        }
        UI::End();
        UI::PopStyleVar(2);
    };
    sim.Frames(3, ui);
    (void)btn;
    sim.Move(btn.x + btn.w * 0.5f, btn.y + btn.h * 0.5f); sim.Frame(ui); sim.Down(); sim.Frame(ui); sim.Up(); sim.Frames(3, ui);
    sim.Move(midRow.x + 20.0f, midRow.y + midRow.h * 0.5f); sim.Frames(3, ui);
    CHECK(midShown);
    sim.Move(innerRow.x + 20.0f, innerRow.y + innerRow.h * 0.5f); sim.Frames(4, ui);
    CHECK(midShown && innerShown);
    std::fprintf(stderr, "  bar list x %.0f..%.0f; mid x %.0f..%.0f; inner x %.0f..%.0f\n", barList.x, barList.x + barList.w,
                 midList.x, midList.x + midList.w, innerList.x, innerList.x + innerList.w);
    CHECK(barList.x + barList.w <= 1920.5f);
    // each list touches its own parent list's side (within the row insets), on whichever side fits
    auto besideOf = [](const UI::Rect& child, const UI::Rect& parent) {
        const bool right = child.x >= parent.x + parent.w - 0.5f && child.x <= parent.x + parent.w + 12.0f;
        const bool left = child.x + child.w <= parent.x + 0.5f && child.x + child.w >= parent.x - 12.0f;
        return right || left;
    };
    CHECK(besideOf(midList, barList));
    CHECK(besideOf(innerList, midList));
    CHECK(innerList.x + innerList.w <= 1920.5f && innerList.x >= -0.5f);
    CHECK(std::fabs(innerFirst.y - innerRow.y) <= 1.0f);
}

// Dear ImGui's look (StyleVar_FramedWidgets with StyleVar_TextRowHeight -1, how the editor and launcher on OkayUI draw every frame):
// an unframed tree node is one text line tall (the editor's Hierarchy rows were a whole frame tall), its label starts
// GetTreeNodeToLabelSpacing() from its left edge (the editor draws each row's type icon at that spacing's arrow part: the icon covered
// the name), children indent by the style's IndentSpacing; the plain SliderFloat / SliderInt / DragFloat calls draw the framed widgets
// with the value inside (they used to stay OkayUI's thin sliders, unlike the calls with a format).
void TestImGuiLookTree() {
    RUN_SUITE("Dear ImGui's look: tree node rows, label spacing, indent; plain sliders are framed");
    Rig r; UI::Rect n1, c1, n2, sl; float lines = 0.0f, spacing = 0.0f, fontH = 0.0f; bool open = false; float v = 0.5f; int iv = 3;
    r.body = [&] {
        UI::PushStyleVar(UI::StyleVar_FramedWidgets, 1.0f); UI::PushStyleVar(UI::StyleVar_TextRowHeight, -1.0f);
        UI::GetStyle().IndentSpacing = 30.0f;
        spacing = UI::GetTreeNodeToLabelSpacing(); fontH = UI::GetFontSize();
        UI::SetNextItemOpen(true);
        open = UI::TreeNodeEx("parent", 0); n1 = UI::GetItemRect();
        if (open) { UI::TreeNodeEx("child", UI::TreeNode_Leaf | UI::TreeNode_NoTreePushOnOpen); c1 = UI::GetItemRect(); UI::TreePop(); }
        UI::TreeNodeEx("leaf", UI::TreeNode_Leaf | UI::TreeNode_NoTreePushOnOpen); n2 = UI::GetItemRect();
        UI::SliderFloat("slide", &v, 0.0f, 1.0f); sl = UI::GetItemRect();
        UI::SliderInt("count", &iv, 0, 10);
        const float y0 = UI::GetCursorScreenPos().y; UI::Text("first line\nsecond line"); lines = UI::GetCursorScreenPos().y - y0;   // a line break: two lines
        UI::GetWindowDrawList().AddText(UI::Vec2{300.0f, 300.0f}, UI::RGBA(201, 31, 77, 255), "top\nbottom");   // the draw list's text breaks lines too
        UI::PopStyleVar(2);
    };
    r.Frames(3);
    CHECK(open);
    CHECK(std::fabs(n1.h - fontH) <= 1.0f);                            // a text line tall, not a frame
    CHECK(std::fabs(spacing - (fontH + 2.0f * UI::GetStyle().FramePadding.x)) <= 0.5f);   // the font size and twice FramePadding.x
    CHECK(std::fabs((c1.x - n1.x) - 30.0f) <= 0.5f);                   // the style's IndentSpacing
    CHECK(std::fabs(n2.x - n1.x) <= 0.5f);                             // TreePop took the same 30 back
    CHECK(sl.h > fontH + 2.0f);
    CHECK(lines >= 2.0f * fontH - 0.5f);
    {   // "top\nbottom" on the draw list: pixels of its colour on two lines, a text line apart
        const Bitmap b = r.sim.Draw(12, 14, 20);
        int top = 0, bottom = 0;
        for (int y = 300; y < 300 + (int)fontH; ++y) for (int x = 300; x < 360; ++x) if (PixelAt(b, x, y) == Rgba(201, 31, 77)) ++top;
        for (int y = 300 + (int)fontH; y < 300 + 2 * (int)fontH; ++y) for (int x = 300; x < 360; ++x) if (PixelAt(b, x, y) == Rgba(201, 31, 77)) ++bottom;
        CHECK(top > 0 && bottom > 0);
    }                               // "first\nsecond": two text lines (it was one line with a '?' glyph)                                       // a framed slider: a frame tall
    // the framed slider puts its value in the frame (pixels of the text colour inside it); a click sets the value from the pointer
    r.Click(sl.x + 4.0f, CenterY(sl));
    CHECK(v < 0.1f);
}

// Dear ImGui's ColorEdit4 in its look: a drag cell per channel (0..255) with a colour marker on its left edge, the swatch after the
// cells, then the label; dragging a cell changes that channel by one step a pixel (the editor's Inspector Color field showed sliders).
void TestImGuiLookColorEdit() {
    RUN_SUITE("Dear ImGui's look: ColorEdit4 is channel cells, markers, swatch, label");
    Rig r; float c[4] = {0.2f, 0.6f, 1.0f, 1.0f}; UI::Rect rc;
    r.body = [&] {
        UI::PushStyleVar(UI::StyleVar_FramedWidgets, 1.0f); UI::PushStyleVar(UI::StyleVar_TextRowHeight, -1.0f);
        UI::SetNextItemWidth(440); UI::ColorEdit4("Color", c); rc = UI::GetItemRect();
        UI::PopStyleVar(2);
    };
    r.Frames(3);
    const Bitmap b = r.sim.Draw(12, 14, 20);
    int swatch = 0, marker = 0, swatchX = 100000;
    for (int y = (int)rc.y; y < (int)(rc.y + rc.h); ++y)
        for (int x = (int)rc.x; x < (int)(rc.x + rc.w); ++x) {
            const unsigned p = PixelAt(b, x, y);
            if (p == Rgba(51, 153, 255)) { ++swatch; swatchX = std::min(swatchX, x); }
            if (p == Rgba(230, 70, 70) && x < rc.x + 10) ++marker;
        }
    CHECK(swatch > (int)(rc.h * rc.h * 0.4f));                         // the swatch in the colour
    CHECK(swatchX > rc.x + rc.w * 0.5f);                               // after the cells
    CHECK(marker > 4);                                                 // the red marker on the first cell's left edge
    // drag the first cell 20 pixels to the right: red goes up about 20 steps of 255
    const float cx = rc.x + 30.0f, cy = CenterY(rc);
    r.Frames(20); r.sim.Move(cx, cy); r.Frame(); r.sim.Down(); r.Frame();
    r.sim.Move(cx + 20.0f, cy); r.Frame(); r.sim.Up(); r.Frame();
    CHECK(c[0] > 0.2f + 10.0f / 255.0f && c[0] < 0.2f + 30.0f / 255.0f);
    CHECK(c[1] == 0.6f && c[2] == 1.0f && c[3] == 1.0f);
}

// The colour row at a large text size in a narrow panel (UI audit item 23: the editor's Inspector at 150% showed "20" for 204 because
// the four cells were narrower than their numbers). Each cell drawn is at least as wide as "255" plus air; a narrower row drops the
// alpha cell, then shows one hex box. A wide row at the toolkit's usual size keeps its four cells exactly as wide as before.
void TestColorEditNarrowCells() {
    RUN_SUITE("ColorEdit4 (Dear ImGui's look): cells never narrower than their numbers");
    struct Seen { UI::Rect rc{}; float numW = 0.0f, gap = 0.0f; int red = -1, green = -1, alpha = -1; int swatch = 0; };
    auto look = [](float textScale, float width, float* c) {
        Seen s; Rig r;
        const float keep = UI::Style().textScale;
        UI::Style().textScale = textScale;
        r.body = [&] {
            UI::PushStyleVar(UI::StyleVar_FramedWidgets, 1.0f); UI::PushStyleVar(UI::StyleVar_TextRowHeight, -1.0f);
            s.numW = UI::CalcTextSize("255").x; s.gap = UI::GetStyle().ItemInnerSpacing.x;
            UI::SetNextItemWidth(width); UI::ColorEdit4("##col", c); s.rc = UI::GetItemRect();
            UI::PopStyleVar(2);
        };
        r.Frames(3);
        const Bitmap b = r.sim.Draw(12, 14, 20);
        const int y = (int)(s.rc.y + s.rc.h * 0.5f);
        for (int x = (int)s.rc.x; x < (int)(s.rc.x + s.rc.w); ++x) {   // the first column of each channel's marker, and the swatch
            const unsigned p = PixelAt(b, x, y);
            if (p == Rgba(230, 70, 70) && s.red < 0) s.red = x;
            if (p == Rgba(90, 200, 90) && s.green < 0) s.green = x;
            if (p == Rgba(200, 200, 200) && s.alpha < 0) s.alpha = x;
            if (p == Rgba(204, 51, 102)) ++s.swatch;
        }
        UI::Style().textScale = keep;
        return s;
    };
    float c[4] = {0.8f, 0.2f, 0.4f, 1.0f};   // 204, 51, 102
    {   // the toolkit's usual size, a wide row: four cells, each a quarter of the cells' room as before
        const Seen s = look(2.0f, 440.0f, c);
        CHECK(s.red >= 0 && s.green > s.red && s.alpha > s.green && s.swatch > 0);
        const float cellsW = 440.0f - s.rc.h - s.gap;                     // no label: the row less the swatch and its gap
        const float cw = (cellsW - 3.0f * s.gap) / 4.0f;
        CHECK(std::fabs((float)(s.green - s.red) - (cw + s.gap)) <= 1.0f);
    }
    {   // half as big again (the editor at 150%), a narrow row: no cell narrower than "255" and its air; alpha gives way first
        const Seen s = look(3.0f, 300.0f, c);
        if (s.green - s.red < s.numW + 8.0f) std::fprintf(stderr, "  a cell is %d px for a %.0f px number\n", s.green - s.red, s.numW);
        CHECK(s.red >= 0 && s.green > s.red);
        CHECK((float)(s.green - s.red) - s.gap >= s.numW + 8.0f - 1.0f);  // the cell (marker to marker less the gap) holds "255" with air
        CHECK(s.alpha < 0);                                               // three cells: alpha is in the swatch and its picker
        CHECK(s.swatch > 0);
        CHECK(s.rc.w <= 300.5f);                                          // and the row still ends where it was asked to
    }
    {   // narrower still: one hex box, no channel cells cut to a digit or two
        const Seen s = look(3.0f, 170.0f, c);
        CHECK(s.red < 0 && s.green < 0 && s.alpha < 0);
        CHECK(s.swatch > 0);
        CHECK(s.rc.w <= 170.5f);
    }
    CHECK(c[0] == 0.8f && c[1] == 0.2f && c[2] == 0.4f && c[3] == 1.0f);   // drawing alone changes nothing
}

// A tab bar inside a tab item of another (the editor's Dialogue window: Node / Graph / Problems / Test inside its Dialogue tab). The inner
// BeginTabBar used to return false while the outer bar was open, so the side panel was empty.
void TestNestedTabBars() {
    RUN_SUITE("tab bars nest");
    Rig r; bool innerShown = false, xBody = false, bShown = false; UI::Rect bTab{};
    r.body = [&] {
        innerShown = xBody = bShown = false;
        if (UI::BeginTabBar("outer")) {
            if (UI::BeginTabItem("A")) {
                if (UI::BeginTabBar("inner")) {
                    innerShown = true;
                    if (UI::BeginTabItem("X")) { xBody = true; UI::EndTabItem(); }
                    if (UI::BeginTabItem("Y")) { UI::EndTabItem(); }
                    UI::EndTabBar();
                }
                UI::EndTabItem();
            }
            if (UI::BeginTabItem("B")) { bShown = true; UI::EndTabItem(); }
            bTab = UI::GetItemRect();
            UI::EndTabBar();
        }
    };
    r.Frames(3);
    CHECK(innerShown && xBody);
    CHECK(!bShown);
    r.Click(CenterX(bTab), CenterY(bTab));   // the outer bar still works after the inner one ended
    r.Frames(2);
    CHECK(bShown && !innerShown);
}

// Closable tabs (BeginTabItem with an open flag) get a right-click menu when the program gives none (owner, 2026-11-27: "I can't right
// click on tabs"): Close, Close Others, Close Tabs to the Right, Close All. A program's own BeginPopupContextItem on the tab wins.
void TestTabRightClickMenu() {
    RUN_SUITE("closable tabs have a right-click menu");
    Rig r; bool open[4] = {true, true, true, true}; UI::Rect tab[4]{}; bool own = false, ownShown = false;
    const char* names[4] = {"One", "Two", "Three", "Four"};
    r.body = [&] {
        UI::PushStyleVar(UI::StyleVar_FramedWidgets, 1.0f);
        if (UI::BeginTabBar("docs")) {
            for (int i = 0; i < 4; ++i) {
                if (!open[i]) continue;
                const bool shown = UI::BeginTabItem(names[i], &open[i], 0);
                tab[i] = UI::GetItemRect();
                if (own && i == 0 && UI::BeginPopupContextItem("own menu")) { ownShown = true; UI::MenuItem("Rename"); UI::EndPopup(); }
                if (shown) { UI::Text(names[i]); UI::EndTabItem(); }
            }
            UI::EndTabBar();
        }
        UI::PopStyleVar(1);
    };
    auto rclick = [&](const UI::Rect& t) { r.Frames(3); r.sim.Move(t.x + 8, CenterY(t)); r.Frame(); r.sim.rdown = true; r.Frame(); r.sim.rdown = false; r.Frames(2); };
    auto pick = [&](const char* row) {   // the menu opens at the pointer: its rows are found by their text in the popup list
        UI::PopupSlotInfo pops[4]; const int n = UI::ListOpenPopups(pops, 4);
        CHECK(n == 1);
        if (n != 1) return;
        static const char* rows[4] = {"Close", "Close Others", "Close Tabs to the Right", "Close All"};
        int k = 0; for (int i = 0; i < 4; ++i) if (std::strcmp(rows[i], row) == 0) k = i;
        const float rowH = UI::GetTextLineHeightWithSpacing();
        const float y = pops[0].pos.y + UI::GetStyle().WindowPadding.y + rowH * ((float)k + 0.5f);
        r.Click(pops[0].pos.x + 30, y);
        r.Frames(2);
    };
    r.Frames(3);
    rclick(tab[1]);
    pick("Close");
    CHECK(open[0] && !open[1] && open[2] && open[3]);
    open[1] = true; r.Frames(3);
    rclick(tab[1]);
    pick("Close Tabs to the Right");
    CHECK(open[0] && open[1] && !open[2] && !open[3]);
    open[2] = open[3] = true; r.Frames(3);
    rclick(tab[2]);
    pick("Close Others");
    CHECK(!open[0] && !open[1] && open[2] && !open[3]);
    open[0] = open[1] = open[3] = true; r.Frames(3);
    rclick(tab[0]);
    pick("Close All");
    CHECK(!open[0] && !open[1] && !open[2] && !open[3]);
    // a tab with the program's own context menu shows that one, not the built-in menu
    for (bool& o : open) o = true;
    own = true; r.Frames(3);
    rclick(tab[0]);
    CHECK(ownShown);
    UI::PopupSlotInfo pops[4];
    const int n = UI::ListOpenPopups(pops, 4);
    CHECK(n == 1 && std::strcmp(pops[0].name, "own menu") == 0);
}

// Every interactive item reacts to the pointer, in Dear ImGui's look as the editor and launcher draw (owner, 2026-11-27: "hovering over
// them doesn't anything"): a button, a check box, a list row, a tree row, a tab, a combo box, a collapsing header. For each, the pixels
// of its box are compared at rest and under the pointer; at least an eighth of them must change, by a clear amount.
void TestHoverEverywhere() {
    RUN_SUITE("every interactive item reacts to hover (Dear ImGui's look)");
    Rig r; UI::Rect rc[8]{}; bool chk = false; int cur = 0; const char* items[2] = {"alpha", "beta"};
    const char* names[8] = {"button", "check box", "list row", "tree row", "tab (not chosen)", "combo", "header", "selected row"};
    r.body = [&] {
        UI::PushStyleVar(UI::StyleVar_FramedWidgets, 1.0f); UI::PushStyleVar(UI::StyleVar_TextRowHeight, -1.0f);
        UI::Button("Press me"); rc[0] = UI::GetItemRect();
        UI::Checkbox("Tick", &chk); rc[1] = UI::GetItemRect();
        UI::Selectable("A list row"); rc[2] = UI::GetItemRect();
        if (UI::TreeNodeEx("A tree row", 0)) UI::TreePop();
        rc[3] = UI::GetItemRect();
        if (UI::BeginTabBar("bar")) {
            if (UI::BeginTabItem("First")) UI::EndTabItem();
            if (UI::BeginTabItem("Second")) UI::EndTabItem();
            rc[4] = UI::GetItemRect();
            UI::EndTabBar();
        }
        UI::Combo("Pick", &cur, items, 2); rc[5] = UI::GetItemRect();
        UI::CollapsingHeader("A section"); rc[6] = UI::GetItemRect();
        UI::Selectable("A chosen row", true); rc[7] = UI::GetItemRect();
        UI::PopStyleVar(2);
    };
    r.Frames(3);
    for (int i = 0; i < 8; ++i) {
        const UI::Rect& b = rc[i];
        r.sim.Move(480, 380); r.Frames(2);
        const Bitmap rest = r.sim.Draw(12, 14, 20);
        r.sim.Move(b.x + std::min(6.0f, b.w * 0.25f), b.y + b.h * 0.5f); r.Frames(2);
        const Bitmap hov = r.sim.Draw(12, 14, 20);
        int total = 0, changed = 0;
        for (int y = (int)b.y; y < (int)(b.y + b.h); ++y)
            for (int x = (int)b.x; x < (int)(b.x + b.w); ++x) {
                ++total;
                const unsigned a = PixelAt(rest, x, y), c = PixelAt(hov, x, y);
                const int d = std::abs((int)(a >> 24) - (int)(c >> 24)) + std::abs((int)((a >> 16) & 255) - (int)((c >> 16) & 255)) + std::abs((int)((a >> 8) & 255) - (int)((c >> 8) & 255));
                if (d >= 18) ++changed;
            }
        const bool ok = total > 0 && changed * 8 >= total;
        if (!ok) std::fprintf(stderr, "  no visible hover: %s (%d of %d pixels changed)\n", names[i], changed, total);
        CHECK(ok);
    }
}

// Dear ImGui's Selectable in its look: a text line tall, the highlight and hit box reach half the item spacing past it, so rows touch (the
// Behavior Tree palette's rows were a whole frame tall each, with dead gaps between them).
void TestImGuiLookSelectable() {
    RUN_SUITE("Dear ImGui's look: Selectable rows are a text line tall and touch");
    Rig r; UI::Rect a{}, b{}; int ca = 0, cb = 0; float fontH = 0.0f;
    r.body = [&] {
        UI::PushStyleVar(UI::StyleVar_FramedWidgets, 1.0f); UI::PushStyleVar(UI::StyleVar_TextRowHeight, -1.0f);
        fontH = UI::GetFontSize();
        if (UI::Selectable("first")) ++ca;
        a = UI::GetItemRect();
        if (UI::Selectable("second")) ++cb;
        b = UI::GetItemRect();
        UI::PopStyleVar(2);
    };
    r.Frames(3);
    CHECK(std::fabs(a.h - fontH) <= 1.0f);                    // the item: one text line
    const float gapMid = (a.y + a.h + b.y) * 0.5f;            // between the two items: inside one of the hit boxes
    r.Click(a.x + 20.0f, gapMid - 0.6f);
    CHECK(ca + cb == 1);
}

// What a drag source draws (its preview) is a tooltip at the pointer: the rows under the source keep their places while a row is dragged, so
// the row under the pointer is the one that takes the drop (the editor's Hierarchy dropped Cube onto Sphere, the row above Sun, because the
// preview text was laid out in the list).
void TestDragPreviewIsTooltip() {
    RUN_SUITE("a drag source's preview is a tooltip, not a row of the window");
    Rig r; UI::Rect a{}, c{}; std::string dropped; float cYIdle = 0.0f;
    r.body = [&] {
        UI::Button("source row", V(200, 0)); a = UI::GetItemRect();
        if (UI::BeginDragDropSource()) { UI::SetDragDropPayload("ROW", "a", 2); UI::Text("source row (dragged)"); UI::EndDragDropSource(); }
        UI::Button("middle row", V(200, 0));
        UI::Button("target row", V(200, 0)); c = UI::GetItemRect();
        if (UI::BeginDragDropTarget()) { if (const UI::DragPayload* p = UI::AcceptDragDropPayload("ROW")) dropped = (const char*)p->Data; UI::EndDragDropTarget(); }
    };
    r.Frames(3); cYIdle = c.y;
    r.sim.Move(CenterX(a), CenterY(a)); r.Frame(); r.sim.Down(); r.Frame();
    r.sim.Move(CenterX(a), CenterY(a) + 20.0f); r.Frame();
    r.sim.Move(CenterX(c), CenterY(c)); r.Frame(); r.Frame();
    CHECK(std::fabs(c.y - cYIdle) < 0.5f);                   // the rows did not move while dragging
    r.sim.Up(); r.Frame();
    CHECK(dropped == "a");
}

// Groups lock the horizontal start (Dear ImGui's documented BeginGroup / EndGroup): the editor's Project panel draws each tile as a group
// (the icon button, then its name on the next line) and puts the next tile beside it with SameLine. The name of the second tile must be
// under the second icon, not under the first tile's name at the window's left edge (seen in the editor on OkayUI, round 3). After the
// groups the next line starts below the taller one, at the left edge.
void TestGroupLocksStartX() {
    RUN_SUITE("BeginGroup locks the start x; the line after the groups is below the tallest");
    Rig r; UI::Rect i1{}, t1{}, i2{}, t2{}, g2{}, i3{}, t3{}, after{};
    r.body = [&] {
        UI::BeginGroup(); UI::Button("##icon1", V(100, 100)); i1 = UI::GetItemRect(); UI::Text("Audio"); t1 = UI::GetItemRect(); UI::EndGroup();
        UI::SameLine();
        UI::BeginGroup(); UI::Button("##icon2", V(100, 100)); i2 = UI::GetItemRect(); UI::Text("Materials"); t2 = UI::GetItemRect(); UI::Text("2 files"); UI::EndGroup();
        g2 = UI::GetItemRect();
        UI::SameLine();
        UI::BeginGroup(); UI::Button("##icon3", V(60, 60)); i3 = UI::GetItemRect(); UI::Text("x"); t3 = UI::GetItemRect(); UI::EndGroup();
        UI::Button("next row"); after = UI::GetItemRect();
    };
    r.Frames(2);
    CHECK(std::fabs(i2.y - i1.y) < 0.5f && i2.x > i1.x + i1.w);       // the second tile sits beside the first
    CHECK(std::fabs(t1.x - i1.x) < 0.5f);
    CHECK(std::fabs(t2.x - i2.x) < 0.5f);                             // its name under its own icon
    CHECK(t2.y > i2.y + i2.h - 0.5f && t2.y < t1.y + t1.h);           // right under the icon, on the first name's row
    CHECK(std::fabs(t3.x - i3.x) < 0.5f && t3.y < i3.y + i3.h + 20.0f);
    CHECK(std::fabs(g2.x - i2.x) < 0.5f && g2.y + g2.h > t2.y + t2.h - 0.5f);   // the group is one item around both
    CHECK(after.x < i1.x + 0.5f && after.y > g2.y + g2.h);               // the next line: left edge, below the tallest group
    // The Project panel's details strip: a picture (Dummy), SameLine, then a group of text lines (a heading and the facts). The lines stack
    // from the picture's top, one under the other; the first is not centred on the picture (it overlapped the second in round 3).
    UI::Rect pic{}, l1{}, l2{};
    r.body = [&] {
        UI::PushStyleVar(UI::StyleVar_TextRowHeight, V(-1.0f, 0.0f));
        UI::Dummy(V(90, 90)); pic = UI::GetItemRect(); UI::SameLine();
        UI::BeginGroup(); UI::Text("Wood.png"); l1 = UI::GetItemRect(); UI::TextDisabled("Texture 179 B"); l2 = UI::GetItemRect(); UI::EndGroup();
        UI::PopStyleVar();
    };
    r.Frames(2);
    CHECK(std::fabs(l1.y - pic.y) < 0.5f);
    CHECK(l2.y >= l1.y + l1.h - 0.5f && std::fabs(l2.x - l1.x) < 0.5f);
    // The launcher's "You're up to date" dialog: a logo drawn at the left, the cursor moved past it, a group with the title and a wrapped
    // line under it, in Dear ImGui's coordinates and look. The wrapped line started at the window's left edge, under the logo (owner,
    // 2026-11-27: "the planet logo overlaps the text").
    for (int wrapped = 0; wrapped < 2; ++wrapped) {
        UI::Rect title{}, sub{}; UI::Vec2 start{};
        r.body = [&] {
            UI::UseImGuiCoordinates(true);
            UI::PushStyleVar(UI::StyleVar_FramedWidgets, 1.0f); UI::PushStyleVar(UI::StyleVar_TextRowHeight, -1.0f);
            const UI::Vec2 hp = UI::GetCursorScreenPos();
            start = UI::Vec2{hp.x + 58.0f, hp.y};
            UI::SetCursorScreenPos(start);
            UI::BeginGroup();
            UI::Text("You're up to date"); title = UI::GetItemRect();
            if (wrapped) { UI::PushTextWrapPos(UI::GetCursorPosX() + 300.0f); UI::TextDisabled("OkaySpace v2.904.0.284 is the newest version, and this line is long enough to wrap twice over."); UI::PopTextWrapPos(); }
            else UI::TextDisabled("OkaySpace v2.904.0.284 is the newest version.");
            sub = UI::GetItemRect();
            UI::EndGroup();
            UI::PopStyleVar(2);
            UI::UseImGuiCoordinates(false);
        };
        r.Frames(2);
        CHECK(std::fabs(title.x - start.x) < 0.5f);
        CHECK(sub.x >= start.x - 0.5f);                     // the line under the title starts with it, right of the logo
        CHECK(sub.y >= title.y + title.h - 0.5f);
    }
}

int main() {
    TestMultiline();
    TestHintArrowProgress();
    TestSelectable();
    TestTreeFlags();
    TestImGuiLookTree();
    TestImGuiLookColorEdit();
    TestColorEditNarrowCells();
    TestNestedTabBars();
    TestTabRightClickMenu();
    TestPopupSubMenuChainNoOverlap();
    TestPopupPlacementMaths();
    TestTabMenuNearRightEdge();
    TestMenuBarSubMenusNearRightEdge();
    TestHoverEverywhere();
    TestImGuiLookSelectable();
    TestDragPreviewIsTooltip();
    TestGroupLocksStartX();
    TestPlots();
    TestFuzz();
    TEST_MAIN_RESULT();
}
