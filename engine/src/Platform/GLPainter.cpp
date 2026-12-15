// The OpenGL okay::platform::Painter (own code, off by default). See Painter.hpp.
//
// Written from the OpenGL 3.3 core and 3.0 specifications (Khronos), the OpenGL ES 3.0 specification (what WebGL 2 is, for the
// browser build: WebBackend.cpp) and the GLSL 1.30 / 3.30 / ES 3.00 language specifications, and from
// our own software painter (okayui/soft/OkayUI_SoftPainter.cpp), whose rules it follows: the same rounding from logical to device
// pixels, source-over blending with the destination alpha kept as a + d * (1 - a), "None" writing the colour as it is, nearest
// sampling at floor(u * w), the clip as a device rectangle. No other renderer's code was read or followed.
//
// How it draws: TrianglePainter.hpp (shared with the Direct3D 11 painter) turns every primitive into triangles in device pixels and
// batches them; this file draws a batch with OpenGL. One shader: colour * texture (or colour alone). No GL header and no link-time GL: entry points come from Backend::GLProcAddress, enums are
// written out below, so the same file builds for GLX (Linux) and WGL (Windows) and costs nothing when it is never used.
#include "TrianglePainter.hpp"
#include "okay/Render/GLFunctions.hpp"   // the one OpenGL loader (OKAY_GLAPI too)

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <vector>

namespace okay::platform {
namespace {

typedef unsigned int GLenum_; typedef unsigned int GLuint_; typedef int GLint_; typedef int GLsizei_;
typedef unsigned char GLboolean_; typedef float GLfloat_; typedef char GLchar_; typedef std::ptrdiff_t GLsizeiptr_;
typedef unsigned int GLbitfield_;

enum : unsigned {
    kTriangles = 0x0004, kUnsignedByte = 0x1401, kFloat = 0x1406,
    kCullFace = 0x0B44, kDepthTest = 0x0B71, kStencilTest = 0x0B90, kScissorTest = 0x0C11, kBlend = 0x0BE2,
    kUnpackAlignment = 0x0CF5, kUnpackRowLength = 0x0CF2, kPackAlignment = 0x0D05,
    kTexture2D = 0x0DE1, kMagFilter = 0x2800, kMinFilter = 0x2801, kWrapS = 0x2802, kWrapT = 0x2803,
    kNearest = 0x2600, kLinear = 0x2601, kClampToEdge = 0x812F, kRgba = 0x1908, kRgba8 = 0x8058,
    kTexture0 = 0x84C0, kSrcAlpha = 0x0302, kOneMinusSrcAlpha = 0x0303, kOne = 1, kFuncAdd = 0x8006,
    kArrayBuffer = 0x8892, kStreamDraw = 0x88E0, kColorBufferBit = 0x4000,
    kVertexShader = 0x8B31, kFragmentShader = 0x8B30, kCompileStatus = 0x8B81, kLinkStatus = 0x8B82,
    kFramebuffer = 0x8D40, kColorAttachment0 = 0x8CE0, kFramebufferComplete = 0x8CD5,
    kVersion = 0x1F02, kRenderer = 0x1F01, kFramebufferSrgb = 0x8DB9,
    kSyncGpuCommandsComplete = 0x9117,
};
constexpr unsigned long long kTimeoutIgnored = 0xFFFFFFFFFFFFFFFFull;

// The entry points come from the one OpenGL loader (okay/Render/GLFunctions.hpp), shared with the 3D renderer and OkayUI's backend.
using Gl = glfn::Functions;

struct GTex final : TrianglePainter::TexRec {
    GLuint_ id = 0, fbo = 0;
};
static_assert(sizeof(TrianglePainter::Vert) == 20, "vertex layout");

const char* kVs =
    "uniform vec2 uView;\n"
    "uniform vec2 uFlip;\n"
    "in vec2 aPos;\n"
    "in vec4 aCol;\n"
    "in vec2 aUv;\n"
    "out vec4 vCol;\n"
    "out vec2 vUv;\n"
    "void main() {\n"
    "    vec2 n = aPos / uView * 2.0 - 1.0;\n"
    "    gl_Position = vec4(n.x, n.y * uFlip.y, 0.0, 1.0);\n"
    "    vCol = aCol;\n"
    "    vUv = aUv;\n"
    "}\n";
const char* kFs =
    "uniform sampler2D uTex;\n"
    "uniform int uUseTex;\n"
    "in vec4 vCol;\n"
    "in vec2 vUv;\n"
    "out vec4 oCol;\n"
    "void main() {\n"
    "    vec4 c = vCol;\n"
    "    if (uUseTex != 0) c *= texture(uTex, vUv);\n"
    "    oCol = c;\n"
    "}\n";

// The painter whose context is current on this (the drawing) thread; another painter makes its own current before it draws.
const void* g_currentPainter = nullptr;

class GLPainter final : public TrianglePainter {
public:
    GLPainter(Window& w, bool vsync) : m_win(w), m_vsync(vsync) {}
    ~GLPainter() override {
        ReleaseCachedTextures();
        m_glAlive = m_ready && m_win.MakeCurrent();   // without the context the records are only deleted
        if (m_glAlive) g_currentPainter = this;
        DestroyAllTextures();
        if (m_glAlive) {
            if (m_vbo) m_gl.DeleteBuffers(1, &m_vbo);
            if (m_vao) m_gl.DeleteVertexArrays(1, &m_vao);
            if (m_prog) m_gl.DeleteProgram(m_prog);
            if (m_white) m_gl.DeleteTextures(1, &m_white);
        }
        if (g_currentPainter == this) g_currentPainter = nullptr;
        m_win.DestroyGLContext();
    }

