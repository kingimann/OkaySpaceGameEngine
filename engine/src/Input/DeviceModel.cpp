// OkayInput stage 2: the device model (okay/Input/DeviceModel.hpp). Our own code. Maker names are the public names of the
// companies that own each USB vendor id (public USB id lists, used as facts); model names are how each maker sells its
// pad. No other project's tables or code.
#include "okay/Input/DeviceModel.hpp"
#include <algorithm>
#include <cmath>
#include <deque>

namespace okay {

const char* ConnectionName(Connection c) {
    switch (c) {
        case Connection::Usb: return "USB";
        case Connection::Bluetooth: return "Bluetooth";
        case Connection::Wireless: return "Wireless receiver";
        case Connection::Virtual: return "Virtual";
        default: return "Unknown";
    }
}

Connection ConnectionFromBus(int bus) {
    switch (bus) {
        case 1: return Connection::Usb;
        case 2: return Connection::Bluetooth;
        case 3: return Connection::Wireless;
        case 4: return Connection::Virtual;
        default: return Connection::Unknown;
    }
}

const char* MakerName(std::uint16_t v) {
    switch (v) {
        case 0x045E: return "Microsoft";
        case 0x054C: return "Sony";
        case 0x057E: return "Nintendo";
        case 0x28DE: return "Valve";
        case 0x18D1: return "Google";
        case 0x1949: return "Amazon";
        case 0x0955: return "NVIDIA";
        case 0x046D: return "Logitech";
        case 0x2DC8: return "8BitDo";
        case 0x20D6: return "PowerA";
        case 0x0E6F: return "PDP";
        case 0x0F0D: return "Hori";
        case 0x1532: return "Razer";
        case 0x0738: return "Mad Catz";
        case 0x044F: return "Thrustmaster";
        default: return "";
    }
}

std::string ControllerProductName(ControllerFamily f) {
    using F = ControllerFamily;
    switch (f) {
        case F::Xbox360: return "Xbox 360 Controller";
        case F::XboxOne: return "Xbox One Controller";
        case F::XboxSeries: return "Xbox Series X|S Controller";
        case F::DualShock3: return "DualShock 3 Controller";
        case F::DualShock4: return "DualShock 4 Wireless Controller";
        case F::DualSense: return "DualSense Wireless Controller";
        case F::DualSenseEdge: return "DualSense Edge Wireless Controller";
        case F::SwitchPro: return "Nintendo Switch Pro Controller";
        case F::JoyConLeft: return "Joy-Con (L)";
        case F::JoyConRight: return "Joy-Con (R)";
        case F::JoyConPair: return "Joy-Con (L/R)";
        case F::SteamController: return "Steam Controller";
        case F::SteamDeck: return "Steam Deck";
        case F::Stadia: return "Stadia Controller";
        case F::Luna: return "Luna Controller";
        case F::Shield: return "SHIELD Controller";
        case F::GenericXInput: return "XInput controller";
        case F::FlightStick: return "Flight stick";
        case F::Wheel: return "Racing wheel";
        case F::ArcadeStick: return "Arcade stick";
        default: return "Generic controller";
    }
}

const char* BatteryLabel(int p) {
    switch (p) {
        case 0: return "Empty";
        case 1: return "Low";
        case 2: return "Medium";
        case 3: return "Full";
        case 4: return "Wired";
        default: return "Unknown";
    }
}

std::uint32_t StableDeviceId(std::uint16_t vendor, std::uint16_t product, const std::string& key, int ordinal) {
    std::uint32_t h = 2166136261u;   // FNV-1a, 32 bits
    auto mix = [&](unsigned char b) { h ^= b; h *= 16777619u; };
    mix((unsigned char)(vendor >> 8)); mix((unsigned char)vendor);
    mix((unsigned char)(product >> 8)); mix((unsigned char)product);
    for (char c : key) mix((unsigned char)c);
    mix(0xFF);
    mix((unsigned char)ordinal); mix((unsigned char)(ordinal >> 8));
    return h ? h : 1u;   // 0 means "no device"
}

namespace {
bool FirstPartyName(ControllerFamily f) {
    using F = ControllerFamily;
    switch (f) {
        case F::GenericXInput: case F::GenericDInput: case F::FlightStick: case F::Wheel: case F::ArcadeStick: case F::Unknown: return false;
        default: return true;
    }
}
bool HasGuide(ControllerFamily f) { return GlyphStyleOf(f) != GlyphStyle::Generic || f == ControllerFamily::GenericXInput; }
std::string Trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (unsigned char)s[a] <= ' ') ++a;
    while (b > a && (unsigned char)s[b - 1] <= ' ') --b;
    return s.substr(a, b - a);
}
}

