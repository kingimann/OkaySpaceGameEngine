// The software okay::platform::Painter. See OkayUI_SoftPainter.hpp.
#include "OkayUI_SoftPainter.hpp"
#include "OkayUI_SoftRaster.hpp"
#include "okay/Core/Jobs.hpp"   // EngineJobs: the frame's bands drawn on the engine's worker threads

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <thread>
#include <unordered_set>

namespace OkayUI {
namespace soft {
namespace {

using okay::platform::BlendMode;
using okay::platform::PainterKind;
using okay::platform::ScaleMode;
using okay::platform::TextureDesc;
namespace ui2d = okay::ui2d;

constexpr int kMaxDim = 16384;

std::uint64_t g_texUid = 0;   // every texture's own number (a new texture at a freed one's address is still a different texture)

struct STex {
    okay::platform::CountedTexture counted;   // its share of PainterTextures() (the memory report)
    std::uint64_t uid = ++g_texUid;
    std::uint64_t gen = 0;                     // goes up whenever its pixels change (UpdateTexture, drawn into as a target)
    int w = 0, h = 0;
    std::vector<std::uint8_t> px;
    BlendMode blend = BlendMode::Blend;
    ScaleMode scale = ScaleMode::Nearest;
    bool target = false;
    std::uint8_t mr = 255, mg = 255, mb = 255, ma = 255;
    raster::Tex View() const {
        raster::Tex t;
        t.w = w; t.h = h; t.rgba = px.data(); t.linear = scale == ScaleMode::Linear;
        t.modR = mr; t.modG = mg; t.modB = mb; t.modA = ma;
        return t;
    }
};

// Float coordinate to a pixel index; absurd and NaN values are pinned so no int conversion overflows.
inline int Pin(double v) { return !(v == v) ? 0 : (int)std::max(-1e8, std::min(1e8, v)); }

// The frame's damage hash: a 64-bit multiply-xorshift mix, one word at a time (a general hash construction; order matters).
inline std::uint64_t Mix(std::uint64_t h, std::uint64_t x) {
    h ^= x + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
    h *= 0xD6E8FEB86659FD93ull;
    return h ^ (h >> 32);
}

// Rows per band: the frame is drawn band by band (each band on any worker thread, every band in draw order) and a band whose
// draw list is the last frame's keeps its pixels.
constexpr int kBand = 32;
// Below this many pixels to draw, the bands are drawn on the calling thread only (a small frame is not worth the hand-off).
constexpr std::size_t kParallelPixels = 256 * 1024;

class SoftPainter final : public okay::platform::Painter {
public:
    SoftPainter(okay::platform::Window* win, int w, int h, bool vsync) : m_win(win), m_vsync(vsync) { Resize(w, h); }
    ~SoftPainter() override {
        ReleaseCachedTextures();
        for (STex* t : m_texs) delete t;
    }

    PainterKind Kind() const override { return PainterKind::Software; }
    void SetThreads(bool on) { m_threads = on; }

    // ---- target ---------------------------------------------------------------------------
    void OutputSize(int* w, int* h) override { SyncSize(); if (w) *w = m_w; if (h) *h = m_h; }
    // Clear and Geometry are recorded and drawn later, all at once (Flush), in bands of rows: on several threads, and only the bands
    // whose draw list changed since the last frame (see DrawRecorded). Everything else that reads or writes pixels flushes first.
    void Clear() override {
        SyncSize();
        if (m_ops.empty()) m_frameClean = true;   // a frame that starts with a clear of the whole target: its bands can be compared
        OpRec o; o.clear = true; o.c[0] = m_r; o.c[1] = m_g; o.c[2] = m_b; o.c[3] = m_a;
        o.key = Mix(Mix(1, ((std::uint64_t)m_r << 24) | ((std::uint64_t)m_g << 16) | ((std::uint64_t)m_b << 8) | m_a), (std::uint64_t)m_w << 32 | (std::uint32_t)m_h);
        m_ops.push_back(o);
        TriRec t; t.op = (int)m_ops.size() - 1; t.y0 = 0; t.y1 = m_h;
        m_tris.push_back(t);
    }
    void SetBlendMode(BlendMode m) override { m_blend = m; }
    BlendMode GetBlendMode() override { return m_blend; }
    void SetDrawColor(std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a) override { m_r = r; m_g = g; m_b = b; m_a = a; }

    // ---- clip and scale ---------------------------------------------------------------------
    void SetClipRect(const ui2d::Rect* r) override { if (r) { m_clipOn = true; m_clip = *r; } else m_clipOn = false; }
    void GetClipRect(ui2d::Rect* r) override { if (r) *r = m_clipOn ? m_clip : ui2d::Rect{0, 0, 0, 0}; }
    bool IsClipEnabled() override { return m_clipOn; }
    void SetScale(float sx, float sy) override { if (sx > 0 && sy > 0 && std::isfinite(sx) && std::isfinite(sy)) { m_sx = sx; m_sy = sy; } }

