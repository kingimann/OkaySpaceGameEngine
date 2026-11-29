#pragma once
// The editor's one icon set (owner's redesign, docs/design/editor_redesign.md section 3.3): drawn vector icons, no icon font, no
// picture files. It replaces the two older sets (the toolbar's TbIcon in editor/EditorWidgets and the Hierarchy's HierIcon in
// shared/HierarchyPanelModel.hpp): every old icon is here under the same name (Group is the Hierarchy's old "Folder"), and the
// new ones are the ones the plan lists.
//
// Drawn through a tiny "Pen" so both toolkits (Dear ImGui in the editor, OkayUI in its screens) draw the same shapes. All
// coordinates are screen pixels; a Pen has:
//   line(x0, y0, x1, y1, col, thickness)            rect(x0, y0, x1, y1, col, rounding, thickness)
//   rectFilled(x0, y0, x1, y1, col, rounding)       circle(cx, cy, r, col, segments, thickness)
//   circleFilled(cx, cy, r, col, segments)          triangleFilled(ax, ay, bx, by, cx, cy, col)
//   polyline(const float* xy, n, col, closed, thickness)   arc(cx, cy, r, a0, a1, segments, col, thickness)
// An icon is a function of a centre, a size (the icon fits in about a 0.9 * size square) and a colour, so it is sharp at any
// scale. Written from the shapes the plan describes, in our own code; nothing is taken from any other product's icons.
#include <cstdint>
#include <cstring>

