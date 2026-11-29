# Hand-written verification rows: own-code switches

Dated record, last checked against the code on 2026-11-29. Since 2026-11-27 our own parts are the only ones for the platform
layer (SDL2 left), the UI (Dear ImGui left), FBX (ufbx left 2026-11-23) and the other model readers (Assimp left 2026-11-24);
the reader switches are on by default and `0` turns one off. Cryptography stays libsodium (CLAUDE.md rule 18).

How to set a variable (Windows Command Prompt): `cd %LOCALAPPDATA%\OkaySpace`, `set OKAY_OWN_OFF=0`, `Tools\OkayEngine.exe`. The variable lives only in that window.

### V-OC-001 Startup stack line (default)
- **Map:** 40, 37
- **Where:** editor, Help menu
- **Steps:**
  1. Start `Tools\OkayEngine.exe` with no variables.
  2. Open **Help > About OkaySpace** and read the stack line.
- **See:** `[okay] stack: platform=own http=winhttp readers=own(fbx,dae,3ds,...) crypto=libsodium ui=okayui` (the list of readers may differ; `switches=` follows when a Settings > Experimental switch is applied). `crypto=` must say libsodium in every release.
- **Partial:** a GUI program may not print to the console; the About popup is the sure way.
- **Link:** [../../own_stack_rollout.md](../../status/own_stack_rollout.md)

### V-OC-002 OKAY_OWN_STACK changes nothing visible now
- **Map:** 3, 40
- **Where:** Command Prompt, then editor
- **Steps:**
  1. Run `set OKAY_OWN_STACK=1` then `Tools\OkayEngine.exe`.
  2. Open **Help > About OkaySpace**.
- **See:** the same stack line as V-OC-001: every own reader is already on by default.
- **Partial:** `OKAY_OWN_STACK` is a developer and CI switch; releases refuse an own-stack build (`scripts/check_release_own_stack.sh`).
- **Link:** [../../own_stack_rollout.md](../../status/own_stack_rollout.md)

### V-OC-003 One own reader: OKAY_OWN_OFF
- **Map:** 3
- **Where:** Command Prompt, then editor
- **Steps:**
  1. Start `Tools\OkayEngine.exe` with no variable; **Help > About OkaySpace** lists `off` under `own(...)`.
  2. Choose **File > Import Model...** and pick `examples/own_readers/cube.off`.
  3. Close the editor, run `set OKAY_OWN_OFF=0`, start it again and import the same file.
- **See:** a white unit cube the first time; with `OKAY_OWN_OFF=0` the file is not read (there is no other reader since Assimp left) and `off` is missing from the About line.
- **Partial:** no Console line says which reader read the file.
- **Link:** [../../own_off_reader.md](../../content/model_readers.md#our-own-off-reader-off)

### V-OC-004 Other own readers
- **Map:** 3
- **Where:** editor
- **Steps:**
  1. Start the editor with no variable.
  2. Import a model of another format (`examples/own_readers/cube.3ds`, `examples/own_readers/skinned_strip.dae`).
- **See:** the model imports; the About line lists the format under `own(...)`. FBX has no switch: our reader is the only one.
- **Partial:** the newer readers (AC3D, Ogre, XGL, NFF, IQM, COB and others) have `OKAY_OWN_<NAME>` variables listed in docs/content/own_readers_remaining.md that the startup line does not show.
- **Link:** [../../own_readers_remaining.md](../../content/own_readers_remaining.md)

### V-OC-005 Own WAV decoder
- **Map:** 7
- **Where:** editor
- **Steps:**
  1. Open `examples/own_wav/own_wav_test.okayscene` and press Play.
- **See:** a clean steady tone (about 440 Hz, A). Not heard by us.
- **Partial:** the `OKAY_OWN_WAV` switch and the old decoder were deleted, so there is nothing to compare against in the program.
- **Link:** [../../own_wav_decoder.md](../../audio/own_wav_decoder.md)

### V-OC-006 Own HTTP client
- **Map:** 17.2, 41
- **Where:** none on Windows
- **Steps:**
  1. Nothing to try: Windows uses WinHTTP. Check that the stack line says `http=winhttp`.
- **See:** `http=winhttp` in the About popup.
- **Partial:** the own client is THE client on Linux builds (`OKAY_OWN_HTTP`, on) and is tested on Linux only.
- **Link:** [../../own_http_client.md](../../platform/own_http.md#our-own-http-client-okayownhttp)

### V-OC-007 Own platform layer
- **Map:** 37
- **Where:** the player
- **Steps:**
  1. Start `Tools\OkaySpacePlayer.exe` on an exported game.
  2. Read the stack line in the player's log (`platform=own`).
- **See:** `platform=own`: it is the only backend since 2026-11-27 (`OKAY_PLATFORM_BACKEND` is ignored).
- **Partial:** the Win32 backend has only been compiled with MinGW, never run on real Windows by us.
- **Link:** [../../own_stack_rollout.md](../../status/own_stack_rollout.md)

### V-OC-008 OkayUI is the only UI
- **Map:** 40
- **Where:** editor
- **Steps:**
  1. Start `Tools\OkayEngine.exe`.
  2. Open **Help > About OkaySpace** (`ui=okayui`) and open the Console panel.
- **See:** every screen is drawn by OkayUI; `OKAY_UI_BACKEND` no longer exists (Dear ImGui left the repository on 2026-11-27).
- **Partial:** never run in a real window on Windows by us.
- **Link:** [../../own_ui_toolkit.md](../../ui/own_ui_toolkit.md)

### V-OC-009 Own crypto is not switchable
- **Map:** 39
- **Where:** editor, Help menu
- **Steps:**
  1. Set `OKAY_OWN_CRYPTO=1` and start the editor.
  2. Read the stack line.
- **See:** `crypto=libsodium` still. Own crypto is a build option that releases refuse (CLAUDE.md rule 18), not a run-time switch.
- **Partial:** nothing to try beyond this; it must stay libsodium in every release.
- **Link:** [../../crypto.md](../../platform/crypto.md)

### V-OC-010 Own script editor (OkayUI CodeEdit)
- **Map:** 40, 13
- **Where:** `Tools\OkayEngine.exe`, Script Editor
- **Steps:**
  1. Put a script in a project and double-click it in the **Project** panel: it opens in the Script Editor.
  2. Type, press Enter after a `{`, Tab and Shift+Tab, Ctrl+Z and Ctrl+Y, and click the narrow column left of the line numbers.
- **See:** colours for keywords, strings, numbers and comments; Enter keeps the indent; the click toggles a breakpoint mark; a script error shows a red mark.
- **Partial:** never run in a real window by us; whether the script opens in the editor or in the separate Script Editor program was not checked.
- **Grounded:** no
