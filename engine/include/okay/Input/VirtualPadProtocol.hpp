#pragma once
// OkayInput Driver protocol, version 1: the messages between user mode (OkayInput's VirtualPad backend) and our own,
// future, optional virtual controller driver. DESIGN ONLY: no driver exists yet (it is blocked on Microsoft signing,
// docs/engine/okayinput_driver.md). This header fixes the bytes now so the driver and the user-mode side can be written
// later against one checked layout, and so every rule the driver must apply to an incoming message is tested today.
//
// Written for this project from Microsoft's Windows Driver Kit documentation topics "Defining I/O Control Codes"
// (the CTL_CODE bit layout, vendor function codes from 0x800, vendor device types from 0x8000), "Buffer Descriptions
// for I/O Control Codes" (METHOD_BUFFERED), "Security Descriptor Definition Language" and "SDDL for Device Objects"
// (the access string), and from the USB HID specification's idea of input and output reports. No driver code from any
// other project was read or copied (CLAUDE.md rule 19a): no ViGEm, ScpVBus, vJoy, HidHide or WDK sample code.
//
// Where it lives: engine/include/okay/Input/ until stage 4 of the input plan creates the okayinput/ core library;
// stage 4 moves this header there unchanged.
//
// Kernel-safe on purpose: only <stdint.h> and <stddef.h>, no exceptions, no allocation, no static constructors, no
// standard library, so the same file can be compiled into the driver. Every multi-byte field is little-endian (all
// Windows targets are), every struct uses natural alignment with explicit padding, and static_asserts pin each size
// and offset so MSVC, clang and MinGW agree.
#include <stddef.h>
#include <stdint.h>

