# OkayInput Driver: design of the optional virtual controller driver

> **What this is:** the design of the OkayInput Driver subsystem: an optional Windows driver, written and signed by
> us later, that lets OkayInput show **virtual controllers** (a pad, joystick or wheel that games see as a device).
> It covers the architecture choice, the parts, the message protocol between the app and the driver, the security
> rules, signing and distribution, install and uninstall, testing and anti-cheat policy.
>
> **Status: designed, not built; blocked on signing.** No driver code exists. What exists in code is the user-mode
> seam: the `VirtualPad` interface with an "unavailable" default and an in-memory fake
> (`okayinput/include/okay/Input/VirtualPad.hpp`), the protocol message layouts with every validation rule
> (`okayinput/include/okay/Input/VirtualPadProtocol.hpp`), and their test `okayinput_driver` (Linux, headless). Nothing
> here has been run on Windows.
>
> **Last checked:** 2026-11-29.

The owner's words (2026-11-29): "Build everything that can operate through documented Windows user-mode APIs first.
For virtual controller emulation, design a separate OkayInput Driver subsystem so we can implement and sign our own
driver in the future without redesigning the rest of OkayInput. Keep the driver optional. OkayInput and OkayEngine
must remain fully functional without it. [...] Do not bypass Windows driver signing requirements or use third-party
drivers. [...] We can arrange certification and signing when we are ready for public distribution."

Related: the input plan (`docs/engine/input_plan.md` on branch `claude2/input-audit`, sections 9 and 11 and stage 17;
that page is not on main yet, so its stage 17 row will point here when it lands), [input.md](input.md), feature map
[8.8](../feature_map/08-input.md).

## 1. Purpose and scope

The driver makes devices that exist only in software. OkayInput feeds them (from a remapping profile, from a pad
Windows does not understand, from a script) and games read them like real controllers.

| Device | Who sees it | In protocol 1.0 |
|---|---|---|
| Generic HID game pad (16 buttons, 2 sticks, 2 triggers, 1 d-pad by default; up to 32 buttons, 8 axes, 4 hats) | DirectInput, Raw Input, the HID API, Windows.Gaming.Input as a `RawGameController`, Steam Input, the Game Controllers control panel (`joy.cpl`) | Yes |
| HID joystick / flight stick | as above | Yes |
| HID wheel and pedals | as above; Windows.Gaming.Input may list it as a `RacingWheel` only with force feedback (not in 1.0) | Yes |
| Xbox-style pad, visible to **XInput** and to Windows.Gaming.Input's `Gamepad` class | XInput games (most PC games made since about 2006) | **No.** Reserved kind (`XusbGamepad`), needs a bus driver (option C, section 3) |

**Honest limits (what can and cannot be emulated).**

- **XInput does not read HID devices.** A HID-only virtual pad is invisible to games that only use XInput. XInput
  talks to Microsoft's Xbox controller drivers; a device is seen only if it presents the Xbox controller (XUSB)
  interface. Microsoft does not document a way for a third party to create such a device.
- **Windows.Gaming.Input's `Gamepad` class** lists Xbox-style controllers only. A HID virtual pad appears there as a
  `RawGameController`, which fewer games read.
- **No documented user-mode API creates a system-wide virtual controller on desktop Windows.** The nearest is
  `InputInjector` (Windows.UI.Input.Preview.Injection) with `InitializeGamepadInjection` / `InjectGamepadInput`. It
  needs the restricted capability `inputInjectionBrokered`, and its reach (which processes see the injected pad, and
  whether an unpackaged desktop app may use it) is not something we have checked. It is worth one test on the owner's
  PC (section 9, item U1) before anyone writes driver code: if it covers some games, it is the cheapest win and needs
  no driver.
- Force feedback for wheels (HID PID reports), DualSense adaptive triggers and HD haptics, gyro and touchpad on a
  virtual device are **not in 1.0**. The protocol has room for them as new message types (section 5.2).
- Some games and anti-cheat systems ignore or block virtual devices. We never hide what the device is (section 10).

### 1.1 What users get without the driver (the default for everyone)

Everything else in OkayInput, and all of OkayEngine's input, works without the driver and never asks for it:
the standalone app, the engine's input system, controller recognition, remapping, profiles, calibration, keyboard and
mouse output through `SendInput`, per-app profiles, the tray, the panic hotkey. In the app, only **"Virtual controller
output"** is greyed out, with one sentence saying why (`VirtualPadReasonText`, for example: "Virtual controller output
needs the optional OkayInput Driver. It is designed but not built yet, because a Windows driver must be signed by
Microsoft before anyone can install it. Everything else in OkayInput works without it: ...").

