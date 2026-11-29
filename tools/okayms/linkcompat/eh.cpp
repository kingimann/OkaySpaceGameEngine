// OkayLink compatibility test: C++ exceptions (throw through frames with destructors, rethrow, catch by base class),
// std::string, std::vector and iostream.
#include <cstdio>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

struct Guard {
    const char* name;
    ~Guard() { std::printf("unwind %s\n", name); }
};

static int depth(int n) {
    Guard g{"level"};
    if (n == 0) throw std::out_of_range("deep");
    return depth(n - 1) + 1;
}

int main() {
    int caught = 0;
    try {
        depth(3);
    } catch (const std::logic_error& e) {
        std::printf("caught %s\n", e.what());
        ++caught;
    }
    try {
        try {
            throw 42;
        } catch (int v) {
            std::printf("int %d\n", v);
            throw;
        }
    } catch (...) {
        ++caught;
        std::printf("rethrown\n");
    }
    std::vector<std::string> words{"okay", "link"};
    std::string all;
    for (const auto& w : words) all += w;
    std::cout << "joined " << all << " " << all.size() << std::endl;
    return caught * 10 + static_cast<int>(words.size());
}
