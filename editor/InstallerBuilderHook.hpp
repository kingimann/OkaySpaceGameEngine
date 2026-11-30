#pragma once
// File > Game Installer...: the editor's whole hook into the installer builder (OkayInstaller stage 4). main.cpp includes only
// this: one menu item calls Open(), one call to DrawWindow() per frame. The window is InstallerBuilderPanel.cpp (or
// InstallerBuilderStub.cpp in a build without OkayInstaller). No installer header here, so main.cpp builds either way.
#include <string>

namespace oked::instbuild {

/// What the Build window knows, for the beginner defaults.
struct BuildFacts {
    std::string projectDir;
    std::string gameName;      ///< the Build window's product name
    std::string version;       ///< its version ("1.0.0")
    std::string company;       ///< its company
    std::string outputDir;     ///< its output folder, as typed (relative = inside the project)
};

struct PanelFacts : BuildFacts {
    std::string editorDir;     ///< the editor's folder (OkayInstaller.exe is beside it in a release)
};

void Open();
bool IsOpen();
/// The window, when open. Call once per frame.
void DrawWindow(const PanelFacts& facts);

}  // namespace oked::instbuild
