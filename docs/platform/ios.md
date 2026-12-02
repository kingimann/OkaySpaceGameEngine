# iOS platform code and the iOS app

> **What this is:** The internal record of the engine's iOS code: what each part is, what it was written from, and whether
> it was compiled, tested or run.
>
> **Status:** Internal record (rule 5). Written 2026-11-30 on `claude/mobile-ios-1`; the build and packing added 2026-12-01 on
> `claude/ios-pipeline`; the OkaySpace app (the Rust app) as an iOS app added 2026-12-01 on `claude/ios-rust-app`.
>
> **Last checked:** 2026-12-01 (against the files listed below).

On 2026-11-30 the owner allowed Apple's official SDK and frameworks for iOS features but no compiling or export. On
2026-12-01 that was replaced: the owner wants a real native, installable iOS app (as well as Android), tested by sideloading
an unsigned .ipa onto their own iPhone with a free Apple ID through Sideloadly on Windows. There is no Mac and no paid Apple
developer account, so the app is built on GitHub's macOS runners. So:

- iOS code lives in `platform/ios/` (and the Metal RHI backend next to the other RHI backends, `engine/src/Render/RHI/`),
  behind the CMake option `OKAY_BUILD_IOS` (OFF). With CMake's own iOS support (`CMAKE_SYSTEM_NAME=iOS`) the engine, OkayUI's
  software painter, the Objective-C++ library `okay_ios` and the player build into one iOS executable,
  `okay-ios-player` (`OkaySpacePlayer`), for the Simulator (`iphonesimulator`, arm64) and for iPhones (`iphoneos`, arm64).
- The OkaySpace app (the Rust app in `rust/`: Home, Games, Projects, Editor, Profile) is a second iOS executable,
  `okay-ios-app` (`OkaySpace`, bundle id `com.okayspace.app`): the same shell and engine, `okay_c` (the Engine C interface)
  and the Rust crate as a static library that cargo builds for `aarch64-apple-ios` / `aarch64-apple-ios-sim`.
- `okay-ipa` (`platform/ios/tool/okay_ipa.cpp` over `IosPackage.hpp`) packs that executable and a game into `<Name>.app`
  and an unsigned `.ipa`. It needs no Apple tool, so it runs on Linux, Windows or a Mac: one player build serves every game.
- `.github/workflows/ios-build.yml` (by hand, and on pushes to `claude/ios-*`; not in `ci.yml`, not a required check):
  builds the player and the app for both SDKs on `macos-latest`, packs the test game and the app on Linux, and runs each in
  an iPhone Simulator (install, launch, 30 s, screenshot, fail on a crash; the app's screenshot must not be blank).
  Artifacts: `OkaySpaceTest-ipa` and `OkaySpace-app-ipa` (the device .ipa files), the simulator .ipa files, the screenshots,
  the logs.
- No Apple file is in the repository, no Xcode project is generated, and no unofficial copy of Apple's headers is used.
  `ios_sources` checks that the Objective-C++ files include only Apple system frameworks, the standard library and our own
  headers, and that no `.xcodeproj` or `.framework` is committed.
- The parts that need no Apple header are plain C++ and ARE compiled and tested on Linux.

Every line below is marked:
**[Linux]** compiled and tested on Linux, **[written]** written, not yet compiled by Apple's compiler (the first macOS runs
are under way: see "Build and pack"), **[device]** needs an iPhone or iPad to know it works. Nothing has been run on a device.

## Parts

