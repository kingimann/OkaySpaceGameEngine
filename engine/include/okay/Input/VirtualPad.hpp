#pragma once
// VirtualPad: OkayInput's output seam for VIRTUAL controllers (a pad, joystick or wheel that other programs see as a
// device). The only real backend will be our own optional OkayInput Driver, which is designed but NOT built: a kernel
// driver must be signed by Microsoft first (owner's step, docs/engine/okayinput_driver.md). Until then the default
// backend is UnavailableVirtualPadBackend, which says plainly why, and nothing else in OkayInput depends on this file:
// controller reading, recognition, remapping, profiles, calibration, keyboard and mouse output and the engine's input
// all work without it (owner, 2026-11-29: "OkayInput and OkayEngine must remain fully functional without it").
//
// Backends:
//   UnavailableVirtualPadBackend  the default; Available() is false, WhyUnavailable() gives the reason and a sentence
//   FakeVirtualPadBackend         in memory, for tests and for building the app's UI before the driver exists; it runs
//                                 every request through the same checks the driver will run (VirtualPadProtocol.hpp)
//   (later) DriverVirtualPadBackend  opens the driver's control interface and speaks protocol 1 over IOCTLs (Windows)
//
// Threading: single-threaded by design. Output (rumble, LEDs) is delivered by Pump() on the caller's thread, so no lock
// is needed and the header stays free of <mutex> (CLAUDE.md rule 21a).
//
// Where it lives: engine/include/okay/Input/ until stage 4 of the input plan creates the okayinput/ core library;
// stage 4 moves it there unchanged. Written for this project from its own design doc; no other project's code used.
#include "okay/Input/VirtualPadProtocol.hpp"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace okay {

enum class VirtualPadKind : uint8_t {
    Gamepad = 1,    // generic HID pad: DirectInput, Raw Input, Windows.Gaming.Input see it; XInput does NOT
    Joystick = 2,   // HID joystick / flight stick
    Wheel = 3,      // HID wheel and pedals
    XboxStyle = 4,  // XInput-visible. Not offered by protocol 1.0 (needs a bus driver: design section 3.3)
};

// Why virtual output cannot be used right now. Each has a plain sentence (VirtualPadReasonText).
enum class VirtualPadAvailability : uint8_t {
    Available = 0,
    NotBuilt,            // this build has no driver backend (true for every release until signing is done)
    NotWindows,          // the driver is Windows-only
    DriverNotInstalled,  // the backend exists, the optional driver is not installed
    DriverTooOld,        // installed driver speaks another protocol major version
    DriverDisabled,      // the driver's own kill switch is on (admin setting)
    TurnedOffByUser,     // the app's off switch, the panic hotkey, or OKAY_VIRTUALPAD=off
    AccessDenied,        // the control device refused this user (not an interactive session)
};

inline const char* VirtualPadReasonText(VirtualPadAvailability a) {
    switch (a) {
    case VirtualPadAvailability::Available: return "Virtual controller output is available.";
    case VirtualPadAvailability::NotBuilt:
        return "Virtual controller output needs the optional OkayInput Driver. It is designed but not built yet, because "
               "a Windows driver must be signed by Microsoft before anyone can install it. Everything else in OkayInput "
               "works without it: reading controllers, remapping, profiles, calibration and keyboard and mouse output.";
    case VirtualPadAvailability::NotWindows:
        return "Virtual controller output is only planned for Windows. Everything else works without it.";
    case VirtualPadAvailability::DriverNotInstalled:
        return "The optional OkayInput Driver is not installed. Install it from the OkayInput installer's optional parts "
               "to turn on virtual controller output. Everything else works without it.";
    case VirtualPadAvailability::DriverTooOld:
        return "The installed OkayInput Driver is a different version from this app. Update the driver (or the app) to "
               "use virtual controller output.";
    case VirtualPadAvailability::DriverDisabled:
        return "Virtual controller output is switched off in the OkayInput Driver by an administrator.";
    case VirtualPadAvailability::TurnedOffByUser:
        return "Virtual controller output is switched off (the off switch, the panic hotkey or OKAY_VIRTUALPAD=off).";
    case VirtualPadAvailability::AccessDenied:
        return "This account is not allowed to use the OkayInput Driver. Only users signed in at this PC can.";
    }
    return "Virtual controller output is not available.";
}

