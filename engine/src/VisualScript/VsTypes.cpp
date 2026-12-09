#include "okay/VisualScript/VsTypes.hpp"
#include "okay/VisualScript/NodeAliases.hpp"
#include "okay/VisualScript/QuickBlocks.hpp"
#include "okay/VisualScript/NodeGraph.hpp"
#include "okay/VisualScript/VsApi.hpp"
#include "okay/VisualScript/VsBuiltins.hpp"
#include "okay/VisualScript/VsNodeRegistry.hpp"
#include "okay/VisualScript/VsCustomNodes.hpp"
#include "okay/VisualScript/NodesLogic.hpp"   // kLegacySwitchDefault
#include "okay/Input/Input.hpp"
#include "okay/Components/VisualScriptComponent.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/GameObject.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <iterator>
#include <filesystem>
#include <functional>
#include <map>
#include <set>
#include <sstream>
#include <unordered_map>

namespace okay::vs {

namespace {
// ---- The block table (OkayBuilder Stage 2: one description per block) ----
// One row per hand-described block type: its type, its title before the editor's plain-word titles, its topic, whether flow comes
// in, its flow exits, its value inputs and outputs, its text field (0 none, 1 text, 2 compare choice) and that field's hint.
// Exits: each label followed by ';' ("" = no exits, ";" = one exit with no label). Pins: per pin the type letter (see PinType),
// '!' when the block does not work without a value there, ':' and the label shown on it, then ';'. A "Target" input is not
// listed: it is added where TargetPinFor says (NodeGraph.cpp). `argRequired`: the text field must not be empty.
// The editor's node list, the checker, the game's node table and OkayBuilder all read this table; the logic and gameplay
// libraries' rows are generated (tools/gen_logic_library.py, tools/gen_gameplay_library.py).
struct Row {
    const char* type; const char* title; int cat; bool execIn; const char* exits; const char* ins; const char* outs;
    int param; const char* hint; bool argRequired = false;
};
const Row kRows[] = {
        // Events
        {"OnStart", "On Start", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"OnUpdate", "On Update", CAT_EVENT, false, ";", "", "", 0, nullptr},
        // Flow
        {"Branch", "Branch", CAT_FLOW, true, "True;False;", "B!:Condition;", "", 0, nullptr},
        {"Sequence", "Sequence", CAT_FLOW, true, "First;Second;", "", "", 0, nullptr},
        {"Once", "Once", CAT_FLOW, true, ";", "B:Reset;", "", 0, nullptr},
        {"Timer", "Every (s)", CAT_FLOW, true, ";", "", "", 1, "seconds"},
        // Variables
        {"GetVar", "Get Var", CAT_VAR, false, "", "", "A:Value;", 1, "name", true},
        {"SetVar", "Set Var", CAT_VAR, true, ";", "A:Value;", "", 1, "name", true},
        {"AddVar", "Add Var", CAT_VAR, true, ";", "N:Amount;", "", 1, "name"},
        {"Const", "Const", CAT_DATA, false, "", "", "A:Value;", 1, "value"},
        // Math
        {"Add", "Add (+)", CAT_MATH, false, "", "N:A;N:B;", "N:Out;", 0, nullptr},
        {"Sub", "Sub (-)", CAT_MATH, false, "", "N:A;N:B;", "N:Out;", 0, nullptr},
        {"Mul", "Mul (x)", CAT_MATH, false, "", "N:A;N:B;", "N:Out;", 0, nullptr},
        {"Div", "Div (/)", CAT_MATH, false, "", "N:A;N:B;", "N:Out;", 0, nullptr},
        {"Min", "Min", CAT_MATH, false, "", "N:A;N:B;", "N:Out;", 0, nullptr},
        {"Max", "Max", CAT_MATH, false, "", "N:A;N:B;", "N:Out;", 0, nullptr},
        {"Compare", "Compare", CAT_LOGIC, false, "", "N:A;N:B;", "B:Bool;", 2, nullptr},
        // Logic
        {"And", "And", CAT_LOGIC, false, "", "B:A;B:B;", "B:Out;", 0, nullptr},
        {"Or", "Or", CAT_LOGIC, false, "", "B:A;B:B;", "B:Out;", 0, nullptr},
        {"Not", "Not", CAT_LOGIC, false, "", "B:In;", "B:Out;", 0, nullptr},
        // Input
        {"Key", "Key Held", CAT_INPUT, false, "", "", "B:Down;", 1, "key"},
        {"KeyDown", "Key Down", CAT_INPUT, false, "", "", "B:Pressed;", 1, "key"},
        {"AxisX", "Axis X", CAT_INPUT, false, "", "", "N:X;", 0, nullptr},
        {"AxisY", "Axis Y", CAT_INPUT, false, "", "", "N:Y;", 0, nullptr},
        {"Time", "Time", CAT_INPUT, false, "", "", "N:t;", 0, nullptr},
        {"FrameTime", "Frame Time", CAT_INPUT, false, "", "", "N:dt;", 0, nullptr},
        // Transform
        {"GetX", "Get X", CAT_XFORM, false, "", "", "N:X;", 0, nullptr},
        {"GetY", "Get Y", CAT_XFORM, false, "", "", "N:Y;", 0, nullptr},
        {"MoveByXYZ", "Move By X Y Z", CAT_XFORM, true, ";", "N:X;N:Y;N:Z;", "", 0, nullptr},
        {"SetPosition", "Set Position", CAT_XFORM, true, ";", "N:X;N:Y;N:Z;", "", 0, nullptr},
        {"Rotate", "Rotate", CAT_XFORM, true, ";", "N:Deg;", "", 0, nullptr},
        // Actions
        {"Print", "Print", CAT_ACTION, true, ";", "T:Text;A:Value;", "", 0, nullptr},
        {"PlaySound", "Play Sound", CAT_ACTION, true, ";", "", "", 0, nullptr},
        {"Spawn", "Spawn", CAT_ACTION, true, ";", "N:X;N:Y;N:Z;", "O:Object;", 1, "prefab"},
        {"Destroy", "Destroy", CAT_ACTION, true, ";", "O:Target;", "", 0, nullptr},
        // --- More math (data) ---
        {"Mod", "Mod (%)", CAT_MATH, false, "", "N:A;N:B;", "N:Out;", 0, nullptr},
        {"Pow", "Pow (^)", CAT_MATH, false, "", "N:A;N:B;", "N:Out;", 0, nullptr},
        {"Abs", "Abs", CAT_MATH, false, "", "N:In;", "N:Out;", 0, nullptr},
        {"Neg", "Negate", CAT_MATH, false, "", "N:In;", "N:Out;", 0, nullptr},
        {"Sqrt", "Sqrt", CAT_MATH, false, "", "N:In;", "N:Out;", 0, nullptr},
        {"Sin", "Sin", CAT_MATH, false, "", "N:In;", "N:Out;", 0, nullptr},
        {"Cos", "Cos", CAT_MATH, false, "", "N:In;", "N:Out;", 0, nullptr},
        {"Floor", "Floor", CAT_MATH, false, "", "N:In;", "N:Out;", 0, nullptr},
        {"Round", "Round", CAT_MATH, false, "", "N:In;", "N:Out;", 0, nullptr},
        {"Sign", "Sign", CAT_MATH, false, "", "N:In;", "N:Out;", 0, nullptr},
        {"Clamp", "Clamp", CAT_MATH, false, "", "N:Value;N:Min;N:Max;", "N:Out;", 0, nullptr},
        {"Lerp", "Lerp", CAT_MATH, false, "", "N:A;N:B;N:T;", "N:Out;", 0, nullptr},
        {"Random", "Random 0-1", CAT_MATH, false, "", "", "N:Out;", 0, nullptr},
        {"RandomRange", "Random Range", CAT_MATH, false, "", "N:Min;N:Max;", "N:Out;", 0, nullptr},
        // --- More logic ---
        {"Xor", "Xor", CAT_LOGIC, false, "", "B:A;B:B;", "B:Out;", 0, nullptr},
        {"Equals", "Equals", CAT_LOGIC, false, "", "A:A;A:B;", "B:Bool;", 0, nullptr},
        {"NotEquals", "Not Equals", CAT_LOGIC, false, "", "A:A;A:B;", "B:Bool;", 0, nullptr},
        // --- More input ---
        {"KeyUp", "Key Up", CAT_INPUT, false, "", "", "B:Released;", 1, "key"},
        {"MouseX", "Mouse X", CAT_INPUT, false, "", "", "N:X;", 0, nullptr},
        {"MouseY", "Mouse Y", CAT_INPUT, false, "", "", "N:Y;", 0, nullptr},
        // --- Vectors / transform getters ---
        {"MakeVec3", "Make Vec3", CAT_DATA, false, "", "N:X;N:Y;N:Z;", "V:Vec3;", 0, nullptr},
        {"GetPosition", "Get Position", CAT_XFORM, false, "", "", "V:Pos;", 0, nullptr},
        {"GetZ", "Get Z", CAT_XFORM, false, "", "", "N:Z;", 0, nullptr},
        // --- More transform (exec) ---
        {"SetScale", "Set Scale", CAT_XFORM, true, ";", "N:X;N:Y;N:Z;", "", 0, nullptr},
        {"SetRotation", "Set Rotation", CAT_XFORM, true, ";", "N:Deg;", "", 0, nullptr},
        // --- More flow / actions ---
        {"Wait", "Wait (s)", CAT_FLOW, true, ";", "", "", 1, "seconds"},
        {"LogWarn", "Log Warning", CAT_ACTION, true, ";", "T:Value;", "", 0, nullptr},
        {"LogError", "Log Error", CAT_ACTION, true, ";", "T:Value;", "", 0, nullptr},
        {"AddForce", "Add Force", CAT_ACTION, true, ";", "N:X;N:Y;N:Z;", "", 0, nullptr},
        {"SetVelocity", "Set Velocity", CAT_ACTION, true, ";", "N:X;N:Y;N:Z;", "", 0, nullptr},
        {"AddImpulse", "Add Impulse", CAT_ACTION, true, ";", "N:X;N:Y;N:Z;", "", 0, nullptr},
        // --- Logic / selection ---
        {"Approx", "Approx Equal", CAT_LOGIC, false, "", "N:A;N:B;", "B:Bool;", 0, nullptr},
        {"Between", "Between", CAT_LOGIC, false, "", "N:Value;N:Min;N:Max;", "B:Bool;", 0, nullptr},
        {"Chance", "Chance", CAT_LOGIC, false, "", "", "B:Bool;", 1, "0..1"},
        {"HasVar", "Has Var", CAT_LOGIC, false, "", "", "B:Bool;", 1, "name"},
        {"Select", "Select", CAT_LOGIC, false, "", "B:Cond;A:A;A:B;", "A:Out;", 0, nullptr},
        {"Concat", "Concat (text)", CAT_DATA, false, "", "T:A;T:B;", "T:Out;", 0, nullptr},
        // --- Vectors ---
        {"VecX", "Vec X", CAT_MATH, false, "", "V:Vec;", "N:X;", 0, nullptr},
        {"VecY", "Vec Y", CAT_MATH, false, "", "V:Vec;", "N:Y;", 0, nullptr},
        {"VecZ", "Vec Z", CAT_MATH, false, "", "V:Vec;", "N:Z;", 0, nullptr},
        // --- Physics reads + tween ---
        {"VelX", "Velocity X", CAT_INPUT, false, "", "", "N:X;", 0, nullptr},
        {"VelY", "Velocity Y", CAT_INPUT, false, "", "", "N:Y;", 0, nullptr},
        {"VelZ", "Velocity Z", CAT_INPUT, false, "", "", "N:Z;", 0, nullptr},
        {"EaseIn", "Ease In", CAT_MATH, false, "", "N:T;", "N:Out;", 0, nullptr},
        {"EaseOut", "Ease Out", CAT_MATH, false, "", "N:T;", "N:Out;", 0, nullptr},
        {"EaseInOut", "Ease In-Out", CAT_MATH, false, "", "N:T;", "N:Out;", 0, nullptr},
        // --- More events ---
        {"OnCollision", "On Collision", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"OnOverlapBegin", "On Area Entered", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"OnClick", "On Click", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"OnAnimEvent", "On Anim Event", CAT_EVENT, false, ";", "", "", 1, "event (blank = any)"},
        {"AnimEventName", "Anim Event Name", CAT_DATA, false, "", "", "T:Name;", 0, nullptr},
        {"OtherName", "Other Name", CAT_DATA, false, "", "", "T:Name;", 0, nullptr},
        {"OtherTag", "Other Tag", CAT_DATA, false, "", "", "T:Tag;", 0, nullptr},
        // --- More math ---
        {"Tan", "Tan", CAT_MATH, false, "", "N:In;", "N:Out;", 0, nullptr},
        {"Atan2", "Atan2", CAT_MATH, false, "", "N:Y;N:X;", "N:Rad;", 0, nullptr},
        {"Exp", "Exp", CAT_MATH, false, "", "N:In;", "N:Out;", 0, nullptr},
        {"Log", "Log (ln)", CAT_MATH, false, "", "N:In;", "N:Out;", 0, nullptr},
        {"InverseLerp", "Inverse Lerp", CAT_MATH, false, "", "N:A;N:B;N:Value;", "N:T;", 0, nullptr},
        {"Remap", "Remap", CAT_MATH, false, "", "N:Value;N:In Min;N:In Max;N:Out Min;N:Out Max;", "N:Out;", 0, nullptr},
        {"SmoothStep", "Smooth Step", CAT_MATH, false, "", "N:Edge0;N:Edge1;N:X;", "N:Out;", 0, nullptr},
        {"PingPong", "Ping-Pong", CAT_MATH, false, "", "N:T;N:Length;", "N:Out;", 0, nullptr},
        {"Repeat01", "Repeat (wrap)", CAT_MATH, false, "", "N:T;N:Length;", "N:Out;", 0, nullptr},
        {"MoveTowardsValue", "Move Towards (value)", CAT_MATH, false, "", "N:Current;N:Target;N:Max Step;", "N:Out;", 0, nullptr},
        {"DeltaAngle", "Delta Angle", CAT_MATH, false, "", "N:From;N:To;", "N:Deg;", 0, nullptr},
        // --- Vectors ---
        {"Vec3Add", "Vec3 Add", CAT_MATH, false, "", "V:A;V:B;", "V:Vec3;", 0, nullptr},
        {"Vec3Sub", "Vec3 Subtract", CAT_MATH, false, "", "V:A;V:B;", "V:Vec3;", 0, nullptr},
        {"Vec3Scale", "Vec3 Scale", CAT_MATH, false, "", "V:Vec;N:Scale;", "V:Vec3;", 0, nullptr},
        {"Vec3Length", "Vec3 Length", CAT_MATH, false, "", "V:Vec;", "N:Length;", 0, nullptr},
        {"Vec3Normalize", "Vec3 Normalize", CAT_MATH, false, "", "V:Vec;", "V:Vec3;", 0, nullptr},
        {"Vec3Dot", "Vec3 Dot", CAT_MATH, false, "", "V:A;V:B;", "N:Dot;", 0, nullptr},
        {"Vec3Distance", "Vec3 Distance", CAT_MATH, false, "", "V:A;V:B;", "N:Dist;", 0, nullptr},
        // --- Text ---
        {"ToString", "To Text", CAT_DATA, false, "", "A:Value;", "T:Text;", 0, nullptr},
        {"ToFixed", "Format Number", CAT_DATA, false, "", "N:Value;", "T:Text;", 1, "decimals"},
        {"TextLength", "Text Length", CAT_DATA, false, "", "T:Text;", "N:Len;", 0, nullptr},
        {"Contains", "Contains", CAT_LOGIC, false, "", "T:Text;T:Part;", "B:Bool;", 0, nullptr},
        {"Upper", "Upper Case", CAT_DATA, false, "", "T:Text;", "T:Text;", 0, nullptr},
        {"Lower", "Lower Case", CAT_DATA, false, "", "T:Text;", "T:Text;", 0, nullptr},
        // --- Objects ---
        {"ObjectExists", "Object Exists", CAT_XFORM, false, "", "O:Object;", "B:Bool;", 1, "name"},
        {"ObjectPosition", "Object Position", CAT_XFORM, false, "", "O:Object;", "V:Pos;", 1, "name / self / other"},
        {"DistanceTo", "Distance To", CAT_XFORM, false, "", "O:Object;", "N:Dist;", 1, "name / other"},
        {"SelfName", "Self Name", CAT_XFORM, false, "", "", "T:Name;", 0, nullptr},
        {"LookAt", "Look At", CAT_XFORM, true, ";", "O:Object;", "", 1, "name / other"},
        {"MoveTowards", "Move Towards", CAT_XFORM, true, ";", "N:Speed;O!:Object;", "", 1, "name / other", true},
        {"SetOn", "Switch On Or Off", CAT_ACTION, true, ";", "B:On;O:Object;", "", 1, "name / self / other"},
        {"SetText", "Set Text", CAT_ACTION, true, ";", "T:Text;O:Object;", "", 1, "text object name"},
        {"LoadScene", "Load Scene", CAT_ACTION, true, ";", "", "", 1, "scene name", true},
        // --- Input / flow ---
        {"MouseButton", "Mouse Held", CAT_INPUT, false, "", "", "B:Down;", 1, "0 L / 1 R / 2 M"},
        {"MouseButtonDown", "Mouse Pressed", CAT_INPUT, false, "", "", "B:Pressed;", 1, "0 L / 1 R / 2 M"},
        {"MouseGround", "Mouse Ground", CAT_INPUT, false, "", "", "N:X;N:Y;N:Z;B:Hit;", 0, nullptr},
        {"Cooldown", "Cooldown (s)", CAT_FLOW, true, ";", "", "", 1, "seconds"},
        // --- Animation & IK ---
        {"AnimTrigger", "Anim Trigger", CAT_ACTION, true, ";", "", "", 1, "parameter"},
        {"AnimSetFloat", "Anim Set Float", CAT_ACTION, true, ";", "N:Value;", "", 1, "parameter"},
        {"AnimSetBool", "Anim Set Bool", CAT_ACTION, true, ";", "B:Value;", "", 1, "parameter"},
        {"AnimState", "Anim State", CAT_DATA, false, "", "", "T:State;", 0, nullptr},
        {"IkLook", "IK Look At", CAT_ACTION, true, ";", "V:Point;N:Weight;", "", 0, nullptr},
        {"IkHand", "IK Hand Reach", CAT_ACTION, true, ";", "V:Point;N:Weight;", "", 1, "left / right"},
        // --- Look: weather, fog, post-processing (docs/rendering/rendering.md) ---
        {"SetWeather", "Set Weather", CAT_ACTION, true, ";", "N:Intensity;", "", 1, "none / rain / snow / storm"},
        {"SetFog", "Set Fog", CAT_ACTION, true, ";", "B:On;N:Start;N:End;", "", 0, nullptr},
        {"SetPostEffect", "Set Post Effect", CAT_ACTION, true, ";", "N:Value;", "", 1, "bloom / exposure / saturation / ..."},
        // --- Navigation (Nav Mesh Agent) ---
        {"NavMoveTo", "Nav Move To", CAT_ACTION, true, ";", "V:Point;", "", 0, nullptr},
        {"NavStop", "Nav Stop", CAT_ACTION, true, ";", "", "", 0, nullptr},
        {"NavArrived", "Nav Arrived", CAT_DATA, false, "", "", "B:Bool;", 0, nullptr},
        {"GridMoveTo", "Walk the Grid", CAT_ACTION, true, ";", "N:X;N:Y;", "", 0, nullptr},
        {"GridStop", "Stop Grid Walk", CAT_ACTION, true, ";", "", "", 0, nullptr},
        {"GridArrived", "Grid Arrived", CAT_DATA, false, "", "", "B:Arrived;", 0, nullptr},
        // --- Behavior trees (Behavior Tree Runner) ---
        {"BtSet", "Set Blackboard", CAT_ACTION, true, ";", "A:Value;", "", 1, "key"},
        {"BtGet", "Get Blackboard", CAT_DATA, false, "", "", "A:Value;", 1, "key"},
        {"BtRun", "Run Tree", CAT_ACTION, true, ";", "", "", 1, "tree file"},
        // --- Splines, lines and trails (the component on this object or the Target) ---
        {"GetSplinePoint", "Get Point On Spline", CAT_DATA, false, "", "N:T (0-1);", "V:Point;", 0, nullptr},
        {"SplineLength", "Spline Length", CAT_DATA, false, "", "", "N:Length;", 0, nullptr},
        {"SetLinePoints", "Set Line Points", CAT_ACTION, true, ";", "L:Points;", "", 0, nullptr},
        {"ClearTrail", "Clear Trail", CAT_ACTION, true, ";", "", "", 0, nullptr},
        // --- Music, camera, particles ---
        {"MusicPlay", "Play Music", CAT_ACTION, true, ";", "", "", 1, "track (file or number)"},
        {"MusicStop", "Stop Music", CAT_ACTION, true, ";", "N:Fade (s);", "", 0, nullptr},
        {"MusicPause", "Pause Music", CAT_ACTION, true, ";", "", "", 0, nullptr},
        {"MusicResume", "Resume Music", CAT_ACTION, true, ";", "", "", 0, nullptr},
        {"MusicNext", "Next Music Track", CAT_ACTION, true, ";", "", "", 0, nullptr},
        {"CameraShake", "Camera Shake", CAT_ACTION, true, ";", "N:Strength;", "", 0, nullptr},
        {"SetFov", "Set Camera FOV", CAT_ACTION, true, ";", "N:Degrees;", "", 0, nullptr},
        {"CameraFollow", "Camera Follow", CAT_ACTION, true, ";", "T:Object name;N:Smoothing;", "", 0, nullptr},
        {"ParticlePlay", "Play Particles", CAT_ACTION, true, ";", "", "", 0, nullptr},
        {"ParticleStop", "Stop Particles", CAT_ACTION, true, ";", "", "", 0, nullptr},
        {"ParticleBurst", "Burst Particles", CAT_ACTION, true, ";", "N:Count;", "", 0, nullptr},
        // High-level gameplay. Ready-made actions; the low-level nodes above stay as they are.
        {"RotateTowards", "Rotate Towards", CAT_XFORM, true, ";", "N:Speed;O:Target;", "", 0, nullptr},
        {"OrbitAround", "Orbit Around", CAT_XFORM, true, ";", "O:Center;N:Radius;N:Speed;", "", 0, nullptr},
        {"FollowPath", "Follow Path", CAT_XFORM, true, "Moving;Done;", "N:Speed;L:Points;", "", 1, "x,y,z; x,y,z"},
        {"Bob", "Bob", CAT_XFORM, true, ";", "N:Height;N:Speed;", "", 0, nullptr},
        {"Spin", "Spin", CAT_XFORM, true, ";", "N:Speed;", "", 0, nullptr},
        {"Knockback", "Knockback", CAT_XFORM, true, ";", "O:From;N:Force;", "", 0, nullptr},
        {"SmoothFollow", "Smooth Follow", CAT_XFORM, true, ";", "O:Target;N:Smoothing;", "", 0, nullptr},
        {"TweenPosition", "Tween Position", CAT_XFORM, true, ";", "V:To;N:Seconds;", "", 1, "linear, in, out, inout"},
        {"TweenRotation", "Tween Rotation", CAT_XFORM, true, ";", "N:Yaw;N:Seconds;", "", 1, "linear, in, out, inout"},
        {"TweenScale", "Tween Scale", CAT_XFORM, true, ";", "V:To;N:Seconds;", "", 1, "linear, in, out, inout"},
        {"TweenColor", "Tween Color", CAT_XFORM, true, ";", "N:Red;N:Green;N:Blue;N:Opacity;N:Seconds;", "", 1, "linear, in, out, inout"},
        {"CrossfadeClip", "Crossfade Animation", CAT_ACTION, true, ";", "N:Blend;", "", 1, "clip name"},
        {"StopAnimation", "Stop Animation", CAT_ACTION, true, ";", "", "", 0, nullptr},
        {"WaitAnimEnd", "Wait For Animation End", CAT_FLOW, true, ";", "", "", 0, nullptr},
        {"OnInteract", "On Interact", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"PickUp", "Pick Up", CAT_ACTION, true, ";", "O:Item;", "", 0, nullptr},
        {"Drop", "Drop", CAT_ACTION, true, ";", "O:Item;", "", 0, nullptr},
        {"DoorOpen", "Door Open", CAT_ACTION, true, ";", "N:Degrees;N:Seconds;", "", 0, nullptr},
        {"DoorClose", "Door Close", CAT_ACTION, true, ";", "N:Seconds;", "", 0, nullptr},
        {"Lever", "Lever", CAT_ACTION, true, "Opened;Closed;", "", "", 0, nullptr},
        {"Collect", "Collect", CAT_ACTION, true, ";", "N:Amount;", "", 0, nullptr},
        {"OnTagEnter", "On Tag Enter", CAT_EVENT, false, ";", "", "", 1, "tag"},
        {"OnTagStay", "On Tag Stay", CAT_EVENT, false, ";", "", "", 1, "tag"},
        {"OnTagExit", "On Tag Exit", CAT_EVENT, false, ";", "", "", 1, "tag"},
        {"Proximity", "Proximity", CAT_LOGIC, false, "", "O:Target;N:Distance;", "B:Nearby;", 0, nullptr},
        {"Damage", "Damage", CAT_ACTION, true, ";", "N:Amount;O:Target;T:Type;", "", 0, nullptr},
        {"Heal", "Heal", CAT_ACTION, true, ";", "N:Amount;O:Target;", "", 0, nullptr},
        {"IsDead", "Is Dead", CAT_LOGIC, false, "", "O:Target;", "B:Dead;", 0, nullptr},
        {"OnDeath", "On Death", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"OnHealthChanged", "On Health Changed", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"OnDamaged", "On Damaged", CAT_EVENT, false, ";", "", "N:Amount;T:Type;O:Source;", 0, nullptr},
        {"OnButtonClicked", "On Button Clicked", CAT_EVENT, false, ";", "", "", 1, "button object name"},
        {"Respawn", "Respawn", CAT_ACTION, true, ";", "O:Target;", "", 0, nullptr},
        {"SpawnProjectile", "Spawn Projectile", CAT_ACTION, true, ";", "N:Speed;", "O:Object;", 1, "prefab"},
        {"Shoot", "Shoot", CAT_ACTION, true, ";", "N:Distance;N:Damage;", "B:Hit;O:Object;", 0, nullptr},
        {"Ammo", "Ammo", CAT_ACTION, true, "Fired;Empty;", "", "N:Remaining;", 1, "shots"},
        {"Patrol", "Patrol Waypoints", CAT_ACTION, true, ";", "N:Speed;L:Points;", "", 1, "x,y,z; x,y,z"},
        {"Chase", "Chase Target", CAT_ACTION, true, ";", "O:Target;N:Speed;", "", 0, nullptr},
        {"Flee", "Flee", CAT_ACTION, true, ";", "O:Threat;N:Speed;", "", 0, nullptr},
        {"Wander", "Wander", CAT_ACTION, true, ";", "N:Radius;N:Speed;", "", 0, nullptr},
        {"CanSee", "Can See Target", CAT_LOGIC, false, "", "O:Target;N:Distance;N:Cone;", "B:Visible;", 0, nullptr},
        {"SpawnEvery", "Spawn Every", CAT_ACTION, true, ";", "N:Seconds;", "O:Object;", 1, "prefab"},
        {"DestroyAfter", "Destroy After", CAT_ACTION, true, ";", "N:Seconds;O:Target;", "", 0, nullptr},
        {"PoolGet", "Pool Get", CAT_ACTION, true, ";", "", "O:Object;", 1, "prefab"},
        {"PoolRelease", "Pool Release", CAT_ACTION, true, ";", "O:Item;", "", 1, "pool name"},
        {"ScoreAdd", "Score Add", CAT_VAR, true, ";", "N:Amount;", "", 0, nullptr},
        {"ScoreSet", "Score Set", CAT_VAR, true, ";", "N:Value;", "", 0, nullptr},
        {"ScoreGet", "Score Get", CAT_VAR, false, "", "", "N:Score;", 0, nullptr},
        {"Countdown", "Countdown", CAT_FLOW, true, ";", "N:Seconds;", "", 1, "seconds"},
        {"Win", "Win", CAT_ACTION, true, ";", "", "", 0, nullptr},
        {"Lose", "Lose", CAT_ACTION, true, ";", "", "", 0, nullptr},
        {"RestartScene", "Restart Scene", CAT_ACTION, true, ";", "", "", 0, nullptr},
        {"CheckpointSave", "Checkpoint Save", CAT_ACTION, true, ";", "", "", 0, nullptr},
        {"CheckpointLoad", "Checkpoint Load", CAT_ACTION, true, "Loaded;Missing;", "", "", 0, nullptr},
        {"SetProgress", "Set Progress Bar", CAT_ACTION, true, ";", "N:Value;O:Target;", "", 0, nullptr},
        {"ShowFloatingText", "Show Floating Text", CAT_ACTION, true, ";", "T:Text;O:Target;", "", 0, nullptr},
        {"FadeScreen", "Fade Screen", CAT_ACTION, true, ";", "N:Amount;O:Panel;", "", 0, nullptr},
        {"SetCameraTarget", "Set Camera Target", CAT_ACTION, true, ";", "O:Target;N:Smoothing;", "", 0, nullptr},
        {"Zoom", "Zoom", CAT_ACTION, true, ";", "N:Amount;", "", 0, nullptr},
        {"SwitchCamera", "Switch Camera", CAT_ACTION, true, ";", "", "", 1, "camera name"},
        {"PlaySoundAt", "Play Sound At", CAT_ACTION, true, ";", "O:Source;", "", 0, nullptr},
        {"StopSound", "Stop Sound", CAT_ACTION, true, ";", "O:Source;", "", 0, nullptr},
        {"OnAction", "On Action Pressed", CAT_EVENT, false, ";", "", "", 1, "interact, jump, fire"},
        {"OnActionUp", "On Action Released", CAT_EVENT, false, ";", "", "", 1, "interact, jump, fire"},
        {"OnActionHeld", "On Action Held", CAT_EVENT, false, ";", "", "", 1, "interact, jump, fire"},
        {"OnTap", "On Tap", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"OnDoubleTap", "On Double Tap", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"OnLongPress", "On Long Press", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"OnSwipe", "On Swipe", CAT_EVENT, false, ";", "", "", 1, "up, down, left, right, or blank for any"},
        {"OnPinch", "On Pinch", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"OnRotate", "On Two Finger Rotate", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"GestureSwipeDirection", "Get Swipe Direction", CAT_INPUT, false, "", "", "T:Direction;", 0, nullptr},
        {"GesturePinchScale", "Get Pinch Scale", CAT_INPUT, false, "", "", "N:Scale;", 0, nullptr},
        {"GestureTwist", "Get Twist Angle", CAT_INPUT, false, "", "", "N:Degrees;", 0, nullptr},
        {"GetMoveAxis", "Get Move Axis", CAT_INPUT, false, "", "", "V:Direction;", 0, nullptr},
        {"RandomPick", "Random Pick", CAT_MATH, false, "", "L:List;", "A:Item;", 0, nullptr},
        {"RandomPoint", "Random Point In Area", CAT_MATH, false, "", "V:Center;V:Size;", "V:Point;", 0, nullptr},
        {"ShuffleList", "Shuffle", CAT_MATH, false, "", "L:List;", "L:List;", 0, nullptr},
        {"ListMin", "Min Of List", CAT_MATH, false, "", "L:List;", "N:Smallest;", 0, nullptr},
        {"ListMax", "Max Of List", CAT_MATH, false, "", "L:List;", "N:Largest;", 0, nullptr},
        {"OnCollisionTag", "On Collision With Tag", CAT_EVENT, false, ";", "", "", 1, "tag"},
        // Logic and flow round. File tokens stay short; titles come from the name table.
        {"NotAnd", "Not and", CAT_LOGIC, false, "", "B:First;B:Second;", "B:Result;", 0, nullptr},
        {"NotOr", "Not or", CAT_LOGIC, false, "", "B:First;B:Second;", "B:Result;", 0, nullptr},
        {"AllTrue", "All True", CAT_LOGIC, false, "", "L:List;", "B:Result;", 0, nullptr},
        {"AnyTrue", "Any True", CAT_LOGIC, false, "", "L:List;", "B:Result;", 0, nullptr},
        {"IsEven", "Is Even", CAT_LOGIC, false, "", "N:Value;", "B:Result;", 0, nullptr},
        {"IsOdd", "Is Odd", CAT_LOGIC, false, "", "N:Value;", "B:Result;", 0, nullptr},
        {"PickByIndex", "Pick by Index", CAT_LOGIC, false, "", "N:Index;L:List;", "A:Item;", 0, nullptr},
        {"FirstValid", "First Valid", CAT_LOGIC, false, "", "A:First;A:Second;A:Third;A:Fourth;", "A:Value;", 0, nullptr},
        {"BranchInOrder", "Branch in Order", CAT_FLOW, true, "First;Second;Third;Otherwise;", "B:First;B:Second;B:Third;", "", 0, nullptr},
        {"DoWhile", "Repeat While", CAT_FLOW, true, "Body;Done;", "B:Condition;", "", 0, nullptr},
        {"ForStep", "Count With Step", CAT_FLOW, true, "Body;Done;", "N:First;N:Last;N:Step;", "N:Index;", 0, nullptr},
        {"WaitUntil", "Wait Until", CAT_FLOW, true, ";", "B:Condition;", "", 0, nullptr},
        {"WaitWhile", "Wait While", CAT_FLOW, true, ";", "B:Condition;", "", 0, nullptr},
        {"BecameTrue", "Became True", CAT_FLOW, true, ";", "B:Condition;", "", 0, nullptr},
        {"BecameFalse", "Became False", CAT_FLOW, true, ";", "B:Condition;", "", 0, nullptr},
        {"CountUntil", "Count Until", CAT_FLOW, true, "Each;Reached;", "N:Target;B:Reset;", "N:Count;", 0, nullptr},
        {"WeightedBranch", "Weighted Branch", CAT_FLOW, true, "First;Second;", "N:First Weight;N:Second Weight;", "", 0, nullptr},
        {"WaitSteady", "Wait Until Steady", CAT_FLOW, true, ";", "B:Condition;N:Seconds;", "", 0, nullptr},
        {"StepThrough", "Step Through", CAT_FLOW, true, "First;Second;Third;", "", "", 0, nullptr},
        {"WaitLimit", "Wait With Limit", CAT_FLOW, true, "Ready;Timed Out;", "B:Condition;N:Seconds;", "", 0, nullptr},
        {"SetState", "Set State", CAT_FLOW, true, ";", "T:Name;", "", 0, nullptr},
        {"GetState", "Get State", CAT_DATA, false, "", "", "T:State;", 0, nullptr},
        {"IsInState", "Is in State", CAT_LOGIC, false, "", "T:Name;", "B:Result;", 0, nullptr},
        {"WhenStateBecomes", "When State Becomes", CAT_FLOW, true, ";", "T:Name;", "", 0, nullptr},
        {"WhenStateLeaves", "When State Leaves", CAT_FLOW, true, ";", "T:Name;", "", 0, nullptr},
        {"HeldLong", "Has Held Long Enough", CAT_LOGIC, false, "", "B:Condition;N:Seconds;", "B:Result;", 0, nullptr},
        {"HappenedNear", "Has Happened Within", CAT_LOGIC, false, "", "B:First;B:Second;N:Seconds;", "B:Result;", 0, nullptr},
        {"EveryWhile", "Every Few Seconds", CAT_FLOW, true, ";", "B:Condition;N:Seconds;", "", 0, nullptr},
        {"EaseToward", "Ease Toward", CAT_MATH, false, "", "N:Current;N:Target;N:Speed;", "N:Result;", 0, nullptr},
        {"BlendTime", "Blend Over Time", CAT_FLOW, true, ";", "N:From;N:To;N:Seconds;", "N:Value;", 0, nullptr},
        {"Stopwatch", "Run Stopwatch", CAT_FLOW, true, ";", "B:Reset;", "N:Seconds;", 0, nullptr},
        {"IsSlightly", "Is Slightly True", CAT_LOGIC, false, "", "N:Value;", "B:Result;", 0, nullptr},
        {"IsMostly", "Is Mostly True", CAT_LOGIC, false, "", "N:Value;", "B:Result;", 0, nullptr},
        {"IsVery", "Is Very True", CAT_LOGIC, false, "", "N:Value;", "B:Result;", 0, nullptr},
        {"PickBest", "Pick Best Score", CAT_LOGIC, false, "", "N:First;N:Second;N:Third;N:Fourth;", "N:Index;", 0, nullptr},
        {"ShuffleBag", "Draw Without Repeating", CAT_MATH, false, "", "L:List;", "A:Item;", 0, nullptr},
        {"ChanceEachSecond", "Chance This Second", CAT_MATH, false, "", "N:Rate;", "B:Result;", 0, nullptr},
        {"TryFirst", "Try First", CAT_FLOW, true, "First;Second;Third;", "", "", 0, nullptr},
        {"AllSucceed", "All Must Succeed", CAT_FLOW, true, "First;Second;Third;", "", "", 0, nullptr},
        {"FlipOutcome", "Flip Result", CAT_FLOW, true, "Child;", "", "", 0, nullptr},
        {"AlwaysSucceed", "Always Succeed", CAT_FLOW, true, "Child;", "", "", 0, nullptr},
        {"RepeatUntilFail", "Repeat Until Fail", CAT_FLOW, true, "Child;", "", "", 0, nullptr},
        {"WaitBetween", "Wait Between Tries", CAT_FLOW, true, "Child;", "N:Seconds;", "", 0, nullptr},
        {"SucceedNow", "Succeed Now", CAT_FLOW, true, "", "", "", 0, nullptr},
        {"FailNow", "Fail Now", CAT_FLOW, true, "", "", "", 0, nullptr},
        {"CheckOutcome", "Check Condition", CAT_FLOW, true, "Success;Fail;", "B:Condition;", "", 0, nullptr},
        {"InCone", "Is in Cone", CAT_LOGIC, false, "", "O:Target;N:Degrees;", "B:Result;", 0, nullptr},
        {"LineOfSight", "Has Line of Sight", CAT_LOGIC, false, "", "O:Target;", "B:Result;", 0, nullptr},
        {"InsideArea", "Is Inside Area", CAT_LOGIC, false, "", "V:Center;V:Size;", "B:Result;", 0, nullptr},
        {"CountNearby", "Count Nearby", CAT_LOGIC, false, "", "N:Radius;T:Tag;", "N:Count;", 0, nullptr},
        {"NearestObject", "Get Nearest Object", CAT_DATA, false, "", "N:Radius;T:Tag;", "O:Object;", 0, nullptr},
        {"FarthestObject", "Get Farthest Object", CAT_DATA, false, "", "N:Radius;T:Tag;", "O:Object;", 0, nullptr},
        {"SortByDistance", "Sort by Distance", CAT_LOGIC, false, "", "L:List;", "L:Sorted;", 0, nullptr},
        {"WhenChanged", "When Value Changes", CAT_FLOW, true, ";", "A:Value;", "", 0, nullptr},
        {"DoUnless", "Run Unless", CAT_FLOW, true, "Then;Skipped;", "B:Condition;B:Unless;", "", 0, nullptr},
        {"RememberValue", "Remember Value", CAT_ACTION, true, ";", "T:Name;A:Value;", "", 0, nullptr},
        {"RecallValue", "Get Remembered Value", CAT_DATA, false, "", "T:Name;", "A:Value;", 0, nullptr},
        {"HealthEmpty", "When Health Runs Out", CAT_FLOW, true, ";", "", "", 0, nullptr},
        {"HealthFull", "When Health is Full", CAT_FLOW, true, ";", "", "", 0, nullptr},
        {"AddBuff", "Add Timed Buff", CAT_ACTION, true, ";", "N:Base;N:Add;N:Multiply;N:Seconds;", "N:Current;", 0, nullptr},
        {"AdvanceObjective", "Advance Objective", CAT_ACTION, true, "Each;Completed;", "N:Steps;B:Reset;", "N:Progress;", 0, nullptr},
        {"AssertThis", "Assert This", CAT_ACTION, true, ";", "B:Condition;T:Message;", "", 0, nullptr},
        {"LogOnce", "Log Once", CAT_ACTION, true, ";", "A:Value;B:Reset;", "", 0, nullptr},
        {"DrawDebugLine", "Draw Debug Line", CAT_ACTION, true, ";", "V:From;V:To;", "", 0, nullptr},
#include "okay/VisualScript/library_rows.inc"
#include "okay/VisualScript/gplib_rows.inc"
        // --- Tweens, springs and eases (the engine's Tween / Spring / Easing code) ---
        {"EaseCurve", "Ease With Curve", CAT_MATH, false, "", "N:Time;", "N:Value;", 1, "ease (OutBack, cubic-bezier(..), steps(4))"},
        {"SpringStep", "Spring Step", CAT_MATH, true, ";", "N:Target;N:Stiffness;N:Damping;", "N:Value;N:Velocity;", 1, "start value (blank: first target)"},
        {"TweenMove", "Tween Move", CAT_ACTION, true, ";", "N:X;N:Y;N:Z;N:Seconds;T:Ease;", "", 1, "tag"},
        {"TweenMoveSpeed", "Tween Move By Speed", CAT_ACTION, true, ";", "N:X;N:Y;N:Z;N:Speed;T:Ease;", "", 1, "tag"},
        {"TweenKillTag", "Kill Tweens With Tag", CAT_ACTION, true, ";", "B:Complete;", "N:Count;", 1, "tag"},
        {"TweenPauseTag", "Pause Tweens With Tag", CAT_ACTION, true, ";", "", "N:Count;", 1, "tag"},
        {"TweenPlayTag", "Play Tweens With Tag", CAT_ACTION, true, ";", "", "N:Count;", 1, "tag"},
        // --- Flow: loops, gates, switches ---
        {"ForLoop", "For Loop", CAT_FLOW, true, "Body;Done;", "N:First;N:Last;", "N:Index;", 0, nullptr},
        {"Repeat", "Repeat N", CAT_FLOW, true, "Body;", "", "", 1, "count"},
        {"FlipFlop", "Flip-Flop", CAT_FLOW, true, "First;Second;", "", "", 0, nullptr},
        {"Gate", "Gate", CAT_FLOW, true, ";", "B:Open;", "", 0, nullptr},
        {"DoN", "Do N Times", CAT_FLOW, true, ";", "B:Reset;", "N:Count;", 1, "N"},
        {"SwitchInt", "Switch (int)", CAT_FLOW, true, "Zero;One;Two;Default;", "N:Value;", "", 0, nullptr},
        {"SwitchString", "Switch (name)", CAT_FLOW, true, "Case One;Case Two;Case Three;Case Four;Default;", "A:Value;", "", 1, "cases, comma separated"},
        {"SwitchCases", "Switch (cases)", CAT_FLOW, true, "Case One;Case Two;Case Three;Case Four;Default;", "N:Value;", "", 1, "numbers, comma separated"},
        {"LatchGate", "Latch Gate", CAT_FLOW, true, "Exit;", "B:Open;B:Close;B:Toggle;", "B:Is Open;", 1, "open to start open"},
        {"Toggle", "Toggle Var", CAT_VAR, true, ";", "", "", 1, "name"},
        // --- Math ---
        {"RandomInt", "Random Int", CAT_MATH, false, "", "N:Min;N:Max;", "N:Out;", 0, nullptr},
        {"Ceil", "Ceil", CAT_MATH, false, "", "N:In;", "N:Out;", 0, nullptr},
        {"Frac", "Fraction", CAT_MATH, false, "", "N:In;", "N:Out;", 0, nullptr},
        {"OneMinus", "One Minus", CAT_MATH, false, "", "N:In;", "N:Out;", 0, nullptr},
        {"Saturate", "Clamp 0-1", CAT_MATH, false, "", "N:In;", "N:Out;", 0, nullptr},
        {"Asin", "Asin", CAT_MATH, false, "", "N:In;", "N:Rad;", 0, nullptr},
        {"Acos", "Acos", CAT_MATH, false, "", "N:In;", "N:Rad;", 0, nullptr},
        {"Deg2Rad", "Deg to Rad", CAT_MATH, false, "", "N:Deg;", "N:Rad;", 0, nullptr},
        {"Rad2Deg", "Rad to Deg", CAT_MATH, false, "", "N:Rad;", "N:Deg;", 0, nullptr},
        {"Vec3Cross", "Vec3 Cross", CAT_MATH, false, "", "V:A;V:B;", "V:Vec3;", 0, nullptr},
        {"Vec3Lerp", "Vec3 Lerp", CAT_MATH, false, "", "V:A;V:B;N:T;", "V:Vec3;", 0, nullptr},
        {"Vec3Negate", "Vec3 Negate", CAT_MATH, false, "", "V:Vec;", "V:Vec3;", 0, nullptr},
        // --- Transform (3D) ---
        {"ForwardVector", "Forward Vector", CAT_XFORM, false, "", "", "V:Vec3;", 0, nullptr},
        {"RightVector", "Right Vector", CAT_XFORM, false, "", "", "V:Vec3;", 0, nullptr},
        {"UpVector", "Up Vector", CAT_XFORM, false, "", "", "V:Vec3;", 0, nullptr},
        {"GetScale", "Get Scale", CAT_XFORM, false, "", "", "V:Scale;", 0, nullptr},
        {"GetRotation", "Get Rotation", CAT_XFORM, false, "", "", "V:Euler;", 0, nullptr},
        {"SetPositionVec", "Set Position (Vec3)", CAT_XFORM, true, ";", "V:Pos;", "", 0, nullptr},
        {"MoveBy", "Move By (Vec3)", CAT_XFORM, true, ";", "V:Offset;", "", 0, nullptr},
        {"Rotate3", "Rotate (3D)", CAT_XFORM, true, ";", "N:X;N:Y;N:Z;", "", 0, nullptr},
        {"SetRotation3", "Set Rotation (3D)", CAT_XFORM, true, ";", "N:X;N:Y;N:Z;", "", 0, nullptr},
        // --- Actions ---
        {"SetColor", "Set Color", CAT_ACTION, true, ";", "N:R;N:G;N:B;N:A;", "", 0, nullptr},
        {"PlayClip", "Play Clip", CAT_ACTION, true, ";", "", "", 1, "clip name", true},
        {"PlayAction", "Play Action", CAT_ACTION, true, ";", "N:Blend;", "", 1, "action"},
        {"IsInAction", "Is In Action", CAT_DATA, false, "", "", "B:In Action;", 0, nullptr},
        {"Die", "Die", CAT_ACTION, true, ";", "", "", 1, "forward / back / left / right"},
        {"Revive", "Revive", CAT_ACTION, true, ";", "", "", 0, nullptr},
        {"Dive", "Dive", CAT_ACTION, true, ";", "", "", 0, nullptr},
        {"Sit", "Sit", CAT_ACTION, true, ";", "", "", 1, "seat name, ground, knees, chair"},
        {"StandUp", "Stand Up", CAT_ACTION, true, ";", "", "", 0, nullptr},
        {"IsSitting", "Is Sitting", CAT_DATA, false, "", "", "B:Sitting;", 0, nullptr},
        {"Interact", "Interact", CAT_ACTION, true, ";", "", "", 0, nullptr},
        {"SeatPrompt", "Seat Prompt", CAT_DATA, false, "", "", "T:Prompt;", 0, nullptr},
        {"HitReact", "Hit React", CAT_ACTION, true, ";", "B:Heavy;", "", 1, "forward / back / left / right"},
        {"Roll", "Roll", CAT_ACTION, true, ";", "", "", 1, "forward / back / left / right"},
        {"Dodge", "Dodge", CAT_ACTION, true, ";", "", "", 1, "forward / back / left / right"},
        {"Vault", "Vault", CAT_ACTION, true, ";", "", "", 0, nullptr},
        {"Mantle", "Mantle", CAT_ACTION, true, ";", "", "", 0, nullptr},
        {"LedgeGrab", "Ledge Grab", CAT_ACTION, true, ";", "", "", 0, nullptr},
        {"ClimbUp", "Climb Up", CAT_ACTION, true, ";", "", "", 0, nullptr},
        {"LetGo", "Let Go", CAT_ACTION, true, ";", "", "", 0, nullptr},
        {"IsHanging", "Is Hanging", CAT_DATA, false, "", "", "B:Hanging;", 0, nullptr},
        {"Shimmy", "Shimmy", CAT_ACTION, true, ";", "N:Amount;", "", 0, nullptr},
        {"SetTimeScale", "Set Time Scale", CAT_ACTION, true, ";", "N:Scale;", "", 0, nullptr},
        {"SetBlendShape", "Set Blend Shape", CAT_ACTION, true, ";", "N:Weight;", "", 1, "shape name"},
        {"GetBlendShape", "Blend Shape", CAT_DATA, false, "", "", "N:Weight;", 1, "shape name"},
        // --- Input / engine ---
        {"Raycast", "Raycast 2D", CAT_INPUT, false, "", "N:Origin X;N:Origin Y;N:Dir X;N:Dir Y;N:Max Dist;", "B:Hit;", 0, nullptr},
        {"MouseWheel", "Mouse Wheel", CAT_INPUT, false, "", "", "N:Delta;", 0, nullptr},
        {"TimeScale", "Time Scale", CAT_INPUT, false, "", "", "N:Scale;", 0, nullptr},
        {"FrameCount", "Frame Count", CAT_INPUT, false, "", "", "N:Frame;", 0, nullptr},
        // --- Multiplayer ---
        {"NetHost", "Host Game", CAT_NET, true, ";", "", "", 1, "port (45000)"},
        {"NetJoin", "Join Game", CAT_NET, true, ";", "", "", 1, "host [port]"},
        {"NetDisconnect", "Disconnect", CAT_NET, true, ";", "", "", 0, nullptr},
        {"NetConnected", "Is Connected", CAT_NET, false, "", "", "B:Bool;", 0, nullptr},
        {"NetIsServer", "Is Host", CAT_NET, false, "", "", "B:Bool;", 0, nullptr},
        {"NetIsClient", "Is Client", CAT_NET, false, "", "", "B:Bool;", 0, nullptr},
        {"NetPeers", "Peer Count", CAT_NET, false, "", "", "N:Count;", 0, nullptr},
        {"NetId", "My Player Id", CAT_NET, false, "", "", "N:Id;", 0, nullptr},
        {"NetSend", "Send Message", CAT_NET, true, ";", "A:Data;", "", 1, "channel"},
        {"NetSetVar", "Set Net Var", CAT_NET, true, ";", "A:Value;", "", 1, "name"},
        {"NetGetVar", "Get Net Var", CAT_NET, false, "", "", "A:Value;", 1, "name"},
        {"NetChat", "Send Chat", CAT_NET, true, ";", "T:Text;", "", 0, nullptr},
        {"NetRpc", "Call RPC", CAT_NET, true, ";", "A:Data;", "", 1, "rpc name"},
        {"NetSpawnOwned", "Net Spawn", CAT_NET, true, ";", "", "", 1, "prefab"},
        {"NetDespawn", "Net Despawn", CAT_NET, true, ";", "T:Net Id;", "", 0, nullptr},
        {"NetReady", "Set Ready", CAT_NET, true, ";", "B:Ready;", "", 0, nullptr},
        {"NetStartMatch", "Start Match", CAT_NET, true, ";", "", "", 0, nullptr},
        {"NetMatchStarted", "Match Started", CAT_NET, false, "", "", "B:Bool;", 0, nullptr},
        {"NetAllReady", "All Ready", CAT_NET, false, "", "", "B:Bool;", 0, nullptr},
        {"NetObjRpc", "Call Object RPC", CAT_NET, true, ";", "A:Data;", "", 1, "rpc name"},
        {"SyncVarSet", "Set Sync Var", CAT_NET, true, ";", "A:Value;", "", 1, "name"},
        {"SyncVarGet", "Get Sync Var", CAT_NET, false, "", "", "A:Value;", 1, "name"},
        {"OnNetRpc", "On Object RPC", CAT_NET, false, ";", "", "A:Value;", 1, "rpc name"},
        // The easy layer: the same on the host and every client.
        {"NetHostOrJoin", "Host or Join", CAT_NET, true, ";", "", "", 1, "port (45000)"},
        {"OnPlayerJoined", "On Player Joined", CAT_NET, false, ";", "", "", 0, nullptr},
        {"OnPlayerLeft", "On Player Left", CAT_NET, false, ";", "", "", 0, nullptr},
        {"NetSendEvent", "Send Network Event", CAT_NET, true, ";", "A:Data;", "", 1, "event name"},
        {"NetHostOnline", "Host Online", CAT_NET, true, ";", "T:Room;", "T:Room Code;", 0, nullptr},
        {"NetJoinCode", "Join By Code", CAT_NET, true, ";", "T:Room;", "", 0, nullptr},
        {"OnNetworkEvent", "On Network Event", CAT_NET, false, ";", "", "A:Data;", 1, "event name"},
        {"NetEventSender", "Event Sender", CAT_NET, false, "", "", "N:Player Id;", 0, nullptr},
        {"NetPlayerCount", "Player Count", CAT_NET, false, "", "", "N:Count;", 0, nullptr},
        {"NetPlayerIdAt", "Player Id At", CAT_NET, false, "", "N:Index;", "N:Id;", 0, nullptr},
        {"NetPlayerName", "Player Name", CAT_NET, false, "", "N:Player Id;", "T:Name;", 0, nullptr},
        {"NetLastError", "Network Error", CAT_NET, false, "", "", "T:Text;", 0, nullptr},
        {"NetTime", "Network Time", CAT_NET, false, "", "", "N:Seconds;", 0, nullptr},
        {"NetPing", "Ping", CAT_NET, false, "", "", "N:Ms;", 0, nullptr},
        {"NetIsMine", "Is Mine", CAT_NET, false, "", "", "B:Bool;", 0, nullptr},
        {"NetIsPredicted", "Is Locally Predicted", CAT_NET, false, "", "", "B:Bool;", 0, nullptr},
        {"NetGiveOwnership", "Give Ownership", CAT_NET, true, ";", "N:Player Id;", "", 0, nullptr},
        {"NetRequestOwnership", "Request Ownership", CAT_NET, true, ";", "", "", 0, nullptr},
        {"NetOwner", "Owner", CAT_NET, false, "", "", "N:Player Id;", 0, nullptr},
        {"NetStats", "Network Stats", CAT_NET, false, "", "", "N:Ping ms;N:Loss %;N:In B/s;N:Out B/s;", 0, nullptr},
        {"OnOwnershipChanged", "On Ownership Changed", CAT_NET, false, ";", "", "", 0, nullptr},
        {"NetSimulate", "Simulate Bad Network", CAT_NET, true, ";", "N:Latency ms;N:Jitter ms;N:Loss %;", "", 0, nullptr},
        {"NetShowStats", "Show Network Stats", CAT_NET, true, ";", "B:Show;", "", 0, nullptr},
        {"OnHostMigrated", "On Host Migrated", CAT_NET, false, ";", "", "", 0, nullptr},
        {"NetMigrating", "Is Migrating", CAT_NET, false, "", "", "B:Bool;", 0, nullptr},
        {"SteamName", "Steam Name", CAT_NET, false, "", "", "T:Name;", 0, nullptr},
        {"SteamIsUnlocked", "Achievement Unlocked", CAT_NET, false, "", "", "B:Bool;", 1, "achievement id"},
        {"SteamUnlock", "Unlock Achievement", CAT_NET, true, ";", "", "", 1, "achievement id"},
        {"SteamGetStat", "Get Steam Stat", CAT_NET, false, "", "", "N:Value;", 1, "stat"},
        {"SteamSetStat", "Set Steam Stat", CAT_NET, true, ";", "N:Value;", "", 1, "stat"},
        {"SteamStore", "Store Stats", CAT_NET, true, ";", "", "", 0, nullptr},
        {"SteamLeaderboard", "Submit Score", CAT_NET, true, ";", "N:Score;", "", 1, "leaderboard"},
        // ---- Fourth wave ----
        // Events: keys, timers, custom events between objects, exits, hover.
        {"OnKey", "On Key Pressed", CAT_EVENT, false, ";", "", "", 1, "key"},
        {"OnKeyUp", "On Key Released", CAT_EVENT, false, ";", "", "", 1, "key"},
        {"OnTimer", "On Timer", CAT_EVENT, false, ";", "", "", 1, "every N seconds"},
        {"OnEvent", "On Custom Event", CAT_EVENT, false, ";", "", "A:Value;", 1, "event name"},
        {"OnCollisionExit", "On Collision Exit", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"OnOverlapEnd", "On Area Left", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"OnMouseEnter", "On Mouse Enter", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"OnMouseDown", "On Mouse Down", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"OnMouseUp", "On Mouse Up", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"OnMouseOver", "On Mouse Over", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"OnCollisionStay", "On Collision Stay", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"OnLateUpdate", "On Late Update", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"OnFixedUpdate", "On Fixed Update", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"OnEnable", "On Enable", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"OnDisable", "On Disable", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"OnDestroy", "On Destroy", CAT_EVENT, false, ";", "", "", 0, nullptr},
        // The Actions step library as nodes (the arg is the encoded step / steps).
        {"Action", "Action", CAT_ACTION, true, ";", "", "", 3, nullptr},
        {"Actions", "Action Steps", CAT_ACTION, true, ";", "", "", 4, nullptr},
        {"Condition", "Check", CAT_LOGIC, true, "True;False;", "", "", 5, nullptr},
        {"Delay", "Delay (s)", CAT_FLOW, true, ";", "", "", 1, "seconds"},
        {"OnMouseExit", "On Mouse Exit", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"SendEvent", "Send Event", CAT_ACTION, true, ";", "O:Target;A:Value;", "", 1, "event name"},
        {"BroadcastEvent", "Broadcast Event", CAT_ACTION, true, ";", "A:Value;", "", 1, "event name"},
        {"EventValue", "Event Value", CAT_DATA, false, "", "", "A:Value;", 0, nullptr},
        {"EventName", "Event Name", CAT_DATA, false, "", "", "T:Name;", 0, nullptr},
        // In-game build mode (the player's Build Mode component) and logic links.
        {"OnObjectPlaced", "On Object Placed", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"OnObjectRemoved", "On Object Removed", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"OnLogicSignal", "On Logic Signal", CAT_EVENT, false, ";", "", "", 0, nullptr},
        // Inventory (Event Name = the item / slot / recipe, Event Value = the count / item).
        {"OnItemAdded", "On Item Added", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"OnItemRemoved", "On Item Removed", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"OnInventoryFull", "On Inventory Full", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"OnItemUsed", "On Item Used", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"OnEquip", "On Equip", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"OnCraft", "On Craft", CAT_EVENT, false, ";", "", "", 0, nullptr},
        // Cutscenes (a Sequence Player plays a .okayseq; Event Name = the event).
        {"OnSequenceEvent", "On Sequence Event", CAT_EVENT, false, ";", "", "", 1, "event (blank = any)"},
        {"PlaySequence", "Play Sequence", CAT_ACTION, true, ";", "", "", 1, "name"},
        {"StopSequence", "Stop Sequence", CAT_ACTION, true, ";", "", "", 0, nullptr},
        // Dialogue, story variables and quests (Event Name = the event / quest id, Event Value = the objective / count).
        {"StartDialogue", "Start Dialogue", CAT_ACTION, true, ";", "", "", 1, "object / graph name"},
        {"OnDialogueEvent", "On Dialogue Event", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"OnDialogueEnd", "On Dialogue End", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"SetStoryVar", "Set Story Var", CAT_VAR, true, ";", "A:Value;", "", 1, "variable"},
        {"GetStoryVar", "Get Story Var", CAT_VAR, false, "", "", "A:Value;", 1, "variable"},
        {"StartQuest", "Start Quest", CAT_ACTION, true, ";", "", "", 1, "quest id"},
        {"CompleteObjective", "Complete Objective", CAT_ACTION, true, ";", "N:Index;", "", 1, "quest id"},
        {"QuestState", "Quest State", CAT_DATA, false, "", "", "T:State;", 1, "quest id"},
        {"OnQuestStarted", "On Quest Started", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"OnQuestCompleted", "On Quest Completed", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"OnQuestFailed", "On Quest Failed", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"OnObjectiveCompleted", "On Objective Completed", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"OnQuestEvent", "On Quest Event", CAT_EVENT, false, ";", "", "", 0, nullptr},
        // Anti-cheat (server; needs an Anti-Cheat Config in the scene).
        {"OnCheatDetected", "On Cheat Detected", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"OnValidateRpc", "On Validate Rpc", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"RejectRpc", "Reject Rpc", CAT_ACTION, true, ";", "", "", 0, nullptr},
        {"OnValidateHit", "On Validate Hit", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"RejectHit", "Reject Hit", CAT_ACTION, true, ";", "", "", 0, nullptr},
        {"ServerBudget", "Server Budget", CAT_ACTION, true, ";", "N:Player;N:Add;", "N:Left;", 1, "rpc name"},
        {"EnterBuildMode", "Enter Build Mode", CAT_ACTION, true, ";", "", "", 0, nullptr},
        {"ExitBuildMode", "Exit Build Mode", CAT_ACTION, true, ";", "", "", 0, nullptr},
        {"InBuildMode", "In Build Mode?", CAT_DATA, false, "", "", "B:Bool;", 0, nullptr},
        {"SetBuildPalette", "Set Build Palette", CAT_ACTION, true, ";", "", "", 1, "Name=prefab|icon, ..."},
        {"SaveCreation", "Save Creation", CAT_ACTION, true, ";", "", "B:Saved;", 1, "creation name"},
        {"LoadCreation", "Load Creation", CAT_ACTION, true, ";", "", "B:Loaded;", 1, "creation name"},
        {"AddItem", "Add Item", CAT_ACTION, true, ";", "N:Count;", "N:Left;", 1, "item"},
        {"RemoveItem", "Remove Item", CAT_ACTION, true, ";", "N:Count;", "B:Removed;", 1, "item"},
        {"HasItem", "Has Item?", CAT_DATA, false, "", "N:Count;", "B:Bool;", 1, "item"},
        {"ItemCount", "Item Count", CAT_DATA, false, "", "", "N:Count;", 1, "item"},
        {"EquipItem", "Equip", CAT_ACTION, true, ";", "T:Slot;", "B:Equipped;", 1, "item"},
        {"CraftItem", "Craft", CAT_ACTION, true, ";", "N:Times;", "B:Crafted;", 1, "recipe output item"},
        {"LootRoll", "Loot Roll", CAT_ACTION, true, ";", "", "N:Rolled;", 1, "loot table"},
        {"SpawnPickup", "Spawn Pickup", CAT_ACTION, true, ";", "N:Count;N:X;N:Y;N:Z;", "T:Name;", 1, "item"},
        {"SwingWeapon", "Swing Weapon", CAT_ACTION, true, ";", "", "B:Swung;", 0, nullptr},
        {"FireWeapon", "Fire Weapon", CAT_ACTION, true, ";", "", "B:Fired;", 0, nullptr},
        {"ReloadWeapon", "Reload Weapon", CAT_ACTION, true, ";", "", "B:Started;", 0, nullptr},
        {"WeaponAmmo", "Get Ammo", CAT_DATA, false, "", "", "N:Rounds;", 0, nullptr},
        {"SetWeapon", "Set Weapon", CAT_ACTION, true, ";", "", "B:Set;", 1, "weapon"},
        // Other objects' variables, save / load.
        {"SetObjectVar", "Set Object Var", CAT_VAR, true, ";", "O:Target;A:Value;", "", 1, "variable"},
        {"GetObjectVar", "Get Object Var", CAT_VAR, false, "", "O:Target;", "A:Value;", 1, "variable"},
        {"SaveValue", "Save Value", CAT_VAR, true, ";", "A:Value;", "", 1, "key"},
        {"LoadValue", "Load Value", CAT_VAR, false, "", "A:Default;", "A:Value;", 1, "key"},
        // Text.
        {"Format", "Format Text", CAT_DATA, false, "", "A:{0};A:{1};A:{2};", "T:Text;", 1, "Score: {0}"},
        {"Substring", "Substring", CAT_DATA, false, "", "T:Text;N:Start;N:Length;", "T:Text;", 0, nullptr},
        {"Replace", "Replace Text", CAT_DATA, false, "", "T:Text;T:Find;T:With;", "T:Text;", 0, nullptr},
        {"ToNumber", "To Number", CAT_DATA, false, "", "T:Text;", "N:Number;", 0, nullptr},
        {"StartsWith", "Starts With", CAT_DATA, false, "", "T:Text;T:Prefix;", "B:Yes;", 0, nullptr},
        {"EndsWith", "Ends With", CAT_DATA, false, "", "T:Text;T:Suffix;", "B:Yes;", 0, nullptr},
        {"Trim", "Trim Spaces", CAT_DATA, false, "", "T:Text;", "T:Text;", 0, nullptr},
        {"IndexOf", "Index Of", CAT_DATA, false, "", "T:Text;T:Find;", "N:Index;", 0, nullptr},
        // Localization (the project's string table; On Language Changed: Event Name = the new language).
        {"Localize", "Localize", CAT_DATA, false, "", "A:{0};A:{1};A:{2};", "T:Text;", 1, "key"},
        {"GetLanguage", "Get Language", CAT_DATA, false, "", "", "T:Code;", 0, nullptr},
        {"SetLanguage", "Set Language", CAT_ACTION, true, ";", "T:Code;", "", 1, "code (fr, de...)"},
        {"OnLanguageChanged", "On Language Changed", CAT_EVENT, false, ";", "", "", 0, nullptr},
        // The device: the app's pause, low memory, buttons, permission answers, turns and the safe area (okay/Platform/Mobile.hpp).
        {"OnApplicationPause", "On App Paused or Resumed", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"OnLowMemory", "On Low Memory", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"OnDeviceButton", "On Device Button", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"OnPermissionResult", "On Permission Answered", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"OnOrientationChanged", "On Screen Turned", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"OnSafeAreaChanged", "On Safe Area Changed", CAT_EVENT, false, ";", "", "", 0, nullptr},
        // Math.
        {"Noise", "Perlin Noise", CAT_MATH, false, "", "N:X;N:Y;", "N:Value;", 0, nullptr},
        {"Snap", "Snap To Step", CAT_MATH, false, "", "N:Value;N:Step;", "N:Out;", 0, nullptr},
        {"Wrap", "Wrap", CAT_MATH, false, "", "N:Value;N:Min;N:Max;", "N:Out;", 0, nullptr},
        {"Average", "Average", CAT_MATH, false, "", "N:A;N:B;", "N:Out;", 0, nullptr},
        {"Distance2D", "Distance 2D", CAT_MATH, false, "", "N:X1;N:Y1;N:X2;N:Y2;", "N:Distance;", 0, nullptr},
        // Finding + moving objects.
        {"FindWithTag", "Find With Tag", CAT_XFORM, false, "", "", "O:Object;", 1, "tag"},
        {"CountWithTag", "Count With Tag", CAT_XFORM, false, "", "", "N:Count;", 1, "tag"},
        {"NearestWithTag", "Nearest With Tag", CAT_XFORM, false, "", "", "O:Object;", 1, "tag"},
        {"Teleport", "Teleport", CAT_XFORM, true, ";", "N:X;N:Y;N:Z;O:Object;", "", 1, "object (self)"},
        // Game flow.
        {"SetVisible", "Set Visible", CAT_ACTION, true, ";", "B:Visible;", "", 0, nullptr},
        {"PauseGame", "Pause Game", CAT_ACTION, true, ";", "B:Paused;", "", 0, nullptr},
        {"QuitGame", "Quit Game", CAT_ACTION, true, ";", "", "", 0, nullptr},
        {"ShowCursor", "Show Cursor", CAT_INPUT, true, ";", "B:Visible;", "", 0, nullptr},
        {"ChanceBranch", "Random Branch", CAT_FLOW, true, "True;False;", "N:Chance;", "", 0, nullptr},
        {"Counter", "Counter", CAT_FLOW, true, ";", "B:Reset;", "N:Count;", 0, nullptr},
        {"EveryN", "Every N Times", CAT_FLOW, true, ";", "N:Times;", "", 0, nullptr},
        {"ShowUI", "Show UI", CAT_ACTION, true, ";", "", "", 1, "UI object (self)"},
        {"HideUI", "Hide UI", CAT_ACTION, true, ";", "", "", 1, "UI object (self)"},
        // Physics: trigger stay, 3D casts / overlaps (setting = layer list), contact details.
        {"OnOverlapContinue", "On Still in Area", CAT_EVENT, false, ";", "", "", 0, nullptr},
        {"Raycast3D", "Raycast 3D", CAT_INPUT, false, "", "V:Origin;V:Direction;N:Max Dist;B:Ignore Triggers;", "B:Hit;V:Point;V:Normal;N:Distance;O:Object;", 1, "layers (blank = all)"},
        {"SphereCast3D", "Sphere Cast", CAT_INPUT, false, "", "V:Origin;V:Direction;N:Radius;N:Max Dist;", "B:Hit;V:Point;V:Normal;N:Distance;O:Object;", 1, "layers (blank = all)"},
        {"RaycastAll3D", "Raycast All 3D", CAT_INPUT, false, "", "V:Origin;V:Direction;N:Max Dist;", "N:Count;L:Objects;O:Nearest;", 1, "layers (blank = all)"},
        {"OverlapSphere3D", "Overlap Sphere", CAT_INPUT, false, "", "V:Center;N:Radius;", "N:Count;L:Objects;", 1, "layers (blank = all)"},
        {"OverlapBox3D", "Overlap Box", CAT_INPUT, false, "", "V:Center;V:Half Size;", "N:Count;L:Objects;", 1, "layers (blank = all)"},
        {"BoxCast2D", "Box Cast", CAT_INPUT, false, "", "V:Center;V:Flat Half;V:Heading;N:Box Angle;N:Reach;", "B:Hit;V:Point;V:Normal;N:Distance;O:Object;", 1, "layers (blank = all)"},
        {"CapsuleCast2D", "Capsule Cast", CAT_INPUT, false, "", "V:Segment Start;V:Segment End;N:Capsule Radius;V:Heading;N:Reach;", "B:Hit;V:Point;V:Normal;N:Distance;O:Object;", 1, "layers (blank = all)"},
        {"OverlapBox2D", "Overlap Rectangle", CAT_INPUT, false, "", "V:Center;V:Flat Half;N:Box Angle;", "N:Count;L:Objects;", 1, "layers (blank = all)"},
        {"OverlapCapsule2D", "Overlap Capsule", CAT_INPUT, false, "", "V:Segment Start;V:Segment End;N:Capsule Radius;", "N:Count;L:Objects;", 1, "layers (blank = all)"},
        {"AddExplosionForce", "Add Explosion Force", CAT_ACTION, true, ";", "V:Blast Point;N:Blast Force;N:Blast Radius;N:Upward Bias;", "", 0, nullptr},
        {"ContactPoint", "Contact Point", CAT_DATA, false, "", "", "V:Point;", 0, nullptr},
        {"ContactNormal", "Contact Normal", CAT_DATA, false, "", "", "V:Normal;", 0, nullptr},
        {"ImpactSpeed", "Impact Speed", CAT_DATA, false, "", "", "N:Speed;", 0, nullptr},
        // Object references: wire these into any Target / Object input.
        {"Self", "Self", CAT_XFORM, false, "", "", "O:Object;", 0, nullptr},
        {"Other", "Other Object", CAT_XFORM, false, "", "", "O:Object;", 0, nullptr},
        {"FindObject", "Find Object", CAT_XFORM, false, "", "", "O:Object;", 1, "object name"},
        {"GetName", "Get Name", CAT_XFORM, false, "", "", "T:Name;", 0, nullptr},
        {"GetTag", "Get Tag", CAT_XFORM, false, "", "", "T:Tag;", 0, nullptr},
        // Functions: pins come from the Function node's signature (see VsDefFor).
        {"FunctionStart", "Function", CAT_FLOW, false, ";", "", "", 1, "Name(a: Number) -> out: Number"},
        {"Return", "Return", CAT_FLOW, true, "", "", "", 6, nullptr},
        {"CallFunction", "Call Function", CAT_FLOW, true, ";", "", "", 6, nullptr},
        {"SetLocal", "Set Local", CAT_VAR, true, ";", "A:Value;", "", 1, "name"},
        {"GetLocal", "Get Local", CAT_VAR, false, "", "", "A:Value;", 1, "name"},
        // Loops (Break / Continue act on the loop whose Body runs them).
        {"While", "While", CAT_FLOW, true, "Body;Done;", "B:Condition;", "", 0, nullptr},
        {"ForEach", "For Each", CAT_FLOW, true, "Body;Done;", "L:List;", "A:Item;N:Index;", 0, nullptr},
        {"ForEachMap", "For Each Map", CAT_FLOW, true, "Body;Done;", "M:Map;", "T:Key;A:Value;", 0, nullptr},
        {"Break", "Break", CAT_FLOW, true, "", "", "", 0, nullptr},
        {"Continue", "Continue", CAT_FLOW, true, "", "", "", 0, nullptr},
        // Lists
        {"NewList", "New List", CAT_DATA, false, "", "", "L:List;", 1, "item type (optional)"},
        {"NewMap", "New Map", CAT_DATA, false, "", "", "M:Map;", 1, "item type (optional)"},
        {"MapSet", "Map Set", CAT_DATA, true, ";", "M:Map;T:Key;A:Value;", "", 0, nullptr},
        {"MapRemove", "Map Remove", CAT_DATA, true, ";", "M:Map;T:Key;", "", 0, nullptr},
        {"MapGet", "Map Get", CAT_DATA, false, "", "M:Map;T:Key;", "A:Value;B:Found;", 0, nullptr},
        {"MapHas", "Map Has", CAT_DATA, false, "", "M:Map;T:Key;", "B:Yes;", 0, nullptr},
        {"MapKeys", "Map Keys", CAT_DATA, false, "", "M:Map;", "L:Keys;", 0, nullptr},
        {"MapValues", "Map Values", CAT_DATA, false, "", "M:Map;", "L:Values;", 0, nullptr},
        {"ListAdd", "List Add", CAT_DATA, true, ";", "L:List;A:Item;", "", 0, nullptr},
        {"ListRemoveAt", "List Remove At", CAT_DATA, true, ";", "L:List;N:Index;", "", 0, nullptr},
        {"ListGet", "List Get", CAT_DATA, false, "", "L:List;N:Index;", "A:Item;", 0, nullptr},
        {"ListLength", "List Length", CAT_DATA, false, "", "L:List;", "N:Count;", 0, nullptr},
        {"ListContains", "List Contains", CAT_DATA, false, "", "L:List;A:Item;", "B:Bool;", 0, nullptr},
        {"ListInsert", "List Insert", CAT_DATA, true, ";", "L:List;N:Index;A:Item;", "", 0, nullptr},
        {"ListSet", "List Set", CAT_DATA, true, ";", "L:List;N:Index;A:Item;", "", 0, nullptr},
        {"ListFind", "List Find", CAT_DATA, false, "", "L:List;A:Item;", "N:Index;B:Found;", 0, nullptr},
        {"ListRemoveItem", "List Remove Item", CAT_DATA, true, ";", "L:List;A:Item;", "B:Removed;", 0, nullptr},
        {"ListSort", "List Sort", CAT_DATA, true, ";", "L:List;B:Descending;", "", 0, nullptr},
        {"ListReverse", "List Reverse", CAT_DATA, true, ";", "L:List;", "", 0, nullptr},
        {"ListClear", "List Clear", CAT_DATA, true, ";", "L:List;", "", 0, nullptr},
        {"ListCopy", "List Copy", CAT_DATA, false, "", "L:List;B:Deep;", "L:Copy;", 0, nullptr},
        {"MapClear", "Map Clear", CAT_DATA, true, ";", "M:Map;", "", 0, nullptr},
        {"MapCount", "Map Count", CAT_DATA, false, "", "M:Map;", "N:Count;", 0, nullptr},
        {"MapCopy", "Map Copy", CAT_DATA, false, "", "M:Map;B:Deep;", "M:Copy;", 0, nullptr},
        {"ListAppend", "List Append", CAT_DATA, true, ";", "L:List;L:Other;", "", 0, nullptr},
        {"ListSlice", "List Slice", CAT_DATA, false, "", "L:List;N:Start;N:Count;", "L:Slice;", 0, nullptr},
        {"ListPop", "List Pop", CAT_DATA, true, ";", "L:List;", "A:Item;B:Popped;", 0, nullptr},
        {"MapGetOr", "Map Get Or", CAT_DATA, false, "", "M:Map;T:Key;A:Default;", "A:Value;", 0, nullptr},
        {"MapMerge", "Map Merge", CAT_DATA, true, ";", "M:Into;M:From;", "", 0, nullptr},
        {"StructNew", "New Struct", CAT_DATA, false, "", "", "M:Struct;", 1, "struct name"},
        {"StructGet", "Get Field", CAT_DATA, false, "", "M:Struct;", "A:Value;", 1, "field"},
        {"StructSet", "Set Field", CAT_DATA, true, ";", "M:Struct;A:Value;", "", 1, "field"},
        {"MakeColor", "Make Color", CAT_DATA, false, "", "N:R;N:G;N:B;N:A;", "C:Color;", 0, nullptr},
        {"SplitColor", "Split Color", CAT_DATA, false, "", "C:Color;", "N:R;N:G;N:B;N:A;", 0, nullptr},
        {"AllWithTag", "All With Tag", CAT_XFORM, false, "", "", "L:Objects;", 1, "tag"},
        // Scene variables (every graph in the scene) and global ones (kept across scene loads).
        {"GetSceneVar", "Get Scene Var", CAT_VAR, false, "", "", "A:Value;", 1, "name"},
        {"SetSceneVar", "Set Scene Var", CAT_VAR, true, ";", "A:Value;", "", 1, "name"},
        {"AddSceneVar", "Add Scene Var", CAT_VAR, true, ";", "N:Amount;", "", 1, "name"},
        {"GetGlobalVar", "Get Global Var", CAT_VAR, false, "", "", "A:Value;", 1, "name"},
        {"SetGlobalVar", "Set Global Var", CAT_VAR, true, ";", "A:Value;", "", 1, "name"},
        {"AddGlobalVar", "Add Global Var", CAT_VAR, true, ";", "N:Amount;", "", 1, "name"},
        // Variable Changed events: the new Value and the Old one.
        {"OnVarChanged", "On Var Changed", CAT_EVENT, false, ";", "", "A:Value;A:Previous;", 1, "variable"},
        {"OnSceneVarChanged", "On Scene Var Changed", CAT_EVENT, false, ";", "", "A:Value;A:Previous;", 1, "variable"},
        {"OnGlobalVarChanged", "On Global Var Changed", CAT_EVENT, false, ";", "", "A:Value;A:Previous;", 1, "variable"},
        {"IsValid", "Is Valid", CAT_LOGIC, false, "", "A:Value;", "B:Yes;", 0, nullptr},
        {"CallScript", "Call Script", CAT_ACTION, true, ";", "A:Argument;", "A:Result;", 1, "function"},
        {"RunGraph", "Run Graph", CAT_FLOW, true, ";", "", "", 1, "file.okayvs or file|Event"},
};

/// A row's pins: one (type, required, label) per "L!:label;" piece. False when the text is not in that shape.
bool ParsePins(const char* text, std::vector<BlockPin>& out) {
    std::string_view s = text ? text : "";
    while (!s.empty()) {
        const std::size_t end = s.find(';');
        if (end == std::string_view::npos || end < 2) return false;
        std::string_view piece = s.substr(0, end);
        BlockPin p;
        p.type = static_cast<PinType>(piece[0]);
        std::size_t at = 1;
        if (piece[at] == '!') { p.required = true; ++at; }
        if (at >= piece.size() || piece[at] != ':') return false;
        p.label = std::string(piece.substr(at + 1));
        out.push_back(std::move(p));
        s.remove_prefix(end + 1);
    }
    return true;
}
std::vector<std::string> ParseExits(const char* text) {
    std::vector<std::string> out;
    std::string_view s = text ? text : "";
    while (!s.empty()) {
        const std::size_t end = s.find(';');
        if (end == std::string_view::npos) { out.emplace_back(s); break; }
        out.emplace_back(s.substr(0, end));
        s.remove_prefix(end + 1);
    }
    return out;
}
std::string Letters(const std::vector<BlockPin>& pins) {
    std::string s;
    for (const BlockPin& p : pins) s += static_cast<char>(p.type);
    return s;
}
struct Tables {
    std::vector<BlockInfo> blocks;                                   // table order
    std::unordered_map<std::string, std::size_t> blockIndex;
    std::unordered_map<std::string, NodeSignature> sigs;
};
const Tables& AllTables() {
    static const Tables t = [] {
        Tables m;
        m.blocks.reserve(std::size(kRows) + QuickBlocks().size());
        for (const Row& r : kRows) {
            BlockInfo b;
            b.type = r.type; b.title = r.title ? r.title : r.type; b.cat = r.cat; b.execIn = r.execIn;
            b.exits = ParseExits(r.exits);
            if (!ParsePins(r.ins, b.ins) || !ParsePins(r.outs, b.outs))
                std::fprintf(stderr, "Visual Script: the block table's row for %s is not readable\n", r.type);
            const int tp = TargetPinFor(r.type);
            if (tp >= 0 && tp == (int)b.ins.size()) b.ins.push_back({"Target", PinType::Object, false});
            b.param = r.param; b.paramHint = r.hint ? r.hint : ""; b.argRequired = r.argRequired;
            m.sigs.emplace(b.type, NodeSignature{b.execIn, Letters(b.ins), Letters(b.outs)});
            m.blockIndex.emplace(b.type, m.blocks.size());
            m.blocks.push_back(std::move(b));
        }
        // Quick blocks: typed fields only (any value), flow in when they have it. No data output.
        for (const QuickBlock& q : QuickBlocks()) {
            BlockInfo b;
            b.type = q.type; b.title = q.title; b.cat = CAT_ACTION; b.execIn = q.flowIn; b.quick = true;
            if (q.thenOut) b.exits.push_back("Then do");
            for (const QbField& f : QbAllFields(q)) b.ins.push_back({f.name, PinType::Any, false});
            m.sigs.emplace(b.type, NodeSignature{b.execIn, Letters(b.ins), ""});
            if (m.blockIndex.emplace(b.type, m.blocks.size()).second) m.blocks.push_back(std::move(b));
        }
        return m;
    }();
    return t;
}
const std::unordered_map<std::string, NodeSignature>& Table() { return AllTables().sigs; }
} // namespace

const std::vector<BlockInfo>& BlockTable() { return AllTables().blocks; }

const BlockInfo* FindBlock(const std::string& type) {
    const Tables& t = AllTables();
    if (auto it = t.blockIndex.find(type); it != t.blockIndex.end()) return &t.blocks[it->second];
    if (const std::string canon = CanonicalNodeType(type); canon != type) return FindBlock(canon);   // a renamed block
    return nullptr;
}

int PinIndex(const std::string& type, PinSide side, std::string_view label) {
    const BlockInfo* b = FindBlock(type);
    if (!b) return -1;
    if (side == PinSide::Exit) {
        for (std::size_t i = 0; i < b->exits.size(); ++i) if (b->exits[i] == label) return (int)i;
        return -1;
    }
    const std::vector<BlockPin>& pins = side == PinSide::Input ? b->ins : b->outs;
    for (std::size_t i = 0; i < pins.size(); ++i) if (pins[i].label == label) return (int)i;
    return -1;
}

std::vector<std::string> AllNodeTypes() {
    std::vector<std::string> v;
    for (const BlockInfo& b : BlockTable()) v.push_back(b.type);
    for (const VsApiEntry& e : VsApiEntries()) v.push_back(e.type);
    for (const BuiltinNodeInfo& b : BuiltinNodes()) v.push_back(b.type);
    for (const char* t : {"GetProperty","SetProperty","CallMethod","GetComponent","AddComponent",
                          "FindByTag","SendMessage","Broadcast","RunSnippet"})
        v.push_back(t);
    return v;
}

std::string StripEditorRecords(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    std::size_t at = 0;
    while (at < text.size()) {
        std::size_t end = text.find('\n', at);
        end = end == std::string::npos ? text.size() : end + 1;
        std::string_view line(text.data() + at, end - at);
        while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) line.remove_suffix(1);
        if (!IsEditorRecordLine(line)) out.append(text, at, end - at);
        at = end;
    }
    return out;
}

