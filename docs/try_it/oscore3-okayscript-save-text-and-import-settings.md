---
id: oscore3
row: | oscore3 | The engine's save-file text, asset import settings and data assets written in OkayScript (ports; the engine still uses its C++) | `Tools\okayscript.exe run examples\okayscript_core\assets_demo.okay` | New on `claude2/okayscript-port-core-assets`, not merged or released; tested on Linux (Windows code through stand-ins only); the comparison with the C++ cannot be run from a release |
---
## oscore3. OkayScript save-file text, import settings and data asset ports (comparative, not switched on)

**What it is.** Two pieces of the engine's Core were written again in OkayScript, beside the C++: the text inside a
save file (how values are written, the `okaysave 3` checksum that catches edited or damaged files, the older save
formats that still load, and the message the game shows for each kind of damage), and the import settings kept in an
asset's `.okaymeta` file (which kind an asset is by its file name, reading the stored settings, upgrading old layouts,
bad values falling back to the default), and data assets (the `.okaydata` files that hold item, enemy and level
definitions: their text, and reading numbers and flags from their fields). The engine still runs the C++ copies. A test program runs both copies on the
same inputs and shows they give the same answers. Tracker row: "Core: assets and saves" in
`docs/status/okayscript_migration.md`.

**Steps (Windows, release or test build from the first release after this is merged).**
1. Open a Command Prompt in the folder with `OkaySpace.exe`.
2. Run `Tools\okayscript.exe run examples\okayscript_core\assets_demo.okay`.
   It compiles the demo (with the port files the release puts in `examples\okayscript_core\engine\core`) and
   runs it.

**What you should see.** Exactly the lines in `examples\okayscript_core\assets_demo.out`: the save file's text
(`okaysave 3`, five lines `coins=i:1250`, `health=f:0.75`, `player.name=s:Ada`, `spawn=v:1.5,0,-3.25`,
`tutorial.done=b:1`, then `#end` and `#sum ac6ce4d2ed455813`), then `Read back: ok, coins 1250, name Ada`,
`Edited by hand: refused, the file doesn't match its checksum (damaged or edited)`, `Old format 1: ok, level 3`, then
`Art/Hero.PNG is a texture, Music\theme.ogg is audio, notes.md is other`, then three settings lines: a v1 texture
block upgraded (`texture v2 srgb=0 filter=point ... maxSize=16384 mipmaps=0` with the note
`texture settings migrated from v1 to v2`), a model block with a bad value (note
`model: bad value 'smooth' for 'normals', using the default`; the unknown key `lod.count=3` is kept), and an audio
block from a newer layout (`audio v3 ...` with the note
`audio settings were written by a newer layout (v3, this build reads v2)`). Last, a data asset's file text
(`# okaydata 2`, then `name = Goblin`, `hp = 30`, `speed = 3.5 m/s`, `note = \stwo\nlines\s`) and
`Read back: 4 fields, hp 30, speed as a number 3.5, strictly a number: no`.

**The comparison with the C++ (not in the release).** It needs a C++ compiler, so it is not something a release can
run. On Linux: `okayscript/native/build.sh`, then
`OKAY_INTEROP_NAMES="save_text_compare import_settings_compare data_asset_compare" bash okayscript/native/tests/run_interop.sh okayscript/native/build/okayscript`.
Every line must end in `0 differ` and the last line must say `identical`. The C++ reads numbers with GCC's library,
which the port follows, so these two run on Linux (x86-64 and the ARM64 job of `okaycodegen-run`) and as Windows code
through our stand-ins, not in the real Windows job.

**Status.** Verified here on Linux: the demo (debug, `--release`, and as Windows code through our stand-ins, in the
release's folder layout) and the two comparisons (147,000 save-text cases and 100,029 import-settings cases: 0
differences), and the data assets (70,000 cases: 0 differences). Unverified: a real Windows run of the demo, the ARM64 run of the comparisons (in CI), and the release
packaging step that copies the port files (not run end to end).
