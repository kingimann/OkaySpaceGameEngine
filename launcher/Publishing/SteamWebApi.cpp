// Publishing Manager, Steam: the Steamworks Web API client (SteamWebApi.hpp). Our own code, written from Valve's Web API pages.
// The answers are read with okay/Core/Json.hpp. Their shapes are not confirmed from Valve's pages (only the method names and
// parameters are), so the readers accept the field names in any letter case and either an object of entries or an array, and
// every result is marked unverified.
#include "SteamWebApi.hpp"

#include "okay/Core/Json.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>

namespace okaypub::steam {

namespace json = okay::json;

std::string UrlEncode(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::string o;
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') o.push_back((char)c);
        else { o.push_back('%'); o.push_back(hex[c >> 4]); o.push_back(hex[c & 15]); }
    }
    return o;
}

std::string RedactKey(std::string text, const std::string& key) {
    if (key.empty()) return text;
    for (const std::string& k : {key, UrlEncode(key)})
        for (std::size_t at = text.find(k); at != std::string::npos; at = text.find(k, at + 8)) text.replace(at, k.size(), "********");
    return text;
}

std::string HttpErrorText(const okay::backend::Response& r) {
    if (!r.reached) return "Could not reach Steam (partner.steam-api.com). Check the internet connection and try again.";
    const long s = r.status;
    if (s == 400) return "Steam refused the request (HTTP 400): a value is missing or wrong, such as the app id or the build id.";
    if (s == 401) return "Steam says this key may not use this method (HTTP 401). The key's group needs the right permission for this app.";
    if (s == 403)
        return "Steam refused the publisher Web API key (HTTP 403). Check the key, that its group holds this app "
               "(Steamworks > Users & Permissions > Manage Groups), and that it is not locked to other IP addresses.";
    if (s == 404) return "Steam does not know this request (HTTP 404). The method may have changed; the Publishing Manager may need an update.";
    if (s == 429) return "Steam is limiting how often requests are made (HTTP 429). Wait a few minutes before trying again.";
    if (s >= 500) return "Steam's servers had a problem (HTTP " + std::to_string(s) + "). Try again later.";
    return "Steam answered HTTP " + std::to_string(s) + ".";
}

namespace {

const json::Value* GetCI(const json::Value& o, const char* name) {
    if (!o.IsObject()) return nullptr;
    for (const auto& kv : o.object) {
        if (kv.first.size() != std::char_traits<char>::length(name)) continue;
        bool same = true;
        for (std::size_t i = 0; i < kv.first.size() && same; ++i)
            same = std::tolower((unsigned char)kv.first[i]) == std::tolower((unsigned char)name[i]);
        if (same) return &kv.second;
    }
    return nullptr;
}
std::string Str(const json::Value& o, const char* name) {
    const json::Value* v = GetCI(o, name);
    if (!v) return {};
    if (v->IsString()) return v->string;
    if (v->IsNumber()) { std::string s; json::WriteNumber(v->number, s); return s; }
    return {};
}
std::uint64_t U64(const json::Value* v) {
    if (!v) return 0;
    std::uint64_t n = 0;
    if (v->AsIndex(n)) return n;
    if (!v->IsString() || v->string.empty() || v->string.size() > 20) return 0;
    for (char c : v->string) { if (c < '0' || c > '9') return 0; n = n * 10 + (std::uint64_t)(c - '0'); }
    return n;
}
std::uint64_t U64(const json::Value& o, const char* name) { return U64(GetCI(o, name)); }
bool Truthy(const json::Value* v) {
    if (!v) return false;
    if (v->IsBool()) return v->boolean;
    if (v->IsNumber()) return v->number != 0;
    if (v->IsString()) return v->string == "1" || v->string == "true";
    return false;
}
// The members of an object of entries, or the elements of an array, each with the key it was under ("" for arrays).
std::vector<std::pair<std::string, const json::Value*>> Entries(const json::Value* v) {
    std::vector<std::pair<std::string, const json::Value*>> out;
    if (!v) return out;
    if (v->IsArray()) for (const json::Value& e : v->array) out.emplace_back(std::string(), &e);
    else if (v->IsObject()) for (const auto& kv : v->object) out.emplace_back(kv.first, &kv.second);
    return out;
}
// The "response" object (Valve's usual wrapper), or the root.
const json::Value& Inner(const json::Value& root) {
    const json::Value* r = GetCI(root, "response");
    return r && r->IsObject() ? *r : root;
}

// Parse the answer of a call that went through: false (with `res.error`) when it is not JSON or Steam said it failed.
bool ReadBody(const okay::backend::Response& r, json::Value& root, ApiResult& res) {
    std::string why;
    if (!json::Parse(r.body, root, &why) || !root.IsObject()) {
        res.ok = false;
        res.error = "Steam's answer could not be read (" + (why.empty() ? std::string("not a JSON object") : why) + ").";
        return false;
    }
    const json::Value& in = Inner(root);
    // Valve's partner methods report failure inside the answer: success/result false or 0, with an error text.
    for (const char* k : {"success", "result"}) {
        const json::Value* v = GetCI(in, k);
        if (v && (v->IsBool() || v->IsNumber()) && !Truthy(v)) {
            const std::string msg = Str(in, "error").empty() ? Str(in, "message") : Str(in, "error");
            res.ok = false;
            res.error = "Steam said the request failed" + (msg.empty() ? std::string(".") : ": " + msg);
            return false;
        }
    }
    return true;
}

ApiResult Start(const okay::backend::Response& r) {
    ApiResult res;
    res.reached = r.reached;
    res.status = r.status;
    res.body = r.body;
    res.unverified = true;
    res.ok = r.ok;
    if (!r.ok) res.error = HttpErrorText(r);
    return res;
}

}  // namespace