    // ---- primitives -------------------------------------------------------------------------
    void FillRect(const ui2d::Rect* r) override {
        if (!r) { FillDev(0, 0, m_w, m_h); return; }
        FillDev(Round(r->x * (double)m_sx), Round(r->y * (double)m_sy),
                Round((r->x + (double)r->w) * m_sx), Round((r->y + (double)r->h) * m_sy));
    }
    void FillRectF(const ui2d::FRect* r) override {
        if (!r) { FillDev(0, 0, m_w, m_h); return; }
        // A pixel is covered when its centre is inside the rectangle.
        FillDev(CeilC(r->x * (double)m_sx), CeilC(r->y * (double)m_sy),
                CeilC((r->x + (double)r->w) * m_sx), CeilC((r->y + (double)r->h) * m_sy));
    }
    void DrawRect(const ui2d::Rect* r) override {
        ui2d::Rect full{0, 0, (int)std::lround(m_w / m_sx), (int)std::lround(m_h / m_sy)};
        const ui2d::Rect rc = r ? *r : full;
        if (rc.w <= 0 || rc.h <= 0) return;
        const int x0 = Round(rc.x * (double)m_sx), y0 = Round(rc.y * (double)m_sy);
        const int x1 = std::max(x0 + 1, Round((rc.x + (double)rc.w) * m_sx)), y1 = std::max(y0 + 1, Round((rc.y + (double)rc.h) * m_sy));
        FillDev(x0, y0, x1, y0 + 1);          // top
        if (y1 - 1 > y0) FillDev(x0, y1 - 1, x1, y1);   // bottom
        if (y1 - y0 > 2) { FillDev(x0, y0 + 1, x0 + 1, y1 - 1); if (x1 - 1 > x0) FillDev(x1 - 1, y0 + 1, x1, y1 - 1); }
    }
    void DrawPoint(int x, int y) override {
        const int dx = Round((x + 0.5) * m_sx - 0.5), dy = Round((y + 0.5) * m_sy - 0.5);
        FillDev(dx, dy, dx + std::max(1, Round(m_sx)), dy + std::max(1, Round(m_sy)));
    }
    void DrawLine(int x0, int y0, int x1, int y1) override { Line(Round(x0 * (double)m_sx), Round(y0 * (double)m_sy), Round(x1 * (double)m_sx), Round(y1 * (double)m_sy)); }
    void DrawLineF(float x0, float y0, float x1, float y1) override { Line(Pin(std::floor(x0 * (double)m_sx)), Pin(std::floor(y0 * (double)m_sy)), Pin(std::floor(x1 * (double)m_sx)), Pin(std::floor(y1 * (double)m_sy))); }

    // ---- textures ---------------------------------------------------------------------------
    ui2d::Tex CreateTexture(const TextureDesc& d, const std::uint8_t* rgba) override {
        if (d.width <= 0 || d.height <= 0 || d.width > kMaxDim || d.height > kMaxDim) return nullptr;
        STex* t = new STex();
        t->w = d.width; t->h = d.height; t->blend = d.blend; t->scale = d.scale; t->target = d.target;
        t->px.assign((std::size_t)d.width * (std::size_t)d.height * 4, 0);
        if (rgba) std::memcpy(t->px.data(), rgba, t->px.size());
        m_texs.insert(t);
        t->counted.Count(t->w, t->h);
        return t;
    }
    bool UpdateTexture(ui2d::Tex tex, const ui2d::Rect* r, const void* rgba, int pitch) override {
        STex* t = T(tex);
        if (!t || !rgba) return false;
        DrawRecorded();   // what was recorded drew with the old pixels
        ui2d::Rect rc{0, 0, t->w, t->h};
        if (r) rc = *r;
        if (rc.x < 0 || rc.y < 0 || rc.w <= 0 || rc.h <= 0 || rc.x + (long long)rc.w > t->w || rc.y + (long long)rc.h > t->h) return false;
        if (pitch < rc.w * 4) return false;
        okay::platform::NotePainterTextureChange();
        ++t->gen;
        const std::uint8_t* src = (const std::uint8_t*)rgba;
        for (int y = 0; y < rc.h; ++y)
            std::memcpy(&t->px[((std::size_t)(rc.y + y) * (std::size_t)t->w + (std::size_t)rc.x) * 4], src + (std::size_t)y * (std::size_t)pitch, (std::size_t)rc.w * 4);
        return true;
    }
    // ---- render targets: the frame buffer is swapped with the texture's pixels, clip and scale kept per target ------------
    bool SetRenderTarget(ui2d::Tex tex) override {
        STex* nt = nullptr;
        if (tex) { nt = (STex*)tex; if (!m_texs.count(nt) || !nt->target) return false; }
        if (nt) okay::platform::NotePainterTextureChange();   // whatever is drawn next changes that texture's pixels
        if (nt) ++nt->gen;
        if (nt == m_target) return true;
        DrawRecorded();
        LeaveTarget();
        if (nt) {
            m_winPx = std::move(m_px); m_winW = m_w; m_winH = m_h;
            m_winClip = m_clip; m_winClipOn = m_clipOn; m_winSx = m_sx; m_winSy = m_sy;
            m_px = std::move(nt->px); m_w = nt->w; m_h = nt->h;
            m_clipOn = false; m_sx = m_sy = 1.0f;
            m_target = nt;
        }
        return true;
    }
    ui2d::Tex GetRenderTarget() override { return m_target; }
    void Flush() override { DrawRecorded(); }
    bool GetDrawColor(std::uint8_t* r, std::uint8_t* g, std::uint8_t* b, std::uint8_t* a) override { if (r) *r = m_r; if (g) *g = m_g; if (b) *b = m_b; if (a) *a = m_a; return true; }
    std::string DriverName() override { return "software"; }
    void DestroyTexture(ui2d::Tex tex) override {
        DrawRecorded();
        if ((STex*)tex == m_target) LeaveTarget();
        STex* t = T(tex);
        if (!t) return;
        m_texs.erase(t);
        delete t;
    }
    void SetTextureBlendMode(ui2d::Tex t, BlendMode m) override { if (STex* s = T(t)) s->blend = m; }
    void SetTextureScaleMode(ui2d::Tex t, ScaleMode m) override { if (STex* s = T(t)) s->scale = m; }
    void QueryTexture(ui2d::Tex t, int* w, int* h) override {
        STex* s = (STex*)t == m_target ? m_target : T(t);
        if (w) *w = s ? s->w : 0;
        if (h) *h = s ? s->h : 0;
    }
    void SetTextureColorMod(ui2d::Tex t, std::uint8_t r, std::uint8_t g, std::uint8_t b) override { if (STex* s = T(t)) { s->mr = r; s->mg = g; s->mb = b; } }
    void SetTextureAlphaMod(ui2d::Tex t, std::uint8_t a) override { if (STex* s = T(t)) s->ma = a; }

