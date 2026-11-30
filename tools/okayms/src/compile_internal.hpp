#pragma once
// The C and C++ compiler's shared pieces: tokens, types, the syntax tree, the tables of structs, globals and
// functions, and the declarations of the functions one part of the compiler calls in another.
// Moved out of compile.cpp unchanged (docs/engine/modularization_plan.md, batch T1).
#include "okayms/compile.hpp"
#include "okayms/unwind.hpp"

#include <array>
#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <unordered_map>

namespace okayms {
namespace compiler {
enum Tok {
    TEnd, TIdent, TNumber, TString,
    TLParen, TRParen, TLBrace, TRBrace, TSemi, TComma, TStar, TAmp,
    TPlus, TMinus, TSlash, TPercent, TAssign, TEq, TNe, TLt, TGt, TLe, TGe,
    TPlusPlus, TMinusMinus, TPlusEq, TMinusEq, TStarEq, TSlashEq, TPercentEq, TQuestion,
    TAndAnd, TOrOr, TNot, TLBrack, TRBrack, TDot, TArrow, TEllipsis, TColon, TColonColon,
    TInt, TVoid, TChar, TIf, TElse, TWhile, TFor, TDo, TSwitch, TCase, TDefault, TBreak, TContinue, TReturn,
    TStruct, TUnion, TEnum, TTypedef, TUnsigned, TSigned, TLong, TShort, TDeclspec,
    TSizeof, TConst, TStatic, TGoto, TFloat, TDouble, TNamespace, TTilde,
    // Bit operators. A '>>' is two adjacent TGt tokens (so A<B<int>> still closes twice) and the parser
    // joins them into TShr / TShrEq where an operator is expected.
    TPipe, TCaret, TShl, TShr, TAndEq, TOrEq, TXorEq, TShlEq, TShrEq
};

struct Token {
    Tok kind = TEnd;
    std::string text;
    uint64_t number = 0;
    // 0 for an integer, 5 for a float literal, 6 for a double literal.
    int real = 0;
    // Type of an integer literal ([lex.icc]): 0 int, 1 unsigned int, 2 long long, 3 unsigned long long.
    int ity = 0;
    // An integer literal with one `l` suffix that fits 32 bits (2L, 5ul): of type long or unsigned long ([lex.icon] 3;
    // Round 35).
    bool long_lit = false;
    // Line of the preprocessed text, counted from 1.
    int line = 0;
    // The #pragma pack value in force where the token stands (0: the default alignment); a class defined here aligns no
    // member more than this.
    int pack = 0;
    // A '>' written directly after another '>' (no space), used to read '>>' and '>>='.
    bool adj = false;
    // The word `inline` stood in front of this token (the word itself is dropped): the function that follows is an inline
    // function, one copy per file.
    bool inl = false;
    // Namespace names in front of this name were dropped (std::filesystem::path is read as path): it names something in
    // a namespace, so a local variable of the same name does not hide it.
    bool nsq = false;
    // The namespace names that were dropped in front of it ("okay::crypto" for okay::crypto::Sha256): used to choose
    // between classes of one name in different namespaces.
    std::string qual;
    // A scoped enumerator `E::X` (one token) written `C::E::X`: C (Round 39). Two enumerations named E in two classes
    // keep their own values (Parser::scoped_enumerator_value).
    std::string enum_owner;
    // `thread_local` was written here: the token is `static` and the variable gets storage per thread.
    bool tls = false;
    // `explicit` was written in front of this name (a constructor's name; Round 35): the constructor is not used for
    // implicit conversions ([class.conv.ctor] 1).
    bool expl = false;
};

// The names of the enumerations read so far (Type::enum_id indexes it).
inline std::vector<std::string>& enum_names() {
    static std::vector<std::string> names;
    return names;
}

struct Type;
// The pointer-to-member types read so far (Type::memptr indexes it): the class, then the member's type.
std::vector<std::pair<Type, Type>>& memptr_types();
// The pointer-to-member-function types read so far (Type::memfn indexes it; Round 31), for their decorated names.
struct MemFnType;
std::vector<MemFnType>& memfn_types();
// The function types of the file being compiled (Type::func_id indexes it; Round 44), so that cxx_type can decorate a
// pointer to a function (P6A, the result, the parameters, Z). Set by compile_c while its parser lives, else null.
struct FuncType;
const std::vector<FuncType>*& func_types_for_names();

struct Type {
    int pointers = 0;
    // 0 void, 1 int, 2 char, 3 struct or union, 4 short
    int base = 1;
    int array_len = -1;
    // Dimensions after the first. int a[2][3][4][5] stores 3, 4, 5 here.
    std::vector<int> more;
    // A pointer to an array ([dcl.ptr], [dcl.array]; Round 39): `T (*p)[N][M]` has pointers 1 and pdims {N, M}. The
    // dimensions belong to what the innermost pointer points at: peeling the last pointer gives the array T[N][M]
    // (peel_array), and a two-dimensional array used as a value is a pointer to its first row (array_decay).
    std::vector<int> pdims;
    // While a function template's parameter types are read (a pattern): the first array length written as a value
    // parameter, `T (&a)[N]`, as that parameter's index; -1 otherwise. A call deduces N from the argument's length
    // ([temp.deduct.type] 8, `T[i]`; Round 39: std::begin and std::end of an array).
    int len_marker = -1;
    int struct_id = -1;
    int func_id = -1;
    // A class template argument pattern while a template's parameter types are read (index into
    // the pattern table), or -2 for a name that cannot be deduced (typename T::type).
    int tpat = -1;
    int bits = -1;
    int bit_off = 0;
    bool is_unsigned = false;
    bool is_const = false;
    // A parameter or return type written `const T&` or `const T*`: the target is const. Only decorated names and
    // overload choice look at it.
    bool pconst = false;
    bool is_ref = false;
    // `T&&` with a class (or template) T: an rvalue reference; is_ref is set too. It binds to a temporary or to the
    // result of std::move, and takes part in the choice of a move constructor or a move assignment.
    bool rref = false;
    // bool: one byte holding 0 or 1 (base 2, unsigned). A conversion to it compares with zero.
    bool is_bool = false;
    // long long, unsigned long long, __int64: a base 1 integer that is 8 bytes wide and lives in rax.
    bool wide = false;
    // Written `long` (one `long`, not long long; Round 35): a 32-bit integer on Windows x64 (LLP64) as int is, but a type
    // of its own for decorated names (J and K; MSVC writes H and I for int and unsigned int).
    bool long_word = false;
    // Written `signed char` (Round 35): a type of its own beside char and unsigned char ([basic.fundamental] 1), decorated
    // C (char is D, unsigned char E).
    bool signed_char = false;
    // An enumeration (its values are int here): its index in enum_names(), or -1. The decorated name of the type is
    // W4 name @@ (the public MSVC rule), so a template instance for an enumeration is not the one for int.
    int enum_id = -1;
    bool is_enum() const { return enum_id >= 0; }
    // A function parameter pack (Rest... rest) while a template's parameter types are read.
    bool pack = false;
    // A placeholder return type ([dcl.spec.auto]): 1 `auto`, 2 `decltype(auto)`; 0 a written type. The function's
    // body is read once to learn the type of its first return (parse_function_body), then the type is replaced.
    int deduce = 0;
    // A pointer to a data member ([dcl.mptr], `T C::*`; Round 30): its index in memptr_types(), or -1. The value is an
    // int: the member's offset in C, and -1 for a null member pointer (Microsoft's representation for a class without
    // virtual bases, from Round 31; Round 30 kept the offset plus one and 0 for null).
    int memptr = -1;
    // A pointer to a member function ([dcl.mptr], `R (C::*)(P...)`; Round 31): its index in memfn_types(), or -1. The
    // type is also a function pointer (pointers 1, func_id) whose first parameter is `C*`: the value is the address of
    // the function, or of a thunk that makes the virtual call (Microsoft's representation for a class with one base or
    // none), and 0 for null.
    int memfn = -1;
    bool pointer() const { return pointers > 0; }
    bool is_array() const { return array_len >= 0; }
    bool is_func() const { return func_id >= 0; }
};

// A template argument: a type or a value. In a pattern (a specialization or a function template's
// parameter type) a value that is a template parameter has marker set to the parameter's index.
struct TArg {
    bool is_value = false;
    long long value = 0;
    Type type{};
    int marker = -1;
    // A parameter pack (typename... Ts): the types it stands for ([temp.variadic]).
    bool is_pack = false;
    std::vector<Type> pack;
    // In a specialization's pattern, a pack argument ending in `Rest...`: the index of the
    // specialization's own pack parameter Rest, which takes the arguments left over; else -1.
    int rest = -1;
};

struct FuncType {
    Type ret{};
    std::vector<Type> params;
    bool vararg = false;
    bool member = false;  // a non-static member function's signature: params[0] is `this` (FuncDecl::member)
};

// How a function gives back a class result (Microsoft's "x64 calling convention" page, return values; Round 41).
// A function that is not a member (or a static member) returns a class of 1, 2, 4 or 8 bytes in RAX and a bigger one
// through a hidden pointer, the first argument. A non-static member function returns every class through a hidden
// pointer passed after `this`, the second argument. Either way the function gives the pointer back in RAX.
// mem: the result goes through memory and the code treats it as an object there (the function's sret).
// small: a member function's class that fits a register: the code computes it in RAX as any small class, and only the
// call and the return go through the hidden pointer (the function's sret_small).
struct ClassResult {
    bool mem = false;
    bool small = false;
    bool hidden() const { return mem || small; }
};
inline ClassResult class_result(const Type& ret, bool member, bool fits) {
    ClassResult r;
    if (ret.base != 3 || ret.pointers != 0 || ret.is_ref) return r;
    r.mem = !fits;
    r.small = fits && member;
    return r;
}
// The argument slot (0 is RCX, 1 RDX, ...) of the hidden result pointer, and of parameter p (params[0] is `this` for
// a member function).
inline int hidden_slot(bool member) { return member ? 1 : 0; }
inline int arg_slot(int p, bool hidden, bool member) { return hidden && p >= hidden_slot(member) ? p + 1 : p; }

struct MemFnType {
    Type cls{};
    Type ret{};
    std::vector<Type> params;  // without the object parameter
    bool is_const = false;     // R (C::*)(P...) const
};

struct Field {
    std::string name;
    Type type{};
    int offset = 0;
    // A default member initializer ([class.mem]): the token where its expression starts, or -1.
    // `T x{};` has no expression and gives zero (init_zero).
    int init_at = -1;
    // `T x{a, b};`: init_at is the first argument, and the list ends at the '}'.
    bool init_braced = false;
    bool init_zero = false;
    // `T x = {a, b};`: init_at is the '{' itself; an array or aggregate member is filled element by element.
    bool init_aggr = false;
    // `alignas(N) T x;` ([dcl.align]; Round 39): the member's alignment is at least N. 0 when none was written.
    int align_req = 0;
    // A member of a virtual base (Round 40, [class.mi] 4): its index in the class's StructDef::vbases, and its offset in
    // that base's subobject (vb_rel). `offset` is then its place in a complete object of the class only; the code
    // generator finds the subobject through the object's virtual base table (vbptr). -1: not one.
    int vb = -1;
    int vb_rel = 0;
};

struct Node;

// A member function. The first parameter of the compiled function is an
// implicit pointer to the object, named "this".
struct Method {
    std::string name;
    // Internal function name ("C::f/1") and the MSVC decorated symbol.
    std::string qname;
    std::string symbol;
    Type ret{};
    std::vector<Type> params;
    std::vector<std::string> param_names;
    bool is_virtual = false;
    bool pure = false;
    bool is_const = false;
    bool has_body = false;
    // Defined outside its class (`T C::f() {}`): one definition for the program. A member defined inside the class body is
    // an inline function: every file that includes the class gets its own copy (internal symbol).
    bool out_of_class = false;
    int slot = -1;
    // 'A' private, 'I' protected, 'Q' public: the MSVC access letters.
    char access = 'Q';
    // The class that declared the function.
    int owner = -1;
    // Token index of the body's '{' (or of the ':' that starts a constructor's
    // initializer list) until the body has been compiled.
    size_t body_at = 0;
    // Where the body's '{' was, kept after the body is compiled (body_at is then cleared).
    size_t tok_body = 0;
    // Template parameter names of an out-of-class definition (template <typename U> U S<U>::f()).
    std::vector<std::string> ool_names;
    // A constructor or destructor the compiler made because a member or base
    // needs one. It has no tokens.
    bool implicit = false;
    // An `explicit` constructor ([class.conv.ctor] 1; Round 35): not a converting constructor.
    bool is_explicit = false;
    // The implicit copy constructor: copies the base and each member.
    bool implicit_copy = false;
    // The implicit move constructor (Round 37, [class.copy.ctor] 8, 14): implicit_copy is set too, and each base and
    // member is made from an rvalue of the source's part (its move constructor when it has one).
    bool implicit_move = false;
    // The implicit copy or move assignment operator (Round 37, [class.copy.assign] 2, 4, 12): each base and member is
    // assigned by its own operator= (from an rvalue for the move form, params[0].rref), the others by their bytes.
    bool implicit_assign = false;
    // An inherited constructor (Round 34, [class.inhctor.init]): the base inherit_sid is made by its constructor
    // with these parameters, then the other members as the implicit default constructor makes them.
    int inherit_sid = -1;
    // A static member function: no this, decorated with S/C/K instead of the Q/A/I letters.
    bool is_static = false;
    // The decorated spelling of a member function template instance's name ("$add@H"), else empty.
    std::string tsym;
    // Default arguments ([dcl.fct.default]): defaults[i] is the expression for parameter i, or an empty Block.
    std::vector<Node> defaults;
    // Round 29, multiple inheritance ([class.mi]): a function reached through a base that is not at offset 0 of the
    // class whose list holds this entry. A direct call passes the object's address plus this_adj, as a pointer to
    // this_sid (-1: the owner); a virtual call reads the table pointer at vt_adj (the base subobject whose table holds
    // the slot) and passes that address, as a pointer to vt_sid (-1: the owner). Both are 0 for the first base.
    int this_adj = 0;
    int this_sid = -1;
    int vt_adj = 0;
    int vt_sid = -1;
    // Round 40, virtual bases ([class.mi] 4): a function reached through a virtual base subobject. this_vb (a class id,
    // -1: none) is the virtual base whose subobject a direct call starts from (this_adj is then the offset inside it); vt_vb
    // the one whose subobject's table holds the slot of a virtual call (vt_rel the offset of that table pointer inside
    // it). Where that subobject is depends on the whole object, so a call finds it through the virtual base table.
    int this_vb = -1;
    int vt_vb = -1;
    int vt_rel = 0;
};

// A static data member, or a constant (static const integral, an enumerator) of a class.
struct StaticMem {
    Type type{};
    std::string symbol;  // the global that holds it (not for a constant)
    bool has_const = false;
    long long cval = 0;
};

struct StructDef {
    std::string name;
    // Declared (`class X;`, or named after `struct`) and not yet defined: only pointers and references to it can be
    // made ([basic.def], [class.name]). The definition fills this same entry.
    bool incomplete = false;
    // The name in decorated symbols when it differs from name (a class template instance Box<H>
    // is ?$Box@H there).
    std::string sym_name;
    const std::string& symname() const { return sym_name.empty() ? name : sym_name; }
    std::vector<Field> fields;
    int size = 0;
    int align = 1;
    bool is_union = false;
    bool is_class = false;
    // True for a class, or any struct with a base class or member functions.
    bool cxx = false;
    // The first base ([class.derived]): with several, the first one with virtual functions (it shares the class's
    // address and its table is the class's own, as in the Microsoft x64 layout), else the first one written.
    int base = -1;
    // Every direct base in declaration order (Round 29): its class, its offset in this class, and where its fields
    // are in `fields` (the bases' fields come first, then this class's own from base_fields on).
    struct BaseInfo {
        int sid = -1;
        int off = 0;
        size_t f0 = 0;
        size_t f1 = 0;
    };
    std::vector<BaseInfo> bases;
    int bases_size = 0;  // the end of the last base: this class's own fields start here (before alignment)
    // The tables of the bases that are not at offset 0 and have virtual functions (one per such base subobject, the
    // ones nested in them included): where the table pointer is, the subobject's class, the slots (an override in this
    // class is an adjustor thunk), the destructor's slot (-1: none) and the table's symbol.
    struct SecTable {
        int off = 0;
        int sid = -1;
        std::vector<std::string> slots;
        int dtor_slot = -1;
        std::string sym;
        // Round 40: a table inside a virtual base's subobject (vb: that base's class id, vb_rel: the table pointer's
        // offset inside it; off is set when the class is complete). Its slots that a class outside that base overrides
        // keep their final overrider here (ovr, one per slot; an empty target keeps the base's own entry), so a class
        // derived further makes the adjustor thunks again for its own layout.
        int vb = -1;
        int vb_rel = 0;
        struct Ovr {
            std::string target;  // the overrider's symbol (empty: none)
            int owner = -1;      // its class (thunk names, access)
            int x_vb = -1;       // the virtual base its object is in (-1: the class's non-virtual part)
            int rel = 0;         // its object's offset there
            char access = 'Q';
        };
        std::vector<Ovr> ovr;
    };
    std::vector<SecTable> sec_tables;
    size_t base_fields = 0;
    bool poly = false;
    std::vector<Method> methods;
    // The bases named by `using Base::Base;` in the class body (Round 34, [class.inhctor.init]): their constructors
    // are inherited when the class is complete.
    std::vector<std::string> inherit_ctors;
    // Symbol of the function in each virtual slot. Empty for a pure virtual.
    std::vector<std::string> vtable;
    std::string vtable_sym;
    // typedef and using names declared inside the class (typename C::name).
    std::map<std::string, Type> tdefs;
    // Static data members and class-scope constants, by name (ISO/IEC 14882 [class.static.data]).
    std::map<std::string, StaticMem> statics;
    // A lambda's closure class: the captured variables kept by reference. The field holds the address; a use of
    // the name reads through it.
    std::set<std::string> ref_caps;
    // Arrays a closure captured by reference (Round 38): the member holds the first element's address, and this is the
    // array's own type, so a range for over the name in the lambda knows its length ([expr.prim.lambda.capture] 12).
    std::map<std::string, Type> ref_arrays;
    std::set<std::string> ref_members;  // `T& name;` members: also in ref_caps (the field holds an address)
    // The class template and the arguments of an instance, for deduction through Node<T>.
    std::string tmpl;
    std::vector<TArg> targs;
    // Anonymous struct and union members (`union { struct { DWORD Low; LONG High; }; long long Quad; }`,
    // [class.union.anon] and the Microsoft anonymous struct): the hidden fields that hold them. Their members are
    // named as members of this class (lookup goes through the hidden field).
    std::vector<std::string> anon_fields;
    // The class this one is nested in (-1 at namespace scope). Classes are kept under their plain names, so two nested
    // classes of one name (Outer1::Entry and Outer2::Entry) are told apart by it: a name used inside a class finds the
    // class nested there first (find_struct), and members of a nested class are decorated with the outer class too.
    int parent = -1;
    // The namespace the class was declared in ("okay::crypto"; empty at global scope). Classes are kept by their plain
    // names; when two at namespace scope share one, the later one is decorated Name@ns (ns_dup) and lookups prefer the
    // one of the namespace written in front of the name, then the one of the namespace being read.
    std::string ns;
    bool ns_dup = false;
    // A local class written in a member function of a class: that class, whose static members its member functions
    // name by their plain names ([class.local], [basic.lookup.unqual] 8). -1 otherwise.
    int local_in = -1;
    // A class defined in a function body (Round 30): its member functions name the function's static locals.
    bool local_fn = false;
    // Declared in an anonymous namespace ([namespace.unnamed]): its members are this file's own (Round 36).
    bool in_anon = false;
    // A lambda's closure class written in an inline function (Round 37): the enclosing function's symbol and the
    // lambda's number in it, the same in every file. Its member functions' static locals are then one object in the
    // program ([dcl.inline] 6, [expr.prim.lambda.closure] 1-2), named from this. Empty otherwise.
    std::string inline_key;
    // A local class: the locals of the function body it was defined in (Round 34; only compared, never read).
    const void* local_body = nullptr;
    // A lambda's closure class that captured `this` ([expr.prim.lambda.capture] 10): the class of the member function the
    // lambda was written in. The pointer is the closure's field "__this"; names of that class's members used in the
    // body are read through it.
    int lam_outer = -1;
    // Any lambda's closure class written in a member function: that class. Its static members are found from the body
    // without a capture ([expr.prim.lambda.closure] 13, names are looked up in the enclosing scopes).
    int lam_scope = -1;
    // A lambda's closure class: the token of its '['. A function whose result is deduced is read twice (once to learn the
    // type of its first return, then for real), so a lambda it returns makes two closure classes from the same tokens and
    // with the same members (Round 39: see Parser::same_lambda_closure).
    int lam_tok = -1;
    // `struct alignas(N) C { ... };` ([dcl.align]; Round 39): the class's alignment is at least N. 0 when none.
    int align_req = 0;
    // Virtual bases (Round 40, [class.mi] 4-6, [class.base.init] 13): every virtual base of the class, direct or
    // reached through any base, once each, in the order they are made (depth first, left to right). Not in `bases`.
    // A class with any has a pointer of its own to a virtual base table (vbptr, the field "__vptrvb" at offset vbptr):
    // entry 0 is minus vbptr, entry k + 1 the offset from the vbptr to vbases[k] (Microsoft's public description of the
    // vbtable; own layout otherwise). vb_off[k] is where vbases[k] is in a complete object; nv_size and nv_align are the
    // size and alignment of the rest, which is what a class derived from this one holds of it.
    std::vector<int> vbases;
    std::vector<int> direct_vbases;
    std::vector<int> vb_off;
    int vbptr = -1;
    int nv_size = 0;
    int nv_align = 1;
    // The table pointers a constructor of a complete object stores first: (offset in the object, table symbol).
    std::vector<std::pair<int, std::string>> vbptr_stores;
};

struct Global {
    std::string name;
    Type type{};
    bool bss = true;
    bool is_static = false;
    uint32_t init = 0;
    std::vector<uint8_t> init_bytes;
    // A virtual function table: read-only data, one ADDR64 slot per entry.
    bool vtable = false;
    std::vector<std::string> slots;
    // Pointers in the initial data (a string literal's address): offset in the data and the
    // symbol it points to, filled by an ADDR64 relocation.
    std::vector<std::pair<uint32_t, std::string>> addr_relocs;
    // Some of its value is stored at startup (__okay_init) or on first use (a static local): its bytes are not its
    // value, so even a const one is never read as a compile-time constant.
    bool dynamic = false;
    // A virtual table: the type information object of its class, whose address is in the slot just before the first
    // function (the table pointer of an object points at the first function). Empty for none.
    std::string rtti;
    // A virtual table: the offset of the subobject that points at it inside the whole object, kept in the slot before
    // the type information (Round 29; dynamic_cast finds the whole object with it). 0 for a class's own table.
    long long top_off = 0;
    // thread_local ([basic.stc.thread]): kept in the .tls$ section, one copy per thread made by the Windows loader from
    // the image's TLS template; reached through the thread's TLS array (gs:[0x58]) and _tls_index.
    bool tls = false;
    // `extern T name;` ([basic.def] 2.3): declared here, defined in another file; no storage, an undefined symbol. A
    // definition later in the same file takes its place.
    bool external = false;
    // A section of its own (Round 35): the variable's bytes go into a section of this name, one per variable
    // (".CRT$XCU": a pointer to the file's start-up function, found by the program's main through the .CRT$XCA and
    // .CRT$XCZ markers; PE/COFF specification, "Grouped Sections"). Empty for the usual .data, .bss or .tls$.
    std::string section;
    // One object for the whole program (Round 36): a static local of an inline function and its guard. It goes into a
    // COMDAT section of its own ("pick any", selection 2; PE/COFF specification, "COMDAT Sections"), named the same in
    // every object, so the linker keeps one copy and every file's code uses it ([dcl.inline] 6: "a static local
    // variable in an inline function with external linkage always refers to the same object"). Before, each object had
    // its own (Tags::Custom() changed in one file was not seen from another).
    bool comdat = false;
};

inline Type peel_array(const Type& type) {
    Type elem = type;
    if (elem.array_len >= 0) {
        if (elem.more.empty()) elem.array_len = -1;
        else {
            elem.array_len = elem.more.front();
            elem.more.erase(elem.more.begin());
        }
        return elem;
    }
    if (elem.pointers > 0) --elem.pointers;
    if (elem.pointers == 0 && !elem.pdims.empty()) {
        // *p of `T (*p)[N][M]`: the array T[N][M].
        elem.array_len = elem.pdims.front();
        elem.more.assign(elem.pdims.begin() + 1, elem.pdims.end());
        elem.pdims.clear();
    }
    return elem;
}

// An array used as a value ([conv.array] 1): a pointer to its first element. The first element of `T a[N][M]` is the
// row T[M], so the result is `T (*)[M]` (Round 39; before, the row's length stayed on the pointer type and its size was
// that of M pointers).
inline Type array_decay(const Type& type) {
    Type elem = peel_array(type);
    if (elem.is_array() && elem.pointers == 0 && elem.pdims.empty()) {
        elem.pdims.push_back(elem.array_len);
        elem.pdims.insert(elem.pdims.end(), elem.more.begin(), elem.more.end());
        elem.array_len = -1;
        elem.more.clear();
    }
    elem.pointers += 1;
    return elem;
}

struct Node {
    enum Kind {
        Block, Return, If, While, For, Do, Switch, Case, Break, Continue, ExprStmt,
        IntLit, StringLit, Name, Unary, Binary, Assign, Call, Index, Field,
        Ternary, Goto, Label
    } kind = Block;
    std::string text;
    uint64_t number = 0;
    Tok op = TEnd;
    Type type{};
    int32_t offset = 0;
    bool imported = false;
    // Line of the preprocessed text where a statement starts. 0 is unknown.
    int line = 0;
    // A name read by the parser: the parser's count of declared locals (Local::seq) at that point, or -1. Of two locals
    // of one name the code generator takes one declared before the name was read ([basic.scope.pdecl], Round 30).
    int vis = -1;
    // An argument of a call that is a by-value class object the caller made (Round 37): the name of the exception record
    // that destroys it if an exception leaves the statement before the call. Once every argument is evaluated, just
    // before the call, the code generator marks the record handed over (kind 5): from then on the callee owns the
    // object and destroys it ([expr.call] 7; Microsoft's x64 convention).
    std::string handoff;
    std::vector<Node> kids;
};

// A part of a static initializer that is not a constant: stored at run time (Parser::dyn_leaf_stmts).
struct DynLeaf {
    int at = 0;
    Type type{};
    Node value{};
};

struct Local {
    std::string name;
    Type type{};
    int32_t offset = 0;
    bool is_static = false;
    bool is_const = false;
    std::string symbol;
    int reg = 0;
    // 0 is the parameter scope. A nested block uses a higher number.
    int scope = 0;
    // `const int k = 8;` / `constexpr int k = 8;` in a function: an integer constant ([expr.const]), usable as an array
    // length or template argument; cval is its value in the type's width.
    bool has_cval = false;
    uint64_t cval = 0;
    // `const float k = 0.5f;` / `constexpr double d = 2.0;`: a floating constant (Round 39), its bits in cval. Only a
    // lambda that reads it without a capture uses this (it stays a variable everywhere else).
    bool float_cval = false;
    // When it was declared: the parser's running count of declared locals (place_local), 0 for one made otherwise.
    // A name read before it (Node::vis) does not mean it (Round 30).
    int seq = 0;
    // Round 45: the bytes it holds in the frame (its size when it was placed), and whether its lifetime has ended and the
    // bytes were given back for a later local (Parser::release_local: the end of its block, or of the statement whose
    // temporary it was). The frame is the deepest offset of all locals, no longer the last one's.
    int32_t bytes = 0;
    bool released = false;
};

// The frame bytes the locals take: the deepest of their offsets (Round 45: later locals can take the bytes of earlier
// ones whose lifetimes ended, so the last local is not always the deepest).
inline int locals_extent(const std::vector<Local>& locals) {
    int used = 0;
    for (const Local& l : locals)
        if (-l.offset > used) used = -l.offset;
    return used;
}

struct FuncDecl {
    std::string name;
    Type ret{};
    std::vector<Type> params;
    std::vector<std::string> param_names;
    bool imported = false;
    bool exported = false;
    bool defined = false;
    bool is_static = false;
    // An inline function ([dcl.inline] 6: one function in every file that defines it; a member written in its class, a
    // function written `inline`, a template instance), not one with internal linkage (`static`, an anonymous namespace):
    // its static locals are one object in the program (Round 36; see Global::comdat).
    bool is_inline = false;
    bool vararg = false;
    // A non-static member function: params[0] is `this` (Round 41: its class result goes through a hidden pointer
    // passed after `this`, class_result).
    bool member = false;
    bool sret = false;
    // A member function's class result that fits a register (ClassResult::small): sret_off holds the hidden pointer.
    bool sret_small = false;
    // Default arguments, as for Method::defaults.
    std::vector<Node> defaults;
    std::string symbol;
    int func_id = -1;
    int sret_off = 0;
    int param_base = 0;
    Node body;
    std::vector<Local> locals;
    // Which parameters are references. In params they are pointers (that is what is passed);
    // the body sees them as references again.
    std::vector<bool> param_ref;
    // The function returns a reference: ret is then a pointer and a call is dereferenced.
    bool ret_ref = false;
    int nparams = 0;
    int max_args = 0;
    // First and last line of the body (the braces), for the line table.
    int line = 0;
    int end_line = 0;
    // An adjustor thunk (Round 29): no body; the code subtracts thunk_adj from rcx, which holds `this` (also when the
    // target returns a class through memory: its hidden pointer comes after `this`, Round 41), and jumps to thunk_target.
    std::string thunk_target;
    int thunk_adj = 0;
    // A virtual call thunk (Round 31, the value of &C::f for a virtual f): the code reads the table pointer at
    // thunk_vptr in the object (rcx) and jumps to the function in slot thunk_vslot. -1: not one.
    int thunk_vslot = -1;
    int thunk_vptr = 0;
    // A declaration whose symbol is written as a weak external ("PE Format", Auxiliary Format 3: Weak Externals) with
    // this symbol as its alternate (Round 42): the global allocation functions a new- or delete-expression calls
    // (`operator new` with `malloc` behind it). A definition of the symbol in any object of the program takes its place
    // ([replacement.functions] 2); without one the call reaches the alternate. Empty: an ordinary external.
    std::string weak_default;
    // fits: the result type fits a register (fits_register).
    void set_result(bool fits) {
        const ClassResult r = class_result(ret, member, fits);
        sret = r.mem;
        sret_small = r.small;
    }
    int slot_of(int p) const { return arg_slot(p, sret || sret_small, member); }
};

// Where the lines of the preprocessed text came from, for the line table.
struct LineSource {
    bool enabled = false;
    const std::vector<std::pair<int, int>>* origin = nullptr;
    const std::vector<std::string>* files = nullptr;
};


// ---- Functions one part of the compiler calls in another (the definitions are in the named file) ----

struct Gen;

// preprocess.cpp
// A ' at i of s is a digit separator (50'000'000, 0x7F'FF; [lex.icon] 1, [lex.ppnumber]), not the start of a character
// literal: it stands between two hex digits inside a number that starts with a decimal digit.
inline bool is_digit_separator(const std::string& s, size_t i) {
    if (i == 0 || i + 1 >= s.size() || s[i] != '\'') return false;
    if (!std::isxdigit(static_cast<unsigned char>(s[i - 1])) || !std::isxdigit(static_cast<unsigned char>(s[i + 1])))
        return false;
    size_t start = i;
    while (start > 0 && (std::isalnum(static_cast<unsigned char>(s[start - 1])) || s[start - 1] == '\'' ||
                         s[start - 1] == '_'))
        --start;
    return std::isdigit(static_cast<unsigned char>(s[start])) != 0;
}
std::string strip_comments(const std::string& in);
bool read_file(const std::string& path, std::string* text);

// lex.cpp
std::vector<Token> lex(const std::string& text, std::string* error);
bool is_assign_op(Tok op);
bool is_compound_op(Tok op);

// mangle.cpp
std::string cxx_type(const Type& type, const std::vector<StructDef>* structs = nullptr);
std::string cxx_method_symbol(const std::vector<StructDef>& structs, const StructDef& owner, const Method& m);
std::string sdd_symbol(const StructDef& owner, const Method& m);
std::string cxx_symbol(const std::string& ns, const std::string& name, const Type& ret, const std::vector<Type>& params,
                       const std::vector<StructDef>* structs = nullptr);

// const_fold.cpp
uint64_t const_norm(uint64_t v, const Type& t);
Type const_common(const Type& a, const Type& b);
double lit_double(const Node& n);
bool const_convert(const Node& lit, const Type& to, uint64_t* bits);
bool fold_fp_binary(Tok op, const Node& l, const Node& r, Node* out);
bool fold_int_binary(Tok op, const Node& l, const Node& r, Node* out, std::string* err);

// parse_call.cpp
bool has_effects(const Node& node);

// optimize.cpp
bool address_taken(const Node& node, const std::string& name);
bool modified_in_place(const Node& node, const std::string& name);
bool ref_bound(const Node& node, const std::string& name, const std::set<std::string>& ref_locals);
void prop_node(Node* node, std::map<std::string, uint64_t>* known, const std::set<std::string>* shadowed,
               const std::map<std::string, Type>* ltypes);
void inline_node(Node* node, const std::vector<FuncDecl>& funcs);
void walk_inline(Node* node, FuncDecl* caller, const std::vector<FuncDecl>& funcs, Gen& gen, int* seq);

// emit.cpp
bool emit_functions(std::vector<FuncDecl>& funcs, const std::vector<StructDef>& structs,
                    const std::vector<Global>& globals, const std::vector<FuncType>& func_types, bool optimize,
                    int opt_level, const LineSource& line_source, std::string* error, CompileOutput* out);

}  // namespace compiler
}  // namespace okayms