okay::backend::Response WebApi::Get(const std::string& path, const std::vector<std::pair<std::string, std::string>>& params) {
    std::string url = base_ + path + "?key=" + UrlEncode(key_);
    for (const auto& p : params) url += "&" + p.first + "=" + UrlEncode(p.second);
    okay::backend::Request rq;
    rq.method = "GET";
    rq.url = url;
    rq.headers = {"Accept: application/json"};
    rq.timeoutSec = 30;
    lastRequest_ = "GET " + RedactKey(url, key_);
    return t_.Send(rq);
}

okay::backend::Response WebApi::Post(const std::string& path, const std::vector<std::pair<std::string, std::string>>& params) {
    std::string body = "key=" + UrlEncode(key_);
    for (const auto& p : params) body += "&" + p.first + "=" + UrlEncode(p.second);
    okay::backend::Request rq;
    rq.method = "POST";
    rq.url = base_ + path;
    rq.headers = {"Accept: application/json", "Content-Type: application/x-www-form-urlencoded"};
    rq.body = body;
    rq.timeoutSec = 30;
    lastRequest_ = "POST " + rq.url + " " + RedactKey(body, key_);
    return t_.Send(rq);
}

ApiResult WebApi::ListApps(std::vector<AppEntry>& out, const std::string& typeFilter) {
    out.clear();
    std::vector<std::pair<std::string, std::string>> p;
    if (!typeFilter.empty()) p.emplace_back("type_filter", typeFilter);
    const auto r = Get("/ISteamApps/GetPartnerAppListForWebAPIKey/v2/", p);
    ApiResult res = Start(r);
    json::Value root;
    if (!res.ok || !ReadBody(r, root, res)) return res;
    // Expected (unverified): {"applist":{"apps":{"app":[{"appid":..,"app_type":"..","app_name":".."}]}}}. Any object holding
    // an "appid" anywhere in the answer is taken, so a small change of wrapper still reads.
    std::vector<const json::Value*> stack = {&root};
    while (!stack.empty()) {
        const json::Value* v = stack.back();
        stack.pop_back();
        if (v->IsObject() && GetCI(*v, "appid")) {
            AppEntry e;
            e.appId = (std::uint32_t)U64(*v, "appid");
            e.name = Str(*v, "app_name").empty() ? Str(*v, "name") : Str(*v, "app_name");
            e.type = Str(*v, "app_type").empty() ? Str(*v, "type") : Str(*v, "app_type");
            if (e.appId) out.push_back(e);
            continue;
        }
        if (v->IsObject()) for (auto it = v->object.rbegin(); it != v->object.rend(); ++it) stack.push_back(&it->second);
        if (v->IsArray()) for (auto it = v->array.rbegin(); it != v->array.rend(); ++it) stack.push_back(&*it);
    }
    return res;
}

