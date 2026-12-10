#pragma once
#include "okay/Render/ModelImport.hpp"   // WriteEmbeddedImage
// ---------------------------------------------------------------------------
// Gltf — a small, self-contained glTF 2.0 mesh importer (.gltf + .glb). Brings
// real 3D models (exported from Blender, Maya, Sketchfab, etc.) into the engine's
// Mesh: positions, normals, UVs and indices, merging all mesh primitives. Handles
//   * .glb  (binary container: header + JSON chunk + BIN chunk),
//   * .gltf with an embedded base64 buffer (data:...;base64,...), and
//   * .gltf with an external .bin next to it.
// No external dependency — a tiny JSON parser + base64 decoder live here.
//
// Also resolves each material for the MeshRenderer: the base-color (albedo) and
// normal-map textures to file paths (external images referenced in place, embedded
// `data:`/.glb images extracted to a sidecar PNG/JPEG next to the model), plus the
// base-color / emissive factors and a metallic-roughness -> Blinn-Phong glint.
// (ImportModelScene rebuilds the node graph with per-node transforms, splits
// multi-material meshes into sub-objects, and imports skins + animation clips; the
// merged LoadGLTF() path stays a single static Mesh.) Packed metallic-roughness
// and emissive textures are imported too (green = roughness, blue = metallic).
// ---------------------------------------------------------------------------
#include "okay/Core/Base64.hpp"
#include "okay/Render/Mesh.hpp"
#include <algorithm>
#include <cmath>
#include "okay/Math/Vec3.hpp"
#include "okay/Math/Vec2.hpp"
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace okay {
namespace gltf_detail {

// ---- Minimal JSON value + recursive-descent parser (enough for glTF) ----
struct JVal {
    enum Type { Null, Bool, Num, Str, Arr, Obj } type = Null;
    double num = 0.0; bool boolean = false; std::string str;
    std::vector<JVal> arr;
    std::map<std::string, JVal> obj;

    const JVal* Find(const std::string& k) const {
        if (type != Obj) return nullptr;
        auto it = obj.find(k); return it == obj.end() ? nullptr : &it->second;
    }
    int    Int(int d = 0)    const { return type == Num && num >= -2147483648.0 && num <= 2147483647.0 ? (int)num : d; }   // out of range / NaN -> d
    double Number(double d=0)const { return type == Num ? num : d; }
    const std::string& Text()const { static std::string e; return type == Str ? str : e; }
    std::size_t Size()       const { return type == Arr ? arr.size() : 0; }
};

struct JParser {
    const char* p; const char* end; bool ok = true;
    explicit JParser(const std::string& s) : p(s.data()), end(s.data() + s.size()) {}
    void ws() { while (p < end && (*p==' '||*p=='\t'||*p=='\n'||*p=='\r')) ++p; }
    JVal Parse() { ws(); return Value(); }
    JVal Value() {
        ws(); if (p >= end) { ok = false; return {}; }
        char c = *p;
        if (c == '{') return Object();
        if (c == '[') return Array();
        if (c == '"') { JVal v; v.type = JVal::Str; v.str = String(); return v; }
        if (c == 't' || c == 'f') return Bool();
        if (c == 'n') { p += (end - p >= 4) ? 4 : (end - p); JVal v; v.type = JVal::Null; return v; }
        return Num();
    }
    JVal Object() {
        JVal v; v.type = JVal::Obj; ++p; ws();
        if (p < end && *p == '}') { ++p; return v; }
        while (p < end) {
            ws(); if (p >= end || *p != '"') { ok = false; break; }
            std::string key = String(); ws();
            if (p >= end || *p != ':') { ok = false; break; }
            ++p; v.obj[key] = Value(); ws();
            if (p < end && *p == ',') { ++p; continue; }
            if (p < end && *p == '}') { ++p; break; }
            ok = false; break;
        }
        return v;
    }
    JVal Array() {
        JVal v; v.type = JVal::Arr; ++p; ws();
        if (p < end && *p == ']') { ++p; return v; }
        while (p < end) {
            v.arr.push_back(Value()); ws();
            if (p < end && *p == ',') { ++p; continue; }
            if (p < end && *p == ']') { ++p; break; }
            ok = false; break;
        }
        return v;
    }
    std::string String() {
        std::string s; ++p;   // opening quote
        while (p < end && *p != '"') {
            if (*p == '\\' && p + 1 < end) {
                ++p; char e = *p;
                switch (e) {
                    case 'n': s += '\n'; break; case 't': s += '\t'; break;
                    case 'r': s += '\r'; break; case '"': s += '"'; break;
                    case '\\': s += '\\'; break; case '/': s += '/'; break;
                    case 'u': if (end - p >= 5) { p += 4; s += '?'; } break;   // BMP escape -> placeholder
                    default: s += e; break;
                }
                ++p;
            } else s += *p++;
        }
        if (p < end) ++p;   // closing quote
        return s;
    }
    JVal Bool() {
        JVal v; v.type = JVal::Bool;
        if (end - p >= 4 && std::strncmp(p, "true", 4) == 0) { v.boolean = true; p += 4; }
        else if (end - p >= 5 && std::strncmp(p, "false", 5) == 0) { v.boolean = false; p += 5; }
        else ok = false;
        return v;
    }
    JVal Num() {
        char* e2 = nullptr;
        double d = std::strtod(p, &e2);
        JVal v; v.type = JVal::Num; v.num = d;
        if (e2 == p) ok = false; else p = e2;
        return v;
    }
};

// Base64 of a data URI: okay/Core/Base64.hpp's lenient decoder (skips '=', line breaks and anything outside the alphabet;
// appends to `out`), the rule this reader always used.
inline bool Base64Decode(const std::string& in, std::vector<std::uint8_t>& out) {
    base64::DecodeLenient(in, out);
    return true;
}

inline std::uint32_t RdU32(const std::uint8_t* d) { return d[0] | (d[1]<<8) | (d[2]<<16) | ((std::uint32_t)d[3]<<24); }

// A parsed glTF document: the JSON root + resolved binary buffers. Built by LoadDoc,
// consumed by ReadAccessor / AppendPrimitive (shared by the mesh + scene importers).
struct GltfDoc {
    JVal root;
    std::vector<std::vector<std::uint8_t>> buffers;
    std::string dir;
    bool ok = false;
};

inline GltfDoc LoadDoc(const std::string& path) {
    GltfDoc doc;
    std::ifstream f(std::filesystem::u8path(path), std::ios::binary);
    if (!f) return doc;
    std::string bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (bytes.size() < 4) return doc;

    std::string jsonText;
    std::vector<std::uint8_t> glbBin;   // BIN chunk for .glb (buffer 0 with no uri)
    if (std::memcmp(bytes.data(), "glTF", 4) == 0) {        // .glb container
        const std::uint8_t* d = (const std::uint8_t*)bytes.data();
        std::size_t n = bytes.size(), off = 12;            // header: magic(4) version(4) length(4)
        while (off + 8 <= n) {
            std::uint32_t clen = RdU32(d + off), ctype = RdU32(d + off + 4);
            std::size_t cstart = off + 8;
            if (cstart + clen > n) break;
            if (ctype == 0x4E4F534A)      jsonText.assign((const char*)d + cstart, clen);   // "JSON"
            else if (ctype == 0x004E4942) glbBin.assign(d + cstart, d + cstart + clen);       // "BIN\0"
            off = cstart + clen + ((clen % 4) ? (4 - clen % 4) : 0);
        }
    } else {
        jsonText = bytes;
    }
    if (jsonText.empty()) return doc;

    JParser jp(jsonText);
    doc.root = jp.Parse();
    if (!jp.ok || doc.root.type != JVal::Obj) { doc.root = JVal{}; return doc; }
    { std::size_t s = path.find_last_of("/\\"); if (s != std::string::npos) doc.dir = path.substr(0, s + 1); }

    if (const JVal* bufs = doc.root.Find("buffers")) {
        for (const JVal& b : bufs->arr) {
            std::vector<std::uint8_t> data;
            const JVal* uri = b.Find("uri");
            if (uri && uri->type == JVal::Str) {
                const std::string& u = uri->str; const std::string mark = "base64,";
                std::size_t bp = u.find(mark);
                if (u.rfind("data:", 0) == 0 && bp != std::string::npos)
                    Base64Decode(u.substr(bp + mark.size()), data);
                else { std::ifstream bf(std::filesystem::u8path(doc.dir + u), std::ios::binary);
                       if (bf) data.assign((std::istreambuf_iterator<char>(bf)), std::istreambuf_iterator<char>()); }
            } else data = glbBin;   // bufferless entry in a .glb -> the BIN chunk
            doc.buffers.push_back(std::move(data));
        }
    }
    doc.ok = true;
    return doc;
}

inline int CompSize(int ct) {
    switch (ct) { case 5120: case 5121: return 1; case 5122: case 5123: return 2;
                  case 5125: case 5126: return 4; default: return 4; }
}
inline bool ValidComponentType(int ct) {
    return ct == 5120 || ct == 5121 || ct == 5122 || ct == 5123 || ct == 5125 || ct == 5126;
}
inline int TypeComps(const std::string& t) {
    if (t == "SCALAR") return 1; if (t == "VEC2") return 2; if (t == "VEC3") return 3;
    if (t == "VEC4") return 4; if (t == "MAT4") return 16; return 1;
}

// Read `count` elements of `comps` components of type `ct` from a bufferView
// (tightly packed unless the view has a byteStride). Used for sparse data.
inline std::vector<float> ReadView(const GltfDoc& doc, int viIdx, int byteOffset, int ct, int comps, int count, bool norm) {
    std::vector<float> out;
    const JVal* views = doc.root.Find("bufferViews");
    if (!views || viIdx < 0 || viIdx >= (int)views->arr.size()) return out;
    if (!ValidComponentType(ct) || comps <= 0 || count < 0 || byteOffset < 0) return out;
    const JVal& v = views->arr[viIdx];
    int buf = v.Find("buffer") ? v.Find("buffer")->Int(-1) : -1;
    int voff = v.Find("byteOffset") ? v.Find("byteOffset")->Int(0) : 0;
    int stride = v.Find("byteStride") ? v.Find("byteStride")->Int(0) : 0;
    if (buf < 0 || buf >= (int)doc.buffers.size() || voff < 0 || stride < 0) return out;
    const std::vector<std::uint8_t>& data = doc.buffers[buf];
    int csz = CompSize(ct);
    if (stride == 0) stride = comps * csz;
    // The whole range must lie inside the buffer: a bogus count would otherwise
    // allocate (and zero-fill) gigabytes from a few bytes of JSON.
    if (count > 0) {
        const unsigned long long need = (unsigned long long)voff + (unsigned long long)byteOffset +
            (unsigned long long)(count - 1) * (unsigned long long)stride + (unsigned long long)comps * csz;
        if (need > data.size()) return out;
    }
    out.reserve((std::size_t)count * comps);
    for (int i = 0; i < count; ++i)
        for (int c = 0; c < comps; ++c) {
            std::size_t at = (std::size_t)voff + byteOffset + (std::size_t)i * stride + (std::size_t)c * csz;
            const std::uint8_t* d = data.data() + at; float fv = 0.0f;   // in range: checked above
            switch (ct) {
                case 5126: { float t; std::memcpy(&t, d, 4); fv = t; break; }
                case 5125: { std::uint32_t t; std::memcpy(&t, d, 4); fv = (float)t; break; }
                case 5123: { std::uint16_t t; std::memcpy(&t, d, 2); fv = norm ? t / 65535.0f : (float)t; break; }
                case 5121: fv = norm ? d[0] / 255.0f : (float)d[0]; break;
                case 5122: { std::int16_t t; std::memcpy(&t, d, 2); fv = norm ? std::fmax(t / 32767.0f, -1.0f) : (float)t; break; }
                case 5120: fv = norm ? std::fmax((std::int8_t)d[0] / 127.0f, -1.0f) : (float)(std::int8_t)d[0]; break;
                default: break;
            }
            out.push_back(fv);
        }
    return out;
}

// The dense (bufferView) part of an accessor, ignoring any "sparse" block.
inline std::vector<float> ReadAccessorDense(const GltfDoc& doc, const JVal& a, int& outComps, int& outCount) {
    int viIdx = a.Find("bufferView") ? a.Find("bufferView")->Int(-1) : -1;
    int ct = a.Find("componentType") ? a.Find("componentType")->Int(5126) : 5126;
    outCount = a.Find("count") ? a.Find("count")->Int(0) : 0;
    outComps = TypeComps(a.Find("type") ? a.Find("type")->Text() : "SCALAR");
    int aoff = a.Find("byteOffset") ? a.Find("byteOffset")->Int(0) : 0;
    const JVal* nz = a.Find("normalized");
    bool norm = nz && nz->type == JVal::Bool && nz->boolean;
    return ReadView(doc, viIdx, aoff, ct, outComps, outCount, norm);
}

// Read accessor `ai` as a flat float array (count*components). Integer index types are
// converted to floats too (for `indices`).
// On any invalid accessor (bad index / bufferView / componentType, a range past
// the buffer) it returns an empty array with outCount = outComps = 0; otherwise
// out.size() == outCount * outComps exactly.
inline std::vector<float> ReadAccessorRaw(const GltfDoc& doc, int ai, int& outComps, int& outCount);
inline std::vector<float> ReadAccessor(const GltfDoc& doc, int ai, int& outComps, int& outCount) {
    std::vector<float> out = ReadAccessorRaw(doc, ai, outComps, outCount);
    if (outCount < 0 || outComps <= 0 || out.size() != (std::size_t)outCount * (std::size_t)outComps) {
        out.clear(); outComps = 0; outCount = 0;
    }
    return out;
}
inline std::vector<float> ReadAccessorRaw(const GltfDoc& doc, int ai, int& outComps, int& outCount) {
    std::vector<float> out; outComps = 0; outCount = 0;
    const JVal* accs = doc.root.Find("accessors");
    const JVal* views = doc.root.Find("bufferViews");
    if (!accs || !views || ai < 0 || ai >= (int)accs->arr.size()) return out;
    const JVal& a = accs->arr[ai];
    int viIdx = a.Find("bufferView") ? a.Find("bufferView")->Int(-1) : -1;
    int ct = a.Find("componentType") ? a.Find("componentType")->Int(5126) : 5126;
    int count = a.Find("count") ? a.Find("count")->Int(0) : 0;
    int comps = TypeComps(a.Find("type") ? a.Find("type")->Text() : "SCALAR");
    int aoff = a.Find("byteOffset") ? a.Find("byteOffset")->Int(0) : 0;
    if (!ValidComponentType(ct) || count < 0) return out;
    outComps = comps; outCount = count;
    // Sparse accessors (morph targets often are): a base (bufferView, or zeros
    // when there's none) with a list of replaced elements.
    if (const JVal* sp = a.Find("sparse")) {
        // Base values: the dense part, if the accessor has one, which must cover
        // the whole accessor (so its count is backed by real data). Without one
        // the count isn't backed by anything, so keep it to a sane size.
        if (viIdx >= 0) {
            int bc = 0, bn = 0;
            out = ReadAccessorDense(doc, a, bc, bn);
            if (out.size() != (std::size_t)count * comps) { out.clear(); outCount = 0; return out; }
        } else {
            if (count > (1 << 24)) { outCount = 0; return out; }
            out.assign((std::size_t)count * comps, 0.0f);
        }
        int sc = sp->Find("count") ? sp->Find("count")->Int(0) : 0;
        const JVal* ix = sp->Find("indices");
        const JVal* vx = sp->Find("values");
        if (sc > 0 && ix && vx) {
            std::vector<float> idx = ReadView(doc, ix->Find("bufferView") ? ix->Find("bufferView")->Int(-1) : -1,
                                              ix->Find("byteOffset") ? ix->Find("byteOffset")->Int(0) : 0,
                                              ix->Find("componentType") ? ix->Find("componentType")->Int(5125) : 5125, 1, sc, false);
            std::vector<float> val = ReadView(doc, vx->Find("bufferView") ? vx->Find("bufferView")->Int(-1) : -1,
                                              vx->Find("byteOffset") ? vx->Find("byteOffset")->Int(0) : 0,
                                              ct, comps, sc, a.Find("normalized") && a.Find("normalized")->type == JVal::Bool && a.Find("normalized")->boolean);
            for (int e = 0; e < sc && (std::size_t)e < idx.size(); ++e) {
                if (!(idx[e] >= 0.0f && idx[e] < (float)count)) continue;   // also rejects NaN
                std::size_t at = (std::size_t)(idx[e] + 0.5f);
                if (at >= (std::size_t)count) continue;
                for (int c = 0; c < comps && (std::size_t)(e * comps + c) < val.size(); ++c) out[at * comps + c] = val[(std::size_t)e * comps + c];
            }
        }
        return out;
    }
    // "normalized" integer data (quantized UVs, weights, rotations) maps to
    // 0..1 (unsigned) or -1..1 (signed) per the glTF spec.
    const JVal* nz = a.Find("normalized");
    const bool norm = nz && nz->type == JVal::Bool && nz->boolean;
    return ReadView(doc, viIdx, aoff, ct, comps, count, norm);
}

// One primitive's geometry, read and validated: POSITION / NORMAL VEC3,
// TEXCOORD_0 VEC2, SCALAR indices all inside the primitive's vertices. Returns
// false for a malformed primitive (a SCALAR POSITION, an unreadable accessor, an
// out-of-range index). Shared by AppendPrimitive and the skinned / morph importers
// so they all accept and skip exactly the same primitives.
struct PrimGeom {
    std::vector<float> pos, nor, uv, idx;
    int pn = 0, nn = 0, tn = 0, in = 0;
    bool indexed = false;
    int mode = 4;                  ///< glTF primitive mode (4 triangles, 5 strip, 6 fan; 0..3 points and lines keep their vertices and make no triangles)
    std::vector<int> tri;          ///< the triangles, 3 vertex indices (0 .. pn-1) each, whatever the mode
};
inline bool ReadPrimitive(const GltfDoc& doc, const JVal& prim, PrimGeom& g) {
    const JVal* attr = prim.Find("attributes");
    if (!attr) return true;
    int pc = 0, nc = 0, tc = 0, ic = 0;
    if (const JVal* P = attr->Find("POSITION")) {
        g.pos = ReadAccessor(doc, P->Int(-1), pc, g.pn);
        if (pc != 3) return false;
    }
    if (const JVal* N = attr->Find("NORMAL")) {
        g.nor = ReadAccessor(doc, N->Int(-1), nc, g.nn);
        if (nc != 3) return false;
    }
    if (const JVal* T = attr->Find("TEXCOORD_0")) {
        g.uv = ReadAccessor(doc, T->Int(-1), tc, g.tn);
        if (tc != 2) return false;
    }
    if (const JVal* I = prim.Find("indices")) {
        g.indexed = true;
        g.idx = ReadAccessor(doc, I->Int(-1), ic, g.in);
        if (ic != 1) return false;
    }
    if (const JVal* M = prim.Find("mode")) g.mode = M->Int(4);
    // Points (0) and lines (1 to 3) have no surface: their vertices are kept and no triangle is made (Assimp makes a
    // mesh with no triangles from them, and so do we). 7 and up do not exist.
    if (g.mode < 0 || g.mode > 6) return false;
    if (g.mode < 4) return true;
    // The index sequence, then the triangles the mode makes of it. A triangle with an index past the vertices is dropped on
    // its own (the rest of the primitive stays); a strip's degenerate triangles (repeated index) are dropped too.
    std::vector<int> seq;
    if (g.indexed) {
        seq.reserve(g.idx.size());
        for (float f : g.idx) seq.push_back((f >= 0.0f && f < (float)g.pn) ? (int)(f + 0.5f) : -1);   // -1 also for NaN
    } else {
        seq.resize((std::size_t)std::max(g.pn, 0));
        for (int i = 0; i < g.pn; ++i) seq[(std::size_t)i] = i;
    }
    auto emit = [&](int a, int b, int c) {
        if (a < 0 || b < 0 || c < 0 || a >= g.pn || b >= g.pn || c >= g.pn) return;
        if (g.mode != 4 && (a == b || b == c || a == c)) return;
        g.tri.push_back(a); g.tri.push_back(b); g.tri.push_back(c);
    };
    const std::size_t n = seq.size();
    if (g.mode == 4) { for (std::size_t i = 0; i + 2 < n; i += 3) emit(seq[i], seq[i + 1], seq[i + 2]); }
    else if (g.mode == 5) { for (std::size_t i = 0; i + 2 < n; ++i) { if (i % 2 == 0) emit(seq[i], seq[i + 1], seq[i + 2]); else emit(seq[i + 1], seq[i], seq[i + 2]); } }
    else { for (std::size_t i = 1; i + 1 < n; ++i) emit(seq[0], seq[i], seq[i + 1]); }
    if (g.tri.empty() && g.pn > 0) return false;   // a triangle primitive none of whose triangles survived has no faces (Assimp refuses such a mesh): left out
    return true;
}

// Append one primitive's geometry to `mesh` (offsetting indices by the current vertex
// count), so a mesh's primitives — or many meshes — can be merged into one Mesh.
// Returns false (and leaves `mesh` as it was) for a malformed primitive.
inline bool AppendPrimitive(const GltfDoc& doc, const JVal& prim, Mesh& mesh) {
    PrimGeom g;
    if (!ReadPrimitive(doc, prim, g)) return false;
    const int base = (int)mesh.vertices.size();
    for (int i = 0; i < g.pn; ++i) mesh.vertices.push_back(Vec3{g.pos[i*3+0], g.pos[i*3+1], g.pos[i*3+2]});
    for (int i = 0; i < g.nn; ++i) mesh.normals.push_back(Vec3{g.nor[i*3+0], g.nor[i*3+1], g.nor[i*3+2]});
    for (int i = 0; i < g.tn; ++i) mesh.uvs.push_back(Vec2{g.uv[i*2+0], g.uv[i*2+1]});
    for (int v : g.tri) mesh.triangles.push_back(base + v);
    return true;
}

// Build one glTF mesh (by index) into a Mesh.
inline Mesh BuildMeshAt(const GltfDoc& doc, int meshIndex) {
    Mesh mesh;
    const JVal* meshes = doc.root.Find("meshes");
    if (!meshes || meshIndex < 0 || meshIndex >= (int)meshes->arr.size()) return mesh;
    if (const JVal* prims = meshes->arr[meshIndex].Find("primitives"))
        for (const JVal& prim : prims->arr) AppendPrimitive(doc, prim, mesh);   // a bad primitive is left out
    if (mesh.normals.size() != mesh.vertices.size()) mesh.normals.clear();
    if (mesh.uvs.size()     != mesh.vertices.size()) mesh.uvs.clear();
    return mesh;
}

// Decode %20-style percent escapes in a glTF URI (Blender writes spaces as %20).
inline std::string UriDecode(const std::string& s) {
    std::string out; out.reserve(s.size());
    auto hex = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) {
            int h = hex(s[i + 1]), l = hex(s[i + 2]);
            if (h >= 0 && l >= 0) { out += (char)((h << 4) | l); i += 2; continue; }
        }
        out += s[i];
    }
    return out;
}

