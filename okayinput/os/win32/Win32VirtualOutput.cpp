// OkayInput stage 6: the Windows SendInput sink, the low-level hooks and the crash release (Win32VirtualOutput.hpp).
// Written from Microsoft's documentation of the calls named in the header; the event-to-INPUT rules are vout::ToWinInput
// (pure, tested on Linux by virtual_output_pure). Nothing here hides injected input or changes a system setting.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "Win32VirtualOutput.hpp"
#include <atomic>
#include <vector>

namespace okay::vout::win32 {

// Our constants must be the SDK's (they are written out in VirtualOutput.hpp so the logic is tested without Windows).
static_assert(winflag::InputMouse == INPUT_MOUSE && winflag::InputKeyboard == INPUT_KEYBOARD, "INPUT type");
static_assert(winflag::KeyExtended == KEYEVENTF_EXTENDEDKEY && winflag::KeyUp == KEYEVENTF_KEYUP && winflag::KeyScanCode == KEYEVENTF_SCANCODE, "KEYEVENTF");
static_assert(winflag::MouseMove == MOUSEEVENTF_MOVE && winflag::LeftDown == MOUSEEVENTF_LEFTDOWN && winflag::LeftUp == MOUSEEVENTF_LEFTUP &&
              winflag::RightDown == MOUSEEVENTF_RIGHTDOWN && winflag::RightUp == MOUSEEVENTF_RIGHTUP &&
              winflag::MiddleDown == MOUSEEVENTF_MIDDLEDOWN && winflag::MiddleUp == MOUSEEVENTF_MIDDLEUP &&
              winflag::XDown == MOUSEEVENTF_XDOWN && winflag::XUp == MOUSEEVENTF_XUP && winflag::Wheel == MOUSEEVENTF_WHEEL, "MOUSEEVENTF");
static_assert(winflag::XButton1 == XBUTTON1 && winflag::XButton2 == XBUTTON2 && winflag::WheelDelta == WHEEL_DELTA, "mouseData");
static_assert(vk::Pause == VK_PAUSE && vk::Cancel == VK_CANCEL && vk::LShift == VK_LSHIFT && vk::RControl == VK_RCONTROL &&
              vk::LMenu == VK_LMENU && vk::Shift == VK_SHIFT && vk::Control == VK_CONTROL && vk::Menu == VK_MENU, "virtual keys");

bool SendInputSink::Send(const OutEvent* events, std::size_t count) {
    std::vector<INPUT> in;
    in.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        WinInput w;
        if (!ToWinInput(events[i], w)) continue;
        INPUT x;
        ZeroMemory(&x, sizeof x);
        x.type = w.type;
        if (w.type == INPUT_KEYBOARD) {
            x.ki.wVk = w.wVk;
            x.ki.wScan = w.wScan;
            x.ki.dwFlags = w.flags;
            x.ki.time = 0;
            x.ki.dwExtraInfo = (ULONG_PTR)kTag;   // the loop guard: our hooks and programs know it is ours
        } else {
            x.mi.dx = w.dx;
            x.mi.dy = w.dy;
            x.mi.mouseData = (DWORD)w.mouseData;   // a negative wheel amount is stored as its two's complement, as documented
            x.mi.dwFlags = w.flags;
            x.mi.time = 0;
            x.mi.dwExtraInfo = (ULONG_PTR)kTag;
        }
        in.push_back(x);
    }
    if (in.empty()) return true;
    const UINT sent = SendInput((UINT)in.size(), in.data(), (int)sizeof(INPUT));
    if (sent < in.size()) { m_refused += (unsigned long)(in.size() - sent); return false; }
    return true;
}

// ---- Hooks -------------------------------------------------------------------------------------------------------------

namespace {

std::atomic<VirtualOutput*> g_vo{nullptr};
std::atomic<VirtualOutput*> g_crashVo{nullptr};

LRESULT CALLBACK KeyboardProc(int code, WPARAM wParam, LPARAM lParam) {
    if (code == HC_ACTION) {
        if (VirtualOutput* vo = g_vo.load()) {
            const KBDLLHOOKSTRUCT* k = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lParam);
            HookKey h;
            h.vkCode = (std::uint16_t)k->vkCode;
            h.scan = (std::uint16_t)k->scanCode;
            h.extended = (k->flags & LLKHF_EXTENDED) != 0;
            h.up = (k->flags & LLKHF_UP) != 0 || wParam == WM_KEYUP || wParam == WM_SYSKEYUP;
            h.injected = (k->flags & LLKHF_INJECTED) != 0;
            h.extraInfo = (std::uintptr_t)k->dwExtraInfo;
            if (vo->OnHookKey(h) == HookVerdict::Swallow) return 1;   // documented: non-zero stops the key here
        }
    }
    return CallNextHookEx(nullptr, code, wParam, lParam);
}

