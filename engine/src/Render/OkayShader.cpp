// OkayShader: lexer, parser, type checker, GLSL / HLSL / MSL emitters, CPU register program,
// material property text and the shader file cache. See okay/Render/OkayShader.hpp and
// docs/rendering/shaders.md.
//
// Written by us from the GLSL 1.20 / GLSL ES 3.00 and HLSL Shader Model 4 language
// references, Apple's Metal Shading Language Specification (the MSL emitter) and general compiler techniques (hand-written lexer, recursive descent with
// one function per precedence level, a separate checking pass over a node pool, tree-walking
// emitters, a linear register code with forward jumps and counted loops). No code taken from
// any other shading language, compiler or engine.
#include "okay/Render/OkayShader.hpp"
#include "okay/Debug/RenderStats.hpp"   // TimedShaderBuild: shader build count and time (tools/render_bench)
#include "okay/Render/Spirv.hpp"
#include "okay/Core/Log.hpp"
#include "okay/Debug/DebugUtil.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unordered_map>

namespace okay {
namespace oshader {

const char* TypeName(Type t) {
    switch (t) {
        case Type::Void: return "void";
        case Type::Bool: return "bool";
        case Type::Float: return "float";
        case Type::Vec2: return "vec2";
        case Type::Vec3: return "vec3";
        case Type::Vec4: return "vec4";
        case Type::Texture: return "texture";
        case Type::Mat4: return "mat4";
    }
    return "?";
}
int Width(Type t) {
    switch (t) {
        case Type::Bool: case Type::Float: return 1;
        case Type::Vec2: return 2;
        case Type::Vec3: return 3;
        case Type::Vec4: return 4;
        case Type::Mat4: return 16;
        default: return 0;
    }
}
static bool IsNumeric(Type t) { return t == Type::Float || t == Type::Vec2 || t == Type::Vec3 || t == Type::Vec4; }
static Type VecOf(int n) { return n == 1 ? Type::Float : n == 2 ? Type::Vec2 : n == 3 ? Type::Vec3 : n == 4 ? Type::Vec4 : Type::Void; }

std::string Diagnostic::ToString(const std::string& file) const {
    std::string s;
    if (!where.empty()) s = (file.empty() ? where : file + " (" + where + ")") + ":";
    else if (!file.empty()) s = file + ":";
    s += std::to_string(line) + ":" + std::to_string(col) + ": error: " + message;
    return s;
}
std::string Compiled::FirstError(const std::string& file) const {
    return errors.empty() ? std::string() : errors[0].ToString(file);
}

namespace {

// ---- limits (keep hostile input cheap) -----------------------------------------------
constexpr std::size_t kMaxSource = 1u << 20;   // 1 MB of text
constexpr int kMaxDepth = 96;                  // nested expressions / statements
constexpr int kMaxLoopCount = 64;              // iterations of one loop
constexpr long kMaxLoopProduct = 4096;         // iterations of nested loops together
constexpr int kMaxRegs = 1024;                 // CPU register file (floats), values + temporaries
constexpr int kMaxConsts = 1024;
constexpr int kMaxErrors = 16;

// =====================================================================================
// Lexer
// =====================================================================================
enum class Tk : std::uint8_t { End, Ident, Number, String, Punct };
struct Token {
    Tk kind = Tk::End;
    std::string text;   // identifier / string value / punctuation
    double num = 0.0;
    int line = 1, col = 1;
};

struct Fail {};   // thrown inside the parser on the first syntax error (caught in Compile)

class Lexer {
public:
    explicit Lexer(const std::string& s) : m_s(s) {}
    bool Run(std::vector<Token>& out, Diagnostic& err) {
        for (;;) {
            SkipSpace();
            if (m_failed) { err = m_err; return false; }
            Token t; t.line = m_line; t.col = m_col;
            if (m_i >= m_s.size()) { t.kind = Tk::End; out.push_back(t); return true; }
            const unsigned char c = (unsigned char)m_s[m_i];
            if (std::isalpha(c) || c == '_') {
                std::size_t b = m_i;
                while (m_i < m_s.size() && (std::isalnum((unsigned char)m_s[m_i]) || m_s[m_i] == '_')) Adv();
                t.kind = Tk::Ident; t.text = m_s.substr(b, m_i - b);
                if (t.text.size() > 64) { err = {t.line, t.col, "name is too long (at most 64 characters)"}; return false; }
            } else if (std::isdigit(c) || (c == '.' && m_i + 1 < m_s.size() && std::isdigit((unsigned char)m_s[m_i + 1]))) {
                std::size_t b = m_i;
                while (m_i < m_s.size() && std::isdigit((unsigned char)m_s[m_i])) Adv();
                if (m_i < m_s.size() && m_s[m_i] == '.' && !(m_i + 1 < m_s.size() && m_s[m_i + 1] == '.')) {
                    Adv();
                    while (m_i < m_s.size() && std::isdigit((unsigned char)m_s[m_i])) Adv();
                }
                if (m_i < m_s.size() && (m_s[m_i] == 'e' || m_s[m_i] == 'E')) {
                    std::size_t save = m_i; int sl = m_line, sc = m_col;
                    Adv();
                    if (m_i < m_s.size() && (m_s[m_i] == '+' || m_s[m_i] == '-')) Adv();
                    if (m_i < m_s.size() && std::isdigit((unsigned char)m_s[m_i])) {
                        while (m_i < m_s.size() && std::isdigit((unsigned char)m_s[m_i])) Adv();
                    } else { m_i = save; m_line = sl; m_col = sc; }
                }
                const std::string txt = m_s.substr(b, m_i - b);
                if (txt.size() > 40) { err = {t.line, t.col, "number is too long"}; return false; }
                const double v = std::strtod(txt.c_str(), nullptr);
                if (!std::isfinite(v) || v > 3.0e38) { err = {t.line, t.col, "number '" + txt + "' is out of range"}; return false; }
                t.kind = Tk::Number; t.num = v; t.text = txt;
            } else if (c == '"') {
                Adv();
                std::string v;
                for (;;) {
                    if (m_i >= m_s.size() || m_s[m_i] == '\n') { err = {t.line, t.col, "string is never closed"}; return false; }
                    char ch = m_s[m_i];
                    if (ch == '"') { Adv(); break; }
                    if (ch == '\\' && m_i + 1 < m_s.size()) { Adv(); ch = m_s[m_i]; }
                    v += ch; Adv();
                    if (v.size() > 1024) { err = {t.line, t.col, "string is too long"}; return false; }
                }
                t.kind = Tk::String; t.text = v;
            } else {
                static const char* two[] = {"..", "==", "!=", "<=", ">=", "&&", "||", "+=", "-=", "*=", "/="};
                bool got = false;
                if (m_i + 1 < m_s.size())
                    for (const char* p : two)
                        if (m_s[m_i] == p[0] && m_s[m_i + 1] == p[1]) { t.text = p; Adv(); Adv(); got = true; break; }
                if (!got) {
                    if (!std::strchr("(){};.,=+-*/<>!?:[]", (char)c) || c == 0) {
                        char buf[32];
                        if (c >= 32 && c < 127) std::snprintf(buf, sizeof buf, "'%c'", (char)c);
                        else std::snprintf(buf, sizeof buf, "byte 0x%02X", (unsigned)c);
                        err = {t.line, t.col, std::string("unexpected character ") + buf};
                        return false;
                    }
                    t.text = std::string(1, (char)c); Adv();
                }
                t.kind = Tk::Punct;
            }
            out.push_back(std::move(t));
            if (out.size() > 200000) { err = {m_line, m_col, "source has too many tokens"}; return false; }
        }
    }
private:
    void Adv() {
        if (m_s[m_i] == '\n') { ++m_line; m_col = 1; } else ++m_col;
        ++m_i;
    }
    void SkipSpace() {
        for (;;) {
            while (m_i < m_s.size() && (m_s[m_i] == ' ' || m_s[m_i] == '\t' || m_s[m_i] == '\n' || m_s[m_i] == '\r')) Adv();
            if (m_i + 1 < m_s.size() && m_s[m_i] == '/' && m_s[m_i + 1] == '/') {
                while (m_i < m_s.size() && m_s[m_i] != '\n') Adv();
                continue;
            }
            if (m_i + 1 < m_s.size() && m_s[m_i] == '/' && m_s[m_i + 1] == '*') {
                const int l = m_line, c = m_col;
                Adv(); Adv();
                for (;;) {
                    if (m_i + 1 >= m_s.size()) { m_failed = true; m_err = {l, c, "comment is never closed"}; return; }
                    if (m_s[m_i] == '*' && m_s[m_i + 1] == '/') { Adv(); Adv(); break; }
                    Adv();
                }
                continue;
            }
            return;
        }
    }
    const std::string& m_s;
    std::size_t m_i = 0;
    int m_line = 1, m_col = 1;
    bool m_failed = false;
    Diagnostic m_err;
};

// =====================================================================================
// Syntax tree (node pools: no deep destructor recursion)
// =====================================================================================
// Program-only kinds (CompileProgram): Attribute (vertex input), Varying, Uniform (an engine value, maybe an array),
// StageIn (fragcoord), StageOut (clip, color), Define (a read-only float with a fixed value).
// Compute programs: Buffer (vec4 elements; index = its place among the buffers, `access` its access), Indirect (draw
// commands), ComputeIn (globalId).
enum class SymKind : std::uint8_t { Input, Output, Property, Texture, Local, LoopVar, Attribute, Varying, Uniform, StageIn, StageOut, Define,
                                    Buffer, Indirect, ComputeIn };
struct Symbol {
    std::string name;
    SymKind kind = SymKind::Local;
    Type type = Type::Float;
    int index = 0;      // input/output id, property / texture index, local id; StageOut: 0 clip, 1 color
    int slot = -1;      // CPU register
    int depth = 0;      // scope depth (locals)
    int arrayLen = 0;   // Uniform: array length (0: one value)
    int lo = 0, hi = 0; // LoopVar: the values it takes (lo .. hi - 1)
    float value = 0.0f; // Define
    bool predefined = false;   // Uniform: one of bgfx's own
    bool fromSurface = false;  // declared by a surface spliced into a program
    std::uint8_t access = 0;   // Buffer: 0 read, 1 write, 2 readwrite (ProgramBuffer::Access)
};

// Fixed inputs and outputs, in CPU slot order.
struct Fixed { const char* name; Type type; const char* glsl; };
const Fixed kInputs[] = {
    {"uv", Type::Vec2, "ok_uv"}, {"position", Type::Vec3, "ok_pos"}, {"view", Type::Vec3, "ok_view"},
    {"vcolor", Type::Vec3, "ok_vcol"}, {"time", Type::Float, "ok_time"},
};
const Fixed kOutputs[] = {
    {"albedo", Type::Vec3, "s.albedo"}, {"emission", Type::Vec3, "s.emission"}, {"alpha", Type::Float, "s.alpha"},
    {"normal", Type::Vec3, "s.normal"}, {"metallic", Type::Float, "s.metallic"}, {"specular", Type::Float, "s.specular"},
    {"shininess", Type::Float, "s.shininess"},
};
constexpr int kInputSlots = 12;    // 2+3+3+3+1
constexpr int kOutputSlots = 13;   // 3+3+1+3+1+1+1
int InputSlot(int i) { static const int s[] = {0, 2, 5, 8, 11}; return s[i]; }
int OutputSlot(int i) { static const int s[] = {12, 15, 18, 19, 22, 23, 24}; return s[i]; }

enum class Bi : std::uint8_t {
    None,
    // one generic argument, same type out
    Sin, Cos, Tan, Asin, Acos, Atan, Exp, Log, Exp2, Log2, Sqrt, Abs, Sign, Floor, Ceil, Fract, Saturate, Radians, Degrees, Normalize,
    // two generic
    Atan2, Pow, Min, Max, Mod, Step, Reflect,
    // three generic
    Clamp, Mix, Smoothstep,
    // to float
    Length, Distance, Dot, Luminance,
    Cross, Noise, Hash, Sample,
    SampleLod,   // programs only: sampleLevel(texture, uv, lod)
    SampleBias,  // programs only, fragment stage: sampleBias(texture, uv, bias), the chosen mip level moved by `bias` levels
    SampleCmp,   // programs only: sampleCompare(compare texture, uv, depth), the hardware depth compare (0..1)
    AddInstance, // compute only: addInstance(indirect, command): one more instance in a draw command, atomically; the old count
};
struct BiInfo { const char* name; Bi id; int args; };
const BiInfo kBuiltins[] = {
    {"sin", Bi::Sin, 1}, {"cos", Bi::Cos, 1}, {"tan", Bi::Tan, 1}, {"asin", Bi::Asin, 1}, {"acos", Bi::Acos, 1},
    {"atan", Bi::Atan, 1}, {"exp", Bi::Exp, 1}, {"log", Bi::Log, 1}, {"exp2", Bi::Exp2, 1}, {"log2", Bi::Log2, 1},
    {"sqrt", Bi::Sqrt, 1}, {"abs", Bi::Abs, 1}, {"sign", Bi::Sign, 1}, {"floor", Bi::Floor, 1}, {"ceil", Bi::Ceil, 1},
    {"fract", Bi::Fract, 1}, {"saturate", Bi::Saturate, 1}, {"radians", Bi::Radians, 1}, {"degrees", Bi::Degrees, 1},
    {"normalize", Bi::Normalize, 1},
    {"atan2", Bi::Atan2, 2}, {"pow", Bi::Pow, 2}, {"min", Bi::Min, 2}, {"max", Bi::Max, 2}, {"mod", Bi::Mod, 2},
    {"step", Bi::Step, 2}, {"reflect", Bi::Reflect, 2},
    {"clamp", Bi::Clamp, 3}, {"mix", Bi::Mix, 3}, {"smoothstep", Bi::Smoothstep, 3},
    {"length", Bi::Length, 1}, {"distance", Bi::Distance, 2}, {"dot", Bi::Dot, 2}, {"luminance", Bi::Luminance, 1},
    {"cross", Bi::Cross, 2}, {"noise", Bi::Noise, 1}, {"hash", Bi::Hash, 1}, {"sample", Bi::Sample, 2},
    {"sampleLevel", Bi::SampleLod, 3}, {"sampleCompare", Bi::SampleCmp, 3}, {"sampleBias", Bi::SampleBias, 3},
};
const BiInfo* FindBuiltin(const std::string& n) {
    for (const BiInfo& b : kBuiltins) if (n == b.name) return &b;
    return nullptr;
}

// Index: element of a uniform array (sym = the array, kids[0] = a Num or a loop-variable Var).
// BufLoad: an element of a compute buffer (sym = the buffer, kids[0] = the float index).
enum class NK : std::uint8_t { Num, Bool, Var, Neg, Not, Bin, Cond, Call, Ctor, Swz, Index, BufLoad };
struct Node {
    NK k = NK::Num;
    Type t = Type::Void;
    int line = 0, col = 0;
    float num = 0.0f;
    int sym = -1;
    std::string op;               // binary operator
    Bi bi = Bi::None;
    int kids[4] = {-1, -1, -1, -1};
    int nk = 0;                   // used kids (ctor may have up to 4)
    std::uint8_t swz[4] = {0, 0, 0, 0};
    int swzN = 0;
    Type promote = Type::Void;    // calls: generic type every numeric argument is widened to
};

// BufStore: buffer[a] = expr (sym = the buffer). DrawCmd: a draw command into an indirect buffer (sym; list = the
// float arguments after the buffer: slot, then counts; op "indexed" or "plain").
enum class SK : std::uint8_t { Decl, Assign, If, For, Block, Discard, BufStore, DrawCmd };
struct Stmt {
    SK k = SK::Block;
    int line = 0, col = 0;
    int sym = -1;
    int expr = -1;
    std::string op;               // assignment operator
    std::uint8_t swz[4] = {0, 0, 0, 0};
    int swzN = 0;
    int a = -1, b = -1;           // if: then / else statement; for: body
    std::vector<int> list;        // block
    int from = 0, to = 0;         // for
};

// =====================================================================================
// Parser + checker (one pass: names are resolved and types checked while parsing)
// =====================================================================================
class Parser {
public:
    Parser(const std::vector<Token>& toks, Compiled& out, bool program = false) : m_t(&toks), m_out(out), m_program(program) {
        if (!program) {
            for (int i = 0; i < 5; ++i) AddSym(kInputs[i].name, SymKind::Input, kInputs[i].type, i);
            for (int i = 0; i < 7; ++i) AddSym(kOutputs[i].name, SymKind::Output, kOutputs[i].type, i);
        }
    }

    std::vector<Node> nodes;
    std::vector<Stmt> stmts;
    std::vector<Symbol> syms;
    int body = -1;                 // the surface block statement
    std::vector<Diagnostic> errs;  // type errors (parsing continues after them)

    void ParseFile() {
        while (Peek().kind != Tk::End) {
            const Token& t = Peek();
            if (IsWord("shader")) {
                Next();
                const Token& s = Expect(Tk::String, "a quoted shader name");
                m_out.name = s.text;
                ExpectP(";", "after the shader name");
            } else if (IsWord("mode")) {
                Next();
                const Token& m = Expect(Tk::Ident, "lit or unlit");
                if (m.text == "unlit") m_out.unlit = true;
                else if (m.text == "lit") m_out.unlit = false;
                else Error(m, "unknown mode '" + m.text + "' (use lit or unlit)");
                ExpectP(";", "after the mode");
            } else if (IsWord("property")) {
                ParseProperty();
            } else if (IsWord("texture")) {
                ParseTexture(kMaxTextures);
            } else if (IsWord("program") && Peek(1).kind == Tk::Punct && Peek(1).text == ";") {
                Error(t, "this file is a program (vertex and fragment stages), not a surface; it is compiled with CompileProgram");
            } else if (IsWord("surface")) {
                if (body >= 0) Error(t, "only one surface block is allowed");
                Next();
                if (!IsP("{")) Error(Peek(), "expected '{' after surface");
                body = ParseBlock();
            } else {
                Error(t, "expected shader, mode, property, texture or surface, found " + Describe(t));
            }
        }
        if (body < 0) Error(Peek(), "the file has no surface block");
    }

    // ---- programs (CompileProgram) ----
    int vbody = -1, fbody = -1;          // the vertex and fragment blocks
    int cbody = -1;                      // a compute program's block
    int localSize[3] = {1, 1, 1};
    std::vector<int> attrSyms, varySyms, uniformSyms;   // declared (uniforms: bgfx's own first, then the file's)
    std::vector<int> bufSyms;            // compute buffers and indirect buffers, in declaration order
    std::vector<int> used[4];            // symbols each stage reads or writes (index 1 vertex, 2 fragment, 3 compute), first use order
    bool writesColor = false, writesClip = false, hasSurface = false, surfaceUnlit = false, surfaceWritesAlpha = false;

