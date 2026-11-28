// Overloads that differ in a class parameter, given an object of another class: a by-value class
// parameter takes it only by a converting constructor ([over.best.ics] p4); an initializer_list<H>
// parameter does not take a JobOptions, a std::function takes a closure (Core/Jobs.hpp's Submit,
// AI/NavMeshSurface.cpp).
#include <cstdio>
#include <functional>
#include <initializer_list>
#include <memory>
#include <string>
#include <vector>
// ... and a class with a conversion function to bool given to Value{..} with bool and shared_ptr
// constructors: the bool one (the shared_ptr<T>(Y *) template does not take it;
// Scripting/OkayScriptVM_Gameplay.cpp's Value{g->active}).
struct Flag {
    explicit Flag(bool on) : on(on) {}
    operator bool() const { return on; }
    bool on;
};
struct Value {
    int kind;
    Value(bool) : kind(1) {}
    Value(float) : kind(2) {}
    Value(std::shared_ptr<std::vector<int>>) : kind(3) {}
};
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
    Flag fl(true);
    Value val{fl};
    Value list{std::make_shared<std::vector<int>>()};
    std::printf("%d %d\n", val.kind, list.kind);
    return 0;
}
