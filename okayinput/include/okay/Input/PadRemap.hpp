#pragma once
// OkayInput: controller remapping profiles (docs/engine/input_plan.md, section 13.2; the engine half of stage 5).
//
// A profile changes what a controller sends BEFORE Input and the actions see it: button to button (or off), swapped
// sticks, inverted axes, and per stick or trigger its own dead zone, outer zone, response curve and sensitivity. One
// profile holds several device blocks; each block says which controllers it is for (any, a type, a USB id, a name, or one
// exact device by its stable id). The most exact block that matches a controller is used for it.
//
// Two layers are active at once: the game's own profile (shipped next to the game, "input.okayremap") and the player's
// (in the save folder, or OKAY_PAD_REMAP=<file>). A matching block in the player's layer wins over the game's.
//
// Where it runs: FeedPadAt (Input/PlatformGamepad.hpp) calls ProcessRemapped for a pad that has a block, instead of
// Input::FeedGamepadRaw. A pad with no block is fed exactly as before. A number the block sets replaces the player's own
// Input::GamepadSettings value for that stick or trigger (so a block can lower the dead zone below the default); numbers
// it does not set keep the player's.
//
// A block can also send a button or a stick to the GAME'S OWN keyboard keys and mouse (stage 5, engine side), so a game
// made for the keyboard plays with a pad: FeedPadAt collects them in PadOutputs, PadSet::Feed adds the keys to the keys the
// host feeds Input with, and the host adds the mouse buttons and movement to the mouse it feeds. This is input inside our
// own process only: nothing is sent to Windows or to other programs (no SendInput, no virtual device, no driver). Output to
// other programs is stage 6, separate and later (section 11).
//
// Layers: "layer <name> hold <button>" starts a layer. While that button is held (it then does nothing else), the layer's
// own map / swap / off / key / mouse / stick lines replace the block's for the buttons and sticks they name; the others keep
// the block's. With several layers held, the first one in the file wins.
//
// The file, version 1 (".okayremap"). One statement per line, '#' starts a comment:
//   okayremap 1                         first line
//   name <text>                         optional: what the profile is called
//   game <text>                         optional: the game it was made for
//   device any | type xbox|playstation|nintendo|generic | usb <vvvv>:<pppp> | name <text> | id <hex stable id>
//                                       starts a block; the lines below belong to it until the next "device"
//   map <from> <to>                     buttons by Input's names: a b x y back start lb rb up down left right ls rs lt rt guide
//   swap <a> <b>                        the same as two maps
//   off <button>                        the button does nothing
//   swap-sticks
//   invert lx|ly|rx|ry
//   deadzone left|right|lt|rt <inner> [outer]       0..0.95, outer above inner up to 1
//   curve left|right|lt|rt <exponent>               0.2..5 (1 straight, 2 finer near the centre)
//   sensitivity left|right|lt|rt <factor>           0.1..5, applied after the curve, capped at full
//   shape left|right radial|axial
//   key <button> <key name>                         the button presses one of the game's keys (Input::KeyFromName names:
//                                                   space, enter, escape, shift, f5, a, 7 ...) instead of being a button
//   mouse <button> left|right|middle|back|forward   the button presses a mouse button instead
//   stick-keys left|right <up> <left> <down> <right>   the stick presses four keys past half way (e.g. w a s d)
//   stick-mouse left|right <pixels per second>      the stick moves the game's mouse (50..10000 at full push)
//   stick-pad left|right                            in a layer: the stick is a plain stick again
//   layer <name> hold <button>                      the lines below, up to the next layer or device line, form a layer
//                                                   (only map, swap, off, key, mouse and the stick-* lines; at most 8)
//   keyboard-map <from key> <to key>                stage 6, virtual output only (okay/Input/VirtualOutput.hpp): while
//                                                   virtual output is on, the REAL key <from> is swallowed and <to> is
//                                                   sent instead, to every program. Belongs to the whole profile (any
//                                                   place in the file, not to a device block). Pause cannot be a <from>
//                                                   (it is part of the panic hotkey Ctrl+Alt+Pause); at most 64 lines
//   keyboard-block <key>                            stage 6: the real key is swallowed while virtual output is on
//                                                   (decision 14: only keys a profile names, only while on)
//   app exe <file name> [title <pattern>]           stage 8, OkayInput.exe only (docs/engine/input_plan.md section 10):
//   app path <path pattern> [title <pattern>]       the apps this profile is for. When one of them comes to the front,
//   app title <pattern>                             OkayInput switches to this profile (most specific rule wins; see
//   app default                                     okayinputapp/AppProfiles.hpp). "app default": the profile used when no
//                                                   rule matches. Belongs to the whole profile; at most 32 lines. A value
//                                                   with spaces goes in double quotes ("My Game.exe"). In a pattern '*' is
//                                                   any run of characters and '?' one; letters in any case; '/' and '\'
//                                                   are the same in a path. Games and the engine ignore these lines
// Unknown statements are skipped with a warning (a newer file still loads); a known statement with a bad value is an
// error with its line number.
//
// Written for this project from the plan and Input's own stick model (Input::StickSettings); no other project's remapping
// format or code was used.
#include "okay/Input/DeviceModel.hpp"
#include "okay/Input/Input.hpp"
#include "okay/Math/Vec2.hpp"
#include <cstdint>
#include <string>
#include <vector>

