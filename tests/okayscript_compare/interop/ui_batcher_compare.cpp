// The game UI's batch painter (engine/src/UI/UIBatcher.cpp: okay::ui2d::BatchPainter, which turns UI draw calls into
// triangles on two atlas pages and hands them to a backend in as few Geometry calls as it can) against the batching
// decisions of its OkayScript port (okayscript/engine/ui/batcher.okay through batcher_c.okay, compiled with
// `okayscript build --emit obj` and linked here). The C++ draws into a recording backend that writes down every call it
// gets (atlas uploads with their sizes, texture and image filters, clip rects, Geometry with its vertices and indexes,
// colour and alpha mods, copies of images with their own texture, own textures made); the port writes the same list.
// Random sequences of draw calls on both: images of random sizes loaded (small ones packed on page 1, which doubles up
// to 4096 when full; ones over 512 or that no longer fit get their own texture), colours, filled and outlined
// rectangles (also empty and negative), rectangle lists, lines in every direction, points, clip rects (also repeats of
// the same one), scales (also 0, negative and NaN), image copies with and without a source rect, turned with and
// without a centre, flipped, raw triangles with and without indexes, colour and alpha mods, the image filter and
// flushes. The lists must be equal call for call, every vertex float the same bits. Images are made blank (the pixels
// are not part of the batching); turned copies call sin and cos, correctly rounded on both sides here (below).
// With OKAY_INTEROP_TIMING=1 it also times both sides. Our own code.
#include "c_abi.hpp"

#include "okay/UI/UIBatcher.hpp"
#include "okay/Graphics/TtfFont.hpp"
#include "okay/UI/UIImageScale.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

// The engine's code below calls the C library's float sinf and cosf, which glibc rounds to within one unit but not
// always correctly (about 1 call in 80 for these angles differs from the correctly rounded result); the port calls
// okay.math's, which are correctly rounded. So that the check stays bit for bit, the C++ is compiled here with sin and
// cos of a float computed in double and rounded once (the same result as okay.math's on 2,000,000 probed angles), on
// every platform. The engine itself keeps the C library's.
namespace std {
inline float OkayTestSin(float x) { return float(std::sin(double(x))); }
inline float OkayTestCos(float x) { return float(std::cos(double(x))); }
inline double OkayTestSin(double x) { return std::sin(x); }
inline double OkayTestCos(double x) { return std::cos(x); }
}  // namespace std
#define sin OkayTestSin
#define cos OkayTestCos
#include "../../../engine/src/UI/UIBatcher.cpp"
#undef sin
#undef cos

#include "compare_util.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <limits>
#include <map>
#include <string>
#include <vector>

using namespace okay;
using namespace okay::ui2d;

// UIBatcher.cpp's other engine calls; the test never reaches them (images come from its own loader, and
// LoadTextureSized is not called).
bool okay::Image::Load(const std::string&, std::string*) { return false; }
Image okay::ui2d::UIDownscaleImage(const Image& src, int, int, bool) { return src; }

namespace {

// batcher.okay's Event and CopyArgs.
struct Event {
    int32_t kind, tex;
    int32_t i[8];
    float f[6];
    double angle;
};
struct CopyArgs {
    bool hasSrc;
    Rect src;
    double angle;
    bool hasCenter;
    FPoint center;
    int32_t flip;
};
static_assert(sizeof(Event) == 72 && sizeof(CopyArgs) == 48 && sizeof(Vertex) == 20 && sizeof(ColoredRect) == 20,
              "batcher.okay's Event, CopyArgs, Vertex and ColoredRect");
enum { EV_UPLOAD = 1, EV_FILTER, EV_IMAGE_FILTER, EV_CLIP, EV_GEOMETRY, EV_COLOR_MOD, EV_ALPHA_MOD, EV_COPY, EV_LOAD,
       EV_UNEXPECTED = 99 };

Event Ev(int kind, int tex) {
    Event e;
    std::memset(&e, 0, sizeof e);
    e.kind = kind;
    e.tex = tex;
    return e;
}

// The recording backend: every call it gets, with textures named as the port names them (a page's number, own
// textures 100 and up in the order they were made). UploadAtlas keeps a page's texture unless the size changed.
class Recorder final : public Painter {
public:
    std::vector<Event> ev;
    std::vector<Vertex> verts;
    std::vector<int> idx;

    int Id(Tex t) const {
        auto it = m_ids.find(t);
        return it == m_ids.end() ? -1 : it->second;
    }
    void Unexpected() { ev.push_back(Ev(EV_UNEXPECTED, -1)); }

