// OkayScript's WebAssembly loader (the wasm32 target, docs/design/okayscript_wasm.md). `okayscript build --target wasm32`
// writes this file beside the program's .wasm. It starts the module and answers its system calls: the standard library
// talks to the operating system with Linux x86-64 system call numbers (okayscript/native/src/Target.cpp, the one table),
// and this file does in the browser the ones a browser can do. Every other call answers -38 (ENOSYS, "not done here"),
// which the standard library reports as an IoError.
// Our own code, written from the WebAssembly JavaScript Interface specification (WebAssembly.instantiate, Memory.grow,
// BigInt for i64), the Linux man pages of the calls below (write(2), writev(2), mmap(2), clock_gettime(2),
// nanosleep(2), exit_group(2)) and the W3C High Resolution Time specification (performance.now, timeOrigin).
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
  return {
    okay_web_body: () => keep(document.body),
    okay_web_find: (at, n) => keep(document.querySelector(str(at, n))),
    okay_web_by_id: (at, n) => keep(document.getElementById(str(at, n))),
    okay_web_make: (at, n) => keep(document.createElement(str(at, n))),
    okay_web_append: (parent, child) => { if (el(parent) && el(child)) el(parent).appendChild(el(child)); },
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
    okay_web_take: (at) => { m.bytesAt(at, pending.length).set(pending); pending = new Uint8Array(0); },
    okay_web_run: () => { throw new OkayRunning(); },
    okay_web_event_target: () => keep(m.currentEvent() ? m.currentEvent().target : null),
    okay_web_event_key: () => give(m.currentEvent() && typeof m.currentEvent().key === "string" ? m.currentEvent().key : ""),
    okay_web_prevent_default: () => { if (m.currentEvent()) m.currentEvent().preventDefault(); },
  };
}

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
  let memory = null;
  let heapNext = 0;  // where the next mmap starts: the end of memory when the module starts

  const view = () => new DataView(memory.buffer);
  // an address from the module: a BigInt (64-bit) or a number (32-bit, read as unsigned)
  const addr = (at) => (typeof at === "bigint" ? Number(at) : at >>> 0);
  const bytesAt = (at, length) => new Uint8Array(memory.buffer, addr(at), Number(length));

  function write(fd, at, length) {
    if (fd !== 1n && fd !== 2n) return EBADF;
    const data = bytesAt(at, length).slice();
    // options.output(fd, bytes): every write as it comes, both streams in their real order (the tests use it)
    if (options.output) options.output(Number(fd), data);
    else (fd === 1n ? stdout : stderr).bytes(data);
    return length;
  }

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

  function nowNs(clock) {
    // CLOCK_REALTIME (0): Unix time; the others: a clock that does not go back (the page's own time origin)
    const ms = clock === 0n ? performance.timeOrigin + performance.now() : performance.now();
    return BigInt(Math.floor(ms * 1e6));
  }

  function syscall(n, a, b, c, d, e, f) {
    switch (Number(n)) {
      case 0:  // read: no standard input in a page unless one is given
        if (a === 0n && options.stdin) {
          const chunk = options.stdin(Number(c));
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
          const at = b + i * 16n;
          const base = v.getBigUint64(Number(at), true);
          const len = v.getBigUint64(Number(at) + 8, true);
          const r = write(a, base, len);
          if (r < 0n) return r;
          total += r;
        }
        return total;
      }
      case 3:  // close
        return 0n;
      case 39:  // getpid
        return 1n;
      case 60:   // exit
      case 231:  // exit_group
        throw new OkayExit(Number(BigInt.asIntN(32, a)));
      case 9:  // mmap(addr, length, prot, flags, fd, offset): anonymous memory only, from the memory's end
        if ((d & 0x20n) === 0n) return ENOSYS;
        return mapMemory(Number(b));
      case 11:  // munmap: the pages stay (wasm memory does not shrink)
      case 10:  // mprotect: wasm memory has no page protection
      case 24:  // sched_yield
        return 0n;
      case 202:  // futex: one thread, so a wake finds nobody and a wait would never end
        return (b & 127n) === 0n ? EAGAIN : 0n;
      case 228: {  // clock_gettime(clock, ts)
        const ns = nowNs(a);
        const v = view();
        v.setBigInt64(Number(b), ns / 1000000000n, true);
        v.setBigInt64(Number(b) + 8, ns % 1000000000n, true);
        return 0n;
      }
      case 35: {  // nanosleep(request, remaining): a page cannot block, so the time passes in a wait loop
        const v = view();
        const ns = v.getBigInt64(Number(a), true) * 1000000000n + v.getBigInt64(Number(a) + 8, true);
        const until = performance.now() + Number(ns) / 1e6;
        while (performance.now() < until) { /* wait */ }
        return 0n;
      }
      case 79: {  // getcwd(buffer, size): "/"
        if (b < 2n) return -34n;  // ERANGE
        bytesAt(a, 2).set([47, 0]);
        return 2n;
      }
      case 204: {  // sched_getaffinity(pid, size, mask): one CPU
        if (b < 8n) return -22n;
        view().setBigUint64(Number(c), 1n, true);
        return 8n;
      }
      default:
        return ENOSYS;
    }
  }

  // the program's handlers (okay.web): a function value is two words, its code (a table index) and its captures; a
  // `() => void` takes the captures as its one integer argument, and every call through the table has the module's
  // one type for such calls (its .length arguments, 64-bit), so the rest are 0. False once the program has ended.
  let ended = null;
  let event = null;  // the event a handler of okay.web's On is running for
  function callHandler(code, env, ev = null) {
    if (ended !== null) return false;
    const outer = event;
    event = ev;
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
      stdout.flush();
      stderr.flush();
    }
  }
  const env = {
    syscall,
    ...webImports({
      readString: (at, length) => new TextDecoder("utf-8").decode(bytesAt(at, length)),
      bytesAt,
      callHandler,
      currentEvent: () => event,
    }),
  };
  // JavaScript functions the program declares with `extern "C"` (by their names)
  for (const [name, fn] of Object.entries(options.imports || {})) env[name] = fn;
  for (const imp of WebAssembly.Module.imports(module)) {
    if (imp.module === "env" && !(imp.name in env)) {
      env[imp.name] = () => {
        throw new Error("the program needs the JavaScript function " + imp.name + " (give it in options.imports)");
      };
    }
  }
  let instance = null;
  instance = await WebAssembly.instantiate(module, { env });
  memory = instance.exports.memory;

  function guard(fn) {
    // a call that ends the program (exit or panic) becomes an OkayExit for the caller to see
    return (...args) => {
      try {
        return fn(...args);
      } finally {
        stdout.flush();
        stderr.flush();
      }
    };
  }

  const exports = {};
  for (const [name, value] of Object.entries(instance.exports)) {
    if (typeof value === "function" && name !== "_start") exports[name] = guard(value);
  }
  return {
    instance,
    memory,
    exports,
    // main: the exit code (0 when main returns normally, 70 after a panic), or null when main called okay.web's Run
    // and the program goes on running for its handlers (options.onExit(code) is called if one of them ends it)
    run() {
      try {
        guard(instance.exports._start)(...processArgs());
        return 0;
      } catch (err) {
        if (err instanceof OkayRunning) return null;
        if (err instanceof OkayExit) {
          ended = err.code;
          return err.code;
        }
        throw err;
      }
    },
    // text in and out of memory (UTF-8) for JavaScript interop
    readString(at, length) {
      return new TextDecoder("utf-8").decode(bytesAt(at, length));
    },
  };
}

// Loads the module and runs main: the exit code.
export async function runOkayScript(source, options = {}) {
  const prog = await loadOkayScript(source, options);
  return prog.run();
}
