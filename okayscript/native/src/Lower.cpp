// Lowering of checked module files to OkayCodegen's IR (Lower.hpp). Written for this project; the IR's meaning is
// OkayCodegen's (ir/ir.hpp, x64/select.cpp): values are 64-bit, Load/Store/Mov carry a byte width and a zero-extend
// flag, Div/Mod/compares an unsigned flag, Shr an arithmetic flag, Local makes stack space, Call puts integer
// arguments in order (the target places them) and `syscall` is the Linux system call. Our own code.
//
// Run-time checks (design note 3.2): each one is a compare and a branch to a block that calls okay.core's PanicSite
// with a pointer to the check's record (message, file, line, column, kind), then ends. The records are read-only data
// the compiler writes (SitePool).
#include "Lower.hpp"

#include "DebugTypes.hpp"

#include "arm64/abi_aapcs64.hpp"

#include "x64/abi_sysv.hpp"
#include "x64/abi_win64.hpp"
#include "WindowsOs.hpp"
#include "ir/build.hpp"
#include "opt/opt.hpp"
#include "x64/windows_pe.hpp"

#include "obj/image.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <map>
#include <set>
#include <utility>

namespace okayscript {
namespace native {
namespace {

using okaycodegen::Block;
using okaycodegen::Function;
using okaycodegen::Global;
using okaycodegen::Inst;
using okaycodegen::Module;
using okaycodegen::Operand;
using okaycodegen::SrcPos;
using Op = Inst::Op;

Operand R(int r) { return Operand::vreg(r); }
Operand I(std::int64_t v) { return Operand::number(v); }

// A constant as the 64-bit register holds it: cut to the type's width, then sign- or zero-extended.
std::int64_t Norm(__int128 v, const Type* t) {
    std::uint64_t u = static_cast<std::uint64_t>(static_cast<unsigned __int128>(v));
    int bits = t->size * 8;
    if ((t->IsInt() || t->IsPlainEnum()) && bits < 64) {
        std::uint64_t mask = (std::uint64_t{1} << bits) - 1;
        u &= mask;
        if (t->isSigned && (u >> (bits - 1)) & 1) u |= ~mask;
    }
    return static_cast<std::int64_t>(u);
}

int Width(const Type* t) {
    return t->kind == Type::Kind::Int || t->kind == Type::Kind::Float || t->kind == Type::Kind::Char || t->IsPlainEnum()
               ? t->size
           : t->kind == Type::Kind::Bool                                                              ? 1
                                                                                                      : 8;
}

// A double's bits, as the immediate of a float operation on 8 bytes.
std::int64_t DoubleBits(double d) {
    std::int64_t b = 0;
    std::memcpy(&b, &d, 8);
    return b;
}
bool Unsigned(const Type* t) { return !((t->kind == Type::Kind::Int || t->IsPlainEnum()) && t->isSigned); }

// A float's bits, as the immediate of a float operation on 4 bytes.
std::int64_t FloatBits(float f) {
    std::uint32_t b = 0;
    std::memcpy(&b, &f, 4);
    return static_cast<std::int64_t>(b);
}

// ---- C interop (section 21): the System V AMD64 calling convention (System V ABI, AMD64 supplement, 3.2.3).
// Each value is cut into eightbytes; an eightbyte holding only floats is class SSE (an xmm register), any other is
// INTEGER (a general register). A struct over 16 bytes is MEMORY (copied into the argument area); so is a struct whose
// eightbytes do not all fit in the registers left (then later arguments may still take registers). Results: INTEGER
// eightbytes in rax then rdx, SSE ones in xmm0 then xmm1; a MEMORY result is written where a hidden first argument
// points, and that address comes back in rax.
struct CPiece {
    enum Kind { IntReg, FpReg, Mem } kind = IntReg;
    int index = 0;   // the register's number in its class (0 = rdi or xmm0), or the byte offset in the argument area
    int width = 8;   // a scalar's bytes; 8 for an eightbyte of a struct
};
struct CValue {
    bool aggregate = false;
    bool memory = false;  // an aggregate copied into the argument area (or a result through the hidden pointer)
    int memOff = 0;
    std::vector<CPiece> pieces;  // scalars: one; aggregates in registers: one per eightbyte
    bool sse[2] = {false, false};  // a result's eightbyte classes
    // AAPCS64 (PlanA64Call): byRef, a composite over 16 bytes passed as the address of a copy (pieces[0] holds the
    // address); hfa, a homogeneous floating-point aggregate whose members (pieces, `width` bytes each, at k * width)
    // travel one per V register.
    bool byRef = false;
    bool hfa = false;
};
struct CPlan {
    std::vector<CValue> params;
    CValue result;
    bool hiddenResult = false;
    int ints = 0, fps = 0, memBytes = 0;
    // AAPCS64: the result needs the edge stub (arm64/c_edge.hpp): through x8 (hiddenResult), or an HFA of 2-4 members.
    bool edge = false;
};
// A C call's argument lists as the Call instruction takes them: integer registers, float registers with their widths,
// and the stack words.
struct CArgs {
    std::vector<Operand> ints, fps, mem;
    std::vector<int> fpW;
};

void ClassifyLeaves(const Program& p, const Type* t, int off, bool hasInt[2], bool hasFloat[2]) {
    if ((t->kind == Type::Kind::Str || t->kind == Type::Kind::Slice) && off == 0) {
        // a string_view or a slice of numbers (wasm32's JavaScript boundary): address, length
        hasInt[0] = hasInt[1] = true;
        return;
    }
    if (t->kind == Type::Kind::Struct) {
        for (const FieldInfo& f : p.structs[static_cast<std::size_t>(t->structId)].fields)
            ClassifyLeaves(p, f.type, off + f.offset, hasInt, hasFloat);
    } else if (t->kind == Type::Kind::Array) {
        for (long long i = 0; i < t->count; ++i)
            ClassifyLeaves(p, t->elem, off + static_cast<int>(i) * t->elem->size, hasInt, hasFloat);
    } else if (off < 16) {
        (t->IsFloat() ? hasFloat : hasInt)[off / 8] = true;
    }
}

// The Microsoft x64 convention (section 33: windows-x64 objects), placed by OkayCodegen's Win64CallConv: every argument
// takes the next position (0-3 a register: rcx, rdx, r8, r9, or xmm0-xmm3 for a float; then an 8-byte stack slot above
// the 32-byte shadow space); a struct of 1, 2, 4 or 8 bytes travels as an integer of its size, any other as a pointer to
// a copy (`memory`, the pointer in the place). A result struct of 1, 2, 4 or 8 bytes comes back in rax; any other is
// written where a hidden first argument (rcx) points, and that address comes back in rax. CPiece index: the position
// for IntReg and FpReg, the offset from the first stack slot (position 4) for Mem.
CPlan PlanMsCall(const std::vector<const Type*>& params, const Type* result) {
    const okaycodegen::x64::Win64CallConv& cc = okaycodegen::x64::win64();
    okaycodegen::CallConv::Count c;
    CPlan plan;
    auto place = [&](okaycodegen::CallConv::Place pl, bool fp, int w) {
        return pl.memory ? CPiece{CPiece::Mem, pl.memOff, w} : CPiece{fp ? CPiece::FpReg : CPiece::IntReg, pl.reg, w};
    };
    if (result->IsAggregate()) {
        plan.result.aggregate = true;
        if (cc.aggregateResultInMemory(result->size)) {
            plan.result.memory = true;
            plan.hiddenResult = true;
            cc.placeInt(c, 1, 8);  // position 0: rcx
        } else {
            plan.result.pieces.push_back(CPiece{CPiece::IntReg, 0, 8});
        }
    }
    for (const Type* t : params) {
        CValue v;
        if (t->IsAggregate()) {
            v.aggregate = true;
            v.memory = cc.aggregateByReference(t->size);
            v.pieces.push_back(place(cc.placeInt(c, 1, 8), false, 8));
        } else {
            const int w = t->kind == Type::Kind::Bool ? 1 : t->size;
            v.pieces.push_back(t->IsFloat() ? place(cc.placeFp(c, w), true, w) : place(cc.placeInt(c, 1, 8), false, w));
        }
        plan.params.push_back(v);
    }
    plan.ints = c.ints;
    plan.fps = c.fps;
    plan.memBytes = c.mem;
    return plan;
}

// The System V register (0 rdi .. 5 rsi... in kSysvIntArgs order) that is Microsoft x64 position `pos` (rcx, rdx, r8,
// r9): a windows-x64 object's code is System V inside (section 33), so a Microsoft x64 call is a System V call whose
// arguments are arranged to land where the Microsoft x64 convention reads them.
int SysvIndexOfMsPosition(int pos) {
    for (int i = 0; i < okaycodegen::x64::kSysvIntArgRegs; ++i)
        if (okaycodegen::x64::kSysvIntArgs[i] == okaycodegen::x64::kWin64IntArgs[pos]) return i;
    return -1;
}

// byAddress (wasm32, whose C boundary is only the JavaScript loader's): every struct parameter travels as the address of
// a copy (byRef, an integer place) and a struct result through a hidden first address, whatever their size, so the
// loader turns a JavaScript object into memory in C's layout and back (docs/design/okayscript_wasm.md section 5).
CPlan PlanCCall(const Program& p, const std::vector<const Type*>& params, const Type* result, bool byAddress = false) {
    const okaycodegen::x64::SysvCallConv& cc = okaycodegen::x64::sysv();
    okaycodegen::CallConv::Count c;
    CPlan plan;
    auto eightbytes = [&](const Type* t, int& n, bool sse[2]) {
        bool hasInt[2] = {false, false}, hasFloat[2] = {false, false};
        ClassifyLeaves(p, t, 0, hasInt, hasFloat);
        n = (t->size + 7) / 8;
        for (int k = 0; k < 2; ++k) sse[k] = hasFloat[k] && !hasInt[k];
    };
    if (result->IsAggregate()) {
        plan.result.aggregate = true;
        if (cc.aggregateInMemory(result->size) || (byAddress && result->kind == Type::Kind::Struct)) {
            plan.result.memory = true;
            plan.hiddenResult = true;
            c.ints = cc.hiddenResultRegs();
        } else {
            int n = 0;
            eightbytes(result, n, plan.result.sse);
            for (int k = 0; k < n; ++k) plan.result.pieces.push_back(CPiece{plan.result.sse[k] ? CPiece::FpReg : CPiece::IntReg, k, 8});
        }
    }
    for (const Type* t : params) {
        CValue v;
        if (byAddress && t->kind == Type::Kind::Struct) {
            v.aggregate = true;
            v.byRef = true;
            okaycodegen::CallConv::Place pl = cc.placeInt(c, 1, 8);
            v.pieces.push_back(pl.memory ? CPiece{CPiece::Mem, pl.memOff, 8} : CPiece{CPiece::IntReg, pl.reg, 8});
        } else if (t->IsAggregate()) {
            v.aggregate = true;
            int n = 0;
            bool sse[2] = {false, false};
            bool fits = !cc.aggregateInMemory(t->size);
            int needInt = 0, needFp = 0;
            if (fits) {
                eightbytes(t, n, sse);
                for (int k = 0; k < n; ++k) (sse[k] ? needFp : needInt) += 1;
                fits = c.ints + needInt <= okaycodegen::x64::kSysvIntArgRegs &&
                       c.fps + needFp <= okaycodegen::x64::kSysvFpArgRegs;
            }
            if (!fits) {
                okaycodegen::CallConv::Place pl = cc.placeMem(c, t->size);
                v.memory = true;
                v.memOff = pl.memOff;
            } else {
                for (int k = 0; k < n; ++k)
                    v.pieces.push_back(sse[k] ? CPiece{CPiece::FpReg, c.fps++, 8} : CPiece{CPiece::IntReg, c.ints++, 8});
            }
        } else {
            const int w = t->kind == Type::Kind::Bool ? 1 : t->size;
            okaycodegen::CallConv::Place pl = t->IsFloat() ? cc.placeFp(c, w) : cc.placeInt(c, 1, 8);
            if (pl.memory) v.pieces.push_back(CPiece{CPiece::Mem, pl.memOff, w});
            else v.pieces.push_back(CPiece{t->IsFloat() ? CPiece::FpReg : CPiece::IntReg, pl.reg, w});
        }
        plan.params.push_back(v);
    }
    plan.ints = c.ints;
    plan.fps = c.fps;
    plan.memBytes = c.mem;
    return plan;
}

// AAPCS64 5.9.5: a homogeneous floating-point aggregate is a struct (arrays inside included) of one to four members
// that are all the same float type, at any depth. n: the members, w: their bytes (4 or 8).
bool Hfa(const Program& p, const Type* t, int& n, int& w) {
    n = 0;
    w = 0;
    bool ok = true;
    auto walk = [&](auto& self, const Type* x) -> void {
        if (!ok) return;
        if (x->kind == Type::Kind::Struct) {
            for (const FieldInfo& f : p.structs[static_cast<std::size_t>(x->structId)].fields) self(self, f.type);
        } else if (x->kind == Type::Kind::Array) {
            for (long long i = 0; i < x->count && ok; ++i) self(self, x->elem);
        } else if (x->IsFloat() && (w == 0 || w == x->size)) {
            w = x->size;
            ++n;
        } else {
            ok = false;
        }
    };
    walk(walk, t);
    return ok && n >= 1 && n <= 4 && n * w == t->size;
}

// The AAPCS64 placement (Procedure Call Standard for the Arm 64-bit Architecture, 6.8.2 stages B and C; 6.9 results) of
// a C function's parameters and result. NGRN, NSRN and NSAA are OkayCodegen's AAPCS64 CallConv count (ints, fps, mem),
// whose placeInt/placeFp/placeMem do the scalars and the stack (reused, not copied).
//  - a float in v[NSRN]; an integer, bool or pointer in x[NGRN]; else an 8-byte stack slot (C.1, C.7, C.15 on Linux);
//  - an HFA: one V register per member if they all fit (C.2), else NSRN = 8 and a copy on the stack (C.3, C.6);
//  - another composite over 16 bytes: copied by the caller, its address placed like an integer (B.4);
//  - another composite: its size rounded to 8 bytes, in consecutive x registers if they all fit (C.10), else NGRN = 8
//    and a copy on the stack (C.11, C.13).
// Results: a scalar in x0 or v0; an HFA in v0..v3; another composite of up to 16 bytes in x0 (and x1); a larger one in
// memory whose address the caller gives in x8. The last two kinds of HFA and x8 need the edge stub (`edge`).
// OkayScript's types need at most 8-byte alignment, so the 16-byte rules (C.8) never apply.
CPlan PlanA64Call(const Program& p, const std::vector<const Type*>& params, const Type* result) {
    const okaycodegen::arm64::Aapcs64CallConv& cc = okaycodegen::arm64::aapcs64();
    okaycodegen::CallConv::Count c;
    CPlan plan;
    auto place = [&](okaycodegen::CallConv::Place pl, bool fp, int w) {
        return pl.memory ? CPiece{CPiece::Mem, pl.memOff, w} : CPiece{fp ? CPiece::FpReg : CPiece::IntReg, pl.reg, w};
    };
    int n = 0, w = 0;
    if (result->IsAggregate()) {
        CValue& r = plan.result;
        r.aggregate = true;
        if (Hfa(p, result, n, w)) {
            r.hfa = true;
            for (int k = 0; k < n; ++k) r.pieces.push_back(CPiece{CPiece::FpReg, k, w});
            plan.edge = n > 1;
        } else if (cc.aggregateInMemory(result->size)) {
            r.memory = true;
            plan.hiddenResult = true;
            plan.edge = true;
        } else {
            for (int k = 0; k < (result->size + 7) / 8; ++k) r.pieces.push_back(CPiece{CPiece::IntReg, k, 8});
        }
    }
    for (const Type* t : params) {
        CValue v;
        if (t->IsAggregate()) {
            v.aggregate = true;
            if (Hfa(p, t, n, w)) {
                if (c.fps + n <= okaycodegen::arm64::kAapcsFpArgRegs) {
                    v.hfa = true;
                    for (int k = 0; k < n; ++k) v.pieces.push_back(CPiece{CPiece::FpReg, c.fps++, w});
                } else {
                    c.fps = okaycodegen::arm64::kAapcsFpArgRegs;
                    v.memory = true;
                    v.memOff = cc.placeMem(c, t->size).memOff;
                }
            } else if (cc.aggregateByReference(t->size)) {
                v.byRef = true;
                v.pieces.push_back(place(cc.placeInt(c, 1, 8), false, 8));
            } else {
                const int words = (t->size + 7) / 8;
                okaycodegen::CallConv::Place pl = cc.placeInt(c, words, t->size);
                if (pl.memory) {
                    v.memory = true;
                    v.memOff = pl.memOff;
                } else {
                    for (int k = 0; k < words; ++k) v.pieces.push_back(CPiece{CPiece::IntReg, pl.reg + k, 8});
                }
            }
        } else {
            const int sz = t->kind == Type::Kind::Bool ? 1 : t->size;
            v.pieces.push_back(t->IsFloat() ? place(cc.placeFp(c, sz), true, sz) : place(cc.placeInt(c, 1, 8), false, sz));
        }
        plan.params.push_back(v);
    }
    plan.ints = c.ints;
    plan.fps = c.fps;
    plan.memBytes = c.mem;
    return plan;
}

// The smallest value of a signed integer type, as its register holds it.
std::int64_t MinOf(const Type* t) { return Norm(-(static_cast<__int128>(1) << (t->size * 8 - 1)), t); }

// The text of str literals, one read-only global per distinct text.
struct StrPool {
    std::map<std::string, std::string> names;
    struct Entry {
        std::string symbol, text, module;  // module: the first that used the text
    };
    std::vector<Entry> order;
    std::string Get(const std::string& text, const std::string& module) {
        auto it = names.find(text);
        if (it != names.end()) return it->second;
        std::string n = ".str." + std::to_string(order.size());
        names[text] = n;
        order.push_back(Entry{n, text, module});
        return n;
    }
};

// The records of run-time check sites (see core.okay, PanicSite): 7 eight-byte words, one read-only global each.
struct SitePool {
    std::map<std::string, std::string> names;
    struct Entry {
        std::string symbol, message, file, module;
        int line = 0, col = 0, kind = 0;
    };
    std::vector<Entry> order;
    std::string Get(int kind, const std::string& message, const std::string& file, int line, int col,
                    const std::string& module) {
        std::string key = std::to_string(kind) + "|" + message + "|" + file + "|" + std::to_string(line) + "|" +
                          std::to_string(col);
        auto it = names.find(key);
        if (it != names.end()) return it->second;
        std::string n = ".site." + std::to_string(order.size());
        names[key] = n;
        Entry e;
        e.symbol = n;
        e.message = message;
        e.file = file;
        e.module = module;
        e.line = line;
        e.col = col;
        e.kind = kind;
        order.push_back(std::move(e));
        return n;
    }
};

// The places that make class objects, in a debug build (design note 38.7): one writable record each, [0] how many of
// its objects are alive, [8] the class name pointer, [16] its length, [24] the file pointer, [32] its length, [40] line,
// [48] column. Each object keeps its record's address in a word after its fields; the leak check at the end of main
// lists the records whose count is not zero (kObjSitesGlobal: their number, then their addresses).
const char* const kObjSitesGlobal = "__okay_obj_sites";
struct ObjSitePool {
    std::map<std::string, std::string> names;
    struct Entry {
        std::string symbol, cls, file, module;
        int line = 0, col = 0;
    };
    std::vector<Entry> order;
    std::string Get(const std::string& cls, const std::string& file, int line, int col, const std::string& module) {
        std::string key = cls + "|" + file + "|" + std::to_string(line) + "|" + std::to_string(col);
        auto it = names.find(key);
        if (it != names.end()) return it->second;
        std::string n = ".objsite." + std::to_string(order.size());
        names[key] = n;
        order.push_back(Entry{n, cls, file, module, line, col});
        return n;
    }
};

void PutWord(std::vector<unsigned char>& bytes, std::size_t at, std::uint64_t v) {
    for (int k = 0; k < 8; ++k) bytes[at + static_cast<std::size_t>(k)] = static_cast<unsigned char>((v >> (8 * k)) & 0xff);
}

struct LoopLabels {
    std::string breakTo;
    std::string continueTo;  // empty for a switch: `continue` goes on to the loop around it
    std::size_t owned = 0;   // the owned values from before the loop: `break` and `continue` clean up the rest
    std::string name;        // the loop's name (`rows: for ..`, design note 116.2), or empty
};

// A value the function owns and must clean up (design note 3.1 rule 1): a variable that needs cleanup, an `own`
// parameter, or a new value that is only lent (cleaned up when its statement ends). `flag` is a stack word that says
// whether the value is still there (a variable whose value can move out, or that starts without one); -1 when it
// always is.
struct Owned {
    Operand addr;
    const Type* type = nullptr;
    int flag = -1;
    // Classes (design note 38): 0 a value to clean up; kBusyRead / kBusyWrite the end of a lend of a place inside the
    // object at `addr` (a register holding its address); kDone an entry already ended. Round E8: kDefer a `defer`'s
    // statement (`stmt`), lowered again at each way out of its block.
    int kind = 0;
    const Stmt* stmt = nullptr;
};
const int kBusyRead = 1, kBusyWrite = 2, kDone = 3, kDefer = 4;
// A class object (design note 38): [0] the strong count (8 bytes), [8] the weak count (4: the weak references, plus one
// while the strong count is not zero), [12] the busy word (4: how many calls read a place inside it that owns heap
// memory, or -1 while one changes such a place), then the fields at the offsets the checker gave them.
const int kStrongAt = 0, kWeakAt = 8, kBusyAt = 12;

// Where main keeps argc and argv for ProcessArgs (design note 27).
const char* const kArgsGlobal = "__okay_args";
// Threads (design note 30). Every thread has a block (okay.thread): a 64-byte header (word 0 its own address, the
// thread pointer), its thread-local area (Program::tlsSize bytes), then for a spawned thread the payload: the
// function's result at offset 0 and its arguments after it. The main thread's block is a data item.
const int kThreadHeader = 64;
const char* const kMainBlock = "__okay_main_block";
const char* const kTlsImageGlobal = "__okay_tls_image";
// In an object for a C or C++ program (design note 96) the C library owns the thread pointer, so OkayScript's thread
// pointer is the address of this thread-local item instead: a 64-byte header per thread (the C library makes the copy,
// zeros, for every thread, also the ones the C or C++ code starts), whose word 2 is the thread's number (okay.thread's
// ThreadEnter writes it for a thread `spawn` started; 0 for the others). Listed under okay.core, so a shared runtime
// (design note 78) has the one copy every system object uses.
const char* const kThreadSelf = "__okay_thread_self";
struct SpawnLayout {
    int payload = 16;       // bytes, a multiple of 16
    std::vector<int> args;  // each argument's offset in the payload
};
SpawnLayout LayoutSpawn(const Program& p, const FuncInfo& g) {
    (void)p;
    SpawnLayout l;
    int off = g.result->kind == Type::Kind::Void ? 16 : ((g.result->size > 0 ? g.result->size : 1) + 15) / 16 * 16;
    for (const Type* t : g.params) {
        int a = t->align > 8 ? t->align : 8;
        off = (off + a - 1) / a * a;
        l.args.push_back(off);
        off += t->size > 0 ? t->size : 1;
    }
    l.payload = (off + 15) / 16 * 16;
    return l;
}
std::string SpawnEntryName(const FuncInfo& g) { return "__okay_spawn." + g.symbol; }
// async functions (design note 73): a task block (okay/async.okay) is a 64-byte header, the result (at 64), the error
// slot, then the task's frame: the arguments first, then what the resume function keeps there (its slots for
// variables and values, and the registers it saves at each `await` that waits).
int Round16(int n) { return (n + 15) / 16 * 16; }
struct AsyncLayout {
    int error = 0;            // the error slot: 64 plus the result's size (at least 16), rounded up to 16
    std::vector<int> params;  // each argument's offset
    int frame = 0;            // where the resume function's own slots start
};
int AsyncErrorAt(const Type* result) {
    const int rs = result->kind == Type::Kind::Void ? 1 : result->size;
    return 64 + Round16(rs < 16 ? 16 : rs);
}
AsyncLayout LayoutAsync(const FuncInfo& g) {
    AsyncLayout l;
    l.error = AsyncErrorAt(g.result);
    int off = l.error + (g.error ? Round16(g.error->size) : 0);
    for (const Type* t : g.params) {
        int a = t->align > 8 ? t->align : 8;
        off = (off + a - 1) / a * a;
        l.params.push_back(off);
        off += t->size > 0 ? t->size : 1;
    }
    l.frame = Round16(off);
    return l;
}
// The function a call of an async function calls first: okay.async.NewTask with the size of its task block (known once
// the resume function is lowered) and the resume function's address.
std::string AsyncNewName(const FuncInfo& g) { return "__okay_async_new." + g.symbol; }
// The vtable of struct `sid` as interface `iid` (section 29): [cleanup, size, sid, methods in the interface's order].
// `owned`: an interface value that owns its block (the cleanup frees it); else one that only looks (no cleanup).
std::string VtableSymbol(const Program& p, int sid, int iid, bool owned) {
    return std::string(owned ? "vtable." : "vtable.lent.") + p.structs[static_cast<std::size_t>(sid)].module + "." +
           p.structs[static_cast<std::size_t>(sid)].name + "." + p.ifaces[static_cast<std::size_t>(iid)].name;
}
// A function only checked, never compiled: a generic body checked against its constraints, with type parameters as
// its type arguments (and what it uses with them).
// A type that names a type parameter somewhere in it (List<Handle<R>> in a generic body checked against its
// constraints): its functions are never compiled.
bool MentionsParam(const Program& p, const Type* t, int depth = 0) {
    if (!t || depth > 16) return false;
    switch (t->kind) {
    case Type::Kind::Param: return true;
    case Type::Kind::Struct:
        for (const Type* a : p.structs[static_cast<std::size_t>(t->structId)].targs)
            if (MentionsParam(p, a, depth + 1)) return true;
        return false;
    case Type::Kind::Enum:
        for (const Type* a : p.enums[static_cast<std::size_t>(t->enumId)].targs)
            if (MentionsParam(p, a, depth + 1)) return true;
        return false;
    case Type::Kind::Func:
        for (const Type* a : t->fparams)
            if (MentionsParam(p, a, depth + 1)) return true;
        return MentionsParam(p, t->fresult, depth + 1);
    default: return t->elem && MentionsParam(p, t->elem, depth + 1);
    }
}
bool CheckOnly(const Program& p, const FuncInfo& f) {
    if (f.templateCheck) return true;
    for (const auto& b : f.tbind)
        if (MentionsParam(p, b.second)) return true;
    return false;
}

class FnLower {
public:
    FnLower(const Program& p, const FuncInfo& fi, StrPool& strs, SitePool& sites, ObjSitePool& objSites,
            const LowerOptions& opt)
        : P(p), F(fi), strs_(strs), sites_(sites), objSites_(objSites), opt_(opt) {}

    Function Run() {
        f_.name = F.symbol;
        // an object exports only its own `export "C"` functions: the standard library's stay local (each object has
        // its own copy, as of every other library function), and so do those of a module it imports (design note 78:
        // that module's own object exports them)
        f_.localSym = opt_.objectFile && (!F.cAbi || IsLibraryModule(F.module) || !OwnModule(P, F));
        // OkayScript has no volatile, and another thread's writes are seen only through okay.sync's calls (design note
        // 32): loads may be merged and moved out of loops.
        f_.plainLoads = true;
        if (MsAbi(F) || (A64Abi(F) && PlanA64Call(P, F.params, F.result).edge)) {
            // windows-x64: the C name is OkayCodegen's Microsoft x64 entry (WindowsCExports); this is its body. linux-arm64:
            // the same for a result through x8 or an HFA of 2-4 members (the AAPCS64 edge stub, Arm64CEdges).
            f_.name = okaycodegen::x64::kExportBodyPrefix + F.symbol;
            f_.localSym = true;
        }
        if (F.closureOf >= 0) return ClosureCleanup();
        if (F.boxDropOf >= 0) return BoxCleanup();
        if (F.classDropOf >= 0) return ClassDrop();
        if (F.decl && F.decl->isAsync) return RunAsync();
        // a `ref` result is an address, in rax; a float result of a function that throws comes back through memory too
        // (design note 35: the error is in the second integer register, which a float result in xmm0 / d0 has no pair for)
        bool hidden = (F.result->IsAggregate() || HiddenFloat(F.result, F.error)) && !F.refResult;
        std::vector<int> preg(F.params.size(), -1);
        const bool keepArgs = KeepsArgs();
        if (F.cAbi) {
            CEntry(preg);
        } else {
        // Integer-class parameters come first (vregs 0, 1, ...). The first 8 floats arrive in xmm registers, each in a
        // vreg of its own after those; floats past the 8th travel as their bits in the integer sequence.
        std::vector<std::size_t> inXmm;
        int ints = hidden ? 1 : 0;
        for (std::size_t i = 0; i < F.params.size(); ++i) {
            if (F.params[i]->IsFloat() && F.modes[i] != ParamMode::Ref && inXmm.size() < 8) inXmm.push_back(i);  // a `ref` one is an address
            else preg[i] = ints++;
        }
        // main of a program that asks for its arguments (ProcessArgs, design note 27): the start code passes argc and
        // argv as main's first two arguments; main keeps them in __okay_args at its entry.
        if (keepArgs && ints < 2) ints = 2;
        // An error over 8 bytes (design note 52): where to write it, after the parameters and before a closure's env
        // (a named function called through a function value gets an env it does not read, after this).
        int errSlotParam = -1;
        if (BigError(F.error) && !MainEntry()) errSlotParam = ints++;
        if (F.isLambda) envReg = ints++;  // the closure's env comes after the other integer arguments
        f_.params = ints;
        next_ = ints;
        for (std::size_t i : inXmm) {
            preg[i] = NewReg();
            f_.fpParams.push_back(preg[i]);
            f_.fpParamWidths.push_back(F.params[i]->size);
        }
        StartBlock("entry");
        pos_ = SrcPos{F.file, F.decl->line, F.decl->col};
        if (hidden) hidden_ = 0;
        if (errSlotParam >= 0) errSlot_ = errSlotParam;
        }
        if (BigError(F.error) && MainEntry()) errSlot_ = Local(F.error->size);  // no caller gives `main` a slot
        if (keepArgs) {
            int args = SymAddr(kArgsGlobal);
            Store(R(args), R(0), 8);
            Store(R(Bin(Op::Add, R(args), I(8))), R(1), 8);
        }
        // A program with threads or threadlocal variables: the main thread's block (a data item, its thread-local
        // area already holding the starting values) becomes the thread pointer before anything else runs.
        if (F.symbol == "main" && P.usesThreads && !opt_.objectFile) SetThreadPointer(R(SymAddr(kMainBlock)));
        // Linux: a stack overflow ends as a panic with a message, not a bare SIGSEGV (okay.core's StackGuardStart sets
        // the handler up; once, here, so no other call pays for it).
        if (MainEntry() && P.preludeFn.count("StackGuardStart"))
            CallNamed(P.funcs[static_cast<std::size_t>(P.preludeFn.at("StackGuardStart"))].symbol, {I(0)}, false);
        // Module variables over 1 MiB (design note 56): zeroed memory from the OS before anything uses them.
        if (MainEntry() && P.usesMappedGlobals)
            for (const GlobalInfo& g : P.globals) {
                if (!g.mapped) continue;
                const std::int64_t bytes = (static_cast<std::int64_t>(g.type->size) + 4095) / 4096 * 4096;
                Operand at = CallNamed(P.funcs[static_cast<std::size_t>(P.preludeFn.at("OsMap"))].symbol, {I(bytes)}, true);
                Store(R(SymAddr(g.symbol)), at, 8);
            }
        varReg_.assign(F.vars.size(), -1);
        varMem_.assign(F.vars.size(), 0);
        byValReg_.assign(F.vars.size(), -1);
        for (std::size_t i = 0; i < F.params.size(); ++i) {
            int r = preg[i];
            const Type* t = F.params[i];
            if (ByValue(t, F.modes[i]) && !F.cAbi) {
                // a class reference lent to read (and a class method's `this`): the reference itself, in a register
                // (design note 38); what needs it in memory gets a word of the frame where it is used (ParamWord), so
                // a function that only reads fields through it has no frame store and stays small enough to inline
                byValReg_[i] = r;
                varMem_[i] = 1;
            } else if (t->IsAggregate() || F.modes[i] == ParamMode::Ref) {
                // the address of the value (a `ref` parameter of any type: the caller's storage)
                varReg_[i] = r;
                varMem_[i] = 1;
            } else if (F.vars[i].addrTaken) {
                int m = Local(8);
                Store(R(m), R(r), Width(t));
                varReg_[i] = m;
                varMem_[i] = 1;
            } else {
                varReg_[i] = r;
            }
        }
        for (std::size_t k = 0; k < F.capVars.size(); ++k) {
            // a captured name: its place in the env (an owning one) or the address the env holds (a borrowing one)
            std::size_t v = static_cast<std::size_t>(F.capVars[k]);
            if (F.envKind == 2) varReg_[v] = Bin(Op::Add, R(envReg), I(F.capOffsets[k]));
            else varReg_[v] = Load(Plus(R(envReg), F.capOffsets[k]), 8, true);
            varMem_[v] = 1;
        }
        flagOf_.assign(F.vars.size(), -1);
        for (std::size_t i = 0; i < F.params.size(); ++i) {
            // an `own` parameter is the function's to clean up (unless it moves on)
            if (F.modes[i] != ParamMode::Own || !TypeNeedsCleanup(P, F.params[i])) continue;
            Own(i, true);
        }
        for (std::size_t v = 0; v < F.vars.size(); ++v) {
            // a constructor's field that cannot start as zeros: false until its first `=` (Stmt::fieldSetVar)
            if (!F.vars[v].ctorField) continue;
            AllocVar(v);
            SetVar(v, I(0));
        }
        Stmts(*F.decl->body);
        if (!Terminated()) CleanTo(0, false);
        if (!Terminated()) LeakCheck();
        if (!Terminated()) {
            if (F.symbol == "main" && F.result->kind == Type::Kind::Void) Ret(I(0), 8, false);
            else if (F.result->IsAggregate() || F.result->kind == Type::Kind::Void || HiddenFloat(F.result, F.error))
                Ret(Operand::none(), 8, false);
            else Ret(I(0), 8, false);  // not reached: the checker refused a function that can end without `return`
        }
        MarkEscapes();
        DebugVariables();
        return std::move(f_);
    }

