// OkayInput's input recorder (okayinput/src/InputRecorder.cpp: the frames, the switches, BeginFrame's step, the text
// form and StartPlayback's reading of it through std::istringstream) against the OkayScript port
// (okayscript/engine/okayinput/recorder.okay through recorder_c.okay, compiled with `okayscript build --emit obj` and
// linked here).
//   - recording: random recordings (frame times, mouse, wheel and controller values with NaN, infinities, -0, tiny and
//     huge numbers; held keys; connected and unplugged controllers with buttons held; seeds; notes with any byte) written
//     as text: the same text;
//   - reading: those texts as written, damaged (any byte, white space of every kind, zero bytes, bars) and lines made
//     of right and wrong pieces (numbers with signs, points, exponents, too large for a float or an int, leading zeros,
//     words where numbers go, pads named p0..p9 and wrong): accepted or refused alike and the same recording, floats by
//     their bits; then played: the same frame each step and the same switches.
// The C++ recorder's frames are its own (the anonymous namespace of InputRecorder.cpp, included here); EndFrame's
// capture of Input's live state stays C++, so a recorded frame is put in as the C++ EndFrame would keep it. Our own code.
#include "c_abi.hpp"

#include <cmath>
#include "okay/Math/Vec2.hpp"
#include "okay/Math/Mathf.hpp"
#include "okay/Input/Input.hpp"
#include "okay/Input/Haptics.hpp"
#include "okay/Input/InputHost.hpp"
#include "okay/Input/InputRecorder.hpp"
#include "../../../okayinput/src/Input.cpp"
#include "../../../okayinput/src/InputRecorder.cpp"
#include "../../../okayinput/src/DeviceModel.cpp"
#include "../../../okayinput/src/InputHost.cpp"
#include "../../../okayinput/src/GamepadInfo.cpp"
#include "../../../okayinput/src/Haptics.cpp"

#include "compare_util.hpp"

#include <cstdint>
#include <cstdio>
#include <limits>
#include <string>
#include <vector>

using namespace okay;

struct PadFrameC { bool connected; float ax, ay, rx, ry, lt, rt; uint32_t mask; };
static_assert(sizeof(PadFrameC) == 32, "recorder.okay's PadFrame has this layout");

