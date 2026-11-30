#pragma once
// OkayInput: the remapping editor's model (docs/engine/input_plan.md, section 13.3). The Controllers page
// (shared/ControllersPageUI.hpp: launcher Settings > Controllers, editor Project Settings > Input > Controllers) draws it;
// everything it changes is here, so it is tested without a window.
//
// It edits one .okayremap profile (okay/Input/PadRemap.hpp) for one chosen controller: the block that applies to that
// controller, at the scope the person picks (this controller only, every controller of this model, every controller of
// this type, every controller). Buttons: rebind, swap, turn off, send a key or a mouse button; sticks: swap, invert, dead
// zone, outer zone, curve, sensitivity, or send four keys or the mouse; layers: hold a button to switch. "Press a button"
// works with the live pad snapshot (DeviceRegistry::Live): a press that was already held when listening started does not
// count until it is let go, so the button that started it (A with menu navigation) is not taken by mistake.
//
// Saving writes the whole profile with WritePadRemap; Open reads it with ParsePadRemap. Blocks that change nothing are
// dropped when saving. Written for this project from the plan and PadRemap's own types; no other project's editor.
#include "okay/Input/DeviceModel.hpp"
#include "okay/Input/PadRemap.hpp"
#include <string>

namespace okay {

class PadRemapEditor {
public:
    /// What a press (or a typed key) is waited for.
    enum class Listen {
        None,
        Pick,       ///< the next pad button chooses the row to edit
        Assign,     ///< the next pad button will act as ListenButton() (Rebind(pressed, ListenButton()))
        SwapWith,   ///< the next pad button swaps with ListenButton() (the same button again: cancel)
        Key,        ///< the next keyboard key is what ListenButton() sends (FeedKey)
        LayerHold   ///< the next pad button becomes the hold button of a new layer
    };

    PadRemapEditor() : m_savedText(WritePadRemap(PadRemapProfile())) {}

    // ---- The file ------------------------------------------------------------------------------------------------------
    /// Read `path` into the editor (a missing file is an empty profile, not an error). False, with the line, when the file
    /// is not a profile this build reads; the editor then starts empty and Save will not overwrite the file until the
    /// person changes something.
    bool Open(const std::string& path, std::string* error = nullptr);
    /// Write the profile to the file Open was given (the folder must exist). Drops blocks that change nothing first.
    bool Save(std::string* error = nullptr);
    const std::string& Path() const { return m_path; }
    bool Dirty() const;
    const PadRemapProfile& Profile() const { return m_profile; }
    /// Start from a profile in memory (tests, "undo all"): not dirty afterwards.
    void SetProfile(const PadRemapProfile& p);
    std::string Text() const { return WritePadRemap(m_profile); }
    /// The last result shown to the person ("Saved.", "line 3: ...").
    const std::string& Status() const { return m_status; }

    // ---- The controller --------------------------------------------------------------------------------------------------
    /// Edit for this controller: the block that applies to it now, else none yet (made on the first change) at the default
    /// scope (this model when its USB ids are known, else its name, else its type).
    void Select(const DeviceIdentity& d);
    bool HasDevice() const { return m_hasDevice; }
    const DeviceIdentity& Device() const { return m_device; }
    RemapMatch Scope() const { return m_scope; }
    /// Edit the block for that scope: an existing one, else the current block moves there, else the next change makes one.
    void SetScope(RemapMatch m);
    static std::string ScopeLabel(RemapMatch m, const DeviceIdentity& d);
    bool HasBlock() const { return m_block >= 0; }
    /// The block being edited (a blank one when there is none yet).
    const PadRemapEntry& Block() const;
    /// True when another, more exact block wins for this controller (the edits would not show on it).
    bool Shadowed() const;
    /// Forget the block (the controller works as without this profile).
    void RemoveBlock();

    // ---- Layers: 0 is the block itself, 1.. its layers ---------------------------------------------------------------------
    int LayerCount() const;
    int Layer() const { return m_layer; }
    void SetLayer(int l);
    /// A new layer switched on by holding `hold`; returns its number (1..), or 0 when there are already 8 or `hold` is bad.
    int AddLayer(int hold);
    void RemoveLayer(int l);
    void SetLayerHold(int l, int hold);

