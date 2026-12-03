// okay.js: the OkayEngine script API (docs/scripting/okay_api.md) for game scripts in a web page.
//
// A game script sees one global, `Okay`, with one table per area (`Okay.Time`, `Okay.Objects`, `Okay.Transform`, ...) and
// `Okay.log` / `Okay.warn` / `Okay.error`, in camelCase as the engine's JavaScript scripts spell them
// (`Okay.Transform.moveBy(v)`). The names, the arguments and the refused names of the other engine come from
// `okay_api_data.js`, generated from scripts/okay_api.json (the one description every language uses), so okay.js and the
// engine cannot drift apart. okay.js runs the parts a web page has (time, objects, transforms, input, maths); a call of
// an area that needs the engine (physics, audio, saves...) is an error that says so. Our own code.

import { OKAY_API } from './okay_api_data.js';
import { Vector3 } from './math.js';
import { GameObject } from './scene.js';

/** snake_case to camelCase ("move_by" -> "moveBy"), as the engine's ApiCase::Camel. */
export const camel = s => s.replace(/_([a-z0-9])/g, (_, c) => c.toUpperCase());

/** The hooks a JavaScript script defines, by the engine's event name ("Update" -> "onUpdate"). */
export const HOOKS = Object.freeze(Object.fromEntries(OKAY_API.hooks.map(([event, hook]) => [event, camel(hook)])));

// "Okay.Transform.move_by" in camelCase; an explanation stays as it is (the engine's CasedUse).
function casedUse(use) {
    if (use.startsWith('Okay.') && !use.includes(' ')) { const d = use.lastIndexOf('.'); return use.slice(0, d + 1) + camel(use.slice(d + 1)); }
    if (use.startsWith('on_') && !use.includes(' ')) return camel(use);
    return use;
}
const removedOf = kind => new Map(OKAY_API.removed.filter(r => r[2] === kind).map(r => [r[0], r[1]]));
const REMOVED = { name: removedOf('name'), hook: removedOf('hook'), member: removedOf('member'), attribute: removedOf('attribute') };

/** The other engine's names a script uses, each { line, column, message }, as the engine's FindRemovedApiUses reports
 *  them for JavaScript: names used anywhere (`Debug.Log`, `GetComponent`), members (`other.SetActive`) and hooks defined
 *  with an old name (`Update(dt) {`, `function Start()`). Comments and strings are skipped. */
export function findRemovedNames(src) {
    const toks = [];
    let line = 1, lineStart = 0;
    const n = src.length;
    const idStart = c => /[A-Za-z_$]/.test(c), idChar = c => /[\w$]/.test(c);
    for (let i = 0; i < n;) {
        const ch = src[i];
        if (ch === '\n') { ++line; lineStart = i + 1; ++i; continue; }
        if (/\s/.test(ch)) { ++i; continue; }
        if (ch === '/' && src[i + 1] === '/') { while (i < n && src[i] !== '\n') ++i; continue; }
        if (ch === '/' && src[i + 1] === '*') {
            let e = src.indexOf('*/', i + 2); e = e < 0 ? n : e + 2;
            for (let k = i; k < e; ++k) if (src[k] === '\n') { ++line; lineStart = k + 1; }
            i = e; continue;
        }
        if (ch === '"' || ch === "'" || ch === '`') {
            let k = i + 1;
            while (k < n && src[k] !== ch) {
                if (src[k] === '\\') ++k;
                else if (src[k] === '\n') { ++line; lineStart = k + 1; if (ch !== '`') break; }
                ++k;
            }
            i = k < n ? k + 1 : n;
            toks.push({ text: '"', line, col: 0, kind: 's' });
            continue;
        }
        if (idStart(ch)) {
            const start = i;
            let chain = '';
            for (;;) {
                const s = i;
                while (i < n && idChar(src[i])) ++i;
                chain += src.slice(s, i);
                if (src[i] === '.' && i + 1 < n && idStart(src[i + 1])) { chain += '.'; ++i; continue; }
                break;
            }
            toks.push({ text: chain, line, col: start - lineStart + 1, kind: 'i' });
            continue;
        }
        if (/[0-9]/.test(ch)) { while (i < n && /[\w.]/.test(src[i])) ++i; toks.push({ text: '0', line, col: 0, kind: 'n' }); continue; }
        toks.push({ text: ch, line, col: i - lineStart + 1, kind: 'p' });
        ++i;
    }
    const out = [];
    const say = (t, name, use, col = t.col) =>
        out.push({ line: t.line, column: col, message: `'${name}' is not part of the OkayEngine API; use '${casedUse(use)}'` });
    const afterParens = open => {
        let depth = 0;
        for (let k = open; k < toks.length; ++k) {
            if (toks[k].kind !== 'p') continue;
            if (toks[k].text === '(') ++depth;
            else if (toks[k].text === ')' && --depth === 0) return k + 1;
        }
        return -1;
    };
    for (let k = 0; k < toks.length; ++k) {
        const t = toks[k];
        if (t.kind !== 'i') continue;
        const prev = k > 0 ? toks[k - 1] : null;
        const afterDot = !!prev && prev.kind === 'p' && prev.text === '.';
        if (prev && prev.kind === 'p' && prev.text === '[' && REMOVED.attribute.has(t.text)) { say(t, t.text, REMOVED.attribute.get(t.text)); continue; }
        const last = t.text.slice(t.text.lastIndexOf('.') + 1);
        let defined = !!prev && prev.kind === 'i' && ['function', 'async'].includes(prev.text);
        if (!defined && !afterDot && toks[k + 1] && toks[k + 1].text === '(') {
            const lineStartTok = !prev || prev.line !== t.line || (prev.kind === 'p' && ['}', '{', ';'].includes(prev.text));
            if (lineStartTok) { const a = afterParens(k + 1); if (a >= 0 && toks[a] && toks[a].kind === 'p' && toks[a].text === '{') defined = true; }
        }
        if (defined && REMOVED.hook.has(last)) { say(t, last, REMOVED.hook.get(last)); continue; }
        // a member of another object (other.SetActive): a segment after the first one of a dotted chain
        const segs = t.text.split('.');
        let reported = false;
        for (let s = afterDot ? 0 : 1, col = t.col; s < segs.length; ++s) {
            if (s > 0 || afterDot) col = t.col + segs.slice(0, s).join('.').length + (s > 0 ? 1 : 0);
            if (REMOVED.member.has(segs[s])) { say(t, segs[s], REMOVED.member.get(segs[s]), col); reported = true; break; }
        }
        if (reported || afterDot) continue;
        for (let name = t.text; ;) {   // the longest dotted prefix that is a removed name
            if (REMOVED.name.has(name)) { say(t, name, REMOVED.name.get(name)); break; }
            const d = name.lastIndexOf('.');
            if (d < 0) break;
            name = name.slice(0, d);
        }
    }
    return out;
}

