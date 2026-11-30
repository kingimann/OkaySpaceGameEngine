#pragma once
// OkayInput stage 6: keyboard and mouse virtual output (docs/engine/input_plan.md sections 9, 11 and 13.5).
//
// What it is: the remapping engine's output to OTHER programs. A pad button mapped to a key (or a real key mapped to
// another key) becomes a real key press that every program sees, sent through Windows' SendInput. Stage 5 (engine side)
// only fed our own game; this is the part that reaches the system.
//
// The parts, all pure and portable here (the Windows calls are in okayinput/os/win32/Win32VirtualOutput.cpp):
//   - OutputSink        where the events go: the Windows SendInput sink, or a fake sink that records them (tests, and
//                       the Linux build of okay-input-cli: nothing system-wide is ever sent on Linux).
//   - VirtualOutput     the controller between the remapping engine and the sink. It is OFF until Enable() is called
//                       (an explicit setting or flag, never by default), keeps a held count for every key and mouse
//                       button it pressed, and releases all of them on Disable, on a profile change, on exit, on a crash
//                       (best effort) and on the panic hotkey.
//   - The hook decision  OnHookKey / OnHookMouse are what the low-level keyboard and mouse hooks call. They are only used
//                       while virtual output is on. They (1) ignore every event that carries our own tag (kTag in
//                       dwExtraInfo: the loop guard, so what we send is never read back as a press), (2) watch for the
//                       panic hotkey Ctrl+Alt+Pause (checked first, never swallowed, never remappable), and (3) swallow a
//                       real key only when the profile names it (keyboard-block / keyboard-map) and only while on.
//   - The Windows tables a key code of ours (Input's key codes) to the Windows scan code (set 1), extended flag and
//                       virtual-key code, both ways, and an event to the INPUT fields SendInput takes.
//
// Honest limits (also in the plan): injected input is marked injected by Windows (LLKHF_INJECTED / LLMHF_INJECTED) and
// we do not hide it; games with anti-cheat may ignore, block or flag it. SendInput does not reach a program that runs as
// administrator when we do not (UIPI); we never elevate and ask for no UIAccess. No driver, no system setting changes.
// Relative mouse moves go through the Windows pointer speed and "enhance pointer precision" settings.
//
// Threads: the hook thread calls OnHookKey / OnHookMouse; everything that SENDS runs on the caller's thread through
// Flush (called by ApplyPadFrame, Pump, Disable ...). The hook never sends: it only decides and queues, so it returns fast.
// A small spin lock of our own guards the state (no <mutex>: the MinGW "win32" thread model has none, CLAUDE.md 21a).
//
// Written for this project from Microsoft's public documentation of SendInput, INPUT, KEYBDINPUT, MOUSEINPUT,
// SetWindowsHookEx, LowLevelKeyboardProc / KBDLLHOOKSTRUCT and LowLevelMouseProc / MSLLHOOKSTRUCT, the "Keyboard scan
// code specification" (set 1 make codes) and the virtual-key code list, and our own plan. No code from any other
// remapping program or library was read or used.
#include "okay/Math/Vec2.hpp"
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace okay {

struct PadRemapProfile;

namespace vout {

/// Our tag, put in dwExtraInfo of every event we send ("OKI6"). The hooks ignore events that carry it.
constexpr std::uintptr_t kTag = 0x4F4B4936u;

// ---- Windows key tables (pure) ---------------------------------------------------------------------------------------

/// A key as Windows knows it: the set 1 make code, whether it carries the E0 (extended) prefix, and the virtual-key code.
struct WinKey {
    std::uint16_t scan = 0;
    bool extended = false;
    std::uint16_t vk = 0;
};
/// Windows virtual-key codes the hook logic needs by name (values from Microsoft's virtual-key code list).
namespace vk {
constexpr std::uint16_t Cancel = 0x03, Shift = 0x10, Control = 0x11, Menu = 0x12, Pause = 0x13;
constexpr std::uint16_t LShift = 0xA0, RShift = 0xA1, LControl = 0xA2, RControl = 0xA3, LMenu = 0xA4, RMenu = 0xA5;
} // namespace vk

/// The Windows key for one of Input's key codes (Input::KeyFromName). False for a code with no key (0, unknown).
/// Letters and digits are the key at that place on a US keyboard (scan codes are positions, as the engine's own keys).
/// The "either side" codes (KeyShift, KeyCtrl, KeyAlt, KeyCmd) send the left key. Pause has no plain scan code: it is
/// sent by its virtual-key code (scan 0).
bool WinKeyFor(char key, WinKey& out);
/// Back again, for what a hook sees: by scan code and extended flag first (positions), then by virtual-key code.
/// Pause, and Ctrl+Pause (which Windows reports as VK_CANCEL), are Input::KeyPause. 0 when unknown.
char KeyFromWin(std::uint16_t vkCode, std::uint16_t scan, bool extended);
/// The one code a key is held under: lower case letters, Enter for '\n', and the left key for the "either side" codes
/// (Shift, Ctrl, Alt), so two mappings that send the same Windows key share one held count.
char Canon(char key);

// ---- Events and sinks ------------------------------------------------------------------------------------------------

enum class OutKind : std::uint8_t { KeyDown, KeyUp, ButtonDown, ButtonUp, Move, Wheel };
struct OutEvent {
    OutKind kind = OutKind::KeyDown;
    char key = 0;          ///< KeyDown / KeyUp: an Input key code
    int button = 0;        ///< ButtonDown / ButtonUp: 0 left, 1 right, 2 middle, 3 back, 4 forward (Input::FeedMouse bits)
    int dx = 0, dy = 0;    ///< Move: pixels (relative), +y down
    int wheel = 0;         ///< Wheel: notches, + away from the user
    bool repeat = false;   ///< KeyDown sent again while held (a real key's auto-repeat passed on through keyboard-map)
    static OutEvent Key(char k, bool down, bool rep = false) { OutEvent e; e.kind = down ? OutKind::KeyDown : OutKind::KeyUp; e.key = k; e.repeat = rep; return e; }
    static OutEvent Button(int b, bool down) { OutEvent e; e.kind = down ? OutKind::ButtonDown : OutKind::ButtonUp; e.button = b; return e; }
    static OutEvent MoveBy(int x, int y) { OutEvent e; e.kind = OutKind::Move; e.dx = x; e.dy = y; return e; }
    static OutEvent WheelBy(int n) { OutEvent e; e.kind = OutKind::Wheel; e.wheel = n; return e; }
    bool operator==(const OutEvent& o) const {
        return kind == o.kind && key == o.key && button == o.button && dx == o.dx && dy == o.dy && wheel == o.wheel && repeat == o.repeat;
    }
};
/// One line for people: "key down space", "button up right", "move +12 -3", "wheel +1".
std::string Describe(const OutEvent& e);

/// The fields of one Windows INPUT record (type, then KEYBDINPUT or MOUSEINPUT), worked out without Windows headers so
/// the rules are tested on Linux. The Windows sink copies them into INPUT and sets dwExtraInfo to kTag.
struct WinInput {
    std::uint32_t type = 0;      ///< 0 mouse, 1 keyboard (INPUT_MOUSE, INPUT_KEYBOARD)
    std::uint16_t wVk = 0, wScan = 0;
    std::uint32_t flags = 0;     ///< KEYEVENTF_* or MOUSEEVENTF_*
    std::int32_t dx = 0, dy = 0;
    std::int32_t mouseData = 0;  ///< XBUTTON1 / XBUTTON2, or the wheel amount (120 a notch)
};
namespace winflag {   // values from Microsoft's documentation of KEYBDINPUT and MOUSEINPUT
constexpr std::uint32_t InputMouse = 0, InputKeyboard = 1;
constexpr std::uint32_t KeyExtended = 0x0001, KeyUp = 0x0002, KeyScanCode = 0x0008;
constexpr std::uint32_t MouseMove = 0x0001, LeftDown = 0x0002, LeftUp = 0x0004, RightDown = 0x0008, RightUp = 0x0010,
                        MiddleDown = 0x0020, MiddleUp = 0x0040, XDown = 0x0080, XUp = 0x0100, Wheel = 0x0800;
constexpr std::int32_t XButton1 = 0x0001, XButton2 = 0x0002, WheelDelta = 120;
} // namespace winflag
/// False when the event has nothing to send (an unknown key, a zero move). Keys go by scan code (KEYEVENTF_SCANCODE,
/// plus KEYEVENTF_EXTENDEDKEY for E0 keys); a key with no scan code (Pause) goes by its virtual-key code.
bool ToWinInput(const OutEvent& e, WinInput& out);

/// Where virtual output goes.
class OutputSink {
public:
    virtual ~OutputSink() = default;
    /// Send the events in order. False when the system refused some (the Windows sink: SendInput sent fewer).
    virtual bool Send(const OutEvent* events, std::size_t count) = 0;
    virtual const char* Name() const = 0;
};
/// Keeps every event (tests, and the Linux build of okay-input-cli, which prints them). Nothing leaves the process.
class FakeSink final : public OutputSink {
public:
    std::vector<OutEvent> events;
    std::function<void(const OutEvent&)> onEvent;   ///< called for each event as it arrives (the CLI prints)
    bool Send(const OutEvent* ev, std::size_t n) override {
        for (std::size_t i = 0; i < n; ++i) { events.push_back(ev[i]); if (onEvent) onEvent(ev[i]); }
        return true;
    }
    const char* Name() const override { return "fake (records only, sends nothing)"; }
};

// ---- The switch --------------------------------------------------------------------------------------------------------

/// The flag and the setting that turn virtual output on. Nothing else does: it is off by default.
constexpr const char* kFlag = "--virtual-output";
constexpr const char* kEnvVar = "OKAY_INPUT_VIRTUAL_OUTPUT";
/// True when the command line has kFlag, or the setting (kEnvVar, passed in as `envValue`, may be null) is exactly "1".
/// `why` says which (for the log line).
bool OutputRequested(const std::vector<std::string>& args, const char* envValue, std::string* why = nullptr);

// ---- Keyboard rules from a profile -------------------------------------------------------------------------------------

/// What the hooks do with real keys, taken from a profile's keyboard-map / keyboard-block lines.
struct KeyboardRules {
    char mapTo[256] = {};      ///< a real key -> the key we send instead (0: not mapped)
    bool block[256] = {};      ///< the real key is swallowed (mapped keys are too)
    bool Any() const;
    bool Names(char key) const { return block[(unsigned char)key] || mapTo[(unsigned char)key] != 0; }
    static KeyboardRules From(const PadRemapProfile& p);
};

// ---- The controller ----------------------------------------------------------------------------------------------------

/// What a low-level keyboard hook saw (KBDLLHOOKSTRUCT and the message).
struct HookKey {
    std::uint16_t vkCode = 0, scan = 0;
    bool extended = false, up = false, injected = false;
    std::uintptr_t extraInfo = 0;
};
/// What a low-level mouse hook saw (MSLLHOOKSTRUCT).
struct HookMouse {
    bool injected = false;
    std::uintptr_t extraInfo = 0;
};
enum class HookVerdict { Pass, Swallow };
struct HookCounts {
    std::uint64_t realKeys = 0, ourKeys = 0, otherInjectedKeys = 0, swallowed = 0, panics = 0;
    std::uint64_t realMouse = 0, ourMouse = 0, otherInjectedMouse = 0;
};

class VirtualOutput {
public:
    /// `sink` must outlive this object. Starts OFF.
    explicit VirtualOutput(OutputSink* sink);
    /// Releases everything still held (the guard: leaving a scope never leaves a key down).
    ~VirtualOutput();
    VirtualOutput(const VirtualOutput&) = delete;
    VirtualOutput& operator=(const VirtualOutput&) = delete;

    /// Where the ON / OFF lines and other notes go (the CLI prints them; default: nowhere).
    void SetLog(std::function<void(const std::string&)> log);
    /// Turn on. Logs "virtual output ON: <reason> ...". Returns false (and does nothing) when already on.
    bool Enable(const std::string& reason);
    /// Turn off and release every key and button we hold. Logs "virtual output OFF: <reason> ...". False when already off.
    bool Disable(const std::string& reason);
    bool Enabled() const { return m_enabled.load(); }

    /// A new profile: everything held is released first, then the keyboard rules change (named "profile change").
    void SetRules(const KeyboardRules& rules, const std::string& profileName);
    const KeyboardRules& Rules() const { return m_rules; }

    /// One frame of the remapping engine's output (PadOutputs: keys held now, mouse buttons held now, pointer movement).
    /// A key listed twice (two mappings) has a held count of 2 and is released only when both let go. Nothing happens
    /// while off. Sends the changes (and anything the hook queued) right away.
    void ApplyPadFrame(const std::vector<char>& keys, unsigned mouseButtons, Vec2 move);
    /// Turn the wheel by `notches` (sent at once; nothing while off).
    void Wheel(int notches);
    /// Send what the hook thread queued (keyboard-map presses, the panic hotkey's releases). Call often (each frame).
    void Pump();
    /// Release every key and button we hold, keep the switch as it is. `why` goes to the log.
    void ReleaseAll(const std::string& why);
    /// The panic hotkey's action, callable directly: off at once and everything released (sent by Pump / now).
    void Panic();

    /// Called by the low-level keyboard hook (any thread). Decides only; never sends.
    HookVerdict OnHookKey(const HookKey& k);
    /// Called by the low-level mouse hook. Counts only; mouse input is never swallowed.
    HookVerdict OnHookMouse(const HookMouse& m);

    /// How many owners hold `key` now (pad mappings plus keyboard-map), and whether we sent it down.
    int HeldCount(char key) const;
    bool KeyDown(char key) const { return m_sentKey[(unsigned char)key].load(); }
    unsigned MouseDown() const;
    bool AnyHeld() const;
    HookCounts Counts() const;
    /// True when a real press of `key` would be swallowed now (on, named by the profile, not the panic key).
    bool WouldSwallow(char key) const;

    /// From a crash handler: send a release for every key and button we sent down, without waiting for the lock. Best
    /// effort; never throws.
    void EmergencyRelease() noexcept;

private:
    class Lock;
    void FlushLocked(std::vector<OutEvent>& take, std::vector<std::string>& logs);
    void Flush();
    /// Queues a release for everything held; returns how many keys and buttons that was.
    int ReleaseAllLocked(const char* why);
    void SetTotal(unsigned char k, int before);
    int Total(unsigned char k) const { return m_padCount[k] + m_kbdCount[k]; }

    OutputSink* m_sink;
    std::function<void(const std::string&)> m_log;
    std::atomic<bool> m_enabled{false};
    mutable std::atomic_flag m_lock = ATOMIC_FLAG_INIT;
    // State below is guarded by m_lock.
    KeyboardRules m_rules;
    int m_padCount[256] = {};
    int m_kbdCount[256] = {};
    char m_kbdActive[256] = {};      ///< a real key held through keyboard-map -> the key it holds (0: none)
    bool m_swallowedDown[256] = {};  ///< we swallowed this real key's press, so we swallow its release
    bool m_realDown[256] = {};       ///< real (not ours) key state from the hook, to tell auto-repeat from a press
    bool m_ctrl[2] = {}, m_alt[2] = {};
    unsigned m_padMouse = 0;
    float m_moveRestX = 0.0f, m_moveRestY = 0.0f;
    std::vector<OutEvent> m_queue;
    std::vector<std::string> m_pendingLog;
    HookCounts m_counts;
    // What we actually sent down (read by EmergencyRelease from any thread).
    std::atomic<bool> m_sentKey[256];
    std::atomic<unsigned> m_sentMouse{0};
};

/// The panic hotkey, as one line for people.
constexpr const char* kPanicName = "Ctrl+Alt+Pause";

} // namespace vout
} // namespace okay
