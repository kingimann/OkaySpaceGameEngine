#!/usr/bin/env python3
"""The coverage list of the script VM's hand-written built-ins (plan step 5, "one API").

Reads every `b["name"] = ...` built-in in engine/src/Scripting/OkayScriptVM_*.cpp and every `alias("a", "b")` (and
`aliasTargetFirst`, the same with the object moved from first to last), and
maps each one against:
  - the OkayEngine API (scripts/okay_api.json: its entries, their `engine` field, and the names it retired),
  - the shared registry's own entries (engine/src/Scripting/ScriptApiCore.cpp, `Fn/Method/Prop("snake_name", ...)`),
  - the component bindings generated from the headers (engine/src/Scripting/ScriptBindingsGenerated.cpp).

Each built-in gets one mark:
  same       - the shared API already does this job (same name, or the same engine call): the built-in becomes an
               alias of that entry, then a removed name (plan step 5)
  component  - the same engine call as a generated component binding (Class.Method)
  language   - calls nothing of the engine (text, maths, lists): a language function; it belongs in the OkayScript
               standard library (okayscript/okay, CoreBuiltins), not in the OkayEngine API
  missing    - an engine feature the OkayEngine API does not have yet: add an entry to okay_api.json first
  remove     - a second copy: a name okay_api.json already retired, or a body identical to another built-in

"same" by engine call means: the built-in's body names both the class and the member of the entry's `engine` field
(Input::GetKeyUp -> "Input" and "->GetKeyUp" / "::GetKeyUp"), and the two names share a meaning word (mouse_up and
Okay.Input.mouse_released share "mouse"; small words such as set, get, is and x are not counted). That is a strong hint, not a proof: arguments and
edge cases (no object, a destroyed object, an empty name) can differ, so each row is checked when it is turned into an
alias, area by area, with the script_api_parity and okay_api tests. Nothing is deleted by this script.

  python3 scripts/vm_builtin_coverage.py            write docs/scripting/vm_builtin_coverage.md
  python3 scripts/vm_builtin_coverage.py --check    exit 1 when the file is out of date
  python3 scripts/vm_builtin_coverage.py --summary  print the counts only

Written for this project (2026-12-05); standard library only.
"""
import glob
import json
import os
import re
import sys
from collections import Counter, defaultdict

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "docs", "scripting", "vm_builtin_coverage.md")

# A built-in with an empty capture list whose body calls nothing but these (value access, the C++ library, maths) is a
# language function.
LANGUAGE_CALLS = set("""
std if for while switch return sizeof static_cast vector string size empty AsFloat AsString AsBool AsVec3 AsArray AsMap
IsString IsNumber IsBool IsVec3 IsArray IsMap IsObject Value MakeArray MakeMap push_back pop_back back front begin end
c_str substr find rfind count clear at get insert erase reserve resize to_string stod stof stoi strtod strtof strtol
strtoull tolower toupper isalpha isdigit isspace isalnum isfinite isnan fmod floor ceil round trunc sqrt pow exp log
log2 log10 sin cos tan asin acos atan atan2 abs fabs min max hash SafeInt SafeUInt32 Vec3 Quat Euler Mathf Sqrt Sin
Cos Clamp Clamp01 Lerp InverseLerp Min Max Abs Sign Floor Ceil Round Pow Random Magnitude Normalized Dot Cross
Distance ScriptError arg argStr intArg num len int float double bool char sort reverse unique swap move EaseCurve
Evaluate E parseNum
""".split())
# Helpers a built-in may capture that only read its arguments (no engine object): E (a clamped 0..1 number), num, ...
PURE_CAPTURES = {"", "E", "num", "argStr", "intArg", "parseNum"}

# Calls that are incidental in a built-in's body (a warning, finding the script's own object): they say nothing about
# which API entry the built-in is, unless the two names share a word.
INCIDENTAL_CLASSES = {"Log", "GameObject", "Transform", "Scene"}
GENERIC_MEMBERS = {"Get", "Set", "Find", "Add", "Remove", "Play", "Stop", "Clear", "Count", "Has", "Load", "Save",
                   "Update", "Start", "Reset", "Show", "Hide", "Open", "Close", "Send", "On", "Off", "name", "tag",
                   "active", "Value", "value", "color", "text", "Current", "Main", "Info", "Warning", "Error"}


def read(path):
    with open(path, encoding="utf-8", errors="replace") as f:
        return f.read()


