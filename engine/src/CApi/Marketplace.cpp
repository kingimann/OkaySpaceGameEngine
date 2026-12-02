// Engine C interface, the Marketplace and the Community showcase (okay/CApi/okay.h okay_market_*, okay_account_market_*,
// okay_account_person_*), for another front end (the Rust app in rust/: its Marketplace and Community pages). Every call goes
// to the code the launcher already uses: okay::Workshop (workshop_items, workshop_reviews, the 'workshop' file bucket),
// okay::kWorkshopKinds (the listing kinds' words), the launcher's own filter, sort and showcase rules (launcher/PageLayout.hpp:
// MarketListingVisible, MarketMatches, MarketSort, ShowcaseOrder, TopCreators), its saved list (launcher.cfg's wish= lines,
// written under the file's lock shared with the launcher: shared/FileLock.hpp), okay::Profiles (a person's public page,
// follows) and the block list Social.cpp reads. Nothing here is a second copy of them. What is new is where Get puts a file
// on a device without the download queue (a phone, a browser): it is fetched through the account's own transport into
// <data>/downloads with the same ".okayasset" note the queue writes, so the editor's Files list reads it the same way.
// Our own code, written from okay.h and the code it calls.
#include "AccountState.hpp"

#include "FileLock.hpp"     // shared/: launcher.cfg is rewritten under the launcher's lock
#include "PageLayout.hpp"   // launcher/: the Marketplace's and the showcase's rules
#include "okay/Core/StringUtil.hpp"   // okay::str::LowerAscii
#include "okay/Platform/Profiles.hpp"
#include "okay/Platform/Workshop.hpp"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif

namespace fs = std::filesystem;
using okay::capi::Fail;
using okay::capi::Guard;
namespace PL = okay::launcherlayout;

namespace okay::capi {

/// What the Marketplace calls keep between calls: the listings and ratings last read, the ones picked for okay_account_market_item,
/// the creators, one listing's reviews and a person's page.
struct MarketState {
    std::vector<okay::WorkshopItem> items;
    std::map<long, std::pair<long, long>> ratings;   // id -> (sum of stars, count)
    bool loaded = false;
    std::string platform;                            // "" = this device
    std::vector<std::size_t> picked;                 // indexes into items
    std::vector<PL::CreatorStat> creators;
    std::vector<okay::WorkshopReview> reviews;
    okay::ProfileBundle person;
    bool personOpen = false;
    std::string gotPath;
    // the strings one okay_market_item_info points at (valid until the next call)
    std::string fileName, note;
};

}  // namespace okay::capi

using okay::capi::MarketState;

