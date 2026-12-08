// The regression helpers' pure half (engine/src/Testing/Regression.cpp: okay::testing) against the OkayScript port
// (okayscript/engine/debug/regression.okay through regression_c.okay, compiled with `okayscript build --emit obj` and
// linked here). CompareText on random texts (CR, LF and CRLF, trailing spaces and blank lines, numbers in every form
// strtod reads: signs, points, exponents, hexadecimal, words with digits) under random options; CompareBinary on random
// bytes and little-endian floats (NaN, infinities); the golden-file wrappers against real files in a temporary folder
// (read, missing, updated, not writable); Fixed on random doubles at every decimal count; the digest's text, hash and
// diff; CompareImages with every option and its diff image; the PPM reader on random, commented and damaged P6 and P3
// files, the writer, and CheckImageGolden with .ppm goldens and diff images. The scene half of Regression.cpp (DigestScene,
// CheckSceneGolden, RenderSceneToImage) is not ported: the linker leaves it out (-ffunction-sections, --gc-sections in
// debug_regression_compare.cxxflags), and Image's PNG calls are stand-ins here (only .ppm paths are used). Every answer:
// the same text and bytes. Our own code.
#include "c_abi.hpp"

#include "okay/Testing/Regression.hpp"
#include "../../../engine/src/Testing/Regression.cpp"

#include "compare_util.hpp"

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

// Image's PNG half (engine/src/Graphics/Image.cpp needs the engine's decoders): not reached with .ppm paths.
namespace okay {
bool Image::Load(const std::string&, std::string* error) {
    if (error) *error = "png not in this test";
    return false;
}
bool Image::SavePNG(const std::string&) const { return false; }
}  // namespace okay
#ifdef _WIN32
// MinGW's linker keeps the undefined references of the scene half it leaves out (--gc-sections drops the code but
// still asks for these): stand-ins that nothing here calls.
namespace okay {
Vec3 Transform::Position() const { return {}; }
Quat Transform::Rotation() const { return {}; }
Vec3 Transform::LossyScale() const { return {}; }
namespace testing {
std::string ComponentTypeName(const Component&) { return {}; }
}  // namespace testing
}  // namespace okay
#endif

