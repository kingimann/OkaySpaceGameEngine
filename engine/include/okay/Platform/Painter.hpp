#pragma once
// okay::platform::Painter: the 2D drawing surface of a window, one interface with these implementations.
//
//   software  (own backend; OkayUI::soft::CreateWindowPainter in okayui/soft) draws on the CPU into an
//             RGBA8 frame buffer with OkayUI's software rasteriser and hands the finished frame to the
//             window (Window::PresentPixels: XPutImage on X11, StretchDIBits on Win32). No GPU.
//   opengl    (own backend; CreateGLPainter below, engine/src/Platform/GLPainter.cpp) draws with OpenGL 3.3 core
//             (3.0 / GLSL 1.30 when that is all there is) on the window's own GL context (GLX on X11, WGL on
//             Win32), or OpenGL ES 3.0 on WebGL 2 in the browser (the web player's painter). Entry points come from
//             Backend::GLProcAddress, so there is no link-time GL.
//   direct3d11 (own backend, Windows; CreateD3D11Painter below, engine/src/Platform/D3D11Painter.cpp) draws with Direct3D 11
//             (okay::D3D11Draw2D) and presents through a DXGI flip-model swap chain (okay::D3D11SwapChain). Its device can be
//             shared with the Direct3D 11 scene renderer, which then draws the 3D frame straight into a painter texture.
//
// It extends okay::ui2d::Painter (the primitive set the in-game UI pass already draws through: colour
// state, rects, lines, clip, textures, copies, triangle geometry) with what an app needs around that:
// the output size, clear, the draw blend mode, texture creation and upload, present and vsync.
//
// The GPU painters' API-independent part is TrianglePainter (engine/src/Platform/TrianglePainter.hpp): the Direct3D 11 painter is
// built on it; the OpenGL painter still has its own copy and moves onto it next (docs/rendering/rhi.md, "Presentation").
// The OpenGL painter is the desktop default (shared/OwnPainter.hpp), the software one the fallback when a window has no GL; on
// Windows the player and the editor take the Direct3D 11 painter first when Direct3D 11 draws their 3D.
// See docs/platform/platform_layer.md.
#include "okay/Platform/Platform.hpp"
#include "okay/UI/UIPainter.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace okay::platform {

enum class PainterKind { Software, OpenGL, Direct3D11 };
enum class BlendMode { None, Blend };      // None writes the colour as it is; Blend is source-over
enum class ScaleMode { Nearest, Linear };

struct TextureDesc {
    int width = 0, height = 0;
    BlendMode blend = BlendMode::Blend;
    ScaleMode scale = ScaleMode::Nearest;
    /// A texture that is re-uploaded every frame (the 3D view). A hint only; every backend can update any texture.
    bool streaming = false;
    /// A texture that can be drawn into (SetRenderTarget) and then drawn from.
    bool target = false;
};

/// What every painter's textures hold now (width * height * 4 bytes each), for the memory report (okay/Core/Memory.hpp). The
/// software painter keeps these bytes in RAM; an OpenGL driver keeps them on the GPU and often a copy in system memory as well.
struct TextureTally { std::size_t bytes = 0; int count = 0; };
TextureTally PainterTextures();
/// Goes up whenever any painter makes, frees or uploads into a texture: with OkayUI::DrawDataHash it tells a host whether the
/// picture can have changed since the last frame (the painters call NotePainterTextureChange from UpdateTexture).
std::uint64_t PainterTextureChanges();
void NotePainterTextureChange();
/// One texture's share of PainterTextures(), held inside the backend's texture record: Count() once the texture exists, and the
/// destructor takes it off again.
class CountedTexture {
public:
    CountedTexture() = default;
    CountedTexture(const CountedTexture&) = delete;
    CountedTexture& operator=(const CountedTexture&) = delete;
    ~CountedTexture() { Count(0, 0); }
    void Count(int w, int h);
private:
    std::size_t m_bytes = 0;
};

