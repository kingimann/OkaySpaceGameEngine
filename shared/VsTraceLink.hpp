#pragma once
// The live run's trace, from the editor to the Visual Script program: while the editor plays, it sends (about 20 times a second) which
// graph file is running, how often each block has run and a short snapshot of what its value outputs gave last. The program, which is
// another process with no running game of its own, lights the wires the run went through from that. The message is plain text (one
// line per block), kept apart from every other message the editor and its programs exchange; how it travels is a small file in the
// project's .okay folder (VsTraceFile.hpp, written atomically, newest wins), so neither side has to be running first.
// Also here: the pulses (a wire that carried flow glows, a spot travels along it and the glow fades) and the Tracker that turns frames
// into "which blocks ran since the last frame". No graph and no drawing in this header, so it is easy to test. Written for this project.
#include <cstdlib>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace okay::vstrace {

/// One block: its file id, how many times it has run, and its value outputs as short text (pin order).
struct NodeTrace {
    int id = 0;
    unsigned runs = 0;
    std::vector<std::string> out;
};
/// One message: the graph file that is running, a counter that goes up with every message, whether the game is playing, the blocks.
struct Frame {
    std::string path;
    unsigned seq = 0;
    bool playing = false;
    std::vector<NodeTrace> nodes;
};

inline constexpr const char* kHeader = "okay-vs-trace 1";
inline constexpr std::size_t kMaxValueLen = 24;   // a value snapshot is cut to this many bytes
inline constexpr std::size_t kMaxNodes = 4000;    // a bigger graph is cut (the message stays small)

/// A value's text with tabs and line breaks made into spaces (they separate the message's fields) and cut to `kMaxValueLen`.
inline std::string Clean(const std::string& v, std::size_t maxLen = kMaxValueLen) {
    std::string s = v.size() > maxLen ? v.substr(0, maxLen) : v;
    for (char& c : s) if (c == '\t' || c == '\n' || c == '\r') c = ' ';
    return s;
}

/// "okay-vs-trace 1", "path <file>", "seq N", "playing 0|1", then "n <id> <runs>[<TAB>value]..." per block.
inline std::string Encode(const Frame& f) {
    std::string s = std::string(kHeader) + "\npath " + Clean(f.path, 1024) + "\nseq " + std::to_string(f.seq) + "\nplaying " + (f.playing ? "1" : "0") + "\n";
    std::size_t count = 0;
    for (const NodeTrace& n : f.nodes) {
        if (++count > kMaxNodes) break;
        s += "n " + std::to_string(n.id) + " " + std::to_string(n.runs);
        for (const std::string& o : n.out) s += "\t" + Clean(o);
        s += "\n";
    }
    return s;
}

/// The frame a message holds. False (and `out` untouched) when the text is not a trace message of this version.
inline bool Decode(const std::string& text, Frame& out) {
    Frame f;
    std::size_t at = 0;
    bool first = true, sawPath = false;
    while (at < text.size()) {
        std::size_t nl = text.find('\n', at);
        if (nl == std::string::npos) nl = text.size();
        std::string line = text.substr(at, nl - at);
        at = nl + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (first) { if (line != kHeader) return false; first = false; continue; }
        if (line.rfind("path ", 0) == 0) { f.path = line.substr(5); sawPath = true; }
        else if (line.rfind("seq ", 0) == 0) f.seq = (unsigned)std::strtoul(line.c_str() + 4, nullptr, 10);
        else if (line.rfind("playing ", 0) == 0) f.playing = line.size() > 8 && line[8] == '1';
        else if (line.rfind("n ", 0) == 0) {
            char* end = nullptr;
            const long id = std::strtol(line.c_str() + 2, &end, 10);
            if (end == line.c_str() + 2) continue;
            NodeTrace n;
            n.id = (int)id;
            n.runs = (unsigned)std::strtoul(end, &end, 10);
            std::string rest = end ? std::string(end) : std::string();
            std::size_t p = 0;
            while ((p = rest.find('\t', p)) != std::string::npos) {
                const std::size_t e = rest.find('\t', p + 1);
                n.out.push_back(rest.substr(p + 1, e == std::string::npos ? std::string::npos : e - p - 1));
                p = e == std::string::npos ? rest.size() : e;
            }
            f.nodes.push_back(std::move(n));
        }
    }
    if (first || !sawPath) return false;
    out = std::move(f);
    return true;
}

