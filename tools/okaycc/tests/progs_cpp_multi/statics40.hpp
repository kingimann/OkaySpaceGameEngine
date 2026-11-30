// Round 40: static local objects in functions of two files (statics40_main.cpp, statics40_b.cpp).
#pragma once
#include <string>
#include <vector>

// An inline function's static local is one object in the whole program ([dcl.inline] p6).
inline std::vector<std::string>& Registry() {
    static std::vector<std::string> names;
    return names;
}
std::string FromB();
int CountB();
