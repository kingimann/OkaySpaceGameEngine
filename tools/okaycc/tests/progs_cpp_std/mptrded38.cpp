// A member function template's parameter T Owner::* deduces Owner (and T) from &C::m
// ([temp.deduct.type] p8), also for a std::string member and a member of a base class; a braced
// argument is a non-deduced context that initializes the instance's parameter ([temp.deduct.call] p1).
#include <cstdio>
#include <string>
#include <vector>
struct Base { int k = 1; };
enum class Mode { A, B, C };
struct PS : Base { std::string material = "ice"; bool kids = true; float f = 2.5f; Mode mode = Mode::C; };
template <class T> struct PB {
    template <class Owner> int AddString(const char *, std::string Owner::*m) { T t; return (int)(t.*m).size(); }
    template <class Owner> int AddBool(const char *, bool Owner::*m) { T t; return (t.*m) ? 1 : 0; }
    template <class Owner> int AddFloat(const char *, float Owner::*m) { T t; return (int)(t.*m * 2); }
    template <class Owner, class E> int AddEnum(const char *, E Owner::*m, std::vector<std::string> options) {
        T t;
        return (int)options[(int)(t.*m)].size();
    }
    template <class Owner, class I> int AddInt(const char *, I Owner::*m) { T t; return (int)(t.*m) + (int)sizeof(I); }
};
int main() {
    PB<PS> b;
    std::printf("%d %d %d %d\n", b.AddString("m", &PS::material), b.AddBool("k", &PS::kids), b.AddFloat("f", &PS::f),
                b.AddInt("i", &PS::k));
    std::printf("%d\n", b.AddEnum("mode", &PS::mode, {"Off", "Steady", "Flicker"}));
    float PS::*fp = &PS::f;
    std::printf("%d\n", b.AddFloat("g", static_cast<float PS::*>(fp)));
    return 0;
}
