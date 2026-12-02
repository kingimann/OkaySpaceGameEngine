// Engine C interface, the editor part (okay/CApi/okay.h): okay_editor_open (the editor's own state with no window, wrapped in
// the editor's own Automation host, the way `okay mcp --headless` opens it: tools/okay-cli/Automation.cpp OpenHeadless),
// the Scene view a phone or a tablet draws and touches (okay_view_*), and a new project made from a template
// (okay_launcher_create_project, with Launcher.cpp). EditorState with the project folder set and its scene loaded, EditorHost
// over it, the editor's commands registered: a caller gets the editor's commands (object.create, undo, scene.save, prefab.*,
// vs.*...) with the editor's undo history through okay_automation_run, and no second copy of any of them. A project's scene
// is found by the launcher's own rule (okayproj::SceneIn).
//
// The Scene view is the editor's own pieces: its orbit camera is EditorState's (camYaw / camPitch / camDist / camTarget), the
// picture is editor/SceneViewCore.hpp's Renderer (the engine's software renderer), the grid, picking, the selection outline
// and the move / turn / size drag maths are SceneViewCore's functions, the game's camera is SceneViewCore's GameCamera, and a
// drag ends as one transform.set (one step of the editor's undo). Written from those headers and plain projection geometry
// (a point's distance to a segment, a point inside a convex quad, a perspective view's size at a distance); our own code.
#include "CApiInternal.hpp"

#include "AutomationEditor.hpp"   // editor/: EditorHost, RegisterEditorCommands
#include "AutosaveModel.hpp"      // editor/: autosave and recovery, the desktop editor's (okay_editor_autosave_*)
#include "EditorState.hpp"
#include "ProjectCreate.hpp"      // shared/: the new project's checks, folders and templates (okayproj::Templates)
#include "ProjectList.hpp"        // shared/: okayproj::SceneIn, the launcher's "which scene is this project's"
#include "ProjectState.hpp"       // editor/: the text of project.okayproj (WriteProjectSettings)
#include "ProjectVersion.hpp"     // shared/: the engine_version stamp of a new project
#include "SceneViewCore.hpp"      // editor/: the Scene view's renderer, grid, picking and gizmo maths
#include "TemplateTable.hpp"      // editor/: a template's title -> the EditorState builder of its scene
#include "ToolbarModel.hpp"       // editor/: the Scene view tools' snap switch and grid step (editor.tools), the desktop toolbar's
#include "okay/Automation/Automation.hpp"
#include "okay/Core/BuildInfo.hpp"
#include "okay/Core/ImageWrite.hpp"
#include "okay/Core/Json.hpp"
#include "okay/Input/InputAsset.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <memory>
#include <utility>
#include <vector>

using okay::capi::Fail;
using okay::capi::Guard;
namespace sv = oked::sceneview;

