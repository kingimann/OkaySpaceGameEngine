# Web & mobile builds

> **What this is:** The OkaySpace **player** (`player/`) is plain C++17 + SDL2 with a frame-callback loop, so it ports to the web and mobile the same way any SDL2 app does.
>
> **Status:** Reference page for this feature. Kept as written; not extended (rule 5).
>
> **Last checked:** 2026-11-29 (against `player/CMakeLists.txt`, `player/main.cpp` and `scripts/build-web.sh`).
>
> **Mostly outdated (2026-11-29):** SDL2 left every program on 2026-11-27. The web player now runs on our own web backend
> (`engine/src/Platform/WebBackend.cpp`) and draws with the OpenGL painter on WebGL 2 (`-sMAX_WEBGL_VERSION=2`, no `-sUSE_SDL=2`):
> see `docs/platform/sdl_removal_plan.md`, top section. `emscripten_set_main_loop` and `scripts/build-web.sh` are still used. The
> **Mobile** section below (SDL2 Android / iOS templates, `engine/third_party`) no longer applies: there is no SDL2 and no
> `engine/third_party`; mobile now goes through the Mobile system (section below; Linux and macOS stay parked, CLAUDE.md rule 14). The editor is no
> longer a Dear ImGui app (OkayUI). The rest is kept as history.

The OkaySpace **player** (`player/`) is plain C++17 + SDL2 with a frame-callback
loop, so it ports to the web and mobile the same way any SDL2 app does. The game
itself — your `.okayscene` and assets — is identical on every platform; only the
player is recompiled for the target.

## Web (WebAssembly, via Emscripten)

The player already uses `emscripten_set_main_loop` under `__EMSCRIPTEN__` (a
blocking `while` loop would freeze the browser tab), and `player/CMakeLists.txt`
pulls SDL2 from Emscripten's ports (`-sUSE_SDL=2`).

```bash
# One-time: install emsdk and `source emsdk_env.sh`
scripts/build-web.sh path/to/game.okayscene
python3 -m http.server -d build-web/web      # serve it
# open http://localhost:8000/okay-player.html
```

This produces `okay-player.html` + `.js` + `.wasm`. The scene you pass is
preloaded into the virtual filesystem as `game.okayscene`; preload extra art and
audio the same way by adding `--preload-file art/@art/` to the linker flags
(or extend `scripts/build-web.sh`). Keyboard, mouse, and audio work in the
browser through SDL2; networking (UDP) does not.

## Mobile

**Updated 2026-11-30.** The SDL2 templates that stood here are gone. Phones and tablets now go through one shared
system, **Mobile** (feature map 37.10, `engine/include/okay/Platform/Mobile.hpp`), which the Android backend
(`platform/android/`, Android SDK and NDK, CLAUDE.md rule 24e) and the iOS code (`platform/ios/`, not compiled or
exported by us) plug into, and which the editor's device simulator stands in for:

- App lifecycle: `okay/Platform/Lifecycle.hpp` (shared with the Xbox app) and the platform events AppWillSuspend,
  AppSuspended, AppWillResume, AppResumed, AppLowMemory, AppTerminating, SafeAreaChanged, OrientationChanged. The
  player pauses time and sound on them, saves its settings on suspend and draws nothing in the background.
- What the OS does when asked (vibrate, permissions, orientation lock, keep screen on, app settings, share):
  `okay::mobile::Services`, installed by a platform with `SetServices`; the desktop answers through `DesktopServices`.
- Facts: battery and pause in `okay::device::Status`, device model / memory / cores / GPU class / screen / notch / heat /
  low power in `okay::hw` (filled by a platform's `hw::SetPlatformProbe`), the tier from `hw::PickProfile`.
- Settings: `okay/Platform/MobileSettings.hpp`, `mobile_*` lines in project.okayproj and game.okayconfig, checked by
  `okay::mobile::Validate`. Signing passwords are never stored: they come from the environment variables the settings name.
- Packaged files: `Paths::AssetReader` (an APK's assets, an app bundle); `Paths::Platform::Android` and `IOS` folders.

### Battery

`okay/Platform/MobilePower.hpp` (`DecidePower`), run by the player once a frame on a phone or tablet only:
start from the project's cap (30, 60 or uncapped) and the tier's quality; low power mode, or (when "lower quality on
battery" is on) a known battery under the low level while not charging: cap 30 and one quality step down; hot
(Serious): one step down and cap 30; Critical: Low and cap 30; no input for the idle time while nothing asks to keep
drawing: one frame a second. The steps add up; quality never goes below Low; an unknown battery never counts as low.

### Touch input
The player reads SDL finger events on desktop and in the web build and keeps
every finger (`Input::FeedTouch`). The first finger still drives the mouse, so
ordinary buttons respond to a tap. Further fingers, and the gesture recogniser
(tap, double tap, long press, swipe, pinch, two-finger rotate), are described in
`docs/engine/input.md`, along with the on-screen joystick, D-pad and touch button.

## Notes

- The editor (Dear ImGui desktop app) is desktop-only; you author on desktop and
  ship the **player** to web/mobile/desktop.
- The data format (`.okayscene`, prefabs, prefs, WAV/PNG assets) is portable, so
  one project builds to every target without changes.
