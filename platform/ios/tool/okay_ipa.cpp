// okay-ipa: packs an OkaySpace game into an iOS app (<Name>.app) and an unsigned .ipa, from the iOS player executable that
// tools/build_ios.sh builds on a Mac (a GitHub macOS runner). Runs on Linux, Windows and macOS: packing needs no Apple tool.
// The plans are IosPackage.hpp (tested in tests/test_ios.cpp); this file only reads the command line and writes the files.
// The .ipa is unsigned: a sideloading tool signs it for the phone, or tools/sign_ipa.sh signs it on a Mac with a real identity.
// Our own code (docs/platform/ios.md).
#include "IosPackage.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace okay;
using namespace okay::ios;

namespace {

int Usage() {
    std::printf(
        "okay-ipa: pack an OkaySpace game into an iOS app\n\n"
        "  okay-ipa plist [options]                                   print Info.plist\n"
        "  okay-ipa app   --exe FILE --game DIR --out DIR [options]    write <Name>.app inside DIR\n"
        "  okay-ipa ipa   --exe FILE --game DIR --out FILE.ipa [options]   write an unsigned .ipa (Payload/<Name>.app)\n\n"
        "Options: --bundle-id ID (default %s) --name \"Shown Name\" --executable NAME (default OkaySpacePlayer)\n"
        "  --version 1.0.0 --build 1 --min-os %s --simulator (an app for the iOS Simulator)\n"
        "  --orientation landscape|portrait|any --icon PNG (one square picture; default a plain colour) --icon-color #RRGGBB\n"
        "  --iphone-only (no iPad) --no-game (an app that ships no game, the OkaySpace app: no --game; with no --icon its\n"
        "    icons are the OkaySpace planet)\n",
        kTestBundleId, kPlayerMinOs);
    return 2;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) return Usage();
    const std::string cmd = argv[1];
    if (cmd != "plist" && cmd != "app" && cmd != "ipa") return Usage();
    PackRequest r;
    r.settings.ios.bundleId = kTestBundleId;
    r.settings.ios.deploymentTarget = kPlayerMinOs;
    r.app.displayName = "OkaySpace";
    r.app.executable = "OkaySpacePlayer";
    std::string out;
    for (int i = 2; i < argc; ++i) {
        const std::string k = argv[i];
        auto val = [&]() -> std::string {
            if (i + 1 >= argc) { std::fprintf(stderr, "okay-ipa: %s needs a value\n", k.c_str()); std::exit(2); }
            return argv[++i];
        };
        if (k == "--exe") r.executablePath = val();
        else if (k == "--game") r.gameDir = val();
        else if (k == "--out") out = val();
        else if (k == "--bundle-id") r.settings.ios.bundleId = val();
        else if (k == "--name") r.app.displayName = val();
        else if (k == "--executable") r.app.executable = val();
        else if (k == "--version") r.settings.ios.version = val();
        else if (k == "--build") r.settings.ios.build = val();
        else if (k == "--min-os") r.settings.ios.deploymentTarget = val();
        else if (k == "--simulator") r.simulator = true;
        else if (k == "--icon") r.iconPng = val();
        else if (k == "--icon-color") r.iconColor = val();
        else if (k == "--iphone-only") r.app.ipad = false;
        else if (k == "--no-game") r.noGame = true;
        else if (k == "--orientation") {
            const std::string o = val();
            if (o == "landscape") r.settings.orientations = mobile::kOrientLandscape;
            else if (o == "portrait") r.settings.orientations = mobile::kOrientPortrait;
            else if (o == "any") r.settings.orientations = 0;
            else { std::fprintf(stderr, "okay-ipa: unknown orientation %s (landscape, portrait or any)\n", o.c_str()); return 2; }
        }
        else { std::fprintf(stderr, "okay-ipa: unknown option %s\n", k.c_str()); return Usage(); }
    }

    if (cmd == "plist") { std::fputs(MakeInfoPlist(r.settings, BundlePlistApp(r)).c_str(), stdout); return 0; }
    if (out.empty()) { std::fprintf(stderr, "okay-ipa: --out is needed\n"); return 2; }
    const std::vector<std::string> problems = CheckRequest(r);
    if (!problems.empty()) { for (const std::string& p : problems) std::fprintf(stderr, "okay-ipa: %s\n", p.c_str()); return 1; }
    std::string warning, err;
    const std::vector<BundleFile> files = PlanBundle(r, &warning);
    if (!warning.empty()) std::fprintf(stderr, "okay-ipa: %s\n", warning.c_str());
    if (cmd == "app") {
        const std::string dir = out + "/" + AppFolderName(r.app);
        if (!WriteBundleFolder(files, dir, err)) { std::fprintf(stderr, "okay-ipa: %s\n", err.c_str()); return 1; }
        std::printf("app: %s (%zu files)\n", dir.c_str(), files.size());
        return 0;
    }
    buildpipe::ZipStats st;
    if (!WriteIpa(files, r.app, out, err, &st)) { std::fprintf(stderr, "okay-ipa: %s\n", err.c_str()); return 1; }
    std::printf("IPA: %s (%d files, %llu bytes packed, unsigned%s)\n", out.c_str(), st.files, (unsigned long long)st.packed,
                r.simulator ? ", for the iOS Simulator" : "");
    return 0;
}
