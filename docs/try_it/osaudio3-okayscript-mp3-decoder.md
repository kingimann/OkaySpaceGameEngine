---
id: osaudio3
row: | osaudio3 | The engine's MP3 reader written in OkayScript (a port; the engine still uses its C++) | `Tools\okayscript.exe run examples\okayscript_audio\audio_demo.okay` | New on `claude2/okayscript-port-audio-3`, not merged or released; tested on Linux (Windows code through stand-ins only); the comparison with the C++ cannot be run from a release |
---
## osaudio3. OkayScript MP3 decoder port (comparative, not switched on)

**What it is.** The engine's MP3 file reader was written again in OkayScript, beside the C++: whole files, and the
streaming reader that music playback uses, with seeking and the LAME "gapless" trim. The engine still runs the C++
copy. Test programs run both copies on the same files and show they give the same sound, bit for bit. Tracker row:
"Audio" in `docs/status/okayscript_migration.md`. This builds on `osaudio` and `osaudio2`.

**Steps (Windows, release or test build from the first release after this is merged).**
1. Open a Command Prompt in the folder with `OkaySpace.exe`.
2. Run `Tools\okayscript.exe run examples\okayscript_audio\audio_demo.okay`.
   It compiles the demo (with the port files the release puts beside it, now `mp3.okay` too) and runs it.

**What you should see.** Exactly the lines in `examples\okayscript_audio\audio_demo.out`. The new lines come right
after `FLAC with one bit flipped: result 7 (not a readable FLAC file)`:
- A tiny MP3 (4 frames, 288 bytes) written into the demo, decoded:
  `MP3: result 0 (0 is success), 1 channel, 8000 Hz, 4 frames, 2304 samples` and
  `loudest sample 0.780092 at 922`.
- The same file as a stream: `MP3 stream: open 0, 2304 frames of 576 samples`, then
  `after a seek to sample 1730: -0.302944 -0.302305 -0.301647 -0.300998 (4 read)`.
- The file cut after 40 bytes, refused with the C++'s message:
  `MP3 cut after 40 bytes: result 1 (not a readable MP3 file)`.

**The comparison with the C++ (not in the release).** It needs a C++ compiler, so a release cannot run it. It runs in
GitHub's `okaycodegen-run` workflow on a real Windows machine (job "Windows", the interop program `mp3_compare.exe`;
`mp3_files_compare` reads the repository's MP3 files, so it runs on Linux only). Every line must end in `0 differ` and
the last line must say `identical`. On Linux: `bash okayscript/native/build.sh`, then
`OKAY_INTEROP_NAMES="mp3_compare mp3_files_compare" bash okayscript/native/tests/run_interop.sh $PWD/okayscript/native/build/okayscript`.

**Status.** Verified here on Linux: the demo and the two comparisons (1,500 made-up MP3 files and 454 streams; the 20
real MP3 files in `tests/data/audio/mp3` and 240 damaged copies, 311 streams: 0 differences). Unverified: a real
Windows run of the demo and of `mp3_compare.exe`, MP3 files from encoders other than LAME and the test's own writer,
and the release packaging step that copies `mp3.okay` beside the demo (not run end to end).
