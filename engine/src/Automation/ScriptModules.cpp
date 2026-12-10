// The gameplay module library (script.modules, script.add_module, script.test's module tests): small OkayScript scripts on
// the OkayEngine API (docs/scripting/okay_api.md) for the jobs most games need, each with its settings, the parts its
// object needs, the functions other scripts call on it (Okay.Scripts.call / Okay.Events.send), the events it announces
// (Okay.Events.announce) and its own test, run headless by script.test and by tests/test_automation_scripting.cpp.
//
// They do not repeat a system the engine has: items live in the Inventory part, the score in the scene store, dialogue
// in the Dialogue Runner; the modules only connect them to touches and calls. Written for this project, our own code.
#include "ScriptToolsInternal.hpp"

namespace okay::automation::scripttools {

namespace {

const char* const kHealth = R"okay(// Health (an OkayEngine script module, script.modules): how much health this object has.
// Other scripts hurt or heal it by calling its functions: Okay.Scripts.call("hurt", 3, "Player").
// At 0 it announces "died" with its name and, when hide_on_death is on, switches itself off.
// setting group="Health" range=1..1000 tip="Health at the start and the most it can have"
var max_health = 10
// setting group="Health" tip="Switch the object off when its health reaches 0"
var hide_on_death = true
var health = 10
var dead = false

function on_start() {
    health = max_health
}

function hurt(amount) {
    if (dead || amount <= 0) {
        return health
    }
    health = health - amount
    if (health <= 0) {
        health = 0
        dead = true
        Okay.Events.announce("died", Okay.Objects.name())
        if (hide_on_death) {
            Okay.Objects.set_on(false)
        }
    }
    return health
}

function heal(amount) {
    if (dead || amount <= 0) {
        return health
    }
    health = health + amount
    if (health > max_health) {
        health = max_health
    }
    return health
}

function is_dead() {
    return dead
}
)okay";

const char* const kHealthTest = R"okay({"name": "Health: hurt, heal, then die and switch off", "frames": 5,
 "settings": {"max_health": 10},
 "calls": [{"frame": 1, "function": "hurt", "args": [3]}, {"frame": 2, "function": "heal", "args": [1]},
           {"frame": 3, "function": "hurt", "args": [20]}, {"frame": 4, "function": "heal", "args": [5]}],
 "expect": [{"no_errors": true}, {"global": "health", "equals": 0}, {"global": "dead", "equals": true},
            {"active": false}, {"call": "is_dead", "equals": true}]})okay";

const char* const kScore = R"okay(// Score (an OkayEngine script module, script.modules): the scene's score, kept in the scene store under "score" so every
// script and graph can read it (Okay.Store.get("score", 0)). Other scripts add points: Okay.Scripts.call("add_points", 5, "Score").
// It announces "score_changed" with the new score and, when win_at is above 0 and reached, "won" once. With show_on set
// to a text object's name, that object shows "Score: N".
// setting group="Score" range=0..100000 tip="Points needed to win (0 = no goal)"
var win_at = 0
// setting group="Score" tip="The name of a text object that shows the score (empty = none)"
var show_on = ""
var score = 0
var won = false

function on_start() {
    score = Okay.Store.get("score", 0)
    show()
}

function add_points(points) {
    score = score + points
    Okay.Store.set("score", score)
    Okay.Events.announce("score_changed", score)
    show()
    if (win_at > 0 && score >= win_at && !won) {
        won = true
        Okay.Events.announce("won", score)
    }
    return score
}

function show() {
    if (show_on != "") {
        Okay.UI.set_text("Score: " + score, show_on)
    }
}
)okay";

const char* const kScoreTest = R"okay({"name": "Score: points add up in the store and win at the goal", "frames": 4,
 "settings": {"win_at": 5},
 "calls": [{"frame": 1, "function": "add_points", "args": [2]}, {"frame": 2, "function": "add_points", "args": [3]}],
 "expect": [{"no_errors": true}, {"store": "score", "equals": 5}, {"global": "score", "equals": 5}, {"global": "won", "equals": true}]})okay";

const char* const kPickup = R"okay(// Pickup (an OkayEngine script module, script.modules): something to collect. When an object with the tag who_tag comes
// into this object's trigger zone (give it a collider set as a trigger), or another script calls collect with it, it adds
// points to the scene's score (a Score module's add_points when score_object names its object, else the store's
// "score"), gives item to the collector's Inventory when item is set, announces "collected" and removes itself.
// setting group="Pickup" tip="The tag of the objects that can collect it"
var who_tag = "Player"
// setting group="Pickup" range=0..1000 tip="Points it gives"
var points = 1
// setting group="Pickup" tip="An item it puts in the collector's Inventory (empty = none)"
var item = ""
// setting group="Pickup" range=1..999 tip="How many of the item"
var amount = 1
// setting group="Pickup" tip="The object with the Score module (empty = the store's score)"
var score_object = ""
var collected = false