// Write already-encoded image bytes (PNG/JPEG, as glTF stores them) to a file the renderer can load, "<model>_texN.<ext>" in the
// per-user cache (WriteEmbeddedImage, ModelImport.hpp: never next to the model). Returns "" on failure.
inline std::string WriteImageSidecar(const GltfDoc& doc, const std::string& modelPath,
                                     int imageIdx, const std::string& mime,
                                     const std::vector<std::uint8_t>& data) {
    (void)doc;
    if (data.empty()) return {};
    const std::string ext = (mime.find("jpeg") != std::string::npos || mime.find("jpg") != std::string::npos) ? ".jpg" : ".png";
    return WriteEmbeddedImage(modelPath, imageIdx, ext, data.data(), data.size());
}

// The image index of a mesh's base-color texture (its first primitive's material),
// or -1 if that mesh has none.
inline int MeshBaseColorImage(const GltfDoc& doc, int meshIndex) {
    const JVal* meshes = doc.root.Find("meshes");
    const JVal* mats   = doc.root.Find("materials");
    const JVal* texs   = doc.root.Find("textures");
    if (!meshes || !mats || !texs || meshIndex < 0 || meshIndex >= (int)meshes->arr.size()) return -1;
    const JVal* prims = meshes->arr[meshIndex].Find("primitives"); if (!prims) return -1;
    for (const JVal& prim : prims->arr) {
        const JVal* mi = prim.Find("material"); if (!mi) continue;
        int matI = mi->Int(-1); if (matI < 0 || matI >= (int)mats->arr.size()) continue;
        const JVal* pbr = mats->arr[matI].Find("pbrMetallicRoughness"); if (!pbr) continue;
        const JVal* bct = pbr->Find("baseColorTexture"); if (!bct) continue;
        int texI = bct->Find("index") ? bct->Find("index")->Int(-1) : -1;
        if (texI < 0 || texI >= (int)texs->arr.size()) continue;
        const JVal* src = texs->arr[texI].Find("source"); if (!src) continue;
        int im = src->Int(-1); if (im >= 0) return im;
    }
    return -1;
}