| Part | Files | State | Written from |
|---|---|---|---|
| MSL emitter (OkayShader) | `engine/src/Render/OkayShader.cpp` (`Compiled::msl`) | **[Linux]** text and structure tested (`okayshader_msl`: 5 shaders, golden files in `tests/golden/okayshader_msl/`); **[written]** never compiled by `xcrun metal` (not on this machine) | Apple's Metal Shading Language Specification |
| MSL checks | `engine/src/Render/RHI/MslCheck.cpp`, `RHI.hpp` (`kMslPrelude`, `CheckMslText`, `ValidateMslDesc`) | **[Linux]** | MSL specification (lexical rules, attributes, standard library names) |
| MSL of the RHI passes | `RHI/SurfaceShader.cpp`, `RHI/BloomPass.cpp`, `RHI/PixelBlit.cpp` | **[Linux]** checked by `ValidateMslDesc`; **[written]** | MSL specification |
| Metal tables | `engine/src/Render/RHI/MetalTables.hpp` | **[Linux]** (`rhi_metal_tables`) | Metal documentation (MTLPixelFormat, MTLBlendFactor, ...; buffer offset alignment) |
| Metal RHI device | `engine/src/Render/RHI/MetalDevice.mm`, `engine/include/okay/Render/RHI/MetalDevice.hpp` | **[written]**, **[device]** | Metal and CAMetalLayer documentation |
| Pixel blit | `engine/src/Render/RHI/PixelBlit.cpp` | **[Linux]** on the Software device (`rhi_pixel_blit`); Metal **[written]** | the RHI's rules |
| Pull audio device | `engine/include/okay/Platform/PullAudio.hpp` | **[Linux]** (moved unchanged from the Xbox port; `xbox_uwp_runtime` and `ios` test it) | WASAPI shared-mode description, C++ standard |
| Lifecycle | `platform/ios/IosLifecycle.hpp`: UIKit callbacks into the shared `platform::Lifecycle` and its events | **[Linux]** | UIKit "Managing your app's life cycle", UISceneDelegate, UIApplicationDelegate |
| Touch ids | `platform/ios/IosTouch.hpp` | **[Linux]** | UITouch, UIResponder touch methods |
| Safe area, scale, orientation | `platform/ios/IosDisplay.hpp`: pixels and `UISafeInsets()` fractions; `mobile::Orientation` | **[Linux]** | UIView.safeAreaInsets, UIScreen.scale, UIInterfaceOrientation(Mask) |
| Permissions | `platform/ios/IosPermissions.hpp`: Apple statuses as `mobile::PermissionStatus` | **[Linux]** mapping; prompts **[written]** in `app/IosServices.mm` | AVCaptureDevice, CLLocationManager, UNUserNotificationCenter, PHPhotoLibrary, CMMotionActivityManager, CBManager, Info.plist keys |
| Device status, power, probe facts, haptics plan | `platform/ios/IosDevice.hpp`: `device::Status`, `hw::PowerInfo`, `hw::Snapshot` (platform probe), haptics for a `mobile::Vibration` | **[Linux]** | UIDevice, ProcessInfo, NWPathMonitor, UIScreen, uname, MTLDevice, UIImpactFeedbackGenerator, Core Haptics |
| Mobile services | `platform/ios/IosServices.hpp`: `mobile::Services` for iOS (installed with `mobile::SetServices`) | **[Linux]** over a fake host | Platform/Mobile.hpp, the APIs in `app/IosServices.mm` |
| GameController pads | `platform/ios/IosGamepad.hpp` (mapping), `app/IosGamepads.mm` | mapping **[Linux]**; reading pads **[written]**, **[device]** | GCController, GCExtendedGamepad, GCDeviceBattery, GCDeviceHaptics |
| Info.plist text | `platform/ios/IosInfoPlist.hpp`: from `mobile::Settings` (+ `PlistApp`), checked by `mobile::Validate` | **[Linux]** (okay-ipa writes it into the .app) | Information Property List key reference, PLIST DTD, asset catalog colour sets |
| Bundle reader, PrefPath | `platform/ios/IosBundle.hpp`: `BundleAssetReader` (a `Paths::AssetReader`), the sandbox `Paths::Env` | **[Linux]** (a temporary folder stands in for the bundle) | File System Programming Guide, NSBundle, NSFileManager |
| Platform backend | `platform/ios/IosBackend.hpp` | **[Linux]** over a fake host (`ios`) | Platform.hpp, the Xbox backend's shape |
| App and scene delegates | `platform/ios/app/IosAppDelegate.mm` | **[written]**, **[device]** | UIApplicationDelegate, UIWindowSceneDelegate |
| View controller, frame loop, touch, keys | `platform/ios/app/IosViewController.mm` | **[written]**, **[device]** | UIView, CAMetalLayer, CADisplayLink, UIResponder, UIKey, UIKeyInput |
| Shell middle | `platform/ios/app/IosHost.mm`, `app/IosApp.hpp` | **[written]**; `IosApp.hpp` syntax **[Linux]** | the engine's headers |
| Audio output | `platform/ios/app/IosAudio.mm` | **[written]**, **[device]** | AVAudioSession, Audio Unit Hosting Guide (RemoteIO) |
| Services | `platform/ios/app/IosServices.mm` | **[written]**, **[device]** | see the file's header |
| Phone services (`claude/mobile-services`): HTTPS, saved sign-in, notifications, links | `app/IosServices.mm` (`InstallNetAndSecrets`: the HTTP seam's platform client on `NSURLSession` with a delegate per task, waited on with a semaphore; the saved-secret store in the Keychain, `kSecClassGenericPassword`, `kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly`; `PostNotification` / `CancelNotification` on `UNUserNotificationCenter` with a `UNTimeIntervalNotificationTrigger`; the center's delegate posts a tap's payload as `on_notification_opened`; `OpenUrl`), `IosServices.hpp` (asks for the notification permission first), `app/IosHost.mm`; `-framework Security` in `CMakeLists.txt` | **[written]**, **[device]**; the pure part **[Linux]** (`ios`) | NSURLSession, NSHTTPURLResponse, NSURLError codes, Keychain Services, SecRandomCopyBytes, UNUserNotificationCenter, UNUserNotificationCenterDelegate, UIApplication openURL |
| Header checks | `platform/ios/tests/check_ios_sources.py` (`ios_sources`) | **[Linux]** | - |
| The app's main, run loop pump | `platform/ios/app/IosMain.mm` (the player inside the shell), `IosBackend::SetPump` | pump **[Linux]** (`ios`); `IosMain.mm` **[written]** | CFRunLoopRunInMode, CFRunLoopTimerCreateWithHandler, NSBundle |
| Bundle and .ipa plans, okay-ipa | `platform/ios/IosPackage.hpp`, `platform/ios/tool/okay_ipa.cpp`; `buildpipe::ZipInput::unixMode` | **[Linux]** (`ios`: plist, file list, zip entries with Unix modes, the folder) | Apple's "Bundle Structures", Information Property List keys, the zip APPNOTE |
| The OkaySpace app (Rust) | `platform/ios/app/IosAppMain.mm` (`okay-ios-app`), `IosBackend::SetWindowInPoints`, `IosGame::WindowInPoints`, `okay-ipa --no-game`, `rust/build.rs` (links nothing for iOS) | window in points and the no-game pack **[Linux]** (`ios`); the Rust static library built here for `aarch64-apple-ios-sim` and `aarch64-apple-ios`; `IosAppMain.mm` and the link **[written]** until `ios-build` is green | the Rust app's C entry points (`okay_rust_app_start` / `_frame` / `_stop`), `IosApp.hpp`, the Cargo book (`cargo rustc --crate-type`) |
| Build, simulator run, signing scripts | `platform/ios/tools/build_ios.sh`, `run_simulator.sh`, `sign_ipa.sh`; `.github/workflows/ios-build.yml` | **[written]** until the first green run | CMake's iOS cross-compiling documentation, `xcrun simctl` help, codesign(1), security(1) |

## How the pieces fit

`main()` gives the shell a game (`okay::ios::SetGame`) and calls `okay::ios::RunApp` (UIApplicationMain). UIKit makes the
scene; `OkaySceneDelegate` makes the window and `OkayViewController`, whose view's layer is a `CAMetalLayer`. `AppStart`
(IosHost.mm) makes the backend (`IosBackend` over `AppleHost`), the Metal RHI device on the layer and its swap chain, and
starts the game. The display link calls `AppFrame` while the lifecycle says frames run (never in the background: no GPU
work there). UIKit's callbacks become backend events (`PushLifecycle`, `PushLayout`, `PushTouch`, `PushKey`, `PushText`,
`PadConnected` / `PadState`).

