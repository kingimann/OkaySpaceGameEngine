// The launcher's drawing kit (round 10 review).
// - Forgetting a picture (a cover whose file changed, an avatar replaced by a profile save) forgets every size copy of it: the launcher
//   caches a picture drawn small under "<path>#512" and such beside "<path>", and only "<path>" was dropped, so the old picture stayed
//   on every card that drew it small (launcher/PictureCache.hpp).
// - The icon pen draws an outline of any length; it cut outlines past 16 points with no warning (launcher/IconPen.hpp).
#include "test_framework.hpp"
#include "PictureCache.hpp"
#include "IconPen.hpp"

#include <cmath>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace {

void PictureCacheTests() {
    RUN_SUITE("launcher draw kit: forgetting a picture forgets every size copy");
    CHECK(okl::PictureCacheKey("a/cover.png", 0) == "a/cover.png");
    CHECK(okl::PictureCacheKey("a/cover.png", 512) == "a/cover.png#512");
    // two render slots; textures are numbers here (0 = "no picture", cached)
    std::map<std::string, int> caches[2];
    const std::string p = "games/x/x.okayscene", other = "games/x/x.okayscene2";
    caches[0][okl::PictureCacheKey(p, 0)] = 1;
    caches[0][okl::PictureCacheKey(p, 512)] = 2;
    caches[0][okl::PictureCacheKey(p, 1024)] = 0;
    caches[0][other] = 4;                                   // a longer key that starts with the same text: another picture
    caches[0][okl::PictureCacheKey(other, 512)] = 5;
    caches[1][okl::PictureCacheKey(p, 512)] = 6;
    caches[1]["games/x/x.okayscene#tag"] = 7;               // not a size copy
    std::vector<int> freed; std::vector<int> slots;
    const int removed = okl::DropPicture(caches, 2, p, [&](int slot, int tex) { freed.push_back(tex); slots.push_back(slot); });
    CHECK(removed == 4);
    CHECK(freed.size() == 3 && freed[0] == 1 && freed[1] == 2 && freed[2] == 6);   // the null entry is erased, not freed
    CHECK(slots.size() == 3 && slots[0] == 0 && slots[1] == 0 && slots[2] == 1);   // each texture freed with its own slot's renderer
    CHECK(caches[0].size() == 2 && caches[0].count(other) && caches[0].count(okl::PictureCacheKey(other, 512)));
    CHECK(caches[1].size() == 1 && caches[1].count("games/x/x.okayscene#tag"));
    CHECK(okl::DropPicture(caches, 2, p, [](int, int) {}) == 0);   // nothing left to forget
}

// Vertices one frame of `draw` adds to OkayUI's batch.
int VerticesOf(const std::function<void(ImDrawList*)>& draw) {
    OkayUI::ResetState();
    OkayUI::Input in; in.displayW = 320; in.displayH = 240;
    OkayUI::BeginFrame(in);
    OkayUI::EndFrameData();
    const int empty = OkayUI::GetDrawData().vertexCount;
    OkayUI::BeginFrame(in);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    draw(dl);
    OkayUI::EndFrameData();
    return OkayUI::GetDrawData().vertexCount - empty;
}

void IconPenTests() {
    RUN_SUITE("launcher draw kit: the icon pen draws every point of an outline");
    std::vector<ImVec2> zig;
    for (int i = 0; i < 40; ++i) zig.push_back(ImVec2(20.0f + (float)i * 6.0f, (i % 2) ? 40.0f : 60.0f));
    for (const int n : {6, 16, 17, 40}) {
        const int viaPen = VerticesOf([&](ImDrawList* dl) { const okl::IconPen pen{dl, ImVec2(100, 50), 1.0f}; pen.AddPolyline(zig.data(), n, IM_COL32_WHITE, 0, 1.6f); });
        const int direct = VerticesOf([&](ImDrawList* dl) { dl->AddPolyline(zig.data(), n, IM_COL32_WHITE, 0, 1.6f); });
        CHECK(direct > 0 && viaPen == direct);
        if (viaPen != direct) std::fprintf(stderr, "  %d points: %d vertices through the pen, %d drawn directly\n", n, viaPen, direct);
    }
    {   // at 150% the outline is the same one, scaled about the centre
        const int a = VerticesOf([&](ImDrawList* dl) { const okl::IconPen pen{dl, ImVec2(100, 50), 1.5f}; pen.AddPolyline(zig.data(), 20, IM_COL32_WHITE, 0, 1.6f); });
        CHECK(a == VerticesOf([&](ImDrawList* dl) { dl->AddPolyline(zig.data(), 20, IM_COL32_WHITE, 0, 1.6f); }));
    }
}

} // namespace

int main() {
    PictureCacheTests();
    IconPenTests();
    TEST_MAIN_RESULT();
}
