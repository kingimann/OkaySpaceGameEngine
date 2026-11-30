#include "statics40.hpp"

// A function of this file with a static local of the same name as one in statics40_main.cpp.
static std::string& Label() {
    static std::string s = "b-label";
    return s;
}
std::string FromB() {
    Registry().push_back("from b");
    return Label();
}
int CountB() {
    static std::string s(3, 'x');
    return (int)s.size() + (int)Registry().size();
}
