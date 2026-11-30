// OkayInput stage 2, the device model (okay/Input/DeviceModel.hpp, docs/engine/input_plan.md):
//  1. the Windows pairing of XInput slots with Raw Input "IG_" devices, the path rules and the battery mapping
//     (engine/src/Platform/Win32PadIdentity.hpp, pure: fake Raw Input and XInput data);
//  2. the vendor / product id table and the names, types, makers and capabilities it gives;
//  3. Linux evdev ids through the existing pipe harness (fake devices);
//  4. hot-plug through PadSet with fake pads: connect, disconnect, replug keeps the stable id and the slot;
//  5. the active-device switch and its events;
//  6. the prompt glyph per device type;
//  7. the Controllers page model.
// Expected values are worked out by hand from the rules in those headers and the public USB ids; no device is needed.
#include "test_framework.hpp"
#include "Win32PadIdentity.hpp"
#include "okay/Input/DeviceModel.hpp"
#include "okay/Input/PlatformGamepad.hpp"
#if defined(__linux__) && !defined(__EMSCRIPTEN__) && defined(OKAY_TEST_EVDEV)
#include "OwnLinux.hpp"
#include <linux/input.h>
#include <unistd.h>
#endif
#include <memory>
#include <string>

using namespace okay;
namespace pf = okay::platform;
namespace wp = okay::platform::win32pad;

