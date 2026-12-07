---
id: osaudio
row: | osaudio | The engine's WAV reader, 3D sound effects (reverb, Doppler, muffling) and mixer arithmetic written in OkayScript (ports; the engine still uses its C++) | `Tools\okayscript.exe run examples\okayscript_audio\audio_demo.okay` | New on `claude2/okayscript-port-audio`, not merged or released; tested on Linux (Windows code through stand-ins only); the comparison with the C++ cannot be run from a release |
---
## osaudio. OkayScript audio ports (comparative, not switched on)

**What it is.** Three pieces of the engine's sound code were written again in OkayScript, beside the C++: the WAV file
reader (every kind of WAV the engine reads: 1 to 32-bit PCM, float, A-law, mu-law and the two ADPCM kinds, with the
same error messages), the 3D sound effects (the room reverb that Reverb volumes use, the Doppler pitch change, the
distance muffling and the "behind a wall" sound) and the mixer's arithmetic (how loud a sound is at a distance, left
and right pan, playing a sound at another speed, the low-pass filter, the music dip under voices, the master volume).
The engine still runs the C++ copies. Test programs run both copies on the same inputs and show they give the same
sound, bit for bit. Tracker row: "Audio" in `docs/status/okayscript_migration.md`.

**Steps (Windows, release or test build from the first release after this is merged).**
1. Open a Command Prompt in the folder with `OkaySpace.exe`.
2. Run `Tools\okayscript.exe run examples\okayscript_audio\audio_demo.okay`.
   It compiles the demo (with the three port files the release puts beside it) and runs it.

**What you should see.** Exactly the lines in `examples\okayscript_audio\audio_demo.out`. The first lines read a tiny
WAV file the demo builds in memory: `WAV: result 0 (0 is success), 1 channel, 8000 Hz, 16 bit, 8 samples`, the samples
` 0.0000 0.5000 1.0000 0.5000 0.0000 -0.5000 -1.0000 -0.2500`, and back to 16 bit
` 0 16384 32767 16384 0 -16384 -32768 -8192`. The same file cut short is refused:
`Cut file: result 4 (fmt chunk too short)`. Then the Hall reverb: `decay 3.92 s`, its eight delay lines
`1061 1163 1277 1381 1511 1657 1801 1973` and its loudest echo `0.01286 at sample 1575`. Then
`Doppler, source coming at 30 m/s: pitch x1.0958`, the muffling cutoffs `21651 15451 1500 Hz`,
`Behind a wall: volume 0.40, cutoff 900 Hz`, the fades at 10 m `linear 0.6250, inverse 0.1000, logarithmic 0.2847`,
`Pan 0.5 right: left 0.50, right 1.00`, `Group "MUSIC" is number 1 (Music)`, and last the 8 samples played at half
speed, each new step halfway between two samples: ` 0.0000 0.2500 0.5000 0.7500 1.0000 0.7500 ...`, then
`still playing: true, at frame 6.0`.

**The comparison with the C++ (not in the release).** It needs a C++ compiler, so it is not something a release can
run. It runs in GitHub's `okaycodegen-run` workflow on a real Windows machine (job "Windows", the interop programs
`spatial_fx_compare.exe`, `wav_compare.exe` and `mixer_math_compare.exe`); every line must end in `0 differ` and the
last line must say `identical`. On Linux: `bash okayscript/native/build.sh`, then
`OKAY_INTEROP_NAMES="spatial_fx_compare wav_compare mixer_math_compare" bash okayscript/native/tests/run_interop.sh $PWD/okayscript/native/build/okayscript`.

**Status.** Verified here on Linux: the demo (debug, `--release`, and as Windows code through our stand-ins of the
Windows calls) and the three comparisons (30,000 WAV files, 1.45 million reverb samples, 20 million mixed samples and
hundreds of thousands of single calls: 0 differences), as Linux objects, as a shared library and as Windows code
through the stand-ins. Unverified: a real Windows run of the demo and of the comparison programs (they were linked for
Windows with MinGW and checked here but not run), and the release packaging step that copies the three port files
beside the demo (not run end to end).
