// OkayInput stage 3: controller capture and replay (okay/Input/PadCapture.hpp). Our own code, written from the file
// description in that header; no other project's capture format or code.
#include "okay/Input/PadCapture.hpp"
#include "okay/Core/StringUtil.hpp"
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace okay {

bool PadCaptureDevice::operator==(const PadCaptureDevice& o) const {
    return name == o.name && vendor == o.vendor && product == o.product && bus == o.bus && controllerType == o.controllerType &&
           builtinMapping == o.builtinMapping && rawAxes == o.rawAxes && rawButtons == o.rawButtons && rawHats == o.rawHats;
}

bool PadSample::operator==(const PadSample& o) const {
    for (int i = 0; i < 6; ++i) if (axis[i] != o.axis[i]) return false;
    return buttons == o.buttons && power == o.power && rawAxes == o.rawAxes && rawButtons == o.rawButtons && rawHats == o.rawHats;
}

int PadCapture::ConnectCount() const {
    int n = 0;
    for (const PadCaptureEvent& e : events) if (e.type == PadCaptureEventType::Connect) ++n;
    return n;
}

// ---- Writing ---------------------------------------------------------------------------------------------------------

namespace {

std::string OneLine(const std::string& s, std::size_t maxLen) {
    std::string r;
    for (char c : s) {
        if (r.size() >= maxLen) break;
        r += (c == '\n' || c == '\r' || c == '\t') ? ' ' : c;
    }
    return str::Trim(r);
}

void Hex4(std::string& out, unsigned v) {
    char b[8];
    std::snprintf(b, sizeof b, "%04x", v & 0xFFFFu);
    out += b;
}

} // namespace

std::string PadCapture::Write() const {
    std::string o = "okaypadcap 1\n";
    if (!note.empty()) o += "note " + OneLine(note, 512) + "\n";
    if (hasSeed) o += "seed " + std::to_string(seed) + "\n";
    for (const PadCaptureEvent& e : events) {
        const std::string head = std::to_string(e.frame) + " " + std::to_string(e.ms) + " " + std::to_string(e.slot);
        if (e.type == PadCaptureEventType::Connect) {
            const PadCaptureDevice& d = e.device;
            o += "c " + head + " v="; Hex4(o, d.vendor); o += " p="; Hex4(o, d.product);
            o += " bus=" + std::to_string(d.bus) + " type=" + std::to_string(d.controllerType) + " map=" + (d.builtinMapping ? "1" : "0") +
                 " na=" + std::to_string(d.rawAxes) + " nb=" + std::to_string(d.rawButtons) + " nh=" + std::to_string(d.rawHats) +
                 " pw=" + std::to_string(e.sample.power) + " name=" + OneLine(d.name, padcap::kMaxNameLength) + "\n";
        } else if (e.type == PadCaptureEventType::State) {
            const PadSample& s = e.sample;
            o += "s " + head;
            for (int i = 0; i < 6; ++i) o += " " + std::to_string((int)s.axis[i]);
            o += " "; Hex4(o, s.buttons);
            o += " pw=" + std::to_string(s.power);
            if (!s.rawAxes.empty()) {
                o += " ra=";
                for (std::size_t i = 0; i < s.rawAxes.size(); ++i) { if (i) o += ","; o += std::to_string((int)s.rawAxes[i]); }
            }
            if (!s.rawButtons.empty()) {
                o += " rb=";
                for (std::uint8_t b : s.rawButtons) o += b ? '1' : '0';
            }
            if (!s.rawHats.empty()) {
                o += " rh=";
                for (std::size_t i = 0; i < s.rawHats.size(); ++i) { if (i) o += ","; o += std::to_string((int)s.rawHats[i]); }
            }
            o += "\n";
        } else {
            o += "d " + head + "\n";
        }
    }
    o += "e " + std::to_string(endFrame) + " " + std::to_string(endMs) + "\n";
    return o;
}

// ---- Reading ---------------------------------------------------------------------------------------------------------

namespace {

bool ParseLong(const std::string& s, long long lo, long long hi, long long& out, int base = 10) {
    if (s.empty() || s.size() > 20) return false;
    char* end = nullptr;
    errno = 0;
    const long long v = std::strtoll(s.c_str(), &end, base);
    if (errno != 0 || !end || *end != '\0' || v < lo || v > hi) return false;
    out = v;
    return true;
}

bool ParseU64(const std::string& s, std::uint64_t& out) {
    if (s.empty() || s.size() > 20 || s[0] == '-' || s[0] == '+') return false;
    char* end = nullptr;
    errno = 0;
    const unsigned long long v = std::strtoull(s.c_str(), &end, 10);
    if (errno != 0 || !end || *end != '\0') return false;
    out = v;
    return true;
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

/// "key=value" -> value when the key matches.
bool KeyValue(const std::string& word, const char* key, std::string& value) {
    const std::string k = std::string(key) + "=";
    if (word.compare(0, k.size(), k) != 0) return false;
    value = word.substr(k.size());
    return true;
}

bool ParseList(const std::string& v, long long lo, long long hi, std::size_t maxCount, std::vector<long long>& out) {
    out.clear();
    if (v.empty()) return true;
    std::size_t start = 0;
    while (start <= v.size()) {
        const std::size_t comma = v.find(',', start);
        const std::string part = v.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
        long long n = 0;
        if (!ParseLong(part, lo, hi, n)) return false;
        out.push_back(n);
        if (out.size() > maxCount) return false;
        if (comma == std::string::npos) break;
        start = comma + 1;
    }
    return true;
}

} // namespace

bool PadCapture::Parse(const std::string& text, PadCapture& out, std::string* error) {
    out = PadCapture();
    auto fail = [&](int line, const std::string& why) {
        if (error) *error = "line " + std::to_string(line) + ": " + why;
        out = PadCapture();
        return false;
    };
    std::istringstream in(text);
    std::string line;
    int ln = 0;
    bool header = false, ended = false;
    std::uint32_t lastFrame = 0, lastMs = 0;
    PadCaptureDevice devs[padcap::kSlots];
    bool connected[padcap::kSlots] = {};
    while (std::getline(in, line)) {
        ++ln;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::string t = str::Trim(line);
        if (t.empty() || t[0] == '#') continue;
        if (!header) {
            const std::vector<std::string> w = Words(t);
            long long ver = 0;
            if (w.size() != 2 || w[0] != "okaypadcap" || !ParseLong(w[1], 1, 1000000, ver)) return fail(ln, "not a controller capture (first line must be \"okaypadcap 1\")");
            if (ver > padcap::kVersion) return fail(ln, "made by a newer version (" + w[1] + ") than this build reads");
            header = true;
            continue;
        }
        if (ended) return fail(ln, "text after the end record");
        if (t.compare(0, 5, "note ") == 0) { out.note = str::Trim(t.substr(5)); continue; }
        if (t == "note") { out.note.clear(); continue; }
        const std::vector<std::string> w = Words(t);
        const std::string& kind = w[0];
        if (kind == "seed") {
            if (w.size() != 2 || !ParseU64(w[1], out.seed)) return fail(ln, "bad seed");
            out.hasSeed = true;
            continue;
        }
        if (kind != "c" && kind != "s" && kind != "d" && kind != "e") return fail(ln, "unknown record \"" + kind + "\"");
        long long frame = 0, ms = 0;
        if (w.size() < 3 || !ParseLong(w[1], 0, 0xFFFFFFFFLL, frame) || !ParseLong(w[2], 0, 0xFFFFFFFFLL, ms))
            return fail(ln, "bad frame or time");
        if ((std::uint32_t)frame < lastFrame || (std::uint32_t)ms < lastMs) return fail(ln, "frame or time goes backwards");
        lastFrame = (std::uint32_t)frame; lastMs = (std::uint32_t)ms;
        if (kind == "e") {
            if (w.size() != 3) return fail(ln, "bad end record");
            out.endFrame = lastFrame; out.endMs = lastMs;
            ended = true;
            continue;
        }
        long long slot = 0;
        if (w.size() < 4 || !ParseLong(w[3], 0, padcap::kSlots - 1, slot)) return fail(ln, "bad slot");
        if (out.events.size() >= padcap::kMaxEvents) return fail(ln, "too many records");
        PadCaptureEvent e;
        e.frame = lastFrame; e.ms = lastMs; e.slot = (int)slot;
        if (kind == "c") {
            if (connected[slot]) return fail(ln, "slot " + w[3] + " connected twice");
            // name= takes the rest of the line (names have spaces)
            const std::size_t at = t.find(" name=");
            if (at == std::string::npos) return fail(ln, "connect record without name=");
            e.device.name = str::Trim(t.substr(at + 6));
            if (e.device.name.size() > padcap::kMaxNameLength) return fail(ln, "name too long");
            const std::vector<std::string> fields = Words(t.substr(0, at));
            bool seen[9] = {};
            for (std::size_t i = 4; i < fields.size(); ++i) {
                std::string v; long long n = 0;
                const std::string& f = fields[i];
                if (KeyValue(f, "v", v)) { if (!ParseLong(v, 0, 0xFFFF, n, 16)) return fail(ln, "bad v="); e.device.vendor = (std::uint16_t)n; seen[0] = true; }
                else if (KeyValue(f, "p", v)) { if (!ParseLong(v, 0, 0xFFFF, n, 16)) return fail(ln, "bad p="); e.device.product = (std::uint16_t)n; seen[1] = true; }
                else if (KeyValue(f, "bus", v)) { if (!ParseLong(v, 0, 16, n)) return fail(ln, "bad bus="); e.device.bus = (int)n; seen[2] = true; }
                else if (KeyValue(f, "type", v)) { if (!ParseLong(v, -1, 1000, n)) return fail(ln, "bad type="); e.device.controllerType = (int)n; seen[3] = true; }
                else if (KeyValue(f, "map", v)) { if (!ParseLong(v, 0, 1, n)) return fail(ln, "bad map="); e.device.builtinMapping = n == 1; seen[4] = true; }
                else if (KeyValue(f, "na", v)) { if (!ParseLong(v, 0, padcap::kMaxRawAxes, n)) return fail(ln, "bad na="); e.device.rawAxes = (int)n; seen[5] = true; }
                else if (KeyValue(f, "nb", v)) { if (!ParseLong(v, 0, padcap::kMaxRawButtons, n)) return fail(ln, "bad nb="); e.device.rawButtons = (int)n; seen[6] = true; }
                else if (KeyValue(f, "nh", v)) { if (!ParseLong(v, 0, padcap::kMaxRawHats, n)) return fail(ln, "bad nh="); e.device.rawHats = (int)n; seen[7] = true; }
                else if (KeyValue(f, "pw", v)) { if (!ParseLong(v, -1, 4, n)) return fail(ln, "bad pw="); e.sample.power = (int)n; seen[8] = true; }
                else return fail(ln, "unknown field \"" + f + "\"");
            }
            for (bool s : seen) if (!s) return fail(ln, "connect record is missing a field");
            e.type = PadCaptureEventType::Connect;
            devs[slot] = e.device;
            connected[slot] = true;
        } else if (kind == "d") {
            if (w.size() != 4) return fail(ln, "bad disconnect record");
            if (!connected[slot]) return fail(ln, "slot " + w[3] + " disconnected while empty");
            e.type = PadCaptureEventType::Disconnect;
            connected[slot] = false;
        } else {   // s
            if (!connected[slot]) return fail(ln, "state for empty slot " + w[3]);
            if (w.size() < 11) return fail(ln, "state record is too short");
            const PadCaptureDevice& d = devs[slot];
            for (int i = 0; i < 6; ++i) {
                long long n = 0;
                if (!ParseLong(w[4 + i], -32768, 32767, n)) return fail(ln, "bad axis value");
                e.sample.axis[i] = (std::int16_t)n;
            }
            long long bits = 0;
            if (!ParseLong(w[10], 0, 0x7FFF, bits, 16)) return fail(ln, "bad button bits");
            e.sample.buttons = (std::uint16_t)bits;
            bool havePower = false;
            for (std::size_t i = 11; i < w.size(); ++i) {
                std::string v; long long n = 0;
                std::vector<long long> list;
                if (KeyValue(w[i], "pw", v)) { if (!ParseLong(v, -1, 4, n)) return fail(ln, "bad pw="); e.sample.power = (int)n; havePower = true; }
                else if (KeyValue(w[i], "ra", v)) {
                    if (!ParseList(v, -32768, 32767, (std::size_t)d.rawAxes, list) || list.size() != (std::size_t)d.rawAxes) return fail(ln, "ra= does not match na=");
                    for (long long x : list) e.sample.rawAxes.push_back((std::int16_t)x);
                } else if (KeyValue(w[i], "rb", v)) {
                    if (v.size() != (std::size_t)d.rawButtons) return fail(ln, "rb= does not match nb=");
                    for (char c : v) { if (c != '0' && c != '1') return fail(ln, "bad rb="); e.sample.rawButtons.push_back(c == '1' ? 1 : 0); }
                } else if (KeyValue(w[i], "rh", v)) {
                    if (!ParseList(v, 0, 15, (std::size_t)d.rawHats, list) || list.size() != (std::size_t)d.rawHats) return fail(ln, "rh= does not match nh=");
                    for (long long x : list) e.sample.rawHats.push_back((std::uint8_t)x);
                } else return fail(ln, "unknown field \"" + w[i] + "\"");
            }
            if (!havePower) return fail(ln, "state record without pw=");
            // a device with raw controls always writes them; missing lists read as all zero
            if (e.sample.rawAxes.empty()) e.sample.rawAxes.assign((std::size_t)d.rawAxes, 0);
            if (e.sample.rawButtons.empty()) e.sample.rawButtons.assign((std::size_t)d.rawButtons, 0);
            if (e.sample.rawHats.empty()) e.sample.rawHats.assign((std::size_t)d.rawHats, 0);
            e.type = PadCaptureEventType::State;
        }
        out.events.push_back(std::move(e));
    }
    if (!header) return fail(ln, "empty file");
    if (!ended) { out.endFrame = lastFrame; out.endMs = lastMs; }   // a capture cut off mid-run (a crash) still plays
    return true;
}

// ---- Sampling and recording ------------------------------------------------------------------------------------------

PadSample SamplePad(const platform::Gamepad& pad) {
    PadSample s;
    for (int i = 0; i < 6; ++i) s.axis[i] = pad.Axis((platform::GamepadAxis)i);
    for (int i = 0; i < 15; ++i) if (pad.Button((platform::GamepadButton)i)) s.buttons |= (std::uint16_t)(1u << i);
    s.power = pad.PowerLevel();
    if (s.power < -1 || s.power > 4) s.power = -1;
    const int na = std::min(pad.RawAxisCount(), padcap::kMaxRawAxes), nb = std::min(pad.RawButtonCount(), padcap::kMaxRawButtons),
              nh = std::min(pad.RawHatCount(), padcap::kMaxRawHats);
    for (int i = 0; i < na; ++i) s.rawAxes.push_back(pad.RawAxis(i));
    for (int i = 0; i < nb; ++i) s.rawButtons.push_back(pad.RawButton(i) ? 1 : 0);
    for (int i = 0; i < nh; ++i) s.rawHats.push_back((std::uint8_t)(pad.RawHat(i) & 15));
    return s;
}

PadCaptureDevice DescribePad(const platform::Gamepad& pad) {
    PadCaptureDevice d;
    const char* n = pad.Name();
    d.name = OneLine(n ? n : "", padcap::kMaxNameLength);
    d.vendor = pad.VendorId(); d.product = pad.ProductId();
    d.bus = pad.Bus() >= 0 && pad.Bus() <= 16 ? pad.Bus() : 0;
    d.controllerType = pad.ControllerType() >= -1 && pad.ControllerType() <= 1000 ? pad.ControllerType() : -1;
    d.builtinMapping = pad.HasBuiltinMapping();
    d.rawAxes = std::max(0, std::min(pad.RawAxisCount(), padcap::kMaxRawAxes));
    d.rawButtons = std::max(0, std::min(pad.RawButtonCount(), padcap::kMaxRawButtons));
    d.rawHats = std::max(0, std::min(pad.RawHatCount(), padcap::kMaxRawHats));
    return d;
}

void PadRecorder::Begin(const std::string& note, std::uint64_t seed, bool hasSeed) {
    m_cap = PadCapture();
    m_cap.note = note; m_cap.seed = seed; m_cap.hasSeed = hasSeed;
    for (Seen& s : m_seen) s = Seen();
    m_lastFrame = m_lastMs = 0;
    m_on = true;
}

void PadRecorder::Frame(std::uint32_t frame, std::uint32_t ms, const platform::Gamepad* const* pads) {
    if (!m_on || !pads) return;
    if (frame < m_lastFrame) frame = m_lastFrame;
    if (ms < m_lastMs) ms = m_lastMs;
    m_lastFrame = frame; m_lastMs = ms;
    for (int slot = 0; slot < padcap::kSlots; ++slot) {
        const platform::Gamepad* pad = pads[slot];
        Seen& seen = m_seen[slot];
        auto push = [&](PadCaptureEventType type) -> PadCaptureEvent& {
            PadCaptureEvent e; e.type = type; e.frame = frame; e.ms = ms; e.slot = slot;
            m_cap.events.push_back(std::move(e));
            return m_cap.events.back();
        };
        if (seen.on && (!pad || pad->InstanceId() != seen.instance)) { push(PadCaptureEventType::Disconnect); seen = Seen(); }
        if (!pad) continue;
        if (m_cap.events.size() + 2 > padcap::kMaxEvents) { m_on = false; return; }   // full: stop rather than write a file no reader takes
        const PadSample now = SamplePad(*pad);
        if (!seen.on) {
            PadCaptureEvent& c = push(PadCaptureEventType::Connect);
            c.device = DescribePad(*pad);
            c.sample.power = now.power;
            push(PadCaptureEventType::State).sample = now;
            seen.on = true; seen.instance = pad->InstanceId(); seen.last = now;
        } else if (now != seen.last) {
            push(PadCaptureEventType::State).sample = now;
            seen.last = now;
        }
    }
}

void PadRecorder::Frame(std::uint32_t frame, std::uint32_t ms, const PadSet& pads) {
    const platform::Gamepad* p[padcap::kSlots];
    for (int i = 0; i < padcap::kSlots; ++i) p[i] = pads.Pad(i);
    Frame(frame, ms, p);
}

void PadRecorder::End(std::uint32_t frame, std::uint32_t ms) {
    m_cap.endFrame = std::max(frame, m_lastFrame);
    m_cap.endMs = std::max(ms, m_lastMs);
}

// ---- Replay ----------------------------------------------------------------------------------------------------------

std::int16_t ReplayGamepad::Axis(platform::GamepadAxis a) const {
    const int i = (int)a;
    return i >= 0 && i < 6 ? m_s->now.axis[i] : 0;
}
bool ReplayGamepad::Button(platform::GamepadButton b) const {
    const int i = (int)b;
    return i >= 0 && i < 15 && ((m_s->now.buttons >> i) & 1u);
}
std::int16_t ReplayGamepad::RawAxis(int i) const {
    return i >= 0 && (std::size_t)i < m_s->now.rawAxes.size() ? m_s->now.rawAxes[(std::size_t)i] : 0;
}
bool ReplayGamepad::RawButton(int i) const {
    return i >= 0 && (std::size_t)i < m_s->now.rawButtons.size() && m_s->now.rawButtons[(std::size_t)i] != 0;
}
std::uint8_t ReplayGamepad::RawHat(int i) const {
    return i >= 0 && (std::size_t)i < m_s->now.rawHats.size() ? m_s->now.rawHats[(std::size_t)i] : 0;
}

namespace {
// Replay pads get instance ids far from any backend's (backends count up from 0 or use small handles).
constexpr int kReplayInstanceBase = 0x52500000;
} // namespace

void PadReplay::Load(const PadCapture& cap, Clock clock) {
    m_cap = cap;
    m_clock = clock;
    m_next = 0;
    m_finished = false;
    for (auto& s : m_slot) s.reset();
}

void PadReplay::Advance(std::uint32_t now, PadSet& pads) {
    while (m_next < m_cap.events.size()) {
        const PadCaptureEvent& e = m_cap.events[m_next];
        const std::uint32_t at = m_clock == Clock::Frames ? e.frame : e.ms;
        if (at > now) break;
        ++m_next;
        std::shared_ptr<ReplayPadState>& st = m_slot[e.slot];
        switch (e.type) {
            case PadCaptureEventType::Connect: {
                if (st) pads.Remove(st->instance);
                st = std::make_shared<ReplayPadState>();
                st->device = e.device;
                st->now.power = e.sample.power;
                st->now.rawAxes.assign((std::size_t)e.device.rawAxes, 0);
                st->now.rawButtons.assign((std::size_t)e.device.rawButtons, 0);
                st->now.rawHats.assign((std::size_t)e.device.rawHats, 0);
                st->instance = kReplayInstanceBase + (++m_generation) * 16 + e.slot;
                // A State record follows on the same frame; attach after it so the first frame the game sees is the real
                // first state (not a neutral pad), as it was live.
                if (m_next < m_cap.events.size() && m_cap.events[m_next].type == PadCaptureEventType::State &&
                    m_cap.events[m_next].slot == e.slot && (m_clock == Clock::Frames ? m_cap.events[m_next].frame : m_cap.events[m_next].ms) <= now) {
                    st->now = m_cap.events[m_next].sample;
                    ++m_next;
                }
                if (pads.Attach(std::make_unique<ReplayGamepad>(st)) < 0) st.reset();   // every slot full or not a pad: as live
                break;
            }
            case PadCaptureEventType::State:
                if (st) st->now = e.sample;
                break;
            case PadCaptureEventType::Disconnect:
                if (st) { pads.Remove(st->instance); st.reset(); }
                break;
        }
    }
    const std::uint32_t end = m_clock == Clock::Frames ? m_cap.endFrame : m_cap.endMs;
    m_finished = m_next >= m_cap.events.size() && now >= end;
}

void PadReplay::Stop(PadSet& pads) {
    for (auto& st : m_slot) if (st) { pads.Remove(st->instance); st.reset(); }
    m_next = m_cap.events.size();
    m_finished = true;
}

const ReplayPadState* PadReplay::State(int slot) const {
    return slot >= 0 && slot < padcap::kSlots ? m_slot[slot].get() : nullptr;
}

// ---- The host glue ---------------------------------------------------------------------------------------------------

void PadStreamSession::BeginCapture(const std::string& path, const std::string& note, std::uint64_t seed) {
    m_path = path;
    m_replaying = false;
    m_frame = 0; m_ms = 0.0;
    m_rec.Begin(note, seed, true);
}

bool PadStreamSession::BeginReplayText(const std::string& text, std::string* error) {
    PadCapture cap;
    if (!PadCapture::Parse(text, cap, error)) return false;
    m_replay.Load(cap, PadReplay::Clock::Frames);
    m_replaying = true;
    m_frame = 0; m_ms = 0.0;
    return true;
}

bool PadStreamSession::BeginReplay(const std::string& path, std::string* error) {
    std::ifstream f(path, std::ios::binary);
    if (!f) { if (error) *error = "cannot open " + path; return false; }
    f.seekg(0, std::ios::end);
    const std::streamoff size = f.tellg();
    if (size < 0 || size > (std::streamoff)256 * 1024 * 1024) { if (error) *error = path + " is too large for a capture"; return false; }
    f.seekg(0, std::ios::beg);
    std::string text((std::size_t)size, '\0');
    if (size > 0 && !f.read(&text[0], size)) { if (error) *error = "cannot read " + path; return false; }
    return BeginReplayText(text, error);
}

void PadStreamSession::Frame(PadSet& pads, float dtSeconds) {
    if (m_replaying) m_replay.Advance(m_frame, pads);
    else if (m_rec.Recording()) m_rec.Frame(m_frame, (std::uint32_t)(m_ms + 0.5), pads);
    if (dtSeconds > 0.0f && dtSeconds < 3600.0f) m_ms += dtSeconds * 1000.0;
    ++m_frame;
}

void PadStreamSession::Stop(PadSet& pads) {
    if (m_replaying) { m_replay.Stop(pads); m_replaying = false; }
}

bool PadStreamSession::Flush(std::string* error) {
    if (m_path.empty() || (!m_rec.Recording() && m_rec.Capture().events.empty())) return true;
    m_rec.End(m_frame, (std::uint32_t)(m_ms + 0.5));
    const std::string tmp = m_path + ".part";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) { if (error) *error = "cannot write " + tmp; return false; }
        const std::string text = m_rec.Capture().Write();
        f.write(text.data(), (std::streamsize)text.size());
        if (!f) { if (error) *error = "cannot write " + tmp; return false; }
    }
    std::remove(m_path.c_str());   // Windows rename does not replace an existing file
    if (std::rename(tmp.c_str(), m_path.c_str()) != 0) { if (error) *error = "cannot rename " + tmp + " to " + m_path; return false; }
    return true;
}

} // namespace okay
