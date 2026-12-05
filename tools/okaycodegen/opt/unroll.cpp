// Loop unrolling by two (the Faster-Than-Cpp plan, item M7).
//
// A loop of one block that counts i up by 1 and goes round while i < N (the shape loop rotation and loop versioning
// leave: "... i = i + 1 ... t = i < N; br t, h, exit") runs its body twice per turn in a copy, with one test per two
// bodies instead of one per body:
//
//     guard:  ok = i < N and (N - i) >u 1;  br ok, h.x2, h        (room for two bodies)
//     h.x2:   body; body';  br i < N - 1, h.x2, h.x2.end          (body' = body with its own registers)
//     h.x2.end: br i < N, h, exit                                  (the last body, if one is left, runs in h)
//     h:      the loop as written
//
// Why the tests are exact (wrapping 64-bit arithmetic): the original loop runs a body, then continues while the new
// i < N. The copy starts only when i < N and N - i >= 2, so the first body and the one after it both run in the
// original too (after the first, i + 1 < N). From then on i <= N, so N - i read as unsigned is the true distance, and
// ">u 1" is "two more bodies would run". When fewer are left, h.x2.end does what the original's test does at that
// point. So every body runs with the same i, in the same order, as in the loop as written.
//
// Registers that live inside one turn (set in the body before every read, not live at the top of the loop or after
// it) get new names in body', so each has one definition (selection's compare fusion and address folding need that).
// Written from the loop unrolling of Muchnick, "Advanced Compiler Design and Implementation" (1997), 17.4.3, and
// Allen and Kennedy (2001), 8.4, in our own structure; the guard is ours.
#include "opt/opt.hpp"

#include <map>
#include <set>

