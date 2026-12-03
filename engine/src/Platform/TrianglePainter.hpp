#pragma once
// TrianglePainter: the part of a GPU okay::platform::Painter that does not depend on the graphics API, shared by the OpenGL
// painter (GLPainter.cpp) and the Direct3D 11 painter (D3D11Painter.cpp). Every primitive becomes triangles in device pixels on the
// CPU (rectangles and lines too, so their pixel coverage is the software painter's), appended to one vertex batch; the batch is
// handed to the backend (BackendDraw) when the state it needs changes (texture, blend, clip, target) or before anything that must
// see the result (present, read-back, texture changes, a target switch). The rules are the software painter's
// (okayui/soft/OkayUI_SoftPainter.cpp): the same rounding from logical to device pixels, rectangles on whole pixel edges,
// Bresenham lines with both ends, the clip as a device rectangle, colour and alpha mods multiplied into the vertex colour.
//
// A backend implements the Backend* hooks below and the frame calls (Present, SetVSync, ReadPixels, Flush, Kind). Textures are
// TexRec records the backend derives from (its GPU objects inside); the painter owns them and frees them through BackendFreeTexture.
// The backend's destructor calls ReleaseCachedTextures() and then DestroyAllTextures() while its API objects still exist.
#include "okay/Platform/Painter.hpp"

#include <cstddef>
#include <cstdint>
#include <unordered_set>
#include <vector>

namespace okay::platform {

class TrianglePainter : public Painter {
public:
    static constexpr int kMaxDim = 16384;   // largest target or texture side either API takes everywhere we run

    /// One vertex of a batch: device pixels (top-left origin, y down), RGBA8 straight alpha, uv. 20 bytes.
    struct Vert { float x, y; std::uint8_t r, g, b, a; float u, v; };
    /// A texture of this painter; the backend derives from it and keeps its GPU objects there.
    struct TexRec {
        virtual ~TexRec() = default;
        CountedTexture counted;   // its share of PainterTextures() (the memory report)
        int w = 0, h = 0;
        BlendMode blend = BlendMode::Blend;
        ScaleMode scale = ScaleMode::Nearest;
        bool target = false;
        std::uint8_t mr = 255, mg = 255, mb = 255, ma = 255;
    };
    /// What a batch needs besides its vertices.
    struct State {
        const TexRec* tex = nullptr;
        bool blend = true;
        bool clipOn = false;
        int cx0 = 0, cy0 = 0, cx1 = 0, cy1 = 0;   // device clip, top-left origin
        bool operator==(const State& o) const {
            return tex == o.tex && blend == o.blend && clipOn == o.clipOn && (!clipOn || (cx0 == o.cx0 && cy0 == o.cy0 && cx1 == o.cx1 && cy1 == o.cy1));
        }
    };

    // ---- target, colour, clip, scale ----
    void OutputSize(int* w, int* h) override;
    void Clear() override;
    void SetBlendMode(BlendMode m) override { m_blend = m; }
    BlendMode GetBlendMode() override { return m_blend; }
    void SetDrawColor(std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a) override { m_r = r; m_g = g; m_b = b; m_a = a; }
    bool GetDrawColor(std::uint8_t* r, std::uint8_t* g, std::uint8_t* b, std::uint8_t* a) override;
    void SetClipRect(const ui2d::Rect* r) override { if (r) { m_clipOn = true; m_clip = *r; } else m_clipOn = false; }
    void GetClipRect(ui2d::Rect* r) override { if (r) *r = m_clipOn ? m_clip : ui2d::Rect{0, 0, 0, 0}; }
    bool IsClipEnabled() override { return m_clipOn; }
    void SetScale(float sx, float sy) override;

    // ---- primitives ----
    void FillRect(const ui2d::Rect* r) override;
    void FillRectF(const ui2d::FRect* r) override;
    void DrawRect(const ui2d::Rect* r) override;
    void DrawPoint(int x, int y) override;
    void DrawLine(int x0, int y0, int x1, int y1) override;
    void DrawLineF(float x0, float y0, float x1, float y1) override;

