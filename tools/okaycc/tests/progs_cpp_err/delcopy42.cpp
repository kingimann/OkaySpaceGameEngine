// expect: whose copy constructor is deleted
// Round 42: a class with a std::unique_ptr member has a deleted copy constructor ([class.copy.ctor]
// p6, p10); copying one through const T & must be refused. Round 41 compiled it to a move that left
// the original's pointer empty (the program then crashed).
#include <memory>
#include <cstdio>
struct Holder {
    std::unique_ptr<int> p;
    int n = 0;
};
static void take(const Holder &h) {
    Holder copy = h;
    std::printf("%d\n", copy.n);
}
int main() {
    Holder h;
    h.p.reset(new int(3));
    take(h);
    std::printf("%d\n", *h.p);
    return 0;
}
