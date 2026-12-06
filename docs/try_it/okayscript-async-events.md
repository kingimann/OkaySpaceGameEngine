---
id: async-events
row: | async-events | OkayScript `async`/`await` (tasks on a pool of worker threads in compiled programs, a scheduler of its own in scripts) and events (`event`, `emit`, `+=`, `-=`) | `Tools\okayscript.exe` with `examples\okayscript_async` | New on `claude2/okayscript-async-events`, not merged or released; tested on Linux (Windows programs through stand-ins only), the Windows steps are unverified |
---
## async-events. OkayScript async/await and events (design note 73, branch `claude2/okayscript-async-events`, not merged or released yet)

OkayScript has two new language features, in compiled programs (`okayscript run`) and in scripts (`okayscript
script`, the same VM the engine's scripts use):

- `async function` and `await`: work that waits (a delay, another task) runs as a **task**. In a compiled program the
  tasks run on a pool of worker threads (one per CPU), and a task that waits holds no thread. In a script they run one
  at a time on the script's own scheduler.
- **Events**: `event Died(..)` declares one, `+=` and `-=` add and remove handlers, `emit Died(..)` calls them in the
  order they were added. Removing or adding a handler while an event is being emitted is safe.

Guides: [Multithreading and Async](../wiki/okayscript/Multithreading-and-Async.md#async-and-await) and
[Structures and Objects](../wiki/okayscript/Structures-and-Objects.md#events-event-emit-subscribe-and-unsubscribe).

Open a Command Prompt in the folder where you unpacked the release (the one with `OkaySpace.exe`).

1. Tasks in a compiled program:
   `Tools\okayscript.exe run examples\okayscript_async\async_tasks.okay`
   You should see two lines: `5005000` (1,000 tasks each giving its number times ten, added up) and `-1` (a task that
   failed, its error turned into -1 by `catch`).
2. Events in a compiled program:
   `Tools\okayscript.exe run examples\okayscript_async\events.okay`
   You should see:
   ```
   Ada died (last hit 7)
   a second handler
   a second handler
   1
   first 1
   first 2
   added 2
   ```
   The last three lines show the rule: during the first emit, the first handler removes `Second` before it runs (so
   `second 1` never shows) and adds a new handler, which that emit does not call; the next emit calls it.
3. The same in a script (the script VM):
   `Tools\okayscript.exe script examples\okayscript_async\async_events_script.okay`
   You should see `a 0`, `b 0`, `a 1`, `b 1` (two tasks taking turns), `ab`, `caught: could not load`, then
   `died: orc`, `report orc`, `died: elf`.
4. A mistake is caught before the program runs: make a file `bad.okay` with the two lines
   `event Moved(int x, int y)` and `emit Moved(1)`, then `Tools\okayscript.exe run bad.okay`. You should see
   `error OS2221: this event takes 2 arguments ..., got 1`.

Verified: all of the above on Linux with the same programs (the native test suite on linux-x64, on linux-arm64 in
our simulator and on windows-x64 through stand-ins of the Windows calls; the VM tests `okayscript_cli_async_*`,
`okayscript_lang_language`). Unverified: a real Windows PC, and that the release copies `examples\okayscript_async`
(it is in `EXAMPLE_DIRS` of `scripts/build-windows-dist.sh`, not run here). Engine scripts: a task started by a
script in a scene runs only as far as it can when the script loads (the engine does not run script tasks each frame
yet).
