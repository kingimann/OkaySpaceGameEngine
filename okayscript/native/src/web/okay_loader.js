// OkayScript's WebAssembly loader (the wasm32 target, docs/design/okayscript_wasm.md). `okayscript build --target wasm32`
// writes this file beside the program's .wasm. It starts the module and answers its system calls: the standard library
// talks to the operating system with Linux x86-64 system call numbers (okayscript/native/src/Target.cpp, the one table),
// and this file does in the browser the ones a browser can do. Every other call answers -38 (ENOSYS, "not done here"),
// which the standard library reports as an IoError.
// Our own code, written from the WebAssembly JavaScript Interface specification (WebAssembly.instantiate, Memory.grow,
// BigInt for i64), the Linux man pages of the calls below (write(2), writev(2), mmap(2), clock_gettime(2),
// nanosleep(2), exit_group(2), getrandom(2)), the W3C High Resolution Time specification (performance.now, timeOrigin)
// and the W3C Web Cryptography API (crypto.getRandomValues).
//
// Use from a page (an ES module):
//   import { runOkayScript } from "./prog.js";
//   const code = await runOkayScript("prog.wasm", { stdout: (t) => ..., stderr: (t) => ... });
// or load it and call exported functions (`export "C"` functions of the program, design note in okayscript_wasm.md):
//   const prog = await loadOkayScript("prog.wasm", { imports: { Name: (a, b) => ... } });
//   prog.exports.Add(2, 3);

const ENOSYS = -38n;
const ENOMEM = -12n;
const EAGAIN = -11n;
const EBADF = -9n;
const PAGE = 65536;

// What a program's exit (exit_group, or a panic's exit code 70) throws to leave the module's code.
export class OkayExit extends Error {
  constructor(code) {
    super("exit " + code);
    this.code = code;
  }
}

// The module's JavaScript boundary from its okay.js section (OkayCodegen wasm/module.cpp): for each export and import
// the kinds of its parameters and result ('s' a string_view, crossing as an address and a length; 'S' a struct, by its
// address, then the structs' names in order), and the structs' C layouts from its okay.structs section: for each, its
// size and fields (name, kind, offset, count: 0 for one value, else the items of an array).
function readBoundary(module) {
  const out = { exports: {}, imports: {}, structs: {} };
  for (const section of WebAssembly.Module.customSections(module, "okay.js")) {
    for (const line of new TextDecoder().decode(section).split("\n")) {
      const [side, name, params, result, ...structs] = line.split(" ");
      if (!name) continue;
      (side === "export" ? out.exports : out.imports)[name] = { params: params === "-" ? "" : params, result, structs };
    }
  }
  for (const section of WebAssembly.Module.customSections(module, "okay.structs")) {
    for (const line of new TextDecoder().decode(section).split("\n")) {
      const [word, name, size, ...fields] = line.split(" ");
      if (word !== "struct") continue;
      out.structs[name] = {
        size: Number(size),
        fields: fields.map((f) => {
          const [field, kind, offset, count] = f.split(":");
          return { field, kind, offset: Number(offset), count: Number(count) };
        }),
      };
    }
  }
  return out;
}

// A struct at the boundary in C's layout (little-endian, as wasm memory is) read into a plain JavaScript object, and
// an object written into one (a missing field is 0). Kinds as in SLICES, plus z (bool), p (a pointer: its address) and
// S<name> (a struct inside). An array field is a JavaScript array.
const FIELD = {
  b: [1, "Int8"], B: [1, "Uint8"], h: [2, "Int16"], H: [2, "Uint16"], w: [4, "Int32"], W: [4, "Uint32"],
  l: [8, "BigInt64"], L: [8, "BigUint64"], F: [4, "Float32"], D: [8, "Float64"], z: [1, "Uint8"], p: [8, "BigUint64"],
};
function structCodec(structs) {
  const size = (kind) => (kind[0] === "S" ? structs[kind.slice(1)].size : FIELD[kind][0]);
  function readOne(v, kind, at) {
    if (kind[0] === "S") return read(v, kind.slice(1), at);
    const x = v["get" + FIELD[kind][1]](at, true);
    if (kind === "z") return x !== 0;
    if (kind === "p") return Number(x & 0xffffffffn);
    return x;
  }
  function writeOne(v, kind, at, x) {
    if (kind[0] === "S") return write(v, kind.slice(1), at, x || {});
    if (kind === "z") x = x ? 1 : 0;
    if (kind === "l" || kind === "L" || kind === "p") x = BigInt(x ?? 0);
    v["set" + FIELD[kind][1]](at, x ?? 0, true);
  }
  function read(v, name, at) {
    const obj = {};
    for (const f of structs[name].fields) {
      const base = at + f.offset;
      if (f.count === 0) obj[f.field] = readOne(v, f.kind, base);
      else obj[f.field] = Array.from({ length: f.count }, (_, k) => readOne(v, f.kind, base + k * size(f.kind)));
    }
    return obj;
  }
  function write(v, name, at, obj) {
    for (const f of structs[name].fields) {
      const base = at + f.offset;
      const x = obj[f.field];
      if (f.count === 0) writeOne(v, f.kind, base, x);
      else for (let k = 0; k < f.count; k++) writeOne(v, f.kind, base + k * size(f.kind), x ? x[k] : undefined);
    }
  }
  return { read, write };
}

// A slice of numbers at the boundary (Driver.cpp WasmKind): its letter's typed array. Its length is in elements.
const SLICES = { b: Int8Array, B: Uint8Array, h: Int16Array, H: Uint16Array, w: Int32Array, W: Uint32Array,
                 l: BigInt64Array, L: BigUint64Array, F: Float32Array, D: Float64Array };
// parameters that need the loader: an address and a length, or a struct's address
const copies = (params) => /[sbBhHwWlLFDS]/.test(params);

// What okay.web's Run throws to leave main and keep the program running for its handlers.
export class OkayRunning extends Error {
  constructor() {
    super("running");
  }
}

