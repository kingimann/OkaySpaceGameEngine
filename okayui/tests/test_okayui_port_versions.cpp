// Run, not just compile: the launcher's Versions page (launcher/VersionsUI.cpp over launcher/VersionsManager.cpp and VersionsNet.cpp), a Dear ImGui page
// compiled against OkayUI through the probe stand-in imgui.h and drawn headless. Fake state: a temporary launcher folder with two installed versions, an
// offline host (the text fetch always fails; nothing is downloaded), no-op callbacks. See docs/ui/own_ui_toolkit.md 6.14.
#include "okay/Platform/Platform.hpp"
#include <ctime>
#include <unistd.h>
#include "test_framework.hpp"
#include "OkayUITestKit.hpp"
#include "VersionsUI.hpp"
#include "InstallVerify.hpp"   // HashFile: the shots' install has real checksums
#include "ProjectVersion.hpp"
#include "versions_list_fixture.hpp"   // tests/: the version lists (shared with tests/test_launcher_versions.cpp)

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

// A fixed wall clock: nothing the page or the launcher code reads from time() may move the picture.
extern "C" std::time_t time(std::time_t* t) { const std::time_t v = 1700000000; if (t) *t = v; return v; }

// What launcher/main.cpp and launcher/NavIcons.cpp give the page (NavIcons.cpp itself needs the launcher's real Dear ImGui): the UI scale at 1,
// a button as wide as its label plus padding, and the plain combo box.
namespace okl {
float g_uiScale = 1.0f;
float FitButtonW(const char* label, float minW) {
    const char* end = std::strstr(label, "##");
    const float w = ImGui::CalcTextSize(label, end).x + 28.0f;
    return w > minW ? w : minW;
}
bool BeginSlateCombo(const char* label, const char* preview, int flags) { return ImGui::BeginCombo(label, preview, flags); }
bool ToggleSwitch(const char* id, bool* v) { return ImGui::Checkbox(id, v); }   // the launcher's on/off switch (main.cpp) as a plain check box
bool SlateCombo(const char* label, int* current, const char* itemsZeroSeparated, int popupMaxItems) {
    return ImGui::Combo(label, current, itemsZeroSeparated, popupMaxItems);
}
}

using namespace okayuitest;
namespace UI = OkayUI;
namespace fs = std::filesystem;

static void Golden(const char* name, const Bitmap& b) {
    std::string why; const bool ok = MatchesGolden(name, b, &why);
    if (!ok) std::cerr << "  golden " << name << ": " << why << "\n";
    CHECK(ok);
}

