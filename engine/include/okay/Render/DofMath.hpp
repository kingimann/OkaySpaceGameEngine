#pragma once
// ---------------------------------------------------------------------------
// Depth of field, the maths in one place (OkayRenderer's bokeh pass: ThinLensCoc below).
//
// The algorithm the post chain runs (rhi::PostChain, RHI/PostChain.cpp: one OkayShader source for every
// backend), written once more here in C++ so it can be unit tested on the CPU, and so the software
// renderer (SoftwareRenderer.hpp ApplySceneDof) uses the SAME focus maths:
//
//   1. Depth: the half-resolution depth pass the ambient occlusion already uses
//      (view depth / far, far = 150 world units; see SsaoMath.hpp).
//   2. Blur: a half-resolution premultiplied copy of the finished frame, two rounds of
//      the 9-tap gaussian. (The software renderer uses its own 9-tap binomial and the
//      same focus maths.)
//   3. Mix: out = mix(sharp, blurred, coc), where coc (0..1) says how far the
//      pixel's distance is outside the focus range. The blurred copy and the mix
//      are premultiplied by the frame's coverage (alpha), so a pixel nothing
//      covered (where the host paints its sky) stays transparent:
//          coc = clamp((|d - focus| - range / 2) / range, 0, 1)
//      Pixels with depth >= 0.995 are sky: treated as 4 x far away.
//
// The settings are the scene's Post-processing "Depth of field" switch, "Focus
// distance" (post.dofFocus) and "Focus range" (post.dofRange). Nothing here
// changes an existing scene: depth of field stays off unless the switch is on.
//
// The constants are macros so the C++ and the pass's OkayShader source (PostChain.cpp)
// are built from the same literals. test_dof_math.cpp checks both.
//
// The CPU functions are unit tested here; the pass runs on the RHI's Software and OpenGL devices in
// the tests (rhi, rhi_gl); Direct3D is UNVERIFIED (compile-checked with MinGW only).
// ---------------------------------------------------------------------------
#include <cmath>

#define OKAY_DOF_STR2(x) #x
#define OKAY_DOF_STR(x) OKAY_DOF_STR2(x)

#define OKAY_DOF_BACKGROUND 0.995   // depth at or beyond this is sky
#define OKAY_DOF_SKY_MUL 4.0        // sky counts as far * this away
#define OKAY_DOF_HALF 0.5           // the in-focus zone is range * this each side of focus
#define OKAY_DOF_MIN_RANGE 1e-3     // guards the divide

namespace okay {
namespace dof {

constexpr float kBackground = (float)OKAY_DOF_BACKGROUND;
constexpr float kSkyMul = (float)OKAY_DOF_SKY_MUL;
constexpr float kHalf = (float)OKAY_DOF_HALF;
constexpr float kMinRange = (float)OKAY_DOF_MIN_RANGE;

/// World distance for a normalised depth `dn` (sky counts as 4 x far).
inline float Distance(float dn, float farDist) {
    return dn >= kBackground ? farDist * kSkyMul : dn * farDist;
}

/// Circle of confusion, 0 (sharp) .. 1 (fully blurred), for world distance `d`.
inline float Coc(float d, float focus, float range) {
    const float r = range > kMinRange ? range : kMinRange;
    float c = (std::fabs(d - focus) - range * kHalf) / r;
    return c < 0.0f ? 0.0f : (c > 1.0f ? 1.0f : c);
}

/// OkayRenderer's bokeh depth of field (bokeh.okayshader): the thin-lens circle of confusion, as a diameter in pixels of
/// a picture `imageHeight` pixels tall. A lens of focal length f (`focalMm`) at f-number N (`fStop`) has an aperture A =
/// f / N; focused at distance S1 (`focus`, world units = metres), a point at distance S2 (`d`) is spread over a circle of
/// diameter c = A f |S2 - S1| / (S2 (S1 - f)) on the sensor (the thin-lens equation 1/f = 1/S + 1/I solved for the two
/// image distances); the sensor (`sensorMm` tall) covers the picture's height. 0 when the lens cannot focus there.
inline float ThinLensCoc(float d, float focus, float focalMm, float fStop, float sensorMm, float imageHeight) {
    const float f = focalMm * 0.001f;
    if (!(fStop > 0.0f) || !(f > 0.0f) || !(sensorMm > 0.0f) || focus <= f || d <= 0.0f) return 0.0f;
    const float A = f / fStop;
    const float c = A * f * std::fabs(d - focus) / (d * (focus - f));
    return c / (sensorMm * 0.001f) * imageHeight;
}

/// The final mix for one channel.
inline float Mix(float sharp, float blurred, float coc) { return sharp + (blurred - sharp) * coc; }

} // namespace dof
} // namespace okay