struct VirtualPadUnavailable {
    VirtualPadAvailability why = VirtualPadAvailability::NotBuilt;
    std::string message;  // VirtualPadReasonText(why), plus detail when the backend has some
};

enum class VirtualPadError : uint8_t {
    None = 0,
    Unavailable,   // the backend cannot create devices (see WhyUnavailable)
    TurnedOff,     // the kill switch was used; devices are gone until the user turns output back on
    BadDesc,       // kind not offered, or counts out of range
    TooMany,       // device limit reached
    Closed,        // the device was destroyed or the driver went away
    BadState,      // a value outside the device's shape (a button above its count, ...)
};

struct VirtualPadCaps {
    uint32_t kindsMask = 0;  // 1u << VirtualPadKind
    int maxDevices = 0;
    int maxButtons = 0, maxAxes = 0, maxHats = 0;
    bool rumble = false, triggerRumble = false, lightbar = false, playerLeds = false;
    bool xinputVisible = false;
    bool Offers(VirtualPadKind k) const { return (kindsMask >> static_cast<uint32_t>(k)) & 1u; }
};

struct VirtualPadDesc {
    VirtualPadKind kind = VirtualPadKind::Gamepad;
    int buttons = 16, axes = 6, hats = 1;  // a common pad: 16 buttons, two sticks and two triggers, one d-pad
    bool wantRumble = true, wantLeds = false;
    int playerHint = 0;                    // 0 = any, 1..8
};

// What the virtual device reports. Sticks -1..1, triggers 0..1 (they are axes too), hats 0..7 or -1 = released.
struct VirtualPadState {
    uint32_t buttons = 0;
    float axes[vpadproto::kMaxAxes] = {};
    int hats[vpadproto::kMaxHats] = {-1, -1, -1, -1};
    void SetButton(int index, bool down) {
        if (index < 0 || index >= 32) return;
        if (down) buttons |= (1u << index); else buttons &= ~(1u << index);
    }
};

// What a game sent back to the virtual device. Motors 0..1.
struct VirtualPadOutput {
    float lowMotor = 0, highMotor = 0, leftTriggerMotor = 0, rightTriggerMotor = 0;
    uint8_t lightbar[3] = {0, 0, 0};
    uint8_t playerLeds = 0;
    uint32_t valid = 0;  // vpadproto::OutputField bits
};
using VirtualPadOutputFn = std::function<void(const VirtualPadOutput&)>;