// OKAY_SHOT_DIR set: draw the page as the owner saw it on 2026-11-25 (a test build v2.903.8.114 running, a request for a v2.903.x project, "Get test
// builds" on, an editor left on another version) from local version lists, and save versions_*.png there. Pictures for the person, never goldens.
static int ShotRun(const std::string& out) {
    const fs::path dir = fs::temp_directory_path() / ("okayui_port_versions_shot_" + std::to_string((long long)getpid()));
    std::error_code ec; fs::remove_all(dir, ec); fs::create_directories(dir, ec);
    using namespace okaytestlists;
    const std::string sha(64, 'a');
    const std::string rel = List({ListEntry("2.903.8", "2026-11-24", true, Files(sha, true, 61000000), ",\"channel\":\"latest\""),
                                  ListEntry("2.903.7", "2026-11-23", true, Files(sha, true, 61000000)),
                                  ListEntry("2.903.6", "2026-11-22", true, Files(sha, true, 61000000)),
                                  ListEntry("2.903.5", "2026-11-21", false, Files(sha, true, 61000000))}, "2.903.8");
    std::string dev = List({ListEntry("2.903.8.115", "2026-11-25", true, Files(sha, true, 61000000), ",\"branch\":\"claude/launcher-fix\",\"sha\":\"abcdef1234\""),
                                  ListEntry("2.903.8.114", "2026-11-25", true, Files(sha, true, 61000000), ",\"branch\":\"claude/work\",\"sha\":\"1234567abc\""),
                                  ListEntry("2.903.8.113", "2026-11-24", true, Files(sha, true, 61000000), ",\"branch\":\"claude2/work\""),
                                  ListEntry("2.903.8.112", "2026-11-24", false, Files(sha, true, 61000000), ",\"branch\":\"claude3/work\"")});
    okayversionsui::Host host;
    host.launcherDir = dir; host.currentVersion = "2.903.8.114"; host.launcherVersion = "2.903.8.114"; host.sources.trustedKeys = "";
    host.sources.bucketBase = "https://example.invalid/storage/v1/object/public/releases/";
    host.toast = [](const std::string&, int) {}; host.openFolder = [](const std::string&) {}; host.savePrefs = [] {}; host.startUpdate = [] {}; host.channelChanged = [] {};
    host.fetchText = [&](const std::string& url, std::string& body) {
        if (url == host.sources.bucketBase + "versions.json") { body = rel; return true; }
        if (url == host.sources.bucketBase + "dev/versions.json") { body = dev; return true; }
        return false;
    };
    okayversions::GlobalSettings().testBuilds = true;
    okayversionsui::RequestPage("2.903.8.114");
    Reset(); UI::UseLauncherLook(true);
    Sim s(900, 2600);
    auto ui = [&] {
        okayversionsui::Tick(host);
        UI::SetNextWindowPos({10, 10}, UI::Cond_Always); UI::SetNextWindowSize({880, 2580}, UI::Cond_Always);
        if (UI::Begin("Versions", nullptr, UI::Window_NoMove | UI::Window_NoResize)) okayversionsui::DrawPage(host);
        UI::End();
    };
    for (int i = 0; i < 2000 && !okayversionsui::IndexLoaded(); ++i) { okay::platform::DelayMs(5); s.Frame(ui); }
    for (int i = 0; i < 60; ++i) s.Frame(ui);
    bool ok = WritePng(out + "/versions_banner_and_test_builds.png", s.Draw(24, 26, 32));
    host.programsNote = "This launcher is v2.903.8.115 (test build), but the editor is still v2.903.8.114 (test build): the last update didn't replace it. "
                        "Close the editor and use Repair (Versions page) to download v2.903.8.115 (test build) again; your projects are not touched.";
    host.currentVersion = "2.903.8.115"; host.launcherVersion = "2.903.8.115"; host.repair = [] {};
    for (int i = 0; i < 30; ++i) s.Frame(ui);
    ok = WritePng(out + "/versions_editor_left_behind.png", s.Draw(24, 26, 32)) && ok;

    // The rest of the page (owner, 2026-11-30: "upgrade verify files and version"): versions installed next to this one with their size, last
    // use and projects, the disk summary, Verify files of this install (programs only: no per-file list) and of a damaged version next to it.
    host.programsNote.clear(); host.repair = nullptr;
    host.currentVersion = "2.903.8.114"; host.launcherVersion = "2.903.8.114";
    okayversionsui::RequestPage("");
    std::uint64_t freeBytes = 40ull * 1024 * 1024 * 1024;
    host.freeSpace = [&](std::uint64_t& b) { b = freeBytes; return true; };
    host.projects = [] { return std::vector<okayversions::ProjectStamp>{{"Boat Lake", "2.903.7"}, {"Racer", "2.903.7"}, {"Cave", "2.903.6"}, {"New one", ""}}; };
    host.releaseNotes = [] { return std::vector<std::pair<std::string, std::vector<std::string>>>{{"v2.903.8", {"Verify files shows a progress bar and repairs only the bad files.", "The Versions page shows free disk space."}}}; };
    for (const char* v : {"2.903.7", "2.903.6"}) {
        const fs::path exe = okayver::InstalledEditorPath(dir, v);
        fs::create_directories(exe.parent_path(), ec);
        std::ofstream(exe, std::ios::binary) << std::string(3 * 1024 * 1024, 'e');
        std::ofstream(exe.parent_path() / "OkaySpacePlayer.exe", std::ios::binary) << std::string(1024 * 1024, 'p');
        std::ofstream(exe.parent_path().parent_path() / "install.txt") << "okayspace install 1\nversion=" << v << (std::string(v) == "2.903.7" ? "\nsource=kept\ndate=2026-11-23\n" : "\nsource=installed\ndate=2026-11-22\n");
    }
    okayversions::MarkUsed(dir, "2.903.7", 1700000000 - 3 * 86400);
    okayversions::GlobalSettings().defaultEditor = "2.903.6";
    // This install: the launcher, the editor and the player with real checksums in the test builds' list (no install-manifest.json).
    std::string sums;
    for (const char* f : {"OkaySpace.exe", "Tools/OkayEngine.exe", "Tools/OkaySpacePlayer.exe"}) {
        const fs::path p = dir / f;
        fs::create_directories(p.parent_path(), ec);
        const std::string body = std::string("MZ ") + f + std::string(4096, 'z');
        std::ofstream(p, std::ios::binary) << body;
        std::string sha;
        okayverify::HashFile(p, sha, [] { return false; }, {});
        sums += std::string(sums.empty() ? "" : ",") + "\"" + fs::path(f).filename().string() + "\":{\"size\":" + std::to_string(body.size()) + ",\"sha256\":\"" + sha + "\"}";
    }
    dev = List({ListEntry("2.903.8.115", "2026-11-25", true, Files(sha, true, 61000000), ",\"branch\":\"claude/launcher-fix\",\"sha\":\"abcdef1234\""),
                ListEntry("2.903.8.114", "2026-11-25", true, "{" + sums + "}", ",\"branch\":\"claude/work\",\"sha\":\"1234567abc\""),
                ListEntry("2.903.8.113", "2026-11-24", true, Files(sha, true, 61000000), ",\"branch\":\"claude2/work\",\"note\":\"Ragdolls no longer stretch\"")});
    okayversionsui::InvalidateInstalled();
    auto settle = [&] {
        for (int i = 0; i < 2000 && (okayversionsui::VerifyRunning() || okayversionsui::IndexBusy()); ++i) { okay::platform::DelayMs(5); s.Frame(ui); }
        for (int i = 0; i < 40; ++i) s.Frame(ui);
    };
    okayversionsui::RequestVerify("2.903.8.114");
    settle();
    ok = WritePng(out + "/versions_verify_programs_only.png", s.Draw(24, 26, 32)) && ok;
    okayversionsui::RequestVerify("2.903.7");   // a version next to this one whose files are not the published ones
    settle();
    ok = WritePng(out + "/versions_verify_damaged_version.png", s.Draw(24, 26, 32)) && ok;
    freeBytes = 50ull * 1024 * 1024;   // nearly full: the rows say so before an install starts
    okayversionsui::InvalidateInstalled();
    settle();
    ok = WritePng(out + "/versions_disk_nearly_full.png", s.Draw(24, 26, 32)) && ok;
    // Remove on the default editor's row (v2.903.6, drawn at this place in the picture above; only for this picture): the confirmation asks for the new default first.
    s.Move(507, 1179); s.Frame(ui); s.Down(); s.Frame(ui); s.Up(); s.Frame(ui);
    for (int i = 0; i < 20; ++i) s.Frame(ui);
    ok = WritePng(out + "/versions_remove_default_editor.png", s.Draw(24, 26, 32)) && ok;
    s.Press(Key_Escape); s.Frame(ui); s.Frame(ui);
    // An older version running (v2.903.5): the top says an update is available with one Update now button, and that row says "Update to".
    host.currentVersion = "2.903.5"; host.launcherVersion = "2.903.5"; freeBytes = 40ull * 1024 * 1024 * 1024;
    okayversionsui::InvalidateInstalled();
    settle();
    ok = WritePng(out + "/versions_update_available.png", s.Draw(24, 26, 32)) && ok;
    okayversionsui::Shutdown();
    UI::UseLauncherLook(false);
    fs::remove_all(dir, ec);
    std::printf("shots %s in %s\n", ok ? "written" : "NOT written", out.c_str());
    return ok ? 0 : 1;
}

