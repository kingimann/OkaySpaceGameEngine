// okay-winrun (tools/okaywinrun) with MinGW programs that use its own shader compiler (D3DCompile, hlsl.cpp) and
// D3D12SerializeRootSignature (d3d12.cpp). Wine is the judge, used as a black box:
//   1. tests/winrun_d3d/compile.c under okay-winrun: every case of cases.h compiles, the blob object behaves, and the
//      documented failures fail (every check must pass). Under Wine it writes Wine's own blobs of the same cases.
//   2. tests/winrun_d3d/draw.c under Wine on Xvfb: Wine's Direct3D 11 draws each case once with okay-winrun's blobs and
//      once with Wine's; every pixel must be the same (within 1e-4). The "trig" case (acos, asin, atan, atan2: Wine's
//      compiler has none) is compared with the values this test works out with <cmath> instead.
//   3. tests/winrun_d3d/reflect.c under Wine: D3DReflect reads okay-winrun's blobs and gives the same bindings,
//      constant buffer layouts and signatures as for Wine's blobs.
//   4. tests/winrun_d3d/rootsig.c under okay-winrun and under Wine: the same output, byte for byte (the serialized
//      root signatures, their containers' checksums included).
// The Wine runs use the suite's Wine prefix. draw.c runs in a Wine virtual desktop of its own (explorer /desktop=...),
// made with this test's X display: the prefix's ordinary desktop may have been started by another Wine program without
// a display, and Direct3D then finds no device. Nothing of other Wine programs is stopped. Without MinGW the test is skipped; without
// Wine or Xvfb only okay-winrun's own checks run.
#include "check.hpp"
#include "winrun_check.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <sstream>
#include <string>
#include <unistd.h>
#include <vector>

using namespace okayms_test;

namespace {

const std::string kDir = "/tmp/okayms-winrun-d3d";

std::string WineEnv(const std::string& disp) {
    const char* home = std::getenv("HOME");
    return "env -u TMPDIR WINEDEBUG=-all WINEPREFIX=" + std::string(home ? home : "/root") + "/.okayms-wine DISPLAY=" + disp;
}

// "NAME row Y: v v v ..." lines, by case name.
std::map<std::string, std::vector<double>> Pixels(const std::string& text) {
    std::map<std::string, std::vector<double>> out;
    std::istringstream in(text);
    for (std::string line; std::getline(in, line);) {
        const size_t colon = line.find(':');
        const size_t sp = line.find(' ');
        if (colon == std::string::npos || line.find(" row ") == std::string::npos) continue;
        std::istringstream nums(line.substr(colon + 1));
        std::vector<double>& v = out[line.substr(0, sp)];
        for (double d; nums >> d;) v.push_back(d);
    }
    return out;
}

std::string Replace(std::string s, const std::string& from, const std::string& to) {
    for (size_t p = s.find(from); p != std::string::npos; p = s.find(from, p + to.size())) s.replace(p, from.size(), to);
    return s;
}

}  // namespace

