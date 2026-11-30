# iOS platform code

> **What this is:** The internal record of the engine's iOS code: what each part is, what it was written from, and whether
> it was compiled, tested or run.
>
> **Status:** Internal record (rule 5). Written 2026-11-30 on `claude/mobile-ios-1`.
>
> **Last checked:** 2026-11-30 (against the files listed below).

The owner decided on 2026-11-30 that Apple's official SDK and frameworks may be targeted, with two limits: "i dont want ios
to be compiled, i want to be able to add ios features into the engine", and "no i dont want to export". So:

- iOS code lives in `platform/ios/` (and the Metal RHI backend next to the other RHI backends, `engine/src/Render/RHI/`),
  behind the CMake option `OKAY_BUILD_IOS` (OFF). Even ON, the Objective-C++ library is only added when
  `CMAKE_SYSTEM_NAME` is `iOS` (a Mac with Xcode). Nothing generates an Xcode project, signs, packages or exports.
- No Apple file is in the repository and no unofficial copy of Apple's headers is used. `ios_sources` checks that the
  Objective-C++ files include only Apple system frameworks, the standard library and our own headers.
- The parts that need no Apple header are plain C++ and ARE compiled and tested on Linux.

Every line below is marked:
**[Linux]** compiled and tested on Linux, **[written]** written, not compiled (needs a Mac and Xcode),
**[device]** needs an iPhone or iPad to know it works. Nothing has been run on a device.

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
| Lifecycle | `platform/ios/IosLifecycle.hpp` | **[Linux]** | UIKit "Managing your app's life cycle", UISceneDelegate, UIApplicationDelegate |
| Touch ids | `platform/ios/IosTouch.hpp` | **[Linux]** | UITouch, UIResponder touch methods |
| Safe area, scale, orientation | `platform/ios/IosDisplay.hpp` | **[Linux]** | UIView.safeAreaInsets, UIScreen.scale, UIInterfaceOrientation(Mask) |
| Permissions | `platform/ios/IosPermissions.hpp` | **[Linux]** mapping; prompts **[written]** in `app/IosServices.mm` | AVCaptureDevice, CLLocationManager, UNUserNotificationCenter, PHPhotoLibrary, CMMotionActivityManager, Info.plist keys |
| Device status, haptics plan | `platform/ios/IosDevice.hpp` | **[Linux]** | UIDevice battery, ProcessInfo thermal / low power, NWPathMonitor, UIImpactFeedbackGenerator, Core Haptics |
| GameController pads | `platform/ios/IosGamepad.hpp` (mapping), `app/IosGamepads.mm` | mapping **[Linux]**; reading pads **[written]**, **[device]** | GCController, GCExtendedGamepad, GCDeviceBattery, GCDeviceHaptics |
| Info.plist text | `platform/ios/IosInfoPlist.hpp` | **[Linux]** (a string generator; no export) | Information Property List key reference, PLIST DTD, asset catalog colour sets |
| Bundle reader, PrefPath | `platform/ios/IosBundle.hpp` | **[Linux]** (a temporary folder stands in for the bundle) | File System Programming Guide, NSBundle, NSFileManager |
| Platform backend | `platform/ios/IosBackend.hpp` | **[Linux]** over a fake host (`ios`) | Platform.hpp, the Xbox backend's shape |
| App and scene delegates | `platform/ios/app/IosAppDelegate.mm` | **[written]**, **[device]** | UIApplicationDelegate, UIWindowSceneDelegate |
| View controller, frame loop, touch, keys | `platform/ios/app/IosViewController.mm` | **[written]**, **[device]** | UIView, CAMetalLayer, CADisplayLink, UIResponder, UIKey, UIKeyInput |
| Shell middle | `platform/ios/app/IosHost.mm`, `app/IosApp.hpp` | **[written]**; `IosApp.hpp` syntax **[Linux]** | the engine's headers |
| Audio output | `platform/ios/app/IosAudio.mm` | **[written]**, **[device]** | AVAudioSession, Audio Unit Hosting Guide (RemoteIO) |
| Services | `platform/ios/app/IosServices.mm` | **[written]**, **[device]** | see the file's header |
| Header checks | `platform/ios/tests/check_ios_sources.py` (`ios_sources`) | **[Linux]** | - |

## How the pieces fit

`main()` gives the shell a game (`okay::ios::SetGame`) and calls `okay::ios::RunApp` (UIApplicationMain). UIKit makes the
scene; `OkaySceneDelegate` makes the window and `OkayViewController`, whose view's layer is a `CAMetalLayer`. `AppStart`
(IosHost.mm) makes the backend (`IosBackend` over `AppleHost`), the Metal RHI device on the layer and its swap chain, and
starts the game. The display link calls `AppFrame` while `IosLifecycle` says frames run (never in the background: no GPU
work there). UIKit's callbacks become backend events (`PushLifecycle`, `PushLayout`, `PushTouch`, `PushKey`, `PushText`,
`PadConnected` / `PadState`).

Device status and events use the engine's device status (agreed on issue #422): `IosDevice.hpp`'s report fills
`okay::device::Current()` and the shell posts `on_application_pause` and `on_low_memory` with `okay::device::Post`
(`okay/Core/DeviceStatus.hpp`, PR #1465, branch `claude2/device-simulator`; guarded with `__has_include` until it is on
main). Touch and pads go through the engine's normal finger and pad paths to the device model (`okay/Input/DeviceModel`,
PR #1462); `IosGamepad` gives it the vendor / product ids, name, battery and, once #1462 is merged, `Bus()` / `Serial()`.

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

- Nothing compiled with Xcode or Apple's Metal compiler; nothing run on an iPhone or iPad.
- The engine library has no iOS build: the platform CMake (`cmake/OkayPlatform.cmake`) does not define
  `OKAY_PLATFORM_HAVE_OWN` for iOS, and the X11 / Win32 sources would have to stay out. `IosHost.mm` already defines
  `CreateOwnBackend` for it.
- Lit 3D meshes on the GPU: the RHI has no lit mesh pass yet (migration step 6 in `docs/rendering/rhi.md`). On iOS, 3D is
  the software renderer's frame through `PixelBlit` (`Window::PresentPixels`).
- No 2D / UI painter on the RHI (`platform::Painter` has Software and OpenGL kinds only), so the UI on iOS also goes
  through the software painter's pixels.
- No audio capture (microphone input), no text-composition events from the keyboard (only committed text).
- The other mobile helper's lifecycle events in `Platform.hpp`, read-only asset-reader seam, `Paths::Platform` iOS value,
  Mobile API interface and mobile project settings were not on any branch when this was written; `IosBackend`'s
  services (`Vibrate`, `RequestPermission`, `DeviceInfo`, `LockOrientation`, `KeepScreenOn`, `OpenSettings`, `ShareText`,
  `Assets`), `IosAppSettings` and `BundleReader` are what they map onto.
- No export, signing, Xcode project or packaging: by the owner's decision.
