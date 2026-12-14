// The bytecode verifier (Verify.hpp). Written for this project from the general method of verification by abstract
// interpretation: a worklist over instructions, each holding the abstract state every path into it must share (operand
// height, open try handlers, which stack slots are known to hold text). A state only ever loses text facts when paths
// merge, so the work ends.
#include "okayscript/Verify.hpp"
#include "okayscript/Value.hpp"   // IntKind, RealKind
#include "okayscript/Environment.hpp"
#include <algorithm>
#include <sstream>

namespace okayscript {

namespace {

struct AbsState {
    int h = -1;                ///< operand stack height; -1 = no path reaches here yet
    int tries = 0;             ///< try handlers open
    std::vector<int> text;     ///< stack positions (0 = bottom) known to hold text, sorted
};

class Verifier {
public:
    Verifier(const Chunk& c, ChunkRole role, const std::vector<std::string>& params) : m_c(c), m_role(role), m_params(params) {}

    std::string Run() {
        if (!Shape()) return m_err;
        const std::size_t n = m_c.code.size();
        m_at.assign(n, AbsState{});
        m_at[0].h = 0;
        m_work.push_back(0);
        while (!m_work.empty()) {
            const std::size_t pc = m_work.back();
            m_work.pop_back();
            if (!Step(pc)) return m_err;
        }
        return std::string();
    }

private:
    const Chunk& m_c;
    ChunkRole m_role;
    const std::vector<std::string>& m_params;
    std::string m_err;
    std::vector<AbsState> m_at;
    std::vector<std::size_t> m_work;

    bool Fail(const std::string& why) { m_err = why; return false; }
    bool FailAt(std::size_t pc, const std::string& why) {
        std::ostringstream o;
        o << "instruction " << pc << " (" << OpName(m_c.code[pc].op) << "): " << why;
        return Fail(o.str());
    }
    static std::string Range(const char* what, long long i, std::size_t size) {
        std::ostringstream o;
        o << what << ' ' << i << " is out of range (the chunk has " << size << ")";
        return o.str();
    }

    // ---- The chunk's shape: sizes, role ----
    bool Shape() {
        const Chunk& c = m_c;
        if (c.code.empty()) return Fail("the chunk has no code");
        if (c.code.size() > kMaxCodeLength) return Fail("the chunk is too long");
        if (c.maxStack < 0 || c.maxStack > kMaxStackSlots) return Fail("the chunk's stack size is out of range");
        if (c.loops < 0 || c.loops > kMaxLoopCounters) return Fail("the chunk's loop counter count is out of range");
        if (c.iterators < 0 || c.iterators > kMaxLoopCounters) return Fail("the chunk's iterator count is out of range");
        if (c.slotNames.size() > kMaxLocalSlots) return Fail("the chunk has too many local slots");
        for (const auto& l : c.lambdas) if (!l || !l->body) return Fail("the chunk has an empty lambda");
        const bool frame = m_role == ChunkRole::Function || m_role == ChunkRole::Lambda;
        if (!frame) {
            if (!c.slotNames.empty() || !c.paramSlot.empty() || !c.boxNames.empty())
                return Fail("top-level and expression code can't have local slots");
            return true;
        }
        if (c.paramSlot.size() != m_params.size()) return Fail("the chunk's parameter slots don't match its parameters");
        for (std::size_t i = 0; i < c.paramSlot.size(); ++i) {
            const int s = c.paramSlot[i];
            if (s >= 0) {
                if ((std::size_t)s >= c.slotNames.size()) return Fail(Range("parameter slot", s, c.slotNames.size()));
                continue;
            }
            if (s != -1) return Fail("a parameter slot is negative");
            // no slot: the parameter lives in the frame's closure box, which only exists when boxNames has names
            if (std::find(c.boxNames.begin(), c.boxNames.end(), m_params[i]) == c.boxNames.end())
                return Fail("parameter '" + m_params[i] + "' has neither a slot nor a place in the closure box");
        }
        return true;
    }

