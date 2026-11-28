// Round 34: namespace-scope arrays of aggregates whose elements name constants are constant
// data ([basic.start.static] p2, [expr.const]): a constexpr object is const ([dcl.constexpr]
// p10), so its name is its value in a braced list (Input/GamepadInfo.cpp), and the name of a
// global array is the address of its first element ([conv.array]; a table of name lists,
// Render/FbxSceneInternal.hpp).
#include <cstdint>
#include <cstdio>

enum class Fam { A, B, C };
namespace {
constexpr std::uint16_t kM = 0x045E, kS = 0x054C;
constexpr int kTwice = 2 * 21;
constexpr double kHalf = 0.5;
const int kBase = 7;
struct Row { std::uint16_t vendor, product; Fam family; };
const Row kRows[] = {{kM, 0x028E, Fam::A}, {kS, 2, Fam::C}, {kM + 1, kBase * 2, Fam::B}};
struct Name { const char *n; int v; double w; };
static const Name kNames[] = {{"a", kBase, kHalf}, {"b", -kTwice, kHalf * 3}};
}  // namespace
namespace q {
constexpr int kQ = 3;
const int arr[] = {kQ, kQ + 1};
}  // namespace q

const char *const kNone[] = {nullptr};
const char *const kBaseNames[] = {"base_color", "baseColor", nullptr};
const char *const kRough[] = {"roughness", nullptr};
struct PbrSet { const char *id; std::uint32_t cls; const char *const *base; const char *const *rough; };
const PbrSet kSets[] = {{"phys", 0x3d6b1cecu, kBaseNames, kRough}, {"none", 0u, kNone, kBaseNames}};

static int count(const char *const *list) {
    int n = 0;
    while (list[n]) ++n;
    return n;
}

int main() {
    for (const Row &r : kRows) std::printf("%x %x %d\n", r.vendor, r.product, (int)r.family);
    std::printf("%s %d %.2f %s %d %.2f\n", kNames[0].n, kNames[0].v, kNames[0].w, kNames[1].n, kNames[1].v, kNames[1].w);
    std::printf("%d %d\n", q::arr[0], q::arr[1]);
    for (const PbrSet &s : kSets)
        std::printf("%s %x %d %d %s\n", s.id, s.cls, count(s.base), count(s.rough), s.rough[0] ? s.rough[0] : "-");
    return 0;
}
