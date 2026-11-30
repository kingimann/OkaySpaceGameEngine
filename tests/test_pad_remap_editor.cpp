// The remapping editor's model (okay/Input/PadRemapEditor.hpp, docs/engine/input_plan.md section 13.3), the part of the
// Controllers page that changes things, tested without a window:
//  1. choosing a controller: the default scope (its model), a block made only on the first change, an existing block found;
//  2. buttons: rebind, swap (twice puts them back), turn off, reset, a game key, a mouse button, the text it describes;
//  3. sticks and triggers: swap, invert, dead zone, outer zone, curve, sensitivity, rounded and kept in range; stick to keys
//     and to the mouse;
//  4. layers: add by a press, edit only the layer, remove;
//  5. "press a button": a button held when listening starts does not count until let go (the A that started it), then
//     pick, give-to, swap-with, a typed key;
//  6. the live preview goes through the unsaved block;
//  7. scope: switching to "every controller" moves the block, switching to an existing block edits that one;
//  8. save and open: the file written is what WritePadRemap gives, reads back to the same text, blocks that change nothing
//     are dropped, a missing file is an empty profile, a broken file is reported and not overwritten until a change.
// Expected results worked out by hand from the editor's rules; our own test.
#include "test_framework.hpp"
#include "okay/Input/PadRemapEditor.hpp"
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

using namespace okay;

