// The window-mode frame loop (shared/OkayUIFrameLoop.hpp), headless: a fake okay::platform::Backend that hands out scripted events and a clock, a software
// bitmap Painter, and the real OkayUI in between. Checks one frame's order of work (events, time, UI, text input, draw, present), typing into a field,
// the text-input switch of the backend and a phone's on-screen keyboard (okay::mobile) following the keyboard focus, the keyboard inset, the IME rectangle, resize counting, quit, an event flood, and that nothing is drawn
// after the quit. Written from what the loop is for.
#define OKAYUI_HOST_PLATFORM 1
#include "test_framework.hpp"
#include "OkayUITestKit.hpp"
#include "OkayUIFrameLoop.hpp"
#include "FakePlatformBackend.hpp"
#include "okay/Components/UIAnchor.hpp"   // UICanvas::KeyboardHeight
#include "okay/Platform/Mobile.hpp"
#include "okay/Platform/SystemWindow.hpp"

#include <cmath>
#include <cstdio>
#include <deque>
#include <string>
#include <vector>

namespace UI = OkayUI;
namespace plat = okay::platform;
using okayuitest::Rgba;

using fakeplat::FakeBackend; using fakeplat::Ev; using fakeplat::Move; using fakeplat::Btn; using fakeplat::Text;

