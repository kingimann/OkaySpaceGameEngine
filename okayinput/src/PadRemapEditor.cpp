// OkayInput: the remapping editor's model (okay/Input/PadRemapEditor.hpp). Our own code, written from the plan
// (docs/engine/input_plan.md) and PadRemap's types; no other project's editor.
#include "okay/Input/PadRemapEditor.hpp"
#include "okay/Input/InputHost.hpp"   // making the folder goes through the host's storage (stage 4)
#include "okay/Core/StringUtil.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>

namespace okay {

namespace {

bool ValidButton(int b) { return b >= 0 && b < Input::PadButtonCount; }
float Clamp(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
float RoundTo(float v, float step) { return (float)(std::round((double)v / step) * step); }

const char* StyleWord(GlyphStyle s) {
    switch (s) {
        case GlyphStyle::Xbox: return "Xbox";
        case GlyphStyle::PlayStation: return "PlayStation";
        case GlyphStyle::Nintendo: return "Nintendo";
        default: return "generic";
    }
}

/// True when the block, written out, is only its device line.
bool ChangesNothing(const PadRemapEntry& e) {
    PadRemapProfile p;
    p.entries.push_back(e);
    return WritePadRemap(p) == "okayremap 1\n\n" + e.DeviceLine() + "\n";
}

} // namespace

RemapMatch DefaultRemapScope(const DeviceIdentity& d) {
    if (d.vendor != 0 || d.product != 0) return RemapMatch::Usb;
    if (!str::Trim(d.hostName).empty() || !str::Trim(d.name).empty()) return RemapMatch::Name;
    return RemapMatch::Type;
}

// ---- The file ------------------------------------------------------------------------------------------------------------

bool PadRemapEditor::Open(const std::string& path, std::string* error) {
    m_path = path;
    m_profile = PadRemapProfile();
    m_block = -1; m_layer = 0; m_picked = -1; m_listen = Listen::None;
    std::ifstream f(path, std::ios::binary);
    if (!f) {   // no file yet: an empty profile, saved on the first change
        m_savedText = WritePadRemap(m_profile);
        m_status = "No profile yet: changes are saved to " + path;
        if (m_hasDevice) Select(m_device);
        return true;
    }
    std::ostringstream ss;
    ss << f.rdbuf();
    const std::string text = ss.str();
    PadRemapProfile p;
    std::string err;
    if (text.size() > 1024 * 1024) err = "the file is too large for a remapping profile";
    else if (ParsePadRemap(text, p, &err)) {
        m_profile = p;
        m_savedText = WritePadRemap(m_profile);
        m_status = "Opened " + path;
        if (m_hasDevice) Select(m_device);
        return true;
    }
    m_savedText = WritePadRemap(m_profile);
    m_status = path + ": " + err + " (not changed until you edit here)";
    if (error) *error = m_status;
    if (m_hasDevice) Select(m_device);
    return false;
}

bool PadRemapEditor::Save(std::string* error) {
    if (m_path.empty()) { m_status = "No file to save to"; if (error) *error = m_status; return false; }
    // Drop blocks that change nothing (the block being edited included), then find the edited one again.
    std::vector<PadRemapEntry> kept;
    for (const PadRemapEntry& e : m_profile.entries) if (!ChangesNothing(e)) kept.push_back(e);
    m_profile.entries = kept;
    m_block = FindBlock(m_scope);
    if (m_block < 0) m_layer = 0;
    const std::string text = WritePadRemap(m_profile);
    const std::size_t slash = m_path.find_last_of("/\\");
    if (slash != std::string::npos && slash > 0) okayinput::GetStorage().EnsureDir(m_path.substr(0, slash));   // the per-user folder may not exist yet
    std::ofstream f(m_path, std::ios::binary | std::ios::trunc);
    if (f) f.write(text.data(), (std::streamsize)text.size());
    if (!f) { m_status = "Cannot write " + m_path; if (error) *error = m_status; return false; }
    m_savedText = text;
    m_status = "Saved to " + m_path;
    return true;
}

bool PadRemapEditor::Dirty() const { return WritePadRemap(m_profile) != m_savedText; }

void PadRemapEditor::SetProfile(const PadRemapProfile& p) {
    m_profile = p;
    m_savedText = WritePadRemap(m_profile);
    m_block = -1; m_layer = 0;
    if (m_hasDevice) Select(m_device);
}

// ---- The controller --------------------------------------------------------------------------------------------------------

void PadRemapEditor::Select(const DeviceIdentity& d) {
    const bool same = m_hasDevice && d.stableId == m_device.stableId;
    m_device = d;
    m_hasDevice = true;
    if (!same) { m_picked = -1; m_listen = Listen::None; }
    m_block = -1;
    if (const PadRemapEntry* e = m_profile.Find(d)) {
        m_block = (int)(e - m_profile.entries.data());
        m_scope = e->match;
    } else if (!same) {
        m_scope = DefaultRemapScope(d);
    }
    if (m_layer > LayerCount()) m_layer = 0;
}

PadRemapEntry PadRemapEditor::MakeEntry(RemapMatch m) const {
    PadRemapEntry e;
    e.match = m;
    switch (m) {
        case RemapMatch::Type: e.style = m_device.style; break;
        case RemapMatch::Usb: e.vendor = m_device.vendor; e.product = m_device.product; break;
        case RemapMatch::Name: e.name = !str::Trim(m_device.hostName).empty() ? str::Trim(m_device.hostName) : str::Trim(m_device.name); break;
        case RemapMatch::Id: e.id = m_device.stableId; break;
        default: break;
    }
    return e;
}

int PadRemapEditor::FindBlock(RemapMatch m) const {
    if (!m_hasDevice) return -1;
    const PadRemapEntry probe = MakeEntry(m);
    for (std::size_t i = 0; i < m_profile.entries.size(); ++i)
        if (m_profile.entries[i].SameDevice(probe)) return (int)i;
    return -1;
}

void PadRemapEditor::SetScope(RemapMatch m) {
    if (!m_hasDevice || m == m_scope) { m_scope = m; return; }
    const int existing = FindBlock(m);
    if (existing >= 0) m_block = existing;
    else if (m_block >= 0) {   // move the block: keep its settings, change what it matches
        const PadRemapEntry probe = MakeEntry(m);
        PadRemapEntry& e = m_profile.entries[(std::size_t)m_block];
        e.match = probe.match; e.style = probe.style; e.vendor = probe.vendor; e.product = probe.product; e.name = probe.name; e.id = probe.id;
    }
    m_scope = m;
    if (m_layer > LayerCount()) m_layer = 0;
}

std::string PadRemapEditor::ScopeLabel(RemapMatch m, const DeviceIdentity& d) {
    switch (m) {
        case RemapMatch::Id: return "This controller only";
        case RemapMatch::Usb: return "Every " + (d.name.empty() ? std::string("controller of this model") : d.name);
        case RemapMatch::Name: return "Controllers named \"" + (!str::Trim(d.hostName).empty() ? str::Trim(d.hostName) : d.name) + "\"";
        case RemapMatch::Type: return std::string("Every ") + StyleWord(d.style) + " controller";
        default: return "Every controller";
    }
}

const PadRemapEntry& PadRemapEditor::Block() const {
    static const PadRemapEntry blank;
    return m_block >= 0 && m_block < (int)m_profile.entries.size() ? m_profile.entries[(std::size_t)m_block] : blank;
}

bool PadRemapEditor::Shadowed() const {
    if (!m_hasDevice || m_block < 0) return false;
    const PadRemapEntry* winner = m_profile.Find(m_device);
    return winner && winner != &m_profile.entries[(std::size_t)m_block];
}

void PadRemapEditor::RemoveBlock() {
    if (m_block >= 0) m_profile.entries.erase(m_profile.entries.begin() + m_block);
    m_block = -1;
    m_layer = 0;
}

PadRemapEntry* PadRemapEditor::Edit() {
    if (m_block < 0) {
        if (m_profile.entries.size() >= padremap::kMaxEntries) return nullptr;
        m_profile.entries.push_back(MakeEntry(m_scope));
        m_block = (int)m_profile.entries.size() - 1;
    }
    return &m_profile.entries[(std::size_t)m_block];
}

// ---- Layers --------------------------------------------------------------------------------------------------------------

int PadRemapEditor::LayerCount() const { return (int)Block().layers.size(); }

void PadRemapEditor::SetLayer(int l) { m_layer = l >= 0 && l <= LayerCount() ? l : 0; }

int PadRemapEditor::AddLayer(int hold) {
    if (!ValidButton(hold) || LayerCount() >= padremap::kMaxLayers) return 0;
    PadRemapEntry* e = Edit();
    if (!e) return 0;
    RemapLayer L;
    L.hold = hold;
    L.name = "layer" + std::to_string(e->layers.size() + 1);
    e->layers.push_back(L);
    m_layer = (int)e->layers.size();
    return m_layer;
}

void PadRemapEditor::RemoveLayer(int l) {
    if (l < 1 || l > LayerCount()) return;
    PadRemapEntry* e = Edit();
    e->layers.erase(e->layers.begin() + (l - 1));
    if (m_layer >= l) m_layer = m_layer == l ? 0 : m_layer - 1;
}

void PadRemapEditor::SetLayerHold(int l, int hold) {
    if (l < 1 || l > LayerCount() || !ValidButton(hold)) return;
    Edit()->layers[(std::size_t)l - 1].hold = hold;
}

const RemapLayer* PadRemapEditor::CurLayer() const {
    return m_layer >= 1 && m_layer <= LayerCount() ? &Block().layers[(std::size_t)m_layer - 1] : nullptr;
}

RemapLayer* PadRemapEditor::EditLayer() {
    if (m_layer < 1 || m_layer > LayerCount()) return nullptr;
    return &Edit()->layers[(std::size_t)m_layer - 1];
}

// ---- Buttons -------------------------------------------------------------------------------------------------------------

void PadRemapEditor::SetButton(int b, int target, const PadOutput& o) {
    if (!ValidButton(b)) return;
    if (target != -1 && !ValidButton(target)) return;
    PadRemapEntry* e = Edit();
    if (!e) return;
    if (RemapLayer* L = EditLayer()) { L->set[b] = true; L->target[b] = o.Any() ? b : target; L->out[b] = o; }
    else { e->target[b] = o.Any() ? b : target; e->out[b] = o; }
}

void PadRemapEditor::Rebind(int b, int target) { SetButton(b, target, PadOutput()); }

void PadRemapEditor::Swap(int a, int b) {
    if (!ValidButton(a) || !ValidButton(b) || a == b) return;
    // Swap what the two buttons do now (so swapping twice puts them back).
    const int ta = Target(a), tb = Target(b);
    const PadOutput oa = Output(a), ob = Output(b);
    SetButton(a, tb, ob);
    SetButton(b, ta, oa);
}

void PadRemapEditor::ResetButton(int b) {
    if (!ValidButton(b) || m_block < 0) return;
    if (RemapLayer* L = EditLayer()) { L->set[b] = false; L->target[b] = b; L->out[b] = PadOutput(); }
    else { PadRemapEntry* e = Edit(); e->target[b] = b; e->out[b] = PadOutput(); }
}

void PadRemapEditor::SetKey(int b, char key) { if (key) SetButton(b, b, PadOutput::Key(key)); }
void PadRemapEditor::SetMouse(int b, int mouseButton) { if (mouseButton >= 0 && mouseButton < 5) SetButton(b, b, PadOutput::Mouse(mouseButton)); }

int PadRemapEditor::Target(int b) const {
    if (!ValidButton(b)) return -1;
    if (const RemapLayer* L = CurLayer()) if (L->set[b]) return L->target[b];
    return Block().target[b];
}

PadOutput PadRemapEditor::Output(int b) const {
    if (!ValidButton(b)) return PadOutput();
    if (const RemapLayer* L = CurLayer()) if (L->set[b]) return L->out[b];
    return Block().out[b];
}

bool PadRemapEditor::Changed(int b) const {
    if (!ValidButton(b)) return false;
    if (const RemapLayer* L = CurLayer()) return L->set[b];
    return Block().target[b] != b || Block().out[b].Any();
}

int PadRemapEditor::HoldsLayer(int b) const {
    const PadRemapEntry& e = Block();
    for (std::size_t i = 0; i < e.layers.size(); ++i) if (e.layers[i].hold == b) return (int)i + 1;
    return 0;
}

std::string PadRemapEditor::Describe(int b, GlyphStyle style) const {
    if (!ValidButton(b)) return "";
    if (const int l = HoldsLayer(b)) return "Hold for layer " + std::to_string(l);
    const PadOutput o = Output(b);
    if (o.kind == PadOutKind::Key) return "Key " + Input::KeyName(o.key);
    if (o.kind == PadOutKind::Mouse) return std::string("Mouse ") + MouseButtonName(o.mouse);
    const int t = Target(b);
    if (t < 0) return "Off";
    return PromptGlyphFor(style, t).text;
}

// ---- Sticks and triggers -------------------------------------------------------------------------------------------------

void PadRemapEditor::SetSwapSticks(bool on) { if (PadRemapEntry* e = Edit()) e->swapSticks = on; }
void PadRemapEditor::SetInvert(int i, bool on) { if (i >= 0 && i < 4) if (PadRemapEntry* e = Edit()) e->invert[i] = on; }

namespace {
RemapAxisShape* AxisShape(PadRemapEntry* e, int axis) {
    if (!e || axis < 0 || axis > 3) return nullptr;
    return axis < 2 ? &e->stick[axis] : &e->trigger[axis - 2];
}
} // namespace

void PadRemapEditor::SetDeadZone(int axis, float inner) {
    if (axis < 0 || axis > 3) return;
    RemapAxisShape* s = AxisShape(Edit(), axis);
    if (!s) return;
    s->inner = RoundTo(Clamp(inner, 0.0f, 0.95f), 0.01f);
    s->hasInner = true;
    if (s->hasOuter && s->outer <= s->inner) s->outer = std::min(1.0f, RoundTo(s->inner + 0.05f, 0.01f));
}

void PadRemapEditor::SetOuterZone(int axis, float outer) {
    if (axis < 0 || axis > 3) return;
    RemapAxisShape* s = AxisShape(Edit(), axis);
    if (!s) return;
    const float lo = (s->hasInner ? s->inner : 0.0f) + 0.01f;
    s->outer = RoundTo(Clamp(outer, lo, 1.0f), 0.01f);
    if (s->outer <= (s->hasInner ? s->inner : 0.0f)) s->outer = std::min(1.0f, RoundTo(lo, 0.01f) + 0.01f);
    s->hasOuter = true;
}

void PadRemapEditor::SetCurve(int axis, float exponent) {
    if (axis < 0 || axis > 3) return;
    RemapAxisShape* s = AxisShape(Edit(), axis);
    if (!s) return;
    s->curve = RoundTo(Clamp(exponent, 0.2f, 5.0f), 0.05f);
    s->hasCurve = true;
}

void PadRemapEditor::SetSensitivity(int axis, float factor) {
    if (axis < 0 || axis > 3) return;
    RemapAxisShape* s = AxisShape(Edit(), axis);
    if (s) s->sensitivity = RoundTo(Clamp(factor, 0.1f, 5.0f), 0.05f);
}

void PadRemapEditor::ResetShape(int axis) {
    if (m_block < 0 || axis < 0 || axis > 3) return;
    if (RemapAxisShape* s = AxisShape(Edit(), axis)) *s = RemapAxisShape();
}

Input::StickSettings PadRemapEditor::StickFor(int stick, const Input::PadSettings& player) const {
    Input::StickSettings s = stick == 0 ? player.left : player.right;
    const RemapAxisShape& r = Block().stick[stick == 0 ? 0 : 1];
    if (r.hasInner) s.deadZone = r.inner;
    if (r.hasOuter) s.outerZone = r.outer;
    if (r.hasCurve) s.curve = r.curve;
    if (r.hasShape) s.shape = r.shape;
    return s;
}

float PadRemapEditor::SensitivityOf(int axis) const {
    if (axis < 0 || axis > 3) return 1.0f;
    return axis < 2 ? Block().stick[axis].sensitivity : Block().trigger[axis - 2].sensitivity;
}

void PadRemapEditor::SetStickKeys(int stick, char up, char left, char down, char right) {
    if (stick < 0 || stick > 1 || !up || !left || !down || !right) return;
    StickOutput o;
    o.kind = StickOutKind::Keys;
    o.keys[0] = up; o.keys[1] = left; o.keys[2] = down; o.keys[3] = right;
    PadRemapEntry* e = Edit();
    if (!e) return;
    if (RemapLayer* L = EditLayer()) { L->stickSet[stick] = true; L->stick[stick] = o; }
    else e->stickOut[stick] = o;
}

void PadRemapEditor::SetStickMouse(int stick, float pixelsPerSecond) {
    if (stick < 0 || stick > 1) return;
    StickOutput o;
    o.kind = StickOutKind::Mouse;
    o.speed = std::round(Clamp(pixelsPerSecond, 50.0f, 10000.0f));
    PadRemapEntry* e = Edit();
    if (!e) return;
    if (RemapLayer* L = EditLayer()) { L->stickSet[stick] = true; L->stick[stick] = o; }
    else e->stickOut[stick] = o;
}

void PadRemapEditor::SetStickPad(int stick) {
    if (stick < 0 || stick > 1 || m_block < 0) return;
    if (RemapLayer* L = EditLayer()) { L->stickSet[stick] = false; L->stick[stick] = StickOutput(); }
    else Edit()->stickOut[stick] = StickOutput();
}

StickOutput PadRemapEditor::StickOut(int stick) const {
    if (stick < 0 || stick > 1) return StickOutput();
    if (const RemapLayer* L = CurLayer()) if (L->stickSet[stick]) return L->stick[stick];
    return Block().stickOut[stick];
}

// ---- Listening -----------------------------------------------------------------------------------------------------------

void PadRemapEditor::StartListen(Listen what, int button, const LivePad* now) {
    m_listen = what;
    m_listenButton = button;
    if (now) m_ignore = now->buttons;   // without a snapshot, the buttons still held since the last FeedPad stay ignored
}

bool PadRemapEditor::FeedPad(const LivePad& live) {
    m_ignore &= live.buttons;   // a held button counts again once it was let go
    if (m_listen == Listen::None || m_listen == Listen::Key) return false;
    const std::uint32_t fresh = live.buttons & ~m_ignore;
    int b = -1;
    for (int i = 0; i < Input::PadButtonCount; ++i) if ((fresh >> i) & 1u) { b = i; break; }
    if (b < 0) return false;
    m_ignore |= live.buttons;   // taken: it does not count again until let go
    const Listen what = m_listen;
    m_listen = Listen::None;
    switch (what) {
        case Listen::Pick: m_picked = b; break;
        case Listen::Assign: Rebind(b, m_listenButton); m_picked = b; break;
        case Listen::SwapWith: if (b != m_listenButton) Swap(m_listenButton, b); m_picked = b; break;
        case Listen::LayerHold: AddLayer(b); break;
        default: break;
    }
    return true;
}

bool PadRemapEditor::FeedKey(char key) {
    if (m_listen != Listen::Key || !key) return false;
    SetKey(m_listenButton, key);
    m_listen = Listen::None;
    return true;
}

std::string PadRemapEditor::ListenPrompt(GlyphStyle style) const {
    const std::string name = ValidButton(m_listenButton) ? PromptGlyphFor(style, m_listenButton).text : std::string();
    switch (m_listen) {
        case Listen::Pick: return "Press the controller button you want to change.";
        case Listen::Assign: return "Press the controller button that should act as " + name + ".";
        case Listen::SwapWith: return "Press the button to swap with " + name + " (" + name + " again: cancel).";
        case Listen::Key: return "Press the keyboard key that " + name + " should press in the game.";
        case Listen::LayerHold: return "Press the button to hold for the new layer.";
        default: return "";
    }
}

// ---- Preview -------------------------------------------------------------------------------------------------------------

PadRawFrame PadRemapEditor::RawOf(const LivePad& l) {
    PadRawFrame r;
    r.left = Vec2{l.lx, l.ly};
    r.right = Vec2{l.rx, l.ry};
    r.lt = l.lt;
    r.rt = l.rt;
    r.mask = l.buttons & ~((1u << Input::PadLT) | (1u << Input::PadRT));
    return r;
}

LivePad PadRemapEditor::LiveOf(const PadFedFrame& f) {
    LivePad l;
    l.present = true;
    l.buttons = f.mask;
    l.lx = f.left.x; l.ly = f.left.y; l.rx = f.right.x; l.ry = f.right.y;
    l.lt = f.lt; l.rt = f.rt;
    return l;
}

PadEmitFrame PadRemapEditor::Preview(const LivePad& live, const Input::PadSettings& player, float dt) const {
    return ProcessWithOutputs(Block(), player, RawOf(live), dt);
}

} // namespace okay
