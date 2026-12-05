// Scalar replacement of stack slots (the idea of "scalar replacement of aggregates": a local whose parts are only read
// and written at known offsets need not live in memory; Muchnick, "Advanced Compiler Design and Implementation", 12.2).
// A stack slot (Local) is replaced by one register per part ("field": an offset and a width) when every use of its
// address is one of:
//   - a Load or Store of exactly one field, through the address or an address a constant number of bytes into it
//     (a Mov or an Add/Sub of a constant, each register written once),
//   - an argument of a call, when the front end promised that calls do not keep the address (Inst::noEscape on the
//     Local: OkayScript's borrows end when the call returns) and the call has no integer result that could be an
//     address into the slot. Around such a call every field is stored to the slot before it and read back after it.
// A field read before it is surely written also keeps the slot (and, without the promise, one handed to a call
// unwritten). A narrower access inside an 8-byte field (an optional's 4-byte tag in the word a copy of the whole value
// moves as 8 bytes) reads the field shifted and narrowed, and writes it by masking in the new bytes (little-endian, as
// every target is); such a partial write needs the field surely written before it. Anything else (the address stored
// as a value, compared, returned, given to a call without the promise, accesses that overlap any other way) leaves the
// slot in memory. A Load becomes a Mov of the field's register narrowed to
// the load's width (a narrowing Mov, as the load would have extended), a Store becomes a Mov into it; DCE then removes
// the slot when nothing else needs it. Nothing reads memory that is not written in the original program, and every
// value read is the one the original Load would have read, so the results are unchanged.
#include "opt/opt.hpp"

#include <algorithm>
#include <cstdint>
#include <map>

