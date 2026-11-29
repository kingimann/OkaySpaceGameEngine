---
id: hw
row: | hw | Hardware detection (okay::hw, infrastructure H1-H3): CPU, instruction sets, cores, memory, Windows version, drives, graphics cards, quality profile applied on a game's first run | Editor: Help > System Information; player: F3, Settings > Quality "Auto (High)", `OKAY_QUALITY=low`; Build Settings > Graphics > "Pick quality for this PC on first run" | Linux-tested only |
---
## hw. Hardware detection: what this PC is, and the quality profile that fits

**Read this first: built and tested on Linux only. The Windows part (graphics cards through DXGI, Direct3D 11 / 12 checks, the Windows version from the registry, drive types) is compiled but has never run on Windows. Please tell us what it shows on your PC, and anything that looks wrong.** Full text: `docs/engine/hardware_detection.md`.

Nothing here leaves your PC. It is shown on screen and written to the local log only.

**In the editor:**

1. Start the editor. The splash shows a short step "Checking this PC".
2. Open the **Console** panel. Near the top there is one line starting **"This PC:"** with the processor, cores and threads, memory, Windows version and graphics card, then **"Quality profile Auto would pick: High (auto)"** (or Medium / Low).
3. Open **Help > System Information**. A window lists:
   - **Processor:** the name (for example "AMD Ryzen 7 5800X 8-Core Processor"), vendor, "x86-64 program on x86-64", family / model / stepping, physical and logical cores, and the instruction sets (SSE ... AVX2, and AVX-512 if your CPU and Windows have it).
   - **Memory:** total and free now.
   - **Operating system:** for example "Windows 11 Pro 24H2", version "10.0.26100", 64-bit, "Run-time code (JIT): allowed", restrictions "none found".
   - **Storage:** the open project's drive and the editor settings drive: free space, size and type (NVMe SSD, SSD, HDD, USB).
   - **Graphics:** each graphics card with its video memory, "D3D11 feature level 12_1", "D3D12"; the APIs found (Direct3D 11, Direct3D 12, OpenGL library, Vulkan loader); the renderer in use (Direct3D 11 with its feature level and max texture size).
   - **Performance profile:** the automatic pick and why ("High (dedicated graphics (NVIDIA with 12.0 GB); 31.9 GB RAM, 16 threads)").
4. **Copy** puts the whole text on the clipboard (paste it to us). **Detect again** reads everything again (open a project first to see its drive).

**In a game (the player):**

1. Build any 3D example (File > Build Game) and start it.
2. Press **F3**. Under the renderer line there is a **"hardware:"** line: "profile High (auto) - <your graphics card>, 16 threads, 31.9 GB RAM".
3. Open the game's **Settings** screen (games made from the menu templates have one). In the **Quality** list, the level that fits your PC says **"(recommended)"**, for example "High (recommended)", and the list has a fourth row **"Auto (High)"**, which is the one selected on a first run.

**First run picks the quality for you (round H3):**

1. Find the game's settings file: `game.okayprefs` in the game's save folder (beside the game, or in your user folder when Build Settings > Player > "Save to user folder" is on). Close the game and delete (or rename) that file. This makes the game think it runs for the first time.
2. Start the game. Shadows and effects are set to the level that fits your PC straight away (a strong PC with a graphics card: High; integrated graphics: Medium or Low).
3. Open **Settings**: the Quality list shows **"Auto (High)"** (or Medium / Low). If the game has a log file, it has the line `[hw] quality: first run: applied the automatic pick High and saved it as Auto ...`.
4. Pick **Medium** and close the game. Start it again: still Medium (your choice wins; the log says `[hw] quality: Medium chosen by the player in Settings - kept`).
5. Open Settings and pick **"Auto (High)"** again: the automatic level is back, and stays Auto on the next start.
6. A settings file from an older version that already had a quality level keeps that level: nothing changes for existing players.
7. **Turn it off for a game:** in the editor, File > Build Settings > Graphics, untick **"Pick quality for this PC on first run"** (on by default) and build. Delete `game.okayprefs` and start the game: it uses its own graphics settings from Build Settings, the Quality list has no Auto row, and the log says `[hw] quality: the automatic first-run pick is off for this game ...`.
8. If the game falls back to the software renderer (a broken graphics driver, or Build Settings > Graphics > 3D renderer "Software only"), the quality is Low for that run and the log says `[hw] quality: applied Low for this run because the software renderer is drawing ...`. A level you picked yourself is kept.

**Override for one run:** start the game from a command prompt with `set OKAY_QUALITY=low` then `MyGame.exe` (PowerShell: `$env:OKAY_QUALITY="low"; .\MyGame.exe`). Shadows and effects drop to the Low preset at once; F3 says "profile Low (OKAY_QUALITY; auto would pick High)". Close the game and start it normally: your own saved level is back (the override was not saved). `OKAY_QUALITY=auto` applies the automatic pick for that run; `high` and `medium` work too; any other word is ignored.

If the game has a log file (Build Settings > Game > log file), it has `[hw]` lines: the summary, the instruction sets, the game and saves drives, the quality profile and why, and the renderer.

What to expect if a graphics driver is broken: the game falls back to the software renderer as before, the log says "[hw] renderer: Software" and the profile turns to Low.

Checks without Windows: `ctest -R hardware` (cpuid decoding from fixed register values, the profile pick on 16 made-up PCs, the override order, the run-only level, the first-run pick and every rule above, real detection of the test machine, a detection-cost benchmark), and `ctest -R "display_settings|menu_bar_model|ui_input_guard"`.

Not done yet: engine systems do not yet choose their code paths from it (round H4). The first-run pick is tested on Linux only.