class Painter : public ui2d::Painter {
public:
    ~Painter() override = default;

    virtual PainterKind Kind() const = 0;
    const char* Name() const { return Kind() == PainterKind::OpenGL ? "opengl" : Kind() == PainterKind::Direct3D11 ? "direct3d11" : "software"; }

    /// Size of the render target in pixels (the drawable size of the window).
    virtual void OutputSize(int* w, int* h) = 0;
    /// Fill the whole target with the draw colour (the clip rectangle does not apply), like SDL_RenderClear.
    virtual void Clear() = 0;
    virtual void SetBlendMode(BlendMode m) = 0;       // for FillRect / DrawRect / DrawLine / DrawPoint
    virtual BlendMode GetBlendMode() = 0;
    virtual void FillRectF(const ui2d::FRect* r) = 0;
    virtual void DrawLineF(float x0, float y0, float x1, float y1) = 0;

    // ---- textures (RGBA8, byte order R, G, B, A) ---------------------------------------------
    /// `rgba` (width * height * 4 bytes, top row first) may be null: the texture starts transparent black.
    virtual ui2d::Tex CreateTexture(const TextureDesc& d, const std::uint8_t* rgba) = 0;
    /// Replace `r` (null = the whole texture) with pixels laid out with `pitch` bytes per row.
    virtual bool UpdateTexture(ui2d::Tex t, const ui2d::Rect* r, const void* rgba, int pitch) = 0;
    virtual void DestroyTexture(ui2d::Tex t) = 0;
    virtual void SetTextureBlendMode(ui2d::Tex t, BlendMode m) = 0;
    virtual void SetTextureScaleMode(ui2d::Tex t, ScaleMode m) = 0;

    // ---- render targets, flush, driver (each has a default that says "not supported") ------------
    /// Draw into `t` (a texture made with TextureDesc::target) until the next call; null = back to the window. Clip rectangle and scale are
    /// kept per target. False when unsupported or `t` is not a target. The texture must not be drawn from while it is the target.
    virtual bool SetRenderTarget(ui2d::Tex t) { (void)t; return false; }
    /// The current render target (null = the window).
    virtual ui2d::Tex GetRenderTarget() { return nullptr; }
    /// The current draw colour (false = this painter cannot say; the outputs are then 0).
    virtual bool GetDrawColor(std::uint8_t* r, std::uint8_t* g, std::uint8_t* b, std::uint8_t* a) { if (r) *r = 0; if (g) *g = 0; if (b) *b = 0; if (a) *a = 0; return false; }
    /// Send what was queued to the graphics API now (before code that draws on the same surface another way, e.g. raw GL).
    virtual void Flush() {}
    /// The graphics driver's name ("direct3d11", "opengl", "software", "" = unknown) and whether it is GPU accelerated.
    virtual std::string DriverName() { return std::string(); }
    virtual bool IsAccelerated() { return false; }
    /// Triangles from separate position / colour / uv arrays with byte strides, like SDL_RenderGeometryRaw: positions are float pairs,
    /// colours RGBA bytes, uvs float pairs; `indices` (null = none) are `indexSize` 1, 2 or 4 byte unsigned numbers. The default builds
    /// a Vertex array and calls Geometry, so every painter has it.
    virtual void GeometryRaw(ui2d::Tex t, const float* xy, int xyStride, const std::uint8_t* rgba, int rgbaStride, const float* uv, int uvStride,
                             int numVerts, const void* indices, int numIndices, int indexSize);

