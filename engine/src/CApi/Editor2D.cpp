// Engine C interface, the touch editor's 2D part (okay/CApi/okay.h "2D in the touch editor"): sprites drawn in the Scene view
// with their real pictures, a picture from the phone or the project made into a sprite, tile maps painted by finger (one undo
// step a stroke), sorting layers shown, hidden and locked, drawing order as "In front" and "Behind", "Make it solid" and
// "Make it fall", a sprite sheet played as an animation (and previewed in the editor), and the game camera kept inside the
// level. Every change is one step of the editor's own undo (the Automation host's BeginEdit / EndEdit, as a command makes).
// It works on the engine's own 2D parts: SpriteRenderer (its texture, uv region, flips, sorting layer and order),
// SpriteAnimator (atlas mode), Tilemap and TilemapCollider2D, BoxCollider2D and Rigidbody2D (FitColliders), CameraFollow;
// pictures come from the shared texture library (textures::ForRender) and their sizes from ImageDecode's header read.
// Written for this engine from those headers, the plain maths of a projective map from a square to a quad (the
// classic closed form for the four-corner case, worked out again here: corners (0,0) (1,0) (1,1) (0,1)), and bilinear and
// nearest sampling; our own code, no other project's.
#include "CApiInternal.hpp"
#include "Editor2D.hpp"

#include "EditorState.hpp"
#include "ToolbarModel.hpp"   // editor/: the snap switch and grid step (editor.tools)
#include "okay/Automation/Automation.hpp"
#include "okay/Components/Camera.hpp"
#include "okay/Components/CameraFollow.hpp"
#include "okay/Components/SpriteAnimator.hpp"
#include "okay/Components/SpriteRenderer.hpp"
#include "okay/Components/Tilemap.hpp"
#include "okay/Components/TilemapCollider2D.hpp"
#include "okay/Core/ImageDecode.hpp"
#include "okay/Core/ImageWrite.hpp"
#include "okay/Physics/Collider2D.hpp"
#include "okay/Physics/ColliderFit.hpp"
#include "okay/Physics/Rigidbody2D.hpp"
#include "okay/Render/TextureAsset.hpp"
#include "okay/Scene/EnsureCamera.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstdio>
#include <set>
#include <sstream>
#include <climits>
#include <cmath>
#include <filesystem>

using okay::capi::Fail;
using okay::capi::Guard;
namespace sv = oked::sceneview;
namespace fs = std::filesystem;

