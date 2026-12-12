# OkayScript on WebAssembly: audit, design and status

Internal record for the owner's request of 2026-12-12 ([okayscript_mandate.md](okayscript_mandate.md), sections 1, 13
and 14: "WebAssembly compilation", "JavaScript interoperability", "Tree shaking for web applications"). The web roadmap
as a whole (DOM, routing, server side) is [okayscript_web.md](okayscript_web.md); this page is its WebAssembly part and
the one place its status is kept. Claim: `claude/okayscript-wasm` on #422.

## 1. Status per capability

The one capability tracker is [okayscript_capabilities.md](okayscript_capabilities.md) (CLAUDE.md rule 5c); it is being
written on another branch, and these rows move into it when it lands (this page then keeps the detail and links there).
Levels as the mandate asks: Not implemented, Partially implemented, Implemented but untested, Tested and functional,
Production-ready. "Tested" means: built by `okayscript build --target wasm32`, checked by our own validator, run in the
pre-installed headless Chromium and compared with the native program's output (`okayscript/native/tests/wasm/`).
Nothing here has been run in Firefox or Safari, or on a phone.

| Capability | Status | Notes |
|---|---|---|
| `okayscript build --target wasm32` (a `.wasm` and its `.js` loader) | Tested and functional | Every IR operation; `--release` and `-O` as for native |
| wasm32 back end (OkayCodegen `tools/okaycodegen/wasm/module.cpp`) | Tested and functional | 709 of the 748 native test programs give the native output; the 39 others are listed with their reason in `tests/wasm/expect_fail.txt` |
| Structured control flow (blocks and loops from the IR's graph) | Tested and functional | Reducible graphs by the dominator-tree method; others through a dispatch loop (no OkayScript test program makes one; tested on hand-written IR, `tests/wasm/ir_programs.cpp`) |
| Our own validator (`tools/okaycodegen/wasm/validate.cpp`, `check_wasm`) | Tested and functional | Checks every module the tests build; Chromium accepting the same modules is the second check |
| Browser OS layer (the loader answering system calls) | Partially implemented | Output, exit, panics (exit 70), memory growth, clocks, sleeping (a timer with JSPI, else a busy wait), standard input given later as a Promise (JSPI), TCP sockets through a Deno-shaped provider (JSPI; section 7a), arguments and environment from the page; no files, processes, sockets or threads |
| Panics | Tested and functional | Message and the failed check's position; no stack of OkayScript frames yet (no trace table on wasm32; the browser's own trace names the functions from the module's name section) |
| JavaScript calling OkayScript (`export "C"`) | Tested and functional | Numbers, bool, char, plain enums and pointers, six parameters at most (OS2264 refuses the rest at compile time) |
| OkayScript calling JavaScript (`extern "C"`) | Tested and functional | The same types; the page gives the functions to the loader (`options.imports`) |
| Strings across the boundary (`string_view`) | Tested and functional | Section 5: a JavaScript string in both directions for exports, and into JavaScript functions; the interop test checks UTF-8 text, empty text and a callback |
| Slices of numbers across the boundary (`int[]`, `double[]` ...) | Tested and functional | Section 5: a typed array or a plain array into an export (copied into the heap, a typed array gets the changes back), a typed array over the memory into a JavaScript function; the interop test checks `int[]`, `double[]` changed in place, `const unsigned char[]` and a JavaScript function filling a slice |
| Structs across the boundary | Tested and functional | Section 5: a struct in C's layout is a JavaScript object, as a parameter and as a result, for exports and for JavaScript functions; the interop test checks nested structs, an array field, bool, a 64-bit field, missing fields, a struct result and a JavaScript function taking and giving one |
| async/await as JavaScript promises | Not implemented | |
| Threads (okay.thread, okay.sync, okay.async's workers) | Tested and functional | Section 4a: Web Workers on one shared memory, wasm atomics, futex waits through `Atomics.wait`; every thread and async test program that needs no files or sockets gives the native output. The page must be cross-origin isolated |
| SIMD vectors (`f32x4`, `i8x16` ...) | Tested and functional | wasm SIMD128; what it lacks (8-bit multiply, 64-bit minimum, maximum and unsigned compares, 64-bit conversions) is done lane by lane, as on x86-64 for what SSE2 lacks; the four SIMD test programs and `raster_bench` give the native output |
| Random numbers from the browser (`crypto.getRandomValues`) | Not implemented | okay.random needs a seed from the program today, as on native |
| The page: DOM elements, events, timers, frame calls (`okay.web`) | Tested and functional | Section 5a; one page test in headless Chromium (clicks, typing, a timer, frame calls, classes, the title) |
| Browser storage (`localStorage` through `okay.web`) | Tested and functional | Text under a key; the page test reads it back |
| HTTP requests from a page (`fetch`) | Tested and functional | Section 7b: okay.http's and okay.https's Send, Get and Post through the page's fetch while main waits (JSPI or `--no-jspi`); `tests/wasm/fetch/` (GET, POST with a field and a body, a 404, another origin through CORS, a closed port), in Chromium with and without JSPI |
| WebSockets, IndexedDB | Not implemented | |
| A reference web application (mandate section 16) | Tested and functional | `examples/okayscript_web/todo/`: a to-do list (add, done, delete, filters, kept across reloads), all OkayScript; its test clicks and types through it in headless Chromium. Client side only: no server part yet (a full-stack one needs fetch) |
| Tree shaking | Partially implemented | Unreached functions are dropped (the native executable's pruning, with the exports as roots); unreached data is not yet |
| Size and speed measured | Tested and functional | Section 7: modules about 60% of the native size; about 1.2x to 5x the native time, 1.8x in the middle |

## 2. Audit: what the wasm32 target is built on

- **OkayCodegen's IR** (`tools/okaycodegen/ir/ir.hpp`) is a three-address form with blocks and one 64-bit value per
  virtual register; floats are their IEEE 754 bits in those registers (a float in the low 32 bits). The front end
  (`okayscript/native/src/Lower.cpp`) has already placed every call's arguments by class (integer, float) and lays out
  structs with 8-byte pointers. The x86-64 and AArch64 back ends turn that into machine code; the wasm32 back end is a
  third one beside them and changes nothing they do.
- **The OS layer**: the standard library reaches the operating system only through `okay.arch.linux_x64`'s system calls
  with Linux x86-64 numbers (`okayscript/native/src/Target.cpp`, the one table). windows-x64 turns each into a call of
  the compiler's own function; wasm32 turns each into a call of the import `env.syscall(number, a, b, c, d, e, f)`,
  which the loader answers. So okay.os, okay.mem, okay.time and the rest need no browser copy: the layer file for
  wasm32 is the Linux one (`okay/os/linux.okay`), and what a browser cannot do answers ENOSYS (-38), which the library
  already reports as an IoError.
- **`--freestanding`** (design note 123) builds with no OS layer at all; it is not offered for wasm32 yet (the loader is
  the OS layer there).
- **Build constants**: `when os == web` and `when arch == wasm32` select wasm32 code (`os` and `arch` print `web` and
  `wasm32`); the script VM accepts the same values.

## 3. How the IR maps to WebAssembly

From the WebAssembly Core Specification 2.0 (binary format, validation) in our own code; the instructions used are the
MVP set plus sign extension, saturating truncation and multiple results, which every current browser has.

| IR | wasm32 |
|---|---|
| A value (virtual register) | An `i64` local. Values whose live intervals do not overlap share one local (the register allocator's intervals; fewer locals make smaller frames, so deep recursion fits the browser's stack) |
| Float operation | Its operands reinterpreted as `f32`/`f64`, the result back to its bits |
| Load, store | The 64-bit address wrapped to the 32-bit memory offset; widths and sign as the IR says |
| `Local` slot | A frame on a stack in linear memory: global 0 is its pointer, which grows down from 8 MiB + 1 KiB |
| Data (globals) | Laid out after the stack, 8- or 16-byte aligned; addresses of functions in data are table indexes |
| A function | `(i64 × integer parameters, i64 × float parameters) → (i64, i64)`: the result and the second result |
| A function's address | Its index in the table (0 is null); every call through a function value has one type (the most integer and float arguments any such call or function has), and each table entry is a small forwarding function, so a closure called with an argument its function does not read still works |
| Blocks and branches | Blocks in reverse postorder; `block` and `loop` from the dominator tree as in Ramsey's "Beyond Relooper" (ICFP 2022); `br_table` for a switch. A graph that is not reducible runs through a dispatch loop (a block number and a `br_table`) |
| System call | `call env.syscall` |
| Atomics, thread pointer | Plain loads and stores (one thread); the thread pointer is global 1 |
| Vector (SIMD) operation | A `v128` local per vector value; the SIMD128 instruction of the lane shape, or the lanes one at a time where SIMD128 has none; float minimum and maximum through `pmin`/`pmax` with the operands swapped, which is exactly the IR's `a < b ? a : b` |
| x86 feature tests (cpuid) | 0: no feature, so the plain code runs |
| Integer → float, float → integer | The same results as x86-64, also outside the range (the most negative number), so every target prints the same |
| `export "C"`, `extern "C"` | A wrapper of the JavaScript-facing type for each export, an adapter for each import (below) |

Memory: `[0, 1024)` is never given out (0 stays the null address), then the stack (8 MiB), then the data. The heap
(okay.mem) asks for pages with mmap, which the loader answers by growing the memory; freed pages are kept (wasm memory
does not shrink).

## 4. The loader (`okayscript/native/src/web/okay_loader.js`)

Written beside the module as `prog.js`, an ES module: `runOkayScript(url, options)` runs main and gives its exit code;
`loadOkayScript(url, options)` gives `{ exports, memory, run(), readString(at, length) }`. Options: `stdout`/`stderr`
(given each line), `output(fd, bytes)` (every write as it comes), `args` and `env` (laid out as the Linux start code
does, so `os.Args()` and `os.Env()` work), `stdin`, and `imports` (the program's `extern "C"` functions).

System calls it answers: read (standard input only, from `options.stdin`), write, writev, close, getpid, exit and
exit_group (an `OkayExit` thrown to leave the module), mmap (anonymous only), munmap, mprotect, sched_yield, futex (one
thread), clock_gettime (`performance.now`, `timeOrigin` for Unix time), nanosleep (a timer with JSPI, below; else a busy
wait: a page's main thread cannot block), getcwd ("/"), sched_getaffinity (one CPU). Everything else: ENOSYS.

**Calls that wait (JSPI).** OkayCodegen sends the system calls that can wait (read, nanosleep, accept, connect,
sendto, recvfrom, epoll_wait, epoll_pwait, poll, and any call whose number is not a constant) to a second import,
`env.syscall_wait`, of the same type as `env.syscall`. Where the browser has JSPI (the WebAssembly JavaScript Promise
Integration proposal: `WebAssembly.Suspending` and `WebAssembly.promising`; Chromium has it), the loader makes that
import suspending and runs `_start` through `promising`: a sleep becomes a `setTimeout`, and `options.stdin` may answer
with a Promise; main waits and the page goes on running (its timers, events and okay.web handlers). `run()` then gives a
Promise. Only main suspends: a handler or an exported function called while main waits runs to its end and does its
waiting calls the old way (a busy wait). Without JSPI, `env.syscall_wait` is `env.syscall`. In a thread worker it is
always `env.syscall` (a worker may block). Test: `tests/wasm/wait/` (a sleep and two lines of input given 50 ms apart
as Promises; the page's 10 ms timer must keep running).

## 4b. Waiting without JSPI (`--no-jspi`)

Supabase's Edge Runtime 1.79.1 (V8 11.6) has no JSPI, so a call that waits cannot suspend the module there. `okayscript
build --target wasm32 --no-jspi` (WasmOptions::unwind) builds the module so that it can stop and go on by itself: the
technique of Alon Zakai's "Asyncify" ("Pause and Resume WebAssembly with Binaryen's Asyncify", 2019), done in our own
code on OkayCodegen's IR (no Binaryen).

- **Which functions:** those that can reach a call that waits (a system call that can wait, a JavaScript import named
  `..._wait`, one of these functions, or a call through a function value that can reach one: a function of the table
  that takes no more integer registers than the call gives (a plain function made a value is called with the
  closure's environment as one more, which it does not read) and the same float registers), found by a fixed point over the call graph. Only these change; the rest are built as before.
- **The rewrite** (`unwindable` in `wasm/module.cpp`): after each call that can wait, an unwind check; the rest of the
  block in a block of its own; per such call a resume block (the call again, its check, then on); and a new entry
  that, while rewinding, switches on the saved call number to the resume block. The structurer handles the new edges
  (a graph made irreducible runs through the dispatch loop).
- **Unwinding:** the module's global `__okay_async_state` is 0 running, 1 unwinding, 2 rewinding. A check that finds 1
  puts the call's number in a local and branches out of a block around the body to the function's one save: every
  wasm local of the values (shared between values whose lives do not overlap, as in every function: what is live at
  the stop is in its own local then, and the waiting call's arguments live on to its resume block), the frame base and saved stack pointer, then the call's
  number, pushed onto the unwind buffer (`[kUnwindCur]` and `[kUnwindEnd]`, i32s at 992 and 996; a full buffer is a
  trap); then it returns. The stack pointer is left as it is, so the frames' memory stays.
- **Rewinding:** a function entered while the state is 2 pops its frame instead of running its prologue, and the entry
  goes to the resume block, which calls on down. The call that waited is called again; the loader gives it the result
  and sets the state to 0, and everything goes on.
- **The loader:** a waiting import starts its Promise, sets 1 and returns a zero; `drive` runs main or a `waiting` export
  again and again: after each return with state 1 it awaits the Promise, sets 2 and calls the same function again.
  `_start` skips the initializers when rewinding; an export's string arguments are copied in once and freed at the
  very end. The buffer is 1 MiB, taken from the loader's memory at load.
- **Cost:** first OpenWar's server was 1.13 MB instead of 0.69 MB (about 1.6 times), with every value in its own local
  in the waiting functions, every function value counted as waiting once one in the table was, and the buffer's
  address read again for each value saved. With locals shared, calls through function values matched by their
  registers, and the frame's address kept in a local (2026-12-12), the Notes example's server is 718 KB instead of
  626 KB with JSPI (was 855 KB: the extra size down from 229 KB to 92 KB, 1.15 times instead of 1.37). What is left is
  mostly the resume block and the check of each call that can wait. OpenWar's server not measured again here.
- **Tests:** `run_wasm.sh` `nojspi` builds wait, net, edge, tls, fetch and crypto with `--no-threads --no-jspi` and runs them on
  pages whose WebAssembly.Suspending and promising are removed (`OKAY_TEST_NO_JSPI`, `browser_page.js`): all pass.
  By hand: OpenWar's real server, built this way, on such a page, against a throwaway local PostgreSQL 16 with
  SCRAM-SHA-256: /healthz 200, and 200 again after the database restarted. `run_wasm.sh` `node` also runs the wait and
  crypto programs built this way in plain Node 22, which has no JSPI at all.
- **On Supabase (2026-12-12, run by the OpenWar session):** OpenWar's server built `--no-threads --no-jspi` runs as an
  Edge Function on Supabase Edge Runtime 1.79.1: /healthz 200 in 0.3 s, GET /api/regions 200, POST /api/guest 200 (a new
  player), GET /api/me 200, against Supabase's PostgreSQL through its session pooler with TLS (Deno.startTls) and
  SCRAM-SHA-256, no extra CA. One loader bug found there and fixed: the runtime has no `performance.timeOrigin`, so the
  wall clock was NaN; the loader now falls back to `Date.now() - performance.now()` (test: `node`, which removes
  timeOrigin before the loader loads).
- **Clear failures on the wrong build:** a module built for threads on a host without shared memory fails with "build
  the program with --no-threads"; a module that waits through JSPI on a host without it gets a warning naming
  `--no-jspi`.

## 4a. Threads

`--no-threads` (WasmOptions::threads off) builds a one-thread module even when the code can start threads: plain memory,
no `env.thread_start`, atomics as plain loads and stores, and `__okay_thread_start` gives -11 (EAGAIN), which the
program sees as a failed spawn. For hosts that refuse shared WebAssembly memory: Supabase's Edge Runtime 1.79.1 (Deno
2.1.4-compatible, V8 11.6) does ("Creating a shared memory is not supported", found by OpenWar's first deploy,
2026-12-12), and every program that imports okay.net reaches the async reactor's thread. Test: `tests/wasm/run_wasm.sh`
`nothreads` (the socket test built this way: no memory import, every check passes).

A program that starts threads (its code calls `__okay_thread_start`) is built differently: its memory is imported and
shared (`env.memory`, up to 1 GiB; the custom section `okay.threads` gives the starting size), its data is passive and
written once by `_start` (`memory.init`, `data.drop`), so a thread's instantiation of the same module does not write it
again, the IR's atomics are the threads proposal's atomic instructions, and the module imports `env.thread_start` and
exports `__okay_thread_entry(stack top, entry, argument)`.

`runOkayScript` runs such a program in Web Workers, since a page's own thread may not block: one worker runs main, and
each `thread_start` asks the page for one more worker, which instantiates the same module on the same memory and calls
`__okay_thread_entry`. The thread pointer and the stack pointer are each instance's own globals. Futex waits and wakes
are `Atomics.wait` and `Atomics.notify` on the memory; a thread's exit clears its tid word and wakes the joiner, as
clone(2)'s clear-child-tid does; the heap's next address is one shared word (1008) moved with `Atomics.add`. What the
workers print goes to the page in messages. The page must be cross-origin isolated (served with
`Cross-Origin-Opener-Policy: same-origin` and `Cross-Origin-Embedder-Policy: require-corp`, from https or localhost),
which shared memory needs. A threaded program cannot use `okay.web` or `loadOkayScript`'s exports (they need the page's
own thread).

## 5. JavaScript interop

On wasm32 the program file's `export "C"` functions are the module's exports and its `extern "C"` functions are
JavaScript functions the page gives in `options.imports`. Each crosses as one value per parameter: whole numbers of
32 bits or fewer, bool, char, plain enums and pointers are JavaScript numbers; `long` and `unsigned long` are BigInts;
`float` and `double` are numbers. A `string_view` crosses as its
address and length (System V puts the two in two integer registers, so the IR has two integer values): the module
lists each boundary function's kinds in its `okay.js` custom section, and the loader turns the pair into a JavaScript
string for a JavaScript function, copies a JavaScript string into the program's heap (the exported `okay.mem.Alloc`
and `Free`, as `__okay_alloc`/`__okay_free`) for an export's call and frees it after, and reads an export's
`string_view` result. A JavaScript function may not give back a `string_view` (nothing would own its bytes). A slice of
numbers crosses the same way, as its address and item count, with the element's letter in the custom section (b/B, h/H,
w/W, l/L for 8, 16, 32 and 64-bit signed and unsigned, F and D for float and double): the loader copies a typed array or
plain array into the heap for an export's call and copies the program's changes back into a typed array after it; a
JavaScript function gets a typed array view over the memory (a copy when the address is not aligned for the element). A
struct in C's layout (kind 'S') crosses by its address on wasm32 whatever its size (Lower.cpp PlanCCall's byAddress:
the boundary is only the loader's, so System V's registers for small structs do not matter), and a struct result
through a hidden first address that comes back; the module's `okay.structs` section gives each struct's size and fields
(name, kind, offset, array count), and the loader writes a JavaScript object into a heap copy for an export, reads a
struct result back into a new object, gives a JavaScript function an object read from the program's copy and writes
the object it gives back. A slice of anything else, a slice result, `string` or class object is refused at compile time (OS2264), as are more than six parameters and C's
`...`. The back end makes the JavaScript-facing function for each and moves the values
to and from the IR's form. Tested by `tests/wasm/interop/` (calls both ways, 32- and 64-bit numbers, floats, bool, a
callback from an export into JavaScript).

## 5a. The page (`okay.web`)

`okayscript/okay/web.okay`, for `--target wasm32` only (OS2265 refuses the import elsewhere). Each function is a
JavaScript function of the loader (`okay_web_*`, `webImports` in the loader) that the module imports like any
`extern "C"`; text goes in as an address and a length and comes back in two steps (the loader says its length, the
library allocates and asks for the bytes). An element is a small number the loader maps to the page's object.

A handler is a `() => void` given with `own`: its two words (code, captures) are moved to a heap block that is never
freed, and the loader calls it through the module's table (the code word is the table index; a `() => void` takes its
captures as its one integer argument; the other arguments of the table's one call type are 0). `web.Run()` throws a
JavaScript value the loader's `run()` catches: main ends there without its cleanup (which would free what the
handlers use), and `run()` gives `null`. A panic or exit in a handler ends the program; the loader stops calling
handlers and tells `options.onExit`.

Inside a handler, `EventTarget`, `EventKey` and `PreventDefault` read and stop the event (the loader keeps the event
being handled). Not yet: the mouse position and other event details, removing a handler, fetch and WebSockets
(need async as promises), drawing (canvas, WebGL), forms beyond `Value`.

## 6. Tests

- `okayscript/native/tests/wasm/run_wasm.sh <okayscript> <check_wasm>`: builds every program of `tests/both/agree`,
  `tests/both/panic` and `tests/run` for wasm32, validates each with `check_wasm`, runs them all in headless Chromium
  (`browser_run.js`, through the Playwright driver the container has) and compares standard output, standard error
  (without the "  at" trace lines) and the exit code with the native expectations; `NAME.out.wasm32` holds the answer
  where the target shows (`os`, `arch`). `expect_fail.txt` lists the programs known not to work yet, with the reason;
  a listed program that starts passing is reported, so the list only shrinks.
- `tests/wasm/ir_programs.cpp` with `ir_run.js`: the back end on hand-written IR, 5,801 calls checked in Chromium: a
  loop with two ways in (the dispatch loop), a switch whose index wraps, the branch-free select, and every bit
  operation and overflow test (signed, unsigned, both rotate widths) against the IR's own constant folding (`foldBit`).
- `tests/wasm/interop/run_interop.js`: the JavaScript interop test.
- `tests/wasm/web/run_todo.js`: the reference application `examples/okayscript_web/todo/` with its own `index.html`:
  items added with Enter and the button, HTML typed in staying text, one marked done, one deleted, the filters, then a
  reload that brings everything back from the page's storage.
- `tests/wasm/web/run_web.js`: `okay.web` on a page: three clicks, typing into a field, a timer, frame calls, a class,
  the title and the page's storage, all checked in the DOM after the program set them up and called `web.Run()`.
- `okayscript/native/build.sh --test` runs both when `node` and the Playwright driver are there, and says it skipped
  them otherwise.

## 7. Size and speed

Measured on 2026-12-12 with `okayscript/native/tests/wasm/measure.sh`: every benchmark of `tests/compare` (threads
left out) built with `--release` for linux-x64 and for wasm32, the native program timed here (best of 3, wall clock,
process start included), the module run in the container's headless Chromium (the time of the run, after the module is
compiled; V8 starts with its baseline compiler and moves hot functions to its optimizing one while the run goes;
measured before the test runner moved to `runOkayScript`, whose time also counts compiling the module). One
machine, one run each: the times move by 10 to 30% from run to run. Every output was byte for byte the native one.
`raster_bench` (SIMD vectors) was measured once SIMD128 was mapped: 350,400 bytes native, 53,155 wasm; about 1.1 s
native, 1.37 s wasm (1.2x), the same output.

| Benchmark | native bytes | wasm bytes | native ms | wasm ms | wasm / native |
|---|---|---|---|---|---|
| crc_bench | 72832 | 46028 | 110.9 | 150.3 | 1.36 |
| derive_bench | 118024 | 62989 | 190.9 | 278.3 | 1.46 |
| dispatch_bench | 79768 | 48416 | 58.3 | 157.9 | 2.71 |
| json_bench | 316248 | 160477 | 152.5 | 273.9 | 1.80 |
| json_typed_bench | 346192 | 172944 | 100.0 | 197.9 | 1.98 |
| lexer_bench | 84744 | 50531 | 86.3 | 161.6 | 1.87 |
| list_bench | 83568 | 49768 | 104.5 | 122.4 | 1.17 |
| map_bench | 85568 | 50489 | 180.4 | 391.0 | 2.17 |
| matmul_bench | 76112 | 47100 | 74.5 | 377.0 | 5.06 |
| noise_bench | 59176 | 38408 | 111.9 | 200.3 | 1.79 |
| particles_bench | 76704 | 47139 | 78.1 | 195.1 | 2.50 |
| query_bench | 92624 | 53475 | 583.7 | 1039.9 | 1.78 |
| scene_bench | 93752 | 57921 | 73.2 | 92.5 | 1.26 |
| string_bench | 87192 | 51619 | 25.1 | 95.1 | 3.79 |
| text_bench | 122832 | 67585 | 101.9 | 230.9 | 2.27 |
| vec3_bench | 59520 | 38060 | 25.3 | 36.3 | 1.43 |

A module is about 55 to 65% of the native program's size (no ELF headers, unwind or debug sections; the code is
denser). The middle of the speed ratios is about 1.8x native. Before values used only as floats got float locals, the
float-heavy benchmarks were much slower (vec3 4.3x, particles 3.6x). What is still slow: matmul (5x; its inner loop's
addresses are 64-bit values wrapped to 32 bits at every access, and the bounds checks stay), string and dispatch (calls
through function values go through a forwarding function). These are the next speed items; the native compiler's speed
target (rule 2b) is for native code and is not changed by this target.

### 7.1 Loops moved out of the functions that run once (2026-12-12)

V8 compiles a WebAssembly function first with its quick baseline compiler (Liftoff) and moves it to its optimizing
compiler (TurboFan) for its *next* call; a loop that is running keeps the code it started in (V8 has no on-stack
replacement for WebAssembly). So the loops of `main`, which is called once, never ran optimized: in Node, matmul_bench
took 333 ms as built, 111 ms with V8's optimizing compiler forced (`--no-liftoff`) and 283 ms with only the baseline
one; string_bench 77 against 36 ms, particles 160 against 88.

OkayCodegen's wasm32 back end now moves each outermost loop of the entry function, and of each function it calls once
outside its loops (and so on; never a function whose address is taken), into a function of its own (`main$loop0` ...,
`outlineOnceLoops` in `wasm/module.cpp`). The values the loop reads at its header go to a frame area of the caller
before the call (with the frame addresses the loop takes, worked out once before it); the values live after a way out
come back the same way; the result says which way out was taken. The moved function counts the turns of every loop in
it and gives control back at its outer loop's back edge after 50,000 (`kLoopTurns`), with the values saved; the caller
calls it again, and from the second call on it runs optimized. Loops with SIMD vectors stay. A panic's trace prints
the moved loop as its own function (the loader folds `main$loop1` into `main`; test `panic/trace_loop.okay`).

Checks: `run_wasm.sh` (733 programs, every output the native one), the same with every program built `--no-jspi`, and
both again with `OKAY_WASM_LOOP_TURNS=3`, which makes every moved loop give control back every three turns: all pass.

Measured with `measure.sh` in headless Chromium, before and after, one run each on a shared machine (times move by
10 to 30%; the native times are from the later run). Same output as native on all 18. Geometric mean of the wasm
times: 0.72 of before; wasm against native: 2.06x before, 1.52x after.

| Benchmark | wasm ms before | wasm ms after | native ms | wasm / native after | wasm bytes before | wasm bytes after |
|---|---|---|---|---|---|---|
| crc_bench | 175 | 144 | 93 | 1.54 | 46369 | 48320 |
| derive_bench | 333 | 219 | 163 | 1.35 | 63414 | 66764 |
| dispatch_bench | 143 | 71 | 56 | 1.27 | 48817 | 50574 |
| float_bench | 211 | 136 | 156 | 0.88 | 35442 | 35889 |
| json_bench | 246 | 213 | 151 | 1.42 | 161254 | 165514 |
| json_typed_bench | 229 | 174 | 91 | 1.91 | 173785 | 177393 |
| lexer_bench | 154 | 100 | 73 | 1.37 | 50880 | 52212 |
| list_bench | 113 | 105 | 88 | 1.19 | 50145 | 52354 |
| map_bench | 498 | 268 | 179 | 1.50 | 50838 | 54861 |
| matmul_bench | 326 | 129 | 67 | 1.94 | 47445 | 49680 |
| noise_bench | 170 | 154 | 95 | 1.62 | 38489 | 38850 |
| particles_bench | 167 | 113 | 63 | 1.81 | 47496 | 49357 |
| query_bench | 1199 | 893 | 534 | 1.67 | 53860 | 57933 |
| raster_bench | 1265 | 1255 | 1053 | 1.19 | 53372 | 55755 |
| scene_bench | 109 | 144 | 50 | 2.91 | 58314 | 61253 |
| string_bench | 83 | 51 | 23 | 2.19 | 51980 | 54667 |
| text_bench | 213 | 147 | 90 | 1.64 | 68018 | 71819 |
| vec3_bench | 37 | 24 | 23 | 1.04 | 38158 | 39732 |

Then (same day) a compare whose only reader is the branch right after it is tested by the branch directly instead of
widened to a 64-bit 0 or 1 in a local (`fused_`, `condition` in FuncWriter): matmul's code section about 11% smaller,
117 to 90 ms in Node (best of 7, alternating). measure.sh after both: geometric mean **1.27x native**, every
benchmark under 2x (matmul 1.80, json_typed 1.54, string 1.52), every output the native one.

Bulk memory (same day): okay.mem's `CopyBytes` and `MoveBytes` call `okay_wasm_memory_copy` on wasm32 for 64 bytes or
more, which OkayCodegen writes as one `memory.copy` (no import; shorter copies stay a loop, since `memory.copy` is a
call into the engine). A 1 MiB copy loop: about 24 to 14 ms in Node; string_bench 29.5 to 27.3 ms (best of 7); the
other benchmarks' copies are short, within noise.

Before that change, still slowest: scene_bench and string_bench (about 2 to 3x native in this run), matmul (1.9x: 64-bit addresses wrapped
to 32 bits at each access), json_typed. Next: fewer frame-memory values (locals instead), `br_table` for dense switches
(OkayCodegen's Switch already is one), bulk memory (`memory.copy`, `memory.fill`) for copies, and SIMD128 where the x86-64
back end vectorises.

## 7a. Server-side wasm: Supabase Edge Functions (Deno) — Planned

Asked for on 2026-12-12 for OpenWar, which the owner wants hosted only on Supabase. Its OkayScript game logic would run
as Supabase Edge Functions, which run on Deno and can load WebAssembly. Nothing of this is built yet.

- **The same module, another host.** The wasm32 module stays as it is. A Deno host is a second loader. It answers the
  same `env.syscall` numbers as the browser loader does, sharing `makeSyscall`, and it exports a request handler
  instead of running `main` once.
- **What the host must give that a page does not:**
  - random numbers, from `crypto.getRandomValues` (also wanted in the browser);
  - TCP, through `Deno.connect`;
  - TLS, through Deno's own `Deno.connectTls`. Under CLAUDE.md rule 5c, TLS is the platform's, never written by us;
  - wall and monotonic time, which the browser loader already answers.
- **Async as promises.** Deno's sockets, `fetch` and the database client all answer with promises. OkayScript's
  `async`/`await` needs a way to wait on a JavaScript promise. This is the same piece the browser needs for `fetch`.
- **Done so far (on top of #1753):**
  - The calls that wait go through `env.syscall_wait`, which suspends main on a Promise where JSPI exists (section 4,
    tested in Chromium).
  - **TCP sockets** in the loader (`makeSockets`): socket, connect (blocking, and non-blocking with EINPROGRESS for
    `net.ConnectTimeout`), bind, listen, accept4, sendto, recvfrom, ppoll, fcntl (O_NONBLOCK), getsockopt (SO_ERROR),
    setsockopt (accepted), getsockname, getpeername, shutdown, close. They go through a provider shaped like Deno's own
    API (`connect`, `listen`, a connection's `read`, `write`, `closeWrite`, `close`); `options.net` gives one, and under
    Deno the loader uses `Deno` itself. Writes are queued and sent in order, like a kernel's send buffer (a failure is
    reported by the next call). No UDP (EPROTONOSUPPORT) and no epoll yet (`net.Poller` and the async reactor).
  - **Name lookup:** `net.Lookup` (and `ConnectHost`) on wasm32 calls the loader's `okay_net_lookup`, which asks the
    provider's `resolveDns` (Deno.resolveDns) for A and AAAA records while main waits (a suspending import) and gives
    the addresses as text; a browser has no lookup (NotFound). Tested in `tests/wasm/net/` with a test provider.
  - **Exports that wait:** `prog.waiting.Name(...)` calls an exported function through `WebAssembly.promising`, so it
    may sleep and use sockets; it gives a Promise. Such calls and main take turns (one stack), so a server handles one
    request at a time per module instance.
  - **A module built for threads runs on one thread** in `loadOkayScript`: it is given its shared memory, and starting a
    thread fails with EAGAIN. (`okay.net` reaches the async reactor's thread, so every program that imports it is
    built for threads.)
  - Test: `tests/wasm/net/` in Chromium, the provider bridged to real TCP sockets of the test's Node process: a client
    of an echo server, `net.ConnectTimeout`, a refused connection ("connection refused"), a server's listen and accept,
    and an exported function that connects and reads.
  - Unverified on Deno: Deno is not in this container. Deno has JSPI (it is V8, the same engine as Chromium), and its
    `Deno.connect` and `Deno.listen` are what the provider follows, but this has not been run there.
  - **The Edge Function entry** (`requestListener`, `serveOkayScript` in the loader): a server program stays as it is on
    a machine (`net.Listen`, then `http.Serve`, one connection at a time); its listener's connections are the
    requests. Each Fetch API `Request` is written to a connection as an HTTP/1.1 message with `Connection: close`, and
    what the program writes back is read as the response (Content-Length, chunked, or up to the close) and given as a
    `Response`. An Edge Function is then
    `Deno.serve(await serveOkayScript(new URL("./server.wasm", import.meta.url), { env: Deno.env.toObject() }))`.
    Requests are answered one at a time. When the program ends (main returns, it exits or it panics), the request in
    progress and every later one get 503 with the exit code, at once. Test: `tests/wasm/edge/` in Chromium (a GET with
    a query, a POST body and a response field, a 404, three requests at once, the program ending mid-request).
  - **okay.crypto and okay.tls** (merged with #1757) have wasm32 paths in their own files, the same API on every
    target: Sha1/256/512, HMAC-SHA-256/512 and PBKDF2-HMAC-SHA-256 through Web Crypto (one import, `okay_crypto_wait`;
    an empty HMAC or PBKDF2 key becomes a block of zeros, the same result under RFC 2104, since Web Crypto refuses empty
    keys), `Equal` by comparing HMACs under a random key, RandomBytes through getrandom; Argon2id, BLAKE2b, signatures
    and encryption throw `Unavailable` (libsodium only; the coordinator decided not to bring libsodium to wasm32 for
    now). `okay.tls`'s Connect and StartClient call `okay_tls_start_wait`, which swaps the loader socket's connection
    for the host's TLS one (`Deno.startTls`); the server side throws `Tls`. `okay.dylib` compiles on wasm32 and its
    Open fails (no shared libraries). Tests: `tests/wasm/crypto/` (the same bytes as libsodium and OpenSSL, public
    vectors among them) and `tests/wasm/tls/` (real TLS by the test's host with a test CA: a verified connection,
    STARTTLS, a wrong name refused).
  - **Where a call may wait:** a suspending import called outside `WebAssembly.promising` traps in V8 even when it does
    not suspend. So the module has a flag, the exported global `__okay_can_wait`, which the loader sets only while main
    or a `waiting` export runs; OkayCodegen guards every suspending call with it (system calls through a guard function
    that takes `env.syscall` when the flag is off, so a sleep waits in place; JavaScript imports named `..._wait`
    answer -38 when it is off). A plain export or an okay.web handler that sleeps therefore works (tested in
    `tests/wasm/wait/`); one that uses crypto, TLS or name lookup gets their "cannot wait here" error.
- **Left for OpenWar:** a one-thread way to run its server (its `main` hands connections to worker threads; here
  starting a thread fails, so it needs `http.Serve`-style serving when it has no workers: OpenWar-side, being done
  there), Deno-ready packaging (an Edge Function folder), and a first run on Deno itself.
- **Order (a follow-up PR after #1753):**
  1. random numbers (done: getrandom through `crypto.getRandomValues`);
  2. `async` as promises (the waiting half is done: `env.syscall_wait`);
  3. `fetch`;
  4. TCP and TLS through the Deno host;
  5. an Edge Function entry (request in, response out), tested under Deno.

## 7b. HTTP from a page (fetch)

A page has no sockets, so okay.http's `Send` (and `Get`, `Post`, and okay.https's three) asks the host first
(`http.SendByHost`). The loader has one fetch path (WHATWG Fetch Standard) for both of okay.http's forms in a page:
okay.web.fetch's `Send` (#1785: a handler runs with the answer, for code that cannot wait) and okay.http's `Send`, whose
import `okay_web_fetch_wait` waits in main. Both give the request as eight words (the address and length of the method,
the URL, the `name: value` field lines and the body), and both read the answer with the same imports
(`okay_web_answer_status`, `_part`, `_take`; `http.AnswerFromHost`). The waiting import answers -38 when the host has
sockets (Deno, `options.net`): there okay.http speaks HTTP/1.1 itself, so a server's tested behaviour does not change;
-110 after the time limit (`AbortSignal.timeout`); else the status, 0 when fetch failed (the network, a request the
browser refuses, or another origin that does not allow the page: fetch tells a page nothing more, so all are
`Net(Refused)`). What fetch does by itself and a socket does not: redirects are followed, `Host`, `Connection` and
`Content-Length` are the browser's, certificates are the browser's (`tls.ClientConfig` does not reach it), and a
cross-origin answer shows only the fields CORS exposes. The streamed calls (`Open`, `OpenGet`) are not through fetch
yet. Tested by `tests/wasm/fetch/` in Chromium, with and without JSPI, and okay.web.fetch by `tests/wasm/notes`.

## 8. What is next (in order)

1. Random numbers: done in the loader. getrandom(2) (number 318, added to the one table exactly as the
   `claude/okayscript-systems` branch adds it for `okay.crypto.RandomBytes`) is answered by `crypto.getRandomValues`;
   test `tests/wasm/random/`. Next: `okay.crypto`'s hashes, HMAC and PBKDF2 through Web Crypto (`crypto.subtle`, a
   Promise, so through JSPI) once that branch is merged, for PostgreSQL's SCRAM-SHA-256 login from an Edge Function;
   TLS through `Deno.connectTls`/`Deno.startTls` for `okay.tls`.
2. Async/await as promises (slices of numbers and structs across the JavaScript boundary are done: section 5).
3. Events with their details, WebSockets (fetch is done: section 7b), drawing (canvas), and a reference
   website and web application (mandate section 16).
4. Speed: 32-bit address arithmetic where the front end allows it (matmul), direct calls for function values whose
   target is known, tree shaking of data.
5. A stack trace on a panic: done (2026-12-12). core.okay calls the import `okay_wasm_trace` on wasm32 after the failed
   check's position, and the loader prints the WebAssembly frames of the engine's stack by the module's function names
   (its name section) as `  at <function>` lines, the panic machinery and the start code left out; lines and columns
   per frame would need a trace table (not done). Test: `run_wasm.sh` `trace` (three calls deep).

Sources for every new file: the WebAssembly Core Specification 2.0 and its JavaScript Interface specification; Ramsey,
"Beyond Relooper" (ICFP 2022); Cooper, Harvey and Kennedy, "A Simple, Fast Dominance Algorithm" (2001); Poletto and
Sarkar, "Linear Scan Register Allocation" (1999); the Linux man pages of the system calls the loader answers; the W3C
High Resolution Time specification. No code from Emscripten, wabt, Binaryen, LLVM or any other project.