const NodeSignature* SignatureFor(const std::string& type) {
    auto it = Table().find(type);
    if (it != Table().end()) return &it->second;
    // "OnKey:space" spelling of an event node.
    const auto c = type.find(':');
    if (c != std::string::npos) {
        it = Table().find(type.substr(0, c));
        if (it != Table().end()) return &it->second;
    }
    if (const VsApiEntry* e = VsApiFind(type)) return &e->sig;
    if (IsBuiltinNode(type)) return &BuiltinSignature();
    if (const std::string canon = CanonicalNodeType(type); canon != type) return SignatureFor(canon);   // a renamed block
    if (type == "GetProperty") { static const NodeSignature s{true, "TO", "A"}; return &s; }
    if (type == "SetProperty") { static const NodeSignature s{true, "ATO", ""}; return &s; }
    if (type == "CallMethod")  { static const NodeSignature s{true, "AAAAT", "A"}; return &s; }
    if (type == "GetComponent"){ static const NodeSignature s{true, "OT", "OB"}; return &s; }
    if (type == "AddComponent"){ static const NodeSignature s{true, "OT", ""}; return &s; }
    if (type == "FindByTag")   { static const NodeSignature s{false, "T", "O"}; return &s; }
    if (type == "SendMessage") { static const NodeSignature s{true, "TO", ""}; return &s; }
    if (type == "Broadcast")   { static const NodeSignature s{true, "T", ""}; return &s; }
    if (type == "RunSnippet")  { static const NodeSignature s{true, "T", "A"}; return &s; }
    return CustomVsNodeSignature(type);   // a custom node's pins (VsNodeRegistry.hpp), or null
}

