// std::ios::copyfmt ([basic.ios.members]): the formatting state, not the contents.
#include <cstdio>
#include <iomanip>
#include <sstream>
int main() {
    std::ostringstream a;
    a << std::fixed << std::setprecision(2) << std::setfill('*');
    a << 1.5;
    std::ostringstream b;
    b.copyfmt(a);
    b << 3.14159 << " " << std::setw(5) << 7;
    std::printf("[%s] [%s]\n", a.str().c_str(), b.str().c_str());
    return 0;
}