    bool Start(Backend& b, std::string& err) {
        GLAttributes a; a.major = 3; a.minor = 3; a.compatibility = false; a.depthBits = 0;
        if (!m_win.CreateGLContext(a)) {
            GLAttributes legacy; legacy.major = 3; legacy.minor = 0; legacy.compatibility = true; legacy.depthBits = 0;
            if (!m_win.CreateGLContext(legacy)) { err = "the window has no GL context (was it made with WindowDesc::opengl?)"; return false; }
        }
        g_currentPainter = this;
        m_backend = &b;
        m_ctx = b.CurrentGL().context;   // this window's context, to tell later whether someone else made theirs current
        std::string missing;
        if (!glfn::LoadFunctions(m_gl, [](void* user, const char* name) -> void* { return static_cast<Backend*>(user)->GLProcAddress(name); },
                                 &b, glfn::kPainter, &missing)) { err = "OpenGL 3.0 entry point missing: " + missing; return false; }
        const char* ver = (const char*)m_gl.GetString(kVersion);
        int major = 0, minor = 0;
        glfn::ContextVersion(m_gl, major, minor, m_es);   // OpenGL ES (WebGL 2 in the browser) says "OpenGL ES 3.0 ..."
        if (major < 3) { err = std::string("OpenGL 3.0 or newer needed, the driver offers ") + (ver ? ver : "nothing"); return false; }
        if (!BuildProgram()) { err = m_es ? "the painter's shaders did not compile (GLSL ES 3.00)" : "the painter's shaders did not compile (GLSL 3.30 and 1.30 tried)"; return false; }
        m_gl.GenVertexArrays(1, &m_vao);
        m_gl.GenBuffers(1, &m_vbo);
        m_gl.BindVertexArray(m_vao);
        m_gl.BindBuffer(kArrayBuffer, m_vbo);
        m_gl.EnableVertexAttribArray(0);
        m_gl.EnableVertexAttribArray(1);
        m_gl.EnableVertexAttribArray(2);
        m_gl.VertexAttribPointer(0, 2, kFloat, 0, sizeof(Vert), (const void*)offsetof(Vert, x));
        m_gl.VertexAttribPointer(1, 4, kUnsignedByte, 1, sizeof(Vert), (const void*)offsetof(Vert, r));
        m_gl.VertexAttribPointer(2, 2, kFloat, 0, sizeof(Vert), (const void*)offsetof(Vert, u));
        m_gl.Disable(kCullFace); m_gl.Disable(kDepthTest); m_gl.Disable(kStencilTest);
        if (!m_es) m_gl.Disable(kFramebufferSrgb);   // not a capability in OpenGL ES 3.0 / WebGL 2 (its default framebuffer is not sRGB)
        m_gl.BlendEquation(kFuncAdd);
        m_gl.BlendFuncSeparate(kSrcAlpha, kOneMinusSrcAlpha, kOne, kOneMinusSrcAlpha);
        m_gl.ActiveTexture(kTexture0);
        m_gl.PixelStorei(kUnpackAlignment, 1);
        m_gl.PixelStorei(kPackAlignment, 1);
        if (m_es) {   // WebGL warns about a sampler with no texture on its unit even when the shader skips it: untextured draws get a white texel
            static const std::uint8_t kWhite[4] = {255, 255, 255, 255};
            m_gl.GenTextures(1, &m_white);
            m_gl.BindTexture(kTexture2D, m_white);
            m_gl.TexParameteri(kTexture2D, kMinFilter, (GLint_)kNearest);
            m_gl.TexParameteri(kTexture2D, kMagFilter, (GLint_)kNearest);
            m_gl.TexImage2D(kTexture2D, 0, (GLint_)kRgba8, 1, 1, 0, kRgba, kUnsignedByte, kWhite);
        }
        // Fences (OpenGL 3.2 / ARB_sync, OpenGL ES 3.0) are optional, for sharing textures with the 3D renderer's context (GLFence):
        // the loader keeps m_gl.FenceSync only where the context's version has them (null: no fences).
        if (const char* r = (const char*)m_gl.GetString(kRenderer)) m_rendererName = r;
        m_swapSynced = m_win.SetSwapInterval(m_vsync ? 1 : 0) && m_vsync;
        SyncSize();
        m_ready = true;
        return true;
    }

