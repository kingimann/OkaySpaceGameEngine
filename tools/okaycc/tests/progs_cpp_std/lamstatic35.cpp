// A static local named in a lambda that captures nothing is not a capture ([expr.prim.lambda.capture]
// p7, [basic.stc.static]; round 35: static const std::unordered_set<std::string> kWeb in
// Browser/Script.cpp). The lambda reads the one object, so a later change is seen.
#include <cstdio>
#include <string>
#include <unordered_set>
int Count() {
  static int calls = 0;
  static const std::unordered_set<std::string> kWeb = {"Image", "Audio", "URL"};
  auto known = [](const std::string &n) { return kWeb.count(n) != 0; };
  auto bump = []() { return ++calls; };
  bump();
  bump();
  return known("URL") + known("Nope") * 10 + calls * 100;
}
std::string Later() {
  static std::string s = std::string("a");
  auto f = [=]() { return s; };
  s = "b";
  return f();
}
int main() {
  printf("%s\n", Later().c_str());
  printf("%d\n", Count());
  printf("%d\n", Count());
  return 0;
}
