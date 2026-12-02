// okay.js game loop: a Game owns a Scene, a Renderer, an Input, the clock and the log the scripts' `Okay` API reads,
// and runs the frame in the engine's order: input, new scripts (onCreate, onSwitchOn, onStart), onStep at a fixed step
// (1/50 s, at most 5 steps a frame, as the engine's FixedTimestep), onUpdate, onAfterUpdate, then drawing.
// Our own design; frame pacing from the browser's requestAnimationFrame (HTML Living Standard).

import { Scene, GameObject } from './scene.js';
import { Renderer } from './renderer.js';
import { Input } from './input.js';
import { ScriptComponent } from './script.js';

/** Frame timing (what Okay.Time reads). */
export class Time {
    constructor() {
        this.deltaTime = 0;            // seconds this frame, scaled (the fixed step inside FixedUpdate)
        this.unscaledDeltaTime = 0;
        this.fixedDeltaTime = 1 / 50;
        this.timeScale = 1;
        this.sessionTime = 0;          // scaled seconds since the game started
        this.sessionUnscaledTime = 0;
        this.sessionFrameCount = 0;
        this.fps = 0;
        this.paused = false;
    }
    get unscaledTime() { return this.sessionUnscaledTime; }
}

export class Game {
    /** canvas: where to draw (none for a game without pictures, as in the Node tests). renderer: Renderer options.
     *  maxDelta: a longer frame (a stall, a hidden tab) counts as this long. */
    constructor({ canvas = null, scene = new Scene(), renderer = {}, input = {}, maxSteps = 5, maxDelta = 0.25 } = {}) {
        this.scene = scene;
        this.canvas = canvas;
        this.renderer = canvas ? new Renderer(canvas, renderer) : null;
        this.input = new Input(canvas, input);
        this.Time = new Time();
        this.maxSteps = maxSteps;
        this.maxDelta = maxDelta;
        this.log = [];          // every Okay.log / warn / error line, newest last (for tests and an on-page console)
        this.onLog = null;      // optional (level, text) => void
        this._acc = 0;
        this._running = false;
        this._last = 0;
        this._raf = 0;
        this._fpsFrames = 0; this._fpsTime = 0;
    }

    /** Write a line to the game's log (and the browser console): what Okay.log / warn / error do. */
    _say(level, message) {
        const text = String(message);
        this.log.push({ level, text });
        if (this.log.length > 1000) this.log.shift();
        if (this.onLog) this.onLog(level, text);
        (level === 'error' ? console.error : level === 'warning' ? console.warn : console.log)(text);
    }

    /** Put a script on an object (script text, a class or an object). Returns the ScriptComponent. */
    AddScript(go, source, options) { return go.AddComponent(new ScriptComponent(source, options)); }

    /** Run one frame of `dt` seconds (what start() does each animation frame; tests call it directly). */
    step(dt) {
        dt = Number.isFinite(dt) && dt > 0 ? Math.min(dt, this.maxDelta > 0 ? this.maxDelta : dt) : 0;
        const T = this.Time;
        this.input.BeginFrame();
        const scripts = this.scene.FindComponents(ScriptComponent);
        // new scripts are loaded at once; onCreate, onSwitchOn and onStart run together the first frame the script can run
        // (enabled, on an active object), as the engine's ScriptComponent::Start and JavaScriptVM::CallStart do
        for (const s of scripts) if (!s.instance && !s._failed && !s.Load(this)) s._failed = true;
        const live = [];
        for (const s of this.scene.FindComponents(ScriptComponent)) {
            if (!s.instance || !s.gameObject || s.gameObject.destroyed) continue;
            const on = s.enabled && s.gameObject.activeInHierarchy;
            if (!s._started) {
                if (!on) continue;
                s._started = true; s._enabledSeen = true;
                s.Call('onCreate'); s.Call('onSwitchOn'); s.Call('onStart');
            } else if (on !== s._enabledSeen) {
                s._enabledSeen = on; s.Call(on ? 'onSwitchOn' : 'onSwitchOff');
            }
            if (on) live.push(s);
        }
        const alive = s => s.gameObject && !s.gameObject.destroyed && s.enabled;
        T.unscaledDeltaTime = dt;
        const scaled = T.paused ? 0 : dt * T.timeScale;
        // fixed steps
        this._acc += scaled;
        let steps = 0;
        while (this._acc >= T.fixedDeltaTime && steps < this.maxSteps) {
            this._acc -= T.fixedDeltaTime;
            ++steps;
            T.deltaTime = T.fixedDeltaTime;
            for (const s of live) if (alive(s)) s.Call('onStep', T.fixedDeltaTime);
        }
        if (steps === this.maxSteps && this._acc >= T.fixedDeltaTime) this._acc %= T.fixedDeltaTime;   // drop what can't be caught up
        T.deltaTime = scaled;
        if (!T.paused) {
            for (const s of live) if (alive(s)) s.Call('onUpdate', scaled);
            for (const s of live) if (alive(s)) s.Call('onAfterUpdate', scaled);
        }
        T.sessionTime += scaled;
        T.sessionUnscaledTime += dt;
        T.sessionFrameCount++;
        this._fpsFrames++; this._fpsTime += dt;
        if (this._fpsTime >= 0.5) { T.fps = this._fpsFrames / this._fpsTime; this._fpsFrames = 0; this._fpsTime = 0; }
        if (this.renderer) this.renderer.render(this.scene);
    }

    /** Run every animation frame until stop(). */
    start() {
        if (this._running) return this;
        this._running = true;
        this._last = 0;
        const frame = now => {
            if (!this._running) return;
            const dt = this._last ? (now - this._last) / 1000 : 0;
            this._last = now;
            this.step(dt);
            this._raf = requestAnimationFrame(frame);
        };
        this._raf = requestAnimationFrame(frame);
        return this;
    }
    stop() { this._running = false; if (this._raf) cancelAnimationFrame(this._raf); this._raf = 0; return this; }
    get running() { return this._running; }
}