    // For debuggers (okaycodegen::DebugVar, ir/ir.hpp): the function's source name and place, and each named variable
    // with the value that holds it (or its address); debugVarTypes[i] is debugVars[i]'s type, made into a debug type by
    // LowerProgram (DebugTypes.hpp). Changes no code.
    std::vector<const Type*> debugVarTypes;
    const Type* debugResultType = nullptr;
    void DebugVariables() {
        f_.debugName = F.display.empty() ? F.symbol : F.display;
        if (F.result && F.result->kind != Type::Kind::Void) debugResultType = F.result;
        f_.debugFile = F.file;
        f_.debugLine = F.decl ? F.decl->line : 0;
        for (std::size_t i = 0; i < F.vars.size() && i < varReg_.size(); ++i) {
            const VarInfo& v = F.vars[i];
            if (v.name.empty() || !(std::isalpha(static_cast<unsigned char>(v.name[0])) || v.name[0] == '_')) continue;
            okaycodegen::DebugVar d;
            d.name = v.name;
            d.param = i < F.params.size();
            d.line = v.line;
            if (i < byValReg_.size() && byValReg_[i] >= 0) {
                d.reg = byValReg_[i];  // a class reference lent to read: the reference itself
            } else {
                d.reg = varReg_[i];
                d.indirect = varMem_[i] != 0;
            }
            if (d.reg < 0) continue;
            f_.debugVars.push_back(d);
            debugVarTypes.push_back(v.type);
        }
    }

private:
    int envReg = -1;  // a lambda: the vreg of its env
    // Classes (design note 38): per variable, the register holding a class reference passed by value (-1 for none);
    // the address of the object each Field through a class reference found (for the busy word); the busy entries of
    // `owned_` that each call with a `ref` result started (ended early when the result is only read as a reference).
    std::vector<int> byValReg_;
    // A by-value class parameter in memory (a read parameter cannot be set, so a new word per use holds the same value).
    Operand ParamWord(std::size_t v) {
        int m = Local(8);
        Store(R(m), R(byValReg_[v]), 8);
        return R(m);
    }
    struct Lend {
        Operand obj;
        bool write;
    };
    std::vector<Lend> preLends_;
    std::map<const Expr*, Operand> objOf_;
    std::map<const Expr*, std::vector<std::size_t>> refLends_;
    static bool ByValue(const Type* t, ParamMode m) { return t->isClass && m == ParamMode::Read; }
    // ---- function values and closures (section 29)
    // The cleanup of an owning closure's env (its one argument): the captures that need it, then the block itself.
    Function ClosureCleanup() {
        const FuncInfo& L = P.funcs[static_cast<std::size_t>(F.closureOf)];
        f_.params = 1;
        next_ = 1;
        StartBlock("entry");
        pos_ = SrcPos{F.file, F.decl->line, F.decl->col};
        for (std::size_t k = 0; k < L.capVars.size(); ++k)
            DropAt(Plus(R(0), L.capOffsets[k]), L.vars[static_cast<std::size_t>(L.capVars[k])].type);
        Inst in;
        in.op = Op::Call;
        in.func = P.funcs[static_cast<std::size_t>(P.memFree)].symbol;
        in.args.push_back(R(0));
        in.args.push_back(I(L.envSize));
        Emit(in);
        Ret(Operand::none(), 8, false);
        return std::move(f_);
    }
    // The cleanup of a struct's block owned by an interface value (its one argument): the struct's, then the block.
    Function BoxCleanup() {
        const Type* t = P.structs[static_cast<std::size_t>(F.boxDropOf)].type;
        f_.params = 1;
        next_ = 1;
        StartBlock("entry");
        pos_ = SrcPos{F.file, F.decl ? F.decl->line : 1, F.decl ? F.decl->col : 1};
        if (t->isClass) {  // an interface value that holds a class reference: the object itself, counted (design note 38)
            Release(R(0), t);
            Ret(Operand::none(), 8, false);
            return std::move(f_);
        }
        DropAt(R(0), t);
        Inst in;
        in.op = Op::Call;
        in.func = P.funcs[static_cast<std::size_t>(P.memFree)].symbol;
        in.args.push_back(R(0));
        in.args.push_back(I(t->size > 0 ? t->size : 1));
        Emit(in);
        Ret(Operand::none(), 8, false);
        return std::move(f_);
    }
    // The address of an interface value: a place's, or the new value's (its temporary).
    Operand BoxOf(const Expr& e) { return RefersToStorage(e) ? Address(e) : Value(e); }
    // `x is S`: whether the vtable of the interface value at box is S's.
    Operand HoldsStruct(Operand box, const Type* st) {
        int vt = Load(Plus(box, 8), 8, true);
        int id = Load(Plus(R(vt), 16), 8, true);
        return R(Bin(Op::Ceq, R(id), I(st->structId), true));
    }
    // A struct value v of type st as an interface value: a block of its own that it moves into (owned), or its address
    // (lent: the vtable has no cleanup).
    Operand ToIface(const Expr& e, Operand v) {
        const Type* st = e.ty;
        int box = Local(16);
        if (st->isClass) {  // the data word is the object; an owned one keeps the count the value brought
            Store(R(box), R(Load(v, 8, true)), 8);
        } else if (e.boxOwn) {
            Inst in;
            in.op = Op::Call;
            in.func = P.funcs[static_cast<std::size_t>(P.memAlloc)].symbol;
            in.args.push_back(I(st->size > 0 ? st->size : 1));
            in.dst = NewReg();
            pos_ = SrcPos{F.file, e.line, e.col};
            int p = Emit(in).dst;
            Copy(R(p), v, st);
            Store(R(box), R(p), 8);
        } else {
            Store(R(box), v, 8);
        }
        Store(Plus(R(box), 8), R(SymAddr(VtableSymbol(P, st->structId, e.boxTo->ifaceId, e.boxOwn))), 8);
        return R(box);
    }
    // A lambda's value: {its code, its env}. A borrowing env (in this frame) holds the addresses of what it captures;
    // an owning one (a block from okay.mem) holds its cleanup function, then the values moved or copied in.
    Operand LambdaValue(const Expr& e) {
        const FuncInfo& L = P.funcs[static_cast<std::size_t>(e.callee)];
        int tmp = Local(16);
        Store(R(tmp), R(SymAddr(L.symbol)), 8);
        if (L.envKind == 0) {
            Store(Plus(R(tmp), 8), I(0), 8);
            return R(tmp);
        }
        int env = -1;
        if (L.envKind == 1) {
            env = Local(L.envSize);
            Store(R(env), I(0), 8);
            for (std::size_t k = 0; k < e.kids.size(); ++k) Store(Plus(R(env), L.capOffsets[k]), Address(*e.kids[k]), 8);
        } else {
            Inst in;
            in.op = Op::Call;
            in.func = P.funcs[static_cast<std::size_t>(P.memAlloc)].symbol;
            in.args.push_back(I(L.envSize));
            in.dst = NewReg();
            pos_ = SrcPos{F.file, e.line, e.col};
            env = Emit(in).dst;
            Store(R(env), R(SymAddr(P.funcs[static_cast<std::size_t>(L.dropFn)].symbol)), 8);
            for (std::size_t k = 0; k < e.kids.size(); ++k)
                StoreValue(Plus(R(env), L.capOffsets[k]), Value(*e.kids[k]), e.kids[k]->ty);
        }
        Store(Plus(R(tmp), 8), R(env), 8);
        return R(tmp);
    }
    // ---- C interop (section 21)
    // The entry of an `export "C"` function: its parameters where the System V convention puts them, each into a
    // vreg (`preg`) the way the rest of the lowering expects: a scalar's value (narrow integers extended again: the
    // ABI leaves the upper bits of a register undefined), an aggregate's address.
    // The scalar result of a C call (System V, Microsoft x64 or AAPCS64; sections 33 and 37): a float in xmm0 (v0) with
    // its own width, a whole number in rax (x0), widened from a narrow type because C leaves the bits above it undefined.
    Operand CScalarResult(Inst& in, const Type* rt) {
        in.dst = NewReg();
        if (rt->IsFloat()) {
            in.fp = true;
            in.extra = rt->size;
            return R(Emit(in).dst);
        }
        int got = Emit(in).dst;
        if (Width(rt) < 8) return R(Mov(R(got), Width(rt), Unsigned(rt)));
        return R(got);
    }
    // The start of a C entry (System V, Microsoft x64 or AAPCS64): `count` float parameter registers, each read with its
    // piece's width (movss for a float; 8 for a struct's eightbyte; an HFA member's own width), then the entry block.
    std::vector<int> CEntryStart(int count) {
        std::vector<int> fpRegs(static_cast<std::size_t>(count), -1);
        for (int& r : fpRegs) {
            r = NewReg();
            f_.fpParams.push_back(r);
            f_.fpParamWidths.push_back(8);
        }
        for (const CValue& v : cplan_.params)
            for (const CPiece& pc : v.pieces)
                if (pc.kind == CPiece::FpReg) f_.fpParamWidths[static_cast<std::size_t>(pc.index)] = pc.width;
        StartBlock("entry");
        pos_ = SrcPos{F.file, F.decl->line, F.decl->col};
        return fpRegs;
    }
    // The frame address `off` bytes from the frame base (a C entry's stack arguments, or the edge stub's slots).
    int FrameAddr(int off) {
        Inst in;
        in.op = Op::LeaFrame;
        in.dst = NewReg();
        in.a = I(off);
        return Emit(in).dst;
    }
    // A C entry's aggregate that came in registers: its pieces stored side by side (k * width) into a local of at least
    // 16 bytes (System V eightbytes, AAPCS64 eightbytes or HFA members).
    int CEntryAggregate(const CValue& v, const Type* t, const std::vector<int>& fpRegs) {
        int local = Local(t->size < 16 ? 16 : t->size);
        for (std::size_t k = 0; k < v.pieces.size(); ++k) {
            const CPiece& pc = v.pieces[k];
            int src = pc.kind == CPiece::FpReg ? fpRegs[static_cast<std::size_t>(pc.index)] : pc.index;
            Store(Plus(R(local), static_cast<int>(k) * pc.width), R(src), pc.width);
        }
        return local;
    }
    // A C entry's scalar: loaded from its stack slot (argBase + offset), its float register, or its integer register
    // with a narrow integer extended again (System V and AAPCS64 leave the upper bits undefined).
    int CEntryScalar(const CPiece& pc, const Type* t, const std::vector<int>& fpRegs, int argBase) {
        if (pc.kind == CPiece::Mem) return Load(R(FrameAddr(argBase + pc.index)), Width(t), Unsigned(t));
        if (pc.kind == CPiece::FpReg) return fpRegs[static_cast<std::size_t>(pc.index)];
        if (Width(t) < 8) return Mov(R(pc.index), Width(t), Unsigned(t));
        return pc.index;
    }
    void CEntry(std::vector<int>& preg) {
        if (MsAbi(F)) {
            MsEntry(preg);
            return;
        }
        if (A64Abi(F)) {
            A64Entry(preg);
            return;
        }
        cplan_ = PlanCCall(P, F.params, F.result, opt_.target == Target::Wasm32);
        f_.params = cplan_.ints;
        next_ = cplan_.ints;
        std::vector<int> fpRegs = CEntryStart(cplan_.fps);
        const int argBase = okaycodegen::x64::sysv().memArgBase();
        for (std::size_t i = 0; i < F.params.size(); ++i) {
            const CValue& v = cplan_.params[i];
            const Type* t = F.params[i];
            if (v.byRef)  // wasm32: the address of the caller's copy
                preg[i] = v.pieces[0].kind == CPiece::Mem ? Load(R(FrameAddr(argBase + v.pieces[0].index)), 8, true)
                                                          : v.pieces[0].index;
            else if (v.aggregate && v.memory) preg[i] = FrameAddr(argBase + v.memOff);  // the caller's copy in the argument area
            else if (v.aggregate) preg[i] = CEntryAggregate(v, t, fpRegs);  // at most 16 bytes: a 16-byte local
            else preg[i] = CEntryScalar(v.pieces[0], t, fpRegs, argBase);
        }
        if (cplan_.hiddenResult) hidden_ = 0;            // rdi: where the caller wants the struct
        else if (F.result->IsAggregate()) hidden_ = Local(16);  // built here, returned in registers
    }
    // A cAbi function that follows the Microsoft x64 convention (section 33): every one in a windows-x64 build except
    // the standard library's kernel32 functions, which are called through OkayCodegen's System V adapters.
    bool MsAbi(const FuncInfo& g) const { return g.cAbi && !g.kernel32 && opt_.target == Target::WindowsX64; }
    // The body of a windows-x64 `export "C"` function (section 33): System V code that OkayCodegen's Microsoft x64 entry
    // calls with rcx, rdx, r8, r9 and xmm0-xmm3 as the caller set them and the caller's stack slots copied to the same
    // places above its own return address. So the body takes six integer parameters (rdi, rsi, rdx, rcx, r8, r9; it reads
    // the four that are rcx, rdx, r8 and r9) and four float ones (xmm0-xmm3), and a stack slot at position k >= 4 is at
    // the frame offset memArgBase + 8 (k - 4), as the Microsoft x64 convention's own callee sees it.
    void MsEntry(std::vector<int>& preg) {
        cplan_ = PlanMsCall(F.params, F.result);
        f_.params = okaycodegen::x64::kSysvIntArgRegs;
        next_ = f_.params;
        std::vector<int> fpRegs = CEntryStart(okaycodegen::x64::kWin64FpArgRegs);
        const int argBase = okaycodegen::x64::win64().memArgBase();
        // The 8-byte value of a place: a register's vreg, or a load of the stack slot.
        auto word = [&](const CPiece& pc) {
            if (pc.kind == CPiece::FpReg) return fpRegs[static_cast<std::size_t>(pc.index)];
            if (pc.kind == CPiece::IntReg) return SysvIndexOfMsPosition(pc.index);
            return Load(R(FrameAddr(argBase + pc.index)), 8, true);
        };
        for (std::size_t i = 0; i < F.params.size(); ++i) {
            const CValue& v = cplan_.params[i];
            const Type* t = F.params[i];
            const CPiece& pc = v.pieces[0];
            if (v.aggregate && v.memory) {
                preg[i] = word(pc);  // the address of the caller's copy
            } else if (v.aggregate) {
                int local = Local(16);
                Store(R(local), R(word(pc)), 8);  // 1, 2, 4 or 8 bytes in the low end of an integer
                preg[i] = local;
            } else if (pc.kind == CPiece::FpReg) {
                preg[i] = fpRegs[static_cast<std::size_t>(pc.index)];
            } else if (pc.kind == CPiece::Mem) {
                preg[i] = Load(R(FrameAddr(argBase + pc.index)), Width(t), Unsigned(t));  // only the argument's own bytes
            } else {
                // The convention leaves the bits above a narrow argument undefined: extended again.
                const int r = SysvIndexOfMsPosition(pc.index);
                preg[i] = Width(t) < 8 ? Mov(R(r), Width(t), Unsigned(t)) : r;
            }
        }
        if (cplan_.hiddenResult) hidden_ = SysvIndexOfMsPosition(0);  // rcx: where the caller wants the struct
        else if (F.result->IsAggregate()) hidden_ = Local(16);            // built here, returned in rax
    }
    // linux-arm64 (design note 37): every cAbi function follows AAPCS64 (PlanA64Call).
    bool A64Abi(const FuncInfo& g) const { return g.cAbi && opt_.target == Target::LinuxArm64; }
    // The entry of a linux-arm64 `export "C"` function: x0-x7 and v0-v7 as PlanA64Call placed them (an HFA's members one
    // V register each, stored side by side into a local), stack arguments above the frame record (and above the edge
    // stub's 48 bytes when the result needs it: arm64/c_edge.hpp), narrow integers extended again (AAPCS64 leaves the
    // upper bits unspecified). The result: through x8 (its copy at x29 + 16, written by the stub) or into the stub's
    // result space (x29 + 32) for an HFA of 2-4 members, else built in a local and returned in x0/x1 or v0.
    void A64Entry(std::vector<int>& preg) {
        cplan_ = PlanA64Call(P, F.params, F.result);
        f_.params = cplan_.ints;
        next_ = cplan_.ints;
        std::vector<int> fpRegs = CEntryStart(cplan_.fps);
        const int argBase =
            okaycodegen::arm64::aapcs64().memArgBase() + (cplan_.edge ? okaycodegen::arm64::kExportEdgeFrame : 0);
        for (std::size_t i = 0; i < F.params.size(); ++i) {
            const CValue& v = cplan_.params[i];
            const Type* t = F.params[i];
            if (v.memory) {
                preg[i] = FrameAddr(argBase + v.memOff);  // the caller's copy on the stack
            } else if (v.byRef) {
                const CPiece& pc = v.pieces[0];  // the address of the caller's copy
                preg[i] = pc.kind == CPiece::Mem ? Load(R(FrameAddr(argBase + pc.index)), 8, true) : pc.index;
            } else if (v.aggregate) {
                preg[i] = CEntryAggregate(v, t, fpRegs);
            } else {
                preg[i] = CEntryScalar(v.pieces[0], t, fpRegs, argBase);
            }
        }
        if (cplan_.hiddenResult) hidden_ = Load(R(FrameAddr(16)), 8, true);  // x8, kept by the stub
        else if (cplan_.edge) hidden_ = FrameAddr(32);                       // the stub's result space
        else if (F.result->IsAggregate()) hidden_ = Local(16);
    }
    // Return the aggregate result that is at hidden_ (after a `return` copied it there).
    void RetAggregate() {
        if (!F.cAbi || (A64Abi(F) && cplan_.edge)) {
            Ret(Operand::none(), 8, false);  // linux-arm64: the edge stub gives it to the caller
            return;
        }
        if (A64Abi(F) && cplan_.result.hfa) {
            Inst in;  // an HFA of one member: v0
            in.op = Op::Ret;
            in.fp = true;
            in.extra = cplan_.result.pieces[0].width;
            in.a = R(Load(R(hidden_), in.extra, true));
            Emit(in);
            return;
        }
        if (cplan_.hiddenResult) {
            Ret(R(hidden_), 8, false);  // the ABI returns the address in rax
            return;
        }
        Inst in;
        in.op = Op::Ret;
        in.extra = 8;
        const auto& pcs = cplan_.result.pieces;
        in.a = R(Load(R(hidden_), 8, true));
        in.fp = pcs[0].kind == CPiece::FpReg;
        if (pcs.size() > 1) {
            in.b = R(Load(Plus(R(hidden_), 8), 8, true));
            in.fpB = pcs[1].kind == CPiece::FpReg;
        }
        Emit(in);
    }
    // The start of a C call: the local an aggregate result is built in (at least 16 bytes; -1 for none), and argument
    // lists of `ints` and `fps` registers (unset: 0; floats 8 bytes wide) and `bytes` of stack arguments in whole words,
    // an even count so the stack stays 16-byte aligned at the call (System V 3.2.2, AAPCS64 6.4.5.1), plus `extra` words.
    int CCallStart(const Type* rt, CArgs& a, int ints, int fps, int bytes, int extra = 0) {
        int result = -1;
        if (rt->IsAggregate()) result = Local(rt->size < 16 ? 16 : rt->size);
        a.ints.assign(static_cast<std::size_t>(ints), I(0));
        a.fps.assign(static_cast<std::size_t>(fps), I(0));
        a.fpW.assign(static_cast<std::size_t>(fps), 8);
        int words = (bytes + 7) / 8;
        if (words % 2) ++words;
        a.mem.assign(static_cast<std::size_t>(words + extra), I(0));
        return result;
    }
    // The arguments onto a C call at e's position; a call with no result is emitted here (true).
    bool CCallArgs(Inst& in, CArgs& a, const Expr& e, const Type* rt) {
        in.args = std::move(a.ints);
        in.fpArgs = std::move(a.fps);
        in.fpWidths = std::move(a.fpW);
        if (!a.mem.empty()) in.memArgs = std::move(a.mem);
        pos_ = SrcPos{F.file, e.line, e.col};
        if (rt->kind != Type::Kind::Void) return false;
        Emit(in);
        return true;
    }
    // The types a C call passes: the named parameters, then (a C function with `...`, design note 40) each further
    // argument's type after C's promotions (the checker widened a float to double; a narrower whole number is in its
    // register extended, and the callee reads an int).
    static std::vector<const Type*> CParams(const Expr& e, const FuncInfo& g) {
        std::vector<const Type*> ps = g.params;
        for (std::size_t i = g.params.size() + 1; i < e.kids.size(); ++i) ps.push_back(EffectiveType(*e.kids[i]));
        return ps;
    }
    static bool Variadic(const FuncInfo& g) { return g.decl && g.decl->variadic; }
    // A call of a cAbi function (extern "C", or an `export "C"` one of this program).
    // `through`: a call through a C function pointer (design note 41) instead of to g's symbol.
    Operand CallC(const Expr& e, const FuncInfo& g, const Operand* through = nullptr) {
        if (MsAbi(g)) return CallMs(e, g, through);
        if (A64Abi(g)) return CallA64(e, g, through);
        const std::vector<const Type*> ps = CParams(e, g);
        CPlan plan = PlanCCall(P, ps, g.result, opt_.target == Target::Wasm32);
        Inst in;
        in.op = Op::Call;
        in.func = g.symbol;
        in.variadic = Variadic(g);  // System V: al holds how many vector registers carry arguments
        // windows-x64: an `extern "C"` function is a kernel32.dll function (okay.os.layer, design note 28), reached
        // through OkayCodegen's System V adapter, which takes the arguments where System V puts them.
        if (g.kernel32) in.func = okaycodegen::x64::kWin64AdapterPrefix + g.symbol;
        if (through) {
            in.func.clear();
            in.a = *through;
        }
        CArgs a;
        const int result = CCallStart(g.result, a, plan.ints, plan.fps, plan.memBytes);
        std::vector<Operand>& ints = a.ints;
        std::vector<Operand>& fps = a.fps;
        std::vector<int>& fpW = a.fpW;
        std::vector<Operand>& mem = a.mem;
        if (plan.hiddenResult) ints[0] = R(result);
        for (std::size_t i = 1; i < e.kids.size(); ++i) {
            const CValue& v = plan.params[i - 1];
            const Type* t = ps[i - 1];
            Operand val = Value(*e.kids[i]);
            if (v.byRef) {  // wasm32: the address of a copy of its own (the JavaScript function may change it)
                int copy = Local(t->size);
                Copy(R(copy), val, t->size);
                const CPiece& pc = v.pieces[0];
                if (pc.kind == CPiece::Mem) mem[static_cast<std::size_t>(pc.index / 8)] = R(copy);
                else ints[static_cast<std::size_t>(pc.index)] = R(copy);
                continue;
            }
            if (v.aggregate) {
                // Its eightbytes, read from a copy padded to whole eightbytes.
                int n = (t->size + 7) / 8;
                Operand src = val;
                if (t->size % 8) {
                    int pad = Local(n * 8);
                    Copy(R(pad), val, t);
                    src = R(pad);
                }
                for (int k = 0; k < n; ++k) {
                    Operand word = R(Load(Plus(src, 8 * k), 8, true));
                    if (v.memory) {
                        mem[static_cast<std::size_t>(v.memOff / 8 + k)] = word;
                    } else if (v.pieces[static_cast<std::size_t>(k)].kind == CPiece::FpReg) {
                        fps[static_cast<std::size_t>(v.pieces[static_cast<std::size_t>(k)].index)] = word;
                    } else {
                        ints[static_cast<std::size_t>(v.pieces[static_cast<std::size_t>(k)].index)] = word;
                    }
                }
                continue;
            }
            const CPiece& pc = v.pieces[0];
            if (pc.kind == CPiece::Mem) mem[static_cast<std::size_t>(pc.index / 8)] = val;
            else if (pc.kind == CPiece::FpReg) {
                fps[static_cast<std::size_t>(pc.index)] = val;
                fpW[static_cast<std::size_t>(pc.index)] = t->size;
            } else ints[static_cast<std::size_t>(pc.index)] = val;
        }
        const Type* rt = g.result;
        if (CCallArgs(in, a, e, rt)) return I(0);
        if (rt->IsAggregate()) {
            if (!plan.hiddenResult) {
                const auto& pcs = plan.result.pieces;
                in.dst = NewReg();
                in.fp = pcs[0].kind == CPiece::FpReg;
                in.extra = 8;
                if (pcs.size() > 1) {
                    in.b = R(NewReg());
                    in.fpB = pcs[1].kind == CPiece::FpReg;
                }
                Inst done = Emit(in);
                Store(R(result), R(done.dst), 8);
                if (pcs.size() > 1) Store(Plus(R(result), 8), done.b, 8);
            } else {
                Emit(in);
            }
            return R(result);
        }
        return CScalarResult(in, rt);
    }
    // A call with the AAPCS64 convention (PlanA64Call, design note 37). An HFA argument's members are loaded one per V
    // register with their own width; a composite over 16 bytes is copied and its address passed; the stack words are
    // padded to 16 bytes. A result through x8 or an HFA of 2-4 members goes through the edge stub
    // (`__okay_ccall.<name>`, arm64/c_edge.hpp): two more stack words after the arguments hold the result's address
    // (and room for the stub's x30), and the stub fills the result.
    Operand CallA64(const Expr& e, const FuncInfo& g, const Operand* through = nullptr) {
        const std::vector<const Type*> ps = CParams(e, g);  // Linux AAPCS64 passes further arguments as named ones
        CPlan plan = PlanA64Call(P, ps, g.result);
        Inst in;
        in.op = Op::Call;
        in.func = plan.edge ? okaycodegen::arm64::kExternEdgePrefix + g.symbol : g.symbol;
        if (through) {  // the checker allows no struct through a pointer, so there is no edge stub here
            in.func.clear();
            in.a = *through;
        }
        CArgs a;
        const int result = CCallStart(g.result, a, plan.ints, plan.fps, plan.memBytes, plan.edge ? 2 : 0);
        std::vector<Operand>& ints = a.ints;
        std::vector<Operand>& fps = a.fps;
        std::vector<int>& fpW = a.fpW;
        std::vector<Operand>& mem = a.mem;
        if (plan.edge) mem[mem.size() - 2] = R(result);  // the edge words come after the arguments
        auto put = [&](const CPiece& pc, Operand val) {
            if (pc.kind == CPiece::Mem) mem[static_cast<std::size_t>(pc.index / 8)] = val;
            else if (pc.kind == CPiece::FpReg) {
                fps[static_cast<std::size_t>(pc.index)] = val;
                fpW[static_cast<std::size_t>(pc.index)] = pc.width;
            } else ints[static_cast<std::size_t>(pc.index)] = val;
        };
        for (std::size_t i = 1; i < e.kids.size(); ++i) {
            const CValue& v = plan.params[i - 1];
            const Type* t = ps[i - 1];
            Operand val = Value(*e.kids[i]);
            if (v.byRef) {
                int copy = Local(t->size);  // the callee may change its argument: it gets a copy of its own
                Copy(R(copy), val, t->size);
                put(v.pieces[0], R(copy));
            } else if (v.hfa) {
                for (std::size_t k = 0; k < v.pieces.size(); ++k) {
                    const CPiece& pc = v.pieces[k];
                    put(pc, R(Load(Plus(val, static_cast<int>(k) * pc.width), pc.width, true)));
                }
            } else if (v.aggregate) {
                // Its eightbytes, read from a copy padded to whole eightbytes.
                const int n = (t->size + 7) / 8;
                Operand src = val;
                if (t->size % 8) {
                    int pad = Local(n * 8);
                    Copy(R(pad), val, t->size);
                    src = R(pad);
                }
                for (int k = 0; k < n; ++k) {
                    Operand word = R(Load(Plus(src, 8 * k), 8, true));
                    if (v.memory) mem[static_cast<std::size_t>(v.memOff / 8 + k)] = word;
                    else ints[static_cast<std::size_t>(v.pieces[static_cast<std::size_t>(k)].index)] = word;
                }
            } else {
                put(v.pieces[0], val);
            }
        }
        const Type* rt = g.result;
        if (CCallArgs(in, a, e, rt)) return I(0);
        if (rt->IsAggregate()) {
            const auto& pcs = plan.result.pieces;
            if (plan.edge) {
                Emit(in);  // the stub wrote it
            } else if (plan.result.hfa) {
                in.dst = NewReg();
                in.fp = true;
                in.extra = pcs[0].width;
                Inst done = Emit(in);
                Store(R(result), R(done.dst), pcs[0].width);
            } else {
                in.dst = NewReg();
                in.extra = 8;
                if (pcs.size() > 1) in.b = R(NewReg());
                Inst done = Emit(in);
                Store(R(result), R(done.dst), 8);
                if (pcs.size() > 1) Store(Plus(R(result), 8), done.b, 8);
            }
            return R(result);
        }
        return CScalarResult(in, rt);  // AAPCS64 leaves the upper bits of a narrow integer unspecified
    }
    // A call with the Microsoft x64 convention from System V code (section 33): a System V call (OkayCodegen's selection
    // for SysVOnWindows) whose integer arguments rdx, rcx, r8, r9 (System V positions 2-5) hold Microsoft x64 positions
    // 1, 0, 2, 3, whose xmm0-xmm3 hold the float positions, and whose stack arguments are 32 bytes of shadow space and
    // then positions 4 on, so at the call they sit where the Microsoft x64 callee reads them. System V keeps no register
    // the callee may change, and the callee keeps more (rsi, rdi, xmm6-xmm15) than System V asks, so the call is safe.
    Operand CallMs(const Expr& e, const FuncInfo& g, const Operand* through = nullptr) {
        const std::vector<const Type*> ps = CParams(e, g);
        CPlan plan = PlanMsCall(ps, g.result);
        Inst in;
        in.op = Op::Call;
        in.func = g.symbol;
        if (through) {
            in.func.clear();
            in.a = *through;
        }
        const int fpCount = plan.fps < okaycodegen::x64::kWin64FpArgRegs ? plan.fps : okaycodegen::x64::kWin64FpArgRegs;
        CArgs a;  // the stack words: the shadow space, then positions 4 on
        const int result = CCallStart(g.result, a, okaycodegen::x64::kSysvIntArgRegs, fpCount,
                                      okaycodegen::x64::kWin64ShadowBytes + plan.memBytes);
        std::vector<Operand>& ints = a.ints;
        std::vector<Operand>& fps = a.fps;
        std::vector<int>& fpW = a.fpW;
        std::vector<Operand>& mem = a.mem;
        auto put = [&](const CPiece& pc, Operand val, int width) {
            if (pc.kind == CPiece::Mem) {
                mem[static_cast<std::size_t>(okaycodegen::x64::kWin64ShadowBytes / 8 + pc.index / 8)] = val;
            } else if (pc.kind == CPiece::FpReg) {
                fps[static_cast<std::size_t>(pc.index)] = val;
                fpW[static_cast<std::size_t>(pc.index)] = width;
            } else {
                ints[static_cast<std::size_t>(SysvIndexOfMsPosition(pc.index))] = val;
            }
        };
        if (plan.hiddenResult) put(CPiece{CPiece::IntReg, 0, 8}, R(result), 8);
        for (std::size_t i = 1; i < e.kids.size(); ++i) {
            const CValue& v = plan.params[i - 1];
            const Type* t = ps[i - 1];
            Operand val = Value(*e.kids[i]);
            if (i > g.params.size() && v.pieces[0].kind == CPiece::FpReg) {
                // A further argument of a C function with `...` that is a double in positions 0-3: in its xmm register
                // and its bits in the integer register of the same position (the Microsoft x64 convention for varargs:
                // the callee may read either).
                put(v.pieces[0], val, t->size);
                int bits = Local(8);
                Store(R(bits), val, 8);
                put(CPiece{CPiece::IntReg, v.pieces[0].index, 8}, R(Load(R(bits), 8, true)), 8);
                continue;
            }
            if (v.aggregate && v.memory) {
                // A pointer to a copy the callee may change (the caller's own value stays as it was).
                int copy = Local(t->size < 16 ? 16 : t->size);
                Copy(R(copy), val, t->size);
                put(v.pieces[0], R(copy), 8);
            } else if (v.aggregate) {
                Operand src = val;
                if (t->size % 8) {
                    int pad = Local(8);
                    Store(R(pad), I(0), 8);
                    Copy(R(pad), val, t->size);
                    src = R(pad);
                }
                put(v.pieces[0], R(Load(src, 8, true)), 8);
            } else {
                put(v.pieces[0], val, t->size);
            }
        }
        const Type* rt = g.result;
        if (CCallArgs(in, a, e, rt)) return I(0);
        if (rt->IsAggregate()) {
            if (plan.hiddenResult) {
                Emit(in);
            } else {
                in.dst = NewReg();
                in.extra = 8;
                Store(R(result), R(Emit(in).dst), 8);  // rax: the struct's 1, 2, 4 or 8 bytes
            }
            return R(result);
        }
        return CScalarResult(in, rt);
    }
    // math.Floor: the largest whole number not above v, as IEEE 754's roundToIntegralTowardNegative. A value whose
    // magnitude is 2^23 (float) or 2^52 (double) or more is already whole, and NaN stays NaN: both are returned as they
    // are; so is zero (keeping -0.0). Otherwise truncate toward zero through a 64-bit integer (exact in that range)
    // and step down by one when that went up (a negative value with a fraction).
    Operand Floor(Operand v, int w) {
        int res = NewReg();
        std::string small = NewLabel(), same = NewLabel(), end = NewLabel(), down = NewLabel(), keep = NewLabel(),
                    nonzero = NewLabel();
        Operand mag = R(Bin(Op::And, v, I(w == 4 ? 0x7fffffffLL : INT64_MAX)));
        Operand limit = I(w == 4 ? FloatBits(8388608.0f) : DoubleBits(4503599627370496.0));
        Branch(FCompare(Op::Clt, mag, limit, w), nonzero, same);  // NaN compares false: `same`
        StartBlock(nonzero);
        Branch(FCompare(Op::Ceq, v, I(0), w), same, small);  // +0 and -0 equal 0
        StartBlock(small);
        Operand wide = w == 4 ? FCvt(v, 4, 8) : v;
        Operand whole = FCvt(FCvt(wide, 8, -8), 0, w);
        Branch(FCompare(Op::Cgt, whole, v, w), down, keep);
        StartBlock(down);
        MovTo(res, FBin(Op::Sub, whole, I(w == 4 ? FloatBits(1.0f) : DoubleBits(1.0)), w));
        Jump(end);
        StartBlock(keep);
        MovTo(res, whole);
        Jump(end);
        StartBlock(same);
        MovTo(res, v);
        Jump(end);
        StartBlock(end);
        return R(res);
    }

