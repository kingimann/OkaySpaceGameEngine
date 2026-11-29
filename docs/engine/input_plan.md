# Unified input: audit and round plan

> **What this is:** the audit of the input code that exists today, measured against the owner's input request of
> 2026-11-29, and a round-by-round plan to upgrade it into one cross-platform input architecture. It is a plan: no code
> in this change.
>
> **Status:** plan. Audit read on `origin/main` at `c95568ee8` (2026-11-29). Line counts are `wc -l` on that commit.
> Nothing was built or run for this page; it comes from reading code, docs and test lists. Every "tested" below means a
> headless test on Linux with fake devices, unless the row says otherwise. No input code has been run on Windows with a
> real controller.
>
> **Last checked:** 2026-11-29.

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

Rules that shape the plan: CLAUDE.md 4a (the owner must be able to try each round on the Windows release), 14 (Windows
first; Linux and macOS parked), 17 and 19a (our own code from public specifications; nothing copied or ported from SDL,
its controller database, hidapi, the Linux `hid-playstation` / `hid-nintendo` drivers, Steam Input or any other
project; no SDKs), 20 (small builds).

**The #422 "dedup-input" item** (duplicate audit item 2) is done: the three action systems became one on 2026-11-23
(`InputRuntime::Actions()`, see [input.md, "One input system"](input.md#one-input-system)). What is left of it:
`drivectl::ControlScheme` (`engine/include/okay/Components/VehicleControlScheme.hpp`) is a second, unwired vehicle
binding store. This plan folds it into the one table (round 4) and adds no new store.

## 2. What exists today

### 2.1 Files

| Layer | Files (lines) | What it does |
|---|---|---|
| Platform seam | `engine/include/okay/Platform/Platform.hpp` (`Gamepad` class, lines 283-329; events `GamepadAdded/Removed`, `Finger*`) | One `Gamepad` interface: 6 axes, 15 buttons, rumble, optional ids, raw axes/buttons/hats, battery, lightbar, player LED, trigger rumble, touchpad, gyro/accelerometer |
| Windows backend | `engine/src/Platform/OwnWin32.cpp` (1031): `WinPad` = XInput; keys via `GetAsyncKeyState`; mouse via `WM_MOUSEMOVE`; `Win32XInput.hpp` (119, slot tracker, hot-plug, rumble timer); `OwnWin32Hid.cpp` (305, Raw Input + `HidP_*` pads); `Win32Hid.hpp` (134); `HidParser.hpp` (181, HID descriptor parser, used by nothing on Windows); `PadMap.hpp` (288, our `.okaypadmap` format); `Win32Keys.hpp` (35, scan code table) | XInput: 4 slots, sticks, triggers, 15 buttons, two motors. Raw HID: any joystick/gamepad usage, generic axes/buttons/hats, mapped by a `.okaypadmap` entry or a guess |
| Linux backend (parked) | `OwnLinuxEvdev.cpp` (257), `OwnLinuxX11.cpp` (1250), `OwnLinux.cpp` (193) | evdev pads (rescan hot-plug, `FF_RUMBLE`), X11 keys and mouse |
| Web backend | `WebBackend.cpp` (869), `WebInput.hpp` (230) | DOM keys by `code`, Gamepad API (standard layout, ids, raw), touch events |
| Xbox UWP (experimental, off) | `platform/xbox_uwp/XboxInput.hpp` (204), `XboxUwpBackend.hpp` | Windows.Gaming.Input `GamepadReading` to our `Gamepad`, touch; pure parts tested on Linux |
| Device layer | `engine/include/okay/Input/`: `PlatformGamepad.hpp` (235, `PadSet`: open, hot-plug, feed, rumble), `PadSlots.hpp` (46, slot memory on replug), `PadProfiles.hpp/.cpp` (103+220: identity, extras, connect toasts, Controller Setup session), `GamepadInfo.hpp/.cpp` (72+268: family from USB ids / name, glyph style, extras per family, button names), `ControllerMapping.hpp/.cpp` (114+343: raw to logical, Controller Setup, one-line save), `Haptics.hpp/.cpp` (30+77: rumble patterns) | Who a pad is, where it sits, how unknown pads are mapped |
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
| Keyboard | exists | `Input`, `PlatformKeys.hpp`, `OwnWin32.cpp` `IsKeyDown` | L | Windows reads keys with `GetAsyncKeyState`, which is global: keys may be fed while the game window is not focused (read, not run; check in round 1). Letters go through virtual-key letters, numpad and punctuation through a short table: the Windows path for AZERTY and punctuation is unverified |
| Mouse | exists | `Input`, `OwnWin32.cpp` | L | Relative mouse is `WM_MOUSEMOVE` plus re-centring (pointer acceleration applies, not raw counts); no Raw Input mouse; the editor's Play still feeds 3 buttons and no sideways wheel |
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
L3  Gameplay, editor, scripting   components, Controls screen, Input Settings, OkayScript, engine API, visual nodes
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
| Windows.Gaming.Input (Windows 10+, WinRT) | Gamepad incl. trigger motors, `RawGameController` (ids, all axes/buttons), RacingWheel, FlightStick, ArcadeStick, force feedback, connect events | WinRT ABI from C++ without a helper library is long-winded; MinGW headers are partial; input only while focused | Later round, behind a switch; the Xbox UWP build already has the pure mapping (`XboxInput.hpp`) |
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
  Each round lists the exact steps for the owner to try it on the Windows release, and what stays unverified until he
  does.
- Steam, when running, can grab PlayStation and Switch pads and show them as virtual Xbox pads. Then our drivers never
  see them. This is expected; the doc and the toast will say so.

## 7. Round plan

Each round is one finished, testable PR with tests, docs (this page, input.md, feature map section 8,
`docs/status/UNFINISHED.md`), a `docs/try_it/` entry and a "How to try it" section. Foundations first; keyboard and
mouse regression tests first of all.

| Round | Goal | Main work | Tests | How the owner tries it on the Windows release |
|---|---|---|---|---|
| 1 | Keyboard and mouse regression net | A key-path test from OS key to action for every key the engine names (Windows scan and VK tables, X11, web codes); focus rules (no keys fed while unfocused, all released on focus loss); mouse buttons 0-4, both wheels, the editor Play feed brought up to five buttons and the sideways wheel; fix what the tests find | new `input_keyboard_mouse` suite; `platform_win32_pure` gains a keys section | Player and editor Play: input playground station A; click another window while holding W: the player stops. Mouse 4/5 and side-scroll show in station A |
| 2 | Device model | `Gamepad` identity and capability set, appended buttons and axes, `DeviceInfo` in L1, keyboard/mouse/touch as devices, a device-changed counter; XInput pads get ids via Raw Input; battery | `device_model` with a fake backend; old saved ids load | Editor View > Panels > Input shows each pad's maker, model, ids, bus and battery |
| 3 | Recorded-report replay and the fake backend | Capture format, `OKAY_HID_CAPTURE`, replay backend, player `--replay` of `InputRecorder` files tied to scene and seed (46.1) | `hid_replay`, `input_replay_determinism` | Set `OKAY_HID_CAPTURE`, press buttons on any pad, send the file; `OkaySpacePlayer --replay` plays a recorded run |
| 4 | Editor Input Settings section | One section (Project Settings > Input) holding actions, live devices, press-to-assign for any binding, gesture picker; vehicle store folded in | `input_settings_model`, `action_editor` | Open Input Settings, press a pad button to bind Jump, play |
| 5 | DualShock 4 and DualSense | Protocol drivers: buttons, sticks, triggers, touchpad, gyro, battery; rumble, lightbar, player LEDs; USB and Bluetooth | driver tests on hand-built reports plus the owner's captures | Plug a PS pad: prompts show PlayStation names, rumble on H, lightbar station, gyro and touchpad lines move |
| 6 | Switch Pro and Joy-Con | Start-up commands, full reports, IMU, player lights, basic rumble | as round 5 | Same steps with a Switch pad |
| 7 | Calibration, tester, manual setup | Centre and range per device (saved), stick and trigger test view, Controller Setup in the editor and a game menu template | `calibration`, `controller_mapping` | Input Settings > Devices > Calibrate; UI > Prebuilt Screens > Controller Setup |
| 8 | Prompts and glyphs | Our own glyph pictures per family and keyboard keys, "device changed" event, `On Input Device Changed` and `Button Prompt` nodes | `glyphs`, `vs_node_values` rows | A prompt in the playground flips from "E" to a pad button when the pad is touched |
| 9 | Profiles | Profile files (export and import a player's bindings and response), designer presets, Settings screen vibration slider and key-position switch | `input_profiles` | Controls screen: Export, then Import on another PC or project |
| 10 | Sequences and advanced haptics | Sequence interaction (ordered inputs within a time), DualSense adaptive triggers, Xbox trigger rumble if round 11 lands | `action_phases`, driver tests | Playground: a down-forward-punch station; trigger resistance station |
| 11 | Wheels, sticks, pedals | Device kinds, extra axes in bindings, Windows.Gaming.Input behind a switch, force feedback (owner decision 6) | fake-device tests | A wheel moves the Vehicle example's steering; pedals map to throttle and brake |
| 12 | Windows touch | `WM_POINTER` to finger events | `platform_win32_pure` pointer section | On a touch laptop: on-screen stick in the touch example works |
| Later | VR | Pose devices in L1; our own OpenXR runtime loader (no Khronos loader) | - | Not on the release until built |

Rounds 1 to 3 have no hardware dependency and can start now. Rounds 5, 6, 10 and 11 need the owner's captures to
leave "unverified".

## 8. Owner decisions (each with the safe default we use until he says otherwise)

| # | Question | Safe default |
|---|---|---|
| 1 | May protocol facts (report byte layouts, ids, command numbers) come from public community documentation of the pads, written up in our own words and code? | Yes for facts only; no code read from SDL, hidapi, kernel drivers or Steam; sources named in the doc |
| 2 | Will you capture reports from your own pads (DualSense, DualShock 4, Switch, a wheel) when a round asks? | Rounds stay "unverified" without them; nothing is switched on by default |
| 3 | Glyph pictures: our own drawings of button letters and shapes, no maker logos? | Yes, our own drawings, no logos; text names stay as the fallback |
| 4 | Where the editor section lives | Project Settings > Input, with the Input panel and Input Actions window kept as shortcuts into it |
| 5 | Is "Attack" a new action or the existing "Fire" renamed? | Keep "Fire" and add "Attack" as an alias name in the table |
| 6 | Force feedback for wheels: HID force-feedback reports first, DirectInput only if needed? | HID first; DirectInput not used |
| 7 | Windows.Gaming.Input on desktop | Off by default behind `OKAY_INPUT_WGI=1` until checked on your PC |
| 8 | When Steam takes the pad | Accept what Steam gives; no Steam Input API |
| 9 | Raw mouse for looking | On for relative mouse only; the pointer stays the normal Windows pointer |

## 9. Risks

| Risk | Effect | What we do |
|---|---|---|
| No real devices here | Drivers can pass tests and still be wrong on a pad | Captures from the owner's pads; every driver row says "unverified" until then |
| Bluetooth differences (report ids, CRC, start-up) | A pad works on USB and not wireless | Separate USB and Bluetooth tests and captures |
| XInput and Raw Input both see Xbox pads | The same pad twice | Keep the "IG_" rule (exists) and a test |
| Steam or other remappers | Our driver sees a virtual pad | Documented; prompts follow what we see |
| Key path regressions on Windows | Players cannot move | Round 1 first; keyboard suite in CI |
| WinRT from MinGW | Windows.Gaming.Input may not compile cleanly | Later round, behind a switch; XInput and HID stay the default |
| Scope | 12 rounds | Each round stands alone and ships |
| Background key reading | Keys typed in another window move the player (suspected) | Round 1 checks and fixes |
| Disk and build time | Big builds | Only input targets, `ninja -j2` (rule 20) |

## 10. Written from

This page was written from the engine's own code and docs (paths above), Microsoft's public documentation of XInput,
Raw Input, the HID functions, `WM_POINTER` and Windows.Gaming.Input, the USB HID specification and usage tables, and
public descriptions of the PlayStation and Nintendo pad report layouts. No code was read from or copied out of any
other project.