    void Copy(ui2d::Tex t, const ui2d::Rect* s, const ui2d::Rect* d) override {
        if (d) Blit(t, s, d->x, d->y, d->w, d->h, 0.0, nullptr, 0);
        else Blit(t, s, 0, 0, m_w / m_sx, m_h / m_sy, 0.0, nullptr, 0);
    }
    void CopyF(ui2d::Tex t, const ui2d::Rect* s, const ui2d::FRect* d) override {
        if (d) Blit(t, s, d->x, d->y, d->w, d->h, 0.0, nullptr, 0);
        else Blit(t, s, 0, 0, m_w / m_sx, m_h / m_sy, 0.0, nullptr, 0);
    }
    void CopyEx(ui2d::Tex t, const ui2d::Rect* s, const ui2d::Rect* d, double angle, const ui2d::Point* c, int flip) override {
        ui2d::FPoint fc; if (c) fc = ui2d::FPoint{(float)c->x, (float)c->y};
        if (d) Blit(t, s, d->x, d->y, d->w, d->h, angle, c ? &fc : nullptr, flip);
        else Blit(t, s, 0, 0, m_w / m_sx, m_h / m_sy, angle, c ? &fc : nullptr, flip);
    }
    void CopyExF(ui2d::Tex t, const ui2d::Rect* s, const ui2d::FRect* d, double angle, const ui2d::FPoint* c, int flip) override {
        if (d) Blit(t, s, d->x, d->y, d->w, d->h, angle, c, flip);
        else Blit(t, s, 0, 0, m_w / m_sx, m_h / m_sy, angle, c, flip);
    }

    void Geometry(ui2d::Tex tex, const ui2d::Vertex* v, int nv, const int* idx, int ni) override {
        if (!v || nv <= 0) return;
        STex* st = tex ? T(tex) : nullptr;
        if (tex && !st) return;
        raster::Tex view; if (st) view = st->View();
        const bool blend = (st ? st->blend : m_blend) == BlendMode::Blend;
        const int n = idx ? ni : nv;
        if (n < 3) return;
        const raster::Clip clip = DevClip();
        if (clip.x0 >= clip.x1 || clip.y0 >= clip.y1) return;
        OpRec o; o.tex = st; if (st) o.view = view; o.blend = blend; o.clip = clip;
        std::uint64_t k = Mix(2, st ? st->uid : 0);
        k = Mix(k, st ? st->gen : 0);
        k = Mix(k, ((std::uint64_t)view.modR << 24) | ((std::uint64_t)view.modG << 16) | ((std::uint64_t)view.modB << 8) | view.modA);
        k = Mix(k, (view.linear ? 2u : 0u) | (blend ? 1u : 0u));
        k = Mix(k, (std::uint64_t)(std::uint32_t)clip.x0 << 32 | (std::uint32_t)clip.y0);
        k = Mix(k, (std::uint64_t)(std::uint32_t)clip.x1 << 32 | (std::uint32_t)clip.y1);
        o.key = k;
        bool opAdded = false;
        auto V = [&](int i) {
            DrawVertex d;
            d.x = v[i].position.x * m_sx; d.y = v[i].position.y * m_sy;
            d.r = v[i].color.r; d.g = v[i].color.g; d.b = v[i].color.b; d.a = v[i].color.a;
            d.u = v[i].tex_coord.x; d.v = v[i].tex_coord.y;
            return d;
        };
        for (int i = 0; i + 3 <= n; i += 3) {
            const int a = idx ? idx[i] : i, b = idx ? idx[i + 1] : i + 1, c = idx ? idx[i + 2] : i + 2;
            if (a < 0 || b < 0 || c < 0 || a >= nv || b >= nv || c >= nv) continue;
            TriRec t; t.v[0] = V(a); t.v[1] = V(b); t.v[2] = V(c);
            double area = 0; std::int64_t box[4];
            if (!raster::PixelBox(clip, m_w, m_h, t.v[0], t.v[1], t.v[2], area, box)) continue;   // draws no pixel
            t.y0 = (int)box[1]; t.y1 = (int)box[3];
            if (!opAdded) { m_ops.push_back(o); opAdded = true; }
            t.op = (int)m_ops.size() - 1;
            m_tris.push_back(t);
        }
    }

