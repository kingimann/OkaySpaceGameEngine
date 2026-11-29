#include "test_framework.hpp"
#include "EditorIcons.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <set>
#include <string>
#include <vector>

// The editor's one icon set (shared/EditorIcons.hpp): every icon of the two old sets (the toolbar's TbIcon and the Hierarchy's
// HierIcon) is still there, every icon draws something, inside its square, in the colour it was given.
using namespace okaypanels;

namespace {

// A pen that records what is drawn: how many calls, the bounding box of every point, and the colours used.
struct RecPen {
    int calls = 0;
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    std::set<std::uint32_t> colours;
    void pt(float x, float y) { x0 = std::min(x0, x); y0 = std::min(y0, y); x1 = std::max(x1, x); y1 = std::max(y1, y); }
    void box(float ax, float ay, float bx, float by, std::uint32_t c) { ++calls; pt(ax, ay); pt(bx, by); colours.insert(c); }
    void line(float ax, float ay, float bx, float by, std::uint32_t c, float) { box(ax, ay, bx, by, c); }
    void rect(float ax, float ay, float bx, float by, std::uint32_t c, float, float) { box(ax, ay, bx, by, c); }
    void rectFilled(float ax, float ay, float bx, float by, std::uint32_t c, float) { box(ax, ay, bx, by, c); }
    void circle(float cx, float cy, float r, std::uint32_t c, int, float) { box(cx - r, cy - r, cx + r, cy + r, c); }
    void circleFilled(float cx, float cy, float r, std::uint32_t c, int) { box(cx - r, cy - r, cx + r, cy + r, c); }
    void triangleFilled(float ax, float ay, float bx, float by, float cx, float cy, std::uint32_t c) {
        box(ax, ay, bx, by, c); pt(cx, cy);
    }
    void polyline(const float* xy, int n, std::uint32_t c, bool, float) {
        ++calls; colours.insert(c);
        for (int i = 0; i < n; ++i) pt(xy[i * 2], xy[i * 2 + 1]);
    }
    void arc(float cx, float cy, float r, float a0, float a1, int, std::uint32_t c, float) {   // the points on the arc itself
        ++calls; colours.insert(c);
        for (int i = 0; i <= 16; ++i) { const float a = a0 + (a1 - a0) * (float)i / 16.0f; pt(cx + std::cos(a) * r, cy + std::sin(a) * r); }
    }
};

}  // namespace

int main() {
    RUN_SUITE("editor icons");

    // Every name of the old toolbar set (TbIcon) and the old Hierarchy set (HierIcon) is still an icon.
    // dup-allow-begin: the required icon names, spelled out on purpose so a renamed icon fails this test
    const char* oldToolbar[] = {"More", "Plus", "Move", "Rotate", "Scale", "Global", "Local", "Snap", "Frame", "Search", "Clear",
                                "Expand", "Collapse", "Sort", "Folder", "Grid", "List", "Star", "Shapes", "Steps", "Spin", "Bend",
                                "Brush", "Sparkle", "Import", "PanelLeft"};
    // dup-allow-end
    // dup-allow-begin: the required icon names, spelled out on purpose so a renamed icon fails this test
    const char* oldHierarchy[] = {"Dot", "Camera", "Light", "Canvas", "Button", "Toggle", "Bar", "Field", "Dropdown", "Image", "Panel",
                                  "Radial", "EventSystem", "Mesh", "Text", "Particles", "Tilemap", "Sprite", "Audio", "Group"};   // Group was "Folder"
    // dup-allow-end
    // The icons the redesign plan lists (section 3.3).
    // dup-allow-begin: the required icon names, spelled out on purpose so a renamed icon fails this test
    const char* planned[] = {"Play", "Stop", "Pause", "Step", "Undo", "Redo", "Save", "Saved", "Export", "Add", "Objects", "Files",
                             "Messages", "Problems", "Settings", "Help", "Pose", "Show", "Hide", "Lock", "Pin", "ShowOnly", "Layout",
                             "FoldRight", "View2D", "View3D", "EditScreen", "Player", "Vehicle", "Look", "PhysicsBody", "CollisionShape",
                             "DetectionZone", "Script", "VisualScript", "Animation", "Terrain", "ObjectTemplate", "Keyboard"};
    // dup-allow-end
    for (const char* n : oldToolbar)   { Icon ic; CHECK(IconFromName(n, ic)); }
    for (const char* n : oldHierarchy) { Icon ic; CHECK(IconFromName(n, ic)); }
    for (const char* n : planned)      { Icon ic; CHECK(IconFromName(n, ic)); }
    CHECK(kIconCount == (int)(sizeof(oldHierarchy) / sizeof(*oldHierarchy)) + (int)(sizeof(oldToolbar) / sizeof(*oldToolbar)) +
                        (int)(sizeof(planned) / sizeof(*planned)));   // nothing else, nothing missing
    Icon bad; CHECK(!IconFromName("NoSuchIcon", bad)); CHECK(!IconFromName(nullptr, bad));

    // Names are unique and round trip.
    std::set<std::string> seen;
    for (int i = 0; i < kIconCount; ++i) {
        const char* n = IconName((Icon)i);
        CHECK(n && *n);
        CHECK(seen.insert(n).second);
        Icon back; CHECK(IconFromName(n, back) && (int)back == i);
    }

    // Each icon draws something, inside its square, in the colour given.
    const float cx = 100.0f, cy = 50.0f, s = 20.0f;
    const std::uint32_t mine = IconCol(10, 200, 30, 255);
    for (int i = 0; i < kIconCount; ++i) {
        const Icon ic = (Icon)i;
        RecPen p;
        DrawIcon(p, ic, cx, cy, s, mine);
        CHECK(p.calls > 0);
        CHECK(p.x1 > p.x0 || p.y1 > p.y0);                                  // not a single point
        CHECK(p.x0 >= cx - s * 0.62f && p.x1 <= cx + s * 0.62f);          // inside the square
        CHECK(p.y0 >= cy - s * 0.62f && p.y1 <= cy + s * 0.62f);
        CHECK(p.colours.count(mine) == 1);                                  // the caller's colour is used
        // Colour 0: the object kinds keep their own colour, the others a plain grey; never a transparent pen.
        RecPen q;
        DrawIcon(q, ic, cx, cy, s);
        CHECK(q.calls > 0);
        CHECK(q.colours.count(0u) == 0);
        CHECK(q.colours.count(mine) == 0);
    }
    // Drawing is the same at the same place and size (no hidden state).
    { RecPen a, b; DrawIcon(a, Icon::Play, 5, 5, 16, mine); DrawIcon(b, Icon::Play, 5, 5, 16, mine); CHECK(a.calls == b.calls && a.x0 == b.x0 && a.y1 == b.y1); }
    // Bigger icon, bigger drawing.
    { RecPen a, b; DrawIcon(a, Icon::Export, 0, 0, 10, mine); DrawIcon(b, Icon::Export, 0, 0, 40, mine); CHECK((b.x1 - b.x0) > (a.x1 - a.x0) * 3.0f); }
    // Undo and Redo are mirror images.
    {
        RecPen a, b; DrawIcon(a, Icon::Undo, 0, 0, 40, mine); DrawIcon(b, Icon::Redo, 0, 0, 40, mine);
        CHECK(a.calls == b.calls);
        CHECK(std::fabs((a.x0 + a.x1) + (b.x0 + b.x1)) < 3.0f);   // centres mirror about the middle
    }
    TEST_MAIN_RESULT();
}
