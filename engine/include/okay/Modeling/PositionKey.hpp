#pragma once
// A position as three whole numbers, so corners at one place can be found with a hash table (welding, the
// parts of a model that hang together). One home for it: PolyMesh::FromMesh and SelectOps each had their own
// with a `long`, which is 32 bits on Windows and 64 on Linux, so a corner far from the middle of the model gave
// a different answer on the two (std::lround out of range is not defined).
//
// The numbers are 64 bits on every platform, a coordinate too far away to fit is held at the end of the range
// and one that is not a number gets one fixed value, so nothing here is ever undefined.
//
// Written from: rounding to a grid (v * steps per unit, to the nearest whole number). Our own code.
#include "okay/Math/Vec3.hpp"
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace okay::modeling {

/// True when all three numbers of a position are real numbers (not "not a number", not infinite).
inline bool PositionIsNumber(const Vec3& p) { return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z); }

/// One coordinate as a whole number of 1/stepsPerUnit steps. The same on every platform.
inline std::int64_t GridCoord(float v, double stepsPerUnit) {
    constexpr double kEnd = 9.0e18;                              // inside the 64-bit range, with room to spare
    constexpr std::int64_t kNotANumber = INT64_MIN;
    const double scaled = (double)v * stepsPerUnit;
    if (std::isnan(scaled)) return kNotANumber;
    if (scaled >= kEnd) return (std::int64_t)kEnd;
    if (scaled <= -kEnd) return -(std::int64_t)kEnd;
    return (std::int64_t)std::llround(scaled);
}

struct PositionKey {
    std::int64_t x = 0, y = 0, z = 0;
    bool operator==(const PositionKey& o) const { return x == o.x && y == o.y && z == o.z; }
    bool operator!=(const PositionKey& o) const { return !(*this == o); }
};
/// The key of a position on a grid of `stepsPerUnit` steps per unit (1e5 = corners closer than 0.00001 are one).
inline PositionKey KeyOfPosition(const Vec3& p, double stepsPerUnit) {
    return {GridCoord(p.x, stepsPerUnit), GridCoord(p.y, stepsPerUnit), GridCoord(p.z, stepsPerUnit)};
}
/// For std::unordered_map<PositionKey, ...>. Unsigned arithmetic only, so it cannot overflow.
struct PositionKeyHash {
    std::size_t operator()(const PositionKey& k) const {
        std::uint64_t h = (std::uint64_t)k.x * 0x9E3779B97F4A7C15ull;
        h ^= (std::uint64_t)k.y + 0x7F4A7C15ull + (h << 6) + (h >> 2);
        h ^= (std::uint64_t)k.z * 0xC2B2AE3D27D4EB4Full + (h << 6) + (h >> 2);
        return (std::size_t)h;
    }
};

} // namespace okay::modeling
