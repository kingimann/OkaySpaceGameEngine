#pragma once
// ---------------------------------------------------------------------------------------------------------------------
// ReflectionProbe: a local reflection for the area around it (feature map 38.13.15; docs/rendering/okay_renderer.md,
// "Reflection probes"). OkayRenderer draws the scene seen from the object's position into a cube, prefilters it by
// roughness like the sky's environment, and shiny surfaces inside the probe's box reflect it instead of the sky, with the
// reflection moved to where the box's walls are (box projection), fading to the sky over `blendDistance` at the box's
// edge. Two probes can cover a surface at once; the smaller box wins where they overlap.
// The cube is drawn once, again when the probe moves, its box or resolution changes, or Rebake() is called; it is not
// redrawn every frame (moving things are not in it until the next bake).
// The box is centred on the object and lines up with the world's axes (the object's rotation and scale do not turn it).
// Our own component, written from the idea of parallax-corrected local cubemaps (S. Lagarde, A. Zanuttini, "Local
// Image-based Lighting With Parallax-corrected Cubemap", SIGGRAPH 2012 talk) and the ray-box slab test.
// ---------------------------------------------------------------------------------------------------------------------
#include "okay/Math/Vec3.hpp"
#include "okay/Scene/Component.hpp"

namespace okay {

class ReflectionProbe final : public Component {
public:
    Vec3 size{10.0f, 6.0f, 10.0f};   ///< the box the reflection covers, in metres, centred on the object
    float blendDistance = 1.0f;      ///< metres inside the box over which it fades to the sky (0: a hard edge)
    int resolution = 64;             ///< texels per cube face: 64, 128 or 256 (32 is raised to 64)
    float intensity = 1.0f;          ///< brightness of the reflection
    bool boxProjection = true;       ///< reflect the box's walls where they are (rooms); off: as if infinitely far (outdoors)
    int bakeVersion = 0;             ///< runtime: raised by Rebake(); a renderer that saw another value draws the cube again

    void Rebake() { ++bakeVersion; }
    /// The face size actually used: `resolution` rounded up to 64, 128 or 256 (64 at least: its irradiance level, which
    /// lights the box's surfaces, needs a cube of 64 or more).
    int FaceSize() const {
        const int r = resolution;
        return r <= 64 ? 64 : r <= 128 ? 128 : 256;
    }
};

} // namespace okay