namespace {

MarketState& Market(okay_account* a) {
    if (!a->market) a->market = std::make_shared<MarketState>();
    return *a->market;
}

/// The device Get is checked for: a computer ("windows": the launcher's rule), a phone or a browser.
std::string DevicePlatform() {
#if defined(__ANDROID__)
    return "android";
#elif defined(__EMSCRIPTEN__)
    return "web";
#elif defined(__APPLE__) && defined(TARGET_OS_IPHONE) && TARGET_OS_IPHONE
    return "ios";
#else
    return "windows";
#endif
}
std::string PlatformOf(okay_account* a) {
    const MarketState& m = Market(a);
    return m.platform.empty() ? DevicePlatform() : m.platform;
}

int KindIndex(const std::string& key) {
    for (int i = 0; i < okay::kWorkshopKindN; ++i)
        if (key == okay::kWorkshopKinds[i].key) return i;
    return 0;   // unknown or empty: a game (the launcher's MktKindIndex)
}

/// Why Get does not work for this listing on `platform` ("" when it does). A computer gets every listing with a file (the
/// launcher). A phone and a browser: games only when made for that device (okay::Workshop::RunsOn: a data-folder game, never a
/// Windows program); editor tools never (they are add-ons for the editor on a computer); on an iPhone also no scripts and no
/// templates (code someone else wrote that the app would run: App Store guideline 2.5.2), so they are got on a computer.
std::string GetNote(const okay::WorkshopItem& w, const std::string& platform) {
    if (w.url.empty()) return "This listing has no file to download.";
    if (platform == "windows") return "";
    if (w.kind == "game" || w.kind.empty()) {
        okay::WorkshopItem g = w;
        g.kind = "game";
        return okay::Workshop::RunsOn(g, platform) ? "" : "Made for computers: get it on a computer.";
    }
    if (w.kind == "tool") return "Editor tools are for the editor on a computer: get it there.";
    if (platform == "ios" && (w.kind == "script" || w.kind == "template"))
        return "Scripts and templates are got on a computer for now.";
    return "";
}

/// The ids saved for later: launcher.cfg's "wish=<id>" lines (the launcher's g_wishlist).
std::vector<long> SavedIds(const okay_account* a) {
    std::vector<long> ids;
    std::istringstream in(okayfile::ReadAll(a->dir / "launcher.cfg"));
    std::string line;
    while (std::getline(in, line)) {
        if (line.rfind("wish=", 0) != 0) continue;
        const long id = std::atol(line.c_str() + 5);
        if (id > 0 && std::find(ids.begin(), ids.end(), id) == ids.end()) ids.push_back(id);
    }
    return ids;
}

/// The listing ids already downloaded: the "id=" line of each "<file>.okayasset" note in <data>/downloads.
std::set<long> GotIds(const okay_account* a) {
    std::set<long> ids;
    std::error_code ec;
    for (fs::directory_iterator it(a->dir / "downloads", ec), end; !ec && it != end; it.increment(ec)) {
        if (it->path().extension() != ".okayasset") continue;
        std::istringstream in(okayfile::ReadAll(it->path()));
        std::string line;
        while (std::getline(in, line))
            if (line.rfind("id=", 0) == 0 && std::atol(line.c_str() + 3) > 0) ids.insert(std::atol(line.c_str() + 3));
    }
    return ids;
}

std::string Me(const okay_account* a) { return a->svc->IsLoggedIn() ? a->svc->CurrentSession().username : std::string(); }
bool Mine(const okay_account* a, const okay::WorkshopItem& w) {
    const std::string me = Me(a);
    return (!me.empty() && w.author == me) || (!w.authorId.empty() && w.authorId == a->svc->UserId());
}
float Avg(const MarketState& m, long id) {
    auto it = m.ratings.find(id);
    return it != m.ratings.end() && it->second.second > 0 ? (float)it->second.first / (float)it->second.second : 0.0f;
}
/// Listed for this person: not by someone they blocked, and approved (or theirs: the launcher's MarketListingVisible).
bool Shown(okay_account* a, const okay::WorkshopItem& w) {
    if (!w.authorId.empty() && a->blocked.count(w.authorId)) return false;
    if (okay::capi::BlockedNameOf(a, w.author)) return false;
    return PL::MarketListingVisible(w.status, Mine(a, w), false);
}
std::vector<PL::MarketEntry> Entries(const MarketState& m) {
    std::vector<PL::MarketEntry> e;
    for (const okay::WorkshopItem& w : m.items) e.push_back({w.created, w.downloads, Avg(m, w.id), w.featured, w.author, w.status});
    return e;
}

void Fill(okay_account* a, const okay::WorkshopItem& w, okay_market_item_info* out) {
    MarketState& m = Market(a);
    m.fileName = w.url.substr(w.url.find_last_of('/') == std::string::npos ? 0 : w.url.find_last_of('/') + 1);
    m.note = GetNote(w, PlatformOf(a));
    const std::vector<long> saved = SavedIds(a);
    const std::set<long> got = GotIds(a);
    auto rt = m.ratings.find(w.id);
    *out = okay_market_item_info{};
    out->id = w.id;
    out->title = w.title.c_str();
    out->author = w.author.c_str();
    out->author_id = w.authorId.c_str();
    out->description = w.description.c_str();
    out->kind_index = KindIndex(w.kind);
    out->kind = okay::kWorkshopKinds[out->kind_index].key;
    out->file_name = m.fileName.c_str();
    out->status = w.status.c_str();
    out->review_note = w.reviewNote.c_str();
    out->downloads = w.downloads;
    out->created = w.created;
    out->rating = Avg(m, w.id);
    out->rating_count = rt != m.ratings.end() ? (int)rt->second.second : 0;
    out->featured = w.featured ? 1 : 0;
    out->mine = Mine(a, w) ? 1 : 0;
    out->saved = std::find(saved.begin(), saved.end(), w.id) != saved.end() ? 1 : 0;
    out->got = got.count(w.id) ? 1 : 0;
    out->can_get = m.note.empty() ? 1 : 0;
    out->get_note = m.note.c_str();
}

const okay::WorkshopItem* Find(okay_account* a, long id) {
    for (const okay::WorkshopItem& w : Market(a).items)
        if (w.id == id && Shown(a, w)) return &w;
    return nullptr;
}

/// A file name that is safe in a folder: letters, digits, '.', '-' and '_' only (the bucket's own names already are).
std::string SafeName(const std::string& s) {
    std::string out;
    for (char c : s) out += (std::isalnum((unsigned char)c) || c == '.' || c == '-' || c == '_') ? c : '_';
    while (!out.empty() && out[0] == '.') out.erase(0, 1);
    return out.empty() ? std::string("download") : out;
}

}  // namespace

