// Members of class templates defined outside the class ([temp.static] p1, [temp.mem.class] p1):
// static data members (template <class T> int Counter<T>::count = 0;, also const and of class
// type), and members of a class nested in a class template (Outer<K>::Inner::twice, its constructor,
// destructor and static data member), read for each instance; Outer<int>::Inner::made in an
// expression. Round 40 left the static data members undefined (the program did not link) and could
// not read the nested ones ("expected a name").
#include <cstdio>
#include <string>
template <class T>
struct Counter {
    static int count;
    static const int limit;
    static std::string name;
    Counter() { ++count; }
};
template <class T> int Counter<T>::count = 0;
template <class T> const int Counter<T>::limit = 10 * sizeof(T);
template <class T> std::string Counter<T>::name = "counter";

template <class K>
struct Outer {
    struct Inner {
        K k;
        int twice() const;
        static int made;
        Inner();
        ~Inner();
    };
    Inner make(K k) const;
};
template <class K> Outer<K>::Inner::Inner() : k() { std::printf("inner made\n"); }
template <class K> Outer<K>::Inner::~Inner() { std::printf("inner gone %d\n", (int)k); }
template <class K> int Outer<K>::Inner::twice() const { return (int)k * 2; }
template <class K> int Outer<K>::Inner::made = 3;
template <class K> typename Outer<K>::Inner Outer<K>::make(K k) const { Inner i; i.k = k; ++Inner::made; return i; }
int main() {
    Counter<int> a, b;
    Counter<double> c;
    std::printf("%d %d %d %d %s\n", Counter<int>::count, Counter<double>::count, Counter<int>::limit, Counter<double>::limit,
                Counter<char>::name.c_str());

    Outer<int> o;
    auto in = o.make(21);
    using I = Outer<int>::Inner;
    std::printf("%d %d\n", in.twice(), Outer<int>::Inner::made);
    return 0;
}
