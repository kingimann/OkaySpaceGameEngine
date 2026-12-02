// OkayInput Driver seam (docs/engine/okayinput_driver.md): the protocol message layouts and every validation rule the
// future driver must apply (okayinput/include/okay/Input/VirtualPadProtocol.hpp), and the VirtualPad backends that exist
// today: the unavailable default and the in-memory fake (okayinput/include/okay/Input/VirtualPad.hpp). No driver exists;
// nothing here talks to Windows. Header-only, so this test does not link the engine.
#include "test_framework.hpp"
#include "okay/Input/VirtualPad.hpp"

#include <cstdlib>
#include <cstring>
#include <random>
#include <set>
#include <string>
#include <vector>

using namespace okay;
namespace vp = okay::vpadproto;

namespace {

template <class T> std::vector<uint8_t> Bytes(const T& v) {
    std::vector<uint8_t> b(sizeof v);
    std::memcpy(b.data(), &v, sizeof v);
    return b;
}

vp::Status Check(uint32_t ioctl, const std::vector<uint8_t>& b, uint32_t access = vp::kAccessRead | vp::kAccessWrite) {
    uint8_t out[vp::kMaxMessageBytes];
    return vp::ValidateRequest(ioctl, access, b.empty() ? nullptr : b.data(), b.size(), out, sizeof out).status;
}

vp::CreateDeviceRequest GoodCreate() {
    vp::CreateDeviceRequest r;
    std::memset(&r, 0, sizeof r);
    r.header = vp::MakeHeader(vp::MsgType::CreateDevice, 7);
    r.kind = static_cast<uint32_t>(vp::Kind::HidGamepad);
    r.buttonCount = 16;
    r.axisCount = 6;
    r.hatCount = 1;
    r.outputFields = vp::kOutLowMotor | vp::kOutHighMotor;
    return r;
}

vp::SubmitInputRequest GoodSubmit() {
    vp::SubmitInputRequest r;
    std::memset(&r, 0, sizeof r);
    r.header = vp::MakeHeader(vp::MsgType::SubmitInput, 8);
    r.deviceId = 3;
    r.report = vp::NeutralReport();
    return r;
}

const uint32_t kHidKinds = vp::KindBit(vp::Kind::HidGamepad) | vp::KindBit(vp::Kind::HidJoystick) |
                           vp::KindBit(vp::Kind::HidWheel);

void SetEnv(const char* name, const char* value) {
#if defined(_WIN32)
    _putenv_s(name, value ? value : "");
#else
    if (value) setenv(name, value, 1); else unsetenv(name);
#endif
}

}  // namespace