namespace okay {

namespace padremap {
constexpr int kVersion = 1;
constexpr std::size_t kMaxEntries = 256;
/// The game's own profile, relative to the project (and to an exported game's data folder); the export ships it.
constexpr const char* kProjectRef = "Assets/input.okayremap";
/// The player's own profile, in the save folder.
constexpr const char* kUserFile = "input.okayremap";
constexpr int kMaxLayers = 8;
/// At most this many keyboard-map / keyboard-block lines in one profile.
constexpr std::size_t kMaxKeyboardRules = 64;
/// The player's profile for every game on this computer, written by the launcher's Controllers page: input.okayremap in the
/// per-user OkaySpace folder (next to appearance.json). A game uses it when its own save folder has no input.okayremap.
std::string SharedUserFile();
} // namespace padremap

/// What a button sends instead of a pad button: one of the game's keys or a mouse button (stage 5, engine side).
enum class PadOutKind : unsigned char { None, Key, Mouse };
struct PadOutput {
    PadOutKind kind = PadOutKind::None;
    char key = 0;      ///< Key: an Input key code (Input::KeyFromName)
    int mouse = 0;     ///< Mouse: 0 left, 1 right, 2 middle, 3 back, 4 forward (Input::FeedMouse bits)
    bool Any() const { return kind != PadOutKind::None; }
    bool operator==(const PadOutput& o) const { return kind == o.kind && key == o.key && mouse == o.mouse; }
    static PadOutput Key(char k) { PadOutput o; o.kind = PadOutKind::Key; o.key = k; return o; }
    static PadOutput Mouse(int b) { PadOutput o; o.kind = PadOutKind::Mouse; o.mouse = b; return o; }
};
/// What a stick does instead of being a stick: four keys, or the mouse.
enum class StickOutKind : unsigned char { Pad, Keys, Mouse };
struct StickOutput {
    StickOutKind kind = StickOutKind::Pad;
    char keys[4] = {0, 0, 0, 0};   ///< up, left, down, right
    float speed = 0.0f;            ///< Mouse: pixels per second at full push
    bool operator==(const StickOutput& o) const {
        return kind == o.kind && keys[0] == o.keys[0] && keys[1] == o.keys[1] && keys[2] == o.keys[2] && keys[3] == o.keys[3] && speed == o.speed;
    }
};
/// "mouse <button> <name>" names: "left" .. "forward"; -1 when unknown.
int MouseButtonFromName(const std::string& name);
const char* MouseButtonName(int b);
/// A key as one word for the file ("space", "pageup", "f5", "a"); KeyFromName reads it back to the same key.
std::string KeyToken(char key);

/// A layer of a block: the buttons and sticks it names replace the block's while its hold button is held.
struct RemapLayer {
    std::string name;
    int hold = -1;                            ///< the Input::PadButton that switches to it
    bool set[Input::PadButtonCount] = {};     ///< this layer says what the button does
    int target[Input::PadButtonCount];        ///< as PadRemapEntry::target, where set
    PadOutput out[Input::PadButtonCount];     ///< as PadRemapEntry::out, where set
    bool stickSet[2] = {false, false};
    StickOutput stick[2];
    RemapLayer() { for (int i = 0; i < Input::PadButtonCount; ++i) target[i] = i; }
};

/// One stick's or trigger's own numbers. A has* flag says the block set it; unset ones keep the player's setting.
struct RemapAxisShape {
    bool hasInner = false, hasOuter = false, hasCurve = false, hasShape = false;
    float inner = 0.0f, outer = 1.0f, curve = 1.0f, sensitivity = 1.0f;
    Input::StickSettings::Shape shape = Input::StickSettings::Shape::Radial;
    bool Changes() const { return hasInner || hasOuter || hasCurve || hasShape || sensitivity != 1.0f; }
};

enum class RemapMatch { Any, Type, Usb, Name, Id };

struct PadRemapEntry {
    RemapMatch match = RemapMatch::Any;
    GlyphStyle style = GlyphStyle::Generic;   ///< Type
    std::uint16_t vendor = 0, product = 0;    ///< Usb
    std::string name;                         ///< Name: a part of the shown or the system name, any case
    std::uint32_t id = 0;                     ///< Id: DeviceIdentity::stableId
    int target[Input::PadButtonCount];        ///< what each physical button acts as; -1 = off
    bool swapSticks = false;
    bool invert[4] = {};                      ///< lx, ly, rx, ry
    RemapAxisShape stick[2], trigger[2];      ///< left, right
    PadOutput out[Input::PadButtonCount];     ///< a key or mouse button the button sends instead (then target is unused)
    StickOutput stickOut[2];                  ///< left, right as the game gets them (after swap-sticks)
    std::vector<RemapLayer> layers;
    int line = 0;                             ///< where the block starts in its file

