// Publishing Manager: the Steam features catalogue and its helpers (SteamFeatures.hpp). Our own code from Valve's feature pages.
#include "SteamFeatures.hpp"

#include "SteamPipe.hpp"   // VdfText

#include <algorithm>

namespace okaypub::steam {

namespace {
const char* kDoc = "https://partner.steamgames.com/doc/";
}

const std::vector<Feature>& Features() {
    const std::string d = kDoc;
    static const std::vector<Feature> list = {
        {"achievements", "Achievements and stats", Support::Direct,
         "Reads the published achievements and stats (GetSchemaForGame) and lists the ones the game uses but Steam does not define.",
         "Achievements and stats are defined on the site (Achievement / Stats Configuration, CSV import), saved as a draft, and only "
         "live after Publish: the game's calls fail until then.",
         d + "features/achievements",
         {"Open App Admin > Stats & Achievements.", "Add each achievement (unlocked and locked icon) and stat.", "Publish the changes."}},
        {"cloud", "Steam Cloud (Auto-Cloud)", Support::Guided,
         "Writes the Auto-Cloud root path lines from the save folders you list.",
         "Auto-Cloud needs no code: root paths, the byte and file quota are set on the site. Files: names up to 260 characters valid on "
         "every OS, one write at most 100 MiB, a file at most 200 MiB.",
         d + "features/cloud",
         {"Open App Admin > Steam Cloud.", "Set the quota.", "Add each root path line from the Publishing Manager.", "Publish the changes."}},
        {"workshop", "Workshop", Support::Direct,
         "Reads Workshop items (IPublishedFileService/QueryFiles).",
         "The Workshop is switched on and configured on the site; items are made by the game through ISteamUGC (not linked here).",
         d + "features/workshop/implementation",
         {"Enable the Workshop on the site.", "Configure the item visibility and tags.", "Publish the changes."}},
        {"multiplayer", "Multiplayer", Support::Guided,
         "Nothing: the engine's own networking is used; Steam lobbies and sockets need the Steamworks SDK, which stays unlinked.",
         "Lobbies (ISteamMatchmaking, up to 250 users) carry no game traffic; game traffic goes over ISteamNetworkingSockets or game servers.",
         d + "features/multiplayer", {}},
        {"dlc", "DLC", Support::Guided,
         "DLC products here have their own depots and uploads like any product.",
         "Each DLC gets its own app id from \"Add New DLC\" on the base game's associated packages page; its depots are managed under the "
         "base app unless \"Manage DLC depots separately\" is on.",
         d + "store/application/dlc",
         {"Open the base game's Associated Packages & DLC.", "Click \"Add New DLC\".", "Copy the app id into the DLC product here."}},
        {"input", "Steam Input", Support::Guided,
         "Writes a skeleton in-game actions file (game_actions_<AppID>.vdf) from the actions you list.",
         "Official controller configurations are made in the Steam Input configurator and published as official; games without the API "
         "can still ship an official configuration that maps to keyboard, mouse or XInput.",
         d + "features/steam_controller",
         {"Put the actions file in controller_config while developing.", "Make the configuration in the configurator.", "Publish it as official."}},
        {"deck", "Steam Deck", Support::Guided,
         "Keeps the compatibility checklist for you to tick.",
         "Valve reviews the game and gives a badge: Verified, Playable, Unsupported or Unknown. Deck and Steam Machine are rated separately.",
         d + "steamhardware/compat",
         {"Go through the checklist on a Deck.", "Request the review on the site (unverified where the button is)."}},
        {"sales", "Sales and analytics", Support::Direct,
         "Reads sales rows (IPartnerFinancialsService) with a key that has the Financial permission.",
         "Wishlists, traffic and UTM reports are on the site only (Sales & Activation Reports, Marketing & Visibility).",
         d + "webapi/IPartnerFinancialsService", {}},
    };
    return list;
}

// ---- Auto-Cloud -------------------------------------------------------------------------------------------------------
std::vector<std::string> AutoCloudRootNames() {
    return {"App Install Directory", "SteamCloudDocuments", "WinMyDocuments", "WinAppDataLocal", "WinAppDataLocalLow", "WinAppDataRoaming",
            "WinSavedGames", "MacHome", "MacAppSupport", "MacDocuments", "LinuxHome", "LinuxXdgDataHome"};
}

std::vector<std::string> CheckAutoCloudRoot(const AutoCloudRoot& r) {
    std::vector<std::string> out;
    const auto names = AutoCloudRootNames();
    if (std::find(names.begin(), names.end(), r.root) == names.end()) out.push_back("\"" + r.root + "\" is not a root the site offers.");
    if (r.pattern.empty()) out.push_back("Give a file pattern, such as *.sav.");
    if (r.subdirectory.find("..") != std::string::npos) out.push_back("The folder may not go up with \"..\".");
    if (r.subdirectory.size() + r.pattern.size() > 260) out.push_back("The path is longer than 260 characters.");
    return out;
}

std::string AutoCloudText(const std::vector<AutoCloudRoot>& roots) {
    std::string t = "Steam Cloud > Root Paths (type one row per line; root names unverified):\n";
    for (const AutoCloudRoot& r : roots) {
        t += "  Root: " + r.root + " | Subdirectory: " + (r.subdirectory.empty() ? std::string(".") : r.subdirectory) + " | Pattern: " + r.pattern +
             " | OS: " + r.os + " | Recursive: " + (r.recursive ? "yes" : "no") + "\n";
        for (const std::string& p : CheckAutoCloudRoot(r)) t += "    Problem: " + p + "\n";
    }
    t += "Limits (Valve): file names up to 260 characters and valid on every OS; one write at most 100 MiB; a file at most 200 MiB.\n";
    return t;
}

// ---- Steam Input --------------------------------------------------------------------------------------------------------
std::string InputActionsFileName(std::uint32_t appId) { return "game_actions_" + std::to_string(appId) + ".vdf"; }

std::string InputActionsVdf(const std::vector<InputActionSet>& sets) {
    std::string t = "// Steam Input in-game actions, written by the OkaySpace Publishing Manager (layout unverified: check it in the configurator).\n";
    t += "\"In Game Actions\"\n{\n\t\"actions\"\n\t{\n";
    for (const InputActionSet& s : sets) {
        t += "\t\t\"" + VdfText(s.id) + "\"\n\t\t{\n\t\t\t\"title\" \"#Set_" + VdfText(s.id) + "\"\n";
        auto group = [&](const char* block, const char* kind) {
            std::string g;
            for (const InputAction& a : s.actions) {
                if (a.kind != kind) continue;
                if (std::string(block) == "Button" || std::string(block) == "AnalogTrigger")
                    g += "\t\t\t\t\"" + VdfText(a.id) + "\" \"#Action_" + VdfText(a.id) + "\"\n";
                else
                    g += "\t\t\t\t\"" + VdfText(a.id) + "\"\n\t\t\t\t{\n\t\t\t\t\t\"title\" \"#Action_" + VdfText(a.id) + "\"\n\t\t\t\t\t\"input_mode\" \"" +
                         kind + "\"\n\t\t\t\t}\n";
            }
            if (!g.empty()) t += std::string("\t\t\t\"") + block + "\"\n\t\t\t{\n" + g + "\t\t\t}\n";
        };
        group("StickPadGyro", "joystick_move");
        group("StickPadGyro", "absolute_mouse");
        group("AnalogTrigger", "analog_trigger");
        group("Button", "button");
        t += "\t\t}\n";
    }
    t += "\t}\n\t\"localization\"\n\t{\n\t\t\"english\"\n\t\t{\n";
    for (const InputActionSet& s : sets) {
        t += "\t\t\t\"Set_" + VdfText(s.id) + "\" \"" + VdfText(s.title) + "\"\n";
        for (const InputAction& a : s.actions) t += "\t\t\t\"Action_" + VdfText(a.id) + "\" \"" + VdfText(a.title) + "\"\n";
    }
    t += "\t\t}\n\t}\n}\n";
    return t;
}

// ---- achievements -----------------------------------------------------------------------------------------------------------
std::string AchievementsCsv(const std::vector<AchievementDef>& achievements) {
    auto cell = [](const std::string& s) {
        std::string o = "\"";
        for (char c : s) { if (c == '"') o += "\"\""; else if (c != '\r' && c != '\n') o += c; }
        return o + "\"";
    };
    std::string t = "api_name,display_name,description,hidden\n";
    for (const AchievementDef& a : achievements)
        t += cell(a.apiName) + "," + cell(a.displayName) + "," + cell(a.description) + "," + (a.hidden ? "1" : "0") + "\n";
    return t;
}

std::vector<std::string> MissingAchievements(const std::vector<AchievementDef>& schema, const std::vector<std::string>& usedIds) {
    std::vector<std::string> out;
    for (const std::string& id : usedIds) {
        bool found = false;
        for (const AchievementDef& a : schema) if (a.apiName == id) found = true;
        if (!found) out.push_back("The game unlocks \"" + id + "\", but Steam's published list does not have it (a typo, or not published yet).");
    }
    return out;
}

// ---- Steam Deck -------------------------------------------------------------------------------------------------------------
const std::vector<DeckItem>& DeckChecklist() {
    static const std::vector<DeckItem> list = {
        {"input_controller", "Input", "The default controller configuration reaches all of the game's content.", false},
        {"input_keyboard", "Input", "Text entry brings up the on-screen keyboard.", false},
        {"display_text", "Display", "The smallest text is at least 9 pixels high at 1280 x 800.", false},
        {"display_resolution", "Seamlessness", "The game runs at 1280 x 800 (or 800p) by default.", true},
        {"glyphs", "Seamlessness", "Buttons shown on screen are the Deck's (correct glyphs), not keyboard or other controllers'.", true},
        {"no_launcher_warning", "Seamlessness", "No launcher or start-up warning that the Deck does not support.", true},
        {"proton", "System support", "The game runs under Proton, with its anti-cheat, video codecs and other parts working.", false},
    };
    return list;
}

std::string DeckTickId(const std::string& itemId) { return "deck:" + itemId; }

int DeckTicked(const Product& p) {
    int n = 0;
    for (const DeckItem& i : DeckChecklist())
        if (std::find(p.manualSteps.begin(), p.manualSteps.end(), DeckTickId(i.id)) != p.manualSteps.end()) ++n;
    return n;
}

}  // namespace okaypub::steam
