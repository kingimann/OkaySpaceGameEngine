// okay-winrun's structured exception handling: RaiseException, the two-phase dispatch through the program's unwind
// tables, RtlUnwindEx, RtlCaptureContext, RtlLookupFunctionEntry, RtlVirtualUnwind,
// SetUnhandledExceptionFilter and the vectored exception handlers (AddVectoredExceptionHandler).
//
// Written from Microsoft's public documentation "x64 exception handling" (RUNTIME_FUNCTION, UNWIND_INFO and its flags
// EHANDLER / UHANDLER / CHAININFO, the UNWIND_CODE operations and how many slots each takes, the frame register and
// establisher frame, the rules for unwinding from inside a prolog or an epilog, the language handler's arguments and
// its EXCEPTION_DISPOSITION results, DISPATCHER_CONTEXT, and how the dispatcher and RtlUnwindEx use them) and the
// documented layouts of CONTEXT and EXCEPTION_RECORD for x64. The code and its structure are our own; nothing was taken
// from Wine, ReactOS or any other project.
//
// How it fits okay-winrun: our own functions are Linux code with no Windows unwind tables, so the walk must start in the
// program's own code. RaiseException, RtlUnwindEx and RtlCaptureContext are therefore small assembly stubs that record
// their caller's registers in a CONTEXT (as the documentation describes the context they capture) before anything else
// runs; the walk then only visits the program's frames.
#include "handles.hpp"
#include "winrun.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <list>
#include <mutex>
#include <vector>
#include <unistd.h>

#define WINAPI __attribute__((ms_abi))