DeviceIdentity IdentifyGamepad(const GamepadIdentity& id, int bus, const std::string& serial, int power, std::uint32_t hostCaps) {
    const GamepadInfo info = ClassifyGamepad(id);
    DeviceIdentity d;
    d.kind = DeviceKind::Gamepad;
    d.vendor = id.vendor; d.product = id.product;
    d.hostName = Trim(id.name);
    d.maker = MakerName(id.vendor);
    d.serial = serial;
    d.family = info.family;
    d.style = info.style;
    d.recognised = info.recognised && info.family != ControllerFamily::GenericDInput && info.family != ControllerFamily::Unknown;
    d.matchedBy = info.matchedBy;
    // A first-party pad is shown by its model name whatever the system called it; any other device by what it calls itself
    // (a third-party pad's own name says more than "XInput controller"), else the generic name.
    d.name = FirstPartyName(info.family) || d.hostName.empty() ? ControllerProductName(info.family) : d.hostName;
    d.connection = ConnectionFromBus(bus);
    d.battery = power;
    std::uint32_t c = hostCaps;
    if (info.touchpad) c |= CapTouchpad;
    if (info.gyro) c |= CapGyro | CapAccel;
    if (info.lightbar) c |= CapLightbar;
    if (info.playerLeds) c |= CapPlayerLeds;
    if (info.adaptiveTriggers) c |= CapAdaptiveTriggers;
    if (info.triggerRumble) c |= CapTriggerRumble;
    if (info.shareButton) c |= CapShare;
    if (info.muteButton) c |= CapMute;
    if (info.paddles) c |= CapPaddles;
    if (HasGuide(info.family)) c |= CapGuide;
    if (info.family != ControllerFamily::Unknown && info.family != ControllerFamily::GenericDInput &&
        info.family != ControllerFamily::FlightStick && info.family != ControllerFamily::ArcadeStick) c |= CapRumble;
    if (power >= 0 && power <= 3) c |= CapBattery;
    d.caps = c;
    return d;
}

DeviceIdentity KeyboardMouseDevice() {
    DeviceIdentity d;
    d.kind = DeviceKind::Keyboard;
    d.name = "Keyboard and mouse";
    d.connection = Connection::Unknown;
    d.recognised = true;
    d.stableId = StableDeviceId(0, 0, "keyboard+mouse", 0);
    return d;
}

DeviceIdentity TouchDevice() {
    DeviceIdentity d;
    d.kind = DeviceKind::Touch;
    d.name = "Touch screen";
    d.recognised = true;
    d.stableId = StableDeviceId(0, 0, "touch", 0);
    return d;
}

PromptGlyph PromptGlyphFor(GlyphStyle style, int b) {
    PromptGlyph g;
    if (b < 0 || b >= Input::PadButtonCount) { g.text = g.symbol = "?"; return g; }
    if (style == GlyphStyle::PlayStation && b <= Input::PadY) {
        static const PromptShape kShape[4] = {PromptShape::Cross, PromptShape::Circle, PromptShape::Square, PromptShape::Triangle};
        static const char* const kName[4] = {"Cross", "Circle", "Square", "Triangle"};
        static const char* const kSym[4] = {"\xE2\x9C\x95", "\xE2\x97\x8B", "\xE2\x96\xA1", "\xE2\x96\xB3"};   // U+2715, U+25CB, U+25A1, U+25B3
        g.shape = kShape[b]; g.text = kName[b]; g.symbol = kSym[b];
        return g;
    }
    // One family stands for each style: the current pad of that maker (View / Menu, Create / Options, - / +).
    const ControllerFamily rep = style == GlyphStyle::PlayStation ? ControllerFamily::DualSense
                               : style == GlyphStyle::Nintendo ? ControllerFamily::SwitchPro
                               : style == GlyphStyle::Xbox ? ControllerFamily::XboxSeries : ControllerFamily::GenericXInput;
    g.shape = PromptShape::Letter;
    g.text = g.symbol = PadButtonName(b, rep);
    return g;
}

// ---- The registry -------------------------------------------------------------------------------------------------------
namespace {
struct RegState {
    DeviceIdentity pad[Input::kMaxGamepads];
    bool present[Input::kMaxGamepads] = {};
    LivePad live[Input::kMaxGamepads];
    std::deque<DeviceEvent> events;
    DeviceKind activeKind = DeviceKind::Keyboard;
    int activeSlot = -1;
    std::uint64_t gen = 0;
    bool tickSeen = false;
    Input::Device lastDev = Input::Device::Keyboard;
    int lastPad = 0;
};
RegState& R() { static RegState s; return s; }
bool ValidSlot(int s) { return s >= 0 && s < Input::kMaxGamepads; }
void Push(DeviceEventType t, const DeviceIdentity& d, const char* what) {
    RegState& r = R();
    DeviceEvent e; e.type = t; e.device = d;
    e.text = what ? d.name + " " + what : d.name;
    if (r.events.size() >= 64) r.events.pop_front();   // nobody reads them: keep the newest
    r.events.push_back(e);
}
std::string BaseKey(const DeviceIdentity& d) { return d.serial.empty() ? d.hostName : d.serial; }
}

