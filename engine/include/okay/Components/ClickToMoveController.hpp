#pragma once
#include "okay/Scene/Component.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/Transform.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Components/MoveSpeed.hpp"
#include "okay/Components/Camera.hpp"
#include "okay/Components/Character.hpp"
#include "okay/Components/CharacterIK.hpp"
#include "okay/Components/StanceControl.hpp"
#include "okay/Physics/Rigidbody3D.hpp"
#include "okay/Physics/Physics3D.hpp"
#include "okay/Physics/PlayerCollision.hpp"
#include "okay/Components/UIAnchor.hpp"     // UICanvas::Width/Height (viewport)
#include "okay/Input/Input.hpp"
#include "okay/Input/GameInput.hpp"
#include "okay/Input/Cursor.hpp"
#include "okay/AI/Navigation.hpp"
#include "okay/Net/NetOwnership.hpp"
#include "okay/Math/Mat4.hpp"
#include "okay/Math/Mathf.hpp"
#include <cmath>

namespace okay {

/// RuneScape / Diablo-style point-and-click movement. Click the ground and the
/// character walks there: the click is unprojected through the scene's main
/// Camera onto a horizontal plane at the player's feet, and the body steers toward
/// that point each frame (turning to face the way it travels) until it arrives.
/// Drives a sibling Rigidbody3D's velocity when present (so it collides), else
/// moves the Transform. A Character component (here or on a child) is animated
/// from movement (idle / walk / run).
///
/// Setup: attach to the player; have a perspective main Camera (a high, angled
/// follow camera reads best). No colliders needed for the ground pick — it uses a
/// flat plane — so it works on any flat-ish floor out of the box.
class ClickToMoveController final : public Behaviour {
public:
    /// Runs before the animation components (Character, ModelAnimator,
    /// AnimStateMachine at 0, IK at 100), so they pose this frame's movement and
    /// state changes, not last frame's.
    int ExecutionOrder() const override { return -10; }
    float walkSpeed   = 4.0f;
    float runSpeed    = 7.0f;
    char  runKey      = 0;          // hold to run (0 = disabled)
    float stopDistance = 0.15f;     // how close counts as "arrived"
    float arriveRadius = 1.2f;      // ease to a stop over the last this-many metres
    float turnSpeed   = 12.0f;      // how fast the body turns toward travel
    float stepOffset  = 0.35f;      // tallest ledge (metres) climbed when moving with no Rigidbody3D; 0 = none
    int   mouseButton = 0;          // which button sets the destination (0=left)
    bool  holdToMove  = false;      // hold the button to keep retargeting (else single clicks)
    bool  driveAnimation = true;    // animate a sibling Character from movement
    bool  footIK = false;           // plant the Character's feet on the ground
    bool  showCursor = true;        // keep the mouse pointer visible (you click to move!)
    float groundY     = 0.0f;       // ground plane height when usePlayerHeight is off
    bool  usePlayerHeight = true;   // pick on the plane at the player's current Y
    /// Route around obstacles (walls, props, holes) — clicks behind a wall walk
    /// AROUND it, Diablo/RuneScape style: over the scene's baked NavMesh when it
    /// has one, else grid A*.
    bool  usePathfinding = true;
    float repathInterval = 0.6f;
    /// Spawn a brief expanding ring at the clicked point (in-game feedback).
    bool  clickMarker = true;
    /// Click on real ground: the click ray stops at the first solid collider (or terrain) whose surface faces up
    /// (a floor, a stair tread, a raised platform), so the player walks up to where the pointer is. A wall, a
    /// trigger or the player's own body is skipped and the flat plane below is used, as before.
    bool  pickColliders = true;
    /// Stop walking when the body has barely moved for `stuckTime` seconds (pressed against a wall or a crowd),
    /// instead of running on the spot forever.
    bool  giveUpWhenStuck = true;
    float stuckTime = 1.0f;
    /// True when the last walk ended by giving up (stuck), false when it arrived or was cleared.
    bool  GaveUp() const { return m_gaveUp; }

