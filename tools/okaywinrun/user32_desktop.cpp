// okay-winrun's own user32: the desktop around a program's windows. The clipboard, monitors and display modes, the
// window under a point and a window's ancestors, flashing, icons, and raw input (no devices). All on our engine's own
// platform layer (gui.hpp), as user32.cpp is.
//
// Written from Microsoft's documentation of each function and structure: OpenClipboard / EmptyClipboard /
// SetClipboardData / GetClipboardData / CloseClipboard (the clipboard must be open; CF_TEXT 1 and CF_UNICODETEXT 13 in
// GlobalAlloc memory; ERROR_CLIPBOARD_NOT_OPEN 1418), EnumDisplayMonitors and its MONITORENUMPROC, MonitorFromPoint /
// MonitorFromWindow (MONITOR_DEFAULTTONULL 0, _TOPRIMARY 1, _TONEAREST 2), MONITORINFO / MONITORINFOEX (cbSize 40, 72 or
// 104; rcMonitor 4, rcWork 20, dwFlags 36 with MONITORINFOF_PRIMARY 1, szDevice 40), EnumDisplaySettingsW and DEVMODEW
// (dmSize 68, dmFields 72, dmPosition 76, dmBitsPerPel 168, dmPelsWidth 172, dmPelsHeight 176, dmDisplayFlags 180,
// dmDisplayFrequency 184; ENUM_CURRENT_SETTINGS -1, ENUM_REGISTRY_SETTINGS -2), WindowFromPoint, GetAncestor (GA_PARENT 1,
// GA_ROOT 2, GA_ROOTOWNER 3), FlashWindowEx and FLASHWINFO (hwnd 8, dwFlags 16; FLASHW_STOP 0, FLASHW_TIMERNOFG 0xC),
// ICONINFO (fIcon 0, hotspot 4 and 8, hbmMask 16, hbmColor 24), CreateIconIndirect / DestroyIcon, WM_SETICON, and the
// raw input functions. Offsets were checked against a MinGW program's offsetof. Our own code.
#include "files.hpp"
#include "gui.hpp"
#include "handles.hpp"
#include "text.hpp"
#include "winrun.hpp"

#include <algorithm>
#include <cstring>
#include <memory>
#include <mutex>
#include <set>
#include <string>

#define WINAPI __attribute__((ms_abi))