extern "C" {

int okay_market_kind_count(void) { return okay::kWorkshopKindN; }
const char* okay_market_kind_key(int i) { return i >= 0 && i < okay::kWorkshopKindN ? okay::kWorkshopKinds[i].key : ""; }
const char* okay_market_kind_label(int i) { return i >= 0 && i < okay::kWorkshopKindN ? okay::kWorkshopKinds[i].label : ""; }
const char* okay_market_kind_plural(int i) { return i >= 0 && i < okay::kWorkshopKindN ? okay::kWorkshopKinds[i].plural : ""; }

int okay_account_market_refresh(okay_account* a) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in to see the Marketplace.");
        okay::capi::ReadBlocksOf(a);
        okay::Workshop ws(*a->svc);
        bool reached = false;
        std::vector<okay::WorkshopItem> list = ws.List(&reached);
        if (!reached) return a->Say(OKAY_ERR, "Couldn't reach the Marketplace. Check your internet connection, then try again.");
        MarketState& m = Market(a);
        m.items = std::move(list);
        m.ratings = ws.Ratings();
        m.loaded = true;
        m.picked.clear();
        return a->Say(OKAY_OK, "");
    });
}

int okay_account_market_loaded(okay_account* a) { return a && a->market && a->market->loaded ? 1 : 0; }

int okay_account_market_set_platform(okay_account* a, const char* platform) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        const std::string p = platform ? platform : "";
        if (!p.empty() && !okay::Workshop::IsPlatform(p)) return Fail(OKAY_ERR_ARGUMENT, "no platform called " + p);
        Market(a).platform = p;
        return (int)OKAY_OK;
    });
}

int okay_account_market_query(okay_account* a, int view, int kind, float min_rating, const char* search, int sort) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        MarketState& m = Market(a);
        PL::MarketQuery q;
        q.view = view;
        q.kind = kind;
        q.minRating = min_rating;
        q.needle = okay::str::LowerAscii(search ? search : "");
        const std::vector<long> saved = SavedIds(a);
        m.picked.clear();
        for (std::size_t i = 0; i < m.items.size(); ++i) {
            const okay::WorkshopItem& w = m.items[i];
            if (!Shown(a, w)) continue;
            const bool wished = std::find(saved.begin(), saved.end(), w.id) != saved.end();
            if (PL::MarketMatches(q, KindIndex(w.kind), Avg(m, w.id), wished, Mine(a, w), okay::str::LowerAscii(w.title + " " + w.description + " " + w.author)))
                m.picked.push_back(i);
        }
        PL::MarketSort(m.picked, Entries(m), sort);
        return (int)m.picked.size();
    });
}

