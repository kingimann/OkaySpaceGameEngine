// A function template instance that takes a closure (std::stable_sort<It, closure>) made before the
// function whose lambda the closure is (a lambda inside a lambda of a function template instance):
// it is checked after that lambda, so the closure's call is known.
#include <algorithm>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>
struct V {
    using Array = std::vector<V>;
    std::shared_ptr<Array> arr;
    float f = 0;
    std::shared_ptr<Array> AsArray() const { return arr; }
    float AsFloat() const { return f; }
};
template <class T> using Caller = std::function<T(const T &fn, std::vector<T> &args)>;
template <class T, class Table> void Install(Table &b, Caller<T> call) {
    b["sort_num"] = [](std::vector<T> &a) {
        if (!a.empty()) if (auto arr = a[0].AsArray())
            std::sort(arr->begin(), arr->end(), [](const T &x, const T &y) { return x.AsFloat() < y.AsFloat(); });
        return a.empty() ? T{} : a[0];
    };
    b["sort_by"] = [call](std::vector<T> &a) {
        if (a.size() >= 2) if (auto arr = a[0].AsArray()) {
            std::vector<T> items = *arr;
            std::stable_sort(items.begin(), items.end(), [&](const T &x, const T &y) {
                std::vector<T> xy{x, y};
                return call(a[1], xy).AsFloat() < 0.0f;
            });
            *arr = std::move(items);
        }
        return a.empty() ? T{} : a[0];
    };
}
struct Host {
    std::map<std::string, std::function<V(std::vector<V> &)>> b;
    void Setup() {
        Install<V>(b, [this](const V &fn, std::vector<V> &args) {
            V r;
            r.f = args[0].f - args[1].f + fn.f;
            return r;
        });
    }
};
int main() {
    Host h;
    h.Setup();
    V list;
    list.arr = std::make_shared<V::Array>();
    for (float x : {3.f, 1.f, 2.f}) {
        V e;
        e.f = x;
        list.arr->push_back(e);
    }
    std::vector<V> args{list};
    h.b["sort_num"](args);
    std::printf("%g %g %g\n", (*list.arr)[0].f, (*list.arr)[1].f, (*list.arr)[2].f);
    V desc;
    desc.f = 0;
    std::vector<V> args2{list, desc};
    h.b["sort_by"](args2);
    std::printf("%g %g %g\n", (*list.arr)[0].f, (*list.arr)[1].f, (*list.arr)[2].f);
    return 0;
}
