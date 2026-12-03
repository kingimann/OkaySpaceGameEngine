// OkayEngine script API bodies: Physics (3D and 2D) and Input (docs/scripting/okay_api.md).
// Each calls the engine's own classes; written for this engine, no other engine's code.
#include "OkayApiInternal.hpp"
#include "okay/Input/Input.hpp"
#include "okay/Input/InputActions.hpp"
#include "okay/Physics/Collider2D.hpp"
#include "okay/Physics/Collider3D.hpp"
#include "okay/Physics/Physics2D.hpp"
#include "okay/Physics/Physics3D.hpp"
#include "okay/Physics/Rigidbody2D.hpp"
#include "okay/Physics/Rigidbody3D.hpp"
#include <algorithm>
#include <cmath>
#include <set>

namespace okay::okayapi {

namespace {
GameObject* Me(GameObject* self, const V& v) { return NeedObject(self, v, self, "object"); }

// The body of `g`: a 3D one first, else a 2D one; reported when there is neither.
struct Body { Rigidbody3D* b3 = nullptr; Rigidbody2D* b2 = nullptr; };
Body BodyOf(GameObject* g) {
    Body b;
    b.b3 = g->GetComponent<Rigidbody3D>();
    if (!b.b3) b.b2 = g->GetComponent<Rigidbody2D>();
    if (!b.b3 && !b.b2) throw ScriptApiError("'" + g->name + "' has no Rigidbody3D or Rigidbody2D (add one in the Inspector)");
    return b;
}

struct LastHit { Vec3 point, normal; float distance = 0.0f; };
LastHit& Last() { static LastHit h; return h; }
}

// ---- Physics: bodies ----
V PhysicsVelocity(GameObject* self, Args& a) {
    Body b = BodyOf(Me(self, a[0]));
    return V(b.b3 ? b.b3->velocity : Vec3{b.b2->velocity.x, b.b2->velocity.y, 0.0f});
}
V PhysicsSetVelocity(GameObject* self, Args& a) {
    Body b = BodyOf(Me(self, a[1]));
    const Vec3 v = a[0].AsVec3();
    if (b.b3) { b.b3->velocity = v; b.b3->WakeUp(); }
    else { b.b2->velocity = Vec2{v.x, v.y}; b.b2->WakeUp(); }
    return V();
}
V PhysicsPush(GameObject* self, Args& a) {
    Body b = BodyOf(Me(self, a[1]));
    const Vec3 f = a[0].AsVec3();
    if (b.b3) b.b3->AddForce(f); else b.b2->AddForce(Vec2{f.x, f.y});
    return V();
}
V PhysicsKick(GameObject* self, Args& a) {
    Body b = BodyOf(Me(self, a[1]));
    const Vec3 f = a[0].AsVec3();
    if (b.b3) b.b3->AddImpulse(f); else b.b2->AddImpulse(Vec2{f.x, f.y});
    return V();
}
V PhysicsTwist(GameObject* self, Args& a) {
    Body b = BodyOf(Me(self, a[1]));
    const Vec3 t = a[0].AsVec3();
    if (b.b3) b.b3->AddTorque(t); else b.b2->AddTorque(t.z);
    return V();
}
V PhysicsSpin(GameObject* self, Args& a) {
    Body b = BodyOf(Me(self, a[0]));
    return V(b.b3 ? b.b3->angularVelocity : Vec3{0.0f, 0.0f, b.b2->angularVelocity});
}
V PhysicsSetSpin(GameObject* self, Args& a) {
    Body b = BodyOf(Me(self, a[1]));
    const Vec3 w = a[0].AsVec3();
    if (b.b3) { b.b3->angularVelocity = w; b.b3->WakeUp(); }
    else { b.b2->angularVelocity = w.z; b.b2->WakeUp(); }
    return V();
}
V PhysicsMass(GameObject* self, Args& a) {
    Body b = BodyOf(Me(self, a[0]));
    return V(b.b3 ? b.b3->mass : b.b2->mass);
}
V PhysicsSetMass(GameObject* self, Args& a) {
    const float m = a[0].AsFloat();
    if (!std::isfinite(m) || m <= 0.0f) throw ScriptApiError("a mass must be more than 0");
    Body b = BodyOf(Me(self, a[1]));
    if (b.b3) b.b3->mass = m; else b.b2->mass = m;
    return V();
}
V PhysicsSetGravityScale(GameObject* self, Args& a) {
    Body b = BodyOf(Me(self, a[1]));
    const float s = a[0].AsFloat();
    if (b.b3) { b.b3->gravityScale = s; b.b3->WakeUp(); } else { b.b2->gravityScale = s; b.b2->WakeUp(); }
    return V();
}
V PhysicsWorldGravity(GameObject* self, Args&) { return V(NeedScene(self).physics3D().gravity); }
V PhysicsSetWorldGravity(GameObject* self, Args& a) {
    Scene& s = NeedScene(self);
    const Vec3 g = a[0].AsVec3();
    s.physics3D().gravity = g;
    s.physics().gravity = Vec2{g.x, g.y};
    return V();
}

// ---- Physics: queries ----
V PhysicsRay(GameObject* self, Args& a) {
    Scene& s = NeedScene(self);
    Vec3 dir = a[1].AsVec3();
    const float len = dir.Magnitude();
    if (len < 1e-6f) throw ScriptApiError("a ray needs a direction that is not (0, 0, 0)");
    dir = dir * (1.0f / len);
    RaycastHit3D h = s.physics3D().Raycast(s, a[0].AsVec3(), dir, std::max(0.0f, a[2].AsFloat()), nullptr);
    Last() = h.hit ? LastHit{h.point, h.normal, h.distance} : LastHit{};
    return Obj(h.hit ? h.gameObject : nullptr);
}
V PhysicsRay2d(GameObject* self, Args& a) {
    Scene& s = NeedScene(self);
    const Vec3 o = a[0].AsVec3(), d3 = a[1].AsVec3();
    Vec2 dir{d3.x, d3.y};
    const float len = std::sqrt(dir.x * dir.x + dir.y * dir.y);
    if (len < 1e-6f) throw ScriptApiError("a ray needs a direction that is not (0, 0)");
    dir = Vec2{dir.x / len, dir.y / len};
    RaycastHit2D h = s.physics().Raycast(s, Vec2{o.x, o.y}, dir, std::max(0.0f, a[2].AsFloat()), nullptr);
    Last() = h.hit ? LastHit{Vec3{h.point.x, h.point.y, 0.0f}, Vec3{h.normal.x, h.normal.y, 0.0f}, h.distance} : LastHit{};
    return Obj(h.hit ? h.gameObject : nullptr);
}
V PhysicsLastHitPoint(GameObject*, Args&) { return V(Last().point); }
V PhysicsLastHitNormal(GameObject*, Args&) { return V(Last().normal); }
V PhysicsLastHitDistance(GameObject*, Args&) { return V(Last().distance); }
V PhysicsOverlapSphere(GameObject* self, Args& a) {
    Scene& s = NeedScene(self);
    V list = V::MakeArray();
    std::set<std::uint64_t> seen;
    for (Collider3D* c : s.physics3D().OverlapSphere(s, a[0].AsVec3(), std::max(0.0f, a[1].AsFloat())))
        if (c && c->gameObject && seen.insert(c->gameObject->InstanceId()).second) list.AsArray()->push_back(Obj(c->gameObject));
    return list;
}
V PhysicsOverlapCircle(GameObject* self, Args& a) {
    Scene& s = NeedScene(self);
    const Vec3 c3 = a[0].AsVec3();
    V list = V::MakeArray();
    std::set<std::uint64_t> seen;
    for (Collider2D* c : s.physics().OverlapCircle(s, Vec2{c3.x, c3.y}, std::max(0.0f, a[1].AsFloat())))
        if (c && c->gameObject && seen.insert(c->gameObject->InstanceId()).second) list.AsArray()->push_back(Obj(c->gameObject));
    return list;
}
V PhysicsContactPoint(GameObject*, Args&) { return V(CurrentContact().point); }
V PhysicsContactNormal(GameObject*, Args&) { return V(CurrentContact().normal); }
V PhysicsContactSpeed(GameObject*, Args&) { return V(CurrentContact().speed); }

// ---- Input ----
namespace {
char KeyOf(const V& v) {
    const std::string n = v.AsString();
    if (!Input::IsKnownKeyName(n))
        throw ScriptApiError("\"" + n + "\" isn't a key name. Use one of: a-z, 0-9, space, enter, escape, tab, backspace, "
                             "shift, ctrl, alt, up, down, left, right, f1-f12, insert, delete, home, end, pageup, pagedown");
    return Input::KeyFromName(n);
}
std::string ActionOf(const V& v) {
    std::string n = v.AsString();
    if (!InputActions::Has(n))
        throw ScriptApiError("There's no input action called \"" + n + "\" (Move, Look, Jump, Sprint, Crouch, Fire, Aim, "
                             "Interact, Reload, Inventory, Pause, or one the game defined)");
    return n;
}
int PadButtonOf(const V& v) {
    const int b = Input::GamepadButtonFromName(v.AsString());
    if (b < 0) throw ScriptApiError("\"" + v.AsString() + "\" isn't a gamepad button name (a, b, x, y, start, back, lb, rb, ...)");
    return b;
}
int MouseButtonOf(const V& v) {
    const int b = IntArg(v);
    if (b < 0 || b > 4) throw ScriptApiError("a mouse button is 0 (left), 1 (right), 2 (middle), 3 or 4");
    return b;
}
}

V InputKeyHeld(GameObject*, Args& a) { return V(Input::GetKeyGame(KeyOf(a[0]))); }
V InputKeyPressed(GameObject*, Args& a) { return V(Input::GetKeyDownGame(KeyOf(a[0]))); }
V InputKeyReleased(GameObject*, Args& a) { return V(Input::GetKeyUp(KeyOf(a[0]))); }
V InputActionHeld(GameObject*, Args& a) {
    const std::string n = ActionOf(a[0]);
    const int p = IntArg(a[1]);
    return V(p < 0 ? InputActions::Get(n) : InputActions::Get(n, p));
}
V InputActionPressed(GameObject*, Args& a) {
    const std::string n = ActionOf(a[0]);
    const int p = IntArg(a[1]);
    return V(p < 0 ? InputActions::Down(n) : InputActions::Down(n, p));
}
V InputActionReleased(GameObject*, Args& a) {
    const std::string n = ActionOf(a[0]);
    const int p = IntArg(a[1]);
    return V(p < 0 ? InputActions::Up(n) : InputActions::Up(n, p));
}
V InputActionValue(GameObject*, Args& a) {
    const std::string n = ActionOf(a[0]);
    const int p = IntArg(a[1]);
    return V(p < 0 ? InputActions::Value(n) : InputActions::Value(n, p));
}
V InputActionDirection(GameObject*, Args& a) {
    const std::string n = ActionOf(a[0]);
    const int p = IntArg(a[1]);
    const Vec2 v = p < 0 ? InputActions::Vector(n) : InputActions::Vector(n, p);
    return V(Vec3{v.x, v.y, 0.0f});
}
V InputMousePosition(GameObject*, Args&) { const Vec2 m = Input::MousePosition(); return V(Vec3{m.x, m.y, 0.0f}); }
V InputMouseMotion(GameObject*, Args&) { const Vec2 m = Input::MouseDelta(); return V(Vec3{m.x, m.y, 0.0f}); }
V InputMouseWheel(GameObject*, Args&) { return V(Input::MouseWheel()); }
V InputMouseHeld(GameObject*, Args& a) { return V(Input::GetMouseButton(MouseButtonOf(a[0]))); }
V InputMousePressed(GameObject*, Args& a) { return V(Input::GetMouseButtonDown(MouseButtonOf(a[0]))); }
V InputMouseReleased(GameObject*, Args& a) { return V(Input::GetMouseButtonUp(MouseButtonOf(a[0]))); }
V InputPadHeld(GameObject*, Args& a) { return V(Input::GetGamepadButton(PadButtonOf(a[0]), std::max(0, IntArg(a[1])))); }
V InputPadPressed(GameObject*, Args& a) { return V(Input::GetGamepadButtonDown(PadButtonOf(a[0]), std::max(0, IntArg(a[1])))); }
V InputPadStick(GameObject*, Args& a) {
    const std::string side = a[0].AsString();
    const int p = std::max(0, IntArg(a[1]));
    if (side != "left" && side != "right") throw ScriptApiError("a stick is \"left\" or \"right\"");
    const Vec2 v = side == "left" ? Input::GamepadAxis(p) : Input::GamepadRightAxis(p);
    return V(Vec3{v.x, v.y, 0.0f});
}
V InputPadTrigger(GameObject*, Args& a) {
    const std::string side = a[0].AsString();
    if (side != "left" && side != "right") throw ScriptApiError("a trigger is \"left\" or \"right\"");
    return V(Input::GamepadTrigger(side == "left" ? 0 : 1, std::max(0, IntArg(a[1]))));
}
V InputTyping(GameObject*, Args&) { return V(Input::TextFocused()); }

} // namespace okay::okayapi
