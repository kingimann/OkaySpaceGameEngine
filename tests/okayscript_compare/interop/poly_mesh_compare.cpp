// A comparative port (design note 89): the engine's polygon mesh and its .okaymesh files
// (engine/src/Modeling/PolyMesh.cpp, okay::modeling::PolyMesh) against their OkayScript port
// (okayscript/engine/modeling/poly_mesh.okay through poly_mesh_c.okay, compiled with `okayscript build --emit obj` and
// linked here). Both sides read the same texts: every .okaymesh file in examples/modeling, the files the C++ writes for
// generated meshes, damaged copies of both (bytes changed, removed, added, lines cut, repeated or swapped, numbers
// changed) and random record lines. They must agree on whether a text is read and on the error text; for a text that
// is read, on everything read (every float as the same bits) and on the text Serialize writes. Generated meshes (random
// corners, bad indices, repeated corners, concave and twisted polygons, UVs of the wrong count, colours, slots, NaN
// and infinite numbers) are also built on both sides and checked with Serialize, Edges, Check, EulerCharacteristic,
// CountFaces, CountNgons, FaceNormal and TriangulateFace of every face, and the seam, crease and bevel-weight edits.
// FromMesh and ToMesh are not ported yet. Every random draw is in a statement of its own (C++ leaves the order of
// operands open, and g++ for AArch64 takes them in another order than for x86-64). Linux C++ only (the C++ reads numbers with libstdc++'s streams, which the
// port follows; another standard library may read a damaged number differently). Our own code.
#include "c_abi.hpp"
#include "../../../engine/src/Modeling/PolyMesh.cpp"

#include "compare_util.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using okay::Color;
using okay::EdgeCrease;
using okay::Vec2;
using okay::Vec3;
using okay::modeling::PolyFace;
using okay::modeling::PolyMesh;

extern "C" {
OKAY_C uint64_t okay_polymesh_new();
OKAY_C void okay_polymesh_destroy(uint64_t h);
OKAY_C uint64_t okay_polymesh_parse(const char* text, uint64_t n, char* err, uint64_t room, uint64_t* errLen);
OKAY_C uint64_t okay_polymesh_serialize(uint64_t h, char* out, uint64_t room);
OKAY_C void okay_polymesh_add_vert(uint64_t h, Vec3 v);
OKAY_C void okay_polymesh_add_face(uint64_t h, const int32_t* v, uint64_t nv, const Vec2* uv, uint64_t nuv, int32_t material,
                                   bool hasColor, Color color);
OKAY_C void okay_polymesh_add_slot(uint64_t h, Color c);
OKAY_C void okay_polymesh_add_vcolor(uint64_t h, Color c);
OKAY_C void okay_polymesh_set_seam(uint64_t h, int32_t a, int32_t b, bool on);
OKAY_C void okay_polymesh_set_crease(uint64_t h, int32_t a, int32_t b, float w);
OKAY_C void okay_polymesh_set_bevel(uint64_t h, int32_t a, int32_t b, float w);
OKAY_C bool okay_polymesh_is_seam(uint64_t h, int32_t a, int32_t b);
OKAY_C float okay_polymesh_crease_of(uint64_t h, int32_t a, int32_t b);
OKAY_C float okay_polymesh_bevel_of(uint64_t h, int32_t a, int32_t b);
OKAY_C void okay_polymesh_counts(uint64_t h, uint64_t* out, uint64_t n);
OKAY_C Vec3 okay_polymesh_vert(uint64_t h, uint64_t i);
OKAY_C Color okay_polymesh_slot(uint64_t h, uint64_t i);
OKAY_C Color okay_polymesh_vcolor(uint64_t h, uint64_t i);
OKAY_C uint64_t okay_polymesh_face(uint64_t h, uint64_t i, int32_t* v, uint64_t room, Vec2* uv, uint64_t uvRoom, uint64_t* nuv,
                                   int32_t* material, bool* hasColor, Color* color);
OKAY_C void okay_polymesh_seam(uint64_t h, uint64_t i, int32_t* a, int32_t* b);
OKAY_C EdgeCrease okay_polymesh_crease(uint64_t h, uint64_t i);
OKAY_C EdgeCrease okay_polymesh_bevel(uint64_t h, uint64_t i);
OKAY_C uint64_t okay_polymesh_edges(uint64_t h, PolyMesh::Edge* out, uint64_t room);
OKAY_C void okay_polymesh_check(uint64_t h, PolyMesh::Report* out);
OKAY_C int32_t okay_polymesh_euler(uint64_t h);
OKAY_C int32_t okay_polymesh_count_faces(uint64_t h, int32_t corners);
OKAY_C int32_t okay_polymesh_count_ngons(uint64_t h);
OKAY_C Vec3 okay_polymesh_face_normal(uint64_t h, int32_t face);
OKAY_C uint64_t okay_polymesh_triangulate(uint64_t h, int32_t face, int32_t* out, uint64_t room);
OKAY_C bool okay_polymesh_is_path(const char* path, uint64_t n);
}

