export default class P {
    moved = 0;
    dtSeen = 0;
    onUpdate(dt) {
        this.dtSeen = Okay.Time.delta();
        if (Okay.Input.keyHeld("d")) {
            this.moved++;
            Okay.Transform.moveBy(new Vector3(dt, 0, 0));
        }
    }
}
