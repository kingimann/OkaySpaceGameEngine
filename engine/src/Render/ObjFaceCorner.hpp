#pragma once
// One corner of a Wavefront OBJ "f" line, shared by the two OBJ readers (MeshObj.cpp for Mesh::LoadObj and
// ModelReaders.cpp for the model importer). Written from the OBJ format description: a corner is "v", "v/vt", "v//vn"
// or "v/vt/vn"; indices are 1-based and a negative index counts back from the last element read so far. Internal: not
// installed.
#include <cstddef>
#include <cstdlib>

namespace okay {
namespace detail {

// Skips spaces, tabs and '\r', then reads one corner at p. False at the end of the line (or input) or when no number
// starts there; p then stays on that character. vi, ti, ni come back 1-based with relative (negative) indices made
// absolute against nPos / nUv / nNrm; 0 means "not given" for ti and ni. Range checks are the caller's.
inline bool ObjFaceCorner(const char*& p, const char* end, std::size_t nPos, std::size_t nUv, std::size_t nNrm,
                          long& vi, long& ti, long& ni) {
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\r')) ++p;
    if (p >= end || *p == '\n') return false;
    char* q = nullptr;
    vi = std::strtol(p, &q, 10); if (q == p) return false; p = q;
    ti = 0; ni = 0;
    if (p < end && *p == '/') {
        ++p;
        if (p < end && *p == '/') { ++p; ni = std::strtol(p, &q, 10); p = q; }
        else {
            ti = std::strtol(p, &q, 10); p = q;
            if (p < end && *p == '/') { ++p; ni = std::strtol(p, &q, 10); p = q; }
        }
    }
    if (vi < 0) vi = (long)nPos + vi + 1;
    if (ti < 0) ti = (long)nUv + ti + 1;
    if (ni < 0) ni = (long)nNrm + ni + 1;
    return true;
}

} // namespace detail
} // namespace okay
