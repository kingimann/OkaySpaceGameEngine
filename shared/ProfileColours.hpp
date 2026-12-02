#pragma once
// The profile colours people pick for their banner and accents (profiles.accent holds the index): one table for the launcher's
// Account page and public profiles (launcher/LauncherShared.hpp builds kAccentPresets from it) and the Engine C interface
// (okay_profile_color, the mobile app's profile). Moved here from LauncherShared.hpp so a program without Dear ImGui's names
// can read it. Plain data, our own values. No <mutex>/<thread> (rule 21a).

namespace okay::profilecolours {

struct Colour {
    const char* name;
    float r, g, b;      // the colour (0..1)
    float dr, dg, db;   // its darker partner
};

// theme-allow-begin: the accent colours people pick
inline constexpr Colour kAll[] = {
    {"Classic", 0.235f, 0.475f, 0.800f, 0.172f, 0.360f, 0.600f},   // muted selection blue (default)
    {"Blue", 0.26f, 0.59f, 0.98f, 0.19f, 0.43f, 0.72f},
    {"Teal", 0.18f, 0.78f, 0.74f, 0.13f, 0.56f, 0.53f},
    {"Violet", 0.56f, 0.46f, 0.96f, 0.40f, 0.33f, 0.70f},
    {"Green", 0.36f, 0.80f, 0.46f, 0.26f, 0.58f, 0.33f},
    {"Amber", 0.95f, 0.66f, 0.26f, 0.70f, 0.48f, 0.19f},
    {"Rose", 0.96f, 0.42f, 0.56f, 0.70f, 0.30f, 0.41f},
};
// theme-allow-end
inline constexpr int kCount = (int)(sizeof(kAll) / sizeof(kAll[0]));

/// The colour for a saved index (anything out of range is the default, as the launcher's clamp has it).
inline const Colour& At(int index) { return kAll[index < 0 ? 0 : index >= kCount ? kCount - 1 : index]; }

}  // namespace okay::profilecolours