// Resolve an image index to a file path on disk. External images are referenced in
// place (resolved next to the model, percent-decoded); embedded images (`data:`
// URIs or `.glb` bufferViews) are extracted to a sidecar file. "" if unavailable.
inline std::string ImageFilePath(const GltfDoc& doc, int imageIdx, const std::string& modelPath) {
    const JVal* imgs = doc.root.Find("images");
    if (!imgs || imageIdx < 0 || imageIdx >= (int)imgs->arr.size()) return {};
    const JVal& img = imgs->arr[imageIdx];

    if (const JVal* uri = img.Find("uri"); uri && uri->type == JVal::Str) {
        const std::string& u = uri->str;
        if (u.rfind("data:", 0) != 0) {                       // external image file
            std::string du = UriDecode(u);
            bool absolute = (!du.empty() && (du[0] == '/' || du[0] == '\\')) ||
                            (du.size() > 1 && du[1] == ':');
            return absolute ? du : doc.dir + du;
        }
        std::string mime = "image/png";                       // data: base64 payload
        std::size_t colon = u.find(':'), semi = u.find(';');
        if (colon != std::string::npos && semi != std::string::npos && semi > colon)
            mime = u.substr(colon + 1, semi - colon - 1);
        const std::string mark = "base64,"; std::size_t bp = u.find(mark);
        if (bp == std::string::npos) return {};
        std::vector<std::uint8_t> data; Base64Decode(u.substr(bp + mark.size()), data);
        return WriteImageSidecar(doc, modelPath, imageIdx, mime, data);
    }
    if (const JVal* bv = img.Find("bufferView")) {            // embedded in a .glb
        int bvi = bv->Int(-1);
        const JVal* views = doc.root.Find("bufferViews");
        if (!views || bvi < 0 || bvi >= (int)views->arr.size()) return {};
        const JVal& v = views->arr[bvi];
        int buf = v.Find("buffer") ? v.Find("buffer")->Int(-1) : -1;
        int off = v.Find("byteOffset") ? v.Find("byteOffset")->Int(0) : 0;
        int len = v.Find("byteLength") ? v.Find("byteLength")->Int(0) : 0;
        if (buf < 0 || buf >= (int)doc.buffers.size() || len <= 0) return {};
        const auto& s = doc.buffers[buf];
        if ((std::size_t)off + (std::size_t)len > s.size()) return {};
        std::vector<std::uint8_t> data(s.begin() + off, s.begin() + off + len);
        std::string mime = img.Find("mimeType") ? img.Find("mimeType")->Text() : "image/png";
        return WriteImageSidecar(doc, modelPath, imageIdx, mime, data);
    }
    return {};
}