    /// The whole program: `surf` is the surface to splice at `surface;` (null: none), `defines` the read-only names.
    void ParseProgramFile(const std::vector<Token>* surf, const std::vector<std::pair<std::string, float>>& defines) {
        // bgfx's own uniforms (bgfx.cpp's predefined list), usable without a declaration.
        static const struct { const char* n; Type t; int len; } kPre[] = {
            {"u_viewRect", Type::Vec4, 0}, {"u_viewTexel", Type::Vec4, 0}, {"u_view", Type::Mat4, 0}, {"u_invView", Type::Mat4, 0},
            {"u_proj", Type::Mat4, 0}, {"u_invProj", Type::Mat4, 0}, {"u_viewProj", Type::Mat4, 0}, {"u_invViewProj", Type::Mat4, 0},
            {"u_model", Type::Mat4, 32}, {"u_modelView", Type::Mat4, 0}, {"u_invModelView", Type::Mat4, 0},
            {"u_modelViewProj", Type::Mat4, 0}, {"u_alphaRef4", Type::Vec4, 0},
        };
        for (const auto& u : kPre) {
            const int sIdx = AddSym(u.n, SymKind::Uniform, u.t, (int)uniformSyms.size());
            syms[(std::size_t)sIdx].arrayLen = u.len;
            syms[(std::size_t)sIdx].predefined = true;
            uniformSyms.push_back(sIdx);
        }
        AddSym("clip", SymKind::StageOut, Type::Vec4, 0);
        AddSym("color", SymKind::StageOut, Type::Vec4, 1);
        AddSym("fragcoord", SymKind::StageIn, Type::Vec4, 0);
        AddSym("globalId", SymKind::ComputeIn, Type::Vec3, 0);
        const Token& at0 = Peek();
        auto define = [&](const std::string& n, float v) {
            bool okName = !n.empty() && n.size() <= 64 && (std::isalpha((unsigned char)n[0]) || n[0] == '_');
            for (char c : n) if (!std::isalnum((unsigned char)c) && c != '_') okName = false;
            if (!okName || IsKeyword(n) || FindBuiltin(n) || Lookup(n) >= 0) Error(at0, "define '" + n + "' is not a free name");
            if (!std::isfinite(v)) Error(at0, "define '" + n + "' is not a finite number");
            const int d = AddSym(n, SymKind::Define, Type::Float, 0);
            syms[(std::size_t)d].value = v;
        };
        for (const auto& d : defines) define(d.first, d.second);
        // The surface's own declarations come first (its properties and textures belong to the program).
        if (surf) {
            hasSurface = true;
            const std::vector<Token>* save = m_t; const std::size_t saveP = m_p;
            m_t = surf; m_p = 0; m_inSurface = true;
            while (Peek().kind != Tk::End) {
                const Token& t = Peek();
                if (IsWord("shader")) { Next(); Expect(Tk::String, "a quoted shader name"); ExpectP(";", "after the shader name"); }
                else if (IsWord("mode")) {
                    Next();
                    const Token& m = Expect(Tk::Ident, "lit or unlit");
                    if (m.text == "unlit") surfaceUnlit = true; else if (m.text != "lit") Error(m, "unknown mode '" + m.text + "' (use lit or unlit)");
                    ExpectP(";", "after the mode");
                } else if (IsWord("property")) ParseProperty();
                else if (IsWord("texture")) ParseTexture(kMaxTextures);
                else if (IsWord("surface")) {
                    if (m_surfBody != SIZE_MAX) Error(t, "only one surface block is allowed");
                    Next();
                    if (!IsP("{")) Error(Peek(), "expected '{' after surface");
                    m_surfBody = m_p;
                    int depth = 0;   // skip the block now; it is parsed where the program says `surface;`
                    do {
                        if (Peek().kind == Tk::End) Error(Peek(), "the surface block is never closed");
                        if (IsP("{")) ++depth; else if (IsP("}")) --depth;
                        Next();
                    } while (depth > 0);
                } else Error(t, "expected shader, mode, property, texture or surface, found " + Describe(t));
            }
            if (m_surfBody == SIZE_MAX) Error(Peek(), "the surface has no surface block");
            m_surf = surf;
            m_t = save; m_p = saveP; m_inSurface = false;
        }
        define("HAS_SURFACE", surf ? 1.0f : 0.0f);
        define("SURFACE_UNLIT", surfaceUnlit ? 1.0f : 0.0f);
        bool sawProgram = false;
        while (Peek().kind != Tk::End) {
            const Token& t = Peek();
            if (IsWord("shader")) {
                Next();
                m_out.name = Expect(Tk::String, "a quoted shader name").text;
                ExpectP(";", "after the shader name");
            } else if (IsWord("program")) {
                Next(); ExpectP(";", "after program");
                if (sawProgram) Error(t, "'program;' is written once");
                sawProgram = true;
            } else if (IsWord("property")) {
                ParseProperty();
            } else if (IsWord("texture")) {
                ParseTexture(kMaxProgramTextures);
            } else if (IsWord("define")) {
                // define NAME = number;  a default; ProgramOptions::defines overrides it.
                Next();
                const Token& n = Expect(Tk::Ident, "a define name");
                ExpectP("=", "after the define name");
                const float v = SignedNumber();
                ExpectP(";", "after the define");
                const int have = Lookup(n.text);
                if (have >= 0 && syms[(std::size_t)have].kind == SymKind::Define) {
                    if (n.text == "HAS_SURFACE" || n.text == "SURFACE_UNLIT") Error(n, "'" + n.text + "' is set by the compiler");
                    bool fromOptions = false;
                    for (const auto& d : defines) if (d.first == n.text) fromOptions = true;
                    if (!fromOptions) Error(n, "define '" + n.text + "' is written twice");
                } else {
                    define(n.text, v);
                }
            } else if (IsWord("attribute")) {
                Next();
                const Token& tw = Expect(Tk::Ident, "an attribute type (float, vec2, vec3 or vec4)");
                const Type ty = TypeFromWord(tw.text);
                if (!IsNumeric(ty)) Error(tw, "an attribute is a float, vec2, vec3 or vec4, not '" + tw.text + "'");
                const Token& n = Expect(Tk::Ident, "an attribute name");
                if (!IsProgramAttributeName(n.text))
                    Error(n, "'" + n.text + "' is not an attribute name (use bgfx's: a_position, a_normal, a_tangent, a_bitangent, a_color0..a_color3, a_indices, a_weight, a_texcoord0..a_texcoord7, or i_data0..i_data15 for per-instance data)");
                if (n.text.compare(0, 6, "i_data") == 0 && ty != Type::Vec4) Error(tw, "per-instance data (" + n.text + ") is a vec4");
                CheckNewName(n);
                ExpectP(";", "after the attribute");
                attrSyms.push_back(AddSym(n.text, SymKind::Attribute, ty, (int)attrSyms.size()));
            } else if (IsWord("varying")) {
                Next();
                const Token& tw = Expect(Tk::Ident, "a varying type (float, vec2, vec3 or vec4)");
                const Type ty = TypeFromWord(tw.text);
                if (!IsNumeric(ty)) Error(tw, "a varying is a float, vec2, vec3 or vec4, not '" + tw.text + "'");
                const Token& n = Expect(Tk::Ident, "a varying name");
                CheckNewName(n);
                if ((int)varySyms.size() >= kMaxVaryings) Error(n, "too many varyings (at most " + std::to_string(kMaxVaryings) + ")");
                ExpectP(";", "after the varying");
                varySyms.push_back(AddSym(n.text, SymKind::Varying, ty, (int)varySyms.size()));
            } else if (IsWord("uniform")) {
                Next();
                const Token& tw = Expect(Tk::Ident, "a uniform type (vec4 or mat4)");
                const Type ty = TypeFromWord(tw.text);
                if (ty != Type::Vec4 && ty != Type::Mat4) Error(tw, "a uniform is a vec4 or a mat4 (bgfx's uniform types), not '" + tw.text + "'");
                const Token& n = Expect(Tk::Ident, "a uniform name");
                CheckNewName(n);
                int len = 0;
                if (IsP("[")) {
                    Next();
                    const Token& nt = Expect(Tk::Number, "the array length");
                    if (nt.num != std::floor(nt.num) || nt.num < 1 || nt.num > 1024) Error(nt, "an array length is a whole number from 1 to 1024");
                    len = (int)nt.num;
                    ExpectP("]", "after the array length");
                }
                ExpectP(";", "after the uniform");
                const int u = AddSym(n.text, SymKind::Uniform, ty, (int)uniformSyms.size());
                syms[(std::size_t)u].arrayLen = len;
                uniformSyms.push_back(u);
            } else if (IsWord("buffer") || IsWord("indirect")) {
                // buffer <name> read|write|readwrite;   indirect <name>;   (compute programs)
                const bool ind = t.text == "indirect";
                Next();
                const Token& n = Expect(Tk::Ident, ind ? "an indirect buffer name" : "a buffer name");
                CheckNewName(n);
                std::uint8_t acc = 1;
                if (!ind) {
                    const Token& a = Expect(Tk::Ident, "read, write or readwrite after the buffer name");
                    if (a.text == "read") acc = 0;
                    else if (a.text == "write") acc = 1;
                    else if (a.text == "readwrite") acc = 2;
                    else Error(a, "a buffer is read, write or readwrite, not '" + a.text + "'");
                }
                ExpectP(";", ind ? "after the indirect buffer" : "after the buffer");
                if ((int)bufSyms.size() >= kMaxProgramTextures)   // with the textures: checked once the stages are known
                    Error(n, "too many buffers (at most " + std::to_string(kMaxProgramTextures) + ")");
                const int b = AddSym(n.text, ind ? SymKind::Indirect : SymKind::Buffer, Type::Vec4, (int)bufSyms.size());
                syms[(std::size_t)b].access = acc;
                bufSyms.push_back(b);
            } else if (IsWord("compute")) {
                if (cbody >= 0) Error(t, "only one compute block is allowed");
                Next();
                ExpectP("(", "after compute (the workgroup size: compute(64) or compute(8, 8, 1))");
                for (int k = 0; k < 3; ++k) {
                    if (k > 0 && !IsP(",")) break;
                    if (k > 0) Next();
                    const Token& nt = Expect(Tk::Number, "a workgroup size");
                    if (nt.num != std::floor(nt.num) || nt.num < 1 || nt.num > 1024) Error(nt, "a workgroup size is a whole number from 1 to 1024");
                    localSize[k] = (int)nt.num;
                }
                ExpectP(")", "after the workgroup size");
                if ((long)localSize[0] * localSize[1] * localSize[2] > 1024) Error(t, "a workgroup has at most 1024 invocations (x * y * z)");
                if (!IsP("{")) Error(Peek(), "expected '{' after compute(...)");
                m_stage = 3;
                cbody = ParseBlock();
                m_stage = 0;
            } else if (IsWord("vertex") || IsWord("fragment")) {
                const bool vert = t.text == "vertex";
                if ((vert ? vbody : fbody) >= 0) Error(t, std::string("only one ") + t.text + " block is allowed");
                Next();
                if (!IsP("{")) Error(Peek(), std::string("expected '{' after ") + t.text);
                m_stage = vert ? 1 : 2;
                const int b = ParseBlock();
                (vert ? vbody : fbody) = b;
                m_stage = 0;
            } else if (IsWord("surface") || IsWord("mode")) {
                Error(t, "'" + t.text + "' belongs in a surface file; a program splices a surface with the statement surface;");
            } else {
                Error(t, "expected shader, program, property, texture, attribute, varying, uniform, buffer, indirect, vertex, fragment or compute, found " + Describe(t));
            }
        }
        if (!sawProgram) Error(at0, "a program file says 'program;' (a file without it is a surface)");
        if (cbody >= 0) {
            if (vbody >= 0 || fbody >= 0) Error(Peek(), "a compute program has no vertex or fragment block");
            if (!attrSyms.empty() || !varySyms.empty()) Error(Peek(), "a compute program has no attributes or varyings");
            return;
        }
        for (int b : bufSyms)   // a vertex / fragment program reads buffers; writing them is a compute program's job
            if (syms[(std::size_t)b].kind == SymKind::Indirect || syms[(std::size_t)b].access != 0)
                Error(Peek(), "a vertex or fragment program only reads buffers ('buffer " + syms[(std::size_t)b].name + " read;'); writing one is a compute program's job");
        if (vbody < 0) Error(Peek(), "the program has no vertex block");
        if (fbody < 0) Error(Peek(), "the program has no fragment block");
        if (!writesClip) Error(Peek(), "the vertex block never writes clip (the clip-space position)");
    }

private:
    const std::vector<Token>* m_t;
    Compiled& m_out;
    std::size_t m_p = 0;
    int m_depth = 0;
    int m_scope = 0;
    long m_loopProduct = 1;
    bool m_program = false;
    int m_stage = 0;                          // programs: 1 inside vertex { }, 2 inside fragment { }, 3 inside compute { }
    bool m_inSurface = false;                 // parsing the spliced surface's text
    const std::vector<Token>* m_surf = nullptr;
    std::size_t m_surfBody = SIZE_MAX;        // where the surface's block starts in m_surf
    bool m_surfSpliced = false;
    int m_dead = 0;                           // > 0: inside a branch a constant condition never takes

    void Use(int sym) {
        if (m_stage <= 0 || m_dead > 0) return;
        std::vector<int>& u = used[m_stage];
        for (int x : u) if (x == sym) return;
        u.push_back(sym);
    }
    void ParseTexture(int maxTextures) {
        Next();
        const Token& n = Expect(Tk::Ident, "a texture name");
        CheckNewName(n);
        if ((int)m_out.textures.size() >= maxTextures) Error(n, "too many textures (at most " + std::to_string(maxTextures) + ")");
        TextureSlot ts; ts.name = n.text;
        if (IsWord("compare")) {   // a depth texture read with the hardware depth compare (sampleCompare), programs only
            if (!m_program) Error(Peek(), "a compare texture is only in programs");
            Next();
            ts.compare = true;
        } else if (IsWord("cube")) {   // a cube texture read with a direction (sample / sampleLevel with a vec3), programs only
            if (!m_program) Error(Peek(), "a cube texture is only in programs");
            Next();
            ts.cube = true;
        } else if (IsP("=")) { Next(); ts.defaultPath = Expect(Tk::String, "a quoted picture path").text; }
        ExpectP(";", "after the texture");
        AddSym(n.text, SymKind::Texture, Type::Texture, (int)m_out.textures.size());
        m_out.textures.push_back(ts);
    }

    // ---- tokens ----
    const Token& Peek(int k = 0) const { std::size_t i = m_p + k; return i < m_t->size() ? (*m_t)[i] : m_t->back(); }
    const Token& Next() { const Token& t = Peek(); if (m_p < m_t->size() - 1) ++m_p; return t; }
    bool IsP(const char* p) const { return Peek().kind == Tk::Punct && Peek().text == p; }
    bool IsWord(const char* w) const { return Peek().kind == Tk::Ident && Peek().text == w; }
    bool IsP2(int k, const char* p) const { return Peek(k).kind == Tk::Punct && Peek(k).text == p; }
    static std::string Describe(const Token& t) {
        switch (t.kind) {
            case Tk::End: return "the end of the file";
            case Tk::Ident: return "'" + t.text + "'";
            case Tk::Number: return "the number " + t.text;
            case Tk::String: return "a string";
            default: return "'" + t.text + "'";
        }
    }
    [[noreturn]] void Error(const Token& t, const std::string& msg) { Error(t.line, t.col, msg); }
    [[noreturn]] void Error(int line, int col, const std::string& msg) {
        errs.insert(errs.begin(), Diagnostic{line, col, msg, m_inSurface ? "surface" : ""});   // a syntax error is reported first
        throw Fail{};
    }
    // A type error: recorded, parsing goes on (more than one can be shown).
    void TypeError(int line, int col, const std::string& msg) {
        if ((int)errs.size() < kMaxErrors) errs.push_back(Diagnostic{line, col, msg, m_inSurface ? "surface" : ""});
    }
    const Token& Expect(Tk k, const char* what) {
        if (Peek().kind != k) Error(Peek(), std::string("expected ") + what + ", found " + Describe(Peek()));
        return Next();
    }
    void ExpectP(const char* p, const char* where) {
        if (!IsP(p)) Error(Peek(), std::string("expected '") + p + "' " + where + ", found " + Describe(Peek()));
        Next();
    }
    struct DepthGuard {
        Parser& p;
        explicit DepthGuard(Parser& pp, const Token& t) : p(pp) {
            if (++p.m_depth > kMaxDepth) p.Error(t, "nesting is too deep (at most " + std::to_string(kMaxDepth) + " levels)");
        }
        ~DepthGuard() { --p.m_depth; }
    };

    // ---- names ----
    int AddSym(const std::string& n, SymKind k, Type t, int index) {
        Symbol s; s.name = n; s.kind = k; s.type = t; s.index = index; s.depth = m_scope; s.fromSurface = m_inSurface;
        syms.push_back(s);
        return (int)syms.size() - 1;
    }
    int Lookup(const std::string& n) const {
        for (int i = (int)syms.size() - 1; i >= 0; --i)
            if (syms[i].name == n && syms[i].depth >= 0) {
                // A spliced surface sees what a surface sees: its own names, the program's locals named like the surface
                // inputs and outputs, and the defines; never the program's other locals, properties, textures, attributes,
                // varyings, uniforms or stage values. The program in turn may reuse a surface property's or texture's name
                // for a local of its own (CheckNewName): each side keeps its names, so any surface fits any program.
                const Symbol& sy = syms[i];
                if (m_inSurface && !sy.fromSurface) {
                    if (sy.kind == SymKind::Define) return i;
                    if (sy.kind != SymKind::Local) return -1;
                    bool io = false;
                    for (const Fixed& f : kInputs) if (sy.name == f.name) io = true;
                    for (const Fixed& f : kOutputs) if (sy.name == f.name) io = true;
                    if (!io) return -1;
                }
                return i;
            }
        return -1;
    }
    static bool IsTypeWord(const std::string& w) {
        return w == "float" || w == "vec2" || w == "vec3" || w == "vec4" || w == "bool" || w == "mat4";
    }
    static bool IsKeyword(const std::string& w) {
        // Only the words a statement or expression can start with; the top-level words
        // (shader, mode, property, texture, surface, color, range) are free as names.
        static const char* k[] = {"if", "else", "for", "in", "discard", "true", "false"};
        for (const char* x : k) if (w == x) return true;
        return IsTypeWord(w);
    }
    void CheckNewName(const Token& n, bool local = false) {
        if (IsKeyword(n.text)) Error(n, "'" + n.text + "' is a keyword and cannot be a name");
        if (FindBuiltin(n.text)) Error(n, "'" + n.text + "' is a built-in function and cannot be a name");
        const int s = Lookup(n.text);
        if (s >= 0 && local && m_program && !m_inSurface && syms[s].fromSurface) return;   // a program local shadows a surface name
        if (s >= 0) {
            const SymKind k = syms[s].kind;
            if (k == SymKind::Input || k == SymKind::Output) Error(n, "'" + n.text + "' is a surface input or output and cannot be declared");
            Error(n, "'" + n.text + "' is already declared");
        }
    }
    static Type TypeFromWord(const std::string& w) {
        if (w == "float") return Type::Float;
        if (w == "vec2") return Type::Vec2;
        if (w == "vec3") return Type::Vec3;
        if (w == "vec4") return Type::Vec4;
        if (w == "bool") return Type::Bool;
        if (w == "mat4") return Type::Mat4;
        return Type::Void;
    }

    // ---- declarations ----
    float SignedNumber() {
        bool neg = false;
        if (IsP("-")) { Next(); neg = true; }
        const Token& n = Expect(Tk::Number, "a number");
        return (float)(neg ? -n.num : n.num);
    }
    void ParseProperty() {
        Next();
        const Token& tw = Expect(Tk::Ident, "a property type (float, vec2, vec3, vec4 or color)");
        Property p;
        if (tw.text == "color") { p.type = Type::Vec3; p.isColor = true; }
        else {
            p.type = TypeFromWord(tw.text);
            if (!IsNumeric(p.type)) Error(tw, "unknown property type '" + tw.text + "' (use float, vec2, vec3, vec4 or color)");
        }
        const Token& n = Expect(Tk::Ident, "a property name");
        CheckNewName(n);
        const int maxProps = m_program ? kMaxProgramProperties : kMaxProperties;
        if ((int)m_out.props.size() >= maxProps)
            Error(n, "too many properties (at most " + std::to_string(maxProps) + ")");
        p.name = n.text;
        ExpectP("=", "after the property name (every property needs a default value)");
        const int w = Width(p.type);
        std::vector<float> vals;
        const Token& at = Peek();
        if (Peek().kind == Tk::Ident && (TypeFromWord(Peek().text) != Type::Void || Peek().text == "color")) Next();
        if (IsP("(")) {
            Next();
            for (;;) {
                vals.push_back(SignedNumber());
                if (vals.size() > 4) Error(at, "too many values in the default");
                if (IsP(",")) { Next(); continue; }
                ExpectP(")", "after the default values");
                break;
            }
        } else vals.push_back(SignedNumber());
        if ((int)vals.size() != w && vals.size() != 1)
            Error(at, std::string(TypeName(p.type)) + " property needs " + std::to_string(w) + " values, got " + std::to_string(vals.size()));
        for (int i = 0; i < w; ++i) p.def[i] = vals.size() == 1 ? vals[0] : vals[(std::size_t)i];
        if (IsWord("range")) {
            Next();
            ExpectP("(", "after range");
            p.minV = SignedNumber();
            ExpectP(",", "between the range limits");
            p.maxV = SignedNumber();
            ExpectP(")", "after the range");
            if (!(p.minV < p.maxV)) Error(n, "range of '" + p.name + "' must go from low to high");
            p.hasRange = true;
        }
        ExpectP(";", "after the property");
        AddSym(p.name, SymKind::Property, p.type, (int)m_out.props.size());
        m_out.props.push_back(p);
    }

    // ---- statements ----
    int NewStmt(SK k, const Token& t) { Stmt s; s.k = k; s.line = t.line; s.col = t.col; stmts.push_back(s); return (int)stmts.size() - 1; }

    int ParseBlock() {
        const Token& open = Peek();
        DepthGuard g(*this, open);
        ExpectP("{", "to open a block");
        const int id = NewStmt(SK::Block, open);
        ++m_scope;
        const std::size_t symMark = syms.size();
        while (!IsP("}")) {
            if (Peek().kind == Tk::End) Error(Peek(), "expected '}' to close the block opened at line " + std::to_string(open.line));
            const int s = ParseStatement();
            stmts[(std::size_t)id].list.push_back(s);
        }
        Next();
        for (std::size_t i = symMark; i < syms.size(); ++i) syms[i].depth = -1;   // out of scope (kept for codegen)
        --m_scope;
        return id;
    }

    int ParseStatement() {
        const Token& t = Peek();
        DepthGuard g(*this, t);
        if (IsP("{")) return ParseBlock();
        if (t.kind == Tk::Ident) {
            if (t.text == "if") return ParseIf();
            if (t.text == "for") return ParseFor();
            if (t.text == "discard") {
                Next();
                ExpectP(";", "after discard");
                if (m_program && m_stage != 2) Error(t, "discard is only in the fragment stage");
                if (m_dead == 0) m_out.usesDiscard = true;
                return NewStmt(SK::Discard, t);
            }
            if (m_program && t.text == "surface" && Peek(1).kind == Tk::Punct && Peek(1).text == ";") {
                Next(); Next();
                if (m_stage != 2) Error(t, "surface; splices a surface into the fragment stage only");
                if (m_inSurface) Error(t, "a surface cannot splice a surface");
                if (m_surfSpliced) Error(t, "surface; is written once");
                m_surfSpliced = true;
                if (!m_surf) return NewStmt(SK::Block, t);   // no surface: nothing
                const std::vector<Token>* save = m_t; const std::size_t saveP = m_p;
                m_t = m_surf; m_p = m_surfBody; m_inSurface = true;
                const int b = ParseBlock();
                m_t = save; m_p = saveP; m_inSurface = false;
                return b;
            }
            if (t.text == "drawIndexedIndirect" || t.text == "drawIndirect") return ParseDrawCmd();
            if (IsTypeWord(t.text)) return ParseDecl();
            return ParseAssign();
        }
        Error(t, "expected a statement, found " + Describe(t));
    }

    // drawIndexedIndirect(buf, slot, indexCount, instanceCount, firstIndex, baseVertex, firstInstance);
    // drawIndirect(buf, slot, vertexCount, instanceCount, firstVertex, firstInstance);   (compute programs)
    int ParseDrawCmd() {
        const Token& t = Next();
        const bool indexed = t.text == "drawIndexedIndirect";
        if (!m_program || m_stage != 3) Error(t, t.text + " is only in a compute program's compute block");
        ExpectP("(", "after the draw command's name");
        const Token& bn = Expect(Tk::Ident, "an indirect buffer");
        const int b = Lookup(bn.text);
        if (b < 0 || syms[(std::size_t)b].kind != SymKind::Indirect) Error(bn, "'" + bn.text + "' is not an indirect buffer (indirect " + bn.text + ";)");
        Use(b);
        const int id = NewStmt(SK::DrawCmd, t);
        stmts[(std::size_t)id].sym = b;
        stmts[(std::size_t)id].op = indexed ? "indexed" : "plain";
        const int want = indexed ? 6 : 5;
        std::vector<int> args;
        while (IsP(",")) {
            Next();
            const int e = ParseExpr();
            if (T(e) != Type::Float && T(e) != Type::Void) TypeError(nodes[(std::size_t)e].line, nodes[(std::size_t)e].col, std::string("the arguments of ") + t.text + " are floats, not " + TypeName(T(e)));
            args.push_back(e);
        }
        ExpectP(")", "after the arguments");
        ExpectP(";", "after the draw command");
        if ((int)args.size() != want)
            Error(t, t.text + " takes the buffer and " + std::to_string(want) + (indexed ? " values (slot, index count, instance count, first index, base vertex, first instance)"
                                                                                        : " values (slot, vertex count, instance count, first vertex, first instance)"));
        stmts[(std::size_t)id].list = args;
        return id;
    }

    int ParseDecl() {
        const Token& tw = Next();
        const Type ty = TypeFromWord(tw.text);
        if (ty == Type::Mat4 && !m_program) Error(tw, "mat4 is only in programs");
        if (ty == Type::Mat4 && !IsP2(1, "=")) Error(tw, "a mat4 variable needs a value (mat4 m = u_view;)");
        const Token& n = Expect(Tk::Ident, "a variable name");
        CheckNewName(n, true);
        int init = -1;
        if (IsP("=")) {
            Next();
            init = ParseExpr();
            const Node& e = nodes[(std::size_t)init];
            if (e.t != ty && e.t != Type::Void)
                TypeError(e.line, e.col, std::string("cannot use ") + TypeName(e.t) + " as " + TypeName(ty) +
                                         (IsNumeric(ty) && e.t == Type::Float ? std::string(" (write ") + TypeName(ty) + "(...))" : std::string()));
        }
        ExpectP(";", "after the declaration");
        const int id = NewStmt(SK::Decl, tw);
        stmts[(std::size_t)id].sym = AddSym(n.text, SymKind::Local, ty, (int)syms.size());
        stmts[(std::size_t)id].expr = init;
        return id;
    }

    bool ParseSwizzle(const Token& s, std::uint8_t out[4], int& n, int width, bool forWrite) {
        const std::string& w = s.text;
        if (w.empty() || w.size() > 4) { Error(s, "invalid swizzle '" + w + "'"); }
        static const char* sets[2] = {"xyzw", "rgba"};
        int set = -1;
        for (int k = 0; k < 2; ++k) if (std::strchr(sets[k], w[0])) set = k;
        if (set < 0) Error(s, "invalid swizzle '" + w + "' (use x y z w or r g b a)");
        n = (int)w.size();
        unsigned used = 0;
        for (int i = 0; i < n; ++i) {
            const char* p = std::strchr(sets[set], w[(std::size_t)i]);
            if (!p || w[(std::size_t)i] == 0) Error(s, "invalid swizzle '" + w + "' (use x y z w or r g b a, not mixed)");
            const int c = (int)(p - sets[set]);
            if (c >= width) Error(s, "swizzle '" + w + "' reads past the end of a " + std::string(TypeName(VecOf(width))));
            if (forWrite && (used & (1u << c))) Error(s, "swizzle '" + w + "' writes a component twice");
            used |= 1u << c;
            out[i] = (std::uint8_t)c;
        }
        return true;
    }

    // buf[i] = vec4;   (a compute buffer opened for write or readwrite)
    int ParseBufStore(const Token& n, int s) {
        const Symbol& sy = syms[(std::size_t)s];
        if (m_stage != 3) Error(n, "buffer '" + n.text + "' is used in the compute block");
        if (sy.access == 0) Error(n, "buffer '" + n.text + "' is read-only (declare it write or readwrite)");
        Use(s);
        ExpectP("[", "after the buffer name (write buf[i] = value;)");
        const int idx = ParseExpr();
        if (T(idx) != Type::Float && T(idx) != Type::Void) TypeError(nodes[(std::size_t)idx].line, nodes[(std::size_t)idx].col, std::string("a buffer index is a float, not ") + TypeName(T(idx)));
        ExpectP("]", "after the buffer index");
        if (!IsP("=")) Error(Peek(), "a buffer element is written with '=' (a whole vec4)");
        Next();
        const int e = ParseExpr();
        if (T(e) != Type::Vec4 && T(e) != Type::Void) TypeError(nodes[(std::size_t)e].line, nodes[(std::size_t)e].col, std::string("a buffer element is a vec4, not ") + TypeName(T(e)));
        ExpectP(";", "after the buffer write");
        const int id = NewStmt(SK::BufStore, n);
        stmts[(std::size_t)id].sym = s;
        stmts[(std::size_t)id].a = idx;
        stmts[(std::size_t)id].expr = e;
        return id;
    }