namespace {

using okay::GameObject;
using okay::editor::EditorState;

// ---- pictures ---------------------------------------------------------------------------------------------------------------

/// A picture name as the scene keeps it ("Assets/hero.png", relative to the project) turned into a file that exists: the
/// project folder first, then its Assets folder, else the name as it is. Found names are remembered.
std::string Resolve(okay::capi::View2D& v, const EditorState& ed, const std::string& name) {
    if (name.empty()) return name;
    auto it = v.resolved.find(name);
    if (it != v.resolved.end()) return it->second;
    std::error_code ec;
    const fs::path p = fs::u8path(name);
    std::string out = name;
    if (p.is_relative() && !ed.projectDir().empty()) {
        const fs::path root = fs::u8path(ed.projectDir());
        for (const fs::path& q : {root / p, root / "Assets" / p})
            if (fs::is_regular_file(q, ec)) { out = q.generic_u8string(); break; }
    }
    if (fs::is_regular_file(fs::u8path(out), ec)) v.resolved[name] = out;
    return out;
}

/// The decoded picture to draw for a name, or null (no file, not a picture).
const okay::Image* PictureOf(okay::capi::View2D& v, const EditorState& ed, const std::string& name) {
    if (name.empty()) return nullptr;
    const okay::TextureAsset* a = okay::textures::ForRender(Resolve(v, ed, name));
    return a && a->Valid() ? &a->image : nullptr;
}

/// How a picture is written into the scene: relative to the project when it is inside it ("Assets/Pictures/hero.png").
std::string SceneName(const EditorState& ed, const std::string& file) {
    if (ed.projectDir().empty()) return file;
    std::error_code ec;
    const fs::path f = fs::weakly_canonical(fs::u8path(file), ec);
    const fs::path root = fs::weakly_canonical(fs::u8path(ed.projectDir()), ec);
    const fs::path rel = f.lexically_relative(root);
    if (rel.empty() || *rel.begin() == "..") return file;
    return rel.generic_u8string();
}

// ---- drawing ----------------------------------------------------------------------------------------------------------------

/// Put colour (r, g, b) with coverage a (0..255) over the pixel `d` (0xAABBGGRR, opaque).
inline void Over(std::uint32_t& d, unsigned r, unsigned g, unsigned b, unsigned a) {
    if (a == 0) return;
    if (a >= 255) { d = 0xff000000u | r | (g << 8) | (b << 16); return; }
    const unsigned na = 255u - a;
    const unsigned dr = d & 255u, dg = (d >> 8) & 255u, db = (d >> 16) & 255u;
    d = 0xff000000u | ((r * a + dr * na + 127u) / 255u) | (((g * a + dg * na + 127u) / 255u) << 8) | (((b * a + db * na + 127u) / 255u) << 16);
}

/// The projective map from the unit square to a screen quad (corners q: (0,0), (1,0), (1,1), (0,1) in that order), kept as
/// its inverse so a pixel finds its (s, t). Worked out from x = (a s + b t + c) / (g s + h t + 1), y = (d s + e t + f) / (same):
/// the four corners give eight equations whose solution has the closed form below (g = h = 0 for a parallelogram).
struct QuadMap {
    double inv[9] = {0};
    bool ok = false;
    explicit QuadMap(const float q[8]) {
        const double x0 = q[0], y0 = q[1], x1 = q[2], y1 = q[3], x2 = q[4], y2 = q[5], x3 = q[6], y3 = q[7];
        const double sx = x0 - x1 + x2 - x3, sy = y0 - y1 + y2 - y3;
        double a, b, c = x0, d, e, f = y0, g = 0.0, h = 0.0;
        if (std::fabs(sx) < 1e-9 && std::fabs(sy) < 1e-9) {
            a = x1 - x0; b = x3 - x0; d = y1 - y0; e = y3 - y0;
        } else {
            const double dx1 = x1 - x2, dx2 = x3 - x2, dy1 = y1 - y2, dy2 = y3 - y2;
            const double den = dx1 * dy2 - dx2 * dy1;
            if (std::fabs(den) < 1e-12) return;
            g = (sx * dy2 - dx2 * sy) / den;
            h = (dx1 * sy - sx * dy1) / den;
            a = x1 - x0 + g * x1; b = x3 - x0 + h * x3; d = y1 - y0 + g * y1; e = y3 - y0 + h * y3;
        }
        // the inverse of [[a b c] [d e f] [g h 1]] (its adjugate: the scale cancels in s = s'/w', t = t'/w')
        inv[0] = e - f * h; inv[1] = c * h - b; inv[2] = b * f - c * e;
        inv[3] = f * g - d; inv[4] = a - c * g; inv[5] = c * d - a * f;
        inv[6] = d * h - e * g; inv[7] = b * g - a * h; inv[8] = a * e - b * d;
        ok = std::fabs(inv[8]) > 1e-12 || std::fabs(inv[6]) > 1e-12 || std::fabs(inv[7]) > 1e-12;
    }
    bool At(double x, double y, double& s, double& t) const {
        const double w = inv[6] * x + inv[7] * y + inv[8];
        if (std::fabs(w) < 1e-12) return false;
        s = (inv[0] * x + inv[1] * y + inv[2]) / w;
        t = (inv[3] * x + inv[4] * y + inv[5]) / w;
        return true;
    }
};

/// What one quad shows: a picture region (u0..u1 across, v0..v1 down, swapped for a flip) or nothing (a flat tint), and
/// how it is sampled.
struct Look {
    const okay::Image* img = nullptr;
    float u0 = 0, v0 = 0, u1 = 1, v1 = 1;
    bool pixel = false;
    int turn = 0;   // a tile's turn (Tilemap::kTileFlipH | kTileFlipV | kTileTranspose)
    okay::Color tint = okay::Color::White;
};

/// Fill the screen quad `q` (its corners: the bottom-left of the thing, bottom-right, top-right, top-left) with `look`.
void DrawQuad(std::vector<std::uint32_t>& px, int w, int h, const float q[8], const Look& look) {
    float lx = q[0], hx = q[0], ly = q[1], hy = q[1];
    for (int i = 1; i < 4; ++i) { lx = std::min(lx, q[i * 2]); hx = std::max(hx, q[i * 2]); ly = std::min(ly, q[i * 2 + 1]); hy = std::max(hy, q[i * 2 + 1]); }
    const int x0 = std::max(0, (int)std::floor(lx)), x1 = std::min(w - 1, (int)std::ceil(hx));
    const int y0 = std::max(0, (int)std::floor(ly)), y1 = std::min(h - 1, (int)std::ceil(hy));
    if (x0 > x1 || y0 > y1) return;
    const QuadMap m(q);
    if (!m.ok) return;
    auto c8 = [](float v) { return (unsigned)std::lround(std::min(1.0f, std::max(0.0f, v)) * 255.0f); };
    const unsigned tr = c8(look.tint.r), tg = c8(look.tint.g), tb = c8(look.tint.b), ta = c8(look.tint.a);
    if (ta == 0) return;
    const okay::Image* img = look.img;
    const int iw = img ? img->Width() : 0, ih = img ? img->Height() : 0;
    // the texels the region may read (a tile never bleeds into its neighbour)
    const int cx0 = img ? std::max(0, (int)std::floor(std::min(look.u0, look.u1) * iw + 1e-4f)) : 0;
    const int cx1 = img ? std::min(iw - 1, (int)std::ceil(std::max(look.u0, look.u1) * iw - 1e-4f) - 1) : 0;
    const int cy0 = img ? std::max(0, (int)std::floor(std::min(look.v0, look.v1) * ih + 1e-4f)) : 0;
    const int cy1 = img ? std::min(ih - 1, (int)std::ceil(std::max(look.v0, look.v1) * ih - 1e-4f) - 1) : 0;
    const std::uint8_t* data = img ? img->Data() : nullptr;
    auto texel = [&](int x, int y, unsigned out[4]) {
        x = std::min(std::max(x, cx0), std::max(cx0, cx1));
        y = std::min(std::max(y, cy0), std::max(cy0, cy1));
        const std::uint8_t* p = data + ((std::size_t)y * iw + x) * 4;
        out[0] = p[0]; out[1] = p[1]; out[2] = p[2]; out[3] = p[3];
    };
    for (int y = y0; y <= y1; ++y) {
        std::uint32_t* row = px.data() + (std::size_t)y * w;
        for (int x = x0; x <= x1; ++x) {
            double s, t;
            if (!m.At(x + 0.5, y + 0.5, s, t) || s < 0.0 || s >= 1.0 || t < 0.0 || t >= 1.0) continue;
            unsigned c[4] = {255, 255, 255, 255};
            if (data) {
                // s runs left to right (u0 to u1), t bottom to top (v0 is the picture's top row)
                double u = look.u0 + s * (look.u1 - look.u0), v = look.v1 + t * (look.v0 - look.v1);
                if (look.turn) {   // the tile turned: the point reads the tile's picture where Tilemap::TileSourcePoint says
                    float lx = (float)s - 0.5f, ly = 0.5f - (float)t;
                    okay::Tilemap::TileSourcePoint(look.turn, lx, ly);
                    u = look.u0 + (lx + 0.5) * (look.u1 - look.u0);
                    v = look.v0 + (ly + 0.5) * (look.v1 - look.v0);
                }
                const double fx = u * iw - 0.5, fy = v * ih - 0.5;
                if (look.pixel) {
                    texel((int)std::floor(fx + 0.5), (int)std::floor(fy + 0.5), c);
                } else {
                    const int ix = (int)std::floor(fx), iy = (int)std::floor(fy);
                    const double ax = fx - ix, ay = fy - iy;
                    unsigned a[4], b[4], cc[4], d[4];
                    texel(ix, iy, a); texel(ix + 1, iy, b); texel(ix, iy + 1, cc); texel(ix + 1, iy + 1, d);
                    for (int k = 0; k < 4; ++k)
                        c[k] = (unsigned)std::lround((a[k] * (1 - ax) + b[k] * ax) * (1 - ay) + (cc[k] * (1 - ax) + d[k] * ax) * ay);
                }
            }
            Over(row[x], c[0] * tr / 255u, c[1] * tg / 255u, c[2] * tb / 255u, c[3] * ta / 255u);
        }
    }
}

/// A screen line (x0, y0)-(x1, y1) blended in with (r, g, b, a).
void Line(std::vector<std::uint32_t>& px, int w, int h, float x0, float y0, float x1, float y1, unsigned r, unsigned g, unsigned b, unsigned a) {
    const int n = std::min(8192, (int)std::ceil(std::max(std::fabs(x1 - x0), std::fabs(y1 - y0))) + 1);
    for (int i = 0; i <= n; ++i) {
        const float k = (float)i / (float)std::max(1, n);
        const int x = (int)std::floor(x0 + (x1 - x0) * k), y = (int)std::floor(y0 + (y1 - y0) * k);
        if (x >= 0 && y >= 0 && x < w && y < h) Over(px[(std::size_t)y * w + x], r, g, b, a);
    }
}

/// A sprite's four corners on the screen (bottom-left, bottom-right, top-right, top-left of its picture), or false.
bool SpriteScreen(const GameObject& go, const okay::SpriteRenderer& sr, const sv::Frame& f, float q[8]) {
    const okay::Mat4 M = go.transform->LocalToWorldMatrix();
    const float hw = sr.size.x * 0.5f, hh = sr.size.y * 0.5f;
    const float c[4][2] = {{-hw, -hh}, {hw, -hh}, {hw, hh}, {-hw, hh}};
    for (int i = 0; i < 4; ++i) {
        const okay::Vec4 p = M * okay::Vec4(c[i][0], c[i][1], 0.0f, 1.0f);
        if (!sv::ToScreen(f, {p.x, p.y, p.z}, q[i * 2], q[i * 2 + 1])) return false;
    }
    return true;
}

/// The cells from (x0, y0) to (x1, y1) of a tile map as a screen quad (same corner order), or false.
bool CellsScreen(const okay::Tilemap& tm, const sv::Frame& f, int x0, int y0, int x1, int y1, float q[8]) {
    const okay::Vec3 o = tm.transform ? tm.transform->Position() : okay::Vec3::Zero;
    const float ts = tm.tileSize;
    const float lx = o.x + std::min(x0, x1) * ts, hx = o.x + (std::max(x0, x1) + 1) * ts;
    const float ly = o.y + std::min(y0, y1) * ts, hy = o.y + (std::max(y0, y1) + 1) * ts;
    const okay::Vec3 c[4] = {{lx, ly, o.z}, {hx, ly, o.z}, {hx, hy, o.z}, {lx, hy, o.z}};
    for (int i = 0; i < 4; ++i) if (!sv::ToScreen(f, c[i], q[i * 2], q[i * 2 + 1])) return false;
    return true;
}

int LayerFlags(const okay::capi::View2D& v, int layer) {
    auto it = v.layers.find(layer);
    return it == v.layers.end() ? 0 : it->second;
}

/// Where the ray through picture point (x, y) meets the plane z = `z`, or false.
bool OnPlane(const sv::Frame& f, float x, float y, float z, float& wx, float& wy) {
    sv::Ray3 r;
    if (!sv::PixelRay(f, x, y, r) || std::fabs(r.d.z) < 1e-6f) return false;
    const float t = (z - r.o.z) / r.d.z;
    if (t < 0.0f) return false;
    wx = r.o.x + r.d.x * t;
    wy = r.o.y + r.d.y * t;
    return true;
}

/// The grid of step `step` on the plane z = 0 over what the frame shows (at most about 160 lines a side: coarser when far).
void Grid(std::vector<std::uint32_t>& px, const sv::Frame& f, float step, unsigned alpha) {
    if (!(step > 0.0f)) return;
    float lx = 1e30f, ly = 1e30f, hx = -1e30f, hy = -1e30f;
    const float corners[4][2] = {{0, 0}, {(float)f.w, 0}, {0, (float)f.h}, {(float)f.w, (float)f.h}};
    for (const auto& c : corners) {
        float wx, wy;
        if (!OnPlane(f, c[0], c[1], 0.0f, wx, wy)) return;
        lx = std::min(lx, wx); hx = std::max(hx, wx); ly = std::min(ly, wy); hy = std::max(hy, wy);
    }
    while ((hx - lx) / step > 160.0f || (hy - ly) / step > 160.0f) step *= 2.0f;
    for (float x = std::floor(lx / step) * step; x <= hx; x += step) {
        float ax, ay, bx, by;
        if (sv::ToScreen(f, {x, ly, 0}, ax, ay) && sv::ToScreen(f, {x, hy, 0}, bx, by)) Line(px, f.w, f.h, ax, ay, bx, by, 255, 255, 255, std::fabs(x) < step * 0.01f ? alpha * 2 : alpha);
    }
    for (float y = std::floor(ly / step) * step; y <= hy; y += step) {
        float ax, ay, bx, by;
        if (sv::ToScreen(f, {lx, y, 0}, ax, ay) && sv::ToScreen(f, {hx, y, 0}, bx, by)) Line(px, f.w, f.h, ax, ay, bx, by, 255, 255, 255, std::fabs(y) < step * 0.01f ? alpha * 2 : alpha);
    }
}

/// The sprite's picture region now: its own, or with the preview on, its animation's frame at that time.
void RegionOf(const GameObject& go, const okay::SpriteRenderer& sr, float preview, okay::Vec2& lo, okay::Vec2& hi) {
    lo = sr.uvMin;
    hi = sr.uvMax;
    if (preview < 0.0f) return;
    auto* an = go.GetComponent<okay::SpriteAnimator>();
    if (!an || an->atlasColumns <= 0) return;
    okay::SpriteAnimator::AtlasCell(an->FrameAtTime(preview), an->atlasColumns, an->atlasRows, lo, hi);
}

// ---- finding things ---------------------------------------------------------------------------------------------------------

/// The object a call names (an id, a path or a name), or the selection when `ref` is null or empty.
GameObject* ObjectOf(okay::capi::Editor2D& x, const char* ref) {
    if (!ref || !*ref) {
        GameObject* s = x.ed->selected();
        if (!s) Fail(OKAY_ERR_NOT_FOUND, "nothing is selected");
        return s;
    }
    okay::automation::Error err;
    GameObject* go = okay::automation::FindObject(x.ed->scene(), ref, err);
    if (!go) Fail(OKAY_ERR_NOT_FOUND, std::string("no object ") + ref);
    return go;
}

/// The tile map a call names; null with `code` the failure's (no such object, or not a tile map).
okay::Tilemap* MapOf(okay::capi::Editor2D& x, const char* ref, int& code) {
    GameObject* go = ObjectOf(x, ref);
    code = OKAY_ERR_NOT_FOUND;
    if (!go) return nullptr;
    auto* tm = go->GetComponent<okay::Tilemap>();
    if (!tm) code = Fail(OKAY_ERR_ARGUMENT, go->name + " is not a tile map");
    return tm;
}

/// Grow (or shrink) a tile map on each side and move its object so every tile stays where it was in the world.
void ReframeMap(okay::Tilemap& tm, int left, int down, int right, int up) {
    tm.Reframe(left, down, right, up);
    if (tm.transform && (left || down)) {
        const okay::Vec3 p = tm.transform->Position();
        tm.transform->SetPosition({p.x - (float)left * tm.tileSize, p.y - (float)down * tm.tileSize, p.z});
    }
}

/// One undo step around `body` (the Automation host's, as a command makes; a body that changes nothing records nothing).
template <class F>
int Step(okay::capi::Editor2D& x, const char* name, F body) {
    if (x.ed->isPlaying()) return Fail(OKAY_ERR_REFUSED, "the game is playing: stop it to change the scene");
    x.host->BeginEdit(name);
    const int r = body();
    x.host->EndEdit(r == OKAY_OK);
    return r;
}

/// A picture's size in pixels from its header, or false.
bool PictureSize(okay::capi::View2D& v, const EditorState& ed, const std::string& name, int& w, int& h) {
    return okay::GetImageFileInfo(Resolve(v, ed, name), &w, &h) && w > 0 && h > 0;
}

/// The world size a picture of w x h pixels gets as a new sprite: 16 pixels to a world unit, its longer side kept between 1
/// and 4 units (a photo is shrunk, a tiny icon grown), the shape kept.
okay::Vec2 SpriteSizeFor(int w, int h) {
    const float longer = (float)std::max(w, h) / 16.0f;
    const float k = longer > 4.0f ? 4.0f / longer : (longer < 1.0f ? 1.0f / std::max(longer, 1e-6f) : 1.0f);
    return {(float)w / 16.0f * k, (float)h / 16.0f * k};
}

/// The box the level fills on X and Y: every tile map's cells and every sprite that does not move by physics (the player,
/// a falling crate do not count). False when there is nothing.
bool LevelBox(okay::Scene& scene, okay::Vec2& lo, okay::Vec2& hi) {
    bool any = false;
    auto add = [&](float ax, float ay, float bx, float by) {
        if (!any) { lo = {ax, ay}; hi = {bx, by}; any = true; return; }
        lo = {std::min(lo.x, ax), std::min(lo.y, ay)};
        hi = {std::max(hi.x, bx), std::max(hi.y, by)};
    };
    for (const auto& up : scene.Objects()) {
        GameObject* go = up.get();
        if (!go || !go->active || !go->transform) continue;
        if (auto* tm = go->GetComponent<okay::Tilemap>(); tm && tm->Width() > 0 && tm->Height() > 0) {
            const okay::Vec3 o = go->transform->Position();
            add(o.x, o.y, o.x + tm->Width() * tm->tileSize, o.y + tm->Height() * tm->tileSize);
        }
        auto* sr = go->GetComponent<okay::SpriteRenderer>();
        if (!sr) continue;
        if (auto* rb = go->GetComponent<okay::Rigidbody2D>(); rb && rb->bodyType != okay::Rigidbody2D::BodyType::Static) continue;
        const okay::Vec3 p = go->transform->Position(), sc = go->transform->LossyScale();
        const float hw = std::fabs(sr->size.x * sc.x) * 0.5f, hh = std::fabs(sr->size.y * sc.y) * 0.5f;
        add(p.x - hw, p.y - hh, p.x + hw, p.y + hh);
    }
    return any;
}

}  // namespace

