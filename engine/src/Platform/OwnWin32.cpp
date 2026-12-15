// okay::platform backend "own" for Windows: Win32 windows and input, WGL for OpenGL,
// the Win32 clipboard, QueryPerformanceCounter timers and XInput controllers.
//
// STATUS: COMPILES, UNTESTED. This file is only syntax-checked with MinGW on a Linux
// machine; it has never been run on Windows. Audio is in OwnWin32Audio.cpp (WASAPI, same status),
// the scan code table in Win32Keys.hpp (tested on Linux). Treat every behaviour here as a first draft.
#ifdef _WIN32
#include "Internal.hpp"
#include "Win32Keys.hpp"
#include "CursorMap.hpp"
#include "AudioPump.hpp"
#include "Win32Display.hpp"
#include "Win32Hid.hpp"
#include "Win32Icon.hpp"
#include "Win32Ime.hpp"
#include "Win32XInput.hpp"
#include "Win32PadIdentity.hpp"
#include "Win32Messages.hpp"
#include "Win32KeyMouse.hpp"
#include "DisplayModeMath.hpp"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#include <imm.h>
#include <xinput.h>
#include <cstring>
#include <deque>
#include <map>
#include <vector>

namespace okay::platform {
namespace {

// ---- GL pieces we need without GL headers' extension loader ----
constexpr int kWglContextMajor = 0x2091, kWglContextMinor = 0x2092, kWglProfileMask = 0x9126;
constexpr int kWglProfileCore = 0x1, kWglProfileCompat = 0x2;

std::string Utf8(const wchar_t* w, int n) {
    if (n <= 0) return std::string();
    const int len = WideCharToMultiByte(CP_UTF8, 0, w, n, nullptr, 0, nullptr, nullptr);
    std::string s((size_t)len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, n, &s[0], len, nullptr, nullptr);
    return s;
}
std::wstring Wide(const std::string& s) {
    if (s.empty()) return std::wstring();
    const int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)len, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], len);
    return w;
}

uint32_t CurrentMods() {
    uint32_t m = 0;
    if (GetKeyState(VK_SHIFT) & 0x8000) m |= ModShift;
    if (GetKeyState(VK_CONTROL) & 0x8000) m |= ModCtrl;
    if (GetKeyState(VK_MENU) & 0x8000) m |= ModAlt;
    if ((GetKeyState(VK_LWIN) | GetKeyState(VK_RWIN)) & 0x8000) m |= ModGui;
    if (GetKeyState(VK_CAPITAL) & 1) m |= ModCaps;
    if (GetKeyState(VK_NUMLOCK) & 1) m |= ModNum;
    return m;
}

// DPI of one monitor (effective DPI: GetDpiForMonitor in shcore.dll, Windows 8.1+, looked up at run time) and of a
// window (GetDpiForWindow, Windows 10 1607+); 96 when neither exists, so an old Windows just reads 100 percent.
int MonitorDpi(HMONITOR mon) {
    using Fn = HRESULT (WINAPI*)(HMONITOR, int, UINT*, UINT*);
    static Fn fn = [] { HMODULE m = LoadLibraryW(L"shcore.dll"); return m ? (Fn)(void*)GetProcAddress(m, "GetDpiForMonitor") : nullptr; }();
    UINT x = 0, y = 0;
    if (fn && mon && SUCCEEDED(fn(mon, 0 /* MDT_EFFECTIVE_DPI */, &x, &y)) && x) return (int)x;
    return win32disp::kBaseDpi;
}
// The system timer's resolution (timeBeginPeriod / timeEndPeriod in winmm.dll, looked up at run time). Windows rounds
// Sleep and every wait with a timeout up to its timer tick, 15.6 ms by default, so a frame limiter or a painter that
// sleeps 3 ms slept 15.6 ms and lost a display refresh. 1 ms while the backend runs (Init to Shutdown); the timer goes
// back when the process ends whatever happens.
bool SetTimerPeriod1ms(bool on) {
    using Fn = UINT (WINAPI*)(UINT);
    static HMODULE winmm = LoadLibraryW(L"winmm.dll");
    static Fn begin = winmm ? (Fn)(void*)GetProcAddress(winmm, "timeBeginPeriod") : nullptr;
    static Fn end = winmm ? (Fn)(void*)GetProcAddress(winmm, "timeEndPeriod") : nullptr;
    Fn fn = on ? begin : end;
    return fn && fn(1) == 0;   // TIMERR_NOERROR
}
// AdjustWindowRectEx for a given DPI: the title bar and the borders are thicker at 150 percent, so a client size of
// 1280x720 needs a bigger outer window there. AdjustWindowRectExForDpi exists on Windows 10 1607+ (looked up at run
// time); older systems use the plain call, which measures at the system DPI.
void AdjustRectForDpi(RECT* r, DWORD style, DWORD exStyle, int dpi) {
    typedef BOOL (WINAPI *Fn)(LPRECT, DWORD, BOOL, DWORD, UINT);
    static Fn fn = [] { HMODULE m = GetModuleHandleW(L"user32.dll"); return m ? (Fn)(void*)GetProcAddress(m, "AdjustWindowRectExForDpi") : nullptr; }();
    if (fn && fn(r, style, FALSE, exStyle, (UINT)win32disp::ValidDpi(dpi))) return;
    AdjustWindowRectEx(r, style, FALSE, exStyle);
}
int WindowDpi(HWND h) {
    using Fn = UINT (WINAPI*)(HWND);
    static Fn fn = [] { HMODULE m = GetModuleHandleW(L"user32.dll"); return m ? (Fn)(void*)GetProcAddress(m, "GetDpiForWindow") : nullptr; }();
    if (fn) { const UINT d = fn(h); if (d) return (int)d; }
    return MonitorDpi(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST));
}

// The monitor rectangle and the work area (without the task bar) of the monitor a window is on, as pure-code Rects.
bool MonitorRects(HMONITOR mon, win32disp::Rect& whole, win32disp::Rect& work) {
    MONITORINFO mi; mi.cbSize = sizeof(mi);
    if (!mon || !GetMonitorInfo(mon, &mi)) return false;
    whole = win32disp::FromLtrb(mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right, mi.rcMonitor.bottom);
    work = win32disp::FromLtrb(mi.rcWork.left, mi.rcWork.top, mi.rcWork.right, mi.rcWork.bottom);
    return true;
}

class WinBackend;
WinBackend* g_backend = nullptr;   // the window procedure has no user pointer before WM_NCCREATE

