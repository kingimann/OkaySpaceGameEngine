// OkayInput's action layer (okayinput/src/ActionSet.cpp and the InputBinding part of okayinput/src/InputActions.cpp,
// with Input's key and button names from Input.hpp and Input.cpp) against the OkayScript port
// (okayscript/engine/okayinput/actions.okay and keys.okay through actions_c.okay, compiled with
// `okayscript build --emit obj` and linked here).
//   - names: every key's name, key and button names from a list and damaged, every button label of every family;
//   - bindings: binding texts from a list, in other cases and spacing, with "@n" suffixes, and damaged (any byte):
//     the same kind, code, controller and key bytes, the same saved text and label in every family; the saved "a;b"
//     list; each binding's value and direction on random device states;
//   - processors and interactions: step texts from a list and damaged, with random numbers: accepted or refused alike,
//     the same fields and text; each processor applied to runs of random values (NaN and infinities too) with random
//     frame times and controller slots (Smooth keeps a memory per slot): the same bits; the response curve and limits;
//   - sets: random action sets (maps with priorities, consuming and blocking; control schemes; actions of every type
//     in maps, with composites, chords, groups, processors, interactions, responses, per-controller reads and
//     hold-to-toggle) built on both sides, run over random frames of device state fed to Input and Gestures (keys,
//     typing focus, mouse buttons and movement, wheels, controllers' buttons, sticks and triggers, gestures) with
//     random frame times, and between frames random calls: pushing and popping contexts, on-screen contributions,
//     scheme changes, rebinding, conflict lists, override text exported and imported (also damaged), resets, removing
//     and renaming actions, maps and schemes, and the press-timing questions. Every action's state and every phase
//     event after each frame, every answer and the set's structure after each call: the same bits and the same text.
// Smooth's exp and Curve's pow: okay.math's float exp and pow are correctly rounded; glibc's expf and powf are sometimes
// one unit in the last place off. So the C++ side here computes them in double and rounds once (as
// okayinput_pad_remap_compare and okayinput_gestures_compare do): the check stays exact, and the engine's C++ with the
// C library's expf and powf can differ from the port in that last bit. Our own code.
#include "c_abi.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include "okay/Math/Vec2.hpp"
#include "okay/Math/Mathf.hpp"
#include "okay/Input/Input.hpp"
#include "okay/Input/Haptics.hpp"
#include "okay/Input/InputHost.hpp"
#include "okay/Input/ActionSet.hpp"
#include "okay/Input/InputActions.hpp"
#include "okay/Input/InputRuntime.hpp"
#include "okay/Input/InputRecorder.hpp"
#include "okay/Input/InputDebug.hpp"
#include "okay/Input/InputAsset.hpp"
#include "okay/Input/GestureRecognizer.hpp"
#include "okay/Input/Gestures.hpp"
namespace std {
inline float OkayTestPow(float x, float y) { return float(std::pow(double(x), double(y))); }
inline float OkayTestExp(float x) { return float(std::exp(double(x))); }
}  // namespace std
#include <chrono>
#include <cstdlib>
#define pow OkayTestPow
#define exp OkayTestExp
#include "../../../okayinput/src/Input.cpp"
#include "../../../okayinput/src/ActionSet.cpp"
#undef pow
#undef exp
#include "okay/Input/TouchMath.hpp"
#include "../../../okayinput/src/GestureRecognizer.cpp"
#include "../../../okayinput/src/Gestures.cpp"
#include "../../../okayinput/src/InputActions.cpp"
#include "../../../okayinput/src/DeviceModel.cpp"
#include "../../../okayinput/src/InputHost.cpp"
#define Lower GamepadInfoLower   // GamepadInfo.cpp's own helper has InputActions.cpp's name
#include "../../../okayinput/src/GamepadInfo.cpp"
#undef Lower
#include "../../../okayinput/src/Haptics.cpp"

#include "compare_util.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <set>
#include <string>
#include <vector>

// InputActions.cpp's and Gestures.cpp's links to the rest of OkayInput (the runtime's tables, the recorder, the debug
// overlay, the asset reader): never called by this test.
namespace okay {
static ActionSet g_unusedSet;
ActionSet& InputRuntime::Actions() { return g_unusedSet; }
ActionSet* InputRuntime::ActionsIfBuilt() { return nullptr; }
void InputRuntime::RebuildActions() {}
unsigned InputRuntime::ActionsSerial() { return 0; }
void InputRuntime::ForEachSet(void (*)(ActionSet&, const void*), const void*) {}
void InputRuntime::SyncPlayer0() {}
void InputRuntime::Update(float) {}
void InputRecorder::BeginFrame(float) {}
void InputRecorder::EndFrame(float) {}
void InputDebug::Record() {}
std::vector<std::string> BindingParts(const InputBinding&) { return {}; }
}  // namespace okay

using namespace okay;

namespace {
struct V2C { float x, y; };
struct Value3C { float x, y, z; };
struct PadC { uint32_t buttons; float lt, rt; V2C left, right; };
struct DevicesC {
    bool keys[256];
    uint32_t mouse;
    float wheel, wheelX;
    V2C mouseDelta;
    float mouseDeltaScale;
    uint32_t gestures;
    PadC pads[8];
    int32_t lastDevice, lastPad;
};
struct PadStateC { float value, previous; V2C vector; };
struct StateC {
    double pressedAt, prevPressedAt, heldSince;
    Value3C value, prevValue;
    int32_t activeBinding, phase;
    float progress;
    PadStateC pads[8];
    bool pressed, down, released, live, started, performed, canceled, pressConsumed, latchActive, latchHeld;
};
struct EventC { int64_t action; int32_t phase, interaction; Value3C value; float held; bool down; };
struct InterC { int32_t kind; float a, b, c; };
static_assert(sizeof(InputBinding) == 16 && sizeof(Processor) == 140 && sizeof(InputActions::Response) == 16 &&
              sizeof(DevicesC) == 516 && sizeof(StateC) == 200 && sizeof(EventC) == 40 && sizeof(PadC) == 28,
              "actions.okay's structs have these layouts");
static_assert(offsetof(Processor, slotState) == 36 && offsetof(Processor, slotPrimed) == 132,
              "Processor is laid out as actions.okay's");
}  // namespace

