#include "okay/Input/InputRecorder.hpp"
#include "okay/Input/Input.hpp"
#include "okay/Core/NumberParse.hpp"
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace okay {

namespace {

struct PadFrame { bool connected = false; Vec2 axis, right; float lt = 0, rt = 0; unsigned mask = 0; };
struct Frame {
    float dt = 0;
    std::vector<unsigned char> keys;       // held key codes
    Vec2 mouse; unsigned mouseMask = 0; float wheel = 0;
    PadFrame pads[Input::kMaxGamepads];
};

std::vector<Frame> g_frames;
bool g_recording = false, g_playing = false, g_finished = false;
std::size_t g_at = 0;
std::uint64_t g_seed = 0;
std::string g_note;

// A recording's frame line read field by field, as std::istringstream's >> reads it in the C locale (libstdc++'s
// rules), but by our own code: the C library and the standard library under it read numbers differently on Windows
// (numparse, okay/Core/NumberParse.hpp), and a recording must play back the same everywhere. The OkayScript port
// (okayscript/engine/okayinput/recorder.okay) reads with the same rules.
struct FieldReader {
    std::string_view s;
    std::size_t pos = 0;
    bool failed = false, ended = false;
    static bool Space(unsigned char c) { return c == ' ' || (c >= 9 && c <= 13); }
    static bool IsDigit(unsigned char c) { return c >= '0' && c <= '9'; }
    // The sentry: nothing is read once a read failed or the end was met; white space is skipped; the end fails.
    bool Start() {
        if (failed || ended) { failed = true; return false; }
        while (pos < s.size() && Space((unsigned char)s[pos])) ++pos;
        if (pos >= s.size()) { failed = ended = true; return false; }
        return true;
    }
    void Word(std::string& out) {
        if (!Start()) return;
        const std::size_t a = pos;
        while (pos < s.size() && !Space((unsigned char)s[pos])) ++pos;
        if (pos >= s.size()) ended = true;
        out.assign(s.substr(a, pos - a));
    }
    // A sign and decimal digits; `over` when the magnitude passed `limit`. Fails when no digit came.
    std::uint64_t Magnitude(std::uint64_t limit, bool& negative, bool& over) {
        negative = over = false;
        if (s[pos] == '+' || s[pos] == '-') { negative = s[pos] == '-'; ++pos; }
        std::uint64_t m = 0;
        bool any = false;
        for (; pos < s.size() && IsDigit((unsigned char)s[pos]); ++pos) {
            const std::uint64_t d = (std::uint64_t)(s[pos] - '0');
            any = true;
            if (m > limit / 10) over = true;
            else { m *= 10; if (m > limit - d) over = true; m += d; }
        }
        if (pos >= s.size()) ended = true;
        if (!any) failed = true;
        return m;
    }
    // >> int (libstdc++ reads a long, then fails a value outside int).
    void Int(int& out) {
        if (!Start()) return;
        bool negative = false, over = false;
        const std::uint64_t m = Magnitude(s[pos] == '-' ? (std::uint64_t)INT64_MAX + 1 : (std::uint64_t)INT64_MAX, negative, over);
        if (failed) { out = 0; return; }
        if (over || (negative ? m > (std::uint64_t)INT32_MAX + 1 : m > (std::uint64_t)INT32_MAX)) {
            failed = true;
            out = negative ? INT32_MIN : INT32_MAX;
            return;
        }
        out = negative ? (int)(0 - (std::int64_t)m) : (int)m;
    }
    // >> unsigned: a minus wraps; too large is the largest value and fails.
    void Unsigned(unsigned& out) {
        if (!Start()) return;
        bool negative = false, over = false;
        const std::uint64_t m = Magnitude(UINT32_MAX, negative, over);
        if (failed) { out = 0; return; }
        if (over) { failed = true; out = UINT32_MAX; return; }
        out = negative ? 0u - (unsigned)m : (unsigned)m;
    }
    // >> float: the characters a decimal number may use are gathered (a sign, leading zeros as one, digits, one point,
    // one 'e' after a digit with a sign after it), then read whole as strtof would: not all of them fails with 0; a value
    // too large for a float fails with the largest float of its sign.
    void Float(float& out) {
        if (!Start()) return;
        std::string x;
        bool end = false;
        if (s[pos] == '+' || s[pos] == '-') { x += s[pos]; if (++pos >= s.size()) end = true; }
        bool mantissa = false;
        while (!end && s[pos] == '0') {
            if (!mantissa) { x += '0'; mantissa = true; }
            if (++pos >= s.size()) end = true;
        }
        bool point = false, sci = false;
        while (!end) {
            const char c = s[pos];
            if (IsDigit((unsigned char)c)) { x += c; mantissa = true; }
            else if (c == '.' && !point && !sci) { x += '.'; point = true; }
            else if ((c == 'e' || c == 'E') && !sci && mantissa) {
                x += 'e';
                sci = true;
                if (++pos >= s.size()) { end = true; break; }
                if (s[pos] == '+' || s[pos] == '-') x += s[pos];
                else continue;
            } else break;
            if (++pos >= s.size()) end = true;
        }
        if (end) ended = true;
        float v = 0;
        bool range = false;
        if (x.empty() || numparse::ReadFloat(x, v, &range) != x.size()) {
            out = 0;
            failed = true;
        } else if (range && std::isinf(v)) {
            out = v > 0 ? FLT_MAX : -FLT_MAX;
            failed = true;
        } else {
            out = v;
        }
    }
};

} // namespace

// The recorder reads and writes Input's own state; Input names it a friend.
struct InputRecorderAccess {
    static void Capture(Frame& f) {
        // (a letter held only because its arrow is is not recorded: Apply adds it again, as FeedKeys does)
        for (int i = 0; i < 256; ++i)
            if (Input::s_current[(std::size_t)i] && !Input::s_aliasOnly[(std::size_t)i]) f.keys.push_back((unsigned char)i);
        f.mouse = Input::s_mousePos; f.mouseMask = Input::s_mouseCurrent; f.wheel = Input::s_mouseWheel;
        for (int p = 0; p < Input::kMaxGamepads; ++p) {
            const Input::PadState& s = Input::s_pads[p];
            f.pads[p] = {s.connected, s.axis, s.right, s.trigger[0], s.trigger[1], s.current};
        }
    }
    static void Apply(const Frame& f, const Frame* before) {
        Input::s_previous.fill(false);
        if (before) for (unsigned char k : before->keys) Input::s_previous[k] = true;
        {   // the arrows' W A S D letters, as Apply adds them below
            const unsigned char arrowLetter[4][2] = {{(unsigned char)Input::KeyUp, 'w'}, {(unsigned char)Input::KeyLeft, 'a'},
                                                     {(unsigned char)Input::KeyDown, 's'}, {(unsigned char)Input::KeyRight, 'd'}};
            for (const auto& al : arrowLetter) if (Input::s_previous[al[0]]) Input::s_previous[al[1]] = true;
        }
        Input::s_current.fill(false);
        for (unsigned char k : f.keys) Input::s_current[k] = true;
        Input::ApplyArrowAliases();
        Input::s_mousePrevPos = before ? before->mouse : f.mouse;
        Input::s_mousePos = f.mouse; Input::s_mouseFed = true;
        Input::s_mousePrevious = before ? before->mouseMask : 0u;
        Input::s_mouseCurrent = f.mouseMask;
        Input::s_mouseWheel = f.wheel;
        for (int p = 0; p < Input::kMaxGamepads; ++p) {
            Input::PadState& s = Input::s_pads[p];
            const PadFrame& pf = f.pads[p];
            s.connected = pf.connected; s.axis = pf.axis; s.right = pf.right;
            s.trigger[0] = pf.lt; s.trigger[1] = pf.rt;
            s.previous = before ? before->pads[p].mask : 0u;
            s.current = pf.mask;
        }
    }
};

void InputRecorder::Clear() { g_frames.clear(); g_at = 0; g_finished = false; }
void InputRecorder::StartRecording() { g_playing = false; g_recording = true; Clear(); }
void InputRecorder::StopRecording() { g_recording = false; }
bool InputRecorder::Recording() { return g_recording; }
std::size_t InputRecorder::FrameCount() { return g_frames.size(); }
std::size_t InputRecorder::PlaybackFrame() { return g_at; }
bool InputRecorder::Playing() { return g_playing; }
bool InputRecorder::Finished() { return g_finished; }
void InputRecorder::StopPlayback() { g_playing = false; g_finished = false; }
void InputRecorder::SetSeed(std::uint64_t s) { g_seed = s; }
std::uint64_t InputRecorder::Seed() { return g_seed; }
void InputRecorder::SetNote(const std::string& n) { g_note = n; }
std::string InputRecorder::Note() { return g_note; }

void InputRecorder::BeginFrame(float) {
    if (!g_playing) return;
    if (g_at >= g_frames.size()) { g_finished = true; g_playing = false; return; }
    InputRecorderAccess::Apply(g_frames[g_at], g_at > 0 ? &g_frames[g_at - 1] : nullptr);
    ++g_at;
    if (g_at >= g_frames.size()) g_finished = true;
}

void InputRecorder::EndFrame(float dt) {
    if (!g_recording) return;
    Frame f; f.dt = dt;
    InputRecorderAccess::Capture(f);
    g_frames.push_back(std::move(f));
}

std::string InputRecorder::Text() {
    std::ostringstream o;
    o << "okayinputrec 1\nseed " << g_seed << "\nnote " << g_note << "\nframes " << g_frames.size() << "\n";
    for (const Frame& f : g_frames) {
        // "%g" through numparse::GText: NaN written the same on every platform
        o << "f " << numparse::GText(f.dt) << " m " << numparse::GText(f.mouse.x) << ' ' << numparse::GText(f.mouse.y) << ' '
          << f.mouseMask << ' ' << numparse::GText(f.wheel) << " k";
        for (unsigned char k : f.keys) o << ' ' << (int)k;
        for (int p = 0; p < Input::kMaxGamepads; ++p) {
            const PadFrame& pf = f.pads[p];
            if (!pf.connected && pf.mask == 0) continue;
            o << " | p" << p << ' ' << (pf.connected ? 1 : 0);
            for (float v : {pf.axis.x, pf.axis.y, pf.right.x, pf.right.y, pf.lt, pf.rt}) o << ' ' << numparse::GText(v);
            o << ' ' << pf.mask;
        }
        o << "\n";
    }
    return o.str();
}

bool InputRecorder::StartPlayback(const std::string& text) {
    std::istringstream in(text);
    std::string line;
    if (!std::getline(in, line) || line.rfind("okayinputrec ", 0) != 0 ||
        numparse::Atoi(std::string_view(line).substr(13)) != 1) return false;
    std::vector<Frame> frames;
    std::uint64_t seed = 0; std::string note;
    while (std::getline(in, line)) {
        if (line.rfind("seed ", 0) == 0) { numparse::ReadULong(std::string_view(line).substr(5), seed); continue; }
        if (line.rfind("note ", 0) == 0) { note.assign(line, 5, std::string::npos); continue; }
        if (line.rfind("f ", 0) != 0) continue;
        Frame f;
        const std::size_t bar = line.find('|');
        FieldReader head{std::string_view(line).substr(0, bar)};
        std::string tag, mtag, ktag;
        head.Word(tag); head.Float(f.dt); head.Word(mtag); head.Float(f.mouse.x); head.Float(f.mouse.y);
        head.Unsigned(f.mouseMask); head.Float(f.wheel); head.Word(ktag);
        if (mtag != "m" || ktag != "k") return false;
        for (;;) {
            int k = 0;
            head.Int(k);
            if (head.failed) break;
            if (k >= 0 && k < 256) f.keys.push_back((unsigned char)k);
        }
        std::size_t at = bar;
        while (at != std::string::npos) {
            const std::size_t next = line.find('|', at + 1);
            FieldReader ps{std::string_view(line).substr(at + 1, next == std::string::npos ? std::string::npos : next - at - 1)};
            std::string pt; int conn = 0;
            PadFrame pf;
            ps.Word(pt); ps.Int(conn); ps.Float(pf.axis.x); ps.Float(pf.axis.y); ps.Float(pf.right.x); ps.Float(pf.right.y);
            ps.Float(pf.lt); ps.Float(pf.rt); ps.Unsigned(pf.mask);
            if (!ps.failed && pt.size() == 2 && pt[0] == 'p') {
                const int idx = pt[1] - '0';
                pf.connected = conn != 0;
                if (idx >= 0 && idx < Input::kMaxGamepads) f.pads[idx] = pf;
            }
            at = next;
        }
        frames.push_back(std::move(f));
    }
    g_frames = std::move(frames);
    g_seed = seed; g_note = note;
    g_recording = false; g_playing = !g_frames.empty(); g_finished = false; g_at = 0;
    return !g_frames.empty();
}

} // namespace okay