def rel(path):
    return os.path.relpath(path, ROOT).replace(os.sep, "/")


def vm_files():
    return sorted(glob.glob(os.path.join(ROOT, "engine", "src", "Scripting", "OkayScriptVM_*.cpp")))


def statement(text, i):
    """The code from i to the ';' that ends the statement (brackets, strings and comments skipped), comments dropped."""
    out, depth, n = [], 0, len(text)
    while i < n:
        c = text[i]
        if text.startswith("//", i):
            i = text.find("\n", i)
            i = n if i < 0 else i
            continue
        if text.startswith("/*", i):
            j = text.find("*/", i + 2)
            i = n if j < 0 else j + 2
            continue
        if c in "\"'":
            j = i + 1
            while j < n and text[j] != c:
                j += 2 if text[j] == "\\" else 1
            out.append(text[i:j + 1])
            i = j + 1
            continue
        if c in "([{":
            depth += 1
        elif c in ")]}":
            depth -= 1
        elif c == ";" and depth <= 0:
            break
        out.append(c)
        i += 1
    return "".join(out)


def builtins():
    """[(name, file, line, body)] in file order; a body is the statement after `b["name"] =`, without comments."""
    out = []
    for path in vm_files():
        text = read(path)
        for m in re.finditer(r'\bb\["([^"]+)"\]\s*=', text):
            out.append((m.group(1), rel(path), text.count("\n", 0, m.start()) + 1, statement(text, m.end())))
    return out


def aliases():
    out = []
    for path in vm_files():
        text = read(path)
        for m in re.finditer(r'\balias(?:TargetFirst)?\("([^"]+)",\s*"([^"]+)"\)', text):
            out.append((m.group(1), m.group(2), rel(path), text.count("\n", 0, m.start()) + 1))
    return out


def okay_api():
    d = json.loads(read(os.path.join(ROOT, "scripts", "okay_api.json")))
    entries = []
    for e in d["entries"]:
        full = "Okay." + e["name"] if e["area"] == "Okay" else "Okay.%s.%s" % (e["area"], e["name"])
        calls = []
        for part in e.get("engine", "").split(","):
            part = part.strip()
            if "::" in part:
                cls, member = part.rsplit("::", 1)
                calls.append((cls.split("::")[-1], member))
        entries.append({"full": full, "name": e["name"], "calls": calls})
    removed = {r["old"]: r["use"] for r in d.get("removed", [])}
    return entries, removed


def registry():
    """The shared registry's own entries: OkayScript name -> Type.Member."""
    text = read(os.path.join(ROOT, "engine", "src", "Scripting", "ScriptApiCore.cpp"))
    return {m.group(1): "%s.%s" % (m.group(2), m.group(3))
            for m in re.finditer(r'\b(?:Fn|Method|Prop)\("([^"]+)",\s*"([^"]+)",\s*"([^"]+)"', text)}


def component_bindings():
    """Class -> set of method names, from the generated bindings."""
    text = read(os.path.join(ROOT, "engine", "src", "Scripting", "ScriptBindingsGenerated.cpp"))
    out = {}
    for m in re.finditer(r'\{"(\w+)", \{[^}]*\}, \d+, ArgKind::\w+, \[\]\(Component& self[^\n]*?static_cast<(\w+)&>', text):
        out.setdefault(m.group(2), set()).add(m.group(1))
    return out


STOP_WORDS = {"set", "get", "is", "on", "off", "to", "the", "a", "of", "by", "x", "y", "z", "okay", "net"}


def words_of(text):
    """The meaning words of a name: lower case, digits and a plural 's' dropped, small words left out."""
    out = set()
    for w in re.split(r"[_.]|(?<=[a-z])(?=[A-Z])", text):
        w = re.sub(r"\d+(d)?$", "", w.lower())
        if len(w) > 3 and w.endswith("s"):
            w = w[:-1]
        if w and w not in STOP_WORDS:
            out.add(w)
    return out


def api_hits(name, body, api):
    """The entries whose engine call the body makes and whose name shares a meaning word with the built-in's."""
    words = words_of(name)
    hits = []
    for e in api:
        ewords = words_of(e["full"])
        if not (words & ewords):
            continue
        for cls, member in e["calls"]:
            if not re.search(r"\b%s\b" % re.escape(cls), body):
                continue
            if not re.search(r"(->|\.|::)%s\b" % re.escape(member), body):
                continue
            hits.append(e)
            break
    hits.sort(key=lambda e: (-len(words & words_of(e["full"])), e["full"]))
    return hits


