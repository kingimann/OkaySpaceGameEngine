// TrianglePainter (TrianglePainter.hpp): the API-independent part of the GPU painters. Moved out of GLPainter.cpp unchanged in
// behaviour when the Direct3D 11 painter needed the same rules (one copy: docs/engine/shared_code.md).
//
// Written from our own software painter (okayui/soft/OkayUI_SoftPainter.cpp), whose rules it follows: the same rounding from
// logical to device pixels, rectangles covering a pixel exactly when its centre is inside, Bresenham lines with both ends,
// nearest sampling at floor(u * w), the clip as a device rectangle. No other renderer's code was read or followed.
#include "TrianglePainter.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace okay::platform {
namespace {
inline int Pin(double v) { return !(v == v) ? 0 : (int)std::max(-1e8, std::min(1e8, v)); }
inline int Round(double v) { return Pin(std::floor(v + 0.5)); }
inline int CeilC(double v) { return Pin(std::ceil(v - 0.5)); }   // first pixel whose centre is >= v
inline std::uint8_t Mul255(int a, int b) { const int t = a * b + 128; return (std::uint8_t)((t + (t >> 8)) >> 8); }
}
static_assert(sizeof(TrianglePainter::Vert) == 20, "vertex layout");

// ---- target, colour, clip, scale ---------------------------------------------------------------------------------------------
void TrianglePainter::OutputSize(int* w, int* h) { SyncSize(); if (w) *w = m_w; if (h) *h = m_h; }

void TrianglePainter::Clear() {
    BackendUse(); FlushBatch(); SyncSize();
    BackendBindTarget();
    BackendClear(m_r, m_g, m_b, m_a);
}

bool TrianglePainter::GetDrawColor(std::uint8_t* r, std::uint8_t* g, std::uint8_t* b, std::uint8_t* a) {
    if (r) *r = m_r;
    if (g) *g = m_g;
    if (b) *b = m_b;
    if (a) *a = m_a;
    return true;
}

void TrianglePainter::SetScale(float sx, float sy) {
    if (sx > 0 && sy > 0 && std::isfinite(sx) && std::isfinite(sy)) { m_sx = sx; m_sy = sy; }
}

void TrianglePainter::SyncSize() {
    if (m_target) { m_w = m_target->w; m_h = m_target->h; return; }
    int w = 0, h = 0;
    BackendWindowSize(w, h);
    if (w > 0 && h > 0) { m_w = std::min(w, kMaxDim); m_h = std::min(h, kMaxDim); }
}

// ---- primitives --------------------------------------------------------------------------------------------------------------
void TrianglePainter::FillRect(const ui2d::Rect* r) {
    SyncSize();
    if (!r) { FillDev(0, 0, m_w, m_h); return; }
    FillDev(Round(r->x * (double)m_sx), Round(r->y * (double)m_sy), Round((r->x + (double)r->w) * m_sx), Round((r->y + (double)r->h) * m_sy));
}
void TrianglePainter::FillRectF(const ui2d::FRect* r) {
    SyncSize();
    if (!r) { FillDev(0, 0, m_w, m_h); return; }
    FillDev(CeilC(r->x * (double)m_sx), CeilC(r->y * (double)m_sy), CeilC((r->x + (double)r->w) * m_sx), CeilC((r->y + (double)r->h) * m_sy));
}
void TrianglePainter::DrawRect(const ui2d::Rect* r) {
    SyncSize();
    const ui2d::Rect full{0, 0, (int)std::lround(m_w / m_sx), (int)std::lround(m_h / m_sy)};
    const ui2d::Rect rc = r ? *r : full;
    if (rc.w <= 0 || rc.h <= 0) return;
    const int x0 = Round(rc.x * (double)m_sx), y0 = Round(rc.y * (double)m_sy);
    const int x1 = std::max(x0 + 1, Round((rc.x + (double)rc.w) * m_sx)), y1 = std::max(y0 + 1, Round((rc.y + (double)rc.h) * m_sy));
    FillDev(x0, y0, x1, y0 + 1);
    if (y1 - 1 > y0) FillDev(x0, y1 - 1, x1, y1);
    if (y1 - y0 > 2) { FillDev(x0, y0 + 1, x0 + 1, y1 - 1); if (x1 - 1 > x0) FillDev(x1 - 1, y0 + 1, x1, y1 - 1); }
}
void TrianglePainter::DrawPoint(int x, int y) {
    const int dx = Round((x + 0.5) * m_sx - 0.5), dy = Round((y + 0.5) * m_sy - 0.5);
    FillDev(dx, dy, dx + std::max(1, Round(m_sx)), dy + std::max(1, Round(m_sy)));
}
void TrianglePainter::DrawLine(int x0, int y0, int x1, int y1) {
    Line(Round(x0 * (double)m_sx), Round(y0 * (double)m_sy), Round(x1 * (double)m_sx), Round(y1 * (double)m_sy));
}
void TrianglePainter::DrawLineF(float x0, float y0, float x1, float y1) {
    Line(Pin(std::floor(x0 * (double)m_sx)), Pin(std::floor(y0 * (double)m_sy)), Pin(std::floor(x1 * (double)m_sx)), Pin(std::floor(y1 * (double)m_sy)));
}

