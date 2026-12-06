// A comparative port (docs/scripting/okayscript_systems_design.md section 88): the engine's pull-based timers
// (engine/include/okay/Core/Countdown.hpp: okay::Countdown and okay::Cooldown) against their OkayScript port
// (okayscript/engine/core/countdown.okay), through the export in countdown_c.okay. Inputs: generated lists of operations
// (start, tick, pause, extend, consume, use, reduce, load a save with any fields missing...) with every kind of number
// (0, -0, tiny, a frame at 30/60/144 fps, huge, past the cap, subnormal, infinities, NaN, random bits), and long runs
// (a day-long and a week-long countdown ticked at 1/60 s, a cooldown held down for minutes at several frame rates).
// After every operation both sides print every answer and the saved fields, floats as bits: the same text. Our own code.
#include "c_abi.hpp"
#include "okay/Core/Countdown.hpp"

#include "compare_util.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

extern "C" {
OKAY_C uint64_t okay_countdown_run(const uint8_t* ops, uint64_t n, uint8_t* out, uint64_t room);
}

namespace {

InputRandom rnd(0x3C6EF372FE94F82BULL);

// What Save writes; Load's reader over the same fields (each may be missing).
struct Fields {
    bool has[6] = {false, false, false, false, false, false};   // duration remaining state paused overshoot credit
    float duration = 0, remaining = 0, overshoot = 0, credit = 0;
    int state = 0;
    bool paused = false;
};

struct Writer {
    Fields* f;
    void Float(const char* name, float v) {
        if (!std::strcmp(name, "duration")) { f->has[0] = true; f->duration = v; }
        else if (!std::strcmp(name, "remaining")) { f->has[1] = true; f->remaining = v; }
        else if (!std::strcmp(name, "overshoot")) { f->has[4] = true; f->overshoot = v; }
        else if (!std::strcmp(name, "credit")) { f->has[5] = true; f->credit = v; }
    }
    void Int(const char*, int v) { f->has[2] = true; f->state = v; }
    void Bool(const char*, bool v) { f->has[3] = true; f->paused = v; }
};

struct Reader {
    const Fields* f;
    float Float(const char* name, float def) const {
        if (!std::strcmp(name, "duration")) return f->has[0] ? f->duration : def;
        if (!std::strcmp(name, "remaining")) return f->has[1] ? f->remaining : def;
        if (!std::strcmp(name, "overshoot")) return f->has[4] ? f->overshoot : def;
        if (!std::strcmp(name, "credit")) return f->has[5] ? f->credit : def;
        return def;
    }
    int Int(const char*, int def) const { return f->has[2] ? f->state : def; }
    bool Bool(const char*, bool def) const { return f->has[3] ? f->paused : def; }
};

void Hex(float v, std::string& s) {
    char b[16];
    std::snprintf(b, sizeof b, " %x", Bits(v));
    s += b;
}

void DumpFields(const Fields& f, std::string& s) {
    s += " [";
    if (f.has[0]) Hex(f.duration, s);
    if (f.has[1]) Hex(f.remaining, s);
    if (f.has[2]) s += " " + std::to_string(f.state);
    if (f.has[3]) s += f.paused ? " 1" : " 0";
    if (f.has[4]) Hex(f.overshoot, s);
    if (f.has[5]) { s += " c"; Hex(f.credit, s); }
    s += " ]";
}

// The operations, read as countdown_c.okay reads them.
struct OpReader {
    const std::string& ops;
    size_t at = 0;
    uint8_t Byte() { uint8_t b = at < ops.size() ? uint8_t(ops[at]) : 0; ++at; return b; }
    uint32_t U32() { uint32_t v = 0; for (int k = 0; k < 4; ++k) v |= uint32_t(Byte()) << (8 * k); return v; }
    float F32() { uint32_t b = U32(); float f; std::memcpy(&f, &b, 4); return f; }
    Fields Record() {
        Fields f;
        uint8_t mask = Byte();
        for (int k = 0; k < 6; ++k) f.has[k] = (mask >> k) & 1;
        f.duration = F32(); f.remaining = F32(); f.overshoot = F32(); f.credit = F32();
        f.state = int32_t(U32());
        f.paused = Byte() != 0;
        return f;
    }
};

std::string RunCpp(const std::string& ops) {
    OpReader r{ops};
    okay::Countdown c;
    okay::Cooldown w;
    std::string s;
    while (r.at < ops.size()) {
        uint8_t op = r.Byte();
        int result = 2;
        switch (op) {
        case 'a': c = okay::Countdown(); break;
        case 'b': c = okay::Countdown(r.F32()); break;
        case 'S': c.Start(r.F32()); break;
        case 'R': c.Restart(); break;
        case 'X': c.Stop(); break;
        case 'P': c.Pause(); break;
        case 'U': c.Resume(); break;
        case 'E': c.Extend(r.F32()); break;
        case 'T': result = c.Tick(r.F32()) ? 1 : 0; break;
        case 'C': result = c.Consume() ? 1 : 0; break;
        case 'L': { Fields f = r.Record(); c.Load(Reader{&f}); break; }
        case 'n': w = okay::Cooldown(); break;
        case 'o': w = okay::Cooldown(r.F32()); break;
        case 'D': w.SetDuration(r.F32()); break;
        case 'u': result = w.TryUse() ? 1 : 0; break;
        case 'g': w.Trigger(); break;
        case 'r': w.Reset(); break;
        case 'd': w.Reduce(r.F32()); break;
        case 'p': w.SetPaused(r.Byte() != 0); break;
        case 't': w.Tick(r.F32()); break;
        case 'l': { Fields f = r.Record(); w.Load(Reader{&f}); break; }
        default: result = 3;
        }
        s += std::to_string(result) + " ";
        s += c.Done() ? '1' : '0';
        s += c.Active() ? '1' : '0';
        s += c.Running() ? '1' : '0';
        s += c.Paused() ? '1' : '0';
        s += std::to_string(int(c.GetState()));
        Hex(c.Duration(), s); Hex(c.Remaining(), s); Hex(c.Elapsed(), s); Hex(c.Progress(), s); Hex(c.Overshoot(), s);
        Fields cf; c.Save(Writer{&cf}); DumpFields(cf, s);
        s += " | ";
        s += w.Ready() ? '1' : '0';
        s += w.Paused() ? '1' : '0';
        Hex(w.Duration(), s); Hex(w.Remaining(), s); Hex(w.Progress(), s);
        Fields wf; w.Save(Writer{&wf}); DumpFields(wf, s);
        s += "\n";
    }
    return s;
}

std::string RunOkay(const std::string& ops) {
    std::string out(4096, '\0');
    uint64_t n = okay_countdown_run(reinterpret_cast<const uint8_t*>(ops.data()), ops.size(), reinterpret_cast<uint8_t*>(&out[0]), out.size());
    if (n > out.size()) {
        out.assign(size_t(n), '\0');
        okay_countdown_run(reinterpret_cast<const uint8_t*>(ops.data()), ops.size(), reinterpret_cast<uint8_t*>(&out[0]), out.size());
    }
    out.resize(size_t(n));
    return out;
}

bool Check(const std::string& ops, const char* what) {
    std::string a = RunCpp(ops), b = RunOkay(ops);
    if (a == b) return true;
    static int shown = 0;
    if (shown++ < 6) {
        size_t k = 0;
        while (k < a.size() && k < b.size() && a[k] == b[k]) ++k;
        size_t line = a.rfind('\n', k == 0 ? 0 : k - 1);
        line = line == std::string::npos ? 0 : line + 1;
        std::printf("  %s (%zu bytes of operations), first difference:\n    C++        %s\n    OkayScript %s\n", what, ops.size(),
                    a.substr(line, a.find('\n', line) - line).c_str(), b.substr(line, b.find('\n', line) - line).c_str());
    }
    return false;
}

void PutF(std::string& s, float f) {
    uint32_t b = Bits(f);
    for (int k = 0; k < 4; ++k) s += char((b >> (8 * k)) & 0xFF);
}

float FromBits(uint32_t b) { float f; std::memcpy(&f, &b, 4); return f; }

float Number() {
    switch (rnd.Below(16)) {
    case 0: return 0.0f;
    case 1: return -0.0f;
    case 2: return 1.0f / 60.0f;
    case 3: return 1.0f / 144.0f;
    case 4: return 1.0f / 30.0f;
    case 5: return 0.25f;
    case 6: return float(rnd.Below(5));
    case 7: return 1.0e9f * (rnd.Below(2) ? 1.0f : 2.0f);
    case 8: return FromBits(rnd.Below(2) ? 0x7F800000u : 0xFF800000u);          // infinities
    case 9: return FromBits(0x7FC00000u | rnd.Below(1000) | (rnd.Below(2) << 31)); // NaNs
    case 10: return -RandIn(rnd, 0.0f, 3.0f);
    case 11: return FromBits(1 + rnd.Below(0x7FFFFF));                             // subnormal
    case 12: return FromBits(uint32_t(rnd.Next() >> 32));                         // any bits
    case 13: return 86400.0f * float(1 + rnd.Below(7));
    default: return RandIn(rnd, 0.0f, 2.0f);
    }
}

void PutRecord(std::string& s) {
    s += char(rnd.Below(64));
    PutF(s, Number()); PutF(s, Number()); PutF(s, Number()); PutF(s, Number());
    uint32_t st = rnd.Below(6) == 0 ? uint32_t(rnd.Next() >> 32) : rnd.Below(4);
    for (int k = 0; k < 4; ++k) s += char((st >> (8 * k)) & 0xFF);
    s += char(rnd.Below(3));
}

std::string Ops() {
    static const char kWithFloat[] = "bSETTTTEodtttttd";
    static const char kPlain[] = "aRXPUCCnugrSTTt";
    std::string s;
    for (uint32_t i = 0, n = 1 + rnd.Below(40); i < n; ++i) {
        uint32_t pick = rnd.Below(20);
        if (pick < 9) { s += kWithFloat[rnd.Below(sizeof kWithFloat - 1)]; PutF(s, Number()); }
        else if (pick < 17) {
            char c = kPlain[rnd.Below(sizeof kPlain - 1)];
            s += c;
            if (c == 'S' || c == 'T' || c == 't') PutF(s, Number());
        }
        else if (pick == 17) { s += 'p'; s += char(rnd.Below(2)); }
        else if (pick == 18) { s += rnd.Below(2) ? 'L' : 'l'; PutRecord(s); }
        else { s += char(rnd.Next() >> 56); }   // any byte: an unknown operation, or one with its argument cut short
    }
    return s;
}

}  // namespace