// Base-color texture path for a single mesh (per-node import). "" if none.
inline std::string ResolveMeshTexture(const GltfDoc& doc, int meshIndex, const std::string& modelPath) {
    int im = MeshBaseColorImage(doc, meshIndex);
    return im < 0 ? std::string{} : ImageFilePath(doc, im, modelPath);
}

// A mesh's material distilled to what the engine's MeshRenderer can use: albedo +
// normal-map file paths, and base-color / emissive / metallic-roughness factors.
struct GltfMat {
    std::string baseColorTex;                // albedo image path ("" if none)
    std::string normalTex;                   // tangent-space normal map path ("" if none)
    std::string aoTex;                       // ambient-occlusion map path ("" if none)
    std::string metallicRoughnessTex;        // packed: G roughness, B metallic
    std::string emissiveTex;                 // emissive colour texture
    float baseColor[4] = {1, 1, 1, 1};
    float emissive[3]  = {0, 0, 0};
    float metallic  = 1.0f, roughness = 1.0f;
    bool  hasBaseColorFactor = false, hasEmissiveFactor = false, hasMetalRough = false;
    // Material extensions, from the Khronos extension specifications (the factors; the clear coat, sheen and anisotropy
    // textures as file paths; the transmission and thickness textures are not read):
    float clearcoat = 0.0f, clearcoatRoughness = 0.0f;           // KHR_materials_clearcoat
    float sheenColor[3] = {0, 0, 0}; float sheenRoughness = 0.0f; // KHR_materials_sheen
    float anisotropyStrength = 0.0f, anisotropyRotation = 0.0f;   // KHR_materials_anisotropy (rotation in radians)
    float emissiveStrength = 1.0f;                                // KHR_materials_emissive_strength
    float diffuseTransmission = 0.0f;                             // KHR_materials_diffuse_transmission
    float diffuseTransmissionColor[3] = {1, 1, 1};
    float thickness = 0.0f;                                       // KHR_materials_volume
    float attenuationColor[3] = {1, 1, 1};
    float attenuationDistance = 0.0f;                             // KHR_materials_volume (0 here: the spec's infinity, no absorption)
    float transmission = 0.0f;                                    // KHR_materials_transmission
    float ior = 1.5f;                                             // KHR_materials_ior
    std::string clearcoatTex, clearcoatRoughnessTex, sheenColorTex, sheenRoughnessTex, anisotropyTex;
    bool  hasTransmission = false, hasIor = false;
    bool  hasClearcoat = false, hasSheen = false, hasAnisotropy = false, hasDiffuseTransmission = false, hasVolume = false;
    // glTF 2.0 core (section 3.9.4 "Alpha Coverage"): alphaMode OPAQUE (the default), MASK (cut where alpha is under
    // alphaCutoff, 0.5 when not given) or BLEND.
    enum class AlphaMode { Opaque, Mask, Blend };
    AlphaMode alphaMode = AlphaMode::Opaque;
    float alphaCutoff = 0.5f;
};