namespace {

/// What a picture was drawn from: the same again (camera, size, scene untouched, no move) needs no drawing.
struct DrawKey {
    okay::Mat4 vp;
    int pw = 0, ph = 0, mode = -1;
    bool game = false;
    std::uint64_t touched = 0, moves = 0;
    bool Same(const DrawKey& o) const {
        return pw == o.pw && ph == o.ph && mode == o.mode && game == o.game && touched == o.touched && moves == o.moves &&
               std::memcmp(vp.m, o.vp.m, sizeof vp.m) == 0;
    }
};

/// Seconds on a steady clock (the settle time after a camera move).
double Now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

/// What the Scene view keeps between calls: the picture, its size, and a drag in progress.
struct ViewState {
    sv::Renderer renderer;
    std::vector<std::uint32_t> pixels;
    int w = 0, h = 0;          // the view in points: what picking, the overlay and the drags measure in
    int mode = OKAY_VIEW_EDITOR;
    // how sharp it is drawn (okay_view_quality), and the last picture: its pixels, scale and what it was drawn from
    sv::ViewQuality quality;
    double lastMove = -1e9;    // Now() of the last camera move or handle drag
    std::uint64_t moves = 0;   // camera moves and drags so far
    float costMpx[8] = {}, costMs[8] = {};   // the last pictures: their million pixels and what they took (sv::FitPictureCost)
    int costN = 0, costAt = 0;
    float movingScale = 0.0f;  // the scale of the last picture drawn while moving
    int pw = 0, ph = 0;        // the last picture's pixels
    float scale = 1.0f;
    bool sharp = false;
    bool haveKey = false;
    DrawKey key;
    // a drag of a handle
    bool dragging = false;
    int tool = OKAY_TOOL_MOVE, axis = -1;
    std::string object;   // the dragged object's id
    okay::Vec3 startPos, startScale, centre;
    okay::Quat startRot;
    float grabT = 0.0f;
    sv::Ray3 grabRay;
};

struct EditorSource final : okay::capi::SceneSource {
    okay::editor::EditorState ed;
    std::unique_ptr<oked::automation::EditorHost> editorHost;
    ViewState view;
    std::unique_ptr<okay::editor::autosave::Model> autosave;
    okay::editor::autosave::Settings autosaveSettings;
    double clock = 0.0;
    EditorSource() : editorHost(new oked::automation::EditorHost(ed, "capi")) {}
    ~EditorSource() override {
        // a clean close: with the work saved this session's copies go; unsaved work keeps them for the next start
        if (autosave) autosave->End(!ed.dirty);
    }
    // Every way in from outside (a command, the scene for the engine's own calls, a load) may change what the view shows:
    // `touched` counts them, so the Scene view draws again after any of them.
    std::uint64_t touched = 0;
    okay::Scene& scene() override { ++touched; return ed.scene(); }
    okay::automation::Host& host() override { ++touched; return *editorHost; }
    bool Load(const std::string& path, std::string& err) override { ++touched; return ed.Load(path, &err); }
    void Empty(const std::string&) override { ++touched; ed.NewScene(); }
    bool RunsGame() const override { return false; }
    okay::editor::EditorState* editor() override { return &ed; }
};

EditorSource* EditorOf(okay_engine* e) {
    okay::capi::SceneSource* s = okay::capi::SourceOf(e);
    return s && s->editor() ? static_cast<EditorSource*>(s) : nullptr;
}
int NoEditor(okay_engine* e) { return Fail(OKAY_ERR_ARGUMENT, e ? "not an editor (okay_editor_open makes one)" : "null engine"); }

/// The orbit camera EditorState keeps, as SceneViewCore takes it.
sv::OrbitCamera Orbit(const okay::editor::EditorState& ed) {
    sv::OrbitCamera c;
    c.target = ed.camTarget;
    c.yawDeg = ed.camYaw;
    c.pitchDeg = ed.camPitch;
    c.dist = ed.camDist;
    return c;
}

/// The camera moved (or a handle drag moved an object): a moving view is drawn with fewer pixels until it settles.
void Moved(EditorSource& s) {
    s.view.lastMove = Now();
    ++s.view.moves;
}

/// The frame the view is drawn from: the game's camera while playing or in the game mode (the editor's when the game has
/// none), else the editor's orbit camera. `pw` x `ph` is the picture's size (0: the view's size in points, which picking,
/// the overlay and the drags use).
sv::Frame FrameOf(EditorSource& s, int mode, int pw = 0, int ph = 0) {
    const int w = std::max(1, pw > 0 ? pw : s.view.w), h = std::max(1, ph > 0 ? ph : s.view.h);
    if (mode == OKAY_VIEW_GAME || s.ed.isPlaying()) {
        sv::Frame f;
        if (sv::GameFrame(sv::GameCamera(s.ed.scene()), w, h, f)) return f;
    }
    return sv::EditorFrame(Orbit(s.ed), w, h);
}

/// World units per screen pixel at `distance` from the eye (a perspective view of `fovDeg` degrees, `h` pixels high).
float UnitsPerPixel(float distance, float fovDeg, int h) {
    return 2.0f * distance * std::tan(fovDeg * 0.5f * okay::Mathf::Deg2Rad) / (float)std::max(1, h);
}

okay::Vec3 Normalized(const okay::Vec3& v) {
    const float l = std::sqrt(okay::Vec3::Dot(v, v));
    return l > 1e-9f ? v * (1.0f / l) : okay::Vec3{0, 0, 1};
}

/// The distance from (px, py) to the segment (x0, y0)-(x1, y1).
float SegDistance(float px, float py, float x0, float y0, float x1, float y1) {
    const float dx = x1 - x0, dy = y1 - y0, len2 = dx * dx + dy * dy;
    float t = len2 > 1e-9f ? ((px - x0) * dx + (py - y0) * dy) / len2 : 0.0f;
    t = std::min(1.0f, std::max(0.0f, t));
    const float ex = x0 + dx * t - px, ey = y0 + dy * t - py;
    return std::sqrt(ex * ex + ey * ey);
}

/// A sprite's four corners in world space (its size times the object's scale, turned by its rotation), or false.
bool SpriteCorners(const okay::GameObject& go, okay::Vec3 out[4]) {
    auto* sr = go.GetComponent<okay::SpriteRenderer>();
    if (!sr || !sr->enabled || !go.active || !go.transform) return false;
    const okay::Mat4 M = go.transform->LocalToWorldMatrix();
    const float hw = sr->size.x * 0.5f, hh = sr->size.y * 0.5f;
    const float c[4][2] = {{-hw, -hh}, {hw, -hh}, {hw, hh}, {-hw, hh}};
    for (int i = 0; i < 4; ++i) {
        const okay::Vec4 v = M * okay::Vec4(c[i][0], c[i][1], 0.0f, 1.0f);
        out[i] = {v.x, v.y, v.z};
    }
    return true;
}

/// True when (px, py) is inside the convex quad `q` (x, y pairs, either winding).
bool InQuad(const float q[8], float px, float py) {
    int sign = 0;
    for (int i = 0; i < 4; ++i) {
        const float ax = q[i * 2], ay = q[i * 2 + 1], bx = q[(i * 2 + 2) % 8], by = q[(i * 2 + 3) % 8];
        const float cr = (bx - ax) * (py - ay) - (by - ay) * (px - ax);
        const int s = cr > 0.0f ? 1 : (cr < 0.0f ? -1 : 0);
        if (s == 0) continue;
        if (sign == 0) sign = s;
        else if (s != sign) return false;
    }
    return true;
}

using Quad = std::pair<okay::GameObject*, std::array<float, 8>>;
/// The sprites' quads on screen, back to front.
void SpriteQuads(const okay::Scene& scene, const sv::Frame& f, std::vector<Quad>& out) {
    for (okay::GameObject* go : sv::SpritesBackToFront(scene)) {
        okay::Vec3 c[4];
        if (!SpriteCorners(*go, c)) continue;
        std::array<float, 8> q{};
        bool ok = true;
        for (int i = 0; i < 4 && ok; ++i) ok = sv::ToScreen(f, c[i], q[i * 2], q[i * 2 + 1]);
        if (ok) out.push_back({go, q});
    }
}

void Blend(std::uint32_t& d, std::uint32_t rgba);

/// Fill the convex quad `q` (screen x, y pairs, either winding) into a w x h picture with `rgba` (0xAABBGGRR), blended by
/// its alpha. Its edges are anti-aliased: a pixel is covered by how far its centre is inside the nearest edge (half a pixel
/// out = 0, half a pixel in = 1), the distance-to-edge coverage idea, so a sprite's slanted side is smooth at any scale.
void FillQuad(std::vector<std::uint32_t>& px, int w, int h, const float q[8], std::uint32_t rgba) {
    float lx = q[0], hx = q[0], ly = q[1], hy = q[1];
    for (int i = 1; i < 4; ++i) { lx = std::min(lx, q[i * 2]); hx = std::max(hx, q[i * 2]); ly = std::min(ly, q[i * 2 + 1]); hy = std::max(hy, q[i * 2 + 1]); }
    const int x0 = std::max(0, (int)std::floor(lx)), x1 = std::min(w - 1, (int)std::ceil(hx));
    const int y0 = std::max(0, (int)std::floor(ly)), y1 = std::min(h - 1, (int)std::ceil(hy));
    const std::uint32_t a = rgba >> 24;
    if (a == 0) return;
    // each edge as a line a*x + b*y + c, scaled to pixels of distance and signed so the inside is positive
    float area = 0.0f;
    for (int i = 0; i < 4; ++i) area += q[i * 2] * q[(i * 2 + 3) % 8] - q[(i * 2 + 2) % 8] * q[i * 2 + 1];
    if (std::fabs(area) < 1e-6f) return;
    const float sign = area > 0.0f ? 1.0f : -1.0f;
    float ea[4], eb[4], ec[4];
    int edges = 0;
    for (int i = 0; i < 4; ++i) {
        const float ax = q[i * 2], ay = q[i * 2 + 1], bx = q[(i * 2 + 2) % 8], by = q[(i * 2 + 3) % 8];
        const float len = std::sqrt((bx - ax) * (bx - ax) + (by - ay) * (by - ay));
        if (len < 1e-6f) continue;   // a corner repeated: no edge there
        ea[edges] = -(by - ay) / len * sign;
        eb[edges] = (bx - ax) / len * sign;
        ec[edges] = -(ea[edges] * ax + eb[edges] * ay);
        ++edges;
    }
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) {
            const float cx = (float)x + 0.5f, cy = (float)y + 0.5f;
            float d = 1e30f;
            for (int k = 0; k < edges; ++k) d = std::min(d, ea[k] * cx + eb[k] * cy + ec[k]);
            if (d <= -0.5f) continue;
            const float cover = d >= 0.5f ? 1.0f : d + 0.5f;
            Blend(px[(std::size_t)y * w + x], (rgba & 0x00ffffffu) | ((std::uint32_t)std::lround((float)a * cover) << 24));
        }
}

/// Blend `rgba` into one pixel by its alpha.
void Blend(std::uint32_t& d, std::uint32_t rgba) {
    const std::uint32_t a = rgba >> 24;
    std::uint32_t o = 0xff000000u;
    for (int k = 0; k < 24; k += 8) o |= ((((rgba >> k) & 255u) * a + ((d >> k) & 255u) * (255u - a)) / 255u) << k;
    d = o;
}