    // ---- Buttons (in the layer being edited) -------------------------------------------------------------------------------
    void Rebind(int b, int target);          ///< `b` acts as `target` (-1: off)
    void Swap(int a, int b);
    void Disable(int b) { Rebind(b, -1); }
    void ResetButton(int b);                 ///< back to itself (in a layer: back to what the block says)
    void SetKey(int b, char key);            ///< sends one of the game's keys
    void SetMouse(int b, int mouseButton);   ///< sends a mouse button (0 left .. 4 forward)
    int Target(int b) const;                 ///< what it acts as in this layer (-1 off); meaningless when Output(b) is set
    PadOutput Output(int b) const;
    bool Changed(int b) const;               ///< changed by the block (or, in a layer, by the layer)
    /// The layer whose hold button `b` is (1..), or 0.
    int HoldsLayer(int b) const;
    /// "B", "Circle", "Off", "Key Space", "Mouse left", "Holds layer 1 (Aim)" ...
    std::string Describe(int b, GlyphStyle style) const;

    // ---- Sticks and triggers: axis 0 left stick, 1 right stick, 2 left trigger, 3 right trigger -----------------------------
    void SetSwapSticks(bool on);
    void SetInvert(int i, bool on);          ///< 0 lx, 1 ly, 2 rx, 3 ry
    void SetDeadZone(int axis, float inner);
    void SetOuterZone(int axis, float outer);
    void SetCurve(int axis, float exponent);
    void SetSensitivity(int axis, float factor);
    void ResetShape(int axis);
    /// The numbers in force for an axis: the block's where it sets them, else the player's.
    Input::StickSettings StickFor(int stick, const Input::PadSettings& player) const;
    float SensitivityOf(int axis) const;
    /// Stick outputs (in the layer being edited).
    void SetStickKeys(int stick, char up, char left, char down, char right);
    void SetStickMouse(int stick, float pixelsPerSecond);
    void SetStickPad(int stick);
    StickOutput StickOut(int stick) const;

    // ---- Listening for a press ---------------------------------------------------------------------------------------------
    /// `now`: the pad as it is (its held buttons are ignored until let go); null keeps ignoring what FeedPad last saw held.
    void StartListen(Listen what, int button = -1, const LivePad* now = nullptr);
    void CancelListen() { m_listen = Listen::None; }
    Listen Listening() const { return m_listen; }
    int ListenButton() const { return m_listenButton; }
    int Picked() const { return m_picked; }
    void Pick(int b) { m_picked = b >= 0 && b < Input::PadButtonCount ? b : -1; }
    /// Give the editor this frame's pad. True when a press was taken.
    bool FeedPad(const LivePad& live);
    /// Give the editor a typed key (Input key code). True when it was taken.
    bool FeedKey(char key);
    /// What the page says while listening ("Press the button that should act as Cross").
    std::string ListenPrompt(GlyphStyle style) const;

    // ---- Live preview ------------------------------------------------------------------------------------------------------
    /// The chosen pad through the block as it is now (unsaved edits included): what the game would get.
    PadEmitFrame Preview(const LivePad& live, const Input::PadSettings& player, float dt) const;
    static PadRawFrame RawOf(const LivePad& l);
    /// A preview's pad part as a LivePad, for the test view's drawing.
    static LivePad LiveOf(const PadFedFrame& f);

private:
    PadRemapEntry* Edit();                   ///< the block, made at the current scope if there is none
    RemapLayer* EditLayer();                 ///< the layer being edited, or null for the block
    const RemapLayer* CurLayer() const;
    PadRemapEntry MakeEntry(RemapMatch m) const;
    int FindBlock(RemapMatch m) const;
    void SetButton(int b, int target, const PadOutput& o);

    PadRemapProfile m_profile;
    std::string m_path, m_savedText, m_status;
    bool m_hasDevice = false;
    DeviceIdentity m_device;
    RemapMatch m_scope = RemapMatch::Usb;
    int m_block = -1, m_layer = 0, m_picked = -1;
    Listen m_listen = Listen::None;
    int m_listenButton = -1;
    std::uint32_t m_ignore = 0;              ///< buttons held when listening started (or since a press was taken)
};

/// The default scope for a controller: its model when its USB ids are known, else its name, else its type.
RemapMatch DefaultRemapScope(const DeviceIdentity& d);

} // namespace okay
