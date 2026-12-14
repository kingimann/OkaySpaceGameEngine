#pragma once
// Publishing Manager: the Steam features catalogue. For each Steam feature it says what the Publishing Manager does itself
// (Direct, through the Web API) and what is done on the Steamworks site (Guided, with Valve's page and the steps), plus the
// helpers that are real: Auto-Cloud root lines to type on the site, a Steam Input in-game actions file skeleton, the
// achievement list from GetSchemaForGame, and the Steam Deck checklist.
//
// Written from Valve's feature pages (features/cloud, features/workshop/implementation, features/steam_controller,
// features/achievements, store/application/dlc, steamhardware/compat, features/multiplayer, marketing reporting pages).
// The Steam Input file layout and the Auto-Cloud root names are from memory and marked unverified. Our own code;
// no <mutex>/<thread> (CLAUDE.md rule 21a).
#include "PublishingModel.hpp"
#include "Storefronts.hpp"
#include "SteamWebApi.hpp"

#include <string>
#include <vector>

namespace okaypub::steam {

struct Feature {
    std::string id;          ///< "achievements", "cloud", "workshop", "multiplayer", "dlc", "input", "deck", "sales"
    std::string name;
    Support here = Support::Guided;   ///< what the Publishing Manager does with it
    std::string managedHere;           ///< plain words: what is done here
    std::string onWebsite;             ///< plain words: what is done on the Steamworks site
    std::string officialUrl;
    std::vector<std::string> steps;    ///< the website steps, in order
};
const std::vector<Feature>& Features();

// ---- Auto-Cloud -------------------------------------------------------------------------------------------------------
struct AutoCloudRoot {
    std::string root;        ///< as the site names it: "App Install Directory", "WinMyDocuments", "WinAppDataLocal", "WinAppDataRoaming",
                             ///< "MacHome", "LinuxHome", "SteamCloudDocuments" (names from memory, unverified)
    std::string subdirectory;   ///< may hold {64BitSteamID} or {Steam3AccountID} for a per-user folder
    std::string pattern;     ///< "*.sav"
    std::string os = "All OSes";
    bool recursive = false;
};
/// The root names offered (unverified, see above).
std::vector<std::string> AutoCloudRootNames();
/// Problems with a root (empty = fine): an unknown root, no pattern, ".." in the folder, a name longer than 260 characters.
std::vector<std::string> CheckAutoCloudRoot(const AutoCloudRoot& r);
/// The lines to type into Steamworks > Steam Cloud > Root Paths, one per root, plus Valve's limits as a reminder.
std::string AutoCloudText(const std::vector<AutoCloudRoot>& roots);

// ---- Steam Input --------------------------------------------------------------------------------------------------------
struct InputAction {
    std::string id;          ///< "jump"
    std::string title;       ///< "Jump"
    std::string kind;        ///< "button", "analog_trigger", "joystick_move", "absolute_mouse"
};
struct InputActionSet {
    std::string id;          ///< "InGameControls"
    std::string title;
    std::vector<InputAction> actions;
};
/// The in-game actions file's name: game_actions_<AppID>.vdf (Valve: kept in controller_config while developing).
std::string InputActionsFileName(std::uint32_t appId);
/// An "In Game Actions" VDF skeleton for these sets, with English localization. Layout from memory (unverified): check it with
/// the Steam Input configurator before shipping it.
std::string InputActionsVdf(const std::vector<InputActionSet>& sets);

// ---- achievements -----------------------------------------------------------------------------------------------------------
/// The schema's achievements as a CSV (api name, display name, description, hidden) for the admin's own records.
std::string AchievementsCsv(const std::vector<AchievementDef>& achievements);
/// Ids the game's scripts use that the published schema does not define, as plain sentences.
std::vector<std::string> MissingAchievements(const std::vector<AchievementDef>& schema, const std::vector<std::string>& usedIds);

// ---- Steam Deck -------------------------------------------------------------------------------------------------------------
struct DeckItem {
    std::string id;          ///< ticked as "deck:<id>" in Product::manualSteps
    std::string category;    ///< "Input", "Display", "Seamlessness", "System support"
    std::string text;
    bool unverified = false;
};
const std::vector<DeckItem>& DeckChecklist();
/// "deck:<id>"
std::string DeckTickId(const std::string& itemId);
/// How many items the product has ticked, of all.
int DeckTicked(const Product& p);

}  // namespace okaypub::steam