/// A grid line `width` pixels wide drawn into the picture where nothing nearer was drawn: `depth` is the renderer's W-buffer
/// (1/w per pixel, larger = nearer). The line is cut to the picture, then walked one pixel at a time along its longer axis;
/// across it, each pixel is covered by how far its centre is from the line (inside the half width = 1, fading to 0 over one
/// pixel: anti-aliased, the distance-to-line coverage idea), and drawn when the line is at least as near as the mesh there,
/// with 1/w interpolated along the screen (it is linear there; a floor at the grid's own height shows it).
void DepthLine(std::vector<std::uint32_t>& px, const std::vector<float>& depth, const sv::Frame& f, const sv::GridLine& l, std::uint32_t rgba,
               float width = 1.0f) {
    float x0 = l.s.x0, y0 = l.s.y0, x1 = l.s.x1, y1 = l.s.y1, iw0 = l.iw0, iw1 = l.iw1;
    const float dx = x1 - x0, dy = y1 - y0, len = std::sqrt(dx * dx + dy * dy);
    if (!(len > 1e-6f)) return;
    // cut to the picture (with room for the width) by the segment's parameter: t0..t1 of 0..1
    const float m = width + 1.0f;
    float t0 = 0.0f, t1 = 1.0f;
    auto clip = [&](float p, float q) {   // keep p * t <= q
        if (std::fabs(p) < 1e-12f) return q >= 0.0f;
        const float r = q / p;
        if (p < 0.0f) { if (r > t1) return false; if (r > t0) t0 = r; }
        else { if (r < t0) return false; if (r < t1) t1 = r; }
        return true;
    };
    if (!clip(-dx, x0 + m) || !clip(dx, (float)f.w + m - x0) || !clip(-dy, y0 + m) || !clip(dy, (float)f.h + m - y0)) return;
    const bool haveDepth = depth.size() == (std::size_t)f.w * f.h;
    const float hw = width * 0.5f;
    const std::uint32_t a = rgba >> 24, rgb = rgba & 0x00ffffffu;
    const bool xMajor = std::fabs(dx) >= std::fabs(dy);
    // across the line: a pixel `k` away along the minor axis is k * (major length / len) from the line
    const float across = xMajor ? std::fabs(dx) / len : std::fabs(dy) / len;
    const int reach = (int)std::ceil((hw + 0.5f) / std::max(across, 1e-3f)) + 1;
    const float a0 = xMajor ? x0 + dx * t0 : y0 + dy * t0, a1 = xMajor ? x0 + dx * t1 : y0 + dy * t1;
    const int s0 = (int)std::floor(std::min(a0, a1)), s1 = (int)std::ceil(std::max(a0, a1));
    for (int i = s0; i <= s1; ++i) {
        const float c = (float)i + 0.5f;                       // this column (or row) centre along the major axis
        const float t = xMajor ? (c - x0) / dx : (c - y0) / dy;
        if (t < t0 - 1e-4f || t > t1 + 1e-4f) continue;
        const float minorAt = xMajor ? y0 + dy * t : x0 + dx * t;   // where the line crosses this column
        const float lineIw = iw0 + (iw1 - iw0) * t;
        const int mc = (int)std::floor(minorAt);
        for (int k = mc - reach; k <= mc + reach; ++k) {
            const float dist = std::fabs(((float)k + 0.5f) - minorAt) * across;
            const float cover = std::min(1.0f, hw + 0.5f - dist);
            if (cover <= 0.0f) continue;
            const int x = xMajor ? i : k, y = xMajor ? k : i;
            if (x < 0 || y < 0 || x >= f.w || y >= f.h) continue;
            const std::size_t at = (std::size_t)y * f.w + x;
            if (haveDepth && depth[at] > 0.0f && lineIw * 1.004f < depth[at]) continue;   // a mesh is nearer
            Blend(px[at], rgb | ((std::uint32_t)std::lround((float)a * cover) << 24));
        }
    }
}

std::uint32_t Pack(const okay::Color& c) {
    auto b = [](float v) { return (std::uint32_t)std::lround(std::min(1.0f, std::max(0.0f, v)) * 255.0f); };
    return b(c.r) | (b(c.g) << 8) | (b(c.b) << 16) | (b(c.a) << 24);
}

/// The handles of `tool` on the selected object: for each axis its shaft (move, size) or ring (rotate) as screen segments, and
/// the end a finger grabs. False when nothing is selected, the game is playing or the object is behind the camera.
struct Handles {
    float cx = 0, cy = 0;
    std::vector<sv::Seg> segs[3];
    float tipX[3] = {0, 0, 0}, tipY[3] = {0, 0, 0};
    bool tip[3] = {false, false, false};
};
bool HandlesOf(EditorSource& s, int tool, float handlePx, Handles& h) {
    okay::GameObject* go = s.ed.selected();
    if (!go || !go->transform || s.ed.isPlaying()) return false;
    const sv::Frame f = FrameOf(s, OKAY_VIEW_EDITOR);
    const okay::Vec3 centre = go->transform->Position();
    if (!sv::ToScreen(f, centre, h.cx, h.cy)) return false;
    const okay::Vec3 d = centre - f.eye;
    const float len = UnitsPerPixel(std::sqrt(okay::Vec3::Dot(d, d)), 60.0f, f.h) * std::max(16.0f, handlePx);
    for (int a = 0; a < 3; ++a) {
        const okay::Vec3 dir = sv::AxisDir((sv::Axis)a);
        if (tool == OKAY_TOOL_ROTATE) {
            // a ring around the axis, through two directions at right angles to it
            const okay::Vec3 u = Normalized(okay::Vec3::Cross(dir, std::fabs(dir.y) > 0.9f ? okay::Vec3{1, 0, 0} : okay::Vec3{0, 1, 0}));
            const okay::Vec3 w = okay::Vec3::Cross(dir, u);
            const int n = 40;
            okay::Vec3 prev = centre + u * len;
            for (int i = 1; i <= n; ++i) {
                const float t = 6.2831853f * (float)i / (float)n;
                const okay::Vec3 p = centre + (u * std::cos(t) + w * std::sin(t)) * len;
                sv::Seg sg;
                if (sv::SegToScreen(f, prev, p, sg)) h.segs[a].push_back(sg);
                prev = p;
            }
            h.tip[a] = sv::ToScreen(f, centre + u * len, h.tipX[a], h.tipY[a]);   // a dot on the ring to grab
        } else {
            sv::Seg sg;
            // an axis that points at the camera (Z in a 2D view) is too short on the screen to grab: it is left out
            if (sv::SegToScreen(f, centre, centre + dir * len, sg) && std::hypot(sg.x1 - sg.x0, sg.y1 - sg.y0) >= 0.25f * std::max(16.0f, handlePx)) {
                h.segs[a].push_back(sg);
                h.tipX[a] = sg.x1;
                h.tipY[a] = sg.y1;
                h.tip[a] = true;
            }
        }
    }
    return true;
}

/// The handle under (x, y): the nearest axis whose shaft or ring passes within reach of a finger, else -1.
int HandleAt(EditorSource& s, int tool, float handlePx, float x, float y) {
    Handles h;
    if (!HandlesOf(s, tool, handlePx, h)) return -1;
    const float reach = std::max(22.0f, handlePx * 0.28f);
    int best = -1;
    float bestD = reach;
    for (int a = 0; a < 3; ++a) {
        if (h.segs[a].empty()) continue;
        float d = 1e30f;
        for (const sv::Seg& sg : h.segs[a]) d = std::min(d, SegDistance(x, y, sg.x0, sg.y0, sg.x1, sg.y1));
        if (h.tip[a]) d = std::min(d, 0.8f * std::sqrt((x - h.tipX[a]) * (x - h.tipX[a]) + (y - h.tipY[a]) * (y - h.tipY[a])));   // the end wins a close call
        if (d < bestD) { bestD = d; best = a; }
    }
    return best;
}

