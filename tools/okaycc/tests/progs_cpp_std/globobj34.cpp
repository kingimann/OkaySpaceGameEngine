// Round 34: several objects of a class with constructors in one namespace-scope declaration,
// const Color kA{..}, kB{..}; ([dcl.decl] p3: each declarator is initialized on its own;
// Modeling/GuidedArchitecture.cpp and the other Guided files). Each is built at the start of the
// program, in order ([basic.start.dynamic] p4), and destroyed in reverse.
#include <cstdio>
#include <string>

struct Color {
    float r, g, b, a;
    constexpr Color(float x, float y, float z, float w) : r(x), g(y), b(z), a(w) {}
};
const Color kPlaster{0.90f, 0.86f, 0.78f, 1}, kBrick{0.62f, 0.30f, 0.22f, 1}, kStone(0.6f, 0.6f, 0.58f, 1);
std::string gA = "a", gB("bb"), gC{"ccc"};

struct Loud {
    int id;
    explicit Loud(int i) : id(i) { std::printf("make %d\n", id); }
    ~Loud() { std::printf("drop %d\n", id); }
};
Loud one(1), two{2}, three(3);

int main() {
    std::printf("%g %g %g %s %s %s\n", kPlaster.g, kBrick.r, kStone.b, gA.c_str(), gB.c_str(), gC.c_str());
    std::printf("%d %d %d\n", one.id, two.id, three.id);
    return 0;
}
