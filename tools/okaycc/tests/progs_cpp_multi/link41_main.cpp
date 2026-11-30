// Round 41: two files that include link41.hpp: its namespace-scope constants link (one copy per
// file), and an inline function's static local with a constant initializer is one object.
#include <cstdio>
#include "link41.hpp"

int main() {
    Counter() += 1;
    int b = FromB();
    std::printf("%d %d %.4f %.4f %s %s\n", Counter(), b, (double)PiB(), (double)geo::scene_build::kPi,
                geo::scene_build::kName.c_str(), Tag());
    std::printf("%.1f %d\n", geo::scene_build::kTable[1], (int)(&Counter() != nullptr));
    Pool<int>::live *= 3;
    std::printf("%d %s\n", Pool<int>::live, Pool<int>::label.c_str());
    Clock41::Freeze(true);
    Clock41::s_scale = 0.5f;
    std::printf("%d %s\n", (int)FrozenSeenByB(), Clock41::s_name);
    return 0;
}
