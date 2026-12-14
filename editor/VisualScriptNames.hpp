#pragma once
// Friendly names for visual-script nodes. The file token stays in the registry;
// this table is the title, the pins, and the old words search still matches.
// Rules: docs/visual_scripting_naming.md. This is the ONLY title table: VisualScriptPlain.hpp's VsPlainTitleFor holds
// only fallbacks for nodes not listed here (it used to keep a second list, kVsPlainRenames, that overrode this one).
#include "VisualScriptNodeDocs.hpp"   // VsLower
#include <cctype>
#include <cstring>
#include <string>
#include <vector>

namespace okay::editor::vsed {

enum class VsNameKind { Event, Action, Question, Reading, Calculation };

struct VsName {
    const char* type;
    VsNameKind  kind;
    const char* title;
    const char* oldTitle;   // previous title; also a search keyword
    const char* extra;      // more search keywords (old jargon, the token's words)
};

// Pin labels and flow-exit labels are the engine block table's own (okay/VisualScript/VsTypes.cpp, OkayBuilder Stage 2).

// Events. oldTitle is what the palette used to say.
inline const VsName kVsNames[] = {
    {"OnStart",          VsNameKind::Event, "On Start",              "On Start",              ""},
    {"OnUpdate",         VsNameKind::Event, "On Every Frame",        "On Update",             "Update frame"},
    {"OnLateUpdate",     VsNameKind::Event, "On Late Update",        "On Late Update",        "On After Every Frame late"},
    {"OnFixedUpdate",    VsNameKind::Event, "On Physics Update",     "On Fixed Update",       "On Steady Tick fixed timestep physics"},
    {"OnEnable",         VsNameKind::Event, "On Enabled",            "On Enable",             "On Becomes Active enabled active"},
    {"OnDisable",        VsNameKind::Event, "On Disabled",           "On Disable",            "On Becomes Inactive disabled inactive"},
    {"OnDestroy",        VsNameKind::Event, "On Destroyed",          "On Destroy",            "destroy"},
    {"OnTimer",          VsNameKind::Event, "On Every Few Seconds",  "On Timer",              "timer seconds"},
    {"OnKey",            VsNameKind::Event, "On Key Pressed",        "On Key Pressed",        ""},
    {"OnTap",            VsNameKind::Event, "On Tap",                "On Tap",                "gesture touch"},
    {"OnDoubleTap",      VsNameKind::Event, "On Double Tap",         "On Double Tap",         "gesture touch"},
    {"OnLongPress",      VsNameKind::Event, "On Long Press",         "On Long Press",         "gesture touch hold"},
    {"OnSwipe",          VsNameKind::Event, "On Swipe",              "On Swipe",              "gesture flick touch"},
    {"OnPinch",          VsNameKind::Event, "On Pinch",              "On Pinch",              "gesture zoom touch"},
    {"OnRotate",         VsNameKind::Event, "On Two Finger Rotate",  "On Two Finger Rotate",  "gesture twist touch"},
    {"GestureSwipeDirection", VsNameKind::Reading, "Get Swipe Direction", "Get Swipe Direction", "gesture"},
    {"GesturePinchScale", VsNameKind::Reading, "Get Pinch Scale", "Get Pinch Scale", "gesture zoom"},
    {"GestureTwist",     VsNameKind::Reading, "Get Twist Angle", "Get Twist Angle", "gesture rotate"},
    {"OnKeyUp",          VsNameKind::Event, "On Key Released",       "On Key Released",       ""},
    {"OnClick",          VsNameKind::Event, "On Click",              "On Click",              ""},
    {"OnMouseDown",      VsNameKind::Event, "On Mouse Pressed",      "On Mouse Down",         "mousedown"},
    {"OnMouseUp",        VsNameKind::Event, "On Mouse Released",     "On Mouse Up",           "mouseup"},
    {"OnMouseEnter",     VsNameKind::Event, "On Mouse Entered",      "On Mouse Enter",        ""},
    {"OnMouseExit",      VsNameKind::Event, "On Mouse Left",         "On Mouse Exit",         "exit"},
    {"OnMouseOver",      VsNameKind::Event, "On Mouse Hover",        "On Mouse Over",         "hover over"},
    {"OnCollision",      VsNameKind::Event, "On Collision Start",    "On Collision",          "On Bump hit start"},
    {"OnCollisionStay",  VsNameKind::Event, "On Collision Stay",     "On Collision Stay",     "On Still Bumping bump stay"},
    {"OnCollisionExit",  VsNameKind::Event, "On Collision End",      "On Collision Exit",     "On Bump Ended end exit"},
    {"OnOverlapBegin",   VsNameKind::Event, "On Area Entered",       "On Trigger Enter",      "On Trigger On Entered Area enter overlap begin"},
    {"OnOverlapContinue", VsNameKind::Event, "On Still in Area",     "On Trigger Stay",       "On Still Inside Area stay overlap continue"},
    {"OnOverlapEnd",     VsNameKind::Event, "On Area Left",          "On Trigger Exit",       "On Left Area exit overlap end"},
    {"OnAnimEvent",      VsNameKind::Event, "On Animation Marker",   "On Anim Event",         "anim animation"},
    {"OnEvent",          VsNameKind::Event, "On Message",            "On Custom Event",       "custom event"},
    {"OnObjectPlaced",   VsNameKind::Event, "On Object Placed",      "On Object Placed",      ""},
    {"OnObjectRemoved",  VsNameKind::Event, "On Object Removed",     "On Object Removed",     ""},
    {"OnLogicSignal",    VsNameKind::Event, "On Signal",             "On Logic Signal",       "logic"},
    {"OnItemAdded",      VsNameKind::Event, "On Item Added",         "On Item Added",         ""},
    {"OnItemRemoved",    VsNameKind::Event, "On Item Removed",       "On Item Removed",       ""},
    {"OnInventoryFull",  VsNameKind::Event, "On Inventory Full",     "On Inventory Full",     ""},
    {"OnItemUsed",       VsNameKind::Event, "On Item Used",          "On Item Used",          ""},
    {"OnEquip",          VsNameKind::Event, "On Item Equipped",      "On Equip",              "equip"},
    {"OnCraft",          VsNameKind::Event, "On Item Crafted",       "On Craft",              "craft"},
    {"OnSequenceEvent",  VsNameKind::Event, "On Cutscene Marker",    "On Sequence Event",     "sequence cutscene"},
    {"OnDialogueEvent",  VsNameKind::Event, "On Conversation Line",  "On Dialogue Event",     "dialogue"},
    {"OnDialogueEnd",    VsNameKind::Event, "On Conversation Ended", "On Dialogue End",       "dialogue"},
    {"OnQuestStarted",   VsNameKind::Event, "On Quest Started",      "On Quest Started",      ""},
    {"OnQuestCompleted", VsNameKind::Event, "On Quest Completed",    "On Quest Completed",    ""},
    {"OnQuestFailed",    VsNameKind::Event, "On Quest Failed",       "On Quest Failed",       ""},
    {"OnObjectiveCompleted", VsNameKind::Event, "On Objective Completed", "On Objective Completed", ""},
    {"OnQuestEvent",     VsNameKind::Event, "On Quest Message",      "On Quest Event",        ""},
    {"OnCheatDetected",  VsNameKind::Event, "On Cheat Detected",     "On Cheat Detected",     ""},
    {"OnValidateRpc",    VsNameKind::Event, "On Network Action",     "On Validate Rpc",       "rpc validate"},
    {"OnValidateHit",    VsNameKind::Event, "On Hit Check",          "On Validate Hit",       "validate hit"},
    {"OnLanguageChanged",VsNameKind::Event, "On Language Changed",   "On Language Changed",   ""},
    {"OnApplicationPause", VsNameKind::Event, "On App Paused or Resumed", "On App Paused or Resumed", "device phone app"},
    {"OnLowMemory", VsNameKind::Event, "On Low Memory", "On Low Memory", "device phone app"},
    {"OnDeviceButton", VsNameKind::Event, "On Device Button", "On Device Button", "device phone app"},
    {"OnPermissionResult", VsNameKind::Event, "On Permission Answered", "On Permission Answered", "device phone app"},
    {"OnOrientationChanged", VsNameKind::Event, "On Screen Turned", "On Screen Turned", "device phone app"},
    {"OnSafeAreaChanged", VsNameKind::Event, "On Safe Area Changed", "On Safe Area Changed", "device phone app"},
    {"OnVarChanged",     VsNameKind::Event, "On Value Changed",      "On Var Changed",        "var variable"},
    {"OnSceneVarChanged",VsNameKind::Event, "On Scene Value Changed","On Scene Var Changed",  "var variable scene"},
    {"OnGlobalVarChanged", VsNameKind::Event, "On Game Value Changed", "On Global Var Changed", "var variable global"},
    // Flow. oldTitle is the previous palette title, including the unit in brackets.
    {"Branch",        VsNameKind::Action, "If Then Else",           "Branch",            "if condition choose decide"},
    {"Sequence",      VsNameKind::Action, "Do These in Order",            "Sequence",          "one after another then steps Do in Order"},
    // Const is the typed-in value node (the token stays "Const" in saved graphs); its plain title moved here from
    // VisualScriptPlain.hpp's old kVsPlainRenames table, and "Fixed Value" (its previous plain title) stays a search word.
    {"Const",         VsNameKind::Calculation, "Type in a Value",       "Const",             "Fixed Value constant number typed value"},
    {"Once",          VsNameKind::Action, "Run Once",               "Once",              ""},
    {"Timer",         VsNameKind::Action, "Repeat Every Few Seconds",          "Every (s)",         "Timer seconds Every Seconds"},
    {"Wait",          VsNameKind::Action, "Wait the First Time Only",              "Wait (s)",          "Wait seconds Wait Once"},
    {"Delay",         VsNameKind::Action, "Wait Then Continue",           "Delay (s)",         "Delay pause seconds Wait Seconds"},
    {"Cooldown",      VsNameKind::Action, "Limit How Often",               "Cooldown (s)",      "seconds"},
    {"ForLoop",       VsNameKind::Action, "Repeat Counting",               "For Loop",          ""},
    {"Repeat",        VsNameKind::Action, "Repeat",                 "Repeat N",          "count"},
    {"FlipFlop",      VsNameKind::Action, "Switch Between Two Paths",              "Flip-Flop",         "A B toggle Flip Flop"},
    {"Gate",          VsNameKind::Action, "Open or Close the Way",                   "Gate",              ""},
    {"DoN",           VsNameKind::Action, "Run a Number of Times", "Do N Times",        "DoN limit"},
    {"SwitchInt",     VsNameKind::Action, "Switch Number",          "Switch (int)",      "switch int case"},
    {"ChanceBranch",  VsNameKind::Action, "Random Branch",          "Random Branch",     "Chance"},
    {"Counter",       VsNameKind::Action, "Counter",                "Counter",           ""},
    {"EveryN",        VsNameKind::Action, "Every Number of Times",  "Every N Times",     "EveryN"},
    {"FunctionStart", VsNameKind::Action, "Define Named Action",        "Function",          ""},
    {"Return",        VsNameKind::Action, "Return",                 "Return",            ""},
    {"CallFunction",  VsNameKind::Action, "Run Named Action",          "Call Function",     ""},
    {"While",         VsNameKind::Action, "While",                  "While",             ""},
    {"ForEach",       VsNameKind::Action, "For Each",               "For Each",          ""},
    {"Break",         VsNameKind::Action, "Stop Repeating",             "Break",             ""},
    {"Continue",      VsNameKind::Action, "Next Repeat",          "Continue",          ""},
    // Nodes added on the logic-runtime branch. File tokens stay; these are the titles.
    {"OnInteract",       VsNameKind::Event, "On Interact",            "On Interact",            "interact"},
    {"OnTagEnter",       VsNameKind::Event, "On Tag Enter",           "On Tag Enter",           "tag enter"},
    {"OnTagStay",        VsNameKind::Event, "On Tag Stay",            "On Tag Stay",            "tag stay"},
    {"OnTagExit",        VsNameKind::Event, "On Tag Exit",            "On Tag Exit",            "tag exit"},
    {"OnDeath",          VsNameKind::Event, "On Death",               "On Death",               "death"},
    {"OnHealthChanged",  VsNameKind::Event, "On Health Changed",      "On Health Changed",      "health"},
    {"OnDamaged",        VsNameKind::Event, "On Damaged",             "On Damaged",             "hit hurt damage taken"},
    {"OnButtonClicked",  VsNameKind::Event, "On Button Clicked",      "On Button Clicked",      "button click press menu"},
    {"OnAction",         VsNameKind::Event, "On Action Pressed",      "On Action Pressed",      "action interact jump fire"},
    {"OnActionUp",       VsNameKind::Event, "On Action Released",     "On Action Released",     "action"},
    {"OnActionHeld",     VsNameKind::Event, "On Action Held",         "On Action Held",         "action"},
    {"OnCollisionTag",   VsNameKind::Event, "On Collision With Tag",  "On Collision With Tag",  "tag collision"},
    {"WaitAnimEnd",      VsNameKind::Action, "Wait for Animation End", "Wait For Animation End", "anim animation"},
    {"Countdown",        VsNameKind::Action, "Count Down",            "Countdown",              "seconds"},
    {"SwitchString",     VsNameKind::Action, "Switch on Name",        "Switch (name)",          "switch string case"},
    {"SwitchCases",      VsNameKind::Action, "Switch on Number",      "Switch (cases)",         "switch case"},
    {"LatchGate",        VsNameKind::Action, "Latch Gate",            "Latch Gate",             ""},
    {"ForEachMap",       VsNameKind::Action, "For Each in Map",       "For Each Map",           "map"},
    {"RunGraph",         VsNameKind::Action, "Run Another Graph",     "Run Graph",              "graph"},
    {"RotateTowards",    VsNameKind::Action, "Turn Towards",          "Rotate Towards",         "rotate"},
    {"OrbitAround",      VsNameKind::Action, "Orbit Around Center",   "Orbit Around",           "orbit centre center"},
    {"FollowPath",       VsNameKind::Action, "Follow Path",           "Follow Path",            ""},
    {"Bob",              VsNameKind::Action, "Move Upward and Downward", "Bob",                "bob up down"},
    {"Spin",             VsNameKind::Action, "Spin",                  "Spin",                   ""},
    {"Knockback",        VsNameKind::Action, "Knock Back",            "Knockback",              ""},
    {"SmoothFollow",     VsNameKind::Action, "Follow Smoothly",       "Smooth Follow",          ""},
    {"TweenPosition",    VsNameKind::Action, "Tween Position",        "Tween Position",         ""},
    {"TweenRotation",    VsNameKind::Action, "Tween Rotation",        "Tween Rotation",         ""},
    {"TweenScale",       VsNameKind::Action, "Tween Scale",           "Tween Scale",            ""},
    {"TweenColor",       VsNameKind::Action, "Tween Color",           "Tween Color",            "rgba"},
    {"CrossfadeClip",    VsNameKind::Action, "Crossfade Animation",   "Crossfade Animation",    "anim clip"},
    {"StopAnimation",    VsNameKind::Action, "Stop Animation",        "Stop Animation",         "anim"},
    {"PickUp",           VsNameKind::Action, "Pick up",               "Pick Up",                ""},
    {"Drop",             VsNameKind::Action, "Drop",                  "Drop",                   ""},
    {"DoorOpen",         VsNameKind::Action, "Open Door",             "Door Open",              ""},
    {"DoorClose",        VsNameKind::Action, "Close Door",            "Door Close",             ""},
    {"Lever",            VsNameKind::Action, "Flip Lever",            "Lever",                  ""},
    {"Collect",          VsNameKind::Action, "Collect",               "Collect",                ""},
    {"Damage",           VsNameKind::Action, "Apply Damage",          "Damage",                 ""},
    {"Heal",             VsNameKind::Action, "Heal",                  "Heal",                   ""},
    {"Respawn",          VsNameKind::Action, "Respawn",               "Respawn",                ""},
    {"SpawnProjectile",  VsNameKind::Action, "Spawn Projectile",      "Spawn Projectile",       "prefab"},
    {"Shoot",            VsNameKind::Action, "Shoot",                 "Shoot",                  "max dist"},
    {"Ammo",             VsNameKind::Action, "Use Ammo",              "Ammo",                   ""},
    {"Patrol",           VsNameKind::Action, "Patrol Waypoints",      "Patrol Waypoints",       ""},
    {"Chase",            VsNameKind::Action, "Chase Target",          "Chase Target",           ""},
    {"Flee",             VsNameKind::Action, "Flee From Threat",      "Flee",                   ""},
    {"Wander",           VsNameKind::Action, "Wander Around",         "Wander",                 ""},
    {"SpawnEvery",       VsNameKind::Action, "Spawn Every Few Seconds", "Spawn Every",          "prefab"},
    {"DestroyAfter",     VsNameKind::Action, "Destroy After Seconds", "Destroy After",          ""},
    {"PoolGet",          VsNameKind::Action, "Take From Pool",        "Pool Get",               "pool"},
    {"PoolRelease",      VsNameKind::Action, "Release to Pool",       "Pool Release",           "pool"},
    {"ScoreAdd",         VsNameKind::Action, "Add Score",             "Score Add",              ""},
    {"ScoreSet",         VsNameKind::Action, "Set Score",             "Score Set",              ""},
    {"Win",              VsNameKind::Action, "Show Win",              "Win",                    ""},
    {"Lose",             VsNameKind::Action, "Show Loss",             "Lose",                   ""},
    {"RestartScene",     VsNameKind::Action, "Restart Scene",         "Restart Scene",          ""},
    {"CheckpointSave",   VsNameKind::Action, "Save Checkpoint",       "Checkpoint Save",        ""},
    {"CheckpointLoad",   VsNameKind::Action, "Load Checkpoint",       "Checkpoint Load",        ""},
    {"SetProgress",      VsNameKind::Action, "Set Progress",          "Set Progress Bar",       ""},
    {"ShowFloatingText", VsNameKind::Action, "Show Floating Text",     "Show Floating Text",      ""},
    {"FadeScreen",       VsNameKind::Action, "Fade Screen",           "Fade Screen",            ""},
    {"SetCameraTarget",  VsNameKind::Action, "Set Camera Target",     "Set Camera Target",      ""},
    {"Zoom",             VsNameKind::Action, "Zoom Camera",           "Zoom",                   ""},
    {"SwitchCamera",     VsNameKind::Action, "Switch Camera",         "Switch Camera",          ""},
    {"PlaySoundAt",      VsNameKind::Action, "Play Sound Here",       "Play Sound At",          ""},
    {"StopSound",        VsNameKind::Action, "Stop Sound",            "Stop Sound",             ""},
    {"CallScript",       VsNameKind::Action, "Call Script",           "Call Script",            ""},
    {"SetProperty",      VsNameKind::Action, "Set Property",          "Set Property",           ""},
    {"CallMethod",       VsNameKind::Action, "Call Method",           "Call Method",            ""},
    {"AddComponent",     VsNameKind::Action, "Add Component",         "Add Component",          ""},
    {"SendMessage",      VsNameKind::Action, "Send Message",          "Send Message",           ""},
    {"Broadcast",        VsNameKind::Action, "Broadcast Message",     "Broadcast",              ""},
    {"RunSnippet",       VsNameKind::Action, "Run Text Snippet",      "Run Snippet",            ""},
    {"Proximity",        VsNameKind::Question, "Is Nearby",           "Proximity",              ""},
    {"IsDead",           VsNameKind::Question, "Is Dead",             "Is Dead",                ""},
    {"CanSee",           VsNameKind::Question, "Is Target Visible",   "Can See Target",         ""},
    {"ScoreGet",         VsNameKind::Reading, "Get Score",            "Score Get",              ""},
    {"GetMoveAxis",      VsNameKind::Reading, "Get Move Direction",   "Get Move Axis",          "axis"},
    {"GetProperty",      VsNameKind::Reading, "Get Property",         "Get Property",           ""},
    {"GetComponent",     VsNameKind::Reading, "Get Component",        "Get Component",          ""},
    {"FindByTag",        VsNameKind::Reading, "Get Object by Tag",    "Find By Tag",            "find tag"},
    {"RandomPick",       VsNameKind::Calculation, "Pick Random Item", "Random Pick",            ""},
    {"RandomPoint",      VsNameKind::Calculation, "Pick Random Point", "Random Point In Area", "centre center"},
    {"ShuffleList",      VsNameKind::Calculation, "Shuffle List",     "Shuffle",                ""},
    {"ListMin",          VsNameKind::Calculation, "Find Smallest",    "Min Of List",            "min"},
    {"ListMax",          VsNameKind::Calculation, "Find Largest",     "Max Of List",            "max"},
    {"NotAnd",           VsNameKind::Calculation, "Not and",           "Not and",                "nand"},
    {"NotOr",            VsNameKind::Calculation, "Not or",            "Not or",                 "nor"},
    {"AllTrue",          VsNameKind::Calculation, "All True",          "All True",               ""},
    {"AnyTrue",          VsNameKind::Calculation, "Any True",          "Any True",               ""},
    {"IsEven",           VsNameKind::Question,    "Is Even",           "Is Even",                ""},
    {"IsOdd",            VsNameKind::Question,    "Is Odd",            "Is Odd",                 ""},
    {"PickByIndex",      VsNameKind::Calculation, "Pick by Index",     "Pick by Index",          ""},
    {"FirstValid",       VsNameKind::Calculation, "First Valid",       "First Valid",            "coalesce"},
    {"BranchInOrder",    VsNameKind::Action,      "Branch in Order",   "Branch in Order",        "else if"},
    {"DoWhile",          VsNameKind::Action,      "Repeat While",      "Repeat While",           "do while"},
    {"ForStep",          VsNameKind::Action,      "Count With Step",   "Count With Step",        "for step reverse"},
    {"WaitUntil",        VsNameKind::Action,      "Wait Until",        "Wait Until",             ""},
    {"WaitWhile",        VsNameKind::Action,      "Wait While",        "Wait While",             ""},
    {"BecameTrue",       VsNameKind::Action,      "Became True",       "Became True",            "rising edge"},
    {"BecameFalse",      VsNameKind::Action,      "Became False",      "Became False",           "falling edge"},
    {"CountUntil",       VsNameKind::Action,      "Count Until",       "Count Until",            "counter target"},
    {"WeightedBranch",   VsNameKind::Action,      "Weighted Branch",   "Weighted Branch",        "random branch"},
    {"WaitSteady",       VsNameKind::Action,      "Wait Until Steady", "Wait Until Steady",      "debounce"},
    {"StepThrough",      VsNameKind::Action,      "Step Through",      "Step Through",           "multi gate"},
    {"WaitLimit",        VsNameKind::Action,      "Wait With Limit",   "Wait With Limit",        "timeout"},
    {"SetState",         VsNameKind::Action,      "Set State",         "Set State",              ""},
    {"GetState",         VsNameKind::Reading,     "Get State",         "Get State",              ""},
    {"IsInState",        VsNameKind::Question,    "Is in State",       "Is in State",            "enum"},
    {"WhenStateBecomes", VsNameKind::Action,      "When State Becomes","When State Becomes",     "on state enter"},
    {"WhenStateLeaves",  VsNameKind::Action,      "When State Leaves", "When State Leaves",      "on state exit"},
    {"HeldLong",         VsNameKind::Question,    "Has Held Long Enough", "Has Held Long Enough", "held for"},
    {"HappenedNear",     VsNameKind::Question,    "Has Happened Within", "Has Happened Within", "within time"},
    {"EveryWhile",       VsNameKind::Action,      "Every Few Seconds", "Every Few Seconds", "every n while"},
    {"EaseToward",       VsNameKind::Calculation, "Ease Toward", "Ease Toward", ""},
    {"BlendTime",        VsNameKind::Action,      "Blend Over Time", "Blend Over Time", "lerp tween"},
    {"Stopwatch",        VsNameKind::Action,      "Run Stopwatch", "Run Stopwatch", ""},
    {"IsSlightly",       VsNameKind::Question,    "Is Slightly True", "Is Slightly True", "fuzzy"},
    {"IsMostly",         VsNameKind::Question,    "Is Mostly True", "Is Mostly True", "fuzzy"},
    {"IsVery",           VsNameKind::Question,    "Is Very True", "Is Very True", "fuzzy"},
    {"PickBest",         VsNameKind::Calculation, "Pick Best Score", "Pick Best Score", "utility"},
    {"ShuffleBag",       VsNameKind::Calculation, "Draw Without Repeating", "Draw Without Repeating", "shuffle bag"},
    {"ChanceEachSecond", VsNameKind::Calculation, "Chance This Second", "Chance This Second", "probability"},
    {"TryFirst",         VsNameKind::Action,      "Try First", "Try First", "selector behaviour"},
    {"AllSucceed",       VsNameKind::Action,      "All Must Succeed", "All Must Succeed", "sequence behaviour"},
    {"FlipOutcome",      VsNameKind::Action,      "Flip Result", "Flip Result", "inverter"},
    {"AlwaysSucceed",    VsNameKind::Action,      "Always Succeed", "Always Succeed", "succeeder"},
    {"RepeatUntilFail",  VsNameKind::Action,      "Repeat Until Fail", "Repeat Until Fail", ""},
    {"WaitBetween",      VsNameKind::Action,      "Wait Between Tries", "Wait Between Tries", "cooldown decorator"},
    {"SucceedNow",       VsNameKind::Action,      "Succeed Now", "Succeed Now", ""},
    {"FailNow",          VsNameKind::Action,      "Fail Now", "Fail Now", ""},
    {"CheckOutcome",     VsNameKind::Action,      "Check Condition", "Check Condition", ""},
    {"InCone",           VsNameKind::Question,    "Is in Cone", "Is in Cone", "perception"},
    {"LineOfSight",      VsNameKind::Question,    "Has Line of Sight", "Has Line of Sight", ""},
    {"InsideArea",       VsNameKind::Question,    "Is Inside Area", "Is Inside Area", ""},
    {"CountNearby",      VsNameKind::Calculation, "Count Nearby", "Count Nearby", ""},
    {"NearestObject",    VsNameKind::Reading,     "Get Nearest Object", "Get Nearest Object", ""},
    {"FarthestObject",   VsNameKind::Reading,     "Get Farthest Object", "Get Farthest Object", ""},
    {"SortByDistance",   VsNameKind::Calculation, "Sort by Distance", "Sort by Distance", ""},
    {"WhenChanged",      VsNameKind::Action,      "When Value Changes", "When Value Changes", "watch"},
    {"DoUnless",         VsNameKind::Action,      "Run Unless", "Run Unless", "rule"},
    {"RememberValue",    VsNameKind::Action,      "Remember Value", "Remember Value", "save flag"},
    {"RecallValue",      VsNameKind::Reading,     "Get Remembered Value", "Get Remembered Value", ""},
    {"HealthEmpty",      VsNameKind::Action,      "When Health Runs Out", "When Health Runs Out", ""},
    {"HealthFull",       VsNameKind::Action,      "When Health is Full", "When Health is Full", ""},
    {"AddBuff",          VsNameKind::Action,      "Add Timed Buff", "Add Timed Buff", "stat modifier"},
    {"AdvanceObjective", VsNameKind::Action,      "Advance Objective", "Advance Objective", "quest"},
    {"AssertThis",       VsNameKind::Action,      "Assert This", "Assert This", ""},
    {"LogOnce",          VsNameKind::Action,      "Log Once", "Log Once", ""},
    {"DrawDebugLine",    VsNameKind::Action,      "Draw Debug Line", "Draw Debug Line", ""},
#include "generated/library_names.inc"
#include "generated/gplib_names.inc"
};

inline const VsName* FindVsName(const char* type) {
    if (!type) return nullptr;
    for (const VsName& n : kVsNames) if (std::strcmp(n.type, type) == 0) return &n;
    return nullptr;
}

inline std::string VsSearchKeywords(const char* type) {
    const VsName* n = FindVsName(type);
    if (!n) return {};
    std::string s = n->oldTitle ? n->oldTitle : "";
    if (n->extra && n->extra[0]) { if (!s.empty()) s += ' '; s += n->extra; }
    return s;
}

// ---- The style check (docs/visual_scripting_naming.md) ----------------------
inline bool VsBannedWord(const std::string& lower) {
    static const char* k[] = {
        "anim", "api", "bool", "dt", "euler", "float", "fov", "fps", "gameobject", "id", "idx",
        "ik", "int", "max", "min", "nav", "num", "obj", "pos", "prefab",
        "old", "quat", "rad", "rigidbody", "rot", "rpc", "string", "transform",
        "ui", "var", "vec", "vec3",
    };
    for (const char* w : k) if (lower == w) return true;
    return false;
}

inline bool VsSmallWord(const std::string& lower) {
    static const char* k[] = {"a", "and", "do", "if", "at", "by", "for", "in", "is", "of", "on", "or", "the", "to", "up"};
    for (const char* w : k) if (lower == w) return true;
    return false;
}

inline bool VsMajorWord(const std::string& word) {
    if (word.size() < 3) return false;
    if (!std::isupper((unsigned char)word[0])) return false;
    for (std::size_t i = 1; i < word.size(); ++i)
        if (!std::islower((unsigned char)word[i])) return false;
    return true;
}

// Empty string means the title is fine. Otherwise a reason a person can read.
inline std::string LintVsTitle(const char* titleIn, VsNameKind kind) {
    if (!titleIn || !titleIn[0]) return "the name is empty";
    const std::string title = titleIn;
    if (title.front() == ' ' || title.back() == ' ') return "the name has a stray space";
    std::vector<std::string> words;
    std::string cur;
    for (char c : title) {
        if (c == ' ') {
            if (cur.empty()) return "the name has a double space";
            words.push_back(cur); cur.clear();
        } else cur += c;
    }
    if (cur.empty()) return "the name has a stray space";
    words.push_back(cur);
    for (std::size_t i = 0; i < words.size(); ++i) {
        const std::string& w = words[i];
        const std::string low = VsLower(w);
        if (VsBannedWord(low)) return "\"" + w + "\" is jargon or an abbreviation; say it in ordinary words";
        const bool smallWord = VsSmallWord(low);
        bool capSmall = smallWord && !w.empty() && std::isupper((unsigned char)w[0]);
        for (std::size_t k = 1; capSmall && k < w.size(); ++k)
            if (!std::islower((unsigned char)w[k])) capSmall = false;
        if (i == 0) {
            if (!(VsMajorWord(w) || capSmall))
                return "\"" + w + "\" should be a full word starting with a capital";
        } else if (smallWord) {
            if (w != low) return "small word \"" + w + "\" stays lowercase";
        } else if (!VsMajorWord(w)) {
            return "\"" + w + "\" should be a full word (no symbols, digits, or abbreviations)";
        }
    }
    auto starts = [&](const char* p) { return title.rfind(p, 0) == 0; };
    if (kind == VsNameKind::Event && !starts("On ")) return "an event starts with \"On \"";
    if (kind == VsNameKind::Question && !(starts("Is ") || starts("Has "))) return "a yes-or-no value starts with \"Is \" or \"Has \"";
    if (kind == VsNameKind::Reading && !starts("Get ")) return "a reading starts with \"Get \"";
    if (kind == VsNameKind::Action && (starts("On ") || starts("Get ") || starts("Is ") || starts("Has ")))
        return "an action starts with a verb (Play, Wait, Move, Set), not On, Get, Is, or Has";
    return {};
}

inline std::string LintVsPin(const char* pin) {
    if (!pin || !pin[0]) return {};   // an unlabeled flow pin
    return LintVsTitle(pin, VsNameKind::Calculation);
}

} // namespace okay::editor::vsed