    // ---- textures ----
    ui2d::Tex CreateTexture(const TextureDesc& d, const std::uint8_t* rgba) override;
    bool UpdateTexture(ui2d::Tex tex, const ui2d::Rect* r, const void* rgba, int pitch) override;
    void DestroyTexture(ui2d::Tex tex) override;
    void SetTextureBlendMode(ui2d::Tex t, BlendMode m) override { if (TexRec* s = T(t)) s->blend = m; }
    void SetTextureScaleMode(ui2d::Tex t, ScaleMode m) override;
    void QueryTexture(ui2d::Tex t, int* w, int* h) override;
    void SetTextureColorMod(ui2d::Tex t, std::uint8_t r, std::uint8_t g, std::uint8_t b) override { if (TexRec* s = T(t)) { s->mr = r; s->mg = g; s->mb = b; } }
    void SetTextureAlphaMod(ui2d::Tex t, std::uint8_t a) override { if (TexRec* s = T(t)) s->ma = a; }
    void Copy(ui2d::Tex t, const ui2d::Rect* s, const ui2d::Rect* d) override;
    void CopyF(ui2d::Tex t, const ui2d::Rect* s, const ui2d::FRect* d) override;
    void CopyEx(ui2d::Tex t, const ui2d::Rect* s, const ui2d::Rect* d, double angle, const ui2d::Point* c, int flip) override;
    void CopyExF(ui2d::Tex t, const ui2d::Rect* s, const ui2d::FRect* d, double angle, const ui2d::FPoint* c, int flip) override;
    void Geometry(ui2d::Tex tex, const ui2d::Vertex* v, int nv, const int* idx, int ni) override;

    // ---- render targets ----
    bool SetRenderTarget(ui2d::Tex tex) override;
    ui2d::Tex GetRenderTarget() override { return m_target; }

protected:
    // ---- what a backend implements ----
    /// Make the backend's context current on this thread (OpenGL); called before every backend call below.
    virtual void BackendUse() {}
    /// The window's drawable size in pixels (0 when unknown: the last size is kept).
    virtual void BackendWindowSize(int& w, int& h) = 0;
    /// Bind Target() (null = the window) and a Width() x Height() viewport.
    virtual void BackendBindTarget() = 0;
    /// Fill the whole bound target with this colour (no clip, no blending).
    virtual void BackendClear(std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a) = 0;
    /// Draw `n` vertices (whole triangles) into the bound target with state `s`.
    virtual void BackendDraw(const Vert* v, std::size_t n, const State& s) = 0;
    /// A texture record with its GPU objects (sizes already checked), `rgba` null = transparent black; null on failure.
    virtual TexRec* BackendMakeTexture(const TextureDesc& d, const std::uint8_t* rgba) = 0;
    /// Replace `rc` (inside the texture) with rows `pitch` (>= rc.w * 4) bytes apart.
    virtual void BackendUpload(TexRec* t, const ui2d::Rect& rc, const std::uint8_t* rgba, int pitch) = 0;
    /// Free `t`'s GPU objects (the record itself is deleted by the painter).
    virtual void BackendFreeTexture(TexRec* t) = 0;
    /// `t`'s scale mode changed (a backend that keeps filtering in the texture object updates it).
    virtual void BackendScaleChanged(TexRec* t) { (void)t; }

    // ---- what a backend uses ----
    /// Draw what is queued (nothing when empty).
    void FlushBatch();
    /// Width() / Height() from the target or the window.
    void SyncSize();
    int Width() const { return m_w; }
    int Height() const { return m_h; }
    TexRec* Target() const { return m_target; }
    /// `t` as a texture of this painter that may be drawn from (not the current target), or null.
    TexRec* T(ui2d::Tex t) const;
    /// Free every texture (the backend's destructor, after ReleaseCachedTextures, while its API objects exist).
    void DestroyAllTextures();

private:
    State StateFor(const TexRec* t, bool blend) const;
    Vert* Reserve(const State& s, std::size_t n);
    void FillDev(int x0, int y0, int x1, int y1);
    void Quad(Vert* o, float x0, float y0, float x1, float y1) const;
    void Line(int x0, int y0, int x1, int y1);
    void Blit(ui2d::Tex tex, const ui2d::Rect* src, double dx, double dy, double dw, double dh, double angle, const ui2d::FPoint* centre, int flip);

    int m_w = 1, m_h = 1;
    TexRec* m_target = nullptr;
    ui2d::Rect m_winClip{0, 0, 0, 0}; bool m_winClipOn = false; float m_winSx = 1, m_winSy = 1;
    std::uint8_t m_r = 0, m_g = 0, m_b = 0, m_a = 255;
    BlendMode m_blend = BlendMode::None;   // SDL's default draw blend mode
    bool m_clipOn = false;
    ui2d::Rect m_clip{0, 0, 0, 0};
    float m_sx = 1.0f, m_sy = 1.0f;
    std::unordered_set<TexRec*> m_texs;
    std::vector<Vert> m_batch;
    State m_state;
};

} // namespace okay::platform
