#pragma once
// Workshop / Marketplace over Supabase (workshop_items table; see
// docs/sql/social.sql). Players browse and publish shared games, scenes and
// templates. Each item carries metadata (title, author, description, kind,
// download count) plus a public download URL: a file the author uploaded to the
// public 'workshop' Storage bucket (the server refuses outside links, and the
// client keeps only those links too: IsOwnStorageUrl), which players "Get" from
// the launcher. Replies are read with okay::json (Core/Json.hpp).
//
// Like Friends, this drives an okay::account::AccountService instance (reusing
// the signed-in session + anon key + bearer token) and gracefully no-ops when
// signed out, offline, or when the table is missing, so it never breaks a build
// that hasn't run social.sql.
#include "okay/Platform/Account/AccountService.hpp"
#include "okay/Backend/SupabaseRoutes.hpp"
#include "okay/Platform/TextFilter.hpp"   // titles, descriptions and reviews are checked before they are sent
#include "okay/Core/Json.hpp"
#include <cstdint>
#include <string>
#include <filesystem>
#include <vector>
#include <map>
#include <utility>
#include <cctype>
#include <cstdlib>
#include <cstdio>
#include <ctime>

namespace okay {

/// The listing kinds (workshop_items.kind) in the Marketplace's order, with their words: one table for the launcher (which adds
/// each kind's colour: launcher/LauncherShared.hpp kMktKinds) and the phone app (engine/src/CApi/Marketplace.cpp).
struct WorkshopKind { const char* key; const char* label; const char* plural; const char* desc; };
inline constexpr WorkshopKind kWorkshopKinds[] = {
    {"game",     "Full game", "Games",     "A finished, playable game (File > Build Game)."},
    {"template", "Template",  "Templates", "A starter project others build on."},
    {"model",    "3D model",  "3D models", "Meshes and characters (.obj, .gltf, .fbx ...)."},
    {"texture",  "Texture",   "Textures",  "Materials, PBR sets, skyboxes."},
    {"sprite",   "2D art",    "2D art",    "Sprites, tilesets, UI packs."},
    {"audio",    "Audio",     "Audio",     "Music, sound effects, voice."},
    {"script",   "Script",    "Scripts",   "OkayScript code, behaviours, visual graphs."},
    {"tool",     "Tool",      "Tools",     "Editor tools, plugins and utilities."},
    {"scene",    "Scene",     "Scenes",    "A single scene or level."},
};
inline constexpr int kWorkshopKindN = (int)(sizeof(kWorkshopKinds) / sizeof(kWorkshopKinds[0]));

struct WorkshopItem {
    std::int64_t        id = 0;
    std::string title;
    std::string author;       // author_name as published
    std::string description;
    std::string kind;         // "game" | "scene" | "template"
    std::string url;          // public download URL (stored in storage_path)
    std::int64_t        downloads = 0;
    // Marketplace review (docs/sql/admin.sql); "approved" when the server has no review.
    std::string status = "approved";   // pending | approved | rejected
    std::string reviewNote;            // why it was rejected
    std::string authorId;
    bool        reviewsLocked = false;
    bool        featured = false;
    std::int64_t        created = 0;
    // Where it runs (docs/sql/workshop_platforms.sql): "windows", "android", "ios", "web"; and what the file is:
    // "windows_exe" (an exported Windows program), "data" (a data-folder game the player runs), "scene", "template".
    // A server without that file reads as a Windows program, so a phone never lists it.
    std::vector<std::string> platforms{"windows"};
    std::string packageKind = "windows_exe";
};

struct WorkshopReview {
    std::string reviewer;     // reviewer_name as written
    int         rating = 0;   // 1-5 stars
    std::string body;
    std::int64_t        when = 0;
    bool        mine = false; // true when it's my own review
};

class Workshop {
public:
    explicit Workshop(okay::account::AccountService& acct) : acct_(acct) {}

    bool Available() const { return acct_.IsLoggedIn(); }

