// Round 40: inline functions (member functions defined in their class, inline free functions) are
// checked and kept only when the file uses them ([dcl.inline] p6), as members of class template
// instances already were. Each way of using one keeps it: a call from another inline function, a
// function pointer in a global table, a pointer to member, a virtual call, a constructor and a
// destructor run by a static object. (Guards the change; it did not fail before it.)
#include <cstdio>
#include <string>

inline int twice(int x) { return 2 * x; }
inline int viaOther(int x) { return twice(x) + 1; }
inline int unusedHelper(int x) { return x * 1000; }
inline int tabled(int x) { return x - 3; }

struct Shape {
    virtual ~Shape() {}
    virtual int sides() const { return 0; }
    int doubled() const { return 2 * sides(); }
    int neverCalled() const { return 99; }
};
struct Tri : Shape {
    int sides() const override { return 3; }
};
struct Counter {
    int n = 0;
    void bump() { ++n; }
    void bumpTwice() { bump(); bump(); }
};
struct Loud {
    std::string name;
    explicit Loud(const char* s) : name(s) { std::printf("make %s\n", name.c_str()); }
    ~Loud() { std::printf("drop %s\n", name.c_str()); }
};
static Loud gLoud("global");
static int (*const kTable[])(int) = {tabled, twice};

int main() {
    Tri t;
    const Shape& s = t;
    Counter c;
    void (Counter::*pm)() = &Counter::bumpTwice;
    (c.*pm)();
    std::printf("%d %d %d %d\n", viaOther(4), kTable[0](10), kTable[1](10), s.doubled());
    std::printf("%d %s\n", c.n, gLoud.name.c_str());
    return 0;
}
