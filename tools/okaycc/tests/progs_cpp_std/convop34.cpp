// Round 34: a member operator whose class parameter is made from the right operand by a
// converting constructor stays a candidate beside the non-member operators of the same symbol
// ([over.match.oper] p3, [over.best.ics] p4): tp + std::chrono::seconds(30) with <string>
// included (its non-member operator+), and a class converted by a plain constructor.
#include <chrono>
#include <cstdio>
#include <string>

struct Meters {
    int v;
    Meters(int x) : v(x) {}
};
struct Feet {
    int f;
};
struct Len {
    int mm;
    Len(Feet ft) : mm(ft.f * 305) {}
    Len(int m) : mm(m) {}
    Len operator+(const Len &o) const { return Len(mm + o.mm); }
};
struct Other {};
int operator+(const Other &, const Other &) { return 99; }

int main() {
    using namespace std::chrono;
    steady_clock::time_point tp{};
    auto t2 = tp + seconds(30);
    auto t3 = t2 - milliseconds(500);
    std::printf("%lld %lld\n", (long long)duration_cast<seconds>(t2 - tp).count(),
                (long long)duration_cast<milliseconds>(t3 - tp).count());
    Len a(10);
    Len b = a + Feet{2};
    std::printf("%d %d\n", b.mm, Other() + Other());
    std::string s = std::string("x") + "y";
    std::printf("%s\n", s.c_str());
    return 0;
}