// The functions okay.web (okayscript/okay/web.okay) imports: the page's elements, events, timers, storage and console.
// Text comes in as an address and a length (UTF-8); text going back is held here until the program takes it
// (okay_web_take) after learning its length. Elements are small numbers standing for the page's objects (0: none).
// From the WHATWG DOM and HTML Living Standards. `m` gives memory access and calls the program's handlers.
function webImports(m) {
  const objects = [null];  // number -> the page's object
  let pending = new Uint8Array(0);
  const encoder = new TextEncoder();
  const keep = (obj) => {
    if (!obj) return 0;
    objects.push(obj);
    return objects.length - 1;
  };
  const el = (id) => objects[id] || null;
  const give = (text) => {  // text for the program: its length now, its bytes at okay_web_take
    if (text === null || text === undefined) return -1n;
    pending = encoder.encode(String(text));
    return BigInt(pending.length);
  };
  const str = (at, length) => m.readString(at, length);
  const take = (at) => { m.bytesAt(at, pending.length).set(pending); pending = new Uint8Array(0); };
  // okay.http's requests through fetch (okay_web_fetch and okay_web_fetch_wait below): the answer as a Promise that
  // does not fail (a failure is status 0 with the browser's message as the reason)
  let waited = null;  // the answer okay_web_fetch_wait got last
  const answerNow = () => {  // the answer a handler runs for, else the waited one
    const ev = m.currentEvent();
    return ev && ev.okayAnswer ? ev : waited;
  };
  function sendRequest(request, ms) {
    const v = new DataView(m.bytesAt(request, 64).slice().buffer);
    const [ma, mn, ua, un, ha, hn, ba, bn] = [0, 1, 2, 3, 4, 5, 6, 7].map((i) => v.getBigUint64(8 * i, true));
    const method = str(ma, mn);
    const headers = new Headers();
    let answer;
    try {
      for (const line of str(ha, hn).split("\n")) {
        const colon = line.indexOf(":");
        if (colon > 0) headers.append(line.slice(0, colon), line.slice(colon + 1).trim());
      }
      const body = bn > 0 ? m.bytesAt(ba, bn).slice() : undefined;
      const url = typeof location !== "undefined" ? new URL(str(ua, un), location.href) : str(ua, un);
      const init = { method, headers, body };
      if (ms >= 0n && typeof AbortSignal !== "undefined" && AbortSignal.timeout) init.signal = AbortSignal.timeout(Number(ms));
      answer = fetch(url, init);
    } catch (err) {
      answer = Promise.reject(err);
    }
    return answer.then(async (r) => {
      const fields = [];
      r.headers.forEach((value, name) => fields.push(name + ": " + value));
      return { okayAnswer: true, status: r.status, reason: r.statusText, headers: fields.join("\n"),
               body: new Uint8Array(await r.arrayBuffer()) };
    }).catch((err) => ({ okayAnswer: true, status: 0, reason: String((err && err.message) || err), headers: "",
                         body: new Uint8Array(0),
                         timedOut: !!err && (err.name === "TimeoutError" || err.name === "AbortError") }));
  }
  let found = [];  // okay_web_find_all's elements, until okay_web_found has taken them
  // okay.web's OnNavigate: the handlers that run when the address changes with no page load (Go, popstate, a click on
  // a[data-okay-link]); the page's listeners are added with the first handler.
  const navigateHandlers = [];
  const navigated = (ev) => { for (const [code, env] of navigateHandlers) m.callHandler(code, env, ev); };
  const push = (url) => {  // history.pushState, for an address of the page's origin (other origins throw)
    try {
      if (url.origin === location.origin && url.href !== location.href) history.pushState(null, "", url.href);
    } catch (err) { /* refused: the handlers still run */ }
  };
  // a click on a link marked data-okay-link, of the page's origin, with the main button and no keys held, and opening
  // in this page (HTML: "follow the hyperlink"): pushed instead of loaded
  const linkClicked = (ev) => {
    if (ev.defaultPrevented || ev.button !== 0 || ev.ctrlKey || ev.shiftKey || ev.altKey || ev.metaKey) return;
    const a = ev.target && ev.target.closest ? ev.target.closest("a[data-okay-link]") : null;
    if (!a || !a.hasAttribute("href") || a.hasAttribute("download")) return;
    if (a.target && a.target.toLowerCase() !== "_self") return;
    const url = new URL(a.href, location.href);
    if (url.origin !== location.origin) return;
    ev.preventDefault();
    push(url);
    navigated(ev);
  };
  // what okay.web's own modules' functions (below webImports) share with these: the page's objects and the answer
  // waiting for okay_web_take
  const kit = { keep, el, str, give, giveBytes: (bytes) => { pending = bytes; return BigInt(bytes.length); }, m };
  return {
    ...webSocketImports(kit),
    ...indexedDbImports(kit),
    ...canvasImports(kit),
    okay_web_body: () => keep(document.body),
    okay_web_find: (at, n) => keep(document.querySelector(str(at, n))),
    okay_web_find_all: (at, n) => { found = Array.from(document.querySelectorAll(str(at, n))); return found.length; },
    okay_web_found: (i) => keep(found[i]),
    okay_web_by_id: (at, n) => keep(document.getElementById(str(at, n))),
    okay_web_make: (at, n) => keep(document.createElement(str(at, n))),
    okay_web_append: (parent, child) => { if (el(parent) && el(child)) el(parent).appendChild(el(child)); },
    okay_web_insert_before: (parent, child, before) => {
      const p = el(parent), c = el(child), b = el(before);
      if (!p || !c) return;
      try {
        p.insertBefore(c, b && b.parentNode === p ? b : null);
      } catch (err) { /* refused by the DOM (an element put inside itself): nothing changes */ }
    },
    okay_web_append_text: (id, at, n) => { if (el(id)) el(id).appendChild(document.createTextNode(str(at, n))); },
    okay_web_remove: (id) => { if (el(id)) el(id).remove(); },
    okay_web_release: (id) => { if (id > 0 && id < objects.length) objects[id] = null; },
    okay_web_set_text: (id, at, n) => { if (el(id)) el(id).textContent = str(at, n); },
    okay_web_text: (id) => give(el(id) ? el(id).textContent : null),
    okay_web_set_attribute: (id, a, an, b, bn) => { if (el(id)) el(id).setAttribute(str(a, an), str(b, bn)); },
    okay_web_attribute: (id, at, n) => give(el(id) ? el(id).getAttribute(str(at, n)) : null),
    okay_web_remove_attribute: (id, at, n) => { if (el(id)) el(id).removeAttribute(str(at, n)); },
    okay_web_set_style: (id, a, an, b, bn) => { if (el(id)) el(id).style.setProperty(str(a, an), str(b, bn)); },
    okay_web_class: (id, at, n, change) => {
      const e = el(id);
      if (!e) return 0;
      const name = str(at, n);
      if (change > 0) e.classList.add(name);
      else if (change < 0) e.classList.remove(name);
      return e.classList.contains(name) ? 1 : 0;
    },
    okay_web_value: (id) => give(el(id) && "value" in el(id) ? el(id).value : null),
    okay_web_set_value: (id, at, n) => { if (el(id) && "value" in el(id)) el(id).value = str(at, n); },
    okay_web_focus: (id) => { if (el(id)) el(id).focus(); },
    okay_web_on: (id, at, n, code, env) => {
      if (el(id)) el(id).addEventListener(str(at, n), (event) => m.callHandler(code, env, event));
    },
    okay_web_after: (ms, code, env) => { setTimeout(() => m.callHandler(code, env), ms); },
    okay_web_each_frame: (code, env) => {
      const frame = () => {
        if (m.callHandler(code, env)) requestAnimationFrame(frame);
      };
      requestAnimationFrame(frame);
    },
    okay_web_title: () => give(document.title),
    okay_web_set_title: (at, n) => { document.title = str(at, n); },
    okay_web_store: (a, an, b, bn) => {
      try {
        localStorage.setItem(str(a, an), str(b, bn));
        return 1;
      } catch (err) {
        return 0;  // full, or storage turned off
      }
    },
    okay_web_stored: (at, n) => {
      try {
        return give(localStorage.getItem(str(at, n)));
      } catch (err) {
        return -1n;
      }
    },
    okay_web_forget: (at, n) => { try { localStorage.removeItem(str(at, n)); } catch (err) { /* turned off */ } },
    okay_web_log: (at, n) => { console.log(str(at, n)); },
    okay_web_now: () => performance.now(),
    okay_web_take: take,
    okay_web_answer_take: take,  // okay.web.fetch's own name for it (a C name is declared once)
    okay_web_run: () => { throw new OkayRunning(); },
    okay_web_path: () => give(location.pathname),
    okay_web_go: (at, n) => {
      let url = null;
      try { url = new URL(str(at, n), location.href); } catch (err) { /* not an address: only the handlers run */ }
      if (url) push(url);
      navigated(null);
    },
    okay_web_on_navigate: (code, env) => {
      if (navigateHandlers.length === 0) {
        window.addEventListener("popstate", navigated);
        document.addEventListener("click", linkClicked);
      }
      navigateHandlers.push([code, env]);
    },
    // okay.web.fetch: a request sent with fetch(); the handler runs when the answer (or the failure) is in, with the
    // answer as its "event", read by okay_web_answer_status and okay_web_answer_part (0 the reason, 1 the header fields
    // as "name: value" lines, 2 the body's bytes). Status 0: no answer (the network failed, or the browser refused it).
    // The loader's one fetch path (WHATWG Fetch Standard), for both of okay.http's forms: okay.web.fetch's Send (the
    // handler runs when the answer, or the failure, is in, with the answer as its "event") and okay.http's Send in a
    // page (okay_web_fetch_wait: main waits, then reads the answer). The request is eight words: the address and length
    // of the method, the URL, the header lines ("name: value") and the body. The answer is read by
    // okay_web_answer_status and okay_web_answer_part (0 the reason, 1 the header fields as "name: value" lines, 2 the
    // body's bytes). Status 0: no answer (the network failed, or the browser refused it; the reason says why).
    okay_web_fetch: (request, code, env) => {
      sendRequest(request, -1n).then((a) => m.callHandler(code, env, a));
    },
    // -38 when the host has sockets (Deno: okay.http talks HTTP/1.1 itself), has no fetch or main cannot wait; -110
    // after `ms` milliseconds (less than 0: no limit); else the status, the answer kept for the readers
    okay_web_fetch_wait: m.waiter((request, ms) => {
      if (!m.canFetch()) return -38;
      return sendRequest(request, ms).then((a) => {
        waited = a;
        return a.timedOut ? -110 : a.status;
      });
    }, 0),
    okay_web_answer_status: () => (answerNow() ? answerNow().status : -1),
    okay_web_answer_part: (part) => {
      const a = answerNow();
      if (!a) return -1n;
      if (part === 2) {
        pending = a.body;
        return BigInt(pending.length);
      }
      return give(part === 0 ? a.reason : a.headers);
    },
    okay_web_event_target: () => keep(m.currentEvent() ? m.currentEvent().target : null),
    okay_web_event_key: () => give(m.currentEvent() && typeof m.currentEvent().key === "string" ? m.currentEvent().key : ""),
    okay_web_prevent_default: () => {
      const ev = m.currentEvent();
      if (ev && typeof ev.preventDefault === "function") ev.preventDefault();
    },
  };
}

// okay.web.websocket (okayscript/okay/web/websocket.okay): the page's WebSocket objects. A socket's handlers get the
// message as their event: { okaySocket, kind (1 Text, 2 Binary, 8 Close), code, data (bytes) }, read by
// okay_web_socket_message, _message_code and _message_data. The last one is the Close: the server's code and reason, or
// 1006 when the connection failed or ended without one (the close event's code). From the WHATWG WebSockets Living
// Standard and the URL standard.
function webSocketImports({ keep, el, str, give, giveBytes, m }) {
  const encoder = new TextEncoder();
  const message = () => { const e = m.currentEvent(); return e && e.okaySocket ? e : null; };
  return {
    okay_web_socket_open: (at, n, pat, pn) => {
      try {
        const url = new URL(str(at, n), location.href);
        if (url.protocol === "http:") url.protocol = "ws:";
        else if (url.protocol === "https:") url.protocol = "wss:";
        if ((url.protocol !== "ws:" && url.protocol !== "wss:") || url.hash !== "") return 0;
        const protocol = Number(pn) > 0 ? str(pat, pn) : undefined;
        const ws = protocol === undefined ? new WebSocket(url.href) : new WebSocket(url.href, protocol);
        ws.binaryType = "arraybuffer";
        ws.okayHandlers = [[], []];  // open, message
        const each = (kind, ev) => { for (const [code, env] of ws.okayHandlers[kind]) m.callHandler(code, env, ev); };
        ws.addEventListener("open", () => each(0, { okaySocket: true, kind: 0, code: 0, data: new Uint8Array(0) }));
        ws.addEventListener("message", (ev) => {
          const text = typeof ev.data === "string";
          each(1, { okaySocket: true, kind: text ? 1 : 2, code: 0,
                    data: text ? encoder.encode(ev.data) : new Uint8Array(ev.data) });
        });
        ws.addEventListener("close", (ev) => {
          each(1, { okaySocket: true, kind: 8, code: ev.code, data: encoder.encode(ev.reason || "") });
        });
        return keep(ws);
      } catch (err) {
        return 0;  // an address the WebSocket constructor refuses (SyntaxError)
      }
    },
    okay_web_socket_on: (id, kind, code, env) => { if (el(id)) el(id).okayHandlers[kind].push([code, env]); },
    okay_web_socket_send: (id, kind, at, n) => {
      const ws = el(id);
      if (!ws || ws.readyState !== 1) return 0;
      ws.send(kind === 1 ? str(at, n) : m.bytesAt(at, n).slice());
      return 1;
    },
    okay_web_socket_close: (id, code, at, n) => {
      try {
        if (el(id)) el(id).close(code, str(at, n));
        return 0;
      } catch (err) {
        return -1;
      }
    },
    okay_web_socket_state: (id) => (el(id) ? el(id).readyState : 3),
    okay_web_socket_buffered: (id) => (el(id) ? el(id).bufferedAmount : 0),
    okay_web_socket_protocol: (id) => give(el(id) ? el(id).protocol : ""),
    okay_web_socket_message: () => (message() ? message().kind : -1),
    okay_web_socket_message_code: () => (message() ? message().code : 0),
    okay_web_socket_message_data: () => (message() ? giveBytes(message().data) : -1n),
  };
}

