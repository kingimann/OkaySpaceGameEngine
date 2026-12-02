// Player (JavaScript, the OkayEngine script API). Every part of the engine a game script usually touches, once:
// it falls onto the ground and counts the hits, moves with the Right arrow key, spins, plays its sound, drives its
// animation's "speed", writes the score on screen, has the camera follow it, uses a timer, sends "ping" to Target,
// crafts a torch, saves and loads, adds a crate from a prefab and loads a part of the level over a few frames.
// setting group="Movement" range=0..20 unit="m/s" tip="How fast the Right arrow key moves the player"
var speed = 3;
var hits = 0;
var score = 0;
var ticks = 0;
var timer_fired = false;
var part_loaded = false;
var saved = false;
var loaded = false;

function onStart() {
    Okay.log("Player (JavaScript) starts");
    Okay.Camera.follow(Okay.Objects.self());
    Okay.Audio.play("beep.wav");
    Okay.Inventory.add("wood", 2);
    Okay.Inventory.add("cloth", 1);
    Okay.Inventory.craft("torch");
    Okay.Timer.after(0.5, "onTimer");
    saved = Okay.Save.save("example_javascript", "JavaScript example");
    loaded = Okay.Save.label("example_javascript") === "JavaScript example";   // read back (Okay.Save.load would put the whole game back)
    Okay.Objects.fromPrefab("crate.okayprefab", new Vector3(3, 4, 0));
    Okay.Scenes.add("part.okayscene", new Vector3(0, 0, 8), "onPartLoaded");
}

function onUpdate(dt) {
    ticks = ticks + 1;
    Okay.Transform.turnBy(new Vector3(0, 45 * dt, 0));
    if (Okay.Input.keyHeld("right")) {
        Okay.Transform.moveBy(new Vector3(speed * dt, 0, 0));
    }
    Okay.Animation.setNumber("speed", speed);
    Okay.UI.setText("Score: " + score, "Score");
    if (ticks % 10 === 0) {
        Okay.Events.send("ping", ticks, "Target");
    }
}

function onHitBegin(other) {
    hits = hits + 1;
    score = score + 10;
    Okay.Audio.play("beep.wav");
}

function onTimer() {
    timer_fired = true;
    score = score + 1;
}

function onPartLoaded() {
    part_loaded = true;
}
