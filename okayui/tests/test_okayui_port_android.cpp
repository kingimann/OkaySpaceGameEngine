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

namespace oked {   // what ConsolePanel.cpp and main.cpp give the editor; the page's log goes here
int g_consoleLines = 0;
float g_uiScaleAll = 1.0f;   // the UI scale main.cpp keeps (oked::UiPx in editor/EditorWidgets.cpp); 100% here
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
    unsetenv("ANDROID_SDK_ROOT"); unsetenv("ANDROID_HOME"); unsetenv("OKAY_ANDROID_KEYSTORE_PASSWORD"); unsetenv("OKAY_ANDROID_KEY_PASSWORD");
    setenv("OKAY_ENGINE_SOURCE", (dir / "engine").string().c_str(), 1);   // stands in for an engine checkout (the page only checks it is named)

    BuildSettings b;
    std::snprintf(b.bundleId, sizeof b.bundleId, "%s", "com.okayspace.moon_lander");
    std::snprintf(b.version, sizeof b.version, "%s", "1.4.2");
    std::snprintf(b.androidPermissions, sizeof b.androidPermissions, "%s", "VIBRATE;INTERNET");
    char name[64] = "Moon Lander", out[260] = "Builds/Android";
    oked::BuildWindowCtx c;
    okay::mobile::Settings mob;   // the project's mobile settings, edited by the page too
    mob.android.packageId = "com.okayspace.moon_lander";
    mob.SetRequest(okay::mobile::Permission::Camera, true);
    int saves = 0;
    c.mobile = &mob; c.mobileChanged = [&] { ++saves; };
    c.settings = &b; c.name = name; c.nameCap = sizeof name; c.dir = out; c.dirCap = sizeof out; c.platform = 2;
    int requested = -1;
    c.androidBuild = [&](int then) { requested = then; };

    // The page as the Build Settings window shows it: the window opens 980 pixels wide and the page list takes 200, so the page
    // itself is about 750 wide (editor/main.cpp). Drawn at UI scale 1 and 1.5.
    const float kPageW = 750.0f, kPageH = 1500.0f;
    std::vector<std::string> layout;
    oked::AndroidPageLayoutCheck(&layout);
    Reset();
    Sim s((int)kPageW + 20, (int)kPageH + 20);
    auto ui = [&] {
        UI::SetNextWindowPos({10, 10}, UI::Cond_Always); UI::SetNextWindowSize({kPageW, kPageH}, UI::Cond_Always);
        if (UI::Begin("Build Settings - Android", nullptr, UI::Window_NoMove | UI::Window_NoResize)) oked::DrawAndroidPage(c);
        UI::End();
    };
    auto settle = [&](const char* state, float scale) {
        ImGui::GetIO().FontGlobalScale = scale;
        for (int i = 0; i < 6; ++i) s.Frame(ui);
        layout.clear();
        s.Frame(ui);   // one frame recorded after the layout settled
        for (const std::string& p : layout) std::cerr << "  layout (" << state << ", scale " << scale << "): " << p << "\n";
        CHECK(layout.empty());
    };
    bool ok = true;
    for (float scale : {1.0f, 1.5f}) {
        const std::string tag = scale == 1.0f ? "" : "_scale150";
        unsetenv("OKAY_ANDROID_KEYSTORE_PASSWORD"); unsetenv("OKAY_ANDROID_KEY_PASSWORD");
        mob.android.keystorePath.clear(); mob.android.keyAlias.clear();
        std::error_code rec; fs::remove_all(dir / "home" / "android-sdk-cache", rec);
        // 1. No SDK: the tools are missing, the buttons are off.
        settle("no SDK", scale);
        CHECK(!oked::andr::Tools(b, oked::andr::Home()).Ready());
        const UI::DrawData d = UI::GetDrawData();
        CHECK(d.vertexCount > 500 && d.dropped == 0);
        const Bitmap noSdk = s.Draw(30, 30, 36);
        CHECK(CountNot(noSdk, 0, 0, noSdk.w, noSdk.h, Rgba(30, 30, 36)) > 20000);
        if (shots && *shots) ok = WritePng(std::string(shots) + "/android_page_no_sdk" + tag + ".png", noSdk) && ok;
        // 2. A complete SDK in the download cache (empty stand-in files): Ready. Release signing with no password variables set.
        oa::SdkLayout sdk; sdk.root = (dir / "home" / "android-sdk-cache" / "sdk").string();
        for (const std::string& p : {sdk.Aapt2(), sdk.Zipalign(), sdk.Apksigner(), sdk.AndroidJar(), sdk.Adb(), sdk.NdkToolchainFile()}) Touch(p);
        CHECK(oked::andr::Tools(b, oked::andr::Home()).Ready());
        mob.android.keystorePath = (dir / "a very long folder name for keys" / "release keys" / "upload.jks").string();
        mob.android.keyAlias = "upload";
        Touch(mob.android.keystorePath);
        settle("release signing", scale);
        if (shots && *shots) ok = WritePng(std::string(shots) + "/android_page_release_signing" + tag + ".png", s.Draw(30, 30, 36)) && ok;
        // 3. Ready: debug signing, the buttons are on.
        setenv("OKAY_ANDROID_KEYSTORE_PASSWORD", "not-a-real-password", 1); setenv("OKAY_ANDROID_KEY_PASSWORD", "not-a-real-password", 1);
        mob.android.keystorePath.clear();
        settle("ready", scale);
        const Bitmap ready = s.Draw(30, 30, 36);
        CHECK(CountNot(ready, 0, 0, ready.w, ready.h, Rgba(30, 30, 36)) > 20000);
        if (shots && *shots) ok = WritePng(std::string(shots) + "/android_page_ready" + tag + ".png", ready) && ok;
    }
    ImGui::GetIO().FontGlobalScale = 1.0f;
    oked::AndroidPageLayoutCheck(nullptr);
    CHECK(requested == -1 && saves == 0);   // nothing was clicked or typed
    CHECK(!oked::andr::Current().running);
    fs::remove_all(dir, ec);
    if (shots && *shots) std::printf("shots %s in %s\n", ok ? "written" : "NOT written", shots);
    CHECK(ok);
    TEST_MAIN_RESULT();
}