namespace okay {
namespace capi {

void DrawFlat(okay::editor::EditorState& ed, View2D& v, const sv::Frame& f, std::vector<std::uint32_t>& px, int w, int h, bool game) {
    okay::Scene& scene = ed.scene();
    const bool hideOk = !game;   // the game always shows every layer
    // tile maps first, behind the sprites (the player draws them the same way)
    if (!(hideOk && (LayerFlags(v, OKAY_LAYER_TILE_MAPS) & OKAY_LAYER_HIDDEN))) {
        for (const auto& up : scene.Objects()) {
            GameObject* go = up.get();
            auto* tm = go ? go->GetComponent<okay::Tilemap>() : nullptr;
            if (!tm || !tm->enabled || !go->active || !go->transform) continue;
            if (hideOk && v.hiddenMaps.count(go->Guid())) continue;
            Look look;
            look.img = PictureOf(v, ed, tm->tileset);
            look.pixel = true;
            for (int y = 0; y < tm->Height(); ++y)
                for (int x = 0; x < tm->Width(); ++x) {
                    const int id = tm->GetTile(x, y);
                    if (id == 0) continue;
                    float q[8];
                    if (!CellsScreen(*tm, f, x, y, x, y, q)) continue;
                    Look cell = look;
                    cell.turn = tm->GetTileFlags(x, y);
                    if (!cell.img || !tm->TileUv(id, cell.u0, cell.v0, cell.u1, cell.v1)) {
                        unsigned char c[3];
                        okay::Tilemap::TileColor(id, c);
                        cell.img = nullptr;
                        cell.tint = okay::Color::FromBytes(c[0], c[1], c[2]);
                    }
                    DrawQuad(px, w, h, q, cell);
                }
        }
    }
    for (GameObject* go : sv::SpritesBackToFront(scene)) {
        auto* sr = go->GetComponent<okay::SpriteRenderer>();
        if (hideOk && (LayerFlags(v, sr->sortingLayer) & OKAY_LAYER_HIDDEN)) continue;
        float q[8];
        if (!SpriteScreen(*go, *sr, f, q)) continue;
        Look look;
        look.img = PictureOf(v, ed, sr->texture);
        look.tint = sr->color;
        look.pixel = sr->texFilter == okay::SpriteRenderer::TexFilter::Pixel;
        okay::Vec2 lo, hi;
        RegionOf(*go, *sr, game ? -1.0f : v.previewSeconds, lo, hi);
        look.u0 = sr->flipX ? hi.x : lo.x;
        look.u1 = sr->flipX ? lo.x : hi.x;
        look.v0 = sr->flipY ? hi.y : lo.y;
        look.v1 = sr->flipY ? lo.y : hi.y;
        DrawQuad(px, w, h, q, look);
    }
    if (game) return;
    // the snap grid in a 2D scene, and the selected tile map's cells
    const oked::toolbar::State& snap = oked::toolbar::Current();
    if (snap.snap && okay::SceneLooks2D(scene)) Grid(px, f, snap.snapSize, 40);
    if (GameObject* sel = ed.selected())
        if (auto* tm = sel->GetComponent<okay::Tilemap>(); tm && tm->Width() > 0 && tm->Height() > 0 && tm->Width() + tm->Height() <= 2000) {
            const okay::Vec3 o = sel->transform ? sel->transform->Position() : okay::Vec3::Zero;
            const float ts = tm->tileSize, W = tm->Width() * ts, H = tm->Height() * ts;
            auto seg = [&](float ax, float ay, float bx, float by) {
                float sx0, sy0, sx1, sy1;
                if (sv::ToScreen(f, {ax, ay, o.z}, sx0, sy0) && sv::ToScreen(f, {bx, by, o.z}, sx1, sy1)) Line(px, w, h, sx0, sy0, sx1, sy1, 255, 230, 120, 70);
            };
            for (int i = 0; i <= tm->Width(); ++i) seg(o.x + i * ts, o.y, o.x + i * ts, o.y + H);
            for (int j = 0; j <= tm->Height(); ++j) seg(o.x, o.y + j * ts, o.x + W, o.y + j * ts);
        }
}

GameObject* PickFlat(okay::editor::EditorState& ed, View2D& v, const sv::Frame& f, float x, float y) {
    okay::Scene& scene = ed.scene();
    const auto sprites = sv::SpritesBackToFront(scene);
    for (auto it = sprites.rbegin(); it != sprites.rend(); ++it) {
        GameObject* go = *it;
        auto* sr = go->GetComponent<okay::SpriteRenderer>();
        if (LayerFlags(v, sr->sortingLayer) & (OKAY_LAYER_HIDDEN | OKAY_LAYER_LOCKED)) continue;
        float wx, wy;
        if (OnPlane(f, x, y, go->transform->Position().z, wx, wy) && sv::SpriteContains(*go, *sr, wx, wy)) return go;
    }
    if (LayerFlags(v, OKAY_LAYER_TILE_MAPS) & (OKAY_LAYER_HIDDEN | OKAY_LAYER_LOCKED)) return nullptr;
    for (auto it = scene.Objects().rbegin(); it != scene.Objects().rend(); ++it) {
        GameObject* go = it->get();
        auto* tm = go ? go->GetComponent<okay::Tilemap>() : nullptr;
        if (!tm || !go->active || !go->transform || v.hiddenMaps.count(go->Guid())) continue;
        float wx, wy;
        int cx, cy;
        if (!OnPlane(f, x, y, go->transform->Position().z, wx, wy)) continue;
        tm->WorldToCell({wx, wy, 0.0f}, cx, cy);
        if (tm->InBounds(cx, cy)) return go;
    }
    return nullptr;
}

void Outline2D(okay::editor::EditorState& ed, const sv::Frame& f, std::vector<float>& segs) {
    GameObject* sel = ed.selected();
    auto* tm = sel ? sel->GetComponent<okay::Tilemap>() : nullptr;
    float q[8];
    if (!tm || tm->Width() <= 0 || tm->Height() <= 0 || !CellsScreen(*tm, f, 0, 0, tm->Width() - 1, tm->Height() - 1, q)) return;
    for (int i = 0; i < 4; ++i) segs.insert(segs.end(), {q[i * 2], q[i * 2 + 1], q[(i * 2 + 2) % 8], q[(i * 2 + 3) % 8]});
}

}  // namespace capi
}  // namespace okay