def component_hit(name, body, comps):
    """A generated binding the body calls whose class or method shares a meaning word with the built-in's name."""
    words = words_of(name)
    for cls in sorted(comps):
        if cls in INCIDENTAL_CLASSES:
            continue
        if not re.search(r"\b%s\b" % re.escape(cls), body):
            continue
        for meth in sorted(comps[cls]):
            if meth in GENERIC_MEMBERS or not (words & (words_of(cls) | words_of(meth))):
                continue
            if re.search(r"(->|\.)%s\(" % re.escape(meth), body):
                return "%s.%s" % (cls, meth)
    return None


# Built-ins that looked the same by name or engine call, but reading the two bodies (or running them,
# tests/test_script_vm_aliases.cpp) showed a different job, argument shape or answer. Each needs its own API entry
# (or a decision) before it can go; an alias would change what scripts do.
CHECKED_DIFFERENT = {
    "ui_radio_value": "the chosen toggle of a radio group by group name; Okay.UI.toggle_value reads one toggle",
    "set_slider": "UISlider::SetValue (snaps and fires on_change); Okay.UI.set_slider sets the value as ui_set_slider does",
    "move_to": "walks toward a 2D point at a speed this frame; Okay.Transform.move_local_by moves by an offset",
    "on_key_move": "reads WASD and moves on the XY plane (or drives a 2D body); no API entry does that",
    "on_key_move3": "reads WASD and moves on the XZ ground (or drives a 3D body); no API entry does that",
    "action_held": "seconds held; the API answers yes / no",
    "mouse_x": "one number; the API gives the position as a vector",
    "mouse_y": "one number; the API gives the position as a vector",
    "set_parent": "an unknown parent's name leaves the object where it is; the API moves it to the root",
    "parent_of": "the parent's name; the API gives the object",
    "spin": "turns the object by degrees a second; Okay.Physics.spin reads a body's spin",
    "face": "turns toward a named object on Y or Z; Okay.Transform.face takes a point",
    "follow": "this object chases a named one; Okay.Camera.follow points the camera",
    "stop": "stops the body; Okay.Audio.stop stops a sound",
    "exists": "whether an object exists; Okay.Save.exists is about a save slot",
    "save": "a key in a save file; Okay.Save.save writes a whole-game slot",
    "load": "a key from a save file; Okay.Save.load loads a whole-game slot",
    "set_scale": "one number for all three axes; the API takes a vector",
    "set_velocity": "x, y, z numbers, a 2D body first; the API takes a vector, a 3D body first",
    "show": "shows the renderer; Okay.UI.show switches the object on",
    "hide": "hides the renderer; Okay.UI.hide switches the object off",
    "set_color": "takes r, g, b (and alpha); the API takes a colour and keeps alpha",
    "set_progress": "the bar's own SetValue; the API clamps to 0-1 and also fills a slider",
    "ui_set_text": "the object's name comes first; the API takes the text first",
    "ui_set_interactable": "the object's name comes first; the API takes yes / no first",
    "after": "the VM's own timers (no id back); Okay.Timer.after schedules an engine timer and returns its id",
    "every": "the VM's own timers (no id back); Okay.Timer.every schedules an engine timer and returns its id",
    "spawn": "instantiates a prefab file here; Okay.Net.spawn spawns over the network",
    "net_spawn": "x, y, z numbers through the NetworkManager; the API takes a vector through Net",
    "net_send_to": "the NetworkManager and no answer; the API sends through Net and answers whether it went",
    "net.players": "a list of player ids; Okay.Net.player_count is a number",
    "net.player_count": "the NetworkManager's count; the API counts through Net",
    "net.player_name": "a player's name; Okay.Net.player_count is a number",
    "net.rollback_players": "the rollback session's players; Okay.Net.player_count is a number",
    "build_palette_add": "-1 and quiet without BuildMode, three texts; the API reports a missing BuildMode and checks the prefab path",
    "build_palette_select": "answers yes / no and is quiet without BuildMode; the API answers nothing and reports it",
    "build_enter": "drives the scene's first BuildMode (the player's) and is quiet without one; the Okay.Inventory build entries act on the target object's BuildMode, so old scripts keep this name",
    "build_exit": "drives the scene's first BuildMode (the player's) and is quiet without one; the Okay.Inventory build entries act on the target object's BuildMode, so old scripts keep this name",
    "build_toggle": "drives the scene's first BuildMode (the player's) and is quiet without one; the Okay.Inventory build entries act on the target object's BuildMode, so old scripts keep this name",
    "build_active": "drives the scene's first BuildMode (the player's) and is quiet without one; the Okay.Inventory build entries act on the target object's BuildMode, so old scripts keep this name",
    "build_link_mode": "drives the scene's first BuildMode (the player's) and is quiet without one; the Okay.Inventory build entries act on the target object's BuildMode, so old scripts keep this name",
    "build_palette_clear": "drives the scene's first BuildMode (the player's) and is quiet without one; the Okay.Inventory build entries act on the target object's BuildMode, so old scripts keep this name",
    "build_selected": "drives the scene's first BuildMode (the player's) and is quiet without one; the Okay.Inventory build entries act on the target object's BuildMode, so old scripts keep this name",
    "build_clear": "drives the scene's first BuildMode (the player's) and is quiet without one; the Okay.Inventory build entries act on the target object's BuildMode, so old scripts keep this name",
    "build_undo": "drives the scene's first BuildMode (the player's) and is quiet without one; the Okay.Inventory build entries act on the target object's BuildMode, so old scripts keep this name",
    "build_redo": "drives the scene's first BuildMode (the player's) and is quiet without one; the Okay.Inventory build entries act on the target object's BuildMode, so old scripts keep this name",
    "nav_move_to": "takes an optional object name first and answers 1 / 0 quietly; the API takes the object last, so old scripts keep this name",
    "nav_arrived": "takes an optional object name first and answers 1 / 0 quietly; the API takes the object last, so old scripts keep this name",
    "nav_remaining": "takes an optional object name first and answers 1 / 0 quietly; the API takes the object last, so old scripts keep this name",
    "grid_move_to": "takes an optional object name first and answers 1 / 0 quietly; the API takes the object last, so old scripts keep this name",
    "grid_move_cell": "takes an optional object name first and answers 1 / 0 quietly; the API takes the object last, so old scripts keep this name",
    "grid_arrived": "takes an optional object name first and answers 1 / 0 quietly; the API takes the object last, so old scripts keep this name",
    "grid_set_tile_cost": "takes an optional object name first and answers 1 / 0 quietly; the API takes the object last, so old scripts keep this name",
    "grid_set_cell_cost": "takes an optional object name first and answers 1 / 0 quietly; the API takes the object last, so old scripts keep this name",
    "grid_block": "takes an optional object name first and answers 1 / 0 quietly; the API takes the object last, so old scripts keep this name",
    "action_x": "one number (x); Okay.Input.action_direction gives the vector",
    "action_y": "one number (y); Okay.Input.action_direction gives the vector",
    "get": "this script's own variable, none when unknown; Okay.Scripts.get reads any object's scripts and reports an unknown one",
    "set": "this script's own variable; Okay.Scripts.set writes any object's scripts and reports an unknown name",
    "call": "also calls built-ins and answers none when missing; Okay.Scripts.call reports a missing function",
    "set_scale3": "x, y, z numbers; the API takes a vector",
    "scale_x": "one number; the API gives the scale as a vector",
    "scale_y": "one number; the API gives the scale as a vector",
    "scale_z": "one number; the API gives the scale as a vector",
    "velocity_x": "one number, a 2D body first; the API gives the velocity as a vector",
    "velocity_y": "one number, a 2D body first; the API gives the velocity as a vector",
    "velocity_z": "one number; the API gives the velocity as a vector",
    "face_velocity": "turns the object along its velocity; no API entry does that",
    "forward_x": "one number; the API gives the direction as a vector",
    "forward_y": "one number; the API gives the direction as a vector",
    "forward_z": "one number; the API gives the direction as a vector",
    "right_x": "one number; the API gives the direction as a vector",
    "right_y": "one number; the API gives the direction as a vector",
    "right_z": "one number; the API gives the direction as a vector",
    "move_forward": "moves along its forward by a distance; no API entry does that",
    "move_right": "moves along its right by a distance; no API entry does that",
    "__object_CompareTag": "the object comes first (C# CompareTag); the API takes the tag first",
    "__object_SetActive": "switches an object on or off (C# SetActive); matched by mistake to Okay.Objects.name",
    "ui_slider_value": "a slider's raw value; Okay.UI.progress answers 0 to 1",
    "ui_set_slider": "the object's name comes first and the raw value; the API takes 0 to 1 first",
    "ui_set_progress": "the object's name comes first; the API takes the value first",
    "save_scene": "the slot's scene; Okay.Save.label is the slot's label",
    "save_play_time": "the slot's play time; Okay.Save.label is the slot's label",
    "save_play_text": "the slot's play time as text; Okay.Save.label is the slot's label",
    "save_date": "the slot's date; Okay.Save.label is the slot's label",
    "save_ago": "how long ago the slot was saved; Okay.Save.label is the slot's label",
    "set_text_of": "the object's name comes first; the API takes the text first",
    "debug_log": "writes [script] and joins every argument; Okay.log writes one text alone (the owner decides)",
    "log_warn": "writes [script] and joins every argument; Okay.warn writes one text alone (the owner decides)",
    "log_error": "writes [script] and joins every argument; Okay.error writes one text alone (the owner decides)",
    "net_connected": "1 / 0 from the NetworkManager; the API answers yes / no from Net",
    "net_send": "the NetworkManager; the API sends through Net and answers whether it went",
    "prefs_save": "takes a file name; the API always writes game.okayprefs",
    "play_sound": "play_sound(volume) plays a one-shot; the API's argument is a file",
    "craft": "1 / 0 and quiet without Crafting; the API answers yes / no and reports a missing Crafting",
    "can_craft": "1 / 0 and quiet without Crafting; the API answers yes / no and reports a missing Crafting",
    "inv_count": "0 without an Inventory; the API reports a missing Inventory",
}


