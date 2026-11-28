// Overloads that differ in a class parameter, given an object of another class: a by-value class
// parameter takes it only by a converting constructor ([over.best.ics] p4); an initializer_list<H>
// parameter does not take a JobOptions, a std::function takes a closure (Core/Jobs.hpp's Submit,
// AI/NavMeshSurface.cpp).
#include <cstdio>
#include <functional>
#include <initializer_list>
#include <string>
#include <vector>
struct H { int id = 0; };
struct O { std::string name; int prio = 0; };
struct S {
    int Submit(std::function<void()> fn) { fn(); return 1; }
    int Submit(std::function<void()> fn, std::initializer_list<H> deps) { fn(); return 10 + (int)deps.size(); }
    int Submit(std::function<void()> fn, const std::vector<H>& deps) { fn(); return 20 + (int)deps.size(); }
    int Submit(std::function<void()> fn, const O& o, const std::vector<H>& deps = {}) { fn(); return 30 + o.prio + (int)deps.size(); }
};
int main() {
    S s;
    O o;
    o.prio = 3;
    H h;
    std::vector<H> v{h, h};
    int k = 0;
    std::printf("%d\n", s.Submit([&] { ++k; }));
    std::printf("%d\n", s.Submit([&] { ++k; }, o));
    std::printf("%d\n", s.Submit([&] { ++k; }, {h, h, h}));
    std::printf("%d\n", s.Submit([&] { ++k; }, v));
    std::printf("%d\n", s.Submit([&] { ++k; }, o, v));
    std::printf("%d\n", k);
    return 0;
}