// ---- Conversions to and from the protocol (shared by the fake and the future driver backend) ----------------------
inline int16_t VirtualPadAxisToWire(float v) {
    if (!(v == v)) return 0;  // NaN
    if (v >= 1.0f) return 32767;
    if (v <= -1.0f) return -32767;  // symmetric: -32768 is never produced
    return static_cast<int16_t>(std::lround(v * 32767.0f));
}
inline float VirtualPadAxisFromWire(int16_t v) {
    return v <= -32767 ? -1.0f : static_cast<float>(v) / 32767.0f;
}
inline vpadproto::InputReport VirtualPadToWire(const VirtualPadState& s, const VirtualPadDesc& d) {
    vpadproto::InputReport r = vpadproto::NeutralReport();
    r.buttons = s.buttons;
    for (int i = 0; i < static_cast<int>(vpadproto::kMaxAxes); ++i) r.axes[i] = VirtualPadAxisToWire(s.axes[i]);
    for (int i = 0; i < static_cast<int>(vpadproto::kMaxHats); ++i)
        r.hats[i] = (s.hats[i] >= 0 && s.hats[i] <= 7) ? static_cast<uint8_t>(s.hats[i])
                  : (s.hats[i] < 0 ? vpadproto::kHatCentred : static_cast<uint8_t>(0xFF));  // 0xFF fails the check
    // Unused axes and hats are forced neutral here so a sloppy caller is not refused for a slot it never meant to use;
    // buttons above the count and bad hat values are left in, so the protocol check refuses them.
    for (int i = d.axes; i < static_cast<int>(vpadproto::kMaxAxes); ++i) if (i >= 0) r.axes[i] = 0;
    for (int i = d.hats; i < static_cast<int>(vpadproto::kMaxHats); ++i) if (i >= 0) r.hats[i] = vpadproto::kHatCentred;
    return r;
}
inline VirtualPadOutput VirtualPadOutputFromWire(const vpadproto::OutputReport& o) {
    VirtualPadOutput out;
    out.valid = o.valid & vpadproto::kOutAll;
    out.lowMotor = o.lowMotor / 65535.0f;
    out.highMotor = o.highMotor / 65535.0f;
    out.leftTriggerMotor = o.leftTriggerMotor / 65535.0f;
    out.rightTriggerMotor = o.rightTriggerMotor / 65535.0f;
    std::memcpy(out.lightbar, o.lightbar, 3);
    out.playerLeds = static_cast<uint8_t>(o.playerLeds & 0x1F);
    return out;
}
inline vpadproto::CreateDeviceRequest VirtualPadCreateRequest(const VirtualPadDesc& d, uint32_t sequence) {
    vpadproto::CreateDeviceRequest r;
    std::memset(&r, 0, sizeof r);
    r.header = vpadproto::MakeHeader(vpadproto::MsgType::CreateDevice, sequence);
    r.kind = static_cast<uint32_t>(d.kind);
    auto clampU = [](int v, int hi) { return v < 0 ? 0 : (v > hi ? hi + 1 : v); };  // out of range stays out of range
    r.buttonCount = static_cast<uint16_t>(clampU(d.buttons, 1000));
    r.axisCount = static_cast<uint16_t>(clampU(d.axes, 1000));
    r.hatCount = static_cast<uint8_t>(clampU(d.hats, 200));
    r.playerHint = static_cast<uint8_t>(clampU(d.playerHint, 200));
    r.outputFields = static_cast<uint16_t>(
        (d.wantRumble ? (vpadproto::kOutLowMotor | vpadproto::kOutHighMotor | vpadproto::kOutLeftTriggerMotor |
                         vpadproto::kOutRightTriggerMotor) : 0u) |
        (d.wantLeds ? (vpadproto::kOutLightbar | vpadproto::kOutPlayerLeds) : 0u));
    return r;
}

// ---- The interfaces ------------------------------------------------------------------------------------------------
class VirtualPad {
public:
    virtual ~VirtualPad() = default;  // destroying the object removes the virtual device from Windows
    virtual uint32_t Id() const = 0;
    virtual const VirtualPadDesc& Desc() const = 0;
    virtual VirtualPadError Submit(const VirtualPadState& state) = 0;
    // Called from the backend's Pump() when a game sends rumble or LEDs to this device.
    virtual void SetOutputCallback(VirtualPadOutputFn fn) = 0;
    virtual bool Open() const = 0;
};

class VirtualPadBackend {
public:
    virtual ~VirtualPadBackend() = default;
    virtual const char* Name() const = 0;
    virtual bool Available() const = 0;
    virtual VirtualPadUnavailable WhyUnavailable() const = 0;
    virtual VirtualPadCaps Caps() const = 0;
    // Make a virtual device. Null on failure, with the reason in *error. Destroying the result removes the device.
    std::unique_ptr<VirtualPad> Create(const VirtualPadDesc& desc, VirtualPadError* error = nullptr) {
        VirtualPadError ignored = VirtualPadError::None;
        return DoCreate(desc, error ? error : &ignored);
    }
    // Deliver waiting output reports to the devices' callbacks, on this thread.
    virtual void Pump() = 0;
    // Kill switch: every device is removed at once and Create refuses until TurnOn(). Never fails.
    virtual void TurnOffAll() = 0;
    virtual void TurnOn() = 0;
    virtual bool TurnedOff() const = 0;

protected:
    virtual std::unique_ptr<VirtualPad> DoCreate(const VirtualPadDesc& desc, VirtualPadError* error) = 0;
};