    int ParseAssign() {
        const Token& n = Next();
        const int s = Lookup(n.text);
        if (s < 0) Error(n, "unknown name '" + n.text + "'");
        const Symbol& sy = syms[(std::size_t)s];
        if (sy.kind == SymKind::Buffer) return ParseBufStore(n, s);
        if (sy.kind == SymKind::Input || sy.kind == SymKind::Property || sy.kind == SymKind::LoopVar || sy.kind == SymKind::Texture ||
            sy.kind == SymKind::Attribute || sy.kind == SymKind::Uniform || sy.kind == SymKind::StageIn || sy.kind == SymKind::Define ||
            sy.kind == SymKind::ComputeIn || sy.kind == SymKind::Indirect)
            Error(n, "'" + n.text + "' is read-only" + (sy.kind == SymKind::Indirect ? " (write it with drawIndexedIndirect or drawIndirect)" : ""));
        if (sy.kind == SymKind::Varying && m_stage != 1) Error(n, "varying '" + n.text + "' is written by the vertex stage and only read here");
        if (sy.kind == SymKind::StageOut && sy.index == 0 && m_stage != 1) Error(n, "clip is written by the vertex stage");
        if (sy.kind == SymKind::StageOut && sy.index == 1 && m_stage != 2) Error(n, "color is written by the fragment stage");
        if (m_inSurface && sy.kind == SymKind::Local) {
            for (const Fixed& f : kInputs) if (n.text == f.name) Error(n, "'" + n.text + "' is read-only");
        }
        if (sy.kind == SymKind::StageOut && m_dead == 0) (sy.index == 0 ? writesClip : writesColor) = true;
        if (m_inSurface && m_dead == 0 && n.text == "alpha") surfaceWritesAlpha = true;
        Use(s);
        const int id = NewStmt(SK::Assign, n);
        Type target = sy.type;
        if (IsP(".")) {
            Next();
            const Token& sw = Expect(Tk::Ident, "a swizzle after '.'");
            if (!IsNumeric(sy.type) || sy.type == Type::Float) Error(sw, "cannot swizzle a " + std::string(TypeName(sy.type)));
            std::uint8_t sz[4]; int sn = 0;
            ParseSwizzle(sw, sz, sn, Width(sy.type), true);
            std::memcpy(stmts[(std::size_t)id].swz, sz, 4);
            stmts[(std::size_t)id].swzN = sn;
            target = VecOf(sn);
        }
        const Token& op = Peek();
        if (!(IsP("=") || IsP("+=") || IsP("-=") || IsP("*=") || IsP("/=")))
            Error(op, "expected '=' after '" + n.text + "', found " + Describe(op));
        if (target == Type::Mat4 && op.text != "=") Error(op, "a mat4 is only assigned with '='");
        Next();
        const int e = ParseExpr();
        const Node& en = nodes[(std::size_t)e];
        if (en.t != Type::Void) {
            bool okT = en.t == target;
            if (op.text != "=" && en.t == Type::Float && IsNumeric(target)) okT = true;   // v *= 2.0
            if (op.text != "=" && target == Type::Bool) okT = false;
            if (!okT) TypeError(en.line, en.col, std::string("cannot ") + (op.text == "=" ? "assign " : "combine ") + TypeName(en.t) +
                                                 (op.text == "=" ? " to " : " with ") + TypeName(target));
        }
        ExpectP(";", "after the assignment");
        Stmt& st = stmts[(std::size_t)id];
        st.sym = s; st.expr = e; st.op = op.text;
        if (sy.kind == SymKind::Output && std::string(kOutputs[sy.index].name) == "alpha") m_out.writesAlpha = true;
        return id;
    }

    int ParseIf() {
        const Token& t = Next();
        ExpectP("(", "after if");
        const int c = ParseExpr();
        const Node& cn = nodes[(std::size_t)c];
        if (cn.t != Type::Bool && cn.t != Type::Void) TypeError(cn.line, cn.col, std::string("condition must be bool, not ") + TypeName(cn.t));
        ExpectP(")", "after the condition");
        double cv = 0.0;
        if (m_program && ConstEval(c, cv)) {
            // A condition made of numbers and defines is decided now: the branch not taken is still checked, but it is
            // not emitted and what it names is not counted as used (so `if (SKINNED > 0.5)` really removes the
            // skinning attributes from a program built without SKINNED).
            const bool take = cv != 0.0;
            if (!take) ++m_dead;
            const int a = ParseStatement();
            if (!take) --m_dead;
            int b = -1;
            if (IsWord("else")) { Next(); if (take) ++m_dead; b = ParseStatement(); if (take) --m_dead; }
            if (take) return a;
            return b >= 0 ? b : NewStmt(SK::Block, t);
        }
        const int id = NewStmt(SK::If, t);
        stmts[(std::size_t)id].expr = c;
        const int a = ParseStatement();
        int b = -1;
        if (IsWord("else")) { Next(); b = ParseStatement(); }
        stmts[(std::size_t)id].a = a; stmts[(std::size_t)id].b = b;
        return id;
    }
    // The value of an expression made only of numbers, true / false and defines (programs). False for anything else.
    bool ConstEval(int n, double& v) const {
        const Node& nd = nodes[(std::size_t)n];
        double a = 0, b = 0, c = 0;
        switch (nd.k) {
            case NK::Num: case NK::Bool: v = nd.num; return true;
            case NK::Var:
                if (syms[(std::size_t)nd.sym].kind != SymKind::Define) return false;
                v = syms[(std::size_t)nd.sym].value; return true;
            case NK::Neg: if (!ConstEval(nd.kids[0], a)) return false; v = -a; return true;
            case NK::Not: if (!ConstEval(nd.kids[0], a)) return false; v = a == 0.0 ? 1.0 : 0.0; return true;
            case NK::Cond:
                if (!ConstEval(nd.kids[0], c) || !ConstEval(nd.kids[1], a) || !ConstEval(nd.kids[2], b)) return false;
                v = c != 0.0 ? a : b; return true;
            case NK::Bin: {
                if (nd.t != Type::Bool && nd.t != Type::Float) return false;
                if (!ConstEval(nd.kids[0], a) || !ConstEval(nd.kids[1], b)) return false;
                const std::string& o = nd.op;
                const float fa = (float)a, fb = (float)b;   // compare as the GPU would (32-bit floats)
                if (o == "+") v = fa + fb; else if (o == "-") v = fa - fb; else if (o == "*") v = fa * fb;
                else if (o == "/") v = fb != 0.0f ? fa / fb : 0.0;
                else if (o == "<") v = fa < fb; else if (o == ">") v = fa > fb; else if (o == "<=") v = fa <= fb;
                else if (o == ">=") v = fa >= fb; else if (o == "==") v = fa == fb; else if (o == "!=") v = fa != fb;
                else if (o == "&&") v = (a != 0.0) && (b != 0.0); else if (o == "||") v = (a != 0.0) || (b != 0.0);
                else return false;
                return true;
            }
            default: return false;
        }
    }

    int ParseFor() {
        const Token& t = Next();
        const Token& n = Expect(Tk::Ident, "a loop variable name");
        CheckNewName(n, true);
        if (!IsWord("in")) Error(Peek(), "expected 'in' after the loop variable, found " + Describe(Peek()));
        Next();
        const Token& a = Expect(Tk::Number, "the first loop number");
        ExpectP("..", "between the loop numbers");
        const Token& b = Expect(Tk::Number, "the last loop number");
        if (a.num != std::floor(a.num) || b.num != std::floor(b.num)) Error(a, "loop bounds must be whole numbers");
        if (b.num <= a.num) Error(b, "loop end must be greater than its start");
        const double count = b.num - a.num;
        if (count > kMaxLoopCount) Error(b, "loop runs " + b.text + " - " + a.text + " times (at most " + std::to_string(kMaxLoopCount) + ")");
        if (a.num > 100000 || b.num > 100000) Error(b, "loop numbers must be at most 100000");
        if (m_loopProduct * (long)count > kMaxLoopProduct) Error(b, "nested loops run too many times together (at most " + std::to_string(kMaxLoopProduct) + ")");
        const long save = m_loopProduct;
        m_loopProduct *= (long)count;
        const int id = NewStmt(SK::For, t);
        ++m_scope;
        const int s = AddSym(n.text, SymKind::LoopVar, Type::Float, (int)syms.size());
        syms[(std::size_t)s].lo = (int)a.num; syms[(std::size_t)s].hi = (int)b.num;
        if (!IsP("{")) Error(Peek(), "expected '{' after the loop range");
        const int body0 = ParseBlock();
        syms[(std::size_t)s].depth = -1;
        --m_scope;
        m_loopProduct = save;
        Stmt& st = stmts[(std::size_t)id];
        st.sym = s; st.a = body0; st.from = (int)a.num; st.to = (int)b.num;
        return id;
    }

    // ---- expressions ----
    int NewNode(NK k, const Token& t, Type ty) {
        Node n; n.k = k; n.line = t.line; n.col = t.col; n.t = ty;
        nodes.push_back(n);
        if (nodes.size() > 500000) Error(t, "shader is too big");
        return (int)nodes.size() - 1;
    }
    Type T(int n) const { return nodes[(std::size_t)n].t; }

    int ParseExpr() {
        DepthGuard g(*this, Peek());
        const int c = ParseOr();
        if (IsP("?")) {
            const Token& q = Next();
            const int a = ParseExpr();
            ExpectP(":", "in the ?: choice");
            const int b = ParseExpr();
            Type ty = T(a);
            if (T(c) != Type::Bool && T(c) != Type::Void) { TypeError(nodes[(std::size_t)c].line, nodes[(std::size_t)c].col, std::string("condition must be bool, not ") + TypeName(T(c))); ty = Type::Void; }
            if (T(a) != T(b) && T(a) != Type::Void && T(b) != Type::Void) {
                TypeError(q.line, q.col, std::string("both sides of ?: must have the same type (") + TypeName(T(a)) + " and " + TypeName(T(b)) + ")");
                ty = Type::Void;
            }
            if (T(a) == Type::Void || T(b) == Type::Void) ty = Type::Void;
            if (ty == Type::Mat4) { TypeError(q.line, q.col, "?: cannot choose between mat4 values"); ty = Type::Void; }
            const int id = NewNode(NK::Cond, q, ty);
            Node& nd = nodes[(std::size_t)id];
            nd.kids[0] = c; nd.kids[1] = a; nd.kids[2] = b; nd.nk = 3;
            nd.line = nodes[(std::size_t)c].line; nd.col = nodes[(std::size_t)c].col;
            return id;
        }
        return c;
    }
    int Binary(const Token& op, int a, int b) {
        const Type ta = T(a), tb = T(b);
        Type ty = Type::Void;
        const std::string& o = op.text;
        if (ta == Type::Void || tb == Type::Void) ty = Type::Void;
        else if (o == "&&" || o == "||") {
            if (ta == Type::Bool && tb == Type::Bool) ty = Type::Bool;
            else TypeError(op.line, op.col, "'" + o + "' needs bool on both sides, not " + TypeName(ta) + " and " + TypeName(tb));
        } else if (o == "==" || o == "!=") {
            if ((ta == Type::Float && tb == Type::Float) || (ta == Type::Bool && tb == Type::Bool)) ty = Type::Bool;
            else TypeError(op.line, op.col, "'" + o + "' compares two floats or two bools, not " + TypeName(ta) + " and " + TypeName(tb));
        } else if (o == "<" || o == ">" || o == "<=" || o == ">=") {
            if (ta == Type::Float && tb == Type::Float) ty = Type::Bool;
            else TypeError(op.line, op.col, "'" + o + "' compares two floats, not " + TypeName(ta) + " and " + TypeName(tb));
        } else {
            const char* verb = o == "+" ? "add" : o == "-" ? "subtract" : o == "*" ? "multiply" : "divide";
            if (ta == Type::Mat4 || tb == Type::Mat4) {
                if (o == "*" && ta == Type::Mat4 && (tb == Type::Vec4 || tb == Type::Mat4)) ty = tb;
                else TypeError(op.line, op.col, std::string("cannot ") + verb + " " + TypeName(ta) + " and " + TypeName(tb) +
                                                " (a mat4 multiplies a vec4 or a mat4 on its right)");
            } else if (IsNumeric(ta) && IsNumeric(tb) && (ta == tb || ta == Type::Float || tb == Type::Float))
                ty = ta == Type::Float ? tb : ta;
            else TypeError(op.line, op.col, std::string("cannot ") + verb + " " + TypeName(ta) + " and " + TypeName(tb));
        }
        const int id = NewNode(NK::Bin, op, ty);
        Node& nd = nodes[(std::size_t)id];
        nd.op = o; nd.kids[0] = a; nd.kids[1] = b; nd.nk = 2;
        return id;
    }
    int ParseOr() {
        int a = ParseAnd();
        while (IsP("||")) { const Token& op = Next(); const int b = ParseAnd(); a = Binary(op, a, b); }
        return a;
    }
    int ParseAnd() {
        int a = ParseEq();
        while (IsP("&&")) { const Token& op = Next(); const int b = ParseEq(); a = Binary(op, a, b); }
        return a;
    }
    int ParseEq() {
        int a = ParseRel();
        while (IsP("==") || IsP("!=")) { const Token& op = Next(); const int b = ParseRel(); a = Binary(op, a, b); }
        return a;
    }
    int ParseRel() {
        int a = ParseAdd();
        while (IsP("<") || IsP(">") || IsP("<=") || IsP(">=")) { const Token& op = Next(); const int b = ParseAdd(); a = Binary(op, a, b); }
        return a;
    }
    int ParseAdd() {
        int a = ParseMul();
        while (IsP("+") || IsP("-")) { const Token& op = Next(); const int b = ParseMul(); a = Binary(op, a, b); }
        return a;
    }
    int ParseMul() {
        int a = ParseUnary();
        while (IsP("*") || IsP("/")) { const Token& op = Next(); const int b = ParseUnary(); a = Binary(op, a, b); }
        return a;
    }
    int ParseUnary() {
        const Token& t = Peek();
        DepthGuard g(*this, t);
        if (IsP("-") || IsP("!")) {
            Next();
            const int a = ParseUnary();
            const bool neg = t.text == "-";
            Type ty = T(a);
            if (neg && !IsNumeric(ty) && ty != Type::Void) { TypeError(t.line, t.col, std::string("cannot negate a ") + TypeName(ty)); ty = Type::Void; }
            if (!neg && ty != Type::Bool && ty != Type::Void) { TypeError(t.line, t.col, std::string("'!' needs a bool, not ") + TypeName(ty)); ty = Type::Void; }
            const int id = NewNode(neg ? NK::Neg : NK::Not, t, ty);
            nodes[(std::size_t)id].kids[0] = a; nodes[(std::size_t)id].nk = 1;
            return id;
        }
        return ParsePostfix();
    }
    int ParsePostfix() {
        int a = ParsePrimary();
        while (IsP(".")) {
            Next();
            const Token& sw = Expect(Tk::Ident, "a swizzle after '.'");
            const Type bt = T(a);
            if (bt == Type::Void) continue;
            if (!IsNumeric(bt) || bt == Type::Float) Error(sw, std::string("cannot swizzle a ") + TypeName(bt));
            std::uint8_t sz[4]; int sn = 0;
            ParseSwizzle(sw, sz, sn, Width(bt), false);
            const int id = NewNode(NK::Swz, sw, VecOf(sn));
            Node& nd = nodes[(std::size_t)id];
            nd.kids[0] = a; nd.nk = 1; std::memcpy(nd.swz, sz, 4); nd.swzN = sn;
            nd.line = nodes[(std::size_t)a].line; nd.col = nodes[(std::size_t)a].col;
            a = id;
        }
        return a;
    }
    int ParsePrimary() {
        const Token& t = Peek();
        if (t.kind == Tk::Number) {
            Next();
            const int id = NewNode(NK::Num, t, Type::Float);
            nodes[(std::size_t)id].num = (float)t.num;
            return id;
        }
        if (IsP("(")) {
            Next();
            const int e = ParseExpr();
            ExpectP(")", "to close '('");
            return e;
        }
        if (t.kind != Tk::Ident) Error(t, "expected a value, found " + Describe(t));
        Next();
        if (t.text == "true" || t.text == "false") {
            const int id = NewNode(NK::Bool, t, Type::Bool);
            nodes[(std::size_t)id].num = t.text == "true" ? 1.0f : 0.0f;
            return id;
        }
        if (IsP("(")) return ParseCall(t);
        const int s = Lookup(t.text);
        if (s < 0) {
            TypeError(t.line, t.col, "unknown name '" + t.text + "'");
            return NewNode(NK::Num, t, Type::Void);
        }
        const Symbol& sy = syms[(std::size_t)s];
        if (sy.kind == SymKind::Attribute && m_stage != 1)
            Error(t, "attribute '" + t.text + "' is read in the vertex stage (hand it to the fragment stage in a varying)");
        if (sy.kind == SymKind::StageIn && m_stage != 2) Error(t, "fragcoord is read in the fragment stage");
        if (sy.kind == SymKind::StageOut && sy.index == 0 && m_stage != 1) Error(t, "clip belongs to the vertex stage");
        if (sy.kind == SymKind::StageOut && sy.index == 1 && m_stage != 2) Error(t, "color belongs to the fragment stage");
        if (sy.kind == SymKind::ComputeIn && m_stage != 3) Error(t, "globalId is read in a compute block");
        if (sy.kind == SymKind::Indirect) Error(t, "indirect buffer '" + t.text + "' is only written, with drawIndexedIndirect or drawIndirect");
        if (sy.kind == SymKind::Buffer) {
            if (sy.access == 1) Error(t, "buffer '" + t.text + "' is write-only (declare it read or readwrite)");
            Use(s);
            ExpectP("[", "after the buffer name (read buf[i])");
            const int idx = ParseExpr();
            if (T(idx) != Type::Float && T(idx) != Type::Void) TypeError(nodes[(std::size_t)idx].line, nodes[(std::size_t)idx].col, std::string("a buffer index is a float, not ") + TypeName(T(idx)));
            ExpectP("]", "after the buffer index");
            const int id = NewNode(NK::BufLoad, t, Type::Vec4);
            nodes[(std::size_t)id].sym = s;
            nodes[(std::size_t)id].kids[0] = idx; nodes[(std::size_t)id].nk = 1;
            return id;
        }
        Use(s);
        if (sy.arrayLen > 0) return ParseIndex(t, s);
        if (IsP("[")) Error(Peek(), "'" + t.text + "' is not an array");
        const int id = NewNode(NK::Var, t, sy.type);
        nodes[(std::size_t)id].sym = s;
        if (sy.kind == SymKind::Texture) {
            // Only sample(...) may name a texture: ParseCall marks its first argument.
            nodes[(std::size_t)id].t = Type::Texture;
        }
        return id;
    }
    // name[i]: i is a whole number or a loop variable, and every value it can take is inside the array.
    int ParseIndex(const Token& t, int arr) {
        const Symbol& sy = syms[(std::size_t)arr];
        if (!IsP("[")) Error(Peek(), "'" + t.text + "' is an array of " + std::to_string(sy.arrayLen) + ": write " + t.text + "[i]");
        Next();
        const Token& it = Peek();
        const std::size_t at0 = m_p;
        int idxNode = -1;
        if (it.kind == Tk::Number && IsP2(1, "]")) {
            Next();
            if (it.num != std::floor(it.num) || it.num < 0 || it.num >= sy.arrayLen)
                Error(it, "index " + it.text + " is outside " + t.text + " (0 to " + std::to_string(sy.arrayLen - 1) + ")");
            idxNode = NewNode(NK::Num, it, Type::Float);
            nodes[(std::size_t)idxNode].num = (float)it.num;
        } else if (it.kind == Tk::Ident && IsP2(1, "]") && Lookup(it.text) >= 0 && syms[(std::size_t)Lookup(it.text)].kind == SymKind::LoopVar) {
            Next();
            const int ls = Lookup(it.text);
            const Symbol& lv = syms[(std::size_t)ls];
            if (lv.lo < 0 || lv.hi > sy.arrayLen)
                Error(it, "loop variable '" + it.text + "' runs " + std::to_string(lv.lo) + ".." + std::to_string(lv.hi) + ", outside " + t.text +
                          " (0 to " + std::to_string(sy.arrayLen - 1) + ")");
            idxNode = NewNode(NK::Var, it, Type::Float);
            nodes[(std::size_t)idxNode].sym = ls;
        }
        bool clamped = false;
        if (idxNode < 0 || !IsP("]")) {
            // Any other float expression (a bone index from an attribute): its whole part, clamped into the array on
            // every backend, so no value can read outside it.
            m_p = at0;
            idxNode = ParseExpr();
            if (T(idxNode) != Type::Float && T(idxNode) != Type::Void) TypeError(it.line, it.col, std::string("an array index is a float, not ") + TypeName(T(idxNode)));
            clamped = true;
        }
        ExpectP("]", "after the array index");
        const int id = NewNode(NK::Index, t, sy.type);
        if (clamped) nodes[(std::size_t)id].op = "clamp";
        nodes[(std::size_t)id].sym = arr;
        nodes[(std::size_t)id].kids[0] = idxNode; nodes[(std::size_t)id].nk = 1;
        return id;
    }
    std::vector<int> ParseArgs() {
        std::vector<int> args;
        ExpectP("(", "before the arguments");
        if (!IsP(")")) {
            for (;;) {
                args.push_back(ParseExpr());
                if (args.size() > 16) Error(Peek(), "too many arguments");
                if (IsP(",")) { Next(); continue; }
                break;
            }
        }
        ExpectP(")", "after the arguments");
        return args;
    }
    void RejectTextures(const std::vector<int>& args, std::size_t from) {
        for (std::size_t i = from; i < args.size(); ++i) {
            const Node& a = nodes[(std::size_t)args[i]];
            if (a.t == Type::Texture) TypeError(a.line, a.col, "texture '" + syms[(std::size_t)a.sym].name + "' can only be used in sample(texture, uv)");
        }
    }
    // addInstance(indirect, command): the command's instance count goes up by one, atomically (many invocations may add to
    // one command at once); the value is the count before, the new instance's place in that command (compute only).
    int ParseAddInstance(const Token& fn) {
        if (!m_program || m_stage != 3) Error(fn, "addInstance is only in a compute program's compute block");
        ExpectP("(", "after addInstance");
        const Token& bn = Expect(Tk::Ident, "an indirect buffer");
        const int b = Lookup(bn.text);
        if (b < 0 || syms[(std::size_t)b].kind != SymKind::Indirect) Error(bn, "'" + bn.text + "' is not an indirect buffer (indirect " + bn.text + ";)");
        Use(b);
        ExpectP(",", "after the indirect buffer (addInstance(buffer, command))");
        const int c = ParseExpr();
        if (T(c) != Type::Float && T(c) != Type::Void) TypeError(nodes[(std::size_t)c].line, nodes[(std::size_t)c].col, std::string("a command number is a float, not ") + TypeName(T(c)));
        ExpectP(")", "after the arguments");
        const int id = NewNode(NK::Call, fn, Type::Float);
        Node& nd = nodes[(std::size_t)id];
        nd.bi = Bi::AddInstance; nd.sym = b; nd.promote = Type::Float;
        nd.kids[0] = c; nd.nk = 1;
        return id;
    }
    int ParseCall(const Token& fn) {
        if (fn.text == "addInstance") return ParseAddInstance(fn);
        const Type ctorT = TypeFromWord(fn.text);
        if (ctorT == Type::Mat4) Error(fn, "mat4 values come from uniforms (mat4(...) is not written here)");
        if (ctorT != Type::Void && ctorT != Type::Bool) {
            std::vector<int> args = ParseArgs();
            RejectTextures(args, 0);
            const int want = Width(ctorT);
            int got = 0; bool bad = false, voidArg = false;
            for (int a : args) {
                if (T(a) == Type::Void) voidArg = true;
                else if (!IsNumeric(T(a))) bad = true;
                else got += Width(T(a));
            }
            Type ty = ctorT;
            if (voidArg) ty = Type::Void;
            else if (bad) { TypeError(fn.line, fn.col, fn.text + "(...) takes numbers and vectors"); ty = Type::Void; }
            else if (args.empty() || (got != want && !(args.size() == 1 && got == 1)) || args.size() > 4) {
                TypeError(fn.line, fn.col, fn.text + " needs " + std::to_string(want) + " values, got " + std::to_string(got));
                ty = Type::Void;
            }
            const int id = NewNode(NK::Ctor, fn, ty);
            Node& nd = nodes[(std::size_t)id];
            nd.nk = (int)std::min<std::size_t>(args.size(), 4);
            for (int i = 0; i < nd.nk; ++i) nd.kids[i] = args[(std::size_t)i];
            return id;
        }
        const BiInfo* bi = FindBuiltin(fn.text);
        if (bi && bi->id == Bi::SampleLod && !m_program) Error(fn, "sampleLevel is only in programs (a surface uses sample)");
        if (bi && bi->id == Bi::SampleBias && !m_program) Error(fn, "sampleBias is only in programs (a surface uses sample)");
        if (bi && bi->id == Bi::SampleCmp && !m_program) Error(fn, "sampleCompare is only in programs");
        std::vector<int> args = ParseArgs();
        if (!bi) {
            TypeError(fn.line, fn.col, "unknown function '" + fn.text + "'");
            return NewNode(NK::Num, fn, Type::Void);
        }
        if ((int)args.size() != bi->args) {
            TypeError(fn.line, fn.col, std::string(bi->name) + " takes " + std::to_string(bi->args) + (bi->args == 1 ? " argument" : " arguments") +
                                       ", got " + std::to_string(args.size()));
            return NewNode(NK::Num, fn, Type::Void);
        }
        for (int a : args) if (T(a) == Type::Void) return NewNode(NK::Num, fn, Type::Void);
        const bool sampling = bi->id == Bi::Sample || bi->id == Bi::SampleLod || bi->id == Bi::SampleBias || bi->id == Bi::SampleCmp;
        bool cubeTex = false;   // a cube texture: sampled with a vec3 direction instead of a vec2 coordinate
        if (bi->id == Bi::Sample && m_program && m_stage != 2) Error(fn, "sample needs the fragment stage (the vertex stage uses sampleLevel(texture, uv, lod))");
        if (bi->id == Bi::SampleBias && m_program && m_stage != 2) Error(fn, "sampleBias needs the fragment stage (it moves the level the screen's derivatives choose)");
        if (sampling) {
            const Node& t0 = nodes[(std::size_t)args[0]];
            if (t0.t != Type::Texture) { TypeError(t0.line, t0.col, "the first argument of " + std::string(bi->name) + " must be a texture"); return NewNode(NK::Num, fn, Type::Void); }
            // A compare texture (a shadow map) is read only with sampleCompare, and sampleCompare reads only those.
            const bool cmpTex = m_out.textures[(std::size_t)syms[(std::size_t)t0.sym].index].compare;
            if (cmpTex != (bi->id == Bi::SampleCmp)) {
                TypeError(t0.line, t0.col, cmpTex ? "compare texture '" + syms[(std::size_t)t0.sym].name + "' is read with sampleCompare(texture, uv, depth)"
                                                  : "sampleCompare needs a texture declared `texture <name> compare;`");
                return NewNode(NK::Num, fn, Type::Void);
            }
            cubeTex = m_out.textures[(std::size_t)syms[(std::size_t)t0.sym].index].cube;
        }
        RejectTextures(args, sampling ? 1 : 0);
        for (int a : args) if (T(a) == Type::Texture && !sampling) return NewNode(NK::Num, fn, Type::Void);
        Type ty = Type::Void, promote = Type::Void;
        std::vector<Type> at;
        for (int a : args) at.push_back(T(a));
        auto noVersion = [&]() {
            std::string s = std::string("no version of ") + bi->name + " takes (";
            for (std::size_t i = 0; i < at.size(); ++i) s += (i ? ", " : "") + std::string(TypeName(at[i]));
            TypeError(fn.line, fn.col, s + ")");
        };
        auto G = [](Type t) { return IsNumeric(t); };
        switch (bi->id) {
            case Bi::Atan2: case Bi::Pow: case Bi::Reflect:
                if (G(at[0]) && at[0] == at[1]) ty = promote = at[0]; else noVersion();
                break;
            case Bi::Min: case Bi::Max: case Bi::Mod:
                if (G(at[0]) && (at[1] == at[0] || at[1] == Type::Float)) ty = promote = at[0]; else noVersion();
                break;
            case Bi::Step:
                if (G(at[1]) && (at[0] == at[1] || at[0] == Type::Float)) ty = promote = at[1]; else noVersion();
                break;
            case Bi::Clamp:
                if (G(at[0]) && ((at[1] == at[0] && at[2] == at[0]) || (at[1] == Type::Float && at[2] == Type::Float))) ty = promote = at[0]; else noVersion();
                break;
            case Bi::Mix:
                if (G(at[0]) && at[1] == at[0] && (at[2] == at[0] || at[2] == Type::Float)) ty = promote = at[0]; else noVersion();
                break;
            case Bi::Smoothstep:
                if (G(at[2]) && ((at[0] == at[2] && at[1] == at[2]) || (at[0] == Type::Float && at[1] == Type::Float))) ty = promote = at[2]; else noVersion();
                break;
            case Bi::Length:
                if (G(at[0])) { ty = Type::Float; promote = at[0]; } else noVersion();
                break;
            case Bi::Distance: case Bi::Dot:
                if (G(at[0]) && at[0] == at[1]) { ty = Type::Float; promote = at[0]; } else noVersion();
                break;
            case Bi::Luminance:
                if (at[0] == Type::Vec3) { ty = Type::Float; promote = Type::Vec3; } else noVersion();
                break;
            case Bi::Cross:
                if (at[0] == Type::Vec3 && at[1] == Type::Vec3) ty = promote = Type::Vec3; else noVersion();
                break;
            case Bi::Noise: case Bi::Hash:
                if (at[0] == Type::Vec2 || at[0] == Type::Vec3) { ty = Type::Float; promote = at[0]; } else noVersion();
                break;
            case Bi::Sample:
                if (at[1] == (cubeTex ? Type::Vec3 : Type::Vec2)) { ty = Type::Vec4; promote = at[1]; } else noVersion();
                break;
            case Bi::SampleLod: case Bi::SampleBias:
                if (at[1] == (cubeTex ? Type::Vec3 : Type::Vec2) && at[2] == Type::Float) { ty = Type::Vec4; promote = at[1]; } else noVersion();
                break;
            case Bi::SampleCmp:   // the share of the 2 x 2 nearest texels whose depth passes `depth <= texel`, bilinearly blended
                if (at[1] == Type::Vec2 && at[2] == Type::Float) { ty = Type::Float; promote = Type::Vec2; } else noVersion();
                break;
            default:   // one generic argument
                if (G(at[0])) ty = promote = at[0]; else noVersion();
                break;
        }
        const int id = NewNode(NK::Call, fn, ty);
        Node& nd = nodes[(std::size_t)id];
        nd.bi = bi->id; nd.promote = promote; nd.nk = (int)args.size();
        for (int i = 0; i < nd.nk; ++i) nd.kids[i] = args[(std::size_t)i];
        return id;
    }
};

// =====================================================================================
// GLSL / HLSL / MSL emitter
// =====================================================================================
// MSL (Metal Shading Language, from Apple's Metal Shading Language Specification): the same
// tree as GLSL and HLSL. Metal has no mutable program-scope variables and no global
// uniforms, so the surface function takes its resources as trailing parameters instead:
// `constant float4* okp` (property i is okp[i], one 16-byte slot each, the HLSL cbuffer's
// slots), one `texture2d<float> okt_<name>` per texture and `sampler uSamp` (both only
// when the shader declares them). `discard` becomes discard_fragment().
enum class Lang : std::uint8_t { Glsl, Hlsl, Msl };
class Emitter {
public:
    Emitter(const Parser& p, const Compiled& c, Lang lang, bool rhi = false) : P(p), C(c), H(lang == Lang::Hlsl), M(lang == Lang::Msl), R(rhi) {}
    /// A program stage (CompileProgram): `cp` holds the attributes, varyings and this stage's uniform layout.
    Emitter(const Parser& p, const Compiled& c, Lang lang, const CompiledProgram& cp, Stage st)
        : P(p), C(c), H(lang == Lang::Hlsl), M(lang == Lang::Msl), R(false), m_cp(&cp), m_vert(st == Stage::Vertex),
          m_comp(st == Stage::Compute) {}

