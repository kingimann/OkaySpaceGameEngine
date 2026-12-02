-- Target (Lua): counts the "ping" messages the Player sends and turns a little at each one.
local Target = { pings = 0, last = 0 }

function Target:ping(n)
    self.pings = self.pings + 1
    self.last = n
    Okay.Transform.turn_by(Vector3.new(0, 15, 0))
end

return Target
