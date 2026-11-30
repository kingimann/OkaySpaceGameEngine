// The Game view's device emulator, the model (editor/DeviceEmulatorModel.hpp, no UI library): the device table, safe
// areas in both orientations, placing the screen (Fit / 100% / zoom) and mapping a mouse point to the game's touch
// pixels and back, touch emulation with a second finger, rotation, the on-screen keyboard, the motion sensor, the
// conditions, the multi-device layout, screenshots, settings (with the old keys), and what the Screen API reports.
// The Simulator window's model (feature map 12.9.5): performance profiles and the frame-cap / throttle maths, touch mapping
// in every turn and zoom (Physical size included), sensors (presets, gyro, shake), location, network timing, the app's
// lifecycle events (Home, Lock, a call, low memory, volume), custom devices, the AVI recording file, and the engine's
// device status queue (okay/Core/DeviceStatus.hpp) that carries the events to scripts.
#include "test_framework.hpp"
#include "DeviceEmulatorModel.hpp"
#include "EditorPanelModels.hpp"   // okaypanels::ComboFieldWidth, FitsOnLine (the layout rules the Simulator and Mobile pages use)
#include "okay/Core/DeviceStatus.hpp"
#include <cstdio>
#include <fstream>
#include <iterator>
#include "okay/Components/UIAnchor.hpp"
#include "okay/Components/UISafeArea.hpp"
#include <cmath>
#include <set>
#include <string>
#include <vector>

using namespace okay::devemu;

static const DeviceSpec& Dev(const char* id) {
    const DeviceSpec* d = FindDevice(id);
    static DeviceSpec none;
    return d ? *d : none;
}