    Tex UploadAtlas(const Image& page, int pageIndex, Tex existing) override {
        Event e = Ev(EV_UPLOAD, pageIndex);
        e.i[0] = page.Width();
        e.i[1] = page.Height();
        e.i[2] = existing ? 1 : 0;
        ev.push_back(e);
        if (existing && page.Width() == m_w[pageIndex] && page.Height() == m_h[pageIndex]) return existing;
        m_w[pageIndex] = page.Width();
        m_h[pageIndex] = page.Height();
        return Make(pageIndex);
    }
    void SetTextureFilter(Tex t, bool linear) override {
        Event e = Ev(EV_FILTER, Id(t));
        e.i[0] = linear ? 1 : 0;
        ev.push_back(e);
    }
    void SetImageFilter(bool linear) override {
        Event e = Ev(EV_IMAGE_FILTER, -1);
        e.i[0] = linear ? 1 : 0;
        ev.push_back(e);
    }
    void SetClipRect(const Rect* r) override {
        Event e = Ev(EV_CLIP, -1);
        if (r) { e.i[0] = 1; e.i[1] = r->x; e.i[2] = r->y; e.i[3] = r->w; e.i[4] = r->h; }
        ev.push_back(e);
    }
    void Geometry(Tex t, const Vertex* v, int nv, const int* ix, int ni) override {
        Event e = Ev(EV_GEOMETRY, Id(t));
        e.i[0] = (int)verts.size();
        e.i[1] = nv;
        e.i[2] = (int)idx.size();
        e.i[3] = ix ? ni : 0;
        e.i[4] = ix ? 1 : 0;
        ev.push_back(e);
        verts.insert(verts.end(), v, v + nv);
        if (ix) idx.insert(idx.end(), ix, ix + ni);
    }
    void SetTextureColorMod(Tex t, std::uint8_t r, std::uint8_t g, std::uint8_t b) override {
        Event e = Ev(EV_COLOR_MOD, Id(t));
        e.i[0] = r; e.i[1] = g; e.i[2] = b;
        ev.push_back(e);
    }
    void SetTextureAlphaMod(Tex t, std::uint8_t a) override {
        Event e = Ev(EV_ALPHA_MOD, Id(t));
        e.i[0] = a;
        ev.push_back(e);
    }
    void CopyExF(Tex t, const Rect* src, const FRect* dst, double angle, const FPoint* center, int flip) override {
        Event e = Ev(EV_COPY, Id(t));
        if (src) { e.i[0] = 1; e.i[1] = src->x; e.i[2] = src->y; e.i[3] = src->w; e.i[4] = src->h; }
        e.i[5] = flip;
        e.f[0] = dst->x; e.f[1] = dst->y; e.f[2] = dst->w; e.f[3] = dst->h;
        if (center) { e.i[6] = 1; e.f[4] = center->x; e.f[5] = center->y; }
        e.angle = angle;
        ev.push_back(e);
    }
    Tex LoadTexture(const std::string& path) override {   // an image too big for a page: path "img:WxH:n"
        int w = 0, h = 0, n = 0;
        std::sscanf(path.c_str(), "img:%dx%d:%d", &w, &h, &n);
        Tex t = Make(m_nextOwn++);
        Event e = Ev(EV_LOAD, Id(t));
        e.i[0] = w;
        e.i[1] = h;
        ev.push_back(e);
        return t;
    }

    // Never called by a batching painter.
    void SetDrawColor(std::uint8_t, std::uint8_t, std::uint8_t, std::uint8_t) override { Unexpected(); }
    void FillRect(const Rect*) override { Unexpected(); }
    void DrawRect(const Rect*) override { Unexpected(); }
    void DrawLine(int, int, int, int) override { Unexpected(); }
    void DrawPoint(int, int) override { Unexpected(); }
    void GetClipRect(Rect*) override { Unexpected(); }
    bool IsClipEnabled() override { Unexpected(); return false; }
    void SetScale(float, float) override { Unexpected(); }
    Tex FontAtlas(TtfFont*) override { Unexpected(); return nullptr; }
    void QueryTexture(Tex, int*, int*) override { Unexpected(); }
    void Copy(Tex, const Rect*, const Rect*) override { Unexpected(); }
    void CopyF(Tex, const Rect*, const FRect*) override { Unexpected(); }
    void CopyEx(Tex, const Rect*, const Rect*, double, const Point*, int) override { Unexpected(); }

private:
    Tex Make(int id) {
        m_tokens.push_back(0);
        Tex t = &m_tokens.back();
        m_ids[t] = id;
        return t;
    }
    std::deque<int> m_tokens;
    std::map<Tex, int> m_ids;
    int m_w[2] = {0, 0}, m_h[2] = {0, 0};
    int m_nextOwn = 100;
};

bool LoadBlank(const std::string& path, Image& out) {
    int w = 0, h = 0, n = 0;
    if (std::sscanf(path.c_str(), "img:%dx%d:%d", &w, &h, &n) != 3) return false;
    out = Image(w, h);
    return true;
}

} // namespace

