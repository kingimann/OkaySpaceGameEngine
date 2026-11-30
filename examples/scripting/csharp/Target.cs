using Okay;

// Target (C#): counts the "ping" messages the Player sends and turns a little at each one.
public class Target : Script
{
    public int pings = 0;
    public int last = 0;

    public void Ping(int n)
    {
        pings = pings + 1;
        last = n;
        Okay.Transform.TurnBy(new Vector3(0, 15, 0));
    }
}
