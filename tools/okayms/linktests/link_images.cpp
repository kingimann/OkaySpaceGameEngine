// Link-and-run test of the engine's image code (Round 40): engine/src/Core/ImageWrite.cpp (CRC-32, Adler-32, the
// deflate compressor and the PNG writer) and the image readers engine/src/Core/ImageDecode.cpp, ImageDecodeJpeg.cpp,
// ImageDecodeSvg.cpp and ImageDecodeWebp.cpp (inflate, PNG, BMP, TGA, PNM, the SVG rasterizer), each compiled by
// okay-cl into an object of its own and linked with this test. The test makes its inputs itself (the BMP, TGA and PNM
// bytes are written here from the formats' published layouts), round-trips data through the compressor and the PNG
// writer, and prints checksums of what it decoded. Built by okay-cl (/O0 /O1 /O2) and by MinGW g++, run under Wine; the
// exit code and the printed text must be the same.
#include "mini.hpp"
#include "okay/Core/ImageDecode.hpp"
#include "okay/Core/ImageWrite.hpp"
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

using namespace okay;

namespace {
std::vector<std::uint8_t> Bytes(const char* text) {
    return std::vector<std::uint8_t>(text, text + std::strlen(text));
}
std::uint32_t Crc(const std::vector<std::uint8_t>& v) { return ImageWrite::Crc32(v.data(), v.size()); }
// A repeatable byte pattern (a linear congruential sequence; the constants are the usual 32-bit ones).
std::vector<std::uint8_t> Noise(std::size_t n, std::uint32_t seed, int spread) {
    std::vector<std::uint8_t> out(n);
    for (std::size_t i = 0; i < n; ++i) {
        seed = seed * 1664525u + 1013904223u;
        out[i] = static_cast<std::uint8_t>((seed >> 24) % static_cast<std::uint32_t>(spread));
    }
    return out;
}
void Put16(std::vector<std::uint8_t>& v, unsigned x) {
    v.push_back(static_cast<std::uint8_t>(x));
    v.push_back(static_cast<std::uint8_t>(x >> 8));
}
void Put32(std::vector<std::uint8_t>& v, unsigned x) {
    Put16(v, x & 0xFFFFu);
    Put16(v, x >> 16);
}
void ShowImage(const char* what, bool ok, const DecodedImage& img) {
    std::printf("%s ok %d size %dx%d bytes %d crc %08x\n", what, ok ? 1 : 0, img.width, img.height,
                static_cast<int>(img.rgba.size()), static_cast<unsigned>(Crc(img.rgba)));
}

void TestChecksums() {
    RUN_SUITE("checksums");
    const std::vector<std::uint8_t> digits = Bytes("123456789");
    const std::uint32_t crc = ImageWrite::Crc32(digits.data(), digits.size());
    const std::vector<std::uint8_t> wiki = Bytes("Wikipedia");
    const std::uint32_t adler = ImageWrite::Adler32(wiki.data(), wiki.size());
    std::printf("crc32 %08x adler32 %08x\n", static_cast<unsigned>(crc), static_cast<unsigned>(adler));
    CHECK(crc == 0xCBF43926u);    // the CRC-32 check value (ISO 3309 / ITU-T V.42 polynomial)
    CHECK(adler == 0x11E60398u);  // RFC 1950's Adler-32 of "Wikipedia"
    // Running in two parts gives the same value.
    CHECK(ImageWrite::Crc32(digits.data() + 4, 5, ImageWrite::Crc32(digits.data(), 4)) == crc);
}

void TestDeflate() {
    RUN_SUITE("deflate");
    std::vector<std::vector<std::uint8_t>> inputs;
    inputs.push_back({});
    inputs.push_back(Bytes("a"));
    inputs.push_back(std::vector<std::uint8_t>(3000, 0));
    std::string text;
    for (int i = 0; i < 60; ++i) text += "the quick brown fox jumps over the lazy dog " + std::to_string(i * 7) + "\n";
    inputs.push_back(Bytes(text.c_str()));
    inputs.push_back(Noise(5000, 7, 256));
    inputs.push_back(Noise(70000, 99, 4));
    for (std::size_t k = 0; k < inputs.size(); ++k) {
        const std::vector<std::uint8_t>& in = inputs[k];
        const std::vector<std::uint8_t> raw = ImageWrite::Deflate(in.data(), in.size());
        std::vector<std::uint8_t> back;
        const bool ok = Inflate(raw.data(), raw.size(), false, back);
        const std::vector<std::uint8_t> z = ImageWrite::ZlibCompress(in.data(), in.size());
        std::vector<std::uint8_t> zback;
        const bool zok = Inflate(z.data(), z.size(), true, zback);
        // The compressed sizes are not printed: the compressor builds its Huffman trees with std::make_heap and
        // std::pop_heap, and which of two equal weights comes out first is not specified ([alg.heap.operations]), so
        // okay-ms's <algorithm> and libstdc++ build different (equally short) trees and the headers can differ by a byte.
        std::printf("input %d bytes %d crc %08x back %d %d crc %08x\n", static_cast<int>(k), static_cast<int>(in.size()),
                    static_cast<unsigned>(Crc(in)), ok ? 1 : 0, zok ? 1 : 0, static_cast<unsigned>(Crc(back)));
        CHECK(ok && back == in);
        CHECK(zok && zback == in);
        CHECK(raw.size() <= in.size() + 5 * (in.size() / 65535 + 1) && z.size() == raw.size() + 6);
    }
    // A stored block written by hand (RFC 1951 3.2.4: BFINAL 1, BTYPE 00, LEN and its complement, the bytes).
    const std::uint8_t stored[] = {0x01, 0x03, 0x00, 0xFC, 0xFF, 'x', 'y', 'z'};
    std::vector<std::uint8_t> out;
    CHECK(Inflate(stored, sizeof(stored), false, out) && out.size() == 3 && out[2] == 'z');
    // A truncated stream is refused.
    std::vector<std::uint8_t> bad;
    const std::vector<std::uint8_t> raw = ImageWrite::Deflate(inputs[3].data(), inputs[3].size());
    CHECK(!Inflate(raw.data(), raw.size() / 2, false, bad));
}

void TestPng() {
    RUN_SUITE("png");
    const int sizes[][3] = {{3, 2, 3}, {4, 3, 4}, {5, 1, 1}, {2, 2, 2}, {17, 9, 4}};
    for (const auto& s : sizes) {
        const int w = s[0], h = s[1], c = s[2];
        const std::vector<std::uint8_t> px = Noise(static_cast<std::size_t>(w * h * c), static_cast<std::uint32_t>(w * 31 + c), 256);
        const std::vector<std::uint8_t> png = ImageWrite::EncodePNG(w, h, c, px.data());
        DecodedImage img;
        std::string error;
        const bool ok = DecodeImage(png.data(), png.size(), img, &error);
        int fw = 0, fh = 0;
        ImageFormat fmt = ImageFormat::Unknown;
        const bool info = GetImageInfo(png.data(), png.size(), &fw, &fh, &fmt);
        std::printf("png %dx%d c%d ", w, h, c);  // (the file's bytes hold a deflate stream: see TestDeflate)
        ShowImage("decoded", ok, img);
        CHECK(ok && img.width == w && img.height == h && info && fw == w && fh == h && fmt == ImageFormat::PNG);
        bool same = ok && img.rgba.size() == static_cast<std::size_t>(w * h * 4);
        for (int i = 0; same && i < w * h; ++i) {
            const std::uint8_t* d = &img.rgba[static_cast<std::size_t>(i * 4)];
            const std::uint8_t* p = &px[static_cast<std::size_t>(i * c)];
            if (c == 1) same = d[0] == p[0] && d[1] == p[0] && d[2] == p[0] && d[3] == 255;
            else if (c == 2) same = d[0] == p[0] && d[3] == p[1];
            else if (c == 3) same = d[0] == p[0] && d[1] == p[1] && d[2] == p[2] && d[3] == 255;
            else same = std::memcmp(d, p, 4) == 0;
        }
        CHECK(same);
    }
}

void TestBmpTga() {
    RUN_SUITE("bmp and tga");
    // A 3x2 BMP, 24 bits per pixel, bottom row first, each row padded to 4 bytes (BITMAPFILEHEADER + BITMAPINFOHEADER).
    std::vector<std::uint8_t> bmp;
    const int w = 3, h = 2, row = (w * 3 + 3) / 4 * 4;
    bmp.push_back('B');
    bmp.push_back('M');
    Put32(bmp, static_cast<unsigned>(54 + row * h));
    Put32(bmp, 0);
    Put32(bmp, 54);
    Put32(bmp, 40);
    Put32(bmp, static_cast<unsigned>(w));
    Put32(bmp, static_cast<unsigned>(h));
    Put16(bmp, 1);
    Put16(bmp, 24);
    for (int i = 0; i < 6; ++i) Put32(bmp, 0);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            bmp.push_back(static_cast<std::uint8_t>(x * 40));        // blue
            bmp.push_back(static_cast<std::uint8_t>(y * 100 + 5));   // green
            bmp.push_back(static_cast<std::uint8_t>(200 + x + y));   // red
        }
        for (int p = w * 3; p < row; ++p) bmp.push_back(0);
    }
    DecodedImage img;
    bool ok = DecodeImage(bmp.data(), bmp.size(), img);
    ShowImage("bmp", ok, img);
    CHECK(ok && img.width == 3 && img.height == 2 && DetectImageFormat(bmp.data(), bmp.size()) == ImageFormat::BMP);
    // The top row of the image is the file's last row (y = 1): red 201, green 105, blue 0 at x = 0.
    CHECK(ok && img.rgba[0] == 201 && img.rgba[1] == 105 && img.rgba[2] == 0 && img.rgba[3] == 255);
    // A 2x2 TGA, image type 2 (uncompressed true colour), 32 bits, origin at the top left (descriptor bit 5).
    std::vector<std::uint8_t> tga = {0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 2, 0, 32, 0x28};
    for (int i = 0; i < 4; ++i) {
        tga.push_back(static_cast<std::uint8_t>(10 + i));   // blue
        tga.push_back(static_cast<std::uint8_t>(20 + i));   // green
        tga.push_back(static_cast<std::uint8_t>(30 + i));   // red
        tga.push_back(static_cast<std::uint8_t>(250 - i));  // alpha
    }
    DecodedImage timg;
    ok = DecodeImage(tga.data(), tga.size(), timg);
    ShowImage("tga", ok, timg);
    CHECK(ok && timg.width == 2 && timg.rgba[0] == 30 && timg.rgba[1] == 20 && timg.rgba[2] == 10 && timg.rgba[3] == 250);
}

