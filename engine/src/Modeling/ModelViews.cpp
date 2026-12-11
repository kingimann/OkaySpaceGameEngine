// ModelViews.cpp: one model drawn flat from fixed sides, outlines from pictures and text, and outline comparison
// (see ModelViews.hpp for the method).
#include "okay/Modeling/ModelViews.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>

namespace okay::modeling {

namespace {

const Color kBackground{0.92f, 0.93f, 0.95f, 1.0f};

Vec3 Unit(const Vec3& v) {
    const float l = v.Magnitude();
    return l > 1e-20f ? v * (1.0f / l) : Vec3{0, 0, 1};
}

// The viewer's forward (into the model), right and up for a side.
void Axes(ViewSide s, Vec3& f, Vec3& r, Vec3& u) {
    switch (s) {
        case ViewSide::Front:  f = {0, 0, -1}; r = {1, 0, 0};  u = {0, 1, 0}; break;
        case ViewSide::Back:   f = {0, 0, 1};  r = {-1, 0, 0}; u = {0, 1, 0}; break;
        case ViewSide::Right:  f = {-1, 0, 0}; r = {0, 0, -1}; u = {0, 1, 0}; break;
        case ViewSide::Left:   f = {1, 0, 0};  r = {0, 0, 1};  u = {0, 1, 0}; break;
        case ViewSide::Top:    f = {0, -1, 0}; r = {1, 0, 0};  u = {0, 0, -1}; break;
        case ViewSide::Bottom: f = {0, 1, 0};  r = {1, 0, 0};  u = {0, 0, 1}; break;
        default: {
            // From the front, right and above: the usual corner look at a prop.
            f = Unit(Vec3{-1.0f, -0.8f, -1.0f});
            const Vec3 up{0, 1, 0};
            u = Unit(up - f * Vec3::Dot(up, f));
            r = Vec3::Cross(f, u);
            break;
        }
    }
}

Color FaceColour(const Mesh& m, int t) {
    if (m.HasFaceColors()) return m.triColors[(std::size_t)t];
    if (m.HasSlots() && m.triSlot[(std::size_t)t] >= 0 && m.triSlot[(std::size_t)t] < (int)m.slotColors.size()) return m.slotColors[(std::size_t)m.triSlot[(std::size_t)t]];
    if (m.HasVertexColors()) {
        Color c{0, 0, 0, 1};
        for (int k = 0; k < 3; ++k) {
            const Color v = m.vertexColors[(std::size_t)m.triangles[(std::size_t)t * 3 + k]];
            c.r += v.r / 3; c.g += v.g / 3; c.b += v.b / 3;
        }
        return c;
    }
    return Color{0.78f, 0.78f, 0.80f, 1.0f};
}

// Crop an outline to its covered bounds and sample it onto an n x n grid (cell centres, nearest cell).
std::vector<std::uint8_t> Normalised(const ModelView& v, int n, float& aspect) {
    int x0 = v.width, y0 = v.height, x1 = -1, y1 = -1;
    for (int y = 0; y < v.height; ++y)
        for (int x = 0; x < v.width; ++x)
            if (v.covered[(std::size_t)y * v.width + x]) { x0 = std::min(x0, x); y0 = std::min(y0, y); x1 = std::max(x1, x); y1 = std::max(y1, y); }
    std::vector<std::uint8_t> out((std::size_t)n * n, 0);
    if (x1 < 0) { aspect = 0; return out; }
    const int w = x1 - x0 + 1, h = y1 - y0 + 1;
    aspect = (float)w / (float)h;
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            const int sx = x0 + std::min(w - 1, (int)((x + 0.5f) * w / n));
            const int sy = y0 + std::min(h - 1, (int)((y + 0.5f) * h / n));
            out[(std::size_t)y * n + x] = v.covered[(std::size_t)sy * v.width + sx];
        }
    return out;
}

} // namespace

const char* ViewSideName(ViewSide s) {
    switch (s) {
        case ViewSide::Front:  return "front";
        case ViewSide::Back:   return "back";
        case ViewSide::Right:  return "right";
        case ViewSide::Left:   return "left";
        case ViewSide::Top:    return "top";
        case ViewSide::Bottom: return "bottom";
        default:               return "corner";
    }
}
bool ViewSideFromName(const std::string& name, ViewSide& out) {
    std::string w;
    for (char c : name) w += (char)std::tolower((unsigned char)c);
    for (ViewSide s : {ViewSide::Front, ViewSide::Back, ViewSide::Right, ViewSide::Left, ViewSide::Top, ViewSide::Bottom, ViewSide::Corner})
        if (w == ViewSideName(s)) { out = s; return true; }
    return false;
}

