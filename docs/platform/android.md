# Android port (record)

> **What this is:** The internal record of the Android port: what each part is, and whether it is implemented, compiled, or tested on a device.
>
> **Status:** Internal record (rule 5). Newest facts are in the code.
>
> **Last checked:** 2026-11-30 (branch `claude/mobile-android-1`).

The owner decided on 2026-11-30 that Google's official Android SDK and NDK may be used as developer-installed build tools. Nothing from them is in the repository or shipped by us: `platform/android/tools/get_android_sdk.sh` (and `.ps1` on Windows) downloads them from dl.google.com into a cache outside the repository. Everything else is our own code, written from Google's documentation (the NDK API reference, the AndroidManifest and NativeActivity documentation, the APK format and the build-tools' command lines). The NDK's `android_native_app_glue.c` is not used (rule 19a): `platform/android/native/AndroidGlue.cpp` is our own glue on the plain NativeActivity C API.

Modular: `-DOKAY_BUILD_ANDROID=ON` (OFF by default) builds the APK tool `okay-apk` and its tests on the host. With the NDK's toolchain file (`CMAKE_SYSTEM_NAME` Android) the build makes `libokayplayer.so`: the player (`player/main.cpp`, compiled with `main` renamed; no copy) on our own platform backend. Nobody needs the SDK to build or use the engine or the editor; Build Settings > Android says what is missing.

## Pinned tools

| Piece | Version | Archive (Linux) | SHA-1 (Google's XML) | SHA-256 (ours, first download) |
|---|---|---|---|---|
| NDK | r27d, 27.3.13750724 | android-ndk-r27d-linux.zip | 22105e410cf29afcf163760cc95522b9fb981121 | 601246087a682d1944e1e16dd85bc6e49560fe8b6d61255be2829178c8ed15d9 |
| Command-line tools | 16111833 | commandlinetools-linux-16111833_latest.zip | e025545c62a8e64c7559119566a569fb1dec5f60 | 0877a1d048fe4a24efe2eff536ca4223f7adeb58648bb81909d33c446918cfa8 |
| Platform tools (adb) | 37.0.3 | platform-tools_r37.0.3-linux.zip | e1579b288a7ae4e9bc28dedec6a154d78b3c04ed | 214548146cadb2ca3508143d8a1d4be4c59de5bb837253e3ede89ed74cf450d1 |
| Build tools (aapt2, aapt, zipalign, apksigner) | 34.0.0 | build-tools_r34-linux.zip | d6d58e0c6925a9e4d9a541e84cd1f405c2f9d2a9 | e858c4b60069d0431051b225d384413b1643e1289b00a4825aed347f25bd510f |
| Platform | android-34 (ext7 r03) | platform-34-ext7_r03.zip | 1f2e9478d6a7601425ceaa553311dc43191f103d | 16fdb74c55e59ae3ef52def135aec713508467bd56d7dabcd8c9be31fa8b20f3 |

Google's repository XML lists SHA-1 only; the script checks the size and that SHA-1, and on Linux also our SHA-256. The Windows archives (in the `.ps1`) are checked by size and SHA-1 only. The licence is accepted only through the official `sdkmanager --licenses` prompt, `OKAY_ANDROID_ACCEPT_SDK_LICENSE=yes`, or the editor's "I accept the licence" button (the script's `--accept-license`).

## Parts

| Part | Files | State |
|---|---|---|
| SDK and NDK download | `platform/android/tools/get_android_sdk.sh`, `.ps1` | Linux script run here (2.5 GB unpacked). The `.ps1` was not run (no Windows here) |
| Pure pieces: keys, touch, pads, lifecycle, device events, manifest, version codes, package id, signing checks, tool command lines, adb device list, asset index, build plan and job | `platform/android/*.hpp` | Implemented, tested on Linux (`test_android`) |
| APK tool | `platform/android/tool/okay_apk.cpp` (`okay-apk check/manifest/build/devices/run/stop/logcat`) | Implemented, built and run on Linux: it packed, aligned, signed and verified a debug APK of `tests/web/webtest_game` with the arm64-v8a library (18.3 MB) and with both ABIs (37.0 MB). `devices`, `run`, `stop` and `logcat` not run (no device) |
| NativeActivity glue (ours) | `platform/android/native/AndroidGlue.cpp` | Implemented, compiled for arm64-v8a and x86_64; not run on a device or emulator |
| Platform backend: EGL + OpenGL ES 3 window that presents the software painter's frame, touch (and the first finger as the mouse), keys and Back (Escape), gamepads, AAudio, lifecycle, safe area, folders | `platform/android/native/AndroidBackend.cpp`, `cmake/OkayPlatform.cmake` | Implemented, compiled; not run on a device |
| JNI calls: vibrate (one length or a pattern), cancel, battery, network kind, safe insets (cutout and system bars), permissions and their rationale, orientation lock and the current turn, keep screen on, the app's settings page, share text, the typed character of a key (`KeyEvent.getUnicodeChar`), thermal status, Battery Saver, cache folder, maker, model, memory, SDK level | `platform/android/native/AndroidJni.cpp` | Implemented, compiled; not run on a device |
| The shared mobile layer on Android (`claude/mobile-1`) | `platform/android/AndroidLifecycle.hpp` drives `platform::Lifecycle` (onPause -> WillSuspend, onStop -> Suspending, onResume -> Resuming, onLowMemory -> LowMemory, back -> BackRequested) and the backend sends its App* events plus SafeAreaChanged (with `UISafeInsets()`) and OrientationChanged; `AndroidServices` is `okay::mobile::Services` (vibrate, permissions with `mobile::PostPermissionResult`, allowed orientations, keep screen on, app settings, share, the on-screen keyboard); `hw::SetPlatformProbe` (form factor, maker, model, screen, memory, API level) and `hw::SetPower` (thermal, Battery Saver); `device::Current()` battery, charging, network, language; `Paths::SetEnvOverride` (filesDir, cacheDir) and `Paths::SetAssetReader` (the APK) | The lifecycle mapping is tested on Linux (`android`); the rest compiled, not run on a device |
| Game library | `libokayplayer.so`, built here for arm64-v8a and x86_64 (NDK r27d, API 26, Release): 824 / 808 MB with debug information, 66 / 68 MB after llvm-strip; needs only Android system libraries (libandroid, liblog, libEGL, libGLESv3, libaaudio, libdl, libm, libc) | Compiled and linked; not run |
| Game runtime | `player/main.cpp` itself (`--game-dir` / `--save-dir`), the game's files copied out of the APK once per version | Compiled; not run on a device |
| Editor: Build Settings > Android | The app's values are the project's `okay::mobile::Settings` (Project Settings > Mobile: package id, version code and name, API levels, icon, orientations, runtime permissions, signing), edited on this page too and saved with the project; `BuildSettings` keeps only what that set has no field for (ABIs, extra install-time permissions, SDK folder, device). `editor/AndroidBuildModel.hpp` (decisions, tested in `build_settings`), `editor/AndroidBuild.cpp` (the job), `editor/AndroidBuildPage.cpp` (the page: a label column, stacked when the labels need more than 40% of the page; paths shortened in the middle), `editor/main.cpp`, `editor/BuildGame.cpp` | Implemented; the model is tested; the page is drawn headless with a layout check at UI scale 1 and 1.5 (`okayui_port_android`); Build, Run and Debug were not pressed in the editor, and nothing was run on Windows |
| Phone services (`claude/mobile-services`): HTTPS through the phone's own `HttpURLConnection` (the HTTP seam's platform client: every account, backend and download call), the saved sign-in and other secret files sealed with an AES-256-GCM key held in the AndroidKeyStore, notifications (a channel, post now, cancel, POST_NOTIFICATIONS asked on Android 13+, the tap's payload as `on_notification_opened` on a cold start), links (`ACTION_VIEW`), INTERNET in the manifest | `platform/android/native/AndroidHttp.cpp`, `platform/android/native/AndroidJni.cpp`, `platform/android/native/AndroidBackend.cpp`, `editor/AndroidBuildModel.hpp` | Compiled and linked for arm64-v8a with the NDK, a debug APK packed; the seams are tested on Linux with fakes; not run on a device (no emulator here). Not done: a scheduled notification (AlarmManager needs a BroadcastReceiver, which is Java code; the app has none, so `ScheduleNotification` returns false), the payload of a tap while the game is still running (NativeActivity does not pass onNewIntent's extras) |
| CI job | `.github/workflows/android.yml` | Written; not run on GitHub |

## How it runs on the phone

1. Android loads `libokayplayer.so` (the manifest's `android.app.lib_name`) and calls `ANativeActivity_onCreate`. Our glue starts the game thread (8 MB stack) and returns.
2. The game thread copies the game's files out of the APK (assets/, listed in `assets/okay_assets.txt`, because AAssetDir cannot list folders) into `filesDir/game/` once per version, then calls the player's main with `--game-dir filesDir/game/ --save-dir filesDir/save/`.
3. The player opens its window through `okay::platform`: one full-screen window. The software painter draws each frame on the CPU and `PresentPixels` draws it with one OpenGL ES 3.0 textured quad (GLSL ES 3.00). The frame is the screen size divided by a whole number so its long side is at most 1280 pixels (`OKAY_ANDROID_MAX_SIDE`), because the 3D view is rendered by the engine's software renderer.
4. Pause: the backend stops in `PumpEvents` (the game does not run in the background), pauses the audio and drops the EGL surface when the window goes; resume picks up where it was. Back is Escape (a pause menu, or leaving the game). Touch arrives as Finger events and the first finger also works the mouse, as on the web.

## Not done (also in docs/status/UNFINISHED.md)

- Nothing was run on a phone or an emulator (no KVM here).
- The desktop OpenGL 3D renderer is not ported to OpenGL ES: the 3D view is the software renderer. `GLRendererInternal.hpp` only takes the GLES 3 header on Android so the files compile; the GL renderer is never started there (the backend refuses the hidden GL window). The GL painter has no GLSL ES variant either; the present quad is the only GLES shader.
- The game's files are still copied out of the APK into `filesDir/game/` once per version: `Paths::Assets()` reads the APK in place (our `ApkAssetReader`), but no engine loader (scenes, images, sounds, models, the config) reads through `Paths::ReadAsset` yet. The copy goes when they do.
- Not run on a device: the on-screen keyboard (`ANativeActivity_showSoftInput`, which is InputMethodManager.showSoftInput), the permission dialogs (their answer is read when the activity comes back, because NativeActivity does not pass `onRequestPermissionsResult` to native code), share, the settings page, keep-screen-on, the orientation lock, the thermal and Battery Saver reads.
- No system clipboard, no recording, no gamepad rumble or unplug events (a pad gives its name and USB ids to OkayInput's device model through JNI), (HTTPS now goes through the phone's own HttpURLConnection, `claude/mobile-services`; not run on a device). The player saves its settings on AppSuspended (platform::AppRunState); the backend hands queued events over before it waits in the background.
- The editor finds a prebuilt `android/<abi>/libokayplayer.so` beside it, or compiles it from an engine checkout (`OKAY_ENGINE_SOURCE`); the release does not ship the prebuilt libraries or the download script yet.
- No libsodium for Android: the library is built with `OKAY_USE_SODIUM=OFF`, so multiplayer packets are not encrypted and Ed25519 checks use our own unreviewed `okay::crypto` (rule 18). An Android build is a test build until libsodium is cross-compiled for the NDK (a release build, `OKAY_REQUIRE_SODIUM=ON`, refuses to configure).
- The library is about 66 MB after `llvm-strip --strip-debug` (824 MB with debug information), 18 MB compressed in the APK: the whole engine and the player, nothing left out yet.
- Debug starts the app with `am start -D` and prints the lldb steps; attaching a debugger from the editor is not done.
