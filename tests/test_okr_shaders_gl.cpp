// OkayRenderer's GLSL on a real driver: Mesa (llvmpipe) on a private Xvfb display (tests/run_under_xvfb.sh).
// Every engine program (assets/shaders/okr), alone and with every surface it hosts, is compiled and linked twice,
// the way bgfx would hand it to the driver: with `#version 430` in front (bgfx's OpenGL renderer) and with
// `#version 300 es` (its OpenGL ES / WebGL 2 renderer; a 4.3 core context takes ES 3.0 shaders through
// ARB_ES3_compatibility). Then three programs are drawn and their pixels read back: the clear program, a program
// that uses a uniform array in a loop, a mat4 and a clamped index, and the lit program with one directional light.
// Exit 77 (skipped) without a display or a GL 4.3 core context.
#include "test_framework.hpp"
#include "okr_engine_programs.hpp"
#include "okay/Platform/Platform.hpp"
#include "okay/Render/OkayShader.hpp"
#include "okay/Render/RHI/PostChain.hpp"

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace okay;
using namespace okay::platform;

namespace {

// The GL 4.3 entry points used here (the OpenGL 4.3 core specification's names and values).
using GLenum = unsigned int; using GLuint = unsigned int; using GLint = int; using GLsizei = int; using GLchar = char;
using GLfloat = float; using GLboolean = unsigned char; using GLsizeiptr = std::ptrdiff_t; using GLbitfield = unsigned int;
constexpr GLenum GL_VERTEX_SHADER = 0x8B31, GL_FRAGMENT_SHADER = 0x8B30, GL_COMPILE_STATUS = 0x8B81, GL_LINK_STATUS = 0x8B82,
                 GL_ARRAY_BUFFER = 0x8892, GL_STATIC_DRAW = 0x88E4, GL_FLOAT = 0x1406, GL_TRIANGLES = 0x0004,
                 GL_COLOR_BUFFER_BIT = 0x4000, GL_RGBA = 0x1908, GL_UNSIGNED_BYTE = 0x1401, GL_VERSION = 0x1F02,
                 GL_DEPTH_BUFFER_BIT = 0x0100;
struct Gl {
    GLuint (*CreateShader)(GLenum);
    void (*ShaderSource)(GLuint, GLsizei, const GLchar* const*, const GLint*);
    void (*CompileShader)(GLuint);
    void (*GetShaderiv)(GLuint, GLenum, GLint*);
    void (*GetShaderInfoLog)(GLuint, GLsizei, GLsizei*, GLchar*);
    GLuint (*CreateProgram)();
    void (*AttachShader)(GLuint, GLuint);
    void (*LinkProgram)(GLuint);
    void (*GetProgramiv)(GLuint, GLenum, GLint*);
    void (*GetProgramInfoLog)(GLuint, GLsizei, GLsizei*, GLchar*);
    void (*DeleteShader)(GLuint);
    void (*DeleteProgram)(GLuint);
    void (*BindFragDataLocation)(GLuint, GLuint, const GLchar*);
    const unsigned char* (*GetString)(GLenum);
    void (*GenVertexArrays)(GLsizei, GLuint*);
    void (*BindVertexArray)(GLuint);
    void (*GenBuffers)(GLsizei, GLuint*);
    void (*BindBuffer)(GLenum, GLuint);
    void (*BufferData)(GLenum, GLsizeiptr, const void*, GLenum);
    void (*VertexAttribPointer)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void*);
    void (*EnableVertexAttribArray)(GLuint);
    void (*VertexAttrib4f)(GLuint, GLfloat, GLfloat, GLfloat, GLfloat);
    GLint (*GetAttribLocation)(GLuint, const GLchar*);
    void (*UseProgram)(GLuint);
    GLint (*GetUniformLocation)(GLuint, const GLchar*);
    void (*Uniform4fv)(GLint, GLsizei, const GLfloat*);
    void (*Uniform1i)(GLint, GLint);
    void (*UniformMatrix4fv)(GLint, GLsizei, GLboolean, const GLfloat*);
    void (*Viewport)(GLint, GLint, GLsizei, GLsizei);
    void (*ClearColor)(GLfloat, GLfloat, GLfloat, GLfloat);
    void (*Clear)(GLbitfield);
    void (*DrawArrays)(GLenum, GLint, GLsizei);
    void (*ReadPixels)(GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void*);
    void (*Finish)();
} gl;