void Push(std::vector<float>& v, std::initializer_list<float> rec) {
    float r[OKAY_VIEW_RECORD] = {0};
    int i = 0;
    for (float x : rec) if (i < OKAY_VIEW_RECORD) r[i++] = x;
    v.insert(v.end(), r, r + OKAY_VIEW_RECORD);
}

/// `go`'s own box in the world (its mesh's eight corners, or its sprite's four), or false when it shows nothing.
bool WorldBox(const okay::GameObject& go, okay::Vec3& lo, okay::Vec3& hi) {
    if (!go.active || !go.transform) return false;
    okay::Vec3 c[8];
    int corners = 0;
    okay::Vec3 blo, bhi;
    if (sv::MeshLocalBounds(go, blo, bhi)) {
        const okay::Mat4 M = go.transform->LocalToWorldMatrix();
        for (int i = 0; i < 8; ++i) {
            const okay::Vec4 w = M * okay::Vec4((i & 1) ? bhi.x : blo.x, (i & 2) ? bhi.y : blo.y, (i & 4) ? bhi.z : blo.z, 1.0f);
            c[corners++] = {w.x, w.y, w.z};
        }
    } else if (SpriteCorners(go, c)) {
        corners = 4;
    }
    if (!corners) return false;
    lo = hi = c[0];
    for (int i = 1; i < corners; ++i) {
        lo = {std::min(lo.x, c[i].x), std::min(lo.y, c[i].y), std::min(lo.z, c[i].z)};
        hi = {std::max(hi.x, c[i].x), std::max(hi.y, c[i].y), std::max(hi.z, c[i].z)};
    }
    return true;
}

/// The box of `root` and everything under it (an Object Template's root often shows nothing itself), or false.
bool TreeBox(const okay::Scene& scene, const okay::GameObject& root, okay::Vec3& lo, okay::Vec3& hi) {
    bool any = false;
    for (const auto& up : scene.Objects()) {
        if (!up || !up->IsSelfOrDescendantOf(&root)) continue;
        okay::Vec3 a, b;
        if (!WorldBox(*up, a, b)) continue;
        if (!any) { lo = a; hi = b; any = true; continue; }
        lo = {std::min(lo.x, a.x), std::min(lo.y, a.y), std::min(lo.z, a.z)};
        hi = {std::max(hi.x, b.x), std::max(hi.y, b.y), std::max(hi.z, b.z)};
    }
    return any;
}

/// Where a box from `lo` to `hi` (the moving object `self`) comes to rest when it drops straight down: the highest top of the
/// objects under it (their boxes overlap it from above, their tops at or below its bottom), else the ground (y = 0).
float RestHeight(const okay::Scene& scene, const okay::GameObject& self, const okay::Vec3& lo, const okay::Vec3& hi) {
    const float eps = 1e-3f;
    float best = -1e30f;
    for (const auto& up : scene.Objects()) {
        if (!up || up->IsSelfOrDescendantOf(&self)) continue;
        okay::Vec3 a, b;
        if (!WorldBox(*up, a, b)) continue;
        const bool over = a.x < hi.x - eps && b.x > lo.x + eps && a.z < hi.z - eps && b.z > lo.z + eps;
        if (over && b.y <= lo.y + eps) best = std::max(best, b.y);
    }
    return best > -1e29f ? best : 0.0f;
}

/// `v` on the nearest step of `step` (no step: as it is).
float Snapped(float v, float step) { return step > 0.0f ? std::round(v / step) * step : v; }

