// OkayInput: controller remapping profiles (okay/Input/PadRemap.hpp). Our own code, written from the file description in
// that header and Input's stick model; no other project's remapping format or code.
#include "okay/Input/PadRemap.hpp"
#include "okay/Input/InputHost.hpp"   // the per-user folder comes from the host's storage (stage 4)
#include "okay/Core/StringUtil.hpp"
#include <cmath>
#include <cstdio>
#include <cstring>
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

bool PadRemapEntry::HasOutputs() const {
    if (!layers.empty()) return true;
    for (const PadOutput& o : out) if (o.Any()) return true;
    return stickOut[0].kind != StickOutKind::Pad || stickOut[1].kind != StickOutKind::Pad;
}

bool PadRemapEntry::SameDevice(const PadRemapEntry& o) const {
    if (match != o.match) return false;
    switch (match) {
        case RemapMatch::Type: return style == o.style;
        case RemapMatch::Usb: return vendor == o.vendor && product == o.product;
        case RemapMatch::Name: return str::LowerAscii(name) == str::LowerAscii(o.name);
        case RemapMatch::Id: return id == o.id;
        default: return true;
    }
}

int MouseButtonFromName(const std::string& name) {
    static const char* kNames[] = {"left", "right", "middle", "back", "forward"};
    const std::string l = str::LowerAscii(name);
    for (int i = 0; i < 5; ++i) if (l == kNames[i]) return i;
    return -1;
}

const char* MouseButtonName(int b) {
    static const char* kNames[] = {"left", "right", "middle", "back", "forward"};
    return b >= 0 && b < 5 ? kNames[b] : "left";
}