    // Everything published, newest first. Readable by anyone (RLS select=true). `reached` (optional) is set to false
    // when the server could not be asked or refused (offline, not set up), so a caller can tell that from "nothing listed".
    std::vector<WorkshopItem> List(bool* reached = nullptr) {
        return Query("&order=featured.desc,created_at.desc", "&order=created_at.desc", reached);
    }
    /// Games this device can run, newest first: `platform` is "windows", "android", "ios" or "web". The server filters by
    /// the platforms column and the list is checked again here (RunsOn), so a phone never lists a Windows program. Empty
    /// (with *reached false) on a server without docs/sql/workshop_platforms.sql.
    std::vector<WorkshopItem> ListFor(const std::string& platform, bool* reached = nullptr) {
        std::vector<WorkshopItem> out;
        if (reached) *reached = false;
        if (!IsPlatform(platform)) return out;
        auto r = acct_.Api(std::string("/rest/v1/workshop_items?select=id,author,author_name,title,description,kind,storage_path,downloads,"
                                       "created_at,status,review_note,reviews_locked,featured,platforms,package_kind"
                                       "&kind=eq.game&platforms=cs.%7B") + platform + "%7D&order=featured.desc,created_at.desc", "GET");
        if (!r.ok) return out;
        if (reached) *reached = true;
        for (WorkshopItem& w : ParseItems(r.body, acct_.ServerUrl(), true))
            if (RunsOn(w, platform)) out.push_back(std::move(w));
        return out;
    }
    static bool IsPlatform(const std::string& p) { return p == "windows" || p == "android" || p == "ios" || p == "web"; }
    /// Can `platform` run this listing? It must be a game that names the platform; anywhere but Windows it must be a
    /// data-folder game whose file is not a Windows program (.exe).
    static bool RunsOn(const WorkshopItem& w, const std::string& platform) {
        if (w.kind != "game" || !IsPlatform(platform)) return false;
        bool named = false;
        for (const std::string& p : w.platforms) named = named || p == platform;
        if (!named) return false;
        if (platform == "windows") return true;
        std::string lower = w.url;
        for (char& c : lower) c = (char)std::tolower((unsigned char)c);
        return w.packageKind == "data" && !(lower.size() >= 4 && lower.compare(lower.size() - 4, 4, ".exe") == 0);
    }
    /// Listings with a review status (mods see every status; RLS shows others
    /// only approved ones + their own). Empty status = all.
    std::vector<WorkshopItem> ByStatus(const std::string& status) {
        return Query(status.empty() ? "&order=created_at.desc" : "&status=eq." + status + "&order=created_at.asc", "");
    }
    /// Approve / reject / re-queue a listing (moderators; RLS + trigger enforce it).
    bool SetStatus(std::int64_t id, const std::string& status, const std::string& note) {
        return acct_.Api("/rest/v1/workshop_items?id=eq." + std::to_string(id), "PATCH",
                         "{\"status\":" + JStr(status) + ",\"review_note\":" + JStr(note) + "}").ok;
    }
    bool SetFeatured(std::int64_t id, bool on) {
        return acct_.Api("/rest/v1/workshop_items?id=eq." + std::to_string(id), "PATCH",
                         std::string("{\"featured\":") + (on ? "true" : "false") + "}").ok;
    }
    /// Turn reviews off / on for an item (its author or a moderator).
    bool SetReviewsLocked(std::int64_t id, bool on) {
        return acct_.Api("/rest/v1/workshop_items?id=eq." + std::to_string(id), "PATCH",
                         std::string("{\"reviews_locked\":") + (on ? "true" : "false") + "}").ok;
    }
    /// Remove one review (moderators).
    bool RemoveReviewBy(std::int64_t itemId, const std::string& reviewerName) {
        return acct_.Api("/rest/v1/workshop_reviews?item_id=eq." + std::to_string(itemId) +
                         "&reviewer_name=eq." + Url(reviewerName), "DELETE").ok;
    }

private:
    // `orderA` is tried with the review columns; `orderB` (if set) without
    // them, for servers that haven't run admin.sql.
    std::vector<WorkshopItem> Query(const std::string& orderA, const std::string& orderB, bool* reached = nullptr) {
        std::vector<WorkshopItem> out;
        if (reached) *reached = true;
        static const char* kBase = "/rest/v1/workshop_items?select=id,author,author_name,title,description,kind,storage_path,downloads,created_at";
        bool review = true;
        auto r = acct_.Api(std::string(kBase) + ",status,review_note,reviews_locked,featured" + orderA, "GET");
        if (!r.ok && !orderB.empty()) { review = false; r = acct_.Api(std::string(kBase) + orderB, "GET"); }
        if (!r.ok) { if (reached) *reached = false; return out; }
        return ParseItems(r.body, acct_.ServerUrl(), review);
    }
public:
    /// The listings in a PostgREST reply (a JSON array of rows), read with okay::json: every field by its exact key, so a
    /// title or description cannot stand in for another column (#888 F9). `url` is kept only when it is a file in our own
    /// 'workshop' bucket on `serverUrl` (IsOwnStorageUrl); anything else is left empty ("no file to download").
    static std::vector<WorkshopItem> ParseItems(const std::string& body, const std::string& serverUrl, bool review) {
        std::vector<WorkshopItem> out;
        for (const auto& obj : SplitObjects(body)) {
            WorkshopItem w;
            w.authorId    = Field(obj, "author");
            w.created     = ParseIso(Field(obj, "created_at"));
            if (review) {
                w.status        = Field(obj, "status");
                if (w.status.empty()) w.status = "approved";
                w.reviewNote    = Field(obj, "review_note");
                w.reviewsLocked = Field(obj, "reviews_locked") == "true";
                w.featured      = Field(obj, "featured") == "true";
            }
            w.id          = okay::numparse::Atol(Field(obj, "id").c_str());
            w.author      = okay::account::PublicName(Field(obj, "author_name"));
            w.title       = Field(obj, "title");
            w.description = Field(obj, "description");
            w.kind        = Field(obj, "kind");
            w.url         = Field(obj, "storage_path");
            if (!IsOwnStorageUrl(serverUrl, w.url)) w.url.clear();
            w.downloads   = okay::numparse::Atol(Field(obj, "downloads").c_str());
            ReadPlatforms(obj, w);
            if (!w.title.empty()) out.push_back(w);
        }
        return out;
    }
    /// A public file in the 'workshop' bucket of our own server: "<serverUrl>/storage/v1/object/public/workshop/<path>",
    /// the only links the server's workshop_items_guard lets an author save (docs/sql/admin.sql). No "..", no
    /// backslash, no spaces, quotes or control characters, and nothing when the server is unknown.
    /// platforms / package_kind of one row (docs/sql/workshop_platforms.sql); a row without them keeps the Windows defaults.
    static void ReadPlatforms(const std::string& obj, WorkshopItem& w) {
        okay::json::Value v;
        if (!okay::json::Parse(obj, v) || !v.IsObject()) return;
        if (const okay::json::Value* p = v.Get("platforms"); p && p->IsArray()) {
            std::vector<std::string> list;
            for (const auto& e : p->array) if (e.IsString() && IsPlatform(e.string)) list.push_back(e.string);
            if (!list.empty()) w.platforms = list;
        }
        if (const okay::json::Value* k = v.Get("package_kind"); k && k->IsString() && !k->string.empty()) w.packageKind = k->string;
    }
    static bool IsOwnStorageUrl(const std::string& serverUrl, const std::string& url) {
        return okay::backend::supabase::routes::IsServerPublicObjectUrl(serverUrl, "workshop", url);
    }