// ---- Unavailable (the default) -------------------------------------------------------------------------------------
class UnavailableVirtualPadBackend final : public VirtualPadBackend {
public:
    explicit UnavailableVirtualPadBackend(VirtualPadAvailability why = VirtualPadAvailability::NotBuilt,
                                          std::string detail = {})
        : why_(why == VirtualPadAvailability::Available ? VirtualPadAvailability::NotBuilt : why),
          detail_(std::move(detail)) {}
    const char* Name() const override { return "unavailable"; }
    bool Available() const override { return false; }
    VirtualPadUnavailable WhyUnavailable() const override {
        VirtualPadUnavailable u;
        u.why = why_;
        u.message = VirtualPadReasonText(why_);
        if (!detail_.empty()) u.message += " (" + detail_ + ")";
        return u;
    }
    VirtualPadCaps Caps() const override { return {}; }
    std::unique_ptr<VirtualPad> DoCreate(const VirtualPadDesc&, VirtualPadError* error) override {
        if (error) *error = why_ == VirtualPadAvailability::TurnedOffByUser ? VirtualPadError::TurnedOff
                                                                            : VirtualPadError::Unavailable;
        return nullptr;
    }
    void Pump() override {}
    void TurnOffAll() override {}
    void TurnOn() override {}
    bool TurnedOff() const override { return why_ == VirtualPadAvailability::TurnedOffByUser; }

private:
    VirtualPadAvailability why_;
    std::string detail_;
};

// ---- Fake, in memory (tests; the app's UI before the driver exists) ------------------------------------------------
class FakeVirtualPadBackend final : public VirtualPadBackend {
public:
    struct Record {             // what a test can look at for each device ever created
        uint32_t id = 0;
        VirtualPadDesc desc;
        bool open = false;
        vpadproto::InputReport last = vpadproto::NeutralReport();
        int submits = 0, refused = 0, outputsDelivered = 0;
    };

    FakeVirtualPadBackend() : s_(std::make_shared<Shared>()) {
        s_->caps.kindsMask = (1u << 1) | (1u << 2) | (1u << 3);  // the HID kinds; XboxStyle is not offered (as 1.0)
        s_->caps.maxDevices = static_cast<int>(vpadproto::kMaxDevicesPerHandle);
        s_->caps.maxButtons = static_cast<int>(vpadproto::kMaxButtons);
        s_->caps.maxAxes = static_cast<int>(vpadproto::kMaxAxes);
        s_->caps.maxHats = static_cast<int>(vpadproto::kMaxHats);
        s_->caps.rumble = s_->caps.triggerRumble = s_->caps.lightbar = s_->caps.playerLeds = true;
    }
    ~FakeVirtualPadBackend() override { TurnOffAll(); }

    const char* Name() const override { return "fake"; }
    bool Available() const override { return s_->available; }
    VirtualPadUnavailable WhyUnavailable() const override {
        VirtualPadUnavailable u;
        u.why = s_->turnedOff ? VirtualPadAvailability::TurnedOffByUser
              : (s_->available ? VirtualPadAvailability::Available : s_->why);
        u.message = VirtualPadReasonText(u.why);
        return u;
    }
    VirtualPadCaps Caps() const override { return s_->caps; }

