// for (auto .. : {e1, e2}) with the first element a call, a temporary of a named type or a string
// literal ([stmt.ranged] p1, [dcl.init.list] p5; round 35: Browser/Script.cpp,
// Render/ModelImportCharacter.cpp).
#include <cstdio>
#include <string>
#include <utility>
struct Clips { std::string crouch = "c1", prone = "p1"; };
int main() {
  for (const auto &c : {std::make_pair("NONE", 0), std::make_pair("CAPTURING_PHASE", 1), std::make_pair("AT_TARGET", 2)})
    printf("%s=%d\n", c.first, c.second);
  Clips m;
  Clips *ma = &m;
  for (const auto &[label, clip] : {std::pair<const char *, const std::string *>{"crouch", &ma->crouch}, {"prone", &ma->prone}})
    printf("%s %s\n", label, clip->c_str());
  for (auto s : {"x", "yy", "zzz"}) printf("%s ", s);
  printf("\n");
  for (auto v : {std::string("a"), std::string("bc")}) printf("%d ", (int)v.size());
  printf("\n");
  return 0;
}