const DeviceIdentity& DeviceRegistry::Connect(int slot, DeviceIdentity id, bool notify) {
    static const DeviceIdentity kNone;
    if (!ValidSlot(slot)) return kNone;
    RegState& r = R();
    r.present[slot] = false;   // a reconnect into the same slot: the old entry does not count as identical
    const std::string key = BaseKey(id);
    int ordinal = 0;
    for (;; ++ordinal) {
        const std::uint32_t sid = StableDeviceId(id.vendor, id.product, key, ordinal);
        bool taken = false;
        for (int s = 0; s < Input::kMaxGamepads; ++s) if (r.present[s] && r.pad[s].stableId == sid) taken = true;
        if (!taken) { id.stableId = sid; break; }
    }
    id.slot = slot;
    id.kind = DeviceKind::Gamepad;
    r.pad[slot] = id;
    r.present[slot] = true;
    r.live[slot] = LivePad();
    r.live[slot].present = true;
    ++r.gen;
    if (notify) Push(DeviceEventType::Connected, r.pad[slot], "connected");
    return r.pad[slot];
}

void DeviceRegistry::Disconnect(int slot, bool notify) {
    if (!ValidSlot(slot)) return;
    RegState& r = R();
    if (!r.present[slot]) return;
    const DeviceIdentity gone = r.pad[slot];
    r.present[slot] = false;
    r.live[slot] = LivePad();
    ++r.gen;
    if (notify) Push(DeviceEventType::Disconnected, gone, "disconnected");
    if (r.activeKind == DeviceKind::Gamepad && r.activeSlot == slot) {   // prompts go back to the keyboard
        r.activeKind = DeviceKind::Keyboard; r.activeSlot = -1;
        Push(DeviceEventType::ActiveChanged, KeyboardMouseDevice(), nullptr);
    }
}

void DeviceRegistry::Refresh(int slot, const DeviceIdentity& id) {
    if (!ValidSlot(slot) || !R().present[slot]) return;
    RegState& r = R();
    DeviceIdentity n = id;
    n.stableId = r.pad[slot].stableId;   // a late id does not make it a new device
    n.slot = slot; n.kind = DeviceKind::Gamepad;
    r.pad[slot] = n;
    ++r.gen;
}

void DeviceRegistry::SetBattery(int slot, int power) {
    if (!ValidSlot(slot) || !R().present[slot]) return;
    DeviceIdentity& d = R().pad[slot];
    if (d.battery == power) return;
    d.battery = power;
    if (power >= 0 && power <= 3) d.caps |= CapBattery;
}

void DeviceRegistry::SetLive(int slot, const LivePad& live) {
    if (!ValidSlot(slot) || !R().present[slot]) return;
    RegState& r = R();
    const LivePad before = r.live[slot];
    r.live[slot] = live;
    r.live[slot].present = true;
    const std::uint32_t pressed = live.buttons & ~before.buttons;
    auto pushed = [](float now, float was) { return std::abs(now) > 0.5f && std::abs(was) <= 0.5f; };
    if (pressed || pushed(live.lx, before.lx) || pushed(live.ly, before.ly) || pushed(live.rx, before.rx) ||
        pushed(live.ry, before.ry) || pushed(live.lt, before.lt) || pushed(live.rt, before.rt))
        NoteActive(DeviceKind::Gamepad, slot);
}

const LivePad& DeviceRegistry::Live(int slot) {
    static const LivePad kNone;
    return ValidSlot(slot) ? R().live[slot] : kNone;
}

const DeviceIdentity* DeviceRegistry::Gamepad(int slot) {
    return ValidSlot(slot) && R().present[slot] ? &R().pad[slot] : nullptr;
}

std::vector<DeviceIdentity> DeviceRegistry::Gamepads() {
    std::vector<DeviceIdentity> v;
    for (int s = 0; s < Input::kMaxGamepads; ++s) if (R().present[s]) v.push_back(R().pad[s]);
    return v;
}

int DeviceRegistry::Count() { int n = 0; for (bool p : R().present) n += p; return n; }
std::uint64_t DeviceRegistry::Generation() { return R().gen; }

void DeviceRegistry::NoteActive(DeviceKind kind, int slot) {
    RegState& r = R();
    if (kind == DeviceKind::Mouse) kind = DeviceKind::Keyboard;
    if (kind == DeviceKind::Gamepad && !(ValidSlot(slot) && r.present[slot])) return;
    if (kind != DeviceKind::Gamepad) slot = -1;
    if (kind == r.activeKind && slot == r.activeSlot) return;
    r.activeKind = kind; r.activeSlot = slot;
    Push(DeviceEventType::ActiveChanged, Active(), nullptr);
}