namespace okaywinrun {
namespace {

// ---- documented x64 layouts ----
constexpr size_t kContextSize = 0x4D0;
constexpr size_t kCtxFlags = 0x30, kCtxMxCsr = 0x34, kCtxEFlags = 0x44, kCtxRax = 0x78, kCtxRsp = 0x98, kCtxRip = 0xF8,
                 kCtxXmm0 = 0x1A0;
constexpr uint32_t kContextFull = 0x10000B;  // CONTEXT_AMD64 | CONTROL | INTEGER | FLOATING_POINT
// Integer registers in CONTEXT order (the order of the UNWIND_CODE register numbers too): RAX RCX RDX RBX RSP RBP RSI
// RDI R8..R15, from 0x78, 8 bytes apart.
inline uint64_t& Reg(uint8_t* ctx, int n) { return *reinterpret_cast<uint64_t*>(ctx + kCtxRax + 8 * n); }
inline uint64_t& Rsp(uint8_t* ctx) { return *reinterpret_cast<uint64_t*>(ctx + kCtxRsp); }
inline uint64_t& Rip(uint8_t* ctx) { return *reinterpret_cast<uint64_t*>(ctx + kCtxRip); }
inline uint8_t* Xmm(uint8_t* ctx, int n) { return ctx + kCtxXmm0 + 16 * n; }

struct ExceptionRecord {
    uint32_t code;
    uint32_t flags;
    ExceptionRecord* next;
    void* address;
    uint32_t numberParameters;
    uint32_t pad;
    uint64_t information[15];
};
static_assert(sizeof(ExceptionRecord) == 0x98, "EXCEPTION_RECORD is 0x98 bytes on x64");

struct DispatcherContext {
    uint64_t controlPc;
    uint64_t imageBase;
    void* functionEntry;
    uint64_t establisherFrame;
    uint64_t targetIp;
    uint8_t* contextRecord;
    void* languageHandler;
    void* handlerData;
    void* historyTable;
    uint32_t scopeIndex;
    uint32_t fill0;
};

struct RuntimeFunction {
    uint32_t begin, end, unwindInfo;
};

constexpr uint32_t kExceptionNoncontinuable = 0x1, kExceptionUnwinding = 0x2, kExceptionExitUnwind = 0x4,
                   kExceptionTargetUnwind = 0x20;
constexpr int kDispositionContinueExecution = 0, kDispositionContinueSearch = 1;
constexpr uint32_t kUnwFlagEHandler = 0x1, kUnwFlagUHandler = 0x2, kUnwFlagChainInfo = 0x4;
constexpr uint32_t kStatusNoncontinuable = 0xC0000025;
constexpr uint32_t kStatusInvalidDisposition = 0xC0000026;

// OKAY_WINRUN_TRACE_SEH=1: one line per frame visited, on stderr (for finding where a walk goes wrong).
bool TraceSeh() {
    static const bool on = [] { const char* v = std::getenv("OKAY_WINRUN_TRACE_SEH"); return v && *v == '1'; }();
    return on;
}

// Where a walk goes on when it reaches okay-winrun's own code. Our dispatcher and unwinder are Linux code with no
// Windows unwind tables, so a handler's RtlUnwindEx cannot walk through them as it walks through ntdll's frames on
// Windows. Whenever our code calls a language handler, it records the context the walk must continue from: the
// exception's own context (the dispatcher: the walk continues where the exception was raised), or the frame the outer
// unwind is on (a nested unwind: Windows' collided unwind continues there too).
thread_local std::vector<uint8_t*> tResume;
struct ResumeScope {
    explicit ResumeScope(uint8_t* ctx) { tResume.push_back(ctx); }
    ~ResumeScope() { tResume.pop_back(); }
};

using LanguageHandler = int(WINAPI*)(ExceptionRecord*, uint64_t, uint8_t*, DispatcherContext*);
using UnhandledFilter = int32_t(WINAPI*)(void*);  // LONG is 32 bits on Windows
UnhandledFilter gUnhandledFilter = nullptr;

// Vectored exception handlers (Microsoft's AddVectoredExceptionHandler): called with EXCEPTION_POINTERS before any
// frame's handler, first-added-with-First=1 at the front; EXCEPTION_CONTINUE_EXECUTION (-1) resumes the exception's
// context, EXCEPTION_CONTINUE_SEARCH (0) goes on.
using VectoredHandler = int32_t(WINAPI*)(void*);
std::mutex gVectoredLock;
std::list<VectoredHandler>& VectoredHandlers() {
    static std::list<VectoredHandler> l;
    return l;
}

// ---- finding a function's unwind data ----
RuntimeFunction* LookupFunction(uint64_t pc, uint64_t& imageBase) {
    for (Module* m : Modules()) {
        const uint64_t base = reinterpret_cast<uint64_t>(m->base);
        if (pc < base || pc >= base + m->info.sizeOfImage) continue;
        imageBase = base;
        const uint32_t rva = static_cast<uint32_t>(pc - base);
        auto* table = reinterpret_cast<RuntimeFunction*>(m->base + m->info.pdataRva);
        size_t lo = 0, hi = m->info.pdataRva ? m->info.pdataSize / sizeof(RuntimeFunction) : 0;
        while (lo < hi) {  // the table is sorted by begin address (documented)
            const size_t mid = (lo + hi) / 2;
            if (rva < table[mid].begin) hi = mid;
            else if (rva >= table[mid].end) lo = mid + 1;
            else return &table[mid];
        }
        return nullptr;
    }
    imageBase = 0;
    return nullptr;
}

// ---- unwinding one frame ----
// If `pc` lies in an epilog (the documented forms: an optional `add rsp, imm` or `lea rsp, [frame reg + disp]`, then
// pops of non-volatile registers, then `ret` or a jump), finishes that epilog on `ctx` and returns true.
bool UnwindFromEpilog(uint64_t pc, uint8_t* ctx, uint8_t frameReg) {
    const auto* c = reinterpret_cast<const uint8_t*>(pc);
    uint64_t rsp = Rsp(ctx);
    size_t i = 0;
    // The optional stack adjustment.
    if (c[0] == 0x48 && c[1] == 0x83 && c[2] == 0xC4) { rsp += static_cast<int8_t>(c[3]); i = 4; }
    else if (c[0] == 0x48 && c[1] == 0x81 && c[2] == 0xC4) { int32_t d; std::memcpy(&d, c + 3, 4); rsp += d; i = 7; }
    else if ((c[0] == 0x48 || c[0] == 0x49) && c[1] == 0x8D && (c[2] & 0x38) == 0x20 && frameReg) {
        const int base = (c[2] & 7) | ((c[0] & 1) << 3);
        const int mod = c[2] >> 6;
        if (base == frameReg && base != 4 && (base & 7) != 5) {
            if (mod == 1) { rsp = Reg(ctx, base) + static_cast<int8_t>(c[3]); i = 4; }
            else if (mod == 2) { int32_t d; std::memcpy(&d, c + 3, 4); rsp = Reg(ctx, base) + d; i = 7; }
            else return false;
        } else if (base == frameReg && mod == 1 && (base & 7) == 5) {
            rsp = Reg(ctx, base) + static_cast<int8_t>(c[3]); i = 4;
        } else {
            return false;
        }
    }
    // Pops, then the return: check the whole sequence before changing anything.
    size_t j = i;
    for (;;) {
        if (c[j] >= 0x58 && c[j] <= 0x5F) { j += 1; continue; }
        if (c[j] == 0x41 && c[j + 1] >= 0x58 && c[j + 1] <= 0x5F) { j += 2; continue; }
        break;
    }
    const bool ret = c[j] == 0xC3 || (c[j] == 0xF3 && c[j + 1] == 0xC3) || c[j] == 0xC2;
    const bool jmp = c[j] == 0xE9 || (c[j] == 0xFF && (c[j + 1] & 0x38) == 0x20) || (c[j] == 0x48 && c[j + 1] == 0xFF && (c[j + 2] & 0x38) == 0x20);
    if (!ret && !jmp) return false;
    if (i == 0 && j == 0 && !ret) return false;  // a lone jump is not taken for an epilog
    for (size_t k = i; k < j;) {
        int reg;
        if (c[k] == 0x41) { reg = 8 + (c[k + 1] - 0x58); k += 2; }
        else { reg = c[k] - 0x58; k += 1; }
        Reg(ctx, reg) = *reinterpret_cast<uint64_t*>(rsp);
        rsp += 8;
    }
    Rip(ctx) = *reinterpret_cast<uint64_t*>(rsp);
    Rsp(ctx) = rsp + 8;
    return true;
}

// Undoes the prolog of the function `fn` on `ctx` (RtlVirtualUnwind's work). Returns the language handler of the type
// asked for (EHANDLER or UHANDLER), or null; sets the establisher frame and the handler's data.
void* VirtualUnwind(uint32_t handlerType, uint64_t imageBase, uint64_t pc, RuntimeFunction* fn, uint8_t* ctx,
                    void** handlerData, uint64_t* establisher) {
    void* handler = nullptr;
    const uint32_t pcOffset = static_cast<uint32_t>(pc - imageBase - fn->begin);
    const uint8_t* info = reinterpret_cast<const uint8_t*>(imageBase + fn->unwindInfo);
    const uint8_t version = info[0] & 7, flags = info[0] >> 3, prologSize = info[1], frameReg = info[3] & 0xF,
                  frameOff = info[3] >> 4;
    // The establisher frame: the frame register minus its documented offset once it is set up, else RSP.
    *establisher = Rsp(ctx);
    if (frameReg) {
        bool fpSet = pcOffset >= prologSize;
        if (!fpSet) {  // inside the prolog: set only when the SET_FPREG code's instruction has run
            const auto* codes = info + 4;
            for (int k = 0; k < info[2];) {
                const uint8_t op = codes[2 * k + 1] & 0xF;
                if (op == 3 && codes[2 * k] <= pcOffset) fpSet = true;
                k += (op == 1) ? ((codes[2 * k + 1] >> 4) ? 3 : 2) : (op == 4 || op == 8) ? 2 : (op == 5 || op == 9) ? 3 : (version == 1 && op == 6) ? 2 : (version == 1 && op == 7) ? 3 : 1;
            }
        }
        if (fpSet) *establisher = Reg(ctx, frameReg) - 16ull * frameOff;
    }
    // In an epilog: finish it, no handler (documented: handlers are not called for epilogs).
    if (pcOffset >= prologSize && UnwindFromEpilog(pc, ctx, frameReg)) return nullptr;

    bool machineFrame = false;
    const uint8_t* cur = info;
    RuntimeFunction* curFn = fn;
    bool chained = false;
    for (;;) {
        const uint8_t curVersion = cur[0] & 7, curFlags = cur[0] >> 3, curProlog = cur[1], count = cur[2],
                      curFrameReg = cur[3] & 0xF, curFrameOff = cur[3] >> 4;
        const auto* codes = cur + 4;
        // A chained entry's prolog has fully run (its function's body is where we are).
        const uint32_t off = chained ? 0xFFFFFFFFu : pcOffset;
        uint64_t rsp = Rsp(ctx);
        // The frame base: where MOV-saved registers are found. With a frame register that is set up already, it is that
        // register minus its documented offset; otherwise RSP. RSP itself is reset from the frame register when the
        // SET_FPREG code is reached (codes come in the reverse order of the prolog's instructions).
        uint64_t frameBase = rsp;
        if (curFrameReg) {
            bool fpSet = off >= curProlog;
            for (int k = 0; !fpSet && k < count;) {
                const uint8_t op = codes[2 * k + 1] & 0xF;
                if (op == 3 && codes[2 * k] <= off) fpSet = true;
                k += (op == 1) ? ((codes[2 * k + 1] >> 4) ? 3 : 2) : (op == 4 || op == 8) ? 2 : (op == 5 || op == 9) ? 3 : (curVersion == 1 && op == 6) ? 2 : (curVersion == 1 && op == 7) ? 3 : 1;
            }
            if (fpSet) frameBase = Reg(ctx, curFrameReg) - 16ull * curFrameOff;
        }
        for (int k = 0; k < count;) {
            const uint8_t codeOffset = codes[2 * k], op = codes[2 * k + 1] & 0xF, opInfo = codes[2 * k + 1] >> 4;
            auto slot16 = [&](int n) { uint16_t v; std::memcpy(&v, codes + 2 * (k + n), 2); return static_cast<uint32_t>(v); };
            auto slot32 = [&](int n) { uint32_t v; std::memcpy(&v, codes + 2 * (k + n), 4); return v; };
            int slots = 1;
            bool skip = off < curProlog && codeOffset > off;  // that prolog instruction has not run yet
            switch (op) {
                case 0:  // UWOP_PUSH_NONVOL
                    if (!skip) { Reg(ctx, opInfo) = *reinterpret_cast<uint64_t*>(rsp); rsp += 8; }
                    break;
                case 1:  // UWOP_ALLOC_LARGE: size/8 in one slot, or the size in two
                    slots = opInfo ? 3 : 2;
                    if (!skip) rsp += opInfo ? slot32(1) : 8ull * slot16(1);
                    break;
                case 2:  // UWOP_ALLOC_SMALL
                    if (!skip) rsp += 8ull * opInfo + 8;
                    break;
                case 3:  // UWOP_SET_FPREG: RSP is what it was when the frame register was set
                    if (!skip) rsp = Reg(ctx, curFrameReg) - 16ull * curFrameOff;
                    break;
                case 4:  // UWOP_SAVE_NONVOL: offset/8
                    slots = 2;
                    if (!skip) Reg(ctx, opInfo) = *reinterpret_cast<uint64_t*>(frameBase + 8ull * slot16(1));
                    break;
                case 5:  // UWOP_SAVE_NONVOL_FAR
                    slots = 3;
                    if (!skip) Reg(ctx, opInfo) = *reinterpret_cast<uint64_t*>(frameBase + slot32(1));
                    break;
                case 6:  // version 1: UWOP_SAVE_XMM (two slots, ignored); version 2: an epilog note (one slot)
                    slots = curVersion == 1 ? 2 : 1;
                    break;
                case 7:  // version 1: UWOP_SAVE_XMM_FAR (ignored)
                    slots = curVersion == 1 ? 3 : 1;
                    break;
                case 8:  // UWOP_SAVE_XMM128: offset/16
                    slots = 2;
                    if (!skip) std::memcpy(Xmm(ctx, opInfo), reinterpret_cast<void*>(frameBase + 16ull * slot16(1)), 16);
                    break;
                case 9:  // UWOP_SAVE_XMM128_FAR
                    slots = 3;
                    if (!skip) std::memcpy(Xmm(ctx, opInfo), reinterpret_cast<void*>(frameBase + slot32(1)), 16);
                    break;
                case 10:  // UWOP_PUSH_MACHFRAME: a hardware frame, with or without an error code
                    if (!skip) {
                        const uint64_t at = rsp + (opInfo ? 8 : 0);
                        Rip(ctx) = *reinterpret_cast<uint64_t*>(at);
                        rsp = *reinterpret_cast<uint64_t*>(at + 24);
                        machineFrame = true;
                    }
                    break;
                default:
                    break;
            }
            k += slots;
        }
        Rsp(ctx) = rsp;
        if (!chained && (curFlags & handlerType) && !(curFlags & kUnwFlagChainInfo) && pcOffset >= prologSize) {
            const uint8_t* after = codes + 2 * ((count + 1) & ~1);
            uint32_t handlerRva;
            std::memcpy(&handlerRva, after, 4);
            handler = reinterpret_cast<void*>(imageBase + handlerRva);
            *handlerData = const_cast<uint8_t*>(after + 4);
        }
        if (!(curFlags & kUnwFlagChainInfo)) break;
        curFn = reinterpret_cast<RuntimeFunction*>(const_cast<uint8_t*>(codes + 2 * ((count + 1) & ~1)));
        cur = reinterpret_cast<const uint8_t*>(imageBase + curFn->unwindInfo);
        chained = true;
    }
    (void)flags;
    if (!machineFrame) {
        Rip(ctx) = *reinterpret_cast<uint64_t*>(Rsp(ctx));
        Rsp(ctx) += 8;
    }
    return handler;
}

// One step up the stack from `ctx`: through the function's unwind data, or as a leaf function (only a return address).
// Returns the handler of `handlerType` and fills the establisher frame; false when the walk cannot go on.
bool StepFrame(uint8_t* ctx, uint32_t handlerType, void** handler, void** handlerData, uint64_t* establisher,
               RuntimeFunction** fnOut, uint64_t* imageBaseOut) {
    const uint64_t pc = Rip(ctx);
    uint64_t imageBase = 0;
    RuntimeFunction* fn = LookupFunction(pc, imageBase);
    *handler = nullptr;
    *fnOut = fn;
    *imageBaseOut = imageBase;
    if (!imageBase) return false;  // not in any loaded image: the walk has left the program
    if (!fn) {  // a leaf function: RSP points at the return address
        *establisher = Rsp(ctx);
        Rip(ctx) = *reinterpret_cast<uint64_t*>(Rsp(ctx));
        Rsp(ctx) += 8;
        return true;
    }
    *handler = VirtualUnwind(handlerType, imageBase, pc, fn, ctx, handlerData, establisher);
    return true;
}

// ---- restoring a context: load every register from it and jump to its RIP (never returns) ----
extern "C" [[noreturn]] void okaywinrun_restore_context(const uint8_t* ctx);
__asm__(
    ".text\n"
    ".globl okaywinrun_restore_context\n"
    ".type okaywinrun_restore_context, @function\n"
    "okaywinrun_restore_context:\n"
    "    ldmxcsr 0x34(%rdi)\n"
    "    movdqu 0x1A0(%rdi), %xmm0\n  movdqu 0x1B0(%rdi), %xmm1\n  movdqu 0x1C0(%rdi), %xmm2\n  movdqu 0x1D0(%rdi), %xmm3\n"
    "    movdqu 0x1E0(%rdi), %xmm4\n  movdqu 0x1F0(%rdi), %xmm5\n  movdqu 0x200(%rdi), %xmm6\n  movdqu 0x210(%rdi), %xmm7\n"
    "    movdqu 0x220(%rdi), %xmm8\n  movdqu 0x230(%rdi), %xmm9\n  movdqu 0x240(%rdi), %xmm10\n movdqu 0x250(%rdi), %xmm11\n"
    "    movdqu 0x260(%rdi), %xmm12\n movdqu 0x270(%rdi), %xmm13\n movdqu 0x280(%rdi), %xmm14\n movdqu 0x290(%rdi), %xmm15\n"
    "    movq 0x80(%rdi), %rcx\n  movq 0x88(%rdi), %rdx\n  movq 0x90(%rdi), %rbx\n  movq 0xA0(%rdi), %rbp\n"
    "    movq 0xA8(%rdi), %rsi\n  movq 0xB8(%rdi), %r8\n   movq 0xC0(%rdi), %r9\n   movq 0xC8(%rdi), %r10\n"
    "    movq 0xD8(%rdi), %r12\n  movq 0xE0(%rdi), %r13\n  movq 0xE8(%rdi), %r14\n  movq 0xF0(%rdi), %r15\n"
    // The new stack: put RIP just below it, switch, then the last registers, and return into RIP.
    "    movq 0x98(%rdi), %r11\n  subq $8, %r11\n  movq 0xF8(%rdi), %rax\n  movq %rax, (%r11)\n"
    "    pushq 0x44(%rdi)\n  popfq\n"
    "    movq %r11, %rsp\n"
    "    movq 0xD0(%rdi), %r11\n  movq 0x78(%rdi), %rax\n  movq 0xB0(%rdi), %rdi\n"
    "    ret\n"
    ".size okaywinrun_restore_context, .-okaywinrun_restore_context\n");

// ---- capturing the caller's registers (the start of RaiseException, RtlUnwindEx and RtlCaptureContext) ----
// Each stub stores RAX..R15, XMM0..15, MXCSR and EFLAGS into a CONTEXT, with RSP and RIP as the caller sees them after
// the call returns (RSP above the return address, RIP the return address). `CAPTURE_INTO base, callerRsp` is the shared
// body: `base` holds the CONTEXT's address; the caller's RSP is computed by the stub.
#define OKAYWR_CAPTURE(BASE)                                                                                              \
    "    movq %rax, 0x78(" BASE ")\n  movq %rcx, 0x80(" BASE ")\n  movq %rdx, 0x88(" BASE ")\n  movq %rbx, 0x90(" BASE ")\n" \
    "    movq %rbp, 0xA0(" BASE ")\n  movq %rsi, 0xA8(" BASE ")\n  movq %rdi, 0xB0(" BASE ")\n  movq %r8, 0xB8(" BASE ")\n"   \
    "    movq %r9, 0xC0(" BASE ")\n   movq %r10, 0xC8(" BASE ")\n movq %r11, 0xD0(" BASE ")\n movq %r12, 0xD8(" BASE ")\n"   \
    "    movq %r13, 0xE0(" BASE ")\n  movq %r14, 0xE8(" BASE ")\n movq %r15, 0xF0(" BASE ")\n"                                 \
    "    movdqu %xmm0, 0x1A0(" BASE ")\n movdqu %xmm1, 0x1B0(" BASE ")\n movdqu %xmm2, 0x1C0(" BASE ")\n movdqu %xmm3, 0x1D0(" BASE ")\n" \
    "    movdqu %xmm4, 0x1E0(" BASE ")\n movdqu %xmm5, 0x1F0(" BASE ")\n movdqu %xmm6, 0x200(" BASE ")\n movdqu %xmm7, 0x210(" BASE ")\n" \
    "    movdqu %xmm8, 0x220(" BASE ")\n movdqu %xmm9, 0x230(" BASE ")\n movdqu %xmm10, 0x240(" BASE ")\n movdqu %xmm11, 0x250(" BASE ")\n" \
    "    movdqu %xmm12, 0x260(" BASE ")\n movdqu %xmm13, 0x270(" BASE ")\n movdqu %xmm14, 0x280(" BASE ")\n movdqu %xmm15, 0x290(" BASE ")\n" \
    "    stmxcsr 0x34(" BASE ")\n  pushfq\n  popq %rax\n  movl %eax, 0x44(" BASE ")\n"                                       \
    "    movl $0x10000B, 0x30(" BASE ")\n"

extern "C" void okaywinrun_raise(uint8_t* ctx);
extern "C" void okaywinrun_unwind(uint8_t* ctx);
extern "C" void okaywinrun_rtl_capture_context(uint8_t* ctx);
extern "C" void okaywinrun_rtl_raise_exception(uint8_t* ctx);
extern "C" void okaywinrun_raise_stub();
extern "C" void okaywinrun_unwind_stub();
extern "C" void okaywinrun_rtl_raise_stub();

__asm__(
    ".text\n"
    // RtlCaptureContext(CONTEXT* rcx): the caller's registers into *rcx.
    ".globl okaywinrun_rtl_capture_context\n"
    "okaywinrun_rtl_capture_context:\n"
    OKAYWR_CAPTURE("%rcx")
    "    movq 0x78(%rcx), %rax\n"
    "    leaq 8(%rsp), %rax\n  movq %rax, 0x98(%rcx)\n  movq (%rsp), %rax\n  movq %rax, 0xF8(%rcx)\n"
    "    movq 0x78(%rcx), %rax\n"
    "    ret\n"
    // RaiseException(code ecx, flags edx, count r8d, args r9): CONTEXT on our stack, then okaywinrun_raise(ctx).
    ".globl okaywinrun_raise_stub\n"
    "okaywinrun_raise_stub:\n"
    "    subq $0x4D8, %rsp\n"
    OKAYWR_CAPTURE("%rsp")
    "    leaq 0x4E0(%rsp), %rax\n  movq %rax, 0x98(%rsp)\n  movq 0x4D8(%rsp), %rax\n  movq %rax, 0xF8(%rsp)\n"
    "    movq %rsp, %rdi\n  call okaywinrun_raise\n"
    // okaywinrun_raise returns only for ExceptionContinueExecution: go back to the caller with its registers.
    "    movq %rsp, %rdi\n  jmp okaywinrun_restore_context\n"
    // RtlUnwindEx(target frame rcx, target ip rdx, record r8, return value r9, ctx [rsp+0x28], history [rsp+0x30]).
    ".globl okaywinrun_unwind_stub\n"
    "okaywinrun_unwind_stub:\n"
    "    subq $0x4D8, %rsp\n"
    OKAYWR_CAPTURE("%rsp")
    "    leaq 0x4E0(%rsp), %rax\n  movq %rax, 0x98(%rsp)\n  movq 0x4D8(%rsp), %rax\n  movq %rax, 0xF8(%rsp)\n"
    "    movq %rsp, %rdi\n  call okaywinrun_unwind\n"
    "    ud2\n"
    // RtlRaiseException(record rcx): like RaiseException with a record the caller made.
    ".globl okaywinrun_rtl_raise_stub\n"
    "okaywinrun_rtl_raise_stub:\n"
    "    subq $0x4D8, %rsp\n"
    OKAYWR_CAPTURE("%rsp")
    "    leaq 0x4E0(%rsp), %rax\n  movq %rax, 0x98(%rsp)\n  movq 0x4D8(%rsp), %rax\n  movq %rax, 0xF8(%rsp)\n"
    "    movq %rsp, %rdi\n  call okaywinrun_rtl_raise_exception\n"
    "    movq %rsp, %rdi\n  jmp okaywinrun_restore_context\n");

[[noreturn]] void Unhandled(ExceptionRecord* record, uint8_t* ctx) {
    if (gUnhandledFilter) {
        void* pointers[2] = {record, ctx};  // EXCEPTION_POINTERS
        gUnhandledFilter(pointers);
    }
    char line[200];
    const int n = std::snprintf(line, sizeof line, "okay-winrun: unhandled exception 0x%08x at %p\n", record->code, record->address);
    if (n > 0) { ssize_t w = write(2, line, static_cast<size_t>(n)); (void)w; }
    _exit(static_cast<int>(record->code));  // Windows ends the process with the exception code
}

// Phase 1: walk up from `ctx`, offering the exception to each frame's exception handler.
void Dispatch(ExceptionRecord* record, uint8_t* original) {
    std::vector<VectoredHandler> vectored;
    {
        std::lock_guard<std::mutex> lock(gVectoredLock);
        vectored.assign(VectoredHandlers().begin(), VectoredHandlers().end());
    }
    for (VectoredHandler h : vectored) {
        void* pointers[2] = {record, original};  // EXCEPTION_POINTERS
        if (h(pointers) == -1) return;           // EXCEPTION_CONTINUE_EXECUTION
    }
    alignas(16) uint8_t ctx[kContextSize];
    std::memcpy(ctx, original, kContextSize);
    size_t resumeLeft = tResume.size();  // each layer of our own code is passed once, innermost first
    for (int depth = 0; depth < 100000; ++depth) {
        alignas(16) uint8_t before[kContextSize];
        std::memcpy(before, ctx, kContextSize);
        void* handler = nullptr;
        void* handlerData = nullptr;
        uint64_t establisher = 0, imageBase = 0;
        RuntimeFunction* fn = nullptr;
        const uint64_t pc = Rip(ctx);
        const bool stepped = StepFrame(ctx, kUnwFlagEHandler, &handler, &handlerData, &establisher, &fn, &imageBase);
        if (TraceSeh()) std::fprintf(stderr, "seh dispatch: pc %p fn %p handler %p frame %p -> next pc %p rsp %p\n", reinterpret_cast<void*>(pc),
                                     static_cast<void*>(fn), handler, reinterpret_cast<void*>(establisher), reinterpret_cast<void*>(Rip(ctx)), reinterpret_cast<void*>(Rsp(ctx)));
        if (!stepped) {
            // Raised inside a handler our own unwinder called: go on from the frame that unwind is on.
            if (resumeLeft > 0) {
                std::memcpy(ctx, tResume[--resumeLeft], kContextSize);
                continue;
            }
            break;
        }
        if (handler) {
            DispatcherContext dc{};
            dc.controlPc = pc;
            dc.imageBase = imageBase;
            dc.functionEntry = fn;
            dc.establisherFrame = establisher;
            dc.contextRecord = before;
            dc.languageHandler = handler;
            dc.handlerData = handlerData;
            // The handler gets the context of the exception itself; the dispatcher context carries this frame's.
            int disposition;
            {
                ResumeScope resume(original);
                disposition = reinterpret_cast<LanguageHandler>(handler)(record, establisher, original, &dc);
            }
            if (disposition == kDispositionContinueExecution) {
                if (record->flags & kExceptionNoncontinuable) {
                    ExceptionRecord nested{};
                    nested.code = kStatusNoncontinuable;
                    nested.flags = kExceptionNoncontinuable;
                    nested.next = record;
                    Unhandled(&nested, original);
                }
                return;  // resume the exception context itself (the handler was given it, and may have changed it)
            }
            if (disposition != kDispositionContinueSearch) {
                ExceptionRecord bad{};
                bad.code = kStatusInvalidDisposition;
                bad.flags = kExceptionNoncontinuable;
                bad.next = record;
                Unhandled(&bad, original);
            }
        }
        if (Rip(ctx) == 0) break;
    }
    Unhandled(record, original);
}

}  // namespace

// ---- the C++ halves of the stubs ----
extern "C" void okaywinrun_raise(uint8_t* ctx) {
    ExceptionRecord record{};
    record.code = static_cast<uint32_t>(Reg(ctx, 1));
    record.flags = static_cast<uint32_t>(Reg(ctx, 2)) & kExceptionNoncontinuable;
    record.address = reinterpret_cast<void*>(Rip(ctx));
    const uint32_t count = static_cast<uint32_t>(Reg(ctx, 8));
    const auto* args = reinterpret_cast<const uint64_t*>(Reg(ctx, 9));
    record.numberParameters = count > 15 ? 15 : count;
    for (uint32_t i = 0; args && i < record.numberParameters; ++i) record.information[i] = args[i];
    Dispatch(&record, ctx);
}

extern "C" void okaywinrun_rtl_raise_exception(uint8_t* ctx) {
    auto* record = reinterpret_cast<ExceptionRecord*>(Reg(ctx, 1));
    record->address = reinterpret_cast<void*>(Rip(ctx));
    Dispatch(record, ctx);
}

// Phase 2 (RtlUnwindEx): walk up from the caller, calling each frame's termination handler, until the target frame;
// there jump to the target IP with RAX = the return value.
[[noreturn]] void DoUnwind(uint8_t* ctx, uint64_t targetFrame, uint64_t targetIp, ExceptionRecord* record, uint64_t returnValue,
                           size_t resumeLeft);

extern "C" void okaywinrun_unwind(uint8_t* ctx) {
    DoUnwind(ctx, Reg(ctx, 1), Reg(ctx, 2), reinterpret_cast<ExceptionRecord*>(Reg(ctx, 8)), Reg(ctx, 9), tResume.size());
}

// The unwind walk from `ctx` (see okaywinrun_unwind); `resumeLeft` says how many recorded resume points it may still use.
[[noreturn]] void DoUnwind(uint8_t* ctx, uint64_t targetFrame, uint64_t targetIp, ExceptionRecord* record, uint64_t returnValue,
                           size_t resumeLeft) {
    ExceptionRecord local{};
    if (!record) {
        local.code = 0xC0000027;  // STATUS_UNWIND
        local.address = reinterpret_cast<void*>(Rip(ctx));
        record = &local;
    }
    record->flags |= kExceptionUnwinding;
    if (!targetFrame) record->flags |= kExceptionExitUnwind;
    for (int depth = 0; depth < 100000; ++depth) {
        alignas(16) uint8_t before[kContextSize];
        std::memcpy(before, ctx, kContextSize);
        void* handler = nullptr;
        void* handlerData = nullptr;
        uint64_t establisher = 0, imageBase = 0;
        RuntimeFunction* fn = nullptr;
        const uint64_t pc = Rip(ctx);
        const bool stepped = StepFrame(ctx, kUnwFlagUHandler, &handler, &handlerData, &establisher, &fn, &imageBase);
        if (TraceSeh()) std::fprintf(stderr, "seh unwind: pc %p fn %p handler %p frame %p (target %p) -> next pc %p\n", reinterpret_cast<void*>(pc),
                                     static_cast<void*>(fn), handler, reinterpret_cast<void*>(establisher), reinterpret_cast<void*>(targetFrame), reinterpret_cast<void*>(Rip(ctx)));
        if (!stepped) {
            // Reached our own code (the dispatcher or an outer unwind that called this handler): go on from there.
            if (resumeLeft > 0) {
                std::memcpy(ctx, tResume[--resumeLeft], kContextSize);
                continue;
            }
            break;
        }
        const bool isTarget = targetFrame && establisher == targetFrame;
        if (handler) {
            if (isTarget) record->flags |= kExceptionTargetUnwind;
            DispatcherContext dc{};
            dc.controlPc = pc;
            dc.imageBase = imageBase;
            dc.functionEntry = fn;
            dc.establisherFrame = establisher;
            dc.targetIp = targetIp;
            dc.contextRecord = before;
            dc.languageHandler = handler;
            dc.handlerData = handlerData;
            ResumeScope resume(before);
            reinterpret_cast<LanguageHandler>(handler)(record, establisher, before, &dc);
        }
        if (isTarget) {
            // The target frame: its registers as they were in its body, then the landing point.
            Reg(before, 0) = returnValue;
            Rip(before) = targetIp;
            okaywinrun_restore_context(before);
        }
        if (Rip(ctx) == 0) break;
    }
    Unhandled(record, ctx);
}

namespace {

void* WINAPI RtlLookupFunctionEntry(uint64_t pc, uint64_t* imageBase, void* /*history*/) {
    uint64_t base = 0;
    RuntimeFunction* fn = LookupFunction(pc, base);
    if (imageBase) *imageBase = base;
    return fn;
}

void* WINAPI RtlVirtualUnwind(uint32_t handlerType, uint64_t imageBase, uint64_t pc, RuntimeFunction* fn, uint8_t* ctx,
                              void** handlerData, uint64_t* establisher, void* /*contextPointers*/) {
    void* data = nullptr;
    uint64_t frame = 0;
    void* handler = VirtualUnwind(handlerType, imageBase, pc, fn, ctx, &data, &frame);
    if (handlerData) *handlerData = data;
    if (establisher) *establisher = frame;
    return handler;
}

// __C_specific_handler: the language handler of C's __try / __except / __finally (Microsoft's "x64 exception
// handling": the handler data is a SCOPE_TABLE, a count and then {BeginAddress, EndAddress, HandlerAddress, JumpTarget}
// image-relative entries, innermost first). In the dispatch pass, a scope that covers the faulting address and has a
// JumpTarget is an __except: HandlerAddress 1 means EXCEPTION_EXECUTE_HANDLER, otherwise it is the filter
// LONG filter(EXCEPTION_POINTERS*, establisher frame); positive unwinds to the JumpTarget with the exception code in
// RAX, negative continues execution, zero searches on. In the unwind pass, a scope without a JumpTarget is a __finally:
// its handler void finally(BOOLEAN abnormal, establisher frame) runs; DispatcherContext.ScopeIndex records how far the
// table was walked, so a handler that is called again resumes after the last scope it ran.
int WINAPI CSpecificHandler(ExceptionRecord* record, uint64_t establisher, uint8_t* context, DispatcherContext* dc) {
    const auto* table = static_cast<const uint32_t*>(dc->handlerData);
    const uint32_t count = table[0];
    const auto* scopes = table + 1;
    const uint64_t pcRva = dc->controlPc - dc->imageBase;
    using Filter = int32_t(WINAPI*)(void*, uint64_t);  // LONG is 32 bits on Windows
    using Finally = void(WINAPI*)(uint8_t, uint64_t);
    if (!(record->flags & (kExceptionUnwinding | kExceptionExitUnwind))) {
        void* pointers[2] = {record, context};  // EXCEPTION_POINTERS
        for (uint32_t i = dc->scopeIndex; i < count; ++i) {
            const uint32_t begin = scopes[4 * i], end = scopes[4 * i + 1], handler = scopes[4 * i + 2], target = scopes[4 * i + 3];
            if (pcRva < begin || pcRva >= end || target == 0) continue;
            const int32_t verdict = handler == 1 ? 1 : reinterpret_cast<Filter>(dc->imageBase + handler)(pointers, establisher);
            if (verdict < 0) return kDispositionContinueExecution;
            if (verdict > 0) {
                // Unwind to the __except block: from the exception's own context (the dispatcher recorded it), with the
                // exception code in RAX, as RtlUnwindEx would.
                alignas(16) uint8_t start[kContextSize];
                std::memcpy(start, tResume.empty() ? context : tResume.back(), kContextSize);
                DoUnwind(start, establisher, dc->imageBase + target, record, record->code, tResume.empty() ? 0 : tResume.size() - 1);
            }
        }
        return kDispositionContinueSearch;
    }
    const uint64_t targetRva = dc->targetIp - dc->imageBase;
    for (uint32_t i = dc->scopeIndex; i < count; ++i) {
        const uint32_t begin = scopes[4 * i], end = scopes[4 * i + 1], handler = scopes[4 * i + 2], target = scopes[4 * i + 3];
        if (pcRva < begin || pcRva >= end) continue;
        // Unwinding to a target inside this very scope (an __except of this frame): stop, the target takes over.
        if ((record->flags & kExceptionTargetUnwind) && target != 0 && targetRva == target) return kDispositionContinueSearch;
        if (target != 0) continue;  // an __except scope: nothing to run while unwinding
        dc->scopeIndex = i + 1;
        reinterpret_cast<Finally>(dc->imageBase + handler)(1, establisher);
    }
    return kDispositionContinueSearch;
}

void* WINAPI SetUnhandledExceptionFilter(void* filter) {
    void* before = reinterpret_cast<void*>(gUnhandledFilter);
    gUnhandledFilter = reinterpret_cast<UnhandledFilter>(filter);
    return before;
}

void* WINAPI AddVectoredExceptionHandler(uint32_t first, void* handler) {
    if (!handler) return nullptr;
    std::lock_guard<std::mutex> lock(gVectoredLock);
    auto& l = VectoredHandlers();
    auto h = reinterpret_cast<VectoredHandler>(handler);
    // The handle given back is the node's address in the list (stable while it is there).
    auto it = first ? l.insert(l.begin(), h) : l.insert(l.end(), h);
    return &*it;
}
uint32_t WINAPI RemoveVectoredExceptionHandler(void* handle) {
    std::lock_guard<std::mutex> lock(gVectoredLock);
    auto& l = VectoredHandlers();
    for (auto it = l.begin(); it != l.end(); ++it)
        if (&*it == handle) { l.erase(it); return 1; }
    return 0;
}

void WINAPI RtlRestoreContext(uint8_t* ctx, void* /*record*/) { okaywinrun_restore_context(ctx); }

const Export kSehExports[] = {
    {"kernel32.dll", "RaiseException", reinterpret_cast<void*>(&okaywinrun_raise_stub)},
    {"kernel32.dll", "AddVectoredExceptionHandler", reinterpret_cast<void*>(&AddVectoredExceptionHandler)},
    {"kernel32.dll", "RemoveVectoredExceptionHandler", reinterpret_cast<void*>(&RemoveVectoredExceptionHandler)},
    {"kernel32.dll", "RtlCaptureContext", reinterpret_cast<void*>(&okaywinrun_rtl_capture_context)},
    {"kernel32.dll", "RtlUnwindEx", reinterpret_cast<void*>(&okaywinrun_unwind_stub)},
    {"kernel32.dll", "RtlLookupFunctionEntry", reinterpret_cast<void*>(&RtlLookupFunctionEntry)},
    {"kernel32.dll", "RtlVirtualUnwind", reinterpret_cast<void*>(&RtlVirtualUnwind)},
    {"kernel32.dll", "RtlRestoreContext", reinterpret_cast<void*>(&RtlRestoreContext)},
    {"kernel32.dll", "SetUnhandledExceptionFilter", reinterpret_cast<void*>(&SetUnhandledExceptionFilter)},
    {"ntdll.dll", "RtlCaptureContext", reinterpret_cast<void*>(&okaywinrun_rtl_capture_context)},
    {"ntdll.dll", "RtlUnwindEx", reinterpret_cast<void*>(&okaywinrun_unwind_stub)},
    {"ntdll.dll", "RtlLookupFunctionEntry", reinterpret_cast<void*>(&RtlLookupFunctionEntry)},
    {"ntdll.dll", "RtlVirtualUnwind", reinterpret_cast<void*>(&RtlVirtualUnwind)},
    {"ntdll.dll", "RtlRestoreContext", reinterpret_cast<void*>(&RtlRestoreContext)},
    {"ntdll.dll", "RtlRaiseException", reinterpret_cast<void*>(&okaywinrun_rtl_raise_stub)},
    {"ntdll.dll", "__C_specific_handler", reinterpret_cast<void*>(&CSpecificHandler)},
    {"kernel32.dll", "__C_specific_handler", reinterpret_cast<void*>(&CSpecificHandler)},
    {"msvcrt.dll", "__C_specific_handler", reinterpret_cast<void*>(&CSpecificHandler)},
};
const RegisterExports<sizeof(kSehExports) / sizeof(kSehExports[0])> gSehExports(kSehExports);

}  // namespace
}  // namespace okaywinrun
