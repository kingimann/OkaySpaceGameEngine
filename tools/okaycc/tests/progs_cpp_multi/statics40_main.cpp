// Round 40: the hidden globals of static local objects are named after their function and take its
// linkage (Itanium C++ ABI 5.1.6 local names): two files, each with a function whose static local is
// called s, link (round 39 numbered them per file: both files defined __sl1_s), and the static local
// of an inline function in a header is one object for both files.
#include <cstdio>
#include "statics40.hpp"

static std::string& Label() {
    static std::string s = "main-label";
    return s;
}
int main() {
    Registry().push_back("from main");
    std::string b = FromB();
    std::printf("%s %s %d\n", Label().c_str(), b.c_str(), CountB());
    for (const std::string& n : Registry()) std::printf("[%s]", n.c_str());
    std::printf("\n");
    return 0;
}
