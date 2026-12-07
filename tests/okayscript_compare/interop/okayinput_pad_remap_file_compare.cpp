// OkayInput's controller remapping profile file (okayinput/src/PadRemap.cpp: ParsePadRemap and WritePadRemap with
// their ParseDecimal, Decimal, Words, KeyToken, MouseButtonFromName, MouseButtonName and PadRemapEntry::DeviceLine)
// against the OkayScript port (okayscript/engine/okayinput/pad_remap.okay through pad_remap_c.okay, compiled with
// `okayscript build --emit obj` and linked here).
// Random profile texts: every statement with right and wrong arguments (buttons, keys, mouse buttons, sticks, axes,
// decimals with and without a point, out of range, with an exponent, letters), device lines of every kind, layers,
// keyboard lines, unknown statements, comments, blank lines, tabs, "\r\n" line ends, headers right and wrong; and the
// same texts damaged (any byte). Each must give the same result: the same profile field by field (floats by their bits),
// or the same error with the same line number; the same warnings; and the same text when the profile is written again.
// Then random profiles built field by field (buttons sent anywhere, keys of any byte, odd speeds and shapes, names with
// line ends, layer names with spaces or empty, hold buttons that are no button): the same written text. Our own code.
#include "c_abi.hpp"

#include <cctype>
#include <cmath>
#include "okay/Math/Vec2.hpp"
#include "okay/Math/Mathf.hpp"
#include "okay/Input/Input.hpp"
#include "okay/Input/Haptics.hpp"
#include "okay/Input/InputHost.hpp"
#include "../../../okayinput/src/Input.cpp"
#include "../../../okayinput/src/PadRemap.cpp"
#include "../../../okayinput/src/DeviceModel.cpp"
#include "../../../okayinput/src/InputHost.cpp"
#include "../../../okayinput/src/GamepadInfo.cpp"
#include "../../../okayinput/src/Haptics.cpp"

#include "compare_util.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace okay;

namespace {
struct AxisC { bool hasInner, hasOuter, hasCurve, hasShape; float inner, outer, curve, sensitivity; int32_t shape; };
struct PadOutC { uint8_t kind; uint8_t key; int32_t mouse; };
struct StickOutC { uint8_t kind; uint8_t keys[4]; float speed; };
struct EntryC {
    int32_t target[17];
    bool swapSticks;
    bool invert[4];
    AxisC stick[2], trigger[2];
    PadOutC out[17];
    StickOutC stickOut[2];
};
struct LayerC {
    int32_t hold;
    bool set[17];
    int32_t target[17];
    PadOutC out[17];
    bool stickSet[2];
    StickOutC stick[2];
};
static_assert(sizeof(EntryC) == 332 && sizeof(LayerC) == 256, "pad_remap.okay's Entry and Layer have these layouts");
}  // namespace

