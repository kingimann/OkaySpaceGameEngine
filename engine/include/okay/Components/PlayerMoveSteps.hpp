// The part of a frame the first- and third-person controllers share word for word: after the walk / jump step, climb
// a ladder volume, swim (gravity off, the chest rides the surface), a dive out of a sprint, the slope limit, stairs and
// climbing out of water, riding a moving platform, holding the spot on a slope, the dodge and vault / mantle / ledge.
// FirstPersonController::Simulate and ThirdPersonController::Simulate each had their own copy of these 116 lines
// (dedup round 2, 2026-12-05); a template over the controller keeps the arithmetic and its order exactly as it was, so
// both compile to what they compiled to before. Each controller names PlayerMoveSteps a friend. The ten member functions
// below this step (UpdateStance, UpdateLean, NoteGround, ...) were word-for-word copies in both controllers too.
#pragma once

#include "okay/Animation/HumanoidActions.hpp"
#include "okay/Components/ActionList.hpp"
#include "okay/Components/AnimStateMachine.hpp"   // StanceTimesOf
#include "okay/Components/Character.hpp"
#include "okay/Components/DiveAction.hpp"
#include "okay/Components/DodgeAction.hpp"
#include "okay/Components/PlayerPerf.hpp"
#include "okay/Components/StanceControl.hpp"
#include "okay/Components/StepUp.hpp"
#include "okay/Components/Traversal.hpp"
#include "okay/Components/Water.hpp"
#include "okay/Core/AccessibilitySettings.hpp"
#include "okay/Math/Mathf.hpp"
#include "okay/Physics/Physics3D.hpp"   // Collision3D
#include "okay/Net/PlayerInput.hpp"
#include "okay/Physics/Rigidbody3D.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/Transform.hpp"

#include <cmath>

