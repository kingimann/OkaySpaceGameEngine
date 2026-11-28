// f({}) for a non-deduced parameter of a function template, here a static member function template
// (round 35; Script/EngineApiInternal.hpp's method(.., {}, {}, ..): "brace initializer is not an expression").
#include <cstdio>
#include <string>
#include <vector>
#include <functional>
struct Type { int k = 0; static Type Of(int v) { return Type{v}; } };
struct M { std::string name; std::vector<Type> types; std::vector<std::string> names; Type ret; std::function<int(int)> fn; std::string doc; bool pure = false; };
struct Ctx {
  std::vector<M> ms;
  const Type tInt = Type::Of(4);
  template <class Fn>
  static M method(std::string n, std::vector<Type> types, std::vector<std::string> names, Type ret, Fn fn, std::string doc) {
    M m; m.name = std::move(n); m.types = std::move(types); m.names = std::move(names); m.ret = ret; m.fn = fn; m.doc = std::move(doc); return m;
  }
  void Bind();
};
void Ctx::Bind() {
  {
    int base = 3;
    auto viewOf = [](int v) { return v * 10; };
    ms.push_back(method("a", {Type::Of(1), tInt}, {"x", "y"}, tInt, [viewOf](int v) { return viewOf(v) + 1; }, "doc a"));
    M get = method("GetView", {}, {}, tInt, [viewOf, base](int v) { return viewOf(v) * 2 + base; }, "doc b");
    get.pure = true;
    ms.push_back(std::move(get));
  }
}
int main() {
  Ctx c; c.Bind();
  for (auto &m : c.ms) printf("%s %d %d %d %d %s %d\n", m.name.c_str(), (int)m.types.size(), (int)m.names.size(), m.ret.k, m.fn(5), m.doc.c_str(), m.pure);
  return 0;
}
