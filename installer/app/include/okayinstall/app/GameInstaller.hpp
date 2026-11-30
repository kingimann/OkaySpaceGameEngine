#pragma once
// The installer builder for games exported from OkayEngine (stage 4, docs/engine/okayinstaller_app.md "Installers for your
// game"). It reuses the stage 3 program as the engine: a game's installer IS OkayInstaller with the game's files, its
// branding and its licence in the OKPK container (Container.hpp) appended to it. Nothing here is a second installer.
//
//   GameInstallerSettings   what the developer chose, saved with the project (ProjectSettings/installer.json): the name,
//                           publisher, version, description, logo, background, colours, licence, default folder and scope,
//                           optional components (groups of exported files by pattern), shortcuts, online or offline
//   MakeGameManifest        the schema 2 manifest (installer/core Manifest.hpp) of an exported game folder
//   BuildGameInstaller      <Game>-Setup.exe (offline: everything appended), and optionally <Game>-Setup-Online.exe (the
//                           program with only its branding and the address) plus online/ (the files and their manifest,
//                           to upload to that address)
//
// The editor calls this (editor/InstallerBuilderPanel.cpp) with the engine's PNG decoder and DEFLATE encoder; the test
// tool (tools/game_installer_tool.cpp) does the same. No Python at run time. Our own design.
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "okayinstall/Manifest.hpp"
#include "okayinstall/app/Branding.hpp"
#include "okayinstall/app/Container.hpp"

namespace okayinstall::app {

/// The settings file's name inside the project's ProjectSettings folder (or .okay/ in an older project).
inline constexpr const char* kGameInstallerSettingsName = "installer.json";

/// An optional part of the game the person can leave out (or a required one the developer names), and which exported
/// files belong to it. Patterns are matched against the path inside the export, with '/' between folders:
///   "Movies/"       everything in that folder        "*.mp4"   any file ending in .mp4 at the top
///   "**/*.mp4"      .mp4 anywhere                    "Data/*.pak"   '*' and '?' never cross a '/'; "**" does
/// A file belongs to the first group with a matching pattern; files of no group are the game itself ("game", required).
struct InstallerGroup {
    std::string id;                    ///< a-z 0-9 _ - (made from the name when empty)
    std::string name, description;
    bool required = false;
    bool selectedByDefault = true;
    std::vector<std::string> patterns;
};

struct GameInstallerSettings {
    // ---- the simple part (beginners) ----
    std::string productName;           ///< "" = the Build window's product name
    std::string publisher;
    std::string version = "1.0.0";
    std::string description;
    std::string logo, background;      ///< PNG files; relative to the project or absolute ("" = none)
    std::string accent = "#3a7bd5";
    std::string header = "#16202b";
    std::string licenceText;           ///< shown before installing; licenceFile wins when set
    std::string licenceFile;
    bool offline = true;               ///< <Game>-Setup.exe with everything in it
    // ---- Advanced ----
    std::string productId;             ///< "" = made from the name (keep it the same across versions: it finds the install)
    std::string installFolder;         ///< the default folder's name ("" = made from the name)
    bool forEveryone = false;          ///< the default scope (the person can change it; --scope too)
    std::string website;
    std::vector<InstallerGroup> groups;
    std::vector<BrandShortcut> shortcuts;   ///< empty: one shortcut named after the game to its program at the top
    bool desktopShortcut = true;            ///< the window's default for desktop shortcuts
    bool online = false;               ///< also <Game>-Setup-Online.exe and the online/ folder to upload
    std::string onlineUrl;             ///< where online/ will be (https://...; "{channel}" allowed)
    bool pinManifest = true;           ///< the online installer refuses a manifest other than the one built with it
    bool compress = true;              ///< deflate entries that get smaller
    std::string exportFolder;          ///< the exported game ("" = the last Desktop build's folder)
    std::string outputFolder = "Builds/Installer";   ///< relative to the project, or absolute
};

bool ParseGameInstallerSettings(const std::string& text, GameInstallerSettings& out, std::string& err);
std::string WriteGameInstallerSettings(const GameInstallerSettings& s);

/// The problems that stop a build, each one plain sentence (empty = fine). Checks the texts, version, colours, ids,
/// patterns, the address. Files (pictures, the export) are checked by BuildGameInstaller.
std::vector<std::string> CheckGameInstallerSettings(const GameInstallerSettings& s);

/// "Star Miner: Deluxe" -> "star-miner-deluxe" (a-z 0-9 '-', at most 64; "game" when nothing is left).
std::string ProductIdFrom(const std::string& name);
/// "Star Miner: Deluxe" -> "Star Miner Deluxe": a folder name Windows accepts.
std::string FolderNameFrom(const std::string& name);
/// "Star Miner: Deluxe" -> "StarMinerDeluxe": for <Game>-Setup.exe.
std::string FileStemFrom(const std::string& name);
/// The pattern rules above.
bool MatchGroupPattern(const std::string& pattern, const std::string& path);

/// A full image check beyond the PNG header (the editor decodes with okay::DecodeImage). False with a reason.
using ImageCheckFn = std::function<bool(const std::vector<std::uint8_t>& png, std::string& err)>;

/// The manifest of the game exported in `exportDir`: every file (links refused), its size and SHA-256, its group.
bool MakeGameManifest(const GameInstallerSettings& s, const fs::path& exportDir, Manifest& out, std::string& err);
/// The branding block the settings give (without pictures when has* is false).
Branding BrandingFrom(const GameInstallerSettings& s, bool hasLogo, bool hasBackground);

struct GameBuildInput {
    GameInstallerSettings settings;
    fs::path projectDir;               ///< relative settings paths are inside it
    fs::path exportDir;                ///< the exported game
    fs::path installerProgram;         ///< OkayInstaller.exe (without a payload) to build on
    fs::path outDir;                   ///< where the results go
    ImageCheckFn checkImage;
    CompressFn compress;
    WriteProgressFn progress;
};

struct GameBuildResult {
    bool ok = false;
    std::string error;
    fs::path setupExe, onlineStub, onlineFolder;
    Manifest manifest;
    std::string manifestSha256;
    std::uint64_t setupBytes = 0;
    std::vector<std::string> notes;    ///< plain lines for the log (what was built, what to upload, how to run it quietly)
};

/// Build the installers (see the top of the file). Files are written next to their final names and renamed into place.
bool BuildGameInstaller(const GameBuildInput& in, GameBuildResult& out);

/// The command line that installs the built game with no window (for the developer's documentation and the panel).
std::string QuietCommandLine(const GameBuildResult& r, const GameInstallerSettings& s);

}  // namespace okayinstall::app