PinType ConstType(const std::string& argIn) {
    std::string a = argIn;
    if (a.size() >= 2 && a.front() == '"' && a.back() == '"') return PinType::Text;
    if (a == "true" || a == "false") return PinType::Bool;
    if (a.empty()) return PinType::Number;   // a blank Const is 0
    char* end = nullptr;
    std::strtod(a.c_str(), &end);
    return (end && *end == '\0') ? PinType::Number : PinType::Text;
}

PinType OutputType(const std::string& type, int pin, const std::string& arg) {
    if (type == "Const") return ConstType(arg);
    const NodeSignature* s = SignatureFor(type);
    if (!s || pin < 0 || pin >= (int)s->outs.size()) return PinType::Any;
    return (PinType)s->outs[(std::size_t)pin];
}

PinType InputType(const std::string& type, int pin) {
    const NodeSignature* s = SignatureFor(type);
    if (!s || pin < 0 || pin >= (int)s->ins.size()) return PinType::Any;
    return (PinType)s->ins[(std::size_t)pin];
}

namespace {
bool VarNodeScope(const std::string& type, const char* verb, VarScope& scope) {
    const std::string v = verb;
    if (type == v + "Var") { scope = VarScope::Object; return true; }
    if (type == v + "SceneVar") { scope = VarScope::Scene; return true; }
    if (type == v + "GlobalVar") { scope = VarScope::Global; return true; }
    return false;
}
const VarDecl* FindDeclIn(const std::vector<VarDecl>& decls, const std::string& name, VarScope scope) {
    for (const auto& d : decls) if (d.name == name && d.scope == scope && !d.legacy) return &d;
    return nullptr;
}
} // namespace

