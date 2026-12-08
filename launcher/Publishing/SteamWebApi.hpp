#pragma once
// Publishing Manager, Steam: the Steamworks Web API client (publisher key, partner.steam-api.com, HTTPS only), our own code
// over the engine's HTTP seam through okay::backend::Transport (okay/Backend/Transport.hpp), so tests record the requests and
// answer them; product code always sends them to Steam.
//
// Written from Valve's Web API pages (partner.steamgames.com/doc/webapi_overview, .../webapi/isteamapps, .../isteamuserstats,
// .../IPublishedFileService, .../IPartnerFinancialsService): the partner host, "every request must carry the publisher key"
// (as the `key` parameter), service interfaces taking `input_json`, and the method names, versions and parameters marked
// confirmed in docs/release/publishing_manager.md. What is not confirmed there (SetAppBuildLive's version and verb, "public" as
// the default branch's betakey, and the shape of every answer) is marked `unverified` here and in each ApiResult.
//
// Going live on the default branch, and every rollback, needs a Confirmation that names the app, the branch and the build
// and repeats the phrase the plan shows, so the UI cannot do it by accident. No <mutex>/<thread> (CLAUDE.md rule 21a).
#include "PublishingModel.hpp"
#include "okay/Backend/Transport.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace okaypub::steam {

/// The partner-only Web API host (Valve: for requests from your own secure machines; HTTPS only; a missing key is a 403).
inline constexpr const char* kPartnerApiBase = "https://partner.steam-api.com";

struct ApiResult {
    bool ok = false;
    bool reached = false;
    long status = 0;
    bool pendingMobileConfirmation = false;   ///< SetAppBuildLive answered 201: approve it in the Steam Mobile app
    bool unverified = false;                  ///< the method or its answer's shape is not confirmed from Valve's pages
    std::string error;                        ///< plain words ("" when ok); never holds the key
    std::string body;                         ///< Steam's answer
};

/// Plain words for an HTTP answer that was not a success (403 bad key, 401, 429, 5xx, ...).
std::string HttpErrorText(const okay::backend::Response& r);
/// `text` with the key replaced by ******** (for a URL or a body that is logged).
std::string RedactKey(std::string text, const std::string& key);
/// Percent-encoding of one query or form value (RFC 3986 unreserved characters kept): okay::account::detail::PercentEncode.
std::string UrlEncode(const std::string& s);

struct AppEntry { std::uint32_t appId = 0; std::string name; std::string type; };
struct BuildInfo {
    std::uint64_t buildId = 0;
    std::string description;
    std::int64_t createdAt = 0;   ///< Unix seconds (0 = not given)
    std::string creator;          ///< as Steam gives it (an account id)
};
struct BetaInfo {
    std::string name;
    std::uint64_t buildId = 0;    ///< the build live on it
    std::string description;
    bool passwordRequired = false;
};
struct DepotVersion { std::uint32_t depotId = 0; std::string manifestId; std::uint64_t buildId = 0; };
struct AchievementDef {
    std::string apiName, displayName, description, icon, iconGray;
    bool hidden = false;
};
struct StatDef { std::string name, displayName; double defaultValue = 0; };
struct WorkshopItem {
    std::uint64_t id = 0;
    std::string title, creator;
    std::int64_t updatedAt = 0;
    std::uint64_t subscriptions = 0;
};

// ---- go-live and rollback confirmations ----------------------------------------------------------------------------
/// What an admin is about to do. Made by PlanGoLive / PlanRollback, shown by the UI with its phrase.
struct GoLivePlan {
    std::uint32_t appId = 0;
    std::string branch;
    std::uint64_t buildId = 0;
    std::uint64_t replacesBuildId = 0;  ///< the build live on the branch now (0 = not known)
    bool production = false;            ///< the default (public) branch
    bool rollback = false;
    std::string phrase;                 ///< the admin types this exactly to confirm
    std::string summary;                ///< plain words for the confirm dialog
};
/// The admin's answer. Must name the same app, branch and build, and repeat the phrase.
struct Confirmation {
    std::uint32_t appId = 0;
    std::string branch;
    std::uint64_t buildId = 0;
    std::string typedPhrase;
};
GoLivePlan PlanGoLive(std::uint32_t appId, const std::string& branch, std::uint64_t buildId, std::uint64_t liveNow = 0);
/// Roll `branch` back to `targetBuildId`. Refused (false, `why`) when the build is not in `builds` (GetAppBuilds) or the
/// product's history for this app, when it is the build live now, or when the branch name is bad.
bool PlanRollback(const Product& p, const std::vector<BuildInfo>& builds, const std::vector<BetaInfo>& betas,
                  const std::string& branch, std::uint64_t targetBuildId, GoLivePlan& plan, std::string& why);
