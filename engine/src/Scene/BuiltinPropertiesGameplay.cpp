// Property registrations of the controllers, vehicles, spawners, navigation and
// networking components (the gameplay half of the built-in table; the core types are in
// BuiltinProperties.cpp and the UI widgets in BuiltinPropertiesUI.cpp). Each type
// registers every field its scene record keeps, with the same value that record
// stores, so a value set through the registry survives Save and Load (the
// cross-check in tests/test_property_registry.cpp proves it for every property).
// Fields the scene file does not keep (runtime pointers, caches) are left out. See
// docs/engine/properties.md.
#include "BuiltinPropertiesShared.hpp"
#include "okay/Components/Ragdoll.hpp"
#include "okay/Components/Buildable.hpp"
#include "okay/Components/NetworkAvatarMotion.hpp"
#include "okay/Components/TilemapCollider2D.hpp"
#include "okay/Components/Tilemap.hpp"
#include "okay/Components/SpriteAnimator.hpp"
#include "okay/Core/GameSaves.hpp"
#include "okay/Core/SaveFramework.hpp"
#include "okay/Components/LocalPlayerInput.hpp"

#include "okay/Components/CharacterController2D.hpp"
#include "okay/Components/CharacterController3D.hpp"
#include "okay/Components/ClickToMoveController.hpp"
#include "okay/Components/DebrisEmitter.hpp"
#include "okay/Modules/ModuleRegistry.hpp"
namespace okay { void RegisterPhysicsToyProperties(); }
#include "okay/Components/Destructible.hpp"
#include "okay/Components/Draggable.hpp"
#include "okay/Components/FirstPersonController.hpp"
#include "okay/Components/LedgeHandsIK.hpp"
#include "okay/Components/Flashlight.hpp"
#include "okay/Components/FollowTarget2D.hpp"
#include "okay/Components/GridPathAgent2D.hpp"
#include "okay/Components/GridCostLayer.hpp"
#include "okay/Components/GridObstacle2D.hpp"
#include "okay/Components/FreeRoamController.hpp"
#include "okay/Components/Joint2D.hpp"
#include "okay/Components/Joint3D.hpp"
#include "okay/Components/MeleeAttacker.hpp"
#include "okay/Components/MusicPlayer.hpp"
#include "okay/Components/RangedWeapon.hpp"
#include "okay/Components/NavMeshAgent.hpp"
#include "okay/Components/NavMeshLink.hpp"
#include "okay/Components/NavMeshModifier.hpp"
#include "okay/Components/NavMeshObstacle.hpp"
#include "okay/Components/NavMeshSurface.hpp"
#include "okay/Components/NetworkObject.hpp"
#include "okay/Components/NetworkPlayerSpawner.hpp"
#include "okay/Components/NetworkSync.hpp"
#include "okay/Components/NoCode.hpp"
#include "okay/Components/Platformer25DController.hpp"
#include "okay/Components/PlayerController.hpp"
#include "okay/Components/ControllerTuning.hpp"
#include "okay/Components/PlayerView.hpp"
#include "okay/Components/Projectile3D.hpp"
#include "okay/Components/Spawner.hpp"
#include "okay/Components/ThirdPersonController.hpp"
#include "okay/Components/ThirdPersonShooterController.hpp"
#include "okay/Components/TopDownController.hpp"
#include "okay/Components/TopDownController2D.hpp"
#include "okay/Components/TopDownShooterController.hpp"
#include "okay/Components/VehicleController.hpp"
#include "okay/Components/VehicleController2D.hpp"
#include "okay/Components/VehicleSeat.hpp"
#include "okay/Components/Volume.hpp"
#include "okay/Components/WindZone.hpp"
#include "okay/Components/Water.hpp"
#include "okay/Components/Buoyancy.hpp"
#include "okay/Components/BoatController.hpp"