void TestPnm() {
    RUN_SUITE("pnm");
    const char* p3 = "P3\n# a comment\n3 2\n255\n255 0 0  0 255 0  0 0 255\n1 2 3  4 5 6  7 8 9\n";
    const std::vector<std::uint8_t> a = Bytes(p3);
    DecodedImage img;
    bool ok = DecodePnm(a.data(), a.size(), img);
    ShowImage("p3", ok, img);
    CHECK(ok && img.width == 3 && img.height == 2 && img.rgba[4] == 0 && img.rgba[5] == 255 && img.rgba[20] == 7);
    std::vector<std::uint8_t> p5 = Bytes("P5 4 1 15\n");
    for (int i = 0; i < 4; ++i) p5.push_back(static_cast<std::uint8_t>(i * 5));
    ok = DecodePnm(p5.data(), p5.size(), img);
    ShowImage("p5", ok, img);
    CHECK(ok && img.width == 4 && img.rgba[4] == 85 && img.rgba[12] == 255);  // 5 of 15 is 85 of 255
}

void TestSvg() {
    RUN_SUITE("svg");
    const char* shapes[] = {
        "<svg xmlns='http://www.w3.org/2000/svg' width='16' height='16'><rect x='2' y='3' width='9' height='7' fill='#ff8000'/></svg>",
        "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 10 10'><circle cx='5' cy='5' r='3.5' fill='blue' opacity='0.5'/></svg>",
        "<svg xmlns='http://www.w3.org/2000/svg' width='12' height='12'><path d='M1 1 L11 2 L6 11 Z' fill='rgb(10,200,30)' stroke='black' stroke-width='1'/></svg>",
    };
    int n = 0;
    for (const char* s : shapes) {
        const std::vector<std::uint8_t> text = Bytes(s);
        DecodedImage img;
        std::string error;
        const bool ok = RasterizeSvg(text.data(), text.size(), 16, 16, img, &error);
        long long sum = 0;
        for (std::uint8_t b : img.rgba) sum += b;
        std::printf("svg %d ok %d %dx%d sum %lld crc %08x\n", n++, ok ? 1 : 0, img.width, img.height, sum,
                    static_cast<unsigned>(Crc(img.rgba)));
        CHECK(ok && img.width == 16 && img.height == 16 && sum > 0);
    }
}
}  // namespace

int main() {
    TestChecksums();
    TestDeflate();
    TestPng();
    TestBmpTga();
    TestPnm();
    TestSvg();
    TEST_MAIN_RESULT();
}