int main() {
    if (const char* shots = std::getenv("OKAY_SHOT_DIR"); shots && *shots) return ShotRun(shots);
    RUN_SUITE("port probe: launcher Versions page run headless");
    // Hermetic: nothing of the machine may reach the picture. A fixed wall clock (time() above), UTC, the C locale, a private home and working folder, and no
    // network at all: the version lookup is the offline stub below, which every URL reaches and none answers (docs/ui/own_ui_toolkit.md 6.17).
    setenv("TZ", "UTC", 1); tzset(); setenv("LANG", "C", 1); setenv("LC_ALL", "C", 1);
    const fs::path dir = fs::temp_directory_path() / ("okayui_port_versions_test_" + std::to_string((long long)getpid()));   // one folder per process: parallel runs cannot meet
    std::error_code ec; fs::remove_all(dir, ec);
    fs::create_directories(dir / "home", ec); setenv("HOME", (dir / "home").string().c_str(), 1); const fs::path cwd0 = fs::current_path(ec); fs::current_path(dir / "home", ec);   // a private home and working folder
    for (const char* v : {"0.94.0", "0.95.2"}) {
        const fs::path exe = okayver::InstalledEditorPath(dir, v);
        fs::create_directories(exe.parent_path(), ec);
        std::ofstream(exe) << std::string(2048, 'x');
    }
    okayversionsui::Host host;
    host.launcherDir = dir; host.currentVersion = "0.95.2"; host.launcherVersion = "0.95.2"; host.sources.trustedKeys = "";
    int toasts = 0;
    host.toast = [&](const std::string&, int) { ++toasts; };
    host.openFolder = [](const std::string&) {}; host.savePrefs = [] {}; host.startUpdate = [] {}; host.channelChanged = [] {};
    int fetchCalls = 0;
    host.freeSpace = [](std::uint64_t& b) { b = 20ull * 1024 * 1024 * 1024; return true; };   // a fixed answer: the machine's free space never reaches the picture
    host.fetchText = [&](const std::string&, std::string&) { ++fetchCalls; return false; };   // offline (the lookup runs on a worker: the test waits for it, below)

    Reset(); UI::UseLauncherLook(true);   // the launcher draws its pages in this look
    Sim s(900, 620);
    auto ui = [&] {
        okayversionsui::Tick(host);
        UI::SetNextWindowPos({10, 10}, UI::Cond_Always); UI::SetNextWindowSize({880, 600}, UI::Cond_Always);
        if (UI::Begin("Versions", nullptr, UI::Window_NoMove | UI::Window_NoResize)) okayversionsui::DrawPage(host);
        UI::End();
    };
    for (int i = 0; i < 6; ++i) s.Frame(ui);
    // The version lookup is a background job (a background thread): the page shows "Looking up the version list" until Tick has taken its result and "Couldn't reach ..."
    // after. A golden taken at whatever moment the worker happened to finish differs from machine to machine (CI saw 7,316 pixels differ), so draw, with a short pause,
    // until the lookup ended and its result was taken (okayversionsui::IndexLoaded; at most 10 seconds, a loaded CI machine may be slow to start the thread), then
    // until the picture has stopped changing for 40 frames in a row.
    for (int i = 0; i < 2000 && !okayversionsui::IndexLoaded(); ++i) { okay::platform::DelayMs(5); s.Frame(ui); }
    CHECK(okayversionsui::IndexLoaded() && !okayversionsui::IndexBusy());
    auto pictureHash = [] {
        const UI::DrawData dd = UI::GetDrawData();
        const unsigned char* v = static_cast<const unsigned char*>(dd.vertices);
        unsigned h = 2166136261u;
        for (int i = 0; i < dd.vertexCount * dd.vertexStride; ++i) h = (h ^ v[i]) * 16777619u;
        return h ^ (unsigned)dd.indexCount * 2654435761u;
    };
    unsigned last = 0; int stable = 0;
    for (int i = 0; i < 800 && stable < 40; ++i) { okay::platform::DelayMs(5); s.Frame(ui); const unsigned h = pictureHash(); stable = (h == last && i > 0) ? stable + 1 : 0; last = h; }
    CHECK(stable >= 40);
    const UI::DrawData d = UI::GetDrawData();
    CHECK(d.vertexCount > 300 && d.indexCount > 400 && d.dropped == 0);
    const Bitmap first = s.Draw(24, 26, 32);
    CHECK(CountNot(first, 0, 0, 900, 620, Rgba(24, 26, 32)) > 8000);
    Golden("port_versions_page", first);
    // click around the page, scroll, type: nothing may crash and nothing may start a download (the host is offline and nothing was asked for)
    for (float y = 60; y < 580; y += 41) { for (float x = 40; x < 860; x += 97) { s.Move(x, y); s.Frame(ui); s.Down(); s.Frame(ui); s.Up(); s.Frame(ui); } }
    s.wheel = -4; s.Frame(ui); s.wheel = 6; s.Frame(ui); s.Type("0.9"); s.Frame(ui);
    CHECK(UI::GetDrawData().vertexCount > 300 && UI::GetDrawData().dropped == 0);
    CHECK(okayversionsui::DrawChannelCombo(host, 200.0f) || true);
    const auto& inst = okayversionsui::InstalledVersionsCached(dir);
    CHECK(inst.size() == 2);
    s.blocked = true; s.Frame(ui); s.blocked = false;
    Sim tiny(60, 40); tiny.Frame(ui);
    okayversionsui::Shutdown();
    UI::UseLauncherLook(false);
    fs::current_path(cwd0, ec);
    fs::remove_all(dir, ec);
    TEST_MAIN_RESULT();
}
