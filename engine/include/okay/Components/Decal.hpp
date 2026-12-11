#pragma once
// A decal projector: a picture (a stain, a crack, a sign, bullet holes) projected along this object's
// forward (+Z) axis onto the surfaces inside its box.
//   * OkayRenderer projects it every frame in the lit program (docs/rendering/okay_renderer.md, "Decals"): it changes
//     the base colour, the normal (normalMap) and the roughness of whatever lies in the box, fading with the angle
//     (maxAngle, angleFade) and the distance (fadeDistance), and follows its object when that moves (no Project needed).
//     The cut mesh below is not drawn there.
//   * The older renderers draw a thin mesh laid just above the surfaces, cut from the triangles of the scene's meshes
//     that the box touches. It is built when you press Project (or change a setting in the editor), not every frame.
#include "okay/Scene/Component.hpp"
#include "okay/Math/Vec3.hpp"
#include "okay/Render/Color.hpp"
#include <string>

namespace okay {

class Decal final : public Component {
public:
    std::string texture;               ///< picture; empty = a plain tinted patch
    Color tint{1, 1, 1, 1};            ///< multiplies the picture; alpha fades the whole decal
    Vec3  size{2.0f, 2.0f, 1.0f};      ///< the box: width (x), height (y), and how far it reaches along +Z
    float maxAngle = 75.0f;            ///< surfaces turned more than this many degrees away from the projector get none
    float lift = 0.01f;                ///< how far the decal floats above the surface (stops flicker)
    // OkayRenderer's projected decal:
    std::string normalMap;             ///< a tangent-space normal picture (bumps: cracks, dents; its alpha masks it); empty = none.
                                       ///< With a normal picture and no `texture` the decal only bumps (the colour stays)
    float normalStrength = 1.0f;       ///< how strongly the normal picture tilts the surface
    float roughness = -1.0f;           ///< the surface's roughness where the decal is (0 wet / glossy .. 1); -1 unchanged
    float angleFade = 15.0f;           ///< degrees before maxAngle over which the decal fades out (soft side walls)
    float fadeDistance = 0.0f;         ///< metres from the camera where it has faded out (0: never)

    /// Cut the decal mesh from the scene now and put it on this object's Mesh Renderer (made if missing).
    /// Returns how many triangles it covers (0 = nothing in the box).
    int Project();
    int Triangles() const { return triangles_; }
    void Start() override { if (!projected_) Project(); }
    /// True once Project has run for this component.
    bool Projected() const { return projected_; }

private:
    int triangles_ = 0;
    bool projected_ = false;
};

} // namespace okay