function on_overlap_begin(other) {
    if (Okay.Objects.has_tag(who_tag, other)) {
        collect(other)
    }
}

function collect(who) {
    if (collected) {
        return false
    }
    collected = true
    if (points != 0) {
        if (score_object != "") {
            Okay.Scripts.call("add_points", points, score_object)
        } else {
            Okay.Store.set("score", Okay.Store.get("score", 0) + points)
        }
    }
    if (item != "") {
        Okay.Inventory.add(item, amount, who)
    }
    Okay.Events.announce("collected", Okay.Objects.name())
    Okay.Objects.remove()
    return true
}
)okay";

const char* const kPickupTest = R"okay({"name": "Pickup: gives points and an item, then goes", "frames": 3,
 "objects": [{"name": "Player", "tag": "Player", "parts": ["Inventory"]}],
 "settings": {"points": 2, "item": "coin"},
 "calls": [{"frame": 1, "function": "collect", "args": [{"object": "Player"}]}],
 "expect": [{"no_errors": true}, {"store": "score", "equals": 2}, {"global": "collected", "equals": true}, {"exists": false}]})okay";

const char* const kInventory = R"okay(// Inventory (an OkayEngine script module, script.modules): a bag of items on this object, kept by its Inventory part.
// Other scripts give and take one at a time: Okay.Scripts.call("give", "key", "Player"). Every change announces
// "inventory_changed" with the object's name; an item that does not fit announces "inventory_full".
// setting group="Inventory" tip="An item the object starts with (empty = none)"
var start_item = ""
// setting group="Inventory" range=0..999 tip="How many of it"
var start_amount = 0

function on_start() {
    if (start_item != "" && start_amount > 0) {
        add(start_item, start_amount)
    }
}

function add(item, n) {
    if (Okay.Inventory.add(item, n)) {
        Okay.Events.announce("inventory_changed", Okay.Objects.name())
        return true
    }
    Okay.Events.announce("inventory_full", Okay.Objects.name())
    return false
}

function give(item) {
    return add(item, 1)
}

function take(item) {
    if (Okay.Inventory.take(item, 1)) {
        Okay.Events.announce("inventory_changed", Okay.Objects.name())
        return true
    }
    return false
}

function count(item) {
    return Okay.Inventory.count(item)
}

function has(item) {
    return Okay.Inventory.has(item, 1)
}
)okay";

const char* const kInventoryTest = R"okay({"name": "Inventory: give, take and count", "frames": 5,
 "object": {"parts": ["Inventory"]},
 "settings": {"start_item": "apple", "start_amount": 2},
 "calls": [{"frame": 1, "function": "give", "args": ["key"]}, {"frame": 2, "function": "give", "args": ["key"]},
           {"frame": 3, "function": "take", "args": ["key"]}],
 "expect": [{"no_errors": true}, {"call": "count", "args": ["key"], "equals": 1}, {"call": "count", "args": ["apple"], "equals": 2},
            {"call": "has", "args": ["sword"], "equals": false}]})okay";

const char* const kDoor = R"okay(// Door (an OkayEngine script module, script.modules): slides open, up by open_height over open_time seconds, when open is
// called or an object with the tag who_tag comes into its trigger zone; with key set, that object needs the item in its
// Inventory ("door_locked" is announced when it lacks it). It announces "door_opened" when it starts to open; close
// slides it back.
// setting group="Door" range=0..50 unit="m" tip="How far up it slides"
var open_height = 3
// setting group="Door" range=0..30 unit="s" tip="How long opening takes"
var open_time = 1
// setting group="Door" tip="The tag of the objects that open it by walking in"
var who_tag = "Player"
// setting group="Door" tip="An item the opener needs (empty = none)"
var key = ""
var opening = false
var closing = false
var is_open = false
var progress = 0
var closed_at = vec3(0, 0, 0)

function on_start() {
    closed_at = Okay.Transform.position()
}

function on_overlap_begin(other) {
    if (!Okay.Objects.has_tag(who_tag, other)) {
        return
    }
    if (key != "" && !Okay.Inventory.has(key, 1, other)) {
        Okay.Events.announce("door_locked", Okay.Objects.name())
        return
    }
    open()
}

function open() {
    if (is_open || opening) {
        return false
    }
    opening = true
    closing = false
    Okay.Events.announce("door_opened", Okay.Objects.name())
    return true
}

function close() {
    if (progress <= 0 || closing) {
        return false
    }
    closing = true
    opening = false
    return true
}

