#pragma once
// Private to the engine: the OpenGL renderer's loaded entry points (GL), its shader sources and the helpers the GLRenderer*.cpp
// files share. GLRenderer.cpp keeps the frame (RenderToPixels, the draw passes), GLRendererShaders.cpp the shader text and compile,
// GLRendererPasses.cpp the programs and post-chain targets, GLRendererResources.cpp the texture and mesh caches.
#include "okay/Render/GLRenderer.hpp"
#include "okay/Components/SkinnedMesh.hpp"
#include "okay/Render/GLFunctions.hpp"   // the one OpenGL loader
#if defined(_WIN32)
// The Windows SDK's GL/gl.h (MSVC) needs WINGDIAPI/APIENTRY from windows.h first; MinGW's does not.
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#endif
#if defined(__ANDROID__)
#  include <GLES3/gl3.h>    // Android (platform/android): OpenGL ES 3.0 types, enums and the core entry points the 1.1 header gave
typedef double GLdouble;      // not in GLES (glClearDepthf takes a float); only the desktop GL path calls glClearDepth, never started on Android
#elif defined(OKAY_PLATFORM_IOS)
// iOS has no desktop GL header: Apple's OpenGL ES 3 header (the OpenGLES framework) gives the same types and enums. The renderer
// never starts there (an iOS window has no GL context; the player falls back to software and the shell draws with Metal).
#  ifndef GLES_SILENCE_DEPRECATION
#    define GLES_SILENCE_DEPRECATION 1
#  endif
#  include <OpenGLES/ES3/gl.h>
typedef double GLdouble;
#else
#  include <GL/gl.h>          // GL 1.1 types + enums only
#endif
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

// ---- Modern GL enums/types not in gl.h (1.1) ------------------------------------
#ifndef GL_FRAGMENT_SHADER
#define GL_FRAGMENT_SHADER 0x8B30
#define GL_VERTEX_SHADER   0x8B31
#endif
#ifndef GL_COMPILE_STATUS
#define GL_COMPILE_STATUS  0x8B81
#define GL_LINK_STATUS     0x8B82
#endif
#ifndef GL_ARRAY_BUFFER
#define GL_ARRAY_BUFFER    0x8892
#define GL_STATIC_DRAW     0x88E4
#define GL_DYNAMIC_DRAW    0x88E8
#endif
#ifndef GL_FRAMEBUFFER
#define GL_FRAMEBUFFER         0x8D40
#define GL_RENDERBUFFER        0x8D41
#define GL_COLOR_ATTACHMENT0   0x8CE0
#define GL_DEPTH_ATTACHMENT    0x8D00
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#define GL_READ_FRAMEBUFFER    0x8CA8
#define GL_DRAW_FRAMEBUFFER    0x8CA9
#endif
#ifndef GL_RGBA8
#define GL_RGBA8               0x8058
#endif
#ifndef GL_ELEMENT_ARRAY_BUFFER
#define GL_ELEMENT_ARRAY_BUFFER 0x8893
#endif
#ifndef GL_RGBA16F
#define GL_RGBA16F             0x881A
#endif
#ifndef GL_DEPTH_COMPONENT24
#define GL_DEPTH_COMPONENT24   0x81A6
#endif
#ifndef GL_MULTISAMPLE
#define GL_MULTISAMPLE         0x809D
#endif
#ifndef GL_TEXTURE0
#define GL_TEXTURE0            0x84C0
#endif
#ifndef GL_TEXTURE1
#define GL_TEXTURE1            0x84C1
#endif
#ifndef GL_TEXTURE2
#define GL_TEXTURE2            0x84C2
#endif
#ifndef GL_TEXTURE3
#define GL_TEXTURE3            0x84C3
#endif
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE       0x812F
#endif
#ifndef GL_LINEAR_MIPMAP_LINEAR
#define GL_LINEAR_MIPMAP_LINEAR 0x2703
#endif

typedef std::ptrdiff_t GLsizeiptrOK;

namespace okay {
namespace gl_render {


// ---- Loaded GL entry points (resolved via the host GetProcAddress) -------------
// Every call goes through these, so the engine library has NO link-time GL
// dependency; headless tests never touch GL. The table and its loader are the one shared OpenGL loader
// (okay/Render/GLFunctions.hpp), also used by the 2D painter and OkayUI's OpenGL backend; the RHI's OpenGL
// device (RHI/GLDevice.cpp) shares this instance.
struct GL : glfn::Functions {
    bool ok = false;   // LoadGL found every entry point the renderer needs
};
extern GL g;   // resolved entry points (defined in GLRendererShaders.cpp)


extern const char* kSkinGlsl;
extern const char* kVert;
extern const char* kFrag;
extern const char* kDepthVert;
extern const char* kDepthFrag;
extern const char* kQuadVert;   // = rhi::kFullscreenVertGlsl
extern const char* kBlurFrag;   // = rhi::kGaussianBlurGlsl
extern const char* kSsaoDepthVert;
extern const char* kSsaoDepthFrag;
extern const char* kSsaoFrag;
extern const char* kMulFrag;
extern const char* kSkyFrag;
extern const char* kDownFrag;
extern const char* kUberFrag;
extern const char* kEdgeSmoothFrag;
extern const char* kDofFrag;
extern const char* kDofCopyFrag;
extern const char* kDofBlurFrag;
extern int g_skinBones;   // joints the skinning shaders take (set when the first shader is compiled)
GLuint compile(GLenum type, const char* src);
GLuint buildQuadProgram(const char* fragSrc);
bool makeColorTarget(unsigned int& fbo, unsigned int& tex, int w, int h, bool hdr);
std::uint64_t MeshKey(const SkinnedMesh* skin);   // defined with the mesh cache (GLRendererResources.cpp)
// The same GL calls, counted into the frame's render statistics (Debug/RenderStats.hpp: buffer uploads and bytes,
// program switches, draw calls with their triangles). Defined in GLRendererResources.cpp.
void CountedBufferData(GLenum target, GLsizeiptrOK bytes, const void* data, GLenum usage);
void CountedUseProgram(GLuint program);
void CountedDrawArrays(GLenum mode, GLint first, GLsizei count);
void CountedDrawElements(GLenum mode, GLsizei count, GLenum type, const void* offset);
int GpuTextureCategory();
// A picture's import settings (Filter, Wrap, Mipmaps, anisotropy) on the texture bound to GL_TEXTURE_2D. GLRendererResources.cpp.
void ApplyTextureSampling(const TextureSampling& ts);
// The current context's extension names (GL 3.0+ one by one, GL 2.1 from the one string). GLRendererResources.cpp.
std::vector<std::string> ContextExtensions();
// Desktop GL `major`.`minor` or newer, or (when given) every named extension. A loaded entry point is not proof of
// support (GLX hands out any name), so optional features ask this too. Needs LoadGL; false on OpenGL ES.
bool ContextHas(int major, int minor, const char* ext1 = nullptr, const char* ext2 = nullptr);
const float kSsaoFar = 150.0f;   // linear-depth range; AO fades out beyond this

} // namespace gl_render
} // namespace okay
