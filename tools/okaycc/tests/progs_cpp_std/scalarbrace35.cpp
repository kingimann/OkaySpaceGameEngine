// T{e} and T{} for scalar types, also written N::T (round 35; Value{std::int32_t{0}} in
// Script/Interpreter.cpp, std::int64_t{1} << 40, std::size_t(n)).
#include <cstdint>
#include <cstdio>
#include <cstddef>
#include <vector>
struct V { long v; V(std::int32_t x) : v(x) {} };
int main() {
  V a = V{std::int32_t{7}};
  std::int64_t b = std::int64_t{1} << 40;
  std::vector<std::uint8_t> lens(std::size_t(5), 0);
  unsigned u = unsigned{3} + std::uint32_t(4);
  printf("%ld %ld %d %u\n", a.v, (long)b, (int)lens.size(), u);
  return 0;
}