extern "C" {

// ---- pictures -----------------------------------------------------------------------------------------------------------------

int okay_picture_size(const char* path, int* w, int* h) {
    if (w) *w = 0;
    if (h) *h = 0;
    int pw = 0, ph = 0;
    if (!path || !*path || !okay::GetImageFileInfo(path, &pw, &ph) || pw <= 0 || ph <= 0) return 0;
    if (w) *w = pw;
    if (h) *h = ph;
    return 1;
}

int okay_picture_write_png(const char* path, int width, int height, const unsigned char* rgba) {
    return Guard([&] {
        if (!path || !*path || !rgba) return Fail(OKAY_ERR_ARGUMENT, "a file and the pixels");
        if (width < 1 || height < 1 || width > 16384 || height > 16384) return Fail(OKAY_ERR_ARGUMENT, "1 to 16384 pixels on each side");
        std::error_code ec;
        const fs::path out = fs::u8path(path);
        if (out.has_parent_path()) fs::create_directories(out.parent_path(), ec);
        return okay::ImageWrite::WritePNG(path, width, height, 4, rgba) ? (int)OKAY_OK : Fail(OKAY_ERR, std::string("could not write ") + path);
    });
}

// ---- sprites ----------------------------------------------------------------------------------------------------------------

int okay_sprite_add_picture(okay_engine* e, const char* picture) {
    return Guard([&] {
        okay::capi::Editor2D x;
        if (!okay::capi::Editor2DOf(e, x)) return (int)OKAY_ERR_ARGUMENT;
        if (!picture || !*picture) return Fail(OKAY_ERR_ARGUMENT, "no picture");
        int pw = 0, ph = 0;
        if (!PictureSize(*x.v2d, *x.ed, picture, pw, ph)) return Fail(OKAY_ERR, std::string("not a picture this engine can read: ") + picture);
        const std::string name = SceneName(*x.ed, Resolve(*x.v2d, *x.ed, picture));
        return Step(x, "Add Picture", [&] {
            std::string base = fs::u8path(name).stem().u8string();
            GameObject* go = x.ed->scene().CreateGameObject(base.empty() ? "Sprite" : base);
            auto* sr = go->AddComponent<okay::SpriteRenderer>();
            sr->texture = name;
            sr->size = SpriteSizeFor(pw, ph);
            // a small picture is pixel art: crisp, not blurred, when it is drawn big
            sr->texFilter = std::max(pw, ph) <= 256 ? okay::SpriteRenderer::TexFilter::Pixel : okay::SpriteRenderer::TexFilter::Smooth;
            const okay::Vec3 at = x.ed->camTarget;
            const oked::toolbar::State& snap = oked::toolbar::Current();
            auto place = [&](float v) { return snap.snap && snap.snapSize > 0.0f ? std::round(v / snap.snapSize) * snap.snapSize : v; };
            go->transform->localPosition = {place(at.x), place(at.y), 0.0f};
            x.ed->Select(go);
            return (int)OKAY_OK;
        });
    });
}

int okay_sprite_set_picture(okay_engine* e, const char* object, const char* picture) {
    return Guard([&] {
        okay::capi::Editor2D x;
        if (!okay::capi::Editor2DOf(e, x)) return (int)OKAY_ERR_ARGUMENT;
        GameObject* go = ObjectOf(x, object);
        if (!go) return (int)OKAY_ERR_NOT_FOUND;
        auto* sr = go->GetComponent<okay::SpriteRenderer>();
        if (!sr) return Fail(OKAY_ERR_ARGUMENT, go->name + " is not a sprite");
        if (!picture || !*picture) return Fail(OKAY_ERR_ARGUMENT, "no picture");
        int pw = 0, ph = 0;
        if (!PictureSize(*x.v2d, *x.ed, picture, pw, ph)) return Fail(OKAY_ERR, std::string("not a picture this engine can read: ") + picture);
        const std::string name = SceneName(*x.ed, Resolve(*x.v2d, *x.ed, picture));
        return Step(x, "Change Picture", [&] {
            sr->texture = name;
            sr->uvMin = {0, 0};
            sr->uvMax = {1, 1};
            // the same height, the picture's shape
            sr->size = {std::fabs(sr->size.y) * (float)pw / (float)ph, std::fabs(sr->size.y)};
            sr->texFilter = std::max(pw, ph) <= 256 ? okay::SpriteRenderer::TexFilter::Pixel : okay::SpriteRenderer::TexFilter::Smooth;
            if (auto* an = go->GetComponent<okay::SpriteAnimator>()) go->RemoveComponent(an);   // its frames were the old picture's
            return (int)OKAY_OK;
        });
    });
}

int okay_sprite_order(okay_engine* e, const char* object, int how) {
    return Guard([&] {
        okay::capi::Editor2D x;
        if (!okay::capi::Editor2DOf(e, x)) return (int)OKAY_ERR_ARGUMENT;
        if (how < OKAY_ORDER_BACK || how > OKAY_ORDER_FRONT) return Fail(OKAY_ERR_ARGUMENT, "how: OKAY_ORDER_BACK to OKAY_ORDER_FRONT");
        GameObject* go = ObjectOf(x, object);
        if (!go) return (int)OKAY_ERR_NOT_FOUND;
        auto* sr = go->GetComponent<okay::SpriteRenderer>();
        if (!sr) return Fail(OKAY_ERR_ARGUMENT, go->name + " is not a sprite");
        // the others in its sorting layer
        bool any = false;
        int lo = INT_MAX, hi = INT_MIN, nextUp = INT_MAX, nextDown = INT_MIN;
        for (const auto& up : x.ed->scene().Objects()) {
            auto* o = up && up.get() != go ? up->GetComponent<okay::SpriteRenderer>() : nullptr;
            if (!o || o->sortingLayer != sr->sortingLayer) continue;
            any = true;
            lo = std::min(lo, o->sortOrder);
            hi = std::max(hi, o->sortOrder);
            if (o->sortOrder >= sr->sortOrder) nextUp = std::min(nextUp, o->sortOrder);
            if (o->sortOrder <= sr->sortOrder) nextDown = std::max(nextDown, o->sortOrder);
        }
        int to = sr->sortOrder;
        if (any) {
            if (how == OKAY_ORDER_FRONT && hi >= sr->sortOrder) to = hi + 1;
            else if (how == OKAY_ORDER_BACK && lo <= sr->sortOrder) to = lo - 1;
            else if (how == OKAY_ORDER_FORWARD && nextUp != INT_MAX) to = nextUp + 1;
            else if (how == OKAY_ORDER_BACKWARD && nextDown != INT_MIN) to = nextDown - 1;
        }
        if (to == sr->sortOrder) return (int)OKAY_OK;   // already there: no step
        return Step(x, how == OKAY_ORDER_FRONT || how == OKAY_ORDER_FORWARD ? "Bring In Front" : "Send Behind", [&] {
            sr->sortOrder = to;
            return (int)OKAY_OK;
        });
    });
}

int okay_sprite_make(okay_engine* e, const char* object, int what) {
    return Guard([&] {
        okay::capi::Editor2D x;
        if (!okay::capi::Editor2DOf(e, x)) return (int)OKAY_ERR_ARGUMENT;
        if (what < OKAY_MAKE_SOLID || what > OKAY_MAKE_STILL) return Fail(OKAY_ERR_ARGUMENT, "what: OKAY_MAKE_SOLID to OKAY_MAKE_STILL");
        GameObject* go = ObjectOf(x, object);
        if (!go) return (int)OKAY_ERR_NOT_FOUND;
        const bool map = go->GetComponent<okay::Tilemap>() != nullptr;
        if (!map && !go->GetComponent<okay::SpriteRenderer>()) return Fail(OKAY_ERR_ARGUMENT, go->name + " is not a sprite or a tile map");
        if (map && what == OKAY_MAKE_FALL) return Fail(OKAY_ERR_REFUSED, "a tile map is the level: it does not fall (make it solid instead)");
        static const char* const kNames[] = {"", "Make It Solid", "Make It Fall", "Make It Not Solid", "Stop It Falling"};
        return Step(x, kNames[what], [&] {
            auto* rb = go->GetComponent<okay::Rigidbody2D>();
            if (map) {
                auto* tc = go->GetComponent<okay::TilemapCollider2D>();
                if (what == OKAY_MAKE_SOLID && !tc) go->AddComponent<okay::TilemapCollider2D>();
                if (what == OKAY_MAKE_NOT_SOLID && tc) go->RemoveComponent(tc);
                return (int)OKAY_OK;
            }
            if (what == OKAY_MAKE_SOLID || what == OKAY_MAKE_FALL) {
                if (!go->GetComponent<okay::Collider2D>()) {
                    go->AddComponent<okay::BoxCollider2D>();
                    okay::FitColliders(go, false);   // the box is the sprite's size
                }
                if (what == OKAY_MAKE_FALL) {
                    if (!rb) rb = go->AddComponent<okay::Rigidbody2D>();
                    rb->bodyType = okay::Rigidbody2D::BodyType::Dynamic;
                    if (rb->gravityScale <= 0.0f) rb->gravityScale = 1.0f;
                } else if (rb && rb->bodyType != okay::Rigidbody2D::BodyType::Static) {
                    rb->bodyType = okay::Rigidbody2D::BodyType::Static;   // solid and still: it no longer falls
                }
            } else if (what == OKAY_MAKE_NOT_SOLID) {
                if (rb) go->RemoveComponent(rb);
                while (auto* c = go->GetComponent<okay::Collider2D>())
                    if (!go->RemoveComponent(c)) break;
            } else if (rb) {   // OKAY_MAKE_STILL: it stays solid and stops falling
                rb->bodyType = okay::Rigidbody2D::BodyType::Static;
            }
            return (int)OKAY_OK;
        });
    });
}

int okay_sprite_animate(okay_engine* e, const char* object, int columns, int rows, int count, float fps, int loop) {
    return Guard([&] {
        okay::capi::Editor2D x;
        if (!okay::capi::Editor2DOf(e, x)) return (int)OKAY_ERR_ARGUMENT;
        GameObject* go = ObjectOf(x, object);
        if (!go) return (int)OKAY_ERR_NOT_FOUND;
        auto* sr = go->GetComponent<okay::SpriteRenderer>();
        if (!sr) return Fail(OKAY_ERR_ARGUMENT, go->name + " is not a sprite");
        if (columns < 0 || columns > 1024 || rows < 0 || rows > 1024 || count < 0 || !(fps >= 0.0f && fps <= 120.0f))
            return Fail(OKAY_ERR_ARGUMENT, "columns and rows 0 to 1024, count 0 or more, fps 0 to 120");
        if (columns > 0 && sr->texture.empty()) return Fail(OKAY_ERR_REFUSED, "give the sprite a picture (a sprite sheet) first");
        int pw = 0, ph = 0;
        const bool sized = !sr->texture.empty() && PictureSize(*x.v2d, *x.ed, sr->texture, pw, ph);
        return Step(x, columns > 0 ? "Animate" : "Stop Animating", [&] {
            auto* an = go->GetComponent<okay::SpriteAnimator>();
            if (columns == 0) {
                if (an) go->RemoveComponent(an);
                sr->uvMin = {0, 0};
                sr->uvMax = {1, 1};
                if (sized) sr->size = {std::fabs(sr->size.y) * (float)pw / (float)ph, std::fabs(sr->size.y)};
                return (int)OKAY_OK;
            }
            if (!an) an = go->AddComponent<okay::SpriteAnimator>();
            const int r = std::max(1, rows);
            an->frames.clear();
            an->atlasColumns = columns;
            an->atlasRows = r;
            an->atlasCount = std::min(count, columns * r);
            an->fps = fps;
            an->loop = loop != 0;
            an->playing = true;
            okay::SpriteAnimator::AtlasCell(0, columns, r, sr->uvMin, sr->uvMax);   // the first frame shows in the editor
            // one frame's shape, at the sprite's height
            if (sized) sr->size = {std::fabs(sr->size.y) * ((float)pw / columns) / ((float)ph / r), std::fabs(sr->size.y)};
            return (int)OKAY_OK;
        });
    });
}

// ---- the view ---------------------------------------------------------------------------------------------------------------

int okay_view_preview(okay_engine* e, float seconds) {
    okay::capi::Editor2D x;
    if (!okay::capi::Editor2DOf(e, x)) return OKAY_ERR_ARGUMENT;
    x.v2d->previewSeconds = std::isfinite(seconds) && seconds >= 0.0f ? seconds : -1.0f;
    return OKAY_OK;
}

int okay_view_layer(okay_engine* e, int layer, int flags) {
    okay::capi::Editor2D x;
    if (!okay::capi::Editor2DOf(e, x)) return -1;
    if (flags >= 0) {
        if (flags & ~(OKAY_LAYER_HIDDEN | OKAY_LAYER_LOCKED)) { Fail(OKAY_ERR_ARGUMENT, "flags: OKAY_LAYER_HIDDEN and OKAY_LAYER_LOCKED"); return -1; }
        if (flags) x.v2d->layers[layer] = flags; else x.v2d->layers.erase(layer);
        // a hidden or locked layer's object cannot stay selected (it could not be tapped)
        if (GameObject* sel = x.ed->selected()) {
            auto* sr = sel->GetComponent<okay::SpriteRenderer>();
            const int its = sel->GetComponent<okay::Tilemap>() ? OKAY_LAYER_TILE_MAPS : sr ? sr->sortingLayer : INT_MIN;
            if (its == layer && flags) x.ed->Select(nullptr);
        }
    }
    return LayerFlags(*x.v2d, layer);
}

// ---- tile maps ----------------------------------------------------------------------------------------------------------------

int okay_tilemap_add(okay_engine* e, const char* tileset, int columns, int rows, int width, int height) {
    return Guard([&] {
        okay::capi::Editor2D x;
        if (!okay::capi::Editor2DOf(e, x)) return (int)OKAY_ERR_ARGUMENT;
        if (width < 1 || height < 1 || width > 1024 || height > 1024) return Fail(OKAY_ERR_ARGUMENT, "a tile map is 1 to 1024 tiles each way");
        if (columns < 1 || rows < 1 || columns > 4096 || rows > 4096) return Fail(OKAY_ERR_ARGUMENT, "the tile set is 1 to 4096 tiles each way");
        std::string set;
        if (tileset && *tileset) {
            int pw = 0, ph = 0;
            if (!PictureSize(*x.v2d, *x.ed, tileset, pw, ph)) return Fail(OKAY_ERR, std::string("not a picture this engine can read: ") + tileset);
            set = SceneName(*x.ed, Resolve(*x.v2d, *x.ed, tileset));
        }
        return Step(x, "Add Tile Map", [&] {
            GameObject* go = x.ed->scene().CreateGameObject("Tile Map");
            auto* tm = go->AddComponent<okay::Tilemap>();
            tm->tileSize = 1.0f;
            tm->tileset = set;
            tm->tileColumns = columns;
            tm->tileRows = rows;
            tm->Resize(width, height);
            // its middle where the camera looks, its corner on a whole unit
            const okay::Vec3 at = x.ed->camTarget;
            go->transform->localPosition = {std::round(at.x - width * 0.5f), std::round(at.y - height * 0.5f), 0.0f};
            x.ed->Select(go);
            return (int)OKAY_OK;
        });
    });
}

int okay_tilemap_info(okay_engine* e, const char* object, int out[4], float* tile_size) {
    return Guard([&] {
        okay::capi::Editor2D x;
        if (!okay::capi::Editor2DOf(e, x)) return (int)OKAY_ERR_ARGUMENT;
        if (!out) return Fail(OKAY_ERR_ARGUMENT, "null out");
        int code = OKAY_OK;
        okay::Tilemap* tm = MapOf(x, object, code);
        if (!tm) return code;
        out[0] = tm->Width();
        out[1] = tm->Height();
        out[2] = std::max(1, tm->tileColumns);
        out[3] = std::max(1, tm->tileRows);
        if (tile_size) *tile_size = tm->tileSize;
        return (int)OKAY_OK;
    });
}

int okay_tilemap_tiles(okay_engine* e, const char* object, int* out, int cap) {
    int n = -1;
    const int r = Guard([&] {
        okay::capi::Editor2D x;
        if (!okay::capi::Editor2DOf(e, x)) return (int)OKAY_ERR_ARGUMENT;
        int code = OKAY_OK;
        okay::Tilemap* tm = MapOf(x, object, code);
        if (!tm) return code;
        const std::vector<int>& t = tm->Tiles();
        n = (int)t.size();
        if (out && cap > 0)
            for (int i = 0; i < std::min(n, cap); ++i) out[i] = (t[(std::size_t)i] & OKAY_TILE_ID_MASK) | (tm->TileFlags()[(std::size_t)i] << OKAY_TILE_TURN_SHIFT);
        return (int)OKAY_OK;
    });
    return r == OKAY_OK ? n : -1;
}

int okay_tilemap_cell_at(okay_engine* e, const char* object, float x, float y, int out[2]) {
    return Guard([&] {
        okay::capi::Editor2D z;
        if (!okay::capi::Editor2DOf(e, z)) return (int)OKAY_ERR_ARGUMENT;
        if (!out) return Fail(OKAY_ERR_ARGUMENT, "null out");
        int code = OKAY_OK;
        okay::Tilemap* tm = MapOf(z, object, code);
        if (!tm) return code;
        float wx, wy;
        const float pz = tm->transform ? tm->transform->Position().z : 0.0f;
        if (!OnPlane(z.frame, x, y, pz, wx, wy)) return Fail(OKAY_ERR_NOT_FOUND, "that point does not look at the tile map");
        tm->WorldToCell({wx, wy, pz}, out[0], out[1]);
        return (int)OKAY_OK;
    });
}

int okay_tilemap_cell_quad(okay_engine* e, const char* object, int x0, int y0, int x1, int y1, float out[8]) {
    return Guard([&] {
        okay::capi::Editor2D z;
        if (!okay::capi::Editor2DOf(e, z)) return (int)OKAY_ERR_ARGUMENT;
        if (!out) return Fail(OKAY_ERR_ARGUMENT, "null out");
        int code = OKAY_OK;
        okay::Tilemap* tm = MapOf(z, object, code);
        if (!tm) return code;
        return CellsScreen(*tm, z.frame, x0, y0, x1, y1, out) ? (int)OKAY_OK : Fail(OKAY_ERR_NOT_FOUND, "those cells are behind the camera");
    });
}

int okay_tilemap_paint_begin(okay_engine* e, const char* object) {
    return Guard([&] {
        okay::capi::Editor2D x;
        if (!okay::capi::Editor2DOf(e, x)) return (int)OKAY_ERR_ARGUMENT;
        if (x.v2d->painting) return Fail(OKAY_ERR_REFUSED, "a stroke is already going (okay_tilemap_paint_end ends it)");
        if (x.ed->isPlaying()) return Fail(OKAY_ERR_REFUSED, "the game is playing: stop it to paint");
        int code = OKAY_OK;
        okay::Tilemap* tm = MapOf(x, object, code);
        if (!tm) return code;
        x.v2d->painting = true;
        x.v2d->paintObject = tm->gameObject->Guid();
        x.v2d->paintBefore = tm->Tiles();
        x.v2d->paintBeforeFlags = tm->TileFlags();
        for (int& g : x.v2d->paintGrown) g = 0;
        x.host->BeginEdit("Paint Tiles");   // the whole stroke is one step
        return (int)OKAY_OK;
    });
}

int okay_tilemap_paint(okay_engine* e, const int* cells, int count) {
    int changed = -1;
    const int r = Guard([&] {
        okay::capi::Editor2D x;
        if (!okay::capi::Editor2DOf(e, x)) return (int)OKAY_ERR_ARGUMENT;
        if (!x.v2d->painting) return Fail(OKAY_ERR_ARGUMENT, "no stroke (okay_tilemap_paint_begin starts one)");
        if (count < 0 || (count > 0 && !cells)) return Fail(OKAY_ERR_ARGUMENT, "cells: count x, y, id triples");
        okay::automation::Error err;
        GameObject* go = okay::automation::FindObject(x.ed->scene(), x.v2d->paintObject, err);
        okay::Tilemap* tm = go ? go->GetComponent<okay::Tilemap>() : nullptr;
        if (!tm) return Fail(OKAY_ERR_NOT_FOUND, "the tile map is gone");
        changed = 0;
        for (int i = 0; i < count; ++i) {
            const int cx = cells[i * 3], cy = cells[i * 3 + 1], raw = std::max(0, cells[i * 3 + 2]);
            const int id = raw & OKAY_TILE_ID_MASK, turn = id ? (raw >> OKAY_TILE_TURN_SHIFT) & okay::Tilemap::kTileFlagMask : 0;
            if (!tm->InBounds(cx, cy) || (tm->GetTile(cx, cy) == id && tm->GetTileFlags(cx, cy) == turn)) continue;
            tm->SetTileTurned(cx, cy, id, turn);
            ++changed;
        }
        return (int)OKAY_OK;
    });
    return r == OKAY_OK ? changed : -1;
}

int okay_tilemap_paint_end(okay_engine* e, int keep) {
    return Guard([&] {
        okay::capi::Editor2D x;
        if (!okay::capi::Editor2DOf(e, x)) return (int)OKAY_ERR_ARGUMENT;
        if (!x.v2d->painting) return Fail(OKAY_ERR_ARGUMENT, "no stroke");
        x.v2d->painting = false;
        if (!keep) {   // the map goes back as it was (its size too), so the step records nothing
            okay::automation::Error err;
            GameObject* go = okay::automation::FindObject(x.ed->scene(), x.v2d->paintObject, err);
            if (okay::Tilemap* tm = go ? go->GetComponent<okay::Tilemap>() : nullptr) {
                const int* g = x.v2d->paintGrown;
                if (g[0] || g[1] || g[2] || g[3]) ReframeMap(*tm, -g[0], -g[1], -g[2], -g[3]);
                if (x.v2d->paintBefore.size() == tm->Tiles().size())
                    for (int i = 0; i < (int)x.v2d->paintBefore.size(); ++i)
                        tm->SetTileTurned(i % tm->Width(), i / tm->Width(), x.v2d->paintBefore[(std::size_t)i],
                                          i < (int)x.v2d->paintBeforeFlags.size() ? x.v2d->paintBeforeFlags[(std::size_t)i] : 0);
            }
        }
        x.v2d->paintBefore.clear();
        x.v2d->paintBeforeFlags.clear();
        x.host->EndEdit(true);
        return (int)OKAY_OK;
    });
}

int okay_tilemap_resize(okay_engine* e, const char* object, int width, int height) {
    return Guard([&] {
        okay::capi::Editor2D x;
        if (!okay::capi::Editor2DOf(e, x)) return (int)OKAY_ERR_ARGUMENT;
        if (width < 1 || height < 1 || width > 1024 || height > 1024) return Fail(OKAY_ERR_ARGUMENT, "a tile map is 1 to 1024 tiles each way");
        int code = OKAY_OK;
        okay::Tilemap* tm = MapOf(x, object, code);
        if (!tm) return code;
        if (tm->Width() == width && tm->Height() == height) return (int)OKAY_OK;
        return Step(x, "Resize Tile Map", [&] {
            tm->ResizeKeep(width, height);
            return (int)OKAY_OK;
        });
    });
}

int okay_tilemap_grow(okay_engine* e, const char* object, int left, int down, int right, int up) {
    return Guard([&] {
        okay::capi::Editor2D x;
        if (!okay::capi::Editor2DOf(e, x)) return (int)OKAY_ERR_ARGUMENT;
        int code = OKAY_OK;
        okay::Tilemap* tm = MapOf(x, object, code);
        if (!tm) return code;
        if (left < 0 || down < 0 || right < 0 || up < 0) return Fail(OKAY_ERR_ARGUMENT, "grow by 0 or more tiles on each side");
        if (!left && !down && !right && !up) return (int)OKAY_OK;
        if ((long long)tm->Width() + left + right > 1024 || (long long)tm->Height() + down + up > 1024)
            return Fail(OKAY_ERR_REFUSED, "a tile map is 1 to 1024 tiles each way");
        if (x.v2d->painting) {   // inside a stroke: part of the stroke's one undo step
            if (tm->gameObject->Guid() != x.v2d->paintObject) return Fail(OKAY_ERR_REFUSED, "a stroke is going on another tile map");
            ReframeMap(*tm, left, down, right, up);
            x.v2d->paintGrown[0] += left; x.v2d->paintGrown[1] += down; x.v2d->paintGrown[2] += right; x.v2d->paintGrown[3] += up;
            return (int)OKAY_OK;
        }
        return Step(x, "Grow Tile Map", [&] {
            ReframeMap(*tm, left, down, right, up);
            return (int)OKAY_OK;
        });
    });
}

int okay_tilemap_list(okay_engine* e, char* out, int cap) {
    int n = -1;
    const int r = Guard([&] {
        okay::capi::Editor2D x;
        if (!okay::capi::Editor2DOf(e, x)) return (int)OKAY_ERR_ARGUMENT;
        std::string text;
        for (const auto& up : x.ed->scene().Objects()) {   // the drawing order: the first is drawn first, so it is at the back
            if (!up || up->IsDestroyed() || !up->GetComponent<okay::Tilemap>()) continue;
            text += up->Guid() + "\t" + up->name + "\t" + (x.v2d->hiddenMaps.count(up->Guid()) ? "1" : "0") + "\n";
        }
        n = (int)text.size();
        if (out && cap > 0) std::snprintf(out, (std::size_t)cap, "%s", text.c_str());
        return (int)OKAY_OK;
    });
    return r == OKAY_OK ? n : -1;
}

int okay_tilemap_order(okay_engine* e, const char* object, int dir) {
    return Guard([&] {
        okay::capi::Editor2D x;
        if (!okay::capi::Editor2DOf(e, x)) return (int)OKAY_ERR_ARGUMENT;
        if (dir != -1 && dir != 1) return Fail(OKAY_ERR_ARGUMENT, "dir is -1 (back) or 1 (front)");
        int code = OKAY_OK;
        okay::Tilemap* tm = MapOf(x, object, code);
        if (!tm) return code;
        GameObject* me = tm->gameObject;
        GameObject* next = nullptr;
        const auto& all = x.ed->scene().Objects();
        int at = -1;
        for (int i = 0; i < (int)all.size(); ++i) if (all[(std::size_t)i].get() == me) at = i;
        for (int i = at + dir; at >= 0 && i >= 0 && i < (int)all.size() && !next; i += dir)
            if (all[(std::size_t)i]->GetComponent<okay::Tilemap>() && !all[(std::size_t)i]->IsDestroyed()) next = all[(std::size_t)i].get();
        if (!next) return Fail(OKAY_ERR_REFUSED, dir < 0 ? "it is already the furthest back" : "it is already the furthest front");
        if ((me->transform ? me->transform->Parent() : nullptr) != (next->transform ? next->transform->Parent() : nullptr))
            return Fail(OKAY_ERR_REFUSED, "the two tile maps are in different groups");
        return Step(x, dir < 0 ? "Move Tile Map Back" : "Move Tile Map Forward", [&] {
            x.ed->scene().ReorderSibling(me, next, dir > 0);
            return (int)OKAY_OK;
        });
    });
}

int okay_tilemap_hidden(okay_engine* e, const char* object, int hidden) {
    int result = -1;
    Guard([&] {
        okay::capi::Editor2D x;
        if (!okay::capi::Editor2DOf(e, x)) return (int)OKAY_ERR_ARGUMENT;
        int code = OKAY_OK;
        okay::Tilemap* tm = MapOf(x, object, code);
        if (!tm) return code;
        const std::string id = tm->gameObject->Guid();
        if (hidden >= 0) {
            if (hidden) x.v2d->hiddenMaps.insert(id); else x.v2d->hiddenMaps.erase(id);
            if (hidden && x.ed->selected() == tm->gameObject) x.ed->Select(nullptr);   // it cannot be tapped, so it cannot stay selected
        }
        result = x.v2d->hiddenMaps.count(id) ? 1 : 0;
        return (int)OKAY_OK;
    });
    return result;
}

// ---- animation clips -----------------------------------------------------------------------------------------------------------

namespace {
/// The text a sprite's clips are read and set as: the clip that plays at the start (may be empty) on the first line, then one
/// line a clip: name, row, first frame, how many frames (0 = to the end of the row), frames a second, loop (0 or 1), tab apart.
std::string ClipsText(const okay::SpriteAnimator& an) {
    std::string t = an.startClip + "\n";
    for (const okay::SpriteClip& c : an.clips) {
        char nums[96];
        std::snprintf(nums, sizeof nums, "\t%d\t%d\t%d\t%g\t%d\n", c.row, c.firstFrame, c.frameCount, (double)c.fps, c.loop ? 1 : 0);
        t += c.name + nums;
    }
    return t;
}
}  // namespace

int okay_sprite_clips(okay_engine* e, const char* object, char* out, int cap) {
    int n = -1;
    const int r = Guard([&] {
        okay::capi::Editor2D x;
        if (!okay::capi::Editor2DOf(e, x)) return (int)OKAY_ERR_ARGUMENT;
        GameObject* go = ObjectOf(x, object);
        if (!go) return (int)OKAY_ERR_NOT_FOUND;
        auto* an = go->GetComponent<okay::SpriteAnimator>();
        const std::string t = an ? ClipsText(*an) : std::string("\n");
        n = (int)t.size();
        if (out && cap > 0) std::snprintf(out, (std::size_t)cap, "%s", t.c_str());
        return (int)OKAY_OK;
    });
    return r == OKAY_OK ? n : -1;
}

int okay_sprite_set_clips(okay_engine* e, const char* object, const char* text) {
    return Guard([&] {
        okay::capi::Editor2D x;
        if (!okay::capi::Editor2DOf(e, x)) return (int)OKAY_ERR_ARGUMENT;
        if (!text) return Fail(OKAY_ERR_ARGUMENT, "null text");
        GameObject* go = ObjectOf(x, object);
        if (!go) return (int)OKAY_ERR_NOT_FOUND;
        auto* an = go->GetComponent<okay::SpriteAnimator>();
        if (!an || an->atlasColumns <= 0) return Fail(OKAY_ERR_REFUSED, "animate the sprite sheet first (okay_sprite_animate)");
        std::string start;
        std::vector<okay::SpriteClip> clips;
        std::istringstream in(text);
        std::string line;
        bool first = true;
        while (std::getline(in, line)) {
            if (first) { first = false; start = line; continue; }
            if (line.empty()) continue;
            std::vector<std::string> f;
            std::size_t from = 0;
            for (;;) {
                const std::size_t tab = line.find('\t', from);
                f.push_back(line.substr(from, tab == std::string::npos ? std::string::npos : tab - from));
                if (tab == std::string::npos) break;
                from = tab + 1;
            }
            if (f.size() != 6) return Fail(OKAY_ERR_ARGUMENT, "a clip line is: name, row, first frame, frames, speed, loop (tab apart)");
            okay::SpriteClip c;
            c.name = f[0];
            if (c.name.empty() || c.name.size() > 40 || c.name.find_first_of("\t\n\r\"") != std::string::npos)
                return Fail(OKAY_ERR_ARGUMENT, "a clip's name is 1 to 40 characters with no quotes or tabs");
            for (const okay::SpriteClip& o : clips)
                if (o.name == c.name) return Fail(OKAY_ERR_ARGUMENT, "two clips are called " + c.name);
            c.row = std::atoi(f[1].c_str());
            c.firstFrame = std::atoi(f[2].c_str());
            c.frameCount = std::atoi(f[3].c_str());
            c.fps = (float)std::atof(f[4].c_str());
            c.loop = std::atoi(f[5].c_str()) != 0;
            if (c.row < 0 || c.row >= std::max(1, an->atlasRows) || c.firstFrame < 0 || c.firstFrame >= an->atlasColumns || c.frameCount < 0 ||
                !(c.fps >= 0.0f && c.fps <= 120.0f))
                return Fail(OKAY_ERR_ARGUMENT, "a clip's row and first frame must be on the sheet, its speed 0 to 120");
            clips.push_back(std::move(c));
            if (clips.size() > 64) return Fail(OKAY_ERR_ARGUMENT, "at most 64 clips");
        }
        if (!start.empty()) {
            bool known = false;
            for (const okay::SpriteClip& c : clips) known = known || c.name == start;
            if (!known) return Fail(OKAY_ERR_ARGUMENT, "the clip that plays at the start is not in the list");
        }
        return Step(x, "Edit Animation Clips", [&] {
            an->clips = std::move(clips);
            an->startClip = start;
            return (int)OKAY_OK;
        });
    });
}

// ---- the game camera ----------------------------------------------------------------------------------------------------------

int okay_camera2d_bounds(okay_engine* e, int on) {
    return Guard([&] {
        okay::capi::Editor2D x;
        if (!okay::capi::Editor2DOf(e, x)) return (int)OKAY_ERR_ARGUMENT;
        okay::Camera* cam = sv::GameCamera(x.ed->scene());
        if (!cam || !cam->gameObject) return Fail(OKAY_ERR_NOT_FOUND, "the scene has no game camera");
        GameObject* camObj = cam->gameObject;
        okay::Vec2 lo, hi;
        if (on && !LevelBox(x.ed->scene(), lo, hi)) return Fail(OKAY_ERR_NOT_FOUND, "the level is empty: add tiles or sprites first");
        return Step(x, on ? "Keep Camera Inside" : "Free Camera", [&] {
            auto* cf = camObj->GetComponent<okay::CameraFollow>();
            if (!on) {
                if (cf) cf->keepInside = false;
                return (int)OKAY_OK;
            }
            if (!cf) {   // follow the player (the object a 2D controller moves), as the 2D starters do
                cf = camObj->AddComponent<okay::CameraFollow>();
                cf->targetName = x.ed->scene().Find("Player") ? "Player" : "";
            }
            cf->keepInside = true;
            cf->boundsMin = lo;
            cf->boundsMax = hi;
            return (int)OKAY_OK;
        });
    });
}

}  // extern "C"
