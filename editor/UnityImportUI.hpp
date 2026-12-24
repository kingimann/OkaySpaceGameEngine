#pragma once
// File > Import Unity Project...: pick the folder, say what will be replaced, convert (okay/Scene/UnityFiles.hpp) and
// show the report. The conversion is the engine's; this only asks and draws.
#include <string>

namespace oked {

/// Ask for a Unity project folder, then open the window. `projectDir` is the open project ("" = none: says to open one).
void PickUnityProject(const std::string& projectDir);
/// Draw the window when it is open. Call once a frame, beside the other question windows.
void DrawUnityImport();

}  // namespace oked
