#pragma once
// OkayInstaller's window: the pages of Model.hpp drawn with OkayUI, our own UI toolkit, in the same design as the launcher
// and the editor (OkayUI::design: the person's appearance.json; okayuiapp::FollowDesignColours, shared/OkayUIAppKit.hpp).
// A job runs on a worker thread (okay::thr) while the page shows its progress; an install for everyone from a process
// without administrator rights runs as an elevated copy of the program instead (Program.hpp). Our own code.
#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <utility>

#include "BrandLook.hpp"
#include "okayinstall/app/Model.hpp"
#include "okayinstall/app/Program.hpp"
#include "okayinstall/app/ToolsModel.hpp"

namespace okayinstall::app {

class InstallerWindow {
public:
    explicit InstallerWindow(ProgramState& state);
    ~InstallerWindow();   // cancels a running job and waits for it (everything is put back)
    InstallerWindow(const InstallerWindow&) = delete;
    InstallerWindow& operator=(const InstallerWindow&) = delete;

    /// Draw the current page over (x, y, w, h); starts and collects jobs.
    void Frame(float x, float y, float w, float h);
    bool WantsQuit() const { return quit_; }
    std::string WindowTitle() const;
    Model& model() { return model_; }
    /// The exit code the program ends with (the last job's; 0 when none ran).
    int ExitCode() const { return exitCode_; }

    // Tests and pictures: show a fixed progress instead of a running job's, and do not start jobs (the test runs them).
    void FreezeProgress(const ProgressSnapshot& p) { frozen_.reset(new ProgressSnapshot(p)); }
    void SetRunJobs(bool on) { runJobs_ = on; }
    /// How the game's logo and background become textures (main.cpp: the window's painter). Without one the pages show
    /// the game's name and colours only.
    void SetTextureMaker(MakeTextureFn make) { makeTex_ = std::move(make); picturesTried_ = false; }
    /// The look in use (branded or plain) and where the last frame put the pictures (tests paste them there).
    const BrandLook& Look() const { return look_; }
    const BrandRects& LastBrandRects() const { return rects_; }
    bool JobRunning() const;

    /// The Development tools page (stage 5).
    ToolsModel& tools() { return tools_; }
    /// Tests and pictures: check with this instead of this PC (CheckDevelopmentTools). Runs on the worker thread like the real
    /// one, or at once when SetRunJobs(false).
    void SetToolsCheck(std::function<sdk::Report(unsigned)> check) { toolsCheck_ = std::move(check); }
    bool ToolsChecking() const { return toolsThread_ != nullptr; }

private:
    void StartJob();
    void PollJob();
    static int JobThread(void* self);
    void StartToolsCheck();
    void PollToolsCheck();
    void DrawTools();
    static int ToolsThread(void* self);

    ProgramState& st_;
    Model model_;
    std::unique_ptr<Session> session_;
    void* thread_ = nullptr;            // okay::thr::Thread
    JobRequest running_;
    JobResult jobResult_;
    std::atomic<bool> jobDone_{false};
    std::unique_ptr<ProgressSnapshot> frozen_;
    bool runJobs_ = true;
    bool quit_ = false;
    int exitCode_ = 0;
    std::string notice_;                // a refused button's reason, shown under the page
    MakeTextureFn makeTex_;
    bool picturesTried_ = false;
    BrandPicture logo_, background_;
    BrandLook look_;
    BrandRects rects_;
    ToolsModel tools_;
    std::function<sdk::Report(unsigned)> toolsCheck_;
    void* toolsThread_ = nullptr;       // okay::thr::Thread
    unsigned toolsTargets_ = 0;
    sdk::Report toolsResult_;
    std::atomic<bool> toolsDone_{false};
    char folderBuf_[2048] = {};
    std::string folderShown_;
};

/// The whole program with a window (main.cpp): RunProgram from shared/OkayUIFrameLoop.hpp around an InstallerWindow.
/// `maxFrames` > 0 ends after that many frames (a start-and-quit check). Returns the exit code.
int RunInstallerWindow(ProgramState& state, int maxFrames);

}  // namespace okayinstall::app