    // ---- Operand checks ----
    bool Str(std::size_t pc, int k) {
        if (k < 0 || (std::size_t)k >= m_c.strings.size()) return FailAt(pc, Range("string", k, m_c.strings.size()));
        return true;
    }
    bool Slot(std::size_t pc, int s) {
        if (s < 0 || (std::size_t)s >= m_c.slotNames.size()) return FailAt(pc, Range("slot", s, m_c.slotNames.size()));
        return true;
    }
    bool SlotOrNone(std::size_t pc, int s) { return s == -1 || Slot(pc, s); }
    bool Cache(std::size_t pc, int b) {
        if (b < 0 || (std::size_t)b >= m_c.caches.size()) return FailAt(pc, Range("name cache", b, m_c.caches.size()));
        return true;
    }
    bool Target(std::size_t pc, int t) {
        if (t < 0 || (std::size_t)t >= m_c.code.size()) return FailAt(pc, Range("jump target", t, m_c.code.size()));
        return true;
    }
    bool Flag(std::size_t pc, int v, const char* what) {
        if (v != 0 && v != 1) return FailAt(pc, std::string(what) + " must be 0 or 1");
        return true;
    }
    static bool TokOk(Tok t) { return (int)t >= 0 && (int)t <= (int)Tok::Is; }

    // ---- Abstract states ----
    static bool IsText(const AbsState& s, int pos) { return std::binary_search(s.text.begin(), s.text.end(), pos); }
    static void DropFrom(AbsState& s, int h) {   // forget text facts at positions >= h
        while (!s.text.empty() && s.text.back() >= h) s.text.pop_back();
    }
    /// pop p values, push q values (text when `text`).
    bool Effect(std::size_t pc, AbsState& s, int p, int q, bool text = false) {
        if (p < 0 || q < 0) return FailAt(pc, "a count is negative");
        if (s.h < p) return FailAt(pc, "the stack has too few values");
        s.h -= p;
        DropFrom(s, s.h);
        if (s.h + q > m_c.maxStack) return FailAt(pc, "the stack grows past the chunk's stack size");
        if (text && q > 0) s.text.push_back(s.h + q - 1);
        s.h += q;
        return true;
    }
    bool Need(std::size_t pc, const AbsState& s, int n) {
        if (s.h < n) return FailAt(pc, "the stack has too few values");
        return true;
    }
    /// A path reaches `to` with state s.
    bool Reach(std::size_t from, std::size_t to, const AbsState& s) {
        if (to >= m_c.code.size()) return FailAt(from, "the code runs off its end");
        AbsState& t = m_at[to];
        if (t.h < 0) { t = s; m_work.push_back(to); return true; }
        if (t.h != s.h) {
            std::ostringstream o;
            o << "paths into instruction " << to << " disagree on the stack height (" << t.h << " and " << s.h << ")";
            return FailAt(from, o.str());
        }
        if (t.tries != s.tries) return FailAt(from, "paths into instruction " + std::to_string(to) + " disagree on the open try handlers");
        std::vector<int> both;
        std::set_intersection(t.text.begin(), t.text.end(), s.text.begin(), s.text.end(), std::back_inserter(both));
        if (both.size() != t.text.size()) { t.text = std::move(both); m_work.push_back(to); }
        return true;
    }

