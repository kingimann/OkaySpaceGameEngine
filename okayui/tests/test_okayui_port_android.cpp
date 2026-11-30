// Run, not just compile: Build Settings > Android (editor/AndroidBuildPage.cpp over editor/AndroidBuild.cpp and platform/android)
// compiled against OkayUI through the probe stand-in imgui.h and drawn headless. Two states: no Android SDK anywhere (the page
// explains what is missing and offers Get the Android tools; the build buttons are off), and a complete SDK folder of empty
// stand-in files (Ready; the buttons are on). Nothing is run: no SDK tool, no adb, no download. OKAY_SHOT_DIR set: the two
// pictures are written there (for the person; never committed, never goldens).
#include "test_framework.hpp"
#include "OkayUITestKit.hpp"
#include "AndroidBuildPage.hpp"
#include "AndroidBuild.hpp"
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <unistd.h>

namespace oked {   // what ConsolePanel.cpp gives the editor; the page's log goes here
int g_consoleLines = 0;
void ConsoleLog(const std::string&, int) { ++g_consoleLines; }
}

using namespace okayuitest;
namespace UI = OkayUI;
namespace fs = std::filesystem;
namespace oa = okay::android;
using oked::BuildSettings;

static void Touch(const fs::path& p) { std::error_code ec; fs::create_directories(p.parent_path(), ec); std::ofstream(p) << "x"; }

int main() {
    RUN_SUITE("port probe: Build Settings > Android run headless");
    const char* shots = std::getenv("OKAY_SHOT_DIR");
    const fs::path dir = fs::temp_directory_path() / ("okayui_port_android_" + std::to_string((long long)getpid()));
    std::error_code ec; fs::remove_all(dir, ec); fs::create_directories(dir / "home", ec);
    setenv("HOME", (dir / "home").string().c_str(), 1);
    unsetenv("ANDROID_SDK_ROOT"); unsetenv("ANDROID_HOME"); unsetenv("OKAY_ANDROID_KEYSTORE_PASS"); unsetenv("OKAY_ANDROID_KEY_PASS");
    setenv("OKAY_ENGINE_SOURCE", (dir / "engine").string().c_str(), 1);   // stands in for an engine checkout (the page only checks it is named)

    BuildSettings b;
    std::snprintf(b.bundleId, sizeof b.bundleId, "%s", "com.okayspace.moon_lander");
    std::snprintf(b.version, sizeof b.version, "%s", "1.4.2");
    std::snprintf(b.androidPermissions, sizeof b.androidPermissions, "%s", "VIBRATE;INTERNET");
    char name[64] = "Moon Lander", out[260] = "Builds/Android";
    oked::BuildWindowCtx c;
    c.settings = &b; c.name = name; c.nameCap = sizeof name; c.dir = out; c.dirCap = sizeof out; c.platform = 2;
    int requested = -1;
    c.androidBuild = [&](int then) { requested = then; };

    Reset();
    Sim s(900, 1180);
    auto ui = [&] {
        UI::SetNextWindowPos({10, 10}, UI::Cond_Always); UI::SetNextWindowSize({880, 1160}, UI::Cond_Always);
        if (UI::Begin("Build Settings - Android", nullptr, UI::Window_NoMove | UI::Window_NoResize)) oked::DrawAndroidPage(c);
        UI::End();
    };
    // 1. No SDK: the tools are missing, the buttons are off.
    for (int i = 0; i < 6; ++i) s.Frame(ui);
    CHECK(!oked::andr::Tools(b, oked::andr::Home()).Ready());
    const UI::DrawData d = UI::GetDrawData();
    CHECK(d.vertexCount > 500 && d.dropped == 0);
    const Bitmap noSdk = s.Draw(30, 30, 36);
    CHECK(CountNot(noSdk, 0, 0, 900, 1180, Rgba(30, 30, 36)) > 20000);
    bool ok = true;
    if (shots && *shots) ok = WritePng(std::string(shots) + "/android_page_no_sdk.png", noSdk) && ok;

    // 2. A complete SDK in the download cache (empty stand-in files): Ready, the buttons are on.
    oa::SdkLayout sdk; sdk.root = (dir / "home" / "android-sdk-cache" / "sdk").string();
    for (const std::string& p : {sdk.Aapt2(), sdk.Zipalign(), sdk.Apksigner(), sdk.AndroidJar(), sdk.Adb(), sdk.NdkToolchainFile()}) Touch(p);
    CHECK(oked::andr::Tools(b, oked::andr::Home()).Ready());
    b.androidRelease = true;   // release signing with no password variables set: the page says so and the buttons stay off
    std::snprintf(b.androidKeystore, sizeof b.androidKeystore, "%s", (dir / "upload.jks").string().c_str());
    std::snprintf(b.androidKeyAlias, sizeof b.androidKeyAlias, "%s", "upload");
    Touch(dir / "upload.jks");
    for (int i = 0; i < 6; ++i) s.Frame(ui);
    const Bitmap release = s.Draw(30, 30, 36);
    if (shots && *shots) ok = WritePng(std::string(shots) + "/android_page_release_signing.png", release) && ok;
    setenv("OKAY_ANDROID_KEYSTORE_PASS", "not-a-real-password", 1); setenv("OKAY_ANDROID_KEY_PASS", "not-a-real-password", 1);
    b.androidRelease = false;
    for (int i = 0; i < 6; ++i) s.Frame(ui);
    const Bitmap ready = s.Draw(30, 30, 36);
    CHECK(CountNot(ready, 0, 0, 900, 1180, Rgba(30, 30, 36)) > 20000);
    if (shots && *shots) ok = WritePng(std::string(shots) + "/android_page_ready.png", ready) && ok;
    CHECK(requested == -1);   // nothing was clicked
    CHECK(!oked::andr::Current().running);
    fs::remove_all(dir, ec);
    if (shots && *shots) std::printf("shots %s in %s\n", ok ? "written" : "NOT written", shots);
    CHECK(ok);
    TEST_MAIN_RESULT();
}
