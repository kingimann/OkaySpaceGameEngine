// The spinning cube's script: the OkayEngine script API only, so the engine's JavaScript scripts can run it too.
// Space turns the other way; A / D or the arrow keys tilt the cube.
export default class Spin {
    speed = 45;
    yaw = 30;
    presses = 0;
    onStart() {
        Okay.log("spinning " + Okay.Objects.name());
    }
    onUpdate(dt) {
        if (Okay.Input.keyPressed("space")) {
            this.speed = -this.speed;
            this.presses++;
        }
        this.yaw += this.speed * dt;
        let tilt = 0;
        if (Okay.Input.keyHeld("d")) tilt += 30;
        if (Okay.Input.keyHeld("a")) tilt -= 30;
        Okay.Transform.setRotation(new Vector3(25, this.yaw, tilt));
    }
}
