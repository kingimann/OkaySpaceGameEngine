// The C library's tangent and base-2 logarithm, or, with g_roundedLibm set, the correctly rounded ones
// ((float)tan(double), (float)log2(double)). Include this before any engine header or .cpp: it sends std::tan and
// std::log2 (the engine's Mathf::Tan too) through OkayTestTan and OkayTestLog2. glibc's tanf and log2f are not
// correctly rounded, while okay.math computes in double and rounds once, so a test that sees a difference runs the C++
// again with g_roundedLibm set and needs OkayScript's answer then (design note 84). Our own code.
#pragma once
#include <cmath>

inline bool g_roundedLibm = false;
namespace std {
inline float OkayTestTan(float x) { return ::g_roundedLibm ? float(std::tan(double(x))) : std::tan(x); }
inline double OkayTestTan(double x) { return std::tan(x); }
inline float OkayTestLog2(float x) { return ::g_roundedLibm ? float(std::log2(double(x))) : std::log2(x); }
inline double OkayTestLog2(double x) { return std::log2(x); }
}  // namespace std
#define tan OkayTestTan
#define log2 OkayTestLog2