LRESULT CALLBACK MouseProc(int code, WPARAM wParam, LPARAM lParam) {
    if (code == HC_ACTION) {
        if (VirtualOutput* vo = g_vo.load()) {
            const MSLLHOOKSTRUCT* m = reinterpret_cast<const MSLLHOOKSTRUCT*>(lParam);
            HookMouse h;
            h.injected = (m->flags & LLMHF_INJECTED) != 0;
            h.extraInfo = (std::uintptr_t)m->dwExtraInfo;
            vo->OnHookMouse(h);   // counted only; the mouse is never swallowed
        }
    }
    return CallNextHookEx(nullptr, code, wParam, lParam);
}

struct StartInfo {
    HANDLE ready = nullptr;
    bool ok = false;
    DWORD error = 0;
};

DWORD WINAPI HookThread(LPVOID p) {
    StartInfo* si = static_cast<StartInfo*>(p);
    MSG msg;
    PeekMessageW(&msg, nullptr, WM_USER, WM_USER, PM_NOREMOVE);   // make this thread's message queue before anyone posts
    HINSTANCE self = GetModuleHandleW(nullptr);
    HHOOK kb = SetWindowsHookExW(WH_KEYBOARD_LL, KeyboardProc, self, 0);
    HHOOK ms = kb ? SetWindowsHookExW(WH_MOUSE_LL, MouseProc, self, 0) : nullptr;
    si->ok = kb && ms;
    si->error = si->ok ? 0 : GetLastError();
    if (!si->ok) { if (kb) UnhookWindowsHookEx(kb); }
    SetEvent(si->ready);   // `si` belongs to Start and must not be touched after this
    if (!kb || !ms) return 1;
    // Low-level hooks are called through this thread's message loop.
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    UnhookWindowsHookEx(ms);
    UnhookWindowsHookEx(kb);
    return 0;
}

} // namespace

bool Hooks::Start(VirtualOutput& vo, std::string* error) {
    if (m_thread) return true;
    VirtualOutput* expected = nullptr;
    if (!g_vo.compare_exchange_strong(expected, &vo) && expected != &vo) {
        if (error) *error = "the hooks are already running for another output";
        return false;
    }
    StartInfo si;
    si.ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!si.ready) { g_vo.store(nullptr); if (error) *error = "CreateEvent failed"; return false; }
    DWORD id = 0;
    HANDLE t = CreateThread(nullptr, 0, HookThread, &si, 0, &id);
    if (!t) { CloseHandle(si.ready); g_vo.store(nullptr); if (error) *error = "CreateThread failed"; return false; }
    WaitForSingleObject(si.ready, INFINITE);
    CloseHandle(si.ready);
    if (!si.ok) {
        WaitForSingleObject(t, INFINITE);
        CloseHandle(t);
        g_vo.store(nullptr);
        if (error) *error = "SetWindowsHookEx failed (error " + std::to_string((unsigned long)si.error) + ")";
        return false;
    }
    m_thread = t;
    m_threadId = id;
    return true;
}

void Hooks::Stop() {
    if (!m_thread) return;
    PostThreadMessageW(m_threadId, WM_QUIT, 0, 0);
    WaitForSingleObject((HANDLE)m_thread, 5000);
    CloseHandle((HANDLE)m_thread);
    m_thread = nullptr;
    m_threadId = 0;
    g_vo.store(nullptr);
}

// ---- Crash release -----------------------------------------------------------------------------------------------------

namespace {

LPTOP_LEVEL_EXCEPTION_FILTER g_prevFilter = nullptr;

LONG WINAPI CrashFilter(EXCEPTION_POINTERS* info) {
    if (VirtualOutput* vo = g_crashVo.exchange(nullptr)) vo->EmergencyRelease();
    return g_prevFilter ? g_prevFilter(info) : EXCEPTION_CONTINUE_SEARCH;
}

BOOL WINAPI ConsoleHandler(DWORD type) {
    // The console window is closing, or the user logs off or shuts down: Windows ends the process right after.
    if (type == CTRL_CLOSE_EVENT || type == CTRL_LOGOFF_EVENT || type == CTRL_SHUTDOWN_EVENT)
        if (VirtualOutput* vo = g_crashVo.load()) vo->EmergencyRelease();
    return FALSE;   // let the other handlers (the program's own Ctrl+C handler) and the default run
}

} // namespace

void InstallCrashRelease(VirtualOutput* vo) {
    static bool installed = false;
    g_crashVo.store(vo);
    if (vo && !installed) {
        installed = true;
        g_prevFilter = SetUnhandledExceptionFilter(CrashFilter);
        SetConsoleCtrlHandler(ConsoleHandler, TRUE);
    }
}

} // namespace okay::vout::win32