Exported games built with OkayEngine never load, install or need the driver.

### 1.2 What users get with the driver (later)

An opt-in, separately installed driver. When it is installed and the user turns on virtual output in a profile,
OkayInput creates up to 8 virtual HID devices per app (16 in total), feeds them every frame, and passes rumble and
LED requests from games back to the real controller. Turning output off, the panic hotkey, closing the app or the app
crashing removes the devices at once.

## 2. Rules this design follows

- **Own code only** (CLAUDE.md rule 19a). Written from Microsoft's Windows Driver Kit (WDK) documentation and the USB
  HID specification. No code, INF text or structure from ViGEm, ScpVBus, vJoy, HidHide, any WDK sample or any other
  project. Samples may not be copied either.
- **No third-party driver** is installed, bundled, required or recommended.
- **Signing is the owner's** (rule 14). Nothing in this design bypasses Windows driver signing: no test signing on a
  user's machine, no disabling of Secure Boot or driver signature enforcement, no vulnerable signed driver used as a
  loader, nothing that patches the kernel.
- **Optional.** The default backend is "unavailable". No other code includes `VirtualPad.hpp` except the future
  output sink and the app.
- **Visible.** Every virtual device says it is virtual (section 6.7).

## 3. Architecture options

| | A. KMDF virtual HID source driver using VHF (Virtual HID Framework) | B. UMDF 2 HID minidriver | C. Virtual bus driver with Xbox-style (XUSB-compatible) children |
|---|---|---|---|
| Runs in | Kernel (KMDF) | User mode (a driver host process), with Microsoft's HID pass-through driver below it | Kernel (KMDF bus driver, child device objects) |
| WDK topics | "Write a HID source driver by using Virtual HID Framework (VHF)", "VhfCreate", "VHF_CONFIG", "EvtVhfAsyncOperation" callbacks | "Creating UMDF-based HID Minidrivers", "Getting Started with UMDF" | "Enumerating the Devices on a Bus", "Creating Device Objects in a Bus Driver", "Dynamic Enumeration" (KMDF child lists) |
| Devices it makes | Any HID device (pad, stick, wheel); one root device creates as many VHF children as it wants | HID devices; one minidriver instance per device node, so making devices at run time needs extra device nodes | Child devices of any kind; for XInput a child must look like an Xbox controller to Microsoft's in-box driver |
| XInput visible | No | No | Yes, if the child presents what Microsoft's Xbox driver expects |
| What is documented | All of it (VHF exists for exactly this: software HID sources) | All of it | The bus part yes. **The Xbox controller interface is not documented by Microsoft for third parties**; a child would have to match the Xbox 360 controller's USB identity and protocol from public, non-Microsoft descriptions |
| Output (rumble, LEDs) | VHF calls our write-report callback with the HID output report | The HID class sends the output report to our minidriver | The Xbox driver sends its own rumble and LED commands to the child |
| A bug means | A blue screen | The driver host crashes; Windows restarts it; no blue screen | A blue screen |
| HVCI / Memory Integrity | Must be HVCI-compatible (section 6.8) | Not affected (user mode) | Must be HVCI-compatible |
| Signing | Attestation signing (kernel driver) | Still a signed driver package; attestation signing covers it | Attestation signing |
| Identity problem | None: our own name and ids | None | To make Microsoft's driver bind, the child would report **Microsoft's** hardware id. That is pretending to be another company's product, conflicts with our "visibly virtual" rule (6.7), and may break Microsoft's terms. Owner and legal decision |
| Size of the work | Small: one driver, a few hundred lines of real logic, no device nodes to manage | Medium: per-device nodes, a control channel through vendor HID reports or a second device | Large: a bus driver, plug and play for children, the Xbox protocol, plus all of A for HID |

**Recommendation.**

1. **First: test the documented user-mode route** (`InputInjector`, section 1) on the owner's PC. If it covers the
   games he cares about, ship that path without any driver.
