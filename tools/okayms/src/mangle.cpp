// MSVC decorated names of functions, methods and types.
// Moved out of compile.cpp unchanged (docs/engine/modularization_plan.md, batch T1).
#include "compile_internal.hpp"

namespace okayms {
namespace compiler {
// MSVC decorated names, from the public decoration rules: '?' name '@'
// namespace '@@YA' return-type argument-types '@Z'. H is int, X is void,
// A in front of a type is a reference. Written here, not copied.
std::vector<std::pair<Type, Type>>& memptr_types() {
    static std::vector<std::pair<Type, Type>> types;
    return types;
}

std::vector<MemFnType>& memfn_types() {
    static std::vector<MemFnType> types;
    return types;
}

const std::vector<FuncType>*& func_types_for_names() {
    static const std::vector<FuncType>* types = nullptr;
    return types;
}

std::string cxx_type(const Type& type, const std::vector<StructDef>* structs) {
    const std::vector<FuncType>* fts = func_types_for_names();
    if (type.func_id >= 0 && type.pointers == 1 && !type.is_ref && type.memfn < 0 && fts != nullptr &&
        static_cast<size_t>(type.func_id) < fts->size() && !(*fts)[static_cast<size_t>(type.func_id)].member) {
        // A pointer to a function (Round 44): P6A (pointer to a function, the one x64 calling convention), the result
        // (?A before a class returned by value, as for a function's own result), the parameters (X for none, else each
        // and @, or Z after a ... list) and Z. From the public decoration rules. Before, the function's type was left out
        // ("PEAH", a pointer to int), so f(int (*)(int)) and f(int (*)(int, int)) were one signature and
        // is_invocable<F&, ...> for two lambdas that decay to function pointers was one class instance.
        const FuncType& ft = (*fts)[static_cast<size_t>(type.func_id)];
        std::string out = "P6A";
        if (ft.ret.base == 3 && ft.ret.pointers == 0 && !ft.ret.is_ref) out += "?A";
        out += cxx_type(ft.ret, structs);
        if (ft.params.empty()) return out + (ft.vararg ? "ZZ" : "XZ");
        for (const Type& p : ft.params) out += cxx_type(p, structs);
        return out + (ft.vararg ? "ZZ" : "@Z");
    }
    if (type.memfn >= 0 && type.memfn < static_cast<int>(memfn_types().size()) && !type.is_ref && type.pointers == 1) {
        // R (C::*)(P...) (Round 31): P8, the class's name and @@, E (a 64-bit this), A or B (this not const or const),
        // A (the calling convention), the result (?A before a class), the parameters (X for none, else each and @),
        // and Z. Written from the public decoration rules; not compared with MSVC output.
        const MemFnType& mf = memfn_types()[static_cast<size_t>(type.memfn)];
        std::string cls = cxx_type(mf.cls, structs);
        if (!cls.empty() && (cls[0] == 'U' || cls[0] == 'V' || cls[0] == 'T')) cls = cls.substr(1);
        std::string out = "P8" + cls + "E" + (mf.is_const ? "B" : "A") + "A";
        if (mf.ret.base == 3 && mf.ret.pointers == 0 && !mf.ret.is_ref) out += "?A";
        out += cxx_type(mf.ret, structs);
        if (mf.params.empty()) out += "X";
        else {
            for (const Type& param : mf.params) out += cxx_type(param, structs);
            out += "@";
        }
        return out + "Z";
    }
    if (type.memptr >= 0 && type.memptr < static_cast<int>(memptr_types().size()) && !type.is_ref && type.pointers == 0) {
        // T C::* (Round 30): P, E for 64-bit, Q and the class's name (as for a class type, without its U/V letter),
        // then the member's type; R instead of Q for a const member type (`const T C::*`, Round 31), as B instead of A
        // marks a pointer to const. Written from the public decoration rules; not compared with MSVC output.
        const auto& mp = memptr_types()[static_cast<size_t>(type.memptr)];
        std::string cls = cxx_type(mp.first, structs);
        if (!cls.empty() && (cls[0] == 'U' || cls[0] == 'V' || cls[0] == 'T')) cls = cls.substr(1);
        // (A parameter's leading const is kept in pconst by the parameter reader.)
        const bool const_member = (mp.second.is_const && mp.second.pointers == 0) || type.pconst;
        return std::string(const_member ? "PER" : "PEQ") + cls + cxx_type(mp.second, structs);
    }
    if (type.is_ref) {
        // On x64 a reference is "AEA" (the E is the 64-bit pointer mark).
        Type inner = type;
        inner.is_ref = false;
        inner.rref = false;
        if (type.rref && type.pointers == 0) return std::string("$$QEA") + cxx_type(inner, structs);  // T&&
        return std::string(type.pconst && type.pointers == 0 ? "AEB" : "AEA") + cxx_type(inner, structs);
    }
    if (type.pointers > 0) {
        Type inner = type;
        --inner.pointers;
        const std::string ptr = type.pconst && type.pointers == 1 ? "PEB" : "PEA";
        if (inner.pointers == 0 && !inner.pdims.empty()) {
            // A pointer to an array (Round 39): Y, the number of dimensions, each dimension, then the element type
            // (numbers in the public decoration form: 1 to 10 as one digit 0 to 9, others as hexadecimal digits A to P
            // and '@'). Written from the public decoration rules; not compared with MSVC output.
            auto num = [](long long v) {
                if (v >= 1 && v <= 10) return std::string(1, static_cast<char>('0' + v - 1));
                std::string hex;
                for (unsigned long long u = static_cast<unsigned long long>(v); u != 0; u >>= 4)
                    hex.insert(hex.begin(), static_cast<char>('A' + (u & 15u)));
                return hex + "@";
            };
            std::string out = ptr + "Y" + num(static_cast<long long>(inner.pdims.size()));
            for (int d : inner.pdims) out += num(d);
            inner.pdims.clear();
            return out + cxx_type(inner, structs);
        }
        return ptr + cxx_type(inner, structs);
    }
    if (type.base == 0) return "X";
    if (type.base == 2) return type.is_bool ? "_N" : type.is_unsigned ? "E" : type.signed_char ? "C" : "D";
    if (type.base == 4) return type.is_unsigned ? "G" : "F";
    if (type.base == 5) return "M";
    if (type.base == 6) return "N";
    if (type.base == 3 && structs != nullptr && type.struct_id >= 0 &&
        type.struct_id < static_cast<int>(structs->size())) {
        const StructDef& def = (*structs)[static_cast<size_t>(type.struct_id)];
        // U is struct, T is union, V is class; then the name and "@@".
        return std::string(def.is_union ? "T" : def.is_class ? "V" : "U") + def.symname() + "@@";
    }
    if (type.base == 1 && type.enum_id >= 0 && type.enum_id < static_cast<int>(enum_names().size()))
        return "W4" + enum_names()[static_cast<size_t>(type.enum_id)] + "@@";  // an enumeration of int
    if (type.wide) return type.is_unsigned ? "_K" : "_J";
    if (type.long_word) return type.is_unsigned ? "K" : "J";  // long and unsigned long (Round 35)
    return type.is_unsigned ? "I" : "H";
}

// The name part of a decorated name: "f@" for a function f, and the operator code for an operator function
// ("??H" for operator+, from the public MSVC decoration table: ?4 = ?5 >> ?6 << ?7 ! ?8 == ?9 != ?A [] ?B
// conversion ?C -> ?D * ?E ++ ?F -- ?G - ?H + ?I & ?K / ?L % ?M < ?N <= ?O > ?P >= ?Q , ?R () ?S ~ ?T ^ ?U |
// ?V && ?W || ?X *= ?Y += ?Z -= ?_0 /= ?_1 %= ?_2 >>= ?_3 <<= ?_4 &= ?_5 |= ?_6 ^=, and ?2 new ?3 delete ?_U new[]
// ?_V delete[]). The result of an operator
// is "?" and the code, with no '@' after it.
std::string name_part(const std::string& name) {
    if (name.compare(0, 8, "operator") != 0 || name.size() == 8) return name + "@";
    static const char* const table[][2] = {
        {"=", "?4"}, {">>", "?5"}, {"<<", "?6"}, {"!", "?7"}, {"==", "?8"}, {"!=", "?9"}, {"[]", "?A"},
        {"->", "?C"}, {"*", "?D"}, {"++", "?E"}, {"--", "?F"}, {"-", "?G"}, {"+", "?H"}, {"&", "?I"},
        {"/", "?K"}, {"%", "?L"}, {"<", "?M"}, {"<=", "?N"}, {">", "?O"}, {">=", "?P"}, {",", "?Q"},
        {"()", "?R"}, {"~", "?S"}, {"^", "?T"}, {"|", "?U"}, {"&&", "?V"}, {"||", "?W"}, {"*=", "?X"},
        {"+=", "?Y"}, {"-=", "?Z"}, {"/=", "?_0"}, {"%=", "?_1"}, {">>=", "?_2"}, {"<<=", "?_3"},
        {"&=", "?_4"}, {"|=", "?_5"}, {"^=", "?_6"}};
    const std::string rest = name.substr(8);
    if (rest.compare(0, 5, " conv") == 0) return "?B";
    // The allocation functions (Round 42; the same public table: ?2 new, ?3 delete, ?_U new[], ?_V delete[]).
    if (rest == " new") return "?2";
    if (rest == " delete") return "?3";
    if (rest == " new[]") return "?_U";
    if (rest == " delete[]") return "?_V";
    for (const auto& entry : table)
        if (rest == entry[0]) return entry[1];
    return name + "@";
}

// ?name@Class@@ access-letter this-qualifiers calling-convention return
// parameters @Z. The access letter is Q/A/I for public/private/protected
// and U/E/M for the same three when the function is virtual. "EAA" is a
// 64-bit non-const this pointer and the one calling convention; "EBA" is a
// const this pointer.
std::string cxx_method_symbol(const std::vector<StructDef>& structs, const StructDef& owner, const Method& m) {
    char letter = m.access;
    if (m.is_virtual) letter = m.access == 'A' ? 'E' : m.access == 'I' ? 'M' : 'U';
    if (m.is_static) {
        // ?g@P@@SAHH@Z: S, C or K for a public, private or protected static member, then the
        // calling convention, with no this qualifier.
        std::string st = "?" + (m.tsym.empty() ? name_part(m.name) : m.tsym + "@") + owner.symname() + "@@";
        st += m.access == 'A' ? 'C' : m.access == 'I' ? 'K' : 'S';
        st += "A";
        if (m.ret.base == 3 && m.ret.pointers == 0 && !m.ret.is_ref) st += "?A";
        st += cxx_type(m.ret, &structs);
        if (m.params.empty()) st += "X";
        else {
            for (const Type& param : m.params) st += cxx_type(param, &structs);
            st += "@";
        }
        return st + "Z";
    }
    if (m.name == "<ctor>" || m.name == "<dtor>") {
        // ??0 is a constructor and ??1 a destructor. There is no return type: '@' stands where it
        // would be.
        // A constructor template instance is ??$?0H@S@@...: the template arguments follow ??$?0.
        std::string special = (m.name == "<ctor>" && !m.tsym.empty() ? "?" + m.tsym + "@" :
                               std::string(m.name == "<ctor>" ? "??0" : "??1")) + owner.symname() + "@@";
        special += letter;
        special += "EAA@";
        if (m.params.empty()) special += "X";
        else {
            for (const Type& param : m.params) special += cxx_type(param, &structs);
            special += "@";
        }
        return special + "Z";
    }
    std::string out = "?" + (m.tsym.empty() ? name_part(m.name) : m.tsym + "@") + owner.symname() + "@@";
    out += letter;
    out += m.is_const ? "EBA" : "EAA";
    if (m.ret.base == 3 && m.ret.pointers == 0 && !m.ret.is_ref) out += "?A";
    out += cxx_type(m.ret, &structs);
    if (m.params.empty()) out += "X";
    else {
        for (const Type& param : m.params) out += cxx_type(param, &structs);
        out += "@";
    }
    out += "Z";
    return out;
}

// The scalar deleting destructor, ??_G: the function a virtual destructor's table slot holds. It
// takes this and a flag word, runs the destructor, frees the memory when the flag is non-zero and
// returns this. Written from the public MSVC decoration description.
std::string sdd_symbol(const StructDef& owner, const Method& m) {
    const char letter = m.access == 'A' ? 'E' : m.access == 'I' ? 'M' : 'U';
    return "??_G" + owner.symname() + "@@" + letter + "EAAPEAXI@Z";
}

std::string cxx_symbol(const std::string& ns, const std::string& name, const Type& ret, const std::vector<Type>& params,
                       const std::vector<StructDef>* structs) {
    std::string out = "?" + name_part(name) + (ns.empty() ? "" : ns + "@") + "@YA";
    if (ret.base == 3 && ret.pointers == 0 && !ret.is_ref) out += "?A";
    out += cxx_type(ret, structs);
    if (params.empty()) out += "X";
    else {
        for (const Type& param : params) out += cxx_type(param, structs);
        out += "@";
    }
    out += "Z";
    return out;
}


}  // namespace compiler
}  // namespace okayms
