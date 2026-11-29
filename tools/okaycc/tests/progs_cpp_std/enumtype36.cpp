// Enumerations are distinct types ([dcl.enum] p5) with their underlying type's size and values
// (p7, p8). Silent wrong code before: every enumeration was an int, so overloads that differ only
// in an enumeration parameter were one function (LocReport::Count(LocIssueKind) and
// Count(LocSeverity) in Core/LocCheck.cpp: the last body answered both), `enum class Big :
// std::uint64_t` lost its top 32 bits, sizeof of a `: std::uint8_t` enumeration was 4, and an
// operator| declared for an enumeration was never called.
#include <cstdint>
#include <cstdio>
#include <map>
#include <string>
enum class E { A = 3, B = 9 };
enum P { X = 1, Y = 2 };
enum class Small : std::uint8_t { S1 = 1, S2 = 250 };
enum class Big : std::uint64_t { Hi = 1ull << 40 };
enum class M : unsigned { MA = 1, MB = 2 };
inline unsigned operator|(M a, M b) { return static_cast<unsigned>(a) | static_cast<unsigned>(b) | 0x100; }
inline unsigned operator|(unsigned a, M b) { return a | static_cast<unsigned>(b) | 0x200; }
static const char* name(int) { return "int"; }
static const char* name(E) { return "E"; }
static const char* name(P) { return "P"; }
static const char* name(long) { return "long"; }
struct Report {
    int kinds = 4, sevs = 7;
    int Count(E) const { return kinds; }
    int Count(P) const { return sevs; }
};
namespace ui {
enum class Align { Left, Right };
struct Box {
    enum Mode { Fit, Fill };
    Mode mode = Fill;
    Align align = Align::Right;
};
static const char* str(Align a) { return a == Align::Left ? "left" : "right"; }
static const char* str(Box::Mode m) { return m == Box::Fit ? "fit" : "fill"; }
}  // namespace ui
struct Packed {
    Small a;
    std::uint8_t b;
    Small c;
};
int main(int argc, char**) {
    bool c = argc > 0;
    E e = E::B;
    P p = Y;
    int i = 0;
    std::printf("%s %s %s %s %s %s %s\n", name(E::A), name(e), name(X), name(p), name(i), name(c ? e : E::A), name(X | Y));
    std::printf("%s %s %s\n", name(c ? 1 : 2), name(c ? X : Y), name(1L));
    Report r;
    std::printf("%d %d\n", r.Count(E::A), r.Count(X));
    ui::Box box;
    std::printf("%s %s\n", ui::str(box.align), ui::str(box.mode));
    std::printf("%zu %zu %zu\n", sizeof(Small), sizeof(Big), sizeof(Packed));
    Big b = Big::Hi;
    std::printf("%llu\n", static_cast<unsigned long long>(b) >> 8);
    std::printf("%d %d\n", static_cast<int>(Small::S2), static_cast<int>(static_cast<Small>(300)));
    unsigned x = 4;
    std::printf("%u %u %u\n", M::MA | M::MB, x | M::MB, x | 1u);
    std::map<E, std::string> m{{E::B, "b"}, {E::A, "a"}};
    for (auto& kv : m) std::printf("%d=%s ", static_cast<int>(kv.first), kv.second.c_str());
    std::printf("\n");
    switch (e) {
    case E::A: std::printf("A\n"); break;
    case E::B: std::printf("B\n"); break;
    }
    int sum = X + Y * 2;
    std::printf("%d %d\n", sum, p == Y);
    return 0;
}
