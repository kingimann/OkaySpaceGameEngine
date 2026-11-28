// Round 34, smaller language fixes, each the first error of an engine file:
// - m->a = m->b = Vec2{..} with m a class whose operator-> is called (Testing/PlayTest.cpp):
//   the inner assignment is an lvalue, its left operand ([expr.ass] p1), read once;
// - using C = SM::Cond; with SM an alias of a class, then C::OnClipEnd
//   (Animation/HumanoidActions.cpp; [dcl.typedef] p2, [basic.lookup.qual]).
#include <cstdio>
#include <memory>

struct Vec2 {
    float x = 0.0f, y = 0.0f;
    constexpr Vec2() = default;
    constexpr Vec2(float a, float b) : x(a), y(b) {}
    Vec2 operator+(const Vec2 &o) const { return {x + o.x, y + o.y}; }
};
struct Impl {
    Vec2 padAxis, padRight;
    float trigger[2];
    unsigned held = 0, tapped = 0;
};
static int arrows = 0;
struct Handle {
    Impl *p;
    Impl *operator->() {
        ++arrows;
        return p;
    }
};
struct PlayTest {
    std::unique_ptr<Impl> m = std::make_unique<Impl>();
    void Reset() {
        m->padAxis = m->padRight = Vec2{1, 2};
        m->trigger[0] = m->trigger[1] = 0.5f;
        m->held = m->tapped = 4;
    }
};

namespace okay {
struct AnimStateMachine {
    enum class Cond { Always, OnClipEnd, FloatGreater };
    struct Transition {
        Cond cond = Cond::Always;
    };
};
namespace {
using SM = AnimStateMachine;
using C = SM::Cond;
int Wire() {
    SM::Transition t;
    t.cond = C::OnClipEnd;
    return (int)t.cond * 10 + (int)C::FloatGreater;
}
}  // namespace
}  // namespace okay

int main() {
    PlayTest p;
    p.Reset();
    std::printf("%g %g %g %u %u\n", p.m->padAxis.y, p.m->padRight.x, p.m->trigger[0], p.m->held, p.m->tapped);
    Impl raw;
    Handle h{&raw};
    h->padAxis = h->padRight = Vec2{3, 4} + Vec2{1, 1};
    std::printf("%g %g %d\n", raw.padAxis.x, raw.padRight.y, arrows);
    std::printf("%d\n", okay::Wire());
    return 0;
}
