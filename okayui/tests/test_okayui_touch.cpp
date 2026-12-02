// OkayUI on a phone: touch (tap, drag-to-scroll with momentum, long press, pinch, touch targets), the safe area, the on-screen
// keyboard (show / hide callback, the focused field scrolled above the keyboard), the display scale (text baked at the real pixel
// size), and the host's InputCollector turning the platform's finger events into Input::touches. Headless: fingers are plain
// OkayUI::TouchPoint values fed through okayuitest::Sim. Written from what a native phone list does (iOS and Android's documented
// touch behaviour: a tap fires on the lift, a drag past a small distance scrolls and cancels the press, a flick keeps gliding).
//
// OKAY_SHOT_DIR=<folder> also draws a 390 x 844 point phone screen at 3x (a notch, a scrolled list, a text field above the keyboard
// area) for a person to look at. Never committed (CLAUDE.md rule 4b).
#include "test_framework.hpp"
#include "OkayUITestKit.hpp"
#include "OkayUIHost.hpp"
#include "okay/UI/OkayUIRenderBackends.hpp"
#include "okay/UI/OkayUICompat.hpp"
#include "okay/Graphics/TtfFont.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>

namespace UI = OkayUI;
using okayuitest::Sim;

namespace {

constexpr float kW = 390.0f, kH = 844.0f;   // an iPhone-sized screen in points

// A full-screen root window holding a scrolling list of 30 buttons (and, when `field` >= 0, a text field as that row).
struct ListApp {
    int clicks[30] = {};
    UI::Rect rows[30];
    float scroll = 0.0f, maxScroll = 0.0f;
    float listH = 400.0f;
    int field = -1;
    char buf[64] = "";
    UI::Rect fieldRect;
    bool ctxOpen = false;
    void operator()() {
        UI::BareNextWindow();
        if (UI::Begin("root", 0, 0, kW, kH)) {
            UI::BeginChild("list", 0, listH);
            for (int i = 0; i < 30; ++i) {
                char label[32]; std::snprintf(label, sizeof label, "Row number %d", i);
                if (i == field) { UI::InputText("##field", buf, sizeof buf); fieldRect = UI::GetItemRect(); rows[i] = fieldRect; continue; }
                if (UI::Button(label)) ++clicks[i];
                rows[i] = UI::GetItemRect();
                if (i == 2 && UI::BeginPopupContextItem("ctx")) { ctxOpen = true; UI::Text("Menu"); UI::EndPopup(); }
            }
            scroll = UI::GetScrollY(); maxScroll = UI::GetScrollMaxY();
            UI::EndChild();
        }
        UI::End();
    }
    int Total() const { int n = 0; for (int c : clicks) n += c; return n; }
};

void Fresh() { okayuitest::Reset(); UI::SetTouchSettings(UI::TouchSettings()); }

// Drag finger 1 from (x, y) up by `step` points a frame for `n` frames (without lifting).
void DragUp(Sim& sim, ListApp& app, float x, float y, float step, int n) {
    sim.FingerDown(1, x, y); sim.Frame(std::ref(app));
    for (int i = 1; i <= n; ++i) { sim.FingerMove(1, x, y - step * (float)i); sim.Frame(std::ref(app)); }
}

std::string g_kbLog;
void KbCallback(bool show, const UI::ImeRect& r, void* user) {
    g_kbLog += show ? "show;" : "hide;";
    if (user) *(float*)user = r.valid ? r.caret.y : -1.0f;
}

} // namespace

