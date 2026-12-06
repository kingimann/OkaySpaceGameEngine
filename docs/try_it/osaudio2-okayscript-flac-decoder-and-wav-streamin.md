---
id: osaudio2
row: | osaudio2 | The engine's FLAC reader and WAV streaming written in OkayScript (ports; the engine still uses its C++) | `Tools\okayscript.exe run examples\okayscript_audio\audio_demo.okay` | New on `claude2/okayscript-port-audio-2`, not merged or released; tested on Linux (Windows code through stand-ins only); the comparison with the C++ cannot be run from a release |
---
## osaudio2. OkayScript FLAC decoder and WAV streaming ports (comparative, not switched on)

**What it is.** Two more pieces of the engine's sound code were written again in OkayScript, beside the C++: the FLAC
file reader (whole files, and the streaming reader that music playback uses, with seeking) and the WAV streaming reader
(it reads a long WAV a piece at a time instead of all at once). The engine still runs the C++ copies. Test programs run
both copies on the same files and show they give the same sound, bit for bit. Tracker row: "Audio" in
`docs/status/okayscript_migration.md`. This builds on `osaudio` (the WAV reader, effects and mixer ports).

**Steps (Windows, release or test build from the first release after this is merged).**
1. Open a Command Prompt in the folder with `OkaySpace.exe`.
2. Run `Tools\okayscript.exe run examples\okayscript_audio\audio_demo.okay`.
   It compiles the demo (with the port files the release puts beside it, now `flac.okay` too) and runs it.

**What you should see.** Exactly the lines in `examples\okayscript_audio\audio_demo.out`. The new lines come right
after `Cut file: result 4 (fmt chunk too short)`:
- `WAV stream: open 0, 8 frames`, then the same 8 samples read 3 at a time:
  `in pieces of 3: | 0.0000 0.5000 1.0000 | 0.5000 0.0000 -0.5000 | -1.0000 -0.2500`, then
  `after a seek to frame 2: 1.0000 0.5000 0.0000, now at frame 5`.
- A tiny FLAC file written into the demo byte by byte, decoded to the same samples:
  `FLAC: result 0 (0 is success), 1 channel, 8000 Hz, samples: 0.0000 0.5000 1.0000 0.5000 0.0000 -0.5000 -1.0000 -0.2500`.
- The same FLAC with one bit changed, refused because its checksum no longer matches:
  `FLAC with one bit flipped: result 7 (not a readable FLAC file)`.

**The comparison with the C++ (not in the release).** It needs a C++ compiler, so a release cannot run it. It runs in
GitHub's `okaycodegen-run` workflow on a real Windows machine (job "Windows", the interop programs `flac_compare.exe`
and `wav_compare.exe`); every line must end in `0 differ` and the last line must say `identical`. On Linux:
`bash okayscript/native/build.sh`, then
`OKAY_INTEROP_NAMES="flac_compare wav_compare" bash okayscript/native/tests/run_interop.sh $PWD/okayscript/native/build/okayscript`.

**Status.** Verified here on Linux: the demo and the two comparisons (6,000 made-up FLAC files with 18.6 million
samples, 1,238 FLAC streams with 37,140 reads and seeks; 4,620 WAV streams with 110,880 reads and seeks: 0
differences). See the tracker row for which builds (Linux objects, shared library, Windows code through our stand-ins
of the Windows calls) were run. Unverified: a real Windows run of the demo and of the comparison programs, real FLAC
files from other encoders (the test makes its own from the format specification), and the release packaging step that
copies `flac.okay` beside the demo (not run end to end).
