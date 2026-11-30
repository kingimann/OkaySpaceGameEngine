// OkayInput: controller remapping profiles (okay/Input/PadRemap.hpp, docs/engine/input_plan.md section 13.2).
//  1. the .okayremap text: read, write, read again; errors with line numbers; unknown statements as warnings;
//  2. which block a controller gets: any < type < name < usb id < stable id, the player's layer over the game's;
//  3. the controls: button to button, swap, off, trigger as a button and a button as a trigger, swapped sticks, inversion;
//  4. shaping: a block that changes nothing gives exactly Input::FeedGamepadRaw's values; a dead zone below the player's,
//     outer zone, curve, sensitivity (capped), axial shape, trigger outer zone;
//  5. through PadSet: a remapped pad reaches Input (and the WASD / Space stand-in keys) remapped; a pad with no block is
//     fed as before.
// Expected values are worked out by hand from Input's stick formula (Ramp then power curve) and the rules in PadRemap.hpp.
#include "test_framework.hpp"
#include "IdentityFakePad.hpp"
#include "okay/Input/DeviceModel.hpp"
#include "okay/Input/PadRemap.hpp"
#include "okay/Input/PlatformGamepad.hpp"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace okay;
namespace pf = okay::platform;

namespace {

const char* kExample =
    "okayremap 1\n"
    "# a comment\n"
    "name Southpaw\n"
    "game Space Racer\n"
    "\n"
    "device any\n"
    "invert ry\n"
    "\n"
    "device type playstation\n"
    "swap a b\n"
    "off guide\n"
    "map lt x\n"
    "deadzone left 0.05 0.9\n"
    "curve left 1.5\n"
    "sensitivity right 1.25\n"
    "shape right axial\n"
    "deadzone rt 0.1 0.8\n"
    "\n"
    "device usb 054c:0ce6\n"
    "swap-sticks\n"
    "\n"
    "device name Pro Controller\n"
    "map a rt\n"
    "\n"
    "device id 0000beef\n"
    "invert lx\n";

void Format() {
    PadRemapProfile p;
    std::string err;
    std::vector<std::string> warn;
    CHECK(ParsePadRemap(kExample, p, &err, &warn));
    CHECK(err.empty() && warn.empty());
    CHECK(p.name == "Southpaw" && p.game == "Space Racer" && p.entries.size() == 5);
    if (p.entries.size() == 5) {
        const PadRemapEntry& ps = p.entries[1];
        CHECK(p.entries[0].match == RemapMatch::Any && p.entries[0].invert[3] && !p.entries[0].invert[0]);
        CHECK(ps.match == RemapMatch::Type && ps.style == GlyphStyle::PlayStation && ps.line == 9);
        CHECK(ps.target[Input::PadA] == Input::PadB && ps.target[Input::PadB] == Input::PadA && ps.target[Input::PadGuide] == -1);
        CHECK(ps.target[Input::PadLT] == Input::PadX && ps.target[Input::PadY] == Input::PadY);
        CHECK(ps.stick[0].hasInner && ps.stick[0].hasOuter && std::fabs(ps.stick[0].inner - 0.05f) < 1e-6f && std::fabs(ps.stick[0].outer - 0.9f) < 1e-6f);
        CHECK(ps.stick[0].hasCurve && std::fabs(ps.stick[0].curve - 1.5f) < 1e-6f);
        CHECK(std::fabs(ps.stick[1].sensitivity - 1.25f) < 1e-6f && ps.stick[1].hasShape && ps.stick[1].shape == Input::StickSettings::Shape::Axial);
        CHECK(ps.trigger[1].hasInner && ps.trigger[1].hasOuter);
        CHECK(p.entries[2].match == RemapMatch::Usb && p.entries[2].vendor == 0x054C && p.entries[2].product == 0x0CE6 && p.entries[2].swapSticks);
        CHECK(p.entries[3].match == RemapMatch::Name && p.entries[3].name == "Pro Controller" && p.entries[3].target[Input::PadA] == Input::PadRT);
        CHECK(p.entries[4].match == RemapMatch::Id && p.entries[4].id == 0xBEEF);
    }
    // write, read again: the same profile, and writing that gives the same text
    const std::string text = WritePadRemap(p);
    PadRemapProfile q;
    CHECK(ParsePadRemap(text, q, &err));
    CHECK(WritePadRemap(q) == text);
    CHECK(text.find("map a b\nmap b a\n") != std::string::npos && text.find("off guide\n") != std::string::npos);
    CHECK(text.find("deadzone left 0.05 0.9\n") != std::string::npos && text.find("device id 0000beef\n") != std::string::npos);
    CHECK(text.find("sensitivity right 1.25\n") != std::string::npos && text.find("shape right axial\n") != std::string::npos);

    // errors name the line; a newer statement is skipped with a warning
    auto fails = [](const std::string& t, const std::string& expect) {
        PadRemapProfile x; std::string e;
        const bool ok = ParsePadRemap(t, x, &e);
        if (!ok && e.find(expect) == std::string::npos) std::cerr << "  error was: " << e << "\n";
        return !ok && e.find(expect) != std::string::npos;
    };
    CHECK(fails("", "empty"));
    CHECK(fails("okayinput 1\n", "not a remapping profile"));
    CHECK(fails("okayremap 3\n", "newer version"));
    CHECK(fails("okayremap 1\nmap a b\n", "line 2: \"map\" before any device"));
    CHECK(fails("okayremap 1\ndevice any\nmap a q\n", "line 3: unknown button"));
    CHECK(fails("okayremap 1\ndevice type sega\n", "unknown type"));
    CHECK(fails("okayremap 1\ndevice usb 54c:ce6\n", "usb id"));
    CHECK(fails("okayremap 1\ndevice id 0\n", "matches nothing"));
    CHECK(fails("okayremap 1\ndevice any\ndeadzone left 0.99\n", "inner"));
    CHECK(fails("okayremap 1\ndevice any\ndeadzone left 0.3 0.2\n", "outer"));
    CHECK(fails("okayremap 1\ndevice any\ncurve lt 9\n", "curve"));
    CHECK(fails("okayremap 1\ndevice any\nsensitivity left 1,5\n", "sensitivity"));
    CHECK(fails("okayremap 1\ndevice any\nshape lt axial\n", "shape"));
    CHECK(fails("okayremap 1\ndevice any\ninvert lz\n", "invert"));
    PadRemapProfile w;
    std::vector<std::string> warns;
    CHECK(ParsePadRemap("okayremap 1\ndevice any\ngyro-aim on\nmap x y\n", w, &err, &warns));
    CHECK(warns.size() == 1 && warns[0].find("line 3") != std::string::npos && w.entries.size() == 1 && w.entries[0].target[Input::PadX] == Input::PadY);
}

DeviceIdentity Pad(std::uint16_t v, std::uint16_t p, const char* host, int stable) {
    GamepadIdentity gi; gi.vendor = v; gi.product = p; gi.name = host;
    DeviceIdentity d = IdentifyGamepad(gi, 1, "", -1, 0);
    d.stableId = (std::uint32_t)stable;
    return d;
}

void Matching() {
    PadRemapProfile p;
    CHECK(ParsePadRemap(kExample, p, nullptr));
    const DeviceIdentity xbox = Pad(0x045E, 0x0B12, "Xbox Wireless Controller", 1);
    const DeviceIdentity ds4 = Pad(0x054C, 0x09CC, "Wireless Controller", 2);
    const DeviceIdentity dualsense = Pad(0x054C, 0x0CE6, "DualSense Wireless Controller", 3);
    const DeviceIdentity pro = Pad(0x057E, 0x2009, "Pro Controller", 4);
    const DeviceIdentity mine = Pad(0x057E, 0x2009, "Pro Controller", 0xBEEF);
    CHECK(ds4.style == GlyphStyle::PlayStation && xbox.style == GlyphStyle::Xbox);
    CHECK(p.Find(xbox) == &p.entries[0]);        // only "any" matches
    CHECK(p.Find(ds4) == &p.entries[1]);         // type beats any
    CHECK(p.Find(dualsense) == &p.entries[2]);   // usb id beats type
    CHECK(p.Find(pro) == &p.entries[3]);         // name beats any (case does not matter)
    CHECK(p.Find(mine) == &p.entries[4]);        // this one device beats its name
    DeviceIdentity kb = KeyboardMouseDevice();
    CHECK(p.Find(kb) == nullptr);                // keyboards are never remapped here
    PadRemapProfile none;
    CHECK(none.Find(xbox) == nullptr);

    // two layers: the player's block wins over the game's, and an empty player layer leaves the game's
    PadRemaps::Reset();
    CHECK(!PadRemaps::Any() && PadRemaps::ForDevice(xbox) == nullptr);
    PadRemaps::Set(PadRemaps::Game, p);
    CHECK(PadRemaps::Any() && PadRemaps::ForDevice(ds4) && PadRemaps::ForDevice(ds4)->style == GlyphStyle::PlayStation);
    PadRemapProfile user;
    CHECK(ParsePadRemap("okayremap 1\ndevice usb 054c:09cc\nmap y x\n", user, nullptr));
    PadRemaps::Set(PadRemaps::User, user);
    CHECK(PadRemaps::ForDevice(ds4) && PadRemaps::ForDevice(ds4)->target[Input::PadY] == Input::PadX);
    CHECK(PadRemaps::ForDevice(xbox) == &PadRemaps::Get(PadRemaps::Game)->entries[0]);   // the player has nothing for it
    PadRemaps::Reset();
}

PadRemapEntry Entry(const std::string& body) {
    PadRemapProfile p;
    std::string err;
    const bool ok = ParsePadRemap("okayremap 1\ndevice any\n" + body, p, &err);
    if (!ok) std::cerr << "  " << err << "\n";
    return ok && !p.entries.empty() ? p.entries[0] : PadRemapEntry();
}

void Controls() {
    PadRawFrame raw;
    raw.mask = (1u << Input::PadA) | (1u << Input::PadX) | (1u << Input::PadGuide);
    raw.lt = 0.8f; raw.rt = 0.3f;
    raw.left = {0.5f, -0.25f}; raw.right = {-1.0f, 0.75f};

    PadRawFrame o = RemapControls(PadRemapEntry(), raw);   // nothing changes
    CHECK(o.mask == raw.mask && o.lt == raw.lt && o.rt == raw.rt && o.left.x == 0.5f && o.right.y == 0.75f);

    o = RemapControls(Entry("swap a b\noff guide\nmap x y\n"), raw);
    CHECK(o.mask == ((1u << Input::PadB) | (1u << Input::PadY)));
    // a trigger used as a button: pressed past half, and its own pull is gone
    o = RemapControls(Entry("map lt lb\nmap rt rb\n"), raw);
    CHECK((o.mask & (1u << Input::PadLB)) && !(o.mask & (1u << Input::PadRB)) && o.lt == 0.0f && o.rt == 0.0f);
    // a button pulling a trigger fully; the trigger that is left alone keeps its pull
    o = RemapControls(Entry("map a rt\n"), raw);
    CHECK(o.rt == 1.0f && o.lt == 0.8f && !(o.mask & (1u << Input::PadA)));
    // two buttons onto one: either holds it
    o = RemapControls(Entry("map x a\n"), raw);
    CHECK(o.mask & (1u << Input::PadA));
    // sticks
    o = RemapControls(Entry("swap-sticks\ninvert lx\ninvert ry\n"), raw);
    CHECK(o.left.x == 1.0f && o.left.y == 0.75f && o.right.x == 0.5f && o.right.y == 0.25f);
}

void Shaping() {
    // A block that changes nothing gives exactly what FeedGamepadRaw gives, for any player settings.
    Input::PadSettings player;
    player.left.deadZone = 0.2f; player.left.curve = 2.0f; player.right.shape = Input::StickSettings::Shape::Axial;
    player.triggers.deadZone = 0.1f; player.triggers.threshold = 0.4f;
    Input::GamepadSettings(5) = player;
    const PadRemapEntry plain;
    for (int i = 0; i < 40; ++i) {
        const float a = -1.0f + i * 0.05f, b = std::fmod(i * 0.37f, 2.0f) - 1.0f;
        PadRawFrame raw; raw.left = {a, b}; raw.right = {b, a * 0.5f}; raw.lt = (i % 11) / 10.0f; raw.rt = (i % 7) / 6.0f;
        raw.mask = (unsigned)(i * 37) & 0x3FFFu;
        const PadFedFrame f = ProcessRemapped(plain, player, raw);
        Input::FeedGamepadRaw(5, raw.left, raw.right, raw.lt, raw.rt, raw.mask, true);
        CHECK(f.left.x == Input::GamepadAxis(5).x && f.left.y == Input::GamepadAxis(5).y);
        CHECK(f.right.x == Input::GamepadRightAxis(5).x && f.right.y == Input::GamepadRightAxis(5).y);
        CHECK(f.lt == Input::GamepadTrigger(0, 5) && f.rt == Input::GamepadTrigger(1, 5));
        for (int bt = 0; bt < Input::PadButtonCount; ++bt) CHECK(((f.mask >> bt) & 1u) == (Input::GetGamepadButton(bt, 5) ? 1u : 0u));
    }
    Input::GamepadSettings(5) = Input::PadSettings();

    const Input::PadSettings def;   // radial 0.18, outer 1, linear; triggers 0 dead, pressed at 0.5
    PadRawFrame raw; raw.left = {0.1f, 0.0f};
    CHECK(ProcessRemapped(plain, def, raw).left.x == 0.0f);                  // inside the default 0.18 dead zone
    const PadRemapEntry low = Entry("deadzone left 0.05\n");
    CHECK_NEAR(ProcessRemapped(low, def, raw).left.x, (0.1 - 0.05) / 0.95, 1e-5);   // the block's own smaller dead zone
    // outer zone: 0.9 already reads full
    raw.left = {0.9f, 0.0f};
    CHECK_NEAR(ProcessRemapped(Entry("deadzone left 0.1 0.9\n"), def, raw).left.x, 1.0, 1e-5);
    // curve 2 on a half-way stick (no dead zone): 0.25
    raw.left = {0.0f, 0.5f};
    CHECK_NEAR(ProcessRemapped(Entry("deadzone left 0\ncurve left 2\n"), def, raw).left.y, 0.25, 1e-5);
    // sensitivity 1.5: 0.5 -> 0.75; capped at full on the circle
    CHECK_NEAR(ProcessRemapped(Entry("deadzone left 0\nsensitivity left 1.5\n"), def, raw).left.y, 0.75, 1e-5);
    raw.left = {0.8f, 0.8f};
    const Vec2 capped = ProcessRemapped(Entry("deadzone left 0\nsensitivity left 2\n"), def, raw).left;
    CHECK_NEAR(std::sqrt(capped.x * capped.x + capped.y * capped.y), 1.0, 1e-5);
    // axial: each axis capped on its own
    const Vec2 ax = ProcessRemapped(Entry("deadzone left 0\nshape left axial\nsensitivity left 2\n"), def, raw).left;
    CHECK_NEAR(ax.x, 1.0, 1e-6); CHECK_NEAR(ax.y, 1.0, 1e-6);
    // trigger outer zone 0.8: a 0.4 pull reads 0.5, which is the default press point
    PadRawFrame tr; tr.rt = 0.4f;
    const PadFedFrame tf = ProcessRemapped(Entry("deadzone rt 0 0.8\n"), def, tr);
    CHECK_NEAR(tf.rt, 0.5, 1e-5);
    CHECK(tf.mask & (1u << Input::PadRT));
    CHECK(!(ProcessRemapped(plain, def, tr).mask & (1u << Input::PadRT)));
    // trigger sensitivity is capped at a full pull
    tr.rt = 0.9f;
    CHECK(ProcessRemapped(Entry("sensitivity rt 3\n"), def, tr).rt == 1.0f);
}

void ThroughPadSet() {
    DeviceRegistry::Reset();
    PadProfiles::Reset();
    PadRemaps::Reset();
    PadSet set;
    auto ds = okaytest::MakeIdentityPad(1, 0x054C, 0x09CC, "Wireless Controller", 1);   // a DualShock 4
    auto xb = okaytest::MakeIdentityPad(2, 0x045E, 0x0B12, "Xbox Wireless Controller", 1);
    okaytest::IdentityPad* d = ds.get();
    okaytest::IdentityPad* x = xb.get();
    CHECK(set.Attach(std::move(ds)) == 0 && set.Attach(std::move(xb)) == 1);
    PadRemapProfile p;
    CHECK(ParsePadRemap("okayremap 1\ndevice type playstation\nswap a b\ninvert ly\n", p, nullptr));
    PadRemaps::Set(PadRemaps::Game, p);
    d->Held(pf::GamepadButton::A) = true;
    d->Stick(pf::GamepadAxis::LeftY) = -32767;   // pushed up (raw +y is down)
    x->Held(pf::GamepadButton::A) = true;
    x->Stick(pf::GamepadAxis::LeftY) = -32767;
    std::vector<char> keys;
    set.Feed(keys);
    CHECK(Input::GetGamepadButton(Input::PadB, 0) && !Input::GetGamepadButton(Input::PadA, 0));   // remapped
    CHECK(Input::GamepadAxis(0).y < -0.99f);                                                      // inverted: reads down
    CHECK(Input::GetGamepadButton(Input::PadA, 1) && Input::GamepadAxis(1).y > 0.99f);            // the Xbox pad has no block
    // the stand-in keys follow the remap: no Space (A became B), and 's' (down) instead of 'w'
    CHECK(std::find(keys.begin(), keys.end(), ' ') == keys.end());
    CHECK(std::find(keys.begin(), keys.end(), 's') != keys.end() && std::find(keys.begin(), keys.end(), 'w') == keys.end());
    // turn the profile off: fed as before
    PadRemaps::Reset();
    keys.clear();
    set.Feed(keys);
    CHECK(Input::GetGamepadButton(Input::PadA, 0) && Input::GamepadAxis(0).y > 0.99f);

    // files: save a layer and load it back
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "okay_padremap_test";
    fs::create_directories(dir);
    const std::string path = (dir / "input.okayremap").string();
    PadRemaps::Set(PadRemaps::User, p);
    std::string err;
    CHECK(PadRemaps::SaveFile(PadRemaps::User, path, &err));
    PadRemaps::Reset();
    CHECK(PadRemaps::LoadFile(PadRemaps::User, path, &err));
    CHECK(PadRemaps::For(0) != nullptr && PadRemaps::For(1) == nullptr);
    { std::ofstream(dir / "bad.okayremap") << "okayremap 1\ndevice any\ncurve left 99\n"; }
    CHECK(!PadRemaps::LoadFile(PadRemaps::User, (dir / "bad.okayremap").string(), &err) && err.find("line 3") != std::string::npos);
    CHECK(PadRemaps::For(0) != nullptr);   // a bad file leaves the layer as it was
    CHECK(!PadRemaps::LoadFile(PadRemaps::Game, (dir / "missing.okayremap").string(), &err));
    fs::remove_all(dir);
    PadRemaps::Reset();
    set.CloseAll();
}

} // namespace

int main() {
    RUN_SUITE("pad_remap");
    Format();
    Matching();
    Controls();
    Shaping();
    ThroughPadSet();
    TEST_MAIN_RESULT();
}
