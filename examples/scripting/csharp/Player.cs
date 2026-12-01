using Okay;

// Player (C#, the OkayEngine script API). Every part of the engine a game script usually touches, once:
// it falls onto the ground and counts the hits, moves with the Right arrow key, spins, plays its sound, drives its
// animation's "speed", writes the score on screen, has the camera follow it, uses a timer, sends "ping" to Target,
// crafts a torch, saves and loads, adds a crate from a prefab and loads a part of the level over a few frames.
public class Player : Script
{
    // setting group="Movement" range=0..20 unit="m/s" tip="How fast the Right arrow key moves the player"
    public float speed = 3f;
    public int hits = 0;
    public int score = 0;
    public int ticks = 0;
    public bool timer_fired = false;
    public bool part_loaded = false;
    public bool saved = false;
    public bool loaded = false;

    void OnStart()
    {
        Okay.Log("Player (C#) starts");
        Okay.Camera.Follow(Okay.Objects.Self());
        Okay.Audio.Play("beep.wav");
        Okay.Inventory.Add("wood", 2);
        Okay.Inventory.Add("cloth", 1);
        Okay.Inventory.Craft("torch");
        Okay.Timer.After(0.5f, "OnTimer");
        saved = Okay.Save.Save("example_csharp", "C# example");
        loaded = Okay.Save.Label("example_csharp") == "C# example";   // read back (Okay.Save.Load would put the whole game back)
        Okay.Objects.FromPrefab("crate.okayprefab", new Vector3(3, 4, 0));
        Okay.Scenes.Add("part.okayscene", new Vector3(0, 0, 8), "OnPartLoaded");
    }

    void OnUpdate(float dt)
    {
        ticks = ticks + 1;
        Okay.Transform.TurnBy(new Vector3(0, 45 * dt, 0));
        if (Okay.Input.KeyHeld("right"))
            Okay.Transform.MoveBy(new Vector3(speed * dt, 0, 0));
        Okay.Animation.SetNumber("speed", speed);
        Okay.UI.SetText("Score: " + score, "Score");
        if (ticks % 10 == 0)
            Okay.Events.Send("ping", ticks, "Target");
    }

    void OnHitBegin(GameObject other)
    {
        hits = hits + 1;
        score = score + 10;
        Okay.Audio.Play("beep.wav");
    }

    public void OnTimer()
    {
        timer_fired = true;
        score = score + 1;
    }

    public void OnPartLoaded()
    {
        part_loaded = true;
    }
}
