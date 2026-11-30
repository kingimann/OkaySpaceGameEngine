#pragma once
// The editor's Android build: Build Settings > Android's Get the Android tools, Build, Build and Run and Debug. One job at a
// time, moved on once a frame by Tick() (never waits): platform/android's plans (AndroidPackage.hpp) run through the engine's
// one process starter (okaycli::Child). The log goes to the page and, line by line, to the editor's Console; the game's
// logcat after Build and Run too. The decisions are AndroidBuildModel.hpp (tested); this file only runs them.
#include "AndroidBuildModel.hpp"
#include <string>
#include <vector>

namespace oked::andr {

enum class Then { Nothing, Run, Debug };

struct StartRequest {
    BuildSettings settings;
    okay::mobile::Settings mobile;   // the project's (Project Settings > Mobile)
    std::string productName;
    std::string exportDir;     // the folder ExportForPlatform wrote (assets/ inside)
    std::string editorDir;     // the editor's own folder (prebuilt player libraries in android/<abi>/)
    std::string home;
    Then then = Then::Nothing;
};

struct State {
    bool running = false;
    std::string step;          // what is happening now, in words
    float progress = 0.0f;     // 0..1 of the current job
    bool lastOk = false;       // the last job finished well
    std::string lastError;     // why it did not
    std::string apk;           // the APK the last good build made
    std::vector<std::string> log;   // the newest lines (at most 2000)
    std::vector<std::string> debugSteps;   // after Debug: the lldb steps
    bool logcat = false;       // the game's log is being shown
};

/// The tools as found now (cheap: a few file checks; the page calls it every frame).
ToolsStatus Tools(const BuildSettings& b, const std::string& home);
/// The person's home folder (USERPROFILE on Windows, HOME elsewhere).
std::string Home();
/// The editor's folder (where the prebuilt Android player libraries and tools/get_android_sdk.* ship).
std::string EditorDir();
/// The engine source folder to compile the player library from when no prebuilt one ships ("" = none): OKAY_ENGINE_SOURCE,
/// else the checkout this editor was built from when it is still there.
std::string EngineSource();

/// Start downloading the SDK and NDK into the default cache. `accepted`: the person pressed "I accept" under Google's licence.
bool StartGetTools(bool accepted, std::string& err);
/// Start Build (and then Run or Debug). False with the reason when it cannot start (the page shows it).
bool StartBuild(const StartRequest& r, std::string& err);
/// adb devices (runs adb once, a fraction of a second).
std::vector<okay::android::Device> ListDevices(const BuildSettings& b);
/// Move the job on; call once a frame.
void Tick();
void Stop();
const State& Current();

} // namespace oked::andr
