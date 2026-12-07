#pragma once
// Publishing Manager: the guided Steam publishing steps, from registering the app to the release button. Each step's state is
// worked out from the product model and the steps the admin ticked by hand (Product::manualSteps), never stored on its own, so
// it cannot drift from the facts. Website-only steps carry Valve's official page and say plainly what to do there.
//
// Review times, the Coming Soon period and the Steam Direct fee are from Valve's pages (store/review_process, store/releasing,
// gettingstarted/appfee); each fact names its source in `sources`. Our own code; no <mutex>/<thread> (CLAUDE.md rule 21a).
#include "PublishingModel.hpp"

#include <string>
#include <vector>

namespace okaypub {

enum class StepState { Complete, Incomplete, Blocked, PendingReview };
const char* StepStateName(StepState s);   ///< "Done", "To do", "Blocked", "Waiting for Valve's review"

struct ManualTick {
    const char* id;      ///< stored in Product::manualSteps
    const char* text;    ///< what the admin confirms ("I typed the store page into Steamworks")
};

struct WizardStep {
    std::string id;      ///< "register", "app_config", "store_page", "artwork", "build", "depots", "pricing", "review",
                         ///< "readiness", "publication"
    std::string title;
    StepState state = StepState::Incomplete;
    std::string reason;  ///< why it is Blocked or PendingReview
    std::string next;    ///< what to do next, in plain words
    std::string officialUrl;              ///< Valve's page for a website step ("" when it is done here)
    std::vector<ManualTick> ticks;        ///< what the admin may confirm by hand for this step
    std::vector<std::string> sources;     ///< where the facts in `next` come from (a URL each)
};

/// Every step in order, with its state.
std::vector<WizardStep> SteamWizard(const Catalog& c, const Product& p);
/// Tick (or untick) a manual step (a step's tick, or a Steam Deck item "deck:<id>"). False for an id nothing offers.
bool SetManualStep(Product& p, const std::string& tickId, bool done);
bool HasManualStep(const Product& p, const std::string& tickId);

}  // namespace okaypub