// ---- textures ----------------------------------------------------------------------------------------------------------------
ui2d::Tex TrianglePainter::CreateTexture(const TextureDesc& d, const std::uint8_t* rgba) {
    if (d.width <= 0 || d.height <= 0 || d.width > kMaxDim || d.height > kMaxDim) return nullptr;
    BackendUse(); FlushBatch();
    TexRec* t = BackendMakeTexture(d, rgba);
    if (!t) return nullptr;
    t->w = d.width; t->h = d.height; t->blend = d.blend; t->scale = d.scale; t->target = d.target;
    m_texs.insert(t);
    t->counted.Count(t->w, t->h);
    return t;
}
bool TrianglePainter::UpdateTexture(ui2d::Tex tex, const ui2d::Rect* r, const void* rgba, int pitch) {
    TexRec* t = T(tex);
    if (!t || !rgba) return false;
    ui2d::Rect rc{0, 0, t->w, t->h};
    if (r) rc = *r;
    if (rc.x < 0 || rc.y < 0 || rc.w <= 0 || rc.h <= 0 || rc.x + (long long)rc.w > t->w || rc.y + (long long)rc.h > t->h) return false;
    if (pitch < rc.w * 4) return false;
    NotePainterTextureChange();
    BackendUse(); FlushBatch();
    BackendUpload(t, rc, (const std::uint8_t*)rgba, pitch);
    return true;
}
void TrianglePainter::DestroyTexture(ui2d::Tex tex) {
    if ((TexRec*)tex == m_target) SetRenderTarget(nullptr);
    TexRec* t = T(tex);
    if (!t) return;
    BackendUse(); FlushBatch();
    m_texs.erase(t);
    BackendFreeTexture(t);
    delete t;
}
void TrianglePainter::DestroyAllTextures() {
    m_batch.clear();   // nothing more is drawn: the painter is going away
    if (m_target) SetRenderTarget(nullptr);
    if (!m_texs.empty()) BackendUse();
    for (TexRec* t : m_texs) { BackendFreeTexture(t); delete t; }
    m_texs.clear();
}
void TrianglePainter::SetTextureScaleMode(ui2d::Tex t, ScaleMode m) {
    TexRec* s = T(t);
    if (!s || s->scale == m) return;
    BackendUse(); FlushBatch();
    s->scale = m;
    BackendScaleChanged(s);
}
void TrianglePainter::QueryTexture(ui2d::Tex t, int* w, int* h) {
    TexRec* s = (TexRec*)t == m_target ? m_target : T(t);
    if (w) *w = s ? s->w : 0;
    if (h) *h = s ? s->h : 0;
}
TrianglePainter::TexRec* TrianglePainter::T(ui2d::Tex t) const {   // the render target cannot be drawn from
    TexRec* s = (TexRec*)t;
    return s && s != m_target && m_texs.count(s) ? s : nullptr;
}

void TrianglePainter::Copy(ui2d::Tex t, const ui2d::Rect* s, const ui2d::Rect* d) {
    SyncSize();
    if (d) Blit(t, s, d->x, d->y, d->w, d->h, 0.0, nullptr, 0);
    else Blit(t, s, 0, 0, m_w / m_sx, m_h / m_sy, 0.0, nullptr, 0);
}
void TrianglePainter::CopyF(ui2d::Tex t, const ui2d::Rect* s, const ui2d::FRect* d) {
    SyncSize();
    if (d) Blit(t, s, d->x, d->y, d->w, d->h, 0.0, nullptr, 0);
    else Blit(t, s, 0, 0, m_w / m_sx, m_h / m_sy, 0.0, nullptr, 0);
}
void TrianglePainter::CopyEx(ui2d::Tex t, const ui2d::Rect* s, const ui2d::Rect* d, double angle, const ui2d::Point* c, int flip) {
    SyncSize();
    ui2d::FPoint fc; if (c) fc = ui2d::FPoint{(float)c->x, (float)c->y};
    if (d) Blit(t, s, d->x, d->y, d->w, d->h, angle, c ? &fc : nullptr, flip);
    else Blit(t, s, 0, 0, m_w / m_sx, m_h / m_sy, angle, c ? &fc : nullptr, flip);
}
void TrianglePainter::CopyExF(ui2d::Tex t, const ui2d::Rect* s, const ui2d::FRect* d, double angle, const ui2d::FPoint* c, int flip) {
    SyncSize();
    if (d) Blit(t, s, d->x, d->y, d->w, d->h, angle, c, flip);
    else Blit(t, s, 0, 0, m_w / m_sx, m_h / m_sy, angle, c, flip);
}