    // Publish a new item. The author uuid defaults to auth.uid() server-side,
    // so we only send the display fields. Returns true on a 2xx.
    bool Publish(const std::string& title, const std::string& description,
                 const std::string& kind, const std::string& url,
                 std::string* err = nullptr) {
        return PublishWith(title, description, kind, url, {}, err);
    }
    /// Publish a game for these platforms (IsPlatform words). `packageKind` "windows_exe" (an exported Windows program:
    /// Windows only) or "data" (a data-folder game; required for android, ios and web, and its file must not be an .exe).
    /// The server checks the same (docs/sql/workshop_platforms.sql).
    bool PublishFor(const std::string& title, const std::string& description, const std::string& url,
                    const std::vector<std::string>& platforms, const std::string& packageKind, std::string* err = nullptr) {
        std::string why;
        const std::string extra = PlatformFields(platforms, packageKind, url, &why);
        if (extra.empty()) { if (err) *err = why; return false; }
        return PublishWith(title, description, "game", url, extra, err);
    }
    /// The extra JSON fields of PublishFor (",\"platforms\":[...],\"package_kind\":\"...\""), or "" with *why when the
    /// combination cannot run (pure, for tests).
    static std::string PlatformFields(const std::vector<std::string>& platforms, const std::string& packageKind,
                                      const std::string& url, std::string* why) {
        auto no = [why](const char* w) { if (why) *why = w; return std::string(); };
        if (platforms.empty()) return no("Pick at least one platform.");
        if (packageKind != "windows_exe" && packageKind != "data") return no("Unknown package kind.");
        WorkshopItem probe;
        probe.kind = "game"; probe.platforms = platforms; probe.packageKind = packageKind; probe.url = url;
        std::string list;
        for (const std::string& p : platforms) {
            if (!IsPlatform(p)) return no("Unknown platform.");
            if (!RunsOn(probe, p))
                return no("Phones and the web run only data-folder games (no Windows program): export the game as a data folder.");
            list += (list.empty() ? "" : ",") + JStr(p);
        }
        return ",\"platforms\":[" + list + "],\"package_kind\":" + JStr(packageKind);
    }

private:
    bool PublishWith(const std::string& title, const std::string& description, const std::string& kind, const std::string& url,
                     const std::string& extraFields, std::string* err) {
        if (!acct_.IsLoggedIn()) { if (err) *err = "Sign in to publish."; return false; }
        if (title.empty())       { if (err) *err = "A title is required.";  return false; }
        if (!textfilter::Default().Allowed(title) || !textfilter::Default().Allowed(description)) { if (err) *err = textfilter::RefusalText(); return false; }
        std::string body = "{\"title\":" + JStr(title) +
                           ",\"description\":" + JStr(description) +
                           ",\"kind\":" + JStr(kind.empty() ? "game" : kind) +
                           ",\"storage_path\":" + JStr(url) +
                           ",\"author_name\":" + JStr(acct_.CurrentSession().username) + extraFields + "}";
        auto r = acct_.Api("/rest/v1/workshop_items", "POST", body);
        if (!r.ok && err) *err = r.body.empty() ? "Publish failed." : r.body;
        return r.ok;
    }

public:

    // Edit one of my own items (RLS "edit own item" blocks editing others').
    bool Update(std::int64_t id, const std::string& title, const std::string& description,
                const std::string& kind, const std::string& url, std::string* err = nullptr) {
        if (!acct_.IsLoggedIn()) { if (err) *err = "Sign in to edit."; return false; }
        if (id <= 0 || title.empty()) { if (err) *err = "A title is required."; return false; }
        if (!textfilter::Default().Allowed(title) || !textfilter::Default().Allowed(description)) { if (err) *err = textfilter::RefusalText(); return false; }
        std::string body = "{\"title\":" + JStr(title) +
                           ",\"description\":" + JStr(description) +
                           ",\"kind\":" + JStr(kind.empty() ? "game" : kind) +
                           ",\"storage_path\":" + JStr(url) + "}";
        auto r = acct_.Api("/rest/v1/workshop_items?id=eq." + std::to_string(id), "PATCH", body);
        if (!r.ok && err) *err = r.body.empty() ? "Edit failed." : r.body;
        return r.ok;
    }

    // Best-effort download-counter bump (fire and forget).
    void NoteDownload(std::int64_t id, std::int64_t current) {
        if (!acct_.IsLoggedIn() || id <= 0) return;
        acct_.Api("/rest/v1/workshop_items?id=eq." + std::to_string(id),
                  "PATCH", "{\"downloads\":" + std::to_string(current + 1) + "}");
    }

    // Remove one of my own items (RLS blocks removing others').
    bool Remove(std::int64_t id) {
        if (id <= 0) return false;
        return acct_.Api("/rest/v1/workshop_items?id=eq." + std::to_string(id),
                         "DELETE").ok;
    }

    // --- Reviews & ratings -------------------------------------------------

    // Aggregate rating per item: itemId -> (sumOfStars, count). One request;
    // the launcher turns this into an average + star display in the list. If
    // the reviews table is missing/empty this is just an empty map (no-op).
    std::map<std::int64_t, std::pair<std::int64_t, std::int64_t>> Ratings() {
        std::map<std::int64_t, std::pair<std::int64_t, std::int64_t>> out;
        auto r = acct_.Api("/rest/v1/workshop_reviews?select=item_id,rating", "GET");
        if (!r.ok) return out;
        for (const auto& obj : SplitObjects(r.body)) {
            std::int64_t id = okay::numparse::Atol(Field(obj, "item_id").c_str());
            std::int64_t rt = okay::numparse::Atol(Field(obj, "rating").c_str());
            if (id <= 0 || rt < 1) continue;
            out[id].first += rt; out[id].second += 1;
        }
        return out;
    }