/// Where the camera looks to show `go` whole, and from how far: its mesh's (or sprite's) size, at least 3 units away.
bool FrameTarget(const okay::GameObject& go, okay::Vec3& centre, float& dist) {
    if (!go.transform) return false;
    centre = go.transform->Position();
    float radius = 0.5f;
    okay::Vec3 lo, hi;
    if (sv::MeshLocalBounds(go, lo, hi)) {
        const okay::Mat4 M = go.transform->LocalToWorldMatrix();
        const okay::Vec4 a = M * okay::Vec4(lo.x, lo.y, lo.z, 1.0f), b = M * okay::Vec4(hi.x, hi.y, hi.z, 1.0f);
        centre = {(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f, (a.z + b.z) * 0.5f};
        const okay::Vec3 d{b.x - a.x, b.y - a.y, b.z - a.z};
        radius = std::max(radius, 0.5f * std::sqrt(okay::Vec3::Dot(d, d)));
    } else if (auto* sr = go.GetComponent<okay::SpriteRenderer>()) {
        const okay::Vec3 sc = go.transform->LossyScale();
        radius = std::max(radius, 0.5f * std::max(std::fabs(sr->size.x * sc.x), std::fabs(sr->size.y * sc.y)));
    }
    dist = std::max(3.0f, radius * 3.2f);
    return true;
}


/// The Scene view's picture (okay_view_render / okay_view_render_scaled): `adaptive` picks the scale from the quality
/// settings (fewer pixels while moving); otherwise it is drawn at exactly `scale`.
int RenderView(okay_engine* e, int width, int height, float scale, int mode, bool adaptive, okay_view_picture* out) {
    if (out) *out = okay_view_picture{};
    return Guard([&] {
        EditorSource* s = EditorOf(e);
        if (!s) return NoEditor(e);
        if (width < 1 || height < 1 || width > 8192 || height > 8192) return Fail(OKAY_ERR_ARGUMENT, "the picture must be 1 to 8192 points on each side");
        if (!(scale >= 0.25f && scale <= 8.0f)) return Fail(OKAY_ERR_ARGUMENT, "the scale must be 0.25 to 8 pixels per point");
        ViewState& v = s->view;
        if (v.w != width || v.h != height) v.movingScale = 0.0f;   // a new size: pick the moving scale afresh
        v.w = width;
        v.h = height;
        v.mode = mode;
        const bool game = mode == OKAY_VIEW_GAME || s->ed.isPlaying();
        // how sharp: the full scale when still; fewer pixels while the camera moves or the game plays (okay_view_quality)
        const double now = Now();
        const bool moving = s->ed.isPlaying() || now - v.lastMove < (double)v.quality.settleSeconds;
        float fixedMs = 0.0f, msPerMpx = 0.0f;
        if (adaptive) sv::FitPictureCost(v.costMpx, v.costMs, v.costN, fixedMs, msPerMpx);
        float use = adaptive ? sv::PickRenderScale(v.quality, scale, moving, fixedMs, msPerMpx, width, height, v.movingScale) : scale;
        // settling with nothing moved or changed since the last picture: keep its scale (it is shown already; the next
        // picture is the sharp one), rather than drawing the same view again at a new moving scale
        if (adaptive && moving && !s->ed.isPlaying() && v.haveKey && v.key.moves == v.moves && v.key.touched == s->touched &&
            v.key.mode == mode && !(v.scale > scale))
            use = v.scale;
        int pw = 0, ph = 0;
        use = sv::ScaledSize(width, height, use, adaptive ? 4096 : 8192, pw, ph);
        const sv::Frame f = FrameOf(*s, mode, pw, ph);
        DrawKey key;
        key.vp = f.vp;
        key.pw = pw; key.ph = ph; key.mode = mode; key.game = game;
        key.touched = s->touched; key.moves = v.moves;
        const bool same = v.haveKey && !s->ed.isPlaying() && key.Same(v.key) && v.pixels.size() == (std::size_t)pw * ph;
        if (!same) {
            const auto t0 = std::chrono::steady_clock::now();
            const std::uint32_t* px = v.renderer.Render(s->ed.scene(), f, 1);
            v.pixels.resize((std::size_t)pw * ph);
            // the background: the game camera's colour while playing, else the editor's soft sky (lighter at the top)
            okay::Color top = okay::Color::FromBytes(150, 170, 196), bottom = okay::Color::FromBytes(86, 96, 112);
            if (game)
                if (okay::Camera* cam = sv::GameCamera(s->ed.scene())) top = bottom = cam->backgroundColor;
            okay::ParallelRows(0, ph, [&](int ya, int yb) {
                for (int y = ya; y < yb; ++y) {
                    const float t = (float)y / (float)std::max(1, ph - 1);
                    const okay::Color c{top.r + (bottom.r - top.r) * t, top.g + (bottom.g - top.g) * t, top.b + (bottom.b - top.b) * t, 1.0f};
                    const std::uint32_t bg = Pack(c);
                    std::uint32_t* row = v.pixels.data() + (std::size_t)y * pw;
                    const std::uint32_t* src = px ? px + (std::size_t)y * pw : nullptr;
                    for (int x = 0; x < pw; ++x) {
                        const std::uint32_t p = src ? src[x] : 0u;
                        const std::uint32_t a = p >> 24;
                        if (a == 255u) { row[x] = p; continue; }
                        if (a == 0u) { row[x] = bg; continue; }
                        std::uint32_t o = 0xff000000u;   // source over the background
                        for (int k = 0; k < 24; k += 8) {
                            const std::uint32_t sc = (p >> k) & 255u, dc = (bg >> k) & 255u;
                            o |= ((sc * a + dc * (255u - a)) / 255u) << k;
                        }
                        row[x] = o;
                    }
                }
            });
            // the ground grid (the editor's camera, a 3D scene), behind the meshes: every metre, every tenth when far away, the
            // fifth lines stronger, the X axis red and the Z axis blue; one point wide (crisp at the screen's pixels)
            if (!game && !okay::SceneLooks2D(s->ed.scene())) {
                const float step = s->ed.camDist > 60.0f ? 10.0f : 1.0f;
                const std::vector<float>& depth = v.renderer.Raster().depth;
                for (const sv::GridLine& l : sv::GroundGrid(f, s->ed.camTarget, step, 20, 5)) {
                    // 0xAABBGGRR: the Z axis blue, the X axis red, every fifth line stronger
                    const std::uint32_t c = l.zAxis ? 0xb0f08c4eu : l.xAxis ? 0xb0505aebu : l.major ? 0x50ffffffu : 0x28ffffffu;
                    DepthLine(v.pixels, depth, f, l, c, std::max(1.0f, use * ((l.xAxis || l.zAxis) ? 1.5f : 1.0f)));
                }
            }
            // the sprites (the software renderer draws meshes only): each a flat quad in its colour, back to front, over the meshes
            std::vector<Quad> quads;
            SpriteQuads(s->ed.scene(), f, quads);
            for (const Quad& q : quads) FillQuad(v.pixels, pw, ph, q.second.data(), Pack(q.first->GetComponent<okay::SpriteRenderer>()->color));
            // what it cost, for the next moving picture's size
            v.costMs[v.costAt] = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
            v.costMpx[v.costAt] = (float)pw * (float)ph * 1e-6f;
            v.costAt = (v.costAt + 1) % 8;
            v.costN = std::min(8, v.costN + 1);
            if (adaptive && moving) v.movingScale = use;
            v.key = key;
            v.haveKey = true;
            v.pw = pw; v.ph = ph; v.scale = use;
            v.sharp = !adaptive || !moving;   // drawn at the full scale asked for
        }
        if (out) {
            out->pixels = v.pixels.data();
            out->width = v.pw;
            out->height = v.ph;
            out->scale = v.scale;
            out->flags = (v.sharp ? OKAY_VIEW_SHARP : 0) | (same ? 0 : OKAY_VIEW_NEW);
        }
        return (int)OKAY_OK;
    });
}

}  // namespace

void okay::capi::RegisterEditorCommandsOnce() { oked::automation::RegisterEditorCommands(); }

