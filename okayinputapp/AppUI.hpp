#pragma once
// OkayInput.exe's window, drawn with OkayUI (stage 7, docs/engine/input_plan.md section 8). Everything it shows and does
// goes through AppModel; this file only draws. The Controllers tab is the launcher's Controllers page
// (shared/ControllersPageUI.hpp: device list, live view, remapping editor), pointed at the chosen profile's file.
#include "AppModel.hpp"
#include <string>

namespace okaycontrollers { struct PageState; }

namespace okay::inputapp {

struct UiState;
/// The window's own state (tabs, the new-profile field, the Controllers page's state).
UiState* MakeUiState();
void FreeUiState(UiState* st);

/// Draw the whole window over (0, 0, W, H) and act on what the person did. Between OkayUI's BeginFrame and EndFrame.
void DrawApp(AppModel& model, UiState& st, float W, float H);

} // namespace okay::inputapp
