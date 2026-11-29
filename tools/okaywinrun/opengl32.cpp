// okay-winrun's own opengl32.dll: the wgl functions (contexts, wglGetProcAddress, the WGL_ARB/EXT extensions programs
// ask for) and every OpenGL function in opengl_functions.inc.
//
// The program calls OpenGL in the Microsoft x64 convention; Linux's libGL uses the System V one, and the two pass
// floating-point arguments differently. Each function therefore gets an adapter: one instance of GLThunk whose type
// comes from the system's <GL/gl.h> / <GL/glext.h> prototype of that function, declared `ms_abi`, so the compiler itself
// converts every argument and the result. Its target is looked up through the engine's platform layer once a context
// is current. The wgl functions follow Microsoft's documentation of each, and of the WGL_ARB_create_context attribute
// list (Khronos extension specification). Our own code.
#define GL_GLEXT_PROTOTYPES 1
#include <GL/gl.h>
#include <GL/glext.h>

#include "gui.hpp"
#include "handles.hpp"
#include "winrun.hpp"

#include <cstdio>
#include <cstring>
#include <vector>

#define WINAPI __attribute__((ms_abi))

namespace okaywinrun {
namespace {

using BOOL = int;

struct GLEntry {
    const char* name;
    void* adapter;
    void** target;
};

template <size_t Id, typename F>
struct GLThunk;
template <size_t Id, typename R, typename... A>
struct GLThunk<Id, R(A...)> {
    static void* target;
    static R WINAPI Call(A... a) { return reinterpret_cast<R (*)(A...)>(target)(a...); }
};
template <size_t Id, typename R, typename... A>
void* GLThunk<Id, R(A...)>::target = nullptr;

template <size_t Id, typename F>
GLEntry MakeEntry(const char* name) {
    return GLEntry{name, reinterpret_cast<void*>(&GLThunk<Id, F>::Call), &GLThunk<Id, F>::target};
}

#define OKAY_GL(name) MakeEntry<__COUNTER__, decltype(name)>(#name),
const std::vector<GLEntry>& GLTable() {
    static const std::vector<GLEntry> table = {
#include "opengl_functions.inc"
    };
    return table;
}
#undef OKAY_GL

const GLEntry* FindGL(const char* name) {
    if (!name) return nullptr;
    for (const GLEntry& e : GLTable())
        if (std::strcmp(e.name, name) == 0) return &e;
    return nullptr;
}

// ---- WGL_ARB_create_context attributes (Khronos specification) ----
constexpr int kWglContextMajor = 0x2091, kWglContextMinor = 0x2092, kWglContextFlags = 0x2094,
              kWglContextProfileMask = 0x9126, kWglCoreProfileBit = 0x1;

GuiGLContext* MakeContext(void* hdc, const okay::platform::GLAttributes& attrs) {
    GuiWindow* w = WindowOfDC(hdc);
    if (!w || !w->platform) { SetLastErrorValue(kErrorInvalidHandle); return nullptr; }
    if (!w->platform->CreateGLContext(attrs)) { SetLastErrorValue(kErrorInvalidParameter); return nullptr; }
    auto* c = new GuiGLContext;
    c->window = w;
    c->attrs = attrs;
    w->glCurrentOwner = c;
    ResolveGLFunctions();  // CreateGLContext made it current
    return c;
}

thread_local GuiGLContext* tCurrent = nullptr;

void* WINAPI wglCreateContext(void* hdc) {
    okay::platform::GLAttributes a;
    a.major = 2;  // a plain wglCreateContext gives a legacy (compatibility) context, as on Windows
    a.minor = 1;
    a.compatibility = true;
    return MakeContext(hdc, a);
}

void* WINAPI wglCreateContextAttribsARB(void* hdc, void* /*share*/, const int* attribs) {
    okay::platform::GLAttributes a;
    a.major = 1;
    a.minor = 0;
    a.compatibility = true;
    for (const int* p = attribs; p && p[0]; p += 2) {
        if (p[0] == kWglContextMajor) a.major = p[1];
        else if (p[0] == kWglContextMinor) a.minor = p[1];
        else if (p[0] == kWglContextProfileMask) a.compatibility = (p[1] & kWglCoreProfileBit) == 0;
        else if (p[0] == kWglContextFlags) {}  // debug / forward-compatible: no effect here
    }
    if (a.major < 3) a.compatibility = true;
    return MakeContext(hdc, a);
}

BOOL WINAPI wglMakeCurrent(void* hdc, void* hglrc) {
    auto* c = static_cast<GuiGLContext*>(hglrc);
    if (!c) {
        if (okay::platform::Backend* b = GuiBackend()) b->ReleaseCurrent();
        tCurrent = nullptr;
        return 1;
    }
    GuiWindow* w = hdc ? WindowOfDC(hdc) : c->window;
    if (!w || !w->platform) { SetLastErrorValue(kErrorInvalidHandle); return 0; }
    if (w != c->window) {  // the context made for one window, used with another: the platform layer has one per window
        if (!w->platform->CreateGLContext(c->attrs)) return 0;
        c->window = w;
    }
    if (!w->platform->MakeCurrent()) return 0;
    tCurrent = c;
    ResolveGLFunctions();
    return 1;
}

BOOL WINAPI wglDeleteContext(void* hglrc) {
    auto* c = static_cast<GuiGLContext*>(hglrc);
    if (!c) { SetLastErrorValue(kErrorInvalidHandle); return 0; }
    if (tCurrent == c) tCurrent = nullptr;
    if (c->window && c->window->platform && c->window->glCurrentOwner == c) {
        c->window->platform->DestroyGLContext();
        c->window->glCurrentOwner = nullptr;
    }
    delete c;
    return 1;
}

void* WINAPI wglGetCurrentContext() { return tCurrent; }
void* WINAPI wglGetCurrentDC() { return tCurrent && tCurrent->window ? &tCurrent->window->dc : nullptr; }
BOOL WINAPI wglShareLists(void*, void*) { return 1; }  // the platform layer shares nothing; textures stay per context

BOOL WINAPI wglSwapIntervalEXT(int interval) {
    return tCurrent && tCurrent->window && tCurrent->window->platform && tCurrent->window->platform->SetSwapInterval(interval) ? 1 : 0;
}
int WINAPI wglGetSwapIntervalEXT() { return 1; }
const char* WINAPI wglGetExtensionsStringARB(void* /*hdc*/) {
    return "WGL_ARB_create_context WGL_ARB_create_context_profile WGL_ARB_extensions_string WGL_EXT_swap_control "
           "WGL_ARB_pixel_format";
}
const char* WINAPI wglGetExtensionsStringEXT() { return wglGetExtensionsStringARB(nullptr); }
// WGL_ARB_pixel_format: every request gets our one format (RGBA8, depth 24, double-buffered), number 1.
BOOL WINAPI wglChoosePixelFormatARB(void*, const int*, const float*, uint32_t maxFormats, int* formats, uint32_t* count) {
    if (count) *count = maxFormats > 0 ? 1 : 0;
    if (formats && maxFormats > 0) formats[0] = 1;
    return 1;
}

void* WINAPI wglGetProcAddress(const char* name) {
    if (!name) return nullptr;
    static const Export kWglExtensions[] = {
        {"opengl32.dll", "wglCreateContextAttribsARB", reinterpret_cast<void*>(&wglCreateContextAttribsARB)},
        {"opengl32.dll", "wglSwapIntervalEXT", reinterpret_cast<void*>(&wglSwapIntervalEXT)},
        {"opengl32.dll", "wglGetSwapIntervalEXT", reinterpret_cast<void*>(&wglGetSwapIntervalEXT)},
        {"opengl32.dll", "wglGetExtensionsStringARB", reinterpret_cast<void*>(&wglGetExtensionsStringARB)},
        {"opengl32.dll", "wglGetExtensionsStringEXT", reinterpret_cast<void*>(&wglGetExtensionsStringEXT)},
        {"opengl32.dll", "wglChoosePixelFormatARB", reinterpret_cast<void*>(&wglChoosePixelFormatARB)},
    };
    for (const Export& e : kWglExtensions)
        if (std::strcmp(e.name, name) == 0) return e.address;
    const GLEntry* g = FindGL(name);
    if (!g) return nullptr;
    if (!*g->target) ResolveGLFunctions();
    return *g->target ? g->adapter : nullptr;  // as on Windows: null for a function the context does not have
}

// The opengl32.dll exports: the wgl functions above and every OpenGL function of the table.
std::vector<Export>& OpenGLExports() {
    static std::vector<Export> list = [] {
        std::vector<Export> v = {
            {"opengl32.dll", "wglCreateContext", reinterpret_cast<void*>(&wglCreateContext)},
            {"opengl32.dll", "wglMakeCurrent", reinterpret_cast<void*>(&wglMakeCurrent)},
            {"opengl32.dll", "wglDeleteContext", reinterpret_cast<void*>(&wglDeleteContext)},
            {"opengl32.dll", "wglGetCurrentContext", reinterpret_cast<void*>(&wglGetCurrentContext)},
            {"opengl32.dll", "wglGetCurrentDC", reinterpret_cast<void*>(&wglGetCurrentDC)},
            {"opengl32.dll", "wglGetProcAddress", reinterpret_cast<void*>(&wglGetProcAddress)},
            {"opengl32.dll", "wglShareLists", reinterpret_cast<void*>(&wglShareLists)},
        };
        for (const GLEntry& g : GLTable()) v.push_back({"opengl32.dll", g.name, g.adapter});
        return v;
    }();
    return list;
}
struct RegisterOpenGL : ExportTable {
    RegisterOpenGL() : ExportTable(OpenGLExports().data(), OpenGLExports().size()) {}
};
const RegisterOpenGL gOpenGLExports;

}  // namespace

void ResolveGLFunctions() {
    okay::platform::Backend* b = GuiBackend();
    if (!b) return;
    for (const GLEntry& e : GLTable())
        if (void* f = b->GLProcAddress(e.name)) *e.target = f;
}

}  // namespace okaywinrun