ApiResult WebApi::GetBuilds(std::uint32_t appId, int count, std::vector<BuildInfo>& out) {
    out.clear();
    std::vector<std::pair<std::string, std::string>> p = {{"appid", std::to_string(appId)}};
    if (count > 0) p.emplace_back("count", std::to_string(count));
    const auto r = Get("/ISteamApps/GetAppBuilds/v1/", p);
    ApiResult res = Start(r);
    json::Value root;
    if (!res.ok || !ReadBody(r, root, res)) return res;
    for (const auto& e : Entries(GetCI(Inner(root), "builds"))) {
        if (!e.second->IsObject()) continue;
        BuildInfo b;
        b.buildId = U64(*e.second, "buildid");
        if (!b.buildId && !e.first.empty()) { json::Value k = json::Value::Str(e.first); b.buildId = U64(&k); }
        b.description = Str(*e.second, "description");
        b.createdAt = (std::int64_t)U64(*e.second, "creationtime");
        b.creator = Str(*e.second, "accountidcreator");
        if (b.buildId) out.push_back(b);
    }
    std::sort(out.begin(), out.end(), [](const BuildInfo& a, const BuildInfo& b) { return a.buildId > b.buildId; });
    return res;
}

ApiResult WebApi::GetBetas(std::uint32_t appId, std::vector<BetaInfo>& out) {
    out.clear();
    const auto r = Get("/ISteamApps/GetAppBetas/v1/", {{"appid", std::to_string(appId)}});
    ApiResult res = Start(r);
    json::Value root;
    if (!res.ok || !ReadBody(r, root, res)) return res;
    for (const auto& e : Entries(GetCI(Inner(root), "betas"))) {
        if (!e.second->IsObject()) continue;
        BetaInfo b;
        b.name = e.first.empty() ? Str(*e.second, "name") : e.first;
        b.buildId = U64(*e.second, "buildid");
        b.description = Str(*e.second, "description");
        b.passwordRequired = Truthy(GetCI(*e.second, "reqpassword"));
        if (!b.name.empty()) out.push_back(b);
    }
    return res;
}

ApiResult WebApi::GetDepotVersions(std::uint32_t appId, std::vector<DepotVersion>& out) {
    out.clear();
    const auto r = Get("/ISteamApps/GetAppDepotVersions/v1/", {{"appid", std::to_string(appId)}});
    ApiResult res = Start(r);
    json::Value root;
    if (!res.ok || !ReadBody(r, root, res)) return res;
    for (const auto& e : Entries(GetCI(Inner(root), "depots"))) {
        if (!e.second->IsObject()) continue;
        DepotVersion d;
        d.depotId = (std::uint32_t)U64(*e.second, "depotid");
        if (!d.depotId && !e.first.empty()) { json::Value k = json::Value::Str(e.first); d.depotId = (std::uint32_t)U64(&k); }
        d.manifestId = Str(*e.second, "manifestid");
        if (d.manifestId.empty()) d.manifestId = Str(*e.second, "gid");
        d.buildId = U64(*e.second, "buildid");
        if (d.depotId) out.push_back(d);
    }
    return res;
}

ApiResult WebApi::SetLive(std::uint32_t appId, std::uint64_t buildId, const std::string& betakey, const std::string& description,
                          const std::string& steamId) {
    std::vector<std::pair<std::string, std::string>> p = {{"appid", std::to_string(appId)}, {"buildid", std::to_string(buildId)},
                                                          {"betakey", betakey}};
    if (!description.empty()) p.emplace_back("description", description);
    if (!steamId.empty()) p.emplace_back("steamid", steamId);
    // Version 2 and POST are unverified (the page names v1 and v2); the parameters are from Valve's page.
    const auto r = Post("/ISteamApps/SetAppBuildLive/v2/", p);
    ApiResult res = Start(r);
    if (r.reached && r.status == 201) {
        // Valve: for the default branch of a released app, the account named by steamid gets a confirmation on the Steam Mobile
        // app, and the call answers 201 Created instead of success.
        res.ok = true;
        res.pendingMobileConfirmation = true;
        res.error.clear();
        return res;
    }
    json::Value root;
    if (res.ok) ReadBody(r, root, res);
    return res;
}

ApiResult WebApi::SetBuildLiveBeta(std::uint32_t appId, std::uint64_t buildId, const std::string& branch, const std::string& description) {
    ApiResult res;
    if (IsDefaultBranch(branch)) {
        res.error = "Setting a build live on the default branch needs the confirmation step (it reaches every player).";
        return res;
    }
    if (!SteamBranchNameOk(branch)) { res.error = "The branch name may only have letters, digits, '-', '_' and '.'."; return res; }
    if (!appId || !buildId) { res.error = "Pick the app and the build first."; return res; }
    return SetLive(appId, buildId, branch, description, "");
}