extern "C" {
OKAY_C uint64_t okay_debug_regression_text(const uint8_t* a, uint64_t na, const uint8_t* e, uint64_t ne, bool normalize, bool trim,
                                           bool ignore, double numTol, double relTol, uint64_t maxReported, uint8_t* out,
                                           uint64_t room);
OKAY_C uint64_t okay_debug_regression_text_golden(const uint8_t* a, uint64_t na, const uint8_t* p, uint64_t np, bool normalize,
                                                  bool trim, bool ignore, double numTol, double relTol, uint64_t maxReported,
                                                  bool update, bool writeOk, bool readOk, const uint8_t* g, uint64_t ng,
                                                  uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_regression_binary(const uint8_t* a, uint64_t na, const uint8_t* e, uint64_t ne, int32_t byteTol,
                                             uint64_t maxDiffering, bool asFloat, float floatTol, uint64_t maxReported,
                                             uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_regression_binary_golden(const uint8_t* a, uint64_t na, const uint8_t* p, uint64_t np, int32_t byteTol,
                                                    uint64_t maxDiffering, bool asFloat, float floatTol, uint64_t maxReported,
                                                    bool update, bool writeOk, bool readOk, const uint8_t* g, uint64_t ng,
                                                    uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_regression_fixed(double v, int32_t decimals, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_regression_digest(const uint8_t* l, uint64_t nl, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_regression_diff(const uint8_t* e, uint64_t ne, const uint8_t* a, uint64_t na, uint64_t maxLines,
                                           uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_regression_images(int32_t aw, int32_t ah, const uint8_t* a, uint64_t na, int32_t ew, int32_t eh,
                                             const uint8_t* e, uint64_t ne, int32_t tol, double fraction, uint64_t maxPixels,
                                             bool alpha, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_regression_image_golden(int32_t aw, int32_t ah, const uint8_t* a, uint64_t na, const uint8_t* p,
                                                   uint64_t np, int32_t tol, double fraction, uint64_t maxPixels, bool alpha,
                                                   const uint8_t* d, uint64_t nd, bool update, bool writeOk, bool loadOk,
                                                   const uint8_t* le, uint64_t nle, int32_t gw, int32_t gh, const uint8_t* g,
                                                   uint64_t ng, bool diffSaved, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_regression_ppm_read(const uint8_t* p, uint64_t np, bool readOk, const uint8_t* b, uint64_t nb,
                                               uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_regression_ppm_write(int32_t w, int32_t h, const uint8_t* rgba, uint64_t n, uint8_t* out, uint64_t room);
OKAY_C bool okay_debug_regression_has_extension(const uint8_t* p, uint64_t np, const uint8_t* e, uint64_t ne);
}

namespace {

using namespace okay;
using namespace okay::testing;
namespace fs = std::filesystem;

std::string Pick(InputRandom& r, std::initializer_list<const char*> v) {
    const uint32_t i = r.Below((uint32_t)v.size());
    return *(v.begin() + i);
}
std::string GoldenText(const GoldenResult& r) {
    return std::string(r.ok ? "1" : "0") + "\x1f" + (r.updated ? "1" : "0") + "\x1f" + (r.missing ? "1" : "0") + "\x1f" +
           std::to_string(r.differences) + "\x1f" + r.message;
}
const uint8_t* Bytes(const std::vector<uint8_t>& v) { return v.data(); }
std::string AsText(const std::vector<uint8_t>& v) { return std::string(v.begin(), v.end()); }
bool WriteFileBytes(const fs::path& p, const std::string& s) {
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f << s;
    return (bool)f;
}

// A line with numbers in the forms the compare picks out (and some it must not).
std::string RandomLine(InputRandom& r) {
    std::string l;
    const uint32_t parts = r.Below(5);
    for (uint32_t k = 0; k < parts; ++k) {
        if (k) l += Pick(r, {" ", ",", "=", "|", "  ", "\t", ";"});
        l += Pick(r, {"pos", "1.500", "-2", "+3", ".25", "-.5", "1e5", "1e", "2E-3x", "Cube2", "0x1p3", "0x1A", "7_", "nan",
                      "12.5.3", "-", ".", "a1", "3ms", "100", "1e400", "-0", "4.0001", "word", "1E", "5E,", "2Ex"});
    }
    if (r.Below(6) == 0) l += Pick(r, {" ", "\t", " \t", "\r"});
    return l;
}
std::string RandomText(InputRandom& r) {
    std::string t;
    const uint32_t n = r.Below(8);
    for (uint32_t i = 0; i < n; ++i) {
        t += RandomLine(r);
        t += Pick(r, {"\n", "\n", "\r\n", "\r"});
    }
    if (r.Below(3) == 0) t += RandomLine(r);
    if (r.Below(4) == 0) t += Pick(r, {"\n\n", "\r\n\r\n", "  \n"});
    return t;
}
// `t` changed a little: a number nudged, a line dropped or added, an ending changed.
std::string Mutated(InputRandom& r, std::string t) {
    const uint32_t k = r.Below(6);
    if (k == 0 || t.empty()) return t;
    if (k == 1) {
        size_t at = t.find_first_of("0123456789");
        if (at != std::string::npos) t[at] = char('0' + r.Below(10));
        return t;
    }
    if (k == 2) return t + RandomLine(r) + "\n";
    if (k == 3) return t.substr(0, r.Below(uint32_t(t.size())));
    if (k == 4) {
        size_t at = t.find('\n');
        if (at != std::string::npos) t.insert(at, "\r");
        return t;
    }
    return DamagedText(r, t, "0123456789.\n", 12, true);
}
double Tolerance(InputRandom& r) {
    switch (r.Below(7)) {
    case 0: return 0.001;
    case 1: return 0.5;
    case 2: return 2.0;
    case 3: return std::numeric_limits<double>::quiet_NaN();
    default: return 0.0;
    }
}
TextGoldenOptions RandomTextOptions(InputRandom& r) {
    TextGoldenOptions o;
    o.normalizeLineEndings = r.Below(4) != 0;
    o.trimTrailingWhitespace = r.Below(4) != 0;
    o.ignoreTrailingNewlines = r.Below(4) != 0;
    o.numberTolerance = Tolerance(r);
    o.relativeTolerance = r.Below(3) == 0 ? 0.01 : 0.0;
    o.maxReportedDiffs = r.Below(4) == 0 ? r.Below(3) : 10;
    return o;
}
std::vector<uint8_t> RandomBytes(InputRandom& r, uint32_t max) {
    std::vector<uint8_t> v(r.Below(max + 1));
    for (auto& b : v) b = uint8_t(r.Next() >> 56);
    return v;
}
void PutFloat(std::vector<uint8_t>& v, float f) {
    uint32_t u = Bits(f);
    for (int i = 0; i < 4; ++i) v.push_back(uint8_t(u >> (8 * i)));
}
BinaryGoldenOptions RandomBinaryOptions(InputRandom& r) {
    BinaryGoldenOptions o;
    o.byteTolerance = (int)r.Below(4);
    o.maxDifferingBytes = r.Below(3);
    o.asFloat32 = r.Below(2) == 0;
    o.floatTolerance = r.Below(2) == 0 ? 0.0f : 0.25f;
    o.maxReportedDiffs = r.Below(4) == 0 ? r.Below(3) : 10;
    return o;
}
// A pair: random bytes (or floats) and a copy with a few changes.
void RandomBinaryPair(InputRandom& r, bool floats, std::vector<uint8_t>& a, std::vector<uint8_t>& e) {
    if (floats) {
        const uint32_t n = r.Below(12);
        for (uint32_t i = 0; i < n; ++i) PutFloat(e, RandomOdd(r, -4.0f, 4.0f, 1e30f, true));
        const uint32_t tail = r.Below(4);
        for (uint32_t i = 0; i < tail; ++i) e.push_back(uint8_t(r.Next() >> 56));
    } else {
        e = RandomBytes(r, 40);
    }
    a = e;
    const uint32_t changes = r.Below(6);
    for (uint32_t i = 0; i < changes && !a.empty(); ++i) {
        const uint32_t at = r.Below(uint32_t(a.size()));
        const uint32_t d = r.Below(5);
        a[at] = uint8_t(a[at] + d);
    }
    if (r.Below(15) == 0) a.push_back(1);
}
double OddDouble(InputRandom& r) {
    switch (r.Below(14)) {
    case 0: return std::numeric_limits<double>::quiet_NaN();
    case 1: return std::numeric_limits<double>::infinity();
    case 2: return -std::numeric_limits<double>::infinity();
    case 3: return -0.0;
    case 4: return 9.0e15;
    case 5: return -0.0004999;
    case 6: return 0.0005;
    case 7: return 2.5;
    default: break;
    }
    const double scale = std::pow(10.0, double(RandInt(r, -6, 16)));
    const double unit = double(r.Next() >> 11) / double(1ull << 53);
    return (r.Below(2) ? -1.0 : 1.0) * unit * scale;
}
Image RandomImage(InputRandom& r, int w, int h) {
    Image im(w, h);
    for (int i = 0; i < w * h * 4; ++i) im.Data()[i] = uint8_t(r.Next() >> 56);
    return im;
}
Image NearImage(InputRandom& r, const Image& src) {
    Image im = src;
    const uint32_t changes = r.Below(8);
    for (uint32_t i = 0; i < changes && im.Valid(); ++i) {
        const uint32_t at = r.Below(uint32_t(im.Width() * im.Height() * 4));
        const uint32_t d = r.Below(40);
        im.Data()[at] = uint8_t(im.Data()[at] + d);
    }
    return im;
}
std::string ImageText(const Image& im) {
    return std::to_string(im.Width()) + "\x1f" + std::to_string(im.Height()) + "\x1f" +
           std::string(im.Pixels().begin(), im.Pixels().end());
}
ImageCompareOptions RandomImageOptions(InputRandom& r) {
    ImageCompareOptions o;
    o.channelTolerance = (int)r.Below(4) * 5;
    switch (r.Below(6)) {
    case 0: o.maxDifferingFraction = 0.1; break;
    case 1: o.maxDifferingFraction = -1.0; break;
    case 2: o.maxDifferingFraction = 2.0; break;
    case 3: o.maxDifferingFraction = std::numeric_limits<double>::quiet_NaN(); break;
    default: break;
    }
    o.maxDifferingPixels = r.Below(3);
    o.compareAlpha = r.Below(2) == 0;
    return o;
}
// A PPM file: P6 or P3, comments and odd white space in the header, odd sizes and max values, now and then damaged.
std::string RandomPpm(InputRandom& r) {
    const bool p6 = r.Below(2) == 0;
    const int w = RandInt(r, 0, 4), h = RandInt(r, 0, 3);
    const int maxv = r.Below(5) == 0 ? RandInt(r, 0, 300) : (r.Below(2) ? 255 : 100);
    auto space = [&]() { return Pick(r, {" ", "\n", "\t", "  ", " # note\n", "\r\n"}); };
    std::string s = p6 ? "P6" : "P3";
    // one random draw per statement
    s += space();
    s += std::to_string(w);
    s += space();
    s += std::to_string(h);
    s += space();
    s += std::to_string(maxv);
    if (p6) {
        s += Pick(r, {"\n", " ", "\t"});
        const int n = w * h * 3;
        for (int i = 0; i < n; ++i) s += char(r.Next() >> 56);
    } else {
        const int n = w * h * 3;
        for (int i = 0; i < n; ++i) {
            s += space();
            s += std::to_string(RandInt(r, -20, 300));
            if (r.Below(40) == 0) s += Pick(r, {"x", "99999999999", "#c"});
        }
        s += "\n";
    }
    if (r.Below(6) == 0) s = DamagedText(r, s, "P36 \n#0123456789", 15, true);
    if (r.Below(10) == 0 && !s.empty()) s.resize(r.Below(uint32_t(s.size())));
    return s;
}

}  // namespace

int main() {
#ifdef _WIN32
    _putenv("OKAY_UPDATE_GOLDEN=");
#else
    unsetenv("OKAY_UPDATE_GOLDEN");
#endif
    InputRandom rnd(0x6e6e0105);
    const fs::path dir = fs::temp_directory_path() / ("okay_regression_" + std::to_string(rnd.Next() >> 40));
    fs::create_directories(dir);
    const fs::path notDir = dir / "a_file";   // a file: nothing can be written below it
    WriteFileBytes(notDir, "x");

    // ---- text
    int bad = 0, n = 0, differing = 0;
    for (int i = 0; i < 30000; ++i, ++n) {
        const std::string e = RandomText(rnd);
        const std::string a = Mutated(rnd, e);
        const TextGoldenOptions o = RandomTextOptions(rnd);
        const GoldenResult want = CompareText(a, e, o);
        if (!want.ok) ++differing;
        const std::string got = CBufferText([&](uint8_t* out, uint64_t room) {
            return okay_debug_regression_text(CBytes(a), a.size(), CBytes(e), e.size(), o.normalizeLineEndings,
                                              o.trimTrailingWhitespace, o.ignoreTrailingNewlines, o.numberTolerance,
                                              o.relativeTolerance, o.maxReportedDiffs, out, room);
        });
        if (!SameTextShown(GoldenText(want), got, "text", i)) ++bad;
    }
    ReportCount("text compares", n, bad);
    std::printf("texts that differ: %d\n", differing);

    // ---- text and binary goldens on files: read, missing, updated, not writable
    bad = 0;
    n = 0;
    for (int i = 0; i < 600; ++i, ++n) {
        const uint32_t kind = rnd.Below(4);
        const fs::path path = kind == 3 ? notDir / "g.txt" : dir / ("g" + std::to_string(i % 7) + ".txt");
        const std::string ps = path.string();
        const std::string e = RandomText(rnd);
        const std::string a = Mutated(rnd, e);
        if (kind == 0) WriteFileBytes(path, e);
        if (kind == 1) fs::remove(path);
        TextGoldenOptions o = RandomTextOptions(rnd);
        o.update = kind >= 2;
        const GoldenResult want = CompareTextToGolden(a, ps, o);
        const bool readOk = kind == 0;
        const std::string got = CBufferText([&](uint8_t* out, uint64_t room) {
            return okay_debug_regression_text_golden(CBytes(a), a.size(), CBytes(ps), ps.size(), o.normalizeLineEndings,
                                                     o.trimTrailingWhitespace, o.ignoreTrailingNewlines, o.numberTolerance,
                                                     o.relativeTolerance, o.maxReportedDiffs, o.update, kind == 2, readOk,
                                                     CBytes(e), e.size(), out, room);
        });
        if (!SameTextShown(GoldenText(want), got, "text golden", i)) ++bad;
        if (kind == 2) {
            std::ifstream f(path, std::ios::binary);
            const std::string written((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
            if (written != a) ++bad;
        }
        std::vector<uint8_t> ba, be;
        RandomBinaryPair(rnd, rnd.Below(2) == 0, ba, be);
        BinaryGoldenOptions bo = RandomBinaryOptions(rnd);
        bo.update = kind >= 2;
        if (kind == 0) WriteFileBytes(path, AsText(be));
        if (kind == 1) fs::remove(path);
        const GoldenResult bwant = CompareBinaryToGolden(ba, ps, bo);
        const std::string bgot = CBufferText([&](uint8_t* out, uint64_t room) {
            return okay_debug_regression_binary_golden(Bytes(ba), ba.size(), CBytes(ps), ps.size(), bo.byteTolerance,
                                                       bo.maxDifferingBytes, bo.asFloat32, bo.floatTolerance,
                                                       bo.maxReportedDiffs, bo.update, kind == 2, readOk, Bytes(be), be.size(),
                                                       out, room);
        });
        ++n;
        if (!SameTextShown(GoldenText(bwant), bgot, "binary golden", i)) ++bad;
    }
    ReportCount("golden files", n, bad);

    // ---- binary
    bad = 0;
    n = 0;
    for (int i = 0; i < 30000; ++i, ++n) {
        std::vector<uint8_t> a, e;
        RandomBinaryPair(rnd, rnd.Below(2) == 0, a, e);
        const BinaryGoldenOptions o = RandomBinaryOptions(rnd);
        const GoldenResult want = CompareBinary(a, e, o);
        const std::string got = CBufferText([&](uint8_t* out, uint64_t room) {
            return okay_debug_regression_binary(Bytes(a), a.size(), Bytes(e), e.size(), o.byteTolerance, o.maxDifferingBytes,
                                                o.asFloat32, o.floatTolerance, o.maxReportedDiffs, out, room);
        });
        if (!SameTextShown(GoldenText(want), got, "binary", i)) ++bad;
    }
    ReportCount("binary compares", n, bad);

    // ---- digest text
    bad = 0;
    n = 0;
    for (int i = 0; i < 100000; ++i, ++n) {
        const double v = OddDouble(rnd);
        const int decimals = RandInt(rnd, -2, 12);
        const std::string got = CBufferText([&](uint8_t* out, uint64_t room) { return okay_debug_regression_fixed(v, decimals, out, room); });
        if (!SameTextShown(Fixed(v, decimals), got, ("fixed " + HexBits(v) + " " + std::to_string(decimals)).c_str(), i)) ++bad;
    }
    ReportCount("fixed numbers", n, bad);
    bad = 0;
    n = 0;
    for (int i = 0; i < 8000; ++i, ++n) {
        auto lines = [&]() {
            std::vector<std::string> v;
            const uint32_t k = rnd.Below(10);
            for (uint32_t j = 0; j < k; ++j) {
                std::string l = "World/" + Pick(rnd, {"A", "B", "Crate", "Crate#2", "\xc3\xa9t\xc3\xa9"});
                l += "|active=" + Pick(rnd, {"0", "1"});
                l += "|pos=" + Fixed(OddDouble(rnd), 3);
                v.push_back(l);
            }
            return v;
        };
        SceneDigest e, a;
        e.lines = lines();
        a.lines = rnd.Below(3) == 0 ? e.lines : lines();
        if (rnd.Below(2) == 0 && !e.lines.empty()) a.lines.push_back(e.lines[0] + "x");
        std::sort(e.lines.begin(), e.lines.end());
        std::sort(a.lines.begin(), a.lines.end());
        e.hash = Fnv1a(e.lines);
        a.hash = Fnv1a(a.lines);
        std::string et, at;
        for (const auto& l : e.lines) et += l + "\n";
        for (const auto& l : a.lines) at += l + "\n";
        const std::string got = CBufferText([&](uint8_t* out, uint64_t room) {
            return okay_debug_regression_digest(CBytes(et), et.size(), out, room);
        });
        if (!SameTextShown(e.ToText(), got, "digest", i)) ++bad;
        const uint64_t maxLines = rnd.Below(4) == 0 ? rnd.Below(3) : 20;
        const std::string dgot = CBufferText([&](uint8_t* out, uint64_t room) {
            return okay_debug_regression_diff(CBytes(et), et.size(), CBytes(at), at.size(), maxLines, out, room);
        });
        ++n;
        if (!SameTextShown(DiffDigests(e, a, maxLines), dgot, "digest diff", i)) ++bad;
    }
    ReportCount("digests", n, bad);

    // ---- images
    bad = 0;
    n = 0;
    int matched = 0;
    for (int i = 0; i < 10000; ++i, ++n) {
        const int w = RandInt(rnd, 0, 6), h = RandInt(rnd, 0, 5);
        const Image e = RandomImage(rnd, w, h);
        Image a = NearImage(rnd, e);
        if (rnd.Below(10) == 0) {
            const int aw = RandInt(rnd, 0, 6);
            const int ah = RandInt(rnd, 0, 5);
            a = RandomImage(rnd, aw, ah);
        }
        const ImageCompareOptions o = RandomImageOptions(rnd);
        const ImageCompareResult want = CompareImages(a, e, o);
        if (want.match) ++matched;
        const std::string wantText = std::string(want.match ? "1" : "0") + "\x1f" + (want.sizeMismatch ? "1" : "0") + "\x1f" +
                                     std::to_string(want.differingPixels) + "\x1f" + std::to_string(want.maxChannelDiff) +
                                     "\x1f" + HexBits(want.meanChannelDiff) + "\x1f" + want.message + "\x1f" +
                                     ImageText(want.diff);
        const std::string got = CBufferText([&](uint8_t* out, uint64_t room) {
            return okay_debug_regression_images(a.Width(), a.Height(), a.Data(), a.Pixels().size(), e.Width(), e.Height(),
                                                e.Data(), e.Pixels().size(), o.channelTolerance, o.maxDifferingFraction,
                                                o.maxDifferingPixels, o.compareAlpha, out, room);
        });
        if (!SameTextShown(wantText, got, "images", i)) ++bad;
    }
    ReportCount("image compares", n, bad);
    std::printf("images that match: %d\n", matched);

    // ---- PPM read and write, CheckImageGolden
    bad = 0;
    n = 0;
    int read = 0;
    for (int i = 0; i < 6000; ++i, ++n) {
        const std::string bytes = RandomPpm(rnd);
        const bool present = rnd.Below(20) != 0;
        const fs::path path = dir / (std::string("p") + std::to_string(i % 5) + Pick(rnd, {".ppm", ".PPM", ".Ppm"}));
        if (present) WriteFileBytes(path, bytes); else fs::remove(path);
        const std::string ps = path.string();
        Image im;
        std::string err;
        const bool ok = LoadImageFile(ps, im, &err);
        if (ok) ++read;
        const std::string want = std::string(ok ? "1" : "0") + "\x1f" + (ok ? "" : err) + "\x1f" + ImageText(im);
        const std::string got = CBufferText([&](uint8_t* out, uint64_t room) {
            return okay_debug_regression_ppm_read(CBytes(ps), ps.size(), present, CBytes(bytes), bytes.size(), out, room);
        });
        if (!SameTextShown(want, got, "ppm read", i)) ++bad;
    }
    for (int i = 0; i < 1500; ++i) {
        const int iw = RandInt(rnd, 0, 5);
        const int ih = RandInt(rnd, 0, 4);
        const Image im = RandomImage(rnd, iw, ih);
        const fs::path path = dir / "w.ppm";
        fs::remove(path);
        const bool saved = SaveImageFile(im, path.string());
        std::string want;
        if (saved) {
            std::ifstream f(path, std::ios::binary);
            want.assign((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        }
        const std::string got = CBufferText([&](uint8_t* out, uint64_t room) {
            return okay_debug_regression_ppm_write(im.Width(), im.Height(), im.Data(), im.Pixels().size(), out, room);
        });
        ++n;
        if (!SameTextShown(want, got, "ppm write", i)) ++bad;

        // CheckImageGolden: a .ppm golden (present, missing or damaged), a diff image path (or none), or an update.
        const uint32_t kind = rnd.Below(5);
        const fs::path golden = kind == 4 ? notDir / "g.ppm" : dir / "g.ppm";
        const std::string gs = golden.string();
        Image other;
        if (rnd.Below(3) == 0) {
            const int ow = RandInt(rnd, 1, 4);
            const int oh = RandInt(rnd, 1, 3);
            other = RandomImage(rnd, ow, oh);
        } else {
            other = NearImage(rnd, im);
        }
        if (kind == 0 || kind == 1) SaveImageFile(other, gs);
        if (kind == 1) WriteFileBytes(golden, "P6\n");
        if (kind == 2) fs::remove(golden);
        const bool update = kind >= 3;
        const std::string diffPath = rnd.Below(2) == 0 ? (dir / "d.ppm").string() : std::string();
        fs::remove(dir / "d.ppm");
        const ImageCompareOptions o = RandomImageOptions(rnd);
        const GoldenResult gwant = CheckImageGolden(im, gs, o, diffPath, update);
        // What the C++ found on the disk, for the port.
        Image g;
        std::string gerr;
        bool loadOk = false;
        if (!update) {
            loadOk = LoadImageFile(gs, g, &gerr);
        }
        const bool writeOk = update && fs::exists(golden) && kind == 3 && im.Valid();
        const bool diffSaved = !diffPath.empty() && fs::exists(diffPath);
        const std::string ggot = CBufferText([&](uint8_t* out, uint64_t room) {
            return okay_debug_regression_image_golden(im.Width(), im.Height(), im.Data(), im.Pixels().size(), CBytes(gs),
                                                      gs.size(), o.channelTolerance, o.maxDifferingFraction,
                                                      o.maxDifferingPixels, o.compareAlpha, CBytes(diffPath), diffPath.size(),
                                                      update, writeOk, loadOk, CBytes(gerr), gerr.size(), g.Width(), g.Height(),
                                                      g.Data(), g.Pixels().size(), diffSaved, out, room);
        });
        ++n;
        if (!SameTextShown(GoldenText(gwant), ggot, "image golden", i)) ++bad;
    }
    ReportCount("ppm files", n, bad);
    std::printf("ppm files read: %d\n", read);

    bad = 0;
    n = 0;
    for (int i = 0; i < 20000; ++i, ++n) {
        const std::string p = Pick(rnd, {"a.ppm", "A.PPM", "dir.ppm/x", "x.ppmx", ".ppm", "ppm", "a.b.Ppm", "", "a.png"});
        const std::string e = Pick(rnd, {".ppm", ".png"});
        const bool want = HasExtension(p, e.c_str());
        const bool got = okay_debug_regression_has_extension(CBytes(p), p.size(), CBytes(e), e.size());
        if (!SameIntShown(want, got, "extension", i)) ++bad;
    }
    ReportCount("extensions", n, bad);

    if (TimingWanted()) {
        std::string e, a;
        for (int k = 0; k < 400; ++k) e += "pos=" + std::to_string(k) + ".125, rot=0.5 Cube" + std::to_string(k) + "\n";
        a = e;
        a[a.size() / 2] = '7';
        TextGoldenOptions o;
        o.numberTolerance = 0.01;
        const double c = BestSeconds([&] { for (int k = 0; k < 20; ++k) (void)CompareText(a, e, o); });
        std::string room(1 << 16, '\0');
        const double s = BestSeconds([&] {
            for (int k = 0; k < 20; ++k)
                okay_debug_regression_text(CBytes(a), a.size(), CBytes(e), e.size(), true, true, true, 0.01, 0.0, 10,
                                           reinterpret_cast<uint8_t*>(&room[0]), room.size());
        });
        TimingLine("text 400 lines", c, s, 20, "compare");
        const Image ia = RandomImage(rnd, 256, 256), ib = NearImage(rnd, ia);
        std::string big(256 * 256 * 4 + 4096, '\0');
        const double ci = BestSeconds([&] { for (int k = 0; k < 5; ++k) (void)CompareImages(ia, ib); });
        const double si = BestSeconds([&] {
            for (int k = 0; k < 5; ++k)
                okay_debug_regression_images(256, 256, ia.Data(), ia.Pixels().size(), 256, 256, ib.Data(), ib.Pixels().size(), 0,
                                             0.0, 0, false, reinterpret_cast<uint8_t*>(&big[0]), big.size());
        });
        TimingLine("image 256x256", ci, si, 5, "compare");
    }
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::printf("%s\n", DifferTotal() == 0 ? "identical" : "DIFFERENT");
    return DifferTotal() == 0 ? 0 : 1;
}
