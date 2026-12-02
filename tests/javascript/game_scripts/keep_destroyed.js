export default {
    onStart() { this.keep = Okay.Objects.find("Victim"); },
    onUpdate(dt) { if (this.keep) { const n = Okay.Objects.name(this.keep); } },
};
