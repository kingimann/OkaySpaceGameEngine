#pragma once
// `dynamic` in the script VM (LANGUAGE_COMPLETENESS L-88, design note 236): the native okay.dynamic's value, with its
// rules, for the typed number model of `okayscript script`. A dynamic is null, a bool, a long, a double, a string, a list
// of dynamic values or a map from string keys to dynamic values that keeps the order its keys were added in, as
// natively. In the VM it is a box: a map {"__dynamic": its kind (0 null .. 6 map), "v": what it holds}; a list holds the
// boxes of its items, and a map holds "v" (each key's box) and "keys" (the keys in the order they were added).
//
// The language's forms on it are the native compiler's (okayscript/native/src/Check.cpp, "dynamic values"): a value where
// a dynamic is wanted becomes one (From), `as` both ways (Cast), `d[i]` and `d["key"]` (Index*), operators (Binary,
// Negate: a plain value beside a dynamic becomes one first), `foreach` (LoopItems), `print(d)` (its JSON text), and the
// methods of okay.dynamic's struct (Method). ParseJson reads JSON text by RFC 8259 with the native reader's rules and
// messages (okayscript/okay/json.okay Reader, okay/dynamic.okay JsonValue): a mistake throws okay.dynamic's
// JsonError.Invalid(line, column, reason). Only the standalone value (okayscript::Value) has these; the engine's rules
// never make one. Written for this project from our own okay/dynamic.okay and okay/json.okay; no code of another project.
#include "okayscript/Token.hpp"
#include "okayscript/Value.hpp"
#include <string>
#include <vector>

namespace okayscript {
template <class V> class BasicInterpreter;

namespace dyn {

/// Whether v is a dynamic (a box). "__dynamic" sorts before the box's other keys ("keys", "v"), so it is the first: one
/// compare, not a search (this is on the paths of every operator, `as`, `[ ]` and method call of a map).
inline bool IsDynamic(const Value& v) {
    const ValueMap* m = v.MapPtr();
    return m && !m->empty() && m->begin()->first.size() == 9 && m->begin()->first == "__dynamic";
}
/// IsDynamic out of line, for the paths off the machine's fast ones (text beside a dynamic, AppendSlot's long form;
/// design note 241): more inline calls of IsDynamic made the -O1 build stop inlining it on the hot `x[i]` read.
bool HoldsDynamic(const Value& v);
/// The dynamic that holds v: a dynamic as it is, a bool, a whole number (a long; an unsigned long past the longs a
/// double, as FromUnsigned), a float or a double (a double), text (a string). Anything else is OS2002, as natively.
Value From(const Value& v);
/// A null dynamic, an empty list, an empty map.
Value Null();
Value EmptyList();
Value EmptyMap();
/// The value's JSON text, with no spaces (ToJson), added to `out`.
void AppendJson(const Value& d, std::string& out);
/// `a op b` with a dynamic on one side or both: + - * / % and the comparisons.
Value Binary(Tok op, const Value& a, const Value& b);
/// `-d`.
Value Negate(const Value& d);
/// `d as type` (bool, string_view, a whole number type, float, double, dynamic).
Value Cast(const Value& d, const std::string& type);
/// `d.Name(args)`: okay.dynamic's methods.
Value Method(const Value& d, const std::string& name, std::vector<Value>& args);
/// `d[i]` / `d["key"]` read; `place`: the object of an assignment (`d["a"]["b"] = v`), which adds a missing key as null
/// and makes a null a map, as natively AtKey does.
Value IndexRead(const Value& d, const Value& index, bool place = false);
/// `d[i] = v` / `d["key"] = v`.
void IndexWrite(const Value& d, const Value& v, const Value& index);
/// `d[i] op= v`: the new value.
Value IndexCompound(const Value& d, const Value& index, const Value& rhs, Tok op);
/// What `foreach (v in d)` walks: a list's items or a map's values, in order (a panic for anything else).
Value LoopItems(const Value& d);

} // namespace dyn

/// ParseJson, DescribeJsonError, DynamicList, DynamicMap, `dynamic()`, PrintDynamic and the From functions as the
/// script VM's builtins (installed by InstallLibraryModules).
void InstallDynamic(BasicInterpreter<Value>& in);

} // namespace okayscript
