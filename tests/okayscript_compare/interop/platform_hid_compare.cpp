// USB HID report descriptors and input reports (engine/src/Platform/HidParser.hpp: okay::platform::hid) against the
// OkayScript port (okayscript/engine/platform/hid.okay through hid_c.okay, compiled with `okayscript build --emit obj`
// and linked here). Descriptors built item by item from the HID 1.11 short item format (usage pages, usages and usage
// ranges, logical ranges of every width and sign, report sizes, counts and ids, Input, Output and Feature items with
// any flags, collections, push and pop past their limits, long items) and then damaged (cut, bytes changed, added or
// removed), plus pure noise; for each, the parsed fields, the report sizes and the pad layout, and then reports read
// through that layout (every axis scaled, every hat and button). ReadBits at random and huge offsets, NormalizeAxis and
// HatBits on random and edge values. Every answer: the same text or number. Our own code.
#include "c_abi.hpp"

#include "../../../engine/src/Platform/HidParser.hpp"

#include "compare_util.hpp"

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

extern "C" {
OKAY_C uint64_t okay_platform_hid_parse(const uint8_t* d, uint64_t n, uint8_t* out, uint64_t room);
OKAY_C int64_t okay_platform_hid_read_bits(const uint8_t* r, uint64_t n, uint32_t off, uint32_t size, bool isSigned);
OKAY_C int16_t okay_platform_hid_normalize(int64_t v, int32_t lo, int32_t hi);
OKAY_C uint8_t okay_platform_hid_hat_bits(int64_t v, int32_t lo, int32_t hi);
}