def classify(bs, api, removed, reg, comps):
    by_name = {e["name"]: e for e in api}
    bodies = defaultdict(list)
    for name, _, _, body in bs:
        bodies[re.sub(r"\s+", "", body)].append(name)
    rows = []
    for name, path, line, body in bs:
        key = re.sub(r"\s+", "", body)
        first = sorted(bodies[key])[0]
        if name in removed:
            row = ("remove", removed[name], "okay_api.json retired this name")
        elif name in CHECKED_DIFFERENT:
            row = ("differs", "", CHECKED_DIFFERENT[name])
        elif name in reg:
            row = ("same", reg[name], "a shared-registry entry has this name")
        elif len(bodies[key]) > 1 and len(key) > 40 and first != name:
            row = ("remove", first, "the same body as this built-in")
        elif name.replace(".", "_") in by_name:
            row = ("same", by_name[name.replace(".", "_")]["full"], "same name (check it is the same job)")
        else:
            hits = api_hits(name, body, api)
            if hits:
                also = ", ".join(h["full"] for h in hits[1:3])
                row = ("same", hits[0]["full"], "same engine call" + (" (also: %s)" % also if also else ""))
            else:
                comp = component_hit(name, body, comps)
                capture = re.match(r"\s*\[([^\]]*)\]", body)
                called = set(m.group(1) for m in re.finditer(r"\b([A-Za-z_]\w*)\s*(?:\(|::|<)", body))
                if comp:
                    row = ("component", comp, "same engine call as the generated binding")
                elif capture is not None and all(x.strip() in PURE_CAPTURES for x in capture.group(1).split(",")) \
                        and called <= LANGUAGE_CALLS:
                    row = ("language", "", "calls nothing of the engine: standard library")
                else:
                    row = ("missing", "", "no OkayEngine API entry does this yet")
        rows.append((name, path, line) + row)
    return rows