    // ---- sharing textures with another OpenGL context (the 3D renderer's), so its frame is shown without a CPU copy ------
    // The renderer's context is made with GLAttributes::shareWith = GLShareWindow(). Each frame: fence = GLFence(); the renderer
    // waits for it, draws into GLTextureName(t) and makes its own fence; GLTextureWritten(t, itsFence). Textures and fences are
    // shared objects (OpenGL 3.3 core specification, appendix D); the fences keep the two contexts in order on the GPU, so
    // neither side waits on the CPU. Painters without OpenGL return null / 0 and the host reads the pixels back as before.
    /// The window whose GL context another context may share with; null = this painter has no GL context.
    virtual Window* GLShareWindow() { return nullptr; }
    /// The GL texture name behind `t` (0 = none, or not a texture of this painter).
    virtual unsigned GLTextureName(ui2d::Tex t) { (void)t; return 0; }
    /// Send everything queued so far and return a GL fence after it (a GLsync the other context waits on with glWaitSync and
    /// then deletes); null when the context has no fences (OpenGL 3.0 without ARB_sync): the commands were still flushed.
    virtual void* GLFence() { return nullptr; }
    /// Another context drew into `t`; `fence` (its GLsync, or null when that context finished with glFinish) is waited on by
    /// the GPU before this painter's next draw that reads `t`, then deleted. Counts as a texture change (PainterTextureChanges).
    virtual void GLTextureWritten(ui2d::Tex t, void* fence) { (void)t; (void)fence; }

    // ---- sharing one Direct3D 11 device with the 3D renderer, so its frame is shown without a CPU copy ------------------
    // The Direct3D 11 painter's device is handed to D3D11Renderer::InitShared. Each frame: tex = D3D11Texture(t) (everything the
    // painter queued is drawn first, so a draw that read last frame's picture comes before the renderer overwrites it);
    // D3D11Renderer::RenderToTexture(..., tex); D3D11TextureWritten(t). Both draw on the device's one immediate context, so the
    // GPU keeps them in order with no fence. Painters without Direct3D 11 return null and the host reads the pixels back as before.
    /// The ID3D11Device* this painter draws with (no reference added); null = not a Direct3D 11 painter.
    virtual void* D3D11Device() { return nullptr; }
    /// The ID3D11Texture2D* behind `t` (R8G8B8A8_UNORM, one sample, no reference added, valid while `t` lives), after drawing what
    /// was queued; null when `t` is not a texture of this painter, is the current render target, or the painter is not Direct3D 11.
    virtual void* D3D11Texture(ui2d::Tex t) { (void)t; return nullptr; }
    /// Another user of the device drew into `t`: counts as a texture change (PainterTextureChanges).
    virtual void D3D11TextureWritten(ui2d::Tex t) { (void)t; }

    // ---- the frame --------------------------------------------------------------------------
    /// Show what was drawn. Software: copies the frame buffer to the window, then (with SetVSync(true))
    /// waits for the next refresh period, because a software present has no display sync to lean on.
    virtual void Present() = 0;
    /// Ask for vertical sync. Returns true when the display really syncs the present (a GL swap interval,
    /// or the browser's frame timing); false when it only paces (software) or cannot.
    virtual bool SetVSync(bool on) = 0;
    /// The target's pixels as RGBA8, top row first (screenshots, tests). False when unsupported.
    virtual bool ReadPixels(std::vector<std::uint8_t>& rgba, int& w, int& h) = 0;

