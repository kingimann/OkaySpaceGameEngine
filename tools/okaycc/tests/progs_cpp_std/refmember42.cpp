// Round 42: reference members of types narrower than 8 bytes (bool &, char &, short &, int &,
// float &) are read and written at their own width ([dcl.ref]). Round 41 moved 8 bytes through
// them: ScopedFlag's destructor (flag = false through a bool &) cleared the members after the bool
// (GameLoop's step count, test_game_loop), and a read took the neighbours' bytes too.
#include <cstdio>
namespace {
struct ScopedFlag {
    bool &flag;
    bool on;
    ScopedFlag(bool &f, bool o) : flag(f), on(o) { if (on) flag = true; }
    ~ScopedFlag() { if (on) flag = false; }
};
struct Refs {
    bool &b;
    char &c;
    short &s;
    int &i;
    float &f;
};
}  // namespace
struct Loop {
    bool m_inFrame = false, m_inStepFrame = false, m_wasStep = false, m_replaying = false;
    int m_steps = 0;
    float m_alpha = 0.25f;
    bool Begin(int n) {
        if (m_inFrame) return false;
        ScopedFlag inFrame(m_inFrame, true);
        m_steps = n;
        m_inStepFrame = false;
        return true;
    }
};
struct Packed {
    bool b = false;
    char c = 'x';
    short s = 7;
    int i = 9;
    float f = 1.5f;
    int after = 77;
};
int main() {
    Loop l;
    l.Begin(5);
    std::printf("%d %d %g\n", l.m_steps, (int)l.m_inFrame, (double)l.m_alpha);
    Packed p;
    p.c = 'q';
    Refs r{p.b, p.c, p.s, p.i, p.f};
    std::printf("%d %c %d %d %g\n", r.b ? 1 : 0, r.c, r.s, r.i, (double)r.f);
    r.b = true;
    r.c = 'z';
    r.s = -3;
    r.i = 40;
    r.f = 2.5f;
    std::printf("%d %c %d %d %g %d\n", (int)p.b, p.c, p.s, p.i, (double)p.f, p.after);
    return 0;
}