platform::Backend* g_backend = nullptr;
template <class F> bool Load(F& f, const char* name) {
    f = reinterpret_cast<F>(g_backend->GLProcAddress(name));
    return f != nullptr;
}

std::string ReadFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    std::stringstream ss; ss << f.rdbuf();
    return ss.str();
}

std::string g_log;
GLuint CompileStage(GLenum type, const std::string& text) {
    const GLuint s = gl.CreateShader(type);
    const char* src = text.c_str();
    gl.ShaderSource(s, 1, &src, nullptr);
    gl.CompileShader(s);
    GLint ok = 0;
    gl.GetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048] = {0};
        gl.GetShaderInfoLog(s, sizeof log, nullptr, log);
        g_log = log;
        gl.DeleteShader(s);
        return 0;
    }
    return s;
}
// Link a program from a compiled .okayshader program, with `version` in front of each stage (what bgfx does).
GLuint Link(const oshader::CompiledProgram& p, const std::string& version, const std::string& what) {
    const GLuint vs = CompileStage(GL_VERTEX_SHADER, version + p.vertex.glsl);
    if (!vs) { std::cerr << "  " << what << " vertex (" << version.substr(0, version.size() - 1) << "): " << g_log << "\n"; return 0; }
    const GLuint fs = CompileStage(GL_FRAGMENT_SHADER, version + p.fragment.glsl);
    if (!fs) { std::cerr << "  " << what << " fragment (" << version.substr(0, version.size() - 1) << "): " << g_log << "\n"; gl.DeleteShader(vs); return 0; }
    const GLuint prog = gl.CreateProgram();
    gl.AttachShader(prog, vs);
    gl.AttachShader(prog, fs);
    if (version.find("es") == std::string::npos) gl.BindFragDataLocation(prog, 0, "bgfx_FragColor");   // as bgfx's ProgramGL::init
    gl.LinkProgram(prog);
    gl.DeleteShader(vs);
    gl.DeleteShader(fs);
    GLint ok = 0;
    gl.GetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048] = {0};
        gl.GetProgramInfoLog(prog, sizeof log, nullptr, log);
        std::cerr << "  " << what << " link: " << log << "\n";
        gl.DeleteProgram(prog);
        return 0;
    }
    return prog;
}

constexpr int kSize = 64;
// Draw two triangles covering the target with `prog`; a_position (vec2 or vec3, z = 0) from the quad; returns the
// centre pixel (RGBA).
std::uint32_t DrawQuad(GLuint prog, int posComps) {
    static const float quad2[] = {-1, -1, 1, -1, 1, 1, -1, -1, 1, 1, -1, 1};
    static const float quad3[] = {-1, -1, 0, 1, -1, 0, 1, 1, 0, -1, -1, 0, 1, 1, 0, -1, 1, 0};
    GLuint vao = 0, vbo = 0;
    gl.GenVertexArrays(1, &vao);
    gl.BindVertexArray(vao);
    gl.GenBuffers(1, &vbo);
    gl.BindBuffer(GL_ARRAY_BUFFER, vbo);
    gl.BufferData(GL_ARRAY_BUFFER, posComps == 2 ? sizeof quad2 : sizeof quad3, posComps == 2 ? (const void*)quad2 : (const void*)quad3, GL_STATIC_DRAW);
    const GLint loc = gl.GetAttribLocation(prog, "a_position");
    if (loc >= 0) {
        gl.VertexAttribPointer((GLuint)loc, posComps, GL_FLOAT, 0, 0, nullptr);
        gl.EnableVertexAttribArray((GLuint)loc);
    }
    gl.Viewport(0, 0, kSize, kSize);
    gl.ClearColor(0, 0, 0, 1);
    gl.Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    gl.UseProgram(prog);
    gl.DrawArrays(GL_TRIANGLES, 0, 6);
    gl.Finish();
    std::uint8_t px[4] = {0, 0, 0, 0};
    gl.ReadPixels(kSize / 2, kSize / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
    return (std::uint32_t)px[0] | ((std::uint32_t)px[1] << 8) | ((std::uint32_t)px[2] << 16) | ((std::uint32_t)px[3] << 24);
}
int Ch(std::uint32_t c, int i) { return (int)((c >> (8 * i)) & 0xFF); }
void Set4(GLuint prog, const char* name, float x, float y, float z, float w) {
    const float v[4] = {x, y, z, w};
    gl.UseProgram(prog);
    gl.Uniform4fv(gl.GetUniformLocation(prog, name), 1, v);
}

} // namespace