namespace okaycodegen {
namespace opt {
namespace {

constexpr int kMaxFields = 16;

struct Slot {
    int reg = -1;          // the Local's register
    long long size = 0;    // its size in bytes
    bool noEscape = false; // calls do not keep its address
    bool bad = false;
    std::map<long long, int> fields;  // offset -> width
    std::vector<std::pair<long long, int>> accesses;  // every (offset, width) read or written, before fields are made
};

// The field (offset, width) that holds the access (off, w), or fields.end(): a field holds the accesses with its offset
// and width and, for an 8-byte integer field, narrower ones inside it (a 4-byte tag read out of a word that a copy of
// the whole struct moved as 8 bytes).
std::map<long long, int>::const_iterator fieldOf(const Slot& s, long long off) {
    auto it = s.fields.upper_bound(off);
    if (it == s.fields.begin()) return s.fields.end();
    --it;
    return off < it->first + it->second ? it : s.fields.end();
}

struct Derived {
    int slot = -1;
    long long off = 0;
};

bool vecLoad(const Inst& in) { return in.op == Inst::Op::Vec && in.vop == Inst::VecOp::Load; }
bool vecStore(const Inst& in) { return in.op == Inst::Op::Vec && in.vop == Inst::VecOp::Store; }

}  // namespace

void promoteLocals(Function& f) {
    if (!understood(f) || f.varIntNamed >= 0) return;  // variadic: its first Local is the frame base
    const int regs = registerCount(f);
    std::vector<int> defs(static_cast<std::size_t>(regs), 0);
    for (int p = 0; p < f.params; ++p) defs[static_cast<std::size_t>(p)] += 1;
    for (int p : f.fpParams) defs[static_cast<std::size_t>(p)] += 1;
    for (const Block& b : f.blocks)
        for (const Inst& in : b.code) forDefs(in, [&](int d) { defs[static_cast<std::size_t>(d)] += 1; });
    std::vector<char> taken = addressTaken(f);

    std::vector<Slot> slots;
    std::vector<Derived> der(static_cast<std::size_t>(regs));
    for (const Block& b : f.blocks)
        for (const Inst& in : b.code)
            if (in.op == Inst::Op::Local && in.dst >= 0 && defs[static_cast<std::size_t>(in.dst)] == 1 &&
                in.a.kind == Operand::Kind::Imm && !taken[static_cast<std::size_t>(in.dst)]) {
                Slot s;
                s.reg = in.dst;
                s.size = in.a.imm;
                s.noEscape = in.noEscape;
                der[static_cast<std::size_t>(in.dst)] = Derived{static_cast<int>(slots.size()), 0};
                slots.push_back(s);
            }
    if (slots.empty()) return;
    auto derivedOf = [&](const Operand& o) -> const Derived* {
        if (o.kind != Operand::Kind::Reg || o.reg < 0 || o.reg >= regs) return nullptr;
        const Derived& d = der[static_cast<std::size_t>(o.reg)];
        return d.slot >= 0 ? &d : nullptr;
    };
    // Addresses made from a slot's address: to a fixed point (a copy may come before its source in the layout).
    for (bool again = true; again;) {
        again = false;
        for (const Block& b : f.blocks)
            for (const Inst& in : b.code) {
                if (in.dst < 0 || der[static_cast<std::size_t>(in.dst)].slot >= 0) continue;
                const Derived* src = nullptr;
                long long add = 0;
                if (in.op == Inst::Op::Mov && in.extra == 8 && !in.fp) {
                    src = derivedOf(in.a);
                } else if ((in.op == Inst::Op::Add || in.op == Inst::Op::Sub) && !in.fp) {
                    if ((src = derivedOf(in.a)) && in.b.kind == Operand::Kind::Imm) {
                        add = in.op == Inst::Op::Add ? in.b.imm : -in.b.imm;
                    } else if (in.op == Inst::Op::Add && (src = derivedOf(in.b)) && in.a.kind == Operand::Kind::Imm) {
                        add = in.a.imm;
                    } else {
                        src = nullptr;
                    }
                }
                if (!src) continue;
                if (defs[static_cast<std::size_t>(in.dst)] != 1 || taken[static_cast<std::size_t>(in.dst)]) {
                    slots[static_cast<std::size_t>(src->slot)].bad = true;  // an address in a register set twice
                    continue;
                }
                der[static_cast<std::size_t>(in.dst)] = Derived{src->slot, src->off + add};
                again = true;
            }
    }
    auto access = [&](const Derived& d, int width) {
        Slot& s = slots[static_cast<std::size_t>(d.slot)];
        if (width != 1 && width != 2 && width != 4 && width != 8 && width != 16) width = 8;
        if (d.off < 0 || d.off + width > s.size) {
            s.bad = true;
            return;
        }
        s.accesses.push_back({d.off, width});
    };
    // Every use of an address made from a slot.
    for (const Block& b : f.blocks)
        for (const Inst& in : b.code) {
            const bool defines = in.dst >= 0 && der[static_cast<std::size_t>(in.dst)].slot >= 0 &&
                                 in.op != Inst::Op::Local;
            if (in.op == Inst::Op::Load && !in.fp) {
                if (const Derived* d = derivedOf(in.a)) access(*d, in.extra);
                continue;
            }
            if (in.op == Inst::Op::Store && !in.fp) {
                if (const Derived* d = derivedOf(in.a)) access(*d, in.extra == 0 ? 8 : in.extra);
                if (const Derived* d = derivedOf(in.b)) slots[static_cast<std::size_t>(d->slot)].bad = true;
                continue;
            }
            if (in.op == Inst::Op::Call) {
                const bool result = (in.dst >= 0 && !in.fp) || in.b.kind == Operand::Kind::Reg;
                for (const Operand& o : in.args)
                    if (const Derived* d = derivedOf(o)) {
                        Slot& s = slots[static_cast<std::size_t>(d->slot)];
                        if (!s.noEscape || result) s.bad = true;
                    }
                if (const Derived* d = derivedOf(in.a)) slots[static_cast<std::size_t>(d->slot)].bad = true;
                for (const Operand& o : in.memArgs)
                    if (const Derived* d = derivedOf(o)) slots[static_cast<std::size_t>(d->slot)].bad = true;
                for (const Operand& o : in.fpArgs)
                    if (const Derived* d = derivedOf(o)) slots[static_cast<std::size_t>(d->slot)].bad = true;
                continue;
            }
            if (in.op == Inst::Op::Vec && (in.vop == Inst::VecOp::Load || in.vop == Inst::VecOp::Store)) {
                // a vector (design note 61): a 16-byte field, kept in one vector register
                if (const Derived* d = derivedOf(in.a)) access(*d, 16);
                if (const Derived* d = derivedOf(in.b)) slots[static_cast<std::size_t>(d->slot)].bad = true;
                continue;
            }
            if (defines) continue;  // a Mov or Add that makes another address: followed above
            forUses(in, [&](const Operand& o) {
                if (const Derived* d = derivedOf(o)) slots[static_cast<std::size_t>(d->slot)].bad = true;
            });
        }
    // The fields: the widest access at each place, holding the narrower accesses inside an 8-byte one. Accesses that
    // overlap any other way keep the slot in memory.
    for (Slot& s : slots) {
        if (s.bad || s.accesses.empty()) continue;
        std::sort(s.accesses.begin(), s.accesses.end(), [](const std::pair<long long, int>& x, const std::pair<long long, int>& y) {
            return x.first != y.first ? x.first < y.first : x.second > y.second;
        });
        long long at = -1, width = 0;
        for (const auto& a : s.accesses) {
            if (at >= 0 && a.first < at + width) {
                const bool inside = a.first + a.second <= at + width;
                const bool same = a.first == at && a.second == width;
                if (!same && !(inside && width == 8 && a.second < 8)) s.bad = true;
                continue;
            }
            at = a.first;
            width = a.second;
            s.fields.emplace(at, static_cast<int>(width));
        }
    }
    // Fields must not overlap.
    for (Slot& s : slots) {
        if (s.bad || s.fields.empty()) continue;
        if (static_cast<int>(s.fields.size()) > kMaxFields) {
            s.bad = true;
            continue;
        }
        long long end = -1;
        for (const auto& fw : s.fields) {
            if (fw.first < end) s.bad = true;
            end = fw.first + fw.second;
        }
    }
    // A field read (or handed to a call) before it is surely written keeps its slot in memory: the register would
    // hold something else than the bytes the stack happened to have there (a C program reading memory it never set
    // must keep seeing those bytes). Forward "surely written" sets, met by intersection (Aho, Lam, Sethi, Ullman,
    // available expressions).
    {
        std::vector<std::map<long long, int>> bit(slots.size());
        for (std::size_t i = 0; i < slots.size(); ++i) {
            int k = 0;
            for (const auto& fw : slots[i].fields) bit[i][fw.first] = k++;
        }
        auto allOf = [&](std::size_t i) {
            return slots[i].fields.size() >= 32 ? ~0u : (1u << slots[i].fields.size()) - 1u;
        };
        const Cfg g = buildCfg(f);
        const std::size_t n = slots.size();
        // in[b][i]: the fields of slot i surely written on every path into block b
        std::vector<std::vector<unsigned>> in(static_cast<std::size_t>(g.n), std::vector<unsigned>(n, ~0u));
        std::vector<std::vector<unsigned>> out = in;
        std::vector<unsigned> none(n, 0u);
        auto step = [&](const Inst& ins, std::vector<unsigned>& w, bool check) {
            if (vecStore(ins) || (ins.op == Inst::Op::Store && !ins.fp)) {
                if (const Derived* d = derivedOf(ins.a)) {
                    const std::size_t si = static_cast<std::size_t>(d->slot);
                    if (!slots[si].bad) {
                        auto fd = fieldOf(slots[si], d->off);
                        const unsigned m = 1u << bit[si].at(fd->first);
                        // a store of part of a field keeps the rest of it: that part must have been written before
                        const int sw = vecStore(ins) ? 16 : (ins.extra == 0 ? 8 : ins.extra);
                        if (check && (fd->first != d->off || fd->second != sw) && !(w[si] & m)) slots[si].bad = true;
                        w[si] |= m;
                    }
                }
            } else if (vecLoad(ins) || (ins.op == Inst::Op::Load && !ins.fp)) {
                if (const Derived* d = derivedOf(ins.a)) {
                    const std::size_t si = static_cast<std::size_t>(d->slot);
                    if (check && !slots[si].bad && !(w[si] & (1u << bit[si].at(fieldOf(slots[si], d->off)->first))))
                        slots[si].bad = true;
                }
            } else if (ins.op == Inst::Op::Call) {
                for (const Operand& o : ins.args)
                    if (const Derived* d = derivedOf(o)) {
                        const std::size_t si = static_cast<std::size_t>(d->slot);
                        if (slots[si].bad) continue;
                        // (a noEscape slot may go to a call unwritten: OkayScript's result slots are written by
                        // the callee, and the language reads no memory it has not set)
                        if (check && !slots[si].noEscape && (w[si] & allOf(si)) != allOf(si)) slots[si].bad = true;
                        w[si] = ~0u;  // read back after the call
                    }
            }
        };
        for (bool changed = true; changed;) {
            changed = false;
            for (int b = 0; b < g.n; ++b) {
                std::vector<unsigned> w = b == 0 ? none : std::vector<unsigned>(n, ~0u);
                if (b != 0) {
                    bool anyPred = false;
                    for (int p : g.pred[static_cast<std::size_t>(b)]) {
                        anyPred = true;
                        for (std::size_t i = 0; i < n; ++i) w[i] &= out[static_cast<std::size_t>(p)][i];
                    }
                    if (!anyPred) w = none;
                }
                in[static_cast<std::size_t>(b)] = w;
                for (const Inst& ins : f.blocks[static_cast<std::size_t>(b)].code) {
                    step(ins, w, false);
                    if (terminatesBlock(ins.op)) break;
                }
                if (w != out[static_cast<std::size_t>(b)]) {
                    out[static_cast<std::size_t>(b)] = w;
                    changed = true;
                }
            }
        }
        for (int b = 0; b < g.n; ++b) {
            std::vector<unsigned> w = in[static_cast<std::size_t>(b)];
            for (const Inst& ins : f.blocks[static_cast<std::size_t>(b)].code) {
                step(ins, w, true);
                if (terminatesBlock(ins.op)) break;
            }
        }
    }
    bool any = false;
    for (const Slot& s : slots) any = any || (!s.bad && !s.fields.empty());
    if (!any) return;

    // One register per field.
    int next = regs;
    std::vector<std::map<long long, int>> fieldReg(slots.size());
    for (std::size_t i = 0; i < slots.size(); ++i)
        if (!slots[i].bad)
            for (const auto& fw : slots[i].fields) fieldReg[i][fw.first] = next++;
    auto ok = [&](const Derived* d) { return d && !slots[static_cast<std::size_t>(d->slot)].bad; };

    for (Block& b : f.blocks) {
        std::vector<Inst> out;
        out.reserve(b.code.size());
        for (Inst& in : b.code) {
            if ((vecLoad(in) || vecStore(in)) && ok(derivedOf(in.a))) {
                // design note 61: the field's vector register instead of the 16 bytes
                const Derived* d = derivedOf(in.a);
                const int field = fieldReg[static_cast<std::size_t>(d->slot)].at(d->off);
                Inst mv = in;
                mv.vop = Inst::VecOp::Mov;
                mv.dst = vecLoad(in) ? in.dst : field;
                mv.a = vecLoad(in) ? Operand::vreg(field) : in.b;
                mv.b = Operand::none();
                out.push_back(mv);
                continue;
            }
            if (in.op == Inst::Op::Load && !in.fp && ok(derivedOf(in.a))) {
                const Derived* d = derivedOf(in.a);
                const auto fd = fieldOf(slots[static_cast<std::size_t>(d->slot)], d->off);
                Operand from = Operand::vreg(fieldReg[static_cast<std::size_t>(d->slot)].at(fd->first));
                if (d->off != fd->first) {  // a part further into a wider field: shift it down (little-endian targets)
                    Inst sh;
                    sh.op = Inst::Op::Shr;
                    sh.dst = next++;
                    sh.a = from;
                    sh.b = Operand::number(8 * (d->off - fd->first));
                    sh.pos = in.pos;
                    out.push_back(sh);
                    from = Operand::vreg(sh.dst);
                }
                Inst mv;
                mv.op = Inst::Op::Mov;
                mv.dst = in.dst;
                mv.a = from;
                mv.extra = in.extra == 0 ? 8 : in.extra;
                mv.uns = in.uns;
                mv.pos = in.pos;
                out.push_back(mv);
                continue;
            }
            if (in.op == Inst::Op::Store && !in.fp && ok(derivedOf(in.a))) {
                const Derived* d = derivedOf(in.a);
                const auto fd = fieldOf(slots[static_cast<std::size_t>(d->slot)], d->off);
                const int field = fieldReg[static_cast<std::size_t>(d->slot)].at(fd->first);
                const int width = in.extra == 0 ? 8 : in.extra;
                if (d->off == fd->first && width == fd->second) {
                    Inst mv;
                    mv.op = Inst::Op::Mov;
                    mv.dst = field;
                    mv.a = in.b;
                    mv.pos = in.pos;
                    out.push_back(mv);
                    continue;
                }
                // part of a wider field: field = (field & ~mask) | (zero-extended value << shift)
                const int shift = static_cast<int>(8 * (d->off - fd->first));
                const std::uint64_t mask = ((width >= 8 ? ~0ull : (1ull << (8 * width)) - 1ull)) << shift;
                Inst z;
                z.op = Inst::Op::Mov;
                z.dst = next++;
                z.a = in.b;
                z.extra = width;
                z.uns = true;
                z.pos = in.pos;
                out.push_back(z);
                int part = z.dst;
                if (shift > 0) {
                    Inst sh;
                    sh.op = Inst::Op::Shl;
                    sh.dst = next++;
                    sh.a = Operand::vreg(part);
                    sh.b = Operand::number(shift);
                    sh.pos = in.pos;
                    out.push_back(sh);
                    part = sh.dst;
                }
                Inst keep;
                keep.op = Inst::Op::And;
                keep.dst = next++;
                keep.a = Operand::vreg(field);
                keep.b = Operand::number(static_cast<std::int64_t>(~mask));
                keep.pos = in.pos;
                out.push_back(keep);
                Inst join;
                join.op = Inst::Op::Or;
                join.dst = field;
                join.a = Operand::vreg(keep.dst);
                join.b = Operand::vreg(part);
                join.pos = in.pos;
                out.push_back(join);
                continue;
            }
            if (in.op == Inst::Op::Call) {
                // the slots this call is given: their fields go to memory before it and come back after it
                std::vector<std::pair<const Derived*, int>> given;  // (address, register holding it)
                for (const Operand& o : in.args)
                    if (ok(derivedOf(o))) given.push_back({derivedOf(o), o.reg});
                std::vector<Inst> after;
                std::vector<int> done;
                for (const auto& g : given) {
                    const int si = g.first->slot;
                    if (std::find(done.begin(), done.end(), si) != done.end()) continue;
                    done.push_back(si);
                    for (const auto& fw : slots[static_cast<std::size_t>(si)].fields) {
                        int addr = next++;
                        Inst ad;
                        ad.op = Inst::Op::Add;
                        ad.dst = addr;
                        ad.a = Operand::vreg(g.second);
                        ad.b = Operand::number(fw.first - g.first->off);
                        ad.pos = in.pos;
                        out.push_back(ad);
                        Inst st;
                        st.op = Inst::Op::Store;
                        st.a = Operand::vreg(addr);
                        st.b = Operand::vreg(fieldReg[static_cast<std::size_t>(si)].at(fw.first));
                        st.extra = fw.second;
                        st.pos = in.pos;
                        Inst ld;
                        ld.op = Inst::Op::Load;
                        ld.dst = fieldReg[static_cast<std::size_t>(si)].at(fw.first);
                        ld.a = Operand::vreg(addr);
                        ld.extra = fw.second;
                        ld.uns = true;
                        ld.pos = in.pos;
                        if (fw.second == 16) {  // a vector field (design note 61)
                            st.op = ld.op = Inst::Op::Vec;
                            st.vop = Inst::VecOp::Store;
                            ld.vop = Inst::VecOp::Load;
                            st.extra = ld.extra = 4;
                            ld.uns = false;
                        }
                        out.push_back(st);
                        after.push_back(ld);
                    }
                }
                out.push_back(std::move(in));
                for (Inst& x : after) out.push_back(std::move(x));
                continue;
            }
            out.push_back(std::move(in));
        }
        b.code = std::move(out);
    }
}

}  // namespace opt
}  // namespace okaycodegen