int okay_account_market_showcase(okay_account* a, int view) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        MarketState& m = Market(a);
        std::set<std::string> friends;
        if (view == 3) {
            if (a->friends.empty()) a->ReadFriends();
            for (const okay::capi::FriendRow& f : a->friends)
                if (!f.pending) friends.insert(f.username);
        }
        const std::vector<std::size_t> order =
            PL::ShowcaseOrder(Entries(m), view, [&](const std::string& n) { return friends.count(n) > 0; }, Me(a));
        m.picked.clear();
        for (std::size_t i : order)
            if (Shown(a, m.items[i])) m.picked.push_back(i);
        return (int)m.picked.size();
    });
}

int okay_account_market_by(okay_account* a, const char* author_id, const char* author) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        MarketState& m = Market(a);
        const std::string id = author_id ? author_id : "", name = author ? author : "";
        m.picked.clear();
        for (std::size_t i = 0; i < m.items.size(); ++i) {
            const okay::WorkshopItem& w = m.items[i];
            const bool by = (!id.empty() && w.authorId == id) || (!name.empty() && w.author == name);
            if (by && Shown(a, w)) m.picked.push_back(i);
        }
        PL::MarketSort(m.picked, Entries(m), 1);   // their most downloaded first (as the launcher's profile page)
        return (int)m.picked.size();
    });
}

int okay_account_market_item(okay_account* a, int index, okay_market_item_info* out) {
    return Guard([&] {
        if (!a || !out) return Fail(OKAY_ERR_ARGUMENT, "null account or out");
        MarketState& m = Market(a);
        if (index < 0 || index >= (int)m.picked.size()) return Fail(OKAY_ERR_ARGUMENT, "no listing at that index");
        Fill(a, m.items[m.picked[(std::size_t)index]], out);
        return (int)OKAY_OK;
    });
}

int okay_account_market_find(okay_account* a, int64_t id, okay_market_item_info* out) {
    return Guard([&] {
        if (!a || !out) return Fail(OKAY_ERR_ARGUMENT, "null account or out");
        const okay::WorkshopItem* w = Find(a, (long)id);
        if (!w) return a->Say(OKAY_ERR_NOT_FOUND, "That listing is not on the Marketplace any more.");
        Fill(a, *w, out);
        return (int)OKAY_OK;
    });
}

int okay_account_market_kind_total(okay_account* a, int kind) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        int n = 0;
        for (const okay::WorkshopItem& w : Market(a).items)
            if (Shown(a, w) && (kind < 0 || KindIndex(w.kind) == kind)) ++n;
        return n;
    });
}

int okay_account_market_save(okay_account* a, int64_t id, int on) {
    return Guard([&] {
        if (!a || id <= 0) return Fail(OKAY_ERR_ARGUMENT, "null account or no listing id");
        const std::string line = "wish=" + std::to_string((long long)id);
        std::string err;
        const bool ok = okayfile::RewriteLocked(a->dir / "launcher.cfg", [&](std::string& text) {
            std::istringstream in(text);
            std::string l, kept;
            bool had = false;
            while (std::getline(in, l)) {
                if (l == line) { had = true; if (!on) continue; }
                kept += l + "\n";
            }
            if (on && !had) kept += line + "\n";
            if (kept == text) return false;
            text = kept;
            return true;
        }, &err);
        if (!ok) return a->Say(OKAY_ERR, "Couldn't save that: " + err);
        return a->Say(OKAY_OK, on ? "Saved for later" : "Taken out of Saved");
    });
}

