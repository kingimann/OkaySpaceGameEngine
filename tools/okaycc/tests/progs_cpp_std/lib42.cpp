// Round 42: std::string from a braced list of characters ([string.cons] p19), ios::rdbuf(sb) to
// send a stream's output elsewhere ([ios.members] p5), std::ilogb and std::logb (C 7.12.6.5,
// 7.12.6.11), and std::fill from <vector> alone (as g++'s <vector> gives it). Round 41 had none of
// them ("wrong number of arguments", "undeclared identifier").
#include <cmath>
#include <cstdio>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>
int main() {
    int r = 65, g = 66, b = 67;
    std::string s = std::string{(char)r, (char)g, (char)b, 0};
    std::string t{'x', 'y'};
    std::printf("%d %s %s\n", (int)s.size(), s.c_str(), t.c_str());
    std::ostringstream o;
    std::streambuf *old = std::cout.rdbuf(o.rdbuf());
    std::cout << "captured " << 42;
    std::cout.rdbuf(old);
    std::cout << "back\n";
    std::cout.flush();
    std::printf("[%s]\n", o.str().c_str());
    const double xs[] = {40.0, 1.0, 0.75, -3.5, 1e-310, 1e300};
    for (double x : xs) std::printf("%d %g\n", std::ilogb(x), std::logb(x));
    std::printf("%d %d\n", std::ilogb(0.0) == FP_ILOGB0 ? 1 : 0, std::ilogb(INFINITY));
    std::vector<int> v(4);
    std::fill(v.begin(), v.end(), 3);
    std::printf("%d\n", v[0] + v[3]);
    return 0;
}
