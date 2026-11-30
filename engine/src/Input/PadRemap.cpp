// OkayInput: controller remapping profiles (okay/Input/PadRemap.hpp). Our own code, written from the file description in
// that header and Input's stick model; no other project's remapping format or code.
#include "okay/Input/PadRemap.hpp"
#include "okay/Core/StringUtil.hpp"
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace okay {

// ---- Matching --------------------------------------------------------------------------------------------------------

namespace {

const char* StyleKey(GlyphStyle s) {
    switch (s) {
        case GlyphStyle::Xbox: return "xbox";
        case GlyphStyle::PlayStation: return "playstation";
        case GlyphStyle::Nintendo: return "nintendo";
        default: return "generic";
    }
}

bool StyleFromKey(const std::string& k, GlyphStyle& out) {
    const std::string l = str::LowerAscii(k);
    if (l == "xbox") { out = GlyphStyle::Xbox; return true; }
    if (l == "playstation" || l == "ps") { out = GlyphStyle::PlayStation; return true; }
    if (l == "nintendo" || l == "switch") { out = GlyphStyle::Nintendo; return true; }
    if (l == "generic") { out = GlyphStyle::Generic; return true; }
    return false;
}

bool ContainsNoCase(const std::string& hay, const std::string& needle) {
    if (needle.empty()) return false;
    return str::LowerAscii(hay).find(str::LowerAscii(needle)) != std::string::npos;
}

} // namespace

bool PadRemapEntry::Matches(const DeviceIdentity& d) const {
    if (d.kind != DeviceKind::Gamepad) return false;
    switch (match) {
        case RemapMatch::Any: return true;
        case RemapMatch::Type: return d.style == style;
        case RemapMatch::Usb: return d.vendor == vendor && d.product == product && (vendor != 0 || product != 0);
        case RemapMatch::Name: return ContainsNoCase(d.name, name) || ContainsNoCase(d.hostName, name);
        case RemapMatch::Id: return d.stableId == id && id != 0;
    }
    return false;
}

int PadRemapEntry::Specificity() const {
    switch (match) {
        case RemapMatch::Id: return 4;
        case RemapMatch::Usb: return 3;
        case RemapMatch::Name: return 2;
        case RemapMatch::Type: return 1;
        default: return 0;
    }
}

std::string PadRemapEntry::DeviceLine() const {
    char b[64];
    switch (match) {
        case RemapMatch::Type: return std::string("device type ") + StyleKey(style);
        case RemapMatch::Usb: std::snprintf(b, sizeof b, "device usb %04x:%04x", vendor, product); return b;
        case RemapMatch::Name: return "device name " + name;
        case RemapMatch::Id: std::snprintf(b, sizeof b, "device id %08x", (unsigned)id); return b;
        default: return "device any";
    }
}

const PadRemapEntry* PadRemapProfile::Find(const DeviceIdentity& d) const {
    const PadRemapEntry* best = nullptr;
    for (const PadRemapEntry& e : entries)
        if (e.Matches(d) && (!best || e.Specificity() > best->Specificity())) best = &e;
    return best;
}

// ---- Reading and writing ---------------------------------------------------------------------------------------------

namespace {

/// A plain decimal number ("0.15", "-2", "1."), no exponent, independent of the C locale.
bool ParseDecimal(const std::string& s, float& out) {
    std::size_t i = 0;
    bool neg = false;
    if (i < s.size() && (s[i] == '-' || s[i] == '+')) { neg = s[i] == '-'; ++i; }
    double v = 0.0, scale = 1.0;
    bool digits = false, dot = false;
    for (; i < s.size(); ++i) {
        const char c = s[i];
        if (c >= '0' && c <= '9') {
            digits = true;
            if (dot) { scale /= 10.0; v += (c - '0') * scale; }
            else { v = v * 10.0 + (c - '0'); if (v > 1e6) return false; }
        } else if (c == '.' && !dot) dot = true;
        else return false;
    }
    if (!digits) return false;
    out = (float)(neg ? -v : v);
    return true;
}

std::string Decimal(float v) {
    const long long m = (long long)std::llround((double)v * 1000.0);
    const long long a = m < 0 ? -m : m;
    std::string s = (m < 0 ? "-" : "") + std::to_string(a / 1000);
    long long frac = a % 1000;
    if (frac) {
        char b[8];
        std::snprintf(b, sizeof b, "%03lld", frac);
        std::string f = b;
        while (!f.empty() && f.back() == '0') f.pop_back();
        s += "." + f;
    }
    return s;
}

std::vector<std::string> Words(const std::string& line) {
    std::vector<std::string> w;
    std::string cur;
    for (char c : line) {
        if (c == ' ' || c == '\t') { if (!cur.empty()) { w.push_back(cur); cur.clear(); } }
        else cur += c;
    }
    if (!cur.empty()) w.push_back(cur);
    return w;
}

/// left / right / lt / rt -> the shape it names (stick or trigger), or null.
RemapAxisShape* AxisOf(PadRemapEntry& e, const std::string& word, bool& isStick) {
    const std::string l = str::LowerAscii(word);
    isStick = l == "left" || l == "right";
    if (l == "left") return &e.stick[0];
    if (l == "right") return &e.stick[1];
    if (l == "lt") return &e.trigger[0];
    if (l == "rt") return &e.trigger[1];
    return nullptr;
}

int InvertIndex(const std::string& w) {
    const std::string l = str::LowerAscii(w);
    if (l == "lx") return 0;
    if (l == "ly") return 1;
    if (l == "rx") return 2;
    if (l == "ry") return 3;
    return -1;
}

} // namespace

bool ParsePadRemap(const std::string& text, PadRemapProfile& out, std::string* error, std::vector<std::string>* warnings) {
    PadRemapProfile p;
    std::istringstream in(text);
    std::string line;
    int ln = 0;
    bool header = false;
    PadRemapEntry* cur = nullptr;
    auto fail = [&](const std::string& why) {
        if (error) *error = "line " + std::to_string(ln) + ": " + why;
        return false;
    };
    auto warn = [&](const std::string& why) { if (warnings) warnings->push_back("line " + std::to_string(ln) + ": " + why); };
    while (std::getline(in, line)) {
        ++ln;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::string t = str::Trim(line);
        if (t.empty() || t[0] == '#') continue;
        const std::vector<std::string> w = Words(t);
        const std::string kw = str::LowerAscii(w[0]);
        if (!header) {
            float ver = 0;
            if (w.size() != 2 || kw != "okayremap" || !ParseDecimal(w[1], ver) || ver < 1 || ver != std::floor(ver))
                return fail("not a remapping profile (first line must be \"okayremap 1\")");
            if (ver > padremap::kVersion) return fail("made by a newer version (" + w[1] + ") than this build reads");
            header = true;
            continue;
        }
        auto rest = [&]() { return str::Trim(t.substr(w[0].size())); };
        if (kw == "name") { p.name = rest(); continue; }
        if (kw == "game") { p.game = rest(); continue; }
        if (kw == "device") {
            if (p.entries.size() >= padremap::kMaxEntries) return fail("too many device blocks");
            PadRemapEntry e;
            e.line = ln;
            if (w.size() < 2) return fail("device needs: any, type, usb, name or id");
            const std::string how = str::LowerAscii(w[1]);
            if (how == "any" && w.size() == 2) e.match = RemapMatch::Any;
            else if (how == "type" && w.size() == 3) {
                e.match = RemapMatch::Type;
                if (!StyleFromKey(w[2], e.style)) return fail("unknown type \"" + w[2] + "\" (xbox, playstation, nintendo, generic)");
            } else if (how == "usb" && w.size() == 3) {
                e.match = RemapMatch::Usb;
                const std::string& id = w[2];
                const std::size_t colon = id.find(':');
                if (colon != 4 || id.size() != 9) return fail("usb id must look like 054c:0ce6");
                unsigned v = 0, pr = 0;
                for (int i = 0; i < 9; ++i) {
                    if (i == 4) continue;
                    const int d = str::HexDigitValue(id[(std::size_t)i]);
                    if (d < 0) return fail("usb id must look like 054c:0ce6");
                    if (i < 4) v = v * 16 + (unsigned)d; else pr = pr * 16 + (unsigned)d;
                }
                e.vendor = (std::uint16_t)v; e.product = (std::uint16_t)pr;
            } else if (how == "name" && w.size() >= 3) {
                e.match = RemapMatch::Name;
                e.name = str::Trim(t.substr(t.find(w[1]) + w[1].size()));
            } else if (how == "id" && w.size() == 3) {
                e.match = RemapMatch::Id;
                if (w[2].empty() || w[2].size() > 8) return fail("id must be up to 8 hex digits");
                std::uint32_t v = 0;
                for (char c : w[2]) { const int d = str::HexDigitValue(c); if (d < 0) return fail("id must be hex"); v = v * 16 + (std::uint32_t)d; }
                if (v == 0) return fail("id 0 matches nothing");
                e.id = v;
            } else return fail("device needs: any, type <t>, usb <vvvv:pppp>, name <text> or id <hex>");
            p.entries.push_back(e);
            cur = &p.entries.back();
            continue;
        }
        const bool known = kw == "map" || kw == "swap" || kw == "off" || kw == "swap-sticks" || kw == "invert" || kw == "deadzone" ||
                           kw == "curve" || kw == "sensitivity" || kw == "shape";
        if (!known) { warn("skipped unknown statement \"" + w[0] + "\""); continue; }
        if (!cur) return fail("\"" + w[0] + "\" before any device line");
        if (kw == "map" || kw == "swap") {
            if (w.size() != 3) return fail(kw + " needs two buttons");
            const int a = Input::GamepadButtonFromName(w[1]), b = Input::GamepadButtonFromName(w[2]);
            if (a < 0) return fail("unknown button \"" + w[1] + "\"");
            if (b < 0) return fail("unknown button \"" + w[2] + "\"");
            if (kw == "map") cur->target[a] = b;
            else { cur->target[a] = b; cur->target[b] = a; }
        } else if (kw == "off") {
            if (w.size() != 2) return fail("off needs one button");
            const int a = Input::GamepadButtonFromName(w[1]);
            if (a < 0) return fail("unknown button \"" + w[1] + "\"");
            cur->target[a] = -1;
        } else if (kw == "swap-sticks") {
            if (w.size() != 1) return fail("swap-sticks takes nothing");
            cur->swapSticks = true;
        } else if (kw == "invert") {
            if (w.size() != 2 || InvertIndex(w[1]) < 0) return fail("invert needs lx, ly, rx or ry");
            cur->invert[InvertIndex(w[1])] = true;
        } else {
            bool isStick = false;
            RemapAxisShape* s = w.size() >= 2 ? AxisOf(*cur, w[1], isStick) : nullptr;
            if (!s) return fail(kw + " needs left, right, lt or rt");
            if (kw == "shape") {
                if (!isStick || w.size() != 3) return fail("shape needs left or right, then radial or axial");
                const std::string v = str::LowerAscii(w[2]);
                if (v == "radial") s->shape = Input::StickSettings::Shape::Radial;
                else if (v == "axial") s->shape = Input::StickSettings::Shape::Axial;
                else return fail("shape is radial or axial");
                s->hasShape = true;
                continue;
            }
            float a = 0, b = 0;
            if (kw == "deadzone") {
                if (w.size() != 3 && w.size() != 4) return fail("deadzone needs an inner value and maybe an outer one");
                if (!ParseDecimal(w[2], a) || a < 0.0f || a > 0.95f) return fail("deadzone inner must be 0 to 0.95");
                s->inner = a; s->hasInner = true;
                if (w.size() == 4) {
                    if (!ParseDecimal(w[3], b) || b <= a || b > 1.0f) return fail("deadzone outer must be above inner and at most 1");
                    s->outer = b; s->hasOuter = true;
                }
            } else if (kw == "curve") {
                if (w.size() != 3 || !ParseDecimal(w[2], a) || a < 0.2f || a > 5.0f) return fail("curve must be 0.2 to 5");
                s->curve = a; s->hasCurve = true;
            } else {   // sensitivity
                if (w.size() != 3 || !ParseDecimal(w[2], a) || a < 0.1f || a > 5.0f) return fail("sensitivity must be 0.1 to 5");
                s->sensitivity = a;
            }
        }
    }
    if (!header) return fail("empty file");
    out = std::move(p);
    return true;
}

std::string WritePadRemap(const PadRemapProfile& p) {
    std::string o = "okayremap 1\n";
    auto oneLine = [](const std::string& s) { std::string r; for (char c : s) r += (c == '\n' || c == '\r') ? ' ' : c; return str::Trim(r); };
    if (!p.name.empty()) o += "name " + oneLine(p.name) + "\n";
    if (!p.game.empty()) o += "game " + oneLine(p.game) + "\n";
    static const char* kAxis[2] = {"left", "right"};
    static const char* kTrig[2] = {"lt", "rt"};
    static const char* kInv[4] = {"lx", "ly", "rx", "ry"};
    for (const PadRemapEntry& e : p.entries) {
        PadRemapEntry safe = e;
        if (safe.match == RemapMatch::Name) safe.name = oneLine(safe.name);
        o += "\n" + safe.DeviceLine() + "\n";
        for (int b = 0; b < Input::PadButtonCount; ++b) {
            if (e.target[b] == b) continue;
            if (e.target[b] < 0 || e.target[b] >= Input::PadButtonCount) o += "off " + Input::GamepadButtonKey(b) + "\n";
            else o += "map " + Input::GamepadButtonKey(b) + " " + Input::GamepadButtonKey(e.target[b]) + "\n";
        }
        if (e.swapSticks) o += "swap-sticks\n";
        for (int i = 0; i < 4; ++i) if (e.invert[i]) o += std::string("invert ") + kInv[i] + "\n";
        auto shape = [&](const RemapAxisShape& s, const char* nm, bool stick) {
            if (s.hasInner) o += std::string("deadzone ") + nm + " " + Decimal(s.inner) + (s.hasOuter ? " " + Decimal(s.outer) : "") + "\n";
            else if (s.hasOuter) o += std::string("deadzone ") + nm + " 0 " + Decimal(s.outer) + "\n";
            if (s.hasCurve) o += std::string("curve ") + nm + " " + Decimal(s.curve) + "\n";
            if (s.sensitivity != 1.0f) o += std::string("sensitivity ") + nm + " " + Decimal(s.sensitivity) + "\n";
            if (stick && s.hasShape) o += std::string("shape ") + nm + (s.shape == Input::StickSettings::Shape::Axial ? " axial\n" : " radial\n");
        };
        for (int i = 0; i < 2; ++i) shape(e.stick[i], kAxis[i], true);
        for (int i = 0; i < 2; ++i) shape(e.trigger[i], kTrig[i], false);
    }
    return o;
}

// ---- Applying --------------------------------------------------------------------------------------------------------

PadRawFrame RemapControls(const PadRemapEntry& e, const PadRawFrame& raw) {
    PadRawFrame o;
    // Buttons. The physical state of every button first (triggers count as pressed past half), then each goes where the
    // block sends it.
    bool down[Input::PadButtonCount] = {};
    for (int b = 0; b < Input::PadButtonCount; ++b) down[b] = ((raw.mask >> b) & 1u) != 0;
    down[Input::PadLT] = raw.lt > 0.5f;
    down[Input::PadRT] = raw.rt > 0.5f;
    o.lt = e.target[Input::PadLT] == Input::PadLT ? raw.lt : 0.0f;   // a trigger moved elsewhere no longer pulls
    o.rt = e.target[Input::PadRT] == Input::PadRT ? raw.rt : 0.0f;
    for (int b = 0; b < Input::PadButtonCount; ++b) {
        const int t = e.target[b];
        if (!down[b] || t < 0 || t >= Input::PadButtonCount) continue;
        if (t == Input::PadLT) { if (b != Input::PadLT) o.lt = 1.0f; }
        else if (t == Input::PadRT) { if (b != Input::PadRT) o.rt = 1.0f; }
        else o.mask |= 1u << t;
    }
    // Sticks.
    o.left = e.swapSticks ? raw.right : raw.left;
    o.right = e.swapSticks ? raw.left : raw.right;
    if (e.invert[0]) o.left.x = -o.left.x;
    if (e.invert[1]) o.left.y = -o.left.y;
    if (e.invert[2]) o.right.x = -o.right.x;
    if (e.invert[3]) o.right.y = -o.right.y;
    return o;
}

namespace {

Input::StickSettings StickWith(Input::StickSettings s, const RemapAxisShape& r) {
    if (r.hasInner) s.deadZone = r.inner;
    if (r.hasOuter) s.outerZone = r.outer;
    if (r.hasCurve) s.curve = r.curve;
    if (r.hasShape) s.shape = r.shape;
    return s;
}

Vec2 Sensitive(Vec2 v, float k, Input::StickSettings::Shape shape) {
    if (k == 1.0f) return v;
    v.x *= k; v.y *= k;
    if (shape == Input::StickSettings::Shape::Axial) {
        v.x = v.x > 1.0f ? 1.0f : v.x < -1.0f ? -1.0f : v.x;
        v.y = v.y > 1.0f ? 1.0f : v.y < -1.0f ? -1.0f : v.y;
    } else {
        const float len = std::sqrt(v.x * v.x + v.y * v.y);
        if (len > 1.0f) { v.x /= len; v.y /= len; }
    }
    return v;
}

float TriggerWith(float raw, Input::TriggerSettings s, const RemapAxisShape& r) {
    if (r.hasOuter && r.outer > 0.0f) raw = raw / r.outer;
    raw = raw < 0.0f ? 0.0f : raw > 1.0f ? 1.0f : raw;
    if (r.hasInner) s.deadZone = r.inner;
    if (r.hasCurve) s.curve = r.curve;
    float v = Input::ProcessTrigger(raw, s) * r.sensitivity;
    return v > 1.0f ? 1.0f : v;
}

} // namespace

PadFedFrame ProcessRemapped(const PadRemapEntry& e, const Input::PadSettings& player, const PadRawFrame& raw) {
    const PadRawFrame m = RemapControls(e, raw);
    PadFedFrame f;
    const Input::StickSettings ls = StickWith(player.left, e.stick[0]), rs = StickWith(player.right, e.stick[1]);
    f.left = Sensitive(Input::ProcessStick(m.left, ls), e.stick[0].sensitivity, ls.shape);
    f.right = Sensitive(Input::ProcessStick(m.right, rs), e.stick[1].sensitivity, rs.shape);
    f.lt = TriggerWith(m.lt, player.triggers, e.trigger[0]);
    f.rt = TriggerWith(m.rt, player.triggers, e.trigger[1]);
    f.mask = m.mask & ~((1u << Input::PadLT) | (1u << Input::PadRT));
    if (f.lt >= player.triggers.threshold && f.lt > 0.0f) f.mask |= 1u << Input::PadLT;   // the rule Input::FeedGamepadRaw uses
    if (f.rt >= player.triggers.threshold && f.rt > 0.0f) f.mask |= 1u << Input::PadRT;
    return f;
}

// ---- The active profiles ---------------------------------------------------------------------------------------------

namespace {
struct Layers { PadRemapProfile p[2]; bool on[2] = {false, false}; };
Layers& L() { static Layers l; return l; }
} // namespace

void PadRemaps::Set(Layer layer, const PadRemapProfile& p) { L().p[layer] = p; L().on[layer] = true; }
void PadRemaps::Clear(Layer layer) { L().p[layer] = PadRemapProfile(); L().on[layer] = false; }
void PadRemaps::Reset() { Clear(Game); Clear(User); }
const PadRemapProfile* PadRemaps::Get(Layer layer) { return L().on[layer] ? &L().p[layer] : nullptr; }
bool PadRemaps::Any() { return (L().on[0] && !L().p[0].entries.empty()) || (L().on[1] && !L().p[1].entries.empty()); }

bool PadRemaps::LoadFile(Layer layer, const std::string& path, std::string* error, std::vector<std::string>* warnings) {
    std::ifstream f(path, std::ios::binary);
    if (!f) { if (error) *error = "cannot open " + path; return false; }
    std::ostringstream ss;
    ss << f.rdbuf();
    const std::string text = ss.str();
    if (text.size() > 1024 * 1024) { if (error) *error = path + " is too large for a remapping profile"; return false; }
    PadRemapProfile p;
    std::string err;
    if (!ParsePadRemap(text, p, &err, warnings)) { if (error) *error = path + ": " + err; return false; }
    Set(layer, p);
    return true;
}

bool PadRemaps::SaveFile(Layer layer, const std::string& path, std::string* error) {
    const PadRemapProfile* p = Get(layer);
    const std::string text = WritePadRemap(p ? *p : PadRemapProfile());
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f) { if (error) *error = "cannot write " + path; return false; }
    f.write(text.data(), (std::streamsize)text.size());
    if (!f) { if (error) *error = "cannot write " + path; return false; }
    return true;
}

const PadRemapEntry* PadRemaps::ForDevice(const DeviceIdentity& d) {
    for (int layer : {User, Game})
        if (L().on[layer])
            if (const PadRemapEntry* e = L().p[layer].Find(d)) return e;
    return nullptr;
}

const PadRemapEntry* PadRemaps::For(int slot) {
    if (!Any()) return nullptr;   // the usual case: one check, nothing looked up
    const DeviceIdentity* d = DeviceRegistry::Gamepad(slot);
    return d ? ForDevice(*d) : nullptr;
}

} // namespace okay
