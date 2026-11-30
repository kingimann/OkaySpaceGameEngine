// expect: whose copy constructor is deleted
// Round 42: vector::insert(pos, const T &) of a move-only class (it copies the element).
#include <memory>
#include <vector>
struct Holder {
    std::unique_ptr<int> p;
};
int main() {
    std::vector<Holder> v;
    v.push_back(Holder());
    const Holder &c = v[0];
    v.insert(v.begin(), c);
    return static_cast<int>(v.size());
}
