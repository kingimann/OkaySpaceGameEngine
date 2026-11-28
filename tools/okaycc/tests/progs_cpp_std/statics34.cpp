// Round 34: static locals initialized the first time control passes them ([stmt.dcl] p3) from
// values that are not constants: a pointer from &f() (Core/Clipboard.cpp), and a class that
// needs no constructor from a call or a lambda called at once (Graphics/ColorVision.cpp). And a
// namespace-scope array whose length is a class's constant, Running g_run[Input::kMaxGamepads]
// (Input/Haptics.cpp, [dcl.array] p1).
#include <array>
#include <cstdio>

struct Clip {
    int id = 7;
};
Clip &Default() {
    static Clip c;
    return c;
}
Clip *&Slot() {
    static Clip *current = &Default();
    return current;
}
static int made = 0;
const std::array<float, 4> &Table() {
    static const std::array<float, 4> t = [] {
        ++made;
        std::array<float, 4> a{};
        for (int i = 0; i < 4; ++i) a[i] = i * 0.5f;
        return a;
    }();
    return t;
}
struct P {
    int x, y;
};
P mk(int v) {
    ++made;
    return P{v, v + 1};
}
int useP() {
    static P p = mk(3);
    return p.x + p.y++;
}

namespace okay {
struct Input {
    static constexpr int kMaxGamepads = 3;
};
struct Running {
    int step;
    float left;
};
Running g_run[Input::kMaxGamepads];
int g_grid[Input::kMaxGamepads * 2][2];
}  // namespace okay

int main() {
    Clip other;
    other.id = 9;
    int s1 = Slot()->id;
    Slot() = &other;
    int s2 = Slot()->id;
    float t3 = Table()[3] + Table()[1];
    int a = useP();
    int b = useP();
    std::printf("%d %d %g %d %d %d\n", s1, s2, t3, a, b, made);
    okay::g_run[2].step = 5;
    std::printf("%d %d %d\n", (int)(sizeof(okay::g_run) / sizeof(okay::g_run[0])), okay::g_run[2].step,
                (int)sizeof(okay::g_grid));
    return 0;
}