    // ---- the declarations every program stage shares (one copy for the graphics and the compute stages) ----
    std::string decl(const ProgramUniform& u) const {
        const std::string ty = u.kind == ProgramUniform::Kind::Mat4 ? Ty(Type::Mat4) : Ty(Type::Vec4);
        return ty + " " + u.name + (u.count > 1 || IsArrayUniform(u.name) ? "[" + std::to_string(u.count) + "]" : std::string());
    }
    // GLSL: the uniforms and samplers.
    std::string GlslUniforms(const ProgramStage& L) const {
        std::string o;
        for (const ProgramUniform& u : L.uniforms)
            o += u.kind != ProgramUniform::Kind::Sampler ? "uniform " + decl(u) + ";\n"
                 : u.compare ? "uniform highp sampler2DShadow " + u.name + ";\n"   // ESSL has no default precision for it
                 : u.cube    ? "uniform samplerCube " + u.name + ";\n"
                             : "uniform sampler2D " + u.name + ";\n";
        return o;
    }
    // HLSL: the uniform block and the textures with their samplers.
    std::string HlslResources(const ProgramStage& L) const {
        std::string o;
        if (L.blockSize > 0) {
            o += "cbuffer OkayUniforms : register(b0) {\n";   // dup-allow: the HLSL emitter writes this text (not a pasted shader)
            for (const ProgramUniform& u : L.uniforms)
                if (u.kind != ProgramUniform::Kind::Sampler) o += "  " + decl(u) + " : packoffset(c" + std::to_string(u.offset / 16) + ");\n";
            o += "};\n";
        }
        for (const ProgramUniform& u : L.uniforms)
            if (u.kind == ProgramUniform::Kind::Sampler)
                o += (u.cube ? "TextureCube " : "Texture2D ") + u.name + "Texture : register(t" + std::to_string(u.offset) + ");\n" +
                     (u.compare ? "SamplerComparisonState " : "SamplerState ") + u.name + "Sampler : register(s" + std::to_string(u.offset) + ");\n";
        return o;
    }
    // MSL: the uniform struct (bgfx's _Global).
    std::string MslGlobals(const ProgramStage& L) const {
        std::string o = "#include <metal_stdlib>\nusing namespace metal;\n";
        if (L.blockSize > 0) {
            o += "struct _Global {\n";
            for (const ProgramUniform& u : L.uniforms) if (u.kind != ProgramUniform::Kind::Sampler) o += "  " + decl(u) + ";\n";
            o += "};\n";
        }
        return o;
    }
    // MSL: the entry point's uniform buffer and texture parameters.
    std::string MslResourceParams(const ProgramStage& L) const {
        std::string o;
        if (L.blockSize > 0) o += ", constant _Global& _mtl_u [[buffer(0)]]";
        for (const ProgramUniform& u : L.uniforms)
            if (u.kind == ProgramUniform::Kind::Sampler)
                o += std::string(u.compare ? ", depth2d<float> " : u.cube ? ", texturecube<float> " : ", texture2d<float> ") + u.name + " [[texture(" + std::to_string(u.offset) +
                     ")]], sampler " + u.name + "Sampler [[sampler(" + std::to_string(u.offset) + ")]]";
        return o;
    }

    // ---- a compute program (see OkayShader.hpp "A compute program") ----
    std::string RunCompute() {
        const CompiledProgram& cp = *m_cp;
        const ProgramStage& L = cp.compute;
        const bool G = !H && !M;
        std::string o = "// generated from an .okayshader program (compute stage)\n";
        const std::string ls = std::to_string(cp.localSize[0]) + ", " + std::to_string(cp.localSize[1]) + ", " + std::to_string(cp.localSize[2]);
        if (G) {
            // No #version (bgfx's OpenGL renderer writes `#version 430`, its OpenGL ES renderer `#version 310 es` for compute).
            o += "precision highp float;\n";
            o += "layout(local_size_x = " + std::to_string(cp.localSize[0]) + ", local_size_y = " + std::to_string(cp.localSize[1]) +
                 ", local_size_z = " + std::to_string(cp.localSize[2]) + ") in;\n";
            for (const ProgramBuffer& b : cp.buffers) {
                // An indirect buffer is read too (addInstance's atomic add): no qualifier.
                const char* q = b.indirect ? "" : b.access == ProgramBuffer::Access::Write ? "writeonly " : b.access == ProgramBuffer::Access::Read ? "readonly " : "";
                o += "layout(std430, binding = " + std::to_string(b.stage) + ") " + q + "buffer OkayBuf_" + b.name + " { " +
                     (b.indirect ? "uvec4" : "vec4") + " okb_" + b.name + "[]; };\n";
            }
            o += GlslUniforms(L);
            o += Helpers();
            o += "void main() {\n";
        } else if (H) {
            o += HlslResources(L);
            for (const ProgramBuffer& b : cp.buffers) {
                if (b.indirect)   // raw: draw commands are stored 16 bytes at a time and counted with InterlockedAdd
                    o += "RWByteAddressBuffer okb_" + b.name + " : register(u" + std::to_string(b.stage) + ");\n"
                         "uint ok_addInstance_" + b.name + "(uint cmd) { uint old; okb_" + b.name + ".InterlockedAdd(cmd * 32u + 4u, 1u, old); return old; }\n";
                else if (b.access == ProgramBuffer::Access::Read) o += "Buffer<float4> okb_" + b.name + " : register(t" + std::to_string(b.stage) + ");\n";
                else o += "RWBuffer<float4> okb_" + b.name + " : register(u" + std::to_string(b.stage) + ");\n";
            }
            o += Helpers();
            o += "[numthreads(" + ls + ")]\nvoid main(uint3 okGlobalId : SV_DispatchThreadID) {\n";
        } else {
            o += MslGlobals(L);
            o += Helpers();
            o += "kernel void xlatMtlMain(uint3 okGlobalId [[thread_position_in_grid]]" + MslResourceParams(L);
            for (const ProgramBuffer& b : cp.buffers)
                o += std::string(b.indirect ? ", device uint* okb_" : b.access == ProgramBuffer::Access::Read ? ", const device float4* okb_" : ", device float4* okb_") +
                     b.name + " [[buffer(" + std::to_string(b.stage + 1) + ")]]";
            o += ") {\n";
        }
        if (P.cbody >= 0) for (int st : P.stmts[(std::size_t)P.cbody].list) Stmt(st, 1, o);
        o += "}\n";
        return o;
    }

    // ---- a program stage (see OkayShader.hpp "Programs" and docs/rendering/okay_renderer_shaders.md) ----
    std::string RunProgram() {
        const CompiledProgram& cp = *m_cp;
        const ProgramStage& L = cp.StageOf(m_vert ? Stage::Vertex : Stage::Fragment);
        const bool G = !H && !M;
        std::string o = "// generated from an .okayshader program (" + std::string(m_vert ? "vertex" : "fragment") + " stage)\n";
        if (G) {
            // No #version: bgfx's OpenGL renderer writes `#version 430`, its OpenGL ES renderer `#version 300 es`.
            o += "precision highp float;\n";
            if (m_vert) {
                for (const ProgramAttribute& a : cp.attributes) o += "in " + Ty(a.type) + " " + a.name + ";\n";
                for (const ProgramVarying& v : cp.varyings) o += "out " + Ty(v.type) + " " + v.name + ";\n";
            } else {
                for (const ProgramVarying& v : cp.varyings) o += "in " + Ty(v.type) + " " + v.name + ";\n";
                if (cp.writesColor) o += "out vec4 bgfx_FragColor;\n";
            }
            for (const ProgramBuffer& b : cp.buffers)
                if (m_vert ? b.inVertex : b.inFragment)
                    o += "layout(std430, binding = " + std::to_string(b.stage) + ") readonly buffer OkayBuf_" + b.name + " { vec4 okb_" + b.name + "[]; };\n";
            o += GlslUniforms(L);
            o += Helpers();
            o += "void main() {\n";
        } else if (H) {
            o += HlslResources(L);
            for (const ProgramBuffer& b : cp.buffers)
                if (m_vert ? b.inVertex : b.inFragment) o += "Buffer<float4> okb_" + b.name + " : register(t" + std::to_string(b.stage) + ");\n";
            if (m_vert) {
                o += "struct OkayVsIn {\n";
                for (const ProgramAttribute& a : cp.attributes) o += "  " + Ty(a.type) + " " + a.name + " : " + HlslSemantic(a.name) + ";\n";
                o += "};\n";
            }
            o += m_vert ? "struct OkayVsOut {\n  float4 gl_Position : SV_POSITION;\n" : "struct OkayPsIn {\n  float4 gl_FragCoord : SV_POSITION;\n";
            for (std::size_t i = 0; i < cp.varyings.size(); ++i)
                o += "  " + Ty(cp.varyings[i].type) + " " + cp.varyings[i].name + " : TEXCOORD" + std::to_string(i) + ";\n";
            o += "};\n";
            o += Helpers();
            if (m_vert) o += "OkayVsOut main(OkayVsIn _in) {\n  OkayVsOut _out = (OkayVsOut)0;\n";
            else if (cp.writesColor) o += "float4 main(OkayPsIn _in) : SV_TARGET0 {\n  float4 _color = float4(0.0, 0.0, 0.0, 0.0);\n";
            else o += "void main(OkayPsIn _in) {\n";
        } else {
            o += MslGlobals(L);
            if (m_vert) {
                o += "struct xlatMtlMain_in {\n";
                for (std::size_t i = 0; i < cp.attributes.size(); ++i)
                    o += "  " + Ty(cp.attributes[i].type) + " " + cp.attributes[i].name + " [[attribute(" + std::to_string(i) + ")]];\n";
                o += "};\nstruct xlatMtlMain_out {\n  float4 gl_Position [[position]];\n";
                for (std::size_t i = 0; i < cp.varyings.size(); ++i)
                    o += "  " + Ty(cp.varyings[i].type) + " " + cp.varyings[i].name + " [[user(locn" + std::to_string(i) + ")]];\n";
                o += "};\n";
            } else {
                o += "struct xlatMtlMain_in {\n  float4 gl_FragCoord [[position]];\n";
                for (std::size_t i = 0; i < cp.varyings.size(); ++i)
                    o += "  " + Ty(cp.varyings[i].type) + " " + cp.varyings[i].name + " [[user(locn" + std::to_string(i) + ")]];\n";
                o += "};\n";
                if (cp.writesColor) o += "struct xlatMtlMain_out {\n  float4 bgfx_FragColor [[color(0)]];\n};\n";
            }
            o += Helpers();
            const bool retOut = m_vert || cp.writesColor;
            o += std::string(m_vert ? "vertex " : "fragment ") + (retOut ? "xlatMtlMain_out" : "void") + " xlatMtlMain(xlatMtlMain_in _in [[stage_in]]" +
                 MslResourceParams(L);
            for (const ProgramBuffer& b : cp.buffers)   // bgfx's Metal renderer binds a draw's buffer at stage + 1, as for compute
                if (m_vert ? b.inVertex : b.inFragment) o += ", const device float4* okb_" + b.name + " [[buffer(" + std::to_string(b.stage + 1) + ")]]";
            o += ") {\n";
            if (retOut) o += "  xlatMtlMain_out _out = {};\n";
        }
        const int body = m_vert ? P.vbody : P.fbody;
        if (body >= 0) for (int st : P.stmts[(std::size_t)body].list) Stmt(st, 1, o);
        if (H) o += m_vert ? "  return _out;\n" : cp.writesColor ? "  return _color;\n" : "";
        if (M && (m_vert || cp.writesColor)) o += "  return _out;\n";
        o += "}\n";
        return o;
    }

    std::string Run() {
        std::string o;
        o += "// generated from an .okayshader file\n";
        if (H) {
            o += "cbuffer OkayCustom : register(b" + std::to_string(R ? 0 : kHlslPropRegister) + ") {\n  float4 uOkTimeV;\n";
            for (std::size_t i = 0; i < C.props.size(); ++i) o += "  float4 okp_" + C.props[i].name + "V;\n";
            o += "};\n";
            o += "static float uOkTime;\n";
            for (std::size_t i = 0; i < C.props.size(); ++i)
                o += "static " + Ty(C.props[i].type) + " okp_" + C.props[i].name + ";\n";
            for (std::size_t i = 0; i < C.textures.size(); ++i) {
                o += "Texture2D okt_" + C.textures[i].name + " : register(t" + std::to_string(R ? (int)i : kFirstTextureUnit + (int)i) + ");\n";
                if (R) o += "SamplerState okS_" + C.textures[i].name + " : register(s" + std::to_string(i) + ");\n";
            }
        } else if (!M) {
            o += "uniform float uOkTime;\n";
            for (const Property& p : C.props) o += "uniform " + Ty(p.type) + " okp_" + p.name + ";\n";
            for (const TextureSlot& t : C.textures) o += "uniform sampler2D okt_" + t.name + ";\n";
        }
        o += Helpers();
        o += "struct OkaySurface { " + Ty(Type::Vec3) + " albedo; " + Ty(Type::Vec3) + " emission; float alpha; " + Ty(Type::Vec3) +
             " normal; float metallic; float specular; float shininess; };\n";
        const std::string v2 = Ty(Type::Vec2), v3 = Ty(Type::Vec3);
        o += "OkaySurface okaySurface(" + v2 + " ok_uv, " + v3 + " ok_pos, " + v3 + " ok_view, " + v3 + " ok_vcol, float ok_time, " +
             v3 + " i_albedo, " + v3 + " i_emission, float i_alpha, " + v3 + " i_normal, float i_metallic, float i_specular, float i_shininess";
        if (M) {
            if (!C.props.empty()) o += ", constant float4* okp";
            for (const TextureSlot& t : C.textures) o += ", texture2d<float> okt_" + t.name + (R ? ", sampler okS_" + t.name : std::string());
            if (!C.textures.empty() && !R) o += ", sampler uSamp";
        }
        o += ") {\n";
        if (M) {   // the property slots as named values
            static const char* sw[] = {"", ".x", ".xy", ".xyz", ".xyzw"};
            for (std::size_t i = 0; i < C.props.size(); ++i)
                o += "  const " + Ty(C.props[i].type) + " okp_" + C.props[i].name + " = okp[" + std::to_string(i) + "]" + sw[Width(C.props[i].type)] + ";\n";
        }
        if (H) {   // unpack the property block
            o += "  uOkTime = uOkTimeV.x;\n";
            for (const Property& p : C.props) {
                static const char* sw[] = {"", ".x", ".xy", ".xyz", ".xyzw"};
                o += "  okp_" + p.name + " = okp_" + p.name + "V" + sw[Width(p.type)] + ";\n";
            }
        }
        o += "  OkaySurface s;\n  s.albedo = i_albedo; s.emission = i_emission; s.alpha = i_alpha; s.normal = i_normal;\n"
             "  s.metallic = i_metallic; s.specular = i_specular; s.shininess = i_shininess;\n";
        if (P.body >= 0) for (int st : P.stmts[(std::size_t)P.body].list) Stmt(st, 1, o);
        o += "  return s;\n}\n";
        return o;
    }

private:
    const Parser& P;
    const Compiled& C;
    bool H;
    bool M;   // MSL: float2/3/4 like HLSL, the GLSL names for most functions
    bool R;   // CompileOptions::rhiRegisters: RHI registers and one sampler per texture
    int m_loop = 0;
    const CompiledProgram* m_cp = nullptr;   // a program stage (else a surface)
    bool m_vert = false;
    bool m_comp = false;
    bool IsArrayUniform(const std::string& name) const {   // declared as an array (even of length 1)
        for (int u : P.uniformSyms) if (P.syms[(std::size_t)u].name == name) return P.syms[(std::size_t)u].arrayLen > 0;
        return false;
    }
    static std::string HlslSemantic(const std::string& a) {   // bgfx's Direct3D input layout (renderer_d3d11.cpp's attribute table)
        if (a == "a_position") return "POSITION";
        if (a == "a_normal") return "NORMAL";
        if (a == "a_tangent") return "TANGENT";
        if (a == "a_bitangent") return "BITANGENT";
        if (a == "a_indices") return "BLENDINDICES";
        if (a == "a_weight") return "BLENDWEIGHT";
        if (a.compare(0, 7, "a_color") == 0) return "COLOR" + a.substr(7);
        if (a.compare(0, 10, "a_texcoord") == 0) return "TEXCOORD" + a.substr(10);
        // Per-instance data: bgfx's Direct3D renderers bind i_data<n> to TEXCOORD<31 - n> (BGFX_CONFIG_INSTANCE_DATA_FIRST_TEXCOORD).
        if (a.compare(0, 6, "i_data") == 0) return "TEXCOORD" + std::to_string(31 - std::atoi(a.c_str() + 6));
        return "TEXCOORD15";
    }

