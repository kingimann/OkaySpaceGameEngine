// The engine's networking code that needs no socket (engine/src/Net/NetChannels.cpp: ChannelNameOk, OrderedEnd,
// SequencedTx, SequencedRx and the packet builders; engine/src/Net/NetDelta.cpp: pose quantizing and the delta
// snapshots with their acks; the server browser's packets of engine/src/Net/ServerQuery.cpp) against the OkayScript
// port (okayscript/engine/net/*.okay through the *_c.okay exports, compiled with `okayscript build --emit obj` and
// linked here).
// Channels: generated operation lists (pushes past the 32-message window and the 4,096-message backlog, resends at
// many frame times, acks, receives in and out of order, repeated and far ahead, sequenced numbers around the 32-bit
// wrap, bad channel names: empty, 65 bytes, with a newline or a zero byte, more than 64 channels) run on both sides;
// after every operation both write the same line, packets and texts in hex. The C++ keeps its channels in an
// unordered_map, so the order in which CollectResend and Unacked walk the channels is its hash order (the port walks
// them in the order they were first used): the lines of one resend or one Unacked are compared after a stable sort by
// channel, and Unacked with budgets that cut is only asked of lists that use one channel.
// Delta snapshots: random baselines and current poses (moves that fit 16 bits and that do not, new objects, extras
// that change, appear and go, ids of 0 to 70 bytes, more than 256 changes), encoded with the C++'s own walk order of
// the unordered_map, then decoded against the right baseline, the wrong one, and cut, flipped and random bytes: the
// bytes, the answers and every change must be the same. Quantizing: finite, huge, tiny, NaN and infinite values.
// With OKAY_INTEROP_TIMING=1 it also times both sides. Our own code.
#include "c_abi.hpp"
#include "../../../engine/src/Net/NetChannels.cpp"
#include "../../../engine/src/Net/NetDelta.cpp"

#include "compare_util.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

