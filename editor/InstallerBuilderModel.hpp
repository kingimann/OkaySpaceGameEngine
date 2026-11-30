#pragma once
// File > Game Installer...: the model behind the installer builder window (no drawing; InstallerBuilderPanel.cpp draws it,
// installer/app/tests/test_installer_builder_model.cpp tests it). OkayInstaller stage 4 (docs/engine/okayinstaller_app.md
// section 10): the developer's installer settings, saved with the project in ProjectSettings/installer.json, beginner
// defaults taken from the Build window (name, version, company, output folder), the live preview's text, and the build of
// <Game>-Setup.exe through the installer library (okayinstall::app::BuildGameInstaller), the same code the test tool runs.
// Our own code.
#include <cstdint>
#include <string>
#include <vector>

#include "InstallerBuilderHook.hpp"   // BuildFacts
#include "okayinstall/app/GameInstaller.hpp"

namespace oked::instbuild {

class Model {
public:
    okayinstall::app::GameInstallerSettings s;

    /// Read the project's installer.json (or start from defaults). Re-reads when the project changes. False with `err` for a
    /// file that is there but cannot be read (the defaults are used then and the file is not overwritten until a change).
    bool Load(const BuildFacts& facts, std::string& err);
    const std::string& projectDir() const { return project_; }
    bool loadedFromFile() const { return fromFile_; }
    /// Fill what is empty from the Build window (never overwrites what the developer typed).
    void ApplyDefaults(const BuildFacts& facts);
    /// Write installer.json (ProjectSettings/, or .okay/ in an older project) when something changed. False with `err`.
    bool Save(std::string& err);
    void Touch() { dirty_ = true; }
    bool dirty() const { return dirty_; }
    std::string SettingsPath() const;

    // ---- what the window shows ----
    std::vector<std::string> Problems() const;          ///< the settings' problems, and a missing export or program
    okayinstall::app::Branding PreviewBranding() const; ///< the colours and texts the preview draws
    /// The Welcome page's texts for the live preview (a sample folder for the chosen scope).
    std::string PreviewFolder() const;
    std::string ExportDir() const;                      ///< resolved: the setting, else the Build window's output folder
    std::string OutputDir() const;                      ///< resolved inside the project
    std::string ResolvePath(const std::string& p) const;
    /// A picture's problem now ("" = fine or none chosen): not found, not a PNG, too large, or the engine cannot read it.
    std::string PictureProblem(const std::string& path, bool background) const;
    /// The exported game has a program at its top (a Desktop build); "" when fine.
    std::string ExportProblem() const;

    // ---- the Advanced lists ----
    void AddGroup();
    void RemoveGroup(std::size_t i);
    /// The patterns of a group as one line: "Movies/, *.mp4".
    std::string PatternsText(std::size_t i) const;
    void SetPatternsText(std::size_t i, const std::string& text);
    void AddShortcut();
    void RemoveShortcut(std::size_t i);

    // ---- building ----
    /// The OkayInstaller program the installers are built on: beside the editor (Tools/OkayInstaller.exe in a release;
    /// okay-installer in a Linux build folder), or OKAY_INSTALLER_PROGRAM. "" when none was found.
    static std::string FindInstallerProgram(const std::string& editorDir);
    /// The input for BuildGameInstaller (with the engine's PNG check and DEFLATE when `withEngine`). False with `err` when it
    /// cannot start (problems, no program).
    bool MakeBuildInput(const std::string& installerProgram, okayinstall::app::GameBuildInput& in, std::string& err) const;
    void Finished(const okayinstall::app::GameBuildResult& r);
    const okayinstall::app::GameBuildResult& last() const { return last_; }
    bool built() const { return built_; }
    /// Plain lines for the window after a build (what was made, where, how to run it with no window, what to upload).
    std::vector<std::string> ResultLines() const;

private:
    std::string project_;
    BuildFacts facts_;
    bool dirty_ = false, fromFile_ = false, built_ = false;
    okayinstall::app::GameBuildResult last_;
};

/// The engine's checks and encoder, for MakeBuildInput (InstallerBuilderModel.cpp links the engine).
bool EnginePngCheck(const std::vector<std::uint8_t>& png, std::string& err);

}  // namespace oked::instbuild