// The material index a mesh uses (its first primitive with a material), or -1.
inline int MeshMaterialIndex(const GltfDoc& doc, int meshIndex) {
    const JVal* meshes = doc.root.Find("meshes");
    if (!meshes || meshIndex < 0 || meshIndex >= (int)meshes->arr.size()) return -1;
    const JVal* prims = meshes->arr[meshIndex].Find("primitives"); if (!prims) return -1;
    for (const JVal& prim : prims->arr) {
        const JVal* mi = prim.Find("material");
        if (mi) { int m = mi->Int(-1); if (m >= 0) return m; }
    }
    return -1;
}

// Resolve a material (by index) into a GltfMat (texture paths + factors).
inline GltfMat ResolveMaterial(const GltfDoc& doc, int matI, const std::string& modelPath) {
    GltfMat out;
    const JVal* mats = doc.root.Find("materials");
    const JVal* texs = doc.root.Find("textures");
    if (!mats || matI < 0 || matI >= (int)mats->arr.size()) return out;
    const JVal& mat = mats->arr[matI];
    auto texImage = [&](const JVal* ref) -> int {          // a {index:..} texture ref -> image index
        if (!ref || !texs) return -1;
        int ti = ref->Find("index") ? ref->Find("index")->Int(-1) : -1;
        if (ti < 0 || ti >= (int)texs->arr.size()) return -1;
        const JVal* src = texs->arr[ti].Find("source");
        return src ? src->Int(-1) : -1;
    };
    if (const JVal* pbr = mat.Find("pbrMetallicRoughness")) {
        if (const JVal* bcf = pbr->Find("baseColorFactor"); bcf && bcf->type == JVal::Arr) {
            for (int i = 0; i < 4 && i < (int)bcf->arr.size(); ++i) out.baseColor[i] = (float)bcf->arr[i].Number(out.baseColor[i]);
            out.hasBaseColorFactor = true;
        }
        if (int im = texImage(pbr->Find("baseColorTexture")); im >= 0) out.baseColorTex = ImageFilePath(doc, im, modelPath);
        if (int im = texImage(pbr->Find("metallicRoughnessTexture")); im >= 0) out.metallicRoughnessTex = ImageFilePath(doc, im, modelPath);
        if (const JVal* mf = pbr->Find("metallicFactor"))  { out.metallic  = (float)mf->Number(1.0); out.hasMetalRough = true; }
        if (const JVal* rf = pbr->Find("roughnessFactor")) { out.roughness = (float)rf->Number(1.0); out.hasMetalRough = true; }
    }
    if (int im = texImage(mat.Find("normalTexture")); im >= 0) out.normalTex = ImageFilePath(doc, im, modelPath);
    if (int im = texImage(mat.Find("occlusionTexture")); im >= 0) out.aoTex = ImageFilePath(doc, im, modelPath);
    if (int im = texImage(mat.Find("emissiveTexture")); im >= 0) out.emissiveTex = ImageFilePath(doc, im, modelPath);
    if (const JVal* ef = mat.Find("emissiveFactor"); ef && ef->type == JVal::Arr) {
        for (int i = 0; i < 3 && i < (int)ef->arr.size(); ++i) out.emissive[i] = (float)ef->arr[i].Number(0.0);
        out.hasEmissiveFactor = true;
    }
    if (const JVal* am = mat.Find("alphaMode"); am && am->type == JVal::Str) {
        out.alphaMode = am->str == "MASK" ? GltfMat::AlphaMode::Mask : am->str == "BLEND" ? GltfMat::AlphaMode::Blend : GltfMat::AlphaMode::Opaque;
    }
    if (const JVal* ac = mat.Find("alphaCutoff")) out.alphaCutoff = (float)ac->Number(0.5);
    // Material extensions: their factors, as each Khronos specification names them and gives their defaults.
    if (const JVal* ext = mat.Find("extensions"); ext && ext->type == JVal::Obj) {
        auto num = [](const JVal* o, const char* k, float def) { const JVal* v = o ? o->Find(k) : nullptr; return v ? (float)v->Number(def) : def; };
        auto vec3 = [](const JVal* o, const char* k, float* out3) {
            const JVal* v = o ? o->Find(k) : nullptr;
            if (v && v->type == JVal::Arr) for (int i = 0; i < 3 && i < (int)v->arr.size(); ++i) out3[i] = (float)v->arr[i].Number(out3[i]);
        };
        if (const JVal* e = ext->Find("KHR_materials_clearcoat")) {
            out.hasClearcoat = true;
            out.clearcoat = num(e, "clearcoatFactor", 0.0f);
            out.clearcoatRoughness = num(e, "clearcoatRoughnessFactor", 0.0f);
            if (int im = texImage(e->Find("clearcoatTexture")); im >= 0) out.clearcoatTex = ImageFilePath(doc, im, modelPath);
            if (int im = texImage(e->Find("clearcoatRoughnessTexture")); im >= 0) out.clearcoatRoughnessTex = ImageFilePath(doc, im, modelPath);
        }
        if (const JVal* e = ext->Find("KHR_materials_sheen")) {
            out.hasSheen = true;
            vec3(e, "sheenColorFactor", out.sheenColor);
            out.sheenRoughness = num(e, "sheenRoughnessFactor", 0.0f);
            if (int im = texImage(e->Find("sheenColorTexture")); im >= 0) out.sheenColorTex = ImageFilePath(doc, im, modelPath);
            if (int im = texImage(e->Find("sheenRoughnessTexture")); im >= 0) out.sheenRoughnessTex = ImageFilePath(doc, im, modelPath);
        }
        if (const JVal* e = ext->Find("KHR_materials_anisotropy")) {
            out.hasAnisotropy = true;
            out.anisotropyStrength = num(e, "anisotropyStrength", 0.0f);
            out.anisotropyRotation = num(e, "anisotropyRotation", 0.0f);
            if (int im = texImage(e->Find("anisotropyTexture")); im >= 0) out.anisotropyTex = ImageFilePath(doc, im, modelPath);
        }
        if (const JVal* e = ext->Find("KHR_materials_transmission")) {
            out.hasTransmission = true;
            out.transmission = num(e, "transmissionFactor", 0.0f);
        }
        if (const JVal* e = ext->Find("KHR_materials_ior")) {
            out.hasIor = true;
            out.ior = num(e, "ior", 1.5f);
        }
        if (const JVal* e = ext->Find("KHR_materials_emissive_strength")) out.emissiveStrength = num(e, "emissiveStrength", 1.0f);
        if (const JVal* e = ext->Find("KHR_materials_diffuse_transmission")) {
            out.hasDiffuseTransmission = true;
            out.diffuseTransmission = num(e, "diffuseTransmissionFactor", 0.0f);
            vec3(e, "diffuseTransmissionColorFactor", out.diffuseTransmissionColor);
        }
        if (const JVal* e = ext->Find("KHR_materials_volume")) {
            out.hasVolume = true;
            out.thickness = num(e, "thicknessFactor", 0.0f);
            vec3(e, "attenuationColor", out.attenuationColor);
            out.attenuationDistance = num(e, "attenuationDistance", 0.0f);   // absent: infinite (no absorption)
        }
    }
    return out;
}
inline GltfMat ResolveMeshMaterial(const GltfDoc& doc, int meshIndex, const std::string& modelPath) {
    return ResolveMaterial(doc, MeshMaterialIndex(doc, meshIndex), modelPath);
}