/// Turns messages into "which blocks ran since the last one". The first message only sets the starting counts, so a program that is
/// opened while the game has been running for an hour does not light every wire at once.
struct Tracker {
    std::map<int, unsigned> seen;
    std::map<int, NodeTrace> last;
    std::string path;
    unsigned seq = 0;
    bool primed = false, playing = false, any = false;
    double receivedAt = -1.0;   // the program's clock when the newest message came

    /// Takes a message; returns the ids of the blocks whose run count went up. A message with a different path starts over.
    std::set<int> Apply(const Frame& f, double now) {
        std::set<int> ran;
        if (any && f.path == path && f.seq == seq) return ran;   // the same message again
        if (!any || f.path != path || (f.playing && !playing)) { seen.clear(); primed = false; }   // a new graph, or the game started again
        path = f.path; seq = f.seq; playing = f.playing; any = true; receivedAt = now;
        last.clear();
        for (const NodeTrace& n : f.nodes) {
            last[n.id] = n;
            if (!f.playing) continue;
            auto it = seen.find(n.id);
            if (primed && (it == seen.end() ? n.runs > 0 : n.runs != it->second)) ran.insert(n.id);
            seen[n.id] = n.runs;
        }
        if (f.playing) primed = true;
        return ran;
    }
    /// True while messages keep coming (the newest is under `maxAge` seconds old) and the game is playing.
    bool Fresh(double now, double maxAge = 2.0) const { return any && playing && receivedAt >= 0.0 && now - receivedAt <= maxAge; }
    unsigned Runs(int id) const { const auto it = last.find(id); return it == last.end() ? 0u : it->second.runs; }
    /// Whether block `id` gave a value on output `pin` (the editor sends one entry per value output once the block has run).
    bool HasValue(int id, int pin) const {
        const auto it = last.find(id);
        return it != last.end() && it->second.runs > 0 && pin >= 0 && pin < (int)it->second.out.size();
    }
    void Clear() { *this = Tracker(); }
};

/// The pulses on the wires: a wire that carried flow glows at full strength, a bright spot travels from its start to its end, and the
/// glow fades. Times are the caller's clock in seconds, so a test can step it.
struct Pulses {
    static constexpr double kTravel = 0.35;   // seconds for the spot to cross the wire
    static constexpr double kFade = 1.0;      // seconds until the glow is gone
    std::map<long long, double> litAt;
    static long long Key(bool exec, int index) { return (long long)index * 2 + (exec ? 1 : 0); }
    void Fire(bool exec, int index, double now) { litAt[Key(exec, index)] = now; }
    /// 1 right after the wire carried flow, falling to 0 after `kFade` seconds (0 for a wire that never did).
    float Glow(bool exec, int index, double now) const {
        const auto it = litAt.find(Key(exec, index));
        if (it == litAt.end()) return 0.0f;
        const double age = now - it->second;
        return age < 0.0 || age >= kFade ? 0.0f : (float)(1.0 - age / kFade);
    }
    /// How far the spot is along the wire, 0 (start) to 1 (end); -1 once it has arrived or when the wire is not pulsing.
    float Travel(bool exec, int index, double now) const {
        const auto it = litAt.find(Key(exec, index));
        if (it == litAt.end()) return -1.0f;
        const double age = now - it->second;
        return age < 0.0 || age >= kTravel ? -1.0f : (float)(age / kTravel);
    }
    /// Forgets the wires whose glow is gone (called now and then, so the map does not grow).
    void Prune(double now) {
        for (auto it = litAt.begin(); it != litAt.end();) it = now - it->second >= kFade ? litAt.erase(it) : std::next(it);
    }
    void Clear() { litAt.clear(); }
};

}  // namespace okay::vstrace