    std::unique_ptr<VirtualPad> DoCreate(const VirtualPadDesc& desc, VirtualPadError* error) override {
        auto fail = [&](VirtualPadError e) { if (error) *error = e; return std::unique_ptr<VirtualPad>(); };
        if (s_->turnedOff) return fail(VirtualPadError::TurnedOff);
        if (!s_->available) return fail(VirtualPadError::Unavailable);
        // The same checks the driver runs: build the wire request, then validate header and fields.
        const vpadproto::CreateDeviceRequest req = VirtualPadCreateRequest(desc, ++s_->sequence);
        vpadproto::CreateDeviceRequest copy;
        const vpadproto::Verdict v1 = vpadproto::ValidateRequest(
            vpadproto::kIoctlCreateDevice, vpadproto::kAccessRead | vpadproto::kAccessWrite, &req, sizeof req, &copy,
            sizeof copy);
        if (v1.status != vpadproto::Status::Ok) return fail(VirtualPadError::BadDesc);
        const vpadproto::Verdict v2 = vpadproto::CheckCreate(copy, s_->caps.kindsMask);
        if (v2.status != vpadproto::Status::Ok) { s_->lastRefusal = v2; return fail(VirtualPadError::BadDesc); }
        if (OpenCount() >= s_->caps.maxDevices) return fail(VirtualPadError::TooMany);
        Record rec;
        rec.id = ++s_->nextId;  // never 0, never reused
        rec.desc = desc;
        rec.open = true;
        s_->records.push_back(rec);
        if (error) *error = VirtualPadError::None;
        return std::unique_ptr<VirtualPad>(new Pad(s_, rec.id, desc));
    }

    void Pump() override {
        // Deliver in order; a callback may submit (it must not destroy the backend).
        while (!s_->queue.empty()) {
            const Pending p = s_->queue.front();
            s_->queue.pop_front();
            Record* r = FindMut(p.id);
            if (!r || !r->open) continue;
            // By index and with a copy of the callback: a callback may set callbacks or create devices, which can
            // grow these vectors.
            for (size_t i = 0; i < s_->listeners.size(); ++i) {
                if (s_->listeners[i].id != p.id || !s_->listeners[i].fn) continue;
                VirtualPadOutputFn fn = s_->listeners[i].fn;
                fn(VirtualPadOutputFromWire(p.report));
                if (Record* again = FindMut(p.id)) ++again->outputsDelivered;
            }
        }
    }
    void TurnOffAll() override {
        s_->turnedOff = true;
        for (auto& r : s_->records) r.open = false;
        s_->queue.clear();
    }
    void TurnOn() override { s_->turnedOff = false; }
    bool TurnedOff() const override { return s_->turnedOff; }

    // ---- Test hooks ----
    // A game sent an output report to device `id` (what the driver would pass up). False if no such open device.
    bool InjectOutput(uint32_t id, const vpadproto::OutputReport& report) {
        const Record* r = Find(id);
        if (!r || !r->open) return false;
        s_->queue.push_back({id, report});
        return true;
    }
    // The driver went away (uninstalled, disabled): open devices close, Create refuses with `why`.
    void SimulateDriverGone(VirtualPadAvailability why = VirtualPadAvailability::DriverNotInstalled) {
        s_->available = false;
        s_->why = why;
        for (auto& r : s_->records) r.open = false;
        s_->queue.clear();
    }
    void SetCaps(const VirtualPadCaps& c) { s_->caps = c; }
    const std::vector<Record>& Records() const { return s_->records; }
    const Record* Find(uint32_t id) const {
        for (auto& r : s_->records) if (r.id == id) return &r;
        return nullptr;
    }
    int OpenCount() const {
        int n = 0;
        for (auto& r : s_->records) n += r.open ? 1 : 0;
        return n;
    }
    vpadproto::Verdict LastRefusal() const { return s_->lastRefusal; }

private:
    struct Pending { uint32_t id; vpadproto::OutputReport report; };
    struct Listener { uint32_t id; VirtualPadOutputFn fn; };
    struct Shared {
        VirtualPadCaps caps;
        bool available = true, turnedOff = false;
        VirtualPadAvailability why = VirtualPadAvailability::DriverNotInstalled;
        uint32_t nextId = 0, sequence = 0;
        std::vector<Record> records;
        std::deque<Pending> queue;
        std::vector<Listener> listeners;
        vpadproto::Verdict lastRefusal = vpadproto::Pass();
    };
    Record* FindMut(uint32_t id) {
        for (auto& r : s_->records) if (r.id == id) return &r;
        return nullptr;
    }