    // ---- Follow camera (RuneScape-style: trails the player, looks at it) ----
    bool  followCamera   = true;    // position the main Camera each frame
    float cameraHeight   = 1.0f;    // look target height above the player origin
    float cameraDistance = 12.0f;   // distance from the player
    float minDistance    = 4.0f, maxDistance = 24.0f;
    float cameraYaw      = 0.0f;    // orbit angle (degrees); rotate with middle-drag / Q,E
    float cameraPitch    = 50.0f;   // downward tilt (degrees)
    float minPitch       = 15.0f, maxPitch = 85.0f;
    float rotateSpeed    = 0.3f;    // degrees per pixel of middle-drag
    float keyRotateSpeed = 90.0f;   // degrees/sec for the rotate keys
    char  rotateLeftKey  = 0;       // e.g. 'q' (0 = disabled)
    char  rotateRightKey = 0;       // e.g. 'e'
    float cameraDamping  = 0.0f;    // 0 = snap; higher = smoother follow

    bool HasDestination() const { return m_hasDest; }
    Vec3 Destination()    const { return m_dest; }
    void ClearDestination() { m_hasDest = false; }
    /// Send the player to a world point directly (for scripts / waypoints).
    void MoveTo(const Vec3& worldPoint) { m_dest = worldPoint; m_hasDest = true; ResetStuck(); }

    /// Crouch and prone from scripts (SetStance; no keys by default): a smaller,
    /// slower body that eases between stances.
    StanceControl stanceControl{0, 0, true};
    void SetStance(int s) { stanceControl.Set(s); }

    void Start() override {
        if (footIK) AttachCharacterFootIK(gameObject);
        if (showCursor) Cursor::Capture(false);   // a point-and-click game needs the pointer
        stanceControl.Start(gameObject);
    }

    void Update(float dt) override {
        if (!transform || !gameObject || !gameObject->scene()) return;
        if (!IsLocallyControlled(gameObject)) return;   // remote proxy: NetworkSync drives it
        // Keep the pointer visible — something else (the runtime's default lock, a
        // previously-active FPS controller) may have captured it; you click to move.
        if (showCursor && Cursor::IsLocked()) Cursor::Capture(false);
        Scene& scene = *gameObject->scene();
        stanceControl.ReadKeys();
        stanceControl.Step(gameObject, dt);

        // ---- Set a destination from a click on the ground plane ----
        bool clicked = holdToMove ? Input::GetMouseButton(mouseButton)
                                  : Input::GetMouseButtonDown(mouseButton);
        if (clicked && !GameInputBlocked(&scene)) {
            Vec3 hit;
            if (GroundPick(scene, hit)) {
                m_dest = hit; m_hasDest = true;
                if (!holdToMove) ResetStuck();
                if (clickMarker) ShowMarker(scene, hit);
            }
        }
        TickMarker(scene, dt);
        if (!m_hasDest) { Animate(dt, false); StopXZ(); return; }

        // ---- Steer toward the destination on the XZ plane ----
        Vec3 pos = transform->Position();
        if (giveUpWhenStuck && StuckCheck(pos, dt)) {   // pressed against something: stop trying
            m_hasDest = false; ResetStuck(); m_gaveUp = true;
            Animate(dt, false);
            StopXZ();
            return;
        }
        Vec3 to{m_dest.x - pos.x, 0.0f, m_dest.z - pos.z};
        float dist = std::sqrt(to.x * to.x + to.z * to.z);
        if (dist <= stopDistance) {                  // arrived
            m_hasDest = false; m_gaveUp = false;
            Animate(dt, false);
            StopXZ();
            return;
        }
        // Pathfinding: steer via the next A* waypoint instead of a straight line.
        Vec3 steerTo = m_dest;
        if (usePathfinding) {
            m_repath -= dt;
            float gm = std::sqrt((m_dest.x - m_pathGoal.x) * (m_dest.x - m_pathGoal.x) +
                                 (m_dest.z - m_pathGoal.z) * (m_dest.z - m_pathGoal.z));
            if (m_repath <= 0.0f || m_path.empty() || gm > 0.5f) {
                m_path = Navigation::FindPath(scene, pos, m_dest, 0.4f, gameObject);
                m_pathIdx = 0; m_pathGoal = m_dest; m_repath = repathInterval;
            }
            while (m_pathIdx < (int)m_path.size() &&
                   std::sqrt((pos.x - m_path[m_pathIdx].x) * (pos.x - m_path[m_pathIdx].x) +
                             (pos.z - m_path[m_pathIdx].z) * (pos.z - m_path[m_pathIdx].z)) < 0.45f)
                ++m_pathIdx;
            if (m_pathIdx < (int)m_path.size()) steerTo = m_path[m_pathIdx];
        }
        Vec3 toW{steerTo.x - pos.x, 0.0f, steerTo.z - pos.z};
        float wd = std::sqrt(toW.x * toW.x + toW.z * toW.z);
        Vec3 dir = wd > 1e-4f ? Vec3{toW.x / wd, 0.0f, toW.z / wd}
                              : Vec3{to.x / dist, 0.0f, to.z / dist};
        bool running = stanceControl.Stance() == 0 && runKey && Input::GetKey(runKey);
        float speed = stanceControl.Speed(running ? runSpeed : walkSpeed) * MoveSpeedScale(gameObject);
        // Ease to a stop over the last `arriveRadius` metres so arrivals don't jolt.
        if (arriveRadius > 0.0f && dist < arriveRadius)
            speed *= Mathf::Max(0.3f, dist / arriveRadius);
        // Don't overshoot on the final step.
        float step = speed * dt;
        bool lastStep = step >= dist;
        m_askedStep = lastStep ? 0.0f : step;   // the final snap is not a stride to check
        m_lastPos = pos; m_haveLastPos = true;

        auto* rb = gameObject->GetComponent<Rigidbody3D>();
        if (rb) {
            if (lastStep) { rb->velocity.x = 0.0f; rb->velocity.z = 0.0f; transform->SetPosition({m_dest.x, pos.y, m_dest.z}); m_hasDest = false; }
            else { rb->velocity.x = dir.x * speed; rb->velocity.z = dir.z * speed; }
        } else {
            transform->Translate(lastStep ? Vec3{to.x, 0.0f, to.z} : dir * step);
            ResolvePlayerBody(scene, gameObject, Mathf::Max(0.0f, stepOffset));   // no clipping through walls/floors; stepOffset is the tallest ledge climbed
            if (lastStep) m_hasDest = false;
        }

        // Face travel direction (the character mesh faces -Z).
        Quat want = Quat::LookRotation({-dir.x, 0.0f, -dir.z});
        float t = 1.0f - std::exp(-turnSpeed * dt);
        transform->localRotation = Quat::Slerp(transform->localRotation, want, t);

        Animate(dt, running);
    }