/// True when `c` confirms `plan` exactly; else `why` says what does not match.
bool ConfirmationMatches(const GoLivePlan& plan, const Confirmation& c, std::string& why);

class WebApi {
public:
    WebApi(okay::backend::Transport& transport, std::string publisherKey, std::string base = kPartnerApiBase)
        : t_(transport), key_(std::move(publisherKey)), base_(std::move(base)) {}

    /// ISteamApps/GetPartnerAppListForWebAPIKey/v2 (type_filter optional: "game,application,tool,demo,dlc,music").
    ApiResult ListApps(std::vector<AppEntry>& out, const std::string& typeFilter = "");
    /// ISteamApps/GetAppBuilds/v1 (count: default 10 on Steam's side; 0 = leave it out).
    ApiResult GetBuilds(std::uint32_t appId, int count, std::vector<BuildInfo>& out);
    /// ISteamApps/GetAppBetas/v1.
    ApiResult GetBetas(std::uint32_t appId, std::vector<BetaInfo>& out);
    /// ISteamApps/GetAppDepotVersions/v1.
    ApiResult GetDepotVersions(std::uint32_t appId, std::vector<DepotVersion>& out);
    /// ISteamApps/SetAppBuildLive on a test branch. The default branch is refused here: use SetBuildLiveConfirmed.
    ApiResult SetBuildLiveBeta(std::uint32_t appId, std::uint64_t buildId, const std::string& branch, const std::string& description);
    /// ISteamApps/SetAppBuildLive for a confirmed plan: the default branch (with `steamId`, the account that approves it in
    /// the Steam Mobile app; a 201 answer is pendingMobileConfirmation) or a rollback on any branch.
    ApiResult SetBuildLiveConfirmed(const GoLivePlan& plan, const Confirmation& c, const std::string& steamId, const std::string& description);
    /// ISteamUserStats/GetSchemaForGame/v2.
    ApiResult GetSchema(std::uint32_t appId, std::vector<AchievementDef>& achievements, std::vector<StatDef>& stats, const std::string& language = "");
    /// IPublishedFileService/QueryFiles/v1 with input_json; `cursor` "*" for the first page.
    ApiResult QueryWorkshop(std::uint32_t appId, const std::string& cursor, int count, std::vector<WorkshopItem>& out, std::string& nextCursor);
    /// IPartnerFinancialsService/GetChangedDatesForPartner/v1 (key needs the Financial permission).
    ApiResult GetChangedDates(const std::string& highwatermark, std::vector<std::string>& dates, std::string& newHighwatermark);
    /// IPartnerFinancialsService/GetDetailedSales/v1 for one date; `rows` counts the sale rows, `maxId` is the next highwatermark_id.
    ApiResult GetDetailedSales(const std::string& date, const std::string& highwatermarkId, std::size_t& rows, std::string& maxId);

    /// The last request's URL with the key redacted (for the UI's log).
    const std::string& LastRequest() const { return lastRequest_; }

private:
    okay::backend::Response Get(const std::string& path, const std::vector<std::pair<std::string, std::string>>& params);
    okay::backend::Response Post(const std::string& path, const std::vector<std::pair<std::string, std::string>>& params);
    ApiResult SetLive(std::uint32_t appId, std::uint64_t buildId, const std::string& betakey, const std::string& description, const std::string& steamId);
    okay::backend::Transport& t_;
    std::string key_, base_;
    std::string lastRequest_;
};

}  // namespace okaypub::steam
