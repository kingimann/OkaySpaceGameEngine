// okay-winrun's msvcrt: _setjmp / longjmp (msvcrt.hpp says how the C runtime files were written).
//
// Written from Microsoft's documentation of setjmp / longjmp and the x64 jmp_buf layout in its setjmp.h documentation
// (_JUMP_BUFFER: Frame, Rbx, Rsp, Rbp, Rsi, Rdi, R12, R13, R14, R15, Rip, MxCsr, FpCsr, Spare, then Xmm6 .. Xmm15: the
// registers the x64 calling convention says a function must keep), and "x64 calling convention" (RCX, RDX arguments;
// RAX result). MinGW's setjmp() calls _setjmp(buffer, frame). longjmp puts the saved registers back and returns from
// that _setjmp a second time with the value given (1 when it is 0). It does not run the termination handlers or C++
// destructors of the frames it leaves (Microsoft's own longjmp unwinds them; C programs, which most setjmp users are,
// have none). Our own code.
#include "winrun.hpp"

extern "C" {
int okaywinrun_crt_setjmp(void* buffer, void* frame);
[[noreturn]] void okaywinrun_crt_longjmp(void* buffer, int value);
}

// Both are called in the Microsoft x64 convention (buffer in RCX, frame or value in RDX).
__asm__(
    ".text\n"
    ".globl okaywinrun_crt_setjmp\n"
    ".type okaywinrun_crt_setjmp, @function\n"
    "okaywinrun_crt_setjmp:\n"
    "    movq %rdx, 0x00(%rcx)\n"      // Frame
    "    movq %rbx, 0x08(%rcx)\n"
    "    leaq 8(%rsp), %rax\n"
    "    movq %rax, 0x10(%rcx)\n"      // Rsp as the caller sees it after the return
    "    movq %rbp, 0x18(%rcx)\n"
    "    movq %rsi, 0x20(%rcx)\n"
    "    movq %rdi, 0x28(%rcx)\n"
    "    movq %r12, 0x30(%rcx)\n"
    "    movq %r13, 0x38(%rcx)\n"
    "    movq %r14, 0x40(%rcx)\n"
    "    movq %r15, 0x48(%rcx)\n"
    "    movq (%rsp), %rax\n"
    "    movq %rax, 0x50(%rcx)\n"      // Rip: the return address
    "    stmxcsr 0x58(%rcx)\n"
    "    fnstcw 0x5c(%rcx)\n"
    "    movdqu %xmm6, 0x60(%rcx)\n"
    "    movdqu %xmm7, 0x70(%rcx)\n"
    "    movdqu %xmm8, 0x80(%rcx)\n"
    "    movdqu %xmm9, 0x90(%rcx)\n"
    "    movdqu %xmm10, 0xa0(%rcx)\n"
    "    movdqu %xmm11, 0xb0(%rcx)\n"
    "    movdqu %xmm12, 0xc0(%rcx)\n"
    "    movdqu %xmm13, 0xd0(%rcx)\n"
    "    movdqu %xmm14, 0xe0(%rcx)\n"
    "    movdqu %xmm15, 0xf0(%rcx)\n"
    "    xorl %eax, %eax\n"
    "    ret\n"
    ".size okaywinrun_crt_setjmp, .-okaywinrun_crt_setjmp\n"
    ".globl okaywinrun_crt_longjmp\n"
    ".type okaywinrun_crt_longjmp, @function\n"
    "okaywinrun_crt_longjmp:\n"
    "    movl %edx, %eax\n"
    "    testl %eax, %eax\n"
    "    jnz 1f\n"
    "    movl $1, %eax\n"
    "1:\n"
    "    movq 0x08(%rcx), %rbx\n"
    "    movq 0x18(%rcx), %rbp\n"
    "    movq 0x20(%rcx), %rsi\n"
    "    movq 0x28(%rcx), %rdi\n"
    "    movq 0x30(%rcx), %r12\n"
    "    movq 0x38(%rcx), %r13\n"
    "    movq 0x40(%rcx), %r14\n"
    "    movq 0x48(%rcx), %r15\n"
    "    ldmxcsr 0x58(%rcx)\n"
    "    fldcw 0x5c(%rcx)\n"
    "    movdqu 0x60(%rcx), %xmm6\n"
    "    movdqu 0x70(%rcx), %xmm7\n"
    "    movdqu 0x80(%rcx), %xmm8\n"
    "    movdqu 0x90(%rcx), %xmm9\n"
    "    movdqu 0xa0(%rcx), %xmm10\n"
    "    movdqu 0xb0(%rcx), %xmm11\n"
    "    movdqu 0xc0(%rcx), %xmm12\n"
    "    movdqu 0xd0(%rcx), %xmm13\n"
    "    movdqu 0xe0(%rcx), %xmm14\n"
    "    movdqu 0xf0(%rcx), %xmm15\n"
    "    movq 0x10(%rcx), %rsp\n"
    "    jmpq *0x50(%rcx)\n"
    ".size okaywinrun_crt_longjmp, .-okaywinrun_crt_longjmp\n");

namespace okaywinrun {
namespace {

const Export kJmp[] = {
    {"msvcrt.dll", "_setjmp", reinterpret_cast<void*>(&okaywinrun_crt_setjmp)},
    {"msvcrt.dll", "_setjmpex", reinterpret_cast<void*>(&okaywinrun_crt_setjmp)},
    {"msvcrt.dll", "longjmp", reinterpret_cast<void*>(&okaywinrun_crt_longjmp)},
};
const RegisterExports<3> gJmp(kJmp);

}  // namespace
}  // namespace okaywinrun
