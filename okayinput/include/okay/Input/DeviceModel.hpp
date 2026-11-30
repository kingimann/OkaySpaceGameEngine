#pragma once
// OkayInput stage 2: the device model (docs/engine/input_plan.md, stage 2). Who each connected input device is, the way
// Steam shows it: maker and model ("DualSense Wireless Controller"), its type, how it is connected (USB, Bluetooth, the
// maker's wireless receiver), what it has (rumble, touchpad, gyro ...), its battery, the player slot it took and an id
// that stays the same when it is unplugged and plugged back in. Keyboard, mouse and touch are devices too, so "the device
// used last" (for button prompts) treats them the same way.
//
// Pure logic and static state: no OS calls. The platform backends say what they know through platform::Gamepad
// (VendorId, ProductId, Name, Bus, Serial, PowerLevel); PadSet (Input/PlatformGamepad.hpp) turns that into a
// DeviceIdentity here on every connect, keeps the battery and a live snapshot of the controls current, and reports
// connects, disconnects and the active-device switch as DeviceEvents. The launcher's and the editor's Controllers pages
// (shared/ControllersPageUI.hpp) and their toasts read them.
//
// The vendor / product id table is GamepadInfo.cpp's (written from public USB id lists, as facts); MakerName and
// ControllerProductName below are our own wording of each maker's and model's public name. No logos, no other
// project's tables.
#include "okay/Input/GamepadInfo.hpp"
#include "okay/Input/Input.hpp"
#include <cstdint>
#include <string>
#include <vector>

namespace okay {

enum class DeviceKind { Keyboard, Mouse, Touch, Gamepad };
enum class Connection { Unknown, Usb, Bluetooth, Wireless, Virtual };

/// What a device has. A bit is set when the hardware family has it or the host says it does.
enum DeviceCap : std::uint32_t {
    CapRumble = 1u << 0, CapTriggerRumble = 1u << 1, CapTouchpad = 1u << 2, CapGyro = 1u << 3, CapAccel = 1u << 4,
    CapLightbar = 1u << 5, CapPlayerLeds = 1u << 6, CapBattery = 1u << 7, CapAdaptiveTriggers = 1u << 8,
    CapShare = 1u << 9, CapMute = 1u << 10, CapPaddles = 1u << 11, CapGuide = 1u << 12
};

struct DeviceIdentity {
    std::uint32_t stableId = 0;     ///< the same after a replug (same model, serial or name, and order among identical ones)
    DeviceKind kind = DeviceKind::Gamepad;
    std::uint16_t vendor = 0, product = 0;
    std::string name;               ///< what we show: "DualSense Wireless Controller", "Generic controller" ...
    std::string hostName;           ///< what the system called it
    std::string maker;              ///< "Sony", "Microsoft" ...; "" when the vendor id is unknown
    std::string serial;
    ControllerFamily family = ControllerFamily::Unknown;
    GlyphStyle style = GlyphStyle::Generic;
    Connection connection = Connection::Unknown;
    std::uint32_t caps = 0;         ///< DeviceCap bits
    int battery = -1;               ///< -1 unknown, 0 empty, 1 low, 2 medium, 3 full, 4 wired (platform::Gamepad::PowerLevel)
    int slot = -1;                  ///< player slot 0..Input::kMaxGamepads-1 (gamepads), -1 for the others
    bool recognised = false;        ///< false: fell back to "Generic controller" (manual setup comes later, stage 9)
    std::string matchedBy;          ///< how the family was decided ("usb id", "name", ...)
    bool Has(DeviceCap c) const { return (caps & (std::uint32_t)c) != 0; }
};

const char* ConnectionName(Connection c);        ///< "USB", "Bluetooth", "Wireless receiver", "Virtual", "Unknown"
Connection ConnectionFromBus(int bus);           ///< platform::Gamepad::Bus() numbers
const char* MakerName(std::uint16_t vendor);     ///< "" when unknown
/// The model's name as its maker sells it ("DualSense Wireless Controller"); "Generic controller" for one we do not know.
std::string ControllerProductName(ControllerFamily f);
/// "Full", "Medium", "Low", "Empty", "Wired", "Unknown".
const char* BatteryLabel(int power);
/// A hash (StringId::HashOf, folded to 32 bits) of vendor, product, serial (or the name when there is no serial) and the order among identical devices.
std::uint32_t StableDeviceId(std::uint16_t vendor, std::uint16_t product, const std::string& serialOrName, int ordinal);

/// What a host told us about a controller, turned into a DeviceIdentity (stableId and slot are set by DeviceRegistry).
/// `hostCaps` adds DeviceCap bits the host knows it can drive (rumble, sensors ...).
DeviceIdentity IdentifyGamepad(const GamepadIdentity& id, int bus, const std::string& serial, int power, std::uint32_t hostCaps);
DeviceIdentity KeyboardMouseDevice();            ///< the keyboard and mouse together, as one "device" for prompts
DeviceIdentity TouchDevice();

// ---- Button prompts -------------------------------------------------------------------------------------------------
/// How a prompt glyph is drawn: a letter in a round badge (Xbox, Nintendo, generic) or one of the four PlayStation shapes.
enum class PromptShape { Letter, Cross, Circle, Square, Triangle };
struct PromptGlyph {
    PromptShape shape = PromptShape::Letter;
    std::string text;               ///< the letter or short name drawn in the badge ("A", "LB", "ZR", "Options"); for shapes the name ("Cross")
    std::string symbol;             ///< plain text for a text-only prompt: "A", "X" ... and the UTF-8 shape for PlayStation ("✕")
};
/// The glyph of an Input::PadButton (positional: PadA is the bottom face button) in this style. Xbox: A B X Y; PlayStation:
/// Cross Circle Square Triangle; Nintendo: B A Y X (the letters sit in other places); generic: the Xbox letters.
PromptGlyph PromptGlyphFor(GlyphStyle style, int padButton);
/// The style prompts should use now: the active device's (keyboard and touch give Generic, which a UI shows as keys).
GlyphStyle ActivePromptStyle();

// ---- The registry -----------------------------------------------------------------------------------------------------
enum class DeviceEventType { Connected, Disconnected, ActiveChanged };
struct DeviceEvent {
    DeviceEventType type = DeviceEventType::Connected;
    DeviceIdentity device;
    std::string text;               ///< ready for a toast: "DualSense Wireless Controller connected"
};

/// A controller's controls as they are now, for the live test view.
struct LivePad {
    bool present = false;
    std::uint32_t buttons = 0;      ///< bit per Input::PadButton (PadA .. PadGuide)
    float lx = 0, ly = 0, rx = 0, ry = 0;   ///< -1..1, +y up
    float lt = 0, rt = 0;           ///< 0..1
    bool Down(int padButton) const { return padButton >= 0 && padButton < 32 && ((buttons >> padButton) & 1u); }
};

class DeviceRegistry {
public:
    /// A controller took `slot`. Gives it its stable id (the lowest free order among identical devices) and queues
    /// DeviceConnected. Returns the stored identity.
    static const DeviceIdentity& Connect(int slot, DeviceIdentity id, bool notify = true);
    /// The controller in `slot` left: DeviceDisconnected (and, if it was the active device, the keyboard becomes active).
    static void Disconnect(int slot, bool notify = true);
    /// The host learned more about the controller in `slot` (ids that arrived late): keeps its stable id and slot, no event.
    static void Refresh(int slot, const DeviceIdentity& id);
    static void SetBattery(int slot, int power);
    /// The live snapshot; a button press or a stick or trigger pushed past half way makes this pad the active device.
    static void SetLive(int slot, const LivePad& live);
    static const LivePad& Live(int slot);
    /// The controller in `slot`, or nullptr.
    static const DeviceIdentity* Gamepad(int slot);
    /// Every connected controller, by slot.
    static std::vector<DeviceIdentity> Gamepads();
    static int Count();
    /// Changes on every connect, disconnect and refresh (a UI rebuilds its list when it changes).
    static std::uint64_t Generation();