ModelView ViewModel(const Mesh& mesh, ViewSide side, int cells) {
    ModelView v;
    v.side = side;
    cells = std::clamp(cells, 8, 1024);
    Vec3 f, r, u;
    Axes(side, f, r, u);
    // The model's extent across (r), up (u) and in depth (f), over the usable triangles' corners.
    float r0 = 1e30f, r1 = -1e30f, u0 = 1e30f, u1 = -1e30f, d0 = 1e30f, d1 = -1e30f;
    for (int t = 0; t < mesh.TriangleCount(); ++t) {
        if (!mesh.TriangleUsable(t)) continue;
        for (int k = 0; k < 3; ++k) {
            const Vec3 p = mesh.vertices[(std::size_t)mesh.triangles[(std::size_t)t * 3 + k]];
            if (!std::isfinite(p.x + p.y + p.z)) continue;
            const float a = Vec3::Dot(p, r), b = Vec3::Dot(p, u), c = Vec3::Dot(p, f);
            r0 = std::min(r0, a); r1 = std::max(r1, a); u0 = std::min(u0, b); u1 = std::max(u1, b); d0 = std::min(d0, c); d1 = std::max(d1, c);
        }
    }
    if (!(r1 >= r0) || !(u1 >= u0)) { v.width = v.height = cells; v.covered.assign((std::size_t)cells * cells, 0); v.depth.assign(v.covered.size(), 0.0f); v.colour.assign(v.covered.size(), kBackground); return v; }
    v.worldWidth = r1 - r0;
    v.worldHeight = u1 - u0;
    const float longest = std::max(v.worldWidth, v.worldHeight);
    v.cell = longest > 1e-12f ? longest / (float)(cells - 2) : 1.0f;
    v.width = std::clamp((int)std::ceil(v.worldWidth / v.cell - 1e-4f) + 2, 3, cells);
    v.height = std::clamp((int)std::ceil(v.worldHeight / v.cell - 1e-4f) + 2, 3, cells);
    const std::size_t n = (std::size_t)v.width * v.height;
    v.covered.assign(n, 0);
    v.depth.assign(n, 1e30f);
    v.colour.assign(n, kBackground);
    // Centre the model in the grid.
    const float originR = (r0 + r1) * 0.5f - v.width * v.cell * 0.5f;
    const float originU = (u0 + u1) * 0.5f + v.height * v.cell * 0.5f;
    const float depthSpan = std::max(d1 - d0, 1e-9f);
    const Vec3 light = Unit(f * -1.0f + u * 0.6f + r * 0.35f);
    for (int t = 0; t < mesh.TriangleCount(); ++t) {
        if (!mesh.TriangleUsable(t)) continue;
        float px[3], py[3], pd[3];
        Vec3 corner[3];
        bool finite = true;
        for (int k = 0; k < 3; ++k) {
            corner[k] = mesh.vertices[(std::size_t)mesh.triangles[(std::size_t)t * 3 + k]];
            if (!std::isfinite(corner[k].x + corner[k].y + corner[k].z)) finite = false;
            px[k] = (Vec3::Dot(corner[k], r) - originR) / v.cell;   // in cells, x to the right
            py[k] = (originU - Vec3::Dot(corner[k], u)) / v.cell;   // in cells, y down
            pd[k] = Vec3::Dot(corner[k], f);
        }
        if (!finite) continue;
        const float area = (px[1] - px[0]) * (py[2] - py[0]) - (px[2] - px[0]) * (py[1] - py[0]);
        if (!(std::fabs(area) > 1e-12f)) continue;   // seen edge-on: covers no cell centre
        Vec3 nrm = Unit(Vec3::Cross(corner[1] - corner[0], corner[2] - corner[0]));
        if (Vec3::Dot(nrm, f) > 0) nrm = nrm * -1.0f;   // two-sided: the side toward the viewer
        const Color base = FaceColour(mesh, t);
        const float lit = 0.3f + 0.7f * std::max(0.0f, Vec3::Dot(nrm, light));
        const Color shaded{base.r * lit, base.g * lit, base.b * lit, 1.0f};
        const int x0 = std::max(0, (int)std::floor(std::min(px[0], std::min(px[1], px[2])))), x1 = std::min(v.width - 1, (int)std::ceil(std::max(px[0], std::max(px[1], px[2]))));
        const int y0 = std::max(0, (int)std::floor(std::min(py[0], std::min(py[1], py[2])))), y1 = std::min(v.height - 1, (int)std::ceil(std::max(py[0], std::max(py[1], py[2]))));
        const float inv = 1.0f / area;
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) {
                const float cx = x + 0.5f, cy = y + 0.5f;
                const float w0 = ((px[1] - cx) * (py[2] - cy) - (px[2] - cx) * (py[1] - cy)) * inv;
                const float w1 = ((px[2] - cx) * (py[0] - cy) - (px[0] - cx) * (py[2] - cy)) * inv;
                const float w2 = 1.0f - w0 - w1;
                if (w0 < -1e-5f || w1 < -1e-5f || w2 < -1e-5f) continue;
                const float d = w0 * pd[0] + w1 * pd[1] + w2 * pd[2];
                const std::size_t at = (std::size_t)y * v.width + x;
                if (d >= v.depth[at]) continue;
                v.depth[at] = d;
                v.covered[at] = 1;
                v.colour[at] = shaded;
            }
    }
    for (std::size_t i = 0; i < n; ++i) {
        if (v.covered[i]) { ++v.coveredCells; v.depth[i] = std::clamp((v.depth[i] - d0) / depthSpan, 0.0f, 1.0f); }
        else v.depth[i] = 0.0f;
    }
    return v;
}

