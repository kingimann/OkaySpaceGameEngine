// Publishing Manager: the storefront adapters (Storefronts.hpp). Our own code. Steam facts: Valve's Steamworks documentation
// pages named next to each capability ([C] in docs/release/publishing_manager.md); anything not confirmed is flagged
// `unverified` so the admin sees it.
#include "Storefronts.hpp"

namespace okaypub {

const char* OperationName(Operation op) {
    switch (op) {
        case Operation::ListApps: return "List apps";
        case Operation::UploadBuild: return "Upload a build";
        case Operation::SetLiveBeta: return "Set a build live on a test branch";
        case Operation::SetLiveDefault: return "Set a build live for every player";
        case Operation::Rollback: return "Go back to an earlier build";
        case Operation::ListBuilds: return "Build history";
        case Operation::ListBranches: return "Branches";
        case Operation::CreateApp: return "Register a new app";
        case Operation::CreateDlc: return "Add DLC";
        case Operation::StorePageEdit: return "Edit the store page";
        case Operation::ArtworkUpload: return "Upload artwork, screenshots and trailers";
        case Operation::Pricing: return "Set prices";
        case Operation::SubmitForReview: return "Submit for review";
        case Operation::Release: return "Release";
        case Operation::Achievements: return "Achievements";
        case Operation::Workshop: return "Workshop items";
        case Operation::SalesReports: return "Sales reports";
    }
    return "";
}

const char* SupportName(Support s) {
    switch (s) {
        case Support::Direct: return "Done here";
        case Support::Guided: return "Guided (on the store's website)";
        case Support::NotAvailable: return "Not available";
    }
    return "";
}

std::vector<Operation> AllOperations() {
    return {Operation::ListApps, Operation::UploadBuild, Operation::SetLiveBeta, Operation::SetLiveDefault, Operation::Rollback,
            Operation::ListBuilds, Operation::ListBranches, Operation::CreateApp, Operation::CreateDlc, Operation::StorePageEdit,
            Operation::ArtworkUpload, Operation::Pricing, Operation::SubmitForReview, Operation::Release, Operation::Achievements,
            Operation::Workshop, Operation::SalesReports};
}

Capability StoreAdapter::For(Operation op) const {
    for (const Capability& c : Capabilities()) if (c.op == op) return c;
    Capability none;
    none.op = op;
    none.support = Support::NotAvailable;
    none.how = std::string(Info().name) + ": not supported by the Publishing Manager.";
    return none;
}

namespace {

constexpr const char* kSteamDoc = "https://partner.steamgames.com/doc/";

Capability Cap(Operation op, Support s, std::string how, std::string url, std::vector<std::string> steps = {}, bool unverified = false) {
    Capability c;
    c.op = op;
    c.support = s;
    c.how = std::move(how);
    c.officialUrl = std::move(url);
    c.steps = std::move(steps);
    c.unverified = unverified;
    return c;
}

class SteamAdapter final : public StoreAdapter {
public:
    StoreInfo Info() const override {
        StoreInfo i;
        i.id = "steam";
        i.name = "Steam";
        i.officialTool = "SteamCMD (SteamPipe) and the Steamworks Web API";
        i.docsUrl = std::string(kSteamDoc) + "sdk/uploading";
        i.status = AdapterStatus::Built;
        i.statusText = "Built: uploads run steamcmd, and build history and go-live use the Steamworks Web API. "
                       "Not yet run against a real Steam account (unverified).";
        return i;
    }
    std::vector<Capability> Capabilities() const override {
        const std::string d = kSteamDoc;
        return {
            Cap(Operation::ListApps, Support::Direct, "Lists the apps your publisher Web API key can manage (ISteamApps/GetPartnerAppListForWebAPIKey).",
                d + "webapi/isteamapps"),
            Cap(Operation::UploadBuild, Support::Direct, "Writes the SteamPipe build scripts and runs steamcmd +run_app_build with your build account.",
                d + "sdk/uploading"),
            Cap(Operation::SetLiveBeta, Support::Direct, "Sets a build live on a test branch, after the upload (SetLive) or later (ISteamApps/SetAppBuildLive).",
                d + "webapi/isteamapps"),
            Cap(Operation::SetLiveDefault, Support::Direct,
                "For a released app, Steam asks the account named by your SteamID to confirm on the Steam Mobile app; the Publishing "
                "Manager then shows \"waiting for mobile confirmation\". An upload can never set the default branch live by itself.",
                d + "store/application/builds",
                {"Type the confirmation phrase the Publishing Manager shows.", "Approve the request in the Steam Mobile app of the account you named.",
                 "If the request is refused, set the build live on the Steamworks site: App Admin > SteamPipe > Builds."}),
            Cap(Operation::Rollback, Support::Direct, "Sets an earlier build live again on a branch, with the same confirmation as any go-live.",
                d + "store/application/builds"),
            Cap(Operation::ListBuilds, Support::Direct, "Reads the app's build history (ISteamApps/GetAppBuilds).", d + "webapi/isteamapps"),
            Cap(Operation::ListBranches, Support::Direct, "Reads the app's branches (ISteamApps/GetAppBetas). New branches are made on the Steamworks site.",
                d + "store/application/branches"),
            Cap(Operation::CreateApp, Support::Guided, "Steam has no API to create an app: you pay the Steam Direct fee and get an app id on the site.",
                d + "gettingstarted/appfee",
                {"Pay the Steam Direct fee (USD 100 per app) on the Steamworks site.",
                 "Finish identity, bank and tax checks (Steam says they can take about 15 to 30 days).",
                 "Copy the new app id into this product."}),
            Cap(Operation::CreateDlc, Support::Guided, "DLC gets its own app id from \"Add New DLC\" on the base game's associated packages page.",
                d + "store/application/dlc",
                {"Open the base game's App Admin > Associated Packages & DLC.", "Click \"Add New DLC\".", "Copy the DLC's app id into the DLC product here."}),
            Cap(Operation::StorePageEdit, Support::Guided, "Store page text is typed on the Steamworks site. Draft and check it here first, then copy it over.",
                "https://partner.steamgames.com/apps/", {"Open the app's store page editor on the Steamworks site.", "Paste each field from the draft.", "Save and preview on the site."},
                true),
            Cap(Operation::ArtworkUpload, Support::Guided, "Artwork, screenshots and trailers are uploaded on the Steamworks site. The sizes are checked here first.",
                d + "store/assets"),
            Cap(Operation::Pricing, Support::Guided, "Prices are proposed on the Steamworks site (Pricing / Bulk Pricing); Valve reviews them in 1 to 2 business days.",
                d + "store/pricing"),
            Cap(Operation::SubmitForReview, Support::Guided,
                "The store page, then the build, are submitted on the Steamworks site. Each review typically takes 3 to 5 business days.",
                d + "store/review_process",
                {"Submit the store page for review (it must be approved before the build).", "Submit the build for review.",
                 "Plan at least 7 business days before the release date."}),
            Cap(Operation::Release, Support::Guided,
                "Release is a button on the Steamworks site; an approved app never releases itself.",
                d + "store/releasing",
                {"Open the app's landing page.", "Click \"Release App\" (or \"Release as Early Access\").", "Check the summary, then \"Publish Now\" and confirm."}),
            Cap(Operation::Achievements, Support::Direct,
                "Reads the published achievements and stats (ISteamUserStats/GetSchemaForGame). Defining them is done on the site.",
                d + "features/achievements"),
            Cap(Operation::Workshop, Support::Direct, "Reads Workshop items (IPublishedFileService/QueryFiles).", d + "webapi/IPublishedFileService"),
            Cap(Operation::SalesReports, Support::Direct,
                "Reads sales rows (IPartnerFinancialsService) with a key that has the Financial permission. Wishlist and traffic reports are on the site only.",
                d + "webapi/IPartnerFinancialsService"),
        };
    }
};

/// A store whose adapter is not built yet: every operation says so, naming the store's official tool.
class PlannedStore final : public StoreAdapter {
public:
    PlannedStore(const char* id, const char* name, const char* tool, const char* url) : id_(id), name_(name), tool_(tool), url_(url) {}
    StoreInfo Info() const override {
        StoreInfo i;
        i.id = id_;
        i.name = name_;
        i.officialTool = tool_;
        i.docsUrl = url_;
        i.status = AdapterStatus::NotBuiltYet;
        i.statusText = std::string("Not built yet. Publish with ") + tool_ + " for now (tool name and link unverified).";
        return i;
    }
    std::vector<Capability> Capabilities() const override {
        std::vector<Capability> out;
        for (Operation op : AllOperations())
            out.push_back(Cap(op, Support::NotAvailable, std::string("The ") + name_ + " adapter is not built yet; use " + tool_ + ".", url_, {}, true));
        return out;
    }

private:
    const char* id_;
    const char* name_;
    const char* tool_;
    const char* url_;
};

/// OkayStore: our own store. The official game is published by the existing Admin > Official game tab
/// (launcher/OfficialAdmin.hpp, shared/OfficialGame.hpp); other products have no OkayStore path yet.
class OkayStoreAdapter final : public StoreAdapter {
public:
    StoreInfo Info() const override {
        StoreInfo i;
        i.id = "okaystore";
        i.name = "OkayStore";
        i.officialTool = "Admin > Official game (in this launcher)";
        i.docsUrl = "";
        i.status = AdapterStatus::NotBuiltYet;
        i.statusText = "Only the official game is published, from Admin > Official game. Other products: not built yet.";
        return i;
    }
    std::vector<Capability> Capabilities() const override {
        std::vector<Capability> out;
        for (Operation op : AllOperations()) {
            if (op == Operation::UploadBuild || op == Operation::SetLiveDefault || op == Operation::ListBuilds || op == Operation::Rollback)
                out.push_back(Cap(op, Support::Guided, "For the official game only: use the Admin > Official game tab, which uploads a version and makes it live.",
                                  "", {"Open Admin > Official game.", "Publish the version, then make it live there."}));
            else
                out.push_back(Cap(op, Support::NotAvailable, "OkayStore has no such step yet.", ""));
        }
        return out;
    }
};

}  // namespace

const std::vector<const StoreAdapter*>& AllStores() {
    static const SteamAdapter steam;
    static const PlannedStore epic("epic", "Epic Games Store", "BuildPatchTool", "https://dev.epicgames.com/docs");
    static const PlannedStore gog("gog", "GOG", "GOG Galaxy Pipeline Builder", "https://docs.gog.com/");
    static const PlannedStore itch("itch", "itch.io", "butler", "https://itch.io/docs/butler/");
    static const PlannedStore ms("microsoft", "Microsoft Store", "Partner Center (and its Microsoft Store submission API)",
                                 "https://learn.microsoft.com/windows/apps/publish/");
    static const PlannedStore apple("apple", "Apple App Store", "Xcode or Transporter, with App Store Connect", "https://developer.apple.com/app-store-connect/");
    static const PlannedStore google("google", "Google Play", "Google Play Console (and the Google Play Developer API)", "https://play.google.com/console");
    static const OkayStoreAdapter okaystore;
    static const std::vector<const StoreAdapter*> all = {&steam, &epic, &gog, &itch, &ms, &apple, &google, &okaystore};
    return all;
}

const StoreAdapter* FindStore(const std::string& id) {
    for (const StoreAdapter* s : AllStores()) if (s->Info().id == id) return s;
    return nullptr;
}

}  // namespace okaypub