namespace okay {
namespace detail {
namespace {

// ---- PlayerController: one component that owns the first and third person parts ----
// Changing viewMode adds and removes the parts (and so their settings), exactly as the
// Inspector's View setting does.

void RegisterPlayerController() {
    PropertyBuilder<PlayerController> b("PlayerController", "playercontroller", "Controllers");
    b.CustomEnum("viewMode", {"First", "Third", "Both"},
                 [](const PlayerController& p) { return static_cast<int>(p.viewMode()); },
                 [](PlayerController& p, int v) { p.SetViewMode(static_cast<PlayerController::ViewMode>(v)); return true; })
        .Tooltip("Which views the player has: first or third person only, or both with a toggle. A view that is off is removed together with its settings");
    b.Description("Moves and turns the player with keyboard, mouse or gamepad. Choose a first person view, a third person view, or both with a key to switch.");
    b.Adder([](GameObject& go) -> Component* { return PlayerController::Add(&go); });
    b.Commit();
}

// ---- Controllers -----------------------------------------------------------

// PlayerView
void RegisterPlayerView() {
    PropertyBuilder<PlayerView> b("PlayerView", "playerview", "Controllers");
    b.AddBool("allowToggle", &PlayerView::allowToggle).Tooltip("V / gamepad switches view. Off: controller is unchanged")
     .AddEnum("defaultView", &PlayerView::defaultView, {"First", "Third"}).Tooltip("View a fresh play starts in")
     .AddKey("toggleKey", &PlayerView::toggleKey)
     .AddInt("toggleGamepadButton", &PlayerView::toggleGamepadButton).Range(-1, 31, 1).Tooltip("Back. -1 = none. (No separate stick-click id.)")
     .AddFloat("blendTime", &PlayerView::blendTime).Range(0, 1000, 0.1).Tooltip("Seconds for a full switch; a reverse starts from here")
     .AddEnum("switchEase", &PlayerView::switchEase, {"Linear", "Smooth", "In", "Out"}).Tooltip("Easing of the view switch")
     .AddBool("snapSwitch", &PlayerView::snapSwitch).Tooltip("True: the camera jumps, no blend")
     .AddVec3("eyeOffset", &PlayerView::eyeOffset).Range(-kBig, kBig, 0.1).Tooltip("Added at the eyes (local: +X right, +Y up, +Z back)")
     .AddFloat("thirdPersonDistance", &PlayerView::thirdPersonDistance).Range(-1, kBig, 0.05).Tooltip("Orbit distance while this view is driving; below 0 = the controller's own")
     .AddFloat("shoulderOffset", &PlayerView::shoulderOffset).Range(-kBig, kBig, 0.05).Tooltip("Over-the-shoulder shift while this view is driving")
     .AddBool("presetHotkeys", &PlayerView::presetHotkeys).Tooltip("Keys 1-5 apply a feel preset (Classic, Modern, Arcade, Realistic, Shooter) while playing");
    b.Commit();
}

// FirstPersonController
void RegisterFirstPersonController() {
    PropertyBuilder<FirstPersonController> b("FirstPersonController", "fpctrl", "Controllers");
    b.Section("Movement")
     .AddFloat("walkSpeed", &FirstPersonController::walkSpeed).Range(0, 10000, 0.1).Tooltip("Walking speed, units per second")
     .AddFloat("runSpeed", &FirstPersonController::runSpeed).Range(0, 10000, 0.1).Tooltip("Speed while the sprint key is held")
     .AddFloat("jumpForce", &FirstPersonController::jumpForce).Range(0, kBig, 0.1).Tooltip("Upward speed of a jump")
     .AddFloat("walkAcceleration", &FirstPersonController::walkAcceleration).Range(0, kBig, 1).Tooltip("Accel while walking (m/s^2). Run uses `acceleration`")
     .AddFloat("acceleration", &FirstPersonController::acceleration).Range(0, kBig, 1).Tooltip("Accel while running (m/s^2)")
     .AddFloat("deceleration", &FirstPersonController::deceleration).Range(0, kBig, 1).Tooltip("How fast the speed drops with no input (units/s^2, 0 = instant)")
     .AddFloat("steerRate", &FirstPersonController::steerRate).Range(0, 36000, 1).Tooltip("How fast a turn drops the old heading (m/s^2)")
     .AddFloat("airControl", &FirstPersonController::airControl).Range(0, 1000, 0.01).Tooltip("Control while airborne (0 = none, 1 = full)")
     .AddFloat("coyoteTime", &FirstPersonController::coyoteTime).Range(0, 3600, 0.05).Tooltip("Forgiving jump timing: coyote time (jump just after a ledge) + jump buffer (press just before landing)")
     .AddFloat("jumpBufferTime", &FirstPersonController::jumpBufferTime).Range(0, 3600, 0.05).Tooltip("A jump pressed this long before landing still counts, seconds")
     .AddInt("maxJumps", &FirstPersonController::maxJumps).Range(1, 16, 1).Tooltip("1 = single jump, 2 = double jump, etc")
     .AddKey("sprintKey", &FirstPersonController::sprintKey).Tooltip("Hold (or tap, if toggleRun) to run; 0 = disabled")
     .AddBool("toggleRun", &FirstPersonController::toggleRun).Tooltip("Tap sprint to keep running instead of holding")
     .AddBool("canJump", &FirstPersonController::canJump).Tooltip("Allow jumping")
     .AddFloat("slopeLimit", &FirstPersonController::slopeLimit).Range(0, 89, 1).Tooltip("Steepest ground (degrees) the player can stand on and climb; steeper ground slides the body back down. 0 = no limit")
     .AddFloat("stepOffset", &FirstPersonController::stepOffset).Range(0, 2, 0.01).Tooltip("Highest step (metres) climbed automatically (stairs, curbs). 0 = off")
     .AddFloat("fallResetY", &FirstPersonController::fallResetY).Range(-100000, 100000, 1).Tooltip("Falling below this height returns the player to where it started. 0 = off")
     .AddBool("variableJump", &FirstPersonController::variableJump).Tooltip("Let go of Space early and the jump ends early. Off: every jump is the same height")
     .AddFloat("jumpCut", &FirstPersonController::jumpCut).Range(0, 1, 0.05).Tooltip("With Variable Jump: the share of the upward speed kept when Space is released")
     .AddFloat("climbSpeed", &FirstPersonController::climbSpeed).Range(0, 20, 0.1).Tooltip("Speed up and down a ladder (a box trigger on an object tagged Climbable). 0 = no climbing")
     .AddFloat("hardLandSpeed", &FirstPersonController::hardLandSpeed).Range(0, 1000, 0.5).Tooltip("A landing this fast (m/s) is a hard landing: onHardLand and the Action List message player_hard_land. 0 = off")
     .AddInt("controllerPreset", &FirstPersonController::controllerPreset).Range(0, 4, 1).Tooltip("The feel preset last applied: 0 Classic, 1 Modern, 2 Arcade, 3 Realistic, 4 Shooter (pick one in the Inspector to apply it)")
     .AddFloat("stickLookRamp", &FirstPersonController::stickLookRamp).Range(0, 3, 0.05).Tooltip("Gamepad camera acceleration: seconds from 45% to full look speed at full stick throw. 0 = off")
     .AddBool("driveAnimation", &FirstPersonController::driveAnimation).Tooltip("Set a sibling Character's anim from movement")
     .AddBool("footIK", &FirstPersonController::footIK).Tooltip("Plant the Character's feet on the ground (foot IK)")
     .Section("Look")
     .AddFloat("mouseSensitivity", &FirstPersonController::mouseSensitivity).Range(0, kBig, 0.1).Tooltip("Degrees per pixel of mouse movement")
     .AddBool("invertY", &FirstPersonController::invertY).Tooltip("Invert vertical mouse look")
     .Section("Head bob")
     .AddBool("headBob", &FirstPersonController::headBob).Tooltip("Up-and-down view bob while walking")
     .AddFloat("bobAmount", &FirstPersonController::bobAmount).Range(0, 1000, 0.01).Tooltip("Bob height (world units)")
     .AddFloat("bobSpeed", &FirstPersonController::bobSpeed).Range(0, 10000, 0.1).Tooltip("Bob cadence (≈ footstep rate)")
     .AddFloat("bobSway", &FirstPersonController::bobSway).Range(0, 15, 0.1).Tooltip("Side-to-side camera roll while walking, in degrees, once per stride in step with the bob (0 = off). Fades out in the air and when you stop")
     .AddFloat("bobRunScale", &FirstPersonController::bobRunScale).Range(0, 1000, 0.01).Tooltip("Bob size at run speed (x the walking bob)")
     .AddFloat("bobBlend", &FirstPersonController::bobBlend).Range(0, 1000, 0.1).Tooltip("How fast the bob fades in / out as you start / stop")
     .AddFloat("bobGroundGrace", &FirstPersonController::bobGroundGrace).Range(0, 3600, 0.05).Tooltip("S the bob and landing dip still count you as grounded (stairs, slopes)")
     .AddFloat("eyeStepSmoothing", &FirstPersonController::eyeStepSmoothing).Range(0, 1000, 0.1).Tooltip("How fast the eye eases over steps (0 = none)")
     .Section("Stance")
     .AddKey("crouchKey", &FirstPersonController::crouchKey)
     .AddKey("proneKey", &FirstPersonController::proneKey)
     .AddBool("toggleStance", &FirstPersonController::toggleStance).Tooltip("Tap to toggle vs hold to hold the stance")
     .AddFloat("crouchSpeed", &FirstPersonController::crouchSpeed).Range(0, 10000, 0.1).Tooltip("Speed while crouched")
     .AddFloat("proneSpeed", &FirstPersonController::proneSpeed).Range(0, 10000, 0.1).Tooltip("Speed while prone")
     .AddBool("allowProne", &FirstPersonController::allowProne).Tooltip("False: no prone at all (key and gamepad)")
     .AddBool("resizeBody", &FirstPersonController::resizeBody).Tooltip("Crouch / prone shrink the collider (crawl under things; no standing into a ceiling)")
     .AddFloat("crouchHeight", &FirstPersonController::crouchHeight).Range(0, kBig, 0.05).Tooltip("Crouched body height, fraction of standing")
     .AddFloat("proneHeight", &FirstPersonController::proneHeight).Range(0, kBig, 0.05).Tooltip("Prone body height, fraction of standing")
     .AddInt("stanceGamepadButton", &FirstPersonController::stanceGamepadButton).Range(-1, 31, 1).Tooltip("Tap = crouch / stand, hold = prone (-1 = none; 1 = B)")
     .AddFloat("proneHoldTime", &FirstPersonController::proneHoldTime).Range(0, 3600, 0.05).Tooltip("Seconds the gamepad button is held to go prone")
     .AddFloat("standEyeHeight", &FirstPersonController::standEyeHeight).Range(0, kBig, 0.05).Tooltip("Child-camera local Y while standing")
     .AddFloat("crouchEyeHeight", &FirstPersonController::crouchEyeHeight).Range(0, kBig, 0.05).Tooltip("A modest dip, not a deep squat")
     .AddFloat("proneEyeHeight", &FirstPersonController::proneEyeHeight).Range(0, kBig, 0.05).Tooltip("Camera height while prone")
     .AddFloat("stanceLerp", &FirstPersonController::stanceLerp).Range(0, 1000, 0.1).Tooltip("How fast the eye follows the body down / up")
     .Section("Lean")
     .AddKey("leanLeftKey", &FirstPersonController::leanLeftKey)
     .AddKey("leanRightKey", &FirstPersonController::leanRightKey)
     .AddFloat("leanAngle", &FirstPersonController::leanAngle).Range(0, 360, 1).Tooltip("Camera roll while leaning (degrees)")
     .AddFloat("leanOffset", &FirstPersonController::leanOffset).Range(-kBig, kBig, 0.05).Tooltip("Sideways camera shift while leaning (units)")
     .AddFloat("leanSpeed", &FirstPersonController::leanSpeed).Range(0, 10000, 0.1).Tooltip("How fast the lean eases in/out")
     .Section("Feel")
     .AddFloat("lookSmoothing", &FirstPersonController::lookSmoothing).Range(0, 1000, 0.1).Tooltip("Look smoothing time (s): the view eases toward the look angles; 0 = raw")
     .AddFloat("sprintFovBoost", &FirstPersonController::sprintFovBoost).Range(0, 90, 0.5).Tooltip("FOV widens this much while sprinting (0 = off)")
     .AddFloat("fovLerp", &FirstPersonController::fovLerp).Range(0, 90, 0.5).Tooltip("How fast the FOV eases")
     .AddBool("zoomWithRightMouse", &FirstPersonController::zoomWithRightMouse).Tooltip("Hold right mouse to zoom / aim down sights")
     .AddFloat("zoomFov", &FirstPersonController::zoomFov).Range(1, 179, 0.5).Tooltip("Field of view while zoomed, degrees")
     .AddFloat("zoomSensitivity", &FirstPersonController::zoomSensitivity).Range(0, 1000, 0.01).Tooltip("Look sensitivity multiplier while zoomed")
     .AddFloat("landDip", &FirstPersonController::landDip).Range(0, kBig, 0.05).Tooltip("Max camera dip on a hard landing (world units)")
     .Section("Slide")
     .AddBool("canSlide", &FirstPersonController::canSlide).Tooltip("Slide when crouching while running")
     .AddFloat("slideSpeed", &FirstPersonController::slideSpeed).Range(0, 10000, 0.1).Tooltip("Burst speed at the start of a slide")
     .AddFloat("slideTime", &FirstPersonController::slideTime).Range(0, 3600, 0.05).Tooltip("Seconds until it settles into a crouch")
     .AddFloat("slideEyeHeight", &FirstPersonController::slideEyeHeight).Range(0, kBig, 0.05).Tooltip("Camera height while sliding")
     .Section("Traversal")
     .AddBool("canVault", &FirstPersonController::canVault).Tooltip("Vault over low obstacles")
     .AddBool("canMantle", &FirstPersonController::canMantle).Tooltip("Mantle up onto ledges in reach")
     .AddBool("canLedgeGrab", &FirstPersonController::canLedgeGrab).Tooltip("Grab and hang from ledges")
     .Section("Dolphin dive")
     .AddBool("diveOnProneWhileSprinting", &FirstPersonController::diveOnProneWhileSprinting).Tooltip("Pressing prone while sprinting dives instead")
     .AddFloat("diveHop", &FirstPersonController::diveHop).Range(0, kBig, 0.05).Tooltip("Metres of upward launch")
     .AddFloat("diveSlideTime", &FirstPersonController::diveSlideTime).Range(0, 3600, 0.05).Tooltip("Glide after landing, then prone")
     .Section("Hooks")
     .AddBool("driveStateMachine", &FirstPersonController::driveStateMachine).Tooltip("Feed an AnimStateMachine speed/grounded/crouch/... + jump/land triggers")
     .AddBool("ikLook", &FirstPersonController::ikLook).Tooltip("A Full Body IK on the body looks where the camera aims");
    b.Section("Dodge")
     .AddBool("canDodge", &FirstPersonController::dodge, &DodgeMove::canDodge).Tooltip("Key dodge. Off by default so existing games do not change")
     .AddKey("dodgeKey", &FirstPersonController::dodge, &DodgeMove::key).Tooltip("Key code of the dodge (0 = no key; a script can still call dodge())")
     .AddFloat("dodgeImpulse", &FirstPersonController::dodge, &DodgeMove::impulse).Range(0, 1000, 0.1).Tooltip("Horizontal speed of the burst")
     .AddFloat("dodgeDuration", &FirstPersonController::dodge, &DodgeMove::duration).Range(0, 60, 0.05)
     .AddFloat("dodgeCooldown", &FirstPersonController::dodge, &DodgeMove::cooldown).Range(0, 3600, 0.05)
     .AddFloat("dodgeStamina", &FirstPersonController::dodge, &DodgeMove::stamina).Range(0, 100000, 0.5).Tooltip("Spent when a Stamina stat is on this body")
     .AddBool("dodgeIFrames", &FirstPersonController::dodge, &DodgeMove::iFrames).Tooltip("On: no damage during a dodge");
    b.Each(ControllerTuning::Annotate);
    b.Commit();
}

// ThirdPersonController
void RegisterThirdPersonController() {
    PropertyBuilder<ThirdPersonController> b("ThirdPersonController", "tpctrl", "Controllers");
    b.Section("Movement")
     .AddFloat("walkSpeed", &ThirdPersonController::walkSpeed).Range(0, 10000, 0.1).Tooltip("Walking speed, units per second")
     .AddFloat("runSpeed", &ThirdPersonController::runSpeed).Range(0, 10000, 0.1).Tooltip("Speed while the sprint key is held")
     .AddFloat("jumpForce", &ThirdPersonController::jumpForce).Range(0, kBig, 0.1).Tooltip("Upward speed of a jump")
     .AddKey("sprintKey", &ThirdPersonController::sprintKey).Tooltip("Hold (or tap, if toggleRun) to run; 0 = disabled")
     .AddBool("toggleRun", &ThirdPersonController::toggleRun).Tooltip("Tap sprint to keep running instead of holding")
     .AddBool("canJump", &ThirdPersonController::canJump).Tooltip("Allow jumping")
     .AddFloat("slopeLimit", &ThirdPersonController::slopeLimit).Range(0, 89, 1).Tooltip("Steepest ground (degrees) the player can stand on and climb; steeper ground slides the body back down. 0 = no limit")
     .AddFloat("stepOffset", &ThirdPersonController::stepOffset).Range(0, 2, 0.01).Tooltip("Highest step (metres) climbed automatically (stairs, curbs). 0 = off")
     .AddFloat("fallResetY", &ThirdPersonController::fallResetY).Range(-100000, 100000, 1).Tooltip("Falling below this height returns the player to where it started. 0 = off")
     .AddBool("variableJump", &ThirdPersonController::variableJump).Tooltip("Let go of Space early and the jump ends early. Off: every jump is the same height")
     .AddFloat("jumpCut", &ThirdPersonController::jumpCut).Range(0, 1, 0.05).Tooltip("With Variable Jump: the share of the upward speed kept when Space is released")
     .AddFloat("climbSpeed", &ThirdPersonController::climbSpeed).Range(0, 20, 0.1).Tooltip("Speed up and down a ladder (a box trigger on an object tagged Climbable). 0 = no climbing")
     .AddFloat("hardLandSpeed", &ThirdPersonController::hardLandSpeed).Range(0, 1000, 0.5).Tooltip("A landing this fast (m/s) is a hard landing: onHardLand and the Action List message player_hard_land. 0 = off")
     .AddInt("controllerPreset", &ThirdPersonController::controllerPreset).Range(0, 4, 1).Tooltip("The feel preset last applied: 0 Classic, 1 Modern, 2 Arcade, 3 Realistic, 4 Shooter (pick one in the Inspector to apply it)")
     .AddFloat("stickLookRamp", &ThirdPersonController::stickLookRamp).Range(0, 3, 0.05).Tooltip("Gamepad camera acceleration: seconds from 45% to full look speed at full stick throw. 0 = off")
     .AddBool("driveAnimation", &ThirdPersonController::driveAnimation).Tooltip("Drive a sibling Character's idle, walk and run from the movement")
     .AddBool("footIK", &ThirdPersonController::footIK).Tooltip("Plant the Character's feet on the ground")
     .AddFloat("turnSpeed", &ThirdPersonController::turnSpeed).Range(0, 36000, 1).Tooltip("How fast the body turns toward movement (1/s)")
     .AddFloat("walkAcceleration", &ThirdPersonController::walkAcceleration).Range(0, kBig, 1).Tooltip("Accel while walking (m/s^2). Run uses `acceleration`")
     .AddFloat("acceleration", &ThirdPersonController::acceleration).Range(0, kBig, 1).Tooltip("Accel while running (m/s^2)")
     .AddFloat("deceleration", &ThirdPersonController::deceleration).Range(0, kBig, 1).Tooltip("How fast the speed drops with no input (units/s^2, 0 = instant)")
     .AddFloat("steerRate", &ThirdPersonController::steerRate).Range(0, 36000, 1).Tooltip("How fast a turn drops the old heading (m/s^2)")
     .AddFloat("airControl", &ThirdPersonController::airControl).Range(0, 1000, 0.01).Tooltip("Authority multiplier while airborne (0..1)")
     .AddFloat("coyoteTime", &ThirdPersonController::coyoteTime).Range(0, 3600, 0.05).Tooltip("A jump still works this long after leaving a ledge, seconds")
     .AddFloat("jumpBufferTime", &ThirdPersonController::jumpBufferTime).Range(0, 3600, 0.05).Tooltip("A jump pressed this long before landing still counts, seconds")
     .AddInt("maxJumps", &ThirdPersonController::maxJumps).Range(1, 16, 1).Tooltip("1 = single jump, 2 = double jump, etc")
     .Section("Stance")
     .AddKey("crouchKey", &ThirdPersonController::crouchKey)
     .AddKey("proneKey", &ThirdPersonController::proneKey)
     .AddBool("toggleStance", &ThirdPersonController::toggleStance).Tooltip("Tap to toggle vs hold")
     .AddFloat("crouchSpeed", &ThirdPersonController::crouchSpeed).Range(0, 10000, 0.1).Tooltip("Speed while crouched")
     .AddFloat("proneSpeed", &ThirdPersonController::proneSpeed).Range(0, 10000, 0.1).Tooltip("Speed while prone")
     .AddBool("allowProne", &ThirdPersonController::allowProne).Tooltip("False: no prone at all (key and gamepad)")
     .AddBool("resizeBody", &ThirdPersonController::resizeBody).Tooltip("Crouch / prone shrink the collider (crawl under things; no standing into a ceiling)")
     .AddFloat("crouchHeight", &ThirdPersonController::crouchHeight).Range(0, kBig, 0.05).Tooltip("Crouched body height, fraction of standing")
     .AddFloat("proneHeight", &ThirdPersonController::proneHeight).Range(0, kBig, 0.05).Tooltip("Prone body height, fraction of standing")
     .AddInt("stanceGamepadButton", &ThirdPersonController::stanceGamepadButton).Range(-1, 31, 1).Tooltip("Tap = crouch / stand, hold = prone (-1 = none; 1 = B)")
     .AddFloat("proneHoldTime", &ThirdPersonController::proneHoldTime).Range(0, 3600, 0.05).Tooltip("Seconds the gamepad button is held to go prone")
     .AddFloat("crouchHeightDrop", &ThirdPersonController::crouchHeightDrop).Range(0, kBig, 0.05).Tooltip("A modest dip when crouched")
     .AddFloat("proneHeightDrop", &ThirdPersonController::proneHeightDrop).Range(0, kBig, 0.05).Tooltip("...and when prone")
     .AddFloat("stanceLerp", &ThirdPersonController::stanceLerp).Range(0, 1000, 0.1).Tooltip("How fast the camera follows the body down / up")
     .Section("Lean")
     .AddKey("leanLeftKey", &ThirdPersonController::leanLeftKey)
     .AddKey("leanRightKey", &ThirdPersonController::leanRightKey)
     .AddFloat("leanAngle", &ThirdPersonController::leanAngle).Range(0, 360, 1).Tooltip("Camera roll while leaning (degrees)")
     .AddFloat("leanOffset", &ThirdPersonController::leanOffset).Range(-kBig, kBig, 0.05).Tooltip("Sideways camera shift while leaning (units)")
     .AddFloat("leanSpeed", &ThirdPersonController::leanSpeed).Range(0, 10000, 0.1).Tooltip("How fast the lean eases in/out")
     .Section("Camera orbit")
     .AddFloat("mouseSensitivity", &ThirdPersonController::mouseSensitivity).Range(0, kBig, 0.1).Tooltip("Degrees per pixel")
     .AddBool("invertY", &ThirdPersonController::invertY).Tooltip("Invert vertical mouse look")
     .AddBool("invertX", &ThirdPersonController::invertX).Tooltip("Invert horizontal mouse look")
     .AddFloat("distance", &ThirdPersonController::distance).Range(0, kBig, 0.05).Tooltip("Camera distance from the player")
     .AddFloat("minDistance", &ThirdPersonController::minDistance).Range(0, kBig, 0.05).Tooltip("Closest the camera may come")
     .AddFloat("maxDistance", &ThirdPersonController::maxDistance).Range(0, kBig, 0.05).Tooltip("Farthest the camera may go")
     .AddFloat("zoomSpeed", &ThirdPersonController::zoomSpeed).Range(0, 10000, 0.1).Tooltip("Wheel zoom step")
     .AddFloat("cameraHeight", &ThirdPersonController::cameraHeight).Range(0, kBig, 0.05).Tooltip("Look target height above the player origin")
     .AddFloat("minPitch", &ThirdPersonController::minPitch).Range(-90, 90, 1).Tooltip("Lowest look angle, degrees")
     .AddFloat("maxPitch", &ThirdPersonController::maxPitch).Range(-90, 90, 1).Tooltip("Highest look angle, degrees")
     .AddFloat("shoulderOffset", &ThirdPersonController::shoulderOffset).Range(-kBig, kBig, 0.05).Tooltip("Lateral camera offset (over-the-shoulder)")
     .AddFloat("pivotDampingXZ", &ThirdPersonController::pivotDampingXZ).Range(0, 1000, 0.1).Tooltip("Camera pivot smoothing on the ground plane (0 = rigid)")
     .AddFloat("pivotDampingY", &ThirdPersonController::pivotDampingY).Range(0, 1000, 0.1).Tooltip("Camera pivot smoothing in height (0 = rigid)")
     .AddFloat("maxPivotLag", &ThirdPersonController::maxPivotLag).Range(0, kBig, 0.05).Tooltip("The pivot never trails the player by more (m); 0 = no limit")
     .AddFloat("orbitSmoothing", &ThirdPersonController::orbitSmoothing).Range(0, 1000, 0.1).Tooltip("Smoothing of the orbit camera (0 = rigid)")
     .AddBool("cameraCollision", &ThirdPersonController::cameraCollision).Tooltip("Pull the camera in when something is in the way")
     .AddFloat("cameraCollisionSkin", &ThirdPersonController::cameraCollisionSkin).Range(0, kBig, 0.05).Tooltip("Gap kept between the camera and an obstacle")
     .AddFloat("cameraCollisionRadius", &ThirdPersonController::cameraCollisionRadius).Range(0, kBig, 0.05).Tooltip("Radius of the camera probe used to detect obstacles")
     .AddInt("cameraCollisionMask", &ThirdPersonController::cameraCollisionMask).Tooltip("Collision layers the camera avoids (bit n = layer n)")
     .AddFloat("cameraCollisionPullIn", &ThirdPersonController::cameraCollisionPullIn).Range(0, 1000, 0.1).Tooltip("How fast a hair-closer obstacle eases the camera in")
     .AddFloat("cameraCollisionRecover", &ThirdPersonController::cameraCollisionRecover).Range(0, 1000, 0.1).Tooltip("How fast the camera returns after an obstacle moves away")
     .AddEnum("faceMode", &ThirdPersonController::faceMode, {"Movement", "Camera"}).Tooltip("What the body turns toward")
     .Section("Feel")
     .AddFloat("lookSmoothing", &ThirdPersonController::lookSmoothing).Range(0, 1000, 0.1).Tooltip("Look smoothing time (s), when orbitSmoothing is 0; 0 = raw")
     .AddFloat("sprintFovBoost", &ThirdPersonController::sprintFovBoost).Range(0, 90, 0.5).Tooltip("FOV widens this much while sprinting (0 = off)")
     .AddFloat("fovLerp", &ThirdPersonController::fovLerp).Range(0, 90, 0.5).Tooltip("How fast the field of view eases")
     .AddBool("aimWithRightMouse", &ThirdPersonController::aimWithRightMouse).Tooltip("Hold the right mouse button to aim")
     .AddFloat("aimDistance", &ThirdPersonController::aimDistance).Range(0, kBig, 0.05).Tooltip("Camera distance while aiming")
     .AddFloat("aimShoulder", &ThirdPersonController::aimShoulder).Range(-kBig, kBig, 0.05).Tooltip("Over-the-shoulder shift while aiming")
     .AddFloat("aimFov", &ThirdPersonController::aimFov).Range(1, 179, 0.5).Tooltip("Field of view while aiming, degrees")
     .AddFloat("aimSensitivity", &ThirdPersonController::aimSensitivity).Range(0, kBig, 0.1).Tooltip("Look sensitivity multiplier while aiming")
     .AddFloat("aimLerp", &ThirdPersonController::aimLerp).Range(0, 1000, 0.1).Tooltip("How fast the aim camera blends in")
     .AddBool("autoRecenter", &ThirdPersonController::autoRecenter).Tooltip("Swing the camera back behind the player when idle")
     .AddFloat("recenterDelay", &ThirdPersonController::recenterDelay).Range(0, 3600, 0.05).Tooltip("Seconds without camera input before it recentres")
     .AddFloat("recenterSpeed", &ThirdPersonController::recenterSpeed).Range(0, 10000, 0.1).Tooltip("How fast the camera swings back behind the player")
     .AddFloat("landShake", &ThirdPersonController::landShake).Range(0, 1000, 0.01).Tooltip("Camera bump on hard landings (world units, max)")
     .AddFloat("strideLength", &ThirdPersonController::strideLength).Range(0, kBig, 0.05).Tooltip("Distance per footstep event at walk speed")
     .Section("Slide")
     .AddBool("canSlide", &ThirdPersonController::canSlide).Tooltip("Slide when crouching while running")
     .AddFloat("slideSpeed", &ThirdPersonController::slideSpeed).Range(0, 10000, 0.1).Tooltip("Burst speed at the start of a slide")
     .AddFloat("slideTime", &ThirdPersonController::slideTime).Range(0, 3600, 0.05).Tooltip("Seconds a slide lasts")
     .Section("Traversal")
     .AddBool("canVault", &ThirdPersonController::canVault).Tooltip("Vault over low obstacles")
     .AddBool("canMantle", &ThirdPersonController::canMantle).Tooltip("Mantle up onto ledges in reach")
     .AddBool("canLedgeGrab", &ThirdPersonController::canLedgeGrab).Tooltip("Grab and hang from ledges")
     .Section("Dolphin dive")
     .AddBool("diveOnProneWhileSprinting", &ThirdPersonController::diveOnProneWhileSprinting).Tooltip("Pressing prone while sprinting dives instead")
     .AddFloat("diveHop", &ThirdPersonController::diveHop).Range(0, kBig, 0.05).Tooltip("Height of the upward launch of a dive")
     .AddFloat("diveSlideTime", &ThirdPersonController::diveSlideTime).Range(0, 3600, 0.05).Tooltip("Seconds of glide after a dive lands")
     .Section("Hooks")
     .AddBool("driveStateMachine", &ThirdPersonController::driveStateMachine).Tooltip("Feed an AnimStateMachine speed/grounded/crouch/aim/... + jump/land triggers")
     .AddBool("ikLook", &ThirdPersonController::ikLook).Tooltip("A Full Body IK on the body looks where the camera aims");
    b.Section("Dodge")
     .AddBool("canDodge", &ThirdPersonController::dodge, &DodgeMove::canDodge).Tooltip("Key dodge. Off by default so existing games do not change")
     .AddKey("dodgeKey", &ThirdPersonController::dodge, &DodgeMove::key).Tooltip("Key code of the dodge (0 = no key; a script can still call dodge())")
     .AddFloat("dodgeImpulse", &ThirdPersonController::dodge, &DodgeMove::impulse).Range(0, 1000, 0.1).Tooltip("Horizontal speed of the burst")
     .AddFloat("dodgeDuration", &ThirdPersonController::dodge, &DodgeMove::duration).Range(0, 60, 0.05)
     .AddFloat("dodgeCooldown", &ThirdPersonController::dodge, &DodgeMove::cooldown).Range(0, 3600, 0.05)
     .AddFloat("dodgeStamina", &ThirdPersonController::dodge, &DodgeMove::stamina).Range(0, 100000, 0.5).Tooltip("Spent when a Stamina stat is on this body")
     .AddBool("dodgeIFrames", &ThirdPersonController::dodge, &DodgeMove::iFrames).Tooltip("On: no damage during a dodge");
    b.Each(ControllerTuning::Annotate);
    b.Commit();
}

// CharacterController2D
void RegisterCharacterController2D() {
    PropertyBuilder<CharacterController2D> b("CharacterController2D", "charctrl2d", "Controllers");
    b.AddEnum("mode", &CharacterController2D::mode, {"TopDown", "Platformer"}).Tooltip("Movement style")
     .Section("Movement")
     .AddFloat("speed", &CharacterController2D::speed).Range(0, 10000, 0.1).Tooltip("Walk / move speed")
     .AddFloat("runSpeed", &CharacterController2D::runSpeed).Range(0, 10000, 0.1).Tooltip("Speed while the sprint key is held")
     .AddKey("sprintKey", &CharacterController2D::sprintKey).Tooltip("Hold to run (0 = disabled)")
     .AddFloat("acceleration", &CharacterController2D::acceleration).Range(0, kBig, 1).Tooltip("Units/s^2 toward the target speed (0 = instant)")
     .AddFloat("deceleration", &CharacterController2D::deceleration).Range(0, kBig, 1).Tooltip("Units/s^2 back toward 0 with no input (0 = instant)")
     .AddBool("normalizeDiagonal", &CharacterController2D::normalizeDiagonal).Tooltip("Top-down: diagonals aren't faster")
     .AddBool("useGamepad", &CharacterController2D::useGamepad).Tooltip("Left stick also drives movement")
     .AddBool("flipSprite", &CharacterController2D::flipSprite).Tooltip("Flip a sibling SpriteRenderer to face travel")
     .Section("Platformer")
     .AddFloat("jumpForce", &CharacterController2D::jumpForce).Range(0, kBig, 0.1).Tooltip("Upward velocity of a jump")
     .AddInt("maxJumps", &CharacterController2D::maxJumps).Range(1, 16, 1).Tooltip("2 = double jump, etc. (ground counts as one)")
     .AddBool("variableJump", &CharacterController2D::variableJump).Tooltip("Release the jump key early to cut it short")
     .AddFloat("jumpCutMultiplier", &CharacterController2D::jumpCutMultiplier).Range(0, 1000, 0.01).Tooltip("How much upward speed remains on an early release")
     .AddFloat("coyoteTime", &CharacterController2D::coyoteTime).Range(0, 3600, 0.05).Tooltip("Can still jump this long after leaving a ledge (s)")
     .AddFloat("jumpBuffer", &CharacterController2D::jumpBuffer).Range(0, 3600, 0.05).Tooltip("A press this long before landing still jumps (s)")
     .AddFloat("airControl", &CharacterController2D::airControl).Range(0, 1000, 0.01).Tooltip("0..1 horizontal control while airborne")
     .AddFloat("maxFallSpeed", &CharacterController2D::maxFallSpeed).Range(0, 10000, 0.1).Tooltip("Clamp downward speed (0 = no clamp)")
     .AddFloat("extraFallGravity", &CharacterController2D::extraFallGravity).Range(-1000, 1000, 0.1).Tooltip("Extra downward accel while falling (snappier arc)")
     .Section("Wall slide + wall jump")
     .AddBool("wallJump", &CharacterController2D::wallJump).Tooltip("Enable: slow-slide down walls + jump off them")
     .AddFloat("wallSlideSpeed", &CharacterController2D::wallSlideSpeed).Range(0, 10000, 0.1).Tooltip("Max downward speed while sliding on a wall")
     .AddFloat("wallJumpForce", &CharacterController2D::wallJumpForce).Range(0, kBig, 0.1).Tooltip("Upward speed of a wall jump")
     .AddFloat("wallJumpPush", &CharacterController2D::wallJumpPush).Range(0, 10000, 0.1).Tooltip("Horizontal push away from the wall");
    b.Commit();
}

// CharacterController3D
void RegisterCharacterController3D() {
    PropertyBuilder<CharacterController3D> b("CharacterController3D", "charctrl3d", "Controllers");
    b.AddFloat("speed", &CharacterController3D::speed).Range(0, 10000, 0.1).Tooltip("Walk speed on the ground plane")
     .AddFloat("runSpeed", &CharacterController3D::runSpeed).Range(0, 10000, 0.1).Tooltip("Speed while the sprint key is held")
     .AddKey("sprintKey", &CharacterController3D::sprintKey).Tooltip("Hold to run (0 = disabled)")
     .AddFloat("jumpForce", &CharacterController3D::jumpForce).Range(0, kBig, 0.1).Tooltip("Upward velocity on jump")
     .AddBool("canJump", &CharacterController3D::canJump).Tooltip("Platformer-style jump on space")
     .AddFloat("acceleration", &CharacterController3D::acceleration).Range(0, kBig, 1).Tooltip("How fast velocity ramps toward the target (units/s^2)")
     .AddFloat("deceleration", &CharacterController3D::deceleration).Range(0, kBig, 1).Tooltip("How fast it ramps down when stopping")
     .AddFloat("airControl", &CharacterController3D::airControl).Range(0, 1000, 0.01).Tooltip("Accel multiplier while airborne (0..1)")
     .AddBool("driveAnimation", &CharacterController3D::driveAnimation).Tooltip("Set a Character's walk/run/idle anim from movement")
     .AddBool("footIK", &CharacterController3D::footIK).Tooltip("Plant the Character's feet on the ground");
    b.Commit();
}

// TopDownController
void RegisterTopDownController() {
    PropertyBuilder<TopDownController> b("TopDownController", "tdctrl", "Controllers");
    b.Section("Movement")
     .AddFloat("walkSpeed", &TopDownController::walkSpeed).Range(0, 10000, 0.1).Tooltip("Walking speed, units per second")
     .AddFloat("runSpeed", &TopDownController::runSpeed).Range(0, 10000, 0.1).Tooltip("Speed while the sprint key is held")
     .AddKey("sprintKey", &TopDownController::sprintKey).Tooltip("Hold to run (0 = disabled)")
     .AddBool("driveAnimation", &TopDownController::driveAnimation).Tooltip("Drive a sibling Character's idle, walk and run from the movement")
     .AddBool("footIK", &TopDownController::footIK).Tooltip("Plant the Character's feet on the ground")
     .AddBool("rotateToFace", &TopDownController::rotateToFace).Tooltip("Turn the body toward travel")
     .AddFloat("turnSpeed", &TopDownController::turnSpeed).Range(0, 36000, 1).Tooltip("How fast the body turns, degrees per second (0 = snap)")
     .AddFloat("acceleration", &TopDownController::acceleration).Range(0, kBig, 1).Tooltip("Momentum: ramp horizontal velocity toward the target (units/s^2)")
     .AddFloat("deceleration", &TopDownController::deceleration).Range(0, kBig, 1).Tooltip("How fast the speed drops with no input (units/s^2, 0 = instant)")
     .AddFloat("stepOffset", &TopDownController::stepOffset).Range(0, 2, 0.01).Tooltip("Highest ledge (metres) climbed when moving with no Rigidbody3D. 0 = off")
     .AddBool("cameraRelative", &TopDownController::cameraRelative).Tooltip("Movement axes: world-aligned (W = +world Z forward) or relative to the camera yaw")
     .Section("Camera")
     .AddFloat("cameraDistance", &TopDownController::cameraDistance).Range(0, kBig, 0.05).Tooltip("How far the camera sits from the player")
     .AddFloat("cameraPitch", &TopDownController::cameraPitch).Range(-90, 90, 1).Tooltip("Downward tilt (deg); higher = more overhead")
     .AddFloat("cameraYaw", &TopDownController::cameraYaw).Range(-360, 360, 1).Tooltip("Fixed orbit yaw (deg)")
     .AddFloat("lookHeight", &TopDownController::lookHeight).Range(0, kBig, 0.05).Tooltip("Look target height above the player origin")
     .AddFloat("cameraDamping", &TopDownController::cameraDamping).Range(0, 1000, 0.1).Tooltip("0 = instant follow; higher = snappier");
    b.Commit();
}

// TopDownController2D
void RegisterTopDownController2D() {
    PropertyBuilder<TopDownController2D> b("TopDownController2D", "tdctrl2d", "Controllers");
    b.Section("Movement")
     .AddFloat("speed", &TopDownController2D::speed).Range(0, 10000, 0.1).Tooltip("Walk speed")
     .AddFloat("runSpeed", &TopDownController2D::runSpeed).Range(0, 10000, 0.1).Tooltip("Speed while the sprint key is held")
     .AddKey("sprintKey", &TopDownController2D::sprintKey).Tooltip("Hold to run (0 = disabled)")
     .AddBool("normalizeDiagonal", &TopDownController2D::normalizeDiagonal).Tooltip("W+D isn't faster than W alone")
     .AddBool("useGamepad", &TopDownController2D::useGamepad).Tooltip("Left stick overrides the keys when pushed")
     .AddFloat("acceleration", &TopDownController2D::acceleration).Range(0, kBig, 1).Tooltip("Momentum: units/s^2 toward the target speed (0 = instant, arcade-snappy)")
     .AddFloat("deceleration", &TopDownController2D::deceleration).Range(0, kBig, 1).Tooltip("How fast the speed drops with no input (units/s^2, 0 = instant)")
     .Section("Dash")
     .AddKey("dashKey", &TopDownController2D::dashKey).Tooltip("Tap to dash (0 = disabled)")
     .AddFloat("dashSpeed", &TopDownController2D::dashSpeed).Range(0, 10000, 0.1).Tooltip("Speed during a dash")
     .AddFloat("dashDuration", &TopDownController2D::dashDuration).Range(0, 3600, 0.05).Tooltip("Seconds")
     .AddFloat("dashCooldown", &TopDownController2D::dashCooldown).Range(0, 3600, 0.05).Tooltip("Seconds between dashes")
     .Section("Facing")
     .AddEnum("faceMode", &TopDownController2D::faceMode, {"None", "Move", "Mouse"}).Tooltip("What the body turns toward")
     .AddEnum("spriteForward", &TopDownController2D::spriteForward, {"Up", "Right", "Down", "Left"}).Tooltip("Which way the sprite art points at rotation 0")
     .AddFloat("turnSpeed", &TopDownController2D::turnSpeed).Range(0, 36000, 1).Tooltip("Deg/s of turning (0 = snap instantly)")
     .Section("Animation")
     .AddBool("driveAnimation", &TopDownController2D::driveAnimation).Tooltip("Set a Character walk/run/idle from movement")
     .Section("World limits")
     .AddBool("clampBounds", &TopDownController2D::clampBounds).Tooltip("Keep the player inside [boundsMin, boundsMax]")
     .AddVec2("boundsMin", &TopDownController2D::boundsMin).Range(-kBig, kBig, 0.1).Tooltip("Lower-left corner of the allowed area")
     .AddVec2("boundsMax", &TopDownController2D::boundsMax).Range(-kBig, kBig, 0.1).Tooltip("Upper-right corner of the allowed area")
     .AddBool("screenWrap", &TopDownController2D::screenWrap).Tooltip("Wrap around the camera view edges instead")
     .Section("Combat")
     .AddKey("fireKey", &TopDownController2D::fireKey).Tooltip("Hold to shoot (0 = disabled)")
     .AddInt("fireButton", &TopDownController2D::fireButton).Range(-1, 4, 1).Tooltip("Mouse button to shoot (-1 = off; 0 = left)")
     .AddString("projectile", &TopDownController2D::projectile).Tooltip("Prefab spawned as a bullet (give it a Rigidbody2D + Lifetime)")
     .AddFloat("projectileSpeed", &TopDownController2D::projectileSpeed).Range(0, 10000, 0.1).Tooltip("Speed of a projectile, units per second")
     .AddFloat("fireRate", &TopDownController2D::fireRate).Range(0, 10000, 0.1).Tooltip("Shots per second")
     .AddFloat("knockbackTime", &TopDownController2D::knockbackTime).Range(0, 3600, 0.05).Tooltip("Control lockout after a Knockback()");
    b.Commit();
}

// FreeRoamController
void RegisterFreeRoamController() {
    PropertyBuilder<FreeRoamController> b("FreeRoamController", "frctrl", "Controllers");
    b.AddFloat("moveSpeed", &FreeRoamController::moveSpeed).Range(0, 10000, 0.1).Tooltip("Units/sec")
     .AddFloat("boostMultiplier", &FreeRoamController::boostMultiplier).Range(0, 1000, 0.01).Tooltip("Hold sprint to fly faster")
     .AddKey("sprintKey", &FreeRoamController::sprintKey)
     .AddKey("upKey", &FreeRoamController::upKey).Tooltip("Rise (Space)")
     .AddKey("downKey", &FreeRoamController::downKey).Tooltip("Descend ('c'; Ctrl also descends)")
     .AddFloat("mouseSensitivity", &FreeRoamController::mouseSensitivity).Range(0, kBig, 0.1).Tooltip("Degrees per pixel")
     .AddBool("invertY", &FreeRoamController::invertY).Tooltip("Invert vertical mouse look")
     .AddBool("lockCursor", &FreeRoamController::lockCursor).Tooltip("Capture the cursor and always look")
     .AddBool("lookRequiresRightMouse", &FreeRoamController::lookRequiresRightMouse).Tooltip("Otherwise hold RMB to look")
     .AddFloat("minPitch", &FreeRoamController::minPitch).Range(-90, 90, 1).Tooltip("Lowest look angle, degrees")
     .AddFloat("maxPitch", &FreeRoamController::maxPitch).Range(-90, 90, 1).Tooltip("Highest look angle, degrees")
     .AddFloat("acceleration", &FreeRoamController::acceleration).Range(0, kBig, 1).Tooltip("Smoothing toward the target velocity (0 = instant)")
     .AddFloat("yaw", &FreeRoamController::yaw).Range(-360, 360, 1).Tooltip("Look angles (degrees)")
     .AddFloat("pitch", &FreeRoamController::pitch).Range(-90, 90, 1).Tooltip("Look angles (degrees)");
    b.Commit();
}

// ClickToMoveController
void RegisterClickToMoveController() {
    PropertyBuilder<ClickToMoveController> b("ClickToMoveController", "ctmctrl", "Controllers");
    b.AddFloat("walkSpeed", &ClickToMoveController::walkSpeed).Range(0, 10000, 0.1).Tooltip("Walking speed, units per second")
     .AddFloat("runSpeed", &ClickToMoveController::runSpeed).Range(0, 10000, 0.1).Tooltip("Speed while the sprint key is held")
     .AddKey("runKey", &ClickToMoveController::runKey).Tooltip("Hold to run (0 = disabled)")
     .AddFloat("stopDistance", &ClickToMoveController::stopDistance).Range(0, kBig, 0.05).Tooltip("How close counts as \"arrived\"")
     .AddFloat("arriveRadius", &ClickToMoveController::arriveRadius).Range(0, kBig, 0.05).Tooltip("Ease to a stop over the last this-many metres")
     .AddFloat("turnSpeed", &ClickToMoveController::turnSpeed).Range(0, 36000, 1).Tooltip("How fast the body turns toward travel")
     .AddFloat("stepOffset", &ClickToMoveController::stepOffset).Range(0, 2, 0.01).Tooltip("Highest ledge (metres) climbed when moving with no Rigidbody3D. 0 = off")
     .AddInt("mouseButton", &ClickToMoveController::mouseButton).Range(0, 4, 1).Tooltip("Which button sets the destination (0=left)")
     .AddBool("holdToMove", &ClickToMoveController::holdToMove).Tooltip("Hold the button to keep retargeting (else single clicks)")
     .AddBool("driveAnimation", &ClickToMoveController::driveAnimation).Tooltip("Animate a sibling Character from movement")
     .AddBool("footIK", &ClickToMoveController::footIK).Tooltip("Plant the Character's feet on the ground")
     .AddBool("showCursor", &ClickToMoveController::showCursor).Tooltip("Keep the mouse pointer visible (you click to move!)")
     .AddFloat("groundY", &ClickToMoveController::groundY).Range(-kBig, kBig, 0.05).Tooltip("Ground plane height when usePlayerHeight is off")
     .AddBool("usePlayerHeight", &ClickToMoveController::usePlayerHeight).Tooltip("Pick on the plane at the player's current Y")
     .AddBool("usePathfinding", &ClickToMoveController::usePathfinding).Tooltip("Route around obstacles with the scene navigation")
     .AddFloat("repathInterval", &ClickToMoveController::repathInterval).Range(0, 3600, 0.05).Tooltip("Seconds between path re-plans")
     .AddBool("pickColliders", &ClickToMoveController::pickColliders).Tooltip("A click lands on the floor, stair or platform under the pointer (solid, facing up); else the flat plane")
     .AddBool("giveUpWhenStuck", &ClickToMoveController::giveUpWhenStuck).Tooltip("Stop walking when pressed against a wall instead of running on the spot")
     .AddFloat("stuckTime", &ClickToMoveController::stuckTime).Range(0.05, 60, 0.05).Tooltip("Seconds of barely moving before giving up")
     .Section("Follow camera")
     .AddBool("followCamera", &ClickToMoveController::followCamera).Tooltip("Position the main Camera each frame")
     .AddFloat("cameraHeight", &ClickToMoveController::cameraHeight).Range(0, kBig, 0.05).Tooltip("Look target height above the player origin")
     .AddFloat("cameraDistance", &ClickToMoveController::cameraDistance).Range(0, kBig, 0.05).Tooltip("Distance from the player")
     .AddFloat("minDistance", &ClickToMoveController::minDistance).Range(0, kBig, 0.05).Tooltip("Closest the camera may come")
     .AddFloat("maxDistance", &ClickToMoveController::maxDistance).Range(0, kBig, 0.05).Tooltip("Farthest the camera may go")
     .AddFloat("cameraYaw", &ClickToMoveController::cameraYaw).Range(-360, 360, 1).Tooltip("Orbit angle (degrees); rotate with middle-drag / Q,E")
     .AddFloat("cameraPitch", &ClickToMoveController::cameraPitch).Range(-90, 90, 1).Tooltip("Downward tilt (degrees)")
     .AddFloat("minPitch", &ClickToMoveController::minPitch).Range(-90, 90, 1).Tooltip("Lowest look angle, degrees")
     .AddFloat("maxPitch", &ClickToMoveController::maxPitch).Range(-90, 90, 1).Tooltip("Highest look angle, degrees")
     .AddFloat("rotateSpeed", &ClickToMoveController::rotateSpeed).Range(0, 36000, 1).Tooltip("Degrees per pixel of middle-drag")
     .AddFloat("keyRotateSpeed", &ClickToMoveController::keyRotateSpeed).Range(0, 36000, 1).Tooltip("Degrees/sec for the rotate keys")
     .AddKey("rotateLeftKey", &ClickToMoveController::rotateLeftKey).Tooltip("E.g. 'q' (0 = disabled)")
     .AddKey("rotateRightKey", &ClickToMoveController::rotateRightKey).Tooltip("E.g. 'e'")
     .AddFloat("cameraDamping", &ClickToMoveController::cameraDamping).Range(0, 1000, 0.1).Tooltip("0 = snap; higher = smoother follow");
    b.Commit();
}

// ThirdPersonShooterController
void RegisterThirdPersonShooterController() {
    PropertyBuilder<ThirdPersonShooterController> b("ThirdPersonShooterController", "tpsctrl", "Controllers");
    b.Section("Movement")
     .AddFloat("walkSpeed", &ThirdPersonShooterController::walkSpeed).Range(0, 10000, 0.1).Tooltip("Walking speed, units per second")
     .AddFloat("runSpeed", &ThirdPersonShooterController::runSpeed).Range(0, 10000, 0.1).Tooltip("Speed while the sprint key is held")
     .AddFloat("jumpForce", &ThirdPersonShooterController::jumpForce).Range(0, kBig, 0.1).Tooltip("Upward speed of a jump")
     .AddKey("sprintKey", &ThirdPersonShooterController::sprintKey).Tooltip("Hold to run (matches the other controllers)")
     .AddBool("canJump", &ThirdPersonShooterController::canJump).Tooltip("Allow jumping")
     .AddInt("maxJumps", &ThirdPersonShooterController::maxJumps).Range(1, 16, 1).Tooltip("1 = single jump, 2 = double jump, etc")
     .AddBool("driveAnimation", &ThirdPersonShooterController::driveAnimation).Tooltip("Drive a sibling Character's idle, walk and run from the movement")
     .AddBool("footIK", &ThirdPersonShooterController::footIK).Tooltip("Plant the Character's feet on the ground")
     .AddFloat("walkAcceleration", &ThirdPersonShooterController::walkAcceleration).Range(0, kBig, 1).Tooltip("Acceleration while walking (units/s^2)")
     .AddFloat("acceleration", &ThirdPersonShooterController::acceleration).Range(0, kBig, 1).Tooltip("How fast the speed rises toward the target (units/s^2, 0 = instant)")
     .AddFloat("deceleration", &ThirdPersonShooterController::deceleration).Range(0, kBig, 1).Tooltip("How fast the speed drops with no input (units/s^2, 0 = instant)")
     .AddFloat("steerRate", &ThirdPersonShooterController::steerRate).Range(0, 36000, 1).Tooltip("How fast a change of direction drops the old heading (units/s^2)")
     .AddFloat("airControl", &ThirdPersonShooterController::airControl).Range(0, 1000, 0.01).Tooltip("Control while airborne (0 = none, 1 = full)")
     .AddFloat("stepOffset", &ThirdPersonShooterController::stepOffset).Range(-kBig, kBig, 0.05).Tooltip("Max stair / curb height (0 = no step-up)")
     .AddFloat("coyoteTime", &ThirdPersonShooterController::coyoteTime).Range(0, 3600, 0.05).Tooltip("A jump still works this long after leaving a ledge, seconds")
     .AddFloat("jumpBufferTime", &ThirdPersonShooterController::jumpBufferTime).Range(0, 3600, 0.05).Tooltip("A jump pressed this long before landing still counts, seconds")
     .AddFloat("turnSpeed", &ThirdPersonShooterController::turnSpeed).Range(0, 36000, 1).Tooltip("Body snaps to the aim direction (1/s)")
     .Section("Look / camera")
     .AddFloat("mouseSensitivity", &ThirdPersonShooterController::mouseSensitivity).Range(0, kBig, 0.1).Tooltip("Degrees of turn per pixel of mouse movement")
     .AddBool("invertY", &ThirdPersonShooterController::invertY).Tooltip("Invert vertical mouse look")
     .AddFloat("minPitch", &ThirdPersonShooterController::minPitch).Range(-90, 90, 1).Tooltip("Lowest look angle, degrees")
     .AddFloat("maxPitch", &ThirdPersonShooterController::maxPitch).Range(-90, 90, 1).Tooltip("Highest look angle, degrees")
     .AddFloat("distance", &ThirdPersonShooterController::distance).Range(0, kBig, 0.05).Tooltip("Hip-fire camera distance")
     .AddFloat("cameraHeight", &ThirdPersonShooterController::cameraHeight).Range(0, kBig, 0.05).Tooltip("Shoulder/look height above the player origin")
     .AddFloat("shoulderOffset", &ThirdPersonShooterController::shoulderOffset).Range(-kBig, kBig, 0.05).Tooltip("Over-the-shoulder lateral offset")
     .AddFloat("pivotDampingXZ", &ThirdPersonShooterController::pivotDampingXZ).Range(0, 1000, 0.1).Tooltip("Camera pivot smoothing on the ground plane (0 = rigid)")
     .AddFloat("pivotDampingY", &ThirdPersonShooterController::pivotDampingY).Range(0, 1000, 0.1).Tooltip("Camera pivot smoothing in height (0 = rigid)")
     .AddFloat("maxPivotLag", &ThirdPersonShooterController::maxPivotLag).Range(0, kBig, 0.05).Tooltip("The pivot never trails the player by more (m); 0 = no limit")
     .AddBool("cameraCollision", &ThirdPersonShooterController::cameraCollision).Tooltip("Pull in so the view never clips walls")
     .AddFloat("cameraCollisionSkin", &ThirdPersonShooterController::cameraCollisionSkin).Range(0, kBig, 0.05).Tooltip("Gap kept between the camera and an obstacle")
     .AddFloat("cameraCollisionRadius", &ThirdPersonShooterController::cameraCollisionRadius).Range(0, kBig, 0.05).Tooltip("Radius of the camera probe used to detect obstacles")
     .AddInt("cameraCollisionMask", &ThirdPersonShooterController::cameraCollisionMask).Tooltip("Collision layers the camera avoids (bit n = layer n)")
     .AddFloat("cameraCollisionPullIn", &ThirdPersonShooterController::cameraCollisionPullIn).Range(0, 1000, 0.1).Tooltip("How fast a hair-closer obstacle eases the camera in")
     .AddFloat("cameraCollisionRecover", &ThirdPersonShooterController::cameraCollisionRecover).Range(0, 1000, 0.1).Tooltip("Ease the camera back out once an obstacle clears (spring arm) instead of snapping. Higher = quicker recovery")
     .Section("Aim")
     .AddInt("aimButton", &ThirdPersonShooterController::aimButton).Range(0, 4, 1).Tooltip("SDL right button")
     .AddFloat("aimDistance", &ThirdPersonShooterController::aimDistance).Range(0, kBig, 0.05).Tooltip("Closer when aiming (zoom over the shoulder)")
     .AddFloat("aimShoulder", &ThirdPersonShooterController::aimShoulder).Range(-kBig, kBig, 0.05).Tooltip("Over-the-shoulder shift while aiming")
     .AddFloat("aimSpeed", &ThirdPersonShooterController::aimSpeed).Range(0, 10000, 0.1).Tooltip("How fast it eases between hip and aim")
     .Section("Fire")
     .AddInt("fireButton", &ThirdPersonShooterController::fireButton).Range(0, 4, 1).Tooltip("Mouse button that fires")
     .AddBool("autoFire", &ThirdPersonShooterController::autoFire).Tooltip("Hold to keep firing vs one shot per click")
     .AddFloat("fireRate", &ThirdPersonShooterController::fireRate).Range(0, 10000, 0.1).Tooltip("Shots/sec when autoFire")
     .Section("Cursor")
     .AddBool("lockCursor", &ThirdPersonShooterController::lockCursor).Tooltip("Hide + lock the cursor while playing")
     .Section("Lean")
     .AddKey("leanLeftKey", &ThirdPersonShooterController::leanLeftKey)
     .AddKey("leanRightKey", &ThirdPersonShooterController::leanRightKey)
     .AddFloat("leanAngle", &ThirdPersonShooterController::leanAngle).Range(0, 360, 1).Tooltip("Camera roll + body-lean degrees")
     .AddFloat("leanOffset", &ThirdPersonShooterController::leanOffset).Range(-kBig, kBig, 0.05).Tooltip("Sideways camera shift while leaning")
     .AddFloat("leanSpeed", &ThirdPersonShooterController::leanSpeed).Range(0, 10000, 0.1).Tooltip("How fast the lean eases in and out");
    b.Commit();
}

// TopDownShooterController
void RegisterTopDownShooterController() {
    PropertyBuilder<TopDownShooterController> b("TopDownShooterController", "tdsctrl", "Controllers");
    b.Section("Movement")
     .AddFloat("walkSpeed", &TopDownShooterController::walkSpeed).Range(0, 10000, 0.1).Tooltip("Walking speed, units per second")
     .AddFloat("runSpeed", &TopDownShooterController::runSpeed).Range(0, 10000, 0.1).Tooltip("Speed while the sprint key is held")
     .AddKey("sprintKey", &TopDownShooterController::sprintKey).Tooltip("Hold to run (0 = off: shooters usually don't)")
     .AddFloat("acceleration", &TopDownShooterController::acceleration).Range(0, kBig, 1).Tooltip("How fast the speed rises toward the target (units/s^2, 0 = instant)")
     .AddFloat("deceleration", &TopDownShooterController::deceleration).Range(0, kBig, 1).Tooltip("How fast the speed drops with no input (units/s^2, 0 = instant)")
     .AddFloat("backpedalMultiplier", &TopDownShooterController::backpedalMultiplier).Range(0, 1000, 0.01).Tooltip("Speed when moving away from the aim")
     .AddBool("cameraRelative", &TopDownShooterController::cameraRelative).Tooltip("WASD follows the camera yaw instead of world axes")
     .AddFloat("stepOffset", &TopDownShooterController::stepOffset).Range(0, 2, 0.01).Tooltip("Highest ledge (metres) climbed when moving with no Rigidbody3D. 0 = off")
     .AddBool("driveAnimation", &TopDownShooterController::driveAnimation).Tooltip("Drive a sibling Character's idle, walk and run from the movement")
     .Section("Aim")
     .AddEnum("aimMode", &TopDownShooterController::aimMode, {"Mouse", "MoveDirection", "Auto"}).Tooltip("Where the player aims: mouse, movement direction, or automatic")
     .AddFloat("turnSpeed", &TopDownShooterController::turnSpeed).Range(0, 36000, 1).Tooltip("How fast the body turns to the aim (0 = snap)")
     .Section("Weapon")
     .AddEnum("fireMode", &TopDownShooterController::fireMode, {"Bullets", "Prefab", "Hitscan"}).Tooltip("How a shot is made")
     .AddInt("fireButton", &TopDownShooterController::fireButton).Range(0, 4, 1).Tooltip("Mouse button (0 = left)")
     .AddKey("fireKey", &TopDownShooterController::fireKey).Tooltip("Optional keyboard fire")
     .AddInt("fireGamepadButton", &TopDownShooterController::fireGamepadButton).Range(-1, 31, 1).Tooltip("Gamepad button that fires (-1 = none)")
     .AddBool("autoFire", &TopDownShooterController::autoFire).Tooltip("Hold to keep firing")
     .AddFloat("fireRate", &TopDownShooterController::fireRate).Range(0, 10000, 0.1).Tooltip("Shots per second")
     .AddFloat("damage", &TopDownShooterController::damage).Range(0, kBig, 0.1).Tooltip("Damage dealt per hit")
     .AddFloat("projectileSpeed", &TopDownShooterController::projectileSpeed).Range(0, 10000, 0.1).Tooltip("Speed of a projectile, units per second")
     .AddFloat("projectileLifetime", &TopDownShooterController::projectileLifetime).Range(0, 3600, 0.05).Tooltip("Seconds before a projectile disappears")
     .AddFloat("range", &TopDownShooterController::range).Range(0, kBig, 0.05).Tooltip("Hitscan reach")
     .AddInt("pellets", &TopDownShooterController::pellets).Range(1, 1000, 1).Tooltip("Bullets per shot (shotgun > 1)")
     .AddFloat("spread", &TopDownShooterController::spread).Range(0, kBig, 0.1).Tooltip("Random cone (degrees)")
     .AddFloat("impactForce", &TopDownShooterController::impactForce).Range(0, kBig, 0.1).Tooltip("Impulse given to what it hits")
     .AddFloat("bulletSize", &TopDownShooterController::bulletSize).Range(0, kBig, 0.05).Tooltip("Size of a bullet")
     .AddColor("bulletColor", &TopDownShooterController::bulletColor).Range(0, 1, 0.01).Tooltip("Colour of a bullet")
     .AddString("projectile", &TopDownShooterController::projectile).Tooltip("Prefab for FireMode::Prefab")
     .AddString("weapon", &TopDownShooterController::weapon).Tooltip("A gun from the weapon list. Empty keeps the numbers in this section")
     .AddFloat("muzzleHeight", &TopDownShooterController::muzzleHeight).Range(-kBig, kBig, 0.05).Tooltip("Bullets start this high above the player origin")
     .AddFloat("muzzleForward", &TopDownShooterController::muzzleForward).Range(-kBig, kBig, 0.05).Tooltip("... and this far in front")
     .Section("Ammo")
     .AddInt("magazineSize", &TopDownShooterController::magazineSize).Range(0, kBig, 1).Tooltip("0 = never reload")
     .AddKey("reloadKey", &TopDownShooterController::reloadKey)
     .AddFloat("reloadTime", &TopDownShooterController::reloadTime).Range(0, 3600, 0.05).Tooltip("Seconds a reload takes")
     .AddBool("autoReload", &TopDownShooterController::autoReload).Tooltip("Reload when you fire an empty magazine")
     .Section("Dash")
     .AddKey("dashKey", &TopDownShooterController::dashKey).Tooltip("Space")
     .AddInt("dashGamepadButton", &TopDownShooterController::dashGamepadButton).Range(-1, 31, 1).Tooltip("Pad A (-1 = none)")
     .AddFloat("dashSpeed", &TopDownShooterController::dashSpeed).Range(0, 10000, 0.1).Tooltip("Peak speed at the start of the dash")
     .AddFloat("dashTime", &TopDownShooterController::dashTime).Range(0, 3600, 0.05).Tooltip("Seconds a dash lasts")
     .AddFloat("dashCooldown", &TopDownShooterController::dashCooldown).Range(0, 3600, 0.05).Tooltip("After a dash ends")
     .AddBool("dashInvulnerable", &TopDownShooterController::dashInvulnerable).Tooltip("No damage while dashing (sibling HealthStat)")
     .Section("Camera")
     .AddFloat("cameraDistance", &TopDownShooterController::cameraDistance).Range(0, kBig, 0.05).Tooltip("How far the camera sits from the player")
     .AddFloat("cameraPitch", &TopDownShooterController::cameraPitch).Range(-90, 90, 1).Tooltip("Downward tilt (deg)")
     .AddFloat("cameraYaw", &TopDownShooterController::cameraYaw).Range(-360, 360, 1).Tooltip("Fixed horizontal angle of the camera, degrees")
     .AddFloat("cameraDamping", &TopDownShooterController::cameraDamping).Range(0, 1000, 0.1).Tooltip("Camera follow smoothing (0 = rigid)")
     .AddFloat("aimLookAhead", &TopDownShooterController::aimLookAhead).Range(-kBig, kBig, 0.05).Tooltip("Share of the way to the cursor the camera leans")
     .AddFloat("maxLookAhead", &TopDownShooterController::maxLookAhead).Range(-kBig, kBig, 0.05).Tooltip("Farthest the camera leans toward the cursor")
     .AddBool("wheelZoom", &TopDownShooterController::wheelZoom).Tooltip("The mouse wheel changes the camera distance")
     .AddFloat("minDistance", &TopDownShooterController::minDistance).Range(0, kBig, 0.05).Tooltip("Closest the camera may come")
     .AddFloat("maxDistance", &TopDownShooterController::maxDistance).Range(0, kBig, 0.05).Tooltip("Farthest the camera may go")
     .AddFloat("fireShake", &TopDownShooterController::fireShake).Range(0, 1000, 0.01).Tooltip("Camera kick per shot");
    b.Commit();
}

// Platformer25DController
void RegisterPlatformer25DController() {
    PropertyBuilder<Platformer25DController> b("Platformer25DController", "p25ctrl", "Controllers");
    b.Section("Run")
     .AddFloat("walkSpeed", &Platformer25DController::walkSpeed).Range(0, 10000, 0.1).Tooltip("Walking speed, units per second")
     .AddFloat("runSpeed", &Platformer25DController::runSpeed).Range(0, 10000, 0.1).Tooltip("Speed while the sprint key is held")
     .AddKey("sprintKey", &Platformer25DController::sprintKey)
     .AddFloat("acceleration", &Platformer25DController::acceleration).Range(0, kBig, 1).Tooltip("How fast the speed rises toward the target (units/s^2, 0 = instant)")
     .AddFloat("deceleration", &Platformer25DController::deceleration).Range(0, kBig, 1).Tooltip("How fast the speed drops with no input (units/s^2, 0 = instant)")
     .AddFloat("airControl", &Platformer25DController::airControl).Range(0, 1000, 0.01).Tooltip("Control while airborne (0 = none, 1 = full)")
     .AddFloat("stepHeight", &Platformer25DController::stepHeight).Range(0, kBig, 0.05).Tooltip("Walk up ledges this high without jumping")
     .AddFloat("stickRunThreshold", &Platformer25DController::stickRunThreshold).Range(0, 3600, 0.05).Tooltip("Gamepad: push the stick this far to run")
     .AddBool("driveAnimation", &Platformer25DController::driveAnimation).Tooltip("Drive a sibling Character's idle, walk and run from the movement")
     .Section("Jump")
     .AddBool("canJump", &Platformer25DController::canJump).Tooltip("Allow jumping")
     .AddKey("jumpKey", &Platformer25DController::jumpKey)
     .AddInt("jumpGamepadButton", &Platformer25DController::jumpGamepadButton).Range(-1, 31, 1).Tooltip("A (-1 = none)")
     .AddFloat("jumpForce", &Platformer25DController::jumpForce).Range(0, kBig, 0.1).Tooltip("Upward speed of a jump")
     .AddInt("maxJumps", &Platformer25DController::maxJumps).Range(1, 16, 1).Tooltip("2 = double jump")
     .AddFloat("jumpCut", &Platformer25DController::jumpCut).Range(0, 1000, 0.01).Tooltip("Upward speed kept when you let go early (1 = fixed height)")
     .AddFloat("fallGravity", &Platformer25DController::fallGravity).Range(-1000, 1000, 0.1).Tooltip("Extra gravity while falling (snappier landings)")
     .AddFloat("maxFallSpeed", &Platformer25DController::maxFallSpeed).Range(0, 10000, 0.1).Tooltip("Terminal fall speed (0 = no limit)")
     .AddFloat("coyoteTime", &Platformer25DController::coyoteTime).Range(0, 3600, 0.05).Tooltip("A jump still works this long after leaving a ledge, seconds")
     .AddFloat("jumpBufferTime", &Platformer25DController::jumpBufferTime).Range(0, 3600, 0.05).Tooltip("A jump pressed this long before landing still counts, seconds")
     .Section("Stance")
     .AddKey("crouchKey", &Platformer25DController::crouchKey)
     .AddKey("proneKey", &Platformer25DController::proneKey)
     .AddBool("toggleStance", &Platformer25DController::toggleStance).Tooltip("Tap to toggle vs hold")
     .AddFloat("crouchSpeed", &Platformer25DController::crouchSpeed).Range(0, 10000, 0.1).Tooltip("Speed while crouched")
     .AddFloat("proneSpeed", &Platformer25DController::proneSpeed).Range(0, 10000, 0.1).Tooltip("Speed while prone")
     .AddBool("allowProne", &Platformer25DController::allowProne).Tooltip("False: no prone at all (key and gamepad)")
     .AddBool("resizeBody", &Platformer25DController::resizeBody).Tooltip("Crouch / prone shrink the collider (fit under low things; no standing into a ceiling)")
     .AddFloat("crouchHeight", &Platformer25DController::crouchHeight).Range(0, kBig, 0.05).Tooltip("Crouched body height, fraction of standing")
     .AddFloat("proneHeight", &Platformer25DController::proneHeight).Range(0, kBig, 0.05).Tooltip("Prone body height, fraction of standing")
     .AddInt("stanceGamepadButton", &Platformer25DController::stanceGamepadButton).Range(-1, 31, 1).Tooltip("B: tap = crouch / stand, hold = prone (-1 = none)")
     .AddFloat("proneHoldTime", &Platformer25DController::proneHoldTime).Range(0, 3600, 0.05).Tooltip("Seconds the gamepad button is held to go prone")
     .Section("Depth layers")
     .AddInt("layerCount", &Platformer25DController::layerCount).Range(1, 16, 1).Tooltip("LittleBigPlanet uses 3")
     .AddFloat("layerSpacing", &Platformer25DController::layerSpacing).Range(0, kBig, 0.05).Tooltip("Distance between layers (world Z)")
     .AddFloat("frontLayerZ", &Platformer25DController::frontLayerZ).Range(-kBig, kBig, 0.05).Tooltip("World Z of layer 0; deeper layers are further from the camera")
     .AddInt("layer", &Platformer25DController::layer).Range(0, 15, 1).Tooltip("Current layer (the starting layer when the scene starts)")
     .AddKey("layerBackKey", &Platformer25DController::layerBackKey)
     .AddKey("layerFrontKey", &Platformer25DController::layerFrontKey)
     .AddFloat("layerSwitchSpeed", &Platformer25DController::layerSwitchSpeed).Range(0, 10000, 0.1).Tooltip("How quickly you slide between layers")
     .AddBool("checkLayerFree", &Platformer25DController::checkLayerFree).Tooltip("Only switch when the other layer has room")
     .AddFloat("bodyRadius", &Platformer25DController::bodyRadius).Range(0, kBig, 0.05).Tooltip("For the room check")
     .Section("Facing")
     .AddFloat("turnSpeed", &Platformer25DController::turnSpeed).Range(0, 36000, 1).Tooltip("How fast the body turns, degrees per second (0 = snap)")
     .AddFloat("faceCameraAngle", &Platformer25DController::faceCameraAngle).Range(0, 360, 1).Tooltip("Turn this far toward the camera so the face shows")
     .Section("Grab")
     .AddBool("canGrab", &Platformer25DController::canGrab).Tooltip("Allow grabbing and dragging objects")
     .AddKey("grabKey", &Platformer25DController::grabKey)
     .AddInt("grabGamepadButton", &Platformer25DController::grabGamepadButton).Range(-1, 31, 1).Tooltip("Gamepad button that grabs (-1 = none)")
     .AddFloat("grabReach", &Platformer25DController::grabReach).Range(0, kBig, 0.05).Tooltip("How far the player can reach to grab")
     .AddFloat("grabPullSpeed", &Platformer25DController::grabPullSpeed).Range(0, 10000, 0.1).Tooltip("Speed multiplier while dragging something")
     .AddBool("grabHang", &Platformer25DController::grabHang).Tooltip("Catch a ledge (the top edge of something solid) in the air and hang")
     .AddBool("ledgeClimb", &Platformer25DController::ledgeClimb).Tooltip("W / up while hanging climbs onto the ledge")
     .AddFloat("climbTime", &Platformer25DController::climbTime).Range(0, 3600, 0.05).Tooltip("Seconds to pull yourself up")
     .Section("Camera")
     .AddFloat("cameraDistance", &Platformer25DController::cameraDistance).Range(0, kBig, 0.05).Tooltip("How far the camera sits from the player")
     .AddFloat("cameraHeight", &Platformer25DController::cameraHeight).Range(0, kBig, 0.05).Tooltip("Height of the point the camera looks at")
     .AddFloat("cameraPitch", &Platformer25DController::cameraPitch).Range(-90, 90, 1).Tooltip("Look down a little (deg)")
     .AddFloat("lookAhead", &Platformer25DController::lookAhead).Range(-kBig, kBig, 0.05).Tooltip("Lead in the direction you're running")
     .AddFloat("cameraDamping", &Platformer25DController::cameraDamping).Range(0, 1000, 0.1).Tooltip("Camera follow smoothing (0 = rigid)")
     .AddFloat("verticalDamping", &Platformer25DController::verticalDamping).Range(0, 1000, 0.1).Tooltip("Slower up / down follow, so jumps don't jerk the view")
     .AddFloat("speedZoom", &Platformer25DController::speedZoom).Range(0, 1000, 0.01).Tooltip("Pull back this much per unit of speed")
     .AddBool("cameraFollowsLayer", &Platformer25DController::cameraFollowsLayer).Tooltip("Off: the camera stays on the middle of the layers");
    b.Commit();
}

// ---- Vehicles, projectiles and spawners ------------------------------------

// The open-world tuning settings come from one table (VehicleTuning.hpp): the same rows the presets, the scene file and
// SetSetting use. Grouped so the Inspector shows Simple first, then Engine, Drivetrain, Steering and so on.
static void AddVehicleTuningRows(PropertyBuilder<VehicleController>& b) {
    for (const VehicleTuning::Desc& d : VehicleTuning::Table()) {
        switch (d.kind) {
            case VehicleTuning::KFloat:
                b.AddFloat(d.name, static_cast<float VehicleController::*>(d.f)).Range(d.lo, d.hi, d.step); break;
            case VehicleTuning::KInt:
                b.AddInt(d.name, static_cast<int VehicleController::*>(d.i)).Range(d.lo, d.hi, 1); break;
            case VehicleTuning::KBool:
                b.AddBool(d.name, static_cast<bool VehicleController::*>(d.b)); break;
            case VehicleTuning::KEnum: {
                std::vector<std::string> opts; std::string cur;
                for (const char* c = d.options; ; ++c) { if (*c == '|' || !*c) { opts.push_back(cur); cur.clear(); if (!*c) break; } else cur += *c; }
                b.AddEnum(d.name, static_cast<int VehicleController::*>(d.i), opts); break; }
            case VehicleTuning::KKey:
                b.AddKey(d.name, static_cast<char VehicleController::*>(d.k)); break;
        }
        b.Group(d.group).Tooltip(d.tip);
    }
}

// VehicleController
void RegisterVehicleController() {
    PropertyBuilder<VehicleController> b("VehicleController", "vehicle", "Vehicles");
    AddVehicleTuningRows(b);
    b.AddFloat("groundCheckDistance", &VehicleController::groundCheckDistance).Range(0, kBig, 0.05).Tooltip("Down-ray length for \"on the ground\"")
     .Section("Per-wheel raycast suspension")
     .AddBool("suspension", &VehicleController::suspension).Tooltip("Enable spring suspension + body tilt")
     .AddFloat("rideHeight", &VehicleController::rideHeight).Range(0, kBig, 0.05).Tooltip("Chassis height the spring rests at (units)")
     .AddFloat("springStrength", &VehicleController::springStrength).Range(0, 1000, 0.01).Tooltip("Vertical spring stiffness")
     .AddFloat("springDamping", &VehicleController::springDamping).Range(0, 1000, 0.1).Tooltip("Vertical spring damper")
     .AddFloat("suspensionTravel", &VehicleController::suspensionTravel).Range(0, kBig, 0.05).Tooltip("Droop below rideHeight before airborne")
     .AddFloat("wheelBase", &VehicleController::wheelBase).Range(0, kBig, 0.05).Tooltip("Front-to-rear wheel spacing")
     .AddFloat("trackWidth", &VehicleController::trackWidth).Range(0, kBig, 0.05).Tooltip("Left-to-right wheel spacing")
     .AddFloat("bodyLean", &VehicleController::bodyLean).Range(0, 360, 1).Tooltip("Chassis lean from accel/cornering (0 = off)")
     .AddFloat("maxTilt", &VehicleController::maxTilt).Range(0, 360, 1).Tooltip("Clamp body roll/pitch (degrees)")
     .AddFloat("tiltSmooth", &VehicleController::tiltSmooth).Range(0, 1000, 0.1).Tooltip("How fast tilt eases toward target")
     .AddBool("followCamera", &VehicleController::followCamera).Tooltip("Chase the scene's main camera behind the car")
     .AddFloat("camDistance", &VehicleController::camDistance).Range(0, kBig, 0.05).Tooltip("Distance of the chase camera behind the car")
     .AddFloat("camHeight", &VehicleController::camHeight).Range(0, kBig, 0.05).Tooltip("Height of the chase camera above the car")
     .AddFloat("camLerp", &VehicleController::camLerp).Range(0, 1000, 0.1).Tooltip("How fast the chase camera follows")
     .AddKey("handbrakeKey", &VehicleController::handbrakeKey);
    b.Commit();
}

// VehicleSeat
void RegisterVehicleSeat() {
    PropertyBuilder<VehicleSeat> b("VehicleSeat", "vehicleseat", "Vehicles");
    b.AddBool("driver", &VehicleSeat::driver).Tooltip("On: sitting here drives the vehicle. Off: a passenger seat")
     .AddVec3("sitPoint", &VehicleSeat::sitPoint).Range(-kBig, kBig, 0.01).Tooltip("Local point the body is carried at")
     .AddVec3("exitPoint", &VehicleSeat::exitPoint).Range(-kBig, kBig, 0.01).Tooltip("Local point they step out to. Blocked: the mirrored sides, then the roof")
     .AddFloat("useRadius", &VehicleSeat::useRadius).Range(0, kBig, 0.05).Tooltip("How close the player must be to get in")
     .AddString("prompt", &VehicleSeat::prompt).Tooltip("Text shown while a player is in range")
     .AddKey("enterKey", &VehicleSeat::enterKey);
    b.Commit();
}

// VehicleController2D
void RegisterVehicleController2D() {
    PropertyBuilder<VehicleController2D> b("VehicleController2D", "vehicle2d", "Vehicles");
    b.AddFloat("acceleration", &VehicleController2D::acceleration).Range(0, kBig, 1).Tooltip("How fast the speed rises toward the target (units/s^2, 0 = instant)")
     .AddFloat("maxSpeed", &VehicleController2D::maxSpeed).Range(0, 10000, 0.1).Tooltip("Top speed, units per second")
     .AddFloat("reverseSpeed", &VehicleController2D::reverseSpeed).Range(0, 10000, 0.1).Tooltip("Top reverse speed")
     .AddFloat("brakeForce", &VehicleController2D::brakeForce).Range(0, kBig, 0.1).Tooltip("Deceleration while braking (units/s^2)")
     .AddFloat("drag", &VehicleController2D::drag).Range(0, kBig, 0.1).Tooltip("Slowdown while coasting")
     .AddFloat("turnSpeed", &VehicleController2D::turnSpeed).Range(0, 36000, 1).Tooltip("Deg/s steering (top-down only)")
     .AddFloat("grip", &VehicleController2D::grip).Range(0, 1000, 0.01).Tooltip("How fast sideways slide is killed (high = sticky)")
     .AddFloat("handbrakeGrip", &VehicleController2D::handbrakeGrip).Range(0, 1000, 0.01).Tooltip("Sideways grip while the handbrake is held (low = drifty)")
     .AddBool("sideView", &VehicleController2D::sideView).Tooltip("True = platformer car (drive on X, gravity on)")
     .AddKey("handbrakeKey", &VehicleController2D::handbrakeKey);
    b.Commit();
}

// Projectile3D
void RegisterProjectile3D() {
    PropertyBuilder<Projectile3D> b("Projectile3D", "proj3d", "Gameplay");
    b.AddVec3("velocity", &Projectile3D::velocity).Range(-kBig, kBig, 0.1).Tooltip("World units per second")
     .AddFloat("damage", &Projectile3D::damage).Range(0, kBig, 0.1).Tooltip("Damage dealt per hit")
     .AddFloat("lifetime", &Projectile3D::lifetime).Range(0, 3600, 0.05).Tooltip("Seconds before it disappears")
     .AddFloat("gravityScale", &Projectile3D::gravityScale).Range(0, 1000, 0.01).Tooltip("0 = straight line; 1 = drops like a grenade")
     .AddFloat("impactForce", &Projectile3D::impactForce).Range(0, kBig, 0.1).Tooltip("Impulse given to a Rigidbody3D it hits")
     .AddInt("pierce", &Projectile3D::pierce).Range(0, 1000, 1).Tooltip("Extra targets it passes through")
     .AddBool("bounce", &Projectile3D::bounce).Tooltip("Ricochet off walls instead of stopping")
     .AddInt("maxBounces", &Projectile3D::maxBounces).Range(0, 1000, 1).Tooltip("How many ricochets before it stops");
    b.Commit();
}

// Volume
void RegisterVolume() {
    PropertyBuilder<Volume> b("Volume", "volume", "Gameplay");
    b.AddEnum("kind", &Volume::kind, {"Checkpoint", "Kill", "Force", "Atmosphere", "Ambience", "Reverb"}).Tooltip("What the region does")
     .AddEnum("shape", &Volume::shape, {"Box", "Sphere", "Cylinder"}).Tooltip("Box, the ellipsoid inside the box, or the cylinder standing on the Y axis")
     .AddVec3("size", &Volume::size).Range(0.05, kBig, 0.1).Tooltip("The box the shape fills, in local units (scaled by the Transform)")
     .AddVec3("offset", &Volume::offset).Range(-kBig, kBig, 0.1).Tooltip("Centre of the region, in local units")
     .AddString("activatorTag", &Volume::activatorTag).Tooltip("Who counts: a tag or name text. Blank = any body (Force)")
     .AddString("eventName", &Volume::eventName).Tooltip("Checkpoint / Kill: sent to scripts as an On Logic Signal when it fires")
     .AddEnum("killAction", &Volume::killAction, {"Respawn", "Destroy"}).Tooltip("Kill: send the body back to its checkpoint, or remove it")
     .AddFloat("killDamage", &Volume::killDamage).Range(0, kBig, 1).Tooltip("Kill: health taken before the respawn")
     .AddEnum("forceShape", &Volume::forceShape, {"Direction", "Radial"}).Tooltip("Force: one steady direction, or away from / toward the centre")
     .AddVec3("forceDirection", &Volume::forceDirection).Range(-1, 1, 0.05).Tooltip("Force (Direction): which way it pushes")
     .AddBool("forceLocal", &Volume::forceLocal).Tooltip("Force (Direction): the direction turns with the object")
     .AddFloat("forceStrength", &Volume::forceStrength).Range(-kBig, kBig, 0.5).Tooltip("Force: acceleration in m/s^2 (Radial: negative pulls in)")
     .AddColor("fogColor", &Volume::fogColor).Tooltip("Atmosphere: fog colour inside")
     .AddFloat("fogStart", &Volume::fogStart).Range(0, kBig, 0.5).Tooltip("Atmosphere: where the fog starts")
     .AddFloat("fogEnd", &Volume::fogEnd).Range(0, kBig, 0.5).Tooltip("Atmosphere: where the fog is solid")
     .AddFloat("vignette", &Volume::vignette).Range(0, 1, 0.01).Tooltip("Atmosphere: edge darkening inside")
     .AddFloat("blend", &Volume::blend).Range(0, 1, 0.01).Tooltip("Atmosphere and Reverb: how far in from the edge it takes to reach full strength")
     .AddFloat("fadeTime", &Volume::fadeTime).Range(0, 60, 0.1).Tooltip("Ambience: seconds to fade the sound in and out")
     .AddEnum("reverbPreset", &Volume::reverbPreset, {"Room", "Hall", "Cave", "Outdoor"}).Tooltip("Reverb: the kind of echo")
     .AddFloat("reverbAmount", &Volume::reverbAmount).Range(0, 1, 0.01).Tooltip("Reverb: how strong the echo is. 0 is dry");
    b.Commit();
}

// Wind (docs/gameplay/wind.md)
void RegisterWind() {
    {
        PropertyBuilder<WindZone> b("WindZone", "windzone", "Environment");
        b.AddEnum("mode", &WindZone::mode, {"Everywhere", "Direction", "Pushes outward"}).Tooltip("Everywhere = the scene's wind. Direction = wind inside a region. Pushes outward = a fan or blast")
         .AddEnum("shape", &WindZone::shape, {"Box", "Sphere", "Cylinder"}).Tooltip("The region's shape (not used by Everywhere)")
         .AddVec3("size", &WindZone::size).Range(0.05, kBig, 0.1).Tooltip("The box the region fills, in local units (the Transform's scale multiplies it)")
         .AddVec3("offset", &WindZone::offset).Range(-kBig, kBig, 0.1).Tooltip("Where the middle of the region sits, in local units")
         .AddFloat("edge", &WindZone::edge).Range(0, 1, 0.01).Tooltip("How softly the wind fades in from the edge (0 = a hard edge)")
         .AddFloat("falloff", &WindZone::falloff).Range(0, 1, 0.01).Tooltip("How much weaker the wind is near the edge than in the middle")
         .AddVec3("direction", &WindZone::direction).Range(-1, 1, 0.05).Tooltip("The way the wind blows, in local units. Turn the object to aim it")
         .AddFloat("strength", &WindZone::strength).Range(-200, 200, 0.1).Tooltip("Wind speed in metres per second (3 breeze, 10 gale). Outward: negative sucks in")
         .AddFloat("gustAmount", &WindZone::gustAmount).Range(0, 1, 0.01).Tooltip("How much the wind swells and drops. 1 = from calm to double")
         .AddFloat("gustFrequency", &WindZone::gustFrequency).Range(0, 10, 0.01).Tooltip("Gusts per second (0.2 = one every 5 seconds)")
         .AddFloat("gustSpeed", &WindZone::gustSpeed).Range(0, 200, 0.5).Tooltip("How fast a gust travels downwind. 0 = it hits everywhere at once")
         .AddFloat("turbulence", &WindZone::turbulence).Range(0, 1, 0.01).Tooltip("Random swirling, as a fraction of the strength")
         .AddFloat("turbulenceScale", &WindZone::turbulenceScale).Range(0.001, 10, 0.01).Tooltip("Smaller = bigger swirls")
         .AddInt("seed", &WindZone::seed).Range(0, 1000000, 1).Tooltip("Same number, same wind every time")
         .AddString("curveKeys", &WindZone::curveKeys).Tooltip("Strength over time as seconds:multiplier pairs, e.g. 0:0.2, 10:1.5, 20:0.2. Empty = steady")
         .AddFloat("curveLength", &WindZone::curveLength).Range(0.1, 100000, 1).Tooltip("Seconds before the strength curve repeats")
         .AddInt("priority", &WindZone::priority).Range(-1000, 1000, 1).Tooltip("Where winds overlap, the higher number is applied last")
         .AddBool("additive", &WindZone::additive).Tooltip("Add to the wind underneath instead of replacing it");
        b.Commit();
    }
    {
        PropertyBuilder<WindDrag> b("WindDrag", "winddrag", "Physics 3D");
        b.AddFloat("area", &WindDrag::area).Range(0, 1000, 0.05).Tooltip("How big it looks to the wind, in square metres")
         .AddFloat("dragCoefficient", &WindDrag::dragCoefficient).Range(0, 5, 0.05).Tooltip("0.5 = slippery, 1 = a flat box, 2 = a parachute")
         .AddFloat("strength", &WindDrag::strength).Range(0, 10, 0.05).Tooltip("A volume knob for how hard the wind pushes")
         .AddBool("includeChildren", &WindDrag::includeChildren).Tooltip("Also push every physics body below this object (a ragdoll's bones)");
        b.Commit();
    }
    {
        PropertyBuilder<WindSway> b("WindSway", "windsway", "Environment");
        b.AddEnum("weight", &WindSway::weight, {"Height", "Flag"}).Tooltip("Height: the top moves most (trees, grass). Flag: the far edge waves, the pole side stays")
         .AddFloat("amount", &WindSway::amount).Range(0, 20, 0.01).Tooltip("Metres the top moves in a strong wind (12 m/s)")
         .AddFloat("height", &WindSway::height).Range(0, 1000, 0.1).Tooltip("Metres of the mesh that bend. 0 = measure the mesh")
         .AddFloat("stiffness", &WindSway::stiffness).Range(0.5, 6, 0.05).Tooltip("1 = bends evenly, 3 = only the top bends")
         .AddFloat("flutter", &WindSway::flutter).Range(0, 1, 0.01).Tooltip("How much the leaves shiver")
         .AddFloat("flutterSpeed", &WindSway::flutterSpeed).Range(0, 20, 0.1).Tooltip("Shivers per second")
         .AddFloat("updateRate", &WindSway::updateRate).Range(1, 60, 1).Tooltip("Times a second the shape is redone (lower is lighter)")
         .AddFloat("maxDistance", &WindSway::maxDistance).Range(0, 100000, 1).Tooltip("Stops moving when the camera is further than this. 0 = always")
         .AddBool("turnToWind", &WindSway::turnToWind).Tooltip("Flag: swing round so it points downwind");
        b.Commit();
    }
    {
        PropertyBuilder<WindAmbience> b("WindAmbience", "windambience", "Audio");
        b.AddFloat("volume", &WindAmbience::volume).Range(0, 1, 0.01).Tooltip("Loudest the wind sound gets")
         .AddFloat("fullAt", &WindAmbience::fullAt).Range(0.1, 100, 0.1).Tooltip("Wind speed (m/s) at which the sound is loudest")
         .AddFloat("quietBelow", &WindAmbience::quietBelow).Range(0, 50, 0.05).Tooltip("Silent in wind slower than this (m/s)")
         .AddFloat("smoothing", &WindAmbience::smoothing).Range(0, 20, 0.1).Tooltip("Seconds it takes to follow a change");
        b.Commit();
    }
}

// Spawner
void RegisterSpawner() {
    PropertyBuilder<Spawner> b("Spawner", "spawner", "Gameplay");
    b.AddString("templateName", &Spawner::templateName).Tooltip("Object to clone (takes priority)")
     .AddAssetPath("prefabPath", &Spawner::prefabPath, "prefab").Tooltip("Or a .okayprefab file when no template is set")
     .AddFloat("interval", &Spawner::interval).Range(0, 3600, 0.05).Tooltip("Seconds between spawns")
     .AddInt("maxAlive", &Spawner::maxAlive).Range(0, kBig, 1).Tooltip("Cap on live spawns from this spawner (0 = unlimited)")
     .AddInt("totalToSpawn", &Spawner::totalToSpawn).Range(0, 1000000, 1).Tooltip("Lifetime cap (0 = endless)")
     .AddFloat("spawnRadius", &Spawner::spawnRadius).Range(0, kBig, 0.05).Tooltip("Spawns land within this radius of the spawner")
     .AddFloat("startDelay", &Spawner::startDelay).Range(0, 3600, 0.05).Tooltip("Wait before the first spawn")
     .AddBool("deactivateTemplate", &Spawner::deactivateTemplate).Tooltip("Hide the blueprint object on start")
     .AddInt("count", &Spawner::count).Range(1, 100000, 1).Tooltip("Spawns per wave")
     .AddInt("waves", &Spawner::waves).Range(0, kBig, 1).Tooltip("Waves to run (0 = endless)")
     .AddFloat("waveDelay", &Spawner::waveDelay).Range(0, 3600, 0.05).Tooltip("Pause between waves (0 = just `interval`)")
     .AddBool("autoStart", &Spawner::autoStart).Tooltip("Begin at scene start (off = spawner_start / StartWaves)")
     .AddBool("usePool", &Spawner::usePool).Tooltip("Make the copies from an ObjectPool (reused, see Scene::Despawn)");
    b.Commit();
}

// DebrisEmitter
void RegisterDebrisEmitter() {
    PropertyBuilder<DebrisEmitter> b("DebrisEmitter", "debrisemitter", "Physics 3D");
    b.AddInt("count", &DebrisEmitter::count).Range(1, 2000, 1).Tooltip("Chunks per burst")
     .AddFloat("interval", &DebrisEmitter::interval).Range(0, 3600, 0.05).Tooltip("Seconds between bursts (0 = one burst, then none)")
     .AddFloat("startDelay", &DebrisEmitter::startDelay).Range(0, 3600, 0.05).Tooltip("Seconds before the first burst")
     .AddFloat("sizeMin", &DebrisEmitter::sizeMin).Range(0.01, 100, 0.01).Tooltip("Smallest chunk edge in metres")
     .AddFloat("sizeMax", &DebrisEmitter::sizeMax).Range(0.01, 100, 0.01).Tooltip("Largest chunk edge in metres")
     .AddFloat("speed", &DebrisEmitter::speed).Range(0, 200, 0.1).Tooltip("Launch speed in metres per second")
     .AddFloat("spread", &DebrisEmitter::spread).Range(0, 5, 0.05).Tooltip("0 = straight up, larger = a wider cone")
     .AddColor("color", &DebrisEmitter::color).Tooltip("Colour of the chunks")
     .AddInt("maxActive", &DebrisEmitter::maxActive).Range(1, 5000, 1).Tooltip("Most chunks alive at once; the oldest is recycled")
     .AddFloat("lifetime", &DebrisEmitter::lifetime).Range(0.1, 3600, 0.1).Tooltip("Seconds a chunk may live at the most")
     .AddFloat("settledLife", &DebrisEmitter::settledLife).Range(0.1, 3600, 0.1).Tooltip("Seconds a chunk stays once it has landed and gone to sleep")
     .AddBool("collideWithEachOther", &DebrisEmitter::collideWithEachOther).Tooltip("Off: chunks only hit the world, which is much cheaper");
    b.Commit();
}

// ---- Input -----------------------------------------------------------------

// LocalPlayerInput
void RegisterPlayerInput() {
    PropertyBuilder<LocalPlayerInput> b("LocalPlayerInput", "playerinput", "Input");
    b.AddString("actions", &LocalPlayerInput::actions).Tooltip("Path of a .okayinput asset (empty = the default asset)")
     .AddEnum("device", &LocalPlayerInput::device, {"Any", "Keyboard", "Controller"}).Tooltip("Which device this player uses; Any switches with the last one used")
     .AddInt("controller", &LocalPlayerInput::controller).Range(0, Input::kMaxGamepads - 1, 1).Tooltip("Which controller (0 = first) when the device is Controller")
     .AddString("scheme", &LocalPlayerInput::scheme).Tooltip("Control scheme to start in (empty = the one that fits the device)")
     .AddBool("autoSwitch", &LocalPlayerInput::autoSwitch).Tooltip("With device Any: follow the device used last")
     .AddString("startMaps", &LocalPlayerInput::startMaps).Tooltip("Comma list of action maps switched on at start; the others are off (empty = as the asset says)");
    b.Commit();
}

// ---- Audio -----------------------------------------------------------------

// MusicPlayer
void RegisterMusicPlayer() {
    PropertyBuilder<MusicPlayer> b("MusicPlayer", "music", "Audio");
    b.AddBool("playOnStart", &MusicPlayer::playOnStart).Tooltip("Start playing when the scene starts")
     .AddBool("shuffle", &MusicPlayer::shuffle).Tooltip("Play the tracks in random order")
     .AddBool("loopPlaylist", &MusicPlayer::loopPlaylist).Tooltip("After the last track, start over")
     .AddFloat("crossfade", &MusicPlayer::crossfade).Range(0, 3600, 0.05).Tooltip("Seconds two tracks overlap")
     .AddFloat("volume", &MusicPlayer::volume).Range(0, 1, 0.01).Tooltip("Playback volume (0 to 1)")
     .AddBool("stream", &MusicPlayer::stream).Tooltip("Read each track from its file as it plays (small fixed memory) instead of loading it whole");
    b.Commit();
}

// ---- No-code gameplay ------------------------------------------------------

// Collectible
void RegisterCollectible() {
    PropertyBuilder<Collectible> b("Collectible", "collectible", "Gameplay");
    b.AddString("collectorTag", &Collectible::collectorTag).Tooltip("Who can collect (tag or name text); empty = anyone")
     .AddString("scoreVar", &Collectible::scoreVar).Tooltip("Variable to add to (drives the HUD)")
     .AddFloat("points", &Collectible::points).Range(-kBig, kBig, 0.1).Tooltip("Added to scoreVar per pickup")
     .AddFloat("heal", &Collectible::heal).Range(-kBig, kBig, 0.1).Tooltip("Also heal the collector this much (needs a HealthStat)")
     .AddBool("respawn", &Collectible::respawn).Tooltip("Reappear instead of vanishing for good")
     .AddFloat("respawnDelay", &Collectible::respawnDelay).Range(0, 3600, 0.05);
    b.Commit();
}

// DamageOnTouch
void RegisterDamageOnTouch() {
    PropertyBuilder<DamageOnTouch> b("DamageOnTouch", "damagetouch", "Gameplay");
    b.AddString("targetTag", &DamageOnTouch::targetTag).Tooltip("Who takes damage (tag or name text); empty = anyone")
     .AddFloat("damage", &DamageOnTouch::damage).Range(0, kBig, 0.1).Tooltip("Damage dealt per hit")
     .AddFloat("interval", &DamageOnTouch::interval).Range(0, 3600, 0.05).Tooltip("Seconds between repeat hits while overlapping (0 = every frame)")
     .AddBool("once", &DamageOnTouch::once).Tooltip("Hit only on first contact, then never again")
     .AddFloat("knockback", &DamageOnTouch::knockback).Range(-kBig, kBig, 0.1).Tooltip("Impulse away from this object (Rigidbody toucher)")
     .AddBool("destroySelf", &DamageOnTouch::destroySelf).Tooltip("Remove this object after it lands a hit (projectile)");
    b.Commit();
}

// Teleporter
void RegisterTeleporter() {
    PropertyBuilder<Teleporter> b("Teleporter", "teleporter", "Gameplay");
    b.AddString("triggerTag", &Teleporter::triggerTag).Tooltip("Who teleports (tag or name text); empty = anyone")
     .AddString("targetName", &Teleporter::targetName).Tooltip("Teleport to this object's position (empty = use destination)")
     .AddVec3("destination", &Teleporter::destination).Range(-kBig, kBig, 0.1).Tooltip("Fixed target when targetName is empty")
     .AddFloat("cooldown", &Teleporter::cooldown).Range(0, 3600, 0.05).Tooltip("Seconds a just-teleported body is ignored");
    b.Commit();
}

// JumpPad
void RegisterJumpPad() {
    PropertyBuilder<JumpPad> b("JumpPad", "jumppad", "Gameplay");
    b.AddString("triggerTag", &JumpPad::triggerTag).Tooltip("Who launches (tag or name text); empty = anyone")
     .AddFloat("force", &JumpPad::force).Range(0, kBig, 0.1).Tooltip("Launch speed (world units/s)")
     .AddBool("useObjectUp", &JumpPad::useObjectUp).Tooltip("Launch along this object's local +Y (tilt the pad to aim); off = straight up")
     .AddFloat("forwardBoost", &JumpPad::forwardBoost).Range(0, 1000, 0.01).Tooltip("Extra speed added along the body's CURRENT travel direction")
     .AddFloat("cooldown", &JumpPad::cooldown).Range(0, 3600, 0.05).Tooltip("Seconds a just-launched body is ignored (no double-fire)");
    b.Commit();
}

// TriggerZone
void RegisterTriggerZone() {
    PropertyBuilder<TriggerZone> b("TriggerZone", "triggerzone", "Gameplay");
    b.AddEnum("action", &TriggerZone::action, {"SetVar", "AddVar", "ActivateTarget", "DeactivateTarget", "Win", "Lose", "Quit"})
     .AddString("triggerTag", &TriggerZone::triggerTag).Tooltip("Who fires it (tag or name text); empty = anyone")
     .AddString("varName", &TriggerZone::varName).Tooltip("Variable for SetVar/AddVar")
     .AddFloat("amount", &TriggerZone::amount).Range(0, 1000, 0.01).Tooltip("Value to set / add")
     .AddString("targetName", &TriggerZone::targetName).Tooltip("Object to activate/deactivate")
     .AddBool("once", &TriggerZone::once).Tooltip("Fire a single time (default) or on every entry");
    b.Commit();
}

// Grid path agent, its tile prices, and a cell blocker (2D).
void RegisterGridPathAgent2D() {
    PropertyBuilder<GridPathAgent2D> b("GridPathAgent2D", "gridpath2d", "Gameplay");
    b.AddString("mapName", &GridPathAgent2D::mapName).Tooltip("Name of the tilemap to walk. Leave empty to use the first tilemap in the scene")
     .AddFloat("speed", &GridPathAgent2D::speed).Range(0, 10000, 0.1).Tooltip("How fast it walks, in world units per second")
     .AddFloat("stopDistance", &GridPathAgent2D::stopDistance).Range(0, 1000, 0.05).Tooltip("How close to the last cell counts as arrived")
     .AddBool("allowDiagonal", &GridPathAgent2D::allowDiagonal).Tooltip("Also step diagonally. A diagonal step never squeezes between two walls")
     .AddBool("smoothPath", &GridPathAgent2D::smoothPath).Tooltip("Straighten the route wherever the line of sight is clear, so it is not a staircase of cells")
     .AddBool("useCosts", &GridPathAgent2D::useCosts).Tooltip("Pay the tilemap's movement costs. Off: only empty tiles are open, and every step costs the same")
     .AddFloat("repathInterval", &GridPathAgent2D::repathInterval).Range(0, 60, 0.05).Tooltip("Seconds between fresh plans. A new obstacle on the route plans again at once");
    b.Commit();
}
void RegisterGridCostLayer() {
    PropertyBuilder<GridCostLayer> b("GridCostLayer", "gridcost2d", "Gameplay");
    b.AddInt("roadTile", &GridCostLayer::roadTile).Range(0, 4095, 1).Tooltip("Tile number that is a road")
     .AddFloat("roadCost", &GridCostLayer::roadCost).Range(0, 1000, 0.05).Tooltip("How hard a road step is. Lower is cheaper. 0 blocks the tile")
     .AddInt("mudTile", &GridCostLayer::mudTile).Range(0, 4095, 1).Tooltip("Tile number that is mud")
     .AddFloat("mudCost", &GridCostLayer::mudCost).Range(0, 1000, 0.05).Tooltip("How hard a mud step is. Higher is slower. 0 blocks the tile")
     .Custom("extraTiles", PropertyType::String,
             [](const GridCostLayer& c) { return PropertyValue::MakeString(c.ExtraTiles()); },
             [](GridCostLayer& c, const PropertyValue& v) { c.SetExtraTiles(v.AsString()); return true; })
        .Hidden().Tooltip("Other tile prices, written as id:cost,id:cost")
     .Custom("cellText", PropertyType::String,
             [](const GridCostLayer& c) { return PropertyValue::MakeString(c.CellText()); },
             [](GridCostLayer& c, const PropertyValue& v) { c.SetCellText(v.AsString()); return true; })
        .Hidden().Tooltip("Per-cell prices, written as x,y,cost;x,y,cost");
    b.Commit();
}
void RegisterGridObstacle2D() {
    PropertyBuilder<GridObstacle2D> b("GridObstacle2D", "gridblock2d", "Gameplay");
    b.AddString("mapName", &GridObstacle2D::mapName).Tooltip("Name of the tilemap these cells belong to. Leave empty for the first tilemap")
     .AddInt("cellsWide", &GridObstacle2D::cellsWide).Range(1, 256, 1).Tooltip("How many cells across this blocks")
     .AddInt("cellsTall", &GridObstacle2D::cellsTall).Range(1, 256, 1).Tooltip("How many cells down this blocks")
     .AddBool("blocks", &GridObstacle2D::blocks).Tooltip("On: these cells are walls. An agent already walking through them plans a new route");
    b.Commit();
}

// FollowTarget2D
void RegisterFollowTarget2D() {
    PropertyBuilder<FollowTarget2D> b("FollowTarget2D", "follow2d", "Gameplay");
    b.AddString("target", &FollowTarget2D::target).Tooltip("Name of the object to follow")
     .AddFloat("speed", &FollowTarget2D::speed).Range(0, 10000, 0.1)
     .AddFloat("stopDistance", &FollowTarget2D::stopDistance).Range(0, kBig, 0.05).Tooltip("Keep this far from the target (0 = touch)");
    b.Commit();
}

// Destructible
void RegisterDestructible() {
    PropertyBuilder<Destructible> b("Destructible", "destructible", "Gameplay");
    b.AddString("blockTag", &Destructible::blockTag).Tooltip("Only objects with this tag fracture/collapse")
     .AddFloat("voxelSize", &Destructible::voxelSize).Range(0.01, kBig, 0.05).Tooltip("Grid cell size (matches BlockBuilder.blockSize)")
     .AddInt("fractureChunks", &Destructible::fractureChunks).Range(1, 8, 1).Tooltip("Debris cubes per axis (2 => 8 shards, 3 => 27)")
     .AddFloat("debrisLifetime", &Destructible::debrisLifetime).Range(0, 3600, 0.05).Tooltip("Seconds before a shard despawns")
     .AddFloat("explosionForce", &Destructible::explosionForce).Range(0, kBig, 0.1).Tooltip("Outward speed imparted to shards")
     .AddFloat("upwardBias", &Destructible::upwardBias).Range(-kBig, kBig, 0.1).Tooltip("Extra \"pop\" up so debris arcs, not just sprays out")
     .AddFloat("debrisGravityScale", &Destructible::debrisGravityScale).Range(0, 1000, 0.01).Tooltip("Gravity multiplier on shards and collapsing blocks")
     .AddFloat("debrisDrag", &Destructible::debrisDrag).Range(0, kBig, 0.1).Tooltip("Air drag on shards (settles them)")
     .AddBool("collapseEnabled", &Destructible::collapseEnabled).Tooltip("Run structural-support collapse after each break")
     .AddFloat("anchorY", &Destructible::anchorY).Range(-kBig, kBig, 0.1).Tooltip("Blocks centred at/below this Y are ground-anchored")
     .AddInt("maxDebris", &Destructible::maxDebris).Range(0, kBig, 1).Tooltip("Safety cap on live shards (skip fracturing past it)")
     .AddInt("breakButton", &Destructible::breakButton).Range(-1, 4, 1).Tooltip("Mouse button to fire (0=left,1=right,2=middle)")
     .AddFloat("breakRadius", &Destructible::breakRadius).Range(0, kBig, 0.05).Tooltip("Blocks within this radius of the hit shatter")
     .AddFloat("reach", &Destructible::reach).Range(0, kBig, 0.05).Tooltip("Max ray distance for the gun");
    b.Commit();
}

// Draggable
void RegisterDraggable() {
    PropertyBuilder<Draggable> b("Draggable", "draggable", "Gameplay");
    b.AddBool("returnToStart", &Draggable::returnToStart).Tooltip("Snap back if not dropped on a target")
     .AddBool("anyTarget", &Draggable::anyTarget).Tooltip("Any sprite is a target (not just DropZones)")
     .AddBool("snapToZone", &Draggable::snapToZone).Tooltip("Center the item on the zone it lands on")
     .AddEnum("axis", &Draggable::axis, {"Both", "Horizontal", "Vertical"})
     .AddFloat("dragThreshold", &Draggable::dragThreshold).Range(0, 3600, 0.05).Tooltip("World units the pointer must move before a drag begins")
     .AddBool("bringToFront", &Draggable::bringToFront).Tooltip("Raise sortOrder while dragging so the item draws above the rest")
     .AddFloat("gridX", &Draggable::gridX).Range(-kBig, kBig, 0.1)
     .AddFloat("gridY", &Draggable::gridY).Range(-kBig, kBig, 0.1)
     .AddFloat("dragScale", &Draggable::dragScale).Range(0, 1000, 0.01).Tooltip("Multiply the sprite's scale while dragging for a \"lifted\" look (1 = off)");
    b.Commit();
}

// DropZone
void RegisterDropZone() {
    PropertyBuilder<DropZone> b("DropZone", "dropzone", "Gameplay");
    b.AddString("acceptTag", &DropZone::acceptTag);
    b.Commit();
}

// Flashlight
void RegisterFlashlight() {
    PropertyBuilder<Flashlight> b("Flashlight", "flashlight", "Gameplay");
    b.AddKey("toggleKey", &Flashlight::toggleKey).Tooltip("Press to toggle (0 = no key; still starts in `on`)")
     .AddBool("on", &Flashlight::on).Tooltip("Current state")
     .AddFloat("range", &Flashlight::range).Range(0, kBig, 0.05).Tooltip("How far the beam reaches (world units)")
     .AddFloat("angle", &Flashlight::angle).Range(1, 179, 1).Tooltip("Cone width (full angle, degrees)")
     .AddFloat("intensity", &Flashlight::intensity).Range(0, 1000, 0.05).Tooltip("Brightness")
     .AddColor("color", &Flashlight::color).Range(0, 1, 0.01).Tooltip("Warm torch white");
    b.Commit();
}

// ---- Physics joints and environment ----------------------------------------

// Joint2D
void RegisterJoint2D() {
    PropertyBuilder<Joint2D> b("Joint2D", "joint2d", "Physics 2D");
    b.AddEnum("mode", &Joint2D::mode, {"Distance", "Spring", "Pin", "Hinge"}).Tooltip("Movement style")
     .AddString("connectedBody", &Joint2D::connectedBody).Tooltip("Name of the other body (empty = world anchor)")
     .AddVec2("anchor", &Joint2D::anchor).Range(-kBig, kBig, 0.1).Tooltip("World anchor point when there's no connected body")
     .AddFloat("distance", &Joint2D::distance).Range(0, kBig, 0.05).Tooltip("Rest length (Distance / Spring)")
     .AddBool("autoConfigure", &Joint2D::autoConfigure).Tooltip("Set `distance`/offset from the start separation")
     .AddFloat("spring", &Joint2D::spring).Range(0, kBig, 0.1).Tooltip("Spring stiffness")
     .AddFloat("damper", &Joint2D::damper).Range(0, 1000, 0.1).Tooltip("Spring damping")
     .AddBool("breakable", &Joint2D::breakable).Tooltip("Snap the joint if stretched past breakForce")
     .AddFloat("breakForce", &Joint2D::breakForce).Range(0, kBig, 0.1).Tooltip("Stretch (length error) at which it breaks")
     .Section("Hinge")
     .AddBool("useMotor", &Joint2D::useMotor).Tooltip("Drive the spin toward `motorSpeed`")
     .AddFloat("motorSpeed", &Joint2D::motorSpeed).Range(-10000, 10000, 0.1).Tooltip("Target angular speed (deg/s)")
     .AddFloat("maxMotorTorque", &Joint2D::maxMotorTorque).Range(0, kBig, 0.1).Tooltip("Torque the motor can apply to reach it")
     .AddBool("useLimits", &Joint2D::useLimits).Tooltip("Clamp the hinge angle to [minAngle, maxAngle]")
     .AddFloat("minAngle", &Joint2D::minAngle).Range(-360, 360, 1).Tooltip("Lower limit (deg, relative to the start angle)")
     .AddFloat("maxAngle", &Joint2D::maxAngle).Range(-360, 360, 1).Tooltip("Upper limit (deg, relative to the start angle)");
    b.Commit();
}

// Joint3D
void RegisterJoint3D() {
    PropertyBuilder<Joint3D> b("Joint3D", "joint3d", "Physics 3D");
    b.AddEnum("mode", &Joint3D::mode, {"Distance", "Spring", "Pin", "Hinge", "Slider", "Ball", "ConeTwist"}).Tooltip("Movement style")
     .AddString("connectedBody", &Joint3D::connectedBody).Tooltip("Name of the other body (empty = world anchor)")
     .AddString("connectedGuid", &Joint3D::connectedGuid).Tooltip("Saved id of the body ConnectTo linked. Empty = use the name")
     .AddVec3("anchor", &Joint3D::anchor).Range(-kBig, kBig, 0.1).Tooltip("World anchor point when there's no connected body")
     .AddFloat("distance", &Joint3D::distance).Range(0, kBig, 0.05).Tooltip("Rest length (Distance / Spring)")
     .AddBool("autoConfigure", &Joint3D::autoConfigure).Tooltip("Set `distance`/offset from the start separation")
     .AddFloat("spring", &Joint3D::spring).Range(0, kBig, 0.1).Tooltip("Spring stiffness")
     .AddFloat("damper", &Joint3D::damper).Range(0, 1000, 0.1).Tooltip("Spring damping")
     .AddBool("breakable", &Joint3D::breakable).Tooltip("Snap the joint if stretched past breakForce")
     .AddFloat("breakForce", &Joint3D::breakForce).Range(0, kBig, 0.1).Tooltip("Stretch (length error) at which it breaks")
     .Section("Hinge")
     .AddVec3("axis", &Joint3D::axis).Range(-kBig, kBig, 0.1).Tooltip("World hinge axis the body may spin about")
     .AddBool("useMotor", &Joint3D::useMotor).Tooltip("Drive the spin about the axis toward motorSpeed")
     .AddFloat("motorSpeed", &Joint3D::motorSpeed).Range(-10000, 10000, 0.1).Tooltip("Target angular speed about the axis (deg/s)")
     .AddFloat("maxMotorTorque", &Joint3D::maxMotorTorque).Range(0, kBig, 0.1).Tooltip("Torque the motor can apply to reach it")
     .AddBool("useLimits", &Joint3D::useLimits).Tooltip("Clamp the hinge angle to [minAngle, maxAngle]")
     .AddFloat("minAngle", &Joint3D::minAngle).Range(-360, 360, 1).Tooltip("Lower limit (deg, relative to the start angle)")
     .AddFloat("maxAngle", &Joint3D::maxAngle).Range(-360, 360, 1).Tooltip("Upper limit (deg, relative to the start angle)")
     .Section("Ball / Cone twist")
     .AddFloat("swingLimit1", &Joint3D::swingLimit1).Range(0, 180, 1).Tooltip("Cone: swing allowed about the first axis across the twist axis (deg)")
     .AddFloat("swingLimit2", &Joint3D::swingLimit2).Range(0, 180, 1).Tooltip("Cone: swing allowed about the second axis (deg)")
     .AddBool("useDrive", &Joint3D::useDrive).Tooltip("Pull toward driveTarget like a damped spring (a powered joint)")
     .AddVec3("driveTarget", &Joint3D::driveTarget).Range(-360, 360, 1).Tooltip("Target turn from the start pose (Euler degrees)")
     .AddFloat("driveStiffness", &Joint3D::driveStiffness).Range(0, kBig, 1).Tooltip("N*m per radian (used when the frequency is 0)")
     .AddFloat("driveDamping", &Joint3D::driveDamping).Range(0, kBig, 0.1).Tooltip("N*m per radian per second")
     .AddFloat("driveFrequency", &Joint3D::driveFrequency).Range(0, 60, 0.1).Tooltip("Hz; stiffness from the limb's inertia")
     .AddFloat("driveDampingRatio", &Joint3D::driveDampingRatio).Range(0, 10, 0.05).Tooltip("1 = critically damped")
     .AddFloat("driveMaxTorque", &Joint3D::driveMaxTorque).Range(0, kBig, 1).Tooltip("Most torque the drive may use (N*m)");
    b.Commit();
}

// Water
void RegisterWater() {
    PropertyBuilder<Water> b("Water", "water", "Environment");
    b.AddFloat("size", &Water::size).Range(0, kBig, 0.05).Tooltip("Plane edge length (world units), centred on the object")
     .AddInt("resolution", &Water::resolution).Range(2, 256, 1).Tooltip("Grid subdivisions per side (more = smoother waves)")
     .AddFloat("waveHeight", &Water::waveHeight).Range(0, kBig, 0.05).Tooltip("Crest-to-trough amplitude")
     .AddFloat("waveLength", &Water::waveLength).Range(0.01, kBig, 0.05).Tooltip("Distance between crests (world units)")
     .AddFloat("waveSpeed", &Water::waveSpeed).Range(0, 10000, 0.1).Tooltip("How fast the waves travel")
     .Custom("color", PropertyType::Color,
             [](const Water& w) { return PropertyValue::MakeColor(Color{w.color.r, w.color.g, w.color.b, 1.0f}); },
             // the file keeps the red, green and blue; the alpha of `color` always follows `opacity`
             [](Water& w, const PropertyValue& v) { const Color c = v.AsColor(); w.color = Color{c.r, c.g, c.b, w.opacity}; return true; })
        .Range(0, 1, 0.01).Tooltip("Tint (red, green, blue). The transparency is the separate opacity property")
     .AddFloat("opacity", &Water::opacity).Range(0, 1, 0.01).Tooltip("0 clear .. 1 opaque (GPU renderers blend by this)")
     .AddFloat("reflectivity", &Water::reflectivity).Range(0, 1, 0.01).Tooltip("How much sky reflects in the surface")
     .AddFloat("specular", &Water::specular).Range(0, 100, 0.05).Tooltip("Sun-glint strength")
     .AddFloat("shininess", &Water::shininess).Range(1, 1024, 1).Tooltip("Glint tightness")
     .AddVec2("flow", &Water::flow).Range(-kBig, kBig, 0.1).Tooltip("Surface UV scroll (a current)")
     .AddAssetPath("texture", &Water::texture, "image").Tooltip("Optional water/normal-ripple texture")
     .AddFloat("depth", &Water::depth).Range(0, kBig, 0.1)
     .AddFloat("fluidDensity", &Water::fluidDensity).Range(0, kBig, 0.1)
     .AddFloat("linearDrag", &Water::linearDrag).Range(0, kBig, 0.1).Tooltip("How fast a submerged prop's velocity fades (1/s, scaled by how much of it is under)")
     .AddEnum("style", &Water::style, {"Classic", "Ocean", "Calm lake", "Ocean spectrum"}).Tooltip("Classic = the original rolling sines. Ocean = travelling waves with sharp crests that boats and floating things follow exactly. Calm lake = the same, low and gentle. Ocean spectrum = thousands of waves from the wind (a JONSWAP or Phillips spectrum, summed by an FFT)")
     .AddFloat("waveDirection", &Water::waveDirection).Range(-360, 360, 1).Tooltip("Which way the main swell runs, in degrees (Ocean and Calm lake)")
     .AddFloat("waveSteepness", &Water::waveSteepness).Range(0, 1, 0.01).Tooltip("0 = round smooth waves, 1 = sharp crests (Ocean)")
     .AddInt("waveCount", &Water::waveCount).Range(1, 8, 1).Tooltip("How many waves are added together (Ocean)")
     .AddInt("waveSeed", &Water::waveSeed).Range(0, 1000000, 1).Tooltip("The same number always makes the same sea")
     .AddVec2("current", &Water::current).Range(-kBig, kBig, 0.1).Tooltip("A steady stream in the water, metres per second along X and Z")
     .AddEnum("spectrumKind", &Water::spectrumKind, {"Phillips", "JONSWAP"}).Tooltip("Ocean spectrum: which formula turns the wind into waves. JONSWAP is a sea still growing with the distance the wind has blown")
     .AddFloat("windSpeed", &Water::windSpeed).Range(0.5, 60, 0.1).Tooltip("Ocean spectrum: wind speed in metres per second (it makes the waves). Direction is the way it blows")
     .AddFloat("fetch", &Water::fetch).Range(0.1, 10000, 1).Tooltip("Ocean spectrum: km of open water the wind has blown over (JONSWAP)")
     .AddFloat("patchSize", &Water::patchSize).Range(4, 4000, 1).Tooltip("Ocean spectrum: metres before the big swell repeats")
     .AddFloat("choppiness", &Water::choppiness).Range(0, 3, 0.01).Tooltip("Ocean spectrum: 0 round waves, 1 sharp crests, above 1 they fold over")
     .AddFloat("spectrumScale", &Water::spectrumScale).Range(0, 20, 0.01).Tooltip("Ocean spectrum: multiplies the wave heights the wind gives")
     .AddInt("seaState", &Water::seaState).Range(0, 4, 1).Tooltip("0 your own waves, 1 Calm, 2 Light, 3 Rough, 4 Storm (the Inspector slider sets the wave numbers)")
     .AddBool("realisticLook", &Water::realisticLook).Tooltip("Depth colour, foam, glow in the crests and ripples")
     .AddColor("shallowColor", &Water::shallowColor).Tooltip("Colour of shallow water")
     .AddColor("deepColor", &Water::deepColor).Tooltip("Colour of deep water")
     .AddFloat("clarity", &Water::clarity).Range(0.05, 200, 0.1).Tooltip("How many metres of depth before the water looks deep. Small = murky")
     .AddFloat("assumedDepth", &Water::assumedDepth).Range(0, 10000, 0.5).Tooltip("Depth used where there is no Terrain under the water and Depth is 0")
     .AddFloat("foamAmount", &Water::foamAmount).Range(0, 1, 0.01).Tooltip("White caps on the crests and steep waves")
     .AddFloat("shoreFoamWidth", &Water::shoreFoamWidth).Range(0, 50, 0.05).Tooltip("Metres of foam where the water meets the ground. 0 = none")
     .AddColor("foamColor", &Water::foamColor).Tooltip("Colour of the foam")
     .AddFloat("scatter", &Water::scatter).Range(0, 1, 0.01).Tooltip("Green-blue glow in the crests when the sun is behind them")
     .AddFloat("ripples", &Water::ripples).Range(0, 1, 0.01).Tooltip("Small ripples that never stop, even on a calm lake")
     .AddFloat("rippleSize", &Water::rippleSize).Range(0.05, 20, 0.05).Tooltip("Size of the small ripples. 1 is normal")
     .AddBool("lod", &Water::lod).Tooltip("Rings of squares: fine near the camera, coarse far away. Detail is the cells per ring side")
     .AddInt("lodRings", &Water::lodRings).Range(1, 8, 1).Tooltip("How many rings. Each is twice as coarse as the one inside it")
     .AddBool("infinite", &Water::infinite).Tooltip("With rings: the sea follows the camera and has no edge")
     .AddBool("interactive", &Water::interactive).Tooltip("Things that fall in or move through the water make rings and splashes")
     .AddBool("underwaterEffect", &Water::underwaterEffect).Tooltip("Blue-green fog when the camera is under the surface")
     .AddBool("bubbles", &Water::bubbles).Tooltip("Bubbles rise around the camera under the surface")
     .AddFloat("foamThreshold", &Water::foamThreshold).Range(-2, 2, 0.01).Tooltip("Crest foam where the surface bunches up more than this (its Jacobian below it; 1 = flat water)")
     .AddFloat("causticStrength", &Water::causticStrength).Range(0, 4, 0.01).Tooltip("Bright moving light patterns on the bottom (caustics). 0 = none")
     .AddFloat("causticDepth", &Water::causticDepth).Range(0.05, 200, 0.05).Tooltip("Metres below the surface where the caustics are sharpest")
     .AddFloat("refractionStrength", &Water::refractionStrength).Range(0, 2, 0.01).Tooltip("How far the surface bends what is under it. 1 = real water");
    b.Commit();
}

// Buoyancy
void RegisterBuoyancy() {
    PropertyBuilder<Buoyancy> b("Buoyancy", "buoyancy", "Physics 3D");
    b.AddInt("gridX", &Buoyancy::gridX).Range(1, 16, 1).Tooltip("Automatic float points across the width of the hull")
     .AddInt("gridZ", &Buoyancy::gridZ).Range(1, 16, 1).Tooltip("Automatic float points along the length of the hull")
     .AddFloat("volume", &Buoyancy::volume).Range(0, kBig, 0.1).Tooltip("Cubic metres of water the whole hull pushes aside. 0 = work it out from the collider")
     .AddFloat("fullness", &Buoyancy::fullness).Range(0, 1, 0.01).Tooltip("How much of the collider box the hull really fills (1 = solid block, 0.5 = a hollow boat)")
     .AddFloat("hullHeight", &Buoyancy::hullHeight).Range(0, kBig, 0.05).Tooltip("Height of the part that goes under as the hull sinks. 0 = the collider height")
     .AddFloat("density", &Buoyancy::density).Range(0, kBig, 0.05).Tooltip("Water density to use. 0 = the Water's own")
     .AddFloat("dragForward", &Buoyancy::dragForward).Range(0, kBig, 0.01).Tooltip("Slows the hull along its nose, per second")
     .AddFloat("dragForward2", &Buoyancy::dragForward2).Range(0, kBig, 0.01).Tooltip("Extra slowing that grows with speed, along the nose")
     .AddFloat("dragSide", &Buoyancy::dragSide).Range(0, kBig, 0.01).Tooltip("Slows sideways sliding, per second (the keel)")
     .AddFloat("dragSide2", &Buoyancy::dragSide2).Range(0, kBig, 0.01).Tooltip("Extra slowing that grows with speed, sideways")
     .AddFloat("dragUp", &Buoyancy::dragUp).Range(0, kBig, 0.01).Tooltip("Slows bobbing up and down, per second")
     .AddFloat("dragUp2", &Buoyancy::dragUp2).Range(0, kBig, 0.01).Tooltip("Extra slowing that grows with speed, up and down")
     .AddFloat("angularDamping", &Buoyancy::angularDamping).Range(0, kBig, 0.05).Tooltip("Slows spinning while in the water")
     .AddFloat("maxPushAcceleration", &Buoyancy::maxPushAcceleration).Range(1, kBig, 1).Tooltip("The water never pushes harder than this (m/s^2): keeps very light things calm")
     .AddBool("letTilt", &Buoyancy::letTilt).Tooltip("Let the body lean and roll on the waves (switches off Freeze Rotation when Play starts)")
     .AddBool("splashEffect", &Buoyancy::splashEffect).Tooltip("Throw spray where the hull hits the water")
     .AddFloat("splashMinSpeed", &Buoyancy::splashMinSpeed).Range(0, kBig, 0.1).Tooltip("Slower than this (m/s) makes no splash")
     .Custom("points", PropertyType::String,
             [](const Buoyancy& c) { return PropertyValue::MakeString(c.PointsText()); },
             [](Buoyancy& c, const PropertyValue& v) { c.SetPointsText(v.AsString()); return true; })
        .Tooltip("Your own float points as x,y,z;x,y,z in the object's own space. Empty = an automatic grid across the collider");
    b.Commit();
}

// BoatController
void RegisterBoatController() {
    PropertyBuilder<BoatController> b("BoatController", "boat", "Vehicles");
    b.AddBool("isPlayer", &BoatController::isPlayer).Tooltip("Drive it with the keyboard or stick (W/S throttle, A/D steer, Space brake). Off: only code moves it")
     .AddFloat("maxSpeed", &BoatController::maxSpeed).Range(0, 1000, 0.1).Tooltip("Top speed forward, metres per second")
     .AddFloat("reverseSpeed", &BoatController::reverseSpeed).Range(0, 1000, 0.1).Tooltip("Top speed backwards")
     .AddFloat("enginePower", &BoatController::enginePower).Range(0, kBig, 0.1).Tooltip("How hard the engine pushes from a standstill (m/s^2)")
     .AddFloat("brakePower", &BoatController::brakePower).Range(0, kBig, 0.1).Tooltip("Extra slowing when braking (Space) or pulling back while going forward")
     .AddFloat("turnRate", &BoatController::turnRate).Range(0, 720, 1).Tooltip("How fast it turns at full rudder, degrees per second")
     .AddFloat("steerResponse", &BoatController::steerResponse).Range(0, 100, 0.1).Tooltip("How quickly it swings into a turn")
     .AddBool("wake", &BoatController::wake).Tooltip("A foam trail behind the stern")
     .AddBool("bowSplash", &BoatController::bowSplash).Tooltip("Spray at the bow when going fast")
     .AddBool("engineSound", &BoatController::engineSound).Tooltip("Tune an Audio Source on the same object to the engine speed")
     .AddBool("followCamera", &BoatController::followCamera).Tooltip("Chase the main camera behind the boat")
     .AddFloat("camDistance", &BoatController::camDistance).Range(0, kBig, 0.05).Tooltip("Distance of the chase camera behind the boat")
     .AddFloat("camHeight", &BoatController::camHeight).Range(0, kBig, 0.05).Tooltip("Height of the chase camera above the boat")
     .AddFloat("camLerp", &BoatController::camLerp).Range(0, 1000, 0.1).Tooltip("How fast the chase camera follows");
    b.Commit();
}

// ---- Navigation ------------------------------------------------------------

// NavMeshAgent
void RegisterNavMeshAgent() {
    PropertyBuilder<NavMeshAgent> b("NavMeshAgent", "navagent", "Navigation");
    b.AddFloat("radius", &NavMeshAgent::radius).Range(0, kBig, 0.05).Tooltip("Body radius for local avoidance")
     .AddFloat("height", &NavMeshAgent::height).Range(0, kBig, 0.05).Tooltip("Body height (informational; the bake sets the clearance)")
     .AddFloat("speed", &NavMeshAgent::speed).Range(0, 10000, 0.1).Tooltip("Top speed, units per second")
     .AddFloat("acceleration", &NavMeshAgent::acceleration).Range(0, kBig, 1).Tooltip("How quickly the velocity eases to the target (per sec; <= 0 = instant)")
     .AddFloat("angularSpeed", &NavMeshAgent::angularSpeed).Range(0, 36000, 1).Tooltip("Turn rate toward travel, degrees per second (<= 0 = snap)")
     .AddFloat("stoppingDistance", &NavMeshAgent::stoppingDistance).Range(0, kBig, 0.05).Tooltip("Done when this close to the destination")
     .AddBool("autoRepath", &NavMeshAgent::autoRepath).Tooltip("Replan every `repathInterval` while moving")
     .AddFloat("repathInterval", &NavMeshAgent::repathInterval).Range(0, 3600, 0.05).Tooltip("Seconds between path re-plans")
     .AddInt("avoidancePriority", &NavMeshAgent::avoidancePriority).Range(0, 99, 1).Tooltip("0 = others get out of its way .. 99 = it yields to everyone")
     .AddFloat("avoidanceRange", &NavMeshAgent::avoidanceRange).Range(0, kBig, 0.05).Tooltip("How far it looks for agents and obstacles to avoid (0 = off)")
     .AddBool("autoBraking", &NavMeshAgent::autoBraking).Tooltip("Slow down over the last stretch instead of stopping dead")
     .AddBool("faceMovement", &NavMeshAgent::faceMovement).Tooltip("Turn to face the direction of travel")
     .AddBool("driveAnimation", &NavMeshAgent::driveAnimation).Tooltip("Drive a sibling Character's idle / walk / run")
     .AddFloat("baseOffset", &NavMeshAgent::baseOffset).Range(-kBig, kBig, 0.05).Tooltip("The object's origin above its feet (a cube's centre: half its height)")
     .AddInt("areaMask", &NavMeshAgent::areaMask).Tooltip("Areas this agent may enter (bit n = area n). Default: all but Not Walkable");
    b.Commit();
}

// NavMeshModifier
void RegisterNavMeshModifier() {
    PropertyBuilder<NavMeshModifier> b("NavMeshModifier", "navmod", "Navigation");
    b.AddInt("area", &NavMeshModifier::area).Range(0, kNavAreaCount - 1, 1).Tooltip("Navigation area (0 Walkable, 1 Not Walkable, 2 Water, 3 Road, 4..31 custom) the colliders on this object bake as")
     .AddBool("applyToChildren", &NavMeshModifier::applyToChildren).Tooltip("Also colliders on child objects that have no modifier of their own");
    b.Commit();
}

// NavMeshLink
void RegisterNavMeshLink() {
    PropertyBuilder<NavMeshLink> b("NavMeshLink", "navlink", "Navigation");
    b.AddEnum("type", &NavMeshLink::type, {"Jump", "Drop", "Ladder"}).Tooltip("How an agent crosses: an arc, a fall, or a straight climb")
     .AddVec3("startPoint", &NavMeshLink::startPoint).Range(-kBig, kBig, 0.1).Tooltip("Where the crossing starts, in local space (must be on the baked mesh)")
     .AddVec3("endPoint", &NavMeshLink::endPoint).Range(-kBig, kBig, 0.1).Tooltip("Where the crossing ends, in local space (must be on the baked mesh)")
     .AddBool("bidirectional", &NavMeshLink::bidirectional).Tooltip("Off: only from the start point to the end point")
     .AddFloat("cost", &NavMeshLink::cost).Range(0, kBig, 0.1).Tooltip("Multiplier on the crossing distance in the path search")
     .AddInt("area", &NavMeshLink::area).Range(0, kNavAreaCount - 1, 1).Tooltip("Navigation area, checked against each agent's area mask")
     .AddFloat("speed", &NavMeshLink::speed).Range(0, kBig, 0.1).Tooltip("Crossing speed in units per second (0 = the agent's own speed)")
     .AddFloat("arcHeight", &NavMeshLink::arcHeight).Range(0, kBig, 0.1).Tooltip("Jump: how high the arc peaks");
    b.Commit();
}

// NavMeshObstacle
void RegisterNavMeshObstacle() {
    PropertyBuilder<NavMeshObstacle> b("NavMeshObstacle", "navobstacle", "Navigation");
    b.AddEnum("shape", &NavMeshObstacle::shape, {"Box", "Capsule"}).Tooltip("The solid agents go around: a box, or an upright capsule")
     .AddVec3("size", &NavMeshObstacle::size).Range(-kBig, kBig, 0.1).Tooltip("Box: the box, in local units (scaled by the Transform)")
     .AddVec3("center", &NavMeshObstacle::center).Range(-kBig, kBig, 0.1).Tooltip("Offset from the Transform, in local units")
     .AddFloat("capsuleRadius", &NavMeshObstacle::capsuleRadius).Range(0, kBig, 0.05).Tooltip("Capsule: radius, in local units (scaled by the Transform's X and Z)")
     .AddFloat("capsuleHeight", &NavMeshObstacle::capsuleHeight).Range(0, kBig, 0.1).Tooltip("Capsule: total height including both caps, in local units (scaled by the Transform's Y)")
     .AddBool("carve", &NavMeshObstacle::carve).Tooltip("Cut a hole in the navigation mesh so the path search goes around it (agents otherwise only dodge it locally)")
     .AddBool("carveOnlyWhenStationary", &NavMeshObstacle::carveOnlyWhenStationary).Tooltip("Carve only once it has stopped moving; a moving obstacle is only dodged locally")
     .AddFloat("timeToStationary", &NavMeshObstacle::timeToStationary).Range(0, 60, 0.1).Tooltip("Seconds without moving before it counts as stationary and carves")
     .AddFloat("moveThreshold", &NavMeshObstacle::moveThreshold).Range(0, kBig, 0.05).Tooltip("Not stationary-only: carve again after it has moved this far");
    b.Commit();
}

// NavMeshSurface
void RegisterNavMeshSurface() {
    PropertyBuilder<NavMeshSurface> b("NavMeshSurface", "navsurface", "Navigation");
    b.AddAssetPath("navPath", &NavMeshSurface::navPath, "file").Tooltip("The .okaynav file (written by Bake). Absolute, or relative to the scene file / project")
     .AddBool("autoBounds", &NavMeshSurface::autoBounds).Tooltip("Bake the union of the static geometry (padded), or the box below")
     .AddVec3("boundsCenter", &NavMeshSurface::boundsCenter).Range(-kBig, kBig, 0.1).Tooltip("Centre of the bake box")
     .AddVec3("boundsSize", &NavMeshSurface::boundsSize).Range(0, kBig, 0.1).Tooltip("Size of the bake box")
     .AddBool("includeDynamic", &NavMeshSurface::includeDynamic).Tooltip("Also bake bodies with a dynamic Rigidbody3D (off: only static / kinematic ones)")
     .AddInt("layerMask", &NavMeshSurface::layerMask).Tooltip("Collider layers that take part (bit n = layer n)")
     .AddBool("bakeBeforePlay", &NavMeshSurface::bakeBeforePlay).Tooltip("Editor: bake again every time Play starts");
    b.Section("Bake settings")
     .AddFloat("agentRadius", &NavMeshSurface::settings, &NavMeshBuildSettings::agentRadius).Range(0, 1000, 0.05).Tooltip("The walkable area is shrunk by this much from every wall and ledge")
     .AddFloat("agentHeight", &NavMeshSurface::settings, &NavMeshBuildSettings::agentHeight).Range(0.1, 1000, 0.05).Tooltip("Head room a floor needs to count as walkable")
     .AddFloat("maxSlope", &NavMeshSurface::settings, &NavMeshBuildSettings::maxSlope).Range(0, 89, 1).Tooltip("Steepest walkable surface, in degrees")
     .AddFloat("maxStep", &NavMeshSurface::settings, &NavMeshBuildSettings::maxStep).Range(0, 1000, 0.05).Tooltip("Tallest step or ledge an agent walks over")
     .AddFloat("cellSize", &NavMeshSurface::settings, &NavMeshBuildSettings::cellSize).Range(0.05, 100, 0.01).Tooltip("Horizontal resolution of the bake (smaller = more detail, slower)")
     .AddFloat("cellHeight", &NavMeshSurface::settings, &NavMeshBuildSettings::cellHeight).Range(0.01, 100, 0.01).Tooltip("Height tolerance: how far a polygon may bend before it is split");
    b.Commit();
}

// ---- Networking ------------------------------------------------------------

// NetworkObject
void RegisterNetworkObject() {
    PropertyBuilder<NetworkObject> b("NetworkObject", "netobject", "Networking");
    b.Custom("netId", PropertyType::String,
             [](const NetworkObject& n) { return PropertyValue::MakeString(n.netId); },
             [](NetworkObject& n, const PropertyValue& v) {
                 if (v.AsString().find('/') != std::string::npos) return false;   // the first '/' splits an id from an RPC name
                 n.netId = v.AsString();
                 return true;
             })
        .Tooltip("Shared id; blank = the object's name. It may not contain '/'")
     .AddEnum("authority", &NetworkObject::authority, {"Host", "Mine", "Manual"}).Tooltip("Who may drive this object: the host, the owner, or set by hand")
     .AddBool("owned", &NetworkObject::owned).Tooltip("Used when authority == Manual");
    b.Commit();
}

// NetworkSync
void RegisterNetworkSync() {
    PropertyBuilder<NetworkSync> b("NetworkSync", "netsync", "Networking");
    b.AddString("netId", &NetworkSync::netId).Tooltip("Shared id (blank = object name)")
     .AddEnum("authority", &NetworkSync::authority, {"Host", "Mine", "Manual"}).Tooltip("Who broadcasts this object")
     .AddBool("owned", &NetworkSync::owned).Tooltip("Used when authority == Manual")
     .AddBool("syncAnimation", &NetworkSync::syncAnimation).Tooltip("If a Character is found, replicate its anim + punches")
     .AddBool("clientClaimable", &NetworkSync::clientClaimable).Tooltip("A client may take over this object");
    b.Commit();
}

// SyncVar
void RegisterSyncVar() {
    PropertyBuilder<SyncVar> b("SyncVar", "syncvar", "Networking");
    b.AddString("name", &SyncVar::name).Tooltip("Name of the variable")
     .AddString("value", &SyncVar::value).Tooltip("Current value");
    b.Commit();
}

// NetworkPlayerSpawner
void RegisterNetworkPlayerSpawner() {
    PropertyBuilder<NetworkPlayerSpawner> b("NetworkPlayerSpawner", "npspawner", "Networking");
    b.AddString("playerTemplate", &NetworkPlayerSpawner::playerTemplate).Tooltip("Name of an inactive scene object to clone")
     .AddAssetPath("prefabFile", &NetworkPlayerSpawner::prefabFile, "prefab").Tooltip("OR a .okayprefab path (takes priority if set)")
     .AddVec3("spawnPoint", &NetworkPlayerSpawner::spawnPoint).Range(-kBig, kBig, 0.1).Tooltip("Where players appear")
     .AddFloat("spawnSpread", &NetworkPlayerSpawner::spawnSpread).Range(0, kBig, 0.1).Tooltip("Stagger remotes so they don't stack")
     .AddBool("spawnLocalPlayer", &NetworkPlayerSpawner::spawnLocalPlayer).Tooltip("Also spawn + own the local player")
     .AddKey("glyph", &NetworkPlayerSpawner::glyph).Tooltip("Avatar glyph for the manager roster");
    b.Commit();
}

// A transform-only component: it has no fields of its own, only `enabled`.
void RegisterNetworkTransform() {
    PropertyBuilder<NetworkTransform> b("NetworkTransform", "nettransform", "Networking");
    b.Commit();
}

} // namespace

void RegisterMeleeAttacker() {
    PropertyBuilder<MeleeAttacker> b("MeleeAttacker", "melee", "Gameplay");
    b.Section("Swing")
     .AddFloat("damage", &MeleeAttacker::damage).Range(0, kBig, 0.1).Tooltip("How much health one hit removes")
     .AddFloat("range", &MeleeAttacker::range).Range(0, 1000, 0.05).Tooltip("How far the swing reaches")
     .AddFloat("arc", &MeleeAttacker::arc).Range(0, 360, 1).Tooltip("How wide the swing is, in degrees. 360 hits all around")
     .AddFloat("cooldown", &MeleeAttacker::cooldown).Range(0, 60, 0.01).Tooltip("Seconds before another swing can start")
     .AddKey("attackKey", &MeleeAttacker::attackKey).Tooltip("The key that starts a swing. 0 means no key")
     .AddBool("useMouse", &MeleeAttacker::useMouse).Tooltip("Also swing with the left mouse button")
     .AddFloat("swingTime", &MeleeAttacker::swingTime).Range(0, 30, 0.01).Tooltip("How long the swing lasts. 0 lands the hit at once")
     .AddFloat("hitStart", &MeleeAttacker::hitStart).Range(0, 30, 0.01).Tooltip("Seconds into the swing when a hit can land")
     .AddFloat("hitEnd", &MeleeAttacker::hitEnd).Range(0, 30, 0.01).Tooltip("Seconds into the swing when the hit closes")
     .AddFloat("knockback", &MeleeAttacker::knockback).Range(0, kBig, 0.1).Tooltip("How hard a hit pushes a body away")
     .AddInt("comboSteps", &MeleeAttacker::comboSteps).Range(1, 20, 1).Tooltip("Hits in one chain. 1 is a single swing")
     .AddFloat("comboWindow", &MeleeAttacker::comboWindow).Range(0, 30, 0.01).Tooltip("Seconds after a swing to continue the chain")
     .AddFloat("comboBonus", &MeleeAttacker::comboBonus).Range(0, 10, 0.01).Tooltip("Extra damage fraction for each hit after the first")
     .AddBool("useHitbox", &MeleeAttacker::useHitbox).Tooltip("Use a box in front instead of the cone")
     .AddFloat("hitboxWidth", &MeleeAttacker::hitboxWidth).Range(0, 100, 0.05).Tooltip("How wide the hit box is")
     .AddFloat("hitboxHeight", &MeleeAttacker::hitboxHeight).Range(0, 100, 0.05).Tooltip("How tall the hit box is")
     .AddFloat("hitboxDepth", &MeleeAttacker::hitboxDepth).Range(0, 100, 0.05).Tooltip("How far in front the hit box reaches")
     .AddString("weapon", &MeleeAttacker::weapon).Tooltip("A weapon from the project list. Empty uses the numbers above, or the held item")
     .AddString("weaponFile", &MeleeAttacker::weaponFile).Tooltip("An .okayweapon file of its own. Empty uses the project list");
    b.Commit();
}

void RegisterRangedWeapon() {
    PropertyBuilder<RangedWeapon> b("RangedWeapon", "gun", "Gameplay");
    b.Section("Shot")
     .AddFloat("damage", &RangedWeapon::damage).Range(0, kBig, 0.1).Tooltip("How much health one shot removes")
     .AddFloat("fireRate", &RangedWeapon::fireRate).Range(0, 1000, 0.1).Tooltip("Shots per second")
     .AddFloat("range", &RangedWeapon::range).Range(0, kBig, 0.1).Tooltip("How far an instant shot reaches")
     .AddFloat("knockback", &RangedWeapon::knockback).Range(0, kBig, 0.1).Tooltip("How hard a shot pushes a body")
     .AddFloat("spread", &RangedWeapon::spread).Range(0, 180, 0.1).Tooltip("Aim wobble, in degrees")
     .AddBool("hitscan", &RangedWeapon::hitscan).Tooltip("On: the shot lands at once. Off: it spawns a projectile")
     .AddString("projectile", &RangedWeapon::projectile).Tooltip("Prefab for a shot that is not instant")
     .AddFloat("projectileSpeed", &RangedWeapon::projectileSpeed).Range(0, kBig, 0.1).Tooltip("How fast that projectile flies")
     .AddFloat("muzzleHeight", &RangedWeapon::muzzleHeight).Range(-10, 10, 0.05).Tooltip("How high above the object the shot starts")
     .Section("Rounds")
     .AddInt("magazine", &RangedWeapon::magazine).Range(0, 100000, 1).Tooltip("Rounds the gun holds. 0 means it never reloads")
     .AddInt("reserve", &RangedWeapon::reserve).Range(-1, 1000000, 1).Tooltip("Spare rounds. -1 means they never run out")
     .AddFloat("reloadTime", &RangedWeapon::reloadTime).Range(0, 60, 0.01).Tooltip("Seconds to refill the gun")
     .AddBool("autoReload", &RangedWeapon::autoReload).Tooltip("Start a reload when the gun is empty")
     .AddKey("fireKey", &RangedWeapon::fireKey).Tooltip("The key that fires. 0 means no key")
     .AddInt("fireButton", &RangedWeapon::fireButton).Range(-1, 4, 1).Tooltip("Mouse button that fires. -1 means none. 0 is the left button")
     .AddKey("reloadKey", &RangedWeapon::reloadKey).Tooltip("The key that reloads")
     .AddString("weapon", &RangedWeapon::weapon).Tooltip("A gun from the project list. Empty uses the numbers above, or the held item")
     .AddString("weaponFile", &RangedWeapon::weaponFile).Tooltip("An .okayweapon file of its own. Empty uses the project list");
    b.Commit();
}

// Ledge Hands IK (hands on the ledge while hanging). The two arm links are saved by the scene
// file's own record and are not properties here: autoWire finds them on a humanoid.
static void RegisterLedgeHandsIK() {
    PropertyBuilder<LedgeHandsIK> b("LedgeHandsIK", "ledgehandsik", "Animation");
    b.AddFloat("handSpread", &LedgeHandsIK::handSpread).Range(0, 2, 0.01).Tooltip("Each hand's distance from the centre, along the ledge (metres)")
     .AddFloat("overEdge", &LedgeHandsIK::overEdge).Range(0, 1, 0.005).Tooltip("How far the fingers reach onto the top (metres)")
     .AddFloat("fadeTime", &LedgeHandsIK::fadeTime).Range(0, 5, 0.01).Tooltip("Seconds to blend the arms in and out")
     .AddFloat("setback", &LedgeHandsIK::setback).Range(0, 2, 0.01).Tooltip("Only for a hang with no stored edge: how far the body hangs out from the edge")
     .AddBool("autoWire", &LedgeHandsIK::autoWire).Tooltip("Find or add the two arm Limb IKs from the humanoid bones when none are set");
    b.Commit();
}

// ---- Saved through the generic record (ComponentSerializerRegistry::RegisterFromProperties) ----------------
// These had no scene record at all before: the generic path writes every authored property below as
// `  <record> key=value ...` (see docs/engine/scene_serializer.md, "The generic record").

// CheckpointTrigger (Core/SaveFramework.hpp)
void RegisterCheckpointTrigger() {
    PropertyBuilder<CheckpointTrigger> b("CheckpointTrigger", "checkpointtrigger", "Gameplay");
    b.AddString("checkpoint", &CheckpointTrigger::checkpoint).Tooltip("The checkpoint name saved when it fires")
     .AddString("targetTag", &CheckpointTrigger::targetTag).Tooltip("Objects with this tag set it off")
     .AddFloat("radius", &CheckpointTrigger::radius).Range(0, kBig, 0.1).Tooltip("How close the target must come. 0 = trigger colliders only")
     .AddBool("once", &CheckpointTrigger::once).Tooltip("Fire a single time per scene load")
     .AddBool("deferred", &CheckpointTrigger::deferred).Tooltip("Save at the start of the next frame")
     .AddFloat("checkInterval", &CheckpointTrigger::checkInterval).Range(0, 3600, 0.01).Tooltip("Seconds between distance checks")
     .AddBool("triggered", &CheckpointTrigger::triggered).RuntimeOnly().Tooltip("It has fired (live state)");
    b.Commit();
}

// TimedDestroy (Components/Destructible.hpp): removes its object after `life` seconds (debris pieces).
void RegisterTimedDestroy() {
    PropertyBuilder<TimedDestroy> b("TimedDestroy", "timeddestroy", "Effects");
    b.AddFloat("life", &TimedDestroy::life).Range(0, kBig, 0.1).Tooltip("Seconds left before the object is removed");
    b.Commit();
}

// NetworkAvatarMotion (Components/NetworkAvatarMotion.hpp): faces and animates a remote avatar from its movement.
void RegisterNetworkAvatarMotion() {
    PropertyBuilder<NetworkAvatarMotion> b("NetworkAvatarMotion", "netavatarmotion", "Networking");
    b.AddFloat("turnSpeed", &NetworkAvatarMotion::turnSpeed).Range(0, kBig, 1).Tooltip("Degrees per second it turns to face where it goes. 0 = snap")
     .AddFloat("moveEpsilon", &NetworkAvatarMotion::moveEpsilon).Range(0, 100, 0.01).Tooltip("Below this speed it counts as standing still")
     .AddFloat("runSpeed", &NetworkAvatarMotion::runSpeed).Range(0, kBig, 0.1).Tooltip("At or above this speed the walk becomes a run");
    b.Commit();
}

// Ragdoll (Components/Ragdoll.hpp): the one ragdoll (powered ragdoll, balance, get-up, limp on death). Its record keeps
// the name `activeragdoll` (scenes saved before the two ragdolls became one); old `ragdoll` records load too
// (SceneSerializerParse).
void RegisterRagdoll() {
    PropertyBuilder<Ragdoll> b("Ragdoll", "activeragdoll", "Animation");
    // One ragdoll per body: the `activeragdoll` record of an object whose old `ragdoll` record was read just before
    // fills that Ragdoll instead of adding a second one.
    b.Adder([](GameObject& go) -> Component* {
        for (Ragdoll* r : go.GetComponents<Ragdoll>())
            if (r->fromLegacyRecord) { r->fromLegacyRecord = false; return r; }
        return go.AddComponent<Ragdoll>();
    });
    b.AddEnum("mode", &Ragdoll::mode, {"Reactive", "Powered", "Limp"}).Tooltip("Reactive: animated until pushed or hit. Powered: always physical. Limp: a plain ragdoll")
     .AddFloat("mass", &Ragdoll::mass).Range(1, 1000, 1).Tooltip("Body mass in kg")
     .AddFloat("strength", &Ragdoll::strength).Range(0, 5, 0.05).Tooltip("How hard every muscle holds the animated pose (0 = limp)")
     .AddFloat("armStrength", &Ragdoll::armStrength).Range(0, 5, 0.05).Tooltip("Arms, times Strength")
     .AddFloat("legStrength", &Ragdoll::legStrength).Range(0, 5, 0.05).Tooltip("Legs, times Strength. Weak legs buckle")
     .AddFloat("spineStrength", &Ragdoll::spineStrength).Range(0, 5, 0.05).Tooltip("Back, times Strength")
     .AddFloat("neckStrength", &Ragdoll::neckStrength).Range(0, 5, 0.05).Tooltip("Neck, times Strength")
     .AddFloat("balanceForce", &Ragdoll::balanceForce).Range(0, 2, 0.01).Tooltip("How hard it pulls its weight back over its feet, as a share of its weight")
     .AddFloat("maxStep", &Ragdoll::maxStep).Range(0, 2, 0.01).Tooltip("Longest catching step in metres (for a 1.8 m body)")
     .AddInt("maxSteps", &Ragdoll::maxSteps).Range(0, 20, 1).Tooltip("Steps it may take to catch itself before it falls")
     .AddFloat("fallAngle", &Ragdoll::fallAngle).Range(5, 90, 1).Tooltip("Lean in degrees past which it gives up and falls")
     .AddFloat("balanceHelp", &Ragdoll::balanceHelp).Range(0, 1, 0.01).Tooltip("A helper push on the hips while a foot is down, as a share of its weight. 0 = only its own muscles (it falls more easily)")
     .AddFloat("uprightHelp", &Ragdoll::uprightHelp).Range(0, 200, 1).Tooltip("A helper that keeps the chest upright while it stumbles. 0 = none")
     .AddBool("stumble", &Ragdoll::stumble).Tooltip("Step to catch itself when pushed")
     .AddBool("brace", &Ragdoll::brace).Tooltip("Put the arms out toward the ground when falling")
     .AddBool("protectHead", &Ragdoll::protectHead).Tooltip("Hands to the head when falling backwards")
     .AddBool("grab", &Ragdoll::grab).Tooltip("Grab a nearby wall or table to stay up")
     .AddBool("autoGetUp", &Ragdoll::autoGetUp).Tooltip("Get up by itself after lying still")
     .AddFloat("getUpDelay", &Ragdoll::getUpDelay).Range(0, 60, 0.05).Tooltip("Seconds lying still before getting up")
     .AddFloat("getUpTime", &Ragdoll::getUpTime).Range(0.5, 10, 0.05).Tooltip("Seconds the get-up takes")
     .AddFloat("blendTime", &Ragdoll::blendTime).Range(0, 3, 0.01).Tooltip("Seconds to blend from the body back to the animation")
     .AddFloat("helperForce", &Ragdoll::helperForce).Range(0, 3, 0.05).Tooltip("Helper lift while getting up (0 = it cannot get up)")
     .AddBool("reactToDamage", &Ragdoll::reactToDamage).Tooltip("A HealthStat hit pushes the struck part")
     .AddFloat("damageImpulse", &Ragdoll::damageImpulse).Range(0, 100, 0.1).Tooltip("Push per point of damage, in N s")
     .AddBool("limpOnDeath", &Ragdoll::limpOnDeath).Tooltip("Go limp on death and get up on revive")
     .AddBool("handOverControl", &Ragdoll::handOverControl).Tooltip("Switch the movement controller off while the body is physical")
     .AddBool("rootFollows", &Ragdoll::rootFollows).Tooltip("Keep the object over the body while it is down");
    b.Commit();
}

// ---- Saved by their own records in SceneSerializer.cpp -----------------------------------------------------

// SaveConfig (`savesettings`): the scene's autosave settings. The record keeps 1..20 slots.
void RegisterSaveConfig() {
    PropertyBuilder<SaveConfig> b("SaveConfig", "savesettings", "Gameplay");
    b.AddFloat("autosaveInterval", &SaveConfig::autosaveInterval).Range(0, kBig, 1).Tooltip("Seconds of play between autosaves. 0 = off")
     .AddBool("autosaveOnSceneStart", &SaveConfig::autosaveOnSceneStart).Tooltip("Save when this scene starts")
     .AddInt("autosaveSlots", &SaveConfig::autosaveSlots).Range(1, 20, 1).Tooltip("How many autosaves are kept");
    b.Commit();
}

// Buildable (`buildable`): a piece players may edit in build mode.
void RegisterBuildable() {
    PropertyBuilder<Buildable> b("Buildable", "buildable", "Building");
    b.AddInt("buildId", &Buildable::buildId).Range(0, 2147483647, 1).Tooltip("Stable id for links, undo and creations. 0 = not assigned yet")
     .AddBool("editable", &Buildable::editable).Tooltip("Players may move, rotate, copy, delete and wire it")
     .AddBool("placed", &Buildable::placed).Tooltip("A player placed it in build mode")
     .AddAssetPath("prefab", &Buildable::prefab, "prefab").Tooltip("The palette prefab it was placed from (empty for level objects)");
    b.Commit();
}

// TilemapCollider2D (`tilemapcollider`): builds colliders from the Tilemap on the same object. No fields of its own.
void RegisterTilemapCollider2D() {
    PropertyBuilder<TilemapCollider2D> b("TilemapCollider2D", "tilemapcollider", "Physics 2D");
    b.Commit();
}

// Tilemap (`tilemap`): the cell size and the picture its tiles are cut from (the cells themselves are not a property:
// the touch editor paints them through okay_tilemap_paint, the scene file keeps them on the tilemap line).
void RegisterTilemap() {
    PropertyBuilder<Tilemap> b("Tilemap", "tilemap", "Rendering");
    b.AddFloat("tileSize", &Tilemap::tileSize).Range(0.01, 1000, 0.05).Tooltip("How big one tile is in the world")
     .AddAssetPath("tileset", &Tilemap::tileset, "image").Tooltip("The picture the tiles are cut from")
     .AddInt("tileColumns", &Tilemap::tileColumns).Range(1, 4096, 1).Tooltip("How many tiles across the picture")
     .AddInt("tileRows", &Tilemap::tileRows).Range(1, 4096, 1).Tooltip("How many tiles down the picture");
    b.Commit();
}

// SpriteAnimator (`spriteanim`): a sprite sheet's frames played in turn (atlas mode), or a list of pictures.
void RegisterSpriteAnimator() {
    PropertyBuilder<SpriteAnimator> b("SpriteAnimator", "spriteanim", "Animation");
    b.AddFloat("fps", &SpriteAnimator::fps).Range(0, 120, 1).Tooltip("Frames shown each second")
     .AddBool("loop", &SpriteAnimator::loop).Tooltip("Start again after the last frame")
     .AddBool("playing", &SpriteAnimator::playing).Tooltip("Plays when the game starts")
     .AddInt("atlasColumns", &SpriteAnimator::atlasColumns).Range(0, 1024, 1).Tooltip("Frames across the sprite sheet (0 = use the list of pictures)")
     .AddInt("atlasRows", &SpriteAnimator::atlasRows).Range(1, 1024, 1).Tooltip("Rows of frames down the sprite sheet")
     .AddInt("atlasCount", &SpriteAnimator::atlasCount).Range(0, 1048576, 1).Tooltip("How many frames are used (0 = all)");
    b.Commit();
}

void RegisterGameplayProperties() {
    RegisterTilemap();
    RegisterSpriteAnimator();
    RegisterPlayerController();
    RegisterRagdoll();
    RegisterCheckpointTrigger();
    RegisterTimedDestroy();
    RegisterNetworkAvatarMotion();
    RegisterSaveConfig();
    RegisterBuildable();
    RegisterTilemapCollider2D();
    RegisterPlayerView();
    RegisterFirstPersonController();
    RegisterThirdPersonController();
    RegisterCharacterController2D();
    RegisterCharacterController3D();
    RegisterTopDownController();
    RegisterTopDownController2D();
    RegisterFreeRoamController();
    RegisterClickToMoveController();
    RegisterThirdPersonShooterController();
    RegisterTopDownShooterController();
    RegisterPlatformer25DController();
    RegisterVehicleController();
    RegisterVehicleSeat();
    RegisterVehicleController2D();
    RegisterProjectile3D();
    RegisterMeleeAttacker();
    RegisterRangedWeapon();
    RegisterSpawner();
    RegisterDebrisEmitter();
    RegisterPhysicsToyProperties();   // Physics Surface and the physics toys
    RegisterVolume();
    RegisterWind();
    RegisterLedgeHandsIK();
    RegisterMusicPlayer();
    RegisterPlayerInput();
    RegisterCollectible();
    RegisterDamageOnTouch();
    RegisterTeleporter();
    RegisterJumpPad();
    RegisterTriggerZone();
    RegisterFollowTarget2D();
    RegisterGridPathAgent2D();
    RegisterGridCostLayer();
    RegisterGridObstacle2D();
    RegisterDestructible();
    RegisterDraggable();
    RegisterDropZone();
    RegisterFlashlight();
    RegisterJoint2D();
    RegisterJoint3D();
    // DayNightCycle's fields are registered by the sky_weather module (its register.cpp).
    // Asking for the module list runs that hook, and every other module hook.
    ModuleRegistry::Get();
    RegisterWater();
    RegisterBuoyancy();
    RegisterBoatController();
    RegisterNavMeshAgent();
    RegisterNavMeshObstacle();
    RegisterNavMeshModifier();
    RegisterNavMeshLink();
    RegisterNavMeshSurface();
    RegisterNetworkObject();
    RegisterNetworkSync();
    RegisterSyncVar();
    RegisterNetworkPlayerSpawner();
    RegisterNetworkTransform();
}

} // namespace detail
} // namespace okay