// okay.web.indexeddb (okayscript/okay/web/indexeddb.okay): IndexedDB as a key/value store. One open connection per
// database name, kept; a store that is not there yet is made by opening the database again one version up (its
// upgradeneeded event). Each call is one transaction; the handler gets { okayStore, status (0 failed, 1 done, 2 found),
// value (bytes), error, keys } as its event. From the W3C Indexed Database API 3.0.
function indexedDbImports({ str, give, giveBytes, m }) {
  const open = new Map();  // database name -> Promise of its IDBDatabase
  const request = (q) => new Promise((done, fail) => {
    q.onsuccess = () => done(q.result);
    q.onerror = () => fail(q.error);
  });
  const connect = (name, version, store) => {
    const q = version === undefined ? indexedDB.open(name) : indexedDB.open(name, version);
    q.onupgradeneeded = () => { if (store && !q.result.objectStoreNames.contains(store)) q.result.createObjectStore(store); };
    q.onblocked = () => { /* another page holds an older version open: it is asked to close (versionchange) */ };
    return request(q).then((db) => {
      db.onversionchange = () => { db.close(); open.delete(name); };
      return db;
    });
  };
  const database = (name, store) => {
    if (!open.has(name)) open.set(name, connect(name, undefined, store));  // a new database gets the store at once
    return open.get(name).then((db) => {
      if (db.objectStoreNames.contains(store)) return db;
      db.close();
      const again = connect(name, db.version + 1, store);
      open.set(name, again);
      return again;
    }).catch((err) => { open.delete(name); throw err; });
  };
  const answer = () => { const e = m.currentEvent(); return e && e.okayStore ? e : null; };
  const bytesOf = (v) => {
    if (v instanceof Uint8Array) return v;
    if (v instanceof ArrayBuffer) return new Uint8Array(v);
    if (typeof v === "string") return new TextEncoder().encode(v);
    throw new Error("a value that is not text or bytes");
  };
  return {
    okay_web_idb: (op, names, code, env) => {
      const v = new DataView(m.bytesAt(names, 64).slice().buffer);
      const w = [0, 1, 2, 3, 4, 5, 6, 7].map((i) => v.getBigUint64(8 * i, true));
      const name = str(w[0], w[1]), store = str(w[2], w[3]), key = str(w[4], w[5]);
      const value = op === 1 ? m.bytesAt(w[6], w[7]).slice() : null;  // copied now: memory may change before it is kept
      database(name, store).then((db) => {
        const t = db.transaction(store, op === 2 || op === 4 ? "readonly" : "readwrite");
        const s = t.objectStore(store);
        const q = op === 1 ? s.put(value, key) : op === 2 ? s.get(key) : op === 3 ? s.delete(key) :
          op === 4 ? s.getAllKeys() : s.clear();
        const finished = new Promise((done, fail) => {
          t.oncomplete = () => done();
          t.onerror = () => fail(t.error);
          t.onabort = () => fail(t.error || new Error("the transaction was aborted"));
        });
        return Promise.all([request(q), finished]).then(([result]) => {
          if (op === 2) {
            return result === undefined ? { status: 1 } : { status: 2, value: bytesOf(result) };
          }
          return { status: 1, keys: op === 4 ? result.map(String) : [] };
        });
      }).catch((err) => ({ status: 0, error: String((err && (err.message || err.name)) || err) }))
        .then((a) => m.callHandler(code, env, { okayStore: true, value: new Uint8Array(0), error: "", keys: [], ...a }));
    },
    okay_web_idb_status: () => (answer() ? answer().status : 0),
    okay_web_idb_keys: () => (answer() ? answer().keys.length : 0),
    okay_web_idb_part: (part) => {
      const a = answer();
      if (!a) return -1n;
      if (part === 0) return giveBytes(a.value);
      if (part === 1) return give(a.error);
      return give(a.keys[part - 2]);
    },
  };
}

// okay.web.canvas (okayscript/okay/web/canvas.okay): a <canvas> element's 2D context, kept as one of the page's objects.
// okay_web_draw does the numeric operations by number (canvas.okay's Op calls), okay_web_draw_text the ones with text.
// From the WHATWG HTML Living Standard 4.12.5 (CanvasRenderingContext2D).
function canvasImports({ keep, el, str, giveBytes, m }) {
  const draw = [
    null,
    (c) => c.canvas.width, (c) => c.canvas.height,
    (c, w, h) => { c.canvas.width = w; c.canvas.height = h; },
    (c, w) => { c.lineWidth = w; }, (c, a) => { c.globalAlpha = a; },
    (c) => c.save(), (c) => c.restore(),
    (c, x, y) => c.translate(x, y), (c, a) => c.rotate(a), (c, x, y) => c.scale(x, y), (c) => c.resetTransform(),
    (c, x, y, w, h) => c.fillRect(x, y, w, h), (c, x, y, w, h) => c.strokeRect(x, y, w, h),
    (c, x, y, w, h) => c.clearRect(x, y, w, h),
    (c) => c.beginPath(), (c, x, y) => c.moveTo(x, y), (c, x, y) => c.lineTo(x, y),
    (c, cx, cy, x, y) => c.quadraticCurveTo(cx, cy, x, y),
    (c, a, b, d, e, x, y) => c.bezierCurveTo(a, b, d, e, x, y),
    (c, x, y, r, s, e) => c.arc(x, y, r, s, e, false), (c, x, y, r, s, e) => c.arc(x, y, r, s, e, true),
    (c, x, y, w, h) => c.rect(x, y, w, h), (c) => c.closePath(), (c) => c.fill(), (c) => c.stroke(),
  ];
  const text = [
    null,
    (c, t) => { c.fillStyle = t; }, (c, t) => { c.strokeStyle = t; }, (c, t) => { c.font = t; },
    (c, t) => { c.textAlign = t; }, (c, t) => { c.textBaseline = t; },
    (c, t, x, y) => c.fillText(t, x, y), (c, t, x, y) => c.strokeText(t, x, y), (c, t) => c.measureText(t).width,
  ];
  const ctx = (id) => { const c = el(id); return c instanceof CanvasRenderingContext2D ? c : null; };
  return {
    okay_web_canvas_of: (id) => {
      const e = el(id);
      return e instanceof HTMLCanvasElement ? keep(e.getContext("2d")) : 0;
    },
    okay_web_draw: (id, op, numbers) => {
      const v = new DataView(m.bytesAt(numbers, 48).slice().buffer);
      const [a, b, c, d, e, f] = [0, 1, 2, 3, 4, 5].map((i) => v.getFloat64(8 * i, true));
      const x = ctx(id);
      const r = x && draw[op] ? draw[op](x, a, b, c, d, e, f) : 0;
      return typeof r === "number" ? r : 0;
    },
    okay_web_draw_text: (id, op, at, n, x, y) => {
      const c = ctx(id);
      const r = c && text[op] ? text[op](c, str(at, n), x, y) : 0;
      return typeof r === "number" ? r : 0;
    },
    okay_web_draw_image: (id, image, x, y, w, h) => {
      const c = ctx(id), i = el(image);
      if (!c || !i) return 0;
      if (i instanceof HTMLImageElement && !(i.complete && i.naturalWidth > 0)) return 0;
      try {
        if (w < 0) c.drawImage(i, x, y);
        else c.drawImage(i, x, y, w, h);
        return 1;
      } catch (err) {
        return 0;  // not an image, canvas or video
      }
    },
    okay_web_pixels: (id, x, y, w, h) => {
      const c = ctx(id);
      try {
        return c ? giveBytes(new Uint8Array(c.getImageData(x, y, w, h).data.buffer)) : -1n;
      } catch (err) {
        return giveBytes(new Uint8Array(0));  // a size of 0, or a canvas tainted by another origin's image
      }
    },
    okay_web_put_pixels: (id, at, n, place) => {
      const v = new DataView(m.bytesAt(place, 32).slice().buffer);
      const [x, y, w, h] = [0, 1, 2, 3].map((i) => v.getFloat64(8 * i, true));
      const c = ctx(id);
      if (!c || w <= 0 || h <= 0 || Number(n) !== w * h * 4) return 0;
      const data = new Uint8ClampedArray(w * h * 4);
      data.set(m.bytesAt(at, n));
      c.putImageData(new ImageData(data, w, h), x, y);
      return 1;
    },
  };
}