    PainterKind Kind() const override { return PainterKind::OpenGL; }
    std::string DriverName() override { return "opengl"; }
    bool IsAccelerated() override { return true; }
    /// The GL_RENDERER string (for a log line: "llvmpipe" means Mesa's CPU rasteriser).
    const std::string& RendererName() const { return m_rendererName; }

    void Flush() override { Use(); FlushBatch(); m_gl.Flush(); }

    // ---- sharing textures with the 3D renderer's context (Painter.hpp) ----------------------------
    Window* GLShareWindow() override { return m_es ? nullptr : &m_win; }   // WebGL has one context per canvas: nothing to share with
    unsigned GLTextureName(ui2d::Tex tex) override { const GTex* t = G(tex); return t ? t->id : 0; }
    void* GLFence() override {
        Use(); FlushBatch();
        void* f = m_gl.FenceSync ? m_gl.FenceSync(kSyncGpuCommandsComplete, 0) : nullptr;
        m_gl.Flush();   // the fence (or, without one, the draws) must reach the GPU before the other context waits
        return f;
    }
    void GLTextureWritten(ui2d::Tex tex, void* fence) override {
        if (!G(tex)) return;
        NotePainterTextureChange();
        Use(); FlushBatch();
        if (fence && m_gl.FenceSync) { m_gl.WaitSync(fence, 0, kTimeoutIgnored); m_gl.DeleteSync(fence); }   // a GPU-side wait: the CPU goes on
        // BackendDraw binds the texture again before the next draw that reads it, which the sharing rules ask for.
    }