// ---- Per-primitive access (for splitting a multi-material mesh) ----
inline int MeshPrimitiveCount(const GltfDoc& doc, int meshIndex) {
    const JVal* meshes = doc.root.Find("meshes");
    if (!meshes || meshIndex < 0 || meshIndex >= (int)meshes->arr.size()) return 0;
    const JVal* prims = meshes->arr[meshIndex].Find("primitives");
    return prims ? (int)prims->arr.size() : 0;
}
inline int PrimitiveMaterial(const GltfDoc& doc, int meshIndex, int primIndex) {
    const JVal* meshes = doc.root.Find("meshes");
    if (!meshes || meshIndex < 0 || meshIndex >= (int)meshes->arr.size()) return -1;
    const JVal* prims = meshes->arr[meshIndex].Find("primitives");
    if (!prims || primIndex < 0 || primIndex >= (int)prims->arr.size()) return -1;
    const JVal* mi = prims->arr[primIndex].Find("material");
    return mi ? mi->Int(-1) : -1;
}
// Build the geometry of a SINGLE primitive into its own Mesh (for material splitting).
inline Mesh BuildPrimitiveMesh(const GltfDoc& doc, int meshIndex, int primIndex) {
    Mesh mesh;
    const JVal* meshes = doc.root.Find("meshes");
    if (!meshes || meshIndex < 0 || meshIndex >= (int)meshes->arr.size()) return mesh;
    const JVal* prims = meshes->arr[meshIndex].Find("primitives");
    if (!prims || primIndex < 0 || primIndex >= (int)prims->arr.size()) return mesh;
    AppendPrimitive(doc, prims->arr[primIndex], mesh);
    if (mesh.normals.size() != mesh.vertices.size()) mesh.normals.clear();
    if (mesh.uvs.size()     != mesh.vertices.size()) mesh.uvs.clear();
    return mesh;
}

