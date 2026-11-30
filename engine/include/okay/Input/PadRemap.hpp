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
// Remapping to keyboard keys, the mouse or other programs is not here: that is the rest of stage 5 and stage 6 (virtual
// output), which must stay a separate, visible, opt-in stage (section 11).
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
} // namespace padremap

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
    int line = 0;                             ///< where the block starts in its file

    PadRemapEntry() { for (int i = 0; i < Input::PadButtonCount; ++i) target[i] = i; }
    bool Matches(const DeviceIdentity& d) const;
    /// Id 4, Usb 3, Name 2, Type 1, Any 0.
    int Specificity() const;
    /// The "device ..." line that starts this block.
    std::string DeviceLine() const;
};

struct PadRemapProfile {
    std::string name, game;
    std::vector<PadRemapEntry> entries;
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

/// The block's button moves, stick swap and inversions (no shaping yet). A trigger used as a button counts as pressed
/// past half; a button mapped to a trigger pulls it fully; a trigger mapped away reads 0.
PadRawFrame RemapControls(const PadRemapEntry& e, const PadRawFrame& raw);
/// Everything: RemapControls, then each stick and trigger through the player's settings with the block's numbers in
/// their place, then the sensitivity. With a block that changes nothing this gives what Input::FeedGamepadRaw would.
PadFedFrame ProcessRemapped(const PadRemapEntry& e, const Input::PadSettings& player, const PadRawFrame& raw);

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
