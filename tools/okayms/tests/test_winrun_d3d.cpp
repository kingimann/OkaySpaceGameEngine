// okay-winrun (tools/okaywinrun) with MinGW programs that use its own shader compiler (D3DCompile, hlsl.cpp) and
// D3D12SerializeRootSignature (d3d12.cpp). Wine is the judge, used as a black box:
//   1. tests/winrun_d3d/compile.c under okay-winrun: every case of cases.h compiles for shader models 4.0, 5.0 and 5.1,
//      the blob object behaves, and the documented failures fail (every check must pass). Under Wine it writes Wine's
//      own blobs of the same cases (Wine 9.0's compiler has no shader model 5.1).
//   2. tests/winrun_d3d/draw.c under Wine on Xvfb: Wine's Direct3D 11 draws each case once with okay-winrun's blobs and
//      once with Wine's, for shader model 4.0 and for 5.0; every pixel must be the same (within 1e-4). Two cases Wine's
//      compiler cannot compile are compared with values this test works out itself: "trig" (acos, asin, atan, atan2,
//      within 1e-4 of <cmath>) and "overload" (functions overloaded by argument type).
//   3. tests/winrun_d3d/reflect.c under Wine: D3DReflect reads okay-winrun's blobs (4.0 and 5.0) and gives the same
//      bindings, constant buffer layouts (struct members too) and signatures as for Wine's blobs.
//   4. Shader model 5.1: Wine's D3DDisassemble reads every 5.1 blob, and its instructions are those of the 5.0 blob of
//      the same text once 5.1's operand forms (range ID and register, register spaces) are written the 5.0 way.
//   5. tests/winrun_d3d/rootsig.c under okay-winrun and under Wine: the same output, byte for byte (the serialized
//      root signatures, their containers' checksums included).
//   6. The engine's own shaders (tests/winrun_d3d/engine.cpp, built with the engine's headers and OkayShader.cpp):
//      every shader the engine compiles at run time compiles with okay-winrun's compiler; Wine's Direct3D 11 draws
//      each pair from okay-winrun's blobs and from Wine's blobs of the same text (adapted only as engine.cpp says) with
//      the same pixels; the custom-surface variants (Wine's compiler has no overloads) must be accepted and drawn; the
//      Direct3D 12 renderer's vs_5_1 / ps_5_1 blobs pass the 5.1 check of part 4.
// The Wine runs use the suite's Wine prefix. draw.c runs in a Wine virtual desktop of its own (explorer /desktop=...),
// made with this test's X display: the prefix's ordinary desktop may have been started by another Wine program without
// a display, and Direct3D then finds no device. Nothing of other Wine programs is stopped. Without MinGW the test is skipped; without
// Wine or Xvfb only okay-winrun's own checks run.
#include "check.hpp"
#include "winrun_check.hpp"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <regex>
#include <sstream>
#include <string>
#include <stdlib.h>
#include <unistd.h>
#include <vector>

using namespace okayms_test;