PinType DeclOutType(const std::string& type, const std::string& arg, int pin, const std::vector<VarDecl>& decls, PinType* elem) {
    VarScope sc;
    if (pin != 0 || !VarNodeScope(type, "Get", sc)) return PinType::Any;
    const VarDecl* d = FindDeclIn(decls, arg, sc);
    if (!d) return PinType::Any;
    if (elem) *elem = d->type.elem;
    return d->type.base;
}

PinType DeclInType(const std::string& type, const std::string& arg, int pin, const std::vector<VarDecl>& decls) {
    VarScope sc;
    if (pin != 0 || !VarNodeScope(type, "Set", sc)) return PinType::Any;
    const VarDecl* d = FindDeclIn(decls, arg, sc);
    return d ? d->type.base : PinType::Any;
}

bool PinCompatible(PinType from, PinType to) {
    if (from == to || from == PinType::Any || to == PinType::Any) return true;
    if (to == PinType::Text) return true;                                   // everything prints
    if ((from == PinType::Number && to == PinType::Bool) || (from == PinType::Bool && to == PinType::Number)) return true;
    if ((from == PinType::Vec3 && to == PinType::Color) || (from == PinType::Color && to == PinType::Vec3)) return true;   // RGB
    if (from == PinType::Text && to == PinType::Object) return true;        // a name
    if (from == PinType::Text && to == PinType::Color) return true;         // "#rrggbb"
    if (from == PinType::Object && to == PinType::Bool) return true;        // still exists?
    return false;
}