void TrianglePainter::Geometry(ui2d::Tex tex, const ui2d::Vertex* v, int nv, const int* idx, int ni) {
    if (!v || nv <= 0) return;
    TexRec* st = tex ? T(tex) : nullptr;
    if (tex && !st) return;
    const int n = idx ? ni : nv;
    if (n < 3) return;
    SyncSize();
    const State s = StateFor(st, (st ? st->blend : m_blend) == BlendMode::Blend);
    if (s.clipOn && (s.cx0 >= s.cx1 || s.cy0 >= s.cy1)) return;
    Vert* out = Reserve(s, (std::size_t)(n / 3) * 3);
    std::size_t k = 0;
    for (int i = 0; i + 3 <= n; i += 3) {
        const int a = idx ? idx[i] : i, b = idx ? idx[i + 1] : i + 1, c = idx ? idx[i + 2] : i + 2;
        if (a < 0 || b < 0 || c < 0 || a >= nv || b >= nv || c >= nv) continue;
        for (int j : {a, b, c}) {
            Vert& o = out[k++];
            o.x = (float)(v[j].position.x * (double)m_sx); o.y = (float)(v[j].position.y * (double)m_sy);
            o.r = v[j].color.r; o.g = v[j].color.g; o.b = v[j].color.b; o.a = v[j].color.a;
            if (st) { o.r = Mul255(o.r, st->mr); o.g = Mul255(o.g, st->mg); o.b = Mul255(o.b, st->mb); o.a = Mul255(o.a, st->ma); }
            o.u = v[j].tex_coord.x; o.v = v[j].tex_coord.y;
        }
    }
    m_batch.resize(m_batch.size() - ((std::size_t)(n / 3) * 3 - k));   // skipped triangles
}

// ---- render targets ----------------------------------------------------------------------------------------------------------
bool TrianglePainter::SetRenderTarget(ui2d::Tex tex) {
    TexRec* nt = nullptr;
    if (tex) { nt = (TexRec*)tex; if (!m_texs.count(nt) || !nt->target) return false; }
    if (nt) NotePainterTextureChange();   // whatever is drawn next changes that texture's pixels
    if (nt == m_target) return true;
    BackendUse(); FlushBatch();
    if (m_target) {   // back to the window's clip and scale
        m_clip = m_winClip; m_clipOn = m_winClipOn; m_sx = m_winSx; m_sy = m_winSy;
        m_target = nullptr;
    }
    if (nt) {
        m_winClip = m_clip; m_winClipOn = m_clipOn; m_winSx = m_sx; m_winSy = m_sy;
        m_clipOn = false; m_sx = m_sy = 1.0f;
        m_target = nt;
    }
    SyncSize();
    BackendBindTarget();
    return true;
}

// ---- the batch ---------------------------------------------------------------------------------------------------------------
TrianglePainter::State TrianglePainter::StateFor(const TexRec* t, bool blend) const {
    State s;
    s.tex = t;
    s.blend = blend;
    if (m_clipOn) {
        s.clipOn = true;
        if (m_clip.w <= 0 || m_clip.h <= 0) { s.cx0 = s.cy0 = s.cx1 = s.cy1 = 0; return s; }
        s.cx0 = std::max(0, Round(m_clip.x * (double)m_sx)); s.cy0 = std::max(0, Round(m_clip.y * (double)m_sy));
        s.cx1 = std::min(m_w, Round((m_clip.x + (double)m_clip.w) * m_sx)); s.cy1 = std::min(m_h, Round((m_clip.y + (double)m_clip.h) * m_sy));
    }
    return s;
}
// Room for `n` more vertices drawn with `s` (the batch so far is drawn first when its state differs).
TrianglePainter::Vert* TrianglePainter::Reserve(const State& s, std::size_t n) {
    if (!m_batch.empty() && !(s == m_state)) FlushBatch();
    m_state = s;
    const std::size_t at = m_batch.size();
    m_batch.resize(at + n);
    return m_batch.data() + at;
}
void TrianglePainter::FlushBatch() {
    if (m_batch.empty()) return;
    BackendUse();
    BackendBindTarget();
    BackendDraw(m_batch.data(), m_batch.size(), m_state);
    m_batch.clear();
}