    /// This device was just used. Queues ActiveDeviceChanged when it is not the active one already. Keyboard and mouse
    /// count as one device.
    static void NoteActive(DeviceKind kind, int slot = -1);
    /// For hosts that feed Input: follows Input::LastDevice() / LastGamepad() when they change.
    static void Tick();
    static DeviceKind ActiveKind();
    static int ActiveSlot();           ///< the active controller's slot, -1 when the keyboard or touch is active
    static DeviceIdentity Active();

    static bool PopEvent(DeviceEvent& out);
    static void Reset();               ///< forget everything (tests)
};

// ---- The Controllers page (launcher Settings > Controllers, editor Project Settings > Input > Controllers) ------------
struct ControllerRow {
    std::uint32_t id = 0;
    int slot = -1;
    std::string name, type, connection, battery, player, usbId, maker;
    bool recognised = false, active = false;
    GlyphStyle style = GlyphStyle::Generic;
};
struct ControllerTestButton { int padButton = 0; std::string label; bool down = false; };
struct ControllerPageModel {
    std::vector<ControllerRow> rows;
    int selected = -1;                 ///< index into rows (the chosen id, else the active pad, else the first)
    std::string emptyText;             ///< shown when rows is empty
    std::string activeText;            ///< "Last used: Keyboard and mouse"
    // The live test view of the selected controller.
    bool test = false;
    LivePad live;
    std::vector<ControllerTestButton> buttons;
    std::string confirmPrompt, backPrompt;   ///< "A" / "Cross" / "B": what selects and what goes back with this pad
    std::string notes;                 ///< what is not known ("Battery: Windows does not report it for this controller")
};
/// The page as it is now. `selectedId` is the row the person clicked (0: none).
ControllerPageModel BuildControllerPage(std::uint32_t selectedId);

} // namespace okay
