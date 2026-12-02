export default { speed: 2, onUpdate(dt) { Okay.Transform.moveBy(new Vector3(this.speed * dt, 0, 0)); } };