extern "C" {

okay_engine* okay_editor_open(const char* project_dir, const char* scene) {
    return okay::capi::GuardPtr<okay_engine>([&]() -> okay_engine* {
        namespace fs = std::filesystem;
        std::unique_ptr<EditorSource> src(new EditorSource());
        std::string root;
        if (project_dir && *project_dir) {
            std::error_code ec;
            if (!fs::is_directory(fs::u8path(project_dir), ec)) { okay::capi::Fail(OKAY_ERR_NOT_FOUND, std::string("no such project folder: ") + project_dir); return nullptr; }
            root = project_dir;
            src->ed.setProjectDir(root);
        }
        std::string start = scene && *scene ? scene : std::string();
        if (!start.empty() && !root.empty()) {   // a scene named inside the project
            std::error_code ec;
            for (const char* sub : {"/", "/Assets/"})
                if (!fs::exists(fs::u8path(start), ec) && fs::exists(fs::u8path(root + sub + start), ec)) start = root + sub + start;
        }
        if (start.empty() && !root.empty()) {
            const std::string own = okayproj::SceneIn(fs::u8path(root));
            std::error_code ec;
            if (!own.empty() && fs::exists(fs::u8path(own), ec)) start = own;
        }
        if (!start.empty()) {
            std::string err;
            if (!src->ed.Load(start, &err)) { okay::capi::Fail(OKAY_ERR, "could not open " + start + ": " + err); return nullptr; }
        }
        src->ed.view3D = !okay::SceneLooks2D(src->ed.scene());
        if (!src->ed.view3D) { src->ed.camYaw = 0.0f; src->ed.camPitch = 0.0f; }   // a 2D scene: looked at straight on
        if (!okay::automation::LogRingInstalled()) okay::automation::InstallLogRing();   // log.read: Play's errors on the screen
        okay_engine_desc d{};
        d.title = "OkaySpace editor";
        d.headless = 1;
        return okay::capi::EngineOver(std::move(src), &d);
    });
}

// ---- the Scene view -----------------------------------------------------------------------------------------------------

const uint32_t* okay_view_render(okay_engine* e, int width, int height, int mode) {
    okay_view_picture p{};
    return RenderView(e, width, height, 1.0f, mode, false, &p) == OKAY_OK ? p.pixels : nullptr;
}

int okay_view_render_scaled(okay_engine* e, int width, int height, float scale, int mode, okay_view_picture* out) {
    return RenderView(e, width, height, scale, mode, true, out);
}

int okay_view_quality(okay_engine* e, float moving_scale, float settle_seconds, float budget_ms) {
    return Guard([&] {
        EditorSource* s = EditorOf(e);
        if (!s) return NoEditor(e);
        if (!(moving_scale == 0.0f || (moving_scale >= 0.25f && moving_scale <= 8.0f))) return Fail(OKAY_ERR_ARGUMENT, "the moving scale is 0 (automatic) or 0.25 to 8");
        if (!(settle_seconds >= 0.0f && settle_seconds <= 5.0f)) return Fail(OKAY_ERR_ARGUMENT, "the settle time is 0 to 5 seconds");
        if (!(budget_ms >= 1.0f && budget_ms <= 1000.0f)) return Fail(OKAY_ERR_ARGUMENT, "the frame budget is 1 to 1000 ms");
        s->view.quality.movingScale = moving_scale;
        s->view.quality.settleSeconds = settle_seconds;
        s->view.quality.budgetMs = budget_ms;
        s->view.movingScale = 0.0f;
        return (int)OKAY_OK;
    });
}

int okay_view_orbit(okay_engine* e, float yaw_degrees, float pitch_degrees) {
    return Guard([&] {
        EditorSource* s = EditorOf(e);
        if (!s) return NoEditor(e);
        s->ed.camYaw = std::fmod(s->ed.camYaw + yaw_degrees, 360.0f);
        s->ed.camPitch = std::min(89.0f, std::max(-89.0f, s->ed.camPitch + pitch_degrees));
        Moved(*s);
        return (int)OKAY_OK;
    });
}

int okay_view_pan(okay_engine* e, float dx, float dy) {
    return Guard([&] {
        EditorSource* s = EditorOf(e);
        if (!s) return NoEditor(e);
        const sv::Frame f = sv::EditorFrame(Orbit(s->ed), std::max(1, s->view.w), std::max(1, s->view.h));
        const okay::Vec3 fwd = Normalized(s->ed.camTarget - f.eye);
        const okay::Vec3 right = Normalized(okay::Vec3::Cross(fwd, okay::Vec3::Up));
        const okay::Vec3 up = okay::Vec3::Cross(right, fwd);
        const float k = UnitsPerPixel(s->ed.camDist, 60.0f, f.h);
        s->ed.camTarget = s->ed.camTarget - right * (dx * k) + up * (dy * k);   // the scene follows the fingers
        Moved(*s);
        return (int)OKAY_OK;
    });
}

int okay_view_zoom(okay_engine* e, float factor) {
    return Guard([&] {
        EditorSource* s = EditorOf(e);
        if (!s) return NoEditor(e);
        if (!(factor > 0.0f) || !std::isfinite(factor)) return Fail(OKAY_ERR_ARGUMENT, "the zoom factor must be above 0");
        s->ed.camDist = std::min(2000.0f, std::max(0.5f, s->ed.camDist / factor));
        Moved(*s);
        return (int)OKAY_OK;
    });
}

int okay_view_frame_selected(okay_engine* e) {
    return Guard([&] {
        EditorSource* s = EditorOf(e);
        if (!s) return NoEditor(e);
        okay::Vec3 centre{0, 0, 0};
        float dist = 14.0f;
        if (okay::GameObject* go = s->ed.selected()) {
            FrameTarget(*go, centre, dist);
        } else {   // nothing selected: everything that shows
            okay::Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
            int n = 0;
            for (const auto& up : s->ed.scene().Objects()) {
                okay::Vec3 blo, bhi;
                if (!up || !WorldBox(*up, blo, bhi)) continue;
                lo = {std::min(lo.x, blo.x), std::min(lo.y, blo.y), std::min(lo.z, blo.z)};
                hi = {std::max(hi.x, bhi.x), std::max(hi.y, bhi.y), std::max(hi.z, bhi.z)};
                ++n;
            }
            if (n > 0) {
                centre = (lo + hi) * 0.5f;
                const okay::Vec3 d = hi - lo;
                dist = std::min(400.0f, std::max(3.0f, std::sqrt(okay::Vec3::Dot(d, d)) * 0.95f));   // the box's half-diagonal in a 60 degree view, with a margin
            }
        }
        s->ed.camTarget = centre;
        s->ed.camDist = dist;
        Moved(*s);
        return (int)OKAY_OK;
    });
}

int okay_view_pick(okay_engine* e, float x, float y) {
    return Guard([&] {
        EditorSource* s = EditorOf(e);
        if (!s) return NoEditor(e);
        if (s->ed.isPlaying()) return Fail(OKAY_ERR_REFUSED, "the game is playing: stop it to pick objects");
        const sv::Frame f = FrameOf(*s, OKAY_VIEW_EDITOR);
        okay::GameObject* hit = sv::Pick(s->ed.scene(), f, x, y);
        if (!hit) {   // sprites (flat, no mesh): the topmost under the point
            std::vector<Quad> quads;
            SpriteQuads(s->ed.scene(), f, quads);
            for (auto it = quads.rbegin(); it != quads.rend() && !hit; ++it) if (InQuad(it->second.data(), x, y)) hit = it->first;
        }
        s->ed.Select(hit);
        return hit ? (int)OKAY_OK : Fail(OKAY_ERR_NOT_FOUND, "nothing there");
    });
}

int okay_view_overlay(okay_engine* e, int tool, float handle_px, float* out, int cap) {
    std::vector<float> v;
    const int r = Guard([&] {
        EditorSource* s = EditorOf(e);
        if (!s) return NoEditor(e);
        const bool game = s->view.mode == OKAY_VIEW_GAME || s->ed.isPlaying();
        const sv::Frame f = FrameOf(*s, s->view.mode);
        std::vector<Quad> quads;
        SpriteQuads(s->ed.scene(), f, quads);
        if (game) return (int)OKAY_OK;
        if (okay::GameObject* sel = s->ed.selected()) {
            for (const sv::Seg& sg : sv::BoundsOutline(*sel, f)) Push(v, {(float)OKAY_VIEW_OUTLINE, sg.x0, sg.y0, sg.x1, sg.y1});
            for (const Quad& q : quads)
                if (q.first == sel)
                    for (int i = 0; i < 4; ++i) Push(v, {(float)OKAY_VIEW_OUTLINE, q.second[i * 2], q.second[i * 2 + 1], q.second[(i * 2 + 2) % 8], q.second[(i * 2 + 3) % 8]});
            Handles h;
            if (HandlesOf(*s, tool, handle_px, h)) {
                for (int a = 0; a < 3; ++a) {
                    for (const sv::Seg& sg : h.segs[a]) Push(v, {(float)(OKAY_VIEW_HANDLE_X + a), sg.x0, sg.y0, sg.x1, sg.y1});
                    if (h.tip[a]) Push(v, {(float)(OKAY_VIEW_TIP_X + a), h.tipX[a], h.tipY[a]});
                }
                Push(v, {(float)OKAY_VIEW_CENTRE, h.cx, h.cy});
            }
        }
        return (int)OKAY_OK;
    });
    if (r != OKAY_OK) return -1;
    const int n = (int)v.size();
    if (out && cap > 0) std::memcpy(out, v.data(), sizeof(float) * (std::size_t)std::min(n, cap - cap % OKAY_VIEW_RECORD));
    return n;
}

int okay_view_handle_at(okay_engine* e, int tool, float handle_px, float x, float y) {
    EditorSource* s = EditorOf(e);
    if (!s) { NoEditor(e); return -1; }
    int a = -1;
    Guard([&] { a = HandleAt(*s, tool, handle_px, x, y); return (int)OKAY_OK; });
    return a;
}

int okay_view_drag_begin(okay_engine* e, int tool, int axis, float x, float y) {
    return Guard([&] {
        EditorSource* s = EditorOf(e);
        if (!s) return NoEditor(e);
        if (axis < 0 || axis > 2 || tool < OKAY_TOOL_MOVE || tool > OKAY_TOOL_SIZE) return Fail(OKAY_ERR_ARGUMENT, "axis 0 to 2 and a tool");
        okay::GameObject* go = s->ed.selected();
        if (!go || !go->transform) return Fail(OKAY_ERR_NOT_FOUND, "nothing is selected");
        if (s->ed.isPlaying()) return Fail(OKAY_ERR_REFUSED, "the game is playing");
        ViewState& v = s->view;
        const sv::Frame f = FrameOf(*s, OKAY_VIEW_EDITOR);
        sv::Ray3 ray;
        if (!sv::PixelRay(f, x, y, ray)) return Fail(OKAY_ERR, "no ray through that point");
        v.centre = go->transform->Position();
        float t = 0.0f;
        if (tool != OKAY_TOOL_ROTATE && !sv::ClosestOnAxis(v.centre, sv::AxisDir((sv::Axis)axis), ray, t))
            return Fail(OKAY_ERR_REFUSED, "that handle points at the camera: turn the view a little");
        v.dragging = true;
        v.tool = tool;
        v.axis = axis;
        v.object = go->Guid();
        v.startPos = go->transform->localPosition;
        v.startRot = go->transform->localRotation;
        v.startScale = go->transform->localScale;
        v.grabT = t;
        v.grabRay = ray;
        Moved(*s);
        return (int)OKAY_OK;
    });
}

int okay_view_drag_move(okay_engine* e, float x, float y) {
    return Guard([&] {
        EditorSource* s = EditorOf(e);
        if (!s) return NoEditor(e);
        ViewState& v = s->view;
        if (!v.dragging) return Fail(OKAY_ERR_ARGUMENT, "no drag (okay_view_drag_begin starts one)");
        okay::automation::Error err;
        okay::GameObject* go = okay::automation::FindObject(s->ed.scene(), v.object, err);
        if (!go || !go->transform) { v.dragging = false; return Fail(OKAY_ERR_NOT_FOUND, "the object is gone"); }
        const sv::Frame f = FrameOf(*s, OKAY_VIEW_EDITOR);
        sv::Ray3 ray;
        if (!sv::PixelRay(f, x, y, ray)) return (int)OKAY_OK;
        okay::Transform& t = *go->transform;
        const sv::Axis axis = (sv::Axis)v.axis;
        Moved(*s);   // the object follows the finger: drawn like a moving camera
        const oked::toolbar::State& snap = oked::toolbar::Current();
        if (v.tool == OKAY_TOOL_MOVE) {
            float now = 0.0f;
            if (!sv::ClosestOnAxis(v.centre, sv::AxisDir(axis), ray, now)) return (int)OKAY_OK;
            t.localPosition = v.startPos;
            okay::Vec3 to = sv::MoveAlong(v.centre, axis, v.grabT, now);
            if (snap.snap) {   // the dragged axis lands on the grid (the others stay where they are)
                if (v.axis == 0) to.x = Snapped(to.x, snap.snapSize); else if (v.axis == 1) to.y = Snapped(to.y, snap.snapSize); else to.z = Snapped(to.z, snap.snapSize);
            }
            t.SetPosition(to);
        } else if (v.tool == OKAY_TOOL_SIZE) {
            float now = 0.0f;
            if (!sv::ClosestOnAxis(v.centre, sv::AxisDir(axis), ray, now)) return (int)OKAY_OK;
            okay::Vec3 sc = v.startScale;
            const float k = sv::ScaleFactor(v.grabT, now);
            float& c = v.axis == 0 ? sc.x : v.axis == 1 ? sc.y : sc.z;
            c *= k;
            if (snap.snap) c = std::max(0.25f, Snapped(c, 0.25f));   // quarters, never flat
            t.localScale = sc;
        } else {
            float deg = 0.0f;
            if (!sv::RotateAngle(v.centre, axis, v.grabRay, ray, deg)) return (int)OKAY_OK;
            if (snap.snap) deg = Snapped(deg, 15.0f);
            t.localRotation = v.startRot;
            t.SetRotation(okay::Quat::AngleAxis(deg, sv::AxisDir(axis)) * t.Rotation());
        }
        return (int)OKAY_OK;
    });
}

int okay_view_drag_end(okay_engine* e, int keep) {
    return Guard([&] {
        EditorSource* s = EditorOf(e);
        if (!s) return NoEditor(e);
        ViewState& v = s->view;
        if (!v.dragging) return Fail(OKAY_ERR_ARGUMENT, "no drag");
        v.dragging = false;
        Moved(*s);
        okay::automation::Error err;
        okay::GameObject* go = okay::automation::FindObject(s->ed.scene(), v.object, err);
        if (!go || !go->transform) return Fail(OKAY_ERR_NOT_FOUND, "the object is gone");
        okay::Transform& t = *go->transform;
        const okay::Vec3 pos = t.localPosition, sc = t.localScale, rot = t.LocalEulerAngles();
        t.localPosition = v.startPos;   // back to where it started, so transform.set makes (and records) the change
        t.localRotation = v.startRot;
        t.localScale = v.startScale;
        if (!keep) return (int)OKAY_OK;
        okay::json::Value args = okay::json::Value::Obj();
        args.Set("object", okay::json::Value::Str(v.object));
        if (v.tool == OKAY_TOOL_MOVE) args.Set("position", okay::automation::Vec3Json(pos.x, pos.y, pos.z));
        else if (v.tool == OKAY_TOOL_SIZE) args.Set("scale", okay::automation::Vec3Json(sc.x, sc.y, sc.z));
        else args.Set("rotation", okay::automation::Vec3Json(rot.x, rot.y, rot.z));
        const okay::automation::Result r = okay::automation::Commands().Run(s->host(), "transform.set", args);
        if (!r.ok) return Fail(OKAY_ERR, r.error.message);
        return (int)OKAY_OK;
    });
}

// ---- the touch editor's helpers -------------------------------------------------------------------------------------------

int okay_view_camera(okay_engine* e, float out[6]) {
    return Guard([&] {
        EditorSource* s = EditorOf(e);
        if (!s) return NoEditor(e);
        if (!out) return Fail(OKAY_ERR_ARGUMENT, "null out");
        out[0] = s->ed.camTarget.x;
        out[1] = s->ed.camTarget.y;
        out[2] = s->ed.camTarget.z;
        out[3] = s->ed.camYaw;
        out[4] = s->ed.camPitch;
        out[5] = s->ed.camDist;
        return (int)OKAY_OK;
    });
}

int okay_view_drop(okay_engine* e) {
    return Guard([&] {
        EditorSource* s = EditorOf(e);
        if (!s) return NoEditor(e);
        if (s->ed.isPlaying()) return Fail(OKAY_ERR_REFUSED, "the game is playing");
        okay::GameObject* go = s->ed.selected();
        if (!go || !go->transform) return Fail(OKAY_ERR_NOT_FOUND, "nothing is selected");
        if (okay::SceneLooks2D(s->ed.scene())) return Fail(OKAY_ERR_REFUSED, "a 2D scene has no ground to drop onto");
        const okay::Vec3 p = go->transform->Position();
        okay::Vec3 lo = p, hi = p;   // an object that shows nothing drops its own point
        TreeBox(s->ed.scene(), *go, lo, hi);
        const float dy = RestHeight(s->ed.scene(), *go, lo, hi) - lo.y;
        if (std::fabs(dy) < 1e-4f) return (int)OKAY_OK;   // already resting there
        okay::json::Value args = okay::json::Value::Obj();
        args.Set("object", okay::json::Value::Str(go->Guid()));
        args.Set("position", okay::automation::Vec3Json(p.x, p.y + dy, p.z));
        args.Set("space", okay::json::Value::Str("world"));
        const okay::automation::Result r = okay::automation::Commands().Run(s->host(), "transform.set", args);
        return r.ok ? (int)OKAY_OK : Fail(OKAY_ERR, r.error.message);
    });
}

int okay_view_save_png(okay_engine* e, const char* path, int width, int height) {
    return Guard([&] {
        EditorSource* s = EditorOf(e);
        if (!s) return NoEditor(e);
        if (!path || !*path) return Fail(OKAY_ERR_ARGUMENT, "null path");
        if (width < 1 || height < 1 || width > 4096 || height > 4096) return Fail(OKAY_ERR_ARGUMENT, "the picture must be 1 to 4096 pixels on each side");
        ViewState& v = s->view;
        const int keepW = v.w, keepH = v.h, keepMode = v.mode;
        const std::uint32_t* px = okay_view_render(e, width, height, OKAY_VIEW_EDITOR);
        std::vector<std::uint32_t> copy;
        if (px) copy.assign(px, px + (std::size_t)width * height);
        v.w = keepW;   // the taps and handles go on using the view's own size
        v.h = keepH;
        v.mode = keepMode;
        if (!px) return (int)OKAY_ERR;
        std::error_code ec;
        const std::filesystem::path out = std::filesystem::u8path(path);
        if (out.has_parent_path()) std::filesystem::create_directories(out.parent_path(), ec);
        if (!okay::ImageWrite::WritePNG(path, width, height, 4, reinterpret_cast<const std::uint8_t*>(copy.data())))
            return Fail(OKAY_ERR, std::string("could not write ") + path);
        return (int)OKAY_OK;
    });
}

// ---- autosave ---------------------------------------------------------------------------------------------------------------

int okay_editor_autosave_start(okay_engine* e, const char* dir, float interval_seconds) {
    int offers = -1;
    const int r = Guard([&] {
        EditorSource* s = EditorOf(e);
        if (!s) return NoEditor(e);
        if (!dir || !*dir) return Fail(OKAY_ERR_ARGUMENT, "no folder for the recovery copies");
        s->autosave.reset(new okay::editor::autosave::Model(okay::editor::autosave::DefaultConfig(dir)));
        if (interval_seconds >= 5.0f) s->autosaveSettings.intervalSec = std::min(600.0f, interval_seconds);
        if (!s->autosave->Start(s->ed)) { s->autosave.reset(); return Fail(OKAY_ERR, std::string("autosave could not start in ") + dir); }
        offers = (int)s->autosave->Offers().size();
        return (int)OKAY_OK;
    });
    return r == OKAY_OK ? offers : -1;
}

int okay_editor_autosave_tick(okay_engine* e, float dt) {
    int wrote = 0;
    Guard([&] {
        EditorSource* s = EditorOf(e);
        if (!s || !s->autosave) return (int)OKAY_OK;
        s->clock += dt;
        wrote = s->autosave->Tick(dt, s->clock, s->autosaveSettings) ? 1 : 0;
        s->autosave->UnsavedCheck();
        return (int)OKAY_OK;
    });
    return wrote;
}

int okay_editor_autosave_now(okay_engine* e) {
    return Guard([&] {
        EditorSource* s = EditorOf(e);
        if (!s) return NoEditor(e);
        if (!s->autosave) return Fail(OKAY_ERR_ARGUMENT, "autosave is not started");
        s->autosave->FocusLost(s->autosaveSettings);
        return (int)OKAY_OK;
    });
}

int okay_editor_autosave_answer(okay_engine* e, int restore) {
    return Guard([&] {
        EditorSource* s = EditorOf(e);
        if (!s) return NoEditor(e);
        if (!s->autosave || s->autosave->Offers().empty()) return Fail(OKAY_ERR_NOT_FOUND, "no recovered work is waiting");
        if (restore) {
            const okay::editor::docrec::RestoreOutcome out = s->autosave->RestoreFront(s->ed, {});
            if (!out.Ok()) { s->autosave->KeepFront(); return Fail(OKAY_ERR, out.Describe()); }
            ++s->touched;   // a new scene: the view draws again
        }
        s->autosave->DiscardFront();
        return (int)OKAY_OK;
    });
}

// ---- new projects ---------------------------------------------------------------------------------------------------------

int okay_project_template_count(void) { return (int)okayproj::Templates().size(); }

int okay_project_template(int index, okay_template_info* out) {
    const auto& t = okayproj::Templates();
    if (!out || index < 0 || index >= (int)t.size()) return Fail(OKAY_ERR_ARGUMENT, "no template at that index");
    out->title = t[(std::size_t)index].title;
    out->blurb = t[(std::size_t)index].blurb;
    out->starter = okayproj::IsStarterTemplate(t[(std::size_t)index]) ? 1 : 0;
    return OKAY_OK;
}

}  // extern "C"

