// A class template instance made while the class it holds is still being defined: V's members
// std::vector<std::pair<std::string, V>> and std::vector<Box<V>> make pair<std::string, V> and
// Box<V> inside V, when V's constructors, copy and destructor are not known yet. Their own
// constructors, copies, assignments and destructors must still build, copy and destroy the V
// member as the finished V says ([class.mem] p7: the class is complete only at its closing brace;
// [class.copy.ctor] p14, [class.copy.assign] p12, [class.dtor] p7; [temp.inst] p3: an implicit
// member is defined only where it is used). Round 40 assigned into the unbuilt member instead
// (copying an object with one key freed a pointer from the stack: okay::json::Value).
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

template <class T>
struct Box {
    T t;
};

struct V {
    int type = 0;
    std::vector<V> array;
    std::vector<std::pair<std::string, V>> object;
    std::vector<Box<V>> boxes;
    std::vector<std::pair<int, V>> numbered;
    std::string text;
};

static void Fill(V& v, int n) {
    std::string key = "key";  // leaves a pointer on the stack where the copy used to look
    for (int k = 0; k < n; ++k) {
        v.object.emplace_back(key + std::to_string(k), V());
        v.object.back().second.type = k + 1;
        v.object.back().second.text = "value number " + std::to_string(k) + " long enough for the heap";
    }
}

static bool Parse(V& out, int n) {
    out = V();
    V v;
    Fill(v, n);
    out = std::move(v);
    return true;
}

static int Count(const V& v) {
    int n = 1;
    for (const V& a : v.array) n += Count(a);
    for (const auto& kv : v.object) n += Count(kv.second);
    for (const auto& b : v.boxes) n += Count(b.t);
    for (const auto& p : v.numbered) n += Count(p.second);
    return n;
}

int main() {
    for (int n = 1; n <= 3; ++n) {
        V v;
        Parse(v, n);
        std::printf("%d: %d keys, last %s = %d '%s'\n", n, (int)v.object.size(), v.object.back().first.c_str(),
                    v.object.back().second.type, v.object.back().second.text.c_str());
    }
    V root;
    Box<V> b;
    b.t.text = "inside a box, long enough to be on the heap";
    b.t.array.push_back(V());
    root.boxes.push_back(b);
    root.boxes.push_back(b);
    Box<V> c = root.boxes[0];
    c.t.text = "changed copy";
    std::pair<int, V> p;
    p.first = 7;
    p.second.text = "numbered value, long enough to be on the heap";
    root.numbered.push_back(p);
    std::pair<int, V> q = p;
    q.second.text = "a copy";
    p = q;
    root.numbered.push_back(p);
    V copy = root;
    root.boxes.clear();
    std::printf("%s | %s | %s | %s\n", copy.boxes[1].t.text.c_str(), c.t.text.c_str(), copy.numbered[0].second.text.c_str(),
                copy.numbered[1].second.text.c_str());
    std::printf("count %d %d\n", Count(root), Count(copy));
    return 0;
}