    // All reviews for one item, newest first.
    std::vector<WorkshopReview> Reviews(std::int64_t itemId) {
        std::vector<WorkshopReview> out;
        if (itemId <= 0) return out;
        auto r = acct_.Api("/rest/v1/workshop_reviews"
                           "?select=reviewer_name,rating,body,created_at"
                           "&item_id=eq." + std::to_string(itemId) +
                           "&order=created_at.desc", "GET");
        if (!r.ok) return out;
        std::string me = acct_.CurrentSession().username;
        for (const auto& obj : SplitObjects(r.body)) {
            WorkshopReview w;
            w.reviewer = Field(obj, "reviewer_name");
            w.rating   = (int)okay::numparse::Atol(Field(obj, "rating").c_str());
            w.body     = Field(obj, "body");
            w.when     = ParseIso(Field(obj, "created_at"));
            w.mine     = (!me.empty() && me == w.reviewer);
            out.push_back(w);
        }
        return out;
    }

    // Post (or replace) my review for an item. Deletes any prior review of mine
    // first (RLS scopes the delete to my own row), then inserts the new one, so
    // re-rating just overwrites. reviewer defaults to auth.uid() server-side.
    bool SubmitReview(std::int64_t itemId, int rating, const std::string& body,
                      std::string* err = nullptr) {
        if (!acct_.IsLoggedIn()) { if (err) *err = "Sign in to review."; return false; }
        if (itemId <= 0 || rating < 1 || rating > 5) { if (err) *err = "Pick 1-5 stars."; return false; }
        if (!textfilter::Default().Allowed(body)) { if (err) *err = textfilter::RefusalText(); return false; }
        acct_.Api("/rest/v1/workshop_reviews?item_id=eq." + std::to_string(itemId) +
                  "&reviewer=eq." + Url(MyUid()), "DELETE");   // only mine (mods may delete any review)
        std::string payload = "{\"item_id\":" + std::to_string(itemId) +
                              ",\"rating\":" + std::to_string(rating) +
                              ",\"body\":" + JStr(body) +
                              ",\"reviewer_name\":" + JStr(acct_.CurrentSession().username) + "}";
        auto r = acct_.Api("/rest/v1/workshop_reviews", "POST", payload);
        if (!r.ok && err) *err = r.body.empty() ? "Review failed." : r.body;
        return r.ok;
    }

    // Delete my review for an item (RLS scopes to my own row).
    bool RemoveMyReview(std::int64_t itemId) {
        if (!acct_.IsLoggedIn() || itemId <= 0) return false;
        return acct_.Api("/rest/v1/workshop_reviews?item_id=eq." + std::to_string(itemId) +
                         "&reviewer=eq." + Url(MyUid()), "DELETE").ok;
    }

    // Upload a file for a listing into the public "workshop" bucket (OkayBackend Storage; under my
    // own folder) and return its public URL ("" on failure, with *err set).
    std::string UploadFile(const std::string& localPath, std::string* err = nullptr) {
        if (!acct_.IsLoggedIn()) { if (err) *err = "Sign in to publish."; return ""; }
        std::string enc; for (char c : acct_.CurrentSession().username) {
            if (std::isalnum((unsigned char)c) || c == '-' || c == '_' || c == '.') enc += c;
            else { char b[4]; std::snprintf(b, sizeof(b), "%%%02X", (unsigned char)c); enc += b; } }
        auto me = acct_.Api("/rest/v1/profiles?select=id&username=eq." + enc, "GET");
        auto mo = me.ok ? SplitObjects(me.body) : std::vector<std::string>();
        const std::string uid = mo.empty() ? std::string() : Field(mo[0], "id");
        if (uid.empty()) { if (err) *err = "Couldn't resolve your account."; return ""; }
        std::string name = std::filesystem::path(localPath).filename().string(), safe;
        for (char c : name) safe += (std::isalnum((unsigned char)c) || c == '.' || c == '-' || c == '_') ? c : '_';
        if (safe.empty()) safe = "file";
        char rnd[24]; std::snprintf(rnd, sizeof(rnd), "%08x%08x", (unsigned)std::rand(), (unsigned)std::time(nullptr));
        const std::string obj = uid + "/" + rnd + "-" + safe;
        okay::backend::UploadOptions replace;
        replace.upsert = true;
        auto r = acct_.Storage().Upload("workshop", obj, localPath, "application/octet-stream", replace);
        if (!r.ok) {
            if (err) *err = r.status == 404 || r.body.find("Bucket not found") != std::string::npos
                ? "File uploads aren't set up on the server (create the 'workshop' bucket from docs/sql/social.sql)."
                : r.body.find("too large") != std::string::npos || r.status == 413 ? "That file is too big for the server's upload limit."
                : (r.body.empty() ? std::string("Upload failed.") : r.body);
            return "";
        }
        return acct_.Storage().PublicUrl("workshop", obj);
    }

private:
    okay::account::AccountService& acct_;
    std::string myUid_;