namespace okay {

struct PlayerMoveSteps {
    /// Runs the shared steps on controller `self` (FirstPersonController or ThirdPersonController) with the frame's
    /// input, body, ground state and move direction. True when a dive started this frame.
    template <class C>
    static bool AfterMove(C& self, const PlayerInput& in, Rigidbody3D* rb, bool grounded, bool terrainGround, bool moving,
                          const Vec3& dir, const Vec3& fwd, const Vec3& right, float dt) {
        using Stance = typename C::Stance;
        self.m_climbLock = Mathf::Max(0.0f, self.m_climbLock - dt);
        self.m_climbOutCool = Mathf::Max(0.0f, self.m_climbOutCool - dt);
        if (rb && !OldPlayerPath() && self.climbSpeed > 0.0f && !self.m_swimming && self.gameObject->scene() && self.m_climbLock <= 0.0f) {
            const bool inVol = InClimbVolume(*self.gameObject->scene(), self.transform->Position() + Vec3{0.0f, 0.9f, 0.0f});
            if (inVol && !self.m_climbing && (in.move.x != 0.0f || in.move.y != 0.0f) && !grounded) self.m_climbing = true;
            if (inVol && !self.m_climbing && in.move.y > 0.0f) self.m_climbing = true;
            if (self.m_climbing && (!inVol || in.Pressed(PlayerInput::Jump))) {
                if (inVol && self.canJump) { rb->velocity.y = self.jumpForce * 0.7f; self.m_climbLock = 0.4f; }
                self.m_climbing = false;
            }
        } else if (self.m_climbing) self.m_climbing = false;
        if (rb && self.m_climbing) {
            if (!self.m_heldGravity) { self.m_savedGravity = rb->gravityScale; self.m_heldGravity = true; }
            rb->gravityScale = 0.0f;
            rb->velocity = Vec3{0.0f, in.move.y * self.climbSpeed, 0.0f};
            self.m_jumpBuf = 0.0f; self.m_ground.left = false; self.m_ground.fell = false;
        } else if (rb && self.m_swimming) {
            if (!self.m_heldGravity) { self.m_savedGravity = rb->gravityScale; self.m_heldGravity = true; }
            rb->gravityScale = 0.0f;
            const bool floorUnder = self.m_groundContact > 0.0f || terrainGround;
            const bool dive = in.Held(PlayerInput::Crouch) || in.Held(PlayerInput::Prone);
            const bool climb = in.Held(PlayerInput::Jump);
            if (floorUnder && !dive && !climb) {
                if (rb->velocity.y < 0.0f) rb->velocity.y = 0.0f;
            } else {
                SwimVertical(*rb, self.transform->Position().y, self.m_waterY,
                             climb, dive, self.swimUpSpeed, self.swimDownSpeed, dt);
            }
        } else if (rb && self.m_heldGravity && !self.m_climbing) {
            rb->gravityScale = self.m_savedGravity;
            self.m_heldGravity = false;
        }
        bool dived = false;
        {
            const float hsNow = rb ? std::sqrt(rb->velocity.x * rb->velocity.x + rb->velocity.z * rb->velocity.z) : 0.0f;
            DiveTune tune;
            tune.enabled = self.diveOnProneWhileSprinting && !self.m_swimming;
            tune.hop = self.diveHop;
            tune.slideTime = self.diveSlideTime;
            tune.proneSpeed = self.proneSpeed;
            tune.crouchFrac = self.crouchHeight;
            tune.proneFrac = self.proneHeight;
            tune.resize = self.resizeBody;
            tune.speedCap = self.runSpeed * 1.5f;
            const DiveOut d = TickDive(self.gameObject, rb, self.m_dive, self.m_body, tune, grounded, self.m_wasRunning,
                                       (int)self.m_wantStance, fwd, hsNow, dt);
            if (d.pose.drive) {
                self.m_stance = (Stance)d.pose.stance;
                self.m_wantStance = self.m_padWant = (Stance)d.pose.stance;
                self.m_stanceLevel = d.pose.level;
            }
            if (d.started) { dived = true; self.m_slideT = 0.0f; }
        }
        // Slope limit: on terrain steeper than slopeLimit, cancel the uphill
        // velocity component and accelerate a downhill slide.
        if (!self.m_swimming && rb && (grounded || rb->groundedOnTerrain) && self.slopeLimit > 0.0f && self.SlopeGroundNormal(rb).y < std::cos(self.slopeLimit * Mathf::Deg2Rad)) {
            Vec3 n = self.SlopeGroundNormal(rb);
            float hl = std::sqrt(n.x * n.x + n.z * n.z);
            if (hl > 1e-4f) {
                Vec3 dh{n.x / hl, 0.0f, n.z / hl};                       // downhill direction
                float up = -(rb->velocity.x * dh.x + rb->velocity.z * dh.z);   // uphill speed
                if (up > 0.0f) { rb->velocity.x += dh.x * up; rb->velocity.z += dh.z * up; }
                rb->velocity.x += dh.x * 18.0f * dt;                     // slide
                rb->velocity.z += dh.z * 18.0f * dt;
            }
        }
        // Stairs, and the lip where a shore leaves the water. Open water has
        // nothing for the probe to hit, so a swimmer in the deep does not step.
        if (rb && moving && self.gameObject && self.gameObject->scene() && (grounded || self.m_swimming))
            TryStepUp(*self.gameObject->scene(), self.gameObject, rb, dir, grounded || self.m_swimming, moving, self.stepOffset);
        // Swimming into a bank or a pool edge: climb out onto it.
        if (rb && moving && self.m_swimming && !OldPlayerPath() && self.m_climbOutCool <= 0.0f && self.gameObject->scene() &&
            TryClimbOut(*self.gameObject->scene(), self.gameObject, rb, dir, self.m_waterY)) self.m_climbOutCool = 0.5f;
        // Moving platforms: ride whatever we stand on (elevators, movers).
        if (self.gameObject && self.gameObject->scene()) {
            RideMovingPlatform(*self.gameObject->scene(), self.gameObject, self.m_platRide, grounded, dt);
            if (!OldPlayerPath() && rb) {
                // The ground went away under a sleeping body (a floor destroyed, switched off): wake it so it falls.
                if (rb->sleeping && grounded && !self.m_platRide.supported && !rb->groundedOnTerrain) rb->WakeUp();
                // Idle on a slope: hold the spot. A slope the controller allows must not creep while nobody asks for it.
                const float gny = self.SlopeGroundNormal(rb).y;
                const bool tilted = (self.m_sense.Fresh() || rb->groundedOnTerrain) && gny < 0.9995f &&
                                    (self.slopeLimit <= 0.0f || gny >= std::cos(self.slopeLimit * Mathf::Deg2Rad));   // only a slope it may stand on
                if (grounded && !moving && !self.m_swimming && self.m_slideT <= 0.0f && tilted && !self.m_platRide.platformMoves()) {
                    const Vec3 p = self.transform->Position();
                    if (!self.m_holdOn) { self.m_hold = p; self.m_holdOn = true; }
                    else {
                        const float dx = p.x - self.m_hold.x, dz = p.z - self.m_hold.z;
                        if (dx * dx + dz * dz < 0.09f) {
                            if (dx * dx + dz * dz > 2.5e-7f) self.transform->SetPosition({self.m_hold.x, p.y, self.m_hold.z});
                            rb->velocity.x = 0.0f; rb->velocity.z = 0.0f;
                        } else self.m_hold = p;
                    }
                } else self.m_holdOn = false;
            }
            self.yaw += self.m_platRide.appliedYaw;   // a turntable turns the rider with it
        }

        // Dodge overwrites the horizontal velocity just written. Slide physics above is unchanged.
        if (self.m_dodgeEdge && grounded) {
            const Vec3 wish = moving ? dir : fwd;
            if (DodgeBurst(self.gameObject, self.dodge, wish))
                HumanoidActions::RequestRoll(self.gameObject, DodgeDir(wish, fwd, right));
        }
        self.m_dodgeEdge = false;
        DodgeTick(self.gameObject, self.dodge, dt);

        // Vault / mantle / ledge. Flags default off. The probe uses the move
        // direction, which was already chosen above — no key is read here.
        if (self.gameObject && (self.canVault || self.canMantle || self.canLedgeGrab)) {
            const Vec3 face = moving ? dir : fwd;
            const bool airborne = !grounded;
            if ((moving && (self.canVault || self.canMantle)) || (airborne && self.canLedgeGrab))
                HumanoidActions::TryTraverse(self.gameObject, face, airborne, self.canVault, self.canMantle, self.canLedgeGrab);
        }
        if (self.gameObject) TickTraverse(self.gameObject, dt);
        return dived;
    }
    // The member functions both controllers had word for word; each controller's own member forwards here.