namespace {

DeviceIdentity Pad(std::uint16_t vendor, std::uint16_t product, const char* name, GlyphStyle style, std::uint32_t id) {
    DeviceIdentity d;
    d.kind = DeviceKind::Gamepad;
    d.vendor = vendor; d.product = product;
    d.name = name; d.hostName = name;
    d.style = style;
    d.stableId = id;
    d.slot = 0;
    return d;
}

LivePad Held(std::initializer_list<int> buttons) {
    LivePad l;
    l.present = true;
    for (int b : buttons) l.buttons |= 1u << b;
    return l;
}

std::string ReadFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

void Buttons() {
    PadRemapEditor ed;
    const DeviceIdentity ds = Pad(0x054C, 0x0CE6, "DualSense Wireless Controller", GlyphStyle::PlayStation, 0x1234);
    ed.Select(ds);
    CHECK(ed.HasDevice() && ed.Scope() == RemapMatch::Usb && !ed.HasBlock());
    CHECK(!ed.Dirty());
    CHECK(ed.Describe(Input::PadA, GlyphStyle::PlayStation) == "Cross");
    // rebind: A acts as B
    ed.Rebind(Input::PadA, Input::PadB);
    CHECK(ed.HasBlock() && ed.Dirty());
    CHECK(ed.Block().match == RemapMatch::Usb && ed.Block().vendor == 0x054C && ed.Block().product == 0x0CE6);
    CHECK(ed.Target(Input::PadA) == Input::PadB && ed.Changed(Input::PadA));
    CHECK(ed.Describe(Input::PadA, GlyphStyle::PlayStation) == "Circle");
    // swap X and Y, twice: back as they were
    ed.Swap(Input::PadX, Input::PadY);
    CHECK(ed.Target(Input::PadX) == Input::PadY && ed.Target(Input::PadY) == Input::PadX);
    ed.Swap(Input::PadX, Input::PadY);
    CHECK(ed.Target(Input::PadX) == Input::PadX && ed.Target(Input::PadY) == Input::PadY);
    CHECK(!ed.Changed(Input::PadX));
    // swap a remapped button with a plain one: what they do changes places
    ed.Swap(Input::PadA, Input::PadStart);
    CHECK(ed.Target(Input::PadStart) == Input::PadB && ed.Target(Input::PadA) == Input::PadStart);
    // turn off, reset
    ed.Disable(Input::PadGuide);
    CHECK(ed.Target(Input::PadGuide) == -1 && ed.Describe(Input::PadGuide, GlyphStyle::Xbox) == "Off");
    ed.ResetButton(Input::PadGuide);
    CHECK(ed.Target(Input::PadGuide) == Input::PadGuide && !ed.Changed(Input::PadGuide));
    // a game key, a mouse button; rebinding afterwards clears the key
    ed.SetKey(Input::PadY, ' ');
    CHECK(ed.Output(Input::PadY) == PadOutput::Key(' ') && ed.Describe(Input::PadY, GlyphStyle::Xbox) == "Key Space");
    ed.SetMouse(Input::PadRT, 0);
    CHECK(ed.Output(Input::PadRT) == PadOutput::Mouse(0) && ed.Describe(Input::PadRT, GlyphStyle::Xbox) == "Mouse left");
    ed.Rebind(Input::PadY, Input::PadX);
    CHECK(!ed.Output(Input::PadY).Any() && ed.Target(Input::PadY) == Input::PadX);
    // bad numbers are ignored
    ed.Rebind(99, 0);
    ed.Rebind(Input::PadA, 99);
    CHECK(ed.Target(Input::PadA) == Input::PadStart);
}

void Sticks() {
    PadRemapEditor ed;
    ed.Select(Pad(0x045E, 0x0B12, "Xbox Wireless Controller", GlyphStyle::Xbox, 7));
    ed.SetSwapSticks(true);
    ed.SetInvert(3, true);
    CHECK(ed.Block().swapSticks && ed.Block().invert[3] && !ed.Block().invert[0]);
    ed.SetDeadZone(0, 0.123f);
    CHECK(ed.Block().stick[0].hasInner && ed.Block().stick[0].inner == 0.12f);   // rounded to 0.01
    ed.SetDeadZone(1, 2.0f);
    CHECK(ed.Block().stick[1].inner == 0.95f);                                     // kept in range
    ed.SetOuterZone(0, 0.9f);
    CHECK(ed.Block().stick[0].hasOuter && ed.Block().stick[0].outer == 0.9f);
    ed.SetDeadZone(0, 0.92f);                                                       // past the outer zone: the outer one moves up
    CHECK(ed.Block().stick[0].outer > ed.Block().stick[0].inner && ed.Block().stick[0].outer <= 1.0f);
    ed.SetCurve(2, 1.52f);
    CHECK(ed.Block().trigger[0].hasCurve && std::fabs(ed.Block().trigger[0].curve - 1.5f) < 1e-6f);
    ed.SetSensitivity(1, 9.0f);
    CHECK(ed.Block().stick[1].sensitivity == 5.0f);
    ed.ResetShape(1);
    CHECK(!ed.Block().stick[1].Changes());
    // the numbers in force: the block's where set, else the player's
    Input::PadSettings player;
    player.left.curve = 2.0f;
    const Input::StickSettings s = ed.StickFor(0, player);
    CHECK(s.deadZone == ed.Block().stick[0].inner && s.curve == 2.0f);
    // stick to keys and to the mouse; back to a stick
    ed.SetStickKeys(0, 'w', 'a', 's', 'd');
    CHECK(ed.StickOut(0).kind == StickOutKind::Keys && ed.StickOut(0).keys[2] == 's');
    ed.SetStickMouse(1, 812.6f);
    CHECK(ed.StickOut(1).kind == StickOutKind::Mouse && ed.StickOut(1).speed == 813.0f);
    ed.SetStickMouse(1, 1.0f);
    CHECK(ed.StickOut(1).speed == 50.0f);
    ed.SetStickPad(0);
    CHECK(ed.StickOut(0).kind == StickOutKind::Pad);
    // everything written reads back to the same text
    PadRemapProfile q;
    std::string err;
    CHECK(ParsePadRemap(ed.Text(), q, &err));
    CHECK(WritePadRemap(q) == ed.Text());
}

void Layers() {
    PadRemapEditor ed;
    ed.Select(Pad(0x045E, 0x0B12, "Xbox Wireless Controller", GlyphStyle::Xbox, 7));
    ed.SetKey(Input::PadA, ' ');
    // add a layer by pressing LB
    ed.StartListen(PadRemapEditor::Listen::LayerHold, -1, nullptr);
    CHECK(ed.FeedPad(Held({Input::PadLB})));
    CHECK(ed.LayerCount() == 1 && ed.Layer() == 1 && ed.Block().layers[0].hold == Input::PadLB);
    CHECK(ed.HoldsLayer(Input::PadLB) == 1 && ed.Describe(Input::PadLB, GlyphStyle::Xbox) == "Hold for layer 1");
    // in the layer, A sends E; B is not named, so it shows the block's rule
    CHECK(ed.Output(Input::PadA) == PadOutput::Key(' ') && !ed.Changed(Input::PadA));
    ed.SetKey(Input::PadA, 'e');
    ed.SetStickMouse(1, 300.0f);
    CHECK(ed.Changed(Input::PadA) && ed.Output(Input::PadA) == PadOutput::Key('e'));
    CHECK(!ed.Changed(Input::PadB));
    // the block itself still sends Space
    ed.SetLayer(0);
    CHECK(ed.Output(Input::PadA) == PadOutput::Key(' ') && ed.StickOut(1).kind == StickOutKind::Pad);
    // the preview follows the layer while LB is held
    const Input::PadSettings def;
    PadEmitFrame f = ed.Preview(Held({Input::PadLB, Input::PadA}), def, 0.0f);
    CHECK(f.layer == 1 && f.keys.size() == 1 && f.keys[0] == 'e');
    f = ed.Preview(Held({Input::PadA}), def, 0.0f);
    CHECK(f.layer == 0 && f.keys.size() == 1 && f.keys[0] == ' ');
    // reset a button in the layer: it follows the block again
    ed.SetLayer(1);
    ed.ResetButton(Input::PadA);
    CHECK(!ed.Changed(Input::PadA) && ed.Output(Input::PadA) == PadOutput::Key(' '));
    // the text keeps the layer
    CHECK(ed.Text().find("layer layer1 hold lb\nstick-mouse right 300\n") != std::string::npos);
    ed.RemoveLayer(1);
    CHECK(ed.LayerCount() == 0 && ed.Layer() == 0);
}

void Listening() {
    PadRemapEditor ed;
    ed.Select(Pad(0x057E, 0x2009, "Pro Controller", GlyphStyle::Nintendo, 9));
    // started with A held (menu navigation): A does not count until it is let go
    const LivePad a = Held({Input::PadA});
    ed.StartListen(PadRemapEditor::Listen::Pick, -1, &a);
    CHECK(!ed.FeedPad(a));
    CHECK(ed.Listening() == PadRemapEditor::Listen::Pick);
    CHECK(!ed.FeedPad(Held({})));
    CHECK(ed.FeedPad(Held({Input::PadA})));   // pressed again: now it counts
    CHECK(ed.Picked() == Input::PadA && ed.Listening() == PadRemapEditor::Listen::None);
    // after a press is taken, holding it does not count again
    CHECK(!ed.FeedPad(Held({Input::PadA})));
    // give-to: "press the button that should act as Y": X now acts as Y
    ed.StartListen(PadRemapEditor::Listen::Assign, Input::PadY, nullptr);
    CHECK(ed.ListenPrompt(GlyphStyle::Nintendo).find("act as X") != std::string::npos);   // PadY is "X" on a Nintendo pad
    CHECK(!ed.FeedPad(Held({Input::PadA})));   // A is still held from before: ignored
    CHECK(ed.FeedPad(Held({Input::PadA, Input::PadX})));
    CHECK(ed.Target(Input::PadX) == Input::PadY);
    // swap-with: the same button again cancels; another one swaps
    ed.StartListen(PadRemapEditor::Listen::SwapWith, Input::PadLB, nullptr);
    CHECK(ed.FeedPad(Held({Input::PadLB})));
    CHECK(ed.Target(Input::PadLB) == Input::PadLB);
    ed.StartListen(PadRemapEditor::Listen::SwapWith, Input::PadLB, nullptr);
    CHECK(ed.FeedPad(Held({Input::PadRB})));
    CHECK(ed.Target(Input::PadLB) == Input::PadRB && ed.Target(Input::PadRB) == Input::PadLB);
    // a trigger pressed past half (the live snapshot sets its bit) can be picked too
    ed.StartListen(PadRemapEditor::Listen::Pick, -1, nullptr);
    CHECK(ed.FeedPad(Held({Input::PadRT})));
    CHECK(ed.Picked() == Input::PadRT);
    // a typed key; a pad press does not answer a key question
    ed.StartListen(PadRemapEditor::Listen::Key, Input::PadB, nullptr);
    CHECK(!ed.FeedPad(Held({Input::PadStart})));
    CHECK(ed.FeedKey(Input::KeyLShift));
    CHECK(ed.Output(Input::PadB) == PadOutput::Key(Input::KeyLShift));
    CHECK(!ed.FeedKey('q'));   // not listening any more
    // cancel
    ed.StartListen(PadRemapEditor::Listen::Pick, -1, nullptr);
    ed.CancelListen();
    CHECK(!ed.FeedPad(Held({Input::PadY})));
}

void Preview() {
    PadRemapEditor ed;
    ed.Select(Pad(0x045E, 0x0B12, "Xbox Wireless Controller", GlyphStyle::Xbox, 7));
    const Input::PadSettings def;
    LivePad l = Held({Input::PadA});
    l.ly = 1.0f;
    // nothing changed: the game gets what the pad sends
    PadEmitFrame f = ed.Preview(l, def, 0.0f);
    CHECK(f.fed.mask == (1u << Input::PadA) && f.fed.left.y > 0.99f);
    // unsaved edits show at once
    ed.Rebind(Input::PadA, Input::PadB);
    ed.SetInvert(1, true);
    f = ed.Preview(l, def, 0.0f);
    CHECK(f.fed.mask == (1u << Input::PadB) && f.fed.left.y < -0.99f);
    const LivePad shown = PadRemapEditor::LiveOf(f.fed);
    CHECK(shown.Down(Input::PadB) && !shown.Down(Input::PadA) && shown.ly < -0.99f);
    // a trigger in the live snapshot reaches the preview as a pull
    LivePad t;
    t.rt = 0.8f;
    t.buttons = 1u << Input::PadRT;
    const PadRawFrame raw = PadRemapEditor::RawOf(t);
    CHECK(raw.rt == 0.8f && raw.mask == 0u);
}

void Scope() {
    PadRemapEditor ed;
    const DeviceIdentity xb = Pad(0x045E, 0x0B12, "Xbox Wireless Controller", GlyphStyle::Xbox, 7);
    ed.Select(xb);
    ed.Rebind(Input::PadA, Input::PadB);
    CHECK(ed.Profile().entries.size() == 1 && ed.Block().match == RemapMatch::Usb);
    // move it to "every controller"
    ed.SetScope(RemapMatch::Any);
    CHECK(ed.Profile().entries.size() == 1 && ed.Block().match == RemapMatch::Any && ed.Target(Input::PadA) == Input::PadB);
    // "this controller only" with no block yet for it: the block moves there too (one block, now matched by id)
    ed.SetScope(RemapMatch::Id);
    CHECK(ed.Block().match == RemapMatch::Id && ed.Block().id == 7);
    // a profile with two blocks: switching scope edits the existing one
    PadRemapProfile p;
    CHECK(ParsePadRemap("okayremap 1\ndevice any\nswap x y\ndevice usb 045e:0b12\noff guide\n", p, nullptr));
    ed.SetProfile(p);
    CHECK(!ed.Dirty());
    CHECK(ed.Scope() == RemapMatch::Usb && ed.Target(Input::PadGuide) == -1);   // the most exact block applies
    ed.SetScope(RemapMatch::Any);
    CHECK(ed.Target(Input::PadX) == Input::PadY && ed.Target(Input::PadGuide) == Input::PadGuide);
    CHECK(ed.Shadowed());   // the usb block wins for this pad
    ed.SetScope(RemapMatch::Usb);
    CHECK(!ed.Shadowed());
    // scope labels
    CHECK(PadRemapEditor::ScopeLabel(RemapMatch::Id, xb) == "This controller only");
    CHECK(PadRemapEditor::ScopeLabel(RemapMatch::Type, xb) == "Every Xbox controller");
    CHECK(PadRemapEditor::ScopeLabel(RemapMatch::Any, xb) == "Every controller");
    // a pad with no USB ids starts at its name
    DeviceIdentity noIds = Pad(0, 0, "Odd Pad", GlyphStyle::Generic, 3);
    CHECK(DefaultRemapScope(noIds) == RemapMatch::Name);
}

void SaveAndOpen() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "okay_padremap_editor_test";
    fs::remove_all(dir);
    fs::create_directories(dir);
    const std::string path = (dir / "input.okayremap").string();
    PadRemapEditor ed;
    CHECK(ed.Open(path));   // missing: an empty profile
    CHECK(ed.Profile().entries.empty() && !ed.Dirty());
    const DeviceIdentity ds = Pad(0x054C, 0x0CE6, "DualSense Wireless Controller", GlyphStyle::PlayStation, 0x1234);
    ed.Select(ds);
    ed.Rebind(Input::PadA, Input::PadB);
    ed.Swap(Input::PadX, Input::PadY);
    ed.Disable(Input::PadGuide);
    ed.SetInvert(1, true);
    ed.SetDeadZone(0, 0.05f);
    ed.SetCurve(0, 1.5f);
    ed.SetSensitivity(1, 1.25f);
    ed.SetKey(Input::PadBack, (char)27);
    ed.SetStickMouse(1, 700.0f);
    CHECK(ed.AddLayer(Input::PadLB) == 1);
    ed.SetMouse(Input::PadRT, 1);
    ed.SetLayer(0);
    // a second block that changes nothing is dropped when saving
    const DeviceIdentity other = Pad(0x045E, 0x0B12, "Xbox Wireless Controller", GlyphStyle::Xbox, 7);
    ed.Select(other);
    ed.Rebind(Input::PadA, Input::PadB);
    ed.ResetButton(Input::PadA);   // its block is now empty
    CHECK(ed.Profile().entries.size() == 2);
    std::string err;
    CHECK(ed.Save(&err));
    CHECK(!ed.Dirty());
    CHECK(ed.Profile().entries.size() == 1);
    const std::string text = ReadFile(path);
    CHECK(text == ed.Text());
    CHECK(text.find("device usb 054c:0ce6\n") != std::string::npos);
    CHECK(text.find("map a b\n") != std::string::npos && text.find("map x y\n") != std::string::npos && text.find("map y x\n") != std::string::npos);
    CHECK(text.find("off guide\n") != std::string::npos && text.find("invert ly\n") != std::string::npos);
    CHECK(text.find("deadzone left 0.05\n") != std::string::npos && text.find("curve left 1.5\n") != std::string::npos);
    CHECK(text.find("sensitivity right 1.25\n") != std::string::npos && text.find("key back escape\n") != std::string::npos);
    CHECK(text.find("stick-mouse right 700\n") != std::string::npos && text.find("layer layer1 hold lb\nmouse rt right\n") != std::string::npos);
    // open it again in a new editor: the same profile, the same block for the DualSense
    PadRemapEditor again;
    again.Select(ds);
    CHECK(again.Open(path));
    CHECK(again.Text() == text && !again.Dirty());
    CHECK(again.HasBlock() && again.Target(Input::PadA) == Input::PadB && again.LayerCount() == 1);
    // the profile loads into the game the same way
    CHECK(PadRemaps::LoadFile(PadRemaps::User, path, &err));
    CHECK(PadRemaps::ForDevice(ds) != nullptr && PadRemaps::ForDevice(other) == nullptr);
    PadRemaps::Reset();
    // a broken file: reported, and left alone until the person changes something
    { std::ofstream(path, std::ios::binary | std::ios::trunc) << "okayremap 1\ndevice any\ncurve left 99\n"; }
    PadRemapEditor broken;
    CHECK(!broken.Open(path, &err) && err.find("line 3") != std::string::npos);
    CHECK(!broken.Dirty() && broken.Profile().entries.empty());
    CHECK(ReadFile(path).find("curve left 99") != std::string::npos);
    // no file name: Save says so
    PadRemapEditor none;
    CHECK(!none.Save(&err));
    fs::remove_all(dir);
}

} // namespace

int main() {
    RUN_SUITE("pad_remap_editor");
    Buttons();
    Sticks();
    Layers();
    Listening();
    Preview();
    Scope();
    SaveAndOpen();
    TEST_MAIN_RESULT();
}