    PadRemapEntry() { for (int i = 0; i < Input::PadButtonCount; ++i) target[i] = i; }
    /// True when the block sends anything to keys or the mouse, or has layers.
    bool HasOutputs() const;
    /// The same device line (what it matches), ignoring the settings.
    bool SameDevice(const PadRemapEntry& o) const;
    bool Matches(const DeviceIdentity& d) const;
    /// Id 4, Usb 3, Name 2, Type 1, Any 0.
    int Specificity() const;
    /// The "device ..." line that starts this block.
    std::string DeviceLine() const;
};

/// A real keyboard key under virtual output (stage 6): `to` is sent instead of `from`; `to` 0 only swallows `from`.
struct KeyboardRule {
    char from = 0, to = 0;
    bool operator==(const KeyboardRule& o) const { return from == o.from && to == o.to; }
};

/// An "app" line (stage 8): an app this profile is for. Only OkayInput.exe reads them (okayinputapp/AppProfiles.hpp).
struct AppRule {
    enum class Kind : unsigned char { Exe, Path, Title, Default };
    Kind kind = Kind::Exe;
    std::string value;   ///< Exe: a file name (pattern); Path: a full path (pattern); Title: a window title pattern
    std::string title;   ///< Exe and Path: an optional window title pattern the app must also have ("" = any title)
    bool operator==(const AppRule& o) const { return kind == o.kind && value == o.value && title == o.title; }
};
namespace padremap {
constexpr std::size_t kMaxAppRules = 32;
constexpr std::size_t kMaxExeName = 260, kMaxPath = 1024, kMaxTitle = 256;
}
/// The line for a rule, as the file has it ("app exe notepad.exe", "app exe \"My Game.exe\" title \"Main*\"").
std::string AppRuleLine(const AppRule& r);
/// False (and `error`) when the rule's values are not allowed: empty, too long, a control character or a double quote, a
/// character a file name cannot hold (exe: \ / : < > |; path: < > |), a path without a folder, or a pattern of wildcards only.
bool ValidAppRule(const AppRule& r, std::string* error = nullptr);

struct PadRemapProfile {
    std::string name, game;
    std::vector<PadRemapEntry> entries;
    std::vector<KeyboardRule> keyboard;   ///< keyboard-map / keyboard-block lines, in file order (one per real key)
    std::vector<AppRule> apps;            ///< app lines, in file order (stage 8)
    /// The most exact matching block (the first one on a tie), or null.
    const PadRemapEntry* Find(const DeviceIdentity& d) const;
};

/// False (and `error` names the line) when the text is not a profile this build reads. Unknown statements go to `warnings`.
bool ParsePadRemap(const std::string& text, PadRemapProfile& out, std::string* error = nullptr, std::vector<std::string>* warnings = nullptr);
std::string WritePadRemap(const PadRemapProfile& p);

/// One frame of a controller before Input: sticks -1..1 with +y up, triggers 0..1, buttons as Input::PadButton bits
/// (PadLT / PadRT come from the triggers and are ignored here).
struct PadRawFrame { Vec2 left, right; float lt = 0.0f, rt = 0.0f; unsigned mask = 0; };
/// What Input is fed: processed sticks and triggers, buttons with PadLT / PadRT set from the trigger threshold.
struct PadFedFrame { Vec2 left, right; float lt = 0.0f, rt = 0.0f; unsigned mask = 0; };

/// What a frame sends to the game's keyboard and mouse (stage 5, engine side), besides the pad state.
struct PadEmitFrame {
    PadFedFrame fed;              ///< the pad as Input gets it (buttons and sticks that went to keys or the mouse read as idle)
    std::vector<char> keys;       ///< the game's keys held now
    unsigned mouse = 0;           ///< mouse buttons held now (Input::FeedMouse bits)
    Vec2 mouseMove;               ///< pixels to move the mouse this frame (+y down, as the screen)
    int layer = 0;                ///< 0 the block itself, else 1 + the index of the layer in use
};

/// The block's button moves, stick swap and inversions (no shaping yet). A trigger used as a button counts as pressed
/// past half; a button mapped to a trigger pulls it fully; a trigger mapped away reads 0.
PadRawFrame RemapControls(const PadRemapEntry& e, const PadRawFrame& raw);
/// Everything: RemapControls, then each stick and trigger through the player's settings with the block's numbers in
/// their place, then the sensitivity. With a block that changes nothing this gives what Input::FeedGamepadRaw would.
PadFedFrame ProcessRemapped(const PadRemapEntry& e, const Input::PadSettings& player, const PadRawFrame& raw);
/// ProcessRemapped plus the layer in use and what goes to the game's keys and mouse. `dt` (seconds since the last frame)
/// scales stick-to-mouse movement. A button pressed when a trigger reads past half; a stick sends a key past half way.
PadEmitFrame ProcessWithOutputs(const PadRemapEntry& e, const Input::PadSettings& player, const PadRawFrame& raw, float dt);

/// The keys and mouse the controllers send to the game this frame (filled by FeedPadAt, emptied by PadSet::Feed before it
/// feeds the pads). Our own process only: hosts add these to what they feed Input.
class PadOutputs {
public:
    static void BeginFrame();                    ///< forget last frame's keys and buttons (the movement waits to be taken)
    static void Add(const PadEmitFrame& f);
    static const std::vector<char>& Keys();
    static unsigned MouseButtons();
    static Vec2 TakeMouseMove();                 ///< the movement since the last call, then zero
    static void Reset();
};

/// The pad's push on a free (not locked) pointer: kept on top of the system pointer until the real mouse moves, and kept
/// inside the window. Hosts with a locked pointer add the movement to their virtual position instead.
struct PadPointer {
    Vec2 offset, lastSystem;
    bool seen = false;
    /// The position to feed Input. `w`, `h`: the area (0: no limit). With no push at all the system position comes back as it is.
    Vec2 Apply(Vec2 system, Vec2 move, float w, float h);
};

/// The active profiles.
class PadRemaps {
public:
    enum Layer { Game = 0, User = 1 };
    static void Set(Layer layer, const PadRemapProfile& p);
    static void Clear(Layer layer);
    static void Reset();
    static const PadRemapProfile* Get(Layer layer);
    /// Read a file into a layer. False (and `error`) when it cannot be read or parsed; the layer is then left as it was.
    static bool LoadFile(Layer layer, const std::string& path, std::string* error = nullptr, std::vector<std::string>* warnings = nullptr);
    /// Write a layer's profile to a file.
    static bool SaveFile(Layer layer, const std::string& path, std::string* error = nullptr);
    /// The block for the controller in player slot `slot` (DeviceRegistry's identity), or null. The player's layer first.
    static const PadRemapEntry* For(int slot);
    /// The block for a device, or null.
    static const PadRemapEntry* ForDevice(const DeviceIdentity& d);
    static bool Any();
};

} // namespace okay