function on_update(dt) {
    if (!opening && !closing) {
        return
    }
    var step = 1
    if (open_time > 0) {
        step = dt / open_time
    }
    if (opening) {
        progress = progress + step
        if (progress >= 1) {
            progress = 1
            opening = false
            is_open = true
        }
    } else {
        progress = progress - step
        if (progress <= 0) {
            progress = 0
            closing = false
            is_open = false
        }
    }
    Okay.Transform.set_position(vec3(closed_at.x, closed_at.y + open_height * progress, closed_at.z))
}
)okay";

const char* const kDoorTest = R"okay({"name": "Door: opens all the way when asked", "frames": 60,
 "object": {"name": "Door", "position": [2, 0, 5]},
 "settings": {"open_height": 3, "open_time": 0.5},
 "calls": [{"frame": 1, "function": "open"}],
 "expect": [{"no_errors": true}, {"global": "is_open", "equals": true}, {"position": [2, 3, 5], "within": 0.001}]})okay";

const char* const kPatrol = R"okay(// Patrol (an OkayEngine script module, script.modules): walks back and forth between where it starts and `distance` away
// along (dir_x, dir_z), at `speed`, resting `wait` seconds at each end. turn_around sends it back at once.
// setting group="Patrol" range=0..100 unit="m" tip="How far it walks from where it starts"
var distance = 4
// setting group="Patrol" range=0..50 unit="m/s" tip="How fast it walks"
var speed = 2
// setting group="Patrol" range=0..30 unit="s" tip="How long it rests at each end"
var wait = 0
// setting group="Patrol" tip="Which way it walks: X part"
var dir_x = 1
// setting group="Patrol" tip="Which way it walks: Z part"
var dir_z = 0
var start_at = vec3(0, 0, 0)
var along = 0
var heading = 1
var resting = 0

function on_start() {
    start_at = Okay.Transform.position()
}

function turn_around() {
    heading = -heading
    return heading
}

function on_update(dt) {
    if (resting > 0) {
        resting = resting - dt
        return
    }
    along = along + heading * speed * dt
    if (along >= distance) {
        along = distance
        heading = -1
        resting = wait
    }
    if (along <= 0) {
        along = 0
        heading = 1
        resting = wait
    }
    Okay.Transform.set_position(vec3(start_at.x + dir_x * along, start_at.y, start_at.z + dir_z * along))
}
)okay";

const char* const kPatrolTest = R"okay({"name": "Patrol: out to the far end and part of the way back", "frames": 150,
 "object": {"position": [0, 1, 0]},
 "settings": {"distance": 4, "speed": 2},
 "expect": [{"no_errors": true}, {"global": "heading", "equals": -1}, {"position": [3, 1, 0], "within": 0.1}]})okay";

const char* const kCheckpoint = R"okay(// Checkpoint (an OkayEngine script module, script.modules): when an object with the tag who_tag comes into its trigger
// zone (or reach is called), this place becomes the scene's checkpoint (the store's "checkpoint", a position) and
// "checkpoint" is announced with this object's name, the first time. Any script sends an object back to the last
// checkpoint with Okay.Scripts.call("send_back", Okay.Objects.find("Player"), "<this object>").
// setting group="Checkpoint" tip="The tag of the objects that reach it"
var who_tag = "Player"
var reached = false

function on_overlap_begin(other) {
    if (Okay.Objects.has_tag(who_tag, other)) {
        reach(other)
    }
}

function reach(who) {
    Okay.Store.set("checkpoint", Okay.Transform.position())
    if (!reached) {
        reached = true
        Okay.Events.announce("checkpoint", Okay.Objects.name())
    }
    return true
}

function send_back(who) {
    if (!Okay.Store.has("checkpoint")) {
        return false
    }
    Okay.Transform.set_position(Okay.Store.get("checkpoint", vec3(0, 0, 0)), who)
    return true
}
)okay";

const char* const kCheckpointTest = R"okay({"name": "Checkpoint: reached, then sends the player back", "frames": 4,
 "object": {"name": "Flag", "position": [1, 2, 3]},
 "objects": [{"name": "Player", "tag": "Player", "position": [9, 0, 9]}],
 "calls": [{"frame": 1, "function": "reach", "args": [{"object": "Player"}]}, {"frame": 2, "function": "send_back", "args": [{"object": "Player"}]}],
 "expect": [{"no_errors": true}, {"global": "reached", "equals": true}, {"store": "checkpoint", "equals": {"x": 1, "y": 2, "z": 3}},
            {"object": "Player", "position": [1, 2, 3], "within": 0.001}]})okay";

const char* const kDialogue = R"okay(// Dialogue trigger (an OkayEngine script module, script.modules): when an object with the tag who_tag comes into its
// trigger zone (or talk is called), the dialogue starts (Okay.Story.start_dialogue with runner, the Dialogue Runner
// object's name, empty = the first one, at start_line, -1 = its start). With once on it happens one time only. The
// story flag `flag` (when set) is switched on and "dialogue_started" is announced.
// setting group="Dialogue" tip="The tag of the objects that start it"
var who_tag = "Player"
// setting group="Dialogue" tip="The Dialogue Runner object (empty = the first one)"
var runner = ""
// setting group="Dialogue" tip="The line to start at (-1 = the start)"
var start_line = -1
// setting group="Dialogue" tip="Only the first time"
var once = true
// setting group="Dialogue" tip="A story flag to switch on (empty = none)"
var flag = ""
var talks = 0
var started = false

