#pragma once
// A game's branding for OkayInstaller (stage 4, docs/engine/okayinstaller_app.md "Installers for your game"): the name,
// publisher, description, colours, logo, background picture, default scope, shortcuts and, for an online installer, the
// address of the hosted files. The installer program reads it from its payload (the container appended to it, a payload
// file, a payload folder) or from a file next to it, and draws its pages with it. Without one it keeps the plain
// OkaySpace look.
//
//   installer-branding.json   UTF-8 JSON (below)
//   branding/logo.png         optional: shown in the header (at most 1024 x 1024)
//   branding/background.png   optional: shown behind the Welcome page (at most 4096 x 4096)
//
//   { "format": "okay-installer-branding", "formatVersion": 1,
//     "productName": "Star Miner", "publisher": "Okay Games", "version": "1.2.0", "description": "...",
//     "website": "https://example.com",                       (optional, shown as text; never opened by itself)
//     "accent": "#3a7bd5", "header": "#14202e",               (optional colours, #rrggbb)
//     "logo": "branding/logo.png", "background": "branding/background.png",   (optional)
//     "scope": "user" | "system",                             (optional: the default; the person or --scope can change it)
//     "desktopShortcut": true,                                (the window's default; --quiet needs --desktop-shortcut)
//     "shortcuts": [ { "name": "Star Miner", "target": "StarMiner.exe", "startMenu": true, "desktop": true } ],
//     "onlineUrl": "https://example.com/starminer/{channel}",  (online installer only: where the files are)
//     "manifestSha256": "<64 hex>" }                          (online installer only: pins the hosted manifest)
//
// Reading is strict (the file is untrusted): every text is length-capped and free of control characters, colours are
// exactly #rrggbb, picture names are the two fixed names, shortcut targets are safe relative paths (SafePath.hpp), the
// address must pass the same rule as --source-url (https, or http to this computer), and the pin is 64 hex digits.
// Pictures must be PNG files: PngInfo checks the signature and the IHDR chunk (PNG specification, 2nd edition, sections
// 5.2 and 11.2.2) here; the editor and the window also decode them fully with the engine's own decoder (okay::DecodeImage).
// Our own design.
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "okayinstall/Manifest.hpp"

namespace okayinstall::app {

inline constexpr const char* kBrandingName = "installer-branding.json";
inline constexpr const char* kBrandLogoName = "branding/logo.png";
inline constexpr const char* kBrandBackgroundName = "branding/background.png";
inline constexpr std::size_t kMaxBrandingBytes = 256u << 10;
inline constexpr std::size_t kMaxBrandPngBytes = 8u << 20;
inline constexpr int kMaxLogoSide = 1024;
inline constexpr int kMaxBackgroundSide = 4096;
inline constexpr std::size_t kMaxShortcuts = 8;

struct BrandShortcut {
    std::string name;        ///< the shortcut's name in the Start menu and on the desktop
    std::string target;      ///< the program, relative to the install folder ("StarMiner.exe", "bin/Game.exe")
    bool startMenu = true;
    bool desktop = true;
};

struct Branding {
    std::string productName, publisher, version, description, website;
    bool hasAccent = false, hasHeader = false;
    std::uint32_t accent = 0, header = 0;      ///< 0xRRGGBB
    std::string logo, background;              ///< kBrandLogoName / kBrandBackgroundName, or "" for none
    bool scopeSet = false;
    Scope scope = Scope::PerUser;
    bool desktopShortcut = true;
    std::vector<BrandShortcut> shortcuts;
    std::string onlineUrl, manifestSha256;
};

/// "#3a7bd5" -> 0x3a7bd5. False for anything else.
bool ParseColour(std::string_view text, std::uint32_t& rgb);
std::string ColourText(std::uint32_t rgb);   ///< "#3a7bd5"

bool ParseBranding(std::string_view text, Branding& out, std::string& err);
/// Pretty-printed, stable order. Call ValidateBranding first.
std::string WriteBranding(const Branding& b);
bool ValidateBranding(const Branding& b, std::string& err);

/// What the PNG header says. False with a plain reason for anything that is not a PNG file (a JPEG renamed to .png, a
/// truncated file, an IHDR with an impossible bit depth or size).
struct PngHeader { int width = 0, height = 0, bitDepth = 0, colourType = 0; bool interlaced = false; };
bool PngInfo(const std::vector<std::uint8_t>& bytes, PngHeader& out, std::string& err);
/// PngInfo plus the size limit for that picture (`maxSide`). `what` names it in the reason ("The logo").
bool CheckBrandPng(const std::vector<std::uint8_t>& bytes, int maxSide, const std::string& what, std::string& err);

/// A branding as read from a payload: the block and its pictures' bytes (each checked by CheckBrandPng).
struct LoadedBranding {
    bool has = false;
    Branding branding;
    std::vector<std::uint8_t> logoPng, backgroundPng;
    std::string problem;     ///< a branding was there but was refused (the plain look is used, the reason is logged)
};

}  // namespace okayinstall::app