namespace {

namespace hid = okay::platform::hid;

std::string Text(const hid::Descriptor& d) {
    std::string s = std::string(d.ok ? "1 " : "0 ") + (d.usesReportIds ? "1|" : "0|");
    std::vector<uint8_t> ids;
    for (const hid::Field& f : d.fields) {
        s += std::to_string(f.reportId) + " " + std::to_string(f.bitOffset) + " " + std::to_string(f.bitSize) + " " +
             std::to_string(f.count) + " " + std::to_string(f.usagePage) + " " + std::to_string(f.logicalMin) + " " +
             std::to_string(f.logicalMax) + " " + (f.variable ? "1 " : "0 ") + (f.constant ? "1" : "0");
        for (uint16_t u : f.usages) s += " " + std::to_string(u);
        s += ";";
        bool seen = false;
        for (uint8_t id : ids) seen = seen || id == f.reportId;
        if (!seen) ids.push_back(f.reportId);
    }
    s += "|";
    for (uint8_t id : ids) s += std::to_string(id) + ":" + std::to_string(d.ReportBits(id)) + ";";
    s += "|";
    const hid::PadLayout l = hid::LayoutFromFields(d);
    s += "axes:";
    for (const auto& a : l.axes)
        s += std::to_string(a.reportId) + " " + std::to_string(a.bitOffset) + " " + std::to_string(a.bitSize) + " " +
             std::to_string(a.lo) + " " + std::to_string(a.hi) + " " + (a.isSigned ? "1 " : "0 ") + std::to_string(a.usage) + ";";
    s += " hats:";
    for (const auto& h : l.hats)
        s += std::to_string(h.reportId) + " " + std::to_string(h.bitOffset) + " " + std::to_string(h.bitSize) + " " +
             std::to_string(h.lo) + " " + std::to_string(h.hi) + ";";
    s += " buttons:";
    for (const auto& b : l.buttons) s += std::to_string(b.reportId) + " " + std::to_string(b.bitOffset) + ";";
    s += l.Usable() ? " usable" : " -";
    return s;
}

void Put(std::vector<uint8_t>& d, uint8_t prefix, uint32_t v, int bytes) {
    d.push_back(prefix);
    for (int k = 0; k < bytes; ++k) d.push_back(uint8_t(v >> (8 * k)));
}
// A short item with a value of 0, 1, 2 or 4 bytes (the size code in the prefix's low bits).
void Item(InputRandom& r, std::vector<uint8_t>& d, uint8_t tagType, uint32_t v) {
    static const int kBytes[] = {0, 1, 2, 4};
    const uint32_t code = r.Below(6) == 0 ? r.Below(4) : (v < 256 ? 1 : v < 65536 ? 2 : 3);
    Put(d, uint8_t(tagType | code), v, kBytes[code]);
}
uint32_t SmallOrAny(InputRandom& r, uint32_t small) { return r.Below(8) == 0 ? uint32_t(r.Next()) : r.Below(small); }

std::vector<uint8_t> Descriptor(InputRandom& r) {
    std::vector<uint8_t> d;
    const uint32_t items = r.Below(60);
    for (uint32_t i = 0; i < items; ++i) {
        switch (r.Below(20)) {
        case 0: Item(r, d, 0x04, r.Below(3) ? (r.Below(2) ? 0x01 : 0x09) : SmallOrAny(r, 300)); break;   // usage page
        case 1: case 2: Item(r, d, 0x08, r.Below(3) ? 0x30 + r.Below(10) : SmallOrAny(r, 300)); break;  // usage
        case 3: Item(r, d, 0x18, r.Below(3) ? 1 : SmallOrAny(r, 70)); break;                              // usage minimum
        case 4: Item(r, d, 0x28, r.Below(3) ? r.Below(40) : SmallOrAny(r, 70000)); break;                 // usage maximum
        case 5: { // logical minimum
            static const uint32_t kMin[] = {0, 0x81, 0x8001, 0x80000000u, 0xFF, 0xFFFF, 1};
            Item(r, d, 0x14, r.Below(4) ? kMin[r.Below(7)] : uint32_t(r.Next()));
            break;
        }
        case 6: { // logical maximum
            static const uint32_t kMax[] = {1, 7, 8, 0x7F, 0xFF, 0x3FF, 0xFFFF, 0x7FFF, 0xFFFFFFFFu, 3};
            Item(r, d, 0x24, r.Below(4) ? kMax[r.Below(10)] : uint32_t(r.Next()));
            break;
        }
        case 7: { // report size
            static const uint32_t kSize[] = {1, 4, 8, 10, 16, 32, 33, 0};
            Item(r, d, 0x74, r.Below(5) ? kSize[r.Below(8)] : SmallOrAny(r, 64));
            break;
        }
        case 8: Item(r, d, 0x94, r.Below(5) ? 1 + r.Below(16) : SmallOrAny(r, 5000)); break;   // report count
        case 9: if (r.Below(3) == 0) Item(r, d, 0x84, r.Below(5)); break;                       // report id
        case 10: case 11: case 12: Item(r, d, 0x80, r.Below(3) ? 2 : SmallOrAny(r, 4)); break;  // Input
        case 13: {                                                                               // Output / Feature
            const uint8_t tag = r.Below(2) ? 0x90 : 0xB0;
            Item(r, d, tag, r.Below(4));
            break;
        }
        case 14: Item(r, d, 0xA0, r.Below(3)); break;                                           // collection
        case 15: d.push_back(0xC0); break;                                                      // end collection
        case 16: {                                                                              // push / pop, now and then a run
            const uint8_t item = r.Below(2) ? 0xA4 : 0xB4;
            const uint32_t times = r.Below(6) == 0 ? 7 + r.Below(4) : 1;
            for (uint32_t k = 0; k < times; ++k) d.push_back(item);
            break;
        }
        case 17: { // a long item
            const uint32_t len = r.Below(6);
            d.push_back(0xFE);
            d.push_back(uint8_t(len));
            d.push_back(uint8_t(r.Next()));
            for (uint32_t k = 0; k < len; ++k) d.push_back(uint8_t(r.Next()));
            break;
        }
        case 18: d.push_back(uint8_t(r.Next())); break;                                         // any byte
        default: {
            const uint32_t tag = r.Below(16);
            const uint32_t type = r.Below(4);
            Item(r, d, uint8_t(tag << 4 | type << 2), SmallOrAny(r, 256));
            break;
        }
        }
    }
    if (r.Below(4) == 0 && !d.empty()) {   // damaged
        switch (r.Below(4)) {
        case 0: d.resize(r.Below(uint32_t(d.size()))); break;
        case 1: d[r.Below(uint32_t(d.size()))] = uint8_t(r.Next()); break;
        case 2: {
            const uint32_t at = r.Below(uint32_t(d.size() + 1));
            d.insert(d.begin() + at, uint8_t(r.Next()));
            break;
        }
        default: d.erase(d.begin() + r.Below(uint32_t(d.size()))); break;
        }
    }
    return d;
}

// A usual game pad: report id 1, 16 buttons, a hat, four 8-bit sticks, two 16-bit signed triggers.
std::vector<uint8_t> UsualPad() {
    return {0x05, 0x01, 0x09, 0x05, 0xA1, 0x01, 0x85, 0x01, 0x05, 0x09, 0x19, 0x01, 0x29, 0x10, 0x15, 0x00, 0x25, 0x01,
            0x75, 0x01, 0x95, 0x10, 0x81, 0x02, 0x05, 0x01, 0x09, 0x39, 0x15, 0x00, 0x25, 0x07, 0x75, 0x04, 0x95, 0x01,
            0x81, 0x42, 0x75, 0x04, 0x95, 0x01, 0x81, 0x01, 0x09, 0x30, 0x09, 0x31, 0x09, 0x32, 0x09, 0x35, 0x15, 0x00,
            0x26, 0xFF, 0x00, 0x75, 0x08, 0x95, 0x04, 0x81, 0x02, 0x09, 0x33, 0x09, 0x34, 0x16, 0x00, 0x80, 0x26, 0xFF,
            0x7F, 0x75, 0x10, 0x95, 0x02, 0x81, 0x02, 0xC0};
}

int64_t AnyValue(InputRandom& r) {
    switch (r.Below(6)) {
    case 0: return int64_t(r.Next());
    case 1: return RandInt(r, -10, 10);
    case 2: return RandInt(r, -40000, 70000);
    default: return int64_t(int32_t(r.Next()));
    }
}
int32_t AnyBound(InputRandom& r) {
    static const int32_t kB[] = {0, 1, 7, 8, 3, -1, -32768, 32767, 255, 65535, 2147483647, -2147483647 - 1, 1023, -127};
    return r.Below(3) == 0 ? int32_t(r.Next()) : kB[r.Below(14)];
}

}  // namespace