    const Program& P;
    const FuncInfo& F;
    CPlan cplan_;  // a cAbi function's own parameters and result
    StrPool& strs_;
    SitePool& sites_;
    ObjSitePool& objSites_;
    const LowerOptions& opt_;
    Function f_;
    int next_ = 0;
    int labels_ = 0;
    int hidden_ = -1;
    // Typed errors (design note 35): the `try { } catch` blocks around the code being lowered, innermost last: where
    // their catch starts, the register that carries the error word there, and the cleanups that end on the way.
    struct TryLabels {
        std::string catchTo;
        int errReg = -1;
        std::size_t mark = 0;
        int slot = -1;  // an error over 8 bytes is written here (design note 52)
        // design note 211: the other `catch` clauses of the block, one per error type (the first is the fields above)
        struct Clause {
            const Type* type = nullptr;
            std::string catchTo;
            int errReg = -1;
            int slot = -1;
        };
        const Type* type = nullptr;
        std::vector<Clause> more;
        // The clause that takes an error of type `et` (the first when none names it: the checker allows no other).
        const Clause Pick(const Type* et) const {
            for (const Clause& c : more) if (c.type == et) return c;
            return Clause{type, catchTo, errReg, slot};
        }
    };
    int errSlot_ = -1;  // where this function writes an error over 8 bytes: the caller's slot (or main's own)
    bool MainEntry() const { return F.symbol == "main" && !opt_.objectFile; }
    // The slot an error over 8 bytes that leaves here now is written to: the innermost `try` block's, or the caller's.
    int TargetSlot(const Type* et) const { return tries_.empty() ? errSlot_ : tries_.back().Pick(et).slot; }
    std::vector<TryLabels> tries_;
    // Values that need cleanup and are on their way into something that is not made yet: arguments that move into a
    // call, the fields of a struct, enum or array literal. Nothing owns them while the rest of the expression is worked
    // out, so an error sent from there (a `try` in a later argument) cleans them up (SendError). At base + offset.
    struct Inflight {
        Operand base;
        int offset;
        const Type* type;
    };
    std::vector<Inflight> inflight_;
    void InFlight(Operand base, int offset, const Type* t) {
        if (TypeNeedsCleanup(P, t)) inflight_.push_back(Inflight{base, offset, t});
    }
    SrcPos pos_;
    std::vector<int> varReg_;
    std::vector<char> varMem_;
    std::vector<LoopLabels> loops_;
    std::vector<Owned> owned_;
    std::vector<int> flagOf_;  // per variable: its drop flag (a Local), or -1
    void PushLoop(const std::string& breakTo, const std::string& continueTo, const std::string& name = std::string()) {
        loops_.push_back(LoopLabels{breakTo, continueTo, owned_.size(), name});
    }

    // ---- emitting
    int NewReg() { return next_++; }
    std::string NewLabel() { return "@" + std::to_string(++labels_); }
    void StartBlock(const std::string& name) {
        Block b;
        b.name = name;
        f_.blocks.push_back(std::move(b));
    }
    Inst& Emit(Inst in) {
        in.pos = pos_;
        f_.blocks.back().code.push_back(std::move(in));
        return f_.blocks.back().code.back();
    }
    bool Terminated() const {
        const auto& code = f_.blocks.back().code;
        if (code.empty()) return false;
        return okaycodegen::terminatesBlock(code.back().op);
    }
    void Jump(const std::string& label) {
        if (Terminated()) return;
        Inst in;
        in.op = Op::Jmp;
        in.label = label;
        Emit(in);
    }
    void Branch(Operand c, const std::string& yes, const std::string& no) {
        Inst in;
        in.op = Op::Br;
        in.a = c;
        in.label = yes;
        in.label2 = no;
        Emit(in);
    }
    void Ret(Operand a, int width, bool uns) {
        Inst in;
        in.op = Op::Ret;
        in.a = a;
        in.extra = width;
        in.uns = uns;
        if (F.error) in.b = I(0);  // design note 35: no error (the second result register is 0)
        Emit(in);
    }

    // ---- typed errors (design note 35)
    // A call of a function that throws gives the error word in its second result register (rdx, x1): 0 when it
    // worked, else the error's bytes plus one. The error type is an enum of 1, 2, 4 or 8 bytes (Check.cpp ErrorType).
    static bool HiddenFloat(const Type* result, const Type* error) { return error && result->IsFloat(); }
    // An error over 8 bytes (design note 52) does not fit the register: the caller passes the address of a slot as a
    // hidden last integer argument, the error is written there, and the error word is 1.
    // An error that owns something (design note 54) goes the same way, so it is never copied as plain bytes.
    bool BigError(const Type* et) const { return et && (et->size > 8 || TypeNeedsCleanup(P, et)); }
    Operand ErrorWord(Operand v, const Type* et) {
        if (BigError(et)) {
            Copy(R(TargetSlot(et)), v, et);
            return I(1);
        }
        Operand raw = et->IsAggregate() ? R(Load(v, et->size, true)) : R(Mov(v, Width(et), true));
        return R(Bin(Op::Add, raw, I(1)));
    }
    // The error value of `word` (not 0): a new place for an enum with data, else the number as its type holds it.
    Operand ErrorValue(Operand word, const Type* et) {
        int raw = Bin(Op::Sub, word, I(1));
        if (!et->IsAggregate()) return R(Mov(R(raw), Width(et), Unsigned(et)));
        int m = Local(et->size);
        Store(R(m), R(raw), et->size);
        return R(m);
    }
    // The error `word` leaves here: to the innermost `try` block's catch, or to the caller (after the cleanups that a
    // return runs).
    void SendError(Operand word, const Type* et) {
        for (std::size_t i = inflight_.size(); i-- > 0;) DropAt(Plus(inflight_[i].base, inflight_[i].offset), inflight_[i].type);
        if (!tries_.empty()) {
            const TryLabels::Clause c = tries_.back().Pick(et);
            MovTo(c.errReg, word);
            CleanTo(tries_.back().mark, false);
            Jump(c.catchTo);
            return;
        }
        CleanTo(0, false);
        if (async_) return AsyncFail(word);
        if (F.symbol == "main" && !opt_.objectFile) return MainFailed(word);
        Inst in;
        in.op = Op::Ret;
        in.b = word;
        Emit(in);
    }
    // An error leaves `main` (design note 51): okay.core's MainError says which case, and where, and ends the program
    // with exit code 1. The case is found from the tag (the low bytes of the error); each case has its own record.
    void MainFailed(Operand word) {
        const Type* et = F.error;
        const EnumInfo& en = P.enums[static_cast<std::size_t>(et->enumId)];
        Operand tag = BigError(et) ? R(Load(R(errSlot_), Width(en.tagType), Unsigned(en.tagType)))
                                   : R(Mov(R(Bin(Op::Sub, word, I(1))), Width(en.tagType), Unsigned(en.tagType)));
        const std::string& file = P.files[static_cast<std::size_t>(F.file)]->path;
        auto fail = [&](const std::string& text) {
            Inst in;
            in.op = Op::Call;
            in.func = P.funcs[static_cast<std::size_t>(P.preludeFn.at("MainError"))].symbol;
            in.args.push_back(R(SymAddr(sites_.Get(0, text, file, pos_.line, pos_.col, F.module))));
            in.noReturn = true;
            Emit(in);
            Ret(I(0), 8, false);  // MainError does not return
        };
        for (const VariantInfo& v : en.variants) {
            std::string hit = NewLabel(), next = NewLabel();
            Branch(R(Bin(Op::Ceq, tag, I(static_cast<std::int64_t>(v.value)))), hit, next);
            StartBlock(hit);
            fail(en.name + "." + v.name);
            StartBlock(next);
        }
        fail(en.name);
    }
    void MovTo(int dst, Operand a, int width = 8, bool uns = false) {
        Inst in;
        in.op = Op::Mov;
        in.dst = dst;
        in.a = a;
        in.extra = width;
        in.uns = uns;
        Emit(in);
    }
    int Mov(Operand a, int width, bool uns) {
        int d = NewReg();
        MovTo(d, a, width, uns);
        return d;
    }
    // The binary search of a switch (StmtKind::Switch): cases [lo, hi) sorted by their bits; the current block is the
    // search's entry. A range of up to 3 is tested value by value, then goes to the default.
    void SwitchSearch(int sv, const std::vector<std::pair<std::uint64_t, std::string>>& cases, std::size_t lo,
                      std::size_t hi, const std::string& deflt) {
        if (hi - lo <= 3) {
            for (std::size_t i = lo; i < hi; ++i) {
                std::string next = NewLabel();
                Branch(R(Bin(Op::Ceq, R(sv), I(static_cast<std::int64_t>(cases[i].first)))), cases[i].second, next);
                StartBlock(next);
            }
            Jump(deflt);
            return;
        }
        const std::size_t mid = lo + (hi - lo) / 2;
        std::string left = NewLabel(), right = NewLabel();
        Branch(R(Bin(Op::Clt, R(sv), I(static_cast<std::int64_t>(cases[mid].first)), true)), left, right);
        StartBlock(left);
        SwitchSearch(sv, cases, lo, mid, deflt);
        StartBlock(right);
        SwitchSearch(sv, cases, mid, hi, deflt);
    }

    // A jump table for a switch whose values are close together (StmtKind::Switch): true when it was emitted. The
    // values, taken modulo 2^64, are covered by the shortest run [start, start + n) of the two orders (signed and
    // unsigned bits), and the table is used when it has at most kTableSlotsPerCase entries per case value and at most
    // kTableMax entries. sv - start, read as unsigned, is then below n exactly for the values in the run (the
    // subtraction wraps), so one compare sends every other value to the default.
    static constexpr std::uint64_t kTableSlotsPerCase = 4;
    static constexpr std::uint64_t kTableMax = 4096;
    // Go to the label of the value in register sv (`written`: each value with its label, in the order written; a value
    // given twice goes to its first label, as a chain of tests in order would), else to `deflt`. Up to 4 values are
    // tested one after the other in that order; more that are close together go through a jump table (SwitchTable:
    // one compare and one indexed jump); the rest are found by a binary search on the value's 64 bits taken as
    // unsigned (any total order of the bit patterns works: the values are equal or not by their bits), about log2(n)
    // compares instead of up to n. Used by `switch` and by a `match` of whole numbers used as a value (round E1).
    void Dispatch(int sv, const std::vector<std::pair<std::uint64_t, std::string>>& written, const std::string& deflt) {
        std::vector<std::pair<std::uint64_t, std::string>> cases;
        for (const auto& w : written) {
            bool seen = false;
            for (const auto& c : cases) seen = seen || c.first == w.first;
            if (!seen) cases.push_back(w);
        }
        std::sort(cases.begin(), cases.end(),
                  [](const std::pair<std::uint64_t, std::string>& x, const std::pair<std::uint64_t, std::string>& y) {
                      return x.first < y.first;
                  });
        if (cases.size() <= 4) {
            for (const auto& w : written) {
                std::string next = NewLabel();
                Branch(R(Bin(Op::Ceq, R(sv), I(static_cast<std::int64_t>(w.first)))), w.second, next);
                StartBlock(next);
            }
            Jump(deflt);
        } else if (!SwitchTable(sv, cases, deflt)) {
            SwitchSearch(sv, cases, 0, cases.size(), deflt);
        }
    }
    bool SwitchTable(int sv, const std::vector<std::pair<std::uint64_t, std::string>>& cases, const std::string& deflt) {
        std::uint64_t umin = cases.front().first, umax = cases.back().first;  // sorted by bits
        std::int64_t smin = INT64_MAX, smax = INT64_MIN;
        for (const auto& c : cases) {
            smin = std::min(smin, static_cast<std::int64_t>(c.first));
            smax = std::max(smax, static_cast<std::int64_t>(c.first));
        }
        const std::uint64_t uspan = umax - umin;
        const std::uint64_t sspan = static_cast<std::uint64_t>(smax) - static_cast<std::uint64_t>(smin);
        const std::uint64_t start = sspan < uspan ? static_cast<std::uint64_t>(smin) : umin;
        const std::uint64_t span = std::min(sspan, uspan);
        if (span >= kTableMax || span + 1 > kTableSlotsPerCase * cases.size()) return false;
        std::vector<std::string> table(static_cast<std::size_t>(span + 1), deflt);
        for (const auto& c : cases) table[static_cast<std::size_t>(c.first - start)] = c.second;
        Inst in;
        in.op = Op::Switch;
        in.a = R(Bin(Op::Sub, R(sv), I(static_cast<std::int64_t>(start))));
        in.label = deflt;
        in.labels = std::move(table);
        Emit(in);
        return true;
    }

    int Bin(Op op, Operand a, Operand b, bool uns = false, bool arith = false) {
        Inst in;
        in.op = op;
        in.dst = NewReg();
        in.a = a;
        in.b = b;
        in.uns = uns;
        in.arith = arith;
        return Emit(in).dst;
    }
    int Load(Operand addr, int width, bool uns) {
        Inst in;
        in.op = Op::Load;
        in.dst = NewReg();
        in.a = addr;
        in.extra = width;
        in.uns = uns;
        return Emit(in).dst;
    }
    void Store(Operand addr, Operand value, int width) {
        Inst in;
        in.op = Op::Store;
        in.a = addr;
        in.b = value;
        in.extra = width;
        Emit(in);
    }
    int Local(int size) {
        if (async_) return FrameSlot(size);  // design note 73: a task's slots live in its block, across its steps
        Inst in;
        in.op = Op::Local;
        in.dst = NewReg();
        in.a = I(size < 8 ? 8 : size);
        in.noEscape = true;  // a call only borrows it; `&x` takes that back (MarkEscapes)
        return Emit(in).dst;
    }
    // The slots whose address `&x` took (unsafe code may keep it anywhere): not noEscape.
    std::vector<int> escaped_;
    void MarkEscapes() {
        for (okaycodegen::Block& b : f_.blocks)
            for (Inst& in : b.code)
                if (in.op == Op::Local && std::find(escaped_.begin(), escaped_.end(), in.dst) != escaped_.end())
                    in.noEscape = false;
    }
    // main keeps argc and argv (ProcessArgs): a program that asks for them, built as an executable for Linux.
    bool KeepsArgs() const {
        return F.symbol == "main" && P.usesProcessArgs && !opt_.objectFile && opt_.target != Target::WindowsX64;
    }
    int SymAddr(const std::string& symbol, bool tls = false) {
        Inst in;
        in.op = Op::LeaSym;
        in.dst = NewReg();
        in.func = symbol;
        in.tls = tls;
        return Emit(in).dst;
    }
    // ---- floats: a value is its IEEE 754 bits in a register; operations are the `fp` instructions of the IR
    Operand FBin(Op op, Operand a, Operand b, int w) {
        Inst in;
        in.op = op;
        in.fp = true;
        in.extra = w;
        in.dst = NewReg();
        in.a = a;
        in.b = b;
        return R(Emit(in).dst);
    }
    // src: the width of the float in `a` (4 or 8), or 0 for a 64-bit integer. dst: 4 or 8 for a float of that width, or
    // -8 for a 64-bit integer (truncated toward zero).
    Operand FCvt(Operand a, int src, int dst) {
        Inst in;
        in.op = Op::Cvt;
        in.fp = true;
        in.dst = NewReg();
        in.a = a;
        in.extra = src;
        in.b = I(dst);
        return R(Emit(in).dst);
    }
    Operand FNeg(Operand a, int w) { return FBin(Op::Xor, a, I(w == 4 ? 0x80000000LL : INT64_MIN), w); }
    Operand FCompare(Op op, Operand a, Operand b, int w) { return FBin(op, a, b, w); }
    static const Type* EffectiveType(const Expr& e) { return e.convTo ? e.convTo : e.ty; }

    // An integer (already as a 64-bit register) to a float of type `to`. An unsigned long above 2^63 does not fit the signed
    // instruction: halve it (keeping the lowest bit so the rounding stays right), convert, and double the result.
    Operand IntToFloat(Operand v, const Type* from, const Type* to) {
        int w = to->size;
        if (!(from->IsInt() && !from->isSigned && from->size == 8)) return FCvt(v, 0, w);
        int res = NewReg();
        std::string big = NewLabel(), small = NewLabel(), end = NewLabel();
        Branch(R(Bin(Op::Clt, v, I(0))), big, small);
        StartBlock(small);
        MovTo(res, FCvt(v, 0, w));
        Jump(end);
        StartBlock(big);
        Operand half = R(Bin(Op::Or, R(Bin(Op::Shr, v, I(1))), R(Bin(Op::And, v, I(1)))));
        Operand f = FCvt(half, 0, w);
        MovTo(res, FBin(Op::Add, f, f, w));
        Jump(end);
        StartBlock(end);
        return R(res);
    }

    // A float to an integer type: toward zero, clamped to the type's range, nan gives 0 (design note 17).
    Operand FloatToInt(Operand v, const Type* from, const Type* to) {
        if (from->size == 4) v = FCvt(v, 4, 8);  // exact
        int bits = to->size * 8;
        bool sgn = to->isSigned;
        double lo = sgn ? -std::ldexp(1.0, bits - 1) : 0.0;
        double hi = sgn ? std::ldexp(1.0, bits - 1) - (bits < 64 ? 1.0 : 0.0) : std::ldexp(1.0, bits) - (bits < 64 ? 1.0 : 0.0);
        std::int64_t loValue = sgn ? (bits == 64 ? INT64_MIN : -(std::int64_t{1} << (bits - 1))) : 0;
        std::int64_t hiValue = sgn ? (bits == 64 ? INT64_MAX : (std::int64_t{1} << (bits - 1)) - 1)
                                   : (bits == 64 ? -1 : (std::int64_t{1} << bits) - 1);
        int res = NewReg();
        if (sgn && bits == 64) {
            // long: convert first. The conversion instruction gives the exact answer for every value in range (CVTTSD2SI,
            // Intel SDM vol. 2; FCVTZS, Arm ARM) and the bits of long's lowest value for a NaN or a value out of range
            // on x86-64 ("integer indefinite"); AArch64 saturates and gives 0 for a NaN, the answers wanted. So only
            // that one value needs the tests (a NaN, too high, too low, or exactly -2^63), and the common path is one
            // conversion, a compare and a branch. When the value is known to be a small whole number the optimizer's
            // ranges drop the compare too (opt/cse.cpp).
            std::string fix = NewLabel(), isNan = NewLabel(), notNan = NewLabel(), isHi = NewLabel(), done = NewLabel();
            MovTo(res, FCvt(v, 8, -8));
            Branch(R(Bin(Op::Ceq, R(res), I(INT64_MIN))), fix, done);
            StartBlock(fix);
            Branch(FBin(Op::Cne, v, v, 8), isNan, notNan);
            StartBlock(isNan);
            MovTo(res, I(0));
            Jump(done);
            StartBlock(notNan);
            Branch(FBin(Op::Cgt, v, I(DoubleBits(0.0)), 8), isHi, done);  // below zero: the lowest value, as it is
            StartBlock(isHi);
            MovTo(res, I(INT64_MAX));
            Jump(done);
            StartBlock(done);
            return R(res);
        }
        std::string notNan = NewLabel(), isNan = NewLabel(), end = NewLabel(), aboveLo = NewLabel(), isLo = NewLabel(),
                    belowHi = NewLabel(), isHi = NewLabel();
        Branch(FBin(Op::Cne, v, v, 8), isNan, notNan);
        StartBlock(isNan);
        MovTo(res, I(0));
        Jump(end);
        StartBlock(notNan);
        Branch(FBin(Op::Cle, v, I(DoubleBits(lo)), 8), isLo, aboveLo);
        StartBlock(isLo);
        MovTo(res, I(loValue));
        Jump(end);
        StartBlock(aboveLo);
        Branch(FBin(Op::Cge, v, I(DoubleBits(hi)), 8), isHi, belowHi);
        StartBlock(isHi);
        MovTo(res, I(hiValue));
        Jump(end);
        StartBlock(belowHi);
        if (!sgn && bits == 64) {
            // From 2^63 the signed instruction cannot take it: convert v - 2^63 and set the top bit.
            std::string low = NewLabel(), top = NewLabel();
            Branch(FBin(Op::Cge, v, I(DoubleBits(std::ldexp(1.0, 63))), 8), top, low);
            StartBlock(low);
            MovTo(res, FCvt(v, 8, -8));
            Jump(end);
            StartBlock(top);
            Operand rest = FBin(Op::Sub, v, I(DoubleBits(std::ldexp(1.0, 63))), 8);
            MovTo(res, R(Bin(Op::Xor, FCvt(rest, 8, -8), I(INT64_MIN))));
            Jump(end);
        } else {
            MovTo(res, FCvt(v, 8, -8));
            Jump(end);
        }
        StartBlock(end);
        return R(res);
    }

    Operand Plus(Operand base, int off) { return off == 0 ? base : R(Bin(Op::Add, base, I(off))); }
    // index * size, as an operand
    Operand Scaled(Operand i, int size) {
        if (size == 1) return i;
        if (i.kind == Operand::Kind::Imm) return I(i.imm * size);
        return R(Bin(Op::Mul, i, I(size)));
    }
    // Cut a result back to its type's width (two's complement wrapping).
    Operand Fit(int r, const Type* t) {
        if (t->kind == Type::Kind::Int && t->size < 8) return R(Mov(R(r), t->size, !t->isSigned));
        return R(r);
    }
    Operand LoadOrAddress(Operand addr, const Type* t) {
        if (t->IsAggregate()) return addr;
        return R(Load(addr, Width(t), Unsigned(t)));
    }
    // The body of a loop whose `break` goes to `end` and `continue` to `step`; ends by starting the `step` block.
    void LoopBody(const Stmt& body, const std::string& end, const std::string& step, const std::string& name) {
        PushLoop(end, step, name);
        Statement(body);
        loops_.pop_back();
        Jump(step);
        StartBlock(step);
    }
    // Up to 64 bytes are handled by straight-line code; more by a loop of 8-byte words. Copy and ZeroFill share the
    // walk: `word(offset)` runs once per 8-byte word inside an IR loop (offset is the byte offset as an operand), then
    // `piece(offset, bytes)` once per 8, 4, 2 or 1-byte piece of what is left.
    template <class Word, class Piece> void ByWords(int size, Word word, Piece piece) {
        int done = 0;
        if (size > 64) {
            int words = size / 8;
            int i = NewReg();
            MovTo(i, I(0));
            std::string cond = NewLabel(), body = NewLabel(), end = NewLabel();
            Jump(cond);
            StartBlock(cond);
            Branch(R(Bin(Op::Clt, R(i), I(words), true)), body, end);
            StartBlock(body);
            word(R(Bin(Op::Mul, R(i), I(8))));
            MovTo(i, R(Bin(Op::Add, R(i), I(1))));
            Jump(cond);
            StartBlock(end);
            done = words * 8;
        }
        for (int off = done; off < size;) {
            int chunk = size - off >= 8 ? 8 : size - off >= 4 ? 4 : size - off >= 2 ? 2 : 1;
            piece(off, chunk);
            off += chunk;
        }
    }
    void Copy(Operand dst, Operand src, int size) {
        ByWords(size,
                [&](Operand off) {
                    int v = Load(R(Bin(Op::Add, src, off)), 8, true);
                    Store(R(Bin(Op::Add, dst, off)), R(v), 8);
                },
                [&](int off, int chunk) {
                    int r = Load(Plus(src, off), chunk, true);
                    Store(Plus(dst, off), R(r), chunk);
                });
    }
    void ZeroFill(Operand dst, int size) {
        ByWords(size, [&](Operand off) { Store(R(Bin(Op::Add, dst, off)), I(0), 8); },
                [&](int off, int chunk) { Store(Plus(dst, off), I(0), chunk); });
    }
    // The scalar parts of a small value, (offset, width) each, or false when it has more than 8 or a part whose shape
    // depends on the value (an enum with data). A copy or a zero fill part by part reads and writes each part with its
    // own width, so the optimizer can keep the parts of a stack value in registers (opt/promote.cpp, design note 32).
    bool Leaves(const Type* t, int off, std::vector<std::pair<int, int>>& out) {
        if (out.size() > 8) return false;
        switch (t->kind) {
        case Type::Kind::Struct:
            if (t->isClass) {
                out.push_back({off, 8});  // a class value is one word: the object's address (design note 38)
                return out.size() <= 8;
            }
            for (const FieldInfo& fi : P.structs[static_cast<std::size_t>(t->structId)].fields)
                if (!Leaves(fi.type, off + fi.offset, out)) return false;
            return out.size() <= 8;
        case Type::Kind::Array:
            if (t->simd) {  // a vector: one 16-byte part, copied with one vector load and store (design note 61)
                out.push_back({off, 16});
                return out.size() <= 8;
            }
            if (t->count > 8) return false;
            for (long long i = 0; i < t->count; ++i)
                if (!Leaves(t->elem, off + static_cast<int>(i) * t->elem->size, out)) return false;
            return out.size() <= 8;
        case Type::Kind::Str: case Type::Kind::Slice: case Type::Kind::Func: case Type::Kind::Iface:
            if (t->size != 16) return false;
            out.push_back({off, 8});
            out.push_back({off + 8, 8});
            return out.size() <= 8;
        default:
            if (t->IsAggregate()) return false;
            if (t->size != 1 && t->size != 2 && t->size != 4 && t->size != 8) return false;
            out.push_back({off, t->size});
            return out.size() <= 8;
        }
    }
    void Copy(Operand dst, Operand src, const Type* t) {
        std::vector<std::pair<int, int>> parts;
        if (!Leaves(t, 0, parts)) return Copy(dst, src, t->size);
        for (const auto& pw : parts) {
            if (pw.second == 16) {
                VecStore(Plus(dst, pw.first), VecLoad(Plus(src, pw.first), VecPart()), VecPart());
                continue;
            }
            int r = Load(Plus(src, pw.first), pw.second, true);
            Store(Plus(dst, pw.first), R(r), pw.second);
        }
    }
    void ZeroFill(Operand dst, const Type* t) {
        std::vector<std::pair<int, int>> parts;
        if (!Leaves(t, 0, parts)) return ZeroFill(dst, t->size);
        for (const auto& pw : parts) {
            if (pw.second == 16) VecStore(Plus(dst, pw.first), VecInst(Inst::VecOp::Zero, VecPart(), Operand::none()), VecPart());
            else Store(Plus(dst, pw.first), I(0), pw.second);
        }
    }
    void StoreValue(Operand addr, Operand v, const Type* t) {
        if (t->IsAggregate()) Copy(addr, v, t);
        else Store(addr, v, Width(t));
    }

    // ---- threads (design note 30)
    Operand CallNamed(const std::string& fn, std::vector<Operand> args, bool result = true) {
        Inst in;
        in.op = Op::Call;
        in.func = fn;
        in.args = std::move(args);
        if (result) in.dst = NewReg();
        Emit(in);
        return result ? R(in.dst) : I(0);
    }
    // The thread's block (okay.thread): on Linux x86-64 its first word through fs, on arm64 TPIDR_EL0, on Windows a TLS
    // slot. A program without threads has none, and 0 is the answer (a panic then names no thread).
    Operand ThreadPointer() {
        if (opt_.standIns) return CallNamed("syscall", {I(186)});  // gettid: the stand-ins' threads share fs 0
        if (opt_.objectFile) return R(SymAddr(kThreadSelf, true));  // design note 96: this thread's own header
        if (!P.usesThreads) return I(0);
        if (P.hosted) return CallNamed("__okay_tp_get_gs", {});  // the C library owns FS (Program::hosted)
        return CallNamed(opt_.target == Target::WindowsX64 ? "__okay_os_tp_get" : "__okay_tp_get", {});
    }
    void SetThreadPointer(Operand block) {
        if (opt_.target == Target::WindowsX64) CallNamed("__okay_os_tp_set", {block}, false);
        else if (P.hosted) CallNamed("syscall", {I(158), I(0x1001), block});  // arch_prctl(ARCH_SET_GS, block)
        // linux-arm64 (TPIDR_EL0) and wasm32 (the module's thread pointer global, one per worker) set it themselves
        else if (opt_.target == Target::LinuxArm64 || opt_.target == Target::Wasm32) CallNamed("__okay_tp_set", {block}, false);
        else CallNamed("syscall", {I(158), I(0x1002), block});  // arch_prctl(ARCH_SET_FS, block)
    }
    Operand ThreadBuiltin(const Expr& e) {
        pos_ = SrcPos{F.file, e.line, e.col};
        const int b = e.builtin;
        if (b == kAtomicFence) return CallNamed("__okay_atomic_fence", {}, false);
        if (b == kSpinHint) return CallNamed("__okay_spin_hint", {}, false);
        if (b == kThreadPointer) return ThreadPointer();
        if (b == kTlsSize) return I(P.tlsSize);
        // an object: the C or C++ program may call in from several threads at once, whether or not this code starts any
        if (b == kThreadsUsed) return I(P.usesThreads || opt_.objectFile ? 1 : 0);
        if (b == kTlsImage) return P.tlsSize > 0 ? R(SymAddr(kTlsImageGlobal)) : I(0);
        if (b == kOnWindows) return I(opt_.target == Target::WindowsX64 ? 1 : 0);
        if (b == kSetThreadPointer) {
            SetThreadPointer(Value(*e.kids[1]));
            return I(0);
        }
        if (b == kEndThread) {
            Operand code = Value(*e.kids[1]);
            if (opt_.target == Target::WindowsX64) CallNamed("__okay_os_thread_exit", {code}, false);
            else CallNamed("syscall", {I(opt_.target == Target::LinuxArm64 ? 93 : 60), code});  // exit: this thread only
            return I(0);
        }
        if (b == kStartThread) {
            Operand entry = Value(*e.kids[1]), block = Value(*e.kids[2]), top = Value(*e.kids[3]), tid = Value(*e.kids[4]);
            if (opt_.target == Target::WindowsX64) return CallNamed("__okay_os_thread_start", {entry, block});
            // CLONE_VM | CLONE_FS | CLONE_FILES | CLONE_SIGHAND | CLONE_THREAD | CLONE_SYSVSEM | CLONE_CHILD_CLEARTID
            return CallNamed("__okay_thread_start", {I(0x250F00), top, tid, entry, block});
        }
        // the atomic operations on a value of e.made's width
        const Type* t = e.made;
        const std::string w = std::to_string(t->size);
        Operand p = Value(*e.kids[1]);
        if (b == kAtomicLoad) return Fit(CallNamed("__okay_atomic_load" + w, {p}).reg, t);
        Operand x = Value(*e.kids[2]);
        if (b == kAtomicStore) return CallNamed("__okay_atomic_xchg" + w, {p, x}, false);
        if (b == kAtomicStoreRelease) return CallNamed("__okay_atomic_store" + w, {p, x}, false);
        if (b == kAtomicExchange) return Fit(CallNamed("__okay_atomic_xchg" + w, {p, x}).reg, t);
        if (b == kAtomicAdd) return Fit(CallNamed("__okay_atomic_xadd" + w, {p, x}).reg, t);
        Operand y = Value(*e.kids[3]);  // kAtomicCas
        return Fit(CallNamed("__okay_atomic_cas" + w, {p, x, y}).reg, t);
    }
    // `spawn F(args)`: okay.thread.SpawnBlock makes the thread's block with room for F's result and arguments (its
    // payload), the arguments are moved or copied in, and okay.thread.SpawnStart starts the thread at F's entry function
    // (SpawnEntries, below), which calls F with them. The value is the Handle<R>: one word, the block.
    Operand SpawnCall(const Expr& e) {
        const FuncInfo& g = P.funcs[static_cast<std::size_t>(e.callee)];
        SpawnLayout lay = LayoutSpawn(P, g);
        std::vector<Operand> vals;
        for (std::size_t i = 1; i < e.kids.size(); ++i) vals.push_back(Value(*e.kids[i]));
        pos_ = SrcPos{F.file, e.line, e.col};
        Operand block = CallNamed(P.funcs[static_cast<std::size_t>(P.threadFn.at("SpawnBlock"))].symbol, {I(lay.payload)});
        Operand pay = Plus(block, kThreadHeader + P.tlsSize);
        for (std::size_t i = 0; i < vals.size(); ++i) StoreValue(Plus(pay, lay.args[i]), vals[i], g.params[i]);
        int entry = SymAddr(SpawnEntryName(g));
        CallNamed(P.funcs[static_cast<std::size_t>(P.threadFn.at("SpawnStart"))].symbol, {block, R(entry)}, false);
        int h = Local(8);
        Store(R(h), block, 8);
        return R(h);
    }

