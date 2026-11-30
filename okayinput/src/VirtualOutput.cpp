// OkayInput stage 6: keyboard and mouse virtual output, the portable part (okay/Input/VirtualOutput.hpp).
// Written from Microsoft's public documentation (SendInput, KEYBDINPUT, MOUSEINPUT, LowLevelKeyboardProc,
// LowLevelMouseProc, the virtual-key code list and the keyboard scan code specification, set 1) and our own plan
// (docs/engine/input_plan.md sections 9, 11, 13.5). Constants were looked up there and are checked by virtual_output_pure.
#include "okay/Input/VirtualOutput.hpp"
#include "okay/Input/Input.hpp"
#include "okay/Input/PadRemap.hpp"
#include <cmath>
#include <cstdio>

namespace okay::vout {

// ---- Tables ------------------------------------------------------------------------------------------------------------

namespace {

struct KeyRow { char code; std::uint16_t scan; bool ext; std::uint16_t vk; };

/// Every key Input has a code for. Scan codes are set 1 make codes (US positions); E0 keys have ext = true.
const KeyRow* Rows(std::size_t& n) {
    static const KeyRow kRows[] = {
        // letters (VK 'A'..'Z')
        {'a', 0x1E, false, 'A'}, {'b', 0x30, false, 'B'}, {'c', 0x2E, false, 'C'}, {'d', 0x20, false, 'D'},
        {'e', 0x12, false, 'E'}, {'f', 0x21, false, 'F'}, {'g', 0x22, false, 'G'}, {'h', 0x23, false, 'H'},
        {'i', 0x17, false, 'I'}, {'j', 0x24, false, 'J'}, {'k', 0x25, false, 'K'}, {'l', 0x26, false, 'L'},
        {'m', 0x32, false, 'M'}, {'n', 0x31, false, 'N'}, {'o', 0x18, false, 'O'}, {'p', 0x19, false, 'P'},
        {'q', 0x10, false, 'Q'}, {'r', 0x13, false, 'R'}, {'s', 0x1F, false, 'S'}, {'t', 0x14, false, 'T'},
        {'u', 0x16, false, 'U'}, {'v', 0x2F, false, 'V'}, {'w', 0x11, false, 'W'}, {'x', 0x2D, false, 'X'},
        {'y', 0x15, false, 'Y'}, {'z', 0x2C, false, 'Z'},
        // the digit row (VK '0'..'9')
        {'1', 0x02, false, '1'}, {'2', 0x03, false, '2'}, {'3', 0x04, false, '3'}, {'4', 0x05, false, '4'},
        {'5', 0x06, false, '5'}, {'6', 0x07, false, '6'}, {'7', 0x08, false, '7'}, {'8', 0x09, false, '8'},
        {'9', 0x0A, false, '9'}, {'0', 0x0B, false, '0'},
        // controls
        {' ', 0x39, false, 0x20}, {'\r', 0x1C, false, 0x0D}, {(char)27, 0x01, false, 0x1B}, {'\b', 0x0E, false, 0x08},
        {'\t', 0x0F, false, 0x09},
        // punctuation (VK_OEM_*)
        {'-', 0x0C, false, 0xBD}, {'=', 0x0D, false, 0xBB}, {'[', 0x1A, false, 0xDB}, {']', 0x1B, false, 0xDD},
        {'\\', 0x2B, false, 0xDC}, {';', 0x27, false, 0xBA}, {'\'', 0x28, false, 0xDE}, {'`', 0x29, false, 0xC0},
        {',', 0x33, false, 0xBC}, {'.', 0x34, false, 0xBE}, {'/', 0x35, false, 0xBF},
        // arrows (the grey block: E0)
        {Input::KeyUp, 0x48, true, 0x26}, {Input::KeyDown, 0x50, true, 0x28}, {Input::KeyLeft, 0x4B, true, 0x25},
        {Input::KeyRight, 0x4D, true, 0x27},
        // function keys
        {Input::KeyF(1), 0x3B, false, 0x70}, {Input::KeyF(2), 0x3C, false, 0x71}, {Input::KeyF(3), 0x3D, false, 0x72},
        {Input::KeyF(4), 0x3E, false, 0x73}, {Input::KeyF(5), 0x3F, false, 0x74}, {Input::KeyF(6), 0x40, false, 0x75},
        {Input::KeyF(7), 0x41, false, 0x76}, {Input::KeyF(8), 0x42, false, 0x77}, {Input::KeyF(9), 0x43, false, 0x78},
        {Input::KeyF(10), 0x44, false, 0x79}, {Input::KeyF(11), 0x57, false, 0x7A}, {Input::KeyF(12), 0x58, false, 0x7B},
        // the editing block (E0)
        {Input::KeyInsert, 0x52, true, 0x2D}, {Input::KeyDelete, 0x53, true, 0x2E}, {Input::KeyHome, 0x47, true, 0x24},
        {Input::KeyEnd, 0x4F, true, 0x23}, {Input::KeyPageUp, 0x49, true, 0x21}, {Input::KeyPageDown, 0x51, true, 0x22},
        // modifiers: the sided ones first, so a hook's VK_LSHIFT finds KeyLShift
        {Input::KeyLShift, 0x2A, false, vk::LShift}, {Input::KeyRShift, 0x36, false, vk::RShift},
        {Input::KeyLCtrl, 0x1D, false, vk::LControl}, {Input::KeyRCtrl, 0x1D, true, vk::RControl},
        {Input::KeyLAlt, 0x38, false, vk::LMenu}, {Input::KeyRAlt, 0x38, true, vk::RMenu},
        {Input::KeyCmd, 0x5B, true, 0x5B},
        // numpad (with Num Lock on these scan codes are the digits)
        {Input::KeyKp(0), 0x52, false, 0x60}, {Input::KeyKp(1), 0x4F, false, 0x61}, {Input::KeyKp(2), 0x50, false, 0x62},
        {Input::KeyKp(3), 0x51, false, 0x63}, {Input::KeyKp(4), 0x4B, false, 0x64}, {Input::KeyKp(5), 0x4C, false, 0x65},
        {Input::KeyKp(6), 0x4D, false, 0x66}, {Input::KeyKp(7), 0x47, false, 0x67}, {Input::KeyKp(8), 0x48, false, 0x68},
        {Input::KeyKp(9), 0x49, false, 0x69},
        {Input::KeyKpDivide, 0x35, true, 0x6F}, {Input::KeyKpMultiply, 0x37, false, 0x6A}, {Input::KeyKpMinus, 0x4A, false, 0x6D},
        {Input::KeyKpPlus, 0x4E, false, 0x6B}, {Input::KeyKpEnter, 0x1C, true, 0x0D}, {Input::KeyKpPeriod, 0x53, false, 0x6E},
        // locks and the rest
        {Input::KeyCapsLock, 0x3A, false, 0x14}, {Input::KeyPrintScreen, 0x37, true, 0x2C},
        {Input::KeyScrollLock, 0x46, false, 0x91}, {Input::KeyNumLock, 0x45, true, 0x90}, {Input::KeyMenu, 0x5D, true, 0x5D},
        {Input::KeyPause, 0, false, vk::Pause},   // Pause has no plain make code (E1 1D 45): sent by its virtual-key code
    };
    n = sizeof(kRows) / sizeof(kRows[0]);
    return kRows;
}

const KeyRow* RowFor(char key) {
    std::size_t n = 0;
    const KeyRow* r = Rows(n);
    for (std::size_t i = 0; i < n; ++i) if (r[i].code == key) return &r[i];
    return nullptr;
}

char Lower(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c; }

} // namespace

char Canon(char key) {
    key = Lower(key);
    if (key == '\n') return '\r';
    // The "either side" codes send the left key.
    if (key == Input::KeyShift) return Input::KeyLShift;
    if (key == Input::KeyCtrl) return Input::KeyLCtrl;
    if (key == Input::KeyAlt) return Input::KeyLAlt;
    return key;
}

bool WinKeyFor(char key, WinKey& out) {
    key = Canon(key);
    const KeyRow* r = key ? RowFor(key) : nullptr;
    if (!r) return false;
    out.scan = r->scan; out.extended = r->ext; out.vk = r->vk;
    return true;
}

char KeyFromWin(std::uint16_t vkCode, std::uint16_t scan, bool extended) {
    if (vkCode == vk::Pause || vkCode == vk::Cancel) return Input::KeyPause;   // Ctrl+Pause reports VK_CANCEL
    std::size_t n = 0;
    const KeyRow* r = Rows(n);
    if (scan != 0)
        for (std::size_t i = 0; i < n; ++i) if (r[i].scan == scan && r[i].ext == extended) {
            // Scan 0x45 without E0 is Pause's second byte; with E0 it is Num Lock (in the table). The numpad rows share
            // scan codes with the grey block only through the E0 flag, which the hook reports.
            return r[i].code;
        }
    // Unsided virtual keys (a program that sends VK_SHIFT ...) and keys without a usable scan code.
    if (vkCode == vk::Shift) return Input::KeyLShift;
    if (vkCode == vk::Control) return Input::KeyLCtrl;
    if (vkCode == vk::Menu) return Input::KeyLAlt;
    for (std::size_t i = 0; i < n; ++i) if (r[i].vk == vkCode) return r[i].code;
    return 0;
}

std::string Describe(const OutEvent& e) {
    static const char* kBtn[5] = {"left", "right", "middle", "back", "forward"};
    char b[96];
    switch (e.kind) {
    case OutKind::KeyDown:
    case OutKind::KeyUp: {
        std::string name = KeyToken(e.key);
        WinKey wk;
        if (WinKeyFor(e.key, wk)) {
            if (wk.scan) std::snprintf(b, sizeof b, " (scan %s0x%02X)", wk.extended ? "E0 " : "", wk.scan);
            else std::snprintf(b, sizeof b, " (vk 0x%02X)", wk.vk);
        } else std::snprintf(b, sizeof b, " (no Windows key)");
        return std::string("key ") + (e.kind == OutKind::KeyDown ? (e.repeat ? "repeat " : "down ") : "up ") + name + b;
    }
    case OutKind::ButtonDown:
    case OutKind::ButtonUp:
        return std::string("button ") + (e.kind == OutKind::ButtonDown ? "down " : "up ") + (e.button >= 0 && e.button < 5 ? kBtn[e.button] : "?");
    case OutKind::Move:
        std::snprintf(b, sizeof b, "move %+d %+d", e.dx, e.dy);
        return b;
    case OutKind::Wheel:
        std::snprintf(b, sizeof b, "wheel %+d", e.wheel);
        return b;
    }
    return "?";
}

bool ToWinInput(const OutEvent& e, WinInput& out) {
    using namespace winflag;
    out = WinInput();
    switch (e.kind) {
    case OutKind::KeyDown:
    case OutKind::KeyUp: {
        WinKey wk;
        if (!WinKeyFor(e.key, wk)) return false;
        out.type = InputKeyboard;
        if (wk.scan) {
            out.wScan = wk.scan;
            out.flags = KeyScanCode | (wk.extended ? KeyExtended : 0u);
        } else {
            out.wVk = wk.vk;
        }
        if (e.kind == OutKind::KeyUp) out.flags |= KeyUp;
        return true;
    }
    case OutKind::ButtonDown:
    case OutKind::ButtonUp: {
        const bool d = e.kind == OutKind::ButtonDown;
        out.type = InputMouse;
        switch (e.button) {
        case 0: out.flags = d ? LeftDown : LeftUp; break;
        case 1: out.flags = d ? RightDown : RightUp; break;
        case 2: out.flags = d ? MiddleDown : MiddleUp; break;
        case 3: out.flags = d ? XDown : XUp; out.mouseData = XButton1; break;
        case 4: out.flags = d ? XDown : XUp; out.mouseData = XButton2; break;
        default: return false;
        }
        return true;
    }
    case OutKind::Move:
        if (e.dx == 0 && e.dy == 0) return false;
        out.type = InputMouse;
        out.flags = MouseMove;   // relative (no MOUSEEVENTF_ABSOLUTE)
        out.dx = e.dx; out.dy = e.dy;
        return true;
    case OutKind::Wheel:
        if (e.wheel == 0) return false;
        out.type = InputMouse;
        out.flags = Wheel;
        out.mouseData = e.wheel * WheelDelta;
        return true;
    }
    return false;
}

bool OutputRequested(const std::vector<std::string>& args, const char* envValue, std::string* why) {
    for (const std::string& a : args)
        if (a == kFlag) { if (why) *why = std::string("the ") + kFlag + " flag"; return true; }
    if (envValue && std::string(envValue) == "1") { if (why) *why = std::string("the setting ") + kEnvVar + "=1"; return true; }
    return false;
}

bool KeyboardRules::Any() const {
    for (int i = 0; i < 256; ++i) if (block[i] || mapTo[i]) return true;
    return false;
}

KeyboardRules KeyboardRules::From(const PadRemapProfile& p) {
    KeyboardRules r;
    for (const KeyboardRule& k : p.keyboard) {
        if (k.from == 0 || k.from == Input::KeyPause) continue;   // the parser refuses Pause too
        const char to = k.to ? Canon(k.to) : 0;
        WinKey wk;
        if (to && !WinKeyFor(to, wk)) continue;   // nothing we could send
        // A hook reports sided keys: "shift" names both Shift keys (likewise Ctrl and Alt).
        char from[2] = {Canon(k.from), 0};
        if (k.from == Input::KeyShift) from[1] = Input::KeyRShift;
        else if (k.from == Input::KeyCtrl) from[1] = Input::KeyRCtrl;
        else if (k.from == Input::KeyAlt) from[1] = Input::KeyRAlt;
        for (char f : from) {
            if (!f) continue;
            r.block[(unsigned char)f] = true;
            r.mapTo[(unsigned char)f] = to;
        }
    }
    return r;
}

// ---- The controller ----------------------------------------------------------------------------------------------------

class VirtualOutput::Lock {
public:
    explicit Lock(std::atomic_flag& f) : m_f(f) { while (m_f.test_and_set(std::memory_order_acquire)) {} }
    ~Lock() { m_f.clear(std::memory_order_release); }
private:
    std::atomic_flag& m_f;
};

VirtualOutput::VirtualOutput(OutputSink* sink) : m_sink(sink) {
    for (auto& k : m_sentKey) k.store(false);
}

VirtualOutput::~VirtualOutput() {
    // The guard: nothing stays pressed when the controller goes away (exit, an exception unwinding past it).
    if (Enabled()) Disable("the program is closing");
    else ReleaseAll("the program is closing");
}

void VirtualOutput::SetLog(std::function<void(const std::string&)> log) { m_log = std::move(log); }

bool VirtualOutput::Enable(const std::string& reason) {
    if (m_enabled.exchange(true)) return false;
    if (m_log)
        m_log(std::string("[okayinput] virtual output ON (") + reason + "), output: " + (m_sink ? m_sink->Name() : "none") + ". " +
              kPanicName + " turns it off at once.");
    return true;
}

bool VirtualOutput::Disable(const std::string& reason) {
    const bool was = m_enabled.exchange(false);
    {
        Lock l(m_lock);
        ReleaseAllLocked(nullptr);
        for (bool& s : m_swallowedDown) s = false;   // off: nothing is swallowed any more, not even a late release
    }
    Flush();
    if (was && m_log) m_log(std::string("[okayinput] virtual output OFF (") + reason + "): every key and button we held was released.");
    return was;
}

void VirtualOutput::SetRules(const KeyboardRules& rules, const std::string& profileName) {
    {
        Lock l(m_lock);
        ReleaseAllLocked("profile change");
        for (auto& a : m_kbdActive) a = 0;
        m_rules = rules;
    }
    Flush();
    if (m_log) m_log("[okayinput] profile \"" + profileName + "\" in use" + (rules.Any() ? " (it has keyboard lines)" : ""));
}

void VirtualOutput::SetTotal(unsigned char k, int before) {
    const int now = Total(k);
    if (before == 0 && now > 0) m_queue.push_back(OutEvent::Key((char)k, true));
    else if (before > 0 && now == 0) m_queue.push_back(OutEvent::Key((char)k, false));
}

void VirtualOutput::ApplyPadFrame(const std::vector<char>& keys, unsigned mouseButtons, Vec2 move) {
    {
        Lock l(m_lock);
        if (!m_enabled.load()) {
            m_moveRestX = m_moveRestY = 0.0f;
        } else {
            int want[256] = {};
            for (char k : keys) {
                WinKey wk;
                if (k && WinKeyFor(k, wk)) ++want[(unsigned char)Canon(k)];
            }
            // Releases first, then presses, so a key handed from one mapping to another never blips.
            for (int pass = 0; pass < 2; ++pass)
                for (int k = 0; k < 256; ++k) {
                    if (want[k] == m_padCount[k]) continue;
                    const bool release = want[k] < m_padCount[k];
                    if ((pass == 0) != release) continue;
                    const int before = Total((unsigned char)k);
                    m_padCount[k] = want[k];
                    SetTotal((unsigned char)k, before);
                }
            mouseButtons &= 0x1Fu;
            for (int b = 0; b < 5; ++b) {
                const bool was = (m_padMouse >> b) & 1u, now = (mouseButtons >> b) & 1u;
                if (was != now) m_queue.push_back(OutEvent::Button(b, now));
            }
            m_padMouse = mouseButtons;
            // Whole pixels go out; the rest waits for the next frame, so slow stick pushes still move.
            if (std::isfinite(move.x) && std::isfinite(move.y)) {
                m_moveRestX += move.x; m_moveRestY += move.y;
                const float cap = 4096.0f;
                if (m_moveRestX > cap) m_moveRestX = cap;
                if (m_moveRestX < -cap) m_moveRestX = -cap;
                if (m_moveRestY > cap) m_moveRestY = cap;
                if (m_moveRestY < -cap) m_moveRestY = -cap;
                const int ix = (int)m_moveRestX, iy = (int)m_moveRestY;   // toward zero
                m_moveRestX -= (float)ix; m_moveRestY -= (float)iy;
                if (ix || iy) m_queue.push_back(OutEvent::MoveBy(ix, iy));
            }
        }
    }
    Flush();
}

void VirtualOutput::Wheel(int notches) {
    if (!notches || !m_enabled.load()) return;
    { Lock l(m_lock); m_queue.push_back(OutEvent::WheelBy(notches)); }
    Flush();
}

void VirtualOutput::Pump() { Flush(); }

void VirtualOutput::ReleaseAll(const std::string& why) {
    int n = 0;
    { Lock l(m_lock); n = ReleaseAllLocked(nullptr); }
    Flush();
    if (n && m_log && !why.empty()) m_log("[okayinput] released every key and button we held (" + why + ")");
}

void VirtualOutput::Panic() {
    const bool was = m_enabled.exchange(false);
    {
        Lock l(m_lock);
        ++m_counts.panics;
        ReleaseAllLocked(nullptr);
        for (bool& s : m_swallowedDown) s = false;
        m_pendingLog.push_back(was ? std::string("[okayinput] virtual output OFF (panic hotkey ") + kPanicName + "): every key and button we held was released."
                                   : std::string("[okayinput] panic hotkey ") + kPanicName + ": virtual output was already off.");
    }
    Flush();
}

int VirtualOutput::ReleaseAllLocked(const char* why) {
    int n = 0;
    for (int k = 0; k < 256; ++k) {
        const int before = Total((unsigned char)k);
        m_padCount[k] = 0;
        m_kbdCount[k] = 0;
        // A release for every key held by count, and for one we sent down that a queued press has not caught up with.
        if (before > 0 || m_sentKey[k].load()) { m_queue.push_back(OutEvent::Key((char)k, false)); ++n; }
    }
    for (auto& a : m_kbdActive) a = 0;
    const unsigned mouse = m_padMouse | m_sentMouse.load();
    for (int b = 0; b < 5; ++b) if ((mouse >> b) & 1u) { m_queue.push_back(OutEvent::Button(b, false)); ++n; }
    m_padMouse = 0;
    m_moveRestX = m_moveRestY = 0.0f;
    // Anything queued but not yet sent that would press again is dropped by Flush's check against the switch.
    if (why && n && m_log) m_pendingLog.push_back(std::string("[okayinput] released every key and button we held (") + why + ")");
    return n;
}

void VirtualOutput::FlushLocked(std::vector<OutEvent>& take, std::vector<std::string>& logs) {
    take.swap(m_queue);
    logs.swap(m_pendingLog);
}

void VirtualOutput::Flush() {
    std::vector<OutEvent> take;
    std::vector<std::string> logs;
    { Lock l(m_lock); FlushLocked(take, logs); }
    // Keep only what makes sense now: a press while off is dropped; a release of something we never sent is dropped;
    // a press of something already down is dropped unless it is an auto-repeat.
    std::vector<OutEvent> send;
    send.reserve(take.size());
    const bool on = m_enabled.load();
    for (const OutEvent& e : take) {
        switch (e.kind) {
        case OutKind::KeyDown: {
            std::atomic<bool>& s = m_sentKey[(unsigned char)e.key];
            if (!on) break;
            if (s.load() && !e.repeat) break;
            if (!s.load() && e.repeat) break;
            s.store(true);
            send.push_back(e);
            break;
        }
        case OutKind::KeyUp: {
            std::atomic<bool>& s = m_sentKey[(unsigned char)e.key];
            if (!s.load()) break;
            s.store(false);
            send.push_back(e);
            break;
        }
        case OutKind::ButtonDown:
            if (!on || (m_sentMouse.load() >> e.button) & 1u) break;
            m_sentMouse.fetch_or(1u << e.button);
            send.push_back(e);
            break;
        case OutKind::ButtonUp:
            if (!((m_sentMouse.load() >> e.button) & 1u)) break;
            m_sentMouse.fetch_and(~(1u << e.button));
            send.push_back(e);
            break;
        case OutKind::Move:
        case OutKind::Wheel:
            if (on) send.push_back(e);
            break;
        }
    }
    if (!send.empty() && m_sink) m_sink->Send(send.data(), send.size());
    if (m_log) for (const std::string& s : logs) m_log(s);
}

HookVerdict VirtualOutput::OnHookKey(const HookKey& k) {
    Lock l(m_lock);
    // 1. The loop guard: our own events are never read back.
    if (k.extraInfo == kTag) { ++m_counts.ourKeys; return HookVerdict::Pass; }
    if (k.injected) ++m_counts.otherInjectedKeys; else ++m_counts.realKeys;
    // 2. The modifiers and the panic hotkey, before anything can be swallowed.
    switch (k.vkCode) {
    case vk::LControl: m_ctrl[0] = !k.up; break;
    case vk::RControl: m_ctrl[1] = !k.up; break;
    case vk::Control: m_ctrl[0] = m_ctrl[1] = !k.up; break;
    case vk::LMenu: m_alt[0] = !k.up; break;
    case vk::RMenu: m_alt[1] = !k.up; break;
    case vk::Menu: m_alt[0] = m_alt[1] = !k.up; break;
    default: break;
    }
    const char key = KeyFromWin(k.vkCode, k.scan, k.extended);
    if (key == Input::KeyPause) {
        if (!k.up && (m_ctrl[0] || m_ctrl[1]) && (m_alt[0] || m_alt[1])) {
            const bool was = m_enabled.exchange(false);
            ++m_counts.panics;
            ReleaseAllLocked(nullptr);
            for (bool& s : m_swallowedDown) s = false;
            m_pendingLog.push_back(was ? std::string("[okayinput] virtual output OFF (panic hotkey ") + kPanicName + "): every key and button we held was released."
                                       : std::string("[okayinput] panic hotkey ") + kPanicName + ": virtual output was already off.");
        }
        return HookVerdict::Pass;   // never swallowed, never remapped
    }
    if (!key) return HookVerdict::Pass;
    const unsigned char u = (unsigned char)key;
    const bool repeat = !k.up && m_realDown[u];
    m_realDown[u] = !k.up;
    // 3. Off, another program's injected input, or a key the profile does not name: pass untouched.
    if (!m_enabled.load()) return HookVerdict::Pass;
    if (k.up) {
        // Swallow a release only when we swallowed its press (a key held since before "on" goes up normally).
        if (!m_swallowedDown[u]) return HookVerdict::Pass;
        m_swallowedDown[u] = false;
        if (const char to = m_kbdActive[u]) {
            m_kbdActive[u] = 0;
            const unsigned char t = (unsigned char)to;
            const int before = Total(t);
            if (m_kbdCount[t] > 0) --m_kbdCount[t];
            SetTotal(t, before);
        }
        ++m_counts.swallowed;
        return HookVerdict::Swallow;
    }
    if (k.injected || !m_rules.Names(key)) return HookVerdict::Pass;
    if (repeat && !m_swallowedDown[u]) return HookVerdict::Pass;   // held since before "on": leave it alone
    m_swallowedDown[u] = true;
    ++m_counts.swallowed;
    const char to = m_rules.mapTo[u];
    if (to) {
        const unsigned char t = (unsigned char)to;
        if (!repeat && !m_kbdActive[u]) {
            m_kbdActive[u] = to;
            const int before = Total(t);
            ++m_kbdCount[t];
            SetTotal(t, before);
        } else if (m_kbdActive[u]) {
            m_queue.push_back(OutEvent::Key(to, true, true));   // the real key repeats: so does the one we send
        }
    }
    return HookVerdict::Swallow;
}

HookVerdict VirtualOutput::OnHookMouse(const HookMouse& m) {
    Lock l(m_lock);
    if (m.extraInfo == kTag) ++m_counts.ourMouse;
    else if (m.injected) ++m_counts.otherInjectedMouse;
    else ++m_counts.realMouse;
    return HookVerdict::Pass;
}

int VirtualOutput::HeldCount(char key) const {
    Lock l(m_lock);
    return Total((unsigned char)key);
}

unsigned VirtualOutput::MouseDown() const { return m_sentMouse.load(); }

bool VirtualOutput::AnyHeld() const {
    if (m_sentMouse.load()) return true;
    for (const auto& k : m_sentKey) if (k.load()) return true;
    return false;
}

HookCounts VirtualOutput::Counts() const {
    Lock l(m_lock);
    return m_counts;
}

bool VirtualOutput::WouldSwallow(char key) const {
    if (!m_enabled.load() || key == 0 || key == Input::KeyPause) return false;
    Lock l(m_lock);
    return m_rules.Names(key);
}

void VirtualOutput::EmergencyRelease() noexcept {
    m_enabled.store(false);
    if (!m_sink) return;
    OutEvent ev[256 + 5];
    std::size_t n = 0;
    for (int k = 0; k < 256; ++k)
        if (m_sentKey[k].exchange(false)) ev[n++] = OutEvent::Key((char)k, false);
    const unsigned mb = m_sentMouse.exchange(0);
    for (int b = 0; b < 5; ++b) if ((mb >> b) & 1u) ev[n++] = OutEvent::Button(b, false);
    if (n) m_sink->Send(ev, n);
}

} // namespace okay::vout