namespace {

InputRandom rnd(0x6A09E667F3BCC909ULL);
bool clean = false;   // a generated mesh with no NaN or infinite numbers and no corner that is not a vertex (its text reads back)

// ---- one canonical text of everything a mesh holds (floats as their bits), from each side

void Hex(std::string& o, float f) {
    char b[16];
    std::snprintf(b, sizeof b, " %08x", Bits(f));
    o += b;
}
void Int(std::string& o, long long v) {
    o += ' ';
    o += std::to_string(v);
}
void ColorText(std::string& o, const Color& c) {
    Hex(o, c.r);
    Hex(o, c.g);
    Hex(o, c.b);
    Hex(o, c.a);
}

std::string DumpCpp(const PolyMesh& m) {
    std::string o;
    for (const Vec3& v : m.verts) { o += "v"; Hex(o, v.x); Hex(o, v.y); Hex(o, v.z); o += '\n'; }
    for (const PolyFace& f : m.faces) {
        o += "f";
        for (int v : f.verts) Int(o, v);
        o += " uv";
        for (const Vec2& t : f.uvs) { Hex(o, t.x); Hex(o, t.y); }
        Int(o, f.material);
        Int(o, f.hasColor);
        ColorText(o, f.color);
        o += '\n';
    }
    for (const Color& c : m.slotColors) { o += "slot"; ColorText(o, c); o += '\n'; }
    for (const Color& c : m.vertColors) { o += "vcolor"; ColorText(o, c); o += '\n'; }
    for (const auto& s : m.seams) { o += "seam"; Int(o, s.first); Int(o, s.second); o += '\n'; }
    for (const EdgeCrease& c : m.creases) { o += "crease"; Int(o, c.a); Int(o, c.b); Hex(o, c.w); o += '\n'; }
    for (const EdgeCrease& c : m.bevelWeights) { o += "bevelw"; Int(o, c.a); Int(o, c.b); Hex(o, c.w); o += '\n'; }
    return o;
}

std::string DumpOkay(uint64_t h) {
    uint64_t n[7];
    okay_polymesh_counts(h, n, 7);
    std::string o;
    for (uint64_t i = 0; i < n[0]; ++i) {
        const Vec3 v = okay_polymesh_vert(h, i);
        o += "v"; Hex(o, v.x); Hex(o, v.y); Hex(o, v.z); o += '\n';
    }
    std::vector<int32_t> verts;
    std::vector<Vec2> uvs;
    for (uint64_t i = 0; i < n[1]; ++i) {
        uint64_t nuv = 0;
        int32_t material = 0;
        bool hasColor = false;
        Color color{};
        const uint64_t nv = okay_polymesh_face(h, i, nullptr, 0, nullptr, 0, &nuv, &material, &hasColor, &color);
        verts.assign(nv, 0);
        uvs.assign(nuv, Vec2{});
        okay_polymesh_face(h, i, verts.data(), nv, uvs.data(), nuv, &nuv, &material, &hasColor, &color);
        o += "f";
        for (int32_t v : verts) Int(o, v);
        o += " uv";
        for (const Vec2& t : uvs) { Hex(o, t.x); Hex(o, t.y); }
        Int(o, material);
        Int(o, hasColor);
        ColorText(o, color);
        o += '\n';
    }
    for (uint64_t i = 0; i < n[2]; ++i) { o += "slot"; ColorText(o, okay_polymesh_slot(h, i)); o += '\n'; }
    for (uint64_t i = 0; i < n[3]; ++i) { o += "vcolor"; ColorText(o, okay_polymesh_vcolor(h, i)); o += '\n'; }
    for (uint64_t i = 0; i < n[4]; ++i) {
        int32_t a = 0, b = 0;
        okay_polymesh_seam(h, i, &a, &b);
        o += "seam"; Int(o, a); Int(o, b); o += '\n';
    }
    for (uint64_t i = 0; i < n[5]; ++i) {
        const EdgeCrease c = okay_polymesh_crease(h, i);
        o += "crease"; Int(o, c.a); Int(o, c.b); Hex(o, c.w); o += '\n';
    }
    for (uint64_t i = 0; i < n[6]; ++i) {
        const EdgeCrease c = okay_polymesh_bevel(h, i);
        o += "bevelw"; Int(o, c.a); Int(o, c.b); Hex(o, c.w); o += '\n';
    }
    return o;
}

std::string SerializeOkay(uint64_t h) {
    const uint64_t n = okay_polymesh_serialize(h, nullptr, 0);
    std::string s(n, '\0');
    okay_polymesh_serialize(h, s.empty() ? nullptr : &s[0], n);
    return s;
}

// Show the first difference of two texts (at most 10 shown per kind).
bool SameText(const std::string& a, const std::string& b, const char* what, int i) {
    if (a == b) return true;
    static int shown = 0;
    if (shown++ < 10) {
        size_t k = 0;
        while (k < a.size() && k < b.size() && a[k] == b[k]) ++k;
        const size_t from = k > 40 ? k - 40 : 0;
        std::printf("  %s #%d: differ at byte %zu (C++ %zu bytes, OkayScript %zu)\n    C++:        [%s]\n    OkayScript: [%s]\n",
                    what, i, k, a.size(), b.size(), a.substr(from, 80).c_str(), b.substr(from, 80).c_str());
    }
    return false;
}

// ---- reading a text on both sides

struct ParseCounts {
    int texts = 0, refused = 0, bad = 0;
};

// Both sides read `text`: the same answer, the same error, the same contents and the same text written back.
bool CompareParse(const std::string& text, const char* what, int i, ParseCounts& c) {
    ++c.texts;
    PolyMesh m;
    std::string err;
    const bool ok = PolyMesh::Parse(text, m, &err);
    uint64_t errLen = 0;
    char errBuf[512];
    const uint64_t h = okay_polymesh_parse(text.data(), text.size(), errBuf, sizeof errBuf, &errLen);
    std::string okayErr(errBuf, std::min<uint64_t>(errLen, sizeof errBuf));
    if (errLen > sizeof errBuf) {
        okayErr.assign(errLen, '\0');
        okay_polymesh_parse(text.data(), text.size(), &okayErr[0], errLen, &errLen);
    }
    bool same = true;
    if (ok != (h != 0)) {
        static int shown = 0;
        if (shown++ < 10)
            std::printf("  %s #%d: C++ %s (%s), OkayScript %s (%s)\n", what, i, ok ? "read it" : "refused it", err.c_str(),
                        h ? "read it" : "refused it", okayErr.c_str());
        same = false;
    } else if (!ok) {
        ++c.refused;
        same = SameText(err, okayErr, what, i);
    } else {
        same = SameText(DumpCpp(m), DumpOkay(h), what, i);
        same = SameText(m.Serialize(), SerializeOkay(h), what, i) && same;
    }
    if (h) okay_polymesh_destroy(h);
    if (!same) ++c.bad;
    return same;
}

// ---- generated meshes

float Num() {
    const uint64_t r = rnd.Next();
    if (clean && (r % 40 == 2 || r % 40 == 3)) return float(int64_t(r >> 40) % 2001 - 1000) * 0.001f;
    switch (r % 40) {
    case 0: return 0.0f;
    case 1: return -0.0f;
    case 2: return r % 3 == 0 ? NAN : (r % 3 == 1 ? INFINITY : -INFINITY);
    case 3: { uint32_t b = uint32_t(r >> 32); float f; std::memcpy(&f, &b, 4); return f; }   // any bits
    case 4: return float(int64_t(r >> 40) % 21 - 10);                                         // whole numbers: flat faces
    case 5: return float(int64_t(r >> 40) % 2001 - 1000) * 1e-7f;                             // tiny
    default: return RandIn(rnd, -10.0f, 10.0f);
    }
}
Color RandColor() {
    if (rnd.Below(4) == 0) return Color{1, 1, 1, 1};
    return Color{rnd.Below(8) ? RandIn(rnd, 0, 1) : Num(), RandIn(rnd, 0, 1), RandIn(rnd, 0, 1), rnd.Below(2) ? 1.0f : RandIn(rnd, 0, 1)};
}

// A mesh built the same way on both sides: the C++ one in `m`, the OkayScript one returned. The polygons are often
// real ones (a regular or star-shaped loop on a tilted plane, convex, concave or twisted), sometimes random corners.
uint64_t Generate(PolyMesh& m) {
    m = PolyMesh{};
    const uint64_t h = okay_polymesh_new();
    int nv = int(rnd.Below(60));   // each draw in its own statement: C++ does not fix the order of a `+`'s operands
    if (rnd.Below(10) != 0) nv += 3;
    const int shape = int(rnd.Below(3));
    for (int i = 0; i < nv; ++i) {
        Vec3 v;
        if (shape == 0) {
            v = Vec3{Num(), Num(), Num()};
        } else {   // points around a circle in a tilted plane (some pulled in: concave), sometimes all on one line
            const float a = float(i) * 6.2831853f / float(nv);
            const float r = (shape == 2 && i % 2) ? RandIn(rnd, 0.1f, 1.0f) : 1.0f;
            const float x = r * std::cos(a), y = rnd.Below(30) == 0 ? 0.0f : r * std::sin(a);
            v = Vec3{x, y * 0.6f, y * 0.8f + (rnd.Below(8) == 0 ? RandIn(rnd, -0.2f, 0.2f) : 0.0f)};
        }
        m.verts.push_back(v);
        okay_polymesh_add_vert(h, v);
    }
    const int nf = int(rnd.Below(12));
    for (int k = 0; k < nf; ++k) {
        PolyFace f;
        const int n = !clean && rnd.Below(20) == 0 ? int(rnd.Below(3)) : 3 + int(rnd.Below(rnd.Below(6) == 0 ? 37 : 6));
        const bool loop = nv > 0 && rnd.Below(2) == 0;   // corners in order around the circle
        const int start = nv > 0 ? int(rnd.Below(uint32_t(nv))) : 0;
        for (int c = 0; c < n; ++c) {
            int v = nv > 0 ? (loop ? (start + c * std::max(1, nv / std::max(n, 1))) % nv : int(rnd.Below(uint32_t(nv)))) : 0;
            if (!clean && rnd.Below(40) == 0) v = rnd.Below(2) ? -1 - int(rnd.Below(5)) : nv + int(rnd.Below(5));   // not a vertex
            if (rnd.Below(2) == 0 && loop && rnd.Below(10) == 0 && c > 0) v = f.verts[c - 1];          // a repeated corner
            f.verts.push_back(v);
        }
        if (rnd.Below(3) == 0) {
            const int nuv = rnd.Below(10) == 0 ? int(rnd.Below(8)) : n;
            for (int c = 0; c < nuv; ++c) f.uvs.push_back(Vec2{rnd.Below(3) ? RandIn(rnd, 0, 1) : Num(), RandIn(rnd, -2, 2)});
        }
        f.material = rnd.Below(3) == 0 ? int(rnd.Below(7)) - 1 : 0;
        f.hasColor = rnd.Below(4) == 0;
        if (f.hasColor || rnd.Below(8) == 0) f.color = RandColor();
        okay_polymesh_add_face(h, f.verts.data(), f.verts.size(), f.uvs.data(), f.uvs.size(), f.material, f.hasColor, f.color);
        m.faces.push_back(f);
    }
    for (int i = 0, n = int(rnd.Below(4)); i < n; ++i) {
        const Color c = RandColor();
        m.slotColors.push_back(c);
        okay_polymesh_add_slot(h, c);
    }
    for (int i = 0, n = rnd.Below(3) == 0 ? int(rnd.Below(uint32_t(nv + 3))) : 0; i < n; ++i) {
        const Color c = RandColor();
        m.vertColors.push_back(c);
        okay_polymesh_add_vcolor(h, c);
    }
    // seam, crease and bevel-weight edits: set, change, clear (zero, negative, NaN, infinite and above-one weights)
    for (int i = 0, n = int(rnd.Below(25)); i < n; ++i) {
        int a = int(rnd.Below(uint32_t(nv + 2))) - 1, b = rnd.Below(6) == 0 ? a : int(rnd.Below(uint32_t(nv + 2))) - 1;
        if (clean) {   // vertices that are there (a seam, crease or weight on a missing vertex is refused when read)
            a = nv > 0 ? std::min(std::max(a, 0), nv - 1) : 0;
            b = nv > 0 ? std::min(std::max(b, 0), nv - 1) : 0;
        }
        const uint32_t kind = rnd.Below(3);
        float w = rnd.Below(5) == 0 ? Num() : (rnd.Below(4) == 0 ? 0.0f : RandIn(rnd, -0.5f, 3.0f));
        if (kind == 0) {
            const bool on = rnd.Below(3) != 0;
            m.SetSeam(a, b, on);
            okay_polymesh_set_seam(h, a, b, on);
        } else if (kind == 1) {
            m.SetCrease(a, b, w);
            okay_polymesh_set_crease(h, a, b, w);
        } else {
            m.SetBevelWeight(a, b, w);
            okay_polymesh_set_bevel(h, a, b, w);
        }
    }
    return h;
}

bool SameReport(const PolyMesh::Report& a, const PolyMesh::Report& b, int i) {
    bool ok = SameIntShown(a.boundaryEdges, b.boundaryEdges, "Check boundaryEdges", i);
    ok = SameIntShown(a.nonManifoldEdges, b.nonManifoldEdges, "Check nonManifoldEdges", i) && ok;
    ok = SameIntShown(a.degenerateFaces, b.degenerateFaces, "Check degenerateFaces", i) && ok;
    ok = SameIntShown(a.badIndices, b.badIndices, "Check badIndices", i) && ok;
    return SameIntShown(a.unusedVerts, b.unusedVerts, "Check unusedVerts", i) && ok;
}

// Everything the port has on one generated mesh; the number of differences.
int CompareMesh(const PolyMesh& m, uint64_t h, int i, int& checks) {
    int bad = 0;
    ++checks;
    if (!SameText(DumpCpp(m), DumpOkay(h), "contents", i)) ++bad;
    ++checks;
    if (!SameText(m.Serialize(), SerializeOkay(h), "Serialize", i)) ++bad;
    const std::vector<PolyMesh::Edge> e = m.Edges();
    std::vector<PolyMesh::Edge> oe(okay_polymesh_edges(h, nullptr, 0));
    okay_polymesh_edges(h, oe.data(), oe.size());
    ++checks;
    bool same = SameIntShown((long long)e.size(), (long long)oe.size(), "Edges count", i);
    for (size_t k = 0; same && k < e.size(); ++k) {
        same = SameIntShown(e[k].a, oe[k].a, "Edges a", i) && SameIntShown(e[k].b, oe[k].b, "Edges b", i) &&
               SameIntShown(e[k].faceCount, oe[k].faceCount, "Edges faceCount", i) &&
               SameIntShown(e[k].f0, oe[k].f0, "Edges f0", i) && SameIntShown(e[k].f1, oe[k].f1, "Edges f1", i);
    }
    if (!same) ++bad;
    PolyMesh::Report r{};
    okay_polymesh_check(h, &r);
    ++checks;
    if (!SameReport(m.Check(), r, i)) ++bad;
    checks += 7;
    if (!SameIntShown(m.EulerCharacteristic(), okay_polymesh_euler(h), "EulerCharacteristic", i)) ++bad;
    for (int c = 2; c <= 6; ++c)
        if (!SameIntShown(m.CountFaces(c), okay_polymesh_count_faces(h, c), "CountFaces", i)) ++bad;
    if (!SameIntShown(m.CountNgons(), okay_polymesh_count_ngons(h), "CountNgons", i)) ++bad;
    for (int f = -1; f <= (int)m.faces.size(); ++f) {
        checks += 2;
        if (!SameVec3(m.FaceNormal(f), okay_polymesh_face_normal(h, f), "FaceNormal", i, true)) ++bad;
        const std::vector<int> t = m.TriangulateFace(f);
        std::vector<int32_t> ot(okay_polymesh_triangulate(h, f, nullptr, 0));
        okay_polymesh_triangulate(h, f, ot.data(), ot.size());
        if (!SameIntShown((long long)t.size(), (long long)ot.size(), "TriangulateFace count", i) ||
            !std::equal(t.begin(), t.end(), ot.begin())) {
            ++bad;
            static int shown = 0;
            if (shown++ < 10) std::printf("  TriangulateFace #%d face %d: the corners differ\n", i, f);
        }
    }
    for (int k = 0; k < 8; ++k) {
        const int a = int(rnd.Below(uint32_t(m.verts.size() + 2))) - 1, b = int(rnd.Below(uint32_t(m.verts.size() + 2))) - 1;
        checks += 3;
        if (!SameIntShown(m.IsSeam(a, b), okay_polymesh_is_seam(h, a, b), "IsSeam", i)) ++bad;
        if (!SameFloat(m.CreaseOf(a, b), okay_polymesh_crease_of(h, a, b), "CreaseOf", i)) ++bad;
        if (!SameFloat(m.BevelWeightOf(a, b), okay_polymesh_bevel_of(h, a, b), "BevelWeightOf", i)) ++bad;
    }
    return bad;
}

// ---- damaged and random texts

const char* const kWords[] = {"okaymesh", "verts", "faces", "v", "f", "uv", "color", "mat", "slot", "vcolor", "seam",
                              "crease", "bevelw", "#", "1", "0", "-1", "3", "4", "2147483648", "-2147483649",
                              "16777216", "16777217", "255", "256", "1e40", "-1e-50", "1.5e", "0x10", "nan", "inf",
                              ".", "-", "+", "1.", ".5", "00012", "1e5e3", "18446744073709551615",
                              "18446744073709551616", "-5", "\r", "\t", "\v", "\f", "1,5", "\xc3\xa9", "\xff", "\x80"};

std::string Damage(std::string t) {
    const int edits = 1 + int(rnd.Below(rnd.Below(4) == 0 ? 20 : 3));
    for (int e = 0; e < edits && !t.empty(); ++e) {
        const size_t at = rnd.Below(uint32_t(t.size()));
        switch (rnd.Below(10)) {
        case 0: t[at] = char(rnd.Below(256)); break;                                     // a byte changed
        case 1: t.erase(at, 1 + rnd.Below(4)); break;                                    // bytes removed
        case 2: t.insert(at, 1, " \t\r\n.-+e0123456789#"[rnd.Below(19)]); break;         // a byte added
        case 3: t.insert(at, std::string(" ") + kWords[rnd.Below(sizeof kWords / sizeof kWords[0])]); break;
        case 4: t.resize(at); break;                                                     // cut short
        case 5: {                                                                         // a line repeated
            const size_t a = t.rfind('\n', at), b = t.find('\n', at);
            const size_t from = a == std::string::npos ? 0 : a + 1, to = b == std::string::npos ? t.size() : b + 1;
            t.insert(to, t.substr(from, to - from));
            break;
        }
        case 6: {                                                                         // a line removed
            const size_t a = t.rfind('\n', at), b = t.find('\n', at);
            const size_t from = a == std::string::npos ? 0 : a + 1, to = b == std::string::npos ? t.size() : b + 1;
            t.erase(from, to - from);
            break;
        }
        case 7: if (std::isdigit((unsigned char)t[at])) t[at] = char('0' + rnd.Below(10)); break;   // a digit changed
        case 8: t.insert(at, "\r"); break;
        default: if (t[at] == ' ') t[at] = "\t\v\f\r"[rnd.Below(4)]; break;              // other white space
        }
    }
    return t;
}

std::string RandomText() {
    std::string t;
    if (rnd.Below(10)) t += rnd.Below(10) ? "okaymesh 1\n" : "okaymesh " + std::string(kWords[rnd.Below(sizeof kWords / sizeof kWords[0])]) + "\n";
    const int lines = int(rnd.Below(14));
    for (int l = 0; l < lines; ++l) {
        const int words = int(rnd.Below(9));
        for (int w = 0; w < words; ++w) {
            if (w) t += ' ';
            if (w == 0 && rnd.Below(2)) {
                static const char* tags[] = {"verts", "faces", "v", "f", "slot", "vcolor", "seam", "crease", "bevelw"};
                t += tags[rnd.Below(9)];
            } else if (rnd.Below(2)) {
                char b[32];
                if (rnd.Below(2)) std::snprintf(b, sizeof b, "%d", rnd.Below(2) ? int(rnd.Below(8)) - 1 : int(rnd.Next() >> 33));
                else std::snprintf(b, sizeof b, "%.9g", double(Num()));
                t += b;
            } else {
                t += kWords[rnd.Below(sizeof kWords / sizeof kWords[0])];
            }
        }
        t += rnd.Below(8) == 0 ? "\r\n" : "\n";
    }
    if (rnd.Below(4) == 0 && !t.empty()) t.pop_back();   // no newline at the end
    return t;
}

std::string ReadFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

} // namespace

