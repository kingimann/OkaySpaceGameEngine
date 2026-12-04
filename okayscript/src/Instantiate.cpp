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
    static const std::unordered_map<std::string, unsigned char> k = {
        {"int", KInt}, {"long", KInt}, {"short", KInt}, {"signed", KInt}, {"unsigned", KInt},
        {"signed char", KInt}, {"unsigned char", KInt}, {"unsigned short", KInt}, {"unsigned int", KInt},
        {"unsigned long", KInt},
        {"float", KFloat}, {"double", KFloat},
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
const char* KindName(unsigned char k) {
    switch (k & 0x0F) { case KInt: return "an int"; case KFloat: return "a float"; case KBool: return "a bool";
                        case KString: return "a string"; default: return "a variable"; }
}

std::string Arity::Describe() const {
    auto args = [](int n) { return std::to_string(n) + (n == 1 ? " argument" : " arguments"); };
    if (max < 0) return min == 0 ? std::string("any number of arguments") : "at least " + args(min);
    if (min == max) return args(min);
    return std::to_string(min) + " to " + std::to_string(max) + " arguments";
}

} // namespace okayscript