int main() {
    InputRandom r(0x41d0c0ffee5eedULL);
    int bad = 0, n = 0, okCount = 0, fields = 0, axesRead = 0, hatsRead = 0, buttonsRead = 0, usable = 0;
    for (int i = 0; i < 40000; ++i, ++n) {
        std::vector<uint8_t> d;
        if (i % 50 == 0) d = UsualPad();
        else if (r.Below(30) == 0) {
            const uint32_t len = r.Below(200);
            for (uint32_t k = 0; k < len; ++k) d.push_back(uint8_t(r.Next()));
        } else d = Descriptor(r);
        const hid::Descriptor want = hid::Parse(d.data(), d.size());
        okCount += want.ok ? 1 : 0;
        fields += int(want.fields.size());
        const std::string got = RoomText([&](uint8_t* o, uint64_t room) { return okay_platform_hid_parse(d.data(), d.size(), o, room); });
        if (!SameTextShown(Text(want), got, "descriptor", i)) ++bad;
        // Reports read through the layout, as the backend reads them.
        const hid::PadLayout l = hid::LayoutFromFields(want);
        usable += l.Usable() ? 1 : 0;
        for (int rep = 0; rep < 3; ++rep) {
            std::vector<uint8_t> report(r.Below(24));
            for (uint8_t& b : report) b = uint8_t(r.Next());
            for (const auto& a : l.axes) {
                const int64_t v = hid::ReadBits(report.data(), report.size(), a.bitOffset, a.bitSize, a.isSigned);
                ++axesRead;
                if (!SameIntShown(v, okay_platform_hid_read_bits(report.data(), report.size(), a.bitOffset, a.bitSize, a.isSigned), "axis bits", i)) ++bad;
                if (!SameIntShown(hid::NormalizeAxis(v, a.lo, a.hi), okay_platform_hid_normalize(v, a.lo, a.hi), "axis", i)) ++bad;
            }
            for (const auto& h : l.hats) {
                const int64_t v = hid::ReadBits(report.data(), report.size(), h.bitOffset, h.bitSize, false);
                ++hatsRead;
                if (!SameIntShown(v, okay_platform_hid_read_bits(report.data(), report.size(), h.bitOffset, h.bitSize, false), "hat bits", i)) ++bad;
                if (!SameIntShown(hid::HatBits(v, h.lo, h.hi), okay_platform_hid_hat_bits(v, h.lo, h.hi), "hat", i)) ++bad;
            }
            for (const auto& b : l.buttons) {
                ++buttonsRead;
                if (!SameIntShown(hid::ReadBits(report.data(), report.size(), b.bitOffset, 1, false),
                                  okay_platform_hid_read_bits(report.data(), report.size(), b.bitOffset, 1, false), "button", i))
                    ++bad;
            }
        }
    }
    ReportCount("descriptors", n, bad);
    std::printf("well formed: %d, fields: %d, usable pads: %d, axes read: %d, hats read: %d, buttons read: %d\n", okCount, fields,
                usable, axesRead, hatsRead, buttonsRead);
    bad = 0;
    n = 0;
    for (int i = 0; i < 300000; ++i, ++n) {
        std::vector<uint8_t> report(r.Below(12));
        for (uint8_t& b : report) b = uint8_t(r.Next());
        const uint32_t off = r.Below(5) == 0 ? uint32_t(r.Next()) : r.Below(100);
        const uint32_t size = r.Below(40);
        const bool sg = r.Below(2) == 0;
        if (!SameIntShown(hid::ReadBits(report.data(), report.size(), off, size, sg),
                          okay_platform_hid_read_bits(report.data(), report.size(), off, size, sg), "read bits", i))
            ++bad;
        const int64_t v = AnyValue(r);
        const int32_t lo = AnyBound(r);
        const int32_t hi = AnyBound(r);
        if (!SameIntShown(hid::NormalizeAxis(v, lo, hi), okay_platform_hid_normalize(v, lo, hi), "normalize", i)) ++bad;
        const int64_t hv = r.Below(4) == 0 ? AnyValue(r) : RandInt(r, -2, 12);
        const int32_t hlo = r.Below(4) == 0 ? AnyBound(r) : RandInt(r, -1, 2);
        const int32_t hhi = r.Below(4) == 0 ? AnyBound(r) : hlo + RandInt(r, 2, 8);
        if (!SameIntShown(hid::HatBits(hv, hlo, hhi), okay_platform_hid_hat_bits(hv, hlo, hhi), "hat bits", i)) ++bad;
    }
    ReportCount("reads, scales and hats", n, bad);
    if (TimingWanted()) {
        const std::vector<uint8_t> pad = UsualPad();
        std::vector<uint8_t> room(4096);
        const double c = BestSeconds([&] { for (int k = 0; k < 2000; ++k) (void)hid::LayoutFromFields(hid::Parse(pad.data(), pad.size())); });
        const double o = BestSeconds([&] { for (int k = 0; k < 2000; ++k) okay_platform_hid_parse(pad.data(), pad.size(), room.data(), room.size()); });
        TimingLine("hid parse", c, o, 2000.0, "pad");
    }
    std::printf("%s\n", DifferTotal() == 0 ? "identical" : "DIFFERENT");
    return DifferTotal() == 0 ? 0 : 1;
}