    bool Step(std::size_t pc) {
        const Instr& in = m_c.code[pc];
        AbsState s = m_at[pc];
        if ((unsigned)in.op >= (unsigned)Op::Count) return FailAt(pc, "unknown op " + std::to_string((unsigned)in.op));
        if (!TokOk(in.tok)) return FailAt(pc, "unknown token");
        const std::size_t next = pc + 1;
        switch (in.op) {
            case Op::Line: break;
            case Op::PushNum: case Op::PushNull: case Op::PushBool:
                if (!Effect(pc, s, 0, 1)) return false;
                break;
            case Op::PushDefault:
                if (in.a < 0 || in.a > 255) return FailAt(pc, "the kind is out of range");
                if (!Effect(pc, s, 0, 1, (in.a & 0x0F) == KString)) return false;
                break;
            case Op::PushInt:
            case Op::PushReal:
                if (in.k < 0 || (std::size_t)in.k >= m_c.ints.size()) return FailAt(pc, Range("whole number", in.k, m_c.ints.size()));
                if (in.op == Op::PushInt && (in.a < 0 || in.a > (int)IntKind::Lit)) return FailAt(pc, "the whole number's type is out of range");
                if (in.op == Op::PushReal && (in.a < 0 || in.a > (int)RealKind::Lit)) return FailAt(pc, "the float's type is out of range");
                if (!Effect(pc, s, 0, 1)) return false;
                break;
            case Op::PushStr:
                if (!Str(pc, in.k) || !Effect(pc, s, 0, 1, true)) return false;
                break;
            case Op::Pop:
                if (!Effect(pc, s, 1, 0)) return false;
                break;
            case Op::Load:
                if (!Str(pc, in.k) || !Cache(pc, in.b) || !Effect(pc, s, 0, 1)) return false;
                break;
            case Op::Store:
                if (!Str(pc, in.k) || !Cache(pc, in.b) || !Need(pc, s, 1)) return false;
                break;
            case Op::StorePop:
                if (!Str(pc, in.k) || !Cache(pc, in.b) || !Effect(pc, s, 1, 0)) return false;
                break;
            case Op::LoadSlot:
                if (!Slot(pc, in.a) || !Str(pc, in.k) || !Cache(pc, in.b) || !Effect(pc, s, 0, 1)) return false;
                break;
            case Op::StoreSlot:
                if (!Slot(pc, in.a) || !Str(pc, in.k) || !Cache(pc, in.b) || !Need(pc, s, 1)) return false;
                break;
            case Op::StoreSlotPop: case Op::AppendSlot:
                if (!Slot(pc, in.a) || !Str(pc, in.k) || !Cache(pc, in.b) || !Effect(pc, s, 1, 0)) return false;
                break;
            case Op::Define:
                if (!Str(pc, in.k) || !Effect(pc, s, 1, 0)) return false;
                break;
            case Op::DefineSlot:
                if (!Slot(pc, in.a) || !Str(pc, in.k) || !Effect(pc, s, 1, 0)) return false;
                break;
            case Op::DefineTyped:
                if (!SlotOrNone(pc, in.a) || !Str(pc, in.k)) return false;
                if (in.b < 0 || in.b > 255) return FailAt(pc, "the kind is out of range");
                if (!Effect(pc, s, 1, 0)) return false;
                break;
            case Op::StaticSetJump:
                if (!Str(pc, in.k) || !Target(pc, in.a) || !Reach(pc, (std::size_t)in.a, s)) return false;
                break;
            case Op::DefineStatic:
                if (!Str(pc, in.k)) return false;
                if (in.b < 0 || in.b > 255) return FailAt(pc, "the kind is out of range");
                if (!Effect(pc, s, 1, 0)) return false;
                break;
            case Op::LoadQualified: case Op::GetName: case Op::CompoundCur:
                if (!Str(pc, in.k) || !Effect(pc, s, 0, 1)) return false;
                break;
            case Op::AssignQualified: case Op::AssignName: case Op::CompoundStore:
                if (!Str(pc, in.k) || !Need(pc, s, 1)) return false;
                break;
            case Op::Binary:
                if (!Effect(pc, s, 2, 1)) return false;
                break;
            case Op::RangeStart:   // the two ends stay on the stack (as numbers: no text facts)
                if (!Flag(pc, in.a, "the repeat flag") || !Effect(pc, s, 2, 2)) return false;
                break;
            case Op::PlaceGuard:   // design note 134: a start walks a name; the others look at the value on top
                if (in.a < 1 || in.a > 15 || in.b < 0 || in.b > 2) return FailAt(pc, "place_guard: a bad mode");
                if ((in.a & 13) && !Str(pc, in.k)) return false;
                if ((in.a & 8) && !Str(pc, in.c)) return false;
                if (!(in.a & 1) && !Need(pc, s, 1)) return false;
                break;
            case Op::BinaryK: case Op::Unary: case Op::ToBool: case Op::CopyValue:
                if (!Effect(pc, s, 1, 1)) return false;
                break;
            case Op::CompareJump:
                if (!Target(pc, in.a) || !Effect(pc, s, 2, 0) || !Reach(pc, (std::size_t)in.a, s)) return false;
                break;
            case Op::CompareJumpK: case Op::JumpIfFalse: case Op::JumpIfTrue:
                if (!Target(pc, in.a) || !Effect(pc, s, 1, 0) || !Reach(pc, (std::size_t)in.a, s)) return false;
                break;
            case Op::Jump:
                if (!Target(pc, in.a)) return false;
                return Reach(pc, (std::size_t)in.a, s);
            case Op::JumpIfFalseKeep: case Op::JumpIfTrueKeep: case Op::JumpUnlessNullishKeep:
                if (!Target(pc, in.a) || !Need(pc, s, 1) || !Reach(pc, (std::size_t)in.a, s)) return false;
                if (!Effect(pc, s, 1, 0)) return false;
                break;
            case Op::JumpIfNullishNull:
                if (!Target(pc, in.a) || !Effect(pc, s, 1, 1) || !Reach(pc, (std::size_t)in.a, s)) return false;
                break;
            case Op::SkipUnlessIndexable: {
                if (!Target(pc, in.a)) return false;
                if (in.b < 1) return FailAt(pc, "the value count must be at least 1");
                if (!Flag(pc, in.c, "the keep flag") || !Need(pc, s, in.b)) return false;
                AbsState j = s;
                if (!Effect(pc, j, in.b, 1) || !Reach(pc, (std::size_t)in.a, j)) return false;
                break;
            }
            case Op::Index:
                if (!Effect(pc, s, 2, 1)) return false;
                break;
            case Op::IndexStore: case Op::IndexCompound:
                if (!Effect(pc, s, 3, 1)) return false;
                break;
            case Op::Member: case Op::Cast:
                if (!Str(pc, in.k) || !Effect(pc, s, 1, 1)) return false;
                break;
            case Op::MemberSet:
                if (!Str(pc, in.k) || !Effect(pc, s, 2, 1)) return false;
                break;
            case Op::MethodCall:
                if (in.a < 0 || in.a >= kMaxStackSlots) return FailAt(pc, "the argument count is out of range");
                if (!Str(pc, in.k) || !Effect(pc, s, in.a + 1, 1)) return false;
                break;
            case Op::Call:
                if (!Str(pc, in.k)) return false;
                if (in.b < 0 || (std::size_t)in.b >= m_c.calls.size()) return FailAt(pc, Range("call cache", in.b, m_c.calls.size()));
                if (!Effect(pc, s, in.a, 1)) return false;
                break;
            case Op::CallNamed:
                if (!Str(pc, in.k)) return false;
                if (in.b < 0 || (std::size_t)in.b >= m_c.lists.size()) return FailAt(pc, Range("name list", in.b, m_c.lists.size()));
                if (!Effect(pc, s, in.a, 1)) return false;
                break;
            case Op::MakeList:
                if (!Effect(pc, s, in.a, 1)) return false;
                break;
            case Op::MakeMap:
                if (in.k < 0 || (std::size_t)in.k >= m_c.lists.size()) return FailAt(pc, Range("key list", in.k, m_c.lists.size()));
                if (in.a < 0 || m_c.lists[(std::size_t)in.k].size() < (std::size_t)in.a) return FailAt(pc, "the key list is shorter than the value count");
                if (!Effect(pc, s, in.a, 1)) return false;
                break;
            case Op::MakeLambda:
                if (in.k < 0 || (std::size_t)in.k >= m_c.lambdas.size()) return FailAt(pc, Range("lambda", in.k, m_c.lambdas.size()));
                if (!Effect(pc, s, 0, 1)) return false;
                break;
            case Op::New:
                if (!Str(pc, in.k) || !Effect(pc, s, in.a, 1)) return false;
                if (in.c >= 0 && (std::size_t)in.c >= m_c.lists.size()) return FailAt(pc, Range("name list", in.c, m_c.lists.size()));
                break;
            case Op::AppendLit:
                if (!Str(pc, in.k) || !Need(pc, s, 1)) return false;
                if (!IsText(s, s.h - 1)) return FailAt(pc, "appends to a value that is not known to be text");
                break;
            case Op::AppendText:
                if (!Effect(pc, s, 1, 0) || !Need(pc, s, 1)) return false;
                if (!IsText(s, s.h - 1)) return FailAt(pc, "appends to a value that is not known to be text");
                break;
            case Op::EventVar: {
                if (!Str(pc, in.k) || !Str(pc, in.b) || !Flag(pc, in.c, "the remove flag") || !Target(pc, in.a)) return false;
                AbsState j = s;
                if (!Effect(pc, j, 0, 1) || !Reach(pc, (std::size_t)in.a, j)) return false;
                break;
            }
            case Op::Subscribe:
                if (!Str(pc, in.k) || !Flag(pc, in.c, "the remove flag") || !Need(pc, s, 1)) return false;
                break;
            case Op::SwitchCase: {
                if (!Target(pc, in.a) || !Need(pc, s, 2)) return false;
                AbsState j = s;
                if (!Effect(pc, j, 2, 0) || !Reach(pc, (std::size_t)in.a, j)) return false;
                if (!Effect(pc, s, 1, 0)) return false;
                break;
            }
            case Op::Throw:
                if (!Flag(pc, in.b, "the value flag")) return false;
                return Effect(pc, s, in.b, 0);
            case Op::TryBegin: {
                if (!Target(pc, in.a)) return false;
                if (in.b < 0 || in.b > 3) return FailAt(pc, "the catch mode is out of range");
                // An error goes to the handler with the stack cut back to this height (plus what the catch takes) and
                // these handlers open; nothing is known about the values' types there.
                AbsState h;
                h.h = s.h;
                h.tries = s.tries;
                if (!Effect(pc, h, 0, (in.b == 1 || in.b == 2) ? 1 : 0) || !Reach(pc, (std::size_t)in.a, h)) return false;
                if (s.tries >= kMaxLoopCounters) return FailAt(pc, "too many try handlers open");
                ++s.tries;
                break;
            }
            case Op::TryEnd:
                if (s.tries < 1) return FailAt(pc, "no try handler is open");
                --s.tries;
                break;
            case Op::TryPop:
                if (in.a < 0 || in.a > s.tries) return FailAt(pc, "drops more try handlers than are open");
                s.tries -= in.a;
                break;
            case Op::Rethrow: break;
            case Op::Yield: case Op::GenYield:
                if (!Effect(pc, s, 1, 0)) return false;
                break;
            case Op::Unpack:
                if (in.k != -1 && !Str(pc, in.k)) return false;
                if (!Need(pc, s, 1) || !Effect(pc, s, 0, 1)) return false;
                break;
            case Op::Import:
                if (!Str(pc, in.k) || !Effect(pc, s, 0, 1)) return false;
                break;
            case Op::Await:
                if (!Effect(pc, s, 1, 1)) return false;
                break;
            case Op::Emit:
                if (in.a < 0 || !Effect(pc, s, in.a + 1, 1)) return false;
                break;
            case Op::Return:
                return Effect(pc, s, 1, 0);
            case Op::ReturnNone: case Op::End:
                return true;
            case Op::EndFlow:
                if (in.a < 0 || in.a > (int)okayscript::Flow::Continue) return FailAt(pc, "the flow is out of range");
                return true;
            case Op::ForEachStart:
                if (in.a < 0 || in.a >= m_c.iterators) return FailAt(pc, Range("iterator", in.a, (std::size_t)m_c.iterators));
                if (!SlotOrNone(pc, in.c) || !Str(pc, in.k) || !Effect(pc, s, 1, 0)) return false;
                break;
            case Op::ForEachNext:
                if (in.a < 0 || in.a >= m_c.iterators) return FailAt(pc, Range("iterator", in.a, (std::size_t)m_c.iterators));
                if (!SlotOrNone(pc, in.c) || !Str(pc, in.k) || !Flag(pc, in.d, "the pairs flag") || !Target(pc, in.b)) return false;
                if (!Reach(pc, (std::size_t)in.b, s)) return false;
                break;
            case Op::LoopInit:
                if (in.a < 0 || in.a >= m_c.loops) return FailAt(pc, Range("loop counter", in.a, (std::size_t)m_c.loops));
                break;
            case Op::LoopCount:
                if (in.a < 0 || in.a >= m_c.loops) return FailAt(pc, Range("loop counter", in.a, (std::size_t)m_c.loops));
                if (!Str(pc, in.k)) return false;
                break;
            case Op::Count:
                return FailAt(pc, "unknown op");
        }
        return Reach(pc, next, s);
    }
};

} // namespace

std::string VerifyChunk(const Chunk& c, ChunkRole role, const std::vector<std::string>& params) {
    return Verifier(c, role, params).Run();
}

} // namespace okayscript