    // ---- async functions (design note 73)
    // An `async function F` is lowered as its resume function: one argument, its task block (v0), and a result, true
    // when F has ended (its result or error is in the block) or false when an `await` found its task not done yet.
    // The resume function is a state machine: the block's state word says where it goes on from (0: the start; k: the
    // k-th `await`, where it asks again). Its variables and every slot it uses live in the block (Local becomes
    // FrameSlot), and the registers that are live where it stops are saved into the block before it asks and loaded
    // back when it comes back there (SpillAcrossAwaits, from the liveness of the finished function). The calls of F
    // call __okay_async_new.F (AsyncStarter), put the arguments into the block and give it to okay.async.Start.
public:
    int FrameSize() const { return Round16(frameNext_); }

private:
    bool async_ = false;
    int frameNext_ = 0;  // the next free byte of the task block (the frame's slots come after the arguments)
    int asyncErr_ = -1;  // the register holding the address of the block's error slot
    struct Suspend {
        std::string spill, restore, check;  // the blocks that save, reload and ask (okay.async.AwaitReady)
    };
    std::vector<Suspend> suspends_;
    std::string AsyncSym(const char* name) const {
        return P.funcs[static_cast<std::size_t>(P.asyncFn.at(name))].symbol;
    }
    int FrameSlot(int size) {
        const int a = size >= 16 ? 16 : 8;
        frameNext_ = (frameNext_ + a - 1) / a * a;
        const int off = frameNext_;
        frameNext_ += size < 8 ? 8 : size;
        return Bin(Op::Add, R(0), I(off));
    }
    void AsyncRet(int ended) {
        Inst in;
        in.op = Op::Ret;
        in.a = I(ended);
        in.extra = 8;
        in.uns = true;
        Emit(in);
    }
    Function RunAsync() {
        async_ = true;
        f_.name = F.symbol;
        f_.localSym = opt_.objectFile;
        f_.plainLoads = true;
        f_.params = 1;
        next_ = 1;
        const AsyncLayout lay = LayoutAsync(F);
        frameNext_ = lay.frame;
        StartBlock("entry");
        pos_ = SrcPos{F.file, F.decl->line, F.decl->col};
        // set each time the resume function runs (so never saved): the block's places
        hidden_ = Bin(Op::Add, R(0), I(64));
        asyncErr_ = Bin(Op::Add, R(0), I(lay.error));
        if (BigError(F.error)) errSlot_ = asyncErr_;
        varReg_.assign(F.vars.size(), -1);
        varMem_.assign(F.vars.size(), 0);
        byValReg_.assign(F.vars.size(), -1);
        flagOf_.assign(F.vars.size(), -1);
        for (std::size_t i = 0; i < F.params.size(); ++i) {
            varReg_[i] = Bin(Op::Add, R(0), I(lay.params[i]));  // the argument the call put into the block
            varMem_[i] = 1;
        }
        Jump("@dispatch");
        StartBlock("@start");
        for (std::size_t i = 0; i < F.params.size(); ++i)
            if (F.modes[i] == ParamMode::Own && TypeNeedsCleanup(P, F.params[i])) Own(i, true);
        Stmts(*F.decl->body);
        if (!Terminated()) {
            CleanTo(0, false);
            AsyncRet(1);
        }
        SpillAcrossAwaits();
        StartBlock("@dispatch");
        int st = Load(Plus(R(0), 16), 4, true);
        std::vector<std::pair<std::uint64_t, std::string>> cases;
        for (std::size_t k = 0; k < suspends_.size(); ++k) cases.push_back({k + 1, suspends_[k].restore});
        if (cases.empty()) Jump("@start");
        else Dispatch(st, cases, "@start");
        MarkEscapes();
        return std::move(f_);
    }
    // `return v` in an async function: v goes into the block's result place; F has ended.
    void AsyncReturn(const Stmt& s) {
        if (s.expr) StoreValue(R(hidden_), Value(*s.expr), F.result);
        CleanTo(0, false);
        AsyncRet(1);
        StartBlock(NewLabel());  // anything after the return is never run
    }
    // An error leaves the async function: into the block's error slot (an error over 8 bytes, or one that owns
    // something, was written there already), the failed word set; F has ended.
    void AsyncFail(Operand word) {
        if (!BigError(F.error)) Store(R(asyncErr_), R(Bin(Op::Sub, word, I(1))), F.error->size);
        Store(Plus(R(0), 28), I(1), 4);
        AsyncRet(1);
    }
    // A call of an async function: its task block, the arguments moved (or copied) in, then onto the run queue. The
    // value is the Task: one word, the block.
    Operand AsyncCall(const Expr& e) {
        const FuncInfo& g = P.funcs[static_cast<std::size_t>(e.callee)];
        const AsyncLayout lay = LayoutAsync(g);
        std::vector<Operand> vals;
        for (std::size_t i = 1; i < e.kids.size(); ++i) vals.push_back(Value(*e.kids[i]));
        pos_ = SrcPos{F.file, e.line, e.col};
        Operand block = CallNamed(AsyncNewName(g), {});
        for (std::size_t i = 0; i < vals.size(); ++i) StoreValue(Plus(block, lay.params[i]), vals[i], g.params[i]);
        CallNamed(AsyncSym("Start"), {block}, false);
        int h = Local(8);
        Store(R(h), block, 8);
        return R(h);
    }
    // `await t`: the state word says where to go on from; the registers live there are saved (SpillAcrossAwaits); then
    // okay.async.AwaitReady says whether t's task has ended. When not, this task is its waiter and the resume function
    // returns false; the worker that runs it again comes back to the ask through the dispatch, loading the registers.
    // Once it has ended: its result is moved out of its block (or its error made the error word of a call that failed,
    // so `try`, `catch` and `Case(from E e)` work as for a call), and the block is given back.
    Operand AwaitValue(const Expr& e) {
        const Expr& operand = *e.kids[0];
        Operand tv = Value(operand);
        pos_ = SrcPos{F.file, e.line, e.col};
        const int child = Load(tv, 8, true);
        Suspend sp{NewLabel(), NewLabel(), NewLabel()};
        suspends_.push_back(sp);
        Store(Plus(R(0), 16), I(static_cast<std::int64_t>(suspends_.size())), 4);
        Jump(sp.spill);
        StartBlock(sp.spill);
        Jump(sp.check);
        StartBlock(sp.restore);
        Jump(sp.check);
        StartBlock(sp.check);
        pos_ = SrcPos{F.file, e.line, e.col};
        Operand ready = CallNamed(AsyncSym("AwaitReady"), {R(child), R(0)});
        std::string take = NewLabel(), pend = NewLabel();
        Branch(ready, take, pend);
        StartBlock(pend);
        AsyncRet(0);
        StartBlock(take);
        const Type* t = e.ty;
        const Type* err = e.made;
        Operand result = I(0);
        int res = -1, dst = -1;
        if (t->kind != Type::Kind::Void) {
            if (t->IsAggregate()) {
                res = Local(t->size);
                Copy(R(res), Plus(R(child), 64), t);
                result = R(res);
            } else {
                dst = Load(Plus(R(child), 64), Width(t), Unsigned(t));
                result = R(dst);
            }
        }
        if (!err) {
            CallNamed(AsyncSym("FreeTask"), {R(child)}, false);
            return result;
        }
        const int errAt = AsyncErrorAt(t);
        int failed = Load(Plus(R(child), 28), 4, true);
        int word = NewReg();
        MovTo(word, I(0));
        int scratch = -1;
        int slot = -1;
        if (BigError(err)) slot = e.tryKind == 1 && e.errFrom < 0 ? TargetSlot(err) : (scratch = Local(err->size));
        std::string bad = NewLabel(), join = NewLabel();
        Branch(R(failed), bad, join);
        StartBlock(bad);
        if (slot >= 0) {
            Copy(R(slot), Plus(R(child), errAt), err);
            MovTo(word, I(1));
        } else {
            MovTo(word, R(Bin(Op::Add, R(Load(Plus(R(child), errAt), err->size, true)), I(1))));
        }
        Jump(join);
        StartBlock(join);
        CallNamed(AsyncSym("FreeTask"), {R(child)}, false);
        CallFailed(e, R(word), t, dst, res, scratch, err);
        return result;
    }
    // Save the registers live at each ask of an `await` into the block (on the way there) and load them back (on the
    // way back from the dispatch). Registers set in the entry block are set again each time the function runs, so they
    // are left out. Without the liveness tables (a very large function), every register set outside the entry block is.
    void SpillAcrossAwaits() {
        if (suspends_.empty()) return;
        namespace opt = okaycodegen::opt;
        using namespace okaycodegen::build;
        opt::Cfg g = opt::buildCfg(f_);
        std::vector<char> taken = opt::addressTaken(f_);
        opt::Liveness live;
        const bool known = opt::computeLiveness(f_, g, taken, live);
        const int regs = next_;
        std::vector<char> entryDef(static_cast<std::size_t>(regs), 0), defined(static_cast<std::size_t>(regs), 0);
        entryDef[0] = 1;
        for (std::size_t b = 0; b < f_.blocks.size(); ++b)
            for (const Inst& in : f_.blocks[b].code)
                opt::forDefs(in, [&](int r) {
                    if (r < 0 || r >= regs) return;
                    (b == 0 ? entryDef : defined)[static_cast<std::size_t>(r)] = 1;
                });
        const std::vector<char> vec = okaycodegen::vectorRegs(f_);
        std::map<int, int> slotOf;
        for (const Suspend& s : suspends_) {
            const int ci = g.id.at(s.check);
            std::vector<Inst> saves, loads;
            for (int r = 1; r < regs; ++r) {
                const auto ur = static_cast<std::size_t>(r);
                if (entryDef[ur] || !defined[ur]) continue;
                if (known && (r >= live.regs || !live.in[static_cast<std::size_t>(ci)][ur])) continue;
                const bool wide = ur < vec.size() && vec[ur];
                if (!slotOf.count(r)) {
                    const int a = wide ? 16 : 8;
                    frameNext_ = (frameNext_ + a - 1) / a * a;
                    slotOf[r] = frameNext_;
                    frameNext_ += a;
                }
                const int at = slotOf[r];
                int sa = next_++, la = next_++;
                saves.push_back(op(Op::Add, sa, v(0), n(at)));
                loads.push_back(op(Op::Add, la, v(0), n(at)));
                if (wide) {
                    Inst st = op(Op::Vec, -1, v(sa), v(r));
                    st.vop = Inst::VecOp::Store;
                    saves.push_back(st);
                    Inst ld = op(Op::Vec, r, v(la));
                    ld.vop = Inst::VecOp::Load;
                    loads.push_back(ld);
                } else {
                    saves.push_back(store(v(sa), v(r), 8));
                    Inst ld = op(Op::Load, r, v(la));
                    ld.extra = 8;
                    loads.push_back(ld);
                }
            }
            for (Inst& in : saves) in.pos = pos_;
            for (Inst& in : loads) in.pos = pos_;
            auto& sb = f_.blocks[static_cast<std::size_t>(g.id.at(s.spill))].code;
            sb.insert(sb.begin(), saves.begin(), saves.end());
            auto& rb = f_.blocks[static_cast<std::size_t>(g.id.at(s.restore))].code;
            rb.insert(rb.begin(), loads.begin(), loads.end());
        }
    }

    // ---- run-time checks
    // If `bad` is not zero, end the program through PanicSite. `kind` is core.okay's (what follows the message and
    // which numbers print as unsigned); a, b, c are the numbers it shows. The record points at the current position.
    void PanicIf(Operand bad, int kind, const std::string& message, Operand a = I(0), Operand b = I(0),
                 Operand c = I(0)) {
        std::string failL = NewLabel(), okL = NewLabel();
        Branch(bad, failL, okL);
        StartBlock(failL);
        std::string site = sites_.Get(kind, message, P.files[static_cast<std::size_t>(F.file)]->path, pos_.line, pos_.col,
                                      F.module);
        Inst in;
        in.op = Op::Call;
        in.func = P.funcs[static_cast<std::size_t>(P.panicFn)].symbol;
        in.args.push_back(R(SymAddr(site)));
        in.args.push_back(a);
        in.args.push_back(b);
        in.args.push_back(c);
        in.noReturn = true;
        Emit(in);
        Ret(I(0), 8, false);  // PanicSite does not return
        StartBlock(okL);
    }
    static bool IsImm(Operand o) { return o.kind == Operand::Kind::Imm; }

    // `index` is below `length`, or the program panics. A constant index into a known length was checked by the
    // checker.
    void BoundsCheck(Operand index, Operand length, const Type* indexType) {
        if (IsImm(index) && IsImm(length) && index.imm >= 0 && index.imm < length.imm) return;
        int bad = Bin(Op::Cge, index, length, true);
        PanicIf(R(bad), 1 | (Unsigned(indexType) ? 16 : 0), "index out of bounds", index, length);
    }

    // ---- classes (design note 38)
    // At the end of main in a debug build of a program that makes objects: okay.core reports the objects still alive
    // (each one an unbroken cycle of strong references, or kept by unsafe code), on standard error.
    void LeakCheck() {
        if (F.symbol != "main") return;
        // the module variables that hold a class reference end here, the last declared first (design note 38.7)
        for (auto it = P.cleanupGlobals.rbegin(); it != P.cleanupGlobals.rend(); ++it) {
            const GlobalInfo& g = P.globals[static_cast<std::size_t>(*it)];
            int at = SymAddr(g.symbol);
            Operand tmp = R(Local(g.type->size));  // None goes in first: a Cleanup that reads the variable sees it empty
            Copy(tmp, R(at), g.type->size);
            ZeroFill(R(at), g.type->size);
            DropAt(tmp, g.type);
        }
        if (!P.usesClasses || !CountObjects()) return;
        CallNamed(P.funcs[static_cast<std::size_t>(P.preludeFn.at("ClassLeakCheck"))].symbol,
                  {R(SymAddr(kObjSitesGlobal))}, false);
    }
    const StructInfo& ClassOf(const Type* t) const { return P.structs[static_cast<std::size_t>(t->structId)]; }
    // Add one to the strong count of the object at p (0: nothing). A shareable class counts with an atomic add (the
    // design asks only for a relaxed one; OkayCodegen's add is a full barrier, which is allowed).
    void Retain(Operand p, const Type* cls) {
        std::string has = NewLabel(), done = NewLabel();
        Branch(p, has, done);
        StartBlock(has);
        if (cls->shareable) CallNamed("__okay_atomic_xadd8", {p, I(1)}, false);
        else Store(p, R(Bin(Op::Add, R(Load(p, 8, true)), I(1))), 8);
        Jump(done);
        StartBlock(done);
    }
    // Take one from the strong count of the object at p (0: nothing); at zero, its cleanup function runs. Shareable:
    // an atomic add of -1 (release order at least; the full barrier also gives the acquire the cleanup needs).
    // CleanupAndFree(p, size) (okay.mem's Box): the T at p is cleaned up and its block freed, and so is every block of the
    // same struct met on the way (the Box<T> inside a T), from a work stack, not by nested calls: a list of a million
    // Boxes needs no stack per link (design note 38.7). The stack starts in the frame (16 blocks) and doubles on the
    // heap. Each block's own ones are done right after it, first field first, as nested calls would.
    int deferBox_ = -1, boxField_ = 0;       // the struct whose values are deferred, and the offset of its pointer field
    int boxBuf_ = -1, boxLen_ = -1, boxCap_ = -1, boxLocal_ = -1;
    void CleanupAndFree(Operand p0, Operand size, const Type* t) {
        int sid = -1, field = 0;
        if (F.methodOf >= 0) {  // the struct whose Cleanup this is: one pointer field to the T
            const StructInfo& si = P.structs[static_cast<std::size_t>(F.methodOf)];
            for (const FieldInfo& f : si.fields)
                if (f.type->kind == Type::Kind::Ptr && f.type->elem == t) { sid = F.methodOf; field = f.offset; break; }
        }
        const std::string freeFn = P.funcs[static_cast<std::size_t>(P.memFree)].symbol;
        const std::string allocFn = P.funcs[static_cast<std::size_t>(P.memAlloc)].symbol;
        if (sid < 0 || deferBox_ >= 0) {  // nothing to defer (or already inside one): as CleanupAt, then Free
            DropAt(p0, t);
            CallNamed(freeFn, {p0, size}, false);
            return;
        }
        const int kStart = 16;
        int saveBuf = boxBuf_, saveLen = boxLen_, saveCap = boxCap_, saveLocal = boxLocal_;
        boxLocal_ = Local(kStart * 8);
        boxBuf_ = NewReg();
        boxLen_ = NewReg();
        boxCap_ = NewReg();
        MovTo(boxBuf_, R(boxLocal_));
        MovTo(boxLen_, I(0));
        MovTo(boxCap_, I(kStart));
        std::string push0 = NewLabel(), top = NewLabel(), body = NewLabel(), out = NewLabel();
        Branch(p0, push0, out);
        StartBlock(push0);
        Store(R(boxBuf_), p0, 8);
        MovTo(boxLen_, I(1));
        Jump(top);
        StartBlock(top);
        Branch(R(boxLen_), body, out);
        StartBlock(body);
        MovTo(boxLen_, R(Bin(Op::Sub, R(boxLen_), I(1))));
        int p = Load(R(Bin(Op::Add, R(boxBuf_), Scaled(R(boxLen_), 8))), 8, true);
        int mark = Mov(R(boxLen_), 8, true);
        deferBox_ = sid;
        boxField_ = field;
        DropAt(R(p), t);
        deferBox_ = -1;
        // the blocks p let go were pushed first field first; turn that run round so the first one is done first
        int lo = Mov(R(mark), 8, true), hi = NewReg();
        MovTo(hi, R(Bin(Op::Sub, R(boxLen_), I(1))));
        std::string rcond = NewLabel(), rbody = NewLabel(), rend = NewLabel();
        Jump(rcond);
        StartBlock(rcond);
        Branch(R(Bin(Op::Clt, R(lo), R(hi))), rbody, rend);
        StartBlock(rbody);
        Operand a = R(Bin(Op::Add, R(boxBuf_), Scaled(R(lo), 8))), b = R(Bin(Op::Add, R(boxBuf_), Scaled(R(hi), 8)));
        int va = Load(a, 8, true), vb = Load(b, 8, true);
        Store(a, R(vb), 8);
        Store(b, R(va), 8);
        MovTo(lo, R(Bin(Op::Add, R(lo), I(1))));
        MovTo(hi, R(Bin(Op::Sub, R(hi), I(1))));
        Jump(rcond);
        StartBlock(rend);
        CallNamed(freeFn, {R(p), size}, false);
        Jump(top);
        StartBlock(out);
        std::string heap = NewLabel(), done = NewLabel();
        Branch(R(Bin(Op::Ceq, R(boxBuf_), R(boxLocal_))), done, heap);
        StartBlock(heap);
        CallNamed(freeFn, {R(boxBuf_), R(Bin(Op::Mul, R(boxCap_), I(8)))}, false);
        Jump(done);
        StartBlock(done);
        (void)allocFn;
        boxBuf_ = saveBuf; boxLen_ = saveLen; boxCap_ = saveCap; boxLocal_ = saveLocal;
    }
    // In CleanupAndFree: a value of the deferred struct at addr gives its block to the work stack (grown when full)
    // and its pointer is cleared, so its own Cleanup has nothing left to do.
    void DeferBox(Operand addr) {
        int q = Load(Plus(addr, boxField_), 8, true);
        std::string has = NewLabel(), grow = NewLabel(), put = NewLabel(), done = NewLabel();
        Branch(R(q), has, done);
        StartBlock(has);
        Store(Plus(addr, boxField_), I(0), 8);
        Branch(R(Bin(Op::Ceq, R(boxLen_), R(boxCap_))), grow, put);
        StartBlock(grow);
        {
            const std::string freeFn = P.funcs[static_cast<std::size_t>(P.memFree)].symbol;
            const std::string allocFn = P.funcs[static_cast<std::size_t>(P.memAlloc)].symbol;
            Operand nb = CallNamed(allocFn, {R(Bin(Op::Mul, R(boxCap_), I(16)))});
            int i = NewReg();
            MovTo(i, I(0));
            std::string cc = NewLabel(), cb = NewLabel(), ce = NewLabel(), fh = NewLabel(), fd = NewLabel();
            Jump(cc);
            StartBlock(cc);
            Branch(R(Bin(Op::Clt, R(i), R(boxLen_))), cb, ce);
            StartBlock(cb);
            Store(R(Bin(Op::Add, nb, Scaled(R(i), 8))), R(Load(R(Bin(Op::Add, R(boxBuf_), Scaled(R(i), 8))), 8, true)), 8);
            MovTo(i, R(Bin(Op::Add, R(i), I(1))));
            Jump(cc);
            StartBlock(ce);
            Branch(R(Bin(Op::Ceq, R(boxBuf_), R(boxLocal_))), fd, fh);
            StartBlock(fh);
            CallNamed(freeFn, {R(boxBuf_), R(Bin(Op::Mul, R(boxCap_), I(8)))}, false);
            Jump(fd);
            StartBlock(fd);
            MovTo(boxBuf_, nb);
            MovTo(boxCap_, R(Bin(Op::Mul, R(boxCap_), I(2))));
        }
        Jump(put);
        StartBlock(put);
        Store(R(Bin(Op::Add, R(boxBuf_), Scaled(R(boxLen_), 8))), R(q), 8);
        MovTo(boxLen_, R(Bin(Op::Add, R(boxLen_), I(1))));
        Jump(done);
        StartBlock(done);
    }
    // Whether the cleanup of a class can meet an object of that same class directly in its fields (a class field, a `T?`,
    // an enum case, a struct or array held inline; not through a pointer or a function such as a collection's Cleanup):
    // only those classes get the list of DeferDrop, and only their weak reads look for a count below zero, so every
    // other class keeps the code it had.
    std::map<int, bool> defers_;
    bool HoldsInline(const Type* t, int sid, std::set<const Type*>& seen) const {
        if (!t || !seen.insert(t).second) return false;
        if (t->isClass) return t->structId == sid;
        if (t->kind == Type::Kind::Struct) {
            for (const FieldInfo& f : P.structs[static_cast<std::size_t>(t->structId)].fields)
                if (HoldsInline(f.type, sid, seen)) return true;
        } else if (t->kind == Type::Kind::Array) {
            return HoldsInline(t->elem, sid, seen);
        } else if (t->kind == Type::Kind::Enum) {
            for (const VariantInfo& v : P.enums[static_cast<std::size_t>(t->enumId)].variants)
                for (const FieldInfo& f : v.fields)
                    if (HoldsInline(f.type, sid, seen)) return true;
        }
        return false;
    }
    bool ClassDefers(int sid) {
        auto it = defers_.find(sid);
        if (it != defers_.end()) return it->second;
        std::set<const Type*> seen;
        bool d = false;
        for (const FieldInfo& f : P.structs[static_cast<std::size_t>(sid)].fields) d = d || HoldsInline(f.type, sid, seen);
        return defers_[sid] = d;
    }
    int deferClass_ = -1;            // lowering this class's cleanup function (ClassDrop): its own objects are deferred
    int segHead_ = -1, segTail_ = -1;  // there: the objects of that class the current one let go, in order
    void Release(Operand p, const Type* cls) {
        std::string has = NewLabel(), drop = NewLabel(), done = NewLabel();
        Branch(p, has, done);
        StartBlock(has);
        if (cls->shareable) {
            Operand old = CallNamed("__okay_atomic_xadd8", {p, I(-1)});
            Branch(R(Bin(Op::Ceq, old, I(1))), drop, done);
        } else {
            int c = Bin(Op::Sub, R(Load(p, 8, true)), I(1));
            Store(p, R(c), 8);
            Branch(R(Bin(Op::Ceq, R(c), I(0))), drop, done);
        }
        StartBlock(drop);
        if (cls->structId == deferClass_) DeferDrop(p);  // inside this class's own cleanup: on its list, not deeper
        else CallNamed(P.funcs[static_cast<std::size_t>(P.classDrop.at(cls->structId))].symbol, {p}, false);
        Jump(done);
        StartBlock(done);
    }
    // In a class's cleanup function, an object of the same class whose count reached zero is put at the end of this
    // object's list (segHead_/segTail_), not cleaned up by a nested call, so a long chain needs no stack per link
    // (design note 38.7). Its count word, zero now, holds the link as ~next (always below zero): a weak read sees an
    // object that is not alive.
    void DeferDrop(Operand p) {
        Store(p, I(-1), 8);  // ~0: the end of the list
        std::string first = NewLabel(), more = NewLabel(), done = NewLabel();
        Branch(R(segTail_), more, first);
        StartBlock(first);
        MovTo(segHead_, p);
        Jump(done);
        StartBlock(more);
        Store(R(segTail_), R(Bin(Op::Xor, p, I(-1))), 8);
        Jump(done);
        StartBlock(done);
        MovTo(segTail_, p);
    }
    // Take one from the weak count of the object at p (0: nothing); at zero its memory goes back to the heap.
    void WeakRelease(Operand p, const Type* cls) {
        std::string has = NewLabel(), done = NewLabel();
        Branch(p, has, done);
        StartBlock(has);
        Operand left;
        if (cls->shareable) left = R(Bin(Op::Sub, CallNamed("__okay_atomic_xadd4", {Plus(p, kWeakAt), I(-1)}), I(1)));
        else {
            left = R(Bin(Op::Sub, R(Load(Plus(p, kWeakAt), 4, true)), I(1)));
            Store(Plus(p, kWeakAt), left, 4);
        }
        std::string fr = NewLabel();
        Branch(R(Bin(Op::Ceq, R(Mov(left, 4, true)), I(0))), fr, done);
        StartBlock(fr);
        FreeObject(p, cls);
        Jump(done);
        StartBlock(done);
    }
    void WeakRetain(Operand p, const Type* cls) {
        std::string has = NewLabel(), done = NewLabel();
        Branch(p, has, done);
        StartBlock(has);
        if (cls->shareable) CallNamed("__okay_atomic_xadd4", {Plus(p, kWeakAt), I(1)}, false);
        else Store(Plus(p, kWeakAt), R(Bin(Op::Add, R(Load(Plus(p, kWeakAt), 4, true)), I(1))), 4);
        Jump(done);
        StartBlock(done);
    }
    void FreeObject(Operand p, const Type* cls) {
        CallNamed(P.funcs[static_cast<std::size_t>(P.memFree)].symbol, {p, I(ObjBytes(cls))}, false);
    }
    // Debug builds count the objects alive (okay.mem's liveObjects), for the leak check at the end of main.
    bool CountObjects() const { return opt_.overflowChecks && !opt_.objectFile && P.preludeFn.count("ClassLeakCheck"); }
    // The bytes of an object's memory: its fields, and in a debug build the address of the record of the place that
    // made it (ObjSitePool) after them.
    int ObjBytes(const Type* cls) const { return ClassOf(cls).objSize + (CountObjects() ? 8 : 0); }
    void AddTo(Operand at, int by, bool atomic) {
        if (atomic) CallNamed("__okay_atomic_xadd8", {at, I(by)}, false);
        else Store(at, R(Bin(Op::Add, R(Load(at, 8, true)), I(by))), 8);
    }
    // Debug builds: count the object at obj (made, by = 1; ended, by = -1) in okay.mem's total and in the record of the
    // place that made it.
    void CountObject(Operand obj, const Type* cls, int by) {
        if (!CountObjects()) return;
        AddTo(R(SymAddr("okay.mem.liveObjects")), by, cls->shareable);
        Operand site = Plus(obj, ClassOf(cls).objSize);
        if (by > 0) {
            std::string rec = objSites_.Get(cls->name, P.files[static_cast<std::size_t>(F.file)]->path, pos_.line,
                                            pos_.col, F.module);
            Store(site, R(SymAddr(rec)), 8);
        }
        AddTo(R(Load(site, 8, true)), by, cls->shareable);
    }
    // One object of class cls whose count reached zero: its Cleanup method, its fields (the objects of class `defer` they
    // let go wait on the list, DeferDrop; -1: none), then its memory, now or when the last weak reference ends.
    void DropObject(Operand obj, const Type* cls, int defer) {
        const StructInfo& si = ClassOf(cls);
        CountObject(obj, cls, -1);
        auto m = si.methods.find("Cleanup");
        if (m != si.methods.end()) CallNamed(P.funcs[static_cast<std::size_t>(m->second)].symbol, {obj}, false);
        deferClass_ = defer;
        for (const FieldInfo& f : si.fields) DropAt(Plus(obj, f.offset), f.type);
        deferClass_ = -1;
        if (si.weakUsed) WeakRelease(obj, cls);
        else FreeObject(obj, cls);
    }
    // The cleanup function of a class's objects (its one argument, an object whose strong count reached zero): its
    // Cleanup method, its fields, then its memory (now, or when the last weak reference ends).
    Function ClassDrop() {
        const Type* cls = P.structs[static_cast<std::size_t>(F.classDropOf)].type;
        const StructInfo& si = ClassOf(cls);
        f_.params = 1;
        next_ = 1;
        StartBlock("entry");
        pos_ = SrcPos{F.file, si.decl->line, si.decl->col};
        if (!ClassDefers(F.classDropOf)) {  // no object of this class directly inside: the plain cleanup
            DropObject(R(0), cls, -1);
            Ret(Operand::none(), 8, false);
            return std::move(f_);
        }
        // The objects of this class that end while this one is cleaned up wait on a list and are cleaned up here, one
        // after another, in the order a nested call would have used (each object's own ones come right after it):
        // `cur` is the object being cleaned up, `pend` the list still to do, segHead_/segTail_ the ones `cur` let go.
        int cur = NewReg(), pend = NewReg();
        segHead_ = NewReg();
        segTail_ = NewReg();
        MovTo(cur, R(0));
        MovTo(pend, I(0));
        std::string top = NewLabel(), splice = NewLabel(), next = NewLabel(), more = NewLabel(), out = NewLabel();
        Jump(top);
        StartBlock(top);
        MovTo(segHead_, I(0));
        MovTo(segTail_, I(0));
        DropObject(R(cur), cls, F.classDropOf);
        Branch(R(segHead_), splice, next);
        StartBlock(splice);  // cur's own ones go before the rest of the list
        Store(R(segTail_), R(Bin(Op::Xor, R(pend), I(-1))), 8);
        MovTo(pend, R(segHead_));
        Jump(next);
        StartBlock(next);
        Branch(R(pend), more, out);
        StartBlock(more);
        MovTo(cur, R(pend));
        MovTo(pend, R(Bin(Op::Xor, R(Load(R(cur), 8, true)), I(-1))));
        Store(R(cur), I(0), 8);  // the count of an object being cleaned up is zero again
        Jump(top);
        StartBlock(out);
        Ret(Operand::none(), 8, false);
        return std::move(f_);
    }
    // `T?` (okay.core's Optional<T>): its None and Has cases.
    struct OptLayout {
        const EnumInfo* en;
        const VariantInfo* none;
        const VariantInfo* has;
    };
    OptLayout OptionalLayout(const Type* opt) const {
        const EnumInfo& en = P.enums[static_cast<std::size_t>(opt->enumId)];
        OptLayout l{&en, nullptr, nullptr};
        for (const VariantInfo& v : en.variants) (v.fields.empty() ? l.none : l.has) = &v;
        return l;
    }
    // Make the `T?` at tmp: Has(p) when p is not 0, else None (p already counted).
    void StoreOptional(Operand tmp, Operand p, const Type* opt) {
        OptLayout l = OptionalLayout(opt);
        std::string has = NewLabel(), none = NewLabel(), done = NewLabel();
        Branch(p, has, none);
        StartBlock(has);
        Store(tmp, I(Norm(l.has->value, l.en->tagType)), l.en->tagType->size);
        Store(Plus(tmp, l.has->fields[0].offset), p, 8);
        Jump(done);
        StartBlock(none);
        Store(tmp, I(Norm(l.none->value, l.en->tagType)), l.en->tagType->size);
        Jump(done);
        StartBlock(done);
    }
    // The object a `T?` or `T` value refers to (0 for None), not counted.
    Operand ObjectOfValue(Operand v, const Type* t) {
        if (t->isClass) return R(Load(v, 8, true));
        OptLayout l = OptionalLayout(t);
        int r = NewReg();
        MovTo(r, I(0));
        std::string has = NewLabel(), done = NewLabel();
        Branch(R(Bin(Op::Ceq, R(Load(v, l.en->tagType->size, Unsigned(l.en->tagType))), I(Norm(l.has->value, l.en->tagType)))),
               has, done);
        StartBlock(has);
        MovTo(r, R(Load(Plus(v, l.has->fields[0].offset), 8, true)));
        Jump(done);
        StartBlock(done);
        return R(r);
    }
    // Reading a `weak` field (design note 38): Has(the object, counted once more) while its strong count is not zero,
    // else None. Shareable: the count goes up only from a number that is not zero, with a compare-exchange loop.
    Operand WeakRead(const Expr& e) {
        const Type* cls = P.enums[static_cast<std::size_t>(e.ty->enumId)].targs[0];
        Operand slot = Address(e);
        int w = Load(slot, 8, true);
        int got = NewReg();
        MovTo(got, I(0));
        std::string has = NewLabel(), done = NewLabel();
        Branch(R(w), has, done);
        StartBlock(has);
        if (cls->shareable) {
            std::string loop = NewLabel(), tryUp = NewLabel();
            Jump(loop);
            StartBlock(loop);
            Operand n = CallNamed("__okay_atomic_load8", {R(w)});
            int seen = Mov(n, 8, true);
            if (ClassDefers(cls->structId)) Branch(R(Bin(Op::Clt, I(0), R(seen))), tryUp, done);  // below zero: waiting
            else Branch(R(seen), tryUp, done);
            StartBlock(tryUp);
            Operand old = CallNamed("__okay_atomic_cas8", {R(w), R(seen), R(Bin(Op::Add, R(seen), I(1)))});
            std::string won = NewLabel();
            Branch(R(Bin(Op::Ceq, old, R(seen))), won, loop);
            StartBlock(won);
            MovTo(got, R(w));
            Jump(done);
        } else {
            int n = Load(R(w), 8, true);
            std::string alive = NewLabel();
            if (ClassDefers(cls->structId)) Branch(R(Bin(Op::Clt, I(0), R(n))), alive, done);  // below zero: a list link
            else Branch(R(n), alive, done);
            StartBlock(alive);
            Store(R(w), R(Bin(Op::Add, R(n), I(1))), 8);
            MovTo(got, R(w));
            Jump(done);
        }
        StartBlock(done);
        int tmp = Local(e.ty->size);
        ZeroFill(R(tmp), e.ty->size);
        StoreOptional(R(tmp), R(got), e.ty);
        return R(tmp);
    }
    // Set the weak reference at slot to the object of v (a T, or a T?); the old one is let go.
    void WeakStore(Operand slot, Operand v, const Type* vt, const Type* cls) {
        Operand np = ObjectOfValue(v, vt);
        WeakRetain(np, cls);
        int old = Load(slot, 8, true);
        Store(slot, np, 8);
        WeakRelease(R(old), cls);
    }
    // The memory of a new object of class t: zeros and the counts at one, no field set yet. Its address.
    Operand AllocObject(const Type* t) {
        const StructInfo& si = ClassOf(t);
        Operand p = CallNamed(P.funcs[static_cast<std::size_t>(P.memAlloc)].symbol, {I(ObjBytes(t))});
        ZeroFill(p, si.objSize);
        Store(p, I(1), 8);
        Store(Plus(p, kWeakAt), I(1), 4);
        CountObject(p, t, 1);
        return p;
    }
    // A new object of class t: zeros, the counts at one, the field starting values. Its address.
    Operand MakeObject(const Type* t) {
        const StructInfo& si = ClassOf(t);
        Operand p = AllocObject(t);
        auto m = si.methods.find("$init");
        if (m != si.methods.end()) CallNamed(P.funcs[static_cast<std::size_t>(m->second)].symbol, {p}, false);
        for (std::size_t k = 0; k < si.fields.size(); ++k)
            if (!si.decl->fields[k].init) InitDefaults(Plus(p, si.fields[k].offset), si.fields[k].type);
        return p;
    }
    // After a constructor: every class reference field it had to set (no starting value) holds an object, else a panic (a
    // reference is never empty; design note 38). `base` is the object (a class) or the struct's address.
    void CheckFieldsSet(Operand base, const StructInfo& si) {
        for (std::size_t k = 0; k < si.fields.size(); ++k) {
            const FieldInfo& f = si.fields[k];
            if (!f.type->isClass || si.decl->fields[k].init) continue;
            PanicIf(R(Bin(Op::Ceq, R(Load(Plus(base, f.offset), 8, true)), I(0))), 0,
                    "the constructor of " + si.name + " did not set `" + f.name + "` (a reference to a class object is never empty)");
        }
    }
    // The class reference `b` names a variable that keeps its object alive while the statement runs: a local, an
    // `own` parameter or a parameter that was given the reference itself (its caller keeps the object). Not a `ref`
    // parameter, a `match` or `is` name (they point at a place that may change), a `foreach` item, or a name a lambda
    // borrows.
    bool SafeRoot(const Expr& b) const {
        if (b.kind != ExprKind::Name || b.var < 0 || b.global >= 0 || b.builtin == kFuncName) return false;
        const VarInfo& vi = F.vars[static_cast<std::size_t>(b.var)];
        if (vi.isRef || (vi.readOnly && !vi.isParam && !vi.ownCopy)) return false;
        if (F.isLambda && F.envKind == 1)
            for (int c : F.capVars)
                if (c == b.var) return false;
        return true;
    }
    static bool Fresh(const Expr& b) {
        return (b.kind == ExprKind::Call && !b.refPlace) || b.weakField || b.retain;
    }
    // The address of the object the class reference `b` refers to. Unless b is a safe variable or a new value (which
    // the statement keeps), the object gets one more count until the statement ends (`pin`), so code the statement
    // runs cannot end it while it is used.
    Operand ObjectOf(const Expr& b, bool pin) {
        if (b.kind == ExprKind::Name && b.var >= 0 && b.global < 0 && byValReg_[static_cast<std::size_t>(b.var)] >= 0)
            return R(byValReg_[static_cast<std::size_t>(b.var)]);
        Operand slot = RefersToStorage(b) || (b.kind == ExprKind::Call && b.refPlace) ? Address(b) : Value(b);
        int p = Load(slot, 8, true);
        EndRefLend(b);
        if (pin && !SafeRoot(b) && !Fresh(b)) {
            Retain(R(p), b.ty);
            int keep = Local(8);
            Store(R(keep), R(p), 8);
            owned_.push_back(Owned{R(keep), b.ty, -1});
        }
        return R(p);
    }
    // A `ref` result read as a class reference (`list.Get(i).Walk()`): once the reference is taken (and counted), the
    // lend of the list it came from can end, so the call that follows may change that list.
    void EndRefLend(const Expr& b) {
        if (b.kind != ExprKind::Call || !b.refPlace) return;
        auto it = refLends_.find(&b);
        if (it == refLends_.end()) return;
        for (std::size_t i : it->second) {
            if (i >= owned_.size() || owned_[i].kind == kDone) continue;
            BusyEnd(owned_[i].addr, owned_[i].kind == kBusyWrite);
            owned_[i].kind = kDone;
        }
        refLends_.erase(it);
    }
    // The innermost class object a place is inside (`a.b.list` is inside the object b refers to), or null, with its
    // address as the place's computation found it.
    const Expr* ObjectField(const Expr& place) const {
        const Expr* e = &place;
        for (;;) {
            if (e->kind == ExprKind::Field && !e->isLength && e->variant < 0 && !e->kids.empty()) {
                if (e->kids[0]->ty && e->kids[0]->ty->isClass) return e;
                e = e->kids[0].get();
            } else if (e->kind == ExprKind::Index && e->kids[0]->ty && e->kids[0]->ty->kind == Type::Kind::Array) {
                e = e->kids[0].get();
            } else {
                return nullptr;
            }
        }
    }
    // Lends of places inside objects (design note 38): a place that owns heap memory, lent to a call, marks its object
    // busy (to read: the busy word counts up; to change: -1) and a conflicting lend, or an assignment that would replace
    // such a place, panics instead of freeing memory the call uses. Shareable classes have no busy word: their fields
    // are fixed after Init.
    bool LendOf(const Expr& place, bool write, std::vector<Lend>& out) {
        if (!place.ty || !TypeNeedsCleanup(P, place.ty) || place.ty->isClass) return false;
        const Expr* f = ObjectField(place);
        if (!f || f->kids[0]->ty->shareable) return false;
        auto it = objOf_.find(f);
        if (it == objOf_.end()) return false;
        out.push_back(Lend{it->second, write});
        return true;
    }
    // A view or slice argument (UH-1, design note 30.6): the places inside class objects it may look into, so the call
    // marks those objects busy (to read) as it does for a place lent to read; otherwise the callee could replace the
    // place through another reference to the object and free the bytes the view still shows. Mirrors the checker's
    // ViewRoots/CallArgRoots for places: a string or List read as a view, a slice of one, a call's view result made
    // from what the call was lent.
    static bool IsViewType(const Type* t) { return t && (t->kind == Type::Kind::Str || t->kind == Type::Kind::Slice); }
    static bool IsPlaceExpr(const Expr& e) {
        return e.kind == ExprKind::Name || e.kind == ExprKind::Field || e.kind == ExprKind::Index;
    }
    void ViewPlaces(const Expr& e, std::vector<const Expr*>& out, int depth = 0) {
        if (!e.ty || depth > 16) return;
        if (e.toSlice) {  // a List or array used as a slice
            if (IsPlaceExpr(e)) out.push_back(&e);
            return;
        }
        switch (e.kind) {
        case ExprKind::Slice:
            if (!e.kids.empty() && e.kids[0]) {
                if (IsPlaceExpr(*e.kids[0]) && !IsViewType(e.kids[0]->ty)) out.push_back(e.kids[0].get());
                else ViewPlaces(*e.kids[0], out, depth + 1);
            }
            return;
        case ExprKind::Cast:
        case ExprKind::IfExpr:
        case ExprKind::MatchExpr:
        case ExprKind::Coalesce:
            for (const auto& k : e.kids)
                if (k) ViewPlaces(*k, out, depth + 1);
            if (e.orElse) ViewPlaces(*e.orElse, out, depth + 1);
            return;
        case ExprKind::Call: {
            if (!IsViewType(e.ty)) return;
            for (const Expr* a : CallArgsWithReceiver(e)) {
                if (!a || !a->ty || a->ownArg) continue;
                if (IsViewType(a->ty)) ViewPlaces(*a, out, depth + 1);
                else if (IsPlaceExpr(*a)) out.push_back(a);
            }
            if (e.orElse) ViewPlaces(*e.orElse, out, depth + 1);
            return;
        }
        default: return;
        }
    }
    void LendViews(const Expr& arg, std::vector<Lend>& out) {
        std::vector<const Expr*> places;
        ViewPlaces(arg, places);
        for (const Expr* p : places) LendOf(*p, false, out);
    }
    void BusyBegin(Operand obj, bool write) {
        int b = Load(Plus(obj, kBusyAt), 4, false);  // sign-extended: -1 while a call changes a place inside
        if (write) {
            PanicIf(R(b), 0, "a place inside this object is changed while a call uses the object's memory (the same object "
                             "reached twice in one call)");
            Store(Plus(obj, kBusyAt), I(-1), 4);
        } else {
            PanicIf(R(Bin(Op::Clt, R(b), I(0))), 0, "a place inside this object is read while a call changes it (the same "
                                                    "object reached twice in one call)");
            Store(Plus(obj, kBusyAt), R(Bin(Op::Add, R(b), I(1))), 4);
        }
    }
    void BusyEnd(Operand obj, bool write) {
        if (write) Store(Plus(obj, kBusyAt), I(0), 4);
        else Store(Plus(obj, kBusyAt), R(Bin(Op::Sub, R(Load(Plus(obj, kBusyAt), 4, false)), I(1))), 4);
    }
    // An assignment replaces a value that owns heap memory inside an object: no call may be using it.
    void BusyCheck(const Expr& target) {
        if (!TypeNeedsCleanup(P, target.ty)) return;
        const Expr* f = ObjectField(target);
        if (!f || f->kids[0]->ty->shareable) return;
        auto it = objOf_.find(f);
        if (it == objOf_.end()) return;
        PanicIf(R(Load(Plus(it->second, kBusyAt), 4, true)), 0,
                "a place inside this object is replaced while a call, match or foreach uses it (the object is reached twice)");
    }
    // A statement-long lend (`match` on such a place, `foreach` over one): busy until the statement ends.
    void LendForStatement(const Expr& place) {
        std::vector<Lend> ls;
        if (!LendOf(place, false, ls)) return;
        BusyBegin(ls[0].obj, false);
        owned_.push_back(Owned{ls[0].obj, nullptr, -1, kBusyRead});
    }

