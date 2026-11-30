// std::erf and std::erfc (C 7.12.8.1-2, [c.math]) to ten significant digits.
#include <cstdio>
#include <cmath>
int main() {
    const double xs[] = {0.0, 0.1, -0.5, 1.0, 1.7, 2.4, 2.6, -3.0, 4.5, 6.0};
    for (double x : xs) std::printf("%.10g %.10g\n", std::erf(x), std::erfc(x));
    float f = 0.75f;
    std::printf("%.6f %.6f\n", (double)std::erf(f), (double)(0.5f * std::erfc(f / 1.41421356f)));
    return 0;
}