int main() {
    {
        const int kCount = 30000;
        int bad = 0;
        for (int i = 0; i < kCount; ++i) bad += !Check(Ops(), "generated operations");
        ReportCount("generated operation lists", kCount, bad);
    }
    {
        // Long runs: a long countdown ticked a frame at a time (where float time would stall), a cooldown held down.
        int bad = 0, n = 0;
        const float rates[] = {1.0f / 30.0f, 1.0f / 60.0f, 1.0f / 144.0f, 0.1f, 0.013f};
        for (float rate : rates) {
            for (float seconds : {0.25f, 3.0f, 86400.0f, 604800.0f}) {
                std::string ops;
                ops += 'b'; PutF(ops, seconds);
                ops += 'o'; PutF(ops, seconds < 10.0f ? seconds : 0.25f);
                for (int k = 0; k < 3000; ++k) { ops += 'T'; PutF(ops, rate); ops += 't'; PutF(ops, rate); ops += 'u'; }
                bad += !Check(ops, "long run");
                ++n;
            }
        }
        ReportCount("long runs (3,000 ticks each)", n, bad);
    }
    if (TimingWanted()) {
        std::vector<std::string> in;
        for (int i = 0; i < 2000; ++i) in.push_back(Ops());
        volatile uint64_t sink = 0;
        double ta = BestSeconds([&] { for (auto& s : in) sink = sink + RunCpp(s).size(); });
        double tb = BestSeconds([&] { for (auto& s : in) sink = sink + RunOkay(s).size(); });
        TimingLine("timers run and dumped", ta, tb, double(in.size()), "list");
        (void)sink;
    }
    std::printf("%s\n", DifferTotal() ? "DIFFERENT" : "identical");
    return DifferTotal() ? 1 : 0;
}
