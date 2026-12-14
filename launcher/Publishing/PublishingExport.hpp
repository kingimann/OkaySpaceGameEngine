#pragma once
// Publishing Manager: where a depot's files come from. Either the editor's headless export (the same Build the Build window
// runs: `OkayEngine --build-game SCENE OUT_DIR [--name N] [--layout folder|compact|zip] [--version V] [--build-number N]
// [--report FILE]`, editor/main.cpp RunBuildGameCli; exit code 0 only when the game was built), run through okay's one process
// starter (okaycli::Child, an argument list, no shell), or a folder that already exists (for example build-win-dist/).
// Our own code; no <mutex>/<thread> (CLAUDE.md rule 21a).
#include "PublishingModel.hpp"

#include <memory>
#include <string>
#include <vector>

namespace okaycli { class Child; }

namespace okaypub {

struct ExportSpec {
    std::string editor;       ///< the editor program (OkayEngine.exe)
    std::string scene;        ///< the game's start scene
    std::string outDir;       ///< where the game folder is written: the depot's content root
    std::string name;         ///< "" = the project's
    std::string layout = "folder";
    std::string version;      ///< "" = the project's
    int buildNumber = -1;     ///< -1 = the project's
    std::string reportFile;   ///< "" = none
};

/// The argument list (no shell). Empty when the editor, scene or output folder is missing.
std::vector<std::string> ExportArgv(const ExportSpec& s);

/// The editor beside the launcher (OkayEngine.exe on Windows, OkayEngine elsewhere), or "".
std::string FindEditorBeside(const fs::path& launcherDir);

/// One export, polled once a frame. Not copyable.
class ExportJob {
public:
    ExportJob();
    ~ExportJob();
    ExportJob(const ExportJob&) = delete;
    ExportJob& operator=(const ExportJob&) = delete;
    bool Start(const ExportSpec& s, std::string& error);
    /// True while it runs.
    bool Poll();
    void Cancel();
    bool Running() const { return running_; }
    /// Finished with exit code 0 and a non-empty output folder.
    bool Succeeded() const { return done_ && ok_; }
    bool Done() const { return done_; }
    /// The output folder (use it as the depot's content root) once Succeeded.
    const std::string& OutputFolder() const { return spec_.outDir; }
    /// Plain words when it failed.
    const std::string& Error() const { return error_; }
    std::vector<std::string> TakeLines();

private:
    std::unique_ptr<okaycli::Child> child_;
    ExportSpec spec_;
    std::string partial_, error_;
    std::vector<std::string> lines_;
    bool running_ = false, done_ = false, ok_ = false, cancelled_ = false;
};

/// Check an existing folder as content: it exists and has files (after `exclusions`). `warning` notes a folder with no
/// program in it (.exe on Windows builds). False with `why` when it cannot be used.
bool CheckContentFolder(const std::string& folder, const std::vector<std::string>& exclusions, std::string& why, std::string* warning = nullptr);

}  // namespace okaypub
