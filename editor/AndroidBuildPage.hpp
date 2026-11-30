#pragma once
// Build Settings > Android (AndroidBuildPage.cpp): the app's settings, signing, the Android tools, devices, and the
// Build APK / Build and Run / Debug buttons with their progress and log. BuildSettingsWindow.cpp calls it for the page.
#include "BuildSettingsWindow.hpp"

namespace oked {
void DrawAndroidPage(BuildWindowCtx& c);
}