    // RuneScape-style follow camera: trail the player and keep looking at it.
    // Rotate with a middle-mouse drag (or the rotate keys), zoom with the wheel.
    void LateUpdate(float dt) override {
        if (!followCamera || !transform || !gameObject || !gameObject->scene()) return;
        if (!IsLocallyControlled(gameObject)) return;   // a remote copy never moves this machine's camera
        Scene* sc = gameObject->scene();
        if (!sc->mainCamera || !sc->mainCamera->transform) return;
        Transform* cam = sc->mainCamera->transform;

        // Orbit input: middle-drag rotates yaw/pitch; keys rotate yaw; wheel zooms.
        Vec2 mp = Input::MousePosition();
        if (Input::GetMouseButton(2)) {
            if (m_haveDrag) {
                cameraYaw   += (mp.x - m_lastDrag.x) * rotateSpeed;
                cameraPitch -= (mp.y - m_lastDrag.y) * rotateSpeed;
            }
            m_lastDrag = mp; m_haveDrag = true;
        } else m_haveDrag = false;
        if (rotateLeftKey  && Input::GetKey(rotateLeftKey))  cameraYaw -= keyRotateSpeed * dt;
        if (rotateRightKey && Input::GetKey(rotateRightKey)) cameraYaw += keyRotateSpeed * dt;
        float wheel = Input::MouseWheel();
        if (wheel != 0.0f) cameraDistance = Mathf::Clamp(cameraDistance - wheel, minDistance, maxDistance);
        cameraPitch = Mathf::Clamp(cameraPitch, minPitch, maxPitch);

        Vec3 targetC = transform->Position(); targetC.y += cameraHeight;
        float pr = cameraPitch * Mathf::Deg2Rad;
        Vec3 behind = Quat::Euler(0, cameraYaw, 0) * Vec3{0, 0, 1};
        float cp = Mathf::Cos(pr);
        Vec3 offset{behind.x * cp, Mathf::Sin(pr), behind.z * cp};
        Vec3 desired = targetC + offset * cameraDistance;

        if (cameraDamping > 0.0f && m_haveCamPos) {
            float t = 1.0f - std::exp(-cameraDamping * dt);
            m_camPos = m_camPos + (desired - m_camPos) * t;
        } else m_camPos = desired;
        m_haveCamPos = true;

        // Never let the follow camera dip to or below the floor: from under (or
        // grazing) the ground plane you'd see it edge-on, or — since the floor is a
        // single-sided plane — not at all. Keep a small clearance above it. With Use Player Height the floor is
        // the one the player stands on (it was y = 0, which pinned the camera far above a player below the origin).
        float floorY = usePlayerHeight ? transform->Position().y : groundY;
        if (m_camPos.y < floorY + 0.5f) m_camPos.y = floorY + 0.5f;

        cam->SetPosition(m_camPos);
        // Level rotation from yaw/pitch (z = 0, no roll) that looks at the player.
        cam->localRotation = Quat::Euler(-cameraPitch, cameraYaw, 0.0f);
    }

