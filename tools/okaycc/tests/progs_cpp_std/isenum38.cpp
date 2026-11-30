// std::is_enum ([meta.unary.cat]) and a function template constrained by it (enable_if, SFINAE).
#include <cstdio>
#include <cstdint>
#include <type_traits>
enum Mode { kA, kB, kC };
enum class Kind : unsigned char { X = 3, Y };
struct S { int v; };
static std::uint64_t Mix(std::uint64_t h, int i) { return h * 31 + (std::uint64_t)i; }
static std::uint64_t Mix(std::uint64_t h, float f) { return h * 37 + (std::uint64_t)(f * 2); }
template <class E, class = typename std::enable_if<std::is_enum<E>::value>::type>
static std::uint64_t Mix(std::uint64_t h, E e) { return h * 41 + (std::uint64_t)(int)e; }
int main() {
    std::printf("%d %d %d %d %d\n", (int)std::is_enum<Mode>::value, (int)std::is_enum<Kind>::value,
                (int)std::is_enum<int>::value, (int)std::is_enum_v<S>, (int)std::is_enum<Mode *>::value);
    Mode m = kC;
    std::printf("%llu %llu %llu\n", (unsigned long long)Mix(1, m), (unsigned long long)Mix(1, Kind::Y),
                (unsigned long long)Mix(Mix(1, 2), 1.5f));
    return 0;
}