/// okay_launcher_create_project's work (Launcher.cpp finds the projects folder): the checks of the launcher's Create button
/// (okayproj::PlanProject), then EditorState::CreateProject with the template's builder (all or nothing), the settings file
/// stamped as `okay new` stamps it, and the default input asset as the editor's New Project writes it.
std::string okay::capi::CreateProjectIn(const std::string& location, const std::string& name, const std::string& templateTitle, std::string& error) {
    namespace fs = std::filesystem;
    const std::string title = templateTitle.empty() ? std::string("3D Scene") : templateTitle;
    const oked::TemplateBuilder build = oked::FindBuilder(title);
    if (!build) { error = "There is no template called \"" + title + "\"."; return ""; }
    std::error_code ec;
    fs::create_directories(fs::u8path(location), ec);
    const okayproj::Plan plan = okayproj::PlanProject(location, name);
    if (!plan.ok()) { error = plan.Problem(); return ""; }
    okay::editor::EditorState ed;
    auto writeFiles = [](const std::string& root, std::string& err) {
        oked::ProjectSettings settings;
        const std::string text = okayver::ProjectFileTextForCreate(oked::WriteProjectSettings(settings, ""), okay::BuildInfo::Version());
        if (!okayproj::WriteTextAtomic(okayproj::SettingsPath(root), text, &err)) return false;
        std::string ignore;   // the default input asset; a failure here is not fatal (as in the editor)
        okayproj::WriteTextAtomic((fs::u8path(root) / "Assets" / "input.okayinput").u8string(), okay::SerializeInputAsset(okay::DefaultInputAsset()), &ignore);
        return true;
    };
    const okay::editor::EditorState::NewProjectResult r = ed.CreateProject(plan.root.u8string(), plan.folder, build, writeFiles);
    if (!r.ok) {
        okayproj::RemoveEmptyShell(plan.root);
        error = r.error;
        return "";
    }
    return r.root;
}