// A panic's stack (okay/core.okay calls the import okay_wasm_trace on wasm32): the WebAssembly frames of the
// JavaScript engine's stack where it was called, by the module's own function names (its name section), outermost last,
// as "  at <function>" lines like a native program's trace (without lines and columns: only the failed check's own
// position has those). V8 writes a frame as "    at <name> (wasm://wasm/<id>:wasm-function[<n>]:<offset>)".
function panicTrace() {
  const out = [];
  let afterMoved = false;
  for (const line of String(new Error().stack || "").split("\n")) {
    if (!line.includes("wasm-function")) continue;
    // a loop OkayCodegen moved into a function of its own ("main$loop1", wasm/module.cpp) is its function's frame
    const name = line.trim().replace(/^at /, "").replace(/ \(wasm:.*$/, "").replace(/\$loop\d+$/, "");
    if (name.startsWith("okay.core.") || name.startsWith("wasm://") || name === "okay_wasm_trace" || name === "_start" ||
        name === "__okay_thread_entry") continue;  // the panic's own machinery and the start code
    const moved = /\$loop\d+ \(wasm:/.test(line.trim());
    if (afterMoved && out[out.length - 1] === "  at " + name + "\n") {  // the function the moved loop came from
      afterMoved = moved;
      continue;
    }
    afterMoved = moved;
    out.push("  at " + name + "\n");
    if (out.length === 20) break;
  }
  return out.join("");
}

// ---- TCP sockets, for a host that has them (Deno: Supabase Edge Functions, docs/design/okayscript_wasm.md 7a).
// `provider` is shaped like Deno's own API (the Deno manual's Deno.connect and Deno.listen): connect({ hostname, port })
// gives a Promise of a connection, listen({ hostname, port }) a listener; a connection has read(bytes) (a Promise of the
// count, null at the end), write(bytes) (a Promise of the count), closeWrite(), close(), localAddr and remoteAddr
// ({ hostname, port }); a listener has accept() (a Promise of a connection), close() and addr. Under Deno the loader
// uses Deno itself; a test gives its own. The module's socket calls (Linux x86-64 numbers, okay/net/linux.okay) are
// answered on a table of sockets: writes are queued and sent in order (like the kernel's send buffer), reads come from
// what arrived, and a call that has to wait gives a Promise (later), which suspends main where JSPI exists (makeSyscall).
// From the Linux man pages socket(2), connect(2), accept4(2), sendto(2), recvfrom(2), ppoll(2), fcntl(2), getsockopt(2),
// shutdown(2), and ip(7) for the address layout. Our own code.
const EINPROGRESS = -115n;
const ERRNO = { ConnectionRefused: -111n, TimedOut: -110n, ConnectionReset: -104n, ConnectionAborted: -103n,
                BrokenPipe: -32n, AddrInUse: -98n, AddrNotAvailable: -99n, NotConnected: -107n, PermissionDenied: -13n,
                NotFound: -113n };  // NotFound: no route to the host (EHOSTUNREACH)

function makeSockets(provider, m) {
  const sockets = new Map();  // fd -> socket
  let nextFd = 1000;  // far from standard input, output and error
  const errnoOf = (err) => ERRNO[err && err.name] || ERRNO[err && err.code] || -104n;
  const get = (fd) => sockets.get(Number(fd));

  // a socket address (struct sockaddr_in, or sockaddr_in6 when the family is 10) -> { hostname, port }
  function readAddress(at) {
    const v = m.view();
    const family = v.getUint16(m.addr(at), true);
    const port = v.getUint16(m.addr(at) + 2, false);
    if (family === 2) return { hostname: Array.from(m.bytesAt(Number(at) + 4, 4)).join("."), port };
    const words = [];
    for (let i = 0; i < 8; i++) words.push(v.getUint16(m.addr(at) + 8 + 2 * i, false).toString(16));
    return { hostname: words.join(":"), port };
  }
  // { hostname, port } -> the socket address bytes at `at` (room in *lengthAt, a 32-bit number, which gets the size)
  function writeAddress(where, at, lengthAt) {
    if (!at || !where) return;
    const v = m.view();
    const room = v.getUint32(m.addr(lengthAt), true);
    const bytes = new Uint8Array(16);
    const out = new DataView(bytes.buffer);
    out.setUint16(0, 2, true);
    out.setUint16(2, where.port || 0, false);
    const parts = String(where.hostname || "0.0.0.0").split(".").map(Number);
    if (parts.length === 4) bytes.set(parts, 4);
    m.bytesAt(at, Math.min(room, 16)).set(bytes.subarray(0, Math.min(room, 16)));
    v.setUint32(m.addr(lengthAt), 16, true);
  }

  function open(family, nonblock) {
    const fd = nextFd++;
    sockets.set(fd, { fd, family, nonblock, conn: null, listener: null, connecting: null, bindTo: null, error: 0n,
                      input: new Uint8Array(0), ended: false, reading: null, writing: Promise.resolve(),
                      waiting: [], accepting: null });
    return BigInt(fd);
  }
  function take(s, at, n) {  // received bytes into memory
    const count = Math.min(n, s.input.length);
    m.bytesAt(at, count).set(s.input.subarray(0, count));
    s.input = s.input.slice(count);
    return BigInt(count);
  }
  function fill(s) {  // a Promise that settles when more input came, the other end closed or the read failed
    if (!s.reading) {
      const buffer = new Uint8Array(65536);
      s.reading = s.conn.read(buffer).then((n) => {
        if (n === null) s.ended = true;
        else {
          const joined = new Uint8Array(s.input.length + n);
          joined.set(s.input);
          joined.set(buffer.subarray(0, n), s.input.length);
          s.input = joined;
        }
      }, (err) => { s.error = errnoOf(err); s.ended = true; }).finally(() => { s.reading = null; });
    }
    return s.reading;
  }
  function acceptNext(s) {  // a Promise that settles when a connection waits on listener s
    if (!s.accepting) {
      s.accepting = s.listener.accept().then((c) => { s.waiting.push(c); },
                                             (err) => { s.error = errnoOf(err); }).finally(() => { s.accepting = null; });
    }
    return s.accepting;
  }
  const readable = (s) => s.input.length > 0 || s.ended || s.error !== 0n || s.waiting.length > 0;
  const writable = (s) => (s.conn !== null && !s.connecting) || s.error !== 0n;
  function received(s, at, n) {
    if (s.input.length > 0) return take(s, at, n);
    if (s.error !== 0n) { const e = s.error; s.error = 0n; return e; }
    return 0n;  // the end
  }

  // ppoll's pollfd entries (int fd; short events; short revents): how many are ready, their revents written
  function pollReady(at, count) {
    const v = m.view();
    let ready = 0;
    for (let i = 0; i < count; i++) {
      const entry = m.addr(at) + 8 * i;
      const s = get(v.getInt32(entry, true));
      const events = v.getInt16(entry + 4, true);
      let revents = 0;
      if (s) {
        if ((events & 1) && readable(s)) revents |= 1;  // POLLIN
        if ((events & 4) && writable(s)) revents |= 4;  // POLLOUT
        if (s.error !== 0n) revents |= 8;  // POLLERR
      }
      v.setInt16(entry + 6, revents, true);
      if (revents) ready++;
    }
    return ready;
  }
  function pollWaits(at, count) {  // what ppoll waits for: the Promises that settle when one of its sockets may be ready
    const v = m.view();
    const waits = [];
    for (let i = 0; i < count; i++) {
      const entry = m.addr(at) + 8 * i;
      const s = get(v.getInt32(entry, true));
      if (!s) continue;
      const events = v.getInt16(entry + 4, true);
      if (s.connecting) waits.push(s.connecting);
      else if ((events & 1) && s.listener) waits.push(acceptNext(s));
      else if ((events & 1) && s.conn) waits.push(fill(s));
    }
    return waits;
  }
  function accepted(s, at, lengthAt) {
    const c = s.waiting.shift();
    const fd = open(s.family, false);
    get(fd).conn = c;
    writeAddress(c.remoteAddr, at, lengthAt);
    return fd;
  }

  return {
    // okay.tls on wasm32 (okay_tls_start_wait): socket `fd` made a TLS client connection to `hostname` by the host
    // (provider.startTls, Deno.startTls's shape: the connection and { hostname }, a Promise of the TLS connection, the
    // certificate verified by the host), once the queued writes are sent and no read is waiting. 0, -95 (EOPNOTSUPP)
    // when the provider has no TLS, -71 (EPROTO) when the handshake or the certificate failed.
    async startTls(fd, hostname) {
      const s = get(fd);
      if (!s || !s.conn) return -107n;
      if (typeof provider.startTls !== "function") return -95n;
      await s.writing;
      if (s.reading) await s.reading;
      try {
        s.conn = await provider.startTls(s.conn, { hostname });
      } catch (err) {
        return -71n;
      }
      return 0n;
    },
    // the call answered now: its result, or undefined when it is not a socket call
    now(n, a, b, c, d, e, f) {
      const s = get(a);
      switch (Number(n)) {
        case 41:  // socket(family, type | flags, protocol): streams (TCP) only
          if ((Number(b) & 15) !== 1) return -93n;  // EPROTONOSUPPORT: no UDP here
          return open(Number(a), (b & 2048n) !== 0n);
        case 49:  // bind: kept for listen
          if (!s) return undefined;
          s.bindTo = readAddress(b);
          return 0n;
        case 50:  // listen
          if (!s) return undefined;
          try {
            s.listener = provider.listen({ hostname: s.bindTo ? s.bindTo.hostname : "0.0.0.0", port: s.bindTo ? s.bindTo.port : 0 });
          } catch (err) {
            return errnoOf(err);
          }
          return 0n;
        case 42:  // connect: a non-blocking socket starts it and says EINPROGRESS (later waits for it otherwise)
          if (!s) return undefined;
          if (s.conn) return -106n;  // EISCONN
          if (!s.connecting) {
            const where = readAddress(b);  // now: memory may move before the Promise runs
            s.connecting = Promise.resolve().then(() => provider.connect(where)).then(
              (conn) => { s.conn = conn; }, (err) => { s.error = errnoOf(err); }).finally(() => { s.connecting = null; });
          }
          return s.nonblock ? EINPROGRESS : -11n;
        case 288:  // accept4
          if (!s) return undefined;
          if (!s.listener) return -22n;  // EINVAL
          if (s.waiting.length > 0) return accepted(s, b, c);
          acceptNext(s);
          return -11n;
        case 44: {  // sendto: queued in order; a failure is said by the next call
          if (!s) return undefined;
          if (!s.conn) return s.error !== 0n ? s.error : -107n;  // ENOTCONN
          if (s.error !== 0n) { const err = s.error; s.error = 0n; return err; }
          const bytes = m.bytesAt(b, c).slice();
          const conn = s.conn;
          s.writing = s.writing.then(async () => {
            for (let done = 0; done < bytes.length;) done += await conn.write(bytes.subarray(done));
          }).catch((err) => { s.error = errnoOf(err); });
          return BigInt(bytes.length);
        }
        case 45:  // recvfrom
          if (!s) return undefined;
          if (!s.conn) return s.error !== 0n ? s.error : -107n;
          if (readable(s)) return received(s, b, Number(c));
          fill(s);
          return -11n;  // EAGAIN: later waits when the socket blocks and main can wait
        case 271: {  // ppoll(fds, count, timeout, mask, size)
          const ready = pollReady(a, Number(b));
          if (ready > 0 || pollWaits(a, Number(b)).length === 0) return BigInt(ready);
          return 0n;  // nothing yet (later waits for it when main can wait)
        }
        case 72:  // fcntl: F_GETFL 3, F_SETFL 4 (O_NONBLOCK 2048)
          if (!s) return undefined;
          if (b === 3n) return s.nonblock ? 2050n : 2n;
          if (b === 4n) s.nonblock = (c & 2048n) !== 0n;
          return 0n;
        case 54:  // setsockopt: TCP_NODELAY and the like; the host decides
          return s ? 0n : undefined;
        case 55: {  // getsockopt: SO_ERROR (level 1, option 4)
          if (!s) return undefined;
          const v = m.view();
          const err = b === 1n && c === 4n ? -Number(s.error) : 0;
          if (b === 1n && c === 4n) s.error = 0n;
          v.setInt32(m.addr(d), err, true);
          v.setUint32(m.addr(e), 4, true);
          return 0n;
        }
        case 51:  // getsockname
        case 52:  // getpeername
          if (!s) return undefined;
          if (s.listener) writeAddress(s.listener.addr, b, c);
          else if (s.conn) writeAddress(Number(n) === 51 ? s.conn.localAddr : s.conn.remoteAddr, b, c);
          else return -107n;
          return 0n;
        case 48:  // shutdown: writing (1) or both (2) ends this side once the queued writes are sent
          if (!s) return undefined;
          if (s.conn && b !== 0n) {
            const conn = s.conn;
            s.writing = s.writing.then(() => conn.closeWrite && conn.closeWrite()).catch(() => {});
          }
          return 0n;
        case 3:  // close
          if (!s) return undefined;
          sockets.delete(s.fd);
          if (s.listener) s.listener.close();
          if (s.conn) {
            const conn = s.conn;
            s.writing.then(() => conn.close()).catch(() => {});
          }
          return 0n;
        default:
          return undefined;
      }
    },
    // the same call when main can wait: a Promise of its result, or null when `now` answers it
    later(n, a, b, c, d, e, f) {
      const s = get(a);
      switch (Number(n)) {
        case 42:  // connect on a blocking socket: its outcome
          if (!s || s.nonblock || s.conn) return null;
          this.now(n, a, b, c, d, e, f);
          return s.connecting.then(() => {
            if (s.error !== 0n) { const err = s.error; s.error = 0n; return err; }
            return 0n;
          });
        case 288:  // accept4 on a blocking listener
          if (!s || s.nonblock || !s.listener || s.waiting.length > 0) return null;
          return (async () => {
            while (s.waiting.length === 0 && s.error === 0n) await acceptNext(s);
            if (s.waiting.length === 0) { const err = s.error; s.error = 0n; return err; }
            return accepted(s, b, c);
          })();
        case 45:  // recvfrom on a blocking socket with nothing yet (MSG_DONTWAIT, 64, never waits)
          if (!s || s.nonblock || (d & 64n) !== 0n || !s.conn || readable(s)) return null;
          return (async () => {
            while (!readable(s)) await fill(s);
            return received(s, b, Number(c));
          })();
        case 44:  // sendto: queued, never waits
          return null;
        case 271: {  // ppoll: wait for one of its sockets, or the timeout (none: as long as it takes)
          if (pollReady(a, Number(b)) > 0) return null;
          const waits = pollWaits(a, Number(b));
          if (waits.length === 0) return null;
          if (c !== 0n) {
            const v = m.view();
            const ms = Number(v.getBigInt64(m.addr(c), true)) * 1000 + Number(v.getBigInt64(m.addr(c) + 8, true)) / 1e6;
            waits.push(new Promise((done) => setTimeout(done, ms)));
          }
          return Promise.race(waits).then(() => BigInt(pollReady(a, Number(b))));
        }
        default:
          return null;
      }
    },
  };
}

// The system calls (Linux x86-64 numbers) a module makes through env.syscall, done for a browser. `host` says where:
// memory() the module's memory, write(fd, bytes), stdin(n), mapMemory(bytes) -> address or ENOMEM, futex(op, word
// index, value, timeout ms or -1) for FUTEX_WAIT (op 0) and FUTEX_WAKE (1), sleepMs(ms), exit(code) for exit_group,
// threadExit(code) for a thread's exit. One copy for the page and the thread workers.
// Unix time in milliseconds when performance.now() was 0: the High Resolution Time specification's timeOrigin, or,
// where the host has none (Supabase's Edge Runtime 1.79.1), Date.now() less performance.now() at load. Taken once, so
// the wall clock and the monotonic clock move together.
const wallOrigin = Number.isFinite(performance.timeOrigin) ? performance.timeOrigin : Date.now() - performance.now();

function makeSyscall(host) {
  const view = () => new DataView(host.memory().buffer);
  const addr = (at) => (typeof at === "bigint" ? Number(at) : at >>> 0);
  const bytesAt = (at, length) => new Uint8Array(host.memory().buffer, addr(at), Number(length));
  function write(fd, at, length) {
    if (fd !== 1n && fd !== 2n) return EBADF;
    host.write(Number(fd), bytesAt(at, length).slice());
    return length;
  }
  function nowNs(clock) {
    // CLOCK_REALTIME (0): Unix time; the others: a clock that does not go back (the page's own time origin)
    const ms = clock === 0n ? wallOrigin + performance.now() : performance.now();
    return BigInt(Math.floor(ms * 1e6));
  }
  const timespecMs = (at) => {
    const v = view();
    return Number(v.getBigInt64(addr(at), true)) * 1000 + Number(v.getBigInt64(addr(at) + 8, true)) / 1e6;
  };
  const net = host.net ? makeSockets(host.net, { view, addr, bytesAt }) : null;
  function syscall(n, a, b, c, d, e, f) {
    if (net) {
      const answer = net.now(n, a, b, c, d, e, f);
      if (answer !== undefined) return answer;
    }
    switch (Number(n)) {
      case 0:  // read: standard input only, and only when the page gives one
        if (a === 0n && host.stdin) {
          const chunk = host.stdin(Number(c));
          if (chunk && typeof chunk.then === "function") return EAGAIN;  // a Promise, and this call cannot wait
          if (!chunk || chunk.length === 0) return 0n;
          bytesAt(b, chunk.length).set(chunk);
          return BigInt(chunk.length);
        }
        return a === 0n ? 0n : EBADF;
      case 1:  // write
        return write(a, b, c);
      case 20: {  // writev(fd, iov, count): 16-byte entries (base, length)
        let total = 0n;
        const v = view();
        for (let i = 0n; i < c; i++) {
          const at = addr(b) + Number(i) * 16;
          const r = write(a, v.getBigUint64(at, true), v.getBigUint64(at + 8, true));
          if (r < 0n) return r;
          total += r;
        }
        return total;
      }
      case 3:  // close
        return 0n;
      case 39:  // getpid
        return 1n;
      case 60:  // exit: this thread
        return host.threadExit(Number(BigInt.asIntN(32, a)));
      case 231:  // exit_group: the program
        return host.exit(Number(BigInt.asIntN(32, a)));
      case 9:  // mmap(addr, length, prot, flags, fd, offset): anonymous memory only, from the memory's end
        if ((d & 0x20n) === 0n) return ENOSYS;
        return host.mapMemory(Number(b));
      case 11:  // munmap: the pages stay (wasm memory does not shrink)
      case 10:  // mprotect: wasm memory has no page protection
      case 24:  // sched_yield
        return 0n;
      case 202:  // futex(word, op, value, timeout): FUTEX_WAIT (0) and FUTEX_WAKE (1), private or not
        return host.futex(Number(b & 127n), addr(a) >>> 2, Number(BigInt.asIntN(32, c)), d === 0n ? -1 : timespecMs(d));
      case 228: {  // clock_gettime(clock, ts)
        const ns = nowNs(a);
        const v = view();
        v.setBigInt64(addr(b), ns / 1000000000n, true);
        v.setBigInt64(addr(b) + 8, ns % 1000000000n, true);
        return 0n;
      }
      case 35:  // nanosleep(request, remaining)
        host.sleepMs(timespecMs(a));
        return 0n;
      case 318: {  // getrandom(buffer, length, flags): the platform's secure random source (Web Crypto's
        // getRandomValues, at most 65536 bytes a call; a memory that is shared is filled through a copy)
        const length = Math.min(Number(b), 65536);
        const random = crypto.getRandomValues(new Uint8Array(length));
        bytesAt(a, length).set(random);
        return BigInt(length);
      }
      case 79: {  // getcwd(buffer, size): "/"
        if (b < 2n) return -34n;  // ERANGE
        bytesAt(a, 2).set([47, 0]);
        return 2n;
      }
      case 204: {  // sched_getaffinity(pid, size, mask): the CPUs the browser says it has (one without threads)
        if (b < 8n) return -22n;
        const cpus = Math.min(64, host.cpus || 1);
        view().setBigUint64(addr(c), cpus >= 64 ? 0xFFFFFFFFFFFFFFFFn : (1n << BigInt(cpus)) - 1n, true);
        return 8n;
      }
      default:
        return ENOSYS;
    }
  }
  // The calls that can wait (OkayCodegen sends them to env.syscall_wait): when the page can suspend the module
  // (JSPI, below), a sleep or a read of standard input gives a Promise and the page goes on meanwhile; null when the
  // call has nothing to wait for and the plain call answers it.
  syscall.startTls = (fd, hostname) => (net ? net.startTls(Number(fd), hostname) : Promise.resolve(-95n));
  syscall.later = function later(n, a, b, c, d, e, f) {
    if (net) {
      const waiting = net.later(n, a, b, c, d, e, f);
      if (waiting) return waiting;
    }
    switch (Number(n)) {
      case 35: {  // nanosleep: a timer instead of a busy wait
        const ms = timespecMs(a);
        return new Promise((done) => setTimeout(() => done(0n), ms));
      }
      case 0: {  // read of standard input, when options.stdin answers with a Promise
        if (a !== 0n || !host.stdin) return null;
        return Promise.resolve(host.stdin(Number(c))).then((chunk) => store(b, chunk));
      }
      default:
        return null;
    }
  };
  function store(at, chunk) {
    if (!chunk || chunk.length === 0) return 0n;
    bytesAt(at, chunk.length).set(chunk);
    return BigInt(chunk.length);
  }
  return syscall;
}

// JSPI (the WebAssembly JavaScript Promise Integration proposal: WebAssembly.Suspending and WebAssembly.promising):
// whether this browser can suspend a module while a Promise settles.
const canSuspend = typeof WebAssembly.Suspending === "function" && typeof WebAssembly.promising === "function";

function lineWriter(write) {
  // Bytes to text as UTF-8, a line at a time (a character split over two writes is kept until its end comes).
  const decoder = new TextDecoder("utf-8");
  let pending = "";
  return {
    bytes(view) {
      pending += decoder.decode(view, { stream: true });
      let nl;
      while ((nl = pending.indexOf("\n")) >= 0) {
        write(pending.slice(0, nl + 1));
        pending = pending.slice(nl + 1);
      }
    },
    flush() {
      pending += decoder.decode();
      if (pending.length > 0) write(pending);
      pending = "";
    },
  };
}

async function compileSource(source) {
  if (source instanceof WebAssembly.Module) return source;
  if (source instanceof ArrayBuffer || ArrayBuffer.isView(source)) return WebAssembly.compile(source);
  const response = source instanceof Response ? source : await fetch(source);
  if (!response.ok) throw new Error("can't load " + response.url + ": " + response.status);
  return WebAssembly.compile(await response.arrayBuffer());
}

// Loads the module and returns { exports, memory, run(), ... } without running main. Options: stdout and stderr
// (functions given each line of text), output (fd, bytes) for every write as it comes, args (the program's arguments,
// [0] its name; default ["okayscript"]), env (an object of environment variables; default none), stdin (n: bytes, for
// reads of standard input), imports (JavaScript functions for the program's `extern "C"` declarations), onExit (code:
// called when a handler of a program still running after okay.web's Run ends it).
export async function loadOkayScript(source, options = {}) {
  const stdout = lineWriter(options.stdout || ((t) => console.log(t.replace(/\n$/, ""))));
  const stderr = lineWriter(options.stderr || ((t) => console.error(t.replace(/\n$/, ""))));
  const module = await compileSource(source);
  // A module built for threads (its code can start one) runs here on one thread: its shared memory is made here, and
  // starting a thread fails (EAGAIN, as clone(2) says when it cannot), which the program sees as an error. A program
  // that does start threads runs in workers: runOkayScript (runThreads below).
  let memory = usesThreads(module) ? sharedMemory(module) : null;
  let heapNext = 0;  // where the next mmap starts: the end of memory when the module starts

  const view = () => new DataView(memory.buffer);
  // an address from the module: a BigInt (64-bit) or a number (32-bit, read as unsigned)
  const addr = (at) => (typeof at === "bigint" ? Number(at) : at >>> 0);
  const bytesAt = (at, length) => new Uint8Array(memory.buffer, addr(at), Number(length));

  // `bytes` of new zeroed memory at the end of linear memory (grown as needed), or ENOMEM. Freed memory is never handed
  // out again (munmap keeps it: wasm memory does not shrink).
  function mapMemory(bytes) {
    if (heapNext === 0) heapNext = memory.buffer.byteLength;
    const end = heapNext + Math.ceil(bytes / 16) * 16;
    if (end > memory.buffer.byteLength) {
      const pages = Math.ceil((end - memory.buffer.byteLength) / PAGE);
      try {
        memory.grow(pages);
      } catch (err) {
        return ENOMEM;
      }
    }
    const at = heapNext;
    heapNext = end;
    return BigInt(at);
  }

  // argv and the environment as the Linux start code gives them to main (System V ABI 3.4.1): the argument pointers,
  // 0, the environment's "NAME=value" pointers, 0; each text 0-ended UTF-8. Returns [argc, argv].
  function processArgs() {
    const args = options.args || [options.programName || "okayscript"];
    const env = Object.entries(options.env || {}).map(([k, v]) => k + "=" + v);
    const encoder = new TextEncoder();
    const texts = args.concat(env).map((t) => encoder.encode(t + "\0"));
    const words = args.length + 1 + env.length + 1;
    let size = words * 8;
    for (const t of texts) size += t.length;
    const base = Number(mapMemory(size));
    const v = view();
    let at = base + words * 8;
    let w = 0;
    texts.forEach((t, i) => {
      if (i === args.length) w++;  // the 0 after argv
      bytesAt(at, t.length).set(t);
      v.setBigUint64(base + 8 * w++, BigInt(at), true);
      at += t.length;
    });
    return [BigInt(args.length), BigInt(base)];
  }

  // the host's sockets and name lookup: options.net, shaped like Deno's API, else Deno's own when the loader runs under
  // Deno (a browser has neither)
  const net = options.net || (typeof Deno !== "undefined" && typeof Deno.connect === "function" ? Deno : null);
  const syscall = makeSyscall({
    memory: () => memory,
    write(fd, data) {
      // options.output(fd, bytes): every write as it comes, both streams in their real order (the tests use it)
      if (options.output) options.output(fd, data);
      else (fd === 1 ? stdout : stderr).bytes(data);
    },
    stdin: options.stdin,
    net,  // sockets (makeSockets)
    mapMemory,
    futex: (op) => (op === 0 ? EAGAIN : 0n),  // one thread: a wake finds nobody, a wait would never end
    sleepMs(ms) {  // a page cannot block, so the time passes in a wait loop
      const until = performance.now() + ms;
      while (performance.now() < until) { /* wait */ }
    },
    exit(code) {
      throw new OkayExit(code);
    },
    threadExit(code) {
      throw new OkayExit(code);
    },
  });

  // the program's handlers (okay.web): a function value is two words, its code (a table index) and its captures; a
  // `() => void` takes the captures as its one integer argument, and every call through the table has the module's
  // one type for such calls (its .length arguments, 64-bit), so the rest are 0. False once the program has ended.
  let ended = null;
  let event = null;  // the event a handler of okay.web's On is running for
  function callHandler(code, env, ev = null) {
    if (ended !== null) return false;
    const outer = event;
    const outerSuspendable = suspendable;
    event = ev;
    setSuspendable(false);
    const fn = instance.exports.__okay_table.get(Number(code));
    const args = new Array(fn.length).fill(0n);
    if (args.length > 0) args[0] = BigInt(env);
    try {
      fn(...args);
      return true;
    } catch (err) {
      if (err instanceof OkayExit) {
        ended = err.code;
        if (options.onExit) options.onExit(err.code);
        return false;
      }
      throw err;
    } finally {
      event = outer;
      setSuspendable(outerSuspendable);
      stdout.flush();
      stderr.flush();
    }
  }
  // env.syscall_wait: with JSPI, a call that waits suspends main (only main: a handler or an export runs to its end)
  let suspendable = false;
  // the module's own copy (its __okay_can_wait global, OkayCodegen wasm/module.cpp): its calls that can wait are guarded
  // by it, since a suspending import called outside WebAssembly.promising traps
  const setSuspendable = (on) => {
    suspendable = on;
    const flag = instance && instance.exports.__okay_can_wait;
    if (flag) flag.value = on ? 1 : 0;
  };
  // okay.net's name lookup on wasm32 (okay/net.okay LookupWeb): the provider's resolveDns (Deno.resolveDns: A and AAAA
  // records) while main waits, the addresses as text one a line (IPv4 first), taken by okay_net_lookup_take; -38
  // (ENOSYS) without a provider that looks names up or when main cannot wait.
  let found = new Uint8Array(0);
  const lookup = (at, length) => {
    if (!suspendable || !net || typeof net.resolveDns !== "function") return -38n;
    const name = new TextDecoder("utf-8").decode(bytesAt(at, length).slice());
    const ask = (kind) => Promise.resolve().then(() => net.resolveDns(name, kind)).catch(() => []);
    return Promise.all([ask("A"), ask("AAAA")]).then(([v4, v6]) => {
      found = new TextEncoder().encode(v4.concat(v6).join("\n"));
      return BigInt(found.length);
    });
  };
  // okay.crypto on wasm32 (okay/crypto.okay, Web; the import okay_crypto_wait): the host's Web Crypto (W3C Web Cryptography API: digest, importKey,
  // sign, deriveBits) while main waits. `op` is the kind (1 SHA-1, 2 SHA-256, 3 SHA-512 of a; 4 and 5 HMAC-SHA-256 and
  // -512 with key a of b; 6 PBKDF2-HMAC-SHA-256 of password a and salt b) + 16 * the result's size + 16384 * the
  // iterations. Web Crypto refuses an empty HMAC or PBKDF2 key; HMAC pads a key with zeros to its block (RFC 2104), so a
  // block of zeros stands for it and gives the same result. 0 when the result is at `out`; -38 when there is no Web
  // Crypto or main cannot wait; -1 when it refused.
  const cryptoCall = (op, a, an, b, bn, out) => {
    const subtle = typeof crypto !== "undefined" ? crypto.subtle : undefined;
    if (!suspendable || !subtle) return -38;
    const n = BigInt(op);
    const kind = Number(n & 15n);
    const size = Number((n >> 4n) & 1023n) || 1024;
    const iterations = Number(n >> 14n);
    const first = bytesAt(a, an).slice();
    const second = bytesAt(b, bn).slice();
    const hash = kind === 1 ? "SHA-1" : kind === 3 || kind === 5 ? "SHA-512" : "SHA-256";
    const keyOf = (key) => (key.length > 0 ? key : new Uint8Array(hash === "SHA-512" ? 128 : 64));
    let work;
    if (kind <= 3) work = subtle.digest(hash, first);
    else if (kind <= 5) {
      work = subtle.importKey("raw", keyOf(first), { name: "HMAC", hash }, false, ["sign"])
        .then((key) => subtle.sign("HMAC", key, second));
    } else if (kind === 6) {
      work = subtle.importKey("raw", keyOf(first), "PBKDF2", false, ["deriveBits"])
        .then((key) => subtle.deriveBits({ name: "PBKDF2", hash: "SHA-256", salt: second, iterations }, key, size * 8));
    } else return -1;
    return work.then((result) => {
      bytesAt(out, size).set(new Uint8Array(result).subarray(0, size));
      return 0;
    }, () => -1);
  };
  // Waiting without JSPI (`okayscript build --no-jspi`, docs/design/okayscript_wasm.md 4b): the module exports
  // __okay_async_state (0 running, 1 unwinding, 2 rewinding). A call that waits starts its Promise, says "unwinding"
  // and gives a zero; the module saves its functions' values as it returns to here (`drive`), which awaits the Promise,
  // says "rewinding" and calls in again; the functions go back to where they were, and the call that waited now gives
  // the Promise's result. Without that export, the waiting calls suspend through JSPI where the host has it.
  const unwinds = WebAssembly.Module.exports(module).some((e) => e.name === "__okay_async_state");
  const asyncState = () => instance.exports.__okay_async_state.value;
  const setAsyncState = (v) => { instance.exports.__okay_async_state.value = v; };
  let waitingFor = null;  // the Promise the module stopped for
  let waitedResult;       // its result, for the call when the module goes on
  const UNWIND_BUFFER = 1 << 20;  // bytes for the saved values of the functions that stopped
  let unwindBuffer = 0;
  function waitImport(start, zero) {  // `start` gives a result now, or a Promise
    return (...args) => {
      if (asyncState() === 2) {  // going on: the result of the wait this call started
        setAsyncState(0);
        const r = waitedResult;
        waitedResult = undefined;
        return r;
      }
      const r = start(...args);
      if (!r || typeof r.then !== "function") return r;
      waitingFor = r;
      const v = new DataView(memory.buffer);
      v.setUint32(992, unwindBuffer, true);  // the module's frames from the start of the buffer (kUnwindCur)
      v.setUint32(996, unwindBuffer + UNWIND_BUFFER, true);  // kUnwindEnd
      setAsyncState(1);
      return zero;
    };
  }
  // `call` run until it ends, through every stop to wait: its result, as a Promise
  async function drive(call) {
    let result = call();
    while (asyncState() === 1) {
      setAsyncState(0);
      const wait = waitingFor;
      waitingFor = null;
      try {
        waitedResult = await wait;
      } catch (err) {
        waitedResult = -5n;  // EIO; the loader's own Promises do not fail, so this is a host's error
      }
      setAsyncState(2);
      result = call();
    }
    return result;
  }
  // the imports that wait: with JSPI suspending, without it (unwinds) driven as above, else answered at once
  const waiter = (start, zero) => (unwinds ? waitImport(start, zero) : canSuspend ? new WebAssembly.Suspending(start) : start);
  const syscallWait = (n, a, b, c, d, e, f) => {
    const later = suspendable ? syscall.later(n, a, b, c, d, e, f) : null;
    return later || syscall(n, a, b, c, d, e, f);
  };
  const tlsStart = (fd, at, length) => {
    if (!suspendable) return -38n;
    return syscall.startTls(fd, new TextDecoder("utf-8").decode(bytesAt(at, length).slice()));
  };
  const env = {
    syscall,
    ...(memory ? { memory, thread_start: () => -11n } : {}),
    syscall_wait: unwinds || canSuspend ? waiter(syscallWait, 0n) : syscall,
    okay_net_lookup_wait: waiter(lookup, 0n),
    okay_crypto_wait: waiter(cryptoCall, 0),
    // okay.tls's StartClient on wasm32 (okay/tls.okay): the host's TLS on the loader's socket (makeSockets.startTls)
    okay_tls_start_wait: waiter(tlsStart, 0n),
    okay_wasm_trace: () => {
      const text = new TextEncoder().encode(panicTrace());
      if (options.output) options.output(2, text);
      else stderr.bytes(text);
    },
    okay_net_lookup_take: (at) => {
      bytesAt(at, found.length).set(found);
      found = new Uint8Array(0);
    },
    ...webImports({
      readString: (at, length) => new TextDecoder("utf-8").decode(bytesAt(at, length).slice()),
      bytesAt,
      callHandler,
      currentEvent: () => event,
      waiter,  // for okay_web_fetch_wait
      canFetch: () => suspendable && !net && typeof fetch === "function",
    }),
  };
  // JavaScript functions the program declares with `extern "C"` (by their names); a string_view parameter comes in as
  // an address and a length (the okay.js section says which), given to the function as a JavaScript string
  const boundary = readBoundary(module);
  const decode = (at, length) => (Number(length) === 0 ? "" : new TextDecoder("utf-8").decode(bytesAt(at, length).slice()));
  const structs = structCodec(boundary.structs);
  for (const [name, fn] of Object.entries(options.imports || {})) {
    const kinds = boundary.imports[name];
    if (!kinds || (!copies(kinds.params) && kinds.result !== "S")) {
      env[name] = fn;
      continue;
    }
    env[name] = (...raw) => {
      const args = [];
      let s = 0;  // the next struct name
      // a struct result: the function's object is written where the hidden first address says, which goes back
      const into = kinds.result === "S" ? { at: addr(raw[0]), name: kinds.structs[s++] } : null;
      for (let i = 0, r = into ? 1 : 0; i < kinds.params.length; i++) {
        const k = kinds.params[i];
        if (k === "S") {  // a struct: a plain object read from the program's copy
          args.push(structs.read(view(), kinds.structs[s++], addr(raw[r++])));
        } else if (k === "s") {
          args.push(decode(raw[r], raw[r + 1]));
          r += 2;
        } else if (SLICES[k]) {
          // a slice: a typed array over the program's memory for the call (what the function writes, the program sees),
          // or a copy when its address does not suit the element size
          const T = SLICES[k];
          const at = addr(raw[r]), n = Number(raw[r + 1]);
          args.push(at % T.BYTES_PER_ELEMENT === 0 ? new T(memory.buffer, at, n) : new T(memory.buffer.slice(at, at + n * T.BYTES_PER_ELEMENT)));
          r += 2;
        } else {
          args.push(raw[r++]);
        }
      }
      if (!into) return fn(...args);
      structs.write(view(), into.name, into.at, fn(...args) || {});
      return into.at;
    };
  }
  for (const imp of WebAssembly.Module.imports(module)) {
    if (imp.module === "env" && !(imp.name in env)) {
      env[imp.name] = () => {
        throw new Error("the program needs the JavaScript function " + imp.name + " (give it in options.imports)");
      };
    }
  }
  // the imports that can suspend main (JSPI; OkayCodegen names them "..._wait"): a module that has one runs main through
  // WebAssembly.promising
  const waits = WebAssembly.Module.imports(module).some((i) => i.module === "env" && i.name.endsWith("_wait"));
  let instance = null;
  instance = await WebAssembly.instantiate(module, { env });
  if (!memory) memory = instance.exports.memory;
  if (unwinds) unwindBuffer = Number(mapMemory(UNWIND_BUFFER));
  if (waits && !unwinds && !canSuspend) {
    console.warn("okayscript: this host has no JSPI (WebAssembly.Suspending), so the program's calls that wait (sleep, " +
                 "sockets, TLS, crypto, name lookup) cannot wait here: build it with `okayscript build --target wasm32 --no-jspi`");
  }

  function guard(fn) {
    // a call that ends the program (exit or panic) becomes an OkayExit for the caller to see
    return (...args) => {
      const outer = suspendable;
      setSuspendable(false);
      try {
        return fn(...args);
      } finally {
        setSuspendable(outer);
        stdout.flush();
        stderr.flush();
      }
    };
  }

  // An exported function for JavaScript: a string argument is copied into the program's heap for the call (UTF-8) and
  // freed after it; a string_view result (an address and a length) is read into a JavaScript string. `value` may give a
  // Promise (a function made `promising`): the result is read and the copies freed when it settles.
  function exported(value, kinds, run = null) {
    if (!kinds || (!copies(kinds.params) && kinds.result !== "s" && kinds.result !== "S")) {
      return run ? (...a) => run(() => value(...a)) : value;
    }
    return (...args) => {
      const raw = [];
      const blocks = [];
      const back = [];  // typed arrays given for slices: the program's changes are copied back into them
      const free = () => {
        for (const [arr, at] of back) {
          new Uint8Array(arr.buffer, arr.byteOffset, arr.byteLength).set(bytesAt(at, arr.byteLength));
        }
        for (const [at, n] of blocks) instance.exports.__okay_free(BigInt(at), BigInt(n));
      };
      let s = 0;  // the next struct name
      const heap = (n) => {  // n bytes of the program's heap for this call, freed after it
        const at = Number(instance.exports.__okay_alloc(BigInt(n))[0]);
        blocks.push([at, n]);
        return at;
      };
      // a struct result: written by the program where the hidden first address says, read back as an object
      let result = null;
      if (kinds.result === "S") {
        result = { name: kinds.structs[s++] };
        result.at = heap(boundary.structs[result.name].size);
        raw.push(result.at);
      }
      const finish = (got) => (kinds.result === "s" ? decode(got[0] >>> 0, got[1] >>> 0)
        : result ? structs.read(view(), result.name, result.at) : got);
      let got;
      try {
        for (let i = 0; i < kinds.params.length; i++) {
          if (kinds.params[i] === "S") {  // a struct: the object written into a copy in the heap, its address
            const name = kinds.structs[s++];
            const at = heap(boundary.structs[name].size);
            bytesAt(at, boundary.structs[name].size).fill(0);
            structs.write(view(), name, at, args[i] || {});
            raw.push(at);
            continue;
          }
          const T = SLICES[kinds.params[i]];
          if (T) {  // a slice of numbers: the typed array (or array) copied into the heap, its element count
            const given = args[i] ?? [];
            const arr = given instanceof T ? given
              : T.from(given, (x) => (T === BigInt64Array || T === BigUint64Array ? BigInt(x) : x));
            if (arr.length === 0) {
              raw.push(0, 0);
              continue;
            }
            const at = Number(instance.exports.__okay_alloc(BigInt(arr.byteLength))[0]);
            blocks.push([at, arr.byteLength]);
            bytesAt(at, arr.byteLength).set(new Uint8Array(arr.buffer, arr.byteOffset, arr.byteLength));
            if (given instanceof T) back.push([given, at]);
            raw.push(at, arr.length);
            continue;
          }
          if (kinds.params[i] !== "s") {
            raw.push(args[i]);
            continue;
          }
          const bytes = new TextEncoder().encode(String(args[i] ?? ""));
          if (bytes.length === 0) {
            raw.push(0, 0);
            continue;
          }
          const at = Number(instance.exports.__okay_alloc(BigInt(bytes.length))[0]);
          blocks.push([at, bytes.length]);
          bytesAt(at, bytes.length).set(bytes);
          raw.push(at, bytes.length);
        }
        got = run ? run(() => value(...raw)) : value(...raw);
      } catch (err) {
        free();
        throw err;
      }
      if (got instanceof Promise) return got.then(finish).finally(free);
      try {
        return finish(got);
      } finally {
        free();
      }
    };
  }
  // Calls that may wait (main, and the `waiting` exports below) take turns: they share the module's one stack, so a
  // second one may start only when the first has ended. `line` is the end of the last one.
  let line = Promise.resolve();
  function inTurn(start) {
    const call = line.then(() => {
      setSuspendable(true);
      return start();
    }).finally(() => {
      setSuspendable(false);
      stdout.flush();
      stderr.flush();
    });
    line = call.catch(() => {});
    return call;
  }
  const exports = {};
  const waiting = {};
  for (const [name, value] of Object.entries(instance.exports)) {
    if (typeof value !== "function" || name === "_start") continue;
    const kinds = boundary.exports[name];
    exports[name] = guard(exported(value, kinds));
    // the same function giving a Promise, able to sleep, read and use sockets while the page goes on: driven through
    // its stops (no JSPI), or with JSPI
    if (waits && (unwinds || canSuspend) && !name.startsWith("__okay")) {
      const call = unwinds ? exported(value, kinds, drive) : exported(WebAssembly.promising(value), kinds);
      waiting[name] = (...args) => inTurn(() => call(...args));
    }
  }
  return {
    instance,
    memory,
    exports,
    // the exported functions as Promises that may wait (JSPI and a program that has calls that wait; else empty): for
    // a server (an Edge Function) whose exports read sockets. One runs at a time, and not while main runs.
    waiting,
    // main: the exit code (0 when main returns normally, 70 after a panic), or null when main called okay.web's Run
    // and the program goes on running for its handlers (options.onExit(code) is called if one of them ends it)
    // With JSPI and a program that sleeps or reads, run() gives a Promise of that and the page goes on while it waits.
    run() {
      const ending = (err) => {
        if (err instanceof OkayRunning) return null;
        if (err instanceof OkayExit) {
          ended = err.code;
          return err.code;
        }
        throw err;
      };
      const args = processArgs();
      if (unwinds && waits) return inTurn(() => drive(() => instance.exports._start(...args))).then(() => 0, ending);
      if (canSuspend && waits) return inTurn(() => WebAssembly.promising(instance.exports._start)(...args)).then(() => 0, ending);
      try {
        guard(instance.exports._start)(...args);
        return 0;
      } catch (err) {
        return ending(err);
      }
    },
    // text in and out of memory (UTF-8) for JavaScript interop
    readString(at, length) {
      return new TextDecoder("utf-8").decode(bytesAt(at, length).slice());
    },
  };
}

// Loads the module and runs main: the exit code (null when main called okay.web's Run). A program with threads runs
// in Web Workers (runThreads below); the page must then be cross-origin isolated (served with the headers
// Cross-Origin-Opener-Policy: same-origin and Cross-Origin-Embedder-Policy: require-corp), which shared memory needs.
export async function runOkayScript(source, options = {}) {
  const module = await compileSource(source);
  if (usesThreads(module)) return runThreads(module, options);
  const prog = await loadOkayScript(module, options);
  return prog.run();
}

// ---- HTTP requests as connections: how a server program runs as a Supabase Edge Function (or under any Deno.serve).
// The program serves as it would on a machine (net.Listen, then okay.http on each accepted connection, one at a time:
// http.Serve); here its listener's connections are the requests JavaScript hands in. Each request is written to its
// connection as an HTTP/1.1 message with "Connection: close", the connection ends after it, and what the program writes
// back is read as the HTTP/1.1 response (RFC 9112: a status line, fields, then a body of Content-Length bytes or in
// chunks) and given as a Fetch API Response. From RFC 9112 and the WHATWG Fetch Standard (Request, Response). Our own code.
//   const http = requestListener();
//   const prog = await loadOkayScript(wasm, { net: { connect: (a) => Deno.connect(a), listen: http.listen } });
//   prog.run();               // main: net.Listen, then http.Serve; it waits in accept for the requests
//   Deno.serve(http.handle);  // each request: (Request) => Promise<Response>
export function requestListener(peer = { hostname: "127.0.0.1", port: 0 }) {
  const queue = [];  // connections waiting for accept
  let wake = null;
  let ended = null;  // the program's exit code once it has ended (`end`): requests then get 503 at once
  const unanswered = new Set();  // the `finish` of each request handed in and not yet answered
  const gone = () => new Response("the server program has ended (exit code " + ended + ")", { status: 503 });
  const encoder = new TextEncoder();

  function responseFrom(bytes, final) {  // the program's answer, or null while it is not all there
    const text = new TextDecoder("latin1").decode(bytes);
    const end = text.indexOf("\r\n\r\n");
    if (end < 0) return null;
    const lines = text.slice(0, end).split("\r\n");
    const status = Number(lines[0].split(" ")[1]);
    const headers = new Headers();
    let length = -1;
    let chunked = false;
    for (const line of lines.slice(1)) {
      const colon = line.indexOf(":");
      if (colon <= 0) continue;
      const name = line.slice(0, colon).trim();
      const value = line.slice(colon + 1).trim();
      const lower = name.toLowerCase();
      if (lower === "content-length") length = Number(value);
      else if (lower === "transfer-encoding") chunked = /chunked/i.test(value);
      else if (lower !== "connection" && lower !== "keep-alive") headers.append(name, value);
    }
    let body = bytes.subarray(end + 4);
    if (chunked) {
      const parts = [];
      let at = 0;
      while (true) {
        const lineEnd = new TextDecoder("latin1").decode(body.subarray(at)).indexOf("\r\n");
        if (lineEnd < 0) return null;
        const size = parseInt(new TextDecoder("latin1").decode(body.subarray(at, at + lineEnd)), 16);
        at += lineEnd + 2;
        if (size === 0) break;
        if (body.length < at + size + 2) return null;
        parts.push(body.slice(at, at + size));
        at += size + 2;
      }
      const joined = new Uint8Array(parts.reduce((n, p) => n + p.length, 0));
      let o = 0;
      for (const p of parts) { joined.set(p, o); o += p.length; }
      body = joined;
    } else if (length >= 0) {
      if (body.length < length) return null;
      body = body.slice(0, length);
    } else if (!final) {
      return null;  // a body without a length ends when the connection does
    }
    const empty = status === 204 || status === 304 || (status >= 100 && status < 200);
    return new Response(empty ? null : body, { status, headers });
  }

  return {
    // the provider's listen: a listener whose connections are the requests (the address asked for is kept as its own)
    listen(addr) {
      return {
        addr,
        async accept() {
          while (queue.length === 0) await new Promise((w) => { wake = w; });
          return queue.shift();
        },
        close() {},
      };
    },
    // the program ended (its main returned or it exited): waiting requests and every later one get 503
    end(code) {
      ended = code;
      queue.splice(0);
      for (const finish of [...unanswered]) finish(gone());
    },
    // a request in, the program's response out
    async handle(request) {
      if (ended !== null) return gone();
      const url = new URL(request.url);
      const body = new Uint8Array(await request.arrayBuffer());
      let head = request.method + " " + url.pathname + url.search + " HTTP/1.1\r\nHost: " + url.host + "\r\n";
      request.headers.forEach((value, name) => {
        if (!/^(host|connection|content-length|transfer-encoding|keep-alive)$/i.test(name)) head += name + ": " + value + "\r\n";
      });
      head += "Content-Length: " + body.length + "\r\nConnection: close\r\n\r\n";
      const message = new Uint8Array(encoder.encode(head).length + body.length);
      message.set(encoder.encode(head));
      message.set(body, message.length - body.length);
      let unread = message;
      let written = new Uint8Array(0);
      let answer = null;
      const answered = new Promise((done) => { answer = done; });
      let settled = false;
      const finish = (response) => {
        if (settled) return;
        settled = true;
        unanswered.delete(finish);
        answer(response);
      };
      unanswered.add(finish);
      const settle = (final) => {
        if (settled) return;
        const r = responseFrom(written, final);
        if (r) finish(r);
        else if (final) finish(new Response("the program closed the connection without an answer", { status: 502 }));
      };
      queue.push({
        async read(buffer) {
          if (unread.length === 0) return null;
          const n = Math.min(buffer.length, unread.length);
          buffer.set(unread.subarray(0, n));
          unread = unread.subarray(n);
          return n;
        },
        async write(bytes) {
          const joined = new Uint8Array(written.length + bytes.length);
          joined.set(written);
          joined.set(bytes, written.length);
          written = joined;
          settle(false);
          return bytes.length;
        },
        closeWrite() { settle(true); },
        close() { settle(true); },
        localAddr: { hostname: "127.0.0.1", port: 0 },
        remoteAddr: peer,
      });
      if (wake) {
        const w = wake;
        wake = null;
        w();
      }
      return answered;
    },
  };
}

// Under Deno (a Supabase Edge Function): loads the server program, starts its main, and gives the request handler for
// Deno.serve. Its sockets go to Deno.connect (the database, other services); its listener gets the requests.
//   Deno.serve(await serveOkayScript(new URL("./server.wasm", import.meta.url), { env: Deno.env.toObject() }));
// options.tls is passed to Deno.startTls (caCerts, ...). A host without shared memory (Supabase's Edge Runtime) needs a
// module built with `--no-threads`.
export async function serveOkayScript(source, options = {}) {
  const http = requestListener();
  const base = options.net || (typeof Deno !== "undefined" ? Deno : null);
  const prog = await loadOkayScript(source, {
    ...options,
    net: {
      connect: (a) => (base ? base.connect(a) : Promise.reject(new Error("no sockets here"))),
      resolveDns: (name, kind) => (base && base.resolveDns ? base.resolveDns(name, kind) : Promise.resolve([])),
      // okay.tls's StartClient: the host's TLS, with options.tls added (for example { caCerts: [pem] } when the server's
      // authority is not in the host's own list)
      startTls: base && base.startTls ? (conn, o) => base.startTls(conn, { ...o, ...(options.tls || {}) }) : undefined,
      listen: http.listen,
    },
  });
  const ended = (code) => {
    http.end(code);
    if (options.onExit) options.onExit(code);
    else console.error("the server program ended: " + code);
  };
  Promise.resolve(prog.run()).then(ended, (err) => {
    console.error(err);
    ended(134);
  });
  return http.handle;
}

// ---- Programs with threads (OkayCodegen wasm/module.hpp: the module imports a shared env.memory and env.thread_start).
// The page starts one worker for main and one per thread the program starts; every worker instantiates the same module
// on the same shared memory, so the program's own locks, atomics and futex waits (Atomics.wait and Atomics.notify on
// the memory) work between them. The page itself never blocks: it creates the workers and passes on what they print.
// From the HTML Living Standard (Worker, postMessage) and the ECMAScript specification (SharedArrayBuffer, Atomics).

const HEAP_WORD = 1008 / 4;  // the Int32 word in the reserved low memory that holds the heap's next address

function usesThreads(module) {
  return WebAssembly.Module.imports(module).some((i) => i.module === "env" && i.name === "memory");
}

// The shared memory of a module built for threads: the size its okay.threads section says, with the heap's next
// address (HEAP_WORD) at its end.
function sharedMemory(module) {
  const custom = WebAssembly.Module.customSections(module, "okay.threads");
  const pages = custom.length ? new DataView(custom[0]).getUint32(0, true) : 1;
  let memory;
  try {
    memory = new WebAssembly.Memory({ initial: pages, maximum: 16384, shared: true });
  } catch (err) {
    throw new Error("this host has no shared WebAssembly memory (" + err.message + "): build the program with " +
                    "`okayscript build --target wasm32 --no-threads`");
  }
  Atomics.store(new Int32Array(memory.buffer), HEAP_WORD, pages * PAGE);
  return memory;
}

function runThreads(module, options) {
  const stdout = lineWriter(options.stdout || ((t) => console.log(t.replace(/\n$/, ""))));
  const stderr = lineWriter(options.stderr || ((t) => console.error(t.replace(/\n$/, ""))));
  const memory = sharedMemory(module);
  const workers = [];
  return new Promise((resolve) => {
    let done = false;
    const finish = (code) => {
      if (done) return;
      done = true;
      for (const w of workers) w.terminate();
      stdout.flush();
      stderr.flush();
      resolve(code);
    };
    const start = (message) => {
      const w = new Worker(import.meta.url, { type: "module" });
      workers.push(w);
      w.onmessage = (e) => {
        const m = e.data;
        if (m.kind === "write") {
          if (options.output) options.output(m.fd, m.bytes);
          else (m.fd === 1 ? stdout : stderr).bytes(m.bytes);
        } else if (m.kind === "spawn") {
          start({ kind: "thread", module, memory, top: m.top, entry: m.entry, arg: m.arg, tid: m.tid });
        } else if (m.kind === "exit") {
          finish(m.code);
        } else if (m.kind === "trap") {
          const text = new TextEncoder().encode("trap: " + m.message + "\n");
          if (options.output) options.output(2, text);
          else stderr.bytes(text);
          finish(134);
        }
      };
      w.onerror = (e) => {
        e.preventDefault();
        const text = new TextEncoder().encode("trap: " + e.message + "\n");
        if (options.output) options.output(2, text);
        finish(134);
      };
      w.postMessage(message);
    };
    start({ kind: "main", module, memory, args: options.args || [options.programName || "okayscript"],
            env: options.env || {}, cpus: navigator.hardwareConcurrency || 1 });
  });
}

// A thread's exit (system call 60 in a worker): thrown to leave the module's code.
class ThreadEnd extends Error {}

// In a worker: run main (kind "main") or one thread (kind "thread") of the module.
async function workerMain(m) {
  const memory = m.memory;
  const i32 = () => new Int32Array(memory.buffer);
  let instance = null;
  const post = (msg) => self.postMessage(msg);
  const nap = new Int32Array(new SharedArrayBuffer(4));
  const syscall = makeSyscall({
    memory: () => memory,
    write: (fd, bytes) => post({ kind: "write", fd, bytes }),
    mapMemory(bytes) {
      const size = Math.ceil(bytes / 16) * 16;
      const at = Atomics.add(i32(), HEAP_WORD, size);
      const end = at + size;
      while (memory.buffer.byteLength < end) {
        try {
          memory.grow(Math.ceil((end - memory.buffer.byteLength) / PAGE));
        } catch (err) {
          if (memory.buffer.byteLength < end) return ENOMEM;
        }
      }
      return BigInt(at);
    },
    futex(op, word, value, ms) {
      if (op === 1) return BigInt(Atomics.notify(i32(), word, value < 0 ? Infinity : value));
      if (op !== 0) return ENOSYS;
      const r = Atomics.wait(i32(), word, value, ms < 0 ? Infinity : ms);
      return r === "not-equal" ? EAGAIN : r === "timed-out" ? -110n : 0n;  // ETIMEDOUT
    },
    sleepMs: (ms) => Atomics.wait(nap, 0, 0, ms),
    cpus: m.cpus,
    exit(code) {
      post({ kind: "exit", code });
      throw new OkayExit(code);
    },
    threadExit(code) {
      if (m.kind === "main") {  // main's thread alone ending: the program goes on (Linux exit); here it ends too
        post({ kind: "exit", code });
        throw new OkayExit(code);
      }
      // the clear-child-tid of clone(2): the word that says the thread runs becomes 0, and a joiner is woken
      if (m.tid) {
        Atomics.store(i32(), Number(m.tid) >>> 2, 0);
        Atomics.notify(i32(), Number(m.tid) >>> 2, Infinity);
      }
      throw new ThreadEnd();
    },
  });
  let nextTid = 2;
  const env = {
    memory,
    syscall,
    syscall_wait: syscall,  // a worker may block (Atomics.wait), so it waits in place
    okay_wasm_trace: () => post({ kind: "write", fd: 2, bytes: new TextEncoder().encode(panicTrace()) }),
    thread_start(flags, top, tid, entry, arg) {
      post({ kind: "spawn", top, tid, entry, arg });
      return BigInt(nextTid++);
    },
  };
  for (const imp of WebAssembly.Module.imports(m.module))
    if (imp.module === "env" && !(imp.name in env))
      env[imp.name] = () => { throw new Error("the program needs " + imp.name + ", which a thread worker does not have"); };
  try {
    instance = await WebAssembly.instantiate(m.module, { env });
    if (m.kind === "main") {
      // argv and the environment in the shared memory, as the page's loader lays them out
      const encoder = new TextEncoder();
      const envText = Object.entries(m.env).map(([k, v]) => k + "=" + v);
      const texts = m.args.concat(envText).map((t) => encoder.encode(t + "\0"));
      const words = m.args.length + 1 + envText.length + 1;
      let size = words * 8;
      for (const t of texts) size += t.length;
      const base = Atomics.add(i32(), HEAP_WORD, Math.ceil(size / 16) * 16);
      while (memory.buffer.byteLength < base + size) memory.grow(1);
      const v = new DataView(memory.buffer);
      let at = base + words * 8;
      let w = 0;
      texts.forEach((t, i) => {
        if (i === m.args.length) w++;
        new Uint8Array(memory.buffer, at, t.length).set(t);
        v.setBigUint64(base + 8 * w++, BigInt(at), true);
        at += t.length;
      });
      instance.exports._start(BigInt(m.args.length), BigInt(base));
      post({ kind: "exit", code: 0 });
    } else {
      instance.exports.__okay_thread_entry(BigInt(m.top), BigInt(m.entry), BigInt(m.arg));
    }
  } catch (err) {
    if (err instanceof OkayExit || err instanceof ThreadEnd) return;
    // the message and where it happened (the module's name section names the functions)
    const where = String(err.stack || "").split("\n").filter((l) => l.includes("wasm")).slice(0, 4).join(" < ");
    post({ kind: "trap", message: err.message + (where ? " at " + where : "") });
  }
}

if (typeof WorkerGlobalScope !== "undefined" && self instanceof WorkerGlobalScope) {
  self.onmessage = (e) => workerMain(e.data);
}
