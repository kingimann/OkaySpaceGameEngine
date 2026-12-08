// The "Controls" screen's model (okayinput/src/RemapModel.cpp, on InputActions.cpp's table over an ActionSet, with
// PadProfiles' labels) against the OkayScript port (okayscript/engine/okayinput/remap_model.okay through
// remap_model_c.okay, compiled with `okayscript build --emit obj` and linked here).
// The C++ runs on its real InputActions (the built-in actions and random ones defined in random contexts, with keys,
// four-key directions, chords, sticks, the d-pad, mouse buttons and movement, wheels and gestures); the port gets the
// same table as plain data. Then random calls with random options (reserved and hidden actions in any case):
// RemapRows (with controllers connected on both sides for the labels), RemapConflicts and RemapBind with every way of
// dealing with a taken binding, parts of four-key directions right and wrong, bindings right, wrong and for unknown
// actions; RemapAllConflicts; the direction choices. Every answer and, after each rebind, the whole table: the same text.
// Our own code.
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
#include "okay/Input/PadProfiles.hpp"
#include "okay/Input/RemapModel.hpp"
#include "../../../okayinput/src/Input.cpp"
#include "../../../okayinput/src/ActionSet.cpp"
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
#include "../../../okayinput/src/ControllerMapping.cpp"
#define State PadProfilesState   // PadProfiles.cpp's own statics have the names InputHost.cpp's have
#define S PadProfilesS
#include "../../../okayinput/src/PadProfiles.cpp"
#undef State
#undef S
#define Lower RemapLower         // RemapModel.cpp's own helper has InputActions.cpp's name
#include "../../../okayinput/src/RemapModel.cpp"
#undef Lower

#include "compare_util.hpp"

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

// InputActions' links to the rest of OkayInput: one real action table (the runtime's), the rest never called here.
namespace okay {
static ActionSet g_table;
ActionSet& InputRuntime::Actions() { return g_table; }
ActionSet* InputRuntime::ActionsIfBuilt() { return &g_table; }
void InputRuntime::RebuildActions() {}
unsigned InputRuntime::ActionsSerial() { return 0; }
void InputRuntime::ForEachSet(void (*fn)(ActionSet&, const void*), const void* arg) { fn(g_table, arg); }
void InputRuntime::SyncPlayer0() {}
void InputRuntime::Update(float) {}
void InputRecorder::BeginFrame(float) {}
void InputRecorder::EndFrame(float) {}
void InputDebug::Record() {}
// What InputAsset.cpp gives InputActions: a binding's parts in the typed table (a four-key direction as its four keys).
std::vector<std::string> BindingParts(const InputBinding& b) {
    std::vector<std::string> parts;
    if (b.kind == InputBinding::Kind::Keys4) {
        for (int j = 0; j < 4; ++j) {
            InputBinding key;
            key.kind = InputBinding::Kind::Key;
            key.code = (unsigned char)b.keys[j];
            parts.push_back(key.ToString());
        }
    } else {
        parts.push_back(b.ToString());
    }
    return parts;
}
}  // namespace okay

using namespace okay;

