// Publishing Manager: the guided Steam publishing steps (PublishingWizard.hpp). Our own code from Valve's pages named in each
// step's sources.
#include "PublishingWizard.hpp"

#include "StorePage.hpp"

#include <algorithm>

namespace okaypub {

namespace {

const char* kDoc = "https://partner.steamgames.com/doc/";

const std::vector<ManualTick>& AllTicks() {
    static const std::vector<ManualTick> t = {
        {"fee_paid", "I paid the Steam Direct fee and finished the identity, bank and tax checks."},
        {"store_page_entered", "I typed the store page into the Steamworks site."},
        {"artwork_uploaded", "I uploaded the artwork, screenshots and trailers on the Steamworks site."},
        {"depots_published", "The depots are added to the app's packages and the SteamPipe settings are published on the site."},
        {"pricing_submitted", "I proposed the price on the Steamworks site."},
        {"store_review_submitted", "I submitted the store page for review."},
        {"store_review_approved", "Valve approved the store page."},
        {"build_review_submitted", "I submitted the build for review."},
        {"build_review_approved", "Valve approved the build."},
        {"coming_soon_two_weeks", "The Coming Soon page has been public for at least two weeks."},
        {"released", "I pressed Release on the Steamworks site."},
    };
    return t;
}

std::vector<ManualTick> Ticks(std::initializer_list<const char*> ids) {
    std::vector<ManualTick> out;
    for (const char* id : ids)
        for (const ManualTick& t : AllTicks()) if (std::string(t.id) == id) out.push_back(t);
    return out;
}

bool Done(const std::vector<WizardStep>& steps, const char* id) {
    for (const WizardStep& s : steps) if (s.id == id) return s.state == StepState::Complete;
    return false;
}

}  // namespace

const char* StepStateName(StepState s) {
    switch (s) {
        case StepState::Complete: return "Done";
        case StepState::Incomplete: return "To do";
        case StepState::Blocked: return "Blocked";
        case StepState::PendingReview: return "Waiting for Valve's review";
    }
    return "";
}

bool HasManualStep(const Product& p, const std::string& tickId) {
    return std::find(p.manualSteps.begin(), p.manualSteps.end(), tickId) != p.manualSteps.end();
}

bool SetManualStep(Product& p, const std::string& tickId, bool done) {
    bool known = tickId.rfind("deck:", 0) == 0 && tickId.size() > 5;   // the Steam Deck checklist (SteamFeatures.hpp)
    for (const ManualTick& t : AllTicks()) if (tickId == t.id) known = true;
    if (!known) return false;
    auto it = std::find(p.manualSteps.begin(), p.manualSteps.end(), tickId);
    if (done && it == p.manualSteps.end()) p.manualSteps.push_back(tickId);
    if (!done && it != p.manualSteps.end()) p.manualSteps.erase(it);
    return true;
}

std::vector<WizardStep> SteamWizard(const Catalog& c, const Product& p) {
    const std::string d = kDoc;
    std::vector<WizardStep> out;
    auto has = [&](const char* id) { return HasManualStep(p, id); };

    // 1. Product registration: an app id from Steam.
    WizardStep reg{"register", "Register the app on Steam", StepState::Incomplete, "", "", d + "gettingstarted/appfee",
                   Ticks({"fee_paid"}), {d + "gettingstarted/appfee"}};
    if (p.kind == ProductKind::Dlc && !FindProduct(c, p.parentId)) {
        reg.state = StepState::Blocked;
        reg.reason = "Pick the base game first: DLC gets its app id from the base game's page.";
        reg.officialUrl = d + "store/application/dlc";
    } else if (p.steam.appId != 0) {
        reg.state = StepState::Complete;
        reg.next = "App " + std::to_string(p.steam.appId) + " is set.";
    } else if (p.kind == ProductKind::Dlc) {
        reg.next = "On the base game's Steamworks page, open Associated Packages & DLC and click \"Add New DLC\". Copy its app id here.";
        reg.officialUrl = d + "store/application/dlc";
        reg.sources = {d + "store/application/dlc"};
    } else {
        reg.next = "Pay the Steam Direct fee (USD 100 per app, recouped after USD 1,000 of adjusted gross revenue; not payable with "
                   "Steam Wallet funds). Identity, bank and tax checks can take about 15 to 30 days. Then copy the app id here.";
    }
    out.push_back(reg);

    // 2. App configuration: depots and the build account, checked here.
    WizardStep cfg{"app_config", "Set up the app here", StepState::Incomplete, "", "", "", {}, {d + "sdk/uploading"}};
    std::vector<Issue> steamIssues;
    for (const Issue& i : CheckProduct(c, p)) if (i.field.rfind("steam.", 0) == 0) steamIssues.push_back(i);
    if (p.steam.appId == 0) { cfg.state = StepState::Blocked; cfg.reason = "Register the app first."; }
    else if (!steamIssues.empty()) cfg.next = steamIssues.front().message;
    else if (p.steam.buildAccount.empty()) cfg.next = "Type the Steam build account's name (a separate account with only the permissions uploads need).";
    else { cfg.state = StepState::Complete; cfg.next = std::to_string(p.steam.depots.size()) + " file set(s) (Steam: depots), upload account " + p.steam.buildAccount + "."; }
    out.push_back(cfg);

    // 3. Store page: the draft is checked here, then typed into the site.
    WizardStep page{"store_page", "Store page", StepState::Incomplete, "", "", "https://partner.steamgames.com/apps/",
                    Ticks({"store_page_entered"}), {d + "store/review_process"}};
    int textErrors = 0;
    for (const TextCheck& t : CheckText(p)) if (t.severity == Severity::Error) ++textErrors;
    if (textErrors) page.next = "Finish the draft: " + std::to_string(textErrors) + " problem(s) in the store page text.";
    else if (!has("store_page_entered")) page.next = "The draft is ready. Type it into the store page editor on the Steamworks site, then tick it here.";
    else page.state = StepState::Complete;
    out.push_back(page);

    // 4. Artwork.
    WizardStep art{"artwork", "Artwork, screenshots and trailers", StepState::Incomplete, "", "", d + "store/assets",
                   Ticks({"artwork_uploaded"}), {d + "store/assets"}};
    int artErrors = 0;
    for (const FileCheck& f : CheckArtwork(p.page)) if (f.severity == Severity::Error) ++artErrors;
    if (artErrors) art.next = "Fix " + std::to_string(artErrors) + " artwork problem(s) (sizes are checked against Valve's current asset sizes).";
    else if (!has("artwork_uploaded")) art.next = "The files are the right sizes. Upload them on the Steamworks site, then tick it here.";
    else art.state = StepState::Complete;
    out.push_back(art);

    // 5. Build: an upload that worked.
    WizardStep build{"build", "Upload a build", StepState::Incomplete, "", "", "", {}, {d + "sdk/uploading"}};
    bool uploaded = false;
    for (const BuildRecord& b : p.history)
        if (b.store == "steam" && b.appId == p.steam.appId && b.result == "ok" && b.buildId) uploaded = true;
    if (!Done(out, "app_config")) { build.state = StepState::Blocked; build.reason = "Set up the app first."; }
    else if (uploaded) { build.state = StepState::Complete; build.next = "A build is on Steam."; }
    else build.next = "Run Upload (try Preview first: it checks the scripts without uploading).";
    out.push_back(build);

    // 6. Depots on the site.
    WizardStep dep{"depots", "Depots and packages on Steamworks", StepState::Incomplete, "", "", d + "sdk/uploading",
                   Ticks({"depots_published"}), {d + "sdk/uploading"}};
    if (p.steam.depots.empty()) { dep.state = StepState::Blocked; dep.reason = "Add depots here first."; }
    else if (!has("depots_published"))
        dep.next = "On the Steamworks site, check that each depot (" + std::to_string(p.steam.depots.size()) +
                   ") exists, is in the app's packages, and publish the changes. Then tick it here.";
    else dep.state = StepState::Complete;
    out.push_back(dep);

    // 7. Pricing.
    WizardStep price{"pricing", "Price", StepState::Incomplete, "", "", d + "store/pricing", Ticks({"pricing_submitted"}), {d + "store/pricing"}};
    if (p.page.priceUsd.empty()) price.next = "Plan a base price in US dollars (0 = free).";
    else if (p.page.priceUsd == "0") { price.state = StepState::Complete; price.next = "Free."; }
    else if (!has("pricing_submitted"))
        price.next = "Propose USD " + p.page.priceUsd + " on the Steamworks site (the Propose Pricing tool suggests the other currencies). "
                     "Valve reviews prices in 1 to 2 business days; after release a change waits 30 days. Then tick it here.";
    else price.state = StepState::Complete;
    out.push_back(price);

    // 8. Review.
    WizardStep review{"review", "Valve's review", StepState::Incomplete, "", "", d + "store/review_process",
                      Ticks({"store_review_submitted", "store_review_approved", "build_review_submitted", "build_review_approved"}),
                      {d + "store/review_process", d + "store/releasing"}};
    review.next = "Submit the store page first (it must be approved before the build), then the build. Each review typically takes 3 to 5 "
                  "business days; submit at least 7 business days before the date you want. The Coming Soon page must be public for at "
                  "least two weeks before release.";
    if (!Done(out, "store_page") || !Done(out, "build")) {
        review.state = StepState::Blocked;
        review.reason = "Finish the store page and upload a build first.";
    } else if (has("store_review_approved") && has("build_review_approved")) {
        review.state = StepState::Complete;
        review.next = "Both reviews are approved.";
    } else if ((has("store_review_submitted") && !has("store_review_approved")) || (has("build_review_submitted") && !has("build_review_approved"))) {
        review.state = StepState::PendingReview;
        review.reason = has("store_review_submitted") && !has("store_review_approved") ? "The store page is with Valve." : "The build is with Valve.";
    }
    out.push_back(review);

    // 9. Release readiness: everything before, and two weeks of Coming Soon.
    WizardStep ready{"readiness", "Ready to release", StepState::Incomplete, "", "", d + "store/releasing", Ticks({"coming_soon_two_weeks"}),
                     {d + "store/releasing"}};
    std::string missing;
    for (const WizardStep& s : out)
        if (s.state != StepState::Complete) missing += (missing.empty() ? "" : ", ") + s.title;
    if (!missing.empty()) { ready.state = StepState::Blocked; ready.reason = "Not done yet: " + missing + "."; }
    else if (!has("coming_soon_two_weeks")) ready.next = "Wait until the Coming Soon page has been public for two weeks, then tick it here.";
    else { ready.state = StepState::Complete; ready.next = "Everything is ready."; }
    out.push_back(ready);

    // 10. Final publication: the Release button on the site (an approved app never releases itself).
    WizardStep pub{"publication", "Release", StepState::Incomplete, "", "", d + "store/releasing", Ticks({"released"}), {d + "store/releasing"}};
    if (p.status == ReleaseStatus::Released || has("released")) { pub.state = StepState::Complete; pub.next = "Released."; }
    else if (!Done(out, "readiness")) { pub.state = StepState::Blocked; pub.reason = "Not ready to release yet."; }
    else pub.next = "On the app's landing page, click \"Release App\" (or \"Release as Early Access\"), check the summary, then \"Publish Now\" and "
                    "confirm. It needs the \"Publish app changes to Steam\" and \"Manage pricing and discounts\" permissions.";
    out.push_back(pub);
    return out;
}

}  // namespace okaypub
