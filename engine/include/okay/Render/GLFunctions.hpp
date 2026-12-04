#pragma once
// The one OpenGL loader (docs/engine/shared_code.md): one table of entry points and one function that fills it from the host's
// get-proc function. Used by the 3D renderer (okay::GLRenderer::LoadGL, which the RHI's OpenGL device shares), the OpenGL 2D
// painter (engine/src/Platform/GLPainter.cpp) and OkayUI's OpenGL render backend (okayui/render/OkayUIRender_GL.cpp).
//
// Written from the OpenGL 3.3 core specification, the OpenGL 2.1 specification, the OpenGL ES 3.0 specification and the
// ARB_instanced_arrays, ARB_draw_instanced, ARB_sync and ARB_timer_query extension texts (Khronos): the entry point names, their
// parameter lists, and which version brings which call. No GL header is included and nothing is linked: the types below are the
// sizes the specifications give (GLenum and GLuint 32-bit unsigned, GLsizeiptr pointer-sized, GLsync a pointer), so the same
// header builds for GLX, WGL, EGL, WebGL 2 and headless builds, and costs nothing where no context is ever made.
//
// Each entry names the users that cannot start without it (R the 3D renderer, P the painter, U the OkayUI backend); everything
// is loaded for everyone, so the three get the same pointers for the same names. After loading:
//   - FenceSync is kept only on OpenGL 3.2 or newer or OpenGL ES 3.0 or newer (a name handed out for an older context is not
//     callable), and only when WaitSync and DeleteSync resolved too: a null FenceSync means "no fences";
//   - the instancing calls fall back to their ARB extension names (glVertexAttribDivisorARB, glDrawArraysInstancedARB,
//     glDrawElementsInstancedARB) when the core names are missing. A loaded pointer is still no proof the context has the
//     feature: the renderer asks gl_render::ContextHas before it uses instancing or timer queries.
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>

#if defined(_WIN32) && !defined(OKAY_GLAPI)
#define OKAY_GLAPI __stdcall   // the calling convention of opengl32 and WGL's entry points (same as the default on x64)
#elif !defined(OKAY_GLAPI)
#define OKAY_GLAPI
#endif