namespace okaypanels {

/// A colour packed as the draw lists of both toolkits take it: 0xAABBGGRR (bytes R, G, B, A in memory).
constexpr std::uint32_t IconCol(unsigned r, unsigned g, unsigned b, unsigned a = 255u) {
    return (r & 0xffu) | ((g & 0xffu) << 8) | ((b & 0xffu) << 16) | ((a & 0xffu) << 24);
}

/// Every icon. The first block is what the Hierarchy shows for an object's kind (these keep their own colour when the caller gives
/// colour 0); the rest tint with the colour the caller gives.
enum class Icon : int {
    // what an object is (Hierarchy rows): the first match of its components decides
    Dot = 0, Camera, Light, Canvas, Button, Toggle, Bar, Field, Dropdown, Image, Panel, Radial, EventSystem, Mesh, Text, Particles,
    Tilemap, Sprite, Audio, Group,
    // toolbars and panels
    More, Plus, Move, Rotate, Scale, Global, Local, Snap, Frame, Search, Clear, Expand, Collapse, Sort, Folder, Grid, List,
    // the Modeling window's page list and its fold button
    Star, Shapes, Steps, Spin, Bend, Brush, Sparkle, Import, PanelLeft,
    // the top bar and the status bar
    Play, Stop, Pause, Step, Undo, Redo, Save, Saved, Export,
    // the shelf and the panels
    Add, Objects, Files, Messages, Problems, Settings, Help, Pose, Show, Hide, Lock, Pin, ShowOnly, Layout, FoldRight, View2D, View3D,
    // objects and their parts
    EditScreen, Player, Vehicle, Look, PhysicsBody, CollisionShape, DetectionZone, Script, VisualScript, Animation, Terrain,
    ObjectTemplate, Keyboard,
    Count
};

constexpr int kIconCount = (int)Icon::Count;

/// The icon's name, as written in the enum ("Camera", "PanelLeft"). Never null.
inline const char* IconName(Icon ic) {
    // dup-allow-begin: the names, spelled out once here; tests/test_editor_icons.cpp spells the required ones out again on purpose
    static const char* const kNames[kIconCount] = {
        "Dot", "Camera", "Light", "Canvas", "Button", "Toggle", "Bar", "Field", "Dropdown", "Image", "Panel", "Radial", "EventSystem",
        "Mesh", "Text", "Particles", "Tilemap", "Sprite", "Audio", "Group",
        "More", "Plus", "Move", "Rotate", "Scale", "Global", "Local", "Snap", "Frame", "Search", "Clear", "Expand", "Collapse", "Sort",
        "Folder", "Grid", "List",
        "Star", "Shapes", "Steps", "Spin", "Bend", "Brush", "Sparkle", "Import", "PanelLeft",
        "Play", "Stop", "Pause", "Step", "Undo", "Redo", "Save", "Saved", "Export",
        "Add", "Objects", "Files", "Messages", "Problems", "Settings", "Help", "Pose", "Show", "Hide", "Lock", "Pin", "ShowOnly",
        "Layout", "FoldRight", "View2D", "View3D",
        "EditScreen", "Player", "Vehicle", "Look", "PhysicsBody", "CollisionShape", "DetectionZone", "Script", "VisualScript",
        "Animation", "Terrain", "ObjectTemplate", "Keyboard"};
    // dup-allow-end
    const int i = (int)ic;
    return i >= 0 && i < kIconCount ? kNames[i] : "";
}

/// The icon of that name; false when there is none.
inline bool IconFromName(const char* name, Icon& out) {
    if (!name) return false;
    for (int i = 0; i < kIconCount; ++i)
        if (std::strcmp(IconName((Icon)i), name) == 0) { out = (Icon)i; return true; }
    return false;
}

/// True for the icons that draw in their own colour when the caller passes colour 0 (the object kinds of the Hierarchy).
constexpr bool IconHasOwnColour(Icon ic) { return (int)ic >= (int)Icon::Dot && (int)ic <= (int)Icon::Group; }

/// Draws `ic` centred on (cx, cy), `s` pixels across, in `col`. Colour 0 means "your own colour" for the object kinds and a plain
/// light grey for every other icon.
template <class Pen>
void DrawIcon(Pen& p, Icon ic, float cx, float cy, float s, std::uint32_t given = 0) {
    const float t = 1.6f;   // the stroke
    const std::uint32_t col = given ? given : IconCol(200, 204, 212, 235);
    auto px = [&](float k) { return cx + s * k; };
    auto py = [&](float k) { return cy + s * k; };
    auto ln = [&](float x0, float y0, float x1, float y1, std::uint32_t c, float w) { p.line(px(x0), py(y0), px(x1), py(y1), c, w); };
    auto poly = [&](const float* k, int n, std::uint32_t c, bool closed, float w) {
        float xy[64];
        if (n > 32) n = 32;
        for (int i = 0; i < n; ++i) { xy[i * 2] = px(k[i * 2]); xy[i * 2 + 1] = py(k[i * 2 + 1]); }
        p.polyline(xy, n, c, closed, w);
    };
    auto ellipse = [&](float ox, float oy, float rx, float ry, std::uint32_t c, float w) {   // 16 points
        static const float kc[16] = {1.0f, 0.92387953f, 0.70710678f, 0.38268343f, 0.0f, -0.38268343f, -0.70710678f, -0.92387953f,
                                     -1.0f, -0.92387953f, -0.70710678f, -0.38268343f, 0.0f, 0.38268343f, 0.70710678f, 0.92387953f};
        static const float ks[16] = {0.0f, 0.38268343f, 0.70710678f, 0.92387953f, 1.0f, 0.92387953f, 0.70710678f, 0.38268343f,
                                     0.0f, -0.38268343f, -0.70710678f, -0.92387953f, -1.0f, -0.92387953f, -0.70710678f, -0.38268343f};
        float k[32];
        for (int i = 0; i < 16; ++i) { k[i * 2] = ox + kc[i] * rx; k[i * 2 + 1] = oy + ks[i] * ry; }
        poly(k, 16, c, true, w);
    };
    auto dashedCircle = [&](float ox, float oy, float r, std::uint32_t c, float w) {   // eight short arcs
        for (int i = 0; i < 8; ++i) {
            const float a0 = (float)i * 0.78539816f;
            p.arc(px(ox), py(oy), s * r, a0, a0 + 0.46f, 4, c, w);
        }
    };
    auto cube = [&](float ox, float oy, float r, std::uint32_t c, float w) {   // a hexagon outline with three inner edges
        const float h = r * 0.5f;
        const float k[12] = {ox, oy - r, ox + r, oy - h, ox + r, oy + h, ox, oy + r, ox - r, oy + h, ox - r, oy - h};
        poly(k, 6, c, true, w);
        ln(ox - r, oy - h, ox, oy, c, w); ln(ox + r, oy - h, ox, oy, c, w); ln(ox, oy, ox, oy + r, c, w);
    };
    // A filled arrow head with its tip at (x, y) pointing along (dx, dy); `a` is its length and half width.
    auto arrowHead = [&](float x, float y, float dx, float dy, float a, std::uint32_t c) {
        const float bx = x - dx * a, by = y - dy * a;
        p.triangleFilled(px(x), py(y), px(bx - dy * a), py(by + dx * a), px(bx + dy * a), py(by - dx * a), c);
    };

    // ---- the object kinds (their own colour when none is given; the shapes and colours the Hierarchy always drew) ----------
    const float r = s * 0.36f;
    auto own = [&](unsigned cr, unsigned cg, unsigned cb) { return given ? given : IconCol(cr, cg, cb, 235); };
    auto tint = [](std::uint32_t c, unsigned a) { return (c & 0x00ffffffu) | ((a & 0xffu) << 24); };
    switch (ic) {
    case Icon::Camera: {
        const std::uint32_t c = own(120, 170, 250);
        p.rect(cx - r, cy - r * 0.7f, cx + r * 0.45f, cy + r * 0.7f, c, 1.5f, 1.6f);
        p.triangleFilled(cx + r * 0.5f, cy, cx + r, cy - r * 0.55f, cx + r, cy + r * 0.55f, c);
        return;
    }
    case Icon::Light: {
        const std::uint32_t c = own(250, 215, 120);
        p.circleFilled(cx, cy, r * 0.5f, c, 10);
        static const float kc[8] = {1.0f, 0.70710678f, 0.0f, -0.70710678f, -1.0f, -0.70710678f, 0.0f, 0.70710678f};
        static const float ks[8] = {0.0f, 0.70710678f, 1.0f, 0.70710678f, 0.0f, -0.70710678f, -1.0f, -0.70710678f};
        for (int k = 0; k < 8; ++k)
            p.line(cx + kc[k] * r * 0.72f, cy + ks[k] * r * 0.72f, cx + kc[k] * r * 1.05f, cy + ks[k] * r * 1.05f, c, 1.4f);
        return;
    }
    case Icon::Canvas: {
        const std::uint32_t c = own(120, 200, 235);
        p.rect(cx - r, cy - r * 0.75f, cx + r, cy + r * 0.55f, c, 1.5f, 1.5f);
        p.line(cx - r * 0.4f, cy + r * 0.95f, cx + r * 0.4f, cy + r * 0.95f, c, 1.5f);
        return;
    }
    case Icon::Button: {
        const std::uint32_t c = own(110, 170, 250);
        p.rectFilled(cx - r, cy - r * 0.55f, cx + r, cy + r * 0.55f, c, r * 0.45f);
        p.circleFilled(cx, cy, r * 0.22f, IconCol(20, 24, 32), 8);
        return;
    }
    case Icon::Toggle: {
        const std::uint32_t c = own(110, 200, 150);
        p.rect(cx - r, cy - r * 0.5f, cx + r, cy + r * 0.5f, c, r * 0.5f, 1.4f);
        p.circleFilled(cx + r * 0.45f, cy, r * 0.32f, c, 10);
        return;
    }
    case Icon::Bar: {
        const std::uint32_t c = own(110, 200, 150);
        p.rect(cx - r, cy - r * 0.28f, cx + r, cy + r * 0.28f, c, r * 0.28f, 1.3f);
        p.rectFilled(cx - r, cy - r * 0.28f, cx + r * 0.15f, cy + r * 0.28f, c, r * 0.28f);
        return;
    }
    case Icon::Field: case Icon::Dropdown: {
        const std::uint32_t c = own(170, 180, 200);
        p.rect(cx - r, cy - r * 0.55f, cx + r, cy + r * 0.55f, c, 2.0f, 1.4f);
        if (ic == Icon::Dropdown) p.triangleFilled(cx + r * 0.2f, cy - r * 0.15f, cx + r * 0.7f, cy - r * 0.15f, cx + r * 0.45f, cy + r * 0.2f, c);
        else p.line(cx - r * 0.55f, cy - r * 0.3f, cx - r * 0.55f, cy + r * 0.3f, c, 1.4f);
        return;
    }
    case Icon::Image: {
        const std::uint32_t c = own(130, 220, 150);
        p.rect(cx - r, cy - r * 0.8f, cx + r, cy + r * 0.8f, c, 1.5f, 1.4f);
        p.triangleFilled(cx - r * 0.7f, cy + r * 0.6f, cx, cy - r * 0.1f, cx + r * 0.7f, cy + r * 0.6f, c);
        return;
    }
    case Icon::Panel: {
        const std::uint32_t c = own(150, 165, 195);
        p.rectFilled(cx - r, cy - r * 0.75f, cx + r, cy + r * 0.75f, tint(c, 60), 2.5f);
        p.rect(cx - r, cy - r * 0.75f, cx + r, cy + r * 0.75f, c, 2.5f, 1.4f);
        return;
    }
    case Icon::Radial: {
        const std::uint32_t c = own(110, 200, 150);
        p.circle(cx, cy, r * 0.8f, tint(c, 90), 16, 1.6f);
        p.arc(cx, cy, r * 0.8f, -1.57f, 1.2f, 10, c, 1.8f);
        return;
    }
    case Icon::EventSystem: {
        const std::uint32_t c = own(170, 180, 200);
        const float pts[8] = {cx - r * 0.6f, cy - r, cx - r * 0.6f, cy + r * 0.6f, cx - r * 0.15f, cy + r * 0.2f, cx + r * 0.5f, cy + r * 0.2f};
        p.polyline(pts, 4, c, true, 1.4f);
        return;
    }
    case Icon::Mesh: {   // a little isometric cube
        const std::uint32_t c = own(120, 170, 250);
        p.rect(cx - r, cy - r * 0.45f, cx + r * 0.45f, cy + r, c, 0.0f, 1.5f);
        p.line(cx - r, cy - r * 0.45f, cx - r * 0.45f, cy - r, c, 1.5f);
        p.line(cx - r * 0.45f, cy - r, cx + r, cy - r, c, 1.5f);
        p.line(cx + r, cy - r, cx + r, cy + r * 0.45f, c, 1.5f);
        p.line(cx + r, cy + r * 0.45f, cx + r * 0.45f, cy + r, c, 1.5f);
        p.line(cx + r * 0.45f, cy - r * 0.45f, cx + r, cy - r, c, 1.2f);
        return;
    }
    case Icon::Text: {
        const std::uint32_t c = own(190, 160, 250);
        p.line(cx - r, cy - r, cx + r, cy - r, c, 1.8f);
        p.line(cx, cy - r, cx, cy + r, c, 1.8f);
        return;
    }
    case Icon::Particles: {
        const std::uint32_t c = own(250, 170, 110);
        p.circleFilled(cx - r * 0.5f, cy + r * 0.45f, r * 0.30f, c, 8);
        p.circleFilled(cx + r * 0.45f, cy - r * 0.05f, r * 0.24f, c, 8);
        p.circleFilled(cx - r * 0.05f, cy - r * 0.6f, r * 0.18f, c, 8);
        return;
    }
    case Icon::Tilemap: {
        const std::uint32_t c = own(110, 210, 210);
        p.rect(cx - r, cy - r, cx + r, cy + r, c, 0.0f, 1.4f);
        p.line(cx, cy - r, cx, cy + r, c, 1.2f);
        p.line(cx - r, cy, cx + r, cy, c, 1.2f);
        return;
    }
    case Icon::Sprite: {   // a frame, a sun and a mountain
        const std::uint32_t c = own(130, 220, 150);
        p.rect(cx - r, cy - r, cx + r, cy + r, c, 1.5f, 1.4f);
        p.circleFilled(cx - r * 0.4f, cy - r * 0.4f, r * 0.2f, c, 8);
        p.triangleFilled(cx - r * 0.7f, cy + r * 0.8f, cx + r * 0.1f, cy - r * 0.1f, cx + r * 0.85f, cy + r * 0.8f, c);
        return;
    }
    case Icon::Audio: {
        const std::uint32_t c = own(250, 170, 110);
        p.rectFilled(cx - r, cy - r * 0.45f, cx - r * 0.25f, cy + r * 0.45f, c, 1.0f);
        p.triangleFilled(cx - r * 0.35f, cy, cx + r * 0.5f, cy - r * 0.8f, cx + r * 0.5f, cy + r * 0.8f, c);
        return;
    }
    case Icon::Group: {   // an object that holds other objects
        const std::uint32_t c = own(170, 175, 190);
        p.rect(cx - r, cy - r * 0.55f, cx + r, cy + r * 0.75f, c, 1.5f, 1.3f);
        p.line(cx - r, cy - r * 0.55f, cx - r * 0.6f, cy - r * 0.9f, c, 1.3f);
        p.line(cx - r * 0.6f, cy - r * 0.9f, cx - r * 0.05f, cy - r * 0.9f, c, 1.3f);
        p.line(cx - r * 0.05f, cy - r * 0.9f, cx + r * 0.15f, cy - r * 0.55f, c, 1.3f);
        return;
    }
    case Icon::Dot:
        p.circleFilled(cx, cy, r * 0.32f, given ? given : IconCol(150, 155, 165, 200), 8);
        return;
    default: break;
    }

    // ---- the rest tint with `col` ------------------------------------------------------------------------------------------
    switch (ic) {
    case Icon::More:
        for (int i = -1; i <= 1; ++i) p.circleFilled(px((float)i * 0.36f), cy, s * 0.1f, col, 8);
        break;
    case Icon::Plus:
        ln(-0.4f, 0, 0.4f, 0, col, t + 0.4f); ln(0, -0.4f, 0, 0.4f, col, t + 0.4f);
        break;
    case Icon::Move: {
        const float a = 0.48f, h = 0.16f;
        ln(-a, 0, a, 0, col, t); ln(0, -a, 0, a, col, t);
        arrowHead(a + 0.03f, 0, 1, 0, h, col); arrowHead(-a - 0.03f, 0, -1, 0, h, col);
        arrowHead(0, -a - 0.03f, 0, -1, h, col); arrowHead(0, a + 0.03f, 0, 1, h, col);
        break; }
    case Icon::Rotate: {
        const float rr = 0.38f;
        p.arc(cx, cy, s * rr, 0.4712389f, 5.4977871f, 18, col, t);   // 0.15 pi to 1.75 pi
        const float ex = rr * 0.8910065f, ey = rr * 0.4539905f, a = 0.17f;   // the end of the arc
        p.triangleFilled(px(ex - a), py(ey - a * 0.2f), px(ex + a), py(ey - a * 0.2f), px(ex), py(ey + a * 1.1f), col);
        break; }
    case Icon::Scale: {
        const float k = 0.42f;
        p.rect(px(-k), py(-k * 0.1f), px(k * 0.1f), py(k), col, 1.0f, t);
        ln(-k * 0.1f, k * 0.1f, k, -k, col, t); ln(k, -k, k * 0.35f, -k, col, t); ln(k, -k, k, -k * 0.35f, col, t);
        break; }
    case Icon::Global: {
        const float k = 0.42f;
        p.circle(cx, cy, s * k, col, 20, t);
        ellipse(0, 0, k * 0.42f, k, col, t * 0.8f);
        ln(-k, 0, k, 0, col, t * 0.8f);
        break; }
    case Icon::Local: case Icon::View3D:
        cube(0, 0, 0.42f, col, t);
        break;
    case Icon::Snap: {   // a magnet
        const float k = 0.3f, top = -0.4f;
        const std::uint32_t red = IconCol(230, 90, 90);
        p.arc(cx, py(0.05f), s * k, 0.0f, 3.14159265f, 14, col, t + 1.6f);
        ln(-k, 0.05f, -k, top, col, t + 1.6f); ln(k, 0.05f, k, top, col, t + 1.6f);
        ln(-k, top + 0.18f, -k, top, red, t + 1.8f); ln(k, top + 0.18f, k, top, red, t + 1.8f);
        break; }
    case Icon::Frame: {   // corner brackets round a dot
        const float k = 0.44f, a = 0.2f;
        for (int sx = -1; sx <= 1; sx += 2)
            for (int sy = -1; sy <= 1; sy += 2) {
                ln(sx * k, sy * k, sx * k - sx * a, sy * k, col, t); ln(sx * k, sy * k, sx * k, sy * k - sy * a, col, t);
            }
        p.circleFilled(cx, cy, s * 0.12f, col, 8);
        break; }
    case Icon::Search: {
        const float k = 0.27f;
        p.circle(px(-0.08f), py(-0.08f), s * k, col, 14, t);
        ln(-0.08f + k * 0.7f, -0.08f + k * 0.7f, 0.4f, 0.4f, col, t + 0.6f);
        break; }
    case Icon::Clear: {   // a circle with a slash
        const float k = 0.38f;
        p.circle(cx, cy, s * k, col, 18, t);
        ln(-k * 0.7f, k * 0.7f, k * 0.7f, -k * 0.7f, col, t);
        break; }
    case Icon::Expand: case Icon::Collapse: {
        const float k = 0.3f, d = ic == Icon::Expand ? 1.0f : -1.0f;
        for (int i = 0; i < 2; ++i) {
            const float y = i ? 0.22f : -0.22f;
            ln(-k, y - d * k * 0.5f, 0, y + d * k * 0.5f, col, t); ln(0, y + d * k * 0.5f, k, y - d * k * 0.5f, col, t);
        }
        break; }
    case Icon::Folder: case Icon::Files: {
        const float w = 0.46f, h = 0.34f;
        const float dx = ic == Icon::Files ? -0.06f : 0.0f, dy = ic == Icon::Files ? 0.06f : 0.0f;
        if (ic == Icon::Files) {   // a page sticking out of the back
            const float pg[8] = {0.02f, -0.34f, 0.3f, -0.34f, 0.3f, 0.08f, 0.02f, 0.08f};
            poly(pg, 4, col, true, t);
            ln(0.1f, -0.22f, 0.22f, -0.22f, col, t * 0.8f); ln(0.1f, -0.12f, 0.22f, -0.12f, col, t * 0.8f);
        }
        p.rect(px(dx - w), py(dy - h * 0.6f), px(dx + w * 0.84f), py(dy + h), col, 1.5f, t);
        ln(dx - w, dy - h * 0.6f, dx - w, dy - h * 1.1f, col, t);
        ln(dx - w, dy - h * 1.1f, dx - w * 0.15f, dy - h * 1.1f, col, t);
        ln(dx - w * 0.15f, dy - h * 1.1f, dx + w * 0.05f, dy - h * 0.6f, col, t);
        break; }
    case Icon::Grid: {
        const float g = 0.17f, o = 0.2f;
        for (int i = -1; i <= 1; i += 2)
            for (int j = -1; j <= 1; j += 2) p.rectFilled(px(i * o - g), py(j * o - g), px(i * o + g), py(j * o + g), col, 1.0f);
        break; }
    case Icon::List: {
        for (int k = -1; k <= 1; ++k) {
            const float y = k * 0.26f;
            p.circleFilled(px(-0.36f), py(y), s * 0.06f, col, 6);
            ln(-0.22f, y, 0.42f, y, col, t);
        }
        break; }
    case Icon::Star: {   // five points: the Easy page
        // cos and sin of (-90 + 36 i) degrees, written out
        static const float kc[10] = {0.0f, 0.58778525f, 0.95105652f, 0.95105652f, 0.58778525f, 0.0f, -0.58778525f, -0.95105652f, -0.95105652f, -0.58778525f};
        static const float ks[10] = {-1.0f, -0.80901699f, -0.30901699f, 0.30901699f, 0.80901699f, 1.0f, 0.80901699f, 0.30901699f, -0.30901699f, -0.80901699f};
        float k[20];
        for (int i = 0; i < 10; ++i) {
            const float rad = (i & 1) ? 0.2f : 0.46f;
            k[i * 2] = kc[i] * rad; k[i * 2 + 1] = ks[i] * rad + 0.04f;
        }
        poly(k, 10, col, true, t);
        break; }
    case Icon::Shapes:   // a ball in front of a box
        p.rect(px(-0.44f), py(-0.44f), px(0.08f), py(0.08f), col, 1.0f, t);
        p.circle(px(0.16f), py(0.16f), s * 0.24f, col, 16, t);
        break;
    case Icon::Steps: {   // a staircase
        const float u = 0.28f, x0 = -0.42f, y0 = 0.42f;
        const float k[16] = {x0, y0, x0, y0 - u, x0 + u, y0 - u, x0 + u, y0 - 2 * u, x0 + 2 * u, y0 - 2 * u, x0 + 2 * u, y0 - 3 * u, x0 + 3 * u, y0 - 3 * u, x0 + 3 * u, y0};
        poly(k, 8, col, true, t);
        break; }
    case Icon::Spin:   // a profile spun round an axis
        ln(0, -0.48f, 0, 0.48f, col, t * 0.7f);
        ellipse(0, -0.22f, 0.42f, 0.13f, col, t); ellipse(0, 0.26f, 0.28f, 0.1f, col, t);
        break;
    case Icon::Bend:   // a bar bent round a corner, with a cut mark
        p.arc(px(-0.42f), py(0.42f), s * 0.62f, -1.5707963f, 0.0f, 14, col, t + 0.4f);
        ln(0.06f, -0.44f, 0.44f, -0.06f, col, t);
        break;
    case Icon::Brush:
        ln(0.42f, -0.42f, -0.02f, 0.02f, col, t + 0.6f);
        p.circleFilled(px(-0.2f), py(0.2f), s * 0.17f, col, 10);
        ln(-0.3f, 0.3f, -0.44f, 0.44f, col, t + 1.0f);
        break;
    case Icon::Sparkle: {   // a four-point sparkle and a small one
        auto spark = [&](float ox, float oy, float rr) {
            p.triangleFilled(px(ox), py(oy - rr), px(ox + rr * 0.22f), py(oy), px(ox - rr * 0.22f), py(oy), col);
            p.triangleFilled(px(ox), py(oy + rr), px(ox - rr * 0.22f), py(oy), px(ox + rr * 0.22f), py(oy), col);
            p.triangleFilled(px(ox - rr), py(oy), px(ox), py(oy - rr * 0.22f), px(ox), py(oy + rr * 0.22f), col);
            p.triangleFilled(px(ox + rr), py(oy), px(ox), py(oy + rr * 0.22f), px(ox), py(oy - rr * 0.22f), col);
        };
        spark(-0.08f, 0.06f, 0.38f); spark(0.3f, -0.3f, 0.16f);
        break; }
    case Icon::Import: case Icon::Save: {   // an arrow down into a tray
        const float w = 0.44f;
        ln(0, -0.46f, 0, 0.08f, col, t);
        p.triangleFilled(px(0), py(0.18f), px(-0.17f), py(-0.02f), px(0.17f), py(-0.02f), col);
        const float tray[8] = {-w, 0.06f, -w, 0.42f, w, 0.42f, w, 0.06f};
        poly(tray, 4, col, false, t);
        break; }
    case Icon::PanelLeft: case Icon::FoldRight: {   // a window with one column marked
        const float x0 = -0.44f, x1 = 0.44f;
        p.rect(px(x0), py(-0.36f), px(x1), py(0.36f), col, 2.0f, t);
        if (ic == Icon::PanelLeft) p.rectFilled(px(x0), py(-0.36f), px(x0 + 0.3f), py(0.36f), col, 2.0f);
        else p.rectFilled(px(x1 - 0.3f), py(-0.36f), px(x1), py(0.36f), col, 2.0f);
        break; }
    case Icon::Sort:
        for (int k = 0; k < 3; ++k) { const float y = -0.3f + (float)k * 0.3f; ln(-0.42f, y, -0.42f + 0.25f + 0.2f * (float)k, y, col, t); }
        break;
    // ---- top bar ----
    case Icon::Play: {   // a filled triangle pointing right
        const float k[6] = {-0.26f, -0.38f, -0.26f, 0.38f, 0.4f, 0.0f};
        p.triangleFilled(px(k[0]), py(k[1]), px(k[2]), py(k[3]), px(k[4]), py(k[5]), col);
        poly(k, 3, col, true, 1.8f);   // the outline softens the corners
        break; }
    case Icon::Stop:
        p.rectFilled(px(-0.32f), py(-0.32f), px(0.32f), py(0.32f), col, s * 0.1f);
        break;
    case Icon::Pause:
        p.rectFilled(px(-0.3f), py(-0.34f), px(-0.08f), py(0.34f), col, s * 0.06f);
        p.rectFilled(px(0.08f), py(-0.34f), px(0.3f), py(0.34f), col, s * 0.06f);
        break;
    case Icon::Step:   // a small triangle and a bar to its right
        p.triangleFilled(px(-0.36f), py(-0.3f), px(-0.36f), py(0.3f), px(0.14f), py(0.0f), col);
        p.rectFilled(px(0.24f), py(-0.3f), px(0.36f), py(0.3f), col, s * 0.04f);
        break;
    case Icon::Undo: case Icon::Redo: {   // a curved arrow turning left / right
        const bool redo = ic == Icon::Redo;
        const float m = redo ? -1.0f : 1.0f, rr = 0.3f, ox = 0.04f * m, oy = 0.08f;
        if (!redo) p.arc(px(ox), py(oy), s * rr, -1.5707963f, 1.7278760f, 14, col, t + 0.2f);
        else p.arc(px(ox), py(oy), s * rr, 1.4137167f, 4.7123890f, 14, col, t + 0.2f);
        arrowHead(ox - 0.1f * m, oy - rr, -m, 0, 0.17f, col);   // at the start of the curve, pointing away from it
        break; }
    case Icon::Saved: {   // a tick inside a circle
        p.circle(cx, cy, s * 0.4f, col, 20, t);
        const float k[6] = {-0.17f, 0.02f, -0.04f, 0.15f, 0.2f, -0.12f};
        poly(k, 3, col, false, t + 0.2f);
        break; }
    case Icon::Export: {   // a box with an arrow leaving it upwards
        const float w = 0.4f;
        const float box[8] = {-w, -0.02f, -w, 0.42f, w, 0.42f, w, -0.02f};
        poly(box, 4, col, false, t);
        ln(0, 0.2f, 0, -0.34f, col, t);
        p.triangleFilled(px(0), py(-0.46f), px(-0.17f), py(-0.26f), px(0.17f), py(-0.26f), col);
        break; }
    // ---- shelf and panels ----
    case Icon::Add:   // a plus inside a rounded square
        p.rect(px(-0.42f), py(-0.42f), px(0.42f), py(0.42f), col, s * 0.14f, t);
        ln(-0.2f, 0, 0.2f, 0, col, t); ln(0, -0.2f, 0, 0.2f, col, t);
        break;
    case Icon::Objects:   // three short rows, the lower two indented
        ln(-0.4f, -0.28f, 0.4f, -0.28f, col, t);
        ln(-0.18f, 0.0f, 0.4f, 0.0f, col, t); ln(-0.18f, 0.28f, 0.4f, 0.28f, col, t);
        p.circleFilled(px(-0.36f), py(0.0f), s * 0.05f, col, 6); p.circleFilled(px(-0.36f), py(0.28f), s * 0.05f, col, 6);
        break;
    case Icon::Messages:   // a speech bubble with two lines
        p.rect(px(-0.44f), py(-0.38f), px(0.44f), py(0.2f), col, s * 0.12f, t);
        p.triangleFilled(px(-0.2f), py(0.2f), px(-0.02f), py(0.2f), px(-0.26f), py(0.4f), col);
        ln(-0.26f, -0.18f, 0.26f, -0.18f, col, t * 0.8f); ln(-0.26f, 0.0f, 0.1f, 0.0f, col, t * 0.8f);
        break;
    case Icon::Problems: {   // a triangle with an exclamation mark
        const float k[6] = {0.0f, -0.44f, 0.46f, 0.38f, -0.46f, 0.38f};
        poly(k, 3, col, true, t);
        ln(0, -0.14f, 0, 0.1f, col, t);
        p.circleFilled(px(0), py(0.24f), s * 0.05f, col, 6);
        break; }
    case Icon::Settings:   // three lines, each with a knob at a different place
        for (int i = 0; i < 3; ++i) {
            static const float kx[3] = {-0.15f, 0.2f, -0.05f};
            const float y = -0.28f + (float)i * 0.28f;
            ln(-0.44f, y, 0.44f, y, col, t);
            p.circleFilled(px(kx[i]), py(y), s * 0.1f, col, 10);
        }
        break;
    case Icon::Help:   // a question mark inside a circle
        p.circle(cx, cy, s * 0.44f, col, 22, t);
        p.arc(cx, py(-0.1f), s * 0.14f, 3.14159265f, 7.8539816f, 10, col, t);
        ln(0, 0.04f, 0, 0.1f, col, t);
        p.circleFilled(px(0), py(0.24f), s * 0.05f, col, 6);
        break;
    case Icon::Pose: {   // two line segments joined by a dot, the end one bent
        const float k[8] = {-0.34f, 0.38f, -0.02f, 0.02f, 0.3f, -0.1f, 0.4f, -0.4f};
        poly(k, 4, col, false, t);
        p.circleFilled(px(-0.02f), py(0.02f), s * 0.09f, col, 10);
        break; }
    case Icon::Show: case Icon::Hide: {   // an open eye, or one struck through
        const float k[12] = {-0.46f, 0, -0.22f, -0.2f, 0.22f, -0.2f, 0.46f, 0, 0.22f, 0.2f, -0.22f, 0.2f};
        poly(k, 6, col, true, t);
        p.circle(cx, cy, s * 0.1f, col, 10, t);
        if (ic == Icon::Hide) ln(-0.4f, 0.36f, 0.4f, -0.36f, col, t + 0.2f);
        break; }
    case Icon::Lock:   // a padlock
        p.rect(px(-0.28f), py(-0.02f), px(0.28f), py(0.42f), col, s * 0.06f, t);
        p.arc(cx, py(-0.02f), s * 0.18f, 3.14159265f, 6.2831853f, 10, col, t);
        p.circleFilled(px(0), py(0.2f), s * 0.05f, col, 6);
        break;
    case Icon::Pin:   // a pushpin seen from the side
        p.circleFilled(px(0.26f), py(-0.26f), s * 0.15f, col, 12);
        ln(0.2f, -0.2f, -0.06f, 0.06f, col, t + 1.2f);
        ln(-0.06f, 0.06f, -0.4f, 0.4f, col, t * 0.8f);
        break;
    case Icon::ShowOnly:   // a dot inside a dashed circle
        dashedCircle(0, 0, 0.42f, col, t);
        p.circleFilled(cx, cy, s * 0.11f, col, 10);
        break;
    case Icon::Layout:   // four tiles, one wider
        p.rect(px(-0.44f), py(-0.4f), px(0.44f), py(-0.06f), col, 1.5f, t);
        p.rect(px(-0.44f), py(0.06f), px(-0.16f), py(0.4f), col, 1.5f, t);
        p.rect(px(-0.1f), py(0.06f), px(0.16f), py(0.4f), col, 1.5f, t);
        p.rect(px(0.22f), py(0.06f), px(0.44f), py(0.4f), col, 1.5f, t);
        break;
    case Icon::View2D:   // a flat square
        p.rect(px(-0.36f), py(-0.36f), px(0.36f), py(0.36f), col, 2.0f, t);
        break;
    // ---- objects and their parts ----
    case Icon::EditScreen:   // a phone outline with two short lines inside
        p.rect(px(-0.22f), py(-0.44f), px(0.22f), py(0.44f), col, s * 0.07f, t);
        ln(-0.1f, -0.1f, 0.1f, -0.1f, col, t * 0.8f); ln(-0.1f, 0.08f, 0.1f, 0.08f, col, t * 0.8f);
        break;
    case Icon::Player:   // a circle head over a rounded body
        p.circle(px(0), py(-0.24f), s * 0.16f, col, 14, t);
        p.rect(px(-0.28f), py(0.0f), px(0.28f), py(0.42f), col, s * 0.2f, t);
        break;
    case Icon::Vehicle: {   // a car seen from the side: a body and two wheels
        const float k[14] = {-0.46f, 0.12f, -0.4f, -0.06f, -0.2f, -0.12f, -0.08f, -0.3f, 0.2f, -0.3f, 0.32f, -0.1f, 0.46f, 0.12f};
        poly(k, 7, col, false, t);
        ln(-0.46f, 0.12f, 0.46f, 0.12f, col, t);
        p.circle(px(-0.24f), py(0.2f), s * 0.11f, col, 12, t); p.circle(px(0.24f), py(0.2f), s * 0.11f, col, 12, t);
        break; }
    case Icon::Look:   // a paint drop
        p.arc(cx, py(0.12f), s * 0.3f, 0.0f, 3.14159265f, 12, col, t);
        ln(-0.3f, 0.12f, 0, -0.44f, col, t); ln(0.3f, 0.12f, 0, -0.44f, col, t);
        break;
    case Icon::PhysicsBody:   // a ball with a short down arrow under it
        p.circle(px(0), py(-0.14f), s * 0.22f, col, 16, t);
        ln(0, 0.22f, 0, 0.36f, col, t);
        p.triangleFilled(px(0), py(0.46f), px(-0.12f), py(0.32f), px(0.12f), py(0.32f), col);
        break;
    case Icon::CollisionShape: {   // a dashed square: each side in two parts
        const float a = 0.38f;
        for (int sg = -1; sg <= 1; sg += 2) {
            ln(-a, sg * a, -0.04f, sg * a, col, t); ln(0.08f, sg * a, a, sg * a, col, t);
            ln(sg * a, -a, sg * a, -0.04f, col, t); ln(sg * a, 0.08f, sg * a, a, col, t);
        }
        break; }
    case Icon::DetectionZone:   // a dashed circle with a dot in the middle
        dashedCircle(0, 0, 0.42f, col, t);
        p.circleFilled(cx, cy, s * 0.07f, col, 8);
        break;
    case Icon::Script: {   // a page with three lines and a folded corner
        const float k[10] = {-0.3f, -0.44f, 0.1f, -0.44f, 0.3f, -0.24f, 0.3f, 0.44f, -0.3f, 0.44f};
        poly(k, 5, col, true, t);
        ln(0.1f, -0.44f, 0.1f, -0.24f, col, t * 0.8f); ln(0.1f, -0.24f, 0.3f, -0.24f, col, t * 0.8f);
        for (int i = 0; i < 3; ++i) ln(-0.16f, -0.08f + (float)i * 0.16f, 0.16f, -0.08f + (float)i * 0.16f, col, t * 0.8f);
        break; }
    case Icon::VisualScript: {   // two small blocks joined by a curve
        p.rect(px(-0.44f), py(-0.4f), px(-0.1f), py(-0.1f), col, 2.0f, t);
        p.rect(px(0.1f), py(0.1f), px(0.44f), py(0.4f), col, 2.0f, t);
        const float k[10] = {-0.1f, -0.25f, 0.05f, -0.25f, 0.0f, 0.0f, -0.05f, 0.25f, 0.1f, 0.25f};
        poly(k, 5, col, false, t * 0.9f);
        break; }
    case Icon::Animation:   // three dots getting bigger
        p.circleFilled(px(-0.32f), py(0), s * 0.07f, col, 8); p.circleFilled(px(0.0f), py(0), s * 0.1f, col, 10);
        p.circleFilled(px(0.32f), py(0), s * 0.14f, col, 12);
        break;
    case Icon::Terrain: {   // two mountain peaks
        const float k[10] = {-0.46f, 0.36f, -0.18f, -0.16f, 0.04f, 0.2f, 0.2f, -0.1f, 0.46f, 0.36f};
        poly(k, 5, col, true, t);
        break; }
    case Icon::ObjectTemplate: {   // a small cube with a tick on one corner
        cube(-0.06f, 0.06f, 0.34f, col, t);
        const float k[6] = {0.18f, -0.3f, 0.28f, -0.2f, 0.44f, -0.42f};
        poly(k, 3, col, false, t + 0.4f);
        break; }
    case Icon::Keyboard:   // a rounded rectangle with rows of small squares
        p.rect(px(-0.46f), py(-0.3f), px(0.46f), py(0.3f), col, s * 0.1f, t);
        for (int i = 0; i < 4; ++i) p.rectFilled(px(-0.32f + (float)i * 0.19f), py(-0.18f), px(-0.22f + (float)i * 0.19f), py(-0.08f), col, 1.0f);
        p.rectFilled(px(-0.24f), py(0.08f), px(0.24f), py(0.17f), col, 1.0f);
        break;
    default: break;
    }
}

} // namespace okaypanels
