// Classes of 3, 5, 6, 7 and 14 bytes copied whole: through a reference, returned and passed by
// value, assigned from a braced list ({U16(q), U16(q + 2), U16(q + 4)} into a
// std::array<std::uint16_t, 3> element: engine/src/Render/Max3dsReader.cpp's faces). Round 40 read
// and wrote such a value as its first 4 bytes (or 8 and 4), so the last bytes were lost: every 3DS
// face became 0 1 0, a degenerate triangle, and no file had a mesh. (System V AMD64 ABI 3.2.3: up to
// 8 bytes in one register, up to 16 in two; little-endian.)
#include <array>
#include <cstdint>
#include <cstdio>
#include <vector>

struct B3 { unsigned char a, b, c; };
struct B5 { unsigned char v[5]; };
struct B7 { std::uint16_t x; std::uint16_t y; unsigned char z[3]; };
struct B14 { std::uint32_t a, b; std::uint16_t c, d, e; };
using A3 = std::array<std::uint16_t, 3>;

static std::uint16_t U16(const unsigned char* d, int p) { return (std::uint16_t)(d[p] | (d[p + 1] << 8)); }
static A3 Make(const unsigned char* d) { return {U16(d, 0), U16(d, 2), U16(d, 4)}; }
static B7 Seven(int k) { B7 s{(std::uint16_t)(k + 1), (std::uint16_t)(k + 2), {(unsigned char)(k + 3), (unsigned char)(k + 4), (unsigned char)(k + 5)}}; return s; }
static int Sum(A3 a, B3 b, B5 c, B7 d, B14 e) {
    return a[0] + a[1] + a[2] + b.a + b.b + b.c + c.v[0] + c.v[4] + d.x + d.y + d.z[2] + (int)e.a + (int)e.b + e.c + e.d + e.e;
}
static void Set(A3& dst, const unsigned char* d) { dst = {U16(d, 4), U16(d, 2), U16(d, 6)}; }

int main() {
    const unsigned char bytes[8] = {0, 0, 1, 0, 2, 0, 7, 0};
    std::vector<A3> faces(3);
    for (int i = 0; i < 3; ++i) faces[i] = {U16(bytes, 0), U16(bytes, 2), U16(bytes, 4)};
    A3 m = Make(bytes);
    A3 s;
    Set(s, bytes);
    std::printf("%d %d %d | %d %d %d | %d %d %d\n", faces[2][0], faces[2][1], faces[2][2], m[0], m[1], m[2], s[0], s[1], s[2]);
    B3 b3{1, 2, 3}, c3;
    c3 = b3;
    B5 b5{{4, 5, 6, 7, 8}}, c5;
    c5 = b5;
    B7 b7 = Seven(10), c7;
    c7 = b7;
    B14 b14{100, 200, 3, 4, 5}, c14;
    c14 = b14;
    std::vector<B7> sevens;
    for (int k = 0; k < 4; ++k) sevens.push_back(Seven(k));
    std::printf("%d %d %d | %d %d | %d %d %d %d %d | %u %u %d %d %d\n", c3.a, c3.b, c3.c, c5.v[0], c5.v[4], c7.x, c7.y,
                c7.z[0], c7.z[1], c7.z[2], c14.a, c14.b, c14.c, c14.d, c14.e);
    std::printf("%d %d %d\n", Sum(m, c3, c5, c7, c14), sevens[3].z[2], sevens[1].y);
    return 0;
}
