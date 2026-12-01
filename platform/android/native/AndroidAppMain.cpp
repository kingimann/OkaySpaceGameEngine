// The OkaySpace app on Android (okay-android-app, libokayapp.so, packed as the APK's NativeActivity library with okay-apk
// --no-game, package com.okayspace.app): the Rust app (rust/src/launcher_app: Home, Games, Projects, Editor, Profile) in place of
// the player. Our NativeActivity glue (AndroidGlue.cpp) runs `okay_player_main` on its game thread; this file gives that name
// the Rust app instead of player/main.cpp (the glue's own definition is weak). Like the player, the app owns its loop
// (okay_rust_app_main: one OkayUI frame after another until the window closes), and the Android backend answers the activity
// from inside it (PollEvent pumps the game thread's looper).
//
// The app's data folder (the launcher's library, projects, settings and the account's sign-in) is in the app's internal storage:
// <filesDir>/App, beside the glue's game/ and save/ folders.
//
// Written from the Rust app's C entry point (rust/src/launcher_app/mod.rs okay_rust_app_main) and AndroidApp.hpp. Our own code.
#include "AndroidApp.hpp"

#include <android/log.h>

#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

extern "C" int okay_rust_app_main(int argc, const char* const* argv);

int okay_player_main(int, char**) {
    const std::string files = okay::android::TheApp().filesDir;
    if (files.empty()) {
        okay::android::LogLine(ANDROID_LOG_ERROR, "the app has no internal storage folder");
        return 1;
    }
    const std::string data = files + "/App";
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::u8path(data) / "Projects", ec);
    std::filesystem::create_directories(std::filesystem::u8path(data) / "account", ec);
    const std::vector<std::string> args = {"OkaySpace", "--data", data, "--config", data + "/account"};
    std::vector<const char*> argv;
    for (const std::string& a : args) argv.push_back(a.c_str());
    argv.push_back(nullptr);
    // Laid out in dp and drawn at the screen's pixels (AndroidWindow): the UI has the same size on every phone and is sharp.
    okay::android::TheApp().windowInDp = true;
    okay::android::LogLine(ANDROID_LOG_INFO, "starting the OkaySpace app (data in %s)", data.c_str());
    return okay_rust_app_main((int)args.size(), argv.data());
}