// ---- the calls okay.js can run in a page ----

class ApiError extends Error { constructor(m) { super(m); this.name = 'OkayApiError'; } }

/** The bodies, by "Area.snake_name". `c` is the call's context: { game, self, obj(v), vec(v) }. */
const BODIES = {
    'Okay.log': (c, m) => c.game._say('info', m),
    'Okay.warn': (c, m) => c.game._say('warning', m),
    'Okay.error': (c, m) => c.game._say('error', m),

    'Time.delta': c => c.game.Time.deltaTime,
    'Time.step_delta': c => c.game.Time.fixedDeltaTime,
    'Time.real_delta': c => c.game.Time.unscaledDeltaTime,
    'Time.since_start': c => c.game.Time.sessionTime,
    'Time.frame': c => c.game.Time.sessionFrameCount,
    'Time.scale': c => c.game.Time.timeScale,
    'Time.set_scale': (c, s) => {
        if (!Number.isFinite(s) || s < 0) throw new ApiError('the time scale must be 0 or more');
        c.game.Time.timeScale = s;
    },

    'Objects.self': c => c.self,
    'Objects.find': (c, name) => c.game.scene.Find(String(name)),
    'Objects.find_any': (c, name) => c.game.scene.objects.find(g => !g.destroyed && g._name === String(name)) || null,
    'Objects.find_tagged': (c, tag) => c.game.scene.FindWithTag(String(tag)),
    'Objects.all_tagged': (c, tag) => c.game.scene.objects.filter(g => !g.destroyed && g.tag === String(tag) && g.activeInHierarchy),
    'Objects.nearest_tagged': (c, tag, target) => {
        const from = c.obj(target), p = from.transform.position;
        let best = null, bestD = Infinity;
        for (const g of c.game.scene.objects) {
            if (g === from || g.destroyed || g.tag !== String(tag) || !g.activeInHierarchy) continue;
            const d = g.transform.position.sub(p).magnitude;
            if (d < bestD) { bestD = d; best = g; }
        }
        return best;
    },
    'Objects.create': (c, name, pos) => { const g = c.game.scene.CreateGameObject(String(name)); g.transform.position = c.vec(pos); return g; },
    'Objects.copy': () => { throw new ApiError("copying an object needs the engine's prefab system, which okay.js does not have"); },
    'Objects.remove': (c, target) => c.game.scene.Destroy(c.obj(target)),
    'Objects.exists': (c, target) => target instanceof GameObject ? !target.destroyed
        : (typeof target === 'string' ? !!c.game.scene.Find(target) : false),
    'Objects.set_on': (c, on, target) => { c.obj(target).active = !!on; },
    'Objects.is_on': (c, target) => c.obj(target).activeInHierarchy,
    'Objects.name': (c, target) => c.obj(target).name,
    'Objects.set_name': (c, name, target) => { c.obj(target).name = String(name); },
    'Objects.tag': (c, target) => c.obj(target).tag,
    'Objects.set_tag': (c, tag, target) => { c.obj(target).tag = String(tag); },
    'Objects.has_tag': (c, tag, target) => c.obj(target).tag === String(tag),
    'Objects.layer': (c, target) => c.obj(target).layer,
    'Objects.set_layer': (c, layer, target) => {
        if (!Number.isInteger(layer) || layer < 0 || layer > 31) throw new ApiError('a layer is a whole number from 0 to 31');
        c.obj(target).layer = layer;
    },
    'Objects.has_component': (c, type, target) => !!c.obj(target).GetComponent(String(type)),
    'Objects.component': (c, type, target) => c.obj(target).GetComponent(String(type)),
    'Objects.parent': (c, target) => { const p = c.obj(target).transform.parent; return p ? p.gameObject : null; },
    'Objects.set_parent': (c, parent, target) => {
        c.obj(target).transform.SetParent(parent === null || parent === undefined || parent === '' ? null : c.obj(parent).transform);
    },

    'Transform.position': (c, t) => c.obj(t).transform.position,
    'Transform.set_position': (c, p, t) => { c.obj(t).transform.position = c.vec(p); },
    'Transform.move_by': (c, v, t) => { c.obj(t).transform.Translate(c.vec(v)); },
    'Transform.local_position': (c, t) => c.obj(t).transform.localPosition,
    'Transform.set_local_position': (c, p, t) => { c.obj(t).transform.localPosition = c.vec(p); },
    'Transform.rotation': (c, t) => c.obj(t).transform.eulerAngles,
    'Transform.set_rotation': (c, d, t) => { c.obj(t).transform.eulerAngles = c.vec(d); },
    'Transform.turn_by': (c, d, t) => { c.obj(t).transform.Rotate(c.vec(d)); },
    'Transform.scale': (c, t) => c.obj(t).transform.localScale,
    'Transform.set_scale': (c, s, t) => { c.obj(t).transform.localScale = c.vec(s); },
    'Transform.forward': (c, t) => c.obj(t).transform.forward,
    'Transform.right': (c, t) => c.obj(t).transform.right,
    'Transform.up': (c, t) => c.obj(t).transform.up,
    'Transform.face': (c, p, t) => { c.obj(t).transform.LookAt(c.vec(p)); },
    'Transform.move_toward': (c, p, speed, t) => {
        const tr = c.obj(t).transform, to = c.vec(p), at = tr.position;
        const step = Math.max(0, Number(speed) || 0) * c.game.Time.deltaTime;
        const d = to.sub(at), dist = d.magnitude;
        if (dist <= step || dist < 1e-6) { tr.position = to; return true; }
        tr.position = at.add(d.scale(step / dist));
        return false;
    },
    'Transform.distance_to': (c, other, t) => c.obj(other).transform.position.sub(c.obj(t).transform.position).magnitude,

    'Input.key_held': (c, k) => c.game.input.GetKey(String(k)),
    'Input.key_pressed': (c, k) => c.game.input.GetKeyDown(String(k)),
    'Input.key_released': (c, k) => c.game.input.GetKeyUp(String(k)),
    'Input.action_held': (c, a) => c.game.input.GetButton(String(a)),
    'Input.action_pressed': (c, a) => c.game.input.GetButtonDown(String(a)),
    'Input.action_released': (c, a) => c.game.input.GetButtonUp(String(a)),
    'Input.action_direction': (c, a) => c.game.input.GetActionVector(String(a)),
    'Input.mouse_position': c => c.game.input.mousePosition,
    'Input.mouse_motion': c => c.game.input.mouseDelta,
    'Input.mouse_wheel': c => c.game.input.mouseScrollDelta,
    'Input.mouse_held': (c, b) => c.game.input.GetMouseButton(b),
    'Input.mouse_pressed': (c, b) => c.game.input.GetMouseButtonDown(b),
    'Input.mouse_released': (c, b) => c.game.input.GetMouseButtonUp(b),
    'Input.typing': () => false,

    'Math.random': (c, lo, hi) => lo + Math.random() * (hi - lo),
    'Math.random_whole': (c, lo, hi) => {
        if (hi < lo) throw new ApiError('randomWhole: high is below low');
        return Math.trunc(lo) + Math.floor(Math.random() * (Math.trunc(hi) - Math.trunc(lo) + 1));
    },
    'Math.lerp': (c, a, b, t) => a + (b - a) * t,
    'Math.pi': () => Math.PI,
    'Math.clamp': (c, v, lo, hi) => Math.min(Math.max(v, lo), hi),
};

