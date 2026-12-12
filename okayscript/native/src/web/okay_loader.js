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
// reads of standard input), imports (JavaScript functions for the program's `extern "C"` declarations).
export async function loadOkayScript(source, options = {}) {
  const stdout = lineWriter(options.stdout || ((t) => console.log(t.replace(/\n$/, ""))));
  const stderr = lineWriter(options.stderr || ((t) => console.error(t.replace(/\n$/, ""))));
  const module = await compileSource(source);
  let memory = null;
  let heapNext = 0;  // where the next mmap starts: the end of memory when the module starts

  const view = () => new DataView(memory.buffer);
  const bytesAt = (at, length) => new Uint8Array(memory.buffer, Number(at), Number(length));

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

  const env = { syscall };
  // JavaScript functions the program declares with `extern "C"` (by their names)
  for (const [name, fn] of Object.entries(options.imports || {})) env[name] = fn;
  for (const imp of WebAssembly.Module.imports(module)) {
    if (imp.module === "env" && !(imp.name in env)) {
      env[imp.name] = () => {
        throw new Error("the program needs the JavaScript function " + imp.name + " (give it in options.imports)");
      };
    }
  }
  const instance = await WebAssembly.instantiate(module, { env });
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
    // main: the exit code (0 when main returns normally, 70 after a panic)
    run() {
      try {
        guard(instance.exports._start)(...processArgs());
        return 0;
      } catch (err) {
        if (err instanceof OkayExit) return err.code;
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
