// The desktop backends' small pure tables and rules (engine/src/Platform/DisplayModeMath.hpp, CursorMap.hpp,
// Win32Keys.hpp, HeldInput.hpp, UriList.hpp, TrayProtocol.hpp, engine/include/okay/Platform/WindowLogic.hpp) against the
// OkayScript port (okayscript/engine/platform/desktop.okay through desktop_c.okay, compiled with `okayscript build
// --emit obj` and linked here). Mode lines with zero, tiny and huge clocks and totals; mode lists with repeats and
// empty sizes; every cursor shape and numbers that are not one; every scan code with and without the extended flag;
// random sessions of keys and buttons held, let go, released all at once and synced; uri-lists built from pieces
// (schemes in any case, hosts, comments, CR, spaces, %-escapes good and broken, %00) and damaged; tray callbacks of
// every code and random ones, both versions, random positions; DIPs and DPI with NaN, infinities and huge values.
// Every answer: the same number or text. Our own code.
#include "c_abi.hpp"

#include "okay/Platform/WindowLogic.hpp"
#include "../../../engine/src/Platform/CursorMap.hpp"
#include "../../../engine/src/Platform/DisplayModeMath.hpp"
#include "../../../engine/src/Platform/HeldInput.hpp"
#include "../../../engine/src/Platform/TrayProtocol.hpp"
#include "../../../engine/src/Platform/UriList.hpp"
#include "../../../engine/src/Platform/Win32Keys.hpp"
#include "../../../engine/src/Platform/Win32Messages.hpp"
#include "okay/Platform/BmpWriter.hpp"

#include "compare_util.hpp"

#include <cstdint>
#include <cstdio>
#include <limits>
#include <string>
#include <vector>