class WinWindow final : public Window {
public:
    WinWindow(WinBackend* b, HWND h) : m_b(b), m_hwnd(h) {}
    ~WinWindow() override;
    uint32_t Id() const override { return (uint32_t)(uintptr_t)m_hwnd; }
    void* NativeHandle() const override { return m_hwnd; }
    void GetSize(int& w, int& h) const override { RECT r; GetClientRect(m_hwnd, &r); w = r.right; h = r.bottom; }
    void GetPosition(int& x, int& y) const override { RECT r; GetWindowRect(m_hwnd, &r); x = r.left; y = r.top; }
    void SetTitle(const std::string& t) override { SetWindowTextW(m_hwnd, Wide(t).c_str()); }
    void SetSize(int w, int h) override {
        RECT r = {0, 0, w, h};
        AdjustRectForDpi(&r, (DWORD)GetWindowLongW(m_hwnd, GWL_STYLE), (DWORD)GetWindowLongW(m_hwnd, GWL_EXSTYLE), Dpi());
        SetWindowPos(m_hwnd, nullptr, 0, 0, r.right - r.left, r.bottom - r.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    void SetPosition(int x, int y) override {
        if (x == kCentered || y == kCentered) {
            // Centred in the work area of the monitor the window is on now (the primary one if that cannot be asked).
            RECT r; GetWindowRect(m_hwnd, &r);
            win32disp::Rect whole, work;
            if (MonitorRects(MonitorFromWindow(m_hwnd, MONITOR_DEFAULTTOPRIMARY), whole, work)) {
                const win32disp::Rect c = win32disp::CentredRect(work, r.right - r.left, r.bottom - r.top);
                if (x == kCentered) x = c.x;
                if (y == kCentered) y = c.y;
            } else {
                if (x == kCentered) x = (GetSystemMetrics(SM_CXSCREEN) - (r.right - r.left)) / 2;
                if (y == kCentered) y = (GetSystemMetrics(SM_CYSCREEN) - (r.bottom - r.top)) / 2;
            }
        }
        SetWindowPos(m_hwnd, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    void SetMinimumSize(int w, int h) override { m_minW = w; m_minH = h; }
    void Show() override { ShowWindow(m_hwnd, SW_SHOW); }
    void Hide() override { ShowWindow(m_hwnd, SW_HIDE); }
    void Raise() override { SetForegroundWindow(m_hwnd); SetFocus(m_hwnd); }
    void Minimize() override { ShowWindow(m_hwnd, SW_MINIMIZE); }
    void Restore() override { ShowWindow(m_hwnd, SW_RESTORE); }
    bool IsFullscreen() const override { return m_full; }
    void SetFullscreen(bool on) override {
        if (on == m_full) return;
        if (on) {
            m_style = GetWindowLongW(m_hwnd, GWL_STYLE);
            GetWindowRect(m_hwnd, &m_rect);
            // The whole monitor the window is mostly on (not the primary one), task bar included.
            win32disp::Rect whole, work;
            if (!MonitorRects(MonitorFromWindow(m_hwnd, MONITOR_DEFAULTTONEAREST), whole, work)) {
                whole = win32disp::Rect{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
            }
            SetWindowLongW(m_hwnd, GWL_STYLE, (LONG)((m_style & ~(WS_OVERLAPPEDWINDOW)) | WS_POPUP));
            SetWindowPos(m_hwnd, HWND_TOP, whole.x, whole.y, whole.w, whole.h, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        } else {
            SetWindowLongW(m_hwnd, GWL_STYLE, m_style);
            SetWindowPos(m_hwnd, nullptr, m_rect.left, m_rect.top, m_rect.right - m_rect.left, m_rect.bottom - m_rect.top,
                         SWP_FRAMECHANGED | SWP_NOZORDER | SWP_SHOWWINDOW);
        }
        m_full = on;
    }
    // Frame on or off after creation. Not while fullscreen: SetFullscreen(false) puts back the style it saved.
    bool SetBordered(bool on) override {
        if (m_full) return false;
        const LONG st = GetWindowLongW(m_hwnd, GWL_STYLE);
        const LONG want = on ? (LONG)((st & ~WS_POPUP) | m_frameStyle) : (LONG)((st & ~WS_OVERLAPPEDWINDOW) | WS_POPUP);
        if (want == st) return true;
        SetWindowLongW(m_hwnd, GWL_STYLE, want);
        SetWindowPos(m_hwnd, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        return true;
    }
    bool IsFocused() const override { return GetFocus() == m_hwnd; }
    // The pointer is over this window (or one of its child windows): the top-level window under the cursor is ours.
    bool HasMouseFocus() const override {
        POINT p;
        if (!GetCursorPos(&p)) return false;
        HWND under = WindowFromPoint(p);
        return under && GetAncestor(under, GA_ROOT) == m_hwnd;
    }
    bool IsMinimized() const override { return IsIconic(m_hwnd) != FALSE; }
    bool IsVisible() const override { return IsWindowVisible(m_hwnd) != FALSE || IsIconic(m_hwnd) != FALSE; }
    bool SetInputFocus() override {
        // Windows only lets the foreground program take the keyboard; our own window is asked for in both ways.
        SetForegroundWindow(m_hwnd);
        return SetFocus(m_hwnd) != nullptr || GetFocus() == m_hwnd;
    }
    void* Win32Handle() const override { return m_hwnd; }
    int Dpi() const override { return WindowDpi(m_hwnd); }
    int RefreshRateHz() const override {
        MONITORINFOEXW mi; mi.cbSize = sizeof(mi);
        if (!GetMonitorInfoW(MonitorFromWindow(m_hwnd, MONITOR_DEFAULTTONEAREST), &mi)) return 0;
        DEVMODEW dm; std::memset(&dm, 0, sizeof(dm)); dm.dmSize = sizeof(dm);
        return EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm) ? win32disp::RefreshFromDevMode((int)dm.dmDisplayFrequency) : 0;
    }
    bool Flash(FlashMode mode) override {
        const win32disp::FlashPlan p = win32disp::PlanFlash(mode);
        FLASHWINFO fi; std::memset(&fi, 0, sizeof(fi));
        fi.cbSize = sizeof(fi);
        fi.hwnd = m_hwnd;
        fi.dwFlags = p.flags;
        fi.uCount = p.count;
        FlashWindowEx(&fi);   // its result is the window's previous flash state, not success
        return true;
    }
    bool SetAlwaysOnTop(bool on) override {   // SetWindowPos (Microsoft's docs): only the z-order changes
        return SetWindowPos(m_hwnd, on ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE) != 0;
    }
    bool SetIcon(const uint8_t* rgba, int w, int h) override {
        if (!win32icon::ValidIcon(rgba, w, h)) return false;
        // A big icon (Alt+Tab, task bar) and a small one (title bar), each at the size this system asks for.
        HICON big = MakeIcon(rgba, w, h, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON));
        HICON smallIcon = MakeIcon(rgba, w, h, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON));
        if (!big || !smallIcon) { if (big) DestroyIcon(big); if (smallIcon) DestroyIcon(smallIcon); return false; }
        SendMessageW(m_hwnd, WM_SETICON, ICON_BIG, (LPARAM)big);
        SendMessageW(m_hwnd, WM_SETICON, ICON_SMALL, (LPARAM)smallIcon);
        if (m_iconBig) DestroyIcon(m_iconBig);
        if (m_iconSmall) DestroyIcon(m_iconSmall);
        m_iconBig = big; m_iconSmall = smallIcon;
        return true;
    }
    bool PresentPixels(const uint8_t* rgba, int w, int h) override {
        if (!rgba || w <= 0 || h <= 0) return false;
        RECT rc; GetClientRect(m_hwnd, &rc);
        const int cw = w < rc.right ? w : (int)rc.right, ch = h < rc.bottom ? h : (int)rc.bottom;   // what fits
        if (cw <= 0 || ch <= 0) return false;
        // 32-bit BGRX, top-down (negative height), the layout GDI takes without a palette.
        m_present.resize((size_t)cw * (size_t)ch * 4);
        for (int y = 0; y < ch; ++y) {
            const uint8_t* src = rgba + (size_t)y * (size_t)w * 4;
            uint8_t* dst = m_present.data() + (size_t)y * (size_t)cw * 4;
            for (int x = 0; x < cw; ++x, src += 4, dst += 4) { dst[0] = src[2]; dst[1] = src[1]; dst[2] = src[0]; dst[3] = 255; }
        }
        BITMAPINFO bi;
        ZeroMemory(&bi, sizeof(bi));
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = cw;
        bi.bmiHeader.biHeight = -ch;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        HDC dc = GetDC(m_hwnd);   // not m_dc: that one belongs to the GL context
        if (!dc) return false;
        const int lines = StretchDIBits(dc, 0, 0, cw, ch, 0, 0, cw, ch, m_present.data(), &bi, DIB_RGB_COLORS, SRCCOPY);
        ReleaseDC(m_hwnd, dc);
        return lines == ch;
    }

    bool CreateGLContext(const GLAttributes& a) override;
    void DestroyGLContext() override {
        if (m_rc) {
            if (wglGetCurrentContext() == m_rc) wglMakeCurrent(nullptr, nullptr);
            wglDeleteContext(m_rc);
            m_rc = nullptr;
        }
        if (m_dc) { ReleaseDC(m_hwnd, m_dc); m_dc = nullptr; }
    }
    bool MakeCurrent() override { return m_rc && wglMakeCurrent(m_dc, m_rc); }
    void* GLContextHandle() const override { return m_rc; }
    void SwapBuffers() override { if (m_dc) ::SwapBuffers(m_dc); }
    bool SetSwapInterval(int i) override {
        typedef BOOL (WINAPI *Fn)(int);
        Fn f = (Fn)(void*)wglGetProcAddress("wglSwapIntervalEXT");
        return f && f(i);
    }
    // The client rectangle is already in device pixels for a per-monitor DPI aware window (SetPerMonitorDpiAware), and for a
    // DPI-unaware process Windows scales the whole window bitmap, so the GL framebuffer is the client size either way:
    // the drawable size equals GetSize on this backend and never needs a DPI factor (use Dpi() for the UI scale).
    void GetDrawableSize(int& w, int& h) const override { GetSize(w, h); }

    static HICON MakeIcon(const uint8_t* rgba, int w, int h, int tw, int th) {
        if (tw < 1) tw = 32;
        if (th < 1) th = 32;
        std::vector<uint8_t> scaled;
        if (tw != w || th != h) { scaled = win32icon::Resize(rgba, w, h, tw, th); rgba = scaled.data(); w = tw; h = th; }
        const std::vector<uint8_t> bgra = win32icon::ToBgra(rgba, w, h);
        const std::vector<uint8_t> mask = win32icon::AndMask(rgba, w, h);
        BITMAPV5HEADER bi; ZeroMemory(&bi, sizeof(bi));
        bi.bV5Size = sizeof(bi); bi.bV5Width = w; bi.bV5Height = -h; bi.bV5Planes = 1; bi.bV5BitCount = 32;
        bi.bV5Compression = BI_BITFIELDS;
        bi.bV5RedMask = 0x00FF0000; bi.bV5GreenMask = 0x0000FF00; bi.bV5BlueMask = 0x000000FF; bi.bV5AlphaMask = 0xFF000000;
        HDC dc = GetDC(nullptr);
        void* bits = nullptr;
        HBITMAP color = CreateDIBSection(dc, reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS, &bits, nullptr, 0);
        ReleaseDC(nullptr, dc);
        if (!color || !bits) { if (color) DeleteObject(color); return nullptr; }
        std::memcpy(bits, bgra.data(), bgra.size());
        // The mask bitmap: CreateBitmap takes top-down rows padded to 16 bits, exactly what AndMask makes.
        HBITMAP msk = CreateBitmap(w, h, 1, 1, mask.data());
        ICONINFO ii; ZeroMemory(&ii, sizeof(ii));
        ii.fIcon = TRUE; ii.hbmColor = color; ii.hbmMask = msk;
        HICON ic = msk ? CreateIconIndirect(&ii) : nullptr;
        DeleteObject(color);
        if (msk) DeleteObject(msk);
        return ic;
    }

    WinBackend* m_b;
    HWND m_hwnd;
    HICON m_iconBig = nullptr, m_iconSmall = nullptr;
    win32ime::Machine m_ime;
    HDC m_dc = nullptr;
    HGLRC m_rc = nullptr;
    int m_minW = 0, m_minH = 0;
    bool m_full = false;
    LONG m_style = 0;
    LONG m_frameStyle = WS_OVERLAPPEDWINDOW;   // the bordered style (MakeWindow: resizable or not), for SetBordered(true)
    RECT m_rect = {0, 0, 0, 0};
    wchar_t m_highSurrogate = 0;
    std::vector<uint8_t> m_present;   // PresentPixels: the frame as BGRX
};

class WinPad final : public Gamepad {
public:
    WinPad(WinBackend* b, int slot, int id) : m_b(b), m_slot(slot), m_id(id) {}
    int InstanceId() const override { return m_id; }
    const char* Name() const override;
    int16_t Axis(GamepadAxis a) const override;
    bool Button(GamepadButton b) const override;
    bool Rumble(uint16_t lo, uint16_t hi, uint32_t ms) override;
    // OkayInput stage 2: who it is, from the Raw Input "IG_" device paired with this slot (Win32PadIdentity.hpp), its
    // battery (XInputGetBatteryInformation) and connection.
    uint16_t VendorId() const override;
    uint16_t ProductId() const override;
    int PowerLevel() const override;
    int Bus() const override;
private:
    WinBackend* m_b; int m_slot; int m_id;
};

class WinBackend final : public Backend {
public:
    WinBackend() { g_backend = this; QueryPerformanceFrequency(&m_freq); QueryPerformanceCounter(&m_t0); m_wakeEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr); }
    ~WinBackend() override {
        if (g_backend == this) g_backend = nullptr;
        if (m_rawWnd) DestroyWindow(m_rawWnd);
        if (m_xinput) FreeLibrary(m_xinput);
        if (m_wakeEvent) CloseHandle(m_wakeEvent);
    }
    BackendKind Kind() const override { return BackendKind::Own; }

    bool Init(const InitFlags&) override {
        if (m_inited) return true;
        WNDCLASSEXW wc; std::memset(&wc, 0, sizeof(wc));
        wc.cbSize = sizeof(wc);
        wc.style = CS_OWNDC | CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = &WinBackend::WndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorA(nullptr, IDC_ARROW);
        wc.lpszClassName = L"OkaySpacePlatformWindow";
        if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) { m_err = "RegisterClassEx failed"; return false; }
        m_inited = true;
        m_timer1ms = SetTimerPeriod1ms(true);   // Sleep / waits to the millisecond (frame limiter, idle throttle, painter pacing)
        // A hidden message-only window receives the Raw Input reports of non-XInput pads (RIDEV_INPUTSINK: also unfocused).
        m_rawWnd = CreateWindowExW(0, L"OkaySpacePlatformWindow", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (m_rawWnd) m_raw.Register(m_rawWnd);
        return true;
    }
    void Shutdown() override {
        m_pending.clear();
        if (m_timer1ms) { SetTimerPeriod1ms(false); m_timer1ms = false; }
    }
    std::string LastError() const override { return m_err; }

    uint64_t TicksMs() override { LARGE_INTEGER n; QueryPerformanceCounter(&n); return (uint64_t)((n.QuadPart - m_t0.QuadPart) * 1000 / m_freq.QuadPart); }
    uint64_t PerfCounter() override { LARGE_INTEGER n; QueryPerformanceCounter(&n); return (uint64_t)n.QuadPart; }
    uint64_t PerfFrequency() override { return (uint64_t)m_freq.QuadPart; }
    void DelayMs(uint32_t ms) override { Sleep(ms); }

    std::unique_ptr<Window> MakeWindow(const WindowDesc& d) override {
        if (!Init(InitFlags())) return nullptr;
        DWORD style = d.borderless ? WS_POPUP : (d.resizable ? WS_OVERLAPPEDWINDOW : (WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX));
        RECT r = {0, 0, d.width, d.height};
        // The frame is measured for the DPI of the monitor the window will open on (the one holding the requested
        // position, the one under the mouse pointer when centred). The client size stays d.width x d.height device pixels.
        {
            POINT at = {d.x == kCentered ? 0 : d.x, d.y == kCentered ? 0 : d.y};
            if (d.x == kCentered || d.y == kCentered) { POINT cp; if (GetCursorPos(&cp)) at = cp; }   // centred: opens on the display under the pointer
            AdjustRectForDpi(&r, style, 0, MonitorDpi(MonitorFromPoint(at, MONITOR_DEFAULTTOPRIMARY)));
        }
        int x = d.x, y = d.y;
        const int ww = r.right - r.left, wh = r.bottom - r.top;
        if (x == kCentered || y == kCentered) {
            // Centred in the work area of the display under the mouse pointer (the primary one when there is no pointer).
            const std::vector<DisplayInfo> disp = ListDisplays();
            POINT pt; const bool havePt = GetCursorPos(&pt) != 0;
            const int di = win32disp::DisplayForNewWindow(disp, havePt, pt.x, pt.y);
            if (di >= 0) {
                const win32disp::Rect c = win32disp::CentredRect(win32disp::WorkArea(disp[(size_t)di]), ww, wh);
                if (x == kCentered) x = c.x;
                if (y == kCentered) y = c.y;
            } else {
                if (x == kCentered) x = (GetSystemMetrics(SM_CXSCREEN) - ww) / 2;
                if (y == kCentered) y = (GetSystemMetrics(SM_CYSCREEN) - wh) / 2;
            }
        }
        HWND h = CreateWindowExW(0, L"OkaySpacePlatformWindow", Wide(d.title).c_str(), style, x, y, ww, wh,
                                 nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!h) { m_err = "CreateWindowEx failed"; return nullptr; }
        DragAcceptFiles(h, TRUE);
        auto* w = new WinWindow(this, h);
        w->m_frameStyle = (LONG)(d.resizable ? WS_OVERLAPPEDWINDOW : (WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX));
        m_wins[h] = w;
        if (!d.hidden) ShowWindow(h, d.maximized && d.resizable && !d.fullscreen ? SW_SHOWMAXIMIZED : SW_SHOW);
        if (d.fullscreen) w->SetFullscreen(true);
        return std::unique_ptr<Window>(w);
    }
    void Unregister(HWND h) { m_wins.erase(h); }

    void PumpEvents() override { PumpMessages(); }
    // The idle wait: MsgWaitForMultipleObjectsEx returns when a message arrives for this thread (input, paint, size, focus,
    // a timer) or when WakeWait sets the auto-reset event. MWMO_INPUTAVAILABLE also counts input that an earlier peek saw but
    // left queued. XInput pads are polled, not signalled, so a pad does not wake the wait (the throttle's frame rate polls it).
    bool WaitEvents(uint32_t timeoutMs) override {
        PumpMessages();
        if (TakeWake() || !m_pending.empty()) return true;
        if (!m_wakeEvent) return Backend::WaitEvents(timeoutMs);
        const uint64_t t0 = TicksMs();
        for (;;) {
            const uint64_t spent = TicksMs() - t0;
            if (spent >= timeoutMs) return false;
            const DWORD r = MsgWaitForMultipleObjectsEx(1, &m_wakeEvent, (DWORD)(timeoutMs - spent), QS_ALLINPUT, MWMO_INPUTAVAILABLE);
            PumpMessages();
            if (TakeWake() || !m_pending.empty()) return true;
            if (r == WAIT_TIMEOUT || r == WAIT_FAILED) return false;
            // A message that made no event (a timer, a non-client message): wait out the rest.
        }
    }
    void WakeWait() override { NoteWake(); if (m_wakeEvent) SetEvent(m_wakeEvent); }
    bool HasPendingEvents() override { return !m_pending.empty(); }   // the window procedures put what PumpMessages read there
    bool PushEvent(const Event& e) override {
        if (e.type == EventType::NoEvent || e.type == EventType::Other) return false;
        m_pending.push_back(e);
        return true;
    }
    void PumpMessages() {   // the window procedures put what they translate into m_pending
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) { Event e; e.type = EventType::Quit; m_pending.push_back(e); continue; }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    bool PollEvent(Event& out) override {
        PumpMessages();
        ServiceXInput();
        own::RawPads::Change ch;
        while (m_raw.PopChange(ch)) {
            Event e; e.timestampMs = (uint32_t)TicksMs();
            if (ch.added) { e.type = EventType::GamepadAdded; e.deviceId = XInputCount() + ch.index; }
            else { e.type = EventType::GamepadRemoved; e.deviceId = ch.instanceId; }
            m_pending.push_back(e);
        }
        if (m_pending.empty()) return false;
        out = std::move(m_pending.front());
        m_pending.pop_front();
        return true;
    }
    void* GLProcAddress(const char* n) override {
        void* p = (void*)wglGetProcAddress(n);
        if (!p || p == (void*)1 || p == (void*)2 || p == (void*)3 || p == (void*)-1) {
            static HMODULE gl = LoadLibraryA("opengl32.dll");
            p = gl ? (void*)(void*)GetProcAddress(gl, n) : nullptr;
        }
        return p;
    }
    void ReleaseCurrent() override { wglMakeCurrent(nullptr, nullptr); }
    // WGL: wglGetCurrentContext / wglGetCurrentDC on this thread, and wglMakeCurrent to put them back (null releases).
    GLCurrent CurrentGL() override {
        GLCurrent c;
        c.context = (void*)wglGetCurrentContext();
        c.window = c.context ? (void*)wglGetCurrentDC() : nullptr;
        return c;
    }
    bool RestoreGL(const GLCurrent& s) override {
        if (!s.context) return wglMakeCurrent(nullptr, nullptr) != FALSE;
        return wglMakeCurrent((HDC)s.window, (HGLRC)s.context) != FALSE;
    }

    void StartTextInput() override { m_text = true; }
    void StopTextInput() override { m_text = false; }
    // Held keys from our own windows' key messages (HeldInput, filled in WndProc and emptied when the focus leaves us). It used
    // to be GetAsyncKeyState, which reads the keyboard whichever program has the focus: a player in the background walked
    // when W was typed into another window, and only 15 named keys plus letters, digits and F-keys were known at all.
    bool IsKeyDown(Key k) override { return m_held.KeyDown(k); }
    // The key that types `c` on the current layout: VkKeyScanW gives the virtual key, MapVirtualKeyW its scan code, and the
    // scan code table our Key (so AZERTY's W is the key labelled W, as on X11). Cached per keyboard layout (HKL).
    Key KeyForChar(char c) override {
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == ' ')) return Key::Unknown;
        HKL layout = GetKeyboardLayout(0);
        if (layout != m_charLayout) {
            m_charLayout = layout;
            for (int i = 0; i < 128; ++i) {
                m_charKeys[i] = Key::Unknown;
                const SHORT r = VkKeyScanExW((WCHAR)i, layout);
                if (r == -1 || (r & 0xFF) == 0xFF) continue;
                const UINT vsc = MapVirtualKeyExW((UINT)(r & 0xFF), 4 /* MAPVK_VK_TO_VSC_EX */, layout);
                int scan = 0; bool ext = false;
                win32kbm::ScanOf(0, vsc, scan, ext);
                m_charKeys[i] = win32keys::KeyFromScan(scan, ext);
            }
        }
        return m_charKeys[(unsigned char)c & 0x7F];
    }
    uint32_t KeyboardFocusWindowId() override {
        HWND f = GetFocus();   // only ever one of this thread's windows
        return f && m_wins.count(GetAncestor(f, GA_ROOT)) ? (uint32_t)(uintptr_t)GetAncestor(f, GA_ROOT) : 0;
    }
    uint32_t MouseFocusWindowId() override {
        POINT p;
        if (!GetCursorPos(&p)) return 0;
        HWND under = WindowFromPoint(p);
        HWND top = under ? GetAncestor(under, GA_ROOT) : nullptr;
        return top && m_wins.count(top) ? (uint32_t)(uintptr_t)top : 0;
    }
    void* NativeHandleFromId(uint32_t id) override {
        for (auto& kv : m_wins) if ((uint32_t)(uintptr_t)kv.first == id) return kv.first;   // the id is the handle's low 32 bits
        return nullptr;
    }
    // Shift, Ctrl, Alt and Windows from the held table (nothing is held while another program has the focus); the Caps and
    // Num Lock toggles from GetKeyState.
    uint32_t ModState() override {
        uint32_t m = m_held.HeldMods();
        if (GetKeyState(VK_CAPITAL) & 1) m |= ModCaps;
        if (GetKeyState(VK_NUMLOCK) & 1) m |= ModNum;
        return m;
    }
    // The pointer in client pixels of our focused window (else the window the mouse last moved over, else the first one),
    // and the buttons held from our windows' button messages: all five, and none after the focus or the capture left us.
    // (It was GetAsyncKeyState for three buttons, so a click in another program clicked in the game, and the position was
    // measured from whatever program was in front.)
    uint32_t MouseState(int* x, int* y) override {
        POINT p = {0, 0}; GetCursorPos(&p);
        HWND target = OurForeground();
        if (!target && m_mouseWnd && m_wins.count(m_mouseWnd)) target = m_mouseWnd;
        if (!target && !m_wins.empty()) target = m_wins.begin()->first;
        if (target) ScreenToClient(target, &p);
        if (x) *x = p.x;
        if (y) *y = p.y;
        return m_held.Buttons();
    }
    bool GlobalMouseState(int* x, int* y, uint32_t* buttons) override {
        POINT p;
        if (!GetCursorPos(&p)) { if (x) *x = 0; if (y) *y = 0; if (buttons) *buttons = 0; return false; }
        if (x) *x = p.x;
        if (y) *y = p.y;
        if (buttons) {
            uint32_t m = 0;
            if (GetAsyncKeyState(VK_LBUTTON) & 0x8000) m |= MouseMask(MouseLeft);
            if (GetAsyncKeyState(VK_MBUTTON) & 0x8000) m |= MouseMask(MouseMiddle);
            if (GetAsyncKeyState(VK_RBUTTON) & 0x8000) m |= MouseMask(MouseRight);
            *buttons = m;
        }
        return true;
    }
    bool SetNativeMessageHook(NativeMessageHook hook, void* user) override { m_msgHook = hook; m_msgHookUser = user; return true; }
    bool IsRelativeMouse() override { return m_relative; }
    bool SetRelativeMouse(bool on) override {
        // Win32's ShowCursor keeps a display counter, so only touch it when the mode really changes: a second
        // SetRelativeMouse(true) used to hide the pointer one level deeper, and one SetRelativeMouse(false) could
        // no longer bring it back (the pointer stayed hidden after Play > Stop in the editor).
        if (on == m_relative) { if (on) CenterCursor(); return true; }
        m_relative = on;
        if (on) { ::ShowCursor(FALSE); CenterCursor(); } else { ::ShowCursor(TRUE); ClipCursor(nullptr); }
        return true;
    }
    bool IsCursorShown() override { return m_cursorShown; }
    uint32_t RelativeMouseState(int* dx, int* dy) override {
        if (dx) *dx = m_relAccX;
        if (dy) *dy = m_relAccY;
        m_relAccX = m_relAccY = 0;
        return MouseState(nullptr, nullptr);
    }
    bool SupportsRelativeMouseState() override { return true; }
    int DisplayCount() override { return (int)ListDisplays().size(); }
    bool DisplayAt(int i, DisplayInfo& o) override {
        const std::vector<DisplayInfo> v = ListDisplays();
        if (i < 0 || i >= (int)v.size()) return false;
        o = v[(size_t)i];
        return true;
    }
    // Every mode EnumDisplaySettingsW lists for the display's device (24 or 32 bits per pixel), the current one first.
    // Listing only: SetFullscreenMode is not implemented here (a fullscreen choice covers the display at its desktop mode).
    std::vector<DisplayMode> DisplayModes(int i) override {
        const std::vector<DisplayInfo> v = ListDisplays();
        if (i < 0 || i >= (int)v.size()) return {};
        const std::wstring dev = Wide(v[(size_t)i].name);
        DEVMODEW dm; std::memset(&dm, 0, sizeof(dm)); dm.dmSize = sizeof(dm);
        DisplayMode cur{v[(size_t)i].w, v[(size_t)i].h, v[(size_t)i].refreshHz};
        std::vector<DisplayMode> all;
        for (DWORD k = 0; EnumDisplaySettingsW(dev.c_str(), k, &dm); ++k) {
            if (dm.dmBitsPerPel != 0 && dm.dmBitsPerPel < 24) continue;
            all.push_back({(int)dm.dmPelsWidth, (int)dm.dmPelsHeight, win32disp::RefreshFromDevMode((int)dm.dmDisplayFrequency)});
            std::memset(&dm, 0, sizeof(dm)); dm.dmSize = sizeof(dm);
        }
        return modemath::CurrentFirst(cur, all);
    }
    void SetTextInputRect(int x, int y, int w, int h) override {
        m_imeRect = {x, y, x + (w > 0 ? w : 0), y + (h > 0 ? h : 0)};
        m_imeRectSet = true;
        if (HWND f = GetFocus()) ApplyImeRect(f);
    }
    bool SetPerMonitorDpiAware() override {
        using SetCtx = BOOL (WINAPI*)(HANDLE);
        HMODULE u = GetModuleHandleW(L"user32.dll");
        SetCtx f = u ? (SetCtx)(void*)GetProcAddress(u, "SetProcessDpiAwarenessContext") : nullptr;
        return f && f((HANDLE)-4) != FALSE;   // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
    }
    bool ShowErrorBox(const std::string& title, const std::string& text, Window* parent) override {
        return MessageBoxW(parent ? (HWND)parent->NativeHandle() : nullptr, Wide(text).c_str(), Wide(title).c_str(),
                           MB_OK | MB_ICONERROR) != 0;
    }
    // The pointer's shape: a stock Windows cursor (ids in CursorMap.hpp), applied at once and again on every WM_SETCURSOR.
    bool SetCursorShape(CursorShape shape) override {
        const int id = Win32CursorIdFor(shape);
        if (id < 0) return false;
        HCURSOR c = LoadCursorW(nullptr, MAKEINTRESOURCEW(id));
        if (!c) return false;
        m_shapeCursor = c;
        if (m_cursorShown && !m_relative) SetCursor(c);
        return true;
    }
    void ShowCursor(bool show) override { if (show != m_cursorShown) { m_cursorShown = show; ::ShowCursor(show ? TRUE : FALSE); } }
    void WarpMouse(Window* w, int x, int y) override {
        HWND h = w ? (HWND)w->NativeHandle() : GetForegroundWindow();
        POINT p = {x, y};
        if (h) ClientToScreen(h, &p);
        SetCursorPos(p.x, p.y);
    }

    // Before Init the clipboard is not touched (as on X11, where it needs the display): headless tests that never start
    // the window system keep their copy and paste inside OkayUI instead of racing on the desktop's clipboard.
    bool SetClipboardText(const std::string& t) override {
        if (!m_inited || !OpenClipboard(nullptr)) return false;
        EmptyClipboard();
        const std::wstring w = Wide(t);
        HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, (w.size() + 1) * sizeof(wchar_t));
        if (!g) { CloseClipboard(); return false; }
        void* p = GlobalLock(g);
        std::memcpy(p, w.c_str(), (w.size() + 1) * sizeof(wchar_t));
        GlobalUnlock(g);
        const bool ok = SetClipboardData(CF_UNICODETEXT, g) != nullptr;
        if (!ok) GlobalFree(g);
        CloseClipboard();
        return ok;
    }
    // The Mouse settings' double-click speed (user32's GetDoubleClickTime, milliseconds; 500 by default, 200 to 5000 allowed there).
    double DoubleClickSeconds() override {
        const UINT ms = GetDoubleClickTime();
        return (ms >= 50 && ms <= 10000) ? ms / 1000.0 : 0.5;
    }
    std::string GetClipboardText() override {
        std::string out;
        if (!m_inited || !OpenClipboard(nullptr)) return out;
        if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
            if (const wchar_t* w = (const wchar_t*)GlobalLock(h)) { out = Utf8(w, (int)wcslen(w)); GlobalUnlock(h); }
        }
        CloseClipboard();
        return out;
    }

    // Audio: WASAPI shared mode (OwnWin32Audio.cpp).
    std::unique_ptr<AudioDevice> OpenAudio(const AudioSpec& want, bool capture, const char* device, AudioSpec* got) override {
        std::string err;
        auto d = NullAudioRequested() ? OpenNullAudio(want, capture, got, err) : own::OpenWasapi(want, capture, device, got, err);
        if (!d) m_err = err;
        return d;
    }
    int AudioDeviceCount(bool capture) override { return NullAudioRequested() ? 1 : own::WasapiDeviceCount(capture); }
    std::string AudioDeviceName(int index, bool capture) override {
        if (NullAudioRequested()) return index == 0 ? "null" : "";
        return own::WasapiDeviceName(index, capture);
    }

    // Controllers: XInput, four slots, loaded on first use.
    // Indices: the connected XInput slots first, then the other HID pads found through Raw Input.
    // Which slots are connected is kept by m_xslots (Win32XInput.hpp): connected slots are asked on every scan, empty ones
    // once a second or after WM_DEVICECHANGE, and the differences become GamepadAdded / GamepadRemoved events.
    void ScanXInput() {
        if (!LoadXInput()) return;
        const uint64_t now = TicksMs();
        const unsigned ask = m_xslots.SlotsToAsk(now);
        unsigned answered = 0;
        for (int i = 0; i < win32xi::kSlots; ++i)
            if ((ask >> i) & 1u) { XINPUT_STATE s; if (m_getState((DWORD)i, &s) == ERROR_SUCCESS) answered |= 1u << i; }
        m_xslots.Update(ask, answered, now);
    }
    void ServiceXInput() {
        ScanXInput();
        PairXInputDevices();
        win32xi::SlotChange c;
        while (m_xslots.PopChange(c)) {
            Event e; e.timestampMs = (uint32_t)TicksMs();
            if (c.added) { m_xmatch.SlotConnected(c.slot, TicksMs()); m_xinfo[c.slot] = XSlotInfo(); }
            else { m_xmatch.SlotDisconnected(c.slot); m_xinfo[c.slot] = XSlotInfo(); }
            if (c.added) { e.type = EventType::GamepadAdded; e.deviceId = m_xslots.IndexOfSlot(c.slot); if (e.deviceId < 0) continue; }
            else { e.type = EventType::GamepadRemoved; e.deviceId = c.instanceId; m_rumble.Forget(c.slot); }
            m_pending.push_back(e);
        }
        const unsigned stop = m_rumble.Expired(TicksMs());   // a Rumble(..., ms) whose time is over
        for (int i = 0; i < win32xi::kSlots; ++i) if ((stop >> i) & 1u) XVibrateRaw(i, 0, 0);
    }
    int XInputCount() {
        if (!m_xslots.Scanned()) ScanXInput();
        return m_xslots.Count();
    }
    // ---- OkayInput stage 2: identity, battery and connection of the XInput slots ----
    // The "IG_" devices Raw Input lists go to the pairing (Win32PadIdentity.hpp). Slots connected before the first scan
    // (pads plugged in at start) are told to it here too, in slot order.
    void PairXInputDevices() {
        own::RawPads::XDeviceChange x;
        while (m_raw.PopXInputDevice(x)) {
            if (x.added) m_xmatch.DeviceArrived(x.key, x.vid, x.pid, x.bus, x.name, x.path, TicksMs());
            else m_xmatch.DeviceLeft(x.key);
        }
        if (m_xslots.Scanned() && !m_xstartPaired) {
            m_xstartPaired = true;
            for (int s = 0; s < win32xi::kSlots; ++s) if (m_xslots.Connected(s)) m_xmatch.SlotConnected(s, TicksMs());
        }
    }
    struct XSlotInfo { uint64_t readAt = 0; bool read = false; int power = -1; bool wireless = false; unsigned subType = 0; std::string name; };
    /// The slot's battery and capabilities, read again at most every 5 seconds (asking XInput for them is not free), and its
    /// name from the paired device (which can arrive a moment after the slot connects).
    const XSlotInfo& XInfo(int slot) {
        static const XSlotInfo kNone;
        if (slot < 0 || slot >= win32xi::kSlots) return kNone;
        PairXInputDevices();
        XSlotInfo& i = m_xinfo[slot];
        const uint64_t now = TicksMs();
        if (!i.read || now - i.readAt >= 5000) {
            i.read = true; i.readAt = now;
            if (LoadXInput() && m_getCaps) {
                XINPUT_CAPABILITIES caps; std::memset(&caps, 0, sizeof(caps));
                if (m_getCaps((DWORD)slot, 0, &caps) == ERROR_SUCCESS) { i.wireless = (caps.Flags & XINPUT_CAPS_WIRELESS) != 0; i.subType = caps.SubType; }
            }
            if (LoadXInput() && m_getBattery) {
                XINPUT_BATTERY_INFORMATION bi; std::memset(&bi, 0, sizeof(bi));
                if (m_getBattery((DWORD)slot, BATTERY_DEVTYPE_GAMEPAD, &bi) == ERROR_SUCCESS) i.power = win32pad::PowerFromXInputBattery(bi.BatteryType, bi.BatteryLevel);
            }
        }
        const win32pad::XIdentity id = m_xmatch.Identity(slot);
        const char* kind = win32pad::XInputSubTypeName(i.subType);
        if (!id.name.empty()) i.name = id.name;
        else if (*kind) i.name = std::string("XInput ") + kind;
        else i.name = "Xbox controller";   // no product string: the classifier names it from the ids (or this)
        return i;
    }
    win32pad::XIdentity XIdentityOf(int slot) { PairXInputDevices(); return m_xmatch.Identity(slot); }
    int XBus(int slot) { const XSlotInfo& i = XInfo(slot); return win32pad::XInputBus(XIdentityOf(slot).bus, i.wireless, i.power); }
    int GamepadDeviceCount() override { return XInputCount() + m_raw.Count(); }
    bool IsGamepad(int i) override { return i >= 0 && i < GamepadDeviceCount(); }
    std::unique_ptr<Gamepad> OpenGamepad(int i) override {
        const int slot = SlotOfIndex(i);
        if (slot >= 0) return std::unique_ptr<Gamepad>(new WinPad(this, slot, 1 + slot));
        return i >= XInputCount() ? m_raw.Open(i - XInputCount()) : nullptr;
    }
    bool XState(int slot, XINPUT_STATE& s) { return LoadXInput() && m_getState((DWORD)slot, &s) == ERROR_SUCCESS; }
    bool XVibrate(int slot, uint16_t lo, uint16_t hi, uint32_t ms) {
        uint16_t sl = 0, sh = 0;
        m_rumble.Start(slot, lo, hi, ms, TicksMs(), sl, sh);   // switched off again by ServiceXInput when `ms` is over
        return XVibrateRaw(slot, sl, sh);
    }
    bool XVibrateRaw(int slot, uint16_t lo, uint16_t hi) {
        if (!LoadXInput() || !m_setState) return false;
        XINPUT_VIBRATION v; v.wLeftMotorSpeed = lo; v.wRightMotorSpeed = hi;
        return m_setState((DWORD)slot, &v) == ERROR_SUCCESS;
    }

    // ---- window procedure ----------------------------------------------------------------
    static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
        WinBackend* b = g_backend;
        if (!b) return DefWindowProcW(h, m, wp, lp);
        if (b->m_msgHook) b->m_msgHook(b->m_msgHookUser, (void*)h, (unsigned)m, (uint64_t)wp, (int64_t)lp);   // the app's hook sees every message first
        if (h == b->m_rawWnd && b->m_rawWnd) {   // the message-only window of the Raw Input pads
            if (m == WM_INPUT) { b->m_raw.OnInput((void*)lp); return DefWindowProcW(h, m, wp, lp); }   // DefWindowProc does the clean-up the docs ask for
            if (m == 0x00FE /* WM_INPUT_DEVICE_CHANGE */) { b->m_raw.OnDeviceChange((unsigned)wp, (void*)lp); return 0; }
            return DefWindowProcW(h, m, wp, lp);
        }
        auto it = b->m_wins.find(h);
        WinWindow* win = it == b->m_wins.end() ? nullptr : it->second;
        if (!win) return DefWindowProcW(h, m, wp, lp);   // messages during creation
        Event e;
        e.timestampMs = (uint32_t)b->TicksMs();
        e.windowId = win->Id();
        switch (m) {
        case WM_CLOSE:
            e.type = EventType::WindowClose; b->m_pending.push_back(e);
            if (b->m_wins.size() == 1) { Event q; q.type = EventType::Quit; q.timestampMs = e.timestampMs; b->m_pending.push_back(q); }
            return 0;   // the app destroys the window
        case WM_SIZE:
            if (wp != SIZE_MINIMIZED) { e.type = EventType::WindowResized; e.width = LOWORD(lp); e.height = HIWORD(lp); b->m_pending.push_back(e); }
            return 0;
        case WM_GETMINMAXINFO:
            if (win->m_minW || win->m_minH) {
                RECT r = {0, 0, win->m_minW, win->m_minH};
                AdjustRectForDpi(&r, (DWORD)GetWindowLongW(h, GWL_STYLE), (DWORD)GetWindowLongW(h, GWL_EXSTYLE), WindowDpi(h));
                MINMAXINFO* mi = (MINMAXINFO*)lp;
                mi->ptMinTrackSize.x = r.right - r.left; mi->ptMinTrackSize.y = r.bottom - r.top;
                return 0;
            }
            break;
        case 0x02E0: {   // WM_DPICHANGED: wParam = the new DPI, lParam = the rectangle Windows suggests for the new scale
            const RECT* r = reinterpret_cast<const RECT*>(lp);
            if (r) SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
            e.type = EventType::WindowDpiChanged; e.x = win32disp::DpiFromWParam((uint64_t)wp);
            b->m_pending.push_back(e);
            return 0;
        }
        case WM_IME_SETCONTEXT: b->ApplyImeRect(h); break;
        case WM_IME_STARTCOMPOSITION: {
            win->m_ime.Start();
            b->ApplyImeRect(h);
            break;   // DefWindowProc opens the system composition window
        }
        case WM_IME_COMPOSITION: {
            std::u16string comp;
            int cursor = 0;
            std::vector<uint32_t> clauseUnits;
            if (HIMC imc = ImmGetContext(h)) {
                if (lp & GCS_COMPSTR) {
                    const LONG bytes = ImmGetCompositionStringW(imc, GCS_COMPSTR, nullptr, 0);
                    if (bytes > 0 && bytes < (1 << 16)) {
                        comp.resize((size_t)bytes / sizeof(wchar_t));
                        ImmGetCompositionStringW(imc, GCS_COMPSTR, &comp[0], (DWORD)bytes);
                    }
                }
                if (lp & GCS_COMPCLAUSE) {
                    const LONG bytes = ImmGetCompositionStringW(imc, GCS_COMPCLAUSE, nullptr, 0);
                    if (bytes > 0 && bytes < (1 << 16)) {
                        clauseUnits.resize((size_t)bytes / sizeof(DWORD));
                        ImmGetCompositionStringW(imc, GCS_COMPCLAUSE, clauseUnits.data(), (DWORD)(clauseUnits.size() * sizeof(DWORD)));   // the vector's real size: an odd byte count must not write past it
                    }
                }
                if (lp & GCS_CURSORPOS) cursor = (int)(ImmGetCompositionStringW(imc, GCS_CURSORPOS, nullptr, 0) & 0xFFFF);
                ImmReleaseContext(h, imc);
            }
            for (const win32ime::Editing& ed : win->m_ime.Composition((uint32_t)lp, comp, cursor, clauseUnits)) {
                Event t = e; t.type = EventType::TextEditing; t.text = ed.text; t.x = ed.cursor; t.clauses = ed.clauses;
                b->m_pending.push_back(t);
            }
            break;   // the finished text comes back through DefWindowProc as WM_CHAR, which becomes TextInput
        }
        case WM_IME_ENDCOMPOSITION: {
            for (const win32ime::Editing& ed : win->m_ime.End()) {
                Event t = e; t.type = EventType::TextEditing; t.text = ed.text; t.x = ed.cursor; t.clauses = ed.clauses;
                b->m_pending.push_back(t);
            }
            break;
        }
        case WM_DEVICECHANGE: b->m_xslots.DeviceChangeHint(); break;   // a device came or went: ask every XInput slot on the next poll
        case WM_SETFOCUS: e.type = EventType::WindowFocusGained; b->m_pending.push_back(e); return 0;
        case WM_ACTIVATEAPP:   // wParam FALSE: another program is being activated; let go of everything (alt-tab)
            if (win32kbm::ReleaseOnFocusMessage(m, (uint64_t)wp, false)) b->m_held.ReleaseAll(e, b->m_pending);
            break;
        case WM_CAPTURECHANGED:   // another window took the mouse: the button-ups go to it, so release the buttons now
            if (win32kbm::ReleaseButtonsOnCapture(m, (uint64_t)(uintptr_t)lp, (uint64_t)(uintptr_t)h)) b->m_held.ReleaseButtons(e, b->m_pending);
            break;
        case WM_KILLFOCUS: {
            // The key-ups of keys let go in the next program never come here: release every held key and button first
            // (with KeyUp / MouseButtonUp events), unless the focus only moves to another window of ours.
            HWND next = (HWND)wp;
            const bool nextOurs = next && b->m_wins.count(GetAncestor(next, GA_ROOT)) != 0;
            if (win32kbm::ReleaseOnFocusMessage(m, (uint64_t)wp, nextOurs)) b->m_held.ReleaseAll(e, b->m_pending);
            for (const win32ime::Editing& ed : win->m_ime.FocusLost()) {
                Event t = e; t.type = EventType::TextEditing; t.text = ed.text; t.x = ed.cursor; t.clauses = ed.clauses;
                b->m_pending.push_back(t);
            }
            e.type = EventType::WindowFocusLost; b->m_pending.push_back(e); return 0;
        }
        case WM_PAINT: { PAINTSTRUCT ps; BeginPaint(h, &ps); EndPaint(h, &ps); e.type = EventType::WindowExposed; b->m_pending.push_back(e); return 0; }
        case WM_KEYDOWN: case WM_SYSKEYDOWN: case WM_KEYUP: case WM_SYSKEYUP: {
            e.mods = CurrentMods();
            int scan = 0; bool ext = false;
            win32kbm::ScanOf((int64_t)lp, ((lp >> 16) & 0xFF) ? 0u : MapVirtualKeyW((UINT)wp, 4 /* MAPVK_VK_TO_VSC_EX */), scan, ext);
            const Event key = win32kbm::KeyEvent(b->m_held, m, scan, ext, (int64_t)lp, e);
            b->m_pending.push_back(key);
            // With both Shift keys down, Windows sends no key-up for the first one let go, only for the last. So when a Shift
            // key goes up and the thread's key state (GetKeyState follows the messages already read) has no Shift down,
            // the other Shift is released too.
            if (key.type == EventType::KeyUp && (key.key == Key::LShift || key.key == Key::RShift) && !(GetKeyState(VK_SHIFT) & 0x8000)) {
                b->m_held.Sync(Key::LShift, false, e, b->m_pending);
                b->m_held.Sync(Key::RShift, false, e, b->m_pending);
            }
            if (m == WM_SYSKEYDOWN || m == WM_SYSKEYUP) break;   // let Alt+F4 / Alt+Space through
            return 0;
        }
        case WM_CHAR: {
            if (!b->m_text) return 0;
            wchar_t c = (wchar_t)wp;
            if (c >= 0xD800 && c < 0xDC00) { win->m_highSurrogate = c; return 0; }
            std::string text;
            if (c >= 0xDC00 && c < 0xE000 && win->m_highSurrogate) { wchar_t pair[2] = {win->m_highSurrogate, c}; text = Utf8(pair, 2); win->m_highSurrogate = 0; }
            else if (c >= 0x20 && c != 0x7f) text = Utf8(&c, 1);
            if (!text.empty()) { e.type = EventType::TextInput; e.text = text; b->m_pending.push_back(e); }
            return 0;
        }
        case WM_MOUSEMOVE: {
            e.type = EventType::MouseMove; e.x = (short)LOWORD(lp); e.y = (short)HIWORD(lp);
            b->m_mouseWnd = h;
            RECT r; GetClientRect(h, &r);
            const win32kbm::Move mv = win32kbm::MouseMove(b->m_relative, b->OurForeground() == h, e.x, e.y, r.right / 2, r.bottom / 2,
                                                         b->m_lastX, b->m_lastY);
            if (!mv.emit) return 0;
            e.dx = mv.dx; e.dy = mv.dy;
            if (mv.recentre) b->CenterCursor(h);
            b->m_lastX = e.x; b->m_lastY = e.y;
            if (mv.accumulate) { b->m_relAccX += e.dx; b->m_relAccY += e.dy; }
            b->m_pending.push_back(e);
            return 0;
        }
        case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_MBUTTONDOWN: case WM_MBUTTONUP:
        case WM_RBUTTONDOWN: case WM_RBUTTONUP: case WM_XBUTTONDOWN: case WM_XBUTTONUP: {
            // The held mask changes before SetCapture / ReleaseCapture: their WM_CAPTURECHANGED must see it already.
            if (!win32kbm::ButtonEvent(b->m_held, m, (uint64_t)wp, (int64_t)lp, e, e)) break;
            const bool down = e.type == EventType::MouseButtonDown;
            b->m_mouseWnd = h;
            // 1 single, 2 double, 3 triple: counted with the system's double-click time and box (Win32Messages.hpp).
            e.clicks = down ? b->m_clicks.Down(e.button, e.x, e.y, (uint32_t)GetMessageTime(), (uint32_t)GetDoubleClickTime(),
                                              GetSystemMetrics(SM_CXDOUBLECLK), GetSystemMetrics(SM_CYDOUBLECLK))
                            : b->m_clicks.Up(e.button);
            if (down) SetCapture(h);
            else if (!(wp & (MK_LBUTTON | MK_RBUTTON | MK_MBUTTON | MK_XBUTTON1 | MK_XBUTTON2))) ReleaseCapture();   // keep the capture while another button is held
            b->m_pending.push_back(e);
            return (m == WM_XBUTTONDOWN || m == WM_XBUTTONUP) ? TRUE : 0;
        }
        case WM_LBUTTONDBLCLK: return 0;
        case WM_SYSCOMMAND:   // Alt or F10 alone, Alt+letter: no menu mode (it stole the next key); Alt+Space keeps the window menu
            if (win32msg::SwallowSysCommand((uint64_t)wp, (int64_t)lp)) return 0;
            break;
        case WM_MENUCHAR: return (LRESULT)win32msg::MenuCharReply();   // Alt+key with no menu: no beep
        case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL: {
            Event w;
            if (win32kbm::WheelEvent(m, (uint64_t)wp, e, w)) b->m_pending.push_back(w);
            return 0;
        }
        case WM_DROPFILES: {
            HDROP drop = (HDROP)wp;
            const UINT n = DragQueryFileW(drop, 0xFFFFFFFFu, nullptr, 0);
            for (UINT i = 0; i < n; ++i) {
                // Ask for the length first: a fixed buffer cut the path of a file dropped from
                // a deep folder, and the editor then looked for a file that does not exist.
                const UINT need = DragQueryFileW(drop, i, nullptr, 0);
                if (need == 0) continue;
                std::wstring path((std::size_t)need + 1, L'\0');
                const UINT len = DragQueryFileW(drop, i, path.data(), need + 1);
                if (len == 0) continue;
                Event d; d.type = EventType::DropFile; d.windowId = e.windowId; d.timestampMs = e.timestampMs; d.text = Utf8(path.c_str(), (int)len);
                b->m_pending.push_back(d);
            }
            DragFinish(drop);
            return 0;
        }
        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT && (!b->m_cursorShown || b->m_relative)) { SetCursor(nullptr); return TRUE; }
            if (LOWORD(lp) == HTCLIENT && b->m_shapeCursor) { SetCursor(b->m_shapeCursor); return TRUE; }   // the shape the app asked for
            break;
        default: break;
        }
        return DefWindowProcW(h, m, wp, lp);
    }

    // The caret rectangle for the input method's candidate window (client coordinates), set by SetTextInputRect.
    void ApplyImeRect(HWND h) {
        if (!m_imeRectSet) return;
        if (HIMC imc = ImmGetContext(h)) {
            CANDIDATEFORM cf; ZeroMemory(&cf, sizeof(cf));
            cf.dwStyle = CFS_EXCLUDE; cf.ptCurrentPos = {m_imeRect.left, m_imeRect.bottom}; cf.rcArea = m_imeRect;
            ImmSetCandidateWindow(imc, &cf);
            COMPOSITIONFORM cp; ZeroMemory(&cp, sizeof(cp));
            cp.dwStyle = CFS_POINT; cp.ptCurrentPos = {m_imeRect.left, m_imeRect.top};
            ImmSetCompositionWindow(imc, &cp);
            ImmReleaseContext(h, imc);
        }
    }
    static BOOL CALLBACK MonitorEnum(HMONITOR mon, HDC, LPRECT, LPARAM lp) {
        auto* out = reinterpret_cast<std::vector<DisplayInfo>*>(lp);
        MONITORINFOEXW mi; mi.cbSize = sizeof(mi);
        if (!GetMonitorInfoW(mon, &mi)) return TRUE;
        DisplayInfo d;
        d.name = Utf8(mi.szDevice, (int)wcslen(mi.szDevice));
        d.x = mi.rcMonitor.left; d.y = mi.rcMonitor.top;
        d.w = win32disp::FromLtrb(mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right, mi.rcMonitor.bottom).w;
        d.h = win32disp::FromLtrb(mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right, mi.rcMonitor.bottom).h;
        d.ux = mi.rcWork.left; d.uy = mi.rcWork.top;
        d.uw = win32disp::FromLtrb(mi.rcWork.left, mi.rcWork.top, mi.rcWork.right, mi.rcWork.bottom).w;
        d.uh = win32disp::FromLtrb(mi.rcWork.left, mi.rcWork.top, mi.rcWork.right, mi.rcWork.bottom).h;
        d.primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
        d.dpi = (float)MonitorDpi(mon);
        DEVMODEW dm; std::memset(&dm, 0, sizeof(dm)); dm.dmSize = sizeof(dm);
        if (EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm)) d.refreshHz = win32disp::RefreshFromDevMode((int)dm.dmDisplayFrequency);
        out->push_back(d);
        return TRUE;
    }
    static std::vector<DisplayInfo> ListDisplays() {
        std::vector<DisplayInfo> v;
        EnumDisplayMonitors(nullptr, nullptr, &WinBackend::MonitorEnum, reinterpret_cast<LPARAM>(&v));
        win32disp::OrderDisplays(v);
        return v;
    }

    // The foreground window when it is one of ours, else null.
    HWND OurForeground() const {
        HWND f = GetForegroundWindow();
        return f && m_wins.count(f) ? f : nullptr;
    }
    // Put the pointer at the centre of `h` (default: our foreground window). Never another program's window: with ours in
    // the background it does nothing.
    void CenterCursor(HWND h = nullptr) {
        if (!h) h = OurForeground();
        if (!h) return;
        RECT r; GetClientRect(h, &r);
        POINT p = {r.right / 2, r.bottom / 2};
        ClientToScreen(h, &p);
        SetCursorPos(p.x, p.y);
    }

    std::map<HWND, WinWindow*> m_wins;
    std::deque<Event> m_pending;
    bool m_text = false, m_relative = false, m_cursorShown = true, m_inited = false;
    bool m_timer1ms = false;   // SetTimerPeriod1ms(true) succeeded in Init: undone in Shutdown
    NativeMessageHook m_msgHook = nullptr;
    void* m_msgHookUser = nullptr;
    HCURSOR m_shapeCursor = nullptr;   // set by SetCursorShape; null = the window class's arrow
    int m_lastX = 0, m_lastY = 0;
    int m_relAccX = 0, m_relAccY = 0;
    HeldInput m_held;              // keys and mouse buttons held, from our windows' messages (IsKeyDown, MouseState)
    HWND m_mouseWnd = nullptr;     // the window of ours the mouse last moved over or clicked in
    HKL m_charLayout = nullptr;    // the keyboard layout m_charKeys was made for (KeyForChar)
    Key m_charKeys[128] = {};
    RECT m_imeRect = {0, 0, 0, 0};
    bool m_imeRectSet = false;
    std::string m_err;
    own::RawPads m_raw;
    HWND m_rawWnd = nullptr;