int main() {
    RUN_SUITE("okr_shaders_gl");   // dup-allow: the same window start as okayshader_gl, then a 4.3 core context (bgfx's minimum) instead of the default
    if (!std::getenv("DISPLAY")) { std::cout << "SKIP: no $DISPLAY (run through tests/run_under_xvfb.sh)\n"; return 77; }
    if (!IsCompiledIn(BackendKind::Own)) { std::cout << "SKIP: own platform backend not compiled in\n"; return 77; }
    g_backend = Get(BackendKind::Own);
    if (!g_backend || !g_backend->Init(InitFlags{true, false, false})) { std::cout << "SKIP: cannot open the display\n"; return 77; }
    WindowDesc d;
    d.title = "okr shaders gl"; d.width = kSize; d.height = kSize; d.opengl = true;
    auto win = g_backend->MakeWindow(d);
    GLAttributes attrs;
    attrs.major = 4; attrs.minor = 3; attrs.compatibility = false;   // bgfx's OpenGL renderer: 4.3 core at least
    if (!win || !win->CreateGLContext(attrs) || !win->MakeCurrent()) { std::cout << "SKIP: no GL 4.3 core context\n"; return 77; }
    bool all = true;
    all &= Load(gl.CreateShader, "glCreateShader") && Load(gl.ShaderSource, "glShaderSource") && Load(gl.CompileShader, "glCompileShader");
    all &= Load(gl.GetShaderiv, "glGetShaderiv") && Load(gl.GetShaderInfoLog, "glGetShaderInfoLog") && Load(gl.CreateProgram, "glCreateProgram");
    all &= Load(gl.AttachShader, "glAttachShader") && Load(gl.LinkProgram, "glLinkProgram") && Load(gl.GetProgramiv, "glGetProgramiv");
    all &= Load(gl.GetProgramInfoLog, "glGetProgramInfoLog") && Load(gl.DeleteShader, "glDeleteShader") && Load(gl.DeleteProgram, "glDeleteProgram");
    all &= Load(gl.BindFragDataLocation, "glBindFragDataLocation") && Load(gl.GetString, "glGetString");
    all &= Load(gl.GenVertexArrays, "glGenVertexArrays") && Load(gl.BindVertexArray, "glBindVertexArray") && Load(gl.GenBuffers, "glGenBuffers");
    all &= Load(gl.BindBuffer, "glBindBuffer") && Load(gl.BufferData, "glBufferData") && Load(gl.VertexAttribPointer, "glVertexAttribPointer");
    all &= Load(gl.EnableVertexAttribArray, "glEnableVertexAttribArray") && Load(gl.VertexAttrib4f, "glVertexAttrib4f");
    all &= Load(gl.GetAttribLocation, "glGetAttribLocation") && Load(gl.UseProgram, "glUseProgram") && Load(gl.GetUniformLocation, "glGetUniformLocation");
    all &= Load(gl.Uniform1i, "glUniform1i");
    all &= Load(gl.Uniform4fv, "glUniform4fv") && Load(gl.UniformMatrix4fv, "glUniformMatrix4fv") && Load(gl.Viewport, "glViewport");
    all &= Load(gl.ClearColor, "glClearColor") && Load(gl.Clear, "glClear") && Load(gl.DrawArrays, "glDrawArrays");
    all &= Load(gl.ReadPixels, "glReadPixels") && Load(gl.Finish, "glFinish");
    if (!all) { std::cout << "SKIP: GL entry points missing\n"; return 77; }
    std::cout << "  GL_VERSION " << (const char*)gl.GetString(GL_VERSION) << "\n";

    const std::string dir = std::string(OKAY_SOURCE_DIR) + "/assets/shaders/okr/";
    auto compile = [&](const std::string& name, const std::string& surface, std::vector<std::pair<std::string, float>> defs) {
        oshader::ProgramOptions o;
        o.surface = surface;
        o.defines = std::move(defs);
        o.spirv = false;
        return oshader::CompileProgram(ReadFile(dir + name + ".okayshader"), o);
    };
    struct Case { std::string what; oshader::CompiledProgram p; };
    std::vector<Case> cases;
    for (const std::string& n : okrtest::EnginePrograms()) cases.push_back({n, compile(n, "", {})});
    cases.push_back({"lit skinned", compile("lit", "", {{"SKINNED", 1.0f}})});
    for (const char* e : {"lava", "rim_glow", "dissolve"})
        cases.push_back({std::string("lit + ") + e, compile("lit", ReadFile(std::string(OKAY_SOURCE_DIR) + "/examples/shaders/" + e + ".okayshader"), {})});
    cases.push_back({"lit + terrain", compile("lit", ReadFile(dir + "terrain.okayshader"), {})});
    cases.push_back({"lit + water", compile("lit", ReadFile(dir + "water.okayshader"), {{"SKINNED", 1.0f}})});
    for (const rhi::PostSource& ps : rhi::PostSources()) cases.push_back({std::string("post + ") + ps.name, compile("post", ps.text, {})});

    TEST_STEP("compile and link every program, GLSL 4.30 and ESSL 3.00");
    int linked = 0;
    for (const Case& c : cases) {
        CHECK(c.p.ok);
        if (!c.p.ok) { std::cerr << "  " << c.what << ": " << c.p.FirstError() << "\n"; continue; }
        for (const char* v : {"#version 430\n", "#version 300 es\n"}) {
            const GLuint prog = Link(c.p, v, c.what);
            CHECK(prog != 0);
            if (prog) { ++linked; gl.DeleteProgram(prog); }
        }
    }
    std::cout << "  " << linked << " programs linked on Mesa\n";

    TEST_STEP("draw: clear");
    {
        const oshader::CompiledProgram p = compile("clear", "", {});
        const GLuint prog = Link(p, "#version 430\n", "clear");
        CHECK(prog != 0);
        if (prog) {
            Set4(prog, "u_clearColor", 0.25f, 0.5f, 0.75f, 1.0f);
            const std::uint32_t c = DrawQuad(prog, 2);
            CHECK(std::abs(Ch(c, 0) - 64) <= 1 && std::abs(Ch(c, 1) - 128) <= 1 && std::abs(Ch(c, 2) - 191) <= 1);
            gl.DeleteProgram(prog);
        }
    }

    TEST_STEP("draw: arrays, loops, mat4, clamped index");
    {
        const std::string src =
            "program;\nattribute vec2 a_position;\nvarying vec2 v_p;\n"
            "uniform vec4 u_vals[4];\nuniform mat4 u_m;\nuniform vec4 u_pick;\n"
            "vertex { v_p = a_position; clip = vec4(a_position, 0.0, 1.0); }\n"
            "fragment {\n"
            "  vec4 s = vec4(0.0);\n"
            "  for i in 0..4 { s += u_vals[i] * (i + 1.0); }\n"   // 1 a + 2 b + 3 c + 4 d
            "  vec4 t = u_m * vec4(0.1, 0.2, 0.0, 1.0);\n"
            "  color = vec4(s.x, t.y, u_vals[u_pick.x].z, 1.0);\n"   // u_pick.x = 7.9: clamped to 3
            "}\n";
        const oshader::CompiledProgram p = oshader::CompileProgram(src);
        CHECK(p.ok);
        const GLuint prog = p.ok ? Link(p, "#version 430\n", "arrays") : 0;
        CHECK(prog != 0);
        if (prog) {
            const float vals[16] = {0.05f, 0, 0, 0, 0.05f, 0, 0, 0, 0.05f, 0, 0, 0, 0.05f, 0, 0.6f, 0};
            gl.UseProgram(prog);
            gl.Uniform4fv(gl.GetUniformLocation(prog, "u_vals"), 4, vals);
            // Column-major (as bgfx uploads): column 3 is the translation; y' = y * 2 + 0.1 = 0.5.
            const float m[16] = {1, 0, 0, 0, 0, 2, 0, 0, 0, 0, 1, 0, 0, 0.1f, 0, 1};
            gl.UniformMatrix4fv(gl.GetUniformLocation(prog, "u_m"), 1, 0, m);
            Set4(prog, "u_pick", 7.9f, 0, 0, 0);
            const std::uint32_t c = DrawQuad(prog, 2);
            // r = 0.05 * (1 + 2 + 3 + 4) = 0.5; g = 0.5; b = u_vals[3].z = 0.6.
            CHECK(std::abs(Ch(c, 0) - 128) <= 1 && std::abs(Ch(c, 1) - 128) <= 1 && std::abs(Ch(c, 2) - 153) <= 1);
            gl.DeleteProgram(prog);
        }
    }

    TEST_STEP("draw: lit, one directional light");
    {
        const oshader::CompiledProgram p = compile("lit", "", {});
        const GLuint prog = Link(p, "#version 430\n", "lit");
        CHECK(prog != 0);
        if (prog) {
            gl.UseProgram(prog);
            // Every sampler on a unit of its own: OpenGL refuses a draw where samplers of different types (lit's 2D pictures
            // and its environment / reflection probe cubes) share a unit, and all of them start on unit 0.
            for (std::size_t i = 0; i < p.textures.size(); ++i)
                gl.Uniform1i(gl.GetUniformLocation(prog, ("s_" + p.textures[i].name).c_str()), (GLint)i);
            const float id[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
            gl.UniformMatrix4fv(gl.GetUniformLocation(prog, "u_object"), 1, 0, id);
            gl.UniformMatrix4fv(gl.GetUniformLocation(prog, "u_viewProjection"), 1, 0, id);
            Set4(prog, "okp_baseColor", 0.5f, 0.25f, 1.0f, 0.0f);
            Set4(prog, "okp_tiling", 1, 1, 0, 0);
            Set4(prog, "okp_opacity", 1, 0, 0, 0);
            Set4(prog, "okp_glossExponent", 32, 0, 0, 0);
            Set4(prog, "u_eye", 0, 0, 5, 0);
            Set4(prog, "u_lightCount", 1, 0, 0, 0);
            const float lp[4] = {0, 0, 0, 0}, ld[4] = {0, 0, -1, 10}, lc[4] = {1, 1, 1, 0};   // a white sun shining down -z
            gl.Uniform4fv(gl.GetUniformLocation(prog, "u_lightPos"), 1, lp);
            gl.Uniform4fv(gl.GetUniformLocation(prog, "u_lightDir"), 1, ld);
            gl.Uniform4fv(gl.GetUniformLocation(prog, "u_lightColor"), 1, lc);
            const GLint nrm = gl.GetAttribLocation(prog, "a_normal"), col = gl.GetAttribLocation(prog, "a_color0");
            if (nrm >= 0) gl.VertexAttrib4f((GLuint)nrm, 0, 0, 1, 0);
            if (col >= 0) gl.VertexAttrib4f((GLuint)col, 1, 1, 1, 1);
            const std::uint32_t c = DrawQuad(prog, 3);
            // N.L = 1, no ambient, no highlight, not filmic: colour = base exactly.
            CHECK(std::abs(Ch(c, 0) - 128) <= 1 && std::abs(Ch(c, 1) - 64) <= 1 && std::abs(Ch(c, 2) - 255) <= 1);
            // The same light from 60 degrees off: N.L = 0.5.
            const float ld2[4] = {0.0f, 0.8660254f, -0.5f, 10};
            gl.Uniform4fv(gl.GetUniformLocation(prog, "u_lightDir"), 1, ld2);
            const std::uint32_t c2 = DrawQuad(prog, 3);
            CHECK(std::abs(Ch(c2, 0) - 64) <= 1 && std::abs(Ch(c2, 1) - 32) <= 1 && std::abs(Ch(c2, 2) - 128) <= 1);
            gl.DeleteProgram(prog);
        }
    }
    TEST_MAIN_RESULT();
}
