// A comparative port (docs/scripting/okayscript_systems_design.md section 59): PNG row filtering (okay::png in
// engine/include/okay/Core/PngFilter.hpp: FilterRowsCpp and UnfilterRowCpp) against its OkayScript port
// (okayscript/engine/core/png_filter.okay), through the engine's own dispatch (OKAY_OKAYSCRIPT_PNG_FILTER defined:
// FilterRows, UnfilterRow and EncodePNG call the port). Images of 1 to 4 channels, sizes from 1x1 up, noise,
// gradients, flat areas and stripes (each filter wins somewhere): the filtered rows and the whole PNG files must be the
// same bytes; then every row unfiltered with each filter number 0 to 5 (5 is refused) from random bytes must be the
// same, and unfiltering the filtered rows must give the image back.
// With OKAY_INTEROP_TIMING=1 it also times both. Our own code.
#define OKAY_OKAYSCRIPT_PNG_FILTER 1
#include "c_abi.hpp"
#define OKAY_OKAYSCRIPT_CALL OKAY_C
#include "../../../../engine/src/Core/ImageWrite.cpp"   // the PNG writer (no other engine code)

#include "compare_util.hpp"

#include <cstdint>
#include <cstdio>
#include <vector>

namespace {
std::vector<uint8_t> Image(InputRandom& rnd, size_t w, size_t h, size_t bpp) {
    std::vector<uint8_t> px(w * h * bpp);
    const int style = int(rnd.Below(5));
    for (size_t y = 0; y < h; ++y)
        for (size_t x = 0; x < w; ++x)
            for (size_t c = 0; c < bpp; ++c) {
                uint8_t v;
                if (style == 0) v = uint8_t(rnd.Next() >> 56);                          // noise: None
                else if (style == 1) v = uint8_t(x * 3 + c * 40);                      // horizontal gradient: Sub
                else if (style == 2) v = uint8_t(y * 5 + c);                           // vertical gradient: Up
                else if (style == 3) v = uint8_t((x + y) * 2 + (rnd.Below(9) == 0));   // diagonal: Average, Paeth
                else v = uint8_t(((x / 4) % 2) * 200 + c);                             // stripes, flat areas
                px[(y * w + x) * bpp + c] = v;
            }
    return px;
}
}  // namespace

int main() {
    InputRandom rnd(0x510E527FADE682D1ULL);
    constexpr int kCount = 1500;
    int badRows = 0, badPng = 0, badUnfilter = 0, badBack = 0;
    for (int i = 0; i < kCount; ++i) {
        const size_t bpp = 1 + rnd.Below(4);
        const size_t w = i < 40 ? 1 + size_t(i % 8) : 1 + rnd.Below(i % 50 == 0 ? 700 : 90);
        const size_t h = i < 40 ? 1 + size_t(i / 8) : 1 + rnd.Below(i % 50 == 0 ? 500 : 60);
        const std::vector<uint8_t> px = Image(rnd, w, h, bpp);
        std::vector<uint8_t> a(h * (w * bpp + 1)), b(a.size());
        okay::png::FilterRowsCpp(px.data(), w * bpp, h, bpp, a.data());
        okay::png::FilterRows(px.data(), w * bpp, h, bpp, b.data());
        if (a != b) {
            if (badRows < 10) std::printf("  #%d (%zux%zu, %zu channels): the filtered rows differ\n", i, w, h, bpp);
            ++badRows;
        }
        // the whole file: the C++ path built by hand from the C++ parts, against EncodePNG (the port's rows)
        const std::vector<uint8_t> png = okay::ImageWrite::EncodePNG(int(w), int(h), int(bpp), px.data());
        const std::vector<uint8_t> z = okay::ImageWrite::ZlibCompress(a.data(), a.size());
        // the IDAT of the C++ rows must be what EncodePNG wrote: 8 bytes signature + 25 IHDR, then IDAT's length and type
        const bool same = png.size() == 8 + 25 + 12 + z.size() + 12 && std::equal(z.begin(), z.end(), png.begin() + 8 + 25 + 8);
        if (!same) ++badPng;
        // unfiltering: the filtered rows back to the image, and random rows with every filter number
        std::vector<uint8_t> prevRow(w * bpp, 0), back;
        for (size_t y = 0; y < h; ++y) {
            uint8_t* row = b.data() + y * (w * bpp + 1);
            if (!okay::png::UnfilterRow(row[0], row + 1, prevRow.data(), w * bpp, bpp)) ++badBack;
            back.insert(back.end(), row + 1, row + 1 + w * bpp);
            prevRow.assign(row + 1, row + 1 + w * bpp);
        }
        if (back != px) ++badBack;
        std::vector<uint8_t> up(w * bpp), r1(w * bpp);
        for (auto& v : up) v = uint8_t(rnd.Next() >> 56);
        for (auto& v : r1) v = uint8_t(rnd.Next() >> 56);
        std::vector<uint8_t> r2 = r1;
        const int ft = int(rnd.Below(6));
        const bool okA = okay::png::UnfilterRowCpp(ft, r1.data(), up.data(), r1.size(), bpp);
        const bool okB = okay::png::UnfilterRow(ft, r2.data(), up.data(), r2.size(), bpp);
        if (okA != okB || r1 != r2) ++badUnfilter;
    }
    ReportCount("png filter rows", kCount, badRows);
    ReportCount("png files", kCount, badPng);
    ReportCount("png unfilter rows", kCount, badUnfilter);
    ReportCount("png unfiltered back to the image", kCount, badBack);
    if (TimingWanted()) {
        const size_t w = 2048, h = 1024, bpp = 4;
        const std::vector<uint8_t> px = Image(rnd, w, h, bpp);
        std::vector<uint8_t> raw(h * (w * bpp + 1));
        double cpp = BestSeconds([&] { okay::png::FilterRowsCpp(px.data(), w * bpp, h, bpp, raw.data()); });
        double oks = BestSeconds([&] { okay::png::FilterRows(px.data(), w * bpp, h, bpp, raw.data()); });
        TimingLine("png filter", cpp, oks, double(px.size()), "byte");
        for (int ft = 1; ft <= 4; ++ft) {   // unfiltering one filter over the whole image, row by row
            std::vector<uint8_t> work(px);
            auto run = [&](bool cpp) {
                for (size_t y = 1; y < h; ++y) {
                    uint8_t* row = work.data() + y * w * bpp;
                    cpp ? okay::png::UnfilterRowCpp(ft, row, row - w * bpp, w * bpp, bpp) : okay::png::UnfilterRow(ft, row, row - w * bpp, w * bpp, bpp);
                }
            };
            double c = BestSeconds([&] { run(true); }), o = BestSeconds([&] { run(false); });
            const char* names[5] = {"", "png unfilter Sub", "png unfilter Up", "png unfilter Avg", "png unfilter Paeth"};
            TimingLine(names[ft], c, o, double(px.size()), "byte");
        }
    }
    std::printf("%s\n", DifferTotal() == 0 ? "png filter port: same bytes" : "png filter port: DIFFERENT");
    return DifferTotal() == 0 ? 0 : 1;
}