    // ---- the frame --------------------------------------------------------------------------
    void Present() override {
        Use(); FlushBatch();
        if (Target()) SetRenderTarget(nullptr);
        m_win.SwapBuffers();
        if (m_vsync && !m_swapSynced) Pace();
    }
    bool SetVSync(bool on) override {
        Use();
        m_vsync = on;
        m_swapSynced = m_win.SetSwapInterval(on ? 1 : 0) && on;
        return m_swapSynced;
    }
    bool ReadPixels(std::vector<std::uint8_t>& rgba, int& w, int& h) override {
        Use(); FlushBatch(); SyncSize();
        BackendBindTarget();
        w = Width(); h = Height();
        rgba.assign((std::size_t)w * (std::size_t)h * 4, 0);
        m_gl.ReadPixels(0, 0, w, h, kRgba, kUnsignedByte, rgba.data());
        if (!Target()) {   // the window's rows come bottom-up; a target's are already top-down (see the vertex shader)
            std::vector<std::uint8_t> row((std::size_t)w * 4);
            for (int y = 0; y < h / 2; ++y) {
                std::uint8_t* a = &rgba[(std::size_t)y * w * 4];
                std::uint8_t* b = &rgba[(std::size_t)(h - 1 - y) * w * 4];
                std::memcpy(row.data(), a, row.size()); std::memcpy(a, b, row.size()); std::memcpy(b, row.data(), row.size());
            }
        }
        return !rgba.empty();
    }

protected:
    // ---- TrianglePainter's hooks ------------------------------------------------------------------
    void BackendUse() override { if (m_glAlive) Use(); }
    void BackendWindowSize(int& w, int& h) override { m_win.GetDrawableSize(w, h); }
    void BackendBindTarget() override {
        if (!m_glAlive) return;
        const GTex* t = static_cast<const GTex*>(Target());
        m_gl.BindFramebuffer(kFramebuffer, t ? t->fbo : 0);
        m_gl.Viewport(0, 0, Width(), Height());
    }
    void BackendClear(std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a) override {
        m_gl.Disable(kScissorTest);
        m_gl.ClearColor(r / 255.0f, g / 255.0f, b / 255.0f, a / 255.0f);
        m_gl.Clear(kColorBufferBit);
        if (!Target() && (Width() != m_fbW || Height() != m_fbH)) CheckWindowBufferSize(r, g, b, a);
    }
    void BackendDraw(const Vert* v, std::size_t n, const State& s) override {
        const GTex* tex = static_cast<const GTex*>(s.tex);
        const bool toTarget = Target() != nullptr;
        m_gl.UseProgram(m_prog);
        m_gl.BindVertexArray(m_vao);
        m_gl.BindBuffer(kArrayBuffer, m_vbo);
        m_gl.BufferData(kArrayBuffer, (GLsizeiptr_)(n * sizeof(Vert)), v, kStreamDraw);
        m_gl.Uniform2f(m_uView, (float)Width(), (float)Height());
        m_gl.Uniform2f(m_uFlip, 1.0f, toTarget ? 1.0f : -1.0f);
        m_gl.Uniform1i(m_uTex, 0);
        m_gl.Uniform1i(m_uUseTex, tex ? 1 : 0);
        m_gl.BindTexture(kTexture2D, tex ? tex->id : m_white);   // m_white is 0 on desktop GL
        if (s.blend) m_gl.Enable(kBlend); else m_gl.Disable(kBlend);
        if (s.clipOn) {
            m_gl.Enable(kScissorTest);
            const int w = std::max(0, s.cx1 - s.cx0), h = std::max(0, s.cy1 - s.cy0);
            m_gl.Scissor(s.cx0, toTarget ? s.cy0 : Height() - s.cy0 - h, w, h);
        } else m_gl.Disable(kScissorTest);
        m_gl.DrawArrays(kTriangles, 0, (GLsizei_)n);
    }
    TexRec* BackendMakeTexture(const TextureDesc& d, const std::uint8_t* rgba) override {
        GTex* t = new GTex();
        t->scale = d.scale;
        m_gl.GenTextures(1, &t->id);
        m_gl.BindTexture(kTexture2D, t->id);
        ApplyFilter(*t);
        m_gl.TexParameteri(kTexture2D, kWrapS, (GLint_)kClampToEdge);
        m_gl.TexParameteri(kTexture2D, kWrapT, (GLint_)kClampToEdge);
        m_gl.PixelStorei(kUnpackRowLength, 0);
        std::vector<std::uint8_t> zero;
        if (!rgba) { zero.assign((std::size_t)d.width * (std::size_t)d.height * 4, 0); rgba = zero.data(); }
        m_gl.TexImage2D(kTexture2D, 0, (GLint_)kRgba8, d.width, d.height, 0, kRgba, kUnsignedByte, rgba);
        if (d.target) {
            m_gl.GenFramebuffers(1, &t->fbo);
            m_gl.BindFramebuffer(kFramebuffer, t->fbo);
            m_gl.FramebufferTexture2D(kFramebuffer, kColorAttachment0, kTexture2D, t->id, 0);
            const bool ok = m_gl.CheckFramebufferStatus(kFramebuffer) == kFramebufferComplete;
            BackendBindTarget();
            if (!ok) { BackendFreeTexture(t); delete t; return nullptr; }
        }
        return t;
    }
    void BackendUpload(TexRec* rec, const ui2d::Rect& rc, const std::uint8_t* rgba, int pitch) override {
        GTex* t = static_cast<GTex*>(rec);
        m_gl.BindTexture(kTexture2D, t->id);
        if (pitch % 4 == 0) {
            m_gl.PixelStorei(kUnpackRowLength, pitch / 4);
            m_gl.TexSubImage2D(kTexture2D, 0, rc.x, rc.y, rc.w, rc.h, kRgba, kUnsignedByte, rgba);
            m_gl.PixelStorei(kUnpackRowLength, 0);
        } else {   // a pitch that is not whole pixels: pack the rows first
            std::vector<std::uint8_t> packed((std::size_t)rc.w * (std::size_t)rc.h * 4);
            for (int y = 0; y < rc.h; ++y)
                std::memcpy(&packed[(std::size_t)y * (std::size_t)rc.w * 4], rgba + (std::size_t)y * (std::size_t)pitch, (std::size_t)rc.w * 4);
            m_gl.TexSubImage2D(kTexture2D, 0, rc.x, rc.y, rc.w, rc.h, kRgba, kUnsignedByte, packed.data());
        }
    }
    void BackendFreeTexture(TexRec* rec) override {
        GTex* t = static_cast<GTex*>(rec);
        if (m_glAlive) {
            if (t->fbo) m_gl.DeleteFramebuffers(1, &t->fbo);
            if (t->id) m_gl.DeleteTextures(1, &t->id);
        }
        t->fbo = t->id = 0;
    }
    void BackendScaleChanged(TexRec* rec) override {
        GTex* t = static_cast<GTex*>(rec);
        m_gl.BindTexture(kTexture2D, t->id);
        ApplyFilter(*t);
    }

private:
    // Make this painter's context current. Other GL code on this thread (the editor's 3D view, the player's GL path) makes its own
    // context current without going through a painter, so when the backend can say what is current that is checked too, not only
    // which painter drew last.
    void Use() {
        if (g_currentPainter == this && (!m_ctx || m_backend->CurrentGL().context == m_ctx)) return;
        m_win.MakeCurrent();
        g_currentPainter = this;
    }
    GTex* G(ui2d::Tex t) const { return static_cast<GTex*>(T(t)); }
    // The window changed size since the last frame that started with a Clear. Some drivers take the window's new size only at the
    // next buffer swap: Mesa's software GL on X11 without DRI3 (llvmpipe under Xvfb, VNC) asks the X server for the size at the first
    // use after a swap and keeps it until the next swap. A window drawn into or read after its last swap (a read-back, a frame that
    // did not end in Present) then draws and reads its first frame after a resize at the OLD size: the rest of the window stays
    // empty and reads back as zeros. The framebuffer's size cannot be asked for (OpenGL 3.3 core specification, 4.3.1: pixels
    // outside the window's buffer are undefined), so it is looked at: the window was just cleared, so the corner pixel of the new
    // size must hold the clear colour and the pixels just past it must not. If they disagree, one swap makes the driver take the
    // new size (it shows the same picture again: the back buffer still holds the last frame) and the clear is done again.
    void CheckWindowBufferSize(std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a) {
        m_fbW = Width(); m_fbH = Height();
        if (m_es || m_fbW >= kMaxDim || m_fbH >= kMaxDim) return;   // WebGL sizes its canvas buffer itself
        const std::uint8_t want[4] = {r, g, b, a};
        std::uint8_t px[16];
        for (int i = 0; i < 16; ++i) px[i] = (std::uint8_t)~want[i & 3];   // what an untouched read leaves
        m_gl.ReadPixels(m_fbW - 1, m_fbH - 1, 2, 2, kRgba, kUnsignedByte, px);   // rows bottom-up: [inside, right of it], [above, above right]
        // colour only: a window buffer without alpha bits reads alpha back as 255 whatever was cleared
        const bool inside = std::memcmp(px, want, 3) == 0;
        const bool wider = std::memcmp(px + 4, want, 3) == 0, taller = std::memcmp(px + 8, want, 3) == 0;
        if (inside && !wider && !taller) return;
        m_win.SwapBuffers();
        m_gl.Clear(kColorBufferBit);
    }
    void ApplyFilter(const GTex& t) {
        const GLint_ f = (GLint_)(t.scale == ScaleMode::Linear ? kLinear : kNearest);
        m_gl.TexParameteri(kTexture2D, kMinFilter, f);
        m_gl.TexParameteri(kTexture2D, kMagFilter, f);
    }
    bool BuildProgram() {
        static const char* const kDesktop[] = {"#version 330 core\n", "#version 130\n"};
        static const char* const kEs[] = {"#version 300 es\nprecision highp float;\n"};
        const char* const* versions = m_es ? kEs : kDesktop;
        const int count = m_es ? 1 : 2;
        for (int vi = 0; vi < count; ++vi) {
            const char* version = versions[vi];
            auto compile = [&](GLenum_ kind, const char* body) -> GLuint_ {
                GLuint_ sh = m_gl.CreateShader(kind);
                const GLchar_* src[2] = {version, body};
                m_gl.ShaderSource(sh, 2, src, nullptr);
                m_gl.CompileShader(sh);
                GLint_ ok = 0; m_gl.GetShaderiv(sh, kCompileStatus, &ok);
                if (!ok) { m_gl.DeleteShader(sh); return 0; }
                return sh;
            };
            const GLuint_ vs = compile(kVertexShader, kVs), fs = compile(kFragmentShader, kFs);
            if (!vs || !fs) { if (vs) m_gl.DeleteShader(vs); if (fs) m_gl.DeleteShader(fs); continue; }
            GLuint_ p = m_gl.CreateProgram();
            m_gl.AttachShader(p, vs); m_gl.AttachShader(p, fs);
            m_gl.BindAttribLocation(p, 0, "aPos"); m_gl.BindAttribLocation(p, 1, "aCol"); m_gl.BindAttribLocation(p, 2, "aUv");
            m_gl.LinkProgram(p);
            m_gl.DeleteShader(vs); m_gl.DeleteShader(fs);
            GLint_ ok = 0; m_gl.GetProgramiv(p, kLinkStatus, &ok);
            if (!ok) { m_gl.DeleteProgram(p); continue; }
            m_prog = p;
            m_uView = m_gl.GetUniformLocation(p, "uView");
            m_uFlip = m_gl.GetUniformLocation(p, "uFlip");
            m_uTex = m_gl.GetUniformLocation(p, "uTex");
            m_uUseTex = m_gl.GetUniformLocation(p, "uUseTex");
            return true;
        }
        return false;
    }

