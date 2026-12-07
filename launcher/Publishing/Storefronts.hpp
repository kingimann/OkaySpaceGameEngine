#pragma once
// Publishing Manager: the one storefront interface. Each store is an adapter that says, per operation, whether the
// Publishing Manager does it here (Direct), walks the admin through the store's own website or tool with an official link
// (Guided), or cannot help yet (NotAvailable). Nothing is pretended: an operation a store's official tools or APIs do not
// offer is Guided, and a store whose adapter is not built yet says so and names its official tool.
//
// Steam is the built adapter (SteamPipe through steamcmd, the Steamworks Web API). Epic, GOG, itch.io, Microsoft Store,
// Apple App Store and Google Play are registered as "not built yet". OkayStore points at the launcher's existing
// Admin > Official game tab (launcher/OfficialAdmin.hpp), which already publishes the official game; it is not copied here.
//
// Written for this engine from the owner's request (2026-12-06). The Steam capability facts come from Valve's Steamworks
// documentation (docs/release/publishing_manager.md lists each source and which facts are unverified). The other stores'
// tool names are from memory and marked unverified there.
#include <string>
#include <vector>

namespace okaypub {

enum class Support { Direct, Guided, NotAvailable };

enum class Operation {
    ListApps,          ///< the apps the account or key can manage
    UploadBuild,       ///< send a build's files
    SetLiveBeta,       ///< make a build live on a test branch
    SetLiveDefault,    ///< make a build live for every player
    Rollback,          ///< make an earlier build live again
    ListBuilds,        ///< build history
    ListBranches,
    CreateApp,         ///< register a new app / product
    CreateDlc,
    StorePageEdit,     ///< descriptions, tags, requirements
    ArtworkUpload,     ///< capsules, screenshots, trailers
    Pricing,
    SubmitForReview,
    Release,           ///< the final "release" button
    Achievements,      ///< reading the achievement list
    Workshop,          ///< reading Workshop items
    SalesReports,
};

const char* OperationName(Operation op);   ///< "Upload a build", ...
const char* SupportName(Support s);        ///< "Done here", "Guided (on the store's website)", "Not available"
std::vector<Operation> AllOperations();

struct Capability {
    Operation op = Operation::UploadBuild;
    Support support = Support::NotAvailable;
    std::string how;                    ///< one plain sentence: what happens or why not
    std::string officialUrl;            ///< the store's own page for this (Guided), or its documentation (Direct)
    std::vector<std::string> steps;     ///< Guided: what to do, in order
    bool unverified = false;            ///< true when a fact behind it is not confirmed from the store's documentation
};

enum class AdapterStatus { Built, NotBuiltYet };

struct StoreInfo {
    std::string id;                     ///< "steam", "epic", "gog", "itch", "microsoft", "apple", "google", "okaystore"
    std::string name;                   ///< "Steam", "Epic Games Store", ...
    std::string officialTool;           ///< "SteamCMD (SteamPipe)", "BuildPatchTool", "butler", ...
    std::string docsUrl;
    AdapterStatus status = AdapterStatus::NotBuiltYet;
    std::string statusText;             ///< plain words for the admin
};

class StoreAdapter {
public:
    virtual ~StoreAdapter() = default;
    virtual StoreInfo Info() const = 0;
    virtual std::vector<Capability> Capabilities() const = 0;
    /// The capability for `op` (NotAvailable with a reason when the adapter does not list it).
    Capability For(Operation op) const;
};

/// Every registered store, Steam first. The adapters live for the whole program.
const std::vector<const StoreAdapter*>& AllStores();
/// nullptr for an unknown id.
const StoreAdapter* FindStore(const std::string& id);

}  // namespace okaypub
