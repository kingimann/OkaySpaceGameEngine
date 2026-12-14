// Publishing Manager: the editor's headless export and existing content folders (PublishingExport.hpp). Our own code.
#include "PublishingExport.hpp"

#include "Process.hpp"    // tools/okay-cli: okaycli::Child
#include "SteamCmd.hpp"   // MeasureContent
#include "FileDialog.hpp" // shared/: okay::filedialog::MatchPattern

#include <cctype>
#include <system_error>

namespace okaypub {

std::vector<std::string> ExportArgv(const ExportSpec& s) {
    if (s.editor.empty() || s.scene.empty() || s.outDir.empty()) return {};
    std::vector<std::string> a = {s.editor, "--build-game", s.scene, s.outDir};
    if (!s.name.empty()) { a.push_back("--name"); a.push_back(s.name); }
    if (!s.layout.empty()) { a.push_back("--layout"); a.push_back(s.layout); }
    if (!s.version.empty()) { a.push_back("--version"); a.push_back(s.version); }
    if (s.buildNumber >= 0) { a.push_back("--build-number"); a.push_back(std::to_string(s.buildNumber)); }
    if (!s.reportFile.empty()) { a.push_back("--report"); a.push_back(s.reportFile); }
    return a;
}

std::string FindEditorBeside(const fs::path& launcherDir) {
#if defined(_WIN32)
    const char* names[] = {"OkayEngine.exe"};
#else
    const char* names[] = {"OkayEngine", "okay-editor"};
#endif
    std::error_code ec;
    for (const char* n : names)
        if (fs::is_regular_file(launcherDir / n, ec)) return (launcherDir / n).string();
    return {};
}

ExportJob::ExportJob() = default;
ExportJob::~ExportJob() {
    if (child_ && running_) child_->Stop();
}

bool ExportJob::Start(const ExportSpec& s, std::string& error) {
    if (running_) { error = "An export is still running."; return false; }
    const std::vector<std::string> argv = ExportArgv(s);
    if (argv.empty()) { error = "Pick the editor, the start scene and the output folder first."; return false; }
    spec_ = s;
    partial_.clear();
    error_.clear();
    lines_.clear();
    done_ = ok_ = cancelled_ = false;
    std::error_code ec;
    fs::create_directories(fs::u8path(s.outDir), ec);
    child_.reset(new okaycli::Child());
    if (!child_->Start(argv, "", error)) { child_.reset(); return false; }
    running_ = true;
    return true;
}

bool ExportJob::Poll() {
    if (!running_ || !child_) return false;
    std::string out, err;
    const bool still = child_->Poll(out, err);
    for (const std::string* s : {&out, &err})
        for (char c : *s) {
            if (c == '\n' || c == '\r') { if (!partial_.empty()) lines_.push_back(partial_); partial_.clear(); }
            else partial_.push_back(c);
        }
    if (!still) {
        if (!partial_.empty()) { lines_.push_back(partial_); partial_.clear(); }
        running_ = false;
        done_ = true;
        const int code = child_->ExitCode();
        std::string why;
        if (cancelled_ || child_->Stopped()) error_ = "The export was stopped.";
        else if (code != 0) error_ = "The export failed (exit code " + std::to_string(code) + "). Read its output for the reason.";
        else if (!CheckContentFolder(spec_.outDir, {}, why)) error_ = "The export ended but " + why;
        else ok_ = true;
    }
    return running_;
}

void ExportJob::Cancel() {
    if (!running_ || !child_) return;
    cancelled_ = true;
    child_->Stop();
}

std::vector<std::string> ExportJob::TakeLines() {
    std::vector<std::string> out;
    out.swap(lines_);
    return out;
}

bool CheckContentFolder(const std::string& folder, const std::vector<std::string>& exclusions, std::string& why, std::string* warning) {
    const steam::FolderSize s = steam::MeasureContent(folder, exclusions);
    if (!s.exists) { why = "the folder " + folder + " does not exist."; return false; }
    if (s.files == 0) { why = "the folder " + folder + " has no files to upload."; return false; }
    if (warning) {
        warning->clear();
        bool exe = false;
        std::error_code ec;
        for (fs::directory_iterator it(fs::u8path(folder), ec), end; !ec && it != end; it.increment(ec))
            if (okay::filedialog::MatchPattern("*.exe", it->path().filename().string())) exe = true;
        if (!exe) *warning = "There is no .exe directly in " + folder + "; check that it is the game's folder (fine for a Linux or macOS depot).";
    }
    return true;
}

}  // namespace okaypub
