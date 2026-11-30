using Okay;

// Relay (C#): passes each number it gets on to the visual-script relay, one more each time.
public class Relay : Script
{
    public int got = 0;
    public int last = 0;

    public void relay(int n)
    {
        got = got + 1;
        last = n;
        Okay.Store.Set("csharp_last", n);
        Okay.Timer.After(0.05f, "pass");
    }

    public void pass()
    {
        Okay.Events.Send("relay", last + 1, "Relay Visual");
    }
}
