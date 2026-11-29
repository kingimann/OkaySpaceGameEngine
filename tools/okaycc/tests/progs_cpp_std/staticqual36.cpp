// C::f(args) inside a member function of another class D: C's static member function, not
// this->C::f ([class.mfct.non.static] p2 is for D's own class and its bases), also when C has a
// non-static f too (StoryState::Get(scene, create) beside StoryState::Get(name), called from
// DialogueRunner::SceneHost in Components/DialogueRunner.cpp). And N::f(args) of a function template
// of namespace N inside a member function that has a member f (table::TextureSize in
// Render/RHI/GLDevice.cpp).
#include <cstdio>
#include <string>
struct Scene {
    int id = 5;
};
struct St {
    int v = 1;
    static St* Get(Scene* s, bool create) {
        static St one;
        one.v = s ? s->id : (create ? 2 : 3);
        return &one;
    }
    int Get(const std::string& name) const { return (int)name.size() + v * 100; }
    int Own() const { return St::Get("ab") + Get("c"); }
};
namespace table {
template <typename T> bool Size(const T& t, int id, int& w) {
    w = (int)t.size() + id;
    return true;
}
}  // namespace table
struct H {
    std::string m = "xyz";
    int GetVar(int);
    int In(int k) { return St::Get(nullptr, k > 0)->v; }
    bool Size(int id, int& w) const { return table::Size(m, id, w); }
};
int H::GetVar(int k) {
    St* st = St::Get(nullptr, k > 0);
    return st->v;
}
int main() {
    H h;
    Scene sc;
    std::printf("%d %d %d\n", h.GetVar(1), h.In(0), St::Get(&sc, false)->Own());
    int w = 0;
    const bool ok = h.Size(4, w);
    std::printf("%d %d\n", (int)ok, w);
    return 0;
}
