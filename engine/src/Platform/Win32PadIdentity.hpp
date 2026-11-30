#pragma once
// Pure part of "who is this XInput controller?" for the own Windows backend (OkayInput stage 2, docs/engine/input_plan.md).
// No Windows headers: tested on Linux by tests/test_device_model.cpp; OwnWin32.cpp and OwnWin32Hid.cpp feed it.
//
// The problem. XInput (XInputGetState and friends) gives four numbered slots and nothing about the device: no vendor or
// product id, no name. Raw Input lists the same controllers as HID devices, and Microsoft's documentation of XInput and
// Raw Input says an XInput device's interface name carries the marker "IG_" (Win32Hid.hpp, IsXInputDevicePath). Raw
// Input gives that device's vendor and product id (GetRawInputDeviceInfo with RIDI_DEVICEINFO) and its path, but not
// which XInput slot it is. So the two lists have to be paired.
//
// How we pair them (our own rule, written for this engine):
//   1. A pairing, once made, stays while both the slot and the device are present.
//   2. When every unpaired "IG_" device has the same vendor and product id (the usual case: one pad, or several of the
//      same model), any of them is right: the slot gets that identity and the pairing is "exact".
//   3. Otherwise the slot is paired with the unpaired device whose arrival is closest in time to the slot's connection
//      (a pad plugged in shows up in both lists within about a second). That pairing is a "guess" and says so.
//   4. With no "IG_" device left the slot keeps no ids: the classifier falls back to "Xbox controller" by name.
//
// Also here: the connection (USB or Bluetooth) read from a Raw Input device path, the vendor and product ids of a
// Bluetooth path ("VID&0002045e_PID&0b13": an 8-digit vendor field whose first four digits say which body gave the id),
// and the battery answer of XInputGetBatteryInformation turned into the platform layer's power level.
//
// Written from Microsoft's documentation of XInputGetBatteryInformation (BATTERY_TYPE_* and BATTERY_LEVEL_* values),
// XInputGetCapabilities (XINPUT_CAPS_WIRELESS, XINPUT_DEVSUBTYPE_*), GetRawInputDeviceInfo (RIDI_DEVICENAME,
// RIDI_DEVICEINFO), the Bluetooth HID profile's service class id (0x1124) and HID over GATT's service id (0x1812) as
// they appear in Windows device paths. Our own design otherwise; no other project's code was read.
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace okay::platform::win32pad {

/// Matches platform::Gamepad::Bus(): 0 unknown, 1 USB, 2 Bluetooth, 3 the maker's own wireless receiver.
enum Bus : int { kBusUnknown = 0, kBusUsb = 1, kBusBluetooth = 2, kBusWireless = 3 };

inline bool ContainsNoCase(const std::string& hay, const char* needle) {
    const size_t n = std::char_traits<char>::length(needle);
    if (n == 0 || hay.size() < n) return n == 0;
    for (size_t i = 0; i + n <= hay.size(); ++i) {
        size_t k = 0;
        while (k < n && (hay[i + k] | 0x20) == (needle[k] | 0x20)) ++k;   // ASCII letters without case (the needles are letters, digits and punctuation that | 0x20 keeps apart)
        if (k == n) return true;
    }
    return false;
}
inline int Hex(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }

/// The connection a Raw Input device path shows. Bluetooth: the classic HID service id {00001124-...} or HID over GATT
/// {00001812-...}, or the Bluetooth enumerators (BTHENUM, BTHLEDevice). USB: the "VID_xxxx&PID_xxxx" form that USB HID
/// devices carry (Bluetooth uses "VID&" instead). Anything else is unknown.
inline int BusFromPath(const std::string& path) {
    if (ContainsNoCase(path, "{00001124-0000-1000-8000-00805f9b34fb}") || ContainsNoCase(path, "{00001812-0000-1000-8000-00805f9b34fb}") ||
        ContainsNoCase(path, "bthenum") || ContainsNoCase(path, "bthledevice"))
        return kBusBluetooth;
    if (ContainsNoCase(path, "usb#") || ContainsNoCase(path, "vid_")) return kBusUsb;
    return kBusUnknown;
}

/// Vendor and product id from a Bluetooth device path: "VID&" then 8 hex digits (the last four are the vendor id) and
/// "PID&" then 4 hex digits. False when the path has no such pair.
inline bool ParseBluetoothVidPid(const std::string& path, uint16_t& vid, uint16_t& pid) {
    auto field = [&](const char* tag, int digits, int keepLast, uint16_t& out) {
        for (size_t i = 0; i + 4 + (size_t)digits <= path.size(); ++i) {
            if ((path[i] | 0x20) != tag[0] || (path[i + 1] | 0x20) != tag[1] || (path[i + 2] | 0x20) != tag[2] || path[i + 3] != '&') continue;
            uint32_t v = 0;
            bool ok = true;
            for (int k = 0; k < digits; ++k) {
                const int h = Hex(path[i + 4 + (size_t)k]);
                if (h < 0) { ok = false; break; }
                if (k >= digits - keepLast) v = v * 16 + (uint32_t)h;
            }
            if (!ok) continue;
            out = (uint16_t)v;
            return true;
        }
        return false;
    };
    uint16_t v = 0, p = 0;
    if (!field("vid", 8, 4, v) || !field("pid", 4, 4, p)) return false;
    vid = v; pid = p;
    return true;
}

/// XInputGetBatteryInformation's answer as Gamepad::PowerLevel(): -1 unknown, 0 empty, 1 low, 2 medium, 3 full, 4 wired.
/// batteryType: 0 disconnected, 1 wired, 2 alkaline, 3 NiMH, 0xFF unknown. batteryLevel: 0 empty .. 3 full.
inline int PowerFromXInputBattery(unsigned batteryType, unsigned batteryLevel) {
    if (batteryType == 1) return 4;
    if (batteryType == 2 || batteryType == 3) return batteryLevel <= 3 ? (int)batteryLevel : -1;
    return -1;
}

/// The connection of an XInput pad: its matched Raw Input device's bus when known, else wireless (XINPUT_CAPS_WIRELESS:
/// the Xbox wireless receiver) or USB (a wired pad; the battery says wired).
inline int XInputBus(int matchedBus, bool capsWireless, int power) {
    if (matchedBus == kBusBluetooth) return kBusBluetooth;
    if (capsWireless) return kBusWireless;   // the receiver itself is a USB device, so its pads' paths look like USB
    if (matchedBus) return matchedBus;
    return power == 4 ? kBusUsb : kBusUnknown;
}

/// An XINPUT_DEVSUBTYPE_* value as a short kind name ("Racing wheel" ...), "" for a plain gamepad or an unknown value.
inline const char* XInputSubTypeName(unsigned subType) {
    switch (subType) {
        case 0x02: return "Racing wheel";
        case 0x03: return "Arcade stick";
        case 0x04: return "Flight stick";
        case 0x05: return "Dance pad";
        case 0x06: case 0x07: case 0x0B: return "Guitar";
        case 0x08: return "Drum kit";
        case 0x13: return "Arcade pad";
        default: return "";
    }
}

/// How sure a pairing is.
enum class Match { None, Exact, Guess };

struct XIdentity {
    uint16_t vid = 0, pid = 0;
    int bus = kBusUnknown;
    std::string name;      ///< the product string the device reports, "" when unknown
    std::string path;      ///< the Raw Input device path (a stable key for replugs into the same port)
    Match match = Match::None;
};

/// Pairs XInput slots with the "IG_" devices Raw Input lists (rules at the top of this file). Keys are any value that
/// names one Raw Input device while it is present (the backend uses the HANDLE).
class XInputIdentityMatcher {
public:
    static constexpr int kSlots = 4;
    void DeviceArrived(uint64_t key, uint16_t vid, uint16_t pid, int bus, const std::string& name, const std::string& path, uint64_t nowMs) {
        for (Dev& d : devs_) if (d.key == key) return;
        Dev d; d.key = key; d.id.vid = vid; d.id.pid = pid; d.id.bus = bus; d.id.name = name; d.id.path = path; d.arrivedMs = nowMs;
        devs_.push_back(d);
        Repair(nowMs);
    }
    void DeviceLeft(uint64_t key) {
        for (size_t i = 0; i < devs_.size(); ++i)
            if (devs_[i].key == key) {
                for (int s = 0; s < kSlots; ++s) if (slot_[s].dev == (int)i) slot_[s].dev = -1;
                for (int s = 0; s < kSlots; ++s) if (slot_[s].dev > (int)i) --slot_[s].dev;
                devs_.erase(devs_.begin() + (long)i);
                return;
            }
    }
    void SlotConnected(int slot, uint64_t nowMs) {
        if (slot < 0 || slot >= kSlots) return;
        slot_[slot].on = true; slot_[slot].sinceMs = nowMs; slot_[slot].dev = -1; slot_[slot].match = Match::None;
        Repair(nowMs);
    }
    void SlotDisconnected(int slot) {
        if (slot < 0 || slot >= kSlots) return;
        slot_[slot] = Slot();
    }
    /// The identity paired with `slot` (empty, Match::None, when it has none).
    XIdentity Identity(int slot) const {
        XIdentity out;
        if (slot < 0 || slot >= kSlots || !slot_[slot].on || slot_[slot].dev < 0) return out;
        out = devs_[(size_t)slot_[slot].dev].id;
        out.match = slot_[slot].match;
        return out;
    }
    int DeviceCount() const { return (int)devs_.size(); }

private:
    struct Dev { uint64_t key = 0; XIdentity id; uint64_t arrivedMs = 0; };
    struct Slot { bool on = false; uint64_t sinceMs = 0; int dev = -1; Match match = Match::None; };
    bool Claimed(int d) const { for (int s = 0; s < kSlots; ++s) if (slot_[s].on && slot_[s].dev == d) return true; return false; }
    static uint64_t Gap(uint64_t a, uint64_t b) { return a > b ? a - b : b - a; }
    void Repair(uint64_t) {
        // Unpaired slots in the order they connected, so the first pad plugged in picks first.
        for (;;) {
            int pick = -1;
            for (int s = 0; s < kSlots; ++s)
                if (slot_[s].on && slot_[s].dev < 0 && (pick < 0 || slot_[s].sinceMs < slot_[pick].sinceMs)) pick = s;
            if (pick < 0) return;
            std::vector<int> free;
            for (int d = 0; d < (int)devs_.size(); ++d) if (!Claimed(d)) free.push_back(d);
            if (free.empty()) return;   // keeps waiting for its device (DeviceArrived calls Repair again)
            bool same = true;
            for (int d : free) if (devs_[(size_t)d].id.vid != devs_[(size_t)free[0]].id.vid || devs_[(size_t)d].id.pid != devs_[(size_t)free[0]].id.pid) same = false;
            int best = free[0];
            for (int d : free) if (Gap(devs_[(size_t)d].arrivedMs, slot_[pick].sinceMs) < Gap(devs_[(size_t)best].arrivedMs, slot_[pick].sinceMs)) best = d;
            slot_[pick].dev = best;
            slot_[pick].match = same ? Match::Exact : Match::Guess;
        }
    }
    std::vector<Dev> devs_;
    Slot slot_[kSlots];
};

} // namespace okay::platform::win32pad