    void Pace() {   // no display sync (no swap interval): wait out the rest of a refresh period so a loop does not spin
        int hz = m_win.RefreshRateHz();
        if (hz < 20 || hz > 360) hz = 60;
        // In the performance counter's units, so the period is the display's (16.67 ms at 60 Hz, not 16): whole milliseconds
        // are slept (never past the refresh; the Windows backend sets the timer to 1 ms, OwnWin32 SetTimerPeriod1ms).
        const std::uint64_t freq = PerfFrequency();
        if (freq == 0) return;
        const std::uint64_t period = freq / (std::uint64_t)hz;
        const std::uint64_t now = PerfCounter();
        if (m_lastPresent != 0 && now < m_lastPresent + period) {
            const std::uint64_t ms = (m_lastPresent + period - now) * 1000u / freq;
            if (ms > 0) DelayMs((std::uint32_t)ms);
            m_lastPresent += period;
        } else m_lastPresent = now;
    }

    Window& m_win;
    Backend* m_backend = nullptr;   // the backend that made the window (CurrentGL)
    void* m_ctx = nullptr;          // the backend's handle of this painter's context; null when the backend cannot tell
    Gl m_gl;
    bool m_ready = false;
    bool m_glAlive = true;   // false only in the destructor when the context could not be made current: no GL calls then
    bool m_es = false;   // OpenGL ES 3.0 (WebGL 2): GLSL ES shaders, no GL_FRAMEBUFFER_SRGB
    bool m_vsync;
    bool m_swapSynced = false;
    std::uint64_t m_lastPresent = 0;   // Pace: the performance counter at the last paced present
    std::string m_rendererName;
    GLuint_ m_prog = 0, m_vao = 0, m_vbo = 0, m_white = 0;
    GLint_ m_uView = -1, m_uFlip = -1, m_uTex = -1, m_uUseTex = -1;
    int m_fbW = 0, m_fbH = 0;   // the window size the last window Clear checked (CheckWindowBufferSize)
};

} // namespace

std::unique_ptr<Painter> CreateGLPainter(Window& w, Backend& b, const PainterDesc& d, std::string* err) {
    std::unique_ptr<GLPainter> p(new GLPainter(w, d.vsync));
    std::string e;
    if (!p->Start(b, e)) {
        if (err) *err = e;
        return nullptr;
    }
    return p;
}

} // namespace okay::platform
