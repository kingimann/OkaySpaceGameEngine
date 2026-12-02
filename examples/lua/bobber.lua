-- Bobber: a coroutine moves the cube up, waits, and moves it down again, forever.
local Bobber = { height = 1.5, seconds = 1 }

-- yields until t seconds have passed; returns the time it waited
local function wait(t)
    local waited = coroutine.yield()
    while waited < t do waited = waited + coroutine.yield() end
    return waited
end

function Bobber:on_start()
    local start = Okay.Transform.position()
    self.job = coroutine.wrap(function()
        while true do
            local t = 0
            while t < self.seconds do
                t = t + wait(0)
                local k = math.min(t / self.seconds, 1)
                Okay.Transform.set_position(start + Vector3(0, k * self.height, 0))
            end
            wait(0.5)
            Okay.Transform.set_position(start)
            wait(0.5)
        end
    end)
end

function Bobber:on_update(dt)
    self.job(dt)
end

return Bobber
