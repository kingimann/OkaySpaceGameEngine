// Round 41: classes in an unnamed namespace have internal linkage ([basic.link] p4): two files may
// each define their own struct Builder (engine/src/Browser/Html.cpp and Layout.cpp do). okay-cc made
// their member functions weak global symbols, so the linker kept one file's ~Builder for both, which
// destroyed the other class's members as its own (a crash in free).
#include <cstdio>
#include <string>

namespace work {
std::string FromB();
namespace {
struct Builder {
    int depth = 3;
    std::string name = "main builder, long enough to live on the heap";
    double weight = 1.5;
    ~Builder() { std::printf("main: ~Builder %d %s\n", depth, name.c_str()); }
};
template <class T>
struct Box {
    T value;
    T get() const { return value * 3; }
};
int Helper() { return 100; }
}  // namespace
}  // namespace work

int main() {
    {
        work::Builder b;
        b.depth = 5;
        work::Box<int> box{4};
        std::printf("%s %d %.1f %d\n", b.name.c_str(), box.get(), b.weight, work::Helper());
    }
    std::printf("%s\n", work::FromB().c_str());
    return 0;
}
