---
id: hw
row: | hw | Hardware detection (okay::hw, infrastructure H1-H2): CPU, instruction sets, cores, memory, Windows version, drives, graphics cards, quality profile | Editor: Help > System Information; player: F3, Settings > Quality "(recommended)", `OKAY_QUALITY=low` | Linux-tested only |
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
3. Open the game's **Settings** screen (games made from the menu templates have one). In the **Quality** list, the level that fits your PC says **"(recommended)"**, for example "High (recommended)". Picking a level works as before and is saved; the game is not changed until you pick one (the automatic pick is only a suggestion for now).
4. **Override for one run:** start the game from a command prompt with `set OKAY_QUALITY=low` then `MyGame.exe` (PowerShell: `$env:OKAY_QUALITY="low"; .\MyGame.exe`). Shadows and effects drop to the Low preset at once; F3 says "profile Low (OKAY_QUALITY; auto would pick High)". Close the game and start it normally: your own saved level is back (the override was not saved). `OKAY_QUALITY=auto` applies the automatic pick for that run; `high` and `medium` work too; any other word is ignored.
5. If the game has a log file (Build Settings > Game > log file), it has `[hw]` lines: the summary, the instruction sets, the game and saves drives, the quality profile and why, and the renderer.

What to expect if a graphics driver is broken: the game falls back to the software renderer as before, the log says "[hw] renderer: Software" and the profile turns to Low.

Checks without Windows: `ctest -R hardware` (cpuid decoding from fixed register values, the profile pick on 16 made-up PCs, the override order, the run-only level, real detection of the test machine, a detection-cost benchmark), and `ctest -R "display_settings|menu_bar_model|ui_input_guard"`.

Not done yet: the automatic pick is not applied by itself on a game's first run (round H3, needs the owner's OK because it changes how existing games look); engine systems do not yet choose their code paths from it (round H4).
