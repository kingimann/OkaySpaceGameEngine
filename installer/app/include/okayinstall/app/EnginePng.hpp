#pragma once
// The full check of a game's picture with the engine's own decoder (okay/Core/ImageDecode.hpp): it must be a PNG and decode.
// Branding.hpp's CheckBrandPng checks the header only (the installer library links no engine); the editor's Game Installer
// window, the okay-game-installer tool and the tests pass this as GameBuildInput::checkImage. Header-only: whoever includes
// it links okay::engine. Our own code.
#include <cstdint>
#include <string>
#include <vector>

#include "okay/Core/ImageDecode.hpp"

namespace okayinstall::app {

inline bool EnginePngCheck(const std::vector<std::uint8_t>& png, std::string& err) {
    if (okay::DetectImageFormat(png.data(), png.size()) != okay::ImageFormat::PNG) { err = "is not a PNG file"; return false; }
    okay::DecodedImage img;
    return okay::DecodeImage(png.data(), png.size(), img, &err);
}

}  // namespace okayinstall::app
