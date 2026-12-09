#pragma once
// The text of a declaration as OkayScript writes it: a type, a function's signature, a struct with its fields, an
// enum with its cases. Shared by the language server's hover (Lsp.cpp) and `okayscript doc` (Doc.hpp), so both show a
// declaration the same way. Moved out of Lsp.cpp unchanged (design note 114). Our own code.
#include "Check.hpp"

#include <string>
#include <vector>

namespace okayscript {
namespace native {

std::string TypeRefText(const TypeRef* t);                  // `List<int>`, `ptr<char>`, `(int) => bool`; null is "void"
std::string ModeWord(ParamMode m);                          // "ref ", "own " or ""
std::string TypeParams(const std::vector<TypeParam>& tps);  // "<T, U>" or ""
// `public function Name<T>(ref int a) -> R throws E`; a method's is `Owner.Name(..)` when `owner` is given.
std::string Signature(const FuncDecl& f, const std::string& owner = "");
std::string PropertyText(const PropertyDecl& p);            // `public double Area { get set }`
std::string StructWord(const StructDecl& d);                // "struct", "class" or "shareable class"
std::string StructText(const StructDecl& d);                // the struct with its fields and properties
std::string VariantText(const EnumDecl& e, const VariantDecl& v);  // `Shape.Circle(double r)`
std::string EnumText(const EnumDecl& e);                    // the enum with its cases

}  // namespace native
}  // namespace okayscript