    // ---- statements
    void Stmts(const Stmt& block) {
        std::size_t mark = owned_.size();
        for (const auto& s : block.body) Statement(*s);
        CleanTo(mark, true);
    }

    // ---- cleanup (design note 3.1 rule 1; section 22)
    // Variable v (which needs cleanup) now holds a value (`set`) or not yet; it is cleaned up when its scope ends.
    void Own(std::size_t v, bool set) {
        int flag = -1;
        if (F.vars[v].everMoved || !set) {
            flag = Local(8);
            Store(R(flag), I(set ? 1 : 0), 8);
        }
        flagOf_[v] = flag;
        owned_.push_back(Owned{R(varReg_[v]), F.vars[v].type, flag});
    }
    // Clean up the owned values above `mark`, newest first; `pop` when their scope ends here (else the code goes on
    // elsewhere: `return`, `break`, `continue`, and they stay for the other paths).
    void CleanTo(std::size_t mark, bool pop) {
        for (std::size_t i = owned_.size(); i-- > mark;) {
            if (owned_[i].kind == kDefer) {  // round E8: the deferred statement, here (it may own values of its own)
                const Stmt* st = owned_[i].stmt;
                const SrcPos at = pos_;
                Statement(*st);
                pos_ = at;
                continue;
            }
            const Owned& o = owned_[i];
            if (o.kind == kDone) continue;
            if (o.kind == kBusyRead || o.kind == kBusyWrite) {
                BusyEnd(o.addr, o.kind == kBusyWrite);
                continue;
            }
            if (o.flag < 0) {
                DropAt(o.addr, o.type);
                continue;
            }
            std::string yes = NewLabel(), done = NewLabel();
            Branch(R(Load(R(o.flag), 8, true)), yes, done);
            StartBlock(yes);
            DropAt(o.addr, o.type);
            Store(R(o.flag), I(0), 8);
            Jump(done);
            StartBlock(done);
        }
        if (pop) owned_.resize(mark);
    }
    // Run the cleanup of the value of type t at addr: its Cleanup method, then its fields (an enum: the fields of the
    // case it holds; an array: each element).
    void DropAt(Operand addr, const Type* t) {
        if (!TypeNeedsCleanup(P, t)) return;
        if (t->isClass) {  // one reference less (design note 38)
            Release(R(Load(addr, 8, true)), t);
            return;
        }
        if (t->kind == Type::Kind::Weak) {
            WeakRelease(R(Load(addr, 8, true)), t->elem);
            return;
        }
        if (t->kind == Type::Kind::Iface) {  // the vtable's cleanup (0 for one that only looks) with the data
            int vt = Load(Plus(addr, 8), 8, true);
            std::string has = NewLabel(), call = NewLabel(), end = NewLabel();
            Branch(R(vt), has, end);
            StartBlock(has);
            int drop = Load(R(vt), 8, true);
            Branch(R(drop), call, end);
            StartBlock(call);
            Inst in;
            in.op = Op::Call;
            in.a = R(drop);
            in.args.push_back(R(Load(addr, 8, true)));
            Emit(in);
            Jump(end);
            StartBlock(end);
            return;
        }
        if (t->kind == Type::Kind::Func) {  // a closure whose env has a cleanup function: call it with the env
            int env = Load(Plus(addr, 8), 8, true);
            std::string has = NewLabel(), call = NewLabel(), end = NewLabel();
            Branch(R(env), has, end);
            StartBlock(has);
            int drop = Load(R(env), 8, true);
            Branch(R(drop), call, end);
            StartBlock(call);
            Inst in;
            in.op = Op::Call;
            in.a = R(drop);
            in.args.push_back(R(env));
            Emit(in);
            Jump(end);
            StartBlock(end);
            return;
        }
        if (t->kind == Type::Kind::Struct) {
            if (t->structId == deferBox_) {  // a Box<T> inside the T being cleaned up: on the work stack
                DeferBox(addr);
                return;
            }
            const StructInfo& si = P.structs[static_cast<std::size_t>(t->structId)];
            auto m = si.methods.find("Cleanup");
            if (m != si.methods.end()) {
                Inst in;
                in.op = Op::Call;
                in.func = P.funcs[static_cast<std::size_t>(m->second)].symbol;
                in.args.push_back(addr);
                Emit(in);
            }
            for (const FieldInfo& f : si.fields) DropAt(Plus(addr, f.offset), f.type);
        } else if (t->kind == Type::Kind::Array) {
            int size = t->elem->size;
            if (t->count <= 4) {
                for (long long k = 0; k < t->count; ++k) DropAt(Plus(addr, static_cast<int>(k) * size), t->elem);
                return;
            }
            int i = NewReg();
            MovTo(i, I(0));
            std::string cond = NewLabel(), body = NewLabel(), end = NewLabel();
            Jump(cond);
            StartBlock(cond);
            Branch(R(Bin(Op::Clt, R(i), I(t->count), true)), body, end);
            StartBlock(body);
            DropAt(R(Bin(Op::Add, addr, Scaled(R(i), size))), t->elem);
            MovTo(i, R(Bin(Op::Add, R(i), I(1))));
            Jump(cond);
            StartBlock(end);
        } else if (t->kind == Type::Kind::Enum) {
            const EnumInfo& en = P.enums[static_cast<std::size_t>(t->enumId)];
            int tag = Load(addr, en.tagType->size, Unsigned(en.tagType));
            std::string end = NewLabel();
            for (const VariantInfo& v : en.variants) {
                bool need = false;
                for (const FieldInfo& f : v.fields) need = need || TypeNeedsCleanup(P, f.type);
                if (!need) continue;
                std::string yes = NewLabel(), next = NewLabel();
                Branch(R(Bin(Op::Ceq, R(tag), I(Norm(v.value, en.tagType)))), yes, next);
                StartBlock(yes);
                for (const FieldInfo& f : v.fields) DropAt(Plus(addr, f.offset), f.type);
                Jump(end);
                StartBlock(next);
            }
            Jump(end);
            StartBlock(end);
        }
    }
    // Set the field starting values of the zero-filled value of type t at addr (section 29): the struct's `$init`
    // method, then the fields that hold such values themselves (an array: each element).
    void InitDefaults(Operand addr, const Type* t) {
        if (!TypeHasInits(P, t)) return;
        if (t->kind == Type::Kind::Struct) {
            const StructInfo& si = P.structs[static_cast<std::size_t>(t->structId)];
            auto m = si.methods.find("$init");
            if (m != si.methods.end()) {
                Inst in;
                in.op = Op::Call;
                in.func = P.funcs[static_cast<std::size_t>(m->second)].symbol;
                in.args.push_back(addr);
                Emit(in);
            }
            for (std::size_t k = 0; k < si.fields.size(); ++k)
                if (!si.decl->fields[k].init) InitDefaults(Plus(addr, si.fields[k].offset), si.fields[k].type);
        } else if (t->kind == Type::Kind::Array) {
            int size = t->elem->size;
            if (t->count <= 4) {
                for (long long k = 0; k < t->count; ++k) InitDefaults(Plus(addr, static_cast<int>(k) * size), t->elem);
                return;
            }
            int i = NewReg();
            MovTo(i, I(0));
            std::string cond = NewLabel(), body = NewLabel(), end = NewLabel();
            Jump(cond);
            StartBlock(cond);
            Branch(R(Bin(Op::Clt, R(i), I(t->count), true)), body, end);
            StartBlock(body);
            InitDefaults(R(Bin(Op::Add, addr, Scaled(R(i), size))), t->elem);
            MovTo(i, R(Bin(Op::Add, R(i), I(1))));
            Jump(cond);
            StartBlock(end);
        }
    }
    // The place an assignment changes is behind a raw pointer: unsafe code writes there without cleaning up what was
    // there (it may be memory that holds nothing yet).
    static bool RawPlace(const Expr& e) { return BehindRawPointer(e); }

    // Where a variable lives: a register, or stack memory for aggregates and variables whose address is taken.
    void AllocVar(std::size_t v) {
        const Type* t = F.vars[v].type;
        if (t->IsAggregate()) {
            varMem_[v] = 1;
            varReg_[v] = Local(t->size);
        } else if (F.vars[v].addrTaken) {
            varMem_[v] = 1;
            varReg_[v] = Local(8);
        } else {
            varReg_[v] = NewReg();
        }
    }
    // `value`: the number, or the address of the aggregate.
    void SetVar(std::size_t v, Operand value) {
        const Type* t = F.vars[v].type;
        if (t->IsAggregate()) Copy(R(varReg_[v]), value, t);
        else if (varMem_[v]) Store(R(varReg_[v]), value, Width(t));
        else MovTo(varReg_[v], value);
    }

    // A statement; the new values it only lent are cleaned up when it ends (a variable's own value stays: it belongs
    // to the block).
    // A whole `for x in` loop over `len` items of type `item` laid out from `base`: the head, each item (and index)
    // set, the body, the step and the end.
    void ForEachItems(const Stmt& s, Operand base, Operand len, const Type* item) {
        int idx = NewReg();
        std::string cond, step, end;
        ForEachHead(s, idx, len, cond, step, end);
        if (s.byRef) {  // `foreach (ref x in xs)` (round E6): x is the item's address
            varReg_[static_cast<std::size_t>(s.var)] = Mov(R(Bin(Op::Add, base, Scaled(R(idx), item->size))), 8, false);
            varMem_[static_cast<std::size_t>(s.var)] = 1;
        } else {
            SetVar(static_cast<std::size_t>(s.var), LoadOrAddress(R(Bin(Op::Add, base, Scaled(R(idx), item->size))), item));
        }
        if (s.idxVar >= 0) SetVar(static_cast<std::size_t>(s.idxVar), R(idx));
        LoopBody(*s.loop, end, step, s.label);
        MovTo(idx, R(Bin(Op::Add, R(idx), I(1))));
        Jump(cond);
        StartBlock(end);
    }

    // The start of a `for x in` loop: index 0, the loop variables, and the test `idx < len` that enters the body or
    // leaves to `end` (the body block is started here; `step` is for `continue`).
    void ForEachHead(const Stmt& s, int idx, Operand len, std::string& cond, std::string& step, std::string& end) {
        MovTo(idx, I(0));
        if (!s.byRef) AllocVar(static_cast<std::size_t>(s.var));
        if (s.idxVar >= 0) AllocVar(static_cast<std::size_t>(s.idxVar));
        cond = NewLabel();
        std::string body = NewLabel();
        step = NewLabel();
        end = NewLabel();
        Jump(cond);
        StartBlock(cond);
        pos_ = SrcPos{F.file, s.line, s.col};
        Branch(R(Bin(Op::Clt, R(idx), len, true)), body, end);
        StartBlock(body);
    }

    void Statement(const Stmt& s) {
        std::size_t mark = owned_.size();
        StatementInner(s, mark);
        if (s.kind != StmtKind::VarDecl && s.kind != StmtKind::Defer) CleanTo(mark, true);
    }
    void StatementInner(const Stmt& s, std::size_t mark) {
        pos_ = SrcPos{F.file, s.line, s.col};
        switch (s.kind) {
        case StmtKind::TypeChoice:  // the checker put the chosen block in its place (round E2): never reached
        case StmtKind::FieldLoop:   // the checker put its copies in its place (round E3): never reached
        case StmtKind::ConstAssert:  // checked while compiling (design note 116.4): no code
            return;
        case StmtKind::Block:
        case StmtKind::Unsafe: Stmts(s); return;
        case StmtKind::Defer: {  // round E8: run at every way out of the block (CleanTo)
            Owned d;
            d.kind = kDefer;
            d.stmt = s.body[0].get();
            owned_.push_back(d);
            return;
        }
        case StmtKind::Const: return;  // known while compiling: its uses are numbers already
        case StmtKind::VarDecl: {
            if (s.var < 0) {  // `var (a, b) = tuple` (round E6): the holder, then the names, in this scope
                for (const auto& b : s.body) StatementInner(*b, owned_.size());
                return;
            }
            if (s.byRef) {  // `ref var x = place` (round E6, X21): x holds the place's address
                std::size_t v = static_cast<std::size_t>(s.var);
                varReg_[v] = Mov(Address(*s.expr), 8, false);
                varMem_[v] = 1;
                CleanTo(mark, true);
                return;
            }
            std::size_t v = static_cast<std::size_t>(s.var);
            const Type* t = F.vars[v].type;
            if (t->IsAggregate()) {
                varMem_[v] = 1;
                ExprKind k = s.expr ? s.expr->kind : ExprKind::Name;
                bool fresh = s.expr && (s.expr->toSlice || k == ExprKind::StructLit || (k == ExprKind::Call && !s.expr->refPlace) ||
                                        k == ExprKind::Interp || k == ExprKind::Query ||
                                        k == ExprKind::Str || k == ExprKind::ArrayLit || k == ExprKind::Slice);
                if (fresh) {
                    varReg_[v] = Value(*s.expr).reg;  // a new value: it becomes the variable
                } else {
                    varReg_[v] = Local(t->size);
                    if (s.expr) Copy(R(varReg_[v]), Value(*s.expr), t);
                    else if (t->kind == Type::Kind::Array) {
                        ZeroFill(R(varReg_[v]), t);
                        InitDefaults(R(varReg_[v]), t);
                    }
                }
            } else if (F.vars[v].addrTaken) {
                varMem_[v] = 1;
                varReg_[v] = Local(8);
                if (s.expr) Store(R(varReg_[v]), Value(*s.expr), Width(t));
            } else {
                varReg_[v] = NewReg();
                if (s.expr) MovTo(varReg_[v], Value(*s.expr));
            }
            CleanTo(mark, true);  // what the value lent is cleaned up; the variable's own value stays with its block
            if (TypeNeedsCleanup(P, t)) Own(v, s.expr || t->kind == Type::Kind::Array);
            return;
        }
        case StmtKind::Assign:
        case StmtKind::IncDec: {
            const Expr& target = *s.target;
            const Type* t = target.ty;
            std::string op = s.kind == StmtKind::IncDec ? s.op.substr(0, 1) : s.op == "=" ? "" : s.op.substr(0, s.op.size() - 1);
            bool inReg = target.kind == ExprKind::Name && target.global < 0 && !varMem_[static_cast<std::size_t>(target.var)];
            if (inReg) {
                int reg = varReg_[static_cast<std::size_t>(target.var)];
                if (op.empty()) {
                    MovTo(reg, Value(*s.expr));
                } else {
                    Operand rhs = s.kind == StmtKind::IncDec ? I(1) : Value(*s.expr);
                    MovTo(reg, Arith(op, R(reg), rhs, t, s.opLine, s.opCol));
                }
                return;
            }
            if (target.weakField) {  // design note 38: the value first, then the slot
                Operand v = Value(*s.expr);
                const Type* cls = P.enums[static_cast<std::size_t>(t->enumId)].targs[0];
                WeakStore(Address(target), v, s.expr->ty, cls);
                return;
            }
            Operand addr = Address(target);
            if (op.empty()) {
                Operand v = Value(*s.expr);
                if (TypeNeedsCleanup(P, t)) BusyCheck(target);
                if (TypeNeedsCleanup(P, t)) {
                    // the old value ends here (design note 3.1 rule 1: overwrite); a variable whose value moved out, or
                    // that has none yet, has nothing to clean up; memory behind a raw pointer is unsafe code's to manage
                    if (s.fieldSetVar >= 0) {
                        // a constructor's field that cannot start as zeros, maybe not set yet (design note 22.1):
                        // its zero bytes are no value, so only a value set on an earlier path is cleaned up
                        const std::size_t hv = static_cast<std::size_t>(s.fieldSetVar);
                        std::string yes = NewLabel(), done = NewLabel();
                        Operand held = varMem_[hv] ? R(Load(R(varReg_[hv]), Width(F.vars[hv].type), true)) : R(varReg_[hv]);
                        Branch(held, yes, done);
                        StartBlock(yes);
                        DropAt(addr, t);
                        Jump(done);
                        StartBlock(done);
                        StoreValue(addr, v, t);
                        SetVar(hv, I(1));
                        return;
                    }
                    int flag = target.kind == ExprKind::Name && target.global < 0 ? flagOf_[static_cast<std::size_t>(target.var)] : -1;
                    if (flag >= 0) {
                        std::string yes = NewLabel(), done = NewLabel();
                        Branch(R(Load(R(flag), 8, true)), yes, done);
                        StartBlock(yes);
                        DropAt(addr, t);
                        Jump(done);
                        StartBlock(done);
                        StoreValue(addr, v, t);
                        Store(R(flag), I(1), 8);
                        return;
                    }
                    if (!RawPlace(target)) DropAt(addr, t);
                }
                StoreValue(addr, v, t);
                return;
            }
            Operand old = R(Load(addr, Width(t), Unsigned(t)));
            Operand rhs = s.kind == StmtKind::IncDec ? I(1) : Value(*s.expr);
            Store(addr, Arith(op, old, rhs, t, s.opLine, s.opCol), Width(t));
            return;
        }
        case StmtKind::ExprStmt: Value(*s.expr); return;
        case StmtKind::If: {
            std::string yes = NewLabel(), no = NewLabel(), end = s.elseS ? NewLabel() : no;
            if (NamesInTest(*s.expr)) {
                // round E1: `if (x is Has(v) && ..)`: the tests branch on their own; what the first one looks at stays
                // until the statement ends (the names point into it)
                bool first = true;
                CondBranch(*s.expr, yes, no, first);
            } else {
                Operand c = Value(*s.expr);
                CleanTo(mark, true);
                Branch(c, yes, no);
            }
            StartBlock(yes);
            Statement(*s.thenS);
            Jump(end);
            if (s.elseS) {
                StartBlock(no);
                Statement(*s.elseS);
                Jump(end);
            }
            StartBlock(end);
            return;
        }
        case StmtKind::While: {
            if (NamesInTest(*s.expr)) {
                // round E1: `while (x is Has(v))`: what the first test looks at stays through the body, and is cleaned
                // up before the next test (`step`) and when the loop ends (`exit`, also after `break`)
                std::string cond = NewLabel(), body = NewLabel(), step = NewLabel(), exit = NewLabel();
                Jump(cond);
                StartBlock(cond);
                pos_ = SrcPos{F.file, s.line, s.col};
                const std::size_t start = owned_.size();
                bool first = true;
                CondBranch(*s.expr, body, exit, first);
                StartBlock(body);
                PushLoop(exit, step, s.label);
                Statement(*s.loop);
                loops_.pop_back();
                Jump(step);
                StartBlock(step);
                CleanTo(start, false);
                Jump(cond);
                StartBlock(exit);
                CleanTo(start, true);
                return;
            }
            std::string cond = NewLabel(), body = NewLabel(), end = NewLabel();
            Jump(cond);
            StartBlock(cond);
            pos_ = SrcPos{F.file, s.line, s.col};
            Operand c = Value(*s.expr);
            CleanTo(mark, true);
            Branch(c, body, end);
            StartBlock(body);
            PushLoop(end, cond, s.label);
            Statement(*s.loop);
            loops_.pop_back();
            Jump(cond);
            StartBlock(end);
            return;
        }
        case StmtKind::DoWhile: {
            std::string body = NewLabel(), cond = NewLabel(), end = NewLabel();
            Jump(body);
            StartBlock(body);
            PushLoop(end, cond, s.label);
            Statement(*s.loop);
            loops_.pop_back();
            Jump(cond);
            StartBlock(cond);
            pos_ = SrcPos{F.file, s.line, s.col};
            Operand c = Value(*s.expr);
            CleanTo(mark, true);
            Branch(c, body, end);
            StartBlock(end);
            return;
        }
        case StmtKind::For: {
            if (s.init) Statement(*s.init);
            std::size_t inner = owned_.size();
            std::string cond = NewLabel(), body = NewLabel(), step = NewLabel(), end = NewLabel();
            Jump(cond);
            StartBlock(cond);
            pos_ = SrcPos{F.file, s.line, s.col};
            if (s.expr) {
                Operand c = Value(*s.expr);
                CleanTo(inner, true);
                Branch(c, body, end);
            } else {
                Jump(body);
            }
            StartBlock(body);
            PushLoop(end, step, s.label);
            Statement(*s.loop);
            loops_.pop_back();
            Jump(step);
            StartBlock(step);
            if (s.step) Statement(*s.step);
            Jump(cond);
            StartBlock(end);
            return;
        }
        case StmtKind::ForEach: {
            const Type* ct = s.expr->ty;
            Operand coll = Value(*s.expr);
            if (RefersToStorage(*s.expr)) LendForStatement(*s.expr);  // its items are read in place (design note 38)
            if (s.dynItems >= 0) {
                // A dynamic list or map (design note 62): okay.dynamic's LoopItems gives where its items (a map's values)
                // are, one after another, and Count how many; the checker keeps the dynamic unchanged in the loop.
                auto call = [&](int fi) {
                    Inst in;
                    in.op = Op::Call;
                    in.func = P.funcs[static_cast<std::size_t>(fi)].symbol;
                    in.args.push_back(coll);
                    in.dst = NewReg();
                    return R(Emit(in).dst);
                };
                Operand base = call(s.dynItems);
                Operand len = call(s.dynCount);
                ForEachItems(s, base, len, ct);
                return;
            }
            if (s.collKind) {  // round E6: okay.collections' List (items, count) and Map (slots), read in place
                const StructInfo& si = P.structs[static_cast<std::size_t>(ct->structId)];
                auto field = [&](const char* name) {
                    for (const FieldInfo& f : si.fields)
                        if (f.name == name) return R(Load(Plus(coll, f.offset), 8, true));
                    return I(0);
                };
                if (s.collKind == 1) {
                    ForEachItems(s, field("items"), field("count"), si.targs[0]);
                    return;
                }
                Operand state = field("state"), keys = field("keys"), vals = field("vals"), room = field("room");
                int idx = NewReg();
                std::string cond, step, end;
                ForEachHead(s, idx, room, cond, step, end);
                std::string filled = NewLabel();
                Branch(R(Bin(Op::Ceq, R(Load(R(Bin(Op::Add, state, R(idx))), 1, true)), I(1))), filled, step);
                StartBlock(filled);
                SetVar(static_cast<std::size_t>(s.idxVar), LoadOrAddress(R(Bin(Op::Add, keys, Scaled(R(idx), si.targs[0]->size))), si.targs[0]));
                Operand at = R(Bin(Op::Add, vals, Scaled(R(idx), si.targs[1]->size)));
                if (s.byRef) {
                    varReg_[static_cast<std::size_t>(s.var)] = Mov(at, 8, false);
                    varMem_[static_cast<std::size_t>(s.var)] = 1;
                } else {
                    SetVar(static_cast<std::size_t>(s.var), LoadOrAddress(at, si.targs[1]));
                }
                LoopBody(*s.loop, end, step, s.label);
                MovTo(idx, R(Bin(Op::Add, R(idx), I(1))));
                Jump(cond);
                StartBlock(end);
                return;
            }
            Operand base = coll, len = I(ct->count);
            if (ct->kind == Type::Kind::Slice || ct->kind == Type::Kind::Str) {
                base = R(Load(coll, 8, true));
                len = R(Load(Plus(coll, 8), 8, true));
            }
            if (ct->kind == Type::Kind::Str) {
                // The chars of a str: decode UTF-8 at each byte offset (okay.core's Utf8Decode says how many bytes).
                int adv = NewReg();
                int slot = Local(8);
                int idx = NewReg();
                std::string cond, step, end;
                ForEachHead(s, idx, len, cond, step, end);
                std::size_t item = static_cast<std::size_t>(s.var);
                Inst call;
                call.op = Op::Call;
                call.func = P.funcs[static_cast<std::size_t>(P.preludeFn.at("Utf8Decode"))].symbol;
                call.args.push_back(R(Bin(Op::Add, base, R(idx))));
                call.args.push_back(R(Bin(Op::Sub, len, R(idx))));
                call.args.push_back(R(slot));
                call.dst = NewReg();
                MovTo(adv, R(Emit(call).dst));
                SetVar(item, R(Load(R(slot), 4, true)));
                if (s.idxVar >= 0) SetVar(static_cast<std::size_t>(s.idxVar), R(idx));
                LoopBody(*s.loop, end, step, s.label);
                MovTo(idx, R(Bin(Op::Add, R(idx), R(adv))));
                Jump(cond);
                StartBlock(end);
                return;
            }
            ForEachItems(s, base, len, ct->elem);
            return;
        }
        case StmtKind::Break:
        case StmtKind::Continue: {
            // The loop (or, for a plain `break`, the switch) this leaves: the innermost, or the one of that name
            // (design note 116.2; the checker made sure there is one). A named one may be several loops out: all that
            // the loops in between own, and their `defer`s, end here too, the innermost first (owned_ is in that order).
            std::size_t at = loops_.size();
            for (std::size_t i = loops_.size(); i-- > 0;) {
                if (!s.label.empty() ? loops_[i].name == s.label
                                     : (s.kind == StmtKind::Break || !loops_[i].continueTo.empty())) {
                    at = i;
                    break;
                }
            }
            const std::string to = s.kind == StmtKind::Break ? loops_[at].breakTo : loops_[at].continueTo;
            CleanTo(loops_[at].owned, false);  // what the body owns ends here; the loop's own values stay
            Jump(to);
            StartBlock(NewLabel());  // anything after it is never run
            return;
        }
        case StmtKind::Switch: {
            Operand v = Value(*s.expr);
            int sv = Mov(v, 8, false);
            std::string end = NewLabel(), deflt = end;
            std::vector<std::string> labels;
            for (std::size_t i = 0; i < s.body.size(); ++i) {
                labels.push_back(NewLabel());
                if (s.caseValues[i].empty()) deflt = labels[i];
            }
            // The case values, each with its body's label, in the order written (Dispatch finds the one taken).
            std::vector<std::pair<std::uint64_t, std::string>> written;
            for (std::size_t i = 0; i < s.body.size(); ++i)
                for (const auto& val : s.caseValues[i])
                    written.emplace_back(static_cast<std::uint64_t>(Norm(val->value, s.expr->ty)), labels[i]);
            Dispatch(sv, written, deflt);
            for (std::size_t i = 0; i < s.body.size(); ++i) {
                StartBlock(labels[i]);
                PushLoop(end, "");
                Statement(*s.body[i]);
                loops_.pop_back();
                Jump(end);
            }
            StartBlock(end);
            return;
        }
        case StmtKind::Match: {
            // Each arm tests its pattern (and its `if`) and goes on to the next arm when it does not fit. The checker
            // proved that some arm fits every value.
            const Type* t = s.expr->ty;
            Operand v = Value(*s.expr);
            if (RefersToStorage(*s.expr)) LendForStatement(*s.expr);  // its names point into the place (design note 38)
            if (!t->IsAggregate()) v = R(Mov(v, 8, false));
            std::string end = NewLabel();
            for (const MatchArm& arm : s.arms) {
                std::string next = NewLabel();
                pos_ = SrcPos{F.file, arm.line, arm.col};
                TestPattern(arm.pattern, v, t, next);
                if (arm.guard) {
                    std::string body = NewLabel();
                    std::size_t g = owned_.size();
                    Operand c = Value(*arm.guard);
                    CleanTo(g, true);
                    Branch(c, body, next);
                    StartBlock(body);
                }
                Statement(*arm.body);
                Jump(end);
                StartBlock(next);
            }
            Jump(end);
            StartBlock(end);
            return;
        }
        case StmtKind::Throw: {  // design note 35
            const Type* et = s.expr->ty;
            Operand word = ErrorWord(Value(*s.expr), et);
            SendError(word, et);
            StartBlock(NewLabel());  // anything after the throw is never run
            return;
        }
        case StmtKind::TryCatch: {
            // one handler per `catch` clause (design note 211: `catch (A a) { } catch (B b) { }`); an error goes to
            // the one of its type
            std::vector<const Stmt*> clauses{&s};
            for (const auto& c : s.body) clauses.push_back(c.get());
            TryLabels labels;
            labels.mark = owned_.size();
            std::string end = NewLabel();
            for (std::size_t k = 0; k < clauses.size(); ++k) {
                const Type* ct = F.vars[static_cast<std::size_t>(clauses[k]->var)].type;
                TryLabels::Clause c{ct, NewLabel(), NewReg(), BigError(ct) ? Local(ct->size) : -1};
                if (k == 0) {
                    labels.type = c.type;
                    labels.catchTo = c.catchTo;
                    labels.errReg = c.errReg;
                    labels.slot = c.slot;
                } else {
                    labels.more.push_back(c);
                }
            }
            tries_.push_back(labels);
            Statement(*s.thenS);
            tries_.pop_back();
            Jump(end);
            for (std::size_t k = 0; k < clauses.size(); ++k) {
                const Stmt& cl = *clauses[k];
                const TryLabels::Clause c = k == 0 ? TryLabels::Clause{labels.type, labels.catchTo, labels.errReg, labels.slot}
                                                   : labels.more[k - 1];
                const Type* et = c.type;
                StartBlock(c.catchTo);
                pos_ = SrcPos{F.file, cl.nameLine, cl.nameCol};
                std::size_t v = static_cast<std::size_t>(cl.var);
                Operand ev = c.slot >= 0 ? R(c.slot) : ErrorValue(R(c.errReg), et);
                varReg_[v] = ev.reg;
                varMem_[v] = et->IsAggregate() ? 1 : 0;
                if (!et->IsAggregate() && F.vars[v].addrTaken) {
                    varReg_[v] = Local(8);
                    varMem_[v] = 1;
                    Store(R(varReg_[v]), ev, Width(et));
                }
                const std::size_t mark = owned_.size();
                if (TypeNeedsCleanup(P, et)) Own(v, true);  // the caught error is cleaned up at the block's end (note 54)
                Statement(*cl.elseS);
                CleanTo(mark, true);
                Jump(end);
            }
            StartBlock(end);
            return;
        }
        case StmtKind::Return: {
            if (async_) return AsyncReturn(s);
            // The value is worked out first; then everything the function owns is cleaned up (what moved into the
            // result is not: its variable's flag is off).
            const Type* t = F.result;
            if (!s.expr) {
                CleanTo(0, false);
                LeakCheck();
                Ret(F.symbol == "main" ? I(0) : Operand::none(), 8, false);
            } else if (F.refResult) {
                Operand a = Address(*s.expr);
                CleanTo(0, false);
                Ret(a, 8, true);
            } else if (t->IsAggregate()) {
                Copy(R(hidden_), Value(*s.expr), t);
                CleanTo(0, false);
                RetAggregate();
            } else if (HiddenFloat(t, F.error)) {
                Store(R(hidden_), Value(*s.expr), t->size);
                CleanTo(0, false);
                Ret(Operand::none(), 8, false);
            } else if (t->IsFloat()) {
                Inst in;
                in.op = Op::Ret;
                in.a = Value(*s.expr);
                in.extra = t->size;
                in.fp = true;
                CleanTo(0, false);
                Emit(in);
            } else {
                Operand v = Value(*s.expr);
                CleanTo(0, false);
                LeakCheck();
                Ret(v, Width(t), Unsigned(t));
            }
            StartBlock(NewLabel());  // anything after the return is never run
            return;
        }
        }
    }