private:
    bool LoadXInput() {
        if (m_getState) return true;
        if (!m_xinput) m_xinput = LoadLibraryA("xinput1_4.dll");
        if (!m_xinput) m_xinput = LoadLibraryA("xinput1_3.dll");
        if (!m_xinput) return false;
        m_getState = (GetStateFn)(void*)GetProcAddress(m_xinput, "XInputGetState");
        m_setState = (SetStateFn)(void*)GetProcAddress(m_xinput, "XInputSetState");
        m_getCaps = (GetCapsFn)(void*)GetProcAddress(m_xinput, "XInputGetCapabilities");
        m_getBattery = (GetBatteryFn)(void*)GetProcAddress(m_xinput, "XInputGetBatteryInformation");   // xinput1_3 and later
        return m_getState != nullptr;
    }
    int SlotOfIndex(int index) {   // the index-th connected slot
        if (!m_xslots.Scanned()) ScanXInput();
        return m_xslots.SlotOfIndex(index);
    }
    win32xi::SlotTracker m_xslots;
    win32msg::ClickCounter m_clicks;
    win32xi::RumbleTimer m_rumble;
    typedef DWORD (WINAPI *GetStateFn)(DWORD, XINPUT_STATE*);
    typedef DWORD (WINAPI *SetStateFn)(DWORD, XINPUT_VIBRATION*);
    typedef DWORD (WINAPI *GetCapsFn)(DWORD, DWORD, XINPUT_CAPABILITIES*);
    typedef DWORD (WINAPI *GetBatteryFn)(DWORD, BYTE, XINPUT_BATTERY_INFORMATION*);
    GetCapsFn m_getCaps = nullptr;
    GetBatteryFn m_getBattery = nullptr;
    win32pad::XInputIdentityMatcher m_xmatch;   // OkayInput stage 2: XInput slot <-> Raw Input "IG_" device
    XSlotInfo m_xinfo[win32xi::kSlots];
    bool m_xstartPaired = false;
    LARGE_INTEGER m_freq, m_t0;
    HANDLE m_wakeEvent = nullptr;   // WakeWait sets it; WaitEvents waits on it with the message queue
    HMODULE m_xinput = nullptr;
    GetStateFn m_getState = nullptr;
    SetStateFn m_setState = nullptr;
};

