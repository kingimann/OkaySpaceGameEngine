// OkayInput stage 5, engine side (okay/Input/PadRemap.hpp, docs/engine/input_plan.md section 13.3): a controller sends the
// GAME'S OWN keyboard keys and mouse through Input, so a keyboard-only game plays with a pad. Inside our own process only.
//  1. the file: key / mouse / stick-keys / stick-mouse / stick-pad / layer lines read, write and read again to the same
//     text; bad lines are errors with their line number; a layer line refuses block-only statements;
//  2. ProcessWithOutputs: a button sends a key or a mouse button instead of itself; a trigger past half; a stick past half
//     way sends its keys; a stick moves the mouse by speed * dt (up is -y on screen), after the dead zone; a layer's hold
//     button switches to it and does nothing else; buttons the layer does not name keep the block's rule; the first held
//     layer wins;
//  3. through PadSet, Input and InputActions: an action bound to "key:space" fires from pad A, "mouse:left" from RT,
//     "keys:w,s,a,d" from the left stick; PadOutputs gives the mouse move to the host; releasing the pad releases the key
//     (no stuck keys when a layer switches mid-press); a pad with no block sends nothing;
//  4. PadPointer: the pad's push stays on top of the system pointer, inside the area, until the real mouse moves.
// Expected values worked out by hand from the rules in PadRemap.hpp; our own test.
#include "test_framework.hpp"
#include "IdentityFakePad.hpp"
#include "okay/Input/DeviceModel.hpp"
#include "okay/Input/InputActions.hpp"
#include "okay/Input/PadRemap.hpp"
#include "okay/Input/PlatformGamepad.hpp"
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace okay;
namespace pf = okay::platform;