    // Go to `fail` unless the value `v` (a number, or the address of an aggregate) of type `t` fits pattern `p`;
    // set the names it binds (an aggregate name is the address of the part it names: a borrow, nothing is copied).
    void TestPattern(const Pattern& p, Operand v, const Type* t, const std::string& fail) {
        auto expect = [&](Operand same) {
            std::string ok = NewLabel();
            Branch(same, ok, fail);
            StartBlock(ok);
        };
        switch (p.kind) {
        case Pattern::Kind::Wild: return;
        case Pattern::Kind::Bind: {
            std::size_t var = static_cast<std::size_t>(p.var);
            if (t->IsAggregate()) {
                varReg_[var] = Mov(v, 8, false);
                varMem_[var] = 1;
            } else {
                AllocVar(var);
                SetVar(var, v);
            }
            return;
        }
        case Pattern::Kind::Literal: {
            if (t->kind == Type::Kind::Str) {
                Inst in;
                in.op = Op::Call;
                in.func = P.funcs[static_cast<std::size_t>(P.preludeFn.at("StrEq"))].symbol;
                in.args.push_back(v);
                in.args.push_back(Value(*p.literal));
                in.dst = NewReg();
                expect(R(Emit(in).dst));
                return;
            }
            expect(R(Bin(Op::Ceq, v, I(Norm(p.literal->value, t)))));
            return;
        }
        case Pattern::Kind::Range: {  // round E1: lo <= v, then v <= hi (`..=`) or v < hi
            expect(R(Bin(Op::Cge, v, I(Norm(p.literal->value, t)), Unsigned(t))));
            expect(R(Bin(p.inclusive ? Op::Cle : Op::Clt, v, I(Norm(p.high->value, t)), Unsigned(t))));
            return;
        }
        case Pattern::Kind::Variant: {
            const EnumInfo& en = P.enums[static_cast<std::size_t>(t->enumId)];
            const VariantInfo& vi = en.variants[static_cast<std::size_t>(p.variant)];
            Operand tag = t->payload ? R(Load(v, en.tagType->size, Unsigned(en.tagType))) : v;
            expect(R(Bin(Op::Ceq, tag, I(Norm(vi.value, en.tagType)))));
            for (std::size_t i = 0; i < p.subs.size(); ++i) {
                const FieldInfo& f = vi.fields[i];
                if (p.subs[i].kind == Pattern::Kind::Wild) continue;
                TestPattern(p.subs[i], LoadOrAddress(Plus(v, f.offset), f.type), f.type, fail);
            }
            return;
        }
        }
    }

    // An enum value with data: the tag, then the case's fields from the arguments (kids[1..] of a call).
    Operand MakeEnum(const Expr& e, const Type* t, int variant, std::size_t firstArg) {
        const EnumInfo& en = P.enums[static_cast<std::size_t>(t->enumId)];
        const VariantInfo& vi = en.variants[static_cast<std::size_t>(variant)];
        int tmp = Local(t->size);
        ZeroFill(R(tmp), t);
        Store(R(tmp), I(Norm(vi.value, en.tagType)), en.tagType->size);
        const std::size_t flying = inflight_.size();
        for (std::size_t i = 0; i < vi.fields.size(); ++i) {
            Operand a = Value(*e.kids[firstArg + i]);
            StoreValue(Plus(R(tmp), vi.fields[i].offset), a, vi.fields[i].type);
            InFlight(R(tmp), vi.fields[i].offset, vi.fields[i].type);
        }
        inflight_.resize(flying);
        return R(tmp);
    }

    // a op b for integers (cut to t's width), or a pointer moved by b elements. `line`, `col`: where the operator is,
    // for the panic message.
    Operand Arith(const std::string& op, Operand a, Operand b, const Type* t, int line, int col) {
        if (t->IsFloat()) {
            pos_ = SrcPos{F.file, line, col};
            return FBin(op == "+" ? Op::Add : op == "-" ? Op::Sub : op == "*" ? Op::Mul : Op::Div, a, b, t->size);
        }
        if (t->kind == Type::Kind::Ptr) {
            Operand scaled = Scaled(b, t->elem->size);
            return R(Bin(op == "+" ? Op::Add : Op::Sub, a, scaled));
        }
        bool uns = !t->isSigned;
        pos_ = SrcPos{F.file, line, col};
        if (op == "+%" || op == "-%" || op == "*%")  // round E1 (X23): two's complement wrapping, never a panic
            return Fit(Bin(op[0] == '+' ? Op::Add : op[0] == '-' ? Op::Sub : Op::Mul, a, b), t);
        if (op == "+" || op == "-" || op == "*") return Checked(op, a, b, t);
        if (op == "/" || op == "%") {
            DivisionChecks(op, a, b, t);
            if (op == "/") return Fit(Bin(Op::Div, a, b, uns), t);
            return R(Bin(Op::Mod, a, b, uns));
        }
        if (op == "&") return R(Bin(Op::And, a, b));
        if (op == "|") return R(Bin(Op::Or, a, b));
        if (op == "^") return R(Bin(Op::Xor, a, b));
        // << >>: a count of the width or more panics (a constant count was refused by the checker)
        if (!IsImm(b)) {
            int bad = Bin(Op::Cge, b, I(t->size * 8), true);
            PanicIf(R(bad), 5, "shift past the width of " + t->name, b);
        }
        if (op == "<<") return Fit(Bin(Op::Shl, a, b), t);
        return R(Bin(Op::Shr, a, b, false, !uns));  // >>: arithmetic for signed values, logical for unsigned
    }

    // One Op::Bit instruction (tools/okaycodegen/ir/ir.hpp): a bit count, a byte swap or a rotate.
    int BitInst(Inst::BitOp k, Operand a, Operand b = Operand(), int width = 8) {
        Inst in;
        in.op = Op::Bit;
        in.extra = okaycodegen::makeBitExtra(k, width);
        in.dst = NewReg();
        in.a = a;
        in.b = b;
        return Emit(in).dst;
    }
    // math.CountOnes, LeadingZeros, TrailingZeros, SwapBytes, RotateLeft, RotateRight (design note 116.7). Op::Bit works
    // on 64 bits (and rotates 32); a narrower value is first made a plain 64-bit number of its bits (zero-extended),
    // and the counts corrected for the width:
    //   leading zeros of w bits  = those of the 64-bit number, less the 64 - w it gained
    //   trailing zeros of w bits = those of the number with bit w set, so 0 gives w
    //   bytes swapped            = the 64-bit swap, moved down from the top
    //   8 and 16 bit rotates     = two shifts and an OR on the zero-extended value (the count mod the width)
    Operand BitFunction(const Expr& e) {
        const Type* t = e.kids[1]->ty;
        Operand x = Value(*e.kids[1]);
        Operand n = e.kids.size() > 2 ? Value(*e.kids[2]) : Operand();
        pos_ = SrcPos{F.file, e.line, e.col};
        const int w = t->size, bits = w * 8;
        const bool wide = w == 8;
        auto zext = [&]() { return wide ? x : R(Mov(x, w, true)); };
        switch (e.builtin) {
        case kCountOnes: return R(BitInst(Inst::BitOp::Popcnt, zext()));
        case kLeadingZeros: {
            int c = BitInst(Inst::BitOp::Clz, zext());
            return wide ? R(c) : R(Bin(Op::Sub, R(c), I(64 - bits)));
        }
        case kTrailingZeros:
            if (wide) return R(BitInst(Inst::BitOp::Ctz, x));
            return R(BitInst(Inst::BitOp::Ctz, R(Bin(Op::Or, zext(), I(std::int64_t{1} << bits)))));
        case kSwapBytes: {
            if (w == 1) return x;
            int s = BitInst(Inst::BitOp::Bswap, x);
            if (wide) return R(s);
            return Fit(Bin(Op::Shr, R(s), I(64 - bits)), t);
        }
        default: break;
        }
        const bool left = e.builtin == kRotateLeft;
        if (w >= 4) {
            int r = BitInst(left ? Inst::BitOp::Rotl : Inst::BitOp::Rotr, w == 4 ? zext() : x, n, w);
            return w == 4 ? Fit(r, t) : R(r);
        }
        Operand z = zext();
        int by = Bin(Op::And, n, I(bits - 1));
        int back = Bin(Op::And, R(Bin(Op::Sub, I(bits), R(by))), I(bits - 1));
        int hi = Bin(left ? Op::Shl : Op::Shr, z, R(by));
        int lo = Bin(left ? Op::Shr : Op::Shl, z, R(back));
        return Fit(Bin(Op::Or, R(hi), R(lo)), t);
    }

    // math.AddOverflows(a, b) and the like (design note 116.5): 1 when the exact result is no value of the operands'
    // type. Under 8 bytes both operands are exact in 64 bits, so is the result, and it fits when cutting it back to
    // the type changes nothing. For 8 bytes the code generator reads the flags of the operation itself (Op::Bit:
    // overflow for signed, carry for unsigned; x86-64 SETO/SETC, AArch64 CSET VS/CS). A division has no result for a
    // zero divisor and for the smallest signed value by -1.
    Operand IntOverflows(const Expr& e) {
        const Type* t = e.kids[1]->ty;
        Operand a = Value(*e.kids[1]);
        Operand b = Value(*e.kids[2]);
        pos_ = SrcPos{F.file, e.line, e.col};
        const bool uns = !t->isSigned;
        if (e.builtin == kDivOverflows) {
            int zero = Bin(Op::Ceq, b, I(0));
            if (uns) return R(zero);
            const std::int64_t lowest = t->size == 8 ? INT64_MIN : -(std::int64_t{1} << (t->size * 8 - 1));
            int both = Bin(Op::And, R(Bin(Op::Ceq, b, I(-1))), R(Bin(Op::Ceq, a, I(lowest))));
            return R(Bin(Op::Or, R(zero), R(both)));
        }
        const Op op = e.builtin == kAddOverflows ? Op::Add : e.builtin == kSubOverflows ? Op::Sub : Op::Mul;
        if (t->size < 8) {
            int r = Bin(op, a, b);
            return R(Bin(Op::Cne, R(Mov(R(r), t->size, uns)), R(r)));
        }
        Inst in;
        in.op = Op::Bit;
        in.extra = okaycodegen::makeBitExtra(e.builtin == kAddOverflows ? Inst::BitOp::AddOv
                                             : e.builtin == kSubOverflows ? Inst::BitOp::SubOv : Inst::BitOp::MulOv);
        in.uns = uns;
        in.dst = NewReg();
        in.a = a;
        in.b = b;
        return R(Emit(in).dst);
    }

    // + - * with the overflow panic of a debug build.
    Operand Checked(const std::string& op, Operand a, Operand b, const Type* t) {
        Op irop = op == "+" ? Op::Add : op == "-" ? Op::Sub : Op::Mul;
        int r = Bin(irop, a, b);
        if (!opt_.overflowChecks) return Fit(r, t);
        std::string msg = "integer overflow in " + t->name + " " +
                          (op == "+" ? "addition" : op == "-" ? "subtraction" : "multiplication");
        bool uns = !t->isSigned;
        if (t->size < 8) {
            // Both operands are in range, so the 64-bit result is exact: it fits when cutting it back changes nothing.
            int fit = Mov(R(r), t->size, uns);
            PanicIf(R(Bin(Op::Cne, R(fit), R(r))), 0, msg);
            return R(r);
        }
        if (op == "*") {
            MulCheck(a, b, r, uns, msg);
            return R(r);
        }
        if (uns) {
            int bad = op == "+" ? Bin(Op::Clt, R(r), a, true) : Bin(Op::Clt, a, b, true);
            PanicIf(R(bad), 0, msg);
        } else if (op == "+") {  // both operands have the sign the result lacks
            int x = Bin(Op::Xor, a, R(r)), y = Bin(Op::Xor, b, R(r));
            PanicIf(R(Bin(Op::Clt, R(Bin(Op::And, R(x), R(y))), I(0))), 0, msg);
        } else {  // the operands differ in sign and the result's sign is not a's
            int x = Bin(Op::Xor, a, b), y = Bin(Op::Xor, a, R(r));
            PanicIf(R(Bin(Op::Clt, R(Bin(Op::And, R(x), R(y))), I(0))), 0, msg);
        }
        return R(r);
    }

    // 64-bit a * b = r overflowed? Operands that both fit in 32 bits cannot overflow; otherwise a != 0 and
    // r / a != b says so (a == -1 is checked by hand: -1 * the smallest value, and dividing by -1 would trap).
    void MulCheck(Operand a, Operand b, int r, bool uns, const std::string& msg) {
        std::string slow = NewLabel(), nonzero = NewLabel(), done = NewLabel();
        if (uns) {
            Branch(R(Bin(Op::Ceq, a, I(0))), done, nonzero);
            StartBlock(nonzero);
            int q = Bin(Op::Div, R(r), a, true);
            PanicIf(R(Bin(Op::Cne, R(q), b)), 0, msg);
            Jump(done);
            StartBlock(done);
            return;
        }
        int fa = Mov(a, 4, false), fb = Mov(b, 4, false);
        int wide = Bin(Op::Or, R(Bin(Op::Cne, R(fa), a)), R(Bin(Op::Cne, R(fb), b)));
        Branch(R(wide), slow, done);
        StartBlock(slow);
        std::string minus1 = NewLabel(), general = NewLabel();
        Branch(R(Bin(Op::Ceq, a, I(0))), done, nonzero);
        StartBlock(nonzero);
        Branch(R(Bin(Op::Ceq, a, I(-1))), minus1, general);
        StartBlock(minus1);
        PanicIf(R(Bin(Op::Ceq, b, I(INT64_MIN))), 0, msg);
        Jump(done);
        StartBlock(general);
        int q = Bin(Op::Div, R(r), a, false);
        PanicIf(R(Bin(Op::Cne, R(q), b)), 0, msg);
        Jump(done);
        StartBlock(done);
    }

    // Division and remainder: a zero divisor panics; so does the smallest signed value divided by -1 (the answer does
    // not fit, and the CPU would trap).
    void DivisionChecks(const std::string& op, Operand a, Operand b, const Type* t) {
        bool div = op == "/";
        if (!(IsImm(b) && b.imm != 0))
            PanicIf(R(Bin(Op::Ceq, b, I(0))), 0, div ? "division by zero" : "remainder by zero");
        if (t->isSigned && !(IsImm(b) && b.imm != -1) && !(IsImm(a) && a.imm != MinOf(t))) {
            int both = Bin(Op::And, R(Bin(Op::Ceq, b, I(-1))), R(Bin(Op::Ceq, a, I(MinOf(t)))));
            PanicIf(R(both), 0, "integer overflow in " + t->name + (div ? " division" : " remainder"));
        }
    }

    // ---- expressions
    // The value of an expression: a number, or for structs, arrays, str and slices the address of the bytes. An array
    // used where a slice is wanted (the checker marks it) becomes a slice looking at the array.
    Operand Value(const Expr& e) {
        Operand v = ValueOf(e);
        if (e.retain) {  // a class reference copied out of a place: one more count (design note 38)
            int p = Load(v, 8, true);
            EndRefLend(e);
            Retain(R(p), e.ty);
            int tmp = Local(8);
            Store(R(tmp), R(p), 8);
            v = R(tmp);
        }
        if (e.dropAfter) owned_.push_back(Owned{v, e.ty, -1});  // a new value only lent: cleaned up after its statement
        if (e.moveFrom && flagOf_[static_cast<std::size_t>(e.var)] >= 0)
            Store(R(flagOf_[static_cast<std::size_t>(e.var)]), I(0), 8);  // the value moved out: its variable has none
        if (e.convTo && !e.isConst) v = FCvt(v, e.ty->size, e.convTo->size);  // float used as double
        if (e.boxTo) return ToIface(e, v);
        if (!e.toSlice) return v;
        int tmp = Local(16);
        Store(R(tmp), v, 8);
        Store(Plus(R(tmp), 8), I(e.ty->count), 8);
        return R(tmp);
    }

    Operand ValueOf(const Expr& e) {
        pos_ = SrcPos{F.file, e.line, e.col};
        if (e.isConst) return I(Norm(e.value, e.ty));
        switch (e.kind) {
        case ExprKind::Str: {
            int tmp = Local(16);
            int bytes = SymAddr(strs_.Get(e.text, F.module));
            Store(R(tmp), R(bytes), 8);
            Store(Plus(R(tmp), 8), I(static_cast<std::int64_t>(e.text.size())), 8);
            return R(tmp);
        }
        case ExprKind::Lambda: return LambdaValue(e);
        case ExprKind::IsType: {
            if (e.pattern) {  // round E1: `x is Has(v)` outside a chain of tests (CondBranch): 1 or 0
                int res = NewReg();
                std::string fail = NewLabel(), end = NewLabel();
                TestIs(e, fail);
                MovTo(res, I(1));
                Jump(end);
                StartBlock(fail);
                MovTo(res, I(0));
                Jump(end);
                StartBlock(end);
                return R(res);
            }
            Operand box = BoxOf(*e.kids[0]);
            if (e.var >= 0) {  // `if (x is S name)`: name is the struct inside (its address)
                varReg_[static_cast<std::size_t>(e.var)] = Load(box, 8, true);
                varMem_[static_cast<std::size_t>(e.var)] = 1;
                if (e.made->isClass) {  // a class: the data word is the object; the name is a word holding it
                    int slot = Local(8);
                    Store(R(slot), R(varReg_[static_cast<std::size_t>(e.var)]), 8);
                    varReg_[static_cast<std::size_t>(e.var)] = slot;
                }
            }
            return HoldsStruct(box, e.made);
        }
        case ExprKind::Name: {
            if (e.builtin == kCFuncName)  // a C function's address (design note 41)
                return R(SymAddr(P.funcs[static_cast<std::size_t>(e.callee)].symbol));
            if (e.builtin == kFuncName) {  // a function as a value: its code, no env
                int tmp = Local(16);
                Store(R(tmp), R(SymAddr(P.funcs[static_cast<std::size_t>(e.callee)].symbol)), 8);
                Store(Plus(R(tmp), 8), I(0), 8);
                return R(tmp);
            }
            if (e.global >= 0) return LoadOrAddress(Address(e), e.ty);
            std::size_t v = static_cast<std::size_t>(e.var);
            const Type* t = F.vars[v].type;
            if (byValReg_[v] >= 0) return ParamWord(v);
            if (t->IsAggregate() || !varMem_[v]) return R(varReg_[v]);
            return R(Load(R(varReg_[v]), Width(t), Unsigned(t)));
        }
        case ExprKind::Unary: {
            const Expr& k = *e.kids[0];
            if (e.builtin == kVecOp) return VecCall(e);
            if (e.op == "-") {
                Operand x = Value(k);
                pos_ = SrcPos{F.file, e.line, e.col};
                if (e.ty->IsFloat()) return FNeg(x, e.ty->size);
                if (opt_.overflowChecks)
                    PanicIf(R(Bin(Op::Ceq, x, I(MinOf(e.ty)))), 0, "integer overflow in " + e.ty->name + " negation");
                return Fit(Bin(Op::Sub, I(0), x), e.ty);
            }
            if (e.op == "!") return R(Bin(Op::Xor, Value(k), I(1)));
            if (e.op == "~") return Fit(Bin(Op::Xor, Value(k), I(-1)), e.ty);  // all bits; Fit cuts to the width
            if (e.op == "*") return LoadOrAddress(Value(k), e.ty);
            {  // `&x`: x's slot may now be kept by anything
                const Expr* root = &k;
                while ((root->kind == ExprKind::Field || root->kind == ExprKind::Index) && !root->kids.empty())
                    root = root->kids[0].get();
                if (root->kind == ExprKind::Name && root->global < 0 && root->var >= 0)
                    escaped_.push_back(varReg_[static_cast<std::size_t>(root->var)]);
            }
            return Address(k);
        }
        case ExprKind::Binary: return Binary(e);
        case ExprKind::Call: return e.refPlace ? LoadOrAddress(Call(e), e.ty) : Call(e);
        case ExprKind::Field:
            if (e.variant >= 0) return MakeEnum(e, e.ty, e.variant, 1);  // `Token.End`: a case with no data
            if (e.isLength) {  // a slice's length: its second word (an array's is a constant)
                Operand sl = Value(*e.kids[0]);
                return R(Load(Plus(sl, 8), 8, true));
            }
            if (e.weakField) return WeakRead(e);
            if (e.kids[0]->ty && e.kids[0]->ty->isClass && !e.ty->IsAggregate()) {
                // a number read from an object: read at once, so the object needs no extra count
                Operand obj = ObjectOf(*e.kids[0], false);
                return LoadOrAddress(Plus(obj, e.fieldOffset), e.ty);
            }
            return LoadOrAddress(Address(e), e.ty);
        case ExprKind::Index:
            if (e.kids[0]->ty && e.kids[0]->ty->simd && e.kids[1]->isConst) return VecLane(e);
            return LoadOrAddress(Address(e), e.ty);
        case ExprKind::Slice: return SliceValue(e);
        case ExprKind::ArrayLit: {
            int tmp = Local(e.ty->size);
            const Type* et = e.ty->elem;
            const std::size_t flying = inflight_.size();
            for (std::size_t i = 0; i < e.kids.size(); ++i) {
                Operand v = Value(*e.kids[i]);
                StoreValue(Plus(R(tmp), static_cast<int>(i) * et->size), v, et);
                InFlight(R(tmp), static_cast<int>(i) * et->size, et);
            }
            inflight_.resize(flying);
            return R(tmp);
        }
        case ExprKind::Cast: {
            if (e.kids[0]->ty->kind == Type::Kind::Iface) {  // `x as S`: an S? (Optional<S>)
                const EnumInfo& en = P.enums[static_cast<std::size_t>(e.ty->enumId)];
                int tmp = Local(e.ty->size);
                ZeroFill(R(tmp), e.ty);
                Operand box = BoxOf(*e.kids[0]);
                std::string yes = NewLabel(), no = NewLabel(), done = NewLabel();
                Branch(HoldsStruct(box, e.made), yes, no);
                for (const VariantInfo& vi : en.variants) {
                    StartBlock(vi.fields.empty() ? no : yes);
                    Store(R(tmp), I(Norm(vi.value, en.tagType)), en.tagType->size);
                    if (!vi.fields.empty() && e.made->isClass) {  // the object, counted once more (design note 38)
                        int obj = Load(box, 8, true);
                        Retain(R(obj), e.made);
                        Store(Plus(R(tmp), vi.fields[0].offset), R(obj), 8);
                    } else if (!vi.fields.empty()) {
                        Copy(Plus(R(tmp), vi.fields[0].offset), R(Load(box, 8, true)), e.made);
                    }
                    Jump(done);
                }
                StartBlock(done);
                return R(tmp);
            }
            Operand v = Value(*e.kids[0]);
            const Type* to = e.ty;
            const Type* from = e.kids[0]->ty;
            pos_ = SrcPos{F.file, e.line, e.col};
            if (to->IsFloat()) {
                if (from->IsFloat()) return from->size == to->size ? v : FCvt(v, from->size, to->size);
                return IntToFloat(v, from, to);
            }
            if (from->IsFloat()) {
                Operand n = FloatToInt(v, from, to);
                if (to->size < 8) return R(Mov(n, to->size, !to->isSigned));
                return n;
            }
            if (to->IsChar() && from->IsInt() && from->size == 4 && !IsImm(v)) {
                // unsigned int as char: only a Unicode scalar value (not above 0x10FFFF, not a surrogate) is a char
                int tooBig = Bin(Op::Cgt, v, I(0x10FFFF), true);
                int low = Bin(Op::Cge, v, I(0xD800), true);
                int high = Bin(Op::Cle, v, I(0xDFFF), true);
                int bad = Bin(Op::Or, R(tooBig), R(Bin(Op::And, R(low), R(high))));
                PanicIf(R(bad), 6 | 16, "invalid character value", v);
                return v;
            }
            if (to->kind == Type::Kind::Int && to->size < 8) return R(Mov(v, to->size, !to->isSigned));
            return v;  // 64-bit integers and pointers: the same bits
        }
        case ExprKind::StructLit: {
            const StructInfo& si = P.structs[static_cast<std::size_t>(e.ty->structId)];
            const std::size_t flying = inflight_.size();
            if (e.ty->isClass) {  // `C { a = .. }` (design note 38.7): a new object, its fields set here (no Init)
                Operand obj = AllocObject(e.ty);
                int slot = Local(8);
                Store(R(slot), obj, 8);
                inflight_.push_back(Inflight{R(slot), 0, e.ty});  // an error in a field's value lets the object go
                for (std::size_t i = 0; i < e.kids.size(); ++i)
                    for (const FieldInfo& fi : si.fields) {
                        if (fi.name != e.fieldNames[i]) continue;
                        Operand v = Value(*e.kids[i]);
                        Operand at = Plus(R(Load(R(slot), 8, true)), fi.offset);
                        if (fi.type->kind == Type::Kind::Weak) WeakStore(at, v, e.kids[i]->ty, fi.type->elem);
                        else StoreValue(at, v, fi.type);
                    }
                inflight_.resize(flying);
                return R(slot);
            }
            int tmp = Local(e.ty->size);
            for (const FieldInfo& fi : si.fields)  // a weak field not given starts empty (design note 38)
                if (fi.type->kind == Type::Kind::Weak) Store(Plus(R(tmp), fi.offset), I(0), 8);
            for (std::size_t i = 0; i < e.kids.size(); ++i) {
                for (const FieldInfo& fi : si.fields) {
                    if (fi.name != e.fieldNames[i]) continue;
                    Operand v = Value(*e.kids[i]);
                    if (fi.type->kind == Type::Kind::Weak) WeakStore(Plus(R(tmp), fi.offset), v, e.kids[i]->ty, fi.type->elem);
                    else StoreValue(Plus(R(tmp), fi.offset), v, fi.type);
                    InFlight(R(tmp), fi.offset, fi.type);
                }
            }
            inflight_.resize(flying);
            return R(tmp);
        }
        case ExprKind::IfExpr: return IfValue(e);
        case ExprKind::MatchExpr: return MatchValue(e);
        case ExprKind::Coalesce: return CoalesceValue(e);
        case ExprKind::With: return WithValue(e);
        case ExprKind::Interp: return InterpValue(e);
        case ExprKind::Query: return QueryValue(e);
        case ExprKind::Await: return AwaitValue(e);
        case ExprKind::Leave: return LeaveValue(e);
        default: return I(0);
        }
    }

    // ---- expressiveness round E1 (2026-12-05): values made by branching. Each branch writes the one result (a
    // register, or a slot made before the branches for an aggregate); what a branch makes only for itself is cleaned
    // up where it ends.