WinWindow::~WinWindow() {
    if (BackendsShutDown()) return;   // static destruction after the backend went: m_b is gone, call nothing
    DestroyGLContext();
    if (m_iconBig) DestroyIcon(m_iconBig);
    if (m_iconSmall) DestroyIcon(m_iconSmall);
    m_b->Unregister(m_hwnd);
    DestroyWindow(m_hwnd);
}

bool WinWindow::CreateGLContext(const GLAttributes& a) {
    DestroyGLContext();
    // shareWith: the other window's context. Sharing wants the same pixel format on both (wglShareLists' rule; the safe reading of
    // WGL_ARB_create_context), so this window takes the other window's format; the 3D renderer draws into its own framebuffer
    // objects and never uses this window's depth buffer.
    HGLRC share = a.shareWith ? (HGLRC)a.shareWith->GLContextHandle() : nullptr;
    if (a.shareWith && !share) return false;
    m_dc = GetDC(m_hwnd);
    PIXELFORMATDESCRIPTOR pfd; std::memset(&pfd, 0, sizeof(pfd));
    pfd.nSize = sizeof(pfd); pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA; pfd.cColorBits = 32; pfd.cAlphaBits = 8; pfd.cDepthBits = (BYTE)a.depthBits;
    int fmt = 0;
    if (share) {
        const HWND other = (HWND)a.shareWith->NativeHandle();
        if (HDC odc = other ? GetDC(other) : nullptr) {
            fmt = GetPixelFormat(odc);
            if (fmt) DescribePixelFormat(odc, fmt, sizeof(pfd), &pfd);
            ReleaseDC(other, odc);
        }
    }
    if (const int have = GetPixelFormat(m_dc)) {   // a window's pixel format can be set only once: a second context keeps it
        if (!share || have == fmt || !fmt) fmt = have;
        else return false;
    } else {
        if (!fmt) fmt = ChoosePixelFormat(m_dc, &pfd);
        if (!fmt || !SetPixelFormat(m_dc, fmt, &pfd)) return false;
    }
    HGLRC legacy = wglCreateContext(m_dc);
    if (!legacy) return false;
    wglMakeCurrent(m_dc, legacy);
    typedef HGLRC (WINAPI *CreateAttribsFn)(HDC, HGLRC, const int*);
    CreateAttribsFn create = (CreateAttribsFn)(void*)wglGetProcAddress("wglCreateContextAttribsARB");
    if (create) {
        const int attrs[] = {kWglContextMajor, a.major, kWglContextMinor, a.minor,
                             kWglProfileMask, a.compatibility ? kWglProfileCompat : kWglProfileCore, 0};
        m_rc = create(m_dc, share, attrs);
    }
    if (m_rc) { wglMakeCurrent(nullptr, nullptr); wglDeleteContext(legacy); }
    else if (share && (create || !wglShareLists(share, legacy))) {   // the driver will not share: no context (the caller makes an unshared one)
        wglMakeCurrent(nullptr, nullptr); wglDeleteContext(legacy);
        ReleaseDC(m_hwnd, m_dc); m_dc = nullptr;
        return false;
    }
    else m_rc = legacy;   // no ARB_create_context: the legacy context is what the driver offers
    return wglMakeCurrent(m_dc, m_rc) != FALSE;
}

