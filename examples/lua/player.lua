-- Player: W A S D move the ball; Space jumps it up and down.
local Player = {
    speed = 6,
    jumpHeight = 2,
}

function Player:on_start()
    self.home = Okay.Transform.position()
    self.hop = 0
    Okay.log("Lua player ready on " .. Okay.Objects.name())
end

function Player:on_update(dt)
    local x, z = 0, 0
    if Okay.Input.key_held("a") then x = x - 1 end
    if Okay.Input.key_held("d") then x = x + 1 end
    if Okay.Input.key_held("w") then z = z + 1 end
    if Okay.Input.key_held("s") then z = z - 1 end
    Okay.Transform.move_by(Vector3(x, 0, z) * (self.speed * dt))
    if Okay.Input.key_pressed("space") and self.hop <= 0 then self.hop = 1 end
    if self.hop > 0 then
        self.hop = math.max(0, self.hop - dt * 2)
        local p = Okay.Transform.position()
        p = Vector3(p.x, self.home.y + math.sin(self.hop * math.pi) * self.jumpHeight, p.z)
        Okay.Transform.set_position(p)
    end
end

return Player