extern "C" {
OKAY_C uint64_t okay_input_rec_new();
OKAY_C void okay_input_rec_free(uint64_t h);
OKAY_C void okay_input_rec_start_recording(uint64_t h);
OKAY_C void okay_input_rec_stop_recording(uint64_t h);
OKAY_C void okay_input_rec_clear(uint64_t h);
OKAY_C void okay_input_rec_stop_playback(uint64_t h);
OKAY_C void okay_input_rec_set_seed(uint64_t h, uint64_t seed);
OKAY_C void okay_input_rec_set_note(uint64_t h, const uint8_t* t, uint64_t n);
OKAY_C void okay_input_rec_end_frame(uint64_t h, float dt, float mx, float my, uint32_t mask, float wheel, const uint8_t* keys,
                                     uint64_t nk, const PadFrameC* pads, uint64_t np);
OKAY_C int64_t okay_input_rec_begin_frame(uint64_t h);
OKAY_C uint64_t okay_input_rec_text(uint64_t h, uint8_t* out, uint64_t room);
OKAY_C bool okay_input_rec_start_playback(uint64_t h, const uint8_t* t, uint64_t n);
OKAY_C uint64_t okay_input_rec_dump(uint64_t h, uint8_t* out, uint64_t room);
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

// The C++ recorder written the way recorder_c.okay's Dump writes the port's.
void Hex(std::string& s, float f) {
    char b[16];
    std::snprintf(b, sizeof b, " %08x", Bits(f));
    s += b;
}
std::string DumpC() {
    std::string s = std::string(g_recording ? "1" : "0") + (g_playing ? "1" : "0") + (g_finished ? "1" : "0") + " " +
                    std::to_string(g_at) + " " + std::to_string(g_seed) + " note=" + g_note + "\n";
    for (const Frame& f : g_frames) {
        s += "f";
        Hex(s, f.dt);
        Hex(s, f.mouse.x);
        Hex(s, f.mouse.y);
        s += " " + std::to_string(f.mouseMask);
        Hex(s, f.wheel);
        s += " k";
        for (unsigned char k : f.keys) s += " " + std::to_string((int)k);
        for (const PadFrame& p : f.pads) {
            s += std::string(" |") + (p.connected ? "1" : "0");
            Hex(s, p.axis.x);
            Hex(s, p.axis.y);
            Hex(s, p.right.x);
            Hex(s, p.right.y);
            Hex(s, p.lt);
            Hex(s, p.rt);
            s += " " + std::to_string(p.mask);
        }
        s += "\n";
    }
    return s;
}

float Num(InputRandom& r) {
    switch (r.Below(r.Below(4) == 0 ? 16 : 40)) {   // now and then a NaN or infinity, which no text reads back
    case 0: return std::numeric_limits<float>::quiet_NaN();
    case 1: return std::numeric_limits<float>::infinity();
    case 2: return -std::numeric_limits<float>::infinity();
    case 3: return -0.0f;
    case 4: return 1e-40f;
    case 5: return 3.0e38f;
    case 6: return RandIn(r, -1e7f, 1e7f);
    case 7: return (float)(int)r.Below(2000) - 1000.0f;
    case 8: return 0.0f;
    default: return RandIn(r, -1.0f, 1.0f);
    }
}

// A random frame, put in on both sides (the C++ as its EndFrame keeps one).
void AddFrame(InputRandom& r, uint64_t h) {
    Frame f;
    f.dt = r.Below(4) ? 1.0f / 60.0f : Num(r);
    f.mouse.x = Num(r);
    f.mouse.y = Num(r);
    f.mouseMask = r.Below(3) ? r.Below(32) : (uint32_t)r.Next();
    f.wheel = r.Below(3) ? 0.0f : Num(r);
    for (uint32_t k = 0, n = r.Below(6); k < n; ++k) f.keys.push_back((unsigned char)r.Below(256));
    PadFrameC pc[8] = {};
    for (int p = 0; p < 8; ++p) {
        if (r.Below(3)) continue;
        PadFrame& pf = f.pads[p];
        pf.connected = r.Below(4) != 0;
        pf.axis.x = Num(r);
        pf.axis.y = Num(r);
        pf.right.x = Num(r);
        pf.right.y = Num(r);
        pf.lt = Num(r);
        pf.rt = Num(r);
        pf.mask = r.Below(3) ? 0u : r.Below(2) ? r.Below(1u << 17) : (uint32_t)r.Next();
        pc[p] = PadFrameC{pf.connected, pf.axis.x, pf.axis.y, pf.right.x, pf.right.y, pf.lt, pf.rt, pf.mask};
    }
    if (InputRecorder::Recording()) g_frames.push_back(f);
    okay_input_rec_end_frame(h, f.dt, f.mouse.x, f.mouse.y, f.mouseMask, f.wheel, f.keys.data(), f.keys.size(), pc, 8);
}

std::string RandNote(InputRandom& r) {
    static const std::vector<std::string> kNotes = {"", "scenes/level1.okscene", "a note\nwith a line", "  spaced  ", "x|y",
                                                    "\t", std::string("zero\0byte", 9)};
    return Pick(r, kNotes);
}

// One line of right and wrong pieces.
std::string RandomLine(InputRandom& r) {
    static const std::vector<std::string> kNums = {"0", "1", "-1", "+2", "0.016667", "1e", "1e+", "1e-", "1e5", "1E-50",
                                                   "1e999", "-1e999", "+.", ".", ".5", "5.", "00012", "000", "0x1F", "inf",
                                                   "nan", "-0", "3.4028235e38", "3.4028236e38", "1e-46", "1.5e-45",
                                                   "4294967295", "4294967296", "-4294967295", "2147483647", "2147483648",
                                                   "-2147483648", "-2147483649", "99999999999999999999", "12abc", "1.2.3",
                                                   "1e2e3", "1e5.5", "1.5e2.5", "--1", "+-1", "255", "256", "-5", "e5", "0e0", "1e+05"};
    static const std::vector<std::string> kGaps = {" ", "  ", "\t", "\r", "\v", "\f", " \t "};
    static const std::vector<std::string> kWords = {"f", "m", "k", "|", "p0", "p7", "p8", "p9", "p", "px", "p10", "q1", "x"};
    std::string t;
    const uint32_t shape = r.Below(3);
    if (shape == 0) {   // a frame line with odd numbers (in the head mostly ones that read, so the keys and pads are reached)
        static const std::vector<std::string> kGood = {"0", "1", "0.016667", "-2.5", "3", "1e2", "4294967295", "-1", "7"};
        const bool good = r.Below(2) == 0;
        t = "f";
        t += Pick(r, kGaps);
        t += good ? Pick(r, kGood) : Pick(r, kNums);
        t += Pick(r, kGaps);
        t += r.Below(8) ? "m" : Pick(r, kWords);
        for (int i = 0; i < 4; ++i) {
            t += Pick(r, kGaps);
            t += good ? Pick(r, kGood) : Pick(r, kNums);
        }
        t += Pick(r, kGaps);
        t += r.Below(8) ? "k" : Pick(r, kWords);
        for (uint32_t i = 0, n = r.Below(5); i < n; ++i) {
            t += Pick(r, kGaps);
            t += Pick(r, kNums);
        }
        for (uint32_t i = 0, n = r.Below(4); i < n; ++i) {
            t += r.Below(2) ? " | " : "|";
            t += r.Below(6) ? "p" + std::to_string(r.Below(10)) : Pick(r, kWords);
            for (uint32_t j = 0, m = 7 + r.Below(3); j < m; ++j) {
                t += Pick(r, kGaps);
                t += Pick(r, kNums);
            }
        }
    } else if (shape == 1) {
        t = r.Below(2) ? "seed " : "note ";
        t += Pick(r, kNums);
        if (r.Below(3) == 0) t += Pick(r, kNums);
    } else {
        for (uint32_t i = 0, n = 1 + r.Below(8); i < n; ++i) {
            t += r.Below(2) ? Pick(r, kWords) : Pick(r, kNums);
            t += Pick(r, kGaps);
        }
    }
    return t;
}
std::string RandomText(InputRandom& r) {
    static const std::vector<std::string> kHeads = {"okayinputrec 1", "okayinputrec 2", "okayinputrec  1", "okayinputrec 1x",
                                                    "okayinputrec +1", "okayinputrec", "okayinputrec 01", "OKAYINPUTREC 1",
                                                    "okayinputrec 4294967297", ""};
    std::string t = r.Below(4) ? "okayinputrec 1" : Pick(r, kHeads);
    t += "\n";
    for (uint32_t i = 0, n = r.Below(12); i < n; ++i) {
        t += RandomLine(r);
        t += "\n";
    }
    if (r.Below(4) == 0 && !t.empty()) t.pop_back();
    return t;
}

const char kOthers[] = "0123456789 .+-eE|pkmf\t\r\n";

void Compare(int& compared, int& bad, int& read) {
    InputRandom r(0x2EC0u);
    for (int i = 0; i < 6000; ++i) {
        InputRecorder::StopPlayback();
        InputRecorder::StopRecording();
        InputRecorder::Clear();
        g_seed = 0;
        g_note.clear();
        const uint64_t h = okay_input_rec_new();
        // Record a little.
        if (r.Below(6)) {
            InputRecorder::StartRecording();
            okay_input_rec_start_recording(h);
        }
        for (uint32_t k = 0, n = 1 + r.Below(8); k < n; ++k) {
            AddFrame(r, h);
            if (r.Below(10) == 0) { InputRecorder::StopRecording(); okay_input_rec_stop_recording(h); }
        }
        if (r.Below(2)) {
            const uint64_t seed = r.Below(3) ? r.Below(1000) : r.Next();
            InputRecorder::SetSeed(seed);
            okay_input_rec_set_seed(h, seed);
        }
        if (r.Below(2)) {
            const std::string note = RandNote(r);
            InputRecorder::SetNote(note);
            okay_input_rec_set_note(h, U(note), note.size());
        }
        const std::string text = InputRecorder::Text();
        ++compared;
        if (!SameTextShown(text, Text([&](uint8_t* b, uint64_t n) { return okay_input_rec_text(h, b, n); }), "text", i)) ++bad;
        ++compared;
        if (!SameTextShown(DumpC(), Text([&](uint8_t* b, uint64_t n) { return okay_input_rec_dump(h, b, n); }), "recording", i)) ++bad;
        // Read a text back: the one written, damaged, or made of odd pieces.
        std::string t = text;
        const uint32_t how = r.Below(4);
        if (how == 1) t = DamagedText(r, t, kOthers, sizeof kOthers - 1, true);
        if (how == 2) t = RandomText(r);
        if (how == 3) {
            t = RandomText(r);
            t = DamagedText(r, t, kOthers, sizeof kOthers - 1, true);
            if (!t.empty() && r.Below(3) == 0) t[r.Below((uint32_t)t.size())] = '\0';
        }
        const bool okC = InputRecorder::StartPlayback(t);
        const bool okO = okay_input_rec_start_playback(h, U(t), t.size());
        read += okC;
        ++compared;
        if (!SameIntShown(okC, okO, "read", i)) {
            ++bad;
            if (bad < 12) std::printf("    text [%s]\n", ShownBytes(t).c_str());
        }
        ++compared;
        if (!SameTextShown(DumpC(), Text([&](uint8_t* b, uint64_t n) { return okay_input_rec_dump(h, b, n); }), "read recording", i)) {
            ++bad;
            if (bad < 12) std::printf("    text [%s]\n", ShownBytes(t).c_str());
        }
        // Play some of it.
        for (int step = 0, n = (int)r.Below(12); step < n; ++step) {
            const uint32_t what = r.Below(12);
            if (what == 0) { InputRecorder::StopPlayback(); okay_input_rec_stop_playback(h); }
            else if (what == 1) { InputRecorder::Clear(); okay_input_rec_clear(h); }
            else {
                const std::size_t before = g_at;
                const bool playing = g_playing && g_at < g_frames.size();
                InputRecorder::BeginFrame(1.0f / 60.0f);
                const long long c = playing ? (long long)before : -1;
                ++compared;
                if (!SameIntShown(c, okay_input_rec_begin_frame(h), "begin frame", i * 20 + step)) ++bad;
            }
            ++compared;
            if (!SameTextShown(DumpC(), Text([&](uint8_t* b, uint64_t n) { return okay_input_rec_dump(h, b, n); }), "playback", i * 20 + step))
                ++bad;
        }
        okay_input_rec_free(h);
    }
}

void Timing() {
    if (!TimingWanted()) return;
    InputRandom r(0x5u);
    const uint64_t h = okay_input_rec_new();
    InputRecorder::Clear();
    InputRecorder::StartRecording();
    okay_input_rec_start_recording(h);
    for (int i = 0; i < 600; ++i) AddFrame(r, h);
    const std::string text = InputRecorder::Text();
    volatile bool sink = false;
    const double c = BestSeconds([&]() { sink = InputRecorder::StartPlayback(text); });
    const double o = BestSeconds([&]() { sink = okay_input_rec_start_playback(h, U(text), text.size()); });
    TimingLine("read recording", c, o, 600.0, "frame");
    std::string w;
    const double c2 = BestSeconds([&]() { w = InputRecorder::Text(); });
    const double o2 = BestSeconds([&]() { w = Text([&](uint8_t* b, uint64_t n) { return okay_input_rec_text(h, b, n); }); });
    TimingLine("write recording", c2, o2, 600.0, "frame");
    okay_input_rec_free(h);
}

}  // namespace

int main() {
    int compared = 0, bad = 0, read = 0;
    Compare(compared, bad, read);
    ReportCount("recordings", compared, bad);
    std::printf("texts read: %d of 6000\n", read);
    Timing();
    std::printf(DifferTotal() == 0 ? "identical\n" : "DIFFERENT\n");
    return 0;
}