    // Whether a test of the condition `e` (alone or in a chain joined by `&&`) names what it finds.
    static bool NamesInTest(const Expr& e) {
        if (e.kind == ExprKind::Binary && e.op == "&&") return NamesInTest(*e.kids[0]) || NamesInTest(*e.kids[1]);
        if (e.kind != ExprKind::IsType) return false;
        if (e.var >= 0) return true;
        return e.pattern && PatternNames(*e.pattern);
    }
    static bool PatternNames(const Pattern& p) {
        if (p.kind == Pattern::Kind::Bind) return true;
        for (const Pattern& q : p.subs)
            if (PatternNames(q)) return true;
        return false;
    }
    // `x is Pattern`: go to `fail` unless it fits; its names are set on the way through. A place it looks into is lent
    // for the rest of the statement when the pattern names a part of it (as `match` does).
    void TestIs(const Expr& e, const std::string& fail) {
        const Expr& subj = *e.kids[0];
        const Type* t = subj.ty;
        Operand v = Value(subj);
        if (PatternNames(*e.pattern) && RefersToStorage(subj)) LendForStatement(subj);
        if (!t->IsAggregate()) v = R(Mov(v, 8, false));
        TestPattern(*e.pattern, v, t, fail);
    }
    // A condition made of tests joined by `&&`, where some test names what it finds: each test branches on its own.
    // What the first test made (the value its names point into) stays until the code around cleans it up; the later
    // tests clean up what they made on both of their ways out (the checker made sure no name points into that).
    void CondBranch(const Expr& e, const std::string& yes, const std::string& no, bool& first) {
        if (e.kind == ExprKind::Binary && e.op == "&&") {
            std::string mid = NewLabel();
            CondBranch(*e.kids[0], mid, no, first);
            StartBlock(mid);
            CondBranch(*e.kids[1], yes, no, first);
            return;
        }
        const bool keep = first;
        first = false;
        const std::size_t mark = owned_.size();
        std::string fail = NewLabel();
        if (e.kind == ExprKind::IsType && e.pattern) {
            TestIs(e, fail);
        } else {
            Operand c = Value(e);
            std::string ok = NewLabel();
            Branch(c, ok, fail);
            StartBlock(ok);
        }
        if (!keep) CleanTo(mark, false);
        Jump(yes);
        StartBlock(fail);
        if (!keep) CleanTo(mark, true);
        Jump(no);
    }
    // Write the value of branch `v` to the result (`res`: a register, or a slot when `agg`); a Leave writes nothing.
    void BranchInto(const Expr& v, int res, bool agg, const Type* t) {
        const std::size_t mark = owned_.size();
        if (v.kind == ExprKind::Leave) {
            Value(v);
            return;
        }
        Operand x = Value(v);
        if (agg) Copy(R(res), x, t);
        else MovTo(res, x);
        CleanTo(mark, true);
    }
    int ResultSlot(const Type* t) { return t->IsAggregate() ? Local(t->size) : NewReg(); }

    // if (c) a else b (X6), and `a?.b` (X13; a void one runs `$o.M()` only when a holds a value).
    Operand IfValue(const Expr& e) {
        const Type* t = e.ty;
        const bool isVoid = t->kind == Type::Kind::Void;
        const bool agg = !isVoid && t->IsAggregate();
        const int res = isVoid ? -1 : ResultSlot(t);
        std::string yes = NewLabel(), no = NewLabel(), end = NewLabel();
        bool first = true;
        if (NamesInTest(*e.kids[0])) {
            CondBranch(*e.kids[0], yes, no, first);
        } else {
            Operand c = Value(*e.kids[0]);
            Branch(c, yes, no);
        }
        StartBlock(yes);
        if (isVoid) {
            const std::size_t mark = owned_.size();
            Value(*e.kids[1]);
            CleanTo(mark, true);
        } else {
            BranchInto(*e.kids[1], res, agg, t);
        }
        Jump(end);
        StartBlock(no);
        if (!isVoid) BranchInto(*e.kids[2], res, agg, t);
        Jump(end);
        StartBlock(end);
        return isVoid ? I(0) : R(res);
    }

    // match (v) { pattern => value ... } (X6): the arms as the statement tests them, each writing the result.
    Operand MatchValue(const Expr& e) {
        const Type* t = e.ty;
        const bool agg = t->IsAggregate();
        const int res = ResultSlot(t);
        const Expr& subj = *e.kids[0];
        const Type* st = subj.ty;
        Operand v = Value(subj);
        if (RefersToStorage(subj)) LendForStatement(subj);  // its names point into the place (design note 38)
        if (!st->IsAggregate()) v = R(Mov(v, 8, false));
        std::string end = NewLabel();
        if (!st->IsAggregate() && DispatchArms(e, v, st, res, agg, t, end)) {
            StartBlock(end);
            return R(res);
        }
        for (std::size_t i = 0; i < e.stmt->arms.size(); ++i) {
            const MatchArm& arm = e.stmt->arms[i];
            std::string next = NewLabel();
            pos_ = SrcPos{F.file, arm.line, arm.col};
            TestPattern(arm.pattern, v, st, next);
            if (arm.guard) {
                std::string body = NewLabel();
                std::size_t g = owned_.size();
                Operand c = Value(*arm.guard);
                CleanTo(g, true);
                Branch(c, body, next);
                StartBlock(body);
            }
            BranchInto(*e.kids[i + 1], res, agg, t);
            Jump(end);
            StartBlock(next);
        }
        Jump(end);  // never taken: the checker proved some arm fits every value
        StartBlock(end);
        return R(res);
    }

    // A `match` value whose arms are literals (of a number, a char or a plain enum's cases), with at most a last `_`
    // and no `if`: the arms are found as `switch` finds its cases (a jump table or a search), not tested one by one.
    bool DispatchArms(const Expr& e, Operand v, const Type* st, int res, bool agg, const Type* t, const std::string& end) {
        const auto& arms = e.stmt->arms;
        std::vector<std::pair<std::uint64_t, std::string>> written;
        std::vector<std::string> labels;
        std::string deflt;
        for (std::size_t i = 0; i < arms.size(); ++i) {
            const MatchArm& arm = arms[i];
            labels.push_back(NewLabel());
            if (arm.guard) return false;
            const Pattern& p = arm.pattern;
            if (p.kind == Pattern::Kind::Literal && p.literal->isConst) {
                written.emplace_back(static_cast<std::uint64_t>(Norm(p.literal->value, st)), labels[i]);
            } else if (p.kind == Pattern::Kind::Variant && st->IsPlainEnum() && p.subs.empty()) {
                const EnumInfo& en = P.enums[static_cast<std::size_t>(st->enumId)];
                written.emplace_back(static_cast<std::uint64_t>(Norm(en.variants[static_cast<std::size_t>(p.variant)].value, st)),
                                     labels[i]);
            } else if (p.kind == Pattern::Kind::Wild && i + 1 == arms.size()) {
                deflt = labels[i];
            } else {
                return false;
            }
        }
        if (deflt.empty()) deflt = labels.back();  // the checker proved the cases cover every value
        Dispatch(Mov(v, 8, false), written, deflt);
        for (std::size_t i = 0; i < arms.size(); ++i) {
            StartBlock(labels[i]);
            pos_ = SrcPos{F.file, arms[i].line, arms[i].col};
            BranchInto(*e.kids[i + 1], res, agg, t);
            Jump(end);
        }
        return true;
    }

    // a ?? b (X13): the value inside a when it holds one (it moves out), else b.
    Operand CoalesceValue(const Expr& e) {
        const Type* t = e.ty;
        const Type* opt = e.kids[0]->ty;
        const bool whole = t == opt;  // b is a T?: the result is a's T? or b
        const bool agg = t->IsAggregate();
        const int res = ResultSlot(t);
        Operand a = Value(*e.kids[0]);
        OptLayout l = OptionalLayout(opt);
        std::string has = NewLabel(), none = NewLabel(), end = NewLabel();
        Operand tag = R(Load(a, l.en->tagType->size, Unsigned(l.en->tagType)));
        Branch(R(Bin(Op::Ceq, tag, I(Norm(l.has->value, l.en->tagType)))), has, none);
        StartBlock(has);
        if (whole) {
            Copy(R(res), a, opt);
        } else {
            const FieldInfo& f = l.has->fields[0];
            if (agg) Copy(R(res), Plus(a, f.offset), t);
            else MovTo(res, R(Load(Plus(a, f.offset), Width(t), Unsigned(t))));
        }
        Jump(end);
        StartBlock(none);
        BranchInto(*e.kids[1], res, agg, t);
        Jump(end);
        StartBlock(end);
        return R(res);
    }

    // v with { f = x } (X3): a copy of v (its value moved in when it needs cleanup), then each named field's old value
    // is cleaned up and the new one put in its place.
    Operand WithValue(const Expr& e) {
        const Type* t = e.ty;
        const StructInfo& si = P.structs[static_cast<std::size_t>(t->structId)];
        int tmp = Local(t->size);
        Copy(R(tmp), Value(*e.kids[0]), t);
        const std::size_t flying = inflight_.size();
        InFlight(R(tmp), 0, t);  // an error in a new field's value lets the copy go
        for (std::size_t i = 0; i < e.fieldNames.size(); ++i)
            for (const FieldInfo& fi : si.fields) {
                if (fi.name != e.fieldNames[i]) continue;
                Operand v = Value(*e.kids[i + 1]);
                DropAt(Plus(R(tmp), fi.offset), fi.type);
                StoreValue(Plus(R(tmp), fi.offset), v, fi.type);
            }
        inflight_.resize(flying);
        return R(tmp);
    }

    // $".." as a value (round E5, X7): the hidden string variable the checker made starts empty (all zeros, okay.text's
    // string is @zeroable), the appends of e.stmt fill it, and it is the result (a new value, like a call's).
    Operand InterpValue(const Expr& e) {
        const std::size_t v = static_cast<std::size_t>(e.var);
        const Type* t = F.vars[v].type;
        AllocVar(v);
        ZeroFill(R(varReg_[v]), t);
        const std::size_t flying = inflight_.size();
        InFlight(R(varReg_[v]), 0, t);  // an error in a hole lets the half-made string go
        Statement(*e.stmt);
        inflight_.resize(flying);
        return R(varReg_[v]);
    }

    // A query's value (round E6, X9): its hidden variable starts as zeros (0, false, None, an empty List, Map or string),
    // the query's loop sets it, and it is the result (a new value, like a call's).
    Operand QueryValue(const Expr& e) {
        const std::size_t v = static_cast<std::size_t>(e.var);
        const Type* t = F.vars[v].type;
        AllocVar(v);
        if (t->IsAggregate()) ZeroFill(R(varReg_[v]), t);
        else SetVar(v, I(0));
        Statement(*e.stmt);
        if (t->IsAggregate() || !varMem_[v]) return R(varReg_[v]);
        return R(Load(R(varReg_[v]), Width(t), Unsigned(t)));
    }

    // `throw E.Case`, or `return v` / `break` / `continue` after `catch` (X6, X14): the statement, then a block no
    // path reaches (what is written after it there is never run). Values half made around it are cleaned up first.
    Operand LeaveValue(const Expr& e) {
        if (e.stmt->kind != StmtKind::Throw)  // SendError does this for `throw`
            for (std::size_t i = inflight_.size(); i-- > 0;)
                DropAt(Plus(inflight_[i].base, inflight_[i].offset), inflight_[i].type);
        StatementInner(*e.stmt, owned_.size());
        StartBlock(NewLabel());
        if (e.ty && e.ty->kind != Type::Kind::Void && e.ty->IsAggregate()) return R(Local(e.ty->size));
        return I(0);
    }

    // a[lo..hi]: a new slice of the same memory, after checking hi <= length and lo <= hi.
    Operand SliceValue(const Expr& e) {
        const Expr& b = *e.kids[0];
        const Type* bt = b.ty;
        Operand coll = Value(b);
        Operand ptr = coll, len = I(bt->count);
        if (bt->kind == Type::Kind::Ptr) {  // round E6 (X22): `p[a..b]` in unsafe code, unchecked
            Operand lo = Value(*e.kids[1]);
            Operand hi = Value(*e.kids[2]);
            int tmp = Local(16);
            Store(R(tmp), R(Bin(Op::Add, coll, Scaled(lo, bt->elem->size))), 8);
            Store(Plus(R(tmp), 8), R(Bin(Op::Sub, hi, lo)), 8);
            return R(tmp);
        }
        if (bt->kind == Type::Kind::Slice || bt->kind == Type::Kind::Str) {
            ptr = R(Load(coll, 8, true));
            len = R(Load(Plus(coll, 8), 8, true));
        }
        Operand lo = e.kids[1] ? Value(*e.kids[1]) : I(0);
        Operand hi = e.kids[2] ? Value(*e.kids[2]) : len;
        pos_ = SrcPos{F.file, e.line, e.col};
        int flags = (!e.kids[1] || Unsigned(e.kids[1]->ty) ? 16 : 0) | (!e.kids[2] || Unsigned(e.kids[2]->ty) ? 32 : 0);
        if (e.kids[2] && !(IsImm(hi) && IsImm(len) && hi.imm <= len.imm))
            PanicIf(R(Bin(Op::Cgt, hi, len, true)), 2 | flags, "slice range out of bounds", lo, hi, len);
        if (e.kids[1] && !(IsImm(lo) && lo.imm == 0))
            PanicIf(R(Bin(Op::Cgt, lo, hi, true)), 2 | flags, "slice range out of bounds", lo, hi, len);
        if (bt->kind == Type::Kind::Str) {
            // A str is UTF-8: both ends must be on the start of a character (not in the middle of one).
            for (int end = 0; end < 2; ++end) {
                Operand at = end == 0 ? lo : hi;
                if (IsImm(at) && at.imm == 0) continue;
                if (end == 0 && !e.kids[1]) continue;
                std::string inside = NewLabel(), done = NewLabel();
                Branch(R(Bin(Op::Clt, at, len, true)), inside, done);
                StartBlock(inside);
                int byte = Load(R(Bin(Op::Add, ptr, at)), 1, true);
                PanicIf(R(Bin(Op::Ceq, R(Bin(Op::And, R(byte), I(192))), I(128))), 2 | flags,
                        "string slice not on a character boundary", lo, hi, len);
                Jump(done);
                StartBlock(done);
            }
        }
        int tmp = Local(16);
        Store(R(tmp), R(Bin(Op::Add, ptr, bt->kind == Type::Kind::Str ? lo : Scaled(lo, bt->elem->size))), 8);
        Store(Plus(R(tmp), 8), R(Bin(Op::Sub, hi, lo)), 8);
        return R(tmp);
    }

    // Where an lvalue (or an aggregate value) is in memory.
    Operand Address(const Expr& e) {
        pos_ = SrcPos{F.file, e.line, e.col};
        switch (e.kind) {
        case ExprKind::Name:
            if (e.global >= 0 && P.globals[static_cast<std::size_t>(e.global)].tlsOffset >= 0) {
                // a `threadlocal` variable: in an object its own thread-local item (design note 96), else in this
                // thread's block, after its header (design note 30)
                const GlobalInfo& g = P.globals[static_cast<std::size_t>(e.global)];
                if (opt_.objectFile) return R(SymAddr(g.symbol, true));
                return Plus(ThreadPointer(), kThreadHeader + g.tlsOffset);
            }
            if (e.global >= 0) {
                const GlobalInfo& g = P.globals[static_cast<std::size_t>(e.global)];
                if (g.mapped) return R(Load(R(SymAddr(g.symbol)), 8, true));  // its memory, mapped by main (note 55)
                return R(SymAddr(g.symbol));
            }
            if (byValReg_[static_cast<std::size_t>(e.var)] >= 0) return ParamWord(static_cast<std::size_t>(e.var));
            return R(varReg_[static_cast<std::size_t>(e.var)]);
        case ExprKind::Field: {
            const Expr& base = *e.kids[0];
            if (base.ty && base.ty->isClass) {  // a field of the object the reference refers to (design note 38)
                Operand obj = ObjectOf(base, true);
                objOf_[&e] = obj;
                return Plus(obj, e.fieldOffset);
            }
            Operand b = base.kind == ExprKind::Name || base.kind == ExprKind::Field || base.kind == ExprKind::Index ||
                                (base.kind == ExprKind::Unary && base.op == "*")
                            ? Address(base)
                            : Value(base);
            return Plus(b, e.fieldOffset);
        }
        case ExprKind::Index: {
            const Expr& base = *e.kids[0];
            const Type* bt = base.ty;
            Operand p = Value(base);
            Operand i = Value(*e.kids[1]);
            pos_ = SrcPos{F.file, e.line, e.col};
            if (bt->kind == Type::Kind::Array) {
                BoundsCheck(i, I(bt->count), e.kids[1]->ty);
            } else if (bt->kind == Type::Kind::Slice || bt->kind == Type::Kind::Str) {
                Operand len = R(Load(Plus(p, 8), 8, true));
                p = R(Load(p, 8, true));
                BoundsCheck(i, len, e.kids[1]->ty);
            }  // a pointer (unsafe): unchecked
            return R(Bin(Op::Add, p, Scaled(i, e.ty->size)));
        }
        case ExprKind::Unary:
            if (e.op == "*") return Value(*e.kids[0]);
            return Value(e);
        case ExprKind::Call:
            if (e.refPlace) return Call(e);  // the place the call lends
            return Value(e);
        default: return Value(e);  // an aggregate value: its temporary
        }
    }

    Operand Binary(const Expr& e) {
        const Expr& l = *e.kids[0];
        const Expr& r = *e.kids[1];
        const std::string& op = e.op;
        if (e.builtin == kVecOp) return VecCall(e);
        if (e.builtin == kPtrDiff) {
            // `q - p` (design note 116.6): the bytes between them over the element's size (a signed division: the
            // optimizer makes it a shift for a power of two; the bytes are a whole number of elements)
            Operand a = Value(l);
            Operand b = Value(r);
            pos_ = SrcPos{F.file, e.line, e.col};
            const int size = l.ty->elem->size;
            int bytes = Bin(Op::Sub, a, b);
            return size == 1 ? R(bytes) : R(Bin(Op::Div, R(bytes), I(size)));
        }
        if (op == "&&" || op == "||") {
            int res = NewReg();
            Operand a = Value(l);
            std::string right = NewLabel(), shortcut = NewLabel(), end = NewLabel();
            if (op == "&&") Branch(a, right, shortcut);
            else Branch(a, shortcut, right);
            StartBlock(right);
            std::size_t mark = owned_.size();
            MovTo(res, Value(r));
            CleanTo(mark, true);  // only this path made them
            Jump(end);
            StartBlock(shortcut);
            MovTo(res, I(op == "&&" ? 0 : 1));
            Jump(end);
            StartBlock(end);
            return R(res);
        }
        static const std::map<std::string, Op> cmp = {{"==", Op::Ceq}, {"!=", Op::Cne}, {"<", Op::Clt},
                                                     {"<=", Op::Cle}, {">", Op::Cgt},  {">=", Op::Cge}};
        auto c = cmp.find(op);
        if (e.builtin == kClassSame) {  // the same object (design note 38)
            Operand a = R(Load(Value(l), 8, true));
            Operand b = R(Load(Value(r), 8, true));
            return R(Bin(op == "==" ? Op::Ceq : Op::Cne, a, b, true));
        }
        if (e.builtin == kStrEq) {
            Operand a = Value(l);
            Operand b = Value(r);
            pos_ = SrcPos{F.file, e.line, e.col};
            Inst in;
            in.op = Op::Call;
            in.func = P.funcs[static_cast<std::size_t>(P.preludeFn.at("StrEq"))].symbol;
            in.args.push_back(a);
            in.args.push_back(b);
            in.dst = NewReg();
            int same = Emit(in).dst;
            return op == "==" ? R(same) : R(Bin(Op::Xor, R(same), I(1)));
        }
        if (e.builtin == kStrCompare) {  // `<` `<=` `>` `>=` on text (round E2): okay.core's StrCompare, then with 0
            Operand order = CompareValues(l, r, e.line, e.col);
            return R(Bin(c->second, order, I(0)));
        }
        if (c != cmp.end()) {
            Operand a = Value(l);
            Operand b = Value(r);
            if (EffectiveType(l)->IsFloat()) return FCompare(c->second, a, b, EffectiveType(l)->size);
            return R(Bin(c->second, a, b, Unsigned(l.ty)));
        }
        Operand a = Value(l);
        Operand b = Value(r);
        return Arith(op, a, b, e.ty, e.line, e.col);
    }

    // ---- SIMD vectors (design note 61). A vector value is, like an array, the address of its 16 bytes; an operation
    // reads its operands with one vector load each, works in vector registers (OkayCodegen's Op::Vec) and writes its
    // result to a new 16-byte slot. opt/promote.cpp keeps such slots in vector registers, so a chain of operations
    // stays in registers.
    static void VecShape(Inst& in, const Type* t) {
        in.extra = t->elem->size;
        in.fp = t->elem->IsFloat();
        in.uns = !in.fp && !t->elem->isSigned;
    }
    int VecInst(Inst::VecOp op, const Type* t, Operand a, Operand b = Operand::none()) {
        Inst in;
        in.op = Op::Vec;
        in.vop = op;
        VecShape(in, t);
        in.dst = NewReg();
        in.a = a;
        in.b = b;
        return Emit(in).dst;
    }
    int VecLoad(Operand addr, const Type* t) { return VecInst(Inst::VecOp::Load, t, addr); }
    void VecStore(Operand addr, int v, const Type* t) {
        Inst in;
        in.op = Op::Vec;
        in.vop = Inst::VecOp::Store;
        VecShape(in, t);
        in.a = addr;
        in.b = R(v);
        Emit(in);
    }
    Operand VecResult(int v, const Type* t) {
        int tmp = Local(16);
        VecStore(R(tmp), v, t);
        return R(tmp);
    }
    int VecOperand(const Expr& e) { return VecLoad(Value(e), e.ty); }
    // The first lane's address and the lanes' bound for T.Load and v.Store: an array or a slice, checked so that lanes
    // i to i + n - 1 are inside it.
    Operand VecPlace(const Expr& call, const Expr& mem, const Expr& ix, const Type* t, bool write) {
        const Type* mt = mem.ty;
        Operand base = mt->kind == Type::Kind::Array && write && RefersToStorage(mem) ? Address(mem) : Value(mem);
        Operand len = I(mt->count);
        if (mt->kind == Type::Kind::Slice) {
            len = R(Load(Plus(base, 8), 8, true));
            base = R(Load(base, 8, true));
        }
        Operand i = Value(ix);
        pos_ = SrcPos{F.file, call.line, call.col};
        const long long n = t->count;
        if (!(IsImm(i) && IsImm(len) && i.imm >= 0 && i.imm + n <= len.imm)) {
            // bad when the bound is below n, or i is above bound - n (unsigned: a negative i is above it too)
            int shortLen = Bin(Op::Clt, len, I(n), true);
            int past = Bin(Op::Cgt, i, R(Bin(Op::Sub, len, I(n))), true);
            PanicIf(R(Bin(Op::Or, R(shortLen), R(past))), 1 | (Unsigned(ix.ty) ? 16 : 0), "vector lanes out of bounds", i, len);
        }
        return R(Bin(Op::Add, base, Scaled(i, t->elem->size)));
    }
    static Inst::VecOp VecOpOf(int code) {
        using V = Inst::VecOp;
        switch (code) {
        case kVAdd: return V::Add;
        case kVSub: return V::Sub;
        case kVMul: return V::Mul;
        case kVDiv: return V::Div;
        case kVAnd: return V::And;
        case kVOr: return V::Or;
        case kVXor: return V::Xor;
        case kVAndNot: return V::AndNot;
        case kVNot: return V::Not;
        case kVNeg: return V::Neg;
        case kVAbs: return V::Abs;
        case kVSqrt: return V::Sqrt;
        case kVMin: return V::Min;
        case kVMax: return V::Max;
        case kVEq: return V::Eq;
        case kVNe: return V::Ne;
        case kVLt: return V::Lt;
        case kVLe: return V::Le;
        case kVGt: return V::Gt;
        case kVGe: return V::Ge;
        case kVShl: return V::Shl;
        case kVShr: return V::Shr;
        case kVShuffle: return V::Shuffle;
        case kVSum: return V::Sum;
        case kVAny: return V::Any;
        case kVAll: return V::All;
        case kVToFloat: return V::ToFloat;
        default: return V::ToInt;
        }
    }
    // kVecMake, kVecLoad, kVecStore, kVecFromBits and kVecOp (an operator or a method).
    Operand VecCall(const Expr& e) {
        using V = Inst::VecOp;
        const Type* t = e.made;
        if (e.builtin == kVecMake) {
            const std::size_t n = e.kids.size() - 1;
            std::vector<Operand> lanes;
            for (std::size_t i = 1; i <= n; ++i) lanes.push_back(Value(*e.kids[i]));
            pos_ = SrcPos{F.file, e.line, e.col};
            if (n == 0) return VecResult(VecInst(V::Zero, t, Operand::none()), t);
            if (n == 1) return VecResult(VecInst(V::Splat, t, lanes[0]), t);
            Inst in;
            in.op = Op::Vec;
            in.vop = V::Lanes;
            VecShape(in, t);
            in.dst = NewReg();
            in.args = lanes;
            return VecResult(Emit(in).dst, t);
        }
        if (e.builtin == kVecLoad) {
            Operand at = VecPlace(e, *e.kids[1], *e.kids[2], t, false);
            return VecResult(VecLoad(at, t), t);
        }
        if (e.builtin == kVecFromBits) return Value(*e.kids[1]);  // the same 16 bytes
        const Expr* recv = e.kind == ExprKind::Call ? e.kids[0]->kids[0].get() : e.kids[0].get();
        const Type* rt = recv->ty;
        if (e.builtin == kVecStore) {
            int v = VecOperand(*recv);
            Operand at = VecPlace(e, *e.kids[1], *e.kids[2], rt, true);
            VecStore(at, v, rt);
            return I(0);
        }
        // kVecOp: the receiver (or left side), then the other operands
        const int a = VecOperand(*recv);
        pos_ = SrcPos{F.file, e.line, e.col};
        switch (e.vecOp) {
        case kVSame: case kVDiffer: {
            int b = VecOperand(*e.kids[1]);
            int m = VecInst(e.vecOp == kVSame ? V::Eq : V::Ne, rt, R(a), R(b));
            return R(VecInst(e.vecOp == kVSame ? V::All : V::Any, VecMaskType(rt), R(m)));
        }
        case kVSelect: {  // (a & mask) | (b & ~mask), on the lanes as bits
            const Type* vt = e.made;
            int x = VecOperand(*e.kids[1]);
            int y = VecOperand(*e.kids[2]);
            int keep = VecInst(V::And, rt, R(x), R(a));
            int rest = VecInst(V::AndNot, rt, R(y), R(a));
            return VecResult(VecInst(V::Or, rt, R(keep), R(rest)), vt);
        }
        case kVShl: case kVShr: {
            Operand count = Value(*e.kids[1]);
            pos_ = SrcPos{F.file, e.line, e.col};
            const int bits = rt->elem->size * 8;
            if (!IsImm(count))
                PanicIf(R(Bin(Op::Cge, count, I(bits), true)), 0,
                        "shift count past the width of the " + rt->elem->name + " lanes of " + rt->name, count);
            return VecResult(VecInst(VecOpOf(e.vecOp), rt, R(a), count), rt);
        }
        case kVShuffle: {
            Inst in;
            in.op = Op::Vec;
            in.vop = V::Shuffle;
            VecShape(in, rt);
            in.dst = NewReg();
            in.a = R(a);
            if (e.kids.size() > static_cast<std::size_t>(1 + rt->count)) in.b = R(VecOperand(*e.kids[1]));  // ShuffleWith
            in.pick = e.vecPick;
            return VecResult(Emit(in).dst, rt);
        }
        case kVSum: case kVAny: case kVAll:
            return R(VecInst(VecOpOf(e.vecOp), rt, R(a)));
        case kVNot: case kVNeg: case kVAbs: case kVSqrt:
            return VecResult(VecInst(VecOpOf(e.vecOp), rt, R(a)), rt);
        case kVToFloat: case kVToInt:
            return VecResult(VecInst(VecOpOf(e.vecOp), rt, R(a)), e.ty);
        default: {  // two vectors: arithmetic, logic, Min, Max and the compares (a mask)
            int b = VecOperand(*e.kids[1]);
            pos_ = SrcPos{F.file, e.line, e.col};
            return VecResult(VecInst(VecOpOf(e.vecOp), rt, R(a), R(b)), e.ty);
        }
        }
    }
    // The signed integer vector of t's lane width (a compare's mask), as the checker names it.
    const Type* VecMaskType(const Type* t) { return VecLanesOf(t->elem->size); }
    // A vector of signed integer lanes of w bytes. Only its shape is read (VecShape), so one made here serves.
    static const Type* VecLanesOf(int w) {
        static Type masks[4];
        const int k = w == 1 ? 0 : w == 2 ? 1 : w == 4 ? 2 : 3;
        static Type lanes[4];
        if (!masks[k].elem) {
            lanes[k].kind = Type::Kind::Int;
            lanes[k].size = w;
            lanes[k].isSigned = true;
            masks[k].kind = Type::Kind::Array;
            masks[k].simd = true;
            masks[k].size = 16;
            masks[k].count = 16 / w;
            masks[k].elem = &lanes[k];
        }
        return &masks[k];
    }
    // A whole vector's 16 bytes, for copies and zero fills: lanes of 4 bytes (the bits are the same for any lanes).
    const Type* VecPart() { return VecLanesOf(4); }
    // `v[k]` with a constant k: one lane of the vector (Extract), so the vector can stay in a register.
    Operand VecLane(const Expr& e) {
        const Expr& base = *e.kids[0];
        int v = VecOperand(base);
        Inst in;
        in.op = Op::Vec;
        in.vop = Inst::VecOp::Extract;
        VecShape(in, base.ty);
        in.dst = NewReg();
        in.a = R(v);
        in.lane = static_cast<int>(e.kids[1]->value);
        return R(Emit(in).dst);
    }
    // Below 0, 0 or above 0 as a is below, equal to or above b (round E2: `x.Compare(y)` on a number, a char or
    // text, and text's `<`): text through okay.core's StrCompare, numbers as (a > b) - (a < b), so a NaN gives 0.
    Operand CompareValues(const Expr& l, const Expr& r, int line, int col) {
        Operand a = Value(l);
        Operand b = Value(r);
        const Type* t = EffectiveType(l);
        pos_ = SrcPos{F.file, line, col};
        if (t->kind == Type::Kind::Str) {
            Inst in;
            in.op = Op::Call;
            in.func = P.funcs[static_cast<std::size_t>(P.preludeFn.at("StrCompare"))].symbol;
            in.args.push_back(a);
            in.args.push_back(b);
            in.dst = NewReg();
            return R(Emit(in).dst);
        }
        if (t->IsFloat()) return R(Bin(Op::Sub, FCompare(Op::Cgt, a, b, t->size), FCompare(Op::Clt, a, b, t->size)));
        return R(Bin(Op::Sub, R(Bin(Op::Cgt, a, b, Unsigned(t))), R(Bin(Op::Clt, a, b, Unsigned(t)))));
    }

    static bool RefersToStorage(const Expr& e) {
        return e.kind == ExprKind::Name || e.kind == ExprKind::Field || e.kind == ExprKind::Index ||
               (e.kind == ExprKind::Unary && e.op == "*");
    }