const char* PinTypeName(PinType t) {
    switch (t) {
        case PinType::Any:    return "Any";
        case PinType::Number: return "Number";
        case PinType::Bool:   return "Bool";
        case PinType::Text:   return "Text";
        case PinType::Vec3:   return "Vector3";
        case PinType::Object: return "Object";
        case PinType::List:   return "List";
        case PinType::Map:    return "Map";
        case PinType::Color:  return "Color";
    }
    return "?";
}

std::string ConversionHint(PinType from, PinType to) {
    if (from == PinType::Color && to == PinType::Number) return "use Split Color to get a channel";
    if (from == PinType::Number && to == PinType::Color) return "use Make Color";
    if (from == PinType::Vec3 && to == PinType::Number) return "use Vec X / Vec Y / Vec Z or Vec3 Length";
    if (from == PinType::Number && to == PinType::Vec3) return "use Make Vec3";
    if (from == PinType::Text && to == PinType::Number) return "use To Number";
    if (from == PinType::Text && to == PinType::Bool) return "compare it with Equals, or check Text Length";
    if (from == PinType::Object && (to == PinType::Vec3)) return "use Object Position (or Get Position with this object as Target)";
    if (from == PinType::Object && to == PinType::Number) return "use Distance To, or Get X / Y / Z with this object as Target";
    if (from == PinType::Map && to == PinType::List) return "use Map Keys or Map Values";
    if (from == PinType::List && to == PinType::Map) return "build a map with New Map and Map Set";
    if (from == PinType::List && to == PinType::Number) return "use the Count output";
    if (from == PinType::List && to == PinType::Object) return "use the Nearest output";
    if (to == PinType::Object) return "wire an object (Self, Other Object, Find Object, Spawn...) or type a name";
    return "";
}