int main() {
    RUN_SUITE("device_emulator");

    {   // The table: many devices, unique ids, sane numbers, every inset inside the screen in all four orientations.
        const auto& all = Devices();
        CHECK(all.size() >= 40);
        std::set<std::string> ids;
        int ios = 0, android = 0, tablets = 0, folds = 0;
        for (const DeviceSpec& d : all) {
            CHECK(!d.id.empty() && !d.name.empty());
            CHECK(ids.insert(d.id).second);
            CHECK(d.width >= 320 && d.height >= d.width / 2 && d.width <= 4096 && d.height <= 4096);
            CHECK(d.ppi >= 100.0f && d.ppi <= 700.0f);
            CHECK(d.scale >= 1.0f && d.scale <= 4.0f);
            ios += d.platform == Platform::Ios; android += d.platform == Platform::Android;
            tablets += d.form == Form::Tablet; folds += d.form == Form::Foldable;
            for (int oi = 0; oi < 4; ++oi) {
                const Orientation o = (Orientation)oi;
                int w = 0, h = 0;
                ScreenPixels(d, o, w, h);
                CHECK(IsLandscape(o) ? (w == d.height && h == d.width) : (w == d.width && h == d.height));
                const Insets s = SafeInsetsPx(d, o);
                CHECK(s.left >= 0 && s.top >= 0 && s.right >= 0 && s.bottom >= 0);
                CHECK(s.left + s.right < w * 0.5f && s.top + s.bottom < h * 0.5f);
                const CutoutShape c = CutoutPx(d, o);
                if (c.kind == Cutout::Notch || c.kind == Cutout::Island || c.kind == Cutout::PunchHole) {
                    CHECK(c.box.w > 0 && c.box.h > 0);
                    CHECK(c.box.x >= -1 && c.box.y >= -1 && c.box.Right() <= w + 1 && c.box.Bottom() <= h + 1);
                    // the cut-out sits inside the unsafe band on its side
                    if (o == Orientation::Portrait) CHECK(c.box.Bottom() <= s.top + 1);
                    if (o == Orientation::LandscapeLeft) CHECK(c.box.Right() <= s.left + 1);
                    if (o == Orientation::LandscapeRight) CHECK(c.box.x >= w - s.right - 1);
                }
                CHECK(StatusBarPx(d, o) <= (IsLandscape(o) ? s.top + 1 : s.top + 1));
            }
            CHECK(CornerPx(d) >= 0 && CornerPx(d) < d.width * 0.25f);
        }
        CHECK(ios >= 12 && android >= 15 && tablets >= 8 && folds >= 3);
        CHECK(FindDevice("") == nullptr && FindDevice("no-such-phone") == nullptr);
    }
    {   // Known numbers from the spec sheets.
        const DeviceSpec& p = Dev("iphone-16-pro");
        CHECK(p.width == 1206 && p.height == 2622 && p.platform == Platform::Ios && p.cutout == Cutout::Island);
        const Insets port = SafeInsetsPx(p, Orientation::Portrait);
        CHECK_NEAR(port.top, 186.0f, 0.5f);       // 62 pt at 3x
        CHECK_NEAR(port.bottom, 102.0f, 0.5f);    // 34 pt
        const Insets land = SafeInsetsPx(p, Orientation::LandscapeLeft);
        CHECK_NEAR(land.left, 186.0f, 0.5f); CHECK_NEAR(land.right, 186.0f, 0.5f);   // iOS: both sides
        CHECK_NEAR(land.top, 0.0f, 0.01f); CHECK_NEAR(land.bottom, 63.0f, 0.5f);
        CHECK_NEAR(StatusBarPx(p, Orientation::LandscapeLeft), 0.0f, 0.01f);         // the iPhone hides it
        const DeviceSpec& px = Dev("pixel-8");
        const Insets pl = SafeInsetsPx(px, Orientation::LandscapeLeft), pr = SafeInsetsPx(px, Orientation::LandscapeRight);
        CHECK(pl.left > 0 && pl.right == 0 && pr.right > 0 && pr.left == 0);         // Android: only the camera side
        const Insets up = SafeInsetsPx(px, Orientation::PortraitUpsideDown);
        CHECK(up.bottom >= SafeInsetsPx(px, Orientation::Portrait).top - 0.5f);      // the camera is at the bottom now
        const DeviceSpec& se = Dev("iphone-se");
        CHECK(se.cutout == Cutout::HomeButton && se.nav == Nav::HomeButton && SafeInsetsPx(se, Orientation::Portrait).bottom == 0);
    }
    {   // The old saved indexes keep pointing at the same phones.
        CHECK(LegacyDeviceId(0).empty() && LegacyDeviceId(99).empty() && LegacyDeviceId(-1).empty());
        CHECK(LegacyDeviceId(1) == "iphone-16-pro" && LegacyDeviceId(7) == "iphone-se" && LegacyDeviceId(24) == "fire-hd-10");
        CHECK(Dev(LegacyDeviceId(18).c_str()).name.find("iPad Pro 12.9") != std::string::npos);
        for (int i = 1; i <= 24; ++i) CHECK(LegacyDeviceIndex(LegacyDeviceId(i)) == i);
        CHECK(LegacyDeviceIndex("pixel-9") == 0);
        CHECK(LegacyShortListId(1) == LegacyDeviceId(3) && LegacyShortListId(0).empty() && LegacyShortListId(50).empty());
    }
    {   // Turning.
        CHECK(TurnLeft(Orientation::Portrait) == Orientation::LandscapeLeft);
        CHECK(TurnRight(Orientation::Portrait) == Orientation::LandscapeRight);
        Orientation o = Orientation::Portrait;
        for (int i = 0; i < 4; ++i) o = TurnLeft(o);
        CHECK(o == Orientation::Portrait);
        CHECK(OrientationDegrees(Orientation::PortraitUpsideDown) == 180);
        RotateAnimation a;
        a.Start(Orientation::Portrait, Orientation::LandscapeLeft, 10.0, 0.4);
        CHECK(a.Running(10.1));
        CHECK_NEAR(a.Angle(10.0), -90.0f, 0.01f);   // starts drawn as it was (the new screen turned back 90)
        CHECK(std::fabs(a.Angle(10.2)) < 90.0f && std::fabs(a.Angle(10.2)) > 0.0f);
        CHECK_NEAR(a.Angle(10.5), 0.0f, 0.001f);
        CHECK(!a.Running(10.5));
        a.Start(Orientation::LandscapeRight, Orientation::Portrait, 0.0, 0.4);   // the short way round: +90 back
        CHECK_NEAR(std::fabs(a.Angle(0.0)), 90.0f, 0.01f);
    }
    {   // Placing the screen and mapping the mouse to the game's touch pixels and back.
        const Box view{100, 50, 800, 600};
        const Placement fit = PlaceScreen(view, 1080, 2400, Zoom::Fit, 100, 1.0f, {}, FrameRoom(view));
        CHECK(fit.screen.x >= view.x && fit.screen.Right() <= view.Right() + 0.01f);
        CHECK(fit.screen.y >= view.y && fit.screen.Bottom() <= view.Bottom() + 0.01f);
        CHECK_NEAR(fit.screen.w / fit.screen.h, 1080.0f / 2400.0f, 1e-3f);
        CHECK_NEAR(fit.scale, fit.screen.h / 2400.0f, 1e-5f);
        CHECK_NEAR(fit.screen.x + fit.screen.w * 0.5f, 500.0f, 0.01f);   // centred
        const Pt mouse{fit.screen.x + fit.screen.w * 0.25f, fit.screen.y + fit.screen.h * 0.5f};
        const Pt g = ViewToGame(fit, mouse);
        CHECK_NEAR(g.x, fit.screen.w * 0.25f, 1e-3f); CHECK_NEAR(g.y, fit.screen.h * 0.5f, 1e-3f);
        const Pt back = GameToView(fit, g);
        CHECK_NEAR(back.x, mouse.x, 1e-3f); CHECK_NEAR(back.y, mouse.y, 1e-3f);
        const Pt dev = ViewToDevice(fit, mouse);
        CHECK_NEAR(dev.x, 270.0f, 0.05f); CHECK_NEAR(dev.y, 1200.0f, 0.05f);   // a quarter across, half down, in device pixels
        const Pt dv = DeviceToView(fit, dev);
        CHECK_NEAR(dv.x, mouse.x, 1e-3f); CHECK_NEAR(dv.y, mouse.y, 1e-3f);
        // 100% on a 2x display: one device pixel per display pixel = half a view unit.
        const Placement act = PlaceScreen(view, 1080, 2400, Zoom::Actual, 100, 2.0f, {}, 0);
        CHECK_NEAR(act.scale, 0.5f, 1e-6f); CHECK_NEAR(act.screen.w, 540.0f, 1e-3f);
        const Placement z = PlaceScreen(view, 1080, 2400, Zoom::Percent, 50, 1.0f, {}, 0);
        CHECK_NEAR(z.scale, 0.5f, 1e-6f);
        // a screen larger than the view pans, but never past its edges
        const Placement big = PlaceScreen(view, 1080, 2400, Zoom::Actual, 100, 1.0f, Pt{0, 100000}, 0);
        CHECK_NEAR(big.screen.y, view.y, 0.01f);
        const Placement big2 = PlaceScreen(view, 1080, 2400, Zoom::Actual, 100, 1.0f, Pt{0, -100000}, 0);
        CHECK_NEAR(big2.screen.Bottom(), view.Bottom(), 0.01f);
        // dpi as the game's pixels go: the phone's inch stays an inch
        const DeviceSpec& p = Dev("pixel-8");
        CHECK_NEAR(GameDpi(p, fit), p.ppi * fit.scale, 1e-3f);
        int rw = 0, rh = 0;
        RenderSize(1080, 2400, fit, 1.0f, true, 4096, rw, rh);
        CHECK(rw == 1080 && rh == 2400);
        RenderSize(1080, 2400, fit, 1.0f, true, 1200, rw, rh);
        CHECK(rh == 1200 && rw == 540);
        RenderSize(1080, 2400, fit, 2.0f, false, 4096, rw, rh);
        CHECK(rw == (int)std::lround(fit.screen.w * 2.0f));
    }
    {   // The Screen API while emulating, and after.
        const DeviceSpec& p = Dev("iphone-16-pro");
        const Box view{0, 0, 1000, 1000};
        int w = 0, h = 0;
        ScreenPixels(p, Orientation::Portrait, w, h);
        const Placement pl = PlaceScreen(view, w, h, Zoom::Fit, 100, 1.0f, {}, 0);
        ScreenReport r = MakeScreenReport(p, Orientation::Portrait, pl, 0.0f, true);
        CHECK_NEAR(r.width, pl.screen.w, 1e-3f); CHECK_NEAR(r.height, pl.screen.h, 1e-3f);
        CHECK_NEAR(r.dpi, 460.0f * pl.scale, 1e-3f);
        CHECK_NEAR(r.safe.top, 186.0f / 2622.0f, 1e-5f); CHECK_NEAR(r.safe.bottom, 102.0f / 2622.0f, 1e-5f);
        CHECK(r.orientation == 0 && r.darkTheme);
        ApplyScreenReport(r);
        CHECK_NEAR(okay::UICanvas::Width(), pl.screen.w, 1e-3f);
        CHECK_NEAR(okay::UICanvas::Dpi(), r.dpi, 1e-3f);
        CHECK(okay::UICanvas::OrientationNow() == 0 && okay::UICanvas::DarkTheme());
        CHECK_NEAR(okay::UISafeInsets().top, r.safe.top, 1e-6f);
        // the keyboard is outside the safe area
        const float kb = KeyboardHeight(pl.screen.w, pl.screen.h, false, 102.0f * pl.scale);
        ScreenReport rk = MakeScreenReport(p, Orientation::Portrait, pl, kb, false);
        CHECK_NEAR(rk.safe.bottom, kb / pl.screen.h, 1e-5f);
        CHECK_NEAR(rk.keyboardHeight, kb, 1e-4f);
        ApplyScreenReport(rk);
        CHECK_NEAR(okay::UICanvas::KeyboardHeight(), kb, 1e-4f);
        okay::UISafeArea sa;
        okay::Vec2 o, sz;
        sa.Resolve(pl.screen.w, pl.screen.h, okay::Vec2{0, 0}, okay::Vec2{pl.screen.w, pl.screen.h}, o, sz);
        CHECK_NEAR(o.y + sz.y, pl.screen.h - kb, 0.01f);   // a Safe Area container ends where the keyboard starts
        // landscape
        ScreenPixels(p, Orientation::LandscapeRight, w, h);
        const Placement ll = PlaceScreen(view, w, h, Zoom::Fit, 100, 1.0f, {}, 0);
        const ScreenReport rl = MakeScreenReport(p, Orientation::LandscapeRight, ll, 0.0f, false);
        CHECK(rl.orientation == 3 && rl.width > rl.height);
        CHECK_NEAR(rl.safe.left, 186.0f / 2622.0f, 1e-5f);
        ResetScreenReport();
        CHECK_NEAR(okay::UICanvas::Dpi(), 96.0f, 1e-6f);
        CHECK(okay::UICanvas::Orientation() == -1 && !okay::UICanvas::DarkTheme() && okay::UICanvas::KeyboardHeight() == 0.0f);
        CHECK(okay::UISafeInsets().top == 0.0f && okay::UISafeInsets().left == 0.0f);
    }
    {   // Touch: one finger, then a second for a pinch, then two-finger pan; lifts; keyboard and off-screen presses.
        TouchEmulator t;
        std::vector<TouchEvent> ev;
        const Box scr{0, 0, 400, 800}, none{};
        t.Update({{100, 100}, false, false, false}, scr, none, ev);
        CHECK(ev.empty() && t.Fingers() == 0);   // hovering is not a touch
        t.Update({{100, 100}, true, false, false}, scr, none, ev);
        CHECK(ev.size() == 1 && ev[0].state == 0 && ev[0].pos.x == 100 && t.Fingers() == 1);
        const long long id0 = ev[0].id;
        ev.clear();
        t.Update({{120, 110}, true, false, false}, scr, none, ev);
        CHECK(ev.size() == 1 && ev[0].state == 1 && ev[0].id == id0 && ev[0].pos.x == 120);
        ev.clear();
        t.Update({{120, 110}, true, true, false}, scr, none, ev);   // the modifier: a second finger, mirrored about the centre
        CHECK(ev.size() == 1 && ev[0].state == 0 && ev[0].id != id0 && t.Fingers() == 2);
        CHECK_NEAR(ev[0].pos.x, 280.0f, 1e-3f); CHECK_NEAR(ev[0].pos.y, 690.0f, 1e-3f);
        const long long id1 = ev[0].id;
        ev.clear();
        t.Update({{150, 150}, true, true, false}, scr, none, ev);   // pinch: both move, mirrored
        CHECK(ev.size() == 2);
        CHECK_NEAR(t.Finger(1).x, 250.0f, 1e-3f); CHECK_NEAR(t.Finger(1).y, 650.0f, 1e-3f);
        ev.clear();
        t.Update({{150, 150}, true, true, true}, scr, none, ev);    // pan: the gap stays as it is
        t.Update({{170, 160}, true, true, true}, scr, none, ev);
        CHECK_NEAR(t.Finger(1).x, 270.0f, 1e-3f); CHECK_NEAR(t.Finger(1).y, 660.0f, 1e-3f);
        ev.clear();
        t.Update({{170, 160}, true, false, false}, scr, none, ev);  // modifier released: the second finger lifts
        CHECK(ev.size() == 1 && ev[0].state == 2 && ev[0].id == id1 && t.Fingers() == 1);
        ev.clear();
        t.Update({{900, 160}, true, false, false}, scr, none, ev);  // dragged off the screen: held at the edge
        CHECK(ev.size() == 1 && ev[0].pos.x <= 400.0f);
        ev.clear();
        t.Update({{170, 160}, false, false, false}, scr, none, ev);
        CHECK(ev.size() == 1 && ev[0].state == 2 && ev[0].id == id0 && t.Fingers() == 0);
        ev.clear();
        t.Update({{500, 100}, true, false, false}, scr, none, ev);  // a press off the screen starts nothing
        CHECK(ev.empty());
        t.Update({{500, 100}, false, false, false}, scr, none, ev);
        const Box kb{0, 600, 400, 200};
        t.Update({{100, 700}, true, false, false}, scr, kb, ev);    // a press on the keyboard is the keyboard's
        CHECK(ev.empty() && t.Fingers() == 0);
        t.Update({{100, 700}, false, false, false}, scr, kb, ev);
        t.Update({{100, 100}, true, true, false}, scr, none, ev);   // both fingers from the first frame
        CHECK(ev.size() == 2 && t.Fingers() == 2);
        ev.clear();
        t.Release(ev);
        CHECK(ev.size() == 2 && ev[0].state == 2 && ev[1].state == 2 && t.Fingers() == 0);
    }
    {   // The keyboard: shrinks the visible area like a phone; the keys hit-test.
        const float w = 390, h = 844;
        const float kh = KeyboardHeight(w, h, false, 34);
        CHECK(kh > h * 0.3f && kh < h * 0.5f);
        const float kl = KeyboardHeight(h, w, false, 21);
        CHECK(kl > w * 0.4f && kl < w * 0.7f);
        CHECK(KeyboardHeight(1024, 1366, true, 20) < 1366 * 0.36f);
        const KeyboardLayout k = LayoutKeyboard(w, h, false, 34, false, false);
        CHECK_NEAR(k.area.Bottom(), h, 0.01f); CHECK_NEAR(k.area.h, kh, 0.01f);
        int letters = 0; bool space = false, back = false, enter = false;
        for (const KeyCap& c : k.keys) {
            CHECK(c.box.x >= k.area.x - 0.01f && c.box.Right() <= k.area.Right() + 0.01f);
            CHECK(c.box.y >= k.area.y - 0.01f && c.box.Bottom() <= h - 34 + 0.01f);
            if (c.kind == KeyKind::Char && c.ch >= 'a' && c.ch <= 'z') ++letters;
            space |= c.kind == KeyKind::Space; back |= c.kind == KeyKind::Backspace; enter |= c.kind == KeyKind::Enter;
        }
        CHECK(letters == 26 && space && back && enter);
        for (const KeyCap& c : k.keys) {
            const KeyCap* hit = KeyAt(k, Pt{c.box.x + c.box.w * 0.5f, c.box.y + c.box.h * 0.5f});
            CHECK(hit == &c);
        }
        CHECK(KeyAt(k, Pt{10, 10}) == nullptr);
        const KeyboardLayout ks = LayoutKeyboard(w, h, false, 34, true, false);
        bool capQ = false; for (const KeyCap& c : ks.keys) capQ |= c.ch == 'Q';
        CHECK(capQ);
        const KeyboardLayout kd = LayoutKeyboard(w, h, false, 34, false, true);
        bool seven = false; for (const KeyCap& c : kd.keys) seven |= c.ch == '7';
        CHECK(seven);
    }
    {   // The motion sensor and auto-rotate.
        Vec3f g = TiltToGravity(0, 0);
        CHECK_NEAR(g.x, 0, 1e-5f); CHECK_NEAR(g.y, -1, 1e-5f); CHECK_NEAR(g.z, 0, 1e-5f);
        g = TiltToGravity(90, 0);
        CHECK_NEAR(g.z, -1, 1e-5f); CHECK_NEAR(g.y, 0, 1e-5f);
        g = TiltToGravity(30, 40);
        CHECK_NEAR(g.x * g.x + g.y * g.y + g.z * g.z, 1.0f, 1e-4f);
        CHECK(TiltToGravity(0, 30).x > 0);   // right side down
        CHECK(OrientationForGravity(TiltToGravity(0, 90), Orientation::Portrait, false) == Orientation::LandscapeRight);
        CHECK(OrientationForGravity(TiltToGravity(0, -90), Orientation::Portrait, false) == Orientation::LandscapeLeft);
        CHECK(OrientationForGravity(TiltToGravity(0, 180), Orientation::LandscapeLeft, false) == Orientation::LandscapeLeft);
        CHECK(OrientationForGravity(TiltToGravity(0, 180), Orientation::LandscapeLeft, true) == Orientation::PortraitUpsideDown);
        CHECK(OrientationForGravity(TiltToGravity(85, 90), Orientation::Portrait, false) == Orientation::Portrait);   // nearly flat
        CHECK(OrientationForGravity(TiltToGravity(0, 45), Orientation::Portrait, false) == Orientation::Portrait);    // between two
    }
    {   // Conditions.
        CHECK(!NetworkValues(Network::Online).enabled);
        CHECK(NetworkValues(Network::Slow).enabled && NetworkValues(Network::Slow).latencyMs >= 100);
        CHECK(NetworkValues(Network::Offline).loss == 1.0f);
        CHECK(EffectiveFpsCap(0, 30, true, true) == 30);
        CHECK(EffectiveFpsCap(20, 30, true, true) == 20);
        CHECK(EffectiveFpsCap(60, 30, true, true) == 30);
        CHECK(EffectiveFpsCap(60, 30, false, true) == 60);   // only while playing
        CHECK(EffectiveFpsCap(60, 30, true, false) == 60);   // only on a device
        CHECK(EffectiveFpsCap(0, 0, true, true) == 0);
    }
    {   // Several devices.
        const Box v{0, 0, 1200, 600};
        CHECK(SplitView(v, 1, 8).size() == 1);
        const auto two = SplitView(v, 2, 8);
        CHECK(two.size() == 2 && two[0].Right() <= two[1].x && std::fabs(two[0].w - two[1].w) < 0.01f);
        const auto four = SplitView(Box{0, 0, 600, 1200}, 4, 8);
        CHECK(four.size() == 4 && four[0].y == four[1].y && four[2].y > four[0].y);   // 2 x 2 in a tall view
        CHECK(SplitView(v, 4, 8)[3].Right() <= v.Right() + 0.01f);
        CHECK(SplitView(v, 9, 8).size() == 4 && SplitView(v, 0, 8).size() == 1);
    }
    {   // Screenshots.
        CHECK(ScreenshotName("iPhone 16 Pro", Orientation::Portrait, 2026, 11, 27, 15, 45, 2) == "iPhone_16_Pro_portrait_20261127_154502.png");
        CHECK(ScreenshotName("iPad Pro 12.9\"", Orientation::LandscapeLeft, 2026, 1, 2, 3, 4, 5) == "iPad_Pro_12_9_landscape_20260102_030405.png");
        std::vector<std::uint8_t> px(4 * 4 * 4);
        for (int i = 0; i < 16; ++i) px[(std::size_t)i * 4] = (std::uint8_t)i;
        int ow = 0, oh = 0;
        const auto c = CropRgba(px, 4, 4, 1, 1, 2, 2, ow, oh);
        CHECK(ow == 2 && oh == 2 && c.size() == 16 && c[0] == 5 && c[4] == 6 && c[8] == 9 && c[12] == 10);
        const auto e = CropRgba(px, 4, 4, 3, 3, 5, 5, ow, oh);
        CHECK(ow == 1 && oh == 1 && e.size() == 4 && e[0] == 15);
        CHECK(CropRgba(px, 4, 4, 9, 9, 2, 2, ow, oh).empty() && ow == 0);
    }
    {   // The status bar clock.
        CHECK(StatusClock(9, 41, Platform::Ios) == "9:41");
        CHECK(StatusClock(21, 5, Platform::Ios) == "9:05");
        CHECK(StatusClock(9, 41, Platform::Android) == "09:41");
        CHECK(StatusClock(0, 0, Platform::Ios) == "12:00");
    }
    {   // Settings: round trip, the custom device, the old keys.
        Settings s;
        s.device = "pixel-9"; s.orientation = Orientation::LandscapeRight; s.zoom = Zoom::Percent; s.zoomPercent = 75;
        s.safeArea = false; s.darkTheme = true; s.fpsCap = 30; s.network = Network::Slow; s.rotationLock = false;
        s.tiltPitch = 20; s.tiltRoll = -15; s.extra = {"iphone-se", "ipad-mini"}; s.battery = 42;
        s.custom.name = "My phone"; s.custom.width = 900; s.custom.cutout = Cutout::Notch;
        Settings r;
        ParseSettings(WriteSettings(s), r);
        CHECK(r.device == "pixel-9" && r.orientation == Orientation::LandscapeRight && r.zoom == Zoom::Percent);
        CHECK_NEAR(r.zoomPercent, 75, 1e-4f);
        CHECK(!r.safeArea && r.darkTheme && r.fpsCap == 30 && r.network == Network::Slow && !r.rotationLock);
        CHECK_NEAR(r.tiltPitch, 20, 1e-4f); CHECK_NEAR(r.tiltRoll, -15, 1e-4f);
        CHECK(r.extra.size() == 2 && r.extra[1] == "ipad-mini" && r.battery == 42);
        CHECK(r.custom.name == "My phone" && r.custom.width == 900 && r.custom.cutout == Cutout::Notch);
        CHECK(FindDevice("custom", &r.custom) == &r.custom);
        Settings bad;
        ParseSettings("zoom_percent=banana\nbattery=900\nextra=a,b,c,d,e\nnot_a_key=1\n", bad);
        CHECK_NEAR(bad.zoomPercent, 100, 1e-4f);
        CHECK(bad.battery == 100 && (int)bad.extra.size() == kMaxExtraDevices);
        Settings old;
        CHECK(ApplyLegacySetting(old, "gamedevice2", 7) && old.device == "iphone-se");
        CHECK(ApplyLegacySetting(old, "gamedeviceland", 1) && old.orientation == Orientation::LandscapeLeft);
        CHECK(ApplyLegacySetting(old, "gamesafearea", 0) && !old.safeArea);
        CHECK(ApplyLegacySetting(old, "gamedevice", 1) && old.device == LegacyDeviceId(3));
        CHECK(ApplyLegacySetting(old, "gamedevice2", 0) && old.device.empty());
        CHECK(!ApplyLegacySetting(old, "gamestats", 1));
        DeviceSpec c = DefaultCustomDevice();
        c.width = 5; c.ppi = 0; c.topPt = 1e6f;
        ClampCustomDevice(c);
        CHECK(c.width >= 64 && c.ppi >= 50 && c.topPt * c.scale <= c.height * 0.5f);
    }


    {   // Performance profiles: every device has memory, a refresh rate and a speed class; the cap and throttle maths.
        for (const DeviceSpec& d : Devices()) {
            CHECK(d.ramMB >= 2048 && d.ramMB <= 16384);
            CHECK(d.refreshHz == 60 || d.refreshHz == 90 || d.refreshHz == 120);
            CHECK(MemoryBudgetMB(d) == d.ramMB / 2);
        }
        const DeviceSpec& top = Dev("iphone-16-pro");
        CHECK(top.ramMB == 8192 && top.refreshHz == 120 && top.tier == Tier::High);
        CHECK(Dev("android-16x9").tier == Tier::Low && Dev("android-16x9").ramMB == 2048);
        CHECK(ThrottleFactor(Tier::High) == 1.0f && ThrottleFactor(Tier::Mid) > 1.0f && ThrottleFactor(Tier::Low) > ThrottleFactor(Tier::Mid));
        CHECK_NEAR(ThrottleSleepSeconds(0.010, 2.5f), 0.015, 1e-9);     // a 10 ms frame made 2.5 times as long
        CHECK_NEAR(ThrottleSleepSeconds(0.010, 1.6f), 0.006, 1e-9);
        CHECK(ThrottleSleepSeconds(0.010, 1.0f) == 0.0 && ThrottleSleepSeconds(-1.0, 2.0f) == 0.0);
        CHECK_NEAR(ThrottleSleepSeconds(1.0, 2.5f), 0.1, 1e-12);          // never more than maxSleep
        CHECK_NEAR(ThrottleSleepSeconds(1.0, 2.5f, 0.25), 0.25, 1e-12);
        CHECK(DeviceFpsCap(top, 30, true) == 30);                         // the user's cap wins
        CHECK(DeviceFpsCap(top, 0, true) == 120 && DeviceFpsCap(Dev("pixel-7a"), 0, true) == 90);
        CHECK(DeviceFpsCap(top, 0, false) == 0);
        CHECK(EffectiveFpsCap(0, 120, true, true) == 120);                // the editor runs free: the device's cap
        CHECK(EffectiveFpsCap(60, 120, true, true) == 60);                // the editor's lower cap stays
        CHECK(EffectiveFpsCap(144, 30, true, true) == 30);
        CHECK(EffectiveFpsCap(144, 30, false, true) == 144 && EffectiveFpsCap(144, 30, true, false) == 144);   // only while playing on a device
        CHECK(std::string(TierName(Tier::Low)) == "Low-end");
    }
    {   // Touch mapping in every turn and every zoom: the screen's corners are the game's (0, 0) and (w, h), and a point
        // goes view -> device -> view unchanged. Physical size: the screen is as many inches wide as the real phone.
        const Box view{40, 30, 900, 700};
        const DeviceSpec& d = Dev("pixel-8");
        for (int oi = 0; oi < 4; ++oi) {
            const Orientation o = (Orientation)oi;
            int w = 0, h = 0;
            ScreenPixels(d, o, w, h);
            struct Z { Zoom z; float pct; float fb; };
            const Z zooms[] = {{Zoom::Fit, 100, 1.0f}, {Zoom::Actual, 100, 1.0f}, {Zoom::Actual, 100, 2.0f}, {Zoom::Percent, 50, 1.0f},
                               {Zoom::Percent, PhysicalZoomPercent(d.ppi, 96.0f), 1.0f}, {Zoom::Percent, PhysicalZoomPercent(d.ppi, 192.0f), 2.0f}};
            for (const Z& z : zooms) {
                const Placement p = PlaceScreen(view, w, h, z.z, z.pct, z.fb, Pt{-30, 20}, FrameRoom(view));
                const Pt tl = ViewToDevice(p, Pt{p.screen.x, p.screen.y}), br = ViewToDevice(p, Pt{p.screen.Right(), p.screen.Bottom()});
                CHECK_NEAR(tl.x, 0.0f, 0.01f); CHECK_NEAR(tl.y, 0.0f, 0.01f);
                CHECK_NEAR(br.x, (float)w, 0.05f); CHECK_NEAR(br.y, (float)h, 0.05f);
                const Pt g = ViewToGame(p, Pt{p.screen.Right(), p.screen.Bottom()});
                CHECK_NEAR(g.x, p.screen.w, 0.01f); CHECK_NEAR(g.y, p.screen.h, 0.01f);
                const Pt m{p.screen.x + p.screen.w * 0.3f, p.screen.y + p.screen.h * 0.7f};
                const Pt rt = DeviceToView(p, ViewToDevice(p, m));
                CHECK_NEAR(rt.x, m.x, 0.01f); CHECK_NEAR(rt.y, m.y, 0.01f);
                if (z.z == Zoom::Actual) CHECK_NEAR(p.scale * z.fb, 1.0f, 1e-5f);   // one device pixel per display pixel
            }
            // Physical: on a 96 ppi monitor the screen's width in inches equals the phone's.
            const Placement ph = PlaceScreen(view, w, h, Zoom::Percent, PhysicalZoomPercent(d.ppi, 96.0f), 1.0f, {}, FrameRoom(view));
            CHECK_NEAR(ph.screen.w / 96.0f, (float)w / d.ppi, 1e-3f);
            const Placement ph2 = PlaceScreen(view, w, h, Zoom::Percent, PhysicalZoomPercent(d.ppi, 192.0f), 2.0f, {}, FrameRoom(view));
            CHECK_NEAR(ph2.screen.w * 2.0f / 192.0f, (float)w / d.ppi, 1e-3f);   // high-DPI: the same inches
        }
        CHECK_NEAR(PhysicalZoomPercent(400.0f, 100.0f), 25.0f, 1e-4f);
        CHECK(PhysicalZoomPercent(0.0f, 100.0f) == 100.0f && PhysicalZoomPercent(400.0f, 0.0f) == 100.0f);
        CHECK_NEAR(MonitorPpiFromLength(323.5f, kCardWidthMm), 96.0f, 0.05f);   // a bank card on a 96 ppi monitor
        CHECK(MonitorPpiFromLength(0.0f, 85.6f) == 0.0f && MonitorPpiFromLength(100.0f, 0.0f) == 0.0f);
    }
    {   // Sensors: the presets give the right gravity and the right auto-rotate turn; the gyro is the rate of the tilt's change;
        // a shake wobbles the accelerometer for its length and then stops.
        float p = 0, r = 0;
        TiltPresetAngles(TiltPreset::FlatFaceUp, p, r);
        Vec3f g = TiltToGravity(p, r);
        CHECK_NEAR(g.z, -1.0f, 1e-5f); CHECK_NEAR(g.x, 0.0f, 1e-5f);
        TiltPresetAngles(TiltPreset::Upright, p, r);
        g = TiltToGravity(p, r);
        CHECK_NEAR(g.y, -1.0f, 1e-5f);
        CHECK(OrientationForGravity(g, Orientation::LandscapeLeft, false) == Orientation::Portrait);
        TiltPresetAngles(TiltPreset::LandscapeLeft, p, r);
        CHECK(OrientationForGravity(TiltToGravity(p, r), Orientation::Portrait, false) == Orientation::LandscapeLeft);
        TiltPresetAngles(TiltPreset::LandscapeRight, p, r);
        CHECK(OrientationForGravity(TiltToGravity(p, r), Orientation::Portrait, false) == Orientation::LandscapeRight);
        TiltPresetAngles(TiltPreset::UpsideDown, p, r);
        CHECK(OrientationForGravity(TiltToGravity(p, r), Orientation::Portrait, true) == Orientation::PortraitUpsideDown);
        CHECK(OrientationForGravity(TiltToGravity(p, r), Orientation::Portrait, false) == Orientation::Portrait);   // a phone stays
        TiltPresetAngles(TiltPreset::FaceDown, p, r);
        CHECK_NEAR(TiltToGravity(p, r).z, 1.0f, 1e-5f);
        for (int i = 0; i < kTiltPresetCount; ++i) CHECK(std::string(TiltPresetName((TiltPreset)i)).size() > 3);
        MotionSim m;
        MotionFrame f = m.Update(1.0, 0.0f, 0.0f);
        CHECK(f.gyro.x == 0.0f && f.gyro.z == 0.0f);                       // the first reading has no rate yet
        f = m.Update(1.5, 45.0f, 0.0f);
        CHECK_NEAR(f.gyro.x, 3.14159265f / 4.0f / 0.5f, 1e-4f);             // 45 degrees in half a second
        f = m.Update(2.0, 45.0f, 170.0f);
        f = m.Update(2.5, 45.0f, -170.0f);                                  // the short way across 180: 20 degrees, not 340
        CHECK_NEAR(std::fabs(f.gyro.z), 20.0f * 3.14159265f / 180.0f / 0.5f, 1e-3f);
        f = m.Update(3.0, 45.0f, -170.0f);
        CHECK_NEAR(f.gyro.x, 0.0f, 1e-6f); CHECK_NEAR(f.gyro.z, 0.0f, 1e-6f);   // held still
        m.Shake(10.0, 0.8);
        CHECK(m.Shaking(10.1) && !m.Shaking(10.9));
        float most = 0.0f;
        for (int i = 0; i < 16; ++i) {
            f = m.Update(10.0 + i * 0.03, 0.0f, 0.0f);
            CHECK(f.shaking);
            most = std::max(most, std::fabs(f.accel.x));
        }
        CHECK(most > 0.8f && most <= 2.0f + 1e-4f);
        f = m.Update(11.0, 0.0f, 0.0f);
        CHECK(!f.shaking); CHECK_NEAR(f.accel.x, 0.0f, 1e-5f); CHECK_NEAR(f.accel.y, -1.0f, 1e-5f);
    }
    {   // Location.
        CHECK(LocationPresets().size() >= 6);
        for (const LocationPreset& l : LocationPresets()) CHECK(ValidLocation(l.latitude, l.longitude));
        CHECK(ValidLocation(90.0, -180.0) && !ValidLocation(90.5, 0.0) && !ValidLocation(0.0, 181.0) && !ValidLocation(std::nan(""), 0.0));
    }
    {   // Network conditions: what each sends to the net simulator, what scripts read, and how long a transfer takes.
        CHECK(!NetworkValues(Network::Online).enabled);
        CHECK(NetworkValues(Network::Slow3G).latencyMs > NetworkValues(Network::Lte).latencyMs);
        CHECK(NetworkValues(Network::Lte).latencyMs > NetworkValues(Network::Wifi).latencyMs);
        CHECK(NetworkValues(Network::Wifi).loss == 0.0f && NetworkValues(Network::Offline).loss == 1.0f);
        CHECK(TransferSeconds(Network::Online, 1e6) == 0.0);
        CHECK(TransferSeconds(Network::Offline, 10) < 0.0);
        CHECK_NEAR(TransferSeconds(Network::Slow3G, 0), 0.6, 1e-9);                         // one round trip, 2 x 300 ms
        CHECK_NEAR(TransferSeconds(Network::Slow3G, 1024.0 * 1024.0), 0.6 + 1024.0 / 50.0, 1e-6);   // plus 1 MB at 50 KB/s
        CHECK_NEAR(TransferSeconds(Network::Lte, 1500.0 * 1024.0), 0.07 + 1.0, 1e-6);
        CHECK(TransferSeconds(Network::Wifi, 1e6) < TransferSeconds(Network::Lte, 1e6));
        CHECK(TransferSeconds(Network::Slow3G, -5) == TransferSeconds(Network::Slow3G, 0));
        CHECK(std::string(NetworkReachability(Network::Offline)) == "none");
        CHECK(std::string(NetworkReachability(Network::Slow3G)) == "cellular" && std::string(NetworkReachability(Network::Lte)) == "cellular");
        CHECK(std::string(NetworkReachability(Network::Wifi)) == "wifi" && std::string(NetworkReachability(Network::Online)) == "wifi");
        CHECK(std::string(NetworkName(Network::Slow)) == "Slow 3G");   // the old name, the same condition
        Settings n;
        ParseSettings("network=1\n", n); CHECK(n.network == Network::Slow3G);
        ParseSettings("network=4\n", n); CHECK(n.network == Network::Wifi);
        ParseSettings("network=9\n", n); CHECK(n.network == Network::Wifi);   // out of range: kept
    }
    {   // The app's life: Home, Lock, a call, low memory and the volume, and the pause / resume events the game gets.
        Lifecycle l;
        std::vector<AppEvent> ev;
        auto kinds = [&](std::initializer_list<AppEvent::Kind> k) {
            if (ev.size() != k.size()) return false;
            std::size_t i = 0;
            for (AppEvent::Kind x : k) if (ev[i++].kind != x) return false;
            return true;
        };
        CHECK(l.State() == AppState::Running && !l.Paused());
        l.Home(ev);
        CHECK(kinds({AppEvent::Kind::Button, AppEvent::Kind::Pause}) && ev[0].detail == "home" && ev[1].detail == "background");
        CHECK(l.State() == AppState::Background && l.Paused());
        ev.clear(); l.Home(ev);
        CHECK(kinds({AppEvent::Kind::Button, AppEvent::Kind::Resume}) && !l.Paused());
        ev.clear(); l.Lock(ev);
        CHECK(kinds({AppEvent::Kind::Button, AppEvent::Kind::Pause}) && ev[1].detail == "locked" && l.State() == AppState::Locked);
        ev.clear(); l.Lock(ev);
        CHECK(kinds({AppEvent::Kind::Button, AppEvent::Kind::Resume}) && l.State() == AppState::Running);
        // Locked from the home screen: waking goes back to the home screen, no Resume (still paused).
        ev.clear(); l.Home(ev); ev.clear(); l.Lock(ev);
        CHECK(kinds({AppEvent::Kind::Button}) && l.State() == AppState::Locked);
        ev.clear(); l.Lock(ev);
        CHECK(kinds({AppEvent::Kind::Button}) && l.State() == AppState::Background);
        ev.clear(); l.Home(ev);
        CHECK(kinds({AppEvent::Kind::Button, AppEvent::Kind::Resume}));
        ev.clear(); l.IncomingCall(ev);
        CHECK(kinds({AppEvent::Kind::Pause}) && ev[0].detail == "call" && l.State() == AppState::InCall);
        ev.clear(); l.IncomingCall(ev);
        CHECK(ev.empty());                                               // already on a call
        ev.clear(); l.EndCall(ev);
        CHECK(kinds({AppEvent::Kind::Resume}) && !l.Paused());
        ev.clear(); l.EndCall(ev);
        CHECK(ev.empty());
        ev.clear(); l.LowMemory(ev);
        CHECK(kinds({AppEvent::Kind::LowMemory}) && l.State() == AppState::Running);
        const int v0 = l.VolumeLevel();
        ev.clear(); l.Volume(+1, ev);
        CHECK(l.VolumeLevel() == v0 + 1 && kinds({AppEvent::Kind::Button}) && ev[0].detail == "volume_up");
        for (int i = 0; i < 40; ++i) { ev.clear(); l.Volume(-1, ev); }
        CHECK(l.VolumeLevel() == 0 && ev[0].detail == "volume_down");
        for (int i = 0; i < 40; ++i) { ev.clear(); l.Volume(+1, ev); }
        CHECK(l.VolumeLevel() == Lifecycle::kVolumeSteps);
        ev.clear(); l.Home(ev); l.Reset();
        CHECK(l.State() == AppState::Running);
        CHECK(std::string(AppStateName(AppState::InCall)) == "Incoming call");
    }
    {   // The engine's device status: the events reach scripts in order; Reset drops them and the values.
        okay::device::Reset();
        CHECK(okay::device::Current().batteryLevel < 0.0f && okay::device::Current().connection == "unknown");
        okay::device::Post("on_application_pause", "true");
        okay::device::Post("on_low_memory");
        okay::device::Post("on_device_button", "volume_up");
        const auto e = okay::device::TakeEvents();
        CHECK(e.size() == 3 && e[0].name == "on_application_pause" && e[0].arg == "true" && e[1].arg.empty() && e[2].arg == "volume_up");
        CHECK(okay::device::TakeEvents().empty());
        for (int i = 0; i < 300; ++i) okay::device::Post("on_device_button", std::to_string(i));
        const auto many = okay::device::TakeEvents();
        CHECK(many.size() == 256 && many.back().arg == "299");            // nobody took them: the newest kept
        okay::device::Current().batteryLevel = 0.5f;
        okay::device::Post("on_low_memory");
        okay::device::Reset();
        CHECK(okay::device::Current().batteryLevel < 0.0f && okay::device::TakeEvents().empty());
    }
    {   // Custom devices: several, saved in the project's file, with their memory, refresh and speed class.
        Settings s;
        s.custom.name = "First";
        DeviceSpec two = DefaultCustomDevice(); two.id = CustomDeviceId(1); two.name = "Second"; two.width = 1000; two.ramMB = 3072; two.tier = Tier::Low;
        DeviceSpec three = DefaultCustomDevice(); three.id = CustomDeviceId(2); three.name = "Third"; three.refreshHz = 90; three.upsideDown = true;
        s.moreCustom = {two, three};
        s.device = "custom3";
        s.locationOn = true; s.latitude = -33.8688; s.longitude = 151.2093; s.language = "fr"; s.charging = true;
        s.matchRefresh = true; s.throttle = true; s.fingerIsMouse = false; s.monitorPpi = 110.0f; s.sidePanel = false; s.zoom = Zoom::Physical;
        Settings r;
        ParseSettings(WriteSettings(s), r);
        CHECK(r.moreCustom.size() == 2);
        CHECK(FindDevice("custom2", r) && FindDevice("custom2", r)->name == "Second" && FindDevice("custom2", r)->width == 1000);
        CHECK(FindDevice("custom2", r)->ramMB == 3072 && FindDevice("custom2", r)->tier == Tier::Low);
        CHECK(FindDevice("custom3", r) && FindDevice("custom3", r)->refreshHz == 90 && FindDevice("custom3", r)->upsideDown);
        CHECK(FindDevice("custom", r) == &r.custom && r.custom.name == "First");
        CHECK(FindDevice("pixel-8", r) == FindDevice("pixel-8") && !FindDevice("custom4", r) && !FindDevice("", r));
        CHECK(r.device == "custom3" && r.locationOn && std::fabs(r.latitude + 33.8688) < 1e-5 && std::fabs(r.longitude - 151.2093) < 1e-5);
        CHECK(r.language == "fr" && r.charging && r.matchRefresh && r.throttle && !r.fingerIsMouse && !r.sidePanel && r.zoom == Zoom::Physical);
        CHECK_NEAR(r.monitorPpi, 110.0f, 1e-4f);
        CHECK(CustomDeviceId(0) == "custom" && CustomDeviceId(3) == "custom4");
        DeviceSpec bad = DefaultCustomDevice();
        bad.id = "bogus"; bad.ramMB = 5; bad.refreshHz = 1000;
        ClampCustomDevice(bad);
        CHECK(bad.id == "custom" && bad.ramMB == 256 && bad.refreshHz == 240);
        DeviceSpec keep = DefaultCustomDevice(); keep.id = "custom5";
        ClampCustomDevice(keep);
        CHECK(keep.id == "custom5");
        Settings junk;
        ParseSettings("custom99_name=x\ncustom2_width=700\nlatitude=500\nlongitude=-74\nmonitor_ppi=0\n", junk);
        CHECK(junk.moreCustom.size() == 1 && junk.moreCustom[0].id == "custom2" && junk.moreCustom[0].width == 700);
        CHECK(std::fabs(junk.latitude - 51.5074) < 1e-6 && std::fabs(junk.longitude + 74.0) < 1e-9 && junk.monitorPpi == 0.0f);
    }
    {   // Screen recording: an AVI file with the frame count and sizes filled in, frames bottom row first in blue-green-red.
        int w = 0, h = 0;
        RecordSize(1206, 2622, 1280, w, h);
        CHECK(h <= 1280 && w % 2 == 0 && h % 2 == 0 && std::fabs((float)w / h - 1206.0f / 2622.0f) < 0.01f);
        RecordSize(300, 200, 1280, w, h);
        CHECK(w == 300 && h == 200);                                       // never scaled up
        RecordSize(301, 201, 1280, w, h);
        CHECK(w == 300 && h == 200);                                       // even sides
        std::vector<std::uint8_t> src(4 * 4 * 4);
        for (int i = 0; i < 16; ++i) { src[i * 4] = (std::uint8_t)(i * 10); src[i * 4 + 3] = 255; }
        const auto half = ResizeRgbaNearest(src, 4, 4, 2, 2);
        CHECK(half.size() == 16 && ResizeRgbaNearest(src, 4, 4, 4, 4) == src && ResizeRgbaNearest(src, 0, 4, 2, 2).empty());
        CHECK(RecordingName("iPhone 16 Pro", 2026, 11, 30, 10, 15, 0) == "iPhone_16_Pro_20261130_101500.avi");
        const std::string path = "test_device_emulator_rec.avi";
        AviWriter a;
        CHECK(!a.Open(path, 0, 2, 15));
        CHECK(a.Open(path, 3, 2, 15));
        std::vector<std::uint8_t> fr(3 * 2 * 4, 0);
        fr[0] = 10; fr[1] = 20; fr[2] = 30;                 // top-left pixel (red 10, green 20, blue 30)
        fr[(1 * 3 + 2) * 4 + 0] = 200;                      // bottom-right pixel's red
        CHECK(a.AddFrame(fr.data()) && a.AddFrame(fr.data()) && a.Frames() == 2);
        CHECK(a.Close() && !a.IsOpen());
        std::ifstream in(path, std::ios::binary);
        const std::string b((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        in.close();
        auto u32 = [&](std::size_t at) { return at + 4 <= b.size() ? (std::uint32_t)(unsigned char)b[at] | ((std::uint32_t)(unsigned char)b[at + 1] << 8) |
                                                                     ((std::uint32_t)(unsigned char)b[at + 2] << 16) | ((std::uint32_t)(unsigned char)b[at + 3] << 24) : 0u; };
        CHECK(b.compare(0, 4, "RIFF") == 0 && b.compare(8, 4, "AVI ") == 0 && b.compare(20, 4, "hdrl") == 0 && b.compare(24, 4, "avih") == 0);
        CHECK(u32(4) == b.size() - 8);
        CHECK(u32(32) == 1000000u / 15u && u32(48) == 2 && u32(56) == 1 && u32(64) == 3 && u32(68) == 2);
        CHECK(b.compare(108, 4, "vids") == 0 && u32(132) == 15 && u32(140) == 2);
        const std::size_t movi = b.find("movi");
        CHECK(movi != std::string::npos && b.compare(movi + 4, 4, "00db") == 0);
        const std::uint32_t row = 12;                        // 3 pixels x 3 bytes = 9, padded to 4
        CHECK(u32(movi + 8) == row * 2);
        const std::size_t px = movi + 12;                    // the bottom row first
        CHECK((unsigned char)b[px + 2 * 3 + 2] == 200);      // bottom-right: red is the third byte
        CHECK((unsigned char)b[px + row] == 30 && (unsigned char)b[px + row + 1] == 20 && (unsigned char)b[px + row + 2] == 10);   // top-left as B, G, R
        CHECK(u32(movi - 4) == (std::uint32_t)(b.find("idx1") - movi));   // the movi list's size
        const std::size_t idx = b.find("idx1");
        CHECK(idx != std::string::npos && u32(idx + 4) == 32 && b.compare(idx + 8, 4, "00db") == 0 && u32(idx + 16) == 4);
        CHECK(u32(idx + 32) == 4 + 8 + row * 2);              // the second frame's offset from "movi"
        std::remove(path.c_str());
    }

    {   // The simulator as a stand-in phone for the shared Mobile layer (okay/Platform/Mobile.hpp, Lifecycle.hpp, Hardware.hpp).
        namespace mo = okay::mobile;
        namespace hw = okay::hw;
        using ET = okay::platform::EventType;
        // Every device: its tier comes from Hardware's one quality pick, and its insets fit inside the screen in every turn.
        int counted = 0;
        for (const DeviceSpec& d : Devices()) {
            hw::Snapshot s;
            FillHardware(d, s);
            CHECK(hw::IsMobile(s.device.form) && s.device.model == d.name && s.memory.totalBytes > 0);
            const hw::Profile p = hw::PickProfile(s).profile;
            CHECK(p == hw::Profile::Low || p == hw::Profile::Medium || p == hw::Profile::High);
            if (d.tier == Tier::Low) CHECK(p == hw::Profile::Low);
            for (int o = 0; o < 4; ++o) {
                int w = 0, h = 0; ScreenPixels(d, (Orientation)o, w, h);
                const Insets in = SafeInsetsPx(d, (Orientation)o);
                CHECK(in.left >= 0 && in.right >= 0 && in.top >= 0 && in.bottom >= 0 && in.left + in.right < w && in.top + in.bottom < h);
            }
            ++counted;
        }
        CHECK(counted == (int)Devices().size());
        // A fast phone with 8 GB is High, the table's budget phone Low.
        const DeviceSpec* pro = FindDevice("iphone-16-pro");
        if (pro) { hw::Snapshot s; FillHardware(*pro, s); CHECK(hw::PickProfile(s).profile == hw::Profile::High && s.device.notch); }
        // Rotation: the device and the game's allow-list both decide.
        const DeviceSpec* ph = FindDevice("pixel-8");
        CHECK(ph != nullptr);
        if (ph) {
            CHECK(RotateAllowed(*ph, Orientation::LandscapeLeft, mo::kOrientSensor));
            CHECK(!RotateAllowed(*ph, Orientation::LandscapeLeft, mo::kOrientPortrait));
            CHECK(!RotateAllowed(*ph, Orientation::PortraitUpsideDown, mo::kOrientAll) || ph->upsideDown);
        }
        // The lifecycle events the buttons raise, in a phone's order.
        AppEvent pause; pause.kind = AppEvent::Kind::Pause;
        AppEvent resume; resume.kind = AppEvent::Kind::Resume;
        AppEvent low; low.kind = AppEvent::Kind::LowMemory;
        AppEvent btn; btn.kind = AppEvent::Kind::Button;
        CHECK((PlatformEventsFor(pause) == std::vector<ET>{ET::AppWillSuspend, ET::AppSuspended}));
        CHECK((PlatformEventsFor(resume) == std::vector<ET>{ET::AppWillResume, ET::AppResumed}));
        CHECK((PlatformEventsFor(low) == std::vector<ET>{ET::AppLowMemory}) && PlatformEventsFor(btn).empty());
        // The permission dialog's words.
        const PermissionPrompt ip = MakePermissionPrompt(Platform::Ios, mo::Permission::Camera, "Racer", "To scan cards");
        CHECK(ip.title == "\"Racer\" would like to access the camera" && ip.body == "To scan cards" && ip.allow == "Allow" && ip.deny == "Don't Allow");
        CHECK(MakePermissionPrompt(Platform::Ios, mo::Permission::Location, "Racer", "").body.find("no usage text") != std::string::npos);
        CHECK(GameDisplayName("Racer", "/p/CardGame") == "Racer" && GameDisplayName("MyGame", "/p/CardGame/") == "CardGame");
        CHECK(GameDisplayName("", "C:\\Games\\Kart") == "Kart" && GameDisplayName("MyGame", "").empty());
        const PermissionPrompt ap = MakePermissionPrompt(Platform::Android, mo::Permission::Microphone, "Racer", "ignored");
        CHECK(ap.title == "Allow Racer to record audio?" && ap.body.empty() && ap.allow == "While using the app" && ap.deny == "Don't allow");
        for (int i = 0; i < (int)mo::Permission::Count; ++i) CHECK(!MakePermissionPrompt(Platform::Android, (mo::Permission)i, "", "").title.empty());
        // The vibration shake: only while it plays, and fading.
        CHECK(VibrationShake(1.0, 0.5, 1.0f, 0.9) == 0.0f && VibrationShake(1.0, 0.5, 1.0f, 1.6) == 0.0f);
        float peak = 0.0f; for (int k = 0; k < 50; ++k) peak = std::max(peak, std::fabs(VibrationShake(1.0, 0.5, 1.0f, 1.0 + k * 0.01)));
        CHECK(peak > 1.0f && peak <= 4.0f);
        CHECK(VibrationShake(1.0, 0.5, 0.0f, 1.01) == 0.0f);
        CHECK(std::string(ThermalLabel(hw::ThermalState::Serious)) == "serious");
    }

    {   // The device table's eight years (2026-11-30): every device has every field, the picker is newest first per maker, search.
        int makersSeen = 0, apple = 0, google = 0, samsung = 0, others = 0;
        for (const DeviceSpec& d : Devices()) {
            CHECK(!d.maker.empty() && !d.osAtLaunch.empty());
            CHECK(d.year >= 2016 && d.year <= 2026 && d.month >= 1 && d.month <= 12);
            CHECK(d.inches >= 4.0f && d.inches <= 14.0f);
            CHECK(d.ramMB >= 2048 && d.refreshHz >= 60);
            CHECK((d.estimated & ~31u) == 0);
            if (d.maker == "Generic") CHECK(d.estimated & kEstDate);
            if (d.platform == Platform::Android && d.maker != "Generic") CHECK(d.estimated & kEstInsets);
            if (d.maker == "Apple") CHECK(d.estimated & kEstMemory);
            // the screen's density agrees with its size and pixels (within 6%: the makers round both)
            const float diag = std::sqrt((float)d.width * d.width + (float)d.height * d.height) / d.ppi;
            if (d.maker != "Generic") { CHECK(std::fabs(diag - d.inches) / d.inches < 0.06f); if (std::fabs(diag - d.inches) / d.inches >= 0.06f) std::printf("    %s: %.2f in from the pixels, %.2f listed\n", d.id.c_str(), diag, d.inches); }
            apple += d.maker == "Apple"; google += d.maker == "Google"; samsung += d.maker == "Samsung";
            others += d.maker == "OnePlus" || d.maker == "Xiaomi" || d.maker == "Motorola" || d.maker == "Nothing" || d.maker == "Sony";
        }
        CHECK(Devices().size() >= 150 && apple >= 30 && google >= 20 && samsung >= 40 && others >= 25);
        CHECK(FindDevice("iphone-17-pro") && FindDevice("pixel-3") && FindDevice("galaxy-s10") && FindDevice("galaxy-z-fold7"));
        CHECK(Dev("pixel-8").year == 2023 && Dev("pixel-8").month == 10 && Dev("pixel-8").maker == "Google");
        CHECK(EstimatedText(kEstCorner | kEstMemory) == "corner, memory" && EstimatedText(0).empty());
        const auto order = PickerOrder("");
        CHECK(order.size() == Devices().size());
        CHECK(!order.empty() && order.front()->maker == "Apple" && order.back()->maker == "Generic");
        bool sorted = true;
        for (std::size_t k = 1; k < order.size(); ++k)
            if (order[k]->maker == order[k - 1]->maker && order[k]->year * 12 + order[k]->month > order[k - 1]->year * 12 + order[k - 1]->month) sorted = false;
        CHECK(sorted);
        CHECK(order.front()->year >= 2025);   // the newest iPhone first
        const auto pixels = PickerOrder("pixel 2019");
        CHECK(!pixels.empty());
        for (const DeviceSpec* d : pixels) CHECK(d->maker == "Google" && d->year == 2019);
        CHECK(PickerOrder("SAMSUNG fold").size() >= 5 && PickerOrder("no such phone at all").empty());
    }

    {   // Layout: nothing cut short or off the panel's edge at the default panel width (340) and at UI scale 1.5. Text widths use a
        // simple model (0.56 of the font size a character; our UI font measures about 0.5 for these strings), so this checks the rules
        // the panels use (okaypanels::ComboFieldWidth, FitsOnLine), not the real glyphs; the headless editor pictures show the real ones.
        for (float scale : {1.0f, 1.5f}) {
            const float font = 15.0f * scale, padX = 8.0f * scale, padY = 4.0f * scale, spacing = 8.0f * scale, inner = 6.0f * scale;
            const float frameH = font + 2.0f * padY, panel = 340.0f * scale - 2.0f * 8.0f * scale;
            auto width = [&](const std::string& t) { return 0.56f * font * (float)t.size(); };
            struct ComboCase { std::string label; std::vector<std::string> items; };
            const std::vector<ComboCase> combos = {
                {"Safe area", {"Keep UI clear of notches and bars", "Ignore (the game handles its edges)"}},
                {"On-screen controls", {"None", "Joystick", "Joystick and buttons", "D-pad"}},
                {"Frame cap", {"30 fps", "60 fps", "Uncapped (the screen's rate)"}},
                {"Heat", {"Nominal", "Fair", "Serious (hot)", "Critical"}},
                {"Connection", {"Online (no change)", "Slow 3G", "Offline", "LTE", "WiFi"}},
                {"Language", {"(the editor's)", "pt-BR"}},
            };
            for (const ComboCase& c : combos) {
                float widest = 0.0f;
                for (const std::string& it : c.items) widest = std::max(widest, width(it));
                const float labelW = width(c.label);
                // On the Mobile page (a wide window, 760) every choice fits whole; in the side panel the field is capped to the room left.
                const float wide = okaypanels::ComboFieldWidth(widest, padX, frameH, 760.0f * scale, labelW, inner);
                CHECK(wide >= widest + 2.0f * padX + frameH - 0.01f);
                const float narrow = okaypanels::ComboFieldWidth(widest, padX, frameH, panel, labelW, inner);
                CHECK(narrow + labelW + inner <= panel + 0.01f && narrow >= 0.0f);
            }
            // The tilt presets wrap onto rows that all stay inside the panel.
            float x = 0.0f, right = 0.0f;
            int rows = 1;
            for (int i = 0; i < kTiltPresetCount; ++i) {
                const float w = width(TiltPresetName((TiltPreset)i)) + 2.0f * padX;
                if (i == 0 || !okaypanels::FitsOnLine(x, spacing, w, panel)) { if (i) ++rows; x = w; }
                else x += spacing + w;
                right = std::max(right, x);
            }
            CHECK(right <= panel + 0.5f && rows >= 2);
        }
        CHECK(okaypanels::ComboFieldWidth(100.0f, 8.0f, 20.0f, 1000.0f, 50.0f, 6.0f) == 136.0f);    // longest choice, padding, arrow
        CHECK(okaypanels::ComboFieldWidth(100.0f, 8.0f, 20.0f, 150.0f, 50.0f, 6.0f) == 94.0f);      // the room left of the label
        CHECK(okaypanels::ComboFieldWidth(100.0f, 8.0f, 20.0f, 40.0f, 50.0f, 6.0f) == 0.0f);        // never negative
        CHECK(okaypanels::ImportComboWidth(20.0f, 12.0f, 34.0f, 900.0f, 40.0f, 8.0f) == 160.0f);   // the import panel keeps its 160 floor
        CHECK(okaypanels::FitsOnLine(100.0f, 8.0f, 50.0f, 158.0f) && !okaypanels::FitsOnLine(100.0f, 8.0f, 51.0f, 158.0f));
    }

    TEST_MAIN_RESULT();
}