namespace {

bool Has(const std::vector<char>& v, char k) { return std::find(v.begin(), v.end(), k) != v.end(); }

PadRemapEntry Entry(const std::string& body) {
    PadRemapProfile p;
    std::string err;
    const bool ok = ParsePadRemap("okayremap 1\ndevice any\n" + body, p, &err);
    CHECK(ok);
    if (!ok) std::printf("  parse error: %s\n", err.c_str());
    return ok && !p.entries.empty() ? p.entries[0] : PadRemapEntry();
}

const char* kFile =
    "okayremap 1\n"
    "name Keyboard game on a pad\n"
    "device any\n"
    "key a space\n"
    "key b escape\n"
    "key x Page Up\n"
    "mouse rt left\n"
    "mouse lt right\n"
    "stick-keys left w a s d\n"
    "stick-mouse right 900\n"
    "layer aim hold lb\n"
    "key a e\n"
    "map b y\n"
    "off x\n"
    "stick-mouse right 300\n"
    "layer menu hold rb\n"
    "stick-pad left\n"
    "key up up\n";

void Format() {
    PadRemapProfile p;
    std::string err;
    std::vector<std::string> warn;
    CHECK(ParsePadRemap(kFile, p, &err, &warn));
    CHECK(err.empty() && warn.empty());
    CHECK(p.entries.size() == 1);
    const PadRemapEntry& e = p.entries[0];
    CHECK(e.out[Input::PadA] == PadOutput::Key(' '));
    CHECK(e.out[Input::PadB] == PadOutput::Key((char)27));
    CHECK(e.out[Input::PadX] == PadOutput::Key(Input::KeyPageUp));   // a key name with a space in it
    CHECK(e.out[Input::PadRT] == PadOutput::Mouse(0) && e.out[Input::PadLT] == PadOutput::Mouse(1));
    CHECK(e.stickOut[0].kind == StickOutKind::Keys && e.stickOut[0].keys[0] == 'w' && e.stickOut[0].keys[3] == 'd');
    CHECK(e.stickOut[1].kind == StickOutKind::Mouse && e.stickOut[1].speed == 900.0f);
    CHECK(e.HasOutputs());
    CHECK(e.layers.size() == 2);
    const RemapLayer& aim = e.layers[0];
    CHECK(aim.name == "aim" && aim.hold == Input::PadLB);
    CHECK(aim.set[Input::PadA] && aim.out[Input::PadA] == PadOutput::Key('e'));
    CHECK(aim.set[Input::PadB] && aim.target[Input::PadB] == Input::PadY && !aim.out[Input::PadB].Any());
    CHECK(aim.set[Input::PadX] && aim.target[Input::PadX] == -1);
    CHECK(!aim.set[Input::PadY]);
    CHECK(aim.stickSet[1] && aim.stick[1].speed == 300.0f && !aim.stickSet[0]);
    const RemapLayer& menu = e.layers[1];
    CHECK(menu.hold == Input::PadRB && menu.stickSet[0] && menu.stick[0].kind == StickOutKind::Pad);
    CHECK(menu.out[Input::PadUp] == PadOutput::Key(Input::KeyUp));
    // write, read, write: the same text
    const std::string w1 = WritePadRemap(p);
    PadRemapProfile q;
    CHECK(ParsePadRemap(w1, q, &err));
    CHECK(WritePadRemap(q) == w1);
    CHECK(w1.find("key x pageup\n") != std::string::npos);
    CHECK(w1.find("layer aim hold lb\n") != std::string::npos);
    CHECK(w1.find("stick-pad left\n") != std::string::npos);
    // every key name the editor can offer comes back as the same key
    for (int c = 1; c < 256; ++c) {
        const char k = (char)c;
        const std::string tok = KeyToken(k);
        if (tok.empty() || !Input::IsKnownKeyName(Input::KeyName(k))) continue;
        const char lower = k >= 'A' && k <= 'Z' ? (char)(k - 'A' + 'a') : k;
        if (Input::KeyFromName(Input::KeyName(k)) != lower) continue;   // an alias ('\n' reads as Enter, '\r')
        if (Input::KeyFromName(tok) != (k >= 'A' && k <= 'Z' ? (char)(k - 'A' + 'a') : k)) { CHECK(false); std::printf("  key %d -> %s\n", c, tok.c_str()); }
    }
    // errors with their line
    auto bad = [](const std::string& body, int line) {
        PadRemapProfile x;
        std::string e;
        const bool ok = ParsePadRemap("okayremap 1\ndevice any\n" + body, x, &e);
        CHECK(!ok && e.find("line " + std::to_string(line)) != std::string::npos);
    };
    bad("key a nosuchkey\n", 3);
    bad("mouse a sideways\n", 3);
    bad("stick-keys left w a s\n", 3);
    bad("stick-mouse right 10\n", 3);
    bad("layer x hold nothing\n", 3);
    bad("layer x lb\n", 3);
    bad("layer x hold lb\ninvert ly\n", 4);   // block-only statement inside a layer
    std::string many;
    for (int i = 0; i < 9; ++i) many += "layer l" + std::to_string(i) + " hold a\n";
    bad(many, 11);
}

void Outputs() {
    const Input::PadSettings def;
    const PadRemapEntry e = Entry(
        "key a space\nmouse rt left\nstick-keys left w a s d\nstick-mouse right 1000\n"
        "layer aim hold lb\nkey a e\nmap b y\nstick-mouse right 250\n"
        "layer second hold lb\nkey a q\n");
    // A sends Space and is no pad button; RT past half presses the left mouse button and is no trigger.
    PadRawFrame raw;
    raw.mask = 1u << Input::PadA;
    raw.rt = 0.8f;
    PadEmitFrame f = ProcessWithOutputs(e, def, raw, 0.0f);
    CHECK(f.layer == 0);
    CHECK(f.keys.size() == 1 && f.keys[0] == ' ');
    CHECK(!(f.fed.mask & (1u << Input::PadA)));
    CHECK(f.mouse == 1u && f.fed.rt == 0.0f && !(f.fed.mask & (1u << Input::PadRT)));
    raw.rt = 0.4f;   // not past half: no click
    CHECK(ProcessWithOutputs(e, def, raw, 0.0f).mouse == 0u);
    // B keeps being B
    raw = PadRawFrame();
    raw.mask = 1u << Input::PadB;
    CHECK(ProcessWithOutputs(e, def, raw, 0.0f).fed.mask == (1u << Input::PadB));
    // left stick: up-left past half sends W and A; a small push sends nothing; the stick itself reads centred
    raw = PadRawFrame();
    raw.left = Vec2{-0.9f, 0.9f};
    f = ProcessWithOutputs(e, def, raw, 0.0f);
    CHECK(f.keys.size() == 2 && Has(f.keys, 'w') && Has(f.keys, 'a'));
    CHECK(f.fed.left.x == 0.0f && f.fed.left.y == 0.0f);
    raw.left = Vec2{0.3f, 0.0f};
    CHECK(ProcessWithOutputs(e, def, raw, 0.0f).keys.empty());
    // right stick fully right for 0.1 s at 1000 px/s: 100 px right; fully up: 100 px up (-y)
    raw = PadRawFrame();
    raw.right = Vec2{1.0f, 0.0f};
    f = ProcessWithOutputs(e, def, raw, 0.1f);
    CHECK_NEAR(f.mouseMove.x, 100.0, 1e-3);
    CHECK_NEAR(f.mouseMove.y, 0.0, 1e-6);
    CHECK(f.fed.right.x == 0.0f);
    raw.right = Vec2{0.0f, 1.0f};
    CHECK_NEAR(ProcessWithOutputs(e, def, raw, 0.1f).mouseMove.y, -100.0, 1e-3);
    // inside the dead zone the pointer does not drift
    raw.right = Vec2{0.1f, 0.0f};
    CHECK(ProcessWithOutputs(e, def, raw, 0.1f).mouseMove.x == 0.0f);
    // a long stall is capped at a quarter of a second
    raw.right = Vec2{1.0f, 0.0f};
    CHECK_NEAR(ProcessWithOutputs(e, def, raw, 3.0f).mouseMove.x, 250.0, 1e-3);
    // dt 0: no movement (ProcessRemapped and a first frame)
    CHECK(ProcessWithOutputs(e, def, raw, 0.0f).mouseMove.x == 0.0f);
    // the layer: LB held switches A to E, B to Y, the right stick to 250 px/s; LB itself is no button; the first of two
    // layers on the same button wins
    raw = PadRawFrame();
    raw.mask = (1u << Input::PadLB) | (1u << Input::PadA) | (1u << Input::PadB);
    raw.right = Vec2{1.0f, 0.0f};
    f = ProcessWithOutputs(e, def, raw, 0.1f);
    CHECK(f.layer == 1);
    CHECK(f.keys.size() == 1 && f.keys[0] == 'e');
    CHECK(f.fed.mask == (1u << Input::PadY));
    CHECK_NEAR(f.mouseMove.x, 25.0, 1e-3);
    // RT is not named by the layer: it still clicks
    raw.rt = 1.0f;
    CHECK(ProcessWithOutputs(e, def, raw, 0.0f).mouse == 1u);
    // letting go of LB mid-press: A sends Space again at once (keys are a state, so E is released, nothing sticks)
    raw.mask &= ~(1u << Input::PadLB);
    f = ProcessWithOutputs(e, def, raw, 0.0f);
    CHECK(f.layer == 0 && f.keys.size() == 1 && f.keys[0] == ' ');
    // a block without outputs gives exactly ProcessRemapped's pad
    const PadRemapEntry plain = Entry("swap a b\ninvert ly\n");
    raw = PadRawFrame();
    raw.mask = 1u << Input::PadA;
    raw.left = Vec2{0.2f, 0.7f};
    const PadEmitFrame pf2 = ProcessWithOutputs(plain, def, raw, 0.016f);
    const PadFedFrame pr = ProcessRemapped(plain, def, raw);
    CHECK(pf2.keys.empty() && pf2.mouse == 0u && pf2.layer == 0);
    CHECK(pf2.fed.mask == pr.mask && pf2.fed.left.x == pr.left.x && pf2.fed.left.y == pr.left.y);
}

void ThroughInput() {
    DeviceRegistry::Reset();
    PadProfiles::Reset();
    PadRemaps::Reset();
    PadOutputs::Reset();
    InputActions::Define("Jump", {"key:space"});
    InputActions::Define("Fire", {"mouse:left"});
    InputActions::Define("Move", {"keys:w,s,a,d"}, true);
    InputActions::Define("Use", {"key:e"});
    PadSet set;
    auto xb = okaytest::MakeIdentityPad(1, 0x045E, 0x0B12, "Xbox Wireless Controller", 1);
    auto other = okaytest::MakeIdentityPad(2, 0x054C, 0x0CE6, "DualSense Wireless Controller", 1);
    okaytest::IdentityPad* x = xb.get();
    okaytest::IdentityPad* d = other.get();
    CHECK(set.Attach(std::move(xb)) == 0 && set.Attach(std::move(other)) == 1);
    PadRemapProfile p;
    CHECK(ParsePadRemap("okayremap 1\ndevice type xbox\nkey a space\nmouse rt left\nstick-keys left w a s d\nstick-mouse right 600\n"
                        "layer use hold lb\nkey a e\n", p, nullptr));
    PadRemaps::Set(PadRemaps::User, p);
    // One frame as the player runs it: keys from the keyboard (none here) plus the pads, then the mouse, then the actions.
    Vec2 mouse{400.0f, 300.0f};
    auto frame = [&](float dt) {
        std::vector<char> keys;
        set.Feed(keys, dt);
        Input::FeedKeys(keys);
        const Vec2 mv = PadOutputs::TakeMouseMove();
        mouse.x += mv.x; mouse.y += mv.y;   // a locked pointer, as the player's virtual mouse
        Input::FeedMouse(mouse, PadOutputs::MouseButtons());
        InputActions::Tick(dt);
        return keys;
    };
    frame(0.016f);
    frame(0.016f);
    // A: Jump fires; the game sees no pad A
    x->Held(pf::GamepadButton::A) = true;
    std::vector<char> keys = frame(0.016f);
    CHECK(Has(keys, ' ') && Input::GetKey(' ') && Input::GetKeyDown(' '));
    CHECK(InputActions::Down("Jump") && InputActions::Get("Jump"));
    CHECK(!Input::GetGamepadButton(Input::PadA, 0));
    frame(0.016f);
    CHECK(InputActions::Get("Jump") && !InputActions::Down("Jump"));
    x->Held(pf::GamepadButton::A) = false;
    frame(0.016f);
    CHECK(!Input::GetKey(' ') && !InputActions::Get("Jump") && InputActions::Up("Jump"));   // released: nothing stuck
    // RT: Fire through the left mouse button
    x->Stick(pf::GamepadAxis::TriggerRight) = 32767;
    frame(0.016f);
    CHECK(Input::GetMouseButton(0) && InputActions::Get("Fire"));
    x->Stick(pf::GamepadAxis::TriggerRight) = 0;
    frame(0.016f);
    CHECK(!Input::GetMouseButton(0) && !InputActions::Get("Fire"));
    // left stick forward: Move points forward through W
    x->Stick(pf::GamepadAxis::LeftY) = -32767;   // up (+y is down in the platform layer)
    frame(0.016f);
    CHECK(Input::GetKey('w') && InputActions::Vector("Move").y > 0.9f);
    CHECK(Input::GamepadAxis(0).y == 0.0f);   // the game's stick reads centred
    x->Stick(pf::GamepadAxis::LeftY) = 0;
    // right stick right for 0.5 s at 600 px/s: the game's mouse moves 300 px (as frames of 0.1 s)
    x->Stick(pf::GamepadAxis::RightX) = 32767;
    const float x0 = Input::MousePosition().x;
    for (int i = 0; i < 5; ++i) frame(0.1f);
    CHECK_NEAR(Input::MousePosition().x - x0, 300.0, 0.5);
    CHECK(Input::MouseDelta().x > 59.0f && Input::MouseDelta().x < 61.0f);
    x->Stick(pf::GamepadAxis::RightX) = 0;
    frame(0.1f);
    // the layer: hold LB, then A uses (E) instead of jumping; let go of LB while A is held: E is released, Space pressed
    x->Held(pf::GamepadButton::LeftShoulder) = true;
    frame(0.016f);
    CHECK(!Input::GetGamepadButton(Input::PadLB, 0));   // the hold button is no button for the game
    x->Held(pf::GamepadButton::A) = true;
    frame(0.016f);
    CHECK(InputActions::Down("Use") && !InputActions::Get("Jump"));
    x->Held(pf::GamepadButton::LeftShoulder) = false;
    frame(0.016f);
    CHECK(!Input::GetKey('e') && InputActions::Up("Use") && InputActions::Down("Jump"));
    x->Held(pf::GamepadButton::A) = false;
    frame(0.016f);
    // the DualSense has no block: its A is a pad button and sends no key
    d->Held(pf::GamepadButton::A) = true;
    keys = frame(0.016f);
    CHECK(Input::GetGamepadButton(Input::PadA, 1) && !Has(keys, ' ') && !InputActions::Get("Jump"));
    d->Held(pf::GamepadButton::A) = false;
    // with the profile gone, the Xbox pad is a plain pad again
    PadRemaps::Reset();
    x->Held(pf::GamepadButton::A) = true;
    keys = frame(0.016f);
    CHECK(Input::GetGamepadButton(Input::PadA, 0) && PadOutputs::MouseButtons() == 0u);
    CHECK(Has(keys, ' '));   // the old player-0 stand-in (A also types Space) is still there, as before
    x->Held(pf::GamepadButton::A) = false;
    frame(0.016f);
    set.CloseAll();
    PadOutputs::Reset();
}

void Pointer() {
    PadPointer pp;
    // no push: the system position as it is, even outside the area
    Vec2 v = pp.Apply(Vec2{-1.0f, -1.0f}, Vec2{0.0f, 0.0f}, 800.0f, 600.0f);
    CHECK(v.x == -1.0f && v.y == -1.0f);
    // pushed 50 right, 20 up: stays while the system pointer does not move
    v = pp.Apply(Vec2{100.0f, 100.0f}, Vec2{50.0f, -20.0f}, 800.0f, 600.0f);
    CHECK(v.x == 150.0f && v.y == 80.0f);
    v = pp.Apply(Vec2{100.0f, 100.0f}, Vec2{0.0f, 0.0f}, 800.0f, 600.0f);
    CHECK(v.x == 150.0f && v.y == 80.0f);
    // kept inside the area, and no push builds up past the edge
    v = pp.Apply(Vec2{100.0f, 100.0f}, Vec2{5000.0f, 0.0f}, 800.0f, 600.0f);
    CHECK(v.x == 799.0f);
    v = pp.Apply(Vec2{100.0f, 100.0f}, Vec2{-10.0f, 0.0f}, 800.0f, 600.0f);
    CHECK(v.x == 789.0f);
    // the real mouse moves: it wins
    v = pp.Apply(Vec2{200.0f, 220.0f}, Vec2{0.0f, 0.0f}, 800.0f, 600.0f);
    CHECK(v.x == 200.0f && v.y == 220.0f);
}

} // namespace

int main() {
    RUN_SUITE("pad_to_keys");
    Format();
    Outputs();
    ThroughInput();
    Pointer();
    TEST_MAIN_RESULT();
}
