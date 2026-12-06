---
id: osaudio5
row: | osaudio5 | The engine's audio clip conversions written in OkayScript (a port; the engine still uses its C++) | `Tools\okayscript.exe run examples\okayscript_audio\audio_demo.okay` | New on `claude2/okayscript-port-audio-5`, not merged or released; tested on Linux (Windows code through stand-ins only); the comparison with the C++ cannot be run from a release |
---
## osaudio5. OkayScript audio clip conversions port (comparative, not switched on)

**What it is.** The engine's sound clip helpers were written again in OkayScript, beside the C++: making test tones
(sine, square, noise, silence), joining two channels into stereo, averaging stereo to mono, changing a clip's sample
rate, and the bytes of the 16-bit WAV file a clip saves as. The engine still runs the C++ copy. A test program runs
both copies on the same inputs and shows they give the same results, bit for bit. Tracker row: "Audio" in
`docs/status/okayscript_migration.md`. This builds on `osaudio` to `osaudio4`.

**Steps (Windows, release or test build from the first release after this is merged).**
1. Open a Command Prompt in the folder with `OkaySpace.exe`.
2. Run `Tools\okayscript.exe run examples\okayscript_audio\audio_demo.okay`.
   It compiles the demo (with the port files the release puts beside it, now `clip.okay` too) and runs it.

**What you should see.** Exactly the lines in `examples\okayscript_audio\audio_demo.out`. The new lines come right
after `Ogg Vorbis cut after 100 bytes: result 4 (Vorbis headers cut short)`:
- `Clip square, 8 frames, 0.0010 s: 0.50 0.50 0.50 0.50 -0.50 -0.50 -0.50 -0.50`
- `  sine: 0.000000 0.169369 0.318712 0.430371 0.491144 0.493844 0.438153 0.330656`
- The two as one stereo clip, then averaged to mono:
  `  stereo: 2 channels, 8 frames; averaged to mono: 0.250000 0.334684 0.409356 0.465186 -0.004428 -0.003078 -0.030923 -0.084672`
- The square at 12 kHz (12 frames, one in-between value `0.1667` where it switches).
- `  noise (seed 7): 0.060546 0.047135 0.132576 0.186630`
- `  as a 16-bit WAV: 76 bytes, the first samples' bytes: 255 63 0 0 255 63 173 21`

**The comparison with the C++ (not in the release).** It needs a C++ compiler, so a release cannot run it. It runs in
GitHub's `okaycodegen-run` workflow on a real Windows machine (job "Windows", the interop program `clip_compare.exe`).
Every line must end in `0 differ` and the last line must say `identical`. On Linux: `bash okayscript/native/build.sh`,
then `OKAY_INTEROP_NAMES=clip_compare bash okayscript/native/tests/run_interop.sh $PWD/okayscript/native/build/okayscript`.

**Status.** Verified here on Linux: the demo and the comparison (20,000 downmixes, 20,000 clips, 6,000 resamples,
3,000 of each generator, 1,500 saved WAV files: 0 differences). Unverified: a real Windows run of the demo and of
`clip_compare.exe` (there the C++ sine uses the Windows C library's `sinf`; the test counts its last-bit rounding
apart), and the release packaging step that copies `clip.okay` beside the demo (not run end to end).