int main() {
    RUN_SUITE("okayinput_driver");

    // ---- 1. Layouts: sizes and offsets (also static_asserts in the header; repeated so a count shows here) ----
    CHECK(sizeof(vp::MsgHeader) == 24);
    CHECK(sizeof(vp::ReplyHeader) == 32);
    CHECK(sizeof(vp::GetVersionReply) == 40);
    CHECK(sizeof(vp::GetCapsReply) == 64);
    CHECK(sizeof(vp::CreateDeviceRequest) == 40);
    CHECK(sizeof(vp::SubmitInputRequest) == 56);
    CHECK(sizeof(vp::ReadOutputReply) == 56);
    CHECK(sizeof(vp::InputReport) == 24);
    CHECK(sizeof(vp::OutputReport) == 16);
    for (uint32_t t = 1; t <= vp::kMsgTypeCount; ++t) {
        CHECK(vp::RequestSize(t) >= sizeof(vp::MsgHeader));
        CHECK(vp::RequestSize(t) <= vp::kMaxMessageBytes);
        CHECK(vp::ReplySize(t) >= sizeof(vp::ReplyHeader));
        CHECK(vp::ReplySize(t) <= vp::kMaxMessageBytes);
        CHECK(vp::RequestSize(t) % 8 == 0 && vp::ReplySize(t) % 8 == 0);  // no tail padding differences
    }
    CHECK(vp::RequestSize(0) == 0 && vp::RequestSize(7) == 0 && vp::ReplySize(99) == 0);
    // the magic is the bytes O K I D in memory order
    {
        vp::MsgHeader h = vp::MakeHeader(vp::MsgType::GetVersion, 1);
        const auto b = Bytes(h);
        CHECK(b[0] == 'O' && b[1] == 'K' && b[2] == 'I' && b[3] == 'D');
        CHECK(h.size == 24 && h.versionMajor == 1 && h.versionMinor == vp::kVersionMinor && h.flags == 0);
    }

    // ---- 2. IOCTL codes: the WDK bit layout, vendor ranges, buffered, unique, round trip ----
    {
        std::set<uint32_t> seen;
        for (uint32_t t = 1; t <= vp::kMsgTypeCount; ++t) {
            const uint32_t code = vp::IoctlFor(static_cast<vp::MsgType>(t));
            seen.insert(code);
            CHECK((code >> 16) == vp::kDeviceType);
            CHECK((code >> 16) >= 0x8000);                    // vendor device type
            CHECK(((code >> 2) & 0xFFF) >= 0x800);            // vendor function
            CHECK((code & 3) == vp::kMethodBuffered);         // METHOD_BUFFERED only
            CHECK(((code >> 14) & 3) == vp::AccessFor(static_cast<vp::MsgType>(t)));
            CHECK(vp::TypeForIoctl(code) == t);
        }
        CHECK(seen.size() == vp::kMsgTypeCount);
        CHECK(vp::TypeForIoctl(0) == 0 && vp::TypeForIoctl(0x00220000u) == 0);
        CHECK(vp::TypeForIoctl(vp::kIoctlCreateDevice ^ 3u) == 0);    // same function, another method: not ours
        CHECK(vp::kIoctlGetVersion == ((0x8A51u << 16) | (1u << 14) | (0x901u << 2)));  // worked out by hand
        CHECK(vp::kIoctlSubmitInput == ((0x8A51u << 16) | (3u << 14) | (0x905u << 2)));
    }

    // ---- 3. Request validation: a good message of each type passes ----
    {
        for (uint32_t t = 1; t <= vp::kMsgTypeCount; ++t) {
            std::vector<uint8_t> b(vp::RequestSize(t), 0);
            vp::MsgHeader h = vp::MakeHeader(static_cast<vp::MsgType>(t), 42);
            std::memcpy(b.data(), &h, sizeof h);
            CHECK(Check(vp::IoctlFor(static_cast<vp::MsgType>(t)), b) == vp::Status::Ok);
        }
        uint8_t out[64];
        const auto c = GoodCreate();
        const vp::Verdict v = vp::ValidateRequest(vp::kIoctlCreateDevice, 3, &c, sizeof c, out, sizeof out);
        CHECK(v.status == vp::Status::Ok && v.detail == 0);
        CHECK(std::memcmp(out, &c, sizeof c) == 0);  // the private copy is exact
    }

    // ---- 4. Malformed requests are refused with the right status and field ----
    {
        const auto good = Bytes(GoodCreate());
        auto mutate = [&](size_t off, uint8_t v) { auto b = good; b[off] = v; return b; };
        CHECK(Check(vp::kIoctlCreateDevice, mutate(0, 'X')) == vp::Status::BadMagic);
        CHECK(Check(vp::kIoctlCreateDevice, mutate(4, 2)) == vp::Status::VersionMismatch);   // major 2
        CHECK(Check(vp::kIoctlCreateDevice, mutate(6, 9)) == vp::Status::Ok);                // another minor is fine
        CHECK(Check(vp::kIoctlCreateDevice, mutate(8, 5)) == vp::Status::UnknownType);       // type != IOCTL
        CHECK(Check(vp::kIoctlCreateDevice, mutate(12, 41)) == vp::Status::BadSize);         // size field lies
        CHECK(Check(vp::kIoctlCreateDevice, mutate(20, 1)) == vp::Status::ReservedNotZero);  // flags
        CHECK(Check(vp::kIoctlCreateDevice, mutate(23, 0x80)) == vp::Status::ReservedNotZero);
        // buffer length disagrees with the size field
        auto shorter = good; shorter.pop_back();
        CHECK(Check(vp::kIoctlCreateDevice, shorter) == vp::Status::BadSize);
        auto longer = good; longer.push_back(0);
        CHECK(Check(vp::kIoctlCreateDevice, longer) == vp::Status::BadSize);
        CHECK(Check(vp::kIoctlCreateDevice, std::vector<uint8_t>(23, 0)) == vp::Status::BadSize);  // shorter than a header
        CHECK(Check(vp::kIoctlCreateDevice, std::vector<uint8_t>(vp::kMaxMessageBytes + 1, 0)) == vp::Status::BadSize);
        CHECK(Check(vp::kIoctlCreateDevice, {}) == vp::Status::BadSize);                      // no buffer at all
        CHECK(Check(0x12345678u, good) == vp::Status::UnknownType);                          // not our IOCTL
        // access: a read-only handle may query but not create
        CHECK(Check(vp::kIoctlCreateDevice, good, vp::kAccessRead) == vp::Status::AccessDenied);
        CHECK(Check(vp::kIoctlCreateDevice, good, 0) == vp::Status::AccessDenied);
        std::vector<uint8_t> ver(24); vp::MsgHeader h = vp::MakeHeader(vp::MsgType::GetVersion, 1);
        std::memcpy(ver.data(), &h, 24);
        CHECK(Check(vp::kIoctlGetVersion, ver, vp::kAccessRead) == vp::Status::Ok);
        CHECK(Check(vp::kIoctlGetVersion, ver, 0) == vp::Status::AccessDenied);
        // the detail names the failing field's offset
        uint8_t out[64];
        auto badSize = mutate(12, 41);
        CHECK(vp::ValidateRequest(vp::kIoctlCreateDevice, 3, badSize.data(), badSize.size(), out, sizeof out).detail == 12);
        // no room for the private copy
        CHECK(vp::ValidateRequest(vp::kIoctlCreateDevice, 3, good.data(), good.size(), out, 39).status == vp::Status::Internal);
        // an unaligned buffer is read byte by byte
        std::vector<uint8_t> shifted(good.size() + 1);
        std::memcpy(shifted.data() + 1, good.data(), good.size());
        CHECK(vp::ValidateRequest(vp::kIoctlCreateDevice, 3, shifted.data() + 1, good.size(), out, sizeof out).status ==
              vp::Status::Ok);
    }

    // ---- 5. CreateDevice fields ----
    {
        auto with = [](auto f) { auto r = GoodCreate(); f(r); return vp::CheckCreate(r, kHidKinds); };
        CHECK(with([](vp::CreateDeviceRequest&) {}).status == vp::Status::Ok);
        CHECK(with([](vp::CreateDeviceRequest& r) { r.kind = 0; }).status == vp::Status::BadKind);
        CHECK(with([](vp::CreateDeviceRequest& r) { r.kind = 5; }).status == vp::Status::BadKind);
        CHECK(with([](vp::CreateDeviceRequest& r) { r.kind = 0xFFFFFFFFu; }).status == vp::Status::BadKind);
        CHECK(with([](vp::CreateDeviceRequest& r) { r.kind = 4; }).status == vp::Status::KindNotSupported);  // XUSB in 1.0
        CHECK(vp::CheckCreate(GoodCreate(), kHidKinds | vp::KindBit(vp::Kind::XusbGamepad)).status == vp::Status::Ok);
        CHECK(with([](vp::CreateDeviceRequest& r) { r.kind = 2; }).status == vp::Status::Ok);
        CHECK(with([](vp::CreateDeviceRequest& r) { r.buttonCount = 32; }).status == vp::Status::Ok);
        CHECK(with([](vp::CreateDeviceRequest& r) { r.buttonCount = 33; }).status == vp::Status::BadCount);
        CHECK(with([](vp::CreateDeviceRequest& r) { r.axisCount = 9; }).status == vp::Status::BadCount);
        CHECK(with([](vp::CreateDeviceRequest& r) { r.hatCount = 5; }).status == vp::Status::BadCount);
        CHECK(with([](vp::CreateDeviceRequest& r) { r.kind = 3; r.axisCount = 0; }).status == vp::Status::BadCount);
        CHECK(with([](vp::CreateDeviceRequest& r) { r.kind = 3; r.axisCount = 1; }).status == vp::Status::Ok);
        CHECK(with([](vp::CreateDeviceRequest& r) { r.buttonCount = 0; r.axisCount = 0; r.hatCount = 0; }).status ==
              vp::Status::BadCount);
        CHECK(with([](vp::CreateDeviceRequest& r) { r.playerHint = 8; }).status == vp::Status::Ok);
        CHECK(with([](vp::CreateDeviceRequest& r) { r.playerHint = 9; }).status == vp::Status::BadValue);
        CHECK(with([](vp::CreateDeviceRequest& r) { r.outputFields = vp::kOutAll; }).status == vp::Status::Ok);
        CHECK(with([](vp::CreateDeviceRequest& r) { r.outputFields = 0x40; }).status == vp::Status::ReservedNotZero);
        CHECK(with([](vp::CreateDeviceRequest& r) { r.reserved = 1; }).status == vp::Status::ReservedNotZero);
        CHECK(with([](vp::CreateDeviceRequest& r) { r.axisCount = 9; }).detail == offsetof(vp::CreateDeviceRequest, axisCount));
    }

    // ---- 6. Destroy, ReadOutput and SubmitInput fields ----
    {
        vp::DestroyDeviceRequest d; std::memset(&d, 0, sizeof d);
        CHECK(vp::CheckDestroy(d).status == vp::Status::NoSuchDevice);
        d.deviceId = 1;
        CHECK(vp::CheckDestroy(d).status == vp::Status::Ok);
        d.reserved = 2;
        CHECK(vp::CheckDestroy(d).status == vp::Status::ReservedNotZero);
        vp::ReadOutputRequest ro; std::memset(&ro, 0, sizeof ro);
        CHECK(vp::CheckReadOutput(ro).status == vp::Status::Ok);  // 0 = any device of this handle
        ro.reserved = 1;
        CHECK(vp::CheckReadOutput(ro).status == vp::Status::ReservedNotZero);

        auto sub = [](auto f, uint32_t b = 16, uint32_t a = 6, uint32_t h = 1) {
            auto r = GoodSubmit(); f(r); return vp::CheckSubmit(r, b, a, h);
        };
        CHECK(sub([](vp::SubmitInputRequest&) {}).status == vp::Status::Ok);
        CHECK(sub([](vp::SubmitInputRequest& r) { r.deviceId = 0; }).status == vp::Status::NoSuchDevice);
        CHECK(sub([](vp::SubmitInputRequest& r) { r.reserved = 1; }).status == vp::Status::ReservedNotZero);
        CHECK(sub([](vp::SubmitInputRequest& r) { r.report.buttons = 0xFFFF; }).status == vp::Status::Ok);
        CHECK(sub([](vp::SubmitInputRequest& r) { r.report.buttons = 0x10000; }).status == vp::Status::BadValue);
        CHECK(sub([](vp::SubmitInputRequest& r) { r.report.buttons = 0xFFFFFFFFu; }, 32).status == vp::Status::Ok);
        CHECK(sub([](vp::SubmitInputRequest& r) { r.report.buttons = 1; }, 0, 6, 1).status == vp::Status::BadValue);
        CHECK(sub([](vp::SubmitInputRequest& r) { r.report.axes[5] = -32768; }).status == vp::Status::Ok);
        CHECK(sub([](vp::SubmitInputRequest& r) { r.report.axes[6] = 1; }).status == vp::Status::BadValue);
        CHECK(sub([](vp::SubmitInputRequest& r) { r.report.hats[0] = 7; }).status == vp::Status::Ok);
        CHECK(sub([](vp::SubmitInputRequest& r) { r.report.hats[0] = 9; }).status == vp::Status::BadValue);
        CHECK(sub([](vp::SubmitInputRequest& r) { r.report.hats[1] = 0; }).status == vp::Status::BadValue);
        CHECK(sub([](vp::SubmitInputRequest& r) { r.report.hats[3] = 2; }, 16, 6, 4).status == vp::Status::Ok);
        const vp::Verdict v = sub([](vp::SubmitInputRequest& r) { r.report.axes[7] = 5; });
        CHECK(v.detail == offsetof(vp::SubmitInputRequest, report) + offsetof(vp::InputReport, axes) + 14);
    }

    // ---- 7. Reply validation (user mode does not trust the driver either) ----
    {
        vp::GetVersionReply r; std::memset(&r, 0, sizeof r);
        r.reply = vp::MakeReply(vp::MsgType::GetVersion, 5, vp::Status::Ok);
        r.driverMajor = 1;
        CHECK(vp::ValidateReply(1, 5, &r, sizeof r).status == vp::Status::Ok);
        CHECK(vp::ValidateReply(1, 6, &r, sizeof r).status == vp::Status::BadValue);      // wrong sequence
        CHECK(vp::ValidateReply(2, 5, &r, sizeof r).status == vp::Status::BadSize);       // a caps reply is 64 bytes
        CHECK(vp::ValidateReply(1, 5, &r, sizeof r - 1).status == vp::Status::BadSize);
        CHECK(vp::ValidateReply(0, 5, &r, sizeof r).status == vp::Status::UnknownType);
        CHECK(vp::ValidateReply(1, 5, nullptr, sizeof r).status == vp::Status::BadSize);
        auto b = Bytes(r);
        b[24] = 99;  // status out of range
        CHECK(vp::ValidateReply(1, 5, b.data(), b.size()).status == vp::Status::BadValue);
        b = Bytes(r); b[4] = 2;
        CHECK(vp::ValidateReply(1, 5, b.data(), b.size()).status == vp::Status::VersionMismatch);
        b = Bytes(r); b[1] = 0;
        CHECK(vp::ValidateReply(1, 5, b.data(), b.size()).status == vp::Status::BadMagic);
        vp::ReplyHeader rh = vp::MakeReply(vp::MsgType::SubmitInput, 9, vp::Status::BadValue, 36);
        CHECK(rh.header.size == 32 && rh.status == 11 && rh.detail == 36);
    }

    // ---- 8. Fuzz: random and mutated buffers never pass unless they are exactly a valid message ----
    {
        std::mt19937 rng(20261129u);
        int passedRandom = 0, mutatedPass = 0, mutatedFail = 0, insanePass = 0, badStatus = 0;
        uint8_t out[vp::kMaxMessageBytes];
        for (int i = 0; i < 100000; ++i) {
            const uint32_t t = 1 + rng() % vp::kMsgTypeCount;
            const uint32_t ioctl = (rng() % 8 == 0) ? static_cast<uint32_t>(rng()) : vp::IoctlFor(static_cast<vp::MsgType>(t));
            std::vector<uint8_t> b(rng() % (vp::kMaxMessageBytes + 40));
            for (auto& c : b) c = static_cast<uint8_t>(rng());
            const vp::Verdict v = vp::ValidateRequest(ioctl, rng() % 4, b.empty() ? nullptr : b.data(), b.size(), out, sizeof out);
            if (v.status == vp::Status::Ok) ++passedRandom;
        }
        CHECK(passedRandom == 0);  // random bytes would need the magic, version, type, size and zero flags to line up
        const std::vector<std::vector<uint8_t>> seeds = {Bytes(GoodCreate()), Bytes(GoodSubmit())};
        for (int i = 0; i < 100000; ++i) {
            const size_t which = rng() % seeds.size();
            auto b = seeds[which];
            const int flips = 1 + rng() % 3;
            for (int f = 0; f < flips; ++f) b[rng() % b.size()] ^= static_cast<uint8_t>(1u << (rng() % 8));
            const uint32_t ioctl = which == 0 ? vp::kIoctlCreateDevice : vp::kIoctlSubmitInput;
            vp::Verdict v = vp::ValidateRequest(ioctl, 3, b.data(), b.size(), out, sizeof out);
            if (v.status == vp::Status::Ok) {
                // past the header check, the field check decides; a pass must leave a sane request
                if (which == 0) {
                    vp::CreateDeviceRequest c; std::memcpy(&c, out, sizeof c);
                    v = vp::CheckCreate(c, kHidKinds);
                    if (v.status == vp::Status::Ok &&
                        !(c.buttonCount <= 32 && c.axisCount <= 8 && c.hatCount <= 4 && c.reserved == 0 &&
                          (c.outputFields & ~vp::kOutAll) == 0 && c.kind >= 1 && c.kind <= 3))
                        ++insanePass;
                } else {
                    vp::SubmitInputRequest s; std::memcpy(&s, out, sizeof s);
                    v = vp::CheckSubmit(s, 16, 6, 1);
                    if (v.status == vp::Status::Ok &&
                        !(s.deviceId != 0 && (s.report.buttons >> 16) == 0 && s.report.axes[6] == 0 &&
                          s.report.axes[7] == 0 && s.report.hats[0] <= 8 && s.report.hats[1] == 8))
                        ++insanePass;
                }
            }
            if (v.status == vp::Status::Ok) ++mutatedPass; else ++mutatedFail;
            if (static_cast<uint32_t>(v.status) >= vp::kStatusCount) ++badStatus;
        }
        CHECK(insanePass == 0);  // nothing out of range ever gets through both checks
        CHECK(badStatus == 0);
        CHECK(mutatedFail > 0 && mutatedPass > 0);  // both outcomes happen (axis/button flips inside range still pass)
    }

    // ---- 9. Labels, access string, status words ----
    {
        for (const char* s : {vp::kHardwareIdGamepad, vp::kHardwareIdJoystick, vp::kHardwareIdWheel, vp::kRootHardwareId,
                              vp::kProductNameGamepad, vp::kProductNameJoystick, vp::kProductNameWheel})
            CHECK(std::string(s).find("Virtual") != std::string::npos);
        for (const char* s : {vp::kProductNameGamepad, vp::kProductNameJoystick, vp::kProductNameWheel})
            CHECK(std::string(s).find("(virtual device)") != std::string::npos);
        const std::string sddl = vp::kControlDeviceSddl;
        CHECK(sddl.rfind("D:P", 0) == 0);                   // protected: nothing inherited
        CHECK(sddl.find(";;;IU)") != std::string::npos);    // interactive users
        CHECK(sddl.find(";;;WD)") == std::string::npos);    // never Everyone
        CHECK(sddl.find(";;;AN)") == std::string::npos);    // never anonymous
        CHECK(sddl.find(";;;NU)") == std::string::npos);    // never network logons
        CHECK(sddl.find("(A;;GA;;;IU)") == std::string::npos);  // users get read and write, not full control
        std::set<std::string> words;
        for (uint32_t s = 0; s < vp::kStatusCount; ++s) {
            const std::string w = vp::StatusText(static_cast<vp::Status>(s));
            CHECK(!w.empty() && w != "unknown status");
            words.insert(w);
        }
        CHECK(words.size() == vp::kStatusCount);
        CHECK(std::string(vp::StatusText(static_cast<vp::Status>(500))) == "unknown status");
    }

    // ---- 10. Conversions ----
    {
        CHECK(VirtualPadAxisToWire(0.0f) == 0);
        CHECK(VirtualPadAxisToWire(1.0f) == 32767 && VirtualPadAxisToWire(5.0f) == 32767);
        CHECK(VirtualPadAxisToWire(-1.0f) == -32767 && VirtualPadAxisToWire(-9.0f) == -32767);
        CHECK(VirtualPadAxisToWire(std::nanf("")) == 0);
        CHECK(VirtualPadAxisToWire(0.5f) == 16384);  // 16383.5 rounds away from zero
        CHECK_NEAR(VirtualPadAxisFromWire(VirtualPadAxisToWire(0.25f)), 0.25f, 1e-4);
        CHECK(VirtualPadAxisFromWire(-32768) == -1.0f && VirtualPadAxisFromWire(32767) == 1.0f);
        vp::OutputReport o{};
        o.lowMotor = 65535; o.highMotor = 32768; o.lightbar[0] = 255; o.playerLeds = 0xFF; o.valid = 0xFFFFFFFFu;
        const VirtualPadOutput out = VirtualPadOutputFromWire(o);
        CHECK_NEAR(out.lowMotor, 1.0, 1e-6);
        CHECK_NEAR(out.highMotor, 0.5, 1e-4);
        CHECK(out.lightbar[0] == 255 && out.playerLeds == 0x1F && out.valid == vp::kOutAll);
        VirtualPadDesc d; d.axes = 2; d.hats = 0;
        VirtualPadState s; s.axes[0] = 1; s.axes[4] = 1; s.hats[0] = 3;
        const vp::InputReport r = VirtualPadToWire(s, d);
        CHECK(r.axes[0] == 32767 && r.axes[4] == 0 && r.hats[0] == vp::kHatCentred);  // unused slots forced neutral
        VirtualPadDesc wheel; wheel.kind = VirtualPadKind::Wheel; wheel.buttons = 2000;
        const vp::CreateDeviceRequest cr = VirtualPadCreateRequest(wheel, 1);
        CHECK(cr.buttonCount > 32);  // out of range stays out of range (refused, not silently cut down)
        CHECK(vp::CheckCreate(cr, kHidKinds).status == vp::Status::BadCount);
        s.SetButton(31, true); s.SetButton(40, true); s.SetButton(-1, true);
        CHECK(s.buttons == 0x80000000u);
        s.SetButton(31, false);
        CHECK(s.buttons == 0);
    }

    // ---- 11. The unavailable backend (the default) ----
    {
        UnavailableVirtualPadBackend b;
        CHECK(!b.Available());
        CHECK(b.WhyUnavailable().why == VirtualPadAvailability::NotBuilt);
        CHECK(b.WhyUnavailable().message.find("Everything else") != std::string::npos);
        CHECK(b.WhyUnavailable().message.find("signed by Microsoft") != std::string::npos);
        VirtualPadError e = VirtualPadError::None;
        CHECK(b.Create(VirtualPadDesc{}, &e) == nullptr && e == VirtualPadError::Unavailable);
        CHECK(b.Caps().maxDevices == 0 && !b.Caps().Offers(VirtualPadKind::Gamepad));
        b.Pump(); b.TurnOffAll();  // harmless
        UnavailableVirtualPadBackend a(VirtualPadAvailability::Available);  // cannot claim to be available
        CHECK(!a.Available() && a.WhyUnavailable().why == VirtualPadAvailability::NotBuilt);
        UnavailableVirtualPadBackend off(VirtualPadAvailability::TurnedOffByUser);
        CHECK(off.Create(VirtualPadDesc{}, &e) == nullptr && e == VirtualPadError::TurnedOff && off.TurnedOff());
        UnavailableVirtualPadBackend withDetail(VirtualPadAvailability::DriverTooOld, "driver 2.0, app 1.0");
        CHECK(withDetail.WhyUnavailable().message.find("(driver 2.0, app 1.0)") != std::string::npos);
        for (int i = 0; i <= static_cast<int>(VirtualPadAvailability::AccessDenied); ++i)
            CHECK(std::strlen(VirtualPadReasonText(static_cast<VirtualPadAvailability>(i))) > 20);

        SetEnv("OKAY_VIRTUALPAD", nullptr);
        auto def = MakeVirtualPadBackend();
        CHECK(def && !def->Available());
#if defined(_WIN32)
        CHECK(def->WhyUnavailable().why == VirtualPadAvailability::NotBuilt);
#else
        CHECK(def->WhyUnavailable().why == VirtualPadAvailability::NotWindows);
#endif
        SetEnv("OKAY_VIRTUALPAD", "off");
        CHECK(MakeVirtualPadBackend()->WhyUnavailable().why == VirtualPadAvailability::TurnedOffByUser);
        SetEnv("OKAY_VIRTUALPAD", nullptr);
    }

    // ---- 12. The fake backend: create, submit, output, limits, kill switch, driver gone ----
    {
        FakeVirtualPadBackend fake;
        CHECK(fake.Available() && fake.Caps().Offers(VirtualPadKind::Gamepad) && !fake.Caps().Offers(VirtualPadKind::XboxStyle));
        VirtualPadError e = VirtualPadError::Closed;
        auto pad = fake.Create(VirtualPadDesc{}, &e);
        CHECK(pad != nullptr && e == VirtualPadError::None && pad->Open() && pad->Id() != 0);
        VirtualPadState s;
        s.SetButton(0, true); s.SetButton(15, true);
        s.axes[0] = -0.5f; s.axes[5] = 1.0f; s.hats[0] = 2;
        CHECK(pad->Submit(s) == VirtualPadError::None);
        const auto* rec = fake.Find(pad->Id());
        CHECK(rec && rec->submits == 1 && rec->last.buttons == 0x8001u && rec->last.axes[0] == -16384 &&
              rec->last.axes[5] == 32767 && rec->last.hats[0] == 2);
        // a button above the device's 16 is refused by the protocol check, and the last good report stays
        VirtualPadState bad = s; bad.SetButton(20, true);
        CHECK(pad->Submit(bad) == VirtualPadError::BadState);
        CHECK(fake.Find(pad->Id())->refused == 1 && fake.Find(pad->Id())->last.buttons == 0x8001u);
        CHECK(fake.LastRefusal().status == vp::Status::BadValue);
        VirtualPadState badHat = s; badHat.hats[0] = 12;
        CHECK(pad->Submit(badHat) == VirtualPadError::BadState);

        // output: rumble from a "game" reaches the callback on Pump, converted
        int calls = 0; VirtualPadOutput got;
        pad->SetOutputCallback([&](const VirtualPadOutput& o) { ++calls; got = o; });
        vp::OutputReport o{}; o.lowMotor = 65535; o.valid = vp::kOutLowMotor;
        CHECK(fake.InjectOutput(pad->Id(), o));
        CHECK(calls == 0);  // nothing until Pump
        fake.Pump();
        CHECK(calls == 1 && got.lowMotor > 0.99f && got.valid == vp::kOutLowMotor);
        CHECK(!fake.InjectOutput(9999, o));
        // replacing the callback: only the new one runs
        int calls2 = 0;
        pad->SetOutputCallback([&](const VirtualPadOutput&) { ++calls2; });
        fake.InjectOutput(pad->Id(), o); fake.Pump();
        CHECK(calls == 1 && calls2 == 1);

        // Xbox-style is not offered (protocol 1.0); the reason is KindNotSupported
        VirtualPadDesc xbox; xbox.kind = VirtualPadKind::XboxStyle;
        CHECK(fake.Create(xbox, &e) == nullptr && e == VirtualPadError::BadDesc);
        CHECK(fake.LastRefusal().status == vp::Status::KindNotSupported);
        VirtualPadDesc tooWide; tooWide.axes = 9;
        CHECK(fake.Create(tooWide, &e) == nullptr && e == VirtualPadError::BadDesc);

        // limits: 8 per handle; ids never reused
        std::vector<std::unique_ptr<VirtualPad>> pads;
        std::set<uint32_t> ids = {pad->Id()};
        for (int i = 0; i < 7; ++i) { pads.push_back(fake.Create(VirtualPadDesc{}, &e)); ids.insert(pads.back()->Id()); }
        CHECK(fake.OpenCount() == 8 && ids.size() == 8);
        CHECK(fake.Create(VirtualPadDesc{}, &e) == nullptr && e == VirtualPadError::TooMany);
        const uint32_t freed = pads.back()->Id();
        pads.pop_back();  // destroying the object removes the device
        CHECK(fake.OpenCount() == 7 && !fake.Find(freed)->open);
        auto again = fake.Create(VirtualPadDesc{}, &e);
        CHECK(again && again->Id() != freed && ids.count(again->Id()) == 0);
        CHECK(!fake.InjectOutput(freed, o));

        // kill switch: everything gone at once, nothing new until turned back on
        fake.InjectOutput(pad->Id(), o);
        fake.TurnOffAll();
        CHECK(fake.TurnedOff() && fake.OpenCount() == 0 && !pad->Open());
        fake.Pump();
        CHECK(calls2 == 1);  // queued output was dropped with the devices
        CHECK(pad->Submit(s) == VirtualPadError::TurnedOff);
        CHECK(fake.Create(VirtualPadDesc{}, &e) == nullptr && e == VirtualPadError::TurnedOff);
        CHECK(fake.WhyUnavailable().why == VirtualPadAvailability::TurnedOffByUser);
        fake.TurnOn();
        auto fresh = fake.Create(VirtualPadDesc{}, &e);
        CHECK(fresh && fresh->Open());
        CHECK(pad->Submit(s) == VirtualPadError::Closed);  // an old device stays closed after TurnOn

        // the driver goes away (uninstalled): devices close, the reason says so
        fake.SimulateDriverGone();
        CHECK(!fake.Available() && !fresh->Open() && fresh->Submit(s) == VirtualPadError::Closed);
        CHECK(fake.Create(VirtualPadDesc{}, &e) == nullptr && e == VirtualPadError::Unavailable);
        CHECK(fake.WhyUnavailable().why == VirtualPadAvailability::DriverNotInstalled);
    }

    // ---- 13. A device outliving its backend is safe (it just reports closed) ----
    {
        std::unique_ptr<VirtualPad> orphan;
        {
            FakeVirtualPadBackend fake;
            orphan = fake.Create(VirtualPadDesc{});
            CHECK(orphan && orphan->Open());
        }
        CHECK(!orphan->Open() && orphan->Submit(VirtualPadState{}) != VirtualPadError::None);
    }

    // ---- 14. A callback that creates a device or sets callbacks during Pump does not break delivery ----
    {
        FakeVirtualPadBackend fake;
        auto a = fake.Create(VirtualPadDesc{});
        std::vector<std::unique_ptr<VirtualPad>> made;
        int n = 0;
        a->SetOutputCallback([&](const VirtualPadOutput&) {
            ++n;
            made.push_back(fake.Create(VirtualPadDesc{}));
            made.back()->SetOutputCallback([](const VirtualPadOutput&) {});
        });
        vp::OutputReport o{}; o.valid = vp::kOutHighMotor;
        for (int i = 0; i < 5; ++i) fake.InjectOutput(a->Id(), o);
        fake.Pump();
        CHECK(n == 5 && made.size() == 5 && fake.OpenCount() == 6);
        CHECK(fake.Find(a->Id())->outputsDelivered == 5);
    }

    TEST_MAIN_RESULT();
}
