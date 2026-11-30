// okay-game-installer: the editor's installer builder (GameInstaller.hpp) on the command line, with the engine's PNG decoder
// and DEFLATE encoder, exactly as the editor's File > Game Installer... window calls it. The end-to-end test uses it; a game's
// own build script can too. No Python at run time. Our own code.
//
//   okay-game-installer build --settings <installer.json> --export <exported game> --installer <OkayInstaller program>
//                             --out <folder> [--project <folder>]
//   okay-game-installer check-image <file.png> [logo|background]
//
// Exit codes: 0 built (or the picture is fine), 2 the command line is wrong, 3 refused (the reason is printed).
#include <cstdio>
#include <string>
#include <vector>

#include "okay/Core/ImageDecode.hpp"
#include "okay/Core/ImageWrite.hpp"
#include "okayinstall/Durable.hpp"
#include "okayinstall/app/GameInstaller.hpp"

using namespace okayinstall;
using namespace okayinstall::app;

namespace {

int Usage() {
    std::fprintf(stderr,
                 "okay-game-installer build --settings <installer.json> --export <folder> --installer <program> --out <folder> [--project <folder>]\n"
                 "okay-game-installer check-image <file.png> [logo|background]\n");
    return 2;
}

bool EngineCheck(const std::vector<std::uint8_t>& png, std::string& err) {
    if (okay::DetectImageFormat(png.data(), png.size()) != okay::ImageFormat::PNG) { err = "not a PNG file"; return false; }
    okay::DecodedImage img;
    return okay::DecodeImage(png.data(), png.size(), img, &err);
}

}  // namespace

int main(int argc, char** argv) {
    std::vector<std::string> a(argv + 1, argv + argc);
    if (a.empty()) return Usage();
    if (a[0] == "check-image") {
        if (a.size() < 2) return Usage();
        std::string text, err;
        if (!ReadSmallFile(fs::u8path(a[1]), text, kMaxBrandPngBytes, err)) { std::printf("refused: %s\n", err.c_str()); return 3; }
        const std::vector<std::uint8_t> bytes(text.begin(), text.end());
        const bool bg = a.size() > 2 && a[2] == "background";
        if (!CheckBrandPng(bytes, bg ? kMaxBackgroundSide : kMaxLogoSide, bg ? "The background picture" : "The logo", err) || !EngineCheck(bytes, err)) {
            std::printf("refused: %s\n", err.c_str());
            return 3;
        }
        std::printf("ok\n");
        return 0;
    }
    if (a[0] != "build") return Usage();
    GameBuildInput in;
    std::string settingsFile;
    for (std::size_t i = 1; i + 1 < a.size(); i += 2) {
        const std::string& k = a[i];
        const fs::path v = fs::u8path(a[i + 1]);
        if (k == "--settings") settingsFile = a[i + 1];
        else if (k == "--export") in.exportDir = v;
        else if (k == "--installer") in.installerProgram = v;
        else if (k == "--out") in.outDir = v;
        else if (k == "--project") in.projectDir = v;
        else return Usage();
    }
    if ((a.size() - 1) % 2 != 0 || settingsFile.empty() || in.exportDir.empty() || in.installerProgram.empty() || in.outDir.empty()) return Usage();
    std::string text, err;
    if (!ReadSmallFile(fs::u8path(settingsFile), text, 1u << 20, err) || !ParseGameInstallerSettings(text, in.settings, err)) {
        std::printf("refused: %s\n", err.c_str());
        return 3;
    }
    in.checkImage = EngineCheck;
    in.compress = [](const std::uint8_t* d, std::size_t n) { return okay::ImageWrite::Deflate(d, n); };
    GameBuildResult r;
    if (!BuildGameInstaller(in, r)) {
        std::printf("refused: %s\n", r.error.c_str());
        return 3;
    }
    for (const std::string& n : r.notes) std::printf("%s\n", n.c_str());
    std::printf("manifest sha256 %s, %zu files, %zu components\n", r.manifestSha256.c_str(), r.manifest.files.size(), r.manifest.components.size());
    return 0;
}