// A default from the description ("speed:number=1", "target:object=self") as a value; undefined means "the caller's own".
function defaultOf(kind, text) {
    if (kind === 'object') return undefined;
    if (kind === 'number' || kind === 'int') return Number(text);
    if (kind === 'bool') return text === 'true' || text === '1';
    if (kind === 'vector') { const x = text === '0' || text === '' ? [0, 0, 0] : text.split(',').map(Number); return new Vector3(x[0], x[1], x[2]); }
    return text;
}

// The nearest real name, for "did you mean" (edit distance, our own small version).
function nearest(word, names) {
    let best = null, bestD = Infinity;
    for (const n of names) {
        const a = word.toLowerCase(), b = n.toLowerCase();
        const row = Array.from({ length: b.length + 1 }, (_, j) => j);
        for (let i = 1; i <= a.length; ++i) {
            let diag = row[0]; row[0] = i;
            for (let j = 1; j <= b.length; ++j) {
                const up = row[j];
                row[j] = Math.min(row[j] + 1, row[j - 1] + 1, diag + (a[i - 1] === b[j - 1] ? 0 : 1));
                diag = up;
            }
        }
        if (row[b.length] < bestD) { bestD = row[b.length]; best = n; }
    }
    return bestD <= Math.max(2, Math.floor(word.length / 3)) ? best : null;
}