    // ---- the frame --------------------------------------------------------------------------
    void Present() override {
        DrawRecorded();
        if (m_win) m_win->PresentPixels(m_px.data(), m_w, m_h);
        if (!m_win || !m_vsync) return;
        // A software present has no display sync: wait for the next refresh period instead of spinning.
        using clock = std::chrono::steady_clock;
        int hz = m_win->RefreshRateHz();
        if (hz < 20 || hz > 360) hz = 60;
        const auto period = std::chrono::microseconds(1000000 / hz);
        const auto now = clock::now();
        auto target = m_lastPresent + period;
        if (m_lastPresent.time_since_epoch().count() != 0 && now < target) { std::this_thread::sleep_until(target); m_lastPresent = target; }
        else m_lastPresent = now;
    }
    bool SetVSync(bool on) override { m_vsync = on; return false; }   // paced, not display-synced
    bool ReadPixels(std::vector<std::uint8_t>& rgba, int& w, int& h) override {
        SyncSize();
        DrawRecorded();
        w = m_w; h = m_h; rgba = m_px;
        return !rgba.empty();
    }

private:
    STex* T(ui2d::Tex t) const {   // a texture that is the render target right now is not available as a source
        STex* s = (STex*)t;
        return s && s != m_target && m_texs.count(s) ? s : nullptr;
    }
    static int Round(double v) { return Pin(std::floor(v + 0.5)); }
    static int CeilC(double v) { return Pin(std::ceil(v - 0.5)); }   // first pixel whose centre is >= v

    void LeaveTarget() {   // give the target its pixels back and restore the window's frame buffer
        if (!m_target) return;
        DrawRecorded();
        m_target->px = std::move(m_px);
        m_px = std::move(m_winPx); m_w = m_winW; m_h = m_winH;
        m_clip = m_winClip; m_clipOn = m_winClipOn; m_sx = m_winSx; m_sy = m_winSy;
        m_target = nullptr;
    }
    void Resize(int w, int h) {
        DrawRecorded();
        m_hashOk = false;
        w = std::max(1, std::min(kMaxDim, w)); h = std::max(1, std::min(kMaxDim, h));
        m_w = w; m_h = h;
        m_px.assign((std::size_t)w * (std::size_t)h * 4, 0);
    }
    void SyncSize() {
        if (!m_win || m_target) return;   // a render target keeps its own size
        int w = 0, h = 0;
        m_win->GetDrawableSize(w, h);
        if (w > 0 && h > 0 && (w != m_w || h != m_h)) Resize(w, h);
    }
    raster::Clip DevClip() const {
        raster::Clip c{0, 0, m_w, m_h};
        if (m_clipOn) {
            if (m_clip.w <= 0 || m_clip.h <= 0) return raster::Clip{0, 0, 0, 0};
            const std::int64_t x0 = Round(m_clip.x * (double)m_sx), y0 = Round(m_clip.y * (double)m_sy);
            const std::int64_t x1 = Round((m_clip.x + (double)m_clip.w) * m_sx), y1 = Round((m_clip.y + (double)m_clip.h) * m_sy);
            c.x0 = std::max<std::int64_t>(c.x0, x0); c.y0 = std::max<std::int64_t>(c.y0, y0);
            c.x1 = std::min<std::int64_t>(c.x1, x1); c.y1 = std::min<std::int64_t>(c.y1, y1);
        }
        return c;
    }
    // Fill the device rectangle [x0, x1) x [y0, y1) with the draw colour, clipped.
    void FillDev(int x0, int y0, int x1, int y1) {
        const raster::Clip c = DevClip();
        x0 = (int)std::max<std::int64_t>(x0, c.x0); y0 = (int)std::max<std::int64_t>(y0, c.y0);
        x1 = (int)std::min<std::int64_t>(x1, c.x1); y1 = (int)std::min<std::int64_t>(y1, c.y1);
        if (x0 >= x1 || y0 >= y1) return;
        const bool blend = m_blend == BlendMode::Blend;
        if (blend && m_a == 0) return;
        DrawRecorded();
        Touched();
        for (int y = y0; y < y1; ++y) {
            std::uint8_t* d = &m_px[((std::size_t)y * (std::size_t)m_w + (std::size_t)x0) * 4];
            for (int x = x0; x < x1; ++x, d += 4) raster::Put(d, m_r, m_g, m_b, m_a, blend);
        }
    }
    void Line(int x0, int y0, int x1, int y1) {   // device pixels, both ends included
        DrawRecorded();
        Touched();
        const raster::Clip c = DevClip();
        const bool blend = m_blend == BlendMode::Blend;
        if (blend && m_a == 0) return;
        const long long dx = std::llabs((long long)x1 - x0), dy = -std::llabs((long long)y1 - y0);
        if (dx > 100000 || -dy > 100000) {   // absurd: clip against the clip box by walking only the visible part is not worth it
            return;
        }
        const int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
        long long err = dx + dy;
        for (;;) {
            if (x0 >= c.x0 && x0 < c.x1 && y0 >= c.y0 && y0 < c.y1)
                raster::Put(&m_px[((std::size_t)y0 * (std::size_t)m_w + (std::size_t)x0) * 4], m_r, m_g, m_b, m_a, blend);
            if (x0 == x1 && y0 == y1) break;
            const long long e2 = 2 * err;
            if (e2 >= dy) { err += dy; x0 += sx; }
            if (e2 <= dx) { err += dx; y0 += sy; }
        }
    }

