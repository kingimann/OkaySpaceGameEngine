#pragma once
// Build Settings > Android (AndroidBuildPage.cpp): the app's settings, signing, the Android tools, devices, and the
// Build APK / Build and Run / Debug buttons with their progress and log. BuildSettingsWindow.cpp calls it for the page.
#include "BuildSettingsWindow.hpp"

namespace oked {
void DrawAndroidPage(BuildWindowCtx& c);
/// Tests: while set, each drawn frame adds to `problems` every field whose text is cut off and every row that runs past the
/// right edge (null: off).
void AndroidPageLayoutCheck(std::vector<std::string>* problems);
}