namespace {

// OKAYMS_D3D_DIR and OKAYMS_WINEPREFIX move the work folder and the Wine prefix (a developer running this test alone
// while the suite runs elsewhere).
const std::string kDir = std::getenv("OKAYMS_D3D_DIR") ? std::getenv("OKAYMS_D3D_DIR") : "/tmp/okayms-winrun-d3d";

// FONTCONFIG_FILE is dropped: a suite run with an empty font configuration (to keep fontconfig quiet) left Wine with no
// fonts at all (Ubuntu's Wine ships none of its own), and the console window that `cmd /c` opens in the virtual desktop
// then divided by a zero character size, crashed and restarted until the X server had no clients left; nothing was
// drawn and 22 checks failed (Round 46).
std::string WineEnv(const std::string& disp) {
    const char* home = std::getenv("HOME");
    const char* prefix = std::getenv("OKAYMS_WINEPREFIX");
    return "env -u TMPDIR -u FONTCONFIG_FILE WINEDEBUG=-all WINEPREFIX=" + (prefix ? std::string(prefix) : std::string(home ? home : "/root") + "/.okayms-wine") +
           " DISPLAY=" + disp;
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

// The largest difference between two cases' pixels (1e9 when one is missing or the sizes differ).
double Worst(const std::map<std::string, std::vector<double>>& a, const std::map<std::string, std::vector<double>>& b, const std::string& k) {
    auto i = a.find(k), j = b.find(k);
    if (i == a.end() || j == b.end() || i->second.size() != j->second.size() || i->second.empty()) return 1e9;
    double w = 0;
    for (size_t n = 0; n < i->second.size(); ++n) w = std::max(w, std::fabs(i->second[n] - j->second[n]));
    return w;
}

// A disassembly's instruction lines; for shader model 5.1, written the 5.0 way: "cb0[0:0][96], ..., space=0" is
// "cb0[96], ...", "cb0[0][14]" is "cb0[14]", "t1[1]" is "t1" (the range ID drops, the register stays).
std::vector<std::string> Instructions(const std::string& text, bool sm51) {
    static const std::regex space(", space=[0-9]+"), range("\\b(cb|t|s)[0-9]+\\[([0-9]+):[0-9]+\\]"),
        cb("\\bcb[0-9]+\\[([0-9]+)\\]\\["), res("\\b(t|s)[0-9]+\\[([0-9]+)\\]");
    std::vector<std::string> out;
    std::istringstream in(text);
    for (std::string l; std::getline(in, l);) {
        if (l.compare(0, 3, "vs_") == 0 || l.compare(0, 3, "ps_") == 0) continue;
        if (sm51) {
            l = std::regex_replace(l, space, "");
            l = std::regex_replace(l, range, "$1$2");
            l = std::regex_replace(l, cb, "cb$1[");
            l = std::regex_replace(l, res, "$1$2");
        }
        out.push_back(l);
    }
    return out;
}

}  // namespace

int main(int argc, char** argv) {
    char real[PATH_MAX];
    // The repository's root, absolute, with Wine's drive letter (Z: is the whole Linux tree, under Wine and okay-winrun).
    const std::string root = std::string("Z:") + (realpath(argc > 1 ? argv[1] : "../..", real) ? real : "/");
    const std::string srcRoot = root.substr(2);
    Tally tally;
    std::string runner;
    if (!StartWinrunTest(tally, "okay-winrun: its own HLSL compiler (D3DCompile) and D3D12SerializeRootSignature", kDir, runner))
        return tally.finish(0);
    int tests = 0;
    const std::string libs = " -ld3dcompiler_47 -ld3d11 -ld3d12 -luuid -ldxguid 2>>" + kDir + "/build.log";
    for (const char* p : {"compile", "draw", "reflect", "rootsig"})
        CHECK(tally, Shell("x86_64-w64-mingw32-gcc -w -o " + kDir + "/" + p + ".exe tests/winrun_d3d/" + p + ".c" + libs) == 0);
    CHECK(tally, Shell("x86_64-w64-mingw32-g++ -std=c++17 -O1 -w -DNOMINMAX -I " + srcRoot + "/engine/include -I " + srcRoot +
                       "/engine/src -o " + kDir + "/engine.exe tests/winrun_d3d/engine.cpp " + srcRoot +
                       "/engine/src/Render/OkayShader.cpp -static" + libs) == 0);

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

    // Wine's own blobs of the same cases (its compiler's message format differs from Microsoft's, and it has no shader
    // model 5.1, so its exit code is not checked; the blobs are).
    Shell("cd " + kDir + " && " + env + " timeout 600 " + wine + " compile.exe wine >compile.wine.out 2>compile.wine.err");

    // The cases Wine's compiler cannot compile.
    const std::vector<std::string> ownOnly = {"overload", "trig"};

    // 2. Wine's Direct3D 11 draws both, for shader models 4.0 and 5.0.
    for (const char* model : {"", "5"}) {
        ++tests;
        const std::string w5 = std::string("wine") + model, o5 = std::string("own") + model;
        draw(w5);
        draw(o5);
        const std::string wineDraw = Slurp(kDir + "/draw." + w5 + ".out"), ownDraw = Slurp(kDir + "/draw." + o5 + ".out");
        if (wineDraw.find("no device") != std::string::npos || wineDraw.empty()) {
            std::printf("Wine's Direct3D 11 has no device here: drawing not compared (%s)\n", wineDraw.c_str());
            continue;
        }
        const auto w = Pixels(wineDraw), o = Pixels(ownDraw);
        CHECK(tally, w.size() == 17);  // every case but "trig" and "overload"
        // trig: float4(acos(x) / 4, asin(y) / 4 + 0.5, atan(3x) / 4 + 0.5, atan2(y, x) / 10 + 0.5); overload:
        // float4(0.75 u, 0.75 v, 0.5 u, 0.3); at each pixel centre (u, v) = ((px + 0.5) / 8, (py + 0.5) / 8).
        for (const std::string& name : ownOnly) {
            auto it = o.find(name);
            double worst = it == o.end() || it->second.size() != 256 ? 1e9 : 0;
            for (int py = 0; worst < 1e9 && py < 8; ++py)
                for (int px = 0; px < 8; ++px) {
                    const double u = (px + 0.5) / 8, v = (py + 0.5) / 8, x = u * 2 - 1, y = v * 2 - 1;
                    const double trig[4] = {std::acos(x) / 4, std::asin(y) / 4 + 0.5, std::atan(3 * x) / 4 + 0.5, std::atan2(y, x) / 10 + 0.5};
                    const double over[4] = {0.75 * u, 0.75 * v, 0.5 * u, 0.3};
                    for (int c = 0; c < 4; ++c)
                        worst = std::max(worst, std::fabs(it->second[(py * 8 + px) * 4 + c] - (name == "trig" ? trig[c] : over[c])));
                }
            CHECK(tally, worst <= 1e-4);
            std::printf("draw.c %s: \"%s\" within %g of the values worked out here (allowed 1e-4)\n", o5.c_str(), name.c_str(), worst);
        }
        int same = 0;
        for (const auto& kv : w) {
            const double worst = Worst(w, o, kv.first);
            const bool ok = kv.second.size() == 256 && worst <= 1e-4;
            CHECK(tally, ok);
            same += ok;
            if (!ok) std::fprintf(stderr, "  %s %s: okay-winrun's blobs draw differently (largest difference %g)\n", o5.c_str(), kv.first.c_str(), worst);
        }
        std::printf("draw.c %s: %d of %zu cases draw the same pixels from okay-winrun's blobs as from Wine's\n", o5.c_str(), same, w.size());
        if (ownDraw.find("refused") != std::string::npos) std::fprintf(stderr, "%s", ownDraw.c_str());
    }

    // 3. D3DReflect on both, shader models 4.0 and 5.0.
    for (const char* model : {"", "5"}) {
        ++tests;
        std::string ownFiles, wineFiles;
        for (const char* c : {"position", "interpolate", "cbuffer", "texture", "math", "control", "matrix", "structs", "texload", "switchcase",
                              "arrays", "vsarray", "cbstruct", "texkinds", "texquery", "include", "globals"}) {
            for (const char* st : {"vs", "ps"}) {
                ownFiles += std::string(" ") + c + ".own" + model + "." + st;
                wineFiles += std::string(" ") + c + ".wine" + model + "." + st;
            }
        }
        const int ro = Shell("cd " + kDir + " && " + env + " timeout 300 " + wine + " reflect.exe" + ownFiles + " >reflect.own.out 2>/dev/null");
        Shell("cd " + kDir + " && " + env + " timeout 300 " + wine + " reflect.exe" + wineFiles + " >reflect.wine.out 2>/dev/null");
        const std::string a = Replace(Slurp(kDir + "/reflect.own.out"), std::string(".own") + model + ".", "."),
                          b = Replace(Slurp(kDir + "/reflect.wine.out"), std::string(".wine") + model + ".", ".");
        CHECK(tally, ro == 0);
        CHECK(tally, !a.empty() && a == b);
        std::printf("reflect.c (model %s): D3DReflect of okay-winrun's blobs %s Wine's\n", *model ? "5.0" : "4.0",
                    !a.empty() && a == b ? "is the same as for" : "DIFFERS from");
    }

    // 4. Shader model 5.1 against 5.0, through Wine's disassembler (the engine's Direct3D 12 blobs are checked in 6).
    auto check51 = [&](const std::string& f51, const std::string& f50) {
        const std::string d51 = kDir + "/" + f51 + ".dis", d50 = kDir + "/" + f50 + ".dis";
        Shell("cd " + kDir + " && " + env + " timeout 120 " + wine + " engine.exe dis " + f51 + " >" + d51 + " 2>/dev/null");
        Shell("cd " + kDir + " && " + env + " timeout 120 " + wine + " engine.exe dis " + f50 + " >" + d50 + " 2>/dev/null");
        const std::string t51 = Slurp(d51);
        const bool ok = t51.find("failed") == std::string::npos && t51.find("_5_1") != std::string::npos &&
                        Instructions(t51, true) == Instructions(Slurp(d50), false) && Instructions(t51, true).size() > 2;
        if (!ok) std::fprintf(stderr, "  %s: its 5.1 code is not its 5.0 code\n", f51.c_str());
        return ok;
    };
    {
        ++tests;
        int same = 0, n = 0;
        for (const char* c : {"position", "interpolate", "cbuffer", "texture", "math", "control", "matrix", "structs", "texload", "switchcase",
                              "arrays", "vsarray", "cbstruct", "texkinds", "texquery", "include", "overload", "globals", "trig"})
            for (const char* st : {"vs", "ps"}) {
                ++n;
                same += check51(std::string(c) + ".own51." + st, std::string(c) + ".own5." + st);
            }
        CHECK(tally, same == n);
        std::printf("shader model 5.1: %d of %d blobs read by Wine's disassembler, the same code as their 5.0 blobs\n", same, n);
    }

    // 5. Root signatures, byte for byte.
    ++tests;
    {
        const int ro = Shell("cd " + kDir + " && timeout 60 " + runner + " rootsig.exe >rootsig.own.out 2>&1");
        Shell("cd " + kDir + " && " + env + " timeout 120 " + wine + " rootsig.exe >rootsig.wine.out 2>/dev/null");
        const std::string a = Slurp(kDir + "/rootsig.own.out"), b = Slurp(kDir + "/rootsig.wine.out");
        CHECK(tally, ro == 0);
        CHECK(tally, a.find("full: hr 00000000") != std::string::npos && a == b);
        std::printf("rootsig.c: %s Wine's output\n", a == b ? "same as" : "DIFFERS from");
    }

    // 6. The engine's own shaders.
    ++tests;
    {
        const int ec = Shell("cd " + kDir + " && timeout 600 " + runner + " engine.exe compile own " + root + " >engine.own.out 2>engine.own.err");
        const std::string eo = Slurp(kDir + "/engine.own.out");
        CHECK(tally, ec == 0);
        std::printf("engine.cpp under okay-winrun: %s", eo.empty() ? "(no output)\n" : eo.substr(eo.rfind('\n', eo.size() - 2) + 1).c_str());
        if (ec != 0) std::fprintf(stderr, "%s%s", eo.c_str(), Slurp(kDir + "/engine.own.err").c_str());
        Shell("cd " + kDir + " && " + env + " timeout 900 " + wine + " engine.exe compile wine " + root + " >engine.wine.out 2>engine.wine.err");
        for (const char* tag : {"own", "wine"})
            Shell("cd " + kDir + " && " + env + " timeout 600 " + wine + " explorer /desktop=okayms-d3d,640x480 cmd /c \"engine.exe draw " + tag +
                  " > enginedraw." + tag + ".out\" 2>/dev/null");
        const auto o = Pixels(Slurp(kDir + "/enginedraw.own.out")), w = Pixels(Slurp(kDir + "/enginedraw.wine.out"));
        CHECK(tally, o.size() == 11);   // the post chain and the RHI bloom are rhi::PostChain programs since round 4 (not compiled here)
        CHECK(tally, w.size() == 8);   // all but the three custom surfaces
        int same = 0;
        double worstAll = 0;
        for (const auto& kv : w) {
            const double worst = Worst(w, o, kv.first);
            const bool ok = kv.second.size() == 256 && worst <= 1e-4;
            CHECK(tally, ok);
            same += ok;
            worstAll = std::max(worstAll, worst);
            if (!ok) std::fprintf(stderr, "  engine %s: okay-winrun's blobs draw differently (largest difference %g)\n", kv.first.c_str(), worst);
        }
        std::printf("engine shaders: %d of %zu pairs draw the same pixels from okay-winrun's blobs as from Wine's (largest difference %g)\n",
                    same, w.size(), worstAll);
        int custom = 0;
        for (const char* n : {"custom_dissolve", "custom_lava", "custom_rim_glow"}) custom += o.count(n) && o.at(n).size() == 256;
        CHECK(tally, custom == 3);
        std::printf("engine shaders: %d of 3 custom-surface variants accepted and drawn by Wine's Direct3D 11 (not compared: Wine's compiler has no overloads)\n", custom);
        int ok51 = check51("d3d12_main.own51.vs", "d3d12_main.own.vs") + check51("d3d12_main.own51.ps", "d3d12_main.own.ps") +
                   check51("d3d12_depth.own51.vs", "d3d12_depth.own.vs");
        CHECK(tally, ok51 == 3);
        std::printf("engine shaders: %d of 3 Direct3D 12 blobs (vs_5_1 / ps_5_1) are their 5.0 code in 5.1 form\n", ok51);
    }
    StopXvfb(kDir);
    return tally.finish(tests);
}