Image ModelView::ToImage(int scale) const {
    scale = std::clamp(scale, 1, 64);
    Image img(width * scale, height * scale);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            const std::size_t at = (std::size_t)y * width + x;
            const Color c = at < colour.size() ? colour[at] : (covered[at] ? Color{0.2f, 0.2f, 0.2f, 1} : kBackground);
            for (int sy = 0; sy < scale; ++sy)
                for (int sx = 0; sx < scale; ++sx) img.SetPixel(x * scale + sx, y * scale + sy, c);
        }
    return img;
}

std::string ViewText(const ModelView& v) {
    static const char kRamp[] = "@%#*+=-:.";   // near to far
    std::string out;
    out.reserve((std::size_t)(v.width + 1) * v.height);
    for (int y = 0; y < v.height; ++y) {
        std::string row;
        for (int x = 0; x < v.width; ++x) {
            const std::size_t at = (std::size_t)y * v.width + x;
            if (!v.covered[at]) { row += ' '; continue; }
            const float d = at < v.depth.size() ? v.depth[at] : 0.0f;
            row += kRamp[std::clamp((int)(d * 8.999f), 0, 8)];
        }
        while (!row.empty() && row.back() == ' ') row.pop_back();
        out += row;
        out += '\n';
    }
    return out;
}

ModelView SilhouetteFromImage(const Image& img, float threshold) {
    ModelView v;
    if (!img.Valid()) return v;
    v.width = img.Width();
    v.height = img.Height();
    v.covered.assign((std::size_t)v.width * v.height, 0);
    bool seeThrough = false;
    for (int y = 0; y < v.height && !seeThrough; ++y)
        for (int x = 0; x < v.width; ++x) if (img.GetPixel(x, y).a < 0.5f) { seeThrough = true; break; }
    const Color corner = img.GetPixel(0, 0);
    threshold = std::isfinite(threshold) ? std::clamp(threshold, 0.0f, 1.0f) : 0.25f;
    for (int y = 0; y < v.height; ++y)
        for (int x = 0; x < v.width; ++x) {
            const Color c = img.GetPixel(x, y);
            const bool on = seeThrough ? c.a >= 0.5f
                                       : std::max(std::fabs(c.r - corner.r), std::max(std::fabs(c.g - corner.g), std::fabs(c.b - corner.b))) > threshold;
            if (on) { v.covered[(std::size_t)y * v.width + x] = 1; ++v.coveredCells; }
        }
    return v;
}

ModelView SilhouetteFromText(const std::vector<std::string>& rows) {
    ModelView v;
    std::size_t w = 0;
    for (const std::string& r : rows) w = std::max(w, r.size());
    if (w == 0 || rows.empty() || w > 4096 || rows.size() > 4096) return v;
    v.width = (int)w;
    v.height = (int)rows.size();
    v.covered.assign(w * rows.size(), 0);
    for (std::size_t y = 0; y < rows.size(); ++y)
        for (std::size_t x = 0; x < rows[y].size(); ++x)
            if (rows[y][x] != ' ' && rows[y][x] != '.') { v.covered[y * w + x] = 1; ++v.coveredCells; }
    return v;
}

SilhouetteMatch CompareSilhouettes(const ModelView& model, const ModelView& reference, int cells) {
    SilhouetteMatch m;
    cells = std::clamp(cells, 8, 512);
    if (model.coveredCells == 0 || reference.coveredCells == 0) return m;
    const std::vector<std::uint8_t> a = Normalised(model, cells, m.aspectModel);
    const std::vector<std::uint8_t> b = Normalised(reference, cells, m.aspectReference);
    int both = 0, either = 0;
    for (std::size_t i = 0; i < a.size(); ++i) { both += a[i] && b[i]; either += a[i] || b[i]; }
    m.overlap = either > 0 ? (float)both / (float)either : 0.0f;
    m.ok = true;
    return m;
}

} // namespace okay::modeling