ApiResult WebApi::SetBuildLiveConfirmed(const GoLivePlan& plan, const Confirmation& c, const std::string& steamId, const std::string& description) {
    ApiResult res;
    std::string why;
    if (!ConfirmationMatches(plan, c, why)) { res.error = why; return res; }
    if (plan.production) {
        bool digits = !steamId.empty();
        for (char ch : steamId) if (ch < '0' || ch > '9') digits = false;
        if (!digits) {
            res.error = "Going live on the default branch needs the SteamID (17 digits) of the account that approves it in the Steam Mobile app. "
                        "Set it in the product's Steam settings, or set the build live on the Steamworks site.";
            return res;
        }
    }
    // "public" is the default branch's betakey in the Web API (Valve's page: steamid is required when betakey is "public").
    return SetLive(plan.appId, plan.buildId, plan.production ? std::string("public") : plan.branch, description,
                   plan.production ? steamId : std::string());
}

ApiResult WebApi::GetSchema(std::uint32_t appId, std::vector<AchievementDef>& achievements, std::vector<StatDef>& stats, const std::string& language) {
    achievements.clear();
    stats.clear();
    std::vector<std::pair<std::string, std::string>> p = {{"appid", std::to_string(appId)}};
    if (!language.empty()) p.emplace_back("l", language);
    const auto r = Get("/ISteamUserStats/GetSchemaForGame/v2/", p);
    ApiResult res = Start(r);
    json::Value root;
    if (!res.ok || !ReadBody(r, root, res)) return res;
    const json::Value* game = GetCI(root, "game");
    const json::Value* avail = game ? GetCI(*game, "availableGameStats") : nullptr;
    if (!avail) return res;   // an app with no achievements answers {"game":{}}
    for (const auto& e : Entries(GetCI(*avail, "achievements"))) {
        if (!e.second->IsObject()) continue;
        AchievementDef a;
        a.apiName = Str(*e.second, "name");
        a.displayName = Str(*e.second, "displayName");
        a.description = Str(*e.second, "description");
        a.icon = Str(*e.second, "icon");
        a.iconGray = Str(*e.second, "icongray");
        a.hidden = Truthy(GetCI(*e.second, "hidden"));
        if (!a.apiName.empty()) achievements.push_back(a);
    }
    for (const auto& e : Entries(GetCI(*avail, "stats"))) {
        if (!e.second->IsObject()) continue;
        StatDef s;
        s.name = Str(*e.second, "name");
        s.displayName = Str(*e.second, "displayName");
        if (const json::Value* d = GetCI(*e.second, "defaultvalue"); d && d->IsNumber()) s.defaultValue = d->number;
        if (!s.name.empty()) stats.push_back(s);
    }
    return res;
}

ApiResult WebApi::QueryWorkshop(std::uint32_t appId, const std::string& cursor, int count, std::vector<WorkshopItem>& out, std::string& nextCursor) {
    out.clear();
    nextCursor.clear();
    json::Value in = json::Value::Obj();
    in.Set("appid", json::Value::Num(appId));
    in.Set("cursor", json::Value::Str(cursor.empty() ? "*" : cursor));
    in.Set("numperpage", json::Value::Num(count > 0 ? count : 50));
    in.Set("return_tags", json::Value::Boolean(true));
    const auto r = Get("/IPublishedFileService/QueryFiles/v1/", {{"input_json", json::Write(in)}});
    ApiResult res = Start(r);
    json::Value root;
    if (!res.ok || !ReadBody(r, root, res)) return res;
    const json::Value& inner = Inner(root);
    nextCursor = Str(inner, "next_cursor");
    for (const auto& e : Entries(GetCI(inner, "publishedfiledetails"))) {
        if (!e.second->IsObject()) continue;
        WorkshopItem w;
        w.id = U64(*e.second, "publishedfileid");
        w.title = Str(*e.second, "title");
        w.creator = Str(*e.second, "creator");
        w.updatedAt = (std::int64_t)U64(*e.second, "time_updated");
        w.subscriptions = U64(*e.second, "subscriptions");
        if (w.id) out.push_back(w);
    }
    return res;
}

ApiResult WebApi::GetChangedDates(const std::string& highwatermark, std::vector<std::string>& dates, std::string& newHighwatermark) {
    dates.clear();
    newHighwatermark.clear();
    const auto r = Get("/IPartnerFinancialsService/GetChangedDatesForPartner/v1/", {{"highwatermark", highwatermark.empty() ? "0" : highwatermark}});
    ApiResult res = Start(r);
    json::Value root;
    if (!res.ok || !ReadBody(r, root, res)) return res;
    const json::Value& inner = Inner(root);
    for (const auto& e : Entries(GetCI(inner, "dates"))) if (e.second->IsString()) dates.push_back(e.second->string);
    newHighwatermark = Str(inner, "result_highwatermark");
    return res;
}

