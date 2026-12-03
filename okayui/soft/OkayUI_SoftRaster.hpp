#pragma once
// Internal to okay_ui_soft: the pixel routines both the draw-list renderer (OkayUI_Soft.cpp) and the
// software okay::platform::Painter (OkayUI_SoftPainter.cpp) draw with. One implementation of the triangle
// fill rule, texture sampling and source-over blending, so the two cannot drift apart.
#include "okay/UI/OkayUI.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace OkayUI {
namespace soft {
namespace raster {

/// A writable RGBA8 image (top row first).
struct Surface { std::uint8_t* px = nullptr; int w = 0, h = 0; };
/// A readable RGBA8 image and how it is sampled and combined with what is under it.
struct Tex {
    int w = 0, h = 0;
    const std::uint8_t* rgba = nullptr;
    bool linear = false;                               // bilinear instead of nearest
    std::uint8_t modR = 255, modG = 255, modB = 255, modA = 255;   // colour / alpha modulation
};
struct Clip { std::int64_t x0, y0, x1, y1; };          // pixels, [x0, x1) x [y0, y1)

inline bool Ok(float f) { return std::isfinite(f) && std::fabs(f) < 1e6f; }
inline int Div255(int v) { return (v + 127) / 255; }
inline int Clamp255(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }
inline bool SameColor(const DrawVertex& a, const DrawVertex& b) { return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a; }

/// Write one source pixel (already clamped to 0..255). `blend`: source-over; else replace, alpha included.
/// The blend below with two channels in each 32-bit word (see BlendRow): the same bytes.
inline void PutBlendPacked(std::uint8_t* d, std::uint32_t r, std::uint32_t g, std::uint32_t b, std::uint32_t a) {
    const std::uint32_t ia = 255 - a;
    std::uint32_t p; std::memcpy(&p, d, 4);
    std::uint32_t rb = r * a + ((b * a) << 16) + 0x007F007Fu + (p & 0x00FF00FFu) * ia;
    std::uint32_t ga = g * a + 0x007F007Fu + ((p >> 8) & 0x00FF00FFu) * ia;
    rb = ((rb + 0x00010001u + ((rb >> 8) & 0x00FF00FFu)) >> 8) & 0x00FF00FFu;
    ga = (((ga + 0x00010001u + ((ga >> 8) & 0x00FF00FFu)) >> 8) & 0x00FF00FFu) + (a << 16);
    p = rb | (ga << 8);
    std::memcpy(d, &p, 4);
}
inline bool LittleEndian() { const std::uint32_t one = 1; std::uint8_t b0; std::memcpy(&b0, &one, 1); return b0 == 1; }

inline void Put(std::uint8_t* d, int r, int g, int b, int a, bool blend) {
    if (!blend || a == 255) { d[0] = (std::uint8_t)r; d[1] = (std::uint8_t)g; d[2] = (std::uint8_t)b; d[3] = (std::uint8_t)a; return; }
    if (a == 0) return;
    static const bool little = LittleEndian();
    if (little) { PutBlendPacked(d, (std::uint32_t)r, (std::uint32_t)g, (std::uint32_t)b, (std::uint32_t)a); return; }
    d[0] = (std::uint8_t)Div255(r * a + d[0] * (255 - a));
    d[1] = (std::uint8_t)Div255(g * a + d[1] * (255 - a));
    d[2] = (std::uint8_t)Div255(b * a + d[2] * (255 - a));
    d[3] = (std::uint8_t)std::min(255, a + Div255(d[3] * (255 - a)));
}

/// One texel, coordinates already clamped.
inline const std::uint8_t* Texel(const Tex& t, int x, int y) {
    x = std::max(0, std::min(t.w - 1, x)); y = std::max(0, std::min(t.h - 1, y));
    return t.rgba + ((std::size_t)y * (std::size_t)t.w + (std::size_t)x) * 4;
}

/// Sample at normalised coordinates (u, v), clamped to the edges; out = r, g, b, a.
inline void Sample(const Tex& t, double u, double v, int out[4]) {
    // A NaN or infinite coordinate is clamped before any int conversion.
    if (!(u == u)) u = 0;
    if (!(v == v)) v = 0;
    u = std::max(-1e4, std::min(1e4, u)); v = std::max(-1e4, std::min(1e4, v));
    if (!t.linear) {
        const std::uint8_t* p = Texel(t, (int)std::floor(u * t.w), (int)std::floor(v * t.h));
        out[0] = p[0]; out[1] = p[1]; out[2] = p[2]; out[3] = p[3];
        return;
    }
    const double fx = u * t.w - 0.5, fy = v * t.h - 0.5;
    const double flx = std::floor(fx), fly = std::floor(fy);
    const int x0 = (int)flx, y0 = (int)fly;
    const double ax = fx - flx, ay = fy - fly;
    const std::uint8_t* p00 = Texel(t, x0, y0); const std::uint8_t* p10 = Texel(t, x0 + 1, y0);
    const std::uint8_t* p01 = Texel(t, x0, y0 + 1); const std::uint8_t* p11 = Texel(t, x0 + 1, y0 + 1);
    for (int c = 0; c < 4; ++c) {
        const double top = p00[c] + (p10[c] - p00[c]) * ax, bot = p01[c] + (p11[c] - p01[c]) * ax;
        out[c] = (int)(top + (bot - top) * ay + 0.5);
    }
}

// Edge function; `tl` = the edge is a top or left edge (inclusive) under the top-left fill rule.
struct Edge { double a, b, c; bool tl; };
inline Edge MakeEdge(const DrawVertex& p, const DrawVertex& q) {
    Edge e; e.a = (double)p.y - q.y; e.b = (double)q.x - p.x; e.c = (double)p.x * q.y - (double)p.y * q.x;
    e.tl = (e.a > 0) || (e.a == 0 && e.b < 0);
    return e;
}

/// A box in texture coordinates whose samples are all one colour (Dear ImGui's solid fills sample the atlas's white pixel at
/// every pixel). Inside it the sample is known without reading texels; outside it Sample() is called as usual. Exact: bilinear
/// filtering of texels that are all equal gives that texel back unchanged (top = p, bottom = p, (int)(p + 0.5) = p), and the box
/// covers every texel Sample() can touch for a coordinate inside it.
struct UniformUv { bool on = false; double u0 = 0, u1 = 0, v0 = 0, v1 = 0; int rgba[4] = {0, 0, 0, 0}; };
inline UniformUv FindUniformUv(const Tex& t, const DrawVertex& a, const DrawVertex& b, const DrawVertex& c) {
    UniformUv r;
    if (t.w <= 0 || t.h <= 0 || !t.rgba) return r;
    const double us[3] = {a.u, b.u, c.u}, vs[3] = {a.v, b.v, c.v};
    for (int i = 0; i < 3; ++i) if (!std::isfinite(us[i]) || !std::isfinite(vs[i]) || std::fabs(us[i]) > 1e3 || std::fabs(vs[i]) > 1e3) return r;
    // a margin for the rounding of the interpolated coordinate; a pixel whose coordinate falls outside the box is sampled normally
    const double mu = 1e-7 * (1.0 + std::max(std::fabs(*std::min_element(us, us + 3)), std::fabs(*std::max_element(us, us + 3))));
    const double mv = 1e-7 * (1.0 + std::max(std::fabs(*std::min_element(vs, vs + 3)), std::fabs(*std::max_element(vs, vs + 3))));
    r.u0 = *std::min_element(us, us + 3) - mu; r.u1 = *std::max_element(us, us + 3) + mu;
    r.v0 = *std::min_element(vs, vs + 3) - mv; r.v1 = *std::max_element(vs, vs + 3) + mv;
    // the texels Sample() can read for a coordinate in the box (nearest: floor(u * w); bilinear: floor(u * w - 0.5) and the next one)
    const double off = t.linear ? 0.5 : 0.0;
    std::int64_t x0 = (std::int64_t)std::floor(r.u0 * t.w - off), x1 = (std::int64_t)std::floor(r.u1 * t.w - off) + (t.linear ? 1 : 0);
    std::int64_t y0 = (std::int64_t)std::floor(r.v0 * t.h - off), y1 = (std::int64_t)std::floor(r.v1 * t.h - off) + (t.linear ? 1 : 0);
    x0 = std::max<std::int64_t>(0, std::min<std::int64_t>(t.w - 1, x0)); x1 = std::max<std::int64_t>(0, std::min<std::int64_t>(t.w - 1, x1));
    y0 = std::max<std::int64_t>(0, std::min<std::int64_t>(t.h - 1, y0)); y1 = std::max<std::int64_t>(0, std::min<std::int64_t>(t.h - 1, y1));
    if ((x1 - x0 + 1) * (y1 - y0 + 1) > 64) return r;      // a large area: not worth checking, sample per pixel
    const std::uint8_t* first = Texel(t, (int)x0, (int)y0);
    for (std::int64_t y = y0; y <= y1; ++y)
        for (std::int64_t x = x0; x <= x1; ++x) {
            const std::uint8_t* p = Texel(t, (int)x, (int)y);
            if (p[0] != first[0] || p[1] != first[1] || p[2] != first[2] || p[3] != first[3]) return r;
        }
    for (int k = 0; k < 4; ++k) r.rgba[k] = first[k];
    r.on = true;
    return r;
}

/// The columns [xs, xe) of row centre `py` that can be inside edge `e` (a superset: every pixel in it is still tested exactly).
/// An edge that is nearly horizontal leaves the range as it is, since its crossing point cannot be placed reliably.
inline void EdgeSpan(const Edge& e, double py, std::int64_t& xs, std::int64_t& xe) {
    if (std::fabs(e.a) < 1e-3) return;
    const double cross = -(e.b * py + e.c) / e.a;           // where a * px + b * py + c = 0
    const double lo = (double)xs, hi = (double)xe;
    // 3 pixels plus a bound on the rounding of both this and the exact test, measured in pixels along the row
    const double margin = 3.0 + 1e-13 * (std::fabs(e.b * py) + std::fabs(e.c) + std::fabs(e.a) * (std::fabs(lo) + std::fabs(hi))) / std::fabs(e.a);
    if (e.a > 0) {                                           // inside to the right of the crossing
        const double s = std::floor(cross - 0.5 - margin);
        if (s > lo) xs = s >= hi ? xe : (std::int64_t)s;
    } else {                                                 // inside to the left of it
        const double t = std::ceil(cross - 0.5 + margin);
        if (t < hi) xe = t <= lo ? xs : (std::int64_t)t;
    }
}

/// Fill `n` pixels from `d` with one colour (4 bytes), as whole 32-bit words.
inline void FillPixels(std::uint8_t* d, std::int64_t n, const std::uint8_t c[4]) {
    std::uint32_t w; std::memcpy(&w, c, 4);
    for (std::int64_t i = 0; i < n; ++i) std::memcpy(d + i * 4, &w, 4);
}

/// Source-over of one colour `c` (alpha 1..254) on `n` pixels from `d`: Put's blend case, exactly, with the red and blue channels in
/// one 32-bit word and green and alpha in another (two 16-bit lanes each; no lane can carry into the next, the largest lane value
/// being 255 * 255 + 127). Division by 255 rounded down as (x + 1 + (x >> 8)) >> 8, which equals x / 255 for every x below 65535
/// (checked over the whole range). Little-endian byte order only (R, G, B, A in the low to high bytes of the word).
inline void BlendRow(std::uint8_t* d, std::int64_t n, const std::uint8_t c[4]) {
    const std::uint32_t a = c[3], ia = 255 - a;
    const std::uint32_t sRB = (std::uint32_t)c[0] * a + (((std::uint32_t)c[2] * a) << 16) + 0x007F007Fu;
    const std::uint32_t sGA = (std::uint32_t)c[1] * a + 0x007F007Fu;   // the alpha lane: a + (da * ia + 127) / 255, a added after
    for (std::int64_t i = 0; i < n; ++i) {
        std::uint32_t p; std::memcpy(&p, d + i * 4, 4);
        std::uint32_t rb = sRB + (p & 0x00FF00FFu) * ia;
        std::uint32_t ga = sGA + ((p >> 8) & 0x00FF00FFu) * ia;
        rb = ((rb + 0x00010001u + ((rb >> 8) & 0x00FF00FFu)) >> 8) & 0x00FF00FFu;
        ga = ((ga + 0x00010001u + ((ga >> 8) & 0x00FF00FFu)) >> 8) & 0x00FF00FFu;
        ga += a << 16;   // never past 255: (da * ia + 127) / 255 <= ia
        p = rb | (ga << 8);
        std::memcpy(d + i * 4, &p, 4);
    }
}

/// The pixel box [x0, x1) x [y0, y1) a triangle can write inside `clip` on a w x h surface (pixel centres at +0.5), and its signed
/// doubled area. False when it writes nothing: a non-finite or absurd coordinate (it must never reach a float to int conversion), no
/// area, or a box outside the clip. Triangle draws inside it; the software painter bins triangles into bands of rows with it.
inline bool PixelBox(const Clip& clip, int w, int h, const DrawVertex& v0, const DrawVertex& v1, const DrawVertex& v2, double& area, std::int64_t box[4]) {
    if (!Ok(v0.x) || !Ok(v0.y) || !Ok(v1.x) || !Ok(v1.y) || !Ok(v2.x) || !Ok(v2.y)) return false;
    area = ((double)v1.x - v0.x) * ((double)v2.y - v0.y) - ((double)v2.x - v0.x) * ((double)v1.y - v0.y);
    if (area == 0) return false;
    const float fx0 = std::min({v0.x, v1.x, v2.x}), fx1 = std::max({v0.x, v1.x, v2.x});
    const float fy0 = std::min({v0.y, v1.y, v2.y}), fy1 = std::max({v0.y, v1.y, v2.y});
    box[0] = std::max<std::int64_t>((std::int64_t)std::floor(fx0 - 0.5f), std::max<std::int64_t>(clip.x0, 0));
    box[1] = std::max<std::int64_t>((std::int64_t)std::floor(fy0 - 0.5f), std::max<std::int64_t>(clip.y0, 0));
    box[2] = std::min<std::int64_t>((std::int64_t)std::ceil(fx1 + 0.5f), std::min<std::int64_t>(clip.x1, w));
    box[3] = std::min<std::int64_t>((std::int64_t)std::ceil(fy1 + 0.5f), std::min<std::int64_t>(clip.y1, h));
    return box[0] < box[2] && box[1] < box[3];
}

/// Fill one triangle. `tex` null = flat / vertex colour only. `blend` false = replace (SDL_BLENDMODE_NONE).
/// The vertex colour multiplies the texel, then the texture's colour / alpha modulation.
inline void Triangle(Surface& bm, const Clip& clip, const Tex* tex, bool blend,
                     const DrawVertex& v0, const DrawVertex& v1, const DrawVertex& v2) {
    // Bug fix 1 (kept from the fuzz test of the first rasteriser): a non-finite or absurd coordinate never reaches an int conversion
    // (PixelBox refuses it). The box is intersected with the scissor and the bitmap.
    double area = 0; std::int64_t box[4];
    if (!PixelBox(clip, bm.w, bm.h, v0, v1, v2, area, box)) return;
    const DrawVertex* a = &v0; const DrawVertex* b = &v1; const DrawVertex* c = &v2;
    if (area < 0) std::swap(b, c);                    // make the winding consistent
    const double ar = std::fabs(area);
    const std::int64_t x0 = box[0], y0 = box[1], x1 = box[2], y1 = box[3];
    const Edge e0 = MakeEdge(*b, *c), e1 = MakeEdge(*c, *a), e2 = MakeEdge(*a, *b);
    const bool flat = SameColor(*a, *b) && SameColor(*b, *c);
    const bool modded = tex && (tex->modR != 255 || tex->modG != 255 || tex->modB != 255 || tex->modA != 255);
    const bool textured = tex && tex->w > 0;
    const UniformUv uni = textured ? FindUniformUv(*tex, *a, *b, *c) : UniformUv{};
    // One colour for the whole triangle: a flat colour with no texture, or with a texture that is one colour wherever it is sampled
    // (the uniform box above). Worked out once here, the same way the per-pixel code below works it out.
    const bool constCol = flat && (!textured || uni.on);
    int cc[4] = {a->r, a->g, a->b, a->a};
    if (constCol && textured) {
        for (int k = 0; k < 4; ++k) cc[k] = Div255(cc[k] * uni.rgba[k]);
        if (modded) { cc[0] = Div255(cc[0] * tex->modR); cc[1] = Div255(cc[1] * tex->modG); cc[2] = Div255(cc[2] * tex->modB); cc[3] = Div255(cc[3] * tex->modA); }
    }
    for (int k = 0; k < 4; ++k) cc[k] = Clamp255(cc[k]);
    const double invAr = 1.0 / ar;
    const double uvMax = textured ? std::max({std::fabs((double)a->u), std::fabs((double)b->u), std::fabs((double)c->u),
                                              std::fabs((double)a->v), std::fabs((double)b->v), std::fabs((double)c->v)}) : 0.0;
    // The texture's coordinates are an affine function of the pixel centre over the triangle. When it maps one pixel to one texel,
    // straight (text baked at its pixel size and drawn on whole pixels: the common glyph), each pixel's sample is one texel found by
    // adding a fixed offset: bilinear filtering at a texel's centre gives that texel (the neighbours' weights are within 1e-4 of 0,
    // which moves the result by under 0.03 of a level, so the rounding gives the same byte), nearest sampling the same texel too.
    bool direct = false; std::int64_t offX = 0, offY = 0;
    if (textured && !uni.on && flat && tex->rgba) {
        const double dudx = (e0.a * a->u + e1.a * b->u + e2.a * c->u) * invAr * tex->w, dudy = (e0.b * a->u + e1.b * b->u + e2.b * c->u) * invAr * tex->w;
        const double dvdx = (e0.a * a->v + e1.a * b->v + e2.a * c->v) * invAr * tex->h, dvdy = (e0.b * a->v + e1.b * b->v + e2.b * c->v) * invAr * tex->h;
        // how far the coordinate can drift from "texel = pixel + offset" across the triangle's box: kept under 1e-5 of a texel
        const double ex = (double)(x1 - x0), ey = (double)(y1 - y0);
        if (std::fabs(dudx - 1.0) * ex + std::fabs(dudy) * ey < 1e-5 && std::fabs(dvdy - 1.0) * ey + std::fabs(dvdx) * ex < 1e-5) {
            // the texel coordinate at pixel (0, 0)'s centre, minus the sampling offset: texel = pixel + off
            const double px = (double)x0 + 0.5, py = (double)y0 + 0.5;
            const double w0 = e0.a * px + e0.b * py + e0.c, w1 = e1.a * px + e1.b * py + e1.c, w2 = e2.a * px + e2.b * py + e2.c;
            const double fu = (w0 * a->u + w1 * b->u + w2 * c->u) * invAr * tex->w - (tex->linear ? 0.5 : 0.0) - (double)x0;
            const double fv = (w0 * a->v + w1 * b->v + w2 * c->v) * invAr * tex->h - (tex->linear ? 0.5 : 0.0) - (double)y0;
            const double ru = tex->linear ? std::floor(fu + 0.5) : std::floor(fu), rv = tex->linear ? std::floor(fv + 0.5) : std::floor(fv);
            // linear: within 1e-4 of a texel centre; nearest: at least 1e-4 away from a texel edge (the drift above stays inside it)
            const bool ok = tex->linear ? (std::fabs(fu - ru) < 1e-4 && std::fabs(fv - rv) < 1e-4)
                                        : (fu - ru > 1e-4 && fu - ru < 1.0 - 1e-4 && fv - rv > 1e-4 && fv - rv < 1.0 - 1e-4);
            if (ok && std::fabs(ru) < 1e7 && std::fabs(rv) < 1e7) { direct = true; offX = (std::int64_t)ru; offY = (std::int64_t)rv; }
        }
    }
    // A picture drawn straight but scaled (the game picture in the app's touch editor, a photo fitted to a box): the texture's x
    // depends only on the pixel's column and its y only on the row. Each column's texel pair and weight is worked out once for the
    // triangle and each row's once, with Sample's own formula, instead of three divisions and a full Sample per pixel.
    bool axis = false;
    double colU0 = 0, colDu = 0, rowV0 = 0, rowDv = 0;   // u at column x's centre = colU0 + colDu * x; v at row y's = rowV0 + rowDv * y
    if (textured && !uni.on && flat && tex->rgba && !direct) {
        const double dudx = (e0.a * a->u + e1.a * b->u + e2.a * c->u) * invAr, dudy = (e0.b * a->u + e1.b * b->u + e2.b * c->u) * invAr;
        const double dvdx = (e0.a * a->v + e1.a * b->v + e2.a * c->v) * invAr, dvdy = (e0.b * a->v + e1.b * b->v + e2.b * c->v) * invAr;
        const double ex = (double)(x1 - x0), ey = (double)(y1 - y0);
        // the cross terms move a sample by under 1e-6 of a texel over the whole box
        if (std::fabs(dudy) * ey * tex->w < 1e-6 && std::fabs(dvdx) * ex * tex->h < 1e-6 && std::isfinite(dudx) && std::isfinite(dvdy)) {
            const double px = (double)x0 + 0.5, py = (double)y0 + 0.5;
            const double w0 = e0.a * px + e0.b * py + e0.c, w1 = e1.a * px + e1.b * py + e1.c, w2 = e2.a * px + e2.b * py + e2.c;
            const double u0 = (w0 * a->u + w1 * b->u + w2 * c->u) * invAr, v0 = (w0 * a->v + w1 * b->v + w2 * c->v) * invAr;
            colDu = dudx; colU0 = u0 - dudx * (double)x0;
            rowDv = dvdy; rowV0 = v0 - dvdy * (double)y0;
            axis = std::isfinite(colU0) && std::isfinite(rowV0);
        }
    }
    struct ColTap { int x0, x1; std::uint32_t wx; };   // wx: the right texel's weight in 1/65536
    static thread_local std::vector<ColTap> cols;   // reused: no allocation per triangle once grown
    if (axis) {
        cols.resize((std::size_t)(x1 - x0));
        for (std::int64_t x = x0; x < x1; ++x) {
            double u = colU0 + colDu * (double)x;
            if (!(u == u)) u = 0;
            u = std::max(-1e4, std::min(1e4, u));
            ColTap& t = cols[(std::size_t)(x - x0)];
            if (!tex->linear) {
                t.x0 = t.x1 = std::max(0, std::min(tex->w - 1, (int)std::floor(u * tex->w))); t.wx = 0;
            } else {
                const double fx = u * tex->w - 0.5, flx = std::floor(fx);
                const int xi = (int)flx;
                t.x0 = std::max(0, std::min(tex->w - 1, xi)); t.x1 = std::max(0, std::min(tex->w - 1, xi + 1));
                t.wx = (std::uint32_t)std::lround((fx - flx) * 65536.0);
            }
        }
    }
    const bool little = LittleEndian();
    for (std::int64_t y = y0; y < y1; ++y) {
        const double py = (double)y + 0.5;
        // only the part of the row that can be inside all three edges is visited (the others fail the test below anyway)
        std::int64_t xs = x0, xe = x1;
        EdgeSpan(e0, py, xs, xe); EdgeSpan(e1, py, xs, xe); EdgeSpan(e2, py, xs, xe);
        if (xs >= xe) continue;
        // Each computed edge value only grows (or only shrinks) along the row, since every rounding step is monotonic, so the pixels
        // inside all three edges are one run: find its two ends with the exact test; every pixel between them is inside.
        auto inside = [&](std::int64_t x) {
            const double px = (double)x + 0.5;
            const double w0 = e0.a * px + e0.b * py + e0.c, w1 = e1.a * px + e1.b * py + e1.c, w2 = e2.a * px + e2.b * py + e2.c;
            return (w0 > 0 || (w0 == 0 && e0.tl)) && (w1 > 0 || (w1 == 0 && e1.tl)) && (w2 > 0 || (w2 == 0 && e2.tl));
        };
        std::int64_t xa = xs;
        while (xa < xe && !inside(xa)) ++xa;
        if (xa >= xe) continue;
        std::int64_t xb = xe - 1;
        while (xb > xa && !inside(xb)) --xb;
        std::uint8_t* const rowPx = &bm.px[((std::size_t)y * (std::size_t)bm.w) * 4];
        if (constCol) {
            bool rowOne = true;
            if (textured) {
                // the texture coordinate is linear along the row: when the estimates at both ends are inside the uniform box by
                // twice the rounding bound, every pixel between is inside it by the bound (see the per-pixel check below)
                for (std::int64_t x : {xa, xb}) {
                    const double px = (double)x + 0.5;
                    const double w0 = e0.a * px + e0.b * py + e0.c, w1 = e1.a * px + e1.b * py + e1.c, w2 = e2.a * px + e2.b * py + e2.c;
                    const double sum = (w0 + w1 + w2) * invAr;
                    const double fu = (w0 * a->u + w1 * b->u + w2 * c->u) * invAr, fv = (w0 * a->v + w1 * b->v + w2 * c->v) * invAr;
                    const double d = 2e-12 * (1.0 + sum) * (1.0 + uvMax);
                    if (!(fu - d >= uni.u0 && fu + d <= uni.u1 && fv - d >= uni.v0 && fv + d <= uni.v1)) rowOne = false;
                }
            }
            if (rowOne) {
                if (cc[3] == 0 && blend) continue;
                const std::uint8_t px4[4] = {(std::uint8_t)cc[0], (std::uint8_t)cc[1], (std::uint8_t)cc[2], (std::uint8_t)cc[3]};
                if (!blend || cc[3] == 255) FillPixels(rowPx + xa * 4, xb - xa + 1, px4);   // Put's replace case
                else if (little) BlendRow(rowPx + xa * 4, xb - xa + 1, px4);            // Put's source-over case, two channels at a time
                else for (std::int64_t x = xa; x <= xb; ++x) Put(rowPx + x * 4, cc[0], cc[1], cc[2], cc[3], blend);
                continue;
            }
        }
        if (direct) {
            // one texel per pixel (see above), clamped to the texture's edge as Sample clamps; the vertex colour times the texel, then
            // the texture's modulation, as below
            const std::int64_t ty = std::max<std::int64_t>(0, std::min<std::int64_t>(tex->h - 1, y + offY));
            const std::uint8_t* trow = tex->rgba + (std::size_t)ty * (std::size_t)tex->w * 4;
            const int vr = a->r, vg = a->g, vb = a->b, va = a->a;
            const bool inRange = xa + offX >= 0 && xb + offX <= tex->w - 1;
            for (std::int64_t x = xa; x <= xb; ++x) {
                const std::int64_t tx = inRange ? x + offX : std::max<std::int64_t>(0, std::min<std::int64_t>(tex->w - 1, x + offX));
                const std::uint8_t* t = trow + tx * 4;
                if (t[3] == 0 && blend) continue;               // (an alpha of 0 stays 0 through the products below)
                int r = Div255(vr * t[0]), g = Div255(vg * t[1]), bl = Div255(vb * t[2]), al = Div255(va * t[3]);
                if (modded) { r = Div255(r * tex->modR); g = Div255(g * tex->modG); bl = Div255(bl * tex->modB); al = Div255(al * tex->modA); }
                if (al == 0 && blend) continue;
                Put(rowPx + x * 4, r, g, bl, al, blend);
            }
            continue;
        }
        if (axis) {
            // the row's texel rows and weight (Sample's formula), each column's from the table; then the vertex colour times the
            // texel and the texture's modulation, as below
            double v = rowV0 + rowDv * (double)y;
            if (!(v == v)) v = 0;
            v = std::max(-1e4, std::min(1e4, v));
            int ty0, ty1; std::uint64_t wy;   // the lower row's weight in 1/65536
            if (!tex->linear) { ty0 = ty1 = std::max(0, std::min(tex->h - 1, (int)std::floor(v * tex->h))); wy = 0; }
            else {
                const double fy = v * tex->h - 0.5, fly = std::floor(fy);
                const int yi = (int)fly;
                ty0 = std::max(0, std::min(tex->h - 1, yi)); ty1 = std::max(0, std::min(tex->h - 1, yi + 1));
                wy = (std::uint64_t)std::llround((fy - fly) * 65536.0);
            }
            const std::uint8_t* tr0 = tex->rgba + (std::size_t)ty0 * (std::size_t)tex->w * 4;
            const std::uint8_t* tr1 = tex->rgba + (std::size_t)ty1 * (std::size_t)tex->w * 4;
            const int vr = a->r, vg = a->g, vb = a->b, va = a->a;
            const bool plain = vr == 255 && vg == 255 && vb == 255 && va == 255 && !modded;   // Div255(255 * t) == t
            for (std::int64_t x = xa; x <= xb; ++x) {
                const ColTap& ct = cols[(std::size_t)(x - x0)];
                int t[4];
                if (!tex->linear) {
                    const std::uint8_t* p = tr0 + (std::size_t)ct.x0 * 4;
                    t[0] = p[0]; t[1] = p[1]; t[2] = p[2]; t[3] = p[3];
                } else {
                    const std::uint8_t* p00 = tr0 + (std::size_t)ct.x0 * 4; const std::uint8_t* p10 = tr0 + (std::size_t)ct.x1 * 4;
                    const std::uint8_t* p01 = tr1 + (std::size_t)ct.x0 * 4; const std::uint8_t* p11 = tr1 + (std::size_t)ct.x1 * 4;
                    // Sample's blend in whole numbers: weights in 1/65536, rounded once at the end
                    const std::uint32_t wl = 65536u - ct.wx;
                    for (int k = 0; k < 4; ++k) {
                        const std::uint64_t top = (std::uint64_t)(p00[k] * wl + p10[k] * ct.wx), bot = (std::uint64_t)(p01[k] * wl + p11[k] * ct.wx);
                        t[k] = (int)((top * (65536u - wy) + bot * wy + (1ull << 31)) >> 32);
                    }
                }
                int r, g, bl, al;
                if (plain) { r = t[0]; g = t[1]; bl = t[2]; al = t[3]; }
                else {
                    r = Div255(vr * t[0]); g = Div255(vg * t[1]); bl = Div255(vb * t[2]); al = Div255(va * t[3]);
                    if (modded) { r = Div255(r * tex->modR); g = Div255(g * tex->modG); bl = Div255(bl * tex->modB); al = Div255(al * tex->modA); }
                    r = Clamp255(r); g = Clamp255(g); bl = Clamp255(bl); al = Clamp255(al);
                }
                if (al == 0 && blend) continue;
                Put(rowPx + x * 4, r, g, bl, al, blend);
            }
            continue;
        }
        for (std::int64_t x = xa; x <= xb; ++x) {
            const double px = (double)x + 0.5;
            const double w0 = e0.a * px + e0.b * py + e0.c, w1 = e1.a * px + e1.b * py + e1.c, w2 = e2.a * px + e2.b * py + e2.c;
            if (constCol) {
                // With a texture, the pixel takes the one colour only when its coordinate is surely inside the uniform box: a cheaper
                // estimate of it, kept a rounding bound `d` away from the box's edges (the exact one differs by far less than d).
                bool one = true;
                if (textured) {
                    const double sum = (w0 + w1 + w2) * invAr;
                    const double fu = (w0 * a->u + w1 * b->u + w2 * c->u) * invAr, fv = (w0 * a->v + w1 * b->v + w2 * c->v) * invAr;
                    const double d = 1e-12 * (1.0 + sum) * (1.0 + uvMax);
                    one = fu - d >= uni.u0 && fu + d <= uni.u1 && fv - d >= uni.v0 && fv + d <= uni.v1;
                }
                if (one) {
                    if (cc[3] == 0 && blend) continue;
                    Put(rowPx + x * 4, cc[0], cc[1], cc[2], cc[3], blend);
                    continue;
                }
            }
            const double l0 = w0 / ar, l1 = w1 / ar, l2 = w2 / ar;
            int r, g, bl, al;
            if (flat) { r = a->r; g = a->g; bl = a->b; al = a->a; }
            else {
                r = (int)(l0 * a->r + l1 * b->r + l2 * c->r + 0.5);
                g = (int)(l0 * a->g + l1 * b->g + l2 * c->g + 0.5);
                bl = (int)(l0 * a->b + l1 * b->b + l2 * c->b + 0.5);
                al = (int)(l0 * a->a + l1 * b->a + l2 * c->a + 0.5);
            }
            if (tex && tex->w > 0) {
                int t[4];
                const double su = l0 * a->u + l1 * b->u + l2 * c->u, sv = l0 * a->v + l1 * b->v + l2 * c->v;
                if (uni.on && su >= uni.u0 && su <= uni.u1 && sv >= uni.v0 && sv <= uni.v1) { t[0] = uni.rgba[0]; t[1] = uni.rgba[1]; t[2] = uni.rgba[2]; t[3] = uni.rgba[3]; }
                else Sample(*tex, su, sv, t);
                r = Div255(r * t[0]); g = Div255(g * t[1]); bl = Div255(bl * t[2]); al = Div255(al * t[3]);
                if (modded) { r = Div255(r * tex->modR); g = Div255(g * tex->modG); bl = Div255(bl * tex->modB); al = Div255(al * tex->modA); }
            }
            r = Clamp255(r); g = Clamp255(g); bl = Clamp255(bl); al = Clamp255(al);
            if (al == 0 && blend) continue;
            Put(rowPx + x * 4, r, g, bl, al, blend);
        }
    }
}

} // namespace raster
} // namespace soft
} // namespace OkayUI