extern "C" {
OKAY_C uint64_t okay_ui_batch_create();
OKAY_C void okay_ui_batch_destroy(uint64_t h);
OKAY_C int32_t okay_ui_batch_load_image(uint64_t h, int32_t w, int32_t hgt);
OKAY_C void okay_ui_batch_color_mod(uint64_t h, int32_t entry, uint8_t r, uint8_t g, uint8_t b);
OKAY_C void okay_ui_batch_alpha_mod(uint64_t h, int32_t entry, uint8_t a);
OKAY_C void okay_ui_batch_image_filter(uint64_t h, bool linear);
OKAY_C void okay_ui_batch_flush(uint64_t h);
OKAY_C void okay_ui_batch_draw_color(uint64_t h, uint8_t r, uint8_t g, uint8_t b, uint8_t a);
OKAY_C void okay_ui_batch_fill_rect(uint64_t h, Rect r);
OKAY_C void okay_ui_batch_fill_rect_f(uint64_t h, FRect r);
OKAY_C void okay_ui_batch_draw_rect(uint64_t h, Rect r);
OKAY_C void okay_ui_batch_fill_rects_f(uint64_t h, const ColoredRect* q, uint64_t n);
OKAY_C void okay_ui_batch_draw_line(uint64_t h, int32_t x0, int32_t y0, int32_t x1, int32_t y1);
OKAY_C void okay_ui_batch_draw_point(uint64_t h, int32_t x, int32_t y);
OKAY_C void okay_ui_batch_clip(uint64_t h, bool on, Rect r);
OKAY_C bool okay_ui_batch_get_clip(uint64_t h, Rect* out);
OKAY_C void okay_ui_batch_scale(uint64_t h, float s);
OKAY_C void okay_ui_batch_copy(uint64_t h, int32_t entry, const CopyArgs* a, FRect dst);
OKAY_C void okay_ui_batch_geometry(uint64_t h, int32_t entry, const Vertex* v, uint64_t nv, const int32_t* idx,
                                   uint64_t ni, bool hasIdx);
OKAY_C uint64_t okay_ui_batch_event_count(uint64_t h);
OKAY_C void okay_ui_batch_event(uint64_t h, uint64_t i, Event* out);
OKAY_C void okay_ui_batch_out_vertex(uint64_t h, uint64_t i, Vertex* out);
OKAY_C int32_t okay_ui_batch_out_index(uint64_t h, uint64_t i);
}