extern "C" {
OKAY_C uint64_t okay_input_remapm_new();
OKAY_C void okay_input_remapm_free(uint64_t h);
OKAY_C int64_t okay_input_remapm_add_action(uint64_t h, const uint8_t* n, uint64_t nn, bool direction, const uint8_t* c, uint64_t nc);
OKAY_C void okay_input_remapm_add_binding(uint64_t h, int64_t action, const InputBinding* b, bool isDefault);
OKAY_C uint64_t okay_input_remapm_rows(uint64_t h, uint64_t profiles, int32_t lastPad, int32_t lastFamily, const uint8_t* res,
                                       uint64_t nr, const uint8_t* hid, uint64_t nh, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_input_remapm_choices(uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_input_remapm_conflicts(uint64_t h, const uint8_t* a, uint64_t na, const uint8_t* t, uint64_t nt, int32_t part,
                                            const uint8_t* res, uint64_t nr, const uint8_t* hid, uint64_t nh, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_input_remapm_all_conflicts(uint64_t h, const uint8_t* res, uint64_t nr, const uint8_t* hid, uint64_t nh,
                                                uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_input_remapm_bind(uint64_t h, const uint8_t* a, uint64_t na, const uint8_t* t, uint64_t nt, int32_t how,
                                       int32_t part, const uint8_t* res, uint64_t nr, const uint8_t* hid, uint64_t nh, uint8_t* out,
                                       uint64_t room);
OKAY_C uint64_t okay_input_remapm_dump(uint64_t h, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_input_profiles_new();
OKAY_C void okay_input_profiles_free(uint64_t h);
OKAY_C void okay_input_profiles_connect(uint64_t h, int32_t slot, int32_t instance, uint16_t v, uint16_t p, const uint8_t* name,
                                        uint64_t nn, int32_t sdl, const int16_t* a, uint64_t na, const uint8_t* b, uint64_t nb,
                                        const uint8_t* hs, uint64_t nh, bool builtin, bool notify);
OKAY_C void okay_input_profiles_disconnect(uint64_t h, int32_t slot, bool notify);
}

namespace {

const uint8_t* U(const std::string& s) { return reinterpret_cast<const uint8_t*>(s.data()); }
template <class F>
std::string Text(F f) {
    return BufferText([&](char* b, uint64_t n) { return f(reinterpret_cast<uint8_t*>(b), n); });
}
template <class T>
const T& Pick(InputRandom& r, const std::vector<T>& v) {
    return v[r.Below(uint32_t(v.size()))];
}

// ---- the C++ results written the way remap_model_c.okay writes the port's -------------------------------------------

void Fields(const InputBinding& b, std::string& s) {
    s += std::to_string((int)b.kind) + " " + std::to_string(b.code) + " " + std::to_string(b.player);
    for (char k : b.keys) s += " " + std::to_string((int)(uint8_t)k);
}
std::string SlotText(const RemapSlot& s) {
    std::string o = std::string(s.bound ? "1" : "0") + (s.isDefault ? "1" : "0") + " [";
    Fields(s.binding, o);
    o += "] [";
    Fields(s.defaultBinding, o);
    o += "] " + s.label;
    for (std::size_t i = 0; i < s.partLabels.size(); ++i) o += (i == 0 ? " parts " : ",") + s.partLabels[i];
    return o;
}
std::string ConflictText(const RemapConflict& c) {
    return c.action + "|" + c.binding + "|" + (c.gamepad ? "1" : "0") + " " + std::to_string(c.part) + " " + (c.reserved ? "1" : "0") + "\n";
}
std::string RowsC(const RemapOptions& o) {
    std::string s;
    for (const RemapRow& r : RemapRows(o))
        s += r.action + " " + (r.direction ? "1" : "0") + (r.reserved ? "1" : "0") + "\n kb " + SlotText(r.keyboard) + "\n pad " +
             SlotText(r.gamepad) + "\n";
    return s;
}
std::string TableC() {
    std::string s;
    for (const InputActions::Action& a : InputActions::All()) {
        s += a.name + "|" + (a.direction ? "1" : "0") + "|" + a.context;
        for (const InputBinding& b : a.bindings) { s += " ["; Fields(b, s); s += "]"; }
        s += " defaults";
        for (const InputBinding& b : a.defaults) { s += " ["; Fields(b, s); s += "]"; }
        s += "\n";
    }
    return s;
}

// The port's table from the C++ view.
uint64_t Export() {
    const uint64_t h = okay_input_remapm_new();
    for (const InputActions::Action& a : InputActions::All()) {
        const int64_t i = okay_input_remapm_add_action(h, U(a.name), a.name.size(), a.direction, U(a.context), a.context.size());
        for (const InputBinding& b : a.bindings) okay_input_remapm_add_binding(h, i, &b, false);
        for (const InputBinding& b : a.defaults) okay_input_remapm_add_binding(h, i, &b, true);
    }
    return h;
}

const std::vector<std::string> kBindings = {
    "key:space", "key:w", "key:a", "key:s", "key:d", "key:e", "key:up", "key:shift", "key:ctrl", "key:escape", "key:tab", "key:z",
    "key:x", "key:j", "keys:w,s,a,d", "keys:i,k,j,l", "keys:up,down,left,right", "keys:w,s,a", "pad:a", "pad:b", "pad:x", "pad:up",
    "pad:left", "pad:lt", "pad:rt", "pad:start", "pad:a@1", "pad:up@2", "dpad", "dpad@1", "stick:left", "stick:right",
    "stick:left@3", "mouse:left", "mouse:right", "mouse:x1", "mouse:delta", "wheel:up", "wheel:down", "chord:ctrl+s",
    "chord:ctrl+shift+z", "gesture:tap", "gesture:swipe", "bogus", "", "key:", "pad:zz"};

std::vector<std::string> Names() {
    std::vector<std::string> n;
    for (const InputActions::Action& a : InputActions::All()) n.push_back(a.name);
    n.push_back("Nope");
    return n;
}
std::string Cased(InputRandom& r, std::string s) {
    if (r.Below(4) == 0) for (char& c : s) c = r.Below(2) ? (char)std::toupper((unsigned char)c) : (char)std::tolower((unsigned char)c);
    return s;
}

void Define(InputRandom& r, int n) {
    static const std::vector<std::string> kContexts = {"", "", "Vehicle", "vehicle", "Menu", "Gameplay"};
    for (int i = 0; i < n; ++i) {
        const std::string name = "Act" + std::to_string(r.Below(12));
        std::vector<std::string> b;
        for (uint32_t k = 0, m = r.Below(4); k < m; ++k) b.push_back(Pick(r, kBindings));
        const bool direction = r.Below(4) == 0;
        const std::string ctx = Pick(r, kContexts);
        if (ctx.empty() && r.Below(2)) InputActions::Define(name, b, direction);
        else InputActions::DefineIn(ctx, name, b, direction);
    }
}

void Compare(int& compared, int& bad, int& binds, int& bound) {
    InputRandom r(0x4E3Au);
    InputActions::All();   // the built-in actions
    Define(r, 10);
    uint64_t h = Export();
    const uint64_t profiles = okay_input_profiles_new();
    GamepadIdentity ps;
    ps.vendor = 0x054C;
    ps.product = 0x0CE6;
    ps.name = "DualSense Wireless Controller";
    RawPadState idle;
    idle.axes.assign(6, 0);
    idle.buttons.assign(15, 0);
    for (int i = 0; i < 30000; ++i) {
        if (r.Below(500) == 0) {   // new actions now and then: the port takes the table again
            Define(r, 1 + (int)r.Below(3));
            okay_input_remapm_free(h);
            h = Export();
        }
        if (r.Below(300) == 0) {   // a controller plugged in or out (the labels)
            const int slot = (int)r.Below(3);
            if (r.Below(2)) {
                PadProfiles::Connect(slot, 1, ps, idle, true, false);
                okay_input_profiles_connect(profiles, slot, 1, ps.vendor, ps.product, U(ps.name), ps.name.size(), -1, idle.axes.data(),
                                            idle.axes.size(), idle.buttons.data(), idle.buttons.size(), nullptr, 0, true, false);
            } else {
                PadProfiles::Disconnect(slot, false);
                okay_input_profiles_disconnect(profiles, slot, false);
            }
        }
        const std::vector<std::string> names = Names();
        RemapOptions o;
        std::string res, hid;
        for (uint32_t k = 0, m = r.Below(3); k < m; ++k) {
            const std::string n = Cased(r, Pick(r, names));
            o.reserved.insert(n);
            res += n + "\n";
        }
        if (r.Below(4) == 0) {
            const std::string n = Cased(r, Pick(r, names));
            o.hidden.insert(n);
            hid += n + "\n";
        }
        const uint32_t what = r.Below(10);
        std::string c, p;
        if (what == 0) {
            const int last = (int)r.Below(4);
            Input::FeedGamepadAt(last, Vec2{1.0f, 0.0f}, 0u);   // a stick pushed: Input notes the last controller used
            c = RowsC(o);
            p = Text([&](uint8_t* b, uint64_t n) {
                return okay_input_remapm_rows(h, profiles, Input::LastGamepad(), (int)Input::GamepadFamily(Input::LastGamepad()), U(res),
                                              res.size(), U(hid), hid.size(), b, n);
            });
        } else if (what == 1) {
            for (const RemapDuplicate& d : RemapAllConflicts(o)) c += d.first + "|" + d.second + "|" + d.binding + "\n";
            p = Text([&](uint8_t* b, uint64_t n) { return okay_input_remapm_all_conflicts(h, U(res), res.size(), U(hid), hid.size(), b, n); });
        } else {
            const std::string action = Cased(r, Pick(r, names));
            const std::string text = r.Below(10) == 0 ? Cased(r, Pick(r, kBindings)) : Pick(r, kBindings);
            const int part = r.Below(4) ? -1 : (int)r.Below(6) - 1;
            if (what < 5) {
                for (const RemapConflict& x : RemapConflicts(action, text, part, o)) c += ConflictText(x);
                p = Text([&](uint8_t* b, uint64_t n) {
                    return okay_input_remapm_conflicts(h, U(action), action.size(), U(text), text.size(), part, U(res), res.size(), U(hid),
                                                       hid.size(), b, n);
                });
            } else {
                const int how = (int)r.Below(4);
                const RemapResult x = RemapBind(action, text, (RemapResolve)how, part, o);
                ++binds;
                bound += x.ok;
                c = std::string(x.ok ? "1" : "0") + "|" + x.error + "\n";
                for (const RemapConflict& k : x.conflicts) c += ConflictText(k);
                c += "changed:";
                for (const std::string& n : x.changed) c += " " + n;
                // Once only (a rebind changes the table), into room enough for any answer.
                std::string buf(1 << 16, '\0');
                const uint64_t len = okay_input_remapm_bind(h, U(action), action.size(), U(text), text.size(), how, part, U(res), res.size(),
                                                            U(hid), hid.size(), (uint8_t*)&buf[0], buf.size());
                p = buf.substr(0, (size_t)len);
                ++compared;
                if (!SameTextShown(TableC(), Text([&](uint8_t* b, uint64_t n) { return okay_input_remapm_dump(h, b, n); }), "table", i)) {
                    ++bad;
                    okay_input_remapm_free(h);   // start again from the C++ table, so one difference is counted once
                    h = Export();
                }
            }
        }
        ++compared;
        if (!SameTextShown(c, p, "answer", i)) ++bad;
    }
    ++compared;
    if (!SameTextShown("stick:left\nstick:right\ndpad\n", Text([&](uint8_t* b, uint64_t n) { return okay_input_remapm_choices(b, n); }),
                       "direction choices", 0))
        ++bad;
    okay_input_remapm_free(h);
    okay_input_profiles_free(profiles);
}

void Timing() {
    if (!TimingWanted()) return;
    const uint64_t h = Export();
    RemapOptions o;
    std::string s;
    const double c = BestSeconds([&]() { for (int i = 0; i < 200; ++i) s = std::to_string(RemapAllConflicts(o).size()); });
    const double p = BestSeconds([&]() {
        for (int i = 0; i < 200; ++i) s = Text([&](uint8_t* b, uint64_t n) { return okay_input_remapm_all_conflicts(h, nullptr, 0, nullptr, 0, b, n); });
    });
    TimingLine("all conflicts", c, p, 200.0, "call");
    okay_input_remapm_free(h);
}

}  // namespace

int main() {
    int compared = 0, bad = 0, binds = 0, bound = 0;
    Compare(compared, bad, binds, bound);
    ReportCount("remap model", compared, bad);
    std::printf("rebinds: %d, done: %d\n", binds, bound);
    Timing();
    std::printf(DifferTotal() == 0 ? "identical\n" : "DIFFERENT\n");
    return 0;
}