namespace {

void Win32Paths() {
    // USB HID collection of an Xbox 360 pad (the XInput "IG_" form) and a Bluetooth DualShock 4 (the "VID&" form).
    const std::string usb = "\\\\?\\HID#VID_045E&PID_028E&IG_00#3&1b5a9c3&0&0000#{4d1e55b2-f16f-11cf-88cb-001111000030}";
    const std::string bt = "\\\\?\\HID#{00001124-0000-1000-8000-00805f9b34fb}_VID&0002054c_PID&09cc&Col01#8&2f2a1b7&0&0000#{4d1e55b2-f16f-11cf-88cb-001111000030}";
    const std::string ble = "\\\\?\\HID#{00001812-0000-1000-8000-00805f9b34fb}_Dev_VID&02045e_PID&0b13_REV&0509#9&1a2b3c4d&0&0000#{4d1e55b2-f16f-11cf-88cb-001111000030}";
    CHECK(wp::BusFromPath(usb) == wp::kBusUsb);
    CHECK(wp::BusFromPath(bt) == wp::kBusBluetooth);
    CHECK(wp::BusFromPath(ble) == wp::kBusBluetooth);
    CHECK(wp::BusFromPath("\\\\?\\BTHLEDevice#{00001812-...}") == wp::kBusBluetooth);
    CHECK(wp::BusFromPath("") == wp::kBusUnknown);
    CHECK(wp::BusFromPath("\\\\?\\ROOT#SYSTEM#0001") == wp::kBusUnknown);
    uint16_t v = 0, p = 0;
    CHECK(wp::ParseBluetoothVidPid(bt, v, p) && v == 0x054C && p == 0x09CC);
    CHECK(!wp::ParseBluetoothVidPid(usb, v, p));                  // the USB form is Win32Hid.hpp's ParseVidPid
    CHECK(!wp::ParseBluetoothVidPid("VID&00020zzz_PID&1234", v, p));
    // BLE paths carry a 6-digit vendor field: not the 8-digit classic form, so no ids (the backend asks RIDI_DEVICEINFO first)
    CHECK(!wp::ParseBluetoothVidPid(ble, v, p));

    // XInputGetBatteryInformation: BATTERY_TYPE_WIRED 1, ALKALINE 2, NIMH 3, DISCONNECTED 0, UNKNOWN 0xFF; levels 0..3
    CHECK(wp::PowerFromXInputBattery(1, 0) == 4);
    CHECK(wp::PowerFromXInputBattery(2, 3) == 3 && wp::PowerFromXInputBattery(3, 1) == 1 && wp::PowerFromXInputBattery(2, 0) == 0);
    CHECK(wp::PowerFromXInputBattery(0, 3) == -1 && wp::PowerFromXInputBattery(0xFF, 2) == -1 && wp::PowerFromXInputBattery(2, 9) == -1);
    CHECK(wp::XInputBus(wp::kBusBluetooth, true, 3) == wp::kBusBluetooth);   // Xbox One S / Series over Bluetooth
    CHECK(wp::XInputBus(wp::kBusUsb, true, 2) == wp::kBusWireless);          // through the Xbox wireless receiver
    CHECK(wp::XInputBus(wp::kBusUsb, false, 4) == wp::kBusUsb);
    CHECK(wp::XInputBus(wp::kBusUnknown, false, 4) == wp::kBusUsb);          // no device paired, but the battery says wired
    CHECK(wp::XInputBus(wp::kBusUnknown, false, -1) == wp::kBusUnknown);
    CHECK(std::string(wp::XInputSubTypeName(0x02)) == "Racing wheel" && std::string(wp::XInputSubTypeName(0x01)).empty());
}

void Win32Matcher() {
    // One pad: the slot connects after its device arrived; ids are exact.
    {
        wp::XInputIdentityMatcher m;
        m.DeviceArrived(11, 0x045E, 0x0B12, wp::kBusUsb, "Xbox Wireless Controller", "pathA", 1000);
        m.SlotConnected(0, 1300);
        const wp::XIdentity id = m.Identity(0);
        CHECK(id.vid == 0x045E && id.pid == 0x0B12 && id.match == wp::Match::Exact && id.name == "Xbox Wireless Controller");
        CHECK(m.Identity(1).match == wp::Match::None && m.Identity(1).vid == 0);
        CHECK(m.Identity(-1).vid == 0 && m.Identity(7).vid == 0);
    }
    // The device arrives a moment after the slot (late ids): the slot waits for it.
    {
        wp::XInputIdentityMatcher m;
        m.SlotConnected(2, 500);
        CHECK(m.Identity(2).match == wp::Match::None);
        m.DeviceArrived(5, 0x045E, 0x028E, wp::kBusUsb, "", "p", 900);
        CHECK(m.Identity(2).pid == 0x028E && m.Identity(2).match == wp::Match::Exact);
    }
    // Two different models: paired by the arrival time nearest each slot's connection, and marked as a guess.
    {
        wp::XInputIdentityMatcher m;
        m.DeviceArrived(1, 0x045E, 0x028E, wp::kBusUsb, "360", "p1", 1000);    // a 360 pad at 1 s
        m.DeviceArrived(2, 0x045E, 0x0B13, wp::kBusBluetooth, "Series", "p2", 9000);   // a Series pad at 9 s
        m.SlotConnected(1, 9200);   // slot 1 at 9.2 s: the Series pad
        m.SlotConnected(0, 1100);   // slot 0 at 1.1 s ... connected later in code, but earlier in time: picks first
        CHECK(m.Identity(0).pid == 0x028E);
        CHECK(m.Identity(1).pid == 0x0B13 && m.Identity(1).bus == wp::kBusBluetooth);
        CHECK(m.Identity(0).match == wp::Match::Guess || m.Identity(0).match == wp::Match::Exact);   // the last one left is alone: exact
        // Unplug the 360 pad: its slot and device both go; the Series pad keeps its pairing.
        m.SlotDisconnected(0);
        m.DeviceLeft(1);
        CHECK(m.Identity(0).vid == 0 && m.Identity(1).pid == 0x0B13 && m.DeviceCount() == 1);
        // Replug the 360 pad into slot 0: paired again.
        m.DeviceArrived(3, 0x045E, 0x028E, wp::kBusUsb, "360", "p1", 20000);
        m.SlotConnected(0, 20100);
        CHECK(m.Identity(0).pid == 0x028E && m.Identity(0).match == wp::Match::Exact);
        // The same device announced twice is one device.
        m.DeviceArrived(3, 0x045E, 0x028E, wp::kBusUsb, "360", "p1", 20200);
        CHECK(m.DeviceCount() == 2);
    }
    // A device that leaves while paired leaves the slot without ids (never someone else's).
    {
        wp::XInputIdentityMatcher m;
        m.DeviceArrived(1, 0x045E, 0x02EA, wp::kBusUsb, "", "", 0);
        m.SlotConnected(0, 10);
        m.DeviceLeft(1);
        CHECK(m.Identity(0).vid == 0);
    }
}

void IdTable() {
    struct Row { uint16_t v, p; ControllerFamily f; const char* name; const char* maker; GlyphStyle style; };
    const Row rows[] = {
        {0x045E, 0x028E, ControllerFamily::Xbox360, "Xbox 360 Controller", "Microsoft", GlyphStyle::Xbox},
        {0x045E, 0x02EA, ControllerFamily::XboxOne, "Xbox One Controller", "Microsoft", GlyphStyle::Xbox},
        {0x045E, 0x0B13, ControllerFamily::XboxSeries, "Xbox Series X|S Controller", "Microsoft", GlyphStyle::Xbox},
        {0x054C, 0x05C4, ControllerFamily::DualShock4, "DualShock 4 Wireless Controller", "Sony", GlyphStyle::PlayStation},
        {0x054C, 0x09CC, ControllerFamily::DualShock4, "DualShock 4 Wireless Controller", "Sony", GlyphStyle::PlayStation},
        {0x054C, 0x0CE6, ControllerFamily::DualSense, "DualSense Wireless Controller", "Sony", GlyphStyle::PlayStation},
        {0x054C, 0x0DF2, ControllerFamily::DualSenseEdge, "DualSense Edge Wireless Controller", "Sony", GlyphStyle::PlayStation},
        {0x057E, 0x2009, ControllerFamily::SwitchPro, "Nintendo Switch Pro Controller", "Nintendo", GlyphStyle::Nintendo},
        {0x057E, 0x2006, ControllerFamily::JoyConLeft, "Joy-Con (L)", "Nintendo", GlyphStyle::Nintendo},
        {0x057E, 0x2007, ControllerFamily::JoyConRight, "Joy-Con (R)", "Nintendo", GlyphStyle::Nintendo},
    };
    for (const Row& r : rows) {
        GamepadIdentity gi; gi.vendor = r.v; gi.product = r.p; gi.name = "whatever the system says";
        const DeviceIdentity d = IdentifyGamepad(gi, 1, "", 3, 0);
        CHECK(d.family == r.f);
        CHECK(d.name == r.name);
        CHECK(d.maker == r.maker);
        CHECK(d.style == r.style);
        CHECK(d.recognised);
        CHECK(d.matchedBy == "usb id");
        CHECK(d.connection == Connection::Usb);
        CHECK(d.Has(CapBattery) && d.Has(CapRumble) && d.Has(CapGuide));
    }
    // Capabilities by family
    GamepadIdentity ds; ds.vendor = 0x054C; ds.product = 0x0CE6;
    const DeviceIdentity dse = IdentifyGamepad(ds, 2, "a0:b1:c2", -1, 0);
    CHECK(dse.Has(CapTouchpad) && dse.Has(CapGyro) && dse.Has(CapLightbar) && dse.Has(CapAdaptiveTriggers) && dse.Has(CapMute));
    CHECK(!dse.Has(CapBattery) && dse.battery == -1 && dse.connection == Connection::Bluetooth && dse.serial == "a0:b1:c2");
    GamepadIdentity xs; xs.vendor = 0x045E; xs.product = 0x0B12;
    CHECK(IdentifyGamepad(xs, 3, "", 4, 0).Has(CapTriggerRumble) && IdentifyGamepad(xs, 3, "", 4, 0).connection == Connection::Wireless);
    // Unknown devices: "Generic controller", not recognised; a named third-party pad keeps its own name.
    GamepadIdentity unk; unk.vendor = 0x1234; unk.product = 0x5678; unk.axes = 4; unk.buttons = 12; unk.hats = 1;
    const DeviceIdentity u = IdentifyGamepad(unk, 1, "", -1, 0);
    CHECK(u.name == "Generic controller" && !u.recognised && u.maker.empty() && u.style == GlyphStyle::Generic);
    GamepadIdentity third; third.vendor = 0x20D6; third.product = 0x0001; third.name = "  PowerA Wired Controller  ";
    const DeviceIdentity t = IdentifyGamepad(third, 1, "", 4, 0);
    CHECK(t.name == "PowerA Wired Controller" && t.maker == "PowerA");
    // The Windows fallback when no "IG_" device was paired: named "Xbox controller", Xbox prompts
    GamepadIdentity xi; xi.name = "Xbox controller";
    const DeviceIdentity x = IdentifyGamepad(xi, 0, "", -1, 0);
    CHECK(x.style == GlyphStyle::Xbox && x.name == "Xbox controller" && x.connection == Connection::Unknown);
    // Labels
    CHECK(std::string(ConnectionName(Connection::Bluetooth)) == "Bluetooth" && std::string(ConnectionName(ConnectionFromBus(3))) == "Wireless receiver");
    CHECK(std::string(BatteryLabel(4)) == "Wired" && std::string(BatteryLabel(1)) == "Low" && std::string(BatteryLabel(-1)) == "Unknown");
    CHECK(std::string(MakerName(0x2DC8)) == "8BitDo" && std::string(MakerName(0xFFFF)).empty());
    CHECK(StableDeviceId(1, 2, "a", 0) != StableDeviceId(1, 2, "a", 1) && StableDeviceId(1, 2, "a", 0) == StableDeviceId(1, 2, "a", 0));
    CHECK(StableDeviceId(1, 2, "a", 0) != 0);
}

#if defined(__linux__) && !defined(__EMSCRIPTEN__) && defined(OKAY_TEST_EVDEV)
void Evdev() {
    using namespace okay::platform::own;
    CHECK(EvdevBus(0x03) == 1 && EvdevBus(0x05) == 2 && EvdevBus(0x06) == 4 && EvdevBus(0x19) == 0);
    int fds[2];
    CHECK(pipe(fds) == 0);
    EvdevCaps caps;
    for (int a : {ABS_X, ABS_Y, ABS_RX, ABS_RY}) { caps.abs[a].present = true; caps.abs[a].min = -32768; caps.abs[a].max = 32767; }
    caps.bustype = 0x05; caps.vendor = 0x054C; caps.product = 0x09CC; caps.version = 0x8100; caps.uniq = "aa:bb:cc:dd:ee:ff";
    std::unique_ptr<pf::Gamepad> pad = OpenEvdevFromFd(fds[0], caps, "Wireless Controller");
    CHECK(pad->VendorId() == 0x054C && pad->ProductId() == 0x09CC && pad->Bus() == 2 && std::string(pad->Serial()) == caps.uniq);
    const DeviceIdentity d = ReadDeviceIdentity(*pad);
    CHECK(d.family == ControllerFamily::DualShock4 && d.name == "DualShock 4 Wireless Controller" && d.connection == Connection::Bluetooth);
    close(fds[1]);
}
#endif

// A fake controller with the stage 2 identity calls.
struct FakePad final : pf::Gamepad {
    int id = 1; uint16_t vid = 0, pid = 0; int bus = 1, power = -1; std::string name = "fake", serial;
    int16_t axis[6] = {}; bool btn[15] = {};
    int InstanceId() const override { return id; }
    const char* Name() const override { return name.c_str(); }
    int16_t Axis(pf::GamepadAxis a) const override { return axis[(int)a]; }
    bool Button(pf::GamepadButton b) const override { return btn[(int)b]; }
    bool Rumble(uint16_t, uint16_t, uint32_t) override { return true; }
    uint16_t VendorId() const override { return vid; }
    uint16_t ProductId() const override { return pid; }
    int PowerLevel() const override { return power; }
    int Bus() const override { return bus; }
    const char* Serial() const override { return serial.c_str(); }
};
std::unique_ptr<FakePad> MakePad(int id, uint16_t vid, uint16_t pid, const char* name, int bus = 1) {
    auto p = std::make_unique<FakePad>();
    p->id = id; p->vid = vid; p->pid = pid; p->name = name; p->bus = bus;
    return p;
}
int CountEvents(DeviceEventType t, std::string* lastText = nullptr) {
    int n = 0; DeviceEvent e;
    while (DeviceRegistry::PopEvent(e)) if (e.type == t) { ++n; if (lastText) *lastText = e.text; }
    return n;
}
void ResetAll() { DeviceRegistry::Reset(); PadProfiles::Reset(); }

void HotPlug() {
    ResetAll();
    PadSet set;
    const int s0 = set.Attach(MakePad(1, 0x054C, 0x0CE6, "DualSense Wireless Controller", 1));
    CHECK(s0 == 0);
    std::string text;
    CHECK(CountEvents(DeviceEventType::Connected, &text) == 1);
    CHECK(text == "DualSense Wireless Controller connected");
    const DeviceIdentity* d = DeviceRegistry::Gamepad(0);
    CHECK(d && d->slot == 0 && d->connection == Connection::Usb && d->stableId != 0);
    const std::uint32_t firstId = d ? d->stableId : 0;
    const std::uint64_t gen = DeviceRegistry::Generation();
    // a second pad of another make takes slot 1
    CHECK(set.Attach(MakePad(2, 0x045E, 0x0B12, "Xbox Wireless Controller", 3)) == 1);
    CHECK(DeviceRegistry::Count() == 2 && DeviceRegistry::Generation() > gen);
    CHECK(DeviceRegistry::Gamepad(1)->name == "Xbox Series X|S Controller" && DeviceRegistry::Gamepad(1)->connection == Connection::Wireless);
    // unplug the DualSense: Disconnected, slot 0 free
    CHECK(set.Remove(1) == 0);
    CHECK(CountEvents(DeviceEventType::Disconnected, &text) == 1 && text == "DualSense Wireless Controller disconnected");
    CHECK(DeviceRegistry::Gamepad(0) == nullptr && DeviceRegistry::Count() == 1);
    // replug it: the same stable id and the same slot again
    CHECK(set.Attach(MakePad(3, 0x054C, 0x0CE6, "DualSense Wireless Controller", 2)) == 0);
    CHECK(DeviceRegistry::Gamepad(0) && DeviceRegistry::Gamepad(0)->stableId == firstId);
    CHECK(DeviceRegistry::Gamepad(0)->connection == Connection::Bluetooth);   // now over Bluetooth, still the same device
    // two identical pads get different ids; each keeps its own across a replug
    CHECK(set.Attach(MakePad(4, 0x054C, 0x0CE6, "DualSense Wireless Controller", 1)) == 2);
    const std::uint32_t twinId = DeviceRegistry::Gamepad(2)->stableId;
    CHECK(twinId != firstId);
    CHECK(set.Remove(4) == 2);
    CHECK(set.Attach(MakePad(5, 0x054C, 0x0CE6, "DualSense Wireless Controller", 1)) == 2);
    CHECK(DeviceRegistry::Gamepad(2)->stableId == twinId && DeviceRegistry::Gamepad(0)->stableId == firstId);
    // a serial number tells identical pads apart by themselves
    auto withSerial = MakePad(6, 0x045E, 0x028E, "Controller (XBOX 360 For Windows)", 1); withSerial->serial = "SER-1";
    CHECK(set.Attach(std::move(withSerial)) == 3);
    CHECK(DeviceRegistry::Gamepad(3)->stableId == StableDeviceId(0x045E, 0x028E, "SER-1", 0));
    // late ids (Windows pairs an XInput slot with its device a moment after it connects): kept id, new name, no event
    ResetAll();
    PadSet late;
    FakePad* raw = nullptr;
    { auto p = MakePad(10, 0, 0, "Xbox controller", 0); raw = p.get(); late.Attach(std::move(p)); }
    CountEvents(DeviceEventType::Connected);
    const std::uint32_t lateId = DeviceRegistry::Gamepad(0)->stableId;
    CHECK(DeviceRegistry::Gamepad(0)->name == "Xbox controller");
    raw->vid = 0x045E; raw->pid = 0x0B13; raw->name = "Xbox Wireless Controller"; raw->bus = 2; raw->power = 2;
    late.Watch();
    CHECK(DeviceRegistry::Gamepad(0)->name == "Xbox Series X|S Controller" && DeviceRegistry::Gamepad(0)->stableId == lateId);
    CHECK(DeviceRegistry::Gamepad(0)->battery == 2 && DeviceRegistry::Gamepad(0)->connection == Connection::Bluetooth);
    CHECK(CountEvents(DeviceEventType::Connected) == 0);
    late.CloseAll();
    CHECK(DeviceRegistry::Count() == 0);
    CHECK(CountEvents(DeviceEventType::Disconnected) == 0);   // closing at exit is silent
}

void ActiveDevice() {
    ResetAll();
    CHECK(DeviceRegistry::ActiveKind() == DeviceKind::Keyboard && DeviceRegistry::Active().name == "Keyboard and mouse");
    PadSet set;
    FakePad* ps = nullptr; FakePad* xb = nullptr;
    { auto p = MakePad(1, 0x054C, 0x05C4, "Wireless Controller"); ps = p.get(); set.Attach(std::move(p)); }
    { auto p = MakePad(2, 0x057E, 0x2009, "Pro Controller"); xb = p.get(); set.Attach(std::move(p)); }
    CountEvents(DeviceEventType::Connected);
    set.Watch();                       // nothing pressed: no switch
    CHECK(DeviceRegistry::ActiveKind() == DeviceKind::Keyboard && CountEvents(DeviceEventType::ActiveChanged) == 0);
    CHECK(ActivePromptStyle() == GlyphStyle::Generic);
    ps->btn[(int)pf::GamepadButton::A] = true;
    set.Watch();
    CHECK(DeviceRegistry::ActiveKind() == DeviceKind::Gamepad && DeviceRegistry::ActiveSlot() == 0);
    std::string text;
    CHECK(CountEvents(DeviceEventType::ActiveChanged, &text) == 1 && text == "DualShock 4 Wireless Controller");
    CHECK(ActivePromptStyle() == GlyphStyle::PlayStation);
    set.Watch();                       // still held: no new event
    CHECK(CountEvents(DeviceEventType::ActiveChanged) == 0);
    // the Switch pad's stick pushed past half way
    xb->axis[(int)pf::GamepadAxis::LeftX] = 30000;
    set.Watch();
    CHECK(DeviceRegistry::ActiveSlot() == 1 && ActivePromptStyle() == GlyphStyle::Nintendo && CountEvents(DeviceEventType::ActiveChanged) == 1);
    // a small stick drift does not steal it back
    ps->btn[(int)pf::GamepadButton::A] = false; ps->axis[(int)pf::GamepadAxis::RightX] = 6000;
    set.Watch();
    CHECK(DeviceRegistry::ActiveSlot() == 1);
    // the keyboard (and the mouse, which counts as the same device)
    DeviceRegistry::NoteActive(DeviceKind::Mouse);
    CHECK(DeviceRegistry::ActiveKind() == DeviceKind::Keyboard && DeviceRegistry::ActiveSlot() == -1 && CountEvents(DeviceEventType::ActiveChanged) == 1);
    DeviceRegistry::NoteActive(DeviceKind::Keyboard);
    CHECK(CountEvents(DeviceEventType::ActiveChanged) == 0);
    DeviceRegistry::NoteActive(DeviceKind::Gamepad, 6);   // an empty slot is ignored
    CHECK(DeviceRegistry::ActiveKind() == DeviceKind::Keyboard);
    // unplugging the active pad gives the prompts back to the keyboard
    DeviceRegistry::NoteActive(DeviceKind::Gamepad, 0);
    CountEvents(DeviceEventType::ActiveChanged);
    set.Remove(1);
    CHECK(DeviceRegistry::ActiveKind() == DeviceKind::Keyboard);
    // the triggers count as buttons in the live view, and as activity
    xb->axis[(int)pf::GamepadAxis::TriggerRight] = 32767;
    set.Watch();
    CHECK(DeviceRegistry::Live(1).Down(Input::PadRT) && DeviceRegistry::Live(1).rt > 0.99f && DeviceRegistry::ActiveSlot() == 1);
    CHECK(DeviceRegistry::Live(1).lx > 0.9f);
    // Tick follows Input's last device when a game feeds Input
    Input::FeedGamepadRaw(1, {}, {}, 0, 0, 1u << Input::PadA, true);
    DeviceRegistry::Tick();
    DeviceRegistry::NoteActive(DeviceKind::Keyboard);
    DeviceRegistry::Tick();            // Input's last device has not changed since: the keyboard stays
    CHECK(DeviceRegistry::ActiveKind() == DeviceKind::Keyboard);
}

void Glyphs() {
    CHECK(PromptGlyphFor(GlyphStyle::Xbox, Input::PadA).text == "A" && PromptGlyphFor(GlyphStyle::Xbox, Input::PadY).text == "Y");
    CHECK(PromptGlyphFor(GlyphStyle::Xbox, Input::PadA).shape == PromptShape::Letter);
    CHECK(PromptGlyphFor(GlyphStyle::PlayStation, Input::PadA).shape == PromptShape::Cross);
    CHECK(PromptGlyphFor(GlyphStyle::PlayStation, Input::PadB).shape == PromptShape::Circle);
    CHECK(PromptGlyphFor(GlyphStyle::PlayStation, Input::PadX).shape == PromptShape::Square);
    CHECK(PromptGlyphFor(GlyphStyle::PlayStation, Input::PadY).shape == PromptShape::Triangle);
    CHECK(PromptGlyphFor(GlyphStyle::PlayStation, Input::PadA).symbol == "\xE2\x9C\x95" && PromptGlyphFor(GlyphStyle::PlayStation, Input::PadA).text == "Cross");
    CHECK(PromptGlyphFor(GlyphStyle::PlayStation, Input::PadLB).text == "L1" && PromptGlyphFor(GlyphStyle::PlayStation, Input::PadStart).text == "Options");
    // Nintendo: the bottom button is B, the right one A, the left one Y, the top one X
    CHECK(PromptGlyphFor(GlyphStyle::Nintendo, Input::PadA).text == "B" && PromptGlyphFor(GlyphStyle::Nintendo, Input::PadB).text == "A");
    CHECK(PromptGlyphFor(GlyphStyle::Nintendo, Input::PadX).text == "Y" && PromptGlyphFor(GlyphStyle::Nintendo, Input::PadY).text == "X");
    CHECK(PromptGlyphFor(GlyphStyle::Nintendo, Input::PadRT).text == "ZR");
    CHECK(PromptGlyphFor(GlyphStyle::Xbox, Input::PadBack).text == "View" && PromptGlyphFor(GlyphStyle::Generic, Input::PadBack).text == "Back");
    CHECK(PromptGlyphFor(GlyphStyle::Xbox, 99).text == "?" && PromptGlyphFor(GlyphStyle::Xbox, -1).text == "?");
}

void Page() {
    ResetAll();
    ControllerPageModel m = BuildControllerPage(0);
    CHECK(m.rows.empty() && !m.emptyText.empty() && !m.test && m.selected == -1);
    CHECK(m.activeText == "Last used: Keyboard and mouse");
    PadSet set;
    FakePad* ds = nullptr;
    { auto p = MakePad(1, 0x054C, 0x0CE6, "DualSense Wireless Controller", 2); p->power = 1; ds = p.get(); set.Attach(std::move(p)); }
    set.Attach(MakePad(2, 0, 0, "", 1));   // an unknown pad: no ids, no name (the host still has a layout for it)
    set.Watch();
    m = BuildControllerPage(0);
    CHECK(m.rows.size() == 2);
    CHECK(m.rows[0].name == "DualSense Wireless Controller" && m.rows[0].type == "DualSense" && m.rows[0].connection == "Bluetooth");
    CHECK(m.rows[0].battery == "Low" && m.rows[0].player == "Player 1" && m.rows[0].usbId == "0x054c:0x0ce6" && m.rows[0].maker == "Sony");
    CHECK(m.rows[1].name == "Generic controller" && m.rows[1].type == "Generic controller" && !m.rows[1].recognised && m.rows[1].maker == "Unknown maker" && m.rows[1].usbId == "none");
    CHECK(m.selected == 0 && m.test);   // nothing chosen, nothing active: the first
    CHECK(m.confirmPrompt == "Cross" && m.backPrompt == "Circle");
    bool sawGuide = false, sawCross = false;
    for (const ControllerTestButton& b : m.buttons) { if (b.padButton == Input::PadGuide) sawGuide = b.label == "PS"; if (b.padButton == Input::PadA) sawCross = b.label == "Cross" && !b.down; }
    CHECK(sawGuide && sawCross);
    CHECK(m.notes.empty());
    // press Cross: lit in the test view, and the DualSense is the active row
    ds->btn[(int)pf::GamepadButton::A] = true; ds->axis[(int)pf::GamepadAxis::LeftY] = -32767;   // stick up (+y down in the platform layer)
    set.Watch();
    m = BuildControllerPage(0);
    for (const ControllerTestButton& b : m.buttons) if (b.padButton == Input::PadA) CHECK(b.down);
    CHECK(m.live.ly > 0.9f && m.rows[0].active && m.activeText == "Last used: DualSense Wireless Controller");
    // choose the unknown pad: its row is selected, its notes say what is missing
    m = BuildControllerPage(m.rows[1].id);
    CHECK(m.selected == 1 && m.test);
    CHECK(m.notes.find("vendor and product id") != std::string::npos && m.notes.find("Not recognised") != std::string::npos &&
          m.notes.find("Battery") != std::string::npos);
    CHECK(m.confirmPrompt == "A");
    // a chosen id that has gone falls back to the active pad
    m = BuildControllerPage(12345);
    CHECK(m.selected == 0);
}

} // namespace

int main() {
    RUN_SUITE("device_model");
    Win32Paths();
    Win32Matcher();
    IdTable();
#if defined(__linux__) && !defined(__EMSCRIPTEN__) && defined(OKAY_TEST_EVDEV)
    Evdev();
#endif
    HotPlug();
    ActiveDevice();
    Glyphs();
    Page();
    TEST_MAIN_RESULT();
}