// ---- Function signatures ------------------------------------------------------
namespace {
std::string Trim(std::string s) {
    while (!s.empty() && std::isspace((unsigned char)s.front())) s.erase(s.begin());
    while (!s.empty() && std::isspace((unsigned char)s.back())) s.pop_back();
    return s;
}
bool ValidName(const std::string& s) {
    if (s.empty() || !(std::isalpha((unsigned char)s[0]) || s[0] == '_')) return false;
    for (char c : s) if (!(std::isalnum((unsigned char)c) || c == '_')) return false;
    return true;
}
bool TypeFromName(std::string t, PinType& out) {
    for (char& c : t) c = (char)std::tolower((unsigned char)c);
    if (t.empty() || t == "any") { out = PinType::Any; return true; }
    if (t == "number" || t == "float" || t == "int" || t == "n") { out = PinType::Number; return true; }
    if (t == "bool" || t == "boolean" || t == "b") { out = PinType::Bool; return true; }
    if (t == "text" || t == "string" || t == "t") { out = PinType::Text; return true; }
    if (t == "vector3" || t == "vec3" || t == "v") { out = PinType::Vec3; return true; }
    if (t == "color" || t == "colour" || t == "c") { out = PinType::Color; return true; }
    if (t == "object" || t == "gameobject" || t == "o") { out = PinType::Object; return true; }
    if (t == "list" || t == "l") { out = PinType::List; return true; }
    if (t == "map" || t == "dictionary" || t == "m") { out = PinType::Map; return true; }
    return false;
}
bool ParsePins(const std::string& list, std::vector<FunctionSig::Pin>& out, std::string* err, const char* what) {
    std::string cur;
    auto flush = [&]() -> bool {
        std::string item = Trim(cur); cur.clear();
        if (item.empty()) return true;
        FunctionSig::Pin p;
        const auto colon = item.find(':');
        p.name = Trim(colon == std::string::npos ? item : item.substr(0, colon));
        const std::string type = colon == std::string::npos ? "" : Trim(item.substr(colon + 1));
        if (!ValidName(p.name)) { if (err) *err = std::string(what) + " name '" + p.name + "' isn't a valid name"; return false; }
        if (!TypeFromName(type, p.type)) {
            if (err) *err = "unknown type '" + type + "' (use Number, Bool, Text, Vector3, Color, Object, List, Map or Any)";
            return false;
        }
        for (const auto& q : out) if (q.name == p.name) { if (err) *err = std::string(what) + " '" + p.name + "' is listed twice"; return false; }
        out.push_back(p);
        return true;
    };
    for (char c : list) { if (c == ',') { if (!flush()) return false; } else cur += c; }
    return flush();
}
} // namespace

bool PinTypeFromName(const std::string& name, PinType& out) { return TypeFromName(name, out); }

std::string FunctionNameOf(const std::string& text) {
    const auto open = text.find('(');
    return Trim(open == std::string::npos ? text : text.substr(0, open));
}

bool ParseFunctionSignature(const std::string& textIn, FunctionSig& out, std::string* err) {
    out = FunctionSig{};
    const std::string text = Trim(textIn);
    const auto open = text.find('('), close = text.find(')');
    out.name = FunctionNameOf(text);
    if (!ValidName(out.name)) {
        if (err) *err = out.name.empty() ? "the function has no name (write e.g. Damage(amount: Number))"
                                         : "'" + out.name + "' isn't a valid function name (letters, digits and _)";
        return false;
    }
    if (open == std::string::npos) return true;   // "Reset" = Reset()
    if (close == std::string::npos || close < open) { if (err) *err = "missing ')' after the parameters"; return false; }
    if (!ParsePins(text.substr(open + 1, close - open - 1), out.params, err, "parameter")) return false;
    std::string rest = Trim(text.substr(close + 1));
    if (rest.empty()) return true;
    if (rest.rfind("->", 0) != 0) { if (err) *err = "write the return values after '->'"; return false; }
    return ParsePins(rest.substr(2), out.returns, err, "return value");
}

