// Round 40: member functions of a class template defined outside the class, a member function
// template of a class template defined outside both, and a static member, a constructor and a
// destructor defined the same way ([temp.mem.func], [temp.mem] p1, [temp.inst] p4).
#include <cstdio>
#include <string>

template <class V> struct Box {
    V v;
    explicit Box(V x);
    ~Box();
    V get() const;
    void set(const V& x);
    static int count();
    template <bool Twice> V scaled() const;
    template <class U> U as() const;
    int early();
};

static int gBoxes = 0;

// used before its definition below
static int useEarly() {
    Box<int> b(4);
    return b.early();
}

template <class V> Box<V>::Box(V x) : v(x) { ++gBoxes; }
template <class V> Box<V>::~Box() { std::printf("~Box %d\n", (int)v); }
template <class V> V Box<V>::get() const { return v; }
template <class V> void Box<V>::set(const V& x) { v = x; }
template <class V> int Box<V>::count() { return gBoxes; }
template <class V> template <bool Twice> V Box<V>::scaled() const {
    if (Twice) return v + v;
    return v;
}
template <class V>
template <class U>
U Box<V>::as() const {
    return static_cast<U>(v) + static_cast<U>(1) / static_cast<U>(2);
}
template <class V> int Box<V>::early() { return (int)v * 10 + scaled<true>(); }

namespace ns {
template <class T> class Holder {
public:
    Holder() : n_(0) {}
    void add(const T& t);
    int size() const { return n_; }
    T last() const;
private:
    T items_[8];
    int n_;
};
template <class T> void Holder<T>::add(const T& t) { items_[n_++] = t; }
template <class T> T Holder<T>::last() const { return n_ ? items_[n_ - 1] : T(); }
}  // namespace ns

template struct Box<long>;  // explicit instantiation: every member is made

int main() {
    std::printf("early %d\n", useEarly());
    Box<int> a(3);
    std::printf("%d %d\n", a.get(), a.scaled<true>());
    a.set(7);
    std::printf("%d %d %d\n", a.get(), a.scaled<false>(), Box<int>::count());
    std::printf("%.2f\n", a.as<double>());
    Box<double> d(2.5);
    std::printf("%.2f %.2f\n", d.get(), d.scaled<true>());
    ns::Holder<std::string> h;
    h.add("one");
    h.add("two");
    std::printf("%d %s\n", h.size(), h.last().c_str());
    Box<long> l(9);
    std::printf("%ld\n", l.get());
    return 0;
}
