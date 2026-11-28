// T x(N::T(v), 0); is an object with constructor arguments, not a function declaration: an item
// of the list is a value ([dcl.ambig.res] p1; round 35, Core/ImageDecodeWebp.cpp).
#include <cstdio>
#include <cstddef>
#include <cstdint>
#include <vector>
int main() {
  int alphabet = 5;
  std::vector<std::uint8_t> lens(std::size_t(alphabet), 0);
  std::vector<int> b(std::size_t(3));
  printf("%d %d\n", (int)lens.size(), (int)b.size());
  return 0;
}
