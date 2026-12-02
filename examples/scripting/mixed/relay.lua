-- Relay (Lua): passes each number it gets on to the JavaScript relay, one more each time.
local Relay = { got = 0, last = 0 }

function Relay:relay(n)
    self.got = self.got + 1
    self.last = n
    Okay.Store.set("lua_last", n)
    Okay.Timer.after(0.05, "pass")
end

function Relay:pass()
    Okay.Events.send("relay", self.last + 1, "Relay JavaScript")
end

return Relay
