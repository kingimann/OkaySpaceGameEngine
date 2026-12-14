// A stand-in for steamcmd, for test_publishing only (never shipped, never used by product code). It prints output shaped
// like steamcmd's (the success and progress lines are from memory and unverified; the error lines are the texts Valve's
// SteamPipe pages quote) and picks what to do from the account name after +login:
//   ok        a successful upload with progress lines and a build id
//   status6   the "status = 6" depot build failure
//   noapp     "Failed to get application info"
//   guard     asks "Steam Guard code:" and reads it from standard input (ABCDE works)
//   slow      prints progress for a long time (for Cancel)
//   leak      echoes the password it was given, to prove the Publishing Manager masks it
// An account written "pw-<mode>" with no password after it asks "password:" first and reads the password from standard
// input (how the Publishing Manager sends it by default), then goes on as <mode>.
// With only "+quit" it prints an update and quits with 0.
// With "--build-game SCENE OUT_DIR" it stands in for the editor's headless export: writes OUT_DIR/Game.exe and quits with 0,
// or quits with 1 when SCENE is "broken.okayscene".
#include <chrono>
#include <filesystem>
#include <fstream>
#include <cstdio>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

int main(int argc, char** argv) {
    std::vector<std::string> a(argv + 1, argv + argc);
    if (a.size() >= 3 && a[0] == "--build-game") {
        std::cout << "build-game: exporting " << a[1] << "\n";
        if (a[1] == "broken.okayscene") { std::cerr << "build-game: couldn't open " << a[1] << "\n"; return 1; }
        std::filesystem::create_directories(a[2]);
        std::ofstream(std::filesystem::path(a[2]) / "Game.exe") << "MZ";
        std::cout << "build-game: done\n";
        return 0;
    }
    std::string account, password, file, guard;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (a[i] == "+login" && i + 1 < a.size()) {
            account = a[i + 1];
            if (i + 2 < a.size() && a[i + 2][0] != '+') password = a[i + 2];
        }
        if (a[i] == "+run_app_build" && i + 1 < a.size()) file = a[i + 1];
        if (a[i] == "+set_steam_guard_code" && i + 1 < a.size()) guard = a[i + 1];
    }
    std::cout << "Redirecting stderr to 'logs/stderr.txt'\n";
    if (account.empty()) {
        std::cout << "[  0%] Checking for available updates...\n[----] Downloading update (1,024 of 1,024 KB)...\n"
                  << "[----] Update complete, launching Steamcmd...\nSteam Console Client (c) Valve Corporation - version 1700000000\n";
        return 0;
    }
    if (account.rfind("pw-", 0) == 0) {
        account = account.substr(3);
        if (password.empty()) {
            std::cout << "password: " << std::flush;
            if (!std::getline(std::cin, password) || password.empty()) { std::cout << "\nFAILED (Invalid Password)\n"; return 5; }
        }
    }
    std::cout << "Logging in user '" << account << "' to Steam Public..." << std::flush;
    if (account == "guard" && guard.empty()) {
        std::cout << "\nThis computer has not been authenticated for your account using Steam Guard.\nSteam Guard code:" << std::flush;
        std::string code;
        if (!std::getline(std::cin, code)) { std::cout << "\nFAILED (Account Logon Denied)\n"; return 5; }
        if (code != "ABCDE") { std::cout << "\nFAILED (Two-factor code mismatch)\n"; return 5; }
        std::cout << "\naccepted code " << code << "\n";
    }
    if (account == "badpass") { std::cout << "FAILED (Invalid Password)\n"; return 5; }
    std::cout << "OK\nWaiting for client config...OK\nWaiting for user info...OK\n";
    if (account == "leak") std::cout << "debug: signed in with " << password << "\n";
    if (account == "noapp") { std::cout << "ERROR! Failed to get application info for app 480.\n"; return 6; }
    std::cout << "Loading app build script " << file << "\nBuilding depot 1172561...\n";
    if (account == "status6") { std::cout << "ERROR! Failed 'DepotBuild for depot_build_1172561.vdf' - status = 6.\n"; return 6; }
    if (account == "slow") {
        for (int i = 0; i < 600; ++i) {
            std::cout << "Uploading content " << i << ".0 MB at 1.0 MB/s (" << (i % 100) << "%)\n" << std::flush;
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        return 0;
    }
    std::cout << "Scanning content          12.5 MB (50%)\r" << std::flush;
    std::cout << "Uploading content         25.0 MB at 1.5 MB/s (100%)\n";
    std::cout << "Successfully finished AppID 1172560 build (BuildID 9876543).\n";
    return 0;
}