    Operand Call(const Expr& e) {
        if (e.builtin >= kVecMake && e.builtin <= kVecFromBits) return VecCall(e);
        if (e.builtin == kEnumMake) return MakeEnum(e, e.ty, e.variant, 1);
        if (e.builtin >= kSyscall0 && e.builtin <= kSyscall0 + 6) {
            // Linux x86-64: the number as written. The other targets (Target.hpp; the checker made sure the number is
            // a known constant): linux-arm64's number for the same call, or windows-x64's function for it, which
            // takes the arguments without the number (missing ones are 0).
            Inst in;
            in.op = Op::Call;
            in.func = "syscall";
            std::size_t first = 1;
            const OsCall* oc = opt_.target == Target::LinuxX64 ? nullptr : FindOsCall(static_cast<long long>(e.kids[1]->value));
            if (oc && opt_.target == Target::LinuxArm64) {
                in.args.push_back(I(oc->arm64));
                first = 2;
            } else if (oc && opt_.target == Target::WindowsX64) {
                in.func = oc->windows;
                first = 2;
            }
            for (std::size_t i = first; i < e.kids.size(); ++i) in.args.push_back(Value(*e.kids[i]));
            if (oc && opt_.target == Target::WindowsX64)
                while (in.args.size() < static_cast<std::size_t>(oc->args)) in.args.push_back(I(0));
            in.dst = NewReg();
            pos_ = SrcPos{F.file, e.line, e.col};
            return R(Emit(in).dst);
        }
        if ((e.builtin >= kAtomicLoad && e.builtin <= kTlsSize) || e.builtin == kThreadsUsed) return ThreadBuiltin(e);
        if (e.builtin == kSpawn) return SpawnCall(e);
        if (e.builtin == kAsyncCall) return AsyncCall(e);
        if (e.builtin == kFramePointer) {
            Inst in;
            in.op = Op::LeaFrame;
            in.dst = NewReg();
            in.a = I(0);
            pos_ = SrcPos{F.file, e.line, e.col};
            return R(Emit(in).dst);
        }
        if (e.builtin == kProcessArgs) {
            if (opt_.objectFile) return I(0);  // an object has no main of ours: okay.os's Args() is then empty
            return R(SymAddr(kArgsGlobal));
        }
        if (e.builtin == kTraceTable) {
            // no trace table in an object (core.okay's PanicSite checks), nor yet in a wasm32 module (the failed check's
            // own position is printed; the browser's own stack trace names the functions, from the module's name section)
            if (opt_.objectFile || opt_.target == Target::Wasm32) return I(0);
            return R(SymAddr(okaycodegen::kTraceGlobal));
        }
        if (e.builtin >= kAddOverflows && e.builtin <= kDivOverflows) return IntOverflows(e);
        if (e.builtin >= kCountOnes && e.builtin <= kSwapBytes) return BitFunction(e);
        if (e.builtin == kMathSqrt || e.builtin == kMathFloor) {
            Operand v = Value(*e.kids[1]);
            const int w = e.kids[1]->ty->size;
            pos_ = SrcPos{F.file, e.line, e.col};
            if (e.builtin == kMathFloor) return Floor(v, w);
            Inst in;
            in.op = Op::Sqrt;
            in.fp = true;
            in.extra = w;
            in.dst = NewReg();
            in.a = v;
            return R(Emit(in).dst);
        }
        if (e.builtin == kStrFind || e.builtin == kStrStarts || e.builtin == kStrEnds) {
            Operand s = Value(*e.kids[0]->kids[0]);
            Operand needle = Value(*e.kids[1]);
            pos_ = SrcPos{F.file, e.line, e.col};
            Inst in;
            in.op = Op::Call;
            const char* helper = e.builtin == kStrFind ? "StrFind" : e.builtin == kStrStarts ? "StrStarts" : "StrEnds";
            in.func = P.funcs[static_cast<std::size_t>(P.preludeFn.at(helper))].symbol;
            in.args.push_back(s);
            in.args.push_back(needle);
            in.dst = NewReg();
            return R(Emit(in).dst);
        }
        if (e.builtin == kValueCompare) return CompareValues(*e.kids[0]->kids[0], *e.kids[1], e.line, e.col);
        if (e.builtin == kStrLength || e.builtin == kStrData) {
            Operand s = Value(*e.kids[0]->kids[0]);
            return R(Load(Plus(s, e.builtin == kStrLength ? 8 : 0), 8, true));
        }
        if (e.builtin == kCleanupAt) {
            DropAt(Value(*e.kids[1]), e.made);
            return I(0);
        }
        if (e.builtin == kCleanupAndFree) {
            CleanupAndFree(Value(*e.kids[1]), Value(*e.kids[2]), e.made);
            return I(0);
        }
        if (e.builtin == kPanic) {
            if (e.kids[1]->kind == ExprKind::Str) {
                pos_ = SrcPos{F.file, e.line, e.col};
                PanicIf(I(1), 0, e.kids[1]->text);
                return I(0);
            }
            // a message worked out while running (design note 211): okay.core's PanicSite writes the text at a, b
            // (its address and length) after the site's empty message (shape 7)
            Operand s = Value(*e.kids[1]);
            Operand at = R(Load(s, 8, true)), length = R(Load(Plus(s, 8), 8, true));
            pos_ = SrcPos{F.file, e.line, e.col};
            PanicIf(I(1), 7, "", at, length);
            return I(0);
        }
        if (e.builtin == kCheckIndex) {
            Operand i = Value(*e.kids[1]);
            Operand n = Value(*e.kids[2]);
            pos_ = SrcPos{F.file, e.line, e.col};
            BoundsCheck(i, n, e.kids[1]->ty);
            return I(0);
        }
        if (e.builtin == kHash) {
            Inst in;
            in.op = Op::Call;
            in.func = P.funcs[static_cast<std::size_t>(e.callee)].symbol;
            in.args.push_back(Value(*e.kids[1]));
            in.dst = NewReg();
            pos_ = SrcPos{F.file, e.line, e.col};
            return R(Emit(in).dst);
        }
        int made = -1;
        if (e.builtin == kMake && e.made->isClass) {  // a new object (design note 38); Init gets it as `this`
            Operand obj = MakeObject(e.made);
            int slot = Local(8);
            Store(R(slot), obj, 8);
            if (e.callee >= 0) {
                const FuncInfo& g = P.funcs[static_cast<std::size_t>(e.callee)];
                inflight_.push_back(Inflight{R(slot), 0, e.made});  // an error in an argument lets it go
                const std::size_t flying = inflight_.size() - 1;
                Inst in;
                in.op = Op::Call;
                in.func = g.symbol;
                CallWith(e, in, g.params, g.modes, g.result, false, -1, false, nullptr, &obj);
                inflight_.resize(flying);
                CheckFieldsSet(obj, ClassOf(e.made));
            }
            return R(slot);
        }
        if (e.builtin == kMake) {  // `T()`: zeros; `T(args)`: zeros, then Init(ref this, args)
            made = Local(e.made->size);
            ZeroFill(R(made), e.made);
            InitDefaults(R(made), e.made);
            if (e.callee < 0) return R(made);
        }
        if (e.builtin == kIfaceCall) {  // through the vtable: the method's code, with the struct's address as `this`
            Operand box = BoxOf(*e.kids[0]->kids[0]);
            LendOf(*e.kids[0]->kids[0], false, preLends_);
            Operand data = R(Load(box, 8, true));
            int vt = Load(Plus(box, 8), 8, true);
            Inst in;
            in.op = Op::Call;
            in.a = R(Load(Plus(R(vt), 24 + 8 * e.variant), 8, true));
            const FuncInfo& g = P.ifaces[static_cast<std::size_t>(e.made->ifaceId)].methods[static_cast<std::size_t>(e.variant)];
            return CallWith(e, in, g.params, g.modes, g.result, false, -1, false, nullptr, &data, g.error);
        }
        if (e.builtin == kCallCValue) {  // through a C function pointer (design note 41): the C convention
            Operand target = Value(*e.kids[0]);
            const Type* ft = e.kids[0]->ty;
            FuncInfo sig;
            sig.cAbi = true;
            sig.params = ft->fparams;
            sig.result = ft->fresult;
            return CallC(e, sig, &target);
        }
        if (e.builtin == kCallValue) {  // through a function value: its code, with its env after the arguments
            Operand fv = Value(*e.kids[0]);
            if (RefersToStorage(*e.kids[0])) LendOf(*e.kids[0], false, preLends_);
            Inst in;
            in.op = Op::Call;
            const Type* ft = e.kids[0]->ty;
            if (ft->lambdaFn >= 0) {  // round E6 (X12): a lambda's own type: a direct call, which the optimizer can inline
                in.func = P.funcs[static_cast<std::size_t>(ft->lambdaFn)].symbol;
                std::vector<ParamMode> modes(ft->fparams.size(), ParamMode::Read);
                if (!ft->fnEnv) return CallWith(e, in, ft->fparams, modes, ft->fresult, false, -1, false, nullptr, nullptr, ft->ferror);
                Operand env = R(Load(Plus(fv, 8), 8, true));
                return CallWith(e, in, ft->fparams, modes, ft->fresult, false, -1, false, &env, nullptr, ft->ferror);
            }
            in.a = R(Load(fv, 8, true));
            Operand env = R(Load(Plus(fv, 8), 8, true));
            std::vector<ParamMode> modes(ft->fparams.size(), ParamMode::Read);
            return CallWith(e, in, ft->fparams, modes, ft->fresult, false, -1, false, &env, nullptr, ft->ferror);
        }
        const FuncInfo& g = P.funcs[static_cast<std::size_t>(e.callee)];
        if (g.cAbi) return CallC(e, g);
        Inst in;
        in.op = Op::Call;
        in.func = g.symbol;
        Operand r = CallWith(e, in, g.params, g.modes, g.result, g.refResult, made, g.methodOf >= 0, nullptr, nullptr, g.error);
        if (made >= 0 && e.made->kind == Type::Kind::Struct) CheckFieldsSet(R(made), ClassOf(e.made));
        return r;
    }
    // The arguments and result of a call in this program's own convention (in: the call, its target set). `made`: the
    // new value `T(args)` makes (its Init's `this`); `method`: kids[0] is `recv.Method`; `env`: a closure's env, the
    // last integer argument.
    Operand CallWith(const Expr& e, Inst& in, const std::vector<const Type*>& params, const std::vector<ParamMode>& modes,
                     const Type* res, bool refResult, int made, bool method, const Operand* env,
                     const Operand* self = nullptr, const Type* err = nullptr) {
        struct Sig {
            const std::vector<const Type*>& params;
            const std::vector<ParamMode>& modes;
            const Type* result;
            bool refResult;
            bool isMethod;
        } g{params, modes, res, refResult, method};
        const std::size_t flying = inflight_.size();
        int result = -1;
        const bool hiddenFloat = HiddenFloat(g.result, err) && !g.refResult;  // design note 35
        bool aggregate = (g.result->IsAggregate() || hiddenFloat) && !g.refResult;  // a `ref` result comes back as an address
        if (aggregate) {
            result = Local(g.result->size);
            in.args.push_back(R(result));
        }
        std::size_t first = 0;
        // design note 98: the addresses of the places a same-item check compares (kid 0: the receiver)
        std::vector<Operand> placeAt(e.sameItem.empty() ? 0 : e.kids.size(), I(0));
        std::vector<Lend> lends = std::move(preLends_);  // places inside objects this call uses (design note 38)
        preLends_.clear();
        if (self) {  // `this` given (an interface method's: the struct inside the interface value)
            in.args.push_back(*self);
            first = 1;
        } else if (made >= 0) {
            in.args.push_back(R(made));
            first = 1;
        } else if (g.isMethod && g.params[0]->isClass) {
            // a class's method: the reference itself (design note 38)
            in.args.push_back(ObjectOf(*e.kids[0]->kids[0], true));
            first = 1;
        } else if (g.isMethod) {
            // the receiver: by its address (a borrow, to read or with `ref this` to change), or a copy with `own this`
            const Expr& recv = *e.kids[0]->kids[0];
            Operand v = g.modes[0] == ParamMode::Own ? Value(recv) : Address(recv);
            if (!placeAt.empty()) placeAt[0] = v;
            if (g.modes[0] != ParamMode::Own) LendOf(recv, g.modes[0] == ParamMode::Ref, lends);
            if (IsViewType(g.params[0])) LendViews(recv, lends);
            if (g.modes[0] == ParamMode::Own && RefersToStorage(recv)) {
                int copy = Local(g.params[0]->size);
                Copy(R(copy), v, g.params[0]);
                v = R(copy);
            }
            if (g.modes[0] == ParamMode::Own) InFlight(v, 0, g.params[0]);
            in.args.push_back(v);
            first = 1;
        }
        for (std::size_t i = 1; i < e.kids.size(); ++i) {
            const Expr& arg = *e.kids[i];
            const Type* pt = g.params[first + i - 1];
            if (g.modes[first + i - 1] == ParamMode::Ref) {  // the caller's storage itself
                in.args.push_back(Address(arg));
                if (!placeAt.empty()) placeAt[i] = in.args.back();
                LendOf(arg, true, lends);
                continue;
            }
            if (ByValue(pt, g.modes[first + i - 1])) {  // a class reference lent to read: the reference itself
                in.args.push_back(ObjectOf(arg, true));
                continue;
            }
            Operand v = Value(arg);
            if (!placeAt.empty()) placeAt[i] = v;  // an aggregate: its address (before any copy)
            if (IsViewType(pt)) LendViews(arg, lends);  // UH-1: a view of a place inside an object
            if (g.modes[first + i - 1] == ParamMode::Read && pt->IsAggregate() && RefersToStorage(arg)) LendOf(arg, false, lends);
            if (g.modes[first + i - 1] == ParamMode::Own && pt->IsAggregate()) InFlight(v, 0, pt);  // moves into the call
            // A value that holds a lock (design note 22.1) is lent as itself: a copy would be a second lock.
            const bool lent = g.modes[first + i - 1] == ParamMode::Read && TypeHoldsLock(P, pt);
            if (pt->IsAggregate() && RefersToStorage(arg) && !arg.toSlice && !lent) {
                // By value: the callee gets its own copy (it is only read, but `unsafe` code could change the
                // original while the call runs).
                int copy = Local(pt->size);
                Copy(R(copy), v, pt);
                v = R(copy);
            }
            if (pt->IsFloat() && in.fpArgs.size() < 8) {  // the first 8 floats go in xmm registers
                in.fpArgs.push_back(v);
                in.fpWidths.push_back(pt->size);
            } else {
                in.args.push_back(v);
            }
        }
        int scratch = -1;  // `catch value`: the slot of an error that is not used (dropped there, design note 54)
        if (BigError(err))  // note 52; an error that becomes a `from` case (round E1) is read from a slot of its own
            in.args.push_back(R(e.tryKind == 1 && e.errFrom < 0 ? TargetSlot(err) : (scratch = Local(err->size))));
        if (env) in.args.push_back(*env);
        bool scalar = g.refResult || (!g.result->IsAggregate() && !hiddenFloat && g.result->kind != Type::Kind::Void);
        if (scalar) in.dst = NewReg();
        if (scalar && g.result->IsFloat() && !g.refResult) {
            in.fp = true;
            in.extra = g.result->size;
        }
        if (err) in.b = R(NewReg());  // the error word (design note 35)
        pos_ = SrcPos{F.file, e.line, e.col};
        for (const SameItemCheck& c : e.sameItem) {  // design note 98: two places that may be one List item
            int apart = Bin(Op::Sub, placeAt[static_cast<std::size_t>(c.a)], placeAt[static_cast<std::size_t>(c.b)]);
            PanicIf(R(Bin(Op::Ceq, R(apart), I(c.delta))), 0, kSameItemMessage);
            pos_ = SrcPos{F.file, e.line, e.col};
        }
        for (const Lend& l : lends) BusyBegin(l.obj, l.write);
        pos_ = SrcPos{F.file, e.line, e.col};
        int dst = Emit(in).dst;
        if (g.refResult) {  // the place the call lends is used in the rest of the statement: busy until it ends
            for (const Lend& l : lends) {
                refLends_[&e].push_back(owned_.size());
                owned_.push_back(Owned{l.obj, nullptr, -1, l.write ? kBusyWrite : kBusyRead});
            }
        } else {
            for (const Lend& l : lends) BusyEnd(l.obj, l.write);
        }
        inflight_.resize(flying);  // the callee owns them now
        if (err) CallFailed(e, in.b, g.result, scalar ? dst : -1, aggregate ? result : -1, scratch, err);
        if (made >= 0) return R(made);
        if (hiddenFloat) return R(Load(R(result), g.result->size, true));
        if (aggregate) return R(result);
        if (!scalar) return I(0);
        return R(dst);
    }
    // After a call that can fail (design note 35): one test of the error word and a branch. On an error, `try F(..)`
    // sends it on (SendError); `F(..) catch v` puts v where the result goes (the register dst, or the place at result).
    void CallFailed(const Expr& e, Operand word, const Type* res, int dst, int result, int scratch, const Type* err) {
        std::string bad = NewLabel(), ok = NewLabel();
        Branch(word, bad, ok);
        StartBlock(bad);
        if (e.tryKind == 1 && e.errFrom >= 0) {
            // round E1 (X14): the error becomes the case `Case(from E e)` of the error type the code passes on
            Operand ev = scratch >= 0 ? R(scratch) : ErrorValue(word, err);
            const Type* to = e.errTo;
            const EnumInfo& en = P.enums[static_cast<std::size_t>(to->enumId)];
            const VariantInfo& vi = en.variants[static_cast<std::size_t>(e.errFrom)];
            int tmp = Local(to->size);
            ZeroFill(R(tmp), to);
            Store(R(tmp), I(Norm(vi.value, en.tagType)), en.tagType->size);
            StoreValue(Plus(R(tmp), vi.fields[0].offset), ev, err);
            SendError(ErrorWord(R(tmp), to), to);
        } else if (e.tryKind == 1) {
            SendError(word, err);
        } else if (e.orElse->kind == ExprKind::Leave) {
            if (scratch >= 0) DropAt(R(scratch), err);  // the error is not used: it ends here
            Value(*e.orElse);  // `catch return v`, `catch break`, `catch continue` (round E1)
        } else {
            if (scratch >= 0) DropAt(R(scratch), err);  // the error is not used: it ends here
            Operand v = Value(*e.orElse);
            if (result >= 0) StoreValue(R(result), v, res);
            else if (dst >= 0) MovTo(dst, v);
            Jump(ok);
        }
        StartBlock(ok);
        pos_ = SrcPos{F.file, e.line, e.col};
    }
};

// The entry function of the threads that `spawn F(..)` starts (design note 30): called on the new thread's own stack
// with the thread's block as its fourth argument (rcx on x86-64: what the clone code of OkayCodegen and Windows'
// CreateThread both pass; x3 on arm64). It makes the block the thread pointer (okay.thread.ThreadEnter), calls F with
// the arguments from the payload the way FnLower::Call passes them (a hidden result address first for an aggregate
// result, aggregates by address, floats in float registers), keeps F's result at the payload's start, and ends the
// thread (okay.thread.ThreadLeave, which does not come back).
// __okay_async_new.F() (design note 73): a new task block for F, of the size its resume function needs, holding the
// resume function's address (okay.async.NewTask).
Function AsyncStarter(const Program& p, const FuncInfo& g, int frameSize) {
    using namespace okaycodegen::build;
    Function f;
    f.name = AsyncNewName(g);
    f.params = 0;
    f.localSym = true;
    Inst code = op(Op::LeaSym, 0, n(0));
    code.func = g.symbol;
    f.blocks.push_back(block("entry", {code, call(p.funcs[static_cast<std::size_t>(p.asyncFn.at("NewTask"))].symbol, 1,
                                                  {n(frameSize), v(0)}),
                                       ret(v(1))}));
    return f;
}

Function SpawnEntry(const Program& p, const FuncInfo& g, const LowerOptions& options) {
    using namespace okaycodegen::build;
    const SpawnLayout lay = LayoutSpawn(p, g);
    Function f;
    f.name = SpawnEntryName(g);
    f.params = 4;
    f.localSym = true;
    int next = 4;
    std::vector<Inst> code;
    // A Linux object's threads are the C library's (design note 96): pthread_create passes the block as the start
    // function's first argument.
    // So does a hosted program's (Program::hosted).
    const int blk = (options.objectFile || p.hosted) && options.target != Target::WindowsX64 ? 0 : 3;
    code.push_back(call(p.funcs[static_cast<std::size_t>(p.threadFn.at("ThreadEnter"))].symbol, -1, {v(blk)}));
    const int pay = next++;
    code.push_back(op(Op::Add, pay, v(blk), n(kThreadHeader + p.tlsSize)));
    auto at = [&](int off) {
        int r = next++;
        code.push_back(op(Op::Add, r, v(pay), n(off)));
        return r;
    };
    Inst c = call(g.symbol, -1, {});
    const bool aggregate = g.result->IsAggregate();
    if (aggregate) c.args.push_back(v(pay));
    for (std::size_t i = 0; i < g.params.size(); ++i) {
        const Type* t = g.params[i];
        int addr = at(lay.args[i]);
        if (t->IsAggregate()) {
            c.args.push_back(v(addr));
            continue;
        }
        int val = next++;
        Inst ld = op(Op::Load, val, v(addr));
        ld.extra = Width(t);
        ld.uns = Unsigned(t);
        code.push_back(ld);
        if (t->IsFloat() && c.fpArgs.size() < 8) {
            c.fpArgs.push_back(v(val));
            c.fpWidths.push_back(t->size);
        } else {
            c.args.push_back(v(val));
        }
    }
    const bool scalar = !aggregate && g.result->kind != Type::Kind::Void;
    if (scalar) {
        c.dst = next++;
        if (g.result->IsFloat()) {
            c.fp = true;
            c.extra = g.result->size;
        }
    }
    code.push_back(c);
    if (scalar) code.push_back(store(v(pay), v(c.dst), Width(g.result)));
    code.push_back(call(p.funcs[static_cast<std::size_t>(p.threadFn.at("ThreadLeave"))].symbol, -1, {v(blk)}));
    code.push_back(ret(n(0)));
    f.blocks.push_back(block("entry", std::move(code)));
    return f;
}

}  // namespace

std::vector<okaycodegen::x64::WindowsObjectOptions::Export> WindowsCExports(const Program& p) {
    std::vector<okaycodegen::x64::WindowsObjectOptions::Export> out;
    for (const FuncInfo& fi : p.funcs) {
        if (!fi.cAbi || fi.isExtern || !fi.checked || !OwnModule(p, fi)) continue;
        CPlan plan = PlanMsCall(fi.params, fi.result);
        okaycodegen::x64::WindowsObjectOptions::Export e;
        e.name = fi.symbol;
        e.body = okaycodegen::x64::kExportBodyPrefix + fi.symbol;
        e.slots = okaycodegen::x64::kWin64ShadowBytes / 8 + (plan.memBytes + 7) / 8;
        out.push_back(e);
    }
    return out;
}

std::vector<okaycodegen::arm64::CEdge> Arm64CEdges(const Program& p, const Module& m) {
    std::vector<okaycodegen::arm64::CEdge> out;
    std::set<std::string> called;
    for (const okaycodegen::Function& f : m.funcs)
        for (const okaycodegen::Block& b : f.blocks)
            for (const Inst& in : b.code)
                if (in.op == Op::Call && !in.func.empty()) called.insert(in.func);
    for (const FuncInfo& fi : p.funcs) {
        if (!fi.cAbi || (!fi.isExtern && !fi.checked)) continue;
        CPlan plan = PlanA64Call(p, fi.params, fi.result);
        if (!plan.edge) continue;
        okaycodegen::arm64::CEdge e;
        e.name = fi.symbol;
        if (plan.result.hfa) {
            e.hfaMembers = static_cast<int>(plan.result.pieces.size());
            e.hfaWidth = plan.result.pieces[0].width;
        }
        if (!fi.isExtern && OwnModule(p, fi)) {
            e.kind = okaycodegen::arm64::CEdge::Export;
            e.other = okaycodegen::x64::kExportBodyPrefix + fi.symbol;
            out.push_back(e);
        }
        // The stub OkayScript code calls (also for its own `export "C"` functions: they are called as C functions).
        e.kind = okaycodegen::arm64::CEdge::Extern;
        e.other = okaycodegen::arm64::kExternEdgePrefix + fi.symbol;
        if (!called.count(e.other)) continue;
        e.stackWords = (plan.memBytes + 7) / 8;
        if (e.stackWords % 2) ++e.stackWords;
        out.push_back(e);
    }
    return out;
}

Module LowerProgram(const Program& p, std::vector<MapEntry>& map, const LowerOptions& options) {
    Module m;
    for (const auto& file : p.files) m.files.push_back(file->path);
    // the variables' types for debuggers (DebugTypes.hpp), shared by every function of the module
    DebugTypeTable debugTypes(p, m.debugTypes);
    auto debugTypesOf = [&](okaycodegen::Function& f, const std::vector<const Type*>& types, const Type* result) {
        for (std::size_t i = 0; i < f.debugVars.size() && i < types.size(); ++i) f.debugVars[i].type = debugTypes.Of(types[i]);
        if (result) f.debugResult = debugTypes.Of(result);
    };
    StrPool strs;
    SitePool sites;
    ObjSitePool objSites;
    // The class run time (design note 38: the leak report and the live-object count) is lowered only for a program
    // that uses classes or calls it, so a program without classes compiles to the same code as before classes.
    auto classRuntime = [&](const FuncInfo& fi) {
        return (fi.module == "okay.core" && fi.name == "ClassLeakCheck") || (fi.module == "okay.mem" && fi.name == "LiveObjects");
    };
    std::vector<const FuncInfo*> heldBack;
    for (const FuncInfo& fi : p.funcs) {
        if (fi.isGeneric) continue;  // a template: its instances are lowered
        if (fi.isExtern) continue;   // a C function: the linker brings it
        if (!fi.checked) continue;   // a method of an instance that nothing calls
        if (fi.probe) continue;      // round E6: a query's lambda, checked only for its type
        if (CheckOnly(p, fi)) continue;
        // okay.core's MainError (design note 51) only for a `main` that throws.
        if ((!p.usesClasses && classRuntime(fi)) || (fi.module == "okay.core" && fi.name == "MainError")) {
            heldBack.push_back(&fi);
            continue;
        }
        FnLower fl(p, fi, strs, sites, objSites, options);
        m.funcs.push_back(fl.Run());
        debugTypesOf(m.funcs.back(), fl.debugVarTypes, fl.debugResultType);
        map.push_back(MapEntry{"func", fi.symbol, fi.module});
        if (fi.decl && fi.decl->isAsync) {  // design note 73: what a call of it calls to make its task block
            m.funcs.push_back(AsyncStarter(p, fi, fl.FrameSize()));
            map.push_back(MapEntry{"func", m.funcs.back().name, fi.module});
        }
    }
    auto referenced = [&](const std::string& symbol) {
        for (const okaycodegen::Function& f : m.funcs)
            for (const okaycodegen::Block& bl : f.blocks)
                for (const Inst& in : bl.code)
                    if ((in.op == Op::Call || in.op == Op::LeaSym) && in.func == symbol) return true;
        return false;
    };
    for (const FuncInfo* fi : heldBack) {
        if (!referenced(fi->symbol)) continue;
        FnLower fl(p, *fi, strs, sites, objSites, options);
        m.funcs.push_back(fl.Run());
        debugTypesOf(m.funcs.back(), fl.debugVarTypes, fl.debugResultType);
        map.push_back(MapEntry{"func", fi->symbol, fi->module});
    }
    for (int callee : p.spawns) {
        const FuncInfo& g = p.funcs[static_cast<std::size_t>(callee)];
        if (CheckOnly(p, g)) continue;  // a spawn in a generic body checked against its constraints
        m.funcs.push_back(SpawnEntry(p, g, options));
        map.push_back(MapEntry{"func", m.funcs.back().name, g.module});
    }
    if (options.target == Target::WindowsX64) {
        // The operating system layer (WindowsOs.hpp): the compiler's own functions, listed in the map as "okayscript-os".
        for (okaycodegen::Function& f : WindowsOsFunctions(p.usesThreads)) {
            f.localSym = options.objectFile;  // each object has its own copy (two objects link side by side)
            map.push_back(MapEntry{"func", f.name, "okayscript-os"});
            m.funcs.push_back(std::move(f));
        }
        for (okaycodegen::Global& g : WindowsOsGlobals(p.usesThreads)) {
            map.push_back(MapEntry{"data", g.name, "okayscript-os"});
            m.globals.push_back(std::move(g));
        }
    }
    // A 56-byte record of a place in the source: at `at` a text (pointer, length), then the file (pointer, length),
    // the line and the column; the rest of its words are the caller's.
    auto siteRecord = [&](const std::string& symbol, bool rodata, int at, const std::string& text, const std::string& file,
                          int line, int col, const std::string& module) {
        Global g;
        g.name = symbol;
        g.rodata = rodata;
        g.localSym = true;
        g.size = 56;
        g.bytes.assign(56, 0);
        const auto a = static_cast<std::size_t>(at);
        PutWord(g.bytes, a + 8, text.size());
        PutWord(g.bytes, a + 24, file.size());
        PutWord(g.bytes, a + 32, static_cast<std::uint64_t>(line));
        PutWord(g.bytes, a + 40, static_cast<std::uint64_t>(col));
        g.relocs.push_back({at, strs.Get(text, module)});
        g.relocs.push_back({at + 16, strs.Get(file, module)});
        map.push_back(MapEntry{"data", symbol, module});
        return g;
    };
    // Run-time check records: [0] message pointer, [1] its length, [2] file pointer, [3] its length, [4] line,
    // [5] column, [6] kind.
    for (const auto& s : sites.order) {
        // rodata unless an object: it holds two addresses (see LowerOptions::objectFile)
        Global g = siteRecord(s.symbol, !options.objectFile, 0, s.message, s.file, s.line, s.col, s.module);
        PutWord(g.bytes, 48, static_cast<std::uint64_t>(s.kind));
        m.globals.push_back(std::move(g));
    }
    // The places that make class objects (debug builds, ObjSitePool) and their list for the leak check.
    if (p.usesClasses && options.overflowChecks && !options.objectFile) {
        Global list;
        list.name = kObjSitesGlobal;
        list.rodata = true;
        list.localSym = true;
        list.size = 8 * (1 + static_cast<long long>(objSites.order.size()));
        list.bytes.assign(static_cast<std::size_t>(list.size), 0);
        PutWord(list.bytes, 0, objSites.order.size());
        for (std::size_t i = 0; i < objSites.order.size(); ++i) {
            const ObjSitePool::Entry& s = objSites.order[i];
            // writable: [0] counts the live objects made here; then the class name and the place
            m.globals.push_back(siteRecord(s.symbol, false, 8, s.cls, s.file, s.line, s.col, s.module));
            list.relocs.push_back({static_cast<int>(8 * (i + 1)), s.symbol});
        }
        m.globals.push_back(std::move(list));
        map.push_back(MapEntry{"data", kObjSitesGlobal, "okay.core"});
    }
    // Variables of the module: zeros except what their starting value says. (The executable has one writable
    // segment of file bytes; there is no separate zero-filled section yet, so a big zero array is bytes in the file.)
    // Threads (design note 30): the thread-local variables' starting values, once as the image each new thread's block
    // copies (read-only), once inside the main thread's block (a header whose first word is the block's own address).
    if (p.usesThreads && !options.objectFile) {
        Global img;
        img.name = kTlsImageGlobal;
        img.rodata = true;
        img.localSym = true;
        img.size = p.tlsSize > 0 ? p.tlsSize : 16;
        img.bytes.assign(static_cast<std::size_t>(img.size), 0);
        Global mb;
        mb.name = kMainBlock;
        mb.rodata = false;
        mb.localSym = true;
        mb.size = kThreadHeader + p.tlsSize;
        mb.bytes.assign(static_cast<std::size_t>(mb.size), 0);
        mb.relocs.push_back({0, kMainBlock});
        for (const GlobalInfo& gi : p.globals) {
            if (gi.tlsOffset < 0) continue;
            for (const InitItem& it : gi.init) {
                for (int pass = 0; pass < 2; ++pass) {
                    Global& g = pass == 0 ? img : mb;
                    int at = gi.tlsOffset + it.offset + (pass == 0 ? 0 : kThreadHeader);
                    if (!it.code.empty()) {
                        g.relocs.push_back({at, it.code});
                    } else if (it.isStr) {
                        g.relocs.push_back({at, strs.Get(it.text, gi.module)});
                        PutWord(g.bytes, static_cast<std::size_t>(at) + 8, it.text.size());
                    } else {
                        std::uint64_t u = static_cast<std::uint64_t>(static_cast<unsigned __int128>(it.value));
                        for (int k = 0; k < it.size && k < 8; ++k)
                            g.bytes[static_cast<std::size_t>(at + k)] = static_cast<unsigned char>((u >> (8 * k)) & 0xff);
                    }
                }
            }
        }
        // listed under okay.core: the thread state every program with threads has (its panic routine reads it)
        m.globals.push_back(std::move(img));
        map.push_back(MapEntry{"data", kTlsImageGlobal, "okay.core"});
        m.globals.push_back(std::move(mb));
        map.push_back(MapEntry{"data", kMainBlock, "okay.core"});
    }
    for (const auto& vt : p.vtables) {
        const StructInfo& si = p.structs[static_cast<std::size_t>(vt.first)];
        const IfaceInfo& ii = p.ifaces[static_cast<std::size_t>(vt.second)];
        for (bool owned : {true, false}) {
            Global g;
            g.name = VtableSymbol(p, vt.first, vt.second, owned);
            g.rodata = true;
            g.localSym = true;
            g.size = static_cast<int>(8 * (3 + ii.methods.size()));
            g.bytes.assign(static_cast<std::size_t>(g.size), 0);
            if (owned) g.relocs.push_back({0, p.funcs[static_cast<std::size_t>(si.boxDrop)].symbol});
            PutWord(g.bytes, 8, static_cast<std::uint64_t>(si.type->size));
            PutWord(g.bytes, 16, static_cast<std::uint64_t>(vt.first));
            for (std::size_t k = 0; k < ii.methods.size(); ++k)
                g.relocs.push_back({static_cast<int>(24 + 8 * k), p.funcs[static_cast<std::size_t>(si.methods.at(ii.methods[k].name))].symbol});
            m.globals.push_back(std::move(g));
        }
    }
    if (options.objectFile && !options.standIns) {
        Global g;  // OkayScript's thread pointer in an object (kThreadSelf)
        g.name = kThreadSelf;
        g.localSym = true;
        g.tls = true;
        g.size = kThreadHeader;
        g.bytes.assign(kThreadHeader, 0);
        m.globals.push_back(std::move(g));
        map.push_back(MapEntry{"data", kThreadSelf, "okay.core"});
    }
    for (const GlobalInfo& gi : p.globals) {
        // a threadlocal variable lives in each thread's block; in an object it is a thread-local item (design note 96)
        if (gi.tlsOffset >= 0 && !options.objectFile) continue;
        if (!p.usesClasses && gi.symbol == "okay.mem.liveObjects" && !referenced(gi.symbol)) continue;  // class run time
        Global g;
        g.name = gi.symbol;
        g.rodata = false;
        g.localSym = true;
        g.tls = gi.tlsOffset >= 0;
        g.size = gi.mapped ? 8 : gi.type->size > 0 ? gi.type->size : 1;  // mapped: the address main maps (note 55)
        g.bytes.assign(static_cast<std::size_t>(g.size), 0);
        for (const InitItem& it : gi.init) {
            if (!it.code.empty()) {
                g.relocs.push_back({it.offset, it.code});
            } else if (it.isStr) {
                g.relocs.push_back({it.offset, strs.Get(it.text, gi.module)});
                PutWord(g.bytes, static_cast<std::size_t>(it.offset) + 8, it.text.size());
            } else {
                std::uint64_t u = static_cast<std::uint64_t>(static_cast<unsigned __int128>(it.value));
                for (int k = 0; k < it.size && k < 8; ++k)
                    g.bytes[static_cast<std::size_t>(it.offset + k)] = static_cast<unsigned char>((u >> (8 * k)) & 0xff);
            }
        }
        m.globals.push_back(std::move(g));
        map.push_back(MapEntry{"data", gi.symbol, gi.module});
    }
    if (p.usesProcessArgs && !options.objectFile) {
        // main's argc and argv (ProcessArgs, design note 27): two words main fills at its entry.
        Global g;
        g.name = kArgsGlobal;
        g.rodata = false;
        g.localSym = true;
        g.size = 16;
        g.bytes.assign(16, 0);
        m.globals.push_back(std::move(g));
        map.push_back(MapEntry{"data", kArgsGlobal, "okayscript-os"});
    }
    if (!options.objectFile) {
        // The function and line table (core.okay, PanicSite): OkayCodegen fills it in when it lays the executable out.
        Global g;
        g.name = okaycodegen::kTraceGlobal;
        g.rodata = true;
        g.localSym = true;
        g.size = 48;
        g.bytes.assign(48, 0);
        g.relocs.push_back({0, "_start"});
        m.globals.push_back(std::move(g));
        map.push_back(MapEntry{"data", okaycodegen::kTraceGlobal, "okaycodegen"});
    }
    for (const auto& s : strs.order) {
        Global g;
        g.name = s.symbol;
        g.rodata = true;
        g.localSym = true;
        g.bytes.assign(s.text.begin(), s.text.end());
        if (g.bytes.empty()) g.bytes.push_back(0);
        g.size = static_cast<int>(g.bytes.size());
        m.globals.push_back(std::move(g));
        map.push_back(MapEntry{"data", s.symbol, s.module});
    }
    return m;
}

}  // namespace native
}  // namespace okayscript