2. **The driver, phase 1: option A** (KMDF with VHF) for HID pad, joystick and wheel. It is the one route Microsoft
   documents for software-made HID devices, it needs no per-device installation, its kernel surface is small (one
   control interface, six requests, all buffered), and output reports arrive through a documented callback.
   Option B is the fallback if HVCI or kernel-quality gates block A: same protocol, carried over a vendor-defined HID
   feature report instead of an IOCTL (the messages are transport-independent on purpose).
3. **Option C (XInput) only on the owner's explicit decision** after a legal check of the identity problem. The
   protocol reserves the kind (`Kind::XusbGamepad`) and the capability bit (`kCapsXinputVisible`), so adding it later
   is a new driver build, not a redesign of OkayInput.

## 4. Components

```
OkayInput.exe / OkayEngine tools (user mode, normal rights)
  remapping engine --> output sinks: engine actions | SendInput keyboard and mouse | VirtualPad
                                                                                       |
  VirtualPadBackend (okayinput/include/okay/Input/VirtualPad.hpp)                         |
    UnavailableVirtualPadBackend (default, says why)                                   |
    FakeVirtualPadBackend (tests, UI work)                                             |
    DriverVirtualPadBackend (later, Windows only) -- protocol 1 over DeviceIoControl --+
                                                                                       |
  [optional, not in 1.0] OkayInput broker service -- same messages over a local named pipe
                                                                                       v
OkayInput Driver package (kernel, installed only by the user's choice)
  okayinputvhf.sys (KMDF): one root-enumerated control device "OkayInput Virtual Controller Bus"
    -> per created device: one VHF HID child ("OkayInput Virtual Gamepad (virtual device)")
  okayinputvhf.inf, okayinputvhf.cat (signed by Microsoft through attestation)
```

### 4.1 The driver package

- `okayinputvhf.inf`: installs the service and the one root device `Root\OkayInputVirtualControllerBus`, sets the
  device's security descriptor (section 6.1) and the device name. Class: HID-related system class chosen when
  writing the INF (WDK "System-Defined Device Setup Classes"); never a class that hides devices.
- `okayinputvhf.sys`: the KMDF driver. Loads only when the root device exists; the root device exists only after
  the user installs the optional component.
- `okayinputvhf.cat`: the catalogue, signed by Microsoft after attestation (section 7).
- No co-installers, no user-mode services, no filters on other devices, no upper or lower filter on any class.

### 4.2 The broker service (optional, not in 1.0)

Not needed: the app opens the driver directly (interactive users may, section 6.1), and the driver ties every device
to the handle that made it, so a crashed app leaves nothing behind (6.4). A broker would only be added if the owner
wants one of: (a) a stricter driver ACL (only SYSTEM opens the driver; the broker checks callers), (b) several apps
sharing one set of virtual devices. If added: a Windows service with the same six messages over a local named pipe
(`PIPE_REJECT_REMOTE_CLIENTS`, a DACL for interactive users), stopped and removed with the driver. Nothing else in
OkayInput may require it.

### 4.3 The `VirtualPad` backend in the core

`VirtualPadBackend` (abstract) creates `VirtualPad` devices. Each device has a description (kind, button, axis and
hat counts, wanted outputs), `Submit(state)` and an output callback for rumble and LEDs. `Pump()` delivers output on
the caller's thread (no locks, rule 21a). `TurnOffAll()` is the kill switch. Three backends:

| Backend | Where | State |
|---|---|---|
| `UnavailableVirtualPadBackend` | `VirtualPad.hpp` | Built, tested. The default from `MakeVirtualPadBackend()` on every platform today (`NotBuilt` on Windows, `NotWindows` elsewhere, `TurnedOffByUser` with `OKAY_VIRTUALPAD=off`) |
| `FakeVirtualPadBackend` | `VirtualPad.hpp` | Built, tested. Runs every create and submit through the protocol's real checks, records reports, lets tests inject output, simulates the kill switch and the driver going away |
| `DriverVirtualPadBackend` | later, `okayinput/os/win32/` after stage 4 | Not written. Finds the control interface by its GUID (`SetupDiGetClassDevs` / `CM_Get_Device_Interface_List`), opens it with `CreateFile`, speaks protocol 1, keeps 2 read-output requests pending with overlapped I/O |

Both headers sit in `engine/include/okay/Input/` because the input plan's core library (`okayinput/`, stage 4)
does not exist yet. Stage 4 moves them there unchanged and adds a `branch_lint` rule that only the output sink and the
app include `VirtualPad.hpp`.

## 5. Communication interface (protocol 1.0)