    // Resolve the stance from the keys / gamepad, then size the body for it. Toggle mode remembers what you asked for,
    // so a stand-up blocked by a low ceiling happens on its own once you crawl out from under it.
    template <class C>
    static void UpdateStance(C& self, const PlayerInput& in, float dt) {
        using Stance = typename C::Stance;
        const bool crouchToggles = self.toggleStance || Accessibility::ToggleFor("Crouch");
        const bool proneToggles = self.toggleStance || Accessibility::ToggleFor("Prone");
        if (crouchToggles || proneToggles) {
            if (crouchToggles && self.crouchKey && in.Pressed(PlayerInput::Crouch))
                self.m_wantStance = (self.m_wantStance == Stance::Crouch) ? Stance::Stand : Stance::Crouch;
            if (proneToggles && self.allowProne && self.proneKey && in.Pressed(PlayerInput::Prone))
                self.m_wantStance = (self.m_wantStance == Stance::Prone) ? Stance::Stand : Stance::Prone;
            if (!crouchToggles && self.crouchKey && in.Held(PlayerInput::Crouch))
                self.m_wantStance = Stance::Crouch;
            if (!proneToggles && self.allowProne && self.proneKey && in.Held(PlayerInput::Prone))
                self.m_wantStance = Stance::Prone;
        } else {
            // Held keys win; with none held you're in the stance the gamepad last set.
            if (self.allowProne && self.proneKey && in.Held(PlayerInput::Prone))  { self.m_wantStance = Stance::Prone;  self.m_padWant = Stance::Stand; }
            else if (self.crouchKey && in.Held(PlayerInput::Crouch))         { self.m_wantStance = Stance::Crouch; self.m_padWant = Stance::Stand; }
            else                                                          self.m_wantStance = self.m_padWant;
        }
        // Gamepad: tap the stance button to crouch / stand up, hold it to drop prone.
        if (self.stanceGamepadButton >= 0) {
            if (in.Held(PlayerInput::StanceButton)) {
                self.m_padHeld += dt;
                if (self.allowProne && !self.m_padProned && self.m_padHeld >= self.proneHoldTime) { self.m_wantStance = self.m_padWant = Stance::Prone; self.m_padProned = true; }
            } else if (self.m_padHeld > 0.0f) {
                if (!self.m_padProned) self.m_wantStance = self.m_padWant = (self.m_stance == Stance::Stand) ? Stance::Crouch : Stance::Stand;
                self.m_padHeld = 0.0f; self.m_padProned = false;
            }
        }
        if (!self.allowProne && self.m_wantStance == Stance::Prone) self.m_wantStance = Stance::Stand;
        // Rising needs headroom for the target height; then the body (and its
        // collider) eases there over the stance change time.
        self.m_stance = self.resizeBody && self.gameObject
            ? (Stance)SettleStance(self.gameObject, self.m_body, (int)self.m_stance, (int)self.m_wantStance, self.crouchHeight, self.proneHeight)
            : self.m_wantStance;
        EaseStance(self.gameObject, self.m_body, self.m_stanceLevel, (int)self.m_stance, dt, StanceTimesOf(self.gameObject),
                   self.resizeBody, self.crouchHeight, self.proneHeight);
    }

    // Ease the lean toward Q/E input (-1 left .. +1 right).
    template <class C>
    static void UpdateLean(C& self, const PlayerInput& in, float dt) {
        float target = 0.0f;
        if (self.leanLeftKey  && in.Held(PlayerInput::LeanLeft))  target -= 1.0f;
        if (self.leanRightKey && in.Held(PlayerInput::LeanRight)) target += 1.0f;
        float t = self.leanSpeed > 0.0f ? (1.0f - std::exp(-self.leanSpeed * dt)) : 1.0f;
        self.m_lean += (target - self.m_lean) * t;
    }

