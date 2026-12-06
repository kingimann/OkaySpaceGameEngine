---
id: oslive
row: | oslive | The engine's live-stream layer (chat commands with cooldowns and limits, moderation, the viewer list, the event hub and the stream simulator) written in OkayScript (ports; the engine still uses its C++) | `Tools\okayscript.exe run examples\okayscript_stream\live_demo.okay` | New on `claude2/okayscript-port-optimize-4`, not merged or released; tested on Linux (Windows code through stand-ins only); the comparison with the C++ cannot be run from a release |
---
## oslive. OkayScript live-stream ports: commands, moderation, viewers, the hub and the simulator (comparative, not switched on)

**What it is.** The engine's live-stream code (the part that turns a Twitch, YouTube or Kick chat into game events) was
written again in OkayScript, beside the C++: cleaning chat text, reading `!commands`, cooldowns and rate limits,
ignored viewers and banned words, the list of viewers who joined and left, the hub that puts it all together, and the
stream simulator that plays a script of a pretend stream with no internet. The engine still runs the C++ copies. A
test program runs both copies on the same inputs and shows they give the same answers. Tracker row: "Streaming and
optimization" in `docs/status/okayscript_migration.md`; design note 88.

**Steps (Windows, release or test build from the first release after this is merged).**
1. Open a Command Prompt in the folder with `OkaySpace.exe`.
2. Run `Tools\okayscript.exe run examples\okayscript_stream\live_demo.okay`.
   It compiles the demo (with the port files the release puts beside it, and `engine\core\rng.okay` beside them) and
   runs it. Nothing goes on line.

**What you should see.** Exactly the lines in `examples\okayscript_stream\live_demo.out`:
- Text: a right-to-left mark and a bell character become spaces (`"hi there !"`); a long name is cut to 6 letters
  (`"Zoë th"`); `!Vote "red team" now` reads as `vote [red team] [now]`.
- `A broken script is refused: line 1: unknown event 'dance'`, then `The script queued 24 events.`
- Events every half second: the simulator connecting, viewers joining and chatting, `command:jump by bob` with
  `args [high]`; dave's message with the banned word shown as `(message hidden)`; `command:spawn` only for the
  moderator mia; a follow, a sub, a cheer of 100, a reward (`Hydrate Now`, 300), a raid of 42; a crowd of
  `viewer1`... voting; `paused` and `resumed`; the connection dropping (`error`, "network went away") and coming back;
  viewers leaving after 8 idle seconds.
- Dropped: alice's and carol's `jump` (cooldown), spambot's chat (ignored), dave's `spawn` (not permitted), a second
  vote too soon (viewer cooldown), bob's `jump` while paused. Then the 8 viewers still there.

**The comparison with the C++ (not in the release).** It needs a C++ compiler, so a release cannot run it. On Linux:
`okayscript/native/build.sh`, then
`OKAY_INTEROP_NAMES=live_compare bash okayscript/native/tests/run_interop.sh okayscript/native/build/okayscript`.
Every line must end in `0 differ` and the last line must say `identical`. It is not in the Windows job's run: the C++
reads script numbers with the C library's `strtod`, which may read some numbers another way on Windows.

**Status.** Verified here on Linux: the demo (debug, `--release`, and as Windows code through our stand-ins of the
Windows calls) and the comparison (189,713 text and parsing cases, 80,000 script numbers, 400 hubs with 100,000
operations and the whole state compared after each: 0 differences; as objects, as a shared library, `--release`, and
as Windows code through the stand-ins). Unverified: a real Windows run of the demo, the comparison on Windows, and the
release packaging step that copies the port files and `engine\core\rng.okay` beside the demo (not run end to end).
