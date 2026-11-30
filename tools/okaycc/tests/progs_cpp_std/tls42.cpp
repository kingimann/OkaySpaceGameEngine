// Round 42: thread_local ([basic.stc.thread]): one object per thread, made on its first use there
// and destroyed when the thread ends (the program's own thread: after main). Round 41 had one
// object for every thread: the worker saw the main thread's values and the same address.
#include <cstdio>
#include <string>
#include <thread>
#include <vector>
namespace ns {
thread_local int counter = 5;
static thread_local std::string name = "main";
extern thread_local std::vector<int> items;
thread_local std::vector<int> items;
}  // namespace ns
struct Noisy {
    int v = 7;
    ~Noisy() { std::printf("~Noisy %d\n", v); }
};
static const void *tag() {
    static thread_local char t;
    return &t;
}
static int bump() {
    thread_local int calls = 0;
    return ++calls;
}
// A local class's member functions use the function's thread_local, as they may a static local
// ([class.local] p1; Core/Localization.cpp's Format).
static int nested(int k) {
    static thread_local int depthNow = 0;
    if (depthNow >= 3) return depthNow;
    struct Depth {
        Depth() { ++depthNow; }
        ~Depth() { --depthNow; }
    } guard;
    return k > 0 ? nested(k - 1) : depthNow;
}
static Noisy &noisy() {
    thread_local Noisy n;
    return n;
}
int main() {
    const void *mainTag = tag();
    ns::counter += 10;
    ns::name += "!";
    ns::items.push_back(1);
    bump();
    bump();
    noisy().v = 1;
    const void *otherTag = nullptr;
    int otherCounter = 0, otherBump = 0;
    std::string otherName;
    std::size_t otherItems = 9;
    std::thread th([&] {
        otherTag = tag();
        otherCounter = ns::counter;
        otherName = ns::name;
        otherItems = ns::items.size();
        otherBump = bump();
        noisy().v = 2;
        ns::counter = 100;
    });
    th.join();
    std::printf("tags %s\n", mainTag == otherTag ? "same" : "differ");
    std::printf("tag again %s\n", tag() == mainTag ? "same" : "differ");
    std::printf("counter main %d other %d\n", ns::counter, otherCounter);
    std::printf("name main %s other %s\n", ns::name.c_str(), otherName.c_str());
    std::printf("items main %zu other %zu\n", ns::items.size(), otherItems);
    std::printf("bump main %d other %d\n", bump(), otherBump);
    std::printf("noisy main %d\n", noisy().v);
    std::printf("nested %d %d\n", nested(1), nested(5));
    return 0;
}
