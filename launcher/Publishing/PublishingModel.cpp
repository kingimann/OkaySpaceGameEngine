// Publishing Manager: the product model (PublishingModel.hpp). Our own code; the JSON goes through okay/Core/Json.hpp and
// the file is written with the account service's atomic write (okay::account::detail::WriteFileAtomic).
#include "PublishingModel.hpp"

#include "okay/Core/Json.hpp"
#include "okay/Platform/Account/AccountDetail.hpp"   // detail::WriteFileAtomic

#include <cctype>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <system_error>

namespace okaypub {

namespace json = okay::json;

const char* ProductKindId(ProductKind k) {
    switch (k) {
        case ProductKind::Game: return "game";
        case ProductKind::Engine: return "engine";
        case ProductKind::Software: return "software";
        case ProductKind::Demo: return "demo";
        case ProductKind::Dlc: return "dlc";
    }
    return "game";
}
const char* ProductKindName(ProductKind k) {
    switch (k) {
        case ProductKind::Game: return "Game";
        case ProductKind::Engine: return "Engine";
        case ProductKind::Software: return "Software";
        case ProductKind::Demo: return "Demo";
        case ProductKind::Dlc: return "DLC (extra content)";
    }
    return "Game";
}
bool ParseProductKind(const std::string& id, ProductKind& out) {
    for (ProductKind k : {ProductKind::Game, ProductKind::Engine, ProductKind::Software, ProductKind::Demo, ProductKind::Dlc})
        if (id == ProductKindId(k)) { out = k; return true; }
    return false;
}
const char* ReleaseStatusId(ReleaseStatus s) {
    switch (s) {
        case ReleaseStatus::InDevelopment: return "in_development";
        case ReleaseStatus::ComingSoon: return "coming_soon";
        case ReleaseStatus::EarlyAccess: return "early_access";
        case ReleaseStatus::Released: return "released";
        case ReleaseStatus::Unlisted: return "unlisted";
    }
    return "in_development";
}
const char* ReleaseStatusName(ReleaseStatus s) {
    switch (s) {
        case ReleaseStatus::InDevelopment: return "In development";
        case ReleaseStatus::ComingSoon: return "Coming soon";
        case ReleaseStatus::EarlyAccess: return "Early Access";
        case ReleaseStatus::Released: return "Released";
        case ReleaseStatus::Unlisted: return "Unlisted";
    }
    return "In development";
}
bool ParseReleaseStatus(const std::string& id, ReleaseStatus& out) {
    for (ReleaseStatus s : {ReleaseStatus::InDevelopment, ReleaseStatus::ComingSoon, ReleaseStatus::EarlyAccess,
                            ReleaseStatus::Released, ReleaseStatus::Unlisted})
        if (id == ReleaseStatusId(s)) { out = s; return true; }
    return false;
}

fs::path PublishingDir(const fs::path& configDir) { return configDir / "publishing"; }
fs::path CatalogFile(const fs::path& configDir) { return PublishingDir(configDir) / "products.json"; }
fs::path ProductLogDir(const fs::path& configDir, const std::string& productId) { return PublishingDir(configDir) / "logs" / productId; }
fs::path ProductScriptDir(const fs::path& configDir, const std::string& productId) { return PublishingDir(configDir) / "scripts" / productId; }
fs::path ToolsDir(const fs::path& configDir) { return PublishingDir(configDir) / "tools"; }

// ---- JSON writing -----------------------------------------------------------------------------------------------
namespace {

json::Value Strs(const std::vector<std::string>& v) {
    json::Value a = json::Value::Arr();
    for (const std::string& s : v) a.Push(json::Value::Str(s));
    return a;
}
// 64-bit ids (build ids, SteamIDs) are kept as text: a JSON number is a double and cannot hold every 64-bit value.
json::Value U64(std::uint64_t n) { return json::Value::Str(std::to_string(n)); }

json::Value DepotJson(const SteamDepot& d) {
    json::Value o = json::Value::Obj();
    o.Set("depot_id", json::Value::Num(d.depotId));
    o.Set("label", json::Value::Str(d.label));
    o.Set("os", json::Value::Str(d.os));
    o.Set("arch", json::Value::Str(d.arch));
    o.Set("content_root", json::Value::Str(d.contentRoot));
    o.Set("exclusions", Strs(d.exclusions));
    return o;
}

json::Value ProductJson(const Product& p) {
    json::Value o = json::Value::Obj();
    o.Set("id", json::Value::Str(p.id));
    o.Set("name", json::Value::Str(p.name));
    o.Set("kind", json::Value::Str(ProductKindId(p.kind)));
    o.Set("parent_id", json::Value::Str(p.parentId));
    o.Set("version", json::Value::Str(p.version));
    o.Set("platforms", Strs(p.platforms));
    o.Set("status", json::Value::Str(ReleaseStatusId(p.status)));
    json::Value st = json::Value::Obj();
    st.Set("app_id", json::Value::Num(p.steam.appId));
    st.Set("build_account", json::Value::Str(p.steam.buildAccount));
    st.Set("steam_id", json::Value::Str(p.steam.steamId));
    st.Set("steamcmd_path", json::Value::Str(p.steam.steamcmdPath));
    json::Value deps = json::Value::Arr();
    for (const SteamDepot& d : p.steam.depots) deps.Push(DepotJson(d));
    st.Set("depots", deps);
    json::Value brs = json::Value::Arr();
    for (const SteamBranch& b : p.steam.branches) {
        json::Value bo = json::Value::Obj();
        bo.Set("name", json::Value::Str(b.name));
        bo.Set("description", json::Value::Str(b.description));
        bo.Set("password_protected", json::Value::Boolean(b.passwordProtected));
        brs.Push(bo);
    }
    st.Set("branches", brs);
    st.Set("set_live_branch", json::Value::Str(p.steam.setLiveBranch));
    st.Set("preview", json::Value::Boolean(p.steam.preview));
    o.Set("steam", st);
    json::Value others = json::Value::Arr();
    for (const StoreSettings& s : p.otherStores) {
        json::Value so = json::Value::Obj();
        so.Set("store", json::Value::Str(s.store));
        so.Set("enabled", json::Value::Boolean(s.enabled));
        json::Value f = json::Value::Obj();
        for (const auto& kv : s.fields) f.Set(kv.first, json::Value::Str(kv.second));
        so.Set("fields", f);
        others.Push(so);
    }
    o.Set("other_stores", others);
    json::Value pg = json::Value::Obj();
    pg.Set("short_description", json::Value::Str(p.page.shortDescription));
    pg.Set("about", json::Value::Str(p.page.about));
    pg.Set("tags", Strs(p.page.tags));
    pg.Set("languages", Strs(p.page.languages));
    json::Value reqs = json::Value::Arr();
    for (const SystemRequirements& r : p.page.requirements) {
        json::Value ro = json::Value::Obj();
        ro.Set("os", json::Value::Str(r.os));
        ro.Set("minimum", json::Value::Str(r.minimum));
        ro.Set("recommended", json::Value::Str(r.recommended));
        reqs.Push(ro);
    }
    pg.Set("requirements", reqs);
    pg.Set("screenshots", Strs(p.page.screenshots));
    pg.Set("trailers", Strs(p.page.trailers));
    json::Value art = json::Value::Arr();
    for (const ArtworkFile& a : p.page.artwork) {
        json::Value ao = json::Value::Obj();
        ao.Set("slot", json::Value::Str(a.slot));
        ao.Set("path", json::Value::Str(a.path));
        art.Push(ao);
    }
    pg.Set("artwork", art);
    pg.Set("price_usd", json::Value::Str(p.page.priceUsd));
    o.Set("page", pg);
    json::Value hist = json::Value::Arr();
    for (const BuildRecord& b : p.history) {
        json::Value bo = json::Value::Obj();
        bo.Set("store", json::Value::Str(b.store));
        bo.Set("app_id", json::Value::Num(b.appId));
        bo.Set("build_id", U64(b.buildId));
        bo.Set("version", json::Value::Str(b.version));
        bo.Set("description", json::Value::Str(b.description));
        bo.Set("branch_set_live", json::Value::Str(b.branchSetLive));
        bo.Set("by", json::Value::Str(b.by));
        bo.Set("at", json::Value::Num((double)b.at));
        bo.Set("result", json::Value::Str(b.result));
        bo.Set("log_file", json::Value::Str(b.logFile));
        hist.Push(bo);
    }
    o.Set("history", hist);
    o.Set("manual_steps", Strs(p.manualSteps));
    o.Set("notes", json::Value::Str(p.notes));
    return o;
}

// ---- JSON reading -----------------------------------------------------------------------------------------------
std::string S(const json::Value& o, const char* k) {
    const json::Value* v = o.Get(k);
    return v && v->IsString() ? v->string : std::string();
}
bool B(const json::Value& o, const char* k) {
    const json::Value* v = o.Get(k);
    return v && v->IsBool() && v->boolean;
}
std::uint32_t U32(const json::Value& o, const char* k) {
    const json::Value* v = o.Get(k);
    std::uint64_t n = 0;
    if (v && v->AsIndex(n) && n <= 0xFFFFFFFFull) return (std::uint32_t)n;
    return 0;
}
std::uint64_t U64Of(const json::Value& o, const char* k) {
    const json::Value* v = o.Get(k);
    if (!v) return 0;
    std::uint64_t n = 0;
    if (v->AsIndex(n)) return n;
    return v->IsString() ? DigitsToU64(v->string) : 0;
}
std::vector<std::string> StrList(const json::Value& o, const char* k) {
    std::vector<std::string> out;
    const json::Value* v = o.Get(k);
    if (v && v->IsArray())
        for (const json::Value& e : v->array) if (e.IsString()) out.push_back(e.string);
    return out;
}

Product ProductFrom(const json::Value& o) {
    Product p;
    p.id = S(o, "id");
    p.name = S(o, "name");
    ParseProductKind(S(o, "kind"), p.kind);
    p.parentId = S(o, "parent_id");
    p.version = S(o, "version");
    p.platforms = StrList(o, "platforms");
    ParseReleaseStatus(S(o, "status"), p.status);
    if (const json::Value* st = o.Get("steam"); st && st->IsObject()) {
        p.steam.appId = U32(*st, "app_id");
        p.steam.buildAccount = S(*st, "build_account");
        p.steam.steamId = S(*st, "steam_id");
        p.steam.steamcmdPath = S(*st, "steamcmd_path");
        if (const json::Value* d = st->Get("depots"); d && d->IsArray())
            for (const json::Value& e : d->array) {
                if (!e.IsObject()) continue;
                SteamDepot dp;
                dp.depotId = U32(e, "depot_id");
                dp.label = S(e, "label");
                dp.os = S(e, "os");
                dp.arch = S(e, "arch");
                dp.contentRoot = S(e, "content_root");
                dp.exclusions = StrList(e, "exclusions");
                p.steam.depots.push_back(dp);
            }
        if (const json::Value* b = st->Get("branches"); b && b->IsArray())
            for (const json::Value& e : b->array) {
                if (!e.IsObject()) continue;
                SteamBranch br;
                br.name = S(e, "name");
                br.description = S(e, "description");
                br.passwordProtected = B(e, "password_protected");
                p.steam.branches.push_back(br);
            }
        p.steam.setLiveBranch = S(*st, "set_live_branch");
        p.steam.preview = B(*st, "preview");
    }
    if (const json::Value* os = o.Get("other_stores"); os && os->IsArray())
        for (const json::Value& e : os->array) {
            if (!e.IsObject()) continue;
            StoreSettings s;
            s.store = S(e, "store");
            s.enabled = B(e, "enabled");
            if (const json::Value* f = e.Get("fields"); f && f->IsObject())
                for (const auto& kv : f->object) if (kv.second.IsString()) s.fields.emplace_back(kv.first, kv.second.string);
            p.otherStores.push_back(s);
        }
    if (const json::Value* pg = o.Get("page"); pg && pg->IsObject()) {
        p.page.shortDescription = S(*pg, "short_description");
        p.page.about = S(*pg, "about");
        p.page.tags = StrList(*pg, "tags");
        p.page.languages = StrList(*pg, "languages");
        if (const json::Value* r = pg->Get("requirements"); r && r->IsArray())
            for (const json::Value& e : r->array) {
                if (!e.IsObject()) continue;
                p.page.requirements.push_back({S(e, "os"), S(e, "minimum"), S(e, "recommended")});
            }
        p.page.screenshots = StrList(*pg, "screenshots");
        p.page.trailers = StrList(*pg, "trailers");
        if (const json::Value* a = pg->Get("artwork"); a && a->IsArray())
            for (const json::Value& e : a->array)
                if (e.IsObject()) p.page.artwork.push_back({S(e, "slot"), S(e, "path")});
        p.page.priceUsd = S(*pg, "price_usd");
    }
    if (const json::Value* h = o.Get("history"); h && h->IsArray())
        for (const json::Value& e : h->array) {
            if (!e.IsObject()) continue;
            BuildRecord b;
            b.store = S(e, "store");
            if (b.store.empty()) b.store = "steam";
            b.appId = U32(e, "app_id");
            b.buildId = U64Of(e, "build_id");
            b.version = S(e, "version");
            b.description = S(e, "description");
            b.branchSetLive = S(e, "branch_set_live");
            b.by = S(e, "by");
            if (const json::Value* at = e.Get("at"); at && at->IsNumber()) b.at = (std::int64_t)at->number;
            b.result = S(e, "result");
            b.logFile = S(e, "log_file");
            p.history.push_back(b);
        }
    p.manualSteps = StrList(o, "manual_steps");
    p.notes = S(o, "notes");
    return p;
}

}  // namespace

std::string ToJson(const Catalog& c) {
    json::Value root = json::Value::Obj();
    root.Set("format", json::Value::Num(c.format));
    json::Value arr = json::Value::Arr();
    for (const Product& p : c.products) arr.Push(ProductJson(p));
    root.Set("products", arr);
    return json::Write(root, 2) + "\n";
}

bool FromJson(const std::string& text, Catalog& out, std::string* error) {
    json::Value v;
    std::string why;
    if (!json::Parse(text, v, &why)) { if (error) *error = "The publishing file is not valid JSON (" + why + ")."; return false; }
    if (!v.IsObject()) { if (error) *error = "The publishing file does not hold a product list."; return false; }
    Catalog c;
    std::uint64_t f = 1;
    if (const json::Value* fv = v.Get("format"); fv && fv->AsIndex(f)) c.format = (int)f;
    if (c.format > 1) { if (error) *error = "The publishing file was written by a newer launcher (format " + std::to_string(c.format) + ")."; return false; }
    if (const json::Value* ps = v.Get("products"); ps && ps->IsArray())
        for (const json::Value& e : ps->array) if (e.IsObject()) c.products.push_back(ProductFrom(e));
    out = std::move(c);
    return true;
}

bool SaveCatalog(const fs::path& file, const Catalog& c, std::string* error) {
    if (!okay::account::detail::WriteFileAtomic(file, ToJson(c))) {
        if (error) *error = "Could not save " + file.string() + ".";
        return false;
    }
    return true;
}

bool LoadCatalog(const fs::path& file, Catalog& out, std::string* error) {
    std::error_code ec;
    if (!fs::exists(file, ec)) { out = Catalog(); return true; }
    std::ifstream in(file, std::ios::binary);
    if (!in) { if (error) *error = "Could not open " + file.string() + "."; return false; }
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return FromJson(text, out, error);
}

std::string MakeProductId(const Catalog& c, const std::string& name) {
    std::string base;
    for (char ch : name) {
        const unsigned char u = (unsigned char)ch;
        if (std::isalnum(u)) base.push_back((char)std::tolower(u));
        else if (!base.empty() && base.back() != '-') base.push_back('-');
        if (base.size() >= 48) break;
    }
    while (!base.empty() && base.back() == '-') base.pop_back();
    if (base.empty()) base = "product";
    std::string id = base;
    for (int n = 2; FindProduct(c, id); ++n) id = base + "-" + std::to_string(n);
    return id;
}

Product* FindProduct(Catalog& c, const std::string& id) {
    for (Product& p : c.products) if (p.id == id) return &p;
    return nullptr;
}
const Product* FindProduct(const Catalog& c, const std::string& id) {
    for (const Product& p : c.products) if (p.id == id) return &p;
    return nullptr;
}

std::vector<std::string> DefaultExclusions() { return {"*.pdb", "*.log"}; }

SteamDepot DefaultDepot(std::uint32_t appId, const std::string& contentRoot) {
    SteamDepot d;
    d.depotId = appId ? appId + 1 : 0;
    d.label = "Windows 64-bit";
    d.os = "windows";
    d.arch = "64";
    d.contentRoot = contentRoot;
    d.exclusions = DefaultExclusions();
    return d;
}

bool SteamBranchNameOk(const std::string& name) {
    if (name.empty() || name.size() > 64) return false;
    for (char c : name) if (!(std::isalnum((unsigned char)c) || c == '-' || c == '_' || c == '.')) return false;
    return true;
}
std::uint64_t DigitsToU64(const std::string& s) {
    if (s.empty() || s.size() > 20) return 0;
    std::uint64_t n = 0;
    for (char c : s) {
        if (c < '0' || c > '9') return 0;
        const std::uint64_t d = (std::uint64_t)(c - '0');
        if (n > (~0ull - d) / 10) return 0;   // past 2^64 - 1
        n = n * 10 + d;
    }
    return n;
}

bool IsDefaultBranch(const std::string& name) { return name == "default" || name == "public"; }

std::vector<Issue> CheckProduct(const Catalog& c, const Product& p) {
    std::vector<Issue> out;
    if (p.name.empty()) out.push_back({"name", "Give the product a name."});
    if (p.id.empty()) out.push_back({"id", "The product has no id (MakeProductId makes one from the name)."});
    if (p.kind == ProductKind::Dlc) {
        const Product* parent = p.parentId.empty() ? nullptr : FindProduct(c, p.parentId);
        if (!parent) out.push_back({"parentId", "DLC needs the game it belongs to. Pick the base game."});
        else if (parent->kind != ProductKind::Game && parent->kind != ProductKind::Software)
            out.push_back({"parentId", "DLC must belong to a game (or software), not to a " + std::string(ProductKindName(parent->kind)) + "."});
        else if (parent->id == p.id) out.push_back({"parentId", "DLC cannot belong to itself."});
    } else if (!p.parentId.empty()) {
        out.push_back({"parentId", "Only DLC has a base game. Clear the base game, or make this product DLC."});
    }
    if (p.steam.appId != 0) {
        if (p.steam.depots.empty()) out.push_back({"steam.depots", "Add at least one depot (usually the app id + 1 for Windows)."});
        for (std::size_t i = 0; i < p.steam.depots.size(); ++i) {
            const SteamDepot& d = p.steam.depots[i];
            const std::string at = "steam.depots[" + std::to_string(i) + "]";
            if (d.depotId == 0) out.push_back({at + ".depotId", "Depot " + std::to_string(i + 1) + " has no depot id (Steamworks > SteamPipe > Depots)."});
            if (d.contentRoot.empty()) out.push_back({at + ".contentRoot", "Depot " + std::to_string(d.depotId) + " has no content folder."});
            for (std::size_t j = 0; j < i; ++j)
                if (p.steam.depots[j].depotId == d.depotId && d.depotId != 0)
                    out.push_back({at + ".depotId", "Depot " + std::to_string(d.depotId) + " is listed twice."});
        }
        if (!p.steam.setLiveBranch.empty()) {
            if (IsDefaultBranch(p.steam.setLiveBranch))
                out.push_back({"steam.setLiveBranch", "Steam does not let an upload set the default branch live by itself. "
                                                      "Upload first, then set it live with the confirmation step (or on the Steamworks site)."});
            else if (!SteamBranchNameOk(p.steam.setLiveBranch))
                out.push_back({"steam.setLiveBranch", "A branch name may only have letters, digits, '-', '_' and '.'."});
        }
        for (char ch : p.steam.steamId)
            if (ch < '0' || ch > '9') { out.push_back({"steam.steamId", "The SteamID is the 17-digit number of the account (digits only)."}); break; }
    }
    return out;
}

}  // namespace okaypub
