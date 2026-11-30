// File > Game Installer... in a build without OkayInstaller (OKAY_BUILD_INSTALLER=OFF): the menu item stays and says why it
// does nothing. The real window is InstallerBuilderPanel.cpp. Our own code.
#include "InstallerBuilderHook.hpp"

#include "ConsolePanel.hpp"   // ConsoleLog

namespace oked::instbuild {

void Open() { ConsoleLog("Game Installer: this editor was built without OkayInstaller (OKAY_BUILD_INSTALLER=OFF).", 1); }
bool IsOpen() { return false; }
void DrawWindow(const PanelFacts&) {}

}  // namespace oked::instbuild