namespace okaycodegen {
namespace opt {
namespace {

constexpr int kMaxBody = 24;
bool gUnroll = true;  // instructions of the body (twice that in the copy): small loops are the ones that gain

bool unrollOne(Function& f, std::set<std::string>& done) {
    Cfg g = buildCfg(f);
    const int regs = registerCount(f);
    std::vector<char> taken = addressTaken(f);
    taken.resize(static_cast<std::size_t>(regs), 0);
    Liveness live;
    if (!computeLiveness(f, g, taken, live)) return false;
    for (int h = 1; h < g.n; ++h) {
        Block& hb = f.blocks[static_cast<std::size_t>(h)];
        if (done.count(hb.name) || hb.code.size() < 3 || static_cast<int>(hb.code.size()) > kMaxBody + 2) continue;
        const Inst& br = hb.code.back();
        const Inst& cmp = hb.code[hb.code.size() - 2];
        if (br.op != Inst::Op::Br || br.label != hb.name || br.label2 == hb.name || br.a.kind != Operand::Kind::Reg ||
            cmp.op != Inst::Op::Clt || cmp.fp || cmp.low32 || cmp.dst != br.a.reg || cmp.a.kind != Operand::Kind::Reg)
            continue;
        auto ex = g.id.find(br.label2);
        if (ex == g.id.end()) continue;
        const int exit = ex->second;
        // one block before it from outside
        int pre = -1;
        for (int p : g.pred[static_cast<std::size_t>(h)])
            if (p != h) pre = pre == -1 ? p : -2;
        if (pre < 0) continue;
        // the body: no other terminator, no call, no switch; i set once (by i = i + 1), N not set at all
        const int iv = cmp.a.reg;
        std::map<int, int> defs;
        bool ok = true;
        int incs = 0;
        for (std::size_t k = 0; k + 2 < hb.code.size(); ++k) {
            const Inst& x = hb.code[k];
            if (terminatesBlock(x.op) || x.op == Inst::Op::Call || x.op == Inst::Op::Switch || x.op == Inst::Op::Local ||
                x.op == Inst::Op::LeaFrame)
                ok = false;
            forDefs(x, [&](int d) { defs[d] += 1; });
            if (x.dst == iv && x.op == Inst::Op::Add && !x.fp && !x.low32 && x.a.kind == Operand::Kind::Reg &&
                x.a.reg == iv && x.b.kind == Operand::Kind::Imm && x.b.imm == 1)
                ++incs;
        }
        if (!ok || incs != 1 || defs[iv] != 1 || taken[static_cast<std::size_t>(iv)]) continue;
        if (cmp.b.kind == Operand::Kind::Reg && (defs.count(cmp.b.reg) || cmp.b.reg == cmp.dst || taken[static_cast<std::size_t>(cmp.b.reg)]))
            continue;
        if (cmp.b.kind != Operand::Kind::Reg && cmp.b.kind != Operand::Kind::Imm) continue;

        // ---- the change
        done.insert(hb.name);
        int next = regs;
        std::map<int, int> local[2];  // registers of one turn, renamed in both bodies (each name set once in f)
        for (const auto& d : defs) {
            const int r = d.first;
            if (r < 0 || r >= regs || r == iv || r < f.params || taken[static_cast<std::size_t>(r)] ||
                live.in[static_cast<std::size_t>(h)][static_cast<std::size_t>(r)] ||
                live.in[static_cast<std::size_t>(exit)][static_cast<std::size_t>(r)])
                continue;
            bool fpParam = false;
            for (int p : f.fpParams) fpParam = fpParam || p == r;
            if (fpParam) continue;
            local[0][r] = next++;
            local[1][r] = next++;
        }
        const Operand i = Operand::vreg(iv), n = cmp.b;
        const SrcPos pos = cmp.pos;
        auto mk = [&](Inst::Op o, Operand a, Operand b, bool uns) {
            Inst x;
            x.op = o;
            x.dst = next++;
            x.a = a;
            x.b = b;
            x.uns = uns;
            x.pos = pos;
            return x;
        };
        // room for two more bodies: N - i >u 1
        auto room = [&](std::vector<Inst>& code) {
            Inst d = mk(Inst::Op::Sub, n, i, false);
            Inst c = mk(Inst::Op::Cgt, Operand::vreg(d.dst), Operand::number(1), true);
            code.push_back(d);
            code.push_back(c);
            return c.dst;
        };
        auto branch = [&](int c, const std::string& yes, const std::string& no) {
            Inst x;
            x.op = Inst::Op::Br;
            x.a = Operand::vreg(c);
            x.label = yes;
            x.label2 = no;
            x.pos = pos;
            return x;
        };
        const std::string name = hb.name + ".x2", endName = hb.name + ".x2.end", guardName = hb.name + ".x2.guard";
        Block guard, twice, end;
        guard.name = guardName;
        twice.name = name;
        end.name = endName;
        // n1 = N - 1, made in the guard: the copy's own test is then one compare, i < n1 (with the loop's signedness).
        // In the copy i < N held at its start, so N is above the smallest value and N - 1 does not wrap; and i <= N there,
        // so i < N - 1 is exactly "N - i >= 2". The guard's own room test is the unsigned one (i may be anything there).
        const int n1 = next++;
        {
            Inst below = cmp;
            below.dst = next++;
            guard.code.push_back(below);
            const int r = room(guard.code);
            Inst both = mk(Inst::Op::And, Operand::vreg(below.dst), Operand::vreg(r), false);
            guard.code.push_back(both);
            Inst dec = mk(Inst::Op::Sub, n, Operand::number(1), false);
            dec.dst = n1;
            guard.code.push_back(dec);
            guard.code.push_back(branch(both.dst, name, hb.name));
        }
        for (int copy = 0; copy < 2; ++copy)
            for (std::size_t k = 0; k + 2 < hb.code.size(); ++k) {
                Inst x = hb.code[k];
                {
                    const std::map<int, int>& m = local[copy];
                    forUses(x, [&](Operand& o) {
                        if (o.kind != Operand::Kind::Reg) return;
                        auto it = m.find(o.reg);
                        if (it != m.end()) o.reg = it->second;
                    });
                    auto it = m.find(x.dst);
                    if (x.dst >= 0 && it != m.end()) x.dst = it->second;
                }
                twice.code.push_back(x);
            }
        {
            Inst more = cmp;
            more.dst = next++;
            more.b = Operand::vreg(n1);
            twice.code.push_back(more);
            twice.code.push_back(branch(more.dst, name, endName));
        }
        {
            Inst below = cmp;
            below.dst = next++;
            end.code.push_back(below);
            end.code.push_back(branch(below.dst, hb.name, br.label2));
        }
        // the block in front now goes to the guard (by its jump or branch, or by falling in: the guard goes where h was)
        for (Inst& x : f.blocks[static_cast<std::size_t>(pre)].code)
            forEachSuccessor(x, [&](std::string& l) {
                if (l == hb.name) l = guardName;
            });
        bool preFalls = pre + 1 == h;
        for (const Inst& x : f.blocks[static_cast<std::size_t>(pre)].code)
            if (terminatesBlock(x.op)) preFalls = false;
        if (!preFalls && pre != h - 1) {
            // the block before h in the layout (not the one in front) must not fall into the guard
            Block& before = f.blocks[static_cast<std::size_t>(h - 1)];
            bool falls = true;
            for (const Inst& x : before.code)
                if (terminatesBlock(x.op)) falls = false;
            if (falls) {
                Inst j;
                j.op = Inst::Op::Jmp;
                j.label = hb.name;
                before.code.push_back(j);
            }
        }
        std::vector<Block> placed = {std::move(guard), std::move(twice), std::move(end)};
        f.blocks.insert(f.blocks.begin() + h, std::make_move_iterator(placed.begin()), std::make_move_iterator(placed.end()));
        return true;
    }
    return false;
}

}  // namespace

void setUnrollLoops(bool on) { gUnroll = on; }

bool unrollLoops(Function& f) {
    if (!gUnroll || !understood(f)) return false;
    std::set<std::string> done;
    bool any = false;
    for (int k = 0; k < 64 && unrollOne(f, done); ++k) any = true;
    return any;
}

}  // namespace opt
}  // namespace okaycodegen