int main() {
    Tally tally;
    std::string runner;
    if (!StartWinrunTest(tally, "okay-winrun: its own HLSL compiler (D3DCompile) and D3D12SerializeRootSignature", kDir, runner))
        return tally.finish(0);
    int tests = 0;
    const std::string libs = " -ld3dcompiler_47 -ld3d11 -ld3d12 -luuid -ldxguid 2>>" + kDir + "/build.log";
    for (const char* p : {"compile", "draw", "reflect", "rootsig"})
        CHECK(tally, Shell("x86_64-w64-mingw32-gcc -w -o " + kDir + "/" + p + ".exe tests/winrun_d3d/" + p + ".c" + libs) == 0);

    // 1. okay-winrun's own checks.
    ++tests;
    const int own = Shell("cd " + kDir + " && timeout 120 " + runner + " compile.exe own >compile.own.out 2>compile.own.err");
    const std::string ownOut = Slurp(kDir + "/compile.own.out");
    CHECK(tally, own == 0);
    std::printf("compile.c under okay-winrun: %s", ownOut.empty() ? "(no output)\n" : ownOut.substr(ownOut.rfind('\n', ownOut.size() - 2) + 1).c_str());
    if (own != 0) std::fprintf(stderr, "%s%s", ownOut.c_str(), Slurp(kDir + "/compile.own.err").c_str());

    const std::string wine = FindWine();
    if (wine.empty() || Shell("command -v Xvfb >/dev/null") != 0) {
        std::printf("Wine or Xvfb is not installed: only okay-winrun's own checks ran\n");
        return tally.finish(tests);
    }
    const std::string disp = StartXvfb(kDir, "640x480x24");
    const std::string env = WineEnv(disp);
    auto draw = [&](const std::string& tag) {
        Shell("cd " + kDir + " && " + env + " timeout 300 " + wine + " explorer /desktop=okayms-d3d,640x480 cmd /c \"draw.exe " + tag +
              " > draw." + tag + ".out\" 2>draw." + tag + ".err");
    };

    // Wine's own blobs of the same cases (its compiler's message format differs from Microsoft's, so its exit code is
    // not checked; the blobs are).
    Shell("cd " + kDir + " && " + env + " timeout 300 " + wine + " compile.exe wine >compile.wine.out 2>compile.wine.err");

    // 2. Wine's Direct3D 11 draws both.
    ++tests;
    draw("wine");
    draw("own");
    const std::string wineDraw = Slurp(kDir + "/draw.wine.out"), ownDraw = Slurp(kDir + "/draw.own.out");
    if (wineDraw.find("no device") != std::string::npos || wineDraw.empty()) {
        std::printf("Wine's Direct3D 11 has no device here: drawing not compared (%s)\n", wineDraw.c_str());
    } else {
        const auto w = Pixels(wineDraw), o = Pixels(ownDraw);
        CHECK(tally, w.size() == 9);  // every case but "trig"
        {
            // trig: float4(acos(x) / 4, asin(y) / 4 + 0.5, atan(3x) / 4 + 0.5, atan2(y, x) / 10 + 0.5) at each pixel centre.
            auto it = o.find("trig");
            double worst = it == o.end() || it->second.size() != 256 ? 1e9 : 0;
            for (int py = 0; worst < 1e9 && py < 8; ++py)
                for (int px = 0; px < 8; ++px) {
                    const double x = (px + 0.5) / 8 * 2 - 1, y = (py + 0.5) / 8 * 2 - 1;
                    const double want[4] = {std::acos(x) / 4, std::asin(y) / 4 + 0.5, std::atan(3 * x) / 4 + 0.5, std::atan2(y, x) / 10 + 0.5};
                    for (int c = 0; c < 4; ++c) worst = std::max(worst, std::fabs(it->second[(py * 8 + px) * 4 + c] - want[c]));
                }
            CHECK(tally, worst <= 1e-4);
            std::printf("draw.c: acos, asin, atan and atan2 within %g of <cmath> (allowed 1e-4)\n", worst);
        }
        int same = 0;
        for (const auto& kv : w) {
            auto it = o.find(kv.first);
            double worst = it == o.end() ? 1e9 : 0;
            if (it != o.end() && it->second.size() != kv.second.size()) worst = 1e9;
            for (size_t i = 0; it != o.end() && worst < 1e9 && i < kv.second.size(); ++i)
                worst = std::max(worst, std::fabs(kv.second[i] - it->second[i]));
            const bool ok = kv.second.size() == 256 && worst <= 1e-4;
            CHECK(tally, ok);
            same += ok;
            if (!ok) std::fprintf(stderr, "  %s: okay-winrun's blobs draw differently (largest difference %g)\n", kv.first.c_str(), worst);
        }
        std::printf("draw.c: %d of %zu cases draw the same pixels from okay-winrun's blobs as from Wine's\n", same, w.size());
        if (ownDraw.find("refused") != std::string::npos) std::fprintf(stderr, "%s", ownDraw.c_str());
    }

    // 3. D3DReflect on both.
    ++tests;
    {
        std::string ownFiles, wineFiles;
        for (const char* c : {"position", "interpolate", "cbuffer", "texture", "math", "control", "matrix", "structs", "texload"}) {
            ownFiles += std::string(" ") + c + ".own.vs " + c + ".own.ps";
            wineFiles += std::string(" ") + c + ".wine.vs " + c + ".wine.ps";
        }
        const int ro = Shell("cd " + kDir + " && " + env + " timeout 120 " + wine + " reflect.exe" + ownFiles + " >reflect.own.out 2>/dev/null");
        Shell("cd " + kDir + " && " + env + " timeout 120 " + wine + " reflect.exe" + wineFiles + " >reflect.wine.out 2>/dev/null");
        const std::string a = Replace(Slurp(kDir + "/reflect.own.out"), ".own.", "."), b = Replace(Slurp(kDir + "/reflect.wine.out"), ".wine.", ".");
        CHECK(tally, ro == 0);
        CHECK(tally, !a.empty() && a == b);
        std::printf("reflect.c: D3DReflect of okay-winrun's blobs %s Wine's\n", !a.empty() && a == b ? "is the same as for" : "DIFFERS from");
    }

    // 4. Root signatures, byte for byte.
    ++tests;
    {
        const int ro = Shell("cd " + kDir + " && timeout 60 " + runner + " rootsig.exe >rootsig.own.out 2>&1");
        Shell("cd " + kDir + " && " + env + " timeout 120 " + wine + " rootsig.exe >rootsig.wine.out 2>/dev/null");
        const std::string a = Slurp(kDir + "/rootsig.own.out"), b = Slurp(kDir + "/rootsig.wine.out");
        CHECK(tally, ro == 0);
        CHECK(tally, a.find("full: hr 00000000") != std::string::npos && a == b);
        std::printf("rootsig.c: %s Wine's output\n", a == b ? "same as" : "DIFFERS from");
    }
    StopXvfb(kDir);
    return tally.finish(tests);
}
