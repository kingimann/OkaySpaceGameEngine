#pragma once

// The machine okay-cc compiles for (okay-cc --target). x86-64 Linux is the default; AArch64 Linux
// uses OkayCodegen's ARM64 back end (tools/okaycodegen/arm64/). The preprocessor, the lowering
// (calling convention, va_list) and the object and executable writers read it. Set once, before
// anything is compiled (like setForceExceptions and setCommandLineMacros).
namespace okaycc {

enum class Target { X64, Arm64 };

inline Target& targetRef() {
    static Target t = Target::X64;
    return t;
}
inline Target target() { return targetRef(); }
inline void setTarget(Target t) { targetRef() = t; }

}  // namespace okaycc