MEANING = {
    "same": "the OkayEngine API (or the shared registry) already does this: becomes an alias, then a removed name",
    "component": "the same engine call as a generated component binding: becomes an alias of it",
    "language": "calls nothing of the engine (text, maths, lists): belongs in the OkayScript standard library",
    "differs": "looked the same, but reading or running it showed another job or answer: needs its own entry first",
    "missing": "an engine feature the OkayEngine API lacks: add the entry to okay_api.json first, then alias",
    "remove": "a second copy: a name okay_api.json already retired, or the same body as another built-in",
}
MARKS = ("same", "differs", "component", "language", "missing", "remove")


def render(rows, alias_rows, counts):
    marks = Counter(r[3] for r in rows)
    out = []
    w = out.append
    w("# Script VM built-ins against the OkayEngine API (coverage list)")
    w("")
    w("> **What this is:** every hand-written built-in of the script VM (`b[\"name\"]` in")
    w("> `engine/src/Scripting/OkayScriptVM_*.cpp`) mapped against the shared OkayEngine API (`scripts/okay_api.json`),")
    w("> the shared registry (`ScriptApiCore.cpp`) and the component bindings generated from the headers")
    w("> (`ScriptBindingsGenerated.cpp`). It is step 5 of the one-front-end plan")
    w("> (`docs/status/duplicates_script_render.md`, S6): each built-in the shared API covers becomes a thin alias, then a")
    w("> removed name. **Nothing is deleted yet.**")
    w(">")
    w("> **Generated** by `python3 scripts/vm_builtin_coverage.py` (`--check` says whether it is current). The marks come")
    w("> from names and engine calls read from the source, not from running the code. A \"same\" row is a strong hint,")
    w("> checked when it is turned into an alias: arguments and edge cases (a missing or destroyed object, an empty name)")
    w("> can differ. \"missing\" rows are where the OkayEngine API has to grow before the built-in can go.")
    w("")
    w("## Summary")
    w("")
    w("| Mark | Built-ins | Meaning |")
    w("|---|---|---|")
    for m in MARKS:
        w("| %s | %d | %s |" % (m, marks.get(m, 0), MEANING[m]))
    w("| **all** | **%d** | |" % len(rows))
    w("")
    w("Read against %(api)d OkayEngine API entries (and %(removed)d names it retired), %(reg)d shared-registry entries and"
      " %(comps)d generated component classes. Plus %(aliases)d `alias(...)` second names (listed at the end): each is"
      " **remove** once scripts use one name." % counts)
    w("")
    done = [r for r in alias_rows if r[1].startswith("Okay.")]
    w("**Already aliases of the OkayEngine API: %d.** A built-in turned into `alias(\"name\", \"Okay.X.y\")` calls the"
      " shared function itself; `tests/test_script_vm_aliases.cpp` runs each old name next to its `Okay.*` name." % len(done))
    w("")
    w("| Name | Now calls | Where |")
    w("|---|---|---|")
    for a, b, path, line in done:
        w("| `%s` | `%s` | `%s:%d` |" % (a, b, path.split("/")[-1], line))
    w("")
    w("## By file")
    w("")
    w("| File | " + " | ".join(MARKS) + " |")
    w("|---|" + "---|" * len(MARKS))
    per = defaultdict(Counter)
    for r in rows:
        per[r[1]][r[3]] += 1
    for f in sorted(per):
        w("| `%s` | " % f.split("/")[-1] + " | ".join(str(per[f][m]) for m in MARKS) + " |")
    w("")
    w("## Every built-in")
    cur = None
    for name, path, line, mark, target, why in rows:
        if path != cur:
            cur = path
            w("")
            w("### `%s`" % path.split("/")[-1])
            w("")
            w("| Built-in | Line | Mark | Same as / use | Why |")
            w("|---|---|---|---|---|")
        tgt = ("`%s`" % target.replace("|", "\\|").replace("`", "'")) if target else ""
        w("| `%s` | %d | %s | %s | %s |" % (name, line, mark, tgt, why))
    w("")
    w("## Second names (`alias`)")
    w("")
    w("| Name | Built-in it calls | Where |")
    w("|---|---|---|")
    for a, b, path, line in alias_rows:
        w("| `%s` | `%s` | `%s:%d` |" % (a, b, path.split("/")[-1], line))
    w("")
    return "\n".join(out)


def main():
    bs = builtins()
    api, removed = okay_api()
    reg = registry()
    comps = component_bindings()
    alias_rows = aliases()
    rows = classify(bs, api, removed, reg, comps)
    if "--summary" in sys.argv:
        print(len(rows), "built-ins:", dict(Counter(r[3] for r in rows)), "| aliases:", len(alias_rows))
        return 0
    counts = {"api": len(api), "removed": len(removed), "reg": len(reg), "comps": len(comps), "aliases": len(alias_rows)}
    text = render(rows, alias_rows, counts)
    if "--check" in sys.argv:
        if (read(OUT) if os.path.exists(OUT) else "") != text:
            print("vm_builtin_coverage: docs/scripting/vm_builtin_coverage.md is out of date; "
                  "run python3 scripts/vm_builtin_coverage.py")
            return 1
        return 0
    with open(OUT, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    print("wrote", rel(OUT), "(%d built-ins)" % len(rows))
    return 0


if __name__ == "__main__":
    sys.exit(main())