iOS is wired into the shared mobile layer (branch `claude/mobile-1`, merged in):

- Lifecycle: `IosLifecycle` drives the shared `platform::Lifecycle` (willResignActive -> WillSuspend, didEnterBackground ->
  Suspending, didBecomeActive -> Resuming, memory warning -> LowMemory) and adds AppWillResume (willEnterForeground) and
  AppTerminating then Quit (willTerminate). The game loop reacts with `platform::AppRunState` and `mobile::OnPlatformEvent`
  (pause, save, `on_application_pause`, `on_low_memory`), as on every platform; the shell posts no script events itself.
- Screen: a layout sets `UISafeInsets()` and pushes SafeAreaChanged; a turn pushes OrientationChanged (x = `mobile::Orientation`).
  UIKit's LandscapeLeft (the home button on the left) is mapped to `mobile::Orientation::LandscapeLeft` by name.
- Services: `IosServices` is the `mobile::Services` (vibration as impact taps or Core Haptics events, permissions with the
  answer through `mobile::PostPermissionResult`, orientations, keep the screen on, Settings, share text with a subject, the
  keyboard). iOS asks once, so its "denied" is `DeniedAlways`.
- Facts: `RefreshDevice` fills `device::Current()` (battery, charging, network, language) and `hw::SetPower` (thermal, Low
  Power Mode), at start and on every battery / thermal / power / network notification; `apple::Probe` is the
  `hw::SetPlatformProbe` function (form, model, screen, notch, GPU class, RAM, cores, OS). Frame rate and quality under heat or
  low battery are the shared `mobile::DecidePower`.