    static std::string Url(const std::string& v) {
        std::string o;
        for (unsigned char c : v) {
            if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') o += (char)c;
            else { char b[4]; std::snprintf(b, sizeof(b), "%%%02X", c); o += b; }
        }
        return o;
    }
    // My user id (looked up by username once). "-" when unknown, so a scoped
    // delete matches nothing rather than everything.
    std::string MyUid() {
        if (myUid_.empty() && acct_.IsLoggedIn()) {
            auto r = acct_.Api("/rest/v1/profiles?select=id&username=eq." + Url(acct_.CurrentSession().username), "GET");
            if (r.ok) { auto o = SplitObjects(r.body); if (!o.empty()) myUid_ = Field(o[0], "id"); }
        }
        return myUid_.empty() ? std::string("-") : myUid_;
    }

    static std::int64_t ParseIso(const std::string& ls) {
        return (std::int64_t)okay::account::detail::ParseIsoUtc(ls);   // counted by hand: the same on every platform (no sscanf, timegm or _mkgmtime)
    }
public:
    // Tiny JSON helpers (public so the tests can reach them).
    // Top-level JSON objects. Braces inside strings ("a { in a description") don't count.
    static std::vector<std::string> SplitObjects(const std::string& json) {
        std::vector<std::string> out; int depth = 0; std::size_t start = std::string::npos;
        bool inStr = false;
        for (std::size_t i = 0; i < json.size(); ++i) {
            char c = json[i];
            if (inStr) { if (c == '\\') ++i; else if (c == '"') inStr = false; continue; }
            if (c == '"') inStr = true;
            else if (c == '{') { if (depth == 0) start = i; ++depth; }
            else if (c == '}' && depth > 0) { if (--depth == 0 && start != std::string::npos) { out.push_back(json.substr(start, i - start + 1)); start = std::string::npos; } }
        }
        return out;
    }
    /// One top-level field of a JSON object, read with okay::json by its exact key (#888 F9: the hand-written reader took the
    /// first "key" text anywhere, so a title "storage_path" made the description the download link). Strings come back
    /// decoded, numbers as their whole-number text when they have no fraction, true/false as words, null and anything
    /// missing or not JSON as "".
    static std::string Field(const std::string& obj, const std::string& key) {
        okay::json::Value v;
        if (!okay::json::Parse(obj, v) || !v.IsObject()) return "";
        const okay::json::Value* f = v.Get(key);
        if (!f) return "";
        switch (f->type) {
            case okay::json::Type::String: return f->string;
            case okay::json::Type::Bool:   return f->boolean ? "true" : "false";
            case okay::json::Type::Number: {
                if (f->number > -9.2e18 && f->number < 9.2e18 && f->number == (double)(long long)f->number)
                    return std::to_string((long long)f->number);
                char buf[40];
                std::snprintf(buf, sizeof(buf), "%.17g", f->number);
                return buf;
            }
            default: return "";
        }
    }
    static std::string JStr(const std::string& s) {
        std::string o = "\""; for (char c : s) {
            if (c == '"' || c == '\\') { o += '\\'; o += c; }
            else if (c == '\n') o += "\\n";
            else if (c == '\t') o += "\\t";
            else if (c == '\r') {}
            else o += c;
        } o += "\""; return o;
    }
};

} // namespace okay