// ---- The checker -------------------------------------------------------------
namespace {
// The runtime's tokenizer, so the checker reads quotes, escapes and comments the same way.
std::vector<std::string> Tokens(const std::string& line) { return TokenizeLine(line); }
std::string Unquote(std::string s) {
    if (s.size() >= 2 && s.front() == '"' && s.back() == '"') s = s.substr(1, s.size() - 2);
    return s;
}
bool IsEventType(const std::string& t) {
    const NodeSignature* s = SignatureFor(t);
    return s && !s->execIn && t.rfind("On", 0) == 0;
}
} // namespace

std::vector<VsIssue> ValidateGraphText(const std::string& text, const std::string& baseDir) {
    std::vector<VsIssue> issues;
    std::unique_ptr<NodeGraph> parsedGraph;
    {   // Anything the runtime itself refuses comes first.
        std::string err;
        // A graph's custom-node scripts (nodelib lines) are looked for beside it.
        parsedGraph = NodeGraph::Parse(text, &err, baseDir.empty() ? std::string() : baseDir + "/graph.okayvs");
        if (!parsedGraph) { issues.push_back({0, -1, "the graph can't be loaded: " + err, -1, 0, "graph.unreadable"}); return issues; }
    }
    const std::vector<VarDecl>& decls = parsedGraph->Decls();
    const std::vector<StructDef>& structDefs = parsedGraph->Structs();
    struct N { std::string type, arg; };
    std::map<int, N> nodes;
    struct Data { int consumer, inPin, producer, outPin; };
    std::vector<Data> datas;
    std::multimap<int, int> execOut;   // from -> to
    struct Exec { int from, pin, to; };
    std::vector<Exec> execList;
    std::set<int> entries, hasExecOut;
    std::set<std::string> exposed;   // `var name value` lines: a default the Inspector can edit
    std::map<std::pair<int, int>, std::string> typed;   // (node, pin) -> value typed into the pin
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        auto t = Tokens(line);   // drops '#' comments (outside quotes)
        if (t.empty()) continue;
        try {
            if (t[0] == "node" && t.size() >= 3) {
                N n{CanonicalNodeType(t[2]), ""};   // a renamed block is checked as its current name
                for (std::size_t i = 3; i < t.size(); ++i) n.arg += (i > 3 ? " " : "") + t[i];
                if (n.type != "Const") n.arg = Unquote(n.arg);
                nodes[std::stoi(t[1])] = n;
            } else if (t[0] == "data" && t.size() >= 5) {
                datas.push_back({std::stoi(t[1]), std::stoi(t[2]), std::stoi(t[3]), std::stoi(t[4])});
            } else if (t[0] == "exec" && t.size() >= 4) {
                execOut.emplace(std::stoi(t[1]), std::stoi(t[3]));
                execList.push_back({std::stoi(t[1]), std::stoi(t[2]), std::stoi(t[3])});
                hasExecOut.insert(std::stoi(t[1]));
            } else if (t[0] == "entry" && t.size() >= 3) {
                entries.insert(std::stoi(t[2]));
            } else if (t[0] == "default" && t.size() >= 4) {
                std::string v;
                for (std::size_t i = 3; i < t.size(); ++i) v += (i > 3 ? " " : "") + t[i];
                typed[{std::stoi(t[1]), std::stoi(t[2])}] = Unquote(v);
            } else if ((t[0] == "var" || t[0] == "decl") && t.size() >= 2) {
                exposed.insert(Unquote(t[1]));
            }
        } catch (...) {}
    }
    auto title = [&](int id) {
        auto it = nodes.find(id);
        return it == nodes.end() ? std::string("?") : "'" + it->second.type + "' (#" + std::to_string(id) + ")";
    };

    // 0) Functions: each Function node's signature (its pins come from it).
    std::map<std::string, FunctionSig> fns;
    std::map<std::string, int> fnNode;
    for (const auto& kv : nodes) {
        if (kv.second.type != "FunctionStart") continue;
        FunctionSig sig; std::string err;
        if (!ParseFunctionSignature(kv.second.arg, sig, &err)) { issues.push_back({0, kv.first, "bad function signature: " + err, -1, 0, "function.signature.bad"}); continue; }
        if (fns.count(sig.name)) { issues.push_back({0, kv.first, "there's already a function named '" + sig.name + "'", -1, 0, "function.name.repeated"}); continue; }
        fns[sig.name] = sig; fnNode[sig.name] = kv.first;
    }
    auto fnOf = [&](const N& n) -> const FunctionSig* {
        auto it = fns.find(FunctionNameOf(n.arg));
        return it != fns.end() ? &it->second : nullptr;
    };
    std::map<std::pair<int, int>, std::pair<int, int>> srcOf;   // (consumer, in pin) -> (producer, out pin)
    for (const Data& d : datas) srcOf[{d.consumer, d.inPin}] = {d.producer, d.outPin};
    // The element type of the list / map a node's output pin holds, when the graph says (a typed
    // variable, a typed New List, a copy of one...). Any = unknown.
    std::function<PinType(int, int, int)> elemOf = [&](int id, int pin, int depth) -> PinType {
        auto it = nodes.find(id);
        if (it == nodes.end() || depth > 8) return PinType::Any;
        const N& n = it->second;
        PinType e = PinType::Any;
        if (DeclOutType(n.type, n.arg, pin, decls, &e) != PinType::Any) return e;
        auto in0 = srcOf.find({id, 0});
        if (n.type == "NewList" || n.type == "NewMap") {
            VarType vt;
            if (!n.arg.empty() && ParseVarType(n.arg, structDefs, vt) && !vt.IsStruct()) return vt.base;
            return PinType::Any;
        }
        if ((n.type == "ListCopy" || n.type == "ListSlice" || n.type == "MapCopy" || n.type == "MapValues" || n.type == "ShuffleList") && in0 != srcOf.end())
            return elemOf(in0->second.first, in0->second.second, depth + 1);
        if (n.type == "MapKeys") return PinType::Text;
        return PinType::Any;
    };
    auto srcElem = [&](int id, int inPin) {
        auto s2 = srcOf.find({id, inPin});
        return s2 == srcOf.end() ? PinType::Any : elemOf(s2->second.first, s2->second.second, 0);
    };
    // The struct (declared type) a node's output holds, for Struct Get / Set field types.
    std::function<const StructDef*(int, int, int)> structOfOut = [&](int id, int pin, int depth) -> const StructDef* {
        auto it = nodes.find(id);
        if (it == nodes.end() || depth > 8) return nullptr;
        const N& n = it->second;
        VarScope sc;
        for (const char* verb : {"Get"}) {
            if (VarNodeScope(n.type, verb, sc)) {
                for (const auto& d : decls) if (d.name == n.arg && d.scope == sc && d.type.IsStruct()) return FindStruct(structDefs, d.type.structName);
            }
        }
        if (n.type == "StructNew") return FindStruct(structDefs, n.arg);
        (void)pin;
        return nullptr;
    };
    auto fieldType = [&](int id, int inPin0) -> PinType {   // the struct on `id`'s input 0: its field `arg`
        auto s2 = srcOf.find({id, inPin0});
        if (s2 == srcOf.end()) return PinType::Any;
        const StructDef* sd = structOfOut(s2->second.first, s2->second.second, 0);
        if (!sd) return PinType::Any;
        for (const auto& f : sd->fields) if (f.name == nodes[id].arg) return f.type.base;
        return PinType::Any;
    };
    auto outType = [&](int id, int pin) {
        const N& n = nodes[id];
        if (const PinType dt = DeclOutType(n.type, n.arg, pin, decls); dt != PinType::Any) return dt;
        if (n.type == "StructNew") return PinType::Map;
        if (n.type == "StructGet" && pin == 0) return fieldType(id, 0);
        if (pin == 0 && (n.type == "ListGet" || n.type == "ListPop" || n.type == "ForEach")) {
            const PinType e = srcElem(id, 0);
            if (e != PinType::Any) return e;
        }
        if (n.type == "ForEachMap" && pin == 1) { const PinType e = srcElem(id, 0); if (e != PinType::Any) return e; }
        if ((n.type == "MapGet" || n.type == "MapGetOr") && pin == 0) { const PinType e = srcElem(id, 0); if (e != PinType::Any) return e; }
        if (n.type == "FunctionStart" || n.type == "CallFunction") {
            const FunctionSig* f = fnOf(n);
            const auto& pins = !f ? std::vector<FunctionSig::Pin>{} : n.type == "FunctionStart" ? f->params : f->returns;
            return pin >= 0 && pin < (int)pins.size() ? pins[(std::size_t)pin].type : PinType::Any;
        }
        return OutputType(n.type, pin, n.arg);
    };
    auto inType = [&](int id, int pin) {
        const N& n = nodes[id];
        if (const PinType dt = DeclInType(n.type, n.arg, pin, decls); dt != PinType::Any) return dt;
        if (n.type == "StructSet" && pin == 1) { const PinType f = fieldType(id, 0); if (f != PinType::Any) return f; }
        {   // an item going into a typed list / map
            int listPin = -1;
            if (n.type == "ListAdd" || n.type == "ListContains" || n.type == "ListFind" || n.type == "ListRemoveItem") listPin = 1;
            else if (n.type == "ListInsert" || n.type == "ListSet") listPin = 2;
            else if (n.type == "MapSet" || n.type == "MapGetOr") listPin = 2;
            if (pin == listPin) { const PinType e = srcElem(id, 0); if (e != PinType::Any) return e; }
        }
        if (n.type == "Return" || n.type == "CallFunction") {
            const FunctionSig* f = fnOf(n);
            const auto& pins = !f ? std::vector<FunctionSig::Pin>{} : n.type == "Return" ? f->returns : f->params;
            return pin >= 0 && pin < (int)pins.size() ? pins[(std::size_t)pin].type : PinType::Any;
        }
        return InputType(n.type, pin);
    };
    // Wires to parameters / return values a function doesn't have (any more).
    for (const Data& d : datas) {
        auto c = nodes.find(d.consumer), p = nodes.find(d.producer);
        if (c == nodes.end() || p == nodes.end()) continue;
        if (p->second.type == "FunctionStart" || p->second.type == "CallFunction") {
            const FunctionSig* f = fnOf(p->second);
            const std::size_t n = !f ? 0 : p->second.type == "FunctionStart" ? f->params.size() : f->returns.size();
            if (f && d.outPin >= (int)n)
                issues.push_back({0, d.consumer, "it's wired to " + std::string(p->second.type == "FunctionStart" ? "parameter" : "return value") +
                                                 " #" + std::to_string(d.outPin + 1) + " of '" + f->name + "', which it doesn't have (any more)", -1, 0, "function.output.missing"});
        }
        if (c->second.type == "Return" || c->second.type == "CallFunction") {
            const FunctionSig* f = fnOf(c->second);
            const std::size_t n = !f ? 0 : c->second.type == "Return" ? f->returns.size() : f->params.size();
            if (f && d.inPin >= (int)n)
                issues.push_back({0, d.consumer, "a wire goes into " + std::string(c->second.type == "Return" ? "return value" : "parameter") +
                                                 " #" + std::to_string(d.inPin + 1) + " of '" + f->name + "', which it doesn't have (any more)", -1, 0, "function.input.missing"});
        }
    }
    for (const auto& kv : nodes)
        if (kv.second.type == "CallFunction" || kv.second.type == "Return") {
            const std::string f = FunctionNameOf(kv.second.arg);
            if (f.empty()) issues.push_back({0, kv.first, "no function is picked", -1, 0, "function.unpicked"});
            else if (!fns.count(f)) issues.push_back({0, kv.first, "there's no function named '" + f + "' in this graph", -1, 0, "function.unknown"});
        }

    // 1a) Wires to a pin the block does not have. Warnings, each with a code that never changes. Value pins are counted from the
    // pin-type table; flow exits from the node the game itself built for the block (its own count, so there is no second list).
    // Not judged: function blocks (their pins come from the signature text and are checked above), Quick blocks (they run as
    // other blocks) and custom blocks (their pins come from a script that may not be loaded).
    {
        auto fixedPins = [&](const N& n) -> const NodeSignature* {
            if (n.type == "FunctionStart" || n.type == "CallFunction" || n.type == "Return") return nullptr;
            if (FindQuickBlock(n.type) || IsCustomNodeType(n.type)) return nullptr;
            return SignatureFor(n.type);
        };
        auto has = [](std::size_t n, const char* one, const char* many) {
            return n == 0 ? std::string("has no ") + many : "only has " + std::to_string(n) + " " + (n == 1 ? one : many);
        };
        for (const Data& d : datas) {
            auto c = nodes.find(d.consumer), p = nodes.find(d.producer);
            if (c == nodes.end() || p == nodes.end()) continue;
            if (const NodeSignature* sig = fixedPins(c->second); sig && (d.inPin < 0 || d.inPin >= (int)sig->ins.size()))
                issues.push_back({1, d.consumer, "a wire goes into input #" + std::to_string(d.inPin + 1) + " of " + title(d.consumer) + ", which " +
                                                 has(sig->ins.size(), "input", "inputs") + ", so the value goes nowhere", d.inPin, 0, "wire.input.missing"});
            if (const NodeSignature* sig = fixedPins(p->second); sig && (d.outPin < 0 || d.outPin >= (int)sig->outs.size()))
                issues.push_back({1, d.producer, "a wire comes from output #" + std::to_string(d.outPin + 1) + " of " + title(d.producer) + ", which " +
                                                 has(sig->outs.size(), "output", "outputs") + ", so it carries nothing", d.outPin, 1, "wire.output.missing"});
        }
        std::map<int, const VsNode*> built;   // file id -> the node the game made
        for (int i = 0; i < parsedGraph->NodeCount(); ++i)
            if (const VsNode* n = parsedGraph->Node(i); n && !n->internal && n->fileId >= 0) built.emplace(n->fileId, n);
        std::set<std::pair<int, int>> told;
        for (const Exec& e : execList) {
            auto from = nodes.find(e.from);
            auto b = built.find(e.from);
            if (from == nodes.end() || b == built.end() || b->second->type != from->second.type || !fixedPins(from->second)) continue;
            const int exits = b->second->ExecOutCount();
            if (e.pin >= 0 && e.pin < exits) continue;
            // An old Switch file keeps Default on exit 4 whatever the number of cases; the loader moves it (NodeGraph::Parse).
            if (e.pin == kLegacySwitchDefault && (from->second.type == "SwitchString" || from->second.type == "SwitchCases")) continue;
            if (!told.insert({e.from, e.pin}).second) continue;
            issues.push_back({1, e.from, "a flow wire leaves exit #" + std::to_string(e.pin + 1) + " of " + title(e.from) + ", which " +
                                         has((std::size_t)exits, "exit", "exits") + ", so what it leads to never runs from there", -1, 0, "flow.exit.missing"});
        }
    }

    // 1) Wires whose value can't mean what the input expects.
    for (const Data& d : datas) {
        auto c = nodes.find(d.consumer), p = nodes.find(d.producer);
        if (c == nodes.end() || p == nodes.end()) continue;
        const PinType from = outType(d.producer, d.outPin);
        const PinType to = inType(d.consumer, d.inPin);
        if (PinCompatible(from, to)) continue;
        std::string m = "a " + std::string(PinTypeName(from)) + " from " + title(d.producer) +
                        " is wired into an input that needs a " + PinTypeName(to);
        const std::string hint = ConversionHint(from, to);
        if (!hint.empty()) m += " - " + hint;
        issues.push_back({0, d.consumer, m, d.inPin, 0, "wire.type.mismatch"});
    }

    // 2) Exec nodes no event (or function) reaches never run.
    auto reach = [&](std::vector<int> stack) {
        std::set<int> seen;
        while (!stack.empty()) {
            int id = stack.back(); stack.pop_back();
            if (!seen.insert(id).second) continue;
            auto range = execOut.equal_range(id);
            for (auto it = range.first; it != range.second; ++it) stack.push_back(it->second);
        }
        return seen;
    };
    const std::set<int> fromEvents = reach(std::vector<int>(entries.begin(), entries.end()));
    std::map<std::string, std::set<int>> inFn;   // function name -> exec nodes of its body
    for (const auto& kv : fnNode) inFn[kv.first] = reach({kv.second});
    std::set<int> reached = fromEvents;
    for (const auto& kv : inFn) reached.insert(kv.second.begin(), kv.second.end());
    for (const auto& kv : nodes) {
        const NodeSignature* s = SignatureFor(kv.second.type);
        if (s && s->execIn && !reached.count(kv.first))
            issues.push_back({1, kv.first, "nothing runs this node: no event's chain leads to it", -1, 0, "block.unreached"});
        if (IsEventType(kv.second.type) && !hasExecOut.count(kv.first))
            issues.push_back({1, kv.first, "this event does nothing: nothing is wired to it", -1, 0, "event.empty"});
    }

    // 2b) Function rules: where Return / locals / pauses may be, and whether it's called.
    std::set<std::string> called;
    for (const auto& kv : nodes) if (kv.second.type == "CallFunction") called.insert(FunctionNameOf(kv.second.arg));
    for (const auto& kv : fnNode) {
        if (!called.count(kv.first)) issues.push_back({1, kv.second, "function '" + kv.first + "' is never called", -1, 0, "function.uncalled"});
        if (!hasExecOut.count(kv.second)) issues.push_back({1, kv.second, "function '" + kv.first + "' does nothing: nothing is wired to it", -1, 0, "function.empty"});
    }
    for (const auto& kv : nodes) {
        const std::string& t = kv.second.type;
        std::string owner;   // the function whose body runs this node
        for (const auto& f : inFn) if (f.second.count(kv.first)) { owner = f.first; break; }
        if (t == "Return") {
            if (owner.empty() && fromEvents.count(kv.first))
                issues.push_back({0, kv.first, "Return is outside a function (an event's chain reaches it)", -1, 0, "return.outside"});
            else if (!owner.empty() && FunctionNameOf(kv.second.arg) != owner)
                issues.push_back({0, kv.first, "this Return is in function '" + owner + "' but returns from '" + FunctionNameOf(kv.second.arg) + "'", -1, 0, "return.wrong"});
        }
        if (t == "SetLocal" && owner.empty() && fromEvents.count(kv.first))
            issues.push_back({0, kv.first, "Set Local only works inside a function - use Set Var for graph variables", -1, 0, "local.outside"});
    }
    {   // 2c) Break / Continue act on the loop whose Body runs them.
        auto isLoop = [&](int id) {
            auto it = nodes.find(id);
            if (it == nodes.end()) return false;
            const std::string& t = it->second.type;
            return t == "ForLoop" || t == "Repeat" || t == "While" || t == "ForEach" || t == "ForEachMap";
        };
        std::vector<int> bodies;
        std::set<int> hasBody;
        for (const Exec& e : execList)
            if (e.pin == 0 && isLoop(e.from)) { bodies.push_back(e.to); hasBody.insert(e.from); }
        const std::set<int> inLoop = reach(bodies);
        for (const auto& kv : nodes) {
            const std::string& t = kv.second.type;
            if ((t == "Break" || t == "Continue") && reached.count(kv.first) && !inLoop.count(kv.first))
                issues.push_back({0, kv.first, t + " isn't inside the Body of a loop (For Loop, Repeat, While, For Each, For Each Map), "
                                                   "so it does nothing", -1, 0, "loop.control.outside"});
            if ((t == "While" || t == "ForEach" || t == "ForEachMap") && reached.count(kv.first) && !hasBody.count(kv.first))
                issues.push_back({1, kv.first, "nothing is wired to Body, so the loop does nothing" +
                                               std::string(t == "While" ? " (or never ends, while Cond is true)" : ""), -1, 0, "loop.body.empty"});
        }
    }
    {   // Data nodes take the context of the exec nodes that read them.
        std::multimap<int, int> producers;   // consumer -> producer
        for (const Data& d : datas) producers.emplace(d.consumer, d.producer);
        auto readers = [&](const std::set<int>& execNodes) {
            std::set<int> seen; std::vector<int> st(execNodes.begin(), execNodes.end());
            while (!st.empty()) {
                int id = st.back(); st.pop_back();
                auto r = producers.equal_range(id);
                for (auto it = r.first; it != r.second; ++it) if (seen.insert(it->second).second) st.push_back(it->second);
            }
            return seen;
        };
        const std::set<int> eventData = readers(fromEvents);
        for (const auto& kv : nodes) {
            if (kv.second.type == "GetLocal" && eventData.count(kv.first))
                issues.push_back({0, kv.first, "Get Local only works inside a function (an event's chain reads it) - use Get Var", -1, 0, "local.outside"});
            if (kv.second.type == "FunctionStart" && eventData.count(kv.first)) {
                const FunctionSig* f = fnOf(kv.second);
                issues.push_back({0, kv.first, "a parameter of function '" + (f ? f->name : std::string("?")) +
                                               "' is read by an event's chain, outside the function (it reads 0)", -1, 0, "function.parameter.outside"});
            }
        }
        for (const auto& f : inFn) {
            const std::set<int> fd = readers(f.second);
            for (const auto& g2 : fnNode)
                if (g2.first != f.first && fd.count(g2.second))
                    issues.push_back({0, g2.second, "a parameter of function '" + g2.first + "' is read inside function '" +
                                                    f.first + "', where it has no value", -1, 0, "function.parameter.outside"});
        }
    }

    // 3) Variables read but never written by this graph. A `var` line is a
    // default (shown in the Inspector), so reading it is not a missing write.
    std::set<std::string> written = exposed;
    for (const auto& kv : nodes)
        if (kv.second.type == "SetVar" || kv.second.type == "AddVar" || kv.second.type == "Toggle")
            written.insert(kv.second.arg.empty() ? "x" : kv.second.arg);
    for (const auto& kv : nodes)
        if (kv.second.type == "GetVar") {
            const std::string v = kv.second.arg.empty() ? "x" : kv.second.arg;
            if (!written.count(v))
                issues.push_back({1, kv.first, "variable '" + v + "' is read but this graph never sets it "
                                               "(it reads 0 unless another graph or a script sets it)", -1, 0, "variable.unset"});
        }

    // 4) Key names that would silently mean a different key.
    for (const auto& kv : nodes) {
        const std::string& t = kv.second.type;
        if (t == "OnKey" || t == "OnKeyUp" || t == "Key" || t == "KeyDown" || t == "KeyUp") {
            std::string k = kv.second.arg.empty() ? "space" : kv.second.arg;
            if (t == "Key" && k.size() > 6 && k.compare(k.size() - 6, 6, " exact") == 0) k.resize(k.size() - 6);   // "Key right exact"
            if (!Input::IsKnownKeyName(k))
                issues.push_back({0, kv.first, "'" + k + "' isn't a key name OkaySpace knows - it would act as '" +
                                               std::string(1, (char)std::tolower((unsigned char)k[0])) +
                                               "'. Use one letter or digit, space, enter, escape, tab, backspace, "
                                               "shift, ctrl or an arrow (up / down / left / right)", -1, 0, "key.unknown"});
        }
    }

    // 4b) Engine-API inputs the binding itself checks (key names, axis names),
    // when the value is typed into the pin or comes straight from a Const.
    for (const auto& kv : nodes) {
        const VsApiEntry* e = VsApiFind(kv.second.type);
        if (!e) continue;
        for (int pin = 0; pin < (int)e->ins.size(); ++pin) {
            std::string lit;
            bool known = true;
            const Data* wire = nullptr;
            for (const Data& d : datas) if (d.consumer == kv.first && d.inPin == pin) { wire = &d; break; }
            if (wire) {
                auto p = nodes.find(wire->producer);
                if (p == nodes.end() || p->second.type != "Const") known = false;
                else lit = Unquote(p->second.arg);
            } else if (auto it = typed.find({kv.first, pin}); it != typed.end()) {
                lit = it->second;
            }
            if (!known) continue;
            const std::string why = VsApiCheckLiteral(kv.second.type, pin, lit);
            if (!why.empty()) issues.push_back({0, kv.first, "input '" + e->ins[(std::size_t)pin].name + "': " + why, -1, 0, "input.value.bad"});
        }
    }

    // 4c) Required inputs left empty (the node says so in the editor too).
    auto wired = [&](int id, int pin) {
        for (const Data& d : datas) if (d.consumer == id && d.inPin == pin) return true;
        return typed.count({id, pin}) != 0;
    };
    // Which inputs and text fields a block needs comes from the block table (`!` on a pin, `argRequired`). A block with both reads
    // them as alternatives (Move Towards: the object typed in the field, or wired in). The words for the six blocks that had a
    // message of their own stay theirs.
    auto requiredWords = [](const std::string& t, const std::string& label) -> std::string {
        if (t == "PlayClip") return "Required: clip name. Pick one from the list, or drop a clip file.";
        if (t == "Branch") return "Required: condition. Wire a true/false value into Condition.";
        if (t == "MoveTowards") return "Required: object to move toward. Drop an object on the slot or wire one in.";
        if (t == "LoadScene") return "Required: scene.";
        if (t == "GetVar" || t == "SetVar") return "Required: variable name.";
        return label.empty() ? std::string("Required: a name or number in the block's text field.")
                             : "Required: " + label + ". Wire a value into it or type one.";
    };
    for (const auto& kv : nodes) {
        const BlockInfo* b = FindBlock(kv.second.type);
        if (!b) continue;
        int missingPin = -1;
        bool anyRequiredPin = false, anyWired = false;
        for (std::size_t i = 0; i < b->ins.size(); ++i) {
            if (!b->ins[i].required) continue;
            anyRequiredPin = true;
            if (wired(kv.first, (int)i)) anyWired = true;
            else if (missingPin < 0) missingPin = (int)i;
        }
        const bool fieldEmpty = b->argRequired && kv.second.arg.empty();
        if (b->argRequired && anyRequiredPin) {   // alternatives: one of them is enough
            if (fieldEmpty && !anyWired)
                issues.push_back({1, kv.first, requiredWords(b->type, b->ins[(std::size_t)missingPin].label), -1, 0, "input.required"});
            continue;
        }
        if (fieldEmpty) issues.push_back({1, kv.first, requiredWords(b->type, ""), -1, 0, "field.required"});
        if (missingPin >= 0)
            issues.push_back({1, kv.first, requiredWords(b->type, b->ins[(std::size_t)missingPin].label), -1, 0, "input.required"});
    }

    // 4d) A value typed into an input that cannot mean what the input needs: a word in a number input, or in a true-or-false input
    // (a number counts as true or false). The game reads it as 0 / false without a word. Warnings, code value.type.mismatch.
    for (const auto& kv : typed) {
        const int id = kv.first.first, pin = kv.first.second;
        auto n = nodes.find(id);
        if (n == nodes.end() || kv.second.empty() || FindQuickBlock(n->second.type) || IsCustomNodeType(n->second.type)) continue;
        bool linked = false;
        for (const Data& d : datas) if (d.consumer == id && d.inPin == pin) linked = true;
        if (linked) continue;   // the wire's value is used, not the typed one
        const PinType want = inType(id, pin);
        if (want != PinType::Number && want != PinType::Bool) continue;
        float f = 0;
        const std::string& v = kv.second;
        if (VsParseFinite(v, f) || v == "true" || v == "false") continue;
        issues.push_back({1, id, "the value '" + v + "' typed into input #" + std::to_string(pin + 1) + " of " + title(id) + " isn't " +
                                 (want == PinType::Number ? "a number, so it counts as 0" : "true or false (or a number), so it counts as false"),
                          pin, 0, "value.type.mismatch"});
    }

    // 4e) Value wires in a loop: a block's value is worked out from itself, so the game could never finish reading it. One warning
    // per loop, on its lowest block id. Code wire.loop.
    {
        std::map<int, std::vector<int>> reads;   // consumer -> the producers it reads
        for (const Data& d : datas)
            if (nodes.count(d.consumer) && nodes.count(d.producer)) reads[d.consumer].push_back(d.producer);
        // Tarjan's strongly connected components, without recursion (a long chain must not overflow the stack).
        std::map<int, int> index, low;
        std::set<int> onStack;
        std::vector<int> stack;
        int next = 0;
        for (const auto& start : nodes) {
            if (index.count(start.first)) continue;
            std::vector<std::pair<int, std::size_t>> work{{start.first, 0}};
            index[start.first] = low[start.first] = next++;
            stack.push_back(start.first); onStack.insert(start.first);
            while (!work.empty()) {
                const int v = work.back().first;
                std::size_t& at = work.back().second;
                const std::vector<int>& out = reads[v];
                if (at < out.size()) {
                    const int w = out[at++];
                    if (!index.count(w)) {
                        index[w] = low[w] = next++;
                        stack.push_back(w); onStack.insert(w);
                        work.push_back({w, 0});
                    } else if (onStack.count(w)) low[v] = std::min(low[v], index[w]);
                    continue;
                }
                work.pop_back();
                if (!work.empty()) low[work.back().first] = std::min(low[work.back().first], low[v]);
                if (low[v] != index[v]) continue;
                std::vector<int> part;
                for (;;) { const int w = stack.back(); stack.pop_back(); onStack.erase(w); part.push_back(w); if (w == v) break; }
                bool self = false;
                for (int w : reads[v]) if (w == v) self = true;
                if (part.size() < 2 && !self) continue;
                const int first = *std::min_element(part.begin(), part.end());
                issues.push_back({1, first, "the value of " + title(first) + " is worked out from itself through a loop of " +
                                            std::to_string(part.size()) + (part.size() == 1 ? " block" : " blocks") +
                                            ", so the game can never finish reading it", -1, 0, "wire.loop"});
            }
        }
    }

    // 5) Prefabs that aren't there.
    if (!baseDir.empty())
        for (const auto& kv : nodes)
            if (kv.second.type == "Spawn" || kv.second.type == "NetSpawnOwned") {
                namespace fs = std::filesystem;
                std::error_code ec;
                fs::path p(kv.second.arg);
                if (kv.second.arg.empty())
                    issues.push_back({0, kv.first, "no prefab file is set", -1, 0, "prefab.unset"});
                else if (!fs::exists(p, ec) && !fs::exists(fs::path(baseDir) / p, ec))
                    issues.push_back({0, kv.first, "prefab file '" + kv.second.arg + "' doesn't exist", -1, 0, "prefab.missing"});
            }
    return issues;
}

