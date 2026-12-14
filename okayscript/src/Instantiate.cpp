// The interpreter core instantiated for the standalone value (okayscript::Value), plus the core's non-template parts.
#include "okayscript/detail/Interpreter.ipp"
#include "okayscript/Interpreter.hpp"
#include <unordered_map>

namespace okayscript {

template class BasicRuntime<Value>;
template class BasicArgs<Value>;
template class BasicInterpreter<Value>;

unsigned char TypeKind(const std::string& t) {
    // The C++-style names (owner, 2026-12-04): `signed char`, `unsigned int` ... are two words; the parser gives the
    // whole name here, and DeclKindAhead also asks for `signed` / `unsigned` alone (a whole number, whatever follows).
    // Each number type has its own kind (2026-12-08); the engine's rules read them through CoarseKind.
    static const std::unordered_map<std::string, unsigned char> k = {
        {"int", KI32}, {"long", KI64}, {"short", KI16}, {"signed", KInt}, {"unsigned", KInt},
        {"signed char", KI8}, {"unsigned char", KU8}, {"unsigned short", KU16}, {"unsigned int", KU32},
        {"unsigned long", KU64},
        {"float", KF32}, {"double", KF64}, {"char", KChar},
        {"bool", KBool}, {"string", KString}, {"string_view", KString}};
    auto it = k.find(t);
    return it == k.end() ? (unsigned char)KAny : it->second;
}
const char* RemovedTypeWord(const std::string& w) {
    // The names OkayScript had before 2026-12-04 and what to write instead (scripts/okayscript_migrate_types.py
    // rewrites source files; `decimal` was a C# word the VM took as `double`).
    static const std::unordered_map<std::string, const char*> k = {
        {"i8", "signed char"}, {"i16", "short"}, {"i32", "int"}, {"i64", "long"},
        {"u8", "unsigned char"}, {"u16", "unsigned short"}, {"u32", "unsigned int"}, {"u64", "unsigned long"},
        {"f32", "float"}, {"f64", "double"}, {"str", "string_view"}, {"String", "string"},
        {"isize", "long"}, {"usize", "unsigned long"},
        {"sbyte", "signed char"}, {"byte", "unsigned char"}, {"ushort", "unsigned short"}, {"uint", "unsigned int"},
        {"ulong", "unsigned long"}, {"decimal", "double"}};
    auto it = k.find(w);
    return it == k.end() ? nullptr : it->second;
}
std::string RemovedTypeMessage(const std::string& w) {
    const char* now = RemovedTypeWord(w);
    return "`" + w + "` is not a type in OkayScript any more: write `" + (now ? now : "?") + "`";
}
const char* KindName(unsigned char k, bool exact) {
    if (exact) {
        switch (k & 0x0F) {
            case KI8: return "a signed char"; case KI16: return "a short"; case KI32: return "an int";
            case KI64: return "a long"; case KU8: return "an unsigned char"; case KU16: return "an unsigned short";
            case KU32: return "an unsigned int"; case KU64: return "an unsigned long"; case KF32: return "a float";
            case KF64: return "a double"; case KChar: return "a char"; default: break;
        }
    }
    switch (CoarseKind(k)) { case KInt: return "an int"; case KFloat: return "a float"; case KBool: return "a bool";
                             case KString: return "a string"; default: return "a variable"; }
}

std::string Arity::Describe() const {
    auto args = [](int n) { return std::to_string(n) + (n == 1 ? " argument" : " arguments"); };
    if (max < 0) return min == 0 ? std::string("any number of arguments") : "at least " + args(min);
    if (min == max) return args(min);
    return std::to_string(min) + " to " + std::to_string(max) + " arguments";
}

} // namespace okayscript
