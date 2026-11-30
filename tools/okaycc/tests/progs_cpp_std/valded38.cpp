// A value parameter deduced from a class template instance: std::array<std::uint8_t, N> & given a
// std::array<std::uint8_t, 4> makes N 4 ([temp.deduct.type] p8, the form TT<i>).
#include <cstdio>
#include <array>
#include <cstdint>
#include <cstddef>
template <std::size_t N> bool Fill(int v, std::array<std::uint8_t, N> &out) {
    for (std::size_t i = 0; i < N; ++i) out[i] = (std::uint8_t)(v + i);
    return N > 2;
}
struct M { std::array<std::uint8_t, 4> key; std::array<std::uint8_t, 2> sig; };
int main() {
    M m;
    bool a = Fill(10, m.key), b = Fill(20, m.sig);
    std::printf("%d %d %d %d\n", a, b, m.key[3], m.sig[1]);
    return 0;
}
