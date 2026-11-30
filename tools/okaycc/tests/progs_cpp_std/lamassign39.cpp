// A lambda assigned to a std::function element of a map inside a function template: the lambda is checked once
// (x = lambda is not probed for the implicit copy assignment), and c ? sp : nullptr in its body is a shared_ptr.
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>
struct V {
    using Array = std::vector<V>;
    using ArrayRef = std::shared_ptr<Array>;
    ArrayRef arr;
    float f = 0;
    ArrayRef AsArray() const { return arr; }
    static V MakeArray() { V v; v.arr = std::make_shared<Array>(); return v; }
};
template <class T, class Table> void Install(Table &b) {
    b["zip"] = [](std::vector<T> &a) {
        T out = T::MakeArray();
        auto x = a.size() > 0 ? a[0].AsArray() : nullptr;
        auto y = a.size() > 1 ? a[1].AsArray() : nullptr;
        if (x && y)
            for (std::size_t i = 0; i < x->size() && i < y->size(); ++i) out.AsArray()->push_back((*x)[i]);
        return out;
    };
}
int main() {
    std::map<std::string, std::function<V(std::vector<V> &)>> b;
    Install<V>(b);
    std::vector<V> args(2, V::MakeArray());
    args[0].arr->push_back(V{});
    args[1].arr->push_back(V{});
    args[1].arr->push_back(V{});
    V r = b["zip"](args);
    std::vector<V> one(1, V::MakeArray());
    V r2 = b["zip"](one);
    std::printf("%d %d\n", (int)r.arr->size(), (int)r2.arr->size());
    return 0;
}
