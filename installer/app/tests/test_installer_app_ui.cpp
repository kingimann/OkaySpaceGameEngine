// OkayInstaller's window drawn headless (OkayUI's software renderer, okayui/tests/OkayUITestKit.hpp): every page draws
// something in its body and its footer, the footer's buttons lead where they should (clicked with the test pointer), and
// the progress page follows a job. OKAY_INSTALLER_SHOTS=<folder> also saves a PNG of each page (pictures for people, kept
// outside the repository). Written for this repository.
#include <chrono>
#include <cstdlib>
#include <map>
#include <set>
#include <thread>

#include "OkayUITestKit.hpp"
#include "TestSupport.hpp"
#include "InstallerUI.hpp"
#include "okayinstall/Transaction.hpp"
#include "okayinstall/app/Container.hpp"
#include "okayinstall/sdk/Providers.hpp"
#include "okayinstall/win/Registry.hpp"

using namespace okayinstall;
using namespace okayinstall::app;
using namespace okayinstall::test;
using okayuitest::Sim;

namespace {

const float W = 820, H = 600;
std::string g_shots;

void AddFile(Manifest& m, const fs::path& folder, const std::string& path, const std::string& text, const std::string& comp) {
    Put(folder / RelPath(path), text);
    FileEntry f;
    f.path = path;
    f.size = text.size();
    f.sha256 = ShaOf(text);
    f.component = comp;
    m.files.push_back(f);
}

fs::path MakeRelease(const fs::path& folder, const std::string& version) {
    Manifest m;
    m.product = "okayspace";
    m.displayName = "OkaySpace";
    m.version = version;
    m.components = {{"launcher", "Launcher", "OkaySpace.exe: sign in, create and play.", true, true},
                    {"editor", "Editor and tools", "The editor, the player and the programs in Tools.", true, true},
                    {"examples", "Example scenes", "Scenes to open in the editor and try.", false, true},
                    {"assets", "Starter assets", "Textures and a font for new projects.", false, true},
                    {"xbox", "Xbox build sources (experimental)", "Needed only for the editor's Xbox button.", false, false}};
    AddFile(m, folder, "OkaySpace.exe", std::string(9000, 'L'), "launcher");
    AddFile(m, folder, "Tools/OkayEngine.exe", std::string(42000, 'E'), "editor");
    AddFile(m, folder, "examples/vehicle/vehicle_test.okayscene", std::string(3000, 'v'), "examples");
    AddFile(m, folder, "Assets/Textures/grass.png", std::string(2500, 'g'), "assets");
    AddFile(m, folder, "xbox-src/README.txt", std::string(1200, 'x'), "xbox");
    Put(folder / kManifestName, WriteManifest(m));
    Put(folder / kLicenceName,
        "OkaySpace licence (test text)\n\nThis is the text the licence page shows. A real installer carries LICENCE.txt in its payload.\n\n"
        "1. You may install OkaySpace on your own computers.\n2. Your projects are yours.\n3. The installer never changes your own files.\n");
    return folder;
}

struct Rig {
    fs::path base;
    ProgramState st;
    Rig(const std::string& name, const std::vector<std::string>& args, const fs::path& payload) {
        base = fs::temp_directory_path() / ("okayinstall-ui-" + name + "-" + RandomTag());
        std::vector<std::string> a = args;
        if (!payload.empty()) { a.push_back("--payload"); a.push_back(PathText(payload)); }
        std::string err;
        CHECK_MSG(ParseArgs(a, st.options, err), err);
        st.platform.reset(new FakePlatform(base));
        st.env.platform = st.platform.get();
        st.env.logFolder = base / "logs";
        if (!payload.empty()) {
            FindSourceInput in;
            in.options = st.options;
            CHECK_MSG(FindSource(in, st.source, err), err);
        }
    }
    ~Rig() { std::error_code ec; fs::remove_all(base, ec); }
};

// Draw a few frames of `win` and check the body and the footer show something; save a picture when asked.
void Shot(Sim& sim, InstallerWindow& win, const char* name) {
    sim.Frames(3, [&] { win.Frame(0, 0, W, H); });
    const okayuitest::Bitmap& b = sim.Draw(10, 10, 10);
    const unsigned bg = okayuitest::PixelAt(b, 4, (int)H - 70);   // the body's background (the design's panel colour)
    const int body = okayuitest::CountNot(b, 24, 90, (int)W - 24, (int)H - 70, bg);
    const int footer = okayuitest::CountNot(b, (int)W / 2, (int)H - 50, (int)W - 20, (int)H - 10, bg);
    const int header = okayuitest::CountNot(b, 20, 10, 400, 60, okayuitest::PixelAt(b, 4, 4));
    CHECK_MSG(body > 400 && footer > 200 && header > 100, std::string(name) + ": body " + std::to_string(body) + ", footer " +
                                                               std::to_string(footer) + ", header " + std::to_string(header));
    if (!g_shots.empty()) {
        const std::string p = g_shots + "/" + name + ".png";
        std::printf("%s %s\n", okayuitest::WritePng(p, b) ? "wrote" : "FAILED to write", p.c_str());
    }
}

// The footer's rightmost button, and the one left of it (InstallerUI.cpp: 24 px from the right, 34 px tall, 12 px below the line).
void ClickFooter(Sim& sim, InstallerWindow& win, float fromRight) {
    sim.Click(W - 24 - fromRight, H - 58 + 12 + 17, [&] { win.Frame(0, 0, W, H); });
}

// Draw frames until the job on the worker thread has finished (at most 30 s).
void WaitForJob(Sim& sim, InstallerWindow& win) {
    for (int i = 0; i < 6000 && win.model().page() == Page::Progress; ++i) {
        sim.Frame([&] { win.Frame(0, 0, W, H); });
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

// A developer's PC for the Development tools page (stage 5): Visual Studio 2022 with MSVC 14.40, Windows SDKs 10.0.16299 (too old)
// and 10.0.22621, an old MinGW-w64 GCC 12 on PATH, no Emscripten, the GDK, and the Android tools' sdks.json.
struct FakePc {
    std::map<std::string, std::set<std::string>> kids;
    std::map<std::string, std::string> files;
    win::FakeRegistry reg;
    sdk::SystemView view;
    void Add(const std::string& path, const std::string& bytes = "") {
        files[path] = bytes;
        std::string p = path;
        for (std::size_t cut; (cut = p.find_last_of('/')) != std::string::npos; p = p.substr(0, cut)) kids[p.substr(0, cut)].insert(p.substr(cut + 1));
    }
    explicit FakePc(bool empty) {
        view.fs.list = [this](const std::string& d) {
            auto it = kids.find(d);
            return it == kids.end() ? std::vector<std::string>() : std::vector<std::string>(it->second.begin(), it->second.end());
        };
        view.fileExists = [this](const std::string& p) { return files.count(p) > 0; };
        view.readFile = [this](const std::string& p) { auto it = files.find(p); return it == files.end() ? std::string() : it->second; };
        view.registry = &reg;
        view.userData = "C:/Users/dev/AppData/Local";
        if (empty) return;
        const std::string kits = "C:/Program Files (x86)/Windows Kits/10";
        for (const char* v : {"10.0.16299.0", "10.0.22621.0"}) {
            Add(kits + "/Include/" + v + "/um/windows.h");
            Add(kits + "/Lib/" + v + "/um/x64/kernel32.lib");
        }
        Add("C:/Program Files/Microsoft Visual Studio/2022/Community/VC/Tools/MSVC/14.40.33807/bin/Hostx64/x64/cl.exe");
        view.vswhereFound = true;
        sdk::SetVswhereJson(view, "[{\"installationPath\": \"C:\\\\Program Files\\\\Microsoft Visual Studio\\\\2022\\\\Community\", "
                                  "\"installationVersion\": \"17.10.35013.160\", \"displayName\": \"Visual Studio Community 2022\"}]");
        Add("C:/mingw64/bin/g++.exe");
        Add("C:/mingw64/lib/gcc/x86_64-w64-mingw32/12.2.0/.keep");
        view.pathEnv = "C:\\mingw64\\bin;C:\\Windows";
        Add("C:/Program Files (x86)/Microsoft GDK/241000/GRDK/.keep");
        Add(view.userData + "/OkaySpace/sdks.json",
            "{\"format\": \"okayspace-sdks\", \"version\": 1, \"sdks\": [{\"id\": \"android-sdk\", \"name\": \"Android SDK\", \"version\": \"34.0.0\", "
            "\"state\": \"found\"}, {\"id\": \"android-ndk\", \"name\": \"Android NDK\", \"state\": \"missing\", "
            "\"note\": \"Install the NDK with the Android tools.\"}]}");
    }
};

}  // namespace

int main() {
    if (const char* d = std::getenv("OKAY_INSTALLER_SHOTS")) g_shots = d;
    if (!g_shots.empty()) fs::create_directories(g_shots);
    okayuitest::Reset();
    OkayUI::UseLauncherLook(true);   // the launcher's and the editor's look, as the program draws
    const fs::path relDir = fs::temp_directory_path() / ("okayinstall-ui-rel-" + RandomTag());
    const fs::path rel = MakeRelease(relDir / "2.905.0", "2.905.0");
    const fs::path rel2 = MakeRelease(relDir / "2.906.0", "2.906.0");
    Sim sim(W, H);

    // 1. Welcome (simple mode), and its Install button starts the job
    {
        Rig rig("welcome", {}, rel);
        InstallerWindow win(rig.st);
        win.SetRunJobs(false);
        CHECK(win.model().page() == Page::Welcome);
        Shot(sim, win, "1-welcome");
        ClickFooter(sim, win, 48);   // "Install" (96 px wide)
        CHECK_MSG(win.model().page() == Page::Progress, PageName(win.model().page()));
    }
    // 2. Options (advanced), 3. Licence
    {
        Rig rig("options", {}, rel);
        InstallerWindow win(rig.st);
        win.SetRunJobs(false);
        win.model().Go(Page::Options);
        win.model().components[4].on = true;
        win.model().desktop = true;
        Shot(sim, win, "2-options");
        win.model().SetScope(Scope::AllUsers);
        win.model().channel = Channel::Experimental;
        Shot(sim, win, "2b-options-everyone-experimental");
        win.model().Go(Page::Licence);
        Shot(sim, win, "3-licence");
        ClickFooter(sim, win, 48);   // "Back"
        CHECK(win.model().page() == Page::Options);
        // Install without the licence accepted: refused with a reason, still on Options
        ClickFooter(sim, win, 48);
        CHECK(win.model().page() == Page::Options);
    }
    // 4. Progress: a job running (frozen at 46 %), then paused
    {
        Rig rig("progress", {}, rel);
        InstallerWindow win(rig.st);
        win.SetRunJobs(false);
        std::string why;
        CHECK(win.model().RequestInstall(true, why));
        ProgressSnapshot p;
        p.phase = Phase::Getting;
        p.bytesDone = 210u << 20;
        p.bytesTotal = 456u << 20;
        p.current = "Tools/OkayEngine.exe";
        win.FreezeProgress(p);
        Shot(sim, win, "4-progress");
        p.paused = true;
        win.FreezeProgress(p);
        Shot(sim, win, "4b-progress-paused");
    }
    // 5. A real install through the window (the job on its worker thread), then Done
    fs::path installedBase;
    {
        Rig rig("real", {}, rel);
        InstallerWindow win(rig.st);
        std::string why;
        CHECK(win.model().RequestInstall(true, why));
        WaitForJob(sim, win);
        CHECK_MSG(win.model().page() == Page::Done && win.ExitCode() == 0, win.model().result().message);
        Shot(sim, win, "5-done");
        // 6. Maintenance: the same window, back to the installs; then a window started with another version's installer
        win.model().Go(Page::Maintenance);
        Shot(sim, win, "6-maintenance-same-version");
        win.model().RequestModify();
        Shot(sim, win, "7-modify");
        win.model().Back();
        win.model().RequestUninstall();
        Shot(sim, win, "8-uninstall-confirm");
        ClickFooter(sim, win, 48);   // "Uninstall": runs on the worker thread
        WaitForJob(sim, win);
        CHECK_MSG(win.model().page() == Page::Done && win.model().installs().empty(), win.model().result().message);
        Shot(sim, win, "9-uninstalled");
    }
    {
        Rig rig("maint", {}, rel);
        Session s(rig.st.env, &rig.st.source);
        JobRequest j;
        j.action = Action::Install;
        CHECK(s.Run(j).ok());
        Rig other("maint2", {}, rel2);
        other.st.platform.reset(new FakePlatform(rig.base));   // the same machine
        other.st.env.platform = other.st.platform.get();
        InstallerWindow win(other.st);
        win.SetRunJobs(false);
        CHECK(win.model().page() == Page::Maintenance && win.model().CanUpdateSelected());
        Shot(sim, win, "6b-maintenance-other-version");
        // 10. Error: a job that failed
        JobResult bad;
        bad.exitCode = kExitRolledBack;
        bad.message = "Nothing was changed: could not get \"Tools/OkayEngine.exe\": the server answered 503.";
        bad.logFile = rig.base / "logs" / "install-20261130T120000Z.log";
        win.model().JobFinished(bad);
        Shot(sim, win, "10-error");
        // 11. Recovery: a crash in the middle of an update (its one step: the two releases differ only in their record)
        rig.st.env.fault = [](const std::string& p) { return p == "op0:after" ? Fault::Crash : Fault::None; };
        Session u(rig.st.env, &other.st.source);
        j.action = Action::Update;
        j.root = rig.base / "home" / "programs" / "OkaySpace";
        const JobResult ur = u.Run(j);
        CHECK_MSG(ur.outcome == Outcome::Crashed, ur.message);
        InstallerWindow rec(other.st);
        rec.SetRunJobs(false);
        CHECK(rec.model().page() == Page::Recovery);
        Shot(sim, rec, "11-recovery");
        ClickFooter(sim, rec, 48);   // "Finish it"
        CHECK(rec.model().page() == Page::Progress && rec.model().job().recover == RecoverChoice::Finish);
    }
    // 12. Development tools (stage 5): reached from Welcome's link (Go), every target on a developer's PC, the details, then
    // a fresh PC with only Windows chosen; Back returns to Welcome, Check again checks again.
    {
        Rig rig("tools", {}, rel);
        FakePc pc(false), fresh(true);
        InstallerWindow win(rig.st);
        win.SetRunJobs(false);
        int checks = 0;
        sdk::SystemView* use = &pc.view;
        win.SetToolsCheck([&](unsigned t) { ++checks; return sdk::MakeStandardRegistry(*use).Check(t); });
        CHECK(win.tools().targets() == sdk::kWindows);   // nothing saved yet
        win.model().Go(Page::Tools);
        std::string why;
        for (unsigned t : {sdk::kWeb, sdk::kXbox, sdk::kAndroid}) CHECK(win.tools().SetTarget(t, true, why));
        Shot(sim, win, "12-tools");
        if (!g_shots.empty()) {   // the whole page at once (a tall window), for the owner's pictures
            const float tallH = 1700.0f;
            Sim tall(W, tallH);
            tall.Frames(3, [&] { win.Frame(0, 0, W, tallH); });
            const std::string p = g_shots + "/12-tools-whole-page.png";
            std::printf("%s %s\n", okayuitest::WritePng(p, tall.Draw(10, 10, 10)) ? "wrote" : "FAILED to write", p.c_str());
        }
        CHECK(win.model().page() == Page::Tools && win.tools().HasReport() && win.tools().report().perTarget.size() == 4);
        CHECK_MSG(checks >= 1, std::to_string(checks));
        const sdk::Report& rep = win.tools().report();
        CHECK(rep.perTarget[0].ready && !rep.perTarget[1].ready && rep.perTarget[2].ready && !rep.perTarget[3].ready);
        win.tools().details = true;
        Shot(sim, win, "12b-tools-details");
        use = &fresh.view;
        win.tools().details = false;
        for (unsigned t : {sdk::kWeb, sdk::kXbox, sdk::kAndroid}) CHECK(win.tools().SetTarget(t, false, why));
        Shot(sim, win, "12c-tools-fresh-pc-windows");
        CHECK(win.tools().report().perTarget.size() == 1 && win.tools().report().perTarget[0].rows.size() == 3);
        const int before = checks;
        ClickFooter(sim, win, 96 + 10 + 60);   // "Check again" (left of "Back")
        sim.Frames(2, [&] { win.Frame(0, 0, W, H); });
        CHECK_MSG(checks == before + 1, std::to_string(checks - before));
        ClickFooter(sim, win, 48);   // "Back"
        CHECK_MSG(win.model().page() == Page::Welcome, PageName(win.model().page()));
        // The choice was saved for the next start (and for --sdks).
        InstallerWindow next(rig.st);
        CHECK(next.tools().targets() == sdk::kWindows);
    }
    std::error_code ec;
    fs::remove_all(relDir, ec);
    std::printf("installer_app_ui: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
