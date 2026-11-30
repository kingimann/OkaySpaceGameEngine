#pragma once
// OkayInput stage 6, the Windows part of virtual output (docs/engine/input_plan.md sections 9, 11, 13.5).
//
//   SendInputSink   sends our events with SendInput. Every INPUT carries dwExtraInfo = vout::kTag; Windows also marks
//                   them injected and we never try to hide that.
//   Hooks           WH_KEYBOARD_LL and WH_MOUSE_LL on a thread of their own with a message loop. Installed only while
//                   virtual output is on (the caller starts them after Enable and stops them at Disable). The callbacks
//                   ask VirtualOutput::OnHookKey / OnHookMouse and return at once; they never send anything.
//   InstallCrashRelease   an unhandled-exception filter and a console control handler (Ctrl+C, closing the console,
//                   logoff, shutdown) that release every key and button we hold. Best effort.
//
// Not done here, on purpose: no UIAccess, no elevation, no driver, no change to any system setting. Our input does not
// reach a program that runs as administrator when we do not (UIPI).
// Written from Microsoft's documentation of SendInput, INPUT, KEYBDINPUT, MOUSEINPUT, SetWindowsHookExW,
// LowLevelKeyboardProc, LowLevelMouseProc, CallNextHookEx, GetMessageW, PostThreadMessageW, CreateThread,
// SetUnhandledExceptionFilter and SetConsoleCtrlHandler. Built only for Windows (okayinput/CMakeLists.txt).
#include "okay/Input/VirtualOutput.hpp"
#include <string>

namespace okay::vout::win32 {

class SendInputSink final : public OutputSink {
public:
    bool Send(const OutEvent* events, std::size_t count) override;
    const char* Name() const override { return "Windows SendInput"; }
    /// Events SendInput did not take (UIPI, or another program blocking input), since the start.
    unsigned long Refused() const { return m_refused; }
private:
    unsigned long m_refused = 0;
};

/// The low-level hooks. One set per process (the callbacks find `vo` through a process-wide pointer).
class Hooks {
public:
    ~Hooks() { Stop(); }
    /// Start the hook thread and install the hooks. False (and `error`) when Windows refused.
    bool Start(VirtualOutput& vo, std::string* error = nullptr);
    /// Remove the hooks and end the thread. Safe to call twice.
    void Stop();
    bool Running() const { return m_thread != nullptr; }
private:
    void* m_thread = nullptr;
    unsigned long m_threadId = 0;
};

/// Release `vo`'s keys and buttons if the program crashes or its console is closed (null: stop doing that).
void InstallCrashRelease(VirtualOutput* vo);

} // namespace okay::vout::win32
