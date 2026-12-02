#pragma once
// Game cover art that the launcher and OkayConsole draw the same way: where a game's cover image is, an image file decoded and
// fitted to a size, a picture cropped to fill a box, the art a game without a cover gets, and the stable colour of a name.
// Moved out of launcher/main.cpp, launcher/ChatText.cpp and launcher/CoverArtAvatars.cpp (2026-11-30) so both programs share
// one copy; the texture caches stay with each program (they own their painters). Drawing through Dear ImGui's names
// (OkayUI's imgui.h first on the include path).
#include "imgui.h"
#include "okay/Platform/Painter.hpp"   // okay::platform::Painter: a cover made into a texture of a program's painter

#include <filesystem>
#include <string>
#include <vector>

namespace okaycover {

/// The places a game's cover image may be, in order: <stem>.png / .jpg beside the scene, cover.png / .jpg / .jpeg there,
/// and for an export (scene in Data/ or <Game>_Data/) cover.* beside its program.
std::vector<std::filesystem::path> CoverCandidates(const std::string& scenePath);
/// An image file decoded to a malloc'd RGBA8 buffer (free with std::free), its longest side at most `maxSide` (0 = as is,
/// area-averaged down); nullptr on failure.
unsigned char* LoadRgbaFile(const std::string& path, int* w, int* h, int maxSide = 0);
/// An image file (PNG, JPEG and the rest okay::DecodeImageFile reads) as a texture of `painter`, at most `maxSide` pixels on
/// its long side, its size in `w` and `h`; null when it does not decode. A chat photo is drawn from this.
okay::ui2d::Tex LoadImageTexture(okay::platform::Painter& painter, const std::string& file, int* w, int* h, int maxSide);
/// A game's cover (the first of CoverCandidates that decodes, at most 1024 pixels on its long side) as a texture of
/// `painter`, its size in `w` and `h`; null when it has none. OkayConsole and the Engine C interface cache what it returns.
okay::ui2d::Tex LoadCoverTexture(okay::platform::Painter& painter, const std::string& scenePath, int* w, int* h);
/// The stable colour of a name (a user, a game): the same name gives the same colour everywhere.
ImVec4 NameColor(const std::string& s);
/// A `texW` x `texH` picture filling a..b, cropped to keep its shape (the middle of a wider or taller picture).
void DrawCoverFill(ImDrawList* dl, ImTextureID tex, int texW, int texH, ImVec2 a, ImVec2 b, float rounding, int flags = 0);
/// The art a game without a cover gets: a deep panel in the game's own colour (NameColor), two soft orbs (one mixed with
/// `accent`) and its initials, large (`initials` false: without them, for art behind a whole screen). Drawn inside a..b only.
void DrawCoverPlaceholder(ImDrawList* dl, const std::string& name, const ImVec4& accent, ImVec2 a, ImVec2 b, float rounding, int flags = 0,
                          bool initials = true);

}  // namespace okaycover
