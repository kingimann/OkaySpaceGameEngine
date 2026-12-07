#pragma once
// Publishing Manager: the product model (docs/release/publishing_manager.md). What the admin publishes (games, the engine,
// other software, demos and DLC), each product's per-store settings (Steam app id, depots, branches), its store page draft,
// its build history and the guided steps the admin ticked by hand. Saved as one JSON file in the launcher's per-user config
// folder (okay::account::DefaultConfigDir: %APPDATA%\OkaySpace\publishing\products.json on Windows).
//
// No secret is ever in this model: the Steam builder password and the publisher Web API key live only in the OS-protected
// secret store (PublishingSecrets.hpp). The Steam account NAME is not a secret and is kept here.
//
// Written for this engine from the owner's request (2026-12-06) and Valve's SteamPipe documentation for the depot fields
// (DepotID, ContentRoot, FileExclusion); the JSON goes through the engine's one reader and writer (okay/Core/Json.hpp).
// No <mutex>/<thread> (CLAUDE.md rule 21a).
#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace okaypub {

namespace fs = std::filesystem;

enum class ProductKind { Game, Engine, Software, Demo, Dlc };
enum class ReleaseStatus { InDevelopment, ComingSoon, EarlyAccess, Released, Unlisted };

const char* ProductKindId(ProductKind k);          ///< "game", "engine", "software", "demo", "dlc"
const char* ProductKindName(ProductKind k);        ///< "Game", "Engine", ... (for people)
bool ParseProductKind(const std::string& id, ProductKind& out);
const char* ReleaseStatusId(ReleaseStatus s);      ///< "in_development", "coming_soon", "early_access", "released", "unlisted"
const char* ReleaseStatusName(ReleaseStatus s);    ///< "In development", "Coming soon", ...
bool ParseReleaseStatus(const std::string& id, ReleaseStatus& out);

/// One Steam depot: a set of files Steam delivers, here one per OS / architecture.
struct SteamDepot {
    std::uint32_t depotId = 0;
    std::string label;                      ///< "Windows 64-bit" (for people only)
    std::string os;                         ///< "windows", "linux", "macos", or "" (every OS)
    std::string arch;                       ///< "64", "32", "arm64" or "" (any)
    std::string contentRoot;                ///< the folder whose files go into the depot (absolute, or relative to the script folder)
    std::vector<std::string> exclusions;    ///< FileExclusion patterns ("*.pdb", "*.log" by default)
};

/// One Steam branch the admin uses. "default" is the public branch every player gets.
struct SteamBranch {
    std::string name;
    std::string description;
    bool passwordProtected = false;         ///< the password itself is set on the Steamworks site, never here
};

struct SteamConfig {
    std::uint32_t appId = 0;
    std::string buildAccount;               ///< the Steam account name steamcmd signs in with (not a secret)
    std::string steamId;                    ///< 64-bit SteamID of the account that confirms default go-live on its phone ("" = none)
    std::string steamcmdPath;               ///< "" = look for it (SteamCmd.hpp FindSteamCmd)
    std::vector<SteamDepot> depots;
    std::vector<SteamBranch> branches;
    std::string setLiveBranch;              ///< beta branch set live after a successful upload ("" = upload only; never "default")
    bool preview = false;                   ///< Preview mode: check the scripts without uploading
};

/// Another storefront's settings (Epic, GOG, ...). Their adapters are not built yet, so only plain id fields are kept.
struct StoreSettings {
    std::string store;                                      ///< adapter id ("epic", "gog", ...)
    bool enabled = false;
    std::vector<std::pair<std::string, std::string>> fields; ///< ("product_id", "...") and so on; never a secret
};

struct ArtworkFile {
    std::string slot;                       ///< an ArtSlot id from StorePage.hpp ("header_capsule", "library_hero", ...)
    std::string path;
};

struct SystemRequirements {
    std::string os;                         ///< "windows", "linux", "macos"
    std::string minimum;
    std::string recommended;
};

/// The store page as the admin drafts it here before typing it into the Steamworks site (no Web API edits store pages).
struct StorePageDraft {
    std::string shortDescription;
    std::string about;                      ///< the long "About This Game" text
    std::vector<std::string> tags;
    std::vector<std::string> languages;
    std::vector<SystemRequirements> requirements;
    std::vector<std::string> screenshots;   ///< file paths
    std::vector<std::string> trailers;      ///< file paths
    std::vector<ArtworkFile> artwork;
    std::string priceUsd;                   ///< base price as typed ("9.99"); prices are set on the Steamworks site
};

