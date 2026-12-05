# OkayInput: audit and stage plan

> **What this is:** the audit of the input code that exists today, measured against the owner's two input requests of
> 2026-11-29 (the unified engine input, then OkayInput as an independent input, remapping and device emulation
> platform with its own app), and a stage-by-stage plan. It is a plan: no code in this change.
>
> **Status:** plan. Audit read on `origin/main` at `c95568ee8` (2026-11-29). Line counts are `wc -l` on that commit.
> Nothing was built or run for this page; it comes from reading code, docs and test lists. Every "tested" below means a
> headless test on Linux with fake devices, unless the row says otherwise. No input code has been run on Windows with a
> real controller.
>
> **Last checked:** 2026-11-30 (stage 6, keyboard and mouse virtual output, section 13.5; first written 2026-11-29).
>
> **Merged:** stage 1 (#1461, "Stage 1 status" under section 13), stage 2, the device model (#1462, section 13.1),
> stage 3, capture and replay, with remapping profiles (#1466, section 13.2), and stage 5's engine side with the remapping
> editor (#1474, section 13.3). Tested headless on Linux with fake pads; the Windows parts compile with MinGW only; no
> real controller has touched them.
>
> **Stage 4 (the core library split) built 2026-11-30** on branch `claude2/okayinput-5` (not merged): see section 13.4.
> A regression stage: players and game makers notice nothing.
>
> **Stage 6 (keyboard and mouse virtual output) built 2026-11-30** on branch `claude2/okayinput-6`, on top of stage 4 (not
> merged): see section 13.5. Off by default; only `okay-input-cli --map <profile> --virtual-output` turns it on.

**Name.** The system is called **OkayInput** (owner approved the Okay names, 2026-11-29). It is one core library used
by the engine, exported games and a small standalone app, `OkayInput.exe` (name to confirm, decision 10).

Related pages: [input.md](input.md) (the one input system, wiring, the 2026-11 audit), feature map
[section 8](../feature_map/08-input.md), [platform_layer.md](../platform/platform_layer.md), [xbox_uwp.md](../platform/xbox_uwp.md).

## 1. The request, in short

Upgrade (do not duplicate) the input system into one architecture for: keyboard and mouse, Xbox, DualShock 4,
DualSense, Switch, generic USB/Bluetooth pads, joysticks, wheels and pedals, touch, and later VR. Auto-detect devices
and their maker and model, hot-plug, switch button prompts to the active device, several controllers at once, manual
setup for unknown pads. Pressed / released / held, sticks and triggers, dead zones and sensitivity, rumble and haptics,
gyro and touchpads, combos and sequences, remapping, several bindings per action. Actions defined once (Move, Jump,
Interact, Attack). An editor Input Settings section with a live device view, press-to-assign, calibration, test tools
and shareable profiles. Visual scripting (simple nodes), OkayScript and the engine API. Separate platform backends,
hardware code apart from gameplay, room for new devices, graceful disconnects, recording and playback for tests, low
latency and CPU. Native OS APIs only, works in exported games, keyboard and mouse regression-tested, and every feature
marked implemented / tested / platform-restricted.

Rules that shape the plan: CLAUDE.md 4a (the owner must be able to try each stage on the Windows release), 14 (Windows
first; Linux and macOS parked), 17 and 19a (our own code from public specifications; nothing copied or ported from SDL,
its controller database, hidapi, the Linux `hid-playstation` / `hid-nintendo` drivers, Steam Input or any other
project; no SDKs), 20 (small builds).

**The second request (same day), in short:** make OkayInput a complete, independent platform that also works with
other games and applications, including games without controller support: universal device recognition (USB and
Bluetooth, wheels, pedals, joysticks); remapping between keyboard, mouse and controller (buttons to keys, sticks to mouse
or keys, triggers to actions, combinations and layers, curves); virtual keyboard, mouse and (where the OS permits)
controller output, with no duplicate inputs or feedback loops, using documented OS interfaces and properly signed
drivers; per-game and per-app profiles that switch on focus, import, export and share; a standalone app with a visual
configuration, live view, testing, calibration, tray icon and optional start with Windows; one core library shared with
the engine, scripting and documented plugin APIs; exported games must not need the app; device plugins; low latency,
no stuck buttons, survives crashes, disconnects and sleep; and security: respect OS limits and anti-cheat, **no
anti-cheat bypass, no hidden injection, no unauthorised driver loading**, clear limits, and a way to turn all virtual
input off and restore the original state.

**The #422 "dedup-input" item** (duplicate audit item 2) is done: the three action systems became one on 2026-11-23
(`InputRuntime::Actions()`, see [input.md, "One input system"](input.md#one-input-system)). What is left of it:
`drivectl::ControlScheme` (`engine/include/okay/Components/VehicleControlScheme.hpp`) is a second, unwired vehicle
binding store. This plan folds it into the one table (stage 9) and adds no new store.

## 2. What exists today

### 2.1 Files

| Layer | Files (lines) | What it does |
|---|---|---|
| Platform seam | `engine/include/okay/Platform/Platform.hpp` (`Gamepad` class, lines 283-329; events `GamepadAdded/Removed`, `Finger*`) | One `Gamepad` interface: 6 axes, 15 buttons, rumble, optional ids, raw axes/buttons/hats, battery, lightbar, player LED, trigger rumble, touchpad, gyro/accelerometer |
| Windows backend | `engine/src/Platform/OwnWin32.cpp` (1031): `WinPad` = XInput; keys via `GetAsyncKeyState`; mouse via `WM_MOUSEMOVE`; `Win32XInput.hpp` (119, slot tracker, hot-plug, rumble timer); `OwnWin32Hid.cpp` (305, Raw Input + `HidP_*` pads); `Win32Hid.hpp` (134); `HidParser.hpp` (181, HID descriptor parser, used by nothing on Windows); `PadMap.hpp` (288, our `.okaypadmap` format); `Win32Keys.hpp` (35, scan code table) | XInput: 4 slots, sticks, triggers, 15 buttons, two motors. Raw HID: any joystick/gamepad usage, generic axes/buttons/hats, mapped by a `.okaypadmap` entry or a guess |
| Linux backend (parked) | `OwnLinuxEvdev.cpp` (257), `OwnLinuxX11.cpp` (1250), `OwnLinux.cpp` (193) | evdev pads (rescan hot-plug, `FF_RUMBLE`), X11 keys and mouse |
| Web backend | `WebBackend.cpp` (869), `WebInput.hpp` (230) | DOM keys by `code`, Gamepad API (standard layout, ids, raw), touch events |
| Xbox UWP (experimental, off) | `platform/xbox_uwp/XboxInput.hpp` (204), `XboxUwpBackend.hpp` | Windows.Gaming.Input `GamepadReading` to our `Gamepad`, touch; pure parts tested on Linux |
| Device layer | `engine/include/okay/Input/` (since stage 4 `okayinput/include/okay/Input/`): `PlatformGamepad.hpp` (235, `PadSet`: open, hot-plug, feed, rumble), `PadSlots.hpp` (46, slot memory on replug), `PadProfiles.hpp/.cpp` (103+220: identity, extras, connect toasts, Controller Setup session), `GamepadInfo.hpp/.cpp` (72+268: family from USB ids / name, glyph style, extras per family, button names), `ControllerMapping.hpp/.cpp` (114+343: raw to logical, Controller Setup, one-line save), `Haptics.hpp/.cpp` (30+77: rumble patterns) | Who a pad is, where it sits, how unknown pads are mapped |
| State | `Input.hpp/.cpp` (417+540) | Keys (one `char` per key), mouse (5 buttons, wheel x/y, delta), 8 pads (dead zones, curves per player), touch list, last device, rumble requests, text focus |
| Actions | `ActionSet.hpp/.cpp` (313+993), `InputRuntime` (57+167), `InputActions` (268+958, the old names as a front), `InputAsset` (41+244, `.okayinput`), `PlayerInput` (56+57, local players), `RemapModel` (96+249), `InputBuffer.hpp` (38), `ActionEditor` (55+188) | The ONE action table: value types, composites, chords, processors (dead zone, curve, invert, scale, smooth, axial), interactions (press, release, hold, tap, multi-tap, repeat, chorded), maps with priority, rebinding overrides, local players |
| Touch | `Gestures` (71+178), `GestureRecognizer` (118+243), `TouchControls.cpp` (193) | Tap, double tap, long press, swipe, pinch, rotate; on-screen sticks and buttons |
| Tools | `InputRecorder` (49+155), `InputDebug` (26+118), `GameInput` (76+193), `Cursor.hpp` (30), `PlatformKeys.hpp` (141) | Record and replay frames; event log; "should the world ignore this click"; cursor lock |
| Editor | `editor/InputDebugger.hpp` (83, View > Panels > Input), `editor/InputActionsWindow.hpp` (109, View > Editors & Tools > Input Actions), both drawn by OkayUI in `editor/OkayPanels.cpp`; Play feed in `editor/main.cpp` (`g_pads`, line ~44907) | Live keys/axes/actions/curves; author a `.okayinput` asset |
| Scripting | `engine/src/Scripting/OkayScriptVM_Input.cpp` (306: about 100 calls: `action*`, `ia_*`, `pad_*`, `gesture`, `rumble`, `haptic`, `input_record` ...), `engine/src/Script/EngineApi_Input.cpp` (127: `Input.GetKey/GetButton/GetAxis/Rumble/Player*`), visual script palette "Input Events" (18 nodes) and "Gamepad & Controls" (115 nodes) | Scripts and nodes over the one table |
| Player | `player/main.cpp` (`PadSet pads` line 2021, events 2211-2225, key feed ~2262, `InputActions::Tick` 2363) | Events, feed, tick, then the scene: no extra frame |
| Examples | `examples/input/input_playground.okayscene`, `default.okayinput`, `gamepad_map.okaypadmap` (one made-up entry); shipped by `scripts/build-windows-dist.sh` | Eight stations to try input |
| Web library | `web/okayjs/src/input.js` (271) | okay.js's own browser input; a separate product, not part of the engine |

### 2.2 Tests that exist

`input_deep` (773 lines, the 2026-11 audit cases), `input_actions`, `input_keys_gamepad`, `input_one_store` (638
checks), `input_wiring`, `input_asset`, `input_autoload`, `input_bench`, `input_grok`, `input_playground`,
`input_script_api`, `action_set`, `action_phases`, `action_editor`, `controller_mapping`, `controller_actions`,
`local_player_input`, `platform_gamepad`, `platform_win32_pure` (491 lines: PadMap, HID parser, HidP layout, XInput
slots, IME, display), `platform_web_pure`, `touch_controls`, `ui_input_guard`, `ui_nav_touch`, `ui_touch_scroll`,
`focus_remap`, `editor_play_input`, `transform_input`, `core_audit_input`. All headless on Linux. `Win32Keys.hpp` is
tested inside `platform_audio_pump`. Nothing tests the Windows key path end to end (`IsKeyDown` and the VK table).

## 3. Status per requirement

Legend: **exists** = built and wired; **partial** = some of it; **missing** = not there. Tested: **L** = headless on
Linux with fake devices; **W** = run on Windows; **-** = not tested. No row is W today.

| Requirement | State | Where | Tested | Gap |
|---|---|---|---|---|
| Keyboard | exists | `Input`, `PlatformKeys.hpp`, `OwnWin32.cpp` `IsKeyDown` | L | Fixed in stage 1: Windows read keys with `GetAsyncKeyState`, which is global (confirmed from the code; X11's `XQueryKeymap` too, shown failing under Xvfb); keys now come from the window's own messages and are released on focus loss. Letters go through virtual-key letters, numpad and punctuation through a short table: the Windows path for AZERTY and punctuation is unverified |
| Mouse | exists | `Input`, `OwnWin32.cpp` | L | Relative mouse is `WM_MOUSEMOVE` plus re-centring (pointer acceleration applies, not raw counts); no Raw Input mouse; the editor's Play feeds 5 buttons and the sideways wheel since stage 1 |
| Xbox pads | exists | `WinPad` (XInput) | L (slot tracker) | Name is always "XInput controller", no vendor/product id, no battery, no Guide button, no trigger rumble, at most 4 |
| DualShock 4 / DualSense | partial | Raw HID `RawPad` | L (generic HID only) | Read as a generic HID pad with a guessed layout; no rumble, lightbar, gyro, touchpad, battery, adaptive triggers; no shipped map |
| Switch Pro / Joy-Con | partial | Raw HID `RawPad` | L (generic) | Same as above; the Pro pad needs a start-up command before it sends full reports; no gyro, no HD rumble |
| Generic USB / Bluetooth pads | exists | Raw HID + `PadMap` + `ControllerMapping` + Controller Setup | L | Works only as well as the guess or a hand-written `.okaypadmap`; Controller Setup is a playground station and script calls, no editor or game menu |
| Joysticks, wheels, pedals | partial | Raw HID (any axes) | L | Only 6 logical axes; no device kind for wheel / flight stick; no force feedback; extra axes reachable only as `pad_raw` |
| Touchscreen | partial | `Input` touch list, `Gestures`, `TouchControls` | L | The Windows backend never sends finger events (no `WM_POINTER`); touch works on the web and Xbox UWP (unverified there) |
| VR | missing | - | - | No device type for poses or tracked controllers |
| Auto-detect | exists | `PadSet::OpenAll`, backends | L | |
| Maker and model | partial | `GamepadInfo` (a table of USB ids plus name rules) | L | Needs vendor/product ids, which XInput and evdev pads do not give today; Raw HID pads do |
| Hot-plug | exists | `Win32XInput.hpp`, `OwnWin32Hid.cpp` (`WM_INPUT_DEVICE_CHANGE`), `PadSet`, `PadSlots` | L | Never run with a real plug and unplug |
| Prompts follow the active device | partial | `Input::LastDevice`, `GlyphStyle`, `PadButtonName`, `input_button_name` | L | Text names only, no glyph pictures; no "device changed" event or node |
| Several controllers | exists | `kMaxGamepads` = 8, `PlayerInput` | L (8 fake pads) | XInput caps Xbox pads at 4 |
| Manual setup for unknown pads | partial | `ControllerMapping`, `PadProfiles` setup session | L | No editor window, no in-game template |
| Pressed / released / held | exists | `Input`, `ActionSet` | L | |
| Sticks and triggers | exists | `Input`, processors | L | |
| Dead zones and sensitivity | exists | `Input` per player, processors, `InputActions::SetResponse` | L | No calibration (centre and range) per device |
| Vibration | partial | `Input::Rumble`, `InputHaptics`, `haptic_strength` | L | Plays on XInput (two motors) and evdev only; no Settings slider |
| Advanced haptics | missing | `RumbleTriggers` hook exists, unfilled | - | Trigger rumble, DualSense adaptive triggers, Switch HD rumble |
| Gyro / motion | partial | `Gamepad::SensorData`, `pad_gyro` | - | No backend fills it since SDL left (2026-11-27) |
| Touchpad | partial | `Gamepad::TouchpadFinger`, `pad_touch` | - | No backend fills it |
| Combinations | exists | chords, `Chorded` interaction | L | |
| Sequences (combos like down, forward, punch) | missing | `MultiTap` only | - | No ordered sequence interaction |
| Remapping | exists | one rebinding store, `RemapModel`, `UIKeybindField` | L | UI navigation keys fixed in code |
| Several bindings per action | exists | `ActionSet` bindings list | L | |
| Actions defined once | exists | `InputRuntime::Actions()` (Move, Look, Jump, Interact, Fire ...) | L | "Attack" is called Fire; vehicle store separate |
| Editor Input Settings section | partial | Input panel, Input Actions window | L (logic) | Two separate windows; no single section, no press-to-assign in the editor (paths are typed), no gesture picker |
| Live device view | partial | Input panel | L (logic) | Shows state, not identity, battery, raw inputs or extras |
| Calibration and test tools | missing | - | - | |
| Profiles saved, shared, reused | partial | `.okayinput` asset (shareable file); `SaveProfile` (Prefs, not a file) | L | No profile file a player or designer can export and import |
| Visual scripting | exists | 133 nodes in two topics | L | No "device changed" or "controller connected" event nodes; no glyph node |
| OkayScript | exists | `OkayScriptVM_Input.cpp` | L | |
| Engine API | exists | `EngineApi_Input.cpp` | L | |
| Independent backends | exists | `okay::platform` | L | |
| Hardware apart from gameplay | exists | backends vs `Input` / actions | L | |
| Future devices without redesign | partial | optional `Gamepad` methods | - | Fixed 15 buttons / 6 axes; no capability list; no non-pad device kinds |
| Graceful disconnects | exists | `audit_pad_unplug_releases`, toasts | L | Real unplug unverified |
| Recording and playback | partial | `InputRecorder` | L | Not tied to scene and seed (feature map 46.1); no player command-line replay; no raw device report capture |
| Low latency, low CPU | exists | 2.7-4.4 microseconds a frame, 0 allocations (`input_bench`) | L | Raw HID pads are read per report; no Windows timing measured |
| Native APIs only | exists | XInput, Raw Input, `HidP_*`, evdev, Gamepad API | - | |
| Works in exported games | exists | `player/main.cpp` loads the project asset | L | Never checked end to end on a Windows export |

### 3.1 The OkayInput platform request

| Requirement | State | Where | Gap |
|---|---|---|---|
| Works outside the engine, with other games | missing | input lives in `okay_engine` | Core library split (section 7), app (section 8) |
| Controller to keys, sticks to mouse, triggers to actions | partial | inside our own games: `.okayremap` `key`, `mouse`, `stick-keys`, `stick-mouse` (section 13.3) | Other programs need virtual output (stage 6) |
| Combinations and input layers | partial | chords and action maps for actions; hold-a-button layers in `.okayremap` (section 13.3) | Layers for other programs (stage 6 and later); combinations as triggers of an output |
| Virtual keyboard and mouse | missing | - | `SendInput` sink (stage 6) |
| Virtual controller | missing | - | Kernel driver, blocked on signing (stage 17) |
| Duplicate and loop guard | missing | - | Tagging and held counts (stage 6) |
| Per-app profiles, auto switch | missing | profiles exist only per game in Prefs | Foreground tracking, profile files (stage 8) |
| Standalone app, tray, autostart | missing | the launcher has a tray icon (`launcher/TrayLogic.hpp`, `TrayWin32.cpp`) | Reuse it in the app (stage 7) |
| Device and output plugins | missing | - | Stage 16 |
| Sleep and crash handling | missing | focus loss only (and that unverified) | Stage 6 and 8 |
| Off switch, restore, compatibility list | missing | - | Section 11 |

## 4. Upgrade versus build new

**Upgrade (keep the class, extend it):**
- `platform::Gamepad`: add an identity struct (vendor, product, version, bus USB/Bluetooth, serial when known), a
  capability set, appended button ids (Misc/Share, Touchpad click, Mute, Paddle 1-4) and extra axes. Saved button ids
  do not move.
- `WinPad` (XInput): vendor/product from the matching Raw Input "IG_" device, battery, Guide.
- `RawPad` / `OwnWin32Hid.cpp`: open the HID handle for writing (rumble, LEDs), hand known pads to a protocol driver.
- `PadSet`, `PadSlots`, `PadProfiles`, `GamepadInfo`, `ControllerMapping`: become the device layer (section 5).
- `Input`: extra buttons and axes, a device-changed counter, touchpad and motion per pad.
- `ActionSet`: a Sequence interaction; binding paths for new controls (`pad:share`, `pad:touchpad`, `gyro:x`, `wheel:...`).
- `InputRecorder`: record and replay through the device layer, tie to scene and seed, a player `--replay` switch.
- Editor Input panel and Input Actions window: merge into one Input Settings section.
- `drivectl::ControlScheme`: fold into the table's Vehicle actions, then delete.

**Build new:**
- Protocol drivers (pure, no OS calls): DualShock 4, DualSense, Switch Pro / Joy-Con report readers and writers.
- Windows touch from `WM_POINTER`.
- Raw Input mouse for relative motion.
- A HID report capture and replay format, and a fake backend that plays it (tests without hardware).
- Calibration model and tool; controller tester; profile files.
- Glyph pictures drawn by us.
- Later: Windows.Gaming.Input (wheels, flight sticks, trigger rumble), force feedback, VR poses.

## 5. Layered architecture

```
L3  Users of the core            engine: components, Controls screen, Input Settings, OkayScript, engine API, nodes
                                  app: OkayInput.exe (live view, configuration, per-app profiles, tray)
L2b Output (new)                  remapping rules -> sinks: engine actions, SendInput keyboard/mouse, VirtualPad (later)
L2  Actions and bindings          Input (state), ActionSet / InputRuntime (one table), InputAsset, PlayerInput,
                                  InputActions (front), RemapModel, Gestures, InputBuffer, InputHaptics, InputRecorder
L1  Device layer                  PadSet (hot-plug, feed), PadSlots, PadProfiles (identity, extras), GamepadInfo
                                  (family, glyph style), ControllerMapping (manual setup), new: Calibration, DeviceInfo
L0b Protocol drivers (new, pure)  DualShock4, DualSense, SwitchPro, generic HID (HidParser, Win32Hid, PadMap)
L0a Platform backends             OwnWin32 (XInput, Raw Input / HID, WM_POINTER), OwnLinux (parked), Web, Xbox UWP
```

Rules: L0 never includes `okay/Input`; L2 and L3 never include an OS header; L0b is pure bytes in, state out (and
state in, bytes out) so it is testable on Linux and shared by Windows HID and Linux hidraw; gameplay reads actions,
not devices, except a short list of device reads (glyphs, rumble, gyro). Keyboard, mouse and touch are devices in L1
too, so "last used device" and prompts treat them the same way.

## 6. Platform reality

### 6.1 What Windows offers natively

| API | Gives | Limits | Plan |
|---|---|---|---|
| XInput (`xinput1_4.dll`, documented) | Xbox pads: sticks, triggers, buttons, two motors; `XInputGetBatteryInformation`; `XInputGetCapabilities` | 4 slots; no vendor/product id; no Guide in the documented API; no trigger motors | Keep for Xbox pads; ids from the matching Raw Input "IG_" device path |
| Raw Input + HID (`RegisterRawInputDevices`, `HidP_*`, `HidD_*`, `CreateFile` + `WriteFile` / `HidD_SetOutputReport`) | Every HID device's input reports, vendor/product ids, product string; output reports to the device | No report descriptor bytes (only `HidP_*` answers); Bluetooth output needs the device's own report format | Generic pads, wheels, sticks; the PlayStation and Nintendo drivers ride on it |
| Raw Input mouse (`RIM_TYPEMOUSE`) | Raw counts, no pointer acceleration | | Relative mouse for looking |
| `WM_POINTER` (Windows 8+) | Touch and pen, several fingers, pressure | | Touch on Windows |
| Windows.Gaming.Input (Windows 10+, WinRT) | Gamepad incl. trigger motors, `RawGameController` (ids, all axes/buttons), RacingWheel, FlightStick, ArcadeStick, force feedback, connect events | WinRT ABI from C++ without a helper library is long-winded; MinGW headers are partial; input only while focused | Stage 14, behind a switch; the Xbox UWP build already has the pure mapping (`XboxInput.hpp`) |
| DirectInput 8 (`dinput8.dll`, ships with Windows) | Force feedback for wheels | Old, COM | Only if HID force feedback is not enough (owner decision 6) |

### 6.2 The PlayStation and Nintendo pads (from public documentation of the report layouts)

These pads do not speak XInput. Their USB and Bluetooth reports are documented publicly by people who studied them
(protocol descriptions, not code). We write our own readers from those byte-layout descriptions and from
captures of the owner's own pads, in our own structure. No code from SDL, hidapi, the Linux kernel drivers or Steam.

| Pad | Ids (vendor:product) | Input | Output (we write) | Notes |
|---|---|---|---|---|
| DualShock 4 | 054C:05C4, 054C:09CC, dongle 054C:0BA0 | USB report 0x01; Bluetooth 0x11 after a feature-report read switches it to full reports | Rumble (2 motors), lightbar colour; Bluetooth output carries a CRC-32 | Gyro, accelerometer, 2-finger touchpad, battery are in the input report |
| DualSense | 054C:0CE6, Edge 054C:0DF2 | USB 0x01; Bluetooth 0x31 | Rumble, lightbar, player LEDs, mute LED, adaptive trigger effects; Bluetooth CRC-32 | HD haptics go through the USB audio channel: platform-restricted, later |
| Switch Pro / Joy-Con | 057E:2009, 057E:2006 / 2007 | Simple report 0x3F until told; full report 0x30 after sub-commands | Sub-commands (report 0x01: set report mode, enable IMU, player lights), HD rumble frames | Joy-Con pairs act as one pad (our choice to join them) |

Calibration data (stick centres, IMU factors) is read from the pads where they store it; until a reader is
checked against the owner's pad, defaults are used and the row stays "unverified".

### 6.3 What cannot be done or tested here

- There are no physical controllers in CI or in this container. No real DualSense, DualShock 4, Switch pad, wheel or
  touch screen has touched this code.
- Proposal: **simulated devices** (a fake backend whose `Gamepad`s are fed by tests, as the current tests already do
  one layer up) and **recorded-report replay**: an opt-in capture switch (`OKAY_HID_CAPTURE=<file>`) on the owner's
  Windows machine writes each HID report with its time to a small file of our own format; the file becomes a test
  fixture that plays the reports back through the same protocol driver in CI. Captures contain only button and stick
  bytes (and the pad's serial, which the capture tool blanks).
- Windows-only behaviour (XInput, Raw Input, `WM_POINTER`, focus) can only be compiled in CI (MinGW cross-compile).
  Each stage says what stays unverified until the owner runs it on Windows.
- Steam, when running, can grab PlayStation and Switch pads and show them as virtual Xbox pads. Then our drivers never
  see them. This is expected; the doc and the toast will say so.

## 7. The shared core library (OkayInput core)

**Built in stage 4 (section 13.4):** the left column below is now the library `okay_input` in `okayinput/`, with the
three seams; what was built differs from this plan where section 13.4 says so. The text below is the plan as written.

Today the input code is compiled into `okay_engine` (`engine/src/Input/`), and the platform layer is already its own
static library, `okay_platform` (`cmake/OkayPlatform.cmake`), which the standalone tools link. Checked include by
include: most input files need only `Core/Prefs`, `Core/StringUtil` and `Math/Mathf`, so the split is mostly moving
files, not rewriting.

| Goes into the core library `okay_input` (new `okayinput/` folder, own CMake target) | Stays in the engine (an adapter over the core) |
|---|---|
| `Input`, `ActionSet`, `InputRuntime`, `InputActions`, `InputAsset`, `PlayerInput`, `RemapModel`, `InputBuffer`, `ActionEditor`, `Haptics`, `InputRecorder`, `InputDebug`, `Gestures`, `GestureRecognizer`, `GamepadInfo`, `ControllerMapping`, `PadSlots`, `PadProfiles` (without its toast call), `PlatformGamepad.hpp` (`PadSet`), `PlatformKeys.hpp`, `Cursor.hpp` | `GameInput.cpp` (reads 20 scene components), `TouchControls.cpp` (scene UI), the toast hook in `PadProfiles` (becomes a callback the engine sets), `UIKeybindField`, `LocalPlayerInput`, OkayScript and visual-script bindings, the editor panels |
| The pad code from `okay_platform`: `Win32XInput.hpp`, `Win32Hid.hpp`, `OwnWin32Hid.cpp`, `HidParser.hpp`, `PadMap.hpp`, `OwnLinuxEvdev.cpp`, the Gamepad API part of the web backend, and the new protocol drivers | Window, GL, audio, keys-from-window events stay in `okay_platform` |
| New: `okayinput/os/win32/` for `SendInput`, low-level hooks, foreground tracking, device notifications | |

Seams the split needs: (1) a small storage interface instead of `Prefs` (the engine passes Prefs; the app passes its own
settings file); (2) `AccessibilitySettings` read through a callback; (3) the pad backend as its own interface
(`okayinput::DeviceBackend`), so the app can read controllers without opening a game window; `okay_platform::Backend`
forwards to it. The core has no scene, renderer or script types. A `branch_lint` rule keeps it that way (no include of
`okay/Scene`, `okay/Components`, `okay/Render`).

Exported games link the core as part of the engine and never need the app.

## 8. The standalone app (OkayInput.exe)

Built like the Browser (`browser/main.cpp`) and the Script Editor (`scripteditor/main.cpp`): OkayUI on the software
painter, `okay_platform` for the window, plus `okay_input`. No engine link (a check fails the build if it creeps in).

| Part | How | Reuse |
|---|---|---|
| Device list and live view | Every device with maker, model, ids, bus, battery; buttons and axes drawn live | Input panel model (`editor/InputDebugger.hpp`), `PadProfiles` |
| Visual configuration | A controller picture with click-to-map, press-to-assign, curves | `ActionEditor`, `RemapModel`, curve editor of the Input panel |
| Test and calibration | Stick circle test, trigger range, dead zone preview, rumble buttons | Calibration model (stage 9) |
| Tray icon | `Shell_NotifyIconW`, menu (Open, Profile, Virtual output on/off, Quit), icon colour shows "remapping active" | `launcher/TrayLogic.hpp` (432) and `TrayWin32.cpp` (261) already do this for the launcher; move the shared part to `shared/` and reuse it (**done in stage 7**: `shared/TrayIcon.hpp`, `shared/TrayWin32.cpp`; the tool tip, not the icon colour, says "remapping active") |
| Start with Windows | Opt-in checkbox writes `HKCU\Software\Microsoft\Windows\CurrentVersion\Run` value `OkayInput`; unticking deletes it | New, small; off by default |
| Profiles | Per-app list, import, export | Section 10 |

It runs in user mode with normal rights. It never asks for administrator rights.

## 9. Virtual output on Windows (honest limits)

| Output | How | Limits we tell the user |
|---|---|---|
| Keyboard and mouse | `SendInput` (documented). Every event we send carries our tag in `dwExtraInfo`; Windows also marks it injected (`LLKHF_INJECTED` / `LLMHF_INJECTED`) | Injected input is visible to every program. Games with anti-cheat may ignore, block or flag it; we do not hide it. `SendInput` cannot reach a program running as administrator when we are not (UIPI); we say so, we do not elevate |
| Reading the real keyboard and mouse for remapping | Low-level hooks (`SetWindowsHookEx` `WH_KEYBOARD_LL`, `WH_MOUSE_LL`) and Raw Input | Hooks run only while the app runs; a hook that is slow is removed by Windows, so the callback only queues |
| Swallowing a remapped key (so the original does not also arrive) | Return non-zero from the low-level hook for that key only, only while a profile says so | Off when virtual output is off; the panic hotkey always passes through; only real keys (another program's injected keys pass); a release is swallowed only after its press was |
| Which key is sent (stage 6) | By scan code (`KEYEVENTF_SCANCODE`), so a letter is the key at that place on a US keyboard, as the engine's own keys are; Pause by its virtual-key code | On an AZERTY keyboard "a" sends the key marked Q. Relative mouse moves go through the Windows pointer speed and "enhance pointer precision" settings |
| Virtual controller (XInput or HID pad) | No documented user-mode API creates one on desktop Windows. It needs a kernel-mode driver: a virtual HID minidriver or a bus driver, written by us from the Windows Driver Kit documentation (ViGEm may not be used or copied, rule 19a) | A kernel driver must be signed through Microsoft's attestation signing, which needs the owner's EV certificate (signing is the owner's, later, rule 14). Until then this stage stays off and unbuilt in releases. The core has a `VirtualPad` output interface now, so the driver plugs in later without a redesign |
| Make an unsupported controller act like a supported one | For games that read keyboard and mouse: map it to keys and mouse (works now). For games that read only XInput: needs the virtual controller driver | Said plainly in the app next to the profile |

**No feedback loops or duplicates.** Our hook ignores any event with our `dwExtraInfo` tag (and counts injected events
from others separately), so what we send is never read back as a press. One owner per output key: two mappings that
press the same virtual key share one held count, and the key is released only when the count reaches zero. The engine,
when it runs, ignores events carrying our tag if the game asks it to (so a game plus the app do not double a press).

## 10. Per-app profiles

| Part | How |
|---|---|
| Which app is in front | `SetWinEventHook(EVENT_SYSTEM_FOREGROUND)` (out of context), then `GetWindowThreadProcessId`, `OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION)`, `QueryFullProcessImageNameW` |
| Matching | By exe name, optionally full path or window title; a default profile when nothing matches |
| Switching | Release every held virtual key first, then load the new profile; no game restart |
| Files | One text file per profile (our format, extends `.okayinput` with device-to-output rules), import and export, shareable |
| Community configs | A folder the app reads and a share button that exports one file. An online catalogue would use our own backend (`docs/platform/okay_backend.md`) later; not in these stages |

## 11. Safety and security

- **One switch turns all virtual output off** (tray menu and app), and a **panic hotkey** (default Ctrl+Alt+Pause,
  never remappable, checked first in the hook) does the same at once.
- **Restore.** On exit, profile switch, sleep (`WM_POWERBROADCAST`), session lock, and crash (an unhandled-exception
  filter plus a tiny watchdog that releases keys if the app dies), every virtual key and button we hold is released.
  Uninstall or "restore original" removes the Run key and the hooks; we change no system setting.
- **Nothing hidden.** The tray icon shows when remapping is active; no hidden window, no service, no driver in user
  stages, no attempt to look like real hardware, no anti-cheat bypass, no injection into other processes (no DLL
  injection, no code in the game).
- **Compatibility list.** A shipped list of games and apps with their known status (works with keys and mouse, blocks
  injected input, needs the virtual pad), shown before a profile is used. Unknown games show the general warning.
- **Anti-cheat.** If a profile's game is on the list as "blocks or flags injected input", the app refuses to run virtual
  output for it and says why.

## 12. Hardware testing

Physical testing needs the owner. Each device row in the docs gets a **Hardware verified** column (date, model,
USB/Bluetooth, who), empty until he tries it. Everything else is tested with capture and replay: the owner records
reports (`OKAY_HID_CAPTURE`, section 6.3) or a session in the app (Record), the files become fixtures, and CI replays
them through the same drivers and the remapping engine. Virtual output is tested by a fake output sink in CI; the real
`SendInput` path only on the owner's PC.

| Device | Hardware verified |
|---|---|
| Keyboard and mouse (player, editor) | not yet |
| Xbox pad (XInput) | not yet |
| DualShock 4 / DualSense | not yet |
| Switch Pro / Joy-Con | not yet |
| Generic HID pad | not yet |
| Wheel / pedals / flight stick | not yet |
| Touch screen | not yet |

## 13. Stage plan (merged)

Each stage is one finished PR that compiles and passes its tests, and says plainly what was run and what stays unverified (CLAUDE.md rules 4 and 4a: no "How to try it" write-ups).
Docs updated in the same PR (this page, input.md, feature map section 8, `docs/status/UNFINISHED.md`, `docs/try_it/`).

| Stage | Goal | Main work | Tests | How the owner tries it |
|---|---|---|---|---|
| 1 | Keyboard and mouse regressions and the focus fix | OS-key-to-action tests for every named key (Windows scan and VK tables, X11, web); no keys fed while unfocused; release all on focus loss; editor Play gets 5 buttons and the sideways wheel | `input_keyboard_mouse`, `platform_win32_pure` keys section | Playground station A; hold W, click another window: the player stops |
| 2 | Device model (**built, section 13.1**) | Identity and capabilities in `platform::Gamepad`, appended buttons and axes, keyboard/mouse/touch as devices, XInput ids via Raw Input, battery | `device_model` | Editor Input panel lists each pad's maker, model, ids, bus, battery |
| 3 | Capture and replay (**built, section 13.2**, except the raw HID bytes) | Controller capture (`.okaypadcap`), replay pads that go through `PadSet` like real ones, player `--pad-capture` / `--pad-replay` tied to scene and seed; raw HID report capture (`OKAY_HID_CAPTURE`) moves to stage 10 | `pad_capture`, `input_replay_determinism` | Record a pad session, send the file; replay a run in the player |
| 4 | Core library split (**built, section 13.4**) | `okayinput/` with `okay_input`; storage and accessibility seams; pad backend interface; include rule in `branch_lint` | every existing input suite unchanged, a link test without `okay_engine` | Nothing changes for players (a regression stage); the release still plays the input playground |
| 5 | Remapping engine (**engine side built: profiles section 13.2, pad to keys and mouse, layers and the editor section 13.3**) | Device-to-output rules in the core: button to key, stick to mouse or keys, trigger to actions, combinations, layers (hold a button to switch), curves; output to a sink | `remap_engine` (fake input, fake sink) | In the engine: playground station "Remap" moves the camera with a pad stick mapped to mouse |
| 6 | Keyboard and mouse virtual output (**built, section 13.5**) | `SendInput` sink, tagging, low-level hooks, loop guard, held-count release, panic hotkey, off switch | `virtual_output_pure` (tags, counts, release on stop) | Stage 7's app; until then a test tool `okay-input-cli --map` |
| 7 | App shell, tray and live view (**built, section 13.6**) | `OkayInput.exe` on OkayUI; device list, live view, tray (shared with the launcher), opt-in autostart, Virtual output toggle | `okayinput_app_model`, tray logic tests | Tools folder: run `OkayInput.exe`, plug in a pad, watch buttons light; tray icon menu |
| 8 | Per-app profiles | Foreground tracking, profile files, import and export, switch without restart, compatibility list | `app_profiles` (matching, switch releases keys) (**unfinished, section 13.7**) | Make a profile for Notepad mapping A to Space; focus Notepad: A types a space; focus another app: it stops |
| 9 | Editor Input Settings, calibration, manual setup | One editor section (Project Settings > Input) with press-to-assign; vehicle store folded in; calibration and tester (shared with the app); Controller Setup in editor and a game menu template | `input_settings_model`, `calibration`, `controller_mapping` | Bind Jump by pressing a pad button; calibrate a stick |
| 10 | DualShock 4 and DualSense | Protocol drivers (buttons, sticks, triggers, touchpad, gyro, battery; rumble, lightbar, LEDs), USB and Bluetooth | driver tests on built reports and owner captures | Plug a PS pad: PlayStation names, rumble, lightbar, gyro and touchpad lines move |
| 11 | Switch Pro and Joy-Con | Start-up commands, full reports, IMU, lights, basic rumble | as stage 10 | Same with a Switch pad |
| 12 | Prompts, glyphs, profiles for players | Our glyph pictures, "device changed" event and nodes, player profile export and import, Settings vibration slider and key-position switch | `glyphs`, `input_profiles`, `vs_node_values` rows | A prompt flips from "E" to a pad button; Export and Import on the Controls screen |
| 13 | Sequences and advanced haptics | Sequence interaction, DualSense adaptive triggers, Xbox trigger rumble (with stage 14) | `action_phases`, driver tests | Down-forward-punch station; trigger resistance station |
| 14 | Wheels, pedals, joysticks | Device kinds, extra axes, Windows.Gaming.Input behind a switch, force feedback | fake-device tests | A wheel steers the Vehicle example; pedals map to throttle and brake |
| 15 | Windows touch | `WM_POINTER` to finger events | pointer section in `platform_win32_pure` | On a touch laptop the on-screen stick works |
| 16 | Plugins | A versioned C interface for device plugins (recognise, read, write) and output plugins, loaded only from the app's `plugins` folder, listed in the app, off until enabled | `input_plugins` with a test plugin | Drop the example plugin in the folder; it appears in the device list |
| 17 | Virtual controller driver | Our own virtual HID or bus driver from the WDK docs, the `VirtualPad` sink | driver logic pure tests; the driver only on a signed test machine | **Blocked**: needs the owner's EV certificate and attestation signing; not in releases until then |
| Later | VR | Pose devices; our own OpenXR runtime loader | - | Not on the release until built |

### 13.1 Stage 2 status (2026-11-30, branch `claude2/okayinput-2`)

Owner request of 2026-11-30: "i want the launcher/editor to recognize the controllers like steam does".

| Part | Where | State |
|---|---|---|
| Device identity: vendor / product id, model name, type, connection, capabilities, battery, player slot, stable id across replugs | `okayinput/include/okay/Input/DeviceModel.hpp`, `okayinput/src/DeviceModel.cpp` | Built, tested (`device_model`) |
| Events `Connected`, `Disconnected`, `ActiveChanged`; keyboard and mouse as one device | `DeviceRegistry` | Built, tested |
| `platform::Gamepad::Bus()` and `Serial()` (USB, Bluetooth, wireless receiver, virtual) | `engine/include/okay/Platform/Platform.hpp` | Built |
| Windows: XInput slots paired with Raw Input "IG_" devices for their ids; battery from `XInputGetBatteryInformation`; `XINPUT_CAPS_WIRELESS`; Bluetooth paths; hot-plug through `WM_INPUT_DEVICE_CHANGE` and the existing `WM_DEVICECHANGE` hint | `engine/src/Platform/Win32PadIdentity.hpp` (pure, tested), `OwnWin32.cpp` (`WinPad`, `ServiceXInput`, new `PairXInputDevices`, `XInfo`, `XIdentityOf`, `XBus`, `LoadXInput`), `OwnWin32Hid.cpp` (`RawPads::Impl::Add` / `Remove`, `PopXInputDevice`, `RawPad::Bus`) | Compile-only (MinGW); pairing rules tested with fake data |
| Linux evdev ids (`EVIOCGID`, `EVIOCGUNIQ`) | `OwnLinuxEvdev.cpp`, `OwnLinux.hpp` | Tested through the pipe harness |
| Id table (Microsoft, Sony, Nintendo, Valve ... ) and model names | `GamepadInfo.cpp` (the existing table), `DeviceModel.cpp` (`MakerName`, `ControllerProductName`) | Tested |
| Prompt glyphs per style (A B X Y; Cross Circle Square Triangle as drawn shapes; Nintendo B A Y X) following the device used last | `PromptGlyphFor`, `ActivePromptStyle`, `shared/ControllersPageUI.hpp` (`DrawPromptGlyph`, `DrawPromptRow`) | Tested (choice); drawing headless only |
| Controllers page: list (name, type, connection, battery, player), live test view, menu-navigation switch | `shared/ControllersPageUI.hpp`; launcher Settings > Controllers; editor Project Settings > Input > Controllers (decision 4) | Tested headless (`controllers_page_ui`); never opened on Windows |
| Toasts on connect and disconnect with a pad picture of our own | launcher `ControllerToast`, OkayUI toast kind 3 (editor, outside Play) | Not run in a window |
| OkayUI gamepad navigation (D-pad / left stick move, A select, B back, LB / RB tabs); launcher on by default, editor off and never during Play | `okayui/include/okay/UI/OkayUIGamepadNav.hpp`, `OkayUI.cpp` (`padNavigate`, `navFrameStart`, `InvisibleButton`), `OkayUI_Tabs.cpp` | Tested headless (`okayui_gamepad_nav`) |

Not done in stage 2: the appended buttons and axes (Share, touchpad click, paddles) and the PlayStation / Switch protocol
drivers (stages 10, 11: those pads still read through the generic HID layout); battery for Raw Input pads and on Linux;
glyph artwork files (stage 12); manual setup from these pages (stage 9). Unverified on Windows: everything in the Windows
row above, the launcher and editor pages, the toasts. Known limits: a slot whose "IG_" device arrives after it connects
is announced as "Xbox controller" and renamed a moment later; two different Xbox models connected within the same
moment may be paired the wrong way round (the pairing says "guess"); Steam, when running, can hide PlayStation and
Switch pads behind virtual Xbox pads (section 6.3).

### 13.2 Stage 3 status, and remapping profiles (2026-11-30, branch `claude2/okayinput-3`)

Built on top of stage 2. Order: stage 3 as planned. Stage 4 (the core library split) is a move of files with no new
behaviour, so it was left for later; the engine half of stage 5 (remapping a controller before the game's actions see
it) was built now, because it needs no output sink and no app. The other half of stage 5 (pad to keys or mouse, layers)
and stage 6 (virtual output to other programs) are not started: no `SendInput`, no virtual device.

| Part | Where | State |
|---|---|---|
| Capture file `.okaypadcap` (text, version 1): per controller a connect record (ids, bus, type, raw counts, battery, name; never the serial), a state record only when something changed (six axes, 15 buttons, battery, raw axes, buttons, hats), unplug, end; frame number and milliseconds on every record; a reader that refuses bad or oversized files with the line number | `okayinput/include/okay/Input/PadCapture.hpp`, `okayinput/src/PadCapture.cpp` (`PadCapture`, `PadRecorder`) | Built, tested (`pad_capture`) |
| Replay: `ReplayGamepad` (a `platform::Gamepad`, bus "virtual") fed by `PadReplay`, attached to and removed from the same `PadSet` as real pads, so slots, the device model, Controller Setup mappings, remapping, Input and actions all run as live; by frame (deterministic) or by milliseconds | `PadCapture.hpp` (`ReplayGamepad`, `PadReplay`) | Built, tested: a replay matches the live run bit for bit on every frame (`input_replay_determinism`) |
| Player: `--pad-capture FILE` (or `OKAY_PAD_CAPTURE`) writes the capture every 5 seconds and on exit, with `note scene=<path>` and the random seed it sets; `--pad-replay FILE` (or `OKAY_PAD_REPLAY`) seeds `Random::Shared()` with the capture's seed, ignores real controllers, warns when the scene differs and logs when it ends | `PadStreamSession` in `PadCapture.hpp`, `player/main.cpp` | Compiles; not run in a window or on Windows |
| Remapping profile `.okayremap` (text, version 1): device blocks (any, type, USB id, name, one device's stable id; the most exact wins), button to button, swap, off, triggers as buttons and buttons as triggers, swapped sticks, inverted axes, per stick or trigger dead zone, outer zone, curve, sensitivity, radial or axial | `okayinput/include/okay/Input/PadRemap.hpp`, `okayinput/src/PadRemap.cpp` | Built, tested (`pad_remap`) |
| Applied before Input: `FeedPadAt` runs a pad that has a block through `ProcessRemapped` (the block's numbers replace the player's `GamepadSettings` for that stick or trigger); a pad without a block is fed exactly as before (tested equal value for value) | `Input/PlatformGamepad.hpp` | Built, tested |
| Per game and per player: the game's `Assets/input.okayremap` (shipped by the export, read by the player and by the editor's Play) and the player's `<saves>/input.okayremap` or `OKAY_PAD_REMAP=<file>`; a player block wins | `PadRemaps`, `player/main.cpp`, `editor/EditorState.cpp` (`Play`), `editor/BuildGame.cpp` | Loading tested; the export copy and the editor path compile only |

Not done: raw HID report capture (`OKAY_HID_CAPTURE`): the bytes are only useful with the protocol drivers that read them,
so it moves to stage 10. No screen to edit a remapping profile yet (the file is written by hand; the Controllers page
and the Controls screen are the places for it, stage 9 or 12). No capture or replay button in the editor or the
launcher. Keyboard and mouse are not in the capture (the older `InputRecorder`, `okayinputrec 1`, still records the
finished keyboard, mouse and pad state per frame). Unverified: everything on Windows, the player switches in a real run,
the export copying the profile, and any real controller.

### 13.3 Stage 5, engine side, and the remapping editor (2026-11-30, branch `claude2/okayinput-4`)

Built on top of stage 3. Everything here happens inside our own program: the pad's presses become the game's own keys and
mouse through Input, as if pressed. Nothing is sent to Windows or to other programs: no `SendInput`, no virtual device,
no driver, no hook. That is stage 6, separate and later.

| Part | Where | State |
|---|---|---|
| New `.okayremap` lines (still version 1; an older build skips them with a warning): `key <button> <key>`, `mouse <button> left\|right\|middle\|back\|forward`, `stick-keys left\|right <up> <left> <down> <right>`, `stick-mouse left\|right <px per s>`, `stick-pad`, `layer <name> hold <button>` (up to 8 per block; a layer holds only button and stick lines) | `okayinput/include/okay/Input/PadRemap.hpp`, `okayinput/src/PadRemap.cpp` (`ParsePadRemap`, `WritePadRemap`, `KeyToken`) | Built, tested (`pad_to_keys`: read, write, read again to the same text; every key name round-trips; errors with the line) |
| Pad to keys and mouse: `ProcessWithOutputs` gives the pad part plus the keys held, the mouse buttons held and the pointer movement (speed x frame time, capped at 0.25 s); a button or stick that sends keys or the mouse reads idle to the game; a layer's hold button does nothing else; the first held layer wins; keys are a state each frame, so nothing sticks when a layer changes mid-press | `ProcessWithOutputs`, `PadOutputs`, `FeedPadAt` and `PadSet::Feed(keys, dt)` in `Input/PlatformGamepad.hpp` | Built, tested through `PadSet`, Input and `InputActions` (`pad_to_keys`) |
| The hosts: the player and the editor's Play add the pad's keys to the keys they feed (through `PadSet::Feed`), its mouse buttons to the mouse buttons, and its movement to the locked pointer's virtual position, or on top of a free pointer until the real mouse moves (`PadPointer`, kept inside the window) | `player/main.cpp`, `editor/main.cpp` | Compiles; tested through the same calls in `pad_to_keys`; not run in a window |
| The player's profile for every game: the launcher saves `input.okayremap` in the per-user OkaySpace folder (`padremap::SharedUserFile`, next to `appearance.json`); a game uses it when its save folder has no `input.okayremap` of its own (and `OKAY_PAD_REMAP` still wins) | `PadRemap.cpp`, `player/main.cpp` | Compiles; the file choice is not run in a real game |
| Remapping editor model: choose a pad (default scope: its model; also this controller only, its name, its type, every controller), rebind, swap, turn off, a game key, a mouse button, sticks (swap, invert, dead zone, outer zone, curve, sensitivity; four keys or the mouse), triggers, layers; "press a button" ignores buttons already held until they are let go; live preview through the unsaved block; save drops blocks that change nothing; open reports a broken file and leaves it alone | `okayinput/include/okay/Input/PadRemapEditor.hpp`, `okayinput/src/PadRemapEditor.cpp` | Built, tested (`pad_remap_editor`) |
| The editor on the Controllers page, under the test view ("Remap this controller"): launcher Settings > Controllers saves the player's profile for every game, editor Project Settings > Input > Controllers the game's `Assets/input.okayremap`; works with the mouse, the keyboard ("Press a key...") and a controller (gamepad navigation; while it waits for a press, and until the buttons are let go, the pad moves no menu); a curve graph per stick with a dot where the stick is; a second test view shows what the game gets, with the keys, mouse buttons, pointer speed and layer in force | `shared/ControllersPageUI.hpp` (`DrawRemapEditor`, `PressedGameKey`, `HeldFromPads`), `launcher/main.cpp`, `editor/main.cpp` | Drawn and worked headless (`controllers_page_ui`); MinGW syntax check of the launcher and editor; never opened on Windows |

Not done: other programs (stage 6: `SendInput`, hooks, the app); combinations ("A+B sends a key"), toggled layers,
turbo and the mouse wheel as outputs; a trigger's pull as an analog key (a key is on past half); saving from the game's own
Controls screen (stage 12); undo inside the editor (only "Undo changes" back to the saved file). The editor's Play loads
only the game's profile, not the player's. Unverified: everything on Windows and with a real controller, the pointer
feel of `stick-mouse` in a real game, and the launcher and editor pages in a real window.

### 13.4 Stage 4 status: the core library split (2026-11-30, branch `claude2/okayinput-5`)

Built on top of stages 1, 2, 3 and 5's engine side (all merged). **A regression stage: players and game makers notice
nothing.** No new feature, no new setting, no file format change; the release plays the input playground as before.
Moving the files and putting three small interfaces where the engine was called is all it does.

| Part | Where | State |
|---|---|---|
| The library `okay_input` (alias `okay::input`): Input (the state), the device model, `PadSet`, pad slots and profiles, Controller Setup mappings, capture and replay, remapping profiles and the remapping engine, the remapping editor model, actions (`ActionSet`, `InputRuntime`, `InputActions`, `InputAsset`, `PlayerInput`, `RemapModel`, `ActionEditor`), gestures, rumble patterns, the recorder and the debugger's log, `VirtualPad` | `okayinput/CMakeLists.txt`, `okayinput/include/okay/Input/` (26 headers), `okayinput/src/` (21 files) | Built; moved with `git mv`, the code unchanged except the calls listed in the next rows |
| Same include names: the headers are still `okay/Input/...`; `okay_engine` links `okay_input` PUBLIC, so no game, editor, launcher, player or test file changed | `engine/CMakeLists.txt` | Built; every input suite passes unchanged (below) |
| Stays in the engine: `GameInput` (reads scene components), `TouchControls.cpp` (scene UI), `PlatformKeys.hpp` (window keys from `okay::platform`) | `engine/include/okay/Input/`, `engine/src/Input/` | Unchanged |
| Seam 1, storage: key / value settings (bindings, rumble strength, key-position switch, Controller Setup mappings) and the per-user folder (the player's `input.okayremap`, making its folder) | `okay/Input/InputHost.hpp` (`okayinput::Storage`) | Built; the engine passes Prefs and Paths; without a host, an in-memory store and no per-user folder |
| Seam 2, accessibility: "hold to ..." actions that toggle | `okayinput::Accessibility` | Built; the engine passes `okay::Accessibility`; without a host nothing toggles |
| Seam 3, the controller source: count, open, the clock | `okayinput::DeviceBackend`; `platform::Gamepad` moved unchanged to `engine/include/okay/Platform/Gamepad.hpp` (Platform.hpp includes it) | Built; the engine forwards to `okay::platform::Default()` and `platform::TicksMs()` on every call; a fake source plugs in the same way (test `okay_input_alone`) |
| The connect / disconnect toast (when no handler was set) | `okayinput::SetHostToast` | Built; the engine shows it with the script UI's toast, as before |
| The engine fills the seams before `main()` | `engine/src/Input/EngineInputHost.cpp`, compiled once (object library `okay_input_host`) and given to every program that links the engine (an INTERFACE source), so the linker cannot drop it | Built; the Xbox UWP target compiles the same file into the app (`platform/xbox_uwp/engine/CMakeLists.txt`, uncompiled like the rest of that target) |
| The include rule: nothing in `okayinput/` includes an engine header except five header-only files (`okay/Math/Mathf.hpp`, `okay/Math/Vec2.hpp`, `okay/Core/StringUtil.hpp`, `okay/Core/StringId.hpp`, `okay/Platform/Gamepad.hpp`) | `scripts/branch_lint.py okayinput` (part of `all`, an error), also the test `okay_input_no_engine` | Built, tested (a planted `okay/Scene/Scene.hpp` include fails both) |
| The link test: a program built against `okay_input` alone (no `okay_engine`, no `okay_platform`) runs the core with its default seams, a fake controller source through `PadSet`, the device model, Input and an action, a remapping profile, a capture written and read back, and the host's hooks | `okayinput/tests/test_okay_input_alone.cpp` (test `okay_input_alone`) | Built, tested (Linux) |

Differences from section 7's plan: the pad code of `okay_platform` (`Win32XInput.hpp`, `Win32Hid.hpp`, `OwnWin32Hid.cpp`,
`HidParser.hpp`, `PadMap.hpp`, `OwnLinuxEvdev.cpp`, the web Gamepad API) did **not** move: it is still read through
`okay::platform` and reaches the core through the engine's `DeviceBackend`; moving it is part of the app work (stage 7) or
later. `PlatformKeys.hpp` and `Cursor.hpp`: `PlatformKeys` stays in the engine (it needs `okay::platform`'s keys and
backend); `Cursor.hpp` moved. The core may include five header-only engine files instead of none (like the installer
core's list); none of them is linked. Capture and profile files are still read and written with the standard library at
the path the host gives; only the per-user folder comes from storage. No `okayinput/os/win32/` yet (stages 6 to 8).

Unverified: nothing runs on Windows here. The MinGW `-Wall -Wextra` compile of the moved files, the new files and the Win32
pad backend (`OwnWin32.cpp`, `OwnWin32Hid.cpp`) is the only Windows check; the Xbox UWP target is not compiled anywhere.
The release itself (launcher, editor, player) was not built or run for this change.

### 13.5 Stage 6 status: keyboard and mouse virtual output (2026-11-30, branch `claude2/okayinput-6`)

Built on top of stage 4 (branch `claude2/okayinput-5`, PR #1494, not merged when this was written). **This is the first
OkayInput code that reaches other programs.** It is off by default and only the test tool turns it on.

| Part | Where | State |
|---|---|---|
| The controller between the remapping engine and the output: off until `Enable`; a held count per key (two mappings that press the same key share one press; Shift and Left Shift are one key) and per mouse button; whole-pixel moves with the rest kept for the next frame; releases first, then presses | `okay/Input/VirtualOutput.hpp`, `okayinput/src/VirtualOutput.cpp` (`VirtualOutput`) | Built, tested (`virtual_output_pure`) |
| Release of everything we hold on: off (`Disable`), a profile change (`SetRules`), the panic hotkey, the end of the program (the destructor is the guard object), a crash or closing the console (best effort: `EmergencyRelease` from an unhandled-exception filter and a console handler, without waiting for the lock) | `VirtualOutput`, `Win32VirtualOutput.cpp` (`InstallCrashRelease`) | Built; tested except the crash and console paths on Windows |
| Our tag: every event carries `dwExtraInfo` = `vout::kTag` (0x4F4B4936, "OKI6"); the hooks pass our own events untouched and never count them as presses (the loop guard); Windows also marks them injected and we do not hide that | `vout::kTag`, `SendInputSink`, `OnHookKey` / `OnHookMouse` | Built, tested; the real round trip through Windows ran under Wine (below) |
| The `SendInput` sink: keys by scan code plus `KEYEVENTF_EXTENDEDKEY` for E0 keys (Pause by its virtual-key code), mouse moves (relative), the five buttons (`XBUTTON1` / `XBUTTON2` for back and forward) and the wheel (120 a notch); the INPUT fields are worked out by a pure function and the SDK's values are checked by `static_assert` | `vout::ToWinInput`, `vout::WinKeyFor` / `KeyFromWin` (the 103-key table, both ways), `okayinput/os/win32/Win32VirtualOutput.cpp` | Built, tested (tables and fields on Linux; the sink under Wine) |
| Low-level hooks (`WH_KEYBOARD_LL`, `WH_MOUSE_LL`) on their own thread with a message loop, started only while virtual output is on; the callback only decides and queues (it never sends), so it returns at once; the mouse hook only counts | `win32::Hooks`, `VirtualOutput::OnHookKey`, `OnHookMouse`, `Pump` | Built, tested (logic on Linux, the hook path under Wine) |
| Swallowing (decision 14): only real keys a profile names with the new `.okayremap` lines `keyboard-map <from> <to>` (swallow `from`, send `to`, auto-repeat passed on) and `keyboard-block <key>`; only while on; never Pause; another program's injected keys pass; a key held since before "on" goes up normally; "shift" names both Shift keys (likewise Ctrl and Alt) | `PadRemap.hpp` (`KeyboardRule`, still version 1: an older build skips the lines with a warning), `vout::KeyboardRules`, `OnHookKey` | Built, tested |
| The panic hotkey Ctrl+Alt+Pause (decision 13): checked in the hook first, before anything is swallowed, also when the profile blocks Ctrl; Ctrl+Pause arrives as `VK_CANCEL` and is read as Pause; our own (tagged) Ctrl, Alt or Pause never count; it turns output off in the hook at once and the next `Pump` releases everything; it is never swallowed and a profile cannot name Pause (the reader refuses it) | `OnHookKey`, `ParsePadRemap` | Built, tested (and under Wine) |
| The off switch: on only with `--virtual-output` or the setting `OKAY_INPUT_VIRTUAL_OUTPUT=1`; a log line `[okayinput] virtual output ON (...)` / `OFF (...)` with the reason | `vout::OutputRequested`, `Enable` / `Disable` | Built, tested |
| Test tool `okay-input-cli --map <profile> [--virtual-output] [--replay <capture>] [--seconds N] [--quiet]`, `--keys`: runs a profile on the controllers plugged in (through `okay::platform`) or a capture, and prints every event with the time. Without the flag it is a dry run (no hooks, nothing sent). The Linux build always uses the fake sink. Ctrl+C (and Ctrl+Break) ends it and releases everything. Shipped in the Windows release's `Tools/` folder | `tools/okay-input-cli/`, `scripts/build-windows-dist.sh` | Built; tested on Linux (`okay_input_cli_replay`); the MinGW build ran under Wine with a capture |
| A probe of the real Windows path: hooks start, our key and mouse move come back to our hooks as ours, another program's injected key is counted apart and not swallowed, Ctrl+Alt+Pause (injected without our tag) turns output off from the hook and everything is released, hooks stop | `okayinput/tests/win32_virtual_output_probe.cpp`, `okayinput/tests/run_win32_probe.sh` (MinGW, then Wine with its own prefix) | 15 of 15 passed under Wine (not a ctest: it sends input to the desktop it runs on) |

What was run: `virtual_output_pure` (258 checks), `okay_input_cli_replay`, `okay_input_alone`, `okay_input_no_engine` on
Linux; the same pure test built with MinGW and run under Wine (258 checks); the probe and the CLI under Wine
(`run_win32_probe.sh`). MinGW `-Wall -Wextra` compiles every new file without a warning.

Unverified: **nothing ran on real Windows.** Wine is not Windows: under Wine no real keyboard was pressed, so the
swallowing of a real key, the panic hotkey from a real keyboard, games reading the scan codes, the pointer settings'
effect on moves, the crash filter and the console handler were not seen on a real PC. No real controller was used (a
capture drove the CLI).

Honest limits (also section 9): injected input is visible to every program and marked injected; games with anti-cheat
may ignore, block or flag it; it does not reach a program running as administrator (UIPI): no elevation, no UIAccess, no
driver, no system setting changed. Letters are sent by position (a US layout's places). A symbol that needs Shift ('!', '|')
is not a key of its own and is not sent. When the CLI's own console has
focus, Ctrl+Alt+Pause can also reach the console as Ctrl+Break; the CLI treats that as "stop" and releases everything.

Not done: the wheel has no `.okayremap` line yet (the sink and the controller send it; nothing in a profile asks for it);
combinations, turbo and toggled layers (stage 5 leftovers); the mouse hook only counts (no mouse-button remapping); the
watchdog process that releases keys if the app is killed outright (section 11) and the `WM_POWERBROADCAST` / session-lock
releases were built with stage 7's app (section 13.6); per-app profiles and the compatibility list are stage 8; the
engine ignoring events with our tag (section 9) is not wired.

### 13.6 Stage 7 status: OkayInput.exe, the app (2026-12-05, branch `claude2/okayinput-7`)

Built on top of stage 6 (merged, #1498). **The first program a person runs for OkayInput.** It ships in the release's
`Tools/` folder (`scripts/build-windows-dist.sh`), nothing starts it, and "Start with Windows" is off until ticked
(decisions 10 and 11). Virtual output is OFF at every start and is never saved as on.

| Part | Where | State |
|---|---|---|
| The model, with no window and no OS calls: devices (through `PadSet` and the device model), profiles (`.okayremap` files in the app's `profiles` folder; "Default" made on the first start; new with a checked name, choose, load again after the editor saved; the choice kept in `okayinput.cfg`), the output switch (on needs a chosen profile and working hooks; off, a profile change and an unplugged controller release everything), the panic hotkey noticed after the hook turned output off, system events, Start with Windows | `okayinputapp/AppModel.hpp`, `AppModel.cpp` (library `okay_input_app`: `okay_input` and the header-only `shared/TrayIcon.hpp`, no engine, no OkayUI) | Built, tested (`okayinput_app_model`, 140 checks) |
| The window on OkayUI: a header with the output switch, the panic hotkey and the honest limits; tabs Controllers (the launcher's Controllers page, `shared/ControllersPageUI.hpp`: the list with maker, model, connection, battery, the live view, and "Remap this controller" on the chosen profile's file), Profiles, Settings (Start with Windows), Log | `okayinputapp/AppUI.cpp`, `okayinputapp/main.cpp` (`shared/OkayUIFrameLoop.hpp` RunProgram; the frame loop now hands every event to the program first, so the app gets controller events and can keep the window's close for the tray) | Built; started under Xvfb (`okayinput_program_window_starts`); the drawing itself is not checked picture by picture |
| The tray: the launcher's tray code, moved to `shared/` and used by both (the menu item, the icon's messages, the shell interface in `shared/TrayIcon.hpp`; `shared/TrayWin32.cpp` with a per-program class name, and optionally passing on sleep, lock and sign-out). OkayInput's menu: Open OkayInput, Profile (radio list), Virtual output ON / off, "Panic hotkey Ctrl+Alt+Pause turns it off" (greyed), Start with Windows, Quit. The tool tip and the window's title say when output is on. The X hides to the tray only when the icon is there; without it the X ends the program; the icon lost while hidden brings the window back | `okayinputapp/AppTray.hpp`, `shared/TrayIcon.hpp`, `shared/TrayWin32.cpp`, `launcher/TrayLogic.hpp` (now includes the shared header) | Built, tested (`okayinput_app_tray`, 59 checks; `launcher_tray` and `launcher_notify` unchanged) |
| Start with Windows: opt-in; ticking writes the value `OkayInput` = `"<path>\OkayInput.exe" --tray` to `HKCU\Software\Microsoft\Windows\CurrentVersion\Run`, unticking deletes it; a value that names another path shows unticked | `AutostartStore`, `AutostartCommand`, `RegistryAutostart` in `okayinputapp/AppHost.cpp` | Built; tested with a fake store; the registry code compiles and links with MinGW only |
| Sleep, lock, disconnect, sign-out: `WM_POWERBROADCAST` (`PBT_APMSUSPEND`), `WM_WTSSESSION_CHANGE` (lock, console or remote disconnect, logoff; the tray window registers with `WTSRegisterSessionNotification`) and `WM_ENDSESSION` turn output off and release everything; waking and unlocking do not turn it back on (the safe default: the person turns it on again) | `ClassifySystemMessage` in `okayinputapp/Watchdog.hpp`, `AppModel::OnSystemEvent`; the values are checked against the SDK with `static_assert` in `AppHost.cpp` | Built, tested (`okayinput_app_model`, `okayinput_watchdog`) |
| The watchdog (left over from stage 6): while output is on, the keys and buttons sent down are written to `held-<pid>.txt` in the app's folder whenever they change (a temporary file renamed over the old one); the first time output turns on, the app starts `OkayInput.exe --watchdog <pid> <file>` (no window). The watchdog waits on the app's process; if the app ended with the file still there (killed, or a crash past its own filter) it sends a key up for every key and a button up for every button, tagged like everything we send, writes `watchdog.log`, and removes the file. A clean exit deletes the file, so the watchdog sends nothing | `okayinputapp/Watchdog.hpp`, `Watchdog.cpp` (the file, the loop), `AppHost.cpp` (`CreateProcessW`, `OpenProcess(SYNCHRONIZE)` + `WaitForSingleObject`; `kill(pid, 0)` on Linux) | Built, tested (`okayinput_watchdog`, 61 checks; `okayinput_watchdog_process`: the real program in watchdog mode, its stand-in app killed with Space, A and the left button held, all three released and the file removed; then a clean exit with nothing sent) |

What was run: on Linux, the five tests above and `launcher_tray`, `launcher_notify`, `virtual_output_pure`,
`okay_input_alone`, `okay_input_no_engine`, `okay_input_cli_replay`. MinGW `-Wall -Wextra`: every new and changed file
compiles without a warning, and the model, the watchdog and the OS file link into a Windows program with the three
tests (not run: there is no Wine here).

Unverified: **nothing ran on Windows.** The tray icon and its menu, the Run value, the sleep and lock messages, the
watchdog process (starting it, waiting on the app, `SendInput` from it) and the hooks inside the app are compiled and
linked only. No real controller was used.

Differences from section 8's plan: the icon does not change colour when output is on (the tool tip and the window's title
say so instead); the window links the engine, because OkayUI does (`okay_ui` links `okay::engine`): the "no engine
link" rule holds for the model library `okay_input_app`, which the tests link alone; the app lives in `okayinputapp/`,
not `okayinput/`, so the core's include rule (`branch_lint.py okayinput`) stays as it is. Visual configuration with a
controller picture, test and calibration and rumble buttons are stage 9; per-app profiles, import and export and the
compatibility list are stage 8. Not enforced: one copy of the app per machine. "End process tree" in Task Manager ends
the watchdog too, and then nothing releases the keys (killing only `OkayInput.exe` is covered).

### 13.7 Stage 8 status: per-app profiles (2026-12-05, branch `claude2/okayinput-8`): **UNFINISHED, paused**

**Unfinished.** Work stopped when the owner moved priorities to OkayScript and OkayRenderer. Nothing here is used by the app yet.

| Part | Where | State |
|---|---|---|
| `app` lines in `.okayremap` (`app exe <name> [title <p>]`, `app path <pattern> [title <p>]`, `app title <p>`, `app default`; quotes for spaces; strict checks; at most 32) | `PadRemap.hpp` (`AppRule`, `AppRuleLine`, `ValidAppRule`), `PadRemap.cpp` (read and write) | Written; compiles (`-Wall -Wextra`, no warnings); **no tests yet**. An older build skips the lines with a warning |
| Matching (exact path > exact exe > path pattern > exe pattern > title only; a title narrows; more literal characters win; a tie goes to the earlier profile), the default profile, the compatibility list (higher rights or unreadable process, a small built-in list of file names, the person's own names), strict import checks, `ForegroundApp`, `ForegroundSource`, `FakeForeground` | `okayinputapp/AppProfiles.hpp`, `AppProfiles.cpp` | Written; compiles alone; **not in CMake, not tested** |
| Not started | | the Windows foreground source (`SetWinEventHook` `EVENT_SYSTEM_FOREGROUND`), the model's switching (release first, pause for listed apps), the Profiles tab section, import and export buttons, the tray's profile line, the `app_profiles` test, the model test additions, the Windows probe |

What was run: only a compile check (`g++ -fsyntax-only -Wall -Wextra`) of `PadRemap.cpp` and `AppProfiles.cpp`. No test was built or run. Nothing ran on Windows.

### Stage 1 status (2026-11-29, branch `claude2/okayinput-1`)

**The bug, confirmed from the code.** `OwnWin32.cpp` answered `Backend::IsKeyDown` with `GetAsyncKeyState` and the buttons
of `MouseState` with `GetAsyncKeyState(VK_LBUTTON / VK_MBUTTON / VK_RBUTTON)`. Both read the keyboard and mouse whichever
program has the focus, and `player/main.cpp` polls `IsKeyDown` every frame (`AppendHeldMainKeys`, `AppendExtendedKeys`)
whether or not its window is focused. So keys typed into another window moved the player, and clicks in another program
clicked in the game. The X11 backend did the same with `XQueryKeymap` and `XQueryPointer`; the new Xvfb case fails 4
checks with the old X11 code and passes with the new.

**What changed.**
- `engine/src/Platform/HeldInput.hpp` (new, pure): the keys and buttons a backend's own windows saw held; `ReleaseAll`
  empties it and appends KeyUp / MouseButtonUp events.
- `engine/src/Platform/Win32KeyMouse.hpp` (new, pure): the key, button, wheel, focus, capture and mouse-move decisions of
  the window procedure, written from Microsoft's documentation of the keyboard and mouse messages.
- `OwnWin32.cpp`: `IsKeyDown`, `MouseState` buttons and `ModState` from the table; released on `WM_KILLFOCUS` to a window
  that is not ours, `WM_ACTIVATEAPP(FALSE)` and `WM_CAPTURECHANGED` to another window; both-Shift release; every named key
  (before: letters, digits, F-keys and 15 names only); `KeyForChar` follows the layout (`VkKeyScanExW`,
  `MapVirtualKeyExW`, cached per layout); a key-down with "was down" set counts as a press when our table did not hold it
  (back from alt-tab with the key still down); locked mouse never re-centres into another program's window and does not
  turn the camera while unfocused; `MouseState` position is measured from our window, not the foreground program's.
  `GlobalMouseState` keeps `GetAsyncKeyState` on purpose (it is the whole-desktop query).
- `OwnLinuxX11.cpp`: the same table, released on `FocusOut`.
- Editor Play: all five buttons and both wheels. Captured mouse: the player's `InputMouseMask`. Wheel: new
  `FeedMouseWheelEvent` (the same two calls the player makes; the player keeps its own text because `input_wiring` checks
  it). Free mouse: new `GameViewButtons` for the "pressed on the Game view" rule; the side buttons come from the
  platform's held buttons.

**Tests.** `input_keyboard_mouse` (new: Windows messages through the pure code to Input to actions, fed as the player feeds
them), `platform_win32_pure` keyboard and mouse section (all 105 named keys by scan code), `platform_window_own` focus case
(a second X client takes the focus), `editor_play_input` source guards.

**Not done or unverified.** Nothing of this ran on Windows: alt-tab, the Start menu, the both-Shift rule, `KeyForChar` on
AZERTY, side buttons and `WM_CAPTURECHANGED` are compiled with MinGW and tested only through the pure code. The plan's
"web key table" item needed no change (the web backend already releases keys on blur). A side-button click shorter than
one frame in the editor's Play is not caught (the player catches it through `FeedMouseTap`). Keys held while focus moves
between two windows of our own on X11 are released (Windows keeps them). Relative mouse is still `WM_MOUSEMOVE` plus
re-centring, not Raw Input (a later stage).
### 13.1 Stage 2 status (2026-11-30, branch `claude2/okayinput-2`)

Owner request of 2026-11-30: "i want the launcher/editor to recognize the controllers like steam does".

| Part | Where | State |
|---|---|---|
| Device identity: vendor / product id, model name, type, connection, capabilities, battery, player slot, stable id across replugs | `okayinput/include/okay/Input/DeviceModel.hpp`, `okayinput/src/DeviceModel.cpp` | Built, tested (`device_model`) |
| Events `Connected`, `Disconnected`, `ActiveChanged`; keyboard and mouse as one device | `DeviceRegistry` | Built, tested |
| `platform::Gamepad::Bus()` and `Serial()` (USB, Bluetooth, wireless receiver, virtual) | `engine/include/okay/Platform/Platform.hpp` | Built |
| Windows: XInput slots paired with Raw Input "IG_" devices for their ids; battery from `XInputGetBatteryInformation`; `XINPUT_CAPS_WIRELESS`; Bluetooth paths; hot-plug through `WM_INPUT_DEVICE_CHANGE` and the existing `WM_DEVICECHANGE` hint | `engine/src/Platform/Win32PadIdentity.hpp` (pure, tested), `OwnWin32.cpp` (`WinPad`, `ServiceXInput`, new `PairXInputDevices`, `XInfo`, `XIdentityOf`, `XBus`, `LoadXInput`), `OwnWin32Hid.cpp` (`RawPads::Impl::Add` / `Remove`, `PopXInputDevice`, `RawPad::Bus`) | Compile-only (MinGW); pairing rules tested with fake data |
| Linux evdev ids (`EVIOCGID`, `EVIOCGUNIQ`) | `OwnLinuxEvdev.cpp`, `OwnLinux.hpp` | Tested through the pipe harness |
| Id table (Microsoft, Sony, Nintendo, Valve ... ) and model names | `GamepadInfo.cpp` (the existing table), `DeviceModel.cpp` (`MakerName`, `ControllerProductName`) | Tested |
| Prompt glyphs per style (A B X Y; Cross Circle Square Triangle as drawn shapes; Nintendo B A Y X) following the device used last | `PromptGlyphFor`, `ActivePromptStyle`, `shared/ControllersPageUI.hpp` (`DrawPromptGlyph`, `DrawPromptRow`) | Tested (choice); drawing headless only |
| Controllers page: list (name, type, connection, battery, player), live test view, menu-navigation switch | `shared/ControllersPageUI.hpp`; launcher Settings > Controllers; editor Project Settings > Input > Controllers (decision 4) | Tested headless (`controllers_page_ui`); never opened on Windows |
| Toasts on connect and disconnect with a pad picture of our own | launcher `ControllerToast`, OkayUI toast kind 3 (editor, outside Play) | Not run in a window |
| OkayUI gamepad navigation (D-pad / left stick move, A select, B back, LB / RB tabs); launcher on by default, editor off and never during Play | `okayui/include/okay/UI/OkayUIGamepadNav.hpp`, `OkayUI.cpp` (`padNavigate`, `navFrameStart`, `InvisibleButton`), `OkayUI_Tabs.cpp` | Tested headless (`okayui_gamepad_nav`) |

Not done in stage 2: the appended buttons and axes (Share, touchpad click, paddles) and the PlayStation / Switch protocol
drivers (stages 10, 11: those pads still read through the generic HID layout); battery for Raw Input pads and on Linux;
glyph artwork files (stage 12); manual setup from these pages (stage 9). Unverified on Windows: everything in the Windows
row above, the launcher and editor pages, the toasts. Known limits: a slot whose "IG_" device arrives after it connects
is announced as "Xbox controller" and renamed a moment later; two different Xbox models connected within the same
moment may be paired the wrong way round (the pairing says "guess"); Steam, when running, can hide PlayStation and
Switch pads behind virtual Xbox pads (section 6.3).

Stages 1 to 6 need no hardware. Stages 10, 11, 13 and 14 stay "unverified" until the owner sends captures. Stage 17
waits for signing.

## 14. Owner decisions (each with the safe default we use until he says otherwise)

| # | Question | Safe default |
|---|---|---|
| 1 | May protocol facts (report byte layouts, ids, command numbers) come from public community documentation of the pads, written up in our own words and code? | Yes for facts only; no code read from SDL, hidapi, kernel drivers or Steam; sources named in the doc |
| 2 | Will you capture reports from your own pads (DualSense, DualShock 4, Switch, a wheel) when a stage asks? | Those stages stay "unverified" without them; nothing is switched on by default |
| 3 | Glyph pictures: our own drawings of button letters and shapes, no maker logos? | Yes, our own drawings, no logos; text names stay as the fallback |
| 4 | Where the editor section lives | Project Settings > Input, with the Input panel and Input Actions window kept as shortcuts into it |
| 5 | Is "Attack" a new action or the existing "Fire" renamed? | Keep "Fire" and add "Attack" as an alias name in the table |
| 6 | Force feedback for wheels: HID force-feedback reports first, DirectInput only if needed? | HID first; DirectInput not used |
| 7 | Windows.Gaming.Input on desktop | Off by default behind `OKAY_INPUT_WGI=1` until checked on your PC |
| 8 | When Steam takes the pad | Accept what Steam gives; no Steam Input API |
| 9 | Raw mouse for looking | On for relative mouse only; the pointer stays the normal Windows pointer |
| 10 | The app's program name | `OkayInput.exe` |
| 11 | Ship the app in the release's Tools folder? | Yes, in Tools, not started automatically, autostart off |
| 12 | Driver signing plan for the virtual controller (stage 17) | Not built or shipped until the owner has an EV certificate and a Microsoft partner account for attestation signing; test signing only on a machine the owner chooses |
| 13 | Panic hotkey | Ctrl+Alt+Pause, cannot be remapped |
| 14 | Swallowing remapped keys (low-level hook blocks the original key) | Allowed only for keys a profile names, only while virtual output is on |
| 15 | Community configs online | Not in these stages; local files and share-by-file first |

## 15. Risks

| Risk | Effect | What we do |
|---|---|---|
| No real devices here | Drivers can pass tests and still be wrong on a pad | Captures from the owner's pads; every driver row says "unverified" until then |
| Bluetooth differences (report ids, CRC, start-up) | A pad works on USB and not wireless | Separate USB and Bluetooth tests and captures |
| XInput and Raw Input both see Xbox pads | The same pad twice | Keep the "IG_" rule (exists) and a test |
| Steam or other remappers | Our driver sees a virtual pad | Documented; prompts follow what we see |
| Key path regressions on Windows | Players cannot move | Stage 1 first; keyboard suite in CI |
| WinRT from MinGW | Windows.Gaming.Input may not compile cleanly | Stage 14, behind a switch; XInput and HID stay the default |
| Scope | 17 stages | Each stage stands alone and ships |
| Background key reading | Keys typed in another window move the player (suspected) | Stage 1 checks and fixes |
| Disk and build time | Big builds | Only input targets, `ninja -j2` (rule 20) |
| Anti-cheat flags injected input | A player's account is flagged | Compatibility list, refusal for listed games, clear warning; never hide injection |
| Stuck virtual keys after a crash or sleep | Keys held system-wide | Held-count table, release on every exit path, watchdog, panic hotkey |
| Our hook reads our own output | Loops, double presses | `dwExtraInfo` tag and injected flags filtered first |
| UIPI (game runs as administrator) | Our output does not arrive | Say so in the app; never elevate silently |
| Kernel driver | Cannot ship unsigned; a bug can crash Windows | Last stage, blocked on signing, off by default, pure logic tested first |
| Core split breaks the engine | Regressions | Stage 4 changes no behaviour; every input suite must pass unchanged |
| The low-level hook is slow | Windows drops the hook | Callback only queues; work on another thread |

## 16. Written from

This page was written from the engine's own code and docs (paths above); the stage 3 capture format and the remapping
profile format are our own designs, written from this page and the `platform::Gamepad` and `Input::StickSettings`
interfaces; the stage 5 output lines, layers and the remapping editor (section 13.3) were written from this page and our
own `Input`, `InputActions`, `PadRemap` and OkayUI interfaces; the stage 4 split (section 13.4) moved our own files and replaced each engine call with an interface written from the call it replaces; stage 6 (section 13.5) was written from Microsoft's documentation of `SendInput`, `INPUT`, `KEYBDINPUT`, `MOUSEINPUT`, `SetWindowsHookEx`, `LowLevelKeyboardProc`, `LowLevelMouseProc`, the virtual-key code list and the keyboard scan code specification, and this page; Microsoft's public documentation of XInput,
Raw Input, the HID functions, `WM_POINTER`, Windows.Gaming.Input, `SendInput`, low-level hooks, `SetWinEventHook`,
`Shell_NotifyIcon`, the Run registry key and the Windows Driver Kit and driver signing pages, the USB HID specification and usage tables, and
public descriptions of the PlayStation and Nintendo pad report layouts. No code was read from or copied out of any
other project.