    std::string Ty(Type t) const {
        switch (t) {
            case Type::Bool: return "bool";
            case Type::Float: return "float";
            case Type::Vec2: return H || M ? "float2" : "vec2";
            case Type::Vec3: return H || M ? "float3" : "vec3";
            case Type::Vec4: return H || M ? "float4" : "vec4";
            case Type::Mat4: return H || M ? "float4x4" : "mat4";
            default: return "float";
        }
    }
    std::string Helpers() const {
        // Written the same way for both languages (and in RunCpu) so the renderers agree.
        std::string o;
        const std::string types[4] = {"float", Ty(Type::Vec2), Ty(Type::Vec3), Ty(Type::Vec4)};
        for (const std::string& t : types) {
            o += t + " ok_mod(" + t + " a, " + t + " b) { return a - b * floor(a / b); }\n";
            // MSL's clamp takes three values of one type, so its bounds are written as that type.
            const std::string lo = M ? t + "(0.0)" : "0.0", hi = M ? t + "(1.0)" : "1.0";
            o += t + " ok_smooth(" + t + " a, " + t + " b, " + t + " x) { " + t + " t = clamp((x - a) / (b - a), " + lo + ", " + hi + "); return t * t * (3.0 - 2.0 * t); }\n";
            o += t + " ok_norm(" + t + " v) { float l = length(v); return l > 1e-20 ? v / l : v * 0.0; }\n";
        }
        const std::string v2 = Ty(Type::Vec2), v3 = Ty(Type::Vec3);
        o += "float ok_perm(float x) { return ok_mod((x * 29.0 + 7.0) * x, 251.0); }\n";
        o += "float ok_cell2(" + v2 + " c) { c = ok_mod(c, " + v2 + "(251.0, 251.0)); return ok_perm(ok_perm(c.x) + c.y); }\n";
        o += "float ok_cell3(" + v3 + " c) { c = ok_mod(c, " + v3 + "(251.0, 251.0, 251.0)); return ok_perm(ok_perm(ok_perm(c.x) + c.y) + c.z); }\n";
        o += "float ok_hash2(" + v2 + " p) { return ok_cell2(floor(p)) / 251.0; }\n";
        o += "float ok_hash3(" + v3 + " p) { return ok_cell3(floor(p)) / 251.0; }\n";
        o += "float ok_lerp1(float a, float b, float t) { return a + (b - a) * t; }\n";
        o += "float ok_noise2(" + v2 + " p) { " + v2 + " i = floor(p); " + v2 + " f = p - i; " + v2 + " u = f * f * (3.0 - 2.0 * f);\n"
             "  float a = ok_cell2(i); float b = ok_cell2(i + " + v2 + "(1.0, 0.0));\n"
             "  float c = ok_cell2(i + " + v2 + "(0.0, 1.0)); float d = ok_cell2(i + " + v2 + "(1.0, 1.0));\n"
             "  return ok_lerp1(ok_lerp1(a, b, u.x), ok_lerp1(c, d, u.x), u.y) / 251.0; }\n";
        o += "float ok_noise3(" + v3 + " p) { " + v3 + " i = floor(p); " + v3 + " f = p - i; " + v3 + " u = f * f * (3.0 - 2.0 * f);\n"
             "  float a = ok_cell3(i); float b = ok_cell3(i + " + v3 + "(1.0, 0.0, 0.0));\n"
             "  float c = ok_cell3(i + " + v3 + "(0.0, 1.0, 0.0)); float d = ok_cell3(i + " + v3 + "(1.0, 1.0, 0.0));\n"
             "  float e = ok_cell3(i + " + v3 + "(0.0, 0.0, 1.0)); float f1 = ok_cell3(i + " + v3 + "(1.0, 0.0, 1.0));\n"
             "  float g = ok_cell3(i + " + v3 + "(0.0, 1.0, 1.0)); float h = ok_cell3(i + " + v3 + "(1.0, 1.0, 1.0));\n"
             "  float lo = ok_lerp1(ok_lerp1(a, b, u.x), ok_lerp1(c, d, u.x), u.y);\n"
             "  float hi = ok_lerp1(ok_lerp1(e, f1, u.x), ok_lerp1(g, h, u.x), u.y);\n"
             "  return ok_lerp1(lo, hi, u.z) / 251.0; }\n";
        return o;
    }
    static std::string Num(float v) {
        char b[48];
        std::snprintf(b, sizeof b, "%.9g", (double)v);
        std::string s = b;
        if (s.find_first_of(".eEn") == std::string::npos) s += ".0";
        return s;
    }
    std::string SymName(int s) const {
        const Symbol& sy = P.syms[(std::size_t)s];
        switch (sy.kind) {
            case SymKind::Input: return kInputs[sy.index].glsl;
            case SymKind::Output: return kOutputs[sy.index].glsl;
            case SymKind::Property:
                if (m_cp) {   // a vec4 uniform, read as the property's own type
                    static const char* sw[] = {"", ".x", ".xy", ".xyz", ""};
                    return std::string(M ? "_mtl_u." : "") + "okp_" + sy.name + sw[Width(sy.type)];
                }
                return "okp_" + sy.name;
            case SymKind::Texture: return m_cp ? "s_" + sy.name : "okt_" + sy.name;
            case SymKind::Attribute: return H || M ? "_in." + sy.name : sy.name;
            case SymKind::Varying: return H || M ? (m_vert ? "_out." : "_in.") + sy.name : sy.name;
            case SymKind::Uniform: return (M ? "_mtl_u." : "") + sy.name;
            case SymKind::StageIn: return H || M ? "_in.gl_FragCoord" : "gl_FragCoord";
            case SymKind::StageOut:
                if (sy.index == 0) return H || M ? "_out.gl_Position" : "gl_Position";
                return H ? "_color" : M ? "_out.bgfx_FragColor" : "bgfx_FragColor";
            case SymKind::Define: return Num(sy.value);
            case SymKind::ComputeIn: return H ? "((float3)okGlobalId)" : M ? "float3(okGlobalId)" : "vec3(gl_GlobalInvocationID)";
            case SymKind::Buffer: case SymKind::Indirect: return "okb_" + sy.name;
            default: return "l_" + sy.name;
        }
    }
    // A buffer element number from a float: its whole part, never below 0.
    std::string BufIndex(int n) const {
        const std::string e = Expr(n);
        return H ? "((uint)max(" + e + ", 0.0))" : "uint(max(" + e + ", 0.0))";
    }
    // A value of type `from` widened to `to` (scalar broadcast).
    std::string Widen(const std::string& e, Type from, Type to) const {
        if (from == to || from != Type::Float) return e;
        if (H) return "((" + Ty(to) + ")(" + e + "))";
        return Ty(to) + "(" + e + ")";
    }
    std::string Expr(int n) const {
        const Node& nd = P.nodes[(std::size_t)n];
        switch (nd.k) {
            case NK::Num: return Num(nd.num);
            case NK::Bool: return nd.num != 0.0f ? "true" : "false";
            case NK::Var: return SymName(nd.sym);
            case NK::Neg: return "(-" + Expr(nd.kids[0]) + ")";
            case NK::Not: return "(!" + Expr(nd.kids[0]) + ")";
            case NK::Bin:
                if (H && P.nodes[(std::size_t)nd.kids[0]].t == Type::Mat4) return "mul(" + Expr(nd.kids[0]) + ", " + Expr(nd.kids[1]) + ")";
                return "(" + Expr(nd.kids[0]) + " " + nd.op + " " + Expr(nd.kids[1]) + ")";
            case NK::Index: {
                const Node& ix = P.nodes[(std::size_t)nd.kids[0]];
                std::string i;
                if (nd.op == "clamp")   // any float: its whole part, kept inside the array
                    i = "clamp(" + std::string(H ? "(int)(" : "int(") + Expr(nd.kids[0]) + "), 0, " + std::to_string(P.syms[(std::size_t)nd.sym].arrayLen - 1) + ")";
                else i = ix.k == NK::Num ? std::to_string((int)ix.num) : (H ? "(int)(" : "int(") + SymName(ix.sym) + ")";
                return SymName(nd.sym) + "[" + i + "]";
            }
            case NK::BufLoad: return SymName(nd.sym) + "[" + BufIndex(nd.kids[0]) + "]";
            case NK::Cond: return "(" + Expr(nd.kids[0]) + " ? " + Expr(nd.kids[1]) + " : " + Expr(nd.kids[2]) + ")";
            case NK::Swz: {
                static const char xyzw[] = "xyzw";
                std::string s = Expr(nd.kids[0]) + ".";
                for (int i = 0; i < nd.swzN; ++i) s += xyzw[nd.swz[i]];
                return s;
            }
            case NK::Ctor: {
                if (nd.nk == 1 && P.nodes[(std::size_t)nd.kids[0]].t == Type::Float) return Widen(Expr(nd.kids[0]), Type::Float, nd.t);
                std::string s = Ty(nd.t) + "(";
                for (int i = 0; i < nd.nk; ++i) s += (i ? ", " : "") + Expr(nd.kids[i]);
                return s + ")";
            }
            case NK::Call: return Call(nd);
        }
        return "0.0";
    }
    std::string Call(const Node& nd) const {
        if (nd.bi == Bi::AddInstance) {   // the instance count is the second uint of the command's first uint4
            const std::string cmd = BufIndex(nd.kids[0]), buf = SymName(nd.sym);
            if (H) return "((float)ok_addInstance_" + P.syms[(std::size_t)nd.sym].name + "(" + cmd + "))";
            if (M) return "float(atomic_fetch_add_explicit((device atomic_uint*)(" + buf + " + " + cmd + " * 8u + 1u), 1u, memory_order_relaxed))";
            return "float(atomicAdd(" + buf + "[" + cmd + " * 2u].y, 1u))";
        }
        auto arg = [&](int i) { const Node& a = P.nodes[(std::size_t)nd.kids[i]]; return Widen(Expr(nd.kids[i]), a.t, nd.promote); };
        auto f1 = [&](const char* name) { return std::string(name) + "(" + arg(0) + ")"; };
        auto f2 = [&](const char* name) { return std::string(name) + "(" + arg(0) + ", " + arg(1) + ")"; };
        auto f3 = [&](const char* name) { return std::string(name) + "(" + arg(0) + ", " + arg(1) + ", " + arg(2) + ")"; };
        switch (nd.bi) {
            case Bi::Sin: return f1("sin");
            case Bi::Cos: return f1("cos");
            case Bi::Tan: return f1("tan");
            case Bi::Asin: return f1("asin");
            case Bi::Acos: return f1("acos");
            case Bi::Atan: return f1("atan");
            case Bi::Exp: return f1("exp");
            case Bi::Log: return f1("log");
            case Bi::Exp2: return f1("exp2");
            case Bi::Log2: return f1("log2");
            case Bi::Sqrt: return f1("sqrt");
            case Bi::Abs: return f1("abs");
            case Bi::Sign: return f1("sign");
            case Bi::Floor: return f1("floor");
            case Bi::Ceil: return f1("ceil");
            case Bi::Fract: return H ? f1("frac") : M ? f1("fract") : "(" + arg(0) + " - floor(" + arg(0) + "))";
            case Bi::Saturate: return H || M ? f1("saturate") : "clamp(" + arg(0) + ", 0.0, 1.0)";
            // MSL's standard library has no radians() / degrees(): the factor is written out (pi / 180, 180 / pi).
            case Bi::Radians: return M ? "(" + arg(0) + " * 0.0174532925)" : f1("radians");
            case Bi::Degrees: return M ? "(" + arg(0) + " * 57.2957795)" : f1("degrees");
            case Bi::Normalize: return f1("ok_norm");
            case Bi::Atan2: return H || M ? f2("atan2") : f2("atan");
            case Bi::Pow: return f2("pow");
            case Bi::Min: return f2("min");
            case Bi::Max: return f2("max");
            case Bi::Mod: return f2("ok_mod");
            case Bi::Step: return f2("step");
            case Bi::Reflect: return f2("reflect");
            case Bi::Clamp: return f3("clamp");
            case Bi::Mix: return H ? f3("lerp") : f3("mix");
            case Bi::Smoothstep: return f3("ok_smooth");
            case Bi::Length: return f1("length");
            case Bi::Distance: return f2("distance");
            case Bi::Dot: return f2("dot");
            case Bi::Luminance: return "dot(" + arg(0) + ", " + Ty(Type::Vec3) + "(0.2126, 0.7152, 0.0722))";
            case Bi::Cross: return f2("cross");
            case Bi::Noise: return nd.promote == Type::Vec2 ? f1("ok_noise2") : f1("ok_noise3");
            case Bi::Hash: return nd.promote == Type::Vec2 ? f1("ok_hash2") : f1("ok_hash3");
            case Bi::SampleLod: {   // programs only; the level is a float (not widened like the coordinate)
                const std::string tex = Expr(nd.kids[0]), lod = Expr(nd.kids[2]);
                if (M) return tex + ".sample(" + tex + "Sampler, " + arg(1) + ", level(" + lod + "))";
                if (H) return tex + "Texture.SampleLevel(" + tex + "Sampler, " + arg(1) + ", " + lod + ")";
                return "textureLod(" + tex + ", " + arg(1) + ", " + lod + ")";
            }
            case Bi::SampleBias: {   // programs only, fragment stage; the bias is a float (not widened like the coordinate)
                const std::string tex = Expr(nd.kids[0]), bias = Expr(nd.kids[2]);
                if (M) return tex + ".sample(" + tex + "Sampler, " + arg(1) + ", bias(" + bias + "))";
                if (H) return tex + "Texture.SampleBias(" + tex + "Sampler, " + arg(1) + ", " + bias + ")";
                return "texture(" + tex + ", " + arg(1) + ", " + bias + ")";
            }
            case Bi::SampleCmp: {   // programs only; level 0 (a shadow map has one), so any stage and any control flow
                const std::string tex = Expr(nd.kids[0]), ref = Expr(nd.kids[2]);
                if (M) return tex + ".sample_compare(" + tex + "Sampler, " + arg(1) + ", " + ref + ", level(0))";
                if (H) return tex + "Texture.SampleCmpLevelZero(" + tex + "Sampler, " + arg(1) + ", " + ref + ")";
                return "textureLod(" + tex + ", vec3(" + arg(1) + ", " + ref + "), 0.0)";
            }
            case Bi::Sample: {
                const std::string tex = Expr(nd.kids[0]);
                if (m_cp) {
                    if (M) return tex + ".sample(" + tex + "Sampler, " + arg(1) + ")";
                    if (H) return tex + "Texture.Sample(" + tex + "Sampler, " + arg(1) + ")";
                    return "texture(" + tex + ", " + arg(1) + ")";
                }
                const std::string samp = R ? "okS_" + P.syms[(std::size_t)P.nodes[(std::size_t)nd.kids[0]].sym].name : std::string("uSamp");
                if (M) return tex + ".sample(" + samp + ", " + arg(1) + ")";
                return H ? tex + ".Sample(" + samp + ", " + arg(1) + ")" : "texture2D(" + tex + ", " + arg(1) + ")";
            }
            default: break;
        }
        return "0.0";
    }
    void Stmt(int id, int ind, std::string& o) {
        const okay::oshader::Stmt& st = P.stmts[(std::size_t)id];
        const std::string pad((std::size_t)ind * 2, ' ');
        switch (st.k) {
            case SK::Block:
                o += pad + "{\n";
                for (int s : st.list) Stmt(s, ind + 1, o);
                o += pad + "}\n";
                break;
            case SK::Decl: {
                const Symbol& sy = P.syms[(std::size_t)st.sym];
                std::string init;
                if (st.expr >= 0) init = Expr(st.expr);
                else if (sy.type == Type::Bool) init = "false";
                else init = Widen("0.0", Type::Float, sy.type);
                o += pad + Ty(sy.type) + " " + SymName(st.sym) + " = " + init + ";\n";
                break;
            }
            case SK::Assign: {
                std::string lhs = SymName(st.sym);
                if (st.swzN > 0) {
                    static const char xyzw[] = "xyzw";
                    lhs += ".";
                    for (int i = 0; i < st.swzN; ++i) lhs += xyzw[st.swz[i]];
                }
                o += pad + lhs + " " + st.op + " " + Expr(st.expr) + ";\n";
                break;
            }
            case SK::If:
                o += pad + "if (" + Expr(st.expr) + ")\n";
                Stmt(st.a, ind + (P.stmts[(std::size_t)st.a].k == SK::Block ? 0 : 1), o);
                if (st.b >= 0) {
                    o += pad + "else\n";
                    Stmt(st.b, ind + (P.stmts[(std::size_t)st.b].k == SK::Block ? 0 : 1), o);
                }
                break;
            case SK::For: {
                const std::string ctr = "li" + std::to_string(m_loop++);
                o += pad + "for (int " + ctr + " = " + std::to_string(st.from) + "; " + ctr + " < " + std::to_string(st.to) + "; " + ctr + "++) {\n";
                o += pad + "  float " + SymName(st.sym) + " = float(" + ctr + ");\n";
                Stmt(st.a, ind + 1, o);
                o += pad + "}\n";
                break;
            }
            case SK::Discard:
                o += pad + (M ? "discard_fragment();\n" : "discard;\n");
                break;
            case SK::BufStore:
                o += pad + SymName(st.sym) + "[" + BufIndex(st.a) + "] = " + Expr(st.expr) + ";\n";
                break;
            case SK::DrawCmd: {
                // One command = two uint4 (32 bytes, bgfx's indirect stride): indexed {count, instances, first index,
                // base vertex (signed), first instance}, plain {count, instances, first vertex, first instance}.
                const std::string u4 = H || M ? "uint4" : "uvec4", ui = H ? "(uint)" : "uint", ii = H ? "(int)" : "int";
                auto cnt = [&](int k) { return ui + "(max(" + Expr(st.list[(std::size_t)k]) + ", 0.0))"; };
                const std::string buf = SymName(st.sym);
                std::string w[8];
                if (st.op == "indexed") { w[0] = cnt(1); w[1] = cnt(2); w[2] = cnt(3); w[3] = ui + "(" + ii + "(" + Expr(st.list[4]) + "))"; w[4] = cnt(5); }
                else { w[0] = cnt(1); w[1] = cnt(2); w[2] = cnt(3); w[3] = cnt(4); w[4] = "0u"; }
                w[5] = w[6] = w[7] = "0u";
                const std::string at = BufIndex(st.list[0]);
                if (H) {          // raw buffer: two 16-byte stores at command * 32
                    o += pad + buf + ".Store4(" + at + " * 32u, " + u4 + "(" + w[0] + ", " + w[1] + ", " + w[2] + ", " + w[3] + "));\n";
                    o += pad + buf + ".Store4(" + at + " * 32u + 16u, " + u4 + "(" + w[4] + ", " + w[5] + ", " + w[6] + ", " + w[7] + "));\n";
                } else if (M) {   // device uint*: eight words at command * 8
                    for (int k = 0; k < 8; ++k) o += pad + buf + "[" + at + " * 8u + " + std::to_string(k) + "u] = " + w[k] + ";\n";
                } else {
                    o += pad + buf + "[" + at + " * 2u] = " + u4 + "(" + w[0] + ", " + w[1] + ", " + w[2] + ", " + w[3] + ");\n";
                    o += pad + buf + "[" + at + " * 2u + 1u] = " + u4 + "(" + w[4] + ", " + w[5] + ", " + w[6] + ", " + w[7] + ");\n";
                }
                break;
            }
        }
    }
};

// =====================================================================================
// SPIR-V (the RHI's Vulkan device): the same tree as a binary module, through spirv::Module.
// =====================================================================================
// Every variable (locals, loop variables, the surface outputs) is a Function variable that is loaded and stored, so no
// SSA phi is needed; `if` and `for` become structured selections and loops (OpSelectionMerge / OpLoopMerge, SPIR-V 2.11);
// `discard` is OpKill, and statements after it in the same block are never reached, so they are not written. The helper
// functions of the text emitters (ok_mod, ok_smooth, ok_norm, the noise and hash cells) are written inline with the same
// operations in the same order, so the maths matches the GLSL. `!=` on floats is the unordered compare (true for NaN, as
// C and GLSL), the other float compares are ordered.
class SpirvEmitter {
public:
    SpirvEmitter(const Parser& p, const Compiled& c, bool surface) : P(p), C(c), S(surface), M(spirv::ExecModel::Fragment) {}
    /// A program stage, with bgfx's Vulkan binding model (bgfx src/shader.h, renderer_vk.cpp): descriptor set 0; the
    /// stage's uniform block at binding 0 (vertex) or 1 (fragment); texture stage t is a separate image at binding 2 + t
    /// and its sampler at binding 18 + t; attribute i at location i; varying i at location i; colour at location 0.
    SpirvEmitter(const Parser& p, const Compiled& c, const CompiledProgram& cp, Stage st)
        : P(p), C(c), S(false),
          M(st == Stage::Vertex ? spirv::ExecModel::Vertex : st == Stage::Fragment ? spirv::ExecModel::Fragment : spirv::ExecModel::GLCompute),
          m_cp(&cp), m_vert(st == Stage::Vertex), m_comp(st == Stage::Compute) {}

    /// The stage's uniform block (at `blockBinding`) and its textures: image at binding 2 + stage, sampler at 18 + stage.
    void Resources(const ProgramStage& L, std::uint32_t blockBinding) {
        using spirv::BlockMember; using spirv::MemberType;
        std::vector<BlockMember> mem;
        for (const ProgramUniform& u : L.uniforms) {
            if (u.kind == ProgramUniform::Kind::Sampler) continue;
            BlockMember bm{u.name, u.kind == ProgramUniform::Kind::Mat4 ? MemberType::Mat4 : MemberType::Vec4, (std::uint32_t)u.offset, 0};
            if (u.count > 1 || IsArrayUniform(u.name)) bm.count = (std::uint32_t)u.count;
            m_member[u.name] = (std::uint32_t)mem.size();
            mem.push_back(bm);
        }
        if (!mem.empty()) m_ubo = M.UniformBlock(mem, 0, blockBinding, "_Global");
        for (const ProgramUniform& u : L.uniforms) {
            if (u.kind != ProgramUniform::Kind::Sampler) continue;
            const std::uint32_t b = 2u + (std::uint32_t)u.offset;
            m_imgs[u.index] = {M.ImageVar(0, b, (u.name + "Texture").c_str(), u.compare, u.cube), M.SamplerVar(0, b + 16u, (u.name + "Sampler").c_str())};
        }
    }
    /// A compute program: the uniform block at binding 0, textures as in the other stages, buffer i (stage s) a
    /// BufferBlock at binding 2 + s (bgfx's Vulkan model shifts every texture and buffer stage by 2), the workgroup size
    /// as LocalSize, globalId from GlobalInvocationId.
    std::vector<std::uint32_t> RunCompute() {
        using spirv::BlockMember; using spirv::MemberType;
        const CompiledProgram& cp = *m_cp;
        const ProgramStage& L = cp.compute;
        Resources(L, 0u);
        for (std::size_t i = 0; i < cp.buffers.size(); ++i) {
            const ProgramBuffer& b = cp.buffers[i];
            const bool ro = !b.indirect && b.access == ProgramBuffer::Access::Read;
            const bool wo = !b.indirect && b.access == ProgramBuffer::Access::Write;   // indirect: addInstance reads it
            m_bufs[(int)i] = M.StorageBuffer(0, 2u + (std::uint32_t)b.stage, b.indirect ? M.TUVec(4) : M.TVec(4), ro, wo, ("okb_" + b.name).c_str());
        }
        for (int sIdx : P.used[3])
            if (P.syms[(std::size_t)sIdx].kind == SymKind::ComputeIn)
                m_globalId = M.BuiltInVar(spirv::Input, M.TUVec(3), spirv::BuiltInGlobalInvocationId, "gl_GlobalInvocationID");
        M.SetLocalSize((std::uint32_t)cp.localSize[0], (std::uint32_t)cp.localSize[1], (std::uint32_t)cp.localSize[2]);
        M.BeginMain();
        if (P.cbody >= 0) Stmt(P.cbody);
        M.EndMain();
        return M.Finish();
    }
    // A buffer element number: the whole part of a float, never below 0.
    spirv::Id BufIndex(spirv::Id f) { return M.Emit(spirv::OpConvertFToU, M.TUInt(), {Ext(spirv::GlslFMax, M.TFloat(), {f, M.CFloat(0.0f)})}); }

    std::vector<std::uint32_t> RunProgram() {
        using spirv::BlockMember; using spirv::MemberType;
        const CompiledProgram& cp = *m_cp;
        const ProgramStage& L = cp.StageOf(m_vert ? Stage::Vertex : Stage::Fragment);
        Resources(L, m_vert ? 0u : 1u);
        for (std::size_t i = 0; i < cp.buffers.size(); ++i) {   // read buffers, as a compute program's (binding 2 + stage)
            const ProgramBuffer& b = cp.buffers[i];
            if (m_vert ? b.inVertex : b.inFragment)
                m_bufs[(int)i] = M.StorageBuffer(0, 2u + (std::uint32_t)b.stage, M.TVec(4), true, false, ("okb_" + b.name).c_str());
        }
        if (m_vert) {
            for (std::size_t i = 0; i < cp.attributes.size(); ++i)
                m_attr[cp.attributes[i].name] = M.Input(Ty(cp.attributes[i].type), (int)i, cp.attributes[i].name.c_str());
            for (std::size_t i = 0; i < cp.varyings.size(); ++i)
                m_vary[cp.varyings[i].name] = M.Output(Ty(cp.varyings[i].type), (int)i, cp.varyings[i].name.c_str());
            m_clip = M.BuiltInVar(spirv::Output, M.TVec(4), spirv::BuiltInPosition, "gl_Position");
        } else {
            for (std::size_t i = 0; i < cp.varyings.size(); ++i)
                m_vary[cp.varyings[i].name] = M.Input(Ty(cp.varyings[i].type), (int)i, cp.varyings[i].name.c_str());
            for (int sIdx : P.used[2])
                if (P.syms[(std::size_t)sIdx].kind == SymKind::StageIn) m_fragCoord = M.BuiltInVar(spirv::Input, M.TVec(4), spirv::BuiltInFragCoord, "gl_FragCoord");
            if (cp.writesColor) m_color = M.Output(M.TVec(4), 0, "bgfx_FragColor");
        }
        M.BeginMain();
        const int body = m_vert ? P.vbody : P.fbody;
        if (body >= 0) Stmt(body);
        M.EndMain();
        return M.Finish();
    }

