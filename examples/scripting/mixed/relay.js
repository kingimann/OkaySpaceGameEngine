// Relay (JavaScript): passes each number it gets on to the C# relay, one more each time.
var got = 0;
var last = 0;

function relay(n) {
    got = got + 1;
    last = n;
    Okay.Store.set("javascript_last", n);
    Okay.Timer.after(0.05, "pass");
}

function pass() {
    Okay.Events.send("relay", last + 1, "Relay CSharp");
}
