#include "inl42.hpp"
#include <cstdio>

int main() {
    Registry42::Add("main");
    Holder42::loud.v += 100;
    t_shared42 += 20;
    int n = FromB42();
    std::printf("names %d %d last %s\n", n, static_cast<int>(Registry42::names.size()), Registry42::last.c_str());
    for (const std::string &s : Registry42::names) std::printf("  %s\n", s.c_str());
    std::printf("loud %d shared %d\n", Holder42::loud.v, t_shared42);
    return 0;
}
