// Round 41: names of a header that two files include (link41_main.cpp, link41_b.cpp).
#pragma once
#include <string>

namespace geo {
namespace scene_build {
// A const object at namespace scope that is not inline or extern has internal linkage
// ([basic.link] p3.2): each file has its own, and two files that include it still link.
const float kPi = 3.14159265f;
const double kTable[3] = {0.5, 1.5, 2.5};
const std::string kName = "scene";
const char* const kNone[] = {nullptr};       // an array of const pointers is const too
char* const kNoPtr = nullptr;
}  // namespace scene_build
}  // namespace geo

// An inline function's static local is one object in the whole program ([dcl.inline] p6), also
// when its initializer is a constant (no guard needed).
inline int& Counter() {
    static int n = 100;
    return n;
}
inline const char* Tag() {
    static const char* t = "tag";
    return t;
}
// A static data member of a class template: defined in every file that uses the instance, one
// object in the program ([temp.static] p1).
template <class T>
struct Pool {
    static int live;
    static std::string label;
};
template <class T> int Pool<T>::live = 1;
template <class T> std::string Pool<T>::label = "pool";

// An inline static data member (static inline bool s_frozen = false; in okay/Core/Time.hpp) is one
// object in the program ([dcl.inline] p6): set through an inline function in one file, read in another.
struct Clock41 {
    static inline bool s_frozen = false;
    static inline float s_scale = 1.0f;
    static inline const char* s_name = "clock";
    static void Freeze(bool f) { s_frozen = f; }
};

int FromB();
bool FrozenSeenByB();
float PiB();