    std::vector<std::uint32_t> Run() {
        using spirv::BlockMember; using spirv::MemberType;
        // The uniform block: only what the fragment stage reads, at the host's byte offsets.
        std::vector<BlockMember> mem;
        mem.push_back(BlockMember{"uOkTime", MemberType::Float, S ? 128u : 0u});
        if (S) mem.push_back(BlockMember{"uEye", MemberType::Vec3, 144u});
        m_propBase = (std::uint32_t)mem.size();
        const std::uint32_t propsAt = S ? 160u : 16u;
        for (std::size_t i = 0; i < C.props.size(); ++i) {
            const int w = Width(C.props[i].type);
            const MemberType mt = w == 1 ? MemberType::Float : w == 2 ? MemberType::Vec2 : w == 3 ? MemberType::Vec3 : MemberType::Vec4;
            mem.push_back(BlockMember{"okp_" + C.props[i].name, mt, propsAt + 16u * (std::uint32_t)i});
        }
        m_ubo = M.UniformBlock(mem, spirv::kRhiSet, spirv::kRhiUniformBinding, "okU");
        for (std::size_t i = 0; i < C.textures.size(); ++i)
            m_tex.push_back(M.SampledImage(spirv::kRhiSet, spirv::kRhiFirstTextureBinding + (std::uint32_t)i, ("okt_" + C.textures[i].name).c_str()));
        spirv::Id vUV = 0, vWorld = 0, vN = 0, vCol = 0;
        if (S) {
            vWorld = M.Input(M.TVec(3), 0, "vWorld"); vN = M.Input(M.TVec(3), 1, "vN");
            vUV = M.Input(M.TVec(2), 2, "vUV"); vCol = M.Input(M.TVec(3), 3, "vCol");
        } else {
            vUV = M.Input(M.TVec(2), 0, "vUV");
        }
        const spirv::Id outColor = M.Output(M.TVec(4), 0, "outColor");
        M.BeginMain();
        // Inputs (read-only values made once in the first block) and the outputs' starting values.
        const spirv::Id time = M.Member(m_ubo, 0);
        spirv::Id in[5] = {0, 0, 0, 0, time};   // uv, position, view, vcolor, time (kInputs' order)
        spirv::Id normal0 = 0, albedo0 = 0;
        in[0] = M.Load(vUV);
        if (S) {
            // The surface host's main (SurfaceShader.cpp, kSurfaceFragMain): V and N normalised, with fixed fallbacks.
            const spirv::Id world = M.Load(vWorld);
            const spirv::Id eye = M.Member(m_ubo, 1);
            in[1] = world;
            in[2] = SafeNormalize(M.Bin(spirv::OpFSub, eye, world), {0.0f, 0.0f, 1.0f});
            in[3] = M.Load(vCol);
            normal0 = SafeNormalize(M.Load(vN), {0.0f, 1.0f, 0.0f});
            albedo0 = M.CVec({1.0f, 1.0f, 1.0f});
        } else {
            in[1] = M.CVec({0.0f, 0.0f, 0.0f});
            in[2] = M.CVec({0.0f, 0.0f, 1.0f});
            in[3] = M.CVec({1.0f, 1.0f, 1.0f});
            normal0 = M.CVec({0.0f, 1.0f, 0.0f});
            albedo0 = M.CVec({0.0f, 0.0f, 0.0f});
        }
        for (int i = 0; i < 5; ++i) m_in[i] = in[i];
        const spirv::Id start[7] = {albedo0, M.CVec({0.0f, 0.0f, 0.0f}), M.CFloat(1.0f), normal0, M.CFloat(0.0f), M.CFloat(0.0f), M.CFloat(16.0f)};
        for (int i = 0; i < 7; ++i) {
            m_out[i] = M.LocalVar(Ty(kOutputs[i].type), (std::string("s_") + kOutputs[i].name).c_str());
            M.Store(m_out[i], start[i]);
        }
        for (std::size_t i = 0; i < C.props.size(); ++i) m_prop.push_back(M.Member(m_ubo, m_propBase + (std::uint32_t)i));
        if (P.body >= 0) Stmt(P.body);
        if (M.BlockOpen()) {
            const spirv::Id rgb = M.Bin(spirv::OpFAdd, M.Load(m_out[0]), M.Load(m_out[1]));
            M.Store(outColor, M.Construct(M.TVec(4), {rgb, M.Load(m_out[2])}));
        }
        M.EndMain();
        return M.Finish();
    }

private:
    const Parser& P;
    const Compiled& C;
    bool S;   // the surface host (else the pass host)
    spirv::Module M;
    spirv::Id m_ubo = 0;
    std::uint32_t m_propBase = 0;
    std::vector<spirv::Id> m_tex, m_prop;
    spirv::Id m_in[5] = {}, m_out[7] = {};
    std::unordered_map<int, spirv::Id> m_vars;   // local / loop symbol -> its Function variable
    // Program stages.
    const CompiledProgram* m_cp = nullptr;
    bool m_vert = false;
    bool m_comp = false;
    std::unordered_map<std::string, std::uint32_t> m_member;      // uniform name -> block member
    std::unordered_map<int, std::pair<spirv::Id, spirv::Id>> m_imgs;   // texture index -> image and sampler variables
    std::unordered_map<int, spirv::Id> m_bufs;                          // compute buffer index -> its variable
    spirv::Id m_globalId = 0;
    std::unordered_map<std::string, spirv::Id> m_attr, m_vary;
    spirv::Id m_clip = 0, m_color = 0, m_fragCoord = 0;
    bool IsArrayUniform(const std::string& name) const {
        for (int u : P.uniformSyms) if (P.syms[(std::size_t)u].name == name) return P.syms[(std::size_t)u].arrayLen > 0;
        return false;
    }
    spirv::Id UniformValue(const std::string& name) {
        auto it = m_member.find(name);
        return it == m_member.end() || !m_ubo ? M.CFloat(0.0f) : M.Member(m_ubo, it->second);
    }

    spirv::Id Ty(Type t) { return t == Type::Bool ? M.TBool() : t == Type::Mat4 ? M.TMat4() : M.TVec(Width(t)); }
    spirv::Id Scalar(float v, int n) { return M.Splat(M.CFloat(v), n); }   // v in every component (a float for n = 1)
    spirv::Id Widen(spirv::Id v, Type from, Type to) { return from == Type::Float && to != Type::Float ? M.Splat(v, Width(to)) : v; }
    spirv::Id Ext(spirv::Glsl g, spirv::Id rt, std::vector<spirv::Id> a) { return M.Ext(g, rt, a); }

    // ok_norm / the host's normalisation: l = length(v); l > 1e-20 ? v / l : fallback.
    spirv::Id SafeNormalize(spirv::Id v, const std::vector<float>& fallback) {
        const int n = M.Width(M.TypeOf(v));
        const spirv::Id l = Ext(spirv::GlslLength, M.TFloat(), {v});
        const spirv::Id ok = M.Cmp(spirv::OpFOrdGreaterThan, l, M.CFloat(1e-20f));
        return M.Select(ok, M.Bin(spirv::OpFDiv, v, M.Splat(l, n)), M.CVec(fallback));
    }
    spirv::Id Mod(spirv::Id a, spirv::Id b) {   // ok_mod: a - b * floor(a / b)
        const spirv::Id q = Ext(spirv::GlslFloor, M.TypeOf(a), {M.Bin(spirv::OpFDiv, a, b)});
        return M.Bin(spirv::OpFSub, a, M.Bin(spirv::OpFMul, b, q));
    }
    spirv::Id Smooth(spirv::Id a, spirv::Id b, spirv::Id x) {   // ok_smooth: t = clamp((x - a) / (b - a), 0, 1); t * t * (3 - 2 t)
        const int n = M.Width(M.TypeOf(x));
        const spirv::Id t = Ext(spirv::GlslFClamp, M.TypeOf(x), {M.Bin(spirv::OpFDiv, M.Bin(spirv::OpFSub, x, a), M.Bin(spirv::OpFSub, b, a)),
                                                                Scalar(0.0f, n), Scalar(1.0f, n)});
        return M.Bin(spirv::OpFMul, M.Bin(spirv::OpFMul, t, t), M.Bin(spirv::OpFSub, Scalar(3.0f, n), Times(t, M.CFloat(2.0f))));
    }
    spirv::Id Times(spirv::Id v, spirv::Id s) {   // a vector (or float) times a float
        if (M.Width(M.TypeOf(v)) == 1) return M.Bin(spirv::OpFMul, v, s);
        return M.Emit(spirv::OpVectorTimesScalar, M.TypeOf(v), {v, s});
    }
    spirv::Id Perm(spirv::Id x) {   // ok_perm: ok_mod((x * 29 + 7) * x, 251)
        const spirv::Id y = M.Bin(spirv::OpFMul, M.Bin(spirv::OpFAdd, M.Bin(spirv::OpFMul, x, M.CFloat(29.0f)), M.CFloat(7.0f)), x);
        return Mod(y, M.CFloat(251.0f));
    }
    spirv::Id Cell(spirv::Id c, int n) {   // ok_cell2 / ok_cell3
        c = Mod(c, Scalar(251.0f, n));
        spirv::Id h = Perm(M.Extract(c, 0));
        for (int k = 1; k < n; ++k) h = Perm(M.Bin(spirv::OpFAdd, h, M.Extract(c, (std::uint32_t)k)));
        return h;
    }
    spirv::Id Lerp1(spirv::Id a, spirv::Id b, spirv::Id t) { return M.Bin(spirv::OpFAdd, a, M.Bin(spirv::OpFMul, M.Bin(spirv::OpFSub, b, a), t)); }
    spirv::Id Noise(spirv::Id p, int n) {   // ok_noise2 / ok_noise3
        const spirv::Id i = Ext(spirv::GlslFloor, M.TypeOf(p), {p});
        const spirv::Id f = M.Bin(spirv::OpFSub, p, i);
        const spirv::Id u = M.Bin(spirv::OpFMul, M.Bin(spirv::OpFMul, f, f), M.Bin(spirv::OpFSub, Scalar(3.0f, n), Times(f, M.CFloat(2.0f))));
        auto corner = [&](float x, float y, float z) {
            if (x == 0.0f && y == 0.0f && z == 0.0f) return Cell(i, n);
            std::vector<float> o = {x, y};
            if (n == 3) o.push_back(z);
            return Cell(M.Bin(spirv::OpFAdd, i, M.CVec(o)), n);
        };
        const spirv::Id ux = M.Extract(u, 0), uy = M.Extract(u, 1);
        const spirv::Id a = corner(0, 0, 0), b = corner(1, 0, 0), c = corner(0, 1, 0), d = corner(1, 1, 0);
        spirv::Id r = Lerp1(Lerp1(a, b, ux), Lerp1(c, d, ux), uy);
        if (n == 3) {
            const spirv::Id e = corner(0, 0, 1), f1 = corner(1, 0, 1), g = corner(0, 1, 1), h = corner(1, 1, 1);
            const spirv::Id hi = Lerp1(Lerp1(e, f1, ux), Lerp1(g, h, ux), uy);
            r = Lerp1(r, hi, M.Extract(u, 2));
        }
        return M.Bin(spirv::OpFDiv, r, M.CFloat(251.0f));
    }

    spirv::Id SymValue(int s) {
        const Symbol& sy = P.syms[(std::size_t)s];
        switch (sy.kind) {
            case SymKind::Input: return m_in[sy.index];
            case SymKind::Output: return M.Load(m_out[sy.index]);
            case SymKind::Property:
                if (m_cp) {   // a vec4 member, read as the property's own type
                    const spirv::Id v = UniformValue("okp_" + sy.name);
                    const int w = Width(sy.type);
                    if (w == 4) return v;
                    if (w == 1) return M.Extract(v, 0);
                    std::vector<std::uint32_t> c; for (int i = 0; i < w; ++i) c.push_back((std::uint32_t)i);
                    return M.Shuffle(v, v, c);
                }
                return m_prop[(std::size_t)sy.index];
            case SymKind::Texture: return 0;
            case SymKind::Uniform: return UniformValue(sy.name);
            case SymKind::Define: return M.CFloat(sy.value);
            case SymKind::Attribute: { auto it = m_attr.find(sy.name); return it == m_attr.end() ? Scalar(0.0f, Width(sy.type)) : M.Load(it->second); }
            case SymKind::Varying: { auto it = m_vary.find(sy.name); return it == m_vary.end() ? Scalar(0.0f, Width(sy.type)) : M.Load(it->second); }
            case SymKind::StageIn: return m_fragCoord ? M.Load(m_fragCoord) : Scalar(0.0f, 4);
            case SymKind::StageOut: { const spirv::Id v = sy.index == 0 ? m_clip : m_color; return v ? M.Load(v) : Scalar(0.0f, 4); }
            case SymKind::ComputeIn: return m_globalId ? M.Emit(spirv::OpConvertUToF, M.TVec(3), {M.Load(m_globalId)}) : Scalar(0.0f, 3);
            default: {
                auto it = m_vars.find(s);
                if (it == m_vars.end()) return sy.type == Type::Mat4 ? M.Construct(M.TMat4(), std::vector<spirv::Id>(4, Scalar(0.0f, 4))) : Scalar(0.0f, Width(sy.type));
                return M.Load(it->second);
            }
        }
    }
    spirv::Id SymPtr(int s) {
        const Symbol& sy = P.syms[(std::size_t)s];
        if (sy.kind == SymKind::Output) return m_out[sy.index];
        if (sy.kind == SymKind::Varying) { auto it = m_vary.find(sy.name); return it == m_vary.end() ? 0 : it->second; }
        if (sy.kind == SymKind::StageOut) return sy.index == 0 ? m_clip : m_color;
        auto it = m_vars.find(s);
        return it == m_vars.end() ? 0 : it->second;
    }

    spirv::Id Expr(int n) {
        const Node& nd = P.nodes[(std::size_t)n];
        auto kidT = [&](int i) { return P.nodes[(std::size_t)nd.kids[i]].t; };
        switch (nd.k) {
            case NK::Num: return M.CFloat(nd.num);
            case NK::Bool: return M.CBool(nd.num != 0.0f);
            case NK::Var: return SymValue(nd.sym);
            case NK::Neg: return M.Neg(Expr(nd.kids[0]));
            case NK::Not: return M.Not(Expr(nd.kids[0]));
            case NK::Bin: {
                const spirv::Id a = Expr(nd.kids[0]), b = Expr(nd.kids[1]);
                const Type ta = kidT(0), tb = kidT(1);
                const std::string& o = nd.op;
                if (o == "&&") return M.Bin(spirv::OpLogicalAnd, a, b);
                if (o == "||") return M.Bin(spirv::OpLogicalOr, a, b);
                if (o == "==") return ta == Type::Bool ? M.Emit(spirv::OpLogicalEqual, M.TBool(), {a, b}) : M.Cmp(spirv::OpFOrdEqual, a, b);
                if (o == "!=") return ta == Type::Bool ? M.Emit(spirv::OpLogicalNotEqual, M.TBool(), {a, b}) : M.Cmp(spirv::OpFUnordNotEqual, a, b);
                if (o == "<") return M.Cmp(spirv::OpFOrdLessThan, a, b);
                if (o == ">") return M.Cmp(spirv::OpFOrdGreaterThan, a, b);
                if (o == "<=") return M.Cmp(spirv::OpFOrdLessThanEqual, a, b);
                if (o == ">=") return M.Cmp(spirv::OpFOrdGreaterThanEqual, a, b);
                if (ta == Type::Mat4) return tb == Type::Mat4 ? M.MatTimesMat(a, b) : M.MatTimesVec(a, b);
                if (o == "*" && ta != tb) return ta == Type::Float ? Times(b, a) : Times(a, b);   // float * vector is commutative
                const spirv::Id wa = Widen(a, ta, nd.t), wb = Widen(b, tb, nd.t);
                const spirv::Op op = o == "+" ? spirv::OpFAdd : o == "-" ? spirv::OpFSub : o == "*" ? spirv::OpFMul : spirv::OpFDiv;
                return M.Bin(op, wa, wb);
            }
            case NK::Cond: {
                const spirv::Id c = Expr(nd.kids[0]), a = Expr(nd.kids[1]), b = Expr(nd.kids[2]);
                return M.Select(c, a, b);
            }
            case NK::Swz: {
                const spirv::Id v = Expr(nd.kids[0]);
                std::vector<std::uint32_t> comps;
                for (int i = 0; i < nd.swzN; ++i) comps.push_back(nd.swz[i]);
                return M.Shuffle(v, v, comps);
            }
            case NK::Ctor: {
                if (nd.nk == 1 && kidT(0) == Type::Float) return Widen(Expr(nd.kids[0]), Type::Float, nd.t);
                std::vector<spirv::Id> parts;
                for (int i = 0; i < nd.nk; ++i) parts.push_back(Expr(nd.kids[i]));
                return M.Construct(Ty(nd.t), parts);
            }
            case NK::Call: return Call(nd);
            case NK::BufLoad: {
                auto it = m_bufs.find(P.syms[(std::size_t)nd.sym].index);
                if (it == m_bufs.end()) return Scalar(0.0f, 4);
                return M.Load(M.BufferElement(it->second, BufIndex(Expr(nd.kids[0]))));
            }
            case NK::Index: {
                const Node& ix = P.nodes[(std::size_t)nd.kids[0]];
                spirv::Id i = 0;
                if (nd.op == "clamp")
                    i = M.Ext(spirv::GlslSClamp, M.TInt(), {M.FloatToInt(Expr(nd.kids[0])), M.CInt(0), M.CInt(P.syms[(std::size_t)nd.sym].arrayLen - 1)});
                else i = ix.k == NK::Num ? M.CInt((std::int32_t)ix.num) : M.FloatToInt(SymValue(ix.sym));
                auto it = m_member.find(P.syms[(std::size_t)nd.sym].name);
                if (it == m_member.end() || !m_ubo) return Scalar(0.0f, 4);
                return M.MemberElement(m_ubo, it->second, i);
            }
        }
        return M.CFloat(0.0f);
    }

    spirv::Id Call(const Node& nd) {
        if (nd.bi == Bi::AddInstance) {   // OpAtomicIAdd on the command's instance count (element 2 * cmd, component 1)
            auto it = m_bufs.find(P.syms[(std::size_t)nd.sym].index);
            if (it == m_bufs.end()) return M.CFloat(0.0f);
            const spirv::Id at = M.Emit(spirv::OpIMul, M.TUInt(), {BufIndex(Expr(nd.kids[0])), M.CUInt(2)});
            const spirv::Id old = M.AtomicAddOne(M.BufferComponent(it->second, at, 1));
            return M.Emit(spirv::OpConvertUToF, M.TFloat(), {old});
        }
        const Type pt = nd.promote;
        const int pw = Width(pt);
        const spirv::Id rt = Ty(pt);
        auto arg = [&](int i) { return Widen(Expr(nd.kids[i]), P.nodes[(std::size_t)nd.kids[i]].t, pt); };
        auto e1 = [&](spirv::Glsl g) { return Ext(g, rt, {arg(0)}); };
        auto e2 = [&](spirv::Glsl g) { const spirv::Id a = arg(0), b = arg(1); return Ext(g, rt, {a, b}); };
        auto e3 = [&](spirv::Glsl g) { const spirv::Id a = arg(0), b = arg(1), c = arg(2); return Ext(g, rt, {a, b, c}); };
        switch (nd.bi) {
            case Bi::Sin: return e1(spirv::GlslSin);
            case Bi::Cos: return e1(spirv::GlslCos);
            case Bi::Tan: return e1(spirv::GlslTan);
            case Bi::Asin: return e1(spirv::GlslAsin);
            case Bi::Acos: return e1(spirv::GlslAcos);
            case Bi::Atan: return e1(spirv::GlslAtan);
            case Bi::Exp: return e1(spirv::GlslExp);
            case Bi::Log: return e1(spirv::GlslLog);
            case Bi::Exp2: return e1(spirv::GlslExp2);
            case Bi::Log2: return e1(spirv::GlslLog2);
            case Bi::Sqrt: return e1(spirv::GlslSqrt);
            case Bi::Abs: return e1(spirv::GlslFAbs);
            case Bi::Sign: return e1(spirv::GlslFSign);
            case Bi::Floor: return e1(spirv::GlslFloor);
            case Bi::Ceil: return e1(spirv::GlslCeil);
            case Bi::Fract: return e1(spirv::GlslFract);   // x - floor(x), the GLSL text's own form
            case Bi::Saturate: return Ext(spirv::GlslFClamp, rt, {arg(0), Scalar(0.0f, pw), Scalar(1.0f, pw)});
            case Bi::Radians: return e1(spirv::GlslRadians);
            case Bi::Degrees: return e1(spirv::GlslDegrees);
            case Bi::Normalize: {   // ok_norm: l > 1e-20 ? v / l : v * 0
                const spirv::Id v = arg(0);
                const spirv::Id l = Ext(spirv::GlslLength, M.TFloat(), {v});
                const spirv::Id ok = M.Cmp(spirv::OpFOrdGreaterThan, l, M.CFloat(1e-20f));
                return M.Select(ok, M.Bin(spirv::OpFDiv, v, M.Splat(l, pw)), Times(v, M.CFloat(0.0f)));
            }
            case Bi::Atan2: return e2(spirv::GlslAtan2);
            case Bi::Pow: return e2(spirv::GlslPow);
            case Bi::Min: return e2(spirv::GlslFMin);
            case Bi::Max: return e2(spirv::GlslFMax);
            case Bi::Mod: { const spirv::Id a = arg(0), b = arg(1); return Mod(a, b); }
            case Bi::Step: return e2(spirv::GlslStep);
            case Bi::Reflect: return e2(spirv::GlslReflect);
            case Bi::Clamp: return e3(spirv::GlslFClamp);
            case Bi::Mix: return e3(spirv::GlslFMix);
            case Bi::Smoothstep: { const spirv::Id a = arg(0), b = arg(1), x = arg(2); return Smooth(a, b, x); }
            case Bi::Length: return Ext(spirv::GlslLength, M.TFloat(), {arg(0)});
            case Bi::Distance: { const spirv::Id a = arg(0), b = arg(1); return Ext(spirv::GlslDistance, M.TFloat(), {a, b}); }
            case Bi::Dot: {
                const spirv::Id a = arg(0), b = arg(1);
                return pw == 1 ? M.Bin(spirv::OpFMul, a, b) : M.Emit(spirv::OpDot, M.TFloat(), {a, b});
            }
            case Bi::Luminance: return M.Emit(spirv::OpDot, M.TFloat(), {arg(0), M.CVec({0.2126f, 0.7152f, 0.0722f})});
            case Bi::Cross: return e2(spirv::GlslCross);
            case Bi::Noise: return Noise(arg(0), pw);
            case Bi::Hash: return M.Bin(spirv::OpFDiv, Cell(Ext(spirv::GlslFloor, rt, {arg(0)}), pw), M.CFloat(251.0f));
            case Bi::Sample: case Bi::SampleLod: case Bi::SampleBias: {
                const int slot = P.syms[(std::size_t)P.nodes[(std::size_t)nd.kids[0]].sym].index;
                const spirv::Id uv = arg(1);
                if (m_cp) {
                    auto it = m_imgs.find(slot);
                    if (it == m_imgs.end()) return Scalar(0.0f, 4);
                    if (nd.bi == Bi::SampleBias) return M.SampleSeparate(it->second.first, it->second.second, uv, 0, Expr(nd.kids[2]));
                    const spirv::Id lod = nd.bi == Bi::SampleLod ? Expr(nd.kids[2]) : 0;
                    return M.SampleSeparate(it->second.first, it->second.second, uv, lod);
                }
                return M.Sample(m_tex[(std::size_t)slot], uv);
            }
            case Bi::SampleCmp: {   // programs only (m_cp)
                const int slot = P.syms[(std::size_t)P.nodes[(std::size_t)nd.kids[0]].sym].index;
                auto it = m_imgs.find(slot);
                if (it == m_imgs.end()) return M.CFloat(1.0f);
                return M.SampleCompare(it->second.first, it->second.second, arg(1), Expr(nd.kids[2]));
            }
            default: break;
        }
        return M.CFloat(0.0f);
    }

