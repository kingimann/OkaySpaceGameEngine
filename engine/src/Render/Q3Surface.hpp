#pragma once
// Pieces of a Quake III surface shared by the MD3 and MDC readers (MDC is MD3 with compressed frames; the surface's
// normals, texture coordinates and triangles are stored the same way). Written from the public descriptions of the two
// formats. Internal: not installed.
#include "BinReader.hpp"
#include "ReaderCommon.hpp"
#include <cmath>
#include <cstdint>
#include <vector>

namespace okay {
namespace detail {
namespace q3 {

// The stored normal is two bytes: latitude and longitude as 1/256 of a turn.
inline Vec3 DecodeNormal(std::uint16_t n) {
    const double kPi = 3.14159265358979323846;
    const double lat = (double)(n >> 8) * (2.0 * kPi / 256.0), lng = (double)(n & 255) * (2.0 * kPi / 256.0);
    return Vec3{(float)(std::cos(lat) * std::sin(lng)), (float)(std::sin(lat) * std::sin(lng)), (float)std::cos(lng)};
}

// The texture coordinates: one float pair per vertex at t (the caller checked that they fit), top-down like the picture
// rows, as written (the engine's convention for Quake and DirectX formats). A pair that is not finite or is beyond 1e9
// becomes (0, 0) and counts in nonFinite.
inline std::vector<Vec2> ReadTexCoords(bin::Br& t, std::int32_t nVerts, int& nonFinite) {
    std::vector<Vec2> uv((std::size_t)nVerts);
    for (Vec2& u : uv) {
        float a = t.F32(), c = t.F32();
        if (!std::isfinite(a) || !std::isfinite(c) || std::fabs(a) > 1e9f || std::fabs(c) > 1e9f) { a = 0; c = 0; ++nonFinite; }
        u = Vec2{a, c};
    }
    return uv;
}

// The triangles: three vertex numbers each at tr (the caller checked that they fit). Quake III winds clockwise, so two
// corners swap. A triangle with a vertex number past nVerts is skipped and counts in badVert. nrm (one per vertex) may be
// null: then the soup gets no corner normals.
inline void ReadTriangles(bin::Br& tr, std::int32_t nTris, std::int32_t nVerts, const std::vector<Vec2>& uv,
                          const std::vector<Vec3>* nrm, rc::Soup& soup, int& badVert) {
    soup.ci.reserve((std::size_t)nTris * 3);
    soup.cuv.reserve((std::size_t)nTris * 3);
    if (nrm) soup.cnrm.reserve((std::size_t)nTris * 3);
    for (std::int32_t i = 0; i < nTris; ++i) {
        const std::uint32_t a = tr.U32(), c = tr.U32(), d = tr.U32();
        if (a >= (std::uint32_t)nVerts || c >= (std::uint32_t)nVerts || d >= (std::uint32_t)nVerts) { ++badVert; continue; }
        for (std::uint32_t k : {a, d, c}) {
            soup.ci.push_back(k);
            soup.cuv.push_back(uv[k]);
            if (nrm) soup.cnrm.push_back((*nrm)[k]);
        }
    }
}

} // namespace q3
} // namespace detail
} // namespace okay
