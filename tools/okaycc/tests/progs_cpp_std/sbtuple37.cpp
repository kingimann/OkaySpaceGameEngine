// Structured bindings of a std::tuple ([dcl.struct.bind] p4: a tuple-like type, element i is
// get<i>(e)) and of a std::array (tuple-like too, [array.tuple]).
// Seen in Modeling/UVUnwrap.cpp:  const auto [i, j, v] = trip[k];  with trip a
// std::vector<std::tuple<int, int, double>>.
#include <array>
#include <cstdio>
#include <map>
#include <string>
#include <tuple>
#include <vector>

static std::tuple<int, std::string, double> Make(int k) { return std::make_tuple(k, std::string(k, 'x'), k * 0.5); }

int main() {
    std::vector<std::tuple<int, int, double>> trip;
    trip.push_back(std::make_tuple(1, 2, 0.25));
    trip.push_back(std::make_tuple(3, 4, 1.5));
    double total = 0;
    for (std::size_t k = 0; k < trip.size(); ++k) {
        const auto [i, j, v] = trip[k];
        if (k > 0 && std::get<0>(trip[k - 1]) == i - 2) total += 100;
        total += i * 10 + j + v;
    }
    std::printf("%.2f\n", total);
    auto [n, s, h] = Make(3);
    std::printf("%d %s %.1f\n", n, s.c_str(), h);
    // A reference binding writes through to the tuple.
    std::tuple<int, char> t{5, 'a'};
    auto& [a, c] = t;
    a += 1;
    c = 'z';
    std::printf("%d %c\n", std::get<0>(t), std::get<1>(t));
    // A copy does not.
    auto [a2, c2] = t;
    a2 = 0;
    std::printf("%d %c %d\n", std::get<0>(t), c2, a2);
    // Range-for over tuples, and a one-element tuple.
    for (const auto& [x, y, z] : trip) std::printf("%d,%d,%.2f ", x, y, z);
    std::printf("\n");
    std::tuple<long> one{7};
    auto [only] = one;
    std::printf("%ld\n", only);
    // std::array is tuple-like too.
    std::array<int, 3> arr{4, 5, 6};
    auto& [p, q, r] = arr;
    q = 50;
    std::printf("%d %d %d %d\n", p, q, r, arr[1]);
    // A map of tuples.
    std::map<std::string, std::tuple<int, int>> m;
    m["a"] = std::make_tuple(1, 2);
    m["b"] = std::make_tuple(3, 4);
    for (const auto& [key, val] : m) {
        const auto& [u, w] = val;
        std::printf("%s=%d/%d ", key.c_str(), u, w);
    }
    std::printf("\n");
    return 0;
}
