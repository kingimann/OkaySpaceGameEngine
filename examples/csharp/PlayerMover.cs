using Okay;

// PlayerMover: W A S D move the ball; Space jumps (an arc worked out every frame).
public class PlayerMover : Script
{
    // setting group="Movement" range=0..20 unit="m/s" tip="How fast the ball rolls"
    public float speed = 6f;
    // setting group="Movement" range=0..10 unit="m" tip="How high it jumps"
    public float jumpHeight = 2f;

    public int Jumps { get; private set; }
    float jumpTime = -1f;   // below 0: not jumping
    float baseY;

    void OnUpdate(float dt)
    {
        float x = 0, z = 0;
        if (Okay.Input.KeyHeld("a")) x -= 1;
        if (Okay.Input.KeyHeld("d")) x += 1;
        if (Okay.Input.KeyHeld("w")) z += 1;
        if (Okay.Input.KeyHeld("s")) z -= 1;
        Okay.Transform.MoveBy(new Vector3(x, 0, z) * speed * dt);

        if (Okay.Input.KeyPressed("space") && jumpTime < 0)
        {
            jumpTime = 0;
            baseY = Okay.Transform.Position().y;
            Jumps++;
        }
        if (jumpTime >= 0)
        {
            jumpTime = Math.Min(jumpTime + dt * 2f, 1f);
            var p = Okay.Transform.Position();
            p.y = baseY + Math.Sin(jumpTime * Math.PI) * jumpHeight;
            Okay.Transform.SetPosition(p);
            if (jumpTime >= 1f)
            {
                jumpTime = -1f;
                Okay.Log($"Jump number {Jumps} done");
            }
        }
    }
}
