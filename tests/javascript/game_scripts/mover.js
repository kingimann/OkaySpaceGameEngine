export default class Mover {
    speed = 2;
    label = "hi";
    started = false;
    onStart() {
        this.started = true;
        Okay.log("start " + Okay.Objects.name());
    }
    onUpdate(dt) {
        Okay.Transform.moveBy(new Vector3(this.speed * dt, 0, 0));
    }
}
