// Raw HID pads read as the standard pad (engine/src/Platform/PadMap.hpp: okay::platform::padmap) against the
// OkayScript port (okayscript/engine/platform/pad_map.okay through pad_map_c.okay, compiled with `okayscript build
// --emit obj` and linked here). Pad map files built line by line (sections, vid and pid in hex with and without 0x,
// names, every control with axis, button and hat sources, inverted and half axes, comments, CR, long lines, unknown
// keys, bad values) and damaged, read into one database after another; each pad of the files and pads nobody
// described (the guess) read through random raw views (axes at their ends, buttons past the count, hats); sources on
// their own; product names with control bytes, runs of spaces and UTF-8 cut at 63 bytes; the fallback name. Every
// answer: the same text. Our own code.
#include "c_abi.hpp"

#include "../../../engine/src/Platform/PadMap.hpp"

#include "compare_util.hpp"

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

extern "C" {
OKAY_C uint64_t okay_platform_padmap_db_new();
OKAY_C void okay_platform_padmap_db_free(uint64_t h);
OKAY_C uint64_t okay_platform_padmap_db_parse(uint64_t h, const uint8_t* t, uint64_t n, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_platform_padmap_db_size(uint64_t h);
OKAY_C uint64_t okay_platform_padmap_db_find(uint64_t h, uint16_t vid, uint16_t pid, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_platform_padmap_db_read(uint64_t h, uint16_t vid, uint16_t pid, const int16_t* axes, uint64_t na, uint32_t buttons,
                                             int32_t buttonCount, const uint8_t* hats, uint64_t nh, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_platform_padmap_guess(int32_t a, int32_t b, int32_t hc, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_platform_padmap_guess_read(int32_t a, int32_t b, int32_t hc, const int16_t* axes, uint64_t na, uint32_t buttons,
                                                int32_t buttonCount, const uint8_t* hats, uint64_t nh, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_platform_padmap_source(const uint8_t* t, uint64_t n, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_platform_padmap_clean_name(const uint8_t* t, uint64_t n, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_platform_padmap_fallback_name(uint16_t vid, uint16_t pid, uint8_t* out, uint64_t room);
}

namespace {

namespace pm = okay::platform::padmap;
using okay::platform::GamepadAxis;
using okay::platform::GamepadButton;

void SourceText(std::string& s, const pm::Source& x) {
    s += std::to_string(int(x.kind)) + " " + std::to_string(x.index) + (x.invert ? " 1 " : " 0 ") + std::to_string(int(x.half)) + " " +
         std::to_string(int(x.hatBit)) + ";";
}
std::string MapText(const pm::PadMap& m) {
    std::string s;
    for (const auto& x : m.axes) SourceText(s, x);
    for (const auto& x : m.buttons) SourceText(s, x);
    return s;
}
std::string ReadText(const pm::PadMap& m, const pm::RawView& r) {
    std::string s;
    for (int a = -1; a <= pm::kAxisCount; ++a) s += std::to_string(pm::StandardAxis(m, GamepadAxis(a), r)) + " ";
    s += "|";
    for (int b = -1; b <= pm::kButtonCount; ++b) s += pm::StandardButton(m, GamepadButton(b), r) ? "1" : "0";
    return s;
}

const std::vector<std::string> kKeys = {"leftx", "lefty", "rightx", "righty", "lefttrigger", "righttrigger", "a", "b", "x", "y",
                                        "back", "guide", "start", "leftstick", "rightstick", "leftshoulder", "rightshoulder", "dpup",
                                        "dpdown", "dpleft", "dpright", "LeftX", "DPUP", "unknown", "", "vid", "pid", "name"};
std::string SourceWord(InputRandom& r) {
    static const std::vector<std::string> kHat = {"up", "right", "down", "left", "UP", "north", ""};
    std::string s;
    const uint32_t k = r.Below(9);
    if (r.Below(5) == 0) s += "-";
    s += k < 3 ? "a" : k < 6 ? "b" : k < 8 ? "h" : "q";
    s += std::to_string(r.Below(12) == 0 ? r.Below(2000) : r.Below(8));
    if (k < 3 && r.Below(3) == 0) s += r.Below(2) ? "+" : "-";
    if (k >= 6 && k < 8) s += "." + PickFrom(r, kHat);
    if (r.Below(20) == 0) s += "x";
    if (r.Below(10) == 0) s = " " + s + " \t";
    return s;
}
std::string FileText(InputRandom& r, std::vector<std::pair<uint16_t, uint16_t>>& ids) {
    static const std::vector<std::string> kHex = {"054c", "0x045E", "0X28de", "ffff", "10000", "0x", "zz", "", "1", "00000045e"};
    std::string t;
    const uint32_t lines = r.Below(40);
    for (uint32_t i = 0; i < lines; ++i) {
        const uint32_t kind = r.Below(12);
        if (kind == 0) t += r.Below(4) ? "[pad]" : "[PAD]  ";
        else if (kind == 1) {
            const uint16_t v = uint16_t(r.Below(4));
            ids.push_back({v, 0});
            t += "vid = " + std::string(r.Below(2) ? "000" : "0x") + std::to_string(v);
        } else if (kind == 2) {
            const uint16_t p = uint16_t(r.Below(4));
            ids.back().second = p;
            t += "pid=" + std::to_string(p);
        } else if (kind == 3) {
            // Two draws, named so their order is fixed: C++ leaves the order of a + b's operands open, and g++ on AArch64
            // drew the coin first where x86-64 drew the pick first. x86-64's order (the expected output's) is kept.
            const std::string& hex = PickFrom(r, kHex);
            t += (r.Below(2) ? "vid = " : "pid = ") + hex;
        }
        else if (kind == 4) t += "name = " + std::string(r.Below(2) ? "Some Pad" : std::string(100, 'n'));
        else if (kind == 5) t += "# a comment";
        else if (kind == 6) t += "";
        else if (kind == 7 && r.Below(10) == 0) t += std::string(600, 'L');
        else if (kind == 8) t += "no equals here";
        else {
            t += PickFrom(r, kKeys);
            t += r.Below(2) ? " = " : "=";
            t += SourceWord(r);
            if (r.Below(6) == 0) t += " # note";
        }
        t += r.Below(5) == 0 ? "\r\n" : "\n";
    }
    if (r.Below(6) == 0) t = DamagedText(r, t, "=[]#\n ab", 8, true);
    return t;
}

}  // namespace

int main() {
    InputRandom r(0x9adf00d5eed1ULL);
    int bad = 0, n = 0, entries = 0, errorsSeen = 0, reads = 0;
    for (int sess = 0; sess < 3000; ++sess) {
        pm::Database db;
        const uint64_t h = okay_platform_padmap_db_new();
        std::vector<std::pair<uint16_t, uint16_t>> ids = {{0, 0}};
        for (int f = 0; f < 3; ++f, ++n) {
            const std::string t = FileText(r, ids);
            std::vector<std::string> errors;
            const int added = db.Parse(t, &errors);
            std::string want = std::to_string(added) + "|";
            for (const auto& e : errors) want += e + "\n";
            errorsSeen += int(errors.size());
            if (!SameTextShown(want, RoomText([&](uint8_t* o, uint64_t room) { return okay_platform_padmap_db_parse(h, CBytes(t), t.size(), o, room); }),
                               "parse", n))
                ++bad;
            if (!SameIntShown((long long)db.Size(), (long long)okay_platform_padmap_db_size(h), "size", n)) ++bad;
        }
        entries += int(db.Size());
        for (int k = 0; k < 8; ++k, ++n) {
            const auto id = ids[r.Below(uint32_t(ids.size()))];
            const pm::Entry* e = db.Find(id.first, id.second);
            if (!SameTextShown(e ? e->name + "\x1f" + MapText(e->map) : std::string("-"),
                               RoomText([&](uint8_t* o, uint64_t room) { return okay_platform_padmap_db_find(h, id.first, id.second, o, room); }),
                               "find", n))
                ++bad;
            std::vector<int16_t> axes(r.Below(8));
            for (int16_t& a : axes) {
                const uint32_t w = r.Below(6);
                a = w == 0 ? int16_t(-32768) : w == 1 ? int16_t(32767) : w == 2 ? int16_t(0) : int16_t(r.Next());
            }
            std::vector<uint8_t> hats(r.Below(3));
            for (uint8_t& x : hats) x = uint8_t(r.Below(16));
            const uint32_t buttons = uint32_t(r.Next());
            const int buttonCount = RandInt(r, -1, 40);
            pm::RawView v;
            v.axes = axes.empty() ? nullptr : axes.data();
            v.axisCount = int(axes.size());
            v.buttons = buttons;
            v.buttonCount = buttonCount;
            v.hats = hats.empty() ? nullptr : hats.data();
            v.hatCount = int(hats.size());
            ++reads;
            if (!SameTextShown(ReadText(e ? e->map : pm::PadMap(), v), RoomText([&](uint8_t* o, uint64_t room) {
                                   return okay_platform_padmap_db_read(h, id.first, id.second, axes.data(), axes.size(), buttons, buttonCount,
                                                                       hats.data(), hats.size(), o, room);
                               }),
                               "read", n))
                ++bad;
            const int ga = RandInt(r, -1, 8);
            const int gb = RandInt(r, -1, 14);
            const int gh = RandInt(r, -1, 2);
            const pm::PadMap g = pm::GuessMap(ga, gb, gh);
            if (!SameTextShown(std::string(g.Any() ? "any|" : "-|") + MapText(g),
                               RoomText([&](uint8_t* o, uint64_t room) { return okay_platform_padmap_guess(ga, gb, gh, o, room); }), "guess", n))
                ++bad;
            if (!SameTextShown(ReadText(g, v), RoomText([&](uint8_t* o, uint64_t room) {
                                   return okay_platform_padmap_guess_read(ga, gb, gh, axes.data(), axes.size(), buttons, buttonCount, hats.data(),
                                                                          hats.size(), o, room);
                               }),
                               "guess read", n))
                ++bad;
        }
        okay_platform_padmap_db_free(h);
    }
    ReportCount("pad map files and reads", n, bad);
    std::printf("entries: %d, errors reported: %d, reads: %d\n", entries, errorsSeen, reads);
    bad = 0;
    n = 0;
    for (int i = 0; i < 60000; ++i, ++n) {
        std::string s = SourceWord(r);
        if (r.Below(4) == 0) s = DamagedText(r, s, "abh.-+0", 7, true);
        pm::Source x;
        const bool ok = pm::detail::ParseSource(s, x);
        std::string want = ok ? "1 " : "0 ";
        SourceText(want, x);
        if (!SameTextShown(want, RoomText([&](uint8_t* o, uint64_t room) { return okay_platform_padmap_source(CBytes(s), s.size(), o, room); }),
                           "source", i))
            ++bad;
        std::string name;
        const uint32_t len = r.Below(4) == 0 ? r.Below(200) : r.Below(70);
        for (uint32_t k = 0; k < len; ++k) {
            const uint32_t w = r.Below(8);
            name += w == 0 ? char(r.Below(32)) : w == 1 ? ' ' : w == 2 ? char(0xC3 + r.Below(2)) : w == 3 ? char(0x80 + r.Below(64)) : char('a' + r.Below(26));
        }
        if (!SameTextShown(pm::CleanProductName(name),
                           RoomText([&](uint8_t* o, uint64_t room) { return okay_platform_padmap_clean_name(CBytes(name), name.size(), o, room); }),
                           "clean name", i))
            ++bad;
        const uint16_t vid = uint16_t(r.Next());
        const uint16_t pid = uint16_t(r.Next());
        if (!SameTextShown(pm::FallbackPadName(vid, pid),
                           RoomText([&](uint8_t* o, uint64_t room) { return okay_platform_padmap_fallback_name(vid, pid, o, room); }), "fallback", i))
            ++bad;
    }
    ReportCount("sources and names", n, bad);
    std::printf("%s\n", DifferTotal() == 0 ? "identical" : "DIFFERENT");
    return DifferTotal() == 0 ? 0 : 1;
}