extern "C" {
OKAY_C uint64_t okay_input_remap_parse(const uint8_t* t, uint64_t n, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_input_remap_new();
OKAY_C void okay_input_remap_free(uint64_t h);
OKAY_C void okay_input_remap_names(uint64_t h, const uint8_t* name, uint64_t nn, const uint8_t* game, uint64_t gn);
OKAY_C void okay_input_remap_key(uint64_t h, uint8_t from, uint8_t to);
OKAY_C void okay_input_remap_block(uint64_t h, int32_t match, int32_t style, uint16_t vendor, uint16_t product,
                                   const uint8_t* name, uint64_t nn, uint32_t id, const EntryC* e);
OKAY_C void okay_input_remap_layer(uint64_t h, const uint8_t* name, uint64_t nn, const LayerC* l);
OKAY_C uint64_t okay_input_remap_write(uint64_t h, uint8_t* out, uint64_t room);
}

namespace {

const uint8_t* U(const std::string& s) { return reinterpret_cast<const uint8_t*>(s.data()); }

template <class T>
const T& Pick(InputRandom& r, const std::vector<T>& v) {
    return v[r.Below(uint32_t(v.size()))];
}

// ---- the C++ profile written the way pad_remap_c.okay's DumpProfile writes the port's -------------------------------

void Num(std::string& s, long long v) { s += " " + std::to_string(v); }
void Hex(std::string& s, float f) {
    char b[16];
    std::snprintf(b, sizeof b, " %08x", Bits(f));
    s += b;
}
void Axis(std::string& s, const RemapAxisShape& a) {
    s += " axis";
    Num(s, a.hasInner);
    Num(s, a.hasOuter);
    Num(s, a.hasCurve);
    Num(s, a.hasShape);
    Hex(s, a.inner);
    Hex(s, a.outer);
    Hex(s, a.curve);
    Hex(s, a.sensitivity);
    Num(s, (int)a.shape);
    s += "\n";
}
void Out(std::string& s, const PadOutput& o) {
    Num(s, (int)o.kind);
    Num(s, (uint8_t)o.key);
    Num(s, o.mouse);
}
void Stick(std::string& s, const StickOutput& o) {
    s += " stick";
    Num(s, (int)o.kind);
    for (char k : o.keys) Num(s, (uint8_t)k);
    Hex(s, o.speed);
    s += "\n";
}
std::string Dump(const PadRemapProfile& p) {
    std::string s = "name=" + p.name + "\ngame=" + p.game + "\n";
    for (const KeyboardRule& k : p.keyboard) {
        s += "kb";
        Num(s, (uint8_t)k.from);
        Num(s, (uint8_t)k.to);
        s += "\n";
    }
    for (const PadRemapEntry& e : p.entries) {
        s += "block";
        Num(s, e.line);
        Num(s, (int)e.match);
        Num(s, (int)e.style);
        Num(s, e.vendor);
        Num(s, e.product);
        Num(s, e.id);
        s += " name=" + e.name + "\n targets";
        for (int t : e.target) Num(s, t);
        s += "\n outs";
        for (const PadOutput& o : e.out) Out(s, o);
        s += "\n swap";
        Num(s, e.swapSticks);
        for (bool i : e.invert) Num(s, i);
        s += "\n";
        for (const RemapAxisShape& a : e.stick) Axis(s, a);
        for (const RemapAxisShape& a : e.trigger) Axis(s, a);
        for (const StickOutput& o : e.stickOut) Stick(s, o);
        for (const RemapLayer& L : e.layers) {
            s += " layer " + L.name;
            Num(s, L.hold);
            s += "\n  set";
            for (bool b : L.set) Num(s, b);
            s += "\n  targets";
            for (int t : L.target) Num(s, t);
            s += "\n  outs";
            for (const PadOutput& o : L.out) Out(s, o);
            s += "\n  sticks";
            Num(s, L.stickSet[0]);
            Num(s, L.stickSet[1]);
            s += "\n";
            for (const StickOutput& o : L.stick) Stick(s, o);
        }
    }
    return s;
}
std::string ParsedC(const std::string& text) {
    PadRemapProfile p;
    std::string error;
    std::vector<std::string> warnings;
    const bool ok = ParsePadRemap(text, p, &error, &warnings);
    std::string s = ok ? "ok\n" + Dump(p) : "fail " + error + "\n";
    s += "warnings:\n";
    for (const std::string& w : warnings) s += w + "\n";
    if (ok) s += "written:\n" + WritePadRemap(p);
    return s;
}

// ---- random profile texts -------------------------------------------------------------------------------------------

const std::vector<std::string> kButtons = {"a", "b", "x", "y", "back", "start", "lb", "rb", "up", "down", "left", "right",
                                           "ls", "rs", "lt", "rt", "guide", "home", "A", "Start", "zz", "1"};
const std::vector<std::string> kKeys = {"space", "w", "a", "e", "enter", "shift", "lshift", "ctrl", "f5", "pageup",
                                        "page up", "kp7", "numpad 7", ";", "z", "Z", "pause", "tab", "up", "xyz", "esc"};
const std::vector<std::string> kMouse = {"left", "right", "middle", "back", "forward", "Left", "x1", "wheel"};
const std::vector<std::string> kSticks = {"left", "right", "Left", "lt", "rt", "up"};
const std::vector<std::string> kNums = {"0", "0.1", "0.15", "0.2", "0.5", "0.95", "0.96", "1", "1.", "1.0", "2", "5", "5.5",
                                        "-0.1", "+0.3", "0.123456", ".5", "1e2", "abc", "", "1..2", "49.9", "50", "300",
                                        "1234.5678", "10000", "10000.5", "2000000", "0.0005", "0.0015"};
const std::vector<std::string> kStyles = {"xbox", "playstation", "ps", "nintendo", "switch", "generic", "XBOX", "sega"};
const std::vector<std::string> kHex = {"054c:0ce6", "045E:02FD", "054c0ce6", "054c:0ce", "05xc:0ce6", "ffff:ffff",
                                       "0000:0000", "1234:5678"};
const std::vector<std::string> kIds = {"1a2b3c4d", "ffffffff", "0", "00000000", "123456789", "xyz", "7", "DEADBEEF"};
const std::vector<std::string> kNames = {"Pad", "My Pad", "Xbox Wireless Controller", "dual sense", "a\tb", "name"};

// A clean text uses only right arguments (most of them then read), the others any.
bool g_clean = false;
const std::vector<std::string> kButtonsOk = {"a", "b", "x", "y", "back", "start", "lb", "rb", "up", "down", "left",
                                             "right", "ls", "rs", "lt", "rt", "guide", "home", "A"};
const std::vector<std::string> kKeysOk = {"space", "w", "a", "e", "enter", "shift", "lshift", "ctrl", "f5", "pageup",
                                          "kp7", ";", "z", "Z", "tab", "up", "esc"};
const std::vector<std::string> kZones = {"0", "0.1", "0.15", "0.2", "0.25", "0.5", "0.95"};
const std::vector<std::string> kOuters = {"0.96", "1", "1.0", "0.99"};
const std::vector<std::string> kCurves = {"0.2", "0.5", "1", "1.5", "2", "5", "0.333"};
const std::vector<std::string> kSpeeds = {"50", "300", "1234.5678", "10000", "999.9995", "77.7"};
const std::vector<std::string>& B() { return g_clean ? kButtonsOk : kButtons; }
const std::vector<std::string>& K() { return g_clean ? kKeysOk : kKeys; }
const std::vector<std::string>& Okay(const std::vector<std::string>& all, size_t good) {
    static std::vector<std::string> cut;
    if (!g_clean) return all;
    cut.assign(all.begin(), all.begin() + (std::ptrdiff_t)good);
    return cut;
}
const std::vector<std::string>& St() { static const std::vector<std::string> ok = {"left", "right"}; return g_clean ? ok : kSticks; }

void Add(std::string& line, const std::string& word) {
    if (!line.empty()) line += " ";
    line += word;
}

std::string RandomLine(InputRandom& r) {
    std::string line;
    const uint32_t what = r.Below(30);
    switch (what) {
    case 0: Add(line, "name"); Add(line, Pick(r, kNames)); break;
    case 1: Add(line, "game"); Add(line, Pick(r, kNames)); break;
    case 2: {
        Add(line, "keyboard-map");
        Add(line, Pick(r, K()));
        Add(line, Pick(r, K()));
        break;
    }
    case 3: Add(line, "keyboard-block"); Add(line, Pick(r, K())); break;
    case 4: case 5: {
        Add(line, "device");
        const uint32_t how = r.Below(7);
        if (how == 0) Add(line, "any");
        else if (how == 1) { Add(line, "type"); Add(line, Pick(r, Okay(kStyles, 7))); }
        else if (how == 2) { Add(line, "usb"); Add(line, Pick(r, Okay(kHex, 2))); }
        else if (how == 3) { Add(line, "name"); Add(line, Pick(r, kNames)); }
        else if (how == 4) { Add(line, "id"); Add(line, Pick(r, Okay(kIds, 2))); }
        else if (how == 5) { Add(line, "Name"); Add(line, Pick(r, kNames)); }
        else Add(line, g_clean ? "any" : "phone");
        break;
    }
    case 6: case 7: Add(line, r.Below(2) ? "map" : "swap"); Add(line, Pick(r, B())); Add(line, Pick(r, B())); break;
    case 8: Add(line, "off"); Add(line, Pick(r, B())); break;
    case 9: case 10: Add(line, "key"); Add(line, Pick(r, B())); Add(line, Pick(r, K())); break;
    case 11: Add(line, "mouse"); Add(line, Pick(r, B())); Add(line, Pick(r, Okay(kMouse, 6))); break;
    case 12: {
        Add(line, "stick-keys");
        Add(line, Pick(r, St()));
        for (int i = 0; i < 4; ++i) Add(line, Pick(r, K()));
        break;
    }
    case 13: Add(line, "stick-mouse"); Add(line, Pick(r, St())); Add(line, Pick(r, g_clean ? kSpeeds : kNums)); break;
    case 14: Add(line, "stick-pad"); Add(line, Pick(r, St())); break;
    case 15: Add(line, "swap-sticks"); break;
    case 16: {
        static const std::vector<std::string> kInv = {"lx", "ly", "rx", "ry", "LX", "lz"};
        Add(line, "invert");
        Add(line, Pick(r, Okay(kInv, 5)));
        break;
    }
    case 17: case 18: {
        Add(line, "deadzone");
        Add(line, Pick(r, St()));
        Add(line, Pick(r, g_clean ? kZones : kNums));
        if (r.Below(2) == 0) Add(line, Pick(r, g_clean ? kOuters : kNums));
        break;
    }
    case 19: Add(line, "curve"); Add(line, Pick(r, St())); Add(line, Pick(r, g_clean ? kCurves : kNums)); break;
    case 20: Add(line, "sensitivity"); Add(line, Pick(r, St())); Add(line, Pick(r, g_clean ? kCurves : kNums)); break;
    case 21: {
        static const std::vector<std::string> kShapes = {"radial", "axial", "Axial", "square"};
        Add(line, "shape");
        Add(line, Pick(r, St()));
        Add(line, Pick(r, Okay(kShapes, 3)));
        break;
    }
    case 22: case 23: {
        static const std::vector<std::string> kLayers = {"fn", "shift", "L2", "x"};
        Add(line, "layer");
        Add(line, Pick(r, kLayers));
        Add(line, r.Below(6) == 0 && !g_clean ? "press" : "hold");
        Add(line, Pick(r, B()));
        break;
    }
    case 24: Add(line, "# a comment"); break;
    case 25: break;
    case 26: Add(line, "rumble"); Add(line, "strong"); break;
    default: Add(line, "map"); Add(line, Pick(r, B())); Add(line, Pick(r, B())); break;
    }
    if (r.Below(8) == 0 && !g_clean) {   // extra words
        Add(line, Pick(r, B()));
    }
    if (r.Below(10) == 0) {   // tabs and spaces (between words only in a clean text)
        const size_t at = r.Below(uint32_t(line.size() + 1));
        const char* gap = r.Below(2) ? "\t" : "  ";
        if (!g_clean || at == 0 || at == line.size() || line[at] == ' ') line.insert(at, gap);
    }
    if (r.Below(8) == 0 && !g_clean) {
        const size_t at = r.Below(uint32_t(line.size() + 1));
        line.insert(at, " ");
    }
    if (r.Below(10) == 0) for (char& c : line) if (r.Below(4) == 0) c = (char)std::toupper((unsigned char)c);
    return line;
}

std::string RandomText(InputRandom& r) {
    std::string t;
    const uint32_t head = g_clean ? 11 : r.Below(12);
    if (head == 0) t = "okayremap 2\n";
    else if (head == 1) t = "okayremap 1.5\n";
    else if (head == 2) t = "# a profile\n\nOKAYREMAP 1.0\n";
    else if (head == 3) t = "okayremap\n";
    else if (head == 4) t = "";
    else t = "okayremap 1\n";
    if (g_clean || r.Below(2) == 0) t += "device any\n";
    bool layered = false;
    for (uint32_t i = 0, n = r.Below(16); i < n; ++i) {
        std::string line = RandomLine(r);
        if (g_clean) {   // a clean text keeps the block's own statements above its layers
            static const std::vector<std::string> kBlockOnly = {"swap-sticks", "invert", "deadzone", "curve", "sensitivity", "shape"};
            std::string first = line.substr(0, line.find_first_of(" \t"));
            for (char& c : first) c = (char)std::tolower((unsigned char)c);
            if (first == "device") layered = false;
            if (first == "layer") layered = true;
            for (const std::string& b : kBlockOnly) if (layered && first == b) line = "off a";
        }
        t += line;
        t += r.Below(6) == 0 ? "\r\n" : "\n";
    }
    if (r.Below(4) == 0 && !t.empty()) t.pop_back();   // no line end at the end
    return t;
}

// ---- random profiles built field by field -----------------------------------------------------------------------------

float Odd(InputRandom& r) {
    const uint32_t k = r.Below(6);
    if (k == 0) return 1.0f;
    if (k == 1) return RandIn(r, 50.0f, 10000.0f);
    if (k == 2) return RandIn(r, -2.0f, 2.0f);
    if (k == 3) return (float)r.Below(2000) / 1000.0f;
    if (k == 4) return 0.0005f;
    return RandIn(r, 0.0f, 1.0f);
}
PadOutput RandOut(InputRandom& r) {
    PadOutput o;
    const uint32_t k = r.Below(4);
    if (k == 1) o = PadOutput::Key((char)(uint8_t)r.Below(256));
    if (k == 2) o = PadOutput::Mouse((int)r.Below(8) - 1);
    return o;
}
StickOutput RandStick(InputRandom& r) {
    StickOutput s;
    s.kind = (StickOutKind)r.Below(3);
    for (char& c : s.keys) c = r.Below(4) == 0 ? (char)0 : (char)(uint8_t)r.Below(256);
    s.speed = Odd(r);
    return s;
}
RemapAxisShape RandAxis(InputRandom& r) {
    RemapAxisShape a;
    a.hasInner = r.Below(3) == 0;
    a.hasOuter = r.Below(3) == 0;
    a.hasCurve = r.Below(3) == 0;
    a.hasShape = r.Below(3) == 0;
    a.inner = Odd(r);
    a.outer = Odd(r);
    a.curve = Odd(r);
    a.sensitivity = r.Below(2) == 0 ? 1.0f : Odd(r);
    a.shape = r.Below(2) == 0 ? Input::StickSettings::Shape::Radial : Input::StickSettings::Shape::Axial;
    return a;
}
PadOutC OutC(const PadOutput& o) { return PadOutC{(uint8_t)o.kind, (uint8_t)o.key, o.mouse}; }
StickOutC StickOf(const StickOutput& s) {
    StickOutC c{};
    c.kind = (uint8_t)s.kind;
    for (int k = 0; k < 4; ++k) c.keys[k] = (uint8_t)s.keys[k];
    c.speed = s.speed;
    return c;
}
AxisC AxisOf(const RemapAxisShape& a) {
    return AxisC{a.hasInner, a.hasOuter, a.hasCurve, a.hasShape, a.inner, a.outer, a.curve, a.sensitivity, (int32_t)a.shape};
}
std::string RandName(InputRandom& r) {
    static const std::vector<std::string> kOdd = {"", "Pad", " My\nPad\r ", "a b\tc", "\n", "x\ry", "fn", "  "};
    return Pick(r, kOdd);
}

int CompareWrite(InputRandom& r, int& compared) {
    int bad = 0;
    for (int i = 0; i < 4000; ++i) {
        PadRemapProfile p;
        const uint64_t h = okay_input_remap_new();
        p.name = RandName(r);
        p.game = RandName(r);
        okay_input_remap_names(h, U(p.name), p.name.size(), U(p.game), p.game.size());
        for (uint32_t k = 0, n = r.Below(4); k < n; ++k) {
            KeyboardRule rule;
            rule.from = r.Below(5) == 0 ? (char)0 : (char)(uint8_t)r.Below(256);
            rule.to = r.Below(3) == 0 ? (char)0 : (char)(uint8_t)r.Below(256);
            p.keyboard.push_back(rule);
            okay_input_remap_key(h, (uint8_t)rule.from, (uint8_t)rule.to);
        }
        for (uint32_t k = 0, n = r.Below(4); k < n; ++k) {
            PadRemapEntry e;
            e.match = (RemapMatch)r.Below(5);
            e.style = (GlyphStyle)r.Below(4);
            e.vendor = (uint16_t)r.Below(65536);
            e.product = (uint16_t)r.Below(65536);
            e.name = RandName(r);
            e.id = (uint32_t)r.Next();
            for (int b = 0; b < 17; ++b) e.target[b] = r.Below(3) == 0 ? (int)r.Below(21) - 2 : b;
            for (PadOutput& o : e.out) o = RandOut(r);
            e.swapSticks = r.Below(3) == 0;
            for (bool& v : e.invert) v = r.Below(3) == 0;
            for (RemapAxisShape& a : e.stick) a = RandAxis(r);
            for (RemapAxisShape& a : e.trigger) a = RandAxis(r);
            for (StickOutput& s : e.stickOut) s = RandStick(r);
            EntryC ec;
            std::memset(&ec, 0, sizeof ec);
            for (int b = 0; b < 17; ++b) { ec.target[b] = e.target[b]; ec.out[b] = OutC(e.out[b]); }
            ec.swapSticks = e.swapSticks;
            for (int v = 0; v < 4; ++v) ec.invert[v] = e.invert[v];
            for (int v = 0; v < 2; ++v) {
                ec.stick[v] = AxisOf(e.stick[v]);
                ec.trigger[v] = AxisOf(e.trigger[v]);
                ec.stickOut[v] = StickOf(e.stickOut[v]);
            }
            okay_input_remap_block(h, (int)e.match, (int)e.style, e.vendor, e.product, U(e.name), e.name.size(), e.id, &ec);
            for (uint32_t l = 0, nl = r.Below(11) == 0 ? 9 + r.Below(2) : r.Below(3); l < nl; ++l) {
                RemapLayer L;
                L.name = RandName(r);
                L.hold = r.Below(4) == 0 ? (int)r.Below(24) - 3 : (int)r.Below(17);
                LayerC lc;
                std::memset(&lc, 0, sizeof lc);
                lc.hold = L.hold;
                for (int b = 0; b < 17; ++b) {
                    L.set[b] = r.Below(3) == 0;
                    L.target[b] = (int)r.Below(21) - 2;
                    L.out[b] = RandOut(r);
                    lc.set[b] = L.set[b];
                    lc.target[b] = L.target[b];
                    lc.out[b] = OutC(L.out[b]);
                }
                for (int s = 0; s < 2; ++s) {
                    L.stickSet[s] = r.Below(2) == 0;
                    L.stick[s] = RandStick(r);
                    lc.stickSet[s] = L.stickSet[s];
                    lc.stick[s] = StickOf(L.stick[s]);
                }
                e.layers.push_back(L);
                okay_input_remap_layer(h, U(L.name), L.name.size(), &lc);
            }
            p.entries.push_back(e);
        }
        ++compared;
        const std::string o = BufferText([&](char* b, uint64_t n) { return okay_input_remap_write(h, (uint8_t*)b, n); });
        if (!SameTextShown(WritePadRemap(p), o, "written profile", i)) ++bad;
        okay_input_remap_free(h);
    }
    return bad;
}

const char kOthers[] = "abcdefghijklmnopqrstuvwxyz0123456789 .:-#\t\r\n";

void CompareFiles() {
    InputRandom r(0xF11Eu);
    int compared = 0, bad = 0, parsed = 0, warned = 0;
    for (int i = 0; i < 30000; ++i) {
        g_clean = r.Below(2) == 0;
        std::string t = RandomText(r);
        if (!g_clean && r.Below(3) == 0) t = DamagedText(r, t, kOthers, sizeof kOthers - 1, true);
        ++compared;
        const std::string c = ParsedC(t);
        const std::string o = BufferText([&](char* b, uint64_t n) { return okay_input_remap_parse(U(t), t.size(), (uint8_t*)b, n); });
        if (c.compare(0, 3, "ok\n") == 0) ++parsed;
        if (c.compare(0, 3, "ok\n") == 0 && c.find("\nwarnings:\nline") != std::string::npos) ++warned;
        if (!SameTextShown(c, o, "profile", i)) ++bad;
        // A written profile reads back to the same profile.
        if (c.compare(0, 3, "ok\n") == 0 && i % 4 == 0) {
            const std::string w = c.substr(c.find("written:\n") + 9);
            ++compared;
            if (!SameTextShown(ParsedC(w), BufferText([&](char* b, uint64_t n) { return okay_input_remap_parse(U(w), w.size(), (uint8_t*)b, n); }),
                               "profile read again", i)) ++bad;
        }
    }
    bad += CompareWrite(r, compared);
    ReportCount("profiles", compared, bad);
    std::printf("texts read: %d (with warnings: %d), refused: %d\n", parsed, warned, 30000 - parsed);
}

void Timing() {
    if (!TimingWanted()) return;
    InputRandom r(0x71u);
    std::vector<std::string> texts;
    for (int i = 0; i < 500; ++i) texts.push_back(RandomText(r));
    PadRemapProfile p;
    const double c = BestSeconds([&]() { for (const std::string& t : texts) p.name = ParsedC(t); });
    std::vector<uint8_t> buf(1 << 16);
    const double o = BestSeconds([&]() { for (const std::string& t : texts) okay_input_remap_parse(U(t), t.size(), buf.data(), buf.size()); });
    TimingLine("remap file", c, o, double(texts.size()), "text");
}

}  // namespace

int main() {
    CompareFiles();
    Timing();
    std::printf(DifferTotal() == 0 ? "identical\n" : "DIFFERENT\n");
    return 0;
}
