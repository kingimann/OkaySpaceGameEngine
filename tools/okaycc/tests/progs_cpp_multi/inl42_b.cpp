#include "inl42.hpp"
#include <cstdio>

thread_local int t_shared42 = 3;
Loud42::~Loud42() { std::printf("~Loud42 %d\n", v); }

int FromB42() {
    Registry42::Add("b");
    Holder42::loud.v += 10;
    t_shared42 += 1;
    return static_cast<int>(Registry42::names.size());
}