    template <class C>
    static void NoteGround(C& self, const Collision3D& c) {
        // The contact normal says what the other thing is to this body: ground has a normal pointing down. (The
        // old test compared the other object's pivot height with ours, which fails for a floor whose pivot is not
        // below the player: such a floor refilled no jump.)
        if (!OldPlayerPath()) {
            if (self.m_sense.Note(c.normal, c.relativeVelocity)) self.m_groundContact = 0.10f;
            else if (c.normal.y > -0.5f && c.normal.y < 0.5f && !IsPushableBody(c.gameObject)) self.m_wall.Note(c.normal);
            return;
        }
        bool vertical = Mathf::Abs(c.normal.y) > 0.5f;
        bool below = c.gameObject && c.gameObject->transform && self.transform &&
                     c.gameObject->transform->Position().y < self.transform->Position().y;
        if (vertical && below) self.m_groundContact = 0.10f;
    }

    template <class C>
    static void HardLandEvent(C& self, float impact) {
        self.m_dbg.lastLandSpeed = impact;
        if (OldPlayerPath() || self.hardLandSpeed <= 0.0f || impact < self.hardLandSpeed) return;
        ++self.m_dbg.hardLandings;
        if (self.onHardLand) self.onHardLand(impact);
        if (self.gameObject && self.gameObject->scene())
            for (ActionList* al : self.gameObject->scene()->template FindObjectsOfType<ActionList>()) al->ReceiveMessage("player_hard_land");   // dup-allow: moved here from the two person controllers (one copy now); the shared broadcast helper is still planned
    }

    // Sprint held this frame, honouring the toggle option (tap to latch). Accessibility "hold to toggle" uses the
    // same latch as toggleRun.
    template <class C>
    static bool IsRunHeld(C& self, const PlayerInput& in) {
        if (self.sprintByScript) return true;   // a script's Set Sprinting holds it
        if (!self.sprintKey) return false;
        if (self.toggleRun || Accessibility::ToggleFor("Sprint")) {
            if (in.Pressed(PlayerInput::Sprint)) self.m_runToggled = !self.m_runToggled;
            return self.m_runToggled;
        }
        self.m_runToggled = false;
        return in.Held(PlayerInput::Sprint);
    }

    template <class C>
    static void AcceptHandoff(C& self, float newYaw, float newPitch, int stanceIndex, float leanAmount, bool wasGrounded) {
        using Stance = typename C::Stance;
        self.yaw = newYaw;
        self.pitch = Mathf::Clamp(newPitch, -89.0f, 89.0f);
        Stance s = Stance::Stand;
        if (stanceIndex == (int)Stance::Crouch) s = Stance::Crouch;
        else if (stanceIndex == (int)Stance::Prone) s = Stance::Prone;
        self.RestoreStance(s);
        self.m_lean = Mathf::Clamp(leanAmount, -1.0f, 1.0f);
        if (!wasGrounded) {
            if (self.m_jumpsUsed < 1) self.m_jumpsUsed = 1;
            self.m_jumpBuf = 0.0f;
            self.m_coyote = 0.0f;
        }
    }

    template <class C>
    static Character* FindCharacter(const C& self) {
        if (self.gameObject) if (auto* ch = self.gameObject->template GetComponent<Character>()) return ch;
        if (self.transform)
            for (Transform* c : self.transform->Children())
                if (c && c->gameObject) if (auto* ch = c->gameObject->GetComponent<Character>()) return ch;
        return nullptr;
    }

    // A restored crouch / prone (RestoreStance) sizes the body before physics runs.
    template <class C>
    static void ApplyRestoredStance(C& self) {
        using Stance = typename C::Stance;
        self.m_stanceLevel = (float)self.m_stance;
        if (!self.resizeBody || !self.gameObject || self.m_stance == Stance::Stand) return;
        CaptureStance(self.gameObject, self.m_body);
        ApplyStanceHeight(self.gameObject, self.m_body, StanceHeight(self, self.m_stance));
    }

    /// Collider height for a stance (crouch / prone are fractions of the standing body).
    template <class C>
    static float StanceHeight(const C& self, typename C::Stance s) {
        using Stance = typename C::Stance;
        float h = self.m_body.standH;
        return s == Stance::Prone ? h * self.proneHeight : (s == Stance::Crouch ? h * self.crouchHeight : h);
    }

    template <class C>
    static Vec3 SlopeGroundNormal(const C& self, const Rigidbody3D* rb) {
        if (!OldPlayerPath() && rb->groundNormal.y > 0.9999f && self.m_sense.Fresh()) return self.m_sense.normal;
        return rb->groundNormal;
    }
};

}  // namespace okay
