#pragma once
// The checked program's types as OkayCodegen debug types (okaycodegen::DebugType, ir/ir.hpp), for the DWARF .debug_info
// of an executable (tools/okaycodegen/obj/debug_info.hpp): numbers, bool, char, float and double as base types; structs
// with their fields; a class as a pointer to its object (the 16-byte header, then the fields); plain enums with their
// cases; an enum with data as a union of its tag and one struct per case; arrays; ptr<T>; string_view and slices as
// {data, length}; List, string and the other library types as the structs they are. Written from the DWARF 5 standard
// (sections 5.1 to 5.7) and the layouts of design notes 2, 22, 29 and 38. Our own code.
#include "Check.hpp"

#include "ir/ir.hpp"

#include <map>
#include <string>
#include <vector>

namespace okayscript {
namespace native {

class DebugTypeTable {
public:
    DebugTypeTable(const Program& p, std::vector<okaycodegen::DebugType>& out) : P(p), out_(out) {}
    // The index of t's debug type in `out` (made on first use), or -1 for a type a debugger can't show (void, a type
    // parameter).
    int Of(const Type* t);

private:
    const Program& P;
    std::vector<okaycodegen::DebugType>& out_;
    std::map<const Type*, int> memo_;
    std::map<std::string, int> bases_;
    int Base(const std::string& name, int size, int encoding);
    int Add(const okaycodegen::DebugType& t);
    int PointerTo(int elem);
    int Pair(const std::string& name, int first, const std::string& firstName, int second, const std::string& secondName);
};

}  // namespace native
}  // namespace okayscript