extern "C" {
OKAY_C void okay_input_actions_parse(const uint8_t* t, uint64_t n, InputBinding* out);
OKAY_C uint64_t okay_input_actions_to_string(const InputBinding* b, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_input_actions_label(const InputBinding* b, int32_t family, uint8_t* out, uint64_t room);
OKAY_C float okay_input_actions_value(const InputBinding* b, const DevicesC* d);
OKAY_C void okay_input_actions_vector(const InputBinding* b, const DevicesC* d, V2C* out);
OKAY_C uint64_t okay_input_actions_parse_list(const uint8_t* t, uint64_t n, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_input_actions_key_name(uint8_t key, uint8_t* out, uint64_t room);
OKAY_C uint8_t okay_input_actions_key_from_name(const uint8_t* t, uint64_t n);
OKAY_C bool okay_input_actions_key_known(const uint8_t* t, uint64_t n);
OKAY_C int32_t okay_input_actions_pad_from_name(const uint8_t* t, uint64_t n);
OKAY_C uint64_t okay_input_actions_pad_label(int32_t b, int32_t family, uint8_t* out, uint64_t room);
OKAY_C bool okay_input_actions_proc_parse(const uint8_t* t, uint64_t n, Processor* out);
OKAY_C uint64_t okay_input_actions_proc_text(const Processor* p, uint8_t* out, uint64_t room);
OKAY_C void okay_input_actions_proc_apply(Processor* p, const Value3C* v, float dt, int32_t slot, Value3C* out);
OKAY_C int64_t okay_input_actions_procs_parse(const uint8_t* t, uint64_t n, uint8_t* out, uint64_t room);
OKAY_C int64_t okay_input_actions_inter_parse(const uint8_t* t, uint64_t n, InterC* fields, uint8_t* out, uint64_t room);
OKAY_C float okay_input_actions_shape(float v, const InputActions::Response* r);
OKAY_C void okay_input_actions_clamp_response(const InputActions::Response* r, InputActions::Response* out);

OKAY_C uint64_t okay_input_actions_create();
OKAY_C void okay_input_actions_destroy(uint64_t h);
OKAY_C void okay_input_actions_add_map(uint64_t h, const uint8_t* name, uint64_t n, int32_t priority, bool consume, bool enabled);
OKAY_C bool okay_input_actions_set_map_enabled(uint64_t h, const uint8_t* name, uint64_t n, bool on);
OKAY_C bool okay_input_actions_set_map_priority(uint64_t h, const uint8_t* name, uint64_t n, int32_t p);
OKAY_C bool okay_input_actions_map_enabled(uint64_t h, const uint8_t* name, uint64_t n);
OKAY_C uint64_t okay_input_actions_add_action(uint64_t h, const uint8_t* name, uint64_t n, int32_t type, const uint8_t* map, uint64_t mn);
OKAY_C uint64_t okay_input_actions_add_binding(uint64_t h, uint64_t action, int32_t kind, const uint8_t* group, uint64_t gn,
                                               const uint8_t* procs, uint64_t pn);
OKAY_C void okay_input_actions_add_part(uint64_t h, uint64_t action, uint64_t binding, const uint8_t* t, uint64_t n);
OKAY_C bool okay_input_actions_action_processors(uint64_t h, uint64_t action, const uint8_t* t, uint64_t n);
OKAY_C bool okay_input_actions_add_interaction(uint64_t h, uint64_t action, const uint8_t* t, uint64_t n);
OKAY_C void okay_input_actions_set_action(uint64_t h, uint64_t action, float pressPoint, bool sum, bool perPlayer, bool toggle);
OKAY_C void okay_input_actions_set_response(uint64_t h, uint64_t action, const InputActions::Response* r);
OKAY_C void okay_input_actions_add_scheme(uint64_t h, const uint8_t* name, uint64_t n, bool k, bool m, bool g, bool t);
OKAY_C bool okay_input_actions_set_scheme(uint64_t h, const uint8_t* name, uint64_t n);
OKAY_C void okay_input_actions_set_auto(uint64_t h, bool on);
OKAY_C void okay_input_actions_set_pad(uint64_t h, int32_t pad);
OKAY_C void okay_input_actions_set_all_schemes(uint64_t h, bool on);
OKAY_C void okay_input_actions_push_map(uint64_t h, const uint8_t* name, uint64_t n, bool consume, bool block);
OKAY_C void okay_input_actions_pop_map(uint64_t h, const uint8_t* name, uint64_t n);
OKAY_C void okay_input_actions_contribute(uint64_t h, const uint8_t* name, uint64_t n, float v);
OKAY_C void okay_input_actions_contribute_vector(uint64_t h, const uint8_t* name, uint64_t n, float x, float y);
OKAY_C void okay_input_actions_clear_contributions(uint64_t h);
OKAY_C void okay_input_actions_update(uint64_t h, const DevicesC* d, float dt);
OKAY_C uint64_t okay_input_actions_count(uint64_t h);
OKAY_C void okay_input_actions_state(uint64_t h, uint64_t i, StateC* out);
OKAY_C uint64_t okay_input_actions_event_count(uint64_t h);
OKAY_C void okay_input_actions_event(uint64_t h, uint64_t i, EventC* out);
OKAY_C bool okay_input_actions_buffered(uint64_t h, const uint8_t* name, uint64_t n, float window);
OKAY_C bool okay_input_actions_consume(uint64_t h, const uint8_t* name, uint64_t n, float window);
OKAY_C bool okay_input_actions_consume_any(uint64_t h, const uint8_t* name, uint64_t n);
OKAY_C bool okay_input_actions_double_tap(uint64_t h, const uint8_t* name, uint64_t n, float window);
OKAY_C float okay_input_actions_held_for(uint64_t h, const uint8_t* name, uint64_t n);
OKAY_C bool okay_input_actions_hold_reached(uint64_t h, const uint8_t* name, uint64_t n, float seconds);
OKAY_C double okay_input_actions_time(uint64_t h);
OKAY_C bool okay_input_actions_consumed(uint64_t h, const uint8_t* t, uint64_t n);
OKAY_C bool okay_input_actions_rebind(uint64_t h, const uint8_t* a, uint64_t an, int32_t binding, int32_t part, const uint8_t* p, uint64_t pn);
OKAY_C uint64_t okay_input_actions_conflicts(uint64_t h, const uint8_t* a, uint64_t an, int32_t binding, int32_t part,
                                             const uint8_t* p, uint64_t pn, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_input_actions_export_overrides(uint64_t h, uint8_t* out, uint64_t room);
OKAY_C int32_t okay_input_actions_import_overrides(uint64_t h, const uint8_t* t, uint64_t n);
OKAY_C void okay_input_actions_reset_overrides(uint64_t h);
OKAY_C bool okay_input_actions_reset_override(uint64_t h, const uint8_t* a, uint64_t an, int32_t binding);
OKAY_C bool okay_input_actions_remove_action(uint64_t h, const uint8_t* t, uint64_t n);
OKAY_C bool okay_input_actions_rename_action(uint64_t h, const uint8_t* a, uint64_t an, const uint8_t* b, uint64_t bn);
OKAY_C bool okay_input_actions_remove_map(uint64_t h, const uint8_t* t, uint64_t n);
OKAY_C bool okay_input_actions_rename_map(uint64_t h, const uint8_t* a, uint64_t an, const uint8_t* b, uint64_t bn);
OKAY_C bool okay_input_actions_remove_scheme(uint64_t h, const uint8_t* t, uint64_t n);
OKAY_C bool okay_input_actions_rename_scheme(uint64_t h, const uint8_t* a, uint64_t an, const uint8_t* b, uint64_t bn);
OKAY_C uint64_t okay_input_actions_dump(uint64_t h, uint8_t* out, uint64_t room);
}

namespace {

const uint8_t* U(const std::string& s) { return reinterpret_cast<const uint8_t*>(s.data()); }

template <class T>
T Pick(InputRandom& r, const std::vector<T>& v) {
    return v[r.Below(uint32_t(v.size()))];
}

// ---- names --------------------------------------------------------------------------------------------------------

const std::vector<std::string> kKeyNames = {
    "space", "Space", "up", "DOWN", "left", "right", "enter", "return", "escape", "esc", "backspace", "tab", "shift", "ctrl",
    "control", "alt", "cmd", "command", "meta", "gui", "f1", "F5", "f12", "f13", "insert", "ins", "delete", "del", "home",
    "end", "page up", "page_up", "pgup", "pagedown", "Page-Down", "pgdn", "lshift", "Left Shift", "rshift", "rightshift",
    "lctrl", "leftctrl", "left control", "rctrl", "rightctrl", "rightcontrol", "lalt", "leftalt", "ralt", "rightalt",
    "minus", "equals", "leftbracket", "rightbracket", "backslash", "semicolon", "apostrophe", "quote", "grave",
    "backquote", "comma", "period", "slash", "kp0", "kp7", "numpad 7", "numpad9", "kpdivide", "numpaddivide", "kpmultiply",
    "numpadmultiply", "kpminus", "numpadminus", "kpplus", "numpadplus", "kpenter", "numpadenter", "kpperiod",
    "numpadperiod", "capslock", "Caps Lock", "printscreen", "scrolllock", "pause", "numlock", "menu", "application", "a",
    "Z", "7", ";", ",", "%", "+", "", "spacebar", "xyz", "f", "-", "_", " "};
const std::vector<std::string> kPadNames = {"a", "B", "x", "y", "back", "start", "lb", "rb", "up", "down", "left",
                                            "right", "ls", "rs", "lt", "RT", "guide", "home", "Home", "select", "", "aa"};
const char kOthers[] = "abcdefghijklmnopqrstuvwxyz0123456789:;,.@+%-_ ()23bcABZ\t\n";

void CompareNames() {
    InputRandom r(0x4E41u);
    int compared = 0, bad = 0;
    for (int key = 0; key < 256; ++key) {
        ++compared;
        const std::string c = Input::KeyName((char)key);
        const std::string o = BufferText([&](char* p, uint64_t n) { return okay_input_actions_key_name((uint8_t)key, (uint8_t*)p, n); });
        if (!SameTextShown(c, o, "key name", key)) ++bad;
    }
    for (int i = 0; i < 20000; ++i) {
        std::string t = i < (int)kKeyNames.size() ? kKeyNames[(size_t)i] : Pick(r, kKeyNames);
        if (i >= (int)kKeyNames.size() && r.Below(2) == 0) t = DamagedText(r, t, kOthers, sizeof kOthers - 1, true);
        ++compared;
        bool ok = SameIntShown((uint8_t)Input::KeyFromName(t), okay_input_actions_key_from_name(U(t), t.size()), "key from name", i);
        ok = SameIntShown(Input::IsKnownKeyName(t), okay_input_actions_key_known(U(t), t.size()), "known key name", i) && ok;
        std::string p = Pick(r, kPadNames);
        if (r.Below(2) == 0) p = DamagedText(r, p, kOthers, sizeof kOthers - 1, false);
        ok = SameIntShown(Input::GamepadButtonFromName(p), okay_input_actions_pad_from_name(U(p), p.size()), "pad from name", i) && ok;
        if (!ok) ++bad;
    }
    for (int b = -2; b < 19; ++b)
        for (int f = 0; f < 4; ++f) {
            ++compared;
            const std::string c = Input::GamepadButtonLabel(b, (Input::PadFamily)f);
            const std::string o = BufferText([&](char* p, uint64_t n) { return okay_input_actions_pad_label(b, f, (uint8_t*)p, n); });
            if (!SameTextShown(c, o, "pad label", b)) ++bad;
        }
    ReportCount("names", compared, bad);
}

// ---- bindings -----------------------------------------------------------------------------------------------------

const std::vector<std::string> kBindings = {
    "key:space", "key:w", "key:a", "key:s", "key:d", "key:e", "key:z", "key:shift", "key:ctrl", "key:lshift", "key:up",
    "key:left", "key:f5", "key:kp7", "key:%3b", "key:%2c", "key:%25", "key:;", "key:+", "key:menu", "key:", "key:zz",
    "keys:w,s,a,d", "keys:up,down,left,right", "keys:i,k,j,l", "keys:w,s,a", "keys:w,s,a,%2c", "keys:w,,a,d",
    "mouse:left", "mouse:right", "mouse:middle", "mouse:x1", "mouse:x2", "mouse:delta", "mouse:x3", "pad:a", "pad:b",
    "pad:x", "pad:y", "pad:lt", "pad:rt", "pad:up", "pad:left", "pad:guide", "pad:home", "pad:a@1", "pad:x@2",
    "pad:rt@3", "pad:a@8", "pad:a@", "pad:zz", "stick:left", "stick:right", "stick:left@1", "stick:right@2",
    "stick:up", "dpad", "dpad@1", "dpad@7", "dpad:x", "chord:ctrl+z", "chord:shift+w", "chord:ctrl+shift+s",
    "chord:ctrl+%2b", "chord:a+b+c+d", "chord:a+b+c+d+e", "chord:ctrl", "chord:ctrl+zz", "wheel:up", "wheel:down",
    "wheel:left", "wheel:right", "wheel:side", "gesture:tap", "gesture:double tap", "gesture:swipeup",
    "gesture:swipe_left", "gesture:pinch", "gesture:twist", "gesture:wave", "  KEY:Space  ", "Pad:A @ 1", "bad", "",
    "key", ":", "@1"};
const char kBindingOthers[] = "abcdefghijklmnopqrstuvwxyz0123456789:;,.@+%-_ ABCDEFXYZ\t";

bool SameBinding(const InputBinding& c, const InputBinding& o, const char* what, int i) {
    bool ok = SameIntShown((int)c.kind, (int)o.kind, what, i);
    ok = SameIntShown(c.code, o.code, what, i) && ok;
    ok = SameIntShown(c.player, o.player, what, i) && ok;
    for (int k = 0; k < 4; ++k) ok = SameIntShown((uint8_t)c.keys[k], (uint8_t)o.keys[k], what, i) && ok;
    return ok;
}

std::string BindingText(InputRandom& r) {
    std::string t = Pick(r, kBindings);
    const uint32_t how = r.Below(6);
    if (how == 0) {
        for (char& ch : t) if (r.Below(3) == 0) ch = (char)std::toupper((unsigned char)ch);
    } else if (how == 1) {
        const uint32_t player = r.Below(10);
        t += "@" + std::to_string(player);
    } else if (how == 2) {
        t = DamagedText(r, t, kBindingOthers, sizeof kBindingOthers - 1, true);
    } else if (how == 3) {
        const size_t at = r.Below(uint32_t(t.size() + 1));
        t.insert(at, " ");
    }
    return t;
}

// Random device state fed to Input and Gestures, then read back as the bindings see it.
const std::vector<char> kKeysPool = {'w', 'a', 's', 'd', ' ', 'z', 'e', 'x', ';', ',', '+', Input::KeyShift,
                                     Input::KeyCtrl, Input::KeyUp, Input::KeyDown, Input::KeyLeft, Input::KeyRight,
                                     Input::KeyLShift, Input::KeyRCtrl, Input::KeyAlt, (char)139, (char)160};

float Axis(InputRandom& r) {
    if (r.Below(30) == 0) return RandomOdd(r, -1.2f, 1.2f, 1e30f, true);
    if (r.Below(3) == 0) return 0.0f;
    return RandIn(r, -1.2f, 1.2f);
}

void FeedDevices(InputRandom& r) {
    std::vector<char> keys;
    for (char k : kKeysPool) if (r.Below(4) == 0) keys.push_back(k);
    if (r.Below(5) == 0) {
        const char k = (char)r.Below(256);
        keys.push_back(k);
    }
    Input::SetTextFocused(r.Below(12) == 0);
    Input::FeedKeys(keys);
    const float mx = RandIn(r, 0.0f, 800.0f);
    const float my = RandIn(r, 0.0f, 600.0f);
    const uint32_t mmask = r.Below(32);
    Input::FeedMouse(Vec2{mx, my}, r.Below(3) == 0 ? mmask : 0u);
    Input::ClearTypedText();   // the wheels back to 0
    if (r.Below(3) == 0) {
        const float w = RandIn(r, -3.0f, 3.0f);
        Input::FeedMouseWheel(w);
    }
    if (r.Below(4) == 0) {
        const float w = RandIn(r, -3.0f, 3.0f);
        Input::FeedMouseWheelX(w);
    }
    for (int p = 0; p < Input::kMaxGamepads; ++p) {
        if (r.Below(3) == 0) {
            Input::FeedGamepadAt(p, Vec2{}, 0);
            Input::FeedGamepadExtraAt(p, Vec2{}, 0.0f, 0.0f, false);
            continue;
        }
        Vec2 left;
        left.x = Axis(r);
        left.y = Axis(r);
        const uint32_t mask = r.Below(3) == 0 ? r.Below(1u << 17) : (r.Below(2) ? (1u << r.Below(17)) : 0u);
        Input::FeedGamepadAt(p, left, mask);
        Vec2 right;
        right.x = Axis(r);
        right.y = Axis(r);
        const float lt = r.Below(2) == 0 ? 0.0f : RandIn(r, -0.2f, 1.2f);
        const float rt = r.Below(2) == 0 ? 0.0f : RandIn(r, -0.2f, 1.2f);
        Input::FeedGamepadExtraAt(p, right, lt, rt, true);
    }
    State().events.clear();
    const uint32_t ng = r.Below(4) == 0 ? 1 + r.Below(2) : 0;
    for (uint32_t i = 0; i < ng; ++i) {
        GestureEvent e;
        e.kind = (GestureKind)r.Below(6);
        static const char* const kDirs[] = {"up", "down", "left", "right", ""};
        e.directionName = kDirs[r.Below(5)];
        State().events.push_back(e);
    }
    const uint32_t scale = r.Below(6);
    InputActions::mouseDeltaScale = scale == 0 ? 0.0f : scale == 1 ? -5.0f : RandIn(r, 1.0f, 60.0f);
}

DevicesC Snapshot() {
    DevicesC d;
    std::memset(&d, 0, sizeof d);
    for (int k = 0; k < 256; ++k) d.keys[k] = Input::GetKeyGameExact((char)k);
    for (int b = 0; b < Input::kMouseButtons; ++b) if (Input::GetMouseButton(b)) d.mouse |= 1u << b;
    d.wheel = Input::MouseWheel();
    d.wheelX = Input::MouseWheelX();
    d.mouseDelta = V2C{Input::MouseDelta().x, Input::MouseDelta().y};
    d.mouseDeltaScale = InputActions::mouseDeltaScale;
    for (int g = 0; g < 10; ++g) if (Gestures::Happened(g)) d.gestures |= 1u << g;
    for (int p = 0; p < 8; ++p) {
        for (int b = 0; b < 32; ++b) if (Input::GetGamepadButton(b, p)) d.pads[p].buttons |= 1u << b;
        d.pads[p].lt = Input::GamepadTrigger(0, p);
        d.pads[p].rt = Input::GamepadTrigger(1, p);
        d.pads[p].left = V2C{Input::GamepadAxis(p).x, Input::GamepadAxis(p).y};
        d.pads[p].right = V2C{Input::GamepadRightAxis(p).x, Input::GamepadRightAxis(p).y};
    }
    d.lastDevice = (int)Input::LastDevice();
    d.lastPad = Input::LastGamepad();
    return d;
}

void CompareBindings() {
    InputRandom r(0xB1D5u);
    int compared = 0, bad = 0, parsed = 0;
    for (int i = 0; i < 40000; ++i) {
        const std::string t = i < (int)kBindings.size() ? kBindings[(size_t)i] : BindingText(r);
        ++compared;
        const InputBinding c = InputBinding::Parse(t);
        InputBinding o;
        okay_input_actions_parse(U(t), t.size(), &o);
        bool ok = SameBinding(c, o, "parse", i);
        if (c.kind != InputBinding::Kind::None) ++parsed;
        ok = SameTextShown(c.ToString(), BufferText([&](char* p, uint64_t n) { return okay_input_actions_to_string(&o, (uint8_t*)p, n); }),
                           "binding text", i) && ok;
        for (int f = 0; f < 4; ++f)
            ok = SameTextShown(c.Label((Input::PadFamily)f),
                               BufferText([&](char* p, uint64_t n) { return okay_input_actions_label(&o, f, (uint8_t*)p, n); }),
                               "binding label", i) && ok;
        if (!ok) ++bad;
    }
    // The saved list ("a;b;c").
    for (int i = 0; i < 6000; ++i) {
        std::string t;
        for (uint32_t k = 0, n = r.Below(5); k < n; ++k) t += (k ? ";" : "") + BindingText(r);
        ++compared;
        std::vector<InputBinding> list;
        size_t start = 0;
        for (size_t j = 0; j <= t.size(); ++j)
            if (j == t.size() || t[j] == ';') {
                const InputBinding b = InputBinding::Parse(t.substr(start, j - start));
                if (b.kind != InputBinding::Kind::None) list.push_back(b);
                start = j + 1;
            }
        std::string c;
        for (const InputBinding& b : list) { if (!c.empty()) c += ';'; c += b.ToString(); }
        if (!SameTextShown(c, BufferText([&](char* p, uint64_t n) { return okay_input_actions_parse_list(U(t), t.size(), (uint8_t*)p, n); }),
                           "saved list", i)) ++bad;
    }
    // Values and directions on random device states: parsed bindings and random ones.
    int frames = 0, nonzero = 0;
    for (int f = 0; f < 3000; ++f) {
        FeedDevices(r);
        const DevicesC d = Snapshot();
        ++frames;
        for (int k = 0; k < 20; ++k) {
            InputBinding b;
            if (r.Below(3) == 0) {
                b.kind = (InputBinding::Kind)r.Below(12);
                const uint32_t code = r.Below(270);
                b.code = (int)code - 8;
                b.player = (int)r.Below(10) - 1;
                for (char& kc : b.keys) kc = r.Below(3) == 0 ? (char)0 : Pick(r, kKeysPool);
            } else {
                b = InputBinding::Parse(BindingText(r));
            }
            ++compared;
            const float cv = b.Value();
            const Vec2 cvec = b.Vector();
            const float ov = okay_input_actions_value(&b, &d);
            V2C ovec;
            okay_input_actions_vector(&b, &d, &ovec);
            bool ok = SameBits(cv, ov, "binding value", compared);
            ok = SameBits(cvec.x, ovec.x, "binding vector", compared) && ok;
            ok = SameBits(cvec.y, ovec.y, "binding vector", compared) && ok;
            if (cv != 0.0f) ++nonzero;
            if (!ok) ++bad;
        }
    }
    ReportCount("bindings", compared, bad);
    std::printf("bindings that parse: %d, device frames: %d, readings not zero: %d\n", parsed, frames, nonzero);
}

// ---- processors, interactions and responses -------------------------------------------------------------------------

const std::vector<std::string> kSteps = {
    "deadzone(0.2)", "deadzone(0.2,0.9)", "deadzone(-1)", "deadzone()", "axial(0.15)", "axial(0.1,0.8)", "invert(x)",
    "invert(xy)", "invert(z)", "invert", "invert(w)", "scale(2)", "scale(2,0.5)", "scale(1,2,3)", "scale(1,2,3,4)",
    "scale()", "normalize", "normalize(3)", "swizzle(yx)", "swizzle(yxz)", "swizzle(zzx)", "swizzle(abc)", "smooth(0.1)",
    "smooth(0)", "smooth(-0.1)", "curve(2)", "curve(0)", "curve(0.5)", "clamp(-1,1)", "clamp(0,0.5)", "clamp(1,0)",
    "clamp(1)", "scale(1e40)", "scale(nan)", "deadzone(0x1p-2)", "curve(inf)", "deadzone(0.2", "scale(,2)", "blur(1)", "",
    "scale(2)x", "(1)"};
const char kStepOthers[] = "0123456789.,-+e()xyzinfa ";

std::string StepText(InputRandom& r) {
    std::string t = Pick(r, kSteps);
    if (r.Below(3) == 0) t = DamagedText(r, t, kStepOthers, sizeof kStepOthers - 1, true);
    return t;
}

float ValueComp(InputRandom& r) {
    if (r.Below(25) == 0) return RandomOdd(r, -2.0f, 2.0f, 1e30f, true);
    return RandIn(r, -1.5f, 1.5f);
}

const std::vector<std::string> kInteractions = {
    "press", "release", "press_release", "hold", "hold(0.5)", "hold(0.1)", "hold(0)", "hold(-1)", "tap", "tap(0.2)",
    "tap(0.05)", "multitap", "multitap(2,0.3,0.2)", "multitap(3,0.2,0.1)", "multitap(1)", "multitap(2,0)", "repeat",
    "repeat(0.1,0.4)", "repeat(0.05)", "repeat(0)", "chorded(Aim)", "chorded(Fire)", "chorded()", "chorded", "presss",
    "hold(0.5", "tap()x", ""};

void CompareSteps() {
    InputRandom r(0x57E9u);
    int compared = 0, bad = 0, accepted = 0;
    for (int i = 0; i < 30000; ++i) {
        const std::string t = i < (int)kSteps.size() ? kSteps[(size_t)i] : StepText(r);
        ++compared;
        Processor c;
        const bool cok = Processor::Parse(t, c);
        Processor o;
        const bool ook = okay_input_actions_proc_parse(U(t), t.size(), &o);
        bool ok = SameIntShown(cok, ook, "step parse", i);
        if (cok && ook) {
            ++accepted;
            ok = SameIntShown((int)c.kind, (int)o.kind, "step kind", i) && ok;
            ok = SameBits(c.a, o.a, "step a", i) && SameBits(c.b, o.b, "step b", i) && SameBits(c.c, o.c, "step c", i) && ok;
            ok = SameIntShown(c.mask, o.mask, "step mask", i) && ok;
            ok = SameTextShown(c.ToString(), BufferText([&](char* p, uint64_t n) { return okay_input_actions_proc_text(&o, (uint8_t*)p, n); }),
                               "step text", i) && ok;
            // A run of values through it, on random slots.
            Processor oc = c;
            for (int k = 0; k < 12; ++k) {
                InputValue v;
                v.x = ValueComp(r);
                v.y = ValueComp(r);
                v.z = r.Below(2) == 0 ? 0.0f : ValueComp(r);
                const uint32_t dtKind = r.Below(8);
                const float dt = dtKind == 0 ? 0.0f : dtKind == 1 ? -0.1f : RandIn(r, 0.0f, 0.1f);
                const int slot = r.Below(3) == 0 ? (int)r.Below(11) - 1 : 0;
                const InputValue cv = c.Apply(v, dt, slot);
                const Value3C ov{v.x, v.y, v.z};
                Value3C out;
                okay_input_actions_proc_apply(&oc, &ov, dt, slot, &out);
                ok = SameBits(cv.x, out.x, "step apply", i) && SameBits(cv.y, out.y, "step apply", i) &&
                     SameBits(cv.z, out.z, "step apply", i) && ok;
            }
        }
        // A list of steps.
        std::string list;
        for (uint32_t k = 0, n = r.Below(4); k < n; ++k) {
            // Each draw in its own statement: the two operands of + are unsequenced, and compilers take them in
            // different orders (g++ on x86-64 right to left, g++ on AArch64 and clang++ left to right), which made
            // different inputs on ARM64. This is the order the expected output was made with.
            const std::string step = StepText(r);
            list += (k ? (r.Below(2) ? " " : ";") : "") + step;
        }
        std::vector<Processor> cl;
        const bool clok = ParseProcessors(list, cl);
        const std::string ct = clok ? ProcessorsToString(cl) : std::string();
        std::string otext;
        int64_t on = okay_input_actions_procs_parse(U(list), list.size(), nullptr, 0);
        if (on >= 0) {
            otext.resize((size_t)on);
            if (on) okay_input_actions_procs_parse(U(list), list.size(), (uint8_t*)&otext[0], (uint64_t)on);
        }
        ok = SameIntShown(clok, on >= 0, "steps parse", i) && SameTextShown(ct, otext, "steps text", i) && ok;
        // An interaction.
        std::string it = Pick(r, kInteractions);
        if (r.Below(3) == 0) it = DamagedText(r, it, kStepOthers, sizeof kStepOthers - 1, false);
        Interaction ci;
        const bool ciok = Interaction::Parse(it, ci);
        InterC of{};
        const int64_t olen = okay_input_actions_inter_parse(U(it), it.size(), &of, nullptr, 0);
        ok = SameIntShown(ciok, olen >= 0, "interaction parse", i) && ok;
        if (ciok && olen >= 0) {
            std::string ot((size_t)olen, '\0');
            if (olen) okay_input_actions_inter_parse(U(it), it.size(), &of, (uint8_t*)&ot[0], (uint64_t)olen);
            ok = SameIntShown((int)ci.kind, of.kind, "interaction kind", i) && SameBits(ci.a, of.a, "interaction a", i) &&
                 SameBits(ci.b, of.b, "interaction b", i) && SameBits(ci.c, of.c, "interaction c", i) &&
                 SameTextShown(ci.ToString(), ot, "interaction text", i) && ok;
        }
        // The response curve and SetResponse's limits.
        InputActions::Response resp;
        resp.deadzone = r.Below(3) == 0 ? 0.0f : RandomOdd(r, -0.2f, 1.0f, 2.0f, true);
        resp.curve = r.Below(3) == 0 ? 1.0f : RandomOdd(r, -1.0f, 9.0f, 0.05f, true);
        resp.sensitivity = r.Below(3) == 0 ? 1.0f : RandomOdd(r, 0.0f, 25.0f, 0.01f, true);
        resp.invertX = r.Below(3) == 0;
        resp.invertY = r.Below(3) == 0;
        const float in = RandomOdd(r, -0.2f, 1.2f, 0.5f, true);
        ok = SameBits(InputActions::ShapeValue(in, resp), okay_input_actions_shape(in, &resp), "response shape", i) && ok;
        InputActions::Response cc;
        cc.deadzone = std::clamp(resp.deadzone, 0.0f, 0.95f);
        cc.curve = std::clamp(resp.curve, 0.1f, 8.0f);
        cc.sensitivity = std::clamp(resp.sensitivity, 0.05f, 20.0f);
        InputActions::Response oc2;
        okay_input_actions_clamp_response(&resp, &oc2);
        ok = SameBits(cc.deadzone, oc2.deadzone, "response limits", i) && SameBits(cc.curve, oc2.curve, "response limits", i) &&
             SameBits(cc.sensitivity, oc2.sensitivity, "response limits", i) && ok;
        if (!ok) ++bad;
    }
    ReportCount("steps", compared, bad);
    std::printf("steps accepted: %d\n", accepted);
}

// ---- sets ---------------------------------------------------------------------------------------------------------

struct Toggles : okayinput::Accessibility {
    std::set<std::string> names;
    bool AnyToggle() override { return !names.empty(); }
    bool ToggleFor(const std::string& action) override { return names.count(action) != 0; }
};
Toggles g_toggles;

const std::vector<std::string> kActionNames = {"Jump", "jump", "Move", "Fire", "Look", "Aim", "Menu", "Steer", "X", "Fire2"};
const std::vector<std::string> kMapNames = {"", "UI", "ui", "Vehicle", "Gameplay", "Menu", "Other"};
const std::vector<std::string> kSchemeNames = {"Keyboard", "Gamepad", "Touch", "keyboard"};
const std::vector<std::string> kGroups = {"", "", "Keyboard", "Gamepad", "Touch", "Other"};
const std::vector<std::string> kPartPool = {
    "key:space", "key:w", "key:a", "key:s", "key:d", "key:z", "key:e", "key:x", "key:shift", "key:ctrl", "key:up",
    "key:down", "key:left", "key:right", "key:;", "key:%2c", "keys:w,s,a,d", "keys:up,down,left,right", "mouse:left",
    "mouse:right", "mouse:delta", "pad:a", "pad:b", "pad:lt", "pad:rt", "pad:up", "pad:a@1", "pad:x@2", "stick:left",
    "stick:right", "stick:left@1", "dpad", "dpad@2", "chord:ctrl+z", "chord:shift+w", "chord:ctrl+shift+e",
    "wheel:up", "wheel:down", "wheel:left", "gesture:tap", "gesture:swipeup", "gesture:swipe", "bad", "key:"};
const std::vector<std::string> kProcLists = {"", "", "", "deadzone(0.2)", "invert(y)", "scale(2)", "smooth(0.1)",
                                             "curve(2) clamp(-1,1)", "axial(0.1,0.9)", "normalize", "swizzle(yxz)",
                                             "scale(0.5,2)", "deadzone(0.1);invert(x)", "blur(2)"};
const std::vector<std::string> kInterPool = {"press", "release", "press_release", "hold(0.1)", "tap(0.05)",
                                             "multitap(2,0.1,0.05)", "repeat(0.02,0.05)", "chorded(Aim)",
                                             "chorded(Fire)", "chorded(jump)", "hold(0.03)"};

uint64_t g_h = 0;
ActionSet* g_c = nullptr;

size_t IndexOf(const ActionSet& s, const ActionDef* d) {
    size_t i = 0;
    for (const ActionDef& a : s.Actions()) { if (&a == d) return i; ++i; }
    return i;
}

int PartsFor(InputRandom& r, BindingSpec::Kind k) {
    switch (k) {
    case BindingSpec::Kind::Single: return r.Below(10) == 0 ? (int)r.Below(3) : 1;
    case BindingSpec::Kind::Vector2: return r.Below(10) == 0 ? (int)r.Below(6) : 4;
    case BindingSpec::Kind::Vector3: return r.Below(10) == 0 ? (int)r.Below(8) : 6;
    case BindingSpec::Kind::Axis1D: return r.Below(10) == 0 ? (int)r.Below(4) : 2;
    case BindingSpec::Kind::Chord: return (int)r.Below(5);
    }
    return 1;
}

// The same random set built on both sides.
void BuildSet(InputRandom& r) {
    for (uint32_t i = 0, n = r.Below(4); i < n; ++i) {
        const std::string name = Pick(r, kMapNames);
        const int prio = (int)r.Below(6) - 2;
        const bool consume = r.Below(2) == 0;
        const bool enabled = r.Below(4) != 0;
        g_c->AddMap(name, prio, consume, enabled);
        okay_input_actions_add_map(g_h, U(name), name.size(), prio, consume, enabled);
    }
    for (uint32_t i = 0, n = r.Below(4); i < n; ++i) {
        ControlScheme sc;
        sc.name = Pick(r, kSchemeNames);
        sc.keyboard = r.Below(2) == 0;
        sc.mouse = r.Below(2) == 0;
        sc.gamepad = r.Below(2) == 0;
        sc.touch = r.Below(3) == 0;
        g_c->AddScheme(sc);
        okay_input_actions_add_scheme(g_h, U(sc.name), sc.name.size(), sc.keyboard, sc.mouse, sc.gamepad, sc.touch);
    }
    g_toggles.names.clear();
    for (uint32_t i = 0, n = 2 + r.Below(7); i < n; ++i) {
        const std::string name = Pick(r, kActionNames);
        const ValueType type = (ValueType)r.Below(4);
        const std::string map = r.Below(2) == 0 ? std::string() : Pick(r, kMapNames);
        ActionDef& d = g_c->Add(name, type, map);
        const size_t ci = IndexOf(*g_c, &d);
        const uint64_t oi = okay_input_actions_add_action(g_h, U(name), name.size(), (int)type, U(map), map.size());
        if (ci != oi) std::printf("  set build: C++ action %zu, OkayScript %llu\n", ci, (unsigned long long)oi);
        for (uint32_t b = 0, nb = r.Below(5); b < nb; ++b) {
            BindingSpec spec;
            spec.kind = (BindingSpec::Kind)r.Below(5);
            spec.group = Pick(r, kGroups);
            const std::string procs = Pick(r, kProcLists);
            ParseProcessors(procs, spec.processors);
            const uint64_t bi = okay_input_actions_add_binding(g_h, oi, (int)spec.kind, U(spec.group), spec.group.size(),
                                                               U(procs), procs.size());
            for (int p = 0, np = PartsFor(r, spec.kind); p < np; ++p) {
                const std::string part = Pick(r, kPartPool);
                spec.parts.push_back(part);
                okay_input_actions_add_part(g_h, oi, bi, U(part), part.size());
            }
            d.bindings.push_back(spec);
        }
        for (uint32_t k = 0, nk = r.Below(4) == 0 ? 1 + r.Below(2) : 0; k < nk; ++k) {
            const std::string it = Pick(r, kInterPool);
            d.AddInteraction(it);
            okay_input_actions_add_interaction(g_h, oi, U(it), it.size());
        }
        if (r.Below(4) == 0) {
            const std::string procs = Pick(r, kProcLists);
            ParseProcessors(procs, d.processors);
            okay_input_actions_action_processors(g_h, oi, U(procs), procs.size());
        }
        const uint32_t pp = r.Below(6);
        d.pressPoint = pp == 0 ? 0.2f : pp == 1 ? 0.9f : pp == 2 ? 0.0f : 0.5f;
        d.sum = r.Below(3) == 0;
        d.perPlayer = r.Below(3) == 0;
        if (r.Below(3) == 0) {
            d.response.deadzone = r.Below(2) == 0 ? 0.0f : RandIn(r, 0.0f, 0.5f);
            d.response.curve = r.Below(2) == 0 ? 1.0f : RandIn(r, 0.3f, 3.0f);
            d.response.sensitivity = r.Below(2) == 0 ? 1.0f : RandIn(r, 0.2f, 3.0f);
            d.response.invertX = r.Below(3) == 0;
            d.response.invertY = r.Below(3) == 0;
        }
        okay_input_actions_set_response(g_h, oi, &d.response);
        if (r.Below(5) == 0) g_toggles.names.insert(d.name);
    }
    const uint32_t pad = r.Below(6);
    const int padNum = pad < 3 ? -1 : pad == 5 ? 9 : (int)pad - 3;
    g_c->SetPad(padNum);
    okay_input_actions_set_pad(g_h, padNum);
    const bool all = r.Below(3) == 0;
    g_c->SetAllSchemes(all);
    okay_input_actions_set_all_schemes(g_h, all);
    const bool autoSwitch = r.Below(2) == 0;
    g_c->SetAutoSwitch(autoSwitch);
    okay_input_actions_set_auto(g_h, autoSwitch);
}

// Each action's flags as the C++ set has them now (the toggle from the accessibility setting).
void SyncFlags() {
    const bool any = g_toggles.AnyToggle();
    size_t i = 0;
    for (const ActionDef& d : g_c->Actions()) {
        okay_input_actions_set_action(g_h, i, d.pressPoint, d.sum, d.perPlayer, any && g_toggles.ToggleFor(d.name));
        ++i;
    }
}

std::string DumpC(const ActionSet& s) {
    std::string o;
    auto list = [&](const std::vector<BindingSpec>& l, const char* prefix) {
        for (const BindingSpec& b : l) {
            o += std::string(prefix) + " " + BindingKindName(b.kind) + " group=" + b.group + " parts=";
            for (size_t j = 0; j < b.parts.size(); ++j) o += (j ? "|" : "") + b.parts[j];
            o += " orig=";
            for (size_t j = 0; j < b.original.size(); ++j) o += (j ? "|" : "") + b.original[j];
            o += " procs=" + ProcessorsToString(b.processors) + "\n";
        }
    };
    for (const ActionDef& a : s.Actions()) {
        o += "action " + a.name + " map=" + a.map + " type=" + std::to_string((int)a.type) + (a.reshaped ? " 1" : " 0") + "\n";
        list(a.bindings, " b");
        list(a.authored, " a");
        for (const Interaction& it : a.interactions) o += " i " + it.ToString() + "\n";
    }
    for (const ActionMap& m : s.Maps())
        o += "map " + m.name + " " + std::to_string(m.priority) + (m.consume ? " 1" : " 0") + (m.enabled ? " 1" : " 0") +
             (m.block ? " 1" : " 0") + "\n";
    for (const ControlScheme& c : s.Schemes())
        o += "scheme " + c.name + (c.keyboard ? " 1" : " 0") + (c.mouse ? " 1" : " 0") + (c.gamepad ? " 1" : " 0") +
             (c.touch ? " 1" : " 0") + "\n";
    o += "current " + s.Scheme() + "\n";
    return o;
}
std::string DumpO() { return BufferText([&](char* p, uint64_t n) { return okay_input_actions_dump(g_h, (uint8_t*)p, n); }); }

// The same bits, or both a NaN (compare_util's SameFloat): a set's values add up readings, and when two NaNs of opposite
// sign meet in a + or a * the one that comes out is the one the compiler put first (C++ lets it swap the operands of +
// and *; GCC does on x86-64 in places), so the sign of such a NaN is not fixed by the source. Every other value must
// have the same bits.
bool SameF(float a, float b, const char* what, int i) { return SameFloat(a, b, what, i, true); }
bool SameValue3(const InputValue& c, const Value3C& o, const char* what, int i) {
    return SameF(c.x, o.x, what, i) && SameF(c.y, o.y, what, i) && SameF(c.z, o.z, what, i);
}
bool SameDouble(double a, double b, const char* what, int i) {
    uint64_t x, y;
    std::memcpy(&x, &a, 8);
    std::memcpy(&y, &b, 8);
    return SameIntShown((long long)x, (long long)y, what, i);
}

bool CompareStates(int frame) {
    bool ok = SameIntShown((long long)g_c->Actions().size(), (long long)okay_input_actions_count(g_h), "action count", frame);
    if (!ok) return false;
    size_t i = 0;
    for (const ActionDef& d : g_c->Actions()) {
        StateC o;
        okay_input_actions_state(g_h, i, &o);
        ok = SameValue3(d.value, o.value, "value", frame) && ok;
        ok = SameValue3(d.prevValue, o.prevValue, "previous value", frame) && ok;
        ok = SameIntShown(d.pressed, o.pressed, "pressed", frame) && SameIntShown(d.down, o.down, "down", frame) &&
             SameIntShown(d.released, o.released, "released", frame) && SameIntShown(d.live, o.live, "live", frame) && ok;
        ok = SameIntShown(d.activeBinding, o.activeBinding, "active binding", frame) &&
             SameIntShown((int)d.phase, o.phase, "phase", frame) && SameIntShown(d.started, o.started, "started", frame) &&
             SameIntShown(d.performed, o.performed, "performed", frame) &&
             SameIntShown(d.canceled, o.canceled, "canceled", frame) && ok;
        ok = SameDouble(d.pressedAt, o.pressedAt, "pressed at", frame) &&
             SameDouble(d.prevPressedAt, o.prevPressedAt, "pressed before", frame) &&
             SameDouble(d.heldSince, o.heldSince, "held since", frame) && ok;
        ok = SameIntShown(d.pressConsumed, o.pressConsumed, "consumed", frame) &&
             SameIntShown(d.latchActive, o.latchActive, "latch", frame) && SameIntShown(d.latchHeld, o.latchHeld, "latch held", frame) && ok;
        ok = SameF(d.Progress(), o.progress, "progress", frame) && ok;
        for (int p = 0; p < 8; ++p) {
            ok = SameF(d.pads[p].value, o.pads[p].value, "pad value", frame) &&
                 SameF(d.pads[p].previous, o.pads[p].previous, "pad previous", frame) &&
                 SameF(d.pads[p].vector.x, o.pads[p].vector.x, "pad vector", frame) &&
                 SameF(d.pads[p].vector.y, o.pads[p].vector.y, "pad vector", frame) && ok;
        }
        ++i;
    }
    const std::vector<PhaseEvent>& ev = g_c->Events();
    ok = SameIntShown((long long)ev.size(), (long long)okay_input_actions_event_count(g_h), "event count", frame) && ok;
    for (size_t k = 0; k < ev.size() && k < okay_input_actions_event_count(g_h); ++k) {
        EventC o;
        okay_input_actions_event(g_h, k, &o);
        const std::string oname = o.action >= 0 && (size_t)o.action < g_c->Actions().size() ? g_c->Actions()[(size_t)o.action].name : "?";
        ok = SameTextShown(ev[k].action, oname, "event action", frame) && ok;
        ok = SameIntShown((int)ev[k].phase, o.phase, "event phase", frame) &&
             SameIntShown(ev[k].interaction, o.interaction, "event interaction", frame) &&
             SameValue3(ev[k].value, o.value, "event value", frame) && SameF(ev[k].held, o.held, "event held", frame) &&
             SameIntShown(ev[k].down, o.down, "event down", frame) && ok;
    }
    return ok;
}

std::string ActionName(InputRandom& r) {
    if (!g_c->Actions().empty() && r.Below(3) != 0) {
        std::string n = g_c->Actions()[r.Below(uint32_t(g_c->Actions().size()))].name;
        if (r.Below(4) == 0) for (char& ch : n) ch = (char)std::toupper((unsigned char)ch);
        return n;
    }
    return Pick(r, kActionNames);
}

// An override text: the set's own export, changed, other actions' lines, and damage.
std::string OverrideText(InputRandom& r) {
    std::string t = g_c->ExportOverrides();
    for (uint32_t k = 0, n = r.Below(4); k < n; ++k) {
        const uint32_t kind = r.Below(5);
        std::string line;
        if (kind == 0) {
            const int player = (int)r.Below(4) - 1;   // before ActionName: the operands of + are unsequenced (above)
            line = "ov " + ActionName(r) + " " + std::to_string(player) + " ";
            for (uint32_t p = 0, np = 1 + r.Below(4); p < np; ++p) line += (p ? "," : "") + Pick(r, kPartPool);
        } else if (kind == 1) {
            line = "ovlist " + ActionName(r) + " ";
            for (uint32_t b = 0, nb = r.Below(3); b < nb; ++b) {
                static const char* const kKinds[] = {"single", "vector2", "vector3", "axis", "chord", "double"};
                line += std::string(b ? ";" : "") + kKinds[r.Below(6)];
                for (uint32_t p = 0, np = r.Below(5); p < np; ++p) line += " " + Pick(r, kPartPool);
                if (r.Below(3) == 0) line += " group=" + Pick(r, kGroups);
            }
        } else if (kind == 2) {
            line = "ovresp " + ActionName(r) + " 0.1;1;1;0;0";
        } else {
            line = Pick(r, kPartPool);
        }
        t += line + "\n";
    }
    if (r.Below(3) == 0) t = DamagedText(r, t, kBindingOthers, sizeof kBindingOthers - 1, true);
    return t;
}

int g_calls = 0, g_imported = 0, g_rebound = 0, g_conflicts = 0, g_consumed = 0;

// One random call on both sides; false when the answers or the structure differ.
bool RandomCall(InputRandom& r, int frame) {
    ++g_calls;
    const uint32_t what = r.Below(22);
    bool ok = true;
    const std::string an = ActionName(r);
    switch (what) {
    case 0: case 1: {
        const std::string m = Pick(r, kMapNames);
        const bool consume = r.Below(2) == 0;
        const bool block = r.Below(4) == 0;
        g_c->PushMap(m, consume, block);
        okay_input_actions_push_map(g_h, U(m), m.size(), consume, block);
        break;
    }
    case 2: {
        const std::string m = Pick(r, kMapNames);
        g_c->PopMap(m);
        okay_input_actions_pop_map(g_h, U(m), m.size());
        break;
    }
    case 3: {
        const float v = RandIn(r, -0.2f, 1.3f);
        g_c->Contribute(an, v);
        okay_input_actions_contribute(g_h, U(an), an.size(), v);
        break;
    }
    case 4: {
        const float x = RandIn(r, -1.2f, 1.2f);
        const float y = RandIn(r, -1.2f, 1.2f);
        g_c->ContributeVector(an, Vec2{x, y});
        okay_input_actions_contribute_vector(g_h, U(an), an.size(), x, y);
        break;
    }
    case 5: {
        const std::string s = Pick(r, kSchemeNames);
        ok = SameIntShown(g_c->SetScheme(s), okay_input_actions_set_scheme(g_h, U(s), s.size()), "set scheme", frame);
        break;
    }
    case 6: case 7: {
        const int bi = (int)r.Below(5) - 1;
        const int part = (int)r.Below(7) - 1;
        std::string path = Pick(r, kPartPool);
        if (r.Below(4) == 0) path = DamagedText(r, path, kBindingOthers, sizeof kBindingOthers - 1, false);
        const bool rebound = g_c->Rebind(an, bi, part, path);
        if (rebound) ++g_rebound;
        ok = SameIntShown(rebound, okay_input_actions_rebind(g_h, U(an), an.size(), bi, part, U(path), path.size()),
                          "rebind", frame);
        break;
    }
    case 8: {
        const int bi = (int)r.Below(5) - 1;
        const int part = (int)r.Below(7) - 1;
        const std::string path = Pick(r, kPartPool);
        std::string c;
        for (const std::string& s : g_c->Conflicts(an, bi, part, path)) c += s + "\n";
        if (!c.empty()) ++g_conflicts;
        ok = SameTextShown(c, BufferText([&](char* p, uint64_t n) {
                               return okay_input_actions_conflicts(g_h, U(an), an.size(), bi, part, U(path), path.size(), (uint8_t*)p, n);
                           }), "conflicts", frame);
        break;
    }
    case 9: case 10: {
        const std::string t = OverrideText(r);
        const int applied = g_c->ImportOverrides(t);
        g_imported += applied;
        ok = SameIntShown(applied, okay_input_actions_import_overrides(g_h, U(t), t.size()), "import", frame);
        break;
    }
    case 11:
        g_c->ResetOverrides();
        okay_input_actions_reset_overrides(g_h);
        break;
    case 12: {
        const int bi = (int)r.Below(5) - 1;
        ok = SameIntShown(g_c->ResetOverride(an, bi), okay_input_actions_reset_override(g_h, U(an), an.size(), bi), "reset one", frame);
        break;
    }
    case 13: {
        if (r.Below(4) != 0) break;
        ok = SameIntShown(g_c->RemoveAction(an), okay_input_actions_remove_action(g_h, U(an), an.size()), "remove action", frame);
        break;
    }
    case 14: {
        const std::string to = r.Below(5) == 0 ? std::string() : Pick(r, kActionNames);
        ok = SameIntShown(g_c->RenameAction(an, to), okay_input_actions_rename_action(g_h, U(an), an.size(), U(to), to.size()),
                          "rename action", frame);
        break;
    }
    case 15: {
        const std::string m = Pick(r, kMapNames);
        if (r.Below(3) == 0) {
            ok = SameIntShown(g_c->RemoveMap(m), okay_input_actions_remove_map(g_h, U(m), m.size()), "remove map", frame);
        } else {
            const std::string to = Pick(r, kMapNames);
            ok = SameIntShown(g_c->RenameMap(m, to), okay_input_actions_rename_map(g_h, U(m), m.size(), U(to), to.size()), "rename map", frame);
        }
        break;
    }
    case 16: {
        const std::string s = Pick(r, kSchemeNames);
        if (r.Below(2) == 0) {
            ok = SameIntShown(g_c->RemoveScheme(s), okay_input_actions_remove_scheme(g_h, U(s), s.size()), "remove scheme", frame);
        } else {
            const std::string to = r.Below(5) == 0 ? std::string() : Pick(r, kSchemeNames);
            ok = SameIntShown(g_c->RenameScheme(s, to), okay_input_actions_rename_scheme(g_h, U(s), s.size(), U(to), to.size()),
                              "rename scheme", frame);
        }
        break;
    }
    case 17: {
        const std::string m = Pick(r, kMapNames);
        const bool on = r.Below(2) == 0;
        const int prio = (int)r.Below(6) - 2;
        ok = SameIntShown(g_c->SetMapEnabled(m, on), okay_input_actions_set_map_enabled(g_h, U(m), m.size(), on), "map enabled", frame);
        ok = SameIntShown(g_c->SetMapPriority(m, prio), okay_input_actions_set_map_priority(g_h, U(m), m.size(), prio), "map priority", frame) && ok;
        const std::string q = Pick(r, kMapNames);
        ok = SameIntShown(g_c->MapEnabled(q), okay_input_actions_map_enabled(g_h, U(q), q.size()), "map enabled?", frame) && ok;
        break;
    }
    case 18: {
        const std::string leaf = Pick(r, kPartPool);
        const bool consumed = g_c->Consumed(InputBinding::Parse(leaf));
        if (consumed) ++g_consumed;
        ok = SameIntShown(consumed, okay_input_actions_consumed(g_h, U(leaf), leaf.size()),
                          "consumed", frame);
        break;
    }
    case 19: {
        const uint32_t w = r.Below(4);
        const float window = w == 0 ? -1.0f : RandIn(r, 0.0f, 0.4f);
        if (r.Below(2) == 0) {
            ok = SameIntShown(g_c->Consume(an, window), okay_input_actions_consume(g_h, U(an), an.size(), window), "consume", frame);
        } else {
            ok = SameIntShown(g_c->ConsumeAny(an), okay_input_actions_consume_any(g_h, U(an), an.size()), "consume any", frame);
        }
        break;
    }
    case 20:
        g_c->ClearContributions();
        okay_input_actions_clear_contributions(g_h);
        break;
    default: {
        const std::string t = Pick(r, kActionNames);
        const std::string s = Pick(r, kGroups);
        ok = SameIntShown(g_c->SetScheme(s), okay_input_actions_set_scheme(g_h, U(s), s.size()), "set scheme", frame);
        (void)t;
        break;
    }
    }
    ok = SameTextShown(g_c->ExportOverrides(), BufferText([&](char* p, uint64_t n) { return okay_input_actions_export_overrides(g_h, (uint8_t*)p, n); }),
                       "export", frame) && ok;
    ok = SameTextShown(DumpC(*g_c), DumpO(), "set structure", frame) && ok;
    return ok;
}

bool CompareQuestions(InputRandom& r, int frame) {
    bool ok = SameDouble(g_c->Time(), okay_input_actions_time(g_h), "time", frame);
    for (int k = 0; k < 3; ++k) {
        const std::string an = ActionName(r);
        const float window = r.Below(5) == 0 ? -0.5f : RandIn(r, 0.0f, 0.5f);
        const float seconds = r.Below(5) == 0 ? 0.0f : RandIn(r, 0.0f, 0.3f);
        ok = SameIntShown(g_c->Buffered(an, window), okay_input_actions_buffered(g_h, U(an), an.size(), window), "buffered", frame) && ok;
        ok = SameIntShown(g_c->DoubleTap(an, window), okay_input_actions_double_tap(g_h, U(an), an.size(), window), "double tap", frame) && ok;
        ok = SameF(g_c->HeldFor(an), okay_input_actions_held_for(g_h, U(an), an.size()), "held for", frame) && ok;
        ok = SameIntShown(g_c->HoldReached(an, seconds), okay_input_actions_hold_reached(g_h, U(an), an.size(), seconds),
                          "hold reached", frame) && ok;
    }
    return ok;
}

void CompareSets() {
    InputRandom r(0x5E75u);
    okayinput::SetAccessibility(&g_toggles);
    int sets = 0, frames = 0, bad = 0, events = 0, pressed = 0, calls = 0;
    for (int s = 0; s < 1500; ++s) {
        ActionSet c;
        g_c = &c;
        g_h = okay_input_actions_create();
        BuildSet(r);
        ++sets;
        bool ok = SameTextShown(DumpC(c), DumpO(), "built set", s);
        for (int f = 0; f < 40; ++f) {
            FeedDevices(r);
            const DevicesC d = Snapshot();
            const uint32_t dtKind = r.Below(10);
            const float dt = dtKind == 0 ? 0.0f : dtKind == 1 ? -0.01f : dtKind == 2 ? 0.3f : RandIn(r, 0.005f, 0.05f);
            SyncFlags();
            c.Update(dt);
            okay_input_actions_update(g_h, &d, dt);
            ++frames;
            ok = CompareStates(frames) && ok;
            ok = CompareQuestions(r, frames) && ok;
            events += (int)c.Events().size();
            for (const ActionDef& a : c.Actions()) if (a.pressed) ++pressed;
            if (r.Below(3) == 0) {
                ok = RandomCall(r, frames) && ok;
                ++calls;
            }
        }
        if (!ok) ++bad;
        okay_input_actions_destroy(g_h);
        g_c = nullptr;
    }
    okayinput::SetAccessibility(nullptr);
    ReportCount("sets", sets, bad);
    std::printf("frames: %d, phase events: %d, presses: %d, calls between frames: %d\n", frames, events, pressed, calls);
    std::printf("override lines applied: %d, rebinds: %d, conflict lists: %d, consumed inputs: %d\n", g_imported, g_rebound,
                g_conflicts, g_consumed);
}

void Timing() {
    if (!TimingWanted()) return;
    InputRandom r(0x71u);
    ActionSet c;
    g_c = &c;
    g_h = okay_input_actions_create();
    BuildSet(r);
    SyncFlags();
    FeedDevices(r);
    const DevicesC d = Snapshot();
    const double ct = BestSeconds([&]() { for (int i = 0; i < 2000; ++i) c.Update(0.016f); });
    const double ot = BestSeconds([&]() { for (int i = 0; i < 2000; ++i) okay_input_actions_update(g_h, &d, 0.016f); });
    TimingLine("action update", ct, ot, 2000.0, "frame");
    std::vector<std::string> texts;
    for (int i = 0; i < 2000; ++i) texts.push_back(BindingText(r));
    InputBinding sink;
    const double cp = BestSeconds([&]() { for (const std::string& t : texts) sink = InputBinding::Parse(t); });
    const double op = BestSeconds([&]() { for (const std::string& t : texts) okay_input_actions_parse(U(t), t.size(), &sink); });
    TimingLine("binding parse", cp, op, double(texts.size()), "text");
    okay_input_actions_destroy(g_h);
    g_c = nullptr;
}

}  // namespace

int main() {
    CompareNames();
    CompareBindings();
    CompareSteps();
    CompareSets();
    Timing();
    std::printf(DifferTotal() == 0 ? "identical\n" : "DIFFERENT\n");
    return 0;
}
