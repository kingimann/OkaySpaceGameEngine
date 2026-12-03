// Comparative test (docs/scripting/okayscript_systems_design.md sections 22 and 32): the same work as
// dispatch_bench.okay with virtual functions and std::function, as C++ game code writes it; it must print the same
// checksums. Built with g++ -O2. Our own code.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <memory>
#include <vector>

struct Shape {
    virtual ~Shape() = default;
    virtual double Area() const = 0;
    virtual void Grow(double by) = 0;
};
struct Circle : Shape {
    double r;
    explicit Circle(double r_) : r(r_) {}
    double Area() const override { return 3.25 * r * r; }
    void Grow(double by) override { r = r + by; }
};
struct Rect : Shape {
    double w, h;
    Rect(double w_, double h_) : w(w_), h(h_) {}
    double Area() const override { return w * h; }
    void Grow(double by) override { w = w + by; }
};
struct Tri : Shape {
    double b, h;
    Tri(double b_, double h_) : b(b_), h(h_) {}
    double Area() const override { return 0.5 * b * h; }
    void Grow(double by) override { h = h + by; }
};
__attribute__((noinline)) static std::uint64_t Fold(const std::function<std::uint64_t(std::uint64_t, std::uint64_t)>& f,
                                                    std::uint64_t n) {
    std::uint64_t acc = 1;
    for (std::uint64_t i = 0; i < n; ++i) acc = f(acc, i);
    return acc;
}
static std::uint64_t Step(std::uint64_t acc, std::uint64_t i) { return acc * 31 + (i ^ (acc >> 7)); }
int main() {
    std::vector<std::unique_ptr<Shape>> shapes;
    for (std::uint64_t i = 0; i < 3000; ++i) {
        double x = static_cast<double>(i % 10) * 0.1 + 0.5;
        if (i % 3 == 0) shapes.push_back(std::make_unique<Circle>(x));
        else if (i % 3 == 1) shapes.push_back(std::make_unique<Rect>(x, 2.0));
        else shapes.push_back(std::make_unique<Tri>(3.0, x));
    }
    double total = 0.0;
    for (std::uint64_t round = 0; round < 2000; ++round)
        for (std::size_t i = 0; i < shapes.size(); ++i) {
            total = total + shapes[i]->Area();
            shapes[i]->Grow(0.0001);
        }
    std::uint64_t u;
    std::memcpy(&u, &total, 8);
    std::printf("%llu\n", static_cast<unsigned long long>(u));
    std::uint64_t k = 5;
    std::printf("%llu\n", static_cast<unsigned long long>(Fold([&](std::uint64_t acc, std::uint64_t i) { return (acc ^ (i * k)) + (acc >> 3); }, 15000000)));
    std::printf("%llu\n", static_cast<unsigned long long>(Fold(Step, 15000000)));
    return 0;
}