namespace okaywinrun {
namespace {

using BOOL = int;
using DWORD = uint32_t;
namespace P = okay::platform;

// ---- the clipboard: text through the platform's clipboard ----
constexpr uint32_t kCfText = 1, kCfUnicodeText = 13;
constexpr DWORD kErrorClipboardNotOpen = 1418;

std::mutex gClipLock;
bool gClipOpen = false;
void* gClipGiven = nullptr;  // the block GetClipboardData last handed out (the clipboard owns it, as on Windows)

// The platform's clipboard on X11 is owned by a window; Windows' clipboard needs none. When the program has no window
// on screen, a hidden 1x1 platform window of ours holds it (made once, kept for the process).
P::Backend* ClipboardBackend() {
    P::Backend* b = GuiBackend();
    if (!b) return nullptr;
    for (GuiWindow* w : LiveWindows())
        if (w->platform) return b;
    static std::unique_ptr<P::Window> holder = [b] {
        P::WindowDesc d;
        d.title = "okay-winrun clipboard";
        d.width = d.height = 1;
        d.hidden = true;
        d.resizable = false;
        return b->MakeWindow(d);
    }();
    return b;
}

BOOL WINAPI OpenClipboard(void* /*owner*/) {
    std::lock_guard<std::mutex> lock(gClipLock);
    if (gClipOpen) { SetLastErrorValue(5); return 0; }  // ERROR_ACCESS_DENIED: another caller has it open
    gClipOpen = true;
    return 1;
}
BOOL WINAPI CloseClipboard() {
    std::lock_guard<std::mutex> lock(gClipLock);
    if (!gClipOpen) { SetLastErrorValue(kErrorClipboardNotOpen); return 0; }
    gClipOpen = false;
    return 1;
}
BOOL WINAPI EmptyClipboard() {
    std::lock_guard<std::mutex> lock(gClipLock);
    if (!gClipOpen) { SetLastErrorValue(kErrorClipboardNotOpen); return 0; }
    if (P::Backend* b = ClipboardBackend()) b->SetClipboardText(std::string());
    return 1;
}
// SetClipboardData: text formats go to the platform's clipboard; the block then belongs to the clipboard (freed here).
// Other formats are not kept (only text crosses to Linux programs).
void* WINAPI SetClipboardData(uint32_t format, void* data) {
    std::lock_guard<std::mutex> lock(gClipLock);
    if (!gClipOpen) { SetLastErrorValue(kErrorClipboardNotOpen); return nullptr; }
    P::Backend* b = ClipboardBackend();
    if (!b || !data) { SetLastErrorValue(kErrorInvalidParameter); return nullptr; }
    std::string text;
    const uint64_t bytes = BlockSize(data);
    if (format == kCfUnicodeText) {
        const auto* w = static_cast<const char16_t*>(data);
        size_t n = 0;
        while (n < bytes / 2 && w[n]) ++n;
        text = Utf16ToUtf8(w, static_cast<long>(n));
    } else if (format == kCfText) {
        const auto* a = static_cast<const char*>(data);
        text.assign(a, strnlen(a, bytes));
    } else {
        SetLastErrorValue(kErrorInvalidParameter);
        return nullptr;
    }
    if (!b->SetClipboardText(text)) { SetLastErrorValue(kErrorInvalidParameter); return nullptr; }
    FreeBlock(data);
    return data;
}
void* WINAPI GetClipboardData(uint32_t format) {
    std::lock_guard<std::mutex> lock(gClipLock);
    if (!gClipOpen) { SetLastErrorValue(kErrorClipboardNotOpen); return nullptr; }
    P::Backend* b = ClipboardBackend();
    if (!b || (format != kCfUnicodeText && format != kCfText)) return nullptr;
    const std::string text = b->GetClipboardText();
    if (text.empty()) return nullptr;
    void* block;
    if (format == kCfUnicodeText) {
        const std::u16string w = Utf8ToUtf16(text);
        block = AllocBlock(0, (w.size() + 1) * 2);
        if (block) std::memcpy(block, w.c_str(), (w.size() + 1) * 2);
    } else {
        block = AllocBlock(0, text.size() + 1);
        if (block) std::memcpy(block, text.c_str(), text.size() + 1);
    }
    if (gClipGiven) FreeBlock(gClipGiven);
    gClipGiven = block;
    return block;
}

// ---- monitors: HMONITOR n+1 is the platform's display n; the device name is \\.\DISPLAYn+1 ----
uintptr_t constexpr kMonitorBase = 0x6D000;

struct Monitor {
    P::DisplayInfo info;
    int index = 0;
};
std::vector<Monitor> Monitors() {
    std::vector<Monitor> out;
    P::Backend* b = GuiBackend();
    const int n = b ? b->DisplayCount() : 0;
    for (int i = 0; i < n; ++i) {
        Monitor m;
        m.index = i;
        if (b->DisplayAt(i, m.info)) out.push_back(m);
    }
    if (out.empty()) {  // no display information: one 1920x1080 primary monitor
        Monitor m;
        m.info.w = m.info.uw = 1920;
        m.info.h = m.info.uh = 1080;
        m.info.primary = true;
        out.push_back(m);
    }
    bool anyPrimary = false;
    for (const Monitor& m : out) anyPrimary = anyPrimary || m.info.primary;
    if (!anyPrimary) out[0].info.primary = true;
    return out;
}
void* HandleOf(const Monitor& m) { return reinterpret_cast<void*>(kMonitorBase + static_cast<uintptr_t>(m.index) + 1); }
bool MonitorOf(void* h, Monitor& out) {
    for (const Monitor& m : Monitors())
        if (HandleOf(m) == h) { out = m; return true; }
    return false;
}
std::u16string DeviceName(const Monitor& m) { return u"\\\\.\\DISPLAY" + Utf8ToUtf16(std::to_string(m.index + 1)); }

// The monitor holding (x, y), else by `flags`: null, the primary, or the nearest.
void* MonitorAt(int x, int y, DWORD flags) {
    const std::vector<Monitor> all = Monitors();
    long best = -1;
    const Monitor* nearest = nullptr;
    for (const Monitor& m : all) {
        const P::DisplayInfo& d = m.info;
        if (x >= d.x && x < d.x + d.w && y >= d.y && y < d.y + d.h) return HandleOf(m);
        const long dx = x < d.x ? d.x - x : (x >= d.x + d.w ? x - (d.x + d.w - 1) : 0);
        const long dy = y < d.y ? d.y - y : (y >= d.y + d.h ? y - (d.y + d.h - 1) : 0);
        const long dist = dx * dx + dy * dy;
        if (best < 0 || dist < best) { best = dist; nearest = &m; }
    }
    if (flags == 0) return nullptr;  // MONITOR_DEFAULTTONULL
    if (flags == 2 && nearest) return HandleOf(*nearest);
    for (const Monitor& m : all)
        if (m.info.primary) return HandleOf(m);
    return HandleOf(all[0]);
}

// MonitorFromPoint takes a POINT by value: on x64 its 8 bytes come in one register (x low, y high).
void* WINAPI MonitorFromPoint(uint64_t point, DWORD flags) {
    return MonitorAt(static_cast<int32_t>(point & 0xFFFFFFFFu), static_cast<int32_t>(point >> 32), flags);
}
void* WINAPI MonitorFromWindow(void* hwnd, DWORD flags) {
    GuiWindow* w = WindowOf(hwnd);
    if (!w || !w->platform) return MonitorAt(0x7FFFFFFF, 0x7FFFFFFF, flags == 0 ? 0 : 1);
    int x = 0, y = 0, cw = 0, ch = 0;
    w->platform->GetPosition(x, y);
    w->platform->GetSize(cw, ch);
    return MonitorAt(x + cw / 2, y + ch / 2, flags);
}
void* WINAPI MonitorFromRect(const int32_t* r, DWORD flags) {
    if (!r) return MonitorAt(0, 0, flags);
    return MonitorAt((r[0] + r[2]) / 2, (r[1] + r[3]) / 2, flags);
}

void PutRect(uint8_t* at, int l, int t, int r, int b) {
    const int32_t v[4] = {l, t, r, b};
    std::memcpy(at, v, 16);
}

BOOL MonitorInfo(void* h, uint8_t* mi, bool wide) {
    if (!mi) { SetLastErrorValue(kErrorInvalidParameter); return 0; }
    DWORD size;
    std::memcpy(&size, mi, 4);
    const DWORD exSize = wide ? 104 : 72;
    if (size != 40 && size != exSize) { SetLastErrorValue(kErrorInvalidParameter); return 0; }
    Monitor m;
    if (!MonitorOf(h, m)) { SetLastErrorValue(1461); return 0; }  // ERROR_INVALID_MONITOR_HANDLE
    const P::DisplayInfo& d = m.info;
    PutRect(mi + 4, d.x, d.y, d.x + d.w, d.y + d.h);
    if (d.uw > 0 && d.uh > 0) PutRect(mi + 20, d.ux, d.uy, d.ux + d.uw, d.uy + d.uh);
    else PutRect(mi + 20, d.x, d.y, d.x + d.w, d.y + d.h);
    const DWORD flags = d.primary ? 1 : 0;
    std::memcpy(mi + 36, &flags, 4);
    if (size == exSize) {
        const std::u16string name = DeviceName(m);
        if (wide) {
            std::memset(mi + 40, 0, 64);
            std::memcpy(mi + 40, name.c_str(), std::min<size_t>(name.size(), 31) * 2);
        } else {
            std::memset(mi + 40, 0, 32);
            const std::string a = Utf16ToUtf8(name.c_str());
            std::memcpy(mi + 40, a.c_str(), std::min<size_t>(a.size(), 31));
        }
    }
    return 1;
}
BOOL WINAPI GetMonitorInfoW(void* h, uint8_t* mi) { return MonitorInfo(h, mi, true); }
BOOL WINAPI GetMonitorInfoA(void* h, uint8_t* mi) { return MonitorInfo(h, mi, false); }

using MonitorEnumProc = BOOL(WINAPI*)(void* monitor, void* hdc, int32_t* rect, int64_t data);
BOOL WINAPI EnumDisplayMonitors(void* hdc, const int32_t* clip, MonitorEnumProc proc, int64_t data) {
    if (!proc) { SetLastErrorValue(kErrorInvalidParameter); return 0; }
    for (const Monitor& m : Monitors()) {
        const P::DisplayInfo& d = m.info;
        int32_t r[4] = {d.x, d.y, d.x + d.w, d.y + d.h};
        if (clip) {  // only monitors that meet the clip rectangle, with the rectangle cut to it
            r[0] = std::max(r[0], clip[0]); r[1] = std::max(r[1], clip[1]);
            r[2] = std::min(r[2], clip[2]); r[3] = std::min(r[3], clip[3]);
            if (r[0] >= r[2] || r[1] >= r[3]) continue;
        }
        if (!proc(HandleOf(m), hdc, r, data)) break;
    }
    return 1;
}

// EnumDisplaySettingsW: mode `index` of the device (null: the primary), from the platform's mode list, at 32 bits.
BOOL WINAPI EnumDisplaySettingsW(const char16_t* device, DWORD index, uint8_t* dm) {
    if (!dm) { SetLastErrorValue(kErrorInvalidParameter); return 0; }
    const std::vector<Monitor> all = Monitors();
    const Monitor* m = nullptr;
    for (const Monitor& x : all)
        if (device ? DeviceName(x) == std::u16string(device) : x.info.primary) m = &x;
    if (!m) { SetLastErrorValue(kErrorInvalidParameter); return 0; }
    int w = m->info.w, h = m->info.h, hz = m->info.refreshHz > 0 ? m->info.refreshHz : 60;
    if (index != 0xFFFFFFFFu && index != 0xFFFFFFFEu) {  // not ENUM_CURRENT_SETTINGS / ENUM_REGISTRY_SETTINGS
        P::Backend* b = GuiBackend();
        std::vector<P::DisplayMode> modes = b ? b->DisplayModes(m->index) : std::vector<P::DisplayMode>();
        if (modes.empty()) modes.push_back(P::DisplayMode{w, h, hz});
        if (index >= modes.size()) return 0;  // past the last mode: the documented end of the list
        w = modes[index].width;
        h = modes[index].height;
        hz = modes[index].refreshHz > 0 ? modes[index].refreshHz : hz;
    }
    uint16_t size;  // the caller's dmSize: everything up to dmDisplayFrequency (188 bytes) must fit
    std::memcpy(&size, dm + 68, 2);
    if (size < 188) { SetLastErrorValue(kErrorInvalidParameter); return 0; }
    std::memset(dm, 0, std::min<size_t>(size, 220));
    const std::u16string name = DeviceName(*m);
    std::memcpy(dm, name.c_str(), std::min<size_t>(name.size(), 31) * 2);
    const uint16_t specVersion = 0x0401;
    std::memcpy(dm + 64, &specVersion, 2);
    std::memcpy(dm + 68, &size, 2);
    const DWORD fields = 0x20 | 0x40000 | 0x80000 | 0x100000 | 0x200000 | 0x400000;  // position, bpp, w, h, flags, hz
    std::memcpy(dm + 72, &fields, 4);
    const int32_t pos[2] = {m->info.x, m->info.y};
    std::memcpy(dm + 76, pos, 8);
    const DWORD bpp = 32, pw = static_cast<DWORD>(w), ph = static_cast<DWORD>(h), freq = static_cast<DWORD>(hz);
    std::memcpy(dm + 168, &bpp, 4);
    std::memcpy(dm + 172, &pw, 4);
    std::memcpy(dm + 176, &ph, 4);
    std::memcpy(dm + 184, &freq, 4);
    return 1;
}

// ---- windows on the desktop ----
// WindowFromPoint takes a POINT by value (one register). Our windows' client areas are what is on screen.
void* WINAPI WindowFromPoint(uint64_t point) {
    const int x = static_cast<int32_t>(point & 0xFFFFFFFFu), y = static_cast<int32_t>(point >> 32);
    std::vector<GuiWindow*> all = LiveWindows();
    for (auto it = all.rbegin(); it != all.rend(); ++it) {  // the newest first: it is on top
        GuiWindow* w = *it;
        if (!w->platform || !w->platform->IsVisible()) continue;
        int wx = 0, wy = 0, cw = 0, ch = 0;
        w->platform->GetPosition(wx, wy);
        w->platform->GetSize(cw, ch);
        if (x >= wx && x < wx + cw && y >= wy && y < wy + ch) return w;
    }
    return nullptr;
}
// GetAncestor: GA_PARENT gives the parent (null for a top-level window: there is no desktop window object here);
// GA_ROOT and GA_ROOTOWNER walk the parents up to the top-level window.
void* WINAPI GetAncestor(void* hwnd, uint32_t flags) {
    GuiWindow* w = WindowOf(hwnd);
    if (!w) return nullptr;
    if (flags == 1) return WindowOf(w->parent);
    if (flags != 2 && flags != 3) return nullptr;
    for (int guard = 0; guard < 64; ++guard) {
        GuiWindow* up = WindowOf(w->parent);
        if (!up) break;
        w = up;
    }
    return w;
}

// FlashWindowEx: FLASHW_STOP ends a flash; FLASHW_TIMERNOFG flashes until the window comes to the front; anything else
// asks briefly. Returns whether the window was flashing before.
BOOL WINAPI FlashWindowEx(const uint8_t* info) {
    if (!info) return 0;
    DWORD size, flags;
    void* hwnd;
    std::memcpy(&size, info, 4);
    std::memcpy(&hwnd, info + 8, 8);
    std::memcpy(&flags, info + 16, 4);
    GuiWindow* w = WindowOf(hwnd);
    if (size != 32 || !w) { SetLastErrorValue(kErrorInvalidParameter); return 0; }
    const BOOL before = w->flashing ? 1 : 0;
    P::FlashMode mode = flags == 0 ? P::FlashMode::Stop : ((flags & 0xC) == 0xC ? P::FlashMode::UntilFocused : P::FlashMode::Briefly);
    if (w->platform) w->platform->Flash(mode);
    w->flashing = mode != P::FlashMode::Stop;
    return before;
}

// ---- icons: an HICON keeps its picture as RGBA ----
struct Icon {
    int width = 0, height = 0;
    std::vector<uint8_t> rgba;
};
std::mutex gIconLock;
std::set<Icon*>& Icons() {
    static std::set<Icon*> s;
    return s;
}
bool IsIcon(void* h) {
    std::lock_guard<std::mutex> lock(gIconLock);
    return Icons().count(static_cast<Icon*>(h)) != 0;
}

// One pixel of a bitmap as RGBA: 32-bit BGRA (alpha kept), 24-bit BGR, or 1-bit (white for a set bit).
void PixelAt(const GdiBitmap& b, int x, int y, uint8_t* out) {
    const int row = b.topDown ? y : b.height - 1 - y;
    const uint8_t* p = b.bits.data() + static_cast<size_t>(row) * b.stride;
    if (b.bitsPerPixel == 32) { out[0] = p[x * 4 + 2]; out[1] = p[x * 4 + 1]; out[2] = p[x * 4]; out[3] = p[x * 4 + 3]; }
    else if (b.bitsPerPixel == 24) { out[0] = p[x * 3 + 2]; out[1] = p[x * 3 + 1]; out[2] = p[x * 3]; out[3] = 255; }
    else if (b.bitsPerPixel == 1) { const uint8_t v = (p[x / 8] >> (7 - x % 8)) & 1 ? 255 : 0; out[0] = out[1] = out[2] = v; out[3] = 255; }
    else { out[0] = out[1] = out[2] = 0; out[3] = 255; }
}

void* WINAPI CreateIconIndirect(const uint8_t* info) {
    if (!info) { SetLastErrorValue(kErrorInvalidParameter); return nullptr; }
    void *maskH, *colorH;
    std::memcpy(&maskH, info + 16, 8);
    std::memcpy(&colorH, info + 24, 8);
    const GdiBitmap* mask = BitmapOf(maskH);
    const GdiBitmap* color = BitmapOf(colorH);
    if (!mask || mask->width <= 0 || mask->height <= 0) { SetLastErrorValue(kErrorInvalidParameter); return nullptr; }
    auto* icon = new Icon;
    // With a colour bitmap the icon is its size; without one, the mask is twice as tall (AND half, then XOR half).
    icon->width = color ? color->width : mask->width;
    icon->height = color ? color->height : mask->height / 2;
    icon->rgba.assign(static_cast<size_t>(icon->width) * icon->height * 4, 0);
    bool anyAlpha = false;
    if (color && color->bitsPerPixel == 32)
        for (int y = 0; y < color->height && !anyAlpha; ++y)
            for (int x = 0; x < color->width; ++x) {
                uint8_t px[4];
                PixelAt(*color, x, y, px);
                if (px[3]) { anyAlpha = true; break; }
            }
    for (int y = 0; y < icon->height; ++y)
        for (int x = 0; x < icon->width; ++x) {
            uint8_t* out = &icon->rgba[(static_cast<size_t>(y) * icon->width + x) * 4];
            uint8_t m[4];
            PixelAt(*mask, std::min(x, mask->width - 1), std::min(y, mask->height - 1), m);
            if (color) {
                PixelAt(*color, x, y, out);
                if (!anyAlpha) out[3] = m[0] ? 0 : 255;  // no alpha channel: the AND mask says what is transparent
            } else {
                uint8_t c[4];
                PixelAt(*mask, x, std::min(y + icon->height, mask->height - 1), c);
                out[0] = out[1] = out[2] = c[0];
                out[3] = m[0] ? 0 : 255;
            }
        }
    std::lock_guard<std::mutex> lock(gIconLock);
    Icons().insert(icon);
    return icon;
}
BOOL WINAPI DestroyIcon(void* h) {
    std::lock_guard<std::mutex> lock(gIconLock);
    auto it = Icons().find(static_cast<Icon*>(h));
    if (it == Icons().end()) { SetLastErrorValue(1402); return 0; }  // ERROR_INVALID_CURSOR_HANDLE
    delete *it;
    Icons().erase(it);
    return 1;
}

// ---- raw input: no devices, so never any raw input data ----
uint32_t WINAPI GetRawInputDeviceList(void* list, uint32_t* count, uint32_t entrySize) {
    if (!count || entrySize != 16) { SetLastErrorValue(kErrorInvalidParameter); return 0xFFFFFFFFu; }
    (void)list;
    *count = 0;
    return 0;
}
uint32_t WINAPI GetRawInputDeviceInfoW(void*, uint32_t, void*, uint32_t*) {
    SetLastErrorValue(kErrorInvalidHandle);
    return 0xFFFFFFFFu;
}
uint32_t WINAPI GetRawInputData(void*, uint32_t, void*, uint32_t*, uint32_t) {
    SetLastErrorValue(kErrorInvalidHandle);
    return 0xFFFFFFFFu;
}

#define X(name) {"user32.dll", #name, reinterpret_cast<void*>(&name)}
const Export kDesktopExports[] = {
    X(OpenClipboard), X(CloseClipboard), X(EmptyClipboard), X(SetClipboardData), X(GetClipboardData),
    X(MonitorFromPoint), X(MonitorFromWindow), X(MonitorFromRect), X(GetMonitorInfoW), X(GetMonitorInfoA),
    X(EnumDisplayMonitors), X(EnumDisplaySettingsW), X(WindowFromPoint), X(GetAncestor), X(FlashWindowEx),
    X(CreateIconIndirect), X(DestroyIcon), X(GetRawInputDeviceList), X(GetRawInputDeviceInfoW), X(GetRawInputData),
};
#undef X
const RegisterExports<sizeof(kDesktopExports) / sizeof(kDesktopExports[0])> gDesktopExports(kDesktopExports);

}  // namespace

int64_t SetWindowIcon(GuiWindow* w, uint64_t which, void* icon) {
    if (!w || which > 1) return 0;
    void* before = w->icons[which];
    w->icons[which] = icon;
    if (which == 1 && w->platform && IsIcon(icon)) {
        std::lock_guard<std::mutex> lock(gIconLock);
        const Icon* i = static_cast<const Icon*>(icon);
        w->platform->SetIcon(i->rgba.data(), i->width, i->height);
    }
    return reinterpret_cast<int64_t>(before);
}

}  // namespace okaywinrun