void DeviceRegistry::Tick() {
    RegState& r = R();
    const Input::Device d = Input::LastDevice();
    const int g = Input::LastGamepad();
    if (r.tickSeen && d == r.lastDev && (d != Input::Device::Gamepad || g == r.lastPad)) return;
    r.tickSeen = true; r.lastDev = d; r.lastPad = g;
    switch (d) {
        case Input::Device::Gamepad: NoteActive(DeviceKind::Gamepad, g); break;
        case Input::Device::Touch: NoteActive(DeviceKind::Touch); break;
        default: NoteActive(DeviceKind::Keyboard); break;
    }
}

DeviceKind DeviceRegistry::ActiveKind() { return R().activeKind; }
int DeviceRegistry::ActiveSlot() { return R().activeKind == DeviceKind::Gamepad ? R().activeSlot : -1; }
DeviceIdentity DeviceRegistry::Active() {
    RegState& r = R();
    if (r.activeKind == DeviceKind::Gamepad && ValidSlot(r.activeSlot) && r.present[r.activeSlot]) return r.pad[r.activeSlot];
    return r.activeKind == DeviceKind::Touch ? TouchDevice() : KeyboardMouseDevice();
}

bool DeviceRegistry::PopEvent(DeviceEvent& out) {
    RegState& r = R();
    if (r.events.empty()) return false;
    out = r.events.front();
    r.events.pop_front();
    return true;
}

void DeviceRegistry::Reset() { R() = RegState(); }

GlyphStyle ActivePromptStyle() {
    const DeviceIdentity a = DeviceRegistry::Active();
    return a.kind == DeviceKind::Gamepad ? a.style : GlyphStyle::Generic;
}

// ---- The Controllers page -----------------------------------------------------------------------------------------------
ControllerPageModel BuildControllerPage(std::uint32_t selectedId) {
    ControllerPageModel m;
    const DeviceIdentity active = DeviceRegistry::Active();
    m.activeText = "Last used: " + active.name;
    for (const DeviceIdentity& d : DeviceRegistry::Gamepads()) {
        ControllerRow r;
        r.id = d.stableId; r.slot = d.slot; r.name = d.name;
        r.type = FamilyName(d.family);
        if (d.family == ControllerFamily::Unknown || d.family == ControllerFamily::GenericDInput) r.type = "Generic controller";
        r.connection = ConnectionName(d.connection);
        r.battery = BatteryLabel(d.battery);
        r.player = "Player " + std::to_string(d.slot + 1);
        r.usbId = FormatUsbId(d.vendor, d.product);
        r.maker = d.maker.empty() ? "Unknown maker" : d.maker;
        r.recognised = d.recognised;
        r.active = active.kind == DeviceKind::Gamepad && active.stableId == d.stableId;
        r.style = d.style;
        m.rows.push_back(r);
    }
    if (m.rows.empty()) {
        m.emptyText = "No controllers connected. Plug one in with a USB cable, or pair it over Bluetooth in the system's settings; "
                      "it shows up here at once.";
        return m;
    }
    for (int i = 0; i < (int)m.rows.size() && m.selected < 0; ++i) if (selectedId && m.rows[(size_t)i].id == selectedId) m.selected = i;
    for (int i = 0; i < (int)m.rows.size() && m.selected < 0; ++i) if (m.rows[(size_t)i].active) m.selected = i;
    if (m.selected < 0) m.selected = 0;
    const ControllerRow& row = m.rows[(size_t)m.selected];
    const DeviceIdentity* d = DeviceRegistry::Gamepad(row.slot);
    if (!d) return m;
    m.test = true;
    m.live = DeviceRegistry::Live(row.slot);
    for (int b = 0; b < Input::PadButtonCount; ++b) {
        if (b == Input::PadGuide && !d->Has(CapGuide)) continue;
        ControllerTestButton t; t.padButton = b; t.label = PadButtonName(b, d->family); t.down = m.live.Down(b);
        m.buttons.push_back(t);
    }
    m.confirmPrompt = PromptGlyphFor(d->style, Input::PadA).text;
    m.backPrompt = PromptGlyphFor(d->style, Input::PadB).text;
    std::string notes;
    if (d->vendor == 0 && d->product == 0) notes += "The system did not report this controller's vendor and product id, so it is named from what the system calls it. ";
    if (!d->recognised) notes += "Not recognised: it works as a generic controller. Setting up its buttons by hand comes in a later update. ";
    if (d->battery < 0) notes += "Battery: not reported for this controller. ";
    m.notes = Trim(notes);
    return m;
}

} // namespace okay