namespace {

InputRandom rnd(0xBA7C4E5D0011A2F3ULL);
const float kNaN = std::numeric_limits<float>::quiet_NaN();
int g_bad = 0;

bool SameI(long long a, long long b, const char* what, int i) {
    if (SameIntShown(a, b, what, i)) return true;
    ++g_bad;
    return false;
}
bool SameF(float a, float b, const char* what, int i) {
    if (SameFloat(a, b, what, i, true)) return true;
    ++g_bad;
    return false;
}

int RI(int lo, int hi) { return lo + int(rnd.Below(uint32_t(hi - lo + 1))); }
float RF(float lo, float hi) {
    if (rnd.Below(3) == 0) return float(RI(int(lo), int(hi)));   // whole numbers too: pixel-exact edges
    return RandIn(rnd, lo, hi);
}
Rect RRect() {
    Rect r;
    r.x = RI(-40, 500);
    r.y = RI(-40, 400);
    r.w = rnd.Below(10) == 0 ? RI(-5, 0) : RI(1, 300);
    r.h = rnd.Below(10) == 0 ? RI(-5, 0) : RI(1, 300);
    return r;
}
FRect RFRect() {
    FRect r;
    r.x = RF(-40.0f, 500.0f);
    r.y = RF(-40.0f, 400.0f);
    r.w = rnd.Below(10) == 0 ? RF(-5.0f, 0.0f) : RF(0.0f, 300.0f);
    r.h = rnd.Below(10) == 0 ? RF(-5.0f, 0.0f) : RF(0.0f, 300.0f);
    return r;
}
RGBA RColor() {
    RGBA c;
    c.r = uint8_t(rnd.Below(256));
    c.g = uint8_t(rnd.Below(256));
    c.b = uint8_t(rnd.Below(256));
    c.a = uint8_t(rnd.Below(256));
    return c;
}

long long g_ops = 0, g_events = 0, g_geometry = 0, g_vertices = 0, g_uploads = 0, g_grown = 0, g_own = 0, g_clips = 0, g_full = 0;

void Compare(const Recorder& rec, uint64_t h, int round) {
    const uint64_t n = okay_ui_batch_event_count(h);
    g_events += (long long)rec.ev.size();
    if (!SameI((long long)rec.ev.size(), (long long)n, "event count", round)) return;
    for (size_t k = 0; k < rec.ev.size(); ++k) {
        Event o;
        okay_ui_batch_event(h, k, &o);
        const Event& c = rec.ev[k];
        bool ok = SameI(c.kind, o.kind, "event kind", round) && SameI(c.tex, o.tex, "event texture", round);
        for (int q = 0; ok && q < 8; ++q) ok = SameI(c.i[q], o.i[q], "event field", round);
        for (int q = 0; ok && q < 6; ++q) ok = SameF(c.f[q], o.f[q], "event float", round);
        if (ok && std::memcmp(&c.angle, &o.angle, 8) != 0) ok = SameI(1, 0, "event angle", round);
        if (!ok) {
            std::printf("  (event %zu of round %d, kind %d)\n", k, round, c.kind);
            return;
        }
        if (c.kind == EV_GEOMETRY) {
            ++g_geometry;
            g_vertices += c.i[1];
            for (int v = 0; v < c.i[1]; ++v) {
                Vertex ov;
                okay_ui_batch_out_vertex(h, uint64_t(c.i[0] + v), &ov);
                const Vertex& cv = rec.verts[size_t(c.i[0] + v)];
                bool vk = SameF(cv.position.x, ov.position.x, "vertex x", round);
                vk = SameF(cv.position.y, ov.position.y, "vertex y", round) && vk;
                vk = SameF(cv.tex_coord.x, ov.tex_coord.x, "vertex u", round) && vk;
                vk = SameF(cv.tex_coord.y, ov.tex_coord.y, "vertex v", round) && vk;
                vk = SameI(std::memcmp(&cv.color, &ov.color, 4), 0, "vertex colour", round) && vk;
                if (!vk) return;
            }
            for (int q = 0; q < c.i[3]; ++q)
                if (!SameI(rec.idx[size_t(c.i[2] + q)], okay_ui_batch_out_index(h, uint64_t(c.i[2] + q)), "index", round))
                    return;
        }
        if (c.kind == EV_UPLOAD) {
            ++g_uploads;
            if (c.i[0] > 1024) ++g_grown;
            if (c.i[0] == 4096) ++g_full;
        }
        if (c.kind == EV_LOAD) ++g_own;
        if (c.kind == EV_CLIP) ++g_clips;
    }
}

void Rounds(int rounds, int steps) {
    for (int r = 0; r < rounds; ++r) {
        Recorder rec;
        BatchPainter bp(rec, LoadBlank);
        const uint64_t h = okay_ui_batch_create();
        std::vector<Tex> texs;      // the C++'s entries
        std::vector<int> entries;   // the port's, the same images
        // Some rounds load many big images, so page 1 grows (and stops at 4096).
        const bool heavy = r % 25 == 0;
        const bool full = r % 100 == 0;   // these load images most of the time, up to the 4096 page
        for (int s = 0; s < steps; ++s) {
            ++g_ops;
            const bool load = full ? rnd.Below(4) != 0 : heavy && rnd.Below(3) == 0;
            const uint32_t op = load ? 0 : rnd.Below(100);
            if (op < 8) {
                int w = 0, hh = 0;
                const uint32_t sz = rnd.Below(12);
                if (sz == 0) { w = RI(513, 900); hh = RI(1, 600); }
                else if (sz == 1) { w = RI(1, 600); hh = RI(513, 900); }
                else if (heavy) { w = RI(200, 512); hh = RI(200, 512); }
                else { w = RI(1, 120); hh = RI(1, 120); }
                const std::string path = "img:" + std::to_string(w) + "x" + std::to_string(hh) + ":" + std::to_string(s);
                texs.push_back(bp.LoadTexture(path));
                entries.push_back(okay_ui_batch_load_image(h, w, hh));
            } else if (op < 12) {
                const RGBA c = RColor();
                bp.SetDrawColor(c.r, c.g, c.b, c.a);
                okay_ui_batch_draw_color(h, c.r, c.g, c.b, c.a);
            } else if (op < 20) {
                const Rect rr = RRect();
                bp.FillRect(&rr);
                okay_ui_batch_fill_rect(h, rr);
            } else if (op < 26) {
                const FRect rr = RFRect();
                bp.FillRectF(&rr);
                okay_ui_batch_fill_rect_f(h, rr);
            } else if (op < 30) {
                ColoredRect q[6];
                const int n = int(rnd.Below(7));
                for (int k = 0; k < n; ++k) {
                    q[k].r = RFRect();
                    q[k].c = RColor();
                }
                bp.FillRectsF(q, n);
                okay_ui_batch_fill_rects_f(h, q, uint64_t(n));
            } else if (op < 36) {
                const Rect rr = RRect();
                bp.DrawRect(&rr);
                okay_ui_batch_draw_rect(h, rr);
            } else if (op < 44) {
                const int x0 = RI(-50, 400);
                const int y0 = RI(-50, 400);
                const int kind = int(rnd.Below(4));
                const int x1 = kind == 0 ? x0 : RI(-50, 400);
                const int y1 = kind == 1 ? y0 : RI(-50, 400);
                bp.DrawLine(x0, y0, x1, y1);
                okay_ui_batch_draw_line(h, x0, y0, x1, y1);
            } else if (op < 47) {
                const int x = RI(-10, 500);
                const int y = RI(-10, 500);
                bp.DrawPoint(x, y);
                okay_ui_batch_draw_point(h, x, y);
            } else if (op < 53) {
                const uint32_t k = rnd.Below(5);
                Rect rr{0, 0, 0, 0};
                if (k == 0) {
                    bp.SetClipRect(nullptr);
                } else {
                    if (k == 1) bp.GetClipRect(&rr);   // the same clip again
                    if (k != 1 || rr.w == 0) rr = RRect();
                    bp.SetClipRect(&rr);
                }
                okay_ui_batch_clip(h, k != 0, rr);
            } else if (op < 56) {
                const uint32_t k = rnd.Below(10);
                const float sc = k == 0 ? 0.0f : k == 1 ? -1.0f : k == 2 ? kNaN : k < 6 ? float(1 + rnd.Below(4)) * 0.5f
                                                                                     : RandIn(rnd, 0.25f, 3.0f);
                bp.SetScale(sc, sc);
                okay_ui_batch_scale(h, sc);
            } else if (op < 80) {
                const int which = texs.empty() ? -1 : int(rnd.Below(uint32_t(texs.size() + 1))) - 1;
                Tex t = which < 0 ? nullptr : texs[size_t(which)];
                const int entry = which < 0 ? -1 : entries[size_t(which)];
                CopyArgs a;
                std::memset(&a, 0, sizeof a);
                a.hasSrc = rnd.Below(3) == 0;
                if (a.hasSrc) {
                    a.src.x = RI(0, 40);
                    a.src.y = RI(0, 40);
                    a.src.w = RI(1, 80);
                    a.src.h = RI(1, 80);
                }
                const uint32_t variant = rnd.Below(4);
                const uint32_t ak = rnd.Below(5);
                a.angle = variant < 2 || ak < 2 ? 0.0 : ak == 2 ? 90.0 : double(RandIn(rnd, -720.0f, 720.0f));
                a.hasCenter = variant >= 2 && rnd.Below(2) == 0;
                a.flip = variant >= 2 ? int(rnd.Below(4)) : 0;
                const Rect* src = a.hasSrc ? &a.src : nullptr;
                if (variant == 0 || variant == 2) {   // Copy, CopyEx: int rects and centre
                    const Rect d = RRect();
                    const Point c{RI(-20, 100), RI(-20, 100)};
                    a.center = FPoint{(float)c.x, (float)c.y};
                    if (variant == 0) bp.Copy(t, src, &d);
                    else bp.CopyEx(t, src, &d, a.angle, a.hasCenter ? &c : nullptr, a.flip);
                    okay_ui_batch_copy(h, entry, &a, FRect{(float)d.x, (float)d.y, (float)d.w, (float)d.h});
                } else {
                    const FRect d = RFRect();
                    a.center.x = RF(-20.0f, 100.0f);
                    a.center.y = RF(-20.0f, 100.0f);
                    if (variant == 1) bp.CopyF(t, src, &d);
                    else bp.CopyExF(t, src, &d, a.angle, a.hasCenter ? &a.center : nullptr, a.flip);
                    okay_ui_batch_copy(h, entry, &a, d);
                }
            } else if (op < 88) {
                const int which = texs.empty() ? -1 : int(rnd.Below(uint32_t(texs.size() + 1))) - 1;
                Tex t = which < 0 ? nullptr : texs[size_t(which)];
                const int entry = which < 0 ? -1 : entries[size_t(which)];
                Vertex v[9];
                const int nv = 1 + int(rnd.Below(9));
                for (int k = 0; k < nv; ++k) {
                    v[k].position.x = RF(-20.0f, 500.0f);
                    v[k].position.y = RF(-20.0f, 500.0f);
                    v[k].color = RColor();
                    v[k].tex_coord.x = RandIn(rnd, 0.0f, 1.0f);
                    v[k].tex_coord.y = RandIn(rnd, 0.0f, 1.0f);
                }
                int ix[12];
                const bool hasIdx = rnd.Below(2) == 0;
                const int ni = hasIdx ? 3 * int(1 + rnd.Below(4)) : 0;
                for (int k = 0; k < ni; ++k) ix[k] = int(rnd.Below(uint32_t(nv)));
                bp.Geometry(t, v, nv, hasIdx ? ix : nullptr, ni);
                okay_ui_batch_geometry(h, entry, v, uint64_t(nv), hasIdx ? ix : nullptr, uint64_t(ni), hasIdx);
            } else if (op < 92) {
                if (!texs.empty()) {
                    const size_t which = rnd.Below(uint32_t(texs.size()));
                    const RGBA c = RColor();
                    if (rnd.Below(2) == 0) {
                        bp.SetTextureColorMod(texs[which], c.r, c.g, c.b);
                        okay_ui_batch_color_mod(h, entries[which], c.r, c.g, c.b);
                    } else {
                        bp.SetTextureAlphaMod(texs[which], c.a);
                        okay_ui_batch_alpha_mod(h, entries[which], c.a);
                    }
                }
            } else if (op < 94) {
                const bool lin = rnd.Below(2) == 0;
                bp.SetImageFilter(lin);
                okay_ui_batch_image_filter(h, lin);
            } else {
                bp.Flush();
                okay_ui_batch_flush(h);
            }
            Rect ca{9, 9, 9, 9}, cb{9, 9, 9, 9};
            bp.GetClipRect(&ca);
            const bool on = okay_ui_batch_get_clip(h, &cb);
            SameI(bp.IsClipEnabled(), on, "clip on", r);
            SameI(std::memcmp(&ca, &cb, sizeof ca), 0, "clip rect", r);
        }
        bp.Flush();
        okay_ui_batch_flush(h);
        Compare(rec, h, r);
        okay_ui_batch_destroy(h);
    }
}

void Timing() {
    Recorder rec;
    BatchPainter bp(rec, LoadBlank);
    const uint64_t h = okay_ui_batch_create();
    const int calls = 20000;
    const double cpp = BestSeconds([&] {
        for (int i = 0; i < calls; ++i) {
            const FRect r{float(i % 300), float(i % 200), 20.0f, 10.0f};
            bp.FillRectF(&r);
            if (i % 500 == 499) bp.Flush();
        }
        bp.Flush();
    });
    const double oks = BestSeconds([&] {
        for (int i = 0; i < calls; ++i) {
            okay_ui_batch_fill_rect_f(h, FRect{float(i % 300), float(i % 200), 20.0f, 10.0f});
            if (i % 500 == 499) okay_ui_batch_flush(h);
        }
        okay_ui_batch_flush(h);
    });
    TimingLine("fill rect", cpp, oks, calls, "call");
    okay_ui_batch_destroy(h);
}

} // namespace

int main() {
    Rounds(500, 160);
    std::printf("draw calls: %lld; backend calls: %lld (Geometry: %lld with %lld vertices, uploads: %lld of a grown page: "
                "%lld, of a 4096 page: %lld, own textures: %lld, clips: %lld)\n",
                g_ops, g_events, g_geometry, g_vertices, g_uploads, g_grown, g_full, g_own, g_clips);
    ReportCount("batch rounds", 500, g_bad);
    if (TimingWanted()) Timing();
    std::printf("%s\n", DifferTotal() == 0 ? "identical" : "DIFFERENT");
    return DifferTotal() == 0 ? 0 : 1;
}
