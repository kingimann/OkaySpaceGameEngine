export default class E {
    n = 0;
    onUpdate(dt) {
        this.n++;
        if (this.n === 2) {
            const missing = undefined;
            missing.field = 1;
        }
    }
}