extern "C" {
OKAY_C int32_t okay_platform_desktop_refresh(uint64_t dot, uint32_t h, uint32_t v, bool ds, bool il);
OKAY_C uint64_t okay_platform_desktop_current_first(const int32_t* c, uint64_t nc, const int32_t* m, uint64_t nm, uint8_t* out,
                                                    uint64_t room);
OKAY_C int32_t okay_platform_desktop_x11_cursor(int32_t s);
OKAY_C int32_t okay_platform_desktop_win32_cursor(int32_t s);
OKAY_C int32_t okay_platform_desktop_key_from_scan(int32_t scan, bool ext);
OKAY_C uint64_t okay_platform_desktop_held_new();
OKAY_C void okay_platform_desktop_held_free(uint64_t h);
OKAY_C bool okay_platform_desktop_set_key(uint64_t h, int32_t k, bool down);
OKAY_C bool okay_platform_desktop_key_down(uint64_t h, int32_t k);
OKAY_C void okay_platform_desktop_set_button(uint64_t h, int32_t b, bool down);
OKAY_C uint32_t okay_platform_desktop_buttons(uint64_t h);
OKAY_C uint32_t okay_platform_desktop_held_mods(uint64_t h);
OKAY_C bool okay_platform_desktop_any_held(uint64_t h);
OKAY_C uint64_t okay_platform_desktop_release_all(uint64_t h, const int32_t* b, uint64_t nb, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_platform_desktop_release_keys(uint64_t h, const int32_t* b, uint64_t nb, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_platform_desktop_release_buttons(uint64_t h, const int32_t* b, uint64_t nb, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_platform_desktop_sync(uint64_t h, int32_t k, bool reallyDown, const int32_t* b, uint64_t nb, uint8_t* out,
                                           uint64_t room);
OKAY_C uint64_t okay_platform_desktop_percent_decode(const uint8_t* t, uint64_t n, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_platform_desktop_uri_paths(const uint8_t* t, uint64_t n, uint8_t* out, uint64_t room);
OKAY_C int32_t okay_platform_desktop_tray_event(uint32_t code);
OKAY_C uint64_t okay_platform_desktop_tray_decode(uint64_t lParam, int32_t version, uint64_t wParam, uint8_t* out, uint64_t room);
OKAY_C bool okay_platform_desktop_taskbar_created(uint32_t msg, uint32_t reg);
OKAY_C int32_t okay_platform_desktop_tray_action(int32_t e);
OKAY_C int32_t okay_platform_desktop_dips_to_pixels(float dips, float dpi);
OKAY_C float okay_platform_desktop_ui_scale(int32_t dpi);
OKAY_C bool okay_platform_desktop_reclaim_focus(int32_t prev, int32_t now, bool mainFocus, uint32_t kb, uint32_t mouse,
                                                uint32_t main);
OKAY_C bool okay_platform_desktop_active_rate(bool a, bool b, bool c);
OKAY_C bool okay_platform_desktop_attention_flash(bool a, bool b);
OKAY_C bool okay_platform_desktop_background_window(bool a, bool b);
OKAY_C uint64_t okay_platform_desktop_click_new();
OKAY_C void okay_platform_desktop_click_free(uint64_t h);
OKAY_C int32_t okay_platform_desktop_click_down(uint64_t h, int32_t button, int32_t x, int32_t y, uint32_t t, uint32_t gap, int32_t bw,
                                                int32_t bh);
OKAY_C int32_t okay_platform_desktop_click_up(uint64_t h, int32_t button);
OKAY_C bool okay_platform_desktop_swallow_syscommand(uint64_t wParam, int64_t lParam);
OKAY_C int64_t okay_platform_desktop_menuchar_reply();
OKAY_C uint64_t okay_platform_desktop_bmp32(const uint8_t* p, uint64_t n, int32_t w, int32_t h, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_platform_desktop_bmp32_bgra(const uint8_t* p, uint64_t n, int32_t w, int32_t h, int32_t pitch, uint8_t* out,
                                                 uint64_t room);
}

namespace {

namespace pf = okay::platform;

uint64_t Clock(InputRandom& r) {
    switch (r.Below(6)) {
    case 0: return 0;
    case 1: return r.Below(1000);
    case 2: return r.Next();
    case 3: return uint64_t(r.Below(600000)) * 1000;
    default: return 25000000 + r.Below(600000000);
    }
}
uint32_t Total(InputRandom& r) {
    switch (r.Below(5)) {
    case 0: return 0;
    case 1: return r.Below(4);
    case 2: return uint32_t(r.Next());
    default: return 200 + r.Below(5000);
    }
}

std::string ModesText(const std::vector<okay::DisplayMode>& v) {
    std::string s;
    for (const auto& m : v) s += std::to_string(m.width) + " " + std::to_string(m.height) + " " + std::to_string(m.refreshHz) + ";";
    return s;
}
int ModeValue(InputRandom& r) {
    static const int kVals[] = {0, -1, 640, 800, 1024, 1280, 1920, 60, 75, 144, 2147483647, -2147483647 - 1};
    return r.Below(5) == 0 ? int(r.Next()) : kVals[r.Below(12)];
}

std::string EventsText(long long n, const std::vector<pf::Event>& evs) {
    std::string s = std::to_string(n) + ":";
    for (const pf::Event& e : evs)
        s += std::to_string(int(e.type)) + " " + std::to_string(int(e.key)) + " " + std::to_string(e.mods) + " " +
             (e.repeat ? "1" : "0") + " " + std::to_string(e.button) + " " + std::to_string(e.clicks) + ";";
    return s;
}

std::string UriPiece(InputRandom& r) {
    static const char* const kPieces[] = {"file://", "FILE://", "File://localhost", "file://localhost", "file://other",
                                          "http://x", "/", "/home/me", "/a%20b", "%2F", "%41%42", "%4", "%zz", "%00", "%",
                                          "#comment", "\r\n", "\n", " ", "\t", "\r", "name.png", "%e2%98%83", "%E2%98%83",
                                          "file:/x", "file:", "\xc3\xa9", "dir/", "..", "%0a", "%25"};
    return kPieces[r.Below(31)];
}
// Half the time lines of the usual shape: a scheme, a host, a path of pieces, a line end.
std::string UriLine(InputRandom& r) {
    static const char* const kStarts[] = {"file://", "file://localhost", "FILE://LOCALHOST", "file://host", "File://", "# x ", ""};
    static const char* const kEnds[] = {"\r\n", "\n", " \r\n", "\t\n", ""};
    std::string t = kStarts[r.Below(7)];
    const uint32_t n = r.Below(6);
    for (uint32_t i = 0; i < n; ++i) t += UriPiece(r);
    t += kEnds[r.Below(5)];
    return t;
}
std::string UriListText(InputRandom& r) {
    std::string t;
    const uint32_t n = r.Below(14);
    const bool lines = r.Below(2) == 0;
    for (uint32_t i = 0; i < n; ++i) t += lines ? UriLine(r) : UriPiece(r);
    if (r.Below(3) == 0) t = DamagedText(r, t, "/%:#\r\n f", 8, true);
    return t;
}

std::string TrayText(const pf::tray::TrayDecoded& d) {
    return std::to_string(int(d.event)) + " " + std::to_string(d.iconId) + " " + (d.hasPoint ? "1" : "0") + " " +
           std::to_string(d.x) + " " + std::to_string(d.y);
}

float OddFloat(InputRandom& r) {
    switch (r.Below(12)) {
    case 0: return std::numeric_limits<float>::quiet_NaN();
    case 1: return std::numeric_limits<float>::infinity();
    case 2: return -std::numeric_limits<float>::infinity();
    case 3: return 0.0f;
    case 4: return -0.0f;
    case 5: return 1e30f;
    case 6: return float(r.Below(5000));
    case 7: return 0.5f;
    default: return RandIn(r, -10.0f, 4000.0f);
    }
}

}  // namespace

int main() {
    InputRandom r(0x51a7f0d35c3a11ULL);

    // ---- mode lines
    {
        int bad = 0, n = 0;
        for (int i = 0; i < 200000; ++i, ++n) {
            const uint64_t dot = Clock(r);
            const uint32_t h = Total(r);
            const uint32_t v = Total(r);
            const bool ds = r.Below(4) == 0;
            const bool il = r.Below(4) == 0;
            if (!SameIntShown(pf::modemath::RefreshFromModeLine(dot, h, v, ds, il), okay_platform_desktop_refresh(dot, h, v, ds, il),
                              "refresh", i))
                ++bad;
        }
        ReportCount("mode line rates", n, bad);
    }
    // ---- mode lists
    {
        int bad = 0, n = 0, kept = 0;
        for (int i = 0; i < 30000; ++i, ++n) {
            std::vector<okay::DisplayMode> modes;
            std::vector<int32_t> flat;
            okay::DisplayMode cur;
            cur.width = ModeValue(r);
            cur.height = ModeValue(r);
            cur.refreshHz = ModeValue(r);
            const int32_t c3[3] = {cur.width, cur.height, cur.refreshHz};
            const uint32_t count = r.Below(12);
            for (uint32_t k = 0; k < count; ++k) {
                okay::DisplayMode m;
                if (!modes.empty() && r.Below(3) == 0) m = modes[r.Below(uint32_t(modes.size()))];
                else {
                    m.width = ModeValue(r);
                    m.height = ModeValue(r);
                    m.refreshHz = ModeValue(r);
                }
                modes.push_back(m);
                flat.push_back(m.width);
                flat.push_back(m.height);
                flat.push_back(m.refreshHz);
            }
            const std::vector<okay::DisplayMode> want = pf::modemath::CurrentFirst(cur, modes);
            kept += int(want.size());
            const std::string got = CBufferText([&](uint8_t* o, uint64_t room) {
                return okay_platform_desktop_current_first(c3, 3, flat.data(), flat.size(), o, room);
            });
            if (!SameTextShown(ModesText(want), got, "current first", i)) ++bad;
        }
        ReportCount("mode lists", n, bad);
        std::printf("modes kept: %d\n", kept);
    }
    // ---- cursors and scan codes
    {
        int bad = 0, n = 0;
        for (int s = -3; s < 15; ++s, ++n) {
            if (!SameIntShown(pf::X11FontCursorFor(pf::CursorShape(s)), okay_platform_desktop_x11_cursor(s), "x11 cursor", s)) ++bad;
            if (!SameIntShown(pf::Win32CursorIdFor(pf::CursorShape(s)), okay_platform_desktop_win32_cursor(s), "win32 cursor", s)) ++bad;
        }
        ReportCount("cursor shapes", n, bad);
        bad = 0;
        n = 0;
        for (int scan = -20; scan < 600; ++scan)
            for (int ext = 0; ext < 2; ++ext, ++n)
                if (!SameIntShown(int(pf::win32keys::KeyFromScan(scan, ext != 0)), okay_platform_desktop_key_from_scan(scan, ext != 0),
                                  "scan", scan))
                    ++bad;
        ReportCount("scan codes", n, bad);
    }
    // ---- keys and buttons held
    {
        int bad = 0, n = 0, released = 0;
        for (int sess = 0; sess < 3000; ++sess) {
            pf::HeldInput held;
            const uint64_t h = okay_platform_desktop_held_new();
            for (int step = 0; step < 60; ++step, ++n) {
                const int op = int(r.Below(10));
                const int key = r.Below(6) == 0 ? RandInt(r, -5, 520) : (r.Below(2) ? RandInt(r, 224, 231) : RandInt(r, 4, 30));
                const bool down = r.Below(3) != 0;
                pf::Event base;
                base.type = pf::EventType(r.Below(20));
                base.key = pf::Key(r.Below(300));
                base.mods = r.Below(64);
                base.repeat = r.Below(2) == 0;
                base.button = RandInt(r, -1, 7);
                base.clicks = RandInt(r, 0, 3);
                const int32_t b6[6] = {int32_t(base.type), int32_t(base.key), int32_t(base.mods), base.repeat ? 1 : 0, base.button,
                                       base.clicks};
                std::vector<pf::Event> evs;
                std::string want, got;
                switch (op) {
                case 0: case 1: case 2:
                    want = std::to_string(held.SetKey(pf::Key(key), down));
                    got = std::to_string(okay_platform_desktop_set_key(h, key, down));
                    break;
                case 3: {
                    const int b = RandInt(r, -1, 7);
                    held.SetButton(b, down);
                    okay_platform_desktop_set_button(h, b, down);
                    want = std::to_string(held.Buttons());
                    got = std::to_string(okay_platform_desktop_buttons(h));
                    break;
                }
                case 4:
                    want = std::to_string(held.KeyDown(pf::Key(key))) + " " + std::to_string(held.HeldMods()) + " " +
                           std::to_string(held.AnyHeld());
                    got = std::to_string(okay_platform_desktop_key_down(h, key)) + " " +
                          std::to_string(okay_platform_desktop_held_mods(h)) + " " + std::to_string(okay_platform_desktop_any_held(h));
                    break;
                case 5: {
                    const int c = held.ReleaseAll(base, evs);
                    released += c;
                    want = EventsText(c, evs);
                    got = RoomText([&](uint8_t* o, uint64_t room) { return okay_platform_desktop_release_all(h, b6, 6, o, room); });
                    break;
                }
                case 6: {
                    const int c = held.ReleaseKeys(base, evs);
                    want = EventsText(c, evs);
                    got = RoomText([&](uint8_t* o, uint64_t room) { return okay_platform_desktop_release_keys(h, b6, 6, o, room); });
                    break;
                }
                case 7: {
                    const int c = held.ReleaseButtons(base, evs);
                    want = EventsText(c, evs);
                    got = RoomText([&](uint8_t* o, uint64_t room) { return okay_platform_desktop_release_buttons(h, b6, 6, o, room); });
                    break;
                }
                default: {
                    const bool really = r.Below(3) == 0;
                    const bool c = held.Sync(pf::Key(key), really, base, evs);
                    want = EventsText(c ? 1 : 0, evs);
                    got = RoomText([&](uint8_t* o, uint64_t room) { return okay_platform_desktop_sync(h, key, really, b6, 6, o, room); });
                    break;
                }
                }
                // The release calls change the table, so each is answered within RoomText's first room (BufferText's second
                // call would see the table empty).
                if (!SameTextShown(want, got, "held", n)) ++bad;
            }
            okay_platform_desktop_held_free(h);
        }
        ReportCount("held input steps", n, bad);
        std::printf("released by ReleaseAll: %d\n", released);
    }
    // ---- uri lists
    {
        int bad = 0, n = 0, paths = 0;
        for (int i = 0; i < 60000; ++i, ++n) {
            const std::string t = UriListText(r);
            std::string dec;
            const bool ok = pf::PercentDecode(t, dec);
            const std::string got = RoomText([&](uint8_t* o, uint64_t room) {
                return okay_platform_desktop_percent_decode(CBytes(t), t.size(), o, room);
            });
            if (!SameTextShown(std::string(ok ? "1" : "0") + dec, got, "percent decode", i)) ++bad;
            std::string want;
            for (const std::string& p : pf::UriListToPaths(t)) {
                want += p + "\x1e";
                ++paths;
            }
            const std::string got2 = RoomText([&](uint8_t* o, uint64_t room) { return okay_platform_desktop_uri_paths(CBytes(t), t.size(), o, room); });
            if (!SameTextShown(want, got2, "uri paths", i)) ++bad;
        }
        ReportCount("uri lists", n, bad);
        std::printf("paths found: %d\n", paths);
        if (TimingWanted()) {
            std::string big;
            for (int i = 0; i < 2000; ++i) big += "file:///home/me/some%20folder/file" + std::to_string(i) + ".png\r\n";
            std::vector<uint8_t> room(1 << 20);
            const double c = BestSeconds([&] { for (int k = 0; k < 20; ++k) (void)pf::UriListToPaths(big); });
            const double o = BestSeconds([&] { for (int k = 0; k < 20; ++k) okay_platform_desktop_uri_paths(CBytes(big), big.size(), room.data(), room.size()); });
            TimingLine("uri list", c, o, 20.0 * double(big.size()), "byte");
        }
    }
    // ---- tray callbacks
    {
        static const unsigned kCodes[] = {0x200, 0x201, 0x202, 0x203, 0x204, 0x205, 0x206, 0x207, 0x208, 0x7B,
                                          0x400, 0x401, 0x402, 0x403, 0x404, 0x405, 0x406, 0x407, 0x408, 0};
        int bad = 0, n = 0;
        for (int i = 0; i < 200000; ++i, ++n) {
            const unsigned code = r.Below(4) == 0 ? unsigned(r.Next()) : kCodes[r.Below(20)];
            const uint64_t high = r.Below(3) == 0 ? (r.Next() << 16) : (uint64_t(r.Below(65536)) << 16);
            const uint64_t lParam = high | (code & 0xFFFFu);
            const int version = r.Below(5) == 0 ? int(r.Next()) : (r.Below(2) ? 4 : 0);
            const uint64_t wParam = r.Below(4) == 0 ? 0 : (r.Below(2) ? r.Next() : r.Below(1u << 31));
            if (!SameIntShown(int(pf::tray::TrayEventFromCode(code)), okay_platform_desktop_tray_event(code), "tray code", i)) ++bad;
            const pf::tray::TrayDecoded d = pf::tray::DecodeCallback(lParam, version, wParam);
            const std::string got = RoomText([&](uint8_t* o, uint64_t room) {
                return okay_platform_desktop_tray_decode(lParam, version, wParam, o, room);
            });
            if (!SameTextShown(TrayText(d), got, "tray decode", i)) ++bad;
            const pf::tray::TrayAction a = pf::tray::ActionFor(d.event);
            if (!SameIntShown(a.restore ? 1 : a.menu ? 2 : 0, okay_platform_desktop_tray_action(int(d.event)), "tray action", i)) ++bad;
            const unsigned msg = r.Below(3) == 0 ? 0 : r.Below(4);
            const unsigned reg = r.Below(3) == 0 ? 0 : r.Below(4);
            if (!SameIntShown(pf::tray::NeedsReAdd(msg, reg), okay_platform_desktop_taskbar_created(msg, reg), "taskbar", i)) ++bad;
        }
        ReportCount("tray callbacks", n, bad);
    }
    // ---- window rules
    {
        int bad = 0, n = 0;
        for (int i = 0; i < 200000; ++i, ++n) {
            const float dips = OddFloat(r);
            const float dpi = OddFloat(r);
            if (!SameIntShown(pf::DipsToPixels(dips, dpi), okay_platform_desktop_dips_to_pixels(dips, dpi), "dips", i)) ++bad;
            const int dpi2 = r.Below(4) == 0 ? int(r.Next()) : RandInt(r, -100, 1000);
            if (!SameBits(pf::UiScaleFromDpi(dpi2), okay_platform_desktop_ui_scale(dpi2), "ui scale", i)) ++bad;
        }
        for (int i = 0; i < 20000; ++i, ++n) {
            const int prev = RandInt(r, -1, 3);
            const int now = RandInt(r, -1, 3);
            const bool mf = r.Below(2) == 0;
            const uint32_t kb = r.Below(3);
            const uint32_t mouse = r.Below(3);
            const uint32_t mainId = r.Below(3);
            if (!SameIntShown(pf::ShouldReclaimInputFocus(prev, now, mf, kb, mouse, mainId),
                              okay_platform_desktop_reclaim_focus(prev, now, mf, kb, mouse, mainId), "reclaim", i))
                ++bad;
        }
        for (int m = 0; m < 8; ++m, ++n) {
            const bool a = m & 1, b = (m >> 1) & 1, c = (m >> 2) & 1;
            if (!SameIntShown(pf::IsActiveForFrameRate(a, b, c), okay_platform_desktop_active_rate(a, b, c), "active", m)) ++bad;
            if (!SameIntShown(pf::NeedsAttentionFlash(a, b), okay_platform_desktop_attention_flash(a, b), "flash", m)) ++bad;
            if (!SameIntShown(pf::IsBackgroundWindow(a, b), okay_platform_desktop_background_window(a, b), "background", m)) ++bad;
        }
        ReportCount("window rules", n, bad);
    }
    // ---- the window procedure's decisions (Win32Messages.hpp; step 2, design note 110)
    {
        int bad = 0, n = 0, doubles = 0;
        for (int sess = 0; sess < 4000; ++sess) {
            pf::win32msg::ClickCounter cc;
            const uint64_t h = okay_platform_desktop_click_new();
            uint32_t t = r.Below(4) == 0 ? 0xFFFFFFFFu - r.Below(3000) : r.Below(100000);
            int x = RandInt(r, -2000, 4000), y = RandInt(r, -2000, 4000);
            for (int step = 0; step < 30; ++step, ++n) {
                t += r.Below(3) == 0 ? r.Below(8000) : r.Below(600);
                if (r.Below(3) == 0) {
                    x += RandInt(r, -6, 6);
                    y += RandInt(r, -6, 6);
                } else if (r.Below(8) == 0) {
                    x = RandInt(r, -2000, 4000);
                    y = RandInt(r, -2000, 4000);
                }
                const int button = RandInt(r, 0, 3);
                static const uint32_t kGaps[] = {0, 500, 200, 5000, 5001, 0xFFFFFFFFu};
                const uint32_t gap = kGaps[r.Below(6)];
                const int bw = RandInt(r, 0, 8), bh = RandInt(r, 0, 8);
                const int c = cc.Down(button, x, y, t, gap, bw, bh);
                doubles += c >= 2;
                const int upButton = RandInt(r, 0, 3);
                const std::string want = std::to_string(c) + " " + std::to_string(cc.Up(upButton));
                const int oc = okay_platform_desktop_click_down(h, button, x, y, t, gap, bw, bh);
                const std::string got = std::to_string(oc) + " " + std::to_string(okay_platform_desktop_click_up(h, upButton));
                if (!SameTextShown(want, got, "clicks", n)) ++bad;
            }
            okay_platform_desktop_click_free(h);
        }
        for (int i = 0; i < 100000; ++i, ++n) {
            static const uint64_t kW[] = {0xF100, 0xF101, 0xF10F, 0xF110, 0xF000, 0xF060, 0x1F100};
            const uint64_t w = r.Below(3) == 0 ? r.Next() : kW[r.Below(7)];
            static const int64_t kL[] = {0, 32, 'a', 'F', -1, 0x20, 0x10020};
            const int64_t l = r.Below(4) == 0 ? int64_t(r.Next()) : kL[r.Below(7)];
            if (!SameIntShown(pf::win32msg::SwallowSysCommand(w, l), okay_platform_desktop_swallow_syscommand(w, l), "syscommand", i)) ++bad;
        }
        if (!SameIntShown(pf::win32msg::MenuCharReply(), okay_platform_desktop_menuchar_reply(), "menuchar", 0)) ++bad;
        ReportCount("window messages", n + 1, bad);
        std::printf("double clicks: %d\n", doubles);
    }
    // ---- BMP files (BmpWriter.hpp)
    {
        int bad = 0, n = 0;
        for (int i = 0; i < 3000; ++i, ++n) {
            const int w = r.Below(10) == 0 ? RandInt(r, -3, 0) : RandInt(r, 1, 40);
            const int h = r.Below(10) == 0 ? RandInt(r, -3, 0) : RandInt(r, 1, 40);
            const int pitch = (w > 0 ? w * 4 : 4) + (r.Below(3) == 0 ? RandInt(r, -4, 12) : 0);
            const size_t need = size_t(w > 0 ? w : 1) * size_t(h > 0 ? h : 1) * 4 + size_t(pitch > 0 ? pitch : 0) * size_t(h > 0 ? h : 1);
            std::string px(r.Below(25) == 0 ? 0 : need, '\0');
            for (char& c : px) c = char(r.Next() >> 56);
            const uint8_t* p = px.empty() ? nullptr : CBytes(px);
            std::vector<uint8_t> a;
            const bool ok = pf::EncodeBmp32(p, w, h, a);
            const std::string want = std::string(ok ? "1" : "0") + std::string(a.begin(), a.end());
            const std::string got = RoomText([&](uint8_t* o, uint64_t room) { return okay_platform_desktop_bmp32(p, px.size(), w, h, o, room); });
            if (!SameTextShown(want, got, "bmp32", i)) ++bad;
            std::vector<uint8_t> b;
            const bool ok2 = pf::EncodeBmp32Bgra(p, w, h, pitch, b);
            const std::string want2 = std::string(ok2 ? "1" : "0") + (ok2 ? std::string(b.begin(), b.end()) : std::string());
            const std::string got2 =
                RoomText([&](uint8_t* o, uint64_t room) { return okay_platform_desktop_bmp32_bgra(p, px.size(), w, h, pitch, o, room); });
            if (!SameTextShown(want2, got2, "bmp32 bgra", i)) ++bad;
        }
        ReportCount("bmp files", n, bad);
    }
    std::printf("%s\n", DifferTotal() == 0 ? "identical" : "DIFFERENT");
    return DifferTotal() == 0 ? 0 : 1;
}