    // Copy the source rectangle of a texture into the destination rectangle (logical units), optionally rotated
    // about `centre` (relative to the destination's top-left; default its middle) and flipped. A pixel is drawn
    // when its centre is inside the (rotated) destination.
    void Blit(ui2d::Tex tex, const ui2d::Rect* src, double dx, double dy, double dw, double dh, double angle,
              const ui2d::FPoint* centre, int flip) {
        DrawRecorded();
        Touched();
        STex* st = T(tex);
        if (!st || !(dw > 0) || !(dh > 0) || !std::isfinite(dx) || !std::isfinite(dy) || !std::isfinite(dw) || !std::isfinite(dh)) return;
        ui2d::Rect sr{0, 0, st->w, st->h};
        if (src) sr = *src;
        if (sr.x < 0 || sr.y < 0 || sr.w <= 0 || sr.h <= 0 || sr.x + (long long)sr.w > st->w || sr.y + (long long)sr.h > st->h) return;
        const raster::Tex view = st->View();
        const bool blend = st->blend == BlendMode::Blend;
        const raster::Clip clip = DevClip();
        // device rectangle
        const double X = dx * m_sx, Y = dy * m_sy, W = dw * m_sx, H = dh * m_sy;
        const bool flipH = (flip & 1) != 0, flipV = (flip & 2) != 0;
        const bool modded = view.modR != 255 || view.modG != 255 || view.modB != 255 || view.modA != 255;
        const bool rotated = angle != 0.0 && std::isfinite(angle) && std::fmod(angle, 360.0) != 0.0;

        // The pixel box to visit.
        double bx0, by0, bx1, by1;
        double cx = 0, cy = 0, cs = 1, sn = 0;   // rotation about the centre: inverse applied to each pixel centre
        if (rotated) {
            cx = X + (centre ? centre->x * m_sx : W * 0.5); cy = Y + (centre ? centre->y * m_sy : H * 0.5);
            const double rad = angle * 3.14159265358979323846 / 180.0;
            cs = std::cos(rad); sn = std::sin(rad);
            const double px[4] = {X, X + W, X + W, X}, py[4] = {Y, Y, Y + H, Y + H};
            bx0 = by0 = 1e30; bx1 = by1 = -1e30;
            for (int i = 0; i < 4; ++i) {   // forward rotation of the corners
                const double rx = cx + (px[i] - cx) * cs - (py[i] - cy) * sn, ry = cy + (px[i] - cx) * sn + (py[i] - cy) * cs;
                bx0 = std::min(bx0, rx); bx1 = std::max(bx1, rx); by0 = std::min(by0, ry); by1 = std::max(by1, ry);
            }
        } else { bx0 = X; by0 = Y; bx1 = X + W; by1 = Y + H; }
        std::int64_t x0 = Pin(std::floor(bx0)), y0 = Pin(std::floor(by0)), x1 = Pin(std::ceil(bx1)), y1 = Pin(std::ceil(by1));
        x0 = std::max<std::int64_t>(x0, clip.x0); y0 = std::max<std::int64_t>(y0, clip.y0);
        x1 = std::min<std::int64_t>(x1, clip.x1); y1 = std::min<std::int64_t>(y1, clip.y1);
        if (x0 >= x1 || y0 >= y1) return;

        const double invW = 1.0 / W, invH = 1.0 / H;
        if (!rotated && !view.linear) {
            // The common case (sprites, the 3D frame, UI images): no rotation, nearest. The texel column of each
            // pixel is worked out once for the whole rectangle instead of once per pixel.
            m_cols.resize((std::size_t)(x1 - x0));
            for (std::int64_t x = x0; x < x1; ++x) {
                const double lx = (double)x + 0.5 - X;
                if (lx < 0 || lx >= W) { m_cols[(std::size_t)(x - x0)] = -1; continue; }
                double fu = lx * invW;
                if (flipH) fu = 1.0 - fu;
                m_cols[(std::size_t)(x - x0)] = std::max(0, std::min(st->w - 1, (int)std::floor(sr.x + fu * sr.w)));
            }
            for (std::int64_t y = y0; y < y1; ++y) {
                const double ly = (double)y + 0.5 - Y;
                if (ly < 0 || ly >= H) continue;
                double fv = ly * invH;
                if (flipV) fv = 1.0 - fv;
                const int ty = std::max(0, std::min(st->h - 1, (int)std::floor((sr.y + fv * sr.h))));
                const std::uint8_t* trow = &st->px[(std::size_t)ty * (std::size_t)st->w * 4];
                std::uint8_t* row = &m_px[((std::size_t)y * (std::size_t)m_w) * 4];
                for (std::int64_t x = x0; x < x1; ++x) {
                    const int tx = m_cols[(std::size_t)(x - x0)];
                    if (tx < 0) continue;
                    const std::uint8_t* t = trow + (std::size_t)tx * 4;
                    int r = t[0], g = t[1], b = t[2], a = t[3];
                    if (modded) { r = raster::Div255(r * view.modR); g = raster::Div255(g * view.modG); b = raster::Div255(b * view.modB); a = raster::Div255(a * view.modA); }
                    if (a == 0 && blend) continue;
                    raster::Put(row + (std::size_t)x * 4, r, g, b, a, blend);
                }
            }
            return;
        }
        for (std::int64_t y = y0; y < y1; ++y) {
            std::uint8_t* row = &m_px[((std::size_t)y * (std::size_t)m_w) * 4];
            for (std::int64_t x = x0; x < x1; ++x) {
                double lx = (double)x + 0.5, ly = (double)y + 0.5;
                if (rotated) {   // undo the rotation about the centre
                    const double ox = lx - cx, oy = ly - cy;
                    lx = cx + ox * cs + oy * sn; ly = cy - ox * sn + oy * cs;
                }
                lx -= X; ly -= Y;
                if (lx < 0 || ly < 0 || lx >= W || ly >= H) continue;
                double fu = lx * invW, fv = ly * invH;
                if (flipH) fu = 1.0 - fu;
                if (flipV) fv = 1.0 - fv;
                const double u = (sr.x + fu * sr.w) / st->w, v = (sr.y + fv * sr.h) / st->h;
                int t[4];
                raster::Sample(view, u, v, t);
                int r = t[0], g = t[1], b = t[2], a = t[3];
                if (modded) { r = raster::Div255(r * view.modR); g = raster::Div255(g * view.modG); b = raster::Div255(b * view.modB); a = raster::Div255(a * view.modA); }
                if (a == 0 && blend) continue;
                raster::Put(row + (std::size_t)x * 4, r, g, b, a, blend);
            }
        }
    }