std::string KeyToken(char key) {
    if (key == 0) return "";
    const std::string n = Input::KeyName(key);
    if (n.size() == 1) return std::string(1, (char)(key >= 'A' && key <= 'Z' ? key - 'A' + 'a' : key));
    std::string t;
    for (char c : n) if (c != ' ') t += (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
    return t;
}

std::string padremap::SharedUserFile() {
    return okayinput::GetStorage().UserConfigFile(kUserFile);   // the engine: Paths::ConfigDirFor(..., "OkaySpace") joined with it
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

/// The words of a line, split at spaces and tabs.
std::vector<std::string> Words(std::string line) {
    for (char& c : line) if (c == '\t') c = ' ';
    return str::SplitTrimmed(line, ' ');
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

// ---- App lines (stage 8) ---------------------------------------------------------------------------------------------

namespace {

/// Splits an app line into words; a word in double quotes may hold spaces (and has no quote inside).
bool AppWords(const std::string& t, std::vector<std::string>& out, std::string& why) {
    out.clear();
    std::size_t i = 0;
    while (i < t.size()) {
        while (i < t.size() && (t[i] == ' ' || t[i] == '\t')) ++i;
        if (i >= t.size()) break;
        std::string w;
        if (t[i] == '"') {
            const std::size_t end = t.find('"', i + 1);
            if (end == std::string::npos) { why = "app: a quote is not closed"; return false; }
            w = t.substr(i + 1, end - i - 1);
            i = end + 1;
            if (i < t.size() && t[i] != ' ' && t[i] != '\t') { why = "app: put a space after the closing quote"; return false; }
        } else {
            while (i < t.size() && t[i] != ' ' && t[i] != '\t') {
                if (t[i] == '"') { why = "app: a quote inside a word (quote the whole value)"; return false; }
                w += t[i++];
            }
        }
        out.push_back(w);
    }
    return true;
}

std::string QuoteIfNeeded(const std::string& v) {
    if (!v.empty() && v.find(' ') == std::string::npos && v.find('\t') == std::string::npos) return v;
    return "\"" + v + "\"";
}

bool HasLiteral(const std::string& pattern) {
    for (char c : pattern) if (c != '*' && c != '?') return true;
    return false;
}

} // namespace

std::string AppRuleLine(const AppRule& r) {
    switch (r.kind) {
        case AppRule::Kind::Default: return "app default";
        case AppRule::Kind::Title: return "app title " + QuoteIfNeeded(r.value);
        default: break;
    }
    std::string line = std::string(r.kind == AppRule::Kind::Exe ? "app exe " : "app path ") + QuoteIfNeeded(r.value);
    if (!r.title.empty()) line += " title " + QuoteIfNeeded(r.title);
    return line;
}

bool ValidAppRule(const AppRule& r, std::string* error) {
    auto no = [&](const std::string& why) { if (error) *error = "app: " + why; return false; };
    auto text = [&](const std::string& v, const char* what, std::size_t max, const char* banned) {
        if (v.empty()) return no(std::string(what) + " is empty");
        if (v.size() > max) return no(std::string(what) + " is too long (at most " + std::to_string(max) + " bytes)");
        for (char c : v) {
            if ((unsigned char)c < 0x20 || c == 0x7f) return no(std::string(what) + " has a control character");
            if (c == '"') return no(std::string(what) + " has a double quote");
            if (std::strchr(banned, c)) return no(std::string(what) + " cannot hold '" + std::string(1, c) + "'");
        }
        if (!HasLiteral(v)) return no(std::string(what) + " is only wildcards (use \"app default\" for every app)");
        if (v.front() == ' ' || v.back() == ' ') return no(std::string(what) + " starts or ends with a space");
        return true;
    };
    switch (r.kind) {
        case AppRule::Kind::Default:
            if (!r.value.empty() || !r.title.empty()) return no("default takes nothing");
            return true;
        case AppRule::Kind::Title:
            if (!r.title.empty()) return no("a title rule has one pattern");
            return text(r.value, "the title", padremap::kMaxTitle, "");
        case AppRule::Kind::Exe:
            if (!text(r.value, "the file name", padremap::kMaxExeName, "\\/:<>|")) return false;
            break;
        case AppRule::Kind::Path:
            if (!text(r.value, "the path", padremap::kMaxPath, "<>|")) return false;
            if (r.value.find('\\') == std::string::npos && r.value.find('/') == std::string::npos)
                return no("a path needs its folder (use \"app exe\" for a file name alone)");
            break;
    }
    if (!r.title.empty() && !text(r.title, "the title", padremap::kMaxTitle, "")) return false;
    return true;
}

bool ParsePadRemap(const std::string& text, PadRemapProfile& out, std::string* error, std::vector<std::string>* warnings) {
    PadRemapProfile p;
    std::istringstream in(text);
    std::string line;
    int ln = 0;
    bool header = false;
    PadRemapEntry* cur = nullptr;
    RemapLayer* layer = nullptr;   // the layer the lines go to, or null for the block itself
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
        if (kw == "keyboard-map" || kw == "keyboard-block") {   // stage 6: the whole profile's real keyboard keys
            const bool isMap = kw == "keyboard-map";
            if (w.size() != (isMap ? 3u : 2u)) return fail(isMap ? "keyboard-map needs two keys: <from> <to>" : "keyboard-block needs one key");
            KeyboardRule r;
            for (std::size_t i = 1; i < w.size(); ++i) {
                if (!Input::IsKnownKeyName(w[i])) return fail("unknown key \"" + w[i] + "\"");
                const char k = Input::KeyFromName(w[i]);
                if (k == 0) return fail("unknown key \"" + w[i] + "\"");
                (i == 1 ? r.from : r.to) = k;
            }
            if (r.from == Input::KeyPause) return fail("Pause is part of the panic hotkey Ctrl+Alt+Pause and cannot be remapped or blocked");
            if (isMap && r.from == r.to) return fail("keyboard-map to the same key does nothing");
            for (const KeyboardRule& o : p.keyboard)
                if (o.from == r.from) return fail("the key \"" + w[1] + "\" already has a keyboard line");
            if (p.keyboard.size() >= padremap::kMaxKeyboardRules) return fail("too many keyboard lines (at most 64)");
            p.keyboard.push_back(r);
            continue;
        }
        if (kw == "app") {   // stage 8: the apps this profile is for (OkayInput.exe)
            std::vector<std::string> a;
            std::string why;
            if (!AppWords(t, a, why)) return fail(why);
            AppRule r;
            const std::string how = a.size() >= 2 ? str::LowerAscii(a[1]) : std::string();
            if (how == "default" && a.size() == 2) r.kind = AppRule::Kind::Default;
            else if ((how == "exe" || how == "path") && (a.size() == 3 || (a.size() == 5 && str::LowerAscii(a[3]) == "title"))) {
                r.kind = how == "exe" ? AppRule::Kind::Exe : AppRule::Kind::Path;
                r.value = a[2];
                if (a.size() == 5) r.title = a[4];
                if (a.size() == 5 && r.title.empty()) return fail("app: an empty title matches nothing (leave \"title\" out)");
            } else if (how == "title" && a.size() == 3) {
                r.kind = AppRule::Kind::Title;
                r.value = a[2];
            } else return fail("app needs: default, exe <file name> [title <pattern>], path <pattern> [title <pattern>] or title <pattern>");
            if (!ValidAppRule(r, &why)) return fail(why);
            for (const AppRule& o : p.apps)
                if (o == r) return fail("the same app line is there twice");
            if (p.apps.size() >= padremap::kMaxAppRules) return fail("too many app lines (at most 32)");
            p.apps.push_back(r);
            continue;
        }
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
            layer = nullptr;
            continue;
        }
        const bool known = kw == "map" || kw == "swap" || kw == "off" || kw == "swap-sticks" || kw == "invert" || kw == "deadzone" ||
                           kw == "curve" || kw == "sensitivity" || kw == "shape" || kw == "key" || kw == "mouse" || kw == "stick-keys" ||
                           kw == "stick-mouse" || kw == "stick-pad" || kw == "layer";
        if (!known) { warn("skipped unknown statement \"" + w[0] + "\""); continue; }
        if (!cur) return fail("\"" + w[0] + "\" before any device line");
        // What a button does, in the layer being read or in the block itself.
        auto setButton = [&](int b, int target, const PadOutput& o) {
            if (layer) { layer->set[b] = true; layer->target[b] = o.Any() ? b : target; layer->out[b] = o; }
            else { cur->target[b] = o.Any() ? b : target; cur->out[b] = o; }
        };
        auto setStick = [&](int st, const StickOutput& o) {
            if (layer) { layer->stickSet[st] = true; layer->stick[st] = o; }
            else cur->stickOut[st] = o;
        };
        auto stickIndex = [](const std::string& word) { const std::string l = str::LowerAscii(word); return l == "left" ? 0 : l == "right" ? 1 : -1; };
        auto keyOf = [](const std::string& name, char& k) { if (name.empty() || !Input::IsKnownKeyName(name)) return false; k = Input::KeyFromName(name); return k != 0; };
        if (kw == "layer") {
            if (w.size() != 4 || str::LowerAscii(w[2]) != "hold") return fail("layer needs: layer <name> hold <button>");
            const int h = Input::GamepadButtonFromName(w[3]);
            if (h < 0) return fail("unknown button \"" + w[3] + "\"");
            if ((int)cur->layers.size() >= padremap::kMaxLayers) return fail("too many layers (at most 8 in a block)");
            RemapLayer L;
            L.name = w[1];
            L.hold = h;
            cur->layers.push_back(L);
            layer = &cur->layers.back();
            continue;
        }
        if (layer && (kw == "swap-sticks" || kw == "invert" || kw == "deadzone" || kw == "curve" || kw == "sensitivity" || kw == "shape"))
            return fail(kw + " belongs to the block, not to a layer (put it above the first layer line)");
        if (kw == "map" || kw == "swap") {
            if (w.size() != 3) return fail(kw + " needs two buttons");
            const int a = Input::GamepadButtonFromName(w[1]), b = Input::GamepadButtonFromName(w[2]);
            if (a < 0) return fail("unknown button \"" + w[1] + "\"");
            if (b < 0) return fail("unknown button \"" + w[2] + "\"");
            if (kw == "map") setButton(a, b, PadOutput());
            else { setButton(a, b, PadOutput()); setButton(b, a, PadOutput()); }
        } else if (kw == "off") {
            if (w.size() != 2) return fail("off needs one button");
            const int a = Input::GamepadButtonFromName(w[1]);
            if (a < 0) return fail("unknown button \"" + w[1] + "\"");
            setButton(a, -1, PadOutput());
        } else if (kw == "key") {
            if (w.size() < 3) return fail("key needs a button and a key name");
            const int a = Input::GamepadButtonFromName(w[1]);
            if (a < 0) return fail("unknown button \"" + w[1] + "\"");
            std::string r = str::Trim(t.substr(w[0].size()));
            r = str::Trim(r.substr(w[1].size()));
            char k = 0;
            if (!keyOf(r, k)) return fail("unknown key \"" + r + "\"");
            setButton(a, a, PadOutput::Key(k));
        } else if (kw == "mouse") {
            if (w.size() != 3) return fail("mouse needs a button and left, right, middle, back or forward");
            const int a = Input::GamepadButtonFromName(w[1]);
            if (a < 0) return fail("unknown button \"" + w[1] + "\"");
            const int m = MouseButtonFromName(w[2]);
            if (m < 0) return fail("mouse button is left, right, middle, back or forward");
            setButton(a, a, PadOutput::Mouse(m));
        } else if (kw == "stick-keys") {
            if (w.size() != 6 || stickIndex(w[1]) < 0) return fail("stick-keys needs left or right, then four keys (up left down right)");
            StickOutput o;
            o.kind = StickOutKind::Keys;
            for (int i = 0; i < 4; ++i) if (!keyOf(w[(size_t)i + 2], o.keys[i])) return fail("unknown key \"" + w[(size_t)i + 2] + "\"");
            setStick(stickIndex(w[1]), o);
        } else if (kw == "stick-mouse") {
            float v = 0;
            if (w.size() != 3 || stickIndex(w[1]) < 0) return fail("stick-mouse needs left or right, then pixels per second");
            if (!ParseDecimal(w[2], v) || v < 50.0f || v > 10000.0f) return fail("stick-mouse speed must be 50 to 10000");
            StickOutput o;
            o.kind = StickOutKind::Mouse;
            o.speed = v;
            setStick(stickIndex(w[1]), o);
        } else if (kw == "stick-pad") {
            if (w.size() != 2 || stickIndex(w[1]) < 0) return fail("stick-pad needs left or right");
            setStick(stickIndex(w[1]), StickOutput());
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
    for (const KeyboardRule& r : p.keyboard) {
        if (r.from == 0) continue;
        if (r.to) o += "keyboard-map " + KeyToken(r.from) + " " + KeyToken(r.to) + "\n";
        else o += "keyboard-block " + KeyToken(r.from) + "\n";
    }
    for (const AppRule& r : p.apps)
        if (ValidAppRule(r)) o += AppRuleLine(r) + "\n";
    static const char* kAxis[2] = {"left", "right"};
    static const char* kTrig[2] = {"lt", "rt"};
    static const char* kInv[4] = {"lx", "ly", "rx", "ry"};
    for (const PadRemapEntry& e : p.entries) {
        PadRemapEntry safe = e;
        if (safe.match == RemapMatch::Name) safe.name = oneLine(safe.name);
        o += "\n" + safe.DeviceLine() + "\n";
        auto output = [&](int b, const PadOutput& out) {
            if (out.kind == PadOutKind::Key) o += "key " + Input::GamepadButtonKey(b) + " " + KeyToken(out.key) + "\n";
            else o += "mouse " + Input::GamepadButtonKey(b) + " " + MouseButtonName(out.mouse) + "\n";
        };
        auto button = [&](int b, int target) {
            if (target < 0 || target >= Input::PadButtonCount) o += "off " + Input::GamepadButtonKey(b) + "\n";
            else o += "map " + Input::GamepadButtonKey(b) + " " + Input::GamepadButtonKey(target) + "\n";
        };
        auto stickLine = [&](int st, const StickOutput& so) {
            if (so.kind == StickOutKind::Keys)
                o += std::string("stick-keys ") + kAxis[st] + " " + KeyToken(so.keys[0]) + " " + KeyToken(so.keys[1]) + " " +
                     KeyToken(so.keys[2]) + " " + KeyToken(so.keys[3]) + "\n";
            else if (so.kind == StickOutKind::Mouse) o += std::string("stick-mouse ") + kAxis[st] + " " + Decimal(so.speed) + "\n";
            else o += std::string("stick-pad ") + kAxis[st] + "\n";
        };
        for (int b = 0; b < Input::PadButtonCount; ++b) {
            if (e.out[b].Any()) { output(b, e.out[b]); continue; }
            if (e.target[b] == b) continue;
            button(b, e.target[b]);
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
        for (int i = 0; i < 2; ++i) if (e.stickOut[i].kind != StickOutKind::Pad) stickLine(i, e.stickOut[i]);
        for (std::size_t li = 0; li < e.layers.size() && li < (std::size_t)padremap::kMaxLayers; ++li) {
            const RemapLayer& L = e.layers[li];
            std::string nm;
            for (char c : L.name) nm += (c == ' ' || c == '\t' || c == '\n' || c == '\r') ? '-' : c;
            if (nm.empty()) nm = "layer" + std::to_string(li + 1);
            const int hold = L.hold >= 0 && L.hold < Input::PadButtonCount ? L.hold : Input::PadLB;
            o += "layer " + nm + " hold " + Input::GamepadButtonKey(hold) + "\n";
            for (int b = 0; b < Input::PadButtonCount; ++b) {
                if (!L.set[b]) continue;
                if (L.out[b].Any()) output(b, L.out[b]);
                else button(b, L.target[b]);
            }
            for (int i = 0; i < 2; ++i) if (L.stickSet[i]) stickLine(i, L.stick[i]);
        }
    }
    return o;
}

// ---- Applying --------------------------------------------------------------------------------------------------------

namespace {

/// RemapControls with the button targets given (the block's, or the ones in force with a layer and outputs).
PadRawFrame RemapWith(const PadRemapEntry& e, const int* target, const PadRawFrame& raw) {
    PadRawFrame o;
    // Buttons. The physical state of every button first (triggers count as pressed past half), then each goes where the
    // block sends it.
    bool down[Input::PadButtonCount] = {};
    for (int b = 0; b < Input::PadButtonCount; ++b) down[b] = ((raw.mask >> b) & 1u) != 0;
    down[Input::PadLT] = raw.lt > 0.5f;
    down[Input::PadRT] = raw.rt > 0.5f;
    o.lt = target[Input::PadLT] == Input::PadLT ? raw.lt : 0.0f;   // a trigger moved elsewhere no longer pulls
    o.rt = target[Input::PadRT] == Input::PadRT ? raw.rt : 0.0f;
    for (int b = 0; b < Input::PadButtonCount; ++b) {
        const int t = target[b];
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

} // namespace

PadRawFrame RemapControls(const PadRemapEntry& e, const PadRawFrame& raw) { return RemapWith(e, e.target, raw); }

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

PadFedFrame ShapeAndFeed(const PadRemapEntry& e, const int* target, const Input::PadSettings& player, const PadRawFrame& raw) {
    const PadRawFrame m = RemapWith(e, target, raw);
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

} // namespace

PadEmitFrame ProcessWithOutputs(const PadRemapEntry& e, const Input::PadSettings& player, const PadRawFrame& raw, float dt) {
    PadEmitFrame out;
    if (!e.HasOutputs()) { out.fed = ShapeAndFeed(e, e.target, player, raw); return out; }   // the usual case: as before
    // The physical buttons (a trigger counts past half, as RemapControls does).
    bool down[Input::PadButtonCount] = {};
    for (int b = 0; b < Input::PadButtonCount; ++b) down[b] = ((raw.mask >> b) & 1u) != 0;
    down[Input::PadLT] = raw.lt > 0.5f;
    down[Input::PadRT] = raw.rt > 0.5f;
    // The layer in use: the first one whose hold button is held.
    const RemapLayer* L = nullptr;
    for (std::size_t i = 0; i < e.layers.size(); ++i) {
        const int h = e.layers[i].hold;
        if (h >= 0 && h < Input::PadButtonCount && down[h]) { L = &e.layers[i]; out.layer = (int)i + 1; break; }
    }
    // The rule in force for each button. A layer's hold button does nothing else; a button that sends a key or a mouse
    // button is no pad button.
    int target[Input::PadButtonCount];
    PadOutput rule[Input::PadButtonCount];
    for (int b = 0; b < Input::PadButtonCount; ++b) {
        const bool fromLayer = L && L->set[b];
        target[b] = fromLayer ? L->target[b] : e.target[b];
        rule[b] = fromLayer ? L->out[b] : e.out[b];
        if (rule[b].Any()) target[b] = -1;
    }
    for (const RemapLayer& l : e.layers)
        if (l.hold >= 0 && l.hold < Input::PadButtonCount) { target[l.hold] = -1; rule[l.hold] = PadOutput(); }
    out.fed = ShapeAndFeed(e, target, player, raw);
    for (int b = 0; b < Input::PadButtonCount; ++b) {
        if (!down[b] || !rule[b].Any()) continue;
        if (rule[b].kind == PadOutKind::Key) out.keys.push_back(rule[b].key);
        else if (rule[b].mouse >= 0 && rule[b].mouse < 5) out.mouse |= 1u << rule[b].mouse;
    }
    // Sticks, as the game would get them (after swap, inversion, dead zone, curve and sensitivity).
    for (int st = 0; st < 2; ++st) {
        const StickOutput& so = (L && L->stickSet[st]) ? L->stick[st] : e.stickOut[st];
        if (so.kind == StickOutKind::Pad) continue;
        Vec2& v = st == 0 ? out.fed.left : out.fed.right;
        if (so.kind == StickOutKind::Keys) {
            const char k[4] = {v.y > 0.5f ? so.keys[0] : (char)0, v.x < -0.5f ? so.keys[1] : (char)0,
                               v.y < -0.5f ? so.keys[2] : (char)0, v.x > 0.5f ? so.keys[3] : (char)0};
            for (char c : k) if (c) out.keys.push_back(c);
        } else if (dt > 0.0f) {
            const float step = so.speed * (dt > 0.25f ? 0.25f : dt);   // a long stall does not throw the pointer across the screen
            out.mouseMove.x += v.x * step;
            out.mouseMove.y -= v.y * step;   // stick up (+y) moves the pointer up the screen
        }
        v = Vec2{0.0f, 0.0f};
    }
    return out;
}

PadFedFrame ProcessRemapped(const PadRemapEntry& e, const Input::PadSettings& player, const PadRawFrame& raw) {
    return ProcessWithOutputs(e, player, raw, 0.0f).fed;
}

// ---- What the controllers send to the game ----

namespace {
struct Outputs { std::vector<char> keys; unsigned mouse = 0; Vec2 move; };
Outputs& O() { static Outputs o; return o; }
} // namespace

void PadOutputs::BeginFrame() { O().keys.clear(); O().mouse = 0; }
void PadOutputs::Add(const PadEmitFrame& f) {
    O().keys.insert(O().keys.end(), f.keys.begin(), f.keys.end());
    O().mouse |= f.mouse;
    O().move.x += f.mouseMove.x;
    O().move.y += f.mouseMove.y;
}
const std::vector<char>& PadOutputs::Keys() { return O().keys; }
unsigned PadOutputs::MouseButtons() { return O().mouse; }
Vec2 PadOutputs::TakeMouseMove() { const Vec2 m = O().move; O().move = Vec2{0.0f, 0.0f}; return m; }
void PadOutputs::Reset() { O() = Outputs(); }

Vec2 PadPointer::Apply(Vec2 system, Vec2 move, float w, float h) {
    if (seen && (system.x != lastSystem.x || system.y != lastSystem.y)) offset = Vec2{0.0f, 0.0f};   // the real mouse moved: it wins
    seen = true;
    lastSystem = system;
    if (move.x == 0.0f && move.y == 0.0f && offset.x == 0.0f && offset.y == 0.0f) return system;   // no pad push: the pointer as it is
    offset.x += move.x;
    offset.y += move.y;
    Vec2 p{system.x + offset.x, system.y + offset.y};
    if (w > 0.0f) p.x = p.x < 0.0f ? 0.0f : p.x > w - 1.0f ? w - 1.0f : p.x;
    if (h > 0.0f) p.y = p.y < 0.0f ? 0.0f : p.y > h - 1.0f ? h - 1.0f : p.y;
    offset = Vec2{p.x - system.x, p.y - system.y};   // no push builds up past the edge
    return p;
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