namespace okay {
namespace vpadproto {

// ---- Version -------------------------------------------------------------------------------------------------------
// Major: a change that breaks a layout. The driver refuses a different major (Status::VersionMismatch).
// Minor: something added without changing an existing layout (a new message type, a new kind, a new flag bit).
// Within one major every message type has exactly one size; a new field means a new message type, never a bigger struct.
constexpr uint16_t kVersionMajor = 1;
constexpr uint16_t kVersionMinor = 0;
constexpr uint32_t kMagic = 0x44494B4Fu;  // the bytes 'O' 'K' 'I' 'D' in memory order (little-endian)

// ---- Limits (checked on every message) -----------------------------------------------------------------------------
constexpr uint32_t kMaxMessageBytes = 256;      // no request or reply is larger; anything bigger is refused unread
constexpr uint32_t kMaxDevicesTotal = 16;       // virtual devices the driver will hold at once, all callers together
constexpr uint32_t kMaxDevicesPerHandle = 8;    // per open handle (per process that opened the control device)
constexpr uint32_t kMaxButtons = 32;            // one 32-bit mask
constexpr uint32_t kMaxAxes = 8;
constexpr uint32_t kMaxHats = 4;
constexpr uint32_t kMaxPendingReads = 4;        // READ_OUTPUT requests one handle may leave waiting
constexpr uint8_t kHatCentred = 8;              // hat values 0..7 = N, NE, E, SE, S, SW, W, NW; 8 = released

// ---- Device kinds --------------------------------------------------------------------------------------------------
enum class Kind : uint32_t {
    HidGamepad = 1,    // generic HID game pad (usage page Generic Desktop, usage Game Pad)
    HidJoystick = 2,   // HID joystick / flight stick (usage Joystick)
    HidWheel = 3,      // HID wheel and pedals (Simulation Controls page: steering, accelerator, brake)
    XusbGamepad = 4,   // Xbox-style, visible to XInput. RESERVED: protocol 1.0 drivers answer KindNotSupported
};
constexpr uint32_t KindBit(Kind k) { return 1u << static_cast<uint32_t>(k); }
constexpr bool KindKnown(uint32_t k) { return k >= 1 && k <= 4; }

// ---- Message types and IOCTL codes ---------------------------------------------------------------------------------
enum class MsgType : uint32_t {
    GetVersion = 1,
    GetCaps = 2,
    CreateDevice = 3,
    DestroyDevice = 4,
    SubmitInput = 5,
    ReadOutput = 6,
    // 7..15 reserved for version 1.x (7 = the optional shared ring setup, section 5.5 of the design; not defined yet)
};
constexpr uint32_t kMsgTypeCount = 6;

// The Windows control-code layout (WDK "Defining I/O Control Codes"): bits 16-31 device type, 14-15 required access,
// 2-13 function, 0-1 transfer method. Written out here so this header needs no Windows header.
constexpr uint32_t kDeviceType = 0x8A51;  // a vendor device type (0x8000 and up are for vendors)
constexpr uint32_t kMethodBuffered = 0;   // METHOD_BUFFERED: the I/O manager copies both buffers; no user pointer is
                                          // ever touched by the driver (design section 6.3)
constexpr uint32_t kAccessAny = 0;        // FILE_ANY_ACCESS
constexpr uint32_t kAccessRead = 1;       // FILE_READ_DATA
constexpr uint32_t kAccessWrite = 2;      // FILE_WRITE_DATA
constexpr uint32_t kFunctionBase = 0x900; // vendor functions start at 0x800; ours start at 0x900

constexpr uint32_t ControlCode(uint32_t deviceType, uint32_t function, uint32_t method, uint32_t access) {
    return (deviceType << 16) | (access << 14) | (function << 2) | method;
}
// Queries need a handle opened for reading; anything that creates, changes or removes a device needs read and write.
constexpr uint32_t AccessFor(MsgType t) {
    return (t == MsgType::GetVersion || t == MsgType::GetCaps) ? kAccessRead : (kAccessRead | kAccessWrite);
}
constexpr uint32_t IoctlFor(MsgType t) {
    return ControlCode(kDeviceType, kFunctionBase + static_cast<uint32_t>(t), kMethodBuffered, AccessFor(t));
}
constexpr uint32_t kIoctlGetVersion = IoctlFor(MsgType::GetVersion);
constexpr uint32_t kIoctlGetCaps = IoctlFor(MsgType::GetCaps);
constexpr uint32_t kIoctlCreateDevice = IoctlFor(MsgType::CreateDevice);
constexpr uint32_t kIoctlDestroyDevice = IoctlFor(MsgType::DestroyDevice);
constexpr uint32_t kIoctlSubmitInput = IoctlFor(MsgType::SubmitInput);
constexpr uint32_t kIoctlReadOutput = IoctlFor(MsgType::ReadOutput);

// The message type an IOCTL code stands for, or 0 for a code that is not ours.
constexpr uint32_t TypeForIoctl(uint32_t ioctl) {
    for (uint32_t t = 1; t <= kMsgTypeCount; ++t)
        if (IoctlFor(static_cast<MsgType>(t)) == ioctl) return t;
    return 0;
}

// ---- Status codes --------------------------------------------------------------------------------------------------
// Carried in every reply. A message too broken to answer (no room for a reply) fails at the transport level instead
// (design section 5.4 maps each to an NTSTATUS name).
enum class Status : uint32_t {
    Ok = 0,
    BadMagic = 1,             // not one of our messages
    VersionMismatch = 2,      // major version differs
    BadSize = 3,              // the size field, the buffer length and the type's fixed size do not all agree
    UnknownType = 4,          // type not defined, or it does not match the IOCTL code
    ReservedNotZero = 5,      // a reserved field or flag bit is set (kept zero so a later minor can use it)
    BadKind = 6,              // device kind not defined
    KindNotSupported = 7,     // defined but this driver does not offer it (XusbGamepad in 1.0)
    BadCount = 8,             // button, axis or hat count out of range
    NoSuchDevice = 9,         // id not created by this handle, or already destroyed
    TooManyDevices = 10,      // per-handle or total limit reached
    BadValue = 11,            // a button above the device's count, a hat above 8, an axis or hat the device lacks set
    Disabled = 12,            // the driver's kill switch is on (design section 6.9)
    AccessDenied = 13,        // handle not opened with the access the IOCTL needs
    ReplyBufferTooSmall = 14, // the caller's output buffer cannot hold the reply
    Busy = 15,                // too many READ_OUTPUT requests waiting on this handle
    Unavailable = 16,         // user mode only: no driver to talk to
    Internal = 17,            // the driver could not do it (out of memory, framework failure)
};
constexpr uint32_t kStatusCount = 18;

// ---- Layouts -------------------------------------------------------------------------------------------------------
struct MsgHeader {           // starts every request
    uint32_t magic;          // kMagic
    uint16_t versionMajor;   // kVersionMajor of the sender
    uint16_t versionMinor;   // kVersionMinor of the sender
    uint32_t type;           // MsgType
    uint32_t size;           // total bytes of this message, header included
    uint32_t sequence;       // chosen by the caller, echoed in the reply
    uint32_t flags;          // must be 0 in version 1
};
struct ReplyHeader {         // starts every reply
    MsgHeader header;        // magic, the driver's version, the same type, the reply's size, the request's sequence
    uint32_t status;         // Status
    uint32_t detail;         // which field failed (the byte offset into the request), 0 when status is Ok
};

struct GetVersionRequest { MsgHeader header; };
struct GetVersionReply {
    ReplyHeader reply;
    uint16_t driverMajor;
    uint16_t driverMinor;
    uint16_t oldestMajor;    // the oldest major the driver still answers (equal to driverMajor in 1.0)
    uint16_t reserved;
};

struct GetCapsRequest { MsgHeader header; };
enum CapsFlag : uint32_t {
    kCapsDisabled = 1u << 0,         // the kill switch is on: CreateDevice answers Disabled
    kCapsXinputVisible = 1u << 1,    // XusbGamepad devices are offered (never set in 1.0)
    kCapsTestSigned = 1u << 2,       // the driver knows it is a test-signed development build
};
enum OutputField : uint32_t {
    kOutLowMotor = 1u << 0,
    kOutHighMotor = 1u << 1,
    kOutLeftTriggerMotor = 1u << 2,
    kOutRightTriggerMotor = 1u << 3,
    kOutLightbar = 1u << 4,
    kOutPlayerLeds = 1u << 5,
};
constexpr uint32_t kOutAll = 0x3Fu;
struct GetCapsReply {
    ReplyHeader reply;
    uint32_t kindsMask;              // KindBit() of each kind offered
    uint32_t maxDevicesTotal;
    uint32_t maxDevicesPerHandle;
    uint32_t maxButtons;
    uint32_t maxAxes;
    uint32_t maxHats;
    uint32_t outputFields;           // OutputField bits the driver can pass back
    uint32_t flags;                  // CapsFlag
};

struct CreateDeviceRequest {
    MsgHeader header;
    uint32_t kind;                   // Kind
    uint16_t buttonCount;            // 0..kMaxButtons
    uint16_t axisCount;              // 0..kMaxAxes (a wheel needs at least 1)
    uint8_t hatCount;                // 0..kMaxHats
    uint8_t playerHint;              // 0 = any, 1..8 = the slot the caller would like (the driver may ignore it)
    uint16_t outputFields;           // OutputField bits the caller wants back (rumble, LEDs); only bits in kOutAll
    uint32_t reserved;               // 0
    // No name, vendor or product id from the caller: the driver names and labels every device itself as virtual
    // (design section 6.7), so a caller cannot make a virtual device look like a real one.
};
struct CreateDeviceReply {
    ReplyHeader reply;
    uint32_t deviceId;               // chosen by the driver, never 0, never reused while the driver runs
    uint32_t reserved;
};

struct DestroyDeviceRequest {
    MsgHeader header;
    uint32_t deviceId;
    uint32_t reserved;
};
struct DestroyDeviceReply { ReplyHeader reply; };

struct InputReport {
    uint32_t buttons;                // bit n = button n+1; bits at or above the device's buttonCount must be 0
    int16_t axes[kMaxAxes];          // -32768..32767; axes at or above axisCount must be 0
    uint8_t hats[kMaxHats];          // 0..7 or kHatCentred; hats at or above hatCount must be kHatCentred
};
struct SubmitInputRequest {
    MsgHeader header;
    uint32_t deviceId;
    uint32_t reserved;
    InputReport report;
};
struct SubmitInputReply { ReplyHeader reply; };

struct ReadOutputRequest {           // left waiting by the driver until a game sends rumble or LEDs ("inverted call")
    MsgHeader header;
    uint32_t deviceId;               // 0 = any device of this handle
    uint32_t reserved;
};
struct OutputReport {
    uint16_t lowMotor;               // 0..65535, the heavy (left) motor
    uint16_t highMotor;              // the light (right) motor
    uint16_t leftTriggerMotor;
    uint16_t rightTriggerMotor;
    uint8_t lightbar[3];             // red, green, blue
    uint8_t playerLeds;              // bit mask, 5 bits used
    uint32_t valid;                  // OutputField bits that carry a value in this report
};
struct ReadOutputReply {
    ReplyHeader reply;
    uint32_t deviceId;
    uint32_t outputSequence;         // counts output reports per device, so a lost one can be seen
    OutputReport report;
};

// ---- Pinned sizes and offsets (a change here is a new major version) -----------------------------------------------
static_assert(sizeof(MsgHeader) == 24, "MsgHeader is 24 bytes");
static_assert(offsetof(MsgHeader, type) == 8 && offsetof(MsgHeader, size) == 12 && offsetof(MsgHeader, flags) == 20,
              "MsgHeader offsets");
static_assert(sizeof(ReplyHeader) == 32 && offsetof(ReplyHeader, status) == 24, "ReplyHeader");
static_assert(sizeof(GetVersionRequest) == 24 && sizeof(GetVersionReply) == 40, "GetVersion");
static_assert(sizeof(GetCapsRequest) == 24 && sizeof(GetCapsReply) == 64, "GetCaps");
static_assert(sizeof(CreateDeviceRequest) == 40 && offsetof(CreateDeviceRequest, outputFields) == 34, "CreateDevice");
static_assert(sizeof(CreateDeviceReply) == 40, "CreateDeviceReply");
static_assert(sizeof(DestroyDeviceRequest) == 32 && sizeof(DestroyDeviceReply) == 32, "DestroyDevice");
static_assert(sizeof(InputReport) == 24 && offsetof(InputReport, hats) == 20, "InputReport");
static_assert(sizeof(SubmitInputRequest) == 56 && offsetof(SubmitInputRequest, report) == 32, "SubmitInput");
static_assert(sizeof(SubmitInputReply) == 32, "SubmitInputReply");
static_assert(sizeof(ReadOutputRequest) == 32, "ReadOutputRequest");
static_assert(sizeof(OutputReport) == 16 && offsetof(OutputReport, valid) == 12, "OutputReport");
static_assert(sizeof(ReadOutputReply) == 56 && offsetof(ReadOutputReply, report) == 40, "ReadOutputReply");
static_assert(kVersionMajor == 1, "the sizes above are version 1's; a new major needs new asserts");

// Fixed sizes per type (index = MsgType), 0 for an undefined type.
constexpr uint32_t RequestSize(uint32_t type) {
    return type == 1 ? sizeof(GetVersionRequest) : type == 2 ? sizeof(GetCapsRequest)
         : type == 3 ? sizeof(CreateDeviceRequest) : type == 4 ? sizeof(DestroyDeviceRequest)
         : type == 5 ? sizeof(SubmitInputRequest) : type == 6 ? sizeof(ReadOutputRequest) : 0;
}
constexpr uint32_t ReplySize(uint32_t type) {
    return type == 1 ? sizeof(GetVersionReply) : type == 2 ? sizeof(GetCapsReply)
         : type == 3 ? sizeof(CreateDeviceReply) : type == 4 ? sizeof(DestroyDeviceReply)
         : type == 5 ? sizeof(SubmitInputReply) : type == 6 ? sizeof(ReadOutputReply) : 0;
}
static_assert(RequestSize(6) <= kMaxMessageBytes && ReplySize(2) <= kMaxMessageBytes, "within the message limit");

// ---- Labels the driver must use (design section 6.7: visibly virtual, never hidden) --------------------------------
// The control device's interface class, a GUID made for this project (random, version 4). User mode finds the driver
// by this interface; no other name or symbolic link is published.
struct InterfaceGuid { uint32_t d1; uint16_t d2, d3; uint8_t d4[8]; };
constexpr InterfaceGuid kControlInterface = {0xc9baf87au, 0x6d71, 0x4887, {0x91, 0xf8, 0x09, 0x5f, 0x16, 0x33, 0x57, 0x1e}};
// Hardware ids and names (PnP). Each says "Virtual" so Device Manager, games and anti-cheat can tell.
constexpr const char* kRootHardwareId = "Root\\OkayInputVirtualControllerBus";
constexpr const char* kHardwareIdGamepad = "OkayInput\\VirtualHidGamepad";
constexpr const char* kHardwareIdJoystick = "OkayInput\\VirtualHidJoystick";
constexpr const char* kHardwareIdWheel = "OkayInput\\VirtualHidWheel";
constexpr const char* kProductNameGamepad = "OkayInput Virtual Gamepad (virtual device)";
constexpr const char* kProductNameJoystick = "OkayInput Virtual Joystick (virtual device)";
constexpr const char* kProductNameWheel = "OkayInput Virtual Wheel (virtual device)";
// Who may open the control device (SDDL): full access for SYSTEM (SY) and Administrators (BA), read and write for
// users signed in at the console or by Remote Desktop (IU, interactive). No network logons, services or anonymous.
// "P" protects the list from inherited entries. Set in the INF and again by the driver when it creates the device.
constexpr const char* kControlDeviceSddl = "D:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;GRGW;;;IU)";

// ---- Validation (the exact checks the driver runs on every request; tested by tests/test_okayinput_driver.cpp) -----
namespace detail {
inline void CopyBytes(void* dst, const void* src, size_t n) {
    // byte copy: the buffer may not be aligned, and this header must not depend on any library
    auto* d = static_cast<uint8_t*>(dst);
    const auto* s = static_cast<const uint8_t*>(src);
    for (size_t i = 0; i < n; ++i) d[i] = s[i];
}
inline void ZeroBytes(void* dst, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    for (size_t i = 0; i < n; ++i) d[i] = 0;
}
}  // namespace detail

struct Verdict {
    Status status;
    uint32_t detail;  // byte offset of the field that failed, 0 when Ok
};
constexpr Verdict Pass() { return {Status::Ok, 0}; }
constexpr Verdict Fail(Status s, uint32_t offset) { return {s, offset}; }

// Step 1: the header of a request that arrived with IOCTL `ioctl` in a buffer of `length` bytes. `grantedAccess` is
// the handle's access (kAccessRead / kAccessWrite bits) as the driver learnt it when the handle was opened.
// On success `out` holds a private copy of the whole request (the driver never reads the caller's buffer twice).
inline Verdict ValidateRequest(uint32_t ioctl, uint32_t grantedAccess, const void* buffer, size_t length,
                               void* out, size_t outCapacity) {
    const uint32_t type = TypeForIoctl(ioctl);
    if (type == 0) return Fail(Status::UnknownType, 0);
    const uint32_t need = AccessFor(static_cast<MsgType>(type));
    if ((grantedAccess & need) != need) return Fail(Status::AccessDenied, 0);
    if (buffer == nullptr || length < sizeof(MsgHeader)) return Fail(Status::BadSize, 0);
    if (length > kMaxMessageBytes) return Fail(Status::BadSize, 0);
    MsgHeader h;
    detail::CopyBytes(&h, buffer, sizeof h);
    if (h.magic != kMagic) return Fail(Status::BadMagic, offsetof(MsgHeader, magic));
    if (h.versionMajor != kVersionMajor) return Fail(Status::VersionMismatch, offsetof(MsgHeader, versionMajor));
    if (h.type != type) return Fail(Status::UnknownType, offsetof(MsgHeader, type));
    const uint32_t fixed = RequestSize(type);
    if (h.size != fixed || length != fixed) return Fail(Status::BadSize, offsetof(MsgHeader, size));
    if (h.flags != 0) return Fail(Status::ReservedNotZero, offsetof(MsgHeader, flags));
    if (out == nullptr || outCapacity < fixed) return Fail(Status::Internal, 0);
    detail::CopyBytes(out, buffer, fixed);
    return Pass();
}

// Step 2: the fields of each request, on the private copy.
inline Verdict CheckCreate(const CreateDeviceRequest& r, uint32_t offeredKindsMask) {
    if (!KindKnown(r.kind)) return Fail(Status::BadKind, offsetof(CreateDeviceRequest, kind));
    if ((offeredKindsMask & (1u << r.kind)) == 0) return Fail(Status::KindNotSupported, offsetof(CreateDeviceRequest, kind));
    if (r.buttonCount > kMaxButtons) return Fail(Status::BadCount, offsetof(CreateDeviceRequest, buttonCount));
    if (r.axisCount > kMaxAxes) return Fail(Status::BadCount, offsetof(CreateDeviceRequest, axisCount));
    if (r.hatCount > kMaxHats) return Fail(Status::BadCount, offsetof(CreateDeviceRequest, hatCount));
    if (r.kind == static_cast<uint32_t>(Kind::HidWheel) && r.axisCount < 1)
        return Fail(Status::BadCount, offsetof(CreateDeviceRequest, axisCount));
    if (r.buttonCount == 0 && r.axisCount == 0 && r.hatCount == 0)
        return Fail(Status::BadCount, offsetof(CreateDeviceRequest, buttonCount));
    if (r.playerHint > 8) return Fail(Status::BadValue, offsetof(CreateDeviceRequest, playerHint));
    if ((r.outputFields & ~kOutAll) != 0) return Fail(Status::ReservedNotZero, offsetof(CreateDeviceRequest, outputFields));
    if (r.reserved != 0) return Fail(Status::ReservedNotZero, offsetof(CreateDeviceRequest, reserved));
    return Pass();
}
inline Verdict CheckDestroy(const DestroyDeviceRequest& r) {
    if (r.deviceId == 0) return Fail(Status::NoSuchDevice, offsetof(DestroyDeviceRequest, deviceId));
    if (r.reserved != 0) return Fail(Status::ReservedNotZero, offsetof(DestroyDeviceRequest, reserved));
    return Pass();
}
inline Verdict CheckReadOutput(const ReadOutputRequest& r) {
    if (r.reserved != 0) return Fail(Status::ReservedNotZero, offsetof(ReadOutputRequest, reserved));
    return Pass();
}
// The report against the shape the device was created with.
inline Verdict CheckReport(const InputReport& rep, uint32_t buttonCount, uint32_t axisCount, uint32_t hatCount,
                           uint32_t baseOffset = offsetof(SubmitInputRequest, report)) {
    if (buttonCount < 32 && (rep.buttons >> buttonCount) != 0) return Fail(Status::BadValue, baseOffset);
    for (uint32_t i = 0; i < kMaxAxes; ++i)
        if (i >= axisCount && rep.axes[i] != 0)
            return Fail(Status::BadValue, baseOffset + uint32_t(offsetof(InputReport, axes)) + 2 * i);
    for (uint32_t i = 0; i < kMaxHats; ++i) {
        const uint32_t at = baseOffset + uint32_t(offsetof(InputReport, hats)) + i;
        if (rep.hats[i] > kHatCentred) return Fail(Status::BadValue, at);
        if (i >= hatCount && rep.hats[i] != kHatCentred) return Fail(Status::BadValue, at);
    }
    return Pass();
}
inline Verdict CheckSubmit(const SubmitInputRequest& r, uint32_t buttonCount, uint32_t axisCount, uint32_t hatCount) {
    if (r.deviceId == 0) return Fail(Status::NoSuchDevice, offsetof(SubmitInputRequest, deviceId));
    if (r.reserved != 0) return Fail(Status::ReservedNotZero, offsetof(SubmitInputRequest, reserved));
    return CheckReport(r.report, buttonCount, axisCount, hatCount);
}
// User mode checks the driver's replies too (a driver of another version, or a broken one, must not crash the app).
inline Verdict ValidateReply(uint32_t expectType, uint32_t expectSequence, const void* buffer, size_t length) {
    const uint32_t fixed = ReplySize(expectType);
    if (fixed == 0) return Fail(Status::UnknownType, 0);
    if (buffer == nullptr || length != fixed) return Fail(Status::BadSize, 0);
    ReplyHeader r;
    detail::CopyBytes(&r, buffer, sizeof r);
    if (r.header.magic != kMagic) return Fail(Status::BadMagic, 0);
    if (r.header.versionMajor != kVersionMajor) return Fail(Status::VersionMismatch, offsetof(MsgHeader, versionMajor));
    if (r.header.type != expectType) return Fail(Status::UnknownType, offsetof(MsgHeader, type));
    if (r.header.size != fixed) return Fail(Status::BadSize, offsetof(MsgHeader, size));
    if (r.header.sequence != expectSequence) return Fail(Status::BadValue, offsetof(MsgHeader, sequence));
    if (r.status >= kStatusCount) return Fail(Status::BadValue, offsetof(ReplyHeader, status));
    return Pass();
}

// ---- Building messages ---------------------------------------------------------------------------------------------
inline MsgHeader MakeHeader(MsgType type, uint32_t sequence) {
    MsgHeader h;
    h.magic = kMagic;
    h.versionMajor = kVersionMajor;
    h.versionMinor = kVersionMinor;
    h.type = static_cast<uint32_t>(type);
    h.size = RequestSize(h.type);
    h.sequence = sequence;
    h.flags = 0;
    return h;
}
inline ReplyHeader MakeReply(MsgType type, uint32_t sequence, Status status, uint32_t detailOffset = 0) {
    ReplyHeader r;
    r.header = MakeHeader(type, sequence);
    r.header.size = ReplySize(r.header.type);
    r.status = static_cast<uint32_t>(status);
    r.detail = detailOffset;
    return r;
}
inline InputReport NeutralReport() {
    InputReport r;
    detail::ZeroBytes(&r, sizeof r);
    for (uint32_t i = 0; i < kMaxHats; ++i) r.hats[i] = kHatCentred;
    return r;
}

// Plain words for a status (logs and the app's explanation line).
inline const char* StatusText(Status s) {
    switch (s) {
    case Status::Ok: return "ok";
    case Status::BadMagic: return "not an OkayInput Driver message";
    case Status::VersionMismatch: return "the driver and the app speak different protocol versions";
    case Status::BadSize: return "the message has the wrong size";
    case Status::UnknownType: return "unknown message type";
    case Status::ReservedNotZero: return "a reserved field is not zero";
    case Status::BadKind: return "unknown device kind";
    case Status::KindNotSupported: return "this driver does not offer that kind of device";
    case Status::BadCount: return "button, axis or hat count out of range";
    case Status::NoSuchDevice: return "no such virtual device";
    case Status::TooManyDevices: return "too many virtual devices";
    case Status::BadValue: return "a value is out of range for this device";
    case Status::Disabled: return "virtual controller output is switched off in the driver";
    case Status::AccessDenied: return "not allowed to use the virtual controller driver";
    case Status::ReplyBufferTooSmall: return "reply buffer too small";
    case Status::Busy: return "too many requests waiting";
    case Status::Unavailable: return "the OkayInput Driver is not available";
    case Status::Internal: return "the driver could not do it";
    }
    return "unknown status";
}

}  // namespace vpadproto
}  // namespace okay
