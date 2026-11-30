// expect: whose copy constructor is deleted
// Round 42: std::unique_ptr itself copied from an lvalue (its copy constructor is deleted). Round 41
// took the unique_ptr(T *) constructor for it.
#include <memory>
int main() {
    std::unique_ptr<int> a(new int(1));
    std::unique_ptr<int> b = a;
    return b ? 0 : 1;
}
