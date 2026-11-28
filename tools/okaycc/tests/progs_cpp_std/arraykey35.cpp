// std::array compares with <, >, <= and >= in lexicographical order, so it can key a std::map
// (round 35; Modeling/GuidedArchitecture.cpp: "invalid operands to <" in std::less).
#include <array>
#include <map>
#include <cstdio>
int main() {
  std::map<std::array<int, 3>, int> vid;
  vid[{1, 2, 3}] = 1;
  vid[{1, 2, 2}] = 2;
  vid[{0, 9, 9}] = 3;
  std::array<int, 3> k = {1, 2, 3};
  vid[k] += 10;
  for (auto &kv : vid) printf("%d%d%d=%d\n", kv.first[0], kv.first[1], kv.first[2], kv.second);
  std::array<int, 2> a = {1, 2}, b = {1, 3};
  printf("%d %d %d %d %d\n", a < b, a > b, a <= b, a >= b, a <= a);
  return 0;
}