    class Pad final : public VirtualPad {
    public:
        Pad(std::shared_ptr<Shared> s, uint32_t id, const VirtualPadDesc& d) : s_(std::move(s)), id_(id), desc_(d) {}
        ~Pad() override {
            for (auto& r : s_->records) if (r.id == id_) r.open = false;
            for (auto it = s_->listeners.begin(); it != s_->listeners.end();)
                it = it->id == id_ ? s_->listeners.erase(it) : it + 1;
        }
        uint32_t Id() const override { return id_; }
        const VirtualPadDesc& Desc() const override { return desc_; }
        bool Open() const override {
            for (auto& r : s_->records) if (r.id == id_) return r.open;
            return false;
        }
        VirtualPadError Submit(const VirtualPadState& state) override {
            Record* rec = nullptr;
            for (auto& r : s_->records) if (r.id == id_) rec = &r;
            if (!rec || !rec->open) return s_->turnedOff ? VirtualPadError::TurnedOff : VirtualPadError::Closed;
            vpadproto::SubmitInputRequest req;
            std::memset(&req, 0, sizeof req);
            req.header = vpadproto::MakeHeader(vpadproto::MsgType::SubmitInput, ++s_->sequence);
            req.deviceId = id_;
            req.report = VirtualPadToWire(state, desc_);
            vpadproto::SubmitInputRequest copy;
            vpadproto::Verdict v = vpadproto::ValidateRequest(vpadproto::kIoctlSubmitInput,
                                                              vpadproto::kAccessRead | vpadproto::kAccessWrite, &req,
                                                              sizeof req, &copy, sizeof copy);
            if (v.status == vpadproto::Status::Ok)
                v = vpadproto::CheckSubmit(copy, static_cast<uint32_t>(desc_.buttons),
                                           static_cast<uint32_t>(desc_.axes), static_cast<uint32_t>(desc_.hats));
            if (v.status != vpadproto::Status::Ok) {
                ++rec->refused;
                s_->lastRefusal = v;
                return VirtualPadError::BadState;
            }
            rec->last = copy.report;
            ++rec->submits;
            return VirtualPadError::None;
        }
        void SetOutputCallback(VirtualPadOutputFn fn) override {
            for (auto& l : s_->listeners) if (l.id == id_) { l.fn = std::move(fn); return; }
            s_->listeners.push_back({id_, std::move(fn)});
        }

    private:
        std::shared_ptr<Shared> s_;
        uint32_t id_;
        VirtualPadDesc desc_;
    };

    std::shared_ptr<Shared> s_;
};

// The backend OkayInput uses. There is no driver backend yet, so this is always "unavailable" with the reason; the
// environment variable OKAY_VIRTUALPAD=off reports the user's off switch instead (the same thing a future build with
// the driver does when the user turned output off).
inline std::unique_ptr<VirtualPadBackend> MakeVirtualPadBackend() {
    const char* env = std::getenv("OKAY_VIRTUALPAD");
    if (env && (std::strcmp(env, "off") == 0 || std::strcmp(env, "0") == 0))
        return std::unique_ptr<VirtualPadBackend>(
            new UnavailableVirtualPadBackend(VirtualPadAvailability::TurnedOffByUser));
#if defined(_WIN32)
    return std::unique_ptr<VirtualPadBackend>(new UnavailableVirtualPadBackend(VirtualPadAvailability::NotBuilt));
#else
    return std::unique_ptr<VirtualPadBackend>(new UnavailableVirtualPadBackend(VirtualPadAvailability::NotWindows));
#endif
}

}  // namespace okay
