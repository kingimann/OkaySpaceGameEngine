using Okay;

// Spinner: turns around Y and bobs up and down.
// Its public fields are settings you can change in the Inspector; a "// setting" line above one describes it.
public class Spinner : Script
{
    // setting group="Turning" range=0..360 unit="deg/s" tip="How fast it turns"
    public float degreesPerSecond = 90f;

    // setting group="Bobbing" range=0..3 unit="m" tip="How far it bobs up and down"
    public float bobHeight = 0.5f;
    // setting group="Bobbing" range=0..10 tip="How fast it bobs"
    public float bobSpeed = 2f;

    Vector3 start;
    float time;

    // A property: the height above the start, worked out when it is read.
    public float Height => Math.Sin(time * bobSpeed) * bobHeight;

    void OnStart()
    {
        start = Okay.Transform.Position();
        Okay.Log($"{Okay.Objects.Name()} starts spinning at {degreesPerSecond} degrees a second");
    }

    void OnUpdate(float dt)
    {
        time += dt;
        Okay.Transform.TurnBy(new Vector3(0, degreesPerSecond * dt, 0));
        Okay.Transform.SetPosition(start + new Vector3(0, Height, 0));
    }
}
