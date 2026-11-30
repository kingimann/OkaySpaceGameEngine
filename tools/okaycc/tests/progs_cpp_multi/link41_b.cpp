#include "link41.hpp"

int FromB() {
    Counter() += 10;
    Pool<int>::live += 5;
    Pool<int>::label += "+b";
    return Counter() + (int)geo::scene_build::kName.size() + (int)geo::scene_build::kTable[2];
}
float PiB() { return geo::scene_build::kPi * 2.0f + (geo::scene_build::kNone[0] == nullptr && !geo::scene_build::kNoPtr ? 1.0f : 0.0f); }
bool FrozenSeenByB() { return Clock41::s_frozen && Clock41::s_scale == 0.5f; }
