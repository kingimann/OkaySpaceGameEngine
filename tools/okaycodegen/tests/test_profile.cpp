// Profile-guided optimization and whole-program removal (opt/profile.hpp, opt/unused.cpp): the counters and the
// profile file round trip, a stale or damaged profile is not used, block positioning puts the hot successor next, keeps
// the old order for a weak preference and keeps every edge, procedure positioning puts what never ran last, the
// inliner's view of a call site, and removal keeps the roots and exports. Expected values worked out by hand. Our own code.
#include "check.hpp"

#include "ir/build.hpp"
#include "ir/ir.hpp"
#include "opt/opt.hpp"
#include "opt/profile.hpp"

#include <set>
#include <string>
#include <vector>

using namespace okaycodegen;
using namespace okaycodegen::build;
using okaycodegen_test::check;
using Op = Inst::Op;

namespace {

// f(x): x < 10 goes to "small" (returns 1), else to "big" (returns 2)
Function branchy(const std::string& name) {
    return func(name, 1,
                {block("entry", {op(Op::Clt, 1, v(0), n(10)), br(v(1), "small", "big")}),
                 block("small", {ret(n(1))}),
                 block("big", {ret(n(2))})});
}

Module program() {
    Module m;
    m.funcs.push_back(func("main", 0, {block("entry", {call("f", 0, {n(42)}), ret(v(0))})}));
    m.funcs.push_back(branchy("f"));
    return m;
}

const Global* findGlobal(const Module& m, const std::string& name) {
    for (const Global& g : m.globals)
        if (g.name == name) return &g;
    return nullptr;
}

// The profile a run would write: the global's bytes with the counters set.
std::vector<unsigned char> runProfile(const Module& instrumented, const opt::Instrumented& in,
                                      const std::vector<std::uint64_t>& counts) {
    std::vector<unsigned char> bytes = findGlobal(instrumented, opt::kProfileGlobal)->bytes;
    for (std::size_t i = 0; i < counts.size() && i < in.counters; ++i)
        for (int k = 0; k < 8; ++k) bytes[in.offset + 8 * i + static_cast<std::size_t>(k)] = static_cast<unsigned char>(counts[i] >> (8 * k));
    return bytes;
}

void roundTrip() {
    Module m = program();
    opt::Instrumented in = opt::instrumentModule(m);
    check("instrument: one counter per block", in.counters == 4 && in.functions == 2);
    check("instrument: the global", findGlobal(m, opt::kProfileGlobal) != nullptr &&
                                        findGlobal(m, opt::kProfileGlobal)->bytes.size() == in.bytes &&
                                        in.offset % 8 == 0);
    check("instrument: a counter at each block's start",
          m.funcs[1].blocks[1].code.size() == 6 && m.funcs[1].blocks[1].code[0].op == Op::LeaSym &&
              m.funcs[1].blocks[1].code[4].op == Op::Store);
    // main ran once, f once with x = 42: entry 1, small 0, big 1
    std::vector<unsigned char> file = runProfile(m, in, {1, 1, 0, 1});
    opt::Profile p;
    std::string error;
    check("parse", opt::parseProfile(file, p, error), error);
    check("parse: the functions", p.funcs.size() == 2 && p.funcs[1].name == "f" && p.funcs[1].counts.size() == 3 &&
                                      p.funcs[1].counts[2] == 1 && p.funcs[1].counts[1] == 0);
    Module fresh = program();
    opt::ProfileMatch r = opt::applyProfile(fresh, p);
    check("apply: both match", r.matched == 2 && r.stale == 0 && r.missing == 0);
    check("apply: the counts", fresh.funcs[1].profiled && fresh.funcs[1].blocks[0].count == 1 &&
                                   fresh.funcs[1].blocks[1].count == 0 && fresh.funcs[1].blocks[2].count == 1);
    // stale: f's IR changed (x < 11), so f is left without counts; main still matches
    Module changed = program();
    changed.funcs[1].blocks[0].code[0].b = n(11);
    r = opt::applyProfile(changed, p);
    check("stale: reported", r.matched == 1 && r.stale == 1 && r.staleNames.size() == 1 && r.staleNames[0] == "f");
    check("stale: no counts", !changed.funcs[1].profiled && changed.funcs[1].blocks[0].count == -1);
    // a new function is not in the profile
    Module more = program();
    more.funcs.push_back(branchy("g"));
    r = opt::applyProfile(more, p);
    check("missing: counted", r.missing == 1 && !more.funcs[2].profiled);
    // damaged files are refused
    std::vector<unsigned char> cut(file.begin(), file.begin() + 30);
    check("damaged: cut short", !opt::parseProfile(cut, p, error));
    std::vector<unsigned char> junk = file;
    junk[0] = 'x';
    check("damaged: not a profile", !opt::parseProfile(junk, p, error));
    std::vector<unsigned char> extra = file;
    extra.push_back(0);
    check("damaged: a byte too many", !opt::parseProfile(extra, p, error));
}

void positioning() {
    // big is the hot successor: after positioning it follows entry, small (never ran) is last
    Module m;
    m.funcs.push_back(branchy("f"));
    Function& f = m.funcs[0];
    f.profiled = true;
    f.blocks[0].count = 100;
    f.blocks[1].count = 0;
    f.blocks[2].count = 100;
    opt::layoutByProfile(m, false);
    check("blocks: hot successor next", f.blocks.size() == 3 && f.blocks[0].name == "entry" && f.blocks[1].name == "big" &&
                                            f.blocks[2].name == "small");
    check("blocks: the branch kept", f.blocks[0].code.back().op == Op::Br && f.blocks[0].code.back().label == "small" &&
                                         f.blocks[0].code.back().label2 == "big");
    // a weak preference does not change the order the passes left: the edge to the block that follows counts four
    // times (45 * 4 > 55)
    Module weak;
    weak.funcs.push_back(branchy("f"));
    Function& w = weak.funcs[0];
    w.profiled = true;
    w.blocks[0].count = 100;
    w.blocks[1].count = 45;
    w.blocks[2].count = 55;
    opt::layoutByProfile(weak, false);
    check("blocks: a weak preference keeps the order", w.blocks[1].name == "small" && w.blocks[2].name == "big");
    // a block that fell into the next one gets its jump when it moves
    Module fall;
    fall.funcs.push_back(func("h", 1,
                              {block("entry", {op(Op::Clt, 1, v(0), n(10)), br(v(1), "a", "b")}),
                               block("a", {op(Op::Mov, 2, n(5))}),  // falls into "b"
                               block("b", {ret(n(2))}),
                               block("c", {ret(n(3))})}));
    Function& h = fall.funcs[0];
    h.profiled = true;
    h.blocks[0].count = 10;
    h.blocks[1].count = 0;
    h.blocks[2].count = 10;
    h.blocks[3].count = 0;
    opt::layoutByProfile(fall, false);
    bool aJumps = false;
    for (std::size_t i = 0; i < h.blocks.size(); ++i)
        if (h.blocks[i].name == "a")
            aJumps = (i + 1 < h.blocks.size() && h.blocks[i + 1].name == "b") ||
                     (h.blocks[i].code.back().op == Op::Jmp && h.blocks[i].code.back().label == "b");
    check("blocks: a fall-through keeps its target", aJumps && h.blocks[1].name == "b");
    // a function with no profile is left as it was
    Module plain;
    plain.funcs.push_back(branchy("f"));
    opt::layoutByProfile(plain, true);
    check("blocks: no profile, no change", plain.funcs[0].blocks[1].name == "small");
    // functions: what never ran goes after what ran, main and f stay together
    Module fs;
    fs.funcs.push_back(branchy("never"));
    fs.funcs.push_back(func("main", 0, {block("entry", {call("f", 0, {n(42)}), ret(v(0))})}));
    fs.funcs.push_back(branchy("f"));
    for (Function& x : fs.funcs) {
        x.profiled = true;
        for (Block& b : x.blocks) b.count = x.name == "never" ? 0 : 1;
    }
    opt::layoutByProfile(fs, true);
    check("functions: never-run last", fs.funcs.size() == 3 && fs.funcs[2].name == "never" &&
                                           ((fs.funcs[0].name == "main" && fs.funcs[1].name == "f") ||
                                            (fs.funcs[0].name == "f" && fs.funcs[1].name == "main")));
}

void inlinerView() {
    Module m = program();
    Function& f = m.funcs[1];
    f.profiled = true;
    f.blocks[0].count = 1000;
    f.blocks[1].count = 0;
    f.blocks[2].count = 5;
    opt::ProfileWeights w(m);
    check("heat: never ran is cold", w.callSite(f, f.blocks[1]) == opt::Heat::Cold);
    check("heat: the hottest block is hot", w.callSite(f, f.blocks[0]) == opt::Heat::Hot);
    check("heat: a block under 1% is warm", w.callSite(f, f.blocks[2]) == opt::Heat::Warm);
    check("heat: no profile, unknown", w.callSite(m.funcs[0], m.funcs[0].blocks[0]) == opt::Heat::Unknown);
    check("scaled count", opt::scaledCount(300, 100, 10) == 30 && opt::scaledCount(5, 0, 10) == -1 &&
                              opt::scaledCount(-1, 100, 10) == -1);
}

void removal() {
    Module m;
    m.funcs.push_back(func("main", 0, {block("entry", {call("used", 0, {}), ret(v(0))})}));
    m.funcs.push_back(func("used", 0, {block("entry", {op(Op::GLoad, 0, n(0)), ret(v(0))})}));
    m.funcs[1].blocks[0].code[0].func = "data_used";
    m.funcs.push_back(func("unused", 0, {block("entry", {op(Op::GLoad, 0, n(0)), ret(v(0))})}));
    m.funcs[2].blocks[0].code[0].func = "data_unused";
    m.funcs.push_back(func("by_table", 0, {block("entry", {ret(n(7))})}));
    m.funcs.push_back(func("__okay_fini_x", 0, {block("entry", {ret(n(0))})}));
    Global du, dn, table, own;
    du.name = "data_used";
    dn.name = "data_unused";
    table.name = "__okay_table";  // a name the back end may look for: kept, and what it points at too
    table.relocs.push_back({0, "by_table"});
    own.name = "local_unused";
    m.globals = {du, dn, table, own};
    Module exe = m;
    int gone = opt::removeUnused(exe, false);
    std::set<std::string> fn, gl;
    for (const Function& f : exe.funcs) fn.insert(f.name);
    for (const Global& g : exe.globals) gl.insert(g.name);
    check("removal: the unreached function", gone == 1 && !fn.count("unused"));
    check("removal: roots and what they reach", fn.count("main") && fn.count("used") && fn.count("by_table") &&
                                                    fn.count("__okay_fini_x"));
    check("removal: data", gl.count("data_used") && gl.count("__okay_table") && !gl.count("data_unused") &&
                               !gl.count("local_unused"));
    // an object keeps everything other code can link to; only what is local and unreached goes
    Module obj = m;
    obj.funcs.erase(obj.funcs.begin());  // no main
    obj.funcs.push_back(func("local_helper", 0, {block("entry", {ret(n(1))})}));
    obj.funcs.back().localSym = true;
    // a Windows object's `export "C"` body: local, called only by the entry the back end writes
    obj.funcs.push_back(func("__okay_cbody.okay_f", 0, {block("entry", {ret(n(2))})}));
    obj.funcs.back().localSym = true;
    for (Global& g : obj.globals) g.localSym = g.name == "local_unused";
    gone = opt::removeUnused(obj, true);
    fn.clear();
    for (const Function& f : obj.funcs) fn.insert(f.name);
    check("removal: an object keeps its exports", gone == 1 && fn.count("used") && fn.count("unused") &&
                                                      !fn.count("local_helper") && fn.count("__okay_cbody.okay_f"));
}

}  // namespace

int main() {
    roundTrip();
    positioning();
    inlinerView();
    removal();
    return okaycodegen_test::finish("test_profile");
}