    void Stmt(int id) {
        if (!M.BlockOpen()) return;   // after a discard: never reached
        const okay::oshader::Stmt& st = P.stmts[(std::size_t)id];
        switch (st.k) {
            case SK::Block:
                for (int s : st.list) { if (!M.BlockOpen()) break; Stmt(s); }
                break;
            case SK::Decl: {
                const Symbol& sy = P.syms[(std::size_t)st.sym];
                const spirv::Id var = M.LocalVar(Ty(sy.type), ("l_" + sy.name).c_str());
                m_vars[st.sym] = var;
                spirv::Id init = 0;
                if (st.expr >= 0) init = Expr(st.expr);
                else init = sy.type == Type::Bool ? M.CBool(false) : Scalar(0.0f, Width(sy.type));
                M.Store(var, init);
                break;
            }
            case SK::Assign: {
                const Symbol& sy = P.syms[(std::size_t)st.sym];
                const spirv::Id ptr = SymPtr(st.sym);
                if (!ptr) break;
                const spirv::Id v = Expr(st.expr);
                const int vw = Width(P.nodes[(std::size_t)st.expr].t);
                const int tw = st.swzN > 0 ? st.swzN : Width(sy.type);
                std::vector<std::uint32_t> comps;
                for (int i = 0; i < st.swzN; ++i) comps.push_back(st.swz[i]);
                spirv::Id src = v;
                if (st.op != "=") {   // x op= v  ->  x = x op v
                    const spirv::Id full = M.Load(ptr);
                    const spirv::Id cur = st.swzN > 0 ? M.Shuffle(full, full, comps) : full;
                    if (st.op == "*=" && vw == 1 && tw > 1) src = Times(cur, v);
                    else {
                        const spirv::Id w = vw == 1 && tw > 1 ? M.Splat(v, tw) : v;
                        const spirv::Op op = st.op == "+=" ? spirv::OpFAdd : st.op == "-=" ? spirv::OpFSub : st.op == "*=" ? spirv::OpFMul : spirv::OpFDiv;
                        src = M.Bin(op, cur, w);
                    }
                }
                if (st.swzN > 0) {
                    const spirv::Id full = M.Load(ptr);
                    const int fw = Width(sy.type);
                    if (st.swzN == 1) {
                        src = M.Emit(spirv::OpCompositeInsert, M.TypeOf(full), {src, full, comps[0]});
                    } else {
                        std::vector<std::uint32_t> pick;
                        for (int c = 0; c < fw; ++c) {
                            std::uint32_t from = (std::uint32_t)c;
                            for (int j = 0; j < st.swzN; ++j) if (comps[(std::size_t)j] == (std::uint32_t)c) from = (std::uint32_t)(fw + j);
                            pick.push_back(from);
                        }
                        src = M.Shuffle(full, src, pick);
                    }
                }
                M.Store(ptr, src);
                break;
            }
            case SK::If: {
                const spirv::Id c = Expr(st.expr);
                const spirv::Id thenL = M.NewLabel(), merge = M.NewLabel(), elseL = st.b >= 0 ? M.NewLabel() : merge;
                M.SelectionMerge(merge);
                M.BranchIf(c, thenL, elseL);
                M.StartBlock(thenL);
                Stmt(st.a);
                M.Branch(merge);
                if (st.b >= 0) {
                    M.StartBlock(elseL);
                    Stmt(st.b);
                    M.Branch(merge);
                }
                M.StartBlock(merge);
                break;
            }
            case SK::For: {
                // for (int i = from; i < to; i++) { float var = float(i); body }, as the GLSL text writes it.
                const spirv::Id counter = M.LocalVar(M.TInt(), "li");
                const spirv::Id var = M.LocalVar(M.TFloat(), ("l_" + P.syms[(std::size_t)st.sym].name).c_str());
                m_vars[st.sym] = var;
                M.Store(counter, M.CInt(st.from));
                const spirv::Id header = M.NewLabel(), cond = M.NewLabel(), body = M.NewLabel(), cont = M.NewLabel(), merge = M.NewLabel();
                M.Branch(header);
                M.StartBlock(header);
                M.LoopMerge(merge, cont);
                M.Branch(cond);
                M.StartBlock(cond);
                const spirv::Id more = M.Emit(spirv::OpSLessThan, M.TBool(), {M.Load(counter), M.CInt(st.to)});
                M.BranchIf(more, body, merge);
                M.StartBlock(body);
                M.Store(var, M.Emit(spirv::OpConvertSToF, M.TFloat(), {M.Load(counter)}));
                Stmt(st.a);
                M.Branch(cont);
                M.StartBlock(cont);
                M.Store(counter, M.Emit(spirv::OpIAdd, M.TInt(), {M.Load(counter), M.CInt(1)}));
                M.Branch(header);
                M.StartBlock(merge);
                break;
            }
            case SK::Discard: M.Kill(); break;
            case SK::BufStore: {
                auto it = m_bufs.find(P.syms[(std::size_t)st.sym].index);
                if (it == m_bufs.end()) break;
                const spirv::Id idx = BufIndex(Expr(st.a));
                M.Store(M.BufferElement(it->second, idx), Expr(st.expr));
                break;
            }
            case SK::DrawCmd: {   // two uvec4 per command (bgfx's 32-byte indirect stride); see the text emitter
                auto it = m_bufs.find(P.syms[(std::size_t)st.sym].index);
                if (it == m_bufs.end()) break;
                auto cnt = [&](int k) { return BufIndex(Expr(st.list[(std::size_t)k])); };
                const spirv::Id at = M.Emit(spirv::OpIMul, M.TUInt(), {BufIndex(Expr(st.list[0])), M.CUInt(2)});
                const spirv::Id at1 = M.Emit(spirv::OpIAdd, M.TUInt(), {at, M.CUInt(1)});
                const spirv::Id z = M.CUInt(0);
                spirv::Id a = 0, b = 0;
                if (st.op == "indexed") {
                    const spirv::Id bv = M.Emit(spirv::OpBitcast, M.TUInt(), {M.Emit(spirv::OpConvertFToS, M.TInt(), {Expr(st.list[4])})});
                    a = M.Construct(M.TUVec(4), {cnt(1), cnt(2), cnt(3), bv});
                    b = M.Construct(M.TUVec(4), {cnt(5), z, z, z});
                } else {
                    a = M.Construct(M.TUVec(4), {cnt(1), cnt(2), cnt(3), cnt(4)});
                    b = M.Construct(M.TUVec(4), {z, z, z, z});
                }
                M.Store(M.BufferElement(it->second, at), a);
                M.Store(M.BufferElement(it->second, at1), b);
                break;
            }
        }
    }
};

} // namespace

// =====================================================================================
// CPU register program
// =====================================================================================
enum class Op : std::uint8_t {
    Mov, Swz, StSwz, Add, Sub, Mul, Div, Neg, Not, Lt, Gt, Le, Ge, Eq, Ne, And, Or, Sel,
    Sin, Cos, Tan, Asin, Acos, Atan, Exp, Log, Exp2, Log2, Sqrt, Abs, Sign, Floor, Ceil, Fract, Saturate, Radians, Degrees,
    Norm, Atan2, Pow, Min, Max, Mod, Step, Reflect, Clamp, Mix, Smooth, Length, Dist, Dot, Luma, Cross,
    Noise2, Noise3, Hash2, Hash3, Sample, Jmp, Jz, Discard, End,
};
struct Ins {
    Op op = Op::End;
    std::uint8_t n = 1;      // components
    std::uint8_t bc = 0;     // bit 0/1/2: operand a/b/c is a scalar broadcast to n
    std::uint8_t ex = 0;     // swizzle (2 bits per component) / texture slot
    std::uint16_t d = 0, a = 0, b = 0, c = 0;
};
struct CpuProgram {
    std::vector<Ins> code;
    std::vector<float> consts;   // copied to regs[constBase..]
    int constBase = 0;
    int regCount = 0;
    int propCount = 0;
};

namespace {

constexpr std::uint16_t kConstFlag = 0x8000;

class CpuGen {
public:
    CpuGen(Parser& p, const Compiled& c) : P(p), C(c) {}
    std::shared_ptr<CpuProgram> Run(std::vector<Diagnostic>& errs) {
        auto prog = std::make_shared<CpuProgram>();
        m_prog = prog.get();
        m_top = kInputSlots + kOutputSlots + 4 * (int)C.props.size();
        m_peak = m_top;
        prog->propCount = (int)C.props.size();
        try {
            if (P.body >= 0) Stmt(P.body);
        } catch (const Fail&) {
            errs.push_back(m_err);
            return nullptr;
        }
        Emit(Op::End, 1, 0, 0, 0, 0);
        prog->constBase = m_peak;
        prog->regCount = m_peak + (int)prog->consts.size();
        for (Ins& in : prog->code) {
            auto fix = [&](std::uint16_t& r) { if (r & kConstFlag) r = (std::uint16_t)(prog->constBase + (r & ~kConstFlag)); };
            if (in.op == Op::Jmp || in.op == Op::Jz) { fix(in.a); continue; }   // d is a code address
            fix(in.a); fix(in.b); fix(in.c);
        }
        return prog;
    }
private:
    Parser& P;
    const Compiled& C;
    CpuProgram* m_prog = nullptr;
    int m_top = 0, m_peak = 0;
    Diagnostic m_err;

