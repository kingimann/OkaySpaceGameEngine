// Round 41: a class of the same name as one in anon41_main.cpp, each in its file's unnamed namespace.
#include <cstdio>
#include <string>
#include <vector>

namespace work {
namespace {
struct Builder {
    std::vector<std::string> parts;
    std::string joined() const {
        std::string s;
        for (const auto& p : parts) s += p + "/";
        return s;
    }
    ~Builder() { std::printf("b: ~Builder %d\n", (int)parts.size()); }
};
template <class T>
struct Box {
    T value;
    T get() const { return value + value; }
};
int Helper() { return 7; }
}  // namespace

std::string FromB() {
    Builder b;
    b.parts.push_back("x");
    b.parts.push_back("y");
    Box<int> box{4};
    return b.joined() + std::to_string(box.get() + Helper());
}
}  // namespace work
