// Round 34: <GL/gl.h>, the OpenGL 1.1 types and enumerants (from the OpenGL 1.1 specification;
// okay-cc reads the header it shares with okay-ms, g++ the system's). The functions are only
// named, not called: there is no GL context here, and a pointer to one is not taken, so the
// program needs no libGL.
#include <GL/gl.h>
#include <cstdio>

typedef void (*ClearFn)(GLbitfield);
typedef decltype(&glClear) DeclaredClear;  // glClear is declared with the 1.1 signature

int main() {
    std::printf("%x %x %x %x %x\n", GL_TEXTURE_2D, GL_RGBA, GL_UNSIGNED_BYTE, GL_COLOR_BUFFER_BIT, GL_TRIANGLES);
    std::printf("%x %x %x %x\n", GL_LINEAR_MIPMAP_LINEAR, GL_TEXTURE_WRAP_T, GL_VERSION, GL_DEPTH_COMPONENT);
    std::printf("%d %d %d %d %d\n", (int)sizeof(GLenum), (int)sizeof(GLboolean), (int)sizeof(GLclampd),
                (int)sizeof(GLubyte), (int)sizeof(GLsizei));
    GLboolean t = GL_TRUE;
    return sizeof(DeclaredClear) == sizeof(ClearFn) && t == GL_TRUE ? 0 : 1;
}