    /// Editor/debug: the active A* route ("" while idle) and progress index.
    const std::vector<Vec3>& CurrentPath() const { return m_path; }
    int CurrentPathIndex() const { return m_pathIdx; }

    // ---- Click marker: a flat unlit ring that expands and fades ~0.5s ------
    void ShowMarker(Scene& scene, const Vec3& at) {
        if (!m_marker) {
            m_marker = scene.Find("__ClickMarker");
            if (!m_marker) {
                m_marker = scene.CreateGameObject("__ClickMarker");
                auto* mr = m_marker->AddComponent<MeshRenderer>();
                mr->mesh = Mesh::Disc(0.5f, 28);
                mr->unlit = true;
                mr->color = Color::FromBytes(120, 220, 140);
            }
        }
        m_marker->active = true;
        m_marker->transform->SetPosition({at.x, at.y + 0.03f, at.z});
        m_markerT = 0.0f;
    }
    void TickMarker(Scene&, float dt) {
        if (!m_marker || !m_marker->active) return;
        m_markerT += dt;
        const float dur = 0.55f;
        if (m_markerT >= dur) { m_marker->active = false; return; }
        float t = m_markerT / dur;
        float s = 0.4f + 0.8f * t;               // expand
        m_marker->transform->localScale = {s, 1.0f, s};
        if (auto* mr = m_marker->GetComponent<MeshRenderer>())
            mr->color.a = 1.0f - t;              // fade out
    }

private:
    GameObject* m_marker = nullptr;   // shared transient ring (per scene)
    float m_markerT = 1e9f;

    std::vector<Vec3> m_path;   // A* route to the destination
    int   m_pathIdx = 0;
    float m_repath  = 0.0f;
    Vec3  m_pathGoal{0, 0, 0};

    bool m_hasDest = false;
    Vec3 m_dest{0, 0, 0};
    bool  m_gaveUp = false;
    float m_stuckT = 0.0f;       // seconds of barely moving while walking
    float m_askedStep = 0.0f;    // the step last frame asked for (metres)
    Vec3  m_lastPos{0, 0, 0};
    bool  m_haveLastPos = false;

    void ResetStuck() { m_stuckT = 0.0f; m_askedStep = 0.0f; m_haveLastPos = false; m_gaveUp = false; }

    // True once the body has covered less than a quarter of the asked-for distance for stuckTime seconds. A body
    // that slides along a wall still covers more than that, so only a real dead end counts.
    bool StuckCheck(const Vec3& pos, float dt) {
        if (!m_haveLastPos || m_askedStep <= 1e-5f || !(dt > 0.0f)) return false;
        const float dx = pos.x - m_lastPos.x, dz = pos.z - m_lastPos.z;
        const float moved = std::sqrt(dx * dx + dz * dz);
        if (moved < m_askedStep * 0.25f) m_stuckT += dt;
        else m_stuckT = 0.0f;
        return m_stuckT >= Mathf::Max(0.05f, stuckTime);
    }
    Vec2 m_lastDrag{0, 0};
    bool m_haveDrag = false;
    Vec3 m_camPos{0, 0, 0};
    bool m_haveCamPos = false;