int okay_account_market_get(okay_account* a, int64_t id) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in to get things from the Marketplace.");
        const okay::WorkshopItem* w = Find(a, (long)id);
        if (!w) return a->Say(OKAY_ERR_NOT_FOUND, "That listing is not on the Marketplace any more.");
        const std::string why = GetNote(*w, PlatformOf(a));
        if (!why.empty()) return a->Say(OKAY_ERR_REFUSED, why);
        // the file is in our own bucket (ParseItems keeps no other link): ask for it by its path on our server
        std::string server = a->svc->ServerUrl();
        while (!server.empty() && server.back() == '/') server.pop_back();
        if (w->url.compare(0, server.size(), server) != 0) return a->Say(OKAY_ERR, "This listing's file is not on OkaySpace.");
        const okay::account::ApiResponse r = a->svc->Api(w->url.substr(server.size()), "GET");
        if (!r.ok) return a->Say(OKAY_ERR, r.reached ? "The file could not be downloaded (the server said no)." : "Couldn't reach OkaySpace. Try again.");
        const fs::path dir = a->dir / "downloads";
        std::error_code ec;
        fs::create_directories(dir, ec);
        const std::string file = SafeName(w->url.substr(w->url.find_last_of('/') + 1));
        const fs::path dest = dir / file;
        if (!okayfile::ReplaceFile(dest, r.body)) return a->Say(OKAY_ERR, "Couldn't save the file on this device.");
        {   // the note the editor's Files list reads, in the download queue's words (shared/DownloadQueue.cpp)
            auto clean = [](std::string v) { for (char& c : v) if (c == '\n' || c == '\r') c = ' '; return v; };
            std::ofstream note(dest.string() + ".okayasset");
            note << "title=" << clean(w->title) << "\nauthor=" << clean(w->author) << "\nkind=" << clean(w->kind)
                 << "\nid=" << w->id << "\nurl=" << clean(w->url) << "\ntime=" << (long long)std::time(nullptr) << "\n";
        }
        okay::Workshop(*a->svc).NoteDownload(w->id, w->downloads);
        Market(a).gotPath = dest.string();
        return a->Say(OKAY_OK, "Got " + w->title + ". It's in your downloads.");
    });
}

const char* okay_account_market_got_path(okay_account* a) { return a && a->market ? a->market->gotPath.c_str() : ""; }

int okay_account_market_remove(okay_account* a, int64_t id) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        const okay::WorkshopItem* w = Find(a, (long)id);
        if (!w || !Mine(a, *w)) return a->Say(OKAY_ERR_REFUSED, "You can only take down your own listings.");
        if (!okay::Workshop(*a->svc).Remove((long)id)) return a->Say(OKAY_ERR, "Couldn't take it down. Try again.");
        MarketState& m = Market(a);
        m.items.erase(std::remove_if(m.items.begin(), m.items.end(), [&](const okay::WorkshopItem& x) { return x.id == id; }), m.items.end());
        m.picked.clear();
        return a->Say(OKAY_OK, "Your listing was taken down.");
    });
}

int okay_account_market_publish(okay_account* a, const char* title, const char* description, const char* kind, const char* file) {
    return Guard([&] {
        if (!a || !title || !file) return Fail(OKAY_ERR_ARGUMENT, "null account, title or file");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in to list something.");
        const std::string k = kind && *kind ? kind : "game";
        bool known = false;
        for (int i = 0; i < okay::kWorkshopKindN; ++i) known = known || k == okay::kWorkshopKinds[i].key;
        if (!known) return a->Say(OKAY_ERR_ARGUMENT, "Pick what kind of thing it is.");
        std::error_code ec;
        if (!fs::is_regular_file(file, ec)) return a->Say(OKAY_ERR_ARGUMENT, "Pick a file to upload.");
        okay::Workshop ws(*a->svc);
        std::string err;
        const std::string url = ws.UploadFile(file, &err);
        if (url.empty()) return a->Say(OKAY_ERR, err.empty() ? "The upload failed." : err);
        if (!ws.Publish(title, description ? description : "", k, url, &err)) return a->Say(OKAY_ERR, err.empty() ? "Listing it failed." : err);
        // a server with listing reviews (docs/sql/admin.sql) has a status column: the listing waits for a moderator
        const bool reviewed = a->svc->Api("/rest/v1/workshop_items?select=status&limit=1", "GET").ok;
        return a->Say(OKAY_OK, reviewed ? "Sent in: it goes live once a moderator approves it." : "Listed on the Marketplace.");
    });
}