/// One upload or go-live, as it happened.
struct BuildRecord {
    std::string store = "steam";
    std::uint32_t appId = 0;
    std::uint64_t buildId = 0;              ///< 0 = not known (failed or preview)
    std::string version;
    std::string description;
    std::string branchSetLive;              ///< "" = uploaded only
    std::string by;                         ///< the admin's account name
    std::int64_t at = 0;                    ///< Unix seconds
    std::string result;                     ///< "ok", "failed", "preview", "cancelled", "set_live", "rollback"
    std::string logFile;
};

struct Product {
    std::string id;                         ///< stable, made from the name (MakeProductId)
    std::string name;
    ProductKind kind = ProductKind::Game;
    std::string parentId;                   ///< DLC: the base product's id
    std::string version;
    std::vector<std::string> platforms;     ///< "windows", "linux", "macos", "android", "ios", "web"
    ReleaseStatus status = ReleaseStatus::InDevelopment;
    SteamConfig steam;
    std::vector<StoreSettings> otherStores;
    StorePageDraft page;
    std::vector<BuildRecord> history;
    std::vector<std::string> manualSteps;   ///< wizard steps the admin confirmed by hand (PublishingWizard.hpp ids)
    std::string notes;
};

struct Catalog {
    int format = 1;
    std::vector<Product> products;
};

// ---- where things are kept --------------------------------------------------------------------------------------
/// <configDir>/publishing
fs::path PublishingDir(const fs::path& configDir);
/// <configDir>/publishing/products.json
fs::path CatalogFile(const fs::path& configDir);
/// <configDir>/publishing/logs/<product id>  (upload logs; one file per run)
fs::path ProductLogDir(const fs::path& configDir, const std::string& productId);
/// <configDir>/publishing/scripts/<product id>  (the generated SteamPipe VDF files)
fs::path ProductScriptDir(const fs::path& configDir, const std::string& productId);
/// <configDir>/publishing/tools  (steamcmd when the launcher downloaded it)
fs::path ToolsDir(const fs::path& configDir);

// ---- JSON ---------------------------------------------------------------------------------------------------------
std::string ToJson(const Catalog& c);
/// False with a plain reason on text that is not a catalog. Unknown keys are ignored; missing ones keep their defaults.
bool FromJson(const std::string& text, Catalog& out, std::string* error = nullptr);
/// Write atomically (a temporary file, then a rename). False with a reason.
bool SaveCatalog(const fs::path& file, const Catalog& c, std::string* error = nullptr);
/// A missing file is an empty catalog (true). False only when the file exists and cannot be read.
bool LoadCatalog(const fs::path& file, Catalog& out, std::string* error = nullptr);

// ---- editing helpers ----------------------------------------------------------------------------------------------
/// A lower-case id from the name ("My Game 2" -> "my-game-2"), made unique in `c`.
std::string MakeProductId(const Catalog& c, const std::string& name);
Product* FindProduct(Catalog& c, const std::string& id);
const Product* FindProduct(const Catalog& c, const std::string& id);
/// A Windows 64-bit depot (app id + 1, Steam's usual first depot) with *.pdb and *.log left out.
SteamDepot DefaultDepot(std::uint32_t appId, const std::string& contentRoot);
/// The default exclusions: "*.pdb", "*.log".
std::vector<std::string> DefaultExclusions();

struct Issue {
    std::string field;                      ///< "steam.appId", "parentId", ...
    std::string message;                    ///< plain words
};
/// What is wrong with a product as configured (empty = fine). DLC needs a parent that is a game in `c`.
std::vector<Issue> CheckProduct(const Catalog& c, const Product& p);

/// A Steam branch name Steam accepts here: letters, digits, '-', '_', '.' (1 to 64). Written from Valve's branch page.
bool SteamBranchNameOk(const std::string& name);
/// A 64-bit id written as decimal digits (build ids, SteamIDs, ids Steam sends as text). 0 for anything else or too big.
std::uint64_t DigitsToU64(const std::string& s);
/// "default" or "public": the branch every player gets.
bool IsDefaultBranch(const std::string& name);

}  // namespace okaypub