int main() {
    RUN_SUITE("okayui touch, safe area, keyboard, density");

    // ---- a tap clicks a button; the mouse still clicks as before -------------------------------------------------------------
    {
        Fresh(); Sim sim(kW, kH); ListApp app;
        sim.Frames(2, std::ref(app));   // (the second frame knows how far the list scrolls)
        const UI::Rect b = app.rows[1];
        sim.FingerDown(1, okayuitest::CenterX(b), okayuitest::CenterY(b)); sim.Frame(std::ref(app));
        CHECK(app.Total() == 0);                       // fires on the lift, not the press
        CHECK(UI::TouchActive());
        sim.FingerUp(1); sim.Frame(std::ref(app));
        CHECK(app.clicks[1] == 1 && app.Total() == 1);
        sim.Frame(std::ref(app));
        CHECK(app.Total() == 1);                       // one tap, one click
        CHECK(!UI::IsTouchScrolling());

        // the mouse takes over again when it moves, and clicks exactly as before
        const UI::Rect c = app.rows[4];
        sim.Click(okayuitest::CenterX(c), okayuitest::CenterY(c), std::ref(app));
        CHECK(app.clicks[4] == 1);
        CHECK(!UI::TouchActive());
    }

    // ---- a drag on the list scrolls it with the finger, and the button under the finger does not click ----------------------------
    {
        Fresh(); Sim sim(kW, kH); ListApp app;
        sim.Frames(2, std::ref(app));   // (the second frame knows how far the list scrolls)
        CHECK(app.maxScroll > 100.0f);
        const UI::Rect b = app.rows[3];
        DragUp(sim, app, okayuitest::CenterX(b), okayuitest::CenterY(b), 15.0f, 12);
        CHECK(UI::IsTouchScrolling());
        CHECK(std::fabs(app.scroll - 180.0f) < 1.0f);   // the content stays under the finger (the slop is caught up)
        sim.FingerUp(1); sim.Frame(std::ref(app));
        CHECK(app.Total() == 0);                         // the press was cancelled: no click on the lift
        const float atLift = app.scroll;

        // momentum: it keeps gliding after the lift, slows down, and stops within two seconds
        sim.Frames(5, std::ref(app));
        CHECK(app.scroll > atLift + 20.0f);
        int frames = 0;
        float last = app.scroll;
        while (UI::IsTouchScrolling() && frames < 600) { sim.Frame(std::ref(app)); ++frames; }
        CHECK(frames < 120);
        CHECK(app.scroll >= last && app.scroll <= app.maxScroll + 0.01f);
        last = app.scroll;
        sim.Frames(10, std::ref(app));
        CHECK(app.scroll == last);                        // stopped for good
        CHECK(app.Total() == 0);
    }

    // ---- a big flick stops at the end of the list (clamped), and a finger landing on a gliding list stops it without a click -----
    {
        Fresh(); Sim sim(kW, kH); ListApp app;
        sim.Frames(2, std::ref(app));   // (the second frame knows how far the list scrolls)
        DragUp(sim, app, 100.0f, 390.0f, 30.0f, 12);
        sim.FingerUp(1); sim.Frame(std::ref(app));
        sim.Frames(200, std::ref(app));
        CHECK(std::fabs(app.scroll - app.maxScroll) < 0.5f);
        CHECK(!UI::IsTouchScrolling());

        // flick back down, then catch it mid-glide on a button
        sim.FingerDown(1, 100.0f, 50.0f); sim.Frame(std::ref(app));
        for (int i = 1; i <= 5; ++i) { sim.FingerMove(1, 100.0f, 50.0f + 25.0f * (float)i); sim.Frame(std::ref(app)); }
        sim.FingerUp(1); sim.Frame(std::ref(app));
        sim.Frames(3, std::ref(app));
        CHECK(UI::IsTouchScrolling());
        int hitRow = -1;
        for (int i = 0; i < 30; ++i) if (app.rows[i].y > 120.0f && app.rows[i].y < 300.0f) { hitRow = i; break; }
        CHECK(hitRow >= 0);
        if (hitRow >= 0) {
            const UI::Rect b = app.rows[hitRow];
            sim.FingerDown(2, okayuitest::CenterX(b), okayuitest::CenterY(b)); sim.Frame(std::ref(app));
            CHECK(!UI::IsTouchScrolling());
            const float caught = app.scroll;
            sim.FingerUp(2); sim.Frame(std::ref(app));
            sim.Frames(5, std::ref(app));
            CHECK(app.scroll == caught);
            CHECK(app.Total() == 0);                       // catching a glide is not a tap
        }
    }

    // ---- pull to refresh: a finger dragging the list down at its top pulls (the list stays put), the lift reports the pull once;
    //      a normal scroll is no pull, and going back up takes the pull back before the list scrolls ------------------------------
    {
        Fresh(); Sim sim(kW, kH); ListApp app;
        sim.Frames(2, std::ref(app));
        CHECK(app.scroll == 0.0f && app.maxScroll > 100.0f);
        CHECK(UI::GetTouchPull().distance == 0.0f && !UI::GetTouchPull().held && !UI::GetTouchPull().released);
        sim.FingerDown(1, 100.0f, 120.0f); sim.Frame(std::ref(app));
        for (int i = 1; i <= 8; ++i) { sim.FingerMove(1, 100.0f, 120.0f + 12.0f * (float)i); sim.Frame(std::ref(app)); }
        UI::TouchPull p = UI::GetTouchPull();
        CHECK(p.held && !p.released);
        CHECK(std::fabs(p.distance - 96.0f) < 0.5f);   // the whole drag (the slop is caught up), as far as the finger went
        CHECK(app.scroll == 0.0f);                      // the list stays at its top
        // back up a little: the pull shrinks first, the list does not scroll
        sim.FingerMove(1, 100.0f, 196.0f); sim.Frame(std::ref(app));
        CHECK(std::fabs(UI::GetTouchPull().distance - 76.0f) < 0.5f && app.scroll == 0.0f);
        sim.FingerUp(1); sim.Frame(std::ref(app));
        p = UI::GetTouchPull();
        CHECK(p.released && !p.held && std::fabs(p.distance - 76.0f) < 0.5f);
        CHECK(app.Total() == 0);                         // a pull is never a tap
        sim.Frame(std::ref(app));
        p = UI::GetTouchPull();
        CHECK(!p.released && !p.held && p.distance == 0.0f);   // reported on one frame only
        sim.Frames(10, std::ref(app));
        CHECK(app.scroll == 0.0f && !UI::IsTouchScrolling());   // no glide after a pull

        // up past where it started: the pull is taken back, then the list scrolls
        sim.FingerDown(1, 100.0f, 300.0f); sim.Frame(std::ref(app));
        sim.FingerMove(1, 100.0f, 340.0f); sim.Frame(std::ref(app));
        CHECK(std::fabs(UI::GetTouchPull().distance - 40.0f) < 0.5f);
        sim.FingerMove(1, 100.0f, 240.0f); sim.Frame(std::ref(app));
        CHECK(UI::GetTouchPull().distance == 0.0f && !UI::GetTouchPull().held);
        CHECK(std::fabs(app.scroll - 60.0f) < 0.5f);
        sim.FingerUp(1); sim.Frame(std::ref(app));
        CHECK(!UI::GetTouchPull().released);           // the pull was taken back: nothing to report

        // a normal scroll down the list (finger up) is no pull, and neither is a drag down while the list is not at its top
        Fresh(); Sim s2(kW, kH); ListApp a2;
        s2.Frames(2, std::ref(a2));
        DragUp(s2, a2, 100.0f, 390.0f, 10.0f, 10);
        CHECK(a2.scroll > 50.0f && UI::GetTouchPull().distance == 0.0f);
        s2.FingerUp(1); s2.Frame(std::ref(a2));
        CHECK(!UI::GetTouchPull().released);
        s2.Frames(200, std::ref(a2));
        const float at = a2.scroll;
        CHECK(at > 20.0f);
        s2.FingerDown(1, 100.0f, 100.0f); s2.Frame(std::ref(a2));
        s2.FingerMove(1, 100.0f, 115.0f); s2.Frame(std::ref(a2));
        CHECK(UI::GetTouchPull().distance == 0.0f && a2.scroll < at);   // it scrolls back towards the top instead
        s2.FingerUp(1); s2.Frame(std::ref(a2));

        // a cancelled touch (the system took it) reports no release
        Fresh(); Sim s3(kW, kH); ListApp a3;
        s3.Frames(2, std::ref(a3));
        s3.FingerDown(1, 100.0f, 120.0f); s3.Frame(std::ref(a3));
        s3.FingerMove(1, 100.0f, 220.0f); s3.Frame(std::ref(a3));
        CHECK(UI::GetTouchPull().held);
        s3.FingerCancel(1); s3.Frame(std::ref(a3));
        CHECK(!UI::GetTouchPull().released && UI::GetTouchPull().distance == 0.0f);
    }

    // ---- long press: fires once, opens the context menu (a right click there), and the lift does not click --------------------
    {
        Fresh(); Sim sim(kW, kH); ListApp app;
        sim.Frames(2, std::ref(app));   // (the second frame knows how far the list scrolls)
        const UI::Rect b = app.rows[2];
        sim.FingerDown(1, okayuitest::CenterX(b), okayuitest::CenterY(b));
        int fired = 0; float lx = 0, ly = 0;
        for (int i = 0; i < 45; ++i) { sim.Frame(std::ref(app)); float x, y; if (UI::IsLongPressed(&x, &y)) { ++fired; lx = x; ly = y; } }
        CHECK(fired == 1);
        CHECK(std::fabs(lx - okayuitest::CenterX(b)) < 0.5f && std::fabs(ly - okayuitest::CenterY(b)) < 0.5f);
        CHECK(app.ctxOpen);
        sim.FingerUp(1); sim.Frame(std::ref(app));
        CHECK(app.Total() == 0);

        // a short press is no long press
        Fresh(); Sim s2(kW, kH); ListApp a2;
        s2.Frames(2, std::ref(a2));
        s2.FingerDown(1, okayuitest::CenterX(a2.rows[1]), okayuitest::CenterY(a2.rows[1]));
        bool any = false;
        for (int i = 0; i < 10; ++i) { s2.Frame(std::ref(a2)); any |= UI::IsLongPressed(); }
        s2.FingerUp(1); s2.Frame(std::ref(a2));
        CHECK(!any && a2.clicks[1] == 1);
    }

    // ---- two fingers pinch; nothing clicks --------------------------------------------------------------------------------------
    {
        Fresh(); Sim sim(kW, kH); ListApp app;
        sim.Frames(2, std::ref(app));   // (the second frame knows how far the list scrolls)
        sim.FingerDown(1, 100.0f, 200.0f); sim.Frame(std::ref(app));
        sim.FingerDown(2, 200.0f, 200.0f); sim.Frame(std::ref(app));
        CHECK(UI::GetPinch().active);
        sim.FingerMove(2, 300.0f, 200.0f); sim.Frame(std::ref(app));
        const UI::Pinch p = UI::GetPinch();
        CHECK(p.active && std::fabs(p.scale - 2.0f) < 0.01f && std::fabs(p.delta - 2.0f) < 0.01f);
        CHECK(std::fabs(p.centerX - 200.0f) < 0.01f && std::fabs(p.centerY - 200.0f) < 0.01f);
        sim.FingerMove(1, 0.0f, 200.0f); sim.Frame(std::ref(app));
        CHECK(std::fabs(UI::GetPinch().scale - 3.0f) < 0.01f && std::fabs(UI::GetPinch().delta - 1.5f) < 0.01f);
        sim.FingerUp(1); sim.FingerUp(2); sim.Frame(std::ref(app));
        sim.Frame(std::ref(app));
        CHECK(!UI::GetPinch().active);
        CHECK(app.Total() == 0);
    }

    // ---- touch target size: a thin button takes a finger near it, the mouse gets no extra reach --------------------------------------
    {
        Fresh();
        UI::TouchSettings ts; ts.minTargetSize = 44.0f; UI::SetTouchSettings(ts);
        Sim sim(kW, kH); int clicks = 0;
        auto ui = [&] { if (UI::Button(77, 50.0f, 300.0f, 100.0f, 20.0f, "Thin")) ++clicks; };
        sim.Frame(ui);
        sim.FingerDown(1, 100.0f, 329.0f); sim.Frame(ui); sim.FingerUp(1); sim.Frame(ui);   // 9 points below its edge (the reach is 12)
        CHECK(clicks == 1);
        sim.FingerDown(1, 100.0f, 336.0f); sim.Frame(ui); sim.FingerUp(1); sim.Frame(ui);   // 16 below: too far
        CHECK(clicks == 1);
        sim.Click(100.0f, 329.0f, ui);
        CHECK(clicks == 1);                                     // the mouse: only the drawn button
        sim.Click(100.0f, 310.0f, ui);
        CHECK(clicks == 2);
    }

    // ---- the safe area keeps a full-screen window's content out of the notch and the home bar ---------------------------------------
    {
        Fresh(); Sim sim(kW, kH);
        UI::Rect first, avail;
        auto ui = [&] {
            UI::BareNextWindow();
            if (UI::Begin("root", 0, 0, kW, kH)) {
                UI::Button("First"); first = UI::GetItemRect();
                const UI::Vec2 a = UI::GetContentRegionAvail(); avail = UI::Rect{0, 0, a.x, a.y};
            }
            UI::End();
        };
        sim.Frame(ui);
        CHECK(first.y < 1.0f && first.x < 1.0f);
        const float bottom0 = first.y + first.h + avail.h;
        UI::SetSafeArea(10.0f, 47.0f, 12.0f, 34.0f);
        sim.Frame(ui);
        CHECK(first.y >= 47.0f && first.x >= 10.0f);
        CHECK(first.y + first.h + avail.h <= kH - 34.0f + 0.5f && bottom0 > kH - 34.0f);
        const UI::Rect safe = UI::GetSafeRect();
        CHECK(safe.x == 10.0f && safe.y == 47.0f && safe.w == kW - 22.0f && safe.h == kH - 81.0f);
        const UI::Viewport vp = UI::GetMainViewport();
        CHECK(vp.WorkPos.y == 47.0f && vp.WorkSize.y == kH - 81.0f && vp.GetWorkPos().x == 10.0f);
        CHECK(vp.Size.y == kH);                                // the viewport itself is still the whole display
        UI::SetSafeArea(0, 0, 0, 0);
        sim.Frame(ui);
        CHECK(first.y < 1.0f);
    }

    // ---- the on-screen keyboard: show and hide callbacks, and the focused field scrolled above the keyboard ------------------------
    {
        Fresh(); Sim sim(kW, kH); ListApp app; app.listH = 600.0f; app.field = 16;
        float caretY = 0.0f;
        g_kbLog.clear();
        UI::SetTextInputCallback(KbCallback, &caretY);
        sim.Frames(2, std::ref(app));
        CHECK(g_kbLog.empty());
        const UI::Rect f = app.fieldRect;
        CHECK(f.y > 544.0f && f.y + f.h < 600.0f);           // visible, but where a 300-point keyboard will cover it
        sim.FingerDown(1, f.x + 20.0f, okayuitest::CenterY(f)); sim.Frame(std::ref(app));
        sim.FingerUp(1); sim.Frame(std::ref(app));
        CHECK(g_kbLog == "show;");
        CHECK(caretY > 540.0f);                               // the caret rectangle came with it
        UI::SetKeyboardInset(300.0f);
        CHECK(UI::GetKeyboardInset() == 300.0f);
        sim.Frames(3, std::ref(app));
        const UI::ImeRect ime = UI::GetImeRect();
        CHECK(ime.valid && ime.caret.y + ime.caret.h <= kH - 300.0f);
        CHECK(app.scroll > 0.0f);
        CHECK(g_kbLog == "show;");                            // no repeat while it stays focused
        // the user scrolls the list back down by hand: it is not pulled back up again
        const float s1 = app.scroll;
        sim.Frames(5, std::ref(app));
        CHECK(app.scroll == s1);
        // a tap on empty space drops the focus: hide
        sim.FingerDown(2, 380.0f, 700.0f); sim.Frame(std::ref(app)); sim.FingerUp(2); sim.Frame(std::ref(app));
        CHECK(g_kbLog == "show;hide;");
        UI::SetTextInputCallback(nullptr);
        UI::SetKeyboardInset(0.0f);
    }

    // ---- density: at scale 3 the text is baked at three times the point size, one atlas pixel per screen pixel --------------------
    {
        auto glyphQuad = [](float& quadW, float& texW, float& bake) {
            quadW = texW = bake = 0.0f;
            const UI::DrawData d = UI::GetDrawData();
            const UI::DrawVertex* v = (const UI::DrawVertex*)d.vertices;
            for (int c = 0; c < d.cmdCount; ++c) {
                okay::TtfFont* f = UI::FallbackFontOf(d.cmds[c].texture);
                if (!f || d.cmds[c].idxCount < 6) continue;
                const int b0 = d.indices[d.cmds[c].idxOffset];
                quadW = v[b0 + 1].x - v[b0].x;
                texW = (v[b0 + 1].u - v[b0].u) * (float)f->Atlas().Width();
                bake = f->BakeHeight();
                return true;
            }
            return false;
        };
        Fresh(); UI::UseLauncherLook(true);
        Sim sim(kW, kH);
        auto ui = [] { UI::Label(10.0f, 10.0f, "Hello"); };
        float q1, t1, b1, q3, t3, b3;
        sim.Frame(ui);
        CHECK(glyphQuad(q1, t1, b1));
        CHECK(std::fabs(q1 - t1) < 0.01f);                  // scale 1: one atlas pixel per point
        UI::SetDisplayScale(3.0f);
        CHECK(UI::GetDisplayScale() == 3.0f);
        CHECK(UI::GetIO().DisplayFramebufferScale.x == 3.0f);
        sim.Frame(ui);
        CHECK(glyphQuad(q3, t3, b3));
        CHECK(std::fabs(b3 - 3.0f * b1) <= 0.05f * 3.0f * b1);   // baked at the real pixel size (the font rounds sizes over 32 px to 6% steps)
        CHECK(std::fabs(q3 * 3.0f - t3) < 0.01f);            // the quad is as many screen pixels as the glyph has atlas pixels
        CHECK(std::fabs(q3 - q1) < 1.0f);                    // and still the same size in points
        sim.Frame(ui);                                        // drawn again: no new face (the same texture)
        float q3b, t3b, b3b; CHECK(glyphQuad(q3b, t3b, b3b) && b3b == b3);
        UI::SetDisplayScale(100.0f);
        CHECK(UI::GetDisplayScale() == 16.0f);
        UI::SetDisplayScale(1.0f);
        UI::UseLauncherLook(false);
    }

    // ---- the edge ramp at the display scale: one SCREEN pixel wide, not one point (3 pixels at 3x: a soft, blurred rim) -------------
    {
        // A white disc and a slanted white line on black, drawn at 1x and at 3x; a row through the disc's middle and a column through
        // the line are scanned for pixels that are neither black nor white (the anti-aliased rim).
        auto rim = [](int scale) {
            Fresh(); UI::UseLauncherLook(true);
            UI::SetDisplayScale((float)scale);
            Sim sim(kW, kH);
            sim.Frame([] {
                const auto& dl = UI::GetForegroundDrawList();
                dl->AddCircleFilled(UI::Vec2(100.2f, 100.0f), 40.0f, UI::RGBA(255, 255, 255, 255), 64);
                dl->AddLine(UI::Vec2(20.0f, 300.0f), UI::Vec2(370.0f, 400.0f), UI::RGBA(255, 255, 255, 255), 3.0f);
            });
            UI::soft::Bitmap bm((int)kW * scale, (int)kH * scale);
            bm.Clear(0, 0, 0);
            auto be = UI::render::CreateSoftBackend(bm);
            UI::render::Renderer r(*be, UI::render::Options());
            UI::render::FrameInfo fi; fi.fbWidth = bm.w; fi.fbHeight = bm.h; fi.dpi = (float)scale;
            r.Render(UI::GetDrawData(), fi);
            auto grey = [&](int x, int y) { const int v = bm.rgba[((std::size_t)y * (std::size_t)bm.w + (std::size_t)x) * 4]; return v > 8 && v < 247; };
            int disc = 0, line = 0;
            for (int x = 0; x < bm.w; ++x) disc += grey(x, 100 * scale) ? 1 : 0;
            for (int y = 0; y < bm.h; ++y) line += grey(200 * scale, y) ? 1 : 0;
            UI::SetDisplayScale(1.0f); UI::UseLauncherLook(false);
            return std::make_pair(disc, line);
        };
        const auto one = rim(1), three = rim(3);
        std::printf("edge ramp: disc row %d grey pixels at 1x, %d at 3x; line column %d at 1x, %d at 3x\n", one.first, three.first, one.second, three.second);
        CHECK(one.first >= 1 && one.first <= 2);       // 1x: at most one grey pixel at each side of the disc
        CHECK(three.first >= 1 && three.first <= 2);   // 3x: still at most one at each side (it was two or three: a ramp one point wide)
        CHECK(three.second >= 2 && three.second <= 4); // the slanted line's two long edges: one or two pixels each (it was three or more)
    }

    // ---- the host's InputCollector: platform finger events (0..1 of the window) become Input::touches in points ---------------------
    {
        using okay::platform::Event; using okay::platform::EventType;
        auto finger = [](EventType t, long long id, float fx, float fy) { Event e; e.type = t; e.fingerId = id; e.fx = fx; e.fy = fy; return e; };
        okayuihost::InputCollector c;
        c.SetTouchArea(kW, kH);
        c.Feed(finger(EventType::FingerDown, 7, 0.5f, 0.25f));
        c.Feed(finger(EventType::FingerUp, 7, 0.5f, 0.25f));          // a fast tap: down and up before the frame
        UI::Input in = c.Build(0, 0, false, false, false, true);
        CHECK(in.touchCount == 1 && in.touches[0].id == 7 && in.touches[0].phase == UI::Touch_Began);
        CHECK(in.touches[0].x == 195.0f && in.touches[0].y == 211.0f);
        in = c.Build(0, 0, false, false, false, true);
        CHECK(in.touchCount == 1 && in.touches[0].phase == UI::Touch_Ended);
        in = c.Build(0, 0, false, false, false, true);
        CHECK(in.touchCount == 0);
        c.Feed(finger(EventType::FingerDown, 8, 0.1f, 0.1f));
        in = c.Build(0, 0, false, false, false, true);
        CHECK(in.touchCount == 1 && in.touches[0].phase == UI::Touch_Began);
        in = c.Build(0, 0, false, false, false, true);
        CHECK(in.touchCount == 1 && in.touches[0].phase == UI::Touch_Stationary);
        c.Feed(finger(EventType::FingerMotion, 8, 0.2f, 0.1f));
        in = c.Build(0, 0, false, false, false, okayuihost::HostKeys::None);
        CHECK(in.touchCount == 1 && in.touches[0].phase == UI::Touch_Moved && in.touches[0].x == 78.0f);
        in = c.Build(0, 0, false, false, false, okayuihost::HostKeys::Held);   // fingers are not keys: kept whatever the keys
        CHECK(in.touchCount == 1 && in.touches[0].phase == UI::Touch_Stationary);
        Event sus; sus.type = EventType::AppWillSuspend; c.Feed(sus);
        in = c.Build(0, 0, false, false, false, true);
        CHECK(in.touchCount == 1 && in.touches[0].phase == UI::Touch_Cancelled);
        in = c.Build(0, 0, false, false, false, true);
        CHECK(in.touchCount == 0);
        // a cancelled finger cancels the press: nothing clicks
        Fresh(); Sim sim(kW, kH); ListApp app;
        sim.Frames(2, std::ref(app));   // (the second frame knows how far the list scrolls)
        sim.FingerDown(1, okayuitest::CenterX(app.rows[1]), okayuitest::CenterY(app.rows[1])); sim.Frame(std::ref(app));
        sim.FingerCancel(1); sim.Frame(std::ref(app));
        sim.Frame(std::ref(app));
        CHECK(app.Total() == 0);
    }

    // ---- pictures for a person (OKAY_SHOT_DIR): a 390 x 844 point phone at 3x with a notch, a scrolled list, a field over the keyboard
    if (const char* shots = std::getenv("OKAY_SHOT_DIR"); shots && *shots) {
        Fresh(); UI::UseLauncherLook(true);
        UI::SetDisplayScale(3.0f);
        UI::SetSafeArea(0.0f, 47.0f, 0.0f, 34.0f);
        Sim sim(kW, kH);
        char buf[64] = "Hello from OkayUI";
        int scrolledTo = 0;
        UI::Rect reply;
        const float kbH = 336.0f;   // a phone keyboard with its suggestion bar, in points (the host reports the real one)
        auto ui = [&] {
            UI::BareNextWindow();
            if (UI::Begin("phone", 0, 0, kW, kH)) {
                UI::Text("Messages");
                UI::Separator();
                UI::BeginChild("list", 0, 300.0f);
                for (int i = 0; i < 40; ++i) { char l[48]; std::snprintf(l, sizeof l, "Conversation %d", i + 1); UI::Button(l, UI::Vec2{-1.0f, 40.0f}); }
                scrolledTo = (int)UI::GetScrollY();
                UI::EndChild();
                UI::Text("Reply");
                UI::SetNextItemWidth(-1.0f);
                UI::InputText("##reply", buf, sizeof buf);
                reply = UI::GetItemRect();
            }
            UI::End();
        };
        sim.Frame(ui);
        sim.FingerDown(1, 200.0f, 300.0f); sim.Frame(ui);
        for (int i = 1; i <= 8; ++i) { sim.FingerMove(1, 200.0f, 300.0f - 25.0f * (float)i); sim.Frame(ui); }
        sim.FingerUp(1); sim.Frame(ui); sim.Frames(150, ui);
        // tap the reply field, then the keyboard comes up
        sim.FingerDown(2, reply.x + 40.0f, okayuitest::CenterY(reply)); sim.Frame(ui); sim.FingerUp(2); sim.Frame(ui);
        UI::SetKeyboardInset(kbH);
        sim.Frames(3, ui);
        // the keyboard area, drawn as the system would cover it (OkayUI never draws the system keyboard)
        auto withKb = [&] { ui(); UI::Panel(0.0f, kH - kbH, kW, kbH); UI::Label(140.0f, kH - kbH + 140.0f, "(system keyboard)"); };
        sim.Frame(withKb);
        UI::soft::Bitmap bm((int)(kW * 3.0f), (int)(kH * 3.0f));
        bm.Clear(14, 14, 18);
        auto be = UI::render::CreateSoftBackend(bm);
        UI::render::Options o; o.atlasLinear = true;
        UI::render::Renderer r(*be, o);
        UI::render::FrameInfo fi; fi.fbWidth = bm.w; fi.fbHeight = bm.h; fi.dpi = 3.0f;
        const UI::render::Stats st = r.Render(UI::GetDrawData(), fi);
        // the notch, painted over the picture where the phone's cut-out is (only for the picture)
        for (int y = 0; y < 37 * 3; ++y) for (int x = (int)(kW * 1.5f) - 63 * 3; x < (int)(kW * 1.5f) + 63 * 3; ++x) {
            unsigned char* p = &bm.rgba[((std::size_t)y * (std::size_t)bm.w + (std::size_t)x) * 4];
            if (y > 11 * 3) { p[0] = p[1] = p[2] = 0; p[3] = 255; }
        }
        const std::string path = std::string(shots) + "/okayui_phone_3x.png";
        CHECK(!st.refused && okayuitest::WritePng(path, bm));
        std::printf("wrote %s (list scrolled to %d, caret at y %.0f, keyboard from y %.0f)\n", path.c_str(), scrolledTo, UI::GetImeRect().caret.y, kH - kbH);
        UI::SetSafeArea(0, 0, 0, 0); UI::SetKeyboardInset(0.0f); UI::SetDisplayScale(1.0f); UI::UseLauncherLook(false);
    }

    TEST_MAIN_RESULT();
}
