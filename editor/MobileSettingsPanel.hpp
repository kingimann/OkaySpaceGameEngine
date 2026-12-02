#pragma once
// Project Settings > Mobile (feature map 37.10): draws the project's okay::mobile::Settings (okay/Platform/MobileSettings.hpp) and
// their checks. editor/main.cpp calls it inside Project Settings and saves the project when it returns true.
#include "okay/Platform/MobileSettings.hpp"

namespace oked {
/// Edit `s` in place; true when something changed this frame.
bool DrawMobileProjectSettings(okay::mobile::Settings& s);
}
