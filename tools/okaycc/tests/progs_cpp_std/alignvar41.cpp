// alignas on data members and variables ([dcl.align] p1-p5): a member's offset and its class's
// alignment and size follow the strictest alignas (Slot<T>'s alignas(T) unsigned char data[sizeof(T)],
// okay/Core/Memory.hpp). Round 40 dropped it before a byte buffer (wrong offsets) and refused it elsewhere.
#include <cstdio>
#include <cstddef>
#include <cstdint>
#include <new>
template <class T>
struct Slot {
    bool full = false;
    alignas(T) unsigned char data[sizeof(T)];
    T* get() { return reinterpret_cast<T*>(data); }
};
struct V { char c; alignas(16) float v[4]; int tail; };
struct W { char c; alignas(8) char b; alignas(double) std::uint8_t raw[3]; };
int main() {
    std::printf("%d %d\n", (int)sizeof(Slot<double>), (int)alignof(Slot<double>));
    std::printf("%d %d %d\n", (int)sizeof(V), (int)alignof(V), (int)offsetof(V, v));
    std::printf("%d %d %d %d\n", (int)sizeof(W), (int)alignof(W), (int)offsetof(W, b), (int)offsetof(W, raw));
    Slot<double> s;
    new (s.data) double(2.5);
    alignas(16) char buf[32];
    alignas(8) int x = 5;
    buf[0] = 'q';
    std::printf("%.1f %c %d\n", *s.get(), buf[0], x);
    return 0;
}