// The device rectangle [x0, x1) x [y0, y1) in the draw colour: two triangles on whole pixel edges, so a pixel is covered
// exactly when its centre is inside, the same pixels the software painter fills.
void TrianglePainter::FillDev(int x0, int y0, int x1, int y1) {
    if (x0 >= x1 || y0 >= y1) return;
    const bool blend = m_blend == BlendMode::Blend;
    if (blend && m_a == 0) return;
    const State s = StateFor(nullptr, blend);
    if (s.clipOn && (s.cx0 >= s.cx1 || s.cy0 >= s.cy1)) return;
    Quad(Reserve(s, 6), (float)x0, (float)y0, (float)x1, (float)y1);
}
void TrianglePainter::Quad(Vert* o, float x0, float y0, float x1, float y1) const {
    const Vert a{x0, y0, m_r, m_g, m_b, m_a, 0, 0}, b{x1, y0, m_r, m_g, m_b, m_a, 0, 0};
    const Vert c{x1, y1, m_r, m_g, m_b, m_a, 0, 0}, d{x0, y1, m_r, m_g, m_b, m_a, 0, 0};
    o[0] = a; o[1] = b; o[2] = c; o[3] = a; o[4] = c; o[5] = d;
}
// Bresenham in device pixels, both ends included; runs along a row become one rectangle.
void TrianglePainter::Line(int x0, int y0, int x1, int y1) {
    const bool blend = m_blend == BlendMode::Blend;
    if (blend && m_a == 0) return;
    const long long dx = std::llabs((long long)x1 - x0), dy = -std::llabs((long long)y1 - y0);
    if (dx > 100000 || -dy > 100000) return;
    const int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
    long long err = dx + dy;
    int runX = x0, runY = y0, runEnd = x0;
    auto emit = [&]() { const int a = std::min(runX, runEnd), b = std::max(runX, runEnd); FillDev(a, runY, b + 1, runY + 1); };
    for (;;) {
        if (x0 == x1 && y0 == y1) break;
        const long long e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
        if (y0 != runY) { emit(); runX = x0; runY = y0; }
        runEnd = x0;
    }
    emit();
}

// A source rectangle of a texture into the destination rectangle (logical units), rotated by `angle` degrees about `centre`
// (relative to the destination's top-left; default its middle), flipped (1 = horizontal, 2 = vertical).
void TrianglePainter::Blit(ui2d::Tex tex, const ui2d::Rect* src, double dx, double dy, double dw, double dh, double angle, const ui2d::FPoint* centre, int flip) {
    TexRec* st = T(tex);
    if (!st || !(dw > 0) || !(dh > 0) || !std::isfinite(dx) || !std::isfinite(dy) || !std::isfinite(dw) || !std::isfinite(dh)) return;
    ui2d::Rect sr{0, 0, st->w, st->h};
    if (src) sr = *src;
    if (sr.x < 0 || sr.y < 0 || sr.w <= 0 || sr.h <= 0 || sr.x + (long long)sr.w > st->w || sr.y + (long long)sr.h > st->h) return;
    const State s = StateFor(st, st->blend == BlendMode::Blend);
    if (s.clipOn && (s.cx0 >= s.cx1 || s.cy0 >= s.cy1)) return;
    const double X = dx * m_sx, Y = dy * m_sy, Wd = dw * m_sx, Hd = dh * m_sy;
    double px[4] = {X, X + Wd, X + Wd, X}, py[4] = {Y, Y, Y + Hd, Y + Hd};
    const bool rotated = angle != 0.0 && std::isfinite(angle) && std::fmod(angle, 360.0) != 0.0;
    if (rotated) {
        const double cx = X + (centre ? centre->x * m_sx : Wd * 0.5), cy = Y + (centre ? centre->y * m_sy : Hd * 0.5);
        const double rad = angle * 3.14159265358979323846 / 180.0, cs = std::cos(rad), sn = std::sin(rad);
        for (int i = 0; i < 4; ++i) {
            const double ox = px[i] - cx, oy = py[i] - cy;
            px[i] = cx + ox * cs - oy * sn; py[i] = cy + ox * sn + oy * cs;
        }
    }
    float u0 = (float)((double)sr.x / st->w), u1 = (float)((double)(sr.x + sr.w) / st->w);
    float v0 = (float)((double)sr.y / st->h), v1 = (float)((double)(sr.y + sr.h) / st->h);
    if (flip & 1) std::swap(u0, u1);
    if (flip & 2) std::swap(v0, v1);
    const float us[4] = {u0, u1, u1, u0}, vs[4] = {v0, v0, v1, v1};
    Vert q[4];
    for (int i = 0; i < 4; ++i) q[i] = Vert{(float)px[i], (float)py[i], st->mr, st->mg, st->mb, st->ma, us[i], vs[i]};
    Vert* o = Reserve(s, 6);
    o[0] = q[0]; o[1] = q[1]; o[2] = q[2]; o[3] = q[0]; o[4] = q[2]; o[5] = q[3];
}

} // namespace okay::platform
