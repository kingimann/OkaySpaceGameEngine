export default class S {
    onStart() {
        this.noBody = !Okay.Objects.hasComponent("Rigidbody");
        const other = Okay.Objects.find("Other");
        this.otherName = other ? Okay.Objects.name(other) : "none";
        this.same = Okay.Objects.find("Other") === other;
        this.mine = Okay.Objects.name();
        Okay.log("found " + this.otherName);
    }
}