int main() {
    // examples/modeling, from this file's folder (tests/okayscript_compare/interop)
    std::string dir = __FILE__;
    dir = dir.substr(0, dir.find_last_of("/\\") + 1) + "../../../examples/modeling/";
    std::vector<std::string> files;
    if (DIR* d = opendir(dir.c_str())) {
        while (dirent* e = readdir(d)) {
            const std::string name = e->d_name;
            if (okay::modeling::IsOkayMeshPath(name)) files.push_back(name);
        }
        closedir(d);
    }
    std::sort(files.begin(), files.end());

    // repository files, then damaged copies of the small ones
    ParseCounts repo, damaged, random, written;
    std::vector<std::string> small;
    long long faces = 0;
    for (size_t i = 0; i < files.size(); ++i) {
        const std::string text = ReadFile(dir + files[i]);
        CompareParse(text, "repository file", int(i), repo);
        PolyMesh m;
        if (PolyMesh::Parse(text, m)) faces += (long long)m.faces.size();
        if (text.size() < 60000) small.push_back(text);
    }
    // (the folder grows, so the line only says whether there are at least 100 files, all read, with over 10,000 faces)
    std::printf("repository files (examples/modeling): %s, %s, %s faces; %d differ\n",
                files.size() >= 100 ? "at least 100" : "FEWER THAN 100", repo.refused == 0 ? "every one read" : "SOME REFUSED",
                faces > 10000 ? "more than 10,000" : "FEWER THAN 10,000", repo.bad);
    if (repo.refused) std::printf("  %d refused\n", repo.refused);
    DifferTotal() += repo.bad;

    // generated meshes: built on both sides, every query, then their written text read back on both sides
    int genBad = 0, checks = 0;
    std::vector<std::string> writtenTexts;
    for (int i = 0; i < 4000; ++i) {
        PolyMesh m;
        clean = i % 2 == 1;
        const uint64_t h = Generate(m);
        genBad += CompareMesh(m, h, i, checks);
        okay_polymesh_destroy(h);
        const std::string text = m.Serialize();
        CompareParse(text, "written text", i, written);
        if (i % 4 == 0) writtenTexts.push_back(text);
    }
    ReportCount("generated meshes, queries", checks, genBad);
    std::printf("generated meshes' texts read back: %d texts, %d refused, %d differ\n", written.texts, written.refused, written.bad);
    DifferTotal() += written.bad;

    for (int i = 0; i < 6000; ++i) {
        const std::string& src = (i % 2 == 0 && !small.empty()) ? small[rnd.Below(uint32_t(small.size()))]
                                                                : writtenTexts[rnd.Below(uint32_t(writtenTexts.size()))];
        CompareParse(Damage(src), "damaged copy", i, damaged);
    }
    std::printf("damaged copies: %d texts, %d refused, %d differ\n", damaged.texts, damaged.refused, damaged.bad);
    DifferTotal() += damaged.bad;
    for (int i = 0; i < 20000; ++i) CompareParse(RandomText(), "random text", i, random);
    std::printf("random record lines: %d texts, %d refused, %d differ\n", random.texts, random.refused, random.bad);
    DifferTotal() += random.bad;

    // IsOkayMeshPath
    const char* paths[] = {"a/b/Rock.okaymesh", "X.OKAYMESH", "rock.obj", "okaymesh", ".okaymesh", "a.OkayMesh", "a.okaymes",
                           "", "a.okaymesh ", "\xff.okaymesh", "a.okaymesh\xc3\xa9"};
    int pathBad = 0;
    for (size_t i = 0; i < sizeof paths / sizeof paths[0]; ++i)
        if (!SameIntShown(okay::modeling::IsOkayMeshPath(paths[i]), okay_polymesh_is_path(paths[i], std::strlen(paths[i])),
                          "IsOkayMeshPath", int(i)))
            ++pathBad;
    ReportCount("IsOkayMeshPath", int(sizeof paths / sizeof paths[0]), pathBad);

    std::printf("%s\n", DifferTotal() == 0 ? "identical" : "DIFFERENT");
    return DifferTotal() == 0 ? 0 : 1;
}