- Files: `Paths::SetEnvOverride` with the sandbox home (Application Support and Caches by Paths' iOS rules), and the bundle as
  `Paths::SetAssetReader`. The iOS library defines `OKAY_PLATFORM_IOS`.
- Settings: the Info.plist text comes from `mobile::Settings` (its iOS fields and usage texts) and `mobile::IosUsageKey`.

Touch and pads go through the engine's normal finger and pad paths to the device model (`okay/Input/DeviceModel`);
`IosGamepad` gives it the vendor / product ids, name, battery, `Bus()` and `Serial()`.

## Build and pack

```
build_ios.sh player --sdk iphonesimulator    # a Mac: build-ios-iphonesimulator/bin/OkaySpacePlayer
build_ios.sh player --sdk iphoneos           # a Mac: the iPhone executable
build_ios.sh pack --exe <exe> --out OkaySpaceTest.ipa [--simulator]   # any host: okay-ipa with tests/web/webtest_game
build_ios.sh app --sdk iphoneos              # a Mac with Rust: cargo's static library, then build-ios-iphoneos/bin/OkaySpace
build_ios.sh pack --app --exe <exe> --out OkaySpace.ipa [--simulator]  # any host: the app, no game, com.okayspace.app
```

- The OkaySpace app: `build_ios.sh app` runs `cargo rustc --lib --crate-type staticlib --target aarch64-apple-ios` (or
  `-sim`) with `IPHONEOS_DEPLOYMENT_TARGET` set to the app's minimum iOS, then configures with
  `-DOKAY_IOS_RUST_LIB=<libokay.a>` and builds `okay-ios-app`. `rust/build.rs` links nothing for iOS and Android (the app's
  CMake target links the crate with `okay_c`), so no engine build folder is needed for cargo. Rust needs only `-lSystem -lc
  -lm` (`--print native-static-libs`), which the C++ link brings in. `okay_c` is built on iOS without OkayInstaller's core
  (`OKAY_CAPI_NO_INSTALLS`, as in the browser): no installed versions, no Verify files and no download queue on a phone.
- `IosAppMain.mm` gives the shell a game whose `Start` calls `okay_rust_app_start` with `--data <Application
  Support>/<app>/App --config <that>/account` (the backend's `PrefPath` in the sandbox) and whose `Frame` (the display link)
  calls `okay_rust_app_frame`. No run loop pump: UIKit's callbacks push events between ticks and OkayUI drains them each
  frame. Its OkayUI window comes from `platform::Default()`, which is the shell's backend. The app's window is in points
  (`IosBackend::SetWindowInPoints`): size, safe area, touches and the mouse are in points, so the app is laid out as in a
  390 x 844 browser window; its drawable (`GetDrawableSize`) is in pixels (points x the view's scale), and the Engine C
  interface's OkayUI host draws the frame at that size (`Host::SetWindow`: text baked and shapes drawn at the screen's pixels),
  so `PixelBlit` copies it one to one. The host draws and presents only frames that changed (`Host::SetRedrawOnChange`,
  `IosGame::PresentsOnlyChangedFrames`): a still screen costs no drawing and no present.
- `okay-ipa --no-game` packs an app with no `game/` folder.

- The top-level `CMakeLists.txt` turns an iOS configure into an app-only build, as for Android: no tests, launcher, editor,
  tools or installer, `OKAY_USE_SODIUM=OFF` (no libsodium build for iOS, so no packet encryption: test builds only, rule 18),
  `OKAY_PLATFORM_IOS=1` on every target, and CMake's default iOS bundle off (okay-ipa makes the .app).
  `cmake/OkayPlatform.cmake` defines `OKAY_PLATFORM_HAVE_OWN` for iOS; the backend's `CreateOwnBackend` is in `IosHost.mm`.
- The minimum iOS is 17.0 (`kPlayerMinOs`; the C++ library's floating-point `from_chars` needs 16.3).
- The player runs inside the shell: `main()` (IosMain.mm) gives the shell a `PlayerGame`; when the first scene has its view
  and Metal device, a one-shot run loop timer calls `okay_player_main` (player/main.cpp, main renamed) with `--game-dir
  <bundle>/game`. The player keeps its own loop on the main thread; `IosBackend::PollEvent` and `DelayMs` run the main run
  loop through the pump, so touches, the lifecycle callbacks, main-queue blocks and the display link run there. The player's
  software frames go to `PresentPixels` (the Metal back buffer); the display link presents the newest one.
- The bundle: `<Name>.app/` holds the executable (0755), `Info.plist` (XML, from `MakeInfoPlist` with
  `CFBundleSupportedPlatforms`, `CFBundleIcons` file names, `UIDeviceFamily` 1 and 2, an empty `UILaunchScreen`), `PkgInfo`,
  four icon PNGs (a plain colour, `#24427A`, unless `--icon` names one of our own pictures; no outside art) and `game/`.
  The .ipa is `Payload/<Name>.app/...` written by the engine's zip writer with each file's Unix mode.
- Unsigned: the executable has only the linker's ad-hoc signature. Sideloadly signs the app with the person's free Apple ID;
  `run_simulator.sh` signs it ad hoc for the Simulator. `sign_ipa.sh` signs with a real identity on a Mac (the workflow's
  optional step: secrets `OKAY_IOS_CERT_P12`, `OKAY_IOS_CERT_PASSWORD`, `OKAY_IOS_PROFILE` (base64), `OKAY_IOS_SIGN_IDENTITY`).
- On iOS the player turns text input on at start, so the backend's `StartTextInput` no longer shows the keyboard (as on
  Android); a game shows it with `mobile::ShowKeyboard`. OkayUI programs (the OkaySpace app) get it from their frame loop
  (`shared/OkayUIFrameLoop.hpp`): a focused text field calls `mobile::ShowKeyboard(kind)` (email keyboard, secure entry for a
  password, numbers), losing the focus hides it. The keyboard's height (UIKeyboardWillChangeFrame / WillHide) goes to
  `IosBackend::PushKeyboard` -> `UICanvas::KeyboardHeight` -> OkayUI's keyboard inset, so the field scrolls above it.

## Metal

The Metal backend is an RHI backend (`rhi::Backend::Metal`), not a second renderer, so every feature written on the RHI
(OkayShader surfaces, bloom, the pixel blit, and the lit mesh pass when migration step 6 lands) runs on it.

- Shaders: each `ShaderDesc` carries MSL next to its GLSL and HLSL. Rules: entry points `rhiVertex` / `rhiFragment`,
  attribute i = `[[attribute(i)]]` in a `[[stage_in]]` struct, uniforms at `[[buffer(0)]]`, vertex data at buffer 30,
  texture slot i at `[[texture(i)]]` / `[[sampler(i)]]`, position = `rhiClip(p)`.
- Clip space: `rhiClip` flips y and maps z from -w..w to 0..w (like Direct3D). Front faces are then clockwise for Metal.
- Swap chain: the back buffer is an ordinary RGBA8 texture; `Present` draws it into the layer's drawable the right way up
  (the RHI's row 0 is OpenGL's bottom, Metal's drawable starts at the top), so read-back works and the picture is upright.
- Uniforms: a 3-frame ring of upload buffers, 256-byte aligned offsets; a new frame waits for the command buffer that last
  used its slot.
- Pipelines: a Metal pipeline state needs the attachment formats, so one is made per (pipeline, colour format, depth) on
  first use.

## Not done

- The OkaySpace app on iOS: never compiled or linked by Apple's tools until `ios-build` is green, never run on an iPhone.
  Its frame is drawn at the screen's pixels (branch `claude/app-sharp`; tested on Linux, not on an iPhone); a finger is both a touch and the mouse for OkayUI (the backend's
  first-finger mouse), so taps may need checking once the touch branch is in. Signing in uses the phone's NSURLSession client;
  not tried against the real server. Games cannot be played from the app on a phone yet (another program cannot be started).

- Phone services (`claude/mobile-services`): not compiled here (the `claude/ios-pipeline` macOS job compiles the .mm files). `apple::InstallNotificationDelegate()` is called in `AppStart` (the scene's connection); Apple asks for the delegate before `application:didFinishLaunchingWithOptions:` returns, so `IosAppDelegate.mm` should call it there (and read `UISceneConnectionOptions.notificationResponse`) or a tap that launches the app may be missed. The per-task delegate needs iOS 15 (the default deployment target).
- Not yet compiled by Apple's compiler: the first macOS runs of `ios-build.yml` are expected to find compile errors, fixed
  round by round. Nothing has run on an iPhone or iPad. The Metal shaders have not been compiled by Apple's compiler.
- Lit 3D meshes on the GPU: the RHI has no lit mesh pass yet (migration step 6 in `docs/rendering/rhi.md`). On iOS, 3D is
  the software renderer's frame through `PixelBlit` (`Window::PresentPixels`).
- No 2D / UI painter on the RHI (`platform::Painter` has Software and OpenGL kinds only), so the UI on iOS also goes
  through the software painter's pixels. The player's frames are not paced by the display (it draws as fast as its frame
  cap allows; the display link presents the newest).
- No asset catalog: no `Assets.car` (Xcode's actool is not used), so the launch screen is the system background and the
  icon is the plain PNG files. No App Store or TestFlight upload (needs the owner's Apple developer account).
- No editor "Export Game" for iOS yet (the Build window): okay-ipa and a prebuilt player are the pieces it will use.
- No libsodium for iOS (no packet encryption: test builds only, rule 18); no HTTP on iOS yet (URLSession is claim
  `claude/mobile-services`).
- No audio capture (microphone input), no text-composition events from the keyboard (only committed text).
- No suspend deadline handling with `beginBackgroundTaskWithExpirationHandler:` (the save runs on the AppSuspended frame).