// A read-only table whose unknown names are errors naming the nearest real one.
function strictTable(path, members) {
    const names = Object.keys(members);
    return new Proxy(Object.freeze(members), {
        get(t, k) {
            if (typeof k !== 'string' || k in t) return t[k];
            const near = nearest(k, names);
            throw new ApiError(`'${path}.${k}' is not part of the OkayEngine API` + (near ? `; did you mean '${path}.${near}'?` : ''));
        },
        set(t, k) { throw new ApiError(`the OkayEngine API can't be changed ('${path}.${String(k)}')`); },
        defineProperty(t, k) { throw new ApiError(`the OkayEngine API can't be changed ('${path}.${String(k)}')`); },
    });
}

/** The `Okay` global one script sees: `self` is the script's own object. */
export function makeOkay(game, self) {
    const scene = game.scene;
    const obj = v => {
        if (v === undefined || v === null || v === 'self') return self;
        if (v instanceof GameObject) {
            if (v.destroyed) throw new ApiError("This object was destroyed, so it can't be used any more");
            return v;
        }
        if (typeof v === 'string') {
            const g = scene.objects.find(o => !o.destroyed && o._name === v);
            if (!g) throw new ApiError(`there is no object called '${v}'`);
            return g;
        }
        throw new ApiError('an object is an object reference or an object\'s name');
    };
    const vec = v => {
        if (v instanceof Vector3) return v;
        if (v && typeof v.x === 'number' && typeof v.y === 'number' && typeof v.z === 'number') return new Vector3(v.x, v.y, v.z);
        if (typeof v === 'number') return new Vector3(v, v, v);
        throw new ApiError('a vector is a Vector3 (new Vector3(x, y, z))');
    };
    const ctx = { game, self, obj, vec };
    const areas = {};
    for (const [area, name, args] of OKAY_API.entries) {
        const body = BODIES[area + '.' + name];
        const spec = args.map(a => { const [n, rest = ''] = a.split(':'); const [kind, ...d] = rest.split('='); return { n, kind, opt: d.length > 0, dflt: d.join('=') }; });
        const fn = body
            ? (...given) => {
                const vals = spec.map((p, i) => {
                    if (i < given.length && given[i] !== undefined) return given[i];
                    if (!p.opt) throw new ApiError(`${apiName(area, name)} needs its argument '${p.n}'`);
                    return defaultOf(p.kind, p.dflt);
                });
                if (given.length > spec.length) throw new ApiError(`${apiName(area, name)} takes ${spec.length} argument(s), got ${given.length}`);
                return body(ctx, ...vals);
            }
            : () => { throw new ApiError(`${apiName(area, name)} needs the engine; okay.js does not run it in a web page`); };
        (areas[area] ||= {})[camel(name)] = fn;
    }
    const top = { ...(areas.Okay || {}) };
    for (const a of OKAY_API.areas) if (a !== 'Okay') top[a] = strictTable('Okay.' + a, areas[a] || {});
    return strictTable('Okay', top);
}
const apiName = (area, name) => (area === 'Okay' ? 'Okay.' : 'Okay.' + area + '.') + camel(name);
