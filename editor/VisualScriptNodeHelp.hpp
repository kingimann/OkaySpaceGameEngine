#pragma once
// Plain-language help for the visual script node browser: one line per
// category and a short "what it does" for every node type in Registry().
// Keyed by the node's serialization type; a node with no entry simply shows
// its pins without a description.
#include "VisualScriptPlain.hpp"
#include "okay/VisualScript/QuickBlocks.hpp"
#include "okay/VisualScript/VsCustomNodes.hpp"
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <unordered_map>

namespace okay::editor::vsed {

// What each category is for (VsCat order).
inline const char* VsCatBlurb(int cat) {
    static const char* blurbs[] = {
        "Where a script starts. Every chain begins with an event: when the game starts, every frame, "
        "on a key press, a click, a collision or a message from another object.",
        "Control the order and timing: choose a path with Branch, wait, repeat, loop, run once, "
        "or only let the flow through every so often.",
        "Remember values while the game runs: numbers, text or true/false on this object, "
        "variables on other objects, and saved values that survive a restart.",
        "Work with numbers and 3D vectors: arithmetic, rounding, random numbers, easing, "
        "trigonometry, distances and directions.",
        "True / false questions: compare values, combine conditions with And / Or / Not, "
        "or pick between two values.",
        "Read the player and the clock: keys, mouse buttons and position, the movement axes, "
        "time, frame count and this object's speed.",
        "Where things are: read and set position, rotation and scale, move or turn objects, "
        "and find objects by name or tag.",
        "Make things happen: print, play sounds and animations, spawn and destroy objects, "
        "push with physics, change colour, text and UI, switch scenes.",
        "Values and text: fixed values, building and editing text, converting numbers to text, "
        "and the data that arrives with events and collisions.",
        "Online play and Steam: host or join a game, sync variables, send messages and RPCs, "
        "spawn networked objects, achievements, stats and leaderboards.",
        "The engine API C#-style scripts use, as nodes: GameObject, Transform, Rigidbody, Vector3, "
        "Input, Time, Mathf and Debug. Each node does exactly what its line of script does.",
        "Every text-script builtin, one node each (Fn.print, Fn.move, ...). Search for the builtin name. "
        "Wire only the arguments that builtin takes.",
    };
    return (cat >= 0 && cat < (int)(sizeof blurbs / sizeof blurbs[0])) ? blurbs[cat] : "";
}

inline const char* VsStepCatBlurb(bool cond) {
    return cond ? "Ready-made checks (Is Grounded, Has Tag, Is Visible...) that branch into True / False "
                  "without wiring any math."
                : "Ready-made steps (Move, Jump, Play Sound, Show Message...) you can drop in and set up "
                  "in the node, no wiring needed.";
}

inline const char* VsNodeHelpRaw(const char* type) {
    // A custom node (feature map 24.3): its own @help text, then where it is written.
    if (type && okay::vs::IsCustomNodeType(type)) {
        okay::vs::VsNodeInfo info;
        if (!okay::vs::CustomVsNodeInfo(type, info)) return "A custom node whose script is missing. It keeps its wires but does not run until the script is back.";
        static std::map<std::string, std::string> kept;   // type -> text (replaced when the script changes)
        const std::string lang = info.language == "lua" ? "Lua" : info.language == "cs" ? "C#" : "OkayScript";
        std::string file = info.source;
        if (const std::size_t sl = file.find_last_of("/\\"); sl != std::string::npos) file = file.substr(sl + 1);
        std::string text = info.help.empty() ? std::string("A node you made.") : info.help;
        text += " Written in " + lang + (file.empty() ? std::string() : " in " + file + ", line " + std::to_string(info.line)) +
                ". Right-click it to open its script and change it.";
        if (!info.base.empty()) text += " It is based on the built-in node " + info.base + ", which runs first.";
        std::string& slot = kept[type];
        slot = text;
        return slot.c_str();
    }
    if (const okay::vs::QuickBlock* qb = okay::vs::FindQuickBlock(type ? type : "")) return qb->description;
    if (type && std::strncmp(type, "Fn.", 3) == 0) {
        if (std::strcmp(type, "Fn.get_clipboard_text") == 0)
            return "The text on the clipboard. Empty when there is nothing to paste.";
        if (std::strcmp(type, "Fn.set_clipboard_text") == 0)
            return "Puts the text wired into First onto the clipboard. Control characters are removed, and text past the limit is cut short.";
        const std::string t = type;
        // Vehicles (docs/gameplay/vehicles.md). First is the vehicle (its object name); leave it empty for the object this graph is on.
        if (t == "Fn.Vehicle.SetSetting") return "Changes one setting of a vehicle while the game runs. First is the vehicle, Second is the setting's name (like maxSpeed or grip), Third is the new number. Gives 1 when it worked, 0 for an unknown name.";
        if (t == "Fn.Vehicle.GetSetting") return "Reads one setting of a vehicle. First is the vehicle, Second is the setting's name.";
        if (t == "Fn.Vehicle.ApplyPreset") return "Turns a vehicle into a kind of vehicle: Sedan, Sports Car, Muscle Car, Pickup, Heavy Truck, Bus, Buggy, Rally Car or Drift Car. First is the vehicle, Second is the name.";
        if (t == "Fn.Vehicle.SetThrottle") return "Presses the gas by First (the vehicle) Second, 0 to 1. Use it to drive a vehicle from a script.";
        if (t == "Fn.Vehicle.SetBrake") return "Presses the brake, 0 to 1. At a standstill the brake also reverses the vehicle.";
        if (t == "Fn.Vehicle.SetSteer") return "Turns the wheel. -1 is full left, 1 is full right.";
        if (t == "Fn.Vehicle.SetHandbrake") return "Pulls the handbrake (1) or lets it go (0). Pull it while turning to drift.";
        if (t == "Fn.Vehicle.Boost") return "Switches the boost on (1) or off (0). It uses up the boost tank and needs the boost setting on.";
        if (t == "Fn.Vehicle.Horn") return "Presses the horn (1) or lets it go (0).";
        if (t == "Fn.Vehicle.Lights") return "Switches the headlights on (1) or off (0). Objects in the vehicle whose name starts with Headlight are shown or hidden.";
        if (t == "Fn.Vehicle.ClearInput") return "Hands the pedals and wheel back to the player. Set Throttle, Brake, Steer, Handbrake and Boost also let go by themselves half a second after the last time they were called.";
        if (t == "Fn.Vehicle.Recover") return "Puts the vehicle back on its wheels, a little above where it is.";
        if (t == "Fn.Vehicle.Eject") return "Throws the driver out beside the vehicle. Gives 1 when someone was driving.";
        if (t == "Fn.Vehicle.Enter") return "Makes a person (Second, an object name) sit in the vehicle's driver seat. Gives 1 when it worked.";
        if (t == "Fn.Vehicle.Speed") return "How fast the vehicle goes, in metres per second. Negative when it reverses.";
        if (t == "Fn.Vehicle.Gear") return "The gear: 1 and up going forward, -1 in reverse.";
        if (t == "Fn.Vehicle.Rpm") return "How fast the engine is turning (revolutions per minute).";
        // Camera rigs and effects (docs/gameplay/cameras.md).
        if (t == "Fn.Camera.Shake") return "Shakes the main camera. First is a word (impact, explosion, footstep or handheld), Second is how strong, 0 to 1. A number alone is the old shake.";
        if (t == "Fn.Camera.BlendTo") return "Cuts or blends to a camera shot and keeps it. First is the shot's object name, Second is the seconds to blend. An empty name goes back to the shot with the highest priority.";
        if (t == "Fn.Camera.SetTarget") return "Makes the camera shot that is showing follow and look at the object named in First.";
        if (t == "Fn.Camera.AddToGroup") return "Adds the object named in First to the group the shot frames. The camera steps back to keep everyone in view.";
        if (t == "Fn.Camera.RemoveFromGroup") return "Takes the object named in First out of the group. With no name it empties the group.";
        if (t == "Fn.Camera.FovKick") return "A quick punch of the view: it widens by First degrees and settles back over Second seconds.";
        if (t == "Fn.Camera.SetFovOffset") return "Holds the view wider or narrower by First degrees (a sprint, aiming). Second is the seconds to ease there. 0 eases back.";
        if (t == "Fn.Camera.HitPulse") return "Darkens the edges of the screen for a moment, like being hit. First is how strong, 0 to 1.";
        if (t == "Fn.Camera.SetHandheld") return "A steady slight wobble, like a held camera. First is how much, 0 to 1. 0 switches it off.";
        if (t == "Fn.get_monitor") return "The name of the monitor the game is using. Empty when none was chosen.";
        if (t == "Fn.get_monitors") return "The names of the monitors connected right now.";
        if (t == "Fn.set_monitor") return "Use a connected monitor. First is its name, or its number starting at 0.";
        if (t == "Fn.get_display_mode") return "How the window is shown: windowed, borderless or fullscreen.";
        if (t == "Fn.set_display_mode") return "Show the game windowed, borderless or fullscreen. First is that word.";
        if (t == "Fn.get_display_width") return "The chosen width in pixels, or 0 when the game is using its own size.";
        if (t == "Fn.get_display_height") return "The chosen height in pixels, or 0 when the game is using its own size.";
        if (t == "Fn.set_display_resolution") return "Set the width and height in pixels. First is the width, Second is the height.";
        if (t == "Fn.get_refresh_rate") return "The chosen refresh rate in hertz, or 0 when the monitor may choose.";
        if (t == "Fn.set_refresh_rate") return "Set the refresh rate in hertz. First is the rate. 0 lets the monitor choose.";
        if (t == "Fn.get_display_resolutions") return "The sizes the current monitor offers, as text like 1920 x 1080.";
        if (t == "Fn.get_refresh_rates") return "The refresh rates for a size. First and Second are the width and height; leave them empty for the current size.";
        if (t == "Fn.begin_display_confirm") return "Remember the current display and start the 10-second question: keep these settings, or put the old ones back.";
        if (t == "Fn.keep_display_settings") return "Keep the display change and stop the countdown.";
        if (t == "Fn.revert_display_settings") return "Put the previous monitor, mode, size and refresh rate back.";
        if (t == "Fn.get_display_confirm_seconds") return "How many seconds are left to keep the display change. 0 when no question is waiting.";
        // The builtins that end the game or replace the scene say so, because they cannot be undone mid-play.
        if (t.find("quit") != std::string::npos || t.find("Quit") != std::string::npos)
            return "Closes the game. Anything that is not saved is lost. Requires nothing wired.";
        if (t.find("load_scene") != std::string::npos || t.find("LoadScene") != std::string::npos)
            return "Switches to another scene. The scene that is playing is replaced, so anything that is not saved is lost. "
                   "Requires the scene name (First), or its number for the index version.";
    }
    if (type && std::strncmp(type, "Fn.", 3) == 0) {
        const std::string fn = type;
        if (fn == "Fn.box_cast")
            return "Sweeps a flat box. Arguments: centre x y, half width height, direction x y, then distance, layers, ignore triggers, angle in degrees. The hit name comes back; ray_* has the details.";
        if (fn == "Fn.capsule_cast")
            return "Sweeps a flat capsule. Arguments: start x y, end x y, radius, direction x y, then distance, layers, ignore triggers. The hit name comes back; ray_* has the details.";
        if (fn == "Fn.overlap_box")
            return "Names of the objects inside a flat box: centre x y, half width height, then layers, ignore triggers, angle in degrees.";
        if (fn == "Fn.overlap_capsule")
            return "Names of the objects inside a flat capsule: start x y, end x y, radius, then layers and ignore triggers.";
        if (fn == "Fn.add_explosion_force")
            return "Shoves this object's 2D body away from a point. Arguments: centre x y, force, radius, and an optional upward bias. Nothing past the radius moves.";
    }
    if (type && std::strncmp(type, "Fn.", 3) == 0)
        return "Does this job on this object. Fill in only the boxes it needs (First, Second, Third, Fourth). "
               "If it cannot work, this block shows an error. Search for its name to find it.";
    static const std::unordered_map<std::string, const char*> help = {
        // ---- Events ----
        {"OnStart",        "Runs once when the object starts (the scene loads or the object is spawned)."},
        {"OnDestroy",      "Runs once, just before this object is removed from the scene."},
        {"OnUpdate",       "Runs every frame. Put movement and checks that must happen all the time here."},
        {"OnLateUpdate",   "On Late Update. Runs every frame after On Every Frame. Good for a camera that follows something."},
        {"OnFixedUpdate", "On Physics Update. Runs on a steady clock, 50 times a second, before On Every Frame. A long or a short frame does not change how often it runs, so movement here does not speed up when the game stutters."},
        {"OnEnable",      "On Enabled. Runs when this object is switched on."},
        {"OnDisable",     "On Disabled. Runs when this object is switched off during play."},
        {"OnDestroy",      "Runs when this object is about to be destroyed."},
        {"Self",           "This object, the one this graph is attached to."},
        {"Other",          "The other object from a collision, a trigger, or a click."},
        {"FindObject",     "The first active object with this name, or no object when none exists. Requires a scene."},
        {"GetName",        "The name of this object."},
        {"GetTag",         "The tag of this object."},
        {"Return",         "Leaves the current function and gives back whatever is wired into it. Requires a function."},
        {"SetLocal",       "Remembers Value under this name until the function returns. Requires a function."},
        {"GetLocal",       "The value remembered under this name inside the current function. Requires a function."},
        {"OnTimer",        "Runs every N seconds, e.g. a spawner or a pulse. Set the interval in the node."},
        {"OnKey",          "Runs once when the chosen key is pressed."},
        {"OnKeyUp",        "Runs once when the chosen key is let go."},
        {"OnTap",          "Runs once when a finger taps the screen."},
        {"OnDoubleTap",    "Runs once when a finger taps twice, close together."},
        {"OnLongPress",    "Runs once when a finger is held still for half a second."},
        {"OnSwipe",        "Runs once when a finger flicks across the screen. Leave the box empty for any direction, or type up, down, left or right."},
        {"OnPinch",        "Runs while two fingers move apart or together."},
        {"OnRotate",       "Runs while two fingers twist. The angle is in degrees, positive counter-clockwise."},
        {"GestureSwipeDirection", "The direction of this frame's swipe: up, down, left or right. Empty when there was no swipe."},
        {"GesturePinchScale", "How far apart two fingers are compared with where the pinch began. 1 means unchanged."},
        {"GestureTwist",   "How far two fingers have twisted, in degrees. Positive is counter-clockwise."},
        {"OnClick",        "Runs when this object (or this UI button) is clicked."},
        {"OnMouseDown",    "Runs when a mouse button goes down over this object."},
        {"OnMouseUp",      "Runs when a mouse button is released over this object."},
        {"OnMouseEnter",   "Runs once when the mouse pointer moves onto this object."},
        {"OnMouseExit",    "Runs once when the mouse pointer leaves this object."},
        {"OnMouseOver",    "Runs every frame while the mouse pointer is over this object."},
        {"OnCollision",    "On Collision Start. Runs when this object first touches another solid object. Other Name and Other Tag say what it hit."},
        {"OnCollisionStay","On Collision Stay. Runs every frame while this object keeps touching another solid object."},
        {"OnCollisionExit","On Collision End. Runs once when this object stops touching something it collided with."},
        {"OnOverlapBegin",      "On Area Entered. Runs when something enters this object's trigger area (a collider set to Trigger)."},
        {"OnOverlapEnd",  "On Area Left. Runs once when something leaves this object's trigger area."},
        {"OnOverlapContinue",  "On Still in Area. Runs every frame while something stays inside this object's trigger area (a healing zone, lava)."},
        {"OnAnimEvent",    "Runs when an animation fires an event. Leave the name blank to catch every event."},
        {"OnEvent",        "Runs when another script sends this event name (Send Event / Broadcast Event). Value is what it sent."},
        // ---- Flow ----
        {"Branch",         "Goes out True or False depending on the condition wired into Condition."},
        {"Sequence",       "Runs First, then Second, in that order, every time it runs."},
        {"Once",           "Run Once. Lets the flow through the first time only; after that it stops here."},
        {"Timer",          "Every Seconds. Lets the flow through at most once each interval. Put it under On Every Frame so an action repeats. A long frame keeps the leftover time, so the next one is not late."},
        {"Wait",           "Wait Once. The first time, pauses until the seconds have passed, then lets the flow through every time after that."},
        {"Delay",          "Wait Seconds. Pauses this chain for the seconds you set, then carries on. Reaching it again waits again."},
        {"Cooldown",       "Lets the flow through, then blocks it for the seconds you set. Stops an attack or a jump being spammed."},
        {"Gate",           "Lets the flow through only while Open is true. A value that is not a real number stays shut."},
        {"FlipFlop",       "Alternates between First and Second each time it runs."},
        {"FunctionStart",  "Starts a reusable function. A Delay or Wait in its body pauses whoever called it; arguments and locals are still there when it continues."},
        {"CallFunction",   "Runs a function in this graph. If that function hits a Delay or Wait, this node waits too, then carries on with the returned values."},
        {"RunGraph",       "Runs another graph's event on this object (file.okayvs, or file.okayvs|EventName). Variables are shared. A Delay in that graph pauses this node, and that wait is kept if this graph is reloaded."},
        {"ForLoop",        "Runs Body once for every number from First to Last (Index is the current number), then runs Done."},
        {"Repeat",         "Runs Body N times in a row, right away."},
        {"While",          "Runs Body again and again while Cond is true (checked before each run), then runs Done."},
        {"ForEach",        "Runs Body once for every item in a list (Item and Index say which), then runs Done. A Delay in the body waits before the next item."},
        {"ForEachMap",     "Runs Body once for every entry in a map, keys in order (Key and Value say which), then runs Done. Break leaves early. A Delay waits before the next entry."},
        {"Break",          "Leaves the loop whose Body this is; the loop goes on to Done."},
        {"Continue",       "Skips the rest of this run of a loop's Body; the loop goes on to the next item."},
        {"NewList",        "A new, empty list. Keep it in a variable, then List Add to it. The text field can name the item type (Number, Vector3...) so the checker catches wrong items."},
        {"NewMap",         "A new, empty map (names to values). Keep it in a variable, then Map Set into it. The text field can name the value type so the checker catches wrong values."},
        {"MapSet",         "Stores Value under Key in a map. The same map variable sees it everywhere."},
        {"MapRemove",      "Removes Key from a map. Removing a key that isn't there does nothing."},
        {"MapGet",         "The value stored under Key, and Found (false when the key isn't in the map)."},
        {"MapHas",         "True when the map has this key."},
        {"MapKeys",        "Every key in the map, as a list, in sorted order."},
        {"MapValues",      "Every value in the map, as a list, in key order."},
        {"ListAdd",        "Adds an item to the end of a list."},
        {"ListRemoveAt",   "Removes the item at an index (the first is 0)."},
        {"ListGet",        "The item at an index (the first is 0)."},
        {"ListLength",     "How many items a list has."},
        {"ListInsert",     "Puts an item into a list at an index (0 = the front); the items after it move up. An index past the end is reported and nothing changes."},
        {"ListSet",        "Replaces the item at an index. An index outside the list is reported and nothing changes."},
        {"ListFind",       "The index of the first item equal to Item (-1 and Found = false when it isn't there)."},
        {"ListRemoveItem", "Removes the first item equal to Item. Removed says whether there was one."},
        {"ListSort",       "Sorts the list in place, smallest first (Descending = largest first). Numbers sort as numbers, text alphabetically, mixed lists by kind."},
        {"ListReverse",    "Reverses the list in place."},
        {"ListClear",      "Removes every item from the list."},
        {"ListCopy",       "A new list with the same items. Deep also copies lists and maps inside it; without it they stay shared."},
        {"MapClear",       "Removes every entry from the map."},
        {"MapCount",       "How many entries a map has."},
        {"MapCopy",        "A new map with the same entries. Deep also copies lists and maps inside it; without it they stay shared."},
        {"ListAppend",     "Adds every item of Other to the end of List. Appending a list to itself doubles it."},
        {"ListSlice",      "A new list with Count items starting at Start (nothing wired into Count means everything from Start). Start past the end of the list is reported."},
        {"ListPop",        "Removes the last item of a list and gives it back. On an empty list Popped is false and nothing changes."},
        {"MapGetOr",       "The value stored under Key, or Default when the map has no such key."},
        {"MapMerge",       "Copies every entry of From into Into. A key in both takes the value from From."},
        {"StructNew",      "A new struct of the type named in the text field, every field at its default. Declare structs in the Variables panel."},
        {"StructGet",      "Reads one field of a struct. A field the struct doesn't have is reported."},
        {"StructSet",      "Sets one field of a struct. The value must fit the field's type, or it is reported and nothing changes."},
        {"MakeColor",      "A colour from red, green, blue and alpha, each 0 to 1 (alpha defaults to 1)."},
        {"SplitColor",     "The red, green, blue and alpha of a colour, each 0 to 1."},
        {"ListContains",   "True when the list has this item."},
        {"AllWithTag",     "Every active object with this tag, as a list (walk it with For Each)."},
        {"GetSceneVar",    "Reads a scene variable: shared by every graph in this scene."},
        {"SetSceneVar",    "Sets a scene variable: every graph in this scene sees it."},
        {"AddSceneVar",    "Adds to a scene variable (a shared score, a counter...)."},
        {"GetGlobalVar",   "Reads a global variable: kept when another scene loads."},
        {"SetGlobalVar",   "Sets a global variable: it's kept when another scene loads."},
        {"AddGlobalVar",   "Adds to a global variable (total coins across levels...)."},
        {"OnVarChanged",   "Runs when this object's variable changes, with its new Value and the Old one."},
        {"OnSceneVarChanged",  "Runs when a scene variable changes, with its new Value and the Old one."},
        {"OnGlobalVarChanged", "Runs when a global variable changes, with its new Value and the Old one."},
        {"DoN",            "Run a Number of Times. Lets the flow through that many times only. Count says how many times it has passed."},
        {"SwitchString",   "Picks an output by name. List the cases in the text field, comma separated, or use + case. Default is the last pin. Anything that matches none of them goes out Default."},
        {"SwitchCases",    "Picks an output by whole number. List the cases in the text field, comma separated, or use + case. Default is the last pin."},
        {"LatchGate",      "Remembers open or closed. Starts closed (type open to start open). Open, Close and Toggle are true/false pulses, applied in that order, then the flow passes only while it is open."},
        {"IsValid",        "True when an object reference still exists, a name finds an object, or a number is finite. False for a destroyed object, a blank name, or NaN."},
        {"CallScript",     "Calls a function on this object's text script, passing Argument, and reads back what the function returned."},
        {"EveryN",         "Lets the flow through every Nth time it runs (e.g. N = 3: every third time)."},
        {"Counter",        "Counts how many times it has run (read it from Count). Wire true into Reset to start again from 0."},
        {"SwitchInt",      "Picks an output by number: 0, 1 or 2, or Default for any other value."},
        {"ChanceBranch",   "Goes out True with the given chance (0 to 1, e.g. 0.25 = 25%), otherwise False."},
        {"FunctionStart",  "The start of a function you can call from Call Function. Name it in the node."},
        {"Return",         "Leaves the function that is running and goes back to whoever called it."},
        {"CallFunction",   "Runs a function in this graph by name, then carries on."},
        {"SetLocal",       "Stores a value under a name that only this function can see."},
        {"GetLocal",       "Reads a value stored with Set Local in the function that is running."},
        // ---- Variables ----
        {"GetVar",         "Reads a variable on this object by name."},
        {"SetVar",         "Stores Value in a variable on this object (creates it if it doesn't exist)."},
        {"AddVar",         "Adds Amount to a number variable, e.g. +1 to score or -10 to health."},
        {"Toggle",         "Flips a true/false variable: true becomes false and false becomes true."},
        {"GetObjectVar",   "Reads a variable from another object, named in Target."},
        {"SetObjectVar",   "Stores Value in a variable on another object, named in Target."},
        {"SaveValue",      "Saves Value under a key on the player's computer, so it is still there next time the game runs."},
        {"LoadValue",      "Loads a value saved with Save Value. Default is used when nothing has been saved yet."},
        // ---- Math ----
        {"Add",            "A + B."},
        {"Sub",            "A - B."},
        {"Mul",            "A x B."},
        {"Div",            "A / B."},
        {"Mod",            "The remainder of A / B (e.g. 7 mod 3 = 1). Useful for wrapping counters."},
        {"Pow",            "A to the power B (A^B)."},
        {"Min",            "The smaller of A and B."},
        {"Max",            "The larger of A and B."},
        {"Average",        "Halfway between A and B."},
        {"Abs",            "The number without its sign: -5 becomes 5."},
        {"Neg",            "Flips the sign: 5 becomes -5."},
        {"Sign",           "-1 for negative numbers, 1 for positive, 0 for zero."},
        {"Sqrt",           "Square root."},
        {"Exp",            "e raised to the input."},
        {"Log",            "Natural logarithm (ln)."},
        {"Floor",          "Rounds down to a whole number: 2.7 becomes 2."},
        {"Ceil",           "Rounds up to a whole number: 2.1 becomes 3."},
        {"Round",          "Rounds to the nearest whole number."},
        {"Frac",           "Just the part after the decimal point: 2.75 becomes 0.75."},
        {"Snap",           "Rounds Value to the nearest multiple of Step (grid snapping)."},
        {"Clamp",          "Keeps Value between Min and Max."},
        {"Saturate",       "Keeps the value between 0 and 1."},
        {"OneMinus",       "1 minus the input. Turns 0..1 around (0 becomes 1)."},
        {"Wrap",           "Wraps Value back into Min..Max, so going past Max starts again at Min."},
        {"Repeat01",       "Loops T between 0 and Length, like a saw wave. Good for looping motion."},
        {"PingPong",       "Moves T back and forth between 0 and Length."},
        {"Lerp",           "Blends from A to B by T (0 = A, 1 = B, 0.5 = halfway)."},
        {"InverseLerp",    "The opposite of Lerp: how far Value is between A and B, as 0..1."},
        {"Remap",          "Converts Value from one range to another, e.g. 0..100 health to 0..1 bar width."},
        {"SmoothStep",     "A smooth 0..1 curve as X goes from Edge0 to Edge1."},
        {"EaseIn",         "Shapes a 0..1 value so it starts slow and speeds up."},
        {"EaseOut",        "Shapes a 0..1 value so it starts fast and slows down at the end."},
        {"EaseInOut",      "Shapes a 0..1 value so it starts and ends slowly."},
        {"MoveTowardsValue","Moves Current towards Target by at most Max Step. Smooth counting without overshooting."},
        {"Random",         "A random number between 0 and 1."},
        {"RandomRange",    "A random number between Min and Max."},
        {"RandomInt",      "A random whole number from Min to Max (both included)."},
        {"Noise",          "Smooth random (Perlin) noise for X, Y. Nearby inputs give similar values; good for wobble and terrain."},
        {"Sin",            "Sine of an angle in radians. Wire in Time for a smooth wave."},
        {"Cos",            "Cosine of an angle in radians."},
        {"Tan",            "Tangent of an angle in radians."},
        {"Asin",           "Arc sine: the angle (radians) for a sine value."},
        {"Acos",           "Arc cosine: the angle (radians) for a cosine value."},
        {"Atan2",          "The angle (radians) of the direction X, Y. Use it to aim at something."},
        {"Deg2Rad",        "Converts degrees to radians."},
        {"Rad2Deg",        "Converts radians to degrees."},
        {"DeltaAngle",     "The shortest turn from one angle to another, in degrees (-180..180)."},
        {"Distance2D",     "The distance between two points (X1, Y1) and (X2, Y2)."},
        {"VecX",           "The X part of a vector."},
        {"VecY",           "The Y part of a vector."},
        {"VecZ",           "The Z part of a vector."},
        {"Vec3Add",        "Adds two vectors."},
        {"Vec3Sub",        "Subtracts vector B from A. B to A gives the direction from B to A."},
        {"Vec3Scale",      "Multiplies a vector by a number (makes it longer or shorter)."},
        {"Vec3Negate",     "Points a vector the opposite way."},
        {"Vec3Length",     "How long a vector is."},
        {"Vec3Normalize",  "The same direction with length 1."},
        {"Vec3Dot",        "Dot product: how much two directions point the same way (1 same, 0 sideways, -1 opposite, for unit vectors)."},
        {"Vec3Cross",      "Cross product: a vector at right angles to both A and B."},
        {"Vec3Distance",   "The distance between two points."},
        {"Vec3Lerp",       "Blends from point A to point B by T (0..1)."},
        // ---- Logic ----
        {"Compare",        "Compares A and B with the chosen test (<, >, =, ...) and gives true or false."},
        {"Equals",         "True when A and B are the same."},
        {"NotEquals",      "True when A and B are different."},
        {"Approx",         "True when A and B are nearly equal. Safer than Equals for decimal numbers."},
        {"Between",        "True when Value is between Min and Max (inclusive)."},
        {"And",            "True only when both A and B are true."},
        {"Or",             "True when A or B (or both) is true."},
        {"Xor",            "True when exactly one of A and B is true."},
        {"Not",            "Turns true into false and false into true."},
        {"Chance",         "True with the given chance each time it is read (e.g. 0.1 = 10%)."},
        {"HasVar",         "True when this object has a variable with that name."},
        {"Select",         "Gives A when Cond is true, otherwise B."},
        {"Contains",       "True when Text contains Part."},
        {"Condition",      "A ready-made check (Is Grounded, Has Tag...). Pick it in the node; goes out True or False."},
        // ---- Input ----
        {"Key",            "True while the chosen key is held down."},
        {"KeyDown",        "True only on the frame the chosen key is pressed."},
        {"KeyUp",          "True only on the frame the chosen key is released."},
        {"AxisX",          "Left / right input from -1 to 1 (A/D, arrow keys or a gamepad stick)."},
        {"AxisY",          "Up / down input from -1 to 1 (W/S, arrow keys or a gamepad stick)."},
        {"MouseX",         "The mouse pointer's X position on screen."},
        {"MouseY",         "The mouse pointer's Y position on screen."},
        {"MouseButton",    "True while a mouse button is held (0 left, 1 right, 2 middle)."},
        {"MouseButtonDown","True only on the frame a mouse button is pressed."},
        {"MouseGround",    "Where the cursor meets the floor at this object's height. Needs a camera. Example: click, then walk to X and Z."},
        {"MouseWheel",     "How far the scroll wheel moved this frame."},
        {"ShowCursor",     "Shows or hides the mouse cursor."},
        {"Time",           "Seconds since the game started."},
        {"FrameTime",      "Seconds since the last frame. Multiply speeds by it so movement is the same on every computer."},
        {"TimeScale",      "How fast game time runs (1 normal, 0.5 slow motion, 0 paused)."},
        {"FrameCount",     "How many frames have been drawn since the game started."},
        {"VelX",           "This object's speed along X (from its Rigidbody)."},
        {"VelY",           "This object's speed along Y (from its Rigidbody)."},
        {"VelZ",           "This object's speed along Z (from its Rigidbody)."},
        {"Raycast",        "True when a line from the origin in the given direction hits a 2D collider within Max Dist."},
        {"Raycast3D",      "Shoots an invisible line (from this object, forward, unless you wire Origin / Direction) and tells you what it hit, where, and how far away."},
        {"SphereCast3D",   "Like Raycast 3D but with a thick ball instead of a thin line, so it can't slip through small gaps."},
        {"RaycastAll3D",   "Everything a line passes through, nearest first: how many, their names, and the closest one."},
        {"OverlapSphere3D","The objects inside a ball around a point (this object if Center is unwired). Great for explosions and pickups nearby."},
        {"OverlapBox3D",   "The objects inside a box around a point. Half Size is half the box's width, height and depth."},
        {"BoxCast2D",      "Sweeps a flat box through the side view and reports the first thing it touches, where, and how far. Z is ignored. Angle is degrees. The layer list is a dropdown; blank means every layer."},
        {"CapsuleCast2D",  "Sweeps a capsule (a line with round ends) through the side view. Unwired, it stands on this object and points to the right. Skips triggers."},
        {"OverlapBox2D",   "The objects inside a flat rectangle. Angle turns it, in degrees. 0 lines the box up with the axes. This object is left out."},
        {"OverlapCapsule2D","The objects inside a flat capsule. Segment Start and Segment End are the inner line; Radius is the round ends."},
        {"AddExplosionForce","Shoves this object's 2D body away from Blast Point. The push fades to nothing at Blast Radius. Upward Bias pops it up as well as out."},
        // ---- Transform ----
        {"GetX",           "This object's X position."},
        {"GetY",           "This object's Y position."},
        {"GetZ",           "This object's Z position."},
        {"GetPosition",    "This object's position as a vector."},
        {"GetRotation",    "This object's rotation as X, Y, Z angles in degrees."},
        {"GetScale",       "This object's scale as a vector."},
        {"ForwardVector",  "The direction this object is facing: its -Z axis, the way Look At turns it (cameras and characters face -Z too)."},
        {"RightVector",    "The direction to this object's right."},
        {"UpVector",       "The direction above this object."},
        {"MoveByXYZ",      "Moves this object by X, Y, Z from where it is now."},
        {"MoveBy",         "Moves this object by an offset vector."},
        {"SetPosition",    "Puts this object at X, Y, Z."},
        {"SetPositionVec", "Puts this object at a position vector."},
        {"Teleport",       "Moves an object (this one by default) straight to X, Y, Z. Leave an input empty to keep that axis."},
        {"Rotate",         "Turns this object by Deg degrees (2D)."},
        {"Rotate3",        "Turns this object by X, Y, Z degrees."},
        {"SetRotation",    "Sets this object's 2D rotation to Deg degrees."},
        {"SetRotation3",   "Sets this object's rotation to X, Y, Z degrees."},
        {"SetScale",       "Sets this object's size."},
        {"LookAt",         "Turns this object to face another object (by name, or the one it hit)."},
        {"MoveTowards",    "Moves this object towards another object at Speed units per second."},
        {"ObjectExists",   "True when an object with that name is in the scene."},
        {"ObjectPosition", "The position of an object by name (or self / other)."},
        {"DistanceTo",     "How far this object is from another object."},
        {"SelfName",       "This object's name."},
        {"Self",           "This object. Wire it into a node that asks for an object."},
        {"Other",          "The other object from the event that just ran, such as the one this object bumped."},
        {"FindObject",     "The object with this name, or nothing if there isn't one."},
        {"GetName",        "The name of an object. Leave the target empty to read this object's name."},
        {"GetTag",         "The tag of an object. Leave the target empty to read this object's tag."},
        {"FindWithTag",    "The name of an object with this tag."},
        {"NearestWithTag", "The name of the closest object with this tag. Good for targeting enemies or pickups."},
        {"CountWithTag",   "How many objects have this tag (e.g. enemies left)."},
        // ---- Actions ----
        {"Print",          "Writes a message to the Console. Type your own Text, wire in a Value (a key being held, a number, a position...) or both: with both it prints Text: Value."},
        {"LogWarn",        "Writes Value to the Console as a yellow warning."},
        {"LogError",       "Writes Value to the Console as a red error."},
        {"PlaySound",      "Plays this object's Audio Source."},
        {"Spawn",          "Creates a copy of a prefab at X, Y, Z (or at this object when they're empty)."},
        {"Destroy",        "Removes this object from the scene."},
        {"SetOn",      "Turns an object on or off. A turned-off object is hidden and its scripts stop."},
        {"SetVisible",     "Shows or hides this object's mesh or sprite. Its scripts and collisions keep running."},
        {"SetColor",       "Tints this object's sprite, mesh or text (R, G, B, A from 0 to 1)."},
        {"SetText",        "Changes the words on a text object."},
        {"ShowUI",         "Shows a UI object, playing its entrance animation if it has one."},
        {"HideUI",         "Hides a UI object, playing its exit animation if it has one."},
        {"AddForce",       "Pushes this object's Rigidbody steadily (use under On Update, e.g. for thrust)."},
        {"AddImpulse",     "Gives this object's Rigidbody a sudden push, e.g. a jump or knockback."},
        {"SetVelocity",    "Sets this object's Rigidbody speed directly."},
        {"PlayClip",       "Plays an animation clip by name on this object's character or model."},
        {"PlayAction",     "Goes to a built-in action state (Death, or a directional clip such as Death_F). Blend is seconds."},
        {"IsInAction",     "True while a built-in action state is playing."},
        {"Die",            "Kills this object (Health) and plays Death. Direction: forward, back, left or right."},
        {"Revive",         "Respawns a dead Health stat, or clears the Animator's dead flag so the body gets up."},
        {"Dive",           "Dolphin dive: sprinting and on the ground, launch forward and land prone."},
        {"Sit",            "Sits on a named Seat, or on the ground (ground / knees / chair). Move or jump stands up."},
        {"StandUp",        "Leaves a sit through Stand Up and frees the Seat."},
        {"IsSitting",      "True while sitting or standing back up."},
        {"Interact",       "Sits on the nearest Seat, or the ground if the floor is flat. Stands up if already sitting."},
        {"SeatPrompt",     "The prompt of the nearest Seat in range (empty when none)."},
        {"HitReact",       "Plays a hit flinch. Direction is where the hit came from. Heavy plays a full-body stumble."},
        {"Roll",           "Plays a roll or dodge clip in that direction. It does not move the body."},
        {"Dodge",          "Plays that clip and, on a first- or third-person controller, bursts that way. Spends stamina when a Stamina stat is present."},
        {"Vault",          "Probe ahead and vault a thin obstacle. Runs even when Can Vault is off."},
        {"Mantle",         "Probe ahead and mantle a low or high ledge. Runs even when Can Mantle is off."},
        {"LedgeGrab",      "In the air, catch a high ledge and hang. Hands go onto the ledge (two arm LimbIKs) through the Ledge Hands IK component: Add Component > Animation, or Wire missing animation and IK on the controller."},
        {"ClimbUp",        "Climb from a hang onto the lip remembered by the grab."},
        {"LetGo",          "Drop from a hang. Does not teleport."},
        {"IsHanging",      "True while hanging, grabbing a ledge, or shimmying."},
        {"Shimmy",         "While hanging, lean along the lip. -1 left, +1 right."},
        {"AnimTrigger",    "Fires a trigger on this object's Animator (e.g. Jump, Attack)."},
        {"AnimSetFloat",   "Sets a number parameter on this object's Animator (e.g. Speed)."},
        {"AnimSetBool",    "Sets a true/false parameter on this object's Animator (e.g. Grounded)."},
        {"SetBlendShape",  "Sets a blend shape (face shape / morph) weight on this object's model."},
        {"IkLook",         "Makes the character's head look at a point (Weight 0..1, 0 lets go)."},
        {"IkHand",         "Makes the character's left or right hand reach for a point (Weight 0 lets go)."},
        {"SetWeather",     "Switches the scene's weather to none / rain / snow / storm at an Intensity 0..1 (it fades over the scene's weather fade time)."},
        {"SetFog",         "Turns the scene's fog On or off, fading from Start to End world units from the camera."},
        {"SetPostEffect",  "Sets one post-processing value by name (bloom, exposure, saturation, vignette, fxaa, ...; see docs/rendering/rendering.md). 0 / 1 for switches."},
        {"NavMoveTo",      "Sends this object's Nav Mesh Agent walking to a point over the navmesh."},
        {"NavStop",        "Stops this object's Nav Mesh Agent where it is."},
        {"NavArrived",     "True once the Nav Mesh Agent reached its last Nav Move To point."},
        {"GridMoveTo",     "Sends this object's Grid Path Agent walking to the cell that contains world point X, Y."},
        {"GridStop",       "Stops this object's Grid Path Agent where it is and drops the path."},
        {"GridArrived",    "True once the Grid Path Agent reached its last cell."},
        {"BtSet",          "Writes a value into the Behavior Tree Runner's blackboard (the key is the setting)."},
        {"BtGet",          "Reads a value from the Behavior Tree Runner's blackboard."},
        {"BtRun",          "Loads a .okaybt behavior tree on this object's Behavior Tree Runner and starts it (empty: starts the current one over)."},
        {"GetSplinePoint", "The world point a fraction T (0 to 1) of the way along the Spline on this object or the Target. Even steps of T are even steps on the curve."},
        {"SplineLength",   "The length of the Spline on this object or the Target, in world units."},
        {"SetLinePoints",  "Replaces the points of the Line Renderer on this object or the Target with a list of vectors (a laser from the gun to what it hits, a rope)."},
        {"ClearTrail",     "Removes the trail of the Trail Renderer on this object or the Target at once (after a teleport, a respawn)."},
        {"MusicPlay",      "Crossfades the scene's Music Player to a track: a file name, or a playlist number (empty: the current track, or the first)."},
        {"MusicStop",      "Fades the scene's music out over Fade seconds (0 cuts it) and stops."},
        {"MusicPause",     "Pauses the scene's music where it is."},
        {"MusicResume",    "Resumes paused music."},
        {"MusicNext",      "Crossfades to the next track in the Music Player's playlist (wraps round)."},
        {"CameraShake",    "Shakes the main camera. Strength is 0 to 1 and stacks with a shake already running (an explosion, a hard landing)."},
        {"SetFov",         "Sets the main camera's field of view in degrees (clamped to 1 to 179): a sprint zoom, a scope."},
        {"CameraFollow",   "Makes the main camera ease after the named object (adds a Camera Follow component if it has none). Smoothing: higher is snappier, 0 or less snaps."},
        {"ParticlePlay",   "Starts continuous emission on the Particle System on this object or the Target."},
        {"ParticleStop",   "Stops continuous emission on the Particle System on this object or the Target (live particles finish)."},
        {"ParticleBurst",  "Emits Count particles at once (default 20) from the Particle System on this object or the Target."},
        {"EaseCurve",      "Shapes a time (0 to 1) into an eased value. The setting is an ease by name (OutBack, out_quad) or a curve: cubic-bezier(0.4, 0, 0.2, 1), steps(4), ease-in-out. A curve may overshoot 0..1; text it does not know leaves the time as it is."},
        {"SpringStep",     "Moves a value toward Target the way a spring would, once each time it runs, by the frame time: put it under On Update. It keeps its velocity, so a new target bends the motion. Stiffness 120 and Damping 14 when unwired; damping 2 * sqrt(stiffness) never overshoots. The setting is where it starts (blank: at the first target). Not translated to a text script."},
        {"TweenMove",      "Moves this object (or the Target) to the point X, Y, Z over Seconds (default 1). An axis nothing feeds stays where it is. Ease is text (OutBack, cubic-bezier(...)); blank is Out Quad. The setting is a tag for Kill / Pause / Play Tweens With Tag."},
        {"TweenMoveSpeed", "Like Tween Move, but the third number is a speed in units a second: the move lasts as long as the distance needs (default speed 5). A speed of zero or less moves at once."},
        {"TweenKillTag",   "Ends every tween of the scene that carries the tag in the setting (Tween Move's setting, tween_tag in a script, a Tween Animation's Tag). Complete jumps them to their end first. Count is how many it ended."},
        {"TweenPauseTag",  "Freezes every tween of the scene that carries the tag in the setting, where it is. Count is how many it paused."},
        {"TweenPlayTag",   "Resumes every tween of the scene that carries the tag in the setting. Count is how many it resumed."},
        {"SendEvent",      "Sends an event to one object (named in Target). Its On Custom Event with this name runs."},
        {"BroadcastEvent", "Sends an event to every object in the scene that listens for this name."},
        {"OnObjectPlaced", "Runs when a player places an object in build mode (also on undo / redo). Other Name is the object; Event Value its build id."},
        {"OnItemAdded", "Runs when items come into this object's Inventory by any route (picked up, crafted, a chest or bag move, a script). Event Name is the item; Event Value how many."},
        {"OnItemRemoved", "Runs when items leave this object's Inventory (used, dropped, crafted with, moved out). Event Name is the item; Event Value how many."},
        {"OnInventoryFull", "Runs when items didn't fit this object's Inventory (an add, a pickup or a chest move ran out of room). Event Name is the item; Event Value how many were left over."},
        {"OnItemUsed", "Runs when an item from this object's Inventory is used (eaten, a build piece picked, equipped). Event Name is the item."},
        {"OnEquip", "Runs when this object's Equipment puts an item on. Event Name is the slot (Head, Main Hand, ...); Event Value the item."},
        {"OnCraft", "Runs each time this object's Crafting or Crafting Station makes a recipe (instantly, or when a timed craft finishes). Event Name is the recipe's output item."},
        {"OnObjectRemoved","Runs when a player deletes an object in build mode (also on undo / redo). Other Name is the object."},
        {"OnLogicSignal",  "Runs when a wired door, light, spawner or event turns on or off. Event Name is its signal name; Event Value is true when on."},
        {"OnCheatDetected","Server only: runs when anti-cheat refuses something a client sent. Event Name is what was caught (\"speed hack\", \"forged transform\", \"rpc flood\", \"clock drift\", ...); Event Value is the player's peer id; Get Var cheat_detail is the object, prefab or key involved."},
        {"OnValidateRpc",  "Server only: runs before a client's RPC is accepted. Event Name is the RPC, Event Value its data, Get Var rpc_sender the player. Use Reject Rpc to refuse it."},
        {"OnValidateHit",  "Server only: runs for each hit claim (Claim Hit / net_hit) that passed the server's own checks: where the shooter was, range, line of sight, where the target was. Event Name is the weapon; Event Value is the shooter's peer id; Get Var hit_target is the target's sync id and hit_damage the damage (Set Var hit_damage to change it). Use Reject Hit to refuse it."},
        {"RejectHit",      "Inside On Validate Hit: refuses the hit being checked. It does no damage and counts as a cheat attempt by the shooter."},
        {"ServerBudget",   "Server only: a player's Net Validator budget for the RPC named here (ammo). Player is their peer id; Add tops it up first (a reload or pickup; 0 just reads). Left is what's left, or -1 if no Net Validator has a budget for that RPC."},
        {"RejectRpc",      "Inside On Validate Rpc: refuses the RPC being checked. It won't run or reach anyone, and counts as a cheat attempt by the sender."},
        {"EnterBuildMode", "Puts the player into build mode (needs a Build Mode component in the scene)."},
        {"ExitBuildMode",  "Takes the player out of build mode."},
        {"InBuildMode",    "True while the player is in build mode."},
        {"SetBuildPalette","Replaces what players can place. List items as Name=prefab, separated by commas; add |icon.png after a prefab for a hotbar icon."},
        {"SaveCreation",   "Saves everything players placed, with its wiring, under this name in the save folder. Saved is true if it worked."},
        {"LoadCreation",   "Replaces what players placed with a saved creation of this name. Loaded is true if it worked."},
        {"AddItem",        "Puts this item in the bag. Count defaults to 1; Left is how many did not fit."},
        {"RemoveItem",     "Takes Count (default 1) of this item out of the bag, all or nothing. Removed is true if it worked."},
        {"HasItem",        "True if the bag holds at least Count (default 1) of this item."},
        {"ItemCount",      "How many of this item the bag holds."},
        {"EquipItem",      "Moves this item from the bag onto the equipment slot named in Slot (head, ...). Equipped is true if it worked. Needs an Equipment component."},
        {"CraftItem",      "Crafts the recipe that makes this item, Times (default 1) times. Crafted is true if it worked. Needs a Crafting component."},
        {"LootRoll",       "Rolls this loot table into the bag; what does not fit drops next to the object. Rolled is how many items came up."},
        {"SpawnPickup",    "Drops Count (default 1) of this item into the world at X, Y, Z. Name is the new pickup object's name."},
        {"SwingWeapon",    "Starts a swing on this object's Melee Attacker. Swung is true when that component is there. A weapon with a hit window lands during the window, not on this node."},
        {"FireWeapon",     "Fires this object's gun once, if the fire rate, the reload and the rounds allow it. Fired is true when a shot left the gun."},
        {"ReloadWeapon",   "Starts reloading this object's gun from its spare rounds. Started is true when the object has a gun."},
        {"WeaponAmmo",     "How many rounds are left in this object's gun."},
        {"SetWeapon",      "Points the Melee Attacker, the gun and the top-down shooter on this object at this weapon id. Set is true when this object exists."},
        {"LoadScene",      "Switches to another scene by name. The scene that is playing is replaced, so anything that is not saved is lost."},
        {"PauseGame",      "Pauses or resumes the game (Paused true / false)."},
        {"SetTimeScale",   "Changes how fast game time runs (1 normal, 0.5 slow motion, 0 frozen)."},
        {"QuitGame",       "Closes the game. Anything that is not saved is lost."},
        {"Action",         "A ready-made step (Move, Jump, Play Sound...). Pick it and set it up in the node."},
        {"Actions",        "A list of ready-made steps that run one after another."},
        // ---- Data ----
        {"Const",          "A fixed value you type in: a number, text, or true/false."},
        {"MakeVec3",       "Builds a vector from X, Y, Z."},
        {"ToString",       "Turns a value into text."},
        {"ToFixed",        "Turns a number into text with a set number of decimals (e.g. 3.14)."},
        {"ToNumber",       "Turns text like \"42\" into the number 42."},
        {"Concat",         "Joins two pieces of text: \"Score: \" + 10."},
        {"Format",         "Builds text from a pattern, e.g. \"Score: {0}  Lives: {1}\"."},
        {"Localize",       "The key's text in the player's language (the Localization window's string table), with {0}..{2} filled from the inputs; a number also picks the plural form."},
        {"GetLanguage",    "The current language's code (en, fr...)."},
        {"SetLanguage",    "Shows every localized text in another language of the string table and remembers the choice for the next run. Wire a code into Code, or type it."},
        {"OnLanguageChanged", "Runs when the player switches language. Event Name is the new language's code."},
        {"OnApplicationPause", "Runs when the app goes to the background, is covered or comes back (a phone's home button, a call, the screen lock). Event Value is true when it paused, false when it is back."},
        {"OnLowMemory", "Runs when the phone is short of memory: free what the game can rebuild."},
        {"OnDeviceButton", "Runs when a hardware button is pressed. Event Name is the button: volume_up, volume_down, home or lock."},
        {"OnPermissionResult", "Runs when the player answers a permission request (Device.RequestPermission). Event Name is the permission and the answer, like camera:granted."},
        {"OnOrientationChanged", "Runs when the screen turns. Event Name is the new orientation: portrait, landscape_left, landscape_right or portrait_upside_down."},
        {"OnSafeAreaChanged", "Runs when the safe area changes (the screen turned, a keyboard opened): lay the UI out again."},
        {"TextLength",     "How many characters are in the text."},
        {"Upper",          "MAKES TEXT UPPER CASE."},
        {"Lower",          "makes text lower case."},
        {"Trim",           "Removes spaces from the start and end of text."},
        {"Substring",      "Part of the text: Length characters starting at Start (0 = first)."},
        {"Replace",        "Replaces every Find in the text With something else."},
        {"IndexOf",        "Where Find first appears in the text (-1 if it's not there)."},
        {"StartsWith",     "True when the text starts with Prefix."},
        {"EndsWith",       "True when the text ends with Suffix."},
        {"OtherName",      "The name of the object this one collided with or triggered."},
        {"OtherTag",       "The tag of the object this one collided with or triggered."},
        {"ContactPoint",   "Where the collision or trigger touch happened, as a point in the world."},
        {"ContactNormal",  "Which way the touched surface faces at the contact (a direction pointing at the other object)."},
        {"ImpactSpeed",    "How hard the collision was: the speed the two objects hit each other at (0 for triggers)."},
        {"EventName",      "The name of the custom event that started this chain."},
        {"EventValue",     "The value sent with the custom event that started this chain."},
        {"AnimEventName",  "The name of the animation event that started this chain."},
        {"AnimState",      "The name of the Animator state this object is in now."},
        {"GetBlendShape",  "Reads a blend shape weight on this object's model."},
        // ---- Multiplayer & Steam ----
        {"NetHost",        "Starts hosting an online game on this computer (default port 45000)."},
        {"NetJoin",        "Joins an online game at a host address (and optional port)."},
        {"NetDisconnect",  "Leaves the online game."},
        {"NetConnected",   "True while connected to an online game."},
        {"NetIsServer",    "True on the computer hosting the game."},
        {"NetIsClient",    "True on a computer that joined someone else's game."},
        {"NetPeers",       "How many players are connected."},
        {"NetId",          "This player's network id."},
        {"NetSend",        "Sends data to the other players on a channel."},
        {"NetSetVar",      "Sets a variable that is synced to every player."},
        {"NetGetVar",      "Reads a variable synced between players."},
        {"NetChat",        "Sends a chat message to everyone in the game."},
        {"NetRpc",         "Runs a named function on the other players' machines (remote procedure call)."},
        {"NetSpawnOwned",  "Spawns a prefab that every player sees, owned by this player."},
        {"NetDespawn",     "Removes a networked object for every player."},
        {"NetReady",       "Marks this player ready (or not) in the lobby."},
        {"NetAllReady",    "True when every player in the lobby is ready."},
        {"NetStartMatch",  "Starts the match for everyone (host)."},
        {"NetMatchStarted","True once the match has started."},
        {"NetObjRpc",      "Runs a named function on the other players' copy of THIS object. The object needs a Network Object with the same id on each machine."},
        {"OnNetRpc",       "Runs when another player calls this object's RPC of this name. The Value output is the text they sent."},
        {"NetHostOrJoin",  "Hosts on this port if nobody on this computer is hosting there yet, otherwise joins that game: press Play in two copies of the game for a two-player test with no setup."},
        {"OnPlayerJoined", "Runs on every player when another player joins (a player who joins also gets one run for each player already there). Event Value is the new player's id, Event Name their name."},
        {"OnPlayerLeft",   "Runs on every player when another player leaves, times out or is kicked. Event Value is their id, Event Name their name."},
        {"NetHostOnline",  "Hosts the game over the internet through the relay server under a short room code (Room, or a new one when empty); Room Code is the code to give friends. Players behind home routers can join with no port forwarding."},
        {"NetJoinCode",    "Joins the online game with this room code through the relay server. If it cannot, Network Error says why in plain words (no game with that code, the relay cannot be reached)."},
        {"NetSendEvent",   "Sends a named event to every player, this one too: their On Network Event nodes of the same name run with the Data. Reliable: it arrives once, in order with other events."},
        {"OnNetworkEvent", "Runs when a Send Network Event of this name arrives, from any player (this one too). The Data output is what was sent; Event Sender is who sent it."},
        {"NetEventSender", "Inside On Network Event: the id of the player who sent it (0 = the host)."},
        {"NetPlayerCount", "How many players are in the game, this one included."},
        {"NetPlayerIdAt",  "The id of player number Index (0 = the first), in id order; -1 past the end. Loop from 0 to Player Count."},
        {"NetPlayerName",  "The name of the player with this id."},
        {"NetLastError",   "What last went wrong with the network, in plain words (empty when nothing did): a host that did not answer, a port in use, a refused join."},
        {"NetTime",        "Network time in seconds: the same on every player (the host's clock), for timers everyone must agree on."},
        {"NetPing",        "The round trip to the host in milliseconds (0 on the host)."},
        {"NetIsMine",      "True when this player drives this object now: its own player, an object it spawned or was given. True with no network or no Network Sync."},
        {"NetIsPredicted", "True on the client for its own player when the host runs movement (Authoritative Movement): the client moves it at once and the host corrects it."},
        {"NetGiveOwnership", "On the host: hand this Networked object to the player with this id (0 = the host); every player's copy follows that player. On a client it asks the host instead."},
        {"NetRequestOwnership", "Ask the host for this Networked object. The host agrees when its Network Sync has Players can claim it and nobody else holds it."},
        {"NetOwner",       "Who holds this object after a handoff (-1 if it was never handed over; its Network Sync then decides)."},
        {"NetStats",       "This player's connection: ping (ms), loss (% of pings never answered, measured on clients), bytes in and out per second."},
        {"NetSimulate",    "For testing: makes this program's connection slow and lossy (added delay, random extra delay, % of packets lost). All 0 turns it off."},
        {"OnOwnershipChanged", "Runs on this object, on every player, when it changes hands. Event Value is the new owner's id."},
        {"NetShowStats",   "Shows (Show on) or hides the network stats overlay while playing: ping, loss, bandwidth and how many players."},
        {"OnHostMigrated", "Runs on every player when the host left and another player took over as host (host migration). Event Value is the id the new host had before; it is player 0 now."},
        {"NetMigrating",   "True between the host leaving and the new host taking over."},
        {"SyncVarSet",     "Sets a Sync Var on this object. The owner sends it to everyone; other players' copies follow."},
        {"SyncVarGet",     "Reads a Sync Var on this object (the latest value the owner published)."},
        {"SteamName",      "The player's Steam name."},
        {"SteamUnlock",    "Unlocks a Steam achievement."},
        {"SteamIsUnlocked","True when the player already has this achievement."},
        {"SteamGetStat",   "Reads a Steam stat (e.g. total kills)."},
        {"SteamSetStat",   "Sets a Steam stat. Use Store Stats afterwards to upload it."},
        {"SteamStore",     "Uploads changed Steam stats and achievements."},
        {"SteamLeaderboard","Submits a score to a Steam leaderboard."},
        {"OnSequenceEvent","Runs when a playing sequence (cutscene) crosses an event on its event track. Leave the name blank to catch every event; Event Name reads it."},
        {"PlaySequence",   "Plays a cutscene: the Sequence Player whose file has this name, or Assets/<name>.okayseq."},
        {"StopSequence",   "Stops every playing sequence; the camera goes back to the game."},
        // Dialogue and quests.
        {"StartDialogue",     "Starts the conversation on the named object's Dialogue Runner (or the graph with that name; empty = this object's runner)."},
        {"OnDialogueEvent",   "Runs when a dialogue reaches an Event node on this object (the NPC) or on the player. Event Name is the event's name."},
        {"OnDialogueEnd",     "Runs when a conversation on this object (or with the player) ends. Event Name is the graph's name."},
        {"SetStoryVar",       "Sets a global story variable (the scene's Story State; saved with the game)."},
        {"GetStoryVar",       "Reads a global story variable (0 / empty when it was never set)."},
        {"StartQuest",        "Starts a quest from the scene's Quest Log (its prerequisites must be completed)."},
        {"CompleteObjective", "Marks one objective (Index, 0-based) of an active quest done; the quest completes when every required objective is."},
        {"QuestState",        "A quest's state: inactive, active, completed or failed."},
        {"OnQuestStarted",    "Runs when a quest starts (on the Quest Log's object and on the player). Event Name is the quest id."},
        {"OnQuestCompleted",  "Runs when a quest completes. Event Name is the quest id; Event Value how many times it has been completed."},
        {"OnQuestFailed",     "Runs when a quest fails. Event Name is the quest id."},
        {"OnObjectiveCompleted", "Runs when an objective completes. Event Name is the quest id; Event Value the objective index."},
        {"OnQuestEvent",      "Runs when a completed quest's reward names an event. Event Name is that event."},
        {"RotateTowards", "Turns to face Target at Speed degrees per second. Requires a transform. Call it from On Update."},
        {"OrbitAround", "Circles Center at Radius and Speed (degrees per second). Requires a transform. Call it from On Update."},
        {"FollowPath", "Walks the waypoints in order, then goes out Done. Requires a transform. Points may be a list or x,y,z; x,y,z."},
        {"Bob", "Moves up and down by Height. Requires a transform. Call it from On Update."},
        {"Spin", "Spins around Y at Speed degrees per second. Requires a transform. Call it from On Update."},
        {"Knockback", "Pushes this object away from From. Uses a rigidbody impulse when there is one, otherwise a short shove. Requires a transform."},
        {"SmoothFollow", "Eases this object's position toward Target. Requires a transform. Higher Smoothing is snappier."},
        {"TweenPosition", "Slides to To over Seconds, and the caller waits until it arrives. Requires a transform. Easing: linear, in, out or inout."},
        {"TweenRotation", "Turns yaw to Yaw degrees over Seconds, and the caller waits. Requires a transform."},
        {"TweenScale", "Scales to To over Seconds, and the caller waits. Requires a transform."},
        {"TweenColor", "Blends the sprite, text or mesh colour to Red, Green, Blue and Opacity over Seconds, and the caller waits. Requires one of those renderers."},
        {"CrossfadeClip", "Plays a clip, crossfading on a model animator by Blend seconds. Requires a Character or a model with that clip. Errors when the clip is missing."},
        {"StopAnimation", "Stops the clip held by Play Clip or Crossfade Animation and lets locomotion take over. Requires the object that is playing it."},
        {"WaitAnimEnd", "Pauses the caller until the current clip finishes. Requires an animation that is already playing."},
        {"OnInteract", "Runs when the player presses E and something is within 2 units. Other is that nearby object. Requires Play mode."},
        {"PickUp", "Parents Item to this object and makes its body kinematic. Requires both transforms."},
        {"Drop", "Unparents Item, places it in front, and makes its body dynamic again. Requires both transforms."},
        {"DoorOpen", "Swings this object open by Degrees over Seconds, and the caller waits. Requires a transform. The closed angle is remembered."},
        {"DoorClose", "Swings back to the angle Door Open remembered, and the caller waits. Requires a transform."},
        {"Lever", "Flips each time it runs: On the first time, then Off, then On. Requires nothing but the flow."},
        {"Collect", "Adds Amount to the scene score (default 1) and destroys the other object, or this one. Requires a scene."},
        {"OnTagEnter", "Runs when a trigger overlap begins with an object of this tag. Other is that object. Requires a trigger collider."},
        {"OnTagStay", "Runs each frame a trigger stays overlapped with an object of this tag. Requires a trigger collider."},
        {"OnTagExit", "Runs when a trigger overlap with an object of this tag ends. Requires a trigger collider."},
        {"Proximity", "True when Target is within Distance (default 2). Requires a transform. Errors when Target is missing."},
        {"Damage", "Deals Amount damage (default 10) of a Type (Generic, Fire, Poison, Fall...) through the Health component. Requires a Health component on Target, or on this object."},
        {"Heal", "Restores Amount health (default 25) through the Health component. Requires a Health component."},
        {"IsDead", "True when the Health component says this object is dead. Requires a Health component."},
        {"OnDeath", "Runs the frame the Health component reaches 0. Requires a Health component on this object."},
        {"OnHealthChanged", "Runs when the Health component's health number changes. Event Value is the new health. Requires a Health component."},
        {"OnDamaged", "Runs once for each hit this object takes. Amount is the health lost, Type the kind of damage (Fire, Fall...), Source who dealt it."},
        {"OnButtonClicked", "Runs when the UI button on the object with this name is clicked, wherever that button is in the scene."},
        {"Respawn", "Brings a dead Health component back to full health. Requires a Health component."},
        {"SpawnProjectile", "Spawns the prefab in front of this object and sets its rigidbody velocity along Forward. Requires a prefab file."},
        {"Shoot", "Casts a ray along Forward and damages a Health component it hits. Requires a transform. Hit is false when nothing is hit."},
        {"Ammo", "Spends one shot out of Fired, or goes out Empty when none remain. Left reads how many are left. The setting is the starting count."},
        {"Patrol", "Walks waypoints in a loop. Uses a Nav Mesh Agent when this object has one, otherwise it moves the transform. Requires waypoints."},
        {"Chase", "Moves toward Target every frame. Uses a Nav Mesh Agent when this object has one. Requires a target."},
        {"Flee", "Moves away from Threat every frame. Requires a transform and a threat."},
        {"Wander", "Picks a random point nearby and walks to it, then picks another. Requires a transform. Call it from On Update."},
        {"CanSee", "True when Target is inside the view cone and not blocked by a collider. Requires a transform. Distance default 12, cone default 70 degrees."},
        {"SpawnEvery", "Spawns the prefab every Seconds (default 2) while this runs from On Update. Requires a prefab file."},
        {"DestroyAfter", "Waits Seconds (default 2), then destroys Target or this object. The caller waits with it."},
        {"PoolGet", "Reuses a parked object from this prefab's pool, or spawns one. Requires a prefab file the first time."},
        {"PoolRelease", "Turns Item off and parks it in the named pool so Take From Pool can reuse it. Requires the object."},
        {"ScoreAdd", "Adds Amount (default 1) to the scene score. Requires nothing else. Get Score reads it back."},
        {"ScoreSet", "Sets the scene score to Value. Requires nothing else."},
        {"ScoreGet", "The scene score (0 until Score Add or Score Set runs)."},
        {"Countdown", "Waits Seconds (the setting, default 5), then the flow continues. The caller waits. Requires Play mode."},
        {"Win", "Records a win, freezes time, and sets a text object named WinText to \"You win\" when one exists."},
        {"Lose", "Records a loss, freezes time, and sets a text object named LoseText to \"You lose\" when one exists."},
        {"RestartScene", "Reloads the scene that is playing, so anything that is not saved in it is lost. Requires a scene that was loaded from the build list."},
        {"CheckpointSave", "Saves this object's position, and its health when it has a Health component, with the existing save. Requires a transform."},
        {"CheckpointLoad", "Moves back to the saved checkpoint, out Loaded, or out Missing when none was saved. Requires a transform."},
        {"SetProgress", "Sets a progress bar's fill from 0 to 1. Requires a progress bar on Target, or on this object."},
        {"ShowFloatingText", "Puts Text on a text component and, when Target is another object, moves it above this one. Requires a text component."},
        {"FadeScreen", "Sets a UI panel's opacity (Amount 0 to 1). Requires a panel named Fade, or one wired into Panel."},
        {"SetCameraTarget", "Makes the main camera follow Target by name. Requires a main camera and a named target."},
        {"Zoom", "Changes the main camera's field of view by Amount degrees (default -10, a zoom in). Requires a main camera."},
        {"SwitchCamera", "Makes the named object's camera the main camera. Requires a camera on an object with that name."},
        {"PlaySoundAt", "Plays the Audio Source on Source (or this object) as a 3D sound where that object stands. Requires an Audio Source."},
        {"StopSound", "Stops the Audio Source on Source (or this object). Requires an Audio Source. Music uses Stop Music."},
        {"OnAction", "Runs the frame a named action is pressed: interact or use (E), jump (space), fire or attack (left mouse), or any key name."},
        {"OnActionUp", "Runs the frame a named action is released. Same names as On Action Pressed."},
        {"OnActionHeld", "Runs every frame a named action is held. Same names as On Action Pressed."},
        {"GetMoveAxis", "The movement stick as a vector: X is left/right, Y is up/down, from the same keys as Axis X and Axis Y."},
        {"RandomPick", "One random entry of List. Errors when the list is empty."},
        {"RandomPoint", "A random point inside a box. Center defaults to this object; Size defaults to 4 by 0 by 4."},
        {"ShuffleList", "A new list with the same entries in a random order. Requires a list."},
        {"ListMin", "The smallest number in List. Errors when the list is empty."},
        {"ListMax", "The largest number in List. Errors when the list is empty."},
        {"OnCollisionTag", "Runs when this object collides with something of this tag. Other is that object. Requires a collider."},
        {"GetProperty", "Reads Component.property (Transform.position, Light.intensity, GameObject.name, ...). Requires the component on Target, or on this object. A bad path is an error."},
        {"SetProperty", "Writes Component.property. Requires the component on Target, or on this object. A read-only or unknown path is an error."},
        {"CallMethod", "Calls Type.Method on this object (Mathf.Abs, Transform.Translate, Rigidbody.AddForce, ...). Requires that component when the method is not static. A wrong value is an error on this node."},
        {"GetComponent", "The object when it has this component type, and Found. Requires the type name (Light, AudioSource, ...)."},
        {"AddComponent", "Adds a component by type name (Light, AudioSource, ...). Requires a type the engine can add. An unknown type is an error."},
        {"FindByTag", "The first active object with this tag, or no object. Find Object is the by-name version. All With Tag is every one of them."},
        {"SendMessage", "Runs this message on Target: a text-script function of that name, and a visual-script On Event with that name. Requires an object."},
        {"Broadcast", "Send Message to every active object in the scene. Requires a scene."},
        {"RunSnippet", "Runs one line of text script on this object and gives back what it returns. Requires the line to parse (try 2 + 3). A parse or runtime failure is an error on this node."},
        {"CallScript", "Calls a function in this object's text script. Requires a text script that defines that function."},
        {"AllWithTag", "Every active object with this tag, as a list. Requires a scene."},
        {"NotAnd", "True unless both inputs are true. A false first input does not read the second. Requires nothing else."},
        {"NotOr", "True only when both inputs are false. A true first input does not read the second."},
        {"AllTrue", "True when every entry in List is true, including an empty list. Requires a list."},
        {"AnyTrue", "True when any entry in List is true. An empty list is false. Requires a list."},
        {"IsEven", "True when Value is a whole even number. A fraction is rounded first."},
        {"IsOdd", "True when Value is a whole odd number. A fraction is rounded first."},
        {"PickByIndex", "The list entry at Index, counting from 0. An index past the end gives an empty value. Requires a list."},
        {"FirstValid", "The first wired value that is present: a live object, or text that is not empty. Numbers count, including 0."},
        {"BranchInOrder", "Runs the first branch whose condition is true, or Otherwise when none are. Later conditions are not read."},
        {"DoWhile", "Runs Body once, then again while Condition stays true, then Done. Requires Body to be wired. A loop that never ends is stopped and reported."},
        {"ForStep", "Counts from First toward Last by Step, including both ends, then Done. A negative Step counts down. Step 0 is an error. Index is the current count."},
        {"WaitUntil", "Parks the flow and continues on the frame Condition becomes true. Put it after On Update or On Start."},
        {"WaitWhile", "Parks the flow while Condition is true, and continues the frame it becomes false."},
        {"BecameTrue", "Passes once on the frame Condition changes from false to true. The first frame only remembers the value. Call it from On Update."},
        {"BecameFalse", "Passes once on the frame Condition changes from true to false. Call it from On Update."},
        {"CountUntil", "Counts each arrival. Each passes until the count reaches Target, then Reached passes once. Reset starts over."},
        {"WeightedBranch", "Picks First or Second in proportion to the two weights. Both weights at 0 is an error and First is used."},
        {"WaitSteady", "Passes once after Condition has stayed true for Seconds. A false frame starts the wait over. Call it from On Update."},
        {"StepThrough", "Each arrival uses the next branch: First, then Second, then Third, then First again."},
        {"WaitLimit", "Ready when Condition becomes true. Timed Out when Seconds pass first. The flow parks between checks."},
        {"SetState", "Remembers Name as this object's state. Get State reads it back. Requires nothing else."},
        {"GetState", "The state last stored by Set State on this object, or empty text when none was set."},
        {"IsInState", "True when this object's state is Name."},
        {"WhenStateBecomes", "Passes once on the frame the state becomes Name. Call it from On Update."},
        {"WhenStateLeaves", "Passes once on the frame the state stops being Name. Call it from On Update."},
        {"HeldLong", "True after Condition has stayed true for Seconds. A false frame starts the wait over. Call it from On Update."},
        {"HappenedNear", "True when First and Second have each turned true within Seconds of each other."},
        {"EveryWhile", "Passes every Seconds while Condition stays true. A false frame starts the wait over."},
        {"EaseToward", "One step from Current toward Target. Speed is how far it moves per second."},
        {"BlendTime", "Parks the flow while Value moves from From to To over Seconds, then continues."},
        {"Stopwatch", "Seconds since it started. Reset clears it and does not pass."},
        {"IsSlightly", "True when Value, from 0 to 1, is in the low band (0.15 up to 0.45)."},
        {"IsMostly", "True when Value, from 0 to 1, is in the middle band (0.45 up to 0.75)."},
        {"IsVery", "True when Value, from 0 to 1, is in the top band (0.75 or more)."},
        {"PickBest", "The index of the highest score, counting from 0. A tie keeps the earlier score."},
        {"ShuffleBag", "The next list entry, with no repeat until every entry has been used. Requires a list."},
        {"ChanceEachSecond", "True at random, about Rate times per second. Rate 0 never passes."},
        {"TryFirst", "Runs the first child that succeeds. A child sets success or failure. The tree finishes in one frame."},
        {"AllSucceed", "Runs each child and stops at the first failure. The tree finishes in one frame."},
        {"FlipOutcome", "Runs Child, then succeeds if the child failed and fails if it succeeded."},
        {"AlwaysSucceed", "Runs Child, then succeeds even when the child failed."},
        {"RepeatUntilFail", "Runs Child until it fails, at most 16 times. Still succeeding then is an error."},
        {"WaitBetween", "Runs Child, then ignores it until Seconds have passed."},
        {"SucceedNow", "A behaviour step that succeeds and does nothing else."},
        {"FailNow", "A behaviour step that fails and does nothing else."},
        {"CheckOutcome", "Succeeds when Condition is true, and fails when it is not. Success and Fail can each run a step."},
        {"InCone", "True when Target is inside a cone in front of this object. Degrees is the full width."},
        {"LineOfSight", "True when a ray from this object reaches Target. Requires physics."},
        {"InsideArea", "True when this object is inside the box at Center. Size is the full width, height, and depth."},
        {"CountNearby", "How many other objects are within Radius. An empty Tag counts every object."},
        {"NearestObject", "The other object within Radius closest to this one, or empty when there is none."},
        {"FarthestObject", "The other object within Radius farthest from this one. Radius 0 means no limit."},
        {"SortByDistance", "The same list, nearest to this object first. Requires a list of objects."},
        {"WhenChanged", "Passes once on the frame Value changes. The first frame only remembers it."},
        {"DoUnless", "Runs Then when Condition is true and Unless is false. Otherwise it runs Skipped."},
        {"RememberValue", "Stores Value under Name in the save, so it is still there next session."},
        {"RecallValue", "The value last stored by Remember Value under Name."},
        {"HealthEmpty", "Passes once on the frame health reaches 0. Requires a health component. Call it from On Update."},
        {"HealthFull", "Passes once on the frame health reaches its maximum. Requires a health component."},
        {"AddBuff", "Adds Add and multiplies by Multiply for Seconds. Current is Base plus the buffs that are still running. At most 8 buffs."},
        {"AdvanceObjective", "Counts one step toward Steps. Each passes until the last step, then Completed passes once. Progress is 0 to 1."},
        {"AssertThis", "Reports an error on this node when Condition is false, then continues. Message is the text of that error."},
        {"LogOnce", "Writes Value to the log the first time, and passes only that time. Reset arms it again."},
        {"DrawDebugLine", "Draws a line from From to To on this object while playing. Adds a line renderer if there is not one."},
#include "generated/library_help.inc"
#include "generated/gplib_help.inc"
    };
    if (!type) return nullptr;
    auto it = help.find(type);
    return it == help.end() ? nullptr : it->second;
}

// The sentence the palette and the tooltips show: the hand-written help, with programming words swapped for
// everyday ones (VisualScriptPlain.hpp). The text lives for the whole run, so the pointer stays valid.
inline const char* VsNodeHelp(const char* type) {
    const char* raw = VsNodeHelpRaw(type);
    if (!raw) return nullptr;
    static std::set<std::string> kept;
    return kept.insert(VsPlainText(raw)).first->c_str();
}

}  // namespace okay::editor::vsed
