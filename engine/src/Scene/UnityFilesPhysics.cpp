// Unity project import, physics: the Rigidbody part, the collider parts (BoxCollider, SphereCollider,
// CapsuleCollider, MeshCollider) and the capsule a CharacterController collides with.
//
// Written from: the observable layout of Unity's text files (the fields these documents save, such as `m_Mass`,
// `m_Constraints`, `m_Center` and `m_Direction`, the two names Unity has used for the drags, and what the numbers
// mean, checked by the tests). No Unity code or tool was used.

#include "UnityFilesInternal.hpp"

#include "okay/Physics/Collider3D.hpp"
#include "okay/Physics/Rigidbody3D.hpp"

#include <algorithm>

namespace okay::unityfiles::detail {

bool ConvertRigidbody(Ctx& c, GameObject& go, const Document& d) {
    const Node& b = d.body;
    auto* rb = AddFrom<Rigidbody3D>(go, b);
    rb->mass = (float)b["m_Mass"].Num(1);
    // Unity 6 renamed these two (m_Drag -> m_LinearDamping, m_AngularDrag -> m_AngularDamping).
    rb->drag = (float)b["m_LinearDamping"].Num(b["m_Drag"].Num(0));
    rb->angularDrag = (float)b["m_AngularDamping"].Num(b["m_AngularDrag"].Num(0.05));
    if (!On(b["m_UseGravity"])) rb->gravityScale = 0.0f;
    if (On(b["m_IsKinematic"], false)) rb->bodyType = Rigidbody3D::BodyType::Kinematic;
    rb->continuousCollision = b["m_CollisionDetection"].Num(0) != 0;
    const int f = (int)b["m_Constraints"].Num(0);   // bits: 2 4 8 position x y z, 16 32 64 rotation x y z
    rb->freezeX = (f & 2) != 0;
    rb->freezeY = (f & 4) != 0;
    rb->freezeZ = (f & 8) != 0;
    rb->freezeRotation = (f & 112) == 112;
    if ((f & 112) != 0 && (f & 112) != 112) c.report.Note("a body with only some turning axes locked (all left free)");
    return true;
}

bool ConvertBoxCollider(Ctx&, GameObject& go, const Document& d) {
    const Node& b = d.body;
    auto* bc = AddFrom<BoxCollider3D>(go, b);
    bc->size = Size(b["m_Size"]);
    bc->offset = Pos(b["m_Center"]);
    bc->isTrigger = On(b["m_IsTrigger"], false);
    return true;
}

bool ConvertSphereCollider(Ctx&, GameObject& go, const Document& d) {
    const Node& b = d.body;
    auto* sc = AddFrom<SphereCollider3D>(go, b);
    sc->radius = (float)b["m_Radius"].Num(0.5);
    sc->offset = Pos(b["m_Center"]);
    sc->isTrigger = On(b["m_IsTrigger"], false);
    return true;
}

bool ConvertCapsuleCollider(Ctx&, GameObject& go, const Document& d) {
    const Node& b = d.body;
    auto* cc = AddFrom<CapsuleCollider3D>(go, b);
    cc->radius = (float)b["m_Radius"].Num(0.5);
    cc->height = (float)b["m_Height"].Num(2);
    cc->axis = std::clamp((int)b["m_Direction"].Num(1), 0, 2);
    cc->offset = Pos(b["m_Center"]);
    cc->isTrigger = On(b["m_IsTrigger"], false);
    return true;
}

bool ConvertCharacterController(Ctx& c, GameObject& go, const Document& d) {
    const Node& b = d.body;
    // Unity's only moves when a script says so; ours also reads the keyboard, which would make every walker answer the
    // player. So the body it collides with is kept and the report says what to add.
    auto* cc = AddFrom<CapsuleCollider3D>(go, b);
    cc->radius = (float)b["m_Radius"].Num(0.5);
    cc->height = (float)b["m_Height"].Num(2);
    cc->offset = Pos(b["m_Center"]);
    c.report.Note("character controllers (their capsule collider is kept; add a Character Controller to the one the player moves)");
    return true;
}

bool ConvertMeshCollider(Ctx&, GameObject& go, const Document& d) {
    const Node& b = d.body;
    auto* mc = AddFrom<MeshCollider3D>(go, b);
    mc->isTrigger = On(b["m_IsTrigger"], false);
    return true;
}

}  // namespace okay::unityfiles::detail