Defined in `okayinput/include/okay/Input/VirtualPadProtocol.hpp`, which is written to compile inside the driver too (only
`<stdint.h>` and `<stddef.h>`, no exceptions, no allocation; checked with a freestanding compile).

### 5.1 Transport

- The driver registers one **device interface** with our own GUID `{c9baf87a-6d71-4887-91f8-095f1633571e}` (made for
  this project). No symbolic link name, no `\\.\` alias.
- User mode opens it with `CreateFile(GENERIC_READ | GENERIC_WRITE)` and sends requests with `DeviceIoControl`.
- **One IOCTL per message type**, all `METHOD_BUFFERED` (WDK "Buffer Descriptions for I/O Control Codes"): the I/O
  manager copies the request into a kernel buffer and the reply back. The driver never touches a user-mode address.
- Control codes follow the WDK layout ("Defining I/O Control Codes"): vendor device type `0x8A51`, vendor functions
  from `0x901`, required access bits: **read** for the two queries, **read and write** for everything else.

| Message | IOCTL function | Access | Request bytes | Reply bytes |
|---|---|---|---|---|
| GetVersion | 0x901 | read | 24 | 40 |
| GetCaps | 0x902 | read | 24 | 64 |
| CreateDevice | 0x903 | read + write | 40 | 40 |
| DestroyDevice | 0x904 | read + write | 32 | 32 |
| SubmitInput | 0x905 | read + write | 56 | 32 |
| ReadOutput | 0x906 | read + write | 32 | 56 |

### 5.2 Message layout and versioning

Every request starts with a 24-byte header: magic `OKID`, major and minor version, type, total size, a sequence number
chosen by the caller, and flags (must be 0). Every reply starts with the same header (the driver's version, the
request's sequence) plus a status and a "detail" (the byte offset of the field that failed). All fields are
little-endian, naturally aligned with explicit padding, and pinned by `static_assert`s (sizes and offsets; the
header also compiles with `-Wpadded` without a warning, so no compiler adds hidden padding).

- **Major version** changes only when a layout breaks; the driver refuses another major (`VersionMismatch`), and the
  app shows "update the driver or the app" (`DriverTooOld`).
- **Minor version** adds things without touching existing layouts: a new message type (types 7 to 15 are reserved
  for 1.x; 7 is kept for the optional ring of 5.6), a new kind, a new flag or output bit. A message of a known type
  has exactly one size; a new field means a new type, never a longer struct.
- **Reserved fields and flag bits must be zero** (`ReservedNotZero`), so a later minor can give them meaning.
- `CreateDevice` carries **no name, vendor id or product id**: the driver labels every device itself (6.7).

Inputs: `InputReport` = 32-bit button mask, 8 signed 16-bit axes, 4 hats (0 to 7, 8 = released). Outputs:
`OutputReport` = four 16-bit motors (heavy, light, left trigger, right trigger), lightbar RGB, player LEDs (5 bits),
and a mask of which fields carry a value.

### 5.3 Limits

| Limit | Value |
|---|---|
| Largest message | 256 bytes (anything larger is refused unread) |
| Devices in total / per handle | 16 / 8 |
| Buttons / axes / hats per device | 32 / 8 / 4 |
| ReadOutput requests waiting per handle | 4 (`Busy` above that) |
| Device ids | chosen by the driver, never 0, never reused while the driver runs |

### 5.4 Status codes

Every well-formed request gets a reply with one of these. A request too broken to reply to completes with the NTSTATUS
in the right column and no data.

| Status | Meaning | NTSTATUS when no reply fits |
|---|---|---|
| Ok | done | `STATUS_SUCCESS` |
| BadMagic, UnknownType | not our message, or the type does not match the IOCTL | `STATUS_INVALID_DEVICE_REQUEST` |
| VersionMismatch | different major | `STATUS_REVISION_MISMATCH` |
| BadSize | size field, buffer length and the type's size disagree | `STATUS_INVALID_BUFFER_SIZE` |
| ReplyBufferTooSmall | output buffer cannot hold the reply | `STATUS_BUFFER_TOO_SMALL` |
| ReservedNotZero, BadKind, BadCount, BadValue | a field is wrong (detail = its offset) | `STATUS_INVALID_PARAMETER` |
| KindNotSupported | e.g. `XusbGamepad` in 1.0 | `STATUS_NOT_SUPPORTED` |
| NoSuchDevice | not this handle's device, or gone | `STATUS_NO_SUCH_DEVICE` |
| TooManyDevices, Busy | a limit | `STATUS_INSUFFICIENT_RESOURCES` |
| Disabled | the kill switch is on | `STATUS_DEVICE_DISABLED` (name to confirm against the WDK list when writing the driver) |
| AccessDenied | handle lacks the access bits | `STATUS_ACCESS_DENIED` |
| Internal | out of memory, framework failure | the framework's own status |
| Unavailable | user mode only: no driver | (never sent by the driver) |

### 5.5 Request flow

1. The app sends **GetVersion** first (its layout will never change, so any driver can answer it), then **GetCaps**.
2. **CreateDevice** → the driver checks the request, creates a VHF child with a HID report descriptor built for the
   requested counts, starts it, and returns its id.
3. **SubmitInput** on every frame where a value changed. No keep-alive is needed: the device keeps its last state
   until the next report or until it is destroyed. The driver checks the report against the device's shape, builds the HID input
   report and hands it to VHF (`VhfReadReportSubmit`).
4. **ReadOutput** ("inverted call"): the app keeps 2 requests pending in a manual-dispatch queue (WDK "Dispatching
   Methods for I/O Requests"). When a game sends rumble or LEDs, VHF calls our write-report callback; the driver
   converts the HID output report to an `OutputReport` and completes one pending request. If none is pending, the
   driver keeps only the **latest** output per device and completes the next request at once (rumble is a state, not
   a queue of events).
5. **DestroyDevice**, closing the handle, or the app dying → the device is removed (6.4).

### 5.6 Latency: one IOCTL per report versus a shared ring

| | One IOCTL per report (chosen for 1.0) | Shared-memory ring (reserved, type 7) |
|---|---|---|
| Cost per report | One system call and one small copy (56 bytes). Expected to be a few microseconds on a current PC; to be measured on the owner's machine (test V6) | No system call per report, but the driver still needs a wake-up (a timer or an event), which costs about the same |
| Rate needed | A pad changes at most once per frame (60 to 1000 per second); 16 devices at 1000 Hz is 16,000 calls a second, far below what DeviceIoControl handles | Only matters well above that |
| Kernel attack surface | None beyond the buffered copy | User memory locked and mapped into the kernel (MDL); the app can change a slot while the driver reads it, so every slot must be copied before checking (double-fetch bugs are a classic driver hole) |
| Ordering and loss | Each call is complete and checked | Overruns need rules |

Decision: **IOCTL per report**. Input is state, so the backend sends only when something changed and drops stale
states. The ring stays a reserved type, to be designed only if measurement shows the IOCTL path costs a game frame.

## 6. Security requirements

A kernel driver that any signed-in user can talk to is a door into the kernel. These are release gates: the driver
does not ship until each one is met and written down (WDK "Driver security checklist", "Threat modeling for drivers").

### 6.1 Who may open the device

- **Installed only by an administrator** (the optional installer component asks for elevation once, section 8).
- **Security descriptor** on the control device, set in the INF (WDK "Setting Device Object Properties in an INF
  File") and again when the driver creates the device (`WdfDeviceInitAssignSDDLString`, WDK "SDDL for Device
  Objects"): `D:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;GRGW;;;IU)`: SYSTEM and Administrators full, **interactive users** read
  and write, nobody else (no Everyone, no anonymous, no network logons, no services running as other accounts). The
  test checks the string has no `WD`, `AN` or `NU` entry and gives users no full control.
- `FILE_DEVICE_SECURE_OPEN` on the device, so opening a name below it is checked against the same descriptor.
- Each IOCTL code carries its required access bits; the I/O manager refuses a handle without them, and the driver
  checks again (`ValidateRequest` takes the handle's access).

### 6.2 Input validation on every IOCTL

Exactly the checks in `VirtualPadProtocol.hpp`, in this order, on a private copy (the buffered system buffer is copied
once into a local struct; the original is never read again):

1. the IOCTL is one of ours, and the handle has its access bits;
2. buffer present, at least a header, at most 256 bytes;
3. magic, major version, type equals the IOCTL's type, size field equals the buffer length equals the type's fixed
   size, flags zero;
4. per type: kind known and offered; counts within limits (a wheel has at least one axis, a device has at least one
   control); player hint 0 to 8; output bits known; reserved zero;
5. per report: no button above the device's count; no axis or hat the device lacks set; hats 0 to 8;
6. device id belongs to **this handle** (the driver keeps devices in the file object's context, never a global
   lookup by id alone).

The output buffer length is checked before anything is written to it.

### 6.3 No arbitrary kernel memory access

- `METHOD_BUFFERED` only. No `METHOD_NEITHER`, no user pointers inside messages, no offsets that the driver follows.
- No IOCTL reads or writes kernel memory, ports, registers, MSRs or physical memory, and none loads code. The driver
  exposes the six messages and nothing else.
- Pool allocations are non-executable (`ExAllocatePool2` with `POOL_FLAG_NON_PAGED`, WDK "Updating deprecated
  ExAllocatePool calls"), tagged, and bounded by the device limits.

### 6.4 Ownership and clean-up

Each device belongs to the file object that created it. In the file clean-up callback (WDK "Framework File Objects")
the driver destroys every device of that handle and completes its waiting reads. So closing the app, the app
crashing or being killed removes its devices at once, with no watchdog. On driver unload or device removal, all
devices are destroyed first.

### 6.5 Fuzzing

- **Now, in CI on Linux:** the `okayinput_driver` test runs 100,000 random buffers and 100,000 bit-flipped valid
  messages through the validator; random bytes must never pass and nothing out of range may get through both checks.
- **Before release, in the test VM:** our own fuzzer program sends random IOCTL codes, random lengths (0 to 4 KB),
  random contents, wrong access handles, and concurrent create/destroy/submit/close from several threads, for hours,
  with Driver Verifier on. Plus the Windows Hardware Lab Kit's Device Fundamentals penetration (fuzz) tests where
  they apply. Every crash found becomes a unit test of the shared validator.

### 6.6 Release gates

- **Driver Verifier** (standard settings plus DDI compliance checking) and **KMDF Verifier** on through the whole
  test plan with no fault (WDK "Driver Verifier", "Using KMDF Verifier").
- **CodeQL** with Microsoft's driver query suite clean (WDK "CodeQL and the Static Tools Logo Test"); **Static Driver
  Verifier** too where the WDK in use still ships it.
- Compiler warnings as errors, `/W4`, Spectre mitigations on, control-flow guard on (WDK "Driver security checklist").
- The validator header and its test unchanged from what CI checked.
- A written threat model in this doc's section 6 updated for the actual driver.

### 6.7 Visibly virtual, never hidden

- Hardware ids say so: `Root\OkayInputVirtualControllerBus`, `OkayInput\VirtualHidGamepad`, `...VirtualHidJoystick`,
  `...VirtualHidWheel`. Device and HID product names: "OkayInput Virtual Gamepad (virtual device)" and so on. The
  test checks every id and name contains "Virtual".
- The caller cannot set names or ids (they are not in `CreateDevice`).
- **We never hide devices**: no filter driver hiding real or virtual devices from other programs, no "exclusive mode"
  that takes the real pad away from games, no attempt to look like real hardware, no copying another vendor's ids.
  (Hiding the real pad so a game sees only the virtual one is what some third-party tools do; it is out of scope.)
- The HID vendor and product ids: we may not use another company's vendor id. Until the owner has an id of our own
  (USB-IF vendor id, decision D4), development builds use a value marked "test only" in the driver source and never
  ship publicly.

### 6.8 HVCI / Memory Integrity

The driver must load and pass every test with **Memory Integrity on** (WDK "Implement HVCI compatible code",
"Evaluate HVCI driver compatibility"): no executable pool, no writable-and-executable sections, no code that
modifies itself or other code, no deprecated allocation calls. Driver Verifier's code integrity checks run in the
test VM with HVCI enabled. Microsoft's vulnerable driver block list is the reason this matters: a sloppy signed driver
can end up blocked on every PC.

### 6.9 Kill switch

Four layers, each enough alone:

1. The app's "Virtual output" toggle and the panic hotkey (Ctrl+Alt+Pause, input plan section 11) call
   `TurnOffAll()`: every device is destroyed immediately and nothing is created until the user turns it back on.
2. The environment variable `OKAY_VIRTUALPAD=off`: the backend reports `TurnedOffByUser` and never opens the driver
   (built and tested today).
3. An administrator setting in the driver's own service key (`Parameters\Disabled = 1`, read with
   `WdfDriverOpenParametersRegistryKey` at start and on every CreateDevice): the driver refuses to create devices
   (`Disabled`) and GetCaps reports `kCapsDisabled`; the app explains it (`DriverDisabled`).
4. Device Manager: disabling or uninstalling "OkayInput Virtual Controller Bus" removes every virtual device.

### 6.10 Other rules

- No network access, no telemetry, no files written by the driver, no secrets, no cryptography (rule 18 does not
  come into play).
- Logging through WPP or ETW only, without user data beyond counts and statuses.
- Rate limit: a handle that sends malformed messages keeps getting errors; the driver does not log each one (no log
  flooding).

## 7. Signing and distribution

### 7.1 Test signing (owner's machine only)

Development builds are test-signed and run only in a **virtual machine** (or a spare PC) that the owner sets up with
Secure Boot off and test signing on (WDK "Test Signing", `bcdedit /set testsigning on`; Windows shows "Test Mode" on
the desktop). Never on a user's machine, never in a release, never with instructions telling users to turn test
mode on. The driver reports `kCapsTestSigned` in such builds and the app shows it.

### 7.2 Production signing

Windows 10 and 11 load a new kernel driver only if Microsoft signed it (WDK "Driver Signing Policy"). Two routes, both
through the **Windows Hardware Dev Center** (Partner Center, hardware program):

- **Attestation signing** (WDK "Attestation signing a kernel driver for public release"): we upload the driver
  package as a CAB file signed with our EV certificate; Microsoft signs it. Accepted on Windows 10 and 11 desktop
  editions (not Windows Server). No Microsoft compatibility tests are run. This is the planned route.
- **HLK / WHCP (WHQL)** later and optional: run the Windows Hardware Lab Kit tests and submit the results. Needed for
  Windows Server, for the compatibility logo, and makes Windows Update distribution easier.

### 7.3 The owner's steps (in order)

| # | Step | Cost (we do not know current prices; check each page) |
|---|---|---|
| 1 | Decide whether to go ahead after the `InputInjector` test (U1) | none |
| 2 | An **EV code-signing certificate** from a certificate authority that Microsoft's Dev Center accepts. Normally issued to a registered organisation after identity checks; the key lives on a hardware token or a cloud HSM | a yearly fee to the certificate authority |
| 3 | Register a **Windows Hardware Dev Center** account (Partner Center, hardware program) with that certificate | check the registration page |
| 4 | A **USB-IF vendor id** (or another id we are entitled to) for the virtual devices' vendor and product ids (decision D4) | a fee to USB-IF |
| 5 | Set up a **test VM** with test signing for development (section 9) | none (Hyper-V is in Windows Pro) |
| 6 | When the driver passes section 6's gates: sign the CAB with the EV certificate and submit it for attestation; download Microsoft's signed package | none beyond the above |
| 7 | Later, optional: HLK testing and WHCP submission | the time to run the kit |

The signing keys and certificate never enter the repository or CI logs (rule 15); the submission is done by the
owner, or by a CI step that uses a GitHub secret he adds himself.

## 8. Install and uninstall

- **Opt-in only.** A separate, optional component "OkayInput Virtual Controller Driver" in the OkayInput installer,
  unticked by default, with a plain explanation of what it does and that games may treat virtual devices
  differently. Never installed silently, never by the launcher, the editor, an exported game or an update.
- Install: one elevation prompt, then `pnputil /add-driver okayinputvhf.inf /install` (WDK "PnPUtil") and creation
  of the single root device (SetupAPI `SetupDiCreateDeviceInfo` / `DIF_REGISTERDEVICE` and
  `UpdateDriverForPlugAndPlayDevices`, WDK "Installing a Root-Enumerated Device" and related pages). The installer
  records exactly what it added.
- **Uninstall restores the original state:** destroy all virtual devices, remove the root device
  (`pnputil /remove-device`), delete the package from the driver store (`pnputil /delete-driver oemNN.inf
  /uninstall`), delete the service key and the `Parameters` key, then verify nothing of ours is left (no device, no
  driver store entry, no service). OkayInput's own uninstaller offers this, and removing the component alone does too.
- No reboot should be needed; if Windows asks for one, the installer says so plainly.

## 9. Testing plan

**Without the driver (now, CI on Linux, `okayinput_driver`):**
- protocol sizes, offsets, IOCTL codes (worked out by hand), version rules;
- every validation rule with a malformed message for each, the failing field's offset, access bits, unaligned
  buffers, reply validation (the app does not trust the driver either);
- 200,000 fuzz cases;
- labels and the access string;
- the unavailable backend's reasons and the default factory, `OKAY_VIRTUALPAD=off`;
- the fake backend: create, submit, output delivered on `Pump`, limits, ids never reused, kill switch, driver gone,
  a device outliving its backend, callbacks that create devices during `Pump`.
- Later stages test the remapping engine's VirtualPad sink against the fake backend, and the app's greyed-out toggle
  against the unavailable backend.

**Needs the owner's Windows PC (no driver):**
- U1: `InputInjector` gamepad injection from an unpackaged desktop test program: does it work, and which of XInput,
  Windows.Gaming.Input `Gamepad`, Raw Input see it?

**Needs a test-signed VM (after the driver exists):**
- V1 install and uninstall 50 times; after each uninstall nothing of ours is left;
- V2 create 16 devices, see them in `joy.cpl`, Raw Input, Windows.Gaming.Input `RawGameController`, a DirectInput test;
- V3 rumble from a test game reaches `ReadOutput`;
- V4 kill the app: devices vanish; sleep and resume; unplug-style removal from Device Manager;
- V5 Driver Verifier, KMDF Verifier, HVCI on, the IOCTL fuzzer for hours;
- V6 measure SubmitInput latency and CPU at 1000 Hz with 16 devices;
- V7 a non-admin interactive user can use it; a service account and a network logon cannot.

## 10. Anti-cheat and policy

- Some games and anti-cheat systems ignore, block or flag virtual controllers. That is their right. We **never** try
  to hide the device, change its ids to a real product's, or get around such a check.
- The compatibility list (input plan section 11) gets a column "virtual controller": works, ignored, blocked. For a
  game listed as blocking or flagging, OkayInput refuses virtual output and says why.
- Labelling (6.7) makes it easy for a game to tell; the docs say so.
- The driver is only for input a person is giving through a real device or an accessibility setup. Automation that
  plays games for the user (bots, macros that break a game's rules) is not a goal, and the app shows the general
  warning before virtual output is first used.

## 11. Owner decisions (safe default used until he says otherwise)

| # | Question | Default |
|---|---|---|
| D1 | Try the `InputInjector` route first? | Yes, test U1 before any driver code |
| D2 | Driver architecture | Option A (KMDF + VHF), HID only |
| D3 | XInput visibility (option C) | Not built; needs a legal check of using Microsoft's hardware ids |
| D4 | Vendor and product ids | Get our own (USB-IF); test-only value in development builds; never another company's |
| D5 | Broker service | None in 1.0 |
| D6 | Signing route | Attestation signing; HLK/WHCP later and optional |
| D7 | Who may use the driver | Interactive users (not only administrators) |

## 12. Status and where things are

| Part | State |
|---|---|
| This design | Written 2026-11-29 |
| `VirtualPad` interface, unavailable and fake backends | Built, tested on Linux (`okayinput_driver`); not used by any other code yet |
| Protocol layouts and validator | Built, tested on Linux; compiles freestanding and with MinGW; never run in a driver |
| Remapping engine's VirtualPad sink, the app's toggle | Not built (input plan stages 5 and 7) |
| The driver, INF, installer component | **Not built. Blocked on signing** (owner steps 2 to 4) |
| `DriverVirtualPadBackend` | Not built (needs the driver) |
| Input plan stage 17 row pointing here | To do when `docs/engine/input_plan.md` lands on main (it is on `claude2/input-audit`) |

## 13. Written from

Microsoft's Windows Driver Kit documentation (topics named in place: Virtual HID Framework, UMDF HID minidrivers, bus
driver enumeration, I/O control codes and buffer methods, framework file objects and I/O queues, SDDL for device
objects, the driver security checklist and threat modelling, Driver Verifier, KMDF Verifier, CodeQL and the Static
Tools Logo test, HVCI compatibility, driver signing policy, test signing, attestation signing, PnPUtil, root-enumerated
device installation), Microsoft's documentation of XInput, Windows.Gaming.Input and
`Windows.UI.Input.Preview.Injection.InputInjector`, the USB Device Class Definition for HID and the HID Usage Tables
(Generic Desktop: Game Pad, Joystick; Simulation Controls: Steering, Accelerator, Brake), and the input plan. No code was read from or
copied out of any other project or driver; the interface GUID was generated for this project.