ApiResult WebApi::GetDetailedSales(const std::string& date, const std::string& highwatermarkId, std::size_t& rows, std::string& maxId) {
    rows = 0;
    maxId.clear();
    const auto r = Get("/IPartnerFinancialsService/GetDetailedSales/v1/", {{"date", date}, {"highwatermark_id", highwatermarkId.empty() ? "0" : highwatermarkId}});
    ApiResult res = Start(r);
    json::Value root;
    if (!res.ok || !ReadBody(r, root, res)) return res;
    const json::Value& inner = Inner(root);
    rows = Entries(GetCI(inner, "results")).size();
    maxId = Str(inner, "max_id");
    return res;
}

// ---- confirmations ----------------------------------------------------------------------------------------------------
GoLivePlan PlanGoLive(std::uint32_t appId, const std::string& branch, std::uint64_t buildId, std::uint64_t liveNow) {
    GoLivePlan p;
    p.appId = appId;
    p.branch = IsDefaultBranch(branch) ? std::string("default") : branch;
    p.buildId = buildId;
    p.replacesBuildId = liveNow;
    p.production = IsDefaultBranch(branch);
    p.phrase = "set build " + std::to_string(buildId) + " live on " + p.branch + " for app " + std::to_string(appId);
    p.summary = "Build " + std::to_string(buildId) + " becomes live on the " + p.branch + " branch of app " + std::to_string(appId) +
                (liveNow ? " (replacing build " + std::to_string(liveNow) + ")" : std::string()) + "." +
                (p.production ? " Every player gets it. Steam will ask for approval in the Steam Mobile app." : "");
    return p;
}

bool PlanRollback(const Product& prod, const std::vector<BuildInfo>& builds, const std::vector<BetaInfo>& betas,
                  const std::string& branch, std::uint64_t targetBuildId, GoLivePlan& plan, std::string& why) {
    if (!IsDefaultBranch(branch) && !SteamBranchNameOk(branch)) { why = "The branch name may only have letters, digits, '-', '_' and '.'."; return false; }
    if (!prod.steam.appId) { why = "The product has no Steam app id."; return false; }
    bool known = false;
    for (const BuildInfo& b : builds) if (b.buildId == targetBuildId) known = true;
    for (const BuildRecord& r : prod.history) if (r.store == "steam" && r.appId == prod.steam.appId && r.buildId == targetBuildId) known = true;
    if (!known) { why = "Build " + std::to_string(targetBuildId) + " is not in this app's build history."; return false; }
    std::uint64_t liveNow = 0;
    for (const BetaInfo& b : betas)
        if (b.name == branch || (IsDefaultBranch(branch) && IsDefaultBranch(b.name))) liveNow = b.buildId;
    if (liveNow == targetBuildId) { why = "Build " + std::to_string(targetBuildId) + " is already live on " + branch + "."; return false; }
    plan = PlanGoLive(prod.steam.appId, branch, targetBuildId, liveNow);
    plan.rollback = true;
    plan.phrase = "roll back " + plan.branch + " to build " + std::to_string(targetBuildId) + " for app " + std::to_string(prod.steam.appId);
    plan.summary = "Roll back: " + plan.summary;
    return true;
}

bool ConfirmationMatches(const GoLivePlan& plan, const Confirmation& c, std::string& why) {
    if (plan.appId == 0 || plan.buildId == 0 || plan.phrase.empty()) { why = "There is nothing planned to confirm."; return false; }
    const std::string branch = IsDefaultBranch(c.branch) ? std::string("default") : c.branch;
    if (c.appId != plan.appId || branch != plan.branch || c.buildId != plan.buildId) {
        why = "The confirmation is for a different app, branch or build than the one planned. Nothing was changed.";
        return false;
    }
    auto norm = [](const std::string& s) {
        std::string o;
        for (char ch : s) if (!(ch == ' ' && (o.empty() || o.back() == ' '))) o.push_back((char)std::tolower((unsigned char)ch));
        while (!o.empty() && o.back() == ' ') o.pop_back();
        return o;
    };
    if (norm(c.typedPhrase) != norm(plan.phrase)) { why = "Type the phrase exactly as shown: \"" + plan.phrase + "\"."; return false; }
    return true;
}

}  // namespace okaypub::steam