function on_overlap_begin(other) {
    if (Okay.Objects.has_tag(who_tag, other)) {
        talk(other)
    }
}

function talk(who) {
    if (once && talks > 0) {
        return false
    }
    talks = talks + 1
    if (flag != "") {
        Okay.Story.set_flag(flag, true)
    }
    started = Okay.Story.start_dialogue(runner, start_line)
    Okay.Events.announce("dialogue_started", Okay.Objects.name())
    return true
}
)okay";

const char* const kDialogueTest = R"okay({"name": "Dialogue trigger: once only, the flag is set", "frames": 4,
 "settings": {"flag": "met_guard"},
 "calls": [{"frame": 1, "function": "talk"}, {"frame": 2, "function": "talk"}],
 "expect": [{"no_errors": true}, {"global": "talks", "equals": 1}]})okay";

} // namespace

const std::vector<ScriptModule>& ScriptModules() {
    static const std::vector<ScriptModule> modules = {
        {"health", "Health", "How much health an object has: hurt, heal, announce \"died\" at 0 and switch off.",
         {{"max_health", "10", "Health at the start and the most it can have"}, {"hide_on_death", "true", "Switch the object off at 0"}},
         {}, {"hurt", "heal", "is_dead"}, {"died"}, kHealth, kHealthTest},
        {"score", "Score", "The scene's score in the store (\"score\"), add_points, an optional goal (\"won\") and a text object that shows it.",
         {{"win_at", "0", "Points needed to win (0 = no goal)"}, {"show_on", "\"\"", "A text object that shows the score"}},
         {}, {"add_points"}, {"score_changed", "won"}, kScore, kScoreTest},
        {"pickup", "Pickup", "Something to collect on touch: points, an item for the collector's Inventory, then it goes.",
         {{"who_tag", "\"Player\"", "Who can collect it"}, {"points", "1", "Points it gives"}, {"item", "\"\"", "An item for the collector"},
          {"amount", "1", "How many of the item"}, {"score_object", "\"\"", "The object with the Score module"}},
         {}, {"collect"}, {"collected"}, kPickup, kPickupTest},
        {"inventory", "Inventory", "A bag of items on the object (its Inventory part): give, take, count, has.",
         {{"start_item", "\"\"", "An item it starts with"}, {"start_amount", "0", "How many of it"}},
         {"Inventory"}, {"give", "take", "count", "has", "add"}, {"inventory_changed", "inventory_full"}, kInventory, kInventoryTest},
        {"door", "Door", "Slides open on touch or when asked, optionally only for someone with a key item; close slides it back.",
         {{"open_height", "3", "How far up it slides (m)"}, {"open_time", "1", "How long opening takes (s)"},
          {"who_tag", "\"Player\"", "Who opens it by walking in"}, {"key", "\"\"", "An item the opener needs"}},
         {}, {"open", "close"}, {"door_opened", "door_locked"}, kDoor, kDoorTest},
        {"patrol", "Patrol", "Walks back and forth along a line at a speed, resting at each end.",
         {{"distance", "4", "How far it walks (m)"}, {"speed", "2", "How fast (m/s)"}, {"wait", "0", "Rest at each end (s)"},
          {"dir_x", "1", "Direction: X part"}, {"dir_z", "0", "Direction: Z part"}},
         {}, {"turn_around"}, {}, kPatrol, kPatrolTest},
        {"checkpoint", "Checkpoint", "Becomes the scene's checkpoint when reached; send_back puts an object there.",
         {{"who_tag", "\"Player\"", "Who reaches it"}}, {}, {"reach", "send_back"}, {"checkpoint"}, kCheckpoint, kCheckpointTest},
        {"dialogue_trigger", "Dialogue Trigger", "Starts a dialogue (the Dialogue Runner) on touch or when asked, once or every time, and sets a story flag.",
         {{"who_tag", "\"Player\"", "Who starts it"}, {"runner", "\"\"", "The Dialogue Runner object"}, {"start_line", "-1", "The line to start at"},
          {"once", "true", "Only the first time"}, {"flag", "\"\"", "A story flag to switch on"}},
         {}, {"talk"}, {"dialogue_started"}, kDialogue, kDialogueTest},
    };
    return modules;
}

const ScriptModule* FindScriptModule(const std::string& id) {
    for (const ScriptModule& m : ScriptModules()) if (id == m.id) return &m;
    return nullptr;
}

} // namespace okay::automation::scripttools
