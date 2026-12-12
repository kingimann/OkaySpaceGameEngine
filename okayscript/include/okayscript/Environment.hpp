#pragma once
// Variable kinds: what a typed declaration (`int x`, `const string s`) may hold. The scopes themselves are
// BasicEnvironment in Runtime.hpp. Rules taken from the engine's OkayScriptVM: blocks (if/while/for bodies) do NOT open
// a new scope; a function call does. Assigning a name that no scope holds creates a global. Reading a name nobody
// defined gives 0 (the engine's null).
#include <string>
#include "okayscript/TypeNames.hpp"   // RemovedTypeWord, RemovedTypeMessage (shared with the native compiler)

namespace okayscript {

/// `int`/`float`/`bool`/`string` convert on assignment (an int drops its fraction) or fail with an error;
/// `const`/`readonly` cannot change after they are set; `static` is shared by every run of the same source;
/// `var` holds anything.
///
/// Since 2026-12-08 a declaration's kind names its exact number type (KI8 ... KChar: the native compiler's types).
/// The engine's rules see each as the kind it belongs to (CoarseKind: a whole-number type is KInt, float and double are
/// KFloat, char holds anything), so they are unchanged; the typed number model of `okayscript script`
/// (Limits::nativeNumbers) converts to the exact type and checks its range (detail/TypedNumbers.hpp). KInt and KFloat
/// themselves stay for bytecode files made before.
enum VarKind : unsigned char {
    KAny = 0, KInt = 1, KFloat = 2, KBool = 3, KString = 4,
    KI8 = 5, KI16 = 6, KI32 = 7, KI64 = 8, KU8 = 9, KU16 = 10, KU32 = 11, KU64 = 12, KF32 = 13, KF64 = 14, KChar = 15,
    KConst = 0x10, KStatic = 0x20
};

/// The engine-rule kind of a kind (its low four bits): KInt for every whole-number type, KFloat for float and double,
/// KAny for char; the others as they are.
inline unsigned char CoarseKind(unsigned char kind) {
    const unsigned char k = (unsigned char)(kind & 0x0F);
    if (k >= KI8 && k <= KU64) return KInt;
    if (k == KF32 || k == KF64) return KFloat;
    if (k == KChar) return KAny;
    return k;
}
/// `kind` with its type made the engine-rule one (CoarseKind), its const and static flags kept.
inline unsigned char CoarseKindWithFlags(unsigned char kind) {
    return (unsigned char)((kind & 0xF0) | CoarseKind(kind));
}
/// Whether the kind names an exact number type (KI8 ... KChar).
inline bool IsExactNumberKind(unsigned char kind) { return (kind & 0x0F) >= KI8; }

/// The kind for a type name ("int", "double", "string", "unsigned int", ...); KAny for any other word.
unsigned char TypeKind(const std::string& typeWord);
/// "an int", "a float", "a bool", "a string" or "a variable" (the engine's rules); with `exact`, the type's own name
/// for an exact number kind ("an unsigned char", "a double").
const char* KindName(unsigned char kind, bool exact = false);
/// The item type of a `List<T>` or `Map<K, V>` declaration in one byte (design note 131): 0 when there is nothing to
/// check (not a list or map, or a list of a type the VM does not check), else 0x40, plus 0x20 for a map, plus the kind
/// of T (V for a map; KAny = any). detail::TypedCollection converts and checks a value with it.
/// The same byte for a `T?` (design note 138: `long? best`, a `T?` parameter or field): 0x80 plus the kind of T (KAny for
/// a class, a struct or a list). detail::OptionalValue makes the value a `T?`.
constexpr unsigned char kOptionalItems = 0x80;
/// In a list's or map's item byte (and in the kind given to CollectionItems): its items are a `T?` of that kind
/// (`List<long?>`, `Map<string, P?>`; design note 192, bytecode format 1.6).
constexpr unsigned char kOptionalListItems = 0x10;
/// The item byte of a `dynamic` declaration, parameter, field or result (design note 236): the value given becomes a
/// dynamic (dyn::From). The optional bit and the list bit together, which no other type gives.
constexpr unsigned char kDynamicValue = 0xC0;
/// The kind of a `List<dynamic>`'s items or a `Map<K, dynamic>`'s values (design note 241), as given to CollectionItems
/// and kept in ValueList::itemKind / ValueMap::valueKind: each item put in becomes a dynamic (dyn::From). Its item
/// byte is itself, plus 0x20 for a map (0xD0, 0xF0: the optional, list and `T?`-item bits together, which no other
/// type gives; bytecode format 1.10).
constexpr unsigned char kDynamicItems = 0xD0;
inline unsigned char CollectionItems(unsigned char kind, bool isMap) {
    if (kind == kDynamicItems) return (unsigned char)(kDynamicItems | (isMap ? 0x20 : 0));
    return (kind == 0 && !isMap) ? (unsigned char)0 : (unsigned char)(0x40 | (isMap ? 0x20 : 0) | (kind & 0x1F));
}

} // namespace okayscript
