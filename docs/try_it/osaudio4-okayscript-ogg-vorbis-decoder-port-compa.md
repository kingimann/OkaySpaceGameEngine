---
id: osaudio4
row: | osaudio4 | The engine's Ogg Vorbis reader written in OkayScript (a port; the engine still uses its C++) | `Tools\okayscript.exe run examples\okayscript_audio\audio_demo.okay` | New on `claude2/okayscript-port-audio-4`, not merged or released; tested on Linux (Windows code through stand-ins only); the comparison with the C++ cannot be run from a release |
---
## osaudio4. OkayScript Ogg Vorbis decoder port (comparative, not switched on)

**What it is.** The engine's Ogg Vorbis file reader was written again in OkayScript, beside the C++: whole files
(also chained files with several streams), and the streaming reader that music playback uses, with seeking. The engine
still runs the C++ copy. Test programs run both copies on the same files and show they give the same sound, bit for
bit. Tracker row: "Audio" in `docs/status/okayscript_migration.md`. This builds on `osaudio`, `osaudio2` and
`osaudio3`. The same change also fixes an MP3 bug: an MP3 with a long stretch of unreadable bytes (more than about
6.7 KB) used to stop at that point; now it plays on.

**Steps (Windows, release or test build from the first release after this is merged).**
1. Open a Command Prompt in the folder with `OkaySpace.exe`.
2. Run `Tools\okayscript.exe run examples\okayscript_audio\audio_demo.okay`.
   It compiles the demo (with the port files the release puts beside it, now `vorbis.okay` too) and runs it.

**What you should see.** Exactly the lines in `examples\okayscript_audio\audio_demo.out`. The new lines come right
after `MP3 cut after 40 bytes: result 1 (not a readable MP3 file)`:
- A tiny Ogg Vorbis file (234 bytes, mono, 8000 Hz) written into the demo, decoded:
  `Ogg Vorbis: result 0 (0 is success), 1 channel, 8000 Hz, 160 samples` and
  `loudest sample 1.181659 at 134` (Vorbis sound may go a little past 1.0; the mixer clamps it later).
- The same file as a stream: `Ogg Vorbis stream: open 0, 160 frames`, then
  `after a seek to sample 100: 0.079930 0.085019 0.083373 0.019463 (4 read)`.
- The file cut after 100 bytes, refused with the C++'s message:
  `Ogg Vorbis cut after 100 bytes: result 4 (Vorbis headers cut short)`.

**The comparison with the C++ (not in the release).** It needs a C++ compiler, so a release cannot run it. It runs in
GitHub's `okaycodegen-run` workflow on a real Windows machine (job "Windows", the interop program
`vorbis_compare.exe`; `vorbis_files_compare` reads the repository's Ogg files, so it runs on Linux only). Every line
must end in `0 differ` and the last line must say `identical`. On Linux: `bash okayscript/native/build.sh`, then
`OKAY_INTEROP_NAMES="vorbis_compare vorbis_files_compare" bash okayscript/native/tests/run_interop.sh $PWD/okayscript/native/build/okayscript`.

**Status.** Verified here on Linux: the demo and the two comparisons (1,500 made-up Ogg Vorbis files and 324
streams; the 31 real Ogg files in the repository and 372 damaged copies, 122 streams: 0 differences). Unverified: a
real Windows run of the demo and of `vorbis_compare.exe` (the C++ there uses the Windows C library's `cos`, `sin`,
`exp` and `atan`, which may differ in a last bit from ours), Vorbis files from encoders other than the ones in the
repository and the test's own writer, and the release packaging step that copies `vorbis.okay` beside the demo (not
run end to end).