    // ---- the recorded frame ---------------------------------------------------------------------
    struct OpRec {                       // the state one Clear or one Geometry call drew with
        bool clear = false;
        std::uint8_t c[4] = {0, 0, 0, 0};    // Clear: the colour
        STex* tex = nullptr;
        raster::Tex view;
        bool blend = true;
        raster::Clip clip{0, 0, 0, 0};
        std::uint64_t key = 0;               // a hash of all of the above (the damage check)
    };
    struct TriRec { int op = 0; int y0 = 0, y1 = 0; DrawVertex v[3]; };   // one triangle in device pixels and the rows it can touch

    /// Draw what was recorded. A frame that started with a whole-target Clear on the window (nothing drawn in between) is compared band
    /// by band with the last such frame: a band whose list of draws (every triangle that can touch it, with its texture, texture
    /// contents, clip and blend, in order) hashes the same keeps the pixels it already has, since drawing it again would give the same
    /// pixels. Any other drawing on the window draws every band and forgets the stored hashes (Touched).
    /// Pixels are about to be written outside the recorded draw list: on the window, the stored band hashes no longer describe them.
    void Touched() { if (!m_target) m_hashOk = false; }

    void DrawRecorded() {
        if (m_tris.empty()) { m_ops.clear(); m_frameClean = false; return; }
        const int nb = (m_h + kBand - 1) / kBand;
        if ((int)m_bins.size() < nb) m_bins.resize((std::size_t)nb);
        for (int b = 0; b < nb; ++b) m_bins[(std::size_t)b].clear();
        for (std::size_t i = 0; i < m_tris.size(); ++i) {
            const TriRec& t = m_tris[i];
            const int b0 = std::max(0, t.y0 / kBand), b1 = std::min(nb - 1, (t.y1 - 1) / kBand);
            for (int b = b0; b <= b1; ++b) m_bins[(std::size_t)b].push_back((std::uint32_t)i);
        }
        m_dirty.assign((std::size_t)nb, 1);
        if (!m_target) {
            if (m_frameClean) {
                m_newHash.assign((std::size_t)nb, 0);
                for (int b = 0; b < nb; ++b) {
                    std::uint64_t h = 0x84222325CBF29CE4ull;
                    for (std::uint32_t i : m_bins[(std::size_t)b]) {
                        const TriRec& t = m_tris[i];
                        h = Mix(h, m_ops[(std::size_t)t.op].key);
                        if (!m_ops[(std::size_t)t.op].clear) {
                            std::uint32_t w[15];
                            std::memcpy(w, t.v, sizeof w);
                            for (int k = 0; k < 15; k += 3) h = Mix(h, ((std::uint64_t)w[k] << 32 | w[k + 1]) ^ ((std::uint64_t)w[k + 2] * 0xA24BAED4963EE407ull));
                        }
                    }
                    m_newHash[(std::size_t)b] = h;
                }
                if (m_hashOk && (int)m_bandHash.size() == nb)
                    for (int b = 0; b < nb; ++b) m_dirty[(std::size_t)b] = m_newHash[(std::size_t)b] != m_bandHash[(std::size_t)b];
                m_bandHash.swap(m_newHash);
                m_hashOk = true;
            } else m_hashOk = false;   // the window's pixels are no longer what the stored hashes describe
        }
        m_todo.clear();
        std::size_t pixels = 0;
        for (int b = 0; b < nb; ++b) if (m_dirty[(std::size_t)b]) { m_todo.push_back(b); pixels += (std::size_t)m_w * (std::size_t)std::min(kBand, m_h - b * kBand); }
        m_lastDrawnRows = 0;
        for (int b : m_todo) m_lastDrawnRows += std::min(kBand, m_h - b * kBand);
        auto drawBand = [this](std::size_t k) {
            const int b = m_todo[k];
            const std::int64_t r0 = (std::int64_t)b * kBand, r1 = std::min<std::int64_t>(m_h, r0 + kBand);
            raster::Surface surf{m_px.data(), m_w, m_h};
            for (std::uint32_t i : m_bins[(std::size_t)b]) {
                const TriRec& t = m_tris[i];
                const OpRec& o = m_ops[(std::size_t)t.op];
                if (o.clear) {
                    std::uint8_t* row = &m_px[(std::size_t)r0 * (std::size_t)m_w * 4];
                    raster::FillPixels(row, m_w, o.c);
                    for (std::int64_t y = r0 + 1; y < r1; ++y) std::memcpy(&m_px[(std::size_t)y * (std::size_t)m_w * 4], row, (std::size_t)m_w * 4);
                    continue;
                }
                raster::Clip c = o.clip;
                c.y0 = std::max(c.y0, r0); c.y1 = std::min(c.y1, r1);
                if (c.y0 >= c.y1) continue;
                raster::Triangle(surf, c, o.tex ? &o.view : nullptr, o.blend, t.v[0], t.v[1], t.v[2]);
            }
        };
        if (m_todo.size() > 1 && pixels >= kParallelPixels && m_threads) {
            okay::EngineJobs().ParallelFor(0, m_todo.size(), 1, [&](std::size_t k) { drawBand(k); });
        } else {
            for (std::size_t k = 0; k < m_todo.size(); ++k) drawBand(k);
        }
        m_ops.clear(); m_tris.clear();
        m_frameClean = false;
    }