namespace okay {
namespace glfn {

typedef unsigned int GLenum_;   typedef unsigned int GLuint_;  typedef int GLint_;          typedef int GLsizei_;
typedef unsigned char GLboolean_; typedef float GLfloat_;      typedef double GLdouble_;    typedef char GLchar_;
typedef std::ptrdiff_t GLsizeiptr_; typedef std::ptrdiff_t GLintptr_; typedef unsigned int GLbitfield_;
typedef unsigned char GLubyte_; typedef void* GLsync_;

/// Which programs need an entry point to start.
enum Need : unsigned { kOptional = 0, kRenderer = 1, kPainter = 2, kUI = 4 };

// F(return type, name without "gl", (parameters), users that need it)
#define OKAY_GL_FUNCTIONS(F) \
    F(GLuint_, CreateShader, (GLenum_), kRenderer | kPainter | kUI) \
    F(void, ShaderSource, (GLuint_, GLsizei_, const GLchar_* const*, const GLint_*), kRenderer | kPainter | kUI) \
    F(void, CompileShader, (GLuint_), kRenderer | kPainter | kUI) \
    F(void, GetShaderiv, (GLuint_, GLenum_, GLint_*), kRenderer | kPainter | kUI) \
    F(void, GetShaderInfoLog, (GLuint_, GLsizei_, GLsizei_*, GLchar_*), kRenderer | kUI) \
    F(GLuint_, CreateProgram, (), kRenderer | kPainter | kUI) \
    F(void, AttachShader, (GLuint_, GLuint_), kRenderer | kPainter | kUI) \
    F(void, BindAttribLocation, (GLuint_, GLuint_, const GLchar_*), kRenderer | kPainter) \
    F(void, LinkProgram, (GLuint_), kRenderer | kPainter | kUI) \
    F(void, GetProgramiv, (GLuint_, GLenum_, GLint_*), kRenderer | kPainter | kUI) \
    F(void, GetProgramInfoLog, (GLuint_, GLsizei_, GLsizei_*, GLchar_*), kRenderer | kUI) \
    F(void, DeleteShader, (GLuint_), kRenderer | kPainter | kUI) \
    F(void, DeleteProgram, (GLuint_), kRenderer | kPainter | kUI) \
    F(void, UseProgram, (GLuint_), kRenderer | kPainter | kUI) \
    F(GLint_, GetUniformLocation, (GLuint_, const GLchar_*), kRenderer | kPainter | kUI) \
    F(void, UniformMatrix4fv, (GLint_, GLsizei_, GLboolean_, const GLfloat_*), kRenderer) \
    F(void, Uniform3f, (GLint_, GLfloat_, GLfloat_, GLfloat_), kRenderer) \
    F(void, Uniform1f, (GLint_, GLfloat_), kRenderer) \
    F(void, Uniform3fv, (GLint_, GLsizei_, const GLfloat_*), kRenderer) \
    F(void, Uniform1fv, (GLint_, GLsizei_, const GLfloat_*), kRenderer) \
    F(void, Uniform4fv, (GLint_, GLsizei_, const GLfloat_*), kOptional) \
    F(void, Uniform1i, (GLint_, GLint_), kRenderer | kPainter | kUI) \
    F(void, Uniform2f, (GLint_, GLfloat_, GLfloat_), kRenderer | kPainter | kUI) \
    F(void, GetActiveUniform, (GLuint_, GLuint_, GLsizei_, GLsizei_*, GLint_*, GLenum_*, GLchar_*), kOptional) \
    F(void, GetUniformfv, (GLuint_, GLint_, GLfloat_*), kOptional) \
    F(void, GetUniformiv, (GLuint_, GLint_, GLint_*), kOptional) \
    F(void, GetIntegerv, (GLenum_, GLint_*), kUI) \
    F(void, GetBooleanv, (GLenum_, GLboolean_*), kUI) \
    F(const GLubyte_*, GetString, (GLenum_), kPainter) \
    F(const GLubyte_*, GetStringi, (GLenum_, GLuint_), kOptional) \
    F(GLenum_, GetError, (), kRenderer) \
    F(void, GenBuffers, (GLsizei_, GLuint_*), kRenderer | kPainter | kUI) \
    F(void, BindBuffer, (GLenum_, GLuint_), kRenderer | kPainter | kUI) \
    F(void, BufferData, (GLenum_, GLsizeiptr_, const void*, GLenum_), kRenderer | kPainter | kUI) \
    F(void, BufferSubData, (GLenum_, GLintptr_, GLsizeiptr_, const void*), kOptional) \
    F(void, DeleteBuffers, (GLsizei_, const GLuint_*), kRenderer | kPainter | kUI) \
    F(void, VertexAttribPointer, (GLuint_, GLint_, GLenum_, GLboolean_, GLsizei_, const void*), kRenderer | kPainter | kUI) \
    F(void, EnableVertexAttribArray, (GLuint_), kRenderer | kPainter | kUI) \
    F(void, DisableVertexAttribArray, (GLuint_), kRenderer) \
    F(void, VertexAttrib4fv, (GLuint_, const GLfloat_*), kOptional) \
    F(void, VertexAttribDivisor, (GLuint_, GLuint_), kOptional) \
    F(void, GenVertexArrays, (GLsizei_, GLuint_*), kPainter | kUI) \
    F(void, BindVertexArray, (GLuint_), kPainter | kUI) \
    F(void, DeleteVertexArrays, (GLsizei_, const GLuint_*), kPainter | kUI) \
    F(void, GenFramebuffers, (GLsizei_, GLuint_*), kRenderer | kPainter) \
    F(void, BindFramebuffer, (GLenum_, GLuint_), kRenderer | kPainter) \
    F(void, DeleteFramebuffers, (GLsizei_, const GLuint_*), kRenderer | kPainter) \
    F(void, FramebufferTexture2D, (GLenum_, GLenum_, GLenum_, GLuint_, GLint_), kRenderer | kPainter) \
    F(GLenum_, CheckFramebufferStatus, (GLenum_), kRenderer | kPainter) \
    F(void, GenRenderbuffers, (GLsizei_, GLuint_*), kRenderer) \
    F(void, BindRenderbuffer, (GLenum_, GLuint_), kRenderer) \
    F(void, DeleteRenderbuffers, (GLsizei_, const GLuint_*), kRenderer) \
    F(void, RenderbufferStorage, (GLenum_, GLenum_, GLsizei_, GLsizei_), kRenderer) \
    F(void, RenderbufferStorageMultisample, (GLenum_, GLsizei_, GLenum_, GLsizei_, GLsizei_), kRenderer) \
    F(void, FramebufferRenderbuffer, (GLenum_, GLenum_, GLenum_, GLuint_), kRenderer) \
    F(void, BlitFramebuffer, (GLint_, GLint_, GLint_, GLint_, GLint_, GLint_, GLint_, GLint_, GLbitfield_, GLenum_), kRenderer) \
    F(void, DrawBuffer, (GLenum_), kOptional) \
    F(void, ReadBuffer, (GLenum_), kOptional) \
    F(void, GenTextures, (GLsizei_, GLuint_*), kRenderer | kPainter | kUI) \
    F(void, BindTexture, (GLenum_, GLuint_), kRenderer | kPainter | kUI) \
    F(void, TexImage2D, (GLenum_, GLint_, GLint_, GLsizei_, GLsizei_, GLint_, GLenum_, GLenum_, const void*), kRenderer | kPainter | kUI) \
    F(void, TexSubImage2D, (GLenum_, GLint_, GLint_, GLint_, GLsizei_, GLsizei_, GLenum_, GLenum_, const void*), kPainter) \
    F(void, CompressedTexImage2D, (GLenum_, GLint_, GLenum_, GLsizei_, GLsizei_, GLint_, GLsizei_, const void*), kOptional) \
    F(void, TexParameteri, (GLenum_, GLenum_, GLint_), kRenderer | kPainter | kUI) \
    F(void, GenerateMipmap, (GLenum_), kOptional) \
    F(void, DeleteTextures, (GLsizei_, const GLuint_*), kRenderer | kPainter | kUI) \
    F(void, PixelStorei, (GLenum_, GLint_), kPainter | kUI) \
    F(void, ActiveTexture, (GLenum_), kRenderer | kPainter | kUI) \
    F(void, Viewport, (GLint_, GLint_, GLsizei_, GLsizei_), kRenderer | kPainter | kUI) \
    F(void, Scissor, (GLint_, GLint_, GLsizei_, GLsizei_), kPainter | kUI) \
    F(void, ClearColor, (GLfloat_, GLfloat_, GLfloat_, GLfloat_), kRenderer | kPainter) \
    F(void, ClearDepth, (GLdouble_), kOptional) \
    F(void, Clear, (GLbitfield_), kRenderer | kPainter) \
    F(void, Enable, (GLenum_), kRenderer | kPainter | kUI) \
    F(void, Disable, (GLenum_), kRenderer | kPainter | kUI) \
    F(GLboolean_, IsEnabled, (GLenum_), kUI) \
    F(void, BlendFunc, (GLenum_, GLenum_), kRenderer) \
    F(void, BlendFuncSeparate, (GLenum_, GLenum_, GLenum_, GLenum_), kPainter | kUI) \
    F(void, BlendEquation, (GLenum_), kPainter) \
    F(void, BlendEquationSeparate, (GLenum_, GLenum_), kUI) \
    F(void, DepthMask, (GLboolean_), kRenderer) \
    F(void, DepthFunc, (GLenum_), kRenderer) \
    F(void, ColorMask, (GLboolean_, GLboolean_, GLboolean_, GLboolean_), kUI) \
    F(void, CullFace, (GLenum_), kOptional) \
    F(void, DrawArrays, (GLenum_, GLint_, GLsizei_), kRenderer | kPainter) \
    F(void, DrawElements, (GLenum_, GLsizei_, GLenum_, const void*), kUI) \
    F(void, DrawArraysInstanced, (GLenum_, GLint_, GLsizei_, GLsizei_), kOptional) \
    F(void, DrawElementsInstanced, (GLenum_, GLsizei_, GLenum_, const void*, GLsizei_), kOptional) \
    F(void, ReadPixels, (GLint_, GLint_, GLsizei_, GLsizei_, GLenum_, GLenum_, void*), kRenderer | kPainter | kUI) \
    F(void, Finish, (), kPainter) \
    F(void, Flush, (), kPainter) \
    F(GLsync_, FenceSync, (GLenum_, GLbitfield_), kOptional) \
    F(void, WaitSync, (GLsync_, GLbitfield_, unsigned long long), kOptional) \
    F(void, DeleteSync, (GLsync_), kOptional) \
    F(void, GenQueries, (GLsizei_, GLuint_*), kOptional) \
    F(void, DeleteQueries, (GLsizei_, const GLuint_*), kOptional) \
    F(void, QueryCounter, (GLuint_, GLenum_), kOptional) \
    F(void, GetQueryObjectiv, (GLuint_, GLenum_, GLint_*), kOptional) \
    F(void, GetQueryObjectui64v, (GLuint_, GLenum_, std::uint64_t*), kOptional)

/// The loaded entry points. A member is null when the host did not hand out its name (or a check above dropped it).
struct Functions {
#define OKAY_GL_MEMBER(ret, name, args, need) ret (OKAY_GLAPI *name) args = nullptr;
    OKAY_GL_FUNCTIONS(OKAY_GL_MEMBER)
#undef OKAY_GL_MEMBER
};

/// The host's get-proc function (SDL_GL_GetProcAddress, glXGetProcAddress, wglGetProcAddress + opengl32, eglGetProcAddress) with
/// a pointer of the caller's (a Backend, or null).
using GetProc = void* (*)(void* user, const char* name);

/// The current context's version from GL_VERSION: desktop "4.6 ..." or "OpenGL ES 3.0 ...". False without GetString or a context.
inline bool ContextVersion(const Functions& f, int& major, int& minor, bool& es) {
    major = minor = 0; es = false;
    const char* v = f.GetString ? (const char*)f.GetString(0x1F02 /*GL_VERSION*/) : nullptr;
    if (!v) return false;
    es = std::strncmp(v, "OpenGL ES ", 10) == 0;
    if (es) v += 10;
    major = std::atoi(v);
    if (const char* dot = std::strchr(v, '.')) minor = std::atoi(dot + 1);
    return major > 0;
}

/// Fills `f` for the context current on this thread. True when every entry point `need` names was found; otherwise the
/// missing names, space-separated, go to `missing` (when given). Optional entry points are loaded whatever the result.
inline bool LoadFunctions(Functions& f, GetProc gp, void* user, unsigned need, std::string* missing = nullptr) {
    f = Functions();
    if (!gp) { if (missing) *missing = "the get-proc function"; return false; }
    bool ok = true;
#define OKAY_GL_LOAD(ret, name, args, needBy) \
    f.name = reinterpret_cast<ret (OKAY_GLAPI *) args>(gp(user, "gl" #name)); \
    if (!f.name && ((unsigned)(needBy) & need)) { ok = false; if (missing) { if (!missing->empty()) *missing += ' '; *missing += "gl" #name; } }
    OKAY_GL_FUNCTIONS(OKAY_GL_LOAD)
#undef OKAY_GL_LOAD
    // Instancing: the core names are GL 3.1 / 3.3; contexts without them may have the ARB extensions' names.
    if (!f.VertexAttribDivisor)
        f.VertexAttribDivisor = reinterpret_cast<void (OKAY_GLAPI *)(GLuint_, GLuint_)>(gp(user, "glVertexAttribDivisorARB"));
    if (!f.DrawArraysInstanced)
        f.DrawArraysInstanced = reinterpret_cast<void (OKAY_GLAPI *)(GLenum_, GLint_, GLsizei_, GLsizei_)>(gp(user, "glDrawArraysInstancedARB"));
    if (!f.DrawElementsInstanced)
        f.DrawElementsInstanced = reinterpret_cast<void (OKAY_GLAPI *)(GLenum_, GLsizei_, GLenum_, const void*, GLsizei_)>(gp(user, "glDrawElementsInstancedARB"));
    // Fences: callable from OpenGL 3.2 (ARB_sync) and OpenGL ES 3.0; a name alone does not say the context has them.
    int major = 0, minor = 0; bool es = false;
    const bool known = ContextVersion(f, major, minor, es);
    const bool fences = known && (es ? major >= 3 : (major > 3 || (major == 3 && minor >= 2)));
    if (!fences || !f.WaitSync || !f.DeleteSync) f.FenceSync = nullptr;   // WaitSync / DeleteSync stay as loaded
    return ok;
}

} // namespace glfn
} // namespace okay