extern "C" {
OKAY_C uint64_t okay_netchan_run(const uint8_t* ops, uint64_t n, uint8_t* out, uint64_t room);
struct PoseC { float px, py, pz, qx, qy, qz, qw; };
OKAY_C uint64_t okay_netdelta_encode(const uint8_t* base, uint64_t nb, const uint8_t* cur, uint64_t nc, uint32_t snapId,
                                     double tick, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_netdelta_decode(const uint8_t* data, uint64_t n, const uint8_t* have, uint64_t nh, uint8_t* out,
                                     uint64_t room);
OKAY_C bool okay_netdelta_peek(const uint8_t* data, uint64_t n, uint32_t* baseline, uint32_t* snap);
OKAY_C uint64_t okay_netdelta_ack_encode(uint32_t snapId, uint8_t* out, uint64_t room);
OKAY_C bool okay_netdelta_ack_decode(const uint8_t* data, uint64_t n, uint32_t* snap);
OKAY_C void okay_netdelta_quantize(PoseC p, okay::net::QPose* out);
OKAY_C void okay_netdelta_dequantize(okay::net::QPose q, PoseC* out);
OKAY_C uint64_t okay_netdelta_bench_encode(const uint8_t* base, uint64_t nb, const uint8_t* cur, uint64_t nc, uint64_t reps);
OKAY_C uint64_t okay_netdelta_bench_decode(const uint8_t* data, uint64_t n, const uint8_t* have, uint64_t nh, uint64_t reps);
OKAY_C bool okay_netdelta_same_base(const uint8_t* a, uint64_t na, const uint8_t* b, uint64_t nb);
}

namespace {

using namespace okay::net;
using okay::Vec3;
using okay::Quat;

InputRandom rnd(0x6E657463686E6C31ULL);

// ---- the operation list ----------------------------------------------------------------------------------------------

struct Ops {
    std::vector<uint8_t> b;
    void U8(uint8_t v) { b.push_back(v); }
    void U32(uint32_t v) { for (int i = 0; i < 4; ++i) b.push_back(uint8_t(v >> (8 * i))); }
    void U64(uint64_t v) { U32(uint32_t(v)); U32(uint32_t(v >> 32)); }
    void F32(float f) { U32(Bits(f)); }
    void Chan(const std::string& c) { U8(uint8_t(c.size())); b.insert(b.end(), c.begin(), c.end()); }
    void Data(const std::string& d) { U32(uint32_t(d.size())); b.insert(b.end(), d.begin(), d.end()); }
};

struct OpReader {
    const std::vector<uint8_t>& b;
    size_t at = 0;
    uint8_t U8() { return at < b.size() ? b[at++] : (at++, 0); }
    uint32_t U32() { uint32_t v = 0; for (int i = 0; i < 4; ++i) v |= uint32_t(U8()) << (8 * i); return v; }
    uint64_t U64() { uint64_t lo = U32(); return lo | (uint64_t(U32()) << 32); }
    float F32() { uint32_t u = U32(); float f; std::memcpy(&f, &u, 4); return f; }
    std::string Bytes(size_t n) {
        std::string s;
        for (size_t i = 0; i < n && at < b.size(); ++i) s.push_back(char(b[at++]));
        return s;
    }
    std::string Chan() { return Bytes(U8()); }
    std::string Data() { return Bytes(U32()); }
};

void Hex(const uint8_t* p, size_t n, std::string& s) {
    static const char* d = "0123456789abcdef";
    s += ' ';
    if (!n) { s += '-'; return; }
    for (size_t i = 0; i < n; ++i) { s += d[p[i] >> 4]; s += d[p[i] & 15]; }
}
void Hex(const std::string& t, std::string& s) { Hex(reinterpret_cast<const uint8_t*>(t.data()), t.size(), s); }
void Hex(const std::vector<uint8_t>& t, std::string& s) { Hex(t.data(), t.size(), s); }
void Num(uint64_t v, std::string& s) { s += ' '; s += std::to_string(v); }
void Flag(bool v, std::string& s) { s += v ? " 1" : " 0"; }

// The C++ side of okay_netchan_run (channels_c.okay says what each operation writes).
std::string RunCpp(const std::vector<uint8_t>& ops) {
    OpReader r{ops};
    OrderedEnd o;
    SequencedTx tx;
    SequencedRx rx;
    std::string s;
    while (r.at < ops.size()) {
        const uint8_t op = r.U8();
        s += char(op);
        switch (op) {
        case 'P': {
            std::string c = r.Chan(), d = r.Data();
            uint64_t cookie = r.U64();
            Hex(o.Push(c, d, cookie), s);
            Num(o.Backlog(c), s);
            break;
        }
        case 'R': {
            float dt = r.F32();
            std::vector<std::vector<uint8_t>> due;
            o.CollectResend(dt, due);
            Num(due.size(), s);
            for (auto& p : due) {
                s += "\nr";
                size_t n = size_t(p[5]) | (size_t(p[6]) << 8);
                Hex(p.data() + 9, n, s);
                Hex(p, s);
            }
            break;
        }
        case 'A': { std::string c = r.Chan(); o.Ack(c, r.U32()); break; }
        case 'S': { std::string c = r.Chan(); Flag(o.Seen(c, r.U32()), s); break; }
        case 'V': {
            std::string c = r.Chan();
            uint32_t seq = r.U32();
            std::string d = r.Data();
            bool deliver = r.U8() != 0;
            uint32_t from = r.U32();
            std::vector<ChanMsg> msgs;
            uint32_t ack = 0;
            Flag(o.Receive(c, seq, d, deliver, from, msgs, ack), s);
            Num(ack, s);
            Num(msgs.size(), s);
            for (auto& m : msgs) { s += "\nm"; Num(m.from, s); Hex(m.channel, s); Hex(m.data, s); }
            break;
        }
        case 'B': { std::string c = r.Chan(); Num(o.Backlog(c), s); break; }
        case 'U': {
            uint64_t mm = r.U64(), mb = r.U64();
            std::vector<std::pair<std::string, std::string>> list;
            Num(o.Unacked(list, size_t(mm), size_t(mb)), s);
            Num(list.size(), s);
            for (auto& e : list) { s += "\nu"; Hex(e.first, s); Hex(e.second, s); }
            break;
        }
        case 'C': o.Clear(); tx.Clear(); rx.Clear(); break;
        case 'N': { std::string c = r.Chan(); Num(tx.Next(c), s); break; }
        case 'T': case 'X': {
            uint32_t from = r.U32();
            std::string c = r.Chan();
            uint32_t seq = r.U32();
            Flag(op == 'T' ? rx.IsStale(from, c, seq) : rx.Accept(from, c, seq), s);
            break;
        }
        case 'K': { std::string c = r.Chan(); Flag(ChannelNameOk(c), s); break; }
        case 'b': {
            uint32_t seq = r.U32();
            std::string c = r.Chan(), d = r.Data();
            Hex(BuildChanRel(seq, c, d, r.U64()), s);
            break;
        }
        case 'c': {
            std::string c = r.Chan();
            uint32_t ack = r.U32();
            Hex(BuildChanRelAck(c, ack, r.U64()), s);
            break;
        }
        case 'd': {
            uint32_t sender = r.U32(), seq = r.U32(), target = r.U32();
            std::string c = r.Chan(), d = r.Data();
            Hex(BuildChanSeq(sender, seq, target, c, d, r.U64()), s);
            break;
        }
        default: s += " ?";
        }
        s += '\n';
    }
    return s;
}

std::string RunOkay(const std::vector<uint8_t>& ops) {
    return BufferText([&](char* p, uint64_t room) {
        return okay_netchan_run(ops.data(), ops.size(), reinterpret_cast<uint8_t*>(p), room);
    });
}

// Runs of "r ..." or "u ..." lines stably sorted by their second word (the channel): the C++ walks its channels in
// hash order, the port in first-use order; within one channel both keep the same order.
std::string Canonical(const std::string& text) {
    std::vector<std::string> lines;
    for (size_t at = 0; at < text.size();) {
        size_t e = text.find('\n', at);
        if (e == std::string::npos) e = text.size();
        lines.push_back(text.substr(at, e - at));
        at = e + 1;
    }
    auto chan = [](const std::string& l) { size_t a = l.find(' ') + 1; return l.substr(a, l.find(' ', a) - a); };
    for (size_t i = 0; i < lines.size();) {
        const char k = lines[i].size() > 1 && lines[i][1] == ' ' ? lines[i][0] : 0;
        size_t j = i;
        while (j < lines.size() && (k == 'r' || k == 'u') && lines[j].size() > 1 && lines[j][0] == k && lines[j][1] == ' ') ++j;
        if (j > i + 1)
            std::stable_sort(lines.begin() + i, lines.begin() + j,
                             [&](const std::string& a, const std::string& b) { return chan(a) < chan(b); });
        i = j > i ? j : i + 1;
    }
    std::string out;
    for (auto& l : lines) { out += l; out += '\n'; }
    return out;
}

// ---- generating operation lists ----------------------------------------------------------------------------------------

std::string RandomBytes(size_t n, bool printable) {
    std::string s(n, '\0');
    for (auto& c : s) c = printable ? char('a' + rnd.Below(26)) : char(rnd.Next() >> 56);
    return s;
}

// A channel name: usually a good one from the pool; now and then a bad or edge one.
// With `badOnly` only names ChannelNameOk refuses (a one-channel list stays one channel).
std::string BadOrEdgeName(bool badOnly = false) {
    switch (badOnly ? (rnd.Below(2) ? 0 : 2 + rnd.Below(3)) : rnd.Below(7)) {
    case 0: return "";
    case 1: return RandomBytes(64, true);                    // the longest allowed
    case 2: return RandomBytes(65, true);                    // one too long
    case 3: { std::string s = RandomBytes(1 + rnd.Below(10), true); s[rnd.Below(uint32_t(s.size()))] = '\n'; return s; }
    case 4: { std::string s = RandomBytes(1 + rnd.Below(10), true); s[rnd.Below(uint32_t(s.size()))] = '\0'; return s; }
    case 5: return RandomBytes(1 + rnd.Below(64), false);    // any bytes (may hold a newline or zero)
    default: return RandomBytes(200, true);
    }
}

std::string Payload() {
    switch (rnd.Below(300)) {
    case 0: return RandomBytes(kChannelPayloadMax, false);       // the largest allowed
    case 1: return RandomBytes(kChannelPayloadMax + 1, false);   // one too large
    default: return RandomBytes(rnd.Below(5) == 0 ? 0 : rnd.Below(40), false);
    }
}

uint64_t Cookie() {
    switch (rnd.Below(4)) {
    case 0: case 1: return 0;
    case 2: return rnd.Below(1000) + 1;
    default: return rnd.Next();
    }
}

float Dt() {
    switch (rnd.Below(12)) {
    case 0: return 0.0f;
    case 1: return 1.0f / 60.0f;
    case 2: return 1.0f / 144.0f;
    case 3: return 0.25f;
    case 4: return 0.3f;
    case 5: return 0.1f;
    case 6: return -0.1f;
    case 7: return std::numeric_limits<float>::quiet_NaN();
    case 8: return std::numeric_limits<float>::infinity();
    case 9: return 1e-30f;
    default: return RandIn(rnd, 0.0f, 0.5f);
    }
}

// A sequence number near `near` (the next one a stream expects), or an odd one.
uint32_t SeqNear(uint32_t near) {
    switch (rnd.Below(10)) {
    case 0: return 0;
    case 1: return uint32_t(rnd.Next());
    case 2: return near + 31;
    case 3: return near + 32;
    case 4: return 0xFFFFFFFFu - rnd.Below(3);
    default: return near + rnd.Below(40) - std::min<uint32_t>(near, 3);
    }
}

// One list. `channels`: how many good names it uses (1: Unacked may be cut by its budgets; more: it is not, see the top).
std::vector<uint8_t> MakeOps(int channels, int count) {
    std::vector<std::string> pool;
    for (int i = 0; i < channels; ++i) pool.push_back(rnd.Below(3) ? "ch" + std::to_string(i) : RandomBytes(1 + rnd.Below(64), true));
    auto name = [&]() { return rnd.Below(25) == 0 ? BadOrEdgeName(channels == 1) : pool[rnd.Below(uint32_t(pool.size()))]; };
    std::vector<uint32_t> recvNext(pool.size() + 1, 1), ackNear(pool.size() + 1, 0);
    uint32_t seqBase = rnd.Below(4) == 0 ? 0xFFFFFFF0u : 1;
    Ops o;
    for (int k = 0; k < count; ++k) {
        const uint32_t pick = rnd.Below(100);
        const uint32_t ci = rnd.Below(uint32_t(pool.size()));
        if (pick < 30) {
            o.U8('P'); o.Chan(name()); o.Data(Payload()); o.U64(Cookie());
            ++ackNear[ci];
        } else if (pick < 42) {
            o.U8('R'); o.F32(Dt());
        } else if (pick < 50) {
            o.U8('A'); o.Chan(pool[ci]); o.U32(rnd.Below(8) == 0 ? uint32_t(rnd.Next()) : ackNear[ci] - std::min<uint32_t>(ackNear[ci], rnd.Below(8)));
        } else if (pick < 53) {
            o.U8('S'); o.Chan(pool[ci]); o.U32(SeqNear(recvNext[ci]));
        } else if (pick < 72) {
            const uint32_t seq = SeqNear(recvNext[ci]);
            o.U8('V'); o.Chan(rnd.Below(30) == 0 ? BadOrEdgeName(channels == 1) : pool[ci]); o.U32(seq); o.Data(RandomBytes(rnd.Below(12), false));
            o.U8(uint8_t(rnd.Below(5) != 0)); o.U32(rnd.Below(4));
            if (seq == recvNext[ci]) ++recvNext[ci];
        } else if (pick < 75) {
            o.U8('B'); o.Chan(name());
        } else if (pick < 78) {
            o.U8('U');
            if (channels == 1) { o.U64(rnd.Below(40)); o.U64(rnd.Below(4) == 0 ? ~0ull : rnd.Below(400)); }
            else { o.U64(~0ull); o.U64(~0ull); }
        } else if (pick < 79) {
            if (rnd.Below(4) == 0) o.U8('C');
            else { o.U8('K'); o.Chan(name()); }
        } else if (pick < 84) {
            o.U8('N'); o.Chan(name());
        } else if (pick < 93) {
            o.U8(rnd.Below(3) == 0 ? 'T' : 'X'); o.U32(rnd.Below(3)); o.Chan(name());
            o.U32(seqBase + rnd.Below(40) - 8);
        } else if (pick < 95) {
            o.U8('b'); o.U32(uint32_t(rnd.Next())); o.Chan(name()); o.Data(Payload()); o.U64(Cookie());
        } else if (pick < 97) {
            o.U8('c'); o.Chan(name()); o.U32(uint32_t(rnd.Next())); o.U64(Cookie());
        } else {
            o.U8('d'); o.U32(uint32_t(rnd.Next())); o.U32(uint32_t(rnd.Next())); o.U32(rnd.Below(2) ? kChanBroadcast : rnd.Below(9));
            o.Chan(name()); o.Data(Payload()); o.U64(Cookie());
        }
    }
    return o.b;
}

// Long lists: one channel pushed past the window and the backlog cap, drained by acks and resends; 70 channels (past
// the 64 kept); a receiver fed 5,000 messages shuffled within a window.
std::vector<uint8_t> LongOps(int kind) {
    Ops o;
    if (kind == 0) {
        for (int i = 0; i < 4200; ++i) { o.U8('P'); o.Chan("bulk"); o.Data(RandomBytes(rnd.Below(6), false)); o.U64(0); }
        for (int round = 0; round < 200; ++round) {
            o.U8('A'); o.Chan("bulk"); o.U32(uint32_t(round * 21));
            o.U8('R'); o.F32(0.3f);
            if (round % 20 == 0) { o.U8('U'); o.U64(rnd.Below(60)); o.U64(rnd.Below(300)); }
        }
    } else if (kind == 1) {
        for (int i = 0; i < 70; ++i) {
            const std::string c = "c" + std::to_string(i);
            o.U8('P'); o.Chan(c); o.Data("x"); o.U64(7);
            o.U8('V'); o.Chan(c); o.U32(1); o.Data("y"); o.U8(1); o.U32(2);
            o.U8('N'); o.Chan(c);
        }
        for (int i = 0; i < 300; ++i) { o.U8('X'); o.U32(uint32_t(i)); o.Chan("s"); o.U32(5); }
        o.U8('R'); o.F32(0.25f);
        o.U8('U'); o.U64(~0ull); o.U64(~0ull);
    } else {
        std::vector<uint32_t> seqs;
        for (uint32_t i = 1; i <= 5000; ++i) seqs.push_back(i);
        for (size_t i = 0; i + 1 < seqs.size(); ++i) {
            size_t j = i + rnd.Below(uint32_t(std::min<size_t>(30, seqs.size() - i)));
            std::swap(seqs[i], seqs[j]);
        }
        for (uint32_t s : seqs) {
            o.U8('V'); o.Chan("in"); o.U32(s); o.Data(std::to_string(s)); o.U8(1); o.U32(9);
            if (rnd.Below(5) == 0) { o.U8('V'); o.Chan("in"); o.U32(s); o.Data("again"); o.U8(1); o.U32(9); }
        }
    }
    return o.b;
}

int CompareChannels() {
    int bad = 0, compared = 0;
    for (int i = 0; i < 6000; ++i, ++compared) {
        const int channels = i % 3 == 0 ? 1 : 1 + int(rnd.Below(i % 3 == 1 ? 4 : 70));
        auto ops = MakeOps(channels, 10 + int(rnd.Below(120)));
        if (!SameTextShown(Canonical(RunCpp(ops)), Canonical(RunOkay(ops)), "channels list", i)) ++bad;
    }
    ReportCount("channel operation lists", compared, bad);
    bad = 0;
    for (int k = 0; k < 3; ++k) {
        const auto ops = LongOps(k);
        if (!SameTextShown(Canonical(RunCpp(ops)), Canonical(RunOkay(ops)), "channels long run", k)) ++bad;
    }
    ReportCount("channel long runs", 3, bad);
    if (TimingWanted()) {
        std::vector<std::vector<uint8_t>> lists;
        for (int i = 0; i < 400; ++i) lists.push_back(MakeOps(1 + int(rnd.Below(4)), 100));
        lists.push_back(LongOps(0));
        lists.push_back(LongOps(2));
        size_t sink = 0;
        double c = BestSeconds([&] { for (auto& l : lists) sink += RunCpp(l).size(); });
        double s = BestSeconds([&] { for (auto& l : lists) sink += RunOkay(l).size(); });
        size_t ops = 0;
        for (auto& l : lists) ops += l.size();
        TimingLine("channels", c, s, double(ops), "op byte");
        if (sink == 1) std::printf("?");
    }
    return 0;
}


// ---- delta snapshots -----------------------------------------------------------------------------------------------

static_assert(sizeof(QPose) == 20, "QPose crosses as 3 int32 and 4 int16");

// A baseline as delta_c.okay reads it, the poses in the map's own walk order (the order EncodeSnapshot uses).
std::vector<uint8_t> BaseBytes(const DeltaBase& d) {
    Ops o;
    o.U32(d.id);
    o.U32(uint32_t(d.pose.size()));
    for (const auto& [id, p] : d.pose) {
        o.Chan(id);
        o.U32(uint32_t(p.x)); o.U32(uint32_t(p.y)); o.U32(uint32_t(p.z));
        for (int16_t q : {p.qx, p.qy, p.qz, p.qw}) { o.U8(uint8_t(uint16_t(q))); o.U8(uint8_t(uint16_t(q) >> 8)); }
    }
    o.U32(uint32_t(d.extra.size()));
    for (const auto& [id, t] : d.extra) {
        o.Chan(id);
        o.U8(uint8_t(t.size())); o.U8(uint8_t(t.size() >> 8));
        o.b.insert(o.b.end(), t.begin(), t.end());
    }
    return o.b;
}

std::string DecodeCpp(const std::vector<uint8_t>& data, const DeltaBase& have) {
    uint32_t baseline = 0, snap = 0;
    double tick = 0;
    std::vector<SnapChange> changes;
    const bool ok = DecodeSnapshot(data.empty() ? nullptr : data.data(), data.size(), have, baseline, snap, tick, changes);
    uint64_t tb;
    std::memcpy(&tb, &tick, 8);
    char h[32];
    std::snprintf(h, sizeof h, "%llx", (unsigned long long)tb);
    std::string s = ok ? "ok" : "no";
    Num(baseline, s); Num(snap, s); s += ' '; s += h; Num(changes.size(), s); s += '\n';
    for (auto& c : changes) {
        Hex(c.id, s);
        for (long long v : {(long long)c.pose.x, (long long)c.pose.y, (long long)c.pose.z, (long long)c.pose.qx,
                            (long long)c.pose.qy, (long long)c.pose.qz, (long long)c.pose.qw}) { s += ' '; s += std::to_string(v); }
        s += c.hasExtra ? " 1" : " 0";
        Hex(c.extra, s);
        s += '\n';
    }
    return s;
}

std::string DecodeOkay(const std::vector<uint8_t>& data, const std::vector<uint8_t>& have) {
    return BufferText([&](char* p, uint64_t room) {
        return okay_netdelta_decode(data.data(), data.size(), have.data(), have.size(), reinterpret_cast<uint8_t*>(p), room);
    });
}

std::string Id() {
    switch (rnd.Below(40)) {
    case 0: return "";
    case 1: return RandomBytes(64, true);
    case 2: return RandomBytes(65 + rnd.Below(6), true);
    default: return "obj" + std::to_string(rnd.Below(400));
    }
}

int32_t Mm() {
    switch (rnd.Below(12)) {
    case 0: return 2147483647;
    case 1: return -2147483647;
    case 2: return int32_t(rnd.Next());
    default: return int32_t(rnd.Below(200000)) - 100000;
    }
}
int16_t Q() { return rnd.Below(10) == 0 ? int16_t(rnd.Next()) : int16_t(int32_t(rnd.Below(65535)) - 32767); }

QPose RandomPose() { return QPose{Mm(), Mm(), Mm(), Q(), Q(), Q(), Q()}; }

// `p` moved a little (fits 16 bits), a lot, or not at all.
QPose Moved(QPose p) {
    switch (rnd.Below(5)) {
    case 0: return p;
    case 1: { QPose q = RandomPose(); return q; }
    case 2: p.qx = Q(); return p;
    default: {
        const int32_t r = rnd.Below(6) == 0 ? 40000 : 3000;
        auto mv = [&](int32_t v) { return int32_t(std::max<int64_t>(-2147483647, std::min<int64_t>(2147483647, int64_t(v) + int32_t(rnd.Below(2 * r)) - r))); };
        p.x = mv(p.x); p.y = mv(p.y); p.z = mv(p.z);
        if (rnd.Below(3) == 0) {   // a move of exactly the largest 16-bit step (or one past it)
            const int64_t step = rnd.Below(2) ? 32767 + int64_t(rnd.Below(2)) : -32768 - int64_t(rnd.Below(2));
            const int64_t x = int64_t(p.x) + step;
            if (x <= 2147483647 && x >= -2147483647) p.x = int32_t(x);
        }
        return p;
    }
    }
}

std::string Extra() {
    switch (rnd.Below(20)) {
    case 0: return RandomBytes(512, false);
    case 1: return RandomBytes(513 + rnd.Below(80), false);
    default: return RandomBytes(rnd.Below(20), false);
    }
}

double Tick() {
    switch (rnd.Below(10)) {
    case 0: return std::numeric_limits<double>::quiet_NaN();
    case 1: return -std::numeric_limits<double>::infinity();
    case 2: return -0.0;
    default: return double(rnd.Next() >> 11) / 1024.0;
    }
}

// Damaged copies of a datagram: cut, a byte flipped, bytes added, random bytes.
std::vector<uint8_t> Damaged(std::vector<uint8_t> b) {
    switch (rnd.Below(4)) {
    case 0: if (!b.empty()) b.resize(rnd.Below(uint32_t(b.size()))); break;
    case 1: if (!b.empty()) b[rnd.Below(uint32_t(b.size()))] ^= uint8_t(1 + rnd.Below(255)); break;
    case 2: for (uint32_t k = rnd.Below(8) + 1; k--;) b.push_back(uint8_t(rnd.Next() >> 56)); break;
    default: b.assign(rnd.Below(60), 0); for (auto& c : b) c = uint8_t(rnd.Next() >> 56); if (!b.empty() && rnd.Below(2)) b[0] = kSnapDelta;
    }
    return b;
}

void CompareDelta() {
    // quantizing and back
    int bad = 0, n = 0;
    for (int i = 0; i < 200000; ++i, ++n) {
        auto f = [&](float range) {
            switch (rnd.Below(30)) {
            case 0: return std::numeric_limits<float>::quiet_NaN();
            case 1: return std::numeric_limits<float>::infinity();
            case 2: return -std::numeric_limits<float>::infinity();
            case 3: return 3e9f;
            case 4: return -2147483.647f;
            case 5: { uint32_t u = uint32_t(rnd.Next()); float x; std::memcpy(&x, &u, 4); return x; }
            case 6: return float(int32_t(rnd.Below(2000000)) - 1000000) / 1000.0f + 0.0005f;   // near a half millimetre
            case 7: return (float(int32_t(rnd.Below(65535)) - 32767) + 0.5f) / 32767.0f;      // near a half step
            default: return RandIn(rnd, -range, range);
            }
        };
        PoseC p{f(5000.0f), f(5000.0f), f(5000.0f), f(1.2f), f(1.2f), f(1.2f), f(1.2f)};
        QPose a = QuantizePose(Vec3(p.px, p.py, p.pz), Quat(p.qx, p.qy, p.qz, p.qw)), b;
        okay_netdelta_quantize(p, &b);
        bool same = a == b;
        Vec3 v; Quat q;
        DequantizePose(a, v, q);
        PoseC d{};
        okay_netdelta_dequantize(a, &d);
        same = same && Bits(v.x) == Bits(d.px) && Bits(v.y) == Bits(d.py) && Bits(v.z) == Bits(d.pz) &&
               Bits(q.x) == Bits(d.qx) && Bits(q.y) == Bits(d.qy) && Bits(q.z) == Bits(d.qz) && Bits(q.w) == Bits(d.qw);
        QPose r = RandomPose();
        if (rnd.Below(20) == 0) r.qx = r.qy = r.qz = r.qw = int16_t(rnd.Below(3));
        DequantizePose(r, v, q);
        okay_netdelta_dequantize(r, &d);
        same = same && Bits(v.x) == Bits(d.px) && Bits(v.y) == Bits(d.py) && Bits(v.z) == Bits(d.pz) &&
               Bits(q.x) == Bits(d.qx) && Bits(q.y) == Bits(d.qy) && Bits(q.z) == Bits(d.qz) && Bits(q.w) == Bits(d.qw);
        if (!same && bad++ < 10) std::printf("  pose #%d differs\n", i);
    }
    ReportCount("pose quantizing", n, bad);

    // snapshots
    int badEnc = 0, badDec = 0, badMisc = 0, encoded = 0, decodes = 0, empty = 0, decodedOk = 0;
    for (int i = 0; i < 12000; ++i) {
        DeltaBase base, cur;
        base.id = rnd.Below(4) == 0 ? 0 : uint32_t(rnd.Below(1000) + 1);
        const int objects = rnd.Below(10) == 0 ? 300 + int(rnd.Below(40)) : int(rnd.Below(20));
        for (int k = 0; k < objects; ++k) {
            const std::string id = Id();
            if (rnd.Below(5)) { base.pose[id] = RandomPose(); if (rnd.Below(3) == 0) base.extra[id] = Extra(); }
            if (rnd.Below(6)) {
                cur.pose[id] = base.pose.count(id) && rnd.Below(2) ? Moved(base.pose[id]) : RandomPose();
                if (base.extra.count(id) && rnd.Below(2)) cur.extra[id] = base.extra[id];
                else if (rnd.Below(3) == 0) cur.extra[id] = Extra();
            }
        }
        if (rnd.Below(4) == 0) cur = base;   // nothing moved: the empty datagram
        if (rnd.Below(10) == 0) cur.extra[Id()] = Extra();   // an extra with no pose: never sent
        const uint32_t snap = rnd.Below(10) == 0 ? 0 : uint32_t(rnd.Next());
        const double tick = Tick();
        const std::vector<uint8_t> wire = EncodeSnapshot(base, cur, snap, tick);
        const std::vector<uint8_t> bb = BaseBytes(base), cb = BaseBytes(cur);
        std::string got = BufferText([&](char* p, uint64_t room) {
            return okay_netdelta_encode(bb.data(), bb.size(), cb.data(), cb.size(), snap, tick, reinterpret_cast<uint8_t*>(p), room);
        });
        ++encoded;
        if (wire.empty()) ++empty;
        if (std::string(wire.begin(), wire.end()) != got && badEnc++ < 10)
            std::printf("  encode #%d: C++ %zu bytes, OkayScript %zu\n", i, wire.size(), got.size());
        if (okay_netdelta_same_base(bb.data(), bb.size(), cb.data(), cb.size()) != SameBase(base, cur) && badMisc++ < 10)
            std::printf("  same base #%d\n", i);
        // decoded against the right baseline, another one, and damaged
        DeltaBase other = cur;
        other.id = base.id;
        std::vector<std::vector<uint8_t>> inputs = {wire, Damaged(wire), Damaged(wire), Damaged(wire)};
        for (auto& in : inputs) {
            for (const DeltaBase* h : {&base, &other}) {
                ++decodes;
                const std::vector<uint8_t> hb = BaseBytes(*h);
                const std::string want = DecodeCpp(in, *h);
                if (want.compare(0, 2, "ok") == 0) ++decodedOk;
                if (!SameTextShown(want, DecodeOkay(in, hb), "decode", i)) ++badDec;
            }
            uint32_t b1 = 7, s1 = 7, b2 = 7, s2 = 7;
            bool p1 = PeekSnapshot(in.empty() ? nullptr : in.data(), in.size(), b1, s1);
            bool p2 = okay_netdelta_peek(in.data(), in.size(), &b2, &s2);
            if ((p1 != p2 || b1 != b2 || s1 != s2) && badMisc++ < 10) std::printf("  peek #%d\n", i);
        }
        // acks
        const uint32_t ackId = rnd.Below(10) == 0 ? 0 : uint32_t(rnd.Next());
        std::vector<uint8_t> ack = EncodeSnapAck(ackId);
        std::string ack2 = BufferText([&](char* p, uint64_t room) { return okay_netdelta_ack_encode(ackId, reinterpret_cast<uint8_t*>(p), room); });
        if (std::string(ack.begin(), ack.end()) != ack2 && badMisc++ < 10) std::printf("  ack #%d\n", i);
        for (auto in : {ack, Damaged(ack), Damaged(wire)}) {
            uint32_t a1 = 5, a2 = 5;
            bool d1 = DecodeSnapAck(in.empty() ? nullptr : in.data(), in.size(), a1);
            bool d2 = okay_netdelta_ack_decode(in.data(), in.size(), &a2);
            if ((d1 != d2 || a1 != a2) && badMisc++ < 10) std::printf("  ack decode #%d\n", i);
        }
    }
    std::printf("snapshots encoded: %d (%d empty), %d differ\n", encoded, empty, badEnc);
    std::printf("snapshot decodes accepted by the C++: %d\n", decodedOk);
    ReportCount("snapshot decodes", decodes, badDec);
    ReportCount("peeks, acks and same-base checks", encoded, badMisc);
    DifferTotal() += badEnc;

    if (TimingWanted()) {
        DeltaBase base, cur;
        base.id = 5;
        for (int k = 0; k < 200; ++k) {
            const std::string id = "o" + std::to_string(k);
            base.pose[id] = RandomPose();
            cur.pose[id] = Moved(base.pose[id]);
        }
        const std::vector<uint8_t> bb = BaseBytes(base), cb = BaseBytes(cur);
        const std::vector<uint8_t> wire = EncodeSnapshot(base, cur, 9, 1.0);
        std::vector<uint8_t> buf(1 << 16);
        size_t sink = 0;
        double c = BestSeconds([&] { for (int r = 0; r < 200; ++r) sink += EncodeSnapshot(base, cur, 9, 1.0).size(); });
        double s = BestSeconds([&] { sink += okay_netdelta_bench_encode(bb.data(), bb.size(), cb.data(), cb.size(), 200); });
        TimingLine("delta encode", c, s, 200.0 * 200.0, "object");
        std::fprintf(stderr, "  (the OkayScript time includes reading both baselines from bytes once per 200 encodes)\n");
        c = BestSeconds([&] { for (int r = 0; r < 200; ++r) { std::vector<SnapChange> ch; uint32_t a, b; double t; DecodeSnapshot(wire.data(), wire.size(), base, a, b, t, ch); sink += ch.size(); } });
        s = BestSeconds([&] { sink += okay_netdelta_bench_decode(wire.data(), wire.size(), bb.data(), bb.size(), 200); });
        TimingLine("delta decode", c, s, 200.0 * 200.0, "object");
        if (sink == 1) std::printf("?");
    }
}

} // namespace

int main() {
    CompareChannels();
    CompareDelta();
    std::printf(DifferTotal() == 0 ? "identical\n" : "DIFFERENT\n");
    return DifferTotal() == 0 ? 0 : 1;
}