    [[noreturn]] void Fail2(int line, int col, const std::string& m) { m_err = {line, col, m}; throw Fail{}; }
    int Alloc(int n, int line, int col) {
        const int r = m_top;
        m_top += n;
        if (m_top > kMaxRegs) Fail2(line, col, "shader is too big: too many values (at most " + std::to_string(kMaxRegs) + " numbers)");
        if (m_top > m_peak) m_peak = m_top;
        return r;
    }
    std::uint16_t Const(float v, int line, int col) {
        auto& k = m_prog->consts;
        for (std::size_t i = 0; i < k.size(); ++i) if (std::memcmp(&k[i], &v, sizeof v) == 0) return (std::uint16_t)(kConstFlag | i);
        if ((int)k.size() >= kMaxConsts) Fail2(line, col, "shader is too big: too many constants");
        k.push_back(v);
        return (std::uint16_t)(kConstFlag | (k.size() - 1));
    }
    int Emit(Op op, int n, int d, int a, int b, int c, std::uint8_t bc = 0, std::uint8_t ex = 0) {
        Ins in; in.op = op; in.n = (std::uint8_t)n; in.d = (std::uint16_t)d; in.a = (std::uint16_t)a; in.b = (std::uint16_t)b; in.c = (std::uint16_t)c;
        in.bc = bc; in.ex = ex;
        m_prog->code.push_back(in);
        if (m_prog->code.size() > 60000) Fail2(1, 1, "shader is too big: too much code");
        return (int)m_prog->code.size() - 1;
    }
    int SymSlot(int s) {
        Symbol& sy = P.syms[(std::size_t)s];
        switch (sy.kind) {
            case SymKind::Input: return InputSlot(sy.index);
            case SymKind::Output: return OutputSlot(sy.index);
            case SymKind::Property: return kInputSlots + kOutputSlots + 4 * sy.index;
            default: return sy.slot;
        }
    }
    // Value of expression n: its register (a variable's own slot, a constant, or a new temporary).
    int Expr(int n) {
        const Node& nd = P.nodes[(std::size_t)n];
        const int w = Width(nd.t);
        auto kid = [&](int i) { return Expr(nd.kids[i]); };
        auto kidW = [&](int i) { return Width(P.nodes[(std::size_t)nd.kids[i]].t); };
        switch (nd.k) {
            case NK::Num: case NK::Bool: return Const(nd.num, nd.line, nd.col);
            case NK::Var: return SymSlot(nd.sym);
            case NK::Neg: { const int a = kid(0); const int d = Alloc(w, nd.line, nd.col); Emit(Op::Neg, w, d, a, 0, 0); return d; }
            case NK::Not: { const int a = kid(0); const int d = Alloc(1, nd.line, nd.col); Emit(Op::Not, 1, d, a, 0, 0); return d; }
            case NK::Bin: {
                const int a = kid(0), b = kid(1);
                const int wa = kidW(0), wb = kidW(1);
                const int d = Alloc(w, nd.line, nd.col);
                static const struct { const char* s; Op op; } map[] = {
                    {"+", Op::Add}, {"-", Op::Sub}, {"*", Op::Mul}, {"/", Op::Div}, {"<", Op::Lt}, {">", Op::Gt}, {"<=", Op::Le},
                    {">=", Op::Ge}, {"==", Op::Eq}, {"!=", Op::Ne}, {"&&", Op::And}, {"||", Op::Or}};
                Op op = Op::Add;
                for (const auto& m : map) if (nd.op == m.s) op = m.op;
                const int n2 = std::max(wa, wb);
                Emit(op, n2, d, a, b, 0, (std::uint8_t)((wa == 1 && n2 > 1 ? 1 : 0) | (wb == 1 && n2 > 1 ? 2 : 0)));
                return d;
            }
            case NK::Cond: {
                const int c = kid(0), a = kid(1), b = kid(2);
                const int d = Alloc(w, nd.line, nd.col);
                Emit(Op::Sel, w, d, c, a, b);
                return d;
            }
            case NK::Swz: {
                const int a = kid(0);
                const int d = Alloc(w, nd.line, nd.col);
                std::uint8_t ex = 0;
                for (int i = 0; i < nd.swzN; ++i) ex |= (std::uint8_t)(nd.swz[i] << (2 * i));
                Emit(Op::Swz, nd.swzN, d, a, 0, 0, 0, ex);
                return d;
            }
            case NK::Ctor: {
                const int d = Alloc(w, nd.line, nd.col);
                if (nd.nk == 1 && kidW(0) == 1) { const int a = kid(0); Emit(Op::Mov, w, d, a, 0, 0, 1); return d; }
                int at = d;
                for (int i = 0; i < nd.nk; ++i) { const int a = kid(i); const int kw = kidW(i); Emit(Op::Mov, kw, at, a, 0, 0); at += kw; }
                return d;
            }
            case NK::Call: return Call(nd);
            case NK::Index: case NK::BufLoad: break;   // programs only (never in a surface)
        }
        return Const(0.0f, nd.line, nd.col);
    }
    int Call(const Node& nd) {
        const int pw = Width(nd.promote);
        const int w = Width(nd.t);
        int r[3] = {0, 0, 0};
        std::uint8_t bc = 0;
        const int first = nd.bi == Bi::Sample ? 1 : 0;
        for (int i = first; i < nd.nk; ++i) {
            r[i] = Expr(nd.kids[i]);
            if (Width(P.nodes[(std::size_t)nd.kids[i]].t) == 1 && pw > 1) bc |= (std::uint8_t)(1 << i);
        }
        const int d = Alloc(std::max(w, 1), nd.line, nd.col);
        Op op = Op::Mov;
        switch (nd.bi) {
            case Bi::Sin: op = Op::Sin; break; case Bi::Cos: op = Op::Cos; break; case Bi::Tan: op = Op::Tan; break;
            case Bi::Asin: op = Op::Asin; break; case Bi::Acos: op = Op::Acos; break; case Bi::Atan: op = Op::Atan; break;
            case Bi::Exp: op = Op::Exp; break; case Bi::Log: op = Op::Log; break; case Bi::Exp2: op = Op::Exp2; break;
            case Bi::Log2: op = Op::Log2; break; case Bi::Sqrt: op = Op::Sqrt; break; case Bi::Abs: op = Op::Abs; break;
            case Bi::Sign: op = Op::Sign; break; case Bi::Floor: op = Op::Floor; break; case Bi::Ceil: op = Op::Ceil; break;
            case Bi::Fract: op = Op::Fract; break; case Bi::Saturate: op = Op::Saturate; break; case Bi::Radians: op = Op::Radians; break;
            case Bi::Degrees: op = Op::Degrees; break; case Bi::Normalize: op = Op::Norm; break; case Bi::Atan2: op = Op::Atan2; break;
            case Bi::Pow: op = Op::Pow; break; case Bi::Min: op = Op::Min; break; case Bi::Max: op = Op::Max; break;
            case Bi::Mod: op = Op::Mod; break; case Bi::Step: op = Op::Step; break; case Bi::Reflect: op = Op::Reflect; break;
            case Bi::Clamp: op = Op::Clamp; break; case Bi::Mix: op = Op::Mix; break; case Bi::Smoothstep: op = Op::Smooth; break;
            case Bi::Length: op = Op::Length; break; case Bi::Distance: op = Op::Dist; break; case Bi::Dot: op = Op::Dot; break;
            case Bi::Luminance: op = Op::Luma; break; case Bi::Cross: op = Op::Cross; break;
            case Bi::Noise: op = pw == 2 ? Op::Noise2 : Op::Noise3; break;
            case Bi::Hash: op = pw == 2 ? Op::Hash2 : Op::Hash3; break;
            case Bi::Sample: {
                const int slot = P.syms[(std::size_t)P.nodes[(std::size_t)nd.kids[0]].sym].index;
                Emit(Op::Sample, 4, d, r[1], 0, 0, 0, (std::uint8_t)slot);
                return d;
            }
            default: break;
        }
        Emit(op, pw, d, r[0], r[1], r[2], bc);
        return d;
    }
    void Stmt(int id) {
        const okay::oshader::Stmt st = P.stmts[(std::size_t)id];   // copy: P.syms changes below
        switch (st.k) {
            case SK::Block: for (int s : st.list) Stmt(s); break;
            case SK::Decl: {
                Symbol& sy = P.syms[(std::size_t)st.sym];
                const int w = Width(sy.type);
                sy.slot = Alloc(w, st.line, st.col);
                const int keep = m_top;
                if (st.expr >= 0) { const int v = Expr(st.expr); Emit(Op::Mov, w, sy.slot, v, 0, 0); }
                else Emit(Op::Mov, w, sy.slot, Const(0.0f, st.line, st.col), 0, 0, 1);
                m_top = keep;
                break;
            }
            case SK::Assign: {
                const int keep = m_top;
                const Symbol& sy = P.syms[(std::size_t)st.sym];
                const int dst = SymSlot(st.sym);
                const int v = Expr(st.expr);
                const int vw = Width(P.nodes[(std::size_t)st.expr].t);
                const int tw = st.swzN > 0 ? st.swzN : Width(sy.type);
                int src = v;
                if (st.op != "=") {   // x op= v  ->  t = x op v
                    Op op = st.op == "+=" ? Op::Add : st.op == "-=" ? Op::Sub : st.op == "*=" ? Op::Mul : Op::Div;
                    int cur = dst;
                    if (st.swzN > 0) {
                        cur = Alloc(tw, st.line, st.col);
                        std::uint8_t ex = 0;
                        for (int i = 0; i < st.swzN; ++i) ex |= (std::uint8_t)(st.swz[i] << (2 * i));
                        Emit(Op::Swz, tw, cur, dst, 0, 0, 0, ex);
                    }
                    src = Alloc(tw, st.line, st.col);
                    Emit(op, tw, src, cur, v, 0, (std::uint8_t)(vw == 1 && tw > 1 ? 2 : 0));
                }
                if (st.swzN > 0) {
                    std::uint8_t ex = 0;
                    for (int i = 0; i < st.swzN; ++i) ex |= (std::uint8_t)(st.swz[i] << (2 * i));
                    Emit(Op::StSwz, st.swzN, dst, src, 0, 0, 0, ex);
                } else Emit(Op::Mov, tw, dst, src, 0, 0);
                m_top = keep;
                break;
            }
            case SK::If: {
                const int keep = m_top;
                const int c = Expr(st.expr);
                m_top = keep;
                const int jz = Emit(Op::Jz, 1, 0, c, 0, 0);
                Stmt(st.a);
                if (st.b >= 0) {
                    const int jmp = Emit(Op::Jmp, 1, 0, 0, 0, 0);
                    m_prog->code[(std::size_t)jz].d = (std::uint16_t)m_prog->code.size();
                    Stmt(st.b);
                    m_prog->code[(std::size_t)jmp].d = (std::uint16_t)m_prog->code.size();
                } else m_prog->code[(std::size_t)jz].d = (std::uint16_t)m_prog->code.size();
                break;
            }
            case SK::For: {
                Symbol& sy = P.syms[(std::size_t)st.sym];
                sy.slot = Alloc(1, st.line, st.col);
                const int cond = Alloc(1, st.line, st.col);
                Emit(Op::Mov, 1, sy.slot, Const((float)st.from, st.line, st.col), 0, 0);
                const int top = (int)m_prog->code.size();
                Stmt(st.a);
                Emit(Op::Add, 1, sy.slot, sy.slot, Const(1.0f, st.line, st.col), 0);
                Emit(Op::Lt, 1, cond, sy.slot, Const((float)st.to, st.line, st.col), 0);
                Emit(Op::Not, 1, cond, cond, 0, 0);
                Emit(Op::Jz, 1, top, cond, 0, 0);   // jump back while i < to
                break;
            }
            case SK::Discard: Emit(Op::Discard, 1, 0, 0, 0, 0); break;
            case SK::BufStore: case SK::DrawCmd: break;   // compute programs only (never in a surface)
        }
    }
};

// Shared maths (the GLSL / HLSL helpers above are written the same way).
inline float FMod(float a, float b) { return a - b * std::floor(a / b); }
inline float Perm(float x) { return FMod((x * 29.0f + 7.0f) * x, 251.0f); }
inline float Cell2(float x, float y) { x = FMod(x, 251.0f); y = FMod(y, 251.0f); return Perm(Perm(x) + y); }
inline float Cell3(float x, float y, float z) {
    x = FMod(x, 251.0f); y = FMod(y, 251.0f); z = FMod(z, 251.0f);
    return Perm(Perm(Perm(x) + y) + z);
}
inline float Lerp1(float a, float b, float t) { return a + (b - a) * t; }
float Noise2(float px, float py) {
    const float ix = std::floor(px), iy = std::floor(py);
    const float fx = px - ix, fy = py - iy;
    const float ux = fx * fx * (3.0f - 2.0f * fx), uy = fy * fy * (3.0f - 2.0f * fy);
    const float a = Cell2(ix, iy), b = Cell2(ix + 1.0f, iy), c = Cell2(ix, iy + 1.0f), d = Cell2(ix + 1.0f, iy + 1.0f);
    return Lerp1(Lerp1(a, b, ux), Lerp1(c, d, ux), uy) / 251.0f;
}
float Noise3(float px, float py, float pz) {
    const float ix = std::floor(px), iy = std::floor(py), iz = std::floor(pz);
    const float fx = px - ix, fy = py - iy, fz = pz - iz;
    const float ux = fx * fx * (3.0f - 2.0f * fx), uy = fy * fy * (3.0f - 2.0f * fy), uz = fz * fz * (3.0f - 2.0f * fz);
    const float a = Cell3(ix, iy, iz), b = Cell3(ix + 1, iy, iz), c = Cell3(ix, iy + 1, iz), d = Cell3(ix + 1, iy + 1, iz);
    const float e = Cell3(ix, iy, iz + 1), f = Cell3(ix + 1, iy, iz + 1), g = Cell3(ix, iy + 1, iz + 1), h = Cell3(ix + 1, iy + 1, iz + 1);
    const float lo = Lerp1(Lerp1(a, b, ux), Lerp1(c, d, ux), uy);
    const float hi = Lerp1(Lerp1(e, f, ux), Lerp1(g, h, ux), uy);
    return Lerp1(lo, hi, uz) / 251.0f;
}

} // namespace

Compiled Compile(const std::string& source) { return Compile(source, CompileOptions{}); }

Compiled Compile(const std::string& source, const CompileOptions& options) {
    ShaderBuildScope build;   // counted with the renderers' shader builds (Debug/RenderStats.hpp)
    Compiled out;
    if (source.size() > kMaxSource) { out.errors.push_back({1, 1, "source is too big (at most 1 MB)"}); return out; }
    std::vector<Token> toks;
    Diagnostic lexErr;
    if (!Lexer(source).Run(toks, lexErr)) { out.errors.push_back(lexErr); return out; }
    Parser p(toks, out);
    try {
        p.ParseFile();
    } catch (const Fail&) {
    }
    if (!p.errs.empty()) {
        out.errors = p.errs;
        out.props.clear(); out.textures.clear();
        return out;
    }
    CpuGen gen(p, out);
    std::vector<Diagnostic> cerr;
    std::shared_ptr<CpuProgram> cpu = gen.Run(cerr);
    if (!cpu) { out.errors = cerr; out.props.clear(); out.textures.clear(); return out; }
    out.cpu = cpu;
    out.glsl = Emitter(p, out, Lang::Glsl).Run();
    out.hlsl = Emitter(p, out, Lang::Hlsl, options.rhiRegisters).Run();
    out.msl = Emitter(p, out, Lang::Msl, options.rhiRegisters).Run();
    if (options.spirv || options.rhiRegisters) {
        out.spirvPass = SpirvEmitter(p, out, false).Run();
        out.spirvSurface = SpirvEmitter(p, out, true).Run();
    }
    out.ok = true;
    return out;
}

bool IsProgramAttributeName(const std::string& n) {
    static const char* k[] = {"a_position", "a_normal", "a_tangent", "a_bitangent", "a_color0", "a_color1", "a_color2", "a_color3",
                              "a_indices", "a_weight", "a_texcoord0", "a_texcoord1", "a_texcoord2", "a_texcoord3", "a_texcoord4",
                              "a_texcoord5", "a_texcoord6", "a_texcoord7"};
    for (const char* x : k) if (n == x) return true;
    for (int i = 0; i < 16; ++i) if (n == "i_data" + std::to_string(i)) return true;   // per-instance data (vec4)
    return false;
}

std::string CompiledProgram::FirstError(const std::string& file) const {
    return errors.empty() ? std::string() : errors[0].ToString(file);
}

CompiledProgram CompileProgram(const std::string& source, const ProgramOptions& options) {
    CompiledProgram out;
    if (source.size() > kMaxSource) { out.errors.push_back({1, 1, "source is too big (at most 1 MB)", ""}); return out; }
    if (options.surface.size() > kMaxSource) { out.errors.push_back({1, 1, "source is too big (at most 1 MB)", "surface"}); return out; }
    std::vector<Token> toks, stoks;
    Diagnostic lexErr;
    if (!Lexer(source).Run(toks, lexErr)) { out.errors.push_back(lexErr); return out; }
    const bool hasSurface = !options.surface.empty();
    if (hasSurface && !Lexer(options.surface).Run(stoks, lexErr)) { lexErr.where = "surface"; out.errors.push_back(lexErr); return out; }
    Compiled scratch;   // the parser's own record: name, properties, textures, discard
    Parser p(toks, scratch, true);
    try {
        p.ParseProgramFile(hasSurface ? &stoks : nullptr, options.defines);
    } catch (const Fail&) {
    }
    if (!p.errs.empty()) { out.errors = p.errs; return out; }
    out.name = scratch.name;
    out.props = scratch.props;
    out.textures = scratch.textures;
    out.usesDiscard = scratch.usesDiscard;
    out.writesColor = p.writesColor;
    out.hasSurface = p.hasSurface;
    out.surfaceUnlit = p.surfaceUnlit;
    out.surfaceWritesAlpha = p.surfaceWritesAlpha;
    auto usedIn = [&](int stage, int sym) {
        for (int x : p.used[stage]) if (x == sym) return true;
        return false;
    };
    for (int a : p.attrSyms)
        if (usedIn(1, a)) out.attributes.push_back({p.syms[(std::size_t)a].name, p.syms[(std::size_t)a].type});
    for (int v : p.varySyms) out.varyings.push_back({p.syms[(std::size_t)v].name, p.syms[(std::size_t)v].type});
    out.isCompute = p.cbody >= 0;
    for (int k = 0; k < 3; ++k) out.localSize[k] = p.localSize[k];
    // Buffer stages follow the texture stages (bgfx shares them). A vertex / fragment program's buffer that no stage reads
    // (one in a branch a define turned off) takes no stage, so it costs none of the 16.
    int nextStage = (int)out.textures.size();
    for (std::size_t i = 0; i < p.bufSyms.size(); ++i) {
        const Symbol& sy = p.syms[(std::size_t)p.bufSyms[i]];
        ProgramBuffer b;
        b.name = sy.name;
        b.indirect = sy.kind == SymKind::Indirect;
        b.access = b.indirect ? ProgramBuffer::Access::Write : (ProgramBuffer::Access)sy.access;
        if (!out.isCompute) { b.inVertex = usedIn(1, p.bufSyms[i]); b.inFragment = usedIn(2, p.bufSyms[i]); }
        b.stage = (out.isCompute || b.inVertex || b.inFragment) ? nextStage++ : -1;
        out.buffers.push_back(b);
    }
    if (nextStage > kMaxProgramTextures) {
        out.errors.push_back({1, 1, "too many textures and buffers together (at most " + std::to_string(kMaxProgramTextures) + ")", ""});
        return out;
    }
    const std::vector<int> stages = out.isCompute ? std::vector<int>{3} : std::vector<int>{1, 2};
    // Each stage's uniform block: bgfx's own uniforms, then the file's, then the properties; 16 bytes per vec4, 64 per
    // mat4, in that order (every member starts on a 16-byte boundary, which is also std140's and Metal's layout of
    // float4 / float4x4 and their arrays). Then the textures the stage samples.
    for (int stage : stages) {
        ProgramStage& L = stage == 1 ? out.vertex : stage == 2 ? out.fragment : out.compute;
        int off = 0;
        for (int u : p.uniformSyms) {
            const Symbol& sy = p.syms[(std::size_t)u];
            if (!usedIn(stage, u)) continue;
            ProgramUniform pu;
            pu.name = sy.name;
            pu.kind = sy.type == Type::Mat4 ? ProgramUniform::Kind::Mat4 : ProgramUniform::Kind::Vec4;
            pu.count = sy.arrayLen > 0 ? sy.arrayLen : 1;
            pu.predefined = sy.predefined;
            pu.offset = off;
            off += (sy.type == Type::Mat4 ? 64 : 16) * pu.count;
            L.uniforms.push_back(pu);
        }
        for (std::size_t i = 0; i < p.syms.size(); ++i) {
            const Symbol& sy = p.syms[i];
            if (sy.kind != SymKind::Property || !usedIn(stage, (int)i)) continue;
            ProgramUniform pu;
            pu.name = "okp_" + sy.name;
            pu.offset = off;
            pu.index = sy.index;
            off += 16;
            L.uniforms.push_back(pu);
        }
        for (std::size_t i = 0; i < p.syms.size(); ++i) {
            const Symbol& sy = p.syms[i];
            if (sy.kind != SymKind::Texture || !usedIn(stage, (int)i)) continue;
            ProgramUniform pu;
            pu.name = "s_" + sy.name;
            pu.kind = ProgramUniform::Kind::Sampler;
            pu.offset = sy.index;
            pu.index = sy.index;
            pu.compare = out.textures[(std::size_t)sy.index].compare;
            pu.cube = out.textures[(std::size_t)sy.index].cube;
            L.uniforms.push_back(pu);
        }
        L.blockSize = off;
        if (off > 65535) { out.errors.push_back({1, 1, "the uniform block is too big (bgfx keeps its size in 16 bits)", ""}); return out; }
    }
    for (int stage : stages) {
        const Stage st = stage == 1 ? Stage::Vertex : stage == 2 ? Stage::Fragment : Stage::Compute;
        ProgramStage& L = stage == 1 ? out.vertex : stage == 2 ? out.fragment : out.compute;
        if (st == Stage::Compute) {
            L.glsl = Emitter(p, scratch, Lang::Glsl, out, st).RunCompute();
            L.hlsl = Emitter(p, scratch, Lang::Hlsl, out, st).RunCompute();
            L.msl = Emitter(p, scratch, Lang::Msl, out, st).RunCompute();
        } else {
            L.glsl = Emitter(p, scratch, Lang::Glsl, out, st).RunProgram();
            L.hlsl = Emitter(p, scratch, Lang::Hlsl, out, st).RunProgram();
            L.msl = Emitter(p, scratch, Lang::Msl, out, st).RunProgram();
        }
        if (options.spirv) {
            L.spirv = st == Stage::Compute ? SpirvEmitter(p, scratch, out, st).RunCompute() : SpirvEmitter(p, scratch, out, st).RunProgram();
            const std::string bad = spirv::Validate(L.spirv);
            if (!bad.empty()) {   // a compiler bug, never the file's fault: say so plainly
                out.errors.push_back({1, 1, std::string("internal error: the ") + (stage == 1 ? "vertex" : stage == 2 ? "fragment" : "compute") +
                                                " SPIR-V module did not pass our checker: " + bad, ""});
                return out;
            }
        }
    }
    out.ok = true;
    return out;
}

int CpuInstructionCount(const CpuProgram& prog) { return (int)prog.code.size(); }

void RunCpu(const CpuProgram& prog, const SurfaceIn& in, const float* props, SampleFn sample, const void* ctx, SurfaceOut& out) {
    float R[kMaxRegs + kMaxConsts];
    float* r = R;
    std::memcpy(r + 0, in.uv, sizeof(float) * 2);
    std::memcpy(r + 2, in.position, sizeof(float) * 3);
    std::memcpy(r + 5, in.view, sizeof(float) * 3);
    std::memcpy(r + 8, in.vcolor, sizeof(float) * 3);
    r[11] = in.time;
    std::memcpy(r + 12, in.albedo, sizeof(float) * 3);
    std::memcpy(r + 15, in.emission, sizeof(float) * 3);
    r[18] = in.alpha;
    std::memcpy(r + 19, in.normal, sizeof(float) * 3);
    r[22] = in.metallic; r[23] = in.specular; r[24] = in.shininess;
    if (prog.propCount > 0 && props) std::memcpy(r + kInputSlots + kOutputSlots, props, sizeof(float) * 4 * (std::size_t)prog.propCount);
    else for (int i = 0; i < 4 * prog.propCount; ++i) r[kInputSlots + kOutputSlots + i] = 0.0f;
    if (!prog.consts.empty()) std::memcpy(r + prog.constBase, prog.consts.data(), sizeof(float) * prog.consts.size());
    out.discard = false;
    const Ins* code = prog.code.data();
    const std::size_t codeN = prog.code.size();
    std::size_t pc = 0;
    long budget = 2000000;   // checked loops cannot exceed this; a guard all the same
    float tmp[4];
    while (pc < codeN && --budget > 0) {
        const Ins& I = code[pc++];
        const int n = I.n;
        const float* A = r + I.a;
        const float* B = r + I.b;
        const float* Cc = r + I.c;
        float* D = r + I.d;
        const int sa = (I.bc & 1) ? 0 : 1, sb = (I.bc & 2) ? 0 : 1, sc = (I.bc & 4) ? 0 : 1;
#define OK_EACH(expr) do { for (int k = 0; k < n; ++k) tmp[k] = (expr); for (int k = 0; k < n; ++k) D[k] = tmp[k]; } while (0)
#define a_ A[k * sa]
#define b_ B[k * sb]
#define c_ Cc[k * sc]
        switch (I.op) {
            case Op::Mov: OK_EACH(a_); break;
            case Op::Swz: OK_EACH(A[(I.ex >> (2 * k)) & 3]); break;
            case Op::StSwz: { for (int k = 0; k < n; ++k) tmp[k] = A[k]; for (int k = 0; k < n; ++k) D[(I.ex >> (2 * k)) & 3] = tmp[k]; break; }
            case Op::Add: OK_EACH(a_ + b_); break;
            case Op::Sub: OK_EACH(a_ - b_); break;
            case Op::Mul: OK_EACH(a_ * b_); break;
            case Op::Div: OK_EACH(a_ / b_); break;
            case Op::Neg: OK_EACH(-a_); break;
            case Op::Not: D[0] = A[0] != 0.0f ? 0.0f : 1.0f; break;
            case Op::Lt: D[0] = A[0] < B[0] ? 1.0f : 0.0f; break;
            case Op::Gt: D[0] = A[0] > B[0] ? 1.0f : 0.0f; break;
            case Op::Le: D[0] = A[0] <= B[0] ? 1.0f : 0.0f; break;
            case Op::Ge: D[0] = A[0] >= B[0] ? 1.0f : 0.0f; break;
            case Op::Eq: D[0] = A[0] == B[0] ? 1.0f : 0.0f; break;
            case Op::Ne: D[0] = A[0] != B[0] ? 1.0f : 0.0f; break;
            case Op::And: D[0] = (A[0] != 0.0f && B[0] != 0.0f) ? 1.0f : 0.0f; break;
            case Op::Or: D[0] = (A[0] != 0.0f || B[0] != 0.0f) ? 1.0f : 0.0f; break;
            case Op::Sel: { const bool c = A[0] != 0.0f; OK_EACH(c ? B[k] : Cc[k]); break; }
            case Op::Sin: OK_EACH(std::sin(a_)); break;
            case Op::Cos: OK_EACH(std::cos(a_)); break;
            case Op::Tan: OK_EACH(std::tan(a_)); break;
            case Op::Asin: OK_EACH(std::asin(a_)); break;
            case Op::Acos: OK_EACH(std::acos(a_)); break;
            case Op::Atan: OK_EACH(std::atan(a_)); break;
            case Op::Exp: OK_EACH(std::exp(a_)); break;
            case Op::Log: OK_EACH(std::log(a_)); break;
            case Op::Exp2: OK_EACH(std::exp2(a_)); break;
            case Op::Log2: OK_EACH(std::log2(a_)); break;
            case Op::Sqrt: OK_EACH(std::sqrt(a_)); break;
            case Op::Abs: OK_EACH(std::fabs(a_)); break;
            case Op::Sign: OK_EACH(a_ > 0.0f ? 1.0f : (a_ < 0.0f ? -1.0f : 0.0f)); break;
            case Op::Floor: OK_EACH(std::floor(a_)); break;
            case Op::Ceil: OK_EACH(std::ceil(a_)); break;
            case Op::Fract: OK_EACH(a_ - std::floor(a_)); break;
            case Op::Saturate: OK_EACH(std::fmin(std::fmax(a_, 0.0f), 1.0f)); break;
            case Op::Radians: OK_EACH(a_ * 0.0174532925f); break;
            case Op::Degrees: OK_EACH(a_ * 57.2957795f); break;
            case Op::Norm: {
                float l = 0.0f; for (int k = 0; k < n; ++k) l += A[k] * A[k];
                l = std::sqrt(l);
                OK_EACH(l > 1e-20f ? A[k] / l : A[k] * 0.0f);
                break;
            }
            case Op::Atan2: OK_EACH(std::atan2(a_, b_)); break;
            case Op::Pow: OK_EACH(std::pow(a_, b_)); break;
            case Op::Min: OK_EACH(std::fmin(a_, b_)); break;
            case Op::Max: OK_EACH(std::fmax(a_, b_)); break;
            case Op::Mod: OK_EACH(FMod(a_, b_)); break;
            case Op::Step: OK_EACH(b_ < a_ ? 0.0f : 1.0f); break;
            case Op::Reflect: {
                float d = 0.0f; for (int k = 0; k < n; ++k) d += A[k] * B[k];
                OK_EACH(A[k] - 2.0f * d * B[k]);
                break;
            }
            case Op::Clamp: OK_EACH(std::fmin(std::fmax(a_, b_), c_)); break;
            case Op::Mix: OK_EACH(a_ * (1.0f - c_) + b_ * c_); break;
            case Op::Smooth: {
                for (int k = 0; k < n; ++k) {
                    float t = (c_ - a_) / (b_ - a_);
                    t = std::fmin(std::fmax(t, 0.0f), 1.0f);
                    tmp[k] = t * t * (3.0f - 2.0f * t);
                }
                for (int k = 0; k < n; ++k) D[k] = tmp[k];
                break;
            }
            case Op::Length: { float l = 0.0f; for (int k = 0; k < n; ++k) l += A[k] * A[k]; D[0] = std::sqrt(l); break; }
            case Op::Dist: { float l = 0.0f; for (int k = 0; k < n; ++k) { const float q = A[k] - B[k]; l += q * q; } D[0] = std::sqrt(l); break; }
            case Op::Dot: { float l = 0.0f; for (int k = 0; k < n; ++k) l += A[k] * B[k]; D[0] = l; break; }
            case Op::Luma: D[0] = A[0] * 0.2126f + A[1] * 0.7152f + A[2] * 0.0722f; break;
            case Op::Cross: {
                const float x = A[1] * B[2] - A[2] * B[1], y = A[2] * B[0] - A[0] * B[2], z = A[0] * B[1] - A[1] * B[0];
                D[0] = x; D[1] = y; D[2] = z;
                break;
            }
            case Op::Noise2: D[0] = Noise2(A[0], A[1]); break;
            case Op::Noise3: D[0] = Noise3(A[0], A[1], A[2]); break;
            case Op::Hash2: D[0] = Cell2(std::floor(A[0]), std::floor(A[1])) / 251.0f; break;
            case Op::Hash3: D[0] = Cell3(std::floor(A[0]), std::floor(A[1]), std::floor(A[2])) / 251.0f; break;
            case Op::Sample: {
                float c[4] = {1.0f, 1.0f, 1.0f, 1.0f};
                if (sample) sample(ctx, I.ex, A[0], A[1], c);
                D[0] = c[0]; D[1] = c[1]; D[2] = c[2]; D[3] = c[3];
                break;
            }
            case Op::Jmp: pc = I.d; break;
            case Op::Jz: if (A[0] == 0.0f) pc = I.d; break;
            case Op::Discard: out.discard = true; pc = codeN; break;
            case Op::End: pc = codeN; break;
        }
#undef OK_EACH
#undef a_
#undef b_
#undef c_
    }
    std::memcpy(out.albedo, r + 12, sizeof(float) * 3);
    std::memcpy(out.emission, r + 15, sizeof(float) * 3);
    out.alpha = r[18];
    std::memcpy(out.normal, r + 19, sizeof(float) * 3);
    out.metallic = r[22]; out.specular = r[23]; out.shininess = r[24];
}

// =====================================================================================
// Material property text: "name=1,2,3;tex:slot=path". ';' and '%' in values are written %3B / %25.
// =====================================================================================
namespace {
struct Entry { std::string key, value; };
std::string Unescape(const std::string& s) {
    std::string o;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) {
            const std::string h = s.substr(i + 1, 2);
            if (h == "3B") { o += ';'; i += 2; continue; }
            if (h == "25") { o += '%'; i += 2; continue; }
            if (h == "3D") { o += '='; i += 2; continue; }
        }
        o += s[i];
    }
    return o;
}
std::string Escape(const std::string& s) {
    std::string o;
    for (char c : s) {
        if (c == ';') o += "%3B";
        else if (c == '%') o += "%25";
        else if (c == '=') o += "%3D";
        else o += c;
    }
    return o;
}
std::vector<Entry> Split(const std::string& text) {
    std::vector<Entry> v;
    std::size_t i = 0;
    while (i <= text.size()) {
        std::size_t j = text.find(';', i);
        if (j == std::string::npos) j = text.size();
        const std::string part = text.substr(i, j - i);
        const std::size_t eq = part.find('=');
        if (eq != std::string::npos && eq > 0) v.push_back({part.substr(0, eq), Unescape(part.substr(eq + 1))});
        i = j + 1;
    }
    return v;
}
std::string Join(const std::vector<Entry>& v) {
    std::string o;
    for (const Entry& e : v) {
        if (!o.empty()) o += ';';
        o += e.key + "=" + Escape(e.value);
    }
    return o;
}
bool ParseFloats(const std::string& s, float* out, int n) {
    float tmp[4];
    std::size_t i = 0;
    for (int k = 0; k < n; ++k) {
        std::size_t j = s.find(',', i);
        if (j == std::string::npos) j = s.size();
        const std::string part = s.substr(i, j - i);
        if (part.empty()) return false;
        char* end = nullptr;
        const double v = std::strtod(part.c_str(), &end);
        if (end == part.c_str() || *end != 0 || !std::isfinite(v) || std::fabs(v) > 1e30) return false;
        tmp[k] = (float)v;
        if (k + 1 < n && j >= s.size()) return false;
        i = j + 1;
    }
    for (int k = 0; k < n; ++k) out[k] = tmp[k];
    return true;
}
std::string FormatFloats(const float* v, int n) {
    std::string o;
    for (int k = 0; k < n; ++k) {
        char b[32];
        std::snprintf(b, sizeof b, "%.6g", (double)v[k]);
        if (k) o += ',';
        o += b;
    }
    return o;
}
} // namespace

bool GetParam(const std::string& text, const std::string& name, float* out, int n) {
    if (n < 1 || n > 4) return false;
    for (const Entry& e : Split(text)) if (e.key == name) return ParseFloats(e.value, out, n);
    return false;
}
std::string SetTextParam(const std::string& text, const std::string& key, const std::string& value) {
    std::vector<Entry> v = Split(text);
    bool found = false;
    for (Entry& e : v) if (e.key == key) { e.value = value; found = true; }
    if (!found) v.push_back({key, value});
    return Join(v);
}
std::string SetParam(const std::string& text, const std::string& name, const float* val, int n) {
    if (n < 1 || n > 4) return text;
    return SetTextParam(text, name, FormatFloats(val, n));
}
std::string GetTextParam(const std::string& text, const std::string& key) {
    for (const Entry& e : Split(text)) if (e.key == key) return e.value;
    return std::string();
}
std::vector<float> ResolveProperties(const Compiled& c, const std::string& text) {
    std::vector<float> v(c.props.size() * 4, 0.0f);
    const std::vector<Entry> entries = Split(text);
    for (std::size_t i = 0; i < c.props.size(); ++i) {
        const Property& p = c.props[i];
        for (int k = 0; k < 4; ++k) v[i * 4 + (std::size_t)k] = p.def[k];
        for (const Entry& e : entries)
            if (e.key == p.name) ParseFloats(e.value, &v[i * 4], Width(p.type));
    }
    return v;
}
std::string ResolveTexture(const Compiled& c, int slot, const std::string& text) {
    if (slot < 0 || slot >= (int)c.textures.size()) return std::string();
    const std::string mine = GetTextParam(text, "tex:" + c.textures[(std::size_t)slot].name);
    return mine.empty() ? c.textures[(std::size_t)slot].defaultPath : mine;
}

// =====================================================================================
// Shader file cache (hot reload)
// =====================================================================================
namespace {
struct FileEntry {
    std::shared_ptr<const Compiled> compiled;
    std::uint64_t generation = 0;
    std::filesystem::file_time_type mtime{};
    std::uintmax_t size = 0;
    bool exists = false;
    std::chrono::steady_clock::time_point checked{};
};
debugutil::SpinLock g_fileLock;
std::unordered_map<std::string, FileEntry>& Files() { static std::unordered_map<std::string, FileEntry> m; return m; }
std::atomic<std::uint64_t> g_generation{1};

bool Stat(const std::string& path, std::filesystem::file_time_type& t, std::uintmax_t& size) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec) || ec) return false;
    t = std::filesystem::last_write_time(path, ec);
    if (ec) return false;
    size = std::filesystem::file_size(path, ec);
    return !ec;
}
} // namespace

ShaderFile LoadShaderFile(const std::string& path, int recheckMs) {
    const auto now = std::chrono::steady_clock::now();
    {
        debugutil::SpinGuard g(g_fileLock);
        auto it = Files().find(path);
        if (it != Files().end() && now - it->second.checked < std::chrono::milliseconds(recheckMs))
            return ShaderFile{it->second.compiled, it->second.generation, path};
    }
    std::filesystem::file_time_type mt{};
    std::uintmax_t size = 0;
    const bool exists = Stat(path, mt, size);
    {
        debugutil::SpinGuard g(g_fileLock);
        auto it = Files().find(path);
        if (it != Files().end() && it->second.exists == exists && (!exists || (it->second.mtime == mt && it->second.size == size))) {
            it->second.checked = now;
            return ShaderFile{it->second.compiled, it->second.generation, path};
        }
    }
    auto c = std::make_shared<Compiled>();
    if (!exists) c->errors.push_back({1, 1, "cannot read the shader file"});
    else if (size > kMaxSource) c->errors.push_back({1, 1, "shader file is too big (at most 1 MB)"});
    else {
        std::ifstream f(path, std::ios::binary);
        std::stringstream ss; ss << f.rdbuf();
        if (!f && !f.eof()) c->errors.push_back({1, 1, "cannot read the shader file"});
        else *c = Compile(ss.str());
    }
    FileEntry e;
    e.compiled = c; e.generation = g_generation.fetch_add(1); e.mtime = mt; e.size = size; e.exists = exists; e.checked = now;
    if (!c->ok) Log::Error("[shader] ", c->FirstError(path), " (drawn in magenta until fixed)");
    else Log::Info("[shader] compiled ", path);
    debugutil::SpinGuard g(g_fileLock);
    Files()[path] = e;
    return ShaderFile{e.compiled, e.generation, path};
}

void ClearShaderFileCache() {
    debugutil::SpinGuard g(g_fileLock);
    Files().clear();
}

void ShaderFileWatch::SetRoot(const std::string& dir) {
    if (dir == m_root) return;
    m_root = dir;
    m_seen.clear();
    m_primed = false;
    m_lastMs = -1;
}

std::vector<ShaderFileWatch::Change> ShaderFileWatch::Poll(int everyMs) {
    std::vector<Change> out;
    if (m_root.empty()) return out;
    const std::int64_t nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    if (m_lastMs >= 0 && nowMs - m_lastMs < everyMs) return out;
    m_lastMs = nowMs;
    // Every .okayshader under the root now (hidden folders skipped; a project's Assets is small, the walk is capped).
    namespace fs = std::filesystem;
    std::vector<Seen> now;
    std::error_code ec;
    fs::recursive_directory_iterator it(m_root, fs::directory_options::skip_permission_denied, ec), end;
    std::size_t visited = 0;
    for (; !ec && it != end && visited < 50000; it.increment(ec), ++visited) {
        const fs::path& p = it->path();
        const std::string name = p.filename().string();
        if (!name.empty() && name[0] == '.') {
            if (it->is_directory(ec)) it.disable_recursion_pending();
            continue;
        }
        if (p.extension() != ".okayshader" || !it->is_regular_file(ec)) continue;
        Seen s;
        s.path = p.string();
        s.mtime = (std::int64_t)it->last_write_time(ec).time_since_epoch().count();
        s.size = (std::uint64_t)it->file_size(ec);
        now.push_back(std::move(s));
    }
    std::sort(now.begin(), now.end(), [](const Seen& a, const Seen& b) { return a.path < b.path; });
    if (m_primed) {
        auto report = [&](const std::string& path, bool removed) {
            Change c;
            c.path = path;
            c.removed = removed;
            if (!removed) {
                const ShaderFile sf = LoadShaderFile(path, 0);   // compiled again now; renderers pick up the new generation
                c.ok = sf.compiled && sf.compiled->ok;
                if (!c.ok && sf.compiled) c.error = sf.compiled->FirstError(path);
            }
            out.push_back(std::move(c));
        };
        std::size_t i = 0, j = 0;   // both sorted: one merge walk
        while (i < m_seen.size() || j < now.size()) {
            if (j == now.size() || (i < m_seen.size() && m_seen[i].path < now[j].path)) { report(m_seen[i].path, true); ++i; }
            else if (i == m_seen.size() || now[j].path < m_seen[i].path) { report(now[j].path, false); ++j; }
            else {
                if (m_seen[i].mtime != now[j].mtime || m_seen[i].size != now[j].size) report(now[j].path, false);
                ++i; ++j;
            }
        }
    }
    m_seen = std::move(now);
    m_primed = true;
    return out;
}

} // namespace oshader
} // namespace okay
