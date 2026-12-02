-- Player (Lua, the OkayEngine script API). Every part of the engine a game script usually touches, once:
-- it falls onto the ground and counts the hits, moves with the Right arrow key, spins, plays its sound, drives its
-- animation's "speed", writes the score on screen, has the camera follow it, uses a timer, sends "ping" to Target,
-- crafts a torch, saves and loads, adds a crate from a prefab and loads a part of the level over a few frames.
local Player = {
    -- setting group="Movement" range=0..20 unit="m/s" tip="How fast the Right arrow key moves the player"
    speed = 3,
    hits = 0,
    score = 0,
    ticks = 0,
    timer_fired = false,
    part_loaded = false,
    saved = false,
    loaded = false,
}

function Player:on_start()
    Okay.log("Player (Lua) starts")
    Okay.Camera.follow(Okay.Objects.self())
    Okay.Audio.play("beep.wav")
    Okay.Inventory.add("wood", 2)
    Okay.Inventory.add("cloth", 1)
    Okay.Inventory.craft("torch")
    Okay.Timer.after(0.5, "on_timer")
    self.saved = Okay.Save.save("example_lua", "Lua example")
    self.loaded = Okay.Save.label("example_lua") == "Lua example"   -- read back (Okay.Save.load would put the whole game back)
    Okay.Objects.from_prefab("crate.okayprefab", Vector3.new(3, 4, 0))
    Okay.Scenes.add("part.okayscene", Vector3.new(0, 0, 8), "on_part_loaded")
end

function Player:on_update(dt)
    self.ticks = self.ticks + 1
    Okay.Transform.turn_by(Vector3.new(0, 45 * dt, 0))
    if Okay.Input.key_held("right") then
        Okay.Transform.move_by(Vector3.new(self.speed * dt, 0, 0))
    end
    Okay.Animation.set_number("speed", self.speed)
    Okay.UI.set_text("Score: " .. self.score, "Score")
    if self.ticks % 10 == 0 then
        Okay.Events.send("ping", self.ticks, "Target")
    end
end

function Player:on_hit_begin(other)
    self.hits = self.hits + 1
    self.score = self.score + 10
    Okay.Audio.play("beep.wav")
end

function Player:on_timer()
    self.timer_fired = true
    self.score = self.score + 1
end

function Player:on_part_loaded()
    self.part_loaded = true
end

return Player