std::string SceneGraphIssue::Describe() const {
    std::string d = "Visual Script on '" + object + "'";
    if (!graph.empty()) d += " (" + std::filesystem::path(graph).filename().string() + ")";
    if (issue.node >= 0) d += ", node '" + nodeType + "' (#" + std::to_string(issue.node) + ")";
    return d + ": " + issue.message;
}

std::vector<SceneGraphIssue> ValidateSceneGraphs(const Scene& scene, const std::string& baseDir) {
    std::vector<SceneGraphIssue> out;
    for (const auto& up : scene.Objects()) {
        if (!up) continue;
        for (VisualScriptComponent* vc : up->GetComponents<VisualScriptComponent>()) {
            const std::string& src = vc->Source();
            if (src.empty()) continue;
            std::map<int, std::string> types;   // node id -> type, for the message
            {
                std::istringstream in(src); std::string line;
                while (std::getline(in, line)) {
                    auto t = Tokens(line);
                    if (t.size() >= 3 && t[0] == "node") { try { types[std::stoi(t[1])] = t[2]; } catch (...) {} }
                }
            }
            for (const VsIssue& is : ValidateGraphText(src, baseDir)) {
                SceneGraphIssue si;
                si.object = up->name; si.graph = vc->Path(); si.issue = is;
                auto it = types.find(is.node);
                if (it != types.end()) si.nodeType = it->second;
                out.push_back(std::move(si));
            }
        }
    }
    return out;
}

} // namespace okay::vs
