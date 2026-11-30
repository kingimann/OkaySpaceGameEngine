// Round 40: a class whose base or member cannot be copied or moved (copy constructor and copy
// assignment deleted, no move ones) gets no implicit copy constructor or assignment either
// ([class.copy.ctor] p10, [class.copy.assign] p7). Round 39 made both, calling the deleted ones, so the
// program did not link (Scripting/OkayScriptVM.cpp: script_vm::Runtime over BasicRuntime<V>).
#include <cstdio>
#include <string>
#include <vector>
namespace lib {
template <class V> class Base {
public:
    Base() = default;
    Base(const Base&) = delete;
    Base& operator=(const Base&) = delete;
    ~Base() { std::printf("~Base\n"); }
    std::vector<V> items;
};
}
struct Derived : lib::Base<int> {
    int extra = 1;
};
struct Impl {
    Derived d;
    std::string s;
};
int main() {
    Impl i;
    i.d.items.push_back(3);
    std::printf("%d\n", (int)i.d.items.size());
    return 0;
}