int16_t WinPad::Axis(GamepadAxis a) const {
    XINPUT_STATE s; if (!m_b->XState(m_slot, s)) return 0;
    const XINPUT_GAMEPAD& g = s.Gamepad;
    switch (a) {
    case GamepadAxis::LeftX: return g.sThumbLX;
    case GamepadAxis::LeftY: return (int16_t)(g.sThumbLY == -32768 ? 32767 : -g.sThumbLY);   // XInput is +y up, SDL is +y down
    case GamepadAxis::RightX: return g.sThumbRX;
    case GamepadAxis::RightY: return (int16_t)(g.sThumbRY == -32768 ? 32767 : -g.sThumbRY);
    case GamepadAxis::TriggerLeft: return (int16_t)(g.bLeftTrigger * 32767 / 255);
    case GamepadAxis::TriggerRight: return (int16_t)(g.bRightTrigger * 32767 / 255);
    }
    return 0;
}
bool WinPad::Button(GamepadButton b) const {
    XINPUT_STATE s; if (!m_b->XState(m_slot, s)) return false;
    const WORD w = s.Gamepad.wButtons;
    switch (b) {
    case GamepadButton::A: return w & XINPUT_GAMEPAD_A;
    case GamepadButton::B: return w & XINPUT_GAMEPAD_B;
    case GamepadButton::X: return w & XINPUT_GAMEPAD_X;
    case GamepadButton::Y: return w & XINPUT_GAMEPAD_Y;
    case GamepadButton::Back: return w & XINPUT_GAMEPAD_BACK;
    case GamepadButton::Guide: return false;
    case GamepadButton::Start: return w & XINPUT_GAMEPAD_START;
    case GamepadButton::LeftStick: return w & XINPUT_GAMEPAD_LEFT_THUMB;
    case GamepadButton::RightStick: return w & XINPUT_GAMEPAD_RIGHT_THUMB;
    case GamepadButton::LeftShoulder: return w & XINPUT_GAMEPAD_LEFT_SHOULDER;
    case GamepadButton::RightShoulder: return w & XINPUT_GAMEPAD_RIGHT_SHOULDER;
    case GamepadButton::DpadUp: return w & XINPUT_GAMEPAD_DPAD_UP;
    case GamepadButton::DpadDown: return w & XINPUT_GAMEPAD_DPAD_DOWN;
    case GamepadButton::DpadLeft: return w & XINPUT_GAMEPAD_DPAD_LEFT;
    case GamepadButton::DpadRight: return w & XINPUT_GAMEPAD_DPAD_RIGHT;
    }
    return false;
}
bool WinPad::Rumble(uint16_t lo, uint16_t hi, uint32_t ms) { return m_b->XVibrate(m_slot, lo, hi, ms); }
const char* WinPad::Name() const { return m_b->XInfo(m_slot).name.c_str(); }
uint16_t WinPad::VendorId() const { return m_b->XIdentityOf(m_slot).vid; }
uint16_t WinPad::ProductId() const { return m_b->XIdentityOf(m_slot).pid; }
int WinPad::PowerLevel() const { return m_b->XInfo(m_slot).power; }
int WinPad::Bus() const { return m_b->XBus(m_slot); }   // stopped after `ms` by the backend's poll

} // namespace

std::unique_ptr<Backend> CreateOwnBackend() { return std::unique_ptr<Backend>(new WinBackend()); }

} // namespace okay::platform
#else
#include "Internal.hpp"
namespace okay::platform { std::unique_ptr<Backend> CreateOwnBackend() { return nullptr; } }
#endif
