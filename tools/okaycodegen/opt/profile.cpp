// Profile-guided optimization: the counters, the profile file, and block and procedure positioning (opt/profile.hpp
// says what each part does and which papers it follows). Our own code.
#include "opt/profile.hpp"

#include "opt/opt.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>

namespace okaycodegen {
namespace opt {
namespace {

constexpr const char* kMagic = "okayprof 1 ";

Inst instr(Inst::Op o, int dst, Operand a, Operand b = Operand::none()) {
    Inst i;
    i.op = o;
    i.dst = dst;
    i.a = a;
    i.b = b;
    return i;
}

// counter += 1, for the counter `offset` bytes into kProfileGlobal, with registers from `next` on.
std::vector<Inst> increment(std::size_t offset, int& next) {
    const int base = next, addr = next + 1, old = next + 2, now = next + 3;
    next += 4;
    Inst sym = instr(Inst::Op::LeaSym, base, Operand::number(0));
    sym.func = kProfileGlobal;
    Inst load = instr(Inst::Op::Load, old, Operand::vreg(addr));
    load.extra = 8;
    Inst store = instr(Inst::Op::Store, -1, Operand::vreg(addr), Operand::vreg(now));
    store.extra = 8;
    return {sym, instr(Inst::Op::Add, addr, Operand::vreg(base), Operand::number(static_cast<std::int64_t>(offset))), load,
            instr(Inst::Op::Add, now, Operand::vreg(old), Operand::number(1)), store};
}

std::string hex16(std::uint64_t v) {
    char buf[17];
    std::snprintf(buf, sizeof buf, "%016llx", static_cast<unsigned long long>(v));
    return buf;
}

bool readNumber(const std::string& s, std::size_t& at, std::uint64_t& out, int base = 10) {
    std::size_t end = at;
    while (end < s.size() && s[end] != ' ' && s[end] != '\n') ++end;
    if (end == at || end - at > 20) return false;
    char* stop = nullptr;
    const std::string text = s.substr(at, end - at);
    out = std::strtoull(text.c_str(), &stop, base);
    if (stop == nullptr || *stop != '\0') return false;
    at = end;
    return true;
}

// ---- counts after optimization

int terminatorOf(const Block& b) {
    for (std::size_t i = 0; i < b.code.size(); ++i)
        if (terminatesBlock(b.code[i].op)) return static_cast<int>(i);
    return -1;
}

// Every block ends with its jump: a block that fell into the next one gets a Jmp to it, so blocks can be moved.
// False (and nothing changed) when the last block falls off the end, which a function the front end made never does.
bool explicitJumps(Function& f) {
    if (f.blocks.empty() || terminatorOf(f.blocks.back()) < 0) return false;
    for (std::size_t i = 0; i + 1 < f.blocks.size(); ++i)
        if (terminatorOf(f.blocks[i]) < 0) {
            Inst j = instr(Inst::Op::Jmp, -1, Operand::none());
            j.label = f.blocks[i + 1].name;
            if (!f.blocks[i].code.empty()) j.pos = f.blocks[i].code.back().pos;
            f.blocks[i].code.push_back(j);
        }
    return true;
}

// A block a pass made (count -1) gets the largest count among its predecessors that have one: a loop's preheader
// runs as often as the block before the loop, a copied loop test as often as the loop body. What is left (reached
// only through other new blocks in a cycle) gets the entry's count.
void fillUnknown(Function& f, const Cfg& g) {
    if (f.blocks[0].count < 0) f.blocks[0].count = 0;
    for (int round = 0; round < g.n; ++round) {
        bool changed = false;
        for (int b = 0; b < g.n; ++b) {
            Block& blk = f.blocks[static_cast<std::size_t>(b)];
            if (blk.count >= 0) continue;
            std::int64_t best = -1;
            for (int p : g.pred[static_cast<std::size_t>(b)])
                best = std::max(best, f.blocks[static_cast<std::size_t>(p)].count);
            if (best >= 0) {
                blk.count = best;
                changed = true;
            }
        }
        if (!changed) break;
    }
    for (Block& b : f.blocks)
        if (b.count < 0) b.count = f.blocks[0].count;
}

struct Edge {
    std::int64_t w;
    int from;
    int to;
};

// The estimated runs of each edge (opt/profile.hpp): a successor reached only from here gets its own count, the other
// successor of a branch what is left; otherwise the block's count is shared out in proportion to the successors'.
std::vector<Edge> edgeWeights(const Function& f, const Cfg& g) {
    std::vector<Edge> edges;
    for (int b = 0; b < g.n; ++b) {
        const std::vector<int>& s = g.succ[static_cast<std::size_t>(b)];
        const std::int64_t c = f.blocks[static_cast<std::size_t>(b)].count;
        std::set<int> distinct(s.begin(), s.end());
        if (distinct.size() == 1) {
            edges.push_back({c, b, *distinct.begin()});
            continue;
        }
        if (distinct.size() == 2) {
            const int t = *distinct.begin(), e = *distinct.rbegin();
            const std::int64_t ct = f.blocks[static_cast<std::size_t>(t)].count, ce = f.blocks[static_cast<std::size_t>(e)].count;
            std::int64_t wt = -1;
            if (g.pred[static_cast<std::size_t>(t)].size() == 1) wt = std::min(c, ct);
            else if (g.pred[static_cast<std::size_t>(e)].size() == 1) wt = c - std::min(c, ce);
            if (wt >= 0) {
                edges.push_back({wt, b, t});
                edges.push_back({c - wt, b, e});
                continue;
            }
        }
        double total = 0;
        for (int t : distinct) total += static_cast<double>(f.blocks[static_cast<std::size_t>(t)].count);
        for (int t : distinct) {
            const double share = total > 0 ? static_cast<double>(f.blocks[static_cast<std::size_t>(t)].count) / total
                                           : 1.0 / static_cast<double>(distinct.size());
            edges.push_back({static_cast<std::int64_t>(static_cast<double>(c) * share), b, t});
        }
    }
    return edges;
}

// Pettis and Hansen's basic block positioning: every block starts as a chain of its own; the edges, heaviest first,
// join the chain that ends at the edge's source to the chain that starts at its target, so the heavier successor of
// a branch follows it and its branch falls through. Two choices of ours, both measured on the benchmarks
// (okayscript/native/tests/compare): an edge to the block that already follows counts kKeepFallThrough times its
// weight, so the order the passes left (which keeps a loop's blocks together) changes only where the profile clearly
// favours the other successor; and the chains go in the order of their first blocks, the entry's chain first. Placing
// the chains greedily by how often they are reached, or moving the chains that never ran to the end, moved hot loops
// apart and was slower on map, particles and raster (up to 9%) with no benchmark faster by more than noise.
constexpr std::int64_t kKeepFallThrough = 4;

void positionBlocks(Function& f) {
    if (f.blocks.size() < 2 || !explicitJumps(f)) return;
    Cfg g = buildCfg(f);
    fillUnknown(f, g);
    std::vector<Edge> edges = edgeWeights(f, g);
    for (Edge& e : edges)
        if (e.to == e.from + 1 && e.w > 0) e.w = e.w > INT64_MAX / kKeepFallThrough ? INT64_MAX : e.w * kKeepFallThrough;
    std::stable_sort(edges.begin(), edges.end(), [](const Edge& a, const Edge& b) { return a.w > b.w; });
    const int n = g.n;
    std::vector<int> chainOf(static_cast<std::size_t>(n));
    std::vector<std::vector<int>> chains(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) {
        chainOf[static_cast<std::size_t>(i)] = i;
        chains[static_cast<std::size_t>(i)] = {i};
    }
    for (const Edge& e : edges) {
        // an edge back to an earlier block (a loop's jump back, in the order the passes left) is never made a fall-through:
        // the loop's chain then starts at its top, and its one taken branch is the jump back
        if (e.w <= 0 || e.to <= e.from) continue;
        const int a = chainOf[static_cast<std::size_t>(e.from)], b = chainOf[static_cast<std::size_t>(e.to)];
        if (a == b || chains[static_cast<std::size_t>(a)].back() != e.from ||
            chains[static_cast<std::size_t>(b)].front() != e.to)
            continue;
        for (int x : chains[static_cast<std::size_t>(b)]) {
            chains[static_cast<std::size_t>(a)].push_back(x);
            chainOf[static_cast<std::size_t>(x)] = a;
        }
        chains[static_cast<std::size_t>(b)].clear();
    }
    // a chain is kept at the index of its first block, and the entry block is block 0, so this is the entry's chain
    // first and then the others by where they started
    std::vector<int> order;
    order.reserve(static_cast<std::size_t>(n));
    for (int c = 0; c < n; ++c)
        for (int x : chains[static_cast<std::size_t>(c)]) order.push_back(x);
    std::vector<Block> blocks;
    blocks.reserve(f.blocks.size());
    for (int x : order) blocks.push_back(std::move(f.blocks[static_cast<std::size_t>(x)]));
    f.blocks = std::move(blocks);
    // a jump to the block that now follows is not needed (a branch to it is turned around by the selector)
    for (std::size_t i = 0; i + 1 < f.blocks.size(); ++i) {
        Block& b = f.blocks[i];
        if (!b.code.empty() && b.code.back().op == Inst::Op::Jmp && b.code.back().label == f.blocks[i + 1].name)
            b.code.pop_back();
    }
}

// Pettis and Hansen's procedure positioning: the call graph's edges (undirected, weighed by the calls' counts),
// heaviest first, join the groups of their two functions, the pair kept as close as the groups allow. The groups go
// first, hottest first, then the functions that never ran (or have no profile), in their old order.
void positionFunctions(Module& m) {
    std::map<std::string, int> index;
    for (std::size_t i = 0; i < m.funcs.size(); ++i) index[m.funcs[i].name] = static_cast<int>(i);
    std::map<std::pair<int, int>, std::int64_t> calls;
    std::vector<std::int64_t> heat(m.funcs.size(), 0);
    for (std::size_t i = 0; i < m.funcs.size(); ++i) {
        const Function& f = m.funcs[i];
        if (!f.profiled) continue;
        for (const Block& b : f.blocks) {
            heat[i] = std::max(heat[i], b.count);
            for (const Inst& in : b.code) {
                if (in.op != Inst::Op::Call || in.func.empty() || b.count <= 0) continue;
                auto it = index.find(in.func);
                if (it == index.end() || it->second == static_cast<int>(i)) continue;
                const int a = std::min(static_cast<int>(i), it->second), c = std::max(static_cast<int>(i), it->second);
                calls[{a, c}] += b.count;
            }
        }
    }
    std::vector<std::pair<std::int64_t, std::pair<int, int>>> edges;
    for (const auto& kv : calls) edges.push_back({kv.second, kv.first});
    std::stable_sort(edges.begin(), edges.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    const int n = static_cast<int>(m.funcs.size());
    std::vector<int> groupOf(static_cast<std::size_t>(n));
    std::vector<std::vector<int>> groups(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) {
        groupOf[static_cast<std::size_t>(i)] = i;
        groups[static_cast<std::size_t>(i)] = {i};
    }
    for (const auto& e : edges) {
        const int a = groupOf[static_cast<std::size_t>(e.second.first)], b = groupOf[static_cast<std::size_t>(e.second.second)];
        if (a == b) continue;
        std::vector<int>& ga = groups[static_cast<std::size_t>(a)];
        std::vector<int>& gb = groups[static_cast<std::size_t>(b)];
        // the four ways to join two groups: keep the one that puts the edge's two functions closest
        auto pos = [](const std::vector<int>& g, int x) {
            return static_cast<long>(std::find(g.begin(), g.end(), x) - g.begin());
        };
        const long pa = pos(ga, e.second.first), pb = pos(gb, e.second.second);  // first is in A, second in B
        const long tailA = static_cast<long>(ga.size()) - 1 - pa, tailB = static_cast<long>(gb.size()) - 1 - pb;
        if (tailA > pa) std::reverse(ga.begin(), ga.end());  // first nearer the end of A
        if (pb > tailB) std::reverse(gb.begin(), gb.end());  // second nearer the start of B
        for (int f : gb) {
            ga.push_back(f);
            groupOf[static_cast<std::size_t>(f)] = a;
        }
        gb.clear();
    }
    std::vector<std::pair<std::int64_t, int>> hot;
    for (int gi = 0; gi < n; ++gi) {
        std::int64_t h = 0;
        for (int f : groups[static_cast<std::size_t>(gi)]) h = std::max(h, heat[static_cast<std::size_t>(f)]);
        if (h > 0) hot.push_back({h, gi});
    }
    std::stable_sort(hot.begin(), hot.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    std::vector<char> taken(static_cast<std::size_t>(n), 0);
    std::vector<int> order;
    for (const auto& h : hot)
        for (int f : groups[static_cast<std::size_t>(h.second)])
            if (heat[static_cast<std::size_t>(f)] > 0) {
                order.push_back(f);
                taken[static_cast<std::size_t>(f)] = 1;
            }
    for (int i = 0; i < n; ++i)
        if (!taken[static_cast<std::size_t>(i)]) order.push_back(i);
    std::vector<Function> funcs;
    funcs.reserve(m.funcs.size());
    for (int i : order) funcs.push_back(std::move(m.funcs[static_cast<std::size_t>(i)]));
    m.funcs = std::move(funcs);
}

}  // namespace

Instrumented instrumentModule(Module& m) {
    Instrumented r;
    std::string lines;
    std::vector<std::pair<Function*, std::size_t>> todo;
    for (Function& f : m.funcs) {
        if (!understood(f)) continue;
        lines += "f " + hex16(irHash(f)) + " " + std::to_string(f.blocks.size()) + " " + f.name + "\n";
        todo.push_back({&f, r.counters});
        r.counters += f.blocks.size();
        ++r.functions;
    }
    // the first line has a fixed width up to the counts, so the offset can be written into it
    const std::string tail = " " + std::to_string(r.counters) + " " + std::to_string(r.functions) + "\n";
    std::size_t head = std::strlen(kMagic) + 10 + tail.size() + lines.size();
    r.offset = (head + 7) / 8 * 8;
    char offset[24];
    std::snprintf(offset, sizeof offset, "%010zu", r.offset);
    const std::string text = std::string(kMagic) + offset + tail + lines;
    r.bytes = r.offset + 8 * r.counters;
    Global g;
    g.name = kProfileGlobal;
    g.size = static_cast<int>(r.bytes);
    g.bytes.assign(r.bytes, 0);
    std::copy(text.begin(), text.end(), g.bytes.begin());
    m.globals.push_back(std::move(g));
    for (const auto& t : todo) {
        Function& f = *t.first;
        int next = registerCount(f);
        for (std::size_t b = 0; b < f.blocks.size(); ++b) {
            std::vector<Inst> add = increment(r.offset + 8 * (t.second + b), next);
            if (!f.blocks[b].code.empty())
                for (Inst& in : add) in.pos = f.blocks[b].code.front().pos;
            f.blocks[b].code.insert(f.blocks[b].code.begin(), add.begin(), add.end());
        }
    }
    return r;
}

bool parseProfile(const std::vector<unsigned char>& bytes, Profile& p, std::string& error) {
    p = Profile();
    const std::size_t magic = std::strlen(kMagic);
    if (bytes.size() < magic + 10 || std::memcmp(bytes.data(), kMagic, magic) != 0) {
        error = "not an OkayScript profile (it does not start with \"okayprof 1\")";
        return false;
    }
    std::size_t limit = std::min<std::size_t>(bytes.size(), magic + 64);
    std::string first(bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(limit));
    std::size_t at = magic;
    std::uint64_t offset = 0, counters = 0, functions = 0;
    if (!readNumber(first, at, offset) || at >= first.size() || first[at++] != ' ' || !readNumber(first, at, counters) ||
        at >= first.size() || first[at++] != ' ' || !readNumber(first, at, functions) || at >= first.size() ||
        first[at] != '\n' || offset % 8 != 0 || offset > bytes.size() || counters > (bytes.size() - offset) / 8 ||
        offset + counters * 8 != bytes.size()) {
        error = "the profile's head is damaged, or the file is cut short";
        return false;
    }
    const std::string head(bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(offset));
    at += 1;
    std::uint64_t used = 0;
    for (std::uint64_t i = 0; i < functions; ++i) {
        ProfileFunction pf;
        std::uint64_t blocks = 0;
        if (head.compare(at, 2, "f ") != 0) {
            error = "the profile's list of functions is damaged";
            return false;
        }
        at += 2;
        if (!readNumber(head, at, pf.hash, 16) || at >= head.size() || head[at++] != ' ' || !readNumber(head, at, blocks) ||
            at >= head.size() || head[at++] != ' ') {
            error = "the profile's list of functions is damaged";
            return false;
        }
        const std::size_t end = head.find('\n', at);
        if (end == std::string::npos || blocks > counters - used) {
            error = "the profile's list of functions is damaged";
            return false;
        }
        pf.name = head.substr(at, end - at);
        at = end + 1;
        for (std::uint64_t b = 0; b < blocks; ++b) {
            std::uint64_t v = 0;
            const std::size_t c = offset + 8 * (used + b);
            for (int k = 7; k >= 0; --k) v = (v << 8) | bytes[c + static_cast<std::size_t>(k)];
            pf.counts.push_back(static_cast<std::int64_t>(std::min<std::uint64_t>(v, INT64_MAX / 4)));
        }
        used += blocks;
        p.funcs.push_back(std::move(pf));
    }
    if (used != counters) {
        error = "the profile's counters do not match its list of functions";
        return false;
    }
    return true;
}

ProfileMatch applyProfile(Module& m, const Profile& p) {
    ProfileMatch r;
    std::map<std::string, const ProfileFunction*> byName;
    for (const ProfileFunction& pf : p.funcs) byName[pf.name] = &pf;
    for (Function& f : m.funcs) {
        if (!understood(f)) continue;
        auto it = byName.find(f.name);
        if (it == byName.end()) {
            ++r.missing;
            continue;
        }
        const ProfileFunction& pf = *it->second;
        if (pf.hash != irHash(f) || pf.counts.size() != f.blocks.size()) {
            ++r.stale;
            r.staleNames.push_back(f.name);
            continue;
        }
        for (std::size_t b = 0; b < f.blocks.size(); ++b) f.blocks[b].count = pf.counts[b];
        f.profiled = true;
        ++r.matched;
    }
    return r;
}

ProfileWeights::ProfileWeights(const Module& m) {
    std::vector<std::int64_t> counts;
    long double total = 0;
    for (const Function& f : m.funcs)
        if (f.profiled)
            for (const Block& b : f.blocks)
                if (b.count > 0) {
                    counts.push_back(b.count);
                    total += static_cast<long double>(b.count);
                }
    std::sort(counts.begin(), counts.end(), [](std::int64_t a, std::int64_t b) { return a > b; });
    long double sum = 0;
    hotCount = INT64_MAX;
    for (std::int64_t c : counts) {
        sum += static_cast<long double>(c);
        hotCount = c;
        if (sum >= total * 0.99L) break;
    }
}

Heat ProfileWeights::callSite(const Function& caller, const Block& b) const {
    if (!caller.profiled || b.count < 0) return Heat::Unknown;
    if (b.count == 0) return Heat::Cold;
    return b.count >= hotCount ? Heat::Hot : Heat::Warm;
}

std::int64_t scaledCount(std::int64_t calleeBlock, std::int64_t calleeEntry, std::int64_t site) {
    if (calleeBlock < 0 || site < 0 || calleeEntry <= 0) return -1;
    const long double v = static_cast<long double>(calleeBlock) * static_cast<long double>(site) / static_cast<long double>(calleeEntry);
    return v > static_cast<long double>(INT64_MAX / 4) ? INT64_MAX / 4 : static_cast<std::int64_t>(v);
}

void alignLoops(Module& m, int bytes, int minTrips) {
    for (Function& f : m.funcs) {
        if (!understood(f)) continue;
        std::map<std::string, std::size_t> at;
        for (std::size_t i = 0; i < f.blocks.size(); ++i) at[f.blocks[i].name] = i;
        const std::int64_t entry = std::max<std::int64_t>(f.blocks[0].count, 1);
        for (std::size_t i = 0; i < f.blocks.size(); ++i) {
            const int t = terminatorOf(f.blocks[i]);
            if (t < 0) continue;
            forEachSuccessor(f.blocks[i].code[static_cast<std::size_t>(t)], [&](const std::string& l) {
                auto it = at.find(l);
                if (it == at.end() || it->second > i || it->second == 0) return;
                Block& top = f.blocks[it->second];
                if (!f.profiled || top.count >= entry * minTrips) top.align = bytes;
            });
        }
    }
}

void layoutByProfile(Module& m, bool orderFunctions) {
    bool any = false;
    for (Function& f : m.funcs)
        if (f.profiled && understood(f)) {
            positionBlocks(f);
            any = true;
        }
    if (any && orderFunctions) positionFunctions(m);
}

}  // namespace opt
}  // namespace okaycodegen