    // ---- asset helpers shared by every implementation ---------------------------------------
    /// Where LoadTexture also looks for a relative path (the game folder).
    void SetBaseDir(const std::string& dir) { m_baseDir = dir; }
    /// Decode an image file once and cache the texture, blended, nearest-sampled (a miss is cached too).
    /// Tries `path`, then the base directory + `path`.
    ui2d::Tex LoadTexture(const std::string& path) override;
    /// The picture filtered down to `w` x `h` (UIDownscaleImage, UIImageScale.hpp), linear-sampled and cached per size, so an image
    /// drawn smaller than its file skips no texels. Falls back to LoadTexture when the file cannot be read or a size is not positive.
    ui2d::Tex LoadTextureSized(const std::string& path, int w, int h) override;
    /// How cached image textures are sampled when drawn at another size: linear (smooth UI) or nearest
    /// (pixel-art). Textures start nearest, as before; the UI pass sets it each frame (UIPainter.hpp).
    void SetImageFilter(bool linear) override;
    void SetTextureFilter(ui2d::Tex t, bool linear) override;
    /// The glyph atlas of a TTF font, uploaded again when the font baked new characters.
    ui2d::Tex FontAtlas(okay::TtfFont* font) override;
    /// An atlas page of the UI batcher (ui2d::BatchPainter) as one painter texture, updated in place or replaced
    /// when its size changed. Page 0 (font glyphs) is sampled linearly, page 1 (images) nearest.
    ui2d::Tex UploadAtlas(const okay::Image& page, int pageIndex, ui2d::Tex existing) override;
    /// The texture bound to `path` in the cache (null when not loaded), without loading.
    ui2d::Tex CachedTexture(const std::string& path) const;

protected:
    /// Derived destructors call this first: destroys the cached textures through the virtual DestroyTexture.
    void ReleaseCachedTextures();

private:
    struct FontUp { ui2d::Tex tex = nullptr; std::uint32_t gen = 0; int w = 0, h = 0; };
    std::string m_baseDir;
    bool m_imgLinear = false;
    std::unordered_map<std::string, ui2d::Tex> m_cache;
    std::unordered_map<std::string, ui2d::Tex> m_sized;   // LoadTextureSized: "path@WxH" -> texture (always linear; a miss is cached)
    std::unordered_map<okay::TtfFont*, FontUp> m_fonts;
};

struct PainterDesc {
    bool vsync = true;
    /// Fail instead of falling back to a software renderer when no accelerated one can be made (the caller tries something else first).
    bool requireAccelerated = false;
};

/// opengl (own code, off by default): a GPU painter on a window of the own backend made with WindowDesc::opengl. It creates the
/// window's GL context (Window::CreateGLContext, 3.3 core first, else what the driver gives), loads its entry points through
/// `b.GLProcAddress` and owns the context (destroyed with the painter, which must go before the window). Pixels and rules follow
/// the software painter (same device rounding, source-over blending, nearest = floor(u * w), clip = scissor), so the two agree
/// within GPU rounding. In the browser the context is WebGL 2 (OpenGL ES 3.0, GLSL ES 3.00 shaders). Null (and `err`) for a
/// window without a GL pixel format, or a GL older than 3.0 (ES 3.0).
std::unique_ptr<Painter> CreateGLPainter(Window& w, Backend& b, const PainterDesc& d = PainterDesc(), std::string* err = nullptr);

/// direct3d11 (own code, Windows): a Direct3D 11 painter on a window of the own backend made WITHOUT WindowDesc::opengl (a window
/// that carries a GL pixel format is not given a flip-model swap chain). It makes its own device (hardware, feature level 11.0,
/// 10.1 or 10.0) and a DXGI flip-model swap chain on the window's HWND (D3D11SwapChain, two R8G8B8A8 buffers, resized with the
/// window). Pixels and rules are the software painter's, as for the OpenGL painter (TrianglePainter). Null (and `err`) off Windows,
/// without a Direct3D 11 device, or when the swap chain or the 2D shader cannot be made. UNVERIFIED on Windows until the
/// windows-tests workflow runs `d3d11_painter`.
std::unique_ptr<Painter> CreateD3D11Painter(Window& w, const PainterDesc& d = PainterDesc(), std::string* err = nullptr);
/// The Direct3D 11 painter with no window: the "window" is an offscreen w x h texture (ReadPixels reads it; Present only sends the
/// commands). `warp` = Microsoft's software rasteriser (D3D_DRIVER_TYPE_WARP, part of Windows), so tests run on machines with no
/// graphics card. Null (and `err`) off Windows or when the device cannot be made.
std::unique_ptr<Painter> CreateD3D11PainterOffscreen(int w, int h, bool warp, std::string* err = nullptr);

} // namespace okay::platform
