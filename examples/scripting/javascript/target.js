// Target (JavaScript): counts the "ping" messages the Player sends and turns a little at each one.
var pings = 0;
var last = 0;

function ping(n) {
    pings = pings + 1;
    last = n;
    Okay.Transform.turnBy(new Vector3(0, 15, 0));
}