    void StopXZ() {
        if (auto* rb = gameObject ? gameObject->GetComponent<Rigidbody3D>() : nullptr) {
            rb->velocity.x = 0.0f; rb->velocity.z = 0.0f;
        }
    }

    void Animate(float dt, bool running) {
        if (!driveAnimation) return;
        if (Character* ch = FindCharacter()) {
            // The body turns toward travel, so the stride just follows the real speed.
            auto* rb = gameObject ? gameObject->GetComponent<Rigidbody3D>() : nullptr;
            Character::Locomotion lo;
            lo.velocity  = rb ? rb->velocity : Vec3{0, 0, 0};
            lo.facing    = transform->localRotation * Vec3{0, 0, -1};
            lo.onGround  = !rb || std::fabs(rb->velocity.y) < 0.5f || rb->groundedOnTerrain;
            lo.sprint    = running;
            lo.crouch    = stanceControl.Stance() == 1;
            lo.prone     = stanceControl.Stance() == 2;
            lo.stance    = stanceControl.Level();
            lo.walkSpeed = walkSpeed;
            lo.dt = dt;
            ch->DriveLocomotion(lo);
        }
    }

    Character* FindCharacter() const {
        if (gameObject) if (auto* ch = gameObject->GetComponent<Character>()) return ch;
        if (transform)
            for (Transform* c : transform->Children())
                if (c && c->gameObject) if (auto* ch = c->gameObject->GetComponent<Character>()) return ch;
        return nullptr;
    }

    // The first solid surface along the click ray: up-facing (a floor, at most 60 degrees from level) counts; the
    // player's own body (and its children) is passed through; anything else in the way (a wall) means no pick.
    bool PickSolidGround(Scene& scene, const Vec3& ro, const Vec3& rd, Vec3& out) const {
        for (const RaycastHit3D& h : scene.physics3D().RaycastAll(scene, ro, rd, 5000.0f, gameObject,
                                                                  Physics3D::kAllLayers, false)) {
            if (!h.hit) continue;
            if (h.gameObject && transform && h.gameObject->transform && h.gameObject->transform->IsChildOf(transform))
                continue;   // the player itself, its model or held item
            if (h.normal.y < 0.5f) return false;
            out = h.point;
            return true;
        }
        return false;
    }

    // Unproject the cursor through the main camera onto the ground plane.
    bool GroundPick(Scene& scene, Vec3& out) const {
        Camera* cam = scene.mainCamera;
        if (!cam || !cam->gameObject || !cam->gameObject->transform) return false;
        float w = UICanvas::Width(), h = UICanvas::Height();
        if (w < 1.0f || h < 1.0f) return false;

        Vec2 mp = Input::MousePosition();
        float ndcx = mp.x / w * 2.0f - 1.0f;
        float ndcy = 1.0f - mp.y / h * 2.0f;      // screen Y is top-down

        Mat4 vp = cam->ProjectionMatrix(w / h) * cam->ViewMatrix();
        Mat4 inv = vp.Inverse();
        // Far point at this pixel (depth 1 maps to the far plane in both clip
        // conventions); the ray starts at the camera position, so the near
        // convention doesn't matter.
        Vec4 farH = inv * Vec4{ndcx, ndcy, 1.0f, 1.0f};
        if (Mathf::Abs(farH.w) < 1e-6f) return false;
        Vec3 farW{farH.x / farH.w, farH.y / farH.w, farH.z / farH.w};
        Vec3 ro = cam->gameObject->transform->Position();
        Vec3 rd = (farW - ro).Normalized();
        if (Mathf::Abs(rd.y) < 1e-5f) return false;   // ray parallel to the ground

        if (pickColliders && PickSolidGround(scene, ro, rd, out)) return true;

        float planeY = usePlayerHeight && transform ? transform->Position().y : groundY;
        float t = (planeY - ro.y) / rd.y;
        if (t <= 0.0f) return false;                  // plane is behind the camera
        out = {ro.x + rd.x * t, planeY, ro.z + rd.z * t};
        return true;
    }
};

} // namespace okay