    okay::platform::Window* m_win;
    bool m_vsync;
    std::vector<OpRec> m_ops;
    std::vector<TriRec> m_tris;
    std::vector<std::vector<std::uint32_t>> m_bins;   // per band: the recorded triangles that can touch it, in draw order
    std::vector<std::uint64_t> m_bandHash, m_newHash; // per band: the last drawn frame's draw-list hash
    std::vector<char> m_dirty;
    std::vector<int> m_todo;
    bool m_frameClean = false, m_hashOk = false;
    bool m_threads = true;
public:
    int m_lastDrawnRows = 0;   // rows the last flush drew (SoftPainterLastDrawnRows)
private:
    int m_w = 0, m_h = 0;
    std::vector<std::uint8_t> m_px;
    STex* m_target = nullptr;                     // the render target, or null (the window)
    std::vector<std::uint8_t> m_winPx; int m_winW = 0, m_winH = 0; ui2d::Rect m_winClip{0, 0, 0, 0}; bool m_winClipOn = false; float m_winSx = 1, m_winSy = 1;
    std::uint8_t m_r = 0, m_g = 0, m_b = 0, m_a = 255;
    BlendMode m_blend = BlendMode::None;     // SDL's default draw blend mode
    bool m_clipOn = false;
    ui2d::Rect m_clip{0, 0, 0, 0};
    float m_sx = 1.0f, m_sy = 1.0f;
    std::unordered_set<STex*> m_texs;
    std::vector<int> m_cols;   // Blit scratch: the source column of each destination pixel
    std::chrono::steady_clock::time_point m_lastPresent{};
};

} // namespace

int SoftPainterLastDrawnRows(okay::platform::Painter& p) {
    SoftPainter* s = dynamic_cast<SoftPainter*>(&p);
    return s ? s->m_lastDrawnRows : -1;
}
void SetSoftPainterThreads(okay::platform::Painter& p, bool on) {
    if (SoftPainter* s = dynamic_cast<SoftPainter*>(&p)) s->SetThreads(on);
}

std::unique_ptr<okay::platform::Painter> CreateBitmapPainter(int w, int h) {
    if (w < 1 || h < 1 || w > kMaxDim || h > kMaxDim) return nullptr;
    return std::unique_ptr<okay::platform::Painter>(new SoftPainter(nullptr, w, h, false));
}

std::unique_ptr<okay::platform::Painter> CreateWindowPainter(okay::platform::Window& w, const okay::platform::PainterDesc& d, std::string* err) {
    int dw = 0, dh = 0;
    w.GetDrawableSize(dw, dh);
    if (dw < 1 || dh < 1) { if (err) *err = "the window has no drawable size"; return nullptr; }
    return std::unique_ptr<okay::platform::Painter>(new SoftPainter(&w, dw, dh, d.vsync));
}

// ---- OkayUI's frame through any painter ---------------------------------------------------------
FrameDrawer::~FrameDrawer() { if (m_atlas) m_p.DestroyTexture(m_atlas); }

void FrameDrawer::Draw(const DrawData& data) {
    static_assert(sizeof(DrawVertex) == sizeof(ui2d::Vertex), "DrawVertex must match ui2d::Vertex");
    if (!data.vertices || !data.indices || data.vertexCount <= 0 || data.indexCount <= 0 || data.cmdCount <= 0 || !data.cmds) return;
    if (data.vertexStride != (int)sizeof(DrawVertex)) return;
    // The launcher look's atlas: one painter texture, linear like the GPU backend, kept while the atlas stays the same.
    if (data.atlasTexture && data.atlasRgba && data.atlasW > 0 && data.atlasH > 0) {
        if (m_atlas && (m_atlasKey != data.atlasTexture || m_atlasW != data.atlasW || m_atlasH != data.atlasH)) { m_p.DestroyTexture(m_atlas); m_atlas = nullptr; }
        if (!m_atlas) {
            okay::platform::TextureDesc td; td.width = data.atlasW; td.height = data.atlasH; td.scale = okay::platform::ScaleMode::Linear;
            m_atlas = m_p.CreateTexture(td, data.atlasRgba);
            m_atlasKey = data.atlasTexture; m_atlasW = data.atlasW; m_atlasH = data.atlasH;
        }
    }
    const okay::platform::BlendMode savedBlend = m_p.GetBlendMode();
    const bool hadClip = m_p.IsClipEnabled();
    ui2d::Rect savedClip{0, 0, 0, 0};
    m_p.GetClipRect(&savedClip);
    m_p.SetBlendMode(okay::platform::BlendMode::Blend);
    const ui2d::Vertex* vtx = (const ui2d::Vertex*)data.vertices;
    for (int i = 0; i < data.cmdCount; ++i) {
        const DrawCmd& c = data.cmds[i];
        if (c.idxCount < 3 || c.idxOffset < 0 || (long long)c.idxOffset + c.idxCount > data.indexCount) continue;
        ui2d::Tex tex = nullptr;
        if (c.texture) {
            if (c.texture == data.atlasTexture) { tex = m_atlas; if (!tex) continue; }
            else if (okay::TtfFont* f = FallbackFontOf(c.texture)) {
                tex = m_p.FontAtlas(f);
                if (!tex) continue;
                // The painter keeps one texture per face, shared with the host's own text (UIRenderer draws through FontAtlas too and
                // leaves the texture's colour and alpha mod at its last text colour): ours is tinted by the vertex colours only.
                m_p.SetTextureColorMod(tex, 255, 255, 255);
                m_p.SetTextureAlphaMod(tex, 255);
            }
            else tex = const_cast<void*>(c.texture);   // a texture the app made on this painter (OkayUI::Image)
        }
        if (c.clipOn) { const ui2d::Rect r{c.clipX, c.clipY, c.clipW, c.clipH}; m_p.SetClipRect(&r); }
        else m_p.SetClipRect(nullptr);
        m_p.Geometry(tex, vtx, data.vertexCount, data.indices + c.idxOffset, c.idxCount);
    }
    m_p.SetClipRect(hadClip ? &savedClip : nullptr);
    m_p.SetBlendMode(savedBlend);
}

} // namespace soft
} // namespace OkayUI
