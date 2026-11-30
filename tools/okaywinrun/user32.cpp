// okay-winrun's own user32.dll: window classes, windows, the message queue and the input state, on our engine's
// platform layer (gui.hpp). Written from Microsoft's documentation of each function and message (WNDCLASSEXW,
// CREATESTRUCTW, MSG, RECT and POINT layouts for x64; the WM_* numbers and the meaning of their wParam / lParam; the
// documented Virtual-Key Codes; GetSystemMetrics' indexes) and the scan codes of our own engine's Win32Keys.hpp. Our own
// code.
//
// Simplifications, all documented in docs/platform/okay_winrun.md: one message queue for the process (not one per
// thread); the frame is not drawn (the platform window is the client area) but its Windows 10 sizes are kept in every
// size and rectangle; child windows are not shown on screen; WM_CHAR comes from the platform's text input, not from
// TranslateMessage.
#include "gui.hpp"
#include "handles.hpp"
#include "text.hpp"
#include "winrun.hpp"

#include "../../engine/src/Platform/Win32Keys.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <unistd.h>
#include <vector>

#define WINAPI __attribute__((ms_abi))

namespace okaywinrun {
namespace {

using BOOL = int;
using DWORD = uint32_t;
namespace P = okay::platform;

// ---- message numbers (documented values) ----
constexpr uint32_t WM_CREATE = 0x0001, WM_DESTROY = 0x0002, WM_SIZE = 0x0005, WM_ACTIVATE = 0x0006, WM_SETFOCUS = 0x0007,
                   WM_KILLFOCUS = 0x0008, WM_PAINT = 0x000F, WM_CLOSE = 0x0010, WM_QUIT = 0x0012, WM_ERASEBKGND = 0x0014,
                   WM_SHOWWINDOW = 0x0018, WM_NCCREATE = 0x0081, WM_NCDESTROY = 0x0082, WM_KEYDOWN = 0x0100,
                   WM_KEYUP = 0x0101, WM_CHAR = 0x0102, WM_SYSKEYDOWN = 0x0104, WM_SYSKEYUP = 0x0105,
                   WM_SYSCOMMAND = 0x0112, WM_MOUSEMOVE = 0x0200, WM_LBUTTONDOWN = 0x0201, WM_LBUTTONUP = 0x0202,
                   WM_RBUTTONDOWN = 0x0204, WM_RBUTTONUP = 0x0205, WM_MBUTTONDOWN = 0x0207, WM_MBUTTONUP = 0x0208,
                   WM_MOUSEWHEEL = 0x020A, WM_XBUTTONDOWN = 0x020B, WM_XBUTTONUP = 0x020C, WM_MOUSEHWHEEL = 0x020E,
                   WM_SETICON = 0x0080, WM_GETICON = 0x007F, WM_DROPFILES = 0x0233;
constexpr uint32_t WS_EX_ACCEPTFILES = 0x00000010;
constexpr uint64_t SC_CLOSE = 0xF060;
constexpr uint32_t WS_VISIBLE = 0x10000000, WS_THICKFRAME = 0x00040000, WS_CHILD = 0x40000000;
constexpr int CW_USEDEFAULT = static_cast<int>(0x80000000);
constexpr uint32_t PM_REMOVE = 0x0001;
constexpr uint64_t MK_LBUTTON = 0x1, MK_RBUTTON = 0x2, MK_SHIFT = 0x4, MK_CONTROL = 0x8, MK_MBUTTON = 0x10,
                   MK_XBUTTON1 = 0x20, MK_XBUTTON2 = 0x40;
constexpr int GWL_WNDPROC = -4, GWL_HINSTANCE = -6, GWL_HWNDPARENT = -8, GWL_STYLE = -16, GWL_EXSTYLE = -20,
              GWL_USERDATA = -21;

struct Message {
    void* hwnd;
    uint32_t message;
    uint64_t wParam;
    int64_t lParam;
    uint32_t time;
    int32_t x, y;
    uint8_t keyVk = 0;  // a key message: the left / right virtual key behind its generic wParam (GetKeyState's state)
};

struct WindowClass {
    std::u16string name;
    WndProc proc = nullptr;
    uint32_t style = 0;
    uint16_t atom = 0;
};

std::recursive_mutex& GuiLock() {
    static std::recursive_mutex m;
    return m;
}
std::vector<WindowClass>& Classes() {
    static std::vector<WindowClass> c;
    return c;
}
std::vector<GuiWindow*>& Windows() {
    static std::vector<GuiWindow*> w;
    return w;
}
std::deque<Message>& Queue() {
    static std::deque<Message> q;
    return q;
}
// Key state by virtual-key code: 0x80 down, bit 0 toggled (GetKeyState's documented bits). gKeyDown follows the
// keyboard as the platform reports it (GetAsyncKeyState); gKeyState follows the key messages the program has taken
// from its queue, as Microsoft documents for GetKeyState ("the status ... changes as a thread reads key messages from
// its message queue"). Round 6: before, GetKeyState read gKeyDown, so a Ctrl+A typed faster than the program's frame
// came to the program with Ctrl already up again (the editor's text fields lost Ctrl+A).
uint8_t gKeyDown[256];
uint8_t gKeyState[256];
void SetKeyBits(uint8_t* table, uint8_t code, bool down) {
    if (down) {
        if (!(table[code] & 0x80)) table[code] ^= 1;
        table[code] |= 0x80;
    } else {
        table[code] &= static_cast<uint8_t>(~0x80);
    }
}
uint32_t gLastMessageTime = 0;
int gCursorCount = 0;     // ShowCursor's display counter
void* gCapture = nullptr;

uint32_t NowMs() {
    P::Backend* b = GuiBackend();
    return b ? static_cast<uint32_t>(b->TicksMs()) : 0;
}

// ---- keys: our Key -> virtual-key code (Microsoft's "Virtual-Key Codes") and -> scan code (inverse of Win32Keys) ----
uint8_t VkOf(P::Key k) {
    const int n = static_cast<int>(k);
    if (n >= 4 && n <= 29) return static_cast<uint8_t>('A' + (n - 4));
    if (n >= 30 && n <= 38) return static_cast<uint8_t>('1' + (n - 30));
    if (k == P::Key::N0) return '0';
    if (n >= 58 && n <= 69) return static_cast<uint8_t>(0x70 + (n - 58));  // F1..F12
    if (n >= 89 && n <= 97) return static_cast<uint8_t>(0x61 + (n - 89));  // numpad 1..9
    switch (k) {
        case P::Key::Return: case P::Key::KpEnter: return 0x0D;
        case P::Key::Escape: return 0x1B;
        case P::Key::Backspace: return 0x08;
        case P::Key::Tab: return 0x09;
        case P::Key::Space: return 0x20;
        case P::Key::Minus: return 0xBD;
        case P::Key::Equals: return 0xBB;
        case P::Key::LeftBracket: return 0xDB;
        case P::Key::RightBracket: return 0xDD;
        case P::Key::Backslash: return 0xDC;
        case P::Key::Semicolon: return 0xBA;
        case P::Key::Apostrophe: return 0xDE;
        case P::Key::Grave: return 0xC0;
        case P::Key::Comma: return 0xBC;
        case P::Key::Period: return 0xBE;
        case P::Key::Slash: return 0xBF;
        case P::Key::CapsLock: return 0x14;
        case P::Key::PrintScreen: return 0x2C;
        case P::Key::ScrollLock: return 0x91;
        case P::Key::Pause: return 0x13;
        case P::Key::Insert: return 0x2D;
        case P::Key::Home: return 0x24;
        case P::Key::PageUp: return 0x21;
        case P::Key::Delete: return 0x2E;
        case P::Key::End: return 0x23;
        case P::Key::PageDown: return 0x22;
        case P::Key::Right: return 0x27;
        case P::Key::Left: return 0x25;
        case P::Key::Down: return 0x28;
        case P::Key::Up: return 0x26;
        case P::Key::NumLock: return 0x90;
        case P::Key::KpDivide: return 0x6F;
        case P::Key::KpMultiply: return 0x6A;
        case P::Key::KpMinus: return 0x6D;
        case P::Key::KpPlus: return 0x6B;
        case P::Key::Kp0: return 0x60;
        case P::Key::KpPeriod: return 0x6E;
        case P::Key::NonUsBackslash: return 0xE2;
        case P::Key::Application: return 0x5D;
        case P::Key::LCtrl: return 0xA2;
        case P::Key::RCtrl: return 0xA3;
        case P::Key::LShift: return 0xA0;
        case P::Key::RShift: return 0xA1;
        case P::Key::LAlt: return 0xA4;
        case P::Key::RAlt: return 0xA5;
        case P::Key::LGui: return 0x5B;
        case P::Key::RGui: return 0x5C;
        default: return 0;
    }
}
// The generic key code a program sees in WM_KEYDOWN for a left/right key (documented: VK_SHIFT, VK_CONTROL, VK_MENU).
uint8_t GenericVk(uint8_t vk) {
    if (vk == 0xA0 || vk == 0xA1) return 0x10;
    if (vk == 0xA2 || vk == 0xA3) return 0x11;
    if (vk == 0xA4 || vk == 0xA5) return 0x12;
    return vk;
}
// Scan code and extended flag of a key: the inverse of win32keys::KeyFromScan, built once.
void ScanOf(P::Key k, int& scan, bool& ext) {
    static int table[P::kKeyCount][2];
    static bool built = false;
    if (!built) {
        for (auto& t : table) t[0] = t[1] = 0;
        for (int e = 0; e < 2; ++e)
            for (int s = 1; s < 0x80; ++s) {
                const P::Key key = okay::platform::win32keys::KeyFromScan(s, e == 1);
                const int n = static_cast<int>(key);
                if (n > 0 && n < P::kKeyCount && table[n][0] == 0) { table[n][0] = s; table[n][1] = e; }
            }
        built = true;
    }
    const int n = static_cast<int>(k);
    scan = (n > 0 && n < P::kKeyCount) ? table[n][0] : 0;
    ext = (n > 0 && n < P::kKeyCount) && table[n][1] != 0;
}

GuiWindow* WindowById(uint32_t id) {
    for (GuiWindow* w : Windows())
        if (w->platform && w->platform->Id() == id) return w;
    return nullptr;
}

int64_t MakeLParam(int lo, int hi) {
    return static_cast<int64_t>(static_cast<uint32_t>((lo & 0xFFFF) | ((hi & 0xFFFF) << 16)));
}

// The frame Windows 10 draws around a window at 100 percent (its default system metrics): a sizing border of
// SM_CXSIZEFRAME + SM_CXPADDEDBORDER = 8 pixels on each side for a resizable window (1 for a plain border), and a caption
// of SM_CYCAPTION = 23 pixels. The platform window is the client area; these numbers keep AdjustWindowRect,
// CreateWindowEx sizes and GetWindowRect consistent with Windows.
constexpr uint32_t WS_CAPTION = 0x00C00000, WS_BORDER = 0x00800000, WS_POPUP = 0x80000000;
void FrameOf(uint32_t style, int& l, int& t, int& r, int& b) {
    int side = 0;
    if (style & WS_THICKFRAME) side = 8;
    else if (style & (WS_BORDER | WS_CAPTION)) side = 1;
    l = r = b = side;
    t = side + (((style & WS_CAPTION) == WS_CAPTION) ? 23 : 0);
    if ((style & WS_POPUP) && !(style & (WS_THICKFRAME | WS_BORDER | WS_CAPTION))) l = t = r = b = 0;
}

uint64_t MouseKeys(uint32_t mods) {
    P::Backend* b = GuiBackend();
    uint64_t k = 0;
    const uint32_t buttons = b ? b->MouseState(nullptr, nullptr) : 0;
    if (buttons & P::MouseMask(P::MouseLeft)) k |= MK_LBUTTON;
    if (buttons & P::MouseMask(P::MouseRight)) k |= MK_RBUTTON;
    if (buttons & P::MouseMask(P::MouseMiddle)) k |= MK_MBUTTON;
    if (buttons & P::MouseMask(P::MouseX1)) k |= MK_XBUTTON1;
    if (buttons & P::MouseMask(P::MouseX2)) k |= MK_XBUTTON2;
    if (mods & P::ModShift) k |= MK_SHIFT;
    if (mods & P::ModCtrl) k |= MK_CONTROL;
    return k;
}

void Post(void* hwnd, uint32_t msg, uint64_t wParam, int64_t lParam) {
    Message m{hwnd, msg, wParam, lParam, NowMs(), 0, 0};
    Queue().push_back(m);
}

// Moves what the platform has into the queue, as Windows messages.
void Pump() {
    P::Backend* b = GuiBackend();
    if (!b) return;
    P::Event e;
    // Files dropped in one go become one WM_DROPFILES per window (the platform gives one event per file).
    std::vector<std::pair<GuiWindow*, std::vector<std::string>>> drops;
    int dropX = 0, dropY = 0;
    while (b->PollEvent(e)) {
        GuiWindow* w = WindowById(e.windowId);
        if (!w) {
            for (GuiWindow* x : Windows()) if (!x->destroyed && x->platform) { w = x; break; }
        }
        if (!w) continue;
        void* h = w;
        switch (e.type) {
            case P::EventType::WindowClose: Post(h, WM_CLOSE, 0, 0); break;
            case P::EventType::WindowResized:
                w->width = e.width;
                w->height = e.height;
                Post(h, WM_SIZE, 0, MakeLParam(e.width, e.height));
                break;
            case P::EventType::WindowFocusGained: Post(h, WM_ACTIVATE, 1, 0); Post(h, WM_SETFOCUS, 0, 0); break;
            case P::EventType::WindowFocusLost: Post(h, WM_ACTIVATE, 0, 0); Post(h, WM_KILLFOCUS, 0, 0); break;
            case P::EventType::WindowExposed: Post(h, WM_PAINT, 0, 0); break;
            case P::EventType::KeyDown: case P::EventType::KeyUp: {
                const bool down = e.type == P::EventType::KeyDown;
                const uint8_t vk = VkOf(e.key);
                int scan = 0;
                bool ext = false;
                ScanOf(e.key, scan, ext);
                const bool wasDown = (gKeyDown[vk] & 0x80) != 0;
                SetKeyBits(gKeyDown, vk, down);
                SetKeyBits(gKeyDown, GenericVk(vk), down);
                // lParam: repeat count 1, scan code (16-23), extended (24), context Alt (29), previous state (30), up (31).
                int64_t lp = 1 | (static_cast<int64_t>(scan & 0xFF) << 16) | (ext ? (1ll << 24) : 0);
                const bool alt = (e.mods & P::ModAlt) != 0;
                if (alt) lp |= 1ll << 29;
                if (!down || wasDown) lp |= 1ll << 30;
                if (!down) lp |= 1ll << 31;
                const uint32_t msg = alt ? (down ? WM_SYSKEYDOWN : WM_SYSKEYUP) : (down ? WM_KEYDOWN : WM_KEYUP);
                Post(h, msg, GenericVk(vk), static_cast<int64_t>(static_cast<uint32_t>(lp)));
                Queue().back().keyVk = vk;
                break;
            }
            case P::EventType::TextInput: {
                const std::u16string units = Utf8ToUtf16(e.text);
                for (char16_t u : units) Post(h, WM_CHAR, u, 1);
                break;
            }
            case P::EventType::MouseMove: Post(h, WM_MOUSEMOVE, MouseKeys(e.mods), MakeLParam(e.x, e.y)); break;
            case P::EventType::MouseButtonDown: case P::EventType::MouseButtonUp: {
                const bool down = e.type == P::EventType::MouseButtonDown;
                uint32_t msg = 0;
                uint64_t extra = 0;
                switch (e.button) {
                    case P::MouseLeft: msg = down ? WM_LBUTTONDOWN : WM_LBUTTONUP; gKeyDown[0x01] = down ? 0x80 : 0; break;
                    case P::MouseRight: msg = down ? WM_RBUTTONDOWN : WM_RBUTTONUP; gKeyDown[0x02] = down ? 0x80 : 0; break;
                    case P::MouseMiddle: msg = down ? WM_MBUTTONDOWN : WM_MBUTTONUP; gKeyDown[0x04] = down ? 0x80 : 0; break;
                    case P::MouseX1: msg = down ? WM_XBUTTONDOWN : WM_XBUTTONUP; extra = 1ull << 16; break;
                    case P::MouseX2: msg = down ? WM_XBUTTONDOWN : WM_XBUTTONUP; extra = 2ull << 16; break;
                    default: break;
                }
                if (msg) Post(h, msg, MouseKeys(e.mods) | extra, MakeLParam(e.x, e.y));
                break;
            }
            case P::EventType::MouseWheel: {
                int px = 0, py = 0;
                if (w->platform) w->platform->GetPosition(px, py);
                const int sx = px + e.x, sy = py + e.y;  // the wheel's lParam is in screen coordinates (documented)
                if (e.wheelY != 0.0f) {
                    const int delta = static_cast<int>(e.wheelY * 120.0f);
                    Post(h, WM_MOUSEWHEEL, (static_cast<uint64_t>(static_cast<uint16_t>(delta)) << 16) | MouseKeys(e.mods), MakeLParam(sx, sy));
                }
                if (e.wheelX != 0.0f) {
                    const int delta = static_cast<int>(e.wheelX * 120.0f);
                    Post(h, WM_MOUSEHWHEEL, (static_cast<uint64_t>(static_cast<uint16_t>(delta)) << 16) | MouseKeys(e.mods), MakeLParam(sx, sy));
                }
                break;
            }
            case P::EventType::DropFile: {
                if (!w->acceptsFiles && !(w->exStyle & WS_EX_ACCEPTFILES)) break;
                if (drops.empty() || drops.back().first != w) drops.push_back({w, {}});
                drops.back().second.push_back(e.text);
                b->MouseState(&dropX, &dropY);
                break;
            }
            default: break;
        }
    }
    for (const auto& d : drops)
        if (void* drop = NewDropHandle(d.second, dropX, dropY)) Post(d.first, WM_DROPFILES, reinterpret_cast<uint64_t>(drop), 0);
}

bool Matches(const Message& m, void* hwnd, uint32_t lo, uint32_t hi) {
    if (hwnd && m.hwnd != hwnd) return false;
    if (lo == 0 && hi == 0) return true;
    return m.message >= lo && m.message <= hi;
}

void ToMsg(const Message& m, uint8_t* out) {
    std::memset(out, 0, 48);
    std::memcpy(out + 0, &m.hwnd, 8);
    std::memcpy(out + 8, &m.message, 4);
    std::memcpy(out + 16, &m.wParam, 8);
    std::memcpy(out + 24, &m.lParam, 8);
    std::memcpy(out + 32, &m.time, 4);
    std::memcpy(out + 36, &m.x, 4);
    std::memcpy(out + 40, &m.y, 4);
}

const WindowClass* FindClass(const char16_t* name) {
    const uintptr_t v = reinterpret_cast<uintptr_t>(name);
    for (const WindowClass& c : Classes()) {
        if (v < 0x10000) { if (c.atom == v) return &c; }
        else if (name && c.name == std::u16string(name)) return &c;
    }
    return nullptr;
}

// ---- classes ----
uint16_t WINAPI RegisterClassExW(const uint8_t* wc) {
    std::lock_guard<std::recursive_mutex> lock(GuiLock());
    WindowClass c;
    std::memcpy(&c.style, wc + 4, 4);
    std::memcpy(&c.proc, wc + 8, 8);
    const char16_t* name;
    std::memcpy(&name, wc + 64, 8);
    if (!name || !c.proc) { SetLastErrorValue(kErrorInvalidParameter); return 0; }
    c.name = reinterpret_cast<uintptr_t>(name) < 0x10000 ? u"#atom" : std::u16string(name);
    c.atom = static_cast<uint16_t>(0xC000 + Classes().size());
    Classes().push_back(c);
    return c.atom;
}
// WNDCLASSW (no cbSize): style at 0, lpfnWndProc at 8, lpszClassName at 64; copied into the Ex layout.
uint16_t WINAPI RegisterClassW(const uint8_t* wc) {
    uint8_t ex[80] = {0};
    std::memcpy(ex + 4, wc + 0, 4);    // style
    std::memcpy(ex + 8, wc + 8, 8);    // lpfnWndProc
    std::memcpy(ex + 64, wc + 64, 8);  // lpszClassName
    return RegisterClassExW(ex);
}
BOOL WINAPI UnregisterClassW(const char16_t*, void*) { return 1; }

// ---- windows ----
void* WINAPI CreateWindowExW(uint32_t exStyle, const char16_t* className, const char16_t* title, uint32_t style, int x,
                             int y, int width, int height, void* parent, void* menu, void* instance, void* param) {
    std::lock_guard<std::recursive_mutex> lock(GuiLock());
    const WindowClass* c = FindClass(className);
    if (!c) { SetLastErrorValue(1407); return nullptr; }  // ERROR_CANNOT_FIND_WND_CLASS
    auto* w = new GuiWindow;
    w->className = c->name;
    w->proc = c->proc;
    w->style = style;
    w->exStyle = exStyle;
    w->instance = instance;
    w->parent = parent;
    w->dc.window = w;
    // The size given is the outer size: the client area is what is left inside the frame.
    int fl, ft, fr, fb;
    FrameOf(style, fl, ft, fr, fb);
    const int outerW = width == CW_USEDEFAULT || width <= 0 ? 1280 : width;
    const int outerH = height == CW_USEDEFAULT || height <= 0 ? 720 : height;
    w->width = std::max(1, outerW - fl - fr);
    w->height = std::max(1, outerH - ft - fb);
    if (!(style & WS_CHILD)) {
        P::Backend* b = GuiBackend();
        if (!b) { delete w; SetLastErrorValue(kErrorNotEnoughMemory); return nullptr; }
        P::WindowDesc d;
        d.title = title ? Utf16ToUtf8(title) : std::string();
        d.width = w->width;
        d.height = w->height;
        if (x != CW_USEDEFAULT) { d.x = x + fl; d.y = y + ft; }
        d.resizable = (style & WS_THICKFRAME) != 0;
        d.opengl = true;
        d.hidden = (style & WS_VISIBLE) == 0;
        w->platform = b->MakeWindow(d);
        if (!w->platform) { delete w; SetLastErrorValue(kErrorNotEnoughMemory); return nullptr; }
    }
    Windows().push_back(w);
    // CREATESTRUCTW (x64): lpCreateParams 0, hInstance 8, hMenu 16, hwndParent 24, cy 32, cx 36, y 40, x 44, style 48,
    // lpszName 56, lpszClass 64, dwExStyle 72.
    uint8_t cs[80] = {0};
    std::memcpy(cs + 0, &param, 8);
    std::memcpy(cs + 8, &instance, 8);
    std::memcpy(cs + 16, &menu, 8);
    std::memcpy(cs + 24, &parent, 8);
    std::memcpy(cs + 32, &w->height, 4);
    std::memcpy(cs + 36, &w->width, 4);
    std::memcpy(cs + 40, &y, 4);
    std::memcpy(cs + 44, &x, 4);
    std::memcpy(cs + 48, &style, 4);
    std::memcpy(cs + 56, &title, 8);
    std::memcpy(cs + 64, &className, 8);
    std::memcpy(cs + 72, &exStyle, 4);
    const int64_t lp = reinterpret_cast<int64_t>(cs);
    if (!SendTo(w, WM_NCCREATE, 0, lp) || SendTo(w, WM_CREATE, 0, lp) == -1) {
        w->destroyed = true;
        w->platform.reset();
        return nullptr;
    }
    if (style & WS_VISIBLE) {
        SendTo(w, WM_SHOWWINDOW, 1, 0);
        w->sizeSent = true;
        SendTo(w, WM_SIZE, 0, MakeLParam(w->width, w->height));
    }
    return w;
}
void* WINAPI CreateWindowExA(uint32_t exStyle, const char* className, const char* title, uint32_t style, int x, int y,
                             int width, int height, void* parent, void* menu, void* instance, void* param) {
    const std::u16string cls = reinterpret_cast<uintptr_t>(className) < 0x10000 ? std::u16string() : Utf8ToUtf16(className);
    const std::u16string ttl = title ? Utf8ToUtf16(title) : std::u16string();
    const char16_t* c = reinterpret_cast<uintptr_t>(className) < 0x10000 ? reinterpret_cast<const char16_t*>(className) : cls.c_str();
    return CreateWindowExW(exStyle, c, title ? ttl.c_str() : nullptr, style, x, y, width, height, parent, menu, instance, param);
}

BOOL WINAPI DestroyWindow(void* hwnd) {
    GuiWindow* w = WindowOf(hwnd);
    if (!w) { SetLastErrorValue(1400); return 0; }  // ERROR_INVALID_WINDOW_HANDLE
    SendTo(w, WM_DESTROY, 0, 0);
    SendTo(w, WM_NCDESTROY, 0, 0);
    std::lock_guard<std::recursive_mutex> lock(GuiLock());
    w->destroyed = true;
    if (w->platform) w->platform->Hide();
    return 1;
}

int64_t WINAPI DefWindowProcW(void* hwnd, uint32_t msg, uint64_t wParam, int64_t lParam) {
    (void)lParam;
    switch (msg) {
        case WM_NCCREATE: return 1;
        case WM_CLOSE: DestroyWindow(hwnd); return 0;
        case WM_ERASEBKGND: return 1;
        case WM_SETICON: return SetWindowIcon(WindowOf(hwnd), wParam, reinterpret_cast<void*>(lParam));
        case WM_GETICON: {
            GuiWindow* w = WindowOf(hwnd);
            return w && wParam <= 1 ? reinterpret_cast<int64_t>(w->icons[wParam]) : 0;
        }
        case WM_SYSCOMMAND: if ((wParam & 0xFFF0) == SC_CLOSE) SendTo(WindowOf(hwnd), WM_CLOSE, 0, 0); return 0;
        default: return 0;
    }
}

BOOL WINAPI ShowWindow(void* hwnd, int cmd) {
    GuiWindow* w = WindowOf(hwnd);
    if (!w || !w->platform) return 0;
    const bool wasVisible = w->platform->IsVisible();
    switch (cmd) {
        case 0: w->platform->Hide(); break;                          // SW_HIDE
        case 2: case 6: case 7: w->platform->Minimize(); break;      // SW_SHOWMINIMIZED, SW_MINIMIZE, SW_SHOWMINNOACTIVE
        case 3: w->platform->Show(); break;                          // SW_SHOWMAXIMIZED (no maximise on the seam)
        case 9: w->platform->Restore(); w->platform->Show(); break;   // SW_RESTORE
        default: w->platform->Show(); break;
    }
    if (cmd != 0) {
        SendTo(w, WM_SHOWWINDOW, 1, 0);
        if (!w->sizeSent) { w->sizeSent = true; SendTo(w, WM_SIZE, 0, MakeLParam(w->width, w->height)); }
    }
    return wasVisible ? 1 : 0;
}
BOOL WINAPI UpdateWindow(void* hwnd) { return WindowOf(hwnd) ? 1 : 0; }

// ---- the queue ----
BOOL WINAPI PeekMessageW(uint8_t* msg, void* hwnd, uint32_t lo, uint32_t hi, uint32_t flags) {
    std::lock_guard<std::recursive_mutex> lock(GuiLock());
    Pump();
    auto& q = Queue();
    for (auto it = q.begin(); it != q.end(); ++it) {
        if (!Matches(*it, hwnd, lo, hi)) continue;
        if (msg) ToMsg(*it, msg);
        gLastMessageTime = it->time;
        if ((flags & PM_REMOVE) && it->keyVk) {  // the program reads a key message: its key state changes now
            const bool down = it->message == WM_KEYDOWN || it->message == WM_SYSKEYDOWN;
            SetKeyBits(gKeyState, it->keyVk, down);
            SetKeyBits(gKeyState, GenericVk(it->keyVk), down);
        }
        if (flags & PM_REMOVE) q.erase(it);
        return 1;
    }
    return 0;
}
BOOL WINAPI GetMessageW(uint8_t* msg, void* hwnd, uint32_t lo, uint32_t hi) {
    for (;;) {
        if (PeekMessageW(msg, hwnd, lo, hi, PM_REMOVE)) {
            uint32_t m;
            std::memcpy(&m, msg + 8, 4);
            return m == WM_QUIT ? 0 : 1;
        }
        if (P::Backend* b = GuiBackend()) b->WaitEvents(10);
        else usleep(10000);
    }
}
BOOL WINAPI TranslateMessage(const uint8_t* msg) {
    uint32_t m;
    std::memcpy(&m, msg + 8, 4);
    return (m == WM_KEYDOWN || m == WM_SYSKEYDOWN) ? 1 : 0;  // WM_CHAR already comes from the platform's text input
}
int64_t WINAPI DispatchMessageW(const uint8_t* msg) {
    void* hwnd;
    uint32_t m;
    uint64_t wp;
    int64_t lp;
    std::memcpy(&hwnd, msg + 0, 8);
    std::memcpy(&m, msg + 8, 4);
    std::memcpy(&wp, msg + 16, 8);
    std::memcpy(&lp, msg + 24, 8);
    GuiWindow* w = WindowOf(hwnd);
    return w ? SendTo(w, m, wp, lp) : 0;
}
void WINAPI PostQuitMessage(int code) {
    std::lock_guard<std::recursive_mutex> lock(GuiLock());
    Post(nullptr, WM_QUIT, static_cast<uint64_t>(static_cast<int64_t>(code)), 0);
}
BOOL WINAPI PostMessageW(void* hwnd, uint32_t msg, uint64_t wParam, int64_t lParam) {
    std::lock_guard<std::recursive_mutex> lock(GuiLock());
    Post(hwnd, msg, wParam, lParam);
    if (P::Backend* b = GuiBackend()) b->WakeWait();
    return 1;
}
int64_t WINAPI SendMessageW(void* hwnd, uint32_t msg, uint64_t wParam, int64_t lParam) {
    GuiWindow* w = WindowOf(hwnd);
    return w ? SendTo(w, msg, wParam, lParam) : 0;
}
DWORD WINAPI GetMessageTime() { return gLastMessageTime; }

// MsgWaitForMultipleObjectsEx: wakes for one of the objects (WAIT_OBJECT_0 + i) or for input in the queue
// (WAIT_OBJECT_0 + count), or times out.
DWORD WINAPI MsgWaitForMultipleObjectsEx(DWORD count, void* const* handles, DWORD ms, DWORD /*wakeMask*/, DWORD flags) {
    std::vector<std::shared_ptr<KernelObject>> objects;
    for (DWORD i = 0; i < count; ++i) {
        auto o = HandleObject(handles[i]);
        if (!o) { SetLastErrorValue(kErrorInvalidHandle); return kWaitFailed; }
        objects.push_back(o);
    }
    const bool waitAll = (flags & 0x1) != 0;  // MWMO_WAITALL
    const uint32_t start = NowMs();
    for (;;) {
        if (!objects.empty()) {
            const int which = WaitOn(objects, waitAll, 0);
            if (which >= 0) return kWaitObject0 + static_cast<DWORD>(which);
        }
        {
            std::lock_guard<std::recursive_mutex> lock(GuiLock());
            Pump();
            if (!Queue().empty()) return kWaitObject0 + count;
        }
        if (ms != kInfinite && NowMs() - start >= ms) return kWaitTimeout;
        if (P::Backend* b = GuiBackend()) b->WaitEvents(5);
        else usleep(5000);
    }
}

// ---- geometry ----
BOOL WINAPI GetClientRect(void* hwnd, int32_t* rect) {
    GuiWindow* w = WindowOf(hwnd);
    if (!w || !rect) return 0;
    int cw = w->width, ch = w->height;
    if (w->platform) w->platform->GetSize(cw, ch);
    rect[0] = 0; rect[1] = 0; rect[2] = cw; rect[3] = ch;
    return 1;
}
BOOL WINAPI GetWindowRect(void* hwnd, int32_t* rect) {
    GuiWindow* w = WindowOf(hwnd);
    if (!w || !rect) return 0;
    int x = 0, y = 0, cw = w->width, ch = w->height;
    if (w->platform) { w->platform->GetPosition(x, y); w->platform->GetSize(cw, ch); }
    int fl, ft, fr, fb;
    FrameOf(w->style, fl, ft, fr, fb);
    rect[0] = x - fl; rect[1] = y - ft; rect[2] = x + cw + fr; rect[3] = y + ch + fb;
    return 1;
}
BOOL WINAPI ClientToScreen(void* hwnd, int32_t* pt) {
    GuiWindow* w = WindowOf(hwnd);
    if (!w || !pt) return 0;
    int x = 0, y = 0;
    if (w->platform) w->platform->GetPosition(x, y);
    pt[0] += x; pt[1] += y;
    return 1;
}
BOOL WINAPI ScreenToClient(void* hwnd, int32_t* pt) {
    GuiWindow* w = WindowOf(hwnd);
    if (!w || !pt) return 0;
    int x = 0, y = 0;
    if (w->platform) w->platform->GetPosition(x, y);
    pt[0] -= x; pt[1] -= y;
    return 1;
}
BOOL WINAPI AdjustWindowRectEx(int32_t* rect, uint32_t style, BOOL /*menu*/, uint32_t /*exStyle*/) {
    if (!rect) { SetLastErrorValue(kErrorInvalidParameter); return 0; }
    int fl, ft, fr, fb;
    FrameOf(style, fl, ft, fr, fb);
    rect[0] -= fl; rect[1] -= ft; rect[2] += fr; rect[3] += fb;
    return 1;
}
BOOL WINAPI AdjustWindowRect(int32_t* rect, uint32_t style, BOOL menu) { return AdjustWindowRectEx(rect, style, menu, 0); }
BOOL WINAPI SetWindowPos(void* hwnd, void* /*after*/, int x, int y, int cx, int cy, uint32_t flags) {
    GuiWindow* w = WindowOf(hwnd);
    if (!w) return 0;
    constexpr uint32_t kNoSize = 0x1, kNoMove = 0x2, kShow = 0x40, kHide = 0x80;
    if (w->platform) {
        int fl, ft, fr, fb;
        FrameOf(w->style, fl, ft, fr, fb);
        if (!(flags & kNoMove)) w->platform->SetPosition(x + fl, y + ft);
        if (!(flags & kNoSize) && cx > 0 && cy > 0) {
            w->width = std::max(1, cx - fl - fr);
            w->height = std::max(1, cy - ft - fb);
            w->platform->SetSize(w->width, w->height);
        }
        if (flags & kShow) w->platform->Show();
        if (flags & kHide) w->platform->Hide();
    }
    return 1;
}
BOOL WINAPI MoveWindow(void* hwnd, int x, int y, int cx, int cy, BOOL) { return SetWindowPos(hwnd, nullptr, x, y, cx, cy, 0); }
BOOL WINAPI SetWindowTextW(void* hwnd, const char16_t* text) {
    GuiWindow* w = WindowOf(hwnd);
    if (!w) return 0;
    if (w->platform) w->platform->SetTitle(Utf16ToUtf8(text));
    return 1;
}
BOOL WINAPI IsWindow(void* hwnd) { return WindowOf(hwnd) ? 1 : 0; }
BOOL WINAPI IsWindowVisible(void* hwnd) {
    GuiWindow* w = WindowOf(hwnd);
    return w && w->platform && w->platform->IsVisible() ? 1 : 0;
}
BOOL WINAPI IsIconic(void* hwnd) {
    GuiWindow* w = WindowOf(hwnd);
    return w && w->platform && w->platform->IsMinimized() ? 1 : 0;
}

// ---- long values of a window ----
int64_t GetLong(void* hwnd, int index) {
    GuiWindow* w = WindowOf(hwnd);
    if (!w) return 0;
    switch (index) {
        case GWL_WNDPROC: return reinterpret_cast<int64_t>(w->proc);
        case GWL_HINSTANCE: return reinterpret_cast<int64_t>(w->instance);
        case GWL_HWNDPARENT: return reinterpret_cast<int64_t>(w->parent);
        case GWL_STYLE: return w->style;
        case GWL_EXSTYLE: return w->exStyle;
        case GWL_USERDATA: return w->userData;
        default: return 0;
    }
}
int64_t SetLong(void* hwnd, int index, int64_t value) {
    GuiWindow* w = WindowOf(hwnd);
    if (!w) return 0;
    const int64_t before = GetLong(hwnd, index);
    switch (index) {
        case GWL_WNDPROC: w->proc = reinterpret_cast<WndProc>(value); break;
        case GWL_STYLE: w->style = static_cast<uint32_t>(value); break;
        case GWL_EXSTYLE: w->exStyle = static_cast<uint32_t>(value); break;
        case GWL_USERDATA: w->userData = value; break;
        default: break;
    }
    return before;
}
int64_t WINAPI GetWindowLongPtrW(void* hwnd, int index) { return GetLong(hwnd, index); }
int64_t WINAPI SetWindowLongPtrW(void* hwnd, int index, int64_t value) { return SetLong(hwnd, index, value); }
int32_t WINAPI GetWindowLongW(void* hwnd, int index) { return static_cast<int32_t>(GetLong(hwnd, index)); }
int32_t WINAPI SetWindowLongW(void* hwnd, int index, int32_t value) { return static_cast<int32_t>(SetLong(hwnd, index, value)); }

// ---- device contexts ----
void* WINAPI GetDC(void* hwnd) {
    GuiWindow* w = WindowOf(hwnd);
    return w ? &w->dc : nullptr;
}
int WINAPI ReleaseDC(void*, void*) { return 1; }
void* WINAPI BeginPaint(void* hwnd, uint8_t* paint) {
    GuiWindow* w = WindowOf(hwnd);
    if (paint) std::memset(paint, 0, 72);  // PAINTSTRUCT
    if (!w) return nullptr;
    void* dc = &w->dc;
    if (paint) std::memcpy(paint, &dc, 8);
    return dc;
}
BOOL WINAPI EndPaint(void*, const uint8_t*) { return 1; }
BOOL WINAPI InvalidateRect(void* hwnd, const int32_t*, BOOL) {
    std::lock_guard<std::recursive_mutex> lock(GuiLock());
    if (WindowOf(hwnd)) Post(hwnd, WM_PAINT, 0, 0);
    return 1;
}
BOOL WINAPI ValidateRect(void*, const int32_t*) { return 1; }

// ---- input state ----
int16_t WINAPI GetKeyState(int vk) {
    const uint8_t code = static_cast<uint8_t>(vk & 0xFF);
    const uint8_t* table = (code >= 1 && code <= 6) ? gKeyDown : gKeyState;  // mouse buttons are not key messages
    return static_cast<int16_t>((table[code] & 0x80 ? 0x8000 : 0) | (table[code] & 1));
}
int16_t WINAPI GetAsyncKeyState(int vk) { return static_cast<int16_t>(gKeyDown[vk & 0xFF] & 0x80 ? 0x8000 : 0); }
BOOL WINAPI GetCursorPos(int32_t* pt) {
    P::Backend* b = GuiBackend();
    if (!pt || !b) return 0;
    int x = 0, y = 0;
    uint32_t buttons = 0;
    if (!b->GlobalMouseState(&x, &y, &buttons)) {
        b->MouseState(&x, &y);
        for (GuiWindow* w : Windows())
            if (w->platform && w->platform->IsFocused()) { int wx = 0, wy = 0; w->platform->GetPosition(wx, wy); x += wx; y += wy; break; }
    }
    pt[0] = x; pt[1] = y;
    return 1;
}
BOOL WINAPI SetCursorPos(int x, int y) {
    P::Backend* b = GuiBackend();
    if (!b) return 0;
    for (GuiWindow* w : Windows())
        if (w->platform && !w->destroyed) {
            int wx = 0, wy = 0;
            w->platform->GetPosition(wx, wy);
            b->WarpMouse(w->platform.get(), x - wx, y - wy);
            return 1;
        }
    return 0;
}
int WINAPI ShowCursor(BOOL show) {
    gCursorCount += show ? 1 : -1;
    if (P::Backend* b = GuiBackend()) b->ShowCursor(gCursorCount >= 0);
    return gCursorCount;
}
void* WINAPI LoadCursorW(void*, const char16_t* name) { return reinterpret_cast<void*>(0x30000 + (reinterpret_cast<uintptr_t>(name) & 0xFFFF)); }
void* WINAPI LoadCursorA(void*, const char* name) { return reinterpret_cast<void*>(0x30000 + (reinterpret_cast<uintptr_t>(name) & 0xFFFF)); }
void* WINAPI LoadIconW(void*, const char16_t* name) { return reinterpret_cast<void*>(0x40000 + (reinterpret_cast<uintptr_t>(name) & 0xFFFF)); }
void* WINAPI SetCursor(void* cursor) {
    static void* current = nullptr;
    void* before = current;
    current = cursor;
    return before;
}
void* FocusedWindow() {
    for (GuiWindow* w : Windows())
        if (w->platform && !w->destroyed && w->platform->IsFocused()) return w;
    for (GuiWindow* w : Windows())
        if (w->platform && !w->destroyed) return w;
    return nullptr;
}
void* WINAPI GetForegroundWindow() { return FocusedWindow(); }
void* WINAPI GetActiveWindow() { return FocusedWindow(); }
void* WINAPI GetFocus() { return FocusedWindow(); }
BOOL WINAPI SetForegroundWindow(void* hwnd) {
    GuiWindow* w = WindowOf(hwnd);
    if (w && w->platform) { w->platform->Raise(); w->platform->SetInputFocus(); }
    return w ? 1 : 0;
}
void* WINAPI SetFocus(void* hwnd) {
    void* before = FocusedWindow();
    SetForegroundWindow(hwnd);
    return before;
}
void* WINAPI SetActiveWindow(void* hwnd) { return SetFocus(hwnd); }
void* WINAPI SetCapture(void* hwnd) { void* b = gCapture; gCapture = hwnd; return b; }
BOOL WINAPI ReleaseCapture() { gCapture = nullptr; return 1; }
void* WINAPI GetCapture() { return gCapture; }
BOOL WINAPI ClipCursor(const int32_t*) { return 1; }
uint32_t WINAPI GetDoubleClickTime() { return 500; }  // Windows' documented default

// MapVirtualKeyW: MAPVK_VK_TO_VSC (0), MAPVK_VSC_TO_VK (1), MAPVK_VK_TO_CHAR (2), MAPVK_VSC_TO_VK_EX (3).
uint32_t WINAPI MapVirtualKeyW(uint32_t code, uint32_t type) {
    for (int k = 1; k < P::kKeyCount; ++k) {
        const P::Key key = static_cast<P::Key>(k);
        const uint8_t vk = VkOf(key);
        if (!vk) continue;
        int scan = 0;
        bool ext = false;
        ScanOf(key, scan, ext);
        if (type == 0 && (vk == code || GenericVk(vk) == code)) return static_cast<uint32_t>(scan);
        if ((type == 1 || type == 3) && static_cast<uint32_t>(scan) == code) return type == 1 ? GenericVk(vk) : vk;
        if (type == 2 && vk == code) {
            if (vk >= 'A' && vk <= 'Z') return vk;
            if (vk >= '0' && vk <= '9') return vk;
            return vk == 0x20 ? ' ' : 0;
        }
    }
    return 0;
}

// Keyboard layouts (round 6): there is one, US English. GetKeyboardLayout gives its HKL, 0x04090409 (the language id
// 0x0409 in both halves, as Microsoft documents an HKL's low word to be the language). VkKeyScanExW / VkKeyScanW give
// the virtual key in the low byte and the shift state in the high byte (1 = Shift) of the key that types a character
// on that layout, -1 when no key does; MapVirtualKeyExW adds MAPVK_VK_TO_VSC_EX (4: the scan code with 0xE0 in the
// high byte for an extended key) to MapVirtualKeyW's types. The US layout's keys follow Microsoft's "Virtual-Key
// Codes" page (VK_OEM_1 0xBA ... VK_OEM_7 0xDE).
void* WINAPI GetKeyboardLayout(DWORD /*thread*/) { return reinterpret_cast<void*>(static_cast<uintptr_t>(0x04090409)); }
int16_t WINAPI VkKeyScanW(char16_t ch) {
    if (ch >= u'a' && ch <= u'z') return static_cast<int16_t>(ch - u'a' + 'A');
    if (ch >= u'A' && ch <= u'Z') return static_cast<int16_t>(0x100 | ch);
    if (ch >= u'0' && ch <= u'9') return static_cast<int16_t>(ch);
    struct Pair { char16_t plain, shifted; uint8_t vk; };
    static const Pair kKeys[] = {
        {u'1', u'!', '1'}, {u'2', u'@', '2'}, {u'3', u'#', '3'}, {u'4', u'$', '4'}, {u'5', u'%', '5'},
        {u'6', u'^', '6'}, {u'7', u'&', '7'}, {u'8', u'*', '8'}, {u'9', u'(', '9'}, {u'0', u')', '0'},
        {u';', u':', 0xBA}, {u'=', u'+', 0xBB}, {u',', u'<', 0xBC}, {u'-', u'_', 0xBD}, {u'.', u'>', 0xBE},
        {u'/', u'?', 0xBF}, {u'`', u'~', 0xC0}, {u'[', u'{', 0xDB}, {u'\\', u'|', 0xDC}, {u']', u'}', 0xDD},
        {u'\'', u'"', 0xDE}, {u' ', 0, 0x20}, {u'\t', 0, 0x09}, {u'\r', 0, 0x0D}, {0x1B, 0, 0x1B}, {u'\b', 0, 0x08},
    };
    for (const Pair& k : kKeys) {
        if (ch == k.plain) return static_cast<int16_t>(k.vk);
        if (k.shifted && ch == k.shifted) return static_cast<int16_t>(0x100 | k.vk);
    }
    return -1;
}
int16_t WINAPI VkKeyScanExW(char16_t ch, void* /*layout*/) { return VkKeyScanW(ch); }
int16_t WINAPI VkKeyScanA(char ch) { return VkKeyScanW(static_cast<unsigned char>(ch)); }
uint32_t WINAPI MapVirtualKeyExW(uint32_t code, uint32_t type, void* /*layout*/) {
    if (type != 4) return MapVirtualKeyW(code, type);
    for (int k = 1; k < P::kKeyCount; ++k) {
        const P::Key key = static_cast<P::Key>(k);
        const uint8_t vk = VkOf(key);
        if (!vk || (vk != code && GenericVk(vk) != code)) continue;
        int scan = 0;
        bool ext = false;
        ScanOf(key, scan, ext);
        return static_cast<uint32_t>(scan) | (ext ? 0xE000u : 0u);
    }
    return 0;
}
uint32_t WINAPI MapVirtualKeyA(uint32_t code, uint32_t type) { return MapVirtualKeyW(code, type); }

// GetSystemMetrics: the screen size (SM_CXSCREEN 0, SM_CYSCREEN 1, SM_CXVIRTUALSCREEN 78, SM_CYVIRTUALSCREEN 79,
// SM_CMONITORS 80); frame sizes are 0 (windows have no frame here).
int WINAPI GetSystemMetrics(int index) {
    P::Backend* b = GuiBackend();
    P::DisplayInfo d;
    const bool have = b && b->DisplayAt(0, d);
    switch (index) {
        case 0: case 78: return have ? d.w : 1920;
        case 1: case 79: return have ? d.h : 1080;
        case 80: return b ? std::max(1, b->DisplayCount()) : 1;
        case 4: return 23;           // SM_CYCAPTION
        case 11: case 12: return 32; // SM_CXICON, SM_CYICON
        case 49: case 50: return 16; // SM_CXSMICON, SM_CYSMICON
        case 5: case 6: return 1;    // SM_CXBORDER, SM_CYBORDER
        case 32: case 33: return 4;  // SM_CXSIZEFRAME, SM_CYSIZEFRAME
        case 92: return 4;           // SM_CXPADDEDBORDER
        default: return 0;
    }
}

int WINAPI MessageBoxW(void*, const char16_t* text, const char16_t* caption, uint32_t) {
    std::fprintf(stderr, "okay-winrun: message box \"%s\": %s\n", caption ? Utf16ToUtf8(caption).c_str() : "",
                 text ? Utf16ToUtf8(text).c_str() : "");
    return 1;  // IDOK
}
int WINAPI MessageBoxA(void*, const char* text, const char* caption, uint32_t) {
    std::fprintf(stderr, "okay-winrun: message box \"%s\": %s\n", caption ? caption : "", text ? text : "");
    return 1;
}
BOOL WINAPI SetProcessDPIAware() { return 1; }
BOOL WINAPI SetProcessDpiAwarenessContext(void*) { return 1; }
BOOL WINAPI RegisterRawInputDevices(const void*, uint32_t, uint32_t) { return 1; }  // raw input is not delivered (yet)

const Export kUserExports[] = {
    {"user32.dll", "RegisterClassExW", reinterpret_cast<void*>(&RegisterClassExW)},
    {"user32.dll", "RegisterClassW", reinterpret_cast<void*>(&RegisterClassW)},
    {"user32.dll", "UnregisterClassW", reinterpret_cast<void*>(&UnregisterClassW)},
    {"user32.dll", "CreateWindowExW", reinterpret_cast<void*>(&CreateWindowExW)},
    {"user32.dll", "CreateWindowExA", reinterpret_cast<void*>(&CreateWindowExA)},
    {"user32.dll", "DestroyWindow", reinterpret_cast<void*>(&DestroyWindow)},
    {"user32.dll", "DefWindowProcW", reinterpret_cast<void*>(&DefWindowProcW)},
    {"user32.dll", "DefWindowProcA", reinterpret_cast<void*>(&DefWindowProcW)},
    {"user32.dll", "ShowWindow", reinterpret_cast<void*>(&ShowWindow)},
    {"user32.dll", "UpdateWindow", reinterpret_cast<void*>(&UpdateWindow)},
    {"user32.dll", "PeekMessageW", reinterpret_cast<void*>(&PeekMessageW)},
    {"user32.dll", "PeekMessageA", reinterpret_cast<void*>(&PeekMessageW)},
    {"user32.dll", "GetMessageW", reinterpret_cast<void*>(&GetMessageW)},
    {"user32.dll", "GetMessageA", reinterpret_cast<void*>(&GetMessageW)},
    {"user32.dll", "TranslateMessage", reinterpret_cast<void*>(&TranslateMessage)},
    {"user32.dll", "DispatchMessageW", reinterpret_cast<void*>(&DispatchMessageW)},
    {"user32.dll", "DispatchMessageA", reinterpret_cast<void*>(&DispatchMessageW)},
    {"user32.dll", "PostQuitMessage", reinterpret_cast<void*>(&PostQuitMessage)},
    {"user32.dll", "PostMessageW", reinterpret_cast<void*>(&PostMessageW)},
    {"user32.dll", "SendMessageW", reinterpret_cast<void*>(&SendMessageW)},
    {"user32.dll", "GetMessageTime", reinterpret_cast<void*>(&GetMessageTime)},
    {"user32.dll", "MsgWaitForMultipleObjectsEx", reinterpret_cast<void*>(&MsgWaitForMultipleObjectsEx)},
    {"user32.dll", "GetClientRect", reinterpret_cast<void*>(&GetClientRect)},
    {"user32.dll", "GetWindowRect", reinterpret_cast<void*>(&GetWindowRect)},
    {"user32.dll", "ClientToScreen", reinterpret_cast<void*>(&ClientToScreen)},
    {"user32.dll", "ScreenToClient", reinterpret_cast<void*>(&ScreenToClient)},
    {"user32.dll", "AdjustWindowRect", reinterpret_cast<void*>(&AdjustWindowRect)},
    {"user32.dll", "AdjustWindowRectEx", reinterpret_cast<void*>(&AdjustWindowRectEx)},
    {"user32.dll", "SetWindowPos", reinterpret_cast<void*>(&SetWindowPos)},
    {"user32.dll", "MoveWindow", reinterpret_cast<void*>(&MoveWindow)},
    {"user32.dll", "SetWindowTextW", reinterpret_cast<void*>(&SetWindowTextW)},
    {"user32.dll", "IsWindow", reinterpret_cast<void*>(&IsWindow)},
    {"user32.dll", "IsWindowVisible", reinterpret_cast<void*>(&IsWindowVisible)},
    {"user32.dll", "IsIconic", reinterpret_cast<void*>(&IsIconic)},
    {"user32.dll", "GetWindowLongPtrW", reinterpret_cast<void*>(&GetWindowLongPtrW)},
    {"user32.dll", "SetWindowLongPtrW", reinterpret_cast<void*>(&SetWindowLongPtrW)},
    {"user32.dll", "GetWindowLongW", reinterpret_cast<void*>(&GetWindowLongW)},
    {"user32.dll", "SetWindowLongW", reinterpret_cast<void*>(&SetWindowLongW)},
    {"user32.dll", "GetDC", reinterpret_cast<void*>(&GetDC)},
    {"user32.dll", "ReleaseDC", reinterpret_cast<void*>(&ReleaseDC)},
    {"user32.dll", "BeginPaint", reinterpret_cast<void*>(&BeginPaint)},
    {"user32.dll", "EndPaint", reinterpret_cast<void*>(&EndPaint)},
    {"user32.dll", "InvalidateRect", reinterpret_cast<void*>(&InvalidateRect)},
    {"user32.dll", "ValidateRect", reinterpret_cast<void*>(&ValidateRect)},
    {"user32.dll", "GetKeyState", reinterpret_cast<void*>(&GetKeyState)},
    {"user32.dll", "GetAsyncKeyState", reinterpret_cast<void*>(&GetAsyncKeyState)},
    {"user32.dll", "GetCursorPos", reinterpret_cast<void*>(&GetCursorPos)},
    {"user32.dll", "SetCursorPos", reinterpret_cast<void*>(&SetCursorPos)},
    {"user32.dll", "ShowCursor", reinterpret_cast<void*>(&ShowCursor)},
    {"user32.dll", "LoadCursorW", reinterpret_cast<void*>(&LoadCursorW)},
    {"user32.dll", "LoadCursorA", reinterpret_cast<void*>(&LoadCursorA)},
    {"user32.dll", "LoadIconW", reinterpret_cast<void*>(&LoadIconW)},
    {"user32.dll", "SetCursor", reinterpret_cast<void*>(&SetCursor)},
    {"user32.dll", "GetForegroundWindow", reinterpret_cast<void*>(&GetForegroundWindow)},
    {"user32.dll", "GetActiveWindow", reinterpret_cast<void*>(&GetActiveWindow)},
    {"user32.dll", "GetFocus", reinterpret_cast<void*>(&GetFocus)},
    {"user32.dll", "SetForegroundWindow", reinterpret_cast<void*>(&SetForegroundWindow)},
    {"user32.dll", "SetFocus", reinterpret_cast<void*>(&SetFocus)},
    {"user32.dll", "SetActiveWindow", reinterpret_cast<void*>(&SetActiveWindow)},
    {"user32.dll", "SetCapture", reinterpret_cast<void*>(&SetCapture)},
    {"user32.dll", "ReleaseCapture", reinterpret_cast<void*>(&ReleaseCapture)},
    {"user32.dll", "GetCapture", reinterpret_cast<void*>(&GetCapture)},
    {"user32.dll", "ClipCursor", reinterpret_cast<void*>(&ClipCursor)},
    {"user32.dll", "GetDoubleClickTime", reinterpret_cast<void*>(&GetDoubleClickTime)},
    {"user32.dll", "MapVirtualKeyW", reinterpret_cast<void*>(&MapVirtualKeyW)},
    {"user32.dll", "MapVirtualKeyA", reinterpret_cast<void*>(&MapVirtualKeyA)},
    {"user32.dll", "MapVirtualKeyExW", reinterpret_cast<void*>(&MapVirtualKeyExW)},
    {"user32.dll", "GetKeyboardLayout", reinterpret_cast<void*>(&GetKeyboardLayout)},
    {"user32.dll", "VkKeyScanW", reinterpret_cast<void*>(&VkKeyScanW)},
    {"user32.dll", "VkKeyScanA", reinterpret_cast<void*>(&VkKeyScanA)},
    {"user32.dll", "VkKeyScanExW", reinterpret_cast<void*>(&VkKeyScanExW)},
    {"user32.dll", "GetSystemMetrics", reinterpret_cast<void*>(&GetSystemMetrics)},
    {"user32.dll", "MessageBoxW", reinterpret_cast<void*>(&MessageBoxW)},
    {"user32.dll", "MessageBoxA", reinterpret_cast<void*>(&MessageBoxA)},
    {"user32.dll", "SetProcessDPIAware", reinterpret_cast<void*>(&SetProcessDPIAware)},
    {"user32.dll", "SetProcessDpiAwarenessContext", reinterpret_cast<void*>(&SetProcessDpiAwarenessContext)},
    {"user32.dll", "RegisterRawInputDevices", reinterpret_cast<void*>(&RegisterRawInputDevices)},
};
const RegisterExports<sizeof(kUserExports) / sizeof(kUserExports[0])> gUserExports(kUserExports);

}  // namespace

P::Backend* GuiBackend() {
    static P::Backend* backend = [] {
        P::Backend* b = P::Default();
        P::InitFlags f;
        f.audio = false;
        f.gamepad = false;
        if (!b || !b->Init(f)) {
            std::fprintf(stderr, "okay-winrun: no display for windows (%s)\n", b ? b->LastError().c_str() : "no platform layer");
            return static_cast<P::Backend*>(nullptr);
        }
        b->StartTextInput();
        return b;
    }();
    return backend;
}

std::vector<GuiWindow*> LiveWindows() {
    std::lock_guard<std::recursive_mutex> lock(GuiLock());
    std::vector<GuiWindow*> out;
    for (GuiWindow* w : Windows())
        if (!w->destroyed) out.push_back(w);
    return out;
}

GuiWindow* WindowOf(void* hwnd) {
    std::lock_guard<std::recursive_mutex> lock(GuiLock());
    for (GuiWindow* w : Windows())
        if (w == hwnd && !w->destroyed) return w;
    return nullptr;
}

GuiWindow* WindowOfDC(void* hdc) {
    std::lock_guard<std::recursive_mutex> lock(GuiLock());
    for (GuiWindow* w : Windows())
        if (&w->dc == hdc && !w->destroyed) return w;
    return nullptr;
}

int64_t SendTo(GuiWindow* w, uint32_t msg, uint64_t wParam, int64_t lParam) {
    if (!w || !w->proc) return 0;
    return w->proc(w, msg, wParam, lParam);
}

}  // namespace okaywinrun