int okay_account_market_creators(okay_account* a, int max) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        MarketState& m = Market(a);
        std::vector<PL::MarketEntry> e;
        for (const okay::WorkshopItem& w : m.items)
            if (Shown(a, w) && PL::MarketFeaturable(w.status)) e.push_back({w.created, w.downloads, Avg(m, w.id), w.featured, w.author, w.status});
        m.creators = PL::TopCreators(e, (std::size_t)std::max(0, max));
        return (int)m.creators.size();
    });
}

int okay_account_market_creator(okay_account* a, int index, okay_creator_info* out) {
    return Guard([&] {
        if (!a || !out) return Fail(OKAY_ERR_ARGUMENT, "null account or out");
        MarketState& m = Market(a);
        if (index < 0 || index >= (int)m.creators.size()) return Fail(OKAY_ERR_ARGUMENT, "no creator at that index");
        const PL::CreatorStat& c = m.creators[(std::size_t)index];
        out->name = c.name.c_str();
        out->downloads = c.downloads;
        out->creations = c.creations;
        return (int)OKAY_OK;
    });
}

int okay_account_market_reviews_refresh(okay_account* a, int64_t id) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        MarketState& m = Market(a);
        m.reviews.clear();
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in to read reviews.");
        for (okay::WorkshopReview& r : okay::Workshop(*a->svc).Reviews((long)id))
            if (!okay::capi::BlockedNameOf(a, r.reviewer)) m.reviews.push_back(std::move(r));
        return (int)OKAY_OK;
    });
}

int okay_account_market_review_count(okay_account* a) { return a && a->market ? (int)a->market->reviews.size() : 0; }

int okay_account_market_review(okay_account* a, int index, okay_market_review_info* out) {
    return Guard([&] {
        if (!a || !out) return Fail(OKAY_ERR_ARGUMENT, "null account or out");
        MarketState& m = Market(a);
        if (index < 0 || index >= (int)m.reviews.size()) return Fail(OKAY_ERR_ARGUMENT, "no review at that index");
        const okay::WorkshopReview& r = m.reviews[(std::size_t)index];
        out->reviewer = r.reviewer.c_str();
        out->rating = r.rating;
        out->body = r.body.c_str();
        out->when = r.when;
        out->mine = r.mine ? 1 : 0;
        return (int)OKAY_OK;
    });
}

int okay_account_market_review_send(okay_account* a, int64_t id, int stars, const char* body) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        okay::Workshop ws(*a->svc);
        std::string err;
        if (!ws.SubmitReview((long)id, stars, body ? body : "", &err)) return a->Say(OKAY_ERR, err.empty() ? "Couldn't post your review." : err);
        Market(a).ratings = ws.Ratings();
        okay_account_market_reviews_refresh(a, id);
        return a->Say(OKAY_OK, "Review posted");
    });
}

int okay_account_market_review_delete(okay_account* a, int64_t id) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        okay::Workshop ws(*a->svc);
        if (!ws.RemoveMyReview((long)id)) return a->Say(OKAY_ERR, "Couldn't delete your review.");
        Market(a).ratings = ws.Ratings();
        okay_account_market_reviews_refresh(a, id);
        return a->Say(OKAY_OK, "Your review was deleted");
    });
}

