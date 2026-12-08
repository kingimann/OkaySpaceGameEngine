#pragma once
// Lighting > Graphics features: OkayRenderer's switches (okay/Core/DisplaySettings.hpp, "OkayRenderer's feature switches")
// with the quality level they come from. The model, its saving and its checks are in the engine (tests/test_display_settings.cpp);
// the Scene and Game views follow a change on their next frame (SceneRenderer::FollowSettings). This file only draws them.
#include <string>

namespace oked {
/// Draw the section's contents; true when a setting changed this frame (the caller saves the editor's settings).
bool DrawRendererSwitches();
/// The same in a window of its own (View > Rendering & Performance > Graphics features); true when a setting changed.
bool DrawRendererWindow(bool* open);
/// The editor's settings file lines for them ("rquality N" when a level was chosen, "r_<key> V" per own choice).
std::string RendererSettingLines();
/// Read one such line; false when `key` is not one of them.
bool ApplyRendererSetting(const std::string& key, int value);
}
