// The ImGui-style helper calls in OkayUICompat.hpp: viewport, colour conversion, theme colours, content extents, scroll-to-cursor,
// window size constraints and the accepted-and-ignored calls. Headless, through the same frame driver as the other OkayUI tests.
#include "test_framework.hpp"
#include "OkayUITestKit.hpp"
#include "okay/UI/OkayUICompat.hpp"
#include "okay/UI/OkayUIPopupFit.hpp"   // SetPopupRowHeight (UI round 9)

#include <cmath>
#include <cstdio>
#include <limits>
#include <string>

using namespace okayuitest;
namespace UI = OkayUI;

int main() {
    RUN_SUITE("okayui compat");
    {   // viewport: the display size the host gave, centred
        Reset();
        Sim sim(640, 480);
        UI::Viewport vp;
        sim.Frame([&] { vp = UI::GetMainViewport(); });
        CHECK(vp.pos.x == 0 && vp.pos.y == 0 && vp.size.x == 640 && vp.size.y == 480);
        CHECK(vp.GetCenter().x == 320 && vp.GetCenter().y == 240);
    }
    {   // colour conversion round trips and clamps
        const UI::Color32 c = UI::RGBA(10, 128, 255, 64);
        const UI::Vec4 v = UI::ColorConvertU32ToFloat4(c);
        CHECK_NEAR(v.x, 10 / 255.0f, 1e-6); CHECK_NEAR(v.y, 128 / 255.0f, 1e-6); CHECK_NEAR(v.z, 1.0f, 1e-6); CHECK_NEAR(v.w, 64 / 255.0f, 1e-6);
        CHECK(UI::ColorConvertFloat4ToU32(v) == c);
        const float nan = std::numeric_limits<float>::quiet_NaN(), inf = std::numeric_limits<float>::infinity();
        CHECK(UI::ColorConvertFloat4ToU32(UI::Vec4{-1.0f, 2.0f, nan, inf}) == UI::RGBA(0, 255, 0, 255));   // clamped; NaN is 0 and +infinity clamps to 1 (OkayUI.hpp's own conversion)
        for (unsigned r = 0; r < 256; r += 51) for (unsigned g = 0; g < 256; g += 51) for (unsigned b = 0; b < 256; b += 51) {
            float h, s, val, rr, gg, bb;
            UI::ColorConvertRGBtoHSV(r / 255.0f, g / 255.0f, b / 255.0f, &h, &s, &val);
            UI::ColorConvertHSVtoRGB(h, s, val, &rr, &gg, &bb);
            CHECK_NEAR(rr, r / 255.0f, 1e-4); CHECK_NEAR(gg, g / 255.0f, 1e-4); CHECK_NEAR(bb, b / 255.0f, 1e-4);
        }
        float r, g, b;
        UI::ColorConvertHSVtoRGB(1.25f, 1.0f, 1.0f, &r, &g, &b);          // a hue past 1 wraps: 0.25 is yellow-green
        float r2, g2, b2; UI::ColorConvertHSVtoRGB(0.25f, 1.0f, 1.0f, &r2, &g2, &b2);
        CHECK(r == r2 && g == g2 && b == b2);
        UI::ColorConvertHSVtoRGB(nan, nan, nan, &r, &g, &b);
        CHECK(r == 0 && g == 0 && b == 0);
    }
    {   // theme colours as floats
        Reset();
        const UI::Theme& t = UI::Style();
        const UI::Vec4 a = UI::GetStyleColorVec4(UI::Col_Accent), tx = UI::GetStyleColorVec4(UI::Col_Text);
        CHECK_NEAR(a.x, t.accent[0] / 255.0f, 1e-6); CHECK_NEAR(a.z, t.accent[2] / 255.0f, 1e-6);
        CHECK_NEAR(tx.y, t.text[1] / 255.0f, 1e-6);
        { const UI::Vec4 u = UI::GetStyleColorVec4((UI::Col)9999); CHECK(u.x == 0 && u.y == 0 && u.z == 0 && u.w == 0); }   // an unknown id answers (0, 0, 0, 0)
    }
    {   // ids
        CHECK(UI::GetID("a") != UI::GetID("b") && UI::GetID("a") == UI::GetID("a"));
        CHECK(UI::GetID(nullptr) != 0 && UI::GetID("") != 0);
    }
    {   // content extents, scroll
        Reset();
        Sim sim(300, 300);
        UI::Vec2 mx0, mx1;
        sim.Frame([&] {
            UI::BareNextWindow();
            if (UI::Begin("w", 10, 10, 280, 280)) {
                mx0 = UI::GetContentRegionMax();
                UI::Dummy(1, 100);
                mx1 = UI::GetWindowContentRegionMax();
            }
            UI::End();
        });
        CHECK(mx0.x > 200 && mx0.y > 200);
        CHECK(mx1.x == mx0.x);                     // the right edge does not move
        CHECK(mx1.y >= 0);                         // and the bottom stays inside the window (relative to its content)
    }
    {   // SetScrollHereY: a log that follows its newest line (ratio 1) lands at the end; ratio 0 puts the cursor row at the top
        Reset();
        Sim sim(300, 300);
        float scrollEnd = -1, scrollMax = -1, scrollTop = -1, viewH = 0;
        int mode = 1;
        auto ui = [&] {
            UI::BareNextWindow();
            if (UI::Begin("w", 10, 10, 280, 280)) {
                UI::BeginChild("c", 0, 120, true);
                for (int i = 0; i < 40; ++i) {
                    UI::Text("line");
                    if (i == 39 && mode == 1) UI::SetScrollHereY(1.0f);
                    if (i == 20 && mode == 0) UI::SetScrollHereY(0.0f);
                }
                scrollMax = UI::GetScrollMaxY(); viewH = UI::GetChildViewHeight();
                UI::EndChild();
                if (mode == 1) scrollEnd = UI::GetScrollY();
            }
            UI::End();
        };
        sim.Frames(4, ui);
        UI::BeginFrame(UI::Input{});   // (a fresh frame so GetScrollY reads outside any child: 0)
        UI::EndFrameData();
        CHECK(scrollMax > 300);
        // read the child's scroll from inside it on the next frames
        float inside = -1;
        auto ui2 = [&] {
            UI::BareNextWindow();
            if (UI::Begin("w", 10, 10, 280, 280)) {
                UI::BeginChild("c", 0, 120, true);
                for (int i = 0; i < 40; ++i) UI::Text("line");
                inside = UI::GetScrollY();
                UI::EndChild();
            }
            UI::End();
        };
        sim.Frames(2, ui2);
        CHECK(inside >= scrollMax - 2.0f);                 // ratio 1 on the last line = scrolled to the end
        Reset();
        Sim sim2(300, 300);
        mode = 0;
        sim2.Frames(4, ui);
        float mid = -1;
        auto ui3 = [&] {
            UI::BareNextWindow();
            if (UI::Begin("w", 10, 10, 280, 280)) {
                UI::BeginChild("c", 0, 120, true);
                for (int i = 0; i < 40; ++i) UI::Text("line");
                mid = UI::GetScrollY();
                UI::EndChild();
            }
            UI::End();
        };
        sim2.Frames(2, ui3);
                CHECK_NEAR(mid, 21.0f * (scrollMax + viewH) / 40.0f, 1.5f);   // the cursor after row 20 sits at the top: 21 rows scrolled
        // outside a scrolling child: nothing happens, nothing crashes
        UI::SetScrollHereY(0.5f);
        CHECK(UI::GetScrollX() == 0.0f);
        UI::SetScrollX(50.0f);
        CHECK(UI::GetScrollX() == 0.0f);
    }
    {   // size constraints make the next window resizable; the ignored calls are harmless between frames
        Reset();
        Sim sim(400, 300);
        UI::Vec2 sz;
        auto ui = [&] {
            UI::SetNextWindowSizeConstraints(UI::Vec2{150, 100}, UI::Vec2{1e9f, 1e9f});
            if (UI::Begin("Resizable", 20, 20, 200, 150)) {
                UI::SetItemDefaultFocus(); UI::SetNextItemAllowOverlap(); UI::TableSetupScrollFreeze(1, 1);
                UI::Text("x");
                sz = UI::GetWindowSize();
            }
            UI::End();
        };
        sim.Frames(3, ui);
        CHECK(sz.x == 200 && sz.y == 150);
        // drag the bottom-right grip far left and up: the window shrinks but not below the minimum
        sim.Move(20 + 200 - 4, 20 + 150 - 4); sim.Frame(ui); sim.Down(); sim.Frame(ui);
        sim.Move(30, 30); sim.Frames(3, ui); sim.Up(); sim.Frames(2, ui);
        CHECK(sz.x >= 150 && sz.y >= 100 && sz.x < 200);
        // hostile numbers
        const float nan = std::numeric_limits<float>::quiet_NaN();
        sim.Frame([&] { UI::SetNextWindowSizeConstraints(UI::Vec2{nan, nan}, UI::Vec2{nan, nan}); UI::Begin("n", 0, 0, 100, 100); UI::End(); });
    }
    {   // SetKeepWindowsOnDisplay (UI round 8, audit item 27): off by default; on, a window that opens too big or off the display is held
        // inside it once; a window already on the display is not moved; turning it off again leaves new windows as asked
        Reset();
        Sim sim(640, 480);
        CHECK(UI::KeepWindowsOnDisplay() < 0.0f);
        UI::Vec2 pos, size;
        auto win = [&](const char* t, UI::Vec2 p, UI::Vec2 sz, UI::Cond c) {
            return [&, t, p, sz, c] {
                UI::SetNextWindowPos(p, c); UI::SetNextWindowSize(sz, c);
                if (UI::Begin(t, nullptr, 0)) { UI::Text("x"); pos = UI::GetWindowPos(); size = UI::GetWindowSize(); }
                UI::End();
            };
        };
        sim.Frames(2, win("Off", UI::Vec2{100, 100}, UI::Vec2{800, 600}, UI::Cond_FirstUseEver));
        CHECK(pos.x == 100 && pos.y == 100 && size.x == 800 && size.y == 600);   // off: as asked, past the display
        UI::SetKeepWindowsOnDisplay(10.0f);
        CHECK(UI::KeepWindowsOnDisplay() == 10.0f);
        sim.Frames(2, win("Big", UI::Vec2{100, 100}, UI::Vec2{800, 600}, UI::Cond_FirstUseEver));
        CHECK(pos.x == 10 && pos.y == 10 && size.x == 620 && size.y == 460);       // as big as the display less 10 px each side
        sim.Frames(2, win("Edge", UI::Vec2{500, 400}, UI::Vec2{300, 200}, UI::Cond_FirstUseEver));
        CHECK(pos.x == 640 - 10 - 300 && pos.y == 480 - 10 - 200 && size.x == 300 && size.y == 200);   // moved in, its size kept
        sim.Frames(2, win("Fits", UI::Vec2{50, 60}, UI::Vec2{200, 150}, UI::Cond_FirstUseEver));
        CHECK(pos.x == 50 && pos.y == 60 && size.x == 200 && size.y == 150);       // on the display: untouched
        sim.Frames(2, win("Always", UI::Vec2{24, 48}, UI::Vec2{640, 470}, UI::Cond_Always));
        CHECK(pos.x == 10 && pos.y == 10 && size.x == 620 && size.y == 460);       // placed every frame: held inside every frame
        sim.Frames(2, win("Full", UI::Vec2{0, 0}, UI::Vec2{640, 480}, UI::Cond_Always));
        CHECK(pos.x == 0 && pos.y == 0 && size.x == 640 && size.y == 480);         // filling the display (a dock host): no margin forced on it
        UI::SetKeepWindowsOnDisplay(std::numeric_limits<float>::quiet_NaN());     // a bad margin turns it off
        CHECK(UI::KeepWindowsOnDisplay() < 0.0f);
        sim.Frames(2, win("Off2", UI::Vec2{100, 100}, UI::Vec2{800, 600}, UI::Cond_FirstUseEver));
        CHECK(pos.x == 100 && size.x == 800);
    }
    {   // SetPopupPadding: a plain popup's padding (UI round 11, audit item 41; okay/UI/OkayUIPopupFit.hpp)
        Reset();
        UI::SetPopupPadding(0.0f);
        CHECK(UI::GetPopupPadding() == 6.0f);                      // off: the old 6 px
        Sim sim(640, 480);
        UI::Rect first{};
        bool openIt = true, pushPad = false;
        auto ui = [&] {
            UI::PushStyleVar(UI::StyleVar_FramedWidgets, 1.0f);   // Dear ImGui's look, as the editor draws
            UI::BareNextWindow();
            if (UI::Begin("host", 0, 0, 640, 480)) {
                if (openIt) { UI::OpenPopup("pad"); openIt = false; }
                if (pushPad) UI::PushStyleVar(UI::StyleVar_PopupPadding, UI::Vec2{2.0f, 2.0f});
                if (UI::BeginPopup("pad")) {
                    UI::MenuItem("First");
                    first = UI::GetItemRect();
                    UI::MenuItem("Second");
                    UI::EndPopup();
                }
                if (pushPad) UI::PopStyleVar();
            }
            UI::End();
            UI::PopStyleVar();
        };
        sim.Move(100, 60);
        sim.Frames(3, ui);
        const float x6 = first.x, y6 = first.y;
        CHECK(first.w > 0.0f);
        UI::SetPopupPadding(12.0f);                                // the editor at 200%
        CHECK(UI::GetPopupPadding() == 12.0f);
        sim.Frames(2, ui);
        CHECK(std::fabs(first.x - x6 - 6.0f) < 0.01f);             // the rows sit 6 px further in from the left
        CHECK(std::fabs(first.y - y6 - 6.0f) < 0.01f);             // and from the top
        pushPad = true;                                            // a pushed StyleVar_PopupPadding still wins
        sim.Frames(2, ui);
        CHECK(std::fabs(first.x - (x6 - 4.0f)) < 0.01f);
        pushPad = false;
        UI::SetPopupPadding(500.0f);                               // at most 40
        CHECK(UI::GetPopupPadding() == 40.0f);
        UI::SetPopupPadding(std::numeric_limits<float>::quiet_NaN());   // a bad padding turns it off
        CHECK(UI::GetPopupPadding() == 6.0f);
        sim.Frames(2, ui);
        CHECK(std::fabs(first.x - x6) < 0.01f && std::fabs(first.y - y6) < 0.01f);   // back where it was
        UI::SetPopupPadding(-1.0f);
        CHECK(UI::GetPopupPadding() == 6.0f);
        sim.Press(Key_Escape); sim.Frame(ui);
    }
    {   // SetPopupRowHeight and a plain popup taller than the display (UI round 9, audit item 29; okay/UI/OkayUIPopupFit.hpp)
        Reset();
        UI::SetPopupRowHeight(0.0f);
        Sim sim(640, 480);
        CHECK(UI::GetPopupRowHeight() == 0.0f);
        std::vector<UI::Rect> rows;
        int nRows = 8, picked = -1;
        bool openIt = true;
        auto ui = [&] {
            UI::PushStyleVar(UI::StyleVar_FramedWidgets, 1.0f);   // Dear ImGui's look, as the editor draws
            UI::BareNextWindow();
            if (UI::Begin("host", 0, 0, 640, 480)) {
                if (openIt) { UI::OpenPopup("ctx"); openIt = false; }
                if (UI::BeginPopup("ctx")) {
                    rows.clear();
                    for (int i = 0; i < nRows; ++i) {
                        char b[16]; std::snprintf(b, sizeof b, "Item %d", i);
                        if (UI::MenuItem(b)) picked = i;
                        rows.push_back(UI::GetItemRect());
                    }
                    UI::EndPopup();
                }
            }
            UI::End();
            UI::PopStyleVar();
        };
        sim.Move(100, 60);
        sim.Frames(3, ui);
        CHECK((int)rows.size() == 8);
        const float oldH = rows[1].y - rows[0].y;                 // off: a text line and the item spacing, rows touching
        CHECK(oldH > 0.0f && std::fabs(rows[0].h - oldH) < 0.01f);
        const float oldTop = rows[0].y;
        UI::SetPopupRowHeight(40.0f);
        CHECK(UI::GetPopupRowHeight() == 40.0f);
        sim.Frames(2, ui);
        CHECK(std::fabs(rows[1].y - rows[0].y - 40.0f) < 0.01f);   // on: each row is 40 px, its highlight filling it
        CHECK(std::fabs(rows[0].h - 40.0f) < 0.01f);
        CHECK(std::fabs(rows[0].y - oldTop) < 0.01f);              // the first row starts where it did
        sim.Click(120, rows[2].y + 3.0f, ui);                      // a click in a row's added room picks that row
        CHECK(picked == 2);
        // 30 rows of 40 px do not fit a 480 px display: the box is the display less 8 px above and below, and its rows scroll
        nRows = 30; picked = -1; openIt = true;
        sim.Move(100, 300);
        sim.Frames(3, ui);
        CHECK(rows[0].y >= 8.0f && rows[0].y < 8.0f + (oldTop - 60.0f) + 0.5f);   // the box starts 8 px down (the first row as far under it as before)
        const float firstTop = rows[0].y;
        sim.Move(150, 200); sim.wheel = -3.0f;                     // the wheel over the box scrolls it
        sim.Frames(2, ui);
        CHECK(rows[0].y < firstTop - 1.0f);
        for (int k = 0; k < 40; ++k) { sim.wheel = -3.0f; sim.Frame(ui); }   // to the end: the last row is inside the box
        sim.Frames(2, ui);
        CHECK(rows.back().y + rows.back().h <= 480.0f - 8.0f + 0.5f);
        CHECK(rows.back().y + rows.back().h >= 480.0f - 8.0f - 20.0f);
        sim.Click(150, CenterY(rows[29]), ui);                     // and it can be picked
        CHECK(picked == 29);
        {   // a sub-menu opened from a row of the scrolled popup draws its own box (the popup's clip must not cut it away)
            UI::Rect subRow{}, subItem{};
            bool subOpen = false;
            auto sub = [&] {
                UI::PushStyleVar(UI::StyleVar_FramedWidgets, 1.0f);
                UI::BareNextWindow();
                if (UI::Begin("host", 0, 0, 640, 480)) {
                    if (openIt) { UI::OpenPopup("ctx2"); openIt = false; }
                    if (UI::BeginPopup("ctx2")) {
                        for (int i = 0; i < 30; ++i) {
                            char b[16]; std::snprintf(b, sizeof b, "Row %d", i);
                            if (i == 3) {
                                subOpen = UI::BeginMenu("More");
                                subRow = UI::GetItemRect();
                                if (subOpen) { UI::MenuItem("Inner one"); subItem = UI::GetItemRect(); UI::MenuItem("Inner two"); UI::EndMenu(); }
                            } else UI::MenuItem(b);
                        }
                        UI::EndPopup();
                    }
                }
                UI::End();
                UI::PopStyleVar();
            };
            openIt = true;
            sim.Move(60, 300);
            sim.Frames(3, sub);
            sim.Move(CenterX(subRow), CenterY(subRow));
            sim.Frames(4, sub);
            CHECK(subOpen);
            CHECK(subItem.x >= subRow.x + subRow.w - 1.0f);                  // the list is beside the popup
            const Bitmap& bm = sim.Draw();
            const unsigned px = PixelAt(bm, (int)(subItem.x + subItem.w - 6.0f), (int)(subItem.y + subItem.h * 0.5f));
            CHECK((px >> 8) != 0u);                                          // its box is drawn there (the clear colour is black)
            sim.Press(Key_Escape); sim.Frame(sub); sim.Press(Key_Escape); sim.Frame(sub);
        }
        UI::SetPopupRowHeight(std::numeric_limits<float>::quiet_NaN());     // a bad height turns it off
        CHECK(UI::GetPopupRowHeight() == 0.0f);
        UI::SetPopupRowHeight(-3.0f);
        CHECK(UI::GetPopupRowHeight() == 0.0f);
        // off again: 15 text-line rows fit the display, so nothing scrolls and the box stays where it was opened
        nRows = 15; openIt = true;
        sim.Move(100, 40);
        sim.Frames(3, ui);
        CHECK(std::fabs(rows[1].y - rows[0].y - oldH) < 0.01f);
        CHECK(std::fabs((rows[0].y - 40.0f) - (oldTop - 60.0f)) < 0.01f);   // the box opened where the pointer was
    }
    {   // text field callbacks: Up / Down call the history callback, Tab the completion one, only while the field has the keyboard
        Reset();
        Sim sim(640, 480);
        static char buf[64] = "ab";
        static int calls = 0, lastFlag = 0, lastKey = 0;
        calls = lastFlag = lastKey = 0;
        auto cb = [](UI::InputTextCallbackData* d) -> int {
            ++calls; lastFlag = d->EventFlag; lastKey = d->EventKey;
            d->DeleteChars(0, d->BufTextLen);
            d->InsertChars(0, d->EventFlag == UI::InputText_CallbackHistory ? (d->EventKey == UI::KeyId_Up ? "prev" : "next") : "done");
            return 0;
        };
        const unsigned fl = UI::InputText_EnterReturnsTrue | UI::InputText_CallbackHistory | UI::InputText_CallbackCompletion;
        bool focus = false;
        auto ui = [&] {
            UI::BareNextWindow();
            if (UI::Begin("w", 10, 10, 300, 200)) {
                if (focus) { UI::SetKeyboardFocusHere(); focus = false; }
                UI::InputText("##cmd", buf, (int)sizeof buf, fl, cb);
            }
            UI::End();
        };
        sim.edge[Key_Up] = true;
        sim.Frame(ui);
        CHECK(calls == 0);                      // not focused: no callback
        CHECK(std::string(buf) == "ab");
        focus = true; sim.Frame(ui);            // give it the keyboard
        sim.edge[Key_Up] = true; sim.Frame(ui);
        CHECK(calls == 1 && lastFlag == UI::InputText_CallbackHistory && lastKey == UI::KeyId_Up);
        CHECK(std::string(buf) == "prev");
        sim.edge[Key_Down] = true; sim.Frame(ui);
        CHECK(calls == 2 && lastKey == UI::KeyId_Down && std::string(buf) == "next");
        sim.Hold(UI::KeyId_Tab, true); sim.Frame(ui);
        CHECK(calls == 3 && lastFlag == UI::InputText_CallbackCompletion && lastKey == UI::KeyId_Tab && std::string(buf) == "done");
        sim.Frame(ui);                          // Tab still held: one call per press
        CHECK(calls == 3);
        sim.Hold(UI::KeyId_Tab, false); sim.Frame(ui);
        sim.text = "!"; sim.Frame(ui);          // the caret went to the end of the new text
        CHECK(std::string(buf) == "done!");
        sim.edge[Key_Up] = true;                // a field without the flags never calls it
        char other[16] = "x";
        sim.Frame([&] { UI::BareNextWindow(); if (UI::Begin("w", 10, 10, 300, 200)) UI::InputText("##cmd", other, (int)sizeof other, 0u, cb); UI::End(); });
        CHECK(calls == 3);
    }
    TEST_MAIN_RESULT();
}
