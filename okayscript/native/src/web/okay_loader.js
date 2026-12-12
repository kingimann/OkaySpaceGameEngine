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

// The module's JavaScript boundary from its okay.js section (OkayCodegen wasm/module.cpp): for each export and import
// the kinds of its parameters and result ('s' a string_view, crossing as an address and a length).
function readBoundary(module) {
  const out = { exports: {}, imports: {} };
  for (const section of WebAssembly.Module.customSections(module, "okay.js")) {
    for (const line of new TextDecoder().decode(section).split("\n")) {
      const [side, name, params, result] = line.split(" ");
      if (!name) continue;
      (side === "export" ? out.exports : out.imports)[name] = { params: params === "-" ? "" : params, result };
    }
  }
  return out;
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

// The system calls (Linux x86-64 numbers) a module makes through env.syscall, done for a browser. `host` says where:
// memory() the module's memory, write(fd, bytes), stdin(n), mapMemory(bytes) -> address or ENOMEM, futex(op, word
// index, value, timeout ms or -1) for FUTEX_WAIT (op 0) and FUTEX_WAKE (1), sleepMs(ms), exit(code) for exit_group,
// threadExit(code) for a thread's exit. One copy for the page and the thread workers.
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
    const ms = clock === 0n ? performance.timeOrigin + performance.now() : performance.now();
    return BigInt(Math.floor(ms * 1e6));
  }
  const timespecMs = (at) => {
    const v = view();
    return Number(v.getBigInt64(addr(at), true)) * 1000 + Number(v.getBigInt64(addr(at) + 8, true)) / 1e6;
  };
  function syscall(n, a, b, c, d, e, f) {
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
  syscall.later = function later(n, a, b, c) {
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
  if (usesThreads(module)) {
    throw new Error("a program with threads runs in workers: start it with runOkayScript");
  }
  let memory = null;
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

  const syscall = makeSyscall({
    memory: () => memory,
    write(fd, data) {
      // options.output(fd, bytes): every write as it comes, both streams in their real order (the tests use it)
      if (options.output) options.output(fd, data);
      else (fd === 1 ? stdout : stderr).bytes(data);
    },
    stdin: options.stdin,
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
    suspendable = false;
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
      suspendable = outerSuspendable;
      stdout.flush();
      stderr.flush();
    }
  }
  // env.syscall_wait: with JSPI, a call that waits suspends main (only main: a handler or an export runs to its end)
  let suspendable = false;
  const env = {
    syscall,
    syscall_wait: !canSuspend ? syscall : new WebAssembly.Suspending((n, a, b, c, d, e, f) => {
      const later = suspendable ? syscall.later(n, a, b, c) : null;
      return later || syscall(n, a, b, c, d, e, f);
    }),
    ...webImports({
      readString: (at, length) => new TextDecoder("utf-8").decode(bytesAt(at, length)),
      bytesAt,
      callHandler,
      currentEvent: () => event,
    }),
  };
  // JavaScript functions the program declares with `extern "C"` (by their names); a string_view parameter comes in as
  // an address and a length (the okay.js section says which), given to the function as a JavaScript string
  const boundary = readBoundary(module);
  const decode = (at, length) => (Number(length) === 0 ? "" : new TextDecoder("utf-8").decode(bytesAt(at, length)));
  for (const [name, fn] of Object.entries(options.imports || {})) {
    const kinds = boundary.imports[name];
    if (!kinds || !kinds.params.includes("s")) {
      env[name] = fn;
      continue;
    }
    env[name] = (...raw) => {
      const args = [];
      for (let i = 0, r = 0; i < kinds.params.length; i++) {
        if (kinds.params[i] === "s") {
          args.push(decode(raw[r], raw[r + 1]));
          r += 2;
        } else {
          args.push(raw[r++]);
        }
      }
      return fn(...args);
    };
  }
  for (const imp of WebAssembly.Module.imports(module)) {
    if (imp.module === "env" && !(imp.name in env)) {
      env[imp.name] = () => {
        throw new Error("the program needs the JavaScript function " + imp.name + " (give it in options.imports)");
      };
    }
  }
  const waits = WebAssembly.Module.imports(module).some((i) => i.module === "env" && i.name === "syscall_wait");
  let instance = null;
  instance = await WebAssembly.instantiate(module, { env });
  memory = instance.exports.memory;

  function guard(fn) {
    // a call that ends the program (exit or panic) becomes an OkayExit for the caller to see
    return (...args) => {
      const outer = suspendable;
      suspendable = false;
      try {
        return fn(...args);
      } finally {
        suspendable = outer;
        stdout.flush();
        stderr.flush();
      }
    };
  }

  const exports = {};
  for (const [name, value] of Object.entries(instance.exports)) {
    if (typeof value !== "function" || name === "_start") continue;
    const kinds = boundary.exports[name];
    if (!kinds || (!kinds.params.includes("s") && kinds.result !== "s")) {
      exports[name] = guard(value);
      continue;
    }
    // a string argument is copied into the program's heap for the call (UTF-8) and freed after it; a string_view result
    // (an address and a length) is read into a JavaScript string
    exports[name] = guard((...args) => {
      const raw = [];
      const blocks = [];
      try {
        for (let i = 0; i < kinds.params.length; i++) {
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
        const got = value(...raw);
        return kinds.result === "s" ? decode(got[0] >>> 0, got[1] >>> 0) : got;
      } finally {
        for (const [at, n] of blocks) instance.exports.__okay_free(BigInt(at), BigInt(n));
      }
    });
  }
  return {
    instance,
    memory,
    exports,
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
      const flush = () => {
        stdout.flush();
        stderr.flush();
      };
      const args = processArgs();
      if (canSuspend && waits) {
        suspendable = true;
        return WebAssembly.promising(instance.exports._start)(...args)
          .then(() => 0, ending)
          .finally(() => {
            suspendable = false;
            flush();
          });
      }
      try {
        guard(instance.exports._start)(...args);
        return 0;
      } catch (err) {
        return ending(err);
      }
    },
    // text in and out of memory (UTF-8) for JavaScript interop
    readString(at, length) {
      return new TextDecoder("utf-8").decode(bytesAt(at, length));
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

// ---- Programs with threads (OkayCodegen wasm/module.hpp: the module imports a shared env.memory and env.thread_start).
// The page starts one worker for main and one per thread the program starts; every worker instantiates the same module
// on the same shared memory, so the program's own locks, atomics and futex waits (Atomics.wait and Atomics.notify on
// the memory) work between them. The page itself never blocks: it creates the workers and passes on what they print.
// From the HTML Living Standard (Worker, postMessage) and the ECMAScript specification (SharedArrayBuffer, Atomics).

const HEAP_WORD = 1008 / 4;  // the Int32 word in the reserved low memory that holds the heap's next address

function usesThreads(module) {
  return WebAssembly.Module.imports(module).some((i) => i.module === "env" && i.name === "memory");
}

function runThreads(module, options) {
  const stdout = lineWriter(options.stdout || ((t) => console.log(t.replace(/\n$/, ""))));
  const stderr = lineWriter(options.stderr || ((t) => console.error(t.replace(/\n$/, ""))));
  const custom = WebAssembly.Module.customSections(module, "okay.threads");
  const pages = custom.length ? new DataView(custom[0]).getUint32(0, true) : 1;
  const memory = new WebAssembly.Memory({ initial: pages, maximum: 16384, shared: true });
  Atomics.store(new Int32Array(memory.buffer), HEAP_WORD, pages * PAGE);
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