int okay_account_person_open(okay_account* a, const char* who, int by_name) {
    return Guard([&] {
        if (!a || !who || !*who) return Fail(OKAY_ERR_ARGUMENT, "null account or no one named");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in to see people's pages.");
        MarketState& m = Market(a);
        m.person = okay::Profiles(*a->svc).Load(who, by_name != 0);
        m.personOpen = m.person.found;
        if (!m.person.found)
            return a->Say(m.person.reached && !m.person.failed ? OKAY_ERR_NOT_FOUND : OKAY_ERR,
                          m.person.reached && !m.person.failed ? "That player could not be found." : "Couldn't load their page. Try again.");
        okay::capi::ReadBlocksOf(a);
        if (a->blocked.count(m.person.p.id)) { m.personOpen = false; return a->Say(OKAY_ERR_REFUSED, "You blocked this player."); }
        return a->Say(OKAY_OK, "");
    });
}

int okay_account_person(okay_account* a, okay_person_info* out) {
    return Guard([&] {
        if (!a || !out) return Fail(OKAY_ERR_ARGUMENT, "null account or out");
        MarketState& m = Market(a);
        if (!m.personOpen) return Fail(OKAY_ERR_NOT_FOUND, "no person's page is open");
        const okay::ProfileBundle& b = m.person;
        *out = okay_person_info{};
        out->id = b.p.id.c_str();
        out->username = b.p.username.c_str();
        out->display_name = b.p.display.c_str();
        out->bio = b.p.bio.c_str();
        out->status = b.p.customStatus.c_str();
        out->location = b.p.location.c_str();
        out->playing = b.p.playing.c_str();
        out->online = b.p.online ? 1 : 0;
        out->verified = b.p.verified ? 1 : 0;
        out->is_me = b.isMe ? 1 : 0;
        out->friends = b.friends;
        out->followers = b.followSupported ? b.followers : -1;
        out->following = b.followSupported ? b.following : -1;
        out->i_follow = b.iFollow ? 1 : 0;
        out->follows_me = b.followsMe ? 1 : 0;
        out->friend_status = b.friendStatus.c_str();
        out->incoming = b.incoming ? 1 : 0;
        out->friend_row = b.friendRow;
        out->member_since = b.p.memberSince;
        return (int)OKAY_OK;
    });
}

int okay_account_person_follow(okay_account* a, int on) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        MarketState& m = Market(a);
        if (!m.personOpen || m.person.isMe) return a->Say(OKAY_ERR_ARGUMENT, "Open someone else's page first.");
        okay::Profiles pr(*a->svc);
        const std::string uid = m.person.p.id, name = m.person.p.username;
        if (!(on ? pr.Follow(uid) : pr.Unfollow(uid))) return a->Say(OKAY_ERR, on ? "Couldn't follow them." : "Couldn't unfollow them.");
        m.person = pr.Load(uid, false);
        m.personOpen = m.person.found;
        return a->Say(OKAY_OK, on ? "Following " + name : "Unfollowed " + name);
    });
}

int okay_account_person_add_friend(okay_account* a) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        MarketState& m = Market(a);
        if (!m.personOpen || m.person.isMe) return a->Say(OKAY_ERR_ARGUMENT, "Open someone else's page first.");
        if (!m.person.friendStatus.empty())
            return a->Say(OKAY_ERR_ARGUMENT, m.person.friendStatus == "accepted" ? "You're already friends." : "A friend request is already waiting.");
        okay::Profiles pr(*a->svc);
        const std::string uid = m.person.p.id, name = m.person.p.username;
        if (!pr.AddFriend(uid)) return a->Say(OKAY_ERR, "Couldn't send the friend request.");
        m.person = pr.Load(uid, false);
        m.personOpen = m.person.found;
        return a->Say(OKAY_OK, "Friend request sent to " + name);
    });
}

}  // extern "C"