// Base-color texture path for the whole model (first textured mesh) — used by the
// merged LoadGLTF path where all primitives collapse into one Mesh.
inline std::string ResolveBaseColorTexture(const GltfDoc& doc, const std::string& modelPath) {
    const JVal* meshes = doc.root.Find("meshes"); if (!meshes) return {};
    for (int i = 0; i < (int)meshes->arr.size(); ++i) {
        std::string p = ResolveMeshTexture(doc, i, modelPath);
        if (!p.empty()) return p;
    }
    return {};
}

} // namespace gltf_detail

// Load a glTF/GLB file into one merged Mesh. `ok` (optional) reports success;
// `outTexture` (optional) receives the base-color texture's file path (external
// images are referenced in place, embedded ones extracted next to the model).
inline Mesh LoadGLTF(const std::string& path, bool* ok = nullptr, std::string* outTexture = nullptr) {
    using namespace gltf_detail;
    Mesh mesh;
    GltfDoc doc = LoadDoc(path);
    const JVal* meshes = doc.ok ? doc.root.Find("meshes") : nullptr;
    if (!meshes) { if (ok) *ok = false; return mesh; }
    for (const JVal& m : meshes->arr)
        if (const JVal* prims = m.Find("primitives"))
            for (const JVal& prim : prims->arr)
                if (!AppendPrimitive(doc, prim, mesh)) { if (ok) *ok = false; return Mesh{}; }
    if (mesh.normals.size() != mesh.vertices.size()) mesh.normals.clear();
    if (mesh.uvs.size()     != mesh.vertices.size()) mesh.uvs.clear();
    if (outTexture) { std::string t = ResolveBaseColorTexture(doc, path); if (!t.empty()) *outTexture = t; }
    Mesh::NormalizeImportScale(mesh);   // cm/mm exports land at a usable size
    if (ok) *ok = !mesh.vertices.empty();
    return mesh;
}

} // namespace okay
