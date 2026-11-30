// Round 42: std::vector<unsigned long> v(n, 0), v.assign(n, x) and v.insert(pos, n, x): the
// non-template member (size_type, const T &) is better than the template (It, It) for two integers
// of the element's type ([over.match.best] p2.4: a const T & bound to a temporary is an exact match
// when no candidate takes T &&). Round 41 picked the template, which called itself until the stack
// ran out.
#include <cstdint>
#include <cstdio>
#include <vector>
int main() {
    const int kThreads = 3;
    std::vector<std::uint64_t> sums(kThreads, 0);
    std::vector<unsigned long> b;
    b.assign(4ul, 7ul);
    b.insert(b.begin(), 2ul, 9ul);
    unsigned long total = 0;
    for (unsigned long x : b) total += x;
    std::printf("%d %d %lu\n", (int)sums.size(), (int)b.size(), total);
    return 0;
}
