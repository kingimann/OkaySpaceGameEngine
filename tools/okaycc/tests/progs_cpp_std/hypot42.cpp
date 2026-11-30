// Round 42: std::hypot of two and of three values (C 7.12.7.3, [c.math.hypot3]), with no overflow
// for large ones. Round 41 had no hypot ("undeclared identifier 'std::hypot'", test_random_wave4).
#include <cmath>
#include <cstdio>
int main() {
    std::printf("%g %g %g\n", std::hypot(3.0, 4.0), std::hypot(2.0, 3.0, 6.0), std::hypot(3.0f, 4.0f));
    std::printf("%g %g %g\n", std::hypot(1e300, 1e300), std::hypot(-5.0, 0.0), std::hypot(0.0, 0.0, 0.0));
    std::printf("%d %d\n", std::isinf(std::hypot(INFINITY, NAN)) ? 1 : 0, std::isnan(std::hypot(1.0, NAN)) ? 1 : 0);
    return 0;
}