int main() {
    RUN_SUITE("okayui window-mode frame loop");
    okayuitest::Reset();
    auto painter = UI::soft::CreateBitmapPainter(320, 200);
    FakeBackend be;
    okayuihost::platform::FrameLoop loop(be, *painter);

    int clicks = 0, uiCalls = 0; char buf[32] = ""; UI::Rect btn, field; double seenTime = -1.0;
    auto ui = [&] {
        ++uiCalls; seenTime = UI::GetTime();
        UI::BareNextWindow();
        if (UI::Begin("w", 0, 0, 320, 200)) {
            if (UI::Button("Go")) ++clicks; btn = UI::GetItemRect();
            UI::InputText("##t", buf, sizeof buf); field = UI::GetItemRect();
        }
        UI::End();
    };
    be.now = 1500;
    CHECK(loop.Frame(ui) && loop.Frame(ui));
    CHECK(uiCalls == 2 && loop.GetHost().Frames() == 2 && loop.GetHost().DisplayWidth() == 320 && loop.GetHost().DisplayHeight() == 200);
    CHECK(seenTime > 1.4 && seenTime < 1.6);                   // the backend clock is OkayUI's time
    be.now = 2500; loop.Frame(ui);
    CHECK(seenTime > 2.4 && seenTime < 2.6);
    // the picture really went out through the painter
    std::vector<std::uint8_t> px; int w = 0, h = 0;
    CHECK(painter->ReadPixels(px, w, h) && w == 320);
    int lit = 0; for (size_t i = 0; i + 3 < px.size(); i += 4) if (px[i] != 24 || px[i + 1] != 26 || px[i + 2] != 32) ++lit;
    CHECK(lit > 1500);

    // a click through the backend's events
    const int bx = (int)(btn.x + btn.w * 0.5f), by = (int)(btn.y + btn.h * 0.5f);
    be.queue.push_back(Move(bx, by)); loop.Frame(ui);
    be.queue.push_back(Btn(true, bx, by)); loop.Frame(ui);
    be.queue.push_back(Btn(false, bx, by)); loop.Frame(ui);
    CHECK(clicks == 1);

    // typing: the field takes the keyboard, the backend is told to start text input once, with the caret rectangle
    const int fx = (int)(field.x + 20), fy = (int)(field.y + field.h * 0.5f);
    be.queue.push_back(Move(fx, fy)); be.queue.push_back(Btn(true, fx, fy)); loop.Frame(ui);
    be.queue.push_back(Btn(false, fx, fy)); loop.Frame(ui);
    CHECK(loop.TextInputOn() && be.textStarts == 1 && be.textStops == 0);
    be.queue.push_back(Text("hello")); loop.Frame(ui); loop.Frame(ui);
    CHECK(std::string(buf) == "hello" && be.textStarts == 1 && be.rectCalls >= 1 && be.rw >= 1 && be.rh >= 1 && be.rx >= (int)field.x && be.ry >= (int)field.y - 2);
    // clicking away drops the focus: text input stops once
    const int ox = 300, oy = 190;
    be.queue.push_back(Move(ox, oy)); be.queue.push_back(Btn(true, ox, oy)); loop.Frame(ui);
    be.queue.push_back(Btn(false, ox, oy)); loop.Frame(ui); loop.Frame(ui);
    CHECK(!loop.TextInputOn() && be.textStops == 1 && be.textStarts == 1);
    be.queue.push_back(Text("zzz")); loop.Frame(ui);
    CHECK(std::string(buf) == "hello");

    // a resize event is counted
    const int r0 = loop.Resizes();
    be.queue.push_back(Ev(plat::EventType::WindowResized)); loop.Frame(ui);
    CHECK(loop.Resizes() == r0 + 1);

    // a flood: 10000 events do not stall (4096 per frame) and none is lost
    for (int i = 0; i < 10000; ++i) be.queue.push_back(Move(i % 300, i % 190));
    int frames = 0; while (!be.queue.empty() && frames < 10) { loop.Frame(ui); ++frames; }
    CHECK(be.queue.empty() && frames == 3);
    // hostile events: unknown types, absurd coordinates and a huge text do not break a frame
    plat::Event bad = Move(-2000000000, 2000000000); be.queue.push_back(bad);
    be.queue.push_back(Text(std::string(100000, 'x').c_str())); be.queue.push_back(Ev(plat::EventType::NoEvent));
    CHECK(loop.Frame(ui));

    // a phone: focusing a field also opens the system keyboard (okay::mobile::ShowKeyboard -> the platform's Services), losing
    // the focus closes it, and the keyboard's height (UICanvas::KeyboardHeight, which the platform sets) reaches OkayUI as the
    // keyboard inset. The owner: "Keyboard still doesn't work" (the app on an iPhone showed no keyboard for a text field).
    {
        struct PhoneServices : okay::mobile::Services {
            std::vector<bool> calls;
            std::vector<okay::mobile::KeyboardKind> kinds;   // set before each SetKeyboardVisible(true), and on a change of field
            bool SetKeyboardVisible(bool v) override { calls.push_back(v); return true; }
            bool SetKeyboardKind(okay::mobile::KeyboardKind k) override { kinds.push_back(k); return true; }
        } phone;
        using KK = okay::mobile::KeyboardKind;
        okay::mobile::SetServices(&phone);
        loop.Frame(ui);
        CHECK(phone.calls.empty() && !loop.TextInputOn());
        be.queue.push_back(Move(fx, fy)); be.queue.push_back(Btn(true, fx, fy)); loop.Frame(ui);
        be.queue.push_back(Btn(false, fx, fy)); loop.Frame(ui); loop.Frame(ui);
        CHECK(loop.TextInputOn() && phone.calls.size() == 1 && phone.calls[0]);
        CHECK(phone.kinds.size() == 1 && phone.kinds[0] == KK::Text);
        okay::UICanvas::KeyboardHeight() = 120.0f; loop.Frame(ui);
        CHECK(UI::GetKeyboardInset() == 120.0f);
        be.queue.push_back(Move(ox, oy)); be.queue.push_back(Btn(true, ox, oy)); loop.Frame(ui);
        be.queue.push_back(Btn(false, ox, oy)); loop.Frame(ui); loop.Frame(ui);
        CHECK(!loop.TextInputOn() && phone.calls.size() == 2 && !phone.calls[1]);
        okay::UICanvas::KeyboardHeight() = 0.0f; loop.Frame(ui);
        CHECK(UI::GetKeyboardInset() == 0.0f);
        // the keyboard fits the field: a password field gets the secure keyboard, an email field the email one, and going from
        // one field straight to another changes the keyboard without closing it
        {
            char pw[32] = "", mail[64] = ""; UI::Rect pwRect, mailRect;
            auto form = [&] {
                UI::BareNextWindow();
                if (UI::Begin("form", 0, 0, 320, 200)) {
                    UI::InputText("##mail", mail, sizeof mail, UI::InputText_Email); mailRect = UI::GetItemRect();
                    UI::InputText("##pw", pw, sizeof pw, UI::InputText_Password); pwRect = UI::GetItemRect();
                }
                UI::End();
            };
            loop.Frame(form);
            const int mx = (int)(mailRect.x + 20), my = (int)(mailRect.y + mailRect.h * 0.5f);
            const int px = (int)(pwRect.x + 20), py = (int)(pwRect.y + pwRect.h * 0.5f);
            be.queue.push_back(Move(mx, my)); be.queue.push_back(Btn(true, mx, my)); loop.Frame(form);
            be.queue.push_back(Btn(false, mx, my)); loop.Frame(form); loop.Frame(form);
            CHECK(loop.TextInputOn() && phone.calls.size() == 3 && phone.calls[2] && phone.kinds.size() == 2 && phone.kinds[1] == KK::Email);
            CHECK((UI::FocusedTextFlags() & UI::InputText_Email) != 0);
            be.queue.push_back(Move(px, py)); be.queue.push_back(Btn(true, px, py)); loop.Frame(form);
            be.queue.push_back(Btn(false, px, py)); loop.Frame(form); loop.Frame(form);
            CHECK(loop.TextInputOn() && phone.kinds.size() == 3 && phone.kinds[2] == KK::Password);
            CHECK(phone.calls.size() == 4 && phone.calls[3]);   // shown again with the new kind (iOS reloads the keyboard)
            CHECK((UI::FocusedTextFlags() & UI::InputText_Password) != 0);
            be.queue.push_back(Text("abc")); loop.Frame(form); loop.Frame(form);
            CHECK(std::string(pw) == "abc");
            be.queue.push_back(Move(ox, oy)); be.queue.push_back(Btn(true, ox, oy)); loop.Frame(form);
            be.queue.push_back(Btn(false, ox, oy)); loop.Frame(form); loop.Frame(form);
            CHECK(!loop.TextInputOn() && phone.calls.size() == 5 && !phone.calls[4] && UI::FocusedTextFlags() == 0u);
            phone.calls.erase(phone.calls.begin() + 2, phone.calls.end());
        }
        // the app's own inset is left alone while the platform's keyboard height does not change
        UI::SetKeyboardInset(40.0f); loop.Frame(ui);
        CHECK(UI::GetKeyboardInset() == 40.0f);
        UI::SetKeyboardInset(0.0f);
        // a loop that ends while a field has the keyboard closes it
        {
            okayuihost::platform::FrameLoop second(be, *painter);
            be.queue.push_back(Move(fx, fy)); be.queue.push_back(Btn(true, fx, fy)); second.Frame(ui);
            be.queue.push_back(Btn(false, fx, fy)); second.Frame(ui); second.Frame(ui);
            CHECK(second.TextInputOn() && phone.calls.size() == 3 && phone.calls[2]);
        }
        CHECK(phone.calls.size() == 4 && !phone.calls[3]);
        okay::mobile::SetServices(nullptr);
        loop.Frame(ui);
    }

    // ---- a phone window at 3x (the iOS app's window in points, the Android app's in dp): laid out in points, drawn at the screen's
    // own pixels. The window's size is in points and its drawable in pixels; the host takes the scale from the two, OkayUI lays out in
    // points and bakes text at the pixel size, the painter draws every shape at 3x, and touches and the mouse stay in points.
    {
        struct PhoneWindow : plat::SystemWindow {
            int w = 390, h = 844, dw = 1170, dh = 2532;
            std::uint32_t Id() const override { return 1; }
            void* NativeHandle() const override { return nullptr; }
            void GetSize(int& a, int& b) const override { a = w; b = h; }
            bool IsFocused() const override { return true; }
            void GetDrawableSize(int& a, int& b) const override { a = dw; b = dh; }
        } phone;
        okayuitest::Reset();
        UI::UseLauncherLook(true);
        auto big = UI::soft::CreateBitmapPainter(1170, 2532);
        FakeBackend pbe;
        okayuihost::platform::FrameLoop ploop(pbe, *big);
        ploop.GetHost().SetWindow(&phone);
        int taps = 0; UI::Rect pbtn, ptext; std::string label = "Sharp text";
        auto pui = [&] {
            UI::BareNextWindow();
            if (UI::Begin("phone", 0, 0, (float)ploop.GetHost().DisplayWidth(), (float)ploop.GetHost().DisplayHeight())) {
                if (UI::Button("Tap me", UI::Vec2(200.0f, 60.0f))) ++taps;
                pbtn = UI::GetItemRect();
                UI::Text(label.c_str()); ptext = UI::GetItemRect();
            }
            UI::End();
        };
        CHECK(ploop.Frame(pui));
        CHECK(ploop.GetHost().DisplayWidth() == 390 && ploop.GetHost().DisplayHeight() == 844);   // layout in points
        CHECK(ploop.GetHost().Scale() == 3.0f && UI::GetDisplayScale() == 3.0f && UI::GetIO().DisplayFramebufferScale.x == 3.0f);
        std::vector<std::uint8_t> ppx; int pw = 0, ph = 0;
        CHECK(big->ReadPixels(ppx, pw, ph) && pw == 1170 && ph == 2532);
        struct Px { int r, g, b; };
        auto at = [&](float x, float y) { const std::size_t i = ((std::size_t)y * (std::size_t)pw + (std::size_t)x) * 4; return Px{ppx[i], ppx[i + 1], ppx[i + 2]}; };
        // the button (in points) covers three times its size in pixels: its middle and its last pixel row are the button, the row
        // just under it is not
        const Px mid = at((pbtn.x + pbtn.w * 0.5f) * 3.0f, (pbtn.y + pbtn.h * 0.5f) * 3.0f);
        const Px inside = at((pbtn.x + pbtn.w * 0.5f) * 3.0f, (pbtn.y + pbtn.h) * 3.0f - 4.0f);
        const Px below = at((pbtn.x + pbtn.w * 0.5f) * 3.0f, (pbtn.y + pbtn.h) * 3.0f + 6.0f);
        CHECK(mid.r == inside.r && mid.g == inside.g && mid.b == inside.b);
        CHECK(mid.r != below.r || mid.g != below.g || mid.b != below.b);
        // a tap (a finger at a fraction of the window) and a mouse click (window units: points) both land on the button
        const float cx = pbtn.x + pbtn.w * 0.5f, cy = pbtn.y + pbtn.h * 0.5f;
        plat::Event f; f.type = plat::EventType::FingerDown; f.fingerId = 3; f.fx = cx / 390.0f; f.fy = cy / 844.0f;
        pbe.queue.push_back(f); ploop.Frame(pui);
        f.type = plat::EventType::FingerUp; pbe.queue.push_back(f); ploop.Frame(pui); ploop.Frame(pui);
        CHECK(taps == 1);
        pbe.queue.push_back(Move((int)cx, (int)cy)); ploop.Frame(pui);
        pbe.queue.push_back(Btn(true, (int)cx, (int)cy)); ploop.Frame(pui);
        pbe.queue.push_back(Btn(false, (int)cx, (int)cy)); ploop.Frame(pui);
        CHECK(taps == 2);

        // the text: sharp at 3x. Its pixels are counted as ink (dark on the light look, or light on dark: anything far from the
        // background) and as grey (between the two): drawn at the pixel size, few of the ink pixels are grey; the same text drawn at
        // 1x and stretched 3x (what the iOS app did: a 390 x 844 picture on a 1170 x 2532 screen) is mostly grey.
        CHECK(big->ReadPixels(ppx, pw, ph));
        auto softness = [](const std::vector<std::uint8_t>& px, int w, int x0, int y0, int x1, int y1, int bgR) {
            int ink = 0, grey = 0;
            for (int y = y0; y < y1; ++y) for (int x = x0; x < x1; ++x) {
                const int v = px[((std::size_t)y * (std::size_t)w + (std::size_t)x) * 4];
                const int d = v > bgR ? v - bgR : bgR - v;
                if (d > 12) { ++ink; if (d < 150) ++grey; }
            }
            return ink > 0 ? (double)grey / (double)ink : 1.0;
        };
        const int tx0 = (int)(ptext.x * 3.0f), ty0 = (int)(ptext.y * 3.0f), tx1 = (int)((ptext.x + ptext.w) * 3.0f), ty1 = (int)((ptext.y + ptext.h) * 3.0f);
        const int bg3 = ppx[((std::size_t)ty0 * (std::size_t)pw + (std::size_t)(tx1 + 6)) * 4];
        const double sharp = softness(ppx, pw, tx0, ty0, tx1, ty1, bg3);
        // the same page at 1x, then stretched to 3x with bilinear filtering (as the Metal blit and the layer stretched it)
        ploop.GetHost().SetWindow(nullptr);
        auto small = UI::soft::CreateBitmapPainter(390, 844);
        okayuihost::platform::FrameLoop sloop(pbe, *small);
        UI::SetDisplayScale(1.0f);
        auto sui = [&] {
            UI::BareNextWindow();
            if (UI::Begin("phone", 0, 0, 390.0f, 844.0f)) { UI::Button("Tap me", UI::Vec2(200.0f, 60.0f)); UI::Text(label.c_str()); ptext = UI::GetItemRect(); }
            UI::End();
        };
        sloop.Frame(sui); sloop.Frame(sui);
        std::vector<std::uint8_t> spx; int sw = 0, sh = 0;
        CHECK(small->ReadPixels(spx, sw, sh) && sw == 390);
        std::vector<std::uint8_t> up((std::size_t)1170 * 2532 * 4);
        for (int y = 0; y < 2532; ++y) for (int x = 0; x < 1170; ++x) {
            const float sx = (x + 0.5f) / 3.0f - 0.5f, sy = (y + 0.5f) / 3.0f - 0.5f;
            int x0 = (int)std::floor(sx), y0 = (int)std::floor(sy); const float ax = sx - x0, ay = sy - y0;
            auto S = [&](int xx, int yy, int c) { xx = xx < 0 ? 0 : (xx > 389 ? 389 : xx); yy = yy < 0 ? 0 : (yy > 843 ? 843 : yy); return (float)spx[((std::size_t)yy * 390 + (std::size_t)xx) * 4 + c]; };
            for (int c = 0; c < 4; ++c)
                up[((std::size_t)y * 1170 + (std::size_t)x) * 4 + c] = (std::uint8_t)(S(x0, y0, c) * (1 - ax) * (1 - ay) + S(x0 + 1, y0, c) * ax * (1 - ay) + S(x0, y0 + 1, c) * (1 - ax) * ay + S(x0 + 1, y0 + 1, c) * ax * ay + 0.5f);
        }
        const double stretched = softness(up, 1170, (int)(ptext.x * 3.0f), (int)(ptext.y * 3.0f), (int)((ptext.x + ptext.w) * 3.0f), (int)((ptext.y + ptext.h) * 3.0f), bg3);
        std::printf("text softness (grey pixels / ink pixels): %.2f drawn at 3x, %.2f drawn at 1x and stretched 3x\n", sharp, stretched);
        CHECK(sharp < 0.45 && stretched > sharp * 1.6);

        // redraw only when something changed: no event, no new picture, no texture change -> no clear, draw or present
        ploop.GetHost().SetWindow(&phone);
        ploop.GetHost().SetRedrawOnChange(true);
        ploop.Frame(pui);
        const int drawn = ploop.GetHost().Frames(), skipped = ploop.GetHost().Skipped();
        ploop.Frame(pui); ploop.Frame(pui);
        CHECK(ploop.GetHost().Frames() == drawn && ploop.GetHost().Skipped() == skipped + 2 && ploop.GetHost().LastFrameSkipped());
        CHECK(big->ReadPixels(ppx, pw, ph) && pw == 1170);   // the last picture is still there
        pbe.queue.push_back(Move(5, 5)); ploop.Frame(pui);            // any event: drawn
        CHECK(ploop.GetHost().Frames() == drawn + 1 && !ploop.GetHost().LastFrameSkipped());
        ploop.Frame(pui); CHECK(ploop.GetHost().Frames() == drawn + 1);
        // a new picture is drawn; when it baked new glyphs (their atlas was uploaded while drawing) the next frame is drawn once more,
        // then it settles
        auto settle = [&] { const int f0 = ploop.GetHost().Frames(); for (int i = 0; i < 4; ++i) ploop.Frame(pui); return ploop.GetHost().Frames() - f0; };
        int fc = ploop.GetHost().Frames();
        label = "Changed"; ploop.Frame(pui);
        CHECK(ploop.GetHost().Frames() == fc + 1);
        CHECK(settle() <= 1 && settle() == 0);
        // an animation with no input at all (a page sliding in, a spinner, a toast fading): every frame of it is drawn, because its
        // picture differs, and once it ends the frames are skipped again
        {
            int step = 0;
            const int steps = 12;
            auto anim = [&] {
                UI::BareNextWindow();
                if (UI::Begin("phone", 0, 0, 390.0f, 844.0f)) {
                    const float t = (float)std::min(step, steps) / (float)steps;   // 0..1 of the way, then it rests
                    UI::GetWindowDrawList()->AddRectFilled(UI::Vec2(390.0f * (1.0f - t), 100.0f), UI::Vec2(390.0f * (1.0f - t) + 200.0f, 300.0f), UI::RGBA(200, 80, 80));
                }
                UI::End();
                ++step;
            };
            ploop.Frame(anim); ploop.Frame(anim);
            const int a0 = ploop.GetHost().Frames();
            for (int i = 0; i < steps - 2; ++i) ploop.Frame(anim);
            CHECK(ploop.GetHost().Frames() == a0 + steps - 2);   // every moving frame drawn, no event needed
            for (int i = 0; i < 3; ++i) ploop.Frame(anim);   // it reaches its end (that frame is drawn), then rests
            const int a1 = ploop.GetHost().Frames();
            for (int i = 0; i < 5; ++i) ploop.Frame(anim);
            CHECK(ploop.GetHost().Frames() == a1 && ploop.GetHost().LastFrameSkipped());   // at rest: skipped again
            label = "Changed again"; ploop.Frame(pui);   // the next page (new picture) is drawn at once
            CHECK(ploop.GetHost().Frames() == a1 + 1);
            settle();
        }
        fc = ploop.GetHost().Frames();
        okay::platform::NotePainterTextureChange(); ploop.Frame(pui);  // a texture's pixels changed (a cover arrived): drawn
        CHECK(ploop.GetHost().Frames() == fc + 1 && settle() == 0);
        fc = ploop.GetHost().Frames();
        phone.w = 844; phone.h = 390; phone.dw = 2532; phone.dh = 1170; ploop.Frame(pui);   // turned (the bitmap keeps its size): drawn
        CHECK(ploop.GetHost().Frames() == fc + 1 && ploop.GetHost().DisplayWidth() == 844);
        settle();
        fc = ploop.GetHost().Frames();
        ploop.GetHost().SetRedrawOnChange(false);
        ploop.Frame(pui); ploop.Frame(pui);
        CHECK(ploop.GetHost().Frames() == fc + 2);
        phone.w = 390; phone.h = 844; phone.dw = 1170; phone.dh = 2532;

        // a phone preview on a desktop (OKAY_UI_SCALE): the window is in pixels, OkayUI lays out at a third of it, mouse events in
        // window pixels are turned into points
        struct DeskWindow : plat::SystemWindow {
            std::uint32_t Id() const override { return 2; }
            void* NativeHandle() const override { return nullptr; }
            void GetSize(int& a, int& b) const override { a = 1170; b = 2532; }
            bool IsFocused() const override { return true; }
        } desk;
        ploop.GetHost().SetWindow(&desk, 3.0f);
        ploop.Frame(pui);
        CHECK(ploop.GetHost().DisplayWidth() == 390 && ploop.GetHost().Scale() == 3.0f);
        const int before = taps;
        const float dcx = (pbtn.x + pbtn.w * 0.5f) * 3.0f, dcy = (pbtn.y + pbtn.h * 0.5f) * 3.0f;
        pbe.queue.push_back(Move((int)dcx, (int)dcy)); ploop.Frame(pui);
        pbe.queue.push_back(Btn(true, (int)dcx, (int)dcy)); ploop.Frame(pui);
        pbe.queue.push_back(Btn(false, (int)dcx, (int)dcy)); ploop.Frame(pui);
        CHECK(taps == before + 1);
        ploop.GetHost().SetWindow(nullptr);
        UI::SetDisplayScale(1.0f);
        UI::UseLauncherLook(false);
    }

    // quit: no frame is drawn after it, and the loop keeps saying no
    const int framesBefore = loop.GetHost().Frames(), callsBefore = uiCalls;
    be.queue.push_back(Ev(plat::EventType::WindowClose));
    CHECK(!loop.Frame(ui) && !loop.Frame(ui));
    CHECK(loop.GetHost().Frames() == framesBefore && uiCalls == callsBefore);
    TEST_MAIN_RESULT();
}
